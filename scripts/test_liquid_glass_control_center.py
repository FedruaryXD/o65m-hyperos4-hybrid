"""Unit tests for scripts/liquid_glass_control_center.py."""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

from PIL import Image, ImageDraw

SCRIPTS_DIR = Path(__file__).resolve().parent
if str(SCRIPTS_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPTS_DIR))

from egmi_res_tool import LV_IMAGE_FLAGS_COMPRESSED, bkdr1313, encode_lvgl_v9_i8  # noqa: E402
from liquid_glass_control_center import (  # noqa: E402
    extract_glyph_mask,
    infer_tile_mode,
    parse_egmi_res,
    parse_romfs,
    render_liquid_glass_tile,
    restyle_common_battery_mask,
    restyle_control_center_charge_icon,
    restyle_control_center_liquid_glass,
)
from port_q65_assets import decode_lvgl_v9_i8_body, decode_lvgl_v9_i8_to_pil  # noqa: E402


def _make_circle_tile(bg_rgba, glyph_rgba) -> Image.Image:
    img = Image.new("RGBA", (128, 128), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    d.ellipse((1, 1, 126, 126), fill=bg_rgba)
    d.rectangle((52, 44, 76, 84), fill=glyph_rgba)
    return img


class LiquidGlassControlCenterTests(unittest.TestCase):
    def test_extract_glyph_all_four_source_formats(self) -> None:
        cases = [
            ("o65m_close", (34, 34, 34, 255), (255, 255, 255, 255)),
            ("o65m_open", (39, 122, 247, 255), (255, 255, 255, 255)),
            ("q65_frosted_close", (180, 180, 180, 72), (255, 255, 255, 255)),
            ("q65_ice_white_open", (246, 248, 252, 255), (32, 118, 246, 255)),
            ("o65m_forbid", (34, 34, 34, 255), (105, 105, 105, 255)),
        ]
        for label, bg, glyph in cases:
            with self.subTest(label=label):
                img = _make_circle_tile(bg, glyph)
                mask = extract_glyph_mask(img)
                self.assertGreater(mask[64][64], 0.95)
                self.assertLess(mask[14][64], 0.05)
                self.assertEqual(mask[0][0], 0.0)

    def test_render_optical_properties_close_open_forbid(self) -> None:
        img = _make_circle_tile((34, 34, 34, 255), (255, 255, 255, 255))
        mask = extract_glyph_mask(img)

        close_tile = render_liquid_glass_tile(mask, mode="close")
        self.assertEqual(close_tile.getpixel((0, 0))[3], 0)
        # Translucent interior lets blurred watchface show through
        self.assertTrue(18 <= close_tile.getpixel((64, 20))[3] <= 42)
        # Bright Fresnel rim near top-left edge
        self.assertGreater(close_tile.getpixel((20, 20))[3], 120)
        # Crisp opaque white center glyph
        self.assertEqual(close_tile.getpixel((64, 64)), (255, 255, 255, 255))

        open_tile = render_liquid_glass_tile(mask, mode="open")
        self.assertEqual(open_tile.getpixel((0, 0))[3], 0)
        open_bg = open_tile.getpixel((64, 20))
        self.assertEqual(open_bg, (232, 235, 243, 255))  # exact Q65 #E8EBF3 ceramic ice-white
        open_glyph = open_tile.getpixel((64, 64))
        self.assertEqual(open_glyph, (71, 136, 255, 255))  # exact Q65 #4788FF HyperOS 4 blue
        rt_mask = extract_glyph_mask(open_tile)
        self.assertGreater(rt_mask[64][64], 0.95)
        self.assertLess(rt_mask[14][64], 0.05)

        forbid_tile = render_liquid_glass_tile(mask, mode="forbid")
        self.assertTrue(12 <= forbid_tile.getpixel((64, 20))[3] <= 32)
        self.assertTrue(100 <= forbid_tile.getpixel((64, 64))[3] <= 155)

    def test_restyle_preserves_flags_and_skips_non_tiles(self) -> None:
        h_close = bkdr1313("flashlight_all.bin")
        h_open = bkdr1313("disturb_open.bin")
        h_small = bkdr1313("phone_conn.bin")

        entries = {
            h_close: encode_lvgl_v9_i8(_make_circle_tile((34, 34, 34, 255), (255, 255, 255, 255)), compress=True),
            h_open: encode_lvgl_v9_i8(_make_circle_tile((246, 248, 252, 255), (39, 122, 247, 255)), compress=False),
            h_small: encode_lvgl_v9_i8(Image.new("RGBA", (48, 48), (255, 255, 255, 255)), compress=True),
        }
        staged = restyle_control_center_liquid_glass(entries)
        self.assertIn(h_close, staged)
        self.assertIn(h_open, staged)
        self.assertNotIn(h_small, staged)

        dec_close = decode_lvgl_v9_i8_body(staged[h_close])
        dec_open = decode_lvgl_v9_i8_body(staged[h_open])
        self.assertEqual(dec_close[:2], (128, 128))
        self.assertEqual(dec_close[3], LV_IMAGE_FLAGS_COMPRESSED)
        self.assertEqual(dec_open[:2], (128, 128))
        self.assertEqual(dec_open[3], 0)

        pil_close = decode_lvgl_v9_i8_to_pil(staged[h_close])
        pil_open = decode_lvgl_v9_i8_to_pil(staged[h_open])
        self.assertTrue(18 <= pil_close.getpixel((64, 20))[3] <= 45)
        pil_open_bg = pil_open.getpixel((64, 20))
        self.assertGreaterEqual(pil_open_bg[3], 250)
        self.assertTrue(225 <= pil_open_bg[0] <= 240)
        self.assertTrue(228 <= pil_open_bg[1] <= 242)
        self.assertTrue(236 <= pil_open_bg[2] <= 250)
        pil_open_glyph = pil_open.getpixel((64, 64))
        # disturb_open uses Q65 iris purple #785AFF (120, 90, 255)
        self.assertGreaterEqual(pil_open_glyph[2], 240)
        self.assertGreaterEqual(pil_open_glyph[0], 105)
        self.assertLessEqual(pil_open_glyph[1], 105)
        self.assertEqual(infer_tile_mode(h_open, pil_open), "open")

    def test_charge_white_strips_opaque_black_background(self) -> None:
        img = Image.new("RGBA", (16, 20), (0, 0, 0, 255))
        px = img.load()
        px[8, 5] = (255, 255, 255, 255)
        px[7, 5] = (128, 128, 128, 255)
        px[9, 5] = (8, 8, 8, 255)

        h_chg = bkdr1313("charge_white.bin")
        entries = {h_chg: encode_lvgl_v9_i8(img, compress=False)}

        staged = restyle_control_center_liquid_glass(entries)
        self.assertIn(h_chg, staged)

        dec = decode_lvgl_v9_i8_body(staged[h_chg])
        self.assertIsNotNone(dec)
        assert dec is not None
        self.assertEqual(dec[:2], (16, 20))
        self.assertEqual(dec[3], 0)

        out = decode_lvgl_v9_i8_to_pil(staged[h_chg]).convert("RGBA")
        opx = out.load()
        opaque_black = sum(
            1 for y in range(20) for x in range(16)
            if opx[x, y][3] > 200 and max(opx[x, y][:3]) < 30
        )
        self.assertEqual(opaque_black, 0)
        self.assertEqual(opx[0, 0], (0, 0, 0, 0))
        self.assertEqual(opx[9, 5], (0, 0, 0, 0))
        self.assertEqual(opx[8, 5][:3], (255, 255, 255))
        self.assertGreater(opx[8, 5][3], 240)
        self.assertEqual(opx[7, 5][:3], (255, 255, 255))
        self.assertTrue(110 <= opx[7, 5][3] <= 145)

    def test_charge_white_missing_returns_empty(self) -> None:
        self.assertEqual(restyle_control_center_charge_icon({}), {})

    def test_real_vela_app_charge_and_battery_assets_if_present(self) -> None:
        app_path = Path("/Users/vvvv/redmiwatch5esim/3.110.078/vela_app.bin")
        if not app_path.exists():
            self.skipTest("Local 3.110.078 vela_app.bin not present")

        _, root, _ = parse_romfs(app_path.read_bytes(), verify_checksums=False)

        cc_rf = root.get_file("control_center.res")
        self.assertIsNotNone(cc_rf)
        assert cc_rf is not None
        _, cc_entries = parse_egmi_res(cc_rf.data)
        h_chg = bkdr1313("charge_white.bin")
        chg_staged = restyle_control_center_charge_icon(cc_entries)
        self.assertIn(h_chg, chg_staged)
        chg_out = decode_lvgl_v9_i8_to_pil(chg_staged[h_chg]).convert("RGBA")
        cpx = chg_out.load()
        cw, ch = chg_out.size
        self.assertEqual(
            sum(1 for y in range(ch) for x in range(cw) if cpx[x, y][3] > 200 and max(cpx[x, y][:3]) < 30),
            0,
        )
        self.assertEqual(cpx[0, 0][3], 0)
        self.assertGreater(sum(1 for y in range(ch) for x in range(cw) if cpx[x, y][3] > 200), 60)

        common_rf = root.get_file("common.res")
        self.assertIsNotNone(common_rf)
        assert common_rf is not None
        _, cm_entries = parse_egmi_res(common_rf.data)
        h_bat = bkdr1313("battery_around.bin")
        bat_staged = restyle_common_battery_mask(cm_entries)
        self.assertIn(h_bat, bat_staged)
        bat_out = decode_lvgl_v9_i8_to_pil(bat_staged[h_bat]).convert("RGBA")
        bpx = bat_out.load()
        bw, bh = bat_out.size
        self.assertEqual(
            sum(1 for y in range(bh) for x in range(bw) if bpx[x, y][3] > 200 and max(bpx[x, y][:3]) < 30),
            0,
        )


    def test_q65_synthesized_glyphs_for_o65m_exclusive_tiles(self) -> None:
        from PIL import Image, ImageDraw

        # Dummy 128x128 stock circular tiles
        dummy = Image.new("RGBA", (128, 128), (0, 0, 0, 0))
        d = ImageDraw.Draw(dummy)
        d.ellipse((1, 1, 126, 126), fill=(32, 32, 32, 255))
        d.rectangle((56, 56, 72, 72), fill=(255, 255, 255, 255))
        raw = encode_lvgl_v9_i8(dummy, compress=True)

        names = [
            "air_mode_close.bin", "air_mode_open.bin", "air_mode_forbid.bin",
            "mobile_network_close.bin", "mobile_network_open.bin", "mobile_network_forbid.bin",
            "interconnect_close.bin", "interconnect_open.bin",
        ]
        entries = {bkdr1313(n): raw for n in names}
        staged = restyle_control_center_liquid_glass(entries)
        self.assertEqual(len(staged), len(names))
        for n in ("air_mode_open.bin", "mobile_network_open.bin", "interconnect_open.bin"):
            im = decode_lvgl_v9_i8_to_pil(staged[bkdr1313(n)])
            bg = im.getpixel((64, 16))
            self.assertGreaterEqual(bg[3], 250)
            self.assertTrue(225 <= bg[0] <= 240 and 236 <= bg[2] <= 250)


if __name__ == "__main__":
    unittest.main()
