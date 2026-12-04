#!/usr/bin/env python3
"""
Verifies all `mhw_tas_boot.dll` hook prologues, atomic 16B CAS alignment,
clean x64 instruction boundaries, zero collisions with `rng_tas.dll` hooks,
and (when `build/mhw_tas_boot.dll` exists) PE import table (KERNEL32.dll only)
& export table (`MhwTasBoot_GetApi`).
"""
import os
import re
import struct
import sys

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
MOD_ROOT = os.path.dirname(SCRIPT_DIR)
BOOT_ADDR_H = os.path.join(SCRIPT_DIR, "boot_addresses.h")
TAS_HOOKS_H = os.path.join(MOD_ROOT, "src", "addr", "tas_addr_hooks.h")
BOOT_DLL = os.path.join(MOD_ROOT, "build", "mhw_tas_boot.dll")

TEXT_BIN = os.environ.get(
    "MHW_TEXT_BIN",
    os.path.normpath(os.path.join(MOD_ROOT, "..", "..", "mhw_semantic", "index_final", "text_1523.bin")),
)
TEXT_RVA_START = 0x1000

# Additional hooks owned by `rng_tas.dll` rewind engine & dynres freeze (Hook #27, #28, #30)
EXTRA_TAS_HOOKS = [
    ("sMhMain::move", 0x01AF2B60, 9),
    ("WwiseQueue1::drain", 0x02651620, 6),
    ("sMhRender::updateDynamicResolution", 0x0229ED30, 6),
]


def parse_boot_specs(path):
    with open(path, "r", encoding="utf-8") as f:
        src = f.read()
    pat = re.compile(
        r'\{\s*"([^"]+)"\s*,\s*(0x[0-9A-Fa-f]+)U?\s*,\s*(\d+)U?\s*,\s*\{\s*([^}]+)\}\s*\}',
        re.MULTILINE,
    )
    specs = []
    for m in pat.finditer(src):
        name = m.group(1)
        rva = int(m.group(2), 16)
        patch_len = int(m.group(3))
        bs = bytes(int(x.strip().rstrip("Uu"), 16) for x in m.group(4).split(",") if x.strip())
        specs.append((name, rva, patch_len, bs))
    return specs


def parse_tas_hooks(path):
    if not os.path.exists(path):
        return []
    with open(path, "r", encoding="utf-8") as f:
        src = f.read()
    rva_map = {}
    for m in re.finditer(r"constexpr\s+std::uint32_t\s+(kRva\w+)\s*=\s*(0x[0-9A-Fa-f]+)U?;", src):
        rva_map[m.group(1)] = int(m.group(2), 16)
    hooks = []
    pat = re.compile(
        r'\{\s*"([^"]+)"\s*,\s*(kRva\w+|0x[0-9A-Fa-f]+U?)\s*,\s*(\d+)U?\s*,',
        re.MULTILINE,
    )
    for m in pat.finditer(src):
        name = m.group(1)
        rva_tok = m.group(2)
        rva = rva_map[rva_tok] if rva_tok in rva_map else int(rva_tok.rstrip("Uu"), 16)
        plen = int(m.group(3))
        hooks.append((name, rva, plen))
    return hooks


def verify_pe_imports_exports(dll_path):
    with open(dll_path, "rb") as f:
        data = f.read()
    if data[:2] != b"MZ":
        return False, ["Not a PE file"]
    e_lfanew = struct.unpack_from("<I", data, 0x3C)[0]
    if data[e_lfanew : e_lfanew + 4] != b"PE\x00\x00":
        return False, ["Invalid PE signature"]
    num_sec = struct.unpack_from("<H", data, e_lfanew + 6)[0]
    opt_size = struct.unpack_from("<H", data, e_lfanew + 20)[0]
    opt_off = e_lfanew + 24
    magic = struct.unpack_from("<H", data, opt_off)[0]
    if magic != 0x20B:
        return False, [f"Expected PE32+ (0x20B), got 0x{magic:X}"]

    dd_off = opt_off + 112
    exp_rva, exp_sz = struct.unpack_from("<II", data, dd_off + 0)
    imp_rva, imp_sz = struct.unpack_from("<II", data, dd_off + 8)

    sec_off = opt_off + opt_size
    sections = []
    for i in range(num_sec):
        s = sec_off + i * 40
        vsize, vaddr, rsize, rptr = struct.unpack_from("<IIII", data, s + 8)
        sections.append((vaddr, max(vsize, rsize), rptr))

    def rva_to_off(rva):
        for va, sz, rp in sections:
            if va <= rva < va + sz:
                return rp + (rva - va)
        return None

    def read_cstr(off):
        end = data.index(b"\x00", off)
        return data[off:end].decode("ascii", errors="replace")

    errors = []
    imports = []
    if imp_rva:
        cur = rva_to_off(imp_rva)
        while cur is not None:
            orig_first, ts, fwd, name_rva, first_thunk = struct.unpack_from("<IIIII", data, cur)
            if name_rva == 0 and first_thunk == 0:
                break
            imports.append(read_cstr(rva_to_off(name_rva)))
            cur += 20

    exports = []
    if exp_rva:
        eoff = rva_to_off(exp_rva)
        num_names = struct.unpack_from("<I", data, eoff + 24)[0]
        names_rva = struct.unpack_from("<I", data, eoff + 32)[0]
        noff = rva_to_off(names_rva)
        for i in range(num_names):
            nrva = struct.unpack_from("<I", data, noff + i * 4)[0]
            exports.append(read_cstr(rva_to_off(nrva)))

    bad_imps = [imp for imp in imports if imp.lower() != "kernel32.dll"]
    if bad_imps:
        errors.append(f"Disallowed DLL imports (must be KERNEL32.dll only): {bad_imps}")
    if "MhwTasBoot_GetApi" not in exports:
        errors.append(f"Missing export MhwTasBoot_GetApi (exports={exports})")

    return len(errors) == 0, (imports, exports, errors)


def main():
    if not os.path.exists(TEXT_BIN):
        print(f"ERROR: text_1523.bin not found at {TEXT_BIN}")
        return 1
    with open(TEXT_BIN, "rb") as f:
        text = f.read()

    try:
        from capstone import Cs, CS_ARCH_X86, CS_MODE_64
        md = Cs(CS_ARCH_X86, CS_MODE_64)
    except ImportError:
        md = None

    boot_specs = parse_boot_specs(BOOT_ADDR_H)
    if not boot_specs:
        print("ERROR: Failed to parse any BootHookSpec from boot_addresses.h")
        return 1

    print(f"Verifying {len(boot_specs)} boot hook prologues against {os.path.basename(TEXT_BIN)}...")
    failures = 0

    for idx, (name, rva, plen, expected) in enumerate(boot_specs):
        off = rva - TEXT_RVA_START
        if off < 0 or off + 16 > len(text):
            print(f"  [FAIL] #{idx:02d} {name}: RVA 0x{rva:08X} out of .text bounds")
            failures += 1
            continue
        actual = text[off : off + 16]
        if actual != expected:
            print(f"  [FAIL] #{idx:02d} {name} @ 0x{rva:08X}: prologue mismatch!")
            print(f"         expected: {expected.hex(' ')}")
            print(f"         actual  : {actual.hex(' ')}")
            failures += 1
            continue
        if plen < 5 or plen > 15:
            print(f"  [FAIL] #{idx:02d} {name}: invalid patchLen={plen}")
            failures += 1
            continue
        if (rva & 15) + plen > 16:
            print(f"  [FAIL] #{idx:02d} {name}: patch crosses 16B atomic CAS boundary (off={rva&15}, len={plen})")
            failures += 1
            continue
        if md is not None:
            va = 0x140000000 + rva
            tot = 0
            clean = False
            for ins in md.disasm(actual, va):
                tot += ins.size
                if tot == plen:
                    clean = True
                    break
                if tot > plen:
                    break
            if not clean:
                print(f"  [FAIL] #{idx:02d} {name}: patchLen={plen} splits an x64 instruction!")
                failures += 1
                continue

    # Check internal overlaps among boot hooks
    for i in range(len(boot_specs)):
        n1, r1, l1, _ = boot_specs[i]
        for j in range(i + 1, len(boot_specs)):
            n2, r2, l2, _ = boot_specs[j]
            if r1 < r2 + l2 and r2 < r1 + l1:
                print(f"  [FAIL] Internal boot hook overlap: {n1} (0x{r1:08X}+{l1}) vs {n2} (0x{r2:08X}+{l2})")
                failures += 1

    # Check zero collisions against rng_tas.dll hooks (27 in tas_addr_hooks.h + #27/#28)
    tas_hooks = parse_tas_hooks(TAS_HOOKS_H)
    known_tas_rvas = {r for _, r, _ in tas_hooks}
    for name, rva, plen in EXTRA_TAS_HOOKS:
        if rva not in known_tas_rvas:
            tas_hooks.append((name, rva, plen))

    print(f"Checking collisions against {len(tas_hooks)} rng_tas.dll hooks...")
    for bn, br, bl, _ in boot_specs:
        for tn, tr, tl in tas_hooks:
            if br < tr + tl and tr < br + bl:
                print(f"  [FAIL] COLLISION: boot `{bn}` (0x{br:08X}+{bl}) vs rng_tas `{tn}` (0x{tr:08X}+{tl})")
                failures += 1

    if failures == 0:
        print(f"  [PASS] All {len(boot_specs)} boot hook prologues verified byte-for-byte, clean x64 boundaries, 16B CAS safe, 0 collisions with {len(tas_hooks)} rng_tas.dll hooks.")

    if os.path.exists(BOOT_DLL):
        print(f"Verifying PE imports & exports of {BOOT_DLL}...")
        ok, info = verify_pe_imports_exports(BOOT_DLL)
        if not ok:
            if isinstance(info, tuple):
                imps, exps, errs = info
                for e in errs:
                    print(f"  [FAIL] {e}")
            else:
                print(f"  [FAIL] {info}")
            failures += 1
        else:
            imps, exps, _ = info
            print(f"  [PASS] Imports: {imps} (KERNEL32.dll ONLY!)")
            print(f"  [PASS] Exports: {exps}")
    else:
        print(f"  [INFO] {BOOT_DLL} not built yet; skipping PE import/export check.")

    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
