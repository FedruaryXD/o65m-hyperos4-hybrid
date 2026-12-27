/* Host unit tests for music_player Q8 volume table and LRC lyrics parser. */
#define MP_HOST_TEST 1
#include "../canopus/modules/music-player-o65m/music_player.c"

#include <stdio.h>
#include <string.h>

static int g_failures = 0;

#define CHECK(cond, msg) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, (msg)); \
        g_failures++; \
    } \
} while (0)

static float bits_to_f32(uint32_t bits)
{
    float f = 0.0f;
    memcpy(&f, &bits, sizeof(f));
    return f;
}

static void test_volume_table(void)
{
    int i;
    CHECK(k_vol_101_q8[0] == 0u, "q8[0] must be 0 (mute)");
    CHECK(k_vol_101_q8[1] == 2u, "q8[1] must be 2");
    CHECK(k_vol_101_q8[100] == 256u, "q8[100] must be 256 (unity)");
    CHECK(k_vol_101_f32[0] == 0x00000000u, "f32[0] must be 0.0f");
    CHECK(k_vol_101_f32[100] == 0x3f800000u, "f32[100] must be 1.0f");

    for (i = 0; i <= 100; i++) {
        float f = bits_to_f32(k_vol_101_f32[i]);
        int got_q8 = (int)((double)f * 256.0 + 0.5);
        CHECK(got_q8 == (int)k_vol_101_q8[i], "f32 round-trip must match Q8 integer exactly");
        if (i > 0) {
            CHECK(k_vol_101_q8[i] > k_vol_101_q8[i - 1], "Q8 table must be strictly monotonic");
        }
    }
}

static void test_lrc_parser(void)
{
    const char *sample =
        "\xEF\xBB\xBF"
        "[ti:夜曲]\r\n"
        "[ar:Tester]\r\n"
        "[al:Album]\r\n"
        "[offset:+500]\r\n"
        "[00:20.00]晚风吹过 <00:20.50>窗台\r\n"
        "[00:05.5][01:02.125]副歌重复行\r\n"
        "[00:10:25]冒号百分秒格式\r\n"
        "[00:15]无小数时间戳\r\n"
        "[00:00.20]归零保护测试\r\n"
        "[00:25.00]   \r\n"
        "[00:30.00]  最后一句歌词  \n";
    uint32_t len = 0u;
    const char *txt;

    mp_parse_lrc(sample, (uint32_t)strlen(sample));
    CHECK(s_lrc.loaded == 1u, "LRC should be marked loaded");
    CHECK(s_lrc.count == 7u, "expected 7 sorted lyric entries");

    /* [00:00.20] - 500ms => clamped to 0 */
    CHECK(s_lrc.lines[0].time_ms == 0u, "offset underflow should clamp to 0");
    txt = mp_lrc_line_text(0, &len);
    CHECK(strcmp(txt, "归零保护测试") == 0, "line 0 text mismatch");

    /* [00:05.5] - 500ms => 5000ms */
    CHECK(s_lrc.lines[1].time_ms == 5000u, "line 1 timestamp should be 5000ms");
    txt = mp_lrc_line_text(1, &len);
    CHECK(strcmp(txt, "副歌重复行") == 0, "line 1 chorus text mismatch");

    /* [00:10:25] - 500ms => 9750ms */
    CHECK(s_lrc.lines[2].time_ms == 9750u, "line 2 colon timestamp should be 9750ms");

    /* [00:15] - 500ms => 14500ms */
    CHECK(s_lrc.lines[3].time_ms == 14500u, "line 3 whole-second timestamp should be 14500ms");

    /* [00:20.00] - 500ms => 19500ms with inline tag stripped */
    CHECK(s_lrc.lines[4].time_ms == 19500u, "line 4 timestamp should be 19500ms");
    txt = mp_lrc_line_text(4, &len);
    CHECK(strcmp(txt, "晚风吹过 窗台") == 0, "enhanced inline tag should be stripped");

    /* [00:30.00] - 500ms => 29500ms trimmed */
    CHECK(s_lrc.lines[5].time_ms == 29500u, "line 5 timestamp should be 29500ms");
    txt = mp_lrc_line_text(5, &len);
    CHECK(strcmp(txt, "最后一句歌词") == 0, "line 5 whitespace trim mismatch");

    /* [01:02.125] - 500ms => 61625ms, sharing pool offset with line 1 */
    CHECK(s_lrc.lines[6].time_ms == 61625u, "line 6 millis timestamp should be 61625ms");
    CHECK(s_lrc.lines[6].off == s_lrc.lines[1].off, "multi-timestamp chorus must share pool entry");

    /* Binary search lookup boundaries */
    CHECK(mp_lrc_find_index(0u) == 0, "pos=0 -> idx 0");
    CHECK(mp_lrc_find_index(4999u) == 0, "pos=4999 -> idx 0");
    CHECK(mp_lrc_find_index(5000u) == 1, "pos=5000 -> idx 1");
    CHECK(mp_lrc_find_index(19499u) == 3, "pos=19499 -> idx 3");
    CHECK(mp_lrc_find_index(19500u) == 4, "pos=19500 -> idx 4");
    CHECK(mp_lrc_find_index(29500u) == 5, "pos=29500 -> idx 5");
    CHECK(mp_lrc_find_index(99999u) == 6, "pos=99999 -> idx 6");
}

static void test_lrc_before_first_line(void)
{
    const char *sample = "[00:12.00]First line\n[00:18.00]Second line\n";
    mp_parse_lrc(sample, (uint32_t)strlen(sample));
    CHECK(s_lrc.count == 2u, "expected 2 lines");
    CHECK(mp_lrc_find_index(0u) == -1, "before first timestamp should return -1");
    CHECK(mp_lrc_find_index(11999u) == -1, "1ms before first timestamp should return -1");
    CHECK(mp_lrc_find_index(12000u) == 0, "exact first timestamp should return 0");
}

static void test_utf8_trunc_and_split(void)
{
    char out[32];
    char dir[64];
    char stem[64];
    const char *cn = "你好世界测试歌词超长截断"; /* 12 chars = 36 bytes */
    uint32_t n;
    uint32_t i;

    out[0] = '\0';
    n = mp_append_utf8_trunc(out, 0u, sizeof(out), cn, (uint32_t)strlen(cn), 16u);
    CHECK(n <= 16u, "truncated UTF-8 must fit within max_bytes");
    CHECK(n >= 3u && strcmp(out + n - 3u, "...") == 0, "truncated UTF-8 must end with ...");
    /* Verify no broken UTF-8 lead/continuation byte before "..." */
    for (i = 0u; i + 3u < n; ) {
        uint8_t c = (uint8_t)out[i];
        if (c < 0x80u) {
            i++;
        } else if ((c & 0xE0u) == 0xC0u) {
            CHECK(i + 2u <= n - 3u, "2-byte UTF-8 truncated");
            CHECK(((uint8_t)out[i + 1u] & 0xC0u) == 0x80u, "bad 2-byte cont");
            i += 2u;
        } else if ((c & 0xF0u) == 0xE0u) {
            CHECK(i + 3u <= n - 3u, "3-byte UTF-8 truncated");
            CHECK(((uint8_t)out[i + 1u] & 0xC0u) == 0x80u, "bad 3-byte cont 1");
            CHECK(((uint8_t)out[i + 2u] & 0xC0u) == 0x80u, "bad 3-byte cont 2");
            i += 3u;
        } else {
            CHECK(0, "unexpected UTF-8 byte");
            break;
        }
    }

    mp_split_dir_stem("/data/music/Jay.Chou - 夜曲.mp3", dir, sizeof(dir), stem, sizeof(stem));
    CHECK(strcmp(dir, "/data/music") == 0, "dir split mismatch");
    CHECK(strcmp(stem, "Jay.Chou - 夜曲") == 0, "stem split mismatch (keep inner dot)");

    out[0] = '\0';
    (void)mp_append_mmss(out, 0u, sizeof(out), 65000u);
    CHECK(strcmp(out, "1:05") == 0, "mmss formatting mismatch");
}

static void test_island_formatting(void)
{
    char title[64];
    char compact[64];
    char sub[128];
    const char *sample = "[00:10.00]夜风吹过窗台\n[00:20.00]星光落满肩头\n";

    CHECK(mp_calc_progress_pct(0u, 0u) == 0, "dur=0 -> 0%");
    CHECK(mp_calc_progress_pct(0u, 100000u) == 0, "pos=0 -> 0%");
    CHECK(mp_calc_progress_pct(50000u, 100000u) == 50, "half -> 50%");
    CHECK(mp_calc_progress_pct(120000u, 100000u) == 100, "clamp >dur -> 100%");
    CHECK(mp_calc_progress_pct(3600000u, 7200000u) == 50, "large ms no overflow");

    /* Active lyric while playing */
    mp_parse_lrc(sample, (uint32_t)strlen(sample));
    mp_format_island_texts("/data/music/Jay.Chou - 夜曲.mp3", 1u, 12000u, 200000u, 0,
                           title, sizeof(title), compact, sizeof(compact), sub, sizeof(sub));
    CHECK(strcmp(title, "Jay.Chou - 夜曲") == 0, "island title strips extension");
    CHECK(strcmp(compact, "夜风吹过窗台") == 0, "island compact shows live lyric");
    CHECK(strcmp(sub, "夜风吹过窗台") == 0, "island sub shows live lyric");
    CHECK(strstr(compact, "♪") == NULL && strstr(compact, "▶") == NULL && strstr(compact, "‖") == NULL,
          "island compact must not contain tofu glyphs");
    CHECK(strstr(sub, "♪") == NULL && strstr(sub, "▶") == NULL && strstr(sub, "‖") == NULL,
          "island sub must not contain tofu glyphs");

    /* Active lyric while paused */
    mp_format_island_texts("/data/music/Jay.Chou - 夜曲.mp3", 0u, 12000u, 200000u, 0,
                           title, sizeof(title), compact, sizeof(compact), sub, sizeof(sub));
    CHECK(strcmp(compact, "已暂停") == 0, "island compact shows paused state");
    CHECK(strcmp(sub, "[已暂停] 夜风吹过窗台") == 0, "island sub prefixes paused state");

    /* Interlude before first lyric timestamp */
    mp_format_island_texts("/data/music/demo.mp3", 1u, 5000u, 200000u, -1,
                           title, sizeof(title), compact, sizeof(compact), sub, sizeof(sub));
    CHECK(strcmp(compact, "demo") == 0, "interlude compact falls back to stem");
    CHECK(strcmp(sub, "间奏 · 0:05 / 3:20") == 0, "interlude sub mismatch");

    /* No LRC loaded */
    mp_lrc_clear();
    mp_format_island_texts("/data/music/demo.mp3", 1u, 65000u, 200000u, -1,
                           title, sizeof(title), compact, sizeof(compact), sub, sizeof(sub));
    CHECK(strcmp(compact, "demo") == 0, "no-LRC compact falls back to stem");
    CHECK(strcmp(sub, "扬声器播放中 · 1:05 / 3:20") == 0, "no-LRC playing sub mismatch");

    mp_format_island_texts("/data/music/demo.mp3", 0u, 65000u, 200000u, -1,
                           title, sizeof(title), compact, sizeof(compact), sub, sizeof(sub));
    CHECK(strcmp(sub, "已暂停 · 1:05 / 3:20") == 0, "no-LRC paused sub mismatch");
}

static void test_audio_tag_parser(void)
{
    char title[64];
    char artist[64];

    /* 1. Synthetic ID3v2.3 with UTF-8 TIT2 + UTF-16LE BOM TPE1 */
    const uint8_t tit2_txt[] = "夜曲";
    const uint8_t tpe1_txt[] = { 0x01, 0xFF, 0xFE, 'J', 0, 'a', 0, 'y', 0 };
    uint8_t id3[128];
    uint32_t pos = 10u;
    uint32_t f1_sz = 1u + (uint32_t)(sizeof(tit2_txt) - 1u);
    uint32_t f2_sz = (uint32_t)sizeof(tpe1_txt);
    memset(id3, 0, sizeof(id3));
    id3[0] = 'I'; id3[1] = 'D'; id3[2] = '3'; id3[3] = 3u;
    /* TIT2 */
    memcpy(id3 + pos, "TIT2", 4);
    id3[pos + 7] = (uint8_t)f1_sz;
    id3[pos + 10] = 3u; /* UTF-8 */
    memcpy(id3 + pos + 11, tit2_txt, sizeof(tit2_txt) - 1u);
    pos += 10u + f1_sz;
    /* TPE1 */
    memcpy(id3 + pos, "TPE1", 4);
    id3[pos + 7] = (uint8_t)f2_sz;
    memcpy(id3 + pos + 10, tpe1_txt, f2_sz);
    pos += 10u + f2_sz;
    id3[9] = (uint8_t)(pos - 10u);

    CHECK(mp_parse_audio_tags(id3, pos, title, sizeof(title), artist, sizeof(artist)) == 1,
          "ID3v2.3 should parse");
    CHECK(strcmp(title, "夜曲") == 0, "ID3v2.3 UTF-8 TIT2 mismatch");
    CHECK(strcmp(artist, "Jay") == 0, "ID3v2.3 UTF-16LE TPE1 mismatch");

    /* 2. Synthetic ID3v2.4 ISO-8859-1 */
    uint8_t id3_v4[64];
    memset(id3_v4, 0, sizeof(id3_v4));
    id3_v4[0] = 'I'; id3_v4[1] = 'D'; id3_v4[2] = '3'; id3_v4[3] = 4u;
    id3_v4[9] = 16u;
    memcpy(id3_v4 + 10, "TIT2", 4);
    id3_v4[17] = 6u;
    id3_v4[20] = 0u; /* ISO-8859-1 */
    memcpy(id3_v4 + 21, "Hello", 5);
    CHECK(mp_parse_audio_tags(id3_v4, 26u, title, sizeof(title), artist, sizeof(artist)) == 1,
          "ID3v2.4 ISO-8859-1 should parse");
    CHECK(strcmp(title, "Hello") == 0, "ID3v2.4 title mismatch");

    /* 3. Synthetic FLAC VORBIS_COMMENT */
    uint8_t flac[96];
    const char *vendor = "lavf";
    const char *c1 = "TITLE=稻香";
    const char *c2 = "artist=周杰伦";
    uint32_t vlen = (uint32_t)strlen(vendor);
    uint32_t c1l = (uint32_t)strlen(c1);
    uint32_t c2l = (uint32_t)strlen(c2);
    uint32_t bsz = 4u + vlen + 4u + 4u + c1l + 4u + c2l;
    memset(flac, 0, sizeof(flac));
    memcpy(flac, "fLaC", 4);
    flac[4] = 0x84u; /* last + VORBIS_COMMENT */
    flac[7] = (uint8_t)bsz;
    pos = 8u;
    flac[pos] = (uint8_t)vlen; pos += 4u;
    memcpy(flac + pos, vendor, vlen); pos += vlen;
    flac[pos] = 2u; pos += 4u;
    flac[pos] = (uint8_t)c1l; pos += 4u;
    memcpy(flac + pos, c1, c1l); pos += c1l;
    flac[pos] = (uint8_t)c2l; pos += 4u;
    memcpy(flac + pos, c2, c2l); pos += c2l;
    CHECK(mp_parse_audio_tags(flac, pos, title, sizeof(title), artist, sizeof(artist)) == 1,
          "FLAC Vorbis comment should parse");
    CHECK(strcmp(title, "稻香") == 0, "FLAC TITLE mismatch");
    CHECK(strcmp(artist, "周杰伦") == 0, "FLAC artist mismatch");

    /* 4. Truncated/malformed buffers must not crash */
    CHECK(mp_parse_audio_tags(id3, 5u, title, sizeof(title), artist, sizeof(artist)) == 0,
          "truncated header returns 0");
    CHECK(mp_parse_audio_tags((const uint8_t *)"NOTAUDIO1234", 12u, title, sizeof(title), artist, sizeof(artist)) == 0,
          "unknown magic returns 0");
}

static void test_sync_and_shuffle_helpers(void)
{
    char enc[96];
    char name[64];
    uint32_t sz = 0u;
    uint32_t rng = 0x12345678u;
    int i;

    (void)mp_url_encode("a b-c_1.夜曲.mp3", enc, sizeof(enc));
    CHECK(strcmp(enc, "a%20b-c_1.%E5%A4%9C%E6%9B%B2.mp3") == 0, "URL percent-encode mismatch");

    CHECK(mp_parse_sync_manifest_line("12345\t夜曲.mp3\r\n", 18u, &sz, name, sizeof(name)) == 1,
          "valid mp3 manifest line");
    CHECK(sz == 12345u && strcmp(name, "夜曲.mp3") == 0, "manifest fields mismatch");
    CHECK(mp_parse_sync_manifest_line("512\t夜曲.lrc", 14u, &sz, name, sizeof(name)) == 1,
          "valid lrc manifest line");
    CHECK(mp_parse_sync_manifest_line("10\t../evil.mp3", 14u, &sz, name, sizeof(name)) == 0,
          "reject traversal in manifest");
    CHECK(mp_parse_sync_manifest_line("10\tbad.exe", 10u, &sz, name, sizeof(name)) == 0,
          "reject disallowed extension in manifest");

    for (i = 0; i < 32; i++) {
        uint32_t next = mp_pick_shuffle_index(2u, 5u, &rng);
        CHECK(next < 5u && next != 2u, "shuffle must never repeat current when count > 1");
    }
    CHECK(mp_pick_shuffle_index(0u, 1u, &rng) == 0u, "shuffle count=1 returns 0");
}

int main(void)
{
    test_volume_table();
    test_lrc_parser();
    test_lrc_before_first_line();
    test_utf8_trunc_and_split();
    test_island_formatting();
    test_audio_tag_parser();
    test_sync_and_shuffle_helpers();
    if (g_failures != 0) {
        fprintf(stderr, "FAILED: %d check(s)\n", g_failures);
        return 1;
    }
    printf("PASS: music_player Q8 volume table & LRC parser tests OK\n");
    return 0;
}
