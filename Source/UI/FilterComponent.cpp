#include "FilterComponent.h"
#include "UiFrameRate.h"
#include "Theme.h"
#include <cmath>
#include <limits>

FilterComponent::FilterComponent(juce::AudioProcessorValueTreeState& apvts,
                                 juce::String filterTypeId,
                                 juce::String slopeId,
                                 juce::String cutoffId,
                                 juce::String resId,
                                 juce::String envDepthId,
                                 juce::String driveId,
                                 juce::String fatId,
                                 juce::String keytrackId,
                                 juce::String velId,
                                 juce::String displayName,
                                 juce::String enableId)
    : apvts(apvts),
      paramIdType(std::move(filterTypeId)),
      paramIdSlope(std::move(slopeId)),
      paramIdCutoff(std::move(cutoffId)),
      paramIdRes(std::move(resId)),
      paramIdEnv(std::move(envDepthId)),
      paramIdDrive(std::move(driveId)),
      paramIdFat(std::move(fatId)),
      paramIdKeytrack(std::move(keytrackId)),
      paramIdVel(std::move(velId)),
      filterName(std::move(displayName)),
      shortBadge(filterName.contains("2") ? "F2" : "F1")
{
    if (enableId.isNotEmpty() && apvts.getParameter(enableId) != nullptr)
    {
        hasEnableControl = true;
        enableToggle.setClickingTogglesState(true);
        enableToggle.setButtonText(shortBadge);
        enableToggle.setTitle(filterName + " Enable");
        enableToggle.setDescription(enableId);
        enableToggle.setTooltip("Bypass or engage " + filterName + ".");
        enableToggle.getProperties().set("mapButton", true);
        enableToggle.setColour(juce::TextButton::buttonColourId, SynthUi::control);
        enableToggle.setColour(juce::TextButton::buttonOnColourId, SynthUi::amber.withAlpha(0.28f));
        enableToggle.setColour(juce::TextButton::textColourOffId, SynthUi::textDim);
        enableToggle.setColour(juce::TextButton::textColourOnId, SynthUi::amber.brighter(0.25f));
        enableToggle.getProperties().set("moduleSwitch", true);
        enableToggle.onStateChange = [this]
        {
            SynthUi::setModuleOff(*this, ! enableToggle.getToggleState());
            repaint();
        };
        addAndMakeVisible(enableToggle);
        enableAttachment = std::make_unique<ButtonAttachment>(apvts, enableId, enableToggle);
    }

    MultiFilter::populateGroupedComboBox(filterTypeSelector);
    filterTypeSelector.setName(filterName + " Type");
    filterTypeSelector.setTitle(filterName + " Model");
    filterTypeSelector.setDescription(paramIdType);
    filterTypeSelector.setTooltip("Choose the filter circuit model and response.");
    filterTypeSelector.getProperties().set("compactComboFont", true);
    filterTypeSelector.setJustificationType(juce::Justification::centred);
    addAndMakeVisible(filterTypeSelector);
    filterTypeAttachment = MultiFilter::attachGroupedComboBox(apvts, paramIdType, filterTypeSelector, [this]
    {
        updateGraph();
        repaint();
    });

    // Listed from gentle to steep; each item's id is its parameter choice + 1
    for (const int choice : { 2, 0, 3, 1, 4, 5 })
        filterSlopeSelector.addItem(MultiFilter::getSlopeNames()[choice], choice + 1);
    filterSlopeSelector.setName(filterName + " Slope");
    filterSlopeSelector.setTitle(filterName + " Slope");
    filterSlopeSelector.setDescription(paramIdSlope);
    filterSlopeSelector.setTooltip("Choose the filter roll-off slope in dB/oct.");
    filterSlopeSelector.getProperties().set("compactComboFont", true);
    filterSlopeSelector.setJustificationType(juce::Justification::centred);
    addAndMakeVisible(filterSlopeSelector);
    if (auto* slopeParam = apvts.getParameter(paramIdSlope))
        filterSlopeAttachment = std::make_unique<juce::ParameterAttachment>(*slopeParam, [this](float value)
        {
            filterSlopeSelector.setSelectedId(juce::roundToInt(value) + 1, juce::dontSendNotification);
            updateGraph();
            repaint();
        });

    setupKnob(cutoffSlider,   cutoffLabel,   paramIdCutoff,   filterName + " Cutoff",    SynthUi::amber,  "Set the cutoff frequency.", cutoffAttachment);
    setupKnob(resSlider,      resLabel,      paramIdRes,      filterName + " Resonance", SynthUi::amber,  "Emphasise frequencies around the cutoff.", resAttachment);
    setupKnob(envSlider,      envLabel,      paramIdEnv,      filterName + " Env Depth", SynthUi::amber,  "Set how far the filter envelope moves the cutoff.", envAttachment);
    setupKnob(driveSlider,    driveLabel,    paramIdDrive,    filterName + " Drive",     SynthUi::coral,  "Drive the filter input into saturation.", driveAttachment);
    setupKnob(fatSlider,      fatLabel,      paramIdFat,      filterName + " Fat",       SynthUi::amber.interpolatedWith(SynthUi::coral, 0.35f), "Add low-end weight and saturation.", fatAttachment);
    setupKnob(keytrackSlider, keytrackLabel, paramIdKeytrack, filterName + " Keytrack",  SynthUi::accent, "Set how closely the cutoff follows note pitch.", keytrackAttachment);
    setupKnob(velSlider,      velLabel,      paramIdVel,      filterName + " Velocity",  SynthUi::violet, "Set how strongly note velocity affects the cutoff.", velAttachment);

    cutoffSlider.onValueChange = [this]
    {
        if (! displayingLiveCutoff)
            displayCutoffHz = (float) cutoffSlider.getValue();
        updateReadouts();
        updateGraph();
        repaint();
    };
    resSlider.onValueChange = [this]
    {
        updateReadouts();
        updateGraph();
        repaint();
    };
    fatSlider.onValueChange = [this]
    {
        updateReadouts();
        updateGraph();
        repaint();
    };
    envSlider.onValueChange      = [this] { updateReadouts(); };
    driveSlider.onValueChange    = [this] { updateReadouts(); };
    keytrackSlider.onValueChange = [this] { updateReadouts(); };
    velSlider.onValueChange      = [this] { updateReadouts(); };

    filterSlopeSelector.onChange = [this]
    {
        if (filterSlopeAttachment != nullptr && filterSlopeSelector.getSelectedId() > 0)
            filterSlopeAttachment->setValueAsCompleteGesture((float) (filterSlopeSelector.getSelectedId() - 1));
        updateGraph();
        repaint();
    };
    if (filterSlopeAttachment != nullptr)
        filterSlopeAttachment->sendInitialUpdate();

    displayCutoffHz = (float) cutoffSlider.getValue();
    applyTheme();
    updateReadouts();
    updateGraph();
}

FilterComponent::~FilterComponent()
{
    stopTimer();
}

juce::String FilterComponent::getTooltip()
{
    return graphBounds.contains(getMouseXYRelative())
        ? filterName + " frequency response. The curve follows the filter cutoff and resonance." : juce::String();
}

void FilterComponent::applyTheme()
{
    if (hasEnableControl)
    {
        enableToggle.setColour(juce::TextButton::buttonColourId, SynthUi::control);
        enableToggle.setColour(juce::TextButton::buttonOnColourId, SynthUi::amber.withAlpha(0.28f));
        enableToggle.setColour(juce::TextButton::textColourOffId, SynthUi::textDim);
        enableToggle.setColour(juce::TextButton::textColourOnId,
                               SynthUi::isLightTheme ? SynthUi::amber.darker(0.35f) : SynthUi::amber.brighter(0.25f));
    }

    const auto updateKnob = [](juce::Slider& slider, juce::Label& label, juce::Colour col)
    {
        slider.setColour(juce::Slider::rotarySliderFillColourId, col);
        label.setColour(juce::Label::textColourId, SynthUi::textMuted);
    };

    updateKnob(cutoffSlider,   cutoffLabel,   SynthUi::amber);
    updateKnob(resSlider,      resLabel,      SynthUi::amber);
    updateKnob(envSlider,      envLabel,      SynthUi::amber);
    updateKnob(driveSlider,    driveLabel,    SynthUi::coral);
    updateKnob(fatSlider,      fatLabel,      SynthUi::amber.interpolatedWith(SynthUi::coral, 0.35f));
    updateKnob(keytrackSlider, keytrackLabel, SynthUi::accent);
    updateKnob(velSlider,      velLabel,      SynthUi::violet);

    repaint();
}

void FilterComponent::setupKnob(juce::Slider& slider,
                                juce::Label& label,
                                const juce::String& paramId,
                                const juce::String& accessibleTitle,
                                juce::Colour accentColour,
                                const char* help,
                                std::unique_ptr<SliderAttachment>& attachment)
{
    slider.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    slider.setName(accessibleTitle);
    slider.setTitle(accessibleTitle);
    slider.setTooltip(help);
    label.setTitle(accessibleTitle);
    label.setTooltip(help);
    slider.setDescription(paramId);
    slider.setColour(juce::Slider::rotarySliderFillColourId, accentColour);
    addAndMakeVisible(slider);

    if (paramId.isNotEmpty() && apvts.getParameter(paramId) != nullptr)
        attachment = std::make_unique<SliderAttachment>(apvts, paramId, slider);

    label.setJustificationType(juce::Justification::centred);
    label.setFont(juce::FontOptions(13.5f));
    label.setMinimumHorizontalScale(0.55f);
    label.setColour(juce::Label::textColourId, SynthUi::textMuted);
    label.getProperties().set("stackedReadout", true);
    addAndMakeVisible(label);
}

void FilterComponent::setLiveCutoffProvider(std::function<float()> provider)
{
    liveCutoffProvider = std::move(provider);
    startTimerHz(30);
}

void FilterComponent::timerCallback()
{
    if (! isShowing() || ! UiFrameRate::tick(frameTick))
        return;
    const float liveCutoff = liveCutoffProvider != nullptr
        ? liveCutoffProvider()
        : std::numeric_limits<float>::quiet_NaN();
    const bool hasLiveCutoff = std::isfinite(liveCutoff);
    const float targetCutoff = hasLiveCutoff
        ? juce::jlimit(20.0f, 20000.0f, liveCutoff)
        : (float) cutoffSlider.getValue();

    if (std::abs(targetCutoff - displayCutoffHz) <= juce::jmax(0.5f, targetCutoff * 0.001f)
        && hasLiveCutoff == displayingLiveCutoff)
        return;

    displayCutoffHz = targetCutoff;
    displayingLiveCutoff = hasLiveCutoff;
    updateGraph();
    repaint(graphBounds);
}

void FilterComponent::paint(juce::Graphics& g)
{
    const bool enabled = ! hasEnableControl || enableToggle.getToggleState();
    auto cardBounds = getLocalBounds().toFloat().reduced(0.5f);

    if (SynthUi::isHardwareSkin())
    {
        HardwareSkin::drawPlate(g, cardBounds, enabled ? SynthUi::panel : SynthUi::panel.darker(0.30f), SynthUi::background,
                                2000u + (juce::uint32) getX());
        HardwareSkin::drawPlateRim(g, cardBounds, enabled);
        // Marker centred over the on/off button: lit only while the filter is on
        const auto power = (hasEnableControl ? enableToggle.getBounds() : headerBadgeBounds).toFloat();
        const float markerW = juce::jmin(20.0f, power.getWidth() - 6.0f);
        g.setColour(enabled ? SynthUi::amber.withMultipliedAlpha(0.9f) : SynthUi::edge);
        g.fillRect(power.getCentreX() - markerW * 0.5f, cardBounds.getY() + 1.0f, markerW, 1.5f);
    }
    else
    {
        const auto faceplate = enabled ? SynthUi::panelRaised : SynthUi::panel.darker(0.14f);
        g.setColour(faceplate);
        g.fillRoundedRectangle(cardBounds, 6.0f);
        g.setColour(enabled ? SynthUi::edge : SynthUi::edge.withAlpha(0.45f));
        g.drawRoundedRectangle(cardBounds, 6.0f, 1.0f);
    }

    // Fallback static badge only if no enable toggle exists
    if (! hasEnableControl && ! headerBadgeBounds.isEmpty())
    {
        auto bf = headerBadgeBounds.toFloat();
        g.setColour(SynthUi::amber.withAlpha(0.18f));
        g.fillRoundedRectangle(bf, 4.0f);
        g.setColour(SynthUi::amber.withAlpha(0.55f));
        g.drawRoundedRectangle(bf.reduced(0.5f), 4.0f, 1.0f);
        g.setColour(SynthUi::isLightTheme ? SynthUi::amber.darker(0.35f) : SynthUi::amber.brighter(0.25f));
        g.setFont(juce::Font(juce::FontOptions(14.5f).withStyle("Bold")));
        g.drawText(shortBadge, headerBadgeBounds, juce::Justification::centred, false);
    }

    // Subtle divider above bottom 5-knob modulation/character strip
    if (! bottomStripBounds.isEmpty())
    {
        g.setColour(SynthUi::edge.withAlpha(0.45f));
        g.drawHorizontalLine(bottomStripBounds.getY() - 3,
                             cardBounds.getX() + 6.0f,
                             cardBounds.getRight() - 6.0f);
    }

    // The display is only drawn when the area being repainted touches it (a ring next to a knob does not)
    if (! g.clipRegionIntersects(graphBounds))
        return;

    // OLED filter frequency response display
    auto gf = graphBounds.toFloat();
    SynthUi::drawOledScreen(g, gf, 5.0f,
                            enabled ? SynthUi::amber.withAlpha(0.38f) : SynthUi::edge.withAlpha(0.35f));

    g.saveState();
    g.reduceClipRegion(graphBounds.reduced(1));

    // Frequency decade lines
    g.setColour(SynthUi::grid.withAlpha(0.28f));
    for (float f = 100.0f; f < 20000.0f; f *= 10.0f)
    {
        const float x = gf.getX() + juce::mapFromLog10(f, 20.0f, 20000.0f) * gf.getWidth();
        g.drawVerticalLine(juce::roundToInt(x), gf.getY(), gf.getBottom());
    }
    const float zeroDbY = juce::jmap(0.0f, -42.0f, 24.0f, gf.getBottom(), gf.getY());
    g.drawHorizontalLine(juce::roundToInt(zeroDbY), gf.getX(), gf.getRight());

    // Gradient fill & glowing curve
    if (! filterPath.isEmpty())
    {
        auto fillPath = filterPath;
        fillPath.lineTo(gf.getRight(), gf.getBottom());
        fillPath.lineTo(gf.getX(), gf.getBottom());
        fillPath.closeSubPath();

        const float alpha = enabled ? 1.0f : 0.25f;
        juce::ColourGradient grad(SynthUi::amber.withAlpha(0.30f * alpha), gf.getX(), gf.getY(),
                                  SynthUi::amber.withAlpha(0.02f * alpha), gf.getX(), gf.getBottom(), false);
        g.setGradientFill(grad);
        g.fillPath(fillPath);

        g.setColour(SynthUi::amber.withAlpha(0.25f * alpha));
        g.strokePath(filterPath, juce::PathStrokeType(4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour(SynthUi::amber.brighter(0.18f).withAlpha(alpha));
        g.strokePath(filterPath, juce::PathStrokeType(1.7f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    g.restoreState();
}

void FilterComponent::resized()
{
    if (hasEnableControl)
        SynthUi::setModuleOff(*this, ! enableToggle.getToggleState());   // also right after a state was loaded
    auto bounds = getLocalBounds().reduced(5, 5);

    // Row 1 (21px): [F1/F2 Enable Toggle] [Filter Model StepperCombo] [Slope StepperCombo]
    auto topRow = bounds.removeFromTop(21);
    auto badgeArea = topRow.removeFromLeft(28);
    if (hasEnableControl)
    {
        enableToggle.setBounds(badgeArea);
        headerBadgeBounds = {};
    }
    else
    {
        headerBadgeBounds = badgeArea;
    }
    topRow.removeFromLeft(4);

    // The slope box only holds "12 dB" / "24 dB": the model name gets the rest, so the longest names
    // ("Reso Morph BP", "Smooth 12 LP") show in full
    const int slopeW = juce::jlimit(56, 72, (int) (topRow.getWidth() * 0.28f));
    filterSlopeSelector.setBounds(topRow.removeFromRight(slopeW));
    topRow.removeFromRight(4);
    filterTypeSelector.setBounds(topRow);

    bounds.removeFromTop(4);

    // Bottom Row (compact): 5 independent per-filter knobs (ENV | DRIVE | FAT | KEY | VEL)
    const int bottomH = juce::jlimit(54, 66, (int) (bounds.getHeight() * 0.40f));
    bottomStripBounds = bounds.removeFromBottom(bottomH);
    bounds.removeFromBottom(5);

    // Middle Row: Left OLED response graph (~48%) + Right CUTOFF & RES knobs (~52%)
    auto middleRow = bounds;
    const int graphW = juce::jmax(80, (int) ((float) middleRow.getWidth() * 0.48f));
    graphBounds = middleRow.removeFromLeft(graphW);
    middleRow.removeFromLeft(6);

    const auto placeDial = [](juce::Rectangle<int> cell, juce::Slider& slider, juce::Label& label,
                              int maxDial, int labelH)
    {
        labelH = juce::jmin(labelH, 15);   // one line: the name, or the value while the knob is used
        constexpr int gap = 2;
        const int dial = juce::jlimit(22, maxDial, juce::jmin(cell.getWidth() - 2, cell.getHeight() - labelH - gap));
        const int totalH = dial + gap + labelH;
        const int topY = cell.getCentreY() - totalH / 2;
        slider.setBounds(cell.getCentreX() - dial / 2, topY, dial, dial);
        label.setBounds(cell.getX(), topY + dial + gap, cell.getWidth(), labelH);
    };

    const int primaryCellW = middleRow.getWidth() / 2;
    placeDial(middleRow.withWidth(primaryCellW),       cutoffSlider, cutoffLabel, 44, 24);
    placeDial(middleRow.withTrimmedLeft(primaryCellW), resSlider,    resLabel,    44, 24);

    // 5 equal cells for ENV, DRIVE, FAT, KEY, VEL
    const auto cellAt = [&](int index)
    {
        const int x0 = bottomStripBounds.getX() + (bottomStripBounds.getWidth() * index) / 5;
        const int x1 = bottomStripBounds.getX() + (bottomStripBounds.getWidth() * (index + 1)) / 5;
        return juce::Rectangle<int>(x0, bottomStripBounds.getY(), x1 - x0, bottomStripBounds.getHeight());
    };

    placeDial(cellAt(0), envSlider,      envLabel,      32, 22);
    placeDial(cellAt(1), driveSlider,    driveLabel,    32, 22);
    placeDial(cellAt(2), fatSlider,      fatLabel,      32, 22);
    placeDial(cellAt(3), keytrackSlider, keytrackLabel, 32, 22);
    placeDial(cellAt(4), velSlider,      velLabel,      32, 22);

    updateGraph();
}

void FilterComponent::updateGraph()
{
    filterPath.clear();

    auto gf = graphBounds.toFloat();
    const float width = gf.getWidth();
    const float height = gf.getHeight();
    if (width < 4.0f || height < 4.0f)
        return;

    const float cutoff = displayCutoffHz > 0.0f ? displayCutoffHz : (float) cutoffSlider.getValue();
    const float res = (float) resSlider.getValue();
    const float fat = (float) fatSlider.getValue();
    const int modelIdx = juce::jlimit(0, MultiFilter::modelCount - 1, filterTypeSelector.getSelectedId() - 1);
    const auto model = static_cast<MultiFilter::Model>(modelIdx);
    const int slopeChoice = juce::jmax(0, filterSlopeSelector.getSelectedId() - 1);

    bool started = false;
    const int steps = juce::jmax(80, (int) width);
    for (int step = 0; step <= steps; ++step)
    {
        const float normX = (float) step / (float) steps;
        const float freq = juce::mapToLog10(normX, 20.0f, 20000.0f);

        const float db = MultiFilter::computeVisualResponseDb(model, slopeChoice, cutoff, res, fat, freq);
        const float y = juce::jlimit(2.0f, height + 4.0f,
                                     juce::jmap(db, -42.0f, 24.0f, height, 0.0f));
        const float px = gf.getX() + normX * width;
        const float py = gf.getY() + y;

        if (! started)
        {
            filterPath.startNewSubPath(px, py);
            started = true;
        }
        else
        {
            filterPath.lineTo(px, py);
        }
    }
}

void FilterComponent::updateReadouts()
{
    cutoffLabel.setText(formatFrequencyValue(cutoffSlider.getValue()) + "\nCUTOFF", juce::dontSendNotification);
    resLabel.setText(juce::String(resSlider.getValue(), 2) + "\nRES", juce::dontSendNotification);
    envLabel.setText(formatSignedPercent(envSlider.getValue()) + "\nENV", juce::dontSendNotification);
    driveLabel.setText(juce::String(driveSlider.getValue(), 1) + "dB\nDRIVE", juce::dontSendNotification);
    fatLabel.setText(juce::String(juce::roundToInt(fatSlider.getValue() * 100.0)) + "%\nFAT", juce::dontSendNotification);
    keytrackLabel.setText(juce::String(juce::roundToInt(keytrackSlider.getValue() * 100.0)) + "%\nKEY", juce::dontSendNotification);
    velLabel.setText(formatSignedPercent(velSlider.getValue()) + "\nVEL", juce::dontSendNotification);
}

juce::String FilterComponent::formatFrequencyValue(double hz)
{
    if (hz >= 1000.0)
        return juce::String(hz / 1000.0, 2) + "kHz";
    return juce::String(hz, 0) + "Hz";
}

juce::String FilterComponent::formatSignedPercent(double value)
{
    const int pct = juce::roundToInt(value * 100.0);
    return (pct > 0 ? "+" : "") + juce::String(pct) + "%";
}
