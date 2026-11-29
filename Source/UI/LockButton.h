#pragma once

#include <JuceHeader.h>
#include "Theme.h"

class LockButton final : public juce::Button
{
public:
    explicit LockButton(juce::Colour lockedColourToUse = SynthUi::amber)
        : juce::Button("Preset lock"), lockedColour(lockedColourToUse)
    {
        setClickingTogglesState(true);
        setRepaintsOnMouseActivity(true);
        setWantsKeyboardFocus(false);
    }

    void setLockedColour(juce::Colour c) { lockedColour = c; repaint(); }

    // Keep the lock independently clickable inside its section button.
    void attachTo(juce::TextButton& tab)
    {
        constexpr int width = 20;
        if (getParentComponent() != &tab)
        {
            if (auto* previous = dynamic_cast<juce::TextButton*>(getParentComponent()))
                previous->getProperties().remove("textInsetRight");
            tab.getProperties().set("textInsetRight", width);
            tab.addAndMakeVisible(*this);
        }
        setBounds(tab.getLocalBounds().removeFromRight(width));
    }

    // The padlock glyph on its own, for locks that are painted inside another component
    static void drawPadlock(juce::Graphics& g, float iconCx, float iconCy, float iconSize, bool locked,
                            juce::Colour fg, juce::Colour holeCol = SynthUi::displayBg)
    {
        // Padlock body
        const float bodyW = iconSize * 0.82f;
        const float bodyH = iconSize * 0.56f;
        juce::Rectangle<float> body(iconCx - bodyW * 0.5f, iconCy - bodyH * 0.15f, bodyW, bodyH);

        // Padlock shackle arc
        const float shackleR = bodyW * 0.30f;
        const float shackleY = body.getY();
        const float stroke = iconSize < 9.0f ? 1.1f : 1.35f;
        juce::Path shackle;
        if (locked)
        {
            shackle.startNewSubPath(iconCx - shackleR, shackleY + 0.5f);
            shackle.lineTo(iconCx - shackleR, shackleY - shackleR * 0.85f);
            shackle.addCentredArc(iconCx, shackleY - shackleR * 0.85f, shackleR, shackleR,
                                  0.0f, -juce::MathConstants<float>::halfPi, juce::MathConstants<float>::halfPi, false);
            shackle.lineTo(iconCx + shackleR, shackleY + 0.5f);
        }
        else
        {
            // Open shackle lifted slightly up & right
            shackle.startNewSubPath(iconCx - shackleR, shackleY + 0.5f);
            shackle.lineTo(iconCx - shackleR, shackleY - shackleR * 1.15f);
            shackle.addCentredArc(iconCx, shackleY - shackleR * 1.15f, shackleR, shackleR,
                                  0.0f, -juce::MathConstants<float>::halfPi, juce::MathConstants<float>::halfPi * 0.85f, false);
        }

        g.setColour(fg);
        g.strokePath(shackle, juce::PathStrokeType(stroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        if (locked)
        {
            g.fillRoundedRectangle(body, 1.8f);
            g.setColour(holeCol);
            const float hole = iconSize < 9.0f ? 1.6f : 2.2f;
            g.fillEllipse(iconCx - hole * 0.5f, body.getCentreY() - hole * 0.5f, hole, hole);
        }
        else
        {
            g.drawRoundedRectangle(body, 1.8f, stroke * 0.92f);
        }
    }

    static juce::Colour hardwareLitColour(juce::Colour accent) noexcept
    {
        auto hue = accent.withAlpha(1.0f);
        if (hue.getSaturation() < 0.16f)
            hue = SynthUi::accent;
        return juce::Colour::fromHSV(hue.getHue(), juce::jmax(0.70f, hue.getSaturation()), 0.76f, 1.0f);
    }

    void paintButton(juce::Graphics& g, bool highlighted, bool down) override
    {
        const bool locked = getToggleState();
        auto* parentBtn = dynamic_cast<juce::TextButton*>(getParentComponent());
        const bool standalone = parentBtn == nullptr;
        const auto bounds = getLocalBounds().toFloat().reduced(0.5f);
        constexpr float corner = 2.0f;
        const auto face = bounds.withTrimmedBottom(1.0f);

        if (standalone)
        {
            // Match Studio Hardware soft keycap style used by Power / Tab / Toggle keys:
            // dark matte key when unlocked, solid lit accent key with crisp white icon when locked.
            g.setColour(juce::Colours::black.withAlpha(0.22f));
            g.fillRoundedRectangle(bounds.withTrimmedTop(1.0f), corner);

            if (locked)
            {
                const auto lit = hardwareLitColour(lockedColour);
                const float topMix = down ? 0.0f : (highlighted ? 0.12f : 0.06f);
                juce::ColourGradient fill(lit.interpolatedWith(juce::Colours::white, topMix), 0.0f, face.getY(),
                                          lit.withRotatedHue(0.02f).darker(0.16f), 0.0f, face.getBottom(), false);
                g.setGradientFill(fill);
                g.fillRoundedRectangle(face, corner);
                g.setColour(juce::Colours::white.withAlpha(0.10f));
                g.fillRect(face.getX() + corner, face.getY(), face.getWidth() - corner * 2.0f, 0.5f);

                drawPadlock(g, face.getCentreX(), face.getCentreY() + 0.5f,
                            juce::jmin(12.5f, face.getHeight() - 5.0f), true,
                            SynthUi::activeText, lit.darker(0.55f));
            }
            else
            {
                const auto base = down ? SynthUi::controlPressed : (highlighted ? SynthUi::controlHover : SynthUi::control);
                juce::ColourGradient fill(base.brighter(0.05f), 0.0f, face.getY(), base.darker(0.06f), 0.0f, face.getBottom(), false);
                g.setGradientFill(fill);
                g.fillRoundedRectangle(face, corner);
                g.setColour(juce::Colours::white.withAlpha(0.05f));
                g.fillRect(face.getX() + corner, face.getY(), face.getWidth() - corner * 2.0f, 0.5f);

                const auto fg = highlighted ? SynthUi::text : SynthUi::textMuted;
                drawPadlock(g, face.getCentreX(), face.getCentreY() + 0.5f,
                            juce::jmin(12.5f, face.getHeight() - 5.0f), false, fg);
            }
            return;
        }

        // Attached lock cap on the right edge of a parent TextButton (e.g. FX tab, FX-SEQ channel pill)
        const bool parentOn = parentBtn->getToggleState();
        const auto cap = face.withTrimmedLeft(0.5f);
        if (locked)
        {
            const auto lit = hardwareLitColour(lockedColour);
            const float topMix = down ? 0.0f : (highlighted ? 0.12f : 0.06f);
            juce::Path capPath;
            capPath.addRoundedRectangle(cap.getX(), cap.getY(), cap.getWidth(), cap.getHeight(),
                                        corner, corner, false, true, false, true);
            juce::ColourGradient fill(lit.interpolatedWith(juce::Colours::white, topMix), 0.0f, cap.getY(),
                                      lit.withRotatedHue(0.02f).darker(0.16f), 0.0f, cap.getBottom(), false);
            g.setGradientFill(fill);
            g.fillPath(capPath);
            g.setColour(juce::Colours::white.withAlpha(0.12f));
            g.fillRect(cap.getX(), cap.getY(), juce::jmax(0.0f, cap.getWidth() - corner), 0.5f);
            g.setColour(juce::Colours::black.withAlpha(0.32f));
            g.drawVerticalLine(0, cap.getY() + 1.0f, cap.getBottom() - 1.0f);

            drawPadlock(g, cap.getCentreX(), cap.getCentreY() + 0.5f,
                        juce::jmin(12.5f, cap.getHeight() - 5.0f), true,
                        SynthUi::activeText, lit.darker(0.55f));
        }
        else
        {
            if (highlighted || down)
            {
                juce::Path capPath;
                capPath.addRoundedRectangle(cap.getX(), cap.getY(), cap.getWidth(), cap.getHeight(),
                                            corner, corner, false, true, false, true);
                g.setColour(juce::Colours::white.withAlpha(down ? 0.12f : 0.07f));
                g.fillPath(capPath);
            }
            g.setColour(parentOn ? juce::Colours::white.withAlpha(0.22f) : SynthUi::edgeBright.withAlpha(0.45f));
            g.drawVerticalLine(0, cap.getY() + 2.0f, cap.getBottom() - 2.0f);

            const auto fg = parentOn ? SynthUi::activeText.withAlpha(highlighted ? 1.0f : 0.82f)
                                     : (highlighted ? SynthUi::text : SynthUi::textMuted);
            drawPadlock(g, cap.getCentreX(), cap.getCentreY() + 0.5f,
                        juce::jmin(12.5f, cap.getHeight() - 5.0f), false, fg);
        }
    }

private:
    juce::Colour lockedColour;
};
