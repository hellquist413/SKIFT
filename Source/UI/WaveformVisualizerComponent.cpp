#include "WaveformVisualizerComponent.h"
#include "UiFrameRate.h"
#include "Theme.h"
#include "../PluginProcessor.h"

#include <cmath>

namespace
{
constexpr int timerFrequencyHz = 40;
constexpr float targetVisualPeak = 0.88f;
constexpr float normalizationReleaseSeconds = 0.45f;
constexpr float spectrumMinFreq = 30.0f;
constexpr float spectrumMaxFreq = 18000.0f;

double currentTimeSeconds() noexcept
{
    return juce::Time::getMillisecondCounterHiRes() * 0.001;
}

float physicalScaleFor(const juce::Graphics& g) noexcept
{
    const float s = g.getInternalContext().getPhysicalPixelScaleFactor();
    return juce::jlimit(1.0f, 3.0f, std::isfinite(s) && s > 0.0f ? s : 1.0f);
}

// CoreGraphics CGContextStrokePath computes the planar non-zero winding union of every pairwise
// segment self-intersection inside a single CGPath (O(N^2)), which stalls at 100-200ms/frame on
// dense high-frequency FM / ring-mod waveforms. Chunking polylines into small slices caps the
// per-stroke intersection count to a tiny constant while preserving crisp beveled joins.
void strokeChunkedPolyline(juce::Graphics& g,
                           juce::Path& scratch,
                           const juce::Point<float>* points,
                           int count,
                           float thickness,
                           int stride = 1)
{
    if (count < 2)
        return;

    constexpr int maxChunkSegments = 8;
    const int step = juce::jmax(1, stride);
    const juce::PathStrokeType stroke(thickness, juce::PathStrokeType::beveled, juce::PathStrokeType::butt);

    for (int start = 0; start < count - 1; start += maxChunkSegments * step)
    {
        const int end = juce::jmin(count - 1, start + maxChunkSegments * step);
        scratch.clear();
        scratch.startNewSubPath(points[start]);
        for (int i = start + step; i < end; i += step)
            scratch.lineTo(points[i]);
        scratch.lineTo(points[end]);
        g.strokePath(scratch, stroke);
    }
}

void fillVerticalColumns(juce::Graphics& g,
                         const juce::Point<float>* points,
                         int count,
                         float baselineY)
{
    if (count < 2)
        return;

    const float spanX = points[count - 1].x - points[0].x;
    const float colW = juce::jmax(1.0f, spanX / (float) (count - 1)) + 0.5f;
    for (int i = 0; i < count; ++i)
    {
        const float y = points[i].y;
        const float h = std::abs(y - baselineY);
        if (h > 0.25f)
            g.fillRect(points[i].x, juce::jmin(y, baselineY), colW, h);
    }
}
}

WaveformVisualizerComponent::WaveformVisualizerComponent(
    SkiftAudioProcessor& processorToUse)
    : processor(processorToUse)
{
    setName("Waveform visualizer");
    setTitle("Master Oscilloscope & Analyzer");
    setDescription("Real-time oscilloscope, FFT spectrum, 3D waterfall, and stereo vectorscope, shown side by side.");
    // paint() covers the entire component with staticBgCache / background; marking opaque prevents JUCE
    // from repainting the entire synth UI behind an expanded scope on every frame.
    setOpaque(true);
    setMouseCursor(juce::MouseCursor::PointingHandCursor);

    smoothedSpectrum.fill(-80.0f);
    peakHoldSpectrum.fill(-80.0f);
    scratchPathA.preallocateSpace(1024);
    scratchPathB.preallocateSpace(1024);
    scratchFillPath.preallocateSpace(1024);
}

WaveformVisualizerComponent::~WaveformVisualizerComponent()
{
    setActive(false);
}

uint64_t WaveformVisualizerComponent::currentThemeSignature() noexcept
{
    uint64_t h = 14695981039346656037ull;
    const auto mix = [&h](uint64_t v) noexcept
    {
        h ^= v;
        h *= 1099511628211ull;
    };
    mix((uint64_t) SynthUi::background.getARGB());
    mix((uint64_t) SynthUi::displayBg.getARGB());
    mix((uint64_t) SynthUi::accent.getARGB());
    mix((uint64_t) SynthUi::amber.getARGB());
    mix((uint64_t) SynthUi::violet.getARGB());
    mix((uint64_t) SynthUi::emerald.getARGB());
    mix((uint64_t) SynthUi::oledGrid.getARGB());
    mix((uint64_t) SynthUi::oledText.getARGB());
    mix((uint64_t) (SynthUi::isHardwareSkin() ? 1 : 0));
    mix((uint64_t) (SynthUi::isLightTheme ? 1 : 0));
    return h;
}

void WaveformVisualizerComponent::setActive(bool shouldBeActive)
{
    if (active == shouldBeActive)
        return;

    stopTimer();
    processor.setWaveformCaptureEnabled(false);
    active = shouldBeActive;
    clearHistory();
    drainCaptureQueue();

    if (active)
    {
        lastTimerSeconds = currentTimeSeconds();
        processor.setWaveformCaptureEnabled(true);
        startTimerHz(timerFrequencyHz);
    }

    repaint();
}

void WaveformVisualizerComponent::resized()
{
    cachedPhysW = 0; // force static background cache rebuild on next paint
    cachedSpectrumArea = {};

    auto area = getLocalBounds();
    if (expandedView >= 0)
    {
        for (int i = 0; i < viewCount; ++i)
            viewBounds[(size_t) i] = i == expandedView ? area : juce::Rectangle<int>();
        return;
    }

    constexpr int gap = 6;
    const int viewW = (area.getWidth() - gap * (viewCount - 1)) / viewCount;
    for (int i = 0; i < viewCount; ++i)
    {
        viewBounds[(size_t) i] = i == viewCount - 1 ? area : area.removeFromLeft(viewW);
        if (i < viewCount - 1)
            area.removeFromLeft(gap);
    }
}

juce::String WaveformVisualizerComponent::getTooltip()
{
    static constexpr std::array<const char*, viewCount> help {
        "Scope shows the output waveform over time.",
        "Spectrum shows the level at each frequency.",
        "3D Waterfall shows successive waveform traces.",
        "Vectorscope shows the relationship between the left and right channels."
    };
    const auto pos = getMouseXYRelative();
    for (size_t i = 0; i < viewBounds.size(); ++i)
        if (viewBounds[i].contains(pos))
            return juce::String(help[i]) + (expandedView >= 0 ? " Click to return to all four views." : " Click to expand.");
    return {};
}

void WaveformVisualizerComponent::mouseUp(const juce::MouseEvent& event)
{
    if (event.mouseWasDraggedSinceMouseDown())
        return;

    if (expandedView >= 0)
    {
        expandedView = -1;
    }
    else
    {
        for (int i = 0; i < viewCount; ++i)
            if (viewBounds[(size_t) i].contains(event.getPosition()))
                expandedView = i;
        if (expandedView < 0)
            return;
    }

    if (onExpandedChanged)
        onExpandedChanged();
    resized();
    repaint();
}

void WaveformVisualizerComponent::collapse()
{
    if (expandedView < 0)
        return;
    expandedView = -1;
    resized();
    repaint();
}

void WaveformVisualizerComponent::timerCallback()
{
    if (! active)
        return;

    // ECO: the scopes stop. One last repaint shows them as paused.
    if (UiFrameRate::eco.load(std::memory_order_relaxed))
    {
        if (! ecoShown)
        {
            ecoShown = true;
            repaint();
        }
        return;
    }
    ecoShown = false;

    const double now = currentTimeSeconds();
    const float elapsed = (float) juce::jlimit(0.0, 0.25, now - lastTimerSeconds);
    lastTimerSeconds = now;
    normalizationPeak *= std::exp(-elapsed / normalizationReleaseSeconds);

    const bool needSpectrum = (expandedView < 0 || expandedView == (int) VisualMode::spectrum);
    const bool needHistory  = (expandedView != (int) VisualMode::spectrum);

    if (needHistory)
    {
        for (int offset = 0; offset < historyCount; ++offset)
        {
            const int index = (nextHistoryIndex - historyCount + offset + historyCapacity) % historyCapacity;
            history[(size_t) index].ageSeconds += elapsed;
        }

        while (historyCount > 0)
        {
            const int oldestIndex = (nextHistoryIndex - historyCount + historyCapacity) % historyCapacity;
            if (history[(size_t) oldestIndex].ageSeconds < fadeDurationSeconds)
                break;
            --historyCount;
        }
    }

    WaveformFrame frame;
    WaveformFrame latestFrame;
    bool receivedFrame = false;

    for (int drained = 0; drained < WaveformCapture::queueCapacity; ++drained)
    {
        if (! processor.popWaveformFrame(frame))
            break;
        latestFrame = frame;
        receivedFrame = true;
    }

    if (receivedFrame)
    {
        lastSampleRate = latestFrame.sampleRate > 0.0 ? latestFrame.sampleRate : 44100.0;
        normalizationPeak = juce::jmax(normalizationPeak, latestFrame.peak);
        displayPeakDb = juce::Decibels::gainToDecibels(juce::jmax(1.0e-4f, latestFrame.peak), -60.0f);
        if (needHistory)
            appendFrame(latestFrame);
        if (needSpectrum)
            updateSpectrum(latestFrame);
    }
    else
    {
        // Smooth decay of spectrum & peak readout when idle
        displayPeakDb = juce::jmax(-60.0f, displayPeakDb - elapsed * 60.0f);
        if (needSpectrum)
        {
            for (size_t i = 0; i < smoothedSpectrum.size(); ++i)
            {
                smoothedSpectrum[i] = juce::jmax(-80.0f, smoothedSpectrum[i] - elapsed * 58.0f);
                peakHoldSpectrum[i] = juce::jmax(-80.0f, peakHoldSpectrum[i] - elapsed * 24.0f);
            }
        }
    }

    // Silence: keep drawing while the last trace and the peak-hold line fade, then stop until sound returns.
    const bool silent = ! receivedFrame || latestFrame.peak < 1.0e-4f;
    silentSeconds = silent ? silentSeconds + elapsed : 0.0f;
    if (silentSeconds > fadeDurationSeconds + 4.0f)
        return;

    // The audio is read at every tick; the picture follows the shared frame rate
    if (UiFrameRate::tick(frameTick, timerFrequencyHz))
        repaint();
}

void WaveformVisualizerComponent::updateSpectrum(const WaveformFrame& frame) noexcept
{
    fftWorkspace.fill(0.0f);
    for (int i = 0; i < fftSize; ++i)
        fftWorkspace[(size_t) i] = 0.5f * (frame.left[(size_t) i] + frame.right[(size_t) i]);

    hannWindow.multiplyWithWindowingTable(fftWorkspace.data(), (size_t) fftSize);
    fft.performFrequencyOnlyForwardTransform(fftWorkspace.data());

    const float norm = 2.0f / (float) fftSize;
    for (size_t bin = 0; bin < smoothedSpectrum.size(); ++bin)
    {
        const float mag = fftWorkspace[bin] * norm;
        const float db = juce::jlimit(-80.0f, 3.0f, juce::Decibels::gainToDecibels(mag, -80.0f));
        const float attack = db > smoothedSpectrum[bin] ? 0.55f : 0.22f;
        smoothedSpectrum[bin] += (db - smoothedSpectrum[bin]) * attack;
        if (db > peakHoldSpectrum[bin])
            peakHoldSpectrum[bin] = db;
        else
            peakHoldSpectrum[bin] = juce::jmax(smoothedSpectrum[bin], peakHoldSpectrum[bin] - 0.55f);
    }
}

void WaveformVisualizerComponent::ensureStaticBackgroundCache(float physicalScale)
{
    const int logW = getWidth();
    const int logH = getHeight();
    if (logW <= 0 || logH <= 0)
        return;

    const int physW = juce::jmax(1, juce::roundToInt((float) logW * physicalScale));
    const int physH = juce::jmax(1, juce::roundToInt((float) logH * physicalScale));
    const bool eco = UiFrameRate::eco.load(std::memory_order_relaxed);
    const uint64_t themeSig = currentThemeSignature();

    if (staticBgCache.isValid()
        && cachedPhysW == physW && cachedPhysH == physH
        && cachedExpandedView == expandedView
        && cachedEco == eco
        && cachedThemeSig == themeSig)
    {
        return;
    }

    // Native 32-bit ARGB matches macOS CGBitmapContext 1:1 (avoids per-frame 24->32-bit conversion on blit)
    staticBgCache = juce::Image(juce::Image::ARGB, physW, physH, true);
    cachedPhysW = physW;
    cachedPhysH = physH;
    cachedExpandedView = expandedView;
    cachedEco = eco;
    cachedThemeSig = themeSig;

    juce::Graphics g(staticBgCache);
    g.addTransform(juce::AffineTransform::scale((float) physW / (float) logW, (float) physH / (float) logH));
    g.fillAll(SynthUi::background);

    static const std::array<const char*, viewCount> titles { "SCOPE", "SPECTRUM", "3D WATERFALL", "VECTORSCOPE" };
    static const std::array<SynthUi::Glyph, viewCount> glyphs {
        SynthUi::Glyph::wave, SynthUi::Glyph::bars, SynthUi::Glyph::triangle, SynthUi::Glyph::eye
    };
    const std::array<juce::Colour, viewCount> accents {
        SynthUi::accent, SynthUi::amber, SynthUi::violet, SynthUi::emerald
    };

    for (int view = 0; view < viewCount; ++view)
    {
        const auto bounds = viewBounds[(size_t) view].toFloat().reduced(0.5f);
        if (bounds.getWidth() < 24.0f || bounds.getHeight() < 30.0f)
            continue;

        const auto accentCol = accents[(size_t) view];
        SynthUi::drawOledScreen(g, bounds, 2.0f, accentCol.withAlpha(0.45f));

        auto headerArea = bounds.reduced(7.0f, 3.0f).removeFromTop(14.0f);
        SynthUi::drawGlyph(g, headerArea.removeFromLeft(11.0f).withSizeKeepingCentre(10.0f, 10.0f),
                           glyphs[(size_t) view], accentCol, 1.0f);
        headerArea.removeFromLeft(5.0f);
        g.setColour(SynthUi::oledText.withAlpha(0.86f));
        g.setFont(juce::Font(juce::FontOptions(9.5f).withStyle("Bold")).withExtraKerningFactor(0.10f));
        g.drawText(titles[(size_t) view], headerArea, juce::Justification::centredLeft, false);

        if (expandedView >= 0)
        {
            g.setColour(SynthUi::oledTextMuted);
            g.setFont(juce::FontOptions(9.5f));
            g.drawText("CLICK TO CLOSE", headerArea, juce::Justification::centredRight, false);
        }

        auto content = bounds.reduced(6.0f, 4.0f);
        content.removeFromTop(15.0f);

        juce::Graphics::ScopedSaveState clipState(g);
        g.reduceClipRegion(content.toNearestInt());

        if (eco)
        {
            g.setColour(SynthUi::oledTextDim);
            g.setFont(juce::FontOptions(9.5f));
            g.drawText("PAUSED (ECO)", content, juce::Justification::centred, false);
            continue;
        }

        switch ((VisualMode) view)
        {
            case VisualMode::scope:
            {
                const float midY = content.getCentreY();
                const float amp = content.getHeight() * 0.44f;
                g.setColour(SynthUi::oledGrid.withAlpha(0.24f));
                for (int i = 1; i < 8; ++i)
                {
                    const float x = content.getX() + content.getWidth() * (float) i / 8.0f;
                    g.drawVerticalLine(juce::roundToInt(x), content.getY(), content.getBottom());
                }
                g.drawHorizontalLine(juce::roundToInt(midY - amp * 0.5f), content.getX(), content.getRight());
                g.drawHorizontalLine(juce::roundToInt(midY + amp * 0.5f), content.getX(), content.getRight());
                g.setColour(SynthUi::oledGrid.withAlpha(0.45f));
                g.drawHorizontalLine(juce::roundToInt(midY), content.getX(), content.getRight());
                break;
            }
            case VisualMode::spectrum:
            {
                static constexpr std::array<float, 3> gridFreqs { 100.0f, 1000.0f, 10000.0f };
                static constexpr std::array<const char*, 3> gridLabels { "100", "1k", "10k" };
                g.setFont(juce::FontOptions(9.5f));
                for (size_t i = 0; i < gridFreqs.size(); ++i)
                {
                    const float normX = juce::mapFromLog10(gridFreqs[i], spectrumMinFreq, spectrumMaxFreq);
                    const float x = content.getX() + normX * content.getWidth();
                    g.setColour(SynthUi::oledGrid.withAlpha(0.32f));
                    g.drawVerticalLine(juce::roundToInt(x), content.getY(), content.getBottom());
                    g.setColour(SynthUi::oledTextDim);
                    g.drawText(gridLabels[i], juce::Rectangle<float>(x + 2.0f, content.getBottom() - 13.0f, 26.0f, 12.0f),
                               juce::Justification::centredLeft, false);
                }
                for (float db = -60.0f; db <= -12.0f; db += 18.0f)
                {
                    const float y = juce::jmap(db, -78.0f, 0.0f, content.getBottom(), content.getY());
                    g.setColour(SynthUi::oledGrid.withAlpha(0.20f));
                    g.drawHorizontalLine(juce::roundToInt(y), content.getX(), content.getRight());
                }
                break;
            }
            case VisualMode::ribbon3D:
            {
                const float horizonY = content.getY() + content.getHeight() * 0.14f;
                const float frontY = content.getBottom() - content.getHeight() * 0.30f;
                const float centreX = content.getCentreX();
                g.setColour(SynthUi::oledGrid.withAlpha(0.24f));
                for (int line = 0; line <= 8; ++line)
                {
                    const float p = (float) line / 8.0f;
                    const float x = juce::jmap(p, content.getX(), content.getRight());
                    g.drawLine(centreX + (x - centreX) * 0.34f, horizonY, x, frontY, 1.0f);
                }
                for (int line = 0; line <= 5; ++line)
                {
                    const float p = (float) line / 5.0f;
                    const float y = juce::jmap(p * p, horizonY, frontY);
                    const float halfW = content.getWidth() * juce::jmap(p, 0.34f, 1.0f) * 0.5f;
                    g.drawLine(centreX - halfW, y, centreX + halfW, y, 1.0f);
                }
                break;
            }
            case VisualMode::vectorscope:
            {
                const float radius = juce::jmin(content.getWidth(), content.getHeight()) * 0.46f;
                const auto centre = content.getCentre();
                g.setColour(SynthUi::oledGrid.withAlpha(0.28f));
                g.drawEllipse(centre.x - radius, centre.y - radius, radius * 2.0f, radius * 2.0f, 1.0f);
                g.drawEllipse(centre.x - radius * 0.5f, centre.y - radius * 0.5f, radius, radius, 0.8f);
                const float diag = radius * 0.7071f;
                g.drawLine(centre.x - diag, centre.y - diag, centre.x + diag, centre.y + diag, 0.9f);
                g.drawLine(centre.x - diag, centre.y + diag, centre.x + diag, centre.y - diag, 0.9f);
                g.setColour(SynthUi::oledTextDim);
                g.setFont(juce::FontOptions(9.5f).withStyle("Bold"));
                g.drawText("L", juce::Rectangle<float>(centre.x - diag - 14.0f, centre.y - diag - 6.0f, 12.0f, 12.0f),
                           juce::Justification::centred, false);
                g.drawText("R", juce::Rectangle<float>(centre.x + diag + 2.0f, centre.y - diag - 6.0f, 12.0f, 12.0f),
                           juce::Justification::centred, false);
                break;
            }
        }
    }
}

void WaveformVisualizerComponent::rebuildSpectrumLookup(juce::Rectangle<float> area)
{
    if (cachedSpectrumArea == area && std::abs(cachedSpectrumRate - lastSampleRate) < 1.0 && ! spectrumLookup.empty())
        return;

    cachedSpectrumArea = area;
    cachedSpectrumRate = lastSampleRate;

    const int numBins = (int) smoothedSpectrum.size();
    const float binHz = (float) lastSampleRate / (float) fftSize;
    const int pixelSteps = juce::jlimit(64, 240, (int) area.getWidth() / 3);
    spectrumLookup.resize((size_t) (pixelSteps + 1));

    for (int step = 0; step <= pixelSteps; ++step)
    {
        const float normX = (float) step / (float) pixelSteps;
        const float freq = juce::mapToLog10(normX, spectrumMinFreq, spectrumMaxFreq);
        const float exactBin = juce::jlimit(1.0f, (float) (numBins - 2), freq / juce::jmax(1.0f, binHz));
        const int b0 = (int) exactBin;
        spectrumLookup[(size_t) step] = {
            area.getX() + normX * area.getWidth(),
            b0,
            exactBin - (float) b0
        };
    }
}

void WaveformVisualizerComponent::paint(juce::Graphics& g)
{
    const float physScale = physicalScaleFor(g);
    ensureStaticBackgroundCache(physScale);

    if (staticBgCache.isValid())
    {
        // Fast 1:1 physical-pixel blit of the cached static frames, headers, OLED wells, and graticules
        g.setImageResamplingQuality(juce::Graphics::lowResamplingQuality);
        g.drawImage(staticBgCache, getLocalBounds().toFloat(), juce::RectanglePlacement::stretchToFit);
    }
    else
    {
        g.fillAll(SynthUi::background);
    }

    if (UiFrameRate::eco.load(std::memory_order_relaxed))
        return;

    for (int view = 0; view < viewCount; ++view)
    {
        const auto bounds = viewBounds[(size_t) view].toFloat().reduced(0.5f);
        if (bounds.getWidth() < 24.0f || bounds.getHeight() < 30.0f)
            continue;

        // Live peak dB readout in the 4-up scope header
        if (expandedView < 0 && view == 0 && displayPeakDb > -59.0f)
        {
            auto headerArea = bounds.reduced(7.0f, 3.0f).removeFromTop(14.0f);
            headerArea.removeFromLeft(16.0f);
            if (headerArea.getWidth() > 96.0f)
            {
                g.setColour(displayPeakDb > -1.0f ? SynthUi::coral : SynthUi::oledTextMuted);
                g.setFont(juce::FontOptions(9.5f));
                g.drawText(juce::String(displayPeakDb, 1) + " dB", headerArea, juce::Justification::centredRight, false);
            }
        }

        auto content = bounds.reduced(6.0f, 4.0f);
        content.removeFromTop(15.0f);

        juce::Graphics::ScopedSaveState clipState(g);
        g.reduceClipRegion(content.toNearestInt());

        switch ((VisualMode) view)
        {
            case VisualMode::scope:       paintScope(g, content); break;
            case VisualMode::spectrum:    paintSpectrum(g, content); break;
            case VisualMode::ribbon3D:    paintRibbon3D(g, content); break;
            case VisualMode::vectorscope: paintVectorscope(g, content); break;
        }
    }
}

void WaveformVisualizerComponent::paintScope(juce::Graphics& g, juce::Rectangle<float> area)
{
    const float midY = area.getCentreY();
    const float amp = area.getHeight() * 0.44f;

    if (historyCount == 0)
    {
        g.setColour(SynthUi::accent.withAlpha(0.32f));
        g.drawLine(area.getX(), midY, area.getRight(), midY, 1.4f);
        return;
    }

    const float gainScale = targetVisualPeak / juce::jmax(normalizationPeak, 0.12f);
    const int trailFrames = juce::jmin(historyCount, 3);
    std::array<juce::Point<float>, WaveformFrame::pointCount / 2 + 1> ptsL {};
    std::array<juce::Point<float>, WaveformFrame::pointCount / 2 + 1> ptsR {};

    for (int t = 0; t < trailFrames; ++t)
    {
        const int offset = historyCount - trailFrames + t;
        const int index = (nextHistoryIndex - historyCount + offset + historyCapacity) % historyCapacity;
        const auto& entry = history[(size_t) index];
        const bool isNewest = (t == trailFrames - 1);
        const float fade = isNewest ? 1.0f : (0.16f + 0.16f * (float) t);

        const int step = isNewest ? 2 : 4;
        const float invMax = 1.0f / (float) (WaveformFrame::pointCount - 1);
        int count = 0;

        for (int p = 0; p < WaveformFrame::pointCount; p += step)
        {
            const float x = area.getX() + ((float) p * invMax) * area.getWidth();
            const float lVal = juce::jlimit(-1.0f, 1.0f, entry.waveform.left[(size_t) p] * gainScale);
            ptsL[(size_t) count] = { x, midY - lVal * amp };

            if (isNewest)
            {
                const float rVal = juce::jlimit(-1.0f, 1.0f, entry.waveform.right[(size_t) p] * gainScale);
                ptsR[(size_t) count] = { x, midY - rVal * amp };
            }
            ++count;
        }

        if (isNewest)
        {
            // Fast column fill avoids self-crossing polygon triangulation across midY in CoreGraphics
            g.setColour(SynthUi::blendOver(SynthUi::displayBg, SynthUi::accent.withAlpha(0.11f)));
            fillVerticalColumns(g, ptsL.data(), count, midY);
            g.setColour(SynthUi::oledGrid.withAlpha(0.45f));
            g.drawHorizontalLine(juce::roundToInt(midY), area.getX(), area.getRight());

            // Right channel (violet): soft halo + crisp core (chunked to prevent CoreGraphics O(N^2) stroke union)
            g.setColour(SynthUi::violet.withAlpha(0.20f));
            strokeChunkedPolyline(g, scratchPathB, ptsR.data(), count, 3.2f, 2);
            g.setColour(SynthUi::violet.withAlpha(0.78f));
            strokeChunkedPolyline(g, scratchPathB, ptsR.data(), count, 1.35f, 1);

            // Left channel (cyan) bloom + crisp core
            g.setColour(SynthUi::accent.withAlpha(0.22f));
            strokeChunkedPolyline(g, scratchPathA, ptsL.data(), count, 3.8f, 2);
            g.setColour(SynthUi::accent.brighter(0.2f));
            strokeChunkedPolyline(g, scratchPathA, ptsL.data(), count, 1.8f, 1);
        }
        else
        {
            g.setColour(SynthUi::accent.withAlpha(fade * 0.28f));
            strokeChunkedPolyline(g, scratchPathA, ptsL.data(), count, 1.0f, 1);
        }
    }
}

void WaveformVisualizerComponent::paintSpectrum(juce::Graphics& g, juce::Rectangle<float> area)
{
    rebuildSpectrumLookup(area);
    if (spectrumLookup.empty())
        return;

    scratchPathA.clear();
    scratchPathB.clear();

    const float bottom = area.getBottom();
    const float top = area.getY();
    const float scaleY = (top - bottom) / 78.0f;

    for (size_t i = 0; i < spectrumLookup.size(); ++i)
    {
        const auto& s = spectrumLookup[i];
        const float db = smoothedSpectrum[(size_t) s.bin0]
            + (smoothedSpectrum[(size_t) (s.bin0 + 1)] - smoothedSpectrum[(size_t) s.bin0]) * s.frac;
        const float pk = peakHoldSpectrum[(size_t) s.bin0]
            + (peakHoldSpectrum[(size_t) (s.bin0 + 1)] - peakHoldSpectrum[(size_t) s.bin0]) * s.frac;

        const float y   = juce::jlimit(top, bottom, bottom + (db + 78.0f) * scaleY);
        const float yPk = juce::jlimit(top, bottom, bottom + (pk + 78.0f) * scaleY);

        if (i == 0)
        {
            scratchPathA.startNewSubPath(s.x, y);
            scratchPathB.startNewSubPath(s.x, yPk);
        }
        else
        {
            scratchPathA.lineTo(s.x, y);
            scratchPathB.lineTo(s.x, yPk);
        }
    }

    scratchFillPath = scratchPathA;
    scratchFillPath.lineTo(area.getRight(), bottom);
    scratchFillPath.lineTo(area.getX(), bottom);
    scratchFillPath.closeSubPath();

    // Opaque pre-blended fill (avoids translucent full-screen fillPath alpha blending in CoreGraphics)
    g.setColour(SynthUi::blendOver(SynthUi::displayBg, SynthUi::amber.interpolatedWith(SynthUi::violet, 0.30f).withAlpha(0.22f)));
    g.fillPath(scratchFillPath);

    g.setColour(SynthUi::amber.withAlpha(0.32f));
    g.strokePath(scratchPathB, juce::PathStrokeType(1.0f, juce::PathStrokeType::beveled, juce::PathStrokeType::butt));

    g.setColour(SynthUi::amber.withAlpha(0.24f));
    g.strokePath(scratchPathA, juce::PathStrokeType(3.2f, juce::PathStrokeType::beveled, juce::PathStrokeType::butt));
    g.setColour(SynthUi::amber.brighter(0.2f));
    g.strokePath(scratchPathA, juce::PathStrokeType(1.6f, juce::PathStrokeType::beveled, juce::PathStrokeType::butt));
}

void WaveformVisualizerComponent::paintRibbon3D(juce::Graphics& g, juce::Rectangle<float> area)
{
    if (historyCount == 0)
        return;

    const float horizonY = area.getY() + area.getHeight() * 0.14f;
    const float frontY = area.getBottom() - area.getHeight() * 0.30f;
    const float centreX = area.getCentreX();
    const float visualGain = targetVisualPeak / juce::jmax(normalizationPeak, 0.08f);
    const int maxRibbons = juce::jmin(historyCount, 10);
    const int startOffset = historyCount - maxRibbons;
    const float invMax = 1.0f / (float) (WaveformFrame::pointCount - 1);
    std::array<juce::Point<float>, WaveformFrame::pointCount / 6 + 2> ptsL {};
    std::array<juce::Point<float>, WaveformFrame::pointCount / 6 + 2> ptsR {};

    for (int offset = startOffset; offset < historyCount; ++offset)
    {
        const int index = (nextHistoryIndex - historyCount + offset + historyCapacity) % historyCapacity;
        const auto& entry = history[(size_t) index];
        const float depth = juce::jlimit(0.0f, 1.0f, entry.ageSeconds / fadeDurationSeconds);
        const float vis = 1.0f - depth;
        const float alpha = vis * vis;
        const bool newest = (offset == historyCount - 1);
        const int rankFromFront = (historyCount - 1) - offset;

        if (alpha < 0.04f)
            continue;

        const float hScale = juce::jmap(depth, 1.0f, 0.34f);
        const float baseline = juce::jmap(depth, frontY, horizonY);
        const float amp = area.getHeight() * 0.24f * juce::jmap(depth, 1.0f, 0.35f);
        const bool drawRight = (rankFromFront < 3) && (newest || alpha > 0.18f);
        const int pointStep = (rankFromFront < 4 || area.getWidth() > 420.0f) ? 6 : 8;

        int count = 0;
        for (int p = 0; p < WaveformFrame::pointCount; p += pointStep)
        {
            const float prop = (float) p * invMax;
            const float x = centreX + (juce::jmap(prop, area.getX(), area.getRight()) - centreX) * hScale;
            const float sL = juce::jlimit(-1.0f, 1.0f, entry.waveform.left[(size_t) p] * visualGain);
            ptsL[(size_t) count] = { x, baseline - sL * amp };

            if (drawRight)
            {
                const float sR = juce::jlimit(-1.0f, 1.0f, entry.waveform.right[(size_t) p] * visualGain);
                ptsR[(size_t) count] = { x, baseline - sR * amp + 2.5f * vis };
            }
            ++count;
        }

        if (newest)
        {
            g.setColour(SynthUi::accent.withAlpha(0.13f));
            fillVerticalColumns(g, ptsL.data(), count, baseline);
        }

        if (drawRight)
        {
            g.setColour(SynthUi::violet.withAlpha(alpha * (newest ? 0.85f : 0.35f)));
            strokeChunkedPolyline(g, scratchPathB, ptsR.data(), count, newest ? 1.4f : 0.9f);
        }
        g.setColour(SynthUi::accent.withAlpha(alpha * (newest ? 0.98f : 0.45f)));
        strokeChunkedPolyline(g, scratchPathA, ptsL.data(), count, newest ? 1.8f : 1.0f);
    }
}

void WaveformVisualizerComponent::paintVectorscope(juce::Graphics& g, juce::Rectangle<float> area)
{
    if (historyCount == 0)
        return;

    const float radius = juce::jmin(area.getWidth(), area.getHeight()) * 0.46f;
    const auto centre = area.getCentre();
    const float gainScale = targetVisualPeak / juce::jmax(normalizationPeak, 0.12f);
    const int trailFrames = juce::jmin(historyCount, 3);

    // Individual drawLine segments keep CoreGraphics strictly O(N) instead of O(N^2) self-intersection
    // outline union across 256+ Lissajous crossings (which previously caused 100-200ms frame stalls).
    auto drawTrace = [&](const WaveformFrame& wf, int step, float thickness)
    {
        float prevX = 0.0f;
        float prevY = 0.0f;
        bool hasPrev = false;

        for (int p = 0; p < WaveformFrame::pointCount; p += step)
        {
            const float l = juce::jlimit(-1.0f, 1.0f, wf.left[(size_t) p] * gainScale);
            const float r = juce::jlimit(-1.0f, 1.0f, wf.right[(size_t) p] * gainScale);
            const float side = (r - l) * 0.7071f;
            const float mid  = (l + r) * 0.7071f;
            const float x = centre.x + side * radius;
            const float y = centre.y - mid * radius;

            if (hasPrev)
            {
                const float dx = x - prevX;
                const float dy = y - prevY;
                if (dx * dx + dy * dy >= 0.04f)
                    g.drawLine(prevX, prevY, x, y, thickness);
            }
            prevX = x;
            prevY = y;
            hasPrev = true;
        }
    };

    for (int t = 0; t < trailFrames; ++t)
    {
        const int offset = historyCount - trailFrames + t;
        const int index = (nextHistoryIndex - historyCount + offset + historyCapacity) % historyCapacity;
        const auto& entry = history[(size_t) index];
        const bool newest = (t == trailFrames - 1);

        if (newest)
        {
            g.setColour(SynthUi::emerald.withAlpha(0.18f));
            drawTrace(entry.waveform, 4, 3.2f);
            g.setColour(SynthUi::emerald.brighter(0.2f));
            drawTrace(entry.waveform, 2, 1.4f);
        }
        else
        {
            g.setColour(SynthUi::accent.withAlpha(0.16f * (float) (t + 1)));
            drawTrace(entry.waveform, 4, 1.0f);
        }
    }
}

void WaveformVisualizerComponent::visibilityChanged()
{
    setActive(isVisible());
}

void WaveformVisualizerComponent::appendFrame(const WaveformFrame& frame) noexcept
{
    history[(size_t) nextHistoryIndex] = { frame, 0.0f };
    nextHistoryIndex = (nextHistoryIndex + 1) % historyCapacity;
    historyCount = juce::jmin(historyCount + 1, historyCapacity);
}

void WaveformVisualizerComponent::clearHistory() noexcept
{
    for (auto& entry : history)
        entry = {};

    nextHistoryIndex = 0;
    historyCount = 0;
    lastTimerSeconds = 0.0;
    normalizationPeak = 0.0f;
}

void WaveformVisualizerComponent::drainCaptureQueue() noexcept
{
    WaveformFrame discarded;
    for (int drained = 0; drained < WaveformCapture::queueCapacity; ++drained)
        if (! processor.popWaveformFrame(discarded))
            break;
}
