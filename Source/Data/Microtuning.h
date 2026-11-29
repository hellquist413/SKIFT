#pragma once

#include <JuceHeader.h>
#include <array>

class Microtuning final
{
public:
    static constexpr int numScales = 20;

    enum class Scale
    {
        defaultScale = 0,
        albert,
        barockAndRoll,
        bohlenPierce,
        cryptoBach,
        easternFrets,
        easternKeys,
        equal19,
        equalBeats,
        gamut,
        impressionism1,
        impressionism2,
        invertedOctaves,
        mostlyHarmless,
        noFlats1,
        noFlats2,
        octaveToggle,
        justIntonation,
        slendro,
        pelog,
        count
    };

    static juce::StringArray getScaleNames();

    // Converts a MIDI note number to a continuous fractional MIDI note using the selected
    // microtuning scale, transpose (semitones) and fine tune (cents).
    static float midiNoteToContinuousNote(int midiNote,
                                          int scaleIndex,
                                          bool microtuningEnabled,
                                          int transposeSemitones = 0,
                                          float fineCents = 0.0f) noexcept;

    static float midiNoteToFrequencyHz(int midiNote,
                                       int scaleIndex,
                                       bool microtuningEnabled,
                                       int transposeSemitones = 0,
                                       float fineCents = 0.0f) noexcept;
};
