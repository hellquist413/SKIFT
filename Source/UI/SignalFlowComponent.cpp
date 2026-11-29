#include "SignalFlowComponent.h"
#include "Theme.h"
#include "UiFrameRate.h"
#include "../PluginProcessor.h"
#include "../Data/FxChain.h"
#include <algorithm>
#include <cmath>

namespace
{
inline juce::Colour warningColour()
{
    return SynthUi::isLightTheme ? SynthUi::coral.darker(0.25f) : SynthUi::coral.brighter(0.25f);
}

constexpr float floorDb = -60.0f;
constexpr float seenAboveDb = -50.0f;
constexpr float lostBelowDb = -70.0f;
constexpr float lostDropDb = 40.0f;
constexpr int framesBeforeMark = 4;
constexpr juce::uint32 markHoldMs = 1000;

constexpr int keyDrive = 3, keyFilter1 = 4, keyFilter2 = 5, keyAmp = 6, keySeq = 7, keyMaster = 8, keyFxBase = 9;

float toDb(float linear) noexcept { return juce::Decibels::gainToDecibels(linear, -120.0f); }
float dbToNorm(float db) noexcept { return juce::jlimit(0.0f, 1.0f, (db - floorDb) / -floorDb); }

juce::Colour effectColour(int type)
{
    switch (type)
    {
        case FxChain::distortion:   return SynthUi::coral;
        case FxChain::chorusFx:     return SynthUi::accent;
        case FxChain::delayFx:      return SynthUi::amber;
        case FxChain::reverbFx:     return SynthUi::violet;
        case FxChain::phaserFx:     return SynthUi::emerald;
        case FxChain::flangerFx:    return SynthUi::emerald.interpolatedWith(SynthUi::violet, 0.55f);
        case FxChain::compressorFx: return SynthUi::text;
        case FxChain::eqFx:         return SynthUi::accent.interpolatedWith(SynthUi::emerald, 0.45f);
        case FxChain::crushFx:      return SynthUi::coral.interpolatedWith(SynthUi::amber, 0.55f);
        case FxChain::tremoloFx:    return SynthUi::violet.interpolatedWith(SynthUi::coral, 0.45f);
        case FxChain::filterFx:     return SynthUi::amber.interpolatedWith(SynthUi::coral, 0.35f);
        case FxChain::tapeStopFx:   return SynthUi::coral.interpolatedWith(SynthUi::violet, 0.30f);
        case FxChain::stutterFx:    return SynthUi::coral;
        case FxChain::granularFx:   return SynthUi::azure;
        case FxChain::ringModFx:    return SynthUi::emerald.interpolatedWith(SynthUi::amber, 0.45f);
        case FxChain::resonatorFx:  return SynthUi::accent.interpolatedWith(SynthUi::violet, 0.40f);
        case FxChain::pitchFx:      return SynthUi::violet.interpolatedWith(SynthUi::azure, 0.45f);
        case FxChain::transientFx:  return SynthUi::amber;
        case FxChain::formantFx:    return SynthUi::emerald;
        default:                    return SynthUi::edgeBright;
    }
}

const char* shortEffectName(int type)
{
    static constexpr std::array<const char*, FxChain::numEffects> names {
        "DIST", "CHORUS", "DELAY", "REVERB", "PHASER", "FLANGER", "COMP", "EQ", "CRUSH", "TREM", "", "FX FILTER",
        "TAPE", "STUTTER", "GRAIN", "RING", "METAL", "PITCH", "TRANS", "FORMANT" };
    return names[(size_t) juce::jlimit(0, (int) FxChain::numEffects - 1, type)];
}

const char* mixParameterOf(int type)
{
    static constexpr std::array<const char*, FxChain::numEffects> ids {
        "FX_DIST_MIX", "FX_CHORUS_MIX", "FX_DELAY_MIX", "FX_REVERB_MIX", "FX_PHASER_MIX", "FX_FLANGER_MIX",
        nullptr, nullptr, "FX_CRUSH_MIX", "FX_TREM_DEPTH", nullptr, "FX_FILTER_MIX",
        "FX_TAPE_MIX", "FX_STUTTER_MIX", "FX_GRAIN_MIX", "FX_RING_MIX",
        "FX_RES_MIX", "FX_PITCH_MIX", "FX_TRANS_MIX", "FX_FORMANT_MIX" };
    return ids[(size_t) juce::jlimit(0, (int) FxChain::numEffects - 1, type)];
}

const char* enableParameterOf(int type)
{
    static constexpr std::array<const char*, FxChain::numEffects> ids {
        "FX_DIST_ENABLE", "FX_CHORUS_ENABLE", "FX_DELAY_ENABLE", "FX_REVERB_ENABLE", "FX_PHASER_ENABLE",
        "FX_FLANGER_ENABLE", "FX_COMP_ENABLE", "FX_EQ_ENABLE", "FX_CRUSH_ENABLE", "FX_TREM_ENABLE", nullptr, "FX_FILTER_ENABLE",
        "FX_TAPE_ENABLE", "FX_STUTTER_ENABLE", "FX_GRAIN_ENABLE", "FX_RING_ENABLE",
        "FX_RES_ENABLE", "FX_PITCH_ENABLE", "FX_TRANS_ENABLE", "FX_FORMANT_ENABLE" };
    return ids[(size_t) juce::jlimit(0, (int) FxChain::numEffects - 1, type)];
}

juce::String bankId(const char* id, int bank)
{
    return bank == 0 ? juce::String(id) : "FX2_" + juce::String(id + 3);
}

juce::Path makeEdgePath(const juce::Rectangle<float>& from, const juce::Rectangle<float>& to)
{
    const auto start = juce::Point<float>(from.getRight(), from.getCentreY());
    const auto end   = juce::Point<float>(to.getX(), to.getCentreY());
    const float reach = juce::jmax(14.0f, std::abs(end.x - start.x) * 0.48f);
    juce::Path p;
    p.startNewSubPath(start);
    p.cubicTo(start.translated(reach, 0.0f), end.translated(-reach, 0.0f), end);
    return p;
}

float pointToPathDistance(const juce::Path& path, juce::Point<float> pt) noexcept
{
    const float len = path.getLength();
    if (len < 1.0f)
        return 1.0e6f;
    float bestSq = 1.0e12f;
    const int samples = juce::jlimit(10, 32, (int) (len / 12.0f));
    for (int i = 1; i < samples; ++i)
    {
        const auto p = path.getPointAlongPath(len * (float) i / (float) samples);
        bestSq = juce::jmin(bestSq, p.getDistanceSquaredFrom(pt));
    }
    return std::sqrt(bestSq);
}
} // namespace

//==============================================================================
SignalFlowComponent::SignalFlowComponent(SkiftAudioProcessor& processorToShow)
    : processor(processorToShow)
{
    setTitle("Signal flow");
    setOpaque(true);

    auto styleBtn = [](juce::TextButton& b, const juce::String& tip)
    {
        b.setTooltip(tip);
        b.getProperties().set("mapButton", true);
        b.setColour(juce::TextButton::buttonColourId, SynthUi::control);
        b.setColour(juce::TextButton::textColourOffId, SynthUi::textMuted);
        b.setColour(juce::TextButton::buttonOnColourId, SynthUi::accent.withAlpha(0.28f));
        b.setColour(juce::TextButton::textColourOnId, SynthUi::text);
    };

    static const std::array<const char*, 4> routingTips {{
        "Routing A: Voices > Filters > FX-Sequencer > FX Rack",
        "Routing B: Distortion Drive > Filters > FX-Sequencer > FX Rack",
        "Routing C: Tone FX > FX-Sequencer > Delay & Reverb",
        "Routing D: FX Rack + FX-Sequencer in Parallel"
    }};
    for (int i = 0; i < 4; ++i)
    {
        auto& btn = routingModeButtons[(size_t) i];
        btn.setButtonText(juce::String::charToString((juce::juce_wchar) ('A' + i)));
        styleBtn(btn, routingTips[(size_t) i]);
        SynthUi::markAsTab(btn);
        btn.setColour(juce::TextButton::buttonOnColourId, SynthUi::azure.withAlpha(0.32f));
        btn.setColour(juce::TextButton::textColourOnId, SynthUi::azure.brighter(0.35f));
        btn.onClick = [this, i]
        {
            setParameterValue("SIGNAL_ROUTING", (float) i);
            if (i == 1)
                setParameterValue("FX_DIST_ENABLE", 1.0f);
            rebuild();
            layoutNodes();
            evaluate();
            syncHeaderButtons();
            lastDrawSignature = 0;
            repaint();
        };
        addAndMakeVisible(btn);
    }

    styleBtn(filterRouteButton, "Cycle filter topology: Parallel (F1 || F2), Series (F1 -> F2), or Series (F2 -> F1).");
    filterRouteButton.onClick = [this]
    {
        const int cur = juce::jlimit(0, 2, (int) parameter("FILTER_ROUTING", 0.0f));
        setParameterValue("FILTER_ROUTING", (float) ((cur + 1) % 3));
        rebuild();
        layoutNodes();
        evaluate();
        syncHeaderButtons();
        lastDrawSignature = 0;
        repaint();
    };
    addAndMakeVisible(filterRouteButton);

    styleBtn(drivePreButton, "Route Distortion Bank A before the filters (Drive > Filter).");
    drivePreButton.setClickingTogglesState(true);
    drivePreButton.onClick = [this]
    {
        const bool wantPre = drivePreButton.getToggleState();
        setParameterValue("SIGNAL_ROUTING", wantPre ? 1.0f : 0.0f);
        if (wantPre)
            setParameterValue("FX_DIST_ENABLE", 1.0f);
        rebuild();
        layoutNodes();
        evaluate();
        syncHeaderButtons();
        lastDrawSignature = 0;
        repaint();
    };
    addAndMakeVisible(drivePreButton);

    styleBtn(resetFlowButton, "Reset all FX and FX-SEQ buses back to clean serial Bus A.");
    resetFlowButton.onClick = [this] { resetFlowRouting(); };
    addAndMakeVisible(resetFlowButton);

    styleBtn(closeButton, "Close the signal-flow view");
    closeButton.onClick = [this] { if (onClose) onClose(); };
    addAndMakeVisible(closeButton);

    syncHeaderButtons();
}

SignalFlowComponent::~SignalFlowComponent()
{
    stopTimer();
    if (running)
        processor.setSignalTapsWanted(false);
}

void SignalFlowComponent::applyTheme()
{
    for (auto& b : routingModeButtons)
    {
        b.setColour(juce::TextButton::buttonColourId, SynthUi::control);
        b.setColour(juce::TextButton::textColourOffId, SynthUi::textMuted);
        b.setColour(juce::TextButton::buttonOnColourId, SynthUi::azure.withAlpha(0.32f));
        b.setColour(juce::TextButton::textColourOnId, SynthUi::azure.brighter(0.35f));
    }
    for (auto* b : { &filterRouteButton, &drivePreButton, &resetFlowButton, &closeButton })
    {
        b->setColour(juce::TextButton::buttonColourId, SynthUi::control);
        b->setColour(juce::TextButton::textColourOffId, SynthUi::textMuted);
        b->setColour(juce::TextButton::buttonOnColourId, SynthUi::accent.withAlpha(0.28f));
        b->setColour(juce::TextButton::textColourOnId, SynthUi::text);
    }
    rebuild();
    layoutNodes();
    evaluate();
    syncHeaderButtons();
    lastDrawSignature = 0;
    repaint();
}

void SignalFlowComponent::visibilityChanged()
{
    updateRunState();
}

void SignalFlowComponent::updateRunState()
{
    const bool shouldRun = isVisible();
    if (shouldRun == running)
        return;

    running = shouldRun;
    processor.setSignalTapsWanted(running);
    if (running)
    {
        frameTick = 0;
        state = {};
        lastDrawSignature = 0;
        startTimerHz(30);
        timerCallback();
    }
    else
    {
        stopTimer();
    }
}

void SignalFlowComponent::resized()
{
    auto top = getLocalBounds().removeFromTop(30).reduced(6, 4);
    closeButton.setBounds(top.removeFromRight(62));
    top.removeFromRight(4);
    resetFlowButton.setBounds(top.removeFromRight(104));
    top.removeFromRight(4);
    drivePreButton.setBounds(top.removeFromRight(76));
    top.removeFromRight(4);
    filterRouteButton.setBounds(top.removeFromRight(68));
    top.removeFromRight(10);
    // Routing preset buttons A / B / C / D (laid out left-to-right)
    constexpr int modeBtnW = 24, modeGap = 3;
    auto modeStrip = top.removeFromRight(4 * modeBtnW + 3 * modeGap);
    for (int i = 0; i < 4; ++i)
    {
        routingModeButtons[(size_t) i].setBounds(modeStrip.removeFromLeft(modeBtnW));
        modeStrip.removeFromLeft(modeGap);
    }

    layoutNodes();
    lastDrawSignature = 0;
}

float SignalFlowComponent::tap(int id) const noexcept
{
    return processor.getSignalTap(id);
}

float SignalFlowComponent::parameter(const char* id, float fallback) const noexcept
{
    const auto* raw = processor.apvts.getRawParameterValue(id);
    return raw != nullptr ? raw->load() : fallback;
}

void SignalFlowComponent::setParameterValue(const juce::String& id, float rawValue)
{
    if (auto* p = processor.apvts.getParameter(id))
    {
        const float norm = juce::jlimit(0.0f, 1.0f, p->convertTo0to1(rawValue));
        p->beginChangeGesture();
        p->setValueNotifyingHost(norm);
        p->endChangeGesture();
    }
}

void SignalFlowComponent::syncHeaderButtons()
{
    const int filterRouting = juce::jlimit(0, 2, (int) parameter("FILTER_ROUTING", 0.0f));
    static const char* labels[3] { "F1 || F2", "F1 -> F2", "F2 -> F1" };
    filterRouteButton.setButtonText(labels[filterRouting]);

    const int sigRouting = juce::jlimit(0, 3, (int) parameter("SIGNAL_ROUTING", 0.0f));
    drivePreButton.setToggleState(sigRouting == 1, juce::dontSendNotification);
    for (int i = 0; i < 4; ++i)
        routingModeButtons[(size_t) i].setToggleState(i == sigRouting, juce::dontSendNotification);
}

void SignalFlowComponent::resetFlowRouting()
{
    for (int slot = 1; slot <= FxChain::numSlots; ++slot)
        setParameterValue("FX_SLOT_" + juce::String(slot) + "_BUS", 0.0f);
    setParameterValue("GLITCH_FLOW_BUS", 0.0f);
    setParameterValue("GLITCH_FLOW_POS", 0.0f);
    if ((int) parameter("SIGNAL_ROUTING", 0.0f) == 3)
        setParameterValue("SIGNAL_ROUTING", 0.0f);
    rebuild();
    layoutNodes();
    evaluate();
    syncHeaderButtons();
    lastDrawSignature = 0;
    repaint();
}

//==============================================================================
int SignalFlowComponent::addNode(Node::Kind kind, int key, const juce::String& title, juce::Colour colour, int column, float lane)
{
    Node node;
    node.kind = kind;
    node.key = key;
    node.title = title;
    node.colour = colour;
    node.column = column;
    node.lane = lane;
    nodes.push_back(std::move(node));
    return (int) nodes.size() - 1;
}

void SignalFlowComponent::addInput(int node, int source)
{
    if (node < 0 || source < 0 || node == source)
        return;
    auto& inputs = nodes[(size_t) node].inputs;
    if (std::find(inputs.begin(), inputs.end(), source) == inputs.end())
        inputs.push_back(source);
}

// Builds the ACTIVE-ONLY signal graph with multi-bus post-amp routing
void SignalFlowComponent::rebuild()
{
    using P = SkiftAudioProcessor;
    using Kind = Node::Kind;
    nodes.clear();

    const int filterRouting = juce::jlimit(0, 2, (int) parameter("FILTER_ROUTING", 0.0f));
    const int signalRouting = juce::jlimit(0, 3, (int) parameter("SIGNAL_ROUTING", 0.0f));
    const bool filter1On = parameter("FILTER1_ENABLE", 1.0f) >= 0.5f;
    const bool filter2On = parameter("FILTER2_ENABLE", 1.0f) >= 0.5f;
    const bool driveFirst = signalRouting == 1
                         && parameter("FX_DIST_ENABLE", 0.0f) >= 0.5f
                         && parameter("FX_DIST_MIX", 0.5f) > 0.001f;
    const bool sequencerOn = parameter("GLITCH_ENABLE", 0.0f) >= 0.5f;
    const float filterMix = juce::jlimit(0.0f, 1.0f, parameter("FILTER_MIX", 0.5f));
    const int glitchFlowBus = juce::jlimit(0, 3, (int) parameter("GLITCH_FLOW_BUS", 0.0f));
    const int glitchFlowPos = juce::jlimit(0, FxChain::numSlots, (int) parameter("GLITCH_FLOW_POS", 0.0f));

    int column = 0;

    // 1. Active Oscillators (if all 3 are off, show all 3 dimmed so the user can see why there's no signal)
    std::array<bool, 3> oscActive {};
    int activeOscCount = 0;
    for (int i = 0; i < 3; ++i)
    {
        const juce::String prefix = "OSC" + juce::String(i + 1);
        oscActive[(size_t) i] = parameter((prefix + "_ENABLE").toRawUTF8(), 1.0f) >= 0.5f;
        if (oscActive[(size_t) i])
            ++activeOscCount;
    }

    std::array<int, 3> osc { -1, -1, -1 };
    const bool showAllOscFallback = (activeOscCount == 0);
    const int shownOscs = showAllOscFallback ? 3 : activeOscCount;
    int shownIdx = 0;
    for (int i = 0; i < 3; ++i)
    {
        if (! showAllOscFallback && ! oscActive[(size_t) i])
            continue;
        const float lane = shownOscs == 1 ? 0.50f
                         : shownOscs == 2 ? (shownIdx == 0 ? 0.28f : 0.72f)
                                          : (0.18f + 0.32f * (float) shownIdx);
        ++shownIdx;
        osc[(size_t) i] = addNode(Kind::osc, i, "OSC " + juce::String(i + 1), SynthUi::accent, column, lane);
        auto& node = nodes[(size_t) osc[(size_t) i]];
        node.oscIndex = i;
        node.off = ! oscActive[(size_t) i];
        node.sub = node.off ? "OFF" : "DRAG CABLE";
        node.rawOut = node.off ? 0.0f : tap(P::tapOsc1 + i);
    }
    ++column;

    // 2. Optional Pre-Filter Drive (only when active)
    int drive = -1;
    if (driveFirst)
    {
        drive = addNode(Kind::drive, keyDrive, "DRIVE", effectColour(FxChain::distortion), column, 0.5f);
        for (int i = 0; i < 3; ++i)
            if (osc[(size_t) i] >= 0 && ! nodes[(size_t) osc[(size_t) i]].off)
                addInput(drive, osc[(size_t) i]);
        nodes[(size_t) drive].rawOut = tap(P::tapDrive);
        nodes[(size_t) drive].sub = "PRE-FILTER";
        ++column;
    }

    // 3. Active Filters only (if both off, oscillators route directly to AMP)
    int filter1 = -1, filter2 = -1;
    const bool bothFiltersOn = filter1On && filter2On;
    const bool series = bothFiltersOn && filterRouting != 0;

    if (bothFiltersOn)
    {
        if (! series)
        {
            filter1 = addNode(Kind::filter, keyFilter1, "FILTER 1", SynthUi::amber, column, 0.28f);
            filter2 = addNode(Kind::filter, keyFilter2, "FILTER 2", SynthUi::amber, column, 0.72f);
            ++column;
        }
        else if (filterRouting == 1)
        {
            filter1 = addNode(Kind::filter, keyFilter1, "FILTER 1", SynthUi::amber, column, 0.50f);
            filter2 = addNode(Kind::filter, keyFilter2, "FILTER 2", SynthUi::amber, column + 1, 0.50f);
            column += 2;
        }
        else
        {
            filter2 = addNode(Kind::filter, keyFilter2, "FILTER 2", SynthUi::amber, column, 0.50f);
            filter1 = addNode(Kind::filter, keyFilter1, "FILTER 1", SynthUi::amber, column + 1, 0.50f);
            column += 2;
        }
    }
    else if (filter1On)
    {
        filter1 = addNode(Kind::filter, keyFilter1, "FILTER 1", SynthUi::amber, column, 0.50f);
        ++column;
    }
    else if (filter2On)
    {
        filter2 = addNode(Kind::filter, keyFilter2, "FILTER 2", SynthUi::amber, column, 0.50f);
        ++column;
    }

    const auto describeFilter = [&](int index, int fIdx, const char* typeId, float inTap, float outTap)
    {
        auto& node = nodes[(size_t) index];
        node.filterIndex = fIdx;
        node.measuredIn = true;
        node.rawIn = inTap;
        node.rawOut = outTap;
        const auto models = MultiFilter::getModelNames();
        node.sub = models[juce::jlimit(0, models.size() - 1, (int) parameter(typeId, 0.0f))];
    };
    if (filter1 >= 0) describeFilter(filter1, 0, "FILTER_TYPE",  tap(P::tapFilter1In), tap(P::tapFilter1Out));
    if (filter2 >= 0) describeFilter(filter2, 1, "FILTER2_TYPE", tap(P::tapFilter2In), tap(P::tapFilter2Out));

    std::vector<int> toAmp;
    for (int i = 0; i < 3; ++i)
    {
        if (osc[(size_t) i] < 0 || nodes[(size_t) osc[(size_t) i]].off)
            continue;
        const juce::String prefix = "OSC" + juce::String(i + 1);
        const bool to1 = filter1On && parameter((prefix + "_FILTER_ENABLE").toRawUTF8(), 1.0f) >= 0.5f;
        const bool to2 = filter2On && parameter((prefix + "_FILTER2_ENABLE").toRawUTF8(), 0.0f) >= 0.5f;
        const int source = drive >= 0 ? drive : osc[(size_t) i];

        if (! to1 && ! to2)
            toAmp.push_back(source);
        else if (! bothFiltersOn)
        {
            if (to1 && filter1 >= 0)      addInput(filter1, source);
            else if (to2 && filter2 >= 0) addInput(filter2, source);
            else                          toAmp.push_back(source);
        }
        else if (filterRouting == 0)
        {
            if (to1) addInput(filter1, source);
            if (to2) addInput(filter2, source);
        }
        else if (filterRouting == 1)
            addInput(to1 ? filter1 : filter2, source);
        else
            addInput(to2 ? filter2 : filter1, source);
    }
    if (series)
    {
        if (filterRouting == 1) addInput(filter2, filter1);
        else                    addInput(filter1, filter2);
    }

    // Filter outputs -> AMP
    const float gain1 = juce::jmin(1.0f, 2.0f * (1.0f - filterMix));
    const float gain2 = juce::jmin(1.0f, 2.0f * filterMix);
    std::vector<int> filtersToAmp;
    if (bothFiltersOn)
    {
        if (filterRouting == 0)      { if (gain1 > 0.0f) filtersToAmp.push_back(filter1); if (gain2 > 0.0f) filtersToAmp.push_back(filter2); }
        else if (filterRouting == 1) { if (filterMix > 0.0f) filtersToAmp.push_back(filter2); if (gain2 < 1.0f) filtersToAmp.push_back(filter1); }
        else                         { if (filterMix < 1.0f) filtersToAmp.push_back(filter1); if (gain1 < 1.0f) filtersToAmp.push_back(filter2); }
    }
    else if (filter1 >= 0) filtersToAmp.push_back(filter1);
    else if (filter2 >= 0) filtersToAmp.push_back(filter2);

    // 4. Amp
    const int amp = addNode(Kind::amp, keyAmp, "AMP", SynthUi::emerald, column, 0.50f);
    nodes[(size_t) amp].measuredIn = true;
    nodes[(size_t) amp].rawIn = tap(P::tapAmpIn);
    nodes[(size_t) amp].rawOut = tap(P::tapAmpOut);
    nodes[(size_t) amp].sub = "ENVELOPE";
    for (const int source : toAmp)        addInput(amp, source);
    for (const int source : filtersToAmp) addInput(amp, source);
    ++column;
    postAmpStartCol = column;

    // 5. Collect ONLY ACTIVE rack effects (enabled && mix > 0) with their slot index and Bus assignment
    struct ActiveStage
    {
        bool isSeq { false };
        int slotIndex { -1 };
        int rackId { -1 };
        int bus { 0 }; // 0=Bus A, 1=Bus B, 2=Post
    };

    std::array<std::vector<ActiveStage>, 3> busStages;
    bool anyCustomBus = (glitchFlowBus != 0);
    std::array<bool, FxChain::numRackIds> seen {};

    struct ActiveSlotInfo { int slot; int rackId; int bus; };
    std::vector<ActiveSlotInfo> activeSlots;
    for (int slot = 0; slot < FxChain::numSlots; ++slot)
    {
        const int rackId = (int) parameter(("FX_SLOT_" + juce::String(slot + 1)).toRawUTF8(), (float) FxChain::emptySlot);
        const int bus = juce::jlimit(0, 2, (int) parameter(("FX_SLOT_" + juce::String(slot + 1) + "_BUS").toRawUTF8(), 0.0f));
        if (! FxChain::isRackEffect(rackId) || seen[(size_t) rackId])
            continue;
        seen[(size_t) rackId] = true;
        if (signalRouting == 1 && rackId == FxChain::distortion)
            continue; // already shown as pre-filter DRIVE
        const int type = FxChain::typeOfRackId(rackId);
        const int bank = FxChain::bankOfRackId(rackId);
        const bool enabled = parameter(bankId(enableParameterOf(type), bank).toRawUTF8(), 0.0f) >= 0.5f;
        const char* mixId = mixParameterOf(type);
        const bool mixed = mixId == nullptr || parameter(bankId(mixId, bank).toRawUTF8(), 1.0f) > 0.001f;
        if (! enabled || ! mixed)
            continue; // ACTIVE ONLY!
        if (bus != 0)
            anyCustomBus = true;
        activeSlots.push_back({ slot, rackId, bus });
    }

    if (anyCustomBus)
    {
        const int effSeqBus = glitchFlowBus > 0 ? (glitchFlowBus - 1) : (signalRouting == 3 ? 1 : 0);
        const int effSeqPos = glitchFlowBus > 0 ? glitchFlowPos : 0;

        for (int b = 0; b < 3; ++b)
        {
            bool seqInserted = false;
            for (const auto& s : activeSlots)
            {
                if (sequencerOn && effSeqBus == b && ! seqInserted && s.slot >= effSeqPos)
                {
                    busStages[(size_t) b].push_back({ true, effSeqPos, -1, b });
                    seqInserted = true;
                }
                if (s.bus == b)
                    busStages[(size_t) b].push_back({ false, s.slot, s.rackId, b });
            }
            if (sequencerOn && effSeqBus == b && ! seqInserted)
                busStages[(size_t) b].push_back({ true, effSeqPos, -1, b });
        }
    }
    else
    {
        // Standard legacy routing (all active effects only!)
        if (signalRouting == 3)
        {
            if (sequencerOn)
                busStages[1].push_back({ true, 0, -1, 1 });
            for (const auto& s : activeSlots)
                busStages[0].push_back({ false, s.slot, s.rackId, 0 });
        }
        else if (signalRouting == 2)
        {
            for (const auto& s : activeSlots)
                if (! FxChain::isTimeEffect(FxChain::typeOfRackId(s.rackId)))
                    busStages[0].push_back({ false, s.slot, s.rackId, 0 });
            if (sequencerOn)
                busStages[0].push_back({ true, 0, -1, 0 });
            for (const auto& s : activeSlots)
                if (FxChain::isTimeEffect(FxChain::typeOfRackId(s.rackId)))
                    busStages[0].push_back({ false, s.slot, s.rackId, 0 });
        }
        else
        {
            if (sequencerOn)
                busStages[0].push_back({ true, 0, -1, 0 });
            for (const auto& s : activeSlots)
                busStages[0].push_back({ false, s.slot, s.rackId, 0 });
        }
    }

    const bool hasBusB = ! busStages[1].empty();
    const bool draggingModule = (dragMode == DragMode::module);
    parallelLanesVisible = hasBusB || draggingModule;

    const auto emitStageNode = [&](const ActiveStage& st, int col, float lane, int prevNode) -> int
    {
        if (st.isSeq)
        {
            const int idx = addNode(Kind::seq, keySeq, "FX-SEQ", SynthUi::azure, col, lane);
            auto& node = nodes[(size_t) idx];
            node.bus = st.bus;
            node.slotIndex = st.slotIndex;
            node.measuredIn = true;
            node.rawIn = tap(P::tapSeqIn);
            node.rawOut = tap(P::tapSeqOut);
            node.sub = st.bus == 1 ? "BUS B" : (st.bus == 2 ? "POST" : "BUS A");
            addInput(idx, prevNode);
            return idx;
        }
        const int type = FxChain::typeOfRackId(st.rackId);
        const int bank = FxChain::bankOfRackId(st.rackId);
        auto title = juce::String(shortEffectName(type));
        if (bank == 1)
            title << " 2";
        const int idx = addNode(Kind::fx, keyFxBase + st.rackId, title, effectColour(type), col, lane);
        auto& node = nodes[(size_t) idx];
        node.slotIndex = st.slotIndex;
        node.rackId = st.rackId;
        node.bus = st.bus;
        node.sub = st.bus == 1 ? "BUS B" : (st.bus == 2 ? "POST" : "BUS A");
        node.rawOut = processor.getFxEffectLevel(st.rackId);
        addInput(idx, prevNode);
        return idx;
    };

    const float laneA = parallelLanesVisible ? 0.27f : 0.50f;
    const float laneB = 0.73f;

    int tailA = amp;
    int colA = column;
    for (const auto& st : busStages[0])
        tailA = emitStageNode(st, colA++, laneA, tailA);

    int tailB = -1;
    int colB = column;
    if (hasBusB)
    {
        tailB = amp;
        for (const auto& st : busStages[1])
            tailB = emitStageNode(st, colB++, laneB, tailB);
    }

    column = juce::jmax(colA, colB);
    if (draggingModule && colA == postAmpStartCol && colB == postAmpStartCol)
        ++column; // keep visual drop room while dragging the only module
    postSumStartCol = column;

    // 6. Post-Sum Master Bus (runs after Bus A + Bus B merge)
    int tailPost = -1;
    for (size_t i = 0; i < busStages[2].size(); ++i)
    {
        const auto& st = busStages[2][i];
        const int idx = emitStageNode(st, column++, 0.50f, i == 0 ? tailA : tailPost);
        if (i == 0 && tailB >= 0)
            addInput(idx, tailB);
        tailPost = idx;
    }

    // 7. Master Out
    masterCol = column;
    const int master = addNode(Kind::master, keyMaster, "MASTER OUT", SynthUi::text, column, 0.50f);
    nodes[(size_t) master].sub = "OUTPUT";
    nodes[(size_t) master].rawOut = juce::jmax(processor.getOutputMeterLevel(0), processor.getOutputMeterLevel(1));
    if (tailPost >= 0)
    {
        addInput(master, tailPost);
    }
    else
    {
        addInput(master, tailA);
        if (tailB >= 0)
            addInput(master, tailB);
    }
    ++column;
    columnCount = juce::jmax(1, column);

    // Header summary
    const int activeFxCount = (int) activeSlots.size() + (sequencerOn ? 1 : 0);
    routingText = juce::String(activeFxCount) + (activeFxCount == 1 ? " ACTIVE FX" : " ACTIVE FX")
        + (hasBusB ? "  |  BUS A + BUS B PARALLEL" : "  |  SERIAL")
        + (! busStages[2].empty() ? " -> POST" : "")
        + "  //  Drag cables (OSC/Filter) or drag FX (reorder / Bus B / Post)";

    // Propagate unmeasured inputs
    for (auto& node : nodes)
    {
        if (! node.measuredIn && node.kind != Kind::osc)
        {
            node.rawIn = 0.0f;
            for (const int source : node.inputs)
                node.rawIn += nodes[(size_t) source].rawOut;
        }
        if (node.kind == Kind::osc)
            node.rawIn = node.rawOut;
        if (node.bypass)
            node.rawOut = node.rawIn;
    }
}

void SignalFlowComponent::evaluate()
{
    const float release = std::pow(0.86f, 30.0f / (float) UiFrameRate::framesPerSecond(30));
    const auto now = juce::Time::getMillisecondCounter();

    for (auto& node : nodes)
    {
        auto& s = state[(size_t) juce::jlimit(0, (int) state.size() - 1, node.key)];
        s.in = node.rawIn > s.in ? node.rawIn : s.in * release;
        s.out = node.rawOut > s.out ? node.rawOut : s.out * release;
        if (s.in < 1.0e-5f) s.in = 0.0f;
        if (s.out < 1.0e-5f) s.out = 0.0f;
        node.in = s.in;
        node.out = s.out;

        node.stopped = false;
        if (node.kind == Node::Kind::osc || node.bypass || node.off)
        {
            s.candidateFrames = 0;
            continue;
        }

        const float inDb = toDb(node.in), outDb = toDb(node.out);
        const bool dead = inDb > seenAboveDb && (outDb < inDb - lostDropDb || outDb < lostBelowDb);
        s.candidateFrames = dead ? s.candidateFrames + 1 : 0;
        if (s.candidateFrames >= framesBeforeMark)
            s.holdUntilMs = now + markHoldMs;
        node.stopped = static_cast<juce::int32>(s.holdUntilMs - now) > 0 && s.holdUntilMs != 0;
    }

    std::vector<char> behind(nodes.size(), 0);
    for (size_t i = 0; i < nodes.size(); ++i)
    {
        for (const int source : nodes[i].inputs)
            if (nodes[(size_t) source].stopped || behind[(size_t) source])
                behind[i] = 1;
        nodes[i].dimmed = behind[i] != 0 && ! nodes[i].stopped && toDb(nodes[i].in) < seenAboveDb;
    }
}

//==============================================================================
juce::Rectangle<float> SignalFlowComponent::contentArea() const
{
    return getLocalBounds().toFloat().withTrimmedTop(34.0f).reduced(12.0f, 14.0f);
}

void SignalFlowComponent::layoutNodes()
{
    const auto area = contentArea();
    if (area.isEmpty() || columnCount <= 0)
        return;

    const float columnWidth = area.getWidth() / (float) columnCount;
    const float nodeWidth = juce::jlimit(44.0f, 128.0f, columnWidth - juce::jmax(18.0f, columnWidth * 0.26f));
    const float nodeHeight = juce::jlimit(42.0f, 88.0f, area.getHeight() / 3.0f - 8.0f);
    fontScale = juce::jlimit(0.74f, 1.35f, juce::jmin(nodeHeight / 60.0f, nodeWidth / 78.0f));

    for (auto& node : nodes)
    {
        const float cx = area.getX() + ((float) node.column + 0.5f) * columnWidth;
        const float cy = area.getY() + node.lane * area.getHeight();
        node.bounds = juce::Rectangle<float>(nodeWidth, nodeHeight).withCentre({ cx, cy });
    }
}

void SignalFlowComponent::timerCallback()
{
    if (! UiFrameRate::tick(frameTick))
        return;

    const bool eco = UiFrameRate::eco.load(std::memory_order_relaxed);
    if (! eco)
        dashPhase = std::fmod(dashPhase + 36.0f / 30.0f, 12.0f);

    if (dragMode == DragMode::none)
    {
        rebuild();
        layoutNodes();
    }
    evaluate();
    syncHeaderButtons();

    juce::uint64 signature = 1469598103934665603ull;
    const auto mix = [&signature](juce::uint64 v) { signature = (signature ^ v) * 1099511628211ull; };
    animating = false;
    for (const auto& node : nodes)
    {
        mix((juce::uint64) juce::roundToInt(toDb(node.in) * 2.0f + 400.0f));
        mix((juce::uint64) juce::roundToInt(toDb(node.out) * 2.0f + 400.0f));
        mix((juce::uint64) (node.stopped ? 3 : 0) + (node.dimmed ? 5 : 0) + (node.bus * 13));
        mix((juce::uint64) node.column * 131 + (juce::uint64) (node.lane * 100.0f));
        mix((juce::uint64) node.sub.hashCode64());
        if (! node.inputs.empty() && toDb(node.out) > floorDb)
            animating = true;
    }
    mix((juce::uint64) routingText.hashCode64());
    mix((juce::uint64) hoverNodeIndex + 37ull * (juce::uint64) (hoverWire.first + 2) + 131ull * (juce::uint64) (hoverWire.second + 2));
    if (dragMode != DragMode::none)
        mix((juce::uint64) juce::roundToInt(dragCurrentPos.x) * 31ull + (juce::uint64) juce::roundToInt(dragCurrentPos.y));
    if (animating && ! eco)
        signature ^= (juce::uint64) (dashPhase * 8.0f) * 0x9e3779b97f4a7c15ull;

    if (signature != lastDrawSignature)
    {
        lastDrawSignature = signature;
        repaint();
    }
}

//==============================================================================
// Interactive Patching & Dragging
//==============================================================================
int SignalFlowComponent::hitTestNode(juce::Point<float> pos) const noexcept
{
    for (int i = (int) nodes.size() - 1; i >= 0; --i)
        if (nodes[(size_t) i].bounds.expanded(2.0f).contains(pos))
            return i;
    return -1;
}

std::pair<int, int> SignalFlowComponent::hitTestWire(juce::Point<float> pos) const noexcept
{
    float bestDist = 8.0f;
    std::pair<int, int> best { -1, -1 };
    for (int toIdx = 0; toIdx < (int) nodes.size(); ++toIdx)
    {
        const auto& to = nodes[(size_t) toIdx];
        for (const int fromIdx : to.inputs)
        {
            const auto& from = nodes[(size_t) fromIdx];
            // Only OSC->Filter and Filter<->Filter cables are directly toggleable by clicking the wire
            const bool toggleable = (from.kind == Node::Kind::osc && to.kind == Node::Kind::filter)
                                 || (from.kind == Node::Kind::filter && to.kind == Node::Kind::filter);
            if (! toggleable)
                continue;
            const float d = pointToPathDistance(makeEdgePath(from.bounds, to.bounds), pos);
            if (d < bestDist)
            {
                bestDist = d;
                best = { fromIdx, toIdx };
            }
        }
    }
    return best;
}

bool SignalFlowComponent::computeDropTarget(juce::Point<float> pos, int& outBus, int& outInsertSlot) const noexcept
{
    const auto area = contentArea();
    if (area.isEmpty() || columnCount <= 0)
        return false;

    const float colW = area.getWidth() / (float) columnCount;
    const float postAmpLeft = area.getX() + (float) postAmpStartCol * colW;
    const float masterLeft  = area.getX() + (float) masterCol * colW;
    const float postZoneX   = area.getX() + (float) postSumStartCol * colW;

    if (pos.x < postAmpLeft - colW * 0.4f)
        return false;

    // Far-right zone (within last 24% of post-amp span or in existing Post-Sum columns) => Post-Sum (Master Bus)
    const float postThreshold = (postSumStartCol < masterCol)
        ? (postZoneX - colW * 0.15f)
        : (masterLeft - juce::jmax(colW * 0.65f, (masterLeft - postAmpLeft) * 0.25f));

    if (pos.x >= postThreshold)
        outBus = 2;
    else
        outBus = pos.y >= area.getCentreY() ? 1 : 0;

    // Find insertion slot among existing active FX nodes on the target bus
    int insertSlot = 0;
    bool foundAny = false;
    int maxSlotOnBus = -1;
    for (const auto& n : nodes)
    {
        if (n.kind != Node::Kind::fx || n.bus != outBus || n.slotIndex < 0)
            continue;
        foundAny = true;
        maxSlotOnBus = juce::jmax(maxSlotOnBus, n.slotIndex);
        if (pos.x > n.bounds.getCentreX())
            insertSlot = n.slotIndex + 1;
    }
    if (! foundAny)
        insertSlot = (outBus == 2) ? FxChain::numSlots - 1 : 0;
    else
        insertSlot = juce::jlimit(0, FxChain::numSlots - 1, insertSlot);

    juce::ignoreUnused(maxSlotOnBus);
    outInsertSlot = insertSlot;
    return true;
}

void SignalFlowComponent::moveSlotInRack(int fromSlot, int toSlot, int newBus)
{
    if (! juce::isPositiveAndBelow(fromSlot, FxChain::numSlots))
        return;
    toSlot = juce::jlimit(0, FxChain::numSlots - 1, toSlot);
    newBus = juce::jlimit(0, 2, newBus);

    std::array<int, FxChain::numSlots> ids {};
    std::array<int, FxChain::numSlots> buses {};
    for (int i = 0; i < FxChain::numSlots; ++i)
    {
        ids[(size_t) i]   = (int) parameter(("FX_SLOT_" + juce::String(i + 1)).toRawUTF8(), (float) FxChain::emptySlot);
        buses[(size_t) i] = juce::jlimit(0, 2, (int) parameter(("FX_SLOT_" + juce::String(i + 1) + "_BUS").toRawUTF8(), 0.0f));
    }

    const int movingId = ids[(size_t) fromSlot];
    if (fromSlot < toSlot)
    {
        for (int i = fromSlot; i < toSlot; ++i)
        {
            ids[(size_t) i]   = ids[(size_t) (i + 1)];
            buses[(size_t) i] = buses[(size_t) (i + 1)];
        }
    }
    else if (fromSlot > toSlot)
    {
        for (int i = fromSlot; i > toSlot; --i)
        {
            ids[(size_t) i]   = ids[(size_t) (i - 1)];
            buses[(size_t) i] = buses[(size_t) (i - 1)];
        }
    }
    ids[(size_t) toSlot]   = movingId;
    buses[(size_t) toSlot] = newBus;

    for (int i = 0; i < FxChain::numSlots; ++i)
    {
        setParameterValue("FX_SLOT_" + juce::String(i + 1), (float) ids[(size_t) i]);
        setParameterValue("FX_SLOT_" + juce::String(i + 1) + "_BUS", (float) buses[(size_t) i]);
    }
}

void SignalFlowComponent::commitCableDrop(int fromIdx, int toIdx)
{
    if (! juce::isPositiveAndBelow(fromIdx, (int) nodes.size())
        || ! juce::isPositiveAndBelow(toIdx, (int) nodes.size())
        || fromIdx == toIdx)
        return;

    const auto from = nodes[(size_t) fromIdx];
    const auto to   = nodes[(size_t) toIdx];

    if (from.kind == Node::Kind::osc && from.oscIndex >= 0)
    {
        const juce::String pfx = "OSC" + juce::String(from.oscIndex + 1);
        if (to.kind == Node::Kind::filter && to.filterIndex == 0)
        {
            const bool cur = parameter((pfx + "_FILTER_ENABLE").toRawUTF8(), 1.0f) >= 0.5f;
            setParameterValue(pfx + "_FILTER_ENABLE", cur ? 0.0f : 1.0f);
        }
        else if (to.kind == Node::Kind::filter && to.filterIndex == 1)
        {
            const bool cur = parameter((pfx + "_FILTER2_ENABLE").toRawUTF8(), 0.0f) >= 0.5f;
            setParameterValue(pfx + "_FILTER2_ENABLE", cur ? 0.0f : 1.0f);
        }
        else if (to.kind == Node::Kind::amp)
        {
            // Direct to Amp (bypass both filters for this oscillator)
            setParameterValue(pfx + "_FILTER_ENABLE", 0.0f);
            setParameterValue(pfx + "_FILTER2_ENABLE", 0.0f);
        }
    }
    else if (from.kind == Node::Kind::filter && to.kind == Node::Kind::filter)
    {
        if (from.filterIndex == 0 && to.filterIndex == 1)
            setParameterValue("FILTER_ROUTING", 1.0f); // F1 -> F2
        else if (from.filterIndex == 1 && to.filterIndex == 0)
            setParameterValue("FILTER_ROUTING", 2.0f); // F2 -> F1
    }
}

void SignalFlowComponent::commitModuleDrop(int draggedIdx, int targetBus, int targetSlot)
{
    if (! juce::isPositiveAndBelow(draggedIdx, (int) nodes.size()))
        return;

    const auto node = nodes[(size_t) draggedIdx];
    if (node.kind == Node::Kind::fx && node.slotIndex >= 0)
    {
        moveSlotInRack(node.slotIndex, targetSlot, targetBus);
    }
    else if (node.kind == Node::Kind::seq)
    {
        setParameterValue("GLITCH_FLOW_BUS", (float) (targetBus + 1)); // 1=Bus A, 2=Bus B, 3=Post
        setParameterValue("GLITCH_FLOW_POS", (float) juce::jlimit(0, FxChain::numSlots, targetSlot));
    }
}

void SignalFlowComponent::toggleWire(int fromIdx, int toIdx)
{
    if (! juce::isPositiveAndBelow(fromIdx, (int) nodes.size())
        || ! juce::isPositiveAndBelow(toIdx, (int) nodes.size()))
        return;

    const auto from = nodes[(size_t) fromIdx];
    const auto to   = nodes[(size_t) toIdx];
    if (from.kind == Node::Kind::osc && to.kind == Node::Kind::filter)
    {
        const juce::String pfx = "OSC" + juce::String(from.oscIndex + 1);
        setParameterValue(to.filterIndex == 0 ? (pfx + "_FILTER_ENABLE") : (pfx + "_FILTER2_ENABLE"), 0.0f);
    }
    else if (from.kind == Node::Kind::filter && to.kind == Node::Kind::filter)
    {
        // Clicking the F1<->F2 series cable splits them back to Parallel!
        setParameterValue("FILTER_ROUTING", 0.0f);
    }
    rebuild();
    layoutNodes();
    evaluate();
    syncHeaderButtons();
    lastDrawSignature = 0;
    repaint();
}

void SignalFlowComponent::showNodeContextMenu(int nodeIdx)
{
    if (! juce::isPositiveAndBelow(nodeIdx, (int) nodes.size()))
        return;

    const auto node = nodes[(size_t) nodeIdx];
    juce::PopupMenu menu;

    if (node.kind == Node::Kind::osc && node.oscIndex >= 0)
    {
        const juce::String pfx = "OSC" + juce::String(node.oscIndex + 1);
        const bool to1 = parameter((pfx + "_FILTER_ENABLE").toRawUTF8(), 1.0f) >= 0.5f;
        const bool to2 = parameter((pfx + "_FILTER2_ENABLE").toRawUTF8(), 0.0f) >= 0.5f;
        menu.addSectionHeader(node.title + " Routing");
        menu.addItem(1, "Send to Filter 1", true, to1);
        menu.addItem(2, "Send to Filter 2", parameter("FILTER2_ENABLE", 1.0f) >= 0.5f, to2);
        menu.addItem(3, "Direct to Amp (Bypass Filters)", true, ! to1 && ! to2);
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this),
            [safe = juce::Component::SafePointer<SignalFlowComponent>(this), pfx, to1, to2](int res)
            {
                if (safe == nullptr || res == 0) return;
                if (res == 1) safe->setParameterValue(pfx + "_FILTER_ENABLE", to1 ? 0.0f : 1.0f);
                if (res == 2) safe->setParameterValue(pfx + "_FILTER2_ENABLE", to2 ? 0.0f : 1.0f);
                if (res == 3) { safe->setParameterValue(pfx + "_FILTER_ENABLE", 0.0f); safe->setParameterValue(pfx + "_FILTER2_ENABLE", 0.0f); }
                safe->rebuild(); safe->layoutNodes(); safe->evaluate(); safe->lastDrawSignature = 0; safe->repaint();
            });
        return;
    }

    if (node.kind == Node::Kind::filter)
    {
        const int cur = juce::jlimit(0, 2, (int) parameter("FILTER_ROUTING", 0.0f));
        menu.addSectionHeader(node.title);
        menu.addItem(1, "Parallel (F1 || F2)", true, cur == 0);
        menu.addItem(2, "Series (F1 -> F2)",   true, cur == 1);
        menu.addItem(3, "Series (F2 -> F1)",   true, cur == 2);
        menu.addSeparator();
        menu.addItem(4, "Disable " + node.title);
        const int fIdx = node.filterIndex;
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this),
            [safe = juce::Component::SafePointer<SignalFlowComponent>(this), fIdx](int res)
            {
                if (safe == nullptr || res == 0) return;
                if (res >= 1 && res <= 3) safe->setParameterValue("FILTER_ROUTING", (float) (res - 1));
                else if (res == 4) safe->setParameterValue(fIdx == 0 ? "FILTER1_ENABLE" : "FILTER2_ENABLE", 0.0f);
                safe->rebuild(); safe->layoutNodes(); safe->evaluate(); safe->syncHeaderButtons(); safe->lastDrawSignature = 0; safe->repaint();
            });
        return;
    }

    if (node.kind == Node::Kind::fx || node.kind == Node::Kind::seq)
    {
        menu.addSectionHeader(node.title + " Signal Bus");
        menu.addItem(1, "Bus A (Main)",     true, node.bus == 0);
        menu.addItem(2, "Bus B (Parallel)", true, node.bus == 1);
        menu.addItem(3, "Post-Sum (Master)",true, node.bus == 2);
        menu.addSeparator();
        menu.addItem(4, "Move Earlier (Left)");
        menu.addItem(5, "Move Later (Right)");
        menu.addSeparator();
        menu.addItem(6, "Turn Off (Remove from Flow)");
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this),
            [safe = juce::Component::SafePointer<SignalFlowComponent>(this), node](int res)
            {
                if (safe == nullptr || res == 0) return;
                if (node.kind == Node::Kind::fx && node.slotIndex >= 0)
                {
                    if (res >= 1 && res <= 3)
                        safe->setParameterValue("FX_SLOT_" + juce::String(node.slotIndex + 1) + "_BUS", (float) (res - 1));
                    else if (res == 4 && node.slotIndex > 0)
                        safe->moveSlotInRack(node.slotIndex, node.slotIndex - 1, node.bus);
                    else if (res == 5 && node.slotIndex + 1 < FxChain::numSlots)
                        safe->moveSlotInRack(node.slotIndex, node.slotIndex + 1, node.bus);
                    else if (res == 6)
                    {
                        const int type = FxChain::typeOfRackId(node.rackId);
                        const int bank = FxChain::bankOfRackId(node.rackId);
                        if (const char* en = enableParameterOf(type))
                            safe->setParameterValue(bankId(en, bank), 0.0f);
                    }
                }
                else if (node.kind == Node::Kind::seq)
                {
                    const int curPos = juce::jlimit(0, FxChain::numSlots, (int) safe->parameter("GLITCH_FLOW_POS", 0.0f));
                    if (res >= 1 && res <= 3)
                        safe->setParameterValue("GLITCH_FLOW_BUS", (float) res);
                    else if (res == 4)
                    {
                        if ((int) safe->parameter("GLITCH_FLOW_BUS", 0.0f) == 0)
                            safe->setParameterValue("GLITCH_FLOW_BUS", (float) (node.bus + 1));
                        safe->setParameterValue("GLITCH_FLOW_POS", (float) juce::jmax(0, curPos - 1));
                    }
                    else if (res == 5)
                    {
                        if ((int) safe->parameter("GLITCH_FLOW_BUS", 0.0f) == 0)
                            safe->setParameterValue("GLITCH_FLOW_BUS", (float) (node.bus + 1));
                        safe->setParameterValue("GLITCH_FLOW_POS", (float) juce::jmin(FxChain::numSlots, curPos + 1));
                    }
                    else if (res == 6)
                        safe->setParameterValue("GLITCH_ENABLE", 0.0f);
                }
                safe->rebuild(); safe->layoutNodes(); safe->evaluate(); safe->syncHeaderButtons(); safe->lastDrawSignature = 0; safe->repaint();
            });
    }
}

void SignalFlowComponent::mouseMove(const juce::MouseEvent& event)
{
    const auto pos = event.position;
    const int newHover = hitTestNode(pos);
    const auto newWire = newHover < 0 ? hitTestWire(pos) : std::pair<int, int> { -1, -1 };

    if (newHover != hoverNodeIndex || newWire != hoverWire)
    {
        hoverNodeIndex = newHover;
        hoverWire = newWire;
        if (newHover >= 0)
        {
            const auto k = nodes[(size_t) newHover].kind;
            setMouseCursor((k == Node::Kind::fx || k == Node::Kind::seq) ? juce::MouseCursor::DraggingHandCursor
                         : (k == Node::Kind::osc || k == Node::Kind::filter) ? juce::MouseCursor::PointingHandCursor
                                                                              : juce::MouseCursor::NormalCursor);
        }
        else if (newWire.first >= 0)
        {
            setMouseCursor(juce::MouseCursor::PointingHandCursor);
        }
        else
        {
            setMouseCursor(juce::MouseCursor::NormalCursor);
        }
        lastDrawSignature = 0;
        repaint();
    }
}

void SignalFlowComponent::mouseExit(const juce::MouseEvent&)
{
    if (dragMode == DragMode::none)
    {
        hoverNodeIndex = -1;
        hoverWire = { -1, -1 };
        setMouseCursor(juce::MouseCursor::NormalCursor);
        lastDrawSignature = 0;
        repaint();
    }
}

void SignalFlowComponent::mouseDown(const juce::MouseEvent& event)
{
    const auto pos = event.position;
    const int hit = hitTestNode(pos);

    if (event.mods.isPopupMenu())
    {
        if (hit >= 0)
            showNodeContextMenu(hit);
        return;
    }

    if (hit < 0)
    {
        const auto wire = hitTestWire(pos);
        if (wire.first >= 0)
            toggleWire(wire.first, wire.second);
        return;
    }

    dragStartPos = dragCurrentPos = pos;
    dragNodeIndex = hit;
    const auto kind = nodes[(size_t) hit].kind;
    if (kind == Node::Kind::osc || kind == Node::Kind::filter)
    {
        dragMode = DragMode::cable;
    }
    else if (kind == Node::Kind::fx || kind == Node::Kind::seq)
    {
        const int draggedKey = nodes[(size_t) hit].key;
        dragMode = DragMode::module;
        dropPreviewBus = nodes[(size_t) hit].bus;
        dropPreviewSlot = nodes[(size_t) hit].slotIndex;
        rebuild();
        layoutNodes();
        // Re-locate dragged node index after rebuild (since parallelLanesVisible may expand)
        for (int i = 0; i < (int) nodes.size(); ++i)
            if (nodes[(size_t) i].key == draggedKey)
                { dragNodeIndex = i; break; }
    }
    else
    {
        dragMode = DragMode::none;
        dragNodeIndex = -1;
    }
    lastDrawSignature = 0;
    repaint();
}

void SignalFlowComponent::mouseDrag(const juce::MouseEvent& event)
{
    if (dragMode == DragMode::none)
        return;

    dragCurrentPos = event.position;
    if (dragMode == DragMode::module)
    {
        int bus = -1, slot = -1;
        if (computeDropTarget(dragCurrentPos, bus, slot))
        {
            dropPreviewBus = bus;
            dropPreviewSlot = slot;
        }
        else
        {
            dropPreviewBus = -1;
            dropPreviewSlot = -1;
        }
    }
    lastDrawSignature = 0;
    repaint();
}

void SignalFlowComponent::mouseUp(const juce::MouseEvent& event)
{
    if (dragMode == DragMode::none)
        return;

    const auto pos = event.position;
    const bool moved = pos.getDistanceFrom(dragStartPos) > 6.0f;

    if (moved)
    {
        if (dragMode == DragMode::cable)
        {
            const int target = hitTestNode(pos);
            if (target >= 0 && target != dragNodeIndex)
                commitCableDrop(dragNodeIndex, target);
        }
        else if (dragMode == DragMode::module && dropPreviewBus >= 0)
        {
            commitModuleDrop(dragNodeIndex, dropPreviewBus, dropPreviewSlot);
        }
    }

    dragMode = DragMode::none;
    dragNodeIndex = -1;
    dropPreviewBus = -1;
    dropPreviewSlot = -1;

    rebuild();
    layoutNodes();
    evaluate();
    syncHeaderButtons();
    lastDrawSignature = 0;
    repaint();
}

//==============================================================================
juce::StringArray SignalFlowComponent::getStoppedNodes() const
{
    juce::StringArray names;
    for (const auto& node : nodes)
        if (node.stopped)
            names.add(node.title);
    return names;
}

juce::String SignalFlowComponent::getTooltip()
{
    if (hoverWire.first >= 0 && hoverWire.second >= 0)
        return "Click wire to disconnect / toggle route";

    const auto pos = getMouseXYRelative().toFloat();
    for (const auto& node : nodes)
        if (node.bounds.contains(pos))
        {
            if (node.kind == Node::Kind::osc)
                return node.title + "  //  Drag cable to Filter 1, Filter 2, or AMP. Right-click for menu.";
            if (node.kind == Node::Kind::filter)
                return node.title + "  //  Drag to the other Filter for series routing. Right-click for menu.";
            if (node.kind == Node::Kind::fx || node.kind == Node::Kind::seq)
                return node.title + "  //  Drag left/right to reorder, down for Parallel Bus B, right for Post-Sum. Right-click for menu.";
            return node.title + "  //  Live level meter (bar = out, tick = in).";
        }
    return "Active-only signal chain. Drag OSC/Filter cables or drag FX modules between Bus A, Parallel Bus B, and Post-Sum.";
}

juce::String SignalFlowComponent::describeNodes() const
{
    juce::String text;
    for (const auto& node : nodes)
        text << node.title.paddedRight(' ', 11) << " in " << juce::String(toDb(node.in), 1).paddedLeft(' ', 7)
             << " dB  out " << juce::String(toDb(node.out), 1).paddedLeft(' ', 7) << " dB"
             << (node.kind == Node::Kind::fx || node.kind == Node::Kind::seq
                     ? (node.bus == 1 ? "  [BUS B]" : (node.bus == 2 ? "  [POST]" : "  [BUS A]")) : "")
             << (node.bypass ? "  bypass" : "") << (node.off ? "  off" : "")
             << (node.stopped ? "  STOPPED" : "") << (node.dimmed ? "  dimmed" : "") << "\n";
    return text;
}

//==============================================================================
void SignalFlowComponent::paintBusLanes(juce::Graphics& g)
{
    const auto area = contentArea();
    if (area.isEmpty() || columnCount <= 0)
        return;

    const float colW = area.getWidth() / (float) columnCount;
    const float fxLeft = area.getX() + (float) postAmpStartCol * colW;
    const float postX  = area.getX() + (float) postSumStartCol * colW;
    const float masterX = area.getX() + (float) masterCol * colW;
    if (masterX - fxLeft < 24.0f)
        return;

    const bool dragging = (dragMode == DragMode::module);
    if (! parallelLanesVisible && ! dragging && postSumStartCol >= masterCol)
        return;

    const float parallelRight = (postSumStartCol < masterCol)
        ? (postX - 4.0f)
        : (dragging ? (masterX - juce::jmax(colW * 0.65f, (masterX - fxLeft) * 0.25f)) : (masterX - 4.0f));

    auto drawZone = [&](juce::Rectangle<float> r, const juce::String& label, juce::Colour col, bool activeDrop)
    {
        if (r.getWidth() < 16.0f || r.getHeight() < 16.0f)
            return;
        g.setColour(col.withAlpha(activeDrop ? 0.16f : 0.05f));
        g.fillRoundedRectangle(r, 5.0f);
        g.setColour(col.withAlpha(activeDrop ? 0.85f : 0.28f));
        g.drawRoundedRectangle(r.reduced(0.5f), 5.0f, activeDrop ? 1.5f : 1.0f);
        g.setFont(juce::FontOptions(8.5f).withStyle("Bold"));
        g.setColour(col.withAlpha(activeDrop ? 0.95f : 0.65f));
        g.drawText(label, r.reduced(6.0f, 2.0f).removeFromTop(12.0f), juce::Justification::centredLeft, false);
    };

    const float midY = area.getCentreY();
    const juce::Rectangle<float> busARect(fxLeft + 2.0f, area.getY() + 2.0f,
                                          juce::jmax(0.0f, parallelRight - fxLeft - 4.0f), midY - area.getY() - 5.0f);
    const juce::Rectangle<float> busBRect(fxLeft + 2.0f, midY + 3.0f,
                                          juce::jmax(0.0f, parallelRight - fxLeft - 4.0f), area.getBottom() - midY - 5.0f);
    drawZone(busARect, "BUS A  //  MAIN", SynthUi::accent, dragging && dropPreviewBus == 0);
    drawZone(busBRect, "BUS B  //  PARALLEL", SynthUi::violet, dragging && dropPreviewBus == 1);

    const float postLeft = parallelRight + 4.0f;
    if (masterX - postLeft > 18.0f)
    {
        const juce::Rectangle<float> postRect(postLeft, area.getY() + 2.0f,
                                              masterX - postLeft - 4.0f, area.getHeight() - 4.0f);
        drawZone(postRect, "POST-SUM", SynthUi::amber, dragging && dropPreviewBus == 2);
    }
}

void SignalFlowComponent::paintEdge(juce::Graphics& g, const Node& from, const Node& to, bool highlighted)
{
    const auto path = makeEdgePath(from.bounds, to.bounds);
    const float norm = from.off ? 0.0f : dbToNorm(toDb(from.out));
    const float behind = (from.dimmed || to.dimmed) ? 0.4f : 1.0f;

    if (highlighted)
    {
        g.setColour(SynthUi::coral.withAlpha(0.95f));
        g.strokePath(path, juce::PathStrokeType(3.0f, juce::PathStrokeType::beveled, juce::PathStrokeType::butt));
        return;
    }

    g.setColour(SynthUi::edge.withAlpha(0.75f * behind));
    g.strokePath(path, juce::PathStrokeType(1.1f, juce::PathStrokeType::beveled, juce::PathStrokeType::butt));

    if (norm <= 0.0f)
        return;

    const auto colour = from.colour.interpolatedWith(SynthUi::activeText, 0.25f);
    g.setColour(colour.withAlpha((0.18f + 0.6f * norm) * behind));
    g.strokePath(path, juce::PathStrokeType(1.2f + 2.2f * norm, juce::PathStrokeType::beveled, juce::PathStrokeType::butt));

    const float length = path.getLength();
    g.setColour(SynthUi::activeText.withAlpha((0.3f + 0.55f * norm) * behind));
    for (float d = dashPhase; d + 5.0f < length; d += 12.0f)
    {
        const auto a = path.getPointAlongPath(d), b = path.getPointAlongPath(d + 5.0f);
        g.drawLine({ a, b }, 1.1f + 0.9f * norm);
    }
}

void SignalFlowComponent::paintNode(juce::Graphics& g, const Node& node, bool hovered, bool dragging)
{
    const float alpha = (node.dimmed ? 0.35f : 1.0f) * (dragging ? 0.45f : 1.0f);
    const auto r = node.bounds;
    const bool passive = node.bypass || node.off;

    g.setColour(SynthUi::panel.withAlpha(passive ? 0.55f : 0.96f));
    g.fillRoundedRectangle(r, 4.0f);

    const auto edgeColour = hovered ? node.colour.brighter(0.35f) : (passive ? SynthUi::edgeBright : node.colour);
    if (passive)
    {
        juce::Path outline;
        outline.addRoundedRectangle(r.reduced(0.5f), 4.0f);
        juce::Path dashed;
        const float dashes[] = { 3.0f, 3.0f };
        juce::PathStrokeType(1.0f).createDashedStroke(dashed, outline, dashes, 2);
        g.setColour(edgeColour.withAlpha(0.7f * alpha));
        g.fillPath(dashed);
    }
    else
    {
        g.setColour(edgeColour.withAlpha((hovered ? 1.0f : 0.82f) * alpha));
        g.drawRoundedRectangle(r.reduced(0.5f), 4.0f, hovered ? 1.8f : 1.2f);
    }

    // Subtle interactive port dots on patchable OSC/Filter/AMP/FX nodes
    if (hovered && (node.kind == Node::Kind::osc || node.kind == Node::Kind::filter))
    {
        g.setColour(node.colour.brighter(0.3f));
        g.fillEllipse(r.getRight() - 4.0f, r.getCentreY() - 4.0f, 8.0f, 8.0f);
    }

    const float fs = fontScale;
    const float pad = 6.0f * fs;
    auto inner = r.reduced(pad, 4.0f * fs);

    const auto textColour = (passive ? SynthUi::textMuted : SynthUi::text).withMultipliedAlpha(alpha);
    g.setColour(textColour);
    g.setFont(juce::FontOptions(11.5f * fs).withStyle("Bold"));
    g.drawFittedText(node.title, inner.removeFromTop(14.0f * fs).toNearestInt(), juce::Justification::centredLeft, 1, 0.7f);

    const float outDb = toDb(node.out);
    const auto dbText = outDb <= floorDb ? juce::String("--") : juce::String(juce::roundToInt(outDb));
    auto infoRow = inner.removeFromTop(12.0f * fs);
    const float dbWidth = 26.0f * fs;
    g.setFont(juce::FontOptions(10.0f * fs));
    g.setColour((outDb > -1.0f ? SynthUi::coral : SynthUi::textMuted).withMultipliedAlpha(alpha));
    g.drawText(dbText, infoRow.removeFromRight(dbWidth).toNearestInt(), juce::Justification::centredRight, false);
    g.setColour(SynthUi::textDim.withMultipliedAlpha(alpha));
    g.drawFittedText(node.sub, infoRow.toNearestInt(), juce::Justification::centredLeft, 1, 0.7f);

    const float meterHeight = juce::jmax(4.0f, 5.0f * fs);
    const auto meter = juce::Rectangle<float>(r.getX() + pad, r.getBottom() - pad - meterHeight + 1.0f, r.getWidth() - 2.0f * pad, meterHeight);
    g.setColour(SynthUi::control.withAlpha(alpha));
    g.fillRect(meter);
    const float norm = node.off ? 0.0f : dbToNorm(outDb);
    if (norm > 0.0f)
    {
        g.setColour((outDb > -1.0f ? SynthUi::coral : (passive ? SynthUi::edgeBright : node.colour.brighter(0.15f))).withAlpha(alpha));
        g.fillRect(meter.withWidth(meter.getWidth() * norm));
    }
    if (! node.off && node.kind != Node::Kind::osc && node.in > 0.0f)
    {
        const float x = meter.getX() + meter.getWidth() * dbToNorm(toDb(node.in));
        g.setColour(SynthUi::activeText.withAlpha(0.85f * alpha));
        g.fillRect(juce::Rectangle<float>(x - 0.75f, meter.getY() - 2.0f, 1.5f, meter.getHeight() + 4.0f));
    }

    if (node.stopped)
    {
        g.setColour(warningColour().withAlpha(0.22f));
        g.drawRoundedRectangle(r.expanded(2.0f), 5.0f, 4.0f);
        g.setColour(warningColour());
        g.drawRoundedRectangle(r.expanded(1.0f), 5.0f, 2.0f);

        const juce::String label = "SIGNAL STOPS HERE";
        const auto font = juce::FontOptions(8.5f * juce::jmax(1.0f, fs * 0.95f)).withStyle("Bold");
        const float textWidth = juce::GlyphArrangement::getStringWidth(juce::Font(font), label);
        auto tag = juce::Rectangle<float>(textWidth + 10.0f, 12.0f * juce::jmax(1.0f, fs * 0.95f))
                       .withCentre({ r.getCentreX(), r.getY() });
        tag = tag.withX(juce::jlimit(0.0f, juce::jmax(0.0f, (float) getWidth() - tag.getWidth()), tag.getX()));
        g.setColour(warningColour());
        g.fillRoundedRectangle(tag, 2.0f);
        g.setColour(SynthUi::background);
        g.setFont(font);
        g.drawText(label, tag, juce::Justification::centred, false);
    }
}

void SignalFlowComponent::paintDragOverlay(juce::Graphics& g)
{
    if (dragMode == DragMode::none || ! juce::isPositiveAndBelow(dragNodeIndex, (int) nodes.size()))
        return;

    const auto& src = nodes[(size_t) dragNodeIndex];
    if (dragMode == DragMode::cable)
    {
        const auto start = juce::Point<float>(src.bounds.getRight(), src.bounds.getCentreY());
        const auto end   = dragCurrentPos;
        const float reach = juce::jmax(20.0f, std::abs(end.x - start.x) * 0.45f);
        juce::Path cable;
        cable.startNewSubPath(start);
        cable.cubicTo(start.translated(reach, 0.0f), end.translated(-reach, 0.0f), end);

        g.setColour(src.colour.withAlpha(0.32f));
        g.strokePath(cable, juce::PathStrokeType(5.0f, juce::PathStrokeType::beveled, juce::PathStrokeType::butt));
        g.setColour(src.colour.brighter(0.35f));
        g.strokePath(cable, juce::PathStrokeType(2.0f, juce::PathStrokeType::beveled, juce::PathStrokeType::butt));
        g.fillEllipse(end.x - 4.5f, end.y - 4.5f, 9.0f, 9.0f);

        // Highlight valid drop targets (Filters + AMP for OSC; the other Filter for Filter)
        for (int i = 0; i < (int) nodes.size(); ++i)
        {
            if (i == dragNodeIndex) continue;
            const auto& n = nodes[(size_t) i];
            const bool valid = (src.kind == Node::Kind::osc && (n.kind == Node::Kind::filter || n.kind == Node::Kind::amp))
                            || (src.kind == Node::Kind::filter && n.kind == Node::Kind::filter);
            if (! valid) continue;
            const bool hit = n.bounds.expanded(4.0f).contains(dragCurrentPos);
            g.setColour(n.colour.withAlpha(hit ? 0.95f : 0.45f));
            g.drawRoundedRectangle(n.bounds.expanded(hit ? 3.0f : 1.5f), 5.0f, hit ? 2.5f : 1.2f);
        }
    }
    else if (dragMode == DragMode::module)
    {
        // Floating ghost module following cursor
        auto ghost = src.bounds.withCentre(dragCurrentPos);
        g.setColour(SynthUi::panel.withAlpha(0.88f));
        g.fillRoundedRectangle(ghost, 4.0f);
        g.setColour(src.colour.brighter(0.25f));
        g.drawRoundedRectangle(ghost, 4.0f, 2.0f);
        g.setFont(juce::FontOptions(11.0f * fontScale).withStyle("Bold"));
        g.setColour(SynthUi::text);
        const juce::String busLabel = dropPreviewBus == 1 ? " -> BUS B"
                                    : dropPreviewBus == 2 ? " -> POST"
                                    : dropPreviewBus == 0 ? " -> BUS A" : "";
        g.drawFittedText(src.title + busLabel, ghost.reduced(4.0f).toNearestInt(), juce::Justification::centred, 1, 0.7f);
    }
}

void SignalFlowComponent::paint(juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    g.fillAll(SynthUi::background);
    SynthUi::drawModulePanel(g, bounds, {}, SynthUi::accentSoft);

    // Header
    auto header = bounds.reduced(12.0f, 0.0f).removeFromTop(30.0f);
    header.removeFromRight(448.0f); // space for A/B/C/D, F1||F2, DRIVE PRE, RESET ROUTING, CLOSE
    g.setColour(SynthUi::activeText);
    g.setFont(juce::Font(juce::FontOptions(13.5f).withStyle("Bold")).withExtraKerningFactor(0.05f));
    g.drawText("SIGNAL FLOW", header.removeFromLeft(116.0f), juce::Justification::centredLeft, false);

    const auto stopped = getStoppedNodes();
    g.setFont(juce::FontOptions(11.5f));
    if (stopped.isEmpty())
    {
        g.setColour(SynthUi::text.withAlpha(0.92f));
        g.drawFittedText(routingText, header.toNearestInt(), juce::Justification::centredLeft, 1, 0.88f);
    }
    else
    {
        g.setColour(warningColour());
        g.drawFittedText("SIGNAL STOPS AT " + stopped.joinIntoString(", ") + "   |   " + routingText,
                         header.toNearestInt(), juce::Justification::centredLeft, 1, 0.88f);
    }

    paintBusLanes(g);

    for (int toIdx = 0; toIdx < (int) nodes.size(); ++toIdx)
        for (const int fromIdx : nodes[(size_t) toIdx].inputs)
            paintEdge(g, nodes[(size_t) fromIdx], nodes[(size_t) toIdx],
                      hoverWire.first == fromIdx && hoverWire.second == toIdx);

    for (int i = 0; i < (int) nodes.size(); ++i)
        paintNode(g, nodes[(size_t) i], i == hoverNodeIndex,
                  dragMode == DragMode::module && i == dragNodeIndex);

    paintDragOverlay(g);

    if (nodes.empty())
    {
        g.setColour(SynthUi::textDim);
        g.drawText("waiting for the audio engine", getLocalBounds(), juce::Justification::centred, false);
    }
}
