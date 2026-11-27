#!/usr/bin/env python3
"""Package the pinned High-profile OpenH264 decoder as an optional Arduino library."""
import argparse
import hashlib
from pathlib import Path, PurePosixPath
import subprocess
from tempfile import TemporaryDirectory
import tarfile

COMMIT = "4a7856e61919d2c7b580413151f3cfb1323a3585"
CHECKSUM = "946c7f0346209335ae8dc3a80728ab63b2823a43453bac3f86ccf7fd1cd6c2be"
FOLDERS = {"codec/api/wels", "codec/common/inc", "codec/common/src", "codec/decoder/core/inc",
           "codec/decoder/core/src", "codec/decoder/plus/inc", "codec/decoder/plus/src"}

def package(archive, target):
    if hashlib.sha256(archive.read_bytes()).hexdigest() != CHECKSUM:
        raise SystemExit("Archive checksum does not match the pinned release.")
    target.mkdir(parents=True, exist_ok=False)
    (target / "src").mkdir()
    with tarfile.open(archive, "r:gz") as tree:
        for member in tree:
            if not member.isfile():
                continue
            relative = PurePosixPath(*PurePosixPath(member.name).parts[1:])
            if str(relative.parent) in FOLDERS and relative.suffix in (".h", ".cpp"):
                dest = target / "src" / relative.name
            elif str(relative) in ("LICENSE", "NOTICE"):
                dest = target / relative.name
            else:
                continue
            if dest.exists():
                raise SystemExit(f"Duplicate source file: {relative}")
            dest.write_bytes(tree.extractfile(member).read())
    # IDF 5.1's C semaphore declarations use bare C99 restrict in C++.
    header = target / "src" / "WelsThreadLib.h"
    header.write_text(header.read_text().replace("#include <semaphore.h>",
        "#ifndef restrict\n#define restrict __restrict__\n#define WEBTUNER_UNDEF_RESTRICT\n#endif\n"
        "#include <semaphore.h>\n#ifdef WEBTUNER_UNDEF_RESTRICT\n#undef restrict\n#undef WEBTUNER_UNDEF_RESTRICT\n#endif"))
    (target / "library.properties").write_text(
        "name=CameraOpenH264\nversion=2.6.0\nauthor=Cisco Systems and contributors\n"
        "maintainer=Web Tuner\nsentence=Software H.264 decoder for the camera trial.\n"
        "paragraph=Arduino packaging of the pinned Espressif community port.\n"
        "category=Data Processing\nurl=https://github.com/jonasborn/openh264-esp32\n"
        "architectures=esp32\nincludes=codec_api.h\n"
    )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("destination", type=Path, help="new Arduino library directory")
    parser.add_argument("--archive", type=Path, help="use an existing copy of the pinned source archive")
    args = parser.parse_args()
    with TemporaryDirectory() as temp:
        archive = args.archive or Path(temp) / "source.tar.gz"
        if not args.archive:
            subprocess.run(["curl", "--fail", "--location", "--output", str(archive),
                            f"https://codeload.github.com/jonasborn/openh264-esp32/tar.gz/{COMMIT}"], check=True)
        package(archive, args.destination)
