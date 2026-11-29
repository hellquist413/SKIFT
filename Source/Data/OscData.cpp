#include "OscData.h"
#include <cmath>

void OscData::prepareToPlay(const juce::dsp::ProcessSpec& spec)
{
    sampleRate = spec.sampleRate > 0.0 ? spec.sampleRate : 44100.0;
    oscillatorPhases.fill(0.0);
    masterPhases.fill(0.0);
    samplePlayheads.fill(0.0);
    sampleFinished.fill(false);
    fmPhase = 0.0;
    subPunchEnv = 0.0f;
    pinkL.fill(0.0f); pinkR.fill(0.0f);
    brownL = brownR = prevWhiteL = prevWhiteR = 0.0f;
    tapeLpL = tapeLpR = tapeHpL = tapeHpR = 0.0f;
    vinylPopL = vinylPopR = 0.0f;
    lfsrL = 0x5A3Cu; lfsrR = 0x3C95u;
    shPhase = 0.0; shHoldL = shHoldR = 0.0f;
    metalPhases.fill(0.0);
    windLpL = windLpR = windBpL = windBpR = 0.0f;
    // Ensure wavetable & sample banks are initialized outside first audio callback
    (void) WavetableBank::getInstance();
    (void) SampleBank::getInstance();
}

void OscData::setOscType(OscType newType)
{
    oscType = newType;
}

void OscData::setWaveType(WaveType wave)
{
    waveType = wave;
}

void OscData::setWavetableParams(int tableIndex,
                                 float pos,
                                 WavetableBank::WarpMode warpMode,
                                 float warpAmount) noexcept
{
    wavetableIndex = juce::jlimit(0, WavetableBank::numTables - 1, tableIndex);
    wavetablePos = juce::jlimit(0.0f, 1.0f, pos);
    wavetableWarpMode = warpMode;
    wavetableWarpAmount = juce::jlimit(0.0f, 1.0f, warpAmount);
}

void OscData::setFrequency(float freqHz)
{
    baseFreqHz = clampFrequency(freqHz);
}

void OscData::setFmParams(float depth, float freq)
{
    fmDepth = juce::jmax(0.0f, depth);
    fmFrequencyHz = clampFrequency(freq);
}

void OscData::setStereoWidth(float width)
{
    stereoWidth = juce::jlimit(0.0f, 1.0f, width);
}

void OscData::setPitch(float semitones)
{
    pitchSemitones = juce::jlimit(-49.0f, 49.0f, semitones);
}

void OscData::setPhaseDegrees(float degrees)
{
    phaseOffset = std::fmod(juce::jmax(0.0f, degrees), 360.0f) / 360.0f;
}

void OscData::setPhaseRandom(float amount)
{
    phaseRandom = juce::jlimit(0.0f, 1.0f, amount);
}

void OscData::setUnisonVoices(int voices)
{
    unisonVoices = juce::jlimit(1, maxUnisonVoices, voices);
}

void OscData::setUnisonDetune(float cents)
{
    unisonDetuneCents = juce::jlimit(0.0f, 50.0f, cents);
}

void OscData::setSyncRatio(float ratio)
{
    syncRatio = juce::jlimit(1.0f, 8.0f, ratio);
}

void OscData::noteOn()
{
    const auto sampleBuf = currentSample();
    const double sampleLen = sampleBuf != nullptr ? (double) juce::jmax(1, sampleBuf->getNumSamples()) : 1.0;

    for (int voice = 0; voice < maxUnisonVoices; ++voice)
    {
        const double randomOffset = (double) juce::jlimit(0.0f, 1.0f, phaseRandom + phaseRandomMod)
                                  * noiseGen.nextDouble();
        const double phase = std::fmod((double) phaseOffset + randomOffset, 1.0);
        oscillatorPhases[(size_t) voice] = phase;
        masterPhases[(size_t) voice] = phase;

        const double startPos = juce::jlimit(0.0, sampleLen - 1.0, (double) sampleStartNorm * sampleLen);
        samplePlayheads[(size_t) voice] = sampleReverse ? juce::jmax(0.0, sampleLen - 1.0 - startPos) : startPos;
        sampleFinished[(size_t) voice] = false;
    }

    fmPhase = phaseOffset;
    subPunchEnv = 1.0f;
}

float OscData::polyBlep(double phase, double phaseDelta) noexcept
{
    if (phaseDelta <= 0.0 || phaseDelta >= 1.0)
        return 0.0f;

    if (phase < phaseDelta)
    {
        const double t = phase / phaseDelta;
        return (float) (t + t - t * t - 1.0);
    }

    if (phase > 1.0 - phaseDelta)
    {
        const double t = (phase - 1.0) / phaseDelta;
        return (float) (t * t + t + t + 1.0);
    }

    return 0.0f;
}

bool OscData::advancePhase(double& phase, double phaseDelta) noexcept
{
    const double previousPhase = phase;
    phase += phaseDelta;
    phase -= std::floor(phase);

    return phaseDelta >= 0.0 ? phase < previousPhase : phase > previousPhase;
}

float OscData::renderAnalogSample(double phase, double phaseDelta, float pulseWidth) const noexcept
{
    const auto blep = [=](double shiftedPhase)
    {
        shiftedPhase -= std::floor(shiftedPhase);
        return polyBlep(shiftedPhase, phaseDelta);
    };

    switch (waveType)
    {
        case WaveType::Sine:
            return (float) std::sin(juce::MathConstants<double>::twoPi * phase);

        case WaveType::Saw:
            return (float) (phase * 2.0 - 1.0) - blep(phase);

        case WaveType::Square:
        {
            float value = phase < 0.5 ? 1.0f : -1.0f;
            value += blep(phase);
            value -= blep(phase + 0.5);
            return value;
        }

        case WaveType::PWM:
        {
            const double width = juce::jlimit(0.05, 0.95, (double) pulseWidth);
            float value = phase < width ? 1.0f : -1.0f;
            value += blep(phase);
            value -= blep(phase + 1.0 - width);
            return value;
        }

        case WaveType::Triangle:
            // Its harmonics fall off fast enough that the plain shape is clean
            return (float) (4.0 * std::abs(phase - 0.5) - 1.0);
    }

    return 0.0f;
}

float OscData::renderSubSample(double phase, double phaseDelta, float punch) const noexcept
{
    constexpr double twoPi = juce::MathConstants<double>::twoPi;
    const auto blep = [=](double p)
    {
        p -= std::floor(p);
        return polyBlep(p, phaseDelta);
    };

    float s = 0.0f;
    switch (subShape)
    {
        case SubShape::PureSine:
            s = (float) std::sin(twoPi * phase);
            break;
        case SubShape::WarmTri:
            s = (float) (4.0 * std::abs(phase - 0.5) - 1.0) * 0.72f + (float) std::sin(twoPi * phase) * 0.35f;
            break;
        case SubShape::SubSquare:
            s = (phase < 0.5 ? 1.0f : -1.0f) + blep(phase) - blep(phase + 0.5);
            break;
        case SubShape::SatSine:
            s = std::tanh((float) (std::sin(twoPi * phase) * 1.9 + std::sin(twoPi * phase * 2.0) * 0.28));
            break;
        case SubShape::OctaveSine:
            s = (float) (std::sin(twoPi * phase) * 0.76 + std::sin(twoPi * phase * 2.0) * 0.36);
            break;
        case SubShape::FifthSub:
            s = (float) (std::sin(twoPi * phase) * 0.78 + std::sin(twoPi * phase * 1.5) * 0.32);
            break;
        case SubShape::SawSub:
            s = ((float) (phase * 2.0 - 1.0) - blep(phase)) * 0.52f + (float) std::sin(twoPi * phase) * 0.62f;
            break;
        case SubShape::PunchSine:
        default:
            s = (float) std::sin(twoPi * phase) + punch * (float) std::sin(twoPi * phase * 2.0) * 0.45f;
            break;
    }

    if (subDrive > 0.005f)
    {
        const float driveGain = 1.0f + subDrive * 3.8f;
        s = std::tanh(s * driveGain) / std::tanh(driveGain);
    }
    return s;
}

std::pair<float, float> OscData::renderNoiseSample(float pitchHz, float width) noexcept
{
    const float wL = noiseGen.nextFloat() * 2.0f - 1.0f;
    const float wR = rightNoiseGen.nextFloat() * 2.0f - 1.0f;
    float outL = wL, outR = wR;

    const auto nextPink = [](std::array<float, 7>& b, float white) noexcept -> float
    {
        b[0] = 0.99886f * b[0] + white * 0.0555179f;
        b[1] = 0.99332f * b[1] + white * 0.0750759f;
        b[2] = 0.96900f * b[2] + white * 0.1538520f;
        b[3] = 0.86650f * b[3] + white * 0.3104856f;
        b[4] = 0.55000f * b[4] + white * 0.5329522f;
        b[5] = -0.7616f * b[5] - white * 0.0168980f;
        const float out = (b[0] + b[1] + b[2] + b[3] + b[4] + b[5] + b[6] + white * 0.5362f) * 0.17f;
        b[6] = white * 0.115926f;
        return juce::jlimit(-1.0f, 1.0f, out);
    };

    switch (noiseType)
    {
        case NoiseType::White:
            outL = wL; outR = wR;
            break;
        case NoiseType::Pink:
            outL = nextPink(pinkL, wL);
            outR = nextPink(pinkR, wR);
            break;
        case NoiseType::Brown:
            brownL = juce::jlimit(-1.0f, 1.0f, (brownL + 0.032f * wL) * 0.996f);
            brownR = juce::jlimit(-1.0f, 1.0f, (brownR + 0.032f * wR) * 0.996f);
            outL = brownL * 2.4f;
            outR = brownR * 2.4f;
            break;
        case NoiseType::Violet:
            outL = (wL - prevWhiteL) * 0.65f;
            outR = (wR - prevWhiteR) * 0.65f;
            prevWhiteL = wL; prevWhiteR = wR;
            break;
        case NoiseType::TapeHiss:
        {
            const float lpC = juce::jlimit(0.05f, 0.85f, (float) (pitchHz / (sampleRate * 0.16)));
            tapeLpL += lpC * (wL - tapeLpL);
            tapeLpR += lpC * (wR - tapeLpR);
            tapeHpL += 0.04f * (tapeLpL - tapeHpL);
            tapeHpR += 0.04f * (tapeLpR - tapeHpR);
            outL = std::tanh((tapeLpL - tapeHpL) * 1.9f);
            outR = std::tanh((tapeLpR - tapeHpR) * 1.9f);
            break;
        }
        case NoiseType::VinylCrackle:
        {
            const float pL = nextPink(pinkL, wL) * 0.32f;
            const float pR = nextPink(pinkR, wR) * 0.32f;
            if (noiseGen.nextFloat() < 0.0018f)      vinylPopL = (noiseGen.nextFloat() * 2.0f - 1.0f) * 1.4f;
            if (rightNoiseGen.nextFloat() < 0.0018f) vinylPopR = (rightNoiseGen.nextFloat() * 2.0f - 1.0f) * 1.4f;
            vinylPopL *= 0.82f; vinylPopR *= 0.82f;
            outL = juce::jlimit(-1.0f, 1.0f, pL + vinylPopL);
            outR = juce::jlimit(-1.0f, 1.0f, pR + vinylPopR);
            break;
        }
        case NoiseType::DigitalLfsr:
        {
            const double rateHz = juce::jlimit(80.0, sampleRate * 0.45, (double) pitchHz * 16.0);
            shPhase += rateHz / sampleRate;
            if (shPhase >= 1.0)
            {
                shPhase -= std::floor(shPhase);
                const auto stepLfsr = [](uint32_t& reg) noexcept
                {
                    const uint32_t bit = ((reg >> 0) ^ (reg >> 1)) & 1u;
                    reg = (reg >> 1) | (bit << 14);
                    if (reg == 0u) reg = 0x5A3Cu;
                    return (reg & 1u) ? 0.85f : -0.85f;
                };
                shHoldL = stepLfsr(lfsrL);
                shHoldR = stepLfsr(lfsrR);
            }
            outL = shHoldL; outR = shHoldR;
            break;
        }
        case NoiseType::SampleAndHold:
        {
            const double rateHz = juce::jlimit(25.0, sampleRate * 0.45, (double) pitchHz * 6.0);
            shPhase += rateHz / sampleRate;
            if (shPhase >= 1.0)
            {
                shPhase -= std::floor(shPhase);
                shHoldL = wL;
                shHoldR = wR;
            }
            outL = shHoldL; outR = shHoldR;
            break;
        }
        case NoiseType::Metallic:
        {
            // Classic 6-oscillator inharmonic metallic noise cluster (metallic hat / cymbal character)
            static constexpr std::array<double, 6> kRatios { 1.0, 1.47, 1.83, 2.52, 3.17, 4.08 };
            const double base = juce::jlimit(90.0, sampleRate * 0.10, (double) pitchHz * 1.45);
            float sumL = 0.0f, sumR = 0.0f;
            for (int k = 0; k < 6; ++k)
            {
                metalPhases[(size_t) k] += (base * kRatios[(size_t) k]) / sampleRate;
                metalPhases[(size_t) k] -= std::floor(metalPhases[(size_t) k]);
                const float sq = metalPhases[(size_t) k] < 0.5 ? 1.0f : -1.0f;
                sumL += sq * (k % 2 == 0 ? 1.0f : 0.72f);
                sumR += sq * (k % 2 == 1 ? 1.0f : 0.72f);
            }
            outL = sumL * 0.24f;
            outR = sumR * 0.24f;
            break;
        }
        case NoiseType::WindAir:
        default:
        {
            // Resonant SVF bandpass sweeping wind texture controlled by pitch
            const float f = juce::jlimit(0.02f, 0.75f, 2.0f * std::sin(juce::MathConstants<float>::pi * juce::jlimit(120.0f, 8500.0f, pitchHz * 3.5f) / (float) sampleRate));
            constexpr float q = 0.22f;
            const float hpL = wL - windLpL - q * windBpL;
            windBpL = juce::jlimit(-2.0f, 2.0f, windBpL + f * hpL);
            windLpL = juce::jlimit(-2.0f, 2.0f, windLpL + f * windBpL);
            const float hpR = wR - windLpR - q * windBpR;
            windBpR = juce::jlimit(-2.0f, 2.0f, windBpR + f * hpR);
            windLpR = juce::jlimit(-2.0f, 2.0f, windLpR + f * windBpR);
            outL = std::tanh(windBpL * 0.95f);
            outR = std::tanh(windBpR * 0.95f);
            break;
        }
    }

    const float mid  = (outL + outR) * 0.5f;
    const float side = (outL - outR) * 0.5f * width;
    return { juce::jlimit(-1.5f, 1.5f, mid + side), juce::jlimit(-1.5f, 1.5f, mid - side) };
}

float OscData::clampFrequency(float frequencyHz) const noexcept
{
    if (!std::isfinite(frequencyHz))
        return 0.0f;

    return juce::jlimit(0.0f, (float) sampleRate * 0.45f, frequencyHz);
}

void OscData::getNextAudioBlock(juce::dsp::AudioBlock<float>& block,
                                const float* baseFrequenciesHz,
                                const float* pwmModulation,
                                const float* wtPosModulation,
                                const float* wtWarpModulation,
                                const float* oscPitchModSemitones,
                                const KnobModBuffers* knobMod)
{
    const int numChannels = (int) block.getNumChannels();
    const int numSamples = (int) block.getNumSamples();

    if (numChannels <= 0 || numSamples <= 0 || sampleRate <= 0.0)
        return;

    const double basePitchRatio = std::pow(2.0, (double) pitchSemitones / 12.0);
    const auto clampSignedFrequency = [this](float frequencyHz)
    {
        if (!std::isfinite(frequencyHz))
            return 0.0f;

        const float limit = (float) sampleRate * 0.45f;
        return juce::jlimit(-limit, limit, frequencyHz);
    };

    const auto& wtBank = WavetableBank::getInstance();

    const KnobModBuffers noKnobMod;
    const KnobModBuffers& mod = knobMod != nullptr ? *knobMod : noKnobMod;

    // Taken once per block: the voice keeps this buffer alive while it plays from it
    const auto blockSample = oscType == OscType::Sample ? currentSample() : nullptr;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        float leftSample = 0.0f;
        float rightSample = 0.0f;

        const float pwmKnobMod     = mod.pwm != nullptr ? mod.pwm[sample] * 0.90f : 0.0f;
        const float fmDepthNow     = mod.fmDepth != nullptr ? juce::jmax(0.0f, fmDepth + mod.fmDepth[sample] * 1000.0f) : fmDepth;
        const float fmFrequencyNow = mod.fmFreq != nullptr ? clampFrequency(fmFrequencyHz + mod.fmFreq[sample] * 1000.0f) : fmFrequencyHz;
        const float stereoWidthNow = mod.spread != nullptr ? juce::jlimit(0.0f, 1.0f, stereoWidth + mod.spread[sample]) : stereoWidth;
        const float detuneCentsNow = mod.detune != nullptr ? juce::jlimit(0.0f, 50.0f, unisonDetuneCents + mod.detune[sample] * 50.0f) : unisonDetuneCents;
        const double phaseShift    = mod.phase != nullptr ? (double) mod.phase[sample] : 0.0;   // +/-1 = a full cycle

        // Phase modulation shifts where the waveform is read; the running phase itself is untouched
        const auto readPhase = [phaseShift] (double phase)
        {
            if (phaseShift == 0.0)
                return phase;
            const double shifted = phase + phaseShift;
            return shifted - std::floor(shifted);
        };

        if (oscType == OscType::Noise)
        {
            const float sourceFrequency = baseFrequenciesHz != nullptr ? baseFrequenciesHz[sample] : baseFreqHz;
            const double extraPitchRatio = (oscPitchModSemitones != nullptr && oscPitchModSemitones[sample] != 0.0f)
                ? std::pow(2.0, (double) oscPitchModSemitones[sample] / 12.0) : 1.0;
            const float noisePitchHz = clampFrequency((float) ((double) sourceFrequency * basePitchRatio * extraPitchRatio));
            const auto [nL, nR] = renderNoiseSample(noisePitchHz, stereoWidthNow);
            leftSample = nL;
            rightSample = nR;
        }
        else if (oscType == OscType::Sample)
        {
            const auto& sampleBuf = blockSample;
            if (sampleBuf != nullptr && sampleBuf->getNumSamples() > 1)
            {
                const int bufLen = sampleBuf->getNumSamples();
                const float sourceFrequency = baseFrequenciesHz != nullptr ? baseFrequenciesHz[sample] : baseFreqHz;
                const double extraPitchRatio = (oscPitchModSemitones != nullptr && oscPitchModSemitones[sample] != 0.0f)
                    ? std::pow(2.0, (double) oscPitchModSemitones[sample] / 12.0) : 1.0;
                const double targetHz = (double) clampFrequency((float) ((double) sourceFrequency * basePitchRatio * extraPitchRatio));
                // Root pitch MIDI 60 (C3 = 261.6256 Hz)
                const double baseStep = (targetHz / 261.6255653005986) * (sampleBuf->sampleRate / sampleRate);

                const int activeVoices = juce::jlimit(1, maxUnisonVoices, unisonVoices);
                const float voiceNormaliser = 1.0f / std::sqrt((float) activeVoices);
                const double detuneOctaves = (double) detuneCentsNow / 1200.0;
                double detuneRatio = activeVoices == 1 ? 1.0 : std::exp2(-detuneOctaves);
                const double detuneStep = activeVoices == 1 ? 1.0 : std::exp2(2.0 * detuneOctaves / (double) (activeVoices - 1));

                for (int voice = 0; voice < activeVoices; ++voice)
                {
                    if (! sampleFinished[(size_t) voice])
                    {
                        const double pos = samplePlayheads[(size_t) voice];
                        const int idx0 = juce::jlimit(0, bufLen - 1, (int) pos);
                        const int idx1 = sampleLoop ? ((idx0 + 1) % bufLen) : juce::jmin(bufLen - 1, idx0 + 1);
                        const float frac = (float) (pos - std::floor(pos));
                        const float sL = sampleBuf->left[(size_t) idx0]  + frac * (sampleBuf->left[(size_t) idx1]  - sampleBuf->left[(size_t) idx0]);
                        const float sR = sampleBuf->right[(size_t) idx0] + frac * (sampleBuf->right[(size_t) idx1] - sampleBuf->right[(size_t) idx0]);

                        const float voicePosition = activeVoices == 1 ? 0.0f : juce::jmap((float) voice, 0.0f, (float) (activeVoices - 1), -1.0f, 1.0f);
                        const float pan = voicePosition * stereoWidthNow;
                        const float lg = std::sqrt(juce::jmax(0.0f, 1.0f - pan));
                        const float rg = std::sqrt(juce::jmax(0.0f, 1.0f + pan));
                        const float mid = (sL + sR) * 0.5f;
                        const float side = (sL - sR) * 0.5f * stereoWidthNow;
                        leftSample  += (mid + side) * lg * voiceNormaliser;
                        rightSample += (mid - side) * rg * voiceNormaliser;

                        const double delta = baseStep * detuneRatio * (sampleReverse ? -1.0 : 1.0);
                        double nextPos = pos + delta;
                        if (sampleLoop)
                        {
                            while (nextPos >= (double) bufLen) nextPos -= (double) bufLen;
                            while (nextPos < 0.0)              nextPos += (double) bufLen;
                        }
                        else if (nextPos >= (double) (bufLen - 1) || nextPos < 0.0)
                        {
                            sampleFinished[(size_t) voice] = true;
                        }
                        samplePlayheads[(size_t) voice] = nextPos;
                    }
                    detuneRatio *= detuneStep;
                }
            }
        }
        else
        {
            const float sourceFrequency = baseFrequenciesHz != nullptr
                ? baseFrequenciesHz[sample]
                : baseFreqHz;
            const double extraPitchRatio = (oscPitchModSemitones != nullptr && oscPitchModSemitones[sample] != 0.0f)
                ? std::pow(2.0, (double) oscPitchModSemitones[sample] / 12.0)
                : 1.0;
            // Sub generator defaults one octave below note pitch for instant sub weight
            const double subOctaveScale = (oscType == OscType::Sub) ? 0.5 : 1.0;
            const float punchBoost = (oscType == OscType::Sub && subShape == SubShape::PunchSine)
                ? (1.0f + subPunchEnv * 1.15f) : 1.0f;
            float carrierFrequency = clampFrequency(
                (float) ((double) sourceFrequency * basePitchRatio * extraPitchRatio * subOctaveScale * (double) punchBoost));
            if (subPunchEnv > 0.0001f)
                subPunchEnv *= std::exp(-1.0f / (float) (sampleRate * 0.022));

            if (oscType == OscType::FM)
            {
                const float modulator = (float) std::sin(juce::MathConstants<double>::twoPi * fmPhase);
                // Ratio mode: the modulator follows the note, and FM AMT is the modulation index (x10)
                const bool tracked = fmRatio > 0.0f;
                const float modulatorHz = tracked ? clampFrequency(carrierFrequency * fmRatio) : fmFrequencyNow;
                const float deviationHz = tracked ? fmDepthNow * 0.01f * modulatorHz : fmDepthNow;
                carrierFrequency = clampSignedFrequency(carrierFrequency + modulator * deviationHz);
                advancePhase(fmPhase, (double) modulatorHz / sampleRate);
            }

            const float widthMod = (pwmModulation != nullptr ? pwmModulation[sample] * 0.90f : 0.0f) + pwmKnobMod;
            const float scaledBaseWidth = juce::jmap(pwmWidth, 0.01f, 0.99f, 0.05f, 0.95f);
            const float pulseWidth = juce::jlimit(0.05f, 0.95f, scaledBaseWidth + widthMod);

            const float effectiveWtPos = juce::jlimit(
                0.0f, 1.0f, wavetablePos + (wtPosModulation != nullptr ? wtPosModulation[sample] : 0.0f));
            const float effectiveWtWarp = juce::jlimit(
                0.0f, 1.0f, wavetableWarpAmount + (wtWarpModulation != nullptr ? wtWarpModulation[sample] : 0.0f));

            const int activeVoices = juce::jlimit(1, maxUnisonVoices, unisonVoices);
            const float voiceNormaliser = 1.0f / std::sqrt((float) activeVoices);

            // The stack is spaced evenly in pitch, so each voice's ratio is the previous one times a fixed step
            const double detuneOctaves = (double) detuneCentsNow / 1200.0;
            double detuneRatio = activeVoices == 1 ? 1.0 : std::exp2(-detuneOctaves);
            const double detuneStep = activeVoices == 1 ? 1.0 : std::exp2(2.0 * detuneOctaves / (double) (activeVoices - 1));

            for (int voice = 0; voice < activeVoices; ++voice)
            {
                const float voicePosition = activeVoices == 1
                    ? 0.0f
                    : juce::jmap((float) voice, 0.0f, (float) (activeVoices - 1), -1.0f, 1.0f);
                const float voiceFrequency = oscType == OscType::FM
                    ? clampSignedFrequency((float) ((double) carrierFrequency * detuneRatio))
                    : clampFrequency((float) ((double) carrierFrequency * detuneRatio));
                const double masterDelta = (double) voiceFrequency / sampleRate;
                const double oscillatorDelta = oscType == OscType::Analog
                    ? masterDelta * (double) syncRatio
                    : masterDelta;

                float voiceSample = 0.0f;
                if (oscType == OscType::FM)
                {
                    voiceSample = (float) std::sin(juce::MathConstants<double>::twoPi
                                                   * readPhase(oscillatorPhases[(size_t) voice]));
                }
                else if (oscType == OscType::Wavetable)
                {
                    voiceSample = wtBank.sample(wavetableIndex,
                                                effectiveWtPos,
                                                readPhase(oscillatorPhases[(size_t) voice]),
                                                wavetableWarpMode,
                                                effectiveWtWarp);
                }
                else if (oscType == OscType::Sub)
                {
                    voiceSample = renderSubSample(readPhase(oscillatorPhases[(size_t) voice]),
                                                  std::abs(oscillatorDelta), subPunchEnv);
                }
                else
                {
                    voiceSample = renderAnalogSample(readPhase(oscillatorPhases[(size_t) voice]),
                                                     std::abs(oscillatorDelta), pulseWidth);
                }

                const float pan = voicePosition * stereoWidthNow;
                const float leftGain = std::sqrt(juce::jmax(0.0f, 1.0f - pan));
                const float rightGain = std::sqrt(juce::jmax(0.0f, 1.0f + pan));

                leftSample += voiceSample * leftGain * voiceNormaliser;
                rightSample += voiceSample * rightGain * voiceNormaliser;

                advancePhase(oscillatorPhases[(size_t) voice], oscillatorDelta);
                detuneRatio *= detuneStep;

                if (oscType == OscType::Analog
                    && syncRatio > 1.0f
                    && advancePhase(masterPhases[(size_t) voice], masterDelta))
                {
                    oscillatorPhases[(size_t) voice] = phaseOffset;
                }
                else if (syncRatio <= 1.0f || oscType != OscType::Analog)
                {
                    masterPhases[(size_t) voice] = oscillatorPhases[(size_t) voice];
                }
            }
        }

        const float mono = (leftSample + rightSample) * 0.5f;

        block.getChannelPointer(0)[sample] = numChannels == 1 ? mono : leftSample;

        if (numChannels >= 2)
            block.getChannelPointer(1)[sample] = rightSample;

        for (int channel = 2; channel < numChannels; ++channel)
            block.getChannelPointer(channel)[sample] = mono;
    }
}
