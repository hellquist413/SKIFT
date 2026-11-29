#include <JuceHeader.h>
#include "AdsrComponent.h"
#include "Theme.h"
#include "../Data/AdsrData.h"

namespace
{
// Share of the graph width each stage may take (they add up to just under 1)
constexpr float attackBase = 0.0f, attackSpan = 0.24f; // the shortest attack is a vertical line
constexpr float holdSpan = 0.11f;
constexpr float decayBase = 0.04f, decaySpan = 0.23f;
constexpr float sustainWidth = 0.11f;
constexpr float releaseBase = 0.03f, releaseSpan = 0.21f;
constexpr float handleRadius = 9.0f;
}

AdsrComponent::AdsrComponent(juce::AudioProcessorValueTreeState& apvtsIn,
                             const juce::String& envelopeName,
                             const juce::String& prefix,
                             juce::Colour curveColour,
                             const juce::String& bypassId,
                             const juce::String& invertId)
    : apvts(apvtsIn),
      attackId(prefix + "_ATTACK"), holdId(prefix + "_HOLD"), decayId(prefix + "_DECAY"),
      sustainId(prefix + "_SUSTAIN"), releaseId(prefix + "_RELEASE"),
      curveId(prefix + "_ENV_CURVE"), attackCurveId(prefix + "_ENV_ACURVE"),
      decayCurveId(prefix + "_ENV_DCURVE"), releaseCurveId(prefix + "_ENV_RCURVE"),
      accentColour(curveColour)
{
    setupDial(attackSlider,  attackLabel,  envelopeName + " Attack",  attackId,  "Time to rise to the peak after note-on.", attackAttachment);
    setupDial(holdSlider,    holdLabel,    envelopeName + " Hold",    holdId,    "Time spent at the peak before decay begins.", holdAttachment);
    setupDial(decaySlider,   decayLabel,   envelopeName + " Decay",   decayId,   "Time to fall from the peak to the sustain level.", decayAttachment);
    setupDial(sustainSlider, sustainLabel, envelopeName + " Sustain", sustainId, "Level held until note-off.", sustainAttachment);
    setupDial(releaseSlider, releaseLabel, envelopeName + " Release", releaseId, "Time to return to zero after note-off.", releaseAttachment);

    // Master curve: bends all three segments together; dragging a segment in the graph adds its own offset
    setupDial(curveSlider, curveLabel, envelopeName + " Curve", curveId, "Bend the attack, decay and release curves together.", curveAttachment);
    curveSlider.setColour(juce::Slider::rotarySliderFillColourId, SynthUi::text);

    // Mode: Digital (straight / power segments) or Analog (capacitor-style exponentials)
    modeParam = apvts.getParameter(prefix + "_ENV_MODE");
    modeButton.setTitle(envelopeName + " Envelope Mode");
    modeButton.setDescription("Switch between digital and analog envelope curves");
    modeButton.getProperties().set("mapButton", true);
    SynthUi::markAsTab(modeButton);
    modeButton.setColour(juce::TextButton::buttonColourId, SynthUi::control);
    modeButton.setColour(juce::TextButton::buttonOnColourId, accentColour.withAlpha(0.25f));
    modeButton.setColour(juce::TextButton::textColourOffId, SynthUi::textMuted);
    modeButton.setColour(juce::TextButton::textColourOnId, accentColour.brighter(0.25f));
    addAndMakeVisible(modeButton);
    if (modeParam != nullptr)
    {
        modeAttachment = std::make_unique<juce::ParameterAttachment>(*modeParam, [this](float value)
        {
            analogMode = value >= 0.5f;
            modeButton.setToggleState(analogMode, juce::dontSendNotification);
            modeButton.setButtonText(analogMode ? "ANALOG" : "DIGITAL");
            repaint();
        });
        modeButton.onClick = [this] { modeAttachment->setValueAsCompleteGesture(analogMode ? 0.0f : 1.0f); };
        modeAttachment->sendInitialUpdate();
    }

    const auto setupToggle = [&](juce::TextButton& button, const juce::String& text, const juce::String& paramId,
                                 std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment>& attachment,
                                 juce::Colour onColour, const juce::String& description)
    {
        if (paramId.isEmpty() || apvts.getParameter(paramId) == nullptr)
            return;
        button.setButtonText(text);
        button.setTitle(envelopeName + " Envelope " + description);
        button.setDescription(description);
        button.setClickingTogglesState(true);
        button.getProperties().set("mapButton", true);
        button.setColour(juce::TextButton::buttonColourId, SynthUi::control);
        button.setColour(juce::TextButton::buttonOnColourId, onColour.withAlpha(0.28f));
        button.setColour(juce::TextButton::textColourOffId, SynthUi::textMuted);
        button.setColour(juce::TextButton::textColourOnId, onColour.brighter(0.25f));
        addAndMakeVisible(button);
        attachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(apvts, paramId, button);
        button.onStateChange = [this] { repaint(graphArea); };
    };
    setupToggle(bypassButton, "BYP", bypassId, bypassAttachment, SynthUi::coral, "Bypass: the envelope is switched off and outputs nothing");
    setupToggle(invertButton, "INV", invertId, invertAttachment, accentColour, "Invert: the envelope outputs 1 minus its value");

    applyTheme(accentColour);
    updateReadouts();
}

AdsrComponent::~AdsrComponent() {}

void AdsrComponent::applyTheme(juce::Colour newAccent)
{
    accentColour = newAccent;

    for (auto* slider : { &attackSlider, &holdSlider, &decaySlider, &sustainSlider, &releaseSlider })
        slider->setColour(juce::Slider::rotarySliderFillColourId, accentColour);
    curveSlider.setColour(juce::Slider::rotarySliderFillColourId, SynthUi::text);

    for (auto* label : { &attackLabel, &holdLabel, &decayLabel, &sustainLabel, &releaseLabel, &curveLabel })
        label->setColour(juce::Label::textColourId, SynthUi::textMuted);

    const auto styleButton = [](juce::TextButton& button, juce::Colour onColour, float onAlpha)
    {
        button.setColour(juce::TextButton::buttonColourId, SynthUi::control);
        button.setColour(juce::TextButton::buttonOnColourId, onColour.withAlpha(onAlpha));
        button.setColour(juce::TextButton::textColourOffId, SynthUi::textMuted);
        button.setColour(juce::TextButton::textColourOnId,
                         SynthUi::isLightTheme ? onColour.darker(0.35f) : onColour.brighter(0.25f));
    };

    styleButton(modeButton, accentColour, 0.25f);
    styleButton(bypassButton, SynthUi::coral, 0.28f);
    styleButton(invertButton, accentColour, 0.28f);

    repaint();
}

void AdsrComponent::setupDial(juce::Slider& slider, juce::Label& label, const juce::String& title,
                              const juce::String& paramId, const char* help, std::unique_ptr<SliderAttachment>& attachment)
{
    if (apvts.getParameter(paramId) != nullptr)
        attachment = std::make_unique<SliderAttachment>(apvts, paramId, slider);

    setSliderParams(slider);
    slider.setName(title);
    slider.setTitle(title);
    slider.setTooltip(help);
    label.setTitle(title);
    label.setTooltip(help);
    slider.setDescription(paramId);
    slider.onValueChange = [this] { updateReadouts(); repaint(); };

    label.setFont(juce::FontOptions(15.0f));
    label.setMinimumHorizontalScale(0.55f);
    label.setColour(juce::Label::textColourId, SynthUi::textMuted);
    label.setJustificationType(juce::Justification::centred);
    label.getProperties().set("stackedReadout", true);

    addAndMakeVisible(slider);
    addAndMakeVisible(label);
}

float AdsrComponent::normalisedValue(const juce::String& paramId) const
{
    if (const auto* p = apvts.getParameter(paramId))
        return juce::jlimit(0.0f, 1.0f, p->getValue());
    return 0.0f;
}

juce::String AdsrComponent::segmentParamId(Target segment) const
{
    return segment == Target::attackSegment ? attackCurveId
         : segment == Target::decaySegment  ? decayCurveId
                                            : releaseCurveId;
}

float AdsrComponent::segmentCurve(Target segment) const
{
    const auto* raw = apvts.getRawParameterValue(segmentParamId(segment));
    const float offset = raw != nullptr ? raw->load() : 0.0f;
    return juce::jlimit(-1.0f, 1.0f, (float) curveSlider.getValue() + offset);
}

float AdsrComponent::graphFit() const
{
    const float total = attackBase + normalisedValue(attackId) * attackSpan
                      + normalisedValue(holdId) * holdSpan
                      + decayBase + normalisedValue(decayId) * decaySpan
                      + sustainWidth
                      + releaseBase + normalisedValue(releaseId) * releaseSpan;
    return 1.0f / juce::jmax(0.05f, total);
}

AdsrComponent::GraphPoints AdsrComponent::computeGraphPoints() const
{
    auto inner = graphArea.toFloat().reduced(10.0f, 9.0f);
    const float w = inner.getWidth();
    const float h = inner.getHeight();
    const float x0 = inner.getX();
    const float yBot = inner.getBottom();
    const float yTop = inner.getY();

    // The shape is stretched so the release always ends at the right edge. While a handle is
    // dragged the stretch stays as it was at mouse-down, so the handle follows the pointer.
    const float fit = dragFit > 0.0f ? dragFit : graphFit();
    const float sustainY = yBot - normalisedValue(sustainId) * h;
    const float atkX  = x0 + w * fit * (attackBase + normalisedValue(attackId) * attackSpan);
    const float holdX = atkX + w * fit * (normalisedValue(holdId) * holdSpan);
    const float decX  = holdX + w * fit * (decayBase + normalisedValue(decayId) * decaySpan);
    const float susX  = decX + w * fit * sustainWidth;
    const float relX  = juce::jmin(inner.getRight(), susX + w * fit * (releaseBase + normalisedValue(releaseId) * releaseSpan));

    return { { x0, yBot }, { atkX, yTop }, { holdX, yTop }, { decX, sustainY }, { susX, sustainY }, { relX, yBot } };
}

AdsrComponent::Target AdsrComponent::hitTestGraph(juce::Point<float> pos) const
{
    if (! graphArea.toFloat().contains(pos))
        return Target::none;

    const auto pts = computeGraphPoints();

    // Handles win when the mouse is right on them
    const float dAtk = pos.getDistanceFrom(pts.attackEnd);
    const float dHold = pos.getDistanceFrom(pts.holdEnd);
    const float dDec = pos.getDistanceFrom(pts.decayEnd);
    const float dRel = pos.getDistanceFrom(pts.releaseEnd);
    const float nearest = juce::jmin(juce::jmin(dAtk, dHold), juce::jmin(dDec, dRel));
    if (nearest <= handleRadius)
    {
        if (nearest == dDec)  return Target::decaySustainHandle;
        if (nearest == dRel)  return Target::releaseHandle;
        // Attack and hold handles coincide while hold is zero: the right half grabs hold
        if (dHold <= handleRadius && (pts.holdEnd.x - pts.attackEnd.x > 2.0f ? nearest == dHold : pos.x > pts.attackEnd.x + 2.0f))
            return Target::holdHandle;
        return Target::attackHandle;
    }

    // Otherwise the curved segment under the mouse
    if (pos.x > pts.start.x && pos.x < pts.attackEnd.x)       return Target::attackSegment;
    if (pos.x > pts.holdEnd.x && pos.x < pts.decayEnd.x)      return Target::decaySegment;
    if (pos.x > pts.sustainEnd.x && pos.x < pts.releaseEnd.x) return Target::releaseSegment;

    // Loose fallback so the handles stay easy to catch
    if (nearest <= 26.0f)
    {
        if (nearest == dAtk)  return Target::attackHandle;
        if (nearest == dHold) return Target::holdHandle;
        if (nearest == dDec)  return Target::decaySustainHandle;
        return Target::releaseHandle;
    }
    return Target::none;
}

void AdsrComponent::setDimmed(bool shouldBeDimmed)
{
    if (dimmed != shouldBeDimmed)
    {
        dimmed = shouldBeDimmed;
        repaint();
    }
}

// A veil instead of setAlpha(): an alpha below 1 makes the whole component render through an
// off-screen layer every time anything near it repaints.
void AdsrComponent::paintOverChildren(juce::Graphics& g)
{
    if (dimmed)
        g.fillAll(SynthUi::panel.withAlpha(0.62f));
    else if (bypassButton.getToggleState() && ! graphArea.isEmpty())
    {
        g.setColour(SynthUi::panel.withAlpha(0.62f));
        g.fillRect(graphArea);
    }
}

// An inverted envelope is drawn flipped about the middle of the graph; the mouse is flipped back
juce::Point<float> AdsrComponent::toGraphSpace(juce::Point<float> screen) const
{
    return invertButton.getToggleState() ? juce::Point<float>(screen.x, 2.0f * graphArea.toFloat().getCentreY() - screen.y)
                                         : screen;
}

void AdsrComponent::paint(juce::Graphics& g)
{
    if (graphArea.isEmpty() || ! g.clipRegionIntersects(graphArea))
        return;

    auto gf = graphArea.toFloat();
    SynthUi::drawOledScreen(g, gf, 5.0f, accentColour.withAlpha(0.36f));

    g.saveState();
    g.reduceClipRegion(graphArea.reduced(1));

    g.setColour(SynthUi::grid.withAlpha(0.22f));
    for (int i = 1; i < 4; ++i)
    {
        const float y = gf.getY() + gf.getHeight() * (float) i / 4.0f;
        g.drawHorizontalLine(juce::roundToInt(y), gf.getX(), gf.getRight());
    }

    auto pts = computeGraphPoints();
    if (invertButton.getToggleState())
    {
        // Flipped about the graph's middle: the shape functions below follow the end points
        for (auto* pt : { &pts.start, &pts.attackEnd, &pts.holdEnd, &pts.decayEnd, &pts.sustainEnd, &pts.releaseEnd })
            *pt = toGraphSpace(*pt);
    }
    constexpr int segmentPoints = 24;

    // Each segment is drawn with the same shape function the audio envelope uses
    const auto risePath = [&](juce::Point<float> from, juce::Point<float> to, float curve)
    {
        juce::Path p;
        p.startNewSubPath(from);
        for (int i = 1; i <= segmentPoints; ++i)
        {
            const float t = (float) i / (float) segmentPoints;
            p.lineTo(from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * AdsrData::riseShape(t, curve, analogMode));
        }
        return p;
    };
    const auto fallPath = [&](juce::Point<float> from, juce::Point<float> to, float curve)
    {
        juce::Path p;
        p.startNewSubPath(from);
        for (int i = 1; i <= segmentPoints; ++i)
        {
            const float t = (float) i / (float) segmentPoints;
            p.lineTo(from.x + (to.x - from.x) * t, to.y + (from.y - to.y) * AdsrData::fallShape(t, curve, analogMode));
        }
        return p;
    };

    const auto attackPath  = risePath(pts.start, pts.attackEnd, segmentCurve(Target::attackSegment));
    const auto decayPath   = fallPath(pts.holdEnd, pts.decayEnd, segmentCurve(Target::decaySegment));
    const auto releasePath = fallPath(pts.sustainEnd, pts.releaseEnd, segmentCurve(Target::releaseSegment));

    juce::Path curve = attackPath;
    curve.lineTo(pts.holdEnd);
    curve.addPath(decayPath);
    curve.lineTo(pts.sustainEnd);
    curve.addPath(releasePath);

    juce::Path fill;
    fill.startNewSubPath(pts.start.x, gf.getBottom());
    fill.lineTo(pts.start);
    const auto appendTo = [&fill](const juce::Path& segment)
    {
        juce::Path::Iterator it(segment);
        while (it.next())
            if (it.elementType == juce::Path::Iterator::lineTo || it.elementType == juce::Path::Iterator::startNewSubPath)
                fill.lineTo(it.x1, it.y1);
    };
    appendTo(attackPath);
    fill.lineTo(pts.holdEnd);
    appendTo(decayPath);
    fill.lineTo(pts.sustainEnd);
    appendTo(releasePath);
    fill.lineTo(pts.releaseEnd.x, gf.getBottom());
    fill.closeSubPath();

    juce::ColourGradient grad(accentColour.withAlpha(0.30f), gf.getX(), gf.getY(),
                              accentColour.withAlpha(0.02f), gf.getX(), gf.getBottom(), false);
    g.setGradientFill(grad);
    g.fillPath(fill);

    const juce::PathStrokeType stroke(1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
    const auto lineCol = SynthUi::isLightTheme ? accentColour.darker(0.10f) : accentColour.brighter(0.18f);
    g.setColour(lineCol);
    g.strokePath(attackPath, stroke);
    g.strokePath(decayPath, stroke);
    g.strokePath(releasePath, stroke);
    g.drawLine({ pts.attackEnd, pts.holdEnd }, 1.8f);
    g.drawLine({ pts.decayEnd, pts.sustainEnd }, 1.8f);

    // The segment under the mouse (or being bent) lights up, with its curve amount next to it
    const auto oledHighlight = SynthUi::oledActiveText;
    const Target lit = activeTarget != Target::none ? activeTarget : hoverTarget;
    if (lit == Target::attackSegment || lit == Target::decaySegment || lit == Target::releaseSegment)
    {
        const auto& litPath = lit == Target::attackSegment ? attackPath
                            : lit == Target::decaySegment  ? decayPath : releasePath;
        g.setColour(oledHighlight);
        g.strokePath(litPath, juce::PathStrokeType(3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        const int pct = juce::roundToInt(segmentCurve(lit) * 100.0f);
        const auto from = lit == Target::attackSegment ? pts.start : (lit == Target::decaySegment ? pts.holdEnd : pts.sustainEnd);
        const auto to   = lit == Target::attackSegment ? pts.attackEnd : (lit == Target::decaySegment ? pts.decayEnd : pts.releaseEnd);
        g.setFont(juce::FontOptions(12.5f).withStyle("Bold"));
        g.drawText((pct > 0 ? "+" : "") + juce::String(pct) + "%",
                   juce::Rectangle<float>((from.x + to.x) * 0.5f - 22.0f, gf.getY() + 2.0f, 44.0f, 11.0f),
                   juce::Justification::centred, false);
    }

    const auto drawCurveHandle = [&](juce::Point<float> from, juce::Point<float> to, bool isRise, Target segment)
    {
        if (std::abs(to.x - from.x) < 10.0f)
            return;
        const float c = segmentCurve(segment);
        const float midX = (from.x + to.x) * 0.5f;
        const float midY = isRise
            ? from.y + (to.y - from.y) * AdsrData::riseShape(0.5f, c, analogMode)
            : to.y + (from.y - to.y) * AdsrData::fallShape(0.5f, c, analogMode);
        const bool active = activeTarget == segment || (activeTarget == Target::none && hoverTarget == segment);
        const float r = active ? 3.8f : 2.9f;
        g.setColour(SynthUi::displayBg);
        g.fillEllipse(midX - r - 0.8f, midY - r - 0.8f, (r + 0.8f) * 2.0f, (r + 0.8f) * 2.0f);
        g.setColour(active ? oledHighlight : lineCol.withAlpha(0.88f));
        g.drawEllipse(midX - r, midY - r, r * 2.0f, r * 2.0f, active ? 1.7f : 1.3f);
        if (active)
        {
            g.setColour(oledHighlight.withAlpha(0.40f));
            g.fillEllipse(midX - r * 0.55f, midY - r * 0.55f, r * 1.1f, r * 1.1f);
        }
    };
    drawCurveHandle(pts.start,      pts.attackEnd,  true,  Target::attackSegment);
    drawCurveHandle(pts.holdEnd,    pts.decayEnd,   false, Target::decaySegment);
    drawCurveHandle(pts.sustainEnd, pts.releaseEnd, false, Target::releaseSegment);

    const auto drawHandle = [&](juce::Point<float> pt, Target target)
    {
        const bool active = activeTarget == target || (activeTarget == Target::none && hoverTarget == target);
        const float r = active ? 5.0f : 3.8f;
        g.setColour(SynthUi::displayBg);
        g.fillEllipse(pt.x - r - 1.0f, pt.y - r - 1.0f, (r + 1.0f) * 2.0f, (r + 1.0f) * 2.0f);
        g.setColour(active ? oledHighlight : (SynthUi::isLightTheme ? accentColour.darker(0.15f) : accentColour.brighter(0.3f)));
        g.fillEllipse(pt.x - r, pt.y - r, r * 2.0f, r * 2.0f);
    };
    drawHandle(pts.attackEnd, Target::attackHandle);
    if (pts.holdEnd.x - pts.attackEnd.x > 2.0f || hoverTarget == Target::holdHandle || activeTarget == Target::holdHandle)
        drawHandle(pts.holdEnd, Target::holdHandle);
    drawHandle(pts.decayEnd, Target::decaySustainHandle);
    drawHandle(pts.releaseEnd, Target::releaseHandle);

    g.restoreState();
}

juce::String AdsrComponent::getTooltip()
{
    const auto pos = getMouseXYRelative();
    if (activeTarget == Target::none && ! graphArea.contains(pos))
        return {};

    const auto target = activeTarget != Target::none ? activeTarget : hitTestGraph(toGraphSpace(pos.toFloat()));
    switch (target)
    {
        case Target::attackHandle:       return "Drag horizontally to set the attack time.";
        case Target::holdHandle:         return "Drag horizontally to set the hold time at peak level.";
        case Target::decaySustainHandle: return "Drag horizontally for decay time and vertically for sustain level.";
        case Target::releaseHandle:      return "Drag horizontally to set the release time.";
        case Target::attackSegment:
        case Target::decaySegment:
        case Target::releaseSegment:
        {
            const auto segment = target == Target::attackSegment ? "attack" : target == Target::decaySegment ? "decay" : "release";
            return juce::String("Drag vertically to bend the ") + segment + " curve. Double-click to reset this segment.";
        }
        case Target::none: return "Drag an envelope point to change its time or level. Drag a curved segment to shape it.";
    }
    return {};
}

void AdsrComponent::mouseMove(const juce::MouseEvent& event)
{
    const auto target = hitTestGraph(toGraphSpace(event.position));
    if (target != hoverTarget)
    {
        hoverTarget = target;
        const bool segment = target == Target::attackSegment || target == Target::decaySegment || target == Target::releaseSegment;
        setMouseCursor(segment ? juce::MouseCursor::UpDownResizeCursor
                               : (target != Target::none ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor));
        repaint(graphArea);
    }
}

void AdsrComponent::mouseExit(const juce::MouseEvent&)
{
    if (hoverTarget != Target::none)
    {
        hoverTarget = Target::none;
        repaint(graphArea);
    }
}

void AdsrComponent::beginGesture(const juce::String& paramId)
{
    if (auto* p = apvts.getParameter(paramId))
        p->beginChangeGesture();
}

void AdsrComponent::endGesture(const juce::String& paramId)
{
    if (auto* p = apvts.getParameter(paramId))
        p->endChangeGesture();
}

void AdsrComponent::mouseDown(const juce::MouseEvent& event)
{
    activeTarget = hitTestGraph(toGraphSpace(event.position));
    dragFit = activeTarget != Target::none ? graphFit() : 0.0f;

    switch (activeTarget)
    {
        case Target::attackHandle:       beginGesture(attackId); break;
        case Target::holdHandle:         beginGesture(holdId); break;
        case Target::decaySustainHandle: beginGesture(decayId); beginGesture(sustainId); break;
        case Target::releaseHandle:      beginGesture(releaseId); break;
        case Target::attackSegment:
        case Target::decaySegment:
        case Target::releaseSegment:
        {
            const auto id = segmentParamId(activeTarget);
            beginGesture(id);
            dragStartY = toGraphSpace(event.position).y;
            const auto* raw = apvts.getRawParameterValue(id);
            dragStartOffset = raw != nullptr ? raw->load() : 0.0f;
            break;
        }
        case Target::none: break;
    }
    repaint();
}

void AdsrComponent::mouseDrag(const juce::MouseEvent& event)
{
    if (activeTarget == Target::none || graphArea.isEmpty())
        return;

    auto inner = graphArea.toFloat().reduced(10.0f, 9.0f);
    const float w = juce::jmax(1.0f, inner.getWidth()) * (dragFit > 0.0f ? dragFit : graphFit());
    const float h = juce::jmax(1.0f, inner.getHeight());
    const auto pos = toGraphSpace(event.position);
    const auto pts = computeGraphPoints();
    const auto setNormalised = [this](const juce::String& id, float norm)
    {
        if (auto* p = apvts.getParameter(id))
            p->setValueNotifyingHost(juce::jlimit(0.0f, 1.0f, norm));
    };

    switch (activeTarget)
    {
        case Target::attackHandle:
            setNormalised(attackId, ((pos.x - inner.getX()) / w - attackBase) / attackSpan);
            break;

        case Target::holdHandle:
            setNormalised(holdId, ((pos.x - pts.attackEnd.x) / w) / holdSpan);
            break;

        case Target::decaySustainHandle:
            setNormalised(decayId, ((pos.x - pts.holdEnd.x) / w - decayBase) / decaySpan);
            setNormalised(sustainId, (inner.getBottom() - pos.y) / h);
            break;

        case Target::releaseHandle:
            setNormalised(releaseId, ((pos.x - pts.sustainEnd.x) / w - releaseBase) / releaseSpan);
            break;

        case Target::attackSegment:
        case Target::decaySegment:
        case Target::releaseSegment:
        {
            // Dragging up bulges the segment upwards: a faster attack, or a slower fall.
            // Allow every segment to reach full -100%..+100% regardless of the master CURVE knob position.
            const float upwards = (dragStartY - pos.y) / juce::jmax(40.0f, h * 0.8f);
            const float direction = activeTarget == Target::attackSegment ? 1.0f : -1.0f;
            const float master = (float) curveSlider.getValue();
            const float desiredTotal = juce::jlimit(-1.0f, 1.0f, master + dragStartOffset + upwards * direction * 2.0f);
            const float newOffset = juce::jlimit(-2.0f, 2.0f, desiredTotal - master);
            if (auto* p = apvts.getParameter(segmentParamId(activeTarget)))
                p->setValueNotifyingHost(p->convertTo0to1(newOffset));
            break;
        }

        case Target::none: break;
    }
    repaint();
}

void AdsrComponent::mouseUp(const juce::MouseEvent& event)
{
    switch (activeTarget)
    {
        case Target::attackHandle:       endGesture(attackId); break;
        case Target::holdHandle:         endGesture(holdId); break;
        case Target::decaySustainHandle: endGesture(decayId); endGesture(sustainId); break;
        case Target::releaseHandle:      endGesture(releaseId); break;
        case Target::attackSegment:
        case Target::decaySegment:
        case Target::releaseSegment:     endGesture(segmentParamId(activeTarget)); break;
        case Target::none: break;
    }
    activeTarget = Target::none;
    dragFit = 0.0f;
    hoverTarget = hitTestGraph(toGraphSpace(event.position));
    repaint();
}

void AdsrComponent::mouseDoubleClick(const juce::MouseEvent& event)
{
    // Double-click a segment to take its own bend away again (the master CURVE still applies)
    const auto target = hitTestGraph(toGraphSpace(event.position));
    if (target == Target::attackSegment || target == Target::decaySegment || target == Target::releaseSegment)
        if (auto* p = apvts.getParameter(segmentParamId(target)))
        {
            p->beginChangeGesture();
            p->setValueNotifyingHost(p->getDefaultValue());
            p->endChangeGesture();
            repaint();
        }
}

void AdsrComponent::resized()
{
    auto bounds = getLocalBounds().reduced(2);

    // Wide and short (under the filters): graph on the left, dials on the right.
    // Otherwise: graph on top, dials underneath.
    const bool sideBySide = bounds.getWidth() > bounds.getHeight() * 2;
    juce::Rectangle<int> dialArea;

    if (sideBySide)
    {
        graphArea = bounds.removeFromLeft((int) (bounds.getWidth() * 0.42f));
        bounds.removeFromLeft(8);
        dialArea = bounds;
    }
    else if (bounds.getHeight() >= 115)
    {
        graphArea = bounds.removeFromTop(juce::jlimit(62, 118, (int) (bounds.getHeight() * 0.50f)));
        bounds.removeFromTop(5);
        dialArea = bounds;
    }
    else
    {
        graphArea = {};
        dialArea = bounds;
    }

    // Mode switch sits in the top-right corner of the dial area
    auto modeRow = dialArea.removeFromTop(18);
    modeButton.setBounds(modeRow.removeFromRight(70));
    dialArea.removeFromTop(2);

    // INV and BYP sit left of the editor's MAP / LINK button, which takes up to 58 px plus a 4 px gap
    modeRow.removeFromRight(4 + 58 + 4);
    constexpr int toggleW = 36;
    if (modeRow.getWidth() >= 2 * toggleW + 4)
    {
        if (invertAttachment != nullptr)
        {
            invertButton.setBounds(modeRow.removeFromRight(toggleW));
            modeRow.removeFromRight(4);
        }
        bypassButton.setBounds(modeRow.removeFromRight(toggleW));
    }

    constexpr int dialCount = 6;
    constexpr int labelH = 15;   // one line: the name, or the value while the knob is used
    const auto placeDial = [&](juce::Slider& slider, juce::Label& label, int col)
    {
        const int x0 = dialArea.getX() + (dialArea.getWidth() * col) / dialCount;
        const int x1 = dialArea.getX() + (dialArea.getWidth() * (col + 1)) / dialCount;
        auto cell = juce::Rectangle<int>(x0, dialArea.getY(), x1 - x0, dialArea.getHeight()).reduced(2, 0);
        const int dial = juce::jlimit(22, 50, juce::jmin(cell.getWidth(), cell.getHeight() - labelH - 2));
        const int topY = cell.getCentreY() - (dial + 2 + labelH) / 2;
        slider.setBounds(cell.getCentreX() - dial / 2, topY, dial, dial);
        label.setBounds(cell.getX(), topY + dial + 2, cell.getWidth(), labelH);
    };

    placeDial(attackSlider,  attackLabel,  0);
    placeDial(holdSlider,    holdLabel,    1);
    placeDial(decaySlider,   decayLabel,   2);
    placeDial(sustainSlider, sustainLabel, 3);
    placeDial(releaseSlider, releaseLabel, 4);
    placeDial(curveSlider,   curveLabel,   5);
}

void AdsrComponent::setSliderParams(juce::Slider& slider)
{
    slider.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    slider.setColour(juce::Slider::rotarySliderFillColourId, accentColour);
}

void AdsrComponent::updateReadouts()
{
    attackLabel.setText(formatTimeValue(attackSlider.getValue()) + "\nATTACK", juce::dontSendNotification);
    holdLabel.setText(formatTimeValue(holdSlider.getValue()) + "\nHOLD", juce::dontSendNotification);
    decayLabel.setText(formatTimeValue(decaySlider.getValue()) + "\nDECAY", juce::dontSendNotification);
    sustainLabel.setText(formatPercentValue(sustainSlider.getValue()) + "\nSUSTAIN", juce::dontSendNotification);
    releaseLabel.setText(formatTimeValue(releaseSlider.getValue()) + "\nRELEASE", juce::dontSendNotification);
    const int curvePct = juce::roundToInt(curveSlider.getValue() * 100.0);
    curveLabel.setText((curvePct > 0 ? "+" : "") + juce::String(curvePct) + "%\nCURVE", juce::dontSendNotification);
}

juce::String AdsrComponent::formatTimeValue(double seconds)
{
    if (seconds < 1.0)
        return juce::String(seconds * 1000.0, 0) + "ms";
    return juce::String(seconds, 2) + "s";
}

juce::String AdsrComponent::formatPercentValue(double value)
{
    return juce::String(juce::roundToInt(value * 100.0)) + "%";
}
