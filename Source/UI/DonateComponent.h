#pragma once

#include <JuceHeader.h>
#include "Theme.h"
#include <functional>

// The header's DONATE key. A band of light sweeps across it once shortly after the synth is first opened
// and then every half hour, as a quiet reminder.
// The half hour is counted for the whole process, so reopening the plugin window does not restart it,
// and a sweep that falls due while the window is hidden waits until it shows again.
class DonateButton final : public juce::TextButton,
                           private juce::Timer
{
public:
    DonateButton() : juce::TextButton("DONATE")
    {
        startTimer(idleIntervalMs);
    }

    // Runs one sweep now and counts the next half hour from here
    void sweepNow()
    {
        nextSweepAt() = juce::Time::currentTimeMillis() + sweepIntervalMs;
        sweepStartedAt = juce::Time::getMillisecondCounterHiRes();
        position = 0.0f;
        startTimerHz(60);
        repaint();
    }

    void paintButton(juce::Graphics& g, bool highlighted, bool down) override
    {
        juce::TextButton::paintButton(g, highlighted, down);
        if (position < 0.0f || position > 1.0f)
            return;

        // A slanted band of light, just under half the key wide, crossing from left to right. It eases in and
        // out of its travel and fades at both ends, so it never pops.
        const auto face = getLocalBounds().toFloat().reduced(0.5f);
        juce::Graphics::ScopedSaveState state(g);
        juce::Path keyShape;
        keyShape.addRoundedRectangle(face, 2.0f);
        g.reduceClipRegion(keyShape);

        const float eased = position * position * (3.0f - 2.0f * position);
        const float bandW = face.getWidth() * 0.46f;
        const float slant = face.getHeight() * 0.55f;
        const float centre = face.getX() - bandW * 0.5f - slant + eased * (face.getWidth() + bandW + slant * 2.0f);
        const float strength = std::sin(juce::MathConstants<float>::pi * position);
        juce::ColourGradient band(juce::Colours::white.withAlpha(0.0f), centre - bandW * 0.5f - slant, face.getBottom(),
                                  juce::Colours::white.withAlpha(0.0f), centre + bandW * 0.5f + slant, face.getY(), false);
        band.addColour(0.5, juce::Colours::white.withAlpha(0.40f * strength));
        g.setGradientFill(band);
        g.fillRect(face);
    }

private:
    static constexpr int sweepIntervalMs = 30 * 60 * 1000;
    static constexpr int idleIntervalMs = 1000;        // how often the clock is looked at between sweeps
    static constexpr double sweepDurationMs = 1100.0;

    static constexpr int firstSweepDelayMs = 2500;

    static bool& firstSweepDone()
    {
        static bool done = false;
        return done;
    }

    static juce::int64& nextSweepAt()
    {
        static juce::int64 when = juce::Time::currentTimeMillis() + sweepIntervalMs;
        return when;
    }

    void timerCallback() override
    {
        if (position < 0.0f)
        {
            if (! isShowing())
                return;
            // Once per process, a few seconds after the synth is first shown; after that every half hour
            if (! firstSweepDone())
            {
                if (firstShownAt == 0)
                    firstShownAt = juce::Time::currentTimeMillis();
                else if (juce::Time::currentTimeMillis() - firstShownAt >= firstSweepDelayMs)
                {
                    firstSweepDone() = true;
                    sweepNow();
                }
                return;
            }
            if (juce::Time::currentTimeMillis() >= nextSweepAt())
                sweepNow();
            return;
        }

        const double elapsed = juce::Time::getMillisecondCounterHiRes() - sweepStartedAt;
        if (elapsed >= sweepDurationMs)
        {
            position = -1.0f;
            startTimer(idleIntervalMs);
        }
        else
        {
            position = (float) (elapsed / sweepDurationMs);
        }
        repaint();
    }

    float position { -1.0f };          // 0..1 while the band is on the key, negative when it is not
    double sweepStartedAt { 0.0 };
    juce::int64 firstShownAt { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(DonateButton)
};

// Floating modal overlay for supporting SKIFT development via PayPal.
class DonateComponent final : public juce::Component
{
public:
    static constexpr const char* kDonateUrl = "https://www.paypal.com/donate/?hosted_button_id=LLUK5MD27Y7VG";

    DonateComponent()
    {
        setTitle("Donate");
        setWantsKeyboardFocus(true);
        setOpaque(false);

        closeButton.setTitle("Close Donate Popup");
        closeButton.setTooltip("Close the donate window.");
        closeButton.onClick = [this]
        {
            if (onClose != nullptr)
                onClose();
        };
        addAndMakeVisible(closeButton);

        paypalButton.setTitle("Donate via PayPal");
        paypalButton.setTooltip("Open the PayPal donation page in your default web browser.");
        paypalButton.onClick = []
        {
            juce::URL(kDonateUrl).launchInDefaultBrowser();
        };
        addAndMakeVisible(paypalButton);

        applyTheme();
    }

    std::function<void()> onClose;

    void applyTheme()
    {
        closeButton.setColour(juce::TextButton::buttonColourId, SynthUi::control);
        closeButton.setColour(juce::TextButton::buttonOnColourId, SynthUi::coral.withAlpha(0.28f));
        closeButton.setColour(juce::TextButton::textColourOffId, SynthUi::text);
        closeButton.setColour(juce::TextButton::textColourOnId, SynthUi::coral.brighter(0.25f));

        // The one thing to press: lit, in the accent colour
        paypalButton.setColour(juce::TextButton::buttonColourId, SynthUi::control);
        paypalButton.setColour(juce::TextButton::buttonOnColourId, SynthUi::accent);
        paypalButton.setColour(juce::TextButton::textColourOffId, SynthUi::text);
        paypalButton.setColour(juce::TextButton::textColourOnId, juce::Colours::white);
        paypalButton.setToggleState(true, juce::dontSendNotification);
        repaint();
    }

    void paint(juce::Graphics& g) override
    {
        // Dimmed backdrop veil
        g.setColour(juce::Colours::black.withAlpha(SynthUi::isLightTheme ? 0.45f : 0.64f));
        g.fillRect(getLocalBounds());

        const auto cf = cardBounds.toFloat();
        if (cf.isEmpty())
            return;

        // A soft shadow under the card
        for (int layer = 0; layer < 6; ++layer)
        {
            g.setColour(juce::Colours::black.withAlpha(0.10f));
            g.fillRoundedRectangle(cf.translated(0.0f, 5.0f + (float) layer).expanded(2.0f + (float) layer * 2.0f), cornerRadius + (float) layer);
        }

        // The card: the same top-lit navy as the module cards, with a cool light from its top left
        g.setGradientFill(juce::ColourGradient(SynthUi::panel.brighter(0.07f), 0.0f, cf.getY(),
                                               SynthUi::panel.darker(0.24f), 0.0f, cf.getBottom(), false));
        g.fillRoundedRectangle(cf, cornerRadius);
        {
            juce::Graphics::ScopedSaveState state(g);
            juce::Path cardShape;
            cardShape.addRoundedRectangle(cf, cornerRadius);
            g.reduceClipRegion(cardShape);
            const juce::Colour tint(130, 150, 210);
            juce::FillType sheen(juce::ColourGradient(tint.withAlpha(0.10f), 0.0f, 0.0f, tint.withAlpha(0.0f), 0.62f, 0.0f, true));
            sheen.transform = juce::AffineTransform::scale(cf.getWidth() * 1.3f, cf.getHeight() * 0.9f).translated(cf.getX(), cf.getY());
            g.setFillType(sheen);
            g.fillRect(cf);
        }
        g.setColour(juce::Colours::white.withAlpha(0.09f));
        g.drawRoundedRectangle(cf.reduced(0.5f), cornerRadius, 1.0f);

        auto inner = cardBounds.reduced(paddingX, paddingY);

        // Top row: what this window is, with CLOSE on its right
        auto topRow = inner.removeFromTop(topRowH);
        g.setColour(SynthUi::textMuted);
        g.setFont(juce::Font(juce::FontOptions(13.5f).withStyle("Bold")).withExtraKerningFactor(0.12f));
        g.drawText("SUPPORT SKIFT", topRow.withTrimmedRight(80), juce::Justification::centredLeft, false);
        inner.removeFromTop(headlineGap);

        // The thanks, large
        {
            const juce::Font big(juce::FontOptions(31.0f).withStyle("Bold"));
            juce::AttributedString headline;
            headline.setJustification(juce::Justification::centred);
            headline.append("Thank you for downloading ", big, SynthUi::text);
            headline.append("SKIFT", big, SynthUi::accent.brighter(0.25f));
            headline.append("!", big, SynthUi::text);
            headline.draw(g, inner.removeFromTop(headlineH).toFloat());
        }
        inner.removeFromTop(bodyGap);

        // What a donation does
        g.setColour(SynthUi::text.withAlpha(0.80f));
        g.setFont(juce::FontOptions(16.0f));
        g.drawFittedText("If you enjoy it, your donation directly supports ongoing DSP research, "
                         "new presets and free updates.",
                         inner.removeFromTop(bodyH).reduced(42, 0), juce::Justification::centred, 3, 1.0f);   // narrowed: two even lines

        // Where the key leads
        g.setColour(SynthUi::textMuted.withAlpha(0.75f));
        g.setFont(juce::FontOptions(12.5f));
        g.drawText("paypal.com/donate  |  opens in your default browser",
                   cardBounds.reduced(paddingX, paddingY).removeFromBottom(footerH), juce::Justification::centred, false);
    }

    void resized() override
    {
        const int w = juce::jmin(560, getWidth() - 40);
        const int h = juce::jmin(paddingY * 2 + topRowH + headlineGap + headlineH + bodyGap + bodyH + keyGap + keyH + footerGap + footerH,
                                 getHeight() - 40);
        cardBounds = getLocalBounds().withSizeKeepingCentre(w, h);

        auto inner = cardBounds.reduced(paddingX, paddingY);
        closeButton.setBounds(inner.removeFromTop(topRowH).removeFromRight(68).withSizeKeepingCentre(68, 22));

        auto keyRow = inner.removeFromBottom(footerH + footerGap + keyH).removeFromTop(keyH);
        paypalButton.setBounds(keyRow.withSizeKeepingCentre(juce::jmin(300, keyRow.getWidth()), keyH));
    }

    void mouseDown(const juce::MouseEvent& event) override
    {
        if (! cardBounds.contains(event.getPosition()) && onClose != nullptr)
            onClose();
    }

    bool keyPressed(const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress::escapeKey && onClose != nullptr)
        {
            onClose();
            return true;
        }
        return false;
    }

private:
    static constexpr float cornerRadius = 7.0f;
    static constexpr int paddingX = 28, paddingY = 22;
    static constexpr int topRowH = 24, headlineGap = 20, headlineH = 44, bodyGap = 8, bodyH = 46;
    static constexpr int keyGap = 18, keyH = 42, footerGap = 10, footerH = 16;

    juce::Rectangle<int> cardBounds;
    juce::TextButton closeButton  { "CLOSE" };
    juce::TextButton paypalButton { "DONATE VIA PAYPAL" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(DonateComponent)
};
