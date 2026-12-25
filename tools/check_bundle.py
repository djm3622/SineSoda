#!/usr/bin/env python3
"""Check a built SineSoda.vst3 before it is published.

Windows: the DLL must hold the UI font, under a name iPlug2 can find, and the
right version. macOS: version, oldest supported system and both processors.
Reads the files directly, so it runs on any system.
"""

import argparse
import plistlib
import re
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MACHO_CPUS = {0x01000007: "x86_64", 0x0100000C: "arm64"}
RT_VERSION = 16


def expect(condition, message):
    if not condition:
        sys.exit(f"FAILED: {message}")
    print(f"ok: {message}")


def project_version():
    text = (ROOT / "config.h").read_text(encoding="utf-8")
    return re.search(r'PLUG_VERSION_STR "([\d.]+)"', text).group(1)


def windows_resources(data):
    """Return {(type, name): bytes} from a PE file."""
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    expect(data[pe : pe + 4] == b"PE\0\0", "is a Windows DLL")
    machine, section_count = struct.unpack_from("<HH", data, pe + 4)
    expect(machine == 0x8664, "is 64-bit x86")
    header_size = struct.unpack_from("<H", data, pe + 20)[0]
    optional = pe + 24
    resource_rva = struct.unpack_from("<I", data, optional + 112 + 2 * 8)[0]
    expect(resource_rva != 0, "has resources")

    def offset(rva):
        for index in range(section_count):
            section = optional + header_size + 40 * index
            size, start, _, raw = struct.unpack_from("<4I", data, section + 8)
            if start <= rva < start + size:
                return raw + rva - start
        sys.exit("FAILED: resource address is outside the file")

    base = offset(resource_rva)

    def entries(directory):
        named, numbered = struct.unpack_from("<HH", data, base + directory + 12)
        for index in range(named + numbered):
            name, target = struct.unpack_from("<II", data, base + directory + 16 + 8 * index)
            if name & 0x80000000:
                text = base + (name & 0x7FFFFFFF)
                length = struct.unpack_from("<H", data, text)[0]
                name = data[text + 2 : text + 2 + 2 * length].decode("utf-16-le")
            yield name, target & 0x7FFFFFFF

    found = {}
    for kind, names in entries(0):
        for name, languages in entries(names):
            for _, leaf in entries(languages):
                rva, size = struct.unpack_from("<II", data, base + leaf)
                start = offset(rva)
                found[kind, name] = data[start : start + size]
    return found


def check_windows(binary, version):
    resources = windows_resources(binary.read_bytes())
    font = (ROOT / "resources/fonts/Roboto-Regular.ttf").read_bytes()
    # iPlug2 drops the first and last character of each name and ignores case.
    fonts = {
        name[1:-1].lower(): content
        for (kind, name), content in resources.items()
        if kind == "TTF" and isinstance(name, str)
    }
    expect(fonts.get("roboto-regular.ttf") == font, "UI font is embedded under the right name")
    info = next((c for (kind, _), c in resources.items() if kind == RT_VERSION), b"")
    numbers = struct.unpack_from("<II", info, info.find(b"\xbd\x04\xef\xfe") + 8) if info else (0, 0)
    actual = f"{numbers[0] >> 16}.{numbers[0] & 0xFFFF}.{numbers[1] >> 16}"
    expect(actual == version, f"DLL version is {version} (found {actual})")


def macho_minimum_systems(data):
    """Return {processor: oldest macOS} from a thin or universal Mach-O file."""
    if data[:4] == b"\xca\xfe\xba\xbe":
        count = struct.unpack_from(">I", data, 4)[0]
        starts = [struct.unpack_from(">5I", data, 8 + 20 * index)[2] for index in range(count)]
    else:
        starts = [0]
    systems = {}
    for start in starts:
        magic, cpu, _, _, commands = struct.unpack_from("<5I", data, start)
        expect(magic == 0xFEEDFACF, "slice is a 64-bit Mac binary")
        position = start + 32
        for _ in range(commands):
            command, size = struct.unpack_from("<II", data, position)
            if command in (0x32, 0x24):  # LC_BUILD_VERSION, LC_VERSION_MIN_MACOSX
                packed = struct.unpack_from("<I", data, position + (12 if command == 0x32 else 8))[0]
                systems[MACHO_CPUS.get(cpu, hex(cpu))] = f"{packed >> 16}.{packed >> 8 & 0xFF}"
            position += size
    return systems


def check_macos(contents, version):
    with open(contents / "Info.plist", "rb") as file:
        info = plistlib.load(file)
    for key in ("CFBundleShortVersionString", "CFBundleVersion"):
        expect(info[key] == version, f"{key} is {version} (found {info[key]})")
    oldest = info["LSMinimumSystemVersion"]
    systems = macho_minimum_systems((contents / "MacOS" / info["CFBundleExecutable"]).read_bytes())
    expect(
        systems == {"arm64": oldest, "x86_64": oldest},
        f"both processors run on macOS {oldest} (found {systems})",
    )
    font = contents / "Resources/Roboto-Regular.ttf"
    expect(font.is_file(), "UI font is in the bundle")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("bundle", type=Path)
    parser.add_argument("--tag", help="release tag that must match the version, such as v2.0.0")
    arguments = parser.parse_args()
    version = project_version()
    if arguments.tag is not None:
        expect(arguments.tag == f"v{version}", f"tag {arguments.tag} matches version {version}")
    contents = arguments.bundle / "Contents"
    windows_binary = contents / "x86_64-win/SineSoda.vst3"
    if windows_binary.is_file():
        check_windows(windows_binary, version)
    else:
        check_macos(contents, version)


if __name__ == "__main__":
    main()
