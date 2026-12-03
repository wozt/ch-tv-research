#!/usr/bin/env python3
"""Blocking tests for the public-repo publish pipeline.

Proves that fake secrets, dumps and non-allowlisted files can NEVER reach
the public tree. Uses throwaway git repos in tmp dirs — no network, no
real secrets (all fixtures are synthetic).
"""

import os
import subprocess
import sys
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PUB = os.path.join(ROOT, "scripts", "publish-github.py")
AUDIT = os.path.join(ROOT, "scripts", "audit-publication.py")
sys.path.insert(0, os.path.join(ROOT, "scripts"))
import publish_rules as rules  # noqa: E402

FAKE_JWT = ("eyJhbGciOiJIUzI1NiJ9."
            "eyJzdWIiOiIxMjM0NTY3ODkwIn0."
            "SflKxwRJSMeKKF2QT4fwpMeJf36POk6yJVadQssw5c")
FAKE_MAC = "<MAC_ADDRESS>"
FAKE_SERIAL = "CHGOEM4K" + "0" * 30
FAKE_IP = "<DEVICE_IP>"
FAKE_PRIVKEY = ("-----BEGIN " + "RSA PRIVATE KEY-----\n"
                "MIIEpAIBAAKCAQEA7\n"
                "-----END " + "RSA PRIVATE KEY-----\n")
FAKE_DUMP = b"\x7fELF" + b"\x00" * 128  # fake binary payload

ALLOWLIST = """\
# test allowlist
*.md
docs/**
src/*.py
"""


def sh(args, cwd):
    return subprocess.run(args, cwd=cwd, capture_output=True, text=True)


class PublishPipelineTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="pubtest_")
        self.src = os.path.join(self.tmp, "private")
        os.makedirs(self.src)
        # git init + fake gitlab remote
        sh(["git", "init", "-b", "main"], self.src)
        sh(["git", "config", "user.email", "t@t"], self.src)
        sh(["git", "config", "user.name", "t"], self.src)
        sh(["git", "remote", "add", "origin",
            "http://gitlab.local/group/repo.git"], self.src)
        with open(os.path.join(self.src, "publish-allowlist.txt"),
                  "w") as f:
            f.write(ALLOWLIST)
        self.public = os.path.join(self.tmp, "public-repo")

    def add(self, rel, content):
        p = os.path.join(self.src, rel)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        mode = "wb" if isinstance(content, bytes) else "w"
        with open(p, mode) as f:
            f.write(content)
        sh(["git", "add", rel], self.src)

    def run_pub(self, *extra):
        return sh([sys.executable, PUB, "--src", self.src,
                   "--public-dir", self.public,
                   "--allow-any-remote",
                   "--remote-url", "https://github.com/x/y.git"] +
                  list(extra), cwd=self.src)

    # -- rule unit tests -------------------------------------------------

    def test_sanitize_mac_ip_serial_jwt(self):
        text = (f"mac {FAKE_MAC} ip {FAKE_IP} serial {FAKE_SERIAL} "
                f"jwt {FAKE_JWT} lan <DEVICE_IP> hex 0x00000000 /* <DEVICE_IP> */")
        out, applied = rules.sanitize_text(text)
        for bad in (FAKE_MAC, FAKE_IP, FAKE_SERIAL, FAKE_JWT,
                    "<DEVICE_IP>", "0x00000000 /* <DEVICE_IP> */"):
            self.assertNotIn(bad, out)
        self.assertIn("<MAC_ADDRESS>", out)
        self.assertIn("<DEVICE_IP>", out)
        self.assertIn("<TOKEN>", out)
        self.assertIn("<DEVICE_SERIAL>", out)

    def test_sanitize_password_and_vendor_key(self):
        text = ("password `<PASSWORD>` here\n"
                "key = <DEVICE_KEY>\n"
                "passphrase <REDACTED_PASSPHRASE>\n"
                'wifi_password = "<SECRET>"\n')
        out, _ = rules.sanitize_text(text)
        self.assertNotIn("<PASSWORD>`", out)
        self.assertNotIn("00 07 ff 41", out)
        self.assertNotIn("<REDACTED_PASSPHRASE>", out)
        self.assertNotIn("supersecretwifi", out)

    # -- pipeline tests --------------------------------------------------

    def test_clean_tree_passes_check(self):
        self.add("guide.md", "# test\nclean doc\n")
        self.add("docs/guide.md", "hello\n")
        self.add("src/tool.py", "print('hi')\n")
        self.add("secret.env", "TOKEN=abc")   # not allowlisted -> ignored
        r = self.run_pub("--check")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("AUDIT PASS", r.stdout)

    def test_allowlist_is_source_of_truth(self):
        self.add("guide.md", "# ok\n")
        self.add("notallowed.txt", "x")       # *.txt not in allowlist
        r = self.run_pub("--check")
        self.assertEqual(r.returncode, 0, r.stderr)
        # and the file must not be staged: verify via --list
        r = self.run_pub("--list")
        self.assertIn("guide.md", r.stdout)
        self.assertNotIn("notallowed.txt", r.stdout)

    def test_fake_jwt_in_doc_is_sanitized_not_published(self):
        self.add("guide.md", f"token was {FAKE_JWT} once\n")
        r = self.run_pub("--check")
        self.assertEqual(r.returncode, 0, r.stderr)
        # prove sanitization happened: audit a manual staging is internal;
        # instead verify the rule fired by checking stats output
        self.assertIn("jwt", r.stdout)

    def test_pem_private_key_blocks_publish(self):
        self.add("guide.md", "docs\n" + FAKE_PRIVKEY)
        r = self.run_pub("--check")
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("BLOCKED", r.stderr + r.stdout)

    def test_fake_dump_binary_excluded_by_type(self):
        self.add("docs/payload.bin", FAKE_DUMP)   # .bin forbidden ext
        self.add("guide.md", "# ok\n")
        r = self.run_pub("--check")
        self.assertEqual(r.returncode, 0, r.stderr)  # excluded, not fatal
        r = self.run_pub("--list")
        self.assertNotIn("payload.bin", r.stdout)

    def test_secret_in_allowed_binary_blocks(self):
        # PNG extension but containing a PEM -> must block
        self.add("docs/evil.png", FAKE_PRIVKEY.encode())
        self.add("guide.md", "# ok\n")
        r = self.run_pub("--check")
        self.assertNotEqual(r.returncode, 0)

    def test_symlink_rejected(self):
        self.add("guide.md", "# ok\n")
        os.symlink("guide.md", os.path.join(self.src, "docs_link.md"))
        sh(["git", "add", "docs_link.md"], self.src)
        r = self.run_pub("--check")
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("symlink", r.stderr + r.stdout)

    def test_github_source_remote_refused(self):
        # if the SOURCE repo points at github, refuse (private must be gitlab)
        sh(["git", "remote", "set-url", "origin",
            "https://github.com/wozt/ch-tv-research.git"], self.src)
        self.add("guide.md", "# ok\n")
        r = self.run_pub("--check")
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("GitHub", r.stderr)

    def test_denylist_cannot_be_published(self):
        self.add("guide.md", "# ok\n")
        self.add(".env", f"HA_TOKEN={FAKE_JWT}")
        r = self.run_pub("--check")
        self.assertEqual(r.returncode, 0)
        r = self.run_pub("--list")
        self.assertNotIn(".env", r.stdout)

    def test_audit_script_detects_leak_in_tree(self):
        d = tempfile.mkdtemp(prefix="audittree_")
        with open(os.path.join(d, "bad.md"), "w") as f:
            f.write(f"ip {FAKE_IP} mac {FAKE_MAC}\n")
        r = sh([sys.executable, AUDIT, d], cwd=d)
        self.assertNotEqual(r.returncode, 0)
        # secret values must NOT appear in the report
        self.assertNotIn(FAKE_MAC, r.stdout + r.stderr)
        self.assertNotIn(FAKE_IP, r.stdout + r.stderr)


if __name__ == "__main__":
    unittest.main()
