#!/usr/bin/env python3
"""Create a fresh, allowlisted CI artifact directory. Never copy a build tree."""
import argparse
import hashlib
from pathlib import Path
import shutil
import subprocess

from check_assets import check_package
from release_package import PLATFORMS, release_commit, verify_linux_elf


ROOT = Path(__file__).resolve().parents[1]
COMMON_BUNDLED_NOTICES = {
    "LICENSE.txt": "dynarmic.txt",
    "externals/fmt/LICENSE": "fmt.txt",
    "externals/mcl/LICENSE": "mcl.txt",
    "externals/robin-map/LICENSE": "robin-map.txt",
}
X86_64_BUNDLED_NOTICES = {
    "externals/xbyak/COPYRIGHT": "xbyak.txt",
    "externals/zycore/LICENSE": "zycore.txt",
    "externals/zydis/LICENSE": "zydis.txt",
}
AARCH64_BUNDLED_NOTICES = {
    "externals/oaknut/LICENSE": "oaknut.txt",
}
BUNDLED_NOTICES = {**COMMON_BUNDLED_NOTICES, **X86_64_BUNDLED_NOTICES, **AARCH64_BUNDLED_NOTICES}


def bundled_notices_for(platform):
    if platform == "linux-aarch64":
        return {**COMMON_BUNDLED_NOTICES, **AARCH64_BUNDLED_NOTICES}
    return {**COMMON_BUNDLED_NOTICES, **X86_64_BUNDLED_NOTICES}
MINGW_NOTICES = ("SDL2", "zlib", "libgcc", "libstdc++", "libwinpthread", "headers", "crt", "libiconv")


def collect_mingw_notices(mingw_prefix):
    """Collect (source_path, dest_relpath) pairs for Windows MinGW dependency notices.

    MSYS2 dropped mingw-w64-SDL2 in favor of mingw-w64-sdl2-compat (which statically
    bundles SDL3 on MinGW), so accept either classic SDL2 or sdl2-compat (+ SDL3).
    """
    licenses_root = mingw_prefix / "share" / "licenses"

    def dir_files(directory):
        return sorted(p for p in directory.rglob("*") if p.is_file()) if directory.is_dir() else []

    collected = {}
    for dependency in MINGW_NOTICES:
        if dependency == "SDL2":
            sdl2_dir = licenses_root / "SDL2"
            sdl2_notices = dir_files(sdl2_dir)
            if sdl2_notices:
                for source in sdl2_notices:
                    collected[source] = f"licenses/SDL2/{source.relative_to(sdl2_dir).as_posix()}"
                continue
            compat_dir = licenses_root / "sdl2-compat"
            compat_notices = dir_files(compat_dir)
            if not compat_notices:
                raise ValueError(f"missing dependency notices: {sdl2_dir} (or {compat_dir})")
            for source in compat_notices:
                collected[source] = f"licenses/sdl2-compat/{source.relative_to(compat_dir).as_posix()}"
            for sdl3_dir in (licenses_root / "SDL3", mingw_prefix / "licenses" / "SDL3"):
                sdl3_notices = dir_files(sdl3_dir)
                if sdl3_notices:
                    for source in sdl3_notices:
                        collected[source] = f"licenses/SDL3/{source.relative_to(sdl3_dir).as_posix()}"
                    break
            continue
        directory = licenses_root / dependency
        notices = dir_files(directory)
        if not notices:
            raise ValueError(f"missing dependency notices: {directory}")
        for source in notices:
            collected[source] = f"licenses/{dependency}/{source.relative_to(directory).as_posix()}"
    return collected


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--platform", required=True, choices=PLATFORMS)
    parser.add_argument("--build-dir", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--mingw-prefix", type=Path, help="Windows toolchain prefix, e.g. /mingw64")
    parser.add_argument("--source-root", type=Path, help="source checkout supplying docs, notices and provenance")
    parser.add_argument("--release-tag", help="require HEAD to match this main-ancestry tag")
    args = parser.parse_args()
    root = args.source_root.resolve() if args.source_root else ROOT
    revision = subprocess.check_output(["git", "-C", str(root), "rev-parse", "HEAD"], text=True).strip()
    if args.release_tag:
        try:
            if release_commit(root, args.release_tag) != revision:
                parser.error("release staging requires HEAD to be the tagged commit")
        except (ValueError, subprocess.CalledProcessError) as error:
            parser.error(f"cannot validate release tag before staging: {error}")
    executable = "deadspace.exe" if args.platform == "windows-x86_64" else "deadspace"
    files = {
        args.build_dir / executable: executable,
        root / "README.md": "README.md",
        root / "docs" / "DEVELOPMENT.md": "DEVELOPMENT.md",
        root / "docs" / "licenses" / "Boost-1.0.txt": "licenses/Boost-1.0.txt",
    }
    # Optional for exact-tag backfills predating this documentation. Never copy
    # the docs directory wholesale; diagnostics and private fixtures stay out.
    credits_file = root / "CREDITS.md"
    if credits_file.exists():
        files[credits_file] = "CREDITS.md"
    debug_guide = root / "docs" / "debug_menu.md"
    if debug_guide.exists():
        files[debug_guide] = "docs/debug_menu.md"
    for name in ("APK_IMPORT.md", "ANDROID_ASSET_SUPPORT.md", "RENDERING.md", "NATIVE_PREPARATION.md"):
        guide = root / "docs" / name
        if guide.exists():
            files[guide] = "docs/" + name
    for source, destination in bundled_notices_for(args.platform).items():
        files[root / "external" / "dynarmic" / source] = "licenses/" + destination
    if args.platform == "windows-x86_64":
        if not args.mingw_prefix:
            parser.error("Windows staging requires --mingw-prefix for runtime/dependency notices")
        try:
            files.update(collect_mingw_notices(args.mingw_prefix))
        except ValueError as error:
            parser.error(str(error))
    # Refuse reuse rather than risking stale private data or deleting user files.
    if args.output.exists():
        parser.error("output must not already exist; choose a fresh staging directory")
    for source in files:
        if not source.is_file() or source.is_symlink():
            parser.error(f"missing or unsafe allowlisted input: {source}")
    try:
        verify_linux_elf(args.build_dir / executable, args.platform)
    except ValueError as error:
        parser.error(str(error))
    args.output.mkdir(parents=True)
    for source, destination in files.items():
        (args.output / destination).parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source, args.output / destination)
    build_kind = (f"Tag: {args.release_tag}\nRelease build" if args.release_tag else "Development build")
    runtime_note = (
        "Linux ARM64 supports 4096/16384/65536-byte host page sizes (detected at runtime) and requires SDL2, OpenGL, zlib and the host C/C++ runtimes.\n"
        if args.platform == "linux-aarch64"
        else "Linux requires SDL2, OpenGL, zlib and the host C/C++ runtimes.\n"
    )
    (args.output / "BUILD_INFO.txt").write_text(
        f"Platform: {args.platform}\nCommit: {revision}\n"
        f"{build_kind}: no game data included; supply your own APK.\n"
        f"{runtime_note}",
        encoding="utf-8",
    )
    checksums = []
    for path in sorted(args.output.rglob("*")):
        if path.is_file():
            checksums.append(f"{hashlib.sha256(path.read_bytes()).hexdigest()}  {path.relative_to(args.output).as_posix()}")
    with (args.output / "SHA256SUMS.txt").open("w", encoding="utf-8", newline="\n") as stream:
        stream.write("\n".join(checksums) + "\n")
    failures = check_package(args.output)
    if failures:
        parser.exit(1, "Staging rejected:\n" + "\n".join(failures) + "\n")
    print(f"Staged checked {args.platform} development build in {args.output}")


if __name__ == "__main__":
    main()
