#include "Microtuning.h"
#include <cmath>

namespace
{
// Helper: compute octave-repeating 12-note scale in cents relative to C (root = MIDI 60 = C4)
float evalOctave12Cents(int midiNote, const std::array<float, 12>& centsTable, float octaveCents = 1200.0f) noexcept
{
    const int rel = midiNote - 60;
    const int oct = (rel >= 0) ? (rel / 12) : ((rel - 11) / 12);
    const int deg = ((rel % 12) + 12) % 12;
    return 60.0f + ((float) oct * octaveCents + centsTable[(size_t) deg]) * 0.01f;
}

// Helper: non-octave or N-step equal/custom division repeating every periodNotes steps over periodCents
float evalPeriodicCents(int midiNote, const float* centsTable, int periodNotes, float periodCents) noexcept
{
    const int rel = midiNote - 60;
    const int period = (rel >= 0) ? (rel / periodNotes) : ((rel - (periodNotes - 1)) / periodNotes);
    const int deg = ((rel % periodNotes) + periodNotes) % periodNotes;
    return 60.0f + ((float) period * periodCents + centsTable[deg]) * 0.01f;
}
} // namespace

juce::StringArray Microtuning::getScaleNames()
{
    return {
        "Default Scale",
        "Albert",
        "Barock and Roll",
        "Bohlen Pierce",
        "Crypto Bach",
        "Eastern Frets",
        "Eastern Keys",
        "Equal 19",
        "Equal Beats",
        "Gamut",
        "Impressionism 1",
        "Impressionism 2",
        "Inverted Octaves",
        "Mostly Harmless",
        "No Flats 1",
        "No Flats 2",
        "Octave Toggle",
        "Just Intonation",
        "Slendro",
        "Pelog"
    };
}

float Microtuning::midiNoteToContinuousNote(int midiNote,
                                            int scaleIndex,
                                            bool microtuningEnabled,
                                            int transposeSemitones,
                                            float fineCents) noexcept
{
    const float transposeAndFine = (float) transposeSemitones + fineCents * 0.01f;

    if (! microtuningEnabled)
        return (float) midiNote + transposeAndFine;

    const auto scale = static_cast<Scale>(juce::jlimit(0, numScales - 1, scaleIndex));
    float mappedNote = (float) midiNote;

    switch (scale)
    {
        case Scale::defaultScale:
            mappedNote = (float) midiNote;
            break;

        case Scale::albert:
        {
            // Expressive asymmetric meantone/harmonic temperament inspired by Albert
            static constexpr std::array<float, 12> t {
                0.0f, 88.0f, 196.0f, 304.0f, 386.0f, 498.0f,
                590.0f, 702.0f, 792.0f, 884.0f, 1004.0f, 1088.0f
            };
            mappedNote = evalOctave12Cents(midiNote, t);
            break;
        }

        case Scale::barockAndRoll:
        {
            // Kirnberger / Baroque well-temperament with extra harmonic bite on sharp keys
            static constexpr std::array<float, 12> t {
                0.0f, 90.2f, 193.2f, 294.1f, 386.3f, 498.0f,
                590.2f, 696.6f, 792.2f, 889.7f, 996.1f, 1088.3f
            };
            mappedNote = evalOctave12Cents(midiNote, t);
            break;
        }

        case Scale::bohlenPierce:
        {
            // Bohlen-Pierce 13-step tritave (3:1 = 1901.955 cents) — alien, hypnotic arp melodies!
            static constexpr std::array<float, 13> t {
                0.0f, 146.3f, 292.6f, 438.9f, 585.2f, 731.5f, 877.8f,
                1024.1f, 1170.4f, 1316.7f, 1463.0f, 1609.3f, 1755.6f
            };
            mappedNote = evalPeriodicCents(midiNote, t.data(), 13, 1901.955f);
            break;
        }

        case Scale::cryptoBach:
        {
            // Permuted baroque pitch mapping: turns straight arps into twisted Bach-like motifs!
            static constexpr std::array<float, 12> t {
                0.0f, 702.0f, 204.0f, 906.0f, 386.0f, 1088.0f,
                590.0f, 118.0f, 814.0f, 316.0f, 1018.0f, 498.0f
            };
            mappedNote = evalOctave12Cents(midiNote, t);
            break;
        }

        case Scale::easternFrets:
        {
            // Middle Eastern Maqam Hijaz / Rast quarter-tone fretting
            static constexpr std::array<float, 12> t {
                0.0f, 112.0f, 204.0f, 355.0f, 386.0f, 498.0f,
                610.0f, 702.0f, 814.0f, 852.0f, 1018.0f, 1088.0f
            };
            mappedNote = evalOctave12Cents(midiNote, t);
            break;
        }

        case Scale::easternKeys:
        {
            // Turkish/Arabic Bayati + Hijaz Kar microtonal keyboard mapping
            static constexpr std::array<float, 12> t {
                0.0f, 150.0f, 200.0f, 350.0f, 400.0f, 500.0f,
                650.0f, 700.0f, 850.0f, 900.0f, 1050.0f, 1100.0f
            };
            mappedNote = evalOctave12Cents(midiNote, t);
            break;
        }

        case Scale::equal19:
        {
            // 19-EDO microtonal tuning (63.158 cents per step)
            const int rel = midiNote - 60;
            mappedNote = 60.0f + (float) rel * (1200.0f / 19.0f) * 0.01f;
            break;
        }

        case Scale::equalBeats:
        {
            // Subtle stretched/beating intervals (classic "Equal Beats" analog richness)
            static constexpr std::array<float, 12> t {
                0.0f, 104.0f, 202.0f, 296.0f, 405.0f, 497.0f,
                603.0f, 704.0f, 795.0f, 903.0f, 998.0f, 1106.0f
            };
            mappedNote = evalOctave12Cents(midiNote, t, 1204.0f);
            break;
        }

        case Scale::gamut:
        {
            // Pythagorean / Guidonian Gamut (pure 3:2 fifths stack)
            static constexpr std::array<float, 12> t {
                0.0f, 90.22f, 203.91f, 294.13f, 407.82f, 498.04f,
                611.73f, 701.96f, 792.18f, 905.87f, 996.09f, 1109.78f
            };
            mappedNote = evalOctave12Cents(midiNote, t);
            break;
        }

        case Scale::impressionism1:
        {
            // Debussy-inspired shimmering whole-tone / pentatonic microtonal drift
            static constexpr std::array<float, 12> t {
                0.0f, 182.0f, 204.0f, 386.0f, 412.0f, 590.0f,
                616.0f, 798.0f, 814.0f, 996.0f, 1018.0f, 1162.0f
            };
            mappedNote = evalOctave12Cents(midiNote, t);
            break;
        }

        case Scale::impressionism2:
        {
            // Lydian-augmented quartal dream harmony
            static constexpr std::array<float, 12> t {
                0.0f, 204.0f, 218.0f, 386.0f, 408.0f, 590.0f,
                604.0f, 702.0f, 814.0f, 906.0f, 1088.0f, 1110.0f
            };
            mappedNote = evalOctave12Cents(midiNote, t);
            break;
        }

        case Scale::invertedOctaves:
        {
            // Iconic "Inverted Octaves": pitch descends within each octave while octaves climb!
            static constexpr std::array<float, 12> t {
                0.0f, -100.0f, -200.0f, -300.0f, -400.0f, -500.0f,
                -600.0f, -700.0f, -800.0f, -900.0f, -1000.0f, -1100.0f
            };
            mappedNote = evalOctave12Cents(midiNote, t, 1200.0f);
            break;
        }

        case Scale::mostlyHarmless:
        {
            // Quirky asymmetric microtonal fifths & thirds — consonant yet uncanny!
            static constexpr std::array<float, 12> t {
                0.0f, 78.0f, 198.0f, 326.0f, 392.0f, 514.0f,
                578.0f, 706.0f, 824.0f, 892.0f, 1022.0f, 1094.0f
            };
            mappedNote = evalOctave12Cents(midiNote, t);
            break;
        }

        case Scale::noFlats1:
        {
            // All 12 keys quantized onto bright C Major / Lydian diatonic intervals (never a clash!)
            static constexpr std::array<float, 12> t {
                0.0f, 200.0f, 200.0f, 400.0f, 400.0f, 500.0f,
                700.0f, 700.0f, 900.0f, 900.0f, 1100.0f, 1100.0f
            };
            mappedNote = evalOctave12Cents(midiNote, t);
            break;
        }

        case Scale::noFlats2:
        {
            // Modal Minor / Dorian pentatonic remap across all 12 keys — instant tribal arp hooks!
            static constexpr std::array<float, 12> t {
                0.0f, 0.0f, 200.0f, 300.0f, 300.0f, 500.0f,
                500.0f, 700.0f, 700.0f, 900.0f, 1000.0f, 1000.0f
            };
            mappedNote = evalOctave12Cents(midiNote, t);
            break;
        }

        case Scale::octaveToggle:
        {
            // Iconic "Octave Toggle": odd degrees leap +1 octave, creating wild jumping arpeggios!
            static constexpr std::array<float, 12> t {
                0.0f, 1300.0f, 200.0f, 1500.0f, 400.0f, 1700.0f,
                600.0f, 1900.0f, 800.0f, 2100.0f, 1000.0f, 2300.0f
            };
            mappedNote = evalOctave12Cents(midiNote, t, 1200.0f);
            break;
        }

        case Scale::justIntonation:
        {
            // Pure 5-limit Just Intonation
            static constexpr std::array<float, 12> t {
                0.0f, 111.73f, 203.91f, 315.64f, 386.31f, 498.04f,
                590.22f, 701.96f, 813.69f, 884.36f, 996.09f, 1088.27f
            };
            mappedNote = evalOctave12Cents(midiNote, t);
            break;
        }

        case Scale::slendro:
        {
            // Indonesian Gamelan 5-tone Slendro (hypnotic metallic tribal intervals)
            static constexpr std::array<float, 5> t {
                0.0f, 240.0f, 486.0f, 728.0f, 968.0f
            };
            mappedNote = evalPeriodicCents(midiNote, t.data(), 5, 1212.0f);
            break;
        }

        case Scale::pelog:
        {
            // Indonesian Gamelan 7-tone Pelog
            static constexpr std::array<float, 7> t {
                0.0f, 122.0f, 274.0f, 538.0f, 682.0f, 818.0f, 964.0f
            };
            mappedNote = evalPeriodicCents(midiNote, t.data(), 7, 1206.0f);
            break;
        }

        case Scale::count:
        default:
            mappedNote = (float) midiNote;
            break;
    }

    return juce::jlimit(0.0f, 136.0f, mappedNote + transposeAndFine);
}

float Microtuning::midiNoteToFrequencyHz(int midiNote,
                                         int scaleIndex,
                                         bool microtuningEnabled,
                                         int transposeSemitones,
                                         float fineCents) noexcept
{
    const float continuousNote = midiNoteToContinuousNote(
        midiNote, scaleIndex, microtuningEnabled, transposeSemitones, fineCents);
    return 440.0f * std::pow(2.0f, (continuousNote - 69.0f) / 12.0f);
}
