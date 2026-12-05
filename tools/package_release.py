"""Package & verify clean release archives for MHW TAS."""

import argparse
import hashlib
import os
import re
import struct
import sys
import zipfile


REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MACROS_H = os.path.join(REPO_ROOT, "src", "tas_config_macros.h")
STUDIO_MAIN_CPP = os.path.join(REPO_ROOT, "studio", "src", "studio_main.cpp")
BOOT_DLL = os.path.join(REPO_ROOT, "build", "mhw_tas_boot.dll")
PLUGIN_DLL = os.path.join(REPO_ROOT, "build", "rng_tas.dll")
STUDIO_EXE = os.path.join(REPO_ROOT, "build", "mhw_tas_studio.exe")
DIST_DIR = os.path.join(REPO_ROOT, "dist")

BOOT_ZIP_ENTRY = "nativePC/plugins/mhw_tas_boot.dll"
PLUGIN_ZIP_ENTRY = "nativePC/plugins/mhw_rng/rng_tas.dll"
PLUGIN_ZIP_ENTRIES = [BOOT_ZIP_ENTRY, PLUGIN_ZIP_ENTRY]
STUDIO_ZIP_ENTRY = "mhw_tas_studio.exe"

DEV_NEEDLES = (
    b"autoverify.ini",
    b"AUTOVERIFY_WARMUP",
    b"prof_classes_last",
    b"RunPhase0Probe",
    b"AttachCustomBetterInqForTest",
)


def read_versions():
    with open(MACROS_H, "r", encoding="utf-8") as f:
        text = f.read()
    m1 = re.search(r'#define\s+TAS_PLUGIN_VERSION_STR\s+"([^"]+)"', text)
    m2 = re.search(r'#define\s+TAS_STUDIO_VERSION_STR\s+"([^"]+)"', text)
    if not m1 or not m2:
        raise RuntimeError("Could not find TAS_*_VERSION_STR in src/tas_config_macros.h")
    if m1.group(1) != m2.group(1):
        raise RuntimeError(
            f"Version mismatch in src/tas_config_macros.h: {m1.group(1)} vs {m2.group(1)}"
        )
    with open(STUDIO_MAIN_CPP, "r", encoding="utf-8") as f:
        s_text = f.read()
    if "TAS_STUDIO_VERSION_STR" not in s_text:
        raise RuntimeError("studio/src/studio_main.cpp does not reference TAS_STUDIO_VERSION_STR")
    return m1.group(1)


def parse_pe_imports_and_exports(data: bytes):
    if data[:2] != b"MZ":
        raise RuntimeError("Not a valid PE binary (missing MZ)")
    e_lfanew = struct.unpack_from("<I", data, 0x3C)[0]
    if data[e_lfanew : e_lfanew + 4] != b"PE\x00\x00":
        raise RuntimeError("Not a valid PE binary (missing PE signature)")
    num_sec = struct.unpack_from("<H", data, e_lfanew + 6)[0]
    opt_size = struct.unpack_from("<H", data, e_lfanew + 20)[0]
    magic = struct.unpack_from("<H", data, e_lfanew + 24)[0]
    if magic != 0x20B:
        raise RuntimeError(f"Expected PE32+ x64 image (magic=0x{magic:X})")
    exp_rva, _ = struct.unpack_from("<II", data, e_lfanew + 24 + 112)
    imp_rva, _ = struct.unpack_from("<II", data, e_lfanew + 24 + 120)
    sec_off = e_lfanew + 24 + opt_size
    sections = []
    for i in range(num_sec):
        vsize, va, rsize, rptr = struct.unpack_from("<IIII", data, sec_off + i * 40 + 8)
        sections.append((va, max(vsize, rsize), rptr))

    def rva_to_off(rva: int) -> int:
        for va, span, rptr in sections:
            if va <= rva < va + span:
                return rptr + (rva - va)
        raise RuntimeError(f"RVA 0x{rva:X} outside PE sections")

    imports = []
    if imp_rva != 0:
        off = rva_to_off(imp_rva)
        while True:
            ilt, _, _, name_rva, _ = struct.unpack_from("<IIIII", data, off)
            if ilt == 0 and name_rva == 0:
                break
            noff = rva_to_off(name_rva)
            end = data.index(b"\x00", noff)
            imports.append(data[noff:end].decode("ascii", errors="replace"))
            off += 20

    exports = []
    if exp_rva != 0:
        exp_off = rva_to_off(exp_rva)
        num_names = struct.unpack_from("<I", data, exp_off + 24)[0]
        names_rva = struct.unpack_from("<I", data, exp_off + 32)[0]
        if num_names > 0 and names_rva != 0:
            names_off = rva_to_off(names_rva)
            for i in range(num_names):
                nrva = struct.unpack_from("<I", data, names_off + i * 4)[0]
                noff = rva_to_off(nrva)
                end = data.index(b"\x00", noff)
                exports.append(data[noff:end].decode("ascii", errors="replace"))

    return imports, exports


def sha256_hex(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest().upper()


def check_boot_bytes(data: bytes):
    imports, exports = parse_pe_imports_and_exports(data)
    if [x.upper() for x in imports] != ["KERNEL32.DLL"]:
        raise RuntimeError(f"mhw_tas_boot.dll must import ONLY KERNEL32.dll (got {imports})")
    if "MhwTasBoot_GetApi" not in exports:
        raise RuntimeError(f"mhw_tas_boot.dll missing required PE export 'MhwTasBoot_GetApi' (got {exports})")
    return imports


def check_plugin_bytes(data: bytes, ver: str):
    imports, exports = parse_pe_imports_and_exports(data)
    if [x.upper() for x in imports] != ["KERNEL32.DLL"]:
        raise RuntimeError(f"rng_tas.dll must import ONLY KERNEL32.dll (got {imports})")
    req_exports = ("MhwRngPlugin_GetInfo", "MhwRngPlugin_Init", "MhwRngPlugin_Shutdown")
    for sym in req_exports:
        if sym not in exports:
            raise RuntimeError(f"rng_tas.dll missing required PE export {sym!r} (got {exports})")
    for needle in DEV_NEEDLES:
        if needle in data:
            raise RuntimeError(f"Release rng_tas.dll contains dev string: {needle!r}")
    if ver.encode("ascii") not in data:
        raise RuntimeError(f"Version string {ver!r} not found in rng_tas.dll")
    return imports


def check_studio_bytes(data: bytes, ver: str):
    imports, _ = parse_pe_imports_and_exports(data)
    dyn_prefixes = ("VCRUNTIME", "MSVCP", "UCRTBASE", "API-MS-WIN-CRT-")
    for imp in imports:
        up = imp.upper()
        if up.startswith(dyn_prefixes):
            raise RuntimeError(
                f"mhw_tas_studio.exe must link static CRT (/MT), found dynamic CRT import {imp!r}"
            )
    if ver.encode("ascii") not in data and ver.encode("utf-16le") not in data:
        raise RuntimeError(f"Version string {ver!r} not found in mhw_tas_studio.exe")
    return imports


def build_packages(ver: str):
    os.makedirs(DIST_DIR, exist_ok=True)
    if not os.path.isfile(BOOT_DLL):
        raise RuntimeError(f"Missing Boot DLL: {BOOT_DLL} (run build.bat first)")
    if not os.path.isfile(PLUGIN_DLL):
        raise RuntimeError(f"Missing Release binary: {PLUGIN_DLL} (run build.bat first)")
    if not os.path.isfile(STUDIO_EXE):
        raise RuntimeError(f"Missing Studio binary: {STUDIO_EXE} (run studio\\build_studio.bat first)")

    with open(BOOT_DLL, "rb") as f:
        boot_bytes = f.read()
    check_boot_bytes(boot_bytes)

    with open(PLUGIN_DLL, "rb") as f:
        dll_bytes = f.read()
    check_plugin_bytes(dll_bytes, ver)

    with open(STUDIO_EXE, "rb") as f:
        exe_bytes = f.read()
    check_studio_bytes(exe_bytes, ver)

    plugin_zip = os.path.join(DIST_DIR, f"mhw-tas-plugin-v{ver}.zip")
    studio_zip = os.path.join(DIST_DIR, f"mhw-tas-studio-v{ver}.zip")

    fixed_dt = (2026, 1, 1, 0, 0, 0)

    def write_zip(zip_path: str, entries):
        with zipfile.ZipFile(zip_path, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
            for entry_name, payload in entries:
                zi = zipfile.ZipInfo(entry_name, date_time=fixed_dt)
                zi.create_system = 0
                zi.external_attr = 0o100644 << 16
                zi.compress_type = zipfile.ZIP_DEFLATED
                zf.writestr(zi, payload, compress_type=zipfile.ZIP_DEFLATED, compresslevel=9)

    write_zip(
        plugin_zip,
        [
            (BOOT_ZIP_ENTRY, boot_bytes),
            (PLUGIN_ZIP_ENTRY, dll_bytes),
        ],
    )
    write_zip(studio_zip, [(STUDIO_ZIP_ENTRY, exe_bytes)])
    print(f"[OK] Built {os.path.relpath(plugin_zip, REPO_ROOT)}")
    print(f"[OK] Built {os.path.relpath(studio_zip, REPO_ROOT)}")
    return plugin_zip, studio_zip


def verify_packages(ver: str):
    plugin_zip = os.path.join(DIST_DIR, f"mhw-tas-plugin-v{ver}.zip")
    studio_zip = os.path.join(DIST_DIR, f"mhw-tas-studio-v{ver}.zip")

    for zp, expected_entries, kind in (
        (plugin_zip, PLUGIN_ZIP_ENTRIES, "plugin"),
        (studio_zip, [STUDIO_ZIP_ENTRY], "studio"),
    ):
        if not os.path.isfile(zp):
            raise RuntimeError(f"Missing archive: {zp}")
        with open(zp, "rb") as f:
            zip_bytes = f.read()
        with zipfile.ZipFile(zp, "r") as zf:
            names = zf.namelist()
            if names != expected_entries:
                raise RuntimeError(
                    f"{os.path.basename(zp)} entries mismatch: expected {expected_entries}, got {names}"
                )
            print(
                f"[CHECK OK] {os.path.basename(zp)}: zip={len(zip_bytes)} B (SHA256={sha256_hex(zip_bytes)})"
            )
            for entry_name in expected_entries:
                info = zf.getinfo(entry_name)
                if info.compress_type != zipfile.ZIP_DEFLATED:
                    raise RuntimeError(
                        f"{os.path.basename(zp)} entry {entry_name!r} is not ZIP_DEFLATED (type={info.compress_type})"
                    )
                if info.compress_size >= info.file_size:
                    raise RuntimeError(
                        f"{os.path.basename(zp)} entry {entry_name!r} not actually compressed "
                        f"(compress_size={info.compress_size} >= file_size={info.file_size})"
                    )
                payload = zf.read(entry_name)
                if kind == "plugin":
                    if entry_name == BOOT_ZIP_ENTRY:
                        imports = check_boot_bytes(payload)
                    else:
                        imports = check_plugin_bytes(payload, ver)
                else:
                    imports = check_studio_bytes(payload, ver)
                print(
                    f"           entry={entry_name} ({len(payload)} B -> {info.compress_size} B, SHA256={sha256_hex(payload)}, imports={imports})"
                )


def main():
    parser = argparse.ArgumentParser(description="Package & verify clean MHW TAS release zips.")
    parser.add_argument("--check", action="store_true", help="Verify dist/ archives only.")
    args = parser.parse_args()

    try:
        ver = read_versions()
        if not args.check:
            build_packages(ver)
        verify_packages(ver)
    except RuntimeError as exc:
        print(f"[ERROR] {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
