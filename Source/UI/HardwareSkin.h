#pragma once

#include <JuceHeader.h>
#include <cmath>
#include <unordered_map>

// Procedural graphics for the Studio Hardware theme: soft matte cards, dome knobs, recessed displays and
// LEDs. Each card and knob is rendered once, at the exact physical pixel size it is shown at, and kept; drawing it afterwards is a plain image copy, so the look costs next to
// nothing per frame. Nothing is loaded from files.
namespace HardwareSkin
{
namespace detail
{
inline std::unordered_map<juce::int64, juce::Image>& cache()
{
    static std::unordered_map<juce::int64, juce::Image> images;
    return images;
}

inline juce::int64 key(int kind, int w, int h, juce::uint32 extra) noexcept
{
    return ((juce::int64) kind << 60) ^ ((juce::int64) (w & 0xffff) << 44)
         ^ ((juce::int64) (h & 0xffff) << 28) ^ (juce::int64) (extra & 0x0fffffff);
}

template <typename Make>
const juce::Image& cached(juce::int64 k, Make&& make)
{
    auto& images = cache();
    if (auto it = images.find(k); it != images.end())
        return it->second;
    if (images.size() > 96)   // sizes change with zoom: keep the set bounded
        images.clear();
    return images.emplace(k, make()).first->second;
}

inline float physicalScale(juce::Graphics& g) noexcept
{
    return juce::jmax(0.25f, g.getInternalContext().getPhysicalPixelScaleFactor());
}

inline juce::uint8 clampByte(float v) noexcept
{
    return (juce::uint8) juce::jlimit(0, 255, (int) std::lround(v));
}

// w x h physical pixels of a soft matte card in `base`: lit from above, a faint grain against banding,
// a thin top highlight, a darker lower edge and rounded corners. Outside the rounded corners the image
// is transparent, so whatever lies under the card (the chassis, or light behind it) shows there.
// `corner` is the surface the card is meant for; it only keys the cache.
inline juce::Image renderPlate(int w, int h, float scale, juce::Colour base, juce::Colour corner,
                               float radius, juce::uint32 seed)
{
    juce::Image image(juce::Image::RGB, juce::jmax(1, w), juce::jmax(1, h), false);
    juce::Random random((juce::int64) seed * 7919 + 17);
    {
        juce::Image::BitmapData pixels(image, juce::Image::BitmapData::writeOnly);
        const float br = base.getFloatRed() * 255.0f;
        const float bg = base.getFloatGreen() * 255.0f;
        const float bb = base.getFloatBlue() * 255.0f;
        for (int y = 0; y < h; ++y)
        {
            // The card's own tone sits a little above its middle: lighter from there up to the top edge,
            // darker down to the foot. The gradient runs over the card's own height, as in the design
            // reference (#21232e at the top, #1a1c25 at 46 %, #14161d at the foot, for the panel colour).
            const float t = (float) y / (float) juce::jmax(1, h - 1);
            const float light = t < 0.46f ? 7.5f * (1.0f - t / 0.46f) : -6.5f * (t - 0.46f) / 0.54f;
            for (int x = 0; x < w; ++x)
            {
                const float v = light + (random.nextFloat() - 0.5f) * 1.2f;
                pixels.setPixelColour(x, y, juce::Colour(clampByte(br + v), clampByte(bg + v), clampByte(bb + v * 1.25f)));
            }
        }
    }

    juce::Graphics g(image);
    const float fw = (float) w, fh = (float) h;
    const float line = juce::jmax(1.0f, scale);
    const float r = juce::jmin(radius * scale, fw * 0.5f, fh * 0.5f);
    const juce::Rectangle<float> whole(0.0f, 0.0f, fw, fh);

    // A cool light falling in from the top left corner: an ellipse 130 % of the card's width and 90 % of
    // its height, gone at 62 % of the way out
    {
        const juce::Colour tint(130, 150, 210);
        juce::FillType sheen(juce::ColourGradient(tint.withAlpha(0.075f), 0.0f, 0.0f, tint.withAlpha(0.0f), 0.62f, 0.0f, true));
        sheen.transform = juce::AffineTransform::scale(fw * 1.3f, fh * 0.9f);
        g.setFillType(sheen);
        g.fillRect(whole);
    }
    // A faint band of light behind the card's top row of keys
    {
        const float band = juce::jmin(fh, 30.0f * scale);
        g.setGradientFill(juce::ColourGradient(juce::Colours::white.withAlpha(0.05f), 0.0f, 0.0f,
                                               juce::Colours::white.withAlpha(0.0f), 0.0f, band, false));
        g.fillRect(0.0f, 0.0f, fw, band);
    }
    // A soft shade drawn in along the foot
    {
        const float foot = juce::jmin(fh * 0.5f, 24.0f * scale);
        g.setGradientFill(juce::ColourGradient(juce::Colours::black.withAlpha(0.0f), 0.0f, fh - foot,
                                               juce::Colours::black.withAlpha(0.32f), 0.0f, fh, false));
        g.fillRect(0.0f, fh - foot, fw, foot);
    }

    // Edge: a soft light line all round, a little stronger along the top (no hard outline)
    g.setColour(juce::Colours::white.withAlpha(0.022f));
    g.drawRoundedRectangle(whole.reduced(line * 0.5f), juce::jmax(0.0f, r - line * 0.5f), line);
    {
        juce::Graphics::ScopedSaveState state(g);
        g.reduceClipRegion(juce::Rectangle<float>(0.0f, 0.0f, fw, r + line * 2.0f).toNearestInt());
        g.setColour(juce::Colours::white.withAlpha(0.075f));
        g.drawRoundedRectangle(whole.reduced(line * 0.5f), juce::jmax(0.0f, r - line * 0.5f), line);
    }

    juce::ignoreUnused(corner);
    if (r <= 0.5f)
        return image;

    juce::Image rounded(juce::Image::ARGB, image.getWidth(), image.getHeight(), true);
    juce::Graphics out(rounded);
    juce::Path shape;
    shape.addRoundedRectangle(whole, r);
    out.reduceClipRegion(shape);
    out.drawImageAt(image, 0, 0);
    return rounded;
}

// A knob seen from above, lit from the top left: a shadow cast down to the right, a dark side wall, and a
// raised top face inside it. The top is shaded from light to dark, has a hairline chamfer (lit on the top
// left, dark on the bottom right) and throws its own small shadow onto the wall, which is what gives it
// depth. `size` is the image's side in physical pixels; the wall fills `skirtFraction` of it.
constexpr float skirtFraction = 0.56f;   // the rest of the picture is room for the shadow
constexpr float topFraction = 0.925f;  // top face radius relative to the wall: a narrow, crisp edge

inline juce::Image renderKnob(int size, float scale)
{
    juce::Image image(juce::Image::ARGB, juce::jmax(4, size), juce::jmax(4, size), true);
    juce::Graphics g(image);
    const float s = (float) size;
    const juce::Point<float> c(s * 0.5f, s * 0.5f);
    const float r = s * 0.5f * skirtFraction;
    const float rt = r * topFraction;
    const float hair = juce::jmax(0.5f, 0.5f * scale);
    const float pi = juce::MathConstants<float>::pi;
    const auto circle = [&c](float radius, juce::Point<float> offset = {})
    {
        return juce::Rectangle<float>(radius * 2.0f, radius * 2.0f).withCentre(c + offset);
    };
    const auto ring = [&](float radius, float from, float to)
    {
        juce::Path p;
        p.addCentredArc(c.x, c.y, radius, radius, 0.0f, from, to, true);
        return p;
    };

    // Cast shadow: dense under the knob, fading out down to the right
    // (it is thrown clear of the knob, so no dark halo is left around the top and left of it)
    // Many faint discs, packed closer together near the knob, so it is darkest there and tails off slowly
    constexpr int layers = 36;
    const juce::Point<float> cast(r * 0.17f, r * 0.28f);
    for (int i = layers; i >= 1; --i)
    {
        const float t = (float) i / (float) layers;
        g.setColour(juce::Colours::black.withAlpha(0.019f));
        g.fillEllipse(circle(r * (0.86f + 0.60f * std::pow(t, 1.7f)), cast * (0.75f + 0.25f * t)));
    }
    // Contact shadow: a soft dark seat right around the wall
    for (const float grow : { 2.6f, 1.6f, 0.8f })
    {
        g.setColour(juce::Colours::black.withAlpha(0.16f));
        g.fillEllipse(circle(r + hair * grow, { hair * 0.3f, hair * 0.7f }));
    }

    // Side wall: dark, catching a little light on the top left
    const juce::Point<float> lightFrom(c.x - r * 0.72f, c.y - r * 0.72f), lightTo(c.x + r * 0.72f, c.y + r * 0.72f);
    juce::ColourGradient wall(juce::Colour(0xff363949), lightFrom.x, lightFrom.y, juce::Colour(0xff0c0d12), lightTo.x, lightTo.y, false);
    wall.addColour(0.5, juce::Colour(0xff191a22));
    g.setGradientFill(wall);
    g.fillEllipse(circle(r));
    g.setColour(juce::Colours::white.withAlpha(0.14f));
    g.strokePath(ring(r - hair * 0.5f, -pi * 0.80f, pi * 0.05f), juce::PathStrokeType(hair));

    // The top's own shadow on the wall, then the top face
    g.setColour(juce::Colours::black.withAlpha(0.55f));
    g.fillEllipse(circle(rt + hair, { r * 0.012f, r * 0.022f }));
    const juce::Point<float> rise(0.0f, 0.0f);   // concentric: an offset top would blur one side of the edge
    juce::ColourGradient top(juce::Colour(0xff6f7594), lightFrom.x, lightFrom.y, juce::Colour(0xff22242e), lightTo.x, lightTo.y, false);
    top.addColour(0.46, juce::Colour(0xff3f4356));
    g.setGradientFill(top);
    g.fillEllipse(circle(rt, rise));

    // Chamfer: a hairline of light on the top left edge of the face, a dark one on the bottom right
    {
        juce::Graphics::ScopedSaveState state(g);
        g.addTransform(juce::AffineTransform::translation(rise.x, rise.y));
        // A full hairline around the face keeps the edge crisp all the way round
        g.setColour(juce::Colours::black.withAlpha(0.50f));
        g.drawEllipse(circle(rt + hair * 0.5f), hair);
        g.setColour(juce::Colours::white.withAlpha(0.10f));
        g.drawEllipse(circle(rt - hair * 0.5f), hair);
        g.setColour(juce::Colours::white.withAlpha(0.58f));
        g.strokePath(ring(rt - hair * 0.5f, -pi * 0.72f, -pi * 0.03f), juce::PathStrokeType(hair));
        g.setColour(juce::Colours::black.withAlpha(0.45f));
        g.strokePath(ring(rt - hair * 0.5f, pi * 0.28f, pi * 0.97f), juce::PathStrokeType(hair));
    }
    return image;
}
} // namespace detail

constexpr float cardRadius = 3.5f;

// A soft matte card filling `area`, on a surface of colour `corner`. The same seed gives the same grain.
inline void drawPlate(juce::Graphics& g, juce::Rectangle<float> area, juce::Colour base, juce::Colour corner,
                      juce::uint32 seed, float radius = cardRadius)
{
    if (area.isEmpty())
        return;
    const float scale = detail::physicalScale(g);
    const int w = juce::roundToInt(area.getWidth() * scale);
    const int h = juce::roundToInt(area.getHeight() * scale);
    const auto k = detail::key(1, w, h, seed ^ base.getARGB() ^ (corner.getARGB() * 31u) ^ (juce::uint32) juce::roundToInt(radius * 8.0f));
    const auto& image = detail::cached(k, [&] { return detail::renderPlate(w, h, scale, base, corner, radius, seed); });
    g.setOpacity(1.0f);   // an image is drawn with the opacity of whatever colour was set last
    g.drawImage(image, area);
}

// A card's rim: a hairline of light while its module is on, a soft shade drawn inwards while it is off
inline void drawPlateRim(juce::Graphics& g, juce::Rectangle<float> area, bool active)
{
    if (active)
    {
        g.setColour(juce::Colours::white.withAlpha(0.012f));
        g.drawRoundedRectangle(area.reduced(0.5f), cardRadius, 1.0f);
        return;
    }
    g.setColour(juce::Colours::black.withAlpha(0.34f));
    g.drawRoundedRectangle(area.reduced(0.5f), cardRadius, 1.0f);
    g.setColour(juce::Colours::black.withAlpha(0.16f));
    g.drawRoundedRectangle(area.reduced(1.5f), cardRadius, 1.0f);
    g.setColour(juce::Colours::black.withAlpha(0.07f));
    g.drawRoundedRectangle(area.reduced(2.5f), cardRadius, 1.0f);
}

// A recessed well (a display window or a selector): dark fill, a soft shadow under its top edge
// and a faint light line along the bottom, as if cut into the card
inline void drawWell(juce::Graphics& g, juce::Rectangle<float> area, juce::Colour fill, float radius,
                     juce::Colour rim = juce::Colours::transparentBlack)
{
    juce::ColourGradient body(fill.darker(0.16f), 0.0f, area.getY(), fill.brighter(0.025f), 0.0f, area.getBottom(), false);
    g.setGradientFill(body);
    g.fillRoundedRectangle(area, radius);
    {
        juce::Graphics::ScopedSaveState state(g);
        juce::Path shape;
        shape.addRoundedRectangle(area, radius);
        g.reduceClipRegion(shape);
        const float depth = juce::jmin(4.0f, area.getHeight() * 0.25f);
        juce::ColourGradient shade(juce::Colours::black.withAlpha(0.46f), 0.0f, area.getY(),
                                   juce::Colours::black.withAlpha(0.0f), 0.0f, area.getY() + depth, false);
        g.setGradientFill(shade);
        g.fillRect(area.withHeight(depth));
    }
    // Lip: a faint light line under the well, where the card's edge catches the light
    g.setColour(juce::Colours::white.withAlpha(0.065f));
    g.drawRoundedRectangle(area.expanded(0.5f), radius + 0.5f, 1.0f);
    // Edge: one crisp dark line, so the well is cut cleanly into the card
    g.setColour(juce::Colours::black.withAlpha(0.55f));
    g.drawRoundedRectangle(area.reduced(0.5f), radius, 1.0f);
    if (! rim.isTransparent())
    {
        g.setColour(rim);
        g.drawRoundedRectangle(area.reduced(0.5f), radius, 1.0f);
    }
}

// The knob picture for a skirt of radius `skirtRadius` (logical pixels) centred on `centre`
inline void drawKnob(juce::Graphics& g, juce::Point<float> centre, float skirtRadius, float alpha = 1.0f)
{
    const float scale = detail::physicalScale(g);
    const float side = skirtRadius * 2.0f / detail::skirtFraction;
    const int size = juce::roundToInt(side * scale);
    const auto& image = detail::cached(detail::key(2, size, size, 0), [&] { return detail::renderKnob(size, scale); });
    // Drawn one image pixel per screen pixel, on the pixel grid: any resampling would soften its edges
    const float shown = (float) size / scale;
    const float x = std::round((centre.x - shown * 0.5f) * scale) / scale;
    const float y = std::round((centre.y - shown * 0.5f) * scale) / scale;
    g.setOpacity(alpha);
    g.drawImage(image, juce::Rectangle<float>(x, y, shown, shown));
    g.setOpacity(1.0f);
}

// An LED: a lit lens with a glow, or a dark lens when off
inline void drawLed(juce::Graphics& g, juce::Point<float> centre, float radius, juce::Colour colour, bool on)
{
    if (on)
    {
        juce::ColourGradient glow(colour.withAlpha(0.35f), centre.x, centre.y,
                                  colour.withAlpha(0.0f), centre.x + radius * 2.2f, centre.y, true);
        g.setGradientFill(glow);
        g.fillEllipse(juce::Rectangle<float>(radius * 4.4f, radius * 4.4f).withCentre(centre));
    }
    g.setColour(juce::Colours::black.withAlpha(0.6f));
    g.fillEllipse(juce::Rectangle<float>(radius * 2.5f, radius * 2.5f).withCentre(centre.translated(0.0f, radius * 0.15f)));
    juce::ColourGradient lens(on ? colour.brighter(0.9f) : colour.darker(2.2f), centre.x - radius * 0.3f, centre.y - radius * 0.4f,
                              on ? colour : colour.darker(3.2f), centre.x + radius * 0.6f, centre.y + radius * 0.7f, false);
    g.setGradientFill(lens);
    g.fillEllipse(juce::Rectangle<float>(radius * 2.0f, radius * 2.0f).withCentre(centre));
    g.setColour(juce::Colours::white.withAlpha(on ? 0.85f : 0.25f));
    g.fillEllipse(juce::Rectangle<float>(radius * 0.7f, radius * 0.55f).withCentre(centre.translated(-radius * 0.3f, -radius * 0.38f)));
}
} // namespace HardwareSkin
