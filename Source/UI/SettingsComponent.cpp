#include "SettingsComponent.h"
#include <cmath>

SettingsComponent::SettingsComponent()
{
    setTitle("Settings");
    setWantsKeyboardFocus(true);
    setOpaque(false);

    closeButton.setTitle("Close Settings");
    closeButton.setTooltip("Close the settings panel.");
    closeButton.onClick = [this]
    {
        if (onClose != nullptr)
            onClose();
    };
    addAndMakeVisible(closeButton);

    auto initToggle = [this](juce::TextButton& btn, const juce::String& tooltip, std::function<void(bool)> onToggle)
    {
        btn.setClickingTogglesState(true);
        btn.setTooltip(tooltip);
        btn.onClick = [this, &btn, cb = std::move(onToggle)]
        {
            if (cb != nullptr)
                cb(btn.getToggleState());
            SynthUi::savePreferences();
            if (onThemeOrStyleChanged != nullptr)
                onThemeOrStyleChanged();
            repaint();
        };
        addAndMakeVisible(btn);
    };

    initToggle(headerStyleToggle, "Toggle inverted high-contrast hardware section header strips.",
               [](bool on) { SynthUi::hardwareHeaderStyle = on; ++SynthUi::themeVersion; });
    initToggle(ecoToggle, "Reduce animation rate to 20 FPS, pause scopes, and turn off the light effects to save CPU/GPU.",
               [this](bool on)
               {
                   UiFrameRate::eco.store(on, std::memory_order_relaxed);
                   if (onEcoChanged != nullptr)
                       onEcoChanged(on);
               });
    initToggle(multiCoreToggle, "Render the voices on several CPU cores. Helps a heavy patch in a host that runs each plugin on one core; a host that already spreads plugins over the cores may do better with it off.",
               [this](bool on)
               {
                   VoiceRenderPool::wanted().store(on, std::memory_order_relaxed);
                   if (onMultiCoreChanged != nullptr)
                       onMultiCoreChanged();
               });
    initToggle(tooltipsToggle, "Show hover tooltips on knobs, buttons, and sequencer lanes.",
               [](bool on) { SynthUi::showTooltips = on; });
    initToggle(updatesToggle, "Look for a newer SKIFT release on GitHub once a day. Sends nothing about you; takes effect the next time SKIFT starts.",
               [](bool on) { SynthUi::checkForUpdates = on; });
    initToggle(christmasToggle, "Christmas theme: the hardware weathered outdoors, with moss in the gaps, a little snow, a string of lamps and gingerbread. On by itself from 1 December to 15 January; turned off, it stays off until the season ends.",
               [](bool on)
               {
                   SynthUi::setChristmasWanted(on);
                   SynthUi::applyChosenTheme();
               });

    auto initZoomBtn = [this](juce::TextButton& btn, int percent, const juce::String& tip)
    {
        btn.setClickingTogglesState(false);
        btn.setTitle("Zoom " + juce::String(percent) + "%");
        SynthUi::markAsTab(btn);
        btn.setTooltip(tip);
        btn.onClick = [this, percent]
        {
            setCurrentZoomPercent(percent);
            SynthUi::uiZoomPercent = percent;
            SynthUi::savePreferences();
            if (onZoomPresetSelected != nullptr)
                onZoomPresetSelected(percent);
        };
        addAndMakeVisible(btn);
    };
    initZoomBtn(zoom50Button,  50,  "Scale the synth window to 50% (compact).");
    initZoomBtn(zoom75Button,  75,  "Scale the synth window to 75% (medium).");
    initZoomBtn(zoom100Button, 100, "Scale the synth window to 100% (native).");
    initZoomBtn(zoom125Button, 125, "Scale the synth window to 125% (large).");
    initZoomBtn(zoom150Button, 150, "Scale the synth window to 150% (extra large).");

    syncFromState();
    applyTheme();
}

void SettingsComponent::setCurrentZoomPercent(int percent)
{
    currentZoomPercent = percent;
    zoom50Button.setToggleState(std::abs(percent - 50) <= 2, juce::dontSendNotification);
    zoom75Button.setToggleState(std::abs(percent - 75) <= 2, juce::dontSendNotification);
    zoom100Button.setToggleState(std::abs(percent - 100) <= 2, juce::dontSendNotification);
    zoom125Button.setToggleState(std::abs(percent - 125) <= 2, juce::dontSendNotification);
    zoom150Button.setToggleState(std::abs(percent - 150) <= 2, juce::dontSendNotification);
    repaint();
}

void SettingsComponent::syncFromState()
{
    headerStyleToggle.setToggleState(SynthUi::hardwareHeaderStyle, juce::dontSendNotification);
    ecoToggle.setToggleState(UiFrameRate::eco.load(std::memory_order_relaxed), juce::dontSendNotification);
    multiCoreToggle.setToggleState(VoiceRenderPool::wanted().load(std::memory_order_relaxed), juce::dontSendNotification);
    tooltipsToggle.setToggleState(SynthUi::showTooltips, juce::dontSendNotification);
    updatesToggle.setToggleState(SynthUi::checkForUpdates, juce::dontSendNotification);
    christmasToggle.setToggleState(SynthUi::shownTheme() == SynthUi::ThemeId::christmas, juce::dontSendNotification);
    setCurrentZoomPercent(SynthUi::uiZoomPercent);
    repaint();
}

void SettingsComponent::applyTheme()
{
    auto styleBtn = [](juce::TextButton& b, juce::Colour accentCol)
    {
        b.setColour(juce::TextButton::buttonColourId, SynthUi::control);
        b.setColour(juce::TextButton::buttonOnColourId, accentCol.withAlpha(SynthUi::isLightTheme ? 0.24f : 0.28f));
        b.setColour(juce::TextButton::textColourOffId, SynthUi::textMuted);
        b.setColour(juce::TextButton::textColourOnId, SynthUi::isLightTheme ? accentCol.darker(0.35f) : accentCol.brighter(0.30f));
    };

    styleBtn(closeButton, SynthUi::coral);
    closeButton.setColour(juce::TextButton::textColourOffId, SynthUi::text);
    styleBtn(zoom50Button,  SynthUi::accent);
    styleBtn(zoom75Button,  SynthUi::accent);
    styleBtn(zoom100Button, SynthUi::accent);
    styleBtn(zoom125Button, SynthUi::accent);
    styleBtn(zoom150Button, SynthUi::accent);
    styleBtn(headerStyleToggle, SynthUi::azure);
    styleBtn(ecoToggle, SynthUi::emerald);
    styleBtn(multiCoreToggle, SynthUi::amber);
    styleBtn(tooltipsToggle, SynthUi::violet);
    styleBtn(updatesToggle, SynthUi::accent);
    styleBtn(christmasToggle, SynthUi::coral);
    repaint();
}

void SettingsComponent::paint(juce::Graphics& g)
{
    // Dimmed modal veil over the synth body
    g.fillAll(juce::Colours::black.withAlpha(0.62f));

    if (cardBounds.isEmpty())
        return;

    const auto card = cardBounds.toFloat();
    g.setColour(SynthUi::panel);
    g.fillRoundedRectangle(card, 4.0f);
    g.setColour(SynthUi::edgeBright);
    g.drawRoundedRectangle(card.reduced(0.5f), 4.0f, 1.2f);
    SynthUi::drawCornerBrackets(g, card.reduced(1.0f), SynthUi::accent, 10.0f, 1.4f);

    // Header strip
    auto hdr = card.withHeight(34.0f).reduced(1.0f, 1.0f);
    g.setColour(SynthUi::hardwareHeaderStyle ? SynthUi::headerFill : SynthUi::panelRaised);
    g.fillRect(hdr);
    g.setColour(SynthUi::accent);
    g.fillRect(hdr.withWidth(5.0f));

    g.setColour(SynthUi::hardwareHeaderStyle ? SynthUi::headerText : SynthUi::text);
    g.setFont(juce::Font(juce::FontOptions(13.0f).withStyle("Bold")).withExtraKerningFactor(0.12f));
    g.drawText("SETTINGS  //  STUDIO HARDWARE INTERFACE", hdr.reduced(16.0f, 0.0f).withTrimmedRight(80.0f),
               juce::Justification::centredLeft, false);

    // Section heading: Window Zoom Presets
    if (! zoomBounds.isEmpty())
    {
        const auto zoomHdr = juce::Rectangle<float>((float) zoomBounds.getX(), (float) zoomBounds.getY() - 20.0f,
                                                    (float) zoomBounds.getWidth(), 16.0f);
        g.setColour(SynthUi::textMuted);
        g.setFont(juce::Font(juce::FontOptions(10.5f).withStyle("Bold")).withExtraKerningFactor(0.10f));
        g.drawText("WINDOW ZOOM  (" + juce::String(currentZoomPercent) + "%)", zoomHdr, juce::Justification::centredLeft, false);
    }

    // Section heading: Hardware Faceplate & Performance Options
    if (! optionsBounds.isEmpty())
    {
        const auto optHdr = juce::Rectangle<float>((float) optionsBounds.getX(), (float) optionsBounds.getY() - 20.0f,
                                                   (float) optionsBounds.getWidth(), 16.0f);
        g.setColour(SynthUi::textMuted);
        g.setFont(juce::Font(juce::FontOptions(10.5f).withStyle("Bold")).withExtraKerningFactor(0.10f));
        g.drawText("HARDWARE STYLE & PERFORMANCE", optHdr, juce::Justification::centredLeft, false);
    }

    // Semantic Status Colour Legend
    if (! legendBounds.isEmpty())
    {
        auto leg = legendBounds.toFloat();
        g.setColour(SynthUi::panelRaised.withAlpha(0.75f));
        g.fillRoundedRectangle(leg, 3.0f);
        g.setColour(SynthUi::edge);
        g.drawRoundedRectangle(leg.reduced(0.5f), 3.0f, 1.0f);

        auto row = leg.reduced(12.0f, 6.0f);
        g.setColour(SynthUi::textMuted);
        g.setFont(juce::Font(juce::FontOptions(9.5f).withStyle("Bold")).withExtraKerningFactor(0.08f));
        g.drawText("STATUS COLOURS:", row.removeFromLeft(112.0f), juce::Justification::centredLeft, false);

        struct LegendItem { const char* label; juce::Colour col; };
        const std::array<LegendItem, 6> items {{
            { "OSC / PRIMARY", SynthUi::accent },
            { "FILTER / SOLO", SynthUi::amber },
            { "ACTIVE / LFO",  SynthUi::emerald },
            { "BYPASS / CLIP", SynthUi::coral },
            { "MOD / REVERB",  SynthUi::violet },
            { "ECHO / FLOW",   SynthUi::azure }
        }};
        const float itemW = row.getWidth() / (float) items.size();
        g.setFont(juce::Font(juce::FontOptions(9.5f).withStyle("Bold")));
        for (int i = 0; i < (int) items.size(); ++i)
        {
            auto cell = row.removeFromLeft(itemW);
            const auto dot = juce::Rectangle<float>(cell.getX(), cell.getCentreY() - 4.0f, 8.0f, 8.0f);
            g.setColour(items[(size_t) i].col);
            g.fillEllipse(dot);
            g.setColour(SynthUi::text);
            g.drawText(items[(size_t) i].label, cell.withTrimmedLeft(12.0f), juce::Justification::centredLeft, true);
        }
    }
}

void SettingsComponent::resized()
{
    const int cardW = juce::jmin(760, getWidth() - 48);
    const int cardH = juce::jmin(228, getHeight() - 36);
    cardBounds = getLocalBounds().withSizeKeepingCentre(cardW, cardH);

    closeButton.setBounds(cardBounds.getRight() - 74, cardBounds.getY() + 6, 66, 22);

    auto body = cardBounds.reduced(18, 14);
    body.removeFromTop(50); // Header strip + Window Zoom heading

    const int btnGap = 10;

    zoomBounds = body.removeFromTop(30);
    {
        auto zoomRow = zoomBounds;
        std::array<juce::TextButton*, 5> zoomBtns {
            &zoom50Button, &zoom75Button, &zoom100Button, &zoom125Button, &zoom150Button
        };
        const int zGap = 8;
        const int zw = (zoomRow.getWidth() - zGap * 4) / 5;
        for (int i = 0; i < (int) zoomBtns.size(); ++i)
        {
            if (i == (int) zoomBtns.size() - 1)
                zoomBtns[(size_t) i]->setBounds(zoomRow);
            else
            {
                zoomBtns[(size_t) i]->setBounds(zoomRow.removeFromLeft(zw));
                zoomRow.removeFromLeft(zGap);
            }
        }
    }

    body.removeFromTop(26); // Space for "HARDWARE STYLE & PERFORMANCE" label
    optionsBounds = body.removeFromTop(30);
    auto optRow = optionsBounds;
    std::array<juce::TextButton*, 6> toggles {
        &headerStyleToggle, &ecoToggle, &multiCoreToggle, &tooltipsToggle, &updatesToggle, &christmasToggle
    };
    const int btnW = (optRow.getWidth() - btnGap * ((int) toggles.size() - 1)) / (int) toggles.size();
    for (int i = 0; i < (int) toggles.size(); ++i)
    {
        toggles[(size_t) i]->setBounds(optRow.removeFromLeft(btnW));
        optRow.removeFromLeft(btnGap);
    }

    body.removeFromTop(14);
    legendBounds = body.removeFromTop(32);
}

juce::String SettingsComponent::getTooltip()
{
    const auto pos = getMouseXYRelative();
    if (! cardBounds.contains(pos))
        return "Click outside the settings panel to close it.";
    if (legendBounds.contains(pos))
        return "Colour key: primary osc, filter, active/LFO, clip/bypass, modulation, and signal flow.";
    return {};
}

void SettingsComponent::mouseDown(const juce::MouseEvent& event)
{
    const auto pos = event.getPosition();
    if (! cardBounds.contains(pos))
    {
        if (onClose != nullptr)
            onClose();
    }
}

bool SettingsComponent::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        if (onClose != nullptr)
            onClose();
        return true;
    }
    return false;
}
