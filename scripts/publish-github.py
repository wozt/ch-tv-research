#!/usr/bin/env python3
"""Secure publisher: private GitLab repo -> public GitHub repo.

Builds an isolated public tree containing ONLY allowlisted files, with
sensitive values sanitized to placeholders, then audits the result before
any commit. Fail-closed: any check failure aborts before push.

The public repo (default: ./public-repo) has INDEPENDENT history — it is a
fresh `git init`, never a mirror, never shares objects with the private
repo. Private commits can never become ancestors of public commits.

Usage:
    publish-github.py --dry-run     # build + report, no commit
    publish-github.py --check       # build + full audit, exit status
    publish-github.py --publish     # audit, commit, push to GitHub

Options:
    --src DIR            private repo root (default: cwd git toplevel)
    --public-dir DIR     independent public repo dir (default: <src>/public-repo)
    --remote-url URL     github remote (default: project repo)
    --allowlist FILE     allowlist path (default: publish-allowlist.txt)
    --allow-any-remote   test hook: skip github.com remote validation
    --list               print the resolved publish set and exit
"""

import argparse
import fnmatch
import os
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import publish_rules as rules

DEFAULT_REMOTE = "https://github.com/wozt/ch-tv-research.git"
GITHUB_MARKERS = ("github.com", "github.com:")


# ---------------------------------------------------------------------------
# helpers
# ---------------------------------------------------------------------------

def run(cmd, cwd=None, check=True, capture=True, env=None):
    e = dict(os.environ)
    if env:
        e.update(env)
    p = subprocess.run(cmd, cwd=cwd, env=e,
                       stdout=subprocess.PIPE if capture else None,
                       stderr=subprocess.PIPE if capture else None,
                       text=True)
    if check and p.returncode != 0:
        err = (p.stderr or "").strip() or f"exit {p.returncode}"
        raise RuntimeError(f"command failed: {' '.join(cmd)}\n{err}")
    return p


def git(root, *args, check=True):
    return run(["git", "-C", root] + list(args), check=check)


def load_allowlist(path):
    pats = []
    with open(path, "r", encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            pats.append(line)
    return pats


def allowed(rel, patterns):
    rel = rel.replace(os.sep, "/")
    return any(fnmatch.fnmatch(rel, p) for p in patterns)


# ---------------------------------------------------------------------------
# staging builder
# ---------------------------------------------------------------------------

def build_staging(src, allowlist_path, overlay_dir, stats):
    """Copy allowlisted files from src worktree into a temp staging dir,
    sanitized. Returns staging path. Raises on unfixable secret."""
    patterns = load_allowlist(allowlist_path)
    staging = tempfile.mkdtemp(prefix="pubstage_")
    try:
        return _build_staging_inner(src, patterns, overlay_dir, stats,
                                    staging)
    except Exception:
        shutil.rmtree(staging, ignore_errors=True)
        raise


def _build_staging_inner(src, patterns, overlay_dir, stats, staging):
    # tracked files only (index) — never untracked strays
    out = git(src, "ls-files", "-z").stdout
    tracked = [p for p in out.split("\0") if p]

    copied = skipped_deny = skipped_allow = skipped_type = 0
    for rel in tracked:
        rel_n = rel.replace(os.sep, "/")
        if rules.path_denied(rel_n):
            skipped_deny += 1
            continue
        if not allowed(rel_n, patterns):
            skipped_allow += 1
            continue

        src_path = os.path.join(src, rel)
        # refuse symlinks outright
        if os.path.islink(src_path):
            raise RuntimeError(f"refusing symlink in publish set: {rel}")
        if not os.path.isfile(src_path):
            skipped_type += 1
            continue
        try:
            with open(src_path, "rb") as f:
                data = f.read()
        except OSError as e:
            raise RuntimeError(f"cannot read {rel}: {e}")

        kind, reason = rules.classify_file(rel_n, data)
        if kind in ("binary-forbidden", "unknown", "empty"):
            skipped_type += 1
            stats["type_skips"].append((rel_n, reason))
            continue

        dst = os.path.join(staging, rel_n)
        os.makedirs(os.path.dirname(dst), exist_ok=True)

        if kind == "text":
            text = data.decode("utf-8", errors="replace")
            new_text, applied = rules.sanitize_text(text)
            for name in applied:
                stats["sanitized"][name] = stats["sanitized"].get(name, 0) + 1
            out_data = new_text.encode("utf-8")
            # post-sanitize leak scan: unfixable secrets (PEM, leftover
            # patterns) abort the whole publish — fail closed
            leaks = rules.scan_text_for_leaks(new_text)
            if leaks:
                names = sorted({n for n, _l in leaks})
                raise RuntimeError(
                    f"BLOCKED file {rel}: unsanitizable secret "
                    f"({', '.join(names)})")
        else:
            # binary: cannot sanitize — any block pattern rejects the file
            block_hits = rules.scan_bytes_for_blocks(data)
            if block_hits:
                raise RuntimeError(
                    f"BLOCKED binary {rel}: "
                    f"{', '.join(block_hits)}")
            out_data = data

        with open(dst, "wb") as f:
            f.write(out_data)
        copied += 1

    # overlay: public/ files replace/add (already-clean authored content)
    overlay_copied = 0
    if overlay_dir and os.path.isdir(overlay_dir):
        for dirpath, _dn, fns in os.walk(overlay_dir):
            for fn in fns:
                full = os.path.join(dirpath, fn)
                rel = os.path.relpath(full, overlay_dir).replace(os.sep, "/")
                if fn in (".gitkeep",):
                    continue
                if os.path.islink(full):
                    raise RuntimeError(f"symlink in public overlay: {rel}")
                data = open(full, "rb").read()
                dst = os.path.join(staging, rel)
                os.makedirs(os.path.dirname(dst), exist_ok=True)
                # overlay text files still pass through sanitizer+audit
                kind, _ = rules.classify_file(rel, data)
                if kind == "text" and b"\x00" not in data[:8192]:
                    text = data.decode("utf-8", errors="replace")
                    new_text, applied = rules.sanitize_text(text)
                    for name in applied:
                        stats["sanitized"][name] = \
                            stats["sanitized"].get(name, 0) + 1
                    data = new_text.encode("utf-8")
                with open(dst, "wb") as f:
                    f.write(data)
                overlay_copied += 1

    # .gitignore.github becomes the public repo's .gitignore
    gi = os.path.join(src, ".gitignore.github")
    if os.path.isfile(gi):
        shutil.copyfile(gi, os.path.join(staging, ".gitignore"))

    stats.update({"copied": copied, "overlay": overlay_copied,
                  "skipped_deny": skipped_deny,
                  "skipped_allow": skipped_allow,
                  "skipped_type": skipped_type,
                  "tracked_total": len(tracked)})
    return staging


# ---------------------------------------------------------------------------
# commands
# ---------------------------------------------------------------------------

def cmd_list(src, allowlist_path):
    patterns = load_allowlist(allowlist_path)
    out = git(src, "ls-files", "-z").stdout
    sel = []
    for rel in out.split("\0"):
        if not rel:
            continue
        rel_n = rel.replace(os.sep, "/")
        if rules.path_denied(rel_n):
            continue
        if not allowed(rel_n, patterns):
            continue
        full = os.path.join(src, rel)
        if os.path.islink(full) or not os.path.isfile(full):
            continue
        with open(full, "rb") as f:
            data = f.read()
        kind, _ = rules.classify_file(rel_n, data)
        if kind in ("binary-forbidden", "unknown", "empty"):
            continue
        sel.append(rel_n)
    for s in sorted(sel):
        print(s)
    print(f"# {len(sel)} files selected", file=sys.stderr)
    return 0


def ensure_public_repo(public_dir, remote_url, allow_any_remote):
    """Create/verify the independent public git repo. Returns bool changed."""
    os.makedirs(public_dir, exist_ok=True)
    if not os.path.isdir(os.path.join(public_dir, ".git")):
        run(["git", "init", "-b", "main"], cwd=public_dir)
        run(["git", "config", "user.name", "wozt"], cwd=public_dir,
            check=False)
        run(["git", "config", "user.email", "wozt@users.noreply.github.com"],
            cwd=public_dir, check=False)

    # remote must be GitHub (or explicit test override)
    p = git(public_dir, "remote", "get-url", "origin", check=False)
    if p.returncode == 0:
        cur = p.stdout.strip()
        if not allow_any_remote and not any(m in cur for m in GITHUB_MARKERS):
            raise RuntimeError(
                f"public repo origin is not GitHub: {cur!r} — refusing")
        if cur != remote_url:
            git(public_dir, "remote", "set-url", "origin", remote_url)
    else:
        if not allow_any_remote and not any(m in remote_url
                                            for m in GITHUB_MARKERS):
            raise RuntimeError(
                f"refusing non-GitHub remote: {remote_url!r}")
        git(public_dir, "remote", "add", "origin", remote_url)
    return True


def rsync_staging(staging, public_dir):
    """Mirror staging into public_dir, preserving .git."""
    if shutil.which("rsync"):
        run(["rsync", "-a", "--delete", "--exclude", ".git", staging + "/",
             public_dir + "/"])
    else:
        # fallback: wipe non-.git content then copy
        for item in os.listdir(public_dir):
            if item == ".git":
                continue
            p = os.path.join(public_dir, item)
            if os.path.isdir(p):
                shutil.rmtree(p)
            else:
                os.unlink(p)
        for item in os.listdir(staging):
            s = os.path.join(staging, item)
            d = os.path.join(public_dir, item)
            if os.path.isdir(s):
                shutil.copytree(s, d, symlinks=False)
            else:
                shutil.copy2(s, d)


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    mode = ap.add_mutually_exclusive_group(required=True)
    mode.add_argument("--dry-run", action="store_true")
    mode.add_argument("--check", action="store_true")
    mode.add_argument("--publish", action="store_true")
    mode.add_argument("--list", action="store_true")
    ap.add_argument("--src", default=None, help="private repo root")
    ap.add_argument("--public-dir", default=None,
                    help="independent public repo dir")
    ap.add_argument("--remote-url", default=DEFAULT_REMOTE)
    ap.add_argument("--allowlist", default=None)
    ap.add_argument("--allow-any-remote", action="store_true",
                    help="test hook: skip github.com remote check")
    args = ap.parse_args()

    # resolve source repo
    if args.src:
        src = os.path.abspath(args.src)
    else:
        src = run(["git", "rev-parse", "--show-toplevel"]).stdout.strip()
    src = os.path.abspath(src)
    if not os.path.isdir(os.path.join(src, ".git")):
        print(f"error: {src} is not a git repo", file=sys.stderr)
        return 2

    allowlist = args.allowlist or os.path.join(src, "publish-allowlist.txt")
    if not os.path.isfile(allowlist):
        print(f"error: allowlist not found: {allowlist}", file=sys.stderr)
        return 2
    public_dir = args.public_dir or os.path.join(src, "public-repo")
    overlay = os.path.join(src, "public")

    # safety: source remote must NOT be github (private stays private)
    p = git(src, "remote", "get-url", "origin", check=False)
    src_remote = p.stdout.strip() if p.returncode == 0 else ""
    if any(m in src_remote for m in GITHUB_MARKERS):
        print("error: source repo origin is GitHub — refusing to use it as "
              "the private source", file=sys.stderr)
        return 2

    if args.list:
        return cmd_list(src, allowlist)

    stats = {"sanitized": {}, "type_skips": []}
    staging = None
    try:
        staging = build_staging(src, allowlist, overlay, stats)
    except RuntimeError as e:
        print(f"error: {e}", file=sys.stderr)
        return 1

    # ---- audit the staged tree
    import importlib.util
    spec = importlib.util.spec_from_file_location(
        "audit_publication",
        os.path.join(os.path.dirname(os.path.abspath(__file__)),
                     "audit-publication.py"))
    audit_mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(audit_mod)
    findings, astats, errors = audit_mod.audit(staging)

    print(f"staging: {stats['copied']} files copied "
          f"({stats['overlay']} overlay), {stats['skipped_deny']} denylisted, "
          f"{stats['skipped_allow']} not-allowlisted, "
          f"{stats['skipped_type']} type-skipped "
          f"of {stats['tracked_total']} tracked")
    if stats["sanitized"]:
        print("sanitized values:")
        for k, v in sorted(stats["sanitized"].items()):
            print(f"  {k}: {v} occurrence(s)")
    if stats["type_skips"]:
        print("type-skipped (first 10):")
        for rel, why in stats["type_skips"][:10]:
            print(f"  {rel} — {why}")

    if errors:
        print(f"AUDIT FAIL — {len(errors)} blocking finding(s):",
              file=sys.stderr)
        for f in errors[:50]:
            loc = f["path"] + (f":{f['line']}" if f.get("line") else "")
            print(f"  {f['rule']}: {loc}", file=sys.stderr)
        shutil.rmtree(staging, ignore_errors=True)
        return 1

    # optional gitleaks pass over the staged tree — use the repo's own
    # .gitleaks.toml when present so documented false positives
    # (e.g. RFC6455 example nonce) don't block the publish
    if shutil.which("gitleaks"):
        gl_cmd = ["gitleaks", "dir", staging, "--no-banner", "--redact"]
        gl_cfg = os.path.join(src, ".gitleaks.toml")
        if os.path.isfile(gl_cfg):
            gl_cmd += ["--config", gl_cfg]
        p = run(gl_cmd, check=False, capture=True)
        if p.returncode != 0:
            print("gitleaks reported findings — aborting", file=sys.stderr)
            print(((p.stdout or "") + (p.stderr or ""))[-3000:],
                  file=sys.stderr)
            shutil.rmtree(staging, ignore_errors=True)
            return 1
        print("gitleaks: clean")
    else:
        print("gitleaks: not installed — internal scanner used "
              "(fail-closed rules active)")

    if args.dry_run or args.check:
        print("AUDIT PASS — " + ("dry-run complete" if args.dry_run
                                else "check complete"))
        shutil.rmtree(staging, ignore_errors=True)
        return 0

    # ---- publish
    try:
        ensure_public_repo(public_dir, args.remote_url,
                           args.allow_any_remote)
    except RuntimeError as e:
        print(f"error: {e}", file=sys.stderr)
        shutil.rmtree(staging, ignore_errors=True)
        return 1

    rsync_staging(staging, public_dir)
    shutil.rmtree(staging, ignore_errors=True)

    git(public_dir, "add", "-A")
    status = git(public_dir, "status", "--porcelain").stdout.strip()
    if not status:
        print("no changes — public repo already up to date")
        return 0

    n = len([l for l in status.splitlines() if l.strip()])
    msg = (f"Publish snapshot ({n} changed path(s))\n\n"
           "Generated by scripts/publish-github.py — sanitized public "
           "subset of the private research repo.\n")
    git(public_dir, "commit", "-m", msg)
    head = git(public_dir, "rev-parse", "HEAD").stdout.strip()

    git(public_dir, "push", "-u", "origin", "main")
    remote = git(public_dir, "ls-remote", "origin", "main").stdout.split()
    remote_sha = remote[0] if remote else ""
    if remote_sha != head:
        print(f"error: remote HEAD {remote_sha} != local {head}",
              file=sys.stderr)
        return 1
    print(f"published {head} -> {args.remote_url}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
