#!/usr/bin/env python3
"""Build and run the card-reader frame parser as a host-only unit test."""

from pathlib import Path
import os
import shutil
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[1]


def main() -> int:
    compiler = os.environ.get("CXX") or shutil.which("c++") or shutil.which("g++")
    if not compiler:
        raise SystemExit("C++ compiler not found; set CXX to run the host parser test")

    include_dir = ROOT / "components/crystal_card_reader/include"
    parser_source = ROOT / "components/crystal_card_reader/src/card_frame_parser.cpp"
    test_source = ROOT / "tools/test_card_reader_parser.cpp"

    with tempfile.TemporaryDirectory(prefix="crystal-card-parser-") as temp_dir:
        executable = Path(temp_dir) / "test_card_reader_parser"
        subprocess.run(
            [
                compiler,
                "-std=c++17",
                "-Wall",
                "-Wextra",
                "-Werror",
                "-pedantic",
                "-I",
                str(include_dir),
                str(parser_source),
                str(test_source),
                "-o",
                str(executable),
            ],
            check=True,
            cwd=ROOT,
        )
        subprocess.run([str(executable)], check=True, cwd=ROOT)

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
