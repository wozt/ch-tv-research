#!/usr/bin/env python3
"""Audit a directory tree destined for the public GitHub repository.

Fail-closed: exits non-zero if ANY of the following is found:
  * symlink or non-regular file
  * forbidden file extension / unrecognized type / oversized file
  * private-key or certificate PEM blocks
  * JWTs, device serials, MAC addresses, LAN IPs, vendor keys
  * hardcoded passwords/secrets
  * files matching the private denylist

Secret VALUES are never printed — only rule name, path and line number.

Usage:
    audit-publication.py <dir> [--json] [--allow-private-paths]
"""

import argparse
import fnmatch
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import publish_rules as rules


def iter_files(root):
    for dirpath, dirnames, filenames in os.walk(root):
        dirnames[:] = sorted(d for d in dirnames if d != ".git")
        for fn in sorted(filenames):
            full = os.path.join(dirpath, fn)
            rel = os.path.relpath(full, root).replace(os.sep, "/")
            yield rel, full


def audit(root, allow_private_paths=False):
    """Return (findings, stats). findings = list of dicts."""
    findings = []
    stats = {"files": 0, "text": 0, "binary": 0, "bytes": 0,
             "sanitized_hits": 0}
    root = os.path.abspath(root)

    for rel, full in iter_files(root):
        stats["files"] += 1
        st = os.lstat(full)

        # symlink / non-regular
        if os.path.islink(full):
            findings.append({"level": "error", "rule": "symlink",
                             "path": rel, "detail": "symbolic link"})
            continue
        if not os.path.isfile(full):
            findings.append({"level": "error", "rule": "non-regular",
                             "path": rel, "detail": "not a regular file"})
            continue
        if st.st_size > rules.MAX_FILE_BYTES:
            findings.append({"level": "error", "rule": "oversized",
                             "path": rel,
                             "detail": f"{st.st_size} bytes"})
            continue

        # names that must never exist in a PUBLIC tree (different from the
        # private-source denylist: README.md/.gitignore are expected here)
        base = os.path.basename(rel)
        parts = rel.split("/")
        if (base.startswith(".env") or base.endswith(".log")
                or base.endswith(".pem") or base.endswith(".key")
                or base.startswith("id_rsa") or ".git" in parts
                or base == ".git"):
            findings.append({"level": "error", "rule": "forbidden-name",
                             "path": rel,
                             "detail": "forbidden filename in public tree"})
            continue

        try:
            with open(full, "rb") as f:
                data = f.read()
        except OSError as e:
            findings.append({"level": "error", "rule": "unreadable",
                             "path": rel, "detail": str(e)})
            continue

        stats["bytes"] += len(data)
        kind, reason = rules.classify_file(rel, data)

        if kind == "binary-forbidden":
            findings.append({"level": "error", "rule": "file-type",
                             "path": rel, "detail": reason})
            continue
        if kind == "unknown":
            findings.append({"level": "error", "rule": "file-type",
                             "path": rel, "detail": reason})
            continue
        if kind == "empty":
            continue

        # raw byte block scan (catches PEM, keys, JWTs in ANY file type)
        block_hits = rules.scan_bytes_for_blocks(data)
        if block_hits:
            for name in block_hits:
                findings.append({"level": "error", "rule": name,
                                 "path": rel,
                                 "detail": "blocked pattern in file bytes"})
            continue

        if kind == "text":
            stats["text"] += 1
            try:
                text = data.decode("utf-8", errors="replace")
            except Exception:
                findings.append({"level": "error", "rule": "undecodable",
                                 "path": rel, "detail": "text decode failed"})
                continue
            for name, line in rules.scan_text_for_leaks(text):
                findings.append({"level": "error", "rule": name,
                                 "path": rel, "line": line,
                                 "detail": "sensitive pattern survived"})
        else:
            stats["binary"] += 1

    # summary pseudo-finding counts
    errors = [f for f in findings if f["level"] == "error"]
    return findings, stats, errors


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("directory", help="tree to audit (e.g. public repo dir)")
    ap.add_argument("--json", action="store_true", help="machine output")
    ap.add_argument("--max-findings", type=int, default=200)
    args = ap.parse_args()

    if not os.path.isdir(args.directory):
        print(f"audit-publication: not a directory: {args.directory}",
              file=sys.stderr)
        return 2

    findings, stats, errors = audit(args.directory)

    if args.json:
        print(json.dumps({"stats": stats,
                          "findings": findings[:args.max_findings],
                          "finding_count": len(findings)}, indent=2))
    else:
        print(f"audited {stats['files']} files, {stats['bytes']} bytes "
              f"({stats['text']} text, {stats['binary']} binary)")
        if not findings:
            print("OK — no findings")
        for f in findings[:args.max_findings]:
            loc = f["path"] + (f":{f['line']}" if f.get("line") else "")
            print(f"  [{f['level']}] {f['rule']}: {loc} — {f['detail']}")
        if len(findings) > args.max_findings:
            print(f"  ... and {len(findings)-args.max_findings} more")

    if errors:
        print(f"FAIL — {len(errors)} blocking finding(s)", file=sys.stderr)
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
