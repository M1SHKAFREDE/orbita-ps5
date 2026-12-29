// PS5-style home screen. Draws into a 1920x1080 XRGB buffer (same code on PS4 and PC).
#pragma once
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <string>
#include <set>
#include <vector>
#include <map>
#include <unordered_map>
#include <emmintrin.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include "i18n.h"
#include "rtl.h"

namespace ui {
const int W = 1920, H = 1080;
struct Game { std::string id, name, meta; uint32_t *icon; };

static uint32_t mix(uint32_t a, uint32_t b, int t) { // t: 0..255
    uint32_t rb = (((a & 0xff00ff) * (255 - t) + (b & 0xff00ff) * t) >> 8) & 0xff00ff;
    uint32_t g = (((a & 0x00ff00) * (255 - t) + (b & 0x00ff00) * t) >> 8) & 0x00ff00;
    return rb | g;
}
// line[i] = mix(src[i], colour, t), four pixels at a time; the result is the same as mix()
static void blendRow(uint32_t *out, const uint32_t *src, uint32_t colour, int t, int n) {
    int i = 0;
    const __m128i zero = _mm_setzero_si128();
    const __m128i keep = _mm_set1_epi16((short)(255 - t));
    const __m128i add = _mm_mullo_epi16(_mm_unpacklo_epi8(_mm_set1_epi32((int)(colour & 0xffffff)), zero), _mm_set1_epi16((short)t));
    const __m128i rgb = _mm_set1_epi32(0xffffff);
    for (; i + 4 <= n; i += 4) {
        __m128i p = _mm_loadu_si128((const __m128i *)(src + i));
        __m128i lo = _mm_srli_epi16(_mm_add_epi16(_mm_mullo_epi16(_mm_unpacklo_epi8(p, zero), keep), add), 8);
        __m128i hi = _mm_srli_epi16(_mm_add_epi16(_mm_mullo_epi16(_mm_unpackhi_epi8(p, zero), keep), add), 8);
        _mm_storeu_si128((__m128i *)(out + i), _mm_and_si128(_mm_packus_epi16(lo, hi), rgb));
    }
    for (; i < n; i++) out[i] = mix(src[i], colour, t);
}
static void put(uint32_t *fb, int x, int y, uint32_t c, int a) {
    if (a <= 0 || x < 0 || y < 0 || x >= W || y >= H) return;
    fb[y * W + x] = a >= 255 ? c : mix(fb[y * W + x], c, a);
}
static const uint32_t CARD = 0x0e1015; // light-mat panel fill (its darker end); the rim is lit toward #FFFFE6
static const int CARD_ALPHA = 225;
static const uint32_t ACCENT = 0x8d66ff; // the filled focus colour of buttons, switches and progress
static void lightMat(uint32_t *fb, int x, int y, int w, int h, int r, int a); // below, after cover()
// rounded rectangle; img (220x220) is stretched over it when given
static void rrect(uint32_t *fb, int x, int y, int w, int h, int r, uint32_t c, int a, const uint32_t *img = 0) {
    if (a <= 0 || w <= 0 || h <= 0) return;
    if (c == CARD && !img) { lightMat(fb, x, y, w, h, r, a); return; } // every card is the PS5 light mat
    int i0 = x < 0 ? -x : 0, i1 = x + w > W ? W - x : w, j0 = y < 0 ? -y : 0, j1 = y + h > H ? H - y : h;
    if (i0 >= i1 || j0 >= j1) return;
    static int column[W]; // image column for every pixel column, so no division per pixel
    if (img)
        for (int i = i0; i < i1; i++) column[i] = i * 220 / w;
    for (int j = j0; j < j1; j++) {
        uint32_t *line = fb + (y + j) * W + x;
        const uint32_t *src = img ? img + j * 220 / h * 220 : 0;
        int dy = j < r ? r - j : (j >= h - r ? j - (h - r - 1) : 0);
        auto corner = [&](int i) { // smooth rounded corners
            int dx = i < r ? r - i : (i >= w - r ? i - (w - r - 1) : 0);
            float cov = dx && dy ? 0.5f + r - sqrtf((float)(dx * dx + dy * dy)) : 1.f;
            if (cov > 0) put(fb, x + i, y + j, src ? src[column[i]] : c, cov < 1 ? (int)(a * cov) : a);
        };
        int left = dy ? r : 0, right = dy ? w - r : w; // the straight part of this line
        if (left < i0) left = i0;
        if (right > i1) right = i1;
        if (left > right) left = right = i1;
        for (int i = i0; i < left; i++) corner(i);
        if (a >= 255) {
            if (src)
                for (int i = left; i < right; i++) line[i] = src[column[i]];
            else
                for (int i = left; i < right; i++) line[i] = c;
        } else if (src) {
            for (int i = left; i < right; i++) line[i] = mix(line[i], src[column[i]], a);
        } else if (right > left) blendRow(line + left, line + left, c, a, right - left);
        for (int i = right; i < i1; i++) corner(i);
    }
}
// letters are rendered by FreeType once and kept
struct Glyph { int left, top, w, h, advance; std::vector<uint8_t> a; };
static const Glyph &glyph(FT_Face f, int size, uint32_t ch) {
    static std::unordered_map<uint64_t, Glyph> cache; // references stay valid when it grows
    static int current = 0;
    uint64_t key = (uint64_t)size << 32 | ch;
    auto found = cache.find(key);
    if (found != cache.end()) return found->second;
    if (current != size) FT_Set_Pixel_Sizes(f, 0, current = size);
    Glyph g = {0, 0, 0, 0, 0, {}};
    if (!FT_Load_Char(f, ch, FT_LOAD_RENDER)) {
        FT_GlyphSlot s = f->glyph;
        g.left = s->bitmap_left, g.top = s->bitmap_top, g.w = s->bitmap.width, g.h = s->bitmap.rows, g.advance = s->advance.x >> 6;
        g.a.resize((size_t)g.w * g.h);
        for (int j = 0; j < g.h; j++)
            for (int i = 0; i < g.w; i++) g.a[j * g.w + i] = s->bitmap.buffer[j * s->bitmap.pitch + i];
    }
    return cache[key] = g;
}
// calls draw(letter) for every glyph of the line, from left to right
template <class F> static void letters(const std::string &s, F draw) {
    if (rtl::needed(s)) {
        for (uint32_t ch : rtl::visual(s, g_lang == LANG_AR)) draw(ch);
        return;
    }
    for (size_t p = 0; p < s.size();) draw(rtl::utf8(s, p));
}
static int text(uint32_t *fb, FT_Face f, int size, int x, int y, const std::string &s, uint32_t c, int a) {
    letters(s, [&](uint32_t ch) {
        const Glyph &g = glyph(f, size, ch);
        if (a > 0) { // clipped once per letter instead of once per pixel
            const int gx = x + g.left, gy = y - g.top;
            const int i0 = gx < 0 ? -gx : 0, i1 = gx + g.w > W ? W - gx : g.w;
            const int j0 = gy < 0 ? -gy : 0, j1 = gy + g.h > H ? H - gy : g.h;
            for (int j = j0; j < j1; j++) {
                const uint8_t *cover = g.a.data() + j * g.w;
                uint32_t *line = fb + (ptrdiff_t)(gy + j) * W + gx;
                for (int i = i0; i < i1; i++) {
                    if (!cover[i]) continue;
                    const int k = a >= 255 ? cover[i] : cover[i] * a / 255;
                    if (k >= 255) line[i] = c;
                    else if (k > 0) line[i] = mix(line[i], c, k);
                }
            }
        }
        x += g.advance;
    });
    return x;
}
static int width(FT_Face f, int size, const std::string &s) {
    int x = 0;
    letters(s, [&](uint32_t ch) { x += glyph(f, size, ch).advance; });
    return x;
}
static void centered(uint32_t *fb, FT_Face f, int size, int cx, int y, const std::string &s, uint32_t c, int a) {
    text(fb, f, size, cx - width(f, size, s) / 2, y, s, c, a);
}
// at most n characters; never cuts a UTF-8 letter in half
static std::string clip(const std::string &s, size_t n) {
    size_t count = 0;
    for (size_t p = 0; p < s.size(); p++)
        if ((s[p] & 0xc0) != 0x80 && count++ == n) return s.substr(0, p) + "...";
    return s;
}
// PS5-like button glyphs, drawn from shapes so they stay sharp
static float seg(float px, float py, float ax, float ay, float bx, float by) {
    float dx = bx - ax, dy = by - ay, t = ((px - ax) * dx + (py - ay) * dy) / (dx * dx + dy * dy);
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    return hypotf(px - ax - t * dx, py - ay - t * dy);
}
static float box(float px, float py, float hw, float hh, float r) {
    float qx = fabsf(px) - hw + r, qy = fabsf(py) - hh + r;
    return hypotf(fmaxf(qx, 0), fmaxf(qy, 0)) + fminf(fmaxf(qx, qy), 0) - r;
}
static int cover(float d) { return d < -0.5f ? 255 : d > 0.5f ? 0 : (int)((0.5f - d) * 255); }
// PS5 "light mat" (PUI solid_fill_light_mat_p): #11141A lit toward #FFFFE6 from the bottom-left
// corner: 7% at the corner, easing to 1.4% at one panel length and 2.1% past it.
static void lightMat(uint32_t *fb, int x, int y, int w, int h, int r, int a) {
    static const struct { short t, r, g, b; } stops[] = {
        {0, 337, 365, 403}, {10, 333, 361, 400}, {20, 323, 351, 391}, {30, 308, 336, 378}, {40, 290, 318, 363},
        {50, 270, 299, 346}, {60, 250, 279, 329}, {70, 232, 261, 313}, {80, 217, 247, 300}, {90, 207, 237, 292},
        {100, 203, 233, 289}, {114, 208, 237, 292}, {129, 216, 245, 299}, {143, 220, 249, 303}};
    enum { N = sizeof(stops) / sizeof(stops[0]), TOP = 1430 }; // t in tenths of a percent of the panel's longer side
    static uint32_t lut[TOP + 1]; // colour for every 0.1%
    static bool ready = false;
    if (!ready) {
        ready = true;
        for (int i = 0, k = 0; i <= TOP; i++) {
            while (k + 2 < N && stops[k + 1].t * 10 < i) k++;
            const int t0 = stops[k].t * 10, t1 = stops[k + 1].t * 10, f = t1 == t0 ? 0 : (i - t0) * 256 / (t1 - t0);
            const int rr = stops[k].r + (stops[k + 1].r - stops[k].r) * f / 256;
            const int gg = stops[k].g + (stops[k + 1].g - stops[k].g) * f / 256;
            const int bb = stops[k].b + (stops[k + 1].b - stops[k].b) * f / 256;
            lut[i] = (uint32_t)(rr * 255 / 1000) << 16 | (uint32_t)(gg * 255 / 1000) << 8 | (uint32_t)(bb * 255 / 1000);
        }
    }
    const float R = (float)(w > h ? w : h), hw = w / 2.f, hh = h / 2.f, inv = (float)TOP / R;
    const int i0 = x < 0 ? -x : 0, i1 = x + w > W ? W - x : w, j0 = y < 0 ? -y : 0, j1 = y + h > H ? H - y : h;
    for (int j = j0; j < j1; j++) {
        const float dy2 = (float)(h - j) * (h - j);
        for (int i = i0; i < i1; i++) {
            const int cov = cover(box(i + 0.5f - hw, j + 0.5f - hh, hw - 0.5f, hh - 0.5f, (float)r));
            if (cov <= 0) continue;
            int idx = (int)(sqrtf((float)i * i + dy2) * inv);
            if (idx > TOP) idx = TOP;
            put(fb, x + i, y + j, lut[idx], a * cov / 255);
        }
    }
}
static void ring(uint32_t *fb, int x, int y, int w, int h, float r, float thick, uint32_t c, int a); // below
// PS5 focus: a crisp 3.2 px white line around the rect (grown by gap) with a soft glow
static void focusRing(uint32_t *fb, int x, int y, int w, int h, float r, int gap, int a) {
    if (a <= 0) return;
    const int X = x - gap, Y = y - gap, Wd = w + gap * 2, Hd = h + gap * 2;
    const float R = r + gap;
    ring(fb, X - 11, Y - 11, Wd + 22, Hd + 22, R + 11, 16, 0xffffff, a * 9 / 255);
    ring(fb, X - 6, Y - 6, Wd + 12, Hd + 12, R + 6, 10, 0xffffff, a * 12 / 255);
    ring(fb, X - 2, Y - 2, Wd + 4, Hd + 4, R + 2, 5, 0xffffff, a * 16 / 255);
    ring(fb, X, Y, Wd, Hd, R, 3.2f, 0xffffff, a * 245 / 255);
}
// small chip: filled "PS4" beside the home title, outlined badge on library covers
static int badge(uint32_t *fb, FT_Face f, int x, int y, const std::string &s, bool outline = false) {
    const int size = 16, h = 27, pad = 9, w = width(f, size, s) + pad * 2;
    if (outline) {
        ring(fb, x, y, w, h, 3.5f, 1.6f, 0xffffff, 215);
        text(fb, f, size, x + pad, y + h - 7, s, 0xffffff, 255);
    } else {
        rrect(fb, x, y, w, h, 5, 0xf5f5f5, 255);
        text(fb, f, size, x + pad, y + h - 7, s, 0x141414, 255);
    }
    return x + w;
}
// The PS5's own curves (PUI ParametricAnimationCurve): f(t) = 1 - (1 - h t)^(9a + 1),
// h = 0.4 / (0.6a + 0.2); a = 1 "Blast" (0.3 s UI motion), 0.4 "Breeze"; Smooth ones ease in first.
enum { EASE_BLAST, EASE_BREEZE, EASE_SMOOTH_BREEZE, EASE_SMOOTH_BLAST };
static float psEase(int kind, float t) {
    static const short blast[33] = {0, 146, 272, 381, 476, 557, 626, 686, 737, 780, 817, 848, 875, 897, 915, 931, 944, 954,
                                    963, 971, 976, 981, 985, 988, 991, 993, 995, 996, 997, 998, 999, 999, 1000};
    static const short breeze[33] = {0, 124, 236, 336, 426, 506, 577, 639, 695, 743, 785, 822, 853, 880, 903, 922, 939, 952,
                                     963, 972, 979, 985, 989, 992, 995, 997, 998, 999, 999, 1000, 1000, 1000, 1000};
    static const short smoothBreeze[41] = {0, 3, 50, 150, 242, 326, 402, 471, 534, 591, 643, 689, 730, 767, 800, 829, 855, 877,
                                           897, 914, 929, 942, 952, 962, 970, 976, 981, 986, 989, 992, 994, 996, 997, 998, 999, 999, 1000, 1000, 1000, 1000, 1000};
    static const short smoothBlast[41] = {0, 3, 50, 168, 272, 365, 447, 519, 583, 639, 688, 731, 768, 801, 830, 855, 876, 895,
                                          911, 925, 936, 947, 955, 963, 969, 974, 979, 982, 986, 988, 990, 992, 994, 995, 996, 997, 998, 998, 999, 999, 1000};
    const short *tab = kind == EASE_BLAST ? blast : kind == EASE_BREEZE ? breeze : kind == EASE_SMOOTH_BREEZE ? smoothBreeze : smoothBlast;
    const int n = kind < 2 ? 32 : 40;
    if (t <= 0) return 0;
    if (t >= 1) return 1;
    const float p = t * n, i = floorf(p), f = p - i;
    const int k = i >= n ? n - 1 : (int)i;
    return (tab[k] + (tab[k + 1] - tab[k]) * f) / 1000.f;
}
// anti-aliased rounded-rectangle outline: the stroke is centred on the rectangle's border
static void ring(uint32_t *fb, int x, int y, int w, int h, float r, float thick, uint32_t c, int a) {
    if (a <= 0) return;
    const float hw = w / 2.f, hh = h / 2.f;
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
            float d = fabsf(box(i + 0.5f - hw, j + 0.5f - hh, hw - 0.5f, hh - 0.5f, r)) - thick / 2 + 0.5f;
            int cov = cover(d);
            if (cov > 0) put(fb, x + i, y + j, c, a * cov / 255);
        }
}
// 0 L1, 1 R1, 2 cross, 3 square, 4 triangle, 5 options, 6 circle; returns x after the glyph
static int icon(uint32_t *fb, FT_Face f, int b, int x, int y) {
    const int w = b < 2 ? 64 : 44;
    for (int j = 0; j < 44; j++)
        for (int i = 0; i < w; i++) {
            float px = i + 0.5f - w / 2.f, py = j + 0.5f - 22, s = 100;
            float d = b < 2 ? box(px, py, 32, 19, 12) : b == 5 ? box(px, py, 22, 14, 14) : hypotf(px, py) - 21.5f;
            put(fb, x + i, y + j, 0xf4f5f8, cover(d));
            if (b == 2) s = fminf(seg(px, py, -8, -8, 8, 8), seg(px, py, 8, -8, -8, 8)) - 1.6f;
            if (b == 3) s = fabsf(box(px, py, 9, 9, 1)) - 1.6f;
            if (b == 4) s = fminf(seg(px, py, 0, -11, 10.5f, 7), fminf(seg(px, py, 10.5f, 7, -10.5f, 7), seg(px, py, -10.5f, 7, 0, -11))) - 1.6f;
            if (b == 5) s = fminf(seg(px, py, -8, -6, 8, -6), fminf(seg(px, py, -8, 0, 8, 0), seg(px, py, -8, 6, 8, 6))) - 1.3f;
            if (b == 6) s = fabsf(hypotf(px, py) - 10) - 1.6f;
            put(fb, x + i, y + j, 0x141824, cover(s));
        }
    if (b < 2) text(fb, f, 28, x + 17, y + 32, b ? "R1" : "L1", 0x141824, 255);
    return x + w + 12;
}
// anti-aliased check mark, centred on (cx, cy); r is the half size of the box it lives in
static void check(uint32_t *fb, int cx, int cy, int r, uint32_t c, int a) {
    const float s = (float)r, thick = fmaxf(2.f, s * 0.14f);
    for (int j = -r; j <= r; j++)
        for (int i = -r; i <= r; i++) {
            float px = i + 0.5f, py = j + 0.5f;
            float d = fminf(seg(px, py, -0.52f * s, 0.04f * s, -0.14f * s, 0.4f * s),
                            seg(px, py, -0.14f * s, 0.4f * s, 0.58f * s, -0.42f * s)) - thick;
            int cov = cover(d);
            if (cov > 0) put(fb, cx + i, cy + j, c, a * cov / 255);
        }
}
// round top-bar buttons: 0 profile face, 1 settings gear, 2 power; 4x4 supersampled
static bool shape(int kind, float x, float y) {
    float r = hypotf(x, y);
    if (kind == 0) { // PS5 profile tile: rounded square with a face
        if (box(x, y, 17.5f, 17.5f, 6.5f) > 0) return false;
        if (hypotf(x + 6.3f, y + 3.6f) < 2.7f || hypotf(x - 6.3f, y + 3.6f) < 2.7f) return false; // eyes
        if (fabsf(hypotf(x, y - 0.6f) - 7.6f) < 1.5f && y > 4.f) return false; // smile
        return true;
    }
    if (kind == 1) { // gear: ring, centre hole and eight teeth
        if (r < 6.5f || r > 16.5f) return false;
        if (r < 12.4f) return true;
        return fabsf(r * sinf(remainderf(atan2f(y, x), 0.785398f))) < 3.1f;
    }
    return (r > 11.6f && r < 16.f && !(fabsf(x) < 5.6f && y < -4.f)) || (fabsf(x) < 2.4f && y > -17.f && y < -2.f);
}
static void roundButton(uint32_t *fb, int kind, int x, int y, bool on, const uint32_t *logo = 0) {
    static uint8_t mask[3][64 * 64];
    static bool ready[3];
    if (!ready[kind]) {
        ready[kind] = true;
        for (int j = 12; j < 52; j++)
            for (int i = 12; i < 52; i++) {
                int hits = 0;
                for (int s = 0; s < 16; s++)
                    hits += shape(kind, i + 0.5f - 32 + (s % 4) / 4.f - 0.375f, j + 0.5f - 32 + (s / 4) / 4.f - 0.375f);
                mask[kind][j * 64 + i] = hits * 255 / 16;
            }
    }
    if (!on && !logo) // soft shadow keeps white icons visible on a light wallpaper
        for (int j = 0; j < 62; j++)
            for (int i = 0; i < 62; i++) put(fb, x + i + 2, y + j + 2, 0, mask[kind][j * 64 + i] / 2);
    for (int j = 0; j < 64; j++)
        for (int i = 0; i < 64; i++) {
            float px = i + 0.5f - 32, py = j + 0.5f - 32;
            if (on) put(fb, x + i, y + j, 0xffffff, cover(hypotf(px, py) - 31.5f));
            if (!logo) put(fb, x + i, y + j, on ? 0x10131c : 0xffffff, mask[kind][j * 64 + i]);
            else if (i >= 10 && i < 54 && j >= 10 && j < 54) {
                uint32_t p = logo[(j - 10) * 44 + i - 10];
                put(fb, x + i, y + j, p & 0xffffff, p >> 24);
            }
        }
}
// The colour of the cards under the game row. A menu lies over tiles and text, so the plain
// background (under) is put back first: the same look, and nothing shows through the lines.
static void menuCard(uint32_t *fb, const uint32_t *under, int x, int y, int w, int h, int r) {
    for (int j = 0; j < h; j++) {
        if (y + j < 0 || y + j >= H) continue;
        const int d = j < r ? r - j : j >= h - r ? j - (h - r - 1) : 0; // rows into a rounded corner
        const int inset = d ? r - (int)sqrtf((float)(r * r - d * d)) : 0;
        const int from = x + inset < 0 ? 0 : x + inset, to = x + w - inset > W ? W : x + w - inset;
        if (to > from) memcpy(fb + (y + j) * W + from, under + (y + j) * W + from, (to - from) * 4);
    }
    rrect(fb, x, y, w, h, r, CARD, CARD_ALPHA);
}
static void panel(uint32_t *fb, FT_Face f, const uint32_t *under, const std::vector<std::string> &rows, int sel, int left, int top) {
    int w = 520;
    for (auto &row : rows)
        if (width(f, 30, row) + 110 > w) w = width(f, 30, row) + 110;
    if (left + w > W - 60) left = W - 60 - w;
    menuCard(fb, under, left, top, w, 80 + 70 * (int)rows.size(), 28);
    for (int i = 1; i < (int)rows.size(); i++) // separators, hidden next to the focused row
        if (i != sel && i != sel + 1) rrect(fb, left + 34, top + 30 + i * 70, w - 68, 1, 0, 0xffffff, 18);
    for (int i = 0; i < (int)rows.size(); i++) {
        const bool on = i == sel;
        // focused row as in the launcher's lists: no fill, a lit frame with a soft halo round it
        if (on) {
            rrect(fb, left + 12, top + 30 + i * 70, w - 24, 66, 10, 0xffffff, 12);
            focusRing(fb, left + 12, top + 30 + i * 70, w - 24, 66, 10, 0, 255);
        }
        text(fb, f, 30, left + 48, top + 74 + i * 70, rows[i], 0xffffff, on ? 255 : 235);
    }
}
static const uint32_t *theme = 0; // picture for titles without a wallpaper of their own
// darkened wallpaper, prepared once per selection; the hero scrim of the launcher:
// dark top and bottom, tinted toward blue in the lower third, left side darker
static void compose(uint32_t *out, const uint32_t *wall) {
    if (!wall) wall = theme;
    const uint32_t tint = 0x141e3c;
    for (int y = 0; y < H; y++) {
        const float v = y / (float)(H - 1);
        uint32_t *line = out + y * W;
        if (wall) {
            if (v < 0.26f) blendRow(line, wall + y * W, 0x000000, (int)(140 * (1 - v / 0.26f)), W);
            else if (v < 0.45f) blendRow(line, wall + y * W, 0x000000, (int)(13 * (0.45f - v) / 0.19f), W);
            else if (v < 0.78f) blendRow(line, wall + y * W, tint, (int)(140 * (v - 0.45f) / 0.33f), W);
            else blendRow(line, wall + y * W, 0x000000, 140 + (int)(86 * (v - 0.78f) / 0.22f), W);
            int end = (int)(W * 0.72f); // left-to-right shade: 78% at the edge, 55% at 30%, 18% at 55%, gone at 72%
            for (int x = 0; x < end; x++) {
                const float u = x / (float)(W - 1);
                int t = u < 0.30f ? (int)(199 - (199 - 140) * u / 0.30f)
                      : u < 0.55f ? (int)(140 - (140 - 46) * (u - 0.30f) / 0.25f)
                                  : (int)(46 * (0.72f - u) / 0.17f);
                if (t > 0) line[x] = mix(line[x], 0x000000, t);
            }
        } else {
            const int shade = 90 + (int)(150 * v);
            const uint32_t flat = mix(0x16264e, 0x02030a, shade);
            for (int x = 0; x < W; x++) line[x] = flat;
        }
    }
}
static const uint32_t *logo = 0; // of the active HEN; without one the star is drawn
static std::string clockTime, clockDate; // top right corner
// what the trophy card under Play shows; filled by cardText() in details.h
static struct TrophyCard {
    std::string name, when; // the trophy earned last
    int grade = 0, got[5] = {0};
    void (*cup)(uint32_t *fb, int grade, int x, int y, int size, int alpha) = 0; // grade 0: the plain cup
} trophyCard;
static void roundButtons(uint32_t *fb, FT_Face f, int focus, const char *hen) {
    const char *name[3] = {hen, tr("Settings", "Настройки"), tr("Power", "Питание")};
    const int cx[3] = {1378, 1486, 1594}, cy = 58; // same spots as the PS5 top-right icons
    for (int i = 0; i < 3; i++) {
        roundButton(fb, i, cx[i] - 32, cy - 32, focus == 4 + i, i ? 0 : logo);
        if (focus == 4 + i) centered(fb, f, 22, cx[i], 124, name[i], 0xffffff, 230);
    }
    text(fb, f, 36, 1835 - width(f, 36, clockTime), 76, clockTime, 0xffffff, 255);
    text(fb, f, 20, 1835 - width(f, 20, clockDate), 106, clockDate, 0xffffff, 128);
}
// folder != "" means a folder is open; counts[i] >= 0 means tile i is a folder with that many items
static void draw(uint32_t *fb, FT_Face f, const std::vector<Game> &games, const std::vector<int> &counts, const std::string &folder,
                 int sel, float pos, const uint32_t *base, const std::string &status, int focus, int tab,
                 const std::set<std::string> &running, const char *hen, int fade,
                 const std::string &card1, const std::string &card2, int percent, float dash = 0,
                 const std::string &played = "") {
    memcpy(fb, base, W * H * 4);
    roundButtons(fb, f, focus, hen);
    if (folder.empty()) {
        // the focused tab gets the PS5 line round it (measured: 143 x 76, nearly square corners)
        if (focus == 2 || focus == 3) {
            int w = width(f, 37, tr("Games", "Игры"));
            int x = focus == 2 ? 94 - 15 : 246 - 15;
            if (focus == 3) w = width(f, 37, tr("Media", "Медиа"));
            focusRing(fb, x, 24, w + 30, 76, 4, 0, 255);
        }
        text(fb, f, 37, 94, 78, tr("Games", "Игры"), 0xffffff, tab ? 128 : 255);
        text(fb, f, 37, 246, 78, tr("Media", "Медиа"), 0xffffff, tab ? 255 : 128);
    } else {
        int x = text(fb, f, 36, 94, 77, clip(folder, 32), 0xffffff, 255);
        x = icon(fb, f, 6, x + 32, 52);
        text(fb, f, 24, x, 72, tr("Back", "Назад"), 0xffffff, 170);
    }
    for (int i = 0; i < (int)games.size(); i++) {
        // selected tile 172 px at (164, 126); its neighbours are 106 px, 116 px apart, top-aligned
        float rel = i - pos, d = rel < 0 ? -rel : rel, k = d < 1 ? 1 - d : 0;
        float c = rel >= 0 ? 250 + 156 * (rel < 1 ? rel : 1) + 116 * (rel > 1 ? rel - 1 : 0)
                           : 250 - 152 * (-rel < 1 ? -rel : 1) - 116 * (-rel > 1 ? -rel - 1 : 0);
        int s = 106 + (int)(66 * k + 0.5f), px = (int)(c - s / 2.f), py = 131 - (int)(5 * k + 0.5f);
        if (px < -s - 10 || px > W) continue;
        if (k > 0.5f) focusRing(fb, px, py, s, s, 25.4f, 0, (int)(255 * k)); // 3.2 px line on the tile edge, as in the launcher
        rrect(fb, px, py, s, s, 16 + (int)(9.4f * k + 0.5f), 0x1e212a, 255, games[i].icon);
        if (running.count(games[i].id)) { // green dot: this app is open
            rrect(fb, px + s - 26, py + s - 26, 16, 16, 8, 0x22c55e, 255);
        }
    }
    text(fb, f, 28, 170, 470, status, 0xffffff, 190);
    if (games.empty()) {
        if (dash > 0) return; // the widgets or favourites are there
        text(fb, f, 48, 168, 690, folder.empty() ? tr("Nothing here", "Здесь пусто") : tr("The folder is empty", "Папка пуста"), 0xffffff, 255);
        int x = icon(fb, f, 5, 168, 750);
        text(fb, f, 30, x, 782, folder.empty() ? tr("Create a folder", "Создать папку") : tr("Choose games and apps", "Выбрать игры и приложения"), 0xffffff, 200);
        return;
    }
    const int shown = dash < 0.5f ? (int)(255 * psEase(EASE_SMOOTH_BREEZE, fade / 255.f) * (1 - dash * 2)) : 0; // gives way to the widgets
    if (!shown) return; // hidden while scrolling: nothing to draw
    auto a = [shown](int v) { return v * shown / 255; }; // the whole lower block fades in
    bool dir = counts[sel] >= 0, open = running.count(games[sel].id), play = focus == 8;
    { // the title beside the selected tile, with the platform chip, as in the launcher
        int x = text(fb, f, 30, 366, 290, clip(games[sel].name, 40), 0xffffff, a(255));
        const bool link = games[sel].id.compare(0, 2, "L:") == 0; // the library tile or a media app: no PS4 chip
        if (dir) badge(fb, f, x + 14, 266, tr("FOLDER", "ПАПКА"), true);
        else if (!link) badge(fb, f, x + 14, 266, "PS4");
    }
    std::string sub = games[sel].id == "L:" && tab == 0 ? std::string(tr("Items: ", "Элементов: ")) + std::to_string(counts[sel])
                     : dir ? std::string(tr("Folder. Items: ", "Папка. Элементов: ")) + std::to_string(counts[sel])
                     : tab ? std::string(tr("Application", "Приложение")) : games[sel].id;
    int end = text(fb, f, 26, 174, 752, sub, 0xffffff, a(150));
    if (open) text(fb, f, 26, end + 30, 752, tr("Running now", "Запущено"), 0x22c55e, a(255));
    const char *label = dir ? tr("Open", "Открыть") : open ? tr("Resume", "Вернуться") : tab ? tr("Open", "Открыть") : tr("Play", "Играть");
    { // hub buttons: a 330 x 72 primary pill and a 72 px round "..." beside it
        const int bx = 174, by = 816, bh = 72;
        if (play) { // focused: filled with the accent, dark label, grown a little
            rrect(fb, bx - 8, by - 4, 346, bh + 8, 40, ACCENT, a(48));
            rrect(fb, bx, by, 330, bh, 36, ACCENT, a(255));
            centered(fb, f, 27, bx + 165, by + 45, label, 0x0b0c10, a(255));
        } else {
            rrect(fb, bx, by, 330, bh, 36, 0x1e2028, a(190));
            centered(fb, f, 27, bx + 165, by + 45, label, 0xffffff, a(255));
        }
        const int mx = bx + 330 + 18;
        if (focus == 1) {
            rrect(fb, mx - 7, by - 3, bh + 14, bh + 6, 40, 0xffffff, a(48));
            rrect(fb, mx, by, bh, bh, 36, 0xffffff, a(255));
        } else rrect(fb, mx, by, bh, bh, 36, 0x1e2028, a(190));
        for (int i = 0; i < 3; i++) rrect(fb, mx + 22 + i * 11, by + 33, 6, 6, 3, focus == 1 ? 0x0b0c10 : 0xffffff, a(255));
    }
    if (dir) return;
    if (!played.empty()) { // PS5 pills: play time and progress, right edge fixed
        const int top = 826, high = 52;
        int w = 58 + width(f, 20, played), x = 1822 - w;
        rrect(fb, x, top, w, high, 12, 0x020408, a(204));
        rrect(fb, x + 18, top + 15, 22, 22, 11, 0xffffff, a(255)); // clock face and hands
        rrect(fb, x + 28, top + 19, 3, 9, 1, 0x020408, a(255));
        rrect(fb, x + 28, top + 25, 8, 3, 1, 0x020408, a(255));
        text(fb, f, 20, x + 48, top + 33, played, 0xffffff, a(255));
        if (percent >= 0) {
            std::string done = std::to_string(percent) + "%";
            w = 60 + width(f, 20, done), x -= w + 16;
            rrect(fb, x, top, w, high, 12, 0x020408, a(204));
            rrect(fb, x + 18, top + 31, 7, 6, 1, 0xffffff, a(255)); // three steps and a marker
            rrect(fb, x + 26, top + 26, 7, 11, 1, 0xffffff, a(255));
            rrect(fb, x + 34, top + 20, 7, 17, 1, 0xffffff, a(255));
            rrect(fb, x + 21, top + 16, 8, 8, 4, 0xffffff, a(255));
            text(fb, f, 20, x + 50, top + 33, done, 0xffffff, a(255));
        }
    }
    { // information card: the light mat, focused by the ring only
        rrect(fb, 168, 915, 420, 140, 22, CARD, a(CARD_ALPHA));
        if (focus == 9) rrect(fb, 168, 915, 420, 140, 22, 0xffffff, a(18)), focusRing(fb, 168, 915, 420, 140, 22, 6, a(255));
        text(fb, f, 26, 196, 958, tr("Information", "Сведения"), 0xffffff, a(255));
        text(fb, f, 22, 196, 1006, card1, 0xffffff, a(190));
    }
    rrect(fb, 612, 915, 1000, 140, 22, CARD, a(CARD_ALPHA));
    if (focus == 10) rrect(fb, 612, 915, 1000, 140, 22, 0xffffff, a(18)), focusRing(fb, 612, 915, 1000, 140, 22, 6, a(255));
    const TrophyCard &t = trophyCard;
    if (card2.empty() || percent < 0 || !t.cup) { // still loading, or the game has no trophies
        text(fb, f, 26, 640, 960, tr("Trophies", "Трофеи"), 0xffffff, a(255));
        text(fb, f, 24, 640, 1012, card2.empty() ? std::string(tr("Loading...", "Загрузка...")) : card2, 0xffffff, a(190));
        return;
    }
    t.cup(fb, t.grade, 628, 931, 108, a(t.grade ? 255 : 110)); // large cup of the latest trophy
    int x = text(fb, f, 26, 756, 956, tr("Trophies", "Трофеи"), 0xffffff, a(255));
    text(fb, f, 22, x + 24, 955, card2 + "   " + std::to_string(percent) + "%", 0xffffff, a(180));
    text(fb, f, 26, 756, 998, t.name.empty() ? std::string(tr("Nothing earned yet", "Пока ничего не получено")) : clip(t.name, 30), 0xffffff, a(255));
    text(fb, f, 22, 756, 1028, t.when, 0xffffff, a(170));
    for (int k = 1; k < 5; k++) { // earned of each kind
        int cx = 1300 + (k - 1) * 80;
        t.cup(fb, k, cx - 28, 931, 56, a(255));
        centered(fb, f, 26, cx, 1018, std::to_string(t.got[k]), 0xffffff, a(255));
    }
    rrect(fb, 756, 1040, 828, 7, 3, 0xffffff, a(40));
    if (percent) rrect(fb, 756, 1040, percent < 2 ? 10 : 828 * percent / 100, 7, 3, ACCENT, a(255));
}
}
