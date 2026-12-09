#!/usr/bin/env python3
"""Check that profile metadata identifies the exact image and build selection."""

import hashlib
import importlib.util
import json
from pathlib import Path
import tempfile


ROOT = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location("build_profile", ROOT / "tools/build_profile.py")
assert SPEC is not None and SPEC.loader is not None
BUILD_PROFILE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(BUILD_PROFILE)


def main() -> None:
    with tempfile.TemporaryDirectory() as temporary:
        build_dir = Path(temporary)
        image = build_dir / "crystal_os.bin"
        image.write_bytes(b"firmware-image-fixture")
        output = BUILD_PROFILE.write_deployment_manifest(
            build_dir, "esp32p4", "kiosk", "clock", "0.17.0", "abc123", True
        )
        data = json.loads(output.read_text())
        assert data["target"] == "esp32p4"
        assert data["mode"] == "kiosk"
        assert data["kiosk_app"] == "clock"
        assert data["kiosk_status"] == "experimental"
        assert data["source_revision"] == "abc123"
        assert data["source_dirty"] is True
        assert data["signed"] is False
        assert data["image_sha256"] == hashlib.sha256(image.read_bytes()).hexdigest()

        personal = BUILD_PROFILE.write_deployment_manifest(
            build_dir, "esp32s3", "personal", None, "0.17.0", "def456", False
        )
        data = json.loads(personal.read_text())
        assert data["mode"] == "personal"
        assert data["kiosk_app"] is None
        assert data["kiosk_status"] is None

    print("PASS: build profile metadata matches the selected profile and image hash")


if __name__ == "__main__":
    main()
