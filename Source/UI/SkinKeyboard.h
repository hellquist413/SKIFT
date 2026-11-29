#pragma once

#include <JuceHeader.h>
#include "Theme.h"

// The on-screen keyboard. On the Studio Hardware theme the keys are drawn dark, with soft gradients, and a
// played key lights up; every other theme keeps the stock drawing.
class SkinKeyboard final : public juce::MidiKeyboardComponent
{
public:
    using juce::MidiKeyboardComponent::MidiKeyboardComponent;

    void drawWhiteNote(int midiNoteNumber, juce::Graphics& g, juce::Rectangle<float> area,
                       bool isDown, bool isOver, juce::Colour lineColour, juce::Colour textColour) override
    {
        if (! SynthUi::isHardwareSkin())
        {
            juce::MidiKeyboardComponent::drawWhiteNote(midiNoteNumber, g, area, isDown, isOver, lineColour, textColour);
            return;
        }

        const auto key = area.withTrimmedLeft(1.0f);
        if (isDown)
        {
            // Lit from the top: bright where the key meets the panel, deeper towards the player
            juce::ColourGradient lit(SynthUi::accent.interpolatedWith(juce::Colours::white, 0.55f), 0.0f, key.getY(),
                                     SynthUi::accent.darker(0.35f), 0.0f, key.getBottom(), false);
            lit.addColour(0.35, SynthUi::accent);
            g.setGradientFill(lit);
        }
        else
        {
            juce::ColourGradient body(juce::Colour(isOver ? 0xff262b52 : 0xff1c2040), 0.0f, key.getY(),
                                      juce::Colour(isOver ? 0xff363d74 : 0xff2b3162), 0.0f, key.getBottom(), false);
            g.setGradientFill(body);
        }
        g.fillRect(key);
        g.setColour(juce::Colour(0xff090a10));
        g.fillRect(area.withWidth(1.0f));
        if (midiNoteNumber == getRangeEnd())
            g.fillRect(area.withLeft(area.getRight() - 1.0f));

        if (const auto text = getWhiteNoteText(midiNoteNumber); text.isNotEmpty())
        {
            g.setColour(isDown ? juce::Colours::white : textColour);
            g.setFont(juce::FontOptions(juce::jmin(11.0f, getKeyWidth() * 0.85f)));
            g.drawText(text, key.withTrimmedBottom(2.0f), juce::Justification::centredBottom, false);
        }
    }

    void drawBlackNote(int midiNoteNumber, juce::Graphics& g, juce::Rectangle<float> area,
                       bool isDown, bool isOver, juce::Colour noteFillColour) override
    {
        if (! SynthUi::isHardwareSkin())
        {
            juce::MidiKeyboardComponent::drawBlackNote(midiNoteNumber, g, area, isDown, isOver, noteFillColour);
            return;
        }

        if (isDown)
        {
            juce::ColourGradient lit(SynthUi::accent.interpolatedWith(juce::Colours::white, 0.35f), 0.0f, area.getY(),
                                     SynthUi::accent.darker(0.55f), 0.0f, area.getBottom(), false);
            g.setGradientFill(lit);
        }
        else
        {
            juce::ColourGradient body(juce::Colour(isOver ? 0xff14162a : 0xff0b0c16), 0.0f, area.getY(),
                                      juce::Colour(isOver ? 0xff1c1f3a : 0xff11132a), 0.0f, area.getBottom(), false);
            g.setGradientFill(body);
        }
        g.fillRect(area);
        // A soft lip along the front edge
        g.setColour(juce::Colours::white.withAlpha(isDown ? 0.25f : 0.07f));
        g.fillRect(area.withTop(area.getBottom() - 2.0f).reduced(1.0f, 0.0f));
    }
};
