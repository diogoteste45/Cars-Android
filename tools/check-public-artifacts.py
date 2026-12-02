#!/usr/bin/env python3
"""Gate the public motor build inputs and APK before upload."""
import argparse
import fnmatch
import hashlib
import io
from pathlib import Path, PurePosixPath
import subprocess
import zipfile

CARS_SHA256 = "346830f5a837ba8e46657f5dc3625ed1555c8656f7ea3020123923c720f114e2"
FORBIDDEN = ("cars.exe", "funcoes_*.cpp", "libcars_aot*.so", "*.pak", "*.bik")


def check_name(name):
    member = PurePosixPath(name.replace("\\", "/").lower())
    if any(fnmatch.fnmatchcase(member.name, pattern) for pattern in FORBIDDEN):
        raise ValueError(f"arquivo proibido no CI público: {name}")
    if ("data" in member.parts and member.parts[0] in {"data", "assets", "game"}) or "cars-private" in member.parts:
        raise ValueError(f"pasta de dados proibida no CI público: {name}")


def check_content(name, stream):
    prefix = stream.read(4)
    if prefix.startswith(b"MZ"):
        digest = hashlib.sha256(prefix)
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
        if digest.hexdigest() == CARS_SHA256:
            raise ValueError(f"executável do jogo no CI público: {name}")
    elif prefix == b"PK\x03\x04":
        with zipfile.ZipFile(io.BytesIO(prefix + stream.read())) as archive:
            for member in archive.infolist():
                check_name(member.filename)
                if not member.is_dir():
                    with archive.open(member) as content:
                        check_content(f"{name}:{member.filename}", content)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tracked", type=Path)
    parser.add_argument("files", nargs="*", type=Path)
    args = parser.parse_args()
    paths = list(args.files)
    if args.tracked:
        records = subprocess.check_output(["git", "ls-files", "-z"], cwd=args.tracked)
        for record in records.split(b"\0"):
            if record:
                name = record.decode(errors="surrogateescape")
                check_name(name)
                path = args.tracked / name
                if path.is_file() and not path.is_symlink():
                    paths.append(path)
    for path in paths:
        check_name(path.name)
        with path.open("rb") as stream:
            check_content(str(path), stream)


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, zipfile.BadZipFile) as error:
        raise SystemExit(str(error))
