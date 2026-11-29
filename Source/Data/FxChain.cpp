#include "FxChain.h"
#include <cmath>

namespace
{
inline float onePoleCoeff(float cutoffHz, double sampleRate) noexcept
{
    return 1.0f - std::exp(-2.0f * juce::MathConstants<float>::pi * cutoffHz / (float) sampleRate);
}

inline float readRingInterpolated(const std::vector<float>& line, int writePos, float delaySamples) noexcept
{
    const int length = (int) line.size();
    float readPos = (float) writePos - delaySamples;
    while (readPos < 0.0f)
        readPos += (float) length;
    const int i0 = ((int) readPos) % length;
    const int i1 = (i0 + 1) % length;
    const float frac = readPos - std::floor(readPos);
    return line[(size_t) i0] + (line[(size_t) i1] - line[(size_t) i0]) * frac;
}
}

juce::StringArray FxChain::getFilterTypeNames()
{
    juce::StringArray names { "Low Pass", "High Pass", "Band Pass", "Notch" };
    const auto models = MultiFilter::getModelNames();
    for (int type = names.size(); type < MultiFilter::modelCount; ++type)
        names.add(models[(int) filterModelForType(type)]);
    return names;
}

MultiFilter::Model FxChain::filterModelForType(int type) noexcept
{
    using M = MultiFilter::Model;
    static constexpr std::array<M, MultiFilter::modelCount> models {
        M::lpClean, M::hpClean, M::bpClean, M::notch,
        M::ladderLp, M::acidLp, M::fatLp, M::peak, M::lpNotch, M::combPos, M::combNeg, M::formant,
        M::phaser4P, M::allpass, M::gritLp, M::gritHp, M::twinPeak, M::ladderHp, M::ladderBp,
        M::screamLp, M::smoothLp, M::subZeroLp, M::silkLp,
        M::screamBp, M::vocalBp, M::wideBand, M::resoMorphBp,
        M::screamHp, M::acidHp, M::airShelfHp,
        M::vowelAeiou, M::diffuserComb, M::tripleNotch, M::hpPeak, M::ringFilter, M::bitCrushLp, M::phaser8P };
    return models[(size_t) juce::jlimit(0, MultiFilter::modelCount - 1, type)];
}

namespace
{
// One modulated tap of a chorus mode: where its LFO starts, how fast it runs against RATE,
// and how far the right channel's LFO is shifted at full SPREAD (all in cycles).
struct ChorusVoice { float phase, rateRatio, stereoShift; };
struct ChorusMode
{
    int voices;
    std::array<ChorusVoice, 4> voice;
    float swingMs;      // delay swing at full DEPTH
    float voiceGain;
    int lfoShape;       // 0 sine, 1 triangle, 2 slow sine with a faster one riding on it
};

const ChorusMode& chorusMode(int mode) noexcept
{
    static const std::array<ChorusMode, 4> modes {{
        // Wide: two lines a quarter cycle apart on a triangle, the right channel in antiphase to the left
        { 2, {{ { 0.0f, 1.0f, 0.5f }, { 0.25f, 1.0f, 0.5f }, {}, {} }}, 2.5f, 0.70f, 1 },
        // Ensemble: three phases a third of a cycle apart, each with a fast shimmer on top
        { 3, {{ { 0.0f, 1.0f, 0.25f }, { 1.0f / 3.0f, 1.0f, 0.25f }, { 2.0f / 3.0f, 1.0f, 0.25f }, {} }}, 4.0f, 0.58f, 2 },
        // Quad: four voices at unrelated speeds
        { 4, {{ { 0.0f, 1.0f, 0.5f }, { 0.25f, 1.31f, 0.3f }, { 0.5f, 0.77f, 0.7f }, { 0.75f, 1.62f, 0.4f } }}, 5.0f, 0.50f, 0 },
        // Vibrato: one line, pitch wobble; set MIX to 100% for the pure effect
        { 1, {{ { 0.0f, 1.0f, 0.25f }, {}, {}, {} }}, 3.0f, 1.0f, 0 }
    }};
    return modes[(size_t) juce::jlimit(0, (int) modes.size() - 1, mode - 1)];
}

inline float chorusLfo(int shape, double phase) noexcept
{
    const float p = (float) (phase - std::floor(phase));
    if (shape == 1)
        return 4.0f * std::abs(p - 0.5f) - 1.0f;
    const float sine = std::sin(juce::MathConstants<float>::twoPi * p);
    if (shape == 2)
        return 0.75f * sine + 0.25f * std::sin(juce::MathConstants<float>::twoPi * (float) (phase * 6.1));
    return sine;
}
}

int FxChain::chorusVoicesForMode(int mode) noexcept
{
    return mode <= 0 ? 3 : chorusMode(mode).voices;
}

void FxChain::prepare(const juce::dsp::ProcessSpec& spec)
{
    sampleRate = spec.sampleRate > 0.0 ? spec.sampleRate : 44100.0;
    juce::dsp::ProcessSpec chorusSpec = spec;
    chorusSpec.maximumBlockSize = juce::jmax<uint32_t>(4096u, spec.maximumBlockSize);
    chorus.prepare(chorusSpec);
    chorus.setCentreDelay(7.0f);
    chorus.setFeedback(0.15f);
    for (auto& line : chorusLines)
        line.assign((size_t) juce::nextPowerOfTwo((int) std::ceil(sampleRate * 0.06) + 16), 0.0f);
    chorusWritePos = 0;
    chorusPhases.fill(0.0);
    static constexpr std::array<float, chorusSmearStages> smearMs { 1.31f, 2.93f, 4.71f };
    for (size_t ch = 0; ch < 2; ++ch)
    {
        chorusPostLines[ch].assign(chorusLines[0].size(), 0.0f);
        for (size_t stage = 0; stage < (size_t) chorusSmearStages; ++stage)   // slightly longer on the right, so the smear is wide
            chorusSmearLines[ch][stage].assign((size_t) juce::jmax(8, juce::roundToInt(sampleRate * 0.001 * smearMs[stage] * (ch == 0 ? 1.0 : 1.09))), 0.0f);
    }
    chorusPostWritePos = 0;
    chorusSmearPos.fill(0);
    chorusDetunePhase = 0.0;
    chorusFeedbackState.fill(0.0f);
    chorusDcState.fill(0.0f);
    chorusLoopLoState.fill(0.0f);
    chorusLoopHiState.fill(0.0f);
    chorusLoState.fill(0.0f);
    chorusHiState.fill(0.0f);

    juce::dsp::ProcessSpec filterSpec = spec;
    filterSpec.numChannels = 2;
    rackFilter.prepare(filterSpec);

    delayLengthSamples = juce::jmax(2048, (int) std::ceil(sampleRate * maxDelaySeconds) + 16);
    delayLineL.assign((size_t) delayLengthSamples, 0.0f);
    delayLineR.assign((size_t) delayLengthSamples, 0.0f);
    delayWritePos = 0;
    smoothedDelaySamples.reset(sampleRate, 0.04);
    smoothedDelaySamples.setCurrentAndTargetValue((float) (sampleRate * 0.25));
    smoothedDelaySamplesR.reset(sampleRate, 0.04);
    smoothedDelaySamplesR.setCurrentAndTargetValue((float) (sampleRate * 0.25));
    delayLpStateL = delayLpStateR = 0.0f;
    delayHpStateL = delayHpStateR = 0.0f;
    delayModPhase = 0.0;
    static constexpr std::array<float, delaySmearStages> delaySmearMs { 4.7f, 7.9f, 12.3f };
    for (size_t ch = 0; ch < 2; ++ch)
    {
        for (size_t stage = 0; stage < (size_t) delaySmearStages; ++stage)
            delaySmearLines[ch][stage].assign((size_t) juce::jmax(8, juce::roundToInt(sampleRate * 0.001 * delaySmearMs[stage] * (ch == 0 ? 1.0 : 1.13))), 0.0f);
        delayShimmerLines[ch].assign((size_t) juce::nextPowerOfTwo((int) std::ceil(sampleRate * 0.085) + 16), 0.0f);
    }
    delaySmearPos.fill(0);
    delayShimmerWritePos = 0;
    delayShimmerPhase = 0.0;
    delaySvfIc1.fill(0.0f);
    delaySvfIc2.fill(0.0f);

    reverb.setSampleRate(sampleRate);
    reverb.reset();
    wetScratch.setSize(2, (int) juce::jmax<uint32_t>(4096u, spec.maximumBlockSize));
    reverbPreLength = juce::jmax(2048, (int) std::ceil(sampleRate * maxReverbPreDelaySeconds) + 16);
    reverbPreL.assign((size_t) reverbPreLength, 0.0f);
    reverbPreR.assign((size_t) reverbPreLength, 0.0f);
    reverbPreWritePos = 0;
    smoothedReverbPreSamples.reset(sampleRate, 0.05);
    smoothedReverbPreSamples.setCurrentAndTargetValue(0.0f);
    reverbModPhase = 0.0;
    reverbPanPhase = 0.0;
    reverbLoState.fill(0.0f);
    reverbHiState.fill(0.0f);

    phaser.prepare(chorusSpec);
    flanger.prepare(chorusSpec);
    flanger.setCentreDelay(2.5f);
    compressor.prepare(chorusSpec);
    dryScratch.setSize(2, (int) chorusSpec.maximumBlockSize);
    eqLow.reset();
    eqMid.reset();
    eqHigh.reset();
    crushHold.fill(0.0f);
    crushCounter = 0;
    tremPhase = 0.0;
    lastGain.fill(1.0f);

    // Prepare new shared FX buffers (zero allocations on audio thread)
    const int tapeLen = juce::jmax(8192, (int) std::ceil(sampleRate * 2.1) + 16);
    const int stutterLen = juce::jmax(4096, (int) std::ceil(sampleRate * 1.1) + 16);
    const int grainLen = juce::jmax(8192, (int) std::ceil(sampleRate * 1.6) + 16);
    const int resLen = juce::jmax(2048, (int) std::ceil(sampleRate / 25.0) + 32);
    const int pitchLen = juce::jmax(4096, (int) std::ceil(sampleRate * 0.25) + 32);
    for (size_t ch = 0; ch < 2; ++ch)
    {
        tapeRing[ch].assign((size_t) tapeLen, 0.0f);
        stutterRing[ch].assign((size_t) stutterLen, 0.0f);
        grainRing[ch].assign((size_t) grainLen, 0.0f);
        pitchRing[ch].assign((size_t) pitchLen, 0.0f);
        for (size_t v = 0; v < (size_t) numResVoices; ++v)
            resLines[ch][v].assign((size_t) resLen, 0.0f);
    }
    for (int e = tapeStopFx; e < numEffects; ++e)
        resetEffectState(e);

    limiterEnv = 1.0f;
    wasActive.fill(false);
    hasRun.fill(false);
    prepared = true;
}

void FxChain::reset()
{
    chorus.reset();
    std::fill(delayLineL.begin(), delayLineL.end(), 0.0f);
    std::fill(delayLineR.begin(), delayLineR.end(), 0.0f);
    delayWritePos = 0;
    delayLpStateL = delayLpStateR = 0.0f;
    delayHpStateL = delayHpStateR = 0.0f;
    for (size_t ch = 0; ch < 2; ++ch)
    {
        for (auto& line : delaySmearLines[ch])
            std::fill(line.begin(), line.end(), 0.0f);
        std::fill(delayShimmerLines[ch].begin(), delayShimmerLines[ch].end(), 0.0f);
    }
    delaySvfIc1.fill(0.0f);
    delaySvfIc2.fill(0.0f);
    reverb.reset();
    std::fill(reverbPreL.begin(), reverbPreL.end(), 0.0f);
    std::fill(reverbPreR.begin(), reverbPreR.end(), 0.0f);
    reverbPreWritePos = 0;
    reverbLoState.fill(0.0f);
    reverbHiState.fill(0.0f);
    phaser.reset();
    flanger.reset();
    compressor.reset();
    eqLow.reset();
    eqMid.reset();
    eqHigh.reset();
    limiterEnv = 1.0f;
    rackFilter.reset();
    for (auto& line : chorusLines)
        std::fill(line.begin(), line.end(), 0.0f);
    for (size_t ch = 0; ch < 2; ++ch)
    {
        std::fill(chorusPostLines[ch].begin(), chorusPostLines[ch].end(), 0.0f);
        for (auto& line : chorusSmearLines[ch])
            std::fill(line.begin(), line.end(), 0.0f);
    }
    chorusFeedbackState.fill(0.0f);
    chorusDcState.fill(0.0f);
    chorusLoopLoState.fill(0.0f);
    chorusLoopHiState.fill(0.0f);
    chorusLoState.fill(0.0f);
    chorusHiState.fill(0.0f);
    for (int e = tapeStopFx; e < numEffects; ++e)
        resetEffectState(e);
}

bool FxChain::isActive(int effect, const Params& params) noexcept
{
    switch (effect)
    {
        case distortion:   return params.distEnable && params.distMix > 0.001f;
        case chorusFx:     return params.chorusEnable && params.chorusMix > 0.001f;
        case delayFx:      return params.delayEnable && params.delayMix > 0.001f;
        case reverbFx:     return params.reverbEnable && params.reverbMix > 0.001f;
        case phaserFx:     return params.phaserEnable && params.phaserMix > 0.001f;
        case flangerFx:    return params.flangerEnable && params.flangerMix > 0.001f;
        case compressorFx: return params.compEnable;
        case eqFx:         return params.eqEnable;
        case crushFx:      return params.crushEnable && params.crushMix > 0.001f;
        case tremoloFx:    return params.tremEnable && params.tremDepth > 0.001f;
        case filterFx:     return params.filterEnable && params.filterMix > 0.001f;
        case tapeStopFx:   return params.tapeEnable && params.tapeMix > 0.001f;
        case stutterFx:    return params.stutterEnable && params.stutterMix > 0.001f;
        case granularFx:   return params.grainEnable && params.grainMix > 0.001f;
        case ringModFx:    return params.ringEnable && params.ringMix > 0.001f;
        case resonatorFx:  return params.resEnable && params.resMix > 0.001f;
        case pitchFx:      return params.pitchEnable && params.pitchMix > 0.001f;
        case transientFx:  return params.transEnable && params.transMix > 0.001f;
        case formantFx:    return params.formantEnable && params.formantMix > 0.001f;
        default:           return false;
    }
}

// Clears the audio state of one effect (delay lines, filter memories, phases); the parameter smoothers keep
// their last value, which is closer to where the effect is about to run than their prepared one. No allocation.
void FxChain::resetEffectState(int effect)
{
    const auto clear = [](auto& container) { std::fill(container.begin(), container.end(), 0.0f); };
    lastGain[(size_t) effect] = 1.0f;

    switch (effect)
    {
        case distortion:
            distHpState.fill(0.0f);
            distLpState.fill(0.0f);
            distDcState.fill(0.0f);
            for (auto& state : distVoicingState)
                state.reset();
            break;

        case chorusFx:
            chorus.reset();
            for (auto& line : chorusLines)
                clear(line);
            chorusWritePos = 0;
            chorusPhases.fill(0.0);
            for (size_t ch = 0; ch < 2; ++ch)
            {
                clear(chorusPostLines[ch]);
                for (auto& line : chorusSmearLines[ch])
                    clear(line);
            }
            chorusPostWritePos = 0;
            chorusSmearPos.fill(0);
            chorusDetunePhase = 0.0;
            chorusFeedbackState.fill(0.0f);
            chorusDcState.fill(0.0f);
            chorusLoopLoState.fill(0.0f);
            chorusLoopHiState.fill(0.0f);
            chorusLoState.fill(0.0f);
            chorusHiState.fill(0.0f);
            break;

        case delayFx:
            clear(delayLineL);
            clear(delayLineR);
            delayWritePos = 0;
            delayLpStateL = delayLpStateR = delayHpStateL = delayHpStateR = 0.0f;
            delayModPhase = 0.0;
            for (size_t ch = 0; ch < 2; ++ch)
            {
                for (auto& line : delaySmearLines[ch])
                    clear(line);
                clear(delayShimmerLines[ch]);
            }
            delaySmearPos.fill(0);
            delayShimmerWritePos = 0;
            delayShimmerPhase = 0.0;
            delaySvfIc1.fill(0.0f);
            delaySvfIc2.fill(0.0f);
            break;

        case reverbFx:
            reverb.reset();
            clear(reverbPreL);
            clear(reverbPreR);
            reverbPreWritePos = 0;
            reverbModPhase = 0.0;
            reverbPanPhase = 0.0;
            reverbLoState.fill(0.0f);
            reverbHiState.fill(0.0f);
            break;

        case phaserFx:     phaser.reset(); break;
        case flangerFx:    flanger.reset(); break;
        case compressorFx: compressor.reset(); break;

        case eqFx:
            eqLow.reset();
            eqMid.reset();
            eqHigh.reset();
            break;

        case crushFx:
            crushHold.fill(0.0f);
            crushCounter = 0;
            break;

        case tremoloFx:
            tremPhase = 0.0;
            break;

        case filterFx:
            rackFilter.reset();
            break;

        case tapeStopFx:
            for (auto& line : tapeRing) clear(line);
            tapeWritePos = 0;
            tapeReadOffset = 0.0;
            tapePhase = 0.0;
            tapeFlutterPhase = 0.0;
            tapeLpState.fill(0.0f);
            break;

        case stutterFx:
            for (auto& line : stutterRing) clear(line);
            stutterCapturePos = 0;
            stutterReadPos = 0.0;
            stutterRepeatCount = 0;
            stutterCapturing = true;
            break;

        case granularFx:
            for (auto& line : grainRing) clear(line);
            grainWritePos = 0;
            grainSpawnPhase = 0.0;
            for (auto& v : grainVoices) v = {};
            grainFbState.fill(0.0f);
            break;

        case ringModFx:
            ringPhaseL = ringPhaseR = 0.0;
            for (auto& a : hilbertA) a.fill(0.0f);
            for (auto& b : hilbertB) b.fill(0.0f);
            ringToneState.fill(0.0f);
            break;

        case resonatorFx:
            for (size_t ch = 0; ch < 2; ++ch)
            {
                for (auto& line : resLines[ch]) clear(line);
                resDampState[ch].fill(0.0f);
                resDcState[ch].fill(0.0f);
            }
            resWritePos.fill(0);
            break;

        case pitchFx:
            for (auto& line : pitchRing) clear(line);
            pitchWritePos = 0;
            pitchPhase.fill(0.0);
            pitchSubPhase.fill(0.0);
            pitchFbState.fill(0.0f);
            break;

        case transientFx:
            transFastEnv = transSlowEnv = 0.0f;
            transGainSmooth = 1.0f;
            break;

        case formantFx:
            for (auto& chArr : formantSvf)
                for (auto& s : chArr) s.reset();
            formantEnvState = 0.0f;
            break;

        default: break;
    }
}

void FxChain::processEffect(int effect, juce::AudioBuffer<float>& buffer, const Params& params)
{
    if (! prepared || ! isRealEffect(effect) || buffer.getNumChannels() <= 0 || buffer.getNumSamples() <= 0)
        return;

    const int numSamples = buffer.getNumSamples();
    const int numChannels = buffer.getNumChannels();

    if (! isActive(effect, params))
    {
        wasActive[(size_t) effect] = false;
        effectLevels[(size_t) effect].store(0.0f, std::memory_order_relaxed);
        return;
    }

    // Off (or not placed, or MIX at zero) until now: whatever the effect still holds is from before
    if (! wasActive[(size_t) effect] && hasRun[(size_t) effect])
        resetEffectState(effect);
    wasActive[(size_t) effect] = hasRun[(size_t) effect] = true;

    // JUCE's chorus, phaser and flanger (and the chorus's wet scratch) hold at most the block size they were
    // prepared for; a host that sends a longer block gets it in pieces of that size (no allocation: the
    // pieces refer to the buffer's own samples)
    const int maxPiece = dryScratch.getNumSamples();
    if ((effect == chorusFx || effect == phaserFx || effect == flangerFx) && maxPiece > 0 && numSamples > maxPiece)
    {
        for (int start = 0; start < numSamples; start += maxPiece)
        {
            juce::AudioBuffer<float> piece(buffer.getArrayOfWritePointers(), numChannels, start,
                                           juce::jmin(maxPiece, numSamples - start));
            if (effect == chorusFx)       processChorus(piece, params);
            else if (effect == phaserFx)  processPhaser(piece, params);
            else                          processFlanger(piece, params);
        }
    }
    else switch (effect)
    {
        case distortion:   processDistortion(buffer, params); break;
        case chorusFx:     processChorus(buffer, params); break;
        case delayFx:      processDelay(buffer, params); break;
        case reverbFx:     processReverb(buffer, params); break;
        case phaserFx:     processPhaser(buffer, params); break;
        case flangerFx:    processFlanger(buffer, params); break;
        case compressorFx: processCompressor(buffer, params); break;
        case eqFx:         processEq(buffer, params); break;
        case crushFx:      processCrush(buffer, params); break;
        case tremoloFx:    processTremolo(buffer, params); break;
        case filterFx:     processFilter(buffer, params); break;
        case tapeStopFx:   processTapeStop(buffer, params); break;
        case stutterFx:    processStutter(buffer, params); break;
        case granularFx:   processGranular(buffer, params); break;
        case ringModFx:    processRingMod(buffer, params); break;
        case resonatorFx:  processResonator(buffer, params); break;
        case pitchFx:      processPitch(buffer, params); break;
        case transientFx:  processTransient(buffer, params); break;
        case formantFx:    processFormant(buffer, params); break;
        default: return;
    }

    // Output gain of this effect, ramped across the block
    const float gain = juce::Decibels::decibelsToGain(juce::jlimit(-24.0f, 24.0f, params.gainDb[(size_t) effect]));
    auto& previous = lastGain[(size_t) effect];
    if (std::abs(gain - 1.0f) > 1.0e-4f || std::abs(previous - 1.0f) > 1.0e-4f)
        for (int ch = 0; ch < numChannels; ++ch)
            buffer.applyGainRamp(ch, 0, numSamples, previous, gain);
    previous = gain;

    effectLevels[(size_t) effect].store(buffer.getMagnitude(0, numSamples), std::memory_order_relaxed);
}

namespace
{
enum class SectionKind { lowPass, highPass, peak, lowShelf, highShelf };

// RBJ cookbook biquads for the distortion voicing
FxChain::DistortionVoicing::Section designSection(SectionKind kind, double sr, double hz, double q, double gainDb) noexcept
{
    const double w0 = juce::MathConstants<double>::twoPi * juce::jlimit(20.0, sr * 0.45, hz) / sr;
    const double cosW = std::cos(w0), sinW = std::sin(w0);
    const double a = std::pow(10.0, gainDb / 40.0);
    const double alpha = sinW / (2.0 * q);
    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a0 = 1.0, a1 = 0.0, a2 = 0.0;

    switch (kind)
    {
        case SectionKind::lowPass:
            b0 = (1.0 - cosW) * 0.5; b1 = 1.0 - cosW; b2 = b0;
            a0 = 1.0 + alpha; a1 = -2.0 * cosW; a2 = 1.0 - alpha;
            break;
        case SectionKind::highPass:
            b0 = (1.0 + cosW) * 0.5; b1 = -(1.0 + cosW); b2 = b0;
            a0 = 1.0 + alpha; a1 = -2.0 * cosW; a2 = 1.0 - alpha;
            break;
        case SectionKind::peak:
            b0 = 1.0 + alpha * a; b1 = -2.0 * cosW; b2 = 1.0 - alpha * a;
            a0 = 1.0 + alpha / a; a1 = -2.0 * cosW; a2 = 1.0 - alpha / a;
            break;
        case SectionKind::lowShelf:
        case SectionKind::highShelf:
        {
            const double sign = kind == SectionKind::highShelf ? -1.0 : 1.0;
            const double beta = 2.0 * std::sqrt(a) * sinW * 0.7071;
            b0 = a * ((a + 1.0) - sign * (a - 1.0) * cosW + beta);
            b1 = sign * 2.0 * a * ((a - 1.0) - sign * (a + 1.0) * cosW);
            b2 = a * ((a + 1.0) - sign * (a - 1.0) * cosW - beta);
            a0 = (a + 1.0) + sign * (a - 1.0) * cosW + beta;
            a1 = -sign * 2.0 * ((a - 1.0) + sign * (a + 1.0) * cosW);
            a2 = (a + 1.0) + sign * (a - 1.0) * cosW - beta;
            break;
        }
    }
    return { (float) (b0 / a0), (float) (b1 / a0), (float) (b2 / a0), (float) (a1 / a0), (float) (a2 / a0) };
}

// Level trim per distortion type in dB at DRIVE 0, 0.1 .. 1 (linear in between), measured with a -6 dBFS
// sawtooth at full wet, so every type follows the same level curve over DRIVE: about +1 dB at 0, +6 dB at
// 0.2, +8 dB from 0.5 on. Order as FxChain::DistortionType.
constexpr std::array<std::array<float, 11>, (size_t) FxChain::DistortionType::count> distortionTrimDb {{
    {{ 2.2f, 0.5f, -0.4f, -1.0f, -1.5f, -2.0f, -2.3f, -2.6f, -2.8f, -3.0f, -3.2f }},   // Soft Tube
    {{ 5.6f, -1.1f, -2.6f, -2.8f, -2.8f, -2.8f, -2.9f, -2.9f, -3.0f, -3.1f, -3.1f }},   // Hard Clip
    {{ 4.2f, -1.7f, -2.7f, -2.1f, -1.0f, -0.8f, -1.1f, -1.0f, -0.6f, -0.7f, -0.9f }},   // Foldback
    {{ 5.8f, 0.6f, 0.2f, 0.6f, 1.1f, 1.6f, 2.0f, 2.4f, 2.8f, 3.1f, 3.4f }},   // Rectify
    {{ 1.0f, 2.8f, 3.3f, 3.2f, 2.7f, 2.1f, 1.5f, 1.0f, 0.7f, 0.0f, -0.2f }},   // Bitcrush
    {{ 4.8f, 1.8f, 0.5f, -0.3f, -0.9f, -1.4f, -1.8f, -2.2f, -2.4f, -2.7f, -2.8f }},   // Tape Sat
    {{ 9.5f, 1.2f, 0.4f, 0.2f, 0.2f, 0.1f, 0.0f, 0.0f, -0.1f, -0.2f, -0.2f }},   // Fuzz
    {{ 6.3f, 1.4f, 0.8f, 0.7f, 0.5f, 0.3f, 0.1f, -0.1f, -0.3f, -0.4f, -0.5f }},   // Diode
    {{ -3.3f, -4.9f, -2.9f, -2.0f, -1.2f, -1.3f, -0.9f, -0.6f, -0.9f, -0.5f, -0.9f }},   // Sine Fold
    {{ 5.6f, -0.3f, -0.8f, -0.9f, -0.9f, -1.0f, -1.0f, -1.1f, -1.1f, -1.2f, -1.2f }},   // Amp Grit
    {{ 3.9f, -0.7f, -1.3f, -1.4f, -1.5f, -1.6f, -1.7f, -1.9f, -2.0f, -2.1f, -2.2f }},   // Bright Bite
    {{ 6.0f, 2.4f, 1.0f, 0.1f, -0.6f, -1.1f, -1.5f, -1.8f, -2.1f, -2.4f, -2.6f }},   // Warm Drive
    {{ 5.8f, -2.4f, -3.0f, -2.8f, -2.7f, -2.6f, -2.6f, -2.6f, -2.7f, -2.7f, -2.7f }},   // Raw Stomp
    {{ 6.8f, 0.6f, 0.6f, 1.0f, 1.2f, 1.3f, 1.4f, 1.6f, 1.7f, 1.9f, 2.2f }},   // Mid Push
    {{ 5.2f, 1.2f, 0.3f, -0.2f, -0.5f, -0.7f, -0.9f, -1.1f, -1.2f, -1.3f, -1.4f }},   // Valve Stage
    {{ 1.0f, 2.5f, 2.9f, 2.6f, 2.0f, 1.4f, 0.8f, 0.4f, 0.0f, -0.5f, -0.1f }},   // Step Quant
    {{ 6.1f, 5.1f, 4.4f, 3.7f, 3.1f, 2.5f, 1.9f, 1.5f, 1.1f, 0.7f, 0.5f }},   // Console Warm
    {{ 3.9f, -3.2f, -2.9f, -2.3f, -1.9f, -1.6f, -1.4f, -1.3f, -1.2f, -1.1f, -1.0f }},   // Metal Chew
}};
}

FxChain::DistortionVoicing FxChain::DistortionVoicing::make(int typeIndex, float driveAmount, double sr) noexcept
{
    using T = DistortionType;
    using K = SectionKind;
    const int index = juce::jlimit(0, (int) T::count - 1, typeIndex);
    const float drive = juce::jlimit(0.0f, 1.0f, driveAmount);

    DistortionVoicing v;
    // The EQ in front deepens with DRIVE, as in a pedal whose gain control also shapes the band it drives:
    // near DRIVE 0 the curve is almost linear and a deep EQ would only colour the clean sound
    const double depth = 0.3 + 0.7 * std::sqrt((double) drive);
    const auto addPre = [&](K kind, double hz, double q, double db)
    {
        const double scaledHz = kind == K::highPass ? 20.0 * std::pow(hz / 20.0, depth) : hz;
        v.pre[(size_t) v.numPre++] = designSection(kind, sr, scaledHz, q, db * depth);
    };
    const auto addPost = [&](K kind, double hz, double q, double db) { v.post[(size_t) v.numPost++] = designSection(kind, sr, hz, q, db); };

    switch (static_cast<T>(index))
    {
        case T::softTube:      // full range, the top just eased
            addPost(K::lowPass, 11000.0, 0.6, 0.0);
            break;
        case T::tapeSat:       // pre-/de-emphasis: the highs saturate first; head bump; soft top
            addPre(K::highShelf, 2500.0, 0.7, 5.0);
            addPost(K::highShelf, 2500.0, 0.7, -6.5);
            addPost(K::peak, 85.0, 1.0, 2.5);
            addPost(K::lowPass, 13000.0, 0.6, 0.0);
            break;
        case T::fuzz:          // fat into the fuzz, scooped mids and a dark top behind it
            addPre(K::lowShelf, 150.0, 0.7, 3.0);
            addPost(K::peak, 900.0, 0.6, -8.0);
            addPost(K::lowPass, 5200.0, 0.7, 0.0);
            break;
        case T::diode:         // squelchy upper mids
            addPost(K::peak, 1500.0, 0.9, 2.5);
            break;
        case T::ampGrit:       // tight preamp with a bright push, then a cabinet: thump, less box, steep top
            addPre(K::highPass, 110.0, 0.7, 0.0);
            addPre(K::peak, 1600.0, 0.7, 5.0);
            addPost(K::lowPass, 4500.0, 1.0, 0.0);
            addPost(K::peak, 120.0, 1.0, 2.5);
            addPost(K::peak, 400.0, 1.0, -3.0);
            break;
        case T::brightBite:    // treble-boosted into the curve (the highs bite first), a presence lift after
            addPre(K::lowShelf, 220.0, 0.7, -4.0);
            addPre(K::highShelf, 1800.0, 0.7, 8.0);
            addPost(K::highShelf, 3000.0, 0.7, 3.0);
            break;
        case T::warmDrive:     // less bass and bite into the curve (no mud), round bottom and dark top after
            addPre(K::lowShelf, 160.0, 0.7, -4.0);
            addPre(K::highShelf, 3000.0, 0.7, -2.0);
            addPost(K::lowShelf, 120.0, 0.7, 3.5);
            addPost(K::lowPass, 5500.0, 0.6, 0.0);
            break;
        case T::rawStomp:      // op-amp pedal: bass held back from the hard clip, a fixed tone filter after
            addPre(K::lowShelf, 400.0, 0.7, -9.0);
            addPre(K::peak, 1500.0, 0.8, 3.0);
            addPost(K::peak, 1600.0, 0.9, 3.0);
            addPost(K::lowPass, 3400.0, 0.8, 0.0);
            break;
        case T::midPush:       // overdrive pedal: only the mids are driven, the lows pass by clean
            addPre(K::highPass, 400.0, 0.5, 0.0);
            addPre(K::peak, 900.0, 0.9, 3.0);
            addPost(K::lowPass, 4500.0, 0.7, 0.0);
            v.cleanLowGain = 0.5f * (float) depth;
            v.cleanLowCoeff = onePoleCoeff(350.0f, sr);
            break;
        case T::valveStage:    // tight bottom, a presence lift
            addPre(K::highPass, 90.0, 0.7, 0.0);
            addPost(K::peak, 2600.0, 0.9, 2.5);
            addPost(K::lowPass, 9000.0, 0.6, 0.0);
            break;
        case T::consoleWarm:   // the lows saturate more than the rest, then come back level
            addPre(K::lowShelf, 110.0, 0.7, 5.0);
            addPost(K::lowShelf, 110.0, 0.7, -4.0);
            addPost(K::highShelf, 12000.0, 0.7, -1.0);
            break;
        case T::metalChew:     // tight and mid-boosted into the clip, scooped with presence after
            addPre(K::highPass, 180.0, 0.7, 0.0);
            addPre(K::peak, 900.0, 0.8, 6.0);
            addPost(K::peak, 500.0, 0.8, -6.0);
            addPost(K::peak, 3200.0, 1.0, 4.0);
            addPost(K::lowPass, 7500.0, 0.7, 0.0);
            break;
        default:               // the raw curves: Hard Clip, Foldback, Rectify, Bitcrush, Sine Fold, Step Quant
            break;
    }

    const auto& trim = distortionTrimDb[(size_t) index];
    const float position = drive * 10.0f;
    const int below = juce::jmin(9, (int) position);
    const float trimDb = trim[(size_t) below] + (trim[(size_t) below + 1] - trim[(size_t) below]) * (position - (float) below);
    v.makeup = juce::Decibels::decibelsToGain(trimDb);
    return v;
}

void FxChain::processDistortion(juce::AudioBuffer<float>& buffer, const Params& params)
{
    const int numChannels = juce::jmin(2, buffer.getNumChannels());
    const int numSamples = buffer.getNumSamples();
    const float mix = juce::jlimit(0.0f, 1.0f, params.distMix);
    const auto shape = DistortionShape::make(params.distType, params.distDrive, params.distBias);
    const auto voicing = DistortionVoicing::make(params.distType, params.distDrive, sampleRate);

    const bool loCutOn = params.distLoCutHz > 21.0f;
    const float loCoeff = onePoleCoeff(juce::jlimit(20.0f, 800.0f, params.distLoCutHz), sampleRate);
    const float tone = juce::jlimit(0.0f, 1.0f, params.distTone);
    const bool toneOn = tone < 0.995f;
    const float toneHz = juce::jmin(700.0f * std::pow(28.0f, tone), (float) sampleRate * 0.45f);
    const float toneCoeff = onePoleCoeff(toneHz, sampleRate);
    const bool dcBlockOn = shape.leavesDcOffset();
    const float dcCoeff = onePoleCoeff(18.0f, sampleRate);
    const float outGain = juce::Decibels::decibelsToGain(juce::jlimit(-24.0f, 12.0f, params.distOutputDb));
    const float inGain = juce::Decibels::decibelsToGain(juce::jlimit(-24.0f, 24.0f, params.distInputDb));

    for (int ch = 0; ch < numChannels; ++ch)
    {
        auto* data = buffer.getWritePointer(ch);
        auto& hp = distHpState[(size_t) ch];
        auto& lp = distLpState[(size_t) ch];
        auto& dc = distDcState[(size_t) ch];
        auto& voiced = distVoicingState[(size_t) ch];

        for (int s = 0; s < numSamples; ++s)
        {
            const float dry = data[s];

            // Pre high-pass: the removed lows bypass the shaper and are added back clean
            float shaperIn = dry;
            float cleanLows = 0.0f;
            if (loCutOn)
            {
                hp += (dry - hp) * loCoeff;
                cleanLows = hp;
                shaperIn = dry - hp;
            }

            float wet = shape.process(voicing.processPre(voiced, shaperIn * inGain));

            if (dcBlockOn)
            {
                dc += (wet - dc) * dcCoeff;
                wet -= dc;
            }
            wet = voicing.processPost(voiced, wet);
            if (toneOn)
            {
                lp += (wet - lp) * toneCoeff;
                wet = lp;
            }

            wet = wet * outGain + cleanLows;
            data[s] = dry + (wet - dry) * mix;
        }
    }
}

void FxChain::processFilter(juce::AudioBuffer<float>& buffer, const Params& params)
{
    const int numChannels = juce::jmin(2, buffer.getNumChannels());
    const int numSamples = buffer.getNumSamples();
    const float mix = juce::jlimit(0.0f, 1.0f, params.filterMix);
    const float targetHz = juce::jlimit(20.0f, (float) sampleRate * 0.45f, params.filterCutoffHz);
    const float startHz = filterSmoothedHz;
    const float resonance = filterResonanceForKnob(params.filterRes);

    rackFilter.setModel(filterModelForType(params.filterType), params.filterSlope);

    // The cutoff glides to its new value in short steps, so a modulated cutoff does not zipper
    constexpr int stepSize = 16;
    for (int start = 0; start < numSamples; start += stepSize)
    {
        const int end = juce::jmin(numSamples, start + stepSize);
        const float hz = startHz + (targetHz - startHz) * (float) end / (float) numSamples;
        rackFilter.setParameters(hz, resonance, params.filterDriveDb, params.filterFat);

        for (int ch = 0; ch < numChannels; ++ch)
        {
            auto* data = buffer.getWritePointer(ch);
            for (int s = start; s < end; ++s)
            {
                const float dry = data[s];
                data[s] = dry + (rackFilter.processSample(ch, dry) - dry) * mix;
            }
        }
    }
    filterSmoothedHz = targetHz;
}

void FxChain::Biquad::setPeak(double sr, double hz, double q, double gainDb) noexcept
{
    const double a = std::pow(10.0, gainDb / 40.0);
    const double w0 = juce::MathConstants<double>::twoPi * juce::jlimit(20.0, sr * 0.45, hz) / sr;
    const double alpha = std::sin(w0) / (2.0 * q);
    const double cosW = std::cos(w0);
    const double a0 = 1.0 + alpha / a;
    b0 = (float) ((1.0 + alpha * a) / a0);
    b1 = (float) ((-2.0 * cosW) / a0);
    b2 = (float) ((1.0 - alpha * a) / a0);
    a1 = (float) ((-2.0 * cosW) / a0);
    a2 = (float) ((1.0 - alpha / a) / a0);
}

void FxChain::Biquad::setShelf(double sr, double hz, double gainDb, bool highShelf) noexcept
{
    const double a = std::pow(10.0, gainDb / 40.0);
    const double w0 = juce::MathConstants<double>::twoPi * juce::jlimit(20.0, sr * 0.45, hz) / sr;
    const double cosW = std::cos(w0);
    const double beta = 2.0 * std::sqrt(a) * (std::sin(w0) * 0.7071);
    const double sign = highShelf ? -1.0 : 1.0; // mirrors the low-shelf formulas
    const double a0 = (a + 1.0) + sign * (a - 1.0) * cosW + beta;
    b0 = (float) (a * ((a + 1.0) - sign * (a - 1.0) * cosW + beta) / a0);
    b1 = (float) (sign * 2.0 * a * ((a - 1.0) - sign * (a + 1.0) * cosW) / a0);
    b2 = (float) (a * ((a + 1.0) - sign * (a - 1.0) * cosW - beta) / a0);
    a1 = (float) (-sign * 2.0 * ((a - 1.0) + sign * (a + 1.0) * cosW) / a0);
    a2 = (float) (((a + 1.0) + sign * (a - 1.0) * cosW - beta) / a0);
}

void FxChain::processPhaser(juce::AudioBuffer<float>& buffer, const Params& params)
{
    phaser.setRate(juce::jlimit(0.01f, 20.0f, params.phaserRate));
    phaser.setDepth(juce::jlimit(0.0f, 1.0f, params.phaserDepth));
    phaser.setCentreFrequency(juce::jlimit(100.0f, 8000.0f, params.phaserCentreHz));
    phaser.setFeedback(juce::jlimit(-0.985f, 0.985f, params.phaserFeedback * 0.985f));
    phaser.setMix(juce::jlimit(0.0f, 1.0f, params.phaserMix));
    juce::dsp::AudioBlock<float> block(buffer);
    phaser.process(juce::dsp::ProcessContextReplacing<float>(block));
}

void FxChain::processFlanger(juce::AudioBuffer<float>& buffer, const Params& params)
{
    flanger.setRate(juce::jlimit(0.01f, 20.0f, params.flangerRate));
    flanger.setDepth(juce::jlimit(0.0f, 1.0f, params.flangerDepth) * 0.9f);
    flanger.setFeedback(juce::jlimit(-0.985f, 0.985f, params.flangerFeedback * 0.985f));
    flanger.setMix(juce::jlimit(0.0f, 1.0f, params.flangerMix));
    juce::dsp::AudioBlock<float> block(buffer);
    flanger.process(juce::dsp::ProcessContextReplacing<float>(block));
}

void FxChain::processCompressor(juce::AudioBuffer<float>& buffer, const Params& params)
{
    const int numChannels = juce::jmin(2, buffer.getNumChannels());
    const int numSamples = buffer.getNumSamples();
    const float mix = juce::jlimit(0.0f, 1.0f, params.compMix);
    const bool parallel = mix < 0.999f && numSamples <= dryScratch.getNumSamples();
    if (parallel)
        for (int ch = 0; ch < numChannels; ++ch)
            dryScratch.copyFrom(ch, 0, buffer, ch, 0, numSamples);

    compressor.setThreshold(juce::jlimit(-60.0f, 0.0f, params.compThresholdDb));
    compressor.setRatio(juce::jlimit(1.0f, 20.0f, params.compRatio));
    compressor.setAttack(juce::jlimit(0.1f, 200.0f, params.compAttackMs));
    compressor.setRelease(juce::jlimit(5.0f, 2000.0f, params.compReleaseMs));
    juce::dsp::AudioBlock<float> block(buffer);
    compressor.process(juce::dsp::ProcessContextReplacing<float>(block));

    if (parallel)
        for (int ch = 0; ch < numChannels; ++ch)
        {
            auto* wet = buffer.getWritePointer(ch);
            const auto* dry = dryScratch.getReadPointer(ch);
            for (int s = 0; s < numSamples; ++s)
                wet[s] = dry[s] + (wet[s] - dry[s]) * mix;
        }
}

void FxChain::processEq(juce::AudioBuffer<float>& buffer, const Params& params)
{
    eqLow.setShelf(sampleRate, 140.0, juce::jlimit(-18.0f, 18.0f, params.eqLowDb), false);
    eqMid.setPeak(sampleRate, juce::jlimit(200.0f, 8000.0f, params.eqMidHz), 0.9, juce::jlimit(-18.0f, 18.0f, params.eqMidDb));
    eqHigh.setShelf(sampleRate, 6000.0, juce::jlimit(-18.0f, 18.0f, params.eqHighDb), true);

    const int numChannels = juce::jmin(2, buffer.getNumChannels());
    for (int ch = 0; ch < numChannels; ++ch)
    {
        auto* data = buffer.getWritePointer(ch);
        for (int s = 0; s < buffer.getNumSamples(); ++s)
            data[s] = eqHigh.process(ch, eqMid.process(ch, eqLow.process(ch, data[s])));
    }
}

void FxChain::processCrush(juce::AudioBuffer<float>& buffer, const Params& params)
{
    const int numChannels = juce::jmin(2, buffer.getNumChannels());
    const float levels = std::pow(2.0f, juce::jlimit(2.0f, 16.0f, params.crushBits) - 1.0f);
    const float rate = juce::jlimit(0.0f, 1.0f, params.crushRate);
    const int period = 1 + (int) (rate * rate * 60.0f);
    const float mix = juce::jlimit(0.0f, 1.0f, params.crushMix);
    auto* left = buffer.getWritePointer(0);
    auto* right = numChannels > 1 ? buffer.getWritePointer(1) : nullptr;

    for (int s = 0; s < buffer.getNumSamples(); ++s)
    {
        if (++crushCounter >= period)
        {
            crushCounter = 0;
            crushHold[0] = std::round(left[s] * levels) / levels;
            crushHold[1] = right != nullptr ? std::round(right[s] * levels) / levels : crushHold[0];
        }
        left[s] += (crushHold[0] - left[s]) * mix;
        if (right != nullptr)
            right[s] += (crushHold[1] - right[s]) * mix;
    }
}

void FxChain::processTremolo(juce::AudioBuffer<float>& buffer, const Params& params)
{
    const int numChannels = juce::jmin(2, buffer.getNumChannels());
    const float depth = juce::jlimit(0.0f, 1.0f, params.tremDepth);
    // STEREO moves the right channel's LFO out of phase: 0 = tremolo, 1 = hard auto-pan
    const float stereoOffset = juce::jlimit(0.0f, 1.0f, params.tremStereo) * juce::MathConstants<float>::pi;
    const float hardness = 1.0f + juce::jlimit(0.0f, 1.0f, params.tremShape) * 9.0f;
    const float norm = 1.0f / std::tanh(hardness);
    const double inc = (double) juce::jlimit(0.01f, 30.0f, params.tremRate) / sampleRate;
    auto* left = buffer.getWritePointer(0);
    auto* right = numChannels > 1 ? buffer.getWritePointer(1) : nullptr;

    for (int s = 0; s < buffer.getNumSamples(); ++s)
    {
        tremPhase += inc;
        tremPhase -= std::floor(tremPhase);
        const float angle = juce::MathConstants<float>::twoPi * (float) tremPhase;
        const auto lfo = [&](float a) { return 0.5f + 0.5f * std::tanh(std::sin(a) * hardness) * norm; };
        left[s] *= 1.0f - depth * lfo(angle);
        if (right != nullptr)
            right[s] *= 1.0f - depth * lfo(angle + stereoOffset);
    }
}

void FxChain::processChorus(juce::AudioBuffer<float>& buffer, const Params& params)
{
    const int numChannels = juce::jmin(2, buffer.getNumChannels());
    const int numSamples = juce::jmin(buffer.getNumSamples(), dryScratch.getNumSamples());
    const float mix = juce::jlimit(0.0f, 1.0f, params.chorusMix);
    const int mode = juce::jlimit(0, getChorusModeNames().size() - 1, params.chorusMode);

    // The wet signal is made on its own, so it can be filtered before it meets the dry signal
    juce::AudioBuffer<float> wet(dryScratch.getArrayOfWritePointers(), numChannels, numSamples);
    for (int ch = 0; ch < numChannels; ++ch)
        wet.copyFrom(ch, 0, buffer, ch, 0, numSamples);

    if (mode != chorusLastMode)
    {
        chorusLastMode = mode;
        chorus.reset();
        for (auto& line : chorusLines)
            std::fill(line.begin(), line.end(), 0.0f);
        chorusFeedbackState.fill(0.0f);
    }

    if (mode == 0)
    {
        chorus.setRate(juce::jlimit(0.01f, 20.0f, params.chorusRate));
        chorus.setDepth(juce::jlimit(0.0f, 1.0f, params.chorusDepth) * 0.55f);
        chorus.setCentreDelay(juce::jlimit(1.0f, 30.0f, params.chorusDelayMs));
        // This mode's loop has no clipper, so it stops just short of running away
        chorus.setFeedback(juce::jlimit(-0.98f, 0.98f, params.chorusFeedback));
        chorus.setMix(1.0f);
        juce::dsp::AudioBlock<float> block(wet);
        chorus.process(juce::dsp::ProcessContextReplacing<float>(block));

        // SPREAD narrows the wet signal towards mono
        if (const float spread = juce::jlimit(0.0f, 1.0f, params.chorusSpread); numChannels == 2 && spread < 0.999f)
        {
            auto* left = wet.getWritePointer(0);
            auto* right = wet.getWritePointer(1);
            for (int s = 0; s < numSamples; ++s)
            {
                const float mid = 0.5f * (left[s] + right[s]);
                left[s] = mid + (left[s] - mid) * spread;
                right[s] = mid + (right[s] - mid) * spread;
            }
        }
    }
    else
    {
        processChorusVoices(wet, params);
    }

    processChorusPost(wet, params);

    // LO CUT / HI CUT on the finished wet signal (the modes after Classic also have them in their feedback loop)
    const bool loCutOn = params.chorusLoCutHz > 21.0f;
    const bool hiCutOn = params.chorusHiCutHz < 19900.0f;
    const float loCoeff = onePoleCoeff(juce::jlimit(20.0f, 2000.0f, params.chorusLoCutHz), sampleRate);
    const float hiCoeff = onePoleCoeff(juce::jlimit(500.0f, (float) sampleRate * 0.45f, params.chorusHiCutHz), sampleRate);

    for (int ch = 0; ch < numChannels; ++ch)
    {
        auto* data = buffer.getWritePointer(ch);
        const auto* wetData = wet.getReadPointer(ch);
        auto& lo = chorusLoState[(size_t) ch];
        auto& hi = chorusHiState[(size_t) ch];
        for (int s = 0; s < numSamples; ++s)
        {
            float w = wetData[s];
            if (loCutOn) { lo += (w - lo) * loCoeff; w -= lo; }
            if (hiCutOn) { hi += (w - hi) * hiCoeff; w = hi; }
            data[s] += (w - data[s]) * mix;
        }
    }
}

void FxChain::processChorusPost(juce::AudioBuffer<float>& wet, const Params& params)
{
    const float targetOffsetMs = juce::jlimit(-20.0f, 20.0f, params.chorusOffsetMs);
    const float cents = juce::jlimit(0.0f, 50.0f, params.chorusDetuneCents);
    const float smear = juce::jlimit(0.0f, 1.0f, params.chorusSmear);
    const bool offsetOn = std::abs(targetOffsetMs) > 0.01f || std::abs(chorusSmoothedOffsetMs) > 0.01f;
    const bool detuneOn = cents > 0.05f;
    const bool smearOn = smear > 0.005f;
    if (! offsetOn && ! detuneOn && ! smearOn)
        return;

    const int numChannels = wet.getNumChannels();
    const int numSamples = wet.getNumSamples();
    const int mask = (int) chorusPostLines[0].size() - 1;
    const float msToSamples = (float) sampleRate * 0.001f;
    const float startOffsetMs = chorusSmoothedOffsetMs;

    // Detune: two overlapping read heads glide through a 30 ms window. Gliding towards the write
    // position plays the sound back faster (up); the right channel glides the other way (down).
    const float windowSamples = 30.0f * msToSamples;
    const double detunePhaseStep = (std::pow(2.0, (double) cents / 1200.0) - 1.0) / (double) windowSamples;
    const float smearGain = 0.72f * smear;

    const auto read = [mask](const std::vector<float>& line, int writePos, float delay) noexcept
    {
        const float readPos = (float) writePos - delay + (float) (mask + 1);
        const int i0 = (int) readPos;
        const float frac = readPos - (float) i0;
        const float a = line[(size_t) (i0 & mask)];
        return a + (line[(size_t) ((i0 + 1) & mask)] - a) * frac;
    };

    for (int s = 0; s < numSamples; ++s)
    {
        const float offsetMs = startOffsetMs + (targetOffsetMs - startOffsetMs) * (float) (s + 1) / (float) numSamples;

        for (int ch = 0; ch < numChannels; ++ch)
        {
            auto& line = chorusPostLines[(size_t) ch];
            auto* data = wet.getWritePointer(ch);
            line[(size_t) chorusPostWritePos] = data[s];

            // Positive OFFSET delays the right channel, negative the left
            const float channelOffset = juce::jmax(0.0f, ch == 1 ? offsetMs : -offsetMs) * msToSamples;
            float out = offsetOn ? read(line, chorusPostWritePos, channelOffset) : data[s];

            if (detuneOn)
            {
                float detuned = 0.0f;
                for (int head = 0; head < 2; ++head)
                {
                    double p = chorusDetunePhase + 0.5 * (double) head;
                    p -= std::floor(p);
                    const float position = ch == 0 ? 1.0f - (float) p : (float) p;   // left: delay shrinks, right: grows
                    const float window = std::sin(juce::MathConstants<float>::pi * (float) p);
                    detuned += window * window * read(line, chorusPostWritePos, channelOffset + 1.0f + position * windowSamples);
                }
                out = out * 0.75f + detuned * 0.6f;
            }

            if (smearOn)
                for (int stage = 0; stage < chorusSmearStages; ++stage)
                {
                    auto& allpass = chorusSmearLines[(size_t) ch][(size_t) stage];
                    const int position = chorusSmearPos[(size_t) stage] % (int) allpass.size();
                    const float delayed = allpass[(size_t) position];
                    const float y = delayed - smearGain * out;
                    allpass[(size_t) position] = out + smearGain * y;
                    out = y;
                }

            data[s] = out;
        }

        chorusPostWritePos = (chorusPostWritePos + 1) & mask;
        for (auto& position : chorusSmearPos)
            if (++position >= (1 << 20))
                position = 0;
        chorusDetunePhase += detunePhaseStep;
        if (chorusDetunePhase >= 1.0)
            chorusDetunePhase -= 1.0;
    }
    chorusSmoothedOffsetMs = targetOffsetMs;
}

void FxChain::processChorusVoices(juce::AudioBuffer<float>& wet, const Params& params)
{
    const auto& mode = chorusMode(params.chorusMode);
    const int numChannels = wet.getNumChannels();
    const int numSamples = wet.getNumSamples();
    const int mask = (int) chorusLines[0].size() - 1;
    const float msToSamples = (float) sampleRate * 0.001f;
    const float targetDelayMs = juce::jlimit(1.0f, 30.0f, params.chorusDelayMs);
    const float startDelayMs = chorusSmoothedDelayMs;
    const float depth = juce::jlimit(0.0f, 1.0f, params.chorusDepth);
    const float feedback = juce::jlimit(-1.1f, 1.1f, params.chorusFeedback);
    const float dcCoeff = onePoleCoeff(25.0f, sampleRate);
    const float spread = juce::jlimit(0.0f, 1.0f, params.chorusSpread);
    const bool loCutOn = params.chorusLoCutHz > 21.0f;
    const bool hiCutOn = params.chorusHiCutHz < 19900.0f;
    const float loCoeff = onePoleCoeff(juce::jlimit(20.0f, 2000.0f, params.chorusLoCutHz), sampleRate);
    const float hiCoeff = onePoleCoeff(juce::jlimit(500.0f, (float) sampleRate * 0.45f, params.chorusHiCutHz), sampleRate);
    const double phaseStep = (double) juce::jlimit(0.01f, 20.0f, params.chorusRate) / sampleRate;

    for (int s = 0; s < numSamples; ++s)
    {
        const float centreMs = startDelayMs + (targetDelayMs - startDelayMs) * (float) (s + 1) / (float) numSamples;
        // The swing never reaches past the centre delay, so a tap cannot run ahead of the write position
        const float swingMs = depth * juce::jmin(mode.swingMs, centreMs - 0.5f);

        for (int ch = 0; ch < numChannels; ++ch)
        {
            auto& line = chorusLines[(size_t) ch];
            auto* data = wet.getWritePointer(ch);
            line[(size_t) chorusWritePos] = data[s] + chorusFeedbackState[(size_t) ch] * feedback;

            float sum = 0.0f, firstTap = 0.0f;
            for (int v = 0; v < mode.voices; ++v)
            {
                const auto& voice = mode.voice[(size_t) v];
                const double phase = chorusPhases[(size_t) v] + (double) voice.phase
                                   + (ch == 1 ? (double) (voice.stereoShift * spread) : 0.0);
                const float delay = (centreMs + swingMs * chorusLfo(mode.lfoShape, phase)) * msToSamples;
                const float readPos = (float) chorusWritePos - delay + (float) (mask + 1);
                const int i0 = (int) readPos;
                const float frac = readPos - (float) i0;
                const float a = line[(size_t) (i0 & mask)];
                const float tap = a + (line[(size_t) ((i0 + 1) & mask)] - a) * frac;
                sum += tap;
                if (v == 0)
                    firstTap = tap;
            }
            // The first line alone feeds back, so the loop gain equals FDBK: past 100% it grows until the
            // soft clipper holds it. LO CUT / HI CUT filter every pass around the loop, and the loop passes
            // no DC, so it howls instead of latching up.
            float loop = firstTap;
            if (loCutOn) { auto& lo = chorusLoopLoState[(size_t) ch]; lo += (loop - lo) * loCoeff; loop -= lo; }
            if (hiCutOn) { auto& hi = chorusLoopHiState[(size_t) ch]; hi += (loop - hi) * hiCoeff; loop = hi; }
            const float clipped = std::tanh(loop);
            auto& dc = chorusDcState[(size_t) ch];
            dc += (clipped - dc) * dcCoeff;
            chorusFeedbackState[(size_t) ch] = clipped - dc;
            data[s] = sum * mode.voiceGain;
        }

        chorusWritePos = (chorusWritePos + 1) & mask;
        for (int v = 0; v < mode.voices; ++v)
        {
            auto& phase = chorusPhases[(size_t) v];
            phase += phaseStep * (double) mode.voice[(size_t) v].rateRatio;
            if (phase >= 64.0)   // whole cycles of the 6.1x shimmer are not exact; wrap rarely
                phase -= 64.0;
        }
    }
    chorusSmoothedDelayMs = targetDelayMs;
}

void FxChain::processDelay(juce::AudioBuffer<float>& buffer, const Params& params)
{
    const int numChannels = buffer.getNumChannels();
    const int numSamples = buffer.getNumSamples();
    if (delayLengthSamples <= 2)
        return;

    double targetSeconds = (double) juce::jlimit(10.0f, 2000.0f, params.delayTimeMs) * 0.001;
    if (params.delaySync)
    {
        const double beats = MusicalTime::getBeatsPerCycle(params.delayDivision);
        const double bpm = juce::jlimit(20.0, 300.0, params.hostBpm);
        targetSeconds = beats * 60.0 / bpm;
    }

    const float targetSamples = (float) juce::jlimit(
        16.0, (double) (delayLengthSamples - 4), targetSeconds * sampleRate);
    smoothedDelaySamples.setTargetValue(targetSamples);

    // The right channel has its own time once LINK is off
    double targetSecondsR = targetSeconds;
    if (! params.delayLink)
        targetSecondsR = params.delaySync
            ? MusicalTime::getBeatsPerCycle(params.delayDivisionR) * 60.0 / juce::jlimit(20.0, 300.0, params.hostBpm)
            : (double) juce::jlimit(10.0f, 2000.0f, params.delayTimeMsR) * 0.001;
    smoothedDelaySamplesR.setTargetValue((float) juce::jlimit(
        16.0, (double) (delayLengthSamples - 4), targetSecondsR * sampleRate));

    const int mode = juce::jlimit(0, (int) numDelayModes - 1, params.delayMode);
    if (mode != delayLastMode)
    {
        // Another mode means another signal path: start it from silence instead of from the old one's echoes
        delayLastMode = mode;
        std::fill(delayLineL.begin(), delayLineL.end(), 0.0f);
        std::fill(delayLineR.begin(), delayLineR.end(), 0.0f);
        delayLpStateL = delayLpStateR = delayHpStateL = delayHpStateR = 0.0f;
        delaySvfIc1.fill(0.0f);
        delaySvfIc2.fill(0.0f);
    }
    const bool lcr = mode == delayLcr;
    const bool filtered = mode == delayFiltered;
    const bool tape = mode == delayTape;
    const bool swing = mode == delaySwing;
    const bool pingPong = params.delayPingPong || swing;

    const float feedback = juce::jlimit(0.0f, 1.0f, params.delayFeedback);
    // Diffuse and Shimmer are the SMEAR / SHIMMER knobs with a floor, so the mode works without touching them
    const float smear = juce::jmax(mode == delayDiffuse ? 0.8f : 0.0f, juce::jlimit(0.0f, 1.0f, params.delaySmear));
    const float shimmer = juce::jmax(mode == delayShimmerMode ? 0.55f : 0.0f, juce::jlimit(0.0f, 1.0f, params.delayShimmer));
    const bool smearOn = smear > 0.005f;
    const bool shimmerOn = shimmer > 0.005f;
    const float smearGain = 0.68f * smear;
    const int shimmerMask = (int) delayShimmerLines[0].size() - 1;
    const float shimmerWindow = (float) sampleRate * 0.08f;
    const double shimmerStep = 1.0 / (double) shimmerWindow;   // one octave up: the read heads close in a sample per sample

    // Filtered: a resonant 12 dB low-pass takes the place of LO CUT / HI CUT, so every repeat is filtered again
    const float svfG = std::tan(juce::MathConstants<float>::pi
                                * juce::jlimit(80.0f, juce::jmin(12000.0f, (float) sampleRate * 0.45f), params.delayFilterHz) / (float) sampleRate);
    const float svfK = 2.0f - 1.96f * juce::jlimit(0.0f, 1.0f, params.delayFilterRes);
    const float svfA1 = 1.0f / (1.0f + svfG * (svfG + svfK));
    const float svfA2 = svfG * svfA1;
    const float svfA3 = svfG * svfA2;
    const float mix = juce::jlimit(0.0f, 1.0f, params.delayMix);
    const float stereo = juce::jlimit(0.0f, 1.0f, params.delayStereo);
    const float wide = juce::jlimit(0.0f, 2.0f, params.delayWide);
    const float detune = juce::jlimit(0.0f, 1.0f, params.delayDetune);

    // Stereo offset pulls the two taps apart; without ping-pong the right tap keeps its slight natural offset.
    // Swing: the hop to one side is short and the hop back long (2:1), so the echoes shuffle
    const float ratioL = (1.0f - 0.25f * stereo) * (swing ? 2.0f / 3.0f : 1.0f);
    const float ratioR = ((pingPong ? 1.0f : 1.008f) + 0.25f * stereo) * (swing ? 4.0f / 3.0f : 1.0f);
    const float maxDelaySamples = (float) (delayLengthSamples - 4);

    // Detune: slow opposed drift of both read heads (up to roughly +/-18 cents at full)
    // Tape adds its own wow on top and runs it a little faster
    const float modDepthSamples = (detune + (tape ? 0.35f : 0.0f)) * (float) sampleRate * 0.0022f;
    const double modInc = (tape ? 0.85 : 0.55) / sampleRate;

    const float hiCoeff = onePoleCoeff(juce::jlimit(400.0f, juce::jmin(tape ? 5200.0f : 20000.0f, (float) sampleRate * 0.45f),
                                                    params.delayHiCutHz), sampleRate);
    const bool loCutOn = params.delayLoCutHz > 21.0f;
    const float loCoeff = onePoleCoeff(juce::jlimit(20.0f, 2000.0f, params.delayLoCutHz), sampleRate);

    auto* left = buffer.getWritePointer(0);
    auto* right = numChannels > 1 ? buffer.getWritePointer(1) : nullptr;

    for (int s = 0; s < numSamples; ++s)
    {
        const float dSamples = smoothedDelaySamples.getNextValue();
        const float dSamplesR = smoothedDelaySamplesR.getNextValue();
        const float inL = left[s];
        const float inR = right != nullptr ? right[s] : inL;

        delayModPhase += modInc;
        if (delayModPhase >= 1.0)
            delayModPhase -= 1.0;
        const float mod = std::sin(juce::MathConstants<float>::twoPi * (float) delayModPhase) * modDepthSamples;

        float tapL, tapR, lcrLeft = 0.0f, lcrCentre = 0.0f;
        if (lcr)
        {
            // One line, three taps: left after one delay time, centre after two, right after three.
            // The third tap is the one that feeds back.
            const float step = juce::jlimit(16.0f, maxDelaySamples / 3.0f, dSamples);
            lcrLeft = readRingInterpolated(delayLineL, delayWritePos, step);
            lcrCentre = readRingInterpolated(delayLineL, delayWritePos, step * 2.0f);
            tapL = tapR = readRingInterpolated(delayLineL, delayWritePos, juce::jmin(maxDelaySamples, step * 3.0f + mod));
        }
        else
        {
            tapL = readRingInterpolated(delayLineL, delayWritePos,
                                        juce::jlimit(16.0f, maxDelaySamples, dSamples * ratioL + mod));
            tapR = readRingInterpolated(delayLineR, delayWritePos,
                                        juce::jlimit(16.0f, maxDelaySamples, dSamplesR * ratioR - mod));
        }

        float wetL, wetR;
        if (filtered)
        {
            float* taps[2] = { &tapL, &tapR };
            float out[2];
            for (size_t ch = 0; ch < 2; ++ch)
            {
                const float v3 = *taps[ch] - delaySvfIc2[ch];
                const float v1 = svfA1 * delaySvfIc1[ch] + svfA2 * v3;
                const float v2 = delaySvfIc2[ch] + svfA2 * delaySvfIc1[ch] + svfA3 * v3;
                delaySvfIc1[ch] = 2.0f * v1 - delaySvfIc1[ch];
                delaySvfIc2[ch] = 2.0f * v2 - delaySvfIc2[ch];
                out[ch] = std::tanh(v2);   // holds the resonance when FDBK and RES are both high
            }
            wetL = out[0];
            wetR = out[1];
        }
        else
        {
            // Two filters shape every repeat: low-pass (HI CUT) then high-pass (LO CUT)
            delayLpStateL += (tapL - delayLpStateL) * hiCoeff;
            delayLpStateR += (tapR - delayLpStateR) * hiCoeff;
            wetL = delayLpStateL;
            wetR = delayLpStateR;
            if (loCutOn)
            {
                delayHpStateL += (wetL - delayHpStateL) * loCoeff;
                delayHpStateR += (wetR - delayHpStateR) * loCoeff;
                wetL -= delayHpStateL;
                wetR -= delayHpStateR;
            }
        }

        if (tape)
        {
            // Tape saturation: unity gain for quiet repeats, rounded off when they get loud
            wetL = std::tanh(wetL * 1.6f) * 0.625f;
            wetR = std::tanh(wetR * 1.6f) * 0.625f;
        }

        if (smearOn)
        {
            float* wets[2] = { &wetL, &wetR };
            for (size_t ch = 0; ch < 2; ++ch)
                for (size_t stage = 0; stage < (size_t) delaySmearStages; ++stage)
                {
                    auto& allpass = delaySmearLines[ch][stage];
                    const size_t position = (size_t) (delaySmearPos[stage] % (int) allpass.size());
                    const float delayed = allpass[position];
                    const float y = delayed - smearGain * *wets[ch];
                    allpass[position] = *wets[ch] + smearGain * y;
                    *wets[ch] = y;
                }
            for (auto& position : delaySmearPos)
                if (++position >= (1 << 20))
                    position = 0;
        }

        // Shimmer: part of what goes back into the line is an octave higher, so each repeat climbs
        float backL = wetL, backR = wetR;
        if (shimmerOn)
        {
            const float sources[2] = { wetL, wetR };
            float* backs[2] = { &backL, &backR };
            for (size_t ch = 0; ch < 2; ++ch)
            {
                auto& line = delayShimmerLines[ch];
                line[(size_t) delayShimmerWritePos] = sources[ch];
                float shifted = 0.0f;
                for (int head = 0; head < 2; ++head)
                {
                    double p = delayShimmerPhase + 0.5 * (double) head;
                    p -= std::floor(p);
                    const float window = std::sin(juce::MathConstants<float>::pi * (float) p);
                    const float readPos = (float) delayShimmerWritePos - (1.0f + (1.0f - (float) p) * shimmerWindow) + (float) (shimmerMask + 1);
                    const int i0 = (int) readPos;
                    const float frac = readPos - (float) i0;
                    const float a = line[(size_t) (i0 & shimmerMask)];
                    shifted += window * window * (a + (line[(size_t) ((i0 + 1) & shimmerMask)] - a) * frac);
                }
                *backs[ch] = sources[ch] * (1.0f - shimmer) + shifted * shimmer;
            }
            delayShimmerWritePos = (delayShimmerWritePos + 1) & shimmerMask;
            delayShimmerPhase += shimmerStep;
            if (delayShimmerPhase >= 1.0)
                delayShimmerPhase -= 1.0;
        }

        // Transparent below unity, soft-saturating above so 100% feedback freezes cleanly without runaway clipping
        const auto softLimitFb = [](float x) noexcept
        {
            const float a = std::abs(x);
            return a <= 1.0f ? x : std::copysign(1.0f + 0.5f * std::tanh((a - 1.0f) * 2.0f), x);
        };

        if (lcr)
        {
            delayLineL[(size_t) delayWritePos] = softLimitFb((inL + inR) * 0.5f + 0.5f * (backL + backR) * feedback);
            delayLineR[(size_t) delayWritePos] = 0.0f;
            wetR = wetR + 0.707f * lcrCentre;
            wetL = lcrLeft + 0.707f * lcrCentre;
        }
        else if (pingPong)
        {
            const float monoIn = (inL + inR) * 0.5f;
            delayLineL[(size_t) delayWritePos] = softLimitFb(monoIn + backR * feedback);
            delayLineR[(size_t) delayWritePos] = softLimitFb(backL * feedback);
        }
        else
        {
            delayLineL[(size_t) delayWritePos] = softLimitFb(inL + backL * feedback);
            delayLineR[(size_t) delayWritePos] = softLimitFb(inR + backR * feedback);
        }

        delayWritePos = (delayWritePos + 1) % delayLengthSamples;

        const float wetMid = 0.5f * (wetL + wetR);
        const float wetSide = 0.5f * (wetL - wetR) * wide;

        left[s] = inL * (1.0f - mix * 0.35f) + (wetMid + wetSide) * mix;
        if (right != nullptr)
            right[s] = inR * (1.0f - mix * 0.35f) + (wetMid - wetSide) * mix;
    }
}

void FxChain::processReverb(juce::AudioBuffer<float>& buffer, const Params& params)
{
    const int numChannels = buffer.getNumChannels();
    const int numSamples = buffer.getNumSamples();
    if (reverbPreLength <= 2 || numSamples <= 0)
        return;
    if (numSamples > wetScratch.getNumSamples()) // host exceeded the prepared block size
        wetScratch.setSize(2, numSamples, false, false, true);

    const float mix = juce::jlimit(0.0f, 1.0f, params.reverbMix);

    juce::Reverb::Parameters rp;
    rp.roomSize = juce::jlimit(0.0f, 1.0f, params.reverbSize);
    rp.damping = juce::jlimit(0.0f, 1.0f, params.reverbDamp);
    rp.width = juce::jlimit(0.0f, 1.0f, params.reverbWidth);
    rp.wetLevel = mix;
    rp.dryLevel = 0.0f; // the dry path is mixed below so the wet signal can be delayed and EQ'd on its own
    rp.freezeMode = params.reverbFreeze ? 1.0f : 0.0f;
    reverb.setParameters(rp);

    // juce::Reverb scales its dry path by 2; keep that so existing presets sound the same.
    const float dryGain = 2.0f * (1.0f - mix * 0.45f);

    smoothedReverbPreSamples.setTargetValue(
        juce::jlimit(0.0f, 250.0f, params.reverbPreDelayMs) * 0.001f * (float) sampleRate);
    const float modAmt = juce::jlimit(0.0f, 1.0f, params.reverbMod);
    const float modDepthSamples = modAmt * (float) sampleRate * 0.003f;
    const double modInc = 0.8 / sampleRate;
    const double panInc = 2.2 / sampleRate;
    const float maxPreSamples = (float) (reverbPreLength - 4);

    auto* left = buffer.getWritePointer(0);
    auto* right = numChannels > 1 ? buffer.getWritePointer(1) : nullptr;
    auto* wetL = wetScratch.getWritePointer(0);
    auto* wetR = wetScratch.getWritePointer(1);

    for (int s = 0; s < numSamples; ++s)
    {
        float inL = left[s];
        float inR = right != nullptr ? right[s] : inL;

        if (params.reverbPingPong)
        {
            // Sweep the reverb send between the channels so the tail bounces side to side
            reverbPanPhase += panInc;
            if (reverbPanPhase >= 1.0)
                reverbPanPhase -= 1.0;
            const float pan = 0.5f + 0.5f * std::sin(juce::MathConstants<float>::twoPi * (float) reverbPanPhase);
            const float mono = 0.5f * (inL + inR);
            inL = mono * 2.0f * (1.0f - pan);
            inR = mono * 2.0f * pan;
        }

        reverbPreL[(size_t) reverbPreWritePos] = inL;
        reverbPreR[(size_t) reverbPreWritePos] = inR;

        reverbModPhase += modInc;
        if (reverbModPhase >= 1.0)
            reverbModPhase -= 1.0;
        const float mod = (1.0f + std::sin(juce::MathConstants<float>::twoPi * (float) reverbModPhase)) * modDepthSamples;
        const float modOpp = 2.0f * modDepthSamples - mod;
        const float pre = smoothedReverbPreSamples.getNextValue();

        wetL[s] = readRingInterpolated(reverbPreL, reverbPreWritePos, juce::jlimit(0.0f, maxPreSamples, pre + mod));
        wetR[s] = readRingInterpolated(reverbPreR, reverbPreWritePos, juce::jlimit(0.0f, maxPreSamples, pre + modOpp));
        reverbPreWritePos = (reverbPreWritePos + 1) % reverbPreLength;
    }

    reverb.processStereo(wetL, wetR, numSamples);

    const bool loCutOn = params.reverbLoCutHz > 21.0f;
    const bool hiCutOn = params.reverbHiCutHz < 19900.0f;
    const float loCoeff = onePoleCoeff(juce::jlimit(20.0f, 2000.0f, params.reverbLoCutHz), sampleRate);
    const float hiCoeff = onePoleCoeff(juce::jlimit(500.0f, juce::jmin(20000.0f, (float) sampleRate * 0.45f),
                                                    params.reverbHiCutHz), sampleRate);

    for (int s = 0; s < numSamples; ++s)
    {
        float wL = wetL[s];
        float wR = wetR[s];

        if (loCutOn)
        {
            reverbLoState[0] += (wL - reverbLoState[0]) * loCoeff;
            reverbLoState[1] += (wR - reverbLoState[1]) * loCoeff;
            wL -= reverbLoState[0];
            wR -= reverbLoState[1];
        }
        if (hiCutOn)
        {
            reverbHiState[0] += (wL - reverbHiState[0]) * hiCoeff;
            reverbHiState[1] += (wR - reverbHiState[1]) * hiCoeff;
            wL = reverbHiState[0];
            wR = reverbHiState[1];
        }

        if (right != nullptr)
        {
            left[s] = left[s] * dryGain + wL;
            right[s] = right[s] * dryGain + wR;
        }
        else
        {
            left[s] = left[s] * dryGain + 0.5f * (wL + wR);
        }
    }
}

void FxChain::processMasterLimiter(juce::AudioBuffer<float>& buffer, bool enable)
{
    if (! enable)
        return;

    const int numChannels = buffer.getNumChannels();
    const int numSamples = buffer.getNumSamples();
    constexpr float ceiling = 0.944f; // -0.5 dBFS clean headroom ceiling
    const float releaseCoeff = std::exp(-1.0f / (float) (sampleRate * 0.06));

    for (int s = 0; s < numSamples; ++s)
    {
        float peak = 0.0f;
        for (int ch = 0; ch < numChannels; ++ch)
            peak = juce::jmax(peak, std::abs(buffer.getSample(ch, s)));

        const float desiredGain = peak > ceiling ? (ceiling / peak) : 1.0f;
        if (desiredGain < limiterEnv)
            limiterEnv = desiredGain;
        else
            limiterEnv = desiredGain + (limiterEnv - desiredGain) * releaseCoeff;

        for (int ch = 0; ch < numChannels; ++ch)
        {
            const float v = buffer.getSample(ch, s) * limiterEnv;
            buffer.setSample(ch, s, std::abs(v) > 0.97f ? std::tanh(v) : v);
        }
    }
}

namespace
{
inline float sanitizeSample(float x) noexcept
{
    return std::isfinite(x) ? juce::jlimit(-4.0f, 4.0f, x) : 0.0f;
}

inline float hannWindow(double phase) noexcept
{
    return 0.5f * (1.0f - std::cos(juce::MathConstants<float>::twoPi * (float) juce::jlimit(0.0, 1.0, phase)));
}
}

//==============================================================================
// 1. TAPE / VINYL: brake, spin-up, half speed, scratch, reverse
//==============================================================================
void FxChain::processTapeStop(juce::AudioBuffer<float>& buffer, const Params& params)
{
    const int numChannels = juce::jmin(2, buffer.getNumChannels());
    const int numSamples = buffer.getNumSamples();
    const int ringLen = (int) tapeRing[0].size();
    if (ringLen < 64 || numSamples <= 0)
        return;

    const int mode = juce::jlimit(0, 4, params.tapeMode);
    const float mix = juce::jlimit(0.0f, 1.0f, params.tapeMix);
    const float speed = juce::jlimit(0.0f, 1.0f, params.tapeSpeed);
    const float curve = juce::jlimit(0.0f, 1.0f, params.tapeCurve);
    const float flutter = juce::jlimit(0.0f, 1.0f, params.tapeFlutter);
    const double bpm = juce::jlimit(40.0, 240.0, params.hostBpm);
    const double beatSamples = sampleRate * 60.0 / bpm;

    // Cycle length from 1/8 beat (fast) up to 4 beats (slow), capped so Reverse (2x) never exceeds ringLen
    const double maxCycle = mode == 4 ? ((double) (ringLen - 64) * 0.48) : (double) (ringLen - 64);
    const double cycleSamples = juce::jlimit(sampleRate * 0.06, maxCycle,
                                             beatSamples * (0.25 + (1.0 - (double) speed) * 3.75));
    const double phaseInc = 1.0 / cycleSamples;
    const double flutterInc = (3.5 + 4.5 * (double) flutter) / sampleRate;
    const float lpCoeff = onePoleCoeff(juce::jmap(flutter, 0.0f, 1.0f, 18000.0f, 3200.0f), sampleRate);

    if (params.tapeTrigger)
    {
        tapePhase = 0.0;
        tapeReadOffset = 0.0;
    }

    auto* left = buffer.getWritePointer(0);
    auto* right = numChannels > 1 ? buffer.getWritePointer(1) : nullptr;
    const float maxDelay = (float) (ringLen - 16);

    for (int s = 0; s < numSamples; ++s)
    {
        const float inL = left[s];
        const float inR = right != nullptr ? right[s] : inL;

        tapeRing[0][(size_t) tapeWritePos] = inL;
        tapeRing[1][(size_t) tapeWritePos] = inR;

        tapePhase += phaseInc;
        if (tapePhase >= 1.0)
        {
            tapePhase -= 1.0;
            tapeReadOffset = 0.0;
        }
        tapeFlutterPhase += flutterInc;
        if (tapeFlutterPhase >= 1.0)
            tapeFlutterPhase -= 1.0;

        const float p = (float) tapePhase;
        const float expPow = 0.45f + curve * 2.5f;
        float delaySamples = 0.0f;
        float edgeEnv = 1.0f;
        constexpr float edge = 0.03f;
        if (p < edge) edgeEnv = p / edge;
        else if (p > 1.0f - edge) edgeEnv = (1.0f - p) / edge;

        switch (mode)
        {
            case 0: // Brake: speed drops 1 -> 0
            {
                const float spd = std::pow(juce::jmax(0.0f, 1.0f - p), expPow);
                tapeReadOffset += (1.0 - (double) spd);
                delaySamples = (float) tapeReadOffset;
                break;
            }
            case 1: // Spin Up: speed rises 0.08 -> 1.0 (d(delay)/ds = 1 - spd >= 0, so d(readPos)/ds = spd)
            {
                const float spd = 0.08f + 0.92f * std::pow(p, expPow);
                tapeReadOffset += (1.0 - (double) spd);
                delaySamples = (float) tapeReadOffset;
                break;
            }
            case 2: // Half-Speed: playback at 0.5x
            {
                const float ratio = 0.5f - curve * 0.15f;
                delaySamples = p * (float) cycleSamples * (1.0f - ratio);
                break;
            }
            case 3: // Scratch: DJ vinyl back-and-forth
            {
                const float scratchDepth = (0.04f + 0.28f * curve) * (float) beatSamples;
                const float wave = 0.5f + 0.5f * std::sin(juce::MathConstants<float>::twoPi * p * 2.0f)
                                               * std::cos(juce::MathConstants<float>::twoPi * p * 3.0f);
                delaySamples = wave * scratchDepth;
                break;
            }
            case 4: // Reverse: d(delay)/ds = 2.0 => d(readPos)/ds = -1.0 (true -1x backwards playback)
            default:
            {
                delaySamples = juce::jlimit(1.0f, maxDelay, 2.0f * p * (float) cycleSamples);
                break;
            }
        }

        const float wow = flutter * 45.0f * (0.5f + 0.5f * std::sin(juce::MathConstants<float>::twoPi * (float) tapeFlutterPhase));
        const float d = juce::jlimit(0.0f, maxDelay, delaySamples + wow);
        float wL = readRingInterpolated(tapeRing[0], tapeWritePos, d) * edgeEnv;
        float wR = readRingInterpolated(tapeRing[1], tapeWritePos, d) * edgeEnv;

        if (flutter > 0.01f)
        {
            tapeLpState[0] += (wL - tapeLpState[0]) * lpCoeff;
            tapeLpState[1] += (wR - tapeLpState[1]) * lpCoeff;
            wL = tapeLpState[0];
            wR = tapeLpState[1];
        }

        left[s] = sanitizeSample(inL + (wL - inL) * mix);
        if (right != nullptr)
            right[s] = sanitizeSample(inR + (wR - inR) * mix);

        tapeWritePos = (tapeWritePos + 1) % ringLen;
    }
}

//==============================================================================
// 2. STUTTER: beat-synced slice repeats
//==============================================================================
void FxChain::processStutter(juce::AudioBuffer<float>& buffer, const Params& params)
{
    const int numChannels = juce::jmin(2, buffer.getNumChannels());
    const int numSamples = buffer.getNumSamples();
    const int ringLen = (int) stutterRing[0].size();
    if (ringLen < 64 || numSamples <= 0)
        return;

    const int mode = juce::jlimit(0, 4, params.stutterMode);
    const float mix = juce::jlimit(0.0f, 1.0f, params.stutterMix);
    const float rate = juce::jlimit(0.0f, 1.0f, params.stutterRate);
    const float gate = juce::jlimit(0.1f, 1.0f, params.stutterGate);
    const float pitchSt = juce::jlimit(-12.0f, 12.0f, params.stutterPitch);
    const float fb = juce::jlimit(0.0f, 1.0f, params.stutterFeedback);
    const double bpm = juce::jlimit(40.0, 240.0, params.hostBpm);
    const double beatSamples = sampleRate * 60.0 / bpm;

    // Musical slice divisions from 1/2 beat down to 1/16 beat (1/64 note)
    static constexpr std::array<double, 7> divs { 0.5, 0.3333, 0.25, 0.1667, 0.125, 0.0833, 0.0625 };
    const int divIdx = juce::jlimit(0, (int) divs.size() - 1, juce::roundToInt(rate * (float) (divs.size() - 1)));
    const int targetSlice = juce::jlimit(128, ringLen - 32, (int) (beatSamples * divs[(size_t) divIdx]));
    const int maxRepeats = mode == 4 ? 12 : (2 + (int) (fb * 10.0f));
    const float baseSpeed = std::pow(2.0f, pitchSt / 12.0f);

    auto* left = buffer.getWritePointer(0);
    auto* right = numChannels > 1 ? buffer.getWritePointer(1) : nullptr;

    for (int s = 0; s < numSamples; ++s)
    {
        const float inL = left[s];
        const float inR = right != nullptr ? right[s] : inL;

        float wL = inL;
        float wR = inR;

        if (stutterCapturing)
        {
            stutterRing[0][(size_t) stutterCapturePos] = inL;
            stutterRing[1][(size_t) stutterCapturePos] = inR;
            ++stutterCapturePos;
            if (stutterCapturePos >= targetSlice)
            {
                stutterCapturedLen = targetSlice;
                stutterCapturePos = 0;
                stutterReadPos = 0.0;
                stutterRepeatCount = 0;
                stutterCapturing = false;
            }
        }
        else
        {
            const int len = juce::jmax(128, stutterCapturedLen);
            int activeLen = len;
            if (mode == 4 && fb > 0.25f) // Drill: micro-subdivide on later repeats
            {
                const int sub = (stutterRepeatCount % 3 == 2) ? 4 : ((stutterRepeatCount % 2 == 1) ? 2 : 1);
                activeLen = juce::jmax(64, len / sub);
            }

            double spd = (double) baseSpeed;
            if (mode == 1) spd *= std::pow(2.0, (double) stutterRepeatCount * (0.12 + 0.04 * (double) std::abs(pitchSt)));
            else if (mode == 2) spd *= std::pow(2.0, -(double) stutterRepeatCount * (0.12 + 0.04 * (double) std::abs(pitchSt)));

            const double normPos = stutterReadPos / (double) activeLen;
            double idx = (mode == 3) ? ((double) (activeLen - 1) - stutterReadPos) : stutterReadPos;
            idx = juce::jlimit(0.0, (double) (len - 2), idx);
            const int i0 = (int) idx;
            const float frac = (float) (idx - (double) i0);

            wL = stutterRing[0][(size_t) i0] + (stutterRing[0][(size_t) (i0 + 1)] - stutterRing[0][(size_t) i0]) * frac;
            wR = stutterRing[1][(size_t) i0] + (stutterRing[1][(size_t) (i0 + 1)] - stutterRing[1][(size_t) i0]) * frac;

            // Smooth gate & anti-click edge fade
            float env = 1.0f;
            if (normPos < 0.04) env = (float) (normPos / 0.04);
            if (normPos > (double) gate)
                env *= juce::jmax(0.0f, 1.0f - (float) ((normPos - (double) gate) / juce::jmax(0.04, 1.0 - (double) gate)));
            else if (normPos > 0.96)
                env *= (float) ((1.0 - normPos) / 0.04);

            // Subtle decay across repeats
            const float decay = std::pow(0.75f + 0.25f * fb, (float) stutterRepeatCount);
            wL *= env * decay;
            wR *= env * decay;

            stutterReadPos += spd;
            while (stutterReadPos >= (double) activeLen)
            {
                stutterReadPos -= (double) activeLen;
                ++stutterRepeatCount;
                if (stutterRepeatCount >= maxRepeats)
                {
                    stutterCapturing = true;
                    stutterCapturePos = 0;
                    break;
                }
            }
        }

        left[s] = sanitizeSample(inL + (wL - inL) * mix);
        if (right != nullptr)
            right[s] = sanitizeSample(inR + (wR - inR) * mix);
    }
}

//==============================================================================
// 3. GRAIN: granular slices of the recent input
//==============================================================================
void FxChain::processGranular(juce::AudioBuffer<float>& buffer, const Params& params)
{
    const int numChannels = juce::jmin(2, buffer.getNumChannels());
    const int numSamples = buffer.getNumSamples();
    const int ringLen = (int) grainRing[0].size();
    if (ringLen < 256 || numSamples <= 0)
        return;

    const int mode = juce::jlimit(0, 4, params.grainMode);
    const float mix = juce::jlimit(0.0f, 1.0f, params.grainMix);
    const float sizeMs = juce::jlimit(15.0f, 280.0f, params.grainSizeMs);
    const float density = juce::jlimit(0.15f, 1.0f, params.grainDensity);
    const float pitchSt = juce::jlimit(-24.0f, 24.0f, params.grainPitch);
    const float scatter = juce::jlimit(0.0f, 1.0f, params.grainScatter);
    const float feedback = juce::jlimit(0.0f, 1.0f, params.grainFeedback);
    const float spread = juce::jlimit(0.0f, 1.0f, params.grainSpread);

    const double grainLenSamples = juce::jlimit(256.0, (double) (ringLen / 2), sampleRate * 0.001 * (double) sizeMs);
    const double spawnInterval = grainLenSamples / (0.6 + 3.2 * (double) density);
    const double baseSpeed = std::pow(2.0, (double) pitchSt / 12.0);
    const float maxScatterSamples = scatter * (float) juce::jmin(ringLen - 256, (int) (sampleRate * 0.65));

    auto* left = buffer.getWritePointer(0);
    auto* right = numChannels > 1 ? buffer.getWritePointer(1) : nullptr;

    for (int s = 0; s < numSamples; ++s)
    {
        const float inL = left[s];
        const float inR = right != nullptr ? right[s] : inL;

        grainRing[0][(size_t) grainWritePos] = std::tanh(inL + grainFbState[0] * feedback);
        grainRing[1][(size_t) grainWritePos] = std::tanh(inR + grainFbState[1] * feedback);

        grainSpawnPhase += 1.0;
        if (grainSpawnPhase >= spawnInterval)
        {
            grainSpawnPhase -= spawnInterval;
            // Pick an inactive voice or the oldest voice
            int slot = 0;
            double maxP = -1.0;
            for (int v = 0; v < numGrainVoices; ++v)
            {
                if (! grainVoices[(size_t) v].active) { slot = v; break; }
                if (grainVoices[(size_t) v].phase > maxP) { maxP = grainVoices[(size_t) v].phase; slot = v; }
            }
            auto& gv = grainVoices[(size_t) slot];
            gv.active = true;
            gv.phase = 0.0;
            gv.reverse = (mode == 1) || (mode == 0 && grainRng.nextFloat() < scatter * 0.55f);
            gv.speed = baseSpeed;
            if (mode == 2)      gv.speed *= 0.5;                                              // Stretch
            else if (mode == 3) gv.speed *= (slot % 2 == 0) ? 2.0 : 1.0;                      // Octave Up
            else if (mode == 4) gv.speed *= (slot % 2 == 0) ? 1.4983 : 2.0;                   // Shimmer 5th (+7 / +12)
            gv.pan = (grainRng.nextFloat() * 2.0f - 1.0f) * spread;

            // Ensure read head never overtakes write head on positive pitch shifts (gv.speed > 1.0)
            const float jitter = grainRng.nextFloat() * maxScatterSamples;
            const double speedLookback = gv.reverse ? 0.0 : juce::jmax(0.0, grainLenSamples * (gv.speed - 1.0));
            const double totalLookback = juce::jlimit(64.0, (double) (ringLen - 128), 64.0 + (double) jitter + speedLookback);
            gv.startPos = (double) grainWritePos - totalLookback;
            while (gv.startPos < 0.0) gv.startPos += (double) ringLen;
        }

        float sumL = 0.0f, sumR = 0.0f;
        const double phaseStep = 1.0 / grainLenSamples;
        for (auto& gv : grainVoices)
        {
            if (! gv.active)
                continue;
            const float w = hannWindow(gv.phase);
            const double offset = gv.phase * grainLenSamples * gv.speed;
            double rPos = gv.reverse ? (gv.startPos - offset) : (gv.startPos + offset);
            while (rPos < 0.0) rPos += (double) ringLen;
            const int i0 = ((int) rPos) % ringLen;
            const int i1 = (i0 + 1) % ringLen;
            const float frac = (float) (rPos - std::floor(rPos));
            const float gL = grainRing[0][(size_t) i0] + (grainRing[0][(size_t) i1] - grainRing[0][(size_t) i0]) * frac;
            const float gR = grainRing[1][(size_t) i0] + (grainRing[1][(size_t) i1] - grainRing[1][(size_t) i0]) * frac;

            const float panL = juce::jlimit(0.0f, 1.0f, 1.0f - juce::jmax(0.0f, gv.pan));
            const float panR = juce::jlimit(0.0f, 1.0f, 1.0f + juce::jmin(0.0f, gv.pan));
            sumL += gL * w * panL;
            sumR += gR * w * panR;

            gv.phase += phaseStep;
            if (gv.phase >= 1.0)
                gv.active = false;
        }

        const float norm = 0.58f;
        const float wL = sumL * norm;
        const float wR = sumR * norm;
        grainFbState[0] = wL;
        grainFbState[1] = wR;

        left[s] = sanitizeSample(inL + (wL - inL) * mix);
        if (right != nullptr)
            right[s] = sanitizeSample(inR + (wR - inR) * mix);

        grainWritePos = (grainWritePos + 1) % ringLen;
    }
}

//==============================================================================
// 4. RING / FREQ MOD
//==============================================================================
void FxChain::processRingMod(juce::AudioBuffer<float>& buffer, const Params& params)
{
    const int numChannels = juce::jmin(2, buffer.getNumChannels());
    const int numSamples = buffer.getNumSamples();
    if (numSamples <= 0)
        return;

    const int mode = juce::jlimit(0, 4, params.ringMode);
    const float mix = juce::jlimit(0.0f, 1.0f, params.ringMix);
    const float freqHz = juce::jlimit(10.0f, 4000.0f, params.ringFreqHz);
    const float spread = juce::jlimit(0.0f, 1.0f, params.ringSpread);
    const float drive = juce::jlimit(0.0f, 1.0f, params.ringDrive);
    const float toneHz = juce::jmin(800.0f * std::pow(24.0f, juce::jlimit(0.0f, 1.0f, params.ringTone)), (float) sampleRate * 0.45f);
    const float toneCoeff = onePoleCoeff(toneHz, sampleRate);

    const double incL = (double) freqHz / sampleRate;
    const double detuneFactor = 1.0 + (double) spread * (mode == 4 ? 0.35 : 0.12);
    const double incR = ((double) freqHz * detuneFactor) / sampleRate;

    // 4-stage allpass coefficients for quadrature Hilbert pair (approx 90 deg phase diff across audio band)
    static constexpr std::array<float, 4> kHilbA { 0.6923878f, 0.9360654322959f, 0.9882295226860f, 0.9987488452737f };
    static constexpr std::array<float, 4> kHilbB { 0.4021921162426f, 0.8561710882420f, 0.9722909545651f, 0.9952884791278f };

    auto* left = buffer.getWritePointer(0);
    auto* right = numChannels > 1 ? buffer.getWritePointer(1) : nullptr;

    for (int s = 0; s < numSamples; ++s)
    {
        const float inL = left[s];
        const float inR = right != nullptr ? right[s] : inL;

        ringPhaseL += incL; if (ringPhaseL >= 1.0) ringPhaseL -= 1.0;
        ringPhaseR += incR; if (ringPhaseR >= 1.0) ringPhaseR -= 1.0;

        const float angL = juce::MathConstants<float>::twoPi * (float) ringPhaseL;
        const float angR = juce::MathConstants<float>::twoPi * (float) ringPhaseR;
        float carL = std::sin(angL);
        float carR = std::sin(angR);

        if (drive > 0.01f)
        {
            const float g = 1.0f + drive * 6.0f;
            carL = std::tanh(carL * g);
            carR = std::tanh(carR * g);
        }

        float wL = inL, wR = inR;
        if (mode == 0 || mode == 4) // Ring Sine / Stereo Dual
        {
            wL = inL * carL;
            wR = inR * carR;
        }
        else if (mode == 1) // Ring Trash: wavefold + phase-distorted RM
        {
            const float fold = 1.0f + drive * 5.0f;
            const float fL = std::sin(inL * fold);
            const float fR = std::sin(inR * fold);
            wL = std::tanh(fL * (0.4f + carL * 1.4f));
            wR = std::tanh(fR * (0.4f + carR * 1.4f));
        }
        else if (mode == 2) // Single-sideband Frequency Shifter
        {
            const std::array<float, 2> ins { inL, inR };
            std::array<float, 2> outs {};
            const std::array<float, 2> angs { angL, angR };
            for (size_t ch = 0; ch < 2; ++ch)
            {
                float xa = ins[ch], xb = ins[ch];
                for (size_t st = 0; st < 4; ++st)
                {
                    const float ya = kHilbA[st] * xa + hilbertA[ch][st];
                    hilbertA[ch][st] = xa - kHilbA[st] * ya;
                    xa = ya;

                    const float yb = kHilbB[st] * xb + hilbertB[ch][st];
                    hilbertB[ch][st] = xb - kHilbB[st] * yb;
                    xb = yb;
                }
                outs[ch] = xa * std::cos(angs[ch]) - xb * std::sin(angs[ch]);
            }
            wL = outs[0];
            wR = outs[1];
        }
        else // AM Warp (unipolar)
        {
            wL = inL * (0.5f + 0.5f * carL);
            wR = inR * (0.5f + 0.5f * carR);
        }

        ringToneState[0] += (wL - ringToneState[0]) * toneCoeff;
        ringToneState[1] += (wR - ringToneState[1]) * toneCoeff;
        wL = ringToneState[0];
        wR = ringToneState[1];

        left[s] = sanitizeSample(inL + (wL - inL) * mix);
        if (right != nullptr)
            right[s] = sanitizeSample(inR + (wR - inR) * mix);
    }
}

//==============================================================================
// 5. METALLIZER: tuned comb lines and chord resonators
//==============================================================================
void FxChain::processResonator(juce::AudioBuffer<float>& buffer, const Params& params)
{
    const int numChannels = juce::jmin(2, buffer.getNumChannels());
    const int numSamples = buffer.getNumSamples();
    const int lineLen = (int) resLines[0][0].size();
    if (lineLen < 64 || numSamples <= 0)
        return;

    const int mode = juce::jlimit(0, 4, params.resMode);
    const float mix = juce::jlimit(0.0f, 1.0f, params.resMix);
    const float baseHz = juce::jlimit(40.0f, 2000.0f, params.resPitchHz);
    const float decay = juce::jlimit(0.0f, 0.996f, params.resDecay * 0.996f);
    const float damp = juce::jlimit(0.0f, 1.0f, params.resDamp);
    const float spread = juce::jlimit(0.0f, 1.0f, params.resSpread);

    const float dampCoeff = onePoleCoeff(juce::jmap(damp, 0.0f, 1.0f, 16000.0f, 800.0f), sampleRate);
    const float dcCoeff = onePoleCoeff(22.0f, sampleRate);
    const float sign = (mode == 1) ? -1.0f : 1.0f;
    const int activeVoices = (mode >= 2) ? 3 : 1;

    std::array<float, numResVoices> ratios { 1.0f, 1.0f, 1.0f };
    if (mode == 2)      ratios = { 1.0f, 1.189207f, 1.498307f }; // Minor triad (0, +3, +7 st)
    else if (mode == 3) ratios = { 1.0f, 1.259921f, 1.498307f }; // Major triad (0, +4, +7 st)
    else if (mode == 4) ratios = { 1.0f, 1.334840f, 1.781797f }; // Spectral: 4th + b7th spectral cluster

    const float maxDelay = (float) (lineLen - 8);
    const float voiceScale = 1.0f / std::sqrt((float) activeVoices);

    auto* left = buffer.getWritePointer(0);
    auto* right = numChannels > 1 ? buffer.getWritePointer(1) : nullptr;

    for (int s = 0; s < numSamples; ++s)
    {
        const float inL = left[s];
        const float inR = right != nullptr ? right[s] : inL;
        float wetL = 0.0f, wetR = 0.0f;

        for (int v = 0; v < activeVoices; ++v)
        {
            const float detuneR = 1.0f + spread * (0.015f + 0.01f * (float) v);
            const float dL = juce::jlimit(4.0f, maxDelay, (float) sampleRate / (baseHz * ratios[(size_t) v]));
            const float dR = juce::jlimit(4.0f, maxDelay, (float) sampleRate / (baseHz * ratios[(size_t) v] * detuneR));

            const float rL = readRingInterpolated(resLines[0][(size_t) v], resWritePos[(size_t) v], dL);
            const float rR = readRingInterpolated(resLines[1][(size_t) v], resWritePos[(size_t) v], dR);

            resDampState[0][(size_t) v] += (rL - resDampState[0][(size_t) v]) * dampCoeff;
            resDampState[1][(size_t) v] += (rR - resDampState[1][(size_t) v]) * dampCoeff;

            resDcState[0][(size_t) v] += (resDampState[0][(size_t) v] - resDcState[0][(size_t) v]) * dcCoeff;
            resDcState[1][(size_t) v] += (resDampState[1][(size_t) v] - resDcState[1][(size_t) v]) * dcCoeff;

            const float fbL = resDampState[0][(size_t) v] - resDcState[0][(size_t) v];
            const float fbR = resDampState[1][(size_t) v] - resDcState[1][(size_t) v];

            resLines[0][(size_t) v][(size_t) resWritePos[(size_t) v]] = std::tanh(inL * 0.65f + fbL * decay * sign);
            resLines[1][(size_t) v][(size_t) resWritePos[(size_t) v]] = std::tanh(inR * 0.65f + fbR * decay * sign);
            resWritePos[(size_t) v] = (resWritePos[(size_t) v] + 1) % lineLen;

            wetL += fbL;
            wetR += fbR;
        }

        wetL *= voiceScale;
        wetR *= voiceScale;
        left[s] = sanitizeSample(inL + (wetL - inL) * mix);
        if (right != nullptr)
            right[s] = sanitizeSample(inR + (wetR - inR) * mix);
    }
}

//==============================================================================
// 6. PITCH / MICRO
//==============================================================================
void FxChain::processPitch(juce::AudioBuffer<float>& buffer, const Params& params)
{
    const int numChannels = juce::jmin(2, buffer.getNumChannels());
    const int numSamples = buffer.getNumSamples();
    const int ringLen = (int) pitchRing[0].size();
    if (ringLen < 256 || numSamples <= 0)
        return;

    const int mode = juce::jlimit(0, 4, params.pitchMode);
    const float mix = juce::jlimit(0.0f, 1.0f, params.pitchMix);
    const float semitones = juce::jlimit(-24.0f, 24.0f, params.pitchSemitones);
    const float fineCents = juce::jlimit(-50.0f, 50.0f, params.pitchFine);
    const float delayMs = juce::jlimit(8.0f, 120.0f, params.pitchDelayMs);
    const float feedback = juce::jlimit(0.0f, 1.0f, params.pitchFeedback);

    const float winSamples = juce::jlimit(256.0f, (float) (ringLen / 2), (float) (sampleRate * 0.001 * (double) delayMs));
    const float maxDelay = (float) (ringLen - 16);

    double ratioL = std::pow(2.0, ((double) semitones + (double) fineCents * 0.01) / 12.0);
    double ratioR = ratioL;
    if (mode == 1 || mode == 4) // Micro Widen / Detune Thick
    {
        const double cents = juce::jmax(4.0, (double) std::abs(fineCents));
        ratioL = std::pow(2.0, cents * 0.01 / 12.0);
        ratioR = std::pow(2.0, -cents * 0.01 / 12.0);
    }
    else if (mode == 2) // Octaver (+12 on primary, -12 on sub)
    {
        ratioL = ratioR = 2.0;
    }
    else if (mode == 3) // Fifth (+7 st)
    {
        ratioL = std::pow(2.0, (7.0 + (double) fineCents * 0.005) / 12.0);
        ratioR = std::pow(2.0, (7.0 - (double) fineCents * 0.005) / 12.0);
    }

    const std::array<double, 2> phInc { (1.0 - ratioL) / (double) winSamples, (1.0 - ratioR) / (double) winSamples };
    const double subInc = (1.0 - 0.5) / (double) winSamples;

    auto* left = buffer.getWritePointer(0);
    auto* right = numChannels > 1 ? buffer.getWritePointer(1) : nullptr;

    for (int s = 0; s < numSamples; ++s)
    {
        const float inL = left[s];
        const float inR = right != nullptr ? right[s] : inL;

        pitchRing[0][(size_t) pitchWritePos] = std::tanh(inL + pitchFbState[0] * feedback);
        pitchRing[1][(size_t) pitchWritePos] = std::tanh(inR + pitchFbState[1] * feedback);

        std::array<float, 2> wet { 0.0f, 0.0f };
        for (size_t ch = 0; ch < 2; ++ch)
        {
            pitchPhase[ch] += phInc[ch];
            pitchPhase[ch] -= std::floor(pitchPhase[ch]);
            const double pA = pitchPhase[ch];
            const double pB = pA + 0.5 - std::floor(pA + 0.5);
            const float pre = (mode == 1 && ch == 1) ? (float) (sampleRate * 0.008) : 0.0f;
            const float dA = juce::jlimit(2.0f, maxDelay, (float) (pA * (double) winSamples) + pre);
            const float dB = juce::jlimit(2.0f, maxDelay, (float) (pB * (double) winSamples) + pre);
            wet[ch] = readRingInterpolated(pitchRing[ch], pitchWritePos, dA) * hannWindow(pA)
                    + readRingInterpolated(pitchRing[ch], pitchWritePos, dB) * hannWindow(pB);

            if (mode == 2) // Add sub octave (-12 st)
            {
                pitchSubPhase[ch] += subInc;
                pitchSubPhase[ch] -= std::floor(pitchSubPhase[ch]);
                const double sA = pitchSubPhase[ch];
                const double sB = sA + 0.5 - std::floor(sA + 0.5);
                const float sub = readRingInterpolated(pitchRing[ch], pitchWritePos, juce::jlimit(2.0f, maxDelay, (float) (sA * (double) winSamples))) * hannWindow(sA)
                                + readRingInterpolated(pitchRing[ch], pitchWritePos, juce::jlimit(2.0f, maxDelay, (float) (sB * (double) winSamples))) * hannWindow(sB);
                wet[ch] = 0.55f * wet[ch] + 0.65f * sub;
            }
            else if (mode == 4) // Detune Thick adds subtle dry-center glue
            {
                wet[ch] = 0.72f * wet[ch] + 0.28f * (ch == 0 ? inL : inR);
            }
            pitchFbState[ch] = wet[ch];
        }

        left[s] = sanitizeSample(inL + (wet[0] - inL) * mix);
        if (right != nullptr)
            right[s] = sanitizeSample(inR + (wet[1] - inR) * mix);

        pitchWritePos = (pitchWritePos + 1) % ringLen;
    }
}

//==============================================================================
// 7. TRANSIENT SHAPER
//==============================================================================
void FxChain::processTransient(juce::AudioBuffer<float>& buffer, const Params& params)
{
    const int numChannels = juce::jmin(2, buffer.getNumChannels());
    const int numSamples = buffer.getNumSamples();
    if (numSamples <= 0)
        return;

    const int mode = juce::jlimit(0, 3, params.transMode);
    const float mix = juce::jlimit(0.0f, 1.0f, params.transMix);
    const float attack = juce::jlimit(-1.0f, 1.0f, params.transAttack);
    const float sustain = juce::jlimit(-1.0f, 1.0f, params.transSustain);
    const float sens = juce::jlimit(0.0f, 1.0f, params.transSens);
    const float drive = juce::jlimit(0.0f, 1.0f, params.transDrive);

    const float fastAtt = 1.0f - std::exp(-1.0f / (float) (sampleRate * (double) juce::jmap(sens, 0.004f, 0.0008f)));
    const float fastRel = 1.0f - std::exp(-1.0f / (float) (sampleRate * 0.025));
    const float slowAtt = 1.0f - std::exp(-1.0f / (float) (sampleRate * (double) juce::jmap(sens, 0.060f, 0.020f)));
    const float slowRel = 1.0f - std::exp(-1.0f / (float) (sampleRate * 0.140));
    const float smoothCoeff = 1.0f - std::exp(-1.0f / (float) (sampleRate * 0.002));

    auto* left = buffer.getWritePointer(0);
    auto* right = numChannels > 1 ? buffer.getWritePointer(1) : nullptr;

    for (int s = 0; s < numSamples; ++s)
    {
        const float inL = left[s];
        const float inR = right != nullptr ? right[s] : inL;
        const float det = juce::jmax(std::abs(inL), std::abs(inR));

        transFastEnv += (det - transFastEnv) * (det > transFastEnv ? fastAtt : fastRel);
        transSlowEnv += (det - transSlowEnv) * (det > transSlowEnv ? slowAtt : slowRel);

        const float norm = juce::jmax(1.0e-4f, transSlowEnv + 0.02f);
        const float transRatio = juce::jlimit(0.0f, 2.0f, (transFastEnv - transSlowEnv) / norm);
        const float susRatio = juce::jlimit(0.0f, 1.0f, transSlowEnv / (transFastEnv + 0.02f));

        float targetGain = 1.0f;
        if (mode == 0) // Classic
        {
            const float attDb = attack * 14.0f * juce::jmin(1.0f, transRatio);
            const float susDb = sustain * 12.0f * susRatio;
            targetGain = juce::Decibels::decibelsToGain(juce::jlimit(-24.0f, 18.0f, attDb + susDb));
        }
        else if (mode == 1) // Isolate
        {
            const float transientMask = juce::jlimit(0.0f, 1.0f, transRatio * 2.2f);
            targetGain = attack >= 0.0f ? juce::jmap(attack, 1.0f, transientMask * 1.6f)
                                        : juce::jmap(-attack, 1.0f, (1.0f - transientMask) * 1.3f);
        }
        else if (mode == 2) // Snap
        {
            const float attDb = (0.35f + juce::jmax(0.0f, attack)) * 16.0f * juce::jmin(1.0f, transRatio);
            targetGain = juce::Decibels::decibelsToGain(juce::jlimit(-12.0f, 20.0f, attDb + sustain * 8.0f * susRatio));
        }
        else // De-Click
        {
            const float cutDb = -juce::jmax(0.15f, std::abs(attack)) * 18.0f * juce::jmin(1.0f, transRatio);
            targetGain = juce::Decibels::decibelsToGain(juce::jlimit(-24.0f, 6.0f, cutDb));
        }

        transGainSmooth += (targetGain - transGainSmooth) * smoothCoeff;
        float wL = inL * transGainSmooth;
        float wR = inR * transGainSmooth;
        if (drive > 0.01f || mode == 2)
        {
            const float g = 1.0f + drive * 3.5f + (mode == 2 ? 0.6f : 0.0f);
            wL = std::tanh(wL * g) / std::tanh(g);
            wR = std::tanh(wR * g) / std::tanh(g);
        }

        left[s] = sanitizeSample(inL + (wL - inL) * mix);
        if (right != nullptr)
            right[s] = sanitizeSample(inR + (wR - inR) * mix);
    }
}

//==============================================================================
// 8. FORMANT / AUTO-WAH
//==============================================================================
void FxChain::processFormant(juce::AudioBuffer<float>& buffer, const Params& params)
{
    const int numChannels = juce::jmin(2, buffer.getNumChannels());
    const int numSamples = buffer.getNumSamples();
    if (numSamples <= 0)
        return;

    const int mode = juce::jlimit(0, 4, params.formantMode);
    const float mix = juce::jlimit(0.0f, 1.0f, params.formantMix);
    const float baseVowel = juce::jlimit(0.0f, 1.0f, params.formantVowel);
    const float shiftFactor = std::pow(2.0f, juce::jlimit(-12.0f, 12.0f, params.formantShift) / 12.0f);
    const float res = juce::jlimit(0.0f, 1.0f, params.formantRes);
    const float envAmt = juce::jlimit(-1.0f, 1.0f, params.formantEnv);

    // 5 vowels: A, E, I, O, U — F1, F2, F3 in Hz
    static constexpr std::array<std::array<float, 3>, 5> kVowels {{
        { 730.0f, 1090.0f, 2440.0f }, // A
        { 530.0f, 1840.0f, 2480.0f }, // E
        { 270.0f, 2290.0f, 3010.0f }, // I
        { 570.0f,  840.0f, 2410.0f }, // O
        { 300.0f,  870.0f, 2240.0f }  // U
    }};
    static constexpr std::array<float, 3> kBandGains { 1.0f, 0.72f, 0.42f };

    const float envAtt = 1.0f - std::exp(-1.0f / (float) (sampleRate * 0.008));
    const float envRel = 1.0f - std::exp(-1.0f / (float) (sampleRate * 0.085));
    const float maxFreq = (float) sampleRate * 0.42f;
    const float q = juce::jmap(res, 0.0f, 1.0f, 2.2f, mode == 3 ? 16.0f : 11.0f);
    const float k = 1.0f / q;

    auto* left = buffer.getWritePointer(0);
    auto* right = numChannels > 1 ? buffer.getWritePointer(1) : nullptr;

    for (int s = 0; s < numSamples; ++s)
    {
        const float inL = left[s];
        const float inR = right != nullptr ? right[s] : inL;
        const float det = juce::jmax(std::abs(inL), std::abs(inR));
        formantEnvState += (det - formantEnvState) * (det > formantEnvState ? envAtt : envRel);

        const float vowelPos = juce::jlimit(0.0f, 1.0f, baseVowel + envAmt * juce::jmin(1.0f, formantEnvState * 2.8f));
        const float scaled = vowelPos * 4.0f;
        const int v0 = juce::jlimit(0, 3, (int) scaled);
        const float frac = scaled - (float) v0;

        float xL = (mode == 1) ? std::tanh(inL * 2.6f) : inL;
        float xR = (mode == 1) ? std::tanh(inR * 2.6f) : inR;

        float wL = 0.0f, wR = 0.0f;
        if (mode == 4) // Auto-Wah: single resonant sweeping bandpass
        {
            const float wahHz = juce::jlimit(120.0f, maxFreq, 180.0f * std::pow(22.0f, vowelPos) * shiftFactor);
            const float g = std::tan(juce::MathConstants<float>::pi * wahHz / (float) sampleRate);
            const float a1 = 1.0f / (1.0f + g * (g + k));
            const float a2 = g * a1;
            const float a3 = g * a2;
            const std::array<float, 2> xs { xL, xR };
            std::array<float, 2> ys {};
            for (size_t ch = 0; ch < 2; ++ch)
            {
                auto& svf = formantSvf[ch][0];
                const float v3 = xs[ch] - svf.ic2;
                const float v1 = a1 * svf.ic1 + a2 * v3;
                const float v2 = svf.ic2 + a2 * svf.ic1 + a3 * v3;
                svf.ic1 = 2.0f * v1 - svf.ic1;
                svf.ic2 = 2.0f * v2 - svf.ic2;
                ys[ch] = v1 * 1.4f;
            }
            wL = ys[0];
            wR = ys[1];
        }
        else
        {
            const std::array<float, 2> xs { xL, xR };
            std::array<float, 2> ys { 0.0f, 0.0f };
            for (size_t b = 0; b < 3; ++b)
            {
                const float f = (kVowels[(size_t) v0][b] + (kVowels[(size_t) (v0 + 1)][b] - kVowels[(size_t) v0][b]) * frac) * shiftFactor;
                const float hz = juce::jlimit(80.0f, maxFreq, f);
                const float g = std::tan(juce::MathConstants<float>::pi * hz / (float) sampleRate);
                const float a1 = 1.0f / (1.0f + g * (g + k));
                const float a2 = g * a1;
                const float a3 = g * a2;
                for (size_t ch = 0; ch < 2; ++ch)
                {
                    auto& svf = formantSvf[ch][b];
                    const float v3 = xs[ch] - svf.ic2;
                    const float v1 = a1 * svf.ic1 + a2 * v3;
                    const float v2 = svf.ic2 + a2 * svf.ic1 + a3 * v3;
                    svf.ic1 = 2.0f * v1 - svf.ic1;
                    svf.ic2 = 2.0f * v2 - svf.ic2;
                    ys[ch] += v1 * kBandGains[b];
                }
            }
            if (mode == 2) // Phaser Comb: subtract formants from dry
            {
                wL = inL - ys[0] * 0.9f;
                wR = inR - ys[1] * 0.9f;
            }
            else if (mode == 3) // Robot: resonant vocal cavities + subtle metallic harmonic fold
            {
                wL = std::tanh(ys[0] * 1.8f) * 0.85f + std::sin(ys[0] * 2.4f) * 0.25f;
                wR = std::tanh(ys[1] * 1.8f) * 0.85f + std::sin(ys[1] * 2.4f) * 0.25f;
            }
            else
            {
                wL = ys[0] * 1.25f;
                wR = ys[1] * 1.25f;
            }
        }

        left[s] = sanitizeSample(inL + (wL - inL) * mix);
        if (right != nullptr)
            right[s] = sanitizeSample(inR + (wR - inR) * mix);
    }
}
