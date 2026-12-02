#pragma once

#include <JuceHeader.h>
#include "HardwareSkin.h"
#include "../Data/AppPaths.h"
#include "../Data/VoiceRenderPool.h"
#include "UiFrameRate.h"
#include <array>
#include <cmath>

namespace SynthUi
{
enum class ThemeId
{
    studioHardware = 0, // Soft cards, shaded knobs and blue light (rendered, see HardwareSkin.h)
    christmas,          // The same hardware left outdoors: verdigris light, moss in the gaps, snow, lamps (SeasonalDecor.h)
    count
};

struct ThemeDescriptor
{
    ThemeId id;
    const char* key;
    const char* name;
    const char* subtitle;
    bool isLight;
    bool defaultHardwareHeaders;

    // Core surfaces
    uint32_t background;
    uint32_t panel;
    uint32_t panelRaised;
    uint32_t displayBg;
    uint32_t control;
    uint32_t controlHover;
    uint32_t controlPressed;
    uint32_t controlActive;

    // Structural lines & hardware faceplate
    uint32_t edge;
    uint32_t edgeBright;
    uint32_t grid;
    uint32_t headerFill;
    uint32_t headerText;
    uint32_t knobRing;
    uint32_t knobCap;
    uint32_t knobTick;

    // Typography
    uint32_t text;
    uint32_t textMuted;
    uint32_t textDim;
    uint32_t activeText;

    // Semantic accents (clear status & tool differentiation)
    uint32_t accent;      // primary signal / osc / scope L
    uint32_t accentSoft;  // muted primary borders / sigils
    uint32_t violet;      // wavetable / reverb / mod
    uint32_t amber;       // filters / envelopes / solo
    uint32_t emerald;     // LFOs / arp / routing / active LEDs
    uint32_t coral;       // bypass / clip / glitch / danger
    uint32_t azure;       // echo / signal flow / granular
};

inline constexpr std::array<ThemeDescriptor, (size_t) ThemeId::count> kThemes {{
    // 0: STUDIO HARDWARE (soft cards and shaded knobs on a near-black navy chassis, blue light)
    {
        ThemeId::studioHardware, "hardware", "Studio Hardware", "Soft cards, shaded knobs & blue light",
        false, true,
        0xff0a0b10, // background (chassis)
        0xff1a1c25, // panel (the card's middle tone; HardwareSkin runs it from #21232e down to #14161d)
        0xff1e2029, // panelRaised
        0xff0d0f16, // displayBg
        0xff262834, // control (an unlit key's middle tone: #343747 at its top, #20222c at its foot)
        0xff2f3241, // controlHover
        0xff1b1d26, // controlPressed
        0xff1d4f9c, // controlActive
        0xff23252f, // edge (soft hairlines, a shade lighter than the cards)
        0xff666c82, // edgeBright
        0x38525a72, // grid
        0xff12131a, // headerFill
        0xffc3c8d8, // headerText
        0xff262833, // knobRing
        0xff3a3d4e, // knobCap
        0xff757b93, // knobTick
        0xffdfe4f0, // text
        0xffa7aec3, // textMuted
        0xff5a6075, // textDim
        0xffffffff, // activeText
        0xff2a94ff, // accent (electric blue)
        0xff3767ad, // accentSoft
        0xff7f86ff, // violet -> indigo
        0xff4fb6ff, // amber -> sky blue (filters / envelopes)
        0xff38c8e8, // emerald -> cyan (LFOs / arp)
        0xffff6a5c, // coral -> warm red, the one warm colour (bypass / clip / glitch)
        0xff6aa6ff  // azure
    },
    // 1: CHRISTMAS (Studio Hardware weathered outdoors: each colour half way to warm slate, verdigris and rust)
    {
        ThemeId::christmas, "christmas", "Christmas", "Moss in the gaps, snow, lamps & gingerbread",
        false, true,
        0xff0d0e0f, // background (chassis)
        0xff202023, // panel
        0xff242427, // panelRaised
        0xff121214, // displayBg
        0xff2d2e32, // control
        0xff38393e, // controlHover
        0xff202124, // controlPressed
        0xff346e8d, // controlActive
        0xff292a2c, // edge
        0xff74767c, // edgeBright
        0x3862656c, // grid
        0xff161618, // headerFill
        0xffced0d4, // headerText
        0xff2c2d30, // knobRing
        0xff44454a, // knobCap
        0xff84868e, // knobTick
        0xffe8eaed, // text
        0xffb5b8be, // textMuted
        0xff686a70, // textDim
        0xffffffff, // activeText
        0xff50bde4, // accent (blue turning verdigris)
        0xff4a829e, // accentSoft
        0xff91b6f0, // violet
        0xff6ccee4, // amber
        0xff56ccca, // emerald
        0xffe67766, // coral (towards rust)
        0xff81c6ea  // azure
    }
}};

// The theme a fresh install starts with
constexpr ThemeId defaultTheme = ThemeId::studioHardware;

// Live theme state: the theme the user chose (saved), and the one shown (see shownTheme)
inline ThemeId chosenTheme { defaultTheme };
inline ThemeId currentTheme { defaultTheme };

// The Christmas season runs from 1 December to 15 January. In it the Christmas theme shows by itself, unless the
// user turned it off during that same season (christmasOffSeason, saved). A season is named by the year its
// December falls in, so the choice lasts until the season ends and next December the theme comes back.
inline int christmasOffSeason { 0 };

inline int christmasSeason(const juce::Time& now) noexcept   // 0 outside the season
{
    const int month = now.getMonth();   // 0 = January
    if (month == 11)
        return now.getYear();
    if (month == 0 && now.getDayOfMonth() <= 15)
        return now.getYear() - 1;
    return 0;
}

inline ThemeId shownTheme(const juce::Time& now = juce::Time::getCurrentTime()) noexcept
{
    const int season = christmasSeason(now);
    if (season != 0 && christmasOffSeason != season)
        return ThemeId::christmas;
    return chosenTheme;
}

// The CHRISTMAS switch: off in the season remembers that season; on outside it chooses the theme for good
inline void setChristmasWanted(bool on, const juce::Time& now = juce::Time::getCurrentTime()) noexcept
{
    const int season = christmasSeason(now);
    if (on)
    {
        christmasOffSeason = 0;
        chosenTheme = season != 0 ? defaultTheme : ThemeId::christmas;   // in the season it shows anyway, and ends with it
    }
    else
    {
        chosenTheme = defaultTheme;
        if (season != 0)
            christmasOffSeason = season;
    }
}

// ECO mode: lower frame rate, paused scopes and no light effects (see ambientActive); the theme stays
inline bool ecoActive() noexcept
{
    return UiFrameRate::eco.load(std::memory_order_relaxed);
}

// The Christmas theme adds moss, snow, lamps and gingerbread over the hardware look (SeasonalDecor.h)
inline bool isChristmasTheme() noexcept
{
    return currentTheme == ThemeId::christmas;
}

// Studio Hardware rendered look (cards, knobs and keys from HardwareSkin.h) is always active, in both themes
inline bool isHardwareSkin() noexcept
{
    return true;
}
// The page's module cards share one grid: this is the chassis left showing between two neighbours
constexpr int cardGap = 6;

// A module that is switched off greys everything in it except its own on/off switch. The module's
// component carries the flag; its controls stay enabled, so they can still be set while it is off.
inline void setModuleOff(juce::Component& module, bool off)
{
    if ((bool) module.getProperties().getWithDefault("moduleOff", false) == off)
        return;
    module.getProperties().set("moduleOff", off);
    module.repaint();
}
inline bool isModuleOff(const juce::Component& control) noexcept
{
    if ((bool) control.getProperties().getWithDefault("moduleSwitch", false))
        return false;
    const juce::Component* c = control.getParentComponent();
    for (int depth = 0; c != nullptr && depth < 3; ++depth, c = c->getParentComponent())
        if ((bool) c->getProperties().getWithDefault("moduleOff", false))
            return true;
    return false;
}
inline bool isLightTheme { false };
inline bool hardwareHeaderStyle { true };
inline bool showTooltips { true };
inline bool checkForUpdates { true };   // look for a newer version once a day (see UpdateCheck.h)
inline bool ambientMode { true };       // AMBIENT: active module cards glow into the gaps around them

// Whether the light behind the cards is drawn: AMBIENT is on and ECO is off (AMBIENT stays chosen under ECO)
inline bool ambientActive() noexcept
{
    return ambientMode && ! ecoActive();
}
inline int uiZoomPercent { 100 };
inline uint32_t themeVersion { 1 };

// Active mutable colour tokens read by all components
inline juce::Colour background     { kThemes[0].background };
inline juce::Colour panel          { kThemes[0].panel };
inline juce::Colour panelRaised    { kThemes[0].panelRaised };
inline juce::Colour displayBg      { kThemes[0].displayBg };
inline juce::Colour control        { kThemes[0].control };
inline juce::Colour controlHover   { kThemes[0].controlHover };
inline juce::Colour controlPressed { kThemes[0].controlPressed };
inline juce::Colour controlActive  { kThemes[0].controlActive };

inline juce::Colour edge           { kThemes[0].edge };
inline juce::Colour edgeBright     { kThemes[0].edgeBright };
inline juce::Colour grid           { kThemes[0].grid };
inline juce::Colour headerFill     { kThemes[0].headerFill };
inline juce::Colour headerText     { kThemes[0].headerText };
inline juce::Colour knobRing       { kThemes[0].knobRing };
inline juce::Colour knobCap        { kThemes[0].knobCap };
inline juce::Colour knobTick       { kThemes[0].knobTick };

inline juce::Colour text           { kThemes[0].text };
inline juce::Colour textMuted      { kThemes[0].textMuted };
inline juce::Colour textDim        { kThemes[0].textDim };
inline juce::Colour activeText     { kThemes[0].activeText };

// OLED-scoped tokens: always legible against displayBg screens, even in light themes
inline juce::Colour oledText       { kThemes[0].text };
inline juce::Colour oledTextMuted  { kThemes[0].textMuted };
inline juce::Colour oledTextDim    { kThemes[0].textDim };
inline juce::Colour oledActiveText { kThemes[0].activeText };
inline juce::Colour oledControl    { kThemes[0].control };
inline juce::Colour oledGrid       { kThemes[0].grid };

inline juce::Colour accent         { kThemes[0].accent };
inline juce::Colour accentSoft     { kThemes[0].accentSoft };
inline juce::Colour violet         { kThemes[0].violet };
inline juce::Colour amber          { kThemes[0].amber };
inline juce::Colour emerald        { kThemes[0].emerald };
inline juce::Colour coral          { kThemes[0].coral };
inline juce::Colour azure          { kThemes[0].azure };

inline const ThemeDescriptor& getThemeDescriptor(ThemeId id) noexcept
{
    const int idx = juce::jlimit(0, (int) ThemeId::count - 1, (int) id);
    return kThemes[(size_t) idx];
}

inline juce::File settingsFile()
{
    return AppPaths::uiSettingsFile();
}

inline void applyTheme(ThemeId id, bool resetStyleDefaults = false) noexcept
{
    const auto& t = getThemeDescriptor(id);
    currentTheme = t.id;
    isLightTheme = t.isLight;
    if (resetStyleDefaults)
        hardwareHeaderStyle = t.defaultHardwareHeaders;

    background     = juce::Colour(t.background);
    panel          = juce::Colour(t.panel);
    panelRaised    = juce::Colour(t.panelRaised);
    displayBg      = juce::Colour(t.displayBg);
    control        = juce::Colour(t.control);
    controlHover   = juce::Colour(t.controlHover);
    controlPressed = juce::Colour(t.controlPressed);
    controlActive  = juce::Colour(t.controlActive);

    edge           = juce::Colour(t.edge);
    edgeBright     = juce::Colour(t.edgeBright);
    grid           = juce::Colour(t.grid);
    headerFill     = juce::Colour(t.headerFill);
    headerText     = juce::Colour(t.headerText);
    knobRing       = juce::Colour(t.knobRing);
    knobCap        = juce::Colour(t.knobCap);
    knobTick       = juce::Colour(t.knobTick);

    text           = juce::Colour(t.text);
    textMuted      = juce::Colour(t.textMuted);
    textDim        = juce::Colour(t.textDim);
    activeText     = juce::Colour(t.activeText);

    oledText       = text;
    oledTextMuted  = textMuted;
    oledTextDim    = textDim;
    oledActiveText = activeText;
    oledControl    = t.isLight ? juce::Colour(0xffe1e7ef) : control;
    oledGrid       = t.isLight ? juce::Colour(0x40546478) : grid;

    accent         = juce::Colour(t.accent);
    accentSoft     = juce::Colour(t.accentSoft);
    violet         = juce::Colour(t.violet);
    amber          = juce::Colour(t.amber);
    emerald        = juce::Colour(t.emerald);
    coral          = juce::Colour(t.coral);
    azure          = juce::Colour(t.azure);
    ++themeVersion;
}

// Shows the chosen theme, or the Christmas theme in its season (ECO mode keeps either)
inline void applyChosenTheme() noexcept
{
    applyTheme(shownTheme());
}

inline void savePreferences()
{
    const auto file = settingsFile();
    file.getParentDirectory().createDirectory();
    juce::XmlElement xml(AppPaths::settingsTag());
    xml.setAttribute("themeKey", getThemeDescriptor(chosenTheme).key);
    xml.setAttribute("theme", (int) chosenTheme);
    xml.setAttribute("christmasOffSeason", christmasOffSeason);
    xml.setAttribute("hardwareHeaders", hardwareHeaderStyle ? 1 : 0);
    xml.setAttribute("showTooltips", showTooltips ? 1 : 0);
    xml.setAttribute("checkForUpdates", checkForUpdates ? 1 : 0);
    xml.setAttribute("ecoMode", UiFrameRate::eco.load(std::memory_order_relaxed) ? 1 : 0);
    xml.setAttribute("multiCoreVoices", VoiceRenderPool::wanted().load(std::memory_order_relaxed) ? 1 : 0);
    xml.setAttribute("ambientMode", ambientMode ? 1 : 0);
    xml.setAttribute("uiZoomPercent", uiZoomPercent);
    xml.writeTo(file);
}

inline void loadPreferencesOnce()
{
    static bool loaded = false;
    if (loaded)
        return;
    loaded = true;

    const auto file = settingsFile();
    if (auto xml = juce::parseXML(file); xml != nullptr && (xml->hasTagName(AppPaths::settingsTag()) || xml->hasTagName(AppPaths::legacySettingsTag())))
    {
        // The theme by its key (older settings name only Studio Hardware); keep saved zoom, ECO, tooltips and headers.
        auto theme = defaultTheme;
        for (const auto& t : kThemes)
            if (xml->getStringAttribute("themeKey") == t.key)
                theme = t.id;
        const auto& desc = getThemeDescriptor(theme);
        hardwareHeaderStyle = xml->hasAttribute("hardwareHeaders")
            ? (xml->getIntAttribute("hardwareHeaders", desc.defaultHardwareHeaders ? 1 : 0) != 0)
            : desc.defaultHardwareHeaders;
        showTooltips = xml->getIntAttribute("showTooltips", 1) != 0;
        checkForUpdates = xml->getIntAttribute("checkForUpdates", 1) != 0;
        ambientMode = xml->getIntAttribute("ambientMode", 1) != 0;
        if (xml->hasAttribute("ecoMode"))
            UiFrameRate::eco.store(xml->getIntAttribute("ecoMode", 0) != 0, std::memory_order_relaxed);
        if (xml->hasAttribute("uiZoomPercent"))
            uiZoomPercent = juce::jlimit(50, 200, xml->getIntAttribute("uiZoomPercent", 100));
        chosenTheme = theme;
        christmasOffSeason = xml->getIntAttribute("christmasOffSeason", 0);
        applyTheme(shownTheme(), false);
    }
    else
    {
        chosenTheme = defaultTheme;
        applyTheme(shownTheme(), true);
    }
}

enum class Glyph
{
    sun = 0,      // ring + rays
    eye,          // concentric rings + dot
    triangle,     // triangle with bar
    wave,         // three wavy lines
    crossRing,    // ring quartered by a cross
    star,         // eight-point star in a ring
    diamond,      // diamond inside a square
    moon,         // crescent
    bars,         // stacked horizontal bars
    hexagon,      // hexagon with dot
    count
};

// Thin-stroke glyph in the style of precision schematic symbols.
inline void drawGlyph(juce::Graphics& g, juce::Rectangle<float> area, Glyph glyph,
                      juce::Colour colour, float stroke = 1.0f)
{
    const float size = juce::jmin(area.getWidth(), area.getHeight());
    if (size < 4.0f)
        return;

    const auto c = area.getCentre();
    const float r = size * 0.5f - stroke * 0.5f;
    const juce::PathStrokeType pen(stroke, juce::PathStrokeType::mitered, juce::PathStrokeType::rounded);
    constexpr float twoPi = juce::MathConstants<float>::twoPi;
    juce::Path p;
    g.setColour(colour);

    const auto ring = [&p, c](float radius)
    {
        p.addEllipse(c.x - radius, c.y - radius, radius * 2.0f, radius * 2.0f);
    };
    const auto polygon = [&p, c](int points, float radius, float rotation)
    {
        for (int i = 0; i < points; ++i)
        {
            const float a = rotation + twoPi * (float) i / (float) points;
            const juce::Point<float> pt(c.x + std::sin(a) * radius, c.y - std::cos(a) * radius);
            if (i == 0) p.startNewSubPath(pt);
            else        p.lineTo(pt);
        }
        p.closeSubPath();
    };

    switch (glyph)
    {
    case Glyph::sun:
        ring(r * 0.52f);
        for (int i = 0; i < 8; ++i)
        {
            const float a = twoPi * (float) i / 8.0f;
            p.startNewSubPath(c.x + std::sin(a) * r * 0.72f, c.y - std::cos(a) * r * 0.72f);
            p.lineTo(c.x + std::sin(a) * r, c.y - std::cos(a) * r);
        }
        break;

    case Glyph::eye:
        ring(r);
        ring(r * 0.55f);
        g.fillEllipse(c.x - r * 0.16f, c.y - r * 0.16f, r * 0.32f, r * 0.32f);
        break;

    case Glyph::triangle:
        polygon(3, r, 0.0f);
        p.startNewSubPath(c.x - r * 0.42f, c.y + r * 0.08f);
        p.lineTo(c.x + r * 0.42f, c.y + r * 0.08f);
        break;

    case Glyph::wave:
        for (int line = -1; line <= 1; ++line)
        {
            const float y = c.y + (float) line * r * 0.56f;
            for (int i = 0; i <= 12; ++i)
            {
                const float t = (float) i / 12.0f;
                const float x = c.x - r + t * r * 2.0f;
                const float wy = y + std::sin(t * twoPi * 1.5f) * r * 0.16f;
                if (i == 0) p.startNewSubPath(x, wy);
                else        p.lineTo(x, wy);
            }
        }
        break;

    case Glyph::crossRing:
        ring(r);
        p.startNewSubPath(c.x - r, c.y); p.lineTo(c.x + r, c.y);
        p.startNewSubPath(c.x, c.y - r); p.lineTo(c.x, c.y + r);
        break;

    case Glyph::star:
        ring(r);
        for (int i = 0; i < 4; ++i)
        {
            const float a = twoPi * (float) i / 8.0f;
            p.startNewSubPath(c.x - std::sin(a) * r * 0.78f, c.y + std::cos(a) * r * 0.78f);
            p.lineTo(c.x + std::sin(a) * r * 0.78f, c.y - std::cos(a) * r * 0.78f);
        }
        break;

    case Glyph::diamond:
        p.addRectangle(c.x - r * 0.86f, c.y - r * 0.86f, r * 1.72f, r * 1.72f);
        polygon(4, r * 0.86f, 0.0f);
        break;

    case Glyph::moon:
        p.addCentredArc(c.x, c.y, r, r, 0.0f, twoPi / 3.0f, twoPi * 7.0f / 6.0f, true);
        p.addCentredArc(c.x + r * 0.5f, c.y, r * 0.62f, r * 0.62f, 0.0f, twoPi * 0.4f, twoPi * 1.1f, true);
        break;

    case Glyph::bars:
        for (int line = -1; line <= 1; ++line)
        {
            const float y = c.y + (float) line * r * 0.6f;
            p.startNewSubPath(c.x - r, y);
            p.lineTo(c.x + r, y);
        }
        break;

    case Glyph::hexagon:
    default:
        polygon(6, r, 0.0f);
        g.fillEllipse(c.x - r * 0.18f, c.y - r * 0.18f, r * 0.36f, r * 0.36f);
        break;
    }

    g.strokePath(p, pen);
}

// Stable glyph choice for a panel title, so each module keeps its own sigil.
inline Glyph glyphForTitle(const juce::String& title)
{
    const auto upper = title.toUpperCase();
    if (upper.contains("OSC"))      return Glyph::sun;
    if (upper.contains("FILTER"))   return Glyph::triangle;
    if (upper.contains("VOICE"))    return Glyph::crossRing;
    if (upper.contains("ENV"))      return Glyph::moon;
    if (upper.contains("MODULAT"))  return Glyph::wave;
    if (upper.contains("MATRIX"))   return Glyph::diamond;
    if (upper.contains("MACRO"))    return Glyph::star;
    if (upper.contains("DIST"))     return Glyph::hexagon;
    if (upper.contains("CHORUS"))   return Glyph::wave;
    if (upper.contains("DELAY"))    return Glyph::bars;
    if (upper.contains("REVERB"))   return Glyph::eye;
    return (Glyph) (std::abs(title.hashCode()) % (int) Glyph::count);
}

// Engraved corner brackets: precision schematic frame motif.
inline void drawCornerBrackets(juce::Graphics& g, juce::Rectangle<float> r,
                               juce::Colour colour, float arm = 7.0f, float stroke = 1.0f)
{
    if (isHardwareSkin())   // clean moulded panels carry no corner marks
        return;
    arm = juce::jmin(arm, r.getWidth() * 0.25f, r.getHeight() * 0.25f);
    juce::Path p;
    p.startNewSubPath(r.getX(), r.getY() + arm);          p.lineTo(r.getX(), r.getY());          p.lineTo(r.getX() + arm, r.getY());
    p.startNewSubPath(r.getRight() - arm, r.getY());      p.lineTo(r.getRight(), r.getY());      p.lineTo(r.getRight(), r.getY() + arm);
    p.startNewSubPath(r.getRight(), r.getBottom() - arm); p.lineTo(r.getRight(), r.getBottom()); p.lineTo(r.getRight() - arm, r.getBottom());
    p.startNewSubPath(r.getX() + arm, r.getBottom());     p.lineTo(r.getX(), r.getBottom());     p.lineTo(r.getX(), r.getBottom() - arm);
    g.setColour(colour);
    g.strokePath(p, juce::PathStrokeType(stroke));
}

inline void drawOledScreen(juce::Graphics& g,
                           juce::Rectangle<float> bounds,
                           float cornerRadius = 3.0f,
                           juce::Colour borderTint = edge)
{
    if (isHardwareSkin())
    {
        // A display window recessed into its card, with only a faint tint of the module's colour on its rim
        HardwareSkin::drawWell(g, bounds, displayBg, 2.5f, borderTint.withMultipliedAlpha(0.30f));
        return;
    }
    cornerRadius = juce::jmin(cornerRadius, 2.0f);
    g.setColour(displayBg);
    g.fillRoundedRectangle(bounds, cornerRadius);

    // Subtle recessed inner scan-line bevel
    g.setColour(borderTint.withMultipliedAlpha(0.55f));
    g.drawRoundedRectangle(bounds.reduced(0.5f), cornerRadius, 1.0f);
    drawCornerBrackets(g, bounds.reduced(0.5f), borderTint.withMultipliedAlpha(1.45f), 5.0f, 1.0f);
}

// Switches (toggles, radio buttons) and tabs act when pressed, not when released, so the new state shows
// at once. A momentary action button still fires on release, where moving off it cancels the press.
inline void markAsTab(juce::Button& button)
{
    button.getProperties().set("switchTab", true);
}

inline void makeSwitchesRespondOnPress(juce::Component& root)
{
    if (auto* button = dynamic_cast<juce::Button*>(&root))
        if (button->getClickingTogglesState() || button->getRadioGroupId() != 0
            || (bool) button->getProperties().getWithDefault("switchTab", false))
            button->setTriggeredOnMouseDown(true);
    for (auto* child : root.getChildren())
        makeSwitchesRespondOnPress(*child);
}

// `top` drawn over an opaque `base`, as one opaque colour. The result looks the same, but an opaque fill
// is far cheaper to render than a translucent one (about 36x for a full window at 2x on macOS).
inline juce::Colour blendOver(juce::Colour base, juce::Colour top) noexcept
{
    return base.isOpaque() ? base.overlaidWith(top) : top;
}

inline juce::Colour modulePanelFill() noexcept
{
    return panel.withAlpha(isLightTheme ? 0.96f : 0.94f);
}

// A module panel as it looks on the flat background (opaque), or transparent for the theme whose
// backdrop shows through the panels. Pass it to blendOver for fills drawn on a page panel.
inline juce::Colour flatModulePanel() noexcept
{
    return blendOver(background, modulePanelFill());
}

// What lies under a module panel: unknown (blend the fill), the flat `background` (fill opaque),
// or a backdrop that already carries the fill (skip it)
enum class PanelBase { unknown, background, prefilled };

inline void drawModulePanel(juce::Graphics& g,
                            juce::Rectangle<float> bounds,
                            const juce::String& title,
                            juce::Colour accentColour,
                            float headerRightReserved = 0.0f,
                            PanelBase base = PanelBase::unknown)
{
    if (bounds.isEmpty())
        return;

    auto r = bounds.reduced(0.5f);
    if (isHardwareSkin())
    {
        // A soft rounded card on the chassis, marked by a short accent tab (and its title, if it has one)
        HardwareSkin::drawPlate(g, r, panel, background, (juce::uint32) (juce::roundToInt(r.getX()) * 31 + juce::roundToInt(r.getY())));
        HardwareSkin::drawPlateRim(g, r, true);
        if (title.isNotEmpty())
        {
            auto banner = r.withHeight(18.0f).reduced(10.0f, 1.0f).translated(0.0f, 1.0f);
            g.setColour(accentColour);
            g.fillRect(banner.getX(), banner.getCentreY() - 4.0f, 2.0f, 8.0f);
            g.setFont(juce::Font(juce::FontOptions(13.0f).withStyle("Bold")).withExtraKerningFactor(0.10f));
            g.setColour(textMuted);
            g.drawText(title.toUpperCase(), banner.withTrimmedLeft(9.0f).withTrimmedRight(headerRightReserved),
                       juce::Justification::centredLeft, true);
        }
        else
        {
            if (! accentColour.isTransparent())
            {
                g.setColour(accentColour.withAlpha(accentColour.getFloatAlpha() * 0.9f));
                g.fillRect(r.getX() + 10.0f, r.getY() + 1.0f, 20.0f, 1.5f);
            }
        }
        return;
    }
    if (base != PanelBase::prefilled)
    {
        g.setColour(base == PanelBase::background ? blendOver(background, modulePanelFill()) : modulePanelFill());
        g.fillRect(r);
    }

    // Crisp hardware faceplate outline
    g.setColour(edge.withAlpha(hardwareHeaderStyle ? 0.88f : 1.0f));
    g.drawRect(r, 1.0f);

    if (hardwareHeaderStyle)
    {
        if (title.isNotEmpty())
        {
            // Reference Image 2: high-contrast inverted faceplate header strip + semantic status LED
            auto banner = r.withHeight(18.0f).reduced(1.0f, 1.0f);
            g.setColour(headerFill);
            g.fillRect(banner);

            // Coloured semantic status bar along the left edge of the header strip
            g.setColour(accentColour);
            g.fillRect(banner.withWidth(4.0f));

            const auto font = juce::Font(juce::FontOptions(13.0f).withStyle("Bold")).withExtraKerningFactor(0.16f);
            g.setFont(font);
            g.setColour(headerText);

            if (headerRightReserved > 1.0f)
            {
                // Leave room on the right for embedded header controls (e.g. MOD MATRIX button)
                auto titleBox = banner.withTrimmedLeft(10.0f).withTrimmedRight(headerRightReserved + 6.0f);
                g.drawText(title.toUpperCase(), titleBox, juce::Justification::centredLeft, true);
            }
            else
            {
                const float ledD = 6.0f;
                const auto ledRect = juce::Rectangle<float>(banner.getRight() - 12.0f, banner.getCentreY() - ledD * 0.5f, ledD, ledD);
                g.setColour(accentColour);
                g.fillEllipse(ledRect);
                g.setColour(headerText.withAlpha(0.6f));
                g.drawEllipse(ledRect, 0.8f);

                g.setColour(headerText);
                g.drawText(title.toUpperCase(), banner.reduced(12.0f, 0.0f), juce::Justification::centred, true);
            }
        }
        else
        {
            // Modules whose own tab row names them get a crisp 2px semantic accent top bar + corner ticks
            g.setColour(accentColour.withAlpha(0.88f));
            g.fillRect(r.withHeight(2.0f).reduced(1.0f, 0.0f));
            drawCornerBrackets(g, r, edgeBright.withAlpha(0.75f), 7.0f, 1.0f);
        }
        return;
    }

    // Classic alchemical / engraved tribal line-art style (Original Dark, Kente Loom, Obsidian Gold)
    drawCornerBrackets(g, r, accentColour.withAlpha(0.85f), 9.0f, 1.25f);

    if (title.isNotEmpty())
    {
        drawGlyph(g, { r.getX() + 8.0f, r.getY() + 5.0f, 13.0f, 13.0f },
                  glyphForTitle(title), accentColour, 1.0f);

        const auto font = juce::Font(juce::FontOptions(13.5f).withStyle("Bold")).withExtraKerningFactor(0.12f);
        const auto textArea = juce::Rectangle<float>(r.getX() + 27.0f, r.getY() + 4.0f,
                                                     r.getWidth() - 36.0f - headerRightReserved, 16.0f);
        g.setColour(text.withAlpha(0.86f));
        g.setFont(font);
        g.drawText(title, textArea, juce::Justification::centredLeft, true);

        const float textW = juce::jmin(textArea.getWidth(), juce::GlyphArrangement::getStringWidth(font, title));
        const float lineX = textArea.getX() + textW + 8.0f;
        const float lineY = r.getY() + 12.0f;
        const float lineEnd = r.getRight() - 16.0f - headerRightReserved;
        if (lineEnd - lineX > 12.0f)
        {
            g.setColour(accentColour.withAlpha(0.28f));
            g.drawLine(lineX, lineY, lineEnd - 5.0f, lineY, 1.0f);
            juce::Path d;
            d.addQuadrilateral(lineEnd, lineY - 2.5f, lineEnd + 2.5f, lineY, lineEnd, lineY + 2.5f, lineEnd - 2.5f, lineY);
            g.setColour(accentColour.withAlpha(0.55f));
            g.strokePath(d, juce::PathStrokeType(0.9f));
        }
    }
}
}
