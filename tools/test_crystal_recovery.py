#!/usr/bin/env python3
"""Verify recovery selects the chip encoded by ESP-IDF flash metadata."""
import json
from pathlib import Path
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
import crystal_recovery as recovery


def fixture(root: Path, chip: str, include_chip: bool = True) -> Path:
    image_root = root / "firmware"
    files = {
        "0x2000": "bootloader/bootloader.bin",
        "0x8000": "partition_table/partition-table.bin",
        "0x10000": "ota_data_initial.bin",
        "0x30000": "crystal_os.bin",
        "0x1030000": "storage.bin",
        "0x1430000": "apps.bin",
    }
    for relative in files.values():
        path = image_root / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(b"test image")
    metadata = {
        "flash_files": files,
        "flash_settings": {"flash_mode": "dio", "flash_size": "keep", "flash_freq": "80m"},
    }
    if include_chip:
        metadata["extra_esptool_args"] = {"chip": chip}
    (image_root / "flasher_args.json").write_text(json.dumps(metadata))
    return image_root


def check_recovery_commands(chip: str) -> None:
    with tempfile.TemporaryDirectory(prefix="crystal-recovery-") as directory:
        image_root = fixture(Path(directory), chip)
        commands = []
        recovery.confirm = lambda _prompt: True
        recovery.run_esptool = lambda args: commands.append(list(args)) or True

        assert recovery.preserve_recovery("PORT", image_root)
        assert commands[0][commands[0].index("--chip") + 1] == chip

        commands.clear()
        assert recovery.factory_reset_recovery("PORT", image_root)
        assert commands[0][:2] == ["--chip", chip]  # erase-flash
        assert commands[1][:2] == ["--chip", chip]  # restore images


def main() -> None:
    check_recovery_commands("esp32p4")
    check_recovery_commands("esp32s3")

    with tempfile.TemporaryDirectory(prefix="crystal-recovery-invalid-") as directory:
        image_root = fixture(Path(directory), "esp32c6")
        try:
            recovery._load_flash_metadata(image_root)
        except recovery.RecoveryError:
            pass
        else:
            raise AssertionError("unsupported target chip was accepted")

    print("PASS: preserve and factory recovery use P4/S3 metadata; reject unsupported chips")


if __name__ == "__main__":
    main()
