#pragma once

#include <atomic>

// Shared pace of every animation in the plugin's windows. Normally each animation timer redraws
// at its own full rate. ECO is the user's switch (shared by every open synth window, since they
// all paint on the host's one message thread): the scopes pause and everything else that moves
// is redrawn at ecoFps instead.
namespace UiFrameRate
{
inline std::atomic<bool> eco { false };
constexpr int ecoFps = 20;

inline int framesPerSecond(int timerHz) noexcept
{
    return eco.load(std::memory_order_relaxed) && ecoFps < timerHz ? ecoFps : timerHz;
}

// Call once per timer tick with an accumulator the caller owns and the timer's own rate;
// true when this tick should redraw.
inline bool tick(int& accumulator, int timerHz = 30) noexcept
{
    accumulator += framesPerSecond(timerHz);
    if (accumulator >= timerHz)
    {
        accumulator -= timerHz;
        return true;
    }
    return false;
}
}
