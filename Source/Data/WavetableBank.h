#pragma once

#include <JuceHeader.h>
#include <array>
#include <cmath>
#include <vector>

class WavetableBank final
{
public:
    static constexpr int numTables = 20;
    static constexpr int numFrames = 64;
    static constexpr int tableSize = 1024;
    static constexpr int tableMask = tableSize - 1;

    enum class WarpMode
    {
        off = 0,
        sync,
        bendPlus,
        bendMinus,
        bendPlusMinus,
        pwm,
        asym,
        flip,
        mirror,
        quantize,
        fold,
        count
    };

    static const WavetableBank& getInstance();

    static juce::StringArray getTableNames();
    static juce::StringArray getWarpModeNames();

    float sample(int tableIndex,
                 float framePosition,
                 double phase01,
                 WarpMode warpMode = WarpMode::off,
                 float warpAmount = 0.0f) const noexcept;

    float sampleRawFrame(int tableIndex, int frameIndex, double phase01) const noexcept;

    static double applyPhaseWarp(double phase01, WarpMode mode, float amount) noexcept;
    static float applySampleWarp(float sampleValue, double phase01, WarpMode mode, float amount) noexcept;

private:
    WavetableBank();

    using Frame = std::array<float, tableSize>;
    using Table = std::array<Frame, numFrames>;

    static void normaliseFrame(Frame& frame) noexcept;
    void buildAllTables();

    std::vector<Table> tables;
};
