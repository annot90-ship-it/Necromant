#include "GameHUD.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <new>
#include <sstream>
#include <utility>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commdlg.h>
#endif

namespace necro {

namespace {

inline int clamp_i(int v, int lo, int hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

inline irr::core::recti make_rect(int x, int y, int w, int h) {
    return irr::core::recti(x, y, x + w, y + h);
}

inline bool pt_in_rect(int x, int y, const irr::core::recti& r) {
    return x >= r.UpperLeftCorner.X && x < r.LowerRightCorner.X &&
           y >= r.UpperLeftCorner.Y && y < r.LowerRightCorner.Y;
}

inline irr::video::SColor lighten_col(irr::video::SColor c, float amt) {
    auto ch = [&](irr::u32 v) -> irr::u32 {
        return static_cast<irr::u32>(clampi(static_cast<int>(std::lround(lerpf(static_cast<float>(v), 255.0f, amt))), 0, 255));
    };
    return irr::video::SColor(c.getAlpha(), ch(c.getRed()), ch(c.getGreen()), ch(c.getBlue()));
}

inline irr::video::SColor darken_col(irr::video::SColor c, float amt) {
    auto ch = [&](irr::u32 v) -> irr::u32 {
        return static_cast<irr::u32>(clampi(static_cast<int>(std::lround(static_cast<float>(v) * (1.0f - amt))), 0, 255));
    };
    return irr::video::SColor(c.getAlpha(), ch(c.getRed()), ch(c.getGreen()), ch(c.getBlue()));
}

inline std::vector<std::string> split_lines(const std::string& s) {
    std::vector<std::string> out;
    size_t start = 0;
    while (start <= s.size()) {
        size_t pos = s.find('\n', start);
        if (pos == std::string::npos) {
            out.push_back(s.substr(start));
            break;
        }
        out.push_back(s.substr(start, pos - start));
        start = pos + 1;
    }
    return out;
}

inline std::string replace_newlines(std::string s, const std::string& rep) {
    size_t pos = 0;
    while ((pos = s.find('\n', pos)) != std::string::npos) {
        s.replace(pos, 1, rep);
        pos += rep.size();
    }
    return s;
}

inline void pop_last_utf8_char(std::string& s) {
    while (!s.empty() && (static_cast<unsigned char>(s.back()) & 0xC0) == 0x80) {
        s.pop_back();
    }
    if (!s.empty()) s.pop_back();
}

inline std::string truncate_utf8_px(irr::gui::IGUIFont* font, std::string text, int max_px) {
    if (!font || text.empty()) return text;
    const irr::u32 limit = static_cast<irr::u32>(std::max(16, max_px));
    if (font->getDimension(to_irr_wstr(text).c_str()).Width <= limit) return text;
    while (!text.empty()) {
        pop_last_utf8_char(text);
        if (text.empty() || font->getDimension(to_irr_wstr(text + "...").c_str()).Width <= limit) {
            break;
        }
    }
    return text.empty() ? std::string("...") : (text + "...");
}

inline std::vector<std::string> wrap_utf8_lines(irr::gui::IGUIFont* font, const std::string& text,
                                                const std::vector<int>& line_widths) {
    std::vector<std::string> out;
    if (line_widths.empty() || !font || text.empty()) return out;

    std::vector<std::string> words;
    size_t pos = 0;
    while (pos < text.size()) {
        while (pos < text.size() && (text[pos] == ' ' || text[pos] == '\t' || text[pos] == '\n')) ++pos;
        if (pos >= text.size()) break;
        size_t end = pos;
        while (end < text.size() && text[end] != ' ' && text[end] != '\t' && text[end] != '\n') ++end;
        words.push_back(text.substr(pos, end - pos));
        pos = end;
    }

    size_t wi = 0;
    const size_t max_lines = line_widths.size();
    for (size_t li = 0; li < max_lines && wi < words.size(); ++li) {
        const irr::u32 max_w = static_cast<irr::u32>(std::max(16, line_widths[li]));
        std::string cur;
        while (wi < words.size()) {
            const std::string cand = cur.empty() ? words[wi] : (cur + " " + words[wi]);
            if (font->getDimension(to_irr_wstr(cand).c_str()).Width <= max_w) {
                cur = cand;
                ++wi;
            } else {
                if (cur.empty()) {
                    if (li + 1 == max_lines) {
                        std::string rem = words[wi];
                        for (size_t k = wi + 1; k < words.size(); ++k) rem += " " + words[k];
                        cur = truncate_utf8_px(font, rem, line_widths[li]);
                        wi = words.size();
                    } else {
                        cur = truncate_utf8_px(font, words[wi], line_widths[li]);
                        ++wi;
                    }
                }
                break;
            }
        }
        if (li + 1 == max_lines && wi < words.size()) {
            std::string rem = cur;
            while (wi < words.size()) {
                rem = rem.empty() ? words[wi] : (rem + " " + words[wi]);
                ++wi;
            }
            cur = truncate_utf8_px(font, rem, line_widths[li]);
        }
        if (!cur.empty()) out.push_back(std::move(cur));
    }
    return out;
}

class CartoonCanvas {
public:
    int w = 64;
    int h = 64;
    std::vector<irr::video::SColor> px;

    CartoonCanvas(int width, int height, irr::video::SColor fill_col = irr::video::SColor(0, 0, 0, 0))
        : w(width), h(height), px(static_cast<size_t>(width) * static_cast<size_t>(height), fill_col) {}

    static float smoothstep(float e0, float e1, float x) {
        const float t = clampf((x - e0) / std::max(0.0001f, e1 - e0), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    }

    static float sd_circle(float px_f, float py_f, float cx, float cy, float r) {
        return std::hypot(px_f - cx, py_f - cy) - r;
    }

    static float sd_segment(float px_f, float py_f, float ax, float ay, float bx, float by) {
        const float pax = px_f - ax, pay = py_f - ay;
        const float bax = bx - ax, bay = by - ay;
        const float denom = bax * bax + bay * bay;
        const float h_t = (denom > 1e-5f) ? clampf((pax * bax + pay * bay) / denom, 0.0f, 1.0f) : 0.0f;
        return std::hypot(pax - bax * h_t, pay - bay * h_t);
    }

    static float sd_rounded_box(float px_f, float py_f, float cx, float cy, float hw, float hh, float r) {
        const float qx = std::abs(px_f - cx) - std::max(0.0f, hw - r);
        const float qy = std::abs(py_f - cy) - std::max(0.0f, hh - r);
        const float ox = std::max(qx, 0.0f);
        const float oy = std::max(qy, 0.0f);
        return std::hypot(ox, oy) + std::min(std::max(qx, qy), 0.0f) - r;
    }

    static float sd_triangle(float px_f, float py_f, float x0, float y0, float x1, float y1, float x2, float y2) {
        auto dot2 = [](float ax, float ay) { return ax * ax + ay * ay; };
        const float e0x = x1 - x0, e0y = y1 - y0;
        const float e1x = x2 - x1, e1y = y2 - y1;
        const float e2x = x0 - x2, e2y = y0 - y2;
        const float v0x = px_f - x0, v0y = py_f - y0;
        const float v1x = px_f - x1, v1y = py_f - y1;
        const float v2x = px_f - x2, v2y = py_f - y2;

        auto proj = [&](float vx, float vy, float ex, float ey) {
            const float d = clampf((vx * ex + vy * ey) / std::max(1e-5f, dot2(ex, ey)), 0.0f, 1.0f);
            return std::make_pair(vx - ex * d, vy - ey * d);
        };
        const auto p0 = proj(v0x, v0y, e0x, e0y);
        const auto p1 = proj(v1x, v1y, e1x, e1y);
        const auto p2 = proj(v2x, v2y, e2x, e2y);
        const float d2 = std::min({dot2(p0.first, p0.second), dot2(p1.first, p1.second), dot2(p2.first, p2.second)});

        const float s = (e0x * e2y - e0y * e2x >= 0.0f) ? 1.0f : -1.0f;
        const float c0 = s * (v0x * e0y - v0y * e0x);
        const float c1 = s * (v1x * e1y - v1y * e1x);
        const float c2 = s * (v2x * e2y - v2y * e2x);
        const bool inside = (c0 <= 0.0f && c1 <= 0.0f && c2 <= 0.0f);
        return inside ? -std::sqrt(d2) : std::sqrt(d2);
    }

    void set_px(int x, int y, irr::video::SColor col) {
        if (x >= 0 && x < w && y >= 0 && y < h) {
            px[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)] = col;
        }
    }

    void alpha_over(int x, int y, irr::video::SColor col, float cov = 1.0f) {
        if (x < 0 || x >= w || y < 0 || y >= h || cov <= 0.002f) return;
        const float src_a = (static_cast<float>(col.getAlpha()) / 255.0f) * clampf(cov, 0.0f, 1.0f);
        if (src_a <= 0.002f) return;
        irr::video::SColor& dst = px[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)];
        const float dst_a = static_cast<float>(dst.getAlpha()) / 255.0f;
        const float out_a = src_a + dst_a * (1.0f - src_a);
        if (out_a <= 0.001f) return;

        const float inv = 1.0f / out_a;
        const float sr = static_cast<float>(col.getRed()), sg = static_cast<float>(col.getGreen()), sb = static_cast<float>(col.getBlue());
        const float dr = static_cast<float>(dst.getRed()), dg = static_cast<float>(dst.getGreen()), db = static_cast<float>(dst.getBlue());
        const irr::u32 r = static_cast<irr::u32>(clampi(static_cast<int>(std::lround((sr * src_a + dr * dst_a * (1.0f - src_a)) * inv)), 0, 255));
        const irr::u32 g = static_cast<irr::u32>(clampi(static_cast<int>(std::lround((sg * src_a + dg * dst_a * (1.0f - src_a)) * inv)), 0, 255));
        const irr::u32 b = static_cast<irr::u32>(clampi(static_cast<int>(std::lround((sb * src_a + db * dst_a * (1.0f - src_a)) * inv)), 0, 255));
        const irr::u32 a = static_cast<irr::u32>(clampi(static_cast<int>(std::lround(out_a * 255.0f)), 0, 255));
        dst = irr::video::SColor(a, r, g, b);
    }

    template <typename Fn>
    void shade_region(int x0, int y0, int x1, int y1, Fn&& fn) {
        const int sx = std::max(0, x0), sy = std::max(0, y0);
        const int ex = std::min(w - 1, x1), ey = std::min(h - 1, y1);
        for (int y = sy; y <= ey; ++y) {
            for (int x = sx; x <= ex; ++x) {
                fn(x, y);
            }
        }
    }

    void fill_circle_aa(float cx, float cy, float rad, irr::video::SColor col) {
        const int pad = static_cast<int>(std::ceil(rad + 2.0f));
        shade_region(static_cast<int>(std::floor(cx)) - pad, static_cast<int>(std::floor(cy)) - pad,
                     static_cast<int>(std::ceil(cx)) + pad, static_cast<int>(std::ceil(cy)) + pad,
                     [&](int x, int y) {
            const float d = sd_circle(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, cx, cy, rad);
            const float cov = clampf(0.55f - d, 0.0f, 1.0f);
            if (cov > 0.0f) alpha_over(x, y, col, cov);
        });
    }

    void ink_circle(float cx, float cy, float rad, irr::video::SColor fill_col, float ink_w = 2.0f,
                    irr::video::SColor ink_col = irr::video::SColor(255, 14, 16, 26)) {
        fill_circle_aa(cx, cy, rad + ink_w, ink_col);
        fill_circle_aa(cx, cy, rad, fill_col);
    }

    void fill_ring_aa(float cx, float cy, float rad, float half_w, irr::video::SColor col) {
        const int pad = static_cast<int>(std::ceil(rad + half_w + 2.0f));
        shade_region(static_cast<int>(std::floor(cx)) - pad, static_cast<int>(std::floor(cy)) - pad,
                     static_cast<int>(std::ceil(cx)) + pad, static_cast<int>(std::ceil(cy)) + pad,
                     [&](int x, int y) {
            const float d = std::abs(sd_circle(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, cx, cy, rad)) - half_w;
            const float cov = clampf(0.55f - d, 0.0f, 1.0f);
            if (cov > 0.0f) alpha_over(x, y, col, cov);
        });
    }

    void fill_capsule_aa(float x0, float y0, float x1, float y1, float rad, irr::video::SColor col) {
        const int pad = static_cast<int>(std::ceil(rad + 2.0f));
        shade_region(static_cast<int>(std::floor(std::min(x0, x1))) - pad, static_cast<int>(std::floor(std::min(y0, y1))) - pad,
                     static_cast<int>(std::ceil(std::max(x0, x1))) + pad, static_cast<int>(std::ceil(std::max(y0, y1))) + pad,
                     [&](int x, int y) {
            const float d = sd_segment(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, x0, y0, x1, y1) - rad;
            const float cov = clampf(0.55f - d, 0.0f, 1.0f);
            if (cov > 0.0f) alpha_over(x, y, col, cov);
        });
    }

    void ink_capsule(float x0, float y0, float x1, float y1, float rad, irr::video::SColor col, float ink_w = 1.9f,
                     irr::video::SColor ink_col = irr::video::SColor(255, 14, 16, 26)) {
        fill_capsule_aa(x0, y0, x1, y1, rad + ink_w, ink_col);
        fill_capsule_aa(x0, y0, x1, y1, rad, col);
    }

    void fill_rounded_rect_aa(float x0, float y0, float rw, float rh, float rad, irr::video::SColor col) {
        const float cx = x0 + rw * 0.5f, cy = y0 + rh * 0.5f;
        const float hw = rw * 0.5f, hh = rh * 0.5f;
        shade_region(static_cast<int>(std::floor(x0)) - 2, static_cast<int>(std::floor(y0)) - 2,
                     static_cast<int>(std::ceil(x0 + rw)) + 2, static_cast<int>(std::ceil(y0 + rh)) + 2,
                     [&](int x, int y) {
            const float d = sd_rounded_box(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, cx, cy, hw, hh, rad);
            const float cov = clampf(0.55f - d, 0.0f, 1.0f);
            if (cov > 0.0f) alpha_over(x, y, col, cov);
        });
    }

    void ink_rounded_rect(float x0, float y0, float rw, float rh, float rad, irr::video::SColor col, float ink_w = 2.0f,
                          irr::video::SColor ink_col = irr::video::SColor(255, 14, 16, 26)) {
        fill_rounded_rect_aa(x0 - ink_w, y0 - ink_w, rw + ink_w * 2.0f, rh + ink_w * 2.0f, rad + ink_w, ink_col);
        fill_rounded_rect_aa(x0, y0, rw, rh, rad, col);
    }

    void fill_tri_aa(float x0, float y0, float x1, float y1, float x2, float y2, irr::video::SColor col) {
        const int minx = static_cast<int>(std::floor(std::min({x0, x1, x2}))) - 3;
        const int maxx = static_cast<int>(std::ceil(std::max({x0, x1, x2}))) + 3;
        const int miny = static_cast<int>(std::floor(std::min({y0, y1, y2}))) - 3;
        const int maxy = static_cast<int>(std::ceil(std::max({y0, y1, y2}))) + 3;
        shade_region(minx, miny, maxx, maxy, [&](int x, int y) {
            const float d = sd_triangle(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, x0, y0, x1, y1, x2, y2);
            const float cov = clampf(0.55f - d, 0.0f, 1.0f);
            if (cov > 0.0f) alpha_over(x, y, col, cov);
        });
    }

    void ink_tri(float x0, float y0, float x1, float y1, float x2, float y2, irr::video::SColor col, float ink_w = 2.0f,
                 irr::video::SColor ink_col = irr::video::SColor(255, 14, 16, 26)) {
        const int minx = static_cast<int>(std::floor(std::min({x0, x1, x2}) - ink_w)) - 3;
        const int maxx = static_cast<int>(std::ceil(std::max({x0, x1, x2}) + ink_w)) + 3;
        const int miny = static_cast<int>(std::floor(std::min({y0, y1, y2}) - ink_w)) - 3;
        const int maxy = static_cast<int>(std::ceil(std::max({y0, y1, y2}) + ink_w)) + 3;
        shade_region(minx, miny, maxx, maxy, [&](int x, int y) {
            const float d = sd_triangle(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, x0, y0, x1, y1, x2, y2);
            const float cov_in = clampf(0.55f - d, 0.0f, 1.0f);
            const float cov_ink = clampf(0.55f - (d - ink_w), 0.0f, 1.0f);
            if (cov_ink > 0.0f) alpha_over(x, y, ink_col, cov_ink);
            if (cov_in > 0.0f) alpha_over(x, y, col, cov_in);
        });
    }

    void ink_star(float cx, float cy, float r_out, float r_in, int pts, float rot, irr::video::SColor col, float ink_w = 1.8f,
                  irr::video::SColor ink_col = irr::video::SColor(255, 14, 16, 26)) {
        for (int i = 0; i < pts; ++i) {
            const float a0 = rot + (static_cast<float>(i) / static_cast<float>(pts)) * TAU_F;
            const float a_prev = a0 - TAU_F / (2.0f * static_cast<float>(pts));
            const float a_next = a0 + TAU_F / (2.0f * static_cast<float>(pts));
            const float ox = cx + std::cos(a0) * r_out, oy = cy + std::sin(a0) * r_out;
            const float px0 = cx + std::cos(a_prev) * r_in, py0 = cy + std::sin(a_prev) * r_in;
            const float nx0 = cx + std::cos(a_next) * r_in, ny0 = cy + std::sin(a_next) * r_in;
            ink_tri(cx, cy, px0, py0, ox, oy, col, ink_w, ink_col);
            ink_tri(cx, cy, ox, oy, nx0, ny0, col, ink_w, ink_col);
        }
        fill_circle_aa(cx, cy, r_in + 0.6f, col);
    }

    void draw_cartoon_bg(irr::video::SColor accent, float dark_r = 0.07f, float dark_g = 0.09f, float dark_b = 0.16f) {
        const float ar = static_cast<float>(accent.getRed()) / 255.0f;
        const float ag = static_cast<float>(accent.getGreen()) / 255.0f;
        const float ab = static_cast<float>(accent.getBlue()) / 255.0f;
        const float hw = static_cast<float>(w) * 0.5f - 1.0f;
        const float hh = static_cast<float>(h) * 0.5f - 1.0f;
        const float cx = static_cast<float>(w) * 0.5f;
        const float cy = static_cast<float>(h) * 0.5f;
        const float corner = std::min(10.0f, static_cast<float>(std::min(w, h)) * 0.18f);

        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const float fx = static_cast<float>(x) + 0.5f;
                const float fy = static_cast<float>(y) + 0.5f;
                const float d = sd_rounded_box(fx, fy, cx, cy, hw, hh, corner);
                const float alpha = clampf(0.55f - d, 0.0f, 1.0f);
                if (alpha <= 0.002f) continue;

                const float nx = (fx - cx) / std::max(1.0f, hw);
                const float ny = (fy - cy) / std::max(1.0f, hh);
                const float rad_d = std::hypot(nx, ny);
                const float glow = std::pow(clampf(1.0f - rad_d * 0.78f, 0.0f, 1.0f), 1.6f) * 0.34f;
                const float top_grad = clampf(0.55f - ny * 0.5f, 0.0f, 1.0f) * 0.10f;

                float r = dark_r + ar * glow + top_grad * 0.6f;
                float g = dark_g + ag * glow + top_grad * 0.7f;
                float b = dark_b + ab * glow + top_grad * 0.9f;

                // Crisp upper cartoon gloss arc
                if (ny < -0.15f && rad_d < 0.88f) {
                    const float sheen = clampf((-ny - 0.15f) * 0.25f, 0.0f, 0.16f);
                    r += sheen;
                    g += sheen;
                    b += sheen;
                }

                // Comic ink outer border + tinted inner highlight rim
                if (d > -2.3f) {
                    r = 0.055f; g = 0.062f; b = 0.102f;
                } else if (d > -4.2f) {
                    r = lerpf(r, ar * 0.88f + 0.12f, 0.72f);
                    g = lerpf(g, ag * 0.88f + 0.12f, 0.72f);
                    b = lerpf(b, ab * 0.88f + 0.12f, 0.72f);
                }

                set_px(x, y, color_f(r, g, b, alpha));
            }
        }
    }

    void draw_cartoon_medallion_bg(irr::video::SColor accent, irr::video::SColor core_bg) {
        const float cx = static_cast<float>(w) * 0.5f;
        const float cy = static_cast<float>(h) * 0.5f;
        const float rad = static_cast<float>(std::min(w, h)) * 0.5f - 1.5f;
        fill_circle_aa(cx, cy, rad, irr::video::SColor(255, 14, 16, 26));
        fill_circle_aa(cx, cy, rad - 2.6f, accent);
        fill_circle_aa(cx, cy, rad - 5.2f, irr::video::SColor(255, 16, 18, 28));
        fill_circle_aa(cx, cy, rad - 6.8f, core_bg);
        fill_circle_aa(cx - rad * 0.22f, cy - rad * 0.28f, rad * 0.28f,
                       irr::video::SColor(36, 255, 255, 255));
    }

    irr::video::ITexture* upload(irr::video::IVideoDriver* driver, const std::string& name) const {
        if (!driver) return nullptr;
        const bool old_mip = driver->getTextureCreationFlag(irr::video::ETCF_CREATE_MIP_MAPS);
        driver->setTextureCreationFlag(irr::video::ETCF_CREATE_MIP_MAPS, false);
        irr::video::ITexture* tex = driver->addTexture(
            irr::core::dimension2du(static_cast<irr::u32>(w), static_cast<irr::u32>(h)),
            name.c_str(),
            irr::video::ECF_A8R8G8B8
        );
        driver->setTextureCreationFlag(irr::video::ETCF_CREATE_MIP_MAPS, old_mip);
        if (tex) {
            void* dst = tex->lock(irr::video::ETLM_WRITE_ONLY);
            if (dst) {
                const irr::u32 pitch = tex->getPitch() / 4;
                auto* out = static_cast<irr::u32*>(dst);
                for (int y = 0; y < h; ++y) {
                    for (int x = 0; x < w; ++x) {
                        out[static_cast<size_t>(y) * pitch + static_cast<size_t>(x)] =
                            px[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)].color;
                    }
                }
                tex->unlock();
            }
        }
        return tex;
    }
};

} // namespace

const std::unordered_map<std::string, ActionAbilityDef>& GameHUD::action_defs() {
    static const std::unordered_map<std::string, ActionAbilityDef> defs = {
        {"summon_minion", {"summon_minion", "Скелет", "Призыв скелета", "12", "", color_f(0.18f, 0.86f, 0.78f),
            "Призывает 1 скелета-воина ближнего боя за нажатие (до лимита отряда)."}},
        {"summon_tank", {"summon_tank", "Танк", "Костяной страж", "18", "", color_f(0.24f, 0.76f, 0.98f),
            "Призывает 1 бронированного костяного стража (-15% урона, 15% шипы, высокий агр)."}},
        {"summon_mage", {"summon_mage", "Маг", "Маг Плети", "16", "", color_f(0.76f, 0.54f, 0.99f),
            "Призывает 1 скелета-мага: ледяные тёмные залпы замедляют врагов на 30%."}},
        {"summon_crossbow", {"summon_crossbow", "Арбалет", "Костяной стрелок", "16", "", color_f(0.22f, 0.86f, 0.62f),
            "Призывает 1 арбалетчика: пробивные болты бьют +15% по проклятым и замедленным целям."}},
        {"summon_cavalry", {"summon_cavalry", "Всадник", "Скелет-всадник", "22", "", color_f(0.95f, 0.36f, 0.42f),
            "Призывает 1 конного скелета с длинной рапирой: высокий урон, выпады по монстрам и большая скорость (до 4 в строю)."}},
        {"summon_squad", {"summon_squad", "Отряд", "Восстановить строй", "0", "", color_f(0.10f, 0.76f, 0.68f),
            "Воскрешает павших ранее призванных миньонов в пределах текущих лимитов."}},
        {"blue_skull", {"blue_skull", "Череп", "Синий череп", "12", "blue_skull", color_f(0.24f, 0.78f, 0.99f),
            "Выпускает череп ледяного пламени в выбранную или ближайшую цель."}},
        {"bone_blast", {"bone_blast", "Взрыв", "Костяной взрыв", "26", "bone_blast", color_f(0.54f, 0.58f, 0.98f),
            "Кольцо костяных шипов: наносит урон по области и замедляет врагов."}},
        {"bone_shield", {"bone_shield", "Щит", "Костяной щит", "18", "bone_shield", color_f(0.84f, 0.88f, 0.95f),
            "Снижает входящий урон на 45–60% и ускоряет бег на 18–26% (талант Крови и Кости)."}},
        {"dark_heal", {"dark_heal", "Лечение", "Тёмное лечение", "22", "dark_heal", color_f(0.30f, 0.90f, 0.52f),
            "Исцеляет некроманта и всю армию нежити."}},
        {"recall_sanctuary", {"recall_sanctuary", "Портал", "Возврат в Святилище", "0", "recall_sanctuary", color_f(0.98f, 0.74f, 0.24f),
            "Создаёт парные порталы на 5 минут: один здесь, второй в Святилище. Войдите в портал для перехода."}},
        {"attack_target", {"attack_target", "Атака", "Приказ атаки", "0", "", color_f(0.96f, 0.30f, 0.26f),
            "Приказывает всем призванным миньонам атаковать выбранную цель (выберите врага ЛКМ или Tab)."}},
        {"auto_attack", {"auto_attack", "Авто", "Автоатака посохом", "0", "", color_f(0.92f, 0.74f, 0.34f),
            "Включает или отключает автоматическую атаку посохом: вблизи — удар, на дистанции — заряд."}},
        {"curse_weakness", {"curse_weakness", "Прокл.", "Проклятие немощи", "20", "curse_weakness", color_f(0.60f, 0.92f, 0.32f),
            "Ослабляет врагов в радиусе 10.5 м на 10 сек.: их атаки слабее на 25%/35%, входящий урон +22%/+32% (+20% от армии)."}},
        {"corpse_explosion", {"corpse_explosion", "Труп", "Взрыв трупа", "24", "corpse_explosion", color_f(0.96f, 0.40f, 0.24f),
            "Подрывает до 3 ближайших павших врагов в 14 м: наносит тяжёлый тёмный АоЕ-урон."}},
        {"death_grip", {"death_grip", "Хватка", "Хватка смерти", "18", "death_grip", color_f(0.42f, 0.82f, 0.98f),
            "Притягивает врага к армии, обездвиживает на 2.5–4 сек. и направляет миньонов в атаку."}},
        {"blood_frenzy", {"blood_frenzy", "Ярость", "Кровавая ярость", "24", "blood_frenzy", color_f(0.96f, 0.24f, 0.32f),
            "На 10 сек. ускоряет атаки героя и армии на 25–45% и даёт 15% вампиризма всей нежити."}},
        {"fishing_rod", {"fishing_rod", "Удочка", "Рыбалка (Удочка)", "0", "", color_f(0.22f, 0.82f, 0.96f),
            "Забрасывает поплавок в воду у берега или с плота. При поклёвке нажмите снова, чтобы вытащить рыбу! (Обучение у Старого Рыболова)"}},
        {"auto_fishing", {"auto_fishing", "Рыб.А", "Автоматическая рыбалка", "0", "", color_f(0.24f, 0.90f, 0.74f),
            "Переключает непрерывную авторыбалку: автоматический заброс, ожидание поклёвки, подсечка и повторный заброс. Движение или другое заклинание останавливает цикл."}},
        {"summon_raft", {"summon_raft", "Плот", "Брёвенчатый плот", "0", "", color_f(0.30f, 0.72f, 0.94f),
            "Призывает или убирает брёвенчатый плот на воде для быстрого плавания и рыбалки с глубины. (Обучение у Старого Рыболова)"}},
        {"mount_draft_horse", {"mount_draft_horse", "Вороной", "Вороной тяжеловоз", "0", "", color_f(0.92f, 0.70f, 0.30f),
            "Призывает вороного тяжеловоза, садит некроманта в седло и ускоряет шаг, рысь и галоп. Нажмите снова, чтобы спешиться и отозвать скакуна. (Покупка у Конюха)"}},
        {"mount_skeleton_horse", {"mount_skeleton_horse", "Кост.конь", "Костяной конь", "0", "", color_f(0.36f, 0.88f, 0.96f),
            "Призывает костяного коня некроманта с посадочной и походной анимацией. Нажмите снова, чтобы спешиться и отозвать скакуна. (Покупка у Конюха)"}},
        {"mount_winged_lion", {"mount_winged_lion", "Кр. лев", "Крылатый лев", "0", "", color_f(0.98f, 0.78f, 0.24f),
            "Призывает летающего крылатого льва (2,00 м). Портал справа, сход влево. Пробел — взлёт/вверх, X/C — снижение. (Покупка у Конюха)"}}
    };
    return defs;
}

const std::vector<std::string>& GameHUD::spellbook_order() {
    static const std::vector<std::string> order = {
        "blue_skull", "bone_blast", "dark_heal", "bone_shield",
        "auto_attack", "attack_target", "recall_sanctuary", "summon_squad",
        "summon_minion", "summon_tank", "summon_mage", "summon_crossbow",
        "summon_cavalry", "curse_weakness", "corpse_explosion", "death_grip",
        "blood_frenzy", "fishing_rod", "auto_fishing", "summon_raft",
        "mount_draft_horse", "mount_skeleton_horse", "mount_winged_lion"
    };
    return order;
}

GameHUD::GameHUD(irr::IrrlichtDevice* device, GameWorld* world, AudioSystem* audio)
    : m_device(device), m_world(world), m_audio(audio) {
    if (m_device) {
        m_driver = m_device->getVideoDriver();
        m_smgr = m_device->getSceneManager();
    }
    m_slot_abilities = {
        "bone_blast", "blue_skull", "dark_heal", "summon_minion", "summon_tank",
        "summon_mage", "summon_crossbow", "summon_cavalry", "bone_shield", "recall_sanctuary",
        "attack_target",
        "auto_attack", "summon_squad", "curse_weakness", "corpse_explosion", "death_grip",
        "blood_frenzy", "auto_fishing", "", "", "", ""
    };
    reset_default_keybinds();
}

GameHUD::~GameHUD() = default;

void GameHUD::reset_default_keybinds() {
    m_keybinds = KeyBindings{};
}

void GameHUD::init() {
    load_theme_settings();
    if (m_audio) {
        m_music_vol = m_audio->get_music_volume();
        m_sfx_vol = m_audio->get_sfx_volume();
        m_muted = m_audio->is_muted();
    }
    load_fonts();
    build_static_textures();
}

void GameHUD::load_fonts() {
    if (!m_device) return;
    irr::gui::IGUIEnvironment* guienv = m_device->getGUIEnvironment();
    if (!guienv) return;
    m_font_11 = guienv->getFont("assets/ui/font/font_ru_11.xml");
    m_font_14 = guienv->getFont("assets/ui/font/font_ru_14.xml");
    m_font_18 = guienv->getFont("assets/ui/font/font_ru_18.xml");
    m_font_24 = guienv->getFont("assets/ui/font/font_ru_24.xml");
    m_font_32 = guienv->getFont("assets/ui/font/font_ru_32.xml");
    irr::gui::IGUIFont* builtin = guienv->getBuiltInFont();
    if (!m_font_14) m_font_14 = builtin;
    if (!m_font_11) m_font_11 = m_font_14;
    if (!m_font_18) m_font_18 = m_font_14;
}

void GameHUD::build_static_textures() {
    get_portrait_texture("necro");
    get_portrait_texture("lich");
    get_portrait_texture("enemy");
    get_portrait_texture("boss");
    get_endcap_texture(false);
    get_endcap_texture(true);
    get_minimap_bezel_texture();
    get_talent_backdrop_texture();
    ensure_shape_textures();
    // Pre-bake a crisp North-Up atlas up to 1024px at startup so boot never stalls;
    // higher resolutions (2048/4096) finish progressively in GameHUD::update().
    if (!m_world_atlas_hi.tex) {
        const int boot_res = std::min(std::max(512, m_world_map_resolution), 1024);
        bake_world_atlas_sync(m_world_atlas_hi, "world_atlas_hi", 6200.0f, boot_res, true);
        if (m_world_map_resolution > boot_res) {
            rebuild_world_map_atlas(m_world_map_resolution);
        }
    }
}

void GameHUD::ensure_shape_textures() {
    if (!m_driver) return;
    const bool prev_mips = m_driver->getTextureCreationFlag(irr::video::ETCF_CREATE_MIP_MAPS);
    m_driver->setTextureCreationFlag(irr::video::ETCF_CREATE_MIP_MAPS, false);

    if (!m_circle_tex) {
        const int sz = 64;
        if (irr::video::IImage* img = m_driver->createImage(irr::video::ECF_A8R8G8B8, irr::core::dimension2du(sz, sz))) {
            const float c = (static_cast<float>(sz) - 1.0f) * 0.5f;
            const float rad = c - 0.5f;
            if (auto* base = static_cast<irr::u8*>(img->lock())) {
                const irr::u32 pitch = img->getPitch();
                for (int y = 0; y < sz; ++y) {
                    auto* row = reinterpret_cast<irr::u32*>(base + static_cast<size_t>(y) * pitch);
                    const float dy = static_cast<float>(y) - c;
                    for (int x = 0; x < sz; ++x) {
                        const float dx = static_cast<float>(x) - c;
                        const float d = std::sqrt(dx * dx + dy * dy);
                        const float a = clampf(rad + 0.5f - d, 0.0f, 1.0f);
                        row[x] = (static_cast<irr::u32>(std::lround(a * 255.0f)) << 24) | 0x00FFFFFFu;
                    }
                }
                img->unlock();
            }
            m_circle_tex = m_driver->addTexture("hud_circle_aa", img);
            img->drop();
        }
    }

    if (!m_ring_tex) {
        const int sz = 128;
        if (irr::video::IImage* img = m_driver->createImage(irr::video::ECF_A8R8G8B8, irr::core::dimension2du(sz, sz))) {
            const float c = (static_cast<float>(sz) - 1.0f) * 0.5f;
            const float target_r = c - 1.5f;
            if (auto* base = static_cast<irr::u8*>(img->lock())) {
                const irr::u32 pitch = img->getPitch();
                for (int y = 0; y < sz; ++y) {
                    auto* row = reinterpret_cast<irr::u32*>(base + static_cast<size_t>(y) * pitch);
                    const float dy = static_cast<float>(y) - c;
                    for (int x = 0; x < sz; ++x) {
                        const float dx = static_cast<float>(x) - c;
                        const float d = std::sqrt(dx * dx + dy * dy);
                        const float a = clampf(1.25f - std::fabs(d - target_r), 0.0f, 1.0f);
                        row[x] = (static_cast<irr::u32>(std::lround(a * 255.0f)) << 24) | 0x00FFFFFFu;
                    }
                }
                img->unlock();
            }
            m_ring_tex = m_driver->addTexture("hud_ring_aa", img);
            img->drop();
        }
    }

    if (!m_mini_rot_tex) {
        const int sz = 128;
        if (irr::video::IImage* img = m_driver->createImage(irr::video::ECF_A8R8G8B8, irr::core::dimension2du(sz, sz))) {
            img->fill(irr::video::SColor(0, 10, 36, 56));
            m_mini_rot_tex = m_driver->addTexture("hud_minimap_rot", img);
            img->drop();
        }
    }

    m_driver->setTextureCreationFlag(irr::video::ETCF_CREATE_MIP_MAPS, prev_mips);
}

irr::video::ITexture* GameHUD::get_portrait_texture(const std::string& kind) {
    const std::string key = "portrait_v2_" + kind;
    auto it = m_tex_cache.find(key);
    if (it != m_tex_cache.end()) return it->second;

    const int sz = 64;
    CartoonCanvas cv(sz, sz, irr::video::SColor(0, 0, 0, 0));
    const bool is_lich = (kind == "lich");
    const bool is_enemy = (kind == "enemy");
    const bool is_boss = (kind == "boss");

    const irr::video::SColor rim_col = is_boss
        ? color_f(0.96f, 0.72f, 0.24f)
        : (is_enemy ? color_f(0.86f, 0.28f, 0.24f) : color_f(0.88f, 0.68f, 0.28f));
    const irr::video::SColor bg_col = is_boss
        ? color_f(0.24f, 0.08f, 0.05f)
        : (is_enemy ? color_f(0.18f, 0.07f, 0.09f) : (is_lich ? color_f(0.08f, 0.13f, 0.24f) : color_f(0.14f, 0.10f, 0.24f)));

    cv.draw_cartoon_medallion_bg(rim_col, bg_col);
    if (is_enemy || is_boss) {
        if (is_boss) {
            cv.ink_tri(15.0f, 24.0f, 12.0f, 10.0f, 23.0f, 19.0f, color_f(0.86f, 0.74f, 0.44f), 1.8f);
            cv.ink_tri(49.0f, 24.0f, 52.0f, 10.0f, 41.0f, 19.0f, color_f(0.86f, 0.74f, 0.44f), 1.8f);
        }
        cv.ink_circle(32.0f, 34.0f, 14.0f, is_boss ? color_f(0.56f, 0.24f, 0.20f) : color_f(0.64f, 0.40f, 0.30f), 2.2f);
        cv.ink_rounded_rect(23.0f, 38.0f, 18.0f, 7.0f, 3.0f, color_f(0.16f, 0.05f, 0.06f), 1.5f);
        cv.fill_circle_aa(26.5f, 30.0f, 3.0f, is_boss ? color_f(1.0f, 0.84f, 0.26f) : color_f(1.0f, 0.32f, 0.20f));
        cv.fill_circle_aa(37.5f, 30.0f, 3.0f, is_boss ? color_f(1.0f, 0.84f, 0.26f) : color_f(1.0f, 0.32f, 0.20f));
    } else {
        cv.ink_tri(32.0f, 10.0f, 13.0f, 44.0f, 51.0f, 44.0f, is_lich ? color_f(0.16f, 0.22f, 0.34f) : color_f(0.28f, 0.16f, 0.40f), 2.2f);
        cv.ink_circle(32.0f, 33.0f, 11.5f, is_lich ? color_f(0.74f, 0.82f, 0.90f) : color_f(0.54f, 0.52f, 0.66f), 2.0f);
        cv.fill_circle_aa(27.5f, 31.0f, 2.8f, is_lich ? color_f(0.32f, 0.92f, 1.0f) : color_f(0.82f, 0.52f, 1.0f));
        cv.fill_circle_aa(36.5f, 31.0f, 2.8f, is_lich ? color_f(0.32f, 0.92f, 1.0f) : color_f(0.82f, 0.52f, 1.0f));
    }

    irr::video::ITexture* tex = cv.upload(m_driver, key);
    m_tex_cache[key] = tex;
    return tex;
}

irr::video::ITexture* GameHUD::get_endcap_texture(bool right_side) {
    const std::string key = std::string("endcap_v2_") + (right_side ? "r" : "l");
    auto it = m_tex_cache.find(key);
    if (it != m_tex_cache.end()) return it->second;

    const int w = 64, h = 104;
    CartoonCanvas cv(w, h, irr::video::SColor(0, 0, 0, 0));
    auto map_x = [&](float x) { return right_side ? (static_cast<float>(w) - x) : x; };

    // Cartoon horned gargoyle stone wing & glowing crystal orb bracketing the 2-row action bar
    cv.ink_tri(map_x(60.0f), 14.0f, map_x(16.0f), 26.0f, map_x(58.0f), 46.0f, color_f(0.24f, 0.28f, 0.36f), 2.4f);
    cv.ink_tri(map_x(58.0f), 38.0f, map_x(8.0f), 52.0f, map_x(58.0f), 74.0f, color_f(0.20f, 0.24f, 0.32f), 2.4f);
    cv.ink_tri(map_x(58.0f), 64.0f, map_x(20.0f), 84.0f, map_x(58.0f), 96.0f, color_f(0.16f, 0.20f, 0.28f), 2.4f);
    // Golden trim & runes
    cv.ink_capsule(map_x(56.0f), 16.0f, map_x(18.0f), 26.0f, 2.2f, color_f(0.88f, 0.68f, 0.26f), 1.6f);
    cv.ink_capsule(map_x(56.0f), 95.0f, map_x(22.0f), 84.0f, 2.2f, color_f(0.88f, 0.68f, 0.26f), 1.6f);
    // Glowing arcane medallion eye
    cv.ink_circle(map_x(40.0f), 53.0f, 9.5f, color_f(0.86f, 0.68f, 0.26f), 2.2f);
    cv.fill_circle_aa(map_x(40.0f), 53.0f, 6.2f, color_f(0.14f, 0.78f, 0.98f));
    cv.fill_circle_aa(map_x(38.5f), 50.5f, 2.4f, color_f(0.86f, 0.98f, 1.0f));

    irr::video::ITexture* tex = cv.upload(m_driver, key);
    m_tex_cache[key] = tex;
    return tex;
}

irr::video::ITexture* GameHUD::get_minimap_bezel_texture() {
    const std::string key = "minimap_bezel_v2";
    auto it = m_tex_cache.find(key);
    if (it != m_tex_cache.end()) return it->second;

    const int sz = 256;
    CartoonCanvas cv(sz, sz, irr::video::SColor(0, 0, 0, 0));
    const float cx = 128.0f, cy = 128.0f;
    // Outer ink casing + restrained steel-blue ring + icy inner highlight (center stays transparent!)
    cv.fill_ring_aa(cx, cy, 118.5f, 7.5f, irr::video::SColor(255, 9, 14, 24));
    cv.fill_ring_aa(cx, cy, 118.5f, 4.8f, color_f(0.34f, 0.48f, 0.62f));
    cv.fill_ring_aa(cx, cy, 119.5f, 1.8f, color_f(0.66f, 0.80f, 0.91f));
    // 4 diagonal rivet gems
    for (int k = 0; k < 4; ++k) {
        const float a = (0.25f + static_cast<float>(k) * 0.5f) * PI_F;
        const float rx = cx + std::cos(a) * 118.5f;
        const float ry = cy + std::sin(a) * 118.5f;
        cv.ink_circle(rx, ry, 5.2f, color_f(0.24f, 0.84f, 0.96f), 2.0f);
        cv.fill_circle_aa(rx - 1.5f, ry - 1.5f, 1.6f, color_f(0.92f, 0.99f, 1.0f));
    }

    irr::video::ITexture* tex = cv.upload(m_driver, key);
    m_tex_cache[key] = tex;
    return tex;
}

irr::video::ITexture* GameHUD::get_talent_backdrop_texture() {
    const std::string key = "talent_bg_graveyard_v2";
    auto it = m_tex_cache.find(key);
    if (it != m_tex_cache.end()) return it->second;

    const int w = 560, h = 450;
    CartoonCanvas cv(w, h, color_f(0.05f, 0.08f, 0.15f, 1.0f));
    const float mx = static_cast<float>(w) * 0.72f;
    const float my = static_cast<float>(h) * 0.25f;

    for (int py = 0; py < h; ++py) {
        const float fy = static_cast<float>(py) / static_cast<float>(h);
        for (int px = 0; px < w; ++px) {
            const float fx = static_cast<float>(px) / static_cast<float>(w);
            irr::video::SColor col = lerp_color(color_f(0.05f, 0.08f, 0.16f, 1.0f),
                                                color_f(0.11f, 0.17f, 0.28f, 1.0f),
                                                clampf(fy * 1.05f, 0.0f, 1.0f));
            const float dm = std::hypot(static_cast<float>(px) - mx, static_cast<float>(py) - my);
            if (dm < 140.0f) {
                const float halo = std::pow(1.0f - dm / 140.0f, 2.0f) * 0.34f;
                col = lerp_color(col, color_f(0.38f, 0.68f, 0.88f, 1.0f), halo);
            }
            // Distant silhouette hill
            const float hill1 = 0.68f + std::sin(fx * 7.5f) * 0.04f + std::cos(fx * 16.0f) * 0.02f;
            if (fy > hill1) {
                col = lerp_color(col, color_f(0.06f, 0.09f, 0.15f, 1.0f), 0.85f);
            }
            // Foreground graveyard slope
            const float hill2 = 0.77f + std::cos(fx * 6.0f + 1.1f) * 0.03f;
            if (fy > hill2) {
                col = lerp_color(col, color_f(0.03f, 0.05f, 0.09f, 1.0f), 0.92f);
            }
            cv.set_px(px, py, col);
        }
    }
    // Cartoon cel moon + craters
    cv.ink_circle(mx, my, 42.0f, color_f(0.84f, 0.92f, 0.99f), 2.5f, color_f(0.16f, 0.24f, 0.38f));
    cv.fill_circle_aa(mx - 12.0f, my - 10.0f, 9.0f, color_f(0.72f, 0.82f, 0.92f));
    cv.fill_circle_aa(mx + 14.0f, my + 8.0f, 6.0f, color_f(0.72f, 0.82f, 0.92f));
    // Subtle twinkling stars
    const float stars[6][2] = {{64.f, 52.f}, {132.f, 88.f}, {228.f, 44.f}, {488.f, 68.f}, {516.f, 148.f}, {92.f, 144.f}};
    for (const auto& s : stars) {
        cv.fill_circle_aa(s[0], s[1], 2.0f, color_f(0.78f, 0.90f, 1.0f, 0.65f));
    }
    // Stylized crooked cartoon tombstones and fence spires
    cv.ink_rounded_rect(76.0f, 304.0f, 34.0f, 56.0f, 14.0f, color_f(0.12f, 0.16f, 0.24f), 2.2f);
    cv.ink_rounded_rect(456.0f, 294.0f, 38.0f, 68.0f, 15.0f, color_f(0.12f, 0.16f, 0.24f), 2.2f);
    cv.ink_capsule(475.0f, 310.0f, 475.0f, 344.0f, 2.5f, color_f(0.24f, 0.34f, 0.44f), 1.0f);
    cv.ink_capsule(464.0f, 322.0f, 486.0f, 322.0f, 2.5f, color_f(0.24f, 0.34f, 0.44f), 1.0f);

    irr::video::ITexture* tex = cv.upload(m_driver, key);
    m_tex_cache[key] = tex;
    return tex;
}

irr::video::ITexture* GameHUD::get_item_icon(const std::string& icon_key, irr::video::SColor accent) {
    char buf[128];
    snprintf(buf, sizeof(buf), "item_v2_%s_%08X", icon_key.c_str(), accent.color);
    const std::string key(buf);
    auto it = m_tex_cache.find(key);
    if (it != m_tex_cache.end()) return it->second;

    if (irr::video::ITexture* custom = get_skin_texture("item_" + icon_key)) {
        m_tex_cache[key] = custom;
        return custom;
    }
    CartoonCanvas cv(64, 64);
    cv.draw_cartoon_bg(accent, 0.08f, 0.10f, 0.17f);

    if (icon_key == "staff") {
        cv.ink_capsule(14.0f, 50.0f, 44.0f, 20.0f, 3.2f, color_f(0.58f, 0.36f, 0.20f), 2.0f);
        cv.ink_capsule(37.0f, 21.0f, 46.0f, 29.0f, 2.5f, color_f(0.92f, 0.74f, 0.28f), 1.8f);
        cv.ink_circle(47.0f, 17.0f, 8.5f, color_f(0.22f, 0.78f, 0.99f), 2.2f);
        cv.fill_circle_aa(44.5f, 14.5f, 3.6f, color_f(0.84f, 0.98f, 1.0f));
    } else if (icon_key == "tome" || icon_key == "skull") {
        cv.ink_rounded_rect(16.0f, 13.0f, 33.0f, 38.0f, 4.0f, color_f(0.46f, 0.22f, 0.52f), 2.2f);
        cv.ink_rounded_rect(15.0f, 13.0f, 8.0f, 38.0f, 2.5f, color_f(0.90f, 0.70f, 0.26f), 1.8f);
        cv.ink_circle(35.0f, 31.0f, 8.0f, accent, 1.8f);
        cv.fill_circle_aa(35.0f, 31.0f, 4.2f, color_f(0.95f, 0.92f, 1.0f));
    } else if (icon_key == "head") {
        cv.ink_circle(32.0f, 29.0f, 15.0f, color_f(0.28f, 0.26f, 0.42f), 2.2f);
        cv.ink_rounded_rect(18.0f, 29.0f, 28.0f, 20.0f, 5.0f, color_f(0.24f, 0.22f, 0.36f), 2.0f);
        cv.fill_circle_aa(32.0f, 32.0f, 8.5f, color_f(0.06f, 0.07f, 0.11f));
        cv.fill_circle_aa(27.5f, 31.0f, 2.3f, color_f(0.28f, 0.90f, 1.0f));
        cv.fill_circle_aa(36.5f, 31.0f, 2.3f, color_f(0.28f, 0.90f, 1.0f));
        cv.ink_circle(32.0f, 15.0f, 3.6f, accent, 1.6f);
    } else if (icon_key == "shoulder") {
        cv.ink_tri(14.0f, 26.0f, 9.0f, 12.0f, 24.0f, 20.0f, color_f(0.86f, 0.90f, 0.95f), 2.0f);
        cv.ink_tri(50.0f, 26.0f, 55.0f, 12.0f, 40.0f, 20.0f, color_f(0.86f, 0.90f, 0.95f), 2.0f);
        cv.ink_circle(21.0f, 34.0f, 11.0f, color_f(0.36f, 0.42f, 0.54f), 2.2f);
        cv.ink_circle(43.0f, 34.0f, 11.0f, color_f(0.36f, 0.42f, 0.54f), 2.2f);
        cv.ink_rounded_rect(18.0f, 30.0f, 28.0f, 8.0f, 3.5f, accent, 1.8f);
    } else if (icon_key == "chest") {
        cv.ink_rounded_rect(10.0f, 18.0f, 44.0f, 16.0f, 5.0f, color_f(0.26f, 0.22f, 0.38f), 2.2f);
        cv.ink_rounded_rect(17.0f, 16.0f, 30.0f, 35.0f, 6.0f, color_f(0.32f, 0.28f, 0.46f), 2.2f);
        cv.ink_rounded_rect(27.0f, 18.0f, 10.0f, 31.0f, 3.0f, accent, 1.6f);
        cv.fill_circle_aa(32.0f, 24.0f, 3.2f, color_f(0.95f, 0.98f, 1.0f));
    } else if (icon_key == "hands") {
        cv.ink_capsule(18.0f, 28.0f, 18.0f, 14.0f, 3.2f, color_f(0.52f, 0.58f, 0.68f), 1.8f);
        cv.ink_capsule(26.0f, 27.0f, 26.0f, 11.0f, 3.2f, color_f(0.52f, 0.58f, 0.68f), 1.8f);
        cv.ink_capsule(34.0f, 27.0f, 34.0f, 12.0f, 3.2f, color_f(0.52f, 0.58f, 0.68f), 1.8f);
        cv.ink_capsule(42.0f, 30.0f, 48.0f, 24.0f, 3.2f, color_f(0.52f, 0.58f, 0.68f), 1.8f);
        cv.ink_rounded_rect(16.0f, 25.0f, 24.0f, 23.0f, 5.0f, color_f(0.42f, 0.48f, 0.58f), 2.2f);
        cv.ink_rounded_rect(16.0f, 41.0f, 24.0f, 8.0f, 3.0f, accent, 1.8f);
    } else if (icon_key == "waist") {
        cv.ink_rounded_rect(10.0f, 26.0f, 44.0f, 12.0f, 4.0f, color_f(0.52f, 0.34f, 0.20f), 2.2f);
        cv.ink_rounded_rect(23.0f, 21.0f, 18.0f, 22.0f, 4.0f, color_f(0.90f, 0.72f, 0.26f), 2.0f);
        cv.ink_circle(32.0f, 32.0f, 4.5f, accent, 1.6f);
    } else if (icon_key == "legs") {
        cv.ink_rounded_rect(18.0f, 14.0f, 28.0f, 14.0f, 4.0f, color_f(0.32f, 0.36f, 0.48f), 2.2f);
        cv.ink_rounded_rect(18.0f, 26.0f, 11.0f, 25.0f, 3.5f, color_f(0.28f, 0.32f, 0.44f), 2.0f);
        cv.ink_rounded_rect(35.0f, 26.0f, 11.0f, 25.0f, 3.5f, color_f(0.28f, 0.32f, 0.44f), 2.0f);
        cv.ink_rounded_rect(18.0f, 34.0f, 11.0f, 5.0f, 1.5f, accent, 1.4f);
        cv.ink_rounded_rect(35.0f, 34.0f, 11.0f, 5.0f, 1.5f, accent, 1.4f);
    } else if (icon_key == "feet") {
        cv.ink_rounded_rect(18.0f, 15.0f, 18.0f, 24.0f, 4.0f, color_f(0.42f, 0.28f, 0.18f), 2.2f);
        cv.ink_rounded_rect(18.0f, 36.0f, 30.0f, 13.0f, 5.0f, color_f(0.34f, 0.22f, 0.14f), 2.2f);
        cv.ink_rounded_rect(18.0f, 15.0f, 18.0f, 6.0f, 2.5f, accent, 1.6f);
    } else if (icon_key == "neck") {
        cv.fill_ring_aa(32.0f, 26.0f, 13.0f, 3.5f, irr::video::SColor(255, 14, 16, 26));
        cv.fill_ring_aa(32.0f, 26.0f, 13.0f, 2.0f, color_f(0.90f, 0.74f, 0.30f));
        cv.ink_circle(32.0f, 42.0f, 8.0f, accent, 2.2f);
        cv.fill_circle_aa(30.0f, 39.5f, 2.8f, color_f(0.95f, 0.99f, 1.0f));
    } else if (icon_key == "ring1" || icon_key == "ring2" || icon_key == "ring") {
        cv.fill_ring_aa(32.0f, 35.0f, 13.5f, 4.8f, irr::video::SColor(255, 14, 16, 26));
        cv.fill_ring_aa(32.0f, 35.0f, 13.5f, 2.8f, color_f(0.92f, 0.76f, 0.30f));
        cv.ink_circle(32.0f, 20.0f, 6.5f, accent, 2.0f);
        cv.fill_circle_aa(30.0f, 18.0f, 2.2f, color_f(1.0f, 1.0f, 1.0f));
    } else if (icon_key == "bag") {
        cv.ink_rounded_rect(22.0f, 14.0f, 20.0f, 10.0f, 4.0f, color_f(0.46f, 0.30f, 0.16f), 2.0f);
        cv.ink_circle(32.0f, 37.0f, 15.0f, color_f(0.56f, 0.38f, 0.22f), 2.2f);
        cv.ink_rounded_rect(19.0f, 22.0f, 26.0f, 5.0f, 2.5f, accent, 1.8f);
        cv.ink_rounded_rect(28.0f, 31.0f, 8.0f, 7.0f, 2.0f, color_f(0.94f, 0.76f, 0.28f), 1.6f);
    } else if (icon_key == "potion_hp" || icon_key == "potion_mana") {
        const bool is_hp = (icon_key == "potion_hp");
        const irr::video::SColor liq = is_hp ? color_f(0.92f, 0.18f, 0.24f) : color_f(0.18f, 0.56f, 0.96f);
        const irr::video::SColor hi  = is_hp ? color_f(1.0f, 0.68f, 0.72f) : color_f(0.72f, 0.92f, 1.0f);
        cv.ink_rounded_rect(27.0f, 11.0f, 10.0f, 6.0f, 2.0f, color_f(0.64f, 0.44f, 0.24f), 1.8f);
        cv.ink_rounded_rect(25.0f, 16.0f, 14.0f, 10.0f, 3.0f, color_f(0.70f, 0.84f, 0.94f), 2.0f);
        cv.ink_circle(32.0f, 38.0f, 13.5f, liq, 2.4f);
        cv.fill_circle_aa(27.5f, 33.5f, 4.0f, hi);
    } else if (icon_key == "scroll_power" || icon_key == "scroll_armor" || icon_key == "scroll") {
        cv.ink_rounded_rect(17.0f, 15.0f, 30.0f, 34.0f, 4.0f, color_f(0.90f, 0.82f, 0.62f), 2.2f);
        cv.ink_rounded_rect(14.0f, 12.0f, 36.0f, 7.0f, 3.5f, color_f(0.70f, 0.52f, 0.28f), 2.0f);
        cv.ink_rounded_rect(14.0f, 45.0f, 36.0f, 7.0f, 3.5f, color_f(0.70f, 0.52f, 0.28f), 2.0f);
        if (icon_key == "scroll_power") {
            cv.ink_star(32.0f, 32.0f, 9.5f, 4.2f, 4, 0.0f, color_f(0.82f, 0.30f, 0.98f), 1.6f);
        } else if (icon_key == "scroll_armor") {
            cv.ink_rounded_rect(24.0f, 24.0f, 16.0f, 14.0f, 4.0f, color_f(0.28f, 0.48f, 0.72f), 1.8f);
            cv.fill_circle_aa(32.0f, 31.0f, 3.6f, color_f(0.98f, 0.84f, 0.32f));
        } else {
            cv.ink_circle(32.0f, 32.0f, 6.5f, accent, 1.8f);
        }
    } else if (icon_key == "fish" || icon_key.rfind("fish_", 0) == 0) {
        // Stylized cartoon caught fish icon tinted by rarity accent
        cv.fill_capsule_aa(12.0f, 47.0f, 52.0f, 47.0f, 1.8f, color_f(0.18f, 0.62f, 0.86f, 0.65f));
        cv.ink_tri(21.0f, 32.0f, 10.0f, 20.0f, 10.0f, 44.0f, darken_col(accent, 0.16f), 2.0f);
        cv.ink_tri(30.0f, 22.0f, 36.0f, 13.0f, 41.0f, 24.0f, darken_col(accent, 0.10f), 1.8f);
        cv.ink_circle(30.0f, 32.0f, 11.5f, accent, 2.2f);
        cv.ink_circle(39.0f, 32.0f, 10.5f, lighten_col(accent, 0.18f), 2.2f);
        cv.fill_circle_aa(35.0f, 30.0f, 7.5f, accent);
        cv.fill_capsule_aa(28.0f, 27.0f, 41.0f, 27.0f, 2.2f, irr::video::SColor(95, 255, 255, 255));
        cv.ink_circle(43.5f, 29.5f, 3.0f, color_f(0.96f, 0.98f, 1.0f), 1.4f);
        cv.fill_circle_aa(44.2f, 29.5f, 1.4f, irr::video::SColor(255, 16, 18, 28));
    } else {
        cv.ink_circle(32.0f, 32.0f, 12.0f, accent, 2.2f);
    }

    irr::video::ITexture* tex = cv.upload(m_driver, key);
    m_tex_cache[key] = tex;
    return tex;
}

irr::video::ITexture* GameHUD::get_ability_icon(const std::string& ability_id, irr::video::SColor accent) {
    const std::string key = "ability_v2_" + ability_id;
    auto it = m_tex_cache.find(key);
    if (it != m_tex_cache.end()) return it->second;

    if (irr::video::ITexture* skin = get_skin_texture("ic_" + ability_id)) {
        m_tex_cache[key] = skin;
        return skin;
    }

    CartoonCanvas cv(64, 64);
    if (ability_id == "curse_debuff_world") {
        cv.draw_cartoon_medallion_bg(color_f(0.64f, 0.96f, 0.28f), color_f(0.16f, 0.06f, 0.24f));
        // Cursed Hex Eye + broken rune cross — crisp, zero skulls!
        cv.fill_ring_aa(32.0f, 32.0f, 16.0f, 2.2f, color_f(0.74f, 0.32f, 0.96f));
        cv.ink_circle(32.0f, 32.0f, 11.0f, color_f(0.62f, 0.98f, 0.28f), 2.0f);
        cv.fill_capsule_aa(32.0f, 24.0f, 32.0f, 40.0f, 2.4f, irr::video::SColor(255, 16, 12, 26));
        cv.fill_circle_aa(32.0f, 31.0f, 2.2f, color_f(0.96f, 1.0f, 0.72f));
        cv.ink_capsule(20.0f, 45.0f, 44.0f, 19.0f, 2.0f, color_f(0.94f, 0.34f, 0.98f), 1.4f);
        irr::video::ITexture* tex = cv.upload(m_driver, key);
        m_tex_cache[key] = tex;
        return tex;
    }

    cv.draw_cartoon_bg(accent, 0.06f, 0.08f, 0.15f);

    if (ability_id == "summon_minion") {
        // Cartoon skeletal warrior helmet + raised sword
        cv.ink_capsule(44.0f, 44.0f, 50.0f, 16.0f, 2.6f, color_f(0.86f, 0.92f, 0.96f), 1.8f);
        cv.ink_capsule(40.0f, 36.0f, 49.0f, 38.0f, 2.0f, color_f(0.88f, 0.68f, 0.28f), 1.4f);
        cv.ink_circle(26.0f, 26.0f, 10.5f, color_f(0.86f, 0.90f, 0.94f), 2.2f);
        cv.ink_rounded_rect(19.0f, 32.0f, 14.0f, 9.0f, 3.0f, color_f(0.76f, 0.82f, 0.88f), 2.0f);
        cv.fill_circle_aa(22.5f, 26.0f, 2.6f, accent);
        cv.fill_circle_aa(29.5f, 26.0f, 2.6f, accent);
    } else if (ability_id == "summon_tank") {
        // Cartoon heavy kite shield with glowing frost rune
        cv.ink_rounded_rect(18.0f, 14.0f, 28.0f, 26.0f, 6.0f, color_f(0.32f, 0.44f, 0.58f), 2.4f);
        cv.ink_tri(18.0f, 36.0f, 46.0f, 36.0f, 32.0f, 52.0f, color_f(0.24f, 0.34f, 0.48f), 2.2f);
        cv.fill_rounded_rect_aa(22.0f, 18.0f, 20.0f, 18.0f, 4.0f, color_f(0.18f, 0.26f, 0.36f));
        cv.ink_capsule(32.0f, 20.0f, 32.0f, 42.0f, 2.4f, accent, 1.4f);
        cv.ink_capsule(23.0f, 29.0f, 41.0f, 29.0f, 2.4f, color_f(0.88f, 0.94f, 1.0f), 1.4f);
    } else if (ability_id == "summon_mage") {
        // Pointed wizard hat + glowing violet frost orb
        cv.ink_tri(28.0f, 12.0f, 14.0f, 38.0f, 42.0f, 38.0f, color_f(0.34f, 0.18f, 0.48f), 2.2f);
        cv.ink_capsule(11.0f, 38.0f, 45.0f, 38.0f, 3.0f, color_f(0.46f, 0.26f, 0.62f), 1.8f);
        cv.ink_capsule(14.0f, 36.0f, 42.0f, 36.0f, 1.8f, color_f(0.92f, 0.72f, 0.28f), 1.2f);
        cv.ink_circle(47.0f, 25.0f, 7.5f, accent, 2.0f);
        cv.fill_circle_aa(45.0f, 23.0f, 3.0f, color_f(0.96f, 0.90f, 1.0f));
    } else if (ability_id == "summon_crossbow") {
        // Stylized cartoon crossbow + emerald bolt
        cv.ink_capsule(14.0f, 44.0f, 46.0f, 20.0f, 3.2f, color_f(0.54f, 0.36f, 0.20f), 2.0f);
        cv.ink_capsule(22.0f, 14.0f, 48.0f, 44.0f, 2.4f, accent, 1.8f);
        cv.fill_capsule_aa(22.0f, 14.0f, 20.0f, 42.0f, 1.0f, color_f(0.92f, 0.94f, 0.98f));
        cv.fill_capsule_aa(20.0f, 42.0f, 48.0f, 44.0f, 1.0f, color_f(0.92f, 0.94f, 0.98f));
        cv.ink_tri(43.0f, 22.0f, 52.0f, 15.0f, 48.0f, 26.0f, color_f(0.42f, 0.98f, 0.68f), 1.6f);
    } else if (ability_id == "summon_cavalry") {
        // Long diagonal cavalry rapier-lance + pennant + spectral steed crest
        cv.ink_circle(22.0f, 34.0f, 10.5f, color_f(0.84f, 0.88f, 0.94f), 2.0f);
        cv.ink_tri(15.0f, 26.0f, 20.0f, 16.0f, 26.0f, 26.0f, color_f(0.76f, 0.82f, 0.90f), 1.6f);
        cv.fill_circle_aa(25.0f, 32.0f, 2.4f, color_f(0.28f, 0.88f, 1.0f));
        cv.ink_capsule(14.0f, 50.0f, 52.0f, 12.0f, 2.6f, color_f(0.86f, 0.92f, 0.98f), 1.8f);
        cv.ink_circle(23.0f, 41.0f, 5.5f, color_f(0.82f, 0.64f, 0.30f), 1.6f);
        cv.ink_tri(38.0f, 24.0f, 51.0f, 28.0f, 42.0f, 35.0f, accent, 1.4f);
    } else if (ability_id == "summon_squad") {
        // Three spectral helmets on golden battle standard
        cv.ink_rounded_rect(14.0f, 44.0f, 36.0f, 6.0f, 3.0f, color_f(0.94f, 0.76f, 0.28f), 1.8f);
        for (float ox : {-13.0f, 0.0f, 13.0f}) {
            cv.ink_rounded_rect(32.0f + ox - 5.0f, 31.0f, 10.0f, 12.0f, 3.0f, accent, 1.8f);
            cv.ink_circle(32.0f + ox, 24.0f, 6.0f, color_f(0.88f, 0.94f, 0.98f), 1.8f);
        }
    } else if (ability_id == "blue_skull") {
        // Blazing cartoon frost-flame skull projectile
        cv.fill_circle_aa(32.0f, 30.0f, 18.0f, irr::video::SColor(110, 42, 188, 255));
        cv.ink_tri(20.0f, 26.0f, 32.0f, 10.0f, 44.0f, 26.0f, color_f(0.24f, 0.82f, 1.0f), 2.0f);
        cv.ink_circle(32.0f, 31.0f, 12.0f, color_f(0.84f, 0.96f, 1.0f), 2.2f);
        cv.ink_rounded_rect(25.0f, 39.0f, 14.0f, 8.0f, 3.0f, color_f(0.72f, 0.88f, 0.98f), 1.8f);
        cv.fill_circle_aa(27.5f, 30.5f, 3.2f, color_f(0.06f, 0.22f, 0.48f));
        cv.fill_circle_aa(36.5f, 30.5f, 3.2f, color_f(0.06f, 0.22f, 0.48f));
        cv.fill_circle_aa(27.5f, 30.5f, 1.4f, color_f(0.42f, 0.96f, 1.0f));
        cv.fill_circle_aa(36.5f, 30.5f, 1.4f, color_f(0.42f, 0.96f, 1.0f));
    } else if (ability_id == "bone_blast") {
        // Outward starburst of bone spikes
        cv.ink_star(32.0f, 32.0f, 21.0f, 9.0f, 8, 0.2f, accent, 2.0f);
        cv.ink_circle(32.0f, 32.0f, 8.5f, color_f(0.80f, 0.64f, 1.0f), 1.8f);
        cv.fill_circle_aa(30.0f, 30.0f, 3.6f, color_f(0.98f, 0.96f, 1.0f));
    } else if (ability_id == "bone_shield") {
        // Orbiting bone shield crest
        cv.ink_circle(32.0f, 32.0f, 17.5f, color_f(0.42f, 0.50f, 0.62f), 2.4f);
        cv.fill_circle_aa(32.0f, 32.0f, 12.5f, color_f(0.16f, 0.20f, 0.30f));
        cv.ink_rounded_rect(21.0f, 24.0f, 22.0f, 5.0f, 2.5f, color_f(0.92f, 0.95f, 0.98f), 1.5f);
        cv.ink_rounded_rect(21.0f, 34.0f, 22.0f, 5.0f, 2.5f, color_f(0.92f, 0.95f, 0.98f), 1.5f);
        cv.ink_circle(32.0f, 31.5f, 4.5f, color_f(0.30f, 0.88f, 1.0f), 1.6f);
    } else if (ability_id == "dark_heal") {
        // Chunky cartoon emerald healing cross + glowing core
        cv.ink_rounded_rect(26.0f, 13.0f, 12.0f, 38.0f, 4.0f, color_f(0.24f, 0.92f, 0.50f), 2.2f);
        cv.ink_rounded_rect(13.0f, 26.0f, 38.0f, 12.0f, 4.0f, color_f(0.24f, 0.92f, 0.50f), 2.2f);
        cv.fill_rounded_rect_aa(28.0f, 15.0f, 8.0f, 34.0f, 3.0f, color_f(0.32f, 0.96f, 0.58f));
        cv.fill_rounded_rect_aa(15.0f, 28.0f, 34.0f, 8.0f, 3.0f, color_f(0.32f, 0.96f, 0.58f));
        cv.fill_circle_aa(32.0f, 32.0f, 5.5f, color_f(0.86f, 1.0f, 0.90f));
    } else if (ability_id == "recall_sanctuary") {
        // Swirling golden-azure sanctuary portal
        cv.ink_circle(32.0f, 32.0f, 17.5f, color_f(0.98f, 0.74f, 0.22f), 2.4f);
        cv.fill_circle_aa(32.0f, 32.0f, 13.0f, color_f(0.14f, 0.56f, 0.90f));
        cv.fill_ring_aa(32.0f, 32.0f, 9.5f, 1.8f, color_f(0.56f, 0.94f, 1.0f));
        cv.fill_circle_aa(32.0f, 32.0f, 5.0f, color_f(0.92f, 0.98f, 1.0f));
    } else if (ability_id == "attack_target") {
        // Crossed cartoon battle swords
        cv.ink_capsule(14.0f, 50.0f, 48.0f, 16.0f, 2.8f, color_f(0.90f, 0.94f, 0.98f), 2.0f);
        cv.ink_capsule(50.0f, 50.0f, 16.0f, 16.0f, 2.8f, color_f(0.90f, 0.94f, 0.98f), 2.0f);
        cv.ink_capsule(15.0f, 40.0f, 24.0f, 49.0f, 2.4f, color_f(0.90f, 0.70f, 0.26f), 1.6f);
        cv.ink_capsule(49.0f, 40.0f, 40.0f, 49.0f, 2.4f, color_f(0.90f, 0.70f, 0.26f), 1.6f);
        cv.ink_circle(32.0f, 33.0f, 5.0f, accent, 1.8f);
    } else if (ability_id == "auto_attack") {
        // Glowing golden-cyan mage staff bolt
        cv.ink_capsule(14.0f, 50.0f, 42.0f, 22.0f, 3.0f, color_f(0.68f, 0.48f, 0.26f), 2.0f);
        cv.ink_star(46.0f, 18.0f, 10.5f, 4.5f, 4, 0.35f, accent, 1.8f);
        cv.fill_circle_aa(46.0f, 18.0f, 4.0f, color_f(0.98f, 0.98f, 0.80f));
        cv.fill_ring_aa(24.0f, 40.0f, 6.0f, 1.6f, color_f(0.38f, 0.94f, 0.74f));
    } else if (ability_id == "curse_weakness") {
        // Cursed Hex Sigil + Eye breaking a golden blade (NO skull!)
        cv.fill_ring_aa(32.0f, 32.0f, 18.5f, 2.4f, color_f(0.76f, 0.34f, 0.98f));
        cv.ink_circle(32.0f, 32.0f, 12.5f, color_f(0.58f, 0.94f, 0.30f), 2.2f);
        cv.fill_capsule_aa(32.0f, 23.0f, 32.0f, 41.0f, 2.5f, irr::video::SColor(255, 16, 14, 28));
        cv.fill_circle_aa(32.0f, 30.0f, 2.2f, color_f(0.96f, 1.0f, 0.74f));
        cv.ink_capsule(16.0f, 48.0f, 48.0f, 16.0f, 2.2f, color_f(0.94f, 0.32f, 0.96f), 1.5f);
    } else if (ability_id == "corpse_explosion") {
        // Explosive magma-crimson detonation
        cv.ink_star(32.0f, 32.0f, 21.0f, 9.5f, 7, 0.1f, color_f(0.98f, 0.56f, 0.16f), 2.0f);
        cv.ink_circle(32.0f, 32.0f, 10.5f, accent, 1.8f);
        cv.fill_circle_aa(31.0f, 30.0f, 5.2f, color_f(1.0f, 0.92f, 0.64f));
    } else if (ability_id == "death_grip") {
        // Spectral frost-blue claw & pulling chain
        cv.ink_capsule(12.0f, 42.0f, 28.0f, 32.0f, 2.6f, accent, 1.8f);
        cv.ink_capsule(12.0f, 22.0f, 28.0f, 32.0f, 2.6f, accent, 1.8f);
        cv.ink_rounded_rect(28.0f, 23.0f, 18.0f, 18.0f, 5.0f, color_f(0.28f, 0.56f, 0.82f), 2.0f);
        cv.ink_capsule(33.0f, 24.0f, 36.0f, 14.0f, 2.4f, accent, 1.6f);
        cv.ink_capsule(40.0f, 24.0f, 45.0f, 15.0f, 2.4f, accent, 1.6f);
        cv.ink_capsule(46.0f, 29.0f, 52.0f, 23.0f, 2.4f, accent, 1.6f);
    } else if (ability_id == "blood_frenzy") {
        // Crimson fury droplet & triple berserk slash
        cv.ink_circle(32.0f, 37.0f, 13.5f, color_f(0.74f, 0.10f, 0.18f), 2.2f);
        cv.ink_tri(20.0f, 34.0f, 32.0f, 13.0f, 44.0f, 34.0f, accent, 2.0f);
        cv.fill_circle_aa(32.0f, 36.0f, 7.0f, color_f(1.0f, 0.42f, 0.44f));
        cv.fill_capsule_aa(22.0f, 44.0f, 42.0f, 24.0f, 2.0f, color_f(1.0f, 0.86f, 0.72f));
    } else if (ability_id == "fishing_rod") {
        // Curved fishing rod, silver line, water ripples, red/white bobber & hook
        cv.fill_capsule_aa(12.0f, 50.0f, 52.0f, 50.0f, 2.2f, color_f(0.16f, 0.64f, 0.90f, 0.78f));
        cv.fill_capsule_aa(20.0f, 45.0f, 50.0f, 45.0f, 1.5f, color_f(0.46f, 0.88f, 0.98f, 0.65f));
        cv.ink_capsule(11.0f, 51.0f, 20.0f, 42.0f, 3.2f, color_f(0.38f, 0.24f, 0.14f), 1.8f);
        cv.ink_capsule(19.0f, 43.0f, 44.0f, 14.0f, 2.2f, color_f(0.78f, 0.56f, 0.30f), 1.8f);
        cv.fill_capsule_aa(44.0f, 14.0f, 44.0f, 34.0f, 1.0f, color_f(0.88f, 0.96f, 1.0f));
        cv.ink_circle(44.0f, 37.0f, 5.5f, color_f(0.96f, 0.24f, 0.22f), 1.8f);
        cv.fill_circle_aa(44.0f, 39.0f, 3.8f, color_f(0.96f, 0.97f, 0.99f));
        cv.fill_capsule_aa(44.0f, 42.0f, 44.0f, 49.0f, 1.0f, color_f(0.82f, 0.88f, 0.96f));
        cv.ink_capsule(44.0f, 49.0f, 39.0f, 48.0f, 1.3f, color_f(0.82f, 0.88f, 0.96f), 1.0f);
    } else if (ability_id == "auto_fishing") {
        // Fishing bobber with a circular repeat current: automatic cast and reel.
        cv.fill_ring_aa(32.0f, 32.0f, 22.0f, 2.2f, color_f(0.26f, 0.92f, 0.72f, 0.86f));
        cv.ink_tri(48.0f, 12.0f, 53.0f, 25.0f, 39.0f, 22.0f, color_f(0.46f, 1.0f, 0.80f), 1.6f);
        cv.ink_capsule(17.0f, 48.0f, 27.0f, 35.0f, 2.2f, color_f(0.78f, 0.56f, 0.30f), 1.7f);
        cv.ink_capsule(27.0f, 35.0f, 43.0f, 15.0f, 1.7f, color_f(0.86f, 0.94f, 1.0f), 1.3f);
        cv.ink_circle(43.0f, 35.0f, 6.0f, color_f(0.96f, 0.26f, 0.22f), 1.8f);
        cv.fill_circle_aa(43.0f, 37.0f, 3.8f, color_f(0.98f, 0.98f, 1.0f));
        cv.ink_capsule(18.0f, 53.0f, 48.0f, 53.0f, 1.8f, color_f(0.20f, 0.70f, 0.96f), 1.2f);
    } else if (ability_id == "summon_raft") {
        // Bound timber log raft floating on water with glowing bow lantern
        cv.fill_capsule_aa(10.0f, 49.0f, 54.0f, 49.0f, 2.6f, color_f(0.14f, 0.58f, 0.88f, 0.80f));
        for (float ry : {23.0f, 30.0f, 37.0f, 44.0f}) {
            cv.ink_capsule(14.0f, ry, 50.0f, ry, 2.8f, color_f(0.62f, 0.42f, 0.24f), 1.8f);
        }
        cv.ink_rounded_rect(19.0f, 20.0f, 5.0f, 27.0f, 2.0f, color_f(0.86f, 0.68f, 0.32f), 1.4f);
        cv.ink_rounded_rect(40.0f, 20.0f, 5.0f, 27.0f, 2.0f, color_f(0.86f, 0.68f, 0.32f), 1.4f);
        cv.ink_circle(47.0f, 18.0f, 4.8f, color_f(0.99f, 0.78f, 0.26f), 1.6f);
        cv.fill_circle_aa(47.0f, 18.0f, 2.3f, color_f(1.0f, 0.96f, 0.74f));
    } else if (ability_id == "mount_draft_horse") {
        // Dark armored draft horse silhouette with warm golden bridle & saddle accent
        cv.ink_tri(24.0f, 12.0f, 20.0f, 23.0f, 30.0f, 20.0f, color_f(0.22f, 0.19f, 0.18f), 1.6f);
        cv.ink_tri(33.0f, 10.0f, 31.0f, 22.0f, 40.0f, 20.0f, color_f(0.26f, 0.22f, 0.20f), 1.6f);
        cv.ink_capsule(18.0f, 52.0f, 26.0f, 26.0f, 10.5f, color_f(0.20f, 0.18f, 0.17f), 2.0f);
        cv.ink_capsule(29.0f, 23.0f, 48.0f, 31.0f, 7.6f, color_f(0.24f, 0.21f, 0.20f), 2.0f);
        cv.ink_capsule(14.0f, 48.0f, 18.0f, 24.0f, 3.2f, color_f(0.11f, 0.10f, 0.12f), 1.6f);
        cv.ink_capsule(38.0f, 24.0f, 44.0f, 36.0f, 1.8f, color_f(0.94f, 0.72f, 0.28f), 1.2f);
        cv.ink_capsule(21.0f, 40.0f, 45.0f, 34.0f, 1.9f, color_f(0.90f, 0.68f, 0.24f), 1.2f);
        cv.fill_circle_aa(35.0f, 24.5f, 2.3f, color_f(1.0f, 0.84f, 0.34f));
        cv.fill_circle_aa(47.0f, 32.0f, 1.5f, color_f(0.10f, 0.08f, 0.09f));
    } else if (ability_id == "mount_skeleton_horse") {
        // Spectral bone steed skull with glowing cyan eye & dark steel bridle
        cv.fill_circle_aa(34.0f, 26.0f, 18.0f, irr::video::SColor(95, 48, 210, 245));
        cv.ink_tri(24.0f, 12.0f, 20.0f, 23.0f, 30.0f, 20.0f, color_f(0.84f, 0.88f, 0.92f), 1.6f);
        cv.ink_tri(33.0f, 10.0f, 31.0f, 22.0f, 40.0f, 20.0f, color_f(0.88f, 0.92f, 0.96f), 1.6f);
        cv.ink_capsule(18.0f, 52.0f, 26.0f, 28.0f, 7.6f, color_f(0.76f, 0.82f, 0.88f), 1.8f);
        for (float vy : {33.0f, 40.0f, 47.0f}) {
            cv.fill_capsule_aa(15.0f, vy, 26.0f, vy - 2.0f, 1.8f, color_f(0.22f, 0.30f, 0.42f));
        }
        cv.ink_capsule(29.0f, 23.0f, 48.0f, 31.0f, 7.2f, color_f(0.92f, 0.95f, 0.98f), 2.0f);
        cv.ink_capsule(22.0f, 42.0f, 45.0f, 34.0f, 1.8f, color_f(0.26f, 0.80f, 0.96f), 1.2f);
        cv.fill_circle_aa(35.0f, 24.5f, 3.0f, color_f(0.06f, 0.16f, 0.28f));
        cv.fill_circle_aa(35.0f, 24.5f, 1.9f, color_f(0.38f, 0.96f, 1.0f));
        cv.fill_circle_aa(47.0f, 32.0f, 1.6f, color_f(0.10f, 0.18f, 0.28f));
    } else if (ability_id == "mount_winged_lion") {
        // Golden winged lion emblem
        cv.fill_circle_aa(32.0f, 32.0f, 21.0f, irr::video::SColor(95, 250, 196, 56));
        cv.ink_tri(10.0f, 22.0f, 24.0f, 34.0f, 16.0f, 44.0f, color_f(0.95f, 0.86f, 0.62f), 1.6f);
        cv.ink_tri(54.0f, 22.0f, 40.0f, 34.0f, 48.0f, 44.0f, color_f(0.95f, 0.86f, 0.62f), 1.6f);
        cv.ink_tri(16.0f, 14.0f, 28.0f, 30.0f, 12.0f, 26.0f, color_f(0.98f, 0.78f, 0.28f), 1.6f);
        cv.ink_tri(48.0f, 14.0f, 36.0f, 30.0f, 52.0f, 26.0f, color_f(0.98f, 0.78f, 0.28f), 1.6f);
        cv.ink_circle(32.0f, 31.0f, 12.5f, color_f(0.68f, 0.42f, 0.14f), 1.8f);
        cv.ink_circle(32.0f, 32.0f, 9.0f, color_f(0.96f, 0.78f, 0.34f), 1.6f);
        cv.fill_circle_aa(28.5f, 30.5f, 1.8f, color_f(0.18f, 0.12f, 0.06f));
        cv.fill_circle_aa(35.5f, 30.5f, 1.8f, color_f(0.18f, 0.12f, 0.06f));
        cv.ink_tri(30.0f, 34.5f, 34.0f, 34.5f, 32.0f, 37.5f, color_f(0.35f, 0.18f, 0.10f), 1.0f);
    } else {
        cv.ink_circle(32.0f, 32.0f, 14.0f, accent, 2.2f);
    }

    irr::video::ITexture* tex = cv.upload(m_driver, key);
    m_tex_cache[key] = tex;
    return tex;
}

irr::video::ITexture* GameHUD::get_talent_icon(const std::string& talent_id, irr::video::SColor branch_col) {
    const std::string key = "talent_v2_" + talent_id;
    auto it = m_tex_cache.find(key);
    if (it != m_tex_cache.end()) return it->second;

    if (irr::video::ITexture* custom = get_skin_texture("talent_icon_" + talent_id)) {
        m_tex_cache[key] = custom;
        return custom;
    }
    const std::string asset_path = "assets/ui/talents/" + talent_id + ".png";
    if (irr::video::ITexture* authored = m_driver ? m_driver->getTexture(asset_path.c_str()) : nullptr) {
        m_tex_cache[key] = authored;
        return authored;
    }

    CartoonCanvas cv(64, 64);
    cv.draw_cartoon_bg(branch_col, 0.06f, 0.09f, 0.16f);

    if (talent_id == "minion_ranks") {
        // Skeletal warrior helmet + crossed bone blades
        cv.ink_capsule(14.0f, 48.0f, 50.0f, 16.0f, 2.5f, color_f(0.84f, 0.90f, 0.94f), 1.8f);
        cv.ink_capsule(50.0f, 48.0f, 14.0f, 16.0f, 2.5f, color_f(0.84f, 0.90f, 0.94f), 1.8f);
        cv.ink_circle(32.0f, 30.0f, 11.5f, color_f(0.88f, 0.92f, 0.96f), 2.2f);
        cv.ink_rounded_rect(24.0f, 37.0f, 16.0f, 8.0f, 3.0f, color_f(0.76f, 0.82f, 0.88f), 1.8f);
        cv.fill_circle_aa(27.5f, 29.0f, 2.6f, branch_col);
        cv.fill_circle_aa(36.5f, 29.0f, 2.6f, branch_col);
    } else if (talent_id == "tank_ranks") {
        // Heavy riveted tower shield + rune
        cv.ink_rounded_rect(17.0f, 13.0f, 30.0f, 28.0f, 6.0f, color_f(0.32f, 0.44f, 0.58f), 2.2f);
        cv.ink_tri(17.0f, 37.0f, 47.0f, 37.0f, 32.0f, 53.0f, color_f(0.24f, 0.34f, 0.46f), 2.2f);
        cv.ink_capsule(32.0f, 19.0f, 32.0f, 43.0f, 2.4f, color_f(0.24f, 0.84f, 0.98f), 1.4f);
        cv.ink_capsule(22.0f, 28.0f, 42.0f, 28.0f, 2.4f, color_f(0.92f, 0.96f, 1.0f), 1.4f);
    } else if (talent_id == "crossbow_ranks") {
        // Heavy repeating crossbow + emerald bolt
        cv.ink_capsule(14.0f, 45.0f, 46.0f, 19.0f, 3.0f, color_f(0.54f, 0.36f, 0.20f), 2.0f);
        cv.ink_capsule(21.0f, 14.0f, 49.0f, 44.0f, 2.5f, branch_col, 1.8f);
        cv.ink_tri(43.0f, 22.0f, 52.0f, 15.0f, 48.0f, 26.0f, color_f(0.42f, 0.98f, 0.68f), 1.6f);
    } else if (talent_id == "mage_ranks") {
        // Necro wizard hat + arcane frost orb
        cv.ink_tri(28.0f, 12.0f, 13.0f, 40.0f, 43.0f, 40.0f, color_f(0.32f, 0.18f, 0.46f), 2.2f);
        cv.ink_capsule(11.0f, 40.0f, 45.0f, 40.0f, 3.0f, color_f(0.46f, 0.26f, 0.62f), 1.8f);
        cv.ink_circle(47.0f, 24.0f, 7.5f, color_f(0.75f, 0.54f, 1.0f), 2.0f);
        cv.fill_circle_aa(45.5f, 22.0f, 2.8f, color_f(0.96f, 0.92f, 1.0f));
    } else if (talent_id == "unholy_might") {
        // Heavy spiked war-axe + glowing edge
        cv.ink_capsule(18.0f, 50.0f, 44.0f, 14.0f, 3.0f, color_f(0.50f, 0.32f, 0.18f), 2.0f);
        cv.ink_tri(26.0f, 24.0f, 48.0f, 14.0f, 46.0f, 38.0f, color_f(0.72f, 0.80f, 0.88f), 2.2f);
        cv.ink_tri(22.0f, 20.0f, 38.0f, 13.0f, 32.0f, 30.0f, branch_col, 1.6f);
    } else if (talent_id == "skeletal_swiftness") {
        // Winged boot + speed streaks
        cv.ink_rounded_rect(18.0f, 18.0f, 16.0f, 22.0f, 4.0f, color_f(0.38f, 0.44f, 0.56f), 2.0f);
        cv.ink_rounded_rect(18.0f, 36.0f, 28.0f, 11.0f, 4.5f, color_f(0.32f, 0.36f, 0.48f), 2.0f);
        cv.ink_tri(34.0f, 28.0f, 50.0f, 16.0f, 46.0f, 32.0f, branch_col, 1.8f);
        cv.fill_capsule_aa(12.0f, 24.0f, 20.0f, 24.0f, 1.6f, color_f(0.68f, 0.98f, 0.92f));
        cv.fill_capsule_aa(10.0f, 32.0f, 19.0f, 32.0f, 1.6f, color_f(0.68f, 0.98f, 0.92f));
    } else if (talent_id == "curse_weakness") {
        // Cursed Hex Eye breaking a blade (distinct from skulls!)
        cv.fill_ring_aa(32.0f, 32.0f, 18.0f, 2.2f, color_f(0.76f, 0.34f, 0.98f));
        cv.ink_circle(32.0f, 32.0f, 12.0f, color_f(0.60f, 0.96f, 0.30f), 2.2f);
        cv.fill_capsule_aa(32.0f, 23.0f, 32.0f, 41.0f, 2.4f, irr::video::SColor(255, 16, 14, 28));
        cv.ink_capsule(16.0f, 48.0f, 48.0f, 16.0f, 2.0f, color_f(0.94f, 0.32f, 0.96f), 1.4f);
    } else if (talent_id == "grave_resilience") {
        // Runic tombstone ward with emerald aura
        cv.fill_ring_aa(32.0f, 34.0f, 19.0f, 2.2f, branch_col);
        cv.ink_rounded_rect(20.0f, 16.0f, 24.0f, 33.0f, 11.0f, color_f(0.36f, 0.44f, 0.52f), 2.2f);
        cv.ink_capsule(32.0f, 24.0f, 32.0f, 42.0f, 2.2f, color_f(0.34f, 0.96f, 0.58f), 1.2f);
        cv.ink_capsule(25.0f, 31.0f, 39.0f, 31.0f, 2.2f, color_f(0.34f, 0.96f, 0.58f), 1.2f);
    } else if (talent_id == "cavalry_ranks") {
        // Mounted cavalry lance + blue pennant + bone skull crest
        cv.ink_circle(22.0f, 34.0f, 10.5f, color_f(0.86f, 0.90f, 0.94f), 2.0f);
        cv.ink_tri(15.0f, 26.0f, 20.0f, 15.0f, 26.0f, 26.0f, color_f(0.76f, 0.82f, 0.88f), 1.6f);
        cv.fill_circle_aa(25.0f, 32.0f, 2.4f, color_f(0.28f, 0.88f, 1.0f));
        cv.ink_capsule(14.0f, 50.0f, 52.0f, 12.0f, 2.6f, color_f(0.88f, 0.92f, 0.98f), 1.8f);
        cv.ink_circle(23.0f, 41.0f, 5.2f, color_f(0.84f, 0.64f, 0.28f), 1.6f);
        cv.ink_tri(38.0f, 24.0f, 51.0f, 28.0f, 42.0f, 35.0f, branch_col, 1.4f);
    } else if (talent_id == "legion") {
        // Crowned battle banner + triple halberd arc
        cv.ink_rounded_rect(18.0f, 20.0f, 28.0f, 30.0f, 5.0f, color_f(0.14f, 0.44f, 0.40f), 2.2f);
        cv.ink_tri(18.0f, 22.0f, 22.0f, 11.0f, 27.0f, 22.0f, color_f(0.96f, 0.78f, 0.24f), 1.8f);
        cv.ink_tri(27.0f, 22.0f, 32.0f, 9.0f,  37.0f, 22.0f, color_f(0.96f, 0.78f, 0.24f), 1.8f);
        cv.ink_tri(37.0f, 22.0f, 42.0f, 11.0f, 46.0f, 22.0f, color_f(0.96f, 0.78f, 0.24f), 1.8f);
        cv.ink_star(32.0f, 35.0f, 9.5f, 4.2f, 4, 0.0f, branch_col, 1.6f);
    } else if (talent_id == "skull_mastery") {
        // Blazing arcane blue skull orb
        cv.fill_circle_aa(32.0f, 30.0f, 17.5f, irr::video::SColor(100, 42, 188, 255));
        cv.ink_circle(32.0f, 31.0f, 12.0f, color_f(0.24f, 0.80f, 1.0f), 2.2f);
        cv.fill_circle_aa(28.0f, 29.0f, 2.8f, color_f(0.06f, 0.20f, 0.42f));
        cv.fill_circle_aa(36.0f, 29.0f, 2.8f, color_f(0.06f, 0.20f, 0.42f));
        cv.fill_ring_aa(32.0f, 18.0f, 7.0f, 1.8f, color_f(0.96f, 0.82f, 0.32f));
    } else if (talent_id == "mana_well") {
        // Overflowing sapphire mana chalice
        cv.ink_tri(18.0f, 18.0f, 46.0f, 18.0f, 32.0f, 40.0f, color_f(0.24f, 0.62f, 0.98f), 2.2f);
        cv.ink_rounded_rect(28.0f, 38.0f, 8.0f, 11.0f, 2.0f, color_f(0.88f, 0.70f, 0.28f), 1.8f);
        cv.ink_rounded_rect(21.0f, 47.0f, 22.0f, 5.0f, 2.0f, color_f(0.88f, 0.70f, 0.28f), 1.8f);
        cv.fill_circle_aa(32.0f, 17.0f, 6.0f, color_f(0.68f, 0.94f, 1.0f));
    } else if (talent_id == "dark_crit") {
        // Jagged diamond crit starburst
        cv.ink_star(32.0f, 32.0f, 20.0f, 7.5f, 4, 0.78f, color_f(0.24f, 0.82f, 1.0f), 2.0f);
        cv.ink_star(32.0f, 32.0f, 12.0f, 5.0f, 4, 0.0f, color_f(0.94f, 0.98f, 1.0f), 1.6f);
    } else if (talent_id == "bone_nova_power") {
        // Bone crystal ring explosion
        cv.ink_star(32.0f, 32.0f, 21.0f, 9.5f, 8, 0.2f, color_f(0.58f, 0.62f, 0.99f), 2.0f);
        cv.ink_circle(32.0f, 32.0f, 7.5f, color_f(0.90f, 0.94f, 1.0f), 1.8f);
    } else if (talent_id == "arcane_imbue") {
        // Glowing runed staff crest
        cv.ink_capsule(14.0f, 50.0f, 44.0f, 20.0f, 3.0f, color_f(0.58f, 0.36f, 0.20f), 2.0f);
        cv.fill_ring_aa(44.0f, 20.0f, 11.0f, 2.2f, color_f(0.32f, 0.88f, 1.0f));
        cv.ink_circle(44.0f, 20.0f, 6.5f, color_f(0.86f, 0.98f, 1.0f), 1.8f);
    } else if (talent_id == "mana_efficiency") {
        // Glowing cyan hourglass
        cv.ink_tri(18.0f, 15.0f, 46.0f, 15.0f, 32.0f, 32.0f, color_f(0.24f, 0.78f, 0.98f), 2.0f);
        cv.ink_tri(32.0f, 32.0f, 18.0f, 49.0f, 46.0f, 49.0f, color_f(0.24f, 0.78f, 0.98f), 2.0f);
        cv.ink_rounded_rect(16.0f, 12.0f, 32.0f, 5.0f, 2.0f, color_f(0.90f, 0.72f, 0.28f), 1.8f);
        cv.ink_rounded_rect(16.0f, 47.0f, 32.0f, 5.0f, 2.0f, color_f(0.90f, 0.72f, 0.28f), 1.8f);
    } else if (talent_id == "corpse_explosion") {
        // Magma crimson AoE detonation
        cv.ink_star(32.0f, 32.0f, 21.0f, 9.5f, 7, 0.1f, color_f(0.98f, 0.56f, 0.16f), 2.0f);
        cv.ink_circle(32.0f, 32.0f, 10.0f, color_f(0.96f, 0.30f, 0.24f), 1.8f);
        cv.fill_circle_aa(32.0f, 31.0f, 4.5f, color_f(1.0f, 0.92f, 0.66f));
    } else if (talent_id == "soul_conduit") {
        // Twin swirling soul wisps feeding a bright prism
        cv.fill_ring_aa(32.0f, 32.0f, 16.5f, 2.4f, color_f(0.32f, 0.88f, 1.0f));
        cv.ink_circle(19.0f, 24.0f, 5.5f, color_f(0.56f, 0.96f, 1.0f), 1.6f);
        cv.ink_circle(45.0f, 40.0f, 5.5f, color_f(0.56f, 0.96f, 1.0f), 1.6f);
        cv.ink_star(32.0f, 32.0f, 10.0f, 4.5f, 4, 0.0f, color_f(0.94f, 0.98f, 1.0f), 1.8f);
    } else if (talent_id == "frost_nova_skull") {
        // Giant 6-point frozen ice snowflake crystal
        cv.ink_star(32.0f, 32.0f, 21.0f, 7.5f, 6, 0.0f, color_f(0.34f, 0.88f, 1.0f), 2.0f);
        cv.ink_circle(32.0f, 32.0f, 7.0f, color_f(0.88f, 0.98f, 1.0f), 1.6f);
    } else if (talent_id == "bone_armor") {
        // Ribcage bone chestplate over crimson core
        cv.ink_rounded_rect(17.0f, 16.0f, 30.0f, 32.0f, 7.0f, color_f(0.46f, 0.14f, 0.20f), 2.2f);
        cv.ink_capsule(32.0f, 18.0f, 32.0f, 46.0f, 2.5f, color_f(0.90f, 0.92f, 0.95f), 1.4f);
        for (float ry : {23.0f, 31.0f, 39.0f}) {
            cv.ink_capsule(20.0f, ry, 44.0f, ry, 2.2f, color_f(0.92f, 0.94f, 0.96f), 1.2f);
        }
    } else if (talent_id == "bone_shield") {
        // Triple bone barrier shield
        cv.ink_circle(32.0f, 32.0f, 17.5f, color_f(0.44f, 0.50f, 0.62f), 2.4f);
        cv.fill_circle_aa(32.0f, 32.0f, 12.0f, color_f(0.20f, 0.12f, 0.18f));
        cv.ink_rounded_rect(21.0f, 24.0f, 22.0f, 5.0f, 2.5f, color_f(0.92f, 0.95f, 0.98f), 1.5f);
        cv.ink_rounded_rect(21.0f, 34.0f, 22.0f, 5.0f, 2.5f, color_f(0.92f, 0.95f, 0.98f), 1.5f);
        cv.ink_circle(32.0f, 31.5f, 4.5f, branch_col, 1.6f);
    } else if (talent_id == "soul_harvest") {
        // Curved reaper scythe + glowing soul orb
        cv.ink_capsule(18.0f, 50.0f, 44.0f, 16.0f, 2.8f, color_f(0.54f, 0.36f, 0.22f), 2.0f);
        cv.ink_tri(18.0f, 16.0f, 48.0f, 14.0f, 32.0f, 28.0f, color_f(0.76f, 0.86f, 0.94f), 2.0f);
        cv.ink_circle(24.0f, 38.0f, 7.0f, color_f(0.32f, 0.94f, 0.64f), 1.8f);
    } else if (talent_id == "heal_mastery") {
        // Emerald-crimson life heart + rune plus
        cv.ink_circle(24.0f, 26.0f, 10.0f, color_f(0.28f, 0.90f, 0.52f), 2.0f);
        cv.ink_circle(40.0f, 26.0f, 10.0f, color_f(0.28f, 0.90f, 0.52f), 2.0f);
        cv.ink_tri(14.5f, 30.0f, 49.5f, 30.0f, 32.0f, 49.0f, color_f(0.28f, 0.90f, 0.52f), 2.0f);
        cv.fill_capsule_aa(32.0f, 25.0f, 32.0f, 39.0f, 2.2f, color_f(0.94f, 1.0f, 0.94f));
        cv.fill_capsule_aa(25.0f, 32.0f, 39.0f, 32.0f, 2.2f, color_f(0.94f, 1.0f, 0.94f));
    } else if (talent_id == "death_grip") {
        // Spectral frost-crimson claw + chains
        cv.ink_capsule(12.0f, 42.0f, 28.0f, 32.0f, 2.6f, color_f(0.42f, 0.82f, 0.98f), 1.8f);
        cv.ink_rounded_rect(28.0f, 23.0f, 18.0f, 18.0f, 5.0f, color_f(0.30f, 0.56f, 0.82f), 2.0f);
        cv.ink_capsule(33.0f, 24.0f, 37.0f, 14.0f, 2.4f, color_f(0.48f, 0.86f, 1.0f), 1.6f);
        cv.ink_capsule(41.0f, 24.0f, 46.0f, 15.0f, 2.4f, color_f(0.48f, 0.86f, 1.0f), 1.6f);
    } else if (talent_id == "crimson_fortitude") {
        // Ruby core ringed by spikes
        cv.ink_star(32.0f, 32.0f, 20.0f, 10.0f, 6, 0.25f, color_f(0.84f, 0.86f, 0.90f), 1.8f);
        cv.ink_circle(32.0f, 32.0f, 10.5f, color_f(0.92f, 0.20f, 0.28f), 2.0f);
        cv.fill_circle_aa(29.0f, 29.0f, 3.6f, color_f(1.0f, 0.72f, 0.74f));
    } else if (talent_id == "minion_vampirism") {
        // Crimson wings + ruby blood drop
        cv.ink_tri(32.0f, 34.0f, 11.0f, 17.0f, 15.0f, 40.0f, color_f(0.68f, 0.14f, 0.22f), 2.0f);
        cv.ink_tri(32.0f, 34.0f, 53.0f, 17.0f, 49.0f, 40.0f, color_f(0.68f, 0.14f, 0.22f), 2.0f);
        cv.ink_circle(32.0f, 38.0f, 8.5f, color_f(0.94f, 0.20f, 0.30f), 2.0f);
        cv.ink_tri(24.0f, 36.0f, 32.0f, 18.0f, 40.0f, 36.0f, color_f(0.94f, 0.20f, 0.30f), 1.8f);
    } else if (talent_id == "blood_frenzy") {
        // Triple berserk claw slashes
        cv.ink_capsule(14.0f, 46.0f, 34.0f, 16.0f, 2.8f, color_f(0.98f, 0.28f, 0.34f), 1.8f);
        cv.ink_capsule(24.0f, 49.0f, 44.0f, 19.0f, 2.8f, color_f(0.98f, 0.42f, 0.36f), 1.8f);
        cv.ink_capsule(34.0f, 50.0f, 52.0f, 24.0f, 2.8f, color_f(0.98f, 0.28f, 0.34f), 1.8f);
    } else if (talent_id == "dark_pact") {
        // Horned Archlich crown over ruby seal
        cv.ink_circle(32.0f, 36.0f, 12.5f, color_f(0.84f, 0.16f, 0.28f), 2.2f);
        cv.ink_tri(16.0f, 28.0f, 20.0f, 12.0f, 28.0f, 25.0f, color_f(0.92f, 0.72f, 0.28f), 2.0f);
        cv.ink_tri(27.0f, 25.0f, 32.0f, 10.0f, 37.0f, 25.0f, color_f(0.98f, 0.82f, 0.34f), 2.0f);
        cv.ink_tri(36.0f, 25.0f, 44.0f, 12.0f, 48.0f, 28.0f, color_f(0.92f, 0.72f, 0.28f), 2.0f);
        cv.fill_circle_aa(32.0f, 36.0f, 5.2f, color_f(1.0f, 0.76f, 0.76f));
    } else {
        cv.ink_star(32.0f, 32.0f, 15.0f, 6.5f, 5, 0.0f, branch_col, 2.0f);
    }

    irr::video::ITexture* tex = cv.upload(m_driver, key);
    m_tex_cache[key] = tex;
    return tex;
}

irr::video::ITexture* GameHUD::load_fitted_skin(const std::string& id, const std::string& path) {
    irr::video::IImage* source = m_driver->createImageFromFile(path.c_str());
    if (!source) return nullptr;
    const irr::core::dimension2du size = source->getDimension();
    irr::video::IImage* image = m_driver->createImage(irr::video::ECF_A8R8G8B8, size);
    if (!image) { source->drop(); return nullptr; }
    source->copyTo(image);
    source->drop();

    const int w = static_cast<int>(size.Width), h = static_cast<int>(size.Height);
    irr::u32* px = static_cast<irr::u32*>(image->lock());
    if (!px || w < 8 || h < 8) { image->unlock(); image->drop(); return nullptr; }
    const std::vector<irr::u32> original(px, px + static_cast<size_t>(w) * h);

    const auto visible = [](irr::u32 p) { return (p >> 24) > 40u; };
    const auto similar = [](irr::u32 a, irr::u32 b) {
        for (int shift = 0; shift <= 16; shift += 8) {
            if (std::abs(static_cast<int>((a >> shift) & 255u) - static_cast<int>((b >> shift) & 255u)) > 14) return false;
        }
        return true;
    };
    // Clear one flat area (margins around the frame, or the hole of a round frame).
    const auto flood = [&](std::vector<int> stack, irr::u32 color) {
        while (!stack.empty()) {
            const int i = stack.back();
            stack.pop_back();
            if (!visible(px[i]) || !similar(px[i], color)) continue;
            px[i] = 0u;
            const int x = i % w, y = i / w;
            if (x > 0) stack.push_back(i - 1);
            if (x + 1 < w) stack.push_back(i + 1);
            if (y > 0) stack.push_back(i - w);
            if (y + 1 < h) stack.push_back(i + w);
        }
    };
    const irr::u32 corner = px[0];
    if (visible(corner) && similar(corner, px[w - 1]) && similar(corner, px[(h - 1) * w]) && similar(corner, px[h * w - 1])) {
        std::vector<int> edge;
        for (int x = 0; x < w; ++x) { edge.push_back(x); edge.push_back((h - 1) * w + x); }
        for (int y = 0; y < h; ++y) { edge.push_back(y * w); edge.push_back(y * w + w - 1); }
        flood(std::move(edge), corner);
    }
    if (id == "bezel") {
        const int center = (h / 2) * w + w / 2;
        flood({center}, px[center]);
    }

    std::vector<int> left(h, w), right(h, -1);
    int x0 = w, x1 = -1, y0 = h, y1 = -1;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            if (!visible(px[y * w + x])) continue;
            left[y] = std::min(left[y], x);
            right[y] = x;
        }
        if (right[y] < 0) continue;
        x0 = std::min(x0, left[y]);
        x1 = std::max(x1, right[y]);
        y0 = std::min(y0, y);
        y1 = y;
    }
    // A plain one-colour picture must not be wiped out: keep it as it was.
    if (x1 - x0 < w / 3 || y1 - y0 < h / 3) {
        std::copy(original.begin(), original.end(), px);
        x0 = 0; y0 = 0; x1 = w - 1; y1 = h - 1;
    } else if (id != "bezel") {
        // The frame starts at the first row that reaches both sides; skulls and wings
        // sticking out above it stay outside the panel.
        const int tolerance = (x1 - x0) * 3 / 100;
        const auto full = [&](int y) { return left[y] <= x0 + tolerance && right[y] >= x1 - tolerance; };
        int top = y0, bottom = y1;
        while (top < y1 && !full(top)) ++top;
        while (bottom > top && !full(bottom)) --bottom;
        if (bottom - top > (y1 - y0) / 2) { y0 = top; y1 = bottom; }
    }
    image->unlock();

    const bool prev_mips = m_driver->getTextureCreationFlag(irr::video::ETCF_CREATE_MIP_MAPS);
    m_driver->setTextureCreationFlag(irr::video::ETCF_CREATE_MIP_MAPS, false);
    irr::video::ITexture* texture = m_driver->addTexture(("fitted_" + id).c_str(), image);
    m_driver->setTextureCreationFlag(irr::video::ETCF_CREATE_MIP_MAPS, prev_mips);
    image->drop();
    if (texture) m_skin_frames[id] = irr::core::recti(x0, y0, x1 + 1, y1 + 1);
    return texture;
}

irr::video::ITexture* GameHUD::get_skin_texture(const std::string& name) {
    const std::string key = "skin_" + name;
    auto it = m_tex_cache.find(key);
    if (it != m_tex_cache.end()) return it->second;
    irr::video::ITexture* tex = nullptr;
    std::string path = "assets/ui/skin/" + name + ".png";
    const auto custom = m_theme_files.find(name);
    const bool use_custom = custom != m_theme_files.end() && name != "panel";
    if (use_custom) path = custom->second;
    const bool fitted = use_custom && (name.rfind("hud_", 0) == 0 || name == "bezel" ||
                                       name == "window" || name.rfind("talents_window_", 0) == 0);
    if (m_driver && fitted && m_device->getFileSystem()->existFile(path.c_str())) {
        tex = load_fitted_skin(name, path);
    } else if (m_driver && m_device->getFileSystem()->existFile(path.c_str())) {
        const bool prev_mips = m_driver->getTextureCreationFlag(irr::video::ETCF_CREATE_MIP_MAPS);
        m_driver->setTextureCreationFlag(irr::video::ETCF_CREATE_MIP_MAPS, false);
        tex = m_driver->getTexture(path.c_str());
        m_driver->setTextureCreationFlag(irr::video::ETCF_CREATE_MIP_MAPS, prev_mips);
    }
    m_tex_cache[key] = tex;
    return tex;
}

bool GameHUD::draw_hud_skin(const std::string& id, const irr::core::recti& r) {
    if (!m_driver || m_theme_files.find(id) == m_theme_files.end()) return false;
    irr::video::ITexture* tex = get_skin_texture(id);
    if (!tex) return false;
    const irr::core::dimension2du size = tex->getOriginalSize();
    // Stretch so that the frame corners land exactly on the panel corners;
    // whatever sticks out of the frame is drawn outside the panel.
    struct Fade {
        float& opacity; float old;
        ~Fade() { opacity = old; }
    } fade{m_canvas.opacity, m_canvas.opacity};
    if (m_canvas.active) m_canvas.opacity = m_bg_opacity;
    irr::core::recti area = r;
    const auto pad = [&area](int left, int top, int right, int bottom) {
        area.UpperLeftCorner.X -= left;
        area.UpperLeftCorner.Y -= top;
        area.LowerRightCorner.X += right;
        area.LowerRightCorner.Y += bottom;
    };
    if (id == "hud_hotbar") pad(16, 14, 16, 4);
    else if (id == "hud_commands") pad(8, 10, 8, 2);
    else if (id == "hud_menu") pad(10, 8, 8, 6);
    else if (id == "hud_gold") pad(8, 4, 8, 4);
    else if (id == "window" || id == "hud_inventory" || id.rfind("talents_window_", 0) == 0) pad(12, 14, 12, 12);
    irr::core::recti dest = area;
    const auto frame = m_skin_frames.find(id);
    if (frame != m_skin_frames.end() && frame->second.getWidth() > 0 && frame->second.getHeight() > 0) {
        const float sx = static_cast<float>(area.getWidth()) / static_cast<float>(frame->second.getWidth());
        const float sy = static_cast<float>(area.getHeight()) / static_cast<float>(frame->second.getHeight());
        const int left = area.UpperLeftCorner.X - static_cast<int>(std::lround(frame->second.UpperLeftCorner.X * sx));
        const int top = area.UpperLeftCorner.Y - static_cast<int>(std::lround(frame->second.UpperLeftCorner.Y * sy));
        dest = irr::core::recti(left, top, left + static_cast<int>(std::lround(size.Width * sx)),
                                top + static_cast<int>(std::lround(size.Height * sy)));
    }
    m_canvas.draw2DImage(tex, dest, irr::core::recti(0, 0, static_cast<int>(size.Width), static_cast<int>(size.Height)),
                          nullptr, nullptr, true);
    return true;
}

irr::video::ITexture* GameHUD::get_theme_preview_texture(const std::string& id) {
    if (id == "world_map") {
        irr::video::ITexture* custom = get_skin_texture(id);
        return custom ? custom : (m_world_atlas_hi.tex ? m_world_atlas_hi.tex : m_world_atlas_lo.tex);
    }
    if (id == "talent_army" || id == "talent_magic" || id == "talent_blood") {
        irr::video::ITexture* custom = get_skin_texture(id);
        return custom ? custom : get_talent_backdrop_texture();
    }
    if (id.rfind("talents_window_", 0) == 0) {
        irr::video::ITexture* custom = get_skin_texture(id);
        return custom ? custom : get_skin_texture("window");
    }
    if (id.rfind("talent_icon_", 0) == 0) return get_talent_icon(id.substr(12), color_f(0.24f, 0.76f, 0.98f));
    if (id.rfind("ic_", 0) == 0) return get_ability_icon(id.substr(3), color_f(0.24f, 0.76f, 0.98f));
    if (id.rfind("item_", 0) == 0) return get_item_icon(id.substr(5), color_f(0.24f, 0.76f, 0.98f));
    return get_skin_texture(id);
}

void GameHUD::save_display_settings() const {
#ifdef _WIN32
    if (!m_driver) return;
    const auto& exposed = m_driver->getExposedVideoData();
    HWND hwnd = reinterpret_cast<HWND>(
        m_driver->getDriverType() == irr::video::EDT_OPENGL ? exposed.OpenGLWin32.HWnd : exposed.D3D9.HWnd);
    if (!hwnd || !IsWindow(hwnd) || IsIconic(hwnd)) return;
    RECT rc{};
    if (!GetClientRect(hwnd, &rc)) return;
    const int mode = m_fullscreen ? 1 : (IsZoomed(hwnd) ? 2 : 0);
    const int w = static_cast<int>(rc.right - rc.left);
    const int h = static_cast<int>(rc.bottom - rc.top);
    if (w < 800 || h < 600) return;
    std::ofstream out("display_settings.ini", std::ios::trunc);
    if (out) out << mode << " " << w << " " << h << "\n";
#endif
}

void GameHUD::restore_display_settings() {
#ifdef _WIN32
    std::ifstream in("display_settings.ini");
    int mode = 0, w = 0, h = 0;
    if (!(in >> mode >> w >> h) || !m_driver) return;
    // Развёрнутое окно: сначала обычный размер, затем разворачиваем.
    apply_display_mode(mode == 2 ? 1280 : w, mode == 2 ? 720 : h, mode == 1, mode == 1);
    if (mode == 2) {
        const auto& exposed = m_driver->getExposedVideoData();
        HWND hwnd = reinterpret_cast<HWND>(
            m_driver->getDriverType() == irr::video::EDT_OPENGL ? exposed.OpenGLWin32.HWnd : exposed.D3D9.HWnd);
        if (hwnd) ShowWindow(hwnd, SW_MAXIMIZE);
    }
    m_toast_text.clear();
    m_toast_timer = 0.0f;
#endif
}

void GameHUD::load_theme_settings() {
    load_layout_settings();
    std::ifstream in("theme_settings.ini");
    std::string key;
    while (in >> key) {
        if (key == "map_resolution") {
            in >> m_world_map_resolution;
            if (m_world_map_resolution != 512 && m_world_map_resolution != 1024 &&
                m_world_map_resolution != 2048 && m_world_map_resolution != 4096) m_world_map_resolution = 1024;
        } else if (key == "map_zoom_max") {
            in >> m_world_map_zoom_max;
            m_world_map_zoom_max = clampf(m_world_map_zoom_max, 12.0f, 64.0f);
        } else if (key == "map_zoom") {
            in >> m_world_map_zoom;
            m_world_map_zoom = clampf(m_world_map_zoom, 0.55f, m_world_map_zoom_max);
        } else if (key == "selected") {
            in >> m_theme_selected_index;
        } else if (key == "skin") {
            std::string id, path;
            in >> id >> std::quoted(path);
            if (!id.empty() && !path.empty() && std::filesystem::exists(path)) m_theme_files[id] = path;
        }
    }
}

void GameHUD::save_theme_settings() const {
    std::ofstream out("theme_settings.ini", std::ios::trunc);
    if (!out) return;
    out << "map_resolution " << m_world_map_resolution << "\n";
    out << "map_zoom_max " << m_world_map_zoom_max << "\n";
    out << "map_zoom " << m_world_map_zoom << "\n";
    out << "selected " << m_theme_selected_index << "\n";
    for (const auto& entry : m_theme_files) out << "skin " << entry.first << " " << std::quoted(entry.second) << "\n";
}

void GameHUD::invalidate_theme_texture(const std::string& id) {
    std::vector<std::string> keys = {"skin_" + id};
    if (id.rfind("ic_", 0) == 0) keys.push_back("ability_v2_" + id.substr(3));
    if (id.rfind("talent_icon_", 0) == 0) keys.push_back("talent_v2_" + id.substr(12));
    irr::video::ITexture* old = nullptr;
    for (const auto& key : keys) {
        auto it = m_tex_cache.find(key);
        if (it == m_tex_cache.end()) continue;
        if (!old) old = it->second;
        m_tex_cache.erase(it);
    }
    if (id.rfind("item_", 0) == 0) {
        const std::string prefix = "item_v2_" + id.substr(5) + "_";
        for (auto it = m_tex_cache.begin(); it != m_tex_cache.end();) {
            if (it->first.rfind(prefix, 0) == 0) {
                if (!old) old = it->second;
                it = m_tex_cache.erase(it);
            } else ++it;
        }
    }
    if (old && m_driver) m_driver->removeTexture(old);
}

void GameHUD::rebuild_world_map_atlas(int resolution) {
    if (!m_driver) return;
    if (resolution != 512 && resolution != 1024 && resolution != 2048 && resolution != 4096) {
        resolution = 1024;
    }
    m_world_map_resolution = resolution;
    // Keep existing m_world_atlas_hi.tex visible while baking the new resolution progressively.
    const size_t total = static_cast<size_t>(resolution) * static_cast<size_t>(resolution);
    try {
        m_world_atlas_hi.pending_pixels.assign(total, 0xFF0A2438u);
    } catch (const std::bad_alloc&) {
        m_world_atlas_hi.pending_pixels.clear();
        m_world_atlas_hi.pending_pixels.shrink_to_fit();
        m_world_map_resolution = m_world_atlas_hi.size > 0 ? m_world_atlas_hi.size : 1024;
        m_toast_text = "Недостаточно памяти для карты " + std::to_string(resolution) + " px";
        m_toast_timer = 3.2f;
        return;
    }
    m_world_atlas_hi.next_cx = 0.0f;
    m_world_atlas_hi.next_cz = 0.0f;
    m_world_atlas_hi.next_half = 6200.0f;
    m_world_atlas_hi.next_size = resolution;
    m_world_atlas_hi.row = 0;
}

void GameHUD::import_theme_file(const std::string& id) {
#ifdef _WIN32
    wchar_t file_name[MAX_PATH * 4] = {};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = GetForegroundWindow();
    ofn.lpstrFilter = L"Изображения (*.png;*.jpg;*.jpeg;*.bmp)\0*.png;*.jpg;*.jpeg;*.bmp\0Все файлы (*.*)\0*.*\0";
    ofn.lpstrFile = file_name;
    ofn.nMaxFile = static_cast<DWORD>(sizeof(file_name) / sizeof(file_name[0]));
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return;
    const std::filesystem::path source(file_name);
    std::string ext = source.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (ext != ".png" && ext != ".jpg" && ext != ".jpeg" && ext != ".bmp") {
        m_toast_text = "Формат изображения не поддерживается";
        m_toast_timer = 2.6f;
        return;
    }
    std::error_code ec;
    std::filesystem::create_directories("user_theme", ec);
    const std::string destination = "user_theme/" + id + ext;
    std::filesystem::copy_file(source, destination, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) {
        m_toast_text = "Не удалось импортировать изображение";
        m_toast_timer = 2.6f;
        return;
    }
    auto old = m_theme_files.find(id);
    if (old != m_theme_files.end() && old->second != destination) std::filesystem::remove(old->second, ec);
    m_theme_files[id] = destination;
    invalidate_theme_texture(id);
    save_theme_settings();
    m_toast_text = "Изображение темы импортировано";
    m_toast_timer = 2.6f;
#else
    (void)id;
    m_toast_text = "Импорт изображений доступен в Windows-сборке";
    m_toast_timer = 2.6f;
#endif
}

void GameHUD::export_theme_file(const std::string& id) {
#ifdef _WIN32
    irr::video::ITexture* texture = get_theme_preview_texture(id);
    if (!texture || !m_driver) {
        m_toast_text = "Нет изображения для экспорта";
        m_toast_timer = 2.6f;
        return;
    }
    wchar_t file_name[MAX_PATH * 4] = {};
    wcscpy_s(file_name, L"theme.png");
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = GetForegroundWindow();
    ofn.lpstrFilter = L"PNG image (*.png)\0*.png\0";
    ofn.lpstrFile = file_name;
    ofn.nMaxFile = static_cast<DWORD>(sizeof(file_name) / sizeof(file_name[0]));
    ofn.lpstrDefExt = L"png";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetSaveFileNameW(&ofn)) return;
    void* pixels = texture->lock();
    if (!pixels) {
        m_toast_text = "Не удалось прочитать текстуру";
        m_toast_timer = 2.6f;
        return;
    }
    irr::video::IImage* image = m_driver->createImageFromData(texture->getColorFormat(), texture->getSize(), pixels, false, false);
    if (!image) {
        texture->unlock();
        m_toast_text = "Не удалось подготовить изображение";
        m_toast_timer = 2.6f;
        return;
    }
    const bool ok = m_driver->writeImageToFile(image, file_name);
    image->drop();
    texture->unlock();
    m_toast_text = ok ? "Изображение экспортировано" : "Не удалось сохранить PNG";
    m_toast_timer = 2.6f;
#else
    (void)id;
    m_toast_text = "Экспорт изображений доступен в Windows-сборке";
    m_toast_timer = 2.6f;
#endif
}

void GameHUD::draw_nine_slice(irr::video::ITexture* tex, const irr::core::recti& r, int slice, irr::u32 alpha) {
    if (!m_driver || !tex) return;
    const irr::core::dimension2du tsz = tex->getOriginalSize();
    const int tw = static_cast<int>(tsz.Width), th = static_cast<int>(tsz.Height);
    const int dx = std::min(slice, r.getWidth() / 2), dy = std::min(slice, r.getHeight() / 2);
    const int sx[4] = {0, slice, tw - slice, tw};
    const int sy[4] = {0, slice, th - slice, th};
    const int px[4] = {r.UpperLeftCorner.X, r.UpperLeftCorner.X + dx, r.LowerRightCorner.X - dx, r.LowerRightCorner.X};
    const int py[4] = {r.UpperLeftCorner.Y, r.UpperLeftCorner.Y + dy, r.LowerRightCorner.Y - dy, r.LowerRightCorner.Y};
    const irr::video::SColor c(alpha, 255, 255, 255);
    const irr::video::SColor cols[4] = {c, c, c, c};
    for (int iy = 0; iy < 3; ++iy) {
        for (int ix = 0; ix < 3; ++ix) {
            if (px[ix + 1] <= px[ix] || py[iy + 1] <= py[iy]) continue;
            m_canvas.draw2DImage(tex, irr::core::recti(px[ix], py[iy], px[ix + 1], py[iy + 1]),
                                  irr::core::recti(sx[ix], sy[iy], sx[ix + 1], sy[iy + 1]), nullptr, cols, true);
        }
    }
}

// Фон большого окна: металлическая рама и черепа по углам.
void GameHUD::draw_window(const irr::core::recti& r, irr::u32 alpha) {
    if (draw_hud_skin("window", r)) {
        m_own_window = true;
        return;
    }
    irr::video::ITexture* frame = get_skin_texture("window");
    if (!frame) {
        draw_panel(r, irr::video::SColor(alpha, 13, 20, 34), color_f(0.76f, 0.60f, 0.24f), 2);
        return;
    }
    draw_nine_slice(frame, r, 16, alpha);
    irr::video::ITexture* corner = get_skin_texture("corner");
    if (!corner) return;
    const int x0 = r.UpperLeftCorner.X, y0 = r.UpperLeftCorner.Y;
    const int x1 = r.LowerRightCorner.X, y1 = r.LowerRightCorner.Y;
    for (const irr::core::position2di& p : {irr::core::position2di(x0, y0), irr::core::position2di(x1, y0),
                                            irr::core::position2di(x0, y1), irr::core::position2di(x1, y1)}) {
        draw_icon(corner, make_rect(p.X - 17, p.Y - 17, 34, 34));
    }
}

// Синяя лента с названием окна.
void GameHUD::draw_title_banner(const irr::core::recti& win, const std::string& title, bool split) {
    int text_w = 260;
    if (m_font_18) text_w = static_cast<int>(m_font_18->getDimension(to_irr_wstr(title).c_str()).Width);
    const int bw = text_w + 100;
    const int cx = (win.UpperLeftCorner.X + win.LowerRightCorner.X) / 2;
    const irr::core::recti r(cx - bw / 2, win.UpperLeftCorner.Y - 8, cx - bw / 2 + bw, win.UpperLeftCorner.Y + 40);
    split = m_canvas.active && m_block_id != "set.window" && m_block_id.size() > 7 && m_block_id.rfind(".window") == m_block_id.size() - 7;
    const std::string prefix = split ? m_block_id.substr(0, m_block_id.size() - 7) : std::string();
    if (split) begin_block(prefix + ".ribbon");
    if (irr::video::ITexture* tex = get_skin_texture("banner")) {
        const irr::video::SColor c(255, 255, 255, 255);
        const irr::video::SColor cols[4] = {c, c, c, c};
        const int cap = 30, src_cap = 40;
        const int y0 = r.UpperLeftCorner.Y, y1 = r.LowerRightCorner.Y;
        const int x0 = r.UpperLeftCorner.X, x1 = r.LowerRightCorner.X;
        m_canvas.draw2DImage(tex, irr::core::recti(x0, y0, x0 + cap, y1), irr::core::recti(0, 0, src_cap, 64), nullptr, cols, true);
        m_canvas.draw2DImage(tex, irr::core::recti(x0 + cap, y0, x1 - cap, y1), irr::core::recti(src_cap, 0, 256 - src_cap, 64), nullptr, cols, true);
        m_canvas.draw2DImage(tex, irr::core::recti(x1 - cap, y0, x1, y1), irr::core::recti(256 - src_cap, 0, 256, 64), nullptr, cols, true);
    } else {
        draw_panel(r, color_f(0.12f, 0.18f, 0.36f), color_f(0.72f, 0.74f, 0.80f), 2);
    }
    if (split) begin_block(prefix + ".title");
    draw_text(m_font_18, split ? label_text(title) : title, r, color_f(0.94f, 0.89f, 0.77f), true, true);
}

void GameHUD::draw_panel(const irr::core::recti& r, irr::video::SColor bg, irr::video::SColor border, int border_w, bool keep_colors) {
    if (!m_driver || r.getWidth() <= 0 || r.getHeight() <= 0) return;
    const int w = r.getWidth();
    const int h = r.getHeight();
    const int x0 = r.UpperLeftCorner.X;
    const int y0 = r.UpperLeftCorner.Y;
    const int x1 = r.LowerRightCorner.X;
    const int y1 = r.LowerRightCorner.Y;

    struct Fade {
        float& opacity; float old;
        ~Fade() { opacity = old; }
    } fade{m_canvas.opacity, m_canvas.opacity};
    const bool slot_shape = w >= 28 && w <= 66 && h >= 28 && h <= 66 && std::abs(w - h) <= 6;
    if (m_canvas.active) m_canvas.opacity = (m_in_button || slot_shape) ? m_button_opacity : m_bg_opacity;

    // Own window picture: do not cover it with big section blocks (the bag grid stays).
    if (m_own_window && !keep_colors && w >= 300 && h >= 150 && r != m_inv_scroll_rect) return;

    // Оформление по утверждённому макету: ячейки и панели из assets/ui/skin.
    if (!keep_colors && w >= 14 && h >= 14 && bg.getAlpha() > 0 && border_w > 0) {
        const bool is_slot = w >= 28 && w <= 66 && h >= 28 && h <= 66 && std::abs(w - h) <= 6;
        if (irr::video::ITexture* skin = get_skin_texture(is_slot ? "slot" : "panel")) {
            draw_nine_slice(skin, r, 8, std::min<irr::u32>(255, bg.getAlpha() + 10));
            // Цвет исходной рамки несёт состояние (выбор, наведение, тип) — сохраняем тонким кантом.
            if (is_slot || (border_w >= 2 && h <= 80)) {
                irr::video::SColor state = border;
                state.setAlpha(std::min<irr::u32>(150, border.getAlpha()));
                m_canvas.draw2DRectangleOutline(irr::core::recti(x0 + 3, y0 + 3, x1 - 4, y1 - 4), state);
            }
            return;
        }
    }

    // Claude reference palette: deep navy surfaces with a consistent antique-gold frame.
    // Exact-color swatches, rarity accents and status badges remain untouched.
    if (!keep_colors) {
        if (bg.getAlpha() > 0) {
            const float source_tone = (static_cast<float>(bg.getRed()) * 0.25f +
                                       static_cast<float>(bg.getGreen()) * 0.50f +
                                       static_cast<float>(bg.getBlue()) * 0.25f) / 255.0f;
            const irr::u32 lift = static_cast<irr::u32>(std::lround(source_tone * 7.0f));
            bg = irr::video::SColor(bg.getAlpha(), 7u + lift, 14u + lift, 28u + lift);
        }
        if (border.getAlpha() > 0) {
            const float source_tone = (static_cast<float>(border.getRed()) * 0.25f +
                                       static_cast<float>(border.getGreen()) * 0.50f +
                                       static_cast<float>(border.getBlue()) * 0.25f) / 255.0f;
            border = irr::video::SColor(
                border.getAlpha(),
                static_cast<irr::u32>(std::min(255.0f, 132.0f + source_tone * 55.0f)),
                static_cast<irr::u32>(std::min(255.0f, 88.0f + source_tone * 44.0f)),
                static_cast<irr::u32>(std::min(255.0f, 34.0f + source_tone * 24.0f)));
        }
    }

    if (w < 14 || h < 14) {
        if (bg.getAlpha() > 0) m_canvas.draw2DRectangle(bg, r);
        for (int i = 0; i < border_w; ++i) {
            m_canvas.draw2DRectangleOutline(irr::core::recti(x0 + i, y0 + i, x1 - i, y1 - i),
                                             (i == 0) ? border : darken_col(border, 0.35f));
        }
        return;
    }

    // Batched layered gothic frame: 5 draw calls instead of 52 rounded-scanline calls per panel.
    m_canvas.draw2DRectangle(irr::video::SColor(125, 6, 8, 14), irr::core::recti(x0 + 2, y0 + 2, x1 + 3, y1 + 3));

    if (bg.getAlpha() > 0) {
        const irr::video::SColor ink_col(std::min<irr::u32>(255, bg.getAlpha() + 35), 14, 16, 26);
        if (border_w > 0 && border.getAlpha() > 0) {
            m_canvas.draw2DRectangle(ink_col, r);
            m_canvas.draw2DRectangle(irr::core::recti(x0 + 1, y0 + 1, x1 - 1, y1 - 1),
                                      lighten_col(border, 0.14f), lighten_col(border, 0.14f),
                                      darken_col(border, 0.24f), darken_col(border, 0.24f));
            const int ins = border_w + 1;
            m_canvas.draw2DRectangle(irr::core::recti(x0 + ins, y0 + ins, x1 - ins, y1 - ins),
                                      lighten_col(bg, 0.08f), lighten_col(bg, 0.08f),
                                      darken_col(bg, 0.14f), darken_col(bg, 0.14f));
            if (w > 24 && h > 18) {
                m_canvas.draw2DRectangle(irr::video::SColor(112, 232, 190, 104),
                                          irr::core::recti(x0 + ins + 2, y0 + ins, x1 - ins - 2, y0 + ins + 1));
                // Wide, shallow panels are the title ribbons and buttons in the Claude mockup.
                if (!keep_colors && w > 120 && h >= 24 && h <= 44) {
                    const irr::core::recti ribbon(x0 + ins + 1, y0 + ins + 1, x1 - ins - 1, y1 - ins - 1);
                    m_canvas.draw2DRectangle(ribbon,
                        irr::video::SColor(255, 35, 70, 122), irr::video::SColor(255, 27, 55, 99),
                        irr::video::SColor(255, 12, 25, 48), irr::video::SColor(255, 17, 34, 62));
                }
                const irr::video::SColor rivet = lighten_col(border, 0.22f);
                for (const irr::core::position2di& p : {
                    irr::core::position2di(x0 + 5, y0 + 5), irr::core::position2di(x1 - 6, y0 + 5),
                    irr::core::position2di(x0 + 5, y1 - 6), irr::core::position2di(x1 - 6, y1 - 6)}) {
                    m_canvas.draw2DRectangle(rivet, irr::core::recti(p.X, p.Y, p.X + 2, p.Y + 2));
                }
            }
        } else {
            m_canvas.draw2DRectangle(r, lighten_col(bg, 0.08f), lighten_col(bg, 0.08f),
                                      darken_col(bg, 0.14f), darken_col(bg, 0.14f));
        }
    } else if (border_w > 0 && border.getAlpha() > 0) {
        for (int i = 0; i < border_w; ++i) {
            m_canvas.draw2DRectangleOutline(irr::core::recti(x0 + i, y0 + i, x1 - i, y1 - i),
                                             (i == 0) ? border : darken_col(border, 0.30f));
        }
    }
}

void GameHUD::draw_bar(const irr::core::recti& r, float frac, irr::video::SColor fill, irr::video::SColor bg, irr::video::SColor border,
                       const std::string& label, irr::gui::IGUIFont* font) {
    if (!m_driver || r.getWidth() <= 0 || r.getHeight() <= 0) return;
    const int x0 = r.UpperLeftCorner.X, y0 = r.UpperLeftCorner.Y;
    const int x1 = r.LowerRightCorner.X, y1 = r.LowerRightCorner.Y;
    // Outer ink outline + colored rim + recessed track
    m_canvas.draw2DRectangle(irr::video::SColor(245, 14, 16, 26), irr::core::recti(x0 - 1, y0 - 1, x1 + 1, y1 + 1));
    m_canvas.draw2DRectangle(bg, r);
    const int inner_w = std::max(0, r.getWidth() - 2);
    const int fill_w = static_cast<int>(std::lround(static_cast<float>(inner_w) * clampf(frac, 0.0f, 1.0f)));
    if (fill_w > 0 && r.getHeight() > 2) {
        const irr::core::recti fr(x0 + 1, y0 + 1, x0 + 1 + fill_w, y1 - 1);
        m_canvas.draw2DRectangle(fr, lighten_col(fill, 0.20f), lighten_col(fill, 0.20f),
                                  darken_col(fill, 0.22f), darken_col(fill, 0.22f));
        if (r.getHeight() >= 8 && fill_w >= 4) {
            m_canvas.draw2DRectangle(irr::video::SColor(78, 255, 255, 255),
                                      irr::core::recti(x0 + 2, y0 + 2, x0 + fill_w, y0 + 3));
        }
    }
    m_canvas.draw2DRectangleOutline(r, border);
    if (!label.empty() && font) {
        draw_text(font, label, r, irr::video::SColor(255, 248, 250, 250), true, true, true);
    }
}

void GameHUD::draw_slider(const irr::core::recti& r, float frac, irr::video::SColor fill) {
    if (!m_driver || r.getWidth() <= 8) return;
    const float cl = clampf(frac, 0.0f, 1.0f);
    draw_bar(r, cl, fill, color_f(0.05f, 0.07f, 0.11f, 0.96f), color_f(0.42f, 0.48f, 0.60f), "", nullptr);
    const int kx = r.UpperLeftCorner.X + static_cast<int>(std::lround(static_cast<float>(r.getWidth()) * cl));
    const int ky = (r.UpperLeftCorner.Y + r.LowerRightCorner.Y) / 2;
    if (irr::video::ITexture* knob = get_skin_texture("knob")) {
        draw_icon(knob, make_rect(kx - 12, ky - 12, 24, 24));
        return;
    }
    draw_circle_filled(kx, ky, 9, irr::video::SColor(255, 14, 16, 26));
    draw_circle_filled(kx, ky, 7, lighten_col(fill, 0.25f));
    draw_circle_filled(kx - 2, ky - 2, 2, irr::video::SColor(220, 255, 255, 255));
}

void GameHUD::draw_text(irr::gui::IGUIFont* font, const std::string& utf8, const irr::core::recti& r, irr::video::SColor col,
                        bool hcenter, bool vcenter, bool shadow, const irr::core::recti* clip) {
    if (!font || utf8.empty()) return;
    const irr::core::stringw w = to_irr_wstr(utf8);
    int style = 0;
    if (m_canvas.active) {
        const auto size = m_text_size.find(m_block_id);
        if (size != m_text_size.end()) {
            irr::gui::IGUIFont* own = size->second == 11 ? m_font_11 : size->second == 14 ? m_font_14
                : size->second == 18 ? m_font_18 : size->second == 24 ? m_font_24 : m_font_32;
            if (own) font = own;
        }
        const auto flags = m_text_style.find(m_block_id);
        if (flags != m_text_style.end()) style = flags->second;
    }
    m_canvas.note(r);
    if (m_canvas.hidden) return;
    if (m_canvas.active) {
        const auto own_color = m_text_color.find(m_block_id);
        if (own_color != m_text_color.end()) {
            const irr::u32 a = col.getAlpha();
            col = irr::video::SColor(own_color->second);
            col.setAlpha(a);
        }
    }
    const float own_alpha = m_canvas.active ? m_canvas.layer : 1.0f;
    if (own_alpha < 0.999f) {
        col.setAlpha(static_cast<irr::u32>(col.getAlpha() * own_alpha));
        if (own_alpha < 0.5f) shadow = false; // an opaque shadow would stay visible
    }
    const irr::core::recti at = m_canvas.R(r);
    irr::core::recti moved_clip;
    if (clip) { moved_clip = m_canvas.R(*clip); clip = &moved_clip; }
    if (shadow) {
        irr::core::recti sr = at;
        sr.UpperLeftCorner.X += 1;
        sr.UpperLeftCorner.Y += 1;
        sr.LowerRightCorner.X += 1;
        sr.LowerRightCorner.Y += 1;
        draw_styled_text(font, w, sr, irr::video::SColor(col.getAlpha(), 6, 8, 12), hcenter, vcenter, clip, style);
    }
    draw_styled_text(font, w, at, col, hcenter, vcenter, clip, style);
}

// Bitmap fonts have one face: bold is a second pass, italic is drawn in shifted bands.
void GameHUD::draw_styled_text(irr::gui::IGUIFont* font, const irr::core::stringw& text, const irr::core::recti& at,
                               irr::video::SColor col, bool hcenter, bool vcenter, const irr::core::recti* clip, int style) {
    const auto pass = [&](int shift, const irr::core::recti* area) {
        irr::core::recti moved = at;
        moved += irr::core::position2di(shift, 0);
        font->draw(text, moved, col, hcenter, vcenter, area);
        if (style & 1) {
            moved += irr::core::position2di(1, 0);
            font->draw(text, moved, col, hcenter, vcenter, area);
        }
    };
    if (!(style & 2)) { pass(0, clip); return; }
    const int height = std::max(6, static_cast<int>(font->getDimension(text.c_str()).Height));
    const int top = vcenter ? at.getCenter().Y - height / 2 : at.UpperLeftCorner.Y;
    const int bands = 6;
    for (int i = 0; i < bands; ++i) {
        irr::core::recti band(0, top + height * i / bands, 100000, top + height * (i + 1) / bands);
        if (clip) band.clipAgainst(*clip);
        if (band.getWidth() <= 0 || band.getHeight() <= 0) continue;
        pass((bands / 2 - i) * std::max(1, height / 24), &band);
    }
}

void GameHUD::draw_circle_filled(int cx, int cy, int rad, irr::video::SColor col, const irr::core::recti* clip) {
    if (!m_driver || rad <= 0) return;
    if (rad <= 2) {
        irr::core::recti box(cx - rad, cy - rad, cx + rad + 1, cy + rad + 1);
        if (clip) box.clipAgainst(*clip);
        if (box.getWidth() > 0 && box.getHeight() > 0) m_canvas.draw2DRectangle(col, box);
        return;
    }
    if (!m_circle_tex) ensure_shape_textures();
    if (m_circle_tex) {
        const irr::core::recti dest(cx - rad, cy - rad, cx + rad + 1, cy + rad + 1);
        const irr::core::dimension2du tsz = m_circle_tex->getOriginalSize();
        const irr::core::recti src(0, 0, static_cast<irr::s32>(tsz.Width), static_cast<irr::s32>(tsz.Height));
        const irr::video::SColor cols[4] = {col, col, col, col};
        m_canvas.draw2DImage(m_circle_tex, dest, src, clip, cols, true);
        return;
    }
    const int r2 = rad * rad;
    for (int dy = -rad; dy <= rad; ++dy) {
        const int py = cy + dy;
        const int dx = static_cast<int>(std::sqrt(static_cast<double>(std::max(0, r2 - dy * dy))));
        irr::core::recti span(cx - dx, py, cx + dx + 1, py + 1);
        if (clip) span.clipAgainst(*clip);
        if (span.getWidth() > 0 && span.getHeight() > 0) {
            m_canvas.draw2DRectangle(col, span);
        }
    }
}

void GameHUD::draw_circle_outline(int cx, int cy, int rad, irr::video::SColor col, int segments) {
    if (!m_driver || rad <= 0) return;
    if (rad >= 12) {
        if (!m_ring_tex) ensure_shape_textures();
        if (m_ring_tex) {
            const irr::core::recti dest(cx - rad - 1, cy - rad - 1, cx + rad + 2, cy + rad + 2);
            const irr::core::dimension2du tsz = m_ring_tex->getOriginalSize();
            const irr::core::recti src(0, 0, static_cast<irr::s32>(tsz.Width), static_cast<irr::s32>(tsz.Height));
            const irr::video::SColor cols[4] = {col, col, col, col};
            m_canvas.draw2DImage(m_ring_tex, dest, src, nullptr, cols, true);
            return;
        }
    }
    for (int i = 0; i < segments; ++i) {
        const float a0 = (static_cast<float>(i) / static_cast<float>(segments)) * TAU_F;
        const float a1 = (static_cast<float>(i + 1) / static_cast<float>(segments)) * TAU_F;
        m_canvas.draw2DLine(
            irr::core::position2di(cx + static_cast<int>(std::lround(std::cos(a0) * rad)),
                                   cy + static_cast<int>(std::lround(std::sin(a0) * rad))),
            irr::core::position2di(cx + static_cast<int>(std::lround(std::cos(a1) * rad)),
                                   cy + static_cast<int>(std::lround(std::sin(a1) * rad))),
            col
        );
    }
}

void GameHUD::draw_icon(irr::video::ITexture* tex, const irr::core::recti& dest, irr::video::SColor tint, const irr::core::recti* clip, bool use_alpha) {
    if (!m_driver || !tex) return;
    const irr::core::dimension2du tsz = tex->getOriginalSize();
    const irr::core::recti src(0, 0, static_cast<irr::s32>(tsz.Width), static_cast<irr::s32>(tsz.Height));
    const irr::video::SColor cols[4] = {tint, tint, tint, tint};
    m_canvas.draw2DImage(tex, dest, src, clip, cols, use_alpha);
}

bool GameHUD::make_button(const irr::core::recti& r, const std::string& text, irr::video::SColor accent,
                          std::function<void()> on_click, irr::gui::IGUIFont* font, bool disabled,
                          irr::video::SColor bg_override) {
    struct Fade {
        float& opacity; bool& in_button; float old_opacity; bool old_button;
        ~Fade() { opacity = old_opacity; in_button = old_button; }
    } fade{m_canvas.opacity, m_in_button, m_canvas.opacity, m_in_button};
    m_in_button = true;
    if (m_canvas.active) m_canvas.opacity = m_button_opacity;
    const bool hovered = !disabled && pt_in_rect(m_mouse_x, m_mouse_y, r);
    irr::video::SColor bg = (bg_override.getAlpha() > 0) ? bg_override : color_f(0.10f, 0.14f, 0.22f, 0.96f);
    irr::video::SColor bd = accent;
    if (disabled) {
        bg = color_f(0.05f, 0.06f, 0.10f, 0.76f);
        bd = color_f(0.28f, 0.31f, 0.38f, 0.90f);
    } else if (hovered) {
        bg = lighten_col(bg, 0.16f);
        bd = lighten_col(accent, 0.28f);
    }
    const bool is_close_square = (text == "X" && accent.getRed() > 200 && accent.getGreen() < 100);
    const bool is_close = is_close_square || text.rfind("Закрыть", 0) == 0;
    const bool selected = bg_override.getAlpha() > 0 &&
        (bg_override.getRed() + bg_override.getGreen() + bg_override.getBlue()) > 90;
    irr::video::ITexture* skin = get_skin_texture(is_close_square ? "close" :
        (disabled ? "btn_off" : (is_close ? "btn_red" : (selected ? "btn_on" : "btn"))));
    if (skin) {
        if (is_close_square) {
            const int side = std::min(r.getWidth(), r.getHeight());
            draw_icon(skin, make_rect(r.UpperLeftCorner.X + (r.getWidth() - side) / 2,
                                      r.UpperLeftCorner.Y + (r.getHeight() - side) / 2, side, side));
        } else {
            draw_nine_slice(skin, r, 8, 255);
            const int spread = static_cast<int>(std::max({accent.getRed(), accent.getGreen(), accent.getBlue()})) -
                               static_cast<int>(std::min({accent.getRed(), accent.getGreen(), accent.getBlue()}));
            if (!disabled && !is_close && spread > 90) {
                m_canvas.draw2DRectangle(accent, irr::core::recti(r.UpperLeftCorner.X + 6, r.LowerRightCorner.Y - 4,
                                                                   r.LowerRightCorner.X - 6, r.LowerRightCorner.Y - 2));
            }
        }
        if (hovered) m_canvas.draw2DRectangle(irr::video::SColor(34, 255, 255, 255),
            irr::core::recti(r.UpperLeftCorner.X + 4, r.UpperLeftCorner.Y + 4, r.LowerRightCorner.X - 4, r.LowerRightCorner.Y - 4));
    } else {
        draw_panel(r, bg, bd, 2);
    }

    irr::gui::IGUIFont* f = font ? font : m_font_11;
    const irr::video::SColor tc = disabled ? color_f(0.46f, 0.50f, 0.56f, 1.0f) : color_f(0.98f, 0.95f, 0.84f, 1.0f);
    auto lines = split_lines(text);
    if (is_close_square && skin) {
        // крестик уже нарисован на текстуре
    } else if (lines.size() <= 1) {
        draw_text(f, text, r, tc, true, true, true);
    } else {
        const int row_h = r.getHeight() / static_cast<int>(lines.size());
        for (size_t i = 0; i < lines.size(); ++i) {
            const irr::core::recti lr(r.UpperLeftCorner.X, r.UpperLeftCorner.Y + static_cast<int>(i) * row_h,
                                      r.LowerRightCorner.X, r.UpperLeftCorner.Y + static_cast<int>(i + 1) * row_h);
            draw_text(f, lines[i], lr, tc, true, true, true);
        }
    }

    if (!disabled && on_click) {
        m_click_zones.push_back(ClickZone{r, std::move(on_click), nullptr, nullptr});
    }
    return hovered;
}

void GameHUD::update(float delta) {
    // Звук окна — по факту смены, откуда бы его ни открыли или закрыли.
    if (m_modal != m_sound_modal) {
        if (m_audio) m_audio->play_ui(m_modal == HudModal::None ? UiSfx::Close : UiSfx::Open);
        m_sound_modal = m_modal;
    }
    m_frame_delta = delta;
    m_ui_time += delta;
    m_autosave_timer = std::max(0.0f, m_autosave_timer - delta);
    if (m_toast_timer > 0.0f) {
        m_toast_timer -= delta;
        if (m_toast_timer <= 0.0f) m_toast_text.clear();
    }

    if (m_world) {
        auto toasts = m_world->consume_pending_toasts();
        if (!toasts.empty()) {
            m_toast_text = toasts.back();
            m_toast_timer = 3.2f;
        }
        if (m_world->pop_shop_open_request()) {
            release_mouse_look();
            m_modal = HudModal::Shop;
            m_shop_scroll_row = 0;
        }
        if (m_world->pop_quest_open_request()) {
            release_mouse_look();
            m_modal = HudModal::QuestGiver;
            m_quest_giver_index = 0;
        }
        if (m_world->pop_angler_open_request()) {
            release_mouse_look();
            m_modal = HudModal::FishingTrainer;
        }
        if (m_world->pop_stable_open_request()) {
            release_mouse_look();
            m_modal = HudModal::StableMaster;
        }
        if (m_modal == HudModal::QuestGiver && !m_world->is_near_quest_npc()) {
            m_modal = HudModal::None;
        }
        if (m_modal == HudModal::FishingTrainer && !m_world->is_near_angler_npc()) {
            m_modal = HudModal::None;
        }
        if (m_modal == HudModal::StableMaster && !m_world->is_near_stable_npc()) {
            m_modal = HudModal::None;
        }
        for (const std::string& ab_id : m_world->consume_pending_auto_slots()) {
            bool already = false;
            for (const auto& existing : m_slot_abilities) {
                if (existing == ab_id) {
                    already = true;
                    break;
                }
            }
            if (!already) {
                for (auto& slot : m_slot_abilities) {
                    if (slot.empty()) {
                        slot = ab_id;
                        break;
                    }
                }
            }
        }
        if (m_world->pop_char_equip_anim_trigger()) {
            // Handled automatically by GameWorld::m_rtt_approve_timer
        }
    }

    // Progressively build high-resolution world map atlases without freezing the UI thread.
    if (m_driver && !m_world_atlas_hi.pending_pixels.empty() && m_world_atlas_hi.next_size > 0) {
        const int target_res = m_world_atlas_hi.next_size;
        update_map_patch(m_world_atlas_hi, "world_atlas_hi", 0.0f, 0.0f, 6200.0f, target_res, true, 6.0);
        if (m_world_atlas_hi.pending_pixels.empty()) {
            if (m_world_atlas_hi.size == target_res && m_world_atlas_hi.tex) {
                m_toast_text = "Карта " + std::to_string(target_res) + "×" + std::to_string(target_res) + " готова";
                m_toast_timer = 2.4f;
            }
        }
    }
}

void GameHUD::render() {
    if (!m_driver || !m_world) return;
    const irr::core::dimension2du ssz = m_driver->getScreenSize();
    const int sw = static_cast<int>(ssz.Width);
    const int sh = static_cast<int>(ssz.Height);
    if (sw <= 10 || sh <= 10) return;

    m_click_zones.clear();
    m_blocking_rects.clear();
    m_window_buttons.clear();
    m_tooltip.visible = false;
    m_canvas.driver = m_driver;
    m_own_window = false;

    render_world_nameplates(sw, sh);
    render_player_and_target_frames(sw, sh); // starts the player, target and army blocks
    render_minimap(sw, sh); // zone, minimap, mapbuttons and perf blocks
    end_block();
    // A fixed frame: rotating and temporary content must not move or stretch the minimap.
    m_block_bounds["minimap"] = irr::core::recti(sw - 211, 34, sw - 39, 209);
    if (m_autosave_timer > 0.0f) {
        draw_text(m_font_11, "Автосохранение", make_rect((sw - 150) / 2, 8, 150, 20),
                  color_f(0.66f, 0.70f, 0.76f, 0.72f), true, true);
    }
    begin_block("quests");  render_quest_tracker(sw, sh);
    begin_block("buffs");   render_buff_bar(sw);
    end_block();
    // Four places for effects: the frame does not depend on how many are active.
    m_block_bounds["buffs"] = irr::core::recti(sw - 402, 10, sw - 248, 60);
    begin_block("chat");    render_chat_log(sw, sh);
    begin_block("hotbar");  render_action_bar(sw, sh);
    begin_block("commands"); render_minion_command_panel(sw, sh);
    render_micro_menu(sw, sh); // gold and menu blocks
    draw_notes("");
    end_block();
    if (m_layout_edit && !m_edit_inventory) {
        render_layout_editor(sw, sh);
        return;
    }
    m_own_window = false;
    render_toast(sw, sh);

    if (const char* prefix = window_prefix(m_modal)) begin_block(std::string(prefix) + ".window");

    switch (m_modal) {
        case HudModal::Inventory:  render_modal_inventory(sw, sh); break;
        case HudModal::Talents:    render_modal_talents(sw, sh); break;
        case HudModal::Spellbook:  render_modal_spellbook(sw, sh); break;
        case HudModal::QuestLog:   render_modal_quest_log(sw, sh); break;
        case HudModal::QuestGiver: render_modal_quest_giver(sw, sh); break;
        case HudModal::WorldMap:       render_modal_world_map(sw, sh); break;
        case HudModal::Shop:           render_modal_shop(sw, sh); break;
        case HudModal::FishingTrainer: render_modal_fishing_trainer(sw, sh); break;
        case HudModal::StableMaster:   render_modal_stable_master(sw, sh); break;
        case HudModal::Settings:       render_modal_settings(sw, sh); break;
        case HudModal::None: break;
    }
    if (const char* prefix = window_prefix(m_modal)) draw_notes(prefix);
    end_block();
    // Areas remembered for the mouse wheel and dragging follow their moved elements.
    const auto follow = [this](irr::core::recti& r, const char* id) {
        if (is_off(id)) { r = irr::core::recti(0, 0, 0, 0); return; }
        const Xform t = block_transform(id);
        r = irr::core::recti(static_cast<int>(std::lround(r.UpperLeftCorner.X * t.sx + t.tx)),
                             static_cast<int>(std::lround(r.UpperLeftCorner.Y * t.sy + t.ty)),
                             static_cast<int>(std::lround(r.LowerRightCorner.X * t.sx + t.tx)),
                             static_cast<int>(std::lround(r.LowerRightCorner.Y * t.sy + t.ty)));
    };
    if (m_modal == HudModal::WorldMap) follow(m_world_map_rect, "map.map");
    else if (m_modal == HudModal::Shop) follow(m_shop_scroll_rect, "shop.body");
    else if (m_modal == HudModal::Spellbook) follow(m_spellbook_scroll_rect, "book.list");
    else if (m_modal == HudModal::QuestLog) follow(m_quest_list_rect, "qlog.list");
    else if (m_modal == HudModal::Settings) {
        for (irr::core::recti* r : {&m_dist_slider_rect, &m_music_slider_rect, &m_sfx_slider_rect, &m_sfx_item_slider_rect,
                                    &m_sfx_list_rect, &m_xp_slider_rect,
                                    &m_theme_list_rect, &m_model_list_rect, &m_model_animation_dropdown_rect,
                                    &m_model_animation_actions_rect, &m_admin_sound_list_rect})
            follow(*r, "set.window");
    }

    m_own_window = false;
    if (m_layout_edit) {
        render_layout_editor(sw, sh);
        return;
    }
    render_tooltip(sw, sh);
    render_drag_preview();
}

namespace {
// Windows that the layout editor can walk through.
struct EditWindow { const char* prefix; const char* title; };
const EditWindow kEditWindows[] = {
    {"inv", "Инвентарь"}, {"tal", "Таланты"}, {"book", "Книга умений"}, {"qlog", "Журнал"}, {"qgiv", "Хранитель"},
    {"map", "Карта"}, {"shop", "Лавка"}, {"fish", "Рыболов"}, {"stable", "Конюх"}, {"set", "Настройки"}};
constexpr int kEditWindowCount = 10;
}

std::string GameHUD::parent_block(const std::string& id) {
    const size_t dot = id.find('.');
    if (dot == std::string::npos) return std::string();
    const std::string window = id.substr(0, dot) + ".window";
    return id == window ? std::string() : window;
}

bool GameHUD::editable_now(const std::string& id) const {
    if (id.find('.') == std::string::npos) return true;
    return m_edit_inventory && id.rfind(m_edit_prefix + ".", 0) == 0;
}

GameHUD::Xform GameHUD::own_transform(const std::string& id) const {
    Xform t;
    const auto n = m_block_bounds.find(id);
    const auto l = m_layout.find(id);
    if (n == m_block_bounds.end() || l == m_layout.end()) return t;
    t.sx = l->second.sx;
    t.sy = l->second.sy;
    t.tx = n->second.UpperLeftCorner.X * (1.0f - t.sx) + l->second.dx;
    t.ty = n->second.UpperLeftCorner.Y * (1.0f - t.sy) + l->second.dy;
    return t;
}

GameHUD::Xform GameHUD::block_transform(const std::string& id) const {
    const Xform own = own_transform(id);
    const std::string parent = parent_block(id);
    if (parent.empty()) return own;
    const Xform up = own_transform(parent);
    return Xform{up.sx * own.sx, up.sy * own.sy, up.sx * own.tx + up.tx, up.sy * own.ty + up.ty};
}

void GameHUD::begin_block(const std::string& id) {
    end_block();
    m_block_id = id;
    const Xform t = block_transform(id);
    m_canvas.ax = m_canvas.ay = 0.0f;
    m_canvas.dx = t.tx;
    m_canvas.dy = t.ty;
    m_canvas.sx = t.sx;
    m_canvas.sy = t.sy;
    // Deleted elements are gone; hidden ones stay visible in the editor.
    m_canvas.hidden = is_off(id);
    const auto alpha = m_alpha.find(id);
    m_canvas.layer = alpha == m_alpha.end() ? 1.0f : alpha->second;
    m_block_tooltip = m_tooltip.visible;
    m_canvas.has_seen = false;
    m_canvas.active = true;
    m_block_clicks = m_click_zones.size();
    m_block_blockers = m_blocking_rects.size();
    // Inside the block the mouse is seen in the block's own coordinates (hover effects).
    m_saved_mouse_x = m_mouse_x;
    m_saved_mouse_y = m_mouse_y;
    m_mouse_x = m_canvas.unX(m_mouse_x);
    m_mouse_y = m_canvas.unY(m_mouse_y);
}

void GameHUD::end_block() {
    if (!m_canvas.active) return;
    if (m_canvas.hidden) {
        m_tooltip.visible = m_block_tooltip;
        m_click_zones.erase(m_click_zones.begin() + m_block_clicks, m_click_zones.end());
        m_blocking_rects.erase(m_blocking_rects.begin() + m_block_blockers, m_blocking_rects.end());
    }
    for (size_t i = m_block_clicks; i < m_click_zones.size(); ++i) m_click_zones[i].rect = m_canvas.R(m_click_zones[i].rect);
    for (size_t i = m_block_blockers; i < m_blocking_rects.size(); ++i) m_blocking_rects[i] = m_canvas.R(m_blocking_rects[i]);
    // Empty blocks (no target now) keep their last place so they can still be edited.
    if (m_canvas.has_seen) m_block_bounds[m_block_id] = m_canvas.seen;
    m_canvas.active = false;
    m_canvas.hidden = false;
    m_canvas.layer = 1.0f;
    m_mouse_x = m_saved_mouse_x;
    m_mouse_y = m_saved_mouse_y;
}

irr::core::recti GameHUD::placed_block(const std::string& id) const {
    const irr::core::recti n = m_block_bounds.at(id);
    const Xform t = block_transform(id);
    const auto x = [&t](int v) { return static_cast<int>(std::lround(v * t.sx + t.tx)); };
    const auto y = [&t](int v) { return static_cast<int>(std::lround(v * t.sy + t.ty)); };
    return irr::core::recti(x(n.UpperLeftCorner.X), y(n.UpperLeftCorner.Y), x(n.LowerRightCorner.X), y(n.LowerRightCorner.Y));
}

bool GameHUD::is_off(const std::string& id) const {
    return m_deleted.count(id) != 0 || (!m_layout_edit && m_hidden.count(id) != 0);
}

irr::core::position2di GameHUD::block_point(const std::string& id, int x, int y) const {
    // Nothing can be hit inside a switched off block.
    if (is_off(id)) return irr::core::position2di(-100000, -100000);
    const Xform t = block_transform(id);
    return irr::core::position2di(static_cast<int>(std::lround((x - t.tx) / t.sx)),
                                  static_cast<int>(std::lround((y - t.ty) / t.sy)));
}

void GameHUD::render_layout_editor(int sw, int sh) {
    m_click_zones.clear();
    m_blocking_rects.clear();
    static const std::pair<const char*, const char*> names[] = {
        {"player", "Игрок"}, {"target", "Цель"}, {"army", "Армия"}, {"minimap", "Мини-карта"},
        {"quests", "Задания"}, {"buffs", "Эффекты"}, {"chat", "Чат"}, {"hotbar", "Умения"}, {"menu", "Меню"},
        {"zone", "Название зоны"}, {"mapbuttons", "Кнопки карты"}, {"perf", "Счётчик FPS"},
        {"commands", "Миньоны"}, {"gold", "Золото"}};
    const auto label_of = [](const std::string& id) {
        for (const auto& n : names) if (id == n.first) return std::string(n.second);
        if (id.rfind("note", 0) == 0) return std::string("Свой текст");
        if (id == "inv.window") return std::string("Всё окно");
        if (id == "inv.close") return std::string("Закрыть");
        if (id == "inv.ribbon") return std::string("Флажок");
        if (id == "inv.title") return std::string("Заголовок");
        if (id == "inv.portrait") return std::string("Портрет");
        if (id == "inv.name") return std::string("Уровень");
        if (id == "inv.model") return std::string("Персонаж");
        if (id == "inv.stats") return std::string("Параметры");
        if (id == "inv.bags") return std::string("Сумки");
        if (id == "inv.grid") return std::string("Рюкзак");
        if (id == "inv.info") return std::string("Описание");
        if (id == "inv.gold") return std::string("Золото");
        if (id == "inv.autoloot") return std::string("Автолут");
        if (id == "inv.collect") return std::string("Сбор");
        if (id == "inv.shop") return std::string("Лавка");
        if (id.rfind("inv.eq.", 0) == 0) return LootSystem::get_slot_label(id.substr(7));
        static const std::pair<const char*, const char*> parts[] = {
            {"window", "Всё окно"}, {"close", "Закрыть"}, {"ribbon", "Флажок"}, {"title", "Заголовок"},
            {"book", "Книга"}, {"portrait", "Портрет"}, {"tabs", "Вкладки"}, {"tree", "Дерево"}, {"info", "Описание"},
            {"synergy", "Синергии"}, {"reset", "Сброс талантов"}, {"points", "Очки"}, {"accept", "Принять"},
            {"hint", "Подсказка"}, {"list", "Список"}, {"details", "Подробности"}, {"map", "Карта"},
            {"side", "Легенда"}, {"gold", "Золото"}, {"body", "Товары"}, {"cards", "Предложения"}};
        const size_t dot = id.find('.');
        if (dot != std::string::npos) {
            const std::string tail = id.substr(dot + 1);
            if (tail.rfind("tab", 0) == 0 && tail.size() == 4) return "Вкладка " + std::to_string(tail[3] - '0' + 1);
            if (tail.rfind("note", 0) == 0) return std::string("Свой текст");
            for (const auto& part : parts) if (tail == part.first) return std::string(part.second);
        }
        return std::string("Надпись");
    };
    for (const auto& entry : m_block_bounds) {
        if (!editable_now(entry.first) || m_deleted.count(entry.first)) continue;
        const irr::core::recti r = placed_block(entry.first);
        const bool selected = m_selected_block == entry.first;
        const bool off = m_hidden.count(entry.first) != 0;
        const irr::video::SColor line = selected ? color_f(0.99f, 0.86f, 0.30f)
                                                 : (off ? color_f(0.95f, 0.30f, 0.30f) : color_f(0.30f, 0.90f, 0.95f));
        m_canvas.draw2DRectangleOutline(r, line);
        m_canvas.draw2DRectangle(line, irr::core::recti(r.LowerRightCorner.X - 10, r.LowerRightCorner.Y - 10,
                                                        r.LowerRightCorner.X, r.LowerRightCorner.Y));
        if (selected || off || !m_edit_inventory) {
            const irr::core::recti tag(r.UpperLeftCorner.X, r.UpperLeftCorner.Y, r.UpperLeftCorner.X + 96, r.UpperLeftCorner.Y + 15);
            m_canvas.draw2DRectangle(irr::video::SColor(220, 10, 20, 35), tag);
            draw_text(m_font_11, off ? "скрыт" : label_of(entry.first), tag, line, true, true);
        }
    }

    const int w = 760, x = (sw - w) / 2, y = m_editor_bar_bottom ? sh - 204 : 4;
    const irr::core::recti bar(x, y, x + w, y + 200);
    draw_panel(bar, color_f(0.05f, 0.07f, 0.12f, 0.98f), color_f(0.76f, 0.60f, 0.24f), 2);
    m_blocking_rects.push_back(bar);
    const std::string hint = m_text_editing
        ? "Печатайте новую надпись: " + m_text_buffer + "_   (Enter - готово, Esc - отмена)"
        : m_selected_block.empty()
        ? std::string("Тяните рамку мышью, за квадрат в углу меняйте размер. Esc - выход.")
        : "Выбрано: " + label_of(m_selected_block);
    draw_text(m_font_11, hint, make_rect(x, y + 5, w, 18), color_f(0.92f, 0.94f, 0.98f), true, true);
    if (m_edit_inventory) {
        std::string current;
        for (const auto& window : kEditWindows) if (m_edit_prefix == window.prefix) current = window.title;
        make_button(make_rect(x + w - 168, y + 3, 160, 20), current + " >>", color_f(0.96f, 0.72f, 0.22f),
                    [this]() { edit_next_window(); }, m_font_11);
    }
    const auto step = [this](float& value, float delta) {
        value = clampf(value + delta, 0.1f, 1.0f);
        save_layout_settings();
    };
    const auto percent = [](float v) { return std::to_string(static_cast<int>(std::lround(v * 100.0f))) + "%"; };
    const irr::video::SColor blue = color_f(0.22f, 0.74f, 0.97f);
    draw_text(m_font_11, "Фон: " + percent(m_bg_opacity), make_rect(x + 16, y + 26, 100, 24), color_f(0.92f, 0.94f, 0.98f), false, true);
    make_button(make_rect(x + 118, y + 26, 30, 24), "-", blue, [this, step]() { step(m_bg_opacity, -0.1f); }, m_font_14);
    make_button(make_rect(x + 152, y + 26, 30, 24), "+", blue, [this, step]() { step(m_bg_opacity, 0.1f); }, m_font_14);
    draw_text(m_font_11, "Кнопки: " + percent(m_button_opacity), make_rect(x + 206, y + 26, 110, 24), color_f(0.92f, 0.94f, 0.98f), false, true);
    make_button(make_rect(x + 318, y + 26, 30, 24), "-", blue, [this, step]() { step(m_button_opacity, -0.1f); }, m_font_14);
    make_button(make_rect(x + 352, y + 26, 30, 24), "+", blue, [this, step]() { step(m_button_opacity, 0.1f); }, m_font_14);
    make_button(make_rect(x + 404, y + 26, 166, 24), m_editor_bar_bottom ? "Панель наверх" : "Панель вниз", blue,
                [this]() { m_editor_bar_bottom = !m_editor_bar_bottom; }, m_font_11);

    const bool has = !m_selected_block.empty();
    const bool protected_block = is_protected(m_selected_block);
    const bool is_off = has && m_hidden.count(m_selected_block) != 0;
    make_button(make_rect(x + 16, y + 53, 170, 24), is_off ? "Показать" : "Скрыть", color_f(0.96f, 0.72f, 0.22f), [this, is_off]() {
        if (is_off) m_hidden.erase(m_selected_block);
        else m_hidden[m_selected_block] = true;
        save_layout_settings();
    }, m_font_11, !has || protected_block);
    make_button(make_rect(x + 196, y + 53, 180, 24), "Сбросить выбранное", color_f(0.68f, 0.76f, 0.88f), [this]() {
        m_layout.erase(m_selected_block);
        m_hidden.erase(m_selected_block);
        m_alpha.erase(m_selected_block);
        m_text_color.erase(m_selected_block);
        m_text_name.erase(m_selected_block);
        m_text_size.erase(m_selected_block);
        m_text_style.erase(m_selected_block);
        save_layout_settings();
    }, m_font_11, !has);
    make_button(make_rect(x + 386, y + 53, 170, 24), "Сбросить всё", color_f(0.90f, 0.35f, 0.30f), [this]() {
        for (auto it = m_layout.begin(); it != m_layout.end();) {
            if (in_reset_scope(it->first)) it = m_layout.erase(it);
            else ++it;
        }
        for (auto it = m_hidden.begin(); it != m_hidden.end();) {
            if (in_reset_scope(it->first)) it = m_hidden.erase(it);
            else ++it;
        }
        for (auto it = m_deleted.begin(); it != m_deleted.end();) {
            if (in_reset_scope(it->first)) it = m_deleted.erase(it);
            else ++it;
        }
        for (auto it = m_alpha.begin(); it != m_alpha.end();) {
            if (in_reset_scope(it->first)) it = m_alpha.erase(it);
            else ++it;
        }
        for (auto it = m_text_color.begin(); it != m_text_color.end();) {
            if (in_reset_scope(it->first)) it = m_text_color.erase(it);
            else ++it;
        }
        for (auto it = m_text_name.begin(); it != m_text_name.end();) {
            if (in_reset_scope(it->first)) it = m_text_name.erase(it);
            else ++it;
        }
        for (auto it = m_notes.begin(); it != m_notes.end();) {
            if (in_reset_scope(it->first)) it = m_notes.erase(it);
            else ++it;
        }
        for (auto it = m_text_size.begin(); it != m_text_size.end();) {
            if (in_reset_scope(it->first)) it = m_text_size.erase(it);
            else ++it;
        }
        for (auto it = m_text_style.begin(); it != m_text_style.end();) {
            if (in_reset_scope(it->first)) it = m_text_style.erase(it);
            else ++it;
        }
        m_selected_block.clear();
        m_bg_opacity = m_button_opacity = 1.0f;
        save_layout_settings();
    }, m_font_11);
    draw_text(m_font_11, "Точный сдвиг:", make_rect(x + 16, y + 82, 100, 24), color_f(0.92f, 0.94f, 0.98f), false, true);
    static const struct { const char* label; int dx, dy; } arrows[] = {
        {"Влево", -1, 0}, {"Вверх", 0, -1}, {"Вниз", 0, 1}, {"Вправо", 1, 0}};
    for (int i = 0; i < 4; ++i) {
        const int ax = arrows[i].dx, ay = arrows[i].dy;
        make_button(make_rect(x + 118 + i * 74, y + 82, 70, 24), arrows[i].label, blue, [this, ax, ay]() {
            nudge_selected(ax * m_nudge_step, ay * m_nudge_step);
        }, m_font_11, !has);
    }
    make_button(make_rect(x + 420, y + 82, 150, 24), "Шаг: " + std::to_string(m_nudge_step) + " пикс.", blue,
                [this]() { m_nudge_step = m_nudge_step == 1 ? 10 : 1; }, m_font_11);
    make_button(make_rect(x + 16, y + 111, 170, 24), "Удалить", color_f(0.90f, 0.35f, 0.30f), [this]() {
        m_deleted[m_selected_block] = true;
        m_selected_block.clear();
        save_layout_settings();
    }, m_font_11, !has || protected_block);
    int removed = 0;
    for (const auto& e : m_deleted) if (editable_now(e.first)) ++removed;
    make_button(make_rect(x + 196, y + 111, 180, 24), "Вернуть удалённые: " + std::to_string(removed), color_f(0.24f, 0.80f, 0.50f), [this]() {
        for (auto it = m_deleted.begin(); it != m_deleted.end();) {
            if (editable_now(it->first)) it = m_deleted.erase(it);
            else ++it;
        }
        save_layout_settings();
    }, m_font_11, removed == 0);
    const float element_alpha = m_alpha.count(m_selected_block) ? m_alpha.at(m_selected_block) : 1.0f;
    draw_text(m_font_11, "Элемент: " + percent(element_alpha), make_rect(x + 386, y + 111, 100, 24), color_f(0.92f, 0.94f, 0.98f), false, true);
    const auto fade_element = [this](float delta) {
        const float now = m_alpha.count(m_selected_block) ? m_alpha.at(m_selected_block) : 1.0f;
        m_alpha[m_selected_block] = clampf(now + delta, 0.1f, 1.0f);
        save_layout_settings();
    };
    make_button(make_rect(x + 490, y + 111, 30, 24), "-", blue, [fade_element]() { fade_element(-0.1f); }, m_font_14, !has);
    make_button(make_rect(x + 524, y + 111, 30, 24), "+", blue, [fade_element]() { fade_element(0.1f); }, m_font_14, !has);
    draw_text(m_font_11, "Цвет:", make_rect(x + 16, y + 140, 44, 24), color_f(0.92f, 0.94f, 0.98f), false, true);
    static const irr::u32 palette[10] = {0xFFFFFFFF, 0xFFF4E3B0, 0xFFFCD34D, 0xFF4ADE80, 0xFF2DD4BF,
                                         0xFF60A5FA, 0xFFC084FC, 0xFFF87171, 0xFF9CA3AF, 0xFF101014};
    for (int i = 0; i < 10; ++i) {
        const irr::core::recti swatch = make_rect(x + 60 + i * 28, y + 140, 24, 24);
        const irr::u32 value = palette[i];
        const bool current = has && m_text_color.count(m_selected_block) && m_text_color.at(m_selected_block) == value;
        draw_panel(swatch, irr::video::SColor(value), current ? color_f(0.99f, 0.86f, 0.30f) : color_f(0.40f, 0.48f, 0.60f),
                   current ? 3 : 1, true);
        m_click_zones.push_back(ClickZone{swatch, [this, value]() {
            if (m_selected_block.empty()) return;
            m_text_color[m_selected_block] = value;
            save_layout_settings();
        }, nullptr, nullptr});
    }
    make_button(make_rect(x + 344, y + 140, 70, 24), "Обычный", blue, [this]() {
        m_text_color.erase(m_selected_block);
        save_layout_settings();
    }, m_font_11, !has || !m_text_color.count(m_selected_block));
    make_button(make_rect(x + 420, y + 140, 150, 24), "Изменить надпись", blue, [this]() {
        m_text_block = m_selected_block;
        const auto own = m_text_name.find(m_text_block);
        m_text_buffer = own != m_text_name.end() ? own->second : m_default_label[m_text_block];
        m_text_editing = true;
    }, m_font_11, !has || !can_rename(m_selected_block));
    make_button(make_rect(x + 580, y + 140, 164, 24), "Вернуть надпись", blue, [this]() {
        m_text_name.erase(m_selected_block);
        save_layout_settings();
    }, m_font_11, !has || !m_text_name.count(m_selected_block));
    draw_text(m_font_11, "Размер:", make_rect(x + 16, y + 170, 52, 24), color_f(0.92f, 0.94f, 0.98f), false, true);
    static const int sizes[6] = {11, 14, 18, 24, 32, 0};
    const int current_size = m_text_size.count(m_selected_block) ? m_text_size.at(m_selected_block) : 0;
    for (int i = 0; i < 6; ++i) {
        const int value = sizes[i];
        make_button(make_rect(x + 72 + i * 40, y + 170, i == 5 ? 70 : 36, 24), value ? std::to_string(value) : std::string("Обычн."),
                    has && current_size == value ? color_f(0.99f, 0.86f, 0.30f) : blue, [this, value]() {
            if (value) m_text_size[m_selected_block] = value;
            else m_text_size.erase(m_selected_block);
            save_layout_settings();
        }, m_font_11, !has);
    }
    const int flags = m_text_style.count(m_selected_block) ? m_text_style.at(m_selected_block) : 0;
    const auto toggle_style = [this](int bit) {
        m_text_style[m_selected_block] ^= bit;
        save_layout_settings();
    };
    make_button(make_rect(x + 352, y + 170, 100, 24), (flags & 1) ? "[V] Жирный" : "Жирный", blue,
                [toggle_style]() { toggle_style(1); }, m_font_11, !has);
    make_button(make_rect(x + 458, y + 170, 100, 24), (flags & 2) ? "[V] Наклон" : "Наклон", blue,
                [toggle_style]() { toggle_style(2); }, m_font_11, !has);
    make_button(make_rect(x + 580, y + 170, 164, 24), "+ Добавить текст", color_f(0.24f, 0.80f, 0.50f),
                [this]() { add_note(); }, m_font_11);
    make_button(make_rect(x + 580, y + 26, 164, 109), "Готово", color_f(0.24f, 0.80f, 0.50f), [this]() {
        m_layout_edit = false;
        save_layout_settings();
    }, m_font_14);
}

void GameHUD::press_layout_editor(int x, int y) {
    commit_caption(); // a click finishes typing
    // The toolbar is on top of everything.
    for (auto it = m_click_zones.rbegin(); it != m_click_zones.rend(); ++it) {
        if (pt_in_rect(x, y, it->rect)) {
            if (it->on_lmb) it->on_lmb();
            return;
        }
    }
    for (const auto& br : m_blocking_rects) {
        if (pt_in_rect(x, y, br)) return;
    }
    // Resize handles first, then the smallest block under the mouse.
    std::string best;
    bool resize = false;
    int best_area = 0;
    bool best_window = false;
    for (const auto& entry : m_block_bounds) {
        if (!editable_now(entry.first) || m_deleted.count(entry.first)) continue;
        const irr::core::recti r = placed_block(entry.first);
        if (!pt_in_rect(x, y, r)) continue;
        const bool corner = x >= r.LowerRightCorner.X - 12 && y >= r.LowerRightCorner.Y - 12;
        const int area = r.getWidth() * r.getHeight();
        const bool in_window = entry.first.find('.') != std::string::npos;
        if (best.empty() || (in_window && !best_window) ||
            (in_window == best_window && ((corner && !resize) || (corner == resize && area < best_area)))) {
            best_window = in_window;
            best = entry.first;
            resize = corner;
            best_area = area;
        }
    }
    m_click_action = nullptr;
    for (const auto& target : m_window_buttons) {
        const irr::core::position2di at = block_point(target.block, x, y);
        if (pt_in_rect(at.X, at.Y, target.rect)) m_click_action = target.action;
    }
    m_edit_mouse_x = x;
    m_edit_mouse_y = y;
    m_selected_block = best;
    if (best.empty()) return;
    m_edit_block = best;
    m_edit_resize = resize;
    m_edit_mouse_x = x;
    m_edit_mouse_y = y;
    m_edit_start = m_layout.count(best) ? m_layout.at(best) : BlockLayout{};
}

void GameHUD::drag_layout_editor(int x, int y) {
    if (m_edit_block.empty() || !m_lmb_down || !m_block_bounds.count(m_edit_block)) return;
    const irr::core::recti n = m_block_bounds.at(m_edit_block);
    const std::string parent = parent_block(m_edit_block);
    const Xform up = parent.empty() ? Xform{} : own_transform(parent);
    BlockLayout l = m_edit_start;
    // A shaky click on a menu button must not move the menu.
    if (m_click_action && std::abs(x - m_edit_mouse_x) < 5 && std::abs(y - m_edit_mouse_y) < 5) return;
    const float mx = static_cast<float>(x - m_edit_mouse_x) / up.sx, my = static_cast<float>(y - m_edit_mouse_y) / up.sy;
    if (mx == 0.0f && my == 0.0f) return;
    if (m_edit_resize) {
        l.sx = clampf(m_edit_start.sx + mx / static_cast<float>(std::max(1, n.getWidth())), 0.4f, 3.0f);
        l.sy = clampf(m_edit_start.sy + my / static_cast<float>(std::max(1, n.getHeight())), 0.4f, 3.0f);
    } else {
        const irr::core::dimension2du screen = m_driver->getScreenSize();
        l.dx = clampf(m_edit_start.dx + mx, -static_cast<float>(screen.Width), static_cast<float>(screen.Width));
        l.dy = clampf(m_edit_start.dy + my, -static_cast<float>(screen.Height), static_cast<float>(screen.Height));
        if (parent.empty()) {
            // At least a corner of a panel always stays on screen.
            l.dx = clampf(l.dx, static_cast<float>(40 - n.UpperLeftCorner.X - n.getWidth()),
                          static_cast<float>(static_cast<int>(screen.Width) - 40 - n.UpperLeftCorner.X));
            l.dy = clampf(l.dy, static_cast<float>(-n.UpperLeftCorner.Y),
                          static_cast<float>(static_cast<int>(screen.Height) - 30 - n.UpperLeftCorner.Y));
        }
    }
    m_layout[m_edit_block] = l;
}

void GameHUD::nudge_selected(int dx, int dy) {
    if (m_selected_block.empty() || !m_block_bounds.count(m_selected_block)) return;
    const std::string parent = parent_block(m_selected_block);
    const Xform up = parent.empty() ? Xform{} : own_transform(parent);
    BlockLayout& l = m_layout[m_selected_block];
    l.dx += static_cast<float>(dx) / up.sx;
    l.dy += static_cast<float>(dy) / up.sy;
    save_layout_settings();
}

// Everything the player has set up lives in one folder that can be zipped and shared.
void GameHUD::export_ui_setup() {
    namespace fs = std::filesystem;
    save_layout_settings();
    save_theme_settings();
    std::error_code ec;
    fs::remove_all("ui_export", ec);
    fs::create_directories("ui_export", ec);
    bool ok = !ec;
    for (const char* name : {"ui_layout.ini", "theme_settings.ini"}) {
        fs::copy_file(name, fs::path("ui_export") / name, fs::copy_options::overwrite_existing, ec);
        if (ec) ok = false;
    }
    if (fs::exists("user_theme", ec)) {
        fs::copy("user_theme", "ui_export/user_theme", fs::copy_options::recursive, ec);
        if (ec) ok = false;
    }
    m_toast_text = ok ? "Расстановка сохранена в папку ui_export рядом с игрой" : "Не удалось сохранить расстановку";
    m_toast_timer = 3.2f;
}

void GameHUD::import_ui_setup() {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!fs::exists("ui_export/ui_layout.ini", ec)) {
        m_toast_text = "Положите папку ui_export рядом с игрой";
        m_toast_timer = 3.2f;
        return;
    }
    bool ok = true;
    if (fs::exists("ui_export/user_theme", ec)) {
        fs::copy("ui_export/user_theme", "user_theme", fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
        if (ec) ok = false;
    }
    for (const char* name : {"ui_layout.ini", "theme_settings.ini"}) {
        fs::copy_file(fs::path("ui_export") / name, name, fs::copy_options::overwrite_existing, ec);
        if (ec) ok = false;
    }
    std::vector<std::string> ids;
    for (const auto& e : m_theme_files) ids.push_back(e.first);
    m_layout.clear();
    m_hidden.clear();
    m_deleted.clear();
    m_alpha.clear();
    m_text_color.clear();
    m_text_name.clear();
    m_notes.clear();
    m_text_size.clear();
    m_text_style.clear();
    m_theme_files.clear();
    m_bg_opacity = m_button_opacity = 1.0f;
    load_theme_settings(); // also reads the layout
    for (const auto& e : m_theme_files) ids.push_back(e.first);
    for (const auto& id : ids) invalidate_theme_texture(id);
    m_toast_text = ok ? "Расстановка загружена из ui_export" : "Расстановка загружена не полностью";
    m_toast_timer = 3.2f;
}

const char* GameHUD::window_prefix(HudModal modal) {
    switch (modal) {
        case HudModal::Inventory: return "inv";
        case HudModal::Talents: return "tal";
        case HudModal::Spellbook: return "book";
        case HudModal::QuestLog: return "qlog";
        case HudModal::QuestGiver: return "qgiv";
        case HudModal::WorldMap: return "map";
        case HudModal::Shop: return "shop";
        case HudModal::FishingTrainer: return "fish";
        case HudModal::StableMaster: return "stable";
        case HudModal::Settings: return "set";
        default: return nullptr;
    }
}

void GameHUD::edit_open(HudModal window) {
    // The same button again closes the window and leaves only the panels.
    const bool close = m_edit_inventory && m_modal == window;
    m_modal = close ? HudModal::None : window;
    m_edit_inventory = !close;
    if (!close) m_edit_prefix = window_prefix(window);
    m_selected_block.clear();
    m_edit_block.clear();
}

bool GameHUD::in_reset_scope(const std::string& id) const {
    return editable_now(id) && (id.find('.') != std::string::npos) == m_edit_inventory;
}

// Captions added by the player; "scope" is a window prefix or empty for the screen panels.
void GameHUD::draw_notes(const std::string& scope) {
    const irr::core::dimension2du screen = m_driver->getScreenSize();
    const int cx = static_cast<int>(screen.Width / 2), cy = static_cast<int>(screen.Height / 2);
    for (const auto& note : m_notes) {
        const size_t dot = note.first.find('.');
        if ((dot == std::string::npos ? std::string() : note.first.substr(0, dot)) != scope) continue;
        begin_block(note.first);
        draw_text(m_font_18, label_text("Новый текст"), make_rect(cx + note.second.first - 160, cy + note.second.second - 22, 320, 44),
                  color_f(0.98f, 0.95f, 0.86f), true, true);
    }
    end_block();
}

void GameHUD::add_note() {
    const std::string scope = m_edit_inventory ? m_edit_prefix + "." : std::string();
    std::string id;
    for (int n = 1; id.empty() || m_notes.count(id); ++n) id = scope + "note" + std::to_string(n);
    m_notes[id] = {0, 0};
    m_selected_block = id;
    m_text_block = id;
    m_default_label[id] = "Новый текст";
    m_text_buffer.clear();
    m_text_editing = true;
    save_layout_settings();
}

void GameHUD::edit_next_window() {
    static const HudModal modals[kEditWindowCount] = {
        HudModal::Inventory, HudModal::Talents, HudModal::Spellbook, HudModal::QuestLog, HudModal::QuestGiver,
        HudModal::WorldMap, HudModal::Shop, HudModal::FishingTrainer, HudModal::StableMaster, HudModal::Settings};
    int next = 0;
    for (int i = 0; i < kEditWindowCount; ++i) if (m_edit_prefix == kEditWindows[i].prefix) next = (i + 1) % kEditWindowCount;
    m_edit_prefix = kEditWindows[next].prefix;
    m_modal = modals[next];
    m_edit_inventory = true;
    m_selected_block.clear();
    m_edit_block.clear();
}

bool GameHUD::is_protected(const std::string& id) {
    const auto ends = [&id](const char* tail) {
        const std::string t = tail;
        return id.size() >= t.size() && id.compare(id.size() - t.size(), t.size(), t) == 0;
    };
    // The settings window is the way into the editor, nothing in it can be removed.
    if (id.find("note") != std::string::npos) return false;
    return ends(".window") || ends(".close") || id.rfind("set.", 0) == 0;
}

bool GameHUD::can_rename(const std::string& id) {
    if (id.find("note") != std::string::npos || id.find(".tab") != std::string::npos) return id != "inv.tabs";
    if (id.size() > 6 && id.rfind(".title") == id.size() - 6) return id != "tal.title"; // talents: the title changes with the tab
    return id == "inv.bag_title" || id == "inv.hint" || id == "inv.autoloot" ||
           id == "inv.collect" || id == "inv.shop" || id.rfind("inv.eq.", 0) == 0;
}

std::string GameHUD::label_text(const std::string& original) {
    m_default_label[m_block_id] = original;
    if (m_layout_edit && m_text_editing && m_text_block == m_block_id) return m_text_buffer + "_";
    const auto own = m_text_name.find(m_block_id);
    return own == m_text_name.end() ? original : own->second;
}

void GameHUD::commit_caption() {
    if (!m_text_editing) return;
    m_text_editing = false;
    const auto def = m_default_label.find(m_text_block);
    if (m_text_buffer.empty() || (def != m_default_label.end() && def->second == m_text_buffer)) m_text_name.erase(m_text_block);
    else m_text_name[m_text_block] = m_text_buffer;
    save_layout_settings();
}

void GameHUD::type_caption(const irr::SEvent& event) {
    const irr::EKEY_CODE kc = event.KeyInput.Key;
    if (kc == irr::KEY_ESCAPE) { m_text_editing = false; return; }
    if (kc == irr::KEY_RETURN) { commit_caption(); return; }
    if (kc == irr::KEY_BACK) {
        // Remove one whole UTF-8 character.
        while (!m_text_buffer.empty()) {
            const unsigned char last = static_cast<unsigned char>(m_text_buffer.back());
            m_text_buffer.pop_back();
            if ((last & 0xC0) != 0x80) break;
        }
        return;
    }
    if (m_text_buffer.size() > 80) return;
#ifdef _WIN32
    // Ask Windows for the character, so the Russian layout works.
    BYTE state[256] = {};
    if (!GetKeyboardState(state)) return;
    wchar_t typed[8] = {};
    const int count = ToUnicodeEx(static_cast<UINT>(kc), MapVirtualKeyW(static_cast<UINT>(kc), 0), state, typed, 8, 0,
                                  GetKeyboardLayout(0));
    if (count != 1 || typed[0] < 32 || typed[0] == 127) return;
    char utf8[8] = {};
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, typed, 1, utf8, 8, nullptr, nullptr);
    m_text_buffer.append(utf8, static_cast<size_t>(std::max(0, bytes)));
#else
    const wchar_t ch = event.KeyInput.Char;
    if (ch >= 32 && ch < 127) m_text_buffer.push_back(static_cast<char>(ch));
#endif
}

void GameHUD::load_layout_settings() {
    std::ifstream in("ui_layout.ini");
    std::string key;
    while (in >> key) {
        if (key == "opacity") {
            in >> m_bg_opacity >> m_button_opacity;
            m_bg_opacity = clampf(m_bg_opacity, 0.1f, 1.0f);
            m_button_opacity = clampf(m_button_opacity, 0.1f, 1.0f);
        } else if (key == "hidden") {
            std::string id;
            if (in >> id && !is_protected(id)) m_hidden[id] = true;
        } else if (key == "deleted") {
            std::string id;
            if (in >> id && !is_protected(id)) m_deleted[id] = true;
        } else if (key == "color") {
            std::string id;
            irr::u32 value = 0;
            if (in >> id >> value) m_text_color[id] = value;
        } else if (key == "text") {
            std::string id, value;
            if (in >> id >> std::quoted(value) && can_rename(id)) m_text_name[id] = value;
        } else if (key == "note") {
            std::string id;
            int nx = 0, ny = 0;
            if (in >> id >> nx >> ny) m_notes[id] = {nx, ny};
        } else if (key == "size") {
            std::string id;
            int size = 0;
            if (in >> id >> size) m_text_size[id] = size;
        } else if (key == "style") {
            std::string id;
            int style = 0;
            if (in >> id >> style) m_text_style[id] = style;
        } else if (key == "alpha") {
            std::string id;
            float a = 1.0f;
            if (in >> id >> a) m_alpha[id] = clampf(a, 0.1f, 1.0f);
        } else if (key == "block") {
            std::string id;
            BlockLayout l;
            if (in >> id >> l.dx >> l.dy >> l.sx >> l.sy) {
                l.sx = clampf(l.sx, 0.4f, 3.0f);
                l.sy = clampf(l.sy, 0.4f, 3.0f);
                m_layout[id] = l;
            }
        }
    }
}

void GameHUD::save_layout_settings() const {
    std::ofstream out("ui_layout.ini", std::ios::trunc);
    if (!out) return;
    out << "opacity " << m_bg_opacity << " " << m_button_opacity << "\n";
    for (const auto& e : m_hidden) out << "hidden " << e.first << "\n";
    for (const auto& e : m_deleted) out << "deleted " << e.first << "\n";
    for (const auto& e : m_text_color) out << "color " << e.first << " " << e.second << "\n";
    for (const auto& e : m_text_name) out << "text " << e.first << " " << std::quoted(e.second) << "\n";
    for (const auto& e : m_notes) out << "note " << e.first << " " << e.second.first << " " << e.second.second << "\n";
    for (const auto& e : m_text_size) out << "size " << e.first << " " << e.second << "\n";
    for (const auto& e : m_text_style) out << "style " << e.first << " " << e.second << "\n";
    for (const auto& e : m_alpha) out << "alpha " << e.first << " " << e.second << "\n";
    for (const auto& e : m_layout) out << "block " << e.first << " " << e.second.dx << " " << e.second.dy << " " << e.second.sx << " " << e.second.sy << "\n";
}

void GameHUD::render_world_nameplates(int sw, int sh) {
    if (!m_smgr || !m_world) return;
    irr::scene::ICameraSceneNode* cam = m_smgr->getActiveCamera();
    if (!cam) return;
    irr::scene::ISceneCollisionManager* coll = m_smgr->getSceneCollisionManager();
    if (!coll) return;

    const irr::core::vector3df cam_pos = cam->getAbsolutePosition();
    irr::core::vector3df cam_fwd = cam->getTarget() - cam_pos;
    if (cam_fwd.getLengthSQ() < 0.001f) return;
    cam_fwd.normalize();

    const irr::core::vector3df ppos = m_world->get_player_pos();

    // Player floating nameplate
    {
        const irr::core::vector3df np_pos = ppos + irr::core::vector3df(0.0f, 2.35f, 0.0f);
        if ((np_pos - cam_pos).dotProduct(cam_fwd) > 0.4f) {
            const irr::core::position2di sp = coll->getScreenCoordinatesFrom3DPosition(np_pos, cam);
            if (sp.X > -80 && sp.X < sw + 80 && sp.Y > 10 && sp.Y < sh - 20) {
                char buf[64];
                snprintf(buf, sizeof(buf), "Некромант\n<Ур. %d>", m_world->get_level());
                const std::vector<std::string> lines = split_lines(buf);
                draw_text(m_font_14, lines[0], make_rect(sp.X - 90, sp.Y - 30, 180, 16), color_f(0.32f, 0.96f, 0.56f), true, true, true);
                draw_text(m_font_11, lines[1], make_rect(sp.X - 90, sp.Y - 15, 180, 14), color_f(0.68f, 0.96f, 0.78f), true, true, true);
            }
        }
    }

    // Quartermaster Morgain NPC nameplate
    {
        const irr::core::vector3df mpos = m_world->get_merchant_pos();
        const float d_sq = (mpos - ppos).getLengthSQ();
        if (d_sq < 26.0f * 26.0f) {
            const irr::core::vector3df np_pos = mpos + irr::core::vector3df(0.0f, 2.45f, 0.0f);
            if ((np_pos - cam_pos).dotProduct(cam_fwd) > 0.4f) {
                const irr::core::position2di sp = coll->getScreenCoordinatesFrom3DPosition(np_pos, cam);
                if (sp.X > -120 && sp.X < sw + 120 && sp.Y > 10 && sp.Y < sh - 20) {
                    draw_text(m_font_14, "Интендант Моргрейн", make_rect(sp.X - 120, sp.Y - 30, 240, 16), color_f(0.99f, 0.86f, 0.36f), true, true, true);
                    draw_text(m_font_11, "<Торговец и Заточка · ЛКМ>", make_rect(sp.X - 120, sp.Y - 14, 240, 14), color_f(0.28f, 0.88f, 0.98f), true, true, true);
                }
            }
        }
    }

    // Quest Giver NPC nameplate + floating !/? marker
    {
        const irr::core::vector3df qpos = m_world->get_quest_npc_pos();
        const float d_sq = (qpos - ppos).getLengthSQ();
        if (d_sq < 32.0f * 32.0f) {
            const irr::core::vector3df np_pos = qpos + irr::core::vector3df(0.0f, 2.55f, 0.0f);
            if ((np_pos - cam_pos).dotProduct(cam_fwd) > 0.4f) {
                const irr::core::position2di sp = coll->getScreenCoordinatesFrom3DPosition(np_pos, cam);
                if (sp.X > -140 && sp.X < sw + 140 && sp.Y > 24 && sp.Y < sh - 20) {
                    const int marker = m_world->get_quest_npc_marker_state();
                    if (marker == 1 || marker == 2 || marker == 3) {
                        const float bob = std::sin(m_ui_time * 3.6f) * 3.5f;
                        const int my = sp.Y - 56 + static_cast<int>(std::lround(bob));
                        const irr::video::SColor badge_bg = (marker == 2)
                            ? color_f(0.18f, 0.56f, 0.24f, 0.95f)
                            : ((marker == 1) ? color_f(0.76f, 0.52f, 0.08f, 0.95f) : color_f(0.26f, 0.30f, 0.38f, 0.90f));
                        const irr::video::SColor badge_bd = (marker == 2)
                            ? color_f(0.42f, 0.99f, 0.54f)
                            : ((marker == 1) ? color_f(0.99f, 0.88f, 0.30f) : color_f(0.68f, 0.74f, 0.84f));
                        draw_circle_filled(sp.X, my + 12, 13, badge_bg);
                        draw_circle_outline(sp.X, my + 12, 13, badge_bd, 20);
                        draw_text(m_font_18, (marker == 1) ? "!" : "?", make_rect(sp.X - 14, my, 28, 24),
                                  (marker == 3) ? color_f(0.84f, 0.88f, 0.94f) : color_f(1.0f, 0.96f, 0.72f), true, true, true);
                    }
                    draw_text(m_font_14, "Хранитель Заветов", make_rect(sp.X - 120, sp.Y - 30, 240, 16), color_f(0.28f, 0.94f, 0.86f), true, true, true);
                    draw_text(m_font_11, "<Наставник квестов · ЛКМ>", make_rect(sp.X - 120, sp.Y - 14, 240, 14), color_f(0.99f, 0.86f, 0.42f), true, true, true);
                }
            }
        }
    }

    // Angler Trainer NPC nameplate + floating icon badge
    {
        const irr::core::vector3df apos = m_world->get_angler_npc_pos();
        const float d_sq = (apos - ppos).getLengthSQ();
        if (d_sq < 32.0f * 32.0f) {
            const irr::core::vector3df np_pos = apos + irr::core::vector3df(0.0f, 2.55f, 0.0f);
            if ((np_pos - cam_pos).dotProduct(cam_fwd) > 0.4f) {
                const irr::core::position2di sp = coll->getScreenCoordinatesFrom3DPosition(np_pos, cam);
                if (sp.X > -140 && sp.X < sw + 140 && sp.Y > 24 && sp.Y < sh - 20) {
                    const float bob = std::sin(m_ui_time * 3.1f + 0.8f) * 3.0f;
                    const int my = sp.Y - 56 + static_cast<int>(std::lround(bob));
                    const bool both_learned = m_world->has_learned_fishing() && m_world->has_learned_raft();
                    if (!both_learned) {
                        draw_circle_filled(sp.X, my + 12, 13, color_f(0.08f, 0.26f, 0.42f, 0.95f));
                        draw_circle_outline(sp.X, my + 12, 13, color_f(0.32f, 0.86f, 0.98f), 20);
                        draw_icon(get_ability_icon("fishing_rod", color_f(0.22f, 0.82f, 0.96f)),
                                  make_rect(sp.X - 9, my + 3, 18, 18));
                    }
                    draw_text(m_font_14, "Старый Рыболов", make_rect(sp.X - 120, sp.Y - 30, 240, 16), color_f(0.38f, 0.88f, 0.99f), true, true, true);
                    draw_text(m_font_11, "<Рыбалка и Плот · ЛКМ>", make_rect(sp.X - 120, sp.Y - 14, 240, 14), color_f(0.99f, 0.86f, 0.42f), true, true, true);
                }
            }
        }
    }

    // Stable Master NPC nameplate + floating horse icon badge
    {
        const irr::core::vector3df spos = m_world->get_stable_npc_pos();
        const float d_sq = (spos - ppos).getLengthSQ();
        if (d_sq < 32.0f * 32.0f) {
            const irr::core::vector3df np_pos = spos + irr::core::vector3df(0.0f, 2.55f, 0.0f);
            if ((np_pos - cam_pos).dotProduct(cam_fwd) > 0.4f) {
                const irr::core::position2di sp = coll->getScreenCoordinatesFrom3DPosition(np_pos, cam);
                if (sp.X > -140 && sp.X < sw + 140 && sp.Y > 24 && sp.Y < sh - 20) {
                    const float bob = std::sin(m_ui_time * 3.0f + 1.4f) * 3.0f;
                    const int my = sp.Y - 56 + static_cast<int>(std::lround(bob));
                    const bool all_bought = m_world->has_learned_draft_horse() &&
                                            m_world->has_learned_skeleton_horse() &&
                                            m_world->has_learned_winged_lion();
                    if (!all_bought) {
                        draw_circle_filled(sp.X, my + 12, 13, color_f(0.28f, 0.18f, 0.06f, 0.95f));
                        draw_circle_outline(sp.X, my + 12, 13, color_f(0.96f, 0.76f, 0.30f), 20);
                        draw_icon(get_ability_icon("mount_winged_lion", color_f(0.98f, 0.78f, 0.24f)),
                                  make_rect(sp.X - 9, my + 3, 18, 18));
                    }
                    draw_text(m_font_14, "Конюх", make_rect(sp.X - 120, sp.Y - 30, 240, 16), color_f(0.98f, 0.80f, 0.34f), true, true, true);
                    draw_text(m_font_11, "<Скакуны · 10–15 зол. · ЛКМ>", make_rect(sp.X - 120, sp.Y - 14, 240, 14), color_f(0.99f, 0.90f, 0.56f), true, true, true);
                }
            }
        }
    }

    // Nearby enemies nameplates
    const EnemyUnit* sel = m_world->get_selected_target();
    const auto& enemies = m_world->get_enemies();
    for (int e_idx : m_world->get_active_enemy_indices()) {
        if (e_idx < 0 || e_idx >= static_cast<int>(enemies.size())) continue;
        const EnemyUnit& e = enemies[static_cast<size_t>(e_idx)];
        if (e.dead || e.is_culled) continue;
        const float max_d = (e.is_boss || e.is_miniboss) ? 55.0f : 36.0f;
        if ((e.pos - ppos).getLengthSQ() > max_d * max_d) continue;

        const irr::core::vector3df head_pos = e.pos + irr::core::vector3df(0.0f, e.target_height + e.hover_offset + 0.55f, 0.0f);
        if ((head_pos - cam_pos).dotProduct(cam_fwd) <= 0.5f) continue;

        const irr::core::position2di sp = coll->getScreenCoordinatesFrom3DPosition(head_pos, cam);
        if (sp.X < -100 || sp.X > sw + 100 || sp.Y < 16 || sp.Y > sh - 40) continue;

        if (e.curse_timer > 0.0f) {
            const float pulse = 0.5f + 0.5f * std::sin(m_ui_time * 5.2f);
            const int icon_sz = 26;
            const int cx = sp.X;
            const int cy = std::max(18, sp.Y - 36);
            draw_circle_filled(cx, cy, 15, color_f(0.46f, 0.14f, 0.68f, 0.36f + 0.24f * pulse));
            draw_circle_outline(cx, cy, 15, color_f(0.64f, 0.96f, 0.28f, 0.72f + 0.24f * pulse), 20);
            draw_icon(get_ability_icon("curse_debuff_world", color_f(0.64f, 0.96f, 0.28f)),
                      make_rect(cx - icon_sz / 2, cy - icon_sz / 2, icon_sz, icon_sz));
            char cbuf[16];
            snprintf(cbuf, sizeof(cbuf), "%dс", std::max(1, static_cast<int>(std::ceil(e.curse_timer))));
            const irr::core::recti tbadge(cx + 12, cy - 7, cx + 38, cy + 7);
            draw_panel(tbadge, color_f(0.10f, 0.04f, 0.14f, 0.92f), color_f(0.62f, 0.94f, 0.28f), 1);
            draw_text(m_font_11, cbuf, tbadge, color_f(0.86f, 1.0f, 0.62f), true, true);
        }

        const bool is_sel = (sel && sel->id == e.id);
        char lbl[96];
        snprintf(lbl, sizeof(lbl), "%s <Ур. %d>", e.enemy_name.c_str(), e.mob_level);
        const irr::video::SColor name_col = (e.is_boss || e.is_miniboss) ? color_f(1.0f, 0.78f, 0.24f) : color_f(0.98f, 0.42f, 0.36f);
        draw_text(m_font_11, lbl, make_rect(sp.X - 110, sp.Y - 22, 220, 14), name_col, true, true, true);

        const int bar_w = (e.is_boss || e.is_miniboss) ? 104 : 74;
        const int bar_h = (e.is_boss || e.is_miniboss) ? 8 : 6;
        const irr::video::SColor bcol = is_sel ? color_f(0.99f, 0.88f, 0.28f) : ((e.is_boss || e.is_miniboss) ? color_f(0.88f, 0.62f, 0.16f) : color_f(0.18f, 0.08f, 0.08f));
        const irr::video::SColor fill_c = (e.is_boss || e.is_miniboss) ? color_f(0.92f, 0.48f, 0.12f) : color_f(0.86f, 0.18f, 0.18f);
        draw_bar(make_rect(sp.X - bar_w / 2, sp.Y - 6, bar_w, bar_h), e.hp / std::max(1.0f, e.max_hp),
                 fill_c, color_f(0.06f, 0.04f, 0.05f, 0.88f), bcol, "", nullptr);
    }

    // Loot pickups labels
    for (const auto& lp : m_world->get_pickups()) {
        if (lp.collected) continue;
        if ((lp.pos - ppos).getLengthSQ() > 28.0f * 28.0f) continue;
        const irr::core::vector3df top = lp.pos + irr::core::vector3df(0.0f, 1.0f, 0.0f);
        if ((top - cam_pos).dotProduct(cam_fwd) <= 0.5f) continue;
        const irr::core::position2di sp = coll->getScreenCoordinatesFrom3DPosition(top, cam);
        if (sp.X < -100 || sp.X > sw + 100 || sp.Y < 16 || sp.Y > sh - 40) continue;
        draw_text(m_font_11, lp.label, make_rect(sp.X - 95, sp.Y - 12, 190, 14), lp.color, true, true, true);
    }

    // Floating combat damage numbers
    for (const auto& ft : m_world->get_floating_texts()) {
        const float dur = std::max(0.1f, ft.duration);
        const float prog = clampf(ft.age / dur, 0.0f, 1.0f);
        const irr::core::vector3df wp = ft.world_pos + irr::core::vector3df(ft.drift_x * prog, ft.age * 1.45f, 0.0f);
        if ((wp - cam_pos).dotProduct(cam_fwd) <= 0.35f) continue;
        const irr::core::position2di sp = coll->getScreenCoordinatesFrom3DPosition(wp, cam);
        if (sp.X < -80 || sp.X > sw + 80 || sp.Y < 8 || sp.Y > sh - 20) continue;

        irr::u32 alpha = 255;
        if (prog > 0.65f) {
            alpha = static_cast<irr::u32>(clampi(static_cast<int>(std::lround(255.0f * (1.0f - (prog - 0.65f) / 0.35f))), 0, 255));
        }
        if (alpha == 0) continue;
        const irr::video::SColor col(alpha, ft.color.getRed(), ft.color.getGreen(), ft.color.getBlue());
        irr::gui::IGUIFont* f = ft.is_crit ? m_font_18 : m_font_14;
        draw_text(f, ft.text, make_rect(sp.X - 80, sp.Y - 16, 160, 28), col, true, true, true);
    }
}

void GameHUD::render_player_and_target_frames(int, int sh) {
    auto R = [](int x, int y, int w, int h) { return make_rect(static_cast<int>(std::lround(x * 0.9f)), static_cast<int>(std::lround(y * 0.9f)), static_cast<int>(std::lround(w * 0.9f)), static_cast<int>(std::lround(h * 0.9f))); };
    // Player Unit Frame (top-left)
    begin_block("player");
    const irr::core::recti pf = R(14, 14, 276, 78);
    const bool player_skin = m_theme_files.count("hud_player") != 0 && get_skin_texture("hud_player") != nullptr;
    if (!player_skin) draw_panel(pf, color_f(0.06f, 0.07f, 0.11f, 0.92f), color_f(0.68f, 0.54f, 0.24f), 2);
    m_blocking_rects.push_back(pf);

    if (!player_skin) draw_panel(R(22, 22, 58, 58), color_f(0.04f, 0.05f, 0.08f), color_f(0.86f, 0.68f, 0.28f), 2);
    irr::video::ITexture* player_portrait = m_world->get_player_portrait_tex();
    if (!player_portrait) player_portrait = get_portrait_texture("necro");
    draw_icon(player_portrait, R(24, 24, 54, 54), irr::video::SColor(255, 255, 255, 255), nullptr, false);

    if (player_skin) draw_hud_skin("hud_player", pf);
    else if (irr::video::ITexture* corner = get_skin_texture("corner")) draw_icon(corner, R(8, 8, 30, 30));
    const irr::core::recti lvl_box = R(18, 60, 24, 24);
    if (!player_skin) draw_panel(lvl_box, color_f(0.09f, 0.08f, 0.11f, 0.98f), color_f(0.92f, 0.72f, 0.26f), 2);
    draw_text(m_font_11, std::to_string(m_world->get_level()), lvl_box, color_f(0.99f, 0.88f, 0.42f), true, true);

    char name_buf[96];
    if (m_world->get_level() >= m_world->get_max_level()) {
        snprintf(name_buf, sizeof(name_buf), "Некромант *");
    } else {
        snprintf(name_buf, sizeof(name_buf), "Некромант · Убито: %d", m_world->get_kills());
    }
    draw_text(m_font_11, name_buf, R(88, 20, 194, 18), color_f(0.98f, 0.86f, 0.44f), false, true);

    char hp_buf[64], mp_buf[64];
    snprintf(hp_buf, sizeof(hp_buf), "%d / %d", static_cast<int>(std::lround(m_world->get_hp())), static_cast<int>(std::lround(m_world->get_max_hp())));
    snprintf(mp_buf, sizeof(mp_buf), "%d / %d", static_cast<int>(std::lround(m_world->get_mana())), static_cast<int>(std::lround(m_world->get_max_mana())));

    draw_bar(R(88, 41, 192, 19), m_world->get_hp() / std::max(1.0f, m_world->get_max_hp()),
             color_f(0.14f, 0.72f, 0.24f), color_f(0.05f, 0.07f, 0.11f, 0.92f), color_f(0.32f, 0.46f, 0.34f), hp_buf, m_font_11);
    draw_bar(R(88, 63, 192, 16), m_world->get_mana() / std::max(1.0f, m_world->get_max_mana()),
             color_f(0.12f, 0.45f, 0.90f), color_f(0.05f, 0.07f, 0.11f, 0.92f), color_f(0.26f, 0.38f, 0.56f), mp_buf, m_font_11);
    m_click_zones.push_back(ClickZone{
        pf,
        [this]() { if (m_world) m_world->select_self(); },
        nullptr,
        nullptr
    });

    begin_block("target");
    // Unified Target Unit Frame (Enemy, own Minion, friendly NPC, or Self)
    auto truncate_utf8 = [this](std::string s, const irr::core::recti& box) {
        if (!m_font_11 || s.empty()) return s;
        const irr::u32 max_w = static_cast<irr::u32>(std::max(24, box.getWidth()));
        if (m_font_11->getDimension(to_irr_wstr(s).c_str()).Width <= max_w) return s;
        while (!s.empty()) {
            while (!s.empty() && (static_cast<unsigned char>(s.back()) & 0xC0) == 0x80) {
                s.pop_back();
            }
            if (!s.empty()) s.pop_back();
            if (s.empty() || m_font_11->getDimension(to_irr_wstr(s + "...").c_str()).Width <= max_w) {
                break;
            }
        }
        if (!s.empty()) s += "...";
        return s;
    };

    const TargetKind tkind = m_world->get_selected_target_kind();
    const irr::core::recti tf = R(304, 14, 272, 78);
    const bool target_skin = m_theme_files.count("hud_target") != 0 && get_skin_texture("hud_target") != nullptr;
    if (target_skin) {
        irr::video::ITexture* face = nullptr;
        bool has_target = false;
        if (tkind == TargetKind::Enemy) {
            if (const EnemyUnit* e = m_world->get_selected_target()) {
                const bool boss = e->is_boss || e->is_miniboss;
                face = m_world->get_monster_portrait_tex(e->variant_id, boss);
                if (!face) face = get_portrait_texture(boss ? "boss" : "enemy");
                has_target = true;
            }
        } else if (tkind == TargetKind::Minion) {
            if (const MinionUnit* mu = m_world->get_selected_minion()) {
                face = m_world->get_minion_portrait_tex(mu->unit_type);
                if (!face) face = get_ability_icon("summon_" + mu->unit_type, color_f(0.18f, 0.83f, 0.75f));
                has_target = true;
            }
        } else if (tkind == TargetKind::Npc) {
            const NpcTargetInfo info = m_world->get_selected_npc_info();
            if (!info.id.empty()) {
                face = m_world->get_npc_portrait_tex(info.id);
                if (!face) face = get_portrait_texture("lich");
                has_target = true;
            }
        } else if (tkind == TargetKind::Self) {
            face = m_world->get_player_portrait_tex();
            if (!face) face = get_portrait_texture("necro");
            has_target = true;
        }
        if (has_target) {
            if (face) draw_icon(face, R(514, 24, 52, 52), irr::video::SColor(255, 255, 255, 255), nullptr, false);
            draw_hud_skin("hud_target", tf);
        }
    }
    if (tkind == TargetKind::Enemy) {
        if (const EnemyUnit* tgt = m_world->get_selected_target()) {
            const bool is_b = (tgt->is_boss || tgt->is_miniboss);
            if (!target_skin) draw_panel(tf, color_f(0.08f, 0.06f, 0.08f, 0.92f),
                       is_b ? color_f(0.96f, 0.72f, 0.22f) : color_f(0.76f, 0.34f, 0.24f), 2);
            m_blocking_rects.push_back(tf);

            std::string tier_tag;
            irr::video::SColor tier_c = color_f(0.84f, 0.86f, 0.90f);
            if (tgt->tier == "boss") { tier_tag = "БОСС"; tier_c = color_f(0.99f, 0.78f, 0.24f); }
            else if (tgt->tier == "miniboss") { tier_tag = "ЭЛ. БОСС"; tier_c = color_f(0.99f, 0.78f, 0.24f); }
            else if (tgt->tier == "elite") { tier_tag = "Элита"; tier_c = color_f(0.84f, 0.68f, 0.98f); }
            else if (tgt->tier == "heavy") { tier_tag = "Боец"; }

            const irr::core::recti name_r = R(314, 21, tier_tag.empty() ? 190 : 126, 18);
            draw_text(m_font_11, truncate_utf8(tgt->enemy_name, name_r), name_r, color_f(0.99f, 0.72f, 0.62f), false, true, true, &name_r);
            if (!tier_tag.empty()) {
                const irr::core::recti tier_r = R(444, 22, 62, 16);
                draw_text(m_font_11, tier_tag, tier_r, tier_c, true, true, true, &tier_r);
            }

            char thp_buf[64];
            snprintf(thp_buf, sizeof(thp_buf), "%d / %d", static_cast<int>(std::lround(std::max(0.0f, tgt->hp))),
                     static_cast<int>(std::lround(std::max(1.0f, tgt->max_hp))));
            draw_bar(R(314, 46, 190, 22), std::max(0.0f, tgt->hp) / std::max(1.0f, tgt->max_hp),
                     color_f(0.80f, 0.16f, 0.18f), color_f(0.06f, 0.04f, 0.06f, 0.92f), color_f(0.50f, 0.24f, 0.24f), thp_buf, m_font_11);

            if (!target_skin) draw_panel(R(512, 22, 56, 56), color_f(0.05f, 0.04f, 0.06f),
                       is_b ? color_f(0.96f, 0.72f, 0.22f) : color_f(0.82f, 0.34f, 0.28f), 2);
            irr::video::ITexture* target_portrait = m_world->get_monster_portrait_tex(tgt->variant_id, is_b);
            if (!target_portrait) target_portrait = get_portrait_texture(is_b ? "boss" : "enemy");
            if (!target_skin) draw_icon(target_portrait, R(514, 24, 52, 52), irr::video::SColor(255, 255, 255, 255), nullptr, false);

            const irr::core::recti t_lvl = R(546, 60, 24, 24);
            if (!target_skin) draw_panel(t_lvl, color_f(0.10f, 0.06f, 0.07f, 0.98f), color_f(0.92f, 0.72f, 0.26f), 2);
            draw_text(m_font_11, std::to_string(tgt->mob_level), t_lvl, color_f(0.99f, 0.86f, 0.42f), true, true);
        }
    } else if (tkind == TargetKind::Minion) {
        if (const MinionUnit* mu = m_world->get_selected_minion()) {
            std::string m_name = "Скелет-воин";
            std::string ab_id = "summon_minion";
            irr::video::SColor accent = color_f(0.18f, 0.83f, 0.75f);
            if (mu->unit_type == "tank") { m_name = "Скелет-танк"; ab_id = "summon_tank"; accent = color_f(0.22f, 0.74f, 0.97f); }
            else if (mu->unit_type == "mage") { m_name = "Скелет-маг"; ab_id = "summon_mage"; accent = color_f(0.75f, 0.52f, 0.99f); }
            else if (mu->unit_type == "crossbow") { m_name = "Арбалетчик"; ab_id = "summon_crossbow"; accent = color_f(0.20f, 0.83f, 0.60f); }
            else if (mu->unit_type == "cavalry") { m_name = "Всадник-копейщик"; ab_id = "summon_cavalry"; accent = color_f(0.69f, 0.55f, 1.0f); }
            const int pg = GameWorld::patrol_group_for_type(mu->unit_type) + 1;
            const std::string grp_tag = "Отр. " + std::to_string(pg);

            if (!target_skin) draw_panel(tf, color_f(0.05f, 0.08f, 0.11f, 0.92f), accent, 2);
            m_blocking_rects.push_back(tf);

            const irr::core::recti name_r = R(314, 21, 128, 18);
            draw_text(m_font_11, truncate_utf8(m_name, name_r), name_r, lighten_col(accent, 0.35f), false, true, true, &name_r);
            const irr::core::recti tag_r = R(444, 22, 62, 16);
            draw_text(m_font_11, grp_tag, tag_r, color_f(0.84f, 0.92f, 0.98f), true, true, true, &tag_r);

            char mhp_buf[64];
            snprintf(mhp_buf, sizeof(mhp_buf), "%d / %d", static_cast<int>(std::lround(std::max(0.0f, mu->hp))),
                     static_cast<int>(std::lround(std::max(1.0f, mu->max_hp))));
            draw_bar(R(314, 46, 190, 22), std::max(0.0f, mu->hp) / std::max(1.0f, mu->max_hp),
                     color_f(0.14f, 0.72f, 0.26f), color_f(0.05f, 0.07f, 0.10f, 0.92f), darken_col(accent, 0.25f), mhp_buf, m_font_11);

            if (!target_skin) draw_panel(R(512, 22, 56, 56), color_f(0.04f, 0.06f, 0.09f), accent, 2);
            irr::video::ITexture* m_portrait = m_world->get_minion_portrait_tex(mu->unit_type);
            if (m_portrait) {
                if (!target_skin) draw_icon(m_portrait, R(514, 24, 52, 52), irr::video::SColor(255, 255, 255, 255), nullptr, false);
            } else {
                if (!target_skin) draw_icon(get_ability_icon(ab_id, accent), R(514, 24, 52, 52));
            }
            const irr::core::recti t_lvl = R(546, 60, 24, 24);
            if (!target_skin) draw_panel(t_lvl, color_f(0.07f, 0.09f, 0.12f, 0.98f), color_f(0.92f, 0.72f, 0.26f), 2);
            draw_text(m_font_11, std::to_string(m_world->get_level()), t_lvl, color_f(0.99f, 0.86f, 0.42f), true, true);
        }
    } else if (tkind == TargetKind::Npc) {
        const NpcTargetInfo info = m_world->get_selected_npc_info();
        if (!info.id.empty()) {
            const irr::video::SColor gold = color_f(0.92f, 0.74f, 0.30f);
            if (!target_skin) draw_panel(tf, color_f(0.06f, 0.07f, 0.11f, 0.92f), gold, 2);
            m_blocking_rects.push_back(tf);

            const irr::core::recti name_r = R(314, 21, 132, 18);
            draw_text(m_font_11, truncate_utf8(info.name, name_r), name_r, color_f(0.99f, 0.90f, 0.56f), false, true, true, &name_r);
            const irr::core::recti role_r = R(444, 22, 62, 16);
            draw_text(m_font_11, "NPC", role_r, color_f(0.56f, 0.92f, 0.62f), true, true, true, &role_r);

            draw_bar(R(314, 46, 190, 22), 1.0f,
                     color_f(0.18f, 0.68f, 0.32f), color_f(0.05f, 0.07f, 0.10f, 0.92f), color_f(0.32f, 0.56f, 0.36f), info.role, m_font_11);

            if (!target_skin) draw_panel(R(512, 22, 56, 56), color_f(0.04f, 0.05f, 0.08f), gold, 2);
            irr::video::ITexture* n_portrait = m_world->get_npc_portrait_tex(info.id);
            if (!n_portrait) n_portrait = get_portrait_texture("lich");
            if (!target_skin) draw_icon(n_portrait, R(514, 24, 52, 52), irr::video::SColor(255, 255, 255, 255), nullptr, false);
        }
    } else if (tkind == TargetKind::Self) {
        const irr::video::SColor self_col = color_f(0.76f, 0.56f, 0.96f);
        if (!target_skin) draw_panel(tf, color_f(0.06f, 0.07f, 0.11f, 0.92f), self_col, 2);
        m_blocking_rects.push_back(tf);

        const irr::core::recti name_r = R(314, 20, 130, 18);
        draw_text(m_font_11, "Некромант", name_r, color_f(0.98f, 0.86f, 0.44f), false, true, true, &name_r);
        const irr::core::recti tag_r = R(444, 21, 62, 16);
        draw_text(m_font_11, "Вы", tag_r, lighten_col(self_col, 0.30f), true, true, true, &tag_r);

        draw_bar(R(314, 41, 190, 19), m_world->get_hp() / std::max(1.0f, m_world->get_max_hp()),
                 color_f(0.14f, 0.72f, 0.24f), color_f(0.05f, 0.07f, 0.11f, 0.92f), color_f(0.32f, 0.46f, 0.34f), hp_buf, m_font_11);
        draw_bar(R(314, 63, 190, 16), m_world->get_mana() / std::max(1.0f, m_world->get_max_mana()),
                 color_f(0.12f, 0.45f, 0.90f), color_f(0.05f, 0.07f, 0.11f, 0.92f), color_f(0.26f, 0.38f, 0.56f), mp_buf, m_font_11);

        if (!target_skin) draw_panel(R(512, 22, 56, 56), color_f(0.04f, 0.05f, 0.08f), color_f(0.86f, 0.68f, 0.28f), 2);
        if (!target_skin) draw_icon(player_portrait, R(514, 24, 52, 52), irr::video::SColor(255, 255, 255, 255), nullptr, false);

        const irr::core::recti t_lvl = R(546, 60, 24, 24);
        if (!target_skin) draw_panel(t_lvl, color_f(0.09f, 0.08f, 0.11f, 0.98f), color_f(0.92f, 0.72f, 0.26f), 2);
        draw_text(m_font_11, std::to_string(m_world->get_level()), t_lvl, color_f(0.99f, 0.88f, 0.42f), true, true);
    }

    begin_block("army");
    // Compact Minion Health Table directly below Necromancer portrait frame
    const auto& minions = m_world->get_minions();
    if (!minions.empty()) {
        const int sel_minion_id = m_world->get_selected_minion_id();
        const int card_w = 140;
        const int card_h = 36;
        const int gap_x = 4;
        const int gap_y = 3;
        const int start_x = pf.UpperLeftCorner.X;
        const int start_y = pf.LowerRightCorner.Y + 30;
        const int max_bottom = sh - 134;
        const int max_rows = std::max(1, (max_bottom - start_y) / (card_h + gap_y));

        const irr::core::recti army_hdr = make_rect(start_x, start_y - 25, card_w * 2 + gap_x, 22);
        if (!draw_hud_skin("hud_army_title", army_hdr)) draw_panel(army_hdr, color_f(0.05f, 0.07f, 0.11f, 0.90f), color_f(0.47f, 0.48f, 0.54f), 1);
        draw_text(m_font_14, "Армия нежити · " + std::to_string(minions.size()), army_hdr,
                  color_f(0.94f, 0.89f, 0.77f), true, true);
        m_blocking_rects.push_back(army_hdr);

        for (size_t i = 0; i < minions.size(); ++i) {
            const int idx = static_cast<int>(i);
            const int col = idx % 2;
            const int row = idx / 2;
            int cx = start_x + col * (card_w + gap_x);
            int cy = start_y + row * (card_h + gap_y);
            if (row >= max_rows) {
                const int overflow = idx - max_rows * 2;
                const int extra_col = 2 + (overflow / std::max(1, max_rows));
                const int extra_row = overflow % std::max(1, max_rows);
                cx = start_x + extra_col * (card_w + gap_x);
                cy = start_y + extra_row * (card_h + gap_y);
            }
            const MinionUnit& u = minions[i];
            const irr::core::recti cr = make_rect(cx, cy, card_w, card_h);
            const bool is_sel = (u.id == sel_minion_id);

            std::string ab_id = "summon_minion";
            std::string short_lbl = "Скелет";
            irr::video::SColor accent = color_f(0.18f, 0.83f, 0.75f);
            if (u.unit_type == "tank") {
                ab_id = "summon_tank";
                short_lbl = "Танк";
                accent = color_f(0.22f, 0.74f, 0.97f);
            } else if (u.unit_type == "mage") {
                ab_id = "summon_mage";
                short_lbl = "Маг";
                accent = color_f(0.75f, 0.52f, 0.99f);
            } else if (u.unit_type == "crossbow") {
                ab_id = "summon_crossbow";
                short_lbl = "Стрел.";
                accent = color_f(0.20f, 0.83f, 0.60f);
            } else if (u.unit_type == "cavalry") {
                ab_id = "summon_cavalry";
                short_lbl = "Всадн.";
                accent = color_f(0.69f, 0.55f, 1.0f);
            }

            const irr::video::SColor border_c = is_sel ? color_f(0.99f, 0.86f, 0.30f) : darken_col(accent, 0.25f);
            const irr::video::SColor bg_c = is_sel ? color_f(0.10f, 0.14f, 0.20f, 0.94f) : color_f(0.05f, 0.07f, 0.11f, 0.88f);
            if (!draw_hud_skin("hud_army", cr)) draw_panel(cr, bg_c, border_c, is_sel ? 2 : 1);
            else if (is_sel) m_canvas.draw2DRectangleOutline(cr, border_c);
            m_blocking_rects.push_back(cr);

            draw_icon(get_ability_icon(ab_id, accent), make_rect(cx + 4, cy + 4, 28, 28));

            char title_buf[32];
            snprintf(title_buf, sizeof(title_buf), "%s #%d", short_lbl.c_str(), idx + 1);
            draw_text(m_font_11, title_buf, make_rect(cx + 36, cy + 4, card_w - 41, 14),
                      is_sel ? color_f(0.99f, 0.90f, 0.45f) : color_f(0.90f, 0.93f, 0.97f), false, true);

            char mhp_buf[32];
            snprintf(mhp_buf, sizeof(mhp_buf), "%d/%d",
                     static_cast<int>(std::lround(std::max(0.0f, u.hp))),
                     static_cast<int>(std::lround(std::max(1.0f, u.max_hp))));
            draw_bar(make_rect(cx + 36, cy + 20, card_w - 42, 11),
                     std::max(0.0f, u.hp) / std::max(1.0f, u.max_hp),
                     color_f(0.14f, 0.72f, 0.26f), color_f(0.04f, 0.06f, 0.09f, 0.94f),
                     color_f(0.28f, 0.42f, 0.34f), mhp_buf, m_font_11);

            const int mid = u.id;
            m_click_zones.push_back(ClickZone{
                cr,
                [this, mid]() { m_world->select_minion(mid); },
                nullptr,
                nullptr
            });
        }
    }
}

void GameHUD::render_buff_bar(int sw) {
    if (!m_world) return;
    std::vector<ActiveBuffDisplay> buffs = m_world->get_active_buffs();
    if (buffs.empty() && m_layout_edit) {
        // Samples, so the effect timers can be placed without drinking anything.
        buffs = {{"scroll_power", "Тёмная мощь", "", 45.0f, 60.0f, color_f(0.75f, 0.42f, 0.98f)},
                 {"bone_shield", "Костяной щит", "", 6.0f, 6.5f, color_f(0.32f, 0.84f, 0.98f)}};
    }
    if (buffs.empty()) return;

    const int panel_w = 226;
    const int minimap_x0 = sw - panel_w - 12;
    const int slot_sz = 34;
    const int gap = 6;
    const int max_slots = std::min(4, static_cast<int>(buffs.size()));

    for (int i = 0; i < max_slots; ++i) {
        const ActiveBuffDisplay& b = buffs[static_cast<size_t>(i)];
        const int bx = (minimap_x0 - 10 - slot_sz) - i * (slot_sz + gap);
        const int by = 10;
        const irr::core::recti icon_r = make_rect(bx, by, slot_sz, slot_sz);
        draw_panel(icon_r, color_f(0.05f, 0.07f, 0.12f, 0.94f), b.accent, 2);
        m_blocking_rects.push_back(icon_r);

        irr::video::ITexture* tex = m_theme_files.count("buff_" + b.id) ? get_skin_texture("buff_" + b.id) : nullptr;
        if (!tex) tex = (b.id == "bone_shield" || b.id == "blood_frenzy")
            ? get_ability_icon(b.id, b.accent)
            : get_item_icon(b.id, b.accent);
        draw_icon(tex, make_rect(bx + 3, by + 3, slot_sz - 6, slot_sz - 6));

        const int rem_sec = std::max(1, static_cast<int>(std::ceil(b.remaining_sec)));
        char tbuf[16];
        snprintf(tbuf, sizeof(tbuf), "%dс", rem_sec);
        const irr::core::recti time_r = make_rect(bx, by + slot_sz + 2, slot_sz, 14);
        draw_panel(time_r, color_f(0.04f, 0.06f, 0.10f, 0.92f), darken_col(b.accent, 0.35f), 1);
        draw_text(m_font_11, tbuf, time_r, color_f(0.96f, 0.94f, 0.80f), true, true);
        m_blocking_rects.push_back(time_r);

        const irr::core::recti hit_r = make_rect(bx, by, slot_sz, slot_sz + 16);
        m_click_zones.push_back(ClickZone{
            hit_r,
            nullptr,
            nullptr,
            [this, b, rem_sec]() {
                m_tooltip = TooltipData{};
                m_tooltip.visible = true;
                m_tooltip.border_col = b.accent;
                m_tooltip.title_col = lighten_col(b.accent, 0.30f);
                m_tooltip.title = b.name;
                m_tooltip.sub = "Активное усиление · Осталось " + std::to_string(rem_sec) + " сек.";
                m_tooltip.stats = b.desc;
            }
        });
    }
}

void GameHUD::render_minimap(int sw, int) {
    const int panel_w = 226;
    const int x0 = sw - panel_w - 12;
    const irr::core::vector3df ppos = m_world->get_player_pos();
    const float r = std::hypot(ppos.X, ppos.Z);
    const ZoneRadiusInfo zinfo = WorldData::get_zone_info_by_radius(r);

    // Unified gothic bezel plaque for Zone title with crisp clipping
    begin_block("zone");
    const irr::core::recti plaque(x0, 10, sw - 12, 34);
    draw_panel(plaque, color_f(0.055f, 0.075f, 0.125f, 0.95f), color_f(0.82f, 0.65f, 0.28f), 2);
    draw_panel(make_rect(plaque.UpperLeftCorner.X + 2, plaque.UpperLeftCorner.Y + 2, plaque.getWidth() - 4, 2),
               color_f(0.24f, 0.74f, 0.88f, 0.45f), color_f(0.24f, 0.74f, 0.88f, 0.45f), 0);
    const irr::core::recti plaque_text_r(plaque.UpperLeftCorner.X + 6, plaque.UpperLeftCorner.Y + 2,
                                         plaque.LowerRightCorner.X - 6, plaque.LowerRightCorner.Y - 2);
    draw_text(m_font_11, truncate_utf8_px(m_font_11, zinfo.name, plaque_text_r.getWidth()),
              plaque_text_r, color_f(0.99f, 0.88f, 0.46f), true, true, true, &plaque_text_r);
    m_blocking_rects.push_back(plaque);

    begin_block("minimap");
    // Enlarged circular radar (+21%) centered in minimap column with decorative dark bezel
    const int radar_sz = 160;
    const int radar_x = x0 + (panel_w - radar_sz) / 2;
    const int radar_y = 40;
    const irr::core::recti radar_box(radar_x, radar_y, radar_x + radar_sz, radar_y + radar_sz);
    const int rcx = radar_x + radar_sz / 2;
    const int rcy = radar_y + radar_sz / 2;
    const int rrad = radar_sz / 2;
    const irr::core::recti bezel_rect = make_rect(radar_x - 6, radar_y - 6, radar_sz + 12, radar_sz + 12);
    const int pad = radar_sz * 14 / 100;
    const bool own_bezel = draw_hud_skin("bezel", make_rect(radar_x - pad, radar_y - pad, radar_sz + pad * 2, radar_sz + pad * 2));
    if (!own_bezel) draw_circle_filled(rcx, rcy, rrad + 4, color_f(0.04f, 0.05f, 0.09f, 0.94f));
    render_radar_contents(radar_box, false, m_minimap_zoom);
    if (!own_bezel) {
        irr::video::ITexture* bezel = get_skin_texture("bezel");
        draw_icon(bezel ? bezel : get_minimap_bezel_texture(), bezel_rect);
    }
    m_blocking_rects.push_back(make_rect(radar_x - 6, radar_y - 6, radar_sz + 12, radar_sz + 12));

    // Rotating cardinal compass badges inside the circular frame (player-up orientation)
    const float pyaw = m_world->get_player_yaw();
    const float p_sin = std::sin(pyaw);
    const float p_cos = std::cos(pyaw);
    const float comp_r = static_cast<float>(rrad - 12);
    auto draw_compass = [&](float wx_dir, float wz_dir, const char* lbl, irr::video::SColor col) {
        const float local_r = wx_dir * p_cos - wz_dir * p_sin;
        const float local_f = wx_dir * p_sin + wz_dir * p_cos;
        const int bx = rcx + static_cast<int>(std::lround(local_r * comp_r));
        const int by = rcy - static_cast<int>(std::lround(local_f * comp_r));
        const irr::core::recti cr(bx - 7, by - 7, bx + 7, by + 7);
        m_canvas.draw2DRectangle(irr::video::SColor(232, 12, 16, 28), cr);
        m_canvas.draw2DRectangleOutline(cr, color_f(0.76f, 0.60f, 0.25f, 0.90f));
        draw_text(m_font_11, lbl, cr, col, true, true);
    };
    draw_compass(0.0f,  1.0f, "С", color_f(0.99f, 0.84f, 0.36f));
    draw_compass(1.0f,  0.0f, "В", color_f(0.78f, 0.86f, 0.94f));
    draw_compass(0.0f, -1.0f, "Ю", color_f(0.72f, 0.78f, 0.88f));
    draw_compass(-1.0f, 0.0f, "З", color_f(0.78f, 0.86f, 0.94f));

    // Clock badge overlapping south rim neatly
    std::time_t now = std::time(nullptr);
    std::tm tm_now{};
#ifdef _WIN32
    localtime_s(&tm_now, &now);
#else
    localtime_r(&now, &tm_now);
#endif
    char clk[16];
    snprintf(clk, sizeof(clk), "%02d:%02d", tm_now.tm_hour, tm_now.tm_min);
    const irr::core::recti clk_box(rcx - 28, radar_y + radar_sz - 8, rcx + 28, radar_y + radar_sz + 9);
    draw_panel(clk_box, color_f(0.06f, 0.08f, 0.13f, 0.98f), color_f(0.84f, 0.66f, 0.28f), 1);
    draw_text(m_font_11, clk, clk_box, color_f(0.96f, 0.92f, 0.74f), true, true);

    // Zoom + Map + Settings row scaled for 226px width
    const int zy = radar_y + radar_sz + 14;
    begin_block("mapbuttons");
    make_button(make_rect(x0 + 4, zy, 28, 22), "+", color_f(0.84f, 0.66f, 0.26f), [this]() {
        m_minimap_zoom = clampf(m_minimap_zoom + 0.5f, 0.8f, 4.5f);
    });
    make_button(make_rect(x0 + 36, zy, 28, 22), "-", color_f(0.84f, 0.66f, 0.26f), [this]() {
        m_minimap_zoom = clampf(m_minimap_zoom - 0.5f, 0.8f, 4.5f);
    });
    m_window_buttons.push_back({"mapbuttons", make_rect(x0 + 68, zy, 120, 22), [this]() { edit_open(HudModal::WorldMap); }});
    m_window_buttons.push_back({"mapbuttons", make_rect(x0 + 192, zy, 30, 22), [this]() { edit_open(HudModal::Settings); }});
    make_button(make_rect(x0 + 68, zy, 120, 22), "Карта [" + key_short(m_keybinds.map_win) + "]", color_f(0.18f, 0.83f, 0.75f), [this]() {
        toggle_modal(HudModal::WorldMap);
    });
    make_button(make_rect(x0 + 192, zy, 30, 22), "*", color_f(0.68f, 0.76f, 0.88f), [this]() {
        toggle_modal(HudModal::Settings);
    });
    m_blocking_rects.push_back(make_rect(x0, zy, panel_w, 24));

    // Compact telemetry readout
    begin_block("perf");
    const irr::core::recti perf_box(x0, zy + 26, sw - 12, zy + 45);
    draw_panel(perf_box, color_f(0.045f, 0.065f, 0.105f, 0.86f), color_f(0.40f, 0.48f, 0.60f, 0.75f), 1);
    char pbuf[96];
    const irr::s32 fps_val = m_driver ? m_driver->getFPS() : 0;
    const irr::u32 prim_val = m_driver ? m_driver->getPrimitiveCountDrawn() : 0;
    snprintf(pbuf, sizeof(pbuf), "%d FPS · %uK · %zu моб.",
                  fps_val, prim_val / 1000u, m_world->get_active_enemy_indices().size());
    draw_text(m_font_11, pbuf, perf_box, color_f(0.76f, 0.86f, 0.94f), true, true, true, &perf_box);
}

void GameHUD::render_minion_command_panel(int sw, int sh) {
    if (!m_world || !m_driver) return;

    // Five command buttons are aligned directly above the hotbar via shared helper.
    const irr::core::recti first_cell = get_minion_command_rect(0, sw, sh);
    const irr::core::recti last_cell = get_minion_command_rect(4, sw, sh);
    const int cell_w = first_cell.getWidth();
    const int y = first_cell.UpperLeftCorner.Y;
    // Дополнительная панелька, пристыкованная сверху к правой части панели действий.
    const irr::core::recti dock(first_cell.UpperLeftCorner.X - 8, y - 6,
                                last_cell.LowerRightCorner.X + 8, last_cell.LowerRightCorner.Y + 4);
    if (!draw_hud_skin("hud_commands", dock)) draw_panel(dock, color_f(0.055f, 0.068f, 0.105f, 0.96f), color_f(0.68f, 0.56f, 0.30f), 2);
    m_blocking_rects.push_back(dock);
    const MinionCommandMode active_mode = m_world->get_minion_command_mode();

    struct ModeButton {
        MinionCommandMode mode;
        const char* label;
        const char* title;
        const char* hint;
        const char* icon;
        irr::video::SColor accent;
    };
    const ModeButton buttons[5] = {
        {MinionCommandMode::FocusTarget, "ЦЕЛЬ", "Бой по выбранной цели",
         "Выберите противника ЛКМ. Все миньоны сосредоточат атаку на выбранной цели.",
         "attack_target", color_f(0.96f, 0.34f, 0.28f)},
        {MinionCommandMode::AutoAggro, "АВТО", "Автобой",
         "Каждый миньон самостоятельно выбирает ближайшего противника и атакует его.",
         "auto_attack", color_f(0.24f, 0.88f, 0.62f)},
        {MinionCommandMode::DefendNecromancer, "ЗАЩ", "Защита некроманта",
         "Миньоны атакуют врагов, которые бьют некроманта, а также отвечают тем, кто атакует самих скелетов.",
         "bone_shield", color_f(0.28f, 0.72f, 0.98f)},
        {MinionCommandMode::FollowOnly, "СТОЙ", "Бездействие",
         "Миньоны прекращают атаки, не выбирают врагов и только следуют за некромантом.",
         "summon_minion", color_f(0.70f, 0.76f, 0.86f)},
        {MinionCommandMode::Patrol, "ПАТР", "Патрулирование",
         "3 независимые группы: всадники, танки с миньонами и маги с арбалетчиками. Работает верхом и сохраняется при спешивании.",
         "auto_attack", color_f(0.82f, 0.68f, 0.30f)}
    };

    for (int i = 0; i < 5; ++i) {
        const irr::core::recti cell = get_minion_command_rect(i, sw, sh);
        const int bx = cell.UpperLeftCorner.X;
        const ModeButton& b = buttons[static_cast<size_t>(m_minion_command_order[static_cast<size_t>(i)])];
        const bool active = (active_mode == b.mode);
        const bool hovered = pt_in_rect(m_mouse_x, m_mouse_y, cell);
        const irr::video::SColor border = active ? b.accent
            : (hovered ? lighten_col(b.accent, 0.28f) : darken_col(b.accent, 0.28f));
        draw_panel(cell, active ? color_f(0.10f, 0.15f, 0.20f, 0.98f) : color_f(0.045f, 0.060f, 0.095f, 0.96f),
                   border, active ? 2 : 1);
        draw_icon(get_ability_icon(b.icon, b.accent), make_rect(bx + 5, y + 3, 32, 28));
        draw_text(m_font_11, b.label, make_rect(bx + 1, y + 29, cell_w - 2, 11),
                  active ? lighten_col(b.accent, 0.35f) : color_f(0.90f, 0.92f, 0.96f), true, true);
        m_click_zones.push_back(ClickZone{
            cell,
            [this, mode = b.mode]() { if (m_world) m_world->set_minion_command_mode(mode); },
            nullptr,
            [this, mode = b.mode, title = std::string(b.title), hint = std::string(b.hint), accent = b.accent]() {
                m_tooltip = TooltipData{};
                m_tooltip.visible = true;
                m_tooltip.border_col = accent;
                m_tooltip.title_col = lighten_col(accent, 0.30f);
                m_tooltip.title = title;
                m_tooltip.sub = hint;
                m_tooltip.hint = (mode == MinionCommandMode::FocusTarget)
                    ? "Сначала выберите противника ЛКМ."
                    : "Команда действует, пока не выберете другой режим.";
            }
        });
    }
}

void GameHUD::render_quest_tracker(int sw, int sh) {
    if (!m_world || !m_driver) return;
    const auto& active = m_world->get_active_quests();
    struct TrackerEntry { int quest_index; std::string title; std::string progress; };
    std::vector<TrackerEntry> entries;
    for (size_t qi = 0; qi < active.size(); ++qi) {
        const ActiveQuestState& aq = active[qi];
        const QuestDef* def = GameWorld::find_quest_def(aq.quest_id);
        if (!def) continue;
        std::string progress;
        for (size_t oi = 0; oi < def->objectives.size(); ++oi) {
            const QuestObjectiveDef& obj = def->objectives[oi];
            if (obj.kind != "kill") continue;
            const int cur = (oi < aq.progress.size()) ? aq.progress[oi] : 0;
            std::string mob_name = obj.label;
            const size_t zone_note = mob_name.find(" (Зона");
            if (zone_note != std::string::npos) mob_name.erase(zone_note);
            for (const char* prefix : {"Убить ", "Сразить ", "Победить ", "Уничтожить "}) {
                const std::string p = prefix;
                if (mob_name.rfind(p, 0) == 0) { mob_name.erase(0, p.size()); break; }
            }
            if (!progress.empty()) progress += " · ";
            progress += mob_name + " — " + std::to_string(cur) + "/" + std::to_string(obj.required_count);
        }
        if (!progress.empty()) entries.push_back({static_cast<int>(qi), def->title, progress});
    }
    if (entries.empty() && m_layout_edit)
        entries.push_back({0, "Пример задания", "Скелеты — 0/5"});
    if (entries.empty()) return;
    const int panel_w = 246, x = std::max(8, sw - panel_w - 12), y = 266, row_h = 36;
    const int max_visible = std::max(1, (sh - y - 12) / row_h);
    const int visible_count = std::min(static_cast<int>(entries.size()), max_visible);
    const int panel_h = 8 + visible_count * row_h + 6;
    const irr::core::recti panel(x, y, x + panel_w, y + panel_h);
    draw_panel(panel, color_f(0.035f, 0.050f, 0.085f, 0.48f), color_f(0.55f, 0.62f, 0.72f, 0.62f), 1);
    m_blocking_rects.push_back(panel);
    for (int i = 0; i < visible_count; ++i) {
        const TrackerEntry& entry = entries[static_cast<size_t>(i)];
        const int row_y = y + 6 + i * row_h;
        const irr::core::recti row(x + 5, row_y, x + panel_w - 5, row_y + row_h - 1);
        draw_text(m_font_11, truncate_utf8_px(m_font_11, entry.title, panel_w - 18),
                  make_rect(row.UpperLeftCorner.X + 4, row_y, panel_w - 18, 16), color_f(0.99f, 0.86f, 0.42f));
        draw_text(m_font_11, truncate_utf8_px(m_font_11, entry.progress, panel_w - 18),
                  make_rect(row.UpperLeftCorner.X + 4, row_y + 16, panel_w - 18, 16), color_f(0.94f, 0.96f, 0.99f));
        m_click_zones.push_back(ClickZone{row, [this, quest_index = entry.quest_index]() {
            m_quest_log_index = quest_index;
            m_modal = HudModal::QuestLog;
            release_mouse_look();
        }, nullptr, nullptr});
    }
}

// Synchronously builds a single high-resolution North-Up (row 0 = +Z) world map once at startup.
void GameHUD::bake_world_atlas_sync(MapPatch& p, const char* name, float half, int size, bool borders) {
    if (!m_driver || size <= 0) return;
    std::vector<irr::u32> buf(static_cast<size_t>(size) * static_cast<size_t>(size), 0xFF0A2438u);
    for (int row = 0; row < size; ++row) {
        const float wz = half - 2.0f * half * (static_cast<float>(row) + 0.5f) / static_cast<float>(size);
        irr::u32* out_row = buf.data() + static_cast<size_t>(row) * static_cast<size_t>(size);
        for (int i = 0; i < size; ++i) {
            const float wx = -half + 2.0f * half * (static_cast<float>(i) + 0.5f) / static_cast<float>(size);
            out_row[i] = WorldData::get_atlas_color(wx, wz, borders).color;
        }
    }
    if (irr::video::IImage* img = m_driver->createImage(irr::video::ECF_A8R8G8B8, irr::core::dimension2du(size, size))) {
        if (auto* base = static_cast<irr::u8*>(img->lock())) {
            const irr::u32 pitch = img->getPitch();
            const size_t row_bytes = static_cast<size_t>(size) * sizeof(irr::u32);
            for (int y = 0; y < size; ++y) {
                std::memcpy(base + static_cast<size_t>(y) * pitch,
                            buf.data() + static_cast<size_t>(y) * static_cast<size_t>(size),
                            row_bytes);
            }
            img->unlock();
        }
        if (p.tex) m_driver->removeTexture(p.tex);
        const std::string tex_name = std::string(name) + std::to_string(++p.serial);
        const bool mips = m_driver->getTextureCreationFlag(irr::video::ETCF_CREATE_MIP_MAPS);
        m_driver->setTextureCreationFlag(irr::video::ETCF_CREATE_MIP_MAPS, false);
        p.tex = m_driver->addTexture(tex_name.c_str(), img);
        m_driver->setTextureCreationFlag(irr::video::ETCF_CREATE_MIP_MAPS, mips);
        img->drop();
    }
    p.pixels.swap(buf);
    p.pending_pixels.clear();
    p.cx = 0.0f;
    p.cz = 0.0f;
    p.half = half;
    p.size = size;
    p.row = size;
}

// Builds a North-Up (row 0 = +Z) map buffer incrementally within budget_ms using steady_clock.
void GameHUD::update_map_patch(MapPatch& p, const char* name, float cx, float cz, float half, int size, bool borders, double budget_ms) {
    if (p.pending_pixels.empty()) {
        const float drift = std::hypot(cx - p.cx, cz - p.cz);
        const bool fresh = p.tex && !p.pixels.empty() && p.size == size &&
                           std::fabs(half - p.half) < p.half * 0.08f &&
                           drift < p.half * 0.38f;
        if (fresh) return;
        p.pending_pixels.assign(static_cast<size_t>(size) * static_cast<size_t>(size), 0xFF0A2438u);
        p.next_cx = cx;
        p.next_cz = cz;
        p.next_half = half;
        p.next_size = size;
        p.row = 0;
    }
    const auto started = std::chrono::steady_clock::now();
    const int n = p.next_size;
    while (p.row < n) {
        // Row 0 is North (+Z), row n-1 is South (-Z) so maps match compass orientation directly.
        const float wz = p.next_cz + p.next_half - 2.0f * p.next_half * (static_cast<float>(p.row) + 0.5f) / static_cast<float>(n);
        irr::u32* out_row = p.pending_pixels.data() + static_cast<size_t>(p.row) * static_cast<size_t>(n);
        for (int i = 0; i < n; ++i) {
            const float wx = p.next_cx - p.next_half + 2.0f * p.next_half * (static_cast<float>(i) + 0.5f) / static_cast<float>(n);
            out_row[i] = WorldData::get_atlas_color(wx, wz, borders).color;
        }
        ++p.row;
        const double elapsed_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
        if (elapsed_ms >= budget_ms) return;
    }
    bool uploaded = false;
    irr::video::ITexture* new_tex = nullptr;
    if (irr::video::IImage* img = m_driver->createImage(irr::video::ECF_A8R8G8B8, irr::core::dimension2du(n, n))) {
        if (auto* base = static_cast<irr::u8*>(img->lock())) {
            const irr::u32 pitch = img->getPitch();
            const size_t row_bytes = static_cast<size_t>(n) * sizeof(irr::u32);
            for (int y = 0; y < n; ++y) {
                std::memcpy(base + static_cast<size_t>(y) * pitch,
                            p.pending_pixels.data() + static_cast<size_t>(y) * static_cast<size_t>(n),
                            row_bytes);
            }
            img->unlock();
        }
        const std::string tex_name = std::string(name) + std::to_string(++p.serial);
        const bool mips = m_driver->getTextureCreationFlag(irr::video::ETCF_CREATE_MIP_MAPS);
        m_driver->setTextureCreationFlag(irr::video::ETCF_CREATE_MIP_MAPS, false);
        new_tex = m_driver->addTexture(tex_name.c_str(), img);
        m_driver->setTextureCreationFlag(irr::video::ETCF_CREATE_MIP_MAPS, mips);
        img->drop();
        if (new_tex) {
            if (p.tex) m_driver->removeTexture(p.tex);
            p.tex = new_tex;
            uploaded = true;
        }
    }
    if (uploaded) {
        if (n >= 2048) {
            // Large atlases (2048/4096) are not needed in CPU RAM for the tiny rotated minimap;
            // releasing the duplicate buffer saves up to 64 MB of RAM.
            std::vector<irr::u32>().swap(p.pixels);
        } else {
            p.pixels.swap(p.pending_pixels);
        }
        std::vector<irr::u32>().swap(p.pending_pixels);
        p.cx = p.next_cx;
        p.cz = p.next_cz;
        p.half = p.next_half;
        p.size = n;
    } else {
        std::vector<irr::u32>().swap(p.pending_pixels);
        if (std::string(name) == "world_atlas_hi") {
            m_world_map_resolution = p.size > 0 ? p.size : 1024;
            m_toast_text = "Не удалось создать карту " + std::to_string(n) + "×" + std::to_string(n) + " (видеопамять)";
            m_toast_timer = 3.2f;
        }
    }
}

// Software-rotates the cached North-Up map pixels into a single circular-masked 128x128 texture.
void GameHUD::update_rotated_minimap(float px, float pz, float yaw, float view_r) {
    if (!m_driver) return;
    if (!m_mini_rot_tex) ensure_shape_textures();
    if (!m_mini_rot_tex) return;

    const MapPatch* src = nullptr;
    if (!m_mini_patch.pixels.empty() && m_mini_patch.size > 0) src = &m_mini_patch;
    else if (!m_world_atlas_hi.pixels.empty() && m_world_atlas_hi.size > 0) src = &m_world_atlas_hi;
    else if (!m_world_atlas_lo.pixels.empty() && m_world_atlas_lo.size > 0) src = &m_world_atlas_lo;
    if (!src) return;

    const int atlas_ser = m_world_atlas_hi.serial * 1000 + m_world_atlas_lo.serial;
    float dyaw = yaw - m_mini_rot_yaw;
    while (dyaw > PI_F) dyaw -= TAU_F;
    while (dyaw < -PI_F) dyaw += TAU_F;
    const bool dirty = (std::fabs(dyaw) >= 0.017f) ||
                       (std::hypot(px - m_mini_rot_px, pz - m_mini_rot_pz) >= view_r * 0.012f) ||
                       (std::fabs(view_r - m_mini_rot_view_r) >= view_r * 0.01f) ||
                       (m_mini_patch.serial != m_mini_rot_patch_serial) ||
                       (atlas_ser != m_mini_rot_atlas_serial);
    if (!dirty) return;

    auto* base = static_cast<irr::u8*>(m_mini_rot_tex->lock(irr::video::ETLM_WRITE_ONLY));
    if (!base) return;
    const irr::u32 pitch = m_mini_rot_tex->getPitch();
    constexpr int DST_SZ = 128;
    const float half_dst = static_cast<float>(DST_SZ) * 0.5f;
    const float center = (static_cast<float>(DST_SZ) - 1.0f) * 0.5f;
    const float sy = std::sin(yaw);
    const float cy_cos = std::cos(yaw);
    const float w_per_px = view_r / half_dst;
    const int src_n = src->size;
    const float inv_span = static_cast<float>(src_n) / (2.0f * src->half);
    const float src_min_x = src->cx - src->half;
    const float src_max_z = src->cz + src->half;
    const irr::u32* src_px = src->pixels.data();
    const float disc_r = half_dst - 0.75f;

    // Step along screen X: dx_wx = w_per_px * cos(yaw), dx_wz = -w_per_px * sin(yaw)
    const float step_x_u =  w_per_px * cy_cos * inv_span;
    const float step_x_v =  w_per_px * sy * inv_span;

    for (int y = 0; y < DST_SZ; ++y) {
        auto* out = reinterpret_cast<irr::u32*>(base + static_cast<size_t>(y) * pitch);
        const float dy_scr = static_cast<float>(y) - center;
        const float lf = -dy_scr * w_per_px;
        const float lr_start = -center * w_per_px;
        float u = (px + lr_start * cy_cos + lf * sy - src_min_x) * inv_span - 0.5f;
        float v = (src_max_z - (pz - lr_start * sy + lf * cy_cos)) * inv_span - 0.5f;
        for (int x = 0; x < DST_SZ; ++x) {
            const float dx_scr = static_cast<float>(x) - center;
            const float dist = std::sqrt(dx_scr * dx_scr + dy_scr * dy_scr);
            if (dist >= disc_r + 0.75f) {
                out[x] = 0x00000000u;
            } else {
                const float uc = clampf(u, 0.0f, static_cast<float>(src_n - 1));
                const float vc = clampf(v, 0.0f, static_cast<float>(src_n - 1));
                const int ix = static_cast<int>(uc);
                const int iy = static_cast<int>(vc);
                const int ix1 = std::min(ix + 1, src_n - 1);
                const int iy1 = std::min(iy + 1, src_n - 1);
                const irr::u32 fx = static_cast<irr::u32>((uc - static_cast<float>(ix)) * 256.0f);
                const irr::u32 fy = static_cast<irr::u32>((vc - static_cast<float>(iy)) * 256.0f);
                const irr::u32 ifx = 256u - fx;
                const irr::u32 ify = 256u - fy;
                const irr::u32 c00 = src_px[iy * src_n + ix];
                const irr::u32 c10 = src_px[iy * src_n + ix1];
                const irr::u32 c01 = src_px[iy1 * src_n + ix];
                const irr::u32 c11 = src_px[iy1 * src_n + ix1];
                const irr::u32 w00 = ifx * ify;
                const irr::u32 w10 = fx * ify;
                const irr::u32 w01 = ifx * fy;
                const irr::u32 w11 = fx * fy;
                const irr::u32 r_ch = (((c00 >> 16) & 255u) * w00 + ((c10 >> 16) & 255u) * w10 +
                                       ((c01 >> 16) & 255u) * w01 + ((c11 >> 16) & 255u) * w11) >> 16;
                const irr::u32 g_ch = (((c00 >> 8) & 255u) * w00 + ((c10 >> 8) & 255u) * w10 +
                                       ((c01 >> 8) & 255u) * w01 + ((c11 >> 8) & 255u) * w11) >> 16;
                const irr::u32 b_ch = ((c00 & 255u) * w00 + (c10 & 255u) * w10 +
                                       (c01 & 255u) * w01 + (c11 & 255u) * w11) >> 16;
                const float alpha = (dist > disc_r - 0.75f) ? clampf((disc_r + 0.75f - dist) / 1.5f, 0.0f, 1.0f) : 1.0f;
                const irr::u32 a_ch = static_cast<irr::u32>(std::lround(alpha * 255.0f));
                out[x] = (a_ch << 24) | (r_ch << 16) | (g_ch << 8) | b_ch;
            }
            u += step_x_u;
            v += step_x_v;
        }
    }
    m_mini_rot_tex->unlock();

    m_mini_rot_yaw = yaw;
    m_mini_rot_px = px;
    m_mini_rot_pz = pz;
    m_mini_rot_view_r = view_r;
    m_mini_rot_patch_serial = m_mini_patch.serial;
    m_mini_rot_atlas_serial = atlas_ser;
}

void GameHUD::render_radar_contents(const irr::core::recti& box, bool is_world_map, float zoom_factor) {
    if (!m_driver || !m_world) return;
    const int w = box.getWidth();
    const int h = box.getHeight();
    const int cx = box.UpperLeftCorner.X + w / 2;
    const int cy = box.UpperLeftCorner.Y + h / 2;
    const int radar_rad = std::min(w, h) / 2 - 2;

    if (is_world_map) {
        draw_panel(box, color_f(0.04f, 0.14f, 0.22f), color_f(0.18f, 0.83f, 0.75f), 2);
    } else {
        draw_circle_filled(cx, cy, radar_rad, color_f(0.04f, 0.14f, 0.22f), &box);
    }

    const irr::core::vector3df ppos = m_world->get_player_pos();
    const float yaw = m_world->get_player_yaw();
    const float sin_y = std::sin(yaw);
    const float cos_y = std::cos(yaw);

    float scale_px = 1.0f;
    float ox = static_cast<float>(cx);
    float oy = static_cast<float>(cy);
    if (is_world_map) {
        scale_px = (static_cast<float>(std::min(w, h)) * 0.46f * m_world_map_zoom) / ISLAND_SHORE_RADIUS;
        ox += m_world_map_pan.X;
        oy += m_world_map_pan.Y;
    } else {
        const float view_r = 260.0f / std::max(0.4f, zoom_factor);
        scale_px = (static_cast<float>(std::min(w, h)) * 0.5f) / view_r;
    }

    auto world_to_screen = [&](float wx, float wz) -> std::pair<float, float> {
        if (is_world_map) {
            // Fixed North-Up (+Z = UP, +X = RIGHT)
            return {ox + wx * scale_px, oy - wz * scale_px};
        }
        // Rotating Player-Up: player forward points UP, player right points RIGHT
        const float dx = wx - ppos.X;
        const float dz = wz - ppos.Z;
        const float local_r = dx * cos_y - dz * sin_y;
        const float local_f = dx * sin_y + dz * cos_y;
        return {static_cast<float>(cx) + local_r * scale_px,
                static_cast<float>(cy) - local_f * scale_px};
    };

    m_driver->enableMaterial2D(true);
    m_driver->getMaterial2D().TextureLayer[0].BilinearFilter = true;
    m_driver->getMaterial2D().TextureLayer[0].TextureWrapU = irr::video::ETC_CLAMP_TO_EDGE;
    m_driver->getMaterial2D().TextureLayer[0].TextureWrapV = irr::video::ETC_CLAMP_TO_EDGE;
    if (is_world_map) {
        constexpr float EXT = 6200.0f;
        // Pre-baked texture scaled/panned like a photo viewer; high resolutions finish progressively.
        if (!m_world_atlas_hi.tex && m_world_atlas_hi.pending_pixels.empty()) {
            const int boot_res = std::min(std::max(512, m_world_map_resolution), 1024);
            bake_world_atlas_sync(m_world_atlas_hi, "world_atlas_hi", EXT, boot_res, true);
            if (m_world_map_resolution > boot_res) {
                rebuild_world_map_atlas(m_world_map_resolution);
            }
        }
        irr::video::ITexture* base_atlas = get_skin_texture("world_map");
        if (!base_atlas) base_atlas = m_world_atlas_hi.tex ? m_world_atlas_hi.tex : m_world_atlas_lo.tex;
        if (base_atlas) {
            const irr::core::recti dst(
                static_cast<int>(std::lround(ox - EXT * scale_px)), static_cast<int>(std::lround(oy - EXT * scale_px)),
                static_cast<int>(std::lround(ox + EXT * scale_px)), static_cast<int>(std::lround(oy + EXT * scale_px)));
            const irr::core::dimension2d<irr::u32> sz = base_atlas->getOriginalSize();
            m_canvas.draw2DImage(base_atlas, dst,
                irr::core::recti(0, 0, static_cast<int>(sz.Width), static_cast<int>(sz.Height)), &box);
        }
    } else {
        // Rotating minimap: 128x128 patch (budget <= 0.8 ms/frame) drawn as ONE circular-masked textured quad.
        const float view_r = 260.0f / std::max(0.4f, zoom_factor);
        update_map_patch(m_mini_patch, "map_mini", ppos.X, ppos.Z, view_r * 1.75f, 128, false, 0.20);
        update_rotated_minimap(ppos.X, ppos.Z, yaw, view_r);
        if (m_mini_rot_tex && (!m_mini_patch.pixels.empty() || !m_world_atlas_hi.pixels.empty() || !m_world_atlas_lo.pixels.empty())) {
            const irr::core::dimension2du sz = m_mini_rot_tex->getOriginalSize();
            const irr::core::recti src(0, 0, static_cast<int>(sz.Width), static_cast<int>(sz.Height));
            m_canvas.draw2DImage(m_mini_rot_tex, box, src, nullptr, nullptr, true);
        }
    }
    m_driver->enableMaterial2D(false);

    // Draw exact lake outlines from the same world coordinates used by terrain and water.
    if (is_world_map) {
        for (const auto& lk : WorldData::get_lakes()) {
            const float cs = std::cos(lk.rot);
            const float sn = std::sin(lk.rot);
            const irr::video::SColor outline = lk.swamp
                ? color_f(0.16f, 0.43f, 0.35f)
                : color_f(0.18f, 0.54f, 0.68f);
            int prev_x = 0, prev_y = 0;
            for (int seg = 0; seg <= 80; ++seg) {
                const float ang = static_cast<float>(seg % 80) * TAU_F / 80.0f;
                const float wobble = 1.0f + std::sin(ang * 3.0f + lk.rot * 2.0f) * 0.10f +
                                     std::cos(ang * 5.0f - lk.rot) * 0.065f +
                                     std::sin(ang * 7.0f + lk.rot * 1.3f) * 0.045f +
                                     std::cos(ang * 2.0f + lk.rot * 0.6f) * 0.035f +
                                     std::sin(ang * 11.0f - lk.rot * 1.7f) * 0.018f;
                const float lx = std::cos(ang) * wobble * lk.rx;
                const float lz = std::sin(ang) * wobble * lk.rz;
                const float wx = lk.cx + lx * cs - lz * sn;
                const float wz = lk.cz + lx * sn + lz * cs;
                const int px = static_cast<int>(std::lround(ox + wx * scale_px));
                const int py = static_cast<int>(std::lround(oy - wz * scale_px));
                if (seg > 0 &&
                    prev_x >= box.UpperLeftCorner.X && prev_x <= box.LowerRightCorner.X &&
                    prev_y >= box.UpperLeftCorner.Y && prev_y <= box.LowerRightCorner.Y &&
                    px >= box.UpperLeftCorner.X && px <= box.LowerRightCorner.X &&
                    py >= box.UpperLeftCorner.Y && py <= box.LowerRightCorner.Y) {
                    m_canvas.draw2DLine(irr::core::position2di(prev_x, prev_y),
                                         irr::core::position2di(px, py), outline);
                }
                prev_x = px;
                prev_y = py;
            }
        }
    }

    if (is_world_map && m_font_11) {
        draw_text(m_font_11, "С", make_rect(cx - 10, box.UpperLeftCorner.Y + 6, 20, 14), color_f(0.98f, 0.84f, 0.36f), true, true, true);
        draw_text(m_font_11, "Ю", make_rect(cx - 10, box.LowerRightCorner.Y - 20, 20, 14), color_f(0.88f, 0.84f, 0.72f), true, true, true);
        draw_text(m_font_11, "З", make_rect(box.UpperLeftCorner.X + 8, cy - 8, 18, 14), color_f(0.88f, 0.84f, 0.72f), true, true, true);
        draw_text(m_font_11, "В", make_rect(box.LowerRightCorner.X - 24, cy - 8, 18, 14), color_f(0.88f, 0.84f, 0.72f), true, true, true);
        struct MapLbl { float r; float th; const char* txt; irr::video::SColor col; };
        const MapLbl labels[] = {
            {680.0f,  2.52f, "1. Тирисфальские холмы", color_f(0.96f, 0.92f, 0.66f)},
            {1260.0f, 0.68f, "2. Болото", color_f(0.76f, 0.96f, 0.82f)},
            {2060.0f, 2.38f, "3. Предгорье", color_f(0.84f, 0.96f, 0.80f)},
            {3020.0f, -0.78f, "4. Драконье плато", color_f(0.92f, 0.96f, 1.0f)},
            {3960.0f, -2.35f, "5. Грозовые хребты", color_f(0.96f, 0.88f, 0.98f)},
            {4860.0f, 0.64f, "6. Ледяные террасы", color_f(0.78f, 0.92f, 1.0f)},
            {5180.0f, 1.57f, "7. Плато Цитадели · боссы", color_f(0.99f, 0.84f, 0.34f)}
        };
        for (const auto& lb : labels) {
            const int lx = static_cast<int>(std::lround(ox + std::cos(lb.th) * lb.r * scale_px));
            const int ly = static_cast<int>(std::lround(oy - std::sin(lb.th) * lb.r * scale_px));
            if (pt_in_rect(lx, ly, box)) {
                const int tw = static_cast<int>(m_font_11->getDimension(to_irr_wstr(lb.txt).c_str()).Width);
                const int pw = std::min(box.getWidth() - 16, tw + 10);
                const irr::core::recti pill = make_rect(lx - pw / 2, ly - 8, pw, 16);
                m_canvas.draw2DRectangle(color_f(0.03f, 0.05f, 0.09f, 0.68f), pill);
                draw_text(m_font_11, lb.txt, pill, lb.col, true, true, true, &box);
            }
        }
    }

    // Sanctuary City walled octagon & 4 gate markers
    const auto [s_ox, s_oy] = world_to_screen(0.0f, 0.0f);
    const int iox = static_cast<int>(std::lround(s_ox));
    const int ioy = static_cast<int>(std::lround(s_oy));
    const int city_r_px = std::max(is_world_map ? 4 : 3, static_cast<int>(std::lround(SAFE_ZONE_RADIUS * scale_px)));
    if (is_world_map || std::hypot(static_cast<float>(iox - cx), static_cast<float>(ioy - cy)) <= static_cast<float>(radar_rad - city_r_px)) {
        draw_circle_filled(iox, ioy, city_r_px, color_f(0.32f, 0.35f, 0.42f), &box);
        draw_circle_outline(iox, ioy, city_r_px, color_f(0.95f, 0.80f, 0.34f, 0.92f), 12);
        for (int k = 0; k < 4; ++k) {
            const float ga = static_cast<float>(k) * PI_F * 0.5f;
            const auto [gxf, gyf] = world_to_screen(std::cos(ga) * SAFE_ZONE_RADIUS, std::sin(ga) * SAFE_ZONE_RADIUS);
            draw_circle_filled(static_cast<int>(std::lround(gxf)), static_cast<int>(std::lround(gyf)),
                               1, color_f(0.24f, 0.94f, 0.86f), &box);
        }
    }

    if (!is_world_map) {
        draw_circle_outline(cx, cy, static_cast<int>(std::lround(radar_rad * 0.48f)), color_f(0.68f, 0.78f, 0.88f, 0.24f), 32);
        draw_circle_outline(cx, cy, static_cast<int>(std::lround(radar_rad * 0.80f)), color_f(0.68f, 0.78f, 0.88f, 0.18f), 40);
        m_canvas.draw2DLine(irr::core::position2di(cx - radar_rad + 6, cy), irr::core::position2di(cx + radar_rad - 6, cy),
                             color_f(0.68f, 0.78f, 0.88f, 0.14f));
        m_canvas.draw2DLine(irr::core::position2di(cx, cy - radar_rad + 6), irr::core::position2di(cx, cy + radar_rad - 6),
                             color_f(0.68f, 0.78f, 0.88f, 0.14f));
    }

    // Blips with dark outline halos for readability
    const float max_blip_r_sq = static_cast<float>((radar_rad - 5) * (radar_rad - 5));
    for (const auto& b : m_world->get_minimap_blips()) {
        const auto [bxf, byf] = world_to_screen(b.x, b.z);
        const int bx = static_cast<int>(std::lround(bxf));
        const int by = static_cast<int>(std::lround(byf));
        if (is_world_map) {
            if (!pt_in_rect(bx, by, box)) continue;
        } else {
            const float dx_s = bxf - static_cast<float>(cx);
            const float dy_s = byf - static_cast<float>(cy);
            if (dx_s * dx_s + dy_s * dy_s > max_blip_r_sq) continue;
        }

        irr::video::SColor col = color_f(0.94f, 0.27f, 0.27f);
        int br = is_world_map ? 2 : 3;
        if (b.kind == 0) {
            col = color_f(0.18f, 0.86f, 0.78f);
            br = is_world_map ? 3 : 4;
        } else if (b.kind == 4) {
            col = color_f(0.28f, 0.98f, 0.88f);
            br = is_world_map ? 5 : 4;
        } else if (b.kind == 5) {
            col = color_f(0.99f, 0.86f, 0.22f);
            br = is_world_map ? 6 : 5;
        } else if (b.kind == 6) {
            col = color_f(0.34f, 0.86f, 0.99f);
            br = is_world_map ? 5 : 4;
        } else if (b.kind == 7) {
            col = color_f(0.96f, 0.68f, 0.22f);
            br = is_world_map ? 5 : 4;
        } else if (b.kind == 3) {
            col = color_f(0.99f, 0.78f, 0.16f);
            br = 4;
        } else if (b.kind == 2) {
            col = color_f(0.98f, 0.48f, 0.12f);
            br = 3;
        } else if (b.tier == "elite") {
            col = color_f(0.76f, 0.54f, 0.99f);
        } else if (b.tier == "heavy") {
            col = color_f(0.24f, 0.76f, 0.98f);
        }
        if (b.kind == 0 || b.kind == 3 || b.kind == 2 || b.kind == 4 || b.kind == 5 || b.kind == 6 || b.kind == 7 || !is_world_map) {
            draw_circle_filled(bx, by, br + 1, color_f(0.03f, 0.04f, 0.06f, 0.85f), &box);
        }
        draw_circle_filled(bx, by, br, col, &box);
        if (b.kind == 5) {
            draw_circle_outline(bx, by, br + 3, color_f(0.99f, 0.88f, 0.30f, 0.85f), 12);
        }
    }

    // Player chevron: fixed UP on rotating minimap; clockwise-oriented on North-Up world map.
    const auto [p_sxf, p_syf] = world_to_screen(ppos.X, ppos.Z);
    const int px_s = is_world_map ? static_cast<int>(std::lround(p_sxf)) : cx;
    const int py_s = is_world_map ? static_cast<int>(std::lround(p_syf)) : cy;
    const float fx_scr = is_world_map ? sin_y : 0.0f;
    const float fy_scr = is_world_map ? -cos_y : -1.0f;
    const float rx_scr = is_world_map ? cos_y : 1.0f;
    const float ry_scr = is_world_map ? sin_y : 0.0f;
    const irr::core::position2di tip(px_s + static_cast<int>(std::lround(fx_scr * 8.0f)),
                                     py_s + static_cast<int>(std::lround(fy_scr * 8.0f)));
    const irr::core::position2di lp(px_s - static_cast<int>(std::lround(fx_scr * 5.0f + rx_scr * 5.0f)),
                                    py_s - static_cast<int>(std::lround(fy_scr * 5.0f + ry_scr * 5.0f)));
    const irr::core::position2di rp(px_s - static_cast<int>(std::lround(fx_scr * 5.0f - rx_scr * 5.0f)),
                                    py_s - static_cast<int>(std::lround(fy_scr * 5.0f - ry_scr * 5.0f)));
    const irr::video::SColor pcol = color_f(0.99f, 0.94f, 0.46f);
    draw_circle_filled(px_s, py_s, 4, color_f(0.04f, 0.05f, 0.08f, 0.9f), &box);
    draw_circle_filled(px_s, py_s, 3, pcol, &box);
    m_canvas.draw2DLine(tip, lp, pcol);
    m_canvas.draw2DLine(tip, rp, pcol);
    m_canvas.draw2DLine(lp, rp, pcol);

    if (!is_world_map) {
        draw_circle_outline(cx, cy, radar_rad, color_f(0.86f, 0.68f, 0.28f), 56);
        draw_circle_outline(cx, cy, radar_rad + 1, darken_col(color_f(0.86f, 0.68f, 0.28f), 0.35f), 56);

        // Directional arrow on radar rim pointing toward Sanctuary (0, 0) in rotated player-up coordinates.
        const float home_dist = std::hypot(ppos.X, ppos.Z);
        if (home_dist > SAFE_ZONE_RADIUS) {
            const float wx_u = -ppos.X / home_dist;
            const float wz_u = -ppos.Z / home_dist;
            const float ux = wx_u * cos_y - wz_u * sin_y;
            const float uy = -(wx_u * sin_y + wz_u * cos_y);
            const float px_perp = -uy;
            const float py_perp = ux;
            const float tip_r = static_cast<float>(radar_rad - 3);
            const float base_r = static_cast<float>(radar_rad - 14);
            const irr::core::position2di tip_pt(cx + static_cast<int>(std::lround(ux * tip_r)),
                                                cy + static_cast<int>(std::lround(uy * tip_r)));
            const irr::core::position2di lw_pt(cx + static_cast<int>(std::lround(ux * base_r + px_perp * 6.0f)),
                                               cy + static_cast<int>(std::lround(uy * base_r + py_perp * 6.0f)));
            const irr::core::position2di rw_pt(cx + static_cast<int>(std::lround(ux * base_r - px_perp * 6.0f)),
                                               cy + static_cast<int>(std::lround(uy * base_r - py_perp * 6.0f)));
            const irr::core::position2di tail_pt(cx + static_cast<int>(std::lround(ux * (base_r + 3.0f))),
                                                 cy + static_cast<int>(std::lround(uy * (base_r + 3.0f))));
            const irr::video::SColor bg_edge = color_f(0.04f, 0.06f, 0.10f);
            const irr::video::SColor arrow_c = color_f(0.20f, 0.96f, 0.88f);
            draw_circle_filled(tail_pt.X, tail_pt.Y, 4, bg_edge);
            m_canvas.draw2DLine(irr::core::position2di(tip_pt.X + 1, tip_pt.Y), irr::core::position2di(lw_pt.X + 1, lw_pt.Y), bg_edge);
            m_canvas.draw2DLine(irr::core::position2di(tip_pt.X + 1, tip_pt.Y), irr::core::position2di(rw_pt.X + 1, rw_pt.Y), bg_edge);
            m_canvas.draw2DLine(tip_pt, lw_pt, arrow_c);
            m_canvas.draw2DLine(tip_pt, rw_pt, arrow_c);
            m_canvas.draw2DLine(lw_pt, tail_pt, arrow_c);
            m_canvas.draw2DLine(rw_pt, tail_pt, arrow_c);
            draw_circle_filled(tip_pt.X, tip_pt.Y, 2, color_f(0.99f, 0.88f, 0.36f));
        }
    }
}

void GameHUD::render_chat_log(int, int sh) {
    const int x0 = 14;
    const int y0 = sh - 126;
    make_button(make_rect(x0, y0, 51, 16), "Общий",
                (m_chat_filter == "all") ? color_f(0.84f, 0.66f, 0.28f) : color_f(0.42f, 0.40f, 0.36f),
                [this]() { m_chat_filter = "all"; });
    make_button(make_rect(x0 + 54, y0, 42, 16), "Бой",
                (m_chat_filter == "combat") ? color_f(0.84f, 0.42f, 0.28f) : color_f(0.42f, 0.40f, 0.36f),
                [this]() { m_chat_filter = "combat"; });

    const irr::core::recti box(x0, y0 + 18, x0 + 260, sh - 14);
    if (!draw_hud_skin("hud_chat", box)) draw_panel(box, color_f(0.03f, 0.04f, 0.07f, 0.66f), color_f(0.45f, 0.38f, 0.24f, 0.65f), 1);

    std::vector<const ChatLogEntry*> vis;
    for (const auto& entry : m_world->get_chat_log()) {
        if (m_chat_filter == "combat" && entry.category != "combat") continue;
        vis.push_back(&entry);
    }
    const size_t start = (vis.size() > 5) ? (vis.size() - 5) : 0;
    int ly = box.UpperLeftCorner.Y + 6;
    for (size_t i = start; i < vis.size(); ++i) {
        const ChatLogEntry* e = vis[i];
        irr::video::SColor lc = color_f(0.95f, 0.84f, 0.46f);
        if (e->category == "combat") lc = color_f(1.0f, 0.52f, 0.48f);
        else if (e->category == "loot") lc = color_f(0.43f, 0.91f, 0.60f);
        else if (e->category == "zone") lc = color_f(0.43f, 0.85f, 1.0f);
        draw_text(m_font_11, e->text, make_rect(box.UpperLeftCorner.X + 6, ly, box.getWidth() - 12, 14), lc, false, true, true, &box);
        ly += 14;
    }
}

irr::core::recti GameHUD::get_action_slot_rect(int slot_idx, int sw, int sh) const {
    const int slot_w = 42, slot_h = 42, gap_x = 4;
    const int bar_inner_w = ACTION_BAR_COLS * slot_w + (ACTION_BAR_COLS - 1) * gap_x;
    const int total_w = bar_inner_w + 16;
    const int bar_x = sw / 2 - total_w / 2;
    const int col = slot_idx % ACTION_BAR_COLS;
    const int row = slot_idx / ACTION_BAR_COLS; // 0 = lower row, 1 = upper row
    const int sx = bar_x + 8 + col * (slot_w + gap_x);
    const int sy = (row == 0) ? (sh - 74) : (sh - 120);
    return make_rect(sx, sy, slot_w, slot_h);
}

irr::core::recti GameHUD::get_minion_command_rect(int slot_idx, int sw, int sh) const {
    const irr::core::recti f1_slot = get_action_slot_rect(ACTION_BAR_COLS - 5, sw, sh);
    const int cell_w = 42;
    const int cell_h = 42;
    const int gap = 4;
    const int x = f1_slot.UpperLeftCorner.X + slot_idx * (cell_w + gap);
    const int y = sh - 171;
    return make_rect(x, y, cell_w, cell_h);
}

void GameHUD::render_action_bar(int sw, int sh) {
    const int slot_w = 42, slot_h = 42, gap_x = 4;
    const int bar_inner_w = ACTION_BAR_COLS * slot_w + (ACTION_BAR_COLS - 1) * gap_x;
    const int total_w = bar_inner_w + 16;
    const int cx = sw / 2;
    const int bar_x = cx - total_w / 2;

    const irr::core::recti bar_panel(bar_x, sh - 127, bar_x + total_w, sh - 25);
    if (!draw_hud_skin("hud_hotbar", bar_panel)) draw_panel(bar_panel, color_f(0.055f, 0.068f, 0.105f, 0.96f), color_f(0.68f, 0.56f, 0.30f), 2);
    m_blocking_rects.push_back(bar_panel);

    const auto& defs = action_defs();

    for (int i = 0; i < ACTION_BAR_SLOTS; ++i) {
        const irr::core::recti sr = get_action_slot_rect(i, sw, sh);
        const int sx = sr.UpperLeftCorner.X;
        const int sy = sr.UpperLeftCorner.Y;
        const bool hov = pt_in_rect(m_mouse_x, m_mouse_y, sr);
        const std::string& ab_id = m_slot_abilities[static_cast<size_t>(i)];
        auto it = ab_id.empty() ? defs.end() : defs.find(ab_id);

        if (it == defs.end()) {
            const bool drag_hover = hov && (m_drag_active || !m_drag_ability.empty() || m_drag_slot >= 0);
            const irr::video::SColor bd = drag_hover ? color_f(0.32f, 0.94f, 0.62f)
                                                     : (hov ? color_f(0.56f, 0.62f, 0.74f) : color_f(0.28f, 0.32f, 0.42f));
            draw_panel(sr, color_f(0.04f, 0.055f, 0.095f, 0.90f), bd, 2);
            draw_text(m_font_11, key_short(m_keybinds.bar_keys[static_cast<size_t>(i)]),
                      make_rect(sx + 4, sy + 3, 30, 14), color_f(0.62f, 0.68f, 0.78f));
            draw_text(m_font_14, "+", sr, color_f(0.30f, 0.36f, 0.48f), true, true, false);
            m_click_zones.push_back(ClickZone{
                sr,
                nullptr,
                nullptr,
                [this]() {
                    m_tooltip = TooltipData{};
                    m_tooltip.visible = true;
                    m_tooltip.border_col = color_f(0.42f, 0.52f, 0.68f);
                    m_tooltip.title_col = color_f(0.86f, 0.90f, 0.96f);
                    m_tooltip.title = "Свободная ячейка";
                    m_tooltip.sub = "Быстрая панель (2 ряда)";
                    m_tooltip.stats = "Перетащите сюда умение из Книги [" + key_short(m_keybinds.spellbook_win) + "] или поменяйте слоты местами.";
                }
            });
            continue;
        }

        const ActionAbilityDef& def = it->second;
        if (hov) set_ability_tooltip(def);
        const bool fishing_bite = (ab_id == "fishing_rod" && m_world->is_fishing_bite_active());
        const bool is_active_toggle =
            (ab_id == "auto_attack" && m_world->is_auto_attack_enabled()) ||
            (ab_id == "bone_shield" && m_world->is_bone_shield_active()) ||
            (ab_id == "blood_frenzy" && m_world->get_blood_frenzy_timer() > 0.0f) ||
            (ab_id == "summon_raft" && m_world->is_on_raft()) ||
            (ab_id == "fishing_rod" && m_world->is_fishing_active()) ||
            (ab_id == "auto_fishing" && m_world->is_auto_fishing_enabled());
        const irr::video::SColor bite_col = (std::sin(m_ui_time * 12.0f) > 0.0f)
            ? color_f(0.99f, 0.86f, 0.22f)
            : color_f(0.32f, 0.96f, 0.90f);
        const irr::video::SColor border_c = fishing_bite
            ? bite_col
            : (is_active_toggle ? color_f(0.32f, 0.96f, 0.54f)
                                : (hov ? lighten_col(def.color, 0.25f) : darken_col(def.color, 0.18f)));
        draw_panel(sr, color_f(0.07f, 0.10f, 0.16f, 0.95f), border_c, 2);

        draw_icon(get_ability_icon(ab_id, def.color), make_rect(sx + 3, sy + 3, slot_w - 6, slot_h - 6));
        m_canvas.draw2DRectangle(fishing_bite ? bite_col : (is_active_toggle ? color_f(0.32f, 0.96f, 0.54f) : def.color),
                                  make_rect(sx + 2, sy + 2, slot_w - 4, 3));

        // Keybind top-left & cost top-right
        draw_text(m_font_11, key_short(m_keybinds.bar_keys[static_cast<size_t>(i)]),
                  make_rect(sx + 4, sy + 3, 28, 14), color_f(0.99f, 0.90f, 0.56f));
        if (def.cost != "0") {
            draw_text(m_font_11, def.cost, make_rect(sx + 24, sy + 3, slot_w - 27, 14), color_f(0.38f, 0.80f, 1.0f), true, false);
        }
        const irr::core::recti slot_lbl_r = make_rect(sx + 2, sy + slot_h - 15, slot_w - 4, 14);
        draw_text(m_font_11, truncate_utf8_px(m_font_11, def.short_name, slot_lbl_r.getWidth()),
                  slot_lbl_r, color_f(0.94f, 0.96f, 0.99f), true, true, true, &slot_lbl_r);

        const bool locked = !m_world->is_ability_unlocked(ab_id);

        const float cd = def.cd_key.empty() ? 0.0f : m_world->get_ability_cooldown(def.cd_key);
        if (cd > 0.05f) {
            m_canvas.draw2DRectangle(color_f(0.02f, 0.03f, 0.06f, 0.72f), sr);
            char cdb[16];
            if (cd < 1.0f) snprintf(cdb, sizeof(cdb), "%.1f", cd);
            else snprintf(cdb, sizeof(cdb), "%d", static_cast<int>(std::ceil(cd)));
            draw_text(m_font_18, cdb, sr, color_f(0.99f, 0.85f, 0.35f), true, true);
        } else if (locked) {
            m_canvas.draw2DRectangle(color_f(0.02f, 0.03f, 0.06f, 0.72f), sr);
            draw_text(m_font_14, "X", sr, color_f(0.86f, 0.42f, 0.42f), true, true);
        }

        m_click_zones.push_back(ClickZone{
            sr,
            nullptr, // LMB drag/release handles action slot press and swap!
            nullptr,
            [this, def]() { set_ability_tooltip(def); }
        });
    }

    // Purple XP bar beneath double action bar
    const irr::core::recti xp_rect(cx - 246, sh - 21, cx + 246, sh - 9);
    m_blocking_rects.push_back(xp_rect);
    if (m_world->get_level() >= m_world->get_max_level()) {
        char xb[64];
        snprintf(xb, sizeof(xb), "Уровень %d (Макс.)", m_world->get_max_level());
        draw_bar(xp_rect, 1.0f, color_f(0.58f, 0.24f, 0.86f), color_f(0.04f, 0.04f, 0.07f, 0.94f),
                 color_f(0.56f, 0.46f, 0.28f), xb, m_font_11);
    } else {
        char xb[64];
        snprintf(xb, sizeof(xb), "Опыт: %d / %d", m_world->get_xp(), m_world->get_xp_next());
        const float frac = static_cast<float>(m_world->get_xp()) / static_cast<float>(std::max(1, m_world->get_xp_next()));
        draw_bar(xp_rect, frac, color_f(0.58f, 0.24f, 0.86f), color_f(0.04f, 0.04f, 0.07f, 0.94f),
                 color_f(0.56f, 0.46f, 0.28f), xb, m_font_11);
    }
}

void GameHUD::render_micro_menu(int sw, int sh) {
    char gbuf[48];
    snprintf(gbuf, sizeof(gbuf), "%d зол.", m_world->get_gold());
    begin_block("gold");
    const irr::core::recti gpill(sw - 122, sh - 73, sw - 14, sh - 54);
    if (!draw_hud_skin("hud_gold", gpill)) draw_panel(gpill, color_f(0.05f, 0.06f, 0.09f, 0.92f), color_f(0.76f, 0.60f, 0.24f), 1);
    draw_text(m_font_11, gbuf, gpill, color_f(0.99f, 0.86f, 0.34f), true, true);

    const int bw = 34, bh = 36, gap = 2;
    const int bar_w = bw * 9 + gap * 8 + 8;
    const int x0 = sw - 12 - bar_w;
    const int y0 = sh - 52;
    begin_block("menu");
    const irr::core::recti mp(x0, y0, sw - 12, sh - 10);
    if (!draw_hud_skin("hud_menu", mp)) draw_panel(mp, color_f(0.055f, 0.065f, 0.095f, 0.95f), color_f(0.56f, 0.46f, 0.28f), 2);
    m_blocking_rects.push_back(mp);

    bool any_quest_ready = false;
    for (const auto& aq : m_world->get_active_quests()) {
        if (aq.ready_to_turn_in) {
            any_quest_ready = true;
            break;
        }
    }

    int x = x0 + 4;
    auto micro_button = [this](const irr::core::recti& br, const char* icon, const std::string& label,
                               irr::video::SColor accent, std::function<void()> on_click, bool disabled = false) {
        irr::video::ITexture* tex = get_skin_texture(std::string("mm_") + icon);
        if (!tex) {
            make_button(br, label, accent, std::move(on_click), m_font_11, disabled);
            return;
        }
        make_button(br, "", accent, std::move(on_click), m_font_11, disabled);
        draw_icon(tex, make_rect(br.UpperLeftCorner.X + 5, br.UpperLeftCorner.Y + 2, 24, 24),
                  disabled ? irr::video::SColor(110, 255, 255, 255) : irr::video::SColor(255, 255, 255, 255));
        const size_t open = label.find('[');
        const std::string key = open == std::string::npos ? std::string() : label.substr(open + 1, label.size() - open - 2);
        draw_text(m_font_11, key, make_rect(br.UpperLeftCorner.X, br.LowerRightCorner.Y - 14, br.getWidth() - 3, 13),
                  color_f(1.0f, 1.0f, 1.0f), true, true);
    };
    const int y = y0 + 3;
    {
        const HudModal opens[9] = {HudModal::Inventory, HudModal::Talents, HudModal::Spellbook, HudModal::QuestLog,
                                   HudModal::Inventory, HudModal::Shop, HudModal::None, HudModal::WorldMap, HudModal::Settings};
        for (int i = 0; i < 9; ++i)
            if (opens[i] != HudModal::None)
                {
                const HudModal window = opens[i];
                m_window_buttons.push_back({"menu", make_rect(x0 + 4 + i * (bw + gap), y, bw, bh),
                                            [this, window]() { edit_open(window); }});
            }
    }
    micro_button(make_rect(x, y, bw, bh), "hero", "Герой\n[" + key_short(m_keybinds.char_win) + "]", color_f(0.84f, 0.66f, 0.26f),
                [this]() { toggle_modal(HudModal::Inventory); }); x += bw + gap;
    micro_button(make_rect(x, y, bw, bh), "talents", "Тал.\n[" + key_short(m_keybinds.talents_win) + "]", color_f(0.96f, 0.62f, 0.06f),
                [this]() { toggle_modal(HudModal::Talents); }); x += bw + gap;
    micro_button(make_rect(x, y, bw, bh), "book", "Книга\n[" + key_short(m_keybinds.spellbook_win) + "]", color_f(0.68f, 0.46f, 0.96f),
                [this]() { toggle_modal(HudModal::Spellbook); }); x += bw + gap;
    const bool has_active_quests = m_world && !m_world->get_active_quests().empty();
    micro_button(make_rect(x, y, bw, bh), "quest", "Квест\n[" + key_short(m_keybinds.quests_win) + "]",
                !has_active_quests ? color_f(0.40f, 0.44f, 0.52f)
                                   : (any_quest_ready ? color_f(0.32f, 0.94f, 0.48f) : color_f(0.24f, 0.86f, 0.82f)),
                [this]() { toggle_modal(HudModal::QuestLog); }, !has_active_quests); x += bw + gap;
    micro_button(make_rect(x, y, bw, bh), "bags", "Сум.\n[" + key_short(m_keybinds.bags_win) + "]", color_f(0.76f, 0.56f, 0.30f),
                [this]() { toggle_modal(HudModal::Inventory); }); x += bw + gap;
    micro_button(make_rect(x, y, bw, bh), "shop", "Лав.\n[" + key_short(m_keybinds.shop_win) + "]", color_f(0.98f, 0.78f, 0.24f),
                [this]() { toggle_modal(HudModal::Shop); }); x += bw + gap;
    micro_button(make_rect(x, y, bw, bh), "loot", "Сбор\n[" + key_short(m_keybinds.loot_key) + "]", color_f(0.28f, 0.84f, 0.50f),
                [this]() { m_world->collect_nearby_loot(); }); x += bw + gap;
    micro_button(make_rect(x, y, bw, bh), "map", "Карта\n[" + key_short(m_keybinds.map_win) + "]", color_f(0.18f, 0.83f, 0.75f),
                [this]() { toggle_modal(HudModal::WorldMap); }); x += bw + gap;
    micro_button(make_rect(x, y, bw, bh), "opts", "Опц.\n[Esc]", color_f(0.58f, 0.66f, 0.80f),
                [this]() { toggle_modal(HudModal::Settings); });
}

void GameHUD::render_toast(int sw, int sh) {
    if (m_toast_timer > 0.0f && !m_toast_text.empty()) {
        const irr::core::recti tr(sw / 2 - 280, 92, sw / 2 + 280, 124);
        draw_panel(tr, color_f(0.05f, 0.06f, 0.10f, 0.86f), color_f(0.86f, 0.68f, 0.26f, 0.85f), 1);
        draw_text(m_font_14, m_toast_text, tr, color_f(0.99f, 0.86f, 0.38f), true, true);
    }
    const float portal_progress = m_world ? m_world->get_portal_cast_progress() : 0.0f;
    if (portal_progress > 0.0f) {
        const int bw = 420, bh = 18;
        const irr::core::recti bar(sw / 2 - bw / 2, sh / 2 - 92, sw / 2 + bw / 2, sh / 2 - 92 + bh);
        draw_panel(bar, color_f(0.04f, 0.06f, 0.10f, 0.92f), color_f(0.18f, 0.83f, 0.75f), 1);
        const irr::core::recti fill(bar.UpperLeftCorner.X + 2, bar.UpperLeftCorner.Y + 2,
            bar.UpperLeftCorner.X + 2 + static_cast<int>((bw - 4) * portal_progress), bar.LowerRightCorner.Y - 2);
        if (fill.getWidth() > 0) m_canvas.draw2DRectangle(color_f(0.18f, 0.83f, 0.75f), fill);
        draw_text(m_font_14, "Создание парных порталов...", make_rect(bar.UpperLeftCorner.X, bar.UpperLeftCorner.Y - 25, bw, 20),
                  color_f(0.88f, 0.96f, 0.98f), true, true);
    }
    if (m_world && m_world->is_fishing_active()) {
        const FishingPhase ph = m_world->get_fishing_phase();
        std::string rod_key_hint;
        for (int si = 0; si < ACTION_BAR_SLOTS; ++si) {
            if (m_slot_abilities[static_cast<size_t>(si)] == "fishing_rod") {
                rod_key_hint = " [" + key_short(m_keybinds.bar_keys[static_cast<size_t>(si)]) + "]";
                break;
            }
        }
        if (ph == FishingPhase::Biting) {
            const float pulse = 0.5f + 0.5f * std::sin(m_ui_time * 11.0f);
            const irr::core::recti bpanel(sw / 2 - 220, sh / 2 - 122, sw / 2 + 220, sh / 2 - 64);
            const irr::video::SColor bborder = lerp_color(color_f(0.24f, 0.90f, 0.98f), color_f(0.99f, 0.86f, 0.24f), pulse);
            draw_panel(bpanel, color_f(0.05f, 0.11f, 0.18f, 0.94f), bborder, 2);
            draw_text(m_font_18,
                      m_world->is_auto_fishing_enabled() ? "КЛЮЁТ! АВТОМАТИЧЕСКАЯ ПОДСЕЧКА" : "КЛЮЁТ! Нажмите «Удочка»" + rod_key_hint,
                      make_rect(bpanel.UpperLeftCorner.X + 8, bpanel.UpperLeftCorner.Y + 6, bpanel.getWidth() - 16, 26),
                      color_f(1.0f, 0.92f, 0.42f), true, true);
            const float bite_frac = clampf(m_world->get_fishing_bite_remaining() / 2.6f, 0.0f, 1.0f);
            draw_bar(make_rect(bpanel.UpperLeftCorner.X + 16, bpanel.LowerRightCorner.Y - 22, bpanel.getWidth() - 32, 12),
                     bite_frac, color_f(0.26f, 0.94f, 0.72f), color_f(0.04f, 0.06f, 0.10f, 0.95f),
                     bborder, "", nullptr);
        } else {
            const char* msg = (ph == FishingPhase::Casting) ? "Заброс поплавка..."
                            : ((ph == FishingPhase::Reeling) ? "Подсечка улова..." : "Ожидание поклёвки... (движение отменяет)");
            const irr::core::recti fpanel(sw / 2 - 180, sh / 2 - 106, sw / 2 + 180, sh / 2 - 78);
            draw_panel(fpanel, color_f(0.04f, 0.08f, 0.14f, 0.86f), color_f(0.26f, 0.74f, 0.94f), 1);
            draw_text(m_font_11, msg, fpanel, color_f(0.84f, 0.95f, 1.0f), true, true);
        }
    }
}

void GameHUD::render_modal_inventory(int sw, int sh) {
    const int w = 1040, h = 640;
    const int x0 = (sw - w) / 2;
    const int y0 = (sh - h) / 2;
    const irr::core::recti win(x0, y0, x0 + w, y0 + h);
    // Own picture is drawn a little larger than the window, so ornaments can stick out.
    // With an own picture the section backgrounds are not drawn: only cells, buttons and text.
    const bool own_skin = draw_hud_skin("hud_inventory", win);
    if (own_skin) m_own_window = true;
    else draw_window(win, 232);
    m_blocking_rects.push_back(win);

    const int lp_x = x0 + 12, lp_y = y0 + 64, lp_w = 416, lp_h = h - 76;
    const int rp_x = lp_x + lp_w + 12, rp_y = lp_y, rp_w = w - 24 - lp_w - 12, rp_h = lp_h;
    if (!own_skin) {
        draw_panel(make_rect(lp_x, lp_y, lp_w, lp_h), color_f(0.04f, 0.05f, 0.09f, 0.62f), color_f(0.45f, 0.38f, 0.24f), 2);
        draw_panel(make_rect(rp_x, rp_y, rp_w, rp_h), color_f(0.04f, 0.05f, 0.09f, 0.62f), color_f(0.45f, 0.38f, 0.24f), 2);
        draw_title_banner(win, "Персонаж и инвентарь", true);
    }

    begin_block("inv.portrait");
    // Header
    draw_panel(make_rect(x0 + 24, y0 + 10, 44, 44), color_f(0.04f, 0.05f, 0.08f), color_f(0.86f, 0.68f, 0.26f), 2);
    irr::video::ITexture* inventory_portrait = m_world->get_player_portrait_tex();
    if (!inventory_portrait) inventory_portrait = get_portrait_texture("necro");
    draw_icon(inventory_portrait, make_rect(x0 + 27, y0 + 13, 38, 38), irr::video::SColor(255, 255, 255, 255), nullptr, false);
    begin_block("inv.close");
    make_button(make_rect(x0 + w - 62, y0 + 10, 48, 44), "X", color_f(0.98f, 0.16f, 0.16f),
                [this]() { m_modal = HudModal::None; }, m_font_18);

    // Left Paperdoll Panel
    begin_block("inv.name");
    char banner[64];
    snprintf(banner, sizeof(banner), "НЕКРОМАНТ - УРОВЕНЬ %d", m_world->get_level());
    draw_text(m_font_14, banner, make_rect(lp_x, lp_y + 8, lp_w, 22), color_f(0.95f, 0.80f, 0.42f), true, true);

    const auto& eq = m_world->get_equipped_gear();
    auto draw_eq_slot = [&](const std::string& slot_id, int sx, int sy) {
        begin_block("inv.eq." + slot_id);
        const irr::core::recti br(sx, sy, sx + 52, sy + 52);
        auto it = eq.find(slot_id);
        if (it != eq.end() && it->second.valid) {
            const Item& item = it->second;
            const irr::video::SColor rc = LootSystem::get_rarity_color(item.rarity);
            const irr::video::SColor rbg = LootSystem::get_rarity_bg(item.rarity);
            const bool is_sel = (m_selected_source == "equip" && m_selected_slot_id == slot_id);
            draw_panel(br, rbg, is_sel ? color_f(0.99f, 0.86f, 0.32f) : rc, 2);
            draw_icon(get_item_icon(item.icon_key, rc), make_rect(sx + 4, sy + 4, 44, 44));
            if (item.upgrade_level > 0) {
                draw_text(m_font_11, "+" + std::to_string(item.upgrade_level), make_rect(sx + 4, sy + 2, 24, 14), color_f(0.99f, 0.85f, 0.30f));
            }
            m_click_zones.push_back(ClickZone{
                br,
                [this, slot_id]() {
                    m_selected_source = "equip";
                    m_selected_slot_id = slot_id;
                    m_selected_inv_idx = -1;
                    m_selected_bag_idx = -1;
                },
                [this, slot_id]() { m_world->unequip_gear(slot_id); },
                [this, item]() { set_item_tooltip(item, "equip"); }
            });
        } else {
            draw_panel(br, color_f(0.05f, 0.07f, 0.11f, 0.90f), color_f(0.26f, 0.30f, 0.38f), 2);
            draw_icon(get_item_icon(slot_id, color_f(0.32f, 0.36f, 0.44f)), make_rect(sx + 6, sy + 6, 40, 40),
                      irr::video::SColor(95, 130, 140, 160));
        }
        draw_text(m_font_11, label_text(LootSystem::get_slot_label(slot_id)), make_rect(sx - 6, sy + 53, 64, 14),
                  (it != eq.end() && it->second.valid) ? color_f(0.84f, 0.80f, 0.66f) : color_f(0.55f, 0.60f, 0.68f), true, true);
    };

    const auto& lslots = LootSystem::left_paperdoll_slots();
    for (size_t i = 0; i < lslots.size(); ++i) {
        draw_eq_slot(lslots[i], lp_x + 14, lp_y + 42 + static_cast<int>(i) * 76);
    }
    const auto& rslots = LootSystem::right_paperdoll_slots();
    for (size_t i = 0; i < rslots.size(); ++i) {
        draw_eq_slot(rslots[i], lp_x + lp_w - 66, lp_y + 42 + static_cast<int>(i) * 76);
    }

    begin_block("inv.model");
    // Center 3D Paperdoll RTT
    m_paperdoll_vp_rect = make_rect(lp_x + 84, lp_y + 40, 248, 300);
    draw_panel(m_paperdoll_vp_rect, color_f(0.03f, 0.04f, 0.08f, 0.25f), color_f(0.42f, 0.36f, 0.24f), 2);
    if (irr::video::ITexture* rtt = m_world->render_character_preview(m_paperdoll_spin_deg, m_frame_delta)) {
        const irr::core::dimension2du tsz = rtt->getOriginalSize();
        const irr::core::recti dst(m_paperdoll_vp_rect.UpperLeftCorner.X + 4, m_paperdoll_vp_rect.UpperLeftCorner.Y + 4,
                                   m_paperdoll_vp_rect.LowerRightCorner.X - 4, m_paperdoll_vp_rect.LowerRightCorner.Y - 4);
        const irr::core::recti src(0, 0, static_cast<irr::s32>(tsz.Width), static_cast<irr::s32>(tsz.Height));
        m_canvas.draw2DImage(rtt, dst, src, nullptr, nullptr, false);
    }
    make_button(make_rect(m_paperdoll_vp_rect.UpperLeftCorner.X + 6, m_paperdoll_vp_rect.UpperLeftCorner.Y + 6, 24, 24),
                "0", color_f(0.76f, 0.62f, 0.28f), [this]() { m_paperdoll_spin_deg = 0.0f; });
    draw_text(m_font_11, "ЛКМ — вращать 360°",
              make_rect(m_paperdoll_vp_rect.UpperLeftCorner.X, m_paperdoll_vp_rect.LowerRightCorner.Y - 19, m_paperdoll_vp_rect.getWidth(), 16),
              color_f(0.68f, 0.76f, 0.86f), true, true);

    m_paperdoll_vp_rect = m_canvas.hidden ? irr::core::recti(0, 0, 0, 0) : m_canvas.R(m_paperdoll_vp_rect);

    begin_block("inv.stats");
    // Center Stats box
    const irr::core::recti st_box(lp_x + 84, lp_y + 346, lp_x + 84 + 248, lp_y + 346 + 90);
    if (!own_skin) draw_panel(st_box, color_f(0.06f, 0.08f, 0.12f, 0.96f), color_f(0.32f, 0.36f, 0.44f), 1);
    const PlayerStatsSummary& st = m_world->get_stats_summary();
    const SquadCaps caps = m_world->compute_squad_caps();
    char sb1[64], sb2[80], sb3[64], sb4[64];
    snprintf(sb1, sizeof(sb1), "Интеллект: %d  ·  Выносл.: %d", st.intellect, st.stamina);
    snprintf(sb2, sizeof(sb2), "Магия: %d · Посох: %d · Броня: %d",
             static_cast<int>(std::lround(st.spell_power)), st.attack_damage, st.armor);
    snprintf(sb3, sizeof(sb3), "Крит: %d%%  ·  ОЗ: %d / МП: %d", st.crit_pct,
                  static_cast<int>(std::lround(m_world->get_max_hp())), static_cast<int>(std::lround(m_world->get_max_mana())));
    snprintf(sb4, sizeof(sb4), "Макс. армия: %d (вещи: +%d)", caps.total, st.max_minions_bonus);
    draw_text(m_font_11, sb1, make_rect(st_box.UpperLeftCorner.X + 4, st_box.UpperLeftCorner.Y + 6, st_box.getWidth() - 8, 18), color_f(0.92f, 0.94f, 0.98f), true, true);
    draw_text(m_font_11, sb2, make_rect(st_box.UpperLeftCorner.X + 4, st_box.UpperLeftCorner.Y + 26, st_box.getWidth() - 8, 18), color_f(0.92f, 0.94f, 0.98f), true, true);
    draw_text(m_font_11, sb3, make_rect(st_box.UpperLeftCorner.X + 4, st_box.UpperLeftCorner.Y + 46, st_box.getWidth() - 8, 18), color_f(0.84f, 0.92f, 0.98f), true, true);
    draw_text(m_font_11, sb4, make_rect(st_box.UpperLeftCorner.X + 4, st_box.UpperLeftCorner.Y + 66, st_box.getWidth() - 8, 18), color_f(0.32f, 0.90f, 0.75f), true, true);

    // Bottom 2 weapon/offhand slots
    const auto& bslots = LootSystem::bottom_paperdoll_slots();
    if (bslots.size() >= 2) {
        draw_eq_slot(bslots[0], lp_x + 144, lp_y + 448);
        draw_eq_slot(bslots[1], lp_x + 220, lp_y + 448);
    }

    // Right Panel: 8 Bag Slots + Inventory Grid + Inspector
    const auto& inv = m_world->get_inventory();
    int used_count = 0;
    for (const auto& it : inv) if (it.valid) ++used_count;

    begin_block("inv.bag_title");
    draw_text(m_font_14, label_text("Рюкзак · Дополнительные сумки (8 яч.)"), make_rect(rp_x + 12, rp_y + 8, 360, 20), color_f(0.95f, 0.80f, 0.42f));
    begin_block("inv.capacity");
    char cap_b[48];
    snprintf(cap_b, sizeof(cap_b), "Занято: %d / %zu яч.", used_count, inv.size());
    draw_text(m_font_14, cap_b, make_rect(rp_x + rp_w - 180, rp_y + 8, 168, 20), color_f(0.18f, 0.85f, 0.76f), true, true);

    begin_block("inv.bags");
    const auto& bags = m_world->get_bag_slots();
    if (!own_skin) draw_panel(make_rect(rp_x + 10, rp_y + 32, rp_w - 20, 60), color_f(0.05f, 0.07f, 0.11f, 0.94f), color_f(0.30f, 0.34f, 0.42f), 1);
    for (int i = 0; i < 8; ++i) {
        const int bx = rp_x + 18 + i * 71;
        const int by = rp_y + 38;
        const irr::core::recti br(bx, by, bx + 62, by + 48);
        const Item& b = bags[static_cast<size_t>(i)];
        if (b.valid) {
            const irr::video::SColor rc = LootSystem::get_rarity_color(b.rarity);
            const irr::video::SColor rbg = LootSystem::get_rarity_bg(b.rarity);
            draw_panel(br, rbg, rc, 2);
            draw_icon(get_item_icon("bag", rc), make_rect(bx + 11, by + 4, 40, 36));
            draw_text(m_font_11, "+" + std::to_string(b.bag_capacity), make_rect(bx + 26, by + 30, 32, 16), rc, true, true);
            m_click_zones.push_back(ClickZone{
                br,
                [this, i]() { m_selected_source = "bag"; m_selected_bag_idx = i; m_selected_inv_idx = -1; m_selected_slot_id.clear(); },
                [this, i]() { m_world->unequip_bag(i); },
                [this, b]() { set_item_tooltip(b, "bag"); }
            });
        } else {
            draw_panel(br, color_f(0.05f, 0.07f, 0.11f, 0.88f), color_f(0.24f, 0.28f, 0.34f), 1);
            draw_icon(get_item_icon("bag", color_f(0.32f, 0.36f, 0.44f)), make_rect(bx + 15, by + 8, 32, 32), irr::video::SColor(75, 120, 130, 140));
        }
    }

    begin_block("inv.hint");
    // Bags toolbar
    const int tb_y = rp_y + 100;
    draw_text(m_font_11, label_text("Сумки (ПКМ — надеть / использовать)"), make_rect(rp_x + 12, tb_y + 4, 290, 20), color_f(0.90f, 0.84f, 0.64f));
    begin_block("inv.autoloot");
    const std::string al_txt = std::string(m_world->is_auto_loot() ? "[V] " : "[ ] ") + label_text("Автолут");
    make_button(make_rect(rp_x + 310, tb_y, 92, 26), al_txt,
                m_world->is_auto_loot() ? color_f(0.28f, 0.88f, 0.56f) : color_f(0.45f, 0.50f, 0.58f),
                [this]() { m_world->set_auto_loot(!m_world->is_auto_loot()); });
    begin_block("inv.collect");
    make_button(make_rect(rp_x + 408, tb_y, 88, 26), label_text("Сбор") + " [" + key_short(m_keybinds.loot_key) + "]", color_f(0.28f, 0.84f, 0.50f),
                [this]() { m_world->collect_nearby_loot(); });
    begin_block("inv.shop");
    make_button(make_rect(rp_x + 502, tb_y, 86, 26), label_text("Лавка") + " [" + key_short(m_keybinds.shop_win) + "]", color_f(0.98f, 0.78f, 0.24f),
                [this]() { m_modal = HudModal::Shop; });

    begin_block("inv.grid");
    // Inventory Grid (8 cols, 4 visible rows = 32 cells scrollable)
    m_inv_scroll_rect = make_rect(rp_x + 10, rp_y + 132, rp_w - 20, 266);
    draw_panel(m_inv_scroll_rect, color_f(0.03f, 0.05f, 0.08f, 0.94f), color_f(0.32f, 0.36f, 0.44f), 1);

    const int total_rows = std::max(1, static_cast<int>((inv.size() + 7) / 8));
    const int vis_rows = 4;
    m_inv_scroll_row = clamp_i(m_inv_scroll_row, 0, std::max(0, total_rows - vis_rows));

    for (int row = 0; row < vis_rows; ++row) {
        const int r_idx = row + m_inv_scroll_row;
        if (r_idx >= total_rows) break;
        for (int col = 0; col < 8; ++col) {
            const int idx = r_idx * 8 + col;
            if (idx >= static_cast<int>(inv.size())) break;
            const int cx = m_inv_scroll_rect.UpperLeftCorner.X + 10 + col * 68;
            const int cy = m_inv_scroll_rect.UpperLeftCorner.Y + 10 + row * 62;
            const irr::core::recti cr(cx, cy, cx + 60, cy + 54);
            const Item& item = inv[static_cast<size_t>(idx)];
            if (item.valid) {
                const irr::video::SColor rc = LootSystem::get_rarity_color(item.rarity);
                const irr::video::SColor rbg = LootSystem::get_rarity_bg(item.rarity);
                const bool is_sel = (m_selected_source == "inv" && m_selected_inv_idx == idx);
                draw_panel(cr, rbg, is_sel ? color_f(0.99f, 0.86f, 0.32f) : rc, 2);
                draw_icon(get_item_icon(item.icon_key, rc), make_rect(cx + 8, cy + 5, 44, 44));

                std::string badge;
                irr::video::SColor bcol = color_f(0.96f, 0.94f, 0.88f);
                if (item.kind == "consumable") badge = std::to_string(item.count);
                else if (item.kind == "bag") { badge = "+" + std::to_string(item.bag_capacity); bcol = rc; }
                else {
                    auto eq_it = eq.find(item.slot);
                    const float cur_sc = (eq_it != eq.end() && eq_it->second.valid) ? LootSystem::get_item_score(eq_it->second) : 0.0f;
                    if (LootSystem::get_item_score(item) > cur_sc) {
                        draw_text(m_font_11, "^", make_rect(cx + 4, cy + 2, 16, 14), color_f(0.28f, 0.96f, 0.52f));
                    }
                    if (item.upgrade_level > 0) {
                        badge = "+" + std::to_string(item.upgrade_level);
                        bcol = color_f(0.99f, 0.85f, 0.32f);
                    }
                }
                if (!badge.empty()) {
                    draw_text(m_font_11, badge, make_rect(cx + 28, cy + 36, 28, 16), bcol, true, true);
                }

                m_click_zones.push_back(ClickZone{
                    cr,
                    [this, idx]() { m_selected_source = "inv"; m_selected_inv_idx = idx; m_selected_slot_id.clear(); m_selected_bag_idx = -1; },
                    [this, idx]() { m_world->equip_or_use_item(idx); },
                    [this, item]() { set_item_tooltip(item, "inv"); }
                });
            } else {
                draw_panel(cr, color_f(0.05f, 0.07f, 0.11f, 0.84f), color_f(0.20f, 0.24f, 0.30f), 1);
            }
        }
    }

    if (total_rows > vis_rows) {
        make_button(make_rect(m_inv_scroll_rect.LowerRightCorner.X - 30, m_inv_scroll_rect.UpperLeftCorner.Y + 8, 22, 24),
                    "^", color_f(0.55f, 0.65f, 0.78f), [this]() { m_inv_scroll_row = std::max(0, m_inv_scroll_row - 1); });
        make_button(make_rect(m_inv_scroll_rect.LowerRightCorner.X - 30, m_inv_scroll_rect.LowerRightCorner.Y - 32, 22, 24),
                    "v", color_f(0.55f, 0.65f, 0.78f), [this, total_rows, vis_rows]() {
                        m_inv_scroll_row = std::min(total_rows - vis_rows, m_inv_scroll_row + 1);
                    });
    }

    m_inv_scroll_rect = m_canvas.hidden ? irr::core::recti(0, 0, 0, 0) : m_canvas.R(m_inv_scroll_rect);

    begin_block("inv.info");
    // Inspector Box
    const irr::core::recti insp(rp_x + 10, rp_y + 406, rp_x + rp_w - 10, rp_y + 516);
    if (!own_skin) draw_panel(insp, color_f(0.06f, 0.08f, 0.13f, 0.96f), color_f(0.45f, 0.38f, 0.24f), 1);

    const Item* sel_item = nullptr;
    if (m_selected_source == "inv" && m_selected_inv_idx >= 0 && m_selected_inv_idx < static_cast<int>(inv.size()) && inv[static_cast<size_t>(m_selected_inv_idx)].valid) {
        sel_item = &inv[static_cast<size_t>(m_selected_inv_idx)];
    } else if (m_selected_source == "equip" && !m_selected_slot_id.empty()) {
        auto it = eq.find(m_selected_slot_id);
        if (it != eq.end() && it->second.valid) sel_item = &it->second;
    } else if (m_selected_source == "bag" && m_selected_bag_idx >= 0 && m_selected_bag_idx < 8 && bags[static_cast<size_t>(m_selected_bag_idx)].valid) {
        sel_item = &bags[static_cast<size_t>(m_selected_bag_idx)];
    }

    if (sel_item) {
        const irr::video::SColor rc = LootSystem::get_rarity_color(sel_item->rarity);
        draw_text(m_font_14, sel_item->name, make_rect(insp.UpperLeftCorner.X + 10, insp.UpperLeftCorner.Y + 8, 420, 20), rc);
        char sub[128];
        snprintf(sub, sizeof(sub), "%s · %s · Ур. %d · Цена: %d зол.",
                      LootSystem::get_rarity_label(sel_item->rarity).c_str(),
                      LootSystem::get_slot_label(sel_item->slot).c_str(),
                      sel_item->item_level, sel_item->gold_value);
        draw_text(m_font_11, sub, make_rect(insp.UpperLeftCorner.X + 10, insp.UpperLeftCorner.Y + 32, 420, 18), color_f(0.70f, 0.76f, 0.84f));
        draw_text(m_font_11, replace_newlines(LootSystem::format_item_stats(*sel_item), " · "),
                  make_rect(insp.UpperLeftCorner.X + 10, insp.UpperLeftCorner.Y + 54, 420, 48), color_f(0.34f, 0.88f, 0.55f));

        std::string eq_cap = "Снять в сумку";
        bool eq_disabled = false;
        if (m_selected_source == "inv") {
            if (sel_item->kind == "consumable") eq_cap = "Использовать";
            else if (sel_item->kind == "bag") eq_cap = "Надеть сумку";
            else if (sel_item->kind == "fish") { eq_cap = "Продать в лавке"; eq_disabled = true; }
            else eq_cap = "Надеть";
        }
        make_button(make_rect(insp.LowerRightCorner.X - 150, insp.UpperLeftCorner.Y + 8, 140, 28), eq_cap, color_f(0.22f, 0.74f, 0.97f), [this]() {
            if (m_selected_source == "inv" && m_selected_inv_idx >= 0) m_world->equip_or_use_item(m_selected_inv_idx);
            else if (m_selected_source == "equip" && !m_selected_slot_id.empty()) m_world->unequip_gear(m_selected_slot_id);
            else if (m_selected_source == "bag" && m_selected_bag_idx >= 0) m_world->unequip_bag(m_selected_bag_idx);
        }, nullptr, eq_disabled);
        char sell_cap[48];
        snprintf(sell_cap, sizeof(sell_cap), "Продать (+%d)", sel_item->gold_value);
        make_button(make_rect(insp.LowerRightCorner.X - 150, insp.UpperLeftCorner.Y + 41, 140, 28), sell_cap, color_f(0.96f, 0.72f, 0.24f),
                    [this]() { if (m_selected_source == "inv") m_world->sell_item(m_selected_inv_idx); },
                    nullptr, m_selected_source != "inv");
        make_button(make_rect(insp.LowerRightCorner.X - 150, insp.UpperLeftCorner.Y + 74, 140, 28), "Выбросить", color_f(0.94f, 0.30f, 0.30f),
                    [this]() { if (m_selected_source == "inv") m_world->discard_item(m_selected_inv_idx); },
                    nullptr, m_selected_source != "inv");
    } else {
        draw_text(m_font_14, "Выберите предмет (ЛКМ — осмотр, ПКМ — надеть)",
                  make_rect(insp.UpperLeftCorner.X + 10, insp.UpperLeftCorner.Y + 12, 540, 20), color_f(0.86f, 0.88f, 0.92f));
        draw_text(m_font_11, "Наведите курсор на предмет для подробной подсказки и сравнения.",
                  make_rect(insp.UpperLeftCorner.X + 10, insp.UpperLeftCorner.Y + 40, 540, 20), color_f(0.68f, 0.74f, 0.82f));
    }

    begin_block("inv.gold");
    // Gold footer
    char gstr[48];
    snprintf(gstr, sizeof(gstr), "%d зол.", m_world->get_gold());
    const irr::core::recti gf(rp_x + rp_w - 130, rp_y + rp_h - 36, rp_x + rp_w - 10, rp_y + rp_h - 8);
    draw_panel(gf, color_f(0.06f, 0.07f, 0.11f, 0.96f), color_f(0.76f, 0.58f, 0.22f), 1);
    draw_text(m_font_14, gstr, gf, color_f(0.99f, 0.84f, 0.32f), true, true);
    end_block();
}

void GameHUD::render_modal_talents(int sw, int sh) {
    const int w = 700, h = 676;
    const int x0 = (sw - w) / 2;
    const int y0 = std::max(8, (sh - h) / 2);
    const irr::core::recti win(x0, y0, x0 + w, y0 + h);
    const char* talent_window_skins[3] = {"talents_window_army", "talents_window_magic", "talents_window_blood"};
    irr::video::ITexture* talent_window = get_skin_texture(talent_window_skins[clamp_i(m_talent_tab, 0, 2)]);
    if (draw_hud_skin(talent_window_skins[clamp_i(m_talent_tab, 0, 2)], win)) m_own_window = true;
    else if (talent_window) draw_nine_slice(talent_window, win, 16, 250);
    else draw_window(win, 250);
    m_blocking_rects.push_back(win);

    const char* branch_keys[3] = {"army", "magic", "blood"};
    const char* branch_titles[3] = {"Повелитель нежити", "Тёмная магия", "Кровь и Кость"};
    const irr::video::SColor branch_cols[3] = {
        color_f(0.18f, 0.85f, 0.72f), color_f(0.24f, 0.76f, 0.98f), color_f(0.92f, 0.30f, 0.38f)
    };
    const irr::video::SColor active_bcol = branch_cols[m_talent_tab];

    begin_block("tal.portrait");
    // Header with portrait, branch accent, Spellbook quick link & close
    draw_panel(make_rect(x0 + 24, y0 + 8, 42, 42), color_f(0.04f, 0.05f, 0.08f), color_f(0.88f, 0.70f, 0.28f), 2);
    irr::video::ITexture* hdr_portrait = m_world->get_player_portrait_tex();
    if (!hdr_portrait) hdr_portrait = get_portrait_texture("lich");
    draw_icon(hdr_portrait, make_rect(x0 + 26, y0 + 10, 38, 38), irr::video::SColor(255, 255, 255, 255), nullptr, false);

    draw_title_banner(win, std::string("Таланты — ") + branch_titles[m_talent_tab]);
    begin_block("tal.book");
    make_button(make_rect(x0 + w - 126, y0 + 12, 74, 34), "Книга [" + key_short(m_keybinds.spellbook_win) + "]",
                color_f(0.68f, 0.46f, 0.96f), [this]() { m_modal = HudModal::Spellbook; }, m_font_11);
    begin_block("tal.close");
    make_button(make_rect(x0 + w - 46, y0 + 12, 34, 34), "X", color_f(0.86f, 0.24f, 0.24f),
                [this]() { m_modal = HudModal::None; }, m_font_14);

    const auto& defs = WorldData::get_talent_defs();
    const auto& ranks = m_world->get_talent_ranks();
    std::unordered_map<std::string, TalentDef> by_id;
    int spent[3] = {0, 0, 0};
    int max_pts[3] = {0, 0, 0};
    for (const auto& td : defs) {
        by_id[td.id] = td;
        const int r = (ranks.count(td.id) ? ranks.at(td.id) : 0);
        for (int b = 0; b < 3; ++b) {
            if (td.branch == branch_keys[b]) {
                spent[b] += r;
                max_pts[b] += td.max_rank;
            }
        }
    }

    // 3 Branch tabs (dynamic max points per branch)
    for (int b = 0; b < 3; ++b) {
        const std::string tab_id = "tal.tab" + std::to_string(b);
        begin_block(tab_id);
        char tb[160];
        snprintf(tb, sizeof(tb), "%s (%d/%d)", label_text(branch_titles[b]).c_str(), spent[b], max_pts[b]);
        const bool sel = (m_talent_tab == b);
        const irr::core::recti tab_r = make_rect(x0 + 14 + b * 226, y0 + 57, 220, 30);
        m_window_buttons.push_back({tab_id, tab_r, [this, b]() { m_talent_tab = b; m_selected_talent_id.clear(); }});
        make_button(tab_r, tb,
                    sel ? branch_cols[b] : color_f(0.36f, 0.34f, 0.28f),
                    [this, b]() { m_talent_tab = b; }, m_font_11, false,
                    sel ? color_f(0.11f, 0.14f, 0.20f, 0.98f) : color_f(0.07f, 0.09f, 0.14f, 0.94f));
    }

    begin_block("tal.tree");
    // Talent Canvas (6 rows x 3 columns)
    const irr::core::recti canvas(x0 + 14, y0 + 93, x0 + w - 14, y0 + h - 48);
    draw_panel(canvas, color_f(0.03f, 0.045f, 0.085f, 0.97f), color_f(0.48f, 0.40f, 0.22f), 2);
    irr::video::ITexture* branch_backdrop = get_skin_texture(std::string("talent_") + branch_keys[m_talent_tab]);
    if (!branch_backdrop) branch_backdrop = get_talent_backdrop_texture();
    draw_icon(branch_backdrop, make_rect(canvas.UpperLeftCorner.X + 2, canvas.UpperLeftCorner.Y + 2,
                                         canvas.getWidth() - 4, canvas.getHeight() - 4));

    const std::string active_branch = branch_keys[m_talent_tab];
    const int node_w = 42, node_h = 42;
    const int base_x = canvas.UpperLeftCorner.X + 95;
    const int base_y = canvas.UpperLeftCorner.Y + 8;

    auto node_pos = [&](int col, int row) -> irr::core::position2di {
        // 69px vertical step keeps a clean 10px gap below each 15px caption bar (no icon overlap).
        return irr::core::position2di(base_x + col * 210, base_y + row * 69);
    };

    // Connector lines with dark casing + bright inner branch/gold core
    for (const auto& td : defs) {
        if (td.branch != active_branch || td.req_id.empty()) continue;
        auto pit = by_id.find(td.req_id);
        if (pit == by_id.end()) continue;
        const irr::core::position2di p0 = node_pos(pit->second.col, pit->second.row);
        const irr::core::position2di p1 = node_pos(td.col, td.row);
        const int x_start = p0.X + node_w / 2;
        const int y_start = p0.Y + node_h + 1;
        const int x_end = p1.X + node_w / 2;
        const int y_end = p1.Y - 3;
        const int parent_rank = ranks.count(td.req_id) ? ranks.at(td.req_id) : 0;
        const bool unlocked = (parent_rank >= td.req_rank);
        const irr::video::SColor casing = color_f(0.03f, 0.04f, 0.07f, 0.95f);
        const irr::video::SColor ecol = unlocked ? color_f(0.98f, 0.80f, 0.26f) : color_f(0.30f, 0.35f, 0.44f);

        auto draw_segment = [&](int ax, int ay, int bx, int by, int half_w, irr::video::SColor col) {
            for (int ox = -half_w; ox <= half_w; ++ox) {
                m_canvas.draw2DLine(irr::core::position2di(ax + ox, ay), irr::core::position2di(bx + ox, by), col);
            }
            for (int oy = -half_w; oy <= half_w; ++oy) {
                m_canvas.draw2DLine(irr::core::position2di(ax, ay + oy), irr::core::position2di(bx, by + oy), col);
            }
        };

        auto draw_connector = [&](int half_w, irr::video::SColor col) {
            if (std::abs(x_start - x_end) <= 2) {
                draw_segment(x_start, y_start, x_end, y_end, half_w, col);
            } else {
                const int mid_y = (y_start + y_end) / 2;
                draw_segment(x_start, y_start, x_start, mid_y, half_w, col);
                draw_segment(x_start, mid_y, x_end, mid_y, half_w, col);
                draw_segment(x_end, mid_y, x_end, y_end, half_w, col);
            }
        };
        draw_connector(2, casing);
        draw_connector(1, ecol);

        // Crisp arrowhead
        for (int dy = -6; dy <= 0; ++dy) {
            const int hw = (-dy);
            m_canvas.draw2DLine(irr::core::position2di(x_end - hw - 1, y_end + dy), irr::core::position2di(x_end + hw + 1, y_end + dy), casing);
            m_canvas.draw2DLine(irr::core::position2di(x_end - hw, y_end + dy), irr::core::position2di(x_end + hw, y_end + dy), ecol);
        }
    }

    // Talent Nodes
    const int pts = m_world->get_talent_points();
    const int plvl = m_world->get_level();
    for (const auto& td : defs) {
        if (td.branch != active_branch) continue;
        const irr::core::position2di p = node_pos(td.col, td.row);
        const int cur = ranks.count(td.id) ? ranks.at(td.id) : 0;
        const bool req_met = td.req_id.empty() || ((ranks.count(td.req_id) ? ranks.at(td.req_id) : 0) >= td.req_rank);
        const bool lvl_met = (plvl >= td.min_level);
        const bool can_learn = (pts > 0 && cur < td.max_rank && lvl_met && req_met);
        const bool is_sel = (m_selected_talent_id == td.id);

        irr::video::SColor bd = color_f(0.34f, 0.38f, 0.46f);
        irr::video::SColor bg = color_f(0.06f, 0.08f, 0.12f, 0.96f);
        irr::video::SColor tint(255, 255, 255, 255);
        if (cur >= td.max_rank) {
            bd = color_f(0.99f, 0.78f, 0.22f);
            bg = color_f(0.20f, 0.15f, 0.05f, 0.98f);
        } else if (can_learn) {
            bd = color_f(0.24f, 0.94f, 0.48f);
            bg = color_f(0.07f, 0.20f, 0.12f, 0.98f);
        } else if (cur > 0) {
            bd = color_f(0.88f, 0.70f, 0.26f);
            bg = color_f(0.11f, 0.14f, 0.20f, 0.98f);
        } else {
            tint = irr::video::SColor(220, 92, 98, 114);
        }

        if (is_sel || can_learn || cur >= td.max_rank) {
            const irr::video::SColor halo = is_sel ? active_bcol : bd;
            draw_panel(make_rect(p.X - 2, p.Y - 2, node_w + 4, node_h + 4),
                       color_f(0.0f, 0.0f, 0.0f, 0.0f),
                       irr::video::SColor(180, halo.getRed(), halo.getGreen(), halo.getBlue()), 1, true);
        }

        const irr::core::recti nr(p.X, p.Y, p.X + node_w, p.Y + node_h);
        draw_panel(nr, bg, bd, 2, true);
        draw_panel(make_rect(p.X + 3, p.Y + 3, node_w - 6, node_h - 6), color_f(0.02f, 0.03f, 0.05f, 0.85f), color_f(0.12f, 0.14f, 0.20f), 1);
        draw_icon(get_talent_icon(td.id, active_bcol), make_rect(p.X + 4, p.Y + 4, node_w - 8, node_h - 8), tint);

        if (!lvl_met && cur == 0) {
            char lb[16];
            snprintf(lb, sizeof(lb), "Ур.%d", td.min_level);
            const irr::core::recti lbox(p.X - 2, p.Y - 2, p.X + 32, p.Y + 13);
            draw_panel(lbox, color_f(0.24f, 0.06f, 0.07f, 0.96f), color_f(0.88f, 0.28f, 0.28f), 1, true);
            draw_text(m_font_11, lb, lbox, color_f(0.99f, 0.72f, 0.70f), true, true);
        }

        char rb[16];
        snprintf(rb, sizeof(rb), "%d/%d", cur, td.max_rank);
        const irr::core::recti rbox(p.X + node_w - 28, p.Y + node_h - 14, p.X + node_w + 3, p.Y + node_h + 3);
        draw_panel(rbox, color_f(0.03f, 0.04f, 0.07f, 0.98f), bd, 1, true);
        draw_text(m_font_11, rb, rbox, (cur >= td.max_rank) ? color_f(0.99f, 0.85f, 0.35f) : (can_learn ? color_f(0.32f, 0.96f, 0.56f) : color_f(0.86f, 0.90f, 0.94f)), true, true);

        const irr::core::recti cap_bg = make_rect(p.X - 56, p.Y + node_h + 2, node_w + 112, 15);
        draw_panel(cap_bg, color_f(0.03f, 0.04f, 0.08f, 0.84f),
                   is_sel ? active_bcol : color_f(0.22f, 0.26f, 0.34f, 0.55f), 1, is_sel);
        const irr::video::SColor cap_c = (cur >= td.max_rank) ? color_f(0.98f, 0.86f, 0.44f)
            : (can_learn ? color_f(0.38f, 0.96f, 0.58f) : ((cur > 0) ? color_f(0.88f, 0.92f, 0.96f) : color_f(0.66f, 0.72f, 0.80f)));
        draw_text(m_font_11, truncate_utf8_px(m_font_11, td.name, cap_bg.getWidth() - 6), cap_bg, cap_c, true, true, true, &cap_bg);

        const std::string tid = td.id;
        m_click_zones.push_back(ClickZone{
            nr,
            [this, tid]() { m_selected_talent_id = tid; m_world->allocate_talent(tid); },
            nullptr,
            [this, td, cur, can_learn, by_id, tid]() { m_selected_talent_id = tid; set_talent_tooltip(td, cur, can_learn, by_id); }
        });
    }

    // Persistent description panel with branch accent bar
    const TalentDef* selected_talent = nullptr;
    for (const auto& td : defs) {
        if (td.branch != active_branch) continue;
        if (td.id == m_selected_talent_id) { selected_talent = &td; break; }
        if (!selected_talent) selected_talent = &td;
    }
    if (selected_talent) {
        begin_block("tal.info");
        const irr::core::recti info(canvas.UpperLeftCorner.X + 8, canvas.LowerRightCorner.Y - 102,
                                    canvas.LowerRightCorner.X - 8, canvas.LowerRightCorner.Y - 34);
        draw_panel(info, color_f(0.055f, 0.085f, 0.135f, 0.98f), active_bcol, 1);
        draw_panel(make_rect(info.UpperLeftCorner.X + 2, info.UpperLeftCorner.Y + 2, 4, info.getHeight() - 4),
                   active_bcol, active_bcol, 0);

        const int sel_rank = ranks.count(selected_talent->id) ? ranks.at(selected_talent->id) : 0;
        char title_r[128];
        snprintf(title_r, sizeof(title_r), "%s  [%d/%d · Мин. ур. %d]",
                 selected_talent->name.c_str(), sel_rank, selected_talent->max_rank, selected_talent->min_level);
        draw_text(m_font_11, title_r, make_rect(info.UpperLeftCorner.X + 12, info.UpperLeftCorner.Y + 4, info.getWidth() - 20, 15),
                  color_f(0.99f, 0.85f, 0.40f));

        const std::vector<std::string> desc_lines = wrap_utf8_lines(m_font_11, selected_talent->desc, {info.getWidth() - 22, info.getWidth() - 22});
        for (size_t li = 0; li < desc_lines.size() && li < 2; ++li) {
            draw_text(m_font_11, desc_lines[li], make_rect(info.UpperLeftCorner.X + 12, info.UpperLeftCorner.Y + 20 + static_cast<int>(li) * 14, info.getWidth() - 20, 14),
                      color_f(0.86f, 0.90f, 0.96f));
        }
        draw_text(m_font_11, "За ранг: " + selected_talent->per_rank,
                  make_rect(info.UpperLeftCorner.X + 12, info.LowerRightCorner.Y - 17, info.getWidth() - 20, 14),
                  color_f(0.34f, 0.92f, 0.56f));
    }

    // Cross-branch synergy indicators bar
    struct SynInfo { const char* tag; const char* title; const char* desc; bool active; };
    const int p_army = spent[0], p_magic = spent[1], p_blood = spent[2];
    const SynInfo syns[4] = {
        {"Армия+Магия (6+6)", "Пакт Армии и Магии",
         "При >=6 очках в Повелителе нежити и >=6 в Тёмной магии: шанс крита миньонов +12% и +18% урона магов и арбалетчиков.",
         p_army >= 6 && p_magic >= 6},
        {"Армия+Кровь (6+6)", "Некровампиризм Легиона",
         "При >=6 очках в Повелителе нежити и >=6 в Крови и Кости: +16% ОЗ всех миньонов и 12% их вампиризма.",
         p_army >= 6 && p_blood >= 6},
        {"Магия+Кровь (6+6)", "Багровый Покров",
         "При >=6 очках в Тёмной магии и >=6 в Крови и Кости: под Костяным щитом +15% силы магии и 12% ОЗ от макс. маны.",
         p_magic >= 6 && p_blood >= 6},
        {"Архилич (5+5+5)", "Слияние Архилича",
         "При >=5 очках в каждой из 3 веток: +10% ОЗ/маны/урона армии, -12% перезарядки заклинаний.",
         p_army >= 5 && p_magic >= 5 && p_blood >= 5}
    };
    begin_block("tal.synergy");
    const int syn_w = (canvas.getWidth() - 26) / 4;
    for (int s = 0; s < 4; ++s) {
        const irr::core::recti sr = make_rect(canvas.UpperLeftCorner.X + 8 + s * (syn_w + 3), canvas.LowerRightCorner.Y - 28, syn_w, 22);
        const irr::video::SColor scol = syns[s].active ? color_f(0.98f, 0.80f, 0.24f) : color_f(0.32f, 0.38f, 0.48f);
        draw_panel(sr, syns[s].active ? color_f(0.20f, 0.16f, 0.05f, 0.96f) : color_f(0.04f, 0.06f, 0.10f, 0.92f), scol, 1, syns[s].active);
        draw_text(m_font_11, syns[s].tag, sr, syns[s].active ? color_f(0.99f, 0.90f, 0.44f) : color_f(0.62f, 0.68f, 0.78f), true, true, true, &sr);
        m_click_zones.push_back(ClickZone{sr, nullptr, nullptr, [this, syn = syns[s]]() {
            m_tooltip = TooltipData{};
            m_tooltip.visible = true;
            m_tooltip.border_col = syn.active ? color_f(0.98f, 0.80f, 0.24f) : color_f(0.45f, 0.55f, 0.68f);
            m_tooltip.title_col = syn.active ? color_f(0.99f, 0.88f, 0.42f) : color_f(0.84f, 0.88f, 0.94f);
            m_tooltip.title = syn.title;
            m_tooltip.sub = syn.active ? "Синергия веток: АКТИВНА" : "Синергия веток: Не открыта";
            m_tooltip.stats = syn.desc;
        }});
    }

    begin_block("tal.reset");
    // Footer bar
    const int fy = y0 + h - 41;
    const int respec_c = m_world->get_respec_cost();
    std::string rtxt = "Сбросить";
    if (respec_c > 0) {
        char rb[48];
        snprintf(rb, sizeof(rb), "Сбросить (%d зол.)", respec_c);
        rtxt = rb;
    }
    make_button(make_rect(x0 + 14, fy, 170, 30), rtxt, color_f(0.76f, 0.28f, 0.22f),
                [this]() { m_world->respec_talents(); });

    begin_block("tal.points");
    char pstr[96];
    snprintf(pstr, sizeof(pstr), "Очков: %d · Армия: %d/%d (Ур. %d)",
                  pts, m_world->get_army_count(), m_world->compute_squad_caps().total, plvl);
    draw_text(m_font_14, pstr, make_rect(x0 + 190, fy, w - 336, 30), color_f(0.99f, 0.85f, 0.36f), true, true);

    begin_block("tal.accept");
    make_button(make_rect(x0 + w - 138, fy, 124, 30), "Принять", color_f(0.86f, 0.66f, 0.24f),
                [this]() { m_modal = HudModal::None; });
}

void GameHUD::render_modal_spellbook(int sw, int sh) {
    const int w = 820, h = 568;
    const int x0 = (sw - w) / 2;
    const int y0 = std::max(8, (sh - 134 - h) / 2);
    const irr::core::recti win(x0, y0, x0 + w, y0 + h);
    draw_window(win, 250);
    m_blocking_rects.push_back(win);
    draw_title_banner(win, "Книга умений");
    begin_block("book.hint");

    draw_text(m_font_11, "ЛКМ: перетащить на панель · ПКМ: применить",
              make_rect(x0 + 16, y0 + h - 28, w - 32, 16), color_f(0.72f, 0.80f, 0.90f), true, true);
    begin_block("book.close");
    make_button(make_rect(x0 + w - 128, y0 + 10, 116, 30), "Закрыть [" + key_short(m_keybinds.spellbook_win) + "]",
                color_f(0.86f, 0.30f, 0.30f), [this]() { m_modal = HudModal::None; });

    const std::array<const char*, 4> category_titles = {
        "Таланты некроманта", "Управление миньонами", "Рыбалка", "Скакуны"
    };
    const std::array<const char*, 4> category_descriptions = {
        "Все умения некроманта, призыв нежити, портал, автоатака посохом и навыки из талантов",
        "Приказы поведения и управления призванной армией",
        "Брёвенчатый плот, удочка и автоматическая ловля",
        "Приобретённые ездовые животные"
    };
    const int tab_w = (w - 28 - 3 * 8) / 4;
    for (int i = 0; i < 4; ++i) {
        const bool selected = (m_spellbook_category == i);
        const irr::core::recti tab = make_rect(x0 + 14 + i * (tab_w + 8), y0 + 56, tab_w, 32);
        const std::string tab_id = "book.tab" + std::to_string(i);
        begin_block(tab_id);
        m_window_buttons.push_back({tab_id, tab, [this, i]() { m_spellbook_category = i; m_spellbook_scroll_row = 0; }});
        make_button(tab, label_text(category_titles[static_cast<size_t>(i)]),
                    selected ? color_f(0.99f, 0.84f, 0.42f) : color_f(0.66f, 0.74f, 0.84f),
                    [this, i]() { m_spellbook_category = i; m_spellbook_scroll_row = 0; }, m_font_11, false,
                    selected ? color_f(0.16f, 0.23f, 0.34f, 0.98f) : color_f(0.05f, 0.07f, 0.12f, 0.96f));
    }

    begin_block("book.list");
    const irr::core::recti section = make_rect(x0 + 14, y0 + 94, w - 28, h - 124);
    draw_panel(section, color_f(0.032f, 0.044f, 0.076f, 0.97f), color_f(0.48f, 0.40f, 0.24f), 2);
    m_spellbook_scroll_rect = section;
    const int category = clamp_i(m_spellbook_category, 0, 3);
    draw_text(m_font_11, category_descriptions[static_cast<size_t>(category)],
              make_rect(section.UpperLeftCorner.X + 12, section.UpperLeftCorner.Y + 27, section.getWidth() - 24, 18),
              color_f(0.68f, 0.78f, 0.88f), false, true);

    const auto& defs = action_defs();
    const auto& order = spellbook_order();
    auto is_fish_skill = [](const std::string& id) {
        return id == "fishing_rod" || id == "auto_fishing" || id == "summon_raft";
    };
    auto is_horse_skill = [](const std::string& id) {
        return id == "mount_draft_horse" || id == "mount_skeleton_horse" || id == "mount_winged_lion";
    };
    auto is_minion_skill = [](const std::string& id) {
        return id == "attack_target";
    };
    auto belongs_to_category = [&](const std::string& id) {
        if (category == 1) return is_minion_skill(id);
        if (category == 2) return is_fish_skill(id);
        if (category == 3) return is_horse_skill(id);
        return !is_minion_skill(id) && !is_fish_skill(id) && !is_horse_skill(id);
    };

    std::vector<std::string> visible_order;
    for (const std::string& id : order) {
        if (belongs_to_category(id) && defs.find(id) != defs.end()) visible_order.push_back(id);
    }

    struct MinionModeCard {
        MinionCommandMode mode;
        const char* label;
        const char* title;
        const char* desc;
        const char* icon;
        irr::video::SColor accent;
    };
    const std::array<MinionModeCard, 5> mode_cards = {{
        {MinionCommandMode::AutoAggro, "АВТО", "Автобой (АВТО)",
         "Миньоны сами находят и атакуют ближайших врагов рядом с собой или героем.",
         "auto_attack", color_f(0.24f, 0.88f, 0.62f)},
        {MinionCommandMode::DefendNecromancer, "ЗАЩ", "Защита (ЗАЩ)",
         "Атакуют врагов, бьющих некроманта, и отвечают тем, кто атакует самих скелетов.",
         "bone_shield", color_f(0.28f, 0.72f, 0.98f)},
        {MinionCommandMode::FocusTarget, "ЦЕЛЬ", "Цель (ЦЕЛЬ)",
         "Все призванные миньоны бегут атаковать выбранную вами цель (ЛКМ или Tab).",
         "attack_target", color_f(0.96f, 0.34f, 0.28f)},
        {MinionCommandMode::FollowOnly, "СТОЙ", "Бездействие (СТОЙ)",
         "Останавливает все атаки: миньоны никого не бьют и просто бегут за вами.",
         "summon_minion", color_f(0.70f, 0.76f, 0.86f)},
        {MinionCommandMode::Patrol, "ПАТР", "Патруль (ПАТР)",
         "3 отдельные группы: всадники, танки с миньонами, маги с арбалетчиками. Работает верхом.",
         "auto_attack", color_f(0.82f, 0.68f, 0.30f)}
    }};

    const size_t total_cards = visible_order.size() + (category == 1 ? mode_cards.size() : 0);
    draw_text(m_font_14,
              std::string(category_titles[static_cast<size_t>(category)]) + " · " + std::to_string(total_cards),
              make_rect(section.UpperLeftCorner.X + 12, section.UpperLeftCorner.Y + 7, section.getWidth() - 24, 20),
              color_f(0.99f, 0.86f, 0.46f), false, true);

    const int gap_x = 10, gap_y = 8;
    const int ch = 68;
    const int total_rows = static_cast<int>((total_cards + 1) / 2);
    const int cards_region_y = section.UpperLeftCorner.Y + 50;
    const int cards_region_h = section.getHeight() - 72;
    const int visible_rows = std::max(1, (cards_region_h + gap_y) / (ch + gap_y));
    const int max_scroll_row = std::max(0, total_rows - visible_rows);
    m_spellbook_scroll_row = clamp_i(m_spellbook_scroll_row, 0, max_scroll_row);
    const bool needs_scroll = (max_scroll_row > 0);
    const int right_pad = needs_scroll ? 34 : 12;
    const int cw = (section.getWidth() - 12 - right_pad - gap_x) / 2;
    const int shown_rows = std::min(total_rows, visible_rows);
    const int content_h = shown_rows > 0 ? shown_rows * ch + (shown_rows - 1) * gap_y : 0;
    const int cards_y = needs_scroll
        ? cards_region_y
        : (cards_region_y + std::max(0, (cards_region_h - content_h) / 2));

    const MinionCommandMode active_mode = m_world->get_minion_command_mode();
    for (size_t i = 0; i < total_cards; ++i) {
        const int col = static_cast<int>(i % 2);
        const int row = static_cast<int>(i / 2);
        const int vis_row = row - m_spellbook_scroll_row;
        if (vis_row < 0 || vis_row >= visible_rows) continue;
        const int cx = section.UpperLeftCorner.X + 12 + col * (cw + gap_x);
        const int cy = cards_y + vis_row * (ch + gap_y);
        const irr::core::recti card(cx, cy, cx + cw, cy + ch);

        if (i < visible_order.size()) {
            const std::string& ab_id = visible_order[i];
            const ActionAbilityDef& def = defs.at(ab_id);
            const bool unlocked = m_world->is_ability_unlocked(ab_id);
            const bool fish_skill = is_fish_skill(ab_id);
            const bool horse_skill = is_horse_skill(ab_id);
            const bool hov = pt_in_rect(m_mouse_x, m_mouse_y, card);
            const irr::video::SColor bd = unlocked ? (hov ? lighten_col(def.color, 0.25f) : def.color) : color_f(0.28f, 0.32f, 0.40f);
            const irr::video::SColor bg = unlocked ? (hov ? color_f(0.09f, 0.13f, 0.21f, 0.98f) : color_f(0.06f, 0.09f, 0.15f, 0.96f))
                                                   : color_f(0.04f, 0.05f, 0.08f, 0.88f);
            draw_panel(card, bg, bd, hov ? 2 : 1, hov && unlocked);

            const irr::core::recti icon_box(cx + 7, cy + 8, cx + 59, cy + 60);
            draw_panel(icon_box, color_f(0.03f, 0.04f, 0.07f, 0.95f),
                       unlocked ? def.color : color_f(0.28f, 0.30f, 0.36f), 1, unlocked);
            const irr::video::SColor icon_tint = unlocked ? irr::video::SColor(255, 255, 255, 255) : irr::video::SColor(170, 105, 110, 125);
            draw_icon(get_ability_icon(ab_id, def.color), make_rect(cx + 11, cy + 12, 44, 44), icon_tint);

            const irr::core::recti title_r(cx + 68, cy + 7, cx + cw - 126, cy + 29);
            draw_text(m_font_14, truncate_utf8_px(m_font_14, def.full_name, title_r.getWidth()),
                      title_r, unlocked ? lighten_col(def.color, 0.28f) : color_f(0.60f, 0.64f, 0.72f), false, true, true, &title_r);

            std::string badge;
            irr::video::SColor bcol = color_f(0.38f, 0.82f, 1.0f);
            if (!unlocked) {
                badge = horse_skill ? "У Конюха" : (fish_skill ? "У Рыболова" : "В талантах");
                bcol = color_f(0.92f, 0.44f, 0.44f);
            } else if (ab_id == "auto_attack") {
                badge = m_world->is_auto_attack_enabled() ? "АВТО: ВКЛ" : "АВТО: ВЫКЛ";
                bcol = m_world->is_auto_attack_enabled() ? color_f(0.32f, 0.94f, 0.56f) : color_f(0.75f, 0.78f, 0.84f);
            } else if (ab_id == "summon_raft") {
                badge = m_world->is_on_raft() ? "НА ПЛОТУ" : "Готово";
                bcol = m_world->is_on_raft() ? color_f(0.32f, 0.94f, 0.56f) : color_f(0.34f, 0.90f, 0.62f);
            } else if (horse_skill) {
                const std::string want_id = (ab_id == "mount_skeleton_horse")
                    ? "skeleton"
                    : ((ab_id == "mount_winged_lion") ? "lion" : "draft");
                const bool riding_this = (m_world->is_mounted() || m_world->is_mount_transition()) &&
                                         m_world->get_active_mount_id() == want_id;
                badge = riding_this ? "ВЕРХОМ" : "Готово";
                bcol = riding_this ? color_f(0.32f, 0.94f, 0.56f) : color_f(0.96f, 0.82f, 0.36f);
            } else if (ab_id == "fishing_rod") {
                badge = m_world->is_fishing_active() ? "В ПРОЦЕССЕ" : "Готово";
                bcol = m_world->is_fishing_active() ? color_f(0.99f, 0.86f, 0.24f) : color_f(0.34f, 0.90f, 0.62f);
            } else if (ab_id == "auto_fishing") {
                badge = m_world->is_auto_fishing_enabled() ? "АВТО: ВКЛ" : "АВТО: ВЫКЛ";
                bcol = m_world->is_auto_fishing_enabled() ? color_f(0.32f, 0.94f, 0.56f) : color_f(0.75f, 0.78f, 0.84f);
            } else if (def.cost != "0") {
                badge = "Мана: " + def.cost;
            } else {
                badge = "Доступно";
                bcol = color_f(0.34f, 0.90f, 0.62f);
            }
            const irr::core::recti badge_r(cx + cw - 118, cy + 8, cx + cw - 8, cy + 29);
            draw_panel(badge_r, color_f(0.03f, 0.05f, 0.09f, 0.85f),
                       color_f(bcol.getRed() / 255.0f, bcol.getGreen() / 255.0f, bcol.getBlue() / 255.0f, 0.55f), 1, true);
            draw_text(m_font_11, badge, badge_r, bcol, true, true, true, &badge_r);

            const irr::core::recti desc_r(cx + 68, cy + 34, cx + cw - 8, cy + 59);
            draw_text(m_font_11, truncate_utf8_px(m_font_11, def.desc, desc_r.getWidth()),
                      desc_r, unlocked ? color_f(0.80f, 0.86f, 0.93f) : color_f(0.54f, 0.58f, 0.66f), false, true, true, &desc_r);

            m_click_zones.push_back(ClickZone{
                card,
                [this, ab_id]() {
                    m_drag_ability = ab_id;
                    m_drag_slot = -1;
                    m_drag_start_x = m_mouse_x;
                    m_drag_start_y = m_mouse_y;
                    m_drag_active = false;
                },
                [this, ab_id]() {
                    if (m_world) m_world->trigger_ability(ab_id);
                },
                [this, def, unlocked, fish_skill, horse_skill]() {
                    set_ability_tooltip(def);
                    m_tooltip.hint = unlocked
                        ? "Перетащите ЛКМ на слот панели действий · ПКМ — применить"
                        : (horse_skill
                            ? "Купите у Конюха в Святилище (10–15 зол.) · можно вынести на панель заранее"
                            : (fish_skill
                                ? "Изучите у Старого Рыболова в Святилище · можно вынести на панель заранее"
                                : "Откройте умение в окне Талантов [N] · можно вынести на панель заранее"));
                }
            });
        } else {
            const MinionModeCard& mc = mode_cards[i - visible_order.size()];
            const bool is_active = (active_mode == mc.mode);
            const bool hov = pt_in_rect(m_mouse_x, m_mouse_y, card);
            const irr::video::SColor bd = is_active ? mc.accent : (hov ? lighten_col(mc.accent, 0.22f) : darken_col(mc.accent, 0.28f));
            const irr::video::SColor bg = is_active
                ? color_f(0.10f, 0.16f, 0.22f, 0.98f)
                : (hov ? color_f(0.08f, 0.12f, 0.19f, 0.98f) : color_f(0.055f, 0.085f, 0.14f, 0.96f));
            draw_panel(card, bg, bd, is_active ? 2 : 1, is_active || hov);

            const irr::core::recti icon_box(cx + 7, cy + 8, cx + 59, cy + 60);
            draw_panel(icon_box, color_f(0.03f, 0.04f, 0.07f, 0.95f), mc.accent, 1, true);
            draw_icon(get_ability_icon(mc.icon, mc.accent), make_rect(cx + 11, cy + 12, 44, 44));

            const irr::core::recti title_r(cx + 68, cy + 7, cx + cw - 118, cy + 29);
            draw_text(m_font_14, truncate_utf8_px(m_font_14, mc.title, title_r.getWidth()),
                      title_r, lighten_col(mc.accent, 0.28f), false, true, true, &title_r);

            const irr::core::recti badge_r(cx + cw - 110, cy + 8, cx + cw - 8, cy + 29);
            const irr::video::SColor bcol = is_active ? color_f(0.32f, 0.94f, 0.56f) : color_f(0.75f, 0.80f, 0.88f);
            draw_panel(badge_r, color_f(0.03f, 0.05f, 0.09f, 0.85f),
                       color_f(bcol.getRed() / 255.0f, bcol.getGreen() / 255.0f, bcol.getBlue() / 255.0f, 0.55f), 1, true);
            draw_text(m_font_11, is_active ? "АКТИВНО" : "ВКЛЮЧИТЬ", badge_r, bcol, true, true, true, &badge_r);

            const irr::core::recti desc_r(cx + 68, cy + 34, cx + cw - 8, cy + 59);
            draw_text(m_font_11, truncate_utf8_px(m_font_11, mc.desc, desc_r.getWidth()),
                      desc_r, color_f(0.80f, 0.86f, 0.93f), false, true, true, &desc_r);

            m_click_zones.push_back(ClickZone{
                card,
                [this, mode = mc.mode]() { if (m_world) m_world->set_minion_command_mode(mode); },
                [this, mode = mc.mode]() { if (m_world) m_world->set_minion_command_mode(mode); },
                [this, mc]() {
                    m_tooltip = TooltipData{};
                    m_tooltip.visible = true;
                    m_tooltip.border_col = mc.accent;
                    m_tooltip.title_col = lighten_col(mc.accent, 0.30f);
                    m_tooltip.title = mc.title;
                    m_tooltip.sub = mc.desc;
                    m_tooltip.hint = "ЛКМ/ПКМ — переключить режим команды (также доступно над панелью действий).";
                }
            });
        }
    }

    if (needs_scroll) {
        const int sb_x = section.LowerRightCorner.X - 26;
        make_button(make_rect(sb_x, cards_region_y, 20, 24), "^", color_f(0.68f, 0.78f, 0.90f),
                    [this]() { m_spellbook_scroll_row = std::max(0, m_spellbook_scroll_row - 1); });
        make_button(make_rect(sb_x, cards_region_y + cards_region_h - 24, 20, 24), "v", color_f(0.68f, 0.78f, 0.90f),
                    [this, max_scroll_row]() { m_spellbook_scroll_row = std::min(max_scroll_row, m_spellbook_scroll_row + 1); });
        const int track_y = cards_region_y + 28;
        const int track_h = std::max(24, cards_region_h - 56);
        const irr::core::recti track(sb_x + 6, track_y, sb_x + 14, track_y + track_h);
        draw_panel(track, color_f(0.06f, 0.08f, 0.12f, 0.90f), color_f(0.28f, 0.34f, 0.44f), 1, false);
        const int thumb_h = std::max(18, (track_h * visible_rows) / std::max(1, total_rows));
        const int thumb_y = track_y + (max_scroll_row > 0
            ? ((track_h - thumb_h) * m_spellbook_scroll_row) / max_scroll_row
            : 0);
        draw_panel(make_rect(sb_x + 6, thumb_y, 8, thumb_h),
                   color_f(0.62f, 0.52f, 0.30f, 0.96f), color_f(0.92f, 0.78f, 0.44f), 1, false);
    }

    const std::string footer = needs_scroll
        ? (std::to_string(total_cards) + " умений в разделе · колесо мыши: строка " +
           std::to_string(m_spellbook_scroll_row + 1) + "–" +
           std::to_string(std::min(total_rows, m_spellbook_scroll_row + visible_rows)) +
           " из " + std::to_string(total_rows))
        : (std::to_string(total_cards) + " умений в разделе");
    draw_text(m_font_11, footer,
              make_rect(section.UpperLeftCorner.X + 12, section.LowerRightCorner.Y - 20, section.getWidth() - 24, 14),
              color_f(0.66f, 0.78f, 0.88f), false, true);
}

namespace {

std::string compass_bearing_ru(float dx, float dz) {
    float deg = std::atan2(dx, -dz) * (180.0f / PI_F);
    if (deg < 0.0f) deg += 360.0f;
    static const char* kDirs[8] = {"С (Север)", "СВ (Северо-Восток)", "В (Восток)", "ЮВ (Юго-Восток)",
                                   "Ю (Юг)", "ЮЗ (Юго-Запад)", "З (Запад)", "СЗ (Северо-Запад)"};
    const int idx = static_cast<int>(std::lround(deg / 45.0f)) % 8;
    return kDirs[idx];
}

std::string zone_nav_name(int zone_lvl) {
    if (zone_lvl <= 0) return "Святилище (Безопасная зона)";
    const auto& specs = WorldData::get_zone_specs();
    if (zone_lvl >= 1 && zone_lvl <= static_cast<int>(specs.size())) {
        const auto& sp = specs[static_cast<size_t>(zone_lvl - 1)];
        return "Зона " + std::to_string(sp.level) + " · " + sp.biome_name + " (" +
               std::to_string(sp.min_mob_level) + "–" + std::to_string(sp.max_mob_level) + " ур.)";
    }
    return "Зона 7 · Плато Цитадели (Боссы)";
}

} // namespace

void GameHUD::render_modal_quest_log(int sw, int sh) {
    if (!m_world || !m_driver) return;
    const int w = 880, h = 560;
    const int x0 = (sw - w) / 2;
    const int y0 = std::max(8, (sh - h) / 2);
    const irr::core::recti win(x0, y0, x0 + w, y0 + h);
    draw_window(win, 250);
    m_blocking_rects.push_back(win);
    draw_title_banner(win, "Журнал квестов");
    begin_block("qlog.close");

    make_button(make_rect(x0 + w - 126, y0 + 10, 114, 36), "Закрыть [" + key_short(m_keybinds.quests_win) + "]",
                color_f(0.94f, 0.27f, 0.27f), [this]() { m_modal = HudModal::None; }, m_font_11);

    begin_block("qlog.hint");
    draw_text(m_font_11, "Взять новые задания и сдать выполненные можно только лично у Хранителя Заветов в Святилище.",
              make_rect(x0 + 16, y0 + 50, w - 32, 18), color_f(0.95f, 0.84f, 0.44f), false, true);

    begin_block("qlog.list");
    const auto& active = m_world->get_active_quests();
    if (active.empty()) m_quest_log_index = 0;
    const irr::core::recti left_p(x0 + 12, y0 + 72, x0 + 306, y0 + h - 12);
    const irr::core::recti right_p(x0 + 314, y0 + 72, x0 + w - 12, y0 + h - 12);
    m_quest_list_rect = left_p;
    draw_panel(left_p, color_f(0.04f, 0.055f, 0.095f, 0.94f), color_f(0.34f, 0.42f, 0.54f), 2);

    draw_text(m_font_14, "Активные квесты (" + std::to_string(active.size()) + ")",
              make_rect(left_p.UpperLeftCorner.X + 10, left_p.UpperLeftCorner.Y + 8, left_p.getWidth() - 20, 22),
              color_f(0.98f, 0.86f, 0.44f));

    if (!active.empty()) {
        m_quest_log_index = clamp_i(m_quest_log_index, 0, static_cast<int>(active.size()) - 1);
        const int visible_rows = std::max(1, (left_p.getHeight() - 126) / 54);
        m_quest_list_scroll_row = clamp_i(m_quest_list_scroll_row, 0,
                                          std::max(0, static_cast<int>(active.size()) - visible_rows));
        if (m_quest_log_index < m_quest_list_scroll_row) m_quest_list_scroll_row = m_quest_log_index;
        if (m_quest_log_index >= m_quest_list_scroll_row + visible_rows)
            m_quest_list_scroll_row = m_quest_log_index - visible_rows + 1;
        const int list_end = std::min(static_cast<int>(active.size()), m_quest_list_scroll_row + visible_rows);
        for (int i = m_quest_list_scroll_row; i < list_end; ++i) {
            const auto& aq = active[static_cast<size_t>(i)];
            const QuestDef* def = GameWorld::find_quest_def(aq.quest_id);
            if (!def) continue;
            const int ry = left_p.UpperLeftCorner.Y + 36 + i * 54;
            if (ry + 50 > left_p.LowerRightCorner.Y - 64) break;
            const irr::core::recti row_r(left_p.UpperLeftCorner.X + 8, ry, left_p.LowerRightCorner.X - 8, ry + 48);
            const bool sel = (i == m_quest_log_index);
            const irr::video::SColor bd = aq.ready_to_turn_in
                ? color_f(0.34f, 0.94f, 0.50f)
                : (sel ? color_f(0.26f, 0.86f, 0.92f) : color_f(0.30f, 0.36f, 0.46f));
            draw_panel(row_r, sel ? color_f(0.10f, 0.18f, 0.26f, 0.98f) : color_f(0.06f, 0.08f, 0.13f, 0.94f), bd, sel ? 2 : 1);
            const irr::core::recti tr(row_r.UpperLeftCorner.X + 8, row_r.UpperLeftCorner.Y + 4, row_r.LowerRightCorner.X - 8, row_r.UpperLeftCorner.Y + 22);
            draw_text(m_font_11, truncate_utf8_px(m_font_11, def->title, tr.getWidth()), tr,
                      aq.ready_to_turn_in ? color_f(0.42f, 0.98f, 0.56f) : color_f(0.96f, 0.94f, 0.86f), false, true, true, &tr);
            std::string st_txt = aq.ready_to_turn_in ? "ГОТОВО · к Хранителю!" : ("Зона " + std::to_string(def->target_zone) + " · ур. " + std::to_string(def->min_level) + "–" + std::to_string(def->max_level));
            draw_text(m_font_11, st_txt, make_rect(row_r.UpperLeftCorner.X + 8, row_r.UpperLeftCorner.Y + 24, row_r.getWidth() - 16, 18),
                      aq.ready_to_turn_in ? color_f(0.68f, 0.98f, 0.72f) : color_f(0.58f, 0.78f, 0.90f));
            m_click_zones.push_back(ClickZone{row_r, [this, i]() {
                m_quest_log_index = i;
                m_quest_list_scroll_row = i;
            }, nullptr, nullptr});
        }
    } else {
        const int empty_x = left_p.UpperLeftCorner.X + 12;
        const int empty_y = left_p.UpperLeftCorner.Y + 46;
        const int empty_w = left_p.getWidth() - 24;
        const irr::video::SColor empty_col = color_f(0.76f, 0.82f, 0.90f);
        draw_text(m_font_11, "У вас пока нет активных", make_rect(empty_x, empty_y, empty_w, 18), empty_col);
        draw_text(m_font_11, "заданий.", make_rect(empty_x, empty_y + 20, empty_w, 18), empty_col);
        draw_text(m_font_11, "Подойдите к Хранителю Заветов", make_rect(empty_x, empty_y + 60, empty_w, 18), empty_col);
        draw_text(m_font_11, "в Святилище и нажмите ЛКМ,", make_rect(empty_x, empty_y + 80, empty_w, 18), empty_col);
        draw_text(m_font_11, "чтобы взять квест под ваш", make_rect(empty_x, empty_y + 100, empty_w, 18), empty_col);
        draw_text(m_font_11, "текущий уровень.", make_rect(empty_x, empty_y + 120, empty_w, 18), empty_col);
    }

    // Bottom status card on left showing available quests waiting at Sanctuary
    {
        const int available_count = m_world->get_available_quest_count();
        const irr::core::recti info_r(left_p.UpperLeftCorner.X + 8, left_p.LowerRightCorner.Y - 56, left_p.LowerRightCorner.X - 8, left_p.LowerRightCorner.Y - 8);
        draw_panel(info_r, color_f(0.06f, 0.09f, 0.14f, 0.95f), color_f(0.28f, 0.68f, 0.64f), 1);
        char avb[96];
        snprintf(avb, sizeof(avb), "Доступно у NPC (ур. %d): %d", m_world->get_level(), available_count);
        draw_text(m_font_11, avb, make_rect(info_r.UpperLeftCorner.X + 8, info_r.UpperLeftCorner.Y + 6, info_r.getWidth() - 16, 18), color_f(0.36f, 0.94f, 0.88f));
        draw_text(m_font_11, "Святилище: рядом с Моргрейном", make_rect(info_r.UpperLeftCorner.X + 8, info_r.UpperLeftCorner.Y + 25, info_r.getWidth() - 16, 18), color_f(0.84f, 0.86f, 0.92f));
    }

    begin_block("qlog.details");
    draw_panel(right_p, color_f(0.045f, 0.06f, 0.105f, 0.94f), color_f(0.38f, 0.56f, 0.64f), 2);
    // Right column: Quest Briefing, Objectives, Live Compass Navigation & Rewards (strictly read-only!)
    const int rx = right_p.UpperLeftCorner.X + 14;
    const int rw = right_p.getWidth() - 28;
    int ry = right_p.UpperLeftCorner.Y + 36;

    const irr::core::vector3df ppos = m_world->get_player_pos();
    const irr::core::vector3df qpos = m_world->get_quest_npc_pos();

    if (!active.empty()) {
        const auto& aq = active[static_cast<size_t>(m_quest_log_index)];
        make_button(make_rect(right_p.LowerRightCorner.X - 128, right_p.UpperLeftCorner.Y + 8, 114, 24),
                    "Отменить квест", color_f(0.94f, 0.30f, 0.28f),
                    [this, quest_id = aq.quest_id]() {
                        if (!m_world) return;
                        m_modal = HudModal::None;
                        m_quest_log_index = 0;
                        m_world->cancel_quest(quest_id);
                    });
        const QuestDef* def = GameWorld::find_quest_def(aq.quest_id);
        if (def) {
            draw_text(m_font_18, def->title, make_rect(rx, ry + 2, rw - 134, 26), color_f(0.99f, 0.88f, 0.44f));
            draw_text(m_font_11, aq.ready_to_turn_in ? "[ГОТОВО К СДАЧЕ]" : ("[Ур. " + std::to_string(def->min_level) + "–" + std::to_string(def->max_level) + "]"),
                      make_rect(rx + rw - 128, ry + 6, 128, 20),
                      aq.ready_to_turn_in ? color_f(0.36f, 0.98f, 0.54f) : color_f(0.42f, 0.86f, 0.98f), true, true);
            ry += 32;

            // What to do box
            const irr::core::recti instr_box(rx, ry, rx + rw, ry + 78);
            draw_panel(instr_box, color_f(0.06f, 0.08f, 0.13f, 0.95f), color_f(0.30f, 0.36f, 0.48f), 1);
            draw_text(m_font_11, "Что нужно сделать:", make_rect(rx + 8, ry + 4, rw - 16, 16), color_f(0.96f, 0.82f, 0.42f));
            const auto lines = wrap_utf8_lines(m_font_11, def->instructions, {rw - 18, rw - 18, rw - 18});
            for (size_t li = 0; li < lines.size(); ++li) {
                draw_text(m_font_11, lines[li], make_rect(rx + 8, ry + 22 + static_cast<int>(li) * 16, rw - 16, 16), color_f(0.88f, 0.92f, 0.96f));
            }
            ry += 86;

            // Objectives progress bars
            draw_text(m_font_14, "Прогресс целей:", make_rect(rx, ry, rw, 20), color_f(0.36f, 0.90f, 0.92f));
            ry += 24;
            for (size_t oi = 0; oi < def->objectives.size(); ++oi) {
                const auto& obj = def->objectives[oi];
                const int cur = (oi < aq.progress.size()) ? aq.progress[oi] : 0;
                const bool done = cur >= obj.required_count;
                char obuf[160];
                snprintf(obuf, sizeof(obuf), "%s%s: %d / %d", done ? "[V] " : "• ", obj.label.c_str(), cur, obj.required_count);
                const float frac = static_cast<float>(cur) / static_cast<float>(std::max(1, obj.required_count));
                draw_bar(make_rect(rx, ry, rw, 22), frac,
                         done ? color_f(0.22f, 0.80f, 0.42f) : color_f(0.20f, 0.62f, 0.88f),
                         color_f(0.04f, 0.05f, 0.08f), color_f(0.38f, 0.46f, 0.58f), obuf, m_font_11);
                ry += 27;
            }

            // Live Approximate Navigation Box
            ry += 6;
            const irr::core::recti nav_box(rx, ry, rx + rw, ry + 96);
            draw_panel(nav_box, color_f(0.05f, 0.10f, 0.14f, 0.96f),
                       aq.ready_to_turn_in ? color_f(0.34f, 0.94f, 0.50f) : color_f(0.24f, 0.84f, 0.86f), 1);

            float target_x = qpos.X;
            float target_z = qpos.Z;
            std::string nav_title;
            std::string nav_dist_line;

            if (aq.ready_to_turn_in) {
                const float dx = qpos.X - ppos.X;
                const float dz = qpos.Z - ppos.Z;
                const float d = std::hypot(dx, dz);
                nav_title = "Навигация: Вернитесь в Святилище к Хранителю Заветов";
                if (d <= 9.5f) {
                    nav_dist_line = "Вы уже рядом с Хранителем! Закройте папку и нажмите на него ЛКМ.";
                } else {
                    char nb[160];
                    snprintf(nb, sizeof(nb), "Направление: %s · ~%d м от вас", compass_bearing_ru(dx, dz).c_str(), static_cast<int>(std::lround(d)));
                    nav_dist_line = nb;
                }
            } else {
                float min_r = SAFE_ZONE_RADIUS + 14.0f, max_r = 536.0f;
                if (def->target_zone >= 1 && def->target_zone <= 6) {
                    const auto& specs = WorldData::get_zone_specs();
                    const auto& zs = specs[static_cast<size_t>(def->target_zone - 1)];
                    min_r = zs.min_radius;
                    max_r = zs.max_radius;
                } else if (def->target_zone >= 7) {
                    min_r = BOSS_ZONE_MIN_RADIUS;
                    max_r = BOSS_ZONE_MAX_RADIUS;
                }
                const float pr = std::hypot(ppos.X, ppos.Z);
                const float mid_r = (min_r + max_r) * 0.5f;
                const float ang = (pr > 6.0f) ? std::atan2(ppos.Z, ppos.X) : 0.0f;
                target_x = std::cos(ang) * mid_r;
                target_z = std::sin(ang) * mid_r;
                const float dx = target_x - ppos.X;
                const float dz = target_z - ppos.Z;
                nav_title = "Ориентир: " + zone_nav_name(def->target_zone);
                if (pr >= min_r && pr <= max_r + 3.0f) {
                    char nb[160];
                    snprintf(nb, sizeof(nb), "Вы в нужной зоне (радиус %d м из %d–%d м). Ищите цели вокруг!",
                                  static_cast<int>(std::lround(pr)), static_cast<int>(std::lround(min_r)), static_cast<int>(std::lround(max_r)));
                    nav_dist_line = nb;
                } else {
                    const float dist_to_edge = (pr < min_r) ? (min_r - pr) : (pr - max_r);
                    char nb[160];
                    snprintf(nb, sizeof(nb), "Двигайтесь %s (%s от центра) · ~%d м до границы зоны",
                                  (pr < min_r) ? "от центра острова" : "ближе к центру",
                                  compass_bearing_ru(dx, dz).c_str(),
                                  static_cast<int>(std::lround(dist_to_edge)));
                    nav_dist_line = nb;
                }
            }

            // Mini visual compass needle inside navigation box
            const int ncx = rx + rw - 44;
            const int ncy = ry + 48;
            draw_circle_filled(ncx, ncy, 28, color_f(0.03f, 0.06f, 0.09f));
            draw_circle_outline(ncx, ncy, 28, color_f(0.76f, 0.64f, 0.28f), 24);
            draw_text(m_font_11, "С", make_rect(ncx - 8, ncy - 28, 16, 12), color_f(0.95f, 0.84f, 0.44f), true, true);
            {
                const float dx = target_x - ppos.X;
                const float dz = target_z - ppos.Z;
                const float len = std::hypot(dx, dz);
                if (len > 1.0f) {
                    const float ux = dx / len;
                    const float uy = dz / len;
                    const irr::core::position2di tip(ncx + static_cast<int>(std::lround(ux * 19.0f)),
                                                     ncy + static_cast<int>(std::lround(uy * 19.0f)));
                    m_canvas.draw2DLine(irr::core::position2di(ncx, ncy), tip,
                                         aq.ready_to_turn_in ? color_f(0.36f, 0.98f, 0.54f) : color_f(0.99f, 0.86f, 0.24f));
                    draw_circle_filled(tip.X, tip.Y, 3, color_f(0.99f, 0.90f, 0.36f));
                } else {
                    draw_circle_filled(ncx, ncy, 5, color_f(0.36f, 0.98f, 0.54f));
                }
            }

            draw_text(m_font_14, nav_title, make_rect(rx + 10, ry + 8, rw - 92, 22), color_f(0.36f, 0.96f, 0.88f));
            const auto nlines = wrap_utf8_lines(m_font_11, nav_dist_line, {rw - 96, rw - 96});
            for (size_t li = 0; li < nlines.size(); ++li) {
                draw_text(m_font_11, nlines[li], make_rect(rx + 10, ry + 34 + static_cast<int>(li) * 18, rw - 96, 18), color_f(0.92f, 0.94f, 0.98f));
            }
            draw_text(m_font_11, "Ориентир также отмечен жёлтым маяком на радаре и карте [M].",
                      make_rect(rx + 10, ry + 72, rw - 96, 18), color_f(0.72f, 0.80f, 0.88f));

            // Reward footer (read-only preview)
            const irr::core::recti rew_r(rx, right_p.LowerRightCorner.Y - 56, rx + rw, right_p.LowerRightCorner.Y - 10);
            draw_panel(rew_r, color_f(0.06f, 0.08f, 0.12f, 0.95f), color_f(0.76f, 0.62f, 0.26f), 1);
            std::string rew_txt = "Награда у Хранителя Заветов: +" + std::to_string(def->reward_xp) + " опыта · +" + std::to_string(def->reward_gold) + " зол.";
            if (!def->reward_rarity.empty()) {
                rew_txt += " · Экипировка (" + LootSystem::get_rarity_label(def->reward_rarity) + ", " + std::to_string(def->reward_item_level) + " ур.)";
            }
            draw_text(m_font_11, rew_txt, rew_r, color_f(0.99f, 0.88f, 0.44f), true, true);
        }
    } else {
        const float dx = qpos.X - ppos.X;
        const float dz = qpos.Z - ppos.Z;
        const float d = std::hypot(dx, dz);
        draw_text(m_font_18, "Поручения Святилища", make_rect(rx, ry, rw, 28), color_f(0.98f, 0.86f, 0.44f));
        ry += 38;
        char nb[256];
        snprintf(nb, sizeof(nb),
                      "Хранитель Заветов ждёт вас в Святилище рядом с Интендантом Моргрейном.\n\nНаправление до Святилища: %s (~%d м от вас).\nПодойдите вплотную к нему и нажмите ЛКМ, чтобы выбрать квест вашего уровня!",
                      compass_bearing_ru(dx, dz).c_str(), static_cast<int>(std::lround(d)));
        draw_text(m_font_14, nb, make_rect(rx, ry, rw, 160), color_f(0.88f, 0.92f, 0.96f));
    }
}

void GameHUD::render_modal_quest_giver(int sw, int sh) {
    if (!m_world->is_near_quest_npc() && !m_layout_edit) {
        m_modal = HudModal::None;
        return;
    }

    const int w = 860, h = 550;
    const int x0 = (sw - w) / 2;
    const int y0 = std::max(8, (sh - h) / 2);
    const irr::core::recti win(x0, y0, x0 + w, y0 + h);
    draw_window(win, 250);
    m_blocking_rects.push_back(win);
    draw_title_banner(win, "Хранитель Заветов");
    begin_block("qgiv.close");

    make_button(make_rect(x0 + w - 120, y0 + 10, 108, 36), "Закрыть [Esc]",
                color_f(0.94f, 0.27f, 0.27f), [this]() { m_modal = HudModal::None; }, m_font_11);

    struct Entry {
        int mode = 0; // 0=turn-in, 1=available, 2=active_wip
        QuestDef def;
        std::vector<int> progress;
    };
    std::vector<Entry> entries;

    const auto& active = m_world->get_active_quests();
    for (const auto& aq : active) {
        if (!aq.ready_to_turn_in) continue;
        if (const QuestDef* d = GameWorld::find_quest_def(aq.quest_id)) {
            entries.push_back({0, *d, aq.progress});
        }
    }
    for (const auto& av : m_world->get_available_quests()) {
        entries.push_back({1, av, std::vector<int>(av.objectives.size(), 0)});
    }
    for (const auto& aq : active) {
        if (aq.ready_to_turn_in) continue;
        if (const QuestDef* d = GameWorld::find_quest_def(aq.quest_id)) {
            entries.push_back({2, *d, aq.progress});
        }
    }

    begin_block("qgiv.list");
    const irr::core::recti left_p(x0 + 12, y0 + 54, x0 + 304, y0 + h - 12);
    const irr::core::recti right_p(x0 + 312, y0 + 54, x0 + w - 12, y0 + h - 12);
    draw_panel(left_p, color_f(0.04f, 0.055f, 0.095f, 0.94f), color_f(0.36f, 0.42f, 0.54f), 2);

    draw_text(m_font_14, "Доступные и текущие:", make_rect(left_p.UpperLeftCorner.X + 10, left_p.UpperLeftCorner.Y + 8, left_p.getWidth() - 20, 22), color_f(0.95f, 0.86f, 0.48f));

    if (entries.empty()) {
        draw_text(m_font_14, "Все поручения для вашего\nтекущего уровня выполнены!\n\nПовышайте уровень, чтобы\nоткрылись новые задания\nдля более дальних зон.",
                  make_rect(left_p.UpperLeftCorner.X + 12, left_p.UpperLeftCorner.Y + 46, left_p.getWidth() - 24, 180),
                  color_f(0.78f, 0.86f, 0.94f));
        begin_block("qgiv.details");
        draw_panel(right_p, color_f(0.045f, 0.06f, 0.105f, 0.94f), color_f(0.46f, 0.52f, 0.62f), 2);
        return;
    }

    m_quest_giver_index = clamp_i(m_quest_giver_index, 0, static_cast<int>(entries.size()) - 1);
    for (int i = 0; i < static_cast<int>(entries.size()); ++i) {
        const auto& en = entries[static_cast<size_t>(i)];
        const int ry = left_p.UpperLeftCorner.Y + 36 + i * 54;
        if (ry + 50 > left_p.LowerRightCorner.Y - 8) break;
        const irr::core::recti rr(left_p.UpperLeftCorner.X + 8, ry, left_p.LowerRightCorner.X - 8, ry + 48);
        const bool sel = (i == m_quest_giver_index);
        const irr::video::SColor bd = (en.mode == 0) ? color_f(0.34f, 0.94f, 0.50f)
                                    : ((en.mode == 1) ? color_f(0.98f, 0.82f, 0.26f) : color_f(0.42f, 0.56f, 0.72f));
        draw_panel(rr, sel ? color_f(0.11f, 0.16f, 0.24f, 0.98f) : color_f(0.06f, 0.08f, 0.13f, 0.94f), bd, sel ? 2 : 1);
        const std::string tag = (en.mode == 0) ? "[?] Сдать" : ((en.mode == 1) ? "[!] Новое" : "[…] В работе");
        const irr::core::recti tr(rr.UpperLeftCorner.X + 8, rr.UpperLeftCorner.Y + 4, rr.LowerRightCorner.X - 8, rr.UpperLeftCorner.Y + 22);
        draw_text(m_font_11, truncate_utf8_px(m_font_11, en.def.title, tr.getWidth()), tr, color_f(0.98f, 0.94f, 0.84f), false, true, true, &tr);
        draw_text(m_font_11, tag + " · Ур. " + std::to_string(en.def.min_level) + "–" + std::to_string(en.def.max_level),
                  make_rect(rr.UpperLeftCorner.X + 8, rr.UpperLeftCorner.Y + 24, rr.getWidth() - 16, 18), bd);
        m_click_zones.push_back(ClickZone{rr, [this, i]() { m_quest_giver_index = i; }, nullptr, nullptr});
    }

    const Entry& sel_e = entries[static_cast<size_t>(m_quest_giver_index)];
    begin_block("qgiv.details");
    draw_panel(right_p, color_f(0.045f, 0.06f, 0.105f, 0.94f), color_f(0.46f, 0.52f, 0.62f), 2);
    const int rx = right_p.UpperLeftCorner.X + 14;
    const int rw = right_p.getWidth() - 28;
    int ry = right_p.UpperLeftCorner.Y + 14;

    draw_text(m_font_18, sel_e.def.title, make_rect(rx, ry, rw, 26), color_f(0.99f, 0.88f, 0.44f));
    ry += 28;
    draw_text(m_font_11, zone_nav_name(sel_e.def.target_zone), make_rect(rx, ry, rw, 18), color_f(0.36f, 0.92f, 0.88f));
    ry += 24;

    // NPC dialogue quote
    const irr::core::recti sum_box(rx, ry, rx + rw, ry + 64);
    draw_panel(sum_box, color_f(0.06f, 0.08f, 0.12f, 0.95f), color_f(0.32f, 0.38f, 0.48f), 1);
    const auto slines = wrap_utf8_lines(m_font_11, sel_e.def.summary, {rw - 18, rw - 18, rw - 18});
    for (size_t li = 0; li < slines.size(); ++li) {
        draw_text(m_font_11, slines[li], make_rect(rx + 8, ry + 6 + static_cast<int>(li) * 17, rw - 16, 17), color_f(0.90f, 0.92f, 0.96f));
    }
    ry += 72;

    draw_text(m_font_14, "Цели поручения:", make_rect(rx, ry, rw, 20), color_f(0.96f, 0.82f, 0.42f));
    ry += 24;
    for (size_t oi = 0; oi < sel_e.def.objectives.size(); ++oi) {
        const auto& obj = sel_e.def.objectives[oi];
        const int cur = (oi < sel_e.progress.size()) ? sel_e.progress[oi] : 0;
        char obuf[160];
        if (sel_e.mode == 1) {
            snprintf(obuf, sizeof(obuf), "• %s: %d", obj.label.c_str(), obj.required_count);
        } else {
            snprintf(obuf, sizeof(obuf), "• %s: %d / %d", obj.label.c_str(), cur, obj.required_count);
        }
        draw_text(m_font_11, obuf, make_rect(rx + 6, ry, rw - 12, 20),
                  (cur >= obj.required_count) ? color_f(0.42f, 0.98f, 0.56f) : color_f(0.88f, 0.92f, 0.96f));
        ry += 22;
    }

    ry += 8;
    const irr::core::recti rew_box(rx, ry, rx + rw, ry + 62);
    draw_panel(rew_box, color_f(0.06f, 0.08f, 0.13f, 0.96f), color_f(0.84f, 0.66f, 0.24f), 1);
    draw_text(m_font_14, "Награда:", make_rect(rx + 10, ry + 6, rw - 20, 20), color_f(0.99f, 0.86f, 0.36f));
    std::string rstr = "+" + std::to_string(sel_e.def.reward_xp) + " опыта   ·   +" + std::to_string(sel_e.def.reward_gold) + " золота";
    if (!sel_e.def.reward_rarity.empty()) {
        rstr += "   ·   " + LootSystem::get_rarity_label(sel_e.def.reward_rarity) + " экипировка (" + std::to_string(sel_e.def.reward_item_level) + " ур.)";
    }
    draw_text(m_font_11, rstr, make_rect(rx + 10, ry + 32, rw - 20, 20), color_f(0.94f, 0.96f, 0.98f));

    const int act_y = right_p.LowerRightCorner.Y - 48;
    if (sel_e.mode == 0) {
        make_button(make_rect(rx, act_y, 290, 36), "Сдать квест и забрать награду", color_f(0.24f, 0.86f, 0.44f),
                    [this, qid = sel_e.def.id]() { m_world->turn_in_quest(qid); }, m_font_14);
    } else if (sel_e.mode == 1) {
        make_button(make_rect(rx, act_y, 240, 36), "Принять квест", color_f(0.24f, 0.84f, 0.92f),
                    [this, qid = sel_e.def.id]() { m_world->accept_quest(qid); }, m_font_14);
    } else {
        draw_panel(make_rect(rx, act_y, 320, 36), color_f(0.08f, 0.10f, 0.15f), color_f(0.42f, 0.50f, 0.62f), 1);
        draw_text(m_font_11, "Квест выполняется — цели в мире", make_rect(rx, act_y, 320, 36), color_f(0.76f, 0.82f, 0.90f), true, true);
    }
}

void GameHUD::render_modal_world_map(int sw, int sh) {
    const int w = 796, h = 576;
    const int x0 = (sw - w) / 2;
    const int y0 = std::max(8, (sh - h) / 2);
    const irr::core::recti win(x0, y0, x0 + w, y0 + h);
    draw_window(win, 250);
    m_blocking_rects.push_back(win);
    draw_title_banner(win, "Карта острова");
    begin_block("map.close");

    make_button(make_rect(x0 + w - 132, y0 + 12, 116, 30), "Закрыть [" + key_short(m_keybinds.map_win) + "]",
                color_f(0.94f, 0.27f, 0.27f), [this]() { m_modal = HudModal::None; });

    begin_block("map.map");
    const irr::core::recti map_box(x0 + 16, y0 + 52, x0 + 16 + 486, y0 + 52 + 486);
    m_world_map_rect = map_box;
    render_radar_contents(map_box, true, 1.0f);
    // Keep zoom/pan hint cleanly below the map box so it never covers rivers or borders.
    std::string map_hint = "Колесо: масштаб  ·  ЛКМ: перемещение  ·  Разрешение " + std::to_string(m_world_map_resolution) + "×" + std::to_string(m_world_map_resolution);
    if (!m_world_atlas_hi.pending_pixels.empty() && m_world_atlas_hi.next_size > 0) {
        const int pct = clampi((m_world_atlas_hi.row * 100) / m_world_atlas_hi.next_size, 0, 99);
        map_hint += " (генерация " + std::to_string(pct) + "%)";
    }
    draw_text(m_font_11, map_hint,
              make_rect(map_box.UpperLeftCorner.X, map_box.LowerRightCorner.Y + 8, map_box.getWidth(), 18),
              color_f(0.76f, 0.86f, 0.94f), true, true);

    begin_block("map.side");
    const int tx = x0 + 520;
    draw_text(m_font_14, "Обозначения зон:", make_rect(tx, y0 + 56, 250, 22), color_f(0.95f, 0.90f, 0.72f));
    draw_text(m_font_11, "Карта служит для осмотра мира.\nНажатие на область карты не\nперемещает персонажа.", make_rect(tx, y0 + 88, 256, 60), color_f(0.82f, 0.88f, 0.94f));
    make_button(make_rect(tx, y0 + 152, 236, 28), "Центрировать на персонаже", color_f(0.22f, 0.74f, 0.97f), [this]() {
        const irr::core::vector3df p = m_world->get_player_pos();
        const float scale = (486.0f * 0.46f * m_world_map_zoom) / ISLAND_SHORE_RADIUS;
        m_world_map_pan.X = -p.X * scale;
        m_world_map_pan.Y = p.Z * scale;
    }, m_font_11);
    const auto& specs = WorldData::get_zone_specs();
    int legend_y = y0 + 190;
    for (const auto& sp : specs) {
        draw_panel(make_rect(tx, legend_y + 4, 12, 12), sp.accent, lighten_col(sp.accent, 0.25f), 1, true);
        draw_text(m_font_11, std::to_string(sp.level) + ". " + sp.biome_name,
                  make_rect(tx + 20, legend_y, 236, 20), color_f(0.88f, 0.92f, 0.96f));
        legend_y += 34;
    }
    const irr::video::SColor boss_col = color_f(0.96f, 0.62f, 0.04f);
    draw_panel(make_rect(tx, legend_y + 4, 12, 12), boss_col, lighten_col(boss_col, 0.25f), 1, true);
    draw_text(m_font_11, "7. Плато Цитадели · боссы",
              make_rect(tx + 20, legend_y, 236, 20), color_f(0.98f, 0.80f, 0.34f));
}

void GameHUD::render_modal_shop(int sw, int sh) {
    const int w = 880, h = 590;
    const int x0 = (sw - w) / 2;
    const int y0 = (sh - h) / 2;
    const irr::core::recti win(x0, y0, x0 + w, y0 + h);
    draw_window(win, 250);
    m_blocking_rects.push_back(win);
    draw_title_banner(win, "Лавка Интенданта Моргрейна");
    begin_block("shop.gold");

    const int gold = m_world->get_gold();
    char gb[48];
    snprintf(gb, sizeof(gb), "Золото: %d", gold);
    draw_text(m_font_14, gb, make_rect(x0 + 24, y0 + 14, 140, 24), color_f(0.99f, 0.86f, 0.30f), true, true);
    begin_block("shop.close");
    make_button(make_rect(x0 + w - 124, y0 + 12, 108, 30), "Закрыть [" + key_short(m_keybinds.shop_win) + "]",
                color_f(0.94f, 0.27f, 0.27f), [this]() { m_modal = HudModal::None; });

    const char* tab_names[3] = {"Товары и зелья", "Заточка (+1..+3)", "Продажа из сумок"};
    for (int t = 0; t < 3; ++t) {
        const bool sel = (m_shop_tab == t);
        const std::string tab_id = "shop.tab" + std::to_string(t);
        begin_block(tab_id);
        m_window_buttons.push_back({tab_id, make_rect(x0 + 16 + t * 204, y0 + 50, 198, 30),
                                    [this, t]() { m_shop_tab = t; m_shop_scroll_row = 0; }});
        make_button(make_rect(x0 + 16 + t * 204, y0 + 50, 198, 30), label_text(tab_names[t]),
                    sel ? color_f(0.96f, 0.74f, 0.22f) : color_f(0.36f, 0.38f, 0.44f),
                    [this, t]() { m_shop_tab = t; m_shop_scroll_row = 0; }, m_font_11, false,
                    sel ? color_f(0.16f, 0.14f, 0.08f, 0.98f) : color_f(0.08f, 0.10f, 0.15f, 0.94f));
    }

    begin_block("shop.body");
    const irr::core::recti body(x0 + 16, y0 + 88, x0 + w - 16, y0 + h - 14);
    draw_panel(body, color_f(0.04f, 0.05f, 0.09f, 0.94f), color_f(0.36f, 0.38f, 0.44f), 1);
    m_shop_scroll_rect = body;

    if (m_shop_tab == 0) {
        draw_text(m_font_14, "Экипировка по уровню (до 20 ур. макс. синее; с 20 — эпич./лег.):",
                  make_rect(body.UpperLeftCorner.X + 12, body.UpperLeftCorner.Y + 8, 636, 22), color_f(0.76f, 0.88f, 0.98f));
        make_button(make_rect(body.LowerRightCorner.X - 180, body.UpperLeftCorner.Y + 6, 168, 28), "Обновить (15 зол.)",
                    color_f(0.22f, 0.74f, 0.97f), [this]() { m_world->refresh_merchant(); });

        const int card_w = 408;
        const int card_h = 70;
        const int text_x_off = 52;
        const int title_w = card_w - text_x_off - 8;
        const int btn_w = 118;
        const int btn_h = 21;
        const int line1_w = title_w;
        const int line2_w = card_w - text_x_off - btn_w - 18;

        const auto& stock = m_world->get_merchant_stock();
        for (size_t i = 0; i < stock.size() && i < 6; ++i) {
            const int col = static_cast<int>(i % 2);
            const int row = static_cast<int>(i / 2);
            const int cx = body.UpperLeftCorner.X + 12 + col * 416;
            const int cy = body.UpperLeftCorner.Y + 40 + row * 76;
            const irr::core::recti card(cx, cy, cx + card_w, cy + card_h);
            const Item& item = stock[i];
            if (item.valid) {
                const irr::video::SColor rc = LootSystem::get_rarity_color(item.rarity);
                draw_panel(card, LootSystem::get_rarity_bg(item.rarity), rc, 2, true);
                draw_icon(get_item_icon(item.icon_key, rc), make_rect(cx + 8, cy + 14, 36, 36));

                const irr::core::recti title_r = make_rect(cx + text_x_off, cy + 5, title_w, 18);
                draw_text(m_font_14, truncate_utf8_px(m_font_14, item.name, title_w), title_r, rc, false, true, true, &title_r);

                const std::string stats_line = LootSystem::get_slot_label(item.slot) + " · " + replace_newlines(LootSystem::format_item_stats(item), ", ");
                const std::vector<std::string> lines = wrap_utf8_lines(m_font_11, stats_line, {line1_w, line2_w});
                if (!lines.empty()) {
                    const irr::core::recti r0 = make_rect(cx + text_x_off, cy + 25, line1_w, 16);
                    draw_text(m_font_11, lines[0], r0, color_f(0.84f, 0.90f, 0.94f), false, true, true, &r0);
                }
                if (lines.size() > 1) {
                    const irr::core::recti r1 = make_rect(cx + text_x_off, cy + 43, line2_w, 16);
                    draw_text(m_font_11, lines[1], r1, color_f(0.84f, 0.90f, 0.94f), false, true, true, &r1);
                }

                m_click_zones.push_back(ClickZone{card, nullptr, nullptr, [this, item]() { set_item_tooltip(item, "shop"); }});
                char pbuf[32];
                snprintf(pbuf, sizeof(pbuf), "Купить · %dз.", item.buy_price);
                const int sidx = static_cast<int>(i);
                make_button(make_rect(cx + card_w - btn_w - 8, cy + card_h - btn_h - 5, btn_w, btn_h),
                            pbuf, color_f(0.96f, 0.74f, 0.24f),
                            [this, sidx]() { m_world->buy_merchant_item(sidx); }, m_font_11, gold < item.buy_price);
            } else {
                draw_panel(card, color_f(0.05f, 0.06f, 0.09f, 0.8f), color_f(0.24f, 0.28f, 0.34f), 1);
                draw_text(m_font_14, "Продано", card, color_f(0.50f, 0.55f, 0.62f), true, true);
            }
        }

        draw_text(m_font_14, "Зелья и свитки (усиления на 60 сек):", make_rect(body.UpperLeftCorner.X + 12, body.UpperLeftCorner.Y + 282, 520, 22), color_f(0.32f, 0.90f, 0.56f));
        const char* effs[4] = {"potion_hp", "potion_mana", "scroll_power", "scroll_armor"};
        for (int i = 0; i < 4; ++i) {
            const std::string eff = effs[i];
            const Item sample = LootSystem::make_consumable(eff, 1);
            const irr::video::SColor rc = LootSystem::get_rarity_color(sample.rarity);
            const int col = i % 2;
            const int row = i / 2;
            const int cx = body.UpperLeftCorner.X + 12 + col * 416;
            const int cy = body.UpperLeftCorner.Y + 312 + row * 76;
            const irr::core::recti card(cx, cy, cx + card_w, cy + card_h);
            draw_panel(card, LootSystem::get_rarity_bg(sample.rarity), rc, 2, true);
            draw_icon(get_item_icon(sample.icon_key, rc), make_rect(cx + 8, cy + 14, 36, 36));

            const irr::core::recti title_r = make_rect(cx + text_x_off, cy + 5, title_w, 18);
            draw_text(m_font_14, truncate_utf8_px(m_font_14, sample.name, title_w), title_r, rc, false, true, true, &title_r);

            const std::vector<std::string> lines = wrap_utf8_lines(m_font_11, sample.desc, {line1_w, line2_w});
            if (!lines.empty()) {
                const irr::core::recti r0 = make_rect(cx + text_x_off, cy + 25, line1_w, 16);
                draw_text(m_font_11, lines[0], r0, color_f(0.84f, 0.90f, 0.94f), false, true, true, &r0);
            }
            if (lines.size() > 1) {
                const irr::core::recti r1 = make_rect(cx + text_x_off, cy + 43, line2_w, 16);
                draw_text(m_font_11, lines[1], r1, color_f(0.84f, 0.90f, 0.94f), false, true, true, &r1);
            }

            m_click_zones.push_back(ClickZone{card, nullptr, nullptr, [this, sample]() { set_item_tooltip(sample, "shop"); }});
            char pbuf[32];
            snprintf(pbuf, sizeof(pbuf), "Купить · %d з.", sample.buy_price);
            make_button(make_rect(cx + card_w - btn_w - 8, cy + card_h - btn_h - 5, btn_w, btn_h), pbuf, rc,
                        [this, eff]() { m_world->buy_consumable(eff); }, m_font_11, gold < sample.buy_price);
        }
    } else if (m_shop_tab == 1) {
        draw_text(m_font_14, "Улучшение надетого снаряжения за золото (до +3, +26% характеристик):",
                  make_rect(body.UpperLeftCorner.X + 12, body.UpperLeftCorner.Y + 10, 760, 22), color_f(0.98f, 0.82f, 0.36f));
        const auto& eq = m_world->get_equipped_gear();
        std::vector<std::string> slots;
        for (const auto& s : LootSystem::equip_slots()) {
            auto it = eq.find(s);
            if (it != eq.end() && it->second.valid) slots.push_back(s);
        }
        const int vis = 7;
        m_shop_scroll_row = clamp_i(m_shop_scroll_row, 0, std::max(0, static_cast<int>(slots.size()) - vis));
        for (int i = 0; i < vis && (i + m_shop_scroll_row) < static_cast<int>(slots.size()); ++i) {
            const std::string& sid = slots[static_cast<size_t>(i + m_shop_scroll_row)];
            const Item& item = eq.at(sid);
            const irr::video::SColor rc = LootSystem::get_rarity_color(item.rarity);
            const int cy = body.UpperLeftCorner.Y + 42 + i * 60;
            const irr::core::recti card(body.UpperLeftCorner.X + 12, cy, body.LowerRightCorner.X - 36, cy + 54);
            const int text_w = std::max(120, card.getWidth() - 240);
            draw_panel(card, color_f(0.06f, 0.09f, 0.14f, 0.94f), rc, 1);
            draw_icon(get_item_icon(item.icon_key, rc), make_rect(card.UpperLeftCorner.X + 8, cy + 10, 34, 34));
            const irr::core::recti tr = make_rect(card.UpperLeftCorner.X + 50, cy + 6, text_w, 20);
            draw_text(m_font_14, truncate_utf8_px(m_font_14, item.name + " (" + LootSystem::get_slot_label(sid) + ")", text_w),
                      tr, rc, false, true, true, &tr);
            const irr::core::recti sr = make_rect(card.UpperLeftCorner.X + 50, cy + 28, text_w, 18);
            draw_text(m_font_11, truncate_utf8_px(m_font_11, replace_newlines(LootSystem::format_item_stats(item), " · "), text_w),
                      sr, color_f(0.75f, 0.88f, 0.78f), false, true, true, &sr);
            const int cost = LootSystem::get_upgrade_cost(item);
            char ub[48];
            if (item.upgrade_level >= 3) snprintf(ub, sizeof(ub), "Макс. (+3)");
            else snprintf(ub, sizeof(ub), "Заточить +%d (%d зол.)", item.upgrade_level + 1, cost);
            make_button(make_rect(card.LowerRightCorner.X - 178, cy + 10, 168, 34), ub, color_f(0.98f, 0.76f, 0.24f),
                        [this, sid]() { m_world->upgrade_equipped(sid); }, m_font_11, item.upgrade_level >= 3 || gold < cost);
        }
        if (static_cast<int>(slots.size()) > vis) {
            make_button(make_rect(body.LowerRightCorner.X - 30, body.UpperLeftCorner.Y + 42, 22, 24), "^", color_f(0.6f, 0.7f, 0.8f),
                        [this]() { m_shop_scroll_row = std::max(0, m_shop_scroll_row - 1); });
            make_button(make_rect(body.LowerRightCorner.X - 30, body.LowerRightCorner.Y - 34, 22, 24), "v", color_f(0.6f, 0.7f, 0.8f),
                        [this, &slots, vis]() { m_shop_scroll_row = std::min(static_cast<int>(slots.size()) - vis, m_shop_scroll_row + 1); });
        }
    } else {
        draw_text(m_font_14, "Быстрая продажа предметов из сумок:", make_rect(body.UpperLeftCorner.X + 12, body.UpperLeftCorner.Y + 10, 520, 22), color_f(0.86f, 0.90f, 0.95f));
        make_button(make_rect(body.LowerRightCorner.X - 230, body.UpperLeftCorner.Y + 6, 218, 30), "Продать всё серое/белое",
                    color_f(0.96f, 0.72f, 0.24f), [this]() { m_world->sell_all_junk(); });

        const auto& inv = m_world->get_inventory();
        std::vector<int> valid_indices;
        for (int i = 0; i < static_cast<int>(inv.size()); ++i) {
            if (inv[static_cast<size_t>(i)].valid) valid_indices.push_back(i);
        }
        const int vis = 7;
        m_shop_scroll_row = clamp_i(m_shop_scroll_row, 0, std::max(0, static_cast<int>(valid_indices.size()) - vis));
        if (valid_indices.empty()) {
            draw_text(m_font_14, "Сумки пусты — нечего продавать.", make_rect(body.UpperLeftCorner.X + 16, body.UpperLeftCorner.Y + 60, 400, 24), color_f(0.65f, 0.70f, 0.78f));
        }
        for (int i = 0; i < vis && (i + m_shop_scroll_row) < static_cast<int>(valid_indices.size()); ++i) {
            const int idx = valid_indices[static_cast<size_t>(i + m_shop_scroll_row)];
            const Item& item = inv[static_cast<size_t>(idx)];
            const irr::video::SColor rc = LootSystem::get_rarity_color(item.rarity);
            const int cy = body.UpperLeftCorner.Y + 42 + i * 60;
            const irr::core::recti card(body.UpperLeftCorner.X + 12, cy, body.LowerRightCorner.X - 36, cy + 54);
            const int text_w = std::max(120, card.getWidth() - 222);
            draw_panel(card, color_f(0.06f, 0.08f, 0.13f, 0.94f), rc, 1);
            draw_icon(get_item_icon(item.icon_key, rc), make_rect(card.UpperLeftCorner.X + 8, cy + 10, 34, 34));
            const irr::core::recti tr = make_rect(card.UpperLeftCorner.X + 50, cy + 6, text_w, 20);
            draw_text(m_font_14, truncate_utf8_px(m_font_14, item.name + " (" + LootSystem::get_rarity_label(item.rarity) + ")", text_w),
                      tr, rc, false, true, true, &tr);
            const irr::core::recti sr = make_rect(card.UpperLeftCorner.X + 50, cy + 28, text_w, 18);
            draw_text(m_font_11, truncate_utf8_px(m_font_11, replace_newlines(LootSystem::format_item_stats(item), " · "), text_w),
                      sr, color_f(0.75f, 0.80f, 0.86f), false, true, true, &sr);
            char sb[48];
            snprintf(sb, sizeof(sb), "Продать (+%d зол.)", item.gold_value);
            make_button(make_rect(card.LowerRightCorner.X - 160, cy + 10, 150, 34), sb, color_f(0.96f, 0.72f, 0.24f),
                        [this, idx]() { m_world->sell_item(idx); });
        }
        if (static_cast<int>(valid_indices.size()) > vis) {
            make_button(make_rect(body.LowerRightCorner.X - 30, body.UpperLeftCorner.Y + 42, 22, 24), "^", color_f(0.6f, 0.7f, 0.8f),
                        [this]() { m_shop_scroll_row = std::max(0, m_shop_scroll_row - 1); });
            make_button(make_rect(body.LowerRightCorner.X - 30, body.LowerRightCorner.Y - 34, 22, 24), "v", color_f(0.6f, 0.7f, 0.8f),
                        [this, &valid_indices, vis]() { m_shop_scroll_row = std::min(static_cast<int>(valid_indices.size()) - vis, m_shop_scroll_row + 1); });
        }
    }
}

void GameHUD::render_modal_fishing_trainer(int sw, int sh) {
    if (!m_world->is_near_angler_npc() && !m_layout_edit) {
        m_modal = HudModal::None;
        return;
    }

    const int w = 660, h = 396;
    const int x0 = (sw - w) / 2;
    const int y0 = std::max(8, (sh - h) / 2);
    const irr::core::recti win(x0, y0, x0 + w, y0 + h);
    draw_window(win, 250);
    m_blocking_rects.push_back(win);
    draw_title_banner(win, "Старый Рыболов");
    begin_block("fish.gold");


    const int gold = m_world->get_gold();
    char gb[48];
    snprintf(gb, sizeof(gb), "Золото: %d", gold);
    draw_text(m_font_14, gb, make_rect(x0 + 24, y0 + 12, 118, 32), color_f(0.99f, 0.86f, 0.34f), true, true);
    begin_block("fish.close");
    make_button(make_rect(x0 + w - 118, y0 + 10, 106, 36), "Закрыть [Esc]",
                color_f(0.94f, 0.27f, 0.27f), [this]() { m_modal = HudModal::None; }, m_font_11);
    begin_block("fish.hint");

    draw_text(m_font_11,
              "У меня вы можете отдельно обучиться рыбалке или построить плот. Нажмите кнопку «Изучить» под нужным навыком.",
              make_rect(x0 + 16, y0 + 54, w - 32, 22), color_f(0.84f, 0.90f, 0.96f), false, true);

    begin_block("fish.cards");
    const irr::core::recti body(x0 + 14, y0 + 82, x0 + w - 14, y0 + h - 46);
    draw_panel(body, color_f(0.035f, 0.055f, 0.10f, 0.94f), color_f(0.28f, 0.42f, 0.58f), 1);

    struct SkillOffer {
        std::string ability_id;
        std::string title;
        std::string desc;
        int cost;
        bool learned;
        irr::video::SColor accent;
        std::function<void()> on_buy;
    };

    const int fish_cost = m_world->get_fishing_skill_cost();
    const int raft_cost = m_world->get_raft_skill_cost();
    const SkillOffer offers[2] = {
        {
            "fishing_rod",
            "Рыбалка (Удочка)",
            "Позволяет забрасывать удочку в воду у берега или стоя на плоту, вытаскивать рыбу разных редкостей при поклёвке и продавать улов Интенданту Моргрейну.",
            fish_cost,
            m_world->has_learned_fishing(),
            color_f(0.22f, 0.82f, 0.96f),
            [this]() { m_world->buy_fishing_skill(); }
        },
        {
            "summon_raft",
            "Брёвенчатый плот",
            "Позволяет призывать прочный плот на водной глади для быстрого перемещения по озёрам и прибрежным водам. Вы можете ловить рыбу прямо с плота!",
            raft_cost,
            m_world->has_learned_raft(),
            color_f(0.32f, 0.74f, 0.96f),
            [this]() { m_world->buy_raft_skill(); }
        }
    };

    for (int i = 0; i < 2; ++i) {
        const SkillOffer& of = offers[i];
        const int cy = body.UpperLeftCorner.Y + 12 + i * 124;
        const irr::core::recti card(body.UpperLeftCorner.X + 12, cy, body.LowerRightCorner.X - 12, cy + 114);
        draw_panel(card, color_f(0.06f, 0.10f, 0.16f, 0.96f),
                   of.learned ? color_f(0.32f, 0.92f, 0.54f) : of.accent, 2);

        draw_icon(get_ability_icon(of.ability_id, of.accent), make_rect(card.UpperLeftCorner.X + 12, cy + 25, 64, 64));

        const int tx = card.UpperLeftCorner.X + 90;
        const int tw = card.getWidth() - 270;
        draw_text(m_font_18, of.title, make_rect(tx, cy + 10, tw, 24),
                  of.learned ? color_f(0.42f, 0.96f, 0.62f) : lighten_col(of.accent, 0.24f), false, true);

        const std::vector<std::string> dlines = wrap_utf8_lines(m_font_11, of.desc, {tw, tw, tw});
        for (size_t li = 0; li < dlines.size() && li < 3; ++li) {
            draw_text(m_font_11, dlines[li], make_rect(tx, cy + 40 + static_cast<int>(li) * 18, tw, 18),
                      color_f(0.86f, 0.92f, 0.98f), false, true);
        }

        const int bx = card.LowerRightCorner.X - 168;
        if (of.learned) {
            const irr::core::recti badge(bx, cy + 38, bx + 154, cy + 76);
            draw_panel(badge, color_f(0.08f, 0.22f, 0.14f, 0.96f), color_f(0.34f, 0.94f, 0.54f), 2);
            draw_text(m_font_14, "Изучено", badge, color_f(0.56f, 1.0f, 0.70f), true, true);
        } else {
            char pbuf[48];
            snprintf(pbuf, sizeof(pbuf), "Стоимость: %d зол.", of.cost);
            draw_text(m_font_11, pbuf, make_rect(bx, cy + 18, 154, 18),
                      (gold >= of.cost) ? color_f(0.99f, 0.86f, 0.36f) : color_f(0.94f, 0.42f, 0.42f), true, true);
            make_button(make_rect(bx, cy + 42, 154, 40),
                        "Изучить (" + std::to_string(of.cost) + " з.)",
                        of.accent, of.on_buy, m_font_14, gold < of.cost);
        }
    }

    draw_text(m_font_11,
              "Изученные навыки автоматически добавятся на свободную ячейку панели и всегда доступны в Книге умений [" + key_short(m_keybinds.spellbook_win) + "].",
              make_rect(x0 + 16, y0 + h - 34, w - 32, 22), color_f(0.72f, 0.84f, 0.94f), true, true);
}

void GameHUD::render_modal_stable_master(int sw, int sh) {
    if (!m_world->is_near_stable_npc() && !m_layout_edit) {
        m_modal = HudModal::None;
        return;
    }

    const int w = 660, h = 524;
    const int x0 = (sw - w) / 2;
    const int y0 = std::max(8, (sh - h) / 2);
    const irr::core::recti win(x0, y0, x0 + w, y0 + h);
    draw_window(win, 250);
    m_blocking_rects.push_back(win);
    draw_title_banner(win, "Конюх");
    begin_block("stable.gold");


    const int gold = m_world->get_gold();
    char gb[48];
    snprintf(gb, sizeof(gb), "Золото: %d", gold);
    draw_text(m_font_14, gb, make_rect(x0 + 24, y0 + 12, 118, 32), color_f(0.99f, 0.86f, 0.34f), true, true);
    begin_block("stable.close");
    make_button(make_rect(x0 + w - 118, y0 + 10, 106, 36), "Закрыть [Esc]",
                color_f(0.94f, 0.27f, 0.27f), [this]() { m_modal = HudModal::None; }, m_font_11);
    begin_block("stable.hint");

    draw_text(m_font_11,
              "Позади меня стоят все три скакуна. Выберите подходящего — он сразу появится в Книге умений и на панели быстрого доступа.",
              make_rect(x0 + 16, y0 + 54, w - 32, 22), color_f(0.92f, 0.88f, 0.80f), false, true);

    begin_block("stable.cards");
    const irr::core::recti body(x0 + 14, y0 + 82, x0 + w - 14, y0 + h - 46);
    draw_panel(body, color_f(0.055f, 0.045f, 0.035f, 0.94f), color_f(0.56f, 0.44f, 0.26f), 1);

    struct MountOffer {
        std::string ability_id;
        std::string title;
        std::string desc;
        int cost;
        bool owned;
        irr::video::SColor accent;
        std::function<void()> on_buy;
    };

    const int cost = m_world->get_horse_skill_cost();
    const int lion_cost = m_world->get_winged_lion_skill_cost();
    const MountOffer offers[3] = {
        {
            "mount_draft_horse",
            "Вороной тяжеловоз",
            "Могучий боевой конь с золочёной уздой. Портал справа, сход влево, шаг, рысь, галоп и прыжок.",
            cost,
            m_world->has_learned_draft_horse(),
            color_f(0.92f, 0.70f, 0.30f),
            [this]() { m_world->buy_draft_horse_skill(); }
        },
        {
            "mount_skeleton_horse",
            "Костяной конь",
            "Призрачный скакун некроманта с пылающим взором. Портал справа, сход влево, шаг, рысь, галоп и прыжок.",
            cost,
            m_world->has_learned_skeleton_horse(),
            color_f(0.36f, 0.88f, 0.96f),
            [this]() { m_world->buy_skeleton_horse_skill(); }
        },
        {
            "mount_winged_lion",
            "Крылатый лев",
            "Летающий скакун (2,00 м, Winged_Lion_animated.glb). Портал справа, сход влево. Пробел — взлёт/вверх, X/C — вниз.",
            lion_cost,
            m_world->has_learned_winged_lion(),
            color_f(0.98f, 0.78f, 0.24f),
            [this]() { m_world->buy_winged_lion_skill(); }
        }
    };

    for (int i = 0; i < 3; ++i) {
        const MountOffer& of = offers[i];
        const int cy = body.UpperLeftCorner.Y + 12 + i * 124;
        const irr::core::recti card(body.UpperLeftCorner.X + 12, cy, body.LowerRightCorner.X - 12, cy + 114);
        draw_panel(card, color_f(0.09f, 0.07f, 0.055f, 0.96f),
                   of.owned ? color_f(0.32f, 0.92f, 0.54f) : of.accent, 2);

        draw_icon(get_ability_icon(of.ability_id, of.accent), make_rect(card.UpperLeftCorner.X + 12, cy + 25, 64, 64));

        const int tx = card.UpperLeftCorner.X + 90;
        const int tw = card.getWidth() - 270;
        draw_text(m_font_18, of.title, make_rect(tx, cy + 10, tw, 24),
                  of.owned ? color_f(0.42f, 0.96f, 0.62f) : lighten_col(of.accent, 0.24f), false, true);

        const std::vector<std::string> dlines = wrap_utf8_lines(m_font_11, of.desc, {tw, tw, tw});
        for (size_t li = 0; li < dlines.size() && li < 3; ++li) {
            draw_text(m_font_11, dlines[li], make_rect(tx, cy + 40 + static_cast<int>(li) * 18, tw, 18),
                      color_f(0.90f, 0.88f, 0.84f), false, true);
        }

        const int bx = card.LowerRightCorner.X - 168;
        if (of.owned) {
            const irr::core::recti badge(bx, cy + 38, bx + 154, cy + 76);
            draw_panel(badge, color_f(0.08f, 0.22f, 0.14f, 0.96f), color_f(0.34f, 0.94f, 0.54f), 2);
            draw_text(m_font_14, "Куплено", badge, color_f(0.56f, 1.0f, 0.70f), true, true);
        } else {
            char pbuf[48];
            snprintf(pbuf, sizeof(pbuf), "Стоимость: %d зол.", of.cost);
            draw_text(m_font_11, pbuf, make_rect(bx, cy + 18, 154, 18),
                      (gold >= of.cost) ? color_f(0.99f, 0.86f, 0.36f) : color_f(0.94f, 0.42f, 0.42f), true, true);
            make_button(make_rect(bx, cy + 42, 154, 40),
                        "Купить (" + std::to_string(of.cost) + " з.)",
                        of.accent, of.on_buy, m_font_14, gold < of.cost);
        }
    }

    draw_text(m_font_11,
              "Купленные скакуны автоматически добавятся на свободную ячейку панели и всегда доступны в Книге умений [" + key_short(m_keybinds.spellbook_win) + "].",
              make_rect(x0 + 16, y0 + h - 34, w - 32, 22), color_f(0.88f, 0.82f, 0.68f), true, true);
}


void GameHUD::apply_display_mode(int width, int height, bool fullscreen, bool pick_resolution) {
    if (!m_device || !m_driver || width < 800 || height < 600 || width > 7680 || height > 4320) return;
#ifdef _WIN32
    const auto& exposed = m_driver->getExposedVideoData();
    HWND hwnd = reinterpret_cast<HWND>(
        m_driver->getDriverType() == irr::video::EDT_OPENGL ? exposed.OpenGLWin32.HWnd : exposed.D3D9.HWnd);
    if (!hwnd) hwnd = GetActiveWindow();
    if (!hwnd) hwnd = GetForegroundWindow();
    DWORD pid = 0;
    if (hwnd) GetWindowThreadProcessId(hwnd, &pid);
    if (!hwnd || pid != GetCurrentProcessId()) {
        m_toast_text = "Не удалось определить окно игры";
        m_toast_timer = 2.5f;
        return;
    }

    static int s_last_windowed_w = 1280;
    static int s_last_windowed_h = 720;
    if (!m_fullscreen && m_resolution_width >= 800 && m_resolution_height >= 600) {
        s_last_windowed_w = m_resolution_width;
        s_last_windowed_h = m_resolution_height;
    }

    ChangeDisplaySettingsW(nullptr, 0); // back to the desktop resolution first
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    bool has_mon = (mon != nullptr && GetMonitorInfoW(mon, &mi) != FALSE);
    // Full screen fills the monitor at its own resolution. A resolution button pressed
    // while in full screen switches the monitor to that resolution.
    if (fullscreen && pick_resolution && has_mon &&
        (width != mi.rcMonitor.right - mi.rcMonitor.left || height != mi.rcMonitor.bottom - mi.rcMonitor.top)) {
        DEVMODEW mode{};
        mode.dmSize = sizeof(mode);
        mode.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT;
        mode.dmPelsWidth = static_cast<DWORD>(width);
        mode.dmPelsHeight = static_cast<DWORD>(height);
        if (ChangeDisplaySettingsExW(mi.szDevice, &mode, nullptr, CDS_FULLSCREEN, nullptr) == DISP_CHANGE_SUCCESSFUL) {
            has_mon = GetMonitorInfoW(mon, &mi) != FALSE;
        }
    }
    // A maximized window ignores new sizes until it is restored.
    if (IsZoomed(hwnd)) ShowWindow(hwnd, SW_RESTORE);
    const int mon_x = has_mon ? mi.rcMonitor.left : 0;
    const int mon_y = has_mon ? mi.rcMonitor.top : 0;
    const int mon_w = has_mon ? std::max(800, static_cast<int>(mi.rcMonitor.right - mi.rcMonitor.left))
                              : std::max(800, GetSystemMetrics(SM_CXSCREEN));
    const int mon_h = has_mon ? std::max(600, static_cast<int>(mi.rcMonitor.bottom - mi.rcMonitor.top))
                              : std::max(600, GetSystemMetrics(SM_CYSCREEN));

    if (fullscreen) {
        SetWindowLongPtrW(hwnd, GWL_STYLE, static_cast<LONG_PTR>(WS_POPUP | WS_VISIBLE));
        SetWindowPos(hwnd, HWND_TOP, mon_x, mon_y, mon_w, mon_h, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        SetForegroundWindow(hwnd);
        SetFocus(hwnd);
    } else {
        int target_w = width;
        int target_h = height;
        if (m_fullscreen && target_w >= mon_w && target_h >= mon_h) {
            target_w = (s_last_windowed_w < mon_w) ? s_last_windowed_w : 1280;
            target_h = (s_last_windowed_h < mon_h) ? s_last_windowed_h : 720;
        } else {
            s_last_windowed_w = target_w;
            s_last_windowed_h = target_h;
        }
        const int work_x = has_mon ? mi.rcWork.left : 0;
        const int work_y = has_mon ? mi.rcWork.top : 0;
        const int work_w = has_mon ? std::max(800, static_cast<int>(mi.rcWork.right - mi.rcWork.left)) : mon_w;
        const int work_h = has_mon ? std::max(600, static_cast<int>(mi.rcWork.bottom - mi.rcWork.top)) : mon_h;
        const DWORD style = WS_OVERLAPPEDWINDOW | WS_VISIBLE;
        SetWindowLongPtrW(hwnd, GWL_STYLE, static_cast<LONG_PTR>(style));
        RECT r{0, 0, target_w, target_h};
        AdjustWindowRect(&r, style, FALSE);
        const int ww = r.right - r.left;
        const int hh = r.bottom - r.top;
        const int x = work_x + std::max(0, (work_w - ww) / 2);
        const int y = work_y + std::max(0, (work_h - hh) / 2);
        SetWindowPos(hwnd, HWND_NOTOPMOST, x, y, ww, hh, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        // Too big for a framed window on this monitor: maximize it instead.
        if (ww > work_w || hh > work_h) ShowWindow(hwnd, SW_MAXIMIZE);
    }
    // Do not call m_device->setResizable() here: Irrlicht would put the window back
    // to the previous size with a frame, undoing everything above.
    RECT client_rect{};
    GetClientRect(hwnd, &client_rect);
    const int client_width = std::max(1, static_cast<int>(client_rect.right - client_rect.left));
    const int client_height = std::max(1, static_cast<int>(client_rect.bottom - client_rect.top));
    m_resolution_width = client_width;
    m_resolution_height = client_height;
    m_fullscreen = fullscreen;
    m_driver->OnResize(irr::core::dimension2du(static_cast<irr::u32>(client_width), static_cast<irr::u32>(client_height)));
    save_display_settings();
    release_mouse_look();
    char msg[96];
    snprintf(msg, sizeof(msg), "%s: %d x %d", fullscreen ? "Полный экран" : "Оконный режим", client_width, client_height);
    m_toast_text = msg;
    m_toast_timer = 2.8f;
#else
    (void)fullscreen;
    m_toast_text = "Смена режима экрана доступна в Windows-сборке";
    m_toast_timer = 2.8f;
#endif
}

void GameHUD::render_modal_settings(int sw, int sh) {
    const int w = 780, h = 540;
    const int x0 = (sw - w) / 2;
    const int y0 = std::max(8, (sh - h) / 2);
    const irr::core::recti win(x0, y0, x0 + w, y0 + h);
    draw_window(win, 250);
    draw_title_banner(win, "Настройки игры");
    m_blocking_rects.push_back(win);

    make_button(make_rect(x0 + w - 134, y0 + 12, 118, 30), "Закрыть [Esc]", color_f(0.94f, 0.27f, 0.27f),
                [this]() { m_rebinding_action.clear(); m_modal = HudModal::None; });

    const char* tabs[8] = {"Графика", "Звук", "Клавиши", "3D модели", "Админ", "Движение", "Админ звук", "Тема"};
    for (int t = 0; t < 8; ++t) {
        const bool sel = (m_settings_tab == t);
        m_window_buttons.push_back({"set.window", make_rect(x0 + 16 + t * 94, y0 + 50, 90, 30), [this, t]() { m_settings_tab = t; }});
        make_button(make_rect(x0 + 16 + t * 94, y0 + 50, 90, 30), tabs[t],
                    sel ? color_f(0.86f, 0.68f, 0.26f) : color_f(0.36f, 0.42f, 0.50f),
                    [this, t]() { m_settings_tab = t; }, m_font_11, false,
                    sel ? color_f(0.16f, 0.14f, 0.08f, 0.98f) : color_f(0.08f, 0.10f, 0.15f, 0.94f));
    }

    const irr::core::recti body(x0 + 16, y0 + 88, x0 + w - 16, y0 + h - 16);
    draw_panel(body, color_f(0.04f, 0.05f, 0.09f, 0.94f), color_f(0.32f, 0.36f, 0.44f), 1);

    auto apply_gfx = [this](const std::string& p, float dist, bool shd, int fps) {
        m_gfx_preset = p;
        m_render_dist = dist;
        m_shadows_on = shd;
        m_fps_limit = fps;
        m_world->apply_graphics_settings(dist, shd, fps);
    };

    if (m_settings_tab == 0) {
        draw_text(m_font_14, "Разрешение (без растягивания):", make_rect(body.UpperLeftCorner.X+12, body.UpperLeftCorner.Y+8, 590, 20), color_f(0.86f,0.90f,0.96f));
        const int rw[4]={1280,1366,1600,1920}, rh[4]={720,768,900,1080};
        const char* rl[4]={"1280 x 720","1366 x 768","1600 x 900","1920 x 1080"};
        for(int i=0;i<4;++i){
            const bool sel=m_resolution_width==rw[i] && m_resolution_height==rh[i];
            make_button(make_rect(body.UpperLeftCorner.X+12+i*176,body.UpperLeftCorner.Y+30,168,28),rl[i],
                sel?color_f(0.22f,0.74f,0.97f):color_f(0.36f,0.42f,0.50f),
                [this,w=rw[i],h=rh[i]](){apply_display_mode(w,h,m_fullscreen,true);},m_font_11);
        }
        draw_text(m_font_14,"Режим экрана:",make_rect(body.UpperLeftCorner.X+12,body.UpperLeftCorner.Y+66,210,20),color_f(0.86f,0.90f,0.96f));
        make_button(make_rect(body.UpperLeftCorner.X+230,body.UpperLeftCorner.Y+64,180,28),"Оконный",
            !m_fullscreen?color_f(0.22f,0.74f,0.97f):color_f(0.36f,0.42f,0.50f),
            [this](){apply_display_mode(m_resolution_width,m_resolution_height,false);},m_font_11);
        make_button(make_rect(body.UpperLeftCorner.X+420,body.UpperLeftCorner.Y+64,200,28),"Полный экран",
            m_fullscreen?color_f(0.22f,0.74f,0.97f):color_f(0.36f,0.42f,0.50f),
            [this](){apply_display_mode(m_resolution_width,m_resolution_height,true);},m_font_11);
        draw_text(m_font_14,"Качество графики:",make_rect(body.UpperLeftCorner.X+12,body.UpperLeftCorner.Y+102,250,20),color_f(0.86f,0.90f,0.96f));
        make_button(make_rect(body.UpperLeftCorner.X+12,body.UpperLeftCorner.Y+124,200,30),"Низкое (FPS)",color_f(0.28f,0.84f,0.50f),[apply_gfx](){apply_gfx("low",34.0f,false,120);},m_font_11);
        make_button(make_rect(body.UpperLeftCorner.X+222,body.UpperLeftCorner.Y+124,200,30),"Среднее",color_f(0.22f,0.74f,0.97f),[apply_gfx](){apply_gfx("medium",48.0f,false,60);},m_font_11);
        make_button(make_rect(body.UpperLeftCorner.X+432,body.UpperLeftCorner.Y+124,200,30),"Высокое",color_f(0.96f,0.62f,0.04f),[apply_gfx](){apply_gfx("high",64.0f,true,60);},m_font_11);
        draw_text(m_font_14,"Дальность прорисовки:",make_rect(body.UpperLeftCorner.X+12,body.UpperLeftCorner.Y+164,190,20),color_f(0.88f,0.92f,0.96f));
        m_dist_slider_rect=make_rect(body.UpperLeftCorner.X+204,body.UpperLeftCorner.Y+168,360,14);
        draw_slider(m_dist_slider_rect,(m_render_dist-24.0f)/76.0f,color_f(0.22f,0.74f,0.97f));
        char db[24]; snprintf(db,sizeof(db),"%d м",static_cast<int>(std::lround(m_render_dist)));
        draw_text(m_font_14,db,make_rect(body.UpperLeftCorner.X+576,body.UpperLeftCorner.Y+164,72,20),color_f(0.95f,0.90f,0.72f));
        const std::string sh_txt=std::string(m_shadows_on?"[V] ":"[ ] ")+"Динамические тени";
        make_button(make_rect(body.UpperLeftCorner.X+12,body.UpperLeftCorner.Y+198,260,28),sh_txt,
            m_shadows_on?color_f(0.96f,0.62f,0.04f):color_f(0.45f,0.50f,0.58f),
            [this,apply_gfx](){apply_gfx("custom",m_render_dist,!m_shadows_on,m_fps_limit);},m_font_11);
        draw_text(m_font_14,"Ограничение FPS:",make_rect(body.UpperLeftCorner.X+12,body.UpperLeftCorner.Y+234,170,22),color_f(0.88f,0.92f,0.96f));
        const int fps[4]={30,60,120,0}; const char* fl[4]={"30 FPS","60 FPS","120 FPS","Без лимита"};
        for(int i=0;i<4;++i){const int v=fps[i];const bool sel=m_fps_limit==v;
            make_button(make_rect(body.UpperLeftCorner.X+184+i*116,body.UpperLeftCorner.Y+232,108,28),fl[i],
                sel?color_f(0.22f,0.74f,0.97f):color_f(0.36f,0.42f,0.50f),
                [this,apply_gfx,v](){apply_gfx("custom",m_render_dist,m_shadows_on,v);},m_font_11);}
        make_button(make_rect(body.UpperLeftCorner.X+12,body.LowerRightCorner.Y-42,176,30),"Выйти из игры",
            color_f(0.88f,0.22f,0.22f),[this](){if(m_world)m_world->save_game();save_display_settings();if(m_device)m_device->closeDevice();},m_font_11);
    } else if (m_settings_tab == 1) {
        const int bx = body.UpperLeftCorner.X;
        const int by = body.UpperLeftCorner.Y;
        const int bw = body.getWidth();
        const int bh = body.getHeight();

        // Верхняя панель: музыка, общая громкость эффектов, отключение всего звука и мягкий фильтр частот.
        draw_panel(make_rect(bx + 8, by + 6, bw - 16, 102),
                   color_f(0.03f, 0.045f, 0.08f, 0.96f), color_f(0.28f, 0.34f, 0.44f), 1);

        // Строка 1: Музыка
        draw_text(m_font_14, "Музыка:", make_rect(bx + 18, by + 13, 126, 22), color_f(0.88f, 0.92f, 0.96f));
        m_music_slider_rect = make_rect(bx + 148, by + 18, 220, 14);
        draw_slider(m_music_slider_rect, m_music_vol, color_f(0.18f, 0.83f, 0.75f));
        char mb[24];
        snprintf(mb, sizeof(mb), "%d%%", static_cast<int>(std::lround(m_music_vol * 100.0f)));
        draw_text(m_font_14, mb, make_rect(bx + 374, by + 13, 46, 22), color_f(0.95f, 0.90f, 0.72f));
        const std::string music_name = m_audio ? m_audio->get_music_file_name() : "Файл не выбран";
        draw_text(m_font_11, truncate_utf8_px(m_font_11, music_name, 154),
                  make_rect(bx + 424, by + 15, 156, 20), color_f(0.72f, 0.82f, 0.92f));
        make_button(make_rect(bx + 584, by + 11, 144, 26), "Мой файл…", color_f(0.22f, 0.74f, 0.97f),
                    [this]() {
                        if (m_audio && m_audio->choose_music_file()) {
                            m_toast_text = "Ваша музыка включена по кругу";
                            m_toast_timer = 2.8f;
                        }
                    }, m_font_11);

        // Строка 2: Эффекты (общая) + Mute + Сброс всех
        draw_text(m_font_14, "Эффекты:", make_rect(bx + 18, by + 46, 126, 22), color_f(0.88f, 0.92f, 0.96f));
        m_sfx_slider_rect = make_rect(bx + 148, by + 51, 220, 14);
        draw_slider(m_sfx_slider_rect, m_sfx_vol, color_f(0.96f, 0.72f, 0.24f));
        char sb[24];
        snprintf(sb, sizeof(sb), "%d%%", static_cast<int>(std::lround(m_sfx_vol * 100.0f)));
        draw_text(m_font_14, sb, make_rect(bx + 374, by + 46, 46, 22), color_f(0.95f, 0.90f, 0.72f));
        const std::string mute_txt = std::string(m_muted ? "[V] " : "[ ] ") + "Выкл. весь звук";
        make_button(make_rect(bx + 426, by + 43, 174, 26), mute_txt,
                    m_muted ? color_f(0.94f, 0.30f, 0.30f) : color_f(0.28f, 0.84f, 0.50f),
                    [this]() {
                        m_muted = !m_muted;
                        if (m_audio) m_audio->set_muted(m_muted);
                    }, m_font_11);
        make_button(make_rect(bx + 606, by + 43, 122, 26), "Все вкл. / 100%", color_f(0.56f, 0.62f, 0.72f),
                    [this]() {
                        if (m_audio) {
                            m_audio->reset_all_sfx_items();
                            m_toast_text = "Громкость всех эффектов сброшена на 100%";
                            m_toast_timer = 2.4f;
                        }
                    }, m_font_11);

        // Строка 3: Мягкий фильтр частот (от рези и головной боли)
        const bool soft_on = m_audio ? m_audio->is_soft_filter() : true;
        const std::string soft_txt = std::string(soft_on ? "[V] " : "[ ] ") +
                                     "Мягкие частоты (убирает резкий писк и звон у эффектов)";
        make_button(make_rect(bx + 18, by + 75, 456, 26), soft_txt,
                    soft_on ? color_f(0.28f, 0.84f, 0.50f) : color_f(0.45f, 0.50f, 0.58f),
                    [this, soft_on]() {
                        if (m_audio) {
                            m_audio->set_soft_filter(!soft_on);
                            m_toast_text = !soft_on ? "Мягкий фильтр частот включён" : "Мягкий фильтр частот отключён";
                            m_toast_timer = 2.2f;
                        }
                    }, m_font_11);
        draw_text(m_font_11, "Автосохранение: sound_settings.ini",
                  make_rect(bx + 486, by + 79, 242, 20), color_f(0.60f, 0.68f, 0.78f));

        // Фильтры категорий для удобного поиска среди всех 69 эффектов.
        static constexpr const char* kCatNames[6] = {"Все", "Бой и магия", "Окружение", "Движение", "Рыбалка", "Интерфейс"};
        static constexpr int kCatIds[6] = {-1, 0, 1, 2, 3, 4};
        static constexpr int kCatWidths[6] = {90, 128, 128, 124, 114, 128};
        int cat_x = bx + 8;
        for (int ci = 0; ci < 6; ++ci) {
            const bool active = (m_sfx_category == kCatIds[ci]);
            const int cw = kCatWidths[ci];
            const int cat_id = kCatIds[ci];
            make_button(make_rect(cat_x, by + 114, cw, 26), kCatNames[ci],
                        active ? color_f(0.86f, 0.68f, 0.26f) : color_f(0.34f, 0.40f, 0.48f),
                        [this, cat_id]() {
                            m_sfx_category = cat_id;
                            m_sfx_scroll_row = 0;
                        }, m_font_11, false,
                        active ? color_f(0.18f, 0.14f, 0.08f, 0.98f) : color_f(0.06f, 0.08f, 0.13f, 0.94f));
            cat_x += cw + 4;
        }

        // Формируем отфильтрованный список эффектов.
        const int total_sfx = AudioSystem::get_sfx_count();
        std::vector<int> filtered;
        filtered.reserve(static_cast<size_t>(total_sfx));
        for (int i = 0; i < total_sfx; ++i) {
            if (m_sfx_category < 0 || AudioSystem::get_sfx_meta(i).category == m_sfx_category) {
                filtered.push_back(i);
            }
        }
        m_sfx_filtered_count = static_cast<int>(filtered.size());
        if (filtered.empty()) {
            filtered.push_back(0);
            m_sfx_filtered_count = 1;
        }

        bool sel_found = false;
        for (int idx_f : filtered) {
            if (idx_f == m_sfx_selected_index) { sel_found = true; break; }
        }
        if (!sel_found) {
            m_sfx_selected_index = filtered[0];
        }

        const int list_x = bx + 8;
        const int list_y = by + 146;
        const int list_w = 382;
        const int row_h = 27;
        const int visible_rows = 10;
        const int list_h = visible_rows * row_h + 10;
        m_sfx_list_rect = make_rect(list_x, list_y, list_w, list_h);
        const int max_scroll = std::max(0, static_cast<int>(filtered.size()) - visible_rows);
        m_sfx_scroll_row = clamp_i(m_sfx_scroll_row, 0, max_scroll);

        draw_panel(m_sfx_list_rect, color_f(0.025f, 0.04f, 0.07f, 0.98f), color_f(0.38f, 0.46f, 0.58f), 1);

        const bool has_scroll = max_scroll > 0;
        const int row_w = has_scroll ? (list_w - 18) : (list_w - 8);
        for (int r = 0; r < visible_rows; ++r) {
            const int fi = m_sfx_scroll_row + r;
            if (fi >= static_cast<int>(filtered.size())) break;
            const int sfx_idx = filtered[static_cast<size_t>(fi)];
            const auto& meta = AudioSystem::get_sfx_meta(sfx_idx);
            const bool selected = (sfx_idx == m_sfx_selected_index);
            const bool item_muted = m_audio ? m_audio->is_sfx_item_muted(sfx_idx) : false;
            const float item_vol = m_audio ? m_audio->get_sfx_item_volume(sfx_idx) : 1.0f;
            const bool has_custom = m_audio && !m_audio->get_sfx_replacement_name(sfx_idx).empty();

            const irr::core::recti rr = make_rect(list_x + 4, list_y + 5 + r * row_h, row_w, row_h - 2);
            if (selected) {
                draw_panel(rr, color_f(0.16f, 0.30f, 0.44f, 0.98f), color_f(0.22f, 0.74f, 0.97f), 1);
            } else if ((r % 2) == 1) {
                m_canvas.draw2DRectangle(color_f(0.05f, 0.07f, 0.11f, 0.55f), rr);
            }

            // Цветной индикатор состояния эффекта.
            const irr::video::SColor dot_col = item_muted ? color_f(0.92f, 0.28f, 0.28f)
                                             : (has_custom ? color_f(0.22f, 0.84f, 0.96f)
                                                           : color_f(0.32f, 0.84f, 0.52f));
            m_canvas.draw2DRectangle(dot_col, make_rect(rr.UpperLeftCorner.X + 5, rr.UpperLeftCorner.Y + 8, 7, 9));

            const int badge_w = 56;
            const int name_max_w = rr.getWidth() - badge_w - 20;
            const std::string title_txt = truncate_utf8_px(m_font_11, meta.title, name_max_w);
            const irr::video::SColor name_col = selected ? color_f(0.99f, 0.90f, 0.56f)
                                              : (item_muted ? color_f(0.55f, 0.58f, 0.64f)
                                                            : color_f(0.84f, 0.90f, 0.96f));
            draw_text(m_font_11, title_txt,
                      make_rect(rr.UpperLeftCorner.X + 16, rr.UpperLeftCorner.Y, name_max_w, rr.getHeight()),
                      name_col, false, true);

            char badge[24];
            irr::video::SColor badge_col;
            if (item_muted) {
                snprintf(badge, sizeof(badge), "ВЫКЛ");
                badge_col = color_f(0.96f, 0.38f, 0.36f);
            } else {
                snprintf(badge, sizeof(badge), "%d%%", static_cast<int>(std::lround(item_vol * 100.0f)));
                badge_col = has_custom ? color_f(0.32f, 0.86f, 0.98f)
                          : (std::fabs(item_vol - 1.0f) > 0.02f ? color_f(0.96f, 0.78f, 0.32f)
                                                                : color_f(0.62f, 0.70f, 0.80f));
            }
            draw_text(m_font_11, badge,
                      make_rect(rr.LowerRightCorner.X - badge_w - 4, rr.UpperLeftCorner.Y, badge_w, rr.getHeight()),
                      badge_col, true, true);

            m_click_zones.push_back(ClickZone{rr, [this, sfx_idx]() { m_sfx_selected_index = sfx_idx; }, nullptr, nullptr});
        }

        // Полоса прокрутки списка эффектов.
        if (has_scroll) {
            const int track_x = list_x + list_w - 10;
            const int track_y = list_y + 6;
            const int track_h = list_h - 12;
            m_canvas.draw2DRectangle(color_f(0.08f, 0.11f, 0.16f, 0.95f), make_rect(track_x, track_y, 6, track_h));
            const float vis_frac = static_cast<float>(visible_rows) / static_cast<float>(filtered.size());
            const int thumb_h = std::max(20, static_cast<int>(std::lround(track_h * vis_frac)));
            const float pos_frac = static_cast<float>(m_sfx_scroll_row) / static_cast<float>(max_scroll);
            const int thumb_y = track_y + static_cast<int>(std::lround((track_h - thumb_h) * pos_frac));
            m_canvas.draw2DRectangle(color_f(0.46f, 0.62f, 0.78f, 0.95f), make_rect(track_x, thumb_y, 6, thumb_h));
        }

        // Правая панель: описание, индивидуальная громкость, выключение, прослушивание и замена WAV.
        const int rx = list_x + list_w + 8;
        const int ry = list_y;
        const int rw = bx + bw - 8 - rx;
        const int rh = list_h;
        draw_panel(make_rect(rx, ry, rw, rh), color_f(0.03f, 0.045f, 0.08f, 0.96f), color_f(0.38f, 0.46f, 0.58f), 1);

        const int sel_idx = clamp_i(m_sfx_selected_index, 0, total_sfx - 1);
        const auto& meta = AudioSystem::get_sfx_meta(sel_idx);
        const float item_vol = m_audio ? m_audio->get_sfx_item_volume(sel_idx) : 1.0f;
        const bool item_muted = m_audio ? m_audio->is_sfx_item_muted(sel_idx) : false;
        const std::string rep_name = m_audio ? m_audio->get_sfx_replacement_name(sel_idx) : std::string();

        draw_text(m_font_14, truncate_utf8_px(m_font_14, meta.title, rw - 24),
                  make_rect(rx + 12, ry + 10, rw - 24, 24), color_f(0.98f, 0.86f, 0.48f));
        static constexpr const char* kCatLabels[5] = {"Бой и магия", "Окружение", "Движение", "Рыбалка", "Интерфейс"};
        const char* cat_lbl = (meta.category >= 0 && meta.category < 5) ? kCatLabels[meta.category] : "Другое";
        char sub_buf[96];
        snprintf(sub_buf, sizeof(sub_buf), "%s  ·  %s", cat_lbl, meta.id);
        draw_text(m_font_11, sub_buf, make_rect(rx + 12, ry + 34, rw - 24, 18), color_f(0.56f, 0.78f, 0.94f));

        const int wrap_w = rw - 24;
        const auto desc_lines = wrap_utf8_lines(m_font_11, meta.desc, {wrap_w, wrap_w, wrap_w, wrap_w});
        for (size_t li = 0; li < desc_lines.size() && li < 4; ++li) {
            draw_text(m_font_11, desc_lines[li],
                      make_rect(rx + 12, ry + 56 + static_cast<int>(li) * 16, wrap_w, 16),
                      color_f(0.84f, 0.88f, 0.94f));
        }

        const std::string src_txt = rep_name.empty()
            ? (std::string("Источник: встроенный (") + meta.id + ".wav)")
            : (std::string("Свой WAV: ") + rep_name);
        draw_text(m_font_11, truncate_utf8_px(m_font_11, src_txt, rw - 24),
                  make_rect(rx + 12, ry + 126, rw - 24, 18),
                  rep_name.empty() ? color_f(0.68f, 0.76f, 0.86f) : color_f(0.32f, 0.88f, 0.98f));

        // Ползунок индивидуальной громкости (0%..150%).
        draw_text(m_font_14, "Громкость эффекта:", make_rect(rx + 12, ry + 150, 220, 22), color_f(0.88f, 0.92f, 0.96f));
        char ivb[24];
        snprintf(ivb, sizeof(ivb), "%d%%", static_cast<int>(std::lround(item_vol * 100.0f)));
        draw_text(m_font_14, ivb, make_rect(rx + rw - 68, ry + 150, 56, 22),
                  item_muted ? color_f(0.92f, 0.36f, 0.36f) : color_f(0.96f, 0.88f, 0.62f), true);
        m_sfx_item_slider_rect = make_rect(rx + 12, ry + 178, rw - 24, 14);
        draw_slider(m_sfx_item_slider_rect, clampf(item_vol / 1.5f, 0.0f, 1.0f),
                    item_muted ? color_f(0.55f, 0.32f, 0.32f) : color_f(0.96f, 0.72f, 0.24f));

        // Ряд кнопок 1: Прослушать / Вкл-Выкл.
        const int half_w = (rw - 30) / 2;
        make_button(make_rect(rx + 12, ry + 204, half_w, 30), "Прослушать", color_f(0.22f, 0.74f, 0.97f),
                    [this, sel_idx]() {
                        if (!m_audio) return;
                        if (m_muted) {
                            m_toast_text = "Весь звук отключён — снимите Mute";
                            m_toast_timer = 2.2f;
                        } else if (m_audio->get_sfx_item_volume(sel_idx) <= 0.001f) {
                            m_toast_text = "Громкость этого эффекта 0%";
                            m_toast_timer = 2.0f;
                        } else if (!m_audio->preview_sfx(sel_idx)) {
                            m_toast_text = "Не удалось воспроизвести эффект";
                            m_toast_timer = 2.0f;
                        }
                    }, m_font_11);
        const std::string item_mute_lbl = item_muted ? "Выключен (Включить)" : "Включён (Выключить)";
        make_button(make_rect(rx + 18 + half_w, ry + 204, rw - 30 - half_w, 30), item_mute_lbl,
                    item_muted ? color_f(0.94f, 0.30f, 0.30f) : color_f(0.28f, 0.84f, 0.50f),
                    [this, sel_idx, item_muted]() {
                        if (m_audio) m_audio->set_sfx_item_muted(sel_idx, !item_muted);
                    }, m_font_11);

        // Ряд кнопок 2: Заменить WAV / Сбросить.
        const int rep_w = rw - 156;
        make_button(make_rect(rx + 12, ry + 240, rep_w, 30), "Заменить WAV…", color_f(0.32f, 0.68f, 0.96f),
                    [this, sel_idx]() {
                        if (!m_audio) return;
#ifdef _WIN32
                        if (m_audio->choose_sfx_replacement(sel_idx)) {
                            m_toast_text = "Звук эффекта заменён и сохранён";
                            m_toast_timer = 2.6f;
                        }
#else
                        (void)sel_idx;
                        m_toast_text = "Выбор файла доступен в Windows-сборке";
                        m_toast_timer = 2.6f;
#endif
                    }, m_font_11);
        make_button(make_rect(rx + 18 + rep_w, ry + 240, 126, 30), "Сбросить", color_f(0.78f, 0.38f, 0.30f),
                    [this, sel_idx]() {
                        if (m_audio) {
                            m_audio->reset_sfx_item(sel_idx);
                            m_toast_text = "Эффект возвращён к настройкам по умолчанию";
                            m_toast_timer = 2.2f;
                        }
                    }, m_font_11);
        (void)bh;
    } else if (m_settings_tab == 2) {
        struct KbRow { std::string act; std::string lbl; irr::EKEY_CODE* ptr; };
        const auto& defs = action_defs();
        std::vector<KbRow> rows;
        for (int i = 0; i < ACTION_BAR_SLOTS; ++i) {
            const std::string& aid = m_slot_abilities[static_cast<size_t>(i)];
            const std::string full = aid.empty() ? "Пусто" : (defs.count(aid) ? defs.at(aid).full_name : aid);
            char lb[96];
            snprintf(lb, sizeof(lb), "Слот %d (%s)", i + 1, full.c_str());
            rows.push_back({"slot_" + std::to_string(i), lb, &m_keybinds.bar_keys[static_cast<size_t>(i)]});
        }
        rows.push_back({"ui_inventory", "Окно персонажа", &m_keybinds.char_win});
        rows.push_back({"ui_bags", "Сумки", &m_keybinds.bags_win});
        rows.push_back({"ui_talents", "Окно талантов", &m_keybinds.talents_win});
        rows.push_back({"ui_spellbook", "Книга умений", &m_keybinds.spellbook_win});
        rows.push_back({"ui_quests", "Папка квестов", &m_keybinds.quests_win});
        rows.push_back({"ui_shop", "Лавка Интенданта", &m_keybinds.shop_win});
        rows.push_back({"ui_map", "Карта мира", &m_keybinds.map_win});
        rows.push_back({"ui_loot", "Сбор трофеев", &m_keybinds.loot_key});
        rows.push_back({"ui_target_cycle", "Следующая цель", &m_keybinds.target_cycle});

        for (size_t i = 0; i < rows.size(); ++i) {
            const int col = static_cast<int>(i / 11);
            const int row = static_cast<int>(i % 11);
            const int col_w = (body.getWidth() - 12) / 3;
            const int rx = body.UpperLeftCorner.X + 10 + col * col_w;
            const int ry = body.UpperLeftCorner.Y + 10 + row * 31;
            const irr::core::recti lr = make_rect(rx, ry + 3, col_w - 88, 22);
            draw_text(m_font_11, truncate_utf8_px(m_font_11, rows[i].lbl, lr.getWidth()),
                      lr, color_f(0.88f, 0.92f, 0.96f), false, true, true, &lr);
            const std::string act = rows[i].act;
            const bool is_reb = (m_rebinding_action == act);
            const std::string cap = is_reb ? "Нажмите..." : key_name(*rows[i].ptr);
            make_button(make_rect(rx + col_w - 84, ry + 1, 74, 25), cap,
                        is_reb ? color_f(0.98f, 0.80f, 0.24f) : color_f(0.22f, 0.74f, 0.97f),
                        [this, act]() { m_rebinding_action = act; });
        }

        make_button(make_rect(body.LowerRightCorner.X - 208, body.LowerRightCorner.Y - 38, 196, 30),
                    "Сбросить по умолчанию", color_f(0.82f, 0.64f, 0.25f), [this]() {
                        m_rebinding_action.clear();
                        reset_default_keybinds();
                        m_toast_text = "Клавиши сброшены по умолчанию";
                        m_toast_timer = 2.6f;
                    });
    } else if (m_settings_tab == 3) {
        const std::vector<std::pair<std::string, std::string>> model_entries = {
            {"necromancer", "Некромант"},
            {"skeleton_minion", "Скелет-воин"},
            {"skeleton_tank", "Скелет-танк"},
            {"skeleton_mage", "Скелет-маг"},
            {"skeleton_crossbow", "Скелет-арбалетчик"},
            {"skeleton_cavalry", "Скелет-всадник (рапира)"},
            {"quest_npc", "NPC · Хранитель квестов"},
            {"angler_npc", "NPC · Старый Рыболов"},
            {"stable_npc", "NPC · Конюх"},
            {"horse_draft", "Конь · Вороной тяжеловоз"},
            {"horse_skeleton", "Конь · Костяной конь"},
            {"winged_lion", "Скакун · Крылатый лев"},
            {"bunny", "Зона 1 · Кролик"}, {"frog", "Зоны 1–2 · Лягушка"},
            {"birb", "Зона 1 · Птица"}, {"mushroom_king", "Зона 1 · Король грибов"},
            {"cactoro", "Зона 2 · Какторо"}, {"tribal", "Зоны 2–3 · Племенной воин"},
            {"dino", "Зона 3 · Динозавр"}, {"orc", "Зоны 3–4 · Орк"},
            {"orc_skull", "Зона 3 · Орк-череп"}, {"monkroose", "Зона 3 · Монкруз"},
            {"yeti", "Зоны 5–6 · Йети"},
            {"blue_demon", "Зоны 5–6 · Синий демон"}, {"ninja", "Зоны 4–5 · Ниндзя"},
            {"alien", "Зона 4 · Пришелец"}, {"demon", "Зоны 4–5 · Демон"},
            {"fish", "Зоны 2–6 · Рыба"},
            {"boss_mushroom_king", "Босс 1 · Король грибов"}, {"boss_orc_skull", "Босс 2 · Орк-череп"},
            {"boss_demon", "Босс 3 · Демон"}, {"boss_yeti", "Босс 4 · Йети"},
            {"boss_blue_demon", "Босс 5 · Синий демон"}, {"boss_orc", "Босс 6 · Орк"}
        };
        m_model_entry_count = static_cast<int>(model_entries.size());
        m_model_setting_index = clamp_i(m_model_setting_index, 0, m_model_entry_count - 1);
        const int list_x = body.UpperLeftCorner.X + 10;
        const int list_y = body.UpperLeftCorner.Y + 12;
        const int list_w = 212;
        const int row_h = 35;
        const int visible_rows = 10;
        m_model_scroll_row = clamp_i(m_model_scroll_row, 0, std::max(0, m_model_entry_count - visible_rows));
        if (m_model_setting_index < m_model_scroll_row) m_model_scroll_row = m_model_setting_index;
        if (m_model_setting_index >= m_model_scroll_row + visible_rows) m_model_scroll_row = m_model_setting_index - visible_rows + 1;
        m_model_list_rect = make_rect(list_x, list_y, list_w, visible_rows * row_h);
        draw_panel(m_model_list_rect, color_f(0.025f, 0.04f, 0.07f, 0.98f), color_f(0.42f, 0.50f, 0.62f), 1);
        for (int row = 0; row < visible_rows; ++row) {
            const int idx = m_model_scroll_row + row;
            if (idx >= m_model_entry_count) break;
            const auto& entry = model_entries[static_cast<size_t>(idx)];
            const irr::core::recti rr(list_x + 3, list_y + row * row_h + 2, list_x + list_w - 3, list_y + (row + 1) * row_h - 1);
            const bool selected_row = idx == m_model_setting_index;
            if (selected_row) draw_panel(rr, color_f(0.18f, 0.34f, 0.48f), color_f(0.22f, 0.74f, 0.97f), 1);
            draw_text(m_font_11, entry.second, make_rect(rr.UpperLeftCorner.X + 5, rr.UpperLeftCorner.Y, rr.getWidth() - 10, rr.getHeight()),
                      selected_row ? color_f(0.99f, 0.90f, 0.56f) : color_f(0.82f, 0.88f, 0.94f), false, true);
            m_click_zones.push_back(ClickZone{rr, [this, idx]() {
                if (m_model_setting_index != idx) m_model_animation_actions_scroll_row = 0;
                m_model_setting_index = idx;
                m_model_animation_dropdown_action.clear();
            }, nullptr, nullptr});
        }
        make_button(make_rect(list_x, list_y + visible_rows * row_h + 6, 102, 26), "Вверх", color_f(0.40f, 0.50f, 0.62f),
                    [this]() {
                        m_model_setting_index = clamp_i(m_model_setting_index - 1, 0, m_model_entry_count - 1);
                        m_model_animation_actions_scroll_row = 0;
                        m_model_animation_dropdown_action.clear();
                    }, m_font_11);
        make_button(make_rect(list_x + 110, list_y + visible_rows * row_h + 6, 102, 26), "Вниз", color_f(0.40f, 0.50f, 0.62f),
                    [this]() {
                        m_model_setting_index = clamp_i(m_model_setting_index + 1, 0, m_model_entry_count - 1);
                        m_model_animation_actions_scroll_row = 0;
                        m_model_animation_dropdown_action.clear();
                    }, m_font_11);

        const int control_x = body.UpperLeftCorner.X + 238;
        const int control_w = body.LowerRightCorner.X - control_x - 10;
        const int by = body.UpperLeftCorner.Y;
        const auto& selected = model_entries[static_cast<size_t>(m_model_setting_index)];
        m_window_buttons.push_back({"set.window", make_rect(control_x, by + 6, 132, 28), [this]() { m_model_settings_subtab = 0; }});
        make_button(make_rect(control_x, by + 6, 132, 28), "Внешний вид",
                    m_model_settings_subtab == 0 ? color_f(0.22f, 0.74f, 0.97f) : color_f(0.36f, 0.42f, 0.50f),
                    [this]() { m_model_settings_subtab = 0; m_model_animation_dropdown_action.clear(); }, m_font_11);
        m_window_buttons.push_back({"set.window", make_rect(control_x + 140, by + 6, 132, 28), [this]() { m_model_settings_subtab = 1; }});
        make_button(make_rect(control_x + 140, by + 6, 132, 28), "Анимации",
                    m_model_settings_subtab == 1 ? color_f(0.22f, 0.74f, 0.97f) : color_f(0.36f, 0.42f, 0.50f),
                    [this]() { m_model_settings_subtab = 1; m_model_animation_dropdown_action.clear(); m_model_animation_actions_scroll_row = 0; }, m_font_11);
        if (m_model_settings_subtab == 1) {
            draw_text(m_font_14, "Анимации модели: " + selected.second, make_rect(control_x, by + 40, control_w, 22), color_f(0.96f, 0.86f, 0.48f));
            const auto actions = m_world->get_model_animation_actions(selected.first);
            const auto all_animation_names = m_world->get_model_animation_clips(selected.first);
            const bool animation_toggle_supported = selected.first != "horse_draft" &&
                selected.first != "horse_skeleton" && selected.first != "winged_lion" && selected.first != "skeleton_cavalry";
            m_model_animation_dropdown_rect = make_rect(0, 0, 0, 0);
            m_model_animation_dropdown_option_count = 0;
            m_model_animation_actions_rect = make_rect(0, 0, 0, 0);
            m_model_animation_actions_count = static_cast<int>(actions.size());
            auto action_label = [](const std::string& action) -> std::string {
                if (action == "idle") return "Стойка";
                if (action == "walk") return "Ходьба";
                if (action == "walk_alt") return "Доп. ходьба";
                if (action == "run") return "Бег";
                if (action == "trot") return "Рысь (трусцой)";
                if (action == "gallop") return "Галоп";
                if (action == "jump") return "Прыжок";
                if (action == "rear") return "На дыбы";
                if (action == "summon") return "Призыв";
                if (action == "dismiss") return "Отзыв";
                if (action == "mount") return "Посадка на лошадь";
                if (action == "dismount") return "Сход с лошади";
                if (action == "mounted_idle") return "На лошади · стойка";
                if (action == "mounted_walk") return "На лошади · шаг";
                if (action == "mounted_trot") return "На лошади · трусцой";
                if (action == "mounted_gallop") return "На лошади · галоп";
                if (action == "mounted_jump") return "На лошади · прыжок";
                if (action == "spell") return "Заклинание";
                if (action == "attack") return "Атака";
                if (action == "attack2") return "Вторая атака";
                if (action == "attack_ranged") return "Дальняя атака";
                if (action == "hit") return "Получение урона";
                if (action == "spawn") return "Появление";
                if (action == "death") return "Смерть";
                return action;
            };
            if (actions.empty() || all_animation_names.empty()) {
                draw_text(m_font_11, "Для этой модели не найдено доступных анимаций.", make_rect(control_x, by + 82, control_w, 28), color_f(0.80f, 0.84f, 0.90f));
            } else {
                const int label_w = 148;
                draw_text(m_font_11, "Действие", make_rect(control_x, by + 68, label_w, 20), color_f(0.72f, 0.82f, 0.92f));
                draw_text(m_font_11, "Выбранный клип (нажмите для выбора)", make_rect(control_x + label_w + 6, by + 68, control_w - label_w - 64, 20), color_f(0.72f, 0.82f, 0.92f));
                irr::core::recti dropdown_anchor;
                const int row_y = by + 90, row_h = 30;
                const int footer_reserve = (static_cast<int>(actions.size()) > 9) ? 30 : 8;
                const int max_list_h = std::max(row_h, body.LowerRightCorner.Y - row_y - footer_reserve);
                const int visible_actions = std::max(1, max_list_h / row_h);
                m_model_animation_actions_visible = visible_actions;
                m_model_animation_actions_scroll_row = clamp_i(
                    m_model_animation_actions_scroll_row, 0,
                    std::max(0, m_model_animation_actions_count - visible_actions));
                const int shown_rows = std::min(visible_actions, m_model_animation_actions_count);
                m_model_animation_actions_rect = make_rect(control_x, row_y, control_w, shown_rows * row_h);
                for (int r = 0; r < shown_rows; ++r) {
                    const int i = m_model_animation_actions_scroll_row + r;
                    if (i >= m_model_animation_actions_count) break;
                    const std::string action = actions[static_cast<size_t>(i)];
                    const int ry = row_y + r * row_h;
                    draw_text(m_font_11, action_label(action), make_rect(control_x, ry, label_w, 26), color_f(0.86f, 0.90f, 0.96f), false, true);
                    const int clip_width = control_w - label_w - (animation_toggle_supported ? 116 : 64);
                    const irr::core::recti select_rect = make_rect(control_x + label_w + 6, ry, clip_width, 26);
                    const std::string current_clip = m_world->get_model_animation_selection(selected.first, action);
                    make_button(select_rect, current_clip.empty() ? "Не выбрано" : current_clip, color_f(0.22f, 0.52f, 0.68f),
                                [this, action]() {
                                    if (m_model_animation_dropdown_action == action) m_model_animation_dropdown_action.clear();
                                    else { m_model_animation_dropdown_action = action; m_model_animation_dropdown_scroll_row = 0; }
                                }, m_font_11);
                    if (animation_toggle_supported) {
                        const bool enabled = m_world->get_model_animation_enabled(selected.first, action);
                        make_button(make_rect(control_x + control_w - 108, ry, 52, 26), enabled ? "Вкл" : "Выкл",
                                    enabled ? color_f(0.24f, 0.55f, 0.40f) : color_f(0.52f, 0.34f, 0.34f),
                                    [this, id = selected.first, action, enabled]() {
                                        m_world->set_model_animation_enabled(id, action, !enabled);
                                        m_model_animation_dropdown_action.clear();
                                    }, m_font_11);
                    }
                    make_button(make_rect(control_x + control_w - 52, ry, 52, 26), "Сброс", color_f(0.44f, 0.50f, 0.58f),
                                [this, id = selected.first, action]() {
                                    m_world->set_model_animation_selection(id, action, "");
                                    m_world->set_model_animation_enabled(id, action, true);
                                    m_model_animation_dropdown_action.clear();
                                }, m_font_11);
                    if (m_model_animation_dropdown_action == action) dropdown_anchor = select_rect;
                }
                if (m_model_animation_actions_count > visible_actions) {
                    const int fy = body.LowerRightCorner.Y - 28;
                    const int max_sc = std::max(0, m_model_animation_actions_count - visible_actions);
                    char sc_buf[64];
                    snprintf(sc_buf, sizeof(sc_buf), "Строки %d–%d из %d (колесо мыши)",
                             m_model_animation_actions_scroll_row + 1,
                             std::min(m_model_animation_actions_count, m_model_animation_actions_scroll_row + visible_actions),
                             m_model_animation_actions_count);
                    draw_text(m_font_11, sc_buf, make_rect(control_x, fy, control_w - 156, 22), color_f(0.68f, 0.78f, 0.90f), false, true);
                    make_button(make_rect(control_x + control_w - 150, fy, 72, 22), "Вверх", color_f(0.40f, 0.50f, 0.62f),
                                [this]() {
                                    m_model_animation_actions_scroll_row = std::max(0, m_model_animation_actions_scroll_row - 1);
                                    m_model_animation_dropdown_action.clear();
                                }, m_font_11, m_model_animation_actions_scroll_row <= 0);
                    make_button(make_rect(control_x + control_w - 72, fy, 72, 22), "Вниз", color_f(0.40f, 0.50f, 0.62f),
                                [this, max_sc]() {
                                    m_model_animation_actions_scroll_row = std::min(max_sc, m_model_animation_actions_scroll_row + 1);
                                    m_model_animation_dropdown_action.clear();
                                }, m_font_11, m_model_animation_actions_scroll_row >= max_sc);
                }
                if (!m_model_animation_dropdown_action.empty() && dropdown_anchor.getWidth() > 0) {
                    const auto animation_names = m_world->get_model_animation_clips(selected.first, m_model_animation_dropdown_action);
                    if (animation_names.empty()) {
                        draw_text(m_font_11, "Нет клипов для этого действия.", make_rect(dropdown_anchor.UpperLeftCorner.X, dropdown_anchor.LowerRightCorner.Y + 4, dropdown_anchor.getWidth(), 24), color_f(0.80f, 0.84f, 0.90f));
                    } else {
                    size_t longest = 0;
                    for (const auto& name : animation_names) longest = std::max(longest, name.size());
                    const auto screen_size = m_driver->getScreenSize();
                    const int screen_w = static_cast<int>(screen_size.Width), screen_h = static_cast<int>(screen_size.Height);
                    const int dropdown_w = clamp_i(std::max(260, static_cast<int>(longest) * 9 + 34), 260, std::max(260, screen_w - 16));
                    const int visible_rows = std::min(8, static_cast<int>(animation_names.size()));
                    const int dropdown_h = visible_rows * 25 + 8;
                    const int dropdown_x = clamp_i(dropdown_anchor.UpperLeftCorner.X - (dropdown_w - dropdown_anchor.getWidth()) / 2, 8, std::max(8, screen_w - dropdown_w - 8));
                    int dropdown_y = dropdown_anchor.LowerRightCorner.Y + 2;
                    if (dropdown_y + dropdown_h > body.LowerRightCorner.Y) dropdown_y = dropdown_anchor.UpperLeftCorner.Y - dropdown_h - 2;
                    dropdown_y = clamp_i(dropdown_y, 8, std::max(8, screen_h - dropdown_h - 8));
                    m_model_animation_dropdown_rect = make_rect(dropdown_x, dropdown_y, dropdown_w, dropdown_h);
                    m_model_animation_dropdown_option_count = static_cast<int>(animation_names.size());
                    m_model_animation_dropdown_scroll_row = clamp_i(m_model_animation_dropdown_scroll_row, 0, std::max(0, m_model_animation_dropdown_option_count - visible_rows));
                    draw_panel(m_model_animation_dropdown_rect, color_f(0.025f, 0.04f, 0.07f, 0.99f), color_f(0.42f, 0.58f, 0.72f), 2);
                    for (int row = 0; row < visible_rows; ++row) {
                        const int idx = m_model_animation_dropdown_scroll_row + row;
                        if (idx >= m_model_animation_dropdown_option_count) break;
                        const std::string clip_name = animation_names[static_cast<size_t>(idx)];
                        const irr::core::recti option_rect = make_rect(dropdown_x + 4, dropdown_y + 4 + row * 25, dropdown_w - 8, 24);
                        draw_text(m_font_11, clip_name, make_rect(option_rect.UpperLeftCorner.X + 8, option_rect.UpperLeftCorner.Y, option_rect.getWidth() - 16, option_rect.getHeight()), color_f(0.90f, 0.93f, 0.98f), false, true);
                        m_click_zones.push_back(ClickZone{option_rect, [this, id = selected.first, action = m_model_animation_dropdown_action, clip_name]() {
                            m_world->set_model_animation_selection(id, action, clip_name);
                            m_model_animation_dropdown_action.clear();
                        }, nullptr, nullptr});
                    }
                    }
                }
            }
        } else {
            const ModelAdjustment adj = m_world->get_model_adjustment(selected.first);
            draw_text(m_font_14, "Выбрано: " + selected.second, make_rect(control_x, by + 40, control_w, 24), color_f(0.96f, 0.86f, 0.48f));

        char off_buf[32];
        snprintf(off_buf, sizeof(off_buf), "%.2f м", adj.ground_offset);
        draw_text(m_font_11, "Размер: " + std::to_string(static_cast<int>(std::lround(adj.scale * 100.0f))) + "%",
                  make_rect(control_x, by + 40, 180, 20), color_f(0.86f, 0.90f, 0.96f));
        make_button(make_rect(control_x, by + 62, 76, 28), "− 0.10", color_f(0.36f, 0.48f, 0.62f),
                    [this, id = selected.first, adj]() {
                        ModelAdjustment n = adj; n.scale -= 0.10f; m_world->set_model_adjustment(id, n);
                    }, m_font_11);
        make_button(make_rect(control_x + 82, by + 62, 76, 28), "+ 0.10", color_f(0.22f, 0.74f, 0.97f),
                    [this, id = selected.first, adj]() {
                        ModelAdjustment n = adj; n.scale += 0.10f; m_world->set_model_adjustment(id, n);
                    }, m_font_11);

        draw_text(m_font_11, std::string("Высота от земли: ") + off_buf,
                  make_rect(control_x + 196, by + 40, control_w - 196, 20), color_f(0.86f, 0.90f, 0.96f));
        make_button(make_rect(control_x + 196, by + 62, 76, 28), "− 0.05", color_f(0.36f, 0.48f, 0.62f),
                    [this, id = selected.first, adj]() {
                        ModelAdjustment n = adj; n.ground_offset -= 0.05f; m_world->set_model_adjustment(id, n);
                    }, m_font_11);
        make_button(make_rect(control_x + 278, by + 62, 76, 28), "+ 0.05", color_f(0.22f, 0.74f, 0.97f),
                    [this, id = selected.first, adj]() {
                        ModelAdjustment n = adj; n.ground_offset += 0.05f; m_world->set_model_adjustment(id, n);
                    }, m_font_11);

        // 360-degree per-axis orientation controls
        draw_text(m_font_11, "Ориентация модели 360° (наклон, поворот, переворот):",
                  make_rect(control_x, by + 100, control_w, 20), color_f(0.95f, 0.82f, 0.44f));

        auto rot_row = [&](int ry, const char* label, float cur_deg, auto setter) {
            char lbuf[48];
            snprintf(lbuf, sizeof(lbuf), "%s: %d°", label, static_cast<int>(std::lround(cur_deg)));
            draw_text(m_font_11, lbuf, make_rect(control_x, ry + 4, 124, 22), color_f(0.86f, 0.90f, 0.96f));
            const float deltas[5] = {-90.0f, -15.0f, 15.0f, 90.0f, 180.0f};
            const char* caps[5] = {"-90°", "-15°", "+15°", "+90°", "180°"};
            const irr::video::SColor cols[5] = {
                color_f(0.36f, 0.48f, 0.62f), color_f(0.36f, 0.48f, 0.62f),
                color_f(0.22f, 0.74f, 0.97f), color_f(0.22f, 0.74f, 0.97f),
                color_f(0.86f, 0.66f, 0.24f)
            };
            for (int k = 0; k < 5; ++k) {
                const float d = deltas[k];
                make_button(make_rect(control_x + 128 + k * 66, ry, 60, 28), caps[k], cols[k],
                            [setter, d]() { setter(d); }, m_font_11);
            }
        };

        rot_row(by + 124, "Наклон X", adj.rot_x_deg, [this, id = selected.first, adj](float d) {
            ModelAdjustment n = adj; n.rot_x_deg += d; m_world->set_model_adjustment(id, n);
        });
        rot_row(by + 158, "Поворот Y", adj.rot_y_deg, [this, id = selected.first, adj](float d) {
            ModelAdjustment n = adj; n.rot_y_deg += d; m_world->set_model_adjustment(id, n);
        });
        rot_row(by + 192, "Крен Z", adj.rot_z_deg, [this, id = selected.first, adj](float d) {
            ModelAdjustment n = adj; n.rot_z_deg += d; m_world->set_model_adjustment(id, n);
        });

        draw_text(m_font_11, "Углы, масштаб и высота сохраняются в model_settings.ini.\nПоворот 180° по X или Z переворачивает модель (ноги/голова).\nСвои модели (.fbx/.gltf/.glb) сохраняются в model_paths.ini.",
                  make_rect(control_x, by + 234, control_w, 54), color_f(0.70f, 0.78f, 0.88f));

        make_button(make_rect(control_x, body.LowerRightCorner.Y - 82, 180, 30), "Сбросить углы (0°)", color_f(0.44f, 0.58f, 0.74f),
                    [this, id = selected.first, adj]() {
                        ModelAdjustment n = adj;
                        n.rot_x_deg = 0.0f; n.rot_y_deg = 0.0f; n.rot_z_deg = 0.0f;
                        m_world->set_model_adjustment(id, n);
                    }, m_font_11);
        make_button(make_rect(control_x + 190, body.LowerRightCorner.Y - 82, 180, 30), "Сбросить всё", color_f(0.82f, 0.64f, 0.25f),
                    [this, id = selected.first]() {
                        m_world->set_model_adjustment(id, ModelAdjustment{1.0f, 0.0f, 0.0f, 0.0f, 0.0f});
                    }, m_font_11);
#ifdef _WIN32
        make_button(make_rect(control_x, body.LowerRightCorner.Y - 44, 240, 32), "Выбрать файл модели…", color_f(0.22f, 0.74f, 0.97f),
                    [this, id = selected.first]() {
                        wchar_t file_name[MAX_PATH] = {};
                        OPENFILENAMEW ofn{};
                        ofn.lStructSize = sizeof(ofn);
                        ofn.hwndOwner = GetForegroundWindow();
                        ofn.lpstrFilter = L"3D-модели (*.fbx;*.gltf;*.glb)\0*.fbx;*.gltf;*.glb\0Все файлы (*.*)\0*.*\0";
                        ofn.lpstrFile = file_name;
                        ofn.nMaxFile = MAX_PATH;
                        ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
                        if (GetOpenFileNameW(&ofn)) {
                            char path[MAX_PATH * 4] = {};
                            WideCharToMultiByte(CP_ACP, 0, file_name, -1, path, static_cast<int>(sizeof(path)), nullptr, nullptr);
                            if (m_world->replace_model_file(id, path)) {
                                m_toast_text = "Модель загружена: " + id;
                                m_toast_timer = 3.0f;
                            } else {
                                m_toast_text = "Не удалось загрузить модель. Проверьте формат и файл.";
                                m_toast_timer = 3.4f;
                            }
                        }
                    }, m_font_11);
#endif
        }
    } else if (m_settings_tab == 5) {
        const int mx = body.UpperLeftCorner.X + 16;
        const int my = body.UpperLeftCorner.Y + 18;
        draw_text(m_font_18, "Режим передвижения", make_rect(mx, my, 420, 28), color_f(0.96f, 0.82f, 0.42f));
        const bool walk_mode = m_world->is_walk_mode();
        draw_text(m_font_14, "Клавиша " + key_short(m_keybinds.movement_mode) + " переключает шаг / бег.",
                  make_rect(mx, my + 48, 620, 26), color_f(0.86f, 0.90f, 0.96f));
        draw_text(m_font_18, walk_mode ? "Сейчас: ШАГ" : "Сейчас: БЕГ",
                  make_rect(mx, my + 88, 360, 34), walk_mode ? color_f(0.32f, 0.90f, 0.62f) : color_f(0.96f, 0.76f, 0.32f));
        draw_text(m_font_11, "По умолчанию выбран шаг. Shift включает быстрый бег / галоп.",
                  make_rect(mx, my + 148, 620, 22), color_f(0.72f, 0.82f, 0.92f));
        draw_text(m_font_11, "Переключение выполняется клавишей в игре, без кнопок меню.",
                  make_rect(mx, my + 176, 620, 22), color_f(0.72f, 0.82f, 0.92f));
    } else if (m_settings_tab == 6) {
        struct SoundEntry { std::string id; std::string label; };
        std::vector<SoundEntry> entries = {
            {"necromancer.skull_cast", "Некромант · Выстрел черепа"},
            {"necromancer.skull_impact", "Некромант · Попадание черепа"},
            {"necromancer.bone_blast", "Некромант · Взрыв"},
            {"necromancer.auto_attack", "Некромант · Автобой"},
            {"skeleton_minion.melee", "Скелет-миньон · Удар оружием"},
            {"skeleton_tank.melee", "Скелет-танк · Удар оружием"},
            {"skeleton_tank.shield", "Скелет-танк · Удар щитом"},
            {"skeleton_crossbow.shot", "Арбалетчик · Выстрел арбалета"},
            {"skeleton_crossbow.arrow", "Арбалетчик · Полёт стрелы"},
            {"skeleton_cavalry.melee", "Скелет-всадник · Выпад рапирой"},
            {"skeleton_mage.cast", "Скелет-маг · Магический выстрел"},
            {"mob.all.melee", "Все мобы · Ближний бой (общий)"},
            {"mob.all.ranged", "Все мобы · Дальний бой (общий)"}
        };
        const std::vector<std::pair<std::string, std::string>> mobs = {
            {"bunny", "Кролик"}, {"frog", "Лягушка"}, {"birb", "Птица"},
            {"mushroom_king", "Король грибов"}, {"cactoro", "Какторо"}, {"tribal", "Племенной воин"},
            {"dino", "Динозавр"}, {"monkroose", "Монкруз"}, {"orc", "Орк"},
            {"orc_skull", "Орк-череп"}, {"yeti", "Йети"}, {"blue_demon", "Синий демон"},
            {"ninja", "Ниндзя"}, {"alien", "Пришелец"}, {"demon", "Демон"}, {"fish", "Рыба-хищник"}
        };
        for (const auto& mob : mobs) {
            entries.push_back({"mob." + mob.first + ".melee", mob.second + " · Ближняя атака"});
            entries.push_back({"mob." + mob.first + ".ranged", mob.second + " · Дальняя атака"});
        }
        const std::vector<std::pair<std::string, std::string>> bosses = {
            {"mushroom_king", "Босс · Король грибов"}, {"orc_skull", "Босс · Орк-череп"},
            {"demon", "Босс · Демон"}, {"yeti", "Босс · Йети"},
            {"blue_demon", "Босс · Синий демон"}, {"orc", "Босс · Орк"}
        };
        for (const auto& boss : bosses) {
            entries.push_back({"mob.boss_" + boss.first + ".melee", boss.second + " · Ближняя атака"});
            entries.push_back({"mob.boss_" + boss.first + ".ranged", boss.second + " · Дальняя атака"});
        }
        entries.push_back({"fishing.cast", "Рыбалка · Заброс"});
        entries.push_back({"fishing.bite", "Рыбалка · Поклёвка"});
        entries.push_back({"fishing.hook", "Рыбалка · Подсечка"});
        entries.push_back({"fishing.reel", "Рыбалка · Вытягивание"});
        entries.push_back({"fishing.catch", "Рыбалка · Улов"});
        entries.push_back({"raft.move", "Плот · Движение по воде"});

        m_admin_sound_index = clamp_i(m_admin_sound_index, 0, static_cast<int>(entries.size()) - 1);
        const int list_x = body.UpperLeftCorner.X + 10;
        const int list_y = body.UpperLeftCorner.Y + 8;
        const int row_h = 34;
        const int visible_rows = 10;
        m_admin_sound_scroll_row = clamp_i(m_admin_sound_scroll_row, 0, std::max(0, static_cast<int>(entries.size()) - visible_rows));
        if (m_admin_sound_index < m_admin_sound_scroll_row) m_admin_sound_scroll_row = m_admin_sound_index;
        if (m_admin_sound_index >= m_admin_sound_scroll_row + visible_rows) m_admin_sound_scroll_row = m_admin_sound_index - visible_rows + 1;
        m_admin_sound_list_rect = make_rect(list_x, list_y, 354, visible_rows * row_h);
        draw_panel(m_admin_sound_list_rect, color_f(0.025f, 0.04f, 0.07f, 0.98f), color_f(0.42f, 0.50f, 0.62f), 1);
        for (int row = 0; row < visible_rows; ++row) {
            const int idx = m_admin_sound_scroll_row + row;
            if (idx >= static_cast<int>(entries.size())) break;
            const irr::core::recti rr(list_x + 3, list_y + row * row_h + 2, list_x + 351, list_y + (row + 1) * row_h - 1);
            const bool selected = idx == m_admin_sound_index;
            if (selected) draw_panel(rr, color_f(0.16f, 0.30f, 0.42f), color_f(0.22f, 0.74f, 0.97f), 1);
            draw_text(m_font_11, truncate_utf8_px(m_font_11, entries[static_cast<size_t>(idx)].label, rr.getWidth() - 10),
                      make_rect(rr.UpperLeftCorner.X + 5, rr.UpperLeftCorner.Y, rr.getWidth() - 10, rr.getHeight()),
                      selected ? color_f(0.99f, 0.90f, 0.56f) : color_f(0.82f, 0.88f, 0.94f), false, true);
            m_click_zones.push_back(ClickZone{rr, [this, idx]() { m_admin_sound_index = idx; }, nullptr, nullptr});
        }

        const auto& selected = entries[static_cast<size_t>(m_admin_sound_index)];
        const int control_x = list_x + 368;
        const int control_w = body.LowerRightCorner.X - control_x - 10;
        draw_text(m_font_14, selected.label, make_rect(control_x, list_y + 8, control_w, 38), color_f(0.96f, 0.86f, 0.48f));
        const std::string path = m_audio ? m_audio->get_custom_sound_path(selected.id) : std::string();
        draw_text(m_font_11, path.empty() ? "Пользовательский звук не выбран" : truncate_utf8_px(m_font_11, path, control_w),
                  make_rect(control_x, list_y + 52, control_w, 38), color_f(0.72f, 0.82f, 0.92f));
#ifdef _WIN32
        make_button(make_rect(control_x, list_y + 102, 170, 32), "Выбрать WAV-файл…", color_f(0.22f, 0.74f, 0.97f),
                    [this, id = selected.id]() {
                        wchar_t file_name[MAX_PATH] = {};
                        OPENFILENAMEW ofn{};
                        ofn.lStructSize = sizeof(ofn);
                        ofn.hwndOwner = GetForegroundWindow();
                        ofn.lpstrFilter = L"Звуковые файлы WAV (*.wav)\0*.wav\0Все файлы (*.*)\0*.*\0";
                        ofn.lpstrFile = file_name;
                        ofn.nMaxFile = MAX_PATH;
                        ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
                        if (GetOpenFileNameW(&ofn)) {
                            char path_buf[MAX_PATH * 4] = {};
                            WideCharToMultiByte(CP_UTF8, 0, file_name, -1, path_buf, static_cast<int>(sizeof(path_buf)), nullptr, nullptr);
                            if (m_audio) m_audio->set_custom_sound(id, path_buf);
                        }
                    }, m_font_11);
#endif
        make_button(make_rect(control_x + 178, list_y + 102, 126, 32), "Сбросить", color_f(0.78f, 0.38f, 0.30f),
                    [this, id = selected.id]() { if (m_audio) m_audio->set_custom_sound(id, std::string()); }, m_font_11);
        const auto hint1 = wrap_utf8_lines(m_font_11, "Поддерживаются WAV-файлы. Пути сохраняются в custom_sounds.ini.", {control_w - 6, control_w - 6});
        for (size_t hi = 0; hi < hint1.size(); ++hi) {
            draw_text(m_font_11, hint1[hi], make_rect(control_x, list_y + 150 + static_cast<int>(hi) * 16, control_w - 6, 16), color_f(0.70f, 0.78f, 0.88f));
        }
        const auto hint2 = wrap_utf8_lines(m_font_11, "Для мобов индивидуальная настройка имеет приоритет над общей настройкой ближнего / дальнего боя.", {control_w - 6, control_w - 6, control_w - 6});
        for (size_t hi = 0; hi < hint2.size(); ++hi) {
            draw_text(m_font_11, hint2[hi], make_rect(control_x, list_y + 194 + static_cast<int>(hi) * 16, control_w - 6, 16), color_f(0.70f, 0.78f, 0.88f));
        }
    } else if (m_settings_tab == 7) {
        struct ThemeEntry { std::string id; std::string label; };
        const std::vector<ThemeEntry> entries = {
            {"hud_player", "Фон: панель игрока"}, {"hud_target", "Фон: панель цели"},
            {"window", "Фон: все окна"}, {"hud_inventory", "Фон: окно инвентаря"}, {"hud_army", "Фон: карточка миньона"},
            {"hud_army_title", "Фон: заголовок армии"}, {"hud_commands", "Фон: команды армии"},
            {"hud_hotbar", "Фон: панель умений"}, {"hud_chat", "Фон: чат"},
            {"hud_menu", "Фон: панель меню"}, {"hud_gold", "Фон: золото"},
            {"buff_scroll_power", "Эффект — Тёмная мощь"}, {"buff_scroll_armor", "Эффект — Костяная броня"},
            {"buff_bone_shield", "Эффект — Костяной щит"}, {"buff_blood_frenzy", "Эффект — Неистовство"},
            {"world_map", "Основная карта мира"}, {"bezel", "Рамка мини-карты"},
            {"slot", "Ячейки"},
            {"banner", "Ленты заголовков"}, {"corner", "Угловые элементы"},
            {"btn", "Кнопки обычные"}, {"btn_on", "Кнопки выбранные"},
            {"btn_off", "Кнопки отключённые"}, {"btn_red", "Кнопки закрытия"}, {"close", "Значок закрытия"},
            {"talent_army", "Таланты — ветка армии"}, {"talent_magic", "Таланты — тёмная магия"},
            {"talent_blood", "Таланты — кровь и кость"},
            {"talents_window_army", "Окно талантов — армия"}, {"talents_window_magic", "Окно талантов — магия"},
            {"talents_window_blood", "Окно талантов — кровь"},
            {"ic_blue_skull", "Значок — Синий череп"}, {"ic_bone_blast", "Значок — Костяной взрыв"},
            {"ic_curse_weakness", "Значок — Проклятие"}, {"ic_dark_heal", "Значок — Тёмное лечение"},
            {"ic_mount_skeleton_horse", "Значок — Костяной конь"}, {"ic_recall_sanctuary", "Значок — Возврат"},
            {"ic_summon_cavalry", "Значок — Всадник"}, {"ic_summon_crossbow", "Значок — Арбалетчик"},
            {"ic_summon_mage", "Значок — Маг"}, {"ic_summon_minion", "Значок — Воин"},
            {"ic_summon_squad", "Значок — Отряд"}, {"ic_summon_tank", "Значок — Танк"},
            {"mm_bags", "Меню — Сумки"}, {"mm_book", "Меню — Книга"}, {"mm_hero", "Меню — Персонаж"},
            {"mm_loot", "Меню — Добыча"}, {"mm_map", "Меню — Карта"}, {"mm_opts", "Меню — Настройки"},
            {"mm_quest", "Меню — Квесты"}, {"mm_shop", "Меню — Лавка"}, {"mm_talents", "Меню — Таланты"},
            {"item_head", "Предмет — Голова"}, {"item_neck", "Предмет — Шея"},
            {"item_shoulder", "Предмет — Наплечники"}, {"item_chest", "Предмет — Грудь"},
            {"item_waist", "Предмет — Пояс"}, {"item_hands", "Предмет — Перчатки"},
            {"item_legs", "Предмет — Ноги"}, {"item_feet", "Предмет — Обувь"},
            {"item_ring1", "Предмет — Кольцо"}, {"item_ring2", "Предмет — Второе кольцо"},
            {"item_staff", "Предмет — Посох"}, {"item_tome", "Предмет — Фолиант"},
            {"item_bag", "Предмет — Сумка"}, {"item_potion_hp", "Предмет — Зелье здоровья"},
            {"item_potion_mana", "Предмет — Зелье маны"}, {"item_scroll_power", "Предмет — Свиток силы"},
            {"item_scroll_armor", "Предмет — Свиток брони"}, {"item_fish_common", "Предмет — Обычная рыба"},
            {"item_fish_uncommon", "Предмет — Необычная рыба"}, {"item_fish_rare", "Предмет — Редкая рыба"},
            {"item_fish_epic", "Предмет — Эпическая рыба"}, {"item_fish_legendary", "Предмет — Легендарная рыба"},
            {"talent_icon_bone_armor", "Талант — Костяная броня"}, {"talent_icon_bone_nova_power", "Талант — Костяная волна"},
            {"talent_icon_bone_shield", "Талант — Костяной щит"}, {"talent_icon_crossbow_ranks", "Талант — Арбалетчики"},
            {"talent_icon_dark_crit", "Талант — Тёмный крит"}, {"talent_icon_dark_pact", "Талант — Тёмный договор"},
            {"talent_icon_frost_nova_skull", "Талант — Ледяная волна"}, {"talent_icon_heal_mastery", "Талант — Мастер лечения"},
            {"talent_icon_legion", "Талант — Легион"}, {"talent_icon_mage_ranks", "Талант — Маги"},
            {"talent_icon_mana_efficiency", "Талант — Эффективность маны"}, {"talent_icon_mana_well", "Талант — Колодец маны"},
            {"talent_icon_minion_ranks", "Талант — Воины"}, {"talent_icon_minion_vampirism", "Талант — Вампиризм"},
            {"talent_icon_skull_mastery", "Талант — Владение черепом"}, {"talent_icon_soul_harvest", "Талант — Сбор душ"},
            {"talent_icon_tank_ranks", "Талант — Танки"}, {"talent_icon_unholy_might", "Талант — Нечестивая сила"}
        };
        m_theme_entry_count = static_cast<int>(entries.size());
        m_theme_selected_index = clamp_i(m_theme_selected_index, 0, m_theme_entry_count - 1);
        const int list_x = body.UpperLeftCorner.X + 10;
        const int list_y = body.UpperLeftCorner.Y + 10;
        const int list_w = 218, row_h = 34, visible_rows = 9;
        m_theme_scroll_row = clamp_i(m_theme_scroll_row, 0, std::max(0, m_theme_entry_count - visible_rows));
        if (m_theme_selected_index < m_theme_scroll_row) m_theme_scroll_row = m_theme_selected_index;
        if (m_theme_selected_index >= m_theme_scroll_row + visible_rows) m_theme_scroll_row = m_theme_selected_index - visible_rows + 1;
        m_theme_list_rect = make_rect(list_x, list_y, list_w, visible_rows * row_h);
        draw_panel(m_theme_list_rect, color_f(0.025f, 0.04f, 0.07f, 0.98f), color_f(0.42f, 0.50f, 0.62f), 1);
        for (int row = 0; row < visible_rows; ++row) {
            const int idx = m_theme_scroll_row + row;
            if (idx >= m_theme_entry_count) break;
            const auto& entry = entries[static_cast<size_t>(idx)];
            const irr::core::recti rr(list_x + 3, list_y + row * row_h + 2, list_x + list_w - 3, list_y + (row + 1) * row_h - 1);
            const bool selected_row = idx == m_theme_selected_index;
            if (selected_row) draw_panel(rr, color_f(0.18f, 0.34f, 0.48f), color_f(0.22f, 0.74f, 0.97f), 1);
            draw_text(m_font_11, entry.label, make_rect(rr.UpperLeftCorner.X + 5, rr.UpperLeftCorner.Y, rr.getWidth() - 10, rr.getHeight()),
                      selected_row ? color_f(0.99f, 0.90f, 0.56f) : color_f(0.82f, 0.88f, 0.94f), false, true);
            m_click_zones.push_back(ClickZone{rr, [this, idx]() { m_theme_selected_index = idx; save_theme_settings(); }, nullptr, nullptr});
        }
        make_button(make_rect(list_x, list_y + visible_rows * row_h + 6, 104, 26), "Вверх", color_f(0.40f, 0.50f, 0.62f),
                    [this]() { m_theme_selected_index = clamp_i(m_theme_selected_index - 1, 0, m_theme_entry_count - 1); save_theme_settings(); }, m_font_11);
        make_button(make_rect(list_x + 112, list_y + visible_rows * row_h + 6, 104, 26), "Вниз", color_f(0.40f, 0.50f, 0.62f),
                    [this]() { m_theme_selected_index = clamp_i(m_theme_selected_index + 1, 0, m_theme_entry_count - 1); save_theme_settings(); }, m_font_11);
        make_button(make_rect(list_x, list_y + visible_rows * row_h + 38, 106, 26), "Ред. панелей", color_f(0.96f, 0.72f, 0.22f),
                    [this]() { m_modal = HudModal::None; m_edit_inventory = false; m_selected_block.clear(); m_layout_edit = true; }, m_font_11);
        make_button(make_rect(list_x + 110, list_y + visible_rows * row_h + 38, 110, 26), "Ред. окон", color_f(0.96f, 0.72f, 0.22f),
                    [this]() { m_modal = HudModal::Inventory; m_edit_inventory = true; m_edit_prefix = "inv"; m_selected_block.clear(); m_layout_edit = true; }, m_font_11);
        make_button(make_rect(list_x, list_y + visible_rows * row_h + 70, 106, 26), "Экспорт вида", color_f(0.24f, 0.80f, 0.50f),
                    [this]() { export_ui_setup(); }, m_font_11);
        make_button(make_rect(list_x + 110, list_y + visible_rows * row_h + 70, 110, 26), "Импорт вида", color_f(0.22f, 0.74f, 0.97f),
                    [this]() { import_ui_setup(); }, m_font_11);
        const ThemeEntry& selected = entries[static_cast<size_t>(m_theme_selected_index)];
        const int control_x = list_x + list_w + 14, control_w = body.LowerRightCorner.X - control_x - 10, by = body.UpperLeftCorner.Y;
        draw_text(m_font_14, selected.label, make_rect(control_x, by + 6, control_w, 24), color_f(0.96f, 0.86f, 0.48f));
        const auto custom_it = m_theme_files.find(selected.id);
        const std::string source_path = custom_it == m_theme_files.end() ? "Стандартный ресурс игры" : custom_it->second;
        draw_text(m_font_11, truncate_utf8_px(m_font_11, source_path, control_w), make_rect(control_x, by + 32, control_w, 20), color_f(0.72f, 0.82f, 0.92f));
        make_button(make_rect(control_x, by + 58, 150, 30), "Импортировать", color_f(0.22f, 0.74f, 0.97f),
                    [this, id = selected.id]() { import_theme_file(id); }, m_font_11);
        make_button(make_rect(control_x + 158, by + 58, 130, 30), "Экспортировать", color_f(0.24f, 0.80f, 0.56f),
                    [this, id = selected.id]() { export_theme_file(id); }, m_font_11);
        make_button(make_rect(control_x + 296, by + 58, 112, 30), "Сбросить", color_f(0.78f, 0.38f, 0.30f),
                    [this, id = selected.id]() {
                        auto it = m_theme_files.find(id);
                        if (it != m_theme_files.end()) {
                            std::error_code ec;
                            std::filesystem::remove(it->second, ec);
                            m_theme_files.erase(it);
                        }
                        invalidate_theme_texture(id);
                        save_theme_settings();
                        m_toast_text = "Возвращено стандартное оформление";
                        m_toast_timer = 2.4f;
                    }, m_font_11, custom_it == m_theme_files.end());
        const irr::core::recti preview_box = make_rect(control_x, by + 98, control_w, 200);
        draw_panel(preview_box, color_f(0.025f, 0.035f, 0.06f, 0.98f), color_f(0.42f, 0.50f, 0.62f), 1);
        irr::video::ITexture* preview = get_theme_preview_texture(selected.id);
        if (preview) {
            const irr::core::dimension2du psz = preview->getOriginalSize();
            const float fit = std::min(static_cast<float>(preview_box.getWidth() - 18) / static_cast<float>(std::max(1u, psz.Width)),
                                       static_cast<float>(preview_box.getHeight() - 18) / static_cast<float>(std::max(1u, psz.Height)));
            const int pw = std::max(1, static_cast<int>(psz.Width * fit));
            const int ph = std::max(1, static_cast<int>(psz.Height * fit));
            const int px = preview_box.UpperLeftCorner.X + (preview_box.getWidth() - pw) / 2;
            const int py = preview_box.UpperLeftCorner.Y + (preview_box.getHeight() - ph) / 2;
            draw_icon(preview, make_rect(px, py, pw, ph));
            char dim[64]; snprintf(dim, sizeof(dim), "%u × %u", psz.Width, psz.Height);
            draw_text(m_font_11, dim, make_rect(control_x + 8, by + 278, 130, 18), color_f(0.72f, 0.82f, 0.92f));
        } else draw_text(m_font_11, "Предпросмотр недоступен", preview_box, color_f(0.72f, 0.82f, 0.92f), true, true);
        if (selected.id == "world_map") {
            draw_text(m_font_11, "Разрешение генерируемой карты:", make_rect(control_x, by + 304, 220, 20), color_f(0.90f, 0.92f, 0.96f));
            const int resolutions[4] = {512, 1024, 2048, 4096};
            for (int i = 0; i < 4; ++i) {
                const int value = resolutions[i];
                make_button(make_rect(control_x + i * 96, by + 326, 90, 26), std::to_string(value) + " px",
                    m_world_map_resolution == value ? color_f(0.22f, 0.74f, 0.97f) : color_f(0.36f, 0.42f, 0.50f),
                    [this, value]() {
                        if (m_world_map_resolution != value || !m_world_atlas_hi.pending_pixels.empty()) {
                            rebuild_world_map_atlas(value);
                            save_theme_settings();
                            m_toast_text = "Генерация карты " + std::to_string(value) + "×" + std::to_string(value) + "...";
                            m_toast_timer = 2.4f;
                        }
                    }, m_font_11);
            }
            draw_text(m_font_11, "Максимальное приближение:", make_rect(control_x, by + 358, 220, 20), color_f(0.90f, 0.92f, 0.96f));
            const int zoom_limits[4] = {12, 24, 48, 64};
            for (int i = 0; i < 4; ++i) {
                const int value = zoom_limits[i];
                make_button(make_rect(control_x + i * 96, by + 380, 90, 26), std::to_string(value) + "×",
                    std::fabs(m_world_map_zoom_max - static_cast<float>(value)) < 0.1f ? color_f(0.22f, 0.74f, 0.97f) : color_f(0.36f, 0.42f, 0.50f),
                    [this, value]() {
                        m_world_map_zoom_max = static_cast<float>(value);
                        m_world_map_zoom = clampf(m_world_map_zoom, 0.55f, m_world_map_zoom_max);
                        save_theme_settings();
                    }, m_font_11);
            }
            if (!m_world_atlas_hi.pending_pixels.empty() && m_world_atlas_hi.next_size > 0) {
                const int pct = clampi((m_world_atlas_hi.row * 100) / m_world_atlas_hi.next_size, 0, 99);
                draw_text(m_font_11,
                          "Генерация карты " + std::to_string(m_world_atlas_hi.next_size) + "×" + std::to_string(m_world_atlas_hi.next_size) + ": " + std::to_string(pct) + "% (игра остаётся отзывчивой)",
                          make_rect(control_x, by + 408, control_w, 18), color_f(0.36f, 0.90f, 0.72f));
            } else {
                draw_text(m_font_11, "4096 px строится постепенно без зависания; 512 px экономит память.",
                          make_rect(control_x, by + 408, control_w, 18), color_f(0.70f, 0.78f, 0.88f));
            }
        } else {
            draw_text(m_font_11, "PNG, JPG и BMP. После импорта изображение сразу применяется и сохраняется в user_theme.",
                      make_rect(control_x, by + 310, control_w, 34), color_f(0.70f, 0.78f, 0.88f));
        }
    } else {
        const int bx = body.UpperLeftCorner.X + 12;
        const int by = body.UpperLeftCorner.Y;
        draw_text(m_font_18, "Администрирование баланса", make_rect(bx + 4, by + 10, 560, 28), color_f(0.96f, 0.82f, 0.42f));
        const int current_xp_mult = m_world->get_xp_multiplier();
        draw_text(m_font_14, "Опыт: x" + std::to_string(current_xp_mult),
                  make_rect(bx + 4, by + 48, 220, 24), color_f(0.30f, 0.90f, 0.72f));
        draw_text(m_font_11, "Множитель опыта: x1–x100", make_rect(bx + 4, by + 82, 210, 20), color_f(0.88f, 0.90f, 0.96f));
        m_xp_slider_rect = make_rect(bx + 220, by + 85, 390, 14);
        draw_slider(m_xp_slider_rect, static_cast<float>(current_xp_mult - 1) / 99.0f, color_f(0.22f, 0.74f, 0.97f));
        draw_text(m_font_11, "x" + std::to_string(current_xp_mult),
                  make_rect(bx + 624, by + 80, 72, 22), color_f(0.32f, 0.90f, 0.72f), true, true);
        draw_text(m_font_11, "Боевые параметры (перетащите ползунок; диапазон 25–300%):",
                  make_rect(bx + 4, by + 142, 640, 18), color_f(0.95f, 0.82f, 0.46f));
        const float ability = m_world->get_admin_ability_damage();
        const float enemy_dmg = m_world->get_admin_enemy_damage();
        const float enemy_hp = m_world->get_admin_enemy_hp();
        const float player_hp = m_world->get_admin_player_hp();
        const float minion_hp = m_world->get_admin_minion_hp();
        const float minion_dmg = m_world->get_admin_minion_damage();
        const char* labels[6] = {"Урон способностей некроманта", "Урон всех мобов", "Здоровье всех мобов",
                                 "Здоровье некроманта", "Здоровье миньонов", "Урон миньонов"};
        const float values[6] = {ability, enemy_dmg, enemy_hp, player_hp, minion_hp, minion_dmg};
        for (int i = 0; i < 6; ++i) {
            const int y = by + 168 + i * 36;
            draw_text(m_font_11, labels[i], make_rect(bx + 4, y + 3, 250, 22), color_f(0.86f, 0.90f, 0.96f));
            m_admin_slider_rects[static_cast<size_t>(i)] = make_rect(bx + 260, y + 6, 350, 14);
            const float fraction = (values[i] - 0.25f) / 2.75f;
            draw_slider(m_admin_slider_rects[static_cast<size_t>(i)], fraction, color_f(0.22f, 0.74f, 0.97f));
            draw_text(m_font_11, std::to_string(static_cast<int>(std::lround(values[i] * 100.0f))) + "%",
                      make_rect(bx + 624, y + 2, 72, 22), color_f(0.32f, 0.90f, 0.72f), true, true);
        }
        const bool god = m_world->is_god_mode();
        make_button(make_rect(bx + 4, by + 382, 250, 30), god ? "[V] Режим Бога: ВКЛ" : "[ ] Режим Бога: ВЫКЛ",
                    god ? color_f(0.24f, 0.82f, 0.48f) : color_f(0.40f, 0.48f, 0.60f),
                    [this]() { m_world->set_god_mode(!m_world->is_god_mode()); }, m_font_11);
        draw_text(m_font_11, "Скорость полёта:", make_rect(bx + 266, by + 386, 128, 22), color_f(0.88f, 0.90f, 0.96f));
        make_button(make_rect(bx + 396, by + 382, 38, 30), "−", color_f(0.36f, 0.42f, 0.50f),
                    [this]() { m_world->set_fly_speed(m_world->get_fly_speed() - 0.5f); }, m_font_14);
        char fbuf[24];
        snprintf(fbuf, sizeof(fbuf), "x%.1f", m_world->get_fly_speed());
        const irr::core::recti fbox = make_rect(bx + 438, by + 382, 64, 30);
        draw_panel(fbox, color_f(0.04f, 0.06f, 0.10f, 0.96f), color_f(0.32f, 0.62f, 0.74f), 1, true);
        draw_text(m_font_14, fbuf, fbox, color_f(0.32f, 0.90f, 0.72f), true, true);
        make_button(make_rect(bx + 506, by + 382, 38, 30), "+", color_f(0.36f, 0.42f, 0.50f),
                    [this]() { m_world->set_fly_speed(m_world->get_fly_speed() + 0.5f); }, m_font_14);
        draw_text(m_font_11, "Полёт + неуязвимость · Space — вверх · Ctrl — вниз",
                  make_rect(bx + 4, by + 416, 600, 18), color_f(0.72f, 0.82f, 0.92f));
    }
}

void GameHUD::render_tooltip(int sw, int sh) {
    if (!m_tooltip.visible) return;
    const auto stats_lines = split_lines(m_tooltip.stats);
    const auto cmp_lines = m_tooltip.compare.empty() ? std::vector<std::string>{} : split_lines(m_tooltip.compare);
    const auto hint_lines = m_tooltip.hint.empty() ? std::vector<std::string>{} : split_lines(m_tooltip.hint);

    const int tw = 310;
    const int th = 58 + static_cast<int>(stats_lines.size()) * 17
                 + (cmp_lines.empty() ? 0 : 12 + static_cast<int>(cmp_lines.size()) * 16)
                 + (hint_lines.empty() ? 0 : 8 + static_cast<int>(hint_lines.size()) * 15);
    int tx = m_mouse_x + 18;
    int ty = m_mouse_y + 18;
    if (tx + tw > sw - 10) tx = std::max(10, m_mouse_x - tw - 14);
    if (ty + th > sh - 10) ty = std::max(10, sh - th - 10);

    const irr::core::recti tr(tx, ty, tx + tw, ty + th);
    draw_panel(tr, color_f(0.03f, 0.05f, 0.09f, 0.90f), m_tooltip.border_col, 1);

    int y = ty + 8;
    draw_text(m_font_14, m_tooltip.title, make_rect(tx + 10, y, tw - 20, 20), m_tooltip.title_col);
    y += 22;
    draw_text(m_font_11, m_tooltip.sub, make_rect(tx + 10, y, tw - 20, 16), color_f(0.72f, 0.78f, 0.86f));
    y += 20;
    for (const auto& sl : stats_lines) {
        draw_text(m_font_11, sl, make_rect(tx + 10, y, tw - 20, 16), color_f(0.94f, 0.96f, 0.99f));
        y += 17;
    }
    if (!cmp_lines.empty()) {
        m_canvas.draw2DRectangle(color_f(0.36f, 0.42f, 0.52f, 0.55f), make_rect(tx + 10, y + 3, tw - 20, 1));
        y += 8;
        for (const auto& cl : cmp_lines) {
            draw_text(m_font_11, cl, make_rect(tx + 10, y, tw - 20, 15), m_tooltip.compare_col);
            y += 16;
        }
    }
    if (!hint_lines.empty()) {
        y += 4;
        for (const auto& hl : hint_lines) {
            draw_text(m_font_11, hl, make_rect(tx + 10, y, tw - 20, 15), color_f(0.95f, 0.82f, 0.40f));
            y += 15;
        }
    }
}

void GameHUD::render_drag_preview() {
    if (!m_drag_active) return;
    std::string ab_id;
    if (!m_drag_ability.empty()) {
        ab_id = m_drag_ability;
    } else if (m_drag_slot >= 0 && m_drag_slot < ACTION_BAR_SLOTS) {
        ab_id = m_slot_abilities[static_cast<size_t>(m_drag_slot)];
    }
    if (ab_id.empty()) return;
    const auto& defs = action_defs();
    if (!defs.count(ab_id)) return;
    const ActionAbilityDef& def = defs.at(ab_id);
    const irr::core::recti dr(m_mouse_x - 24, m_mouse_y - 24, m_mouse_x + 24, m_mouse_y + 24);
    draw_panel(dr, color_f(0.08f, 0.11f, 0.18f, 0.90f), color_f(0.86f, 0.68f, 0.28f), 2);
    draw_icon(get_ability_icon(ab_id, def.color), make_rect(m_mouse_x - 20, m_mouse_y - 20, 40, 40));
}

void GameHUD::set_item_tooltip(const Item& item, const std::string& source_kind) {
    m_tooltip = TooltipData{};
    m_tooltip.visible = true;
    m_tooltip.border_col = LootSystem::get_rarity_color(item.rarity);
    m_tooltip.title_col = m_tooltip.border_col;
    m_tooltip.title = item.name;
    char sub[128];
    snprintf(sub, sizeof(sub), "%s · %s · Ур. %d · Цена: %d зол.",
                  LootSystem::get_rarity_label(item.rarity).c_str(),
                  LootSystem::get_slot_label(item.slot).c_str(),
                  item.item_level, item.gold_value);
    m_tooltip.sub = sub;
    m_tooltip.stats = LootSystem::format_item_stats(item);

    if (source_kind == "inv") {
        if (item.kind == "consumable") m_tooltip.hint = "ПКМ — использовать";
        else if (item.kind == "fish") m_tooltip.hint = "Улов · Продайте Интенданту Моргрейну [P]";
        else m_tooltip.hint = "ПКМ — надеть · ЛКМ — выбрать";
    } else if (source_kind == "shop") {
        char shb[64];
        snprintf(shb, sizeof(shb), "Товар лавки · Цена покупки: %d зол.", item.buy_price);
        m_tooltip.hint = shb;
    } else {
        m_tooltip.hint = "ПКМ — снять в сумку";
    }

    if ((source_kind == "inv" || source_kind == "shop") && item.kind == "equipment") {
        const auto& eq = m_world->get_equipped_gear();
        auto eq_it = eq.find(item.slot);
        const Item* cur_eq = (eq_it != eq.end() && eq_it->second.valid) ? &eq_it->second : nullptr;
        std::ostringstream os;
        if (cur_eq) os << "При замене (" << cur_eq->name << "):\n";
        else os << "Слот пуст — при надевании:\n";

        auto diff_line = [&](int nv, int ov, const char* lbl) {
            const int d = nv - ov;
            if (d > 0) os << "  +" << d << " " << lbl << "\n";
            else if (d < 0) os << "  " << d << " " << lbl << "\n";
        };
        const ItemStats& ns = item.stats;
        const ItemStats es = cur_eq ? cur_eq->stats : ItemStats{};
        diff_line(ns.intellect, es.intellect, "Интеллект");
        diff_line(ns.stamina, es.stamina, "Выносливость");
        diff_line(ns.spell_power, es.spell_power, "Сила магии");
        diff_line(ns.attack_damage, es.attack_damage, "Урон посоха");
        diff_line(ns.armor, es.armor, "Броня");
        diff_line(ns.max_minions, es.max_minions, "Макс. миньонов");
        diff_line(ns.max_tanks, es.max_tanks, "Макс. танков");
        diff_line(ns.max_crossbow, es.max_crossbow, "Макс. арбалетчиков");
        diff_line(ns.max_mages, es.max_mages, "Макс. магов");
        diff_line(ns.max_cavalry, es.max_cavalry, "Макс. всадников");

        const float d_sc = LootSystem::get_item_score(item) - (cur_eq ? LootSystem::get_item_score(*cur_eq) : 0.0f);
        m_tooltip.compare = os.str();
        if (!m_tooltip.compare.empty() && m_tooltip.compare.back() == '\n') m_tooltip.compare.pop_back();
        m_tooltip.compare_col = (d_sc > 0.5f) ? color_f(0.32f, 0.94f, 0.56f)
                                              : ((d_sc < -0.5f) ? color_f(0.96f, 0.42f, 0.42f) : color_f(0.76f, 0.82f, 0.90f));
    }
}

void GameHUD::set_talent_tooltip(const TalentDef& td, int cur_rank, bool can_learn, const std::unordered_map<std::string, TalentDef>& by_id) {
    m_tooltip = TooltipData{};
    m_tooltip.visible = true;
    m_tooltip.border_col = (cur_rank >= td.max_rank) ? color_f(0.98f, 0.78f, 0.22f)
                                                     : (can_learn ? color_f(0.22f, 0.92f, 0.50f) : color_f(0.45f, 0.55f, 0.68f));
    m_tooltip.title_col = color_f(0.99f, 0.98f, 0.94f);

    char tbuf[128], sbuf[96];
    snprintf(tbuf, sizeof(tbuf), "%s - Ранг %d/%d", td.name.c_str(), cur_rank, td.max_rank);
    snprintf(sbuf, sizeof(sbuf), "Талант · Треб. уровень: %d", td.min_level);
    m_tooltip.title = tbuf;
    m_tooltip.sub = sbuf;
    m_tooltip.stats = td.desc;
    if (cur_rank > 0 && !td.per_rank.empty()) {
        m_tooltip.stats += "\nТекущий бонус: " + td.per_rank;
    }

    if (cur_rank >= td.max_rank) {
        m_tooltip.compare = "Следующий ранг: Максимальный ранг достигнут.";
        m_tooltip.compare_col = color_f(0.98f, 0.82f, 0.36f);
    } else if (!td.per_rank.empty()) {
        char cb[192];
        snprintf(cb, sizeof(cb), "Следующий ранг (%d/%d):\n%s", cur_rank + 1, td.max_rank, td.per_rank.c_str());
        m_tooltip.compare = cb;
        m_tooltip.compare_col = color_f(0.32f, 0.94f, 0.56f);
    }

    if (!td.req_id.empty() && by_id.count(td.req_id)) {
        char rq[96];
        snprintf(rq, sizeof(rq), "Требуется: %s (%d ранг)\n", by_id.at(td.req_id).name.c_str(), td.req_rank);
        m_tooltip.hint += rq;
    }
    if (cur_rank >= td.max_rank) m_tooltip.hint += "Изучен максимальный ранг";
    else if (can_learn) m_tooltip.hint += "ЛКМ — изучить талант (+1 ранг)";
    else m_tooltip.hint += "Недоступно для изучения";
}

void GameHUD::set_ability_tooltip(const ActionAbilityDef& def) {
    m_tooltip = TooltipData{};
    m_tooltip.visible = true;
    m_tooltip.border_col = def.color;
    m_tooltip.title_col = lighten_col(def.color, 0.25f);
    m_tooltip.title = def.full_name;
    m_tooltip.sub = (def.cost != "0") ? ("Стоимость: " + def.cost + " маны") : "Без затрат маны";
    if (!def.cd_key.empty()) {
        const float cooldown = m_world ? m_world->get_ability_max_cooldown(def.cd_key) : 0.0f;
        if (cooldown > 0.0f) m_tooltip.sub += " · Перезарядка: " + std::to_string(static_cast<int>(std::lround(cooldown))) + " сек.";
    }
    const std::vector<int> ability_line_widths(20, 290);
    const auto ability_lines = wrap_utf8_lines(m_font_11, def.desc, ability_line_widths);
    for (const std::string& line : ability_lines) {
        if (!m_tooltip.stats.empty()) m_tooltip.stats += "\n";
        m_tooltip.stats += line;
    }
    m_tooltip.hint = "Перетащите иконку мышкой для перестановки слотов.";
}

void GameHUD::toggle_modal(HudModal target) {
    if (target == HudModal::QuestLog && (!m_world || m_world->get_active_quests().empty())) return;
    release_mouse_look();
    m_rebinding_action.clear();
    m_drag_ability.clear();
    m_drag_slot = -1;
    m_drag_active = false;
    m_modal = (m_modal == target) ? HudModal::None : target;
}

void GameHUD::release_mouse_look() {
    if (m_world) {
        if (m_world->is_mouse_look()) m_world->set_mouse_look(false);
        if (m_world->is_orbit_look()) m_world->set_orbit_look(false);
    }
    m_left_drag_look = false;
    m_left_drag_pending = false;
    m_ignore_next_warp = false;
    if (m_device) {
        if (irr::gui::ICursorControl* cc = m_device->getCursorControl()) {
            cc->setVisible(true);
        }
    }
}

void GameHUD::start_mouse_look() {
    if (!m_world || is_ui_blocking_world()) return;
    m_world->set_mouse_look(true);
    if (m_device) {
        if (irr::gui::ICursorControl* cc = m_device->getCursorControl()) {
            cc->setVisible(false);
        }
    }
#ifdef _WIN32
    HWND hwnd = nullptr;
    if (m_driver) {
        const auto& exposed = m_driver->getExposedVideoData();
        hwnd = reinterpret_cast<HWND>(
            m_driver->getDriverType() == irr::video::EDT_OPENGL ? exposed.OpenGLWin32.HWnd : exposed.D3D9.HWnd);
    }
    if (hwnd) {
        RECT rc{};
        GetClientRect(hwnd, &rc);
        m_warp_x = std::max(1, static_cast<int>(rc.right - rc.left)) / 2;
        m_warp_y = std::max(1, static_cast<int>(rc.bottom - rc.top)) / 2;
        POINT pt{m_warp_x, m_warp_y};
        ClientToScreen(hwnd, &pt);
        m_warp_screen_x = pt.x;
        m_warp_screen_y = pt.y;
        m_last_mouse_x = m_warp_x;
        m_last_mouse_y = m_warp_y;
        m_ignore_next_warp = true;
        SetCursorPos(m_warp_screen_x, m_warp_screen_y);
        return;
    }
#endif
    const irr::core::dimension2du ssz = m_driver ? m_driver->getScreenSize() : irr::core::dimension2du(1280, 720);
    m_warp_x = static_cast<int>(ssz.Width / 2);
    m_warp_y = static_cast<int>(ssz.Height / 2);
    m_last_mouse_x = m_warp_x;
    m_last_mouse_y = m_warp_y;
    if (m_device && m_device->getCursorControl()) {
        m_ignore_next_warp = true;
        m_device->getCursorControl()->setPosition(m_warp_x, m_warp_y);
    }
}

void GameHUD::start_orbit_look() {
    if (!m_world || is_ui_blocking_world()) return;
    m_world->set_orbit_look(true);
    if (m_device) {
        if (irr::gui::ICursorControl* cc = m_device->getCursorControl()) {
            cc->setVisible(false);
        }
    }
#ifdef _WIN32
    HWND hwnd = nullptr;
    if (m_driver) {
        const auto& exposed = m_driver->getExposedVideoData();
        hwnd = reinterpret_cast<HWND>(
            m_driver->getDriverType() == irr::video::EDT_OPENGL ? exposed.OpenGLWin32.HWnd : exposed.D3D9.HWnd);
    }
    if (hwnd) {
        RECT rc{};
        GetClientRect(hwnd, &rc);
        m_warp_x = std::max(1, static_cast<int>(rc.right - rc.left)) / 2;
        m_warp_y = std::max(1, static_cast<int>(rc.bottom - rc.top)) / 2;
        POINT pt{m_warp_x, m_warp_y};
        ClientToScreen(hwnd, &pt);
        m_warp_screen_x = pt.x;
        m_warp_screen_y = pt.y;
        m_last_mouse_x = m_warp_x;
        m_last_mouse_y = m_warp_y;
        m_ignore_next_warp = true;
        SetCursorPos(m_warp_screen_x, m_warp_screen_y);
        return;
    }
#endif
    const irr::core::dimension2du ssz = m_driver ? m_driver->getScreenSize() : irr::core::dimension2du(1280, 720);
    m_warp_x = static_cast<int>(ssz.Width / 2);
    m_warp_y = static_cast<int>(ssz.Height / 2);
    m_last_mouse_x = m_warp_x;
    m_last_mouse_y = m_warp_y;
    if (m_device && m_device->getCursorControl()) {
        m_ignore_next_warp = true;
        m_device->getCursorControl()->setPosition(m_warp_x, m_warp_y);
    }
}

bool GameHUD::OnEvent(const irr::SEvent& event) {
    if (event.EventType == irr::EET_KEY_INPUT_EVENT) {
        const irr::EKEY_CODE kc = event.KeyInput.Key;
        const bool down = event.KeyInput.PressedDown;
        if (m_layout_edit && m_text_editing) {
            // The keys are typed into the caption and must not move the hero.
            if (kc < irr::KEY_KEY_CODES_COUNT) m_key_down[kc] = false;
            if (down) type_caption(event);
            return true;
        }
        const bool was_down = (kc < irr::KEY_KEY_CODES_COUNT) ? m_key_down[kc] : false;
        if (kc < irr::KEY_KEY_CODES_COUNT) {
            m_key_down[kc] = down;
        }
        m_shift_down = event.KeyInput.Shift;
        m_key_repeat = was_down;
        // In the layout editor a held arrow keeps moving the element.
        if (down && (!was_down || m_layout_edit)) {
            return handle_key_press(kc);
        }
        return false;
    }

    if (event.EventType == irr::EET_MOUSE_INPUT_EVENT) {
        const auto& m = event.MouseInput;
        if (m.Event == irr::EMIE_MOUSE_MOVED) {
            handle_mouse_move(m.X, m.Y);
        } else if (m.Event == irr::EMIE_LMOUSE_PRESSED_DOWN) {
            m_lmb_down = true;
            return handle_mouse_press(m.X, m.Y, false);
        } else if (m.Event == irr::EMIE_LMOUSE_LEFT_UP) {
            m_lmb_down = false;
            return handle_mouse_release(m.X, m.Y, false);
        } else if (m.Event == irr::EMIE_RMOUSE_PRESSED_DOWN) {
            m_rmb_down = true;
            return handle_mouse_press(m.X, m.Y, true);
        } else if (m.Event == irr::EMIE_RMOUSE_LEFT_UP) {
            m_rmb_down = false;
            return handle_mouse_release(m.X, m.Y, true);
        } else if (m.Event == irr::EMIE_MOUSE_WHEEL) {
            if (m_modal == HudModal::WorldMap && pt_in_rect(m_mouse_x, m_mouse_y, m_world_map_rect)) {
                m_world_map_zoom = clampf(m_world_map_zoom * (m.Wheel > 0.0f ? 1.18f : (1.0f / 1.18f)), 0.55f, m_world_map_zoom_max);
                save_theme_settings();
            } else if (m_modal == HudModal::Inventory && pt_in_rect(m_mouse_x, m_mouse_y, m_inv_scroll_rect)) {
                m_inv_scroll_row = std::max(0, m_inv_scroll_row + (m.Wheel < 0.0f ? 1 : -1));
            } else if (m_modal == HudModal::Shop && pt_in_rect(m_mouse_x, m_mouse_y, m_shop_scroll_rect)) {
                m_shop_scroll_row = std::max(0, m_shop_scroll_row + (m.Wheel < 0.0f ? 1 : -1));
            } else if (m_modal == HudModal::Spellbook && pt_in_rect(m_mouse_x, m_mouse_y, m_spellbook_scroll_rect)) {
                m_spellbook_scroll_row = std::max(0, m_spellbook_scroll_row + (m.Wheel < 0.0f ? 1 : -1));
            } else if (m_modal == HudModal::QuestLog && pt_in_rect(m_mouse_x, m_mouse_y, m_quest_list_rect)) {
                const auto& quests = m_world->get_active_quests();
                if (!quests.empty()) {
                    m_quest_log_index = clamp_i(m_quest_log_index + (m.Wheel < 0.0f ? 1 : -1),
                                                 0, static_cast<int>(quests.size()) - 1);
                    const int visible_rows = std::max(1, (m_quest_list_rect.getHeight() - 126) / 54);
                    m_quest_list_scroll_row = clamp_i(m_quest_log_index - visible_rows + 1,
                                                      0, std::max(0, static_cast<int>(quests.size()) - visible_rows));
                    if (m_quest_log_index < m_quest_list_scroll_row)
                        m_quest_list_scroll_row = m_quest_log_index;
                }
            } else if (m_modal == HudModal::Settings && m_settings_tab == 7 && pt_in_rect(m_mouse_x, m_mouse_y, m_theme_list_rect)) {
                m_theme_scroll_row = clamp_i(m_theme_scroll_row + (m.Wheel < 0.0f ? 1 : -1),
                                             0, std::max(0, m_theme_entry_count - 9));
            } else if (m_modal == HudModal::Settings && m_settings_tab == 3 && m_model_settings_subtab == 1 &&
                       pt_in_rect(m_mouse_x, m_mouse_y, m_model_animation_dropdown_rect)) {
                m_model_animation_dropdown_scroll_row = clamp_i(m_model_animation_dropdown_scroll_row + (m.Wheel < 0.0f ? 1 : -1),
                                                                 0, std::max(0, m_model_animation_dropdown_option_count - 8));
            } else if (m_modal == HudModal::Settings && m_settings_tab == 3 && m_model_settings_subtab == 1 &&
                       pt_in_rect(m_mouse_x, m_mouse_y, m_model_animation_actions_rect)) {
                m_model_animation_actions_scroll_row = clamp_i(
                    m_model_animation_actions_scroll_row + (m.Wheel < 0.0f ? 1 : -1),
                    0, std::max(0, m_model_animation_actions_count - std::max(1, m_model_animation_actions_visible)));
                m_model_animation_dropdown_action.clear();
            } else if (m_modal == HudModal::Settings && m_settings_tab == 3 && pt_in_rect(m_mouse_x, m_mouse_y, m_model_list_rect)) {
                const int count = std::max(1, m_model_entry_count);
                m_model_scroll_row = clamp_i(m_model_scroll_row + (m.Wheel < 0.0f ? 1 : -1), 0, std::max(0, count - 10));
                const int next_idx = clamp_i(m_model_setting_index + (m.Wheel < 0.0f ? 1 : -1), 0, count - 1);
                if (next_idx != m_model_setting_index) m_model_animation_actions_scroll_row = 0;
                m_model_setting_index = next_idx;
            } else if (m_modal == HudModal::Settings && m_settings_tab == 1 && pt_in_rect(m_mouse_x, m_mouse_y, m_sfx_list_rect)) {
                const int max_scroll = std::max(0, m_sfx_filtered_count - 10);
                m_sfx_scroll_row = clamp_i(m_sfx_scroll_row + (m.Wheel < 0.0f ? 2 : -2), 0, max_scroll);
            } else if (m_modal == HudModal::Settings && m_settings_tab == 6 && pt_in_rect(m_mouse_x, m_mouse_y, m_admin_sound_list_rect)) {
                m_admin_sound_scroll_row = std::max(0, m_admin_sound_scroll_row + (m.Wheel < 0.0f ? 1 : -1));
                m_admin_sound_index = clamp_i(m_admin_sound_scroll_row, 0, 61);
            } else if (m_world && !is_ui_blocking_world()) {
                bool over_ui = false;
                for (const auto& br : m_blocking_rects) {
                    if (pt_in_rect(m_mouse_x, m_mouse_y, br)) { over_ui = true; break; }
                }
                if (!over_ui) m_world->on_mouse_wheel(m.Wheel);
            }
            return true;
        }
    }
    return false;
}

void GameHUD::handle_mouse_move(int x, int y) {
    if (m_layout_edit) {
        m_mouse_x = x;
        m_mouse_y = y;
        drag_layout_editor(x, y);
        return;
    }
    m_mouse_x = x;
    m_mouse_y = y;

    if (m_left_drag_pending && m_lmb_down && !m_left_drag_look &&
        std::hypot(static_cast<float>(x - m_left_press_x), static_cast<float>(y - m_left_press_y)) >= 5.0f) {
        m_left_drag_pending = false;
        m_left_drag_look = true;
        start_orbit_look();
    }

    if (m_world && (m_world->is_mouse_look() || m_world->is_orbit_look())) {
#ifdef _WIN32
        POINT pt{};
        if (GetCursorPos(&pt)) {
            if (m_ignore_next_warp &&
                std::abs(pt.x - m_warp_screen_x) <= 1 &&
                std::abs(pt.y - m_warp_screen_y) <= 1) {
                m_ignore_next_warp = false;
                m_last_mouse_x = m_warp_x;
                m_last_mouse_y = m_warp_y;
                return;
            }
            const int dx = pt.x - m_warp_screen_x;
            const int dy = pt.y - m_warp_screen_y;
            if (dx == 0 && dy == 0) {
                m_ignore_next_warp = false;
                return;
            }
            m_world->on_mouse_delta(static_cast<float>(dx), static_cast<float>(dy));
            m_last_mouse_x = m_warp_x;
            m_last_mouse_y = m_warp_y;
            m_ignore_next_warp = true;
            SetCursorPos(m_warp_screen_x, m_warp_screen_y);
            return;
        }
#endif
        if (m_ignore_next_warp && x == m_warp_x && y == m_warp_y) {
            m_ignore_next_warp = false;
            m_last_mouse_x = x;
            m_last_mouse_y = y;
            return;
        }
        const float dx = static_cast<float>(x - m_last_mouse_x);
        const float dy = static_cast<float>(y - m_last_mouse_y);
        m_world->on_mouse_delta(dx, dy);
        m_last_mouse_x = m_warp_x;
        m_last_mouse_y = m_warp_y;
        if (m_device && m_device->getCursorControl()) {
            m_ignore_next_warp = true;
            m_device->getCursorControl()->setPosition(m_warp_x, m_warp_y);
        }
        return;
    }

    if (m_lmb_down && m_modal == HudModal::WorldMap && m_world_map_dragging) {
        m_world_map_pan.X += static_cast<float>(x - m_world_map_drag_last.X);
        m_world_map_pan.Y += static_cast<float>(y - m_world_map_drag_last.Y);
        m_world_map_drag_last.set(x, y);
    }
    if (m_lmb_down && m_paperdoll_dragging) {
        m_paperdoll_spin_deg -= static_cast<float>(x - m_last_mouse_x) * 0.85f;
    }
    if (m_lmb_down && m_drag_minion_command_slot >= 0 && !m_drag_minion_command_active) {
        if (std::hypot(static_cast<float>(x - m_minion_command_drag_start_x),
                       static_cast<float>(y - m_minion_command_drag_start_y)) > 6.0f) {
            m_drag_minion_command_active = true;
        }
    }
    if (m_lmb_down && (m_drag_slot >= 0 || !m_drag_ability.empty()) && !m_drag_active) {
        if (std::hypot(static_cast<float>(x - m_drag_start_x), static_cast<float>(y - m_drag_start_y)) > 6.0f) {
            m_drag_active = true;
        }
    }
    if (m_lmb_down && m_modal == HudModal::Settings) {
        if (m_dragging_dist_slider && m_dist_slider_rect.getWidth() > 0) {
            const float f = clampf(static_cast<float>(x - m_dist_slider_rect.UpperLeftCorner.X) / static_cast<float>(m_dist_slider_rect.getWidth()), 0.0f, 1.0f);
            m_render_dist = std::round(lerpf(24.0f, 100.0f, f) / 2.0f) * 2.0f;
            m_world->apply_graphics_settings(m_render_dist, m_shadows_on, m_fps_limit);
        } else if (m_dragging_music_slider && m_music_slider_rect.getWidth() > 0) {
            m_music_vol = clampf(static_cast<float>(x - m_music_slider_rect.UpperLeftCorner.X) / static_cast<float>(m_music_slider_rect.getWidth()), 0.0f, 1.0f);
            if (m_audio) m_audio->set_music_volume(m_music_vol);
        } else if (m_dragging_sfx_slider && m_sfx_slider_rect.getWidth() > 0) {
            m_sfx_vol = clampf(static_cast<float>(x - m_sfx_slider_rect.UpperLeftCorner.X) / static_cast<float>(m_sfx_slider_rect.getWidth()), 0.0f, 1.0f);
            if (m_audio) m_audio->set_sfx_volume(m_sfx_vol);
        } else if (m_dragging_sfx_item_slider && m_sfx_item_slider_rect.getWidth() > 0) {
            const float f = clampf(static_cast<float>(x - m_sfx_item_slider_rect.UpperLeftCorner.X) / static_cast<float>(m_sfx_item_slider_rect.getWidth()), 0.0f, 1.0f);
            const float v = std::round((f * 1.5f) * 20.0f) / 20.0f; // шаг 5%
            if (m_audio) m_audio->set_sfx_item_volume(m_sfx_selected_index, v, false);
        } else if (m_dragging_xp_slider && m_xp_slider_rect.getWidth() > 0) {
            const float f = clampf(static_cast<float>(x - m_xp_slider_rect.UpperLeftCorner.X) /
                                   static_cast<float>(m_xp_slider_rect.getWidth()), 0.0f, 1.0f);
            m_world->set_xp_multiplier(1 + static_cast<int>(std::lround(f * 99.0f)));
        } else if (m_dragging_admin_slider >= 0 && m_dragging_admin_slider < 6) {
            const auto& slider = m_admin_slider_rects[static_cast<size_t>(m_dragging_admin_slider)];
            if (slider.getWidth() > 0) {
                const float f = clampf(static_cast<float>(x - slider.UpperLeftCorner.X) / static_cast<float>(slider.getWidth()), 0.0f, 1.0f);
                const float value = std::round((0.25f + f * 2.75f) * 100.0f) / 100.0f;
                const float a = m_world->get_admin_ability_damage();
                const float ed = m_world->get_admin_enemy_damage();
                const float eh = m_world->get_admin_enemy_hp();
                const float ph = m_world->get_admin_player_hp();
                const float mh = m_world->get_admin_minion_hp();
                const float md = m_world->get_admin_minion_damage();
                float next[6] = {a, ed, eh, ph, mh, md};
                next[m_dragging_admin_slider] = value;
                m_world->set_admin_balance(next[0], next[1], next[2], next[3], next[4], next[5]);
            }
        }
    }

    m_last_mouse_x = x;
    m_last_mouse_y = y;

    // Hover tooltips
    for (auto it = m_click_zones.rbegin(); it != m_click_zones.rend(); ++it) {
        if (pt_in_rect(x, y, it->rect) && it->on_hover) {
            it->on_hover();
            break;
        }
    }
}

bool GameHUD::handle_mouse_press(int x, int y, bool is_rmb) {
    if (m_layout_edit) {
        if (!is_rmb) press_layout_editor(x, y);
        return true;
    }
    m_mouse_x = x;
    m_mouse_y = y;
    m_last_mouse_x = x;
    m_last_mouse_y = y;

    if (!is_rmb) {
        if (m_modal == HudModal::WorldMap && pt_in_rect(x, y, m_world_map_rect)) {
            m_world_map_dragging = true;
            m_world_map_drag_last.set(x, y);
            return true;
        }
        if (m_modal == HudModal::Inventory && pt_in_rect(x, y, m_paperdoll_vp_rect)) {
            m_paperdoll_dragging = true;
            return true;
        }
        if (m_modal == HudModal::Settings) {
            if (m_settings_tab == 3 && m_model_settings_subtab == 1 && !m_model_animation_dropdown_action.empty() &&
                !pt_in_rect(x, y, m_model_animation_dropdown_rect)) m_model_animation_dropdown_action.clear();
            if (m_settings_tab == 0 && pt_in_rect(x, y, m_dist_slider_rect)) {
                m_dragging_dist_slider = true;
                handle_mouse_move(x, y);
                return true;
            }
            if (m_settings_tab == 1 && pt_in_rect(x, y, m_music_slider_rect)) {
                m_dragging_music_slider = true;
                handle_mouse_move(x, y);
                return true;
            }
            if (m_settings_tab == 1 && pt_in_rect(x, y, m_sfx_slider_rect)) {
                m_dragging_sfx_slider = true;
                handle_mouse_move(x, y);
                return true;
            }
            if (m_settings_tab == 1 && pt_in_rect(x, y, m_sfx_item_slider_rect)) {
                m_dragging_sfx_item_slider = true;
                handle_mouse_move(x, y);
                return true;
            }
            if (m_settings_tab == 4 && pt_in_rect(x, y, m_xp_slider_rect)) {
                m_dragging_xp_slider = true;
                handle_mouse_move(x, y);
                return true;
            }
            if (m_settings_tab == 4) {
                for (int i = 0; i < 6; ++i) {
                    if (pt_in_rect(x, y, m_admin_slider_rects[static_cast<size_t>(i)])) {
                        m_dragging_admin_slider = i;
                        handle_mouse_move(x, y);
                        return true;
                    }
                }
            }
        }

        // Check the minion command row before the hotbar.
        if (m_driver && m_modal == HudModal::None) {
            const irr::core::dimension2du ssz = m_driver->getScreenSize();
            const int sw = static_cast<int>(ssz.Width);
            const int sh = static_cast<int>(ssz.Height);
            for (int i = 0; i < 5; ++i) {
                const irr::core::recti cell = get_minion_command_rect(i, sw, sh);
                if (pt_in_rect(block_point("commands", x, y).X, block_point("commands", x, y).Y, cell)) {
                    m_drag_minion_command_slot = i;
                    m_minion_command_drag_start_x = x;
                    m_minion_command_drag_start_y = y;
                    m_drag_minion_command_active = false;
                    return true;
                }
            }
        }

        // Check if pressing on action bar slot for drag/click
        if (m_driver) {
            const irr::core::dimension2du ssz = m_driver->getScreenSize();
            const int sw = static_cast<int>(ssz.Width);
            const int sh = static_cast<int>(ssz.Height);
            for (int i = 0; i < ACTION_BAR_SLOTS; ++i) {
                const irr::core::recti sr = get_action_slot_rect(i, sw, sh);
                if (pt_in_rect(block_point("hotbar", x, y).X, block_point("hotbar", x, y).Y, sr)) {
                    if (!m_slot_abilities[static_cast<size_t>(i)].empty()) {
                        m_drag_slot = i;
                        m_drag_start_x = x;
                        m_drag_start_y = y;
                        m_drag_active = false;
                    }
                    return true;
                }
            }
        }

        for (auto it = m_click_zones.rbegin(); it != m_click_zones.rend(); ++it) {
            if (pt_in_rect(x, y, it->rect)) {
                if (it->on_lmb) {
                    it->on_lmb();
                    if (m_audio) m_audio->play_ui_click();
                }
                return true;
            }
        }
        for (const auto& br : m_blocking_rects) {
            if (pt_in_rect(x, y, br)) return true;
        }
        if (!is_ui_blocking_world() && m_world) {
            m_left_drag_pending = true;
            m_left_drag_look = false;
            m_left_press_x = x;
            m_left_press_y = y;
            return true;
        }
        return false;
    } else {
        for (auto it = m_click_zones.rbegin(); it != m_click_zones.rend(); ++it) {
            if (pt_in_rect(x, y, it->rect)) {
                if (it->on_rmb) {
                    it->on_rmb();
                    if (m_audio) m_audio->play_ui_click();
                }
                return true;
            }
        }
        for (const auto& br : m_blocking_rects) {
            if (pt_in_rect(x, y, br)) return true;
        }
        if (!is_ui_blocking_world()) {
            start_mouse_look();
            return true;
        }
        return false;
    }
}

bool GameHUD::handle_mouse_release(int x, int y, bool is_rmb) {
    if (m_layout_edit) {
        if (!is_rmb) {
            if (!m_edit_block.empty()) {
                m_edit_block.clear();
                save_layout_settings();
            }
            if (m_click_action && std::abs(x - m_edit_mouse_x) < 5 && std::abs(y - m_edit_mouse_y) < 5)
                m_click_action();
            m_click_action = nullptr;
        }
        return true;
    }
    if (is_rmb) {
        if (m_world && m_world->is_mouse_look()) m_world->set_mouse_look(false);
        if (!m_left_drag_look && m_device) {
            if (irr::gui::ICursorControl* cc = m_device->getCursorControl()) cc->setVisible(true);
        }
        return false;
    }
    if (m_dragging_xp_slider) {
        m_dragging_xp_slider = false;
        return true;
    }
    if (m_dragging_admin_slider >= 0) {
        m_dragging_admin_slider = -1;
        return true;
    }
    if (m_world_map_dragging) {
        m_world_map_dragging = false;
        return true;
    }
    if (m_left_drag_look) {
        m_left_drag_look = false;
        m_left_drag_pending = false;
        if (m_world && m_world->is_orbit_look()) m_world->set_orbit_look(false);
        if (!m_rmb_down && m_device) {
            if (irr::gui::ICursorControl* cc = m_device->getCursorControl()) cc->setVisible(true);
        }
        return true;
    }
    if (m_left_drag_pending) {
        m_left_drag_pending = false;
        if (m_world && !is_ui_blocking_world()) m_world->handle_world_left_click(x, y);
        return true;
    }
    if (m_drag_minion_command_slot >= 0) {
        const int from_slot = m_drag_minion_command_slot;
        const bool was_drag = m_drag_minion_command_active;
        m_drag_minion_command_slot = -1;
        m_drag_minion_command_active = false;
        int hit_slot = -1;
        if (was_drag && m_driver) {
            const irr::core::dimension2du ssz = m_driver->getScreenSize();
            const int sw = static_cast<int>(ssz.Width);
            const int sh = static_cast<int>(ssz.Height);
            for (int i = 0; i < 5; ++i) {
                const irr::core::recti cell = get_minion_command_rect(i, sw, sh);
                if (pt_in_rect(block_point("commands", x, y).X, block_point("commands", x, y).Y, cell)) {
                    hit_slot = i;
                    break;
                }
            }
        }
        if (was_drag && hit_slot >= 0 && hit_slot != from_slot) {
            std::swap(m_minion_command_order[static_cast<size_t>(from_slot)],
                      m_minion_command_order[static_cast<size_t>(hit_slot)]);
            m_toast_text = "Порядок команд миньонов изменён";
            m_toast_timer = 1.8f;
            if (m_audio) m_audio->play_ui_click();
        } else if (!was_drag && m_world) {
            m_world->set_minion_command_mode(
                static_cast<MinionCommandMode>(m_minion_command_order[static_cast<size_t>(from_slot)]));
        }
        return true;
    }
    if (m_dragging_music_slider || m_dragging_sfx_slider || m_dragging_sfx_item_slider) {
        if (m_audio) m_audio->save_sound_settings();
    }
    m_paperdoll_dragging = false;
    m_dragging_dist_slider = false;
    m_dragging_music_slider = false;
    m_dragging_sfx_slider = false;
    m_dragging_sfx_item_slider = false;

    auto hit_action_slot = [&](int px, int py) -> int {
        if (!m_driver) return -1;
        const irr::core::dimension2du ssz = m_driver->getScreenSize();
        const int sw = static_cast<int>(ssz.Width);
        const int sh = static_cast<int>(ssz.Height);
        for (int i = 0; i < ACTION_BAR_SLOTS; ++i) {
            if (pt_in_rect(block_point("hotbar", px, py).X, block_point("hotbar", px, py).Y, get_action_slot_rect(i, sw, sh))) return i;
        }
        return -1;
    };

    if (!m_drag_ability.empty()) {
        const std::string ab = m_drag_ability;
        const bool was_drag = m_drag_active;
        m_drag_ability.clear();
        m_drag_active = false;
        const int hit_slot = hit_action_slot(x, y);
        if (was_drag && hit_slot >= 0) {
            m_slot_abilities[static_cast<size_t>(hit_slot)] = ab;
            if (m_audio) m_audio->play_ui_click();
            const auto& defs = action_defs();
            const std::string nm = defs.count(ab) ? defs.at(ab).full_name : ab;
            m_toast_text = nm + " -> слот " + std::to_string(hit_slot + 1);
            m_toast_timer = 2.0f;
        } else if (!was_drag && m_world) {
            m_world->trigger_ability(ab);
        }
        return true;
    }

    if (m_drag_slot >= 0) {
        const int from_slot = m_drag_slot;
        const bool was_drag = m_drag_active;
        m_drag_slot = -1;
        m_drag_active = false;
        const int hit_slot = hit_action_slot(x, y);

        if (was_drag && hit_slot >= 0 && hit_slot != from_slot) {
            std::swap(m_slot_abilities[static_cast<size_t>(from_slot)], m_slot_abilities[static_cast<size_t>(hit_slot)]);
            if (m_audio) m_audio->play_ui_click();
        } else if (!was_drag && m_world) {
            const std::string& ab = m_slot_abilities[static_cast<size_t>(from_slot)];
            if (!ab.empty()) m_world->trigger_ability(ab);
        }
        return true;
    }
    return false;
}

bool GameHUD::handle_key_press(irr::EKEY_CODE kc) {
    if (m_layout_edit) {
        if (kc == irr::KEY_ESCAPE) {
            m_layout_edit = false;
            save_layout_settings();
        }
        if (!m_key_repeat) {
            if (kc == m_keybinds.char_win || kc == m_keybinds.bags_win) edit_open(HudModal::Inventory);
            else if (kc == m_keybinds.talents_win) edit_open(HudModal::Talents);
            else if (kc == m_keybinds.spellbook_win) edit_open(HudModal::Spellbook);
            else if (kc == m_keybinds.quests_win) edit_open(HudModal::QuestLog);
            else if (kc == m_keybinds.shop_win) edit_open(HudModal::Shop);
            else if (kc == m_keybinds.map_win) edit_open(HudModal::WorldMap);
        }
        const int step = m_shift_down ? 10 : 1;
        if (kc == irr::KEY_LEFT) nudge_selected(-step, 0);
        else if (kc == irr::KEY_RIGHT) nudge_selected(step, 0);
        else if (kc == irr::KEY_UP) nudge_selected(0, -step);
        else if (kc == irr::KEY_DOWN) nudge_selected(0, step);
        return true;
    }
    if (!m_rebinding_action.empty()) {
        if (kc == irr::KEY_ESCAPE) {
            m_rebinding_action.clear();
            return true;
        }
        irr::EKEY_CODE* target_ptr = nullptr;
        for (int i = 0; i < ACTION_BAR_SLOTS; ++i) {
            if (m_rebinding_action == "slot_" + std::to_string(i)) {
                target_ptr = &m_keybinds.bar_keys[static_cast<size_t>(i)];
            }
        }
        if (m_rebinding_action == "ui_inventory") target_ptr = &m_keybinds.char_win;
        else if (m_rebinding_action == "ui_bags") target_ptr = &m_keybinds.bags_win;
        else if (m_rebinding_action == "ui_talents") target_ptr = &m_keybinds.talents_win;
        else if (m_rebinding_action == "ui_spellbook") target_ptr = &m_keybinds.spellbook_win;
        else if (m_rebinding_action == "ui_quests") target_ptr = &m_keybinds.quests_win;
        else if (m_rebinding_action == "ui_shop") target_ptr = &m_keybinds.shop_win;
        else if (m_rebinding_action == "ui_map") target_ptr = &m_keybinds.map_win;
        else if (m_rebinding_action == "ui_loot") target_ptr = &m_keybinds.loot_key;
        else if (m_rebinding_action == "ui_target_cycle") target_ptr = &m_keybinds.target_cycle;

        if (target_ptr) {
            const irr::EKEY_CODE prev = *target_ptr;
            std::vector<irr::EKEY_CODE*> all_ptrs = {
                &m_keybinds.char_win, &m_keybinds.bags_win, &m_keybinds.talents_win,
                &m_keybinds.spellbook_win, &m_keybinds.quests_win, &m_keybinds.shop_win,
                &m_keybinds.map_win, &m_keybinds.loot_key, &m_keybinds.target_cycle,
                &m_keybinds.movement_mode
            };
            for (auto& k : m_keybinds.bar_keys) all_ptrs.push_back(&k);
            for (irr::EKEY_CODE* p : all_ptrs) {
                if (p != target_ptr && *p == kc) {
                    *p = prev;
                    break;
                }
            }
            *target_ptr = kc;
            m_toast_text = "Клавиша назначена: " + key_name(kc);
            m_toast_timer = 2.0f;
        }
        m_rebinding_action.clear();
        return true;
    }

    if (kc == irr::KEY_ESCAPE) {
        if (m_modal != HudModal::None) {
            m_modal = HudModal::None;
            release_mouse_look();
            return true;
        }
        if (m_world && m_world->has_any_selected_target()) {
            m_world->clear_target();
            return true;
        }
        toggle_modal(HudModal::Settings);
        return true;
    }

    if (kc == m_keybinds.target_cycle) {
        if (m_world && !is_ui_blocking_world()) m_world->cycle_visible_target();
        return true;
    }
    if (kc == m_keybinds.movement_mode) {
        if (m_world && !is_ui_blocking_world()) {
            m_world->set_walk_mode(!m_world->is_walk_mode());
            m_toast_text = m_world->is_walk_mode() ? "Режим передвижения: шаг" : "Режим передвижения: бег";
            m_toast_timer = 1.8f;
        }
        return true;
    }

    for (int i = 0; i < ACTION_BAR_SLOTS; ++i) {
        if (m_keybinds.bar_keys[static_cast<size_t>(i)] == kc) {
            const std::string& ab = m_slot_abilities[static_cast<size_t>(i)];
            if (m_world && !ab.empty()) m_world->trigger_ability(ab);
            return true;
        }
    }

    if (kc == m_keybinds.char_win || kc == m_keybinds.bags_win || kc == irr::KEY_KEY_I) {
        toggle_modal(HudModal::Inventory);
        return true;
    }
    if (kc == m_keybinds.talents_win) {
        toggle_modal(HudModal::Talents);
        return true;
    }
    if (kc == m_keybinds.spellbook_win) {
        toggle_modal(HudModal::Spellbook);
        return true;
    }
    if (kc == m_keybinds.quests_win) {
        if (m_world && !m_world->get_active_quests().empty()) toggle_modal(HudModal::QuestLog);
        return true;
    }
    if (kc == m_keybinds.shop_win) {
        toggle_modal(HudModal::Shop);
        return true;
    }
    if (kc == m_keybinds.map_win) {
        toggle_modal(HudModal::WorldMap);
        return true;
    }
    if (kc == m_keybinds.loot_key) {
        if (m_world) m_world->collect_nearby_loot();
        return true;
    }
    return false;
}

std::string GameHUD::key_name(irr::EKEY_CODE kc) {
    if (kc >= irr::KEY_KEY_0 && kc <= irr::KEY_KEY_9) {
        return std::string(1, static_cast<char>('0' + (kc - irr::KEY_KEY_0)));
    }
    if (kc >= irr::KEY_KEY_A && kc <= irr::KEY_KEY_Z) {
        return std::string(1, static_cast<char>('A' + (kc - irr::KEY_KEY_A)));
    }
    if (kc >= irr::KEY_F1 && kc <= irr::KEY_F12) {
        return "F" + std::to_string(1 + (kc - irr::KEY_F1));
    }
    switch (kc) {
        case irr::KEY_SPACE: return "Space";
        case irr::KEY_SHIFT: case irr::KEY_LSHIFT: case irr::KEY_RSHIFT: return "Shift";
        case irr::KEY_CONTROL: case irr::KEY_LCONTROL: case irr::KEY_RCONTROL: return "Ctrl";
        case irr::KEY_TAB: return "Tab";
        case irr::KEY_RETURN: return "Enter";
        case irr::KEY_BACK: return "Bksp";
        case irr::KEY_MINUS: return "-";
        case irr::KEY_PLUS: return "=";
        case irr::KEY_OEM_3: return "~";
        default: return "K" + std::to_string(static_cast<int>(kc));
    }
}

std::string GameHUD::key_short(irr::EKEY_CODE kc) {
    std::string s = key_name(kc);
    if (s.size() > 4) s.resize(4);
    return s;
}

} // namespace necro
