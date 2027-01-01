// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
#pragma once
// The afterburners of other planes (user, 25 Dec 2026: "no afterburner sound or too weak"). The game has none, and its own engine sounds are drowned by the
// player's. Made here from noise and laid over the finished mix: a deep roar that tears and crackles behind the plane, a hiss close by.
// Set by dogfight::sounds (ps2_dogfight.inl) in each step, played by Spu2AudioOutput::submit (ps2_audio_stream.cpp).
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>

struct Ps2xJetSound
{
    static constexpr int kVoices = 3;
    static constexpr float kFull = 16000.0f; // set so that one right behind us has a loudness (rms) of about 6000 in each ear, twice the usual mix of the game
    struct Want
    {
        std::atomic<float> loud{0.0f}, side{0.0f}, pitch{1.0f}, near_{0.0f}; // loud 0..2, side -1..1, near_ 0..1: how much of the hiss the air lets through
    } want[kVoices];
    std::atomic<uint32_t> boom{0}; // counts the crashes of the player's plane: a deep blow that rolls away
    std::atomic<uint32_t> steps{0}; // counts up while the flight goes on: when it stands still (pause, menu, end of flight) all falls silent
    void quiet()
    {
        for (Want &w : want)
            w.loud.store(0.0f, std::memory_order_relaxed);
    }

    // Only from the thread that plays.
    void add(int16_t *out, size_t frames)
    {
        if (const uint32_t now = steps.load(std::memory_order_relaxed); now != m_steps)
            m_steps = now, m_still = 0;
        else if (m_still < 1000000u)
            m_still += static_cast<uint32_t>(frames);
        const bool going = m_still < 12000u; // a quarter of a second
        if (const uint32_t b = boom.load(std::memory_order_relaxed); b != m_booms)
            m_booms = b, m_blow = 1.0f;
        bool any = m_blow > 0.002f;
        for (int k = 0; k < kVoices; ++k)
            any |= m_voice[k].loud > 1e-4f || (going && want[k].loud.load(std::memory_order_relaxed) > 1e-4f);
        if (!any)
            return;
        for (size_t i = 0; i < frames; ++i)
        {
            float left = 0.0f, right = 0.0f;
            for (int k = 0; k < kVoices; ++k)
            {
                Voice &v = m_voice[k];
                const Want &w = want[k];
                constexpr float ease = 1.0f / 1500.0f; // 30 ms
                v.loud += ((going ? w.loud.load(std::memory_order_relaxed) : 0.0f) - v.loud) * ease;
                v.side += (w.side.load(std::memory_order_relaxed) - v.side) * ease;
                v.pitch += (w.pitch.load(std::memory_order_relaxed) - v.pitch) * ease;
                v.near_ += (w.near_.load(std::memory_order_relaxed) - v.near_) * ease;
                if (v.loud < 1e-4f)
                    continue;
                // Deep: noise between about 45 and 380 Hz, higher as it comes, lower as it goes.
                const float n = noise();
                const float top = 0.049f * v.pitch;
                v.low1 += (n - v.low1) * top;
                v.low2 += (v.low1 - v.low2) * top;
                v.deep += (v.low2 - v.deep) * 0.0059f * v.pitch;
                const float roar = (v.low2 - v.deep) * 9.0f;
                // It tears: its strength jumps some 30 times a second, now and then hard.
                v.slow1 += (noise() - v.slow1) * 0.006f;
                v.slow2 += (v.slow1 - v.slow2) * 0.006f;
                float tear = 1.0f + 12.0f * v.slow2 + 90.0f * v.slow2 * v.slow2;
                tear = tear > 2.2f ? 2.2f : tear;
                // Crackle and hiss: 500 to 4000 Hz, only near.
                v.mid += (n - v.mid) * 0.40f * v.pitch;
                v.mid2 += (v.mid - v.mid2) * 0.065f * v.pitch;
                const float hiss = (v.mid - v.mid2) * (0.35f + 0.65f * (tear > 1.0f ? tear * tear : 0.5f)) * 0.55f * v.near_;
                const float s = (roar * (tear > 0.3f ? tear : 0.3f) + hiss) * v.loud * kFull;
                left += s * std::sqrt(0.5f * (1.0f - 0.85f * v.side));
                right += s * std::sqrt(0.5f * (1.0f + 0.85f * v.side));
            }
            if (m_blow > 0.002f)
            {
                m_blow *= 0.999977f; // to a third in 0.9 s
                m_rumble1 += (noise() - m_rumble1) * (0.006f + 0.05f * m_blow * m_blow * m_blow);
                m_rumble2 += (m_rumble1 - m_rumble2) * 0.02f;
                const float s = m_rumble2 * m_blow * 150000.0f;
                left += s, right += s;
            }
            out[i * 2u] = laid(out[i * 2u], left);
            out[i * 2u + 1u] = laid(out[i * 2u + 1u], right);
        }
    }

private:
    struct Voice
    {
        float loud = 0, side = 0, pitch = 1, near_ = 0, low1 = 0, low2 = 0, deep = 0, slow1 = 0, slow2 = 0, mid = 0, mid2 = 0;
    } m_voice[kVoices];
    float m_blow = 0.0f, m_rumble1 = 0.0f, m_rumble2 = 0.0f;
    uint32_t m_booms = 0;
    uint32_t m_seed = 0x2545F491u, m_steps = 0, m_still = 1000000u;
    float noise() // -1..1
    {
        m_seed ^= m_seed << 13, m_seed ^= m_seed >> 17, m_seed ^= m_seed << 5;
        return static_cast<float>(static_cast<int32_t>(m_seed)) * (1.0f / 2147483648.0f);
    }
    static int16_t laid(int16_t was, float more) // rounded off above 24000 instead of cut
    {
        float s = static_cast<float>(was) + more;
        const float size = std::fabs(s);
        if (size > 24000.0f && std::fabs(more) > 0.5f)
            s = std::copysign(24000.0f + 8700.0f * std::tanh((size - 24000.0f) / 8700.0f), s);
        return static_cast<int16_t>(s > 32767.0f ? 32767.0f : s < -32768.0f ? -32768.0f : s);
    }
};
inline Ps2xJetSound &ps2xJetSound()
{
    static Ps2xJetSound s;
    return s;
}
