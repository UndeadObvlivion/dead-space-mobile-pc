#!/usr/bin/env python3
"""Bundle non-system macOS dylibs next to deadspace, rewrite load paths, and ad-hoc sign."""
import argparse
from collections import deque
from pathlib import Path
import shutil
import stat
import subprocess
import sys


SYSTEM_PREFIXES = ("/usr/lib/", "/System/Library/")
BUNDLED_PREFIXES = ("@executable_path/lib/", "@loader_path/")
SEARCH_LIB_DIRS = (Path("/opt/homebrew/lib"), Path("/usr/local/lib"))


def otool_deps(binary):
    """Return all dynamic library install names referenced by a Mach-O file."""
    out = subprocess.check_output(["otool", "-L", str(binary)], text=True)
    deps = []
    for line in out.splitlines()[1:]:
        stripped = line.strip()
        if not stripped:
            continue
        dep = stripped.split(" (", 1)[0]
        deps.append(dep)
    return deps


def otool_rpaths(binary):
    """Return LC_RPATH entries declared by a Mach-O file."""
    out = subprocess.check_output(["otool", "-l", str(binary)], text=True)
    rpaths = []
    in_rpath = False
    for line in out.splitlines():
        s = line.strip()
        if s == "cmd LC_RPATH":
            in_rpath = True
        elif s.startswith("cmd "):
            in_rpath = False
        elif in_rpath and s.startswith("path "):
            rpaths.append(s[len("path "):].split(" (", 1)[0])
            in_rpath = False
    return rpaths


def is_system_dep(dep):
    return dep.startswith(SYSTEM_PREFIXES)


def is_bundled_dep(dep):
    return dep.startswith(BUNDLED_PREFIXES)


def resolve_dep_path(dep, owner_path, rpaths):
    """Resolve a non-system Mach-O dependency string to a real file on disk."""
    candidates = []
    if dep.startswith("@rpath/"):
        rel = dep[len("@rpath/"):]
        for rp in rpaths:
            if rp.startswith("@loader_path"):
                rp_dir = owner_path.parent / rp[len("@loader_path"):].lstrip("/")
            elif rp.startswith("@executable_path"):
                rp_dir = owner_path.parent / rp[len("@executable_path"):].lstrip("/")
            else:
                rp_dir = Path(rp)
            candidates.append(rp_dir / rel)
        for lib_dir in SEARCH_LIB_DIRS:
            candidates.append(lib_dir / rel)
    elif dep.startswith("@loader_path/"):
        rel = dep[len("@loader_path/"):]
        candidates.append(owner_path.parent / rel)
    else:
        candidates.append(Path(dep))
    for candidate in candidates:
        if candidate.exists():
            return candidate.resolve()
    raise FileNotFoundError(f"cannot resolve macOS dylib {dep!r} referenced by {owner_path}")


def collect_cellar_licenses(real_dylib, license_dir):
    """Copy top-level LICENSE/COPYING notices from the Homebrew Cellar formula containing `real_dylib`."""
    parts = real_dylib.parts
    if "Cellar" not in parts:
        return
    idx = parts.index("Cellar")
    if idx + 2 >= len(parts):
        return
    formula = parts[idx + 1]
    formula_root = Path(*parts[:idx + 3])
    if not formula_root.is_dir():
        return
    dest_dir = license_dir / formula
    for item in sorted(formula_root.iterdir()):
        if not item.is_file() or item.is_symlink():
            continue
        upper = item.name.upper()
        if upper.startswith(("LICENSE", "COPYING")):
            dest_dir.mkdir(parents=True, exist_ok=True)
            shutil.copy2(item, dest_dir / item.name)


def ensure_writable(path):
    mode = path.stat().st_mode
    if not (mode & stat.S_IWUSR):
        path.chmod(mode | stat.S_IWUSR)


def bundle(binary, lib_dir, license_dir=None):
    binary = Path(binary).resolve()
    lib_dir = Path(lib_dir).resolve()
    if lib_dir.exists():
        raise ValueError(f"lib output directory already exists: {lib_dir}")
    lib_dir.mkdir(parents=True)
    if license_dir is not None:
        license_dir = Path(license_dir).resolve()
        if license_dir.exists():
            raise ValueError(f"license output directory already exists: {license_dir}")
        license_dir.mkdir(parents=True)

    # Map bundled filename -> (copied_dst_path, original_resolved_source_path)
    bundled = {}
    queue = deque()

    def register_dep(dep, owner_source, owner_rpaths):
        real_src = resolve_dep_path(dep, owner_source, owner_rpaths)
        name = Path(dep).name
        if name not in bundled:
            dst = lib_dir / name
            shutil.copy2(real_src, dst)
            ensure_writable(dst)
            bundled[name] = (dst, real_src)
            if license_dir is not None:
                collect_cellar_licenses(real_src, license_dir)
            queue.append((name, dst, real_src))
        return name

    # Rewrite direct non-system dependencies of the main executable.
    ensure_writable(binary)
    exe_rpaths = otool_rpaths(binary)
    for dep in otool_deps(binary):
        if is_system_dep(dep) or is_bundled_dep(dep):
            continue
        name = register_dep(dep, binary, exe_rpaths)
        subprocess.run(
            ["install_name_tool", "-change", dep, f"@executable_path/lib/{name}", str(binary)],
            check=True,
        )

    # Recursively inspect and rewrite each bundled dylib.
    while queue:
        name, dst, real_src = queue.popleft()
        subprocess.run(["install_name_tool", "-id", f"@loader_path/{name}", str(dst)], check=True)
        dep_rpaths = otool_rpaths(real_src)
        deps = otool_deps(dst)
        # Skip self-id if otool listed it first in dependencies.
        for dep in deps:
            if dep == f"@loader_path/{name}" or Path(dep).name == name and dep == deps[0]:
                continue
            if is_system_dep(dep) or is_bundled_dep(dep):
                continue
            child_name = register_dep(dep, real_src, dep_rpaths)
            subprocess.run(
                ["install_name_tool", "-change", dep, f"@loader_path/{child_name}", str(dst)],
                check=True,
            )
        # Homebrew's sdl2-compat dlopen()s libSDL3.0.dylib at runtime rather than declaring LC_LOAD_DYLIB.
        if "sdl2-compat" in real_src.parts and "libSDL3.0.dylib" not in bundled:
            for lib_root in SEARCH_LIB_DIRS:
                sdl3 = lib_root / "libSDL3.0.dylib"
                if sdl3.exists():
                    register_dep(str(sdl3), real_src, dep_rpaths)
                    break

    # Ad-hoc sign bundled dylibs first, then the main executable (mandatory on Apple Silicon).
    for name, (dst, _) in sorted(bundled.items()):
        subprocess.run(["codesign", "--force", "--sign", "-", str(dst)], check=True)
        subprocess.run(["codesign", "--verify", "--strict", str(dst)], check=True)
    subprocess.run(["codesign", "--force", "--sign", "-", str(binary)], check=True)
    subprocess.run(["codesign", "--verify", "--strict", str(binary)], check=True)

    # Final verification: no Homebrew or external absolute paths may remain.
    for target in [binary, *(dst for dst, _ in bundled.values())]:
        deps = otool_deps(target)
        start = 1 if target != binary else 0
        for dep in deps[start:]:
            if not is_system_dep(dep) and not is_bundled_dep(dep):
                raise RuntimeError(f"unbundled dependency {dep!r} remains in {target}")

    print(f"Bundled {len(bundled)} macOS dylib(s) in {lib_dir}: {', '.join(sorted(bundled)) or 'none'}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", type=Path, required=True, help="Path to built macOS deadspace executable")
    parser.add_argument("--lib-dir", type=Path, required=True, help="Fresh output directory for bundled .dylib files")
    parser.add_argument("--license-dir", type=Path, help="Optional fresh output directory for Homebrew dylib notices")
    args = parser.parse_args()
    try:
        bundle(args.binary, args.lib_dir, args.license_dir)
    except Exception as error:
        print(f"macOS dylib bundling failed: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
