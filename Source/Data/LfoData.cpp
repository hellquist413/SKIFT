#include "LfoData.h"

void LfoData::prepare(double newSampleRate) noexcept
{
    sampleRate = newSampleRate > 0.0 ? newSampleRate : 44100.0;
    reset();
}

void LfoData::reset() noexcept
{
    phase = 0.0;
    visualPhase = 0.0;
    envFinished = false;
    currentRand = rng.nextFloat() * 2.0f - 1.0f;
    nextRand = rng.nextFloat() * 2.0f - 1.0f;
}

void LfoData::noteOn(float phaseOffset01, TriggerMode mode) noexcept
{
    if (mode == TriggerMode::trig || mode == TriggerMode::envelope)
    {
        phase = 0.0;
        visualPhase = std::fmod((double) juce::jlimit(0.0f, 1.0f, phaseOffset01), 1.0);
        envFinished = false;
        currentRand = rng.nextFloat() * 2.0f - 1.0f;
        nextRand = rng.nextFloat() * 2.0f - 1.0f;
    }
}

void LfoData::syncToHostPpq(double hostPpq, int divisionIndex, float phaseOffset01, bool isPlaying) noexcept
{
    if (! isPlaying || ! std::isfinite(hostPpq))
        return;

    const double beatsPerCycle = MusicalTime::getBeatsPerCycle(divisionIndex);
    if (beatsPerCycle <= 0.0)
        return;

    double cycles = hostPpq / beatsPerCycle;
    cycles -= std::floor(cycles);
    if (cycles < 0.0)
        cycles += 1.0;

    phase = cycles;
    visualPhase = std::fmod(phase + (double) juce::jlimit(0.0f, 1.0f, phaseOffset01), 1.0);
}

void LfoData::syncToFreePhase(double freePhase01, float randCurr, float randNxt, float phaseOffset01) noexcept
{
    double p = freePhase01 - std::floor(freePhase01);
    if (p < 0.0)
        p += 1.0;
    phase = p;
    envFinished = false;
    currentRand = randCurr;
    nextRand = randNxt;
    visualPhase = std::fmod(phase + (double) juce::jlimit(0.0f, 1.0f, phaseOffset01), 1.0);
}

float LfoData::evaluateStaticShape(double phase01, Shape shape) noexcept
{
    double p = phase01 - std::floor(phase01);
    if (p < 0.0)
        p += 1.0;

    switch (shape)
    {
        case Shape::sine:
            return (float) std::sin(juce::MathConstants<double>::twoPi * p);

        case Shape::triangle:
            return (float) (p < 0.25 ? (p * 4.0)
                          : p < 0.75 ? (2.0 - p * 4.0)
                                     : (p * 4.0 - 4.0));

        case Shape::sawDown:
            return (float) (1.0 - 2.0 * p);

        case Shape::sawUp:
            return (float) (2.0 * p - 1.0);

        case Shape::square:
            return p < 0.5 ? 1.0f : -1.0f;

        case Shape::pulse25:
            return p < 0.25 ? 1.0f : -1.0f;

        case Shape::expPluck:
        {
            // Fast exponential decay from +1 down to -1 (pluck LFO)
            const double decay = std::exp(-5.0 * p);
            return (float) (decay * 2.0 - 1.0);
        }

        case Shape::sampleHold:
        {
            static constexpr std::array<float, 8> previewSH {
                0.72f, -0.45f, 0.25f, 0.92f, -0.82f, 0.12f, -0.28f, 0.58f
            };
            const int idx = juce::jlimit(0, 7, (int) (p * 8.0));
            return previewSH[(size_t) idx];
        }

        case Shape::smoothRandom:
        {
            static constexpr std::array<float, 8> previewSR {
                0.65f, -0.35f, 0.30f, 0.85f, -0.75f, 0.15f, -0.20f, 0.65f
            };
            const double scaled = p * 7.0;
            const int i0 = juce::jlimit(0, 6, (int) scaled);
            const float frac = (float) (scaled - (double) i0);
            const float smooth = frac * frac * (3.0f - 2.0f * frac);
            return previewSR[(size_t) i0] + (previewSR[(size_t) (i0 + 1)] - previewSR[(size_t) i0]) * smooth;
        }

        default:
            return (float) std::sin(juce::MathConstants<double>::twoPi * p);
    }
}

float LfoData::evaluateDrawnShape(double phase01, const DrawnShape& points, float curve) noexcept
{
    double p = phase01 - std::floor(phase01);
    const double scaled = p * (double) drawPoints;
    const int index = juce::jlimit(0, drawPoints - 1, (int) scaled);
    const float from = points[(size_t) index];
    const float to = points[(size_t) ((index + 1) % drawPoints)];
    float t = (float) (scaled - (double) index);

    curve = juce::jlimit(0.0f, 1.0f, curve);
    if (curve <= 0.5f)
    {
        // The step holds, then ramps to the next point over the last part of it
        const float ramp = curve * 2.0f;
        t = ramp > 0.001f ? juce::jlimit(0.0f, 1.0f, (t - (1.0f - ramp)) / ramp) : 0.0f;
    }
    else
    {
        const float round = (curve - 0.5f) * 2.0f;
        t += (t * t * (3.0f - 2.0f * t) - t) * round;
    }
    return juce::jlimit(-1.0f, 1.0f, from + (to - from) * t);
}

float LfoData::processSample(float rateHz,
                             Shape shape,
                             TriggerMode mode,
                             float phaseOffset01,
                             bool unipolar) noexcept
{
    double evalPhase = phase + (double) juce::jlimit(0.0f, 1.0f, phaseOffset01);

    if (mode == TriggerMode::envelope && envFinished)
        evalPhase = 0.999999;
    else
        evalPhase -= std::floor(evalPhase);

    visualPhase = evalPhase;

    float rawValue = 0.0f;
    if (shape == Shape::sampleHold)
    {
        rawValue = currentRand;
    }
    else if (shape == Shape::smoothRandom)
    {
        const float t = (float) evalPhase;
        const float smooth = t * t * (3.0f - 2.0f * t);
        rawValue = currentRand + (nextRand - currentRand) * smooth;
    }
    else if (shape == Shape::drawn)
    {
        rawValue = evaluateDrawnShape(evalPhase, drawnShape, drawnCurve);
    }
    else
    {
        rawValue = evaluateStaticShape(evalPhase, shape);
    }

    // Advance phase (allow up to 100 Hz for audio-rate LFO modulation!)
    if (! (mode == TriggerMode::envelope && envFinished))
    {
        const double delta = (double) juce::jlimit(0.0, 100.0, (double) rateHz) / sampleRate;
        phase += delta;

        if (phase >= 1.0)
        {
            if (mode == TriggerMode::envelope)
            {
                phase = 1.0;
                envFinished = true;
            }
            else
            {
                phase -= std::floor(phase);
                currentRand = nextRand;
                nextRand = rng.nextFloat() * 2.0f - 1.0f;
            }
        }
    }

    if (unipolar)
        return juce::jlimit(0.0f, 1.0f, rawValue * 0.5f + 0.5f);

    return rawValue;
}
