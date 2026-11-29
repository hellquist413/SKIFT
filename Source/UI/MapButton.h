#pragma once

#include <JuceHeader.h>

// A MAP toggle. A right-click belongs to its context menu (remove mappings), so it never toggles the button.
class MapButton final : public juce::TextButton
{
public:
    using juce::TextButton::TextButton;

    void mouseDown(const juce::MouseEvent& event) override
    {
        if (! event.mods.isPopupMenu())
            juce::TextButton::mouseDown(event);
    }

    void mouseDrag(const juce::MouseEvent& event) override
    {
        if (! event.mods.isPopupMenu())
            juce::TextButton::mouseDrag(event);
    }

    void mouseUp(const juce::MouseEvent& event) override
    {
        if (! event.mods.isPopupMenu())
            juce::TextButton::mouseUp(event);
    }
};
