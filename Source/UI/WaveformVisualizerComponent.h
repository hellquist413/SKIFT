#pragma once

#include <JuceHeader.h>
#include <array>
#include <functional>
#include "../Data/WaveformCapture.h"

class SkiftAudioProcessor;

class WaveformVisualizerComponent final : public juce::Component,
                                          public juce::TooltipClient,
                                          private juce::Timer
{
public:
    enum class VisualMode
    {
        scope = 0,
        spectrum,
        ribbon3D,
        vectorscope
    };

    explicit WaveformVisualizerComponent(SkiftAudioProcessor& processorToUse);
    ~WaveformVisualizerComponent() override;

    void setActive(bool shouldBeActive);

    juce::String getTooltip() override;
    void paint(juce::Graphics& g) override;
    void resized() override;
    void visibilityChanged() override;
    void mouseUp(const juce::MouseEvent& event) override;

    // Clicking a view expands it; clicking again returns to the four-up strip.
    // The owner resizes this component when the state changes.
    bool isExpanded() const noexcept { return expandedView >= 0; }
    void collapse();
    std::function<void()> onExpandedChanged;

private:
    struct HistoryFrame
    {
        WaveformFrame waveform;
        float ageSeconds { 0.0f };
    };

    static constexpr int historyCapacity = 14;
    static constexpr float fadeDurationSeconds = 0.72f;
    static constexpr int fftOrder = 9; // 512-point FFT
    static constexpr int fftSize = 1 << fftOrder;

    void timerCallback() override;
    void appendFrame(const WaveformFrame& frame) noexcept;
    void clearHistory() noexcept;
    void drainCaptureQueue() noexcept;
    void updateSpectrum(const WaveformFrame& frame) noexcept;

    void paintScope(juce::Graphics& g, juce::Rectangle<float> area);
    void paintSpectrum(juce::Graphics& g, juce::Rectangle<float> area);
    void paintRibbon3D(juce::Graphics& g, juce::Rectangle<float> area);
    void paintVectorscope(juce::Graphics& g, juce::Rectangle<float> area);
    void ensureStaticBackgroundCache(float physicalScale);
    void rebuildSpectrumLookup(juce::Rectangle<float> area);
    static uint64_t currentThemeSignature() noexcept;

    SkiftAudioProcessor& processor;
    // All four views are shown at once, left to right.
    static constexpr int viewCount = 4;
    std::array<juce::Rectangle<int>, viewCount> viewBounds {};
    int expandedView { -1 };

    // Cached static layer (background fill, OLED frames/wells, headers, graticules) at native physical resolution
    juce::Image staticBgCache;
    int cachedPhysW { 0 };
    int cachedPhysH { 0 };
    int cachedExpandedView { -2 };
    bool cachedEco { false };
    uint64_t cachedThemeSig { 0 };

    // Reusable paths so live paint() performs zero per-frame heap allocations
    juce::Path scratchPathA;
    juce::Path scratchPathB;
    juce::Path scratchFillPath;

    // Precomputed log-frequency X -> FFT bin mapping for Spectrum (rebuilt only on resize or sample-rate change)
    struct SpectrumBinSample
    {
        float x { 0.0f };
        int bin0 { 1 };
        float frac { 0.0f };
    };
    std::vector<SpectrumBinSample> spectrumLookup;
    juce::Rectangle<float> cachedSpectrumArea;
    double cachedSpectrumRate { 0.0 };

    std::array<HistoryFrame, historyCapacity> history {};
    int nextHistoryIndex { 0 };
    int historyCount { 0 };
    bool active { false };
    double lastTimerSeconds { 0.0 };
    int frameTick { 0 };
    bool ecoShown { false };   // the "paused" picture has been drawn
    float silentSeconds { 0.0f };   // how long nothing has come in; the scopes stop redrawing once the trace has faded
    float normalizationPeak { 0.0f };
    float displayPeakDb { -60.0f };

    // Real-time FFT spectrum state
    juce::dsp::FFT fft { fftOrder };
    juce::dsp::WindowingFunction<float> hannWindow {
        (size_t) fftSize, juce::dsp::WindowingFunction<float>::hann
    };
    std::array<float, fftSize * 2> fftWorkspace {};
    std::array<float, fftSize / 2> smoothedSpectrum {};
    std::array<float, fftSize / 2> peakHoldSpectrum {};
    double lastSampleRate { 44100.0 };
};
