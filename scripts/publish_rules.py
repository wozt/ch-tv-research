#!/usr/bin/env python3
"""Shared sanitization and secret-detection rules for the public repo pipeline.

Used by scripts/publish-github.py (to produce sanitized public copies) and
scripts/audit-publication.py (to verify nothing sensitive survives).

Design rules:
  * SANITIZE_RULES rewrite sensitive *values* in text files to placeholders.
    The technical finding stays readable; the secret does not.
  * BLOCK_PATTERNS make a file ineligible for publication entirely.
  * Detection is fail-closed: anything matching a block pattern, an
    uninspectable file type, a symlink or a gitlink stops the publish.

Secret VALUES are never printed by callers — only rule names, paths and
line numbers.
"""

import os
import re

# ---------------------------------------------------------------------------
# File-type policy
# ---------------------------------------------------------------------------

# Text extensions that are always inspected as UTF-8 (lossy decode ok).
TEXT_EXTS = {
    ".md", ".txt", ".py", ".c", ".h", ".cpp", ".hpp", ".java", ".js",
    ".sh", ".bash", ".cfg", ".conf", ".ini", ".json", ".yaml", ".yml",
    ".toml", ".csv", ".tsv", ".html", ".htm", ".css", ".xml", ".s", ".S",
    ".mk", ".mk4", ".makefile", ".gitignore", ".gitattributes", ".bat",
    ".ps1", ".pl", ".rb", ".go", ".rs", ".sql", ".diff", ".patch",
}

# Binary extensions allowed to be published (our own images / synthetic media).
ALLOWED_BINARY_EXTS = {
    ".png", ".jpg", ".jpeg", ".gif", ".mp4", ".mkv", ".webm",
}

# Extensions that must never reach the public repo.
FORBIDDEN_EXTS = {
    ".so", ".bin", ".dat", ".elf", ".img", ".ko", ".ta", ".o", ".a",
    ".pyc", ".pyo", ".dmp", ".raw", ".b64", ".xz", ".gz", ".tgz", ".zip",
    ".7z", ".lz4", ".cpio", ".dtb", ".bmap", ".srec", ".swp", ".exe",
    ".dll", ".doc", ".docx", ".xlsx", ".pdf", ".ttf", ".otf", ".wav",
    ".pem", ".key", ".p12", ".pfx", ".crt", ".cer", ".der", ".keystore",
    ".class", ".jar", ".wasm", ".rom", ".fw", ".nsf", ".nib",
}

MAX_FILE_BYTES = 64 * 1024 * 1024
MAX_TEXT_BYTES = 8 * 1024 * 1024

# ---------------------------------------------------------------------------
# Denylist (checked before the allowlist)
# ---------------------------------------------------------------------------

# fnmatch-style patterns, matched against repo-relative paths.
DENY_PATTERNS = [
    # Private-only top-level files
    "tuto/**",
    ".env", ".env.*", ".mcp.json", ".gitignore", ".gitattributes",
    "AGENTS.md", "PUBLIC_SCOPE.md", "README.md",
    "tvtool_session.log", "*.log", "*.log.*",
    # Secrets / keys / dumps / firmware / TV pulls
    "secret/**", ".env", ".env.*",
    "tvtree/**", "backup_02_12_2026/**", "rootfs-research/**",
    "analysis/keys/**", "analysis/TV_KEYS.csv",
    "analysis/dump/**", "analysis/dumps/**", "analysis/backups/**",
    "analysis/firmware/**",
    "analysis/stock/stockbin/**", "analysis/stock/mslib/**",
    "analysis/stock/cusdata/**", "analysis/stock/customer/appcfg.*",
    "analysis/stock/kernel/ko/**", "analysis/stock/kernel/kallsyms.txt",
    "analysis/stock/kernel/uboot_disasm.txt",
    "analysis/cores/**", "analysis/logs/**",
    "analysis/secureboot/tee_ta/**", "analysis/secureboot/partitions/**",
    "analysis/secureboot/unbrick/*.bin", "analysis/secureboot/unbrick/*.img",
    "analysis/secureboot/unbrick/*.hex",
    "analysis/oad_deploy/**",
    "analysis/video_decoding/mmplayer/**", "analysis/video_decoding/cores/**",
    "analysis/video_decoding/netflix/**", "analysis/video_decoding/vdec/**",
    "analysis/video_display/dfb/**",
    "analysis/audio_play/utopia_audio/**",
    "analysis/input/irserv/*.so", "analysis/input/irserv/irserv",
    "analysis/ssh/sshd/dropbear*", "analysis/ssh/sshd/*.bin",
    "analysis/ssh/sshd/ttylink*", "analysis/ssh/sshd/termshim.so",
    "analysis/sdk/**", "analysis/sdk/vendor-docs/**",
    "analysis/research/qjy/**",
    "analysis/research/eMMC_partitions.xlsx",
    "analysis/secureboot/secparts/**",
    "analysis/video_display/tv_boot_report.*",
    "analysis/research/part_hashes*.txt",
    "analysis/video_display/trace_*.txt", "analysis/**/utlog_*.txt",
    # Third-party / vendor trees
    "tools/mstar-bin-tool/**", "tools/armbash/**", "tools/tvlib/**",
    "esp32-uart-relay/**",
    # Compiled artifacts inside allowed source dirs
    "tools/**/__pycache__/**", "**/__pycache__/**", "*.pyc",
    "mstar_webui/__pycache__/**",
    "tools/tvtool/tvtool_session.log*",
    "analysis/research/probes/hello", "analysis/research/probes/hello2",
    "analysis/research/probes/*.o",
]

# ---------------------------------------------------------------------------
# Sanitization rules (order matters — first match wins per position scan)
# ---------------------------------------------------------------------------
# Each rule: (name, compiled_regex, replacement). Applied to text files.
# The regexes are deliberately specific to real leaked values/classes.

SANITIZE_RULES = [
    # Private-key material must never appear; if it does, block (see BLOCK).
    # Vendor crypto key recovered during research (MStar secure store AES-128)
    ("vendor-aes-key", re.compile(
        r"00[\s\-]?07[\s\-]?ff[\s\-]?41[\s\-]?54[\s\-]?53[\s\-]?4d[\s\-]?"
        r"92[\s\-]?fc[\s\-]?55[\s\-]?aa[\s\-]?0f[\s\-]?ff[\s\-]?01[\s\-]?"
        r"10[\s\-]?e0", re.I), "<DEVICE_KEY>"),
    ("vendor-aes-key-hex", re.compile(
        r"(?<![0-9a-f])<DEVICE_KEY>(?![0-9a-f])", re.I),
        "<DEVICE_KEY>"),
    # BBC iPlayer passphrase recovered from secure store
    ("vendor-passphrase", re.compile(r"\bbc8x6vxt\b"), "<REDACTED_PASSPHRASE>"),
    # Device serial / ESNID
    ("device-serial", re.compile(r"\bCHGOEM4K[0-9A-Z]{20,}\b"), "<DEVICE_SERIAL>"),
    ("esnid-value", re.compile(
        r"(?i)(ESNID[\"'\s:=]+)[0-9A-Z]{16,}"), r"\1<DEVICE_SERIAL>"),
    # JWTs (Home Assistant etc.)
    ("jwt", re.compile(
        r"eyJ[A-Za-z0-9_-]{8,}\.[A-Za-z0-9_-]{8,}\.[A-Za-z0-9_-]{8,}"),
        "<TOKEN>"),
    # Wake-on-LAN hardcoded MAC byte array in C
    ("wol-mac-bytes", re.compile(
        r"0xC0\s*,\s*0x13\s*,\s*0x2B\s*,\s*0xEC\s*,\s*0x6B\s*,\s*0x10",
        re.I), "0x00,0x00,0x00,0x00,0x00,0x00 /* <MAC_ADDRESS> */"),
    # Any MAC address literal (text form)
    ("mac-address", re.compile(
        r"(?<![0-9A-Fa-f])(?:[0-9A-Fa-f]{2}[:-]){5}[0-9A-Fa-f]{2}"
        r"(?![0-9A-Fa-f])"), "<MAC_ADDRESS>"),
    # Chosen root password on the modified OS (keep the fact, drop the value)
    ("root-password", re.compile(
        r"(?i)\b(password|passwd|pwd)\b(\s*[`'\"]?\s*[:=]?\s*[`'\"]?)chiq\b"),
        r"\1\2<PASSWORD>"),
    # the chosen root password quoted standalone (keeps repo/filename
    # mentions like tv_chiq_key or chiq_reverse untouched)
    ("chiq-literal", re.compile(r"([`'\"])chiq([`'\"])"), r"\1<PASSWORD>\2"),
    # Generic password assignments with quoted values (code + configs)
    ("password-assignment", re.compile(
        r"(?i)\b(password|passwd|psk|wifi_password|secret_key|api_key|"
        r"access_token)\b(\s*[:=]\s*[\"'])[^\"'\n]{4,}([\"'])"),
        r"\1\2<SECRET>\3"),
    # RFC1918 LAN addresses of the research bench (docs + code defaults)
    ("lan-ip", re.compile(r"\b192\.168\.\d{1,3}\.\d{1,3}\b"), "<DEVICE_IP>"),
    ("lan-ip-hex", re.compile(r"\b0xC0A8[0-9A-Fa-f]{4}(?![0-9A-Fa-f])"),
        "0x00000000 /* <DEVICE_IP> */"),
]

# Patterns that make a whole FILE ineligible (checked on raw bytes).
def _rule(name):
    for n, _rx, _repl in SANITIZE_RULES:
        if n == name:
            return _rx
    raise KeyError(name)


BLOCK_PATTERNS = [
    ("pem-private-key", re.compile(rb"-----BEGIN [A-Z0-9 ]*PRIVATE KEY-----")),
    # literals split so this file does not match its own patterns
    ("pem-certificate", re.compile(rb"-----BEGIN " + rb"CERTIFICATE" +
                                   rb"-----")),
    ("vendor-aes-key", re.compile(_rule("vendor-aes-key").pattern.encode())),
    ("jwt", re.compile(_rule("jwt").pattern.encode())),
    ("known-serial", re.compile(rb"CHGOEM4K[0-9A-Z]{20,}")),
    ("known-mac-bytes", re.compile(
        rb"0xC0\s*,\s*0x13\s*,\s*0x2B\s*,\s*0xEC\s*,\s*0x6B\s*,\s*0x10", re.I)),
    ("wifi-psk", re.compile(rb"tutrouver" + rb"ajamais", re.I)),
]

# ---------------------------------------------------------------------------
# API
# ---------------------------------------------------------------------------

def path_denied(relpath):
    """True if relpath matches any DENY pattern."""
    import fnmatch
    rel = relpath.replace(os.sep, "/")
    for pat in DENY_PATTERNS:
        if fnmatch.fnmatch(rel, pat):
            return True
    return False


def classify_file(relpath, data):
    """Classify file content.

    Returns (kind, reason) where kind is 'text', 'binary-allowed',
    'binary-forbidden', 'empty', 'unknown'.
    """
    rel = relpath.replace(os.sep, "/")
    ext = os.path.splitext(rel)[1].lower()
    if ext in ("",):
        # extensionless: sniff
        if not data:
            return "empty", "empty file"
        if data[:4] == b"\x7fELF":
            return "binary-forbidden", "ELF binary without allowed extension"
        try:
            data.decode("utf-8")
            return "text", "extensionless text"
        except UnicodeDecodeError:
            return "binary-forbidden", "binary without allowed extension"
    if ext in FORBIDDEN_EXTS:
        return "binary-forbidden", f"forbidden extension {ext}"
    if ext in TEXT_EXTS:
        if b"\x00" in data[:8192]:
            return "binary-forbidden", f"NUL bytes in {ext} file"
        return "text", "text"
    if ext in ALLOWED_BINARY_EXTS:
        return "binary-allowed", f"allowed binary {ext}"
    return "unknown", f"unrecognized extension {ext}"


def is_probably_text(data):
    if not data:
        return True
    if b"\x00" in data[:8192]:
        return False
    try:
        data.decode("utf-8")
        return True
    except UnicodeDecodeError:
        return False


def sanitize_text(text):
    """Apply SANITIZE_RULES to text. Returns (new_text, applied_rule_names)."""
    applied = []
    for name, rx, repl in SANITIZE_RULES:
        new, n = rx.subn(repl, text)
        if n:
            applied.append(name)
            text = new
    return text, applied


def scan_bytes_for_blocks(data):
    """Return list of block rule names found in raw bytes."""
    hits = []
    for name, rx in BLOCK_PATTERNS:
        if rx.search(data):
            hits.append(name)
    return hits


def scan_text_for_leaks(text):
    """Return list of (rule_name, line_no) for patterns that survive
    sanitization — i.e. would indicate a leak. Checks block-level rules
    plus detection of still-present sensitive classes.

    Note: sanitize_text must be applied BEFORE calling this on public
    output; any hit here means sanitization missed something.
    """
    hits = []
    lines = text.split("\n")
    detectors = [
        ("pem-private-key", re.compile(r"-----BEGIN [A-Z0-9 ]*PRIVATE KEY-----")),
        ("jwt", re.compile(r"eyJ[A-Za-z0-9_-]{8,}\.[A-Za-z0-9_-]{8,}\.[A-Za-z0-9_-]{8,}")),
        ("device-serial", re.compile(r"\bCHGOEM4K[0-9A-Z]{20,}\b")),
        ("vendor-aes-key", re.compile(
            r"00[\s\-]?07[\s\-]?ff[\s\-]?41[\s\-]?54[\s\-]?53[\s\-]?4d", re.I)),
        ("mac-address", re.compile(
            r"(?<![0-9A-Fa-f])(?:[0-9A-Fa-f]{2}[:-]){5}[0-9A-Fa-f]{2}(?![0-9A-Fa-f])")),
        ("wol-mac-bytes", re.compile(
            r"0xC0\s*,\s*0x13\s*,\s*0x2B\s*,\s*0xEC\s*,\s*0x6B\s*,\s*0x10", re.I)),
        ("lan-ip", re.compile(r"\b192\.168\.\d{1,3}\.\d{1,3}\b")),
        ("lan-ip-hex", re.compile(r"\b0xC0A8[0-9A-Fa-f]{4}(?![0-9A-Fa-f])")),
        ("password-literal", re.compile(
            r"(?i)\b(password|passwd|psk)\b\s*[:=]\s*[\"'][^\"'\n<][^\"'\n]{3,}[\"']")),
        ("chiq-literal", re.compile(r"[`'\"]chiq[`'\"]")),
    ]
    for i, line in enumerate(lines, 1):
        for name, rx in detectors:
            if rx.search(line):
                hits.append((name, i))
    return hits
