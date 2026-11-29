#pragma once

#include <JuceHeader.h>
#include <array>
#include <atomic>

struct WaveformFrame
{
    static constexpr int pointCount = 512;

    std::array<float, pointCount> left {};
    std::array<float, pointCount> right {};
    float peak { 0.0f };
    float rmsLeft { 0.0f };
    float rmsRight { 0.0f };
    double sampleRate { 44100.0 };
};

class WaveformCapture final
{
public:
    static constexpr int queueCapacity = 32;

    void prepare(double sampleRate) noexcept;
    void setEnabled(bool shouldCapture) noexcept;
    void pushAudioBlock(const juce::AudioBuffer<float>& buffer) noexcept;
    bool pop(WaveformFrame& destination) noexcept;

private:
    static constexpr int queueStorageSize = queueCapacity + 1;
    static constexpr int ringSize = 2048;
    static constexpr int ringMask = ringSize - 1;
    static constexpr float silenceThreshold = 1.0e-5f;

    void resetProducerState() noexcept;
    void emitTriggeredFrame() noexcept;

    std::array<WaveformFrame, queueStorageSize> queue {};
    juce::AbstractFifo fifo { queueStorageSize };
    std::atomic<bool> enabled { false };

    std::array<float, ringSize> ringLeft {};
    std::array<float, ringSize> ringRight {};
    int ringWritePos { 0 };
    int samplesSinceEmit { 0 };
    int emitIntervalSamples { 1024 };
    double currentSampleRate { 44100.0 };
    bool wasEnabled { false };
};
