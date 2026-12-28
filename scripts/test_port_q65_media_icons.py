"""Unit tests for HyperOS 4 (q65) media.res icon glyph-size matching."""
import sys
import unittest
from pathlib import Path
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parent))
import port_q65_assets as pq


class TestPortQ65MediaIcons(unittest.TestCase):
    def test_media_controls_registered_for_glyph_matching(self):
        expected = {
            ("media.res", "media_resume.bin"),
            ("media.res", "media_pause.bin"),
            ("media.res", "media_select_last.bin"),
            ("media.res", "media_select_next.bin"),
            ("media.res", "minus.bin"),
            ("media.res", "plus.bin"),
            ("control_center.res", "air_mode_conn.bin"),
            ("control_center.res", "phone_conn.bin"),
            ("control_center.res", "phone_disconn.bin"),
        }
        self.assertTrue(expected.issubset(pq.DIFF_DIM_GLYPH_MATCH))

    def test_glyph_match_prevents_oversized_media_icons(self):
        # Stock o65m: 96x96 canvas with 40x46 centered visible glyph (48% fill)
        o_img = Image.new("RGBA", (96, 96), (0, 0, 0, 0))
        for x in range(28, 68):
            for y in range(25, 71):
                o_img.putpixel((x, y), (255, 255, 255, 255))

        # q65: 74x74 canvas with 46x52 centered visible glyph (70% fill)
        q_img = Image.new("RGBA", (74, 74), (0, 0, 0, 0))
        for x in range(14, 60):
            for y in range(11, 63):
                q_img.putpixel((x, y), (240, 244, 255, 255))

        o_pay = pq.encode_lvgl_v9_i8(o_img, compress=True)
        q_pay = pq.encode_lvgl_v9_i8(q_img, compress=True)

        # Generic canvas-to-canvas upscale would inflate visible glyph to ~60x67
        generic_out = pq.decode_lvgl_v9_i8_to_pil(pq.transcode_q65_to_o65m_entry(q_pay, o_pay))
        gb = generic_out.getbbox()
        self.assertGreater(gb[3] - gb[1], 60)

        # Glyph-matched port must keep visible glyph within stock o65m bounds (<= 40x46)
        matched_pay = pq.transcode_q65_match_o65m_glyph_box(q_pay, o_pay)
        self.assertIsNotNone(matched_pay)
        matched_img = pq.decode_lvgl_v9_i8_to_pil(matched_pay)
        self.assertEqual(matched_img.size, (96, 96))
        mb = matched_img.getbbox()
        self.assertIsNotNone(mb)
        mw = mb[2] - mb[0]
        mh = mb[3] - mb[1]
        self.assertLessEqual(mw, 41)
        self.assertLessEqual(mh, 47)
        self.assertGreaterEqual(mh, 44)
        # Centered on stock glyph center (48, 48)
        cx = (mb[0] + mb[2]) / 2.0
        cy = (mb[1] + mb[3]) / 2.0
        self.assertAlmostEqual(cx, 48.0, delta=1.5)
        self.assertAlmostEqual(cy, 48.0, delta=1.5)

    def test_control_center_bar_air_mode_glyph_match(self):
        # Stock o65m air_mode_conn.bin: 48x48 canvas with non-zero-RGB transparent bg (71, 112, 76, 0)
        # and visible 32x30 glyph at (8, 9, 40, 39).
        o_img = Image.new("RGBA", (48, 48), (71, 112, 76, 0))
        for x in range(8, 40):
            for y in range(9, 39):
                o_img.putpixel((x, y), (255, 255, 255, 255))

        # Tightly-cropped q65 blue airplane (36x36 canvas, 34x34 visible glyph)
        q_img = Image.new("RGBA", (36, 36), (0, 0, 0, 0))
        for x in range(1, 35):
            for y in range(1, 35):
                q_img.putpixel((x, y), (71, 136, 255, 255))

        o_pay = pq.encode_lvgl_v9_i8(o_img, compress=True)
        q_pay = pq.encode_lvgl_v9_i8(q_img, compress=True)

        generic_out = pq.decode_lvgl_v9_i8_to_pil(pq.transcode_q65_to_o65m_entry(q_pay, o_pay)).convert("RGBA")
        gb = generic_out.getchannel("A").getbbox()
        self.assertIsNotNone(gb)
        self.assertGreater(gb[3] - gb[1], 42)

        matched_pay = pq.transcode_q65_match_o65m_glyph_box(q_pay, o_pay)
        self.assertIsNotNone(matched_pay)
        matched_img = pq.decode_lvgl_v9_i8_to_pil(matched_pay).convert("RGBA")
        self.assertEqual(matched_img.size, (48, 48))
        mb = matched_img.getchannel("A").getbbox()
        self.assertIsNotNone(mb)
        self.assertLessEqual(mb[2] - mb[0], 32)
        self.assertLessEqual(mb[3] - mb[1], 30)
        self.assertAlmostEqual((mb[0] + mb[2]) / 2.0, 24.0, delta=1.5)
        self.assertAlmostEqual((mb[1] + mb[3]) / 2.0, 24.0, delta=1.5)

        app_path = Path("/Users/vvvv/redmiwatch5esim/3.110.078/vela_app.bin")
        if app_path.exists():
            from egmi_res_tool import bkdr1313, parse_egmi_res, parse_romfs

            _, root, _ = parse_romfs(app_path.read_bytes(), verify_checksums=False)
            cc_rf = root.get_file("control_center.res")
            self.assertIsNotNone(cc_rf)
            _, entries = parse_egmi_res(cc_rf.data)
            real_o_pay = entries[bkdr1313("air_mode_conn.bin")]
            real_matched = pq.decode_lvgl_v9_i8_to_pil(
                pq.transcode_q65_match_o65m_glyph_box(q_pay, real_o_pay)
            ).convert("RGBA")
            self.assertEqual(real_matched.size, (48, 48))
            rb = real_matched.getchannel("A").getbbox()
            self.assertIsNotNone(rb)
            self.assertLessEqual(rb[3] - rb[1], 30)
            self.assertGreaterEqual(rb[3] - rb[1], 28)


if __name__ == "__main__":
    unittest.main()
