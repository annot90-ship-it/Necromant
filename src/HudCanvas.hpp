#pragma once
// 2D drawing for the HUD that can move, stretch and fade one block of it at a time.
#include <irrlicht.h>
#include <algorithm>
#include <cmath>

namespace necro {

struct HudCanvas {
    irr::video::IVideoDriver* driver = nullptr;
    bool active = false;                 // inside a movable block
    float ax = 0, ay = 0;                // anchor: natural top-left of the block
    float dx = 0, dy = 0, sx = 1, sy = 1;
    float opacity = 1.0f;                // of the layer being drawn
    float layer = 1.0f;                  // own transparency of the block
    float alpha_now() const { return active ? opacity * layer : opacity; }
    bool hidden = false;                 // the block is switched off: measure, do not draw
    irr::core::recti seen;               // natural bounds of what the block drew
    bool has_seen = false;

    int X(int v) const { return active ? static_cast<int>(std::lround(ax + dx + (v - ax) * sx)) : v; }
    int Y(int v) const { return active ? static_cast<int>(std::lround(ay + dy + (v - ay) * sy)) : v; }
    int unX(int v) const { return static_cast<int>(std::lround(ax + (v - ax - dx) / sx)); }
    int unY(int v) const { return static_cast<int>(std::lround(ay + (v - ay - dy) / sy)); }
    irr::core::recti R(const irr::core::recti& r) const {
        return irr::core::recti(X(r.UpperLeftCorner.X), Y(r.UpperLeftCorner.Y), X(r.LowerRightCorner.X), Y(r.LowerRightCorner.Y));
    }
    irr::core::position2di P(const irr::core::position2di& p) const { return irr::core::position2di(X(p.X), Y(p.Y)); }
    irr::video::SColor C(irr::video::SColor c) const {
        const float a = alpha_now();
        if (a < 0.999f) c.setAlpha(static_cast<irr::u32>(c.getAlpha() * a));
        return c;
    }
    void note(const irr::core::recti& r) {
        if (!active || r.getWidth() <= 0 || r.getHeight() <= 0) return;
        if (!has_seen) { seen = r; has_seen = true; return; }
        seen.addInternalPoint(r.UpperLeftCorner);
        seen.addInternalPoint(r.LowerRightCorner);
    }

    void draw2DImage(const irr::video::ITexture* tex, const irr::core::recti& dest, const irr::core::recti& src,
                     const irr::core::recti* clip = nullptr, const irr::video::SColor* colors = nullptr, bool alpha = false) {
        note(dest);
        if (hidden) return;
        irr::video::SColor faded[4];
        for (int i = 0; i < 4; ++i) faded[i] = C(colors ? colors[i] : irr::video::SColor(255, 255, 255, 255));
        irr::core::recti moved_clip;
        if (clip) moved_clip = R(*clip);
        const bool fade = alpha_now() < 0.999f;
        driver->draw2DImage(tex, R(dest), src, clip ? &moved_clip : nullptr, (colors || fade) ? faded : nullptr, alpha || fade);
    }
    void draw2DImage(const irr::video::ITexture* tex, const irr::core::position2di& pos, const irr::core::recti& src,
                     const irr::core::recti* clip = nullptr, irr::video::SColor color = irr::video::SColor(255, 255, 255, 255),
                     bool alpha = false) {
        const irr::video::SColor colors[4] = {color, color, color, color};
        draw2DImage(tex, irr::core::recti(pos.X, pos.Y, pos.X + src.getWidth(), pos.Y + src.getHeight()), src, clip, colors, alpha);
    }
    void draw2DRectangle(irr::video::SColor color, const irr::core::recti& pos, const irr::core::recti* clip = nullptr) {
        note(pos);
        if (hidden) return;
        irr::core::recti moved_clip;
        if (clip) moved_clip = R(*clip);
        driver->draw2DRectangle(C(color), R(pos), clip ? &moved_clip : nullptr);
    }
    void draw2DRectangle(const irr::core::recti& pos, irr::video::SColor lu, irr::video::SColor ru,
                         irr::video::SColor ld, irr::video::SColor rd, const irr::core::recti* clip = nullptr) {
        note(pos);
        if (hidden) return;
        irr::core::recti moved_clip;
        if (clip) moved_clip = R(*clip);
        driver->draw2DRectangle(R(pos), C(lu), C(ru), C(ld), C(rd), clip ? &moved_clip : nullptr);
    }
    void draw2DRectangleOutline(const irr::core::recti& pos, irr::video::SColor color) {
        note(pos);
        if (hidden) return;
        driver->draw2DRectangleOutline(R(pos), C(color));
    }
    void draw2DLine(const irr::core::position2di& a, const irr::core::position2di& b, irr::video::SColor color) {
        if (!hidden) driver->draw2DLine(P(a), P(b), C(color));
    }
};

} // namespace necro
