#include "AdsrData.h"

void AdsrData::applySettings(const Settings& settings) noexcept
{
    attackSeconds = juce::jmax(0.0f, settings.attack);
    holdSeconds = juce::jmax(0.0f, settings.hold);
    decaySeconds = juce::jmax(0.0f, settings.decay);
    sustainLevel = juce::jlimit(0.0f, 1.0f, settings.sustain);
    releaseSeconds = juce::jmax(0.0f, settings.release);
    attackCurve = juce::jlimit(-1.0f, 1.0f, settings.attackCurve);
    decayCurve = juce::jlimit(-1.0f, 1.0f, settings.decayCurve);
    releaseCurve = juce::jlimit(-1.0f, 1.0f, settings.releaseCurve);
    analog = settings.mode == (int) Mode::analog;
}

float AdsrData::riseShape(float p, float curveAmount, bool analogMode) noexcept
{
    p = juce::jlimit(0.0f, 1.0f, p);
    curveAmount = juce::jlimit(-1.0f, 1.0f, curveAmount);
    if (analogMode)
    {
        // Charging capacitor at curve=0 (+4), sweeping symmetrically to +12 / -12 at +/-100%
        const float k = curveAmount >= 0.0f ? (4.0f + curveAmount * 8.0f) : (4.0f + curveAmount * 16.0f);
        if (std::abs(k) < 0.02f)
            return p;
        return (1.0f - std::exp(-k * p)) / (1.0f - std::exp(-k));
    }
    if (std::abs(curveAmount) < 0.005f)
        return p;
    // Symmetric power curve reaching full 100% bend in both directions
    const float exponent = std::pow(10.0f, std::abs(curveAmount));
    return curveAmount >= 0.0f ? (1.0f - std::pow(1.0f - p, exponent)) : std::pow(p, exponent);
}

float AdsrData::fallShape(float p, float curveAmount, bool analogMode) noexcept
{
    p = juce::jlimit(0.0f, 1.0f, p);
    curveAmount = juce::jlimit(-1.0f, 1.0f, curveAmount);
    if (analogMode)
    {
        // Discharging capacitor at curve=0 (+5), sweeping symmetrically to +12 / -12 at +/-100%
        const float k = curveAmount >= 0.0f ? (5.0f + curveAmount * 7.0f) : (5.0f + curveAmount * 17.0f);
        if (std::abs(k) < 0.02f)
            return 1.0f - p;
        const float floorValue = std::exp(-k);
        return (std::exp(-k * p) - floorValue) / (1.0f - floorValue);
    }
    if (std::abs(curveAmount) < 0.005f)
        return 1.0f - p;
    // Symmetric power curve reaching full 100% bend in both directions
    const float exponent = std::pow(10.0f, std::abs(curveAmount));
    return curveAmount >= 0.0f ? std::pow(1.0f - p, exponent) : (1.0f - std::pow(p, exponent));
}

void AdsrData::enterStage(Stage newStage) noexcept
{
    stage = newStage;
    stageStartLevel = level;
    progress = 0.0f;

    const float seconds = newStage == Stage::attack ? attackSeconds
                        : newStage == Stage::hold   ? holdSeconds
                        : newStage == Stage::decay  ? decaySeconds
                        : newStage == Stage::release ? releaseSeconds
                                                     : 0.0f;
    progressInc = seconds > 0.0f ? (float) (1.0 / ((double) seconds * sampleRate)) : 1.0f;
}

void AdsrData::noteOn() noexcept
{
    if (attackSeconds > 0.0f)
    {
        enterStage(Stage::attack);
    }
    else
    {
        level = 1.0f;
        enterStage(stageAfterAttack());
    }
}

void AdsrData::noteOff() noexcept
{
    if (stage == Stage::idle)
        return;

    if (releaseSeconds > 0.0f && level > 0.0f)
        enterStage(Stage::release);
    else
        reset();
}

void AdsrData::reset() noexcept
{
    stage = Stage::idle;
    level = 0.0f;
    stageStartLevel = 0.0f;
    progress = 0.0f;
}

float AdsrData::getNextSample() noexcept
{
    switch (stage)
    {
    case Stage::idle:
        return 0.0f;

    case Stage::attack:
        progress += progressInc;
        if (progress >= 1.0f)
        {
            level = 1.0f;
            enterStage(stageAfterAttack());
        }
        else
        {
            level = stageStartLevel + (1.0f - stageStartLevel) * riseShape(progress, attackCurve, analog);
        }
        break;

    case Stage::hold:
        progress += progressInc;
        level = 1.0f;
        if (progress >= 1.0f)
            enterStage(decaySeconds > 0.0f ? Stage::decay : Stage::sustain);
        break;

    case Stage::decay:
        progress += progressInc;
        if (progress >= 1.0f)
        {
            level = sustainLevel;
            enterStage(Stage::sustain);
        }
        else
        {
            level = sustainLevel + (stageStartLevel - sustainLevel) * fallShape(progress, decayCurve, analog);
        }
        break;

    case Stage::sustain:
        level = sustainLevel;
        break;

    case Stage::release:
        progress += progressInc;
        if (progress >= 1.0f)
            reset();
        else
            level = stageStartLevel * fallShape(progress, releaseCurve, analog);
        break;
    }

    return level;
}
