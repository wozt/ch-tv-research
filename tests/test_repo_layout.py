"""Repo layout sanity tests — keep the 2026-12 reorganization honest.

- every publish-allowlist pattern must match at least one git-tracked file
  (stale paths silently publish nothing)
- required top-level dirs/files exist
- secrets stay out of the allowlist
"""

import fnmatch
import subprocess
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def tracked_files() -> list[str]:
    out = subprocess.run(
        ["git", "ls-files"], cwd=ROOT, capture_output=True, text=True, check=True
    ).stdout
    return [l for l in out.splitlines() if l]


def allowlist_patterns() -> list[str]:
    pats = []
    for line in (ROOT / "publish-allowlist.txt").read_text().splitlines():
        line = line.strip()
        if line and not line.startswith("#"):
            pats.append(line)
    return pats


class RepoLayoutTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.files = tracked_files()

    def test_required_layout_exists(self):
        for rel in [
            "analysis/README.md",
            "analysis/audio_play",
            "analysis/video_decoding",
            "analysis/video_display",
            "analysis/input",
            "analysis/ssh",
            "analysis/secureboot",
            "analysis/env",
            "analysis/stock",
            "analysis/research",
            "secret",
            "tools/envfix",
            "tools/uartlog",
            "tools/phoneblock",
            "tools/irserv",
            "tools/tvtool/tvctl.py",
            "DEADEND-MISTAKE.md",
            "AGENTS.md",
        ]:
            self.assertTrue((ROOT / rel).exists(), f"missing {rel}")

    def test_allowlist_patterns_match_real_files(self):
        unmatched = []
        for pat in allowlist_patterns():
            if not any(fnmatch.fnmatch(f, pat) for f in self.files):
                unmatched.append(pat)
        self.assertEqual(unmatched, [], f"allowlist patterns match nothing: {unmatched}")

    def test_no_secret_paths_in_allowlist(self):
        for pat in allowlist_patterns():
            for banned in ("secret/", "tvtree/", "backup_02_12_2026/",
                           "rootfs-research/", "buildenv/", ".env"):
                self.assertNotIn(banned, pat, f"{pat} would publish {banned}")

    def test_gitignore_covers_local_only_dirs(self):
        gi = (ROOT / ".gitignore").read_text()
        for d in ("backup_02_12_2026/", "tvtree/", "rootfs-research/",
                  "secret/.env", "buildenv/"):
            self.assertIn(d, gi, f".gitignore missing {d}")


if __name__ == "__main__":
    unittest.main()
