#pragma once

#include <JuceHeader.h>
#include "Theme.h"
#include "UiFrameRate.h"
#include <array>
#include <functional>

// Modal settings overlay for switching visual themes, hardware faceplate options, and UI performance.
class SettingsComponent final : public juce::Component,
                                public juce::TooltipClient
{
public:
    SettingsComponent();

    std::function<void()> onThemeOrStyleChanged;
    std::function<void(bool)> onEcoChanged;
    std::function<void()> onMultiCoreChanged;
    std::function<void(int)> onZoomPresetSelected;
    std::function<void()> onClose;

    void applyTheme();
    void syncFromState();
    void setCurrentZoomPercent(int percent);

    juce::String getTooltip() override;
    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& event) override;
    bool keyPressed(const juce::KeyPress& key) override;

private:
    juce::Rectangle<int> cardBounds;
    juce::Rectangle<int> zoomBounds;
    juce::Rectangle<int> optionsBounds;
    juce::Rectangle<int> legendBounds;
    int currentZoomPercent { 100 };

    juce::TextButton closeButton       { "CLOSE" };
    juce::TextButton zoom50Button      { "50%" };
    juce::TextButton zoom75Button      { "75%" };
    juce::TextButton zoom100Button     { "100%" };
    juce::TextButton zoom125Button     { "125%" };
    juce::TextButton zoom150Button     { "150%" };
    juce::TextButton headerStyleToggle { "HARDWARE HEADERS" };
    juce::TextButton ecoToggle         { "ECO MODE (20 FPS)" };
    juce::TextButton multiCoreToggle   { "MULTI-CORE" };
    juce::TextButton tooltipsToggle    { "TOOLTIPS" };
    juce::TextButton updatesToggle     { "UPDATE CHECK" };
    juce::TextButton christmasToggle   { "CHRISTMAS" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SettingsComponent)
};
