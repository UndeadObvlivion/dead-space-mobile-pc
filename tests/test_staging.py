"""Check the CI packaging allowlist with synthetic executables and notices."""
import contextlib
import hashlib
import importlib.util
import io
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch


TOOLS = Path(__file__).resolve().parents[1] / "tools"
sys.path.insert(0, str(TOOLS))
spec = importlib.util.spec_from_file_location("stage_build", TOOLS / "stage_build.py")
staging = importlib.util.module_from_spec(spec)
spec.loader.exec_module(staging)


def synthetic_elf(machine, *, elf_class=2, elf_data=1, e_type=3):
    """Minimal 64-byte synthetic ELF header with zero instructions."""
    buf = bytearray(64)
    buf[:4] = b"\x7fELF"
    buf[4] = elf_class
    buf[5] = elf_data
    buf[6] = 1
    endian = "<" if elf_data == 1 else ">"
    struct.pack_into(endian + "HH", buf, 16, e_type, machine)
    return bytes(buf)


def synthetic_macho(cputype=0x0100000C, filetype=2, magic=0xFEEDFACF):
    """Minimal 32-byte synthetic 64-bit Mach-O header with zero instructions."""
    buf = bytearray(32)
    struct.pack_into("<IIII", buf, 0, magic, cputype, 0, filetype)
    return bytes(buf)


class StagingTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.build = self.root / "build"
        self.output = self.root / "staging"
        sources = [self.build / "deadspace.exe", self.root / "README.md",
                   self.root / "docs/DEVELOPMENT.md", self.root / "docs/licenses/Boost-1.0.txt"]
        sources += [self.root / "external/dynarmic" / name for name in staging.BUNDLED_NOTICES]
        sources += [self.root / "mingw/share/licenses" / name / "LICENSE" for name in staging.MINGW_NOTICES]
        for path in sources:
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text("synthetic test input", encoding="utf-8")
        (self.build / "deadspace").write_bytes(synthetic_elf(62))

    def stage(self, platform="linux-x86_64", prefix=True, extra_args=()):
        args = ["stage_build.py", "--platform", platform, "--build-dir", str(self.build), "--output", str(self.output)]
        if prefix:
            args += ["--mingw-prefix", str(self.root / "mingw")]
        args += list(extra_args)
        with patch.object(staging, "ROOT", self.root), patch.object(sys, "argv", args), \
                patch("subprocess.check_output", return_value="synthetic-revision\n"), \
                contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
            staging.main()

    def test_allowlist_excludes_private_build_files(self):
        (self.build / "private.apk").write_text("synthetic", encoding="utf-8")
        (self.build / "gamedata").mkdir()
        (self.build / "gamedata/private.txt").write_text("synthetic", encoding="utf-8")
        self.stage()
        self.assertFalse((self.output / "private.apk").exists())
        self.assertFalse((self.output / "gamedata").exists())
        self.assertTrue((self.output / "licenses/dynarmic.txt").is_file())
        for line in (self.output / "SHA256SUMS.txt").read_text(encoding="utf-8").splitlines():
            digest, name = line.split("  ", 1)
            self.assertEqual(digest, hashlib.sha256((self.output / name).read_bytes()).hexdigest())

    def test_windows_notices(self):
        self.stage("windows-x86_64")
        self.assertTrue((self.output / "deadspace.exe").is_file())
        self.assertTrue((self.output / "licenses/SDL2/LICENSE").is_file())
        self.assertFalse((self.output / "deadspace").exists())

    def test_windows_sdl2_compat_notices(self):
        sdl2_dir = self.root / "mingw/share/licenses/SDL2"
        (sdl2_dir / "LICENSE").unlink()
        sdl2_dir.rmdir()
        for rel in ("mingw/share/licenses/sdl2-compat/LICENSE.txt", "mingw/share/licenses/SDL3/LICENSE.txt"):
            path = self.root / rel
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text("synthetic sdl notice", encoding="utf-8")
        self.stage("windows-x86_64")
        self.assertTrue((self.output / "licenses/sdl2-compat/LICENSE.txt").is_file())
        self.assertTrue((self.output / "licenses/SDL3/LICENSE.txt").is_file())
        self.assertFalse((self.output / "licenses/SDL2").exists())

    def test_windows_missing_both_sdl2_and_compat_notices_fails(self):
        sdl2_dir = self.root / "mingw/share/licenses/SDL2"
        (sdl2_dir / "LICENSE").unlink()
        sdl2_dir.rmdir()
        with self.assertRaises(SystemExit):
            self.stage("windows-x86_64")
        self.assertFalse(self.output.exists())

    def test_debug_guide_is_allowlisted_without_copying_other_docs(self):
        (self.root / "CREDITS.md").write_text("synthetic credits", encoding="utf-8")
        (self.root / "docs/debug_menu.md").write_text("synthetic guide", encoding="utf-8")
        (self.root / "docs/private.log").write_text("synthetic private log", encoding="utf-8")
        self.stage()
        self.assertEqual((self.output / "CREDITS.md").read_text(encoding="utf-8"), "synthetic credits")
        self.assertEqual((self.output / "docs/debug_menu.md").read_text(encoding="utf-8"), "synthetic guide")
        self.assertFalse((self.output / "docs/private.log").exists())

    def test_existing_output_is_never_deleted(self):
        self.output.mkdir()
        marker = self.output / "keep.txt"
        marker.write_text("keep", encoding="utf-8")
        with self.assertRaises(SystemExit):
            self.stage()
        self.assertEqual(marker.read_text(encoding="utf-8"), "keep")

    def test_apk_guides_are_allowlisted_but_private_cases_are_not(self):
        for name in ("APK_IMPORT.md", "ANDROID_ASSET_SUPPORT.md"):
            (self.root / "docs" / name).write_text("synthetic APK guide", encoding="utf-8")
        (self.build / "test-A").mkdir()
        (self.build / "test-A/import.log").write_text("synthetic private log", encoding="utf-8")
        self.stage()
        self.assertTrue((self.output / "docs/APK_IMPORT.md").is_file())
        self.assertTrue((self.output / "docs/ANDROID_ASSET_SUPPORT.md").is_file())
        self.assertFalse((self.output / "test-A").exists())

    def test_missing_binary_fails_before_staging(self):
        (self.build / "deadspace").unlink()
        with self.assertRaises(SystemExit):
            self.stage()
        self.assertFalse(self.output.exists())

    def test_rendering_guides_are_allowlisted_without_other_docs(self):
        for name in ("RENDERING.md", "NATIVE_PREPARATION.md"):
            (self.root / "docs" / name).write_text("synthetic rendering guide", encoding="utf-8")
        (self.root / "docs" / "unrelated.md").write_text("not allowlisted", encoding="utf-8")
        self.stage()
        for name in ("RENDERING.md", "NATIVE_PREPARATION.md"):
            self.assertTrue((self.output / "docs" / name).is_file())
        self.assertFalse((self.output / "docs" / "unrelated.md").exists())

    def test_renamed_guest_code_is_rejected(self):
        (self.build / "deadspace.exe").write_bytes(b"dex\n035\0synthetic")
        with self.assertRaises(SystemExit) as result:
            self.stage("windows-x86_64")
        self.assertEqual(result.exception.code, 1)

    def test_windows_requires_dependency_notices(self):
        with self.assertRaises(SystemExit):
            self.stage("windows-x86_64", prefix=False)
        self.assertFalse(self.output.exists())

    def test_linux_aarch64_staging_and_elf_validation(self):
        (self.build / "deadspace").write_bytes(synthetic_elf(183))
        self.stage("linux-aarch64", prefix=False)
        self.assertTrue((self.output / "deadspace").is_file())
        self.assertTrue((self.output / "licenses/oaknut.txt").is_file())
        self.assertFalse((self.output / "licenses/xbyak.txt").exists())
        self.assertIn("4096/16384/65536-byte host page sizes", (self.output / "BUILD_INFO.txt").read_text(encoding="utf-8"))

    def test_wrong_architecture_and_malformed_linux_elf_rejected(self):
        cases = [
            ("linux-aarch64", synthetic_elf(62)),                   # x86-64 binary labeled arm64
            ("linux-x86_64", synthetic_elf(183)),                   # arm64 binary labeled x86-64
            ("linux-aarch64", synthetic_elf(40, elf_class=1)),      # ARM32 ELF32
            ("linux-aarch64", synthetic_elf(183, elf_data=2)),      # big-endian ELF64
            ("linux-aarch64", b"\x7fELFshort"),                     # truncated
        ]
        for platform, payload in cases:
            with self.subTest(platform=platform, size=len(payload)):
                (self.build / "deadspace").write_bytes(payload)
                with self.assertRaises(SystemExit):
                    self.stage(platform, prefix=False)
                self.assertFalse(self.output.exists())

    def test_macos_arm64_staging_dylibs_and_playtest_guide(self):
        (self.build / "deadspace").write_bytes(synthetic_macho(0x0100000C, 2))
        (self.root / "docs/MACOS_PLAYTEST.md").write_text("synthetic macOS guide", encoding="utf-8")
        lib_dir = self.build / "macos-libs"
        lib_dir.mkdir()
        (lib_dir / "libSDL2-2.0.0.dylib").write_bytes(synthetic_macho(0x0100000C, 6))
        lic_dir = self.build / "macos-licenses" / "sdl2"
        lic_dir.mkdir(parents=True)
        (lic_dir / "LICENSE.txt").write_text("synthetic SDL2 license", encoding="utf-8")
        self.stage("macos-arm64", prefix=False, extra_args=[
            "--macos-lib-dir", str(lib_dir),
            "--macos-license-dir", str(self.build / "macos-licenses"),
        ])
        self.assertTrue((self.output / "deadspace").is_file())
        self.assertTrue((self.output / "lib/libSDL2-2.0.0.dylib").is_file())
        self.assertTrue((self.output / "docs/MACOS_PLAYTEST.md").is_file())
        self.assertTrue((self.output / "licenses/oaknut.txt").is_file())
        self.assertTrue((self.output / "licenses/sdl2/LICENSE.txt").is_file())
        self.assertFalse((self.output / "licenses/xbyak.txt").exists())
        info = (self.output / "BUILD_INFO.txt").read_text(encoding="utf-8")
        self.assertIn("EXPERIMENTAL PLAYTEST", info)
        self.assertIn("Legacy renderer only", info)

    def test_macos_wrong_macho_rejected(self):
        cases = [
            synthetic_macho(0x01000007, 2),       # x86_64 Mach-O labeled arm64
            synthetic_macho(0x0100000C, 6),       # dylib where executable expected
            synthetic_elf(183),                   # Linux ELF64 labeled macOS
            b"\xcf\xfa\xed\xfe",                  # truncated
        ]
        for payload in cases:
            with self.subTest(size=len(payload)):
                (self.build / "deadspace").write_bytes(payload)
                with self.assertRaises(SystemExit):
                    self.stage("macos-arm64", prefix=False)
                self.assertFalse(self.output.exists())


if __name__ == "__main__":
    unittest.main()
