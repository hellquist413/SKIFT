#include "MultiFilter.h"
#include <algorithm>
#include <complex>

juce::StringArray MultiFilter::getModelNames()
{
    return {
        "LP Clean",
        "BP Clean",
        "HP Clean",
        "Ladder LP",
        "Acid LP",
        "Fat LP",
        "Notch",
        "Peak",
        "LP + Notch",
        "Comb +",
        "Comb -",
        "Formant A-U",
        "Phaser 4P",
        "Allpass",
        "Grit LP",
        "Grit HP",
        "Twin Peak",
        "Ladder HP",
        "Ladder BP",
        "Scream LP",
        "Smooth 12 LP",
        "Sub-Zero LP",
        "Silk LP",
        "Scream BP",
        "Vocal BP",
        "Wide Band",
        "Reso Morph BP",
        "Scream HP",
        "Acid HP",
        "Air Shelf HP",
        "Vowel AEIOU",
        "Diffuser Comb",
        "Triple Notch",
        "HP + Peak",
        "Ring Filter",
        "Bit-Crush LP",
        "Phaser 8P"
    };
}

void MultiFilter::populateGroupedComboBox(juce::ComboBox& box)
{
    box.clear(juce::dontSendNotification);
    const auto names = getModelNames();
    const auto addGroup = [&](const juce::String& title, std::initializer_list<Model> groupModels)
    {
        box.addSectionHeading(title);
        for (const auto m : groupModels)
        {
            const int idx = (int) m;
            if (idx >= 0 && idx < names.size())
                box.addItem(names[idx], idx + 1);
        }
    };

    addGroup("Low-Pass", {
        Model::lpClean, Model::ladderLp, Model::acidLp, Model::fatLp, Model::gritLp,
        Model::screamLp, Model::smoothLp, Model::subZeroLp, Model::silkLp
    });
    addGroup("Band-Pass", {
        Model::bpClean, Model::ladderBp, Model::screamBp, Model::vocalBp, Model::wideBand, Model::resoMorphBp
    });
    addGroup("High-Pass", {
        Model::hpClean, Model::ladderHp, Model::gritHp, Model::screamHp, Model::acidHp, Model::airShelfHp
    });
    addGroup("Creative & FX", {
        Model::notch, Model::peak, Model::lpNotch, Model::twinPeak, Model::hpPeak, Model::tripleNotch,
        Model::combPos, Model::combNeg, Model::diffuserComb,
        Model::formant, Model::vowelAeiou,
        Model::phaser4P, Model::phaser8P, Model::allpass, Model::ringFilter, Model::bitCrushLp
    });
}

std::unique_ptr<juce::ParameterAttachment> MultiFilter::attachGroupedComboBox(
    juce::AudioProcessorValueTreeState& apvts,
    const juce::String& paramId,
    juce::ComboBox& box,
    std::function<void()> onValueChanged)
{
    auto* param = apvts.getParameter(paramId);
    if (param == nullptr)
        return nullptr;

    auto sharedCallback = std::make_shared<std::function<void()>>(std::move(onValueChanged));

    auto attachment = std::make_unique<juce::ParameterAttachment>(
        *param,
        [&box, sharedCallback](float newValue)
        {
            const int idx = juce::jlimit(0, modelCount - 1, juce::roundToInt(newValue));
            box.setSelectedId(idx + 1, juce::dontSendNotification);
            if (*sharedCallback != nullptr)
                (*sharedCallback)();
        });

    auto* rawAtt = attachment.get();
    box.onChange = [&box, rawAtt, sharedCallback]
    {
        const int id = box.getSelectedId();
        if (id >= 1)
            rawAtt->setValueAsCompleteGesture((float) (id - 1));
        if (*sharedCallback != nullptr)
            (*sharedCallback)();
    };

    attachment->sendInitialUpdate();
    return attachment;
}

void MultiFilter::prepare(const juce::dsp::ProcessSpec& spec)
{
    sampleRate = spec.sampleRate > 0.0 ? spec.sampleRate : 44100.0;
    fatShelfCoeff = 1.0f - std::exp(-juce::MathConstants<float>::twoPi * 160.0f / (float) sampleRate);
    reset();
}

void MultiFilter::reset() noexcept
{
    for (auto& ch : channels)
        ch.reset();
}

void MultiFilter::setModel(Model newModel, int slopeChoice) noexcept
{
    const int newPoles = polesForSlopeChoice(slopeChoice);
    if (newModel != model || newPoles != poles)
        reset();

    model = newModel;
    poles = newPoles;
    slope24dB = poles >= 4;
    svfStages = poles >= 8 ? 4 : (poles >= 6 ? 3 : (poles >= 4 ? 2 : 1));
}

void MultiFilter::setParameters(float newCutoffHz, float newResonance, float newDriveDb, float newFatAmount) noexcept
{
    const float maxCutoff = juce::jmax(20.0f, juce::jmin(20000.0f, (float) sampleRate * 0.45f));
    cutoffHz = juce::jlimit(20.0f, maxCutoff, newCutoffHz);
    resonance = juce::jlimit(0.5f, 9.5f, newResonance);
    driveDb = juce::jlimit(0.0f, 30.0f, newDriveDb);
    fat = juce::jlimit(0.0f, 1.0f, newFatAmount);

    svfG = std::tan(juce::MathConstants<float>::pi * cutoffHz / (float) sampleRate);
    svfG2x = std::tan(juce::MathConstants<float>::pi * cutoffHz / (float) (sampleRate * 2.0));
    if (model == Model::twinPeak)
        svfGTwin = std::tan(juce::MathConstants<float>::pi
                            * juce::jmin(maxCutoff, cutoffHz * (1.5f + fat * 2.5f)) / (float) sampleRate);
    svfK = 1.0f / juce::jmax(0.5f, resonance);
    // Cascaded stages share the resonance so the total peak stays where the RES knob puts it
    const float stageQ = svfStages > 1 ? std::pow(resonance, 1.0f / (float) svfStages) : resonance;
    svfKStage = 1.0f / juce::jmax(0.5f, stageQ);

    // Clean LP / BP / HP: the top of the range drives the first stage to the edge of self-oscillation
    // and, over the last tenth of it, past the edge (negative damping; the soft clipper holds the level).
    scream = screamAmount(resonance);
    svfKFirst = svfKStage / screamQMultiplier(scream)
              - 0.03f * juce::jlimit(0.0f, 1.0f, (scream - 0.9f) / 0.1f);

    driveGain = juce::Decibels::decibelsToGain(driveDb);
    driveNorm = std::tanh(juce::jmax(0.1f, driveGain));
    driveMix = driveDb > 0.05f ? (1.0f - 1.0f / driveGain) : 0.0f;
}

MultiFilter::SvfOut MultiFilter::processSvfStage(SvfState& st, float v0, float g, float k) noexcept
{
    const float a1 = 1.0f / (1.0f + g * (g + k));
    const float a2 = g * a1;
    const float a3 = g * a2;

    const float v3 = v0 - st.ic2eq;
    const float v1 = a1 * st.ic1eq + a2 * v3;
    const float v2 = st.ic2eq + a2 * st.ic1eq + a3 * v3;

    st.ic1eq = 2.0f * v1 - st.ic1eq;
    st.ic2eq = 2.0f * v2 - st.ic2eq;

    return { v2, v1, v0 - k * v1 - v2 };
}

float MultiFilter::onePoleLowpass(float& state, float input) const noexcept
{
    const float gain = svfG / (1.0f + svfG);
    const float v = (input - state) * gain;
    const float out = v + state;
    state = out + v;
    return out;
}

float MultiFilter::applyPostStages(ChannelState& st, float input) const noexcept
{
    // 36 / 48 dB for the ladder family: one or two non-resonant 12 dB stages behind the model
    if (poles >= 6) input = processSvfStage(st.post1, input, svfG, 1.4142f).lp;
    if (poles >= 8) input = processSvfStage(st.post2, input, svfG, 1.4142f).lp;
    return input;
}

float MultiFilter::processSample(int channel, float input) noexcept
{
    auto& st = channels[(size_t) juce::jlimit(0, maxChannels - 1, channel)];

    // 1. Pre-filter Drive saturation
    float x = input;
    if (driveMix > 0.0f)
    {
        const float driven = std::tanh(x * driveGain) / driveNorm;
        x += (driven - x) * driveMix;
    }

    // 2. Fat: low-end body and a warm pre-boost into a soft clipper
    if (fat > 0.001f)
    {
        st.fatLowState += (x - st.fatLowState) * fatShelfCoeff;
        // Boost low-end warmth + subtle asymmetric harmonic density
        const float lowBoost = st.fatLowState * (fat * 0.85f);
        x = std::tanh((x + lowBoost) * (1.0f + fat * 0.55f)) / (1.0f + fat * 0.28f);
    }

    float out = x;

    switch (model)
    {
        case Model::lpClean:
        case Model::bpClean:
        case Model::hpClean:
        {
            const int type = model == Model::lpClean ? 0 : (model == Model::bpClean ? 1 : 2);
            const auto pick = [type](const SvfOut& o) noexcept { return type == 0 ? o.lp : (type == 1 ? o.bp : o.hp); };

            if (poles == 1)
            {
                // 6 dB: a single pole (the band-pass becomes a very wide, gentle band)
                if (type == 1)
                    out = processSvfStage(st.svf1, x, svfG, 2.0f).bp * 2.0f;
                else
                {
                    const float low = onePoleLowpass(st.onePole, x);
                    out = type == 0 ? low : x - low;
                }
                break;
            }

            if (scream > 0.0f)
            {
                // Ringing and clipping: run the stages twice per sample, like the ladder models, so the
                // clipper's overtones fold back less. A ringing stage has to hit something, so its
                // states clip softly; that bounds self-oscillation and gives the overdriven edge.
                for (int os = 0; os < 2; ++os)
                {
                    out = pick(processSvfStage(st.svf1, x, svfG2x, svfKFirst));
                    st.svf1.ic1eq = softLimit(st.svf1.ic1eq, 3.0f, 1.5f);
                    st.svf1.ic2eq = softLimit(st.svf1.ic2eq, 6.0f, 3.0f);
                    if (svfStages >= 2) out = pick(processSvfStage(st.svf2, out, svfG2x, svfKStage));
                    if (svfStages >= 3) out = pick(processSvfStage(st.svf3, out, svfG2x, svfKStage));
                    if (svfStages >= 4) out = pick(processSvfStage(st.svf4, out, svfG2x, svfKStage));
                }
            }
            else
            {
                out = pick(processSvfStage(st.svf1, x, svfG, svfKFirst));
                if (svfStages >= 2) out = pick(processSvfStage(st.svf2, out, svfG, svfKStage));
                if (svfStages >= 3) out = pick(processSvfStage(st.svf3, out, svfG, svfKStage));
                if (svfStages >= 4) out = pick(processSvfStage(st.svf4, out, svfG, svfKStage));
            }

            if (poles == 3 && type != 1)
            {
                // 18 dB: the resonant 12 dB stage plus one more pole
                const float low = onePoleLowpass(st.onePole, out);
                out = type == 0 ? low : out - low;
            }

            if (scream > 0.0f)   // output overdrive, faded in so settings below the scream range stay untouched
                out += (softLimit(out, 0.9f, 0.5f) - out) * juce::jmin(1.0f, scream * 4.0f);
            break;
        }

        case Model::gritLp:
        case Model::gritHp:
        {
            // A 12 dB stage whose states clip hard, run twice per sample: the input is pushed into it and
            // the resonance rings against the clipper, so it growls low down and screams at the top.
            const bool high = model == Model::gritHp;
            const float resNorm = juce::jlimit(0.0f, 1.0f, (resonance - 0.5f) / 7.5f);
            const float damping = juce::jmax(0.02f, 2.0f - 1.98f * std::pow(resNorm, 0.6f));
            const float push = 1.0f + fat * 1.6f + resNorm * 0.8f;
            for (int os = 0; os < 2; ++os)
            {
                const auto first = processSvfStage(st.svf1, std::tanh(x * push), svfG2x, damping);
                st.svf1.ic1eq = softLimit(st.svf1.ic1eq, 1.1f, 0.5f);
                st.svf1.ic2eq = softLimit(st.svf1.ic2eq, 2.2f, 1.0f);
                out = high ? first.hp : first.lp;
                if (slope24dB)
                {
                    const auto second = processSvfStage(st.svf2, out, svfG2x, 1.2f);
                    out = high ? second.hp : second.lp;
                }
            }
            out = softLimit(out, 0.9f, 0.6f);
            break;
        }

        case Model::twinPeak:
        {
            // Two band-passes side by side over a little of the low-passed body: a vowel-like pair of peaks
            const auto lower = processSvfStage(st.svf1, x, svfG, svfK);
            const auto upper = processSvfStage(st.svf2, x, svfGTwin, svfK);
            out = (lower.bp + upper.bp * 0.8f) * (0.55f + svfK * 0.9f) + lower.lp * 0.30f;
            break;
        }

        case Model::ladderLp:
        case Model::ladderHp:
        case Model::ladderBp:
        {
            // Nonlinear 4-pole transistor ladder, two internal steps per sample.
            // The resonance loop reaches self-oscillation at the top of the RES range.
            const float f = juce::jlimit(0.001f, 0.82f,
                1.0f - std::exp(-juce::MathConstants<float>::twoPi * cutoffHz / (float) (sampleRate * 2.0)));
            const float resNorm = juce::jlimit(0.0f, 1.0f, (resonance - 0.5f) / 7.5f);
            const float fbGain = resNorm * 4.35f;
            const float bassComp = 1.0f + fbGain * (0.28f + fat * 0.22f);

            float u = 0.0f;
            for (int os = 0; os < 2; ++os)
            {
                const float fb = st.ladder[3];
                u = std::tanh(x * bassComp - fbGain * fb);
                st.ladder[0] += f * (std::tanh(u) - std::tanh(st.ladder[0]));
                st.ladder[1] += f * (std::tanh(st.ladder[0]) - std::tanh(st.ladder[1]));
                st.ladder[2] += f * (std::tanh(st.ladder[1]) - std::tanh(st.ladder[2]));
                st.ladder[3] += f * (std::tanh(st.ladder[2]) - std::tanh(st.ladder[3]));
            }
            if (model == Model::ladderHp)
            {
                // Pole mixing: the high-pass is what the four low-pass stages leave behind
                out = u - 4.0f * st.ladder[0] + 6.0f * st.ladder[1] - 4.0f * st.ladder[2] + st.ladder[3];
                break;
            }
            if (model == Model::ladderBp)
            {
                out = 4.0f * (st.ladder[1] - 2.0f * st.ladder[2] + st.ladder[3]);
                break;
            }
            out = st.ladder[(size_t) juce::jlimit(0, 3, poles - 1)];
            out = applyPostStages(st, out);
            break;
        }

        case Model::acidLp:
        {
            // Diode-ladder style acid filter, two internal steps per sample.
            // The resonance is fed back from the fourth pole, so it squelches hard and whistles at
            // the top of the RES range. A high-pass inside the loop stops the low end from booming,
            // and the input is pushed harder as resonance rises so the body of the sound stays.
            const float f = juce::jlimit(0.001f, 0.74f,
                1.0f - std::exp(-juce::MathConstants<float>::twoPi * cutoffHz / (float) (sampleRate * 2.0)));
            const float resNorm = juce::jlimit(0.0f, 1.0f, (resonance - 0.5f) / 7.5f);
            const float fbGain = std::pow(resNorm, 0.85f) * 4.6f;
            const float inputGain = (1.25f + fat * 0.4f) * (1.0f + fbGain * 0.28f);
            const float loopHpCoeff = fatShelfCoeff * 0.18f; // roughly 30 Hz

            for (int os = 0; os < 2; ++os)
            {
                st.fbHp += (st.ladder[3] - st.fbHp) * loopHpCoeff;
                const float asymIn = x * inputGain - fbGain * (st.ladder[3] - st.fbHp);
                const float shaped = std::tanh(asymIn + 0.08f * asymIn * asymIn);
                st.ladder[0] += f * (shaped - st.ladder[0]);
                st.ladder[1] += f * (st.ladder[0] - st.ladder[1]);
                st.ladder[2] += f * (st.ladder[1] - st.ladder[2]);
                st.ladder[3] += f * (st.ladder[2] - st.ladder[3]);
            }

            // 12 dB keeps its original blended tap; the other slopes read the matching pole
            const float tap = poles == 2 ? (0.65f * st.ladder[2] + 0.35f * st.ladder[1])
                                         : st.ladder[(size_t) juce::jlimit(0, 3, poles - 1)];
            out = applyPostStages(st, tap * 1.12f);
            break;
        }

        case Model::fatLp:
        {
            // Warm saturated state-variable low-pass: bass-preserving resonance, soft clipping between stages
            const float resBoost = 1.0f + juce::jlimit(0.0f, 0.7f, (resonance - 1.0f) * 0.08f) * (0.4f + fat * 0.6f);
            auto s1 = processSvfStage(st.svf1, x * resBoost, svfG, svfKStage);
            float mid = std::tanh(s1.lp * (1.15f + fat * 0.65f)) / (1.0f + fat * 0.32f);
            if (slope24dB)
            {
                auto s2 = processSvfStage(st.svf2, mid, svfG, svfKStage);
                out = std::tanh(s2.lp * 1.08f);
            }
            else
            {
                out = mid;
            }
            out = applyPostStages(st, out);
            break;
        }

        case Model::notch:
        {
            auto s1 = processSvfStage(st.svf1, x, svfG, svfKStage);
            out = s1.lp + s1.hp; // Deep zero-delay SVF notch
            if (slope24dB)
            {
                auto s2 = processSvfStage(st.svf2, out, svfG, svfKStage);
                out = s2.lp + s2.hp;
            }
            break;
        }

        case Model::peak:
        {
            const float boost = juce::jmap(resonance, 0.5f, 9.5f, 0.25f, 3.2f);
            auto s1 = processSvfStage(st.svf1, x, svfG, svfKStage);
            out = x + s1.bp * boost;
            if (slope24dB)
            {
                auto s2 = processSvfStage(st.svf2, out, svfG, svfKStage);
                out = out + s2.bp * (boost * 0.5f);
            }
            out = std::tanh(out * 0.75f) * 1.15f;
            break;
        }

        case Model::lpNotch:
        {
            // Low-pass with an offset notch (good for neuro / reese / psy leads)
            auto s1 = processSvfStage(st.svf1, x, svfG, svfKStage);
            const float notchFreq = juce::jlimit(40.0f, (float) sampleRate * 0.44f,
                                                 cutoffHz * (0.45f + fat * 0.85f));
            const float gNotch = std::tan(juce::MathConstants<float>::pi * notchFreq / (float) sampleRate);
            // A wide notch (about an octave): a narrow one only ever caught a single harmonic
            auto s2 = processSvfStage(st.svf2, s1.lp, gNotch, 1.6f);
            out = s2.lp + s2.hp;
            if (slope24dB)
                out = processSvfStage(st.svf3, out, svfG, svfKStage).lp;
            break;
        }

        case Model::combPos:
        case Model::combNeg:
        {
            const float clampedFreq = juce::jlimit(25.0f, 4500.0f, cutoffHz);
            const float delaySamples = juce::jlimit(4.0f, (float) (combBufferSize - 4),
                                                    (float) sampleRate / clampedFreq);
            float readPos = (float) st.combWrite - delaySamples;
            while (readPos < 0.0f)
                readPos += (float) combBufferSize;

            const int i0 = ((int) readPos) & combBufferMask;
            const int i1 = (i0 + 1) & combBufferMask;
            const float frac = readPos - std::floor(readPos);
            const float delayed = st.combDelay[(size_t) i0]
                + (st.combDelay[(size_t) i1] - st.combDelay[(size_t) i0]) * frac;

            // Gentle HF damping in feedback loop (controlled by 12/24dB slope & fat)
            const float damp = slope24dB ? 0.35f : 0.65f;
            st.combLp += (delayed - st.combLp) * damp;

            const float sign = (model == Model::combPos) ? 1.0f : -1.0f;
            const float fb = juce::jmap(resonance, 0.5f, 9.5f, 0.20f, 0.90f) * sign;
            const float next = std::tanh(x + st.combLp * fb);
            st.combDelay[(size_t) st.combWrite] = next;
            st.combWrite = (st.combWrite + 1) & combBufferMask;
            out = next * 0.82f;
            break;
        }

        case Model::formant:
        {
            // 3-band parallel vocal formant resonator morphing smoothly A -> E -> I -> O -> U across Cutoff!
            static constexpr std::array<std::array<float, 3>, 5> vowels {{
                { 730.0f,  1090.0f, 2440.0f }, // A
                { 530.0f,  1840.0f, 2480.0f }, // E
                { 270.0f,  2290.0f, 3010.0f }, // I
                { 570.0f,   840.0f, 2410.0f }, // O
                { 300.0f,   870.0f, 2240.0f }  // U
            }};

            const float morph = juce::mapFromLog10(cutoffHz, 20.0f, 20000.0f) * 4.0f;
            const int idx0 = juce::jlimit(0, 3, (int) morph);
            const float frac = morph - (float) idx0;
            const float shift = 0.72f + fat * 0.65f; // Fat shifts vocal tract size!
            const float qFmt = juce::jmap(resonance, 0.5f, 9.5f, 3.5f, 14.0f);
            const float kFmt = 1.0f / qFmt;

            const auto evalBand = [&](SvfState& bandState, int b)
            {
                const float f0 = vowels[(size_t) idx0][(size_t) b];
                const float f1 = vowels[(size_t) (idx0 + 1)][(size_t) b];
                const float freq = juce::jlimit(80.0f, (float) sampleRate * 0.42f, (f0 + (f1 - f0) * frac) * shift);
                const float gB = std::tan(juce::MathConstants<float>::pi * freq / (float) sampleRate);
                return processSvfStage(bandState, x, gB, kFmt).bp;
            };

            const float b1 = evalBand(st.svf1, 0) * 1.15f;
            const float b2 = evalBand(st.svf2, 1) * 0.85f;
            const float b3 = evalBand(st.svf3, 2) * 0.50f;
            const float dryBlend = slope24dB ? 0.08f : 0.22f;
            out = std::tanh((b1 + b2 + b3 + x * dryBlend) * 1.35f);
            break;
        }

        case Model::phaser4P:
        case Model::allpass:
        {
            // 4-stage cascaded 1st-order allpass network
            const float w = juce::jlimit(0.001f, 0.95f,
                std::tan(juce::MathConstants<float>::pi * cutoffHz / (float) sampleRate));
            const float coeff = (w - 1.0f) / (w + 1.0f);
            const float fb = (model == Model::phaser4P)
                ? juce::jmap(resonance, 0.5f, 9.5f, 0.15f, 0.86f)
                : juce::jmap(resonance, 0.5f, 9.5f, 0.0f, 0.55f);

            float sig = x - st.phaserFeedback * fb;
            const int stages = (model == Model::allpass && ! slope24dB) ? 2 : 4;
            for (int i = 0; i < stages; ++i)
            {
                const float y = coeff * sig + st.apState[(size_t) i];
                st.apState[(size_t) i] = sig - coeff * y;
                sig = y;
            }
            st.phaserFeedback = std::tanh(sig);

            if (model == Model::phaser4P)
                out = 0.58f * (x + sig);
            else
                out = sig;
            break;
        }

        case Model::screamLp:
        case Model::screamBp:
        case Model::screamHp:
        {
            // Sallen-Key topology (2x oversampled) with asymmetric diode clipping in the feedback path
            const float g = svfG2x / (1.0f + svfG2x);
            const float resNorm = juce::jlimit(0.0f, 1.0f, (resonance - 0.5f) / 7.5f);
            const float k = resNorm * 2.08f; // > 2.0 gently self-oscillates against the diode clipper
            const float driveIn = 1.0f + fat * 0.85f;
            const float inScaled = x * driveIn;

            for (int os = 0; os < 2; ++os)
            {
                const float fbClip = std::tanh((st.skState2 - st.skState1 * 0.08f) * (1.35f + fat * 0.9f))
                                   + 0.06f * std::tanh(st.skState2 * 2.0f) * std::tanh(st.skState2 * 2.0f);
                if (model == Model::screamHp)
                {
                    const float hpIn = inScaled + k * fbClip;
                    const float lp1 = st.skState1 + g * (hpIn - st.skState1);
                    st.skState1 = lp1 + g * (hpIn - st.skState1);
                    const float hp1 = hpIn - lp1;
                    const float lp2 = st.skState2 + g * (hp1 - st.skState2);
                    st.skState2 = lp2 + g * (hp1 - st.skState2);
                    out = hp1 - lp2;
                }
                else
                {
                    const float lpIn = std::tanh(inScaled + k * fbClip);
                    const float y1 = st.skState1 + g * (lpIn - st.skState1);
                    st.skState1 = y1 + g * (lpIn - st.skState1);
                    const float y2 = st.skState2 + g * (y1 - st.skState2);
                    st.skState2 = y2 + g * (y1 - st.skState2);
                    out = (model == Model::screamBp) ? (y1 - y2) * 1.85f : y2;
                }
            }
            if (slope24dB)
            {
                const auto post = processSvfStage(st.svf2, out, svfG, 1.25f);
                out = model == Model::screamHp ? post.hp : (model == Model::screamBp ? post.bp * 1.4f : post.lp);
            }
            out = softLimit(out, 0.95f, 0.55f);
            break;
        }

        case Model::smoothLp:
        {
            // Smooth 12 dB SVF with musical soft-limiting resonance and subtle warm body
            const float resNorm = juce::jlimit(0.0f, 1.0f, (resonance - 0.5f) / 7.5f);
            const float kSmooth = juce::jmax(0.09f, 1.55f - 1.44f * std::pow(resNorm, 0.72f));
            const auto s1 = processSvfStage(st.svf1, std::tanh(x * (1.05f + fat * 0.45f)), svfG, kSmooth);
            // BP blended in gives the creamy mid-focus that sets it apart from LP Clean; FAT adds more
            out = s1.lp + s1.bp * (0.30f + fat * 0.25f);
            if (slope24dB)
                out = processSvfStage(st.svf2, out, svfG, 1.35f).lp;
            out = softLimit(out, 1.0f, 0.5f);
            break;
        }

        case Model::subZeroLp:
        {
            // Steep resonant LP with a clean parallel sub-bass path below ~110 Hz so bass never thins out
            st.subLpState += (x - st.subLpState) * (fatShelfCoeff * 0.72f);
            const auto s1 = processSvfStage(st.svf1, x, svfG, svfKStage);
            const auto s2 = processSvfStage(st.svf2, s1.lp, svfG, svfKStage);
            float mainLp = applyPostStages(st, s2.lp);
            const float subMix = 0.25f + fat * 0.55f;
            out = softLimit(mainLp + st.subLpState * subMix, 0.95f, 0.5f);
            break;
        }

        case Model::silkLp:
        {
            // Silky dual-stage LP with gentle even-harmonic warmth and air sheen
            const auto s1 = processSvfStage(st.svf1, x, svfG, juce::jmax(0.18f, svfKStage * 1.15f));
            const float warm = s1.lp + (0.05f + fat * 0.12f) * (s1.lp * s1.lp - 0.25f * s1.lp * s1.lp * s1.lp);
            const auto s2 = processSvfStage(st.svf2, warm, svfG, juce::jmax(0.25f, svfKStage * 1.25f));
            const float air = (x - s1.lp) * (0.03f + fat * 0.08f);
            out = softLimit((slope24dB ? s2.lp : 0.55f * s2.lp + 0.45f * s1.lp) + air, 0.98f, 0.45f);
            break;
        }

        case Model::vocalBp:
        {
            // Dual-formant resonant talking band-pass: primary BP at cutoff + upper vocal tract peak
            const float f2 = juce::jlimit(60.0f, (float) sampleRate * 0.43f, cutoffHz * (1.85f + fat * 1.35f));
            const float g2 = std::tan(juce::MathConstants<float>::pi * f2 / (float) sampleRate);
            const float kVoc = juce::jlimit(0.08f, 0.75f, svfK * 0.82f);
            const auto b1 = processSvfStage(st.svf1, x, svfG, kVoc);
            const auto b2 = processSvfStage(st.svf2, x, g2, kVoc * 1.15f);
            out = softLimit((b1.bp * 1.15f + b2.bp * 0.85f) * (0.65f + kVoc * 0.7f), 0.95f, 0.5f);
            break;
        }

        case Model::wideBand:
        {
            // Variable-bandwidth band-pass: cascaded HP at cutoff/spread -> LP at cutoff*spread
            const float spread = 1.35f + fat * 2.2f;
            const float fLow = juce::jlimit(20.0f, (float) sampleRate * 0.42f, cutoffHz / spread);
            const float fHigh = juce::jlimit(40.0f, (float) sampleRate * 0.44f, cutoffHz * spread);
            const float gLow = std::tan(juce::MathConstants<float>::pi * fLow / (float) sampleRate);
            const float gHigh = std::tan(juce::MathConstants<float>::pi * fHigh / (float) sampleRate);
            const float kBand = juce::jmax(0.14f, svfKStage);
            float sig = processSvfStage(st.svf1, x, gLow, kBand).hp;
            sig = processSvfStage(st.svf2, sig, gHigh, kBand).lp;
            if (slope24dB)
            {
                sig = processSvfStage(st.svf3, sig, gLow, 1.1f).hp;
                sig = processSvfStage(st.svf4, sig, gHigh, 1.1f).lp;
            }
            out = softLimit(sig, 0.98f, 0.5f);
            break;
        }

        case Model::resoMorphBp:
        {
            // Continuous BP -> LP -> HP morphing resonant filter controlled by FAT
            // (0 = BP, 0.5 = LP, 0.75 = notch on the way, 1 = HP), so the default is the band-pass it is named after
            const auto morphStage = [&](SvfState& s, float in, float kVal)
            {
                const auto o = processSvfStage(s, in, svfG, kVal);
                if (fat < 0.5f)
                {
                    const float t = fat * 2.0f;
                    return o.bp * (1.0f - t) + o.lp * t;
                }
                const float t = (fat - 0.5f) * 2.0f;
                return o.lp * (1.0f - t) + o.hp * t;
            };
            out = morphStage(st.svf1, x, svfKStage);
            if (slope24dB)
                out = morphStage(st.svf2, out, svfKStage);
            out = softLimit(out, 0.96f, 0.5f);
            break;
        }

        case Model::acidHp:
        {
            // Squelchy diode-saturated high-pass with resonant overdrive
            const float resNorm = juce::jlimit(0.0f, 1.0f, (resonance - 0.5f) / 7.5f);
            const float kAcid = juce::jmax(0.04f, 1.6f - 1.56f * std::pow(resNorm, 0.65f));
            const float push = 1.2f + fat * 1.1f;
            for (int os = 0; os < 2; ++os)
            {
                const float asym = std::tanh(x * push + 0.09f * x * x);
                const auto s1 = processSvfStage(st.svf1, asym, svfG2x, kAcid);
                st.svf1.ic1eq = softLimit(st.svf1.ic1eq, 1.35f, 0.65f);
                st.svf1.ic2eq = softLimit(st.svf1.ic2eq, 2.2f, 1.0f);
                out = s1.hp;
                if (slope24dB)
                    out = processSvfStage(st.svf2, out, svfG2x, 1.1f).hp;
            }
            out = softLimit(out, 0.92f, 0.55f);
            break;
        }

        case Model::airShelfHp:
        {
            // Musical high-pass + sparkling high-frequency air shelf boost above ~3x cutoff
            const auto s1 = processSvfStage(st.svf1, x, svfG, juce::jmax(0.22f, svfKStage));
            float sig = s1.hp;
            if (slope24dB)
                sig = processSvfStage(st.svf2, sig, svfG, 1.15f).hp;
            const float airFreq = juce::jlimit(1200.0f, (float) sampleRate * 0.43f, cutoffHz * 3.0f + 1600.0f);
            const float gAir = std::tan(juce::MathConstants<float>::pi * airFreq / (float) sampleRate);
            const auto airStage = processSvfStage(st.svf3, sig, gAir, 0.9f);
            const float airBoost = 0.35f + fat * 0.85f + juce::jlimit(0.0f, 0.6f, (resonance - 0.5f) * 0.08f);
            out = softLimit(sig + airStage.hp * airBoost, 0.98f, 0.45f);
            break;
        }

        case Model::vowelAeiou:
        {
            // Crisp 4-band choir/robot vowel morpher (A -> E -> I -> O -> U) with bright 4th presence formant
            static constexpr std::array<std::array<float, 4>, 5> vowels4 {{
                { 800.0f, 1150.0f, 2900.0f, 3900.0f }, // A
                { 400.0f, 2000.0f, 2650.0f, 3600.0f }, // E
                { 280.0f, 2350.0f, 3100.0f, 4000.0f }, // I
                { 450.0f,  800.0f, 2830.0f, 3800.0f }, // O
                { 325.0f,  700.0f, 2530.0f, 3500.0f }  // U
            }};
            const float morph = juce::mapFromLog10(cutoffHz, 20.0f, 20000.0f) * 4.0f;
            const int i0 = juce::jlimit(0, 3, (int) morph);
            const float frac = morph - (float) i0;
            const float scale = 0.65f + fat * 0.80f;
            const float kV = 1.0f / juce::jmap(resonance, 0.5f, 9.5f, 5.5f, 18.0f);
            auto evalBand4 = [&](SvfState& s, int b)
            {
                const float f = (vowels4[(size_t) i0][(size_t) b]
                               + (vowels4[(size_t) (i0 + 1)][(size_t) b] - vowels4[(size_t) i0][(size_t) b]) * frac) * scale;
                const float clamped = juce::jlimit(80.0f, (float) sampleRate * 0.43f, f);
                const float gB = std::tan(juce::MathConstants<float>::pi * clamped / (float) sampleRate);
                return processSvfStage(s, x, gB, kV).bp;
            };
            const float sum = evalBand4(st.svf1, 0) * 1.1f
                            + evalBand4(st.svf2, 1) * 0.95f
                            + evalBand4(st.svf3, 2) * 0.65f
                            + evalBand4(st.svf4, 3) * 0.45f;
            out = std::tanh((sum + x * (slope24dB ? 0.05f : 0.14f)) * 1.45f);
            break;
        }

        case Model::diffuserComb:
        {
            // Dual detuned comb + 2-stage allpass diffusion smear for metallic / woody physical modeling
            const float clampedFreq = juce::jlimit(30.0f, 4200.0f, cutoffHz);
            const float d1 = juce::jlimit(4.0f, (float) (combBufferSize - 8), (float) sampleRate / clampedFreq);
            const float detuneRatio = 1.015f + fat * 0.18f;
            const float d2 = juce::jlimit(4.0f, (float) (combBufferSize - 8), d1 * detuneRatio);
            const auto readComb = [&](float d) noexcept
            {
                float rp = (float) st.combWrite - d;
                while (rp < 0.0f) rp += (float) combBufferSize;
                const int i0 = ((int) rp) & combBufferMask;
                const int i1 = (i0 + 1) & combBufferMask;
                const float f = rp - std::floor(rp);
                return st.combDelay[(size_t) i0] + (st.combDelay[(size_t) i1] - st.combDelay[(size_t) i0]) * f;
            };
            const float tap = 0.55f * readComb(d1) - 0.45f * readComb(d2);
            st.combLp += (tap - st.combLp) * (slope24dB ? 0.42f : 0.72f);
            const float fb = juce::jmap(resonance, 0.5f, 9.5f, 0.25f, 0.89f);
            float next = std::tanh(x + st.combLp * fb);
            // 2-stage allpass smear inside feedback path
            const float apC = 0.35f + fat * 0.42f;
            for (int i = 0; i < 2; ++i)
            {
                const float y = apC * next + st.apState[(size_t) i];
                st.apState[(size_t) i] = next - apC * y;
                next = y;
            }
            st.combDelay[(size_t) st.combWrite] = next;
            st.combWrite = (st.combWrite + 1) & combBufferMask;
            out = next * 0.84f;
            break;
        }

        case Model::tripleNotch:
        {
            // 3 harmonically spaced notches for deep liquid neuro/reese movement
            const float ratio = 1.45f + fat * 1.15f;
            const float fLow = juce::jlimit(35.0f, (float) sampleRate * 0.42f, cutoffHz / ratio);
            const float fHigh = juce::jlimit(55.0f, (float) sampleRate * 0.44f, cutoffHz * ratio);
            const float gLow = std::tan(juce::MathConstants<float>::pi * fLow / (float) sampleRate);
            const float gHigh = std::tan(juce::MathConstants<float>::pi * fHigh / (float) sampleRate);
            const float kN = juce::jlimit(0.12f, 1.2f, svfKStage);
            auto s1 = processSvfStage(st.svf1, x, gLow, kN);
            float sig = s1.lp + s1.hp;
            auto s2 = processSvfStage(st.svf2, sig, svfG, kN);
            sig = s2.lp + s2.hp;
            auto s3 = processSvfStage(st.svf3, sig, gHigh, kN);
            out = s3.lp + s3.hp;
            if (slope24dB)
                out = processSvfStage(st.svf4, out, svfG, 1.3f).lp * 0.35f + out * 0.65f;
            break;
        }

        case Model::hpPeak:
        {
            // High-pass combined with an offset resonant peak above cutoff
            const auto s1 = processSvfStage(st.svf1, x, svfG, juce::jmax(0.25f, svfKStage));
            float sig = s1.hp;
            if (slope24dB)
                sig = processSvfStage(st.svf2, sig, svfG, 1.15f).hp;
            const float peakHz = juce::jlimit(50.0f, (float) sampleRate * 0.44f, cutoffHz * (1.35f + fat * 1.65f));
            const float gPeak = std::tan(juce::MathConstants<float>::pi * peakHz / (float) sampleRate);
            const auto pStage = processSvfStage(st.svf3, sig, gPeak, juce::jlimit(0.10f, 0.85f, svfK * 0.8f));
            const float boost = juce::jmap(resonance, 0.5f, 9.5f, 0.35f, 2.4f);
            out = softLimit(sig + pStage.bp * boost, 0.95f, 0.5f);
            break;
        }

        case Model::ringFilter:
        {
            // Cutoff-tuned sine ring modulator blended with a resonant LP/BP filter
            st.ringPhase += juce::MathConstants<float>::twoPi * cutoffHz / (float) sampleRate;
            if (st.ringPhase >= juce::MathConstants<float>::twoPi)
                st.ringPhase -= juce::MathConstants<float>::twoPi;
            const float carrier = std::sin(st.ringPhase);
            const float ringDepth = 0.55f + fat * 0.45f;   // clearly ring-modulated already at FAT 0
            const float modulated = x * (1.0f - ringDepth) + (x * carrier * 1.45f) * ringDepth;
            const auto s1 = processSvfStage(st.svf1, modulated, svfG, juce::jmax(0.15f, svfKStage));
            out = slope24dB ? processSvfStage(st.svf2, s1.lp, svfG, 1.1f).lp : (0.72f * s1.lp + 0.28f * s1.bp);
            out = softLimit(out, 0.95f, 0.5f);
            break;
        }

        case Model::bitCrushLp:
        {
            // Cutoff-coupled sample-rate & bit-depth reduction feeding a warm resonant LP
            const float crushRate = juce::jlimit(200.0f, (float) sampleRate, cutoffHz * 2.4f);
            st.crushPhase += crushRate / (float) sampleRate;
            if (st.crushPhase >= 1.0f)
            {
                st.crushPhase -= std::floor(st.crushPhase);
                const float bits = juce::jmap(fat, 0.0f, 1.0f, 8.0f, 2.5f);
                const float levels = std::pow(2.0f, bits - 1.0f);
                st.crushHold = std::round(juce::jlimit(-1.5f, 1.5f, x) * levels) / levels;
            }
            const float crushed = x * 0.18f + st.crushHold * 0.82f;
            const auto s1 = processSvfStage(st.svf1, crushed, svfG, juce::jmax(0.15f, svfKStage));
            out = slope24dB ? processSvfStage(st.svf2, s1.lp, svfG, svfKStage).lp : s1.lp;
            out = softLimit(out, 0.95f, 0.5f);
            break;
        }

        case Model::phaser8P:
        {
            // Lush 8-pole cascaded allpass phaser with 4 deep sweeping notches
            const float w = juce::jlimit(0.001f, 0.95f,
                std::tan(juce::MathConstants<float>::pi * cutoffHz / (float) sampleRate));
            const float coeff = (w - 1.0f) / (w + 1.0f);
            const float fb = juce::jmap(resonance, 0.5f, 9.5f, 0.18f, 0.88f);
            float sig = x - st.phaserFeedback * fb;
            const int stages = slope24dB ? 8 : 6;
            for (int i = 0; i < stages; ++i)
            {
                const float y = coeff * sig + st.apState[(size_t) i];
                st.apState[(size_t) i] = sig - coeff * y;
                sig = y;
            }
            st.phaserFeedback = std::tanh(sig);
            out = 0.56f * (x + sig * (0.85f + fat * 0.25f));
            break;
        }

        default:
            break;
    }

    if (! std::isfinite(out))
    {
        st.reset();
        return 0.0f;
    }

    return out;
}

float MultiFilter::computeVisualResponseDb(Model model,
                                           int slopeChoice,
                                           float cutoffHz,
                                           float resonance,
                                           float fatAmount,
                                           float freqHz) noexcept
{
    constexpr double sr = 48000.0;
    const int poles = polesForSlopeChoice(slopeChoice);
    const bool use24dB = poles >= 4;
    const int stages = poles >= 8 ? 4 : (poles >= 6 ? 3 : (poles >= 4 ? 2 : 1));
    const double q = stages > 1 ? std::pow(juce::jmax(0.5, (double) resonance), 1.0 / (double) stages)
                                : juce::jmax(0.5, (double) resonance);

    auto evalBiquad = [&](int type, double fc, double qVal) -> double
    {
        const double phi = 2.0 * juce::MathConstants<double>::pi * freqHz / sr;
        const double wc = 2.0 * juce::MathConstants<double>::pi * juce::jlimit(20.0, 20000.0, fc) / sr;
        const double alpha = std::sin(wc) / (2.0 * juce::jmax(0.3, qVal));
        const double cosWc = std::cos(wc);
        const double a0 = 1.0 + alpha, a1 = -2.0 * cosWc, a2 = 1.0 - alpha;
        double b0 = 0.0, b1 = 0.0, b2 = 0.0;

        if (type == 0)      { b0 = (1.0 - cosWc) * 0.5; b1 = 1.0 - cosWc; b2 = b0; }          // LP
        else if (type == 1) { b0 = alpha; b1 = 0.0; b2 = -alpha; }                             // BP
        else if (type == 2) { b0 = (1.0 + cosWc) * 0.5; b1 = -(1.0 + cosWc); b2 = b0; }        // HP
        else                { b0 = 1.0; b1 = -2.0 * cosWc; b2 = 1.0; }                         // Notch

        const std::complex<double> z1 = std::polar(1.0, -phi);
        const std::complex<double> z2 = z1 * z1;
        return std::abs((b0 + b1 * z1 + b2 * z2) / (a0 + a1 * z1 + a2 * z2));
    };

    // The newer models are drawn with the response they are closest to
    if (model == Model::twinPeak)
    {
        const double peaks = evalBiquad(1, cutoffHz, q * 2.0)
                           + 0.8 * evalBiquad(1, cutoffHz * (1.5 + fatAmount * 2.5), q * 2.0)
                           + 0.3 * evalBiquad(0, cutoffHz, 0.7);
        return (float) juce::jlimit(-48.0, 24.0, juce::Decibels::gainToDecibels(juce::jmax(1.0e-5, peaks)) + 3.0);
    }
    if (model == Model::gritLp)                                    model = Model::lpClean;
    if (model == Model::gritHp || model == Model::ladderHp)       model = Model::hpClean;
    if (model == Model::ladderBp)                                 model = Model::bpClean;

    double db = 0.0;
    const double fatBoostDb = (freqHz < 220.0f)
        ? (double) fatAmount * 7.5 * (1.0 - (double) freqHz / 220.0)
        : 0.0;

    switch (model)
    {
        case Model::lpClean:
        case Model::bpClean:
        case Model::hpClean:
        case Model::fatLp:
        {
            const int type = model == Model::bpClean ? 1 : (model == Model::hpClean ? 2 : 0);
            const auto stageDb = [&](double qVal)
            {
                return juce::Decibels::gainToDecibels(juce::jmax(1.0e-5, evalBiquad(type, cutoffHz, qVal)));
            };
            // The clean models' first stage carries the extra resonance at the top of the RES range
            const double qFirst = model == Model::fatLp ? q
                                : juce::jmin(400.0, q * (double) screamQMultiplier(screamAmount(resonance)));
            if (poles == 1)       db = stageDb(0.5) * 0.5;                        // one gentle pole
            else if (poles == 3)  db = stageDb(qFirst) + stageDb(0.7071) * 0.5;   // 12 dB stage + one pole
            else                  db = stageDb(qFirst) + stageDb(q) * (double) (stages - 1);
            if (model == Model::fatLp) db += (freqHz < cutoffHz ? 2.2 * (double) fatAmount : 0.0);
            break;
        }
        case Model::ladderLp:
        case Model::acidLp:
        {
            // Resonance grows towards self-oscillation at the top of the range
            const double qLad = juce::jmax(0.55, (double) resonance * (model == Model::acidLp ? 2.4 : 1.6));
            db = juce::Decibels::gainToDecibels(juce::jmax(1.0e-5, evalBiquad(0, cutoffHz, std::sqrt(qLad))))
               * (poles == 2 ? 1.15 : (double) poles * 0.5);
            break;
        }
        case Model::notch:
        {
            db = juce::Decibels::gainToDecibels(juce::jmax(1.0e-4, evalBiquad(3, cutoffHz, q)));
            if (use24dB) db *= 1.8;
            break;
        }
        case Model::peak:
        {
            const double bpMag = evalBiquad(1, cutoffHz, q);
            const double boost = juce::jmap((double) resonance, 0.5, 9.5, 0.35, 3.2);
            db = juce::Decibels::gainToDecibels(1.0 + bpMag * boost * (use24dB ? 1.45 : 1.0));
            break;
        }
        case Model::lpNotch:
        {
            const double lp = evalBiquad(0, cutoffHz, q);
            const double notchF = juce::jlimit(40.0, 18000.0, (double) cutoffHz * (0.45 + (double) fatAmount * 0.85));
            const double nt = evalBiquad(3, notchF, 1.0 / 1.6);
            db = juce::Decibels::gainToDecibels(juce::jmax(1.0e-5, lp * nt * (use24dB ? lp : 1.0)));
            break;
        }
        case Model::combPos:
        case Model::combNeg:
        {
            const double cf = juce::jlimit(25.0, 4500.0, (double) cutoffHz);
            const double fb = juce::jmap((double) resonance, 0.5, 9.5, 0.25, 0.88)
                * (model == Model::combPos ? 1.0 : -1.0);
            const double angle = juce::MathConstants<double>::twoPi * (double) freqHz / cf;
            const std::complex<double> denom = 1.0 - fb * std::polar(1.0, -angle);
            db = juce::Decibels::gainToDecibels(juce::jmax(1.0e-4, 0.65 / std::abs(denom)));
            break;
        }
        case Model::formant:
        {
            static constexpr std::array<std::array<double, 3>, 5> vowels {{
                { 730.0, 1090.0, 2440.0 },
                { 530.0, 1840.0, 2480.0 },
                { 270.0, 2290.0, 3010.0 },
                { 570.0,  840.0, 2410.0 },
                { 300.0,  870.0, 2240.0 }
            }};
            const float morph = juce::mapFromLog10(juce::jlimit(20.0f, 20000.0f, cutoffHz), 20.0f, 20000.0f) * 4.0f;
            const int i0 = juce::jlimit(0, 3, (int) morph);
            const double frac = (double) (morph - (float) i0);
            const double shift = 0.72 + (double) fatAmount * 0.65;
            const double qF = juce::jmap((double) resonance, 0.5, 9.5, 3.5, 12.0);
            double sum = 0.12;
            for (int b = 0; b < 3; ++b)
            {
                const double f = (vowels[(size_t) i0][(size_t) b]
                    + (vowels[(size_t) (i0 + 1)][(size_t) b] - vowels[(size_t) i0][(size_t) b]) * frac) * shift;
                const double w = b == 0 ? 1.15 : (b == 1 ? 0.85 : 0.55);
                sum += w * evalBiquad(1, f, qF);
            }
            db = juce::Decibels::gainToDecibels(juce::jmax(1.0e-4, sum));
            break;
        }
        case Model::phaser4P:
        {
            // 4-pole allpass + dry shows two distinct phase-cancellation notches
            const double ratio = (double) freqHz / juce::jmax(20.0, (double) cutoffHz);
            const double phase = -8.0 * std::atan(ratio);
            const double depth = juce::jmap((double) resonance, 0.5, 9.5, 0.45, 0.96);
            const double mag = std::abs(1.0 + depth * std::polar(1.0, phase)) * 0.55;
            db = juce::Decibels::gainToDecibels(juce::jmax(1.0e-4, mag));
            break;
        }
        case Model::allpass:
        {
            // Visualize phase shift subtly as a curved S-line around 0 dB so user sees cutoff movement!
            const double ratio = (double) freqHz / juce::jmax(20.0, (double) cutoffHz);
            const double phaseShift = std::atan(ratio) / juce::MathConstants<double>::halfPi; // 0..1
            db = (0.5 - phaseShift) * (use24dB ? 24.0 : 14.0);
            break;
        }
        case Model::screamLp:
        case Model::smoothLp:
        case Model::silkLp:
        {
            const double qVal = model == Model::screamLp ? juce::jmax(0.7, (double) resonance * 1.45)
                              : (model == Model::smoothLp ? juce::jmax(0.6, (double) resonance * 0.95)
                                                       : juce::jmax(0.55, (double) resonance * 0.85));
            const double lp1 = evalBiquad(0, cutoffHz, qVal);
            double mag = lp1;
            if (model == Model::smoothLp)
                mag += evalBiquad(1, cutoffHz, qVal) * (0.30 + (double) fatAmount * 0.25);
            if (use24dB || model == Model::silkLp)
                mag *= evalBiquad(0, cutoffHz, 0.85);
            if (model == Model::silkLp)
                mag += 0.05 * (1.0 + (double) fatAmount);
            db = juce::Decibels::gainToDecibels(juce::jmax(1.0e-5, mag));
            break;
        }
        case Model::subZeroLp:
        {
            const double lp = evalBiquad(0, cutoffHz, q) * evalBiquad(0, cutoffHz, q);
            const double sub = evalBiquad(0, 115.0, 0.707) * (0.25 + (double) fatAmount * 0.55);
            db = juce::Decibels::gainToDecibels(juce::jmax(1.0e-5, lp + sub));
            break;
        }
        case Model::screamBp:
        {
            const double mag = evalBiquad(1, cutoffHz, juce::jmax(0.8, (double) resonance * 1.45))
                             * (use24dB ? evalBiquad(1, cutoffHz, 1.1) : 1.0);
            db = juce::Decibels::gainToDecibels(juce::jmax(1.0e-5, mag)) + 3.0;
            break;
        }
        case Model::vocalBp:
        {
            const double f2 = juce::jlimit(60.0, 18000.0, (double) cutoffHz * (1.85 + (double) fatAmount * 1.35));
            const double qV = juce::jmax(1.4, (double) resonance * 1.3);
            const double sum = 1.15 * evalBiquad(1, cutoffHz, qV) + 0.85 * evalBiquad(1, f2, qV * 0.9);
            db = juce::Decibels::gainToDecibels(juce::jmax(1.0e-5, sum)) + 2.0;
            break;
        }
        case Model::wideBand:
        {
            const double spread = 1.35 + (double) fatAmount * 2.2;
            const double fLo = juce::jlimit(20.0, 18000.0, (double) cutoffHz / spread);
            const double fHi = juce::jlimit(40.0, 19500.0, (double) cutoffHz * spread);
            double mag = evalBiquad(2, fLo, q) * evalBiquad(0, fHi, q);
            if (use24dB)
                mag *= evalBiquad(2, fLo, 0.9) * evalBiquad(0, fHi, 0.9);
            db = juce::Decibels::gainToDecibels(juce::jmax(1.0e-5, mag));
            break;
        }
        case Model::resoMorphBp:
        {
            const double lp = evalBiquad(0, cutoffHz, q);
            const double bp = evalBiquad(1, cutoffHz, q);
            const double hp = evalBiquad(2, cutoffHz, q);
            double mag = 0.0;
            if (fatAmount < 0.5f)
                mag = bp * (1.0 - (double) fatAmount * 2.0) + lp * ((double) fatAmount * 2.0);
            else
                mag = lp * (1.0 - ((double) fatAmount - 0.5) * 2.0) + hp * (((double) fatAmount - 0.5) * 2.0);
            if (use24dB)
                mag *= mag;
            db = juce::Decibels::gainToDecibels(juce::jmax(1.0e-5, mag));
            break;
        }
        case Model::screamHp:
        case Model::acidHp:
        {
            const double qH = juce::jmax(0.8, (double) resonance * (model == Model::acidHp ? 1.8 : 1.5));
            double mag = evalBiquad(2, cutoffHz, qH);
            if (use24dB)
                mag *= evalBiquad(2, cutoffHz, 0.95);
            db = juce::Decibels::gainToDecibels(juce::jmax(1.0e-5, mag));
            break;
        }
        case Model::airShelfHp:
        {
            double mag = evalBiquad(2, cutoffHz, q) * (use24dB ? evalBiquad(2, cutoffHz, 0.9) : 1.0);
            const double airHz = juce::jlimit(1200.0, 19000.0, (double) cutoffHz * 3.0 + 1600.0);
            const double airBoost = 0.35 + (double) fatAmount * 0.85;
            mag *= (1.0 + airBoost * evalBiquad(2, airHz, 0.8));
            db = juce::Decibels::gainToDecibels(juce::jmax(1.0e-5, mag));
            break;
        }
        case Model::vowelAeiou:
        {
            static constexpr std::array<std::array<double, 4>, 5> vowels4 {{
                { 800.0, 1150.0, 2900.0, 3900.0 },
                { 400.0, 2000.0, 2650.0, 3600.0 },
                { 280.0, 2350.0, 3100.0, 4000.0 },
                { 450.0,  800.0, 2830.0, 3800.0 },
                { 325.0,  700.0, 2530.0, 3500.0 }
            }};
            const float morph = juce::mapFromLog10(juce::jlimit(20.0f, 20000.0f, cutoffHz), 20.0f, 20000.0f) * 4.0f;
            const int i0 = juce::jlimit(0, 3, (int) morph);
            const double frac = (double) (morph - (float) i0);
            const double shift = 0.65 + (double) fatAmount * 0.80;
            const double qF = juce::jmap((double) resonance, 0.5, 9.5, 5.5, 16.0);
            double sum = 0.08;
            for (int b = 0; b < 4; ++b)
            {
                const double f = (vowels4[(size_t) i0][(size_t) b]
                    + (vowels4[(size_t) (i0 + 1)][(size_t) b] - vowels4[(size_t) i0][(size_t) b]) * frac) * shift;
                const double w = b == 0 ? 1.1 : (b == 1 ? 0.95 : (b == 2 ? 0.65 : 0.45));
                sum += w * evalBiquad(1, f, qF);
            }
            db = juce::Decibels::gainToDecibels(juce::jmax(1.0e-4, sum));
            break;
        }
        case Model::diffuserComb:
        {
            const double cf = juce::jlimit(30.0, 4200.0, (double) cutoffHz);
            const double fb = juce::jmap((double) resonance, 0.5, 9.5, 0.25, 0.86);
            const double a1 = juce::MathConstants<double>::twoPi * (double) freqHz / cf;
            const double a2 = a1 * (1.015 + (double) fatAmount * 0.18);
            const std::complex<double> denom = 1.0 - fb * (0.55 * std::polar(1.0, -a1) - 0.45 * std::polar(1.0, -a2));
            db = juce::Decibels::gainToDecibels(juce::jmax(1.0e-4, 0.65 / std::abs(denom)));
            break;
        }
        case Model::tripleNotch:
        {
            const double ratio = 1.45 + (double) fatAmount * 1.15;
            const double n1 = evalBiquad(3, juce::jlimit(35.0, 18000.0, (double) cutoffHz / ratio), juce::jmax(1.0, q));
            const double n2 = evalBiquad(3, cutoffHz, juce::jmax(1.0, q));
            const double n3 = evalBiquad(3, juce::jlimit(55.0, 19500.0, (double) cutoffHz * ratio), juce::jmax(1.0, q));
            db = juce::Decibels::gainToDecibels(juce::jmax(1.0e-4, n1 * n2 * n3));
            break;
        }
        case Model::hpPeak:
        {
            const double hp = evalBiquad(2, cutoffHz, q) * (use24dB ? evalBiquad(2, cutoffHz, 0.9) : 1.0);
            const double pHz = juce::jlimit(50.0, 19500.0, (double) cutoffHz * (1.35 + (double) fatAmount * 1.65));
            const double pk = evalBiquad(1, pHz, juce::jmax(1.2, q * 1.25));
            const double boost = juce::jmap((double) resonance, 0.5, 9.5, 0.35, 2.4);
            db = juce::Decibels::gainToDecibels(juce::jmax(1.0e-5, hp * (1.0 + pk * boost)));
            break;
        }
        case Model::ringFilter:
        {
            const double lp = evalBiquad(0, cutoffHz, q);
            const double ripple = 1.0 + (0.4 + 0.3 * (double) fatAmount)
                                      * std::cos(juce::MathConstants<double>::pi * (double) freqHz / juce::jmax(40.0, (double) cutoffHz));
            db = juce::Decibels::gainToDecibels(juce::jmax(1.0e-5, lp * juce::jmax(0.25, ripple)));
            break;
        }
        case Model::bitCrushLp:
        {
            const double lp = evalBiquad(0, cutoffHz, q) * (use24dB ? evalBiquad(0, cutoffHz, q) : 1.0);
            const double alias = 1.0 + (0.12 + 0.35 * (double) fatAmount)
                                     * std::abs(std::sin(juce::MathConstants<double>::twoPi * (double) freqHz / juce::jmax(120.0, (double) cutoffHz * 2.4)));
            db = juce::Decibels::gainToDecibels(juce::jmax(1.0e-5, lp * alias));
            break;
        }
        case Model::phaser8P:
        {
            const double ratio = (double) freqHz / juce::jmax(20.0, (double) cutoffHz);
            const double phase = (use24dB ? -16.0 : -12.0) * std::atan(ratio);
            const double depth = juce::jmap((double) resonance, 0.5, 9.5, 0.48, 0.96);
            const double mag = std::abs(1.0 + depth * std::polar(1.0, phase)) * 0.55;
            db = juce::Decibels::gainToDecibels(juce::jmax(1.0e-4, mag));
            break;
        }
        default:
            break;
    }

    return (float) (db + fatBoostDb);
}
