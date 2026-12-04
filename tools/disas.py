#!/usr/bin/env python3
"""Disassemble a function (or address range) of a guest binary by symbol name.

Supports Android ARM32/64 ELF binaries (libDeadSpace.so), iOS 32-bit ARM Mach-O
binaries (single-arch or FAT/universal), and direct .ipa archives (reads the app
executable from Info.plist in memory without extracting to disk).

usage: disas.py [--lib PATH] [-s] <symbol|substring|0xADDR> [count]   (or: disas.py LIB SYMBOL ...)
       disas.py [--lib PATH] --grep REGEX

  <symbol|substring>  an exact symbol name, else the shortest symbol containing it (candidates are listed)
  0xADDR              disassemble from an address
  count               maximum number of instructions (default: the whole function for a symbol, 80 for 0xADDR)
  -s, --symbolize     name the target of every bl/blx (needs c++filt for readable names)
  --grep REGEX        list function symbols whose (mangled) name matches REGEX and exit
  --lib PATH          the guest library (.so, Mach-O, or .ipa; default: $DS_LIB, else apk/assets/guest_libs/libDeadSpace.so)

The library may also be given as the first argument. Needs: pip install capstone
(for disassembly; --grep works without capstone; c++filt from binutils is optional)."""
import bisect
import os
import plistlib
import re
import struct
import subprocess
import sys
import zipfile

LIB = os.environ.get("DS_LIB", "apk/assets/guest_libs/libDeadSpace.so")


def parse_args(argv):
    opts = {"symbolize": False, "grep": None}
    rest = []
    it = iter(argv)
    for a in it:
        if a == "--lib":
            global LIB
            LIB = next(it, None) or sys.exit(__doc__)
        elif a == "--grep":
            opts["grep"] = next(it, None) or sys.exit(__doc__)
        elif a in ("-s", "--symbolize"):
            opts["symbolize"] = True
        elif a in ("-h", "--help"):
            sys.exit(__doc__)
        else:
            rest.append(a)
    return opts, rest


def load_binary_bytes(path):
    """Read raw binary bytes from an ELF/Mach-O file, or directly from an .ipa ZIP archive."""
    try:
        with open(path, "rb") as f:
            head = f.read(4)
    except OSError as e:
        sys.exit(f"cannot read the library {path!r}: {e.strerror} (use --lib PATH or set DS_LIB)")

    if head == b"PK\x03\x04" or path.lower().endswith(".ipa"):
        try:
            with zipfile.ZipFile(path, "r") as z:
                names = z.namelist()
                plists = [n for n in names if n.startswith("Payload/") and n.endswith(".app/Info.plist")]
                if not plists:
                    sys.exit(f"{path!r} is a ZIP/IPA archive with no Payload/*.app/Info.plist")
                app_dir = plists[0][:-len("Info.plist")]
                pl = plistlib.loads(z.read(plists[0]))
                exe = pl.get("CFBundleExecutable")
                if not exe or (app_dir + exe) not in names:
                    sys.exit(f"cannot find CFBundleExecutable {exe!r} inside {path!r}")
                return z.read(app_dir + exe)
        except (OSError, zipfile.BadZipFile, plistlib.InvalidFileException) as e:
            sys.exit(f"cannot read IPA {path!r}: {e}")

    try:
        return open(path, "rb").read()
    except OSError as e:
        sys.exit(f"cannot read the library {path!r}: {e.strerror} (use --lib PATH or set DS_LIB)")


class Elf:
    """Just enough ELF (32 or 64 bit) to list FUNC symbols and map virtual addresses to file offsets."""

    def __init__(self, path, data=None):
        if data is None:
            try:
                data = open(path, "rb").read()
            except OSError as e:
                sys.exit(f"cannot read the library {path!r}: {e.strerror} (use --lib PATH or set DS_LIB)")
        self.data = d = data
        if d[:4] != b"\x7fELF":
            sys.exit(f"{path!r} is not an ELF file")
        self.is64 = d[4] == 2
        e = self.e = "<" if d[5] == 1 else ">"
        if self.is64:
            phoff, shoff = struct.unpack_from(e + "QQ", d, 0x20)
            phentsize, phnum, shentsize, shnum = struct.unpack_from(e + "HHHH", d, 0x36)
        else:
            phoff, shoff = struct.unpack_from(e + "II", d, 0x1C)
            phentsize, phnum, shentsize, shnum = struct.unpack_from(e + "HHHH", d, 0x2A)
        self.segments = []  # PT_LOAD: (vaddr, offset, filesz)
        for i in range(phnum):
            o = phoff + i * phentsize
            if self.is64:
                t, _fl, off, va, _pa, filesz, _ms, _al = struct.unpack_from(e + "IIQQQQQQ", d, o)
            else:
                t, off, va, _pa, filesz, _ms, _fl, _al = struct.unpack_from(e + "IIIIIIII", d, o)
            if t == 1:
                self.segments.append((va, off, filesz))
        self.sections = []  # (type, offset, size, link, entsize)
        for i in range(shnum):
            o = shoff + i * shentsize
            if self.is64:
                _n, t, _fl, _addr, off, size, link, _inf, _al, ent = struct.unpack_from(e + "IIQQQQIIQQ", d, o)
            else:
                _n, t, _fl, _addr, off, size, link, _inf, _al, ent = struct.unpack_from(e + "IIIIIIIIII", d, o)
            self.sections.append((t, off, size, link, ent))

    def functions(self):
        """(address, size, name) of every defined FUNC symbol, from .symtab and .dynsym (deduplicated)."""
        d, e, out = self.data, self.e, set()
        for t, off, size, link, ent in self.sections:
            if t not in (2, 11) or not ent or link >= len(self.sections):  # SHT_SYMTAB, SHT_DYNSYM
                continue
            str_off = self.sections[link][1]
            for o in range(off, off + size - ent + 1, ent):
                if self.is64:
                    name, info, _oth, shndx, value, sz = struct.unpack_from(e + "IBBHQQ", d, o)
                else:
                    name, value, sz, info, _oth, shndx = struct.unpack_from(e + "IIIBBH", d, o)
                if info & 0xF == 2 and shndx != 0:
                    end = d.index(b"\0", str_off + name)
                    out.add((value, sz, d[str_off + name:end].decode("ascii", "replace")))
        return sorted(out)

    def read(self, va, size):
        for seg_va, off, filesz in self.segments:
            if seg_va <= va < seg_va + filesz:
                start = off + va - seg_va
                return self.data[start:start + min(size, seg_va + filesz - va)]
        return self.data[va:va + size]  # no PT_LOAD found: assume virtual address == file offset


class MachO:
    """Just enough 32-bit ARM Mach-O (single or FAT) to list code symbols and map VAs to file offsets."""

    CPU_TYPE_ARM = 12
    CPU_SUBTYPE_ARM_V7 = 9
    LC_SEGMENT = 0x1
    LC_SYMTAB = 0x2
    LC_ENCRYPTION_INFO = 0x21
    S_ATTR_PURE_INSTRUCTIONS = 0x80000000
    S_ATTR_SOME_INSTRUCTIONS = 0x00000400
    N_ARM_THUMB_DEF = 0x0008

    def __init__(self, path, data):
        self.path = path
        magic = struct.unpack_from("<I", data, 0)[0]
        if magic == 0xBEBAFECA:  # FAT_CIGAM (big-endian universal binary)
            nfat = struct.unpack_from(">I", data, 4)[0]
            arm_slices = []
            for i in range(nfat):
                cputype, cpusub, off, size, _align = struct.unpack_from(">IIIII", data, 8 + i * 20)
                if cputype == self.CPU_TYPE_ARM:
                    arm_slices.append((cpusub, off, size))
            if not arm_slices:
                sys.exit(f"{path!r} is a FAT Mach-O with no 32-bit ARM slice")
            # Prefer ARMv7 (subtype 9), else the highest subtype available.
            arm_slices.sort(key=lambda s: (s[0] == self.CPU_SUBTYPE_ARM_V7, s[0]), reverse=True)
            _, off, size = arm_slices[0]
            data = data[off:off + size]
            magic = struct.unpack_from("<I", data, 0)[0]

        if magic != 0xFEEDFACE:
            sys.exit(f"{path!r}: unsupported Mach-O magic {magic:#x} (only 32-bit little-endian ARM supported)")

        self.data = d = data
        cputype, _cpusub, _ft, ncmds, _sizeofcmds, _flags = struct.unpack_from("<IIIIII", d, 4)
        if cputype != self.CPU_TYPE_ARM:
            sys.exit(f"{path!r}: unsupported Mach-O cputype {cputype:#x} (expected ARM32)")

        self.segments = []      # (vmaddr, fileoff, filesz)
        self.code_sections = {} # 1-based n_sect -> (addr, end_addr)
        self.symtab = None      # (symoff, nsyms, stroff, strsize)
        self.encrypted = None   # (cryptoff, cryptsize, cryptid) if cryptid != 0

        pos = 28
        sect_idx = 0
        for _ in range(ncmds):
            if pos + 8 > len(d):
                break
            cmd, cmdsize = struct.unpack_from("<II", d, pos)
            if cmd == self.LC_SEGMENT and cmdsize >= 56:
                _segname, vmaddr, _vmsz, fileoff, filesz, _mp, _ip, nsects, _fl = struct.unpack_from(
                    "<16sIIIIIIII", d, pos + 8
                )
                if filesz > 0:
                    self.segments.append((vmaddr, fileoff, filesz))
                spos = pos + 56
                for _ in range(nsects):
                    sect_idx += 1
                    if spos + 68 > pos + cmdsize:
                        break
                    _sname, _gname, saddr, ssize, _soff, _sal, _sr, _snr, sflags = struct.unpack_from(
                        "<16s16sIIIIIII", d, spos
                    )
                    if sflags & (self.S_ATTR_PURE_INSTRUCTIONS | self.S_ATTR_SOME_INSTRUCTIONS):
                        self.code_sections[sect_idx] = (saddr, saddr + ssize)
                    spos += 68
            elif cmd == self.LC_SYMTAB and cmdsize >= 24:
                self.symtab = struct.unpack_from("<IIII", d, pos + 8)
            elif cmd == self.LC_ENCRYPTION_INFO and cmdsize >= 20:
                coff, csize, cryptid = struct.unpack_from("<III", d, pos + 8)
                if cryptid != 0:
                    self.encrypted = (coff, csize, cryptid)
            pos += cmdsize

    def functions(self):
        """(address|thumb, inferred_size, name) of defined code symbols in executable sections."""
        if not self.symtab:
            return []
        d = self.data
        symoff, nsyms, stroff, strsize = self.symtab
        strend = stroff + strsize
        by_sect = {}
        for i in range(nsyms):
            o = symoff + i * 12
            if o + 12 > len(d):
                break
            strx, n_type, n_sect, n_desc, n_value = struct.unpack_from("<IBBHI", d, o)
            if n_type & 0xE0:  # N_STAB debug entry
                continue
            if (n_type & 0x0E) != 0x0E or n_sect not in self.code_sections:  # N_SECT in code section
                continue
            s0 = stroff + strx
            if s0 >= strend:
                continue
            s1 = d.find(b"\0", s0, strend)
            if s1 < 0 or s1 == s0:
                continue
            name = d[s0:s1].decode("ascii", "replace")
            if name.startswith("__Z"):  # normalize Mach-O leading '_' on C++ mangled symbols
                name = name[1:]
            thumb = 1 if (n_desc & self.N_ARM_THUMB_DEF) else 0
            by_sect.setdefault(n_sect, []).append((n_value, thumb, name))

        out = []
        for n_sect, entries in by_sect.items():
            _, sect_end = self.code_sections[n_sect]
            entries.sort(key=lambda e: (e[0], e[2]))
            unique_addrs = sorted({e[0] for e in entries})
            next_addr = {}
            for idx, a in enumerate(unique_addrs):
                next_addr[a] = unique_addrs[idx + 1] if idx + 1 < len(unique_addrs) else sect_end
            seen = set()
            for addr, thumb, name in entries:
                key = (addr | thumb, name)
                if key in seen:
                    continue
                seen.add(key)
                sz = max(0, min(next_addr[addr] - addr, 0x4000))
                out.append((addr | thumb, sz, name))
        return sorted(out)

    def read(self, va, size):
        for seg_va, off, filesz in self.segments:
            if seg_va <= va < seg_va + filesz:
                start = off + va - seg_va
                length = min(size, seg_va + filesz - va)
                if self.encrypted:
                    coff, csize, cryptid = self.encrypted
                    if start < coff + csize and start + length > coff:
                        sys.exit(
                            f"{self.path!r}: code at {va:#x} (file {start:#x}) is FairPlay-encrypted "
                            f"(LC_ENCRYPTION_INFO cryptid={cryptid}); use a decrypted binary for disassembly "
                            f"(--grep still works on symbol names)"
                        )
                return self.data[start:start + length]
        return b""


def open_binary(path):
    data = load_binary_bytes(path)
    if len(data) < 4:
        sys.exit(f"{path!r} is too small to be an ELF or Mach-O binary")
    if data[:4] == b"\x7fELF":
        return Elf(path, data)
    magic = struct.unpack_from("<I", data, 0)[0]
    if magic in (0xFEEDFACE, 0xBEBAFECA):
        return MachO(path, data)
    sys.exit(f"{path!r} is not a supported ELF or 32-bit ARM Mach-O binary (magic={data[:4].hex()})")


def demangle(names):
    try:
        out = subprocess.run(["c++filt"], input="\n".join(names), capture_output=True, text=True).stdout
        out = out.split("\n")
        return out if len(out) >= len(names) else names
    except OSError:
        return names


def main(argv):
    opts, rest = parse_args(argv)
    if rest and os.path.isfile(rest[0]) and not rest[0].startswith("0x"):
        global LIB
        LIB = rest.pop(0)
    binary = open_binary(LIB)
    syms = binary.functions()
    if opts["grep"]:
        pattern = re.compile(opts["grep"])
        for name in sorted({s[2] for s in syms if pattern.search(s[2])}):
            print(name)
        return
    if not rest:
        sys.exit(__doc__)
    q = rest[0]
    explicit = int(rest[1]) if len(rest) > 1 else None

    if q.startswith("0x"):
        va = int(q, 16)
        thumb = va & 1
        va &= ~1
        name = q
        size = (explicit or 80) * 4
    else:
        exact = [s for s in syms if s[2] == q]
        cands = exact or sorted((s for s in syms if q in s[2]), key=lambda s: len(s[2]))
        if not cands:
            sys.exit(f"no symbol containing {q!r} (try --grep)")
        if not exact:
            for c in cands[:8]:
                print("cand:", hex(c[0]), c[1], c[2])
        va, size, name = cands[0]
        thumb = va & 1
        va &= ~1
        if explicit:
            size = min(size or explicit * 4, explicit * 4)
        elif not size:
            size = 80 * 4

    names = None
    addrs = None
    if opts["symbolize"]:
        ordered = sorted((s[0] & ~1, s[2]) for s in syms)
        addrs = [a for a, _ in ordered]
        names = demangle([n for _, n in ordered])
        starts = ordered

    def target_name(a):
        i = bisect.bisect_right(addrs, a) - 1
        if i < 0:
            return hex(a)
        return names[i] + ("" if a == starts[i][0] else "+%#x" % (a - starts[i][0]))

    try:
        from capstone import CS_ARCH_ARM, CS_MODE_ARM, CS_MODE_THUMB, Cs
    except ImportError:
        sys.exit("capstone is required for disassembly (pip install capstone); --grep works without it")

    md = Cs(CS_ARCH_ARM, CS_MODE_THUMB if thumb else CS_MODE_ARM)
    print(f"== {name} @ {va:#x} size {size} {'thumb' if thumb else 'arm'}")
    for i in md.disasm(binary.read(va, size), va):
        extra = ""
        if names and i.mnemonic in ("bl", "blx") and i.op_str.startswith("#"):
            extra = "  ; " + target_name(int(i.op_str[1:], 16))[:110]
        print(f"{i.address:08x}: {i.mnemonic:8s} {i.op_str}{extra}")


if __name__ == "__main__":
    main(sys.argv[1:])
