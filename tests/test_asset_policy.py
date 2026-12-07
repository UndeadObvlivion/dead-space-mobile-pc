"""Synthetic policy tests; no game data or binary fixtures are stored in Git."""
import importlib.util
import io
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
import zipfile


ROOT = Path(__file__).resolve().parents[1]
CHECKER = ROOT / "tools" / "check_assets.py"
spec = importlib.util.spec_from_file_location("check_assets", CHECKER)
policy = importlib.util.module_from_spec(spec)
spec.loader.exec_module(policy)


class AssetPolicyTests(unittest.TestCase):
    def test_private_paths(self):
        for name in ("Game.APK", "Game.IPA", "x/game.obb", "gamedata/file", "assets/file", "ios_assets/file",
                     "published_ipad2/tex.png", "x/userdata/save", "weapons.fsb", "deadspace.fev",
                     "texture_hd/0123456789abcdef.ktx", "hd/pack.ktx", "export.wav", "clip.mp3", "audio.raw",
                     "mods/textures/_dump/123.png", "texture.m3g", "data.sbin", "soundBase.sb",
                     "subtitles.sb", "clip.sps", "clip.sph", "libDeadSpace.so", "deadspace.bin",
                     "gamedata\\file", "../outside", "C:/outside"):
            with self.subTest(name=name):
                self.assertIsNotNone(policy.path_problem(name))

    def test_source_and_port_binary_paths(self):
        for name in ("src/apk.cpp", "src/asset_file.h", "tests/test_apk.cpp", "deadspace.exe", "deadspace"):
            self.assertIsNone(policy.path_problem(name))

    def test_renamed_guest_library(self):
        elf = bytearray(64)
        elf[:6] = b"\x7fELF\x01\x01"
        elf[18] = 40  # ARM32 ELF32 (guest library)
        self.assertIsNotNone(policy.content_problem(io.BytesIO(elf)))
        elf[4] = 2  # ELF64 host executable (x86-64 / AArch64) is not the guest library.
        elf[18] = 62  # EM_X86_64
        self.assertIsNone(policy.content_problem(io.BytesIO(elf)))
        elf[18] = 183  # EM_AARCH64
        self.assertIsNone(policy.content_problem(io.BytesIO(elf)))
        # 32-bit ARM Mach-O & FSB4 are rejected; 64-bit host Mach-O (macOS arm64 binary) is allowed.
        self.assertIsNotNone(policy.content_problem(io.BytesIO(b"FSB4" + b"\x00" * 44)))
        macho32 = b"\xce\xfa\xed\xfe" + (12).to_bytes(4, "little") + b"\x00" * 24
        self.assertIsNotNone(policy.content_problem(io.BytesIO(macho32)))
        fat_arm = b"\xca\xfe\xba\xbe" + (2).to_bytes(4, "big") + (12).to_bytes(4, "big") + b"\x00" * 20
        self.assertIsNotNone(policy.content_problem(io.BytesIO(fat_arm)))
        macho64 = b"\xcf\xfa\xed\xfe" + (0x0100000c).to_bytes(4, "little") + b"\x00" * 24
        self.assertIsNone(policy.content_problem(io.BytesIO(macho64)))

    def test_archive_contents(self):
        for name, rejected in (("assets/private.txt", True), ("classes.dex", True), ("deadspace.exe", False)):
            stream = io.BytesIO()
            with zipfile.ZipFile(stream, "w") as archive:
                archive.writestr(name, b"synthetic test content")
            stream.seek(0)
            self.assertEqual(policy.content_problem(stream) is not None, rejected)

    def test_nested_archive(self):
        inner = io.BytesIO()
        with zipfile.ZipFile(inner, "w") as archive:
            archive.writestr("assets/private.txt", "synthetic")
        outer = io.BytesIO()
        with zipfile.ZipFile(outer, "w") as archive:
            archive.writestr("renamed.zip", inner.getvalue())
        outer.seek(0)
        self.assertIsNotNone(policy.content_problem(outer))

    def test_package(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "deadspace.exe").write_bytes(b"synthetic host executable")
            self.assertEqual(policy.check_package(root), [])
            (root / "private.apk").write_bytes(b"synthetic")
            self.assertTrue(policy.check_package(root))

    def test_checks_index_not_working_tree(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            subprocess.run(["git", "init", "-q", directory], check=True)
            payload = root / "renamed.bin"
            payload.write_bytes(b"dex\n035\0synthetic")
            subprocess.run(["git", "add", "renamed.bin"], cwd=root, check=True)
            payload.write_text("innocent unstaged replacement", encoding="utf-8")
            result = subprocess.run([sys.executable, str(CHECKER), "--staged"], cwd=root, capture_output=True)
            self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
            self.assertIn(b"DEX", result.stderr)

    def test_tracked_check_on_clean_index(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            subprocess.run(["git", "init", "-q", directory], check=True)
            (root / "private.apk").write_bytes(b"synthetic")
            subprocess.run(["git", "add", "private.apk"], cwd=root, check=True)
            subprocess.run(["git", "-c", "user.name=Test", "-c", "user.email=test@example.invalid",
                            "commit", "-qm", "synthetic fixture"], cwd=root, check=True)
            staged = subprocess.run([sys.executable, str(CHECKER), "--staged"], cwd=root, capture_output=True)
            tracked = subprocess.run([sys.executable, str(CHECKER), "--tracked"], cwd=root, capture_output=True)
            self.assertEqual(staged.returncode, 0)
            self.assertEqual(tracked.returncode, 1)


if __name__ == "__main__":
    unittest.main()
