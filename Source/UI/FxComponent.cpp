#include "FxComponent.h"
#include "UiFrameRate.h"
#include "Theme.h"
#include <algorithm>
#include <cmath>
#include <iterator>

namespace
{
constexpr std::array<const char*, FxChain::numEffects> kEnableIds {
    "FX_DIST_ENABLE", "FX_CHORUS_ENABLE", "FX_DELAY_ENABLE", "FX_REVERB_ENABLE", "FX_PHASER_ENABLE",
    "FX_FLANGER_ENABLE", "FX_COMP_ENABLE", "FX_EQ_ENABLE", "FX_CRUSH_ENABLE", "FX_TREM_ENABLE",
    nullptr, "FX_FILTER_ENABLE",   // index 10 is the empty slot
    "FX_TAPE_ENABLE", "FX_STUTTER_ENABLE", "FX_GRAIN_ENABLE", "FX_RING_ENABLE",
    "FX_RES_ENABLE", "FX_PITCH_ENABLE", "FX_TRANS_ENABLE", "FX_FORMANT_ENABLE"
};

juce::Colour effectColour(int effect)
{
    switch (FxChain::typeOfRackId(effect))
    {
        case FxChain::distortion:   return SynthUi::coral;
        case FxChain::chorusFx:     return SynthUi::accent;
        case FxChain::delayFx:      return SynthUi::amber;
        case FxChain::reverbFx:     return SynthUi::violet;
        case FxChain::phaserFx:     return SynthUi::emerald;
        case FxChain::flangerFx:    return SynthUi::emerald.interpolatedWith(SynthUi::violet, 0.55f);
        case FxChain::compressorFx: return SynthUi::isLightTheme ? juce::Colour(0xff4a5568) : SynthUi::text;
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

SynthUi::Glyph effectGlyph(int effect)
{
    static constexpr std::array<SynthUi::Glyph, FxChain::numEffects> glyphs {
        SynthUi::Glyph::hexagon, SynthUi::Glyph::wave, SynthUi::Glyph::bars, SynthUi::Glyph::eye, SynthUi::Glyph::moon,
        SynthUi::Glyph::crossRing, SynthUi::Glyph::diamond, SynthUi::Glyph::triangle, SynthUi::Glyph::star, SynthUi::Glyph::sun,
        SynthUi::Glyph::sun, SynthUi::Glyph::triangle,
        SynthUi::Glyph::moon, SynthUi::Glyph::bars, SynthUi::Glyph::star, SynthUi::Glyph::crossRing,
        SynthUi::Glyph::hexagon, SynthUi::Glyph::wave, SynthUi::Glyph::diamond, SynthUi::Glyph::eye
    };
    return glyphs[(size_t) juce::jlimit(0, (int) FxChain::numEffects - 1, FxChain::typeOfRackId(effect))];
}

// "Effect" in this file is a rack id: effect type + bank * FxChain::numEffects
bool isEffect(int effect) noexcept { return FxChain::isRackEffect(effect); }

int rackIdForType(const std::array<int, FxChain::numSlots>& order, int slot, int type)
{
    const int current = order[(size_t) slot];
    if (FxChain::typeOfRackId(current) == type)
        return current;

    for (int bank = 0; bank < FxChain::numBanks; ++bank)
    {
        const int id = type + bank * FxChain::numEffects;
        if (std::find(order.begin(), order.end(), id) == order.end())
            return id;
    }
    return type; // Both instances are in use. Offer a swap with the first.
}

// Bank A uses the id as it is; bank B swaps the FX_ prefix for FX2_
juce::String bankParamId(const char* id, int bank)
{
    return bank == 0 ? juce::String(id) : "FX2_" + juce::String(id + 3);
}

void strokeTrace(juce::Graphics& g, const juce::Path& path, juce::Colour colour, float alpha, float width = 1.5f)
{
    g.setColour(colour.withAlpha((SynthUi::isLightTheme ? 0.16f : 0.22f) * alpha));
    g.strokePath(path, juce::PathStrokeType(width + 2.5f));
    g.setColour((SynthUi::isLightTheme ? colour.darker(0.12f) : colour.brighter(0.15f)).withAlpha(alpha));
    g.strokePath(path, juce::PathStrokeType(width));
}
}

FxComponent::FxComponent(juce::AudioProcessorValueTreeState& apvtsToUse, std::function<float(int)> levelProvider)
    : apvts(apvtsToUse),
      getLevel(std::move(levelProvider))
{
    // Slot headers: the title picks the effect type, the grip in the corner moves the card along the chain
    for (int slot = 0; slot < FxChain::numSlots; ++slot)
    {
        auto& ui = slots[(size_t) slot];
        const auto slotName = "FX Slot " + juce::String(slot + 1);
        ui.typeBox.setTitle(slotName);
        ui.typeBox.setTooltip("Choose an effect for slot " + juce::String(slot + 1)
                              + ". Each type can run twice. A slot number marks the slot that will swap with this one.");
        ui.typeBox.setJustificationType(juce::Justification::centredLeft);
        ui.typeBox.getProperties().set("compactComboFont", true);
        ui.typeBox.setScrollWheelEnabled(true);   // like every other list in the synth
        ui.typeBox.onChange = [this, slot] { slotChosen(slot); };
        addAndMakeVisible(ui.typeBox);
    }

    // Every effect type is built twice: bank A on the FX_ parameters, bank B on their FX2_ twins
    for (int bank = 0; bank < FxChain::numBanks; ++bank)
    {
        auto& b = banks[(size_t) bank];
        const auto E = [bank] (int type) { return type + bank * FxChain::numEffects; };
        const auto P = [bank] (const char* id) { return bankParamId(id, bank); };

        // The on / off switch is the effect's symbol in the top left corner of its card: the button itself
        // is invisible and paint() draws the symbol lit or dimmed under it.
        const auto effectNames = FxChain::getEffectNames();
        for (int type = 0; type < FxChain::numEffects; ++type)
        {
            if (! FxChain::isRealEffect(type))
                continue;
            const int effectId = E(type);
            auto& ui = effects[(size_t) effectId];
            setupToggle(ui.enable, ui.enableAtt, P(kEnableIds[(size_t) type]), {}, effectColour(type));
            ui.enable.setAlpha(0.0f);
            ui.enable.setTitle(effectNames[type] + " On/Off");
            ui.enable.setTooltip("Switch this effect on or off in the signal chain.");
            ui.enable.setMouseCursor(juce::MouseCursor::PointingHandCursor);

            const auto presets = FxPresets::getRackEffectPresetNames(type);
            for (int i = 0; i < presets.size(); ++i)
                ui.presetBox.addItem(presets[i], i + 1);
            ui.presetBox.setTitle(effectNames[type] + " Preset");
            ui.presetBox.setTooltip("Load a starting preset for " + effectNames[type] + ".");
            ui.presetBox.setTextWhenNothingSelected("Preset");
            ui.presetBox.getProperties().set("compactComboFont", true);
            ui.presetBox.onChange = [this, bank, type, effectId]
            {
                const int idx = effects[(size_t) effectId].presetBox.getSelectedItemIndex();
                if (idx >= 0)
                {
                    FxPresets::applyRackEffectPreset(apvts, type, bank, idx, true);
                    updateReadouts();
                    resized();
                    repaint();
                }
            };
            addAndMakeVisible(ui.presetBox);
        }

        const auto addHelpKnob = [this](int effect, const juce::String& paramId, const juce::String& title,
                                        const juce::String& shortName, Unit unit, const char* help,
                                        KnobColourRole colourRole = KnobColourRole::effect) -> Knob&
        {
            auto& k = addKnob(effect, paramId, title, shortName, unit, colourRole);
            k.slider.setTooltip(help);
            k.label.setTooltip(help);
            return k;
        };

        // Distortion (its OUTPUT is the gain stage)
        {
            const auto distTypes = FxChain::getDistortionTypeNames();
            for (int i = 0; i < distTypes.size(); ++i)
                b.distTypeBox.addItem(distTypes[i], i + 1);
            b.distTypeBox.setTitle("Distortion Type");
            b.distTypeBox.setTooltip("Choose the distortion waveshaping algorithm.");
            b.distTypeBox.getProperties().set("compactComboFont", true);
            b.distTypeBox.onChange = [this] { repaint(); };
            addAndMakeVisible(b.distTypeBox);
            if (apvts.getParameter(P("FX_DIST_TYPE")) != nullptr)
                b.distTypeAtt = std::make_unique<ComboAttachment>(apvts, P("FX_DIST_TYPE"), b.distTypeBox);

            effects[(size_t) E(FxChain::distortion)].selectorRows = { { &b.distTypeBox } };
            addHelpKnob(E(FxChain::distortion), P("FX_DIST_INPUT"),  "Distortion Input Gain", "INPUT", Unit::dB,
                        "Adjust input gain driving the signal into the waveshaper.", KnobColourRole::gain);
            addHelpKnob(E(FxChain::distortion), P("FX_DIST_DRIVE"),  "Distortion Drive",   "DRIVE",  Unit::percent,
                        "Set distortion drive into the waveshaper.");
            addHelpKnob(E(FxChain::distortion), P("FX_DIST_BIAS"),   "Distortion Bias",    "BIAS",   Unit::bipolarPercent,
                        "Shift waveform symmetry to add even harmonics.");
            addHelpKnob(E(FxChain::distortion), P("FX_DIST_LOCUT"),  "Distortion Low Cut", "LO CUT", Unit::hertz,
                        "High-pass sub frequencies before the waveshaper.", KnobColourRole::accent).newRow = true;
            addHelpKnob(E(FxChain::distortion), P("FX_DIST_TONE"),   "Distortion Tone",    "TONE",   Unit::percent,
                        "Adjust the post-distortion low-pass tone filter.", KnobColourRole::accent);
            addHelpKnob(E(FxChain::distortion), P("FX_DIST_MIX"),    "Distortion Mix",     "MIX",    Unit::percent,
                        "Blend between dry signal and wet distortion.");
            addHelpKnob(E(FxChain::distortion), P("FX_DIST_OUTPUT"), "Distortion Output Gain", "GAIN", Unit::dB,
                        "Set distortion output trim level in dB.", KnobColourRole::gain);
        }

        // Chorus
        {
            const auto c = effectColour(FxChain::chorusFx);
            const auto modes = FxChain::getChorusModeNames();
            for (int i = 0; i < modes.size(); ++i)
                b.chorusModeBox.addItem(modes[i], i + 1);
            b.chorusModeBox.setTitle("Chorus Mode");
            b.chorusModeBox.setTooltip("Classic: the original chorus. Wide: two lines swung against each other. "
                                       "Ensemble: three phases with a shimmer. Quad: four voices at their own speeds. "
                                       "Vibrato: pitch wobble, set MIX to 100%.");
            b.chorusModeBox.getProperties().set("compactComboFont", true);
            b.chorusModeBox.onChange = [this] { repaint(); };
            addAndMakeVisible(b.chorusModeBox);
            if (apvts.getParameter(P("FX_CHORUS_MODE")) != nullptr)
                b.chorusModeAtt = std::make_unique<ComboAttachment>(apvts, P("FX_CHORUS_MODE"), b.chorusModeBox);
            effects[(size_t) E(FxChain::chorusFx)].selectorRows = { { &b.chorusModeBox } };

            setupRateSync(bank, 0, FxChain::chorusFx, "FX_CHORUS", "Chorus",
                          addHelpKnob(E(FxChain::chorusFx), P("FX_CHORUS_RATE"), "Chorus Rate", "RATE", Unit::rate,
                                      "Set chorus LFO modulation rate in Hz."), c, true);
            addHelpKnob(E(FxChain::chorusFx), P("FX_CHORUS_DEPTH"),  "Chorus Depth",    "DEPTH",  Unit::percent,
                        "Set modulation depth of the chorus delay lines.");
            addHelpKnob(E(FxChain::chorusFx), P("FX_CHORUS_DELAY"),  "Chorus Delay",    "DELAY",  Unit::ms,
                        "Set base delay time of the modulated chorus voices.");
            addHelpKnob(E(FxChain::chorusFx), P("FX_CHORUS_FDBK"),   "Chorus Feedback (past 100% the loop runs away)", "FDBK", Unit::bipolarPercent,
                        "Set feedback amount; past 100% the loop self-oscillates.").newRow = true;
            addHelpKnob(E(FxChain::chorusFx), P("FX_CHORUS_SPREAD"), "Chorus Stereo Spread", "SPREAD", Unit::percent,
                        "Set stereo width of the modulated chorus voices.");
            addHelpKnob(E(FxChain::chorusFx), P("FX_CHORUS_OFFSET"), "Chorus L/R Offset (+ delays the right channel, - the left)", "OFFSET", Unit::ms,
                        "Delay right (+) or left (-) channel for stereo offset.");
            addHelpKnob(E(FxChain::chorusFx), P("FX_CHORUS_SMEAR"),  "Chorus Smear (diffusion of the wet signal)", "SMEAR", Unit::percent,
                        "Diffuse the wet chorus signal for a softer wash.").newRow = true;
            addHelpKnob(E(FxChain::chorusFx), P("FX_CHORUS_DETUNE"), "Chorus Detune (left up, right down)", "DETUNE", Unit::cents,
                        "Add a pitch-shifted layer, sharp left and flat right.");
            addHelpKnob(E(FxChain::chorusFx), P("FX_CHORUS_LOCUT"),  "Chorus Low Cut (wet signal)",  "LO CUT", Unit::hertz,
                        "High-pass the wet chorus signal.", KnobColourRole::accent).newRow = true;
            addHelpKnob(E(FxChain::chorusFx), P("FX_CHORUS_HICUT"),  "Chorus High Cut (wet signal)", "HI CUT", Unit::cutoff,
                        "Low-pass the wet chorus signal.", KnobColourRole::accent);
            addHelpKnob(E(FxChain::chorusFx), P("FX_CHORUS_MIX"),   "Chorus Mix",   "MIX",   Unit::percent,
                        "Blend between dry signal and wet chorus.");
            addHelpKnob(E(FxChain::chorusFx), P("FX_CHORUS_GAIN"),  "Chorus Output Gain", "GAIN", Unit::dB,
                        "Set chorus output trim level in dB.", KnobColourRole::gain);
        }

        // Delay
        {
            const auto c = effectColour(FxChain::delayFx);
            setupToggle(b.delaySync,     b.delaySyncAtt,     P("FX_DELAY_SYNC"),     "SYNC", c);
            b.delaySync.setTooltip("On: lock delay time to host tempo division. Off: free delay time in ms.");
            setupToggle(b.delayPingPong, b.delayPingPongAtt, P("FX_DELAY_PINGPONG"), "P-P",  c);
            b.delayPingPong.setTooltip("Bounce echoes alternately between the left and right channels.");
            b.delaySync.onStateChange = [this] { resized(); repaint(); };
            setupToggle(b.delayLink, b.delayLinkAtt, P("FX_DELAY_LINK"), "L=R", c);
            b.delayLink.setTitle("Delay Link Left / Right");
            b.delayLink.setTooltip("On: both channels share one delay time. Off: the right channel gets its own division / time.");
            b.delayLink.onStateChange = [this] { resized(); repaint(); };
            MusicalTime::populateGroupedComboBox(b.delayDivisionBoxR);
            b.delayDivisionBoxR.setTitle("Delay Division Right");
            b.delayDivisionBoxR.setTooltip("Delay time of the right channel");
            b.delayDivisionBoxR.getProperties().set("compactComboFont", true);
            addAndMakeVisible(b.delayDivisionBoxR);
            b.delayDivisionAttR = MusicalTime::attachGroupedComboBox(apvts, P("FX_DELAY_DIVISION_R"), b.delayDivisionBoxR);

            const auto delayModes = FxChain::getDelayModeNames();
            for (int i = 0; i < delayModes.size(); ++i)
                b.delayModeBox.addItem(delayModes[i], i + 1);
            b.delayModeBox.setTitle("Delay Mode");
            b.delayModeBox.setTooltip("Stereo: the plain delay. L-C-R: echoes step left, centre, right. Filtered: a resonant filter in the loop. "
                                      "Tape: saturated, dark and wobbly. Diffuse: repeats smear into a wash. "
                                      "Shimmer: every repeat climbs an octave. Swing: shuffled ping-pong.");
            b.delayModeBox.getProperties().set("compactComboFont", true);
            b.delayModeBox.onChange = [this] { resized(); repaint(); };
            addAndMakeVisible(b.delayModeBox);
            if (apvts.getParameter(P("FX_DELAY_MODE")) != nullptr)
                b.delayModeAtt = std::make_unique<ComboAttachment>(apvts, P("FX_DELAY_MODE"), b.delayModeBox);

            MusicalTime::populateGroupedComboBox(b.delayDivisionBox);
            b.delayDivisionBox.setTitle("Delay Division");
            b.delayDivisionBox.setTooltip("Set the tempo-synced delay division (left, or both when linked).");
            b.delayDivisionBox.getProperties().set("compactComboFont", true);
            addAndMakeVisible(b.delayDivisionBox);
            b.delayDivisionAtt = MusicalTime::attachGroupedComboBox(apvts, P("FX_DELAY_DIVISION"), b.delayDivisionBox);

            effects[(size_t) E(FxChain::delayFx)].selectorRows = { { &b.delayModeBox }, { &b.delaySync, &b.delayPingPong, &b.delayLink },
                                                                       { &b.delayLeftMark, &b.delayDivisionBox, &b.delayRightMark, &b.delayDivisionBoxR } };
            for (auto* mark : { &b.delayLeftMark, &b.delayRightMark })
            {
                mark->setText(mark == &b.delayLeftMark ? "L" : "R", juce::dontSendNotification);
                mark->setJustificationType(juce::Justification::centred);
                mark->setFont(juce::FontOptions(14.5f).withStyle("Bold"));
                mark->setColour(juce::Label::textColourId, SynthUi::isLightTheme ? c.darker(0.35f) : c.brighter(0.3f));
                mark->setInterceptsMouseClicks(false, false);
                mark->setBorderSize({});
                mark->setMinimumHorizontalScale(1.0f);
                mark->getProperties().set("fixedRowWidth", 12);
                addAndMakeVisible(*mark);
            }
            b.delayTimeKnob  = &addHelpKnob(E(FxChain::delayFx), P("FX_DELAY_TIME"),   "Delay Time (left, or both when linked)", "TIME", Unit::ms,
                                            "Set delay time in ms (left, or both when linked).");
            b.delayTimeKnobR = &addHelpKnob(E(FxChain::delayFx), P("FX_DELAY_TIME_R"), "Delay Time Right", "TIME R", Unit::ms,
                                            "Set right-channel delay time in ms when unlinked.");
            // The first time is the left channel's once the right one has its own
            const auto nameLeftTime = [&b]
            {
                const juce::String name = b.delayLink.getToggleState() ? "TIME" : "TIME L";
                b.delayTimeKnob->shortName = name;
                b.delayTimeKnob->label.getProperties().set("shortName", name);
            };
            nameLeftTime();
            b.delayLink.onStateChange = [this, nameLeftTime] { nameLeftTime(); updateReadouts(); resized(); repaint(); };
            addHelpKnob(E(FxChain::delayFx), P("FX_DELAY_FEEDBACK"), "Delay Feedback",      "FDBK",   Unit::percent,
                        "Set how much of the delay feeds back into repeats.");
            addHelpKnob(E(FxChain::delayFx), P("FX_DELAY_MIX"),      "Delay Mix",           "MIX",    Unit::percent,
                        "Blend between dry signal and wet delay echoes.");
            addHelpKnob(E(FxChain::delayFx), P("FX_DELAY_STEREO"),   "Delay Stereo Offset", "STEREO", Unit::percent,
                        "Offset left and right delay taps for stereo width.");
            addHelpKnob(E(FxChain::delayFx), P("FX_DELAY_WIDE"),     "Delay Width",         "WIDE",   Unit::percent,
                        "Adjust mid/side stereo width of the delay repeats.");
            addHelpKnob(E(FxChain::delayFx), P("FX_DELAY_DETUNE"),   "Delay Detune",        "DETUNE", Unit::percent,
                        "Add tape-style pitch drift to the delay repeats.");
            addHelpKnob(E(FxChain::delayFx), P("FX_DELAY_SMEAR"),    "Delay Smear (diffusion in the feedback loop)", "SMEAR", Unit::percent,
                        "Diffuse repeats inside the feedback loop into a wash.");
            addHelpKnob(E(FxChain::delayFx), P("FX_DELAY_SHIMMER"),  "Delay Shimmer (feedback an octave up)", "SHIMMER", Unit::percent,
                        "Feed an octave-up pitch-shifted share into the loop.");
            // The loop filters: LO CUT / HI CUT, or cutoff and resonance in Filtered mode
            b.delayLoCutKnob = &addHelpKnob(E(FxChain::delayFx), P("FX_DELAY_LOCUT"),  "Delay Low Cut",  "LO CUT", Unit::cutoff,
                                            "High-pass the feedback loop to trim low-end build-up.", KnobColourRole::accent);
            b.delayHiCutKnob = &addHelpKnob(E(FxChain::delayFx), P("FX_DELAY_HICUT"),  "Delay High Cut", "HI CUT", Unit::cutoff,
                                            "Low-pass the feedback loop to darken repeats.", KnobColourRole::accent);
            b.delayFilterKnob = &addHelpKnob(E(FxChain::delayFx), P("FX_DELAY_FILTER"), "Delay Filter Cutoff (Filtered mode)", "FILTER", Unit::cutoff,
                                             "Set resonant low-pass cutoff in Filtered delay mode.", KnobColourRole::accent);
            b.delayResKnob    = &addHelpKnob(E(FxChain::delayFx), P("FX_DELAY_RES"),    "Delay Filter Resonance (Filtered mode)", "RES", Unit::percent,
                                             "Set filter resonance in Filtered delay mode.", KnobColourRole::accent);
            addHelpKnob(E(FxChain::delayFx), P("FX_DELAY_GAIN"),     "Delay Output Gain",   "GAIN",   Unit::dB,
                        "Set delay output trim level in dB.", KnobColourRole::gain);
        }

        // Reverb
        {
            const auto c = effectColour(FxChain::reverbFx);
            setupToggle(b.reverbPingPong, b.reverbPingPongAtt, P("FX_REVERB_PINGPONG"), "P-P",    c);
            b.reverbPingPong.setTooltip("Alternate the reverb input feed between left and right.");
            setupToggle(b.reverbFreeze,   b.reverbFreezeAtt,   P("FX_REVERB_FREEZE"),   "FREEZE", SynthUi::accent);
            b.reverbFreeze.setTooltip("Hold the current reverb tail indefinitely and stop new input.");
            effects[(size_t) E(FxChain::reverbFx)].selectorRows = { { &b.reverbPingPong, &b.reverbFreeze } };
            addHelpKnob(E(FxChain::reverbFx), P("FX_REVERB_SIZE"),     "Reverb Size",        "SIZE",   Unit::percent,
                        "Set virtual room size and reverb decay time.");
            addHelpKnob(E(FxChain::reverbFx), P("FX_REVERB_DAMP"),     "Reverb Damping",     "DAMP",   Unit::percent,
                        "Dampen high frequencies in the decaying reverb tail.");
            addHelpKnob(E(FxChain::reverbFx), P("FX_REVERB_WIDTH"),    "Reverb Width",       "WIDTH",  Unit::percent,
                        "Adjust stereo width of the reverb field.");
            addHelpKnob(E(FxChain::reverbFx), P("FX_REVERB_MIX"),      "Reverb Mix",         "MIX",    Unit::percent,
                        "Blend between dry signal and wet reverb.");
            addHelpKnob(E(FxChain::reverbFx), P("FX_REVERB_PREDELAY"), "Reverb Pre-Delay",   "PREDLY", Unit::ms,
                        "Delay the onset of the reverb tail in milliseconds.");
            addHelpKnob(E(FxChain::reverbFx), P("FX_REVERB_MOD"),      "Reverb Modulation",  "MOD",    Unit::percent,
                        "Add gentle chorus drift to the reverb input.");
            addHelpKnob(E(FxChain::reverbFx), P("FX_REVERB_LOCUT"),    "Reverb EQ Low Cut",  "LO CUT", Unit::cutoff,
                        "High-pass the wet reverb signal.", KnobColourRole::accent).newRow = true;
            addHelpKnob(E(FxChain::reverbFx), P("FX_REVERB_HICUT"),    "Reverb EQ High Cut", "HI CUT", Unit::cutoff,
                        "Low-pass the wet reverb signal.", KnobColourRole::accent);
            addHelpKnob(E(FxChain::reverbFx), P("FX_REVERB_GAIN"),     "Reverb Output Gain", "GAIN",   Unit::dB,
                        "Set reverb output trim level in dB.", KnobColourRole::gain);
        }

        // Phaser
        {
            const auto c = effectColour(FxChain::phaserFx);
            setupRateSync(bank, 1, FxChain::phaserFx, "FX_PHASER", "Phaser",
                          addHelpKnob(E(FxChain::phaserFx), P("FX_PHASER_RATE"), "Phaser Rate", "RATE", Unit::rate,
                                      "Set phaser LFO sweep rate in Hz."), c, false);
            addHelpKnob(E(FxChain::phaserFx), P("FX_PHASER_DEPTH"), "Phaser Depth",       "DEPTH", Unit::percent,
                        "Set modulation depth of the sweeping all-pass notches.");
            addHelpKnob(E(FxChain::phaserFx), P("FX_PHASER_FREQ"),  "Phaser Frequency",   "FREQ",  Unit::cutoff,
                        "Set centre frequency of the phaser notches.");
            addHelpKnob(E(FxChain::phaserFx), P("FX_PHASER_FDBK"),  "Phaser Feedback",    "FDBK",  Unit::bipolarPercent,
                        "Set phaser feedback; negative values invert phase.");
            addHelpKnob(E(FxChain::phaserFx), P("FX_PHASER_MIX"),   "Phaser Mix",         "MIX",   Unit::percent,
                        "Blend between dry signal and wet phaser.");
            addHelpKnob(E(FxChain::phaserFx), P("FX_PHASER_GAIN"),  "Phaser Output Gain", "GAIN",  Unit::dB,
                        "Set phaser output trim level in dB.", KnobColourRole::gain);
        }

        // Flanger
        {
            const auto c = effectColour(FxChain::flangerFx);
            setupRateSync(bank, 2, FxChain::flangerFx, "FX_FLANGER", "Flanger",
                          addHelpKnob(E(FxChain::flangerFx), P("FX_FLANGER_RATE"), "Flanger Rate", "RATE", Unit::rate,
                                      "Set flanger LFO sweep rate in Hz."), c, false);
            addHelpKnob(E(FxChain::flangerFx), P("FX_FLANGER_DEPTH"), "Flanger Depth",       "DEPTH", Unit::percent,
                        "Set modulation depth of the comb-filter delay sweep.");
            addHelpKnob(E(FxChain::flangerFx), P("FX_FLANGER_FDBK"),  "Flanger Feedback",    "FDBK",  Unit::bipolarPercent,
                        "Set flanger feedback for sharper metallic comb peaks.");
            addHelpKnob(E(FxChain::flangerFx), P("FX_FLANGER_MIX"),   "Flanger Mix",         "MIX",   Unit::percent,
                        "Blend between dry signal and wet flanger.");
            addHelpKnob(E(FxChain::flangerFx), P("FX_FLANGER_GAIN"),  "Flanger Output Gain", "GAIN",  Unit::dB,
                        "Set flanger output trim level in dB.", KnobColourRole::gain);
        }

        // Compressor
        {
            addHelpKnob(E(FxChain::compressorFx), P("FX_COMP_THRESH"),  "Compressor Threshold",   "THRESH",  Unit::dB,
                        "Set level threshold in dB where compression begins.");
            addHelpKnob(E(FxChain::compressorFx), P("FX_COMP_RATIO"),   "Compressor Ratio",       "RATIO",   Unit::ratio,
                        "Set gain-reduction ratio above the threshold.");
            addHelpKnob(E(FxChain::compressorFx), P("FX_COMP_ATTACK"),  "Compressor Attack",      "ATTACK",  Unit::ms,
                        "Set how quickly the compressor reacts to peaks.").newRow = true;
            addHelpKnob(E(FxChain::compressorFx), P("FX_COMP_RELEASE"), "Compressor Release",     "RELEASE", Unit::ms,
                        "Set how quickly compression recovers after peaks.");
            addHelpKnob(E(FxChain::compressorFx), P("FX_COMP_MIX"),     "Compressor Mix",         "MIX",     Unit::percent,
                        "Blend dry and compressed signals for parallel compression.");
            addHelpKnob(E(FxChain::compressorFx), P("FX_COMP_GAIN"),    "Compressor Make-Up Gain", "GAIN",   Unit::dB,
                        "Set compressor make-up gain in dB.", KnobColourRole::gain);
        }

        // 3-band EQ
        {
            addHelpKnob(E(FxChain::eqFx), P("FX_EQ_LOW"),     "EQ Low Shelf",     "LOW",    Unit::dB,
                        "Boost or cut low frequencies with a shelving filter.");
            addHelpKnob(E(FxChain::eqFx), P("FX_EQ_MID"),     "EQ Mid Gain",      "MID",    Unit::dB,
                        "Boost or cut midrange frequencies at the Mid frequency.");
            addHelpKnob(E(FxChain::eqFx), P("FX_EQ_HIGH"),    "EQ High Shelf",    "HIGH",   Unit::dB,
                        "Boost or cut high frequencies with a shelving filter.");
            addHelpKnob(E(FxChain::eqFx), P("FX_EQ_MIDFREQ"), "EQ Mid Frequency", "MID HZ", Unit::cutoff,
                        "Set centre frequency of the midrange peaking band.").newRow = true;
            addHelpKnob(E(FxChain::eqFx), P("FX_EQ_GAIN"),    "EQ Output Gain",   "GAIN",   Unit::dB,
                        "Set EQ output trim level in dB.", KnobColourRole::gain);
        }

        // Bitcrusher
        {
            addHelpKnob(E(FxChain::crushFx), P("FX_CRUSH_BITS"), "Bitcrusher Bits",        "BITS", Unit::bits,
                        "Reduce amplitude bit depth for quantisation grit.");
            addHelpKnob(E(FxChain::crushFx), P("FX_CRUSH_RATE"), "Bitcrusher Downsample",  "DOWN", Unit::percent,
                        "Downsample the signal with sample-and-hold aliasing.");
            addHelpKnob(E(FxChain::crushFx), P("FX_CRUSH_MIX"),  "Bitcrusher Mix",         "MIX",  Unit::percent,
                        "Blend between dry signal and bitcrushed signal.");
            addHelpKnob(E(FxChain::crushFx), P("FX_CRUSH_GAIN"), "Bitcrusher Output Gain", "GAIN", Unit::dB,
                        "Set bitcrusher output trim level in dB.", KnobColourRole::gain);
        }

        // Tremolo / auto-pan
        {
            const auto c = effectColour(FxChain::tremoloFx);
            setupRateSync(bank, 3, FxChain::tremoloFx, "FX_TREM", "Tremolo",
                          addHelpKnob(E(FxChain::tremoloFx), P("FX_TREM_RATE"), "Tremolo Rate", "RATE", Unit::rate,
                                      "Set tremolo LFO modulation rate in Hz."), c, false);
            addHelpKnob(E(FxChain::tremoloFx), P("FX_TREM_DEPTH"),  "Tremolo Depth",       "DEPTH",  Unit::percent,
                        "Set amplitude modulation depth of the tremolo.");
            addHelpKnob(E(FxChain::tremoloFx), P("FX_TREM_STEREO"), "Tremolo Stereo (auto-pan)", "STEREO", Unit::percent,
                        "Offset L/R LFO phase to shift from tremolo to auto-pan.");
            addHelpKnob(E(FxChain::tremoloFx), P("FX_TREM_SHAPE"),  "Tremolo Shape",       "SHAPE",  Unit::percent,
                        "Morph LFO waveform from smooth sine toward square.");
            addHelpKnob(E(FxChain::tremoloFx), P("FX_TREM_GAIN"),   "Tremolo Output Gain", "GAIN",   Unit::dB,
                        "Set tremolo output trim level in dB.", KnobColourRole::gain);
        }

        // Filter
        {
            const auto types = FxChain::getFilterTypeNames();
            for (int i = 0; i < types.size(); ++i)
                b.filterTypeBox.addItem(types[i], i + 1);
            b.filterTypeBox.setTitle("FX Filter Type");
            b.filterTypeBox.setTooltip("Select the FX filter model and response type.");
            b.filterTypeBox.getProperties().set("compactComboFont", true);
            b.filterTypeBox.onChange = [this] { repaint(); };
            addAndMakeVisible(b.filterTypeBox);
            if (apvts.getParameter(P("FX_FILTER_TYPE")) != nullptr)
                b.filterTypeAtt = std::make_unique<ComboAttachment>(apvts, P("FX_FILTER_TYPE"), b.filterTypeBox);

            const auto slopes = MultiFilter::getSlopeNames();
            for (int i = 0; i < slopes.size(); ++i)
                b.filterSlopeBox.addItem(slopes[i], i + 1);
            b.filterSlopeBox.setTitle("FX Filter Slope");
            b.filterSlopeBox.setTooltip("Choose the filter roll-off slope in dB per octave.");
            b.filterSlopeBox.getProperties().set("compactComboFont", true);
            b.filterSlopeBox.onChange = [this] { repaint(); };
            addAndMakeVisible(b.filterSlopeBox);
            if (apvts.getParameter(P("FX_FILTER_SLOPE")) != nullptr)
                b.filterSlopeAtt = std::make_unique<ComboAttachment>(apvts, P("FX_FILTER_SLOPE"), b.filterSlopeBox);

            effects[(size_t) E(FxChain::filterFx)].selectorRows = { { &b.filterTypeBox }, { &b.filterSlopeBox } };
            addHelpKnob(E(FxChain::filterFx), P("FX_FILTER_CUTOFF"), "FX Filter Cutoff",      "CUTOFF", Unit::cutoff,
                        "Set FX filter cutoff frequency.");
            addHelpKnob(E(FxChain::filterFx), P("FX_FILTER_RES"),    "FX Filter Resonance",   "RES",    Unit::percent,
                        "Set filter resonance around the cutoff frequency.");
            addHelpKnob(E(FxChain::filterFx), P("FX_FILTER_DRIVE"),  "FX Filter Drive",       "DRIVE",  Unit::dB,
                        "Drive signal harder into the filter's internal saturation.").newRow = true;
            addHelpKnob(E(FxChain::filterFx), P("FX_FILTER_FAT"),    "FX Filter Fat",         "FAT",    Unit::percent,
                        "Add low-end warmth and bass compensation to the filter.");
            addHelpKnob(E(FxChain::filterFx), P("FX_FILTER_MIX"),    "FX Filter Mix",         "MIX",    Unit::percent,
                        "Blend between dry signal and filtered signal.");
            addHelpKnob(E(FxChain::filterFx), P("FX_FILTER_GAIN"),   "FX Filter Output Gain", "GAIN",   Unit::dB,
                        "Set FX filter output trim level in dB.", KnobColourRole::gain);
        }

        // Helper for the 8 creative effects' mode boxes
        const auto bindModeBox = [&](int slotIdx, int fxType, const char* paramId, const juce::String& title,
                                     const char* tooltip, const juce::StringArray& items)
        {
            auto& box = b.creativeModeBox[(size_t) slotIdx];
            for (int i = 0; i < items.size(); ++i)
                box.addItem(items[i], i + 1);
            box.setTitle(title);
            box.setTooltip(tooltip);
            box.getProperties().set("compactComboFont", true);
            box.onChange = [this] { repaint(); };
            addAndMakeVisible(box);
            if (apvts.getParameter(P(paramId)) != nullptr)
                b.creativeModeAtt[(size_t) slotIdx] = std::make_unique<ComboAttachment>(apvts, P(paramId), box);
            effects[(size_t) E(fxType)].selectorRows = { { &box } };
        };

        // 1. Tape / Vinyl
        {
            bindModeBox(0, FxChain::tapeStopFx, "FX_TAPE_MODE", "Tape / Vinyl Mode",
                        "Choose tape stop, spin up, half-speed, scratch, or reverse mode.",
                        FxChain::getTapeStopModeNames());
            addHelpKnob(E(FxChain::tapeStopFx), P("FX_TAPE_SPEED"),   "Tape Speed",   "SPEED",   Unit::percent,
                        "Set tape cycle rate relative to host tempo.");
            addHelpKnob(E(FxChain::tapeStopFx), P("FX_TAPE_CURVE"),   "Tape Curve",   "CURVE",   Unit::percent,
                        "Shape the deceleration, spin-up, or scratch depth curve.");
            addHelpKnob(E(FxChain::tapeStopFx), P("FX_TAPE_FLUTTER"), "Tape Flutter", "FLUTTER", Unit::percent,
                        "Add tape pitch wobble and warm high-frequency roll-off.").newRow = true;
            addHelpKnob(E(FxChain::tapeStopFx), P("FX_TAPE_MIX"),     "Tape Mix",     "MIX",     Unit::percent,
                        "Blend between dry signal and wet tape effect.");
            addHelpKnob(E(FxChain::tapeStopFx), P("FX_TAPE_GAIN"),    "Tape Gain",    "GAIN",    Unit::dB,
                        "Set Tape / Vinyl output trim level in dB.", KnobColourRole::gain);
        }

        // 2. Stutter
        {
            bindModeBox(1, FxChain::stutterFx, "FX_STUTTER_MODE", "Stutter Mode",
                        "Choose repeat, rising/falling pitch, reverse, or Drill stutter.",
                        FxChain::getStutterModeNames());
            addHelpKnob(E(FxChain::stutterFx), P("FX_STUTTER_RATE"),  "Stutter Rate",     "RATE",  Unit::percent,
                        "Set beat-synced slice length for stutter repeats.");
            addHelpKnob(E(FxChain::stutterFx), P("FX_STUTTER_GATE"),  "Stutter Gate",     "GATE",  Unit::percent,
                        "Set active gate length within each stutter slice.");
            addHelpKnob(E(FxChain::stutterFx), P("FX_STUTTER_PITCH"), "Stutter Pitch",    "PITCH", Unit::semitones,
                        "Transpose stutter repeat playback in semitones.").newRow = true;
            addHelpKnob(E(FxChain::stutterFx), P("FX_STUTTER_FDBK"),  "Stutter Feedback", "FDBK",  Unit::percent,
                        "Increase repeat count and sustain across stutter cycles.");
            addHelpKnob(E(FxChain::stutterFx), P("FX_STUTTER_MIX"),   "Stutter Mix",      "MIX",   Unit::percent,
                        "Blend between dry signal and stuttered repeats.");
            addHelpKnob(E(FxChain::stutterFx), P("FX_STUTTER_GAIN"),  "Stutter Gain",     "GAIN",  Unit::dB,
                        "Set Stutter output trim level in dB.", KnobColourRole::gain);
        }

        // 3. Grain
        {
            bindModeBox(2, FxChain::granularFx, "FX_GRAIN_MODE", "Grain Mode",
                        "Choose cloud, crystal reverse, stretch, octave, or shimmer 5th grains.",
                        FxChain::getGranularModeNames());
            addHelpKnob(E(FxChain::granularFx), P("FX_GRAIN_SIZE"),    "Grain Size",     "SIZE",    Unit::ms,
                        "Set individual grain window length in milliseconds.");
            addHelpKnob(E(FxChain::granularFx), P("FX_GRAIN_DENSITY"), "Grain Density",  "DENS",    Unit::percent,
                        "Set how frequently new overlapping grains spawn.");
            addHelpKnob(E(FxChain::granularFx), P("FX_GRAIN_PITCH"),   "Grain Pitch",    "PITCH",   Unit::semitones,
                        "Transpose grain playback pitch in semitones.");
            addHelpKnob(E(FxChain::granularFx), P("FX_GRAIN_SCATTER"), "Grain Scatter",  "SCAT",    Unit::percent,
                        "Randomise grain buffer lookback position and direction.").newRow = true;
            addHelpKnob(E(FxChain::granularFx), P("FX_GRAIN_FDBK"),    "Grain Feedback", "FDBK",    Unit::percent,
                        "Feed granular output back into the grain buffer.");
            addHelpKnob(E(FxChain::granularFx), P("FX_GRAIN_SPREAD"),  "Grain Spread",   "SPREAD",  Unit::percent,
                        "Pan spawned grains randomly across the stereo field.");
            addHelpKnob(E(FxChain::granularFx), P("FX_GRAIN_MIX"),     "Grain Mix",      "MIX",     Unit::percent,
                        "Blend between dry signal and granular cloud.");
            addHelpKnob(E(FxChain::granularFx), P("FX_GRAIN_GAIN"),    "Grain Gain",     "GAIN",    Unit::dB,
                        "Set Grain output trim level in dB.", KnobColourRole::gain);
        }

        // 4. Ring / Freq Mod
        {
            bindModeBox(3, FxChain::ringModFx, "FX_RING_MODE", "Ring / Freq Mod Mode",
                        "Choose sine ring mod, trash wavefold, frequency shift, AM, or dual.",
                        FxChain::getRingModModeNames());
            addHelpKnob(E(FxChain::ringModFx), P("FX_RING_FREQ"),   "Ring Frequency", "FREQ",   Unit::cutoff,
                        "Set modulator carrier oscillator frequency in Hz.");
            addHelpKnob(E(FxChain::ringModFx), P("FX_RING_SPREAD"), "Ring Spread",    "SPREAD", Unit::percent,
                        "Detune the right carrier frequency for stereo motion.");
            addHelpKnob(E(FxChain::ringModFx), P("FX_RING_DRIVE"),  "Ring Drive",     "DRIVE",  Unit::percent,
                        "Saturate the carrier or drive wavefolding intensity.").newRow = true;
            addHelpKnob(E(FxChain::ringModFx), P("FX_RING_TONE"),   "Ring Tone",      "TONE",   Unit::percent,
                        "Adjust the post-modulation low-pass tone filter.");
            addHelpKnob(E(FxChain::ringModFx), P("FX_RING_MIX"),    "Ring Mix",       "MIX",    Unit::percent,
                        "Blend between dry signal and ring-modulated signal.");
            addHelpKnob(E(FxChain::ringModFx), P("FX_RING_GAIN"),   "Ring Gain",      "GAIN",   Unit::dB,
                        "Set Ring / Freq Mod output trim level in dB.", KnobColourRole::gain);
        }

        // 5. Metallizer / Resonator
        {
            bindModeBox(4, FxChain::resonatorFx, "FX_RES_MODE", "Metallizer Mode",
                        "Choose positive/negative comb, minor/major chord, or Spectral mode.",
                        FxChain::getResonatorModeNames());
            addHelpKnob(E(FxChain::resonatorFx), P("FX_RES_PITCH"),  "Metallizer Pitch",  "PITCH",  Unit::cutoff,
                        "Set fundamental resonant tuning frequency in Hz.");
            addHelpKnob(E(FxChain::resonatorFx), P("FX_RES_DECAY"),  "Metallizer Decay",  "DECAY",  Unit::percent,
                        "Set resonator feedback decay time and metallic ring.");
            addHelpKnob(E(FxChain::resonatorFx), P("FX_RES_DAMP"),   "Metallizer Damp",   "DAMP",   Unit::percent,
                        "Dampen high frequencies inside the resonator loop.").newRow = true;
            addHelpKnob(E(FxChain::resonatorFx), P("FX_RES_SPREAD"), "Metallizer Spread", "SPREAD", Unit::percent,
                        "Detune right-channel resonators for stereo shimmer.");
            addHelpKnob(E(FxChain::resonatorFx), P("FX_RES_MIX"),    "Metallizer Mix",    "MIX",    Unit::percent,
                        "Blend between dry signal and resonator output.");
            addHelpKnob(E(FxChain::resonatorFx), P("FX_RES_GAIN"),   "Metallizer Gain",   "GAIN",   Unit::dB,
                        "Set Metallizer output trim level in dB.", KnobColourRole::gain);
        }

        // 6. Pitch / Micro
        {
            bindModeBox(5, FxChain::pitchFx, "FX_PITCH_MODE", "Pitch / Micro Mode",
                        "Choose pitch shift, micro widen, octaver, fifth, or detune.",
                        FxChain::getPitchModeNames());
            addHelpKnob(E(FxChain::pitchFx), P("FX_PITCH_SEMI"),  "Pitch Semitones", "SEMI",  Unit::semitones,
                        "Transpose pitch in semitones.");
            addHelpKnob(E(FxChain::pitchFx), P("FX_PITCH_FINE"),  "Pitch Fine",      "FINE",  Unit::cents,
                        "Fine-tune pitch or the micro-widen L/R detune in cents.");
            addHelpKnob(E(FxChain::pitchFx), P("FX_PITCH_DELAY"), "Pitch Delay",     "DELAY", Unit::ms,
                        "Set pitch-shifter window size and micro-delay in ms.").newRow = true;
            addHelpKnob(E(FxChain::pitchFx), P("FX_PITCH_FDBK"),  "Pitch Feedback",  "FDBK",  Unit::percent,
                        "Feed shifted signal back for cascading pitch climbs.");
            addHelpKnob(E(FxChain::pitchFx), P("FX_PITCH_MIX"),   "Pitch Mix",       "MIX",   Unit::percent,
                        "Blend between dry signal and pitch-shifted signal.");
            addHelpKnob(E(FxChain::pitchFx), P("FX_PITCH_GAIN"),  "Pitch Gain",      "GAIN",  Unit::dB,
                        "Set Pitch / Micro output trim level in dB.", KnobColourRole::gain);
        }

        // 7. Transient Isolator
        {
            bindModeBox(6, FxChain::transientFx, "FX_TRANS_MODE", "Transient Mode",
                        "Choose classic shaping, transient isolate, snap, or de-click mode.",
                        FxChain::getTransientModeNames());
            addHelpKnob(E(FxChain::transientFx), P("FX_TRANS_ATTACK"),  "Transient Attack",  "ATT",   Unit::bipolarPercent,
                        "Boost or attenuate the initial note attack transient.");
            addHelpKnob(E(FxChain::transientFx), P("FX_TRANS_SUSTAIN"), "Transient Sustain", "SUS",   Unit::bipolarPercent,
                        "Boost or attenuate the sustaining body after transients.");
            addHelpKnob(E(FxChain::transientFx), P("FX_TRANS_SENS"),    "Transient Sens",    "SENS",  Unit::percent,
                        "Adjust envelope detector speed for transient tracking.").newRow = true;
            addHelpKnob(E(FxChain::transientFx), P("FX_TRANS_DRIVE"),   "Transient Drive",   "DRIVE", Unit::percent,
                        "Add saturation after transient shaping for extra punch.");
            addHelpKnob(E(FxChain::transientFx), P("FX_TRANS_MIX"),     "Transient Mix",     "MIX",   Unit::percent,
                        "Blend between dry signal and transient-shaped signal.");
            addHelpKnob(E(FxChain::transientFx), P("FX_TRANS_GAIN"),    "Transient Gain",    "GAIN",  Unit::dB,
                        "Set Transient Isolator output trim level in dB.", KnobColourRole::gain);
        }

        // 8. Formant / Auto-Wah
        {
            bindModeBox(7, FxChain::formantFx, "FX_FORMANT_MODE", "Formant Mode",
                        "Choose vowel bank, talkbox, phaser comb, robot, or auto-wah filter.",
                        FxChain::getFormantModeNames());
            addHelpKnob(E(FxChain::formantFx), P("FX_FORMANT_VOWEL"), "Formant Vowel", "VOWEL", Unit::percent,
                        "Morph across A-E-I-O-U vowel formants or wah sweep.");
            addHelpKnob(E(FxChain::formantFx), P("FX_FORMANT_SHIFT"), "Formant Shift", "SHIFT", Unit::semitones,
                        "Shift all formant frequencies up or down in semitones.");
            addHelpKnob(E(FxChain::formantFx), P("FX_FORMANT_RES"),   "Formant Res",   "RES",   Unit::percent,
                        "Set resonance sharpness of the formant bandpass peaks.").newRow = true;
            addHelpKnob(E(FxChain::formantFx), P("FX_FORMANT_ENV"),   "Formant Env",   "ENV",   Unit::bipolarPercent,
                        "Modulate vowel or wah position from input loudness.");
            addHelpKnob(E(FxChain::formantFx), P("FX_FORMANT_MIX"),   "Formant Mix",   "MIX",   Unit::percent,
                        "Blend between dry signal and formant filter.");
            addHelpKnob(E(FxChain::formantFx), P("FX_FORMANT_GAIN"),  "Formant Gain",  "GAIN",  Unit::dB,
                        "Set Formant / Wah output trim level in dB.", KnobColourRole::gain);
        }
    }

    for (int slot = 0; slot < FxChain::numSlots; ++slot)
        slotRaw[(size_t) slot] = apvts.getRawParameterValue("FX_SLOT_" + juce::String(slot + 1));
    for (int effect = 0; effect < FxChain::numRackIds; ++effect)
        if (const char* id = kEnableIds[(size_t) FxChain::typeOfRackId(effect)]; id != nullptr)
            enableRaw[(size_t) effect] = apvts.getRawParameterValue(bankParamId(id, FxChain::bankOfRackId(effect)));

    order = readOrder();
    refreshSlotBoxes();
    updateReadouts();
    startTimerHz(30);
}

//==============================================================================
float FxComponent::value(const char* paramId) const
{
    const auto* raw = valueBank == 0 ? apvts.getRawParameterValue(paramId)
                                     : apvts.getRawParameterValue(bankParamId(paramId, valueBank));
    return raw != nullptr ? raw->load() : 0.0f;
}

bool FxComponent::isOn(int effect) const
{
    if (! isEffect(effect))
        return false;
    const auto* raw = enableRaw[(size_t) effect];
    return raw != nullptr && raw->load() >= 0.5f;
}

bool FxComponent::isInRack(int effect) const
{
    if (! isEffect(effect))
        return false;
    for (const int placed : order)
        if (placed == effect)
            return true;
    return false;
}

FxComponent::Order FxComponent::readOrder() const
{
    // Same rule as the audio chain: an effect named twice only counts the first time.
    Order result {};
    std::array<bool, FxChain::numRackIds> used {};
    for (int slot = 0; slot < FxChain::numSlots; ++slot)
    {
        const auto* raw = slotRaw[(size_t) slot];
        const int effect = raw != nullptr ? (int) raw->load() : (int) FxChain::emptySlot;
        if (isEffect(effect) && ! used[(size_t) effect])
        {
            used[(size_t) effect] = true;
            result[(size_t) slot] = effect;
        }
        else
        {
            result[(size_t) slot] = FxChain::emptySlot;
        }
    }
    return result;
}

void FxComponent::writeOrder(const Order& newOrder)
{
    for (int slot = 0; slot < FxChain::numSlots; ++slot)
        if (auto* param = apvts.getParameter("FX_SLOT_" + juce::String(slot + 1)))
        {
            const float target = param->convertTo0to1((float) newOrder[(size_t) slot]);
            if (std::abs(param->getValue() - target) < 1.0e-6f)
                continue;
            param->beginChangeGesture();
            param->setValueNotifyingHost(target);
            param->endChangeGesture();
        }
}

void FxComponent::refreshSlotBoxes()
{
    const auto names = FxChain::getEffectNames();
    for (int slot = 0; slot < FxChain::numSlots; ++slot)
    {
        auto& box = slots[(size_t) slot].typeBox;
        const int current = order[(size_t) slot];
        box.clear(juce::dontSendNotification);
        for (int type = 0; type < FxChain::numEffects; ++type)
        {
            if (! FxChain::isRealEffect(type))
                continue;
            const int id = rackIdForType(order, slot, type);
            auto label = names[type];
            const auto other = std::find(order.begin(), order.end(), id);
            if (id != current && other != order.end())
                label += "  (slot " + juce::String((int) std::distance(order.begin(), other) + 1) + ")";
            box.addItem(label, type + 1);
        }
        box.addSeparator();
        box.addItem(names[FxChain::emptySlot], FxChain::emptySlot + 1);
        box.setSelectedId(FxChain::typeOfRackId(current) + 1, juce::dontSendNotification);
    }
}

void FxComponent::slotChosen(int slot)
{
    const int id = slots[(size_t) slot].typeBox.getSelectedId();
    if (id <= 0)
        return;

    auto newOrder = readOrder();
    const int type = id - 1;
    const int chosen = type == FxChain::emptySlot ? type : rackIdForType(newOrder, slot, type);
    if (chosen == newOrder[(size_t) slot])
        return;

    // Replace: the slot gets the new type. If that type sat in another slot, the two trade places;
    // otherwise the old one leaves the rack. Nothing else moves.
    for (int other = 0; other < FxChain::numSlots; ++other)
        if (other != slot && isEffect(chosen) && newOrder[(size_t) other] == chosen)
            newOrder[(size_t) other] = newOrder[(size_t) slot];
    newOrder[(size_t) slot] = chosen;
    writeOrder(newOrder);

    if (isEffect(chosen))
        if (auto* enable = apvts.getParameter(bankParamId(kEnableIds[(size_t) FxChain::typeOfRackId(chosen)], FxChain::bankOfRackId(chosen)));
            enable != nullptr && enable->getValue() < 0.5f)
        {
            enable->beginChangeGesture();
            enable->setValueNotifyingHost(1.0f);
            enable->endChangeGesture();
        }
}

// Takes the card out of its slot and puts it in at the target; the cards in between close the gap.
void FxComponent::moveSlot(int from, int to)
{
    if (from == to || ! juce::isPositiveAndBelow(from, (int) FxChain::numSlots)
        || ! juce::isPositiveAndBelow(to, (int) FxChain::numSlots))
        return;

    auto newOrder = order;
    const int moved = newOrder[(size_t) from];
    const int step = to > from ? 1 : -1;
    for (int slot = from; slot != to; slot += step)
        newOrder[(size_t) slot] = newOrder[(size_t) (slot + step)];
    newOrder[(size_t) to] = moved;
    writeOrder(newOrder);
}

int FxComponent::gripSlotAt(juce::Point<int> position) const
{
    for (int slot = 0; slot < FxChain::numSlots; ++slot)
        if (isEffect(order[(size_t) slot]) && slots[(size_t) slot].grip.expanded(2).contains(position))
            return slot;
    return -1;
}

int FxComponent::slotAtX(int x) const
{
    int nearest = 0;
    for (int slot = 1; slot < FxChain::numSlots; ++slot)
        if (std::abs(slots[(size_t) slot].bounds.getCentreX() - x) < std::abs(slots[(size_t) nearest].bounds.getCentreX() - x))
            nearest = slot;
    return nearest;
}

void FxComponent::mouseMove(const juce::MouseEvent& event)
{
    setMouseCursor(gripSlotAt(event.getPosition()) >= 0 ? juce::MouseCursor::DraggingHandCursor
                                                        : juce::MouseCursor::NormalCursor);
}

void FxComponent::mouseExit(const juce::MouseEvent&)
{
    setMouseCursor(juce::MouseCursor::NormalCursor);
}

void FxComponent::mouseDown(const juce::MouseEvent& event)
{
    dragSlot = event.mods.isPopupMenu() ? -1 : gripSlotAt(event.getPosition());
    dragTarget = dragSlot;
    if (dragSlot >= 0)
        repaint();
}

void FxComponent::mouseDrag(const juce::MouseEvent& event)
{
    if (dragSlot < 0)
        return;
    if (const int target = slotAtX(event.getPosition().x); target != dragTarget)
    {
        dragTarget = target;
        repaint();
    }
}

void FxComponent::mouseUp(const juce::MouseEvent&)
{
    if (dragSlot < 0)
        return;
    const int from = dragSlot, to = dragTarget;
    dragSlot = dragTarget = -1;
    moveSlot(from, to);
    repaint();
}

juce::String FxComponent::getTooltip()
{
    const auto pos = getMouseXYRelative();
    if (gripSlotAt(pos) >= 0)
        return "Drag to move this effect to another slot in the chain";

    const auto effectNames = FxChain::getEffectNames();
    for (int slot = 0; slot < FxChain::numSlots; ++slot)
    {
        const int effect = order[(size_t) slot];
        if (isEffect(effect))
        {
            if (effects[(size_t) effect].vis.contains(pos))
                return effectNames[FxChain::typeOfRackId(effect)]
                       + " live visualiser  //  Shows the current effect response and signal level.";
        }
        else if (slots[(size_t) slot].bounds.contains(pos))
        {
            return "Empty FX slot  //  Choose an effect from the slot title menu above to insert it here.";
        }
    }
    return {};
}

// SYNC button and division list for an effect with a RATE knob; they share one row under the display
void FxComponent::setupRateSync(int bank, int index, int effectType, const juce::String& prefix, const juce::String& name,
                                Knob& rateKnob, juce::Colour accent, bool keepSelectorRows)
{
    auto& rate = banks[(size_t) bank].rateSync[(size_t) index];
    const auto id = [bank, &prefix] (const char* suffix) { return bankParamId((prefix + suffix).toRawUTF8(), bank); };
    rate.rateKnob = &rateKnob;
    setupToggle(rate.sync, rate.syncAtt, id("_SYNC"), "SYNC", accent);
    rate.sync.setTitle(name + " Tempo Sync");
    rate.sync.setTooltip("On: the rate follows the tempo at the chosen division. Off: RATE in Hz.");
    rate.sync.onStateChange = [this] { resized(); repaint(); };

    MusicalTime::populateGroupedComboBox(rate.division);
    rate.division.setTitle(name + " Division");
    rate.division.setTooltip("Choose the tempo-synced LFO division when SYNC is active.");
    rate.division.getProperties().set("compactComboFont", true);
    addAndMakeVisible(rate.division);
    rate.divisionAtt = MusicalTime::attachGroupedComboBox(apvts, id("_DIVISION"), rate.division);

    auto& rows = effects[(size_t) (effectType + bank * FxChain::numEffects)].selectorRows;
    if (! keepSelectorRows)
        rows.clear();
    rows.push_back({ &rate.sync, &rate.division });
}

void FxComponent::timerCallback()
{
    // Follow the rack order (presets, undo and automation can change it)
    const auto current = readOrder();
    if (current != order)
    {
        order = current;
        refreshSlotBoxes();
        resized();
        repaint();
    }

    if (isShowing())
        stepDisplays();
}

void FxComponent::stepDisplays()
{
    // The displays follow the shared frame rate (lower in ECO); the animation keeps its real-time speed.
    // Only an effect that is ON (and in a slot) has anything to animate or meter: an OFF effect and an empty
    // slot are static, and a rack with nothing running and no level falling asks for no repaint at all.
    if (! UiFrameRate::tick(frameTick))
        return;

    std::array<bool, FxChain::numRackIds> placed {};
    for (const int effect : order)
        if (isEffect(effect))
            placed[(size_t) effect] = true;

    bool animating = false;
    for (int effect = 0; effect < FxChain::numRackIds; ++effect)
    {
        auto& smoothed = smoothedLevels[(size_t) effect];
        const float before = smoothed;
        const bool running = placed[(size_t) effect] && isOn(effect);
        if (running)
        {
            const float level = getLevel ? getLevel(effect) : 0.0f;
            smoothed = level > smoothed ? level : smoothed * 0.86f;
            if (smoothed < 1.0e-5f)
                smoothed = 0.0f;
            animating = animating || smoothed > 0.0f || before > 0.0f;
        }
        else
            smoothed = 0.0f;

        // Redraw while signal passes (meter, animation) or the meter is falling; once when the meter is cleared
        if (placed[(size_t) effect] && (smoothed > 0.0f || before > 0.0f))
            requestRepaint(effects[(size_t) effect].vis);
    }
    if (animating)
        animTime += 1.0f / (float) UiFrameRate::framesPerSecond(30);
}

//==============================================================================
void FxComponent::styleToggle(juce::TextButton& btn, juce::Colour accent)
{
    btn.setColour(juce::TextButton::buttonColourId, SynthUi::control);
    btn.setColour(juce::TextButton::buttonOnColourId, accent.withAlpha(0.28f));
    btn.setColour(juce::TextButton::textColourOffId, SynthUi::textMuted);
    btn.setColour(juce::TextButton::textColourOnId,
                  SynthUi::isLightTheme ? accent.darker(0.35f) : accent.brighter(0.25f));
}

void FxComponent::styleKnob(Knob& k)
{
    const auto accent = k.isGain ? SynthUi::text
                                 : (k.isAccent ? SynthUi::accent : effectColour(k.effectType));
    k.slider.setColour(juce::Slider::rotarySliderFillColourId, accent);
    k.slider.setColour(juce::Slider::thumbColourId, accent);
    k.label.setColour(juce::Label::textColourId, SynthUi::textMuted);
}

void FxComponent::applyTheme()
{
    for (int effect = 0; effect < FxChain::numRackIds; ++effect)
    {
        if (FxChain::isRealEffect(FxChain::typeOfRackId(effect)))
            styleToggle(effects[(size_t) effect].enable, effectColour(effect));
    }

    const auto delayCol = effectColour(FxChain::delayFx);
    const auto reverbCol = effectColour(FxChain::reverbFx);
    static constexpr std::array<int, 4> rateEffects {
        FxChain::chorusFx, FxChain::phaserFx, FxChain::flangerFx, FxChain::tremoloFx
    };

    for (auto& b : banks)
    {
        styleToggle(b.delaySync, delayCol);
        styleToggle(b.delayPingPong, delayCol);
        styleToggle(b.delayLink, delayCol);
        styleToggle(b.reverbPingPong, reverbCol);
        styleToggle(b.reverbFreeze, SynthUi::accent);
        for (size_t i = 0; i < b.rateSync.size(); ++i)
            styleToggle(b.rateSync[i].sync, effectColour(rateEffects[i]));

        const auto markCol = SynthUi::isLightTheme ? delayCol.darker(0.35f) : delayCol.brighter(0.3f);
        b.delayLeftMark.setColour(juce::Label::textColourId, markCol);
        b.delayRightMark.setColour(juce::Label::textColourId, markCol);
    }

    for (const auto& knob : knobStore)
        styleKnob(*knob);

    repaint();
}

void FxComponent::setupToggle(juce::TextButton& btn,
                              std::unique_ptr<ButtonAttachment>& att,
                              const juce::String& paramId,
                              const juce::String& text,
                              juce::Colour accent)
{
    btn.setButtonText(text);
    btn.setClickingTogglesState(true);
    if (auto* parameter = apvts.getParameter(paramId))
        btn.setTitle(parameter->getName(100));
    btn.getProperties().set("mapButton", true);
    styleToggle(btn, accent);
    btn.onStateChange = [this] { repaint(); };
    addAndMakeVisible(btn);
    if (apvts.getParameter(paramId) != nullptr)
        att = std::make_unique<ButtonAttachment>(apvts, paramId, btn);
}

FxComponent::Knob& FxComponent::addKnob(int effect,
                                        const juce::String& paramId,
                                        const juce::String& title,
                                        const juce::String& shortName,
                                        Unit unit,
                                        KnobColourRole colourRole)
{
    auto& k = *knobStore.emplace_back(std::make_unique<Knob>());
    k.shortName = shortName;
    k.unit = unit;
    k.effectType = FxChain::typeOfRackId(effect);
    k.isGain = colourRole == KnobColourRole::gain;
    k.isAccent = colourRole == KnobColourRole::accent;

    k.slider.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    k.slider.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    k.slider.setName(title);
    k.slider.setTitle(title);
    k.slider.setTooltip(title);
    k.slider.setDescription(paramId);
    addAndMakeVisible(k.slider);

    k.label.setJustificationType(juce::Justification::centred);
    k.label.setTitle(title);
    k.label.setTooltip(title);
    k.label.setFont(juce::FontOptions(15.0f));
    k.label.setMinimumHorizontalScale(0.55f);
    k.label.getProperties().set("stackedReadout", true);
    k.label.getProperties().set("shortName", shortName);
    addAndMakeVisible(k.label);

    styleKnob(k);

    if (apvts.getParameter(paramId) != nullptr)
        k.attachment = std::make_unique<SliderAttachment>(apvts, paramId, k.slider);

    k.slider.onValueChange = [this] { updateReadouts(); repaint(); };
    effects[(size_t) effect].knobs.push_back(&k);
    return k;
}

void FxComponent::updateReadouts()
{
    for (const auto& knob : knobStore)
    {
        const double v = knob->slider.getValue();
        juce::String text;
        switch (knob->unit)
        {
            case Unit::percent:        text = juce::String(juce::roundToInt(v * 100.0)) + "%"; break;
            case Unit::bipolarPercent: text = (v > 0.004 ? "+" : "") + juce::String(juce::roundToInt(v * 100.0)) + "%"; break;
            case Unit::hertz:          text = juce::String(juce::roundToInt(v)) + "Hz"; break;
            case Unit::rate:           text = juce::String(v, 2) + "Hz"; break;
            case Unit::cutoff:         text = v >= 1000.0 ? juce::String(v / 1000.0, 1) + "k" : juce::String(juce::roundToInt(v)); break;
            case Unit::ms:             text = (v < 10.0 ? juce::String(v, 1) : juce::String(juce::roundToInt(v))) + "ms"; break;
            case Unit::dB:             text = (v > 0.04 ? "+" : "") + juce::String(v, 1) + "dB"; break;
            case Unit::ratio:          text = juce::String(v, 1) + ":1"; break;
            case Unit::cents:          text = juce::String(v, 1) + "ct"; break;
            case Unit::semitones:      text = (v > 0.0f ? "+" : "") + juce::String(v, std::abs(v - std::round(v)) > 0.05f ? 1 : 0) + "st"; break;
            case Unit::bits:           text = juce::String(v, 1) + "bit"; break;
        }
        knob->label.setText(text + "\n" + knob->shortName, juce::dontSendNotification);
    }
}

bool FxComponent::hiddenByMode(const juce::Component* component) const
{
    // The delay shows either its free TIME knob or the tempo division, never both
    for (const auto& bank : banks)
    {
        const bool synced = bank.delaySync.getToggleState();
        const bool linked = bank.delayLink.getToggleState();
        const int delayMode = bank.delayModeBox.getSelectedId() - 1;
        const auto isKnob = [component] (const Knob* knob) { return knob != nullptr && (component == &knob->slider || component == &knob->label); };
        if (isKnob(bank.delayFilterKnob) || isKnob(bank.delayResKnob))
            return delayMode != FxChain::delayFiltered;
        if (isKnob(bank.delayLoCutKnob) || isKnob(bank.delayHiCutKnob))
            return delayMode == FxChain::delayFiltered;
        // L-C-R runs on one time and Swing is always a ping-pong: the switches that do nothing are put away
        if (component == &bank.delayLink)
            return delayMode == FxChain::delayLcr;
        if (component == &bank.delayPingPong)
            return delayMode == FxChain::delayLcr || delayMode == FxChain::delaySwing;
        if (component == &bank.delayDivisionBoxR || component == &bank.delayLeftMark || component == &bank.delayRightMark)
            return ! synced || linked || delayMode == FxChain::delayLcr;
        if (bank.delayTimeKnobR != nullptr && (component == &bank.delayTimeKnobR->slider || component == &bank.delayTimeKnobR->label))
            return synced || linked || delayMode == FxChain::delayLcr;
        for (const auto& rate : bank.rateSync)
        {
            if (component == &rate.division)
                return ! rate.sync.getToggleState();
            if (rate.rateKnob != nullptr && (component == &rate.rateKnob->slider || component == &rate.rateKnob->label))
                return rate.sync.getToggleState();
        }
        if (component == &bank.delayDivisionBox)
            return ! synced;
        if (bank.delayTimeKnob != nullptr && (component == &bank.delayTimeKnob->slider || component == &bank.delayTimeKnob->label))
            return synced;
    }
    return false;
}

//==============================================================================
void FxComponent::paintLevelMeter(juce::Graphics& g, juce::Rectangle<float> area, int effect, juce::Colour colour)
{
    // Slim live meter on the right edge of each display: the signal leaving that effect, after its GAIN
    auto meter = area.reduced(3.0f).removeFromRight(4.0f);
    g.setColour(SynthUi::oledControl);
    g.fillRect(meter);
    if (! isOn(effect))
        return;   // an effect that is off has no level to show

    const float db = juce::Decibels::gainToDecibels(juce::jmax(1.0e-4f, smoothedLevels[(size_t) effect]), -48.0f);
    const float norm = juce::jlimit(0.0f, 1.0f, (db + 48.0f) / 51.0f);
    if (norm > 0.01f)
    {
        g.setColour(db > -1.0f ? SynthUi::coral : colour.brighter(0.2f));
        g.fillRect(meter.withTop(meter.getBottom() - meter.getHeight() * norm));
    }
}

void FxComponent::paintFilterCurve(juce::Graphics& g, juce::Rectangle<float> area, float loCutHz, float hiCutHz,
                                   juce::Colour colour, float alpha)
{
    // Combined response of the low cut and high cut, 20 Hz - 20 kHz on a log axis, 0 to -24 dB
    constexpr float minHz = 20.0f, maxHz = 20000.0f;
    juce::Path response;
    for (int i = 0; i <= 64; ++i)
    {
        const float t = (float) i / 64.0f;
        const float hz = juce::mapToLog10(t, minHz, maxHz);
        float gain = 1.0f / std::sqrt(1.0f + (hz / hiCutHz) * (hz / hiCutHz));
        if (loCutHz > 21.0f)
        {
            const float r = hz / loCutHz;
            gain *= r / std::sqrt(1.0f + r * r);
        }
        const float db = juce::jlimit(-24.0f, 0.0f, juce::Decibels::gainToDecibels(gain, -24.0f));
        const float x = area.getX() + t * area.getWidth();
        const float y = juce::jmap(db, -24.0f, 0.0f, area.getBottom(), area.getY() + 3.0f);
        if (i == 0) response.startNewSubPath(x, y);
        else        response.lineTo(x, y);
    }

    auto fill = response;
    fill.lineTo(area.getRight(), area.getBottom());
    fill.lineTo(area.getX(), area.getBottom());
    fill.closeSubPath();
    g.setColour(colour.withAlpha(0.10f * alpha));
    g.fillPath(fill);
    g.setColour(colour.withAlpha(0.85f * alpha));
    g.strokePath(response, juce::PathStrokeType(1.2f));
}

// The rack filter's real magnitude response: the same curve the voice filters draw
void FxComponent::paintRackFilterVisual(juce::Graphics& g, juce::Rectangle<float> inner, juce::Colour colour, float alpha)
{
    const auto model = FxChain::filterModelForType((int) value("FX_FILTER_TYPE"));
    const int slope = (int) value("FX_FILTER_SLOPE");
    const float cutoff = value("FX_FILTER_CUTOFF");
    const float resonance = FxChain::filterResonanceForKnob(value("FX_FILTER_RES"));
    const float fat = value("FX_FILTER_FAT");
    constexpr float topDb = 18.0f, bottomDb = -42.0f;

    juce::Path response;
    for (int i = 0; i <= 96; ++i)
    {
        const float t = (float) i / 96.0f;
        const float hz = juce::mapToLog10(t, 20.0f, 20000.0f);
        const float db = juce::jlimit(bottomDb, topDb,
                                      MultiFilter::computeVisualResponseDb(model, slope, cutoff, resonance, fat, hz));
        const float x = inner.getX() + t * inner.getWidth();
        const float y = juce::jmap(db, bottomDb, topDb, inner.getBottom(), inner.getY() + 2.0f);
        if (i == 0) response.startNewSubPath(x, y);
        else        response.lineTo(x, y);
    }

    auto fill = response;
    fill.lineTo(inner.getRight(), inner.getBottom());
    fill.lineTo(inner.getX(), inner.getBottom());
    fill.closeSubPath();
    g.setColour(colour.withAlpha(0.10f * alpha));
    g.fillPath(fill);
    g.setColour(colour.withAlpha(0.85f * alpha));
    g.strokePath(response, juce::PathStrokeType(1.2f));
}

void FxComponent::paintVisual(juce::Graphics& g, int effect)
{
    const auto area = effects[(size_t) effect].vis.toFloat();
    if (area.isEmpty())
        return;

    const bool on = isOn(effect);
    const auto colour = effectColour(effect);
    SynthUi::drawOledScreen(g, area, 5.0f, on ? colour.withAlpha(0.45f) : SynthUi::edge.withAlpha(0.35f));

    auto inner = area.reduced(7.0f, 6.0f);
    inner.removeFromRight(6.0f); // room for the level meter
    const float alpha = on ? 1.0f : 0.30f;
    drawTime = on ? animTime : 0.0f;   // an OFF effect is a still picture

    {
        juce::Graphics::ScopedSaveState clip(g);
        g.reduceClipRegion(area.reduced(1.0f).toNearestInt());
        // The display code reads its parameters through value(), which follows this effect's bank
        valueBank = FxChain::bankOfRackId(effect);
        switch (FxChain::typeOfRackId(effect))
        {
            case FxChain::distortion:   paintDistVisual(g, inner, alpha); break;
            case FxChain::chorusFx:     paintChorusVisual(g, inner, alpha); break;
            case FxChain::delayFx:      paintDelayVisual(g, inner, alpha); break;
            case FxChain::reverbFx:     paintReverbVisual(g, inner, alpha); break;
            case FxChain::phaserFx:     paintPhaserVisual(g, inner, alpha); break;
            case FxChain::flangerFx:    paintFlangerVisual(g, inner, alpha); break;
            case FxChain::compressorFx: paintCompVisual(g, inner, alpha); break;
            case FxChain::eqFx:         paintEqVisual(g, inner, alpha); break;
            case FxChain::crushFx:      paintCrushVisual(g, inner, alpha); break;
            case FxChain::tremoloFx:    paintTremVisual(g, inner, alpha); break;
            case FxChain::filterFx:     paintRackFilterVisual(g, inner, colour, alpha); break;
            case FxChain::tapeStopFx:
            case FxChain::stutterFx:
            case FxChain::granularFx:
            case FxChain::ringModFx:
            case FxChain::resonatorFx:
            case FxChain::pitchFx:
            case FxChain::transientFx:
            case FxChain::formantFx:
                paintCreativeFxVisual(g, FxChain::typeOfRackId(effect), inner, colour, alpha);
                break;
            default: break;
        }
        valueBank = 0;
    }
    paintLevelMeter(g, area, effect, FxChain::typeOfRackId(effect) == FxChain::compressorFx ? SynthUi::oledText : colour);
}

void FxComponent::paintDistVisual(juce::Graphics& g, juce::Rectangle<float> inner, float alpha)
{
    g.setColour(SynthUi::oledGrid.withAlpha(0.3f));
    g.drawHorizontalLine(juce::roundToInt(inner.getCentreY()), inner.getX(), inner.getRight());
    g.drawVerticalLine(juce::roundToInt(inner.getCentreX()), inner.getY(), inner.getBottom());

    // The real transfer curve of the shaper
    const auto shape = FxChain::DistortionShape::make((int) value("FX_DIST_TYPE"), value("FX_DIST_DRIVE"), value("FX_DIST_BIAS"));
    const auto pointFor = [&](float xIn)
    {
        const float yOut = juce::jlimit(-1.0f, 1.0f, shape.process(xIn));
        return juce::Point<float>(inner.getX() + (xIn * 0.5f + 0.5f) * inner.getWidth(),
                                  juce::jmap(yOut, -1.0f, 1.0f, inner.getBottom(), inner.getY()));
    };

    juce::Path curve;
    for (int i = 0; i <= 96; ++i)
    {
        const auto p = pointFor((float) i / 48.0f - 1.0f);
        if (i == 0) curve.startNewSubPath(p);
        else        curve.lineTo(p);
    }
    strokeTrace(g, curve, SynthUi::coral, alpha);

    // Live signal: how far along the curve the signal is currently reaching
    const float reach = juce::jlimit(0.0f, 1.0f, liveLevel(FxChain::distortion));
    if (alpha > 0.5f && reach > 0.01f)
    {
        g.setColour(SynthUi::oledActiveText.withAlpha(0.9f));
        for (const float xIn : { -reach, reach })
        {
            const auto p = pointFor(xIn);
            g.fillEllipse(p.x - 2.5f, p.y - 2.5f, 5.0f, 5.0f);
        }
    }
}

void FxComponent::paintChorusVisual(juce::Graphics& g, juce::Rectangle<float> inner, float alpha)
{
    const float depth = value("FX_CHORUS_DEPTH");
    const float rate = value("FX_CHORUS_RATE");
    const float midY = inner.getCentreY();
    const float amp = inner.getHeight() * (0.18f + 0.28f * depth);
    const float cycles = 1.0f + rate * 0.45f;

    // One trace per modulated line of the chosen mode
    const int voices = FxChain::chorusVoicesForMode((int) value("FX_CHORUS_MODE"));
    for (int voice = 0; voice < voices; ++voice)
    {
        juce::Path wave;
        const float phaseShift = (float) voice * juce::MathConstants<float>::twoPi / (float) voices + drawTime * rate * 1.5f;
        for (int i = 0; i <= 64; ++i)
        {
            const float t = (float) i / 64.0f;
            const float px = inner.getX() + t * inner.getWidth();
            const float py = midY - std::sin(t * juce::MathConstants<float>::twoPi * cycles + phaseShift) * amp;
            if (i == 0) wave.startNewSubPath(px, py);
            else        wave.lineTo(px, py);
        }
        const auto col = voice == 0 ? SynthUi::accent : (voice == 1 ? SynthUi::violet : SynthUi::emerald);
        g.setColour(col.withAlpha((voice == 0 ? 0.9f : 0.55f) * alpha));
        g.strokePath(wave, juce::PathStrokeType(voice == 0 ? 1.8f : 1.2f));
    }
}

void FxComponent::paintDelayVisual(juce::Graphics& g, juce::Rectangle<float> inner, float alpha)
{
    const float fb = value("FX_DELAY_FEEDBACK");
    const bool pp = value("FX_DELAY_PINGPONG") >= 0.5f;
    const float hiCut = juce::jmax(200.0f, value("FX_DELAY_HICUT"));

    // The two feedback filters, drawn as one response curve behind the repeats
    paintFilterCurve(g, inner, value("FX_DELAY_LOCUT"), hiCut, SynthUi::accent, alpha);

    // Repeats: each tap is darker than the last because it has been through the filters again.
    const float live = juce::jlimit(0.0f, 1.0f, liveLevel(FxChain::delayFx) * 1.6f);
    const float hiDarkening = juce::jmap(juce::jlimit(0.0f, 1.0f, juce::mapFromLog10(hiCut, 500.0f, 20000.0f)), 0.55f, 0.95f);
    const float midY = inner.getCentreY();
    constexpr int taps = 6;
    float gain = 1.0f;
    float brightness = 1.0f;
    for (int t = 0; t < taps; ++t)
    {
        const bool isRight = pp && (t % 2 == 1);
        const float stereoShift = (isRight ? 1.0f : -1.0f) * value("FX_DELAY_STEREO") * 5.0f;
        const float x = juce::jlimit(inner.getX() + 3.0f, inner.getRight() - 3.0f,
                                     inner.getX() + 5.0f + (float) t / (float) (taps - 1) * (inner.getWidth() - 10.0f) + stereoShift);
        const float h = gain * inner.getHeight() * 0.42f;
        const auto col = isRight ? SynthUi::violet : SynthUi::amber;

        g.setColour(col.withAlpha(alpha * brightness * (0.30f + 0.25f * gain + 0.45f * live)));
        if (isRight)
            g.fillRect(x - 2.5f, midY, 5.0f, h);
        else
            g.fillRect(x - 2.5f, midY - h, 5.0f, h);

        gain *= juce::jmax(0.18f, fb);
        brightness *= hiDarkening;
    }
}

void FxComponent::paintReverbVisual(juce::Graphics& g, juce::Rectangle<float> inner, float alpha)
{
    const float size = value("FX_REVERB_SIZE");
    const float damp = value("FX_REVERB_DAMP");
    const float live = juce::jlimit(0.0f, 1.0f, liveLevel(FxChain::reverbFx) * 1.6f);

    // Wet EQ response behind the decay tail
    paintFilterCurve(g, inner, value("FX_REVERB_LOCUT"), juce::jmax(200.0f, value("FX_REVERB_HICUT")), SynthUi::accent, alpha);

    // Pre-delay shows as a gap between the dry tick and the start of the tail
    const float preGap = value("FX_REVERB_PREDELAY") / 250.0f * inner.getWidth() * 0.35f;
    g.setColour(SynthUi::oledText.withAlpha(0.55f * alpha));
    g.drawVerticalLine(juce::roundToInt(inner.getX()), inner.getY() + inner.getHeight() * 0.25f, inner.getBottom());
    inner.removeFromLeft(preGap);

    juce::Path env;
    env.startNewSubPath(inner.getX(), inner.getBottom());
    const float decayRate = value("FX_REVERB_FREEZE") >= 0.5f ? 0.05f : juce::jmap(size, 0.0f, 1.0f, 6.5f, 1.4f);

    for (int i = 0; i <= 64; ++i)
    {
        const float t = (float) i / 64.0f;
        const float tail = std::exp(-t * decayRate);
        const float shimmer = 1.0f - (1.0f - damp) * 0.14f * std::sin(t * 42.0f);
        env.lineTo(inner.getX() + t * inner.getWidth(), inner.getBottom() - tail * shimmer * inner.getHeight() * 0.90f);
    }

    auto fill = env;
    fill.lineTo(inner.getRight(), inner.getBottom());
    fill.closeSubPath();

    g.setGradientFill(juce::ColourGradient(SynthUi::violet.withAlpha((0.22f + 0.40f * live) * alpha), inner.getX(), inner.getY(),
                                           SynthUi::violet.withAlpha(0.03f * alpha), inner.getRight(), inner.getBottom(), true));
    g.fillPath(fill);
    g.setColour(SynthUi::violet.brighter(0.2f).withAlpha(alpha));
    g.strokePath(env, juce::PathStrokeType(1.7f));
}

void FxComponent::paintPhaserVisual(juce::Graphics& g, juce::Rectangle<float> inner, float alpha)
{
    // Notches sweeping around the centre frequency (log axis, 50 Hz - 16 kHz)
    constexpr float minHz = 50.0f, maxHz = 16000.0f;
    const float depth = value("FX_PHASER_DEPTH");
    const float mix = value("FX_PHASER_MIX");
    const float sweep = std::sin(drawTime * value("FX_PHASER_RATE") * juce::MathConstants<float>::twoPi) * depth * 1.4f;
    const float centre = juce::jlimit(minHz, maxHz, value("FX_PHASER_FREQ") * std::pow(2.0f, sweep));
    const float sharpness = 5.0f + std::abs(value("FX_PHASER_FDBK")) * 22.0f;

    juce::Path response;
    for (int i = 0; i <= 96; ++i)
    {
        const float t = (float) i / 96.0f;
        const float hz = juce::mapToLog10(t, minHz, maxHz);
        float gain = 1.0f;
        for (const float ratio : { 0.42f, 1.0f, 2.4f })
        {
            const float octaves = std::log2(hz / (centre * ratio));
            gain *= 1.0f - mix * 1.7f * juce::jmin(0.55f, std::exp(-octaves * octaves * sharpness));
        }
        const float y = juce::jmap(juce::jlimit(0.0f, 1.0f, gain), 0.0f, 1.0f, inner.getBottom() - 2.0f, inner.getY() + 4.0f);
        const float x = inner.getX() + t * inner.getWidth();
        if (i == 0) response.startNewSubPath(x, y);
        else        response.lineTo(x, y);
    }
    strokeTrace(g, response, effectColour(FxChain::phaserFx), alpha);
}

void FxComponent::paintFlangerVisual(juce::Graphics& g, juce::Rectangle<float> inner, float alpha)
{
    // Comb teeth that open and close as the short delay is modulated
    const float depth = value("FX_FLANGER_DEPTH");
    const float mix = value("FX_FLANGER_MIX");
    const float feedback = std::abs(value("FX_FLANGER_FDBK"));
    const float sweep = std::sin(drawTime * value("FX_FLANGER_RATE") * juce::MathConstants<float>::twoPi);
    const float teeth = 4.0f + depth * 3.0f * (1.0f + sweep);

    juce::Path response;
    for (int i = 0; i <= 120; ++i)
    {
        const float t = (float) i / 120.0f;
        float comb = 0.5f + 0.5f * std::cos(t * juce::MathConstants<float>::twoPi * teeth);
        comb = std::pow(comb, 1.0f + feedback * 3.0f);
        const float gain = 1.0f - mix * (1.0f - comb);
        const float y = juce::jmap(gain, 0.0f, 1.0f, inner.getBottom() - 2.0f, inner.getY() + 4.0f);
        const float x = inner.getX() + t * inner.getWidth();
        if (i == 0) response.startNewSubPath(x, y);
        else        response.lineTo(x, y);
    }
    strokeTrace(g, response, effectColour(FxChain::flangerFx), alpha);
}

void FxComponent::paintCompVisual(juce::Graphics& g, juce::Rectangle<float> inner, float alpha)
{
    // Transfer curve, -48..0 dB in both directions
    constexpr float floorDb = -48.0f;
    const float threshold = value("FX_COMP_THRESH");
    const float ratio = juce::jmax(1.0f, value("FX_COMP_RATIO"));
    const auto outputFor = [&](float inDb) { return inDb <= threshold ? inDb : threshold + (inDb - threshold) / ratio; };
    const auto pointFor = [&](float inDb)
    {
        return juce::Point<float>(juce::jmap(inDb, floorDb, 0.0f, inner.getX(), inner.getRight()),
                                  juce::jmap(outputFor(inDb), floorDb, 0.0f, inner.getBottom(), inner.getY()));
    };

    g.setColour(SynthUi::oledGrid.withAlpha(0.35f));
    g.drawLine(inner.getX(), inner.getBottom(), inner.getRight(), inner.getY(), 1.0f); // unity
    const float thresholdX = juce::jmap(threshold, floorDb, 0.0f, inner.getX(), inner.getRight());
    g.setColour(SynthUi::accent.withAlpha(0.35f * alpha));
    g.drawVerticalLine(juce::roundToInt(thresholdX), inner.getY(), inner.getBottom());

    juce::Path curve;
    curve.startNewSubPath(pointFor(floorDb));
    curve.lineTo(pointFor(threshold));
    curve.lineTo(pointFor(0.0f));
    strokeTrace(g, curve, SynthUi::oledText, alpha);

    // Live output level on the curve
    const float outDb = juce::Decibels::gainToDecibels(juce::jmax(1.0e-4f, liveLevel(FxChain::compressorFx)), floorDb)
                      - value("FX_COMP_GAIN");
    if (alpha > 0.5f && outDb > floorDb + 1.0f)
    {
        const float inDb = juce::jlimit(floorDb, 0.0f, outDb <= threshold ? outDb : threshold + (outDb - threshold) * ratio);
        const auto p = pointFor(inDb);
        g.setColour(SynthUi::oledActiveText.withAlpha(0.9f));
        g.fillEllipse(p.x - 2.5f, p.y - 2.5f, 5.0f, 5.0f);
    }
}

void FxComponent::paintEqVisual(juce::Graphics& g, juce::Rectangle<float> inner, float alpha)
{
    // Approximate response of the three bands, +-18 dB, 20 Hz - 20 kHz
    constexpr float minHz = 20.0f, maxHz = 20000.0f, rangeDb = 18.0f;
    const float lowDb = value("FX_EQ_LOW"), midDb = value("FX_EQ_MID"), highDb = value("FX_EQ_HIGH");
    const float midHz = juce::jmax(100.0f, value("FX_EQ_MIDFREQ"));

    g.setColour(SynthUi::oledGrid.withAlpha(0.35f));
    g.drawHorizontalLine(juce::roundToInt(inner.getCentreY()), inner.getX(), inner.getRight());

    juce::Path response;
    for (int i = 0; i <= 96; ++i)
    {
        const float t = (float) i / 96.0f;
        const float hz = juce::mapToLog10(t, minHz, maxHz);
        const float lowRatio = (hz / 140.0f) * (hz / 140.0f);
        const float highRatio = (hz / 6000.0f) * (hz / 6000.0f);
        const float octaves = std::log2(hz / midHz);
        const float db = lowDb / (1.0f + lowRatio)
                       + midDb * std::exp(-octaves * octaves * 0.9f)
                       + highDb * highRatio / (1.0f + highRatio);
        const float y = juce::jmap(juce::jlimit(-rangeDb, rangeDb, db), -rangeDb, rangeDb, inner.getBottom(), inner.getY());
        const float x = inner.getX() + t * inner.getWidth();
        if (i == 0) response.startNewSubPath(x, y);
        else        response.lineTo(x, y);
    }

    auto fill = response;
    fill.lineTo(inner.getRight(), inner.getCentreY());
    fill.lineTo(inner.getX(), inner.getCentreY());
    fill.closeSubPath();
    g.setColour(effectColour(FxChain::eqFx).withAlpha(0.12f * alpha));
    g.fillPath(fill);
    strokeTrace(g, response, effectColour(FxChain::eqFx), alpha);
}

void FxComponent::paintCrushVisual(juce::Graphics& g, juce::Rectangle<float> inner, float alpha)
{
    // A sine after the sample-and-hold and the bit reduction
    const float levels = std::pow(2.0f, juce::jlimit(2.0f, 16.0f, value("FX_CRUSH_BITS")) - 1.0f);
    const float rate = value("FX_CRUSH_RATE");
    const int hold = juce::jmax(1, juce::roundToInt((1.0f + rate * rate * 60.0f) * 0.4f));
    const float mix = value("FX_CRUSH_MIX");

    juce::Path wave;
    float held = 0.0f;
    constexpr int points = 120;
    for (int i = 0; i <= points; ++i)
    {
        const float t = (float) i / (float) points;
        const float clean = std::sin(t * juce::MathConstants<float>::twoPi * 1.5f) * 0.9f;
        if (i % hold == 0)
            held = std::round(clean * levels) / levels;
        const float out = clean + (held - clean) * mix;
        const float x = inner.getX() + t * inner.getWidth();
        const float y = juce::jmap(out, -1.0f, 1.0f, inner.getBottom(), inner.getY());
        if (i == 0) wave.startNewSubPath(x, y);
        else        wave.lineTo(x, y);
    }
    strokeTrace(g, wave, effectColour(FxChain::crushFx), alpha, 1.3f);
}

void FxComponent::paintTremVisual(juce::Graphics& g, juce::Rectangle<float> inner, float alpha)
{
    // Gain of the left and right channel across a few LFO cycles
    const float depth = value("FX_TREM_DEPTH");
    const float stereoOffset = value("FX_TREM_STEREO") * juce::MathConstants<float>::pi;
    const float hardness = 1.0f + value("FX_TREM_SHAPE") * 9.0f;
    const float norm = 1.0f / std::tanh(hardness);
    const float cycles = juce::jlimit(1.0f, 5.0f, 1.0f + value("FX_TREM_RATE") * 0.25f);
    const float scroll = drawTime * juce::jmin(value("FX_TREM_RATE"), 6.0f) * juce::MathConstants<float>::twoPi * 0.25f;

    for (int channel = 1; channel >= 0; --channel)
    {
        juce::Path trace;
        for (int i = 0; i <= 96; ++i)
        {
            const float t = (float) i / 96.0f;
            const float angle = t * juce::MathConstants<float>::twoPi * cycles + scroll + (channel == 1 ? stereoOffset : 0.0f);
            const float lfo = 0.5f + 0.5f * std::tanh(std::sin(angle) * hardness) * norm;
            const float gain = 1.0f - depth * lfo;
            const float x = inner.getX() + t * inner.getWidth();
            const float y = juce::jmap(gain, 0.0f, 1.0f, inner.getBottom() - 2.0f, inner.getY() + 3.0f);
            if (i == 0) trace.startNewSubPath(x, y);
            else        trace.lineTo(x, y);
        }
        if (channel == 1)
        {
            g.setColour(SynthUi::violet.withAlpha(0.7f * alpha));
            g.strokePath(trace, juce::PathStrokeType(1.2f));
        }
        else
        {
            strokeTrace(g, trace, effectColour(FxChain::tremoloFx), alpha);
        }
    }
}

void FxComponent::paint(juce::Graphics& g)
{
    for (int slot = 0; slot < FxChain::numSlots; ++slot)
    {
        const int effect = order[(size_t) slot];
        const auto card = slots[(size_t) slot].bounds.toFloat();
        const bool filled = isEffect(effect);
        const bool active = filled && isOn(effect);
        const auto colour = filled ? effectColour(effect) : SynthUi::edgeBright;
        const auto frameColour = active ? colour : SynthUi::edge.withAlpha(filled ? 0.60f : 0.45f);
        SynthUi::drawModulePanel(g, card, {}, frameColour);

        if (filled)
        {
            // The symbol is the on / off switch: ringed and lit while the effect runs
            const juce::Rectangle<float> symbol(card.getX() + 5.0f, card.getY() + 8.0f, 17.0f, 17.0f);
            const bool on = isOn(effect);
            g.setColour(on ? colour.withAlpha(0.26f) : SynthUi::control);
            g.fillRoundedRectangle(symbol, 4.0f);
            g.setColour(on ? colour : SynthUi::edgeBright.withAlpha(0.7f));
            g.drawRoundedRectangle(symbol, 4.0f, 1.2f);
            SynthUi::drawGlyph(g, symbol.reduced(3.0f), effectGlyph(effect),
                               on ? colour.brighter(0.3f) : SynthUi::textDim, 1.0f);

            // MIX / GAIN shelf along the bottom of every card
            if (const auto shelf = fixedRowBounds[(size_t) effect].toFloat(); ! shelf.isEmpty())
            {
                g.setColour(SynthUi::control.withAlpha(0.35f));
                g.fillRoundedRectangle(shelf.expanded(2.0f, 1.0f), 4.0f);
            }
        }
        else
        {
            g.setColour(SynthUi::textDim);
            g.setFont(juce::FontOptions(13.5f));
            g.drawFittedText("EMPTY SLOT\npick an effect\nfrom the title", card.reduced(8.0f, 70.0f).toNearestInt(),
                             juce::Justification::centredTop, 3);
        }

        // Slot number, and the signal-flow arrow towards the next slot
        g.setColour(SynthUi::textDim);
        g.setFont(juce::FontOptions(12.5f).withStyle("Bold"));
        g.drawText(juce::String(slot + 1), juce::Rectangle<float>(card.getX() + 3.0f, card.getBottom() - 14.0f, 14.0f, 12.0f),
                   juce::Justification::centred, false);

        if (slot + 1 < FxChain::numSlots)
        {
            const float cx = 0.5f * (card.getRight() + (float) slots[(size_t) slot + 1].bounds.getX());
            const float cy = card.getY() + 16.0f;
            juce::Path arrow;
            arrow.addTriangle(cx - 2.5f, cy - 4.0f, cx - 2.5f, cy + 4.0f, cx + 3.0f, cy);
            g.setColour(SynthUi::accentSoft.withAlpha(0.85f));
            g.fillPath(arrow);
        }

        // Grip in the top right corner: six dots, lit while the card is being moved
        if (filled)
        {
            const auto grip = slots[(size_t) slot].grip.toFloat();
            g.setColour(slot == dragSlot ? colour.brighter(0.3f) : SynthUi::textMuted);
            for (int column = 0; column < 2; ++column)
                for (int row = 0; row < 3; ++row)
                    g.fillEllipse(grip.getCentreX() - 4.0f + (float) column * 5.0f, grip.getCentreY() - 6.5f + (float) row * 5.0f, 3.0f, 3.0f);
        }
    }

    // While a card is dragged: the slot it would land in is outlined
    if (dragSlot >= 0 && dragTarget >= 0)
    {
        const auto target = slots[(size_t) dragTarget].bounds.toFloat().reduced(1.0f);
        g.setColour(SynthUi::accentSoft.withAlpha(dragTarget == dragSlot ? 0.35f : 0.9f));
        g.drawRoundedRectangle(target, 5.0f, 2.0f);
        if (dragTarget != dragSlot)
        {
            g.setColour(SynthUi::accentSoft.withAlpha(0.10f));
            g.fillRoundedRectangle(target, 5.0f);
        }
    }

    for (int effect = 0; effect < FxChain::numRackIds; ++effect)
        if (isInRack(effect))
            paintVisual(g, effect);
}

void FxComponent::paintOverChildren(juce::Graphics& g)
{
    // Visually grey out the controls and display of any bypassed / inactive FX card
    // while keeping the title row (power glyph, type selector, drag grip) crisp and easy to switch back on.
    const auto veilColour = SynthUi::isLightTheme
        ? SynthUi::panel.interpolatedWith(juce::Colour(0xff9aa3ae), 0.30f).withAlpha(0.64f)
        : SynthUi::background.interpolatedWith(SynthUi::panel, 0.45f).withAlpha(0.64f);

    for (int slot = 0; slot < FxChain::numSlots; ++slot)
    {
        const int effect = order[(size_t) slot];
        if (! isEffect(effect) || isOn(effect))
            continue;

        const auto card = slots[(size_t) slot].bounds.toFloat();
        const auto body = card.withTrimmedTop(30.0f).reduced(1.5f, 1.5f);
        if (body.isEmpty() || ! g.clipRegionIntersects(body.toNearestInt()))
            continue;

        g.setColour(veilColour);
        g.fillRoundedRectangle(body, 4.0f);

        // Subtle "OFF" tag in the top-right corner of the dimmed display
        const auto vis = effects[(size_t) effect].vis.toFloat();
        if (! vis.isEmpty())
        {
            const auto tag = juce::Rectangle<float>(vis.getRight() - 28.0f, vis.getY() + 3.0f, 24.0f, 12.0f);
            g.setColour(SynthUi::panel.withAlpha(0.88f));
            g.fillRoundedRectangle(tag, 2.5f);
            g.setColour(SynthUi::edgeBright.withAlpha(0.75f));
            g.drawRoundedRectangle(tag, 2.5f, 0.8f);
            g.setColour(SynthUi::textDim);
            g.setFont(juce::FontOptions(10.5f).withStyle("Bold"));
            g.drawText("OFF", tag, juce::Justification::centred, false);
        }
    }
}

//==============================================================================
void FxComponent::layoutEffect(int effect, juce::Rectangle<int> area, juce::Rectangle<int> enableArea)
{
    auto& ui = effects[(size_t) effect];
    const bool inRack = ! area.isEmpty();

    ui.enable.setVisible(inRack);
    ui.enable.setBounds(enableArea);
    if (! inRack)
        fixedRowBounds[(size_t) effect] = {};

    // A short card (the page also shows oscillators and envelopes) gets a lower display, so the knobs keep their size
    ui.vis = inRack ? area.removeFromTop(juce::jlimit(40, 78, area.getHeight() / (area.getHeight() < 380 ? 7 : 5))) : juce::Rectangle<int>();
    if (inRack)
        area.removeFromTop(6);

    // Uniform preset selector directly under the display on every effect card
    ui.presetBox.setVisible(inRack);
    if (inRack)
    {
        ui.presetBox.setBounds(area.removeFromTop(22));
        area.removeFromTop(4);
    }

    // Selector rows (type, mode, sync...) sit right under the preset selector
    for (const auto& row : ui.selectorRows)
    {
        int shown = 0;
        for (auto* component : row)
        {
            const bool show = inRack && ! hiddenByMode(component);
            component->setVisible(show);
            shown += show ? 1 : 0;
        }
        if (shown == 0)
            continue;

        // Small marks ("L", "R") keep their own width; the controls share what is left
        auto rowArea = area.removeFromTop(22);
        area.removeFromTop(4);
        int fixedTotal = 0, flexible = 0;
        for (auto* component : row)
            if (component->isVisible())
            {
                const int fixed = (int) component->getProperties().getWithDefault("fixedRowWidth", 0);
                fixedTotal += fixed;
                flexible += fixed > 0 ? 0 : 1;
            }
        const int cellW = (rowArea.getWidth() - fixedTotal - (shown - 1) * 3) / juce::jmax(1, flexible);
        for (auto* component : row)
            if (component->isVisible())
            {
                const int fixed = (int) component->getProperties().getWithDefault("fixedRowWidth", 0);
                component->setBounds(rowArea.removeFromLeft(fixed > 0 ? fixed : cellW));
                rowArea.removeFromLeft(3);
            }
    }

    // Knobs. MIX and GAIN always sit in the same two places along the bottom of the card;
    // the effect's own knobs fill a grid above them.
    std::vector<Knob*> gridKnobs;
    Knob* mixKnob = nullptr;
    Knob* gainKnob = nullptr;
    for (auto* knob : ui.knobs)
    {
        const bool show = inRack && ! hiddenByMode(&knob->slider);
        knob->slider.setVisible(show);
        knob->label.setVisible(show);
        if (! show)
            continue;
        if (knob->shortName == "MIX")        mixKnob = knob;
        else if (knob->shortName == "GAIN")  gainKnob = knob;
        else                                 gridKnobs.push_back(knob);
    }
    if (! inRack)
        return;

    constexpr int labelH = 15;   // one line: the name, or the value while the knob is used
    const auto place = [](Knob& knob, juce::Rectangle<int> cell, int maxDial)
    {
        const int dial = juce::jlimit(22, maxDial, juce::jmin(cell.getWidth() - 4, cell.getHeight() - labelH - 2));
        const int topY = cell.getCentreY() - (dial + 2 + labelH) / 2;
        knob.slider.setBounds(cell.getCentreX() - dial / 2, topY, dial, dial);
        knob.label.setBounds(cell.getX(), topY + dial + 2, cell.getWidth(), labelH);
    };

    area.removeFromTop(2);
    area.removeFromBottom(12); // the slot number lives in the corner
    auto fixedRow = area.removeFromBottom(juce::jlimit(50, 66, area.getHeight() / 4));
    fixedRowBounds[(size_t) effect] = fixedRow;
    if (mixKnob != nullptr)
        place(*mixKnob, fixedRow.withWidth(fixedRow.getWidth() / 2), 40);
    if (gainKnob != nullptr)
        place(*gainKnob, fixedRow.withTrimmedLeft(fixedRow.getWidth() / 2), 40);
    area.removeFromBottom(4);

    if (gridKnobs.empty())
        return;

    // Rows: a knob marked newRow starts one, so pairs such as LO CUT / HI CUT share a row
    const int columns = area.getWidth() >= 132 ? 3 : 2;
    std::vector<std::vector<Knob*>> rows;
    for (auto* knob : gridKnobs)
    {
        if (rows.empty() || knob->newRow || (int) rows.back().size() >= columns)
            rows.emplace_back();
        rows.back().push_back(knob);
    }
    // Four rows of knobs (chorus) get lower rows instead of running into the MIX / GAIN shelf
    const int rowH = juce::jlimit(37, 68, area.getHeight() / juce::jmax(1, (int) rows.size()));
    const int cellW = area.getWidth() / columns;
    for (int row = 0; row < (int) rows.size(); ++row)
        for (int col = 0; col < (int) rows[(size_t) row].size(); ++col)
            place(*rows[(size_t) row][(size_t) col],
                  { area.getX() + col * cellW, area.getY() + row * rowH, cellW, rowH }, 42);
}

void FxComponent::resized()
{
    auto bounds = getLocalBounds().reduced(2);
    constexpr int gap = 8;
    const int cardW = (bounds.getWidth() - (FxChain::numSlots - 1) * gap) / FxChain::numSlots;

    std::array<juce::Rectangle<int>, FxChain::numRackIds> bodyAreas {}, enableAreas {};

    // Eight rack slots left to right; every effect is laid out in the slot it currently occupies
    for (int slot = 0; slot < FxChain::numSlots; ++slot)
    {
        auto& ui = slots[(size_t) slot];
        ui.bounds = { bounds.getX() + slot * (cardW + gap), bounds.getY(), cardW, bounds.getHeight() };

        auto c = ui.bounds.reduced(7, 6);
        auto titleRow = c.removeFromTop(22);
        const auto enableSpot = titleRow.removeFromLeft(18).expanded(3, 0);
        ui.grip = titleRow.removeFromRight(14);
        titleRow.removeFromRight(2);
        ui.typeBox.setBounds(titleRow);
        c.removeFromTop(6);

        if (const int effect = order[(size_t) slot]; isEffect(effect))
        {
            enableAreas[(size_t) effect] = enableSpot;
            bodyAreas[(size_t) effect] = c;
        }
    }

    for (int effect = 0; effect < FxChain::numRackIds; ++effect)
        layoutEffect(effect, bodyAreas[(size_t) effect], enableAreas[(size_t) effect]);
}

void FxComponent::paintCreativeFxVisual(juce::Graphics& g, int type, juce::Rectangle<float> inner,
                                        juce::Colour colour, float alpha)
{
    g.setColour(SynthUi::oledGrid.withAlpha(0.30f));
    g.drawHorizontalLine(juce::roundToInt(inner.getCentreY()), inner.getX(), inner.getRight());
    const float w = inner.getWidth();
    const float h = inner.getHeight();
    const float x0 = inner.getX();
    const float y0 = inner.getY();
    const float cy = inner.getCentreY();
    juce::Path path;

    switch (type)
    {
        case FxChain::tapeStopFx:
        {
            const int mode = (int) value("FX_TAPE_MODE");
            const float curve = 0.45f + value("FX_TAPE_CURVE") * 2.4f;
            for (int i = 0; i <= 48; ++i)
            {
                const float t = (float) i / 48.0f;
                float yNorm = 0.5f;
                if (mode == 0)      yNorm = std::pow(1.0f - t, curve);
                else if (mode == 1) yNorm = std::pow(t, curve);
                else if (mode == 2) yNorm = 0.5f * (1.0f - std::fmod(t * 2.0f, 1.0f));
                else if (mode == 3) yNorm = 0.5f + 0.4f * std::sin(t * 12.56f + drawTime * 2.0f) * std::cos(t * 6.28f);
                else                yNorm = 1.0f - t;
                const float x = x0 + t * w;
                const float y = y0 + (1.0f - juce::jlimit(0.0f, 1.0f, yNorm)) * h;
                if (i == 0) path.startNewSubPath(x, y); else path.lineTo(x, y);
            }
            strokeTrace(g, path, colour, alpha);
            break;
        }
        case FxChain::stutterFx:
        {
            const int bars = 3 + (int) (value("FX_STUTTER_RATE") * 9.0f);
            const float gate = value("FX_STUTTER_GATE");
            const float bw = w / (float) bars;
            for (int b = 0; b < bars; ++b)
            {
                const float bh = h * (0.35f + 0.55f * std::pow(0.85f, (float) b));
                g.setColour(colour.withAlpha(alpha * (0.45f + 0.45f * (b == 0 ? 1.0f : 0.7f))));
                g.fillRect(x0 + (float) b * bw + 1.0f, inner.getBottom() - bh, juce::jmax(1.5f, bw * gate - 1.5f), bh);
            }
            break;
        }
        case FxChain::granularFx:
        {
            const float dens = value("FX_GRAIN_DENSITY");
            const float scatter = value("FX_GRAIN_SCATTER");
            const int count = 5 + (int) (dens * 12.0f);
            for (int i = 0; i < count; ++i)
            {
                const float phase = std::fmod((float) i * 0.37f + drawTime * 0.45f, 1.0f);
                const float gx = x0 + phase * w;
                const float gy = cy + std::sin((float) i * 2.7f) * h * 0.38f * (0.25f + scatter * 0.75f);
                const float rad = 2.0f + (1.0f - std::abs(phase - 0.5f) * 2.0f) * 3.5f;
                g.setColour(colour.withAlpha(alpha * (0.25f + 0.65f * (1.0f - std::abs(phase - 0.5f) * 2.0f))));
                g.fillEllipse(gx - rad, gy - rad, rad * 2.0f, rad * 2.0f);
            }
            break;
        }
        case FxChain::ringModFx:
        {
            const float freqNorm = juce::jlimit(0.0f, 1.0f, std::log2(juce::jmax(10.0f, value("FX_RING_FREQ")) / 10.0f) / 8.6f);
            const float drive = value("FX_RING_DRIVE");
            const float cycles = 2.0f + freqNorm * 10.0f;
            for (int i = 0; i <= 64; ++i)
            {
                const float t = (float) i / 64.0f;
                const float car = std::tanh(std::sin(t * cycles * 6.283f + drawTime * 3.0f) * (1.0f + drive * 4.0f));
                const float env = std::sin(t * 3.14159f);
                const float y = cy - car * env * h * 0.42f;
                if (i == 0) path.startNewSubPath(x0 + t * w, y); else path.lineTo(x0 + t * w, y);
            }
            strokeTrace(g, path, colour, alpha);
            break;
        }
        case FxChain::resonatorFx:
        {
            const float decay = value("FX_RES_DECAY");
            const int peaks = ((int) value("FX_RES_MODE") >= 2) ? 6 : 4;
            for (int p = 0; p < peaks; ++p)
            {
                const float px = x0 + w * (0.14f + 0.72f * (float) p / (float) juce::jmax(1, peaks - 1));
                const float ph = h * (0.25f + 0.65f * decay) * std::pow(0.84f, (float) p);
                g.setColour(colour.withAlpha(alpha * 0.85f));
                g.drawLine(px, inner.getBottom(), px, inner.getBottom() - ph, 2.0f);
                g.fillEllipse(px - 2.0f, inner.getBottom() - ph - 2.0f, 4.0f, 4.0f);
            }
            break;
        }
        case FxChain::pitchFx:
        {
            const float semi = value("FX_PITCH_SEMI");
            const float norm = juce::jlimit(-1.0f, 1.0f, semi / 24.0f);
            const float shiftY = cy - norm * h * 0.38f;
            g.setColour(SynthUi::oledTextMuted.withAlpha(alpha * 0.45f));
            g.drawHorizontalLine(juce::roundToInt(cy), x0, inner.getRight());
            for (int i = 0; i <= 40; ++i)
            {
                const float t = (float) i / 40.0f;
                const float y = shiftY + std::sin(t * 12.56f + drawTime * 2.5f) * h * 0.14f;
                if (i == 0) path.startNewSubPath(x0 + t * w, y); else path.lineTo(x0 + t * w, y);
            }
            strokeTrace(g, path, colour, alpha);
            break;
        }
        case FxChain::transientFx:
        {
            const float att = value("FX_TRANS_ATTACK");
            const float sus = value("FX_TRANS_SUSTAIN");
            const float peakH = juce::jlimit(0.1f, 0.92f, 0.55f + att * 0.35f);
            const float bodyH = juce::jlimit(0.08f, 0.75f, 0.35f + sus * 0.30f);
            path.startNewSubPath(x0, inner.getBottom());
            path.lineTo(x0 + w * 0.14f, inner.getBottom() - h * peakH);
            path.lineTo(x0 + w * 0.34f, inner.getBottom() - h * bodyH);
            path.lineTo(x0 + w * 0.80f, inner.getBottom() - h * bodyH * 0.7f);
            path.lineTo(inner.getRight(), inner.getBottom());
            strokeTrace(g, path, colour, alpha);
            break;
        }
        case FxChain::formantFx:
        default:
        {
            const float vowel = value("FX_FORMANT_VOWEL");
            const float res = value("FX_FORMANT_RES");
            const std::array<float, 3> centres { 0.18f + vowel * 0.18f, 0.42f + std::sin(vowel * 3.14f) * 0.22f, 0.76f + vowel * 0.12f };
            for (int i = 0; i <= 56; ++i)
            {
                const float t = (float) i / 56.0f;
                float sum = 0.0f;
                for (size_t b = 0; b < 3; ++b)
                {
                    const float d = (t - centres[b]) * (8.0f + res * 12.0f);
                    sum += (1.0f / (1.0f + d * d)) * (b == 0 ? 1.0f : (b == 1 ? 0.78f : 0.52f));
                }
                const float y = inner.getBottom() - juce::jlimit(0.0f, 0.95f, sum * 0.78f) * h;
                if (i == 0) path.startNewSubPath(x0 + t * w, y); else path.lineTo(x0 + t * w, y);
            }
            strokeTrace(g, path, colour, alpha);
            break;
        }
    }
}
