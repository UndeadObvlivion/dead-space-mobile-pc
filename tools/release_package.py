#!/usr/bin/env python3
"""Package/verify allowlisted portable releases, including backfills of old tags."""
import argparse
import hashlib
from pathlib import Path
import re
import stat
import struct
import subprocess
import tempfile
import zipfile

from check_assets import check_package, path_problem


PLATFORMS = ("windows-x86_64", "linux-x86_64", "linux-aarch64", "macos-arm64")
LINUX_ELF_MACHINE = {
    "linux-x86_64": 62,   # EM_X86_64
    "linux-aarch64": 183, # EM_AARCH64
}
MACHO_MAGIC_64_LE = 0xFEEDFACF
MACHO_CPU_TYPE_ARM64 = 0x0100000C
MACHO_MH_EXECUTE = 2
MACHO_MH_DYLIB = 6


def verify_macos_macho(path, platform, *, expected_filetype=MACHO_MH_EXECUTE):
    """Verify a macOS host binary or dylib is a little-endian arm64 Mach-O 64-bit file."""
    if platform != "macos-arm64":
        return
    with Path(path).open("rb") as stream:
        header = stream.read(32)
    if len(header) < 32:
        raise ValueError(f"expected arm64 Mach-O 64-bit binary for {platform}: {path}")
    magic, cputype, _cpusubtype, filetype = struct.unpack("<IIII", header[:16])
    if magic != MACHO_MAGIC_64_LE:
        raise ValueError(f"expected little-endian Mach-O 64-bit magic for {platform} (magic=0x{magic:08x}): {path}")
    if cputype != MACHO_CPU_TYPE_ARM64:
        raise ValueError(f"Mach-O CPU type mismatch for {platform}: expected arm64 (0x{MACHO_CPU_TYPE_ARM64:08x}), got 0x{cputype:08x}: {path}")
    if filetype != expected_filetype:
        raise ValueError(f"Mach-O filetype mismatch for {platform}: expected {expected_filetype}, got {filetype}: {path}")


def verify_linux_elf(path, platform):
    """Verify a Linux host executable is a little-endian ELF64 binary for `platform`."""
    expected_machine = LINUX_ELF_MACHINE.get(platform)
    if expected_machine is None:
        return
    with Path(path).open("rb") as stream:
        header = stream.read(64)
    if len(header) < 64 or header[:4] != b"\x7fELF":
        raise ValueError(f"expected ELF64 executable for {platform}: {path}")
    elf_class, elf_data = header[4], header[5]
    if elf_class != 2 or elf_data != 1:
        raise ValueError(f"expected little-endian ELF64 executable for {platform} (class={elf_class}, data={elf_data}): {path}")
    e_type, e_machine = struct.unpack("<HH", header[16:20])
    if e_type not in (2, 3):
        raise ValueError(f"expected executable or PIE ELF type for {platform} (e_type={e_type}): {path}")
    if e_machine != expected_machine:
        raise ValueError(f"ELF machine mismatch for {platform}: expected e_machine={expected_machine}, got {e_machine}: {path}")


def validate_tag(tag):
    if len(tag) > 100 or not re.fullmatch(r"v[0-9]+\.[0-9]+(?:\.[0-9]+)?(?:-[A-Za-z0-9]+(?:[.-][A-Za-z0-9]+)*)?", tag):
        raise ValueError("expected a version tag such as v1.1-rc1 or v1.1.0")
    return tag


def release_commit(root, tag):
    validate_tag(tag)
    def git(*args):
        return subprocess.check_output(["git", "-C", str(root), *args], text=True).strip()
    # A Windows command wrapper can strip the caret from ^{commit}. rev-list
    # peels lightweight/annotated tags without shell-sensitive revision syntax,
    # and still fails when the ref is missing or does not name a commit.
    commit = git("rev-list", "--max-count=1", f"refs/tags/{tag}", "--")
    if not re.fullmatch(r"[0-9a-f]{40}", commit):
        raise ValueError("invalid release commit")
    # Never turn a playtest-only integration commit into a production release.
    subprocess.run(["git", "-C", str(root), "merge-base", "--is-ancestor", commit, "origin/main"], check=True)
    return commit


def verify_stage(stage, platform, commit, tag):
    validate_tag(tag)
    if platform not in PLATFORMS or not re.fullmatch(r"[0-9a-f]{40}", commit):
        raise ValueError("invalid platform or commit")
    failures = check_package(stage)
    if failures:
        raise ValueError("; ".join(failures))
    paths = {p.relative_to(stage).as_posix(): p for p in stage.rglob("*") if p.is_file()}
    binary = "deadspace.exe" if platform == "windows-x86_64" else "deadspace"
    required = {binary, "README.md", "DEVELOPMENT.md", "BUILD_INFO.txt", "SHA256SUMS.txt"}
    if not required <= paths.keys() or not any(n.startswith("licenses/") for n in paths):
        raise ValueError("incomplete release staging")
    verify_linux_elf(paths[binary], platform)
    verify_macos_macho(paths[binary], platform, expected_filetype=MACHO_MH_EXECUTE)
    # Older release tags do not contain these explicitly allowlisted guides.
    optional_docs = {"CREDITS.md", "docs/debug_menu.md", "docs/APK_IMPORT.md", "docs/ANDROID_ASSET_SUPPORT.md",
                     "docs/RENDERING.md", "docs/NATIVE_PREPARATION.md", "docs/MACOS_PLAYTEST.md"}
    def allowed_macos_dylib(name):
        if platform != "macos-arm64":
            return False
        parts = name.split("/")
        return len(parts) == 2 and parts[0] == "lib" and parts[1].endswith(".dylib") and len(parts[1]) > len(".dylib")
    for name in paths:
        if allowed_macos_dylib(name):
            verify_macos_macho(paths[name], platform, expected_filetype=MACHO_MH_DYLIB)
        elif name not in required | optional_docs and not name.startswith("licenses/"):
            raise ValueError(f"unexpected file outside the release allowlist: {name}")
    info = paths["BUILD_INFO.txt"].read_text(encoding="utf-8").splitlines()
    if any(line not in info for line in (f"Platform: {platform}", f"Commit: {commit}", f"Tag: {tag}")):
        raise ValueError("staging provenance does not match the requested release")
    expected = {}
    for line in paths["SHA256SUMS.txt"].read_text(encoding="utf-8").splitlines():
        digest, name = line.split("  ", 1)
        if not re.fullmatch(r"[0-9a-f]{64}", digest) or path_problem(name) or name in expected:
            raise ValueError("invalid checksum manifest")
        expected[name] = digest
    if expected.keys() != paths.keys() - {"SHA256SUMS.txt"}:
        raise ValueError("checksums must cover every staged file exactly once")
    for name, digest in expected.items():
        if hashlib.sha256(paths[name].read_bytes()).hexdigest() != digest:
            raise ValueError(f"checksum mismatch: {name}")
    return paths


def package(stage, output, platform, commit, tag):
    paths = verify_stage(stage, platform, commit, tag)
    if output.exists():
        raise ValueError("output must be a new directory")
    output.mkdir(parents=True)
    stem = f"deadspace-{tag}-{platform}-portable"
    archive = output / f"{stem}.zip"
    with zipfile.ZipFile(archive, "w", compression=zipfile.ZIP_DEFLATED) as z:
        for name, path in sorted(paths.items()):
            z.write(path, f"{stem}/{name}")
    digest = hashlib.sha256(archive.read_bytes()).hexdigest()
    with archive.with_suffix(archive.suffix + ".sha256").open("w", encoding="utf-8", newline="\n") as stream:
        stream.write(f"{digest}  {archive.name}\n")
    verify_archive(archive, platform, commit, tag)
    return archive


def verify_archive(archive, platform, commit, tag):
    validate_tag(tag)
    stem = f"deadspace-{tag}-{platform}-portable"
    if archive.name != f"{stem}.zip":
        raise ValueError("unexpected archive name")
    expected = hashlib.sha256(archive.read_bytes()).hexdigest() + f"  {archive.name}\n"
    if archive.with_suffix(archive.suffix + ".sha256").read_text(encoding="utf-8") != expected:
        raise ValueError("archive checksum mismatch")
    failures = check_package(archive.parent)
    if failures:
        raise ValueError("; ".join(failures))
    with tempfile.TemporaryDirectory(prefix="deadspace-release-verify-") as temp, zipfile.ZipFile(archive) as z:
        names = set()
        for entry in z.infolist():
            if path_problem(entry.filename) or not entry.filename.startswith(stem + "/") or entry.filename in names:
                raise ValueError("unsafe/duplicate archive path")
            names.add(entry.filename)
            mode = entry.external_attr >> 16
            if stat.S_ISLNK(mode):
                raise ValueError("archive symlinks are not allowed")
        if z.testzip() is not None:
            raise ValueError("archive CRC failure")
        z.extractall(temp)
        verify_stage(Path(temp) / stem, platform, commit, tag)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("resolve", "pack", "verify"))
    parser.add_argument("--tag", required=True)
    parser.add_argument("--source-root", type=Path, default=Path.cwd())
    parser.add_argument("--platform", choices=PLATFORMS)
    parser.add_argument("--commit")
    parser.add_argument("--staging", type=Path)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--archive", type=Path)
    args = parser.parse_args()
    if args.action != "resolve" and (not args.platform or not args.commit):
        parser.error("pack/verify require --platform and --commit")
    if args.action == "pack" and (args.staging is None or args.output is None):
        parser.error("pack requires --staging and --output")
    if args.action == "verify" and args.archive is None:
        parser.error("verify requires --archive")
    try:
        if args.action == "resolve":
            print(release_commit(args.source_root, args.tag))
        elif args.action == "pack":
            print(package(args.staging, args.output, args.platform, args.commit or "", args.tag))
        else:
            verify_archive(args.archive, args.platform, args.commit or "", args.tag)
            print("Release archive verified")
    except (ValueError, OSError, subprocess.CalledProcessError, TypeError) as error:
        parser.exit(1, f"Release packaging failed: {error}\n")


if __name__ == "__main__":
    main()
