#pragma once

#include <JuceHeader.h>
#include "SkiftAssets.h"
#include <cmath>
#include <vector>

// The Christmas theme's decorations, drawn over the hardware look: moss in the chassis gaps between the cards,
// a lip of snow on the cards' top edges, a string of warm lamps under the top bar and gingerbread men on the
// status bar. Each layer is rendered once for a layout and scale and then only copied (see SkiftAudioProcessorEditor).
// The moss is a photographed texture (ambientCG Moss002, CC0) baked with its light and occlusion; the rest is drawn.
namespace SeasonalDecor
{
namespace detail
{
inline juce::uint32 hash(int x, int y, juce::uint32 s) noexcept
{
    juce::uint32 h = (juce::uint32) x * 374761393u + (juce::uint32) y * 668265263u + s * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
inline float random(int x, int y, juce::uint32 s) noexcept { return (float) (hash(x, y, s) & 0xffffffu) / 16777215.0f; }
inline float smooth(float a, float b, float x) noexcept
{
    const float t = juce::jlimit(0.0f, 1.0f, (x - a) / (b - a));
    return t * t * (3.0f - 2.0f * t);
}
inline float valueNoise(float x, float y, juce::uint32 s) noexcept
{
    const int xi = (int) std::floor(x), yi = (int) std::floor(y);
    float fx = x - (float) xi, fy = y - (float) yi;
    fx = fx * fx * (3.0f - 2.0f * fx);
    fy = fy * fy * (3.0f - 2.0f * fy);
    const float a = random(xi, yi, s), b = random(xi + 1, yi, s), c = random(xi, yi + 1, s), d = random(xi + 1, yi + 1, s);
    return a + (b - a) * fx + (c - a) * fy + (a - b - c + d) * fx * fy;
}
inline float fbm(float x, float y, int octaves, juce::uint32 s) noexcept
{
    float sum = 0.0f, amp = 0.5f, norm = 0.0f;
    for (int i = 0; i < octaves; ++i)
    {
        sum += amp * valueNoise(x, y, s + (juce::uint32) i * 101u);
        norm += amp;
        x = x * 2.03f + 17.1f;
        y = y * 2.03f + 3.7f;
        amp *= 0.5f;
    }
    return sum / norm;
}

// A tiling texture as floats, sampled with wrap-around and bilinear filtering
struct Texture
{
    int w = 0, h = 0;
    std::vector<float> r, g, b;

    explicit Texture(const juce::Image& image)
    {
        if (! image.isValid())
            return;
        w = image.getWidth();
        h = image.getHeight();
        r.resize((size_t) (w * h)); g.resize(r.size()); b.resize(r.size());
        const juce::Image::BitmapData pixels(image, juce::Image::BitmapData::readOnly);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
            {
                const auto c = pixels.getPixelColour(x, y);
                const auto i = (size_t) (y * w + x);
                r[i] = c.getFloatRed(); g[i] = c.getFloatGreen(); b[i] = c.getFloatBlue();
            }
    }
    bool valid() const noexcept { return w > 0 && h > 0; }
    size_t index(int x, int y) const noexcept
    {
        x %= w; if (x < 0) x += w;
        y %= h; if (y < 0) y += h;
        return (size_t) (y * w + x);
    }
    template <typename Channel>
    float sample(const Channel& c, float u, float v) const noexcept
    {
        const float fu = std::floor(u), fv = std::floor(v);
        const int x = (int) fu, y = (int) fv;
        const float tx = u - fu, ty = v - fv;
        const float top = c[index(x, y)] + (c[index(x + 1, y)] - c[index(x, y)]) * tx;
        const float bottom = c[index(x, y + 1)] + (c[index(x + 1, y + 1)] - c[index(x, y + 1)]) * tx;
        return top + (bottom - top) * ty;
    }
};

inline const Texture& mossAlbedo()
{
    static const Texture t(juce::ImageCache::getFromMemory(SkiftAssets::moss_albedo_jpg, SkiftAssets::moss_albedo_jpgSize));
    return t;
}
inline const Texture& mossHeight()
{
    static const Texture t(juce::ImageCache::getFromMemory(SkiftAssets::moss_height_jpg, SkiftAssets::moss_height_jpgSize));
    return t;
}

inline void boxBlur(std::vector<float>& f, int w, int h, int r)
{
    std::vector<float> t(f.size());
    const float inv = 1.0f / (float) (2 * r + 1);
    for (int pass = 0; pass < 3; ++pass)
    {
        for (int y = 0; y < h; ++y)
        {
            const float* row = &f[(size_t) (y * w)];
            float* out = &t[(size_t) (y * w)];
            float acc = 0.0f;
            for (int i = -r; i <= r; ++i) acc += row[juce::jlimit(0, w - 1, i)];
            for (int x = 0; x < w; ++x)
            {
                out[x] = acc * inv;
                acc += row[juce::jmin(w - 1, x + r + 1)] - row[juce::jmax(0, x - r)];
            }
        }
        for (int x = 0; x < w; ++x)
        {
            float acc = 0.0f;
            for (int i = -r; i <= r; ++i) acc += t[(size_t) (juce::jlimit(0, h - 1, i) * w + x)];
            for (int y = 0; y < h; ++y)
            {
                f[(size_t) (y * w + x)] = acc * inv;
                acc += t[(size_t) (juce::jmin(h - 1, y + r + 1) * w + x)] - t[(size_t) (juce::jmax(0, y - r) * w + x)];
            }
        }
    }
}
} // namespace detail

// The chassis gaps at `scale` physical pixels per canvas pixel: moss (thicker in clumps, frosted at the tips)
// and a lip of snow along the top edge of each card in `cardTops`. Transparent wherever nothing grows.
inline juce::Image renderGround(juce::Rectangle<int> canvas, const juce::RectangleList<int>& gaps,
                                const std::vector<juce::Rectangle<int>>& cardTops, float scale)
{
    using namespace detail;
    const int w = juce::jmax(1, juce::roundToInt((float) canvas.getWidth() * scale));
    const int h = juce::jmax(1, juce::roundToInt((float) canvas.getHeight() * scale));
    juce::Image image(juce::Image::ARGB, w, h, true, juce::SoftwareImageType());
    const auto& albedo = mossAlbedo();
    const auto& height = mossHeight();
    if (! albedo.valid() || ! height.valid())
        return image;

    // The look was tuned on a 2x picture of the canvas: noise and texture scales are in those units
    const float unit = 2.0f / scale;
    juce::Image::BitmapData pixels(image, juce::Image::BitmapData::readWrite);
    for (const auto& gap : gaps)
    {
        const auto area = (gap.toFloat() * scale).getSmallestIntegerContainer().getIntersection({ 0, 0, w, h });
        for (int py = area.getY(); py < area.getBottom(); ++py)
            for (int px = area.getX(); px < area.getRight(); ++px)
            {
                const float x = (float) px * unit, y = (float) py * unit;
                const float amount = 0.05f + (fbm(x / 130.0f, y / 130.0f, 4, 11) - 0.5f) * 0.9f;
                const float wx = (fbm(x / 260.0f, y / 260.0f, 3, 201) - 0.5f) * 120.0f;
                const float wy = (fbm(x / 260.0f + 7.0f, y / 260.0f, 3, 203) - 0.5f) * 120.0f;
                const float u1 = (x + wx) * 1.9f, v1 = (y + wy) * 1.9f;
                const float u2 = (x + wy) * 1.6f + 333.0f, v2 = (y - wx) * 1.6f + 111.0f;
                const float t = smooth(0.3f, 0.7f, fbm(x / 420.0f, y / 420.0f, 3, 207));
                const float disp = height.sample(height.r, u1, v1) * (1.0f - t) + height.sample(height.r, u2, v2) * t;
                const float alpha = smooth(-0.02f, 0.10f, amount * 3.0f + (disp - 0.5f) * 1.2f);
                if (alpha <= 0.0f)
                    continue;
                const auto mix = [&](const std::vector<float>& c) { return c.empty() ? 0.0f : albedo.sample(c, u1, v1) * (1.0f - t) + albedo.sample(c, u2, v2) * t; };
                const float shade = (0.6f + 0.4f * smooth(0.0f, 0.22f, amount)) * 1.02f;
                float r = mix(albedo.r) * shade, g = mix(albedo.g) * shade, b = mix(albedo.b) * shade;
                const float grey = 0.2126f * r + 0.7152f * g + 0.0722f * b;
                r = grey + (r - grey) * 0.95f; g = grey + (g - grey) * 0.95f; b = grey + (b - grey) * 0.95f;
                const float frost = smooth(0.70f, 0.90f, disp) * smooth(0.45f, 0.7f, fbm(x / 110.0f, y / 110.0f, 2, 911)) * 0.3f;
                r += (0.78f - r) * frost; g += (0.83f - g) * frost; b += (0.88f - b) * frost;
                pixels.setPixelColour(px, py, juce::Colour::fromFloatRGBA(juce::jlimit(0.0f, 1.0f, r), juce::jlimit(0.0f, 1.0f, g),
                                                                          juce::jlimit(0.0f, 1.0f, b), alpha));
            }
    }

    // Snow: a lip on each card's top edge wherever the chassis shows above it, patchy along the edge
    for (const auto& card : cardTops)
    {
        const int top = juce::roundToInt((float) card.getY() * scale);
        for (int px = juce::roundToInt((float) card.getX() * scale); px < juce::roundToInt((float) card.getRight() * scale); ++px)
        {
            const float cx = (float) px / scale;
            if (px < 0 || px >= w || ! gaps.containsPoint(juce::Point<int>((int) cx, card.getY() - 2))
                || ! gaps.containsPoint(juce::Point<int>((int) cx, card.getY() - 4)))
                continue;
            const float x = (float) px * unit, y = (float) card.getY() * 2.0f;
            const float cover = smooth(0.44f, 0.58f, fbm(x / 160.0f, y / 60.0f, 3, 931));
            if (cover <= 0.0f)
                continue;
            const float depth = cover * (2.0f + 5.0f * fbm(x / 22.0f, y / 9.0f, 3, 933)) / unit;   // physical pixels
            for (int py = (int) ((float) top - depth - 1.0f); py <= top; ++py)
            {
                if (py < 0 || py >= h)
                    continue;
                const float alpha = juce::jlimit(0.0f, 1.0f, depth - (float) (top - py)) * 0.96f;
                const float k = std::pow(juce::jlimit(0.0f, 1.0f, (float) (top - py) / juce::jmax(1.0f, depth)), 0.6f);
                float r = 0.62f + 0.31f * k, g = 0.68f + 0.27f * k, b = 0.80f + 0.18f * k;
                if (random(px, py, 937) > 0.993f)
                    r = g = b = 1.0f;
                const auto under = pixels.getPixelColour(px, py);
                pixels.setPixelColour(px, py, under.overlaidWith(juce::Colour::fromFloatRGBA(r, g, b, alpha)));
            }
        }
    }
    return image;
}

// A string of warm lamps in canvas pixels, run round the outside of the synth: along the margin above the top bar
// and down both sides to `sideBottom`. It meanders in and out of the window, sags between the points it hangs from
// and only now and then dips in over the edge of the panels. Draws the cable and returns where the bulbs hang. The cable is a twisted pair, as on a real string of lights.
struct LampBulb { juce::Point<float> at; float angle; };

inline std::vector<LampBulb> drawLamps(juce::Graphics& g, juce::Rectangle<float> canvas, float sideBottom)
{
    using namespace detail;
    // The route: up the left side, along the top, down the right side, `inset` from the window's edge
    const float inset = 0.0f;   // on the window's edge: where the cable wanders outwards it leaves the picture
    const float leftX = canvas.getX() + inset, rightX = canvas.getRight() - inset, topY = canvas.getY() + inset;
    struct Base { juce::Point<float> at; juce::Point<float> inward; };
    std::vector<Base> route;
    for (float y = sideBottom; y > topY; y -= 1.5f) route.push_back({ { leftX, y }, { 1.0f, 0.0f } });
    for (float x = leftX; x < rightX; x += 1.5f) route.push_back({ { x, topY }, { 0.0f, 1.0f } });
    for (float y = topY; y < sideBottom; y += 1.5f) route.push_back({ { rightX, y }, { -1.0f, 0.0f } });

    // Meander and sag: hung from points at uneven spacing, it sags inwards between them, and wanders a little
    std::vector<juce::Point<float>> points;
    float nextHook = 0.0f, hookStart = 0.0f, span = 1.0f, depth = 0.0f;
    for (size_t i = 0; i < route.size(); ++i)
    {
        const float s = (float) i * 1.5f;
        if (s >= nextHook)
        {
            hookStart = s;
            span = 110.0f + 120.0f * random((int) i, 1, 977);
            depth = 1.0f + 7.0f * std::pow(random((int) i, 2, 977), 1.6f);   // a deep swag now and then
            nextHook = s + span;
        }
        const float t = (s - hookStart) / span;
        const float sag = depth * 4.0f * t * (1.0f - t);
        // in and out of the window: about half of it runs outside, the rest weaves in over the edge
        const float wander = 9.0f * std::sin(s / 53.0f + 1.7f) + 3.0f * std::sin(s / 17.0f) + 7.0f * (fbm(s / 70.0f, 0.5f, 3, 983) - 0.5f);
        const float offset = juce::jlimit(-16.0f, 15.0f, sag + wander - 2.0f);
        points.push_back(route[i].at + route[i].inward * offset);
    }

    juce::Path wire, twist;
    wire.startNewSubPath(points.front());
    for (size_t i = 1; i < points.size(); ++i)
        wire.lineTo(points[i]);
    for (size_t i = 1; i < points.size(); ++i)
    {
        const auto d = points[i] - points[i - 1];
        const float len = juce::jmax(0.001f, d.getDistanceFromOrigin());
        const juce::Point<float> n { -d.y / len, d.x / len };
        const auto q = points[i] + n * (0.65f * std::sin((float) i * 1.5f * 0.9f));
        if (i == 1) twist.startNewSubPath(q); else twist.lineTo(q);
    }
    juce::Path stroked;
    juce::PathStrokeType(1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded).createStrokedPath(stroked, wire);
    juce::DropShadow(juce::Colours::black.withAlpha(0.6f), 2, { 1, 2 }).drawForPath(g, stroked);
    g.setColour(juce::Colour::fromFloatRGBA(0.06f, 0.10f, 0.06f, 1.0f));
    g.fillPath(stroked);
    g.setColour(juce::Colour::fromFloatRGBA(0.16f, 0.24f, 0.15f, 0.9f));
    g.strokePath(twist, juce::PathStrokeType(0.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // Bulbs hang from the cable at uneven spacing, each turned its own way, mostly downwards. They are not drawn
    // here: they blink, so the editor draws them over the cable each frame with drawBulb()
    std::vector<LampBulb> bulbs;
    float run = 20.0f, gap = 40.0f;
    for (size_t i = 1; i < points.size(); ++i)
    {
        run += points[i].getDistanceFrom(points[i - 1]);
        if (run < gap)
            continue;
        run = 0.0f;
        gap = 34.0f + 14.0f * random((int) i, 4, 991);
        const auto d = points[i] - points[i - 1];
        const float jitter = (random((int) i, 1, 951) - 0.5f) * 1.1f;
        const bool vertical = std::abs(d.y) > std::abs(d.x);
        const float across = std::atan2(d.y, d.x) + juce::MathConstants<float>::halfPi;
        // on the sides they hang down but lean out of the window a little; on the top they hang below the cable
        const float outward = points[i].x < canvas.getCentreX() ? 0.35f : -0.35f;
        bulbs.push_back({ points[i], (vertical ? juce::MathConstants<float>::halfPi + outward : across) + jitter });
    }
    return bulbs;
}

// The part of the canvas a bulb and its glow cover
inline juce::Rectangle<int> bulbArea(const LampBulb& b)
{
    const auto c = b.at + juce::Point<float>(std::cos(b.angle), std::sin(b.angle)) * 6.0f;
    return juce::Rectangle<float>(c.x - 35.0f, c.y - 35.0f, 70.0f, 70.0f).getSmallestIntegerContainer();
}

// How brightly bulb `index` burns at `seconds`: steady, but now and then one flickers off and on for half a second
inline float bulbLevel(size_t index, double seconds)
{
    constexpr double slot = 2.6;
    const double phase = (double) detail::random((int) index, 7, 1301) * slot;
    const double t = seconds + phase;
    const auto n = (int) std::floor(t / slot);
    if (detail::random((int) index, n, 1307) > 0.03f)
        return 1.0f;
    const double local = t - (double) n * slot;
    if (local < 0.10 || (local >= 0.18 && local < 0.46))
        return 0.12f;
    return 1.0f;
}

// A bulb on the cable: socket, glass and its soft glow, `level` from out (0) to fully lit (1)
inline void drawBulb(juce::Graphics& g, const LampBulb& b, float level)
{
    const auto c = b.at + juce::Point<float>(std::cos(b.angle), std::sin(b.angle)) * 6.0f;
    if (level > 0.01f)
    {
        juce::ColourGradient wide(juce::Colour::fromFloatRGBA(1.0f, 0.70f, 0.32f, 0.07f * level), c.x, c.y, juce::Colour::fromFloatRGBA(1.0f, 0.6f, 0.25f, 0.0f), c.x + 34.0f, c.y, true);
        g.setGradientFill(wide);
        g.fillEllipse(c.x - 34.0f, c.y - 34.0f, 68.0f, 68.0f);
        juce::ColourGradient near(juce::Colour::fromFloatRGBA(1.0f, 0.80f, 0.48f, 0.26f * level), c.x, c.y, juce::Colour::fromFloatRGBA(1.0f, 0.7f, 0.35f, 0.0f), c.x + 11.0f, c.y, true);
        g.setGradientFill(near);
        g.fillEllipse(c.x - 11.0f, c.y - 11.0f, 22.0f, 22.0f);
    }
    const auto placed = juce::AffineTransform::rotation(b.angle - juce::MathConstants<float>::halfPi).translated(b.at);
    juce::Path socket; socket.addRoundedRectangle(-1.75f, 0.0f, 3.5f, 3.5f, 0.75f);
    juce::Path glass; glass.addEllipse(-2.0f, 2.5f, 4.0f, 6.5f);
    g.setColour(juce::Colour::fromFloatRGBA(0.10f, 0.16f, 0.10f, 1.0f));
    g.fillPath(socket, placed);
    const auto core = juce::Colour::fromFloatRGBA(0.50f, 0.44f, 0.34f, 1.0f).interpolatedWith(juce::Colour::fromFloatRGBA(1.0f, 0.90f, 0.66f, 1.0f), level);
    const auto rim = juce::Colour::fromFloatRGBA(0.36f, 0.28f, 0.18f, 0.95f).interpolatedWith(juce::Colour::fromFloatRGBA(0.92f, 0.58f, 0.24f, 0.95f), level);
    g.setGradientFill(juce::ColourGradient(core, c.x, c.y, rim, c.x + 3.5f, c.y, true));
    g.fillPath(glass, placed);
}

// A sprig of spruce in canvas pixels, from `from` along `angle`, `length` long: a drooping twig with side shoots,
// each one dense with short needles, darker inside and fresh green at the tips, with its soft shadow
inline void drawBranch(juce::Graphics& g, juce::Point<float> from, float angle, float length, juce::uint32 seed)
{
    using namespace detail;
    struct Twig { std::vector<juce::Point<float>> points; float thickness; };
    std::vector<Twig> twigs;
    const auto grow = [&](juce::Point<float> start, float direction, float len, float droop, juce::uint32 s)
    {
        Twig t;
        t.points.push_back(start);
        auto p = start;
        const int steps = juce::jmax(2, (int) (len / 1.5f));
        for (int i = 0; i < steps; ++i)
        {
            direction += (valueNoise((float) i * 0.15f, 0.5f, s) - 0.5f) * 0.08f
                       + std::remainder(juce::MathConstants<float>::halfPi - direction, juce::MathConstants<float>::twoPi) * droop;
            p += { 1.5f * std::cos(direction), 1.5f * std::sin(direction) };
            t.points.push_back(p);
        }
        t.thickness = juce::jlimit(0.6f, 2.4f, len * 0.025f);
        twigs.push_back(std::move(t));
    };
    grow(from, angle, length, 0.006f, seed);
    const auto stem = twigs.front().points;
    for (size_t i = 6; i + 4 < stem.size(); i += 4)
    {
        const float along = (float) i / (float) stem.size();
        const auto d = stem[i] - stem[i - 1];
        const float dir = std::atan2(d.y, d.x);
        const float side = ((i / 4) % 2 == 0) ? 1.0f : -1.0f;
        const float len = length * (0.34f - 0.22f * along) * (0.8f + 0.4f * random((int) i, 2, seed));
        grow(stem[i], dir + side * (0.75f + 0.25f * random((int) i, 3, seed)), len, 0.01f, seed + (juce::uint32) i);
    }

    // Shadow first: the whole sprig a little thicker, soft and offset down to the right
    for (int pass = 0; pass < 3; ++pass)
    {
        const float spread = 1.0f + (float) pass;
        g.setColour(juce::Colours::black.withAlpha(0.10f));
        for (const auto& t : twigs)
            for (size_t i = 0; i < t.points.size(); i += 2)
                g.fillEllipse(t.points[i].x + 3.0f - spread * 2.0f, t.points[i].y + 4.0f - spread * 2.0f, spread * 4.0f + 3.0f, spread * 4.0f + 3.0f);
    }
    for (const auto& t : twigs)
    {
        juce::Path p;
        p.startNewSubPath(t.points.front());
        for (size_t i = 1; i < t.points.size(); ++i) p.lineTo(t.points[i]);
        g.setColour(juce::Colour::fromFloatRGBA(0.30f, 0.21f, 0.13f, 1.0f));
        g.strokePath(p, juce::PathStrokeType(t.thickness, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
    int n = 0;
    for (const auto& t : twigs)
        for (size_t i = 1; i < t.points.size(); ++i)
        {
            const float along = (float) i / (float) t.points.size();
            const auto d = t.points[i] - t.points[i - 1];
            const float dir = std::atan2(d.y, d.x);
            for (float side : { -1.0f, 1.0f })
            {
                ++n;
                const float a = dir + side * (0.95f + 0.35f * random(n, 1, seed)) - side * 0.25f;
                const float len = (3.4f + 1.6f * random(n, 2, seed)) * (1.0f - 0.3f * along);
                const auto tip = t.points[i] + juce::Point<float>(std::cos(a), std::sin(a)) * len;
                const float fresh = smooth(0.75f, 1.0f, along) * 0.8f;
                const float lightSide = std::sin(a) < 0.0f ? 1.15f : 0.85f;   // needles facing up catch the light
                const float k = (0.75f + 0.5f * random(n, 3, seed)) * lightSide;
                const float r = (0.07f + 0.16f * fresh) * k, gr = (0.20f + 0.22f * fresh) * k, b = (0.10f + 0.06f * fresh) * k;
                g.setColour(juce::Colour::fromFloatRGBA(juce::jmin(1.0f, r), juce::jmin(1.0f, gr), juce::jmin(1.0f, b), 1.0f));
                g.drawLine({ t.points[i], tip }, 0.75f);
            }
        }
}

// A gingerbread man `tall` physical pixels high, turned by `angle`, standing or sitting, centred in the returned
// picture, with his shadow: baked dough with darker puffed edges, piped icing and red and green candy buttons
inline juce::Image renderGingerbread(float tall, float angle, juce::uint32 seed, bool sitting = false)
{
    using namespace detail;
    const int size = (int) (tall * 1.3f) + 24;
    const auto placed = juce::AffineTransform::scale(tall).rotated(angle).translated((float) size * 0.5f, (float) size * 0.5f);

    juce::Path body;
    body.addEllipse(-0.17f, -0.50f, 0.34f, 0.34f);
    body.addRoundedRectangle(-0.17f, -0.22f, 0.34f, 0.42f, 0.12f);
    // Standing: arms out and legs apart. Sitting on an edge: hands on the ledge beside him, legs dangling
    const float standing[4][4] { { -0.12f, -0.12f, -0.36f, -0.04f }, { 0.12f, -0.12f, 0.36f, -0.04f },
                                 { -0.07f, 0.10f, -0.17f, 0.42f }, { 0.07f, 0.10f, 0.17f, 0.42f } };
    const float seated[4][4] { { -0.12f, -0.12f, -0.30f, 0.13f }, { 0.12f, -0.12f, 0.30f, 0.13f },
                               { -0.07f, 0.10f, -0.10f, 0.44f }, { 0.07f, 0.10f, 0.12f, 0.42f } };
    const auto& limbs = sitting ? seated : standing;
    juce::Path limbLines;
    for (const auto& l : limbs) { limbLines.startNewSubPath(l[0], l[1]); limbLines.lineTo(l[2], l[3]); }
    juce::Path limbShapes;
    juce::PathStrokeType(0.15f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded).createStrokedPath(limbShapes, limbLines);

    juce::Path icing, red, green;
    icing.addEllipse(-0.085f, -0.385f, 0.05f, 0.05f);
    icing.addEllipse(0.035f, -0.385f, 0.05f, 0.05f);
    juce::Path piping;
    piping.startNewSubPath(-0.06f, -0.285f);
    piping.quadraticTo(0.0f, -0.24f, 0.06f, -0.285f);
    for (const auto& l : limbs)
    {
        const float dx = l[2] - l[0], dy = l[3] - l[1], len = std::sqrt(dx * dx + dy * dy);
        const float nx = -dy / len * 0.062f, ny = dx / len * 0.062f;
        for (int k = 0; k <= 4; ++k)
        {
            const float t = 0.60f + 0.06f * (float) k, side = (k % 2 == 0) ? 1.0f : -1.0f;
            const juce::Point<float> q { l[0] + dx * t + nx * side, l[1] + dy * t + ny * side };
            if (k == 0) piping.startNewSubPath(q); else piping.lineTo(q);
        }
    }
    juce::Path pipingShape;
    juce::PathStrokeType(0.028f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded).createStrokedPath(pipingShape, piping);
    icing.addPath(pipingShape);
    red.addEllipse(-0.04f, -0.16f, 0.08f, 0.08f);
    red.addEllipse(-0.04f, 0.02f, 0.08f, 0.08f);
    green.addEllipse(-0.04f, -0.07f, 0.08f, 0.08f);

    const auto raster = [&](std::initializer_list<const juce::Path*> paths)
    {
        juce::Image mask(juce::Image::SingleChannel, size, size, true, juce::SoftwareImageType());
        {
            juce::Graphics g(mask);
            g.setColour(juce::Colours::white);
            for (const auto* p : paths)
                g.fillPath(*p, placed);
        }
        std::vector<float> out((size_t) (size * size));
        const juce::Image::BitmapData pixels(mask, juce::Image::BitmapData::readOnly);
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x)
                out[(size_t) (y * size + x)] = pixels.getPixelColour(x, y).getFloatAlpha();
        return out;
    };
    const auto dough = raster({ &body, &limbShapes }), ice = raster({ &icing }), redCandy = raster({ &red }), greenCandy = raster({ &green });
    auto puff = dough; boxBlur(puff, size, size, juce::jmax(1, (int) (tall * 0.03f)));
    auto iceHeight = ice; boxBlur(iceHeight, size, size, 1);
    auto candyHeight = redCandy;
    for (size_t i = 0; i < candyHeight.size(); ++i) candyHeight[i] += greenCandy[i];
    boxBlur(candyHeight, size, size, 1);
    auto shadow = dough; boxBlur(shadow, size, size, 3);

    float lx = -0.45f, ly = -0.55f, lz = 0.70f;
    { const float n = std::sqrt(lx * lx + ly * ly + lz * lz); lx /= n; ly /= n; lz /= n; }
    float hx = lx, hy = ly, hz = lz + 1.0f;
    { const float n = std::sqrt(hx * hx + hy * hy + hz * hz); hx /= n; hy /= n; hz /= n; }

    juce::Image image(juce::Image::ARGB, size, size, true, juce::SoftwareImageType());
    juce::Image::BitmapData pixels(image, juce::Image::BitmapData::writeOnly);
    const int shadowX = juce::roundToInt(tall * 0.07f), shadowY = juce::roundToInt(tall * 0.1f);
    for (int y = 1; y < size - 1; ++y)
        for (int x = 1; x < size - 1; ++x)
        {
            const auto i = (size_t) (y * size + x);
            const int sx = x - shadowX, sy = y - shadowY;
            const float shade = (sx >= 0 && sy >= 0) ? 0.55f * shadow[(size_t) (sy * size + sx)] : 0.0f;
            auto out = juce::Colours::black.withAlpha(shade);
            if (dough[i] > 0.0f)
            {
                const auto heightAt = [&](size_t j) { return puff[j] + iceHeight[j] * 0.5f + candyHeight[j] * 0.6f; };
                const float dx = (heightAt(i + 1) - heightAt(i - 1)) * 4.5f, dy = (heightAt(i + (size_t) size) - heightAt(i - (size_t) size)) * 4.5f;
                float nx = -dx, ny = -dy, nz = 1.0f;
                const float nl = std::sqrt(nx * nx + ny * ny + 1.0f); nx /= nl; ny /= nl; nz /= nl;
                const float light = juce::jlimit(0.25f, 1.5f, (nx * lx + ny * ly + nz * lz) / lz);
                const float spec = std::pow(juce::jmax(0.0f, nx * hx + ny * hy + nz * hz), 40.0f);
                const float baked = smooth(0.15f, 0.85f, puff[i]);
                float r = 0.36f + 0.28f * baked, g = 0.18f + 0.19f * baked, b = 0.07f + 0.09f * baked;
                const float pale = smooth(0.9f, 1.0f, puff[i]) * 0.45f;
                r += (0.74f - r) * pale; g += (0.48f - g) * pale; b += (0.24f - b) * pale;
                float grain = (0.84f + 0.26f * fbm((float) x / 2.2f, (float) y / 2.2f, 3, seed)) * (0.9f + 0.18f * fbm((float) x / 14.0f, (float) y / 14.0f, 2, seed + 7));
                if (random(x, y, seed + 3) > 0.985f && baked > 0.6f)
                    grain *= 0.7f;
                auto c = juce::Colour::fromFloatRGBA(juce::jmin(1.0f, r * grain * light + spec * 0.06f), juce::jmin(1.0f, g * grain * light + spec * 0.05f),
                                                     juce::jmin(1.0f, b * grain * light + spec * 0.04f), 1.0f);
                if (ice[i] > 0.0f)
                    c = c.interpolatedWith(juce::Colour::fromFloatRGBA(juce::jmin(1.0f, 0.95f * light * 0.95f + spec * 0.5f), juce::jmin(1.0f, 0.93f * light * 0.95f + spec * 0.5f),
                                                                       juce::jmin(1.0f, 0.88f * light * 0.95f + spec * 0.5f), 1.0f), ice[i] * 0.97f);
                const float candy = juce::jmin(1.0f, redCandy[i] + greenCandy[i]);
                if (candy > 0.0f)
                {
                    const bool isRed = redCandy[i] >= greenCandy[i];
                    c = c.interpolatedWith(juce::Colour::fromFloatRGBA(juce::jmin(1.0f, (isRed ? 0.78f : 0.10f) * light + spec * 0.9f),
                                                                       juce::jmin(1.0f, (isRed ? 0.06f : 0.52f) * light + spec * 0.9f),
                                                                       juce::jmin(1.0f, (isRed ? 0.08f : 0.20f) * light + spec * 0.9f), 1.0f), candy);
                }
                out = out.overlaidWith(c.withAlpha(dough[i]));
            }
            pixels.setPixelColour(x, y, out);
        }
    return image;
}
} // namespace SeasonalDecor
