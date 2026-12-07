"""Synthetic tests for the IPA importer (apk::import_ipa / --ipa --import-only).

All IPA and APK fixtures are generated in temporary directories; no retail assets
or real binaries are stored in Git.
"""
import argparse
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
import zipfile


IMPORTER = None


def minimal_arm32_elf():
    buf = bytearray(64)
    buf[0:4] = b"\x7fELF"
    buf[4] = 1  # ELFCLASS32
    buf[5] = 1  # ELFDATA2LSB
    buf[6] = 1  # EV_CURRENT
    struct.pack_into("<HHI", buf, 16, 3, 40, 1)  # ET_DYN, EM_ARM, EV_CURRENT
    struct.pack_into("<H", buf, 40, 52)          # e_ehsize
    return bytes(buf)


def build_zip(path: Path, members, *, corrupt_crc_for=None):
    with zipfile.ZipFile(path, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        for item in members:
            if len(item) == 2:
                name, payload = item
                zi = zipfile.ZipInfo(name)
                zi.compress_type = zipfile.ZIP_DEFLATED
                zf.writestr(zi, payload)
            else:
                name, payload, ext_attr = item
                zi = zipfile.ZipInfo(name)
                zi.compress_type = zipfile.ZIP_STORED
                zi.external_attr = ext_attr
                zf.writestr(zi, payload)
    if corrupt_crc_for is not None:
        raw = bytearray(path.read_bytes())
        target = corrupt_crc_for.encode("utf-8")
        # Flip one byte in the first matching local header CRC field (offset +14 from PK\x03\x04).
        pos = raw.find(b"PK\x03\x04")
        while pos != -1:
            nlen = struct.unpack_from("<H", raw, pos + 26)[0]
            if raw[pos + 30:pos + 30 + nlen] == target:
                raw[pos + 14] ^= 0xFF
                break
            pos = raw.find(b"PK\x03\x04", pos + 4)
        # Also flip central directory CRC so local/central match but data CRC fails.
        cpos = raw.find(b"PK\x01\x02")
        while cpos != -1:
            nlen = struct.unpack_from("<H", raw, cpos + 28)[0]
            if raw[cpos + 46:cpos + 46 + nlen] == target:
                raw[cpos + 16] ^= 0xFF
                break
            cpos = raw.find(b"PK\x01\x02", cpos + 4)
        path.write_bytes(raw)


def valid_ipa_members(tag="v1"):
    root = "Payload/Dead Space.app/"
    return [
        (root + "Info.plist", f"<plist>{tag}</plist>".encode("utf-8")),
        (root + "Dead Space", b"synthetic-macho-excluded"),
        (root + "_CodeSignature/CodeResources", b"signature-excluded"),
        (root + "SC_Info/Dead Space.sinf", b"drm-excluded"),
        (root + "FBDialog.bundle/icon.png", b"fb-excluded"),
        (root + "published_low/textures/low.m3g", b"low-res-excluded"),
        (root + "published/var/settings.sb", b"packaged-save-excluded"),
        (root + "published/models/burst_rifle.bin", f"burst-{tag}".encode("utf-8")),
        (root + "published/maps/01_survival.scene.sb", b"survival-map"),
        (root + "published/sounds/weapons.fsb", b"synthetic-fsb-payload"),
        (root + "published_ipad2/textures/wall_spec.m3g", b"hd-specular"),
        (root + "published_ipad/textures/ui_hd.m3g", b"ipad-ui"),
    ]


class IpaImportTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)

    def run_cli(self, *args):
        return subprocess.run([IMPORTER, *args], capture_output=True, text=True, timeout=30)

    def test_valid_ipa_allowlist_and_reuse_and_refuse_overwrite(self):
        ipa1 = self.root / "game1.ipa"
        ipa2 = self.root / "game2.ipa"
        dest = self.root / "gamedata"
        build_zip(ipa1, valid_ipa_members("v1"))
        build_zip(ipa2, valid_ipa_members("v2"))

        r = self.run_cli("--ipa", str(ipa1), "--game-dir", str(dest), "--import-only")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)

        ios = dest / "ios_assets"
        self.assertTrue((ios / "published/models/burst_rifle.bin").is_file())
        self.assertTrue((ios / "published/maps/01_survival.scene.sb").is_file())
        self.assertTrue((ios / "published/sounds/weapons.fsb").is_file())
        self.assertTrue((ios / "published_ipad2/textures/wall_spec.m3g").is_file())
        self.assertTrue((ios / "published_ipad/textures/ui_hd.m3g").is_file())
        # Excluded files must never be staged.
        for excluded in ("Dead Space", "_CodeSignature/CodeResources", "SC_Info/Dead Space.sinf",
                         "FBDialog.bundle/icon.png", "published_low/textures/low.m3g",
                         "published/var/settings.sb", "Info.plist"):
            self.assertFalse((ios / excluded).exists(), f"should not extract {excluded}")

        info = (ios / "IMPORT_INFO.txt").read_text(encoding="utf-8")
        self.assertIn("has_ipad2_hd=1", info)
        self.assertIn("ipad2_count=1", info)
        self.assertIn("ipad_count=1", info)
        self.assertIn("fsb_count=1", info)
        self.assertIn("has_burst_rifle=1", info)
        self.assertIn("has_survival_maps=1", info)
        self.assertIn("info_plist_sha256=", info)

        # Identical re-import reuses cleanly.
        r_same = self.run_cli("--ipa", str(ipa1), "--game-dir", str(dest), "--import-only")
        self.assertEqual(r_same.returncode, 0, r_same.stdout + r_same.stderr)
        self.assertIn("REUSED", r_same.stdout + r_same.stderr)

        # Different IPA into same destination is refused without overwriting existing files.
        r_diff = self.run_cli("--ipa", str(ipa2), "--game-dir", str(dest), "--import-only")
        self.assertNotEqual(r_diff.returncode, 0)
        self.assertEqual((ios / "published/models/burst_rifle.bin").read_text(encoding="utf-8"), "burst-v1")

    def test_combined_apk_and_ipa_import_only(self):
        apk_file = self.root / "game.apk"
        ipa_file = self.root / "game.ipa"
        dest = self.root / "combined"
        build_zip(apk_file, [
            ("lib/armeabi-v7a/libDeadSpace.so", minimal_arm32_elf()),
            ("assets/published/data/level_index.sb", b"android-level-index"),
        ])
        build_zip(ipa_file, valid_ipa_members("combo"))

        r = self.run_cli("--apk", str(apk_file), "--ipa", str(ipa_file), "--game-dir", str(dest), "--import-only")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertTrue((dest / "libDeadSpace.so").is_file())
        self.assertTrue((dest / "assets/published/data/level_index.sb").is_file())
        self.assertTrue((dest / "ios_assets/published/models/burst_rifle.bin").is_file())
        self.assertTrue((dest / "ios_assets/published_ipad2/textures/wall_spec.m3g").is_file())

    def test_rejects_malformed_and_unsafe_ipas(self):
        cases = {
            "no_app_root": [("published/models/a.bin", b"x")],
            "ambiguous_apps": [
                ("Payload/A.app/published/a.bin", b"x"),
                ("Payload/B.app/published/b.bin", b"y"),
            ],
            "no_published": [("Payload/Dead Space.app/Info.plist", b"plist")],
            "traversal": [("Payload/Dead Space.app/published/../escape.txt", b"bad")],
            "symlink": [
                ("Payload/Dead Space.app/published/link.bin", b"target", (0o120777 << 16)),
            ],
        }
        for name, members in cases.items():
            with self.subTest(case=name):
                ipa = self.root / f"{name}.ipa"
                dest = self.root / f"out_{name}"
                build_zip(ipa, members)
                r = self.run_cli("--ipa", str(ipa), "--game-dir", str(dest), "--import-only")
                self.assertNotEqual(r.returncode, 0, f"{name} should fail")
                self.assertFalse((dest / "ios_assets").exists())

        # Corrupt CRC member must fail cleanly without leaving partial output.
        bad_crc = self.root / "bad_crc.ipa"
        dest_crc = self.root / "out_crc"
        build_zip(bad_crc, valid_ipa_members("crc"),
                  corrupt_crc_for="Payload/Dead Space.app/published/models/burst_rifle.bin")
        r_crc = self.run_cli("--ipa", str(bad_crc), "--game-dir", str(dest_crc), "--import-only")
        self.assertNotEqual(r_crc.returncode, 0)
        self.assertFalse((dest_crc / "ios_assets").exists())


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--importer", required=True)
    args, rest = parser.parse_known_args()
    IMPORTER = str(Path(args.importer).resolve())
    unittest.main(argv=[sys.argv[0], *rest])
