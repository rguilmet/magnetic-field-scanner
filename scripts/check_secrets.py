#!/usr/bin/env python3
"""
check_secrets.py - Canonical Pre-Push and Pre-Commit Secrets & Privacy Scanner
for Field_Instrument_Core, derived Field Instruments, Linux SBC gateways,
Android companions, and Cloud/Web repositories.

Scans tracked repository files and outgoing Git commit diffs to prevent accidental
exposure of personally identifiable information (PII), private radio callsigns,
private coordinates, hostnames, RFC1918/Tailscale IPs, local user paths,
SSH keys, and Cloud/IoT credentials (GCP/Firebase, Cloudflare, Azure, AWS,
MQTT/NTRIP/Bearer) before pushing.

Generic security patterns are public and versioned. Project-specific private tokens,
patterns, and forbidden filenames are loaded dynamically from an unversioned
.secrets.local file in the repository root.
"""

import argparse
import json
import os
import re
import subprocess
import sys

__filename__ = os.path.basename(__file__)
__version__ = "v2.0.0"

# Generic forbidden exact filenames that must never be committed to public repositories
DEFAULT_FORBIDDEN_FILENAMES = {
    ".secrets.local",
    "google-services.json",
    "GoogleService-Info.plist",
    "firebase_options.dart",
    ".dev.vars",
    "terraform.tfstate",
    "terraform.tfstate.backup",
    "id_rsa",
    "id_ed25519",
    "id_ecdsa",
    "id_dsa",
}

# Generic forbidden filename/path patterns: (compiled_regex, reason, match_target: "basename"|"path")
DEFAULT_FORBIDDEN_FILENAME_PATTERNS = [
    (
        re.compile(r"^\.env(?:\.(?!(?:example|sample|template|dist)$).+)?$", re.IGNORECASE),
        "Environment secrets file (.env*)",
        "basename",
    ),
    (
        re.compile(r"^\.dev\.vars(?:\.(?!(?:example|sample|template)$).+)?$", re.IGNORECASE),
        "Cloudflare Wrangler local secrets file (.dev.vars*)",
        "basename",
    ),
    (
        re.compile(r"\.tfstate(?:\.backup)?$", re.IGNORECASE),
        "Terraform state file (may contain plaintext secrets)",
        "basename",
    ),
    (
        re.compile(r"^wrangler(?:\.[^.]+)?\.secrets?(?:\.(?:json|toml|txt|env))?$", re.IGNORECASE),
        "Cloudflare Wrangler secret dump file",
        "basename",
    ),
    (
        re.compile(r"(?:^|/)etc/default/(?!.*\.(?:example|sample|template)$)[^/]+$", re.IGNORECASE),
        "Linux /etc/default/* runtime environment file",
        "path",
    ),
]

# Generic forbidden regex patterns and descriptive reasons for file content
DEFAULT_FORBIDDEN_PATTERNS = [
    # Cryptographic / SSH private keys
    (
        re.compile(r"-----BEGIN (?:(?:RSA|OPENSSH|DSA|EC|PGP|ENCRYPTED) )?PRIVATE KEY-----"),
        "Cryptographic / SSH private key block",
    ),
    (re.compile(r"PuTTY-User-Key-File-[23]:"), "PuTTY SSH private key file"),
    # GitHub tokens
    (re.compile(r"\b(?:ghp|gho|ghu|ghs|ghr)_[A-Za-z0-9_]{36}\b"), "GitHub Personal Access Token (classic)"),
    (re.compile(r"\bgithub_pat_[A-Za-z0-9_]{82}\b"), "GitHub Personal Access Token (fine-grained)"),
    # Local Windows user paths & URIs
    (re.compile(r"file:///[A-Za-z]:[/\\]Users[/\\]", re.IGNORECASE), "Absolute Windows user file URI"),
    (
        re.compile(r"[A-Za-z]:[/\\]Users[/\\](?!<)[A-Za-z0-9_-]+[/\\]", re.IGNORECASE),
        "Absolute Windows user directory path",
    ),
    # GCP / Firebase
    (re.compile(r"\bAIza[0-9A-Za-z_-]{35}\b"), "Google Cloud / Firebase API key"),
    (re.compile(r'"type"\s*:\s*"service_account"'), "GCP service-account JSON credential block"),
    (re.compile(r'"private_key_id"\s*:\s*"[0-9a-f]{32,64}"', re.IGNORECASE), "GCP service-account private_key_id"),
    (re.compile(r"\bGOCSPX-[A-Za-z0-9_-]{20,40}\b"), "Google OAuth client secret (GOCSPX)"),
    (
        re.compile(
            r'"client_secret"\s*:\s*"(?!(?:YOUR_|<|CHANGE_ME|REPLACE|PLACEHOLDER|EXAMPLE|DUMMY|TEST|sample|""))[A-Za-z0-9._-]{12,}"',
            re.IGNORECASE,
        ),
        "OAuth client_secret value in JSON",
    ),
    # Cloudflare
    (
        re.compile(
            r"(?:CLOUDFLARE_API_TOKEN|CF_API_TOKEN|CF_API_KEY|CLOUDFLARE_API_KEY|CLOUDFLARE_GLOBAL_API_KEY|CLOUDFLARE_TUNNEL_TOKEN|CF_TUNNEL_TOKEN|CLOUDFLARE_R2_SECRET_ACCESS_KEY|R2_SECRET_ACCESS_KEY)\s*[:=]\s*['\"]?(?!(?:YOUR_|<|CHANGE_ME|REPLACE|PLACEHOLDER|EXAMPLE|DUMMY|TEST|\$|\$\{))[A-Za-z0-9_/+=-]{24,}['\"]?",
            re.IGNORECASE,
        ),
        "Cloudflare API / Tunnel / R2 credential",
    ),
    (re.compile(r"\beyJhIjoi[A-Za-z0-9_-]{40,}={0,2}\b"), "Cloudflare Tunnel token (base64 credentials)"),
    (re.compile(r"\bv1\.0-[0-9a-f]{24}-[0-9a-f]{146}\b"), "Cloudflare Origin CA key"),
    # AWS
    (re.compile(r"\b(?:AKIA|ASIA|ABIA|ACCA)[0-9A-Z]{16}\b"), "AWS Access Key ID (long-term or STS)"),
    (
        re.compile(
            r"(?:AWS_SECRET_ACCESS_KEY|aws_secret_access_key)\s*[:=]\s*['\"]?(?!(?:YOUR_|<|CHANGE_ME|REPLACE|PLACEHOLDER|EXAMPLE|DUMMY|TEST|\$|\$\{))[A-Za-z0-9/+=]{40}['\"]?"
        ),
        "AWS Secret Access Key",
    ),
    (
        re.compile(
            r"(?:AWS_SESSION_TOKEN|aws_session_token)\s*[:=]\s*['\"]?(?!(?:YOUR_|<|CHANGE_ME|REPLACE|PLACEHOLDER|EXAMPLE|DUMMY|TEST|\$|\$\{))[A-Za-z0-9/+=]{64,}['\"]?"
        ),
        "AWS STS Session Token",
    ),
    # Azure
    (
        re.compile(
            r"DefaultEndpointsProtocol=https?;AccountName=[^;\s]+;AccountKey=[A-Za-z0-9+/=]{20,}",
            re.IGNORECASE,
        ),
        "Azure Storage connection string with AccountKey",
    ),
    (
        re.compile(r"[?&]sv=\d{4}-\d{2}-\d{2}&[^ \t\r\n\"']*sig=[A-Za-z0-9%+/=]{20,}", re.IGNORECASE),
        "Azure Shared Access Signature (SAS) token",
    ),
    (re.compile(r"SharedAccessKey=[A-Za-z0-9+/=]{32,}"), "Azure SharedAccessKey credential"),
    (
        re.compile(
            r"(?:AZURE_CLIENT_SECRET|AZURE_STORAGE_KEY)\s*[:=]\s*['\"]?(?!(?:YOUR_|<|CHANGE_ME|REPLACE|PLACEHOLDER|EXAMPLE|DUMMY|TEST|\$|\$\{))[A-Za-z0-9~._+/=-]{20,}['\"]?",
            re.IGNORECASE,
        ),
        "Azure credential secret assignment",
    ),
    # Linux SBC / IoT Edge & Instrument Configs
    (
        re.compile(
            r'"wifi_password":\s*"(?!(?:Your-Password-Here|YourWiFiPassword|Your_PASSWORD|sample_password|""))[^"]+"',
            re.IGNORECASE,
        ),
        "Non-placeholder Wi-Fi password in JSON config",
    ),
    (
        re.compile(
            r'"(?:ntrip_password|mqtt_password|mqtt_token|remote_cmd_token|bearer_token|api_token)"\s*:\s*"(?!(?:Your-Password-Here|Your_PASSWORD|Your_TOKEN|sample_password|CHANGE_ME|<|YOUR_|PLACEHOLDER|EXAMPLE|DUMMY|\*+|""))[^"]{4,}"',
            re.IGNORECASE,
        ),
        "Non-placeholder IoT/NTRIP/MQTT/API credential in JSON config",
    ),
    (
        re.compile(
            r"(?:^|[\s;])(?:export\s+)?(?:NTRIP_PASS(?:WORD)?|MQTT_PASS(?:WORD)?|MQTT_TOKEN|WIFI_PASS(?:WORD)?|REMOTE_CMD_TOKEN|FIC_TOKEN|E220_CRYPT_KEY|SSH_PASS(?:WORD)?|DB_PASSWORD)\s*=\s*['\"]?(?!(?:['\"]?(?:\s|$|#)|YOUR[_-]|<|CHANGE[_-]?ME|REPLACE|PLACEHOLDER|EXAMPLE|SAMPLE|DUMMY|TEST|\*+|\$|xxx|changeme|password\b|secret\b))[A-Za-z0-9!@#$%^&*._~:/+-]{4,}['\"]?",
            re.IGNORECASE,
        ),
        "Hardcoded edge/IoT credential in shell or /etc/default/* export",
    ),
    (
        re.compile(
            r"\bAuthorization\s*:\s*Bearer\s+(?!(?:YOUR[_-]|<|\$|\$\{|CHANGE[_-]?ME|REPLACE|PLACEHOLDER|EXAMPLE|SAMPLE|TOKEN\b|\*+|xxx))[A-Za-z0-9._~+/=-]{16,}\b",
            re.IGNORECASE,
        ),
        "Hardcoded HTTP Bearer token",
    ),
    (
        re.compile(
            r"\b(?:mqtts?|ntrips?|rtsp|amqps?|rediss?|postgres(?:ql)?|mongodb(?:\+srv)?)://[^/\s:@\"']+:(?!(?:YOUR[_-]|<|CHANGE[_-]?ME|REPLACE|PLACEHOLDER|EXAMPLE|SAMPLE|PASS(?:WORD)?@|\*+|xxx))[^/\s@\"']{4,}@(?!(?:example\.com|localhost|127\.0\.0\.1|<))[^/\s\"']+",
            re.IGNORECASE,
        ),
        "URI with embedded credentials (MQTT/NTRIP/DB)",
    ),
    (
        re.compile(
            r"\b(?:10\.(?:25[0-5]|2[0-4]\d|1?\d?\d)\.(?:25[0-5]|2[0-4]\d|1?\d?\d)\.(?:25[0-5]|2[0-4]\d|1?\d?\d)|172\.(?:1[6-9]|2\d|3[01])\.(?:25[0-5]|2[0-4]\d|1?\d?\d)\.(?:25[0-5]|2[0-4]\d|1?\d?\d)|192\.168\.(?!4\.[01]\b)(?:25[0-5]|2[0-4]\d|1?\d?\d)\.(?:25[0-5]|2[0-4]\d|1?\d?\d)|100\.(?:6[4-9]|[7-9]\d|1[01]\d|12[0-7])\.(?:25[0-5]|2[0-4]\d|1?\d?\d)\.(?:25[0-5]|2[0-4]\d|1?\d?\d))\b"
        ),
        "Private RFC1918 or Tailscale/CGNAT IPv4 address",
    ),
    (
        re.compile(
            r"\b[a-zA-Z0-9](?:[a-zA-Z0-9-]{0,61}[a-zA-Z0-9])?\.(?:lan|home|home\.arpa|internal|corp|localdomain|ts\.net)\b",
            re.IGNORECASE,
        ),
        "Private LAN / corporate / Tailscale hostname",
    ),
    (
        re.compile(
            r"\b(?:ssh|scp|sftp)\s+(?:-[A-Za-z0-9]+\s+(?:\S+\s+)?)*[a-zA-Z0-9._-]+@(?!(?:example\.com|example\.org|localhost|<|YOUR_|host\b|server\b|pi-host\b|device\b))[a-zA-Z0-9.-]+\.[a-zA-Z]{2,}\b",
            re.IGNORECASE,
        ),
        "SSH/SCP command with concrete remote user@hostname",
    ),
]

# File patterns or paths to skip from content scanning (relative to repo root)
DEFAULT_EXCLUDED_FILES = {
    os.path.normpath("scripts/check_secrets.py"),
    os.path.normpath("sample.secrets.local"),
    os.path.normpath(".secrets.local"),
    os.path.normpath("extras/project_template/scripts/check_secrets.py"),
    os.path.normpath("extras/project_template/sample.secrets.local"),
    os.path.normpath(".git"),
}


def get_repo_root():
    """Find the root directory of the Git repository."""
    try:
        out = subprocess.check_output(
            ["git", "rev-parse", "--show-toplevel"],
            stderr=subprocess.PIPE,
            universal_newlines=True,
            encoding="utf-8",
            errors="replace",
        ).strip()
        return out
    except Exception:
        return os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))


def load_local_secrets_config(repo_root, custom_config_path=None):
    """
    Load user-specific private tokens, regex patterns, and forbidden filenames from
    .secrets.local if present in repo_root.
    Returns tuple: (extra_filenames, extra_patterns, extra_exclusions).
    """
    config_path = custom_config_path if custom_config_path else os.path.join(repo_root, ".secrets.local")

    extra_filenames = set()
    extra_patterns = []
    extra_exclusions = set()

    if not os.path.isfile(config_path):
        print(f"[*] No local secrets config found at {os.path.basename(config_path)}. Using generic security rules.")
        return extra_filenames, extra_patterns, extra_exclusions

    try:
        with open(config_path, "r", encoding="utf-8") as f:
            data = json.load(f)

        tokens = data.get("forbidden_tokens", [])
        for token in tokens:
            if not isinstance(token, str) or not token.strip():
                continue
            token_clean = token.strip()
            if token_clean.isalnum():
                regex = re.compile(rf"\b{re.escape(token_clean)}\b", re.IGNORECASE)
            else:
                regex = re.compile(re.escape(token_clean), re.IGNORECASE)
            extra_patterns.append((regex, f"Local private token ({token_clean})"))

        patterns = data.get("forbidden_patterns", [])
        for item in patterns:
            if isinstance(item, str) and item.strip():
                regex = re.compile(item.strip(), re.IGNORECASE)
                extra_patterns.append((regex, f"Local private pattern ({item.strip()})"))
            elif isinstance(item, dict):
                pattern_str = item.get("pattern", "")
                if not pattern_str:
                    continue
                desc = item.get("description", f"Local private pattern ({pattern_str})")
                flags = re.IGNORECASE if item.get("case_insensitive", True) else 0
                regex = re.compile(pattern_str, flags)
                extra_patterns.append((regex, desc))

        filenames = data.get("forbidden_filenames", [])
        for fname in filenames:
            if isinstance(fname, str) and fname.strip():
                extra_filenames.add(fname.strip())

        exclusions = data.get("excluded_files", [])
        for excl in exclusions:
            if isinstance(excl, str) and excl.strip():
                extra_exclusions.add(os.path.normpath(excl.strip()))

        print(
            f"[*] Loaded local secrets config from {os.path.basename(config_path)}: "
            f"{len(tokens)} token(s), {len(patterns)} pattern(s), {len(filenames)} forbidden filename(s)."
        )

    except Exception as e:
        print(f"[WARN] Error reading local secrets config {config_path}: {e}")

    return extra_filenames, extra_patterns, extra_exclusions


def get_tracked_files(repo_root):
    """Return a list of all tracked files in git."""
    try:
        out = subprocess.check_output(
            ["git", "ls-files"],
            cwd=repo_root,
            stderr=subprocess.PIPE,
            universal_newlines=True,
            encoding="utf-8",
            errors="replace",
        )
        return [os.path.normpath(line.strip()) for line in out.splitlines() if line.strip()]
    except Exception as e:
        print(f"[WARN] Unable to run 'git ls-files': {e}")
        return []


def check_forbidden_filename(rel_path, forbidden_filenames, forbidden_filename_patterns=None, excluded_files=None):
    """
    Check whether a repository-relative path matches a forbidden filename or path pattern.
    Returns descriptive reason string if forbidden, else None.
    """
    norm_rel = os.path.normpath(rel_path)
    rel_posix = norm_rel.replace("\\", "/")
    basename = os.path.basename(norm_rel)

    # .secrets.local must never be exempted from filename tracking checks
    if basename != ".secrets.local" and excluded_files and norm_rel in excluded_files:
        return None

    if basename in forbidden_filenames:
        return f"Forbidden file tracked by Git: {rel_path}"

    patterns = DEFAULT_FORBIDDEN_FILENAME_PATTERNS if forbidden_filename_patterns is None else forbidden_filename_patterns
    for pattern, reason, target in patterns:
        candidate = basename if target == "basename" else rel_posix
        if pattern.search(candidate):
            return f"{reason}: {rel_path}"

    return None


def scan_file(filepath, repo_root, forbidden_patterns, excluded_files):
    """Scan a single file for forbidden patterns. Returns list of (line_num, reason, line_text)."""
    rel_path = os.path.normpath(os.path.relpath(filepath, repo_root))
    if rel_path in excluded_files or rel_path.startswith(".git"):
        return []

    ext = os.path.splitext(filepath)[1].lower()
    if ext in [
        ".png", ".jpg", ".jpeg", ".pdf", ".zip", ".tar", ".gz", ".pyc",
        ".bin", ".ico", ".par", ".asm", ".psm", ".dwg", ".dxf", ".step", ".stp", ".stl",
    ]:
        return []

    violations = []
    try:
        with open(filepath, "r", encoding="utf-8", errors="replace") as f:
            for line_num, line in enumerate(f, 1):
                for pattern, reason in forbidden_patterns:
                    if pattern.search(line):
                        violations.append((line_num, reason, line.strip()))
    except Exception as e:
        print(f"[WARN] Error reading {rel_path}: {e}")

    return violations


def check_git_tracked_secrets(
    repo_root,
    forbidden_filenames,
    forbidden_patterns,
    excluded_files,
    forbidden_filename_patterns=None,
):
    """Scan all tracked files in git for secrets and forbidden terms."""
    tracked_files = get_tracked_files(repo_root)
    total_violations = 0

    print(f"[*] Scanning {len(tracked_files)} tracked files for private data & secrets...")

    for rel_path in tracked_files:
        fname_reason = check_forbidden_filename(
            rel_path,
            forbidden_filenames,
            forbidden_filename_patterns=forbidden_filename_patterns,
            excluded_files=excluded_files,
        )
        if fname_reason:
            total_violations += 1
            print(f"  [FAIL] {fname_reason}")

    for rel_path in tracked_files:
        full_path = os.path.join(repo_root, rel_path)
        if not os.path.isfile(full_path):
            continue

        violations = scan_file(full_path, repo_root, forbidden_patterns, excluded_files)
        if violations:
            total_violations += len(violations)
            for line_num, reason, line_text in violations:
                snippet = line_text[:90] + ("..." if len(line_text) > 90 else "")
                print(f"  [FAIL] {rel_path}:{line_num}: {reason}")
                print(f"         > {snippet}")

    return total_violations


def check_unpushed_commits(
    repo_root,
    forbidden_patterns,
    excluded_files=None,
    forbidden_filenames=None,
    forbidden_filename_patterns=None,
):
    """Check outgoing commit diffs against remote tracking branch (or origin/main fallback)."""
    total_violations = 0
    excl = DEFAULT_EXCLUDED_FILES if excluded_files is None else excluded_files
    fnames = DEFAULT_FORBIDDEN_FILENAMES if forbidden_filenames is None else forbidden_filenames
    try:
        out = subprocess.check_output(
            ["git", "rev-parse", "--abbrev-ref", "--symbolic-full-name", "@{u}"],
            cwd=repo_root,
            stderr=subprocess.PIPE,
            universal_newlines=True,
            encoding="utf-8",
            errors="replace",
        ).strip()
        upstream = out if out else "origin/main"
    except Exception:
        upstream = "origin/main"

    try:
        diff_out = subprocess.check_output(
            ["git", "diff", f"{upstream}..HEAD"],
            cwd=repo_root,
            stderr=subprocess.PIPE,
            universal_newlines=True,
            encoding="utf-8",
            errors="replace",
        )
    except Exception:
        return 0

    if not diff_out:
        return 0

    print(f"[*] Scanning unpushed commits against {upstream}...")
    current_file = "unknown"
    for line in diff_out.splitlines():
        if line.startswith("+++ b/"):
            current_file = line[6:].strip()
            fname_reason = check_forbidden_filename(
                current_file,
                fnames,
                forbidden_filename_patterns=forbidden_filename_patterns,
                excluded_files=excl,
            )
            if fname_reason:
                total_violations += 1
                print(f"  [FAIL] Unpushed commit file violation: {fname_reason}")
            continue
        if os.path.normpath(current_file) in excl:
            continue
        if line.startswith("+") and not line.startswith("+++"):
            added_text = line[1:]
            for pattern, reason in forbidden_patterns:
                if pattern.search(added_text):
                    total_violations += 1
                    snippet = added_text[:90] + ("..." if len(added_text) > 90 else "")
                    print(f"  [FAIL] Unpushed commit in {current_file}: {reason}")
                    print(f"         > {snippet}")

    return total_violations


def main():
    print(f"=== {__filename__} {__version__} ===")
    parser = argparse.ArgumentParser(description="Scan repository for secrets and sensitive terms.")
    parser.add_argument("--commits-only", action="store_true", help="Scan only outgoing unpushed commits")
    parser.add_argument("--config", type=str, default=None, help="Path to custom secrets config JSON file")
    args = parser.parse_args()

    repo_root = get_repo_root()
    extra_filenames, extra_patterns, extra_exclusions = load_local_secrets_config(repo_root, args.config)

    forbidden_filenames = DEFAULT_FORBIDDEN_FILENAMES.union(extra_filenames)
    forbidden_patterns = list(DEFAULT_FORBIDDEN_PATTERNS) + extra_patterns
    excluded_files = DEFAULT_EXCLUDED_FILES.union(extra_exclusions)

    violations = 0
    if args.commits_only:
        violations += check_unpushed_commits(
            repo_root,
            forbidden_patterns,
            excluded_files=excluded_files,
            forbidden_filenames=forbidden_filenames,
        )
    else:
        violations += check_git_tracked_secrets(
            repo_root,
            forbidden_filenames,
            forbidden_patterns,
            excluded_files,
        )
        violations += check_unpushed_commits(
            repo_root,
            forbidden_patterns,
            excluded_files=excluded_files,
            forbidden_filenames=forbidden_filenames,
        )

    print("-" * 60)
    if violations > 0:
        print(f"[REJECT] Pre-Push Check FAILED: {violations} violation(s) found.")
        print("Please scrub sensitive data before pushing to public repository.")
        sys.exit(1)
    else:
        print("[PASS] 100% CLEAN. No secrets or private tokens detected.")
        sys.exit(0)


if __name__ == "__main__":
    main()
