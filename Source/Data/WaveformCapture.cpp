#include "WaveformCapture.h"

#include <cmath>

void WaveformCapture::prepare(double sampleRate) noexcept
{
    currentSampleRate = juce::jmax(8000.0, sampleRate);
    // ~45 fps capture cadence so UI stays silky smooth at 30-60 Hz
    emitIntervalSamples = juce::jmax(256, (int) std::lround(currentSampleRate / 45.0));
    wasEnabled = false;
    resetProducerState();
}

void WaveformCapture::setEnabled(bool shouldCapture) noexcept
{
    enabled.store(shouldCapture, std::memory_order_relaxed);
}

void WaveformCapture::pushAudioBlock(const juce::AudioBuffer<float>& buffer) noexcept
{
    const bool shouldCapture = enabled.load(std::memory_order_relaxed);

    if (! shouldCapture)
    {
        if (wasEnabled)
        {
            wasEnabled = false;
            resetProducerState();
        }
        return;
    }

    if (! wasEnabled)
    {
        wasEnabled = true;
        resetProducerState();
    }

    const int numChannels = buffer.getNumChannels();
    const int numSamples = buffer.getNumSamples();

    if (numChannels <= 0 || numSamples <= 0)
        return;

    const auto* left = buffer.getReadPointer(0);
    const auto* right = numChannels > 1 ? buffer.getReadPointer(1) : left;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const float l = juce::jlimit(-2.0f, 2.0f, left[sample]);
        const float r = juce::jlimit(-2.0f, 2.0f, right[sample]);
        ringLeft[(size_t) ringWritePos] = l;
        ringRight[(size_t) ringWritePos] = r;
        ringWritePos = (ringWritePos + 1) & ringMask;

        if (++samplesSinceEmit >= emitIntervalSamples)
        {
            samplesSinceEmit = 0;
            emitTriggeredFrame();
        }
    }
}

bool WaveformCapture::pop(WaveformFrame& destination) noexcept
{
    const auto read = fifo.read(1);

    if (read.blockSize1 > 0)
    {
        destination = queue[(size_t) read.startIndex1];
        return true;
    }

    if (read.blockSize2 > 0)
    {
        destination = queue[(size_t) read.startIndex2];
        return true;
    }

    return false;
}

void WaveformCapture::resetProducerState() noexcept
{
    ringLeft.fill(0.0f);
    ringRight.fill(0.0f);
    ringWritePos = 0;
    samplesSinceEmit = 0;
}

void WaveformCapture::emitTriggeredFrame() noexcept
{
    // Search backward in the ring buffer for a clean rising zero-crossing
    // so steady synth tones lock smoothly in the oscilloscope.
    constexpr int searchWindow = 1024;
    const int latestStart = (ringWritePos - WaveformFrame::pointCount) & ringMask;
    int triggerStart = latestStart;

    for (int back = 0; back < searchWindow; ++back)
    {
        const int idx = (latestStart - back) & ringMask;
        const int prevIdx = (idx - 1) & ringMask;
        const float prevMono = 0.5f * (ringLeft[(size_t) prevIdx] + ringRight[(size_t) prevIdx]);
        const float currMono = 0.5f * (ringLeft[(size_t) idx] + ringRight[(size_t) idx]);

        if (prevMono <= 0.0f && currMono > 0.0f)
        {
            triggerStart = idx;
            break;
        }
    }

    WaveformFrame frame;
    frame.sampleRate = currentSampleRate;
    float peak = 0.0f;
    double sumSqL = 0.0;
    double sumSqR = 0.0;

    for (int i = 0; i < WaveformFrame::pointCount; ++i)
    {
        const int idx = (triggerStart + i) & ringMask;
        const float l = ringLeft[(size_t) idx];
        const float r = ringRight[(size_t) idx];
        frame.left[(size_t) i] = l;
        frame.right[(size_t) i] = r;
        peak = juce::jmax(peak, juce::jmax(std::abs(l), std::abs(r)));
        sumSqL += (double) l * (double) l;
        sumSqR += (double) r * (double) r;
    }

    frame.peak = peak;
    frame.rmsLeft = (float) std::sqrt(sumSqL / (double) WaveformFrame::pointCount);
    frame.rmsRight = (float) std::sqrt(sumSqR / (double) WaveformFrame::pointCount);

    if (peak < silenceThreshold)
        return;

    const auto write = fifo.write(1);
    if (write.blockSize1 > 0)
        queue[(size_t) write.startIndex1] = frame;
    else if (write.blockSize2 > 0)
        queue[(size_t) write.startIndex2] = frame;
}
