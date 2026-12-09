#!/usr/bin/env python3
"""Configure and build a Crystal OS deployment profile in an isolated directory."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys


ROOT = Path(__file__).resolve().parents[1]


def write_deployment_manifest(
    build_dir: Path,
    target: str,
    mode: str,
    app: str | None,
    firmware_version: str,
    source_revision: str,
    source_dirty: bool,
) -> Path:
    """Write reviewable, unsigned metadata beside the built firmware image."""
    image = build_dir / "crystal_os.bin"
    if not image.is_file():
        raise FileNotFoundError(f"Expected firmware image was not produced: {image}")

    manifest = {
        "schema": 1,
        "firmware_version": firmware_version,
        "target": target,
        "mode": mode,
        "kiosk_app": app if mode == "kiosk" else None,
        "source_revision": source_revision,
        "source_dirty": source_dirty,
        "image": image.name,
        "image_sha256": hashlib.sha256(image.read_bytes()).hexdigest(),
        "kiosk_status": "experimental" if mode == "kiosk" else None,
        "signed": False,
    }
    output = build_dir / "deployment.json"
    temporary = output.with_suffix(".json.tmp")
    temporary.write_text(json.dumps(manifest, indent=2, sort_keys=True) + "\n")
    temporary.replace(output)
    return output


def set_sdkconfig_value(path: Path, key: str, value: str | None) -> None:
    lines = path.read_text().splitlines()
    pattern = re.compile(rf"^(?:CONFIG_{re.escape(key)}=.*|# CONFIG_{re.escape(key)} is not set)$")
    replacement = f"CONFIG_{key}={value}" if value is not None else f"# CONFIG_{key} is not set"
    for index, line in enumerate(lines):
        if pattern.match(line):
            lines[index] = replacement
            break
    else:
        lines.append(replacement)
    path.write_text("\n".join(lines) + "\n")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--target", choices=("esp32s3", "esp32p4"), required=True)
    parser.add_argument("--mode", choices=("personal", "kiosk"), required=True)
    parser.add_argument("--app", help="Kiosk app ID, required when --mode=kiosk")
    parser.add_argument("--build-dir", type=Path, help="Separate build directory (defaults under build/profiles)")
    args = parser.parse_args()

    if args.mode == "kiosk" and not args.app:
        parser.error("--app is required for --mode=kiosk")
    if args.mode == "personal" and args.app:
        parser.error("--app is only valid for --mode=kiosk")
    if args.app and not re.fullmatch(r"[a-z0-9_]+", args.app):
        parser.error("--app must contain lowercase letters, digits, and underscores")

    idf = shutil.which("idf.py")
    if idf is None:
        print("idf.py is not on PATH; activate the intended ESP-IDF environment first", file=sys.stderr)
        return 2

    profile_name = f"{args.target}-{args.mode}" + (f"-{args.app}" if args.app else "")
    build_dir = args.build_dir or ROOT / "build" / "profiles" / profile_name
    build_dir = build_dir.expanduser().resolve()
    build_dir.mkdir(parents=True, exist_ok=True)
    sdkconfig = build_dir / "sdkconfig"
    env = os.environ.copy()
    env["IDF_TARGET"] = args.target

    command = [idf, "-C", str(ROOT), "-B", str(build_dir), "-D", f"SDKCONFIG={sdkconfig}"]
    if not sdkconfig.exists():
        subprocess.run(command + ["set-target", args.target], check=True, env=env)
    else:
        current = re.search(r'^CONFIG_IDF_TARGET="([^"]+)"$', sdkconfig.read_text(), re.MULTILINE)
        if current is None or current.group(1) != args.target:
            print(f"{sdkconfig} targets {current.group(1) if current else 'an unknown target'}; use a new build directory", file=sys.stderr)
            return 2

    set_sdkconfig_value(sdkconfig, "CRYSTAL_MODE_PERSONAL", "y" if args.mode == "personal" else None)
    set_sdkconfig_value(sdkconfig, "CRYSTAL_MODE_KIOSK", "y" if args.mode == "kiosk" else None)
    if args.mode == "kiosk":
        set_sdkconfig_value(sdkconfig, "CRYSTAL_KIOSK_APP", f'"{args.app}"')

    # Normal profile builds always disable developer fault injection, including
    # when reusing a directory previously used for kiosk recovery tests.
    command.extend(["-D", "CRYSTAL_KIOSK_FAILURE_TEST=none"])
    subprocess.run(command + ["reconfigure"], check=True, env=env)
    subprocess.run(command + ["build"], check=True, env=env)
    project_file = (ROOT / "CMakeLists.txt").read_text()
    version_match = re.search(
        r"project\s*\(\s*crystal_os\s+VERSION\s+([^\s)]+)",
        project_file,
        re.IGNORECASE,
    )
    if version_match is None:
        print("Could not read firmware version from root CMakeLists.txt", file=sys.stderr)
        return 2
    revision = subprocess.run(
        ["git", "rev-parse", "HEAD"], cwd=ROOT, check=True,
        capture_output=True, text=True,
    ).stdout.strip()
    dirty = subprocess.run(
        ["git", "status", "--porcelain", "--untracked-files=no"], cwd=ROOT,
        check=True, capture_output=True, text=True,
    ).stdout.strip() != ""
    try:
        manifest = write_deployment_manifest(
            build_dir, args.target, args.mode, args.app,
            version_match.group(1), revision, dirty,
        )
    except (OSError, ValueError) as error:
        print(f"Could not write deployment metadata: {error}", file=sys.stderr)
        return 2
    print(f"Built {args.target} {args.mode} profile in {build_dir}")
    print(f"Deployment metadata: {manifest}")
    if args.mode == "kiosk":
        print("WARNING: kiosk interaction and security lockdown are incomplete; do not deploy this image.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
