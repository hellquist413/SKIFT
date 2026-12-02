#pragma once

#include <JuceHeader.h>
#include <array>

// Shared by the processor's source files (parameters, presets and the sequencers).
namespace ArpDivisions
{
// ARP / SEQ step lengths in quarter notes, in ARP_DIVISION choice order (append-only: indices 0..19 stay
// fixed so all saved patches keep their division; multi-bar & remaining standard divisions follow at 20..27)
struct ArpDivision { const char* name; double ppq; };
inline constexpr std::array<ArpDivision, 28> arpDivisions {{
    { "1/4", 1.0 }, { "1/8 D", 0.75 }, { "1/8", 0.5 }, { "1/16 D", 0.375 }, { "1/8 T", 1.0 / 3.0 },
    { "1/16", 0.25 }, { "1/16 T", 1.0 / 6.0 }, { "1/32", 0.125 },
    { "1/1", 4.0 }, { "1/2", 2.0 }, { "1/2 D", 3.0 }, { "1/2 T", 4.0 / 3.0 }, { "1/4 D", 1.5 }, { "1/4 T", 2.0 / 3.0 },
    { "1/32 D", 0.1875 }, { "1/32 T", 1.0 / 12.0 }, { "1/64", 0.0625 }, { "1/64 T", 1.0 / 24.0 },
    { "5/8", 2.5 }, { "7/8", 3.5 },
    { "8/1", 32.0 }, { "4/1", 16.0 }, { "3/1", 12.0 }, { "2/1", 8.0 }, { "2/1 D", 12.0 },
    { "1/1 D", 6.0 }, { "1/1 T", 8.0 / 3.0 }, { "3/4", 3.0 }
}};
inline double arpDivisionPpq(float choice) noexcept
{
    return arpDivisions[(size_t) juce::jlimit(0, (int) arpDivisions.size() - 1, (int) choice)].ppq;
}
} // namespace ArpDivisions

using ArpDivisions::arpDivisions;
using ArpDivisions::arpDivisionPpq;
