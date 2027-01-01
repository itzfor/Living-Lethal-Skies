// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>

namespace ps2x::iop::detail
{
    // How much sound to mix as the IOP runs. The total follows the real clock (48 kHz), so slow game frames leave no
    // gaps. But the IOP runs in short bursts, one per game frame, and its sound driver changes pitches and volumes at
    // even steps of IOP time. The sound a burst owes is therefore spread over the IOP cycles of that burst. Mixing it
    // all at the start of the burst put the driver's four steps per frame at one instant (vibrato of the lock alarm).
    class Spu2Pacer
    {
    public:
        // cycles: IOP cycles since the last call; seconds: real time since then. Returns the samples to mix now.
        uint32_t step(uint64_t cycles, double seconds)
        {
            const double wall = std::clamp(seconds, 0.0, kMaxGapSeconds) * kSampleRate; // pauses and loading leave silence
            const double steady = static_cast<double>(cycles) / kCyclesPerSample;
            m_owed += wall;
            m_windowWall += wall;
            m_windowSteady += steady;

            double due = steady * m_rate + m_fraction;
            // Far behind (the IOP hardly ran while real time went on): catch up at once.
            if (m_owed - due > kMaxOwed)
                due = m_owed - kMaxOwed;
            due = std::max(due, 0.0);
            const uint32_t frames = static_cast<uint32_t>(due);
            m_fraction = due - frames;
            m_owed -= frames;
            m_lowest = std::min(m_lowest, m_owed);

            // Once per game frame of IOP time: the rate that would have come out even.
            if (m_windowSteady >= kWindow)
            {
                const double wanted = (m_windowWall + 0.5 * m_lowest) / m_windowSteady;
                m_rate = std::clamp(m_rate + 0.25 * (wanted - m_rate), 0.0, 8.0);
                m_windowWall = 0.0;
                m_windowSteady = 0.0;
                m_lowest = std::numeric_limits<double>::max();
            }
            return frames;
        }

    private:
        static constexpr double kSampleRate = 48000.0;
        static constexpr double kCyclesPerSample = 768.0; // 36.864 MHz / 48 kHz
        static constexpr double kMaxGapSeconds = 0.08;
        static constexpr double kMaxOwed = 2400.0; // 50 ms
        static constexpr double kWindow = 800.0;   // 1/60 s

        double m_owed = 0.0; // samples of real time not mixed yet
        double m_rate = 1.0; // samples per 768 IOP cycles; above 1 when the game runs slower than real time
        double m_fraction = 0.0;
        double m_windowWall = 0.0;
        double m_windowSteady = 0.0;
        double m_lowest = std::numeric_limits<double>::max();
    };
}
