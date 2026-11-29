// LfoComponent, part 2: everything that is drawn and edited with the mouse inside the sequencer displays.
//   - FX-Sequencer: loop brace, TUNE text row, nine lanes with bypass / random per lane, saved patterns
//   - ARP / SEQ tab: the MIDI pattern sequencer and the macro automation keyframe lane

#include "LfoComponent.h"
#include "Theme.h"
#include "../Data/ArpSeqPresets.h"
#include "../Data/MacroAutomation.h"
#include "../PluginProcessor.h"
#include <cmath>

namespace
{
std::array<juce::Colour, GlitchStepEngine::numLanes> laneColours()
{
    // Cohesive modern sci-fi tribal palette: bone/chalk, oxidized teal, desert ochre, terracotta & ash
    if (SynthUi::isLightTheme)
    {
        return {
            juce::Colour(0xff1b262c), // 0 GATE   - Obsidian Ink
            juce::Colour(0xff9c4a32), // 1 CHOP   - Terracotta Clay
            juce::Colour(0xff8c6d3b), // 2 FILT   - Desert Ochre
            juce::Colour(0xff2c6e73), // 3 REV    - Oxidized Teal
            juce::Colour(0xff3b4a54), // 4 TIME   - Slate Iron
            juce::Colour(0xff2c6e73), // 5 TUNE   - Oxidized Teal
            juce::Colour(0xffa64232), // 6 ACCENT - Ritual Rust
            juce::Colour(0xff525866), // 7 BEND   - Basalt Ash
            juce::Colour(0xff7d6238), // 8 HOLD   - Raw Umber
            juce::Colour(0xff2b6478)  // 9 ECHO   - Deep Cyan Ink
        };
    }
    if (SynthUi::isHardwareSkin())
    {
        // Cool neon set on the hardware skin: blues, teal and violet, with rose and one warm accent
        return {
            juce::Colour(0xffe6ebf5), // 0 GATE   - Soft White
            juce::Colour(0xffff6b93), // 1 CHOP   - Rose
            juce::Colour(0xff5ab4ff), // 2 FILT   - Sky Blue
            juce::Colour(0xff9d8cff), // 3 REV    - Violet
            juce::Colour(0xff3fd2c7), // 4 TIME   - Teal
            juce::Colour(0xff4fd8ff), // 5 TUNE   - Cyan
            juce::Colour(0xffffb65c), // 6 ACCENT - Warm Amber
            juce::Colour(0xffa9b4cc), // 7 BEND   - Slate
            juce::Colour(0xff7c9dff), // 8 HOLD   - Periwinkle
            juce::Colour(0xff37c8f0)  // 9 ECHO   - Aqua
        };
    }
    return {
        juce::Colour(0xffdce4e8), // 0 GATE   - Chalk Bone (primary anchor)
        juce::Colour(0xffd47255), // 1 CHOP   - Terracotta Ember
        juce::Colour(0xffcfb07a), // 2 FILT   - Desert Sand / Ochre
        juce::Colour(0xff5ec2c6), // 3 REV    - Oxidized Cyber Teal
        juce::Colour(0xff9eb8b4), // 4 TIME   - Pale Sage Ash
        juce::Colour(0xff72d4cf), // 5 TUNE   - Ice Cyan
        juce::Colour(0xffde8860), // 6 ACCENT - Burnt Copper
        juce::Colour(0xffa6b4c8), // 7 BEND   - Silver Slate
        juce::Colour(0xffbfa06e), // 8 HOLD   - Warm Sandstone
        juce::Colour(0xff6db8d4)  // 9 ECHO   - Cold Horizon Cyan
    };
}

juce::Colour macroColour(int macro)
{
    const std::array<juce::Colour, 4> colours { SynthUi::accent, SynthUi::violet, SynthUi::amber, SynthUi::emerald };
    return colours[(size_t) juce::jlimit(0, 3, macro)];
}

float rawParam(juce::AudioProcessorValueTreeState& apvts, const juce::String& id, float fallback = 0.0f)
{
    const auto* raw = apvts.getRawParameterValue(id);
    return raw != nullptr ? raw->load() : fallback;
}

void setParam(juce::AudioProcessorValueTreeState& apvts, const juce::String& id, float value)
{
    if (auto* param = apvts.getParameter(id))
        param->setValueNotifyingHost(param->convertTo0to1(value));
}

juce::File patternDirectory()
{
    return AppPaths::productDirectory().getChildFile("FX Patterns");
}

// Pattern sequencer note range shown in the grid (semitones from the held key)
constexpr float keyHitRadius = 8.0f;

int stepAtX(float x, juce::Rectangle<float> grid, int length)
{
    return juce::jlimit(0, length - 1, (int) ((x - grid.getX()) * (float) length / juce::jmax(1.0f, grid.getWidth())));
}
}

//==============================================================================
// FX-Sequencer geometry
//==============================================================================
std::pair<int, int> LfoComponent::getGlitchLoop() const
{
    // Same rule as the audio engine: an explicit brace wins, otherwise the legacy length choice
    auto& apvts = processor.apvts;
    const int start = juce::jlimit(0, GlitchStepEngine::numSteps - 1, (int) rawParam(apvts, "GLITCH_LOOP_START"));
    const int end = (int) rawParam(apvts, "GLITCH_LOOP_END");
    if (end > start)
        return { start, juce::jmin(GlitchStepEngine::numSteps, end) - start };
    return { 0, GlitchStepEngine::getActiveStepCount((int) rawParam(apvts, "GLITCH_LENGTH", 3.0f)) };
}

void LfoComponent::computeGlitchLaneRects()
{
    for (auto& r : glitchLaneRects) r = {};
    for (auto& r : glitchLaneUpRects) r = {};
    for (auto& r : glitchLaneDownRects) r = {};
    for (auto& r : glitchLaneLabelRects) r = {};
    for (auto& r : glitchLaneSoloRects) r = {};
    for (auto& r : glitchLaneBypassRects) r = {};
    for (auto& r : glitchLaneRandomRects) r = {};
    for (auto& r : glitchLaneRemoveRects) r = {};
    for (auto& r : glitchLaneLockRects) r = {};
    glitchHeaderRow = glitchGridBounds = glitchLoopRow = glitchTuneLabelRect = glitchTuneRandomRect = {};
    glitchTuneSoloRect = glitchTuneBypassRect = glitchTuneRemoveRect = glitchTuneLockRect = glitchLoopLockRect = {};
    glitchColOrderRect = glitchColNameRect = glitchColSoloRect = glitchColBypassRect = glitchColRndRect = glitchColRemoveRect = {};

    // Follow customRowOrder: visible fixed lanes + active user FX rows in top-to-bottom order
    visibleLaneRows = 0;
    for (const int lane : customRowOrder)
    {
        if (GlitchStepEngine::isUserLane(lane))
        {
            if (userRowType(lane - GlitchStepEngine::firstUserLane) > 0)
                rowLanes[(size_t) visibleLaneRows++] = lane;
        }
        else if ((hiddenLanesMask & (1u << (uint32_t) lane)) == 0u)
        {
            rowLanes[(size_t) visibleLaneRows++] = lane;
        }
    }
    lastUserRowSignature = userRowSignature();

    if (graphArea.isEmpty())
        return;

    // Organized left control strip: [▲/▼] reorder, [🔒] lock, [CHANNEL] name, [S], [B], [🎲], [×] remove
    auto inner = graphArea.toFloat().reduced(6.0f, 4.0f);
    const float orderW = expanded ? 17.0f : 14.0f;
    const float lockW = expanded ? 18.0f : 15.0f;
    const float labelColW = expanded ? 62.0f : 48.0f;
    const float sbW = expanded ? 32.0f : 28.0f;   // solo and bypass are the lane's most used keys: a full-size target
    const float randomW = expanded ? 18.0f : 15.0f;
    const float removeW = expanded ? 17.0f : 14.0f;
    constexpr float laneGap = 2.0f;
    const float orderX = inner.getX();
    const float lockX = orderX + orderW + 2.0f;
    const float labelX = lockX + lockW + 2.0f;
    const float soloX = labelX + labelColW + 3.0f;
    const float bypassX = soloX + sbW + 2.0f;
    const float randomX = bypassX + sbW + 2.0f;
    const float removeX = randomX + randomW + 2.0f;
    const float gridLeft = removeX + removeW + 5.0f;

    // Loop brace on top (with crisp column legend aligned directly above the 7 control columns)
    const float loopH = expanded ? 15.0f : 12.0f;
    glitchLoopRow = inner.removeFromTop(loopH).withLeft(gridLeft);
    glitchColOrderRect  = { orderX,  glitchLoopRow.getY(), orderW,    loopH };
    glitchLoopLockRect  = { lockX,   glitchLoopRow.getY(), lockW,     loopH };
    glitchColNameRect   = { labelX,  glitchLoopRow.getY(), labelColW, loopH };
    glitchColSoloRect   = { soloX,   glitchLoopRow.getY(), sbW,       loopH };
    glitchColBypassRect = { bypassX, glitchLoopRow.getY(), sbW,       loopH };
    glitchColRndRect    = { randomX, glitchLoopRow.getY(), randomW,   loopH };
    glitchColRemoveRect = { removeX, glitchLoopRow.getY(), removeW,   loopH };
    inner.removeFromTop(2.5f);

    // Uniform row height for EVERY lane including TUNE and GATE
    const bool showTune = (hiddenLanesMask & (1u << (uint32_t) tuneLane)) == 0u;
    const int totalRows = visibleLaneRows + (showTune ? 1 : 0);
    if (totalRows <= 0)
    {
        glitchGridBounds = inner.withLeft(gridLeft);
        return;
    }

    const float rowH = juce::jmax(8.0f, (inner.getHeight() - laneGap * (float) (totalRows - 1)) / (float) totalRows);
    if (showTune)
    {
        auto tuneRow = inner.removeFromTop(rowH);
        inner.removeFromTop(laneGap);
        glitchHeaderRow      = tuneRow.withLeft(gridLeft);
        glitchTuneLockRect   = { lockX,   tuneRow.getY(), lockW,     rowH };
        glitchTuneLabelRect  = { labelX,  tuneRow.getY(), labelColW, rowH };
        glitchTuneSoloRect   = { soloX,   tuneRow.getY(), sbW,       rowH };
        glitchTuneBypassRect = { bypassX, tuneRow.getY(), sbW,       rowH };
        glitchTuneRandomRect = { randomX, tuneRow.getY(), randomW,   rowH };
        glitchTuneRemoveRect = { removeX, tuneRow.getY(), removeW,   rowH };
    }
    glitchGridBounds = inner.withLeft(gridLeft);

    if (visibleLaneRows <= 0)
        return;

    float y = inner.getY();
    for (int row = 0; row < visibleLaneRows; ++row)
    {
        const float h = rowH;
        const float halfH = (h - 1.0f) * 0.5f;
        glitchLaneUpRects[(size_t) row]     = { orderX,  y,              orderW,    halfH };
        glitchLaneDownRects[(size_t) row]   = { orderX,  y + halfH + 1.0f, orderW,  h - halfH - 1.0f };
        glitchLaneLockRects[(size_t) row]   = { lockX,   y,              lockW,     h };
        glitchLaneLabelRects[(size_t) row]  = { labelX,  y,              labelColW, h };
        glitchLaneSoloRects[(size_t) row]   = { soloX,   y,              sbW,       h };
        glitchLaneBypassRects[(size_t) row] = { bypassX, y,              sbW,       h };
        glitchLaneRandomRects[(size_t) row] = { randomX, y,              randomW,   h };
        glitchLaneRemoveRects[(size_t) row] = { removeX, y,              removeW,   h };
        glitchLaneRects[(size_t) row]       = { gridLeft, y, glitchGridBounds.getWidth(), h };
        y += h + laneGap;
    }
}

int LfoComponent::firstVisibleGlitchLane() const noexcept
{
    if (visibleLaneRows > 0)
        return rowLanes[0];
    if ((hiddenLanesMask & (1u << (uint32_t) tuneLane)) == 0u)
        return tuneLane;
    return -1;
}

void LfoComponent::syncAudioOrderFromRows()
{
    auto& apvts = processor.apvts;
    // Derive built-in DSP stage order from top-to-bottom vertical order of CHOP(1), GATE(0), FILT(2), ECHO(9), REV(3)
    GlitchStepEngine::ChainOrder stageOrder {};
    int stageCount = 0;
    const auto pushStage = [&](int st)
    {
        if (stageCount < GlitchStepEngine::numStages)
            stageOrder[(size_t) stageCount++] = st;
    };
    for (const int lane : customRowOrder)
    {
        if (lane == 1)      pushStage(GlitchStepEngine::stageGrain);
        else if (lane == 0) { pushStage(GlitchStepEngine::stageGate); pushStage(GlitchStepEngine::stageComp); }
        else if (lane == 2) pushStage(GlitchStepEngine::stageFilter);
        else if (lane == 9) pushStage(GlitchStepEngine::stageEcho);
        else if (lane == 3) pushStage(GlitchStepEngine::stageReverb);
    }
    if (stageCount == GlitchStepEngine::numStages)
    {
        const int chain = (int) rawParam(apvts, "GLITCH_CHAIN");
        const int perm = GlitchStepEngine::getChainPermutation(chain, stageOrder);
        setParam(apvts, "GLITCH_CHAIN_ORDER", (float) perm);
    }

    // Derive User FX row processing order from their top-to-bottom vertical order
    std::array<int, GlitchStepEngine::numUserRows> userOrder {};
    int uIdx = 0;
    for (const int lane : customRowOrder)
        if (GlitchStepEngine::isUserLane(lane) && uIdx < GlitchStepEngine::numUserRows)
            userOrder[(size_t) uIdx++] = lane - GlitchStepEngine::firstUserLane;
    if (uIdx == GlitchStepEngine::numUserRows)
        processor.setFxSeqUserRowOrder(userOrder);
}

void LfoComponent::moveGlitchRow(int visibleRow, int delta)
{
    const int targetRow = visibleRow + delta;
    if (visibleRow < 0 || visibleRow >= visibleLaneRows || targetRow < 0 || targetRow >= visibleLaneRows)
        return;

    const int laneA = rowLanes[(size_t) visibleRow];
    const int laneB = rowLanes[(size_t) targetRow];
    auto itA = std::find(customRowOrder.begin(), customRowOrder.end(), laneA);
    auto itB = std::find(customRowOrder.begin(), customRowOrder.end(), laneB);
    if (itA == customRowOrder.end() || itB == customRowOrder.end())
        return;

    std::iter_swap(itA, itB);
    computeGlitchLaneRects();
    syncAudioOrderFromRows();
    repaint(graphArea);
}

//==============================================================================
// User effect rows and preset locks
//==============================================================================
int LfoComponent::userRowType(int row) const
{
    return juce::roundToInt(rawParam(processor.apvts, GlitchStepEngine::getUserRowTypeId(row)));
}

int LfoComponent::userRowSignature() const
{
    int signature = 0;
    for (int row = 0; row < GlitchStepEngine::numUserRows; ++row)
        signature = signature * 24 + juce::jlimit(0, 23, userRowType(row));
    return signature;
}

juce::Colour LfoComponent::laneColour(int lane, int userType)
{
    if (GlitchStepEngine::isUserLane(lane))
    {
        // Restrained ritual-tech palette for User FX rows
        const std::array<juce::Colour, 6> ritualAccents {
            juce::Colour(0xff64c8cc), // Oxidized Cyan
            juce::Colour(0xffd6a86c), // Desert Ochre
            juce::Colour(0xffd47a5c), // Terracotta
            juce::Colour(0xffcfd8de), // Chalk Bone
            juce::Colour(0xff8eb4c8), // Cold Steel
            juce::Colour(0xffb8a47e)  // Warm Sand
        };
        const std::array<juce::Colour, 6> neonAccents {
            juce::Colour(0xff4fd8ff), juce::Colour(0xff7c9dff), juce::Colour(0xffff6b93),
            juce::Colour(0xffe6ebf5), juce::Colour(0xff9d8cff), juce::Colour(0xff3fd2c7)
        };
        const auto& accents = SynthUi::isHardwareSkin() ? neonAccents : ritualAccents;
        const auto raw = accents[(size_t) (juce::jmax(0, userType) % (int) accents.size())];
        return SynthUi::isLightTheme ? raw.darker(0.45f) : raw;
    }
    return laneColours()[(size_t) juce::jlimit(0, GlitchStepEngine::numLanes - 1, lane)];
}

bool LfoComponent::isLaneSoloed(int lane) const
{
    if (! juce::isPositiveAndBelow(lane, GlitchStepEngine::numAllLanes))
        return false;
    return (processor.getFxSeqSoloMask() & (1u << (uint32_t) lane)) != 0u;
}

void LfoComponent::toggleLaneSolo(int lane)
{
    if (! juce::isPositiveAndBelow(lane, GlitchStepEngine::numAllLanes))
        return;
    const uint32_t bit = 1u << (uint32_t) lane;
    processor.setFxSeqSoloMask(processor.getFxSeqSoloMask() ^ bit);
    repaint();
}

void LfoComponent::refreshUserFxPageButtons()
{
    const bool glitchVis = activeTab == Tab::glitch;
    for (int row = 0; row < GlitchStepEngine::numUserRows; ++row)
    {
        auto& btn = glitchUserPageBtns[(size_t) row];
        const int type = userRowType(row);
        const bool active = glitchVis && type > 0 && selectedGlitchLane == GlitchStepEngine::firstUserLane + row;
        btn.setVisible(active);
        if (! active)
            continue;

        const int lane = GlitchStepEngine::firstUserLane + row;
        const auto col = laneColour(lane, type);
        const auto fxNames = GlitchStepEngine::getUserRowTypeNames();
        const auto fxName = juce::isPositiveAndBelow(type, fxNames.size())
            ? fxNames[type] : juce::String(GlitchStepEngine::getUserRowShortName(type));
        btn.setButtonText(fxName.toUpperCase() + juce::String::fromUTF8(" \xe2\x96\xbe"));
        btn.setTitle("FX Row " + juce::String(row + 1) + ": " + fxName);
        btn.setTooltip("Click to switch this FX-SEQ row's effect (or choose None to remove it). Uses dedicated FX-SEQ parameters.");
        btn.setColour(juce::TextButton::buttonColourId, SynthUi::panel);
        btn.setColour(juce::TextButton::buttonOnColourId, col.withAlpha(SynthUi::isLightTheme ? 0.24f : 0.30f));
        btn.setColour(juce::TextButton::textColourOffId, SynthUi::textMuted);
        btn.setColour(juce::TextButton::textColourOnId, SynthUi::isLightTheme ? col.darker(0.35f) : col.brighter(0.28f));
        btn.setToggleState(selectedGlitchLane == lane, juce::dontSendNotification);
    }
}

void LfoComponent::selectGlitchLane(int lane)
{
    if (! juce::isPositiveAndBelow(lane, GlitchStepEngine::numAllLanes))
        lane = firstVisibleGlitchLane();
    if (lane >= 0 && ! GlitchStepEngine::isUserLane(lane)
        && (hiddenLanesMask & (1u << (uint32_t) lane)) != 0u)
    {
        lane = firstVisibleGlitchLane();
    }
    if (lane < 0)
        return;
    selectedGlitchLane = lane;
    glitchUi.rhythmLane = lane;
    if (GlitchStepEngine::isUserLane(lane))
    {
        rebuildUserFxInspector();
        for (int i = 0; i < numGlitchPages; ++i)
            glitchPageBtns[(size_t) i].setToggleState(false, juce::dontSendNotification);
        refreshUserFxPageButtons();
        syncTabLockButton();
        updateVisibility();
        resized();
        repaint();
        return;
    }

    const int page = pageForLane(lane);
    if (page >= 0)
        selectGlitchPage(page);
    refreshUserFxPageButtons();
    syncTabLockButton();
    repaint();
}

void LfoComponent::syncUserFxInspectorButtons()
{
    if (! isUserFxInspectorActive())
        return;
    auto& insp = userFxInspector;
    insp.soloBtn.setToggleState(isLaneSoloed(selectedGlitchLane), juce::dontSendNotification);
    const bool bypassed = rawParam(processor.apvts, "GLITCH_BYPASS_" + juce::String(selectedGlitchLane)) >= 0.5f;
    insp.bypassBtn.setToggleState(bypassed, juce::dontSendNotification);
}

void LfoComponent::rebuildUserFxInspector()
{
    if (! isUserFxInspectorActive())
        return;

    auto& apvts = processor.apvts;
    auto& insp = userFxInspector;
    const int row = selectedGlitchLane - GlitchStepEngine::firstUserLane;
    const int typeChoice = userRowType(row);
    const int effect = GlitchStepEngine::getUserRowEffect(typeChoice);

    insp.boundRow = row;
    insp.boundEffect = effect;
    insp.colour = laneColour(selectedGlitchLane, typeChoice);

    // Update Solo/Bypass toggle states
    insp.soloBtn.setToggleState(isLaneSoloed(selectedGlitchLane), juce::dontSendNotification);
    const bool bypassed = rawParam(apvts, "GLITCH_BYPASS_" + juce::String(selectedGlitchLane)) >= 0.5f;
    insp.bypassBtn.setToggleState(bypassed, juce::dontSendNotification);

    // Clear old mode, preset & knob attachments
    insp.modeAtt.reset();
    insp.modeBox.clear(juce::dontSendNotification);
    insp.hasMode = false;
    insp.presetBox.clear(juce::dontSendNotification);
    const auto presetNames = FxPresets::getRackEffectPresetNames(effect);
    for (int i = 0; i < presetNames.size(); ++i)
        insp.presetBox.addItem(presetNames[i], i + 1);
    insp.presetBox.setSelectedId(0, juce::dontSendNotification);
    for (int i = 0; i < UserFxInspector::maxKnobs; ++i)
        insp.atts[(size_t) i].reset();
    insp.activeKnobs = 0;

    const auto seqParamId = [](const char* bankAId) -> juce::String
    {
        return (std::strncmp(bankAId, "FX_", 3) == 0) ? ("FXS_" + juce::String(bankAId + 3)) : juce::String(bankAId);
    };

    const auto bindMode = [&](const char* paramId, const juce::StringArray& names)
    {
        const auto dedicatedId = seqParamId(paramId);
        if (apvts.getParameter(dedicatedId) == nullptr)
            return;
        for (int i = 0; i < names.size(); ++i)
            insp.modeBox.addItem(names[i], i + 1);
        insp.modeAtt = std::make_unique<ComboAttachment>(apvts, dedicatedId, insp.modeBox);
        insp.hasMode = true;
    };

    // Unit codes: 0=pct, 1=bipolarPct, 2=hz/cut, 3=ms, 4=dB, 5=st, 6=cents, 7=ratio, 8=bits
    const auto bindKnob = [&](const char* paramId, const char* shortName, int unit,
                              const char* fullTitle, const char* tooltip)
    {
        const auto dedicatedId = seqParamId(paramId);
        if (insp.activeKnobs >= UserFxInspector::maxKnobs || apvts.getParameter(dedicatedId) == nullptr)
            return;
        const int idx = insp.activeKnobs++;
        auto& s = insp.sliders[(size_t) idx];
        auto& l = insp.labels[(size_t) idx];
        s.setColour(juce::Slider::rotarySliderFillColourId, insp.colour);
        s.setColour(juce::Slider::thumbColourId, insp.colour.brighter(0.15f));
        s.setTitle(juce::String(fullTitle));
        s.setTooltip(juce::String(tooltip));
        s.setDescription(dedicatedId);
        l.setColour(juce::Label::textColourId, SynthUi::textMuted);
        l.setTitle(juce::String(fullTitle));
        l.setTooltip(juce::String(tooltip));
        insp.shortNames[(size_t) idx] = shortName;
        insp.units[(size_t) idx] = unit;
        insp.atts[(size_t) idx] = std::make_unique<SliderAttachment>(apvts, dedicatedId, s);
    };

    switch (effect)
    {
        case FxChain::distortion:
            bindMode("FX_DIST_TYPE", FxChain::getDistortionTypeNames());
            bindKnob("FX_DIST_DRIVE",  "DRIVE",  0, "Distortion Drive",       "Input gain pushing the distortion waveshaper.");
            bindKnob("FX_DIST_TONE",   "TONE",   0, "Distortion Tone",        "Post-distortion tilt filter brightness.");
            bindKnob("FX_DIST_LOCUT",  "LO CUT", 2, "Distortion Low Cut",     "High-pass filter removing mud before distortion.");
            bindKnob("FX_DIST_BIAS",   "BIAS",   1, "Distortion Bias",        "Asymmetric DC bias for even-harmonic saturation.");
            bindKnob("FX_DIST_INPUT",  "INPUT",  4, "Distortion Input Gain",  "Pre-drive input trim in dB.");
            bindKnob("FX_DIST_OUTPUT", "OUTPUT", 4, "Distortion Output Gain", "Post-distortion output level trim in dB.");
            break;
        case FxChain::chorusFx:
            bindMode("FX_CHORUS_MODE", FxChain::getChorusModeNames());
            bindKnob("FX_CHORUS_RATE",   "RATE",   2, "Chorus Rate",          "Modulation LFO speed of the chorus voices.");
            bindKnob("FX_CHORUS_DEPTH",  "DEPTH",  0, "Chorus Depth",         "Pitch and delay modulation depth of the chorus.");
            bindKnob("FX_CHORUS_DELAY",  "DELAY",  3, "Chorus Pre-Delay",     "Base delay time before chorus modulation.");
            bindKnob("FX_CHORUS_FDBK",   "FDBK",   1, "Chorus Feedback",      "Amount of chorused signal fed back into the delay.");
            bindKnob("FX_CHORUS_DETUNE", "DETUNE", 6, "Chorus Detune",        "Fine pitch detune spread between chorus voices.");
            bindKnob("FX_CHORUS_SPREAD", "SPREAD", 0, "Chorus Stereo Spread", "Stereo width across the chorus voices.");
            bindKnob("FX_CHORUS_SMEAR",  "SMEAR",  0, "Chorus Smear",         "Diffuses chorus taps for a lush, pad-like sheen.");
            bindKnob("FX_CHORUS_GAIN",   "GAIN",   4, "Chorus Output Gain",   "Output level trim of the chorus in dB.");
            break;
        case FxChain::delayFx:
            bindMode("FX_DELAY_MODE", FxChain::getDelayModeNames());
            bindKnob("FX_DELAY_TIME",     "TIME",   3, "Delay Time",          "Base delay time in milliseconds.");
            bindKnob("FX_DELAY_FEEDBACK", "FDBK",   0, "Delay Feedback",      "Amount of delayed signal fed back for repeats.");
            bindKnob("FX_DELAY_SMEAR",    "SMEAR",  0, "Delay Smear",         "Diffuses delay repeats into a softer wash.");
            bindKnob("FX_DELAY_SHIMMER",  "SHIMMR", 0, "Delay Shimmer",       "Octave pitch-shift blend inside the delay feedback loop.");
            bindKnob("FX_DELAY_LOCUT",    "LO CUT", 2, "Delay Low Cut",       "High-pass filter inside the delay feedback path.");
            bindKnob("FX_DELAY_HICUT",    "HI CUT", 2, "Delay High Cut",      "Low-pass filter darkening successive delay repeats.");
            bindKnob("FX_DELAY_WIDE",     "WIDE",   0, "Delay Stereo Width",  "Ping-pong and stereo spread of delay repeats.");
            bindKnob("FX_DELAY_GAIN",     "GAIN",   4, "Delay Output Gain",   "Output level trim of the delay in dB.");
            break;
        case FxChain::reverbFx:
            bindKnob("FX_REVERB_SIZE",     "SIZE",   0, "Reverb Size",         "Virtual room size and reflection spacing.");
            bindKnob("FX_REVERB_DAMP",     "DAMP",   0, "Reverb Damping",      "High-frequency absorption in the reverb tail.");
            bindKnob("FX_REVERB_WIDTH",    "WIDTH",  0, "Reverb Stereo Width", "Stereo width of the reverb tail.");
            bindKnob("FX_REVERB_PREDELAY", "PRE-DL", 3, "Reverb Pre-Delay",    "Gap before the reverb reflections begin.");
            bindKnob("FX_REVERB_MOD",      "MOD",    0, "Reverb Modulation",   "Lush pitch modulation inside the reverb tank.");
            bindKnob("FX_REVERB_LOCUT",    "LO CUT", 2, "Reverb Low Cut",      "High-pass filter cleaning bass from the reverb.");
            bindKnob("FX_REVERB_HICUT",    "HI CUT", 2, "Reverb High Cut",     "Low-pass filter softening reverb highs.");
            bindKnob("FX_REVERB_GAIN",     "GAIN",   4, "Reverb Output Gain",  "Output level trim of the reverb in dB.");
            break;
        case FxChain::phaserFx:
            bindKnob("FX_PHASER_RATE",  "RATE",  2, "Phaser Rate",        "Sweep speed of the phaser LFO.");
            bindKnob("FX_PHASER_DEPTH", "DEPTH", 0, "Phaser Depth",       "Sweep range of the phaser all-pass notches.");
            bindKnob("FX_PHASER_FREQ",  "FREQ",  2, "Phaser Center Freq", "Base center frequency of the phaser notches.");
            bindKnob("FX_PHASER_FDBK",  "FDBK",  1, "Phaser Feedback",    "Resonance feedback sharpening the phaser notches.");
            bindKnob("FX_PHASER_GAIN",  "GAIN",  4, "Phaser Output Gain", "Output level trim of the phaser in dB.");
            break;
        case FxChain::flangerFx:
            bindKnob("FX_FLANGER_RATE",  "RATE",  2, "Flanger Rate",        "Sweep speed of the flanger LFO.");
            bindKnob("FX_FLANGER_DEPTH", "DEPTH", 0, "Flanger Depth",       "Delay modulation depth of the comb sweep.");
            bindKnob("FX_FLANGER_FDBK",  "FDBK",  1, "Flanger Feedback",    "Feedback intensity for metallic jet-plane resonance.");
            bindKnob("FX_FLANGER_GAIN",  "GAIN",  4, "Flanger Output Gain", "Output level trim of the flanger in dB.");
            break;
        case FxChain::compressorFx:
            bindKnob("FX_COMP_THRESH",  "THRESH", 4, "Compressor Threshold",   "Level above which gain reduction begins.");
            bindKnob("FX_COMP_RATIO",   "RATIO",  7, "Compressor Ratio",       "Compression slope above the threshold.");
            bindKnob("FX_COMP_ATTACK",  "ATTACK", 3, "Compressor Attack",      "How fast the compressor reacts to transients.");
            bindKnob("FX_COMP_RELEASE", "REL",    3, "Compressor Release",     "How fast gain recovers after peaks drop.");
            bindKnob("FX_COMP_GAIN",    "GAIN",   4, "Compressor Makeup Gain", "Post-compression output gain in dB.");
            break;
        case FxChain::eqFx:
            bindKnob("FX_EQ_LOW",     "LOW",    4, "EQ Low Band",      "Low-shelf boost or cut in dB.");
            bindKnob("FX_EQ_MID",     "MID",    4, "EQ Mid Band",      "Mid-band peaking boost or cut in dB.");
            bindKnob("FX_EQ_MIDFREQ", "MID HZ", 2, "EQ Mid Frequency", "Center frequency of the mid peaking band.");
            bindKnob("FX_EQ_HIGH",    "HIGH",   4, "EQ High Band",     "High-shelf boost or cut in dB.");
            bindKnob("FX_EQ_GAIN",    "GAIN",   4, "EQ Output Gain",   "Overall output level trim of the EQ in dB.");
            break;
        case FxChain::crushFx:
            bindKnob("FX_CRUSH_BITS", "BITS", 8, "Bitcrusher Bit Depth",   "Quantization bit depth for lo-fi grit.");
            bindKnob("FX_CRUSH_RATE", "RATE", 0, "Bitcrusher Downsample",  "Sample-rate reduction for aliasing crunch.");
            bindKnob("FX_CRUSH_GAIN", "GAIN", 4, "Bitcrusher Output Gain", "Output level trim of the bitcrusher in dB.");
            break;
        case FxChain::tremoloFx:
            bindKnob("FX_TREM_RATE",   "RATE",   2, "Tremolo Rate",         "LFO speed of the amplitude modulation.");
            bindKnob("FX_TREM_DEPTH",  "DEPTH",  0, "Tremolo Depth",        "Intensity of the volume modulation.");
            bindKnob("FX_TREM_STEREO", "STEREO", 0, "Tremolo Stereo Phase", "L/R phase offset for auto-panning motion.");
            bindKnob("FX_TREM_SHAPE",  "SHAPE",  0, "Tremolo Shape",        "Morphs LFO wave from smooth sine to hard square.");
            bindKnob("FX_TREM_GAIN",   "GAIN",   4, "Tremolo Output Gain",  "Output level trim of the tremolo in dB.");
            break;
        case FxChain::filterFx:
            bindMode("FX_FILTER_TYPE", FxChain::getFilterTypeNames());
            bindKnob("FX_FILTER_CUTOFF", "CUTOFF", 2, "Filter Cutoff",      "Cutoff frequency of the rack filter.");
            bindKnob("FX_FILTER_RES",    "RES",    0, "Filter Resonance",   "Resonance emphasis at the filter cutoff.");
            bindKnob("FX_FILTER_DRIVE",  "DRIVE",  4, "Filter Drive",       "Input saturation pushing the filter stage.");
            bindKnob("FX_FILTER_FAT",    "FAT",    0, "Filter Fatness",     "Low-end warmth compensation around high resonance.");
            bindKnob("FX_FILTER_GAIN",   "GAIN",   4, "Filter Output Gain", "Output level trim of the filter in dB.");
            break;
        case FxChain::tapeStopFx:
            bindMode("FX_TAPE_MODE", FxChain::getTapeStopModeNames());
            bindKnob("FX_TAPE_SPEED",   "SPEED",   0, "Tape / Vinyl Speed",       "Target slowdown or spin-up speed.");
            bindKnob("FX_TAPE_CURVE",   "CURVE",   0, "Tape / Vinyl Curve",       "Braking curve from linear glide to steep drop.");
            bindKnob("FX_TAPE_FLUTTER", "FLUTTER", 0, "Tape / Vinyl Flutter",     "Analog wow and flutter pitch instability.");
            bindKnob("FX_TAPE_GAIN",    "GAIN",    4, "Tape / Vinyl Output Gain", "Output level trim of the tape stage in dB.");
            break;
        case FxChain::stutterFx:
            bindMode("FX_STUTTER_MODE", FxChain::getStutterModeNames());
            bindKnob("FX_STUTTER_RATE",  "RATE",  0, "Stutter Rate",        "Repeat speed of the buffered stutter slices.");
            bindKnob("FX_STUTTER_GATE",  "GATE",  0, "Stutter Gate",        "Trim length of each repeated stutter slice.");
            bindKnob("FX_STUTTER_PITCH", "PITCH", 5, "Stutter Pitch",       "Pitch shift in semitones across stutter repeats.");
            bindKnob("FX_STUTTER_FDBK",  "FDBK",  0, "Stutter Feedback",    "Regeneration feeding stutter slices back in.");
            bindKnob("FX_STUTTER_GAIN",  "GAIN",  4, "Stutter Output Gain", "Output level trim of the stutter in dB.");
            break;
        case FxChain::granularFx:
            bindMode("FX_GRAIN_MODE", FxChain::getGranularModeNames());
            bindKnob("FX_GRAIN_SIZE",    "SIZE",   3, "Granular Size",          "Grain window length in milliseconds.");
            bindKnob("FX_GRAIN_DENSITY", "DENS",   0, "Granular Density",       "Rate and overlap of spawned grains.");
            bindKnob("FX_GRAIN_PITCH",   "PITCH",  5, "Granular Pitch",         "Transpose pitch of spawned grains in semitones.");
            bindKnob("FX_GRAIN_SCATTER", "SCAT",   0, "Granular Scatter",       "Random time offset across grain playback positions.");
            bindKnob("FX_GRAIN_FDBK",    "FDBK",   0, "Granular Feedback",      "Feeds granular output back into the cloud buffer.");
            bindKnob("FX_GRAIN_SPREAD",  "SPREAD", 0, "Granular Stereo Spread", "Stereo panning spread across active grains.");
            bindKnob("FX_GRAIN_GAIN",    "GAIN",   4, "Granular Output Gain",   "Output level trim of the granular effect in dB.");
            break;
        case FxChain::ringModFx:
            bindMode("FX_RING_MODE", FxChain::getRingModModeNames());
            bindKnob("FX_RING_FREQ",   "FREQ",   2, "Ring Mod Frequency",     "Carrier oscillator frequency for ring modulation.");
            bindKnob("FX_RING_SPREAD", "SPREAD", 0, "Ring Mod Stereo Spread", "Stereo detune offset between L and R carriers.");
            bindKnob("FX_RING_DRIVE",  "DRIVE",  0, "Ring Mod Drive",         "Warm saturation on the modulated signal.");
            bindKnob("FX_RING_TONE",   "TONE",   0, "Ring Mod Tone",          "Post-modulation brightness filter.");
            bindKnob("FX_RING_GAIN",   "GAIN",   4, "Ring Mod Output Gain",   "Output level trim of the ring modulator in dB.");
            break;
        case FxChain::resonatorFx:
            bindMode("FX_RES_MODE", FxChain::getResonatorModeNames());
            bindKnob("FX_RES_PITCH",  "PITCH",  2, "Resonator Pitch",       "Fundamental frequency of the resonant comb bank.");
            bindKnob("FX_RES_DECAY",  "DECAY",  0, "Resonator Decay",       "Ring-out time of the tuned resonator.");
            bindKnob("FX_RES_DAMP",   "DAMP",   0, "Resonator Damping",     "High-frequency damping in the resonator feedback.");
            bindKnob("FX_RES_SPREAD", "SPREAD", 0, "Resonator Spread",      "Harmonic interval and stereo spread across voices.");
            bindKnob("FX_RES_GAIN",   "GAIN",   4, "Resonator Output Gain", "Output level trim of the resonator in dB.");
            break;
        case FxChain::pitchFx:
            bindMode("FX_PITCH_MODE", FxChain::getPitchModeNames());
            bindKnob("FX_PITCH_SEMI",  "SEMI",  5, "Pitch Shifter Semitones",   "Coarse pitch shift in semitones.");
            bindKnob("FX_PITCH_FINE",  "FINE",  6, "Pitch Shifter Fine",        "Fine pitch detune in cents.");
            bindKnob("FX_PITCH_DELAY", "DELAY", 3, "Pitch Shifter Delay",       "Window delay before pitch-shifted output.");
            bindKnob("FX_PITCH_FDBK",  "FDBK",  0, "Pitch Shifter Feedback",    "Feeds shifted audio back for cascading intervals.");
            bindKnob("FX_PITCH_GAIN",  "GAIN",  4, "Pitch Shifter Output Gain", "Output level trim of the pitch shifter in dB.");
            break;
        case FxChain::transientFx:
            bindMode("FX_TRANS_MODE", FxChain::getTransientModeNames());
            bindKnob("FX_TRANS_ATTACK",  "ATTACK", 1, "Transient Attack",      "Boost or soften note attack punch.");
            bindKnob("FX_TRANS_SUSTAIN", "SUST",   1, "Transient Sustain",     "Boost or tighten note body and sustain.");
            bindKnob("FX_TRANS_SENS",    "SENS",   0, "Transient Sensitivity", "Detector sensitivity to incoming note transients.");
            bindKnob("FX_TRANS_DRIVE",   "DRIVE",  0, "Transient Drive",       "Soft clipping saturation on shaped transients.");
            bindKnob("FX_TRANS_GAIN",    "GAIN",   4, "Transient Output Gain", "Output level trim of the transient shaper in dB.");
            break;
        case FxChain::formantFx:
            bindMode("FX_FORMANT_MODE", FxChain::getFormantModeNames());
            bindKnob("FX_FORMANT_VOWEL", "VOWEL", 0, "Formant Vowel",       "Morphs vocal filter through vowel formants.");
            bindKnob("FX_FORMANT_SHIFT", "SHIFT", 5, "Formant Shift",       "Shifts formant frequencies up or down in semitones.");
            bindKnob("FX_FORMANT_RES",   "RES",   0, "Formant Resonance",   "Sharpness and vocal character of formant peaks.");
            bindKnob("FX_FORMANT_ENV",   "ENV",   1, "Formant Envelope",    "Envelope follower modulation of the vowel sweep.");
            bindKnob("FX_FORMANT_GAIN",  "GAIN",  4, "Formant Output Gain", "Output level trim of the formant filter in dB.");
            break;
        default: break;
    }

    insp.hint = "FX ROW " + juce::String(row + 1) + ": Steps control wet blend. Uses dedicated FX-SEQ effect parameters (independent from FX Rack).";
    updateUserFxInspectorReadouts();
}

void LfoComponent::updateUserFxInspectorReadouts()
{
    auto& insp = userFxInspector;
    for (int i = 0; i < insp.activeKnobs; ++i)
    {
        const double v = insp.sliders[(size_t) i].getValue();
        juce::String val;
        switch (insp.units[(size_t) i])
        {
            case 0: val = juce::String(juce::roundToInt(v * 100.0)) + "%"; break;
            case 1: val = (v > 0.005 ? "+" : "") + juce::String(juce::roundToInt(v * 100.0)) + "%"; break;
            case 2: val = v >= 1000.0 ? (juce::String(v / 1000.0, 1) + "k") : (juce::String(v, v < 10.0 ? 1 : 0) + "Hz"); break;
            case 3: val = (v < 10.0 ? juce::String(v, 1) : juce::String(juce::roundToInt(v))) + "ms"; break;
            case 4: val = (v > 0.05 ? "+" : "") + juce::String(v, 1) + "dB"; break;
            case 5: val = (v > 0.05 ? "+" : "") + juce::String(v, std::abs(v - std::round(v)) > 0.05 ? 1 : 0) + "st"; break;
            case 6: val = (v > 0.05 ? "+" : "") + juce::String(v, 1) + "ct"; break;
            case 7: val = juce::String(v, 1) + ":1"; break;
            case 8: val = juce::String(v, 1) + "b"; break;
            default: val = juce::String(v, 1); break;
        }
        insp.labels[(size_t) i].setText(val + "\n" + insp.shortNames[(size_t) i], juce::dontSendNotification);
    }
}

bool LfoComponent::isLockBitSet(uint32_t bit) const
{
    return (processor.getFxSeqLocks() & bit) != 0;
}

void LfoComponent::toggleLockBit(uint32_t bit)
{
    processor.setFxSeqLocks(processor.getFxSeqLocks() ^ bit);
    lastLockMask = processor.getFxSeqLocks();
    syncTabLockButton();
    repaint();
}

void LfoComponent::toggleLaneLock(int lane)
{
    if (! juce::isPositiveAndBelow(lane, GlitchStepEngine::numAllLanes))
        return;

    const uint32_t rowBit = GlitchStepEngine::laneLockBit(lane);
    uint32_t mask = processor.getFxSeqLocks();
    const bool nextLocked = (mask & rowBit) == 0u;
    if (nextLocked) mask |= rowBit;
    else            mask &= ~rowBit;

    // Sync the paired left-hand settings tab lock so locking a row in the list locks its settings too
    if (! GlitchStepEngine::isUserLane(lane))
    {
        const int page = pageForLane(lane);
        if (page >= 0 && page < numGlitchPages - 1)
        {
            const uint32_t tabBit = GlitchStepEngine::tabLockBit(page);
            if (nextLocked)
            {
                mask |= tabBit;
            }
            else
            {
                bool anySiblingLocked = false;
                for (int other = 0; other < GlitchStepEngine::numLanes; ++other)
                    if (other != lane && pageForLane(other) == page
                        && (mask & GlitchStepEngine::laneLockBit(other)) != 0u)
                        anySiblingLocked = true;
                if (! anySiblingLocked)
                    mask &= ~tabBit;
            }
        }
    }

    processor.setFxSeqLocks(mask);
    lastLockMask = mask;
    syncTabLockButton();
    repaint();
}

void LfoComponent::toggleTabLock()
{
    if (isUserFxInspectorActive())
    {
        toggleLaneLock(selectedGlitchLane);
        return;
    }

    const uint32_t tabBit = GlitchStepEngine::tabLockBit(glitchPage);
    uint32_t mask = processor.getFxSeqLocks();
    const bool wasLocked = (mask & tabBit) != 0u
        || (selectedGlitchLane >= 0 && ! GlitchStepEngine::isUserLane(selectedGlitchLane)
            && pageForLane(selectedGlitchLane) == glitchPage
            && (mask & GlitchStepEngine::laneLockBit(selectedGlitchLane)) != 0u);
    const bool nextLocked = ! wasLocked;
    if (nextLocked) mask |= tabBit;
    else            mask &= ~tabBit;

    // Sync the paired channel row(s) in the list when locking/unlocking from the left settings page
    uint32_t pairedRows = 0u;
    switch (glitchPage)
    {
        case 0: pairedRows = GlitchStepEngine::laneLockBit(0); break;
        case 1: pairedRows = GlitchStepEngine::laneLockBit(1); break;
        case 2: pairedRows = GlitchStepEngine::laneLockBit(2); break;
        case 3: pairedRows = GlitchStepEngine::laneLockBit(3); break;
        case 4: pairedRows = GlitchStepEngine::laneLockBit(echoLane); break;
        case 5: pairedRows = GlitchStepEngine::laneLockBit(tuneLane) | GlitchStepEngine::laneLockBit(7); break;
        case 6: pairedRows = GlitchStepEngine::laneLockBit(4); break;
        default: break;
    }
    if (selectedGlitchLane >= 0 && ! GlitchStepEngine::isUserLane(selectedGlitchLane)
        && pageForLane(selectedGlitchLane) == glitchPage)
        pairedRows |= GlitchStepEngine::laneLockBit(selectedGlitchLane);

    if (nextLocked) mask |= pairedRows;
    else            mask &= ~pairedRows;

    processor.setFxSeqLocks(mask);
    lastLockMask = mask;
    syncTabLockButton();
    repaint();
}

void LfoComponent::syncTabLockButton()
{
    if (isUserFxInspectorActive())
    {
        const bool locked = isLockBitSet(GlitchStepEngine::laneLockBit(selectedGlitchLane));
        tabLockBtn.setToggleState(locked, juce::dontSendNotification);
        tabLockBtn.setTitle("Lock this FX row and its settings across preset changes");
        return;
    }
    const bool locked = isLockBitSet(GlitchStepEngine::tabLockBit(glitchPage))
        || (selectedGlitchLane >= 0 && ! GlitchStepEngine::isUserLane(selectedGlitchLane)
            && pageForLane(selectedGlitchLane) == glitchPage
            && isLockBitSet(GlitchStepEngine::laneLockBit(selectedGlitchLane)));
    tabLockBtn.setToggleState(locked, juce::dontSendNotification);
    tabLockBtn.setTitle(juce::String("Lock the FX-Seq ") + glitchPages[(size_t) glitchPage].name + " lane & settings");
}

void LfoComponent::syncHiddenLanesFromPresetState()
{
    auto& apvts = processor.apvts;
    const auto locks = processor.getFxSeqLocks();

    uint32_t bypassedMask = 0u;
    int activeCount = 0;
    for (int lane = 0; lane < GlitchStepEngine::numLanes; ++lane)
    {
        if (lane == accentLane)
            continue;
        if (rawParam(apvts, "GLITCH_BYPASS_" + juce::String(lane)) >= 0.5f)
            bypassedMask |= (1u << (uint32_t) lane);
        else
            ++activeCount;
    }
    for (int row = 0; row < GlitchStepEngine::numUserRows; ++row)
        if (userRowType(row) > 0)
            ++activeCount;

    if (bypassedMask != 0u && activeCount > 0)
    {
        for (int lane = 0; lane < GlitchStepEngine::numLanes; ++lane)
        {
            if (lane == accentLane || (locks & GlitchStepEngine::laneLockBit(lane)) != 0u)
                continue;
            if ((bypassedMask & (1u << (uint32_t) lane)) != 0u)
                hiddenLanesMask |= (1u << (uint32_t) lane);
            else
                hiddenLanesMask &= ~(1u << (uint32_t) lane);
        }
    }
    else
    {
        for (int lane = 0; lane < GlitchStepEngine::numLanes; ++lane)
            if (lane != accentLane && (locks & GlitchStepEngine::laneLockBit(lane)) == 0u)
                hiddenLanesMask &= ~(1u << (uint32_t) lane);
    }

    computeGlitchLaneRects();
    if ((isUserFxInspectorActive() && userRowType(selectedGlitchLane - GlitchStepEngine::firstUserLane) == 0)
        || (selectedGlitchLane >= 0 && ! GlitchStepEngine::isUserLane(selectedGlitchLane)
            && (hiddenLanesMask & (1u << (uint32_t) selectedGlitchLane)) != 0u))
    {
        selectGlitchLane(firstVisibleGlitchLane());
    }
    else if (isUserFxInspectorActive())
    {
        rebuildUserFxInspector();
    }
    updateFxRowButton();
    refreshUserFxPageButtons();
    updateVisibility();
    resized();
    updateReadouts();
    repaint();
}

void LfoComponent::updateFxRowButton()
{
    bool anyFree = false;
    for (int row = 0; row < GlitchStepEngine::numUserRows; ++row)
        anyFree = anyFree || userRowType(row) == 0;
    const uint32_t hiddenBuiltInMask = hiddenLanesMask & ~(1u << (uint32_t) accentLane);
    addFxRowBtn.setEnabled(anyFree || hiddenBuiltInMask != 0u);
    addFxRowBtn.setButtonText("+ FX");
}

void LfoComponent::resetGlitchLaneState(int lane)
{
    if (! juce::isPositiveAndBelow(lane, GlitchStepEngine::numAllLanes))
        return;

    auto& state = processor.apvts;
    const auto& info = GlitchStepEngine::getLaneInfo(lane);
    const juce::String prefix(info.paramPrefix);
    const float defaultStep = (lane == 2) ? 0.5f : 0.0f;
    for (int s = 0; s < GlitchStepEngine::numSteps; ++s)
        setParam(state, prefix + juce::String(s), defaultStep);

    if (GlitchStepEngine::isUserLane(lane))
    {
        const int row = lane - GlitchStepEngine::firstUserLane;
        const int typeChoice = userRowType(row);
        const int fxId = GlitchStepEngine::getUserRowEffect(typeChoice);
        setParam(state, GlitchStepEngine::getUserRowTypeId(row), 0.0f);
        setParam(state, "GLITCH_BYPASS_" + juce::String(lane), 0.0f);

        // Reset this effect's dedicated FXS_* parameters to defaults if no other active user row uses it
        bool stillUsed = false;
        for (int other = 0; other < GlitchStepEngine::numUserRows; ++other)
            if (other != row && GlitchStepEngine::getUserRowEffect(userRowType(other)) == fxId)
                stillUsed = true;
        if (fxId >= 0 && ! stillUsed)
        {
            static constexpr std::array<const char*, FxChain::numEffects> kPrefixes {{
                "FXS_DIST_", "FXS_CHORUS_", "FXS_DELAY_", "FXS_REVERB_", "FXS_PHASER_",
                "FXS_FLANGER_", "FXS_COMP_", "FXS_EQ_", "FXS_CRUSH_", "FXS_TREM_",
                nullptr, "FXS_FILTER_", "FXS_TAPE_", "FXS_STUTTER_", "FXS_GRAIN_",
                "FXS_RING_", "FXS_RES_", "FXS_PITCH_", "FXS_TRANS_", "FXS_FORMANT_"
            }};
            if (juce::isPositiveAndBelow(fxId, (int) kPrefixes.size()) && kPrefixes[(size_t) fxId] != nullptr)
            {
                const juce::String fxPrefix(kPrefixes[(size_t) fxId]);
                for (auto* p : processor.getParameters())
                    if (auto* rp = dynamic_cast<juce::RangedAudioParameter*>(p))
                        if (rp->paramID.startsWith(fxPrefix))
                            rp->setValueNotifyingHost(rp->getDefaultValue());
            }
        }
        return;
    }

    switch (lane)
    {
        case 0: // GATE
            setParam(state, "GLITCH_GATE", 0.0f);
            setParam(state, "GLITCH_GATE_GRID", 0.0f);
            setParam(state, "GLITCH_GATE_STEPS", 15.0f);
            setParam(state, "GLITCH_GATE_LEN", 0.5f);
            setParam(state, "GLITCH_GATE_SMOOTH", 0.3f);
            for (int s = 0; s < GlitchStepEngine::numSteps; ++s)
            {
                setParam(state, "GLITCH_TGATE_STEP_" + juce::String(s), 1.0f);
                setParam(state, "GLITCH_TGATE_STEP_R_" + juce::String(s), 1.0f);
            }
            break;
        case 1: // CHOP / GRAIN
            setParam(state, "GLITCH_CHOP", 0.0f);
            setParam(state, "GLITCH_REVERSE", 0.0f);
            setParam(state, "GLITCH_GRAIN_PITCH", 0.0f);
            setParam(state, "GLITCH_GRAIN_SCATTER", 0.25f);
            setParam(state, "GLITCH_GRAIN_DENSITY", 1.0f);
            setParam(state, "GLITCH_GRAIN_SPREAD", 0.5f);
            break;
        case 2: // FILT
            setParam(state, "GLITCH_FILTER", 0.0f);
            setParam(state, "GLITCH_FILT_RES", 0.35f);
            setParam(state, "GLITCH_FILT_MODE", 0.0f);
            break;
        case 3: // REV
            setParam(state, "GLITCH_REV_WET", 0.0f);
            setParam(state, "GLITCH_REV_AUTO", 0.0f);
            setParam(state, "GLITCH_REV_DECAY", 0.55f);
            break;
        case 4: // TIME
            setParam(state, "GLITCH_TIME_CHANCE", 1.0f);
            setParam(state, "GLITCH_TIME_SHAPE", 0.0f);
            break;
        case 5: // TUNE / PITCH
            setParam(state, "GLITCH_MELODY", 0.0f);
            if ((hiddenLanesMask & (1u << 7u)) != 0u)
                setParam(state, "GLITCH_BEND", 0.0f);
            break;
        case 7: // BEND
            setParam(state, "GLITCH_BEND", 0.0f);
            break;
        case 9: // ECHO
            setParam(state, "GLITCH_ECHO", 0.0f);
            setParam(state, "GLITCH_ECHO_FB", 0.35f);
            setParam(state, "GLITCH_ECHO_PITCH", 0.0f);
            break;
        default:
            break;
    }
}

void LfoComponent::removeGlitchLane(int lane)
{
    if (! juce::isPositiveAndBelow(lane, GlitchStepEngine::numAllLanes))
        return;

    auto& state = processor.apvts;
    if (GlitchStepEngine::isUserLane(lane))
    {
        resetGlitchLaneState(lane);
        processor.setFxSeqSoloMask(processor.getFxSeqSoloMask() & ~(1u << (uint32_t) lane));
    }
    else
    {
        // Keep at least one visible row in the sequencer list
        const int totalVisible = visibleLaneRows + ((hiddenLanesMask & (1u << (uint32_t) tuneLane)) == 0u ? 1 : 0);
        if (totalVisible <= 1)
            return;
        hiddenLanesMask |= (1u << (uint32_t) lane);
        resetGlitchLaneState(lane);
        setParam(state, "GLITCH_BYPASS_" + juce::String(lane), 1.0f);
        processor.setFxSeqSoloMask(processor.getFxSeqSoloMask() & ~(1u << (uint32_t) lane));
    }

    computeGlitchLaneRects();
    updateFxRowButton();
    refreshUserFxPageButtons();
    if (selectedGlitchLane == lane)
    {
        if (visibleLaneRows > 0)
            selectGlitchLane(rowLanes[0]);
        else if ((hiddenLanesMask & (1u << (uint32_t) tuneLane)) == 0u)
            selectGlitchLane(tuneLane);
    }
    updateVisibility();
    resized();
    repaint();
}

void LfoComponent::restoreGlitchLane(int lane)
{
    if (! juce::isPositiveAndBelow(lane, GlitchStepEngine::numLanes) || lane == accentLane)
        return;
    hiddenLanesMask &= ~(1u << (uint32_t) lane);
    setParam(processor.apvts, "GLITCH_BYPASS_" + juce::String(lane), 0.0f);
    computeGlitchLaneRects();
    updateFxRowButton();
    selectGlitchLane(lane);
    updateVisibility();
    resized();
    repaint();
}

namespace
{
constexpr std::array<int, 9> kBuiltInEffectLanes { 0, 1, 2, 3, 9, 4, 7, 8, 5 };

juce::String builtInEffectDisplayName(int lane)
{
    switch (lane)
    {
        case 0: return "Gate";
        case 1: return "Grain / Chop";
        case 2: return "Step Filter";
        case 3: return "Step Reverb";
        case 9: return "Step Echo";
        case 4: return "Time Ratchet";
        case 7: return "Pitch Bend";
        case 8: return "Step Hold";
        case 5: return "Step Tune";
        default: return GlitchStepEngine::getLaneInfo(lane).name;
    }
}
}

void LfoComponent::replaceLaneWithBuiltIn(int oldLane, int targetLane)
{
    if (! juce::isPositiveAndBelow(oldLane, GlitchStepEngine::numAllLanes)
        || ! juce::isPositiveAndBelow(targetLane, GlitchStepEngine::numLanes)
        || targetLane == accentLane)
        return;

    if (oldLane == targetLane)
        return;

    const bool targetHidden = (hiddenLanesMask & (1u << (uint32_t) targetLane)) != 0u;
    if (! targetHidden)
    {
        selectGlitchLane(targetLane);
        return;
    }

    auto& state = processor.apvts;
    const auto& oldInfo = GlitchStepEngine::getLaneInfo(oldLane);
    const auto& newInfo = GlitchStepEngine::getLaneInfo(targetLane);

    // Preserve step rhythm when both lanes use 0..1 step levels
    if (oldInfo.minValue >= 0.0f && oldInfo.maxValue <= 1.0f
        && newInfo.minValue >= 0.0f && newInfo.maxValue <= 1.0f)
    {
        for (int s = 0; s < GlitchStepEngine::numSteps; ++s)
            setParam(state, juce::String(newInfo.paramPrefix) + juce::String(s),
                     rawParam(state, juce::String(oldInfo.paramPrefix) + juce::String(s)));
    }

    // Place targetLane in the exact visual slot of oldLane
    auto itOld = std::find(customRowOrder.begin(), customRowOrder.end(), oldLane);
    auto itNew = std::find(customRowOrder.begin(), customRowOrder.end(), targetLane);
    if (itOld != customRowOrder.end() && itNew != customRowOrder.end())
        std::iter_swap(itOld, itNew);

    hiddenLanesMask &= ~(1u << (uint32_t) targetLane);
    setParam(state, "GLITCH_BYPASS_" + juce::String(targetLane), 0.0f);

    // Transfer solo state if oldLane was soloed
    uint32_t soloMask = processor.getFxSeqSoloMask();
    if ((soloMask & (1u << (uint32_t) oldLane)) != 0u)
    {
        soloMask &= ~(1u << (uint32_t) oldLane);
        soloMask |= (1u << (uint32_t) targetLane);
        processor.setFxSeqSoloMask(soloMask);
    }

    // Remove/hide oldLane and clear its old effect state so nothing lingers in audio
    if (GlitchStepEngine::isUserLane(oldLane))
    {
        resetGlitchLaneState(oldLane);
    }
    else
    {
        hiddenLanesMask |= (1u << (uint32_t) oldLane);
        resetGlitchLaneState(oldLane);
        setParam(state, "GLITCH_BYPASS_" + juce::String(oldLane), 1.0f);
    }

    computeGlitchLaneRects();
    syncAudioOrderFromRows();
    updateFxRowButton();
    refreshUserFxPageButtons();
    selectGlitchLane(targetLane);
    updateVisibility();
    resized();
    repaint();
}

void LfoComponent::replaceLaneWithUserFx(int oldLane, int chosenType)
{
    if (! juce::isPositiveAndBelow(oldLane, GlitchStepEngine::numAllLanes) || chosenType <= 0)
        return;

    auto& state = processor.apvts;
    if (GlitchStepEngine::isUserLane(oldLane))
    {
        const int row = oldLane - GlitchStepEngine::firstUserLane;
        setParam(state, GlitchStepEngine::getUserRowTypeId(row), (float) chosenType);
        computeGlitchLaneRects();
        updateFxRowButton();
        refreshUserFxPageButtons();
        selectGlitchLane(oldLane);
        updateVisibility();
        resized();
        repaint();
        return;
    }

    // Replacing a built-in lane in-place with a User FX slot
    int freeRow = -1;
    for (int r = 0; r < GlitchStepEngine::numUserRows; ++r)
        if (userRowType(r) == 0)
        {
            freeRow = r;
            break;
        }
    if (freeRow < 0)
        return;

    const int newLane = GlitchStepEngine::firstUserLane + freeRow;
    const auto& oldInfo = GlitchStepEngine::getLaneInfo(oldLane);
    const auto& newInfo = GlitchStepEngine::getLaneInfo(newLane);

    // Copy 16 step levels from oldLane into the new User FX row (normalizing bipolar lanes)
    bool anyNonZero = false;
    const float maxAbs = juce::jmax(1.0f, juce::jmax(std::abs(oldInfo.minValue), std::abs(oldInfo.maxValue)));
    for (int s = 0; s < GlitchStepEngine::numSteps; ++s)
    {
        const float raw = rawParam(state, juce::String(oldInfo.paramPrefix) + juce::String(s));
        const float mapped = (oldInfo.minValue < 0.0f)
            ? juce::jlimit(0.0f, 1.0f, std::abs(raw) / maxAbs)
            : juce::jlimit(0.0f, 1.0f, raw);
        anyNonZero = anyNonZero || mapped > 0.005f;
        setParam(state, juce::String(newInfo.paramPrefix) + juce::String(s), mapped);
    }
    if (! anyNonZero)
        for (int s = 0; s < GlitchStepEngine::numSteps; ++s)
            setParam(state, juce::String(newInfo.paramPrefix) + juce::String(s), (s % 4) == 2 ? 1.0f : 0.0f);

    // Place the new User FX row at the exact visual position of oldLane
    auto itOld = std::find(customRowOrder.begin(), customRowOrder.end(), oldLane);
    auto itNew = std::find(customRowOrder.begin(), customRowOrder.end(), newLane);
    if (itOld != customRowOrder.end() && itNew != customRowOrder.end())
        std::iter_swap(itOld, itNew);

    setParam(state, "GLITCH_BYPASS_" + juce::String(newLane), 0.0f);
    setParam(state, GlitchStepEngine::getUserRowTypeId(freeRow), (float) chosenType);

    uint32_t soloMask = processor.getFxSeqSoloMask();
    if ((soloMask & (1u << (uint32_t) oldLane)) != 0u)
    {
        soloMask &= ~(1u << (uint32_t) oldLane);
        soloMask |= (1u << (uint32_t) newLane);
        processor.setFxSeqSoloMask(soloMask);
    }

    // Hide, reset & bypass old built-in lane so old pitch/melody/effects stop immediately
    hiddenLanesMask |= (1u << (uint32_t) oldLane);
    resetGlitchLaneState(oldLane);
    setParam(state, "GLITCH_BYPASS_" + juce::String(oldLane), 1.0f);

    computeGlitchLaneRects();
    syncAudioOrderFromRows();
    updateFxRowButton();
    refreshUserFxPageButtons();
    selectGlitchLane(newLane);
    updateVisibility();
    resized();
    repaint();
}

void LfoComponent::addUserRow()
{
    int freeRow = -1;
    for (int row = 0; row < GlitchStepEngine::numUserRows; ++row)
    {
        if (userRowType(row) == 0)
        {
            freeRow = row;
            break;
        }
    }

    const uint32_t hiddenBuiltInMask = hiddenLanesMask & ~(1u << (uint32_t) accentLane);
    if (freeRow < 0 && hiddenBuiltInMask == 0u)
        return;

    juce::PopupMenu menu;
    menu.addSectionHeader("Add Effect");

    // Any currently hidden built-in FX-SEQ effects appear seamlessly as normal effects
    bool addedBuiltIn = false;
    for (const int lane : kBuiltInEffectLanes)
    {
        if ((hiddenBuiltInMask & (1u << (uint32_t) lane)) != 0u)
        {
            menu.addItem(200 + lane, builtInEffectDisplayName(lane));
            addedBuiltIn = true;
        }
    }

    if (freeRow >= 0)
    {
        if (addedBuiltIn)
            menu.addSeparator();
        const auto names = GlitchStepEngine::getUserRowTypeNames();
        for (int i = 1; i < names.size(); ++i)
            menu.addItem(100 + i, names[i]);
    }

    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&addFxRowBtn),
        [safeThis = juce::Component::SafePointer<LfoComponent>(this), freeRow](int result)
        {
            if (safeThis == nullptr || result == 0)
                return;
            if (result >= 200 && result < 200 + GlitchStepEngine::numLanes)
            {
                safeThis->restoreGlitchLane(result - 200);
                return;
            }
            if (result >= 101 && freeRow >= 0 && safeThis->userRowType(freeRow) == 0)
            {
                auto& state = safeThis->processor.apvts;
                const int lane = GlitchStepEngine::firstUserLane + freeRow;
                const juce::String prefix(GlitchStepEngine::getLaneInfo(lane).paramPrefix);
                bool empty = true;
                for (int step = 0; step < GlitchStepEngine::numSteps; ++step)
                    empty = empty && rawParam(state, prefix + juce::String(step)) < 0.005f;
                if (empty)
                    for (int step = 0; step < GlitchStepEngine::numSteps; ++step)
                        setParam(state, prefix + juce::String(step), (step % 4) == 2 ? 1.0f : 0.0f);
                setParam(state, "GLITCH_BYPASS_" + juce::String(lane), 0.0f);
                setParam(state, GlitchStepEngine::getUserRowTypeId(freeRow), (float) (result - 100));
                safeThis->computeGlitchLaneRects();
                safeThis->updateFxRowButton();
                safeThis->refreshUserFxPageButtons();
                safeThis->selectGlitchLane(lane);
                safeThis->updateVisibility();
                safeThis->resized();
                safeThis->repaint();
            }
        });
}

void LfoComponent::showEffectSwitcherMenu(int lane, juce::Component* target)
{
    if (! juce::isPositiveAndBelow(lane, GlitchStepEngine::numAllLanes))
        return;

    auto& apvts = processor.apvts;
    const bool isUser = GlitchStepEngine::isUserLane(lane);
    const int userRow = isUser ? (lane - GlitchStepEngine::firstUserLane) : -1;
    const int currentUserType = isUser ? userRowType(userRow) : 0;
    const auto fxNames = GlitchStepEngine::getUserRowTypeNames();

    int freeUserRow = -1;
    for (int r = 0; r < GlitchStepEngine::numUserRows; ++r)
        if (userRowType(r) == 0)
        {
            freeUserRow = r;
            break;
        }
    const bool canPickUserFx = isUser || freeUserRow >= 0;

    const juce::String headerTitle = isUser
        ? fxNames[juce::jlimit(0, fxNames.size() - 1, currentUserType)].toUpperCase()
        : builtInEffectDisplayName(lane).toUpperCase();

    const int totalVisible = visibleLaneRows + ((hiddenLanesMask & (1u << (uint32_t) tuneLane)) == 0u ? 1 : 0);

    juce::PopupMenu menu;
    menu.addSectionHeader(headerTitle);
    menu.addItem(1, "Bypass", true, rawParam(apvts, "GLITCH_BYPASS_" + juce::String(lane)) >= 0.5f);
    menu.addItem(2, "Lock row (keeps it through preset changes)", true, isLockBitSet(GlitchStepEngine::laneLockBit(lane)));
    menu.addItem(3, "Random steps");
    menu.addItem(4, "Clear steps");
    menu.addItem(5, "Remove row", isUser || totalVisible > 1, false);

    menu.addSeparator();
    menu.addSectionHeader("Sequencer Effects");
    for (const int bLane : kBuiltInEffectLanes)
    {
        const bool isCurrent = (! isUser && bLane == lane);
        const bool activeElsewhere = (! isCurrent && (hiddenLanesMask & (1u << (uint32_t) bLane)) == 0u);
        juce::String label = builtInEffectDisplayName(bLane);
        if (activeElsewhere)
            label += "  (in list)";
        menu.addItem(200 + bLane, label, true, isCurrent);
    }

    menu.addSeparator();
    menu.addSectionHeader(canPickUserFx ? "FX Effects" : "FX Effects  (all 6 FX slots in use)");
    for (int i = 1; i < fxNames.size(); ++i)
        menu.addItem(100 + i, fxNames[i], canPickUserFx, isUser && i == currentUserType);

    auto options = juce::PopupMenu::Options();
    if (target != nullptr)
        options = options.withTargetComponent(target);
    menu.showMenuAsync(options, [safeThis = juce::Component::SafePointer<LfoComponent>(this), lane](int result)
    {
        if (safeThis == nullptr || result == 0)
            return;

        auto& state = safeThis->processor.apvts;
        const juce::String prefix(GlitchStepEngine::getLaneInfo(lane).paramPrefix);

        if (result == 1)
        {
            const auto id = "GLITCH_BYPASS_" + juce::String(lane);
            setParam(state, id, rawParam(state, id) >= 0.5f ? 0.0f : 1.0f);
            safeThis->syncUserFxInspectorButtons();
            safeThis->repaint(safeThis->graphArea);
        }
        else if (result == 2)
        {
            safeThis->toggleLaneLock(lane);
        }
        else if (result == 3)
        {
            GlitchStepEngine::randomizeLane(state, lane, safeThis->glitchRng, safeThis->processor.getFxSeqLocks());
            safeThis->repaint(safeThis->graphArea);
        }
        else if (result == 4)
        {
            for (int step = 0; step < GlitchStepEngine::numSteps; ++step)
                setParam(state, prefix + juce::String(step), 0.0f);
            safeThis->repaint(safeThis->graphArea);
        }
        else if (result == 5)
        {
            safeThis->removeGlitchLane(lane);
        }
        else if (result >= 200 && result < 200 + GlitchStepEngine::numLanes)
        {
            safeThis->replaceLaneWithBuiltIn(lane, result - 200);
        }
        else if (result >= 101)
        {
            safeThis->replaceLaneWithUserFx(lane, result - 100);
        }
    });
}

//==============================================================================
// FX-Sequencer painting
//==============================================================================
LfoComponent::MeterInfo LfoComponent::makeMeterInfo(int meterChoice, bool synced, double stepQuarters) const
{
    MeterInfo info;
    if (! synced || meterChoice == BarMeter::off || stepQuarters <= 0.0)
        return info;
    const int hostNum = processor.getHostMeterNumerator();
    const int hostDen = processor.getHostMeterDenominator();
    const double bar = BarMeter::barQuarters(meterChoice, hostNum, hostDen);
    if (bar <= 0.0)
        return info;
    info.active = true;
    info.stepQuarters = stepQuarters;
    info.beatQuarters = BarMeter::beatQuarters(meterChoice, hostNum, hostDen);
    info.stepsPerBar = BarMeter::stepsPerBar(bar, stepQuarters);
    return info;
}

LfoComponent::MeterInfo LfoComponent::glitchMeterInfo() const
{
    auto& apvts = processor.apvts;
    return makeMeterInfo((int) rawParam(apvts, "GLITCH_METER"), rawParam(apvts, "GLITCH_SYNC", 1.0f) >= 0.5f,
                         MusicalTime::getBeatsPerCycle((int) rawParam(apvts, "GLITCH_DIVISION", 6.0f)));
}

void LfoComponent::paintGlitchGraph(juce::Graphics& g, juce::Rectangle<float> area)
{
    auto& apvts = processor.apvts;
    const bool enabled = glitchUi.enableBtn.getToggleState();
    const int echoSteps = GlitchStepEngine::getEchoTimeSteps((int) rawParam(apvts, "GLITCH_ECHO_TIME", 3.0f));
    const bool echoAudible = rawParam(apvts, "GLITCH_ECHO") > 0.01f;
    const auto& engine = processor.getGlitchStepEngine();

    const int grooveIdx = juce::jlimit(0, GlitchStepEngine::numGrooves - 1, glitchUi.grooveBox.getSelectedItemIndex());
    const int intIdx    = juce::jlimit(0, GlitchStepEngine::numIntervalSets - 1, glitchUi.intervalsBox.getSelectedItemIndex());
    const auto [loopStart, loopLen] = getGlitchLoop();
    const int loopEnd = loopStart + loopLen;
    const int gateMode = (int) rawParam(apvts, "GLITCH_GATE_MODE");

    const float melodyAmt = (float) glitchUi.melodySlider.getValue();
    const float chopAmt   = (float) glitchUi.chopSlider.getValue();
    const float filtAmt   = (float) glitchUi.filterSlider.getValue();
    const float revWet    = (float) glitchUi.revWetSlider.getValue();
    const float revAuto   = (float) glitchUi.revAutoSlider.getValue();

    SynthUi::drawOledScreen(g, area, 5.0f, enabled ? glitchAccent(SynthUi::coral).withAlpha(0.45f) : SynthUi::edge.withAlpha(0.42f));
    g.saveState();
    g.reduceClipRegion(area.reduced(1.0f).toNearestInt());

    const int activeStep = enabled ? engine.getVisualStep() : -1;
    const int activeBar  = enabled ? engine.getVisualBar() : 0;
    const float livePhase = enabled ? engine.getVisualStepPhase() : 0.0f;
    const float alpha = enabled ? 1.0f : 0.36f;
    const float stepW = glitchGridBounds.getWidth() / (float) GlitchStepEngine::numSteps;
    const float gridX = glitchGridBounds.getX();

    const auto readLane = [&apvts](int laneIndex, int step)
    {
        return rawParam(apvts, juce::String(GlitchStepEngine::getLaneInfo(laneIndex).paramPrefix) + juce::String(step));
    };
    const uint32_t soloMask = processor.getFxSeqSoloMask();
    const auto laneBypassed = [&apvts](int laneIndex)
    {
        return rawParam(apvts, "GLITCH_BYPASS_" + juce::String(laneIndex)) >= 0.5f;
    };
    const auto laneMuted = [&laneBypassed, soloMask](int laneIndex)
    {
        if (soloMask != 0u)
            return (soloMask & (1u << (uint32_t) laneIndex)) == 0u;
        return laneBypassed(laneIndex);
    };

    const float scale = uiScale();
    std::array<int, GlitchStepEngine::numUserRows> userTypes {};
    for (int row = 0; row < GlitchStepEngine::numUserRows; ++row)
        userTypes[(size_t) row] = userRowType(row);
    const auto colourOf = [&userTypes](int lane)
    {
        return laneColour(lane, GlitchStepEngine::isUserLane(lane) ? userTypes[(size_t) (lane - GlitchStepEngine::firstUserLane)] : 0);
    };

    // Studio Hardware mini padlock key: solid lit keycap when locked, matte dark key when unlocked
    const auto drawLock = [&g, scale](juce::Rectangle<float> r, bool locked, bool hovered)
    {
        if (r.isEmpty())
            return;
        constexpr float corner = 2.0f;
        const float size = juce::jmin(r.getWidth() - 4.0f, r.getHeight() - 3.0f, 9.5f * scale);
        if (locked)
        {
            const auto lit = LockButton::hardwareLitColour(glitchAccent(SynthUi::amber));
            juce::ColourGradient fill(lit.interpolatedWith(juce::Colours::white, hovered ? 0.12f : 0.06f), 0.0f, r.getY(),
                                      lit.withRotatedHue(0.02f).darker(0.16f), 0.0f, r.getBottom(), false);
            g.setGradientFill(fill);
            g.fillRoundedRectangle(r, corner);
            g.setColour(juce::Colours::white.withAlpha(0.10f));
            g.fillRect(r.getX() + corner, r.getY(), juce::jmax(0.0f, r.getWidth() - corner * 2.0f), 0.5f);
            LockButton::drawPadlock(g, r.getCentreX(), r.getCentreY() + 0.5f, size, true,
                                    SynthUi::activeText, lit.darker(0.55f));
        }
        else
        {
            const auto base = hovered ? SynthUi::controlHover : SynthUi::oledControl.withAlpha(0.85f);
            juce::ColourGradient fill(base.brighter(0.05f), 0.0f, r.getY(), base.darker(0.06f), 0.0f, r.getBottom(), false);
            g.setGradientFill(fill);
            g.fillRoundedRectangle(r, corner);
            LockButton::drawPadlock(g, r.getCentreX(), r.getCentreY() + 0.5f, size, false,
                                    hovered ? SynthUi::oledActiveText : SynthUi::oledTextDim.withAlpha(0.75f));
        }
    };

    // Organized row controls: framed Lock, wide Name pill, S (solo), B (bypass), RND die — all with hover states
    const auto inkCol = [](juce::Colour c, float amt)
    {
        return SynthUi::isLightTheme ? c.darker(amt) : c.brighter(amt);
    };
    const int totalVisibleChannels = visibleLaneRows + ((hiddenLanesMask & (1u << (uint32_t) tuneLane)) == 0u ? 1 : 0);
    const auto drawLaneHeader = [&](juce::Rectangle<float> lock, juce::Rectangle<float> label,
                                    juce::Rectangle<float> soloR, juce::Rectangle<float> bypassR,
                                    juce::Rectangle<float> random, juce::Rectangle<float> removeR,
                                    int lane, bool hot)
    {
        const auto col = colourOf(lane);
        const bool bypassed = laneBypassed(lane);
        const bool soloed = (soloMask & (1u << (uint32_t) lane)) != 0u;
        const bool muted = laneMuted(lane);
        const bool userLane = GlitchStepEngine::isUserLane(lane);
        const bool isSelected = lane == selectedGlitchLane;
        const bool isHovLock   = hoverHeaderHit.lane == lane && hoverHeaderHit.action == LaneAction::lock;
        const bool isHovName   = hoverHeaderHit.lane == lane && hoverHeaderHit.action == LaneAction::select;
        const bool isHovSolo   = hoverHeaderHit.lane == lane && hoverHeaderHit.action == LaneAction::solo;
        const bool isHovBypass = hoverHeaderHit.lane == lane && hoverHeaderHit.action == LaneAction::bypass;
        const bool isHovRnd    = hoverHeaderHit.lane == lane && hoverHeaderHit.action == LaneAction::randomize;
        const bool isHovRemove = hoverHeaderHit.lane == lane && hoverHeaderHit.action == LaneAction::remove;

        drawLock(lock, isLockBitSet(GlitchStepEngine::laneLockBit(lane)), isHovLock);

        const float a = muted ? 0.40f : 1.0f;
        g.setColour(col.withAlpha((hot || isSelected ? 0.30f : (isHovName ? 0.22f : 0.12f)) * a));
        g.fillRoundedRectangle(label, 2.5f);
        g.setColour((isHovName ? inkCol(col, 0.30f) : col).withAlpha((hot || isSelected || isHovName ? 0.94f : 0.52f) * a));
        if (! SynthUi::isHardwareSkin() || hot || isSelected || isHovName)   // the skin frames only the row in focus
            g.drawRoundedRectangle(label.reduced(0.4f), 2.5f, isSelected || isHovName ? 1.25f : 0.85f);
        g.setColour((muted ? SynthUi::oledTextDim : inkCol(col, hot || isSelected || isHovName ? 0.36f : 0.18f)));
        g.setFont(juce::Font(juce::FontOptions((lane == 0 ? 13.0f : 11.5f) * (expanded ? 1.32f : 1.0f)).withStyle("Bold")));
        const juce::String name = userLane ? GlitchStepEngine::getUserRowShortName(userTypes[(size_t) (lane - GlitchStepEngine::firstUserLane)])
                                           : GlitchStepEngine::getLaneInfo(lane).name;
        g.drawFittedText(name, label.reduced(3.0f, 0.0f).toNearestInt(), juce::Justification::centred, 1, 0.72f);
        if (isSelected)
        {
            g.setColour(inkCol(col, 0.28f).withAlpha(muted ? 0.55f : 1.0f));
            g.fillRoundedRectangle(label.withWidth(3.2f), 1.5f);
        }
        if (bypassed)
        {
            g.setColour(SynthUi::coral.withAlpha(0.82f));
            g.drawLine(label.getX() + 5.0f, label.getCentreY(), label.getRight() - 5.0f, label.getCentreY(), 1.15f);
        }

        const auto sbFont = juce::Font(juce::FontOptions(15.0f * (expanded ? 1.15f : 1.0f)).withStyle("Bold"));
        g.setFont(sbFont);
        // Solo button (S)
        const auto soloCol = glitchAccent(SynthUi::amber);
        g.setColour(soloed ? soloCol.withAlpha(0.44f) : (isHovSolo ? SynthUi::controlHover : SynthUi::oledControl.withAlpha(0.75f)));
        g.fillRoundedRectangle(soloR, 2.5f);
        g.setColour(soloed ? inkCol(soloCol, 0.35f) : (isHovSolo ? soloCol.withAlpha(0.90f) : SynthUi::edge.withAlpha(0.65f)));
        g.drawRoundedRectangle(soloR.reduced(0.4f), 2.5f, soloed || isHovSolo ? 1.0f : 0.75f);
        g.setColour(soloed ? SynthUi::oledActiveText : (isHovSolo ? inkCol(soloCol, 0.25f) : SynthUi::textMuted));
        g.drawFittedText("S", soloR.toNearestInt(), juce::Justification::centred, 1);

        // Bypass button (B)
        const auto bypassCol = glitchAccent(SynthUi::coral);
        g.setColour(bypassed ? bypassCol.withAlpha(0.46f) : (isHovBypass ? SynthUi::controlHover : SynthUi::oledControl.withAlpha(0.75f)));
        g.fillRoundedRectangle(bypassR, 2.5f);
        g.setColour(bypassed ? inkCol(bypassCol, 0.35f) : (isHovBypass ? bypassCol.withAlpha(0.90f) : SynthUi::edge.withAlpha(0.65f)));
        g.drawRoundedRectangle(bypassR.reduced(0.4f), 2.5f, bypassed || isHovBypass ? 1.0f : 0.75f);
        g.setColour(bypassed ? SynthUi::oledActiveText : (isHovBypass ? inkCol(bypassCol, 0.25f) : SynthUi::textMuted));
        g.drawFittedText("B", bypassR.toNearestInt(), juce::Justification::centred, 1);

        // Random: a die face with two pips
        g.setColour(isHovRnd ? col.withAlpha(0.28f) : SynthUi::oledControl.withAlpha(0.75f));
        g.fillRoundedRectangle(random, 2.5f);
        g.setColour(isHovRnd ? inkCol(col, 0.35f) : SynthUi::edge.withAlpha(0.65f));
        g.drawRoundedRectangle(random.reduced(0.4f), 2.5f, isHovRnd ? 1.0f : 0.75f);
        g.setColour(isHovRnd ? SynthUi::oledActiveText : inkCol(col, 0.22f));
        const float minDim = juce::jmin(random.getWidth(), random.getHeight());
        const float pipOffset = minDim * 0.20f;
        const float pipD = juce::jlimit(1.8f, 3.0f, minDim * 0.20f);
        const float pipR = pipD * 0.5f;
        const auto c = random.getCentre();
        g.fillEllipse(c.x - pipOffset - pipR, c.y - pipOffset - pipR, pipD, pipD);
        g.fillEllipse(c.x + pipOffset - pipR, c.y + pipOffset - pipR, pipD, pipD);

        // Remove button (×): removes User FX rows or hides built-in channels (always keep at least 1 row)
        const bool canRemove = userLane || totalVisibleChannels > 1;
        g.setColour(canRemove && isHovRemove ? bypassCol.withAlpha(0.42f) : SynthUi::oledControl.withAlpha(canRemove ? 0.72f : 0.28f));
        g.fillRoundedRectangle(removeR, 2.5f);
        g.setColour(canRemove && isHovRemove ? inkCol(bypassCol, 0.35f) : SynthUi::edge.withAlpha(canRemove ? 0.58f : 0.24f));
        g.drawRoundedRectangle(removeR.reduced(0.4f), 2.5f, canRemove && isHovRemove ? 1.0f : 0.70f);
        const float xr = juce::jmin(removeR.getWidth(), removeR.getHeight()) * 0.24f;
        const auto rc = removeR.getCentre();
        g.setColour(canRemove && isHovRemove ? SynthUi::oledActiveText : SynthUi::oledTextDim.withAlpha(canRemove ? 0.72f : 0.25f));
        g.drawLine(rc.x - xr, rc.y - xr, rc.x + xr, rc.y + xr, 1.25f);
        g.drawLine(rc.x + xr, rc.y - xr, rc.x - xr, rc.y + xr, 1.25f);
    };

    // ---- Loop brace + crisp column legend above the 7 control columns ----
    {
        g.setColour(SynthUi::oledControl.withAlpha(0.5f));
        g.fillRect(glitchLoopRow);
        auto brace = juce::Rectangle<float>(gridX + (float) loopStart * stepW, glitchLoopRow.getY(),
                                            (float) loopLen * stepW, glitchLoopRow.getHeight());
        const bool dragging = glitchDrag == GlitchDrag::loopStart || glitchDrag == GlitchDrag::loopEnd
                           || glitchDrag == GlitchDrag::loopMove;
        g.setColour(glitchAccent(SynthUi::accent).withAlpha(dragging ? 0.80f : 0.62f));
        g.fillRect(brace.reduced(0.0f, 2.0f));
        g.setColour(glitchAccent(SynthUi::accent).brighter(0.25f));
        g.fillRect(brace.withWidth(3.0f));
        g.fillRect(brace.withLeft(brace.getRight() - 3.0f));
        g.setFont(juce::FontOptions(10.5f * scale).withStyle("Bold"));
        g.setColour(SynthUi::oledActiveText);
        if (brace.getWidth() > 40.0f)
            g.drawText(juce::String(loopLen) + (loopLen == 1 ? " STEP" : " STEPS"), brace, juce::Justification::centred, false);

        // Mini column headers so each control column reads instantly
        g.setFont(juce::FontOptions(10.0f * scale).withStyle("Bold"));
        g.setColour(SynthUi::oledTextDim.withAlpha(0.84f));
        g.drawFittedText("ORD",  glitchColOrderRect.toNearestInt(),  juce::Justification::centred, 1);
        g.drawFittedText("LANE", glitchColNameRect.toNearestInt(),   juce::Justification::centred, 1);
        g.drawFittedText("S",    glitchColSoloRect.toNearestInt(),   juce::Justification::centred, 1);
        g.drawFittedText("B",    glitchColBypassRect.toNearestInt(), juce::Justification::centred, 1);
        g.drawFittedText("RND",  glitchColRndRect.toNearestInt(),    juce::Justification::centred, 1);
        g.drawFittedText("X",    glitchColRemoveRect.toNearestInt(), juce::Justification::centred, 1);
        drawLock(glitchLoopLockRect, isLockBitSet(GlitchStepEngine::loopLockBit), hoverLoopLock);
    }

    // ---- TUNE row: text only; drag a number up or down ----
    const bool showTune = ! glitchHeaderRow.isEmpty();
    if (showTune)
        drawLaneHeader(glitchTuneLockRect, glitchTuneLabelRect, glitchTuneSoloRect, glitchTuneBypassRect,
                       glitchTuneRandomRect, glitchTuneRemoveRect, tuneLane, glitchDrag == GlitchDrag::tune);
    const bool tuneBypassed = laneMuted(tuneLane);

    // ---- Lane backgrounds ----
    const auto drawOrderArrow = [&g](juce::Rectangle<float> r, bool up, bool canMove, bool hovered)
    {
        if (r.isEmpty())
            return;
        g.setColour(canMove && hovered ? SynthUi::accent.withAlpha(0.32f)
                                       : SynthUi::oledControl.withAlpha(canMove ? 0.78f : 0.26f));
        g.fillRoundedRectangle(r, 2.0f);
        g.setColour(canMove && hovered ? SynthUi::accent.brighter(0.25f)
                                       : SynthUi::edge.withAlpha(canMove ? 0.65f : 0.25f));
        g.drawRoundedRectangle(r.reduced(0.35f), 2.0f, canMove && hovered ? 1.0f : 0.65f);
        const float cx = r.getCentreX();
        const float cy = r.getCentreY();
        const float hw = juce::jmin(3.5f, r.getWidth() * 0.28f);
        const float hh = juce::jmin(2.6f, r.getHeight() * 0.30f);
        juce::Path tri;
        if (up)
            tri.addTriangle(cx, cy - hh, cx - hw, cy + hh, cx + hw, cy + hh);
        else
            tri.addTriangle(cx, cy + hh, cx - hw, cy - hh, cx + hw, cy - hh);
        g.setColour((canMove ? (hovered ? SynthUi::oledActiveText : SynthUi::oledText) : SynthUi::oledTextDim)
                        .withAlpha(canMove ? 0.92f : 0.24f));
        g.fillPath(tri);
    };

    const auto findLaneRect = [&](int targetLane, juce::Rectangle<float>& outRect) -> bool
    {
        for (int row = 0; row < visibleLaneRows; ++row)
            if (rowLanes[(size_t) row] == targetLane)
            {
                outRect = glitchLaneRects[(size_t) row];
                return true;
            }
        return false;
    };

    for (int row = 0; row < visibleLaneRows; ++row)
    {
        const int lane = rowLanes[(size_t) row];
        const auto& laneRect = glitchLaneRects[(size_t) row];
        const auto col = colourOf(lane);
        const bool laneHot = draggingGlitchLane == lane;
        const bool hovUp   = hoverHeaderHit.visibleRow == row && hoverHeaderHit.action == LaneAction::moveUp;
        const bool hovDown = hoverHeaderHit.visibleRow == row && hoverHeaderHit.action == LaneAction::moveDown;
        drawOrderArrow(glitchLaneUpRects[(size_t) row], true, row > 0, hovUp);
        drawOrderArrow(glitchLaneDownRects[(size_t) row], false, row + 1 < visibleLaneRows, hovDown);
        drawLaneHeader(glitchLaneLockRects[(size_t) row], glitchLaneLabelRects[(size_t) row],
                       glitchLaneSoloRects[(size_t) row], glitchLaneBypassRects[(size_t) row],
                       glitchLaneRandomRects[(size_t) row], glitchLaneRemoveRects[(size_t) row], lane, laneHot);

        // Clean raw dark track bands separated by strong tribal ink divider lines
        // The bands lie on the OLED screen (opaque), so they are filled as one opaque colour
        g.setColour(SynthUi::blendOver(SynthUi::displayBg, SynthUi::oledControl.withAlpha(row % 2 == 0 ? 0.30f : 0.16f)));
        g.fillRect(laneRect);
        g.setColour(SynthUi::displayBg.withAlpha(0.75f));
        g.drawHorizontalLine(juce::roundToInt(laneRect.getBottom()), laneRect.getX(), laneRect.getRight());
        if (GlitchStepEngine::getLaneInfo(lane).minValue < 0.0f)
        {
            g.setColour(col.withAlpha(0.24f));
            g.drawHorizontalLine(juce::roundToInt(laneRect.getCentreY()), laneRect.getX(), laneRect.getRight());
        }
        if (lane == 0)
        {
            // Strong ink top & bottom rules framing the GATE band (mudcloth band style)
            g.setColour(col.withAlpha(laneMuted(0) ? 0.16f : 0.48f));
            g.drawHorizontalLine(juce::roundToInt(laneRect.getY()), laneRect.getX(), laneRect.getRight());
            g.drawHorizontalLine(juce::roundToInt(laneRect.getBottom()), laneRect.getX(), laneRect.getRight());
        }
    }

    // Beat dividers. With a bar meter they follow its beats from the loop start, and the bar line is accented.
    const float gridTopY = showTune ? glitchHeaderRow.getY() : glitchGridBounds.getY();
    const auto meter = glitchMeterInfo();
    if (meter.active)
    {
        const auto [meterLoopStart, meterLoopLen] = getGlitchLoop();
        for (int b = meterLoopStart + 1; b < GlitchStepEngine::numSteps; ++b)
        {
            const int k = b - meterLoopStart;
            const bool barLine = k == meter.stepsPerBar;
            if (! barLine && ! BarMeter::isOnGrid(k % juce::jmax(1, meter.stepsPerBar), meter.stepQuarters, meter.beatQuarters))
                continue;
            const float bx = gridX + (float) b * stepW;
            g.setColour(barLine ? SynthUi::accent.withAlpha(0.85f) : SynthUi::oledGrid.withAlpha(0.36f));
            g.drawVerticalLine(juce::roundToInt(bx), gridTopY, glitchGridBounds.getBottom());
            if (barLine)
                g.drawVerticalLine(juce::roundToInt(bx) + 1, gridTopY, glitchGridBounds.getBottom());
        }
        juce::ignoreUnused(meterLoopLen);
    }
    else
    {
        for (int b = 4; b < GlitchStepEngine::numSteps; b += 4)
        {
            const float bx = gridX + (float) b * stepW;
            g.setColour(SynthUi::oledGrid.withAlpha(0.36f));
            g.drawVerticalLine(juce::roundToInt(bx), gridTopY, glitchGridBounds.getBottom());
        }
    }

    // ---- Modern Tribal Geometric Glyph Helpers (inspired by mudcloth strokes & etched geometric bands) ----
    const auto drawInkStrokes = [&g](juce::Rectangle<float> r, float val, int stepIdx, juce::Colour ink)
    {
        // Vertical hand-cut mudcloth / totem brush strokes whose height maps directly to val
        const int bars = 3;
        const float gap = 2.0f;
        const float bw = juce::jmax(1.8f, (r.getWidth() - gap * (float) (bars - 1)) / (float) bars);
        g.setColour(ink);
        for (int b = 0; b < bars; ++b)
        {
            // Subtle deterministic organic variation (like carved ink strokes, never messy)
            const float jitter = ((stepIdx * 7 + b * 13) % 5 - 2) * 0.045f;
            const float bh = juce::jlimit(2.0f, r.getHeight(), r.getHeight() * juce::jlimit(0.08f, 1.0f, val + jitter));
            const float bx = r.getX() + (float) b * (bw + gap);
            const float by = r.getBottom() - bh;
            g.fillRoundedRectangle(bx, by, bw, bh, 1.0f);
        }
    };

    const auto drawSharkTeeth = [&g](juce::Rectangle<float> r, float val, juce::Colour ink)
    {
        // Polynesian filled spearhead / shark-tooth blades (image 3 row 2)
        const float h = juce::jmax(3.5f, r.getHeight() * val);
        const int count = val >= 0.62f ? 2 : 1;
        const float w = r.getWidth() / (float) count;
        const float bot = r.getBottom();
        const float top = bot - h;
        g.setColour(ink);
        for (int k = 0; k < count; ++k)
        {
            const float x0 = r.getX() + (float) k * w + 0.8f;
            const float x1 = x0 + w - 1.6f;
            const float cx = (x0 + x1) * 0.5f;
            juce::Path tooth;
            tooth.startNewSubPath(x0, bot);
            tooth.lineTo(cx, top);
            tooth.lineTo(x1, bot);
            tooth.closeSubPath();
            g.fillPath(tooth);
        }
    };

    const auto drawHatchedTriangle = [&g](juce::Rectangle<float> r, float val, int stepIdx, juce::Colour ink)
    {
        // Polynesian diagonally hatched triangular weave (image 3 row 7)
        const float h = juce::jmax(4.0f, r.getHeight() * val);
        const float w = r.getWidth() * 0.92f;
        const float cx = r.getCentreX();
        const float bot = r.getBottom();
        const float top = bot - h;
        juce::Path tri;
        tri.startNewSubPath(cx, top);
        tri.lineTo(cx + w * 0.5f, bot);
        tri.lineTo(cx - w * 0.5f, bot);
        tri.closeSubPath();
        g.setColour(ink.withMultipliedAlpha(0.14f));
        g.fillPath(tri);
        g.setColour(ink);
        g.strokePath(tri, juce::PathStrokeType(1.25f));
        // Inner parallel hatch lines angled like woven Polynesian bands
        if (h >= 7.0f)
        {
            const bool rightSlope = (stepIdx & 1) == 0;
            const int lines = val >= 0.65f ? 3 : 2;
            g.setColour(ink.withMultipliedAlpha(0.82f));
            for (int k = 1; k <= lines; ++k)
            {
                const float t = (float) k / (float) (lines + 1);
                if (rightSlope)
                {
                    const float sx = juce::jmap(t, cx, cx + w * 0.5f);
                    const float sy = juce::jmap(t, top, bot);
                    const float ex = juce::jmap(t, cx - w * 0.5f, cx + w * 0.5f);
                    g.drawLine(sx, sy, ex, bot, 1.05f);
                }
                else
                {
                    const float sx = juce::jmap(t, cx, cx - w * 0.5f);
                    const float sy = juce::jmap(t, top, bot);
                    const float ex = juce::jmap(t, cx + w * 0.5f, cx - w * 0.5f);
                    g.drawLine(sx, sy, ex, bot, 1.05f);
                }
            }
        }
    };

    const auto drawConcentricArc = [&g](juce::Rectangle<float> r, float val, juce::Colour ink)
    {
        // Polynesian concentric wave / semi-circle arch (image 3 row 13)
        const float h = juce::jmax(4.0f, r.getHeight() * val);
        const float radX = juce::jmin(r.getWidth() * 0.46f, h * 1.15f);
        const float cx = r.getCentreX();
        const float bot = r.getBottom() - 0.5f;
        const int rings = val >= 0.72f ? 3 : (val >= 0.38f ? 2 : 1);
        g.setColour(ink);
        for (int k = 0; k < rings; ++k)
        {
            const float scaleF = 1.0f - (float) k * 0.30f;
            const float rx = radX * scaleF;
            const float ry = h * scaleF;
            if (rx < 1.8f || ry < 1.8f)
                break;
            juce::Path arc;
            arc.addCentredArc(cx, bot, rx, ry, 0.0f, -juce::MathConstants<float>::halfPi, juce::MathConstants<float>::halfPi, true);
            g.strokePath(arc, juce::PathStrokeType(k == 0 ? 1.55f : 1.15f));
        }
        if (val >= 0.55f)
            g.fillEllipse(cx - 1.4f, bot - 2.6f, 2.8f, 2.8f);
    };

    const auto drawSpearChevrons = [&g](juce::Rectangle<float> r, float val, juce::Colour ink)
    {
        // Polynesian directional forward chevrons (>>> / image 3 rows 3 & 6)
        const float h = juce::jmax(4.0f, r.getHeight() * juce::jmap(val, 0.38f, 0.92f));
        const float cy = r.getBottom() - h * 0.5f;
        const int count = val >= 0.70f ? 2 : 1;
        const float span = r.getWidth() * 0.82f;
        const float stepX = span / (float) (count + 1);
        g.setColour(ink);
        for (int k = 0; k < count; ++k)
        {
            const float tipX = r.getX() + r.getWidth() * 0.25f + (float) (k + 1) * stepX;
            const float backX = tipX - juce::jmin(5.5f, h * 0.55f);
            juce::Path chev;
            chev.startNewSubPath(backX, cy - h * 0.48f);
            chev.lineTo(tipX, cy);
            chev.lineTo(backX, cy + h * 0.48f);
            if (k == count - 1 && val >= 0.65f)
            {
                chev.lineTo(backX + 2.2f, cy);
                chev.closeSubPath();
                g.fillPath(chev);
            }
            else
            {
                g.strokePath(chev, juce::PathStrokeType(1.45f, juce::PathStrokeType::mitered, juce::PathStrokeType::rounded));
            }
        }
    };

    const auto drawDiamondGlyph = [&g](juce::Rectangle<float> r, float val, juce::Colour ink)
    {
        // Polynesian linked diamond chain motif (image 3 bottom row)
        const float h = juce::jmax(4.0f, r.getHeight() * juce::jmap(val, 0.38f, 0.92f));
        const float rx = juce::jmin(r.getWidth() * 0.44f, h * 0.75f);
        const float ry = h * 0.48f;
        const float cx = r.getCentreX();
        const float cy = r.getBottom() - h * 0.5f;
        juce::Path d;
        d.addQuadrilateral(cx, cy - ry, cx + rx, cy, cx, cy + ry, cx - rx, cy);
        g.setColour(ink);
        g.fillPath(d);
        if (val >= 0.55f)
        {
            g.setColour(SynthUi::displayBg.withAlpha(0.75f));
            g.fillEllipse(cx - 1.3f, cy - 1.3f, 2.6f, 2.6f);
        }
    };

    const auto drawEyeBox = [&g](juce::Rectangle<float> r, float val, juce::Colour ink)
    {
        // Framed square glyph with central ritual dot (▣)
        const float h = juce::jmax(4.0f, r.getHeight() * juce::jmap(val, 0.32f, 0.94f));
        const float w = juce::jmin(r.getWidth() * 0.84f, h * 1.45f);
        const auto box = juce::Rectangle<float>(r.getCentreX() - w * 0.5f, r.getBottom() - h, w, h);
        g.setColour(ink.withMultipliedAlpha(0.14f));
        g.fillRect(box);
        g.setColour(ink);
        g.drawRect(box, 1.35f);
        const float dotR = juce::jlimit(1.2f, 2.8f, juce::jmin(w, h) * 0.20f);
        g.fillEllipse(box.getCentreX() - dotR, box.getCentreY() - dotR, dotR * 2.0f, dotR * 2.0f);
    };

    const auto drawNestedCorner = [&g](juce::Rectangle<float> r, float val, int stepIdx, juce::Colour ink)
    {
        // Nested L-bracket tribal glyph (top-left reference band)
        const float h = juce::jmax(4.0f, r.getHeight() * val);
        const float w = r.getWidth() * 0.84f;
        const float x0 = r.getCentreX() - w * 0.5f;
        const float y0 = r.getBottom() - h;
        const bool mirror = (stepIdx & 1) != 0;
        const int layers = val >= 0.72f ? 3 : (val >= 0.38f ? 2 : 1);
        g.setColour(ink);
        for (int k = 0; k < layers; ++k)
        {
            const float inset = (float) k * 2.8f;
            if (inset * 2.0f >= juce::jmin(w, h))
                break;
            juce::Path p;
            if (! mirror)
            {
                p.startNewSubPath(x0 + inset, y0 + inset);
                p.lineTo(x0 + w - inset, y0 + inset);
                p.lineTo(x0 + w - inset, r.getBottom() - inset);
            }
            else
            {
                p.startNewSubPath(x0 + inset, r.getBottom() - inset);
                p.lineTo(x0 + inset, y0 + inset);
                p.lineTo(x0 + w - inset, y0 + inset);
            }
            g.strokePath(p, juce::PathStrokeType(k == 0 ? 1.45f : 1.1f));
        }
    };

    const auto drawStackedBars = [&g](juce::Rectangle<float> r, float val, juce::Colour ink)
    {
        // Horizontal stacked tribal dash pyramid (bottom-right reference band)
        const int count = juce::jlimit(1, 5, juce::roundToInt(val * 4.5f + 0.5f));
        const float h = juce::jmax(3.0f, r.getHeight() * val);
        const float stepY = h / (float) count;
        g.setColour(ink);
        for (int k = 0; k < count; ++k)
        {
            const float frac = 1.0f - (float) k * 0.14f;
            const float bw = r.getWidth() * 0.84f * frac;
            const float y = r.getBottom() - ((float) k + 0.5f) * stepY;
            g.fillRoundedRectangle(r.getCentreX() - bw * 0.5f, y - 0.9f, bw, 1.8f, 0.8f);
        }
    };

    juce::Path filtCurve, revCurve, gateShape;
    juce::Rectangle<float> gateLaneRect, filtLaneRect, revLaneRect;
    const bool hasGateLane = findLaneRect(0, gateLaneRect);
    const bool hasFiltLane = findLaneRect(2, filtLaneRect);
    const bool hasRevLane  = findLaneRect(3, revLaneRect);

    for (int i = 0; i < GlitchStepEngine::numSteps; ++i)
    {
        const bool inLoop = i >= loopStart && i < loopEnd;
        const bool isCurrent = enabled && inLoop && i == activeStep;
        const float stepAlpha = inLoop ? alpha : alpha * 0.18f;
        const float colX = gridX + (float) i * stepW;

        const float cVal = readLane(1, i);
        const float fVal = readLane(2, i);
        const float rVal = readLane(3, i);
        const int tuneVal = tuneBypassed ? 0 : juce::roundToInt(readLane(tuneLane, i));

        const bool isChop = (GlitchStepEngine::isStepChopAccent(grooveIdx, i) || cVal > 0.58f) && chopAmt > 0.05f;
        const int shift = GlitchStepEngine::getStepPitchShiftSemitones(grooveIdx, intIdx, melodyAmt, i, activeBar);
        const int shiftAlt = GlitchStepEngine::getStepPitchShiftSemitones(grooveIdx, intIdx, melodyAmt, i, (activeBar + 1) & 3);
        const int displayShift = (shift != 0 ? shift : shiftAlt) + tuneVal;

        // TUNE text cell
        if (showTune)
        {
            auto tuneCell = juce::Rectangle<float>(colX + 1.0f, glitchHeaderRow.getY(), stepW - 2.0f, glitchHeaderRow.getHeight());
            const bool tuneDragged = glitchDrag == GlitchDrag::tune && tuneDragStep == i;
            // The cell shows the value you set (TUNE); only where that is zero, the MELODY interval of the step
            const bool showOwnTune = tuneVal != 0 || tuneDragged;
            const int shownShift = showOwnTune ? tuneVal : displayShift;
            if (isCurrent || tuneDragged)
            {
                g.setColour((tuneDragged ? colourOf(tuneLane) : colourOf(0)).withAlpha(0.22f));
                g.fillRect(tuneCell);
            }
            if (shownShift != 0 || tuneDragged)
            {
                g.setColour((showOwnTune ? colourOf(tuneLane) : colourOf(2).withMultipliedAlpha(0.6f)).withAlpha(inLoop ? 0.96f : 0.32f));
                g.setFont(juce::Font(juce::FontOptions((std::abs(shownShift) >= 10 ? 11.0f : 12.5f) * scale).withStyle("Bold")));
                g.drawText((shownShift > 0 ? "+" : "") + juce::String(shownShift), tuneCell, juce::Justification::centred, false);
            }
            else
            {
                g.setColour((isCurrent ? SynthUi::oledActiveText : SynthUi::oledTextDim).withAlpha(inLoop ? 0.85f : 0.30f));
                g.setFont(juce::Font(juce::FontOptions(11.0f * scale)));
                g.drawText(juce::String(i + 1), tuneCell, juce::Justification::centred, false);
            }
        }

        for (int row = 0; row < visibleLaneRows; ++row)
        {
            const int lane = rowLanes[(size_t) row];
            const auto& info = GlitchStepEngine::getLaneInfo(lane);
            const auto& laneRect = glitchLaneRects[(size_t) row];
            const auto col = colourOf(lane);
            const float val = readLane(lane, i);
            const bool bipolar = info.minValue < 0.0f;
            const float laneAlpha = laneMuted(lane) ? 0.20f : 1.0f;

            auto cell = juce::Rectangle<float>(colX + 2.0f, laneRect.getY() + 1.5f, stepW - 4.0f, laneRect.getHeight() - 3.0f);
            if (isCurrent)
            {
                g.setColour(col.withAlpha(0.14f));
                g.fillRect(cell.expanded(1.0f, 0.5f));
            }

            auto ink = col;
            if (lane == 0 && isChop && inLoop)
                ink = colourOf(0).interpolatedWith(colourOf(1), 0.35f);
            const float drawAlpha = (isCurrent ? 1.0f : 0.88f) * stepAlpha * laneAlpha;
            const auto activeInk = (isCurrent ? ink.brighter(0.28f) : ink).withAlpha(drawAlpha);

            if (lane == 4) // TIME: raw rhythmic vertical brush strokes (1 per ratchet repeat)
            {
                const int ratchet = GlitchStepEngine::getRatchetCount(val, (int) rawParam(apvts, "GLITCH_TIME_SET"));
                const float tickGap = ratchet > 6 ? 0.8f : 1.8f;
                const float tickW = juce::jmax(1.2f, (cell.getWidth() - (float) (ratchet - 1) * tickGap) / (float) ratchet);
                const float tickH = ratchet > 1 ? cell.getHeight() * 0.84f : 1.6f;
                g.setColour(ratchet > 1 ? activeInk : activeInk.withMultipliedAlpha(0.24f));
                for (int t = 0; t < ratchet; ++t)
                    g.fillRoundedRectangle(cell.getX() + (float) t * (tickW + tickGap), cell.getBottom() - tickH, tickW, tickH, 0.7f);
                continue;
            }

            const bool isEmpty = std::abs(val) < 0.005f;
            if (isEmpty)
            {
                // Minimalist ink baseline dot for silent steps
                g.setColour(ink.withAlpha(drawAlpha * 0.22f));
                const float yBase = bipolar ? cell.getCentreY() : cell.getBottom() - 1.5f;
                g.fillRect(cell.getCentreX() - 2.0f, yBase - 0.6f, 4.0f, 1.2f);
                continue;
            }

            if (bipolar) // BEND: directional tribal chevron arrow from center axis
            {
                const float norm = juce::jlimit(-1.0f, 1.0f, val / info.maxValue);
                const float bh = juce::jmax(2.5f, std::abs(norm) * cell.getHeight() * 0.48f);
                const float cx = cell.getCentreX();
                const float cy = cell.getCentreY();
                const float tipY = norm >= 0.0f ? cy - bh : cy + bh;
                const float hw = cell.getWidth() * 0.42f;
                juce::Path chev;
                chev.startNewSubPath(cx - hw, cy);
                chev.lineTo(cx, tipY);
                chev.lineTo(cx + hw, cy);
                g.setColour(activeInk.withMultipliedAlpha(0.20f));
                g.fillPath(chev);
                g.setColour(activeInk);
                g.strokePath(chev, juce::PathStrokeType(1.5f, juce::PathStrokeType::mitered, juce::PathStrokeType::rounded));
                g.fillEllipse(cx - 1.3f, tipY - 1.3f, 2.6f, 2.6f);
                continue;
            }

            // Distinct Polynesian / modern-tribal geometric band glyph per lane
            if (lane == 0)
                drawInkStrokes(cell, val, i, activeInk);                                   // GATE: mudcloth vertical ink strokes
            else if (lane == 1)
                drawSharkTeeth(cell, val, activeInk);                                      // CHOP: Polynesian spearhead shark-teeth
            else if (lane == 2)
                drawHatchedTriangle(cell, val, i, activeInk);                              // FILT: woven hatched tribal triangles
            else if (lane == 3)
                drawConcentricArc(cell, val, activeInk);                                   // REV:  concentric wave arches
            else if (lane == 6)
                drawSpearChevrons(cell, val, activeInk);                                   // ACCENT: directional spear chevrons (>>>)
            else if (lane == 8)
            {
                // HOLD: horizontal triple-bar tie glyph bridging into next step
                drawStackedBars(cell, val, activeInk);
                if (val > 0.5f && inLoop)
                {
                    g.setColour(activeInk);
                    const float ly = cell.getCentreY();
                    g.drawLine(cell.getRight() - 1.0f, ly - 1.8f, cell.getRight() + 4.5f, ly - 1.8f, 1.2f);
                    g.drawLine(cell.getRight() - 1.0f, ly + 1.8f, cell.getRight() + 4.5f, ly + 1.8f, 1.2f);
                }
            }
            else if (lane == echoLane)
            {
                // ECHO: Polynesian linked diamond glyph + echo answer hollow diamond
                drawDiamondGlyph(cell, val, activeInk);
                if (val > 0.02f && inLoop && echoAudible)
                {
                    const int answer = loopStart + (i - loopStart + echoSteps) % juce::jmax(1, loopLen);
                    const auto ansCell = juce::Rectangle<float>(gridX + (float) answer * stepW + 3.5f, laneRect.getY() + 2.5f,
                                                                stepW - 7.0f, laneRect.getHeight() - 5.0f);
                    const float rx = ansCell.getWidth() * 0.42f, ry = ansCell.getHeight() * 0.44f;
                    juce::Path ad;
                    ad.addQuadrilateral(ansCell.getCentreX(), ansCell.getCentreY() - ry,
                                        ansCell.getCentreX() + rx, ansCell.getCentreY(),
                                        ansCell.getCentreX(), ansCell.getCentreY() + ry,
                                        ansCell.getCentreX() - rx, ansCell.getCentreY());
                    g.setColour(col.withAlpha(juce::jmin(0.85f, 0.30f + 0.50f * val) * stepAlpha * laneAlpha));
                    g.strokePath(ad, juce::PathStrokeType(1.1f));
                }
            }
            else
            {
                // User FX rows: cycle through Polynesian & etched tribal band motifs
                const int motif = (lane - GlitchStepEngine::firstUserLane) % 4;
                if (motif == 0)      drawNestedCorner(cell, val, i, activeInk);
                else if (motif == 1) drawEyeBox(cell, val, activeInk);
                else if (motif == 2) drawStackedBars(cell, val, activeInk);
                else                 drawConcentricArc(cell, val, activeInk);
            }
        }

        // What the gate actually does to the level across this step, for the current gate mode
        if (inLoop)
        {
            if (hasGateLane)
            {
                const float top = gateLaneRect.getY() + 3.0f, bottom = gateLaneRect.getBottom() - 3.0f;
                const float level = readLane(0, i);
                const auto pointAt = [&](float t, float gain)
                {
                    const juce::Point<float> p(colX + t * stepW, juce::jmap(juce::jlimit(0.0f, 1.0f, gain), bottom, top));
                    if (gateShape.isEmpty()) gateShape.startNewSubPath(p);
                    else                     gateShape.lineTo(p);
                };
                if (gateMode == 1)      { pointAt(0.0f, std::pow((float) (i & 3) * 0.25f, 0.6f)); pointAt(1.0f, std::pow((float) ((i & 3) + 1) * 0.25f, 0.6f)); }
                else if (gateMode == 2) { const float on = level > 0.5f ? 1.0f : 0.0f; pointAt(0.0f, on); pointAt(0.55f, on); pointAt(0.55f, 0.0f); pointAt(1.0f, 0.0f); }
                else if (gateMode == 3) { pointAt(0.0f, 0.0f); pointAt(1.0f, level); }
            }

            const float cx = colX + stepW * 0.5f;
            if (hasFiltLane)
            {
                const float fy = juce::jmap(fVal, 0.0f, 1.0f, filtLaneRect.getBottom() - 2.0f, filtLaneRect.getY() + 2.0f);
                if (filtCurve.isEmpty()) filtCurve.startNewSubPath(cx, fy);
                else                     filtCurve.lineTo(cx, fy);
            }
            if (hasRevLane)
            {
                const float ry = juce::jmap(revWet * juce::jmap(revAuto, 1.0f, rVal), 0.0f, 1.0f, revLaneRect.getBottom() - 2.0f, revLaneRect.getY() + 2.0f);
                if (revCurve.isEmpty()) revCurve.startNewSubPath(cx, ry);
                else                    revCurve.lineTo(cx, ry);
            }
        }
    }

    if (hasGateLane && gateMode != 0 && ! gateShape.isEmpty() && ! laneMuted(0))
    {
        g.setColour(SynthUi::oledActiveText.withAlpha(0.85f * alpha));
        g.strokePath(gateShape, juce::PathStrokeType(1.25f));
    }
    if (hasFiltLane && filtAmt > 0.02f && loopLen > 1 && ! laneMuted(2))
    {
        g.setColour(colourOf(2).withAlpha(0.75f * alpha));
        g.strokePath(filtCurve, juce::PathStrokeType(1.15f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
    if (hasRevLane && revWet > 0.02f && loopLen > 1 && ! laneMuted(3))
    {
        g.setColour(colourOf(3).withAlpha(0.78f * alpha));
        g.strokePath(revCurve, juce::PathStrokeType(1.15f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    // Everything outside the loop brace is shaded
    g.setColour(SynthUi::displayBg.withAlpha(0.60f));
    if (loopStart > 0)
        g.fillRect(gridX, gridTopY, (float) loopStart * stepW, glitchGridBounds.getBottom() - gridTopY);
    if (loopEnd < GlitchStepEngine::numSteps)
        g.fillRect(gridX + (float) loopEnd * stepW, gridTopY,
                   (float) (GlitchStepEngine::numSteps - loopEnd) * stepW, glitchGridBounds.getBottom() - gridTopY);
    // Steps after the bar line never play: the pattern restarts there
    if (meter.active && loopStart + meter.stepsPerBar < loopEnd)
    {
        const int cut = loopStart + meter.stepsPerBar;
        g.setColour(SynthUi::displayBg.withAlpha(0.45f));
        g.fillRect(gridX + (float) cut * stepW, gridTopY, (float) (loopEnd - cut) * stepW, glitchGridBounds.getBottom() - gridTopY);
    }

    if (enabled && activeStep >= loopStart && activeStep < loopEnd)
    {
        // Razor-clean bone/cyan playhead scanline
        const float px = gridX + ((float) activeStep + livePhase) * stepW;
        const auto scanCol = colourOf(0);
        g.setColour(scanCol.withAlpha(0.16f));
        g.fillRect(px - 3.0f, gridTopY, 3.0f, glitchGridBounds.getBottom() - gridTopY);
        g.setColour(scanCol.withAlpha(0.78f));
        g.drawVerticalLine(juce::roundToInt(px), gridTopY, glitchGridBounds.getBottom());

        if (hasGateLane)
        {
            const float gain = juce::jlimit(0.0f, 1.0f, engine.getVisualGateGain());
            g.setColour(colourOf(0).withAlpha(0.9f));
            g.fillRect(gateLaneRect.getRight() - 2.5f, gateLaneRect.getBottom() - gateLaneRect.getHeight() * gain, 2.5f, gateLaneRect.getHeight() * gain);
        }

        const int livePitch = juce::roundToInt(engine.getVisualPitchShift());
        juce::String status = "B" + juce::String(activeBar + 1) + " S" + juce::String(activeStep + 1)
                            + " | REV " + juce::String(juce::roundToInt(engine.getVisualReverbOpen() * 100.0f)) + "%";
        if (livePitch != 0)
            status += " | " + juce::String(livePitch > 0 ? "+" : "") + juce::String(livePitch) + "st";

        const auto font = juce::Font(juce::FontOptions(11.5f).withStyle("Bold"));
        const float pillW = juce::GlyphArrangement::getStringWidth(font, status) + 10.0f;
        auto pill = juce::Rectangle<float>(area.getRight() - pillW - 6.0f, area.getBottom() - 15.0f, pillW, 12.5f);
        g.setColour(SynthUi::displayBg.withAlpha(0.90f));
        g.fillRect(pill);
        g.setColour(glitchAccent(SynthUi::violet).withAlpha(0.50f));
        g.drawRect(pill, 0.8f);
        g.setColour(SynthUi::oledText);
        g.setFont(font);
        g.drawText(status, pill, juce::Justification::centred, false);
    }

    g.restoreState();
}

//==============================================================================
// FX-Sequencer editing
//==============================================================================
void LfoComponent::editGlitchAtPosition(juce::Point<float> pos, bool isInitialClick)
{
    if (activeTab != Tab::glitch || glitchGridBounds.isEmpty())
        return;

    const float stepW = glitchGridBounds.getWidth() / (float) GlitchStepEngine::numSteps;
    const int stepIdx = juce::jlimit(0, GlitchStepEngine::numSteps - 1,
                                     (int) ((pos.x - glitchGridBounds.getX()) / juce::jmax(1.0f, stepW)));

    if (isInitialClick)
    {
        // The lane under the pointer (or the nearest one) is edited for the whole drag
        draggingGlitchLane = rowLanes[0];
        float bestDist = 1.0e9f;
        for (int row = 0; row < visibleLaneRows; ++row)
        {
            const auto& r = glitchLaneRects[(size_t) row];
            const float dist = (pos.y >= r.getY() && pos.y <= r.getBottom()) ? 0.0f : std::abs(pos.y - r.getCentreY());
            if (dist < bestDist)
            {
                bestDist = dist;
                draggingGlitchLane = rowLanes[(size_t) row];
            }
        }
        selectGlitchLane(draggingGlitchLane);
    }

    auto laneRect = glitchLaneRects[0];
    for (int row = 0; row < visibleLaneRows; ++row)
        if (rowLanes[(size_t) row] == draggingGlitchLane)
            laneRect = glitchLaneRects[(size_t) row];
    const float value = juce::jlimit(0.0f, 1.0f, (laneRect.getBottom() - pos.y) / juce::jmax(8.0f, laneRect.getHeight()));

    if (isInitialClick || draggingStepIndex < 0 || draggingStepIndex == stepIdx)
    {
        applyGlitchStepValue(draggingGlitchLane, stepIdx, value);
    }
    else
    {
        const int delta = stepIdx - draggingStepIndex;
        const int dir = delta > 0 ? 1 : -1;
        const int count = std::abs(delta);
        for (int k = 1; k <= count; ++k)
            applyGlitchStepValue(draggingGlitchLane, draggingStepIndex + k * dir,
                                 juce::jmap((float) k / (float) count, lastDragValue, value));
    }

    draggingStepIndex = stepIdx;
    lastDragValue = value;
    repaint(graphArea);
}

LfoComponent::LaneHeaderHit LfoComponent::laneHeaderAt(juce::Point<float> pos) const
{
    const auto actionAt = [pos](auto lock, auto label, auto solo, auto bypass, auto random, auto remove)
    {
        if (lock.contains(pos))   return LaneAction::lock;
        if (label.contains(pos))  return LaneAction::select;
        if (solo.contains(pos))   return LaneAction::solo;
        if (bypass.contains(pos)) return LaneAction::bypass;
        if (random.contains(pos)) return LaneAction::randomize;
        if (remove.contains(pos)) return LaneAction::remove;
        return LaneAction::none;
    };
    auto action = actionAt(glitchTuneLockRect, glitchTuneLabelRect, glitchTuneSoloRect,
                           glitchTuneBypassRect, glitchTuneRandomRect, glitchTuneRemoveRect);
    if (action != LaneAction::none)
        return { action, tuneLane, -1 };

    for (int row = 0; row < visibleLaneRows; ++row)
    {
        const auto i = (size_t) row;
        if (glitchLaneUpRects[i].contains(pos))
            return { LaneAction::moveUp, rowLanes[i], row };
        if (glitchLaneDownRects[i].contains(pos))
            return { LaneAction::moveDown, rowLanes[i], row };
        action = actionAt(glitchLaneLockRects[i], glitchLaneLabelRects[i], glitchLaneSoloRects[i],
                          glitchLaneBypassRects[i], glitchLaneRandomRects[i], glitchLaneRemoveRects[i]);
        if (action != LaneAction::none)
            return { action, rowLanes[i], row };
    }
    return { LaneAction::none, -1, -1 };
}

void LfoComponent::glitchMouseDown(const juce::MouseEvent& event)
{
    auto& apvts = processor.apvts;
    const auto pos = event.position;
    glitchDrag = GlitchDrag::none;

    if (glitchLoopLockRect.contains(pos))
    {
        toggleLockBit(GlitchStepEngine::loopLockBit);
        return;
    }
    const auto [action, lane, visibleRow] = laneHeaderAt(pos);
    switch (action)
    {
        case LaneAction::moveUp:
            moveGlitchRow(visibleRow, -1);
            return;
        case LaneAction::moveDown:
            moveGlitchRow(visibleRow, 1);
            return;
        case LaneAction::lock:
            toggleLaneLock(lane);
            return;
        case LaneAction::solo:
            toggleLaneSolo(lane);
            syncUserFxInspectorButtons();
            return;
        case LaneAction::bypass:
        {
            const auto id = "GLITCH_BYPASS_" + juce::String(lane);
            setParam(apvts, id, rawParam(apvts, id) >= 0.5f ? 0.0f : 1.0f);
            syncUserFxInspectorButtons();
            repaint(graphArea);
            return;
        }
        case LaneAction::select:
            selectGlitchLane(lane);
            if (event.mods.isPopupMenu())
                showEffectSwitcherMenu(lane, nullptr);
            return;
        case LaneAction::randomize:
            GlitchStepEngine::randomizeLane(apvts, lane, glitchRng, processor.getFxSeqLocks());
            selectGlitchLane(lane);
            repaint(graphArea);
            return;
        case LaneAction::remove:
            removeGlitchLane(lane);
            return;
        case LaneAction::none:
            break;
    }

    if (pos.x < glitchGridBounds.getX())
        return;

    const float stepW = glitchGridBounds.getWidth() / (float) GlitchStepEngine::numSteps;
    const float stepPos = (pos.x - glitchGridBounds.getX()) / juce::jmax(1.0f, stepW);

    if (pos.y <= glitchLoopRow.getBottom() + 1.0f)
    {
        // Loop brace: grab the nearer end within a few pixels, otherwise move the whole brace
        const auto [loopStart, loopLen] = getGlitchLoop();
        const float startX = (float) loopStart, endX = (float) (loopStart + loopLen);
        const float grab = 6.0f / juce::jmax(1.0f, stepW);
        if (std::abs(stepPos - endX) <= grab)        glitchDrag = GlitchDrag::loopEnd;
        else if (std::abs(stepPos - startX) <= grab) glitchDrag = GlitchDrag::loopStart;
        else if (stepPos > startX && stepPos < endX) { glitchDrag = GlitchDrag::loopMove; loopDragOffset = stepPos - startX; }
        else glitchDrag = stepPos < startX ? GlitchDrag::loopStart : GlitchDrag::loopEnd;
        glitchMouseDrag(event);
        return;
    }

    if (! glitchHeaderRow.isEmpty() && pos.y <= glitchHeaderRow.getBottom() + 1.0f)
    {
        // TUNE: drag the number itself up or down
        glitchDrag = GlitchDrag::tune;
        selectGlitchLane(tuneLane);
        tuneDragStep = juce::jlimit(0, GlitchStepEngine::numSteps - 1, (int) stepPos);
        tuneDragStartY = pos.y;
        tuneDragStartValue = rawParam(apvts, "GLITCH_TUNE_STEP_" + juce::String(tuneDragStep));
        repaint(graphArea);
        return;
    }

    glitchDrag = GlitchDrag::lane;
    editGlitchAtPosition(pos, true);
}

void LfoComponent::glitchMouseDrag(const juce::MouseEvent& event)
{
    auto& apvts = processor.apvts;
    const auto pos = event.position;
    const float stepW = glitchGridBounds.getWidth() / (float) GlitchStepEngine::numSteps;
    const float stepPos = (pos.x - glitchGridBounds.getX()) / juce::jmax(1.0f, stepW);
    const auto [loopStart, loopLen] = getGlitchLoop();

    switch (glitchDrag)
    {
        case GlitchDrag::lane:
            editGlitchAtPosition(pos, false);
            break;

        case GlitchDrag::tune:
            // 5 px per semitone
            setParam(apvts, "GLITCH_TUNE_STEP_" + juce::String(tuneDragStep),
                     juce::jlimit(-48.0f, 48.0f, std::round(tuneDragStartValue + (tuneDragStartY - pos.y) / 4.0f)));
            break;

        case GlitchDrag::loopStart:
        {
            const int end = loopStart + loopLen;
            setParam(apvts, "GLITCH_LOOP_START", (float) juce::jlimit(0, end - 1, juce::roundToInt(stepPos)));
            setParam(apvts, "GLITCH_LOOP_END", (float) end);
            break;
        }
        case GlitchDrag::loopEnd:
            setParam(apvts, "GLITCH_LOOP_START", (float) loopStart);
            setParam(apvts, "GLITCH_LOOP_END", (float) juce::jlimit(loopStart + 1, GlitchStepEngine::numSteps, juce::roundToInt(stepPos)));
            break;

        case GlitchDrag::loopMove:
        {
            const int start = juce::jlimit(0, GlitchStepEngine::numSteps - loopLen, juce::roundToInt(stepPos - loopDragOffset));
            setParam(apvts, "GLITCH_LOOP_START", (float) start);
            setParam(apvts, "GLITCH_LOOP_END", (float) (start + loopLen));
            break;
        }
        case GlitchDrag::gateEditor:   // handled by gateEditorMouse()
        case GlitchDrag::none: break;
    }
    repaint(graphArea);
}

//==============================================================================
// FX-Sequencer patterns: all step lanes plus the loop brace, saved on their own
//==============================================================================
void LfoComponent::refreshPatternList()
{
    glitchPatterns.clear();
    const auto presetNames = GlitchStepEngine::getPresetNames();
    for (int i = 0; i < presetNames.size(); ++i)
        glitchPatterns.push_back({ presetNames[i], i, {} });

    auto files = patternDirectory().findChildFiles(juce::File::findFiles, false, "*.fxpattern");
    files.sort();
    for (const auto& file : files)
        glitchPatterns.push_back({ file.getFileNameWithoutExtension(), -1, file });

    glitchUi.patternBox.clear(juce::dontSendNotification);
    for (int i = 0; i < (int) glitchPatterns.size(); ++i)
        glitchUi.patternBox.addItem((glitchPatterns[(size_t) i].factoryPreset < 0 ? "* " : "") + glitchPatterns[(size_t) i].name, i + 1);
}

void LfoComponent::applyPattern(int index)
{
    if (! juce::isPositiveAndBelow(index, (int) glitchPatterns.size()))
        return;

    auto& apvts = processor.apvts;
    const auto& pattern = glitchPatterns[(size_t) index];
    const auto locks = processor.getFxSeqLocks();
    // Locked rows and a locked loop length stay as they are
    const auto writeLane = [&apvts, locks](int lane, const std::array<float, GlitchStepEngine::numSteps>& values)
    {
        if ((locks & GlitchStepEngine::laneLockBit(lane)) != 0)
            return;
        const auto prefix = juce::String(GlitchStepEngine::getLaneInfo(lane).paramPrefix);
        for (int step = 0; step < GlitchStepEngine::numSteps; ++step)
            setParam(apvts, prefix + juce::String(step), values[(size_t) step]);
    };
    const auto writeLoop = [&apvts, locks](int start, int end)
    {
        if ((locks & GlitchStepEngine::loopLockBit) != 0)
            return;
        setParam(apvts, "GLITCH_LOOP_START", (float) start);
        setParam(apvts, "GLITCH_LOOP_END", (float) end);
    };

    // The stereo L/R gate pattern belongs to the pattern too: its grid, length and L/R steps
    const auto writeTranceGate = [&](int grid, int steps,
                                     const std::array<float, GlitchStepEngine::numSteps>& valuesL,
                                     const std::array<float, GlitchStepEngine::numSteps>& valuesR)
    {
        if (GlitchStepEngine::isParamLocked("GLITCH_GATE_GRID", locks))
            return;
        setParam(apvts, "GLITCH_GATE_GRID", (float) grid);
        setParam(apvts, "GLITCH_GATE_STEPS", (float) (juce::jlimit(1, GlitchStepEngine::numSteps, steps) - 1));
        for (int step = 0; step < GlitchStepEngine::numSteps; ++step)
        {
            setParam(apvts, "GLITCH_TGATE_STEP_" + juce::String(step), valuesL[(size_t) step]);
            setParam(apvts, "GLITCH_TGATE_STEP_R_" + juce::String(step), valuesR[(size_t) step]);
        }
    };

    if (pattern.factoryPreset >= 0)
    {
        // Factory patterns are the step lanes (and user FX rows) of the section presets, without their knob settings
        const auto p = GlitchStepEngine::getPreset(pattern.factoryPreset);
        writeLane(0, p.steps);     writeLane(1, p.chopSteps);   writeLane(2, p.filtSteps);
        writeLane(3, p.revSteps);  writeLane(4, p.timeSteps);   writeLane(5, p.tuneSteps);
        writeLane(6, p.accentSteps); writeLane(7, p.bendSteps); writeLane(8, p.holdSteps);
        writeLane(echoLane, p.echoSteps);
        for (int lane = 0; lane < GlitchStepEngine::numAllLanes; ++lane)
            if ((locks & GlitchStepEngine::laneLockBit(lane)) == 0)
                setParam(apvts, "GLITCH_BYPASS_" + juce::String(lane), 0.0f);
        for (int r = 0; r < GlitchStepEngine::numUserRows; ++r)
        {
            const int uLane = GlitchStepEngine::firstUserLane + r;
            if ((locks & GlitchStepEngine::laneLockBit(uLane)) != 0)
                continue;
            setParam(apvts, GlitchStepEngine::getUserRowTypeId(r), (float) p.userRowType[(size_t) r]);
            writeLane(uLane, p.userRowSteps[(size_t) r]);
        }
        writeLoop(p.loopStart, p.loopStart + p.loopLen);
        writeTranceGate(p.gateGrid, p.gateSteps, p.tranceSteps, p.tranceStepsR);
        computeGlitchLaneRects();
        updateFxRowButton();
        refreshUserFxPageButtons();
        resized();
    }
    else if (const auto xml = juce::parseXML(pattern.file); xml != nullptr && xml->hasTagName("FxPattern"))
    {
        // Patterns saved before the ECHO lane existed carry no echo sends
        writeLane(echoLane, {});
        for (const auto* laneXml : xml->getChildWithTagNameIterator("Lane"))
        {
            const int lane = laneXml->getIntAttribute("index", -1);
            if (! juce::isPositiveAndBelow(lane, GlitchStepEngine::numAllLanes))
                continue;
            const auto tokens = juce::StringArray::fromTokens(laneXml->getStringAttribute("values"), " ", {});
            const auto& info = GlitchStepEngine::getLaneInfo(lane);
            std::array<float, GlitchStepEngine::numSteps> values {};
            for (int step = 0; step < GlitchStepEngine::numSteps && step < tokens.size(); ++step)
                values[(size_t) step] = juce::jlimit(info.minValue, info.maxValue, tokens[step].getFloatValue());
            writeLane(lane, values);
        }
        const int start = juce::jlimit(0, GlitchStepEngine::numSteps - 1, xml->getIntAttribute("loopStart", 0));
        const int end = juce::jlimit(start + 1, GlitchStepEngine::numSteps, xml->getIntAttribute("loopEnd", GlitchStepEngine::numSteps));
        writeLoop(start, end);

        // Patterns saved before stereo L/R gate existed copy L steps to R
        std::array<float, GlitchStepEngine::numSteps> tranceL, tranceR;
        tranceL.fill(1.0f);
        const auto tokens = juce::StringArray::fromTokens(xml->getStringAttribute("tranceGate"), " ", {});
        for (int step = 0; step < GlitchStepEngine::numSteps && step < tokens.size(); ++step)
            tranceL[(size_t) step] = juce::jlimit(0.0f, 1.0f, tokens[step].getFloatValue());
        tranceR = tranceL;
        if (xml->hasAttribute("tranceGateR"))
        {
            const auto tokensR = juce::StringArray::fromTokens(xml->getStringAttribute("tranceGateR"), " ", {});
            for (int step = 0; step < GlitchStepEngine::numSteps && step < tokensR.size(); ++step)
                tranceR[(size_t) step] = juce::jlimit(0.0f, 1.0f, tokensR[step].getFloatValue());
        }
        writeTranceGate(juce::jlimit(0, 6, xml->getIntAttribute("tranceGrid", 0)),
                        xml->getIntAttribute("tranceSteps", GlitchStepEngine::numSteps), tranceL, tranceR);
    }
    updateVisibility();
    repaint();
}

void LfoComponent::writePattern(const juce::String& name)
{
    const auto legalName = juce::File::createLegalFileName(name.trim());
    if (legalName.isEmpty())
        return;

    auto& apvts = processor.apvts;
    juce::XmlElement xml("FxPattern");
    xml.setAttribute("name", legalName);
    const auto [loopStart, loopLen] = getGlitchLoop();
    xml.setAttribute("loopStart", loopStart);
    xml.setAttribute("loopEnd", loopStart + loopLen);
    {
        juce::StringArray tranceL, tranceR;
        for (int step = 0; step < GlitchStepEngine::numSteps; ++step)
        {
            tranceL.add(juce::String(rawParam(apvts, "GLITCH_TGATE_STEP_" + juce::String(step), 1.0f), 3));
            tranceR.add(juce::String(rawParam(apvts, "GLITCH_TGATE_STEP_R_" + juce::String(step), 1.0f), 3));
        }
        xml.setAttribute("tranceGrid", (int) rawParam(apvts, "GLITCH_GATE_GRID"));
        xml.setAttribute("tranceSteps", (int) rawParam(apvts, "GLITCH_GATE_STEPS", 15.0f) + 1);
        xml.setAttribute("tranceGate", tranceL.joinIntoString(" "));
        xml.setAttribute("tranceGateR", tranceR.joinIntoString(" "));
    }
    for (int lane = 0; lane < GlitchStepEngine::numAllLanes; ++lane)
    {
        // Effect rows are saved with their steps while they have an effect
        if (GlitchStepEngine::isUserLane(lane) && userRowType(lane - GlitchStepEngine::firstUserLane) == 0)
            continue;
        juce::StringArray values;
        const auto prefix = juce::String(GlitchStepEngine::getLaneInfo(lane).paramPrefix);
        for (int step = 0; step < GlitchStepEngine::numSteps; ++step)
            values.add(juce::String(rawParam(apvts, prefix + juce::String(step)), 3));
        auto* laneXml = xml.createNewChildElement("Lane");
        laneXml->setAttribute("index", lane);
        laneXml->setAttribute("values", values.joinIntoString(" "));
    }

    const auto directory = patternDirectory();
    if (! directory.createDirectory().wasOk() || ! xml.writeTo(directory.getChildFile(legalName + ".fxpattern")))
    {
        juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon, "Save FX-Seq Pattern",
                                               "The pattern could not be written to " + directory.getFullPathName());
        return;
    }

    refreshPatternList();
    for (int i = 0; i < (int) glitchPatterns.size(); ++i)
        if (glitchPatterns[(size_t) i].factoryPreset < 0 && glitchPatterns[(size_t) i].name == legalName)
            glitchUi.patternBox.setSelectedId(i + 1, juce::dontSendNotification);
}

void LfoComponent::showSavePatternDialog()
{
    auto* window = new juce::AlertWindow("Save FX-Seq Pattern", "Saves the step lanes and the loop length as a pattern.",
                                         juce::MessageBoxIconType::NoIcon, this);
    window->addTextEditor("name", "My Pattern", "Name:");
    window->addButton("Save", 1, juce::KeyPress(juce::KeyPress::returnKey));
    window->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    window->enterModalState(true, juce::ModalCallbackFunction::create(
        [safeThis = juce::Component::SafePointer<LfoComponent>(this), window](int result)
        {
            if (result == 1 && safeThis != nullptr)
                safeThis->writePattern(window->getTextEditorContents("name"));
        }), true);
}

//==============================================================================
// ARP / SEQ presets
//==============================================================================
void LfoComponent::refreshArpPresetBox()
{
    arpUi.presetBox.clear(juce::dontSendNotification);
    if (seqMode)
    {
        // Patterns, then the written-out pieces; either one is loaded into the clip
        for (int i = 0; i < (int) ArpSeqPresets::seqPresets.size(); ++i)
            arpUi.presetBox.addItem(ArpSeqPresets::seqPresets[(size_t) i].name, i + 1);
        arpUi.presetBox.addSectionHeading("Pieces");
        const auto& pieces = SeqScores::all();
        for (int i = 0; i < (int) pieces.size(); ++i)
            arpUi.presetBox.addItem("PCE  " + pieces[(size_t) i].name, (int) ArpSeqPresets::seqPresets.size() + i + 1);
        arpUi.presetBox.setTextWhenNothingSelected("SEQ Pattern");
    }
    else
    {
        for (int i = 0; i < (int) ArpSeqPresets::arpPresets.size(); ++i)
            arpUi.presetBox.addItem(ArpSeqPresets::arpPresets[(size_t) i].name, i + 1);
        arpUi.presetBox.setTextWhenNothingSelected("ARP Preset");
    }
}

void LfoComponent::applyArpSeqPreset(int index)
{
    auto& apvts = processor.apvts;
    if (seqMode)
    {
        const int patterns = (int) ArpSeqPresets::seqPresets.size();
        if (juce::isPositiveAndBelow(index, patterns))
        {
            // A pattern sets the sequencer only: its notes become the clip, its note value and gate the sequencer's
            const auto& pattern = ArpSeqPresets::seqPresets[(size_t) index];
            setParam(apvts, "ARPSEQ_SYNC", 1.0f);
            setParam(apvts, "ARPSEQ_DIVISION", (float) pattern.division + 1.0f);
            setParam(apvts, "ARPSEQ_GATE", pattern.gate);
            processor.editSeqClip(SeqClip::fromSeqPreset(pattern));
        }
        else if (juce::isPositiveAndBelow(index - patterns, (int) SeqScores::all().size()))
        {
            // A piece plays in sixteenths: its quarter notes become four steps each
            const float sixteenth = 6.0f;   // "1/16" in the sequencer's division menu ("As ARP" first)
            setParam(apvts, "ARPSEQ_SYNC", 1.0f);
            setParam(apvts, "ARPSEQ_DIVISION", sixteenth);
            setParam(apvts, "ARPSEQ_SWING", 0.0f);
            processor.editSeqClip(SeqClip::fromScore(SeqScores::all()[(size_t) (index - patterns)],
                                                     SkiftAudioProcessor::getSeqDivisionQuarters((int) sixteenth, 5)));
        }
        else
        {
            return;
        }
    }
    else
    {
        if (! juce::isPositiveAndBelow(index, (int) ArpSeqPresets::arpPresets.size()))
            return;
        const auto& preset = ArpSeqPresets::arpPresets[(size_t) index];
        // An ARP preset sets the arpeggiator only. A sequencer on "As ARP" keeps the note value it had.
        const bool seqOn = rawParam(apvts, "ARPSEQ_ON") >= 0.5f;
        if (seqOn && rawParam(apvts, "ARPSEQ_DIVISION") < 0.5f)
            setParam(apvts, "ARPSEQ_DIVISION", rawParam(apvts, "ARP_DIVISION", 5.0f) + 1.0f);
        setParam(apvts, "ARP_PATTERN", (float) preset.pattern);
        setParam(apvts, "ARP_PROGRESSION", (float) preset.progression);
        setParam(apvts, "ARP_RESTART", (float) preset.restart);
        setParam(apvts, "ARP_OCTAVES", (float) preset.octaves);
        setParam(apvts, "ARP_SYNC", 1.0f);
        setParam(apvts, "ARP_DIVISION", (float) preset.division);
        setParam(apvts, "ARP_GATE", preset.gate);
        setParam(apvts, "ARP_SWING", preset.swing);
    }
    updateReadouts();
    repaint(graphArea);
}

//==============================================================================
// FX-Sequencer RHYTHM menu: templates & operations targeting the currently selected lane
//==============================================================================
void LfoComponent::showRhythmMenu()
{
    const int targetLane = juce::isPositiveAndBelow(selectedGlitchLane, GlitchStepEngine::numAllLanes)
        ? selectedGlitchLane : 0;
    glitchUi.rhythmLane = targetLane;

    juce::String laneTitle;
    if (GlitchStepEngine::isUserLane(targetLane))
    {
        const int row = targetLane - GlitchStepEngine::firstUserLane;
        const auto typeNames = GlitchStepEngine::getUserRowTypeNames();
        const int type = userRowType(row);
        laneTitle = "FX ROW " + juce::String(row + 1) + " ("
                  + typeNames[juce::jlimit(0, typeNames.size() - 1, type)] + ")";
    }
    else
    {
        laneTitle = juce::String(GlitchStepEngine::getLaneInfo(targetLane).name) + " lane";
    }

    const auto names = GlitchStepEngine::getRhythmNames();
    const auto submenu = [&names](int baseId)
    {
        juce::PopupMenu menu;
        for (int i = 0; i < names.size(); ++i)
            menu.addItem(baseId + i, names[i]);
        return menu;
    };

    juce::PopupMenu menu;
    menu.addSectionHeader("RHYTHM // " + laneTitle.toUpperCase());
    menu.addSubMenu("Set rhythm", submenu(1000));
    menu.addSubMenu("Combine: add hits from...", submenu(2000));
    menu.addSubMenu("Combine: keep only hits shared with...", submenu(3000));
    menu.addSubMenu("Combine: flip where it hits...", submenu(4000));
    menu.addSeparator();
    menu.addItem(1, "Rotate one step left");
    menu.addItem(2, "Rotate one step right");
    menu.addItem(3, "Invert (hits become rests)");
    menu.addItem(4, "More rests (drop a quarter of the hits)");
    menu.addItem(5, "Rest on every fourth step");
    menu.addItem(6, "Fill every step");
    menu.addItem(7, "Clear lane");

    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&glitchUi.rndSeqBtn),
        [safeThis = juce::Component::SafePointer<LfoComponent>(this), targetLane](int result)
        {
            if (safeThis == nullptr || result == 0)
                return;
            safeThis->glitchUi.rhythmLane = targetLane;
            safeThis->applyRhythmOperation(result);
        });
}

void LfoComponent::applyRhythmOperation(int menuId)
{
    auto& apvts = processor.apvts;
    constexpr int numSteps = GlitchStepEngine::numSteps;
    const int targetLane = juce::isPositiveAndBelow(glitchUi.rhythmLane, GlitchStepEngine::numAllLanes)
        ? glitchUi.rhythmLane : 0;
    const auto& laneInfo = GlitchStepEngine::getLaneInfo(targetLane);
    const juce::String prefix(laneInfo.paramPrefix);
    const bool timeLane = prefix == "GLITCH_TIME_STEP_";
    const bool switchLane = prefix == "GLITCH_HOLD_STEP_";
    const bool tuneTarget = targetLane == tuneLane;
    const bool bipolarLane = laneInfo.minValue < 0.0f;
    std::array<float, numSteps> levels {};
    for (int i = 0; i < numSteps; ++i)
        levels[(size_t) i] = rawParam(apvts, prefix + juce::String(i));

    const float hitThreshold = tuneTarget ? 0.5f : (switchLane ? 0.5f : (timeLane ? 0.25f : (bipolarLane ? 0.05f : 0.02f)));
    const auto isHit = [hitThreshold, bipolarLane](float level)
    {
        return (bipolarLane ? std::abs(level) : level) >= hitThreshold;
    };
    // A new hit keeps the level drawn there before, or gets a musical beat-accented default.
    const auto hitLevel = [&isHit, timeLane, switchLane, tuneTarget, bipolarLane, &laneInfo](float previous, int step)
    {
        if (isHit(previous)) return previous;
        if (tuneTarget)      return (step & 3) == 0 ? 7.0f : ((step & 1) == 0 ? 3.0f : 12.0f);
        if (bipolarLane)     return (step & 3) == 0 ? 0.75f : -0.50f;
        if (switchLane)      return laneInfo.maxValue;
        if (timeLane)        return (step & 3) == 0 ? 0.60f : 0.30f;
        return laneInfo.maxValue * ((step & 3) == 0 ? 0.95f : 0.70f);
    };
    auto result = levels;

    if (menuId >= 1000)
    {
        const auto rhythm = GlitchStepEngine::getRhythm(menuId % 1000);
        const int operation = menuId / 1000;
        for (int i = 0; i < numSteps; ++i)
        {
            const bool current = isHit(levels[(size_t) i]);
            const bool other = rhythm[(size_t) i];
            const bool hit = operation == 1 ? other
                           : operation == 2 ? (current || other)
                           : operation == 3 ? (current && other)
                                            : (current != other);
            result[(size_t) i] = hit ? hitLevel(levels[(size_t) i], i) : 0.0f;
        }
    }
    else
    {
        for (int i = 0; i < numSteps; ++i)
        {
            const float level = levels[(size_t) i];
            switch (menuId)
            {
                case 1:  result[(size_t) i] = levels[(size_t) ((i + 1) % numSteps)]; break;
                case 2:  result[(size_t) i] = levels[(size_t) ((i + numSteps - 1) % numSteps)]; break;
                case 3:  result[(size_t) i] = isHit(level) ? 0.0f : hitLevel(0.0f, i); break;
                case 4:  result[(size_t) i] = (isHit(level) && (i & 3) != 0 && glitchRng.nextFloat() < 0.25f) ? 0.0f : level; break;
                case 5:  result[(size_t) i] = (i & 3) == 3 ? 0.0f : level; break;
                case 6:  result[(size_t) i] = hitLevel(level, i); break;
                case 7:  result[(size_t) i] = 0.0f; break;
                default: break;
            }
        }
    }

    for (int i = 0; i < numSteps; ++i)
        setParam(apvts, prefix + juce::String(i), result[(size_t) i]);
    repaint(graphArea);
}

//==============================================================================
// ARP / SEQ tab: macro automation keyframes
//==============================================================================
juce::Rectangle<float> LfoComponent::keyLaneBounds() const
{
    // The keyframes run across the SEQ clip in the piano roll (MOD shows all of it), so a keyframe's place
    // lines up with the notes under it; over the ARP display they span its width
    if (seqMode && pianoRoll != nullptr && pianoRoll->isVisible())
        return pianoRoll->clipArea().translated((float) pianoRoll->getX(), (float) pianoRoll->getY());
    return arpSeqRect.reduced(6.0f, 4.0f).withTrimmedLeft(22.0f).withTrimmedTop(11.0f);
}

void LfoComponent::paintKeyframeLane(juce::Graphics& g, juce::Rectangle<float> area)
{
    // Drawn over the notes: faint curves while the keyframes play (whenever there are any), the full editor
    // while MOD is on
    const auto keys = processor.readKeyframes();
    const bool automationOn = std::any_of(keys.begin(), keys.end(), [](const MacroAutomation::Keyframe& key) { return key.on; });
    const bool editing = arpUi.modBtn.getToggleState();
    if (! automationOn && ! editing)
        return;

    g.saveState();
    g.reduceClipRegion(area.reduced(1.0f).toNearestInt());

    const auto lane = keyLaneBounds();
    const float alpha = editing ? 1.0f : 0.50f;
    // While mapping, the chosen macro stands out and the others step back
    const auto macroAlpha = [&](int macro) { return editing && macro != lastKeyMacro ? alpha * 0.40f : alpha; };
    if (editing)
    {
        g.setColour(SynthUi::displayBg.withAlpha(0.62f));
        g.fillRoundedRectangle(area.reduced(1.5f), 4.0f);
        g.setColour(SynthUi::violet.withAlpha(0.60f));
        g.drawRoundedRectangle(area.reduced(0.5f), 5.0f, 1.0f);
    }
    const auto pointFor = [&lane](float position, float value)
    {
        return juce::Point<float>(lane.getX() + position * lane.getWidth(),
                                  juce::jmap(value, 0.0f, 1.0f, lane.getBottom(), lane.getY()));
    };

    macroChipRects.fill({});
    if (editing)
    {
        // The bar on top: which macro a click places, M1 to M4, then how to edit
        auto bar = area.reduced(6.0f, 3.0f).withHeight(14.0f);
        g.setFont(juce::Font(juce::FontOptions(10.5f).withStyle("Bold")));
        for (int macro = 0; macro < MacroAutomation::numMacros; ++macro)
        {
            auto chip = bar.removeFromLeft(28.0f);
            bar.removeFromLeft(3.0f);
            macroChipRects[(size_t) macro] = chip;
            const bool chosen = macro == lastKeyMacro;
            g.setColour(macroColour(macro).withAlpha(chosen ? 0.85f : 0.18f));
            g.fillRoundedRectangle(chip, 3.0f);
            g.setColour(chosen ? SynthUi::displayBg : macroColour(macro).brighter(0.3f));
            g.drawText("M" + juce::String(macro + 1), chip, juce::Justification::centred, false);
            // The value its keyframes give the macro now, as a bar along the chip's foot
            if (const float live = processor.getMacroAutomationValue(macro); live >= 0.0f)
            {
                const auto foot = chip.removeFromBottom(2.0f).reduced(2.0f, 0.0f);
                g.setColour(juce::Colours::black.withAlpha(0.55f));
                g.fillRect(foot);
                g.setColour(chosen ? SynthUi::displayBg : macroColour(macro).brighter(0.3f));
                g.fillRect(foot.withWidth(foot.getWidth() * live));
            }
        }
        bar.removeFromLeft(6.0f);
        g.setColour(SynthUi::oledText);
        g.drawText("CLICK = PLACE   DRAG = MOVE   RIGHT / DOUBLE-CLICK = REMOVE   CMD-CLICK = MACRO / FADE",
                   bar, juce::Justification::centredLeft, false);

        for (int i = 0; i <= 16; ++i)
        {
            g.setColour(SynthUi::oledGrid.withAlpha(i % 4 == 0 ? 0.40f : 0.16f));
            g.drawVerticalLine(juce::roundToInt(lane.getX() + (float) i / 16.0f * lane.getWidth()), lane.getY(), lane.getBottom());
        }
    }

    // One curve per macro, drawn with the same function the audio side evaluates
    for (int macro = 0; macro < MacroAutomation::numMacros; ++macro)
    {
        if (MacroAutomation::evaluate(keys, macro, 0.0f) < 0.0f)
            continue;
        juce::Path curve;
        constexpr int points = 128;
        for (int p = 0; p <= points; ++p)
        {
            const float phase = (float) p / (float) points;
            const auto pt = pointFor(phase, MacroAutomation::evaluate(keys, macro, juce::jmin(phase, 0.9999f)));
            if (p == 0) curve.startNewSubPath(pt);
            else        curve.lineTo(pt);
        }
        g.setColour(macroColour(macro).withAlpha(0.85f * macroAlpha(macro)));
        g.strokePath(curve, juce::PathStrokeType(editing && macro == lastKeyMacro ? 2.0f : 1.4f));

        const float live = processor.getMacroAutomationValue(macro);
        if (automationOn && live >= 0.0f)
        {
            const auto pt = pointFor(processor.getAutomationPhase(), live);
            g.setColour(SynthUi::oledActiveText);
            g.fillEllipse(pt.x - 2.5f, pt.y - 2.5f, 5.0f, 5.0f);
        }
    }

    for (int k = 0; k < MacroAutomation::numKeyframes; ++k)
    {
        const auto& key = keys[(size_t) k];
        if (! key.on)
            continue;
        const auto pt = pointFor(key.position, key.value);
        if (! editing)
        {
            // Outside the editor a keyframe is just a small dot on its curve
            g.setColour(macroColour(key.macro).withAlpha(alpha));
            g.fillEllipse(pt.x - 2.0f, pt.y - 2.0f, 4.0f, 4.0f);
            continue;
        }
        const float r = k == keyDragIndex ? 6.0f : 4.5f;
        juce::Path diamond;
        diamond.addQuadrilateral(pt.x, pt.y - r, pt.x + r, pt.y, pt.x, pt.y + r, pt.x - r, pt.y);
        g.setColour(SynthUi::displayBg);
        g.fillPath(diamond);
        g.setColour(macroColour(key.macro).brighter(0.2f).withAlpha(macroAlpha(key.macro)));
        g.strokePath(diamond, juce::PathStrokeType(1.4f));
        g.setFont(juce::FontOptions(10.5f).withStyle("Bold"));
        g.drawText("M" + juce::String(key.macro + 1), juce::Rectangle<float>(pt.x + r + 1.0f, pt.y - 10.0f, 18.0f, 9.0f),
                   juce::Justification::centredLeft, false);
    }

    if (automationOn)
    {
        g.setColour(SynthUi::accent.withAlpha(0.55f));
        g.drawVerticalLine(juce::roundToInt(lane.getX() + processor.getAutomationPhase() * lane.getWidth()), lane.getY(), lane.getBottom());
    }

    g.restoreState();
}

int LfoComponent::keyframeAt(juce::Point<float> pos) const
{
    const auto lane = keyLaneBounds();
    const auto keys = processor.readKeyframes();
    int best = -1;
    float bestDistance = keyHitRadius;
    for (int k = 0; k < MacroAutomation::numKeyframes; ++k)
    {
        if (! keys[(size_t) k].on)
            continue;
        const juce::Point<float> pt(lane.getX() + keys[(size_t) k].position * lane.getWidth(),
                                    juce::jmap(keys[(size_t) k].value, 0.0f, 1.0f, lane.getBottom(), lane.getY()));
        const float distance = pt.getDistanceFrom(pos);
        if (distance <= bestDistance)
        {
            bestDistance = distance;
            best = k;
        }
    }
    return best;
}

void LfoComponent::moveKeyframe(int index, juce::Point<float> pos)
{
    const auto lane = keyLaneBounds();
    auto& apvts = processor.apvts;
    // Positions snap to 32nds of the cycle so keyframes land on (half) steps
    const float position = std::round(juce::jlimit(0.0f, 1.0f, (pos.x - lane.getX()) / lane.getWidth()) * 32.0f) / 32.0f;
    const float value = juce::jlimit(0.0f, 1.0f, (lane.getBottom() - pos.y) / lane.getHeight());
    setParam(apvts, MacroAutomation::paramId(index, "POS"), juce::jmin(position, 0.999f));
    setParam(apvts, MacroAutomation::paramId(index, "VALUE"), value);
    repaint(graphArea);
}

void LfoComponent::keyframeMouseDown(const juce::MouseEvent& event)
{
    auto& apvts = processor.apvts;
    keyDragIndex = -1;

    // The bar on top chooses the macro the next clicks place; a right-click offers to remove its keyframes
    for (int macro = 0; macro < MacroAutomation::numMacros; ++macro)
        if (macroChipRects[(size_t) macro].contains(event.position))
        {
            if (event.mods.isPopupMenu())
            {
                offerToClearKeyframes(macro, event);
                return;
            }
            lastKeyMacro = macro;
            repaint(graphArea);
            return;
        }

    const int hit = keyframeAt(event.position);
    // A right-click or a double-click on a keyframe removes it
    if (hit >= 0 && (event.mods.isPopupMenu() || event.getNumberOfClicks() >= 2))
    {
        setParam(apvts, MacroAutomation::paramId(hit, "ON"), 0.0f);
        repaint(graphArea);
        return;
    }
    if (event.mods.isPopupMenu())
        return;
    // Cmd-click (Ctrl on Windows) on a keyframe: its macro and its fade
    if (hit >= 0 && event.mods.isCommandDown())
    {

        const auto keys = processor.readKeyframes();
        juce::PopupMenu menu;
        for (int macro = 0; macro < MacroAutomation::numMacros; ++macro)
            menu.addItem(1 + macro, "Link to Macro " + juce::String(macro + 1), true, keys[(size_t) hit].macro == macro);
        menu.addSeparator();
        const auto modes = MacroAutomation::modeNames();
        for (int mode = 0; mode < modes.size(); ++mode)
            menu.addItem(10 + mode, "Fade to next: " + modes[mode], true, keys[(size_t) hit].mode == mode);
        menu.addSeparator();
        menu.addItem(100, "Delete keyframe");

        menu.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea({ event.getScreenX(), event.getScreenY(), 1, 1 }),
            [safeThis = juce::Component::SafePointer<LfoComponent>(this), hit](int result)
            {
                if (safeThis == nullptr || result == 0)
                    return;
                auto& state = safeThis->processor.apvts;
                if (result >= 1 && result <= MacroAutomation::numMacros)
                {
                    setParam(state, MacroAutomation::paramId(hit, "MACRO"), (float) (result - 1));
                    safeThis->lastKeyMacro = result - 1;
                }
                else if (result >= 10 && result < 10 + MacroAutomation::numModes)
                    setParam(state, MacroAutomation::paramId(hit, "MODE"), (float) (result - 10));
                else if (result == 100)
                    setParam(state, MacroAutomation::paramId(hit, "ON"), 0.0f);
                safeThis->repaint(safeThis->graphArea);
            });
        return;
    }

    const auto keys = processor.readKeyframes();
    if (hit >= 0)
    {
        keyDragIndex = hit;
        lastKeyMacro = keys[(size_t) hit].macro;   // picking a keyframe up chooses its macro
        repaint(graphArea);
        return;
    }

    // Empty spot: a keyframe of the chosen macro in the first free slot, dragged from here
    for (int k = 0; k < MacroAutomation::numKeyframes; ++k)
    {
        if (keys[(size_t) k].on)
            continue;
        setParam(apvts, MacroAutomation::paramId(k, "MACRO"), (float) lastKeyMacro);
        setParam(apvts, MacroAutomation::paramId(k, "MODE"), (float) MacroAutomation::smooth);
        setParam(apvts, MacroAutomation::paramId(k, "ON"), 1.0f);
        setParam(apvts, "KEY_ENABLE", 1.0f);   // for older builds, which still look at it
        keyDragIndex = k;
        moveKeyframe(k, event.position);
        return;
    }
}

int LfoComponent::modBarMacro() const
{
    if (processor.getMacroAutomationValue(lastKeyMacro) >= 0.0f)
        return lastKeyMacro;
    for (int macro = 0; macro < MacroAutomation::numMacros; ++macro)
        if (processor.getMacroAutomationValue(macro) >= 0.0f)
            return macro;
    return -1;
}

juce::Rectangle<float> LfoComponent::modBarArea() const
{
    // Just under the button, as the modulator tabs show their level
    const auto button = arpUi.modBtn.getBounds().toFloat().reduced(2.0f, 0.0f);
    return { button.getX(), button.getBottom() + 0.5f, button.getWidth(), 2.5f };
}

// MOD shows the macro modulation as the modulator tabs show theirs: a bar under it, as long as the value the
// keyframes give the macro now, in that macro's colour
void LfoComponent::paintModBar(juce::Graphics& g)
{
    const int macro = modBarMacro();
    if (macro < 0)
        return;
    const auto bar = modBarArea();
    const float level = juce::jlimit(0.0f, 1.0f, processor.getMacroAutomationValue(macro));
    g.setColour(juce::Colours::black.withAlpha(0.55f));
    g.fillRect(bar);
    g.setColour(macroColour(macro).brighter(0.3f));
    g.fillRect(bar.withWidth(bar.getWidth() * level));
}

void LfoComponent::offerToClearKeyframes(int macro, const juce::MouseEvent& event)
{
    const auto keys = processor.readKeyframes();
    const bool any = std::any_of(keys.begin(), keys.end(), [macro](const MacroAutomation::Keyframe& key)
    {
        return key.on && (macro < 0 || key.macro == macro);
    });
    juce::PopupMenu menu;
    menu.addItem(1, macro < 0 ? juce::String("Remove all macro modulation (every keyframe)")
                              : "Remove the modulation of Macro " + juce::String(macro + 1) + " (its keyframes)",
                 any);
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea({ event.getScreenX(), event.getScreenY(), 1, 1 }),
        [safeThis = juce::Component::SafePointer<LfoComponent>(this), macro](int result)
        {
            if (safeThis == nullptr || result != 1)
                return;
            auto& state = safeThis->processor.apvts;
            const auto current = safeThis->processor.readKeyframes();
            for (int k = 0; k < MacroAutomation::numKeyframes; ++k)
                if (current[(size_t) k].on && (macro < 0 || current[(size_t) k].macro == macro))
                    setParam(state, MacroAutomation::paramId(k, "ON"), 0.0f);
            safeThis->repaint();
        });
}

//==============================================================================
// Drawn LFO shape
//==============================================================================
bool LfoComponent::lfoIsDrawn(int lfoIdx) const
{
    return (lfoIdx == 1 ? lfo2Ui : lfo1Ui).shapeBox.getSelectedItemIndex() == (int) LfoData::Shape::drawn;
}

LfoData::DrawnShape LfoComponent::readDrawnShape(int lfoIdx) const
{
    LfoData::DrawnShape points {};
    const juce::String prefix(lfoIdx == 1 ? "LFO2_DRAW_" : "LFO_DRAW_");
    for (int point = 0; point < LfoData::drawPoints; ++point)
        points[(size_t) point] = rawParam(processor.apvts, prefix + juce::String(point));
    return points;
}

void LfoComponent::drawLfoAt(int lfoIdx, juce::Point<float> pos, bool isDown)
{
    const auto& ui = lfoIdx == 1 ? lfo2Ui : lfo1Ui;
    const auto inner = modGraphRects[(size_t) lfoIdx].toFloat().reduced(8.0f, 8.0f);
    const bool unipolar = ui.uniBtn.getToggleState();
    const int points = LfoData::drawPoints;
    const int perColumn = juce::jmax(1, points / lfoDrawGrid[(size_t) lfoIdx]);

    // The display starts at the PHASE offset, so the point under the pen is that much further on
    const float shown = juce::jlimit(0.0f, 0.9999f, (pos.x - inner.getX()) / juce::jmax(1.0f, inner.getWidth()));
    const float phaseOff = (float) ui.phaseSlider.getValue() / 360.0f;
    const int point = (((int) ((shown + phaseOff) * (float) points) % points) / perColumn) * perColumn;

    float level = juce::jlimit(0.0f, 1.0f, (inner.getBottom() - pos.y) / juce::jmax(1.0f, inner.getHeight()));
    if (lfoDrawSnapLevel)
        level = std::round(level * 8.0f) / 8.0f;
    const float value = unipolar ? level * 2.0f - 1.0f : juce::jmap(level, -1.0f, 1.0f);

    if (isDown)
    {
        lfoDrawColumn = lfoIdx;
        lfoDrawLastPoint = point;
        lfoDrawLastValue = value;
    }

    // Fill every column between the last pen position and this one, so a fast stroke leaves no gaps
    const juce::String prefix(lfoIdx == 1 ? "LFO2_DRAW_" : "LFO_DRAW_");
    const int from = juce::jmin(lfoDrawLastPoint, point), to = juce::jmax(lfoDrawLastPoint, point);
    for (int column = from; column <= to; column += perColumn)
    {
        const float t = to > from ? (float) (column - lfoDrawLastPoint) / (float) (point - lfoDrawLastPoint) : 1.0f;
        const float columnValue = lfoDrawLastValue + (value - lfoDrawLastValue) * t;
        for (int p = column; p < juce::jmin(points, column + perColumn); ++p)
            setParam(processor.apvts, prefix + juce::String(p), columnValue);
    }
    lfoDrawLastPoint = point;
    lfoDrawLastValue = value;
    repaint(graphArea);
}

void LfoComponent::applyLfoDrawPreset(int lfoIdx, int preset)
{
    const int points = LfoData::drawPoints;
    auto current = readDrawnShape(lfoIdx);
    const juce::String prefix(lfoIdx == 1 ? "LFO2_DRAW_" : "LFO_DRAW_");
    for (int p = 0; p < points; ++p)
    {
        const float x = (float) p / (float) points;
        float value = 0.0f;
        switch (preset)
        {
            case 0:  value = 1.0f - 2.0f * (float) p / (float) (points - 1); break;                      // ramp down
            case 1:  value = 2.0f * (float) p / (float) (points - 1) - 1.0f; break;                      // ramp up
            case 2:  value = x < 0.5f ? 4.0f * x - 1.0f : 3.0f - 4.0f * x; break;                        // triangle
            case 3:  value = std::sin(juce::MathConstants<float>::twoPi * x); break;                     // sine
            case 4:  value = x < 0.5f ? 1.0f : -1.0f; break;                                             // square
            case 5:  value = 2.0f * std::exp(-6.0f * x) - 1.0f; break;                                   // pluck
            case 6:  value = (p / 4) % 2 == 0 ? 1.0f - 2.0f * (float) (p % 4) / 3.0f : -1.0f; break;     // gated decay
            case 7:  value = glitchRng.nextFloat() * 2.0f - 1.0f; break;                                 // random
            case 8:  value = 0.0f; break;                                                                // flat
            case 9:  value = (current[(size_t) ((p + points - 1) % points)] + 2.0f * current[(size_t) p]
                              + current[(size_t) ((p + 1) % points)]) * 0.25f; break;                    // smooth what is there
            case 10: value = -current[(size_t) p]; break;                                                // flip
            case 11: value = current[(size_t) (points - 1 - p)]; break;                                  // reverse
            default: value = current[(size_t) p]; break;
        }
        setParam(processor.apvts, prefix + juce::String(p), juce::jlimit(-1.0f, 1.0f, value));
    }
    repaint(graphArea);
}

void LfoComponent::showLfoDrawMenu(int lfoIdx, const juce::MouseEvent& event)
{
    juce::PopupMenu grid;
    for (int columns : { 4, 8, 16, 32 })
        grid.addItem(100 + columns, juce::String(columns) + " columns", true, lfoDrawGrid[(size_t) lfoIdx] == columns);
    grid.addSeparator();
    grid.addItem(99, "Snap level to eighths", true, lfoDrawSnapLevel);

    juce::PopupMenu menu;
    menu.addSubMenu("Grid", grid);
    menu.addSeparator();
    static const std::array<const char*, 9> presets { "Ramp Down", "Ramp Up", "Triangle", "Sine", "Square", "Pluck", "Gated Decay", "Random", "Flat" };
    for (int i = 0; i < (int) presets.size(); ++i)
        menu.addItem(1 + i, presets[(size_t) i]);
    menu.addSeparator();
    menu.addItem(10, "Smooth");
    menu.addItem(11, "Flip");
    menu.addItem(12, "Reverse");

    menu.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea({ event.getScreenX(), event.getScreenY(), 1, 1 }),
        [safeThis = juce::Component::SafePointer<LfoComponent>(this), lfoIdx](int result)
        {
            if (safeThis == nullptr || result == 0)
                return;
            if (result == 99)        safeThis->lfoDrawSnapLevel = ! safeThis->lfoDrawSnapLevel;
            else if (result >= 100)  safeThis->lfoDrawGrid[(size_t) lfoIdx] = result - 100;
            else                     safeThis->applyLfoDrawPreset(lfoIdx, result - 1);
            safeThis->repaint(safeThis->graphArea);
        });
}

//==============================================================================
// Mouse dispatch for all sequencer displays
//==============================================================================
juce::String LfoComponent::glitchHoverHelp(juce::Point<float> pos) const
{
    if (glitchLoopLockRect.contains(pos))
        return "Loop lock  //  Keep the loop range when loading presets or randomizing.";
    if (glitchLoopRow.contains(pos))
        return "FX loop range  //  Drag either end to resize the loop, or drag inside to move it.";

    const auto laneName = [this](int lane) -> juce::String
    {
        if (GlitchStepEngine::isUserLane(lane))
        {
            static const auto names = GlitchStepEngine::getUserRowTypeNames();
            const int row = lane - GlitchStepEngine::firstUserLane;
            return "FX row " + juce::String(row + 1) + " (" + names[userRowType(row)] + ")";
        }
        return GlitchStepEngine::getLaneInfo(lane).name;
    };
    const auto [action, lane, visibleRow] = laneHeaderAt(pos);
    juce::ignoreUnused(visibleRow);
    if (action != LaneAction::none)
    {
        const auto name = laneName(lane) + "  //  ";
        switch (action)
        {
            case LaneAction::moveUp:    return name + "Move this row up (earlier in the FX-Seq order).";
            case LaneAction::moveDown:  return name + "Move this row down (later in the FX-Seq order).";
            case LaneAction::lock:      return name + "Lock or unlock this row's steps and settings across preset changes.";
            case LaneAction::solo:      return name + "Toggle solo for this lane. Several lanes can be soloed together.";
            case LaneAction::bypass:    return name + "Toggle bypass for this lane.";
            case LaneAction::randomize: return name + "Randomize this lane's steps.";
            case LaneAction::remove:
                return GlitchStepEngine::isUserLane(lane)
                    ? name + "Remove this FX row from the FX-Sequencer list."
                    : name + "Remove this channel from the list (restore anytime via + FX / ROW).";
            case LaneAction::select:
                if (lane == tuneLane)
                    return name + "Open the pitch controls. Double-click to reset all step transpositions.";
                if (GlitchStepEngine::isUserLane(lane))
                    return name + "Open the effect controls. Right-click to change the effect, edit the row or remove it.";
                return name + "Select this lane and open its controls.";
            case LaneAction::none: break;
        }
    }

    const auto step = juce::String(stepAtX(pos.x, glitchGridBounds, GlitchStepEngine::numSteps) + 1);
    if (glitchHeaderRow.contains(pos))
        return "TUNE step " + step + "  //  Drag up or down to transpose by semitones. Double-click to reset this step.";
    for (int row = 0; row < visibleLaneRows; ++row)
        if (glitchLaneRects[(size_t) row].contains(pos))
            return laneName(rowLanes[(size_t) row]) + " step " + step
                + "  //  Drag up or down to set the amount. Drag across steps to draw a pattern.";
    return {};
}

juce::String LfoComponent::getHoverHelp(juce::Point<int> position) const
{
    const auto pos = position.toFloat();
    if (activeTab == Tab::glitch && glitchHintRect.contains(position))
        return isUserFxInspectorActive() ? userFxInspector.hint : juce::String(glitchPages[(size_t) glitchPage].hint);
    if (! graphArea.contains(position))
        return {};
    if (activeTab == Tab::glitch)
        return glitchHoverHelp(pos);

    if (activeTab == Tab::lfo1)
    {
        for (int column = 0; column < 3; ++column)
        {
            const auto title = column == 2 ? juce::String("Step LFO") : "LFO " + juce::String(column + 1);
            if (modTitleRects[(size_t) column].contains(position))
                return title + "  //  Click to highlight the controls mapped to this modulator.";
            if (! modGraphRects[(size_t) column].contains(position))
                continue;
            if (column == 2)
            {
                const auto grid = modGraphRects[2].toFloat().reduced(8.0f, 7.0f);
                const int step = stepAtX(pos.x, grid, stepLoopLength());
                return "Step LFO, step " + juce::String(step + 1) + "  //  Drag to draw modulation levels across steps.";
            }
            return title + (lfoIsDrawn(column)
                ? "  //  Drag to draw the waveform. Right-click for grid settings, shapes and editing tools."
                : " waveform  //  Select Draw in the shape selector to edit the waveform here.");
        }
        return {};
    }

    if (arpUi.modBtn.getToggleState() && arpKeyRect.contains(pos))
    {
        for (int macro = 0; macro < MacroAutomation::numMacros; ++macro)
            if (macroChipRects[(size_t) macro].contains(pos))
                return "Macro " + juce::String(macro + 1) + "  //  Click to choose it: clicks on the notes place its keyframes. Right-click to remove its modulation.";
        return keyframeAt(pos) >= 0
            ? "Macro keyframe  //  Drag to change its position and value. Right-click or double-click removes it; Cmd-click sets its macro and fade."
            : "MOD  //  Click to place a keyframe of Macro " + juce::String(lastKeyMacro + 1)
              + " (choose another on top). Its height sets the macro's value; the keyframes play whenever there are any.";
    }
    if (! seqMode)
        return arpSeqRect.contains(pos) ? "Arpeggiator display  //  Shows the current octave and the last 16 notes played." : juce::String();

    // The piano roll over the SEQ display explains itself (its own tooltips)
    return {};
}

// The output envelope strip above the L/R bars in the GATE display
juce::Rectangle<float> LfoComponent::gateEditorEnvArea() const
{
    if (activeTab != Tab::glitch || glitchPage != 0 || isUserFxInspectorActive() || glitchGateVisRect.isEmpty())
        return {};
    auto inner = glitchGateVisRect.toFloat().reduced(6.0f, 3.0f).withTrimmedTop(12.0f).withTrimmedLeft(16.0f);
    const float envH = juce::jlimit(22.0f, 52.0f, inner.getHeight() * 0.34f);
    return inner.withHeight(envH);
}

// The stereo L/R bars of the gate editor: under the output envelope strip
juce::Rectangle<float> LfoComponent::gateEditorBars() const
{
    if (activeTab != Tab::glitch || glitchPage != 0 || isUserFxInspectorActive() || glitchGateVisRect.isEmpty())
        return {};
    auto inner = glitchGateVisRect.toFloat().reduced(6.0f, 3.0f).withTrimmedTop(12.0f).withTrimmedLeft(16.0f);
    const float envH = juce::jlimit(22.0f, 52.0f, inner.getHeight() * 0.34f);
    return inner.withTrimmedTop(envH + 4.0f);
}

// Steps on show in the gate editor: the gate pattern length
int LfoComponent::gateEditorStepCount() const
{
    return juce::jlimit(1, GlitchStepEngine::numSteps, (int) rawParam(processor.apvts, "GLITCH_GATE_STEPS", 15.0f) + 1);
}

void LfoComponent::shiftGatePattern(int delta)
{
    auto& apvts = processor.apvts;
    const uint32_t locks = processor.getFxSeqLocks();
    if (GlitchStepEngine::isParamLocked("GLITCH_TGATE_STEP_0", locks))
        return;

    const int count = gateEditorStepCount();
    if (count <= 1)
        return;

    std::array<float, GlitchStepEngine::numSteps> curL {}, curR {};
    for (int i = 0; i < count; ++i)
    {
        curL[(size_t) i] = rawParam(apvts, "GLITCH_TGATE_STEP_" + juce::String(i), 1.0f);
        curR[(size_t) i] = rawParam(apvts, "GLITCH_TGATE_STEP_R_" + juce::String(i), 1.0f);
    }
    for (int i = 0; i < count; ++i)
    {
        const int src = ((i - delta) % count + count) % count;
        setParam(apvts, "GLITCH_TGATE_STEP_" + juce::String(i), curL[(size_t) src]);
        setParam(apvts, "GLITCH_TGATE_STEP_R_" + juce::String(i), curR[(size_t) src]);
    }
    repaint();
}

void LfoComponent::invertGatePattern()
{
    auto& apvts = processor.apvts;
    const uint32_t locks = processor.getFxSeqLocks();
    if (GlitchStepEngine::isParamLocked("GLITCH_TGATE_STEP_0", locks))
        return;

    const int count = gateEditorStepCount();
    for (int i = 0; i < count; ++i)
    {
        const float l = rawParam(apvts, "GLITCH_TGATE_STEP_" + juce::String(i), 1.0f);
        const float r = rawParam(apvts, "GLITCH_TGATE_STEP_R_" + juce::String(i), 1.0f);
        setParam(apvts, "GLITCH_TGATE_STEP_" + juce::String(i), juce::jlimit(0.0f, 1.0f, 1.0f - l));
        setParam(apvts, "GLITCH_TGATE_STEP_R_" + juce::String(i), juce::jlimit(0.0f, 1.0f, 1.0f - r));
    }
    repaint();
}

void LfoComponent::gateEditorMouse(const juce::MouseEvent& event, bool isDown)
{
    const auto bars = gateEditorBars();
    auto& apvts = processor.apvts;
    if (bars.isEmpty())
        return;

    const float gap = 3.0f;
    const float halfH = (bars.getHeight() - gap) * 0.5f;
    const auto topLane = bars.withHeight(halfH);
    const auto botLane = bars.withTop(bars.getY() + halfH + gap);

    if (isDown)
    {
        gateEditChannel = event.position.y >= botLane.getY() ? 1 : 0;
        gateEditLinkLR = event.mods.isShiftDown();
    }

    const auto& activeLane = gateEditChannel == 0 ? topLane : botLane;
    const int count = gateEditorStepCount();
    const int step = juce::jlimit(0, count - 1, (int) ((event.position.x - bars.getX()) / bars.getWidth() * (float) count));
    float level = juce::jlimit(0.0f, 1.0f, 1.0f - (event.position.y - activeLane.getY()) / juce::jmax(1.0f, activeLane.getHeight()));
    if (level < 0.08f)
        level = 0.0f;
    else if (level > 0.94f)
        level = 1.0f;

    const auto idL = "GLITCH_TGATE_STEP_" + juce::String(step);
    const auto idR = "GLITCH_TGATE_STEP_R_" + juce::String(step);
    const auto writeStep = [&](float value)
    {
        if (gateEditLinkLR || gateEditChannel == 0)
            setParam(apvts, idL, value);
        if (gateEditLinkLR || gateEditChannel == 1)
            setParam(apvts, idR, value);
    };

    if (isDown)
    {
        glitchDrag = GlitchDrag::gateEditor;
        gateEditStep = step;
        gateEditStartValue = rawParam(apvts, gateEditChannel == 0 ? idL : idR);
        gateEditMoved = false;
        if (event.mods.isPopupMenu())
        {
            writeStep(0.0f);          // right-click clears
            gateEditMoved = true;
        }
        else if (gateEditStartValue < 0.02f)
        {
            writeStep(juce::jmax(0.20f, level));   // an empty step is filled at the height clicked
            gateEditMoved = true;
        }
    }
    else
    {
        if (step != gateEditStep || event.getDistanceFromDragStart() > 3)
            gateEditMoved = true;
        if (gateEditMoved)
            writeStep(event.mods.isPopupMenu() ? 0.0f : level);
    }
    repaint();
}

void LfoComponent::paintGatePreview(juce::Graphics& g, juce::Rectangle<float> area)
{
    auto& apvts = processor.apvts;
    const auto accent = glitchAccent(SynthUi::emerald);
    SynthUi::drawOledScreen(g, area, 4.0f, accent.withAlpha(0.45f));

    const auto caption = area.reduced(6.0f, 2.5f).withHeight(11.0f);
    g.setFont(juce::FontOptions(10.5f, juce::Font::bold));
    g.setColour(SynthUi::oledTextDim);
    g.drawText("GATE OUT & L/R   DRAG = LEVEL   SHIFT = LINK", caption,
               juce::Justification::centredLeft, false);

    const float gateDepth  = rawParam(apvts, "GLITCH_GATE", 0.55f);
    const float gateLen    = rawParam(apvts, "GLITCH_GATE_LEN", 0.50f);
    const float gateSmooth = rawParam(apvts, "GLITCH_GATE_SMOOTH", 0.30f);
    const float soft       = rawParam(apvts, "GLITCH_SOFT", 0.0f);
    const float swing      = rawParam(apvts, "GLITCH_SWING", 0.15f);

    g.setColour(accent.brighter(0.2f));
    g.drawText("LEN " + juce::String(juce::roundToInt(gateLen * 100.0f)) + "%",
               caption, juce::Justification::centredRight, false);

    const auto envRect = gateEditorEnvArea();
    const auto bars = gateEditorBars();
    if (bars.isEmpty() || envRect.isEmpty())
        return;

    const bool enabled = glitchUi.enableBtn.getToggleState();
    const int count = gateEditorStepCount();
    const int playing = enabled ? processor.getGlitchStepEngine().getVisualGateStep() : -1;
    const float stepW = bars.getWidth() / (float) count;
    const auto colL = laneColour(0);
    const auto colR = SynthUi::azure.interpolatedWith(SynthUi::violet, 0.35f);
    const float alpha = enabled ? 1.0f : 0.52f;

    std::array<float, GlitchStepEngine::numSteps> lvlL {}, lvlR {};
    bool hasStereoDiff = false;
    for (int s = 0; s < count; ++s)
    {
        lvlL[(size_t) s] = rawParam(apvts, "GLITCH_TGATE_STEP_" + juce::String(s), 1.0f);
        lvlR[(size_t) s] = rawParam(apvts, "GLITCH_TGATE_STEP_R_" + juce::String(s), 1.0f);
        if (std::abs(lvlL[(size_t) s] - lvlR[(size_t) s]) > 0.01f)
            hasStereoDiff = true;
    }

    // --- Top strip: live Gate Output Envelope line reflecting GATE, LEN, SMOOTH, SOFT, SWING & L/R steps ---
    {
        g.setFont(juce::FontOptions(10.0f, juce::Font::bold));
        g.setColour(SynthUi::oledTextDim.withAlpha(enabled ? 0.85f : 0.45f));
        g.drawText("OUT", juce::Rectangle<float>(area.getX() + 2.0f, envRect.getY(), 16.0f, envRect.getHeight()),
                   juce::Justification::centred, false);

        // Background frame & beat grid inside envelope strip
        g.setColour(SynthUi::oledGrid.withAlpha(0.25f));
        g.drawHorizontalLine(juce::roundToInt(envRect.getBottom()), envRect.getX(), envRect.getRight());
        g.drawHorizontalLine(juce::roundToInt(envRect.getY()), envRect.getX(), envRect.getRight());
        for (int s = 4; s < count; s += 4)
        {
            const float gx = envRect.getX() + (float) s * stepW;
            g.setColour(SynthUi::oledGrid.withAlpha(0.35f));
            g.drawVerticalLine(juce::roundToInt(gx), envRect.getY(), envRect.getBottom());
        }
        if (playing >= 0 && playing < count)
        {
            g.setColour(SynthUi::accent.withAlpha(0.14f));
            g.fillRect(envRect.getX() + (float) playing * stepW, envRect.getY(), stepW, envRect.getHeight());
        }

        // Simulate exact gate envelope contour (matching GlitchStepEngine::prepareBlock math)
        constexpr int subSteps = 12;
        const int totalPts = count * subSteps;
        const float effSmooth = juce::jlimit(0.0f, 1.0f, gateSmooth + 0.55f * soft);
        const float effWet = juce::jlimit(0.0f, 1.0f, gateDepth * (1.0f - 0.60f * soft));
        const float openFrac = (gateLen >= 0.96f) ? 1.01f : juce::jlimit(0.10f, 0.99f, 0.15f + 0.85f * gateLen);
        constexpr float stepSec = 0.125f;
        const float dt = stepSec / (float) subSteps;
        const float atkSec = 0.0015f + 0.015f * effSmooth + 0.0285f * effSmooth * effSmooth;
        const float relSec = 0.0050f + 0.035f * effSmooth + 0.070f * effSmooth * effSmooth;
        const float atkCoeff = 1.0f - std::exp(-dt / atkSec);
        const float relCoeff = 1.0f - std::exp(-dt / relSec);
        const float swingShift = (swing <= 0.001f) ? 0.0f : juce::jlimit(0.0f, 0.34f, swing * 0.32f);

        auto evalTarget = [&](int ptIdx, const std::array<float, GlitchStepEngine::numSteps>& levels) -> float
        {
            const float pos = (float) ptIdx / (float) subSteps;
            // Apply swing to odd steps so the waveform shifts visibly when SWING is turned
            const int pair = ((int) std::floor(pos / 2.0f)) * 2;
            const float inPair = pos - (float) pair;
            const float split = 1.0f + swingShift;
            int stepIdx = pair;
            float phase = 0.0f;
            if (inPair < split)
            {
                stepIdx = pair;
                phase = inPair / split;
            }
            else
            {
                stepIdx = pair + 1;
                phase = (inPair - split) / juce::jmax(0.1f, 2.0f - split);
            }
            stepIdx = ((stepIdx % count) + count) % count;
            const float lvl = levels[(size_t) stepIdx];
            const float wet = (lvl >= 0.02f && phase < openFrac) ? lvl : 0.0f;
            return juce::jmap(effWet, 1.0f, wet);
        };

        auto buildEnvPath = [&](const std::array<float, GlitchStepEngine::numSteps>& levels) -> juce::Path
        {
            float env = 1.0f;
            // Warm-up wrap over the final 2 steps so step 0 starts at seamless steady-state
            const int warmup = juce::jmin(totalPts, subSteps * 2);
            for (int w = totalPts - warmup; w < totalPts; ++w)
            {
                const float tgt = evalTarget(w, levels);
                env += (tgt - env) * (tgt > env ? atkCoeff : relCoeff);
            }

            juce::Path path;
            for (int p = 0; p <= totalPts; ++p)
            {
                const float tgt = evalTarget(p % totalPts, levels);
                env += (tgt - env) * (tgt > env ? atkCoeff : relCoeff);
                const float x = envRect.getX() + ((float) p / (float) totalPts) * envRect.getWidth();
                const float y = juce::jmap(juce::jlimit(0.0f, 1.0f, env), 0.0f, 1.0f,
                                           envRect.getBottom() - 1.0f, envRect.getY() + 1.5f);
                if (p == 0) path.startNewSubPath(x, y);
                else        path.lineTo(x, y);
            }
            return path;
        };

        const auto pathL = buildEnvPath(lvlL);
        auto fillL = pathL;
        fillL.lineTo(envRect.getRight(), envRect.getBottom());
        fillL.lineTo(envRect.getX(), envRect.getBottom());
        fillL.closeSubPath();
        g.setColour(colL.withAlpha(0.14f * alpha));
        g.fillPath(fillL);

        if (hasStereoDiff)
        {
            const auto pathR = buildEnvPath(lvlR);
            auto fillR = pathR;
            fillR.lineTo(envRect.getRight(), envRect.getBottom());
            fillR.lineTo(envRect.getX(), envRect.getBottom());
            fillR.closeSubPath();
            g.setColour(colR.withAlpha(0.10f * alpha));
            g.fillPath(fillR);
            g.setColour(colR.brighter(0.22f).withAlpha(0.88f * alpha));
            g.strokePath(pathR, juce::PathStrokeType(1.3f));
        }

        g.setColour(colL.brighter(0.28f).withAlpha(0.95f * alpha));
        g.strokePath(pathL, juce::PathStrokeType(1.5f));
    }

    // Divider between envelope strip and L/R step bars
    g.setColour(SynthUi::oledGrid.withAlpha(0.55f));
    g.drawHorizontalLine(juce::roundToInt(envRect.getBottom() + 2.0f), area.getX() + 4.0f, area.getRight() - 4.0f);

    // --- Bottom section: interactive Stereo L / R step bars ---
    const float gap = 3.0f;
    const float halfH = (bars.getHeight() - gap) * 0.5f;
    const auto topLane = bars.withHeight(halfH);
    const auto botLane = bars.withTop(bars.getY() + halfH + gap);

    g.setFont(juce::FontOptions(11.0f, juce::Font::bold));
    g.setColour(colL.withAlpha(enabled ? 0.90f : 0.45f));
    g.drawText("L", juce::Rectangle<float>(area.getX() + 4.0f, topLane.getY(), 12.0f, topLane.getHeight()),
               juce::Justification::centred, false);
    g.setColour(colR.withAlpha(enabled ? 0.90f : 0.45f));
    g.drawText("R", juce::Rectangle<float>(area.getX() + 4.0f, botLane.getY(), 12.0f, botLane.getHeight()),
               juce::Justification::centred, false);

    g.setColour(SynthUi::oledGrid.withAlpha(0.35f));
    g.drawHorizontalLine(juce::roundToInt(topLane.getBottom() + gap * 0.5f), bars.getX(), bars.getRight());

    const auto drawChannelBars = [&](juce::Rectangle<float> lane,
                                     const std::array<float, GlitchStepEngine::numSteps>& levels,
                                     juce::Colour col)
    {
        for (int step = 0; step < count; ++step)
        {
            const float x = lane.getX() + (float) step * stepW;
            const float level = levels[(size_t) step];

            if (step % 4 == 0 && step > 0)
            {
                g.setColour(SynthUi::oledGrid.withAlpha(0.38f));
                g.drawVerticalLine(juce::roundToInt(x), lane.getY(), lane.getBottom());
            }
            if (step == playing)
            {
                g.setColour(SynthUi::accent.withAlpha(0.16f));
                g.fillRect(x, lane.getY(), stepW, lane.getHeight());
            }
            const auto cell = juce::Rectangle<float>(x + 1.5f, lane.getY(), juce::jmax(2.0f, stepW - 3.0f), lane.getHeight());
            if (level >= 0.02f)
            {
                const float h = juce::jmax(2.0f, cell.getHeight() * level);
                const auto bar = cell.withTop(cell.getBottom() - h);
                g.setColour(col.withMultipliedAlpha(alpha * (step == playing ? 1.0f : 0.84f)));
                g.fillRoundedRectangle(bar, 1.5f);
            }
            else
            {
                g.setColour(SynthUi::oledTextDim.withAlpha(0.40f * alpha));
                g.fillRect(cell.getX() + cell.getWidth() * 0.25f, cell.getBottom() - 1.5f, cell.getWidth() * 0.5f, 1.5f);
            }
        }
    };

    drawChannelBars(topLane, lvlL, colL);
    drawChannelBars(botLane, lvlR, colR);
}

void LfoComponent::mouseDown(const juce::MouseEvent& event)
{
    if (gateEditorBars().contains(event.position))
    {
        gateEditorMouse(event, true);
        return;
    }
    if (! graphArea.contains(event.getPosition()))
        return;

    if (activeTab == Tab::lfo1 && onModulatorFocused != nullptr)
    {
        static constexpr std::array<ModulationMatrix::Source, 3> sources {
            ModulationMatrix::Source::lfo1, ModulationMatrix::Source::lfo2, ModulationMatrix::Source::stepLfo };
        for (size_t column = 0; column < sources.size(); ++column)
            if (modGraphRects[column].contains(event.getPosition()) || modTitleRects[column].contains(event.getPosition()))
                onModulatorFocused((int) sources[column]);
    }

    if (activeTab == Tab::lfo1)
    {
        if (modGraphRects[2].contains(event.getPosition()))
            editStepAtPosition(event.position, true);

        for (int lfo = 0; lfo < 2; ++lfo)
        {
            if (! lfoIsDrawn(lfo) || ! modGraphRects[(size_t) lfo].contains(event.getPosition()))
                continue;
            if (event.mods.isPopupMenu())
                showLfoDrawMenu(lfo, event);
            else
                drawLfoAt(lfo, event.position, true);
        }
    }
    else if (activeTab == Tab::glitch)
        glitchMouseDown(event);
    else if (activeTab == Tab::arp)
    {
        if (arpUi.modBtn.getToggleState() && arpKeyRect.contains(event.position))
            keyframeMouseDown(event);
    }
}

void LfoComponent::mouseDrag(const juce::MouseEvent& event)
{
    if (activeTab == Tab::lfo1 && lfoDrawColumn >= 0)
        drawLfoAt(lfoDrawColumn, event.position, false);
    else if (activeTab == Tab::lfo1 && draggingStepIndex >= 0)
        editStepAtPosition(event.position, false);
    else if (activeTab == Tab::glitch && glitchDrag == GlitchDrag::gateEditor)
        gateEditorMouse(event, false);
    else if (activeTab == Tab::glitch && glitchDrag != GlitchDrag::none)
        glitchMouseDrag(event);
    else if (activeTab == Tab::arp)
    {
        if (keyDragIndex >= 0)
            moveKeyframe(keyDragIndex, event.position);
    }
}

void LfoComponent::mouseUp(const juce::MouseEvent&)
{
    // A plain click on a filled step of the gate editor clears it (L, R, or both when Shift-linked)
    if (glitchDrag == GlitchDrag::gateEditor && ! gateEditMoved && gateEditStep >= 0 && gateEditStartValue >= 0.02f)
    {
        if (gateEditLinkLR || gateEditChannel == 0)
            setParam(processor.apvts, "GLITCH_TGATE_STEP_" + juce::String(gateEditStep), 0.0f);
        if (gateEditLinkLR || gateEditChannel == 1)
            setParam(processor.apvts, "GLITCH_TGATE_STEP_R_" + juce::String(gateEditStep), 0.0f);
    }
    gateEditStep = -1;
    draggingStepIndex = -1;
    lfoDrawColumn = -1;
    draggingGlitchLane = -1;
    glitchDrag = GlitchDrag::none;
    keyDragIndex = -1;
    repaint();
}

void LfoComponent::mouseMove(const juce::MouseEvent& event)
{
    if (activeTab != Tab::glitch || ! graphArea.contains(event.getPosition()))
    {
        if (hoverHeaderHit.action != LaneAction::none || hoverLoopLock)
        {
            hoverHeaderHit = { LaneAction::none, -1, -1 };
            hoverLoopLock = false;
            setMouseCursor(juce::MouseCursor::NormalCursor);
            repaint(graphArea);
        }
        return;
    }

    const auto pos = event.position;
    const auto hit = laneHeaderAt(pos);
    const bool overLoopLock = glitchLoopLockRect.contains(pos);
    const bool changed = hit.action != hoverHeaderHit.action
                      || hit.lane != hoverHeaderHit.lane
                      || hit.visibleRow != hoverHeaderHit.visibleRow
                      || overLoopLock != hoverLoopLock;
    if (changed)
    {
        hoverHeaderHit = hit;
        hoverLoopLock = overLoopLock;
        setMouseCursor((hit.action != LaneAction::none || overLoopLock)
                           ? juce::MouseCursor::PointingHandCursor
                           : juce::MouseCursor::NormalCursor);
        repaint(graphArea);
    }
}

void LfoComponent::mouseExit(const juce::MouseEvent&)
{
    if (hoverHeaderHit.action != LaneAction::none || hoverLoopLock)
    {
        hoverHeaderHit = { LaneAction::none, -1, -1 };
        hoverLoopLock = false;
        setMouseCursor(juce::MouseCursor::NormalCursor);
        repaint(graphArea);
    }
}

void LfoComponent::mouseDoubleClick(const juce::MouseEvent& event)
{
    if (activeTab != Tab::glitch)
        return;

    auto& apvts = processor.apvts;
    if (glitchHeaderRow.contains(event.position))
    {
        // Double-click a TUNE number: that step goes back to 0
        const float stepW = glitchGridBounds.getWidth() / (float) GlitchStepEngine::numSteps;
        const int step = juce::jlimit(0, GlitchStepEngine::numSteps - 1, (int) ((event.position.x - glitchGridBounds.getX()) / stepW));
        setParam(apvts, "GLITCH_TUNE_STEP_" + juce::String(step), 0.0f);
    }
    else if (glitchTuneLabelRect.contains(event.position))
    {
        // Double-click the TUNE name: the whole row goes back to 0 (and the two clicks leave bypass as it was)
        for (int step = 0; step < GlitchStepEngine::numSteps; ++step)
            setParam(apvts, "GLITCH_TUNE_STEP_" + juce::String(step), 0.0f);
    }
    else
    {
        return;
    }

    // The second press of the double-click started a tune drag from the old value; end it so it cannot write that back
    glitchDrag = GlitchDrag::none;
    repaint(graphArea);
}
