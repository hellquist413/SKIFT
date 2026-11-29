#pragma once

#include <JuceHeader.h>
#include <array>
#include <cmath>

// Bar meters for the sequencers (FX-SEQ and ARP / SEQ). With a meter set and SYNC on, the pattern
// restarts on every bar line: a bar shorter than the pattern cuts it, a longer one lets it loop on
// until the next bar line. "Off" keeps the pattern running on its own length (the earlier behaviour).
namespace BarMeter
{
constexpr int off = 0;
constexpr int host = 1;

struct Meter { const char* name; int numerator; int denominator; };

// Choice order is append-only (it is stored in GLITCH_METER / ARP_METER)
inline constexpr std::array<Meter, 17> meters {{
    { "Off", 0, 0 }, { "Host", 0, 0 },
    { "2/4", 2, 4 }, { "3/4", 3, 4 }, { "4/4", 4, 4 }, { "5/4", 5, 4 }, { "6/4", 6, 4 }, { "7/4", 7, 4 },
    { "5/8", 5, 8 }, { "6/8", 6, 8 }, { "7/8", 7, 8 }, { "9/8", 9, 8 }, { "11/8", 11, 8 }, { "12/8", 12, 8 },
    { "13/8", 13, 8 }, { "7/16", 7, 16 }, { "15/16", 15, 16 }
}};

inline juce::StringArray getNames()
{
    juce::StringArray names;
    for (const auto& meter : meters)
        names.add(meter.name);
    return names;
}

// Numerator and denominator of a choice; "Host" takes the host's time signature
inline void resolve(int choice, int hostNumerator, int hostDenominator, int& numerator, int& denominator) noexcept
{
    const auto& meter = meters[(size_t) juce::jlimit(0, (int) meters.size() - 1, choice)];
    numerator = choice == host ? juce::jlimit(1, 64, hostNumerator) : meter.numerator;
    denominator = choice == host ? juce::jlimit(1, 64, hostDenominator) : meter.denominator;
}

// Bar length in quarter notes, 0 for "Off"
inline double barQuarters(int choice, int hostNumerator, int hostDenominator) noexcept
{
    int numerator = 0, denominator = 0;
    resolve(choice, hostNumerator, hostDenominator, numerator, denominator);
    return denominator > 0 ? (double) numerator * 4.0 / (double) denominator : 0.0;
}

// Length of one counted beat in quarter notes: compound eighth meters (6/8, 9/8, 12/8) count dotted quarters
inline double beatQuarters(int choice, int hostNumerator, int hostDenominator) noexcept
{
    int numerator = 0, denominator = 0;
    resolve(choice, hostNumerator, hostDenominator, numerator, denominator);
    if (denominator <= 0)
        return 1.0;
    if (denominator == 8 && numerator > 3 && numerator % 3 == 0)
        return 1.5;
    return 4.0 / (double) denominator;
}

// Steps until the pattern restarts: the first step at or after the bar line
inline int stepsPerBar(double barLengthQuarters, double stepQuarters) noexcept
{
    if (barLengthQuarters <= 0.0 || stepQuarters <= 0.0)
        return 0;
    return juce::jmax(1, (int) std::ceil(barLengthQuarters / stepQuarters - 1.0e-6));
}

// True when a step boundary falls on a multiple of `unitQuarters` (a beat or bar line)
inline bool isOnGrid(int step, double stepQuarters, double unitQuarters) noexcept
{
    if (unitQuarters <= 0.0)
        return false;
    const double units = (double) step * stepQuarters / unitQuarters;
    return std::abs(units - std::round(units)) < 1.0e-4;
}
} // namespace BarMeter
