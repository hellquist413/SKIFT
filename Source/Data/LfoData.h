#pragma once

#include <JuceHeader.h>
#include <array>
#include <cmath>

namespace MusicalTime
{
// Keep indices 0..7 identical to legacy divisions so all saved presets stay 100% compatible.
// 0:4/1, 1:2/1, 2:1/1, 3:1/2, 4:1/4, 5:1/8, 6:1/16, 7:1/32
// New divisions are appended starting at index 8.
constexpr int divisionCount = 28;

struct DivisionInfo
{
    const char* label;
    double beatsPerCycle; // Quarter-notes (PPQ) per cycle
    const char* group;
};

inline constexpr std::array<DivisionInfo, divisionCount> divisions {{
    // Legacy indices 0..7 (DO NOT REORDER)
    { "4/1",    16.0,         "Bars" },
    { "2/1",    8.0,          "Bars" },
    { "1/1",    4.0,          "Straight" },
    { "1/2",    2.0,          "Straight" },
    { "1/4",    1.0,          "Straight" },
    { "1/8",    0.5,          "Straight" },
    { "1/16",   0.25,         "Straight" },
    { "1/32",   0.125,        "Straight" },

    // Appended Bars / Long
    { "8/1",    32.0,         "Bars" },
    { "3/1",    12.0,         "Bars" },

    // Appended Dotted
    { "2/1 D",  12.0,         "Dotted" },
    { "1/1 D",  6.0,          "Dotted" },
    { "1/2 D",  3.0,          "Dotted" },
    { "1/4 D",  1.5,          "Dotted" },
    { "1/8 D",  0.75,         "Dotted" },
    { "1/16 D", 0.375,        "Dotted" },
    { "1/32 D", 0.1875,       "Dotted" },

    // Appended Triplets
    { "1/1 T",  8.0 / 3.0,    "Triplet" },
    { "1/2 T",  4.0 / 3.0,    "Triplet" },
    { "1/4 T",  2.0 / 3.0,    "Triplet" },
    { "1/8 T",  1.0 / 3.0,    "Triplet" },
    { "1/16 T", 1.0 / 6.0,    "Triplet" },
    { "1/32 T", 1.0 / 12.0,   "Triplet" },

    // Fast & Polyrhythmic / Odd Signatures
    { "1/64",   0.0625,       "Straight" },
    { "1/64 T", 1.0 / 24.0,   "Triplet" },
    { "3/4",    3.0,          "Odd / Poly" },
    { "5/8",    2.5,          "Odd / Poly" },
    { "7/8",    3.5,          "Odd / Poly" }
}};

inline juce::StringArray getChoiceNames()
{
    juce::StringArray names;
    for (const auto& div : divisions)
        names.add(div.label);
    return names;
}

// Standard division menu template (grouped by STRAIGHT / DOTTED / TRIPLET / BARS / ODD / POLY),
// preserving item ID = parameterChoiceIndex + 1 so APVTS & saved presets stay 100% compatible while
// StepperComboBox (< / > and scroll wheel) steps predictably through each category.
inline void populateStandardDivisionBox(juce::ComboBox& box,
                                        const juce::StringArray& choices,
                                        int pinnedFirstChoiceIndex = -1)
{
    box.clear(juce::dontSendNotification);
    auto* menu = box.getRootMenu();
    juce::Array<bool> placed;
    placed.insertMultiple(0, false, choices.size());

    if (juce::isPositiveAndBelow(pinnedFirstChoiceIndex, choices.size()))
    {
        menu->addItem(pinnedFirstChoiceIndex + 1, choices[pinnedFirstChoiceIndex]);
        placed.set(pinnedFirstChoiceIndex, true);
    }

    const auto addSection = [&](const char* heading, std::initializer_list<const char*> labels)
    {
        juce::Array<int> matched;
        for (const char* label : labels)
        {
            const int idx = choices.indexOf(label);
            if (juce::isPositiveAndBelow(idx, choices.size()) && ! placed[idx])
            {
                matched.add(idx);
                placed.set(idx, true);
            }
        }
        if (matched.isEmpty())
            return;
        menu->addSectionHeader(heading);
        for (const int idx : matched)
            menu->addItem(idx + 1, choices[idx]);
    };

    addSection("STRAIGHT", {
        "1/1", "1/2", "1/4", "1/8", "1/16", "1/32", "1/64"
    });
    addSection("DOTTED", {
        "2/1 D", "1/1 D", "1/2 D", "1/4 D", "1/8 D", "1/16 D", "1/32 D"
    });
    addSection("TRIPLET", {
        "1/1 T", "1/2 T", "1/4 T", "1/8 T", "1/16 T", "1/32 T", "1/64 T"
    });
    addSection("BARS", {
        "8/1", "4/1", "3/1", "2/1"
    });
    addSection("ODD / POLY", {
        "3/4", "5/8", "7/8",
        "1/8 Q5", "1/16 Q5", "1/16 S7"
    });

    // Safety fallback: never drop an unknown future division label
    for (int i = 0; i < choices.size(); ++i)
        if (! placed[i])
            menu->addItem(i + 1, choices[i]);
}

// Populates a MusicalTime ComboBox with the shared standard division template.
inline void populateGroupedComboBox(juce::ComboBox& box)
{
    populateStandardDivisionBox(box, getChoiceNames());
}

// Binds a grouped MusicalTime ComboBox to an APVTS AudioParameterChoice using Item IDs
// (id = choiceIndex + 1) instead of menu display position, so grouped menus stay 100% synced
// with legacy parameter indices.
inline std::unique_ptr<juce::ParameterAttachment> attachGroupedComboBox(
    juce::AudioProcessorValueTreeState& apvts,
    const juce::String& paramId,
    juce::ComboBox& box)
{
    auto* param = apvts.getParameter(paramId);
    if (param == nullptr)
        return nullptr;

    auto* choiceParam = dynamic_cast<juce::AudioParameterChoice*>(param);
    const int maxChoiceIndex = choiceParam != nullptr
                             ? juce::jmax(0, choiceParam->choices.size() - 1)
                             : (divisionCount - 1);

    auto attachment = std::make_unique<juce::ParameterAttachment>(
        *param,
        [&box, maxChoiceIndex](float newValue)
        {
            const int choiceIndex = juce::jlimit(0, maxChoiceIndex, juce::roundToInt(newValue));
            box.setSelectedId(choiceIndex + 1, juce::dontSendNotification);
        });

    auto* rawAttachment = attachment.get();
    box.onChange = [&box, rawAttachment]
    {
        const int selectedId = box.getSelectedId();
        if (selectedId >= 1)
            rawAttachment->setValueAsCompleteGesture((float) (selectedId - 1));
    };

    attachment->sendInitialUpdate();
    return attachment;
}

inline double getBeatsPerCycle(int index) noexcept
{
    const int safeIndex = juce::jlimit(0, divisionCount - 1, index);
    return divisions[(size_t) safeIndex].beatsPerCycle;
}

inline double getFrequencyHz(int divisionIndex, double bpm) noexcept
{
    const double safeBpm = juce::jlimit(20.0, 300.0, bpm);
    const double beatsPerSecond = safeBpm / 60.0;
    return beatsPerSecond / getBeatsPerCycle(divisionIndex);
}
} // namespace MusicalTime

// The step LFO draws up to this many steps; STEP_LFO_LENGTH says how many of them loop.
inline constexpr int stepLfoMaxSteps = 16;

class LfoData final
{
public:
    enum class Shape
    {
        sine = 0,
        triangle,
        sawDown,
        sawUp,
        square,
        pulse25,
        sampleHold,
        smoothRandom,
        expPluck,
        drawn,        // the shape drawn in the LFO display (LFO<n>_DRAW_<i>)
        count
    };

    enum class TriggerMode
    {
        trig = 0,
        free,
        envelope,
        count
    };

    static juce::StringArray getShapeNames()
    {
        return {
            "Sine", "Triangle", "Saw Down", "Saw Up",
            "Square", "Pulse 25%", "S&H", "Smooth Rand", "Exp Pluck", "Draw"
        };
    }

    static juce::StringArray getTriggerModeNames()
    {
        return { "Trig", "Free", "Env" };
    }

    void prepare(double newSampleRate) noexcept;
    void reset() noexcept;
    void noteOn(float phaseOffset01, TriggerMode mode) noexcept;
    void syncToHostPpq(double hostPpq, int divisionIndex, float phaseOffset01, bool isPlaying) noexcept;
    void syncToFreePhase(double freePhase01, float randCurr, float randNxt, float phaseOffset01) noexcept;

    float processSample(float rateHz,
                        Shape shape,
                        TriggerMode mode,
                        float phaseOffset01,
                        bool unipolar) noexcept;

    double getVisualPhase() const noexcept { return visualPhase; }

    static float evaluateStaticShape(double phase01, Shape shape) noexcept;

    // Drawn shape: 32 points around the cycle. `curve` bends the way from one point to the next:
    // 0 = held steps, 0.5 = straight lines, 1 = rounded.
    static constexpr int drawPoints = 32;
    using DrawnShape = std::array<float, drawPoints>;
    void setDrawnShape(const DrawnShape& points, float curve) noexcept { drawnShape = points; drawnCurve = curve; }
    static float evaluateDrawnShape(double phase01, const DrawnShape& points, float curve) noexcept;

private:
    double sampleRate { 44100.0 };
    double phase { 0.0 };
    double visualPhase { 0.0 };
    bool envFinished { false };
    float currentRand { 0.0f };
    float nextRand { 0.0f };
    juce::Random rng;
    DrawnShape drawnShape {};
    float drawnCurve { 0.5f };
};
