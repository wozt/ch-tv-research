# PUBLISHING.md — dual GitLab/GitHub publication mechanism

Internal documentation of the public-repo pipeline. The public repository
is <https://github.com/wozt/ch-tv-research>; the private working repo
stays on the self-hosted GitLab (`origin`).

## Architecture

```
private repo (GitLab, full history, everything)
        │
        │  scripts/publish-github.py
        │  1. git ls-files  → tracked files only
        │  2. publish-allowlist.txt → positive selection
        │  3. scripts/publish_rules.py DENY_PATTERNS → hard excludes
        │  4. classify: text → sanitize_text() → leak scan
        │               binary → block-pattern scan
        │  5. public/ overlay (README.md etc.)
        │  6. .gitignore.github → .gitignore
        ▼
   staging dir (temp)
        │
        │  scripts/audit-publication.py  (fail-closed)
        │  + gitleaks if installed
        ▼
   public-repo/  ← fresh `git init`, INDEPENDENT history
        │
        │  git push origin main → github.com/wozt/ch-tv-research
        ▼
```

Key invariant: **no private commit is ever an ancestor of a public
commit.** `public-repo/` is a separate `git init`; nothing is mirrored,
no `.git` is copied, no tags/branches propagate.

## Files

| File | Role |
|---|---|
| `publish-allowlist.txt` | Source of truth: fnmatch patterns of publishable paths. Anything not matched is never published. |
| `.gitignore.github` | Becomes the public repo's `.gitignore` (defense in depth). |
| `scripts/publish_rules.py` | Shared rules: file-type policy, denylist, sanitization regexes, block patterns, leak detectors. |
| `scripts/audit-publication.py` | Audits any tree (used on staging): symlinks, types, PEM/JWT/MAC/IP/serial/password leaks. Never prints secret values. |
| `scripts/publish-github.py` | Orchestrator: `--dry-run`, `--check`, `--publish`, `--list`. |
| `public/` | Overlay of authored public-only files (currently `README.md`). |
| `tests/test_publish_github.py` | 12 blocking tests with fake secrets/dumps. |
| `.git/hooks/pre-push` | Refuses any push whose remote URL contains github.com. |

## Commands

```sh
python3 scripts/publish-github.py --list        # what would be published
python3 scripts/publish-github.py --dry-run     # build + audit, no commit
python3 scripts/publish-github.py --check       # same, exit status for CI
python3 scripts/publish-github.py --publish     # audit → commit → push
python3 scripts/audit-publication.py public-repo   # re-audit the public tree
python3 -m unittest tests.test_publish_github    # blocking tests
```

## Fail-closed guarantees

- Only `git ls-files` (tracked) content is considered; untracked strays
  can never leak in.
- A file matching the allowlist but containing an unsanitizable secret
  (PEM key/cert, unknown pattern) aborts the whole publish.
- Sanitizer is verified: after `sanitize_text()`, `scan_text_for_leaks()`
  must return zero hits or the publish aborts.
- The staged tree is audited before commit; audit errors abort.
- If `gitleaks` is installed it also scans the staged tree; findings
  abort. (Currently not installed → internal scanner only.)
- Remote validation: publish refuses if the public repo's `origin` is not
  github.com, and refuses entirely if the SOURCE repo's origin is GitHub.
- `pre-push` hook on the private repo blocks any direct push to GitHub.

## Sanitization policy

Applied to every published text file (placeholders, values never shown):

- MAC addresses → `<MAC_ADDRESS>`
- RFC1918 LAN IPs (`192.168.x.x`) and hex forms → `<DEVICE_IP>`
- Device serial / ESNID → `<DEVICE_SERIAL>`
- Vendor keys recovered during research → `<DEVICE_KEY>` / `<REDACTED_PASSPHRASE>`
- JWTs → `<TOKEN>`; password assignments → `<SECRET>`
- The chosen root password `<PASSWORD>` (quoted or after password/pwd) → `<PASSWORD>`

Note: `~/.ssh/tv_chiq_key` is a *filename convention*, not a secret — it
stays. IPs inside source code become placeholders; public users must
configure their own device IP (documented in the public README).

## Residual risks

- Regex sanitization is best-effort: a secret shape not covered by
  `SANITIZE_RULES`/`scan_text_for_leaks` could pass. Mitigation: gitleaks
  when available + manual review of `--dry-run` output + audit script.
- Historical private commits may still contain secrets — they are never
  published (independent history), but the private repo must stay private.
- `public-repo/` lives inside the private working dir; it is gitignored
  and must never be pushed to GitLab.
