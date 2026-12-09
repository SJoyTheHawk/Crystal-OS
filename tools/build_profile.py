#!/usr/bin/env python3
"""Configure and build a Crystal OS deployment profile in an isolated directory."""

import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys


ROOT = Path(__file__).resolve().parents[1]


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

    subprocess.run(command + ["reconfigure"], check=True, env=env)
    subprocess.run(command + ["build"], check=True, env=env)
    print(f"Built {args.target} {args.mode} profile in {build_dir}")
    if args.mode == "kiosk":
        print("WARNING: kiosk interaction and security lockdown are incomplete; do not deploy this image.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
