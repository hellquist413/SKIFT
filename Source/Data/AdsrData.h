#pragma once
#include <JuceHeader.h>
#include <cmath>

// ADSR with a selectable segment shape.
//   Digital: straight segments, bent by CURVE into power curves (curve 0 = linear).
//   Analog:  capacitor-style exponential segments; CURVE sets how hard they bend.
// Attack, decay and release each carry their own curve amount, and an optional HOLD stage
// keeps the peak before the decay starts.
// Every stage runs for exactly its set time, so both modes keep the same timing.
class AdsrData
{
public:
    enum class Mode { digital = 0, analog };

    void setSampleRate(double newSampleRate) noexcept { sampleRate = newSampleRate > 0.0 ? newSampleRate : 44100.0; }
    struct Settings
    {
        float attack { 0.1f }, hold { 0.0f }, decay { 0.1f }, sustain { 1.0f }, release { 0.1f };
        float attackCurve { 0.0f }, decayCurve { 0.0f }, releaseCurve { 0.0f }; // each -1..1
        int mode { 0 };
    };
    void applySettings(const Settings& settings) noexcept;

    void noteOn() noexcept;
    void noteOff() noexcept;
    void reset() noexcept;
    bool isActive() const noexcept { return stage != Stage::idle; }
    float getNextSample() noexcept;

    // Normalised segment shapes (progress 0..1), shared with the envelope display.
    static float riseShape(float progress, float curve, bool analog) noexcept;  // 0 -> 1
    static float fallShape(float progress, float curve, bool analog) noexcept;  // 1 -> 0

private:
    enum class Stage { idle, attack, hold, decay, sustain, release };

    void enterStage(Stage newStage) noexcept;

    double sampleRate { 44100.0 };
    float attackSeconds { 0.1f };
    float holdSeconds { 0.0f };
    float decaySeconds { 0.1f };
    float sustainLevel { 1.0f };
    float releaseSeconds { 0.1f };
    float attackCurve { 0.0f };
    float decayCurve { 0.0f };
    float releaseCurve { 0.0f };
    bool analog { false };

    Stage stageAfterAttack() const noexcept
    {
        return holdSeconds > 0.0f ? Stage::hold : (decaySeconds > 0.0f ? Stage::decay : Stage::sustain);
    }

    Stage stage { Stage::idle };
    float level { 0.0f };
    float stageStartLevel { 0.0f };
    float progress { 0.0f };
    float progressInc { 0.0f };
};
