#!/usr/bin/env python3
"""Bundle the Swift DLL dependency closure without copying the SDK/toolchain.

Only files in explicitly supplied runtime directories may be copied. Windows
system DLLs and API-set contracts remain operating-system prerequisites. The
manifest records hashes for each copied file and names of system dependencies.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct


class PEError(ValueError):
    pass


def is_x64_image(path: Path) -> bool:
    """SDK roots may contain ARM64 runtimes as well as the requested x64 DLLs."""
    try:
        with path.open("rb") as stream:
            header = stream.read(64)
            if len(header) != 64 or header[:2] != b"MZ":
                return False
            stream.seek(struct.unpack_from("<I", header, 0x3C)[0])
            signature = stream.read(6)
            return signature[:4] == b"PE\0\0" and signature[4:] == b"\x64\x86"
    except OSError:
        return False


def imported_dlls(path: Path) -> list[str]:
    data = path.read_bytes()

    def u16(offset: int) -> int:
        if offset < 0 or offset + 2 > len(data):
            raise PEError(f"Truncated PE file: {path.name}")
        return struct.unpack_from("<H", data, offset)[0]

    def u32(offset: int) -> int:
        if offset < 0 or offset + 4 > len(data):
            raise PEError(f"Truncated PE file: {path.name}")
        return struct.unpack_from("<I", data, offset)[0]

    if data[:2] != b"MZ":
        raise PEError(f"Not a PE executable: {path.name}")
    pe = u32(0x3C)
    if data[pe:pe + 4] != b"PE\0\0" or u16(pe + 4) != 0x8664:
        raise PEError(f"Expected an x64 PE image: {path.name}")
    optional = pe + 24
    optional_size = u16(pe + 20)
    if u16(optional) != 0x20B or optional_size < 112:
        raise PEError(f"Expected a PE32+ optional header: {path.name}")
    image_base = struct.unpack_from("<Q", data, optional + 24)[0]
    headers_size = u32(optional + 60)
    number_of_directories = min(u32(optional + 108), (optional_size - 112) // 8)
    sections = []
    for index in range(u16(pe + 6)):
        offset = optional + optional_size + index * 40
        virtual_size, virtual_address, raw_size, raw_offset = (
            u32(offset + 8), u32(offset + 12), u32(offset + 16), u32(offset + 20)
        )
        sections.append((virtual_address, virtual_size, raw_offset, raw_size))

    def file_offset(rva: int, size: int = 1) -> int:
        if 0 <= rva < headers_size and rva + size <= min(headers_size, len(data)):
            return rva
        for virtual_address, virtual_size, raw_offset, raw_size in sections:
            if virtual_address <= rva < virtual_address + max(virtual_size, raw_size):
                relative = rva - virtual_address
                offset = raw_offset + relative
                if relative + size <= raw_size and offset + size <= len(data):
                    return offset
        raise PEError(f"Unmapped import RVA in {path.name}: 0x{rva:x}")

    def dll_name(rva: int) -> str:
        start = file_offset(rva)
        end = data.find(b"\0", start, min(start + 512, len(data)))
        if end < 0:
            raise PEError(f"Unterminated DLL name in {path.name}")
        name = data[start:end].decode("ascii")
        if not name or Path(name).name != name or "/" in name or "\\" in name:
            raise PEError(f"Invalid DLL name in {path.name}")
        return name

    names: dict[str, str] = {}
    for directory_index, entry_size in [(1, 20), (13, 32)]:
        if directory_index >= number_of_directories:
            continue
        directory = optional + 112 + directory_index * 8
        rva, directory_size = u32(directory), u32(directory + 4)
        if not rva or not directory_size:
            continue
        # PE import tables end in a zero descriptor; the directory size bounds
        # the iteration even for malformed or adversarial inputs.
        for index in range(min(directory_size // entry_size, 65536)):
            offset = file_offset(rva + index * entry_size, entry_size)
            if data[offset:offset + entry_size] == bytes(entry_size):
                break
            if directory_index == 1:
                name_rva = u32(offset + 12)
            else:
                attributes, name_rva = u32(offset), u32(offset + 4)
                if not attributes & 1:
                    name_rva -= image_base
            if name_rva:
                name = dll_name(name_rva)
                names[name.casefold()] = name
    return sorted(names.values(), key=str.casefold)


def package(executable: Path, output: Path, runtime_roots: list[Path],
            system_root: Path | None) -> dict:
    executable = executable.resolve(strict=True)
    output = output.resolve(strict=True)
    if executable.parent != output:
        raise ValueError("The executable must already be inside the staging directory")

    # Directory order is intentional: release runtimeLibraryPaths, SDK runtime,
    # then the toolchain bin directory. Select each basename only once.
    candidates: dict[str, Path] = {}
    for root in runtime_roots:
        if not root.is_dir():
            continue
        for path in sorted(root.rglob("*")):
            if path.is_file() and path.suffix.casefold() == ".dll" and is_x64_image(path):
                candidates.setdefault(path.name.casefold(), path.resolve())

    system_dlls = set()
    if system_root and system_root.is_dir():
        system_dlls = {p.name.casefold() for p in system_root.iterdir() if p.is_file()}
    copied: dict[str, dict] = {}
    required_system: set[str] = set()
    queue = [executable]
    visited: set[str] = set()
    while queue:
        current = queue.pop(0)
        key = current.name.casefold()
        if key in visited:
            continue
        visited.add(key)
        for name in imported_dlls(current):
            name_key = name.casefold()
            if name_key.startswith(("api-ms-win-", "ext-ms-win-")):
                required_system.add(name)
                continue
            existing = output / name
            candidate = candidates.get(name_key)
            if candidate is not None:
                if name_key not in copied:
                    payload = candidate.read_bytes()
                    if existing.exists() and existing.read_bytes() != payload:
                        raise ValueError(f"Conflicting staged dependency: {name}")
                    if not existing.exists():
                        shutil.copyfile(candidate, existing)
                    copied[name_key] = {
                        "name": existing.name,
                        "bytes": len(payload),
                        "sha256": hashlib.sha256(payload).hexdigest(),
                    }
                    queue.append(existing)
            elif name_key in system_dlls:
                required_system.add(name)
            else:
                raise FileNotFoundError(
                    f"Cannot resolve {name}, required by {current.name}. "
                    "Install the matching Swift Windows runtime or add its runtime directory."
                )

    manifest = {
        "format_version": 1,
        "architecture": "x86_64",
        "executable": executable.name,
        "bundled_dlls": sorted(copied.values(), key=lambda item: item["name"].casefold()),
        "system_dependencies": sorted(required_system, key=str.casefold),
    }
    (output / "runtime-manifest.json").write_text(
        json.dumps(manifest, ensure_ascii=False, indent=2) + "\n", encoding="utf-8"
    )
    return manifest


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--runtime-root", type=Path, action="append", default=[])
    parser.add_argument("--system-directory", type=Path,
                        default=Path(os.environ["SystemRoot"]) / "System32"
                        if os.environ.get("SystemRoot") else None)
    options = parser.parse_args()
    manifest = package(options.executable, options.output, options.runtime_root,
                       options.system_directory)
    print(f"Bundled {len(manifest['bundled_dlls'])} runtime DLLs; "
          f"{len(manifest['system_dependencies'])} Windows system dependencies.")


if __name__ == "__main__":
    main()
