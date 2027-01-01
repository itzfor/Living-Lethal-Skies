// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
// The end of the player's own plane (user, 25 Dec 2026: "the player crash effect is too outdated"). Arcade mode, arcCrash. Included by ps2_arcade_flight.inl after ps2_dogfight.inl.
// The game: one flat fireball, the camera stops dead, the parts only smoke, and after a second it fades out. Here the end is held for some seconds more (its own
// counter at gp - 0x5DA8 stands still meanwhile): water or earth is thrown up, the wreck goes on along its way and blows up again, what is left burns on the
// spot, and the camera shakes and draws back. The puffs are drawn as those behind the parts (dogfight::hookString), all from numbers that depend on the
// time alone, so nothing flickers.
namespace crash
{
    using dogfight::gp;
    constexpr uint32_t aSince = gp - 0x5DA8u, aAngles = 0x003D0720u, aView = gp - 0x5D7Cu /* 0, 1 behind the plane, 2 cockpit, 3 nose */, aGlance = 0x002E3300u /* turns the look: right stick, looking back */, aWhite = 0x0048B5A0u /* colour of that white */, fnEnd = 0x0017FF50u, fnMyBoom = 0x00124298u, fnParts2 = 0x001685A8u, fnParts3 = 0x00168B40u;
    constexpr int kHeld = 115; // steps; then the game counts to 61 and fades out
    constexpr float kPitch = -1.0f; // which way the first angle turns the look down
    constexpr size_t kPuffsMax = 720;
    struct Seed
    {
        V3 at{}, speed{};          // from where, metres a second
        float from = 0, lasts = 1; // seconds
        float size = 1, grows = 1, cover = 1, drag = 0, falls = 0;
        uint32_t kind = 3;         // 3 fire and smoke, 4 water, 5 earth and dust
        float heat = 0;
        uint32_t n = 0;
    };
    struct State
    {
        int t = -1;               // steps since, -1 = flying
        V3 at{}, way{}, eye{}, look{}, angles{};
        float speed = 0, ground = 0; // metres a second; height of the surface (up)
        bool low = false, sea = false, hit = false;
        uint32_t slot = dogfight::kSlots;
        std::vector<Seed> seeds;
    } s;
    PS2Runtime::RecompiledFunction s_origEnd = nullptr, s_origMyBoom = nullptr;
    bool s_hitSomething = false;

    bool on() { return arcadeOn() && ps2xGraphics().arcade.crash && g_ps2xPuffs.load(std::memory_order_relaxed); }
    float surface(uint8_t *rdram, const V3 &p)
    {
        float x = 0, y = 0;
        return onMap(rdram, p, x, y) ? landAt(x, y) : 0.0f;
    }
    float r(uint32_t n) { return dogfight::chance(n * 7919u + 13u); }

    // Something thrown up at one place. strength 1 = where the plane struck.
    void burst(const V3 &at, float from, float strength, uint32_t n0, int column, int ring)
    {
        const uint32_t kind = s.sea ? 4u : 5u;
        for (int k = 0; k < column; ++k)
        {
            Seed q;
            const uint32_t n = n0 + static_cast<uint32_t>(k) * 11u;
            const float round = r(n) * 6.2832f, out = r(n + 1u), tall = 1.0f - 0.75f * out;
            q.at = add(at, add(scale(s.way, (r(n + 2u) - 0.3f) * 16.0f * strength), {std::cos(round) * 5.0f * out, 0.0f, std::sin(round) * 5.0f * out}));
            q.speed = add({std::cos(round) * (3.0f + 15.0f * out), -(s.sea ? 38.0f : 34.0f) * tall * (0.55f + 0.45f * r(n + 3u)) * std::sqrt(strength), std::sin(round) * (3.0f + 15.0f * out)}, scale(s.way, s.speed * 0.045f * r(n + 4u)));
            q.from = from + 0.22f * r(n + 5u);
            q.falls = s.sea ? 11.0f : 7.0f, q.drag = s.sea ? 0.25f : 0.5f;
            q.lasts = (s.sea ? 2.6f : 3.6f) + 1.2f * r(n + 6u);
            q.size = (2.2f + 1.8f * r(n + 7u)) * strength, q.grows = s.sea ? 3.6f : 4.2f, q.cover = 0.8f;
            q.kind = kind, q.n = n;
            s.seeds.push_back(q);
        }
        for (int k = 0; k < ring; ++k)
        {
            Seed q;
            const uint32_t n = n0 + 5000u + static_cast<uint32_t>(k) * 11u;
            const float round = (static_cast<float>(k) + r(n)) / static_cast<float>(ring) * 6.2832f, fast = 16.0f + 24.0f * r(n + 1u);
            q.at = add(at, {std::cos(round) * 4.0f, -1.0f, std::sin(round) * 4.0f});
            q.speed = add({std::cos(round) * fast, -1.5f - 2.5f * r(n + 2u), std::sin(round) * fast}, scale(s.way, s.speed * 0.06f));
            q.from = from + 0.08f * r(n + 3u);
            q.drag = 1.3f, q.lasts = 3.2f + 1.6f * r(n + 4u);
            q.size = (3.6f + 2.6f * r(n + 5u)) * strength, q.grows = 4.0f, q.cover = s.sea ? 0.5f : 0.75f;
            q.kind = kind, q.n = n;
            s.seeds.push_back(q);
        }
    }
    // The fuel goes up at once: a ball that is thrown on along the way, rises and turns to smoke. The game's own film of it is one flat picture, cut off by the ground.
    void ball(const V3 &at, float from, float size, uint32_t n0, int count)
    {
        for (int k = 0; k < count; ++k)
        {
            Seed q;
            const uint32_t n = n0 + static_cast<uint32_t>(k) * 11u;
            const float round = r(n) * 6.2832f, up = r(n + 1u), flat = std::sqrt(1.0f - up * up), fast = size * (0.9f + 1.5f * r(n + 2u));
            const V3 out{std::cos(round) * flat, -up, std::sin(round) * flat};
            q.at = add(at, scale(out, size * 0.35f * r(n + 3u)));
            q.at.y -= size * 0.25f;
            q.speed = add(scale(out, fast), scale(s.way, s.speed * 0.12f * r(n + 4u)));
            q.from = from + 0.10f * r(n + 5u);
            q.drag = 1.7f, q.falls = -2.2f;
            q.lasts = 3.6f + 1.8f * r(n + 6u);
            q.size = size * (0.40f + 0.25f * r(n + 7u)), q.grows = 2.8f, q.cover = 0.85f, q.heat = 1.95f;
            q.n = n;
            s.seeds.push_back(q);
        }
    }
    // A burning lump that flies out, falls and draws its fire and smoke behind it.
    void lump(uint8_t *rdram, const V3 &at, const V3 &speed, float from, float seconds, float size, uint32_t n0, int count)
    {
        for (int k = 0; k < count; ++k)
        {
            Seed q;
            const uint32_t n = n0 + static_cast<uint32_t>(k) * 11u;
            const float t = seconds * (static_cast<float>(k) + 0.6f * r(n)) / static_cast<float>(count), way = (1.0f - std::exp(-0.45f * t)) / 0.45f;
            q.at = add(at, scale(speed, way));
            q.at.y += 4.9f * t * t;
            if (-q.at.y < surface(rdram, q.at))
                break;
            q.speed = add(scale(speed, 0.10f), {2.0f * (r(n + 1u) - 0.5f), -1.0f - 1.5f * r(n + 2u), 2.0f * (r(n + 3u) - 0.5f)});
            q.from = from + t, q.drag = 1.0f;
            q.lasts = 1.5f + 0.9f * r(n + 4u), q.size = size * (0.8f + 0.4f * r(n + 5u)), q.grows = 2.4f, q.cover = 0.7f, q.heat = 1.7f;
            q.n = n;
            s.seeds.push_back(q);
        }
    }
    void light(uint8_t *rdram, const V3 &p, float size) // on the ground around
    {
        Boom b;
        if (!onMap(rdram, p, b.x, b.y))
            return;
        b.up = std::max(-p.y - landAt(b.x, b.y), 0.0f) / 512.0f, b.size = size, b.age = 0;
        *std::max_element(std::begin(s_booms), std::end(s_booms), [](const Boom &l, const Boom &m) { return l.age < m.age; }) = b;
    }
    // Fuel that burns on the spot: a puff every so often, that rises and turns to smoke.
    void fire(const V3 &at, float from, float size, uint32_t n0, int count)
    {
        for (int k = 0; k < count; ++k)
        {
            Seed q;
            const uint32_t n = n0 + static_cast<uint32_t>(k) * 11u;
            const float round = r(n) * 6.2832f, out = r(n + 1u) * size * 1.4f;
            q.at = add(at, {std::cos(round) * out, -size * 0.4f, std::sin(round) * out});
            q.speed = {1.5f * (r(n + 2u) - 0.2f), -5.0f - 4.0f * r(n + 3u), 1.5f * (r(n + 4u) - 0.5f)};
            q.from = from + 4.4f * static_cast<float>(k) / static_cast<float>(count);
            q.lasts = 2.4f + 0.8f * r(n + 5u), q.size = size * (0.8f + 0.5f * r(n + 6u)), q.grows = 2.4f, q.cover = 0.85f, q.heat = 1.9f;
            q.n = n;
            s.seeds.push_back(q);
        }
    }

    // The place among the wrecks where the parts of a plane that has just broken up there are kept.
    uint32_t slotAt(uint8_t *rdram, const V3 &at)
    {
        uint32_t slot = dogfight::kSlots;
        float best = 200.0f;
        for (uint32_t k = 0; k < dogfight::kSlots; ++k)
            if (ls_dev::rd32(rdram, dogfight::aPartCount + k * 4u) != 0u && ls_dev::rd32(rdram, dogfight::aPartAge + k * 4u) < 8u)
                for (uint32_t n = 0; n < dogfight::kParts; ++n)
                    if (const uint32_t o = ls_dev::rd32(rdram, dogfight::aPartObject + k * 64u + n * 4u); dogfight::inRam(o))
                        if (const float far = len(add(rdV(rdram, o + 0x60u), scale(at, -1.0f))); far < best)
                            best = far, slot = k;
        return slot;
    }

    // The camera of the next picture. Set by step(), given to the game by camera() once the list of the last picture is off: until then the game still
    // reads the camera out of its memory for that picture, and one with the land from here and the rest from there would be seen.
    V3 s_camPos, s_camAngles;
    bool s_camNew = false, s_noGlance = false;
    void camera(uint8_t *rdram) // from hookSetDisplayList
    {
        if (!std::exchange(s_camNew, false) || ls_dev::rd32(rdram, aSince) == 0u)
            return;
        if (std::exchange(s_noGlance, false))
            for (uint32_t k = 0; k < 9u; ++k)
                wrF(rdram, aGlance + k / 3u * 16u + k % 3u * 4u, k % 4u == 0u ? 1.0f : 0.0f);
        wrV(rdram, aCamPos, s_camPos);
        wrV(rdram, aAngles, s_camAngles);
    }

    bool running() { return s.t >= 0; }

    void begin(uint8_t *rdram)
    {
        const uint32_t me = ls_dev::rd32(rdram, aHumanId);
        const auto &last = s_lastFlight;
        s = State{};
        s.t = 0;
        s.at = rdV(rdram, dogfight::object(rdram, me) + 0x20u);
        s.speed = clampf(len(last), 0.0f, 700.0f);
        s.way = {last.x, 0.0f, last.z};
        s.way = len(s.way) > 5.0f ? scale(s.way, 1.0f / len(s.way)) : V3{0.0f, 0.0f, 0.0f};
        s.speed *= std::hypot(last.x, last.z) / std::max(len(last), 1.0f);
        s.eye = rdV(rdram, aCamPos), s.look = rdV(rdram, 0x3D5B40u), s.angles = rdV(rdram, aAngles);
        s.ground = surface(rdram, s.at);
        s.slot = slotAt(rdram, s.at);
        s.at.y = std::min(s.at.y, -s.ground); // a fast dive ends well below the surface: the camera looks at what is above it
        // From the cockpit or the nose, looking aside or back, or at a target: the camera changes to one behind the wreck, or it would burn round the eye or out of sight.
        const V3 to = add(s.at, scale(s.eye, -1.0f));
        bool glance = false;
        for (uint32_t k = 0; k < 9u; ++k)
            glance = glance || std::fabs(rdF(rdram, aGlance + k / 3u * 16u + k % 3u * 4u) - (k % 4u == 0u ? 1.0f : 0.0f)) > 0.05f;
        const float far = len(to);
        const uint32_t view = ls_dev::rd32(rdram, aView);
        const bool cut = view >= 2u || glance || far < 8.0f || far > 120.0f || dot(to, s.look) < 0.8f * far;
        if (static const bool log = std::getenv("PS2X_CRASH_LOG") != nullptr; log)
            std::fprintf(stderr, "[crash] glance %d, %.1f m from the eye, look*to %.2f, eye %.0f %.0f %.0f, look %.2f %.2f %.2f\n", glance, far, dot(to, s.look) / std::max(far, 0.1f), s.eye.x, s.eye.y, s.eye.z, s.look.x, s.look.y, s.look.z);
        if (cut)
        {
            V3 ahead = s.way;
            if (len(ahead) < 0.5f)
                ahead = {s.look.x, 0.0f, s.look.z}, ahead = len(ahead) > 0.1f ? scale(ahead, 1.0f / len(ahead)) : V3{0.0f, 0.0f, 1.0f};
            s.eye = add(add(s.at, scale(ahead, -26.0f)), {0.0f, -7.0f, 0.0f});
            s.look = ahead;
            s.angles = {0.0f, std::atan2(ahead.x, ahead.z), 0.0f};
            s_noGlance = true;
        }
        s.hit = std::exchange(s_hitSomething, false);
        s.low = -s.at.y - s.ground < 30.0f;
        s.sea = s.low && s.ground < 0.8f && g_ps2xWater.load(std::memory_order_relaxed) != 0;
        if (s.low)
        {
            const V3 at{s.at.x, -s.ground, s.at.z};
            const auto on = [&](float metres) { V3 p = add(at, scale(s.way, metres)); p.y = -surface(rdram, p); return p; };
            burst(at, 0.0f, 1.0f, 100u, 120, 70);
            burst(on(38.0f), 0.16f, 0.6f, 20000u, 34, 16);
            burst(on(85.0f), 0.42f, 0.45f, 40000u, 24, 10);
            ball(at, 0.0f, 16.0f, 90000u, 80);
            ball(on(44.0f), 0.22f, 10.0f, 91000u, 26);
            ball(on(92.0f), 0.52f, 8.0f, 92000u, 20);
            light(rdram, add(at, {0.0f, -12.0f, 0.0f}), 0.6f);
            fire(on(-7.0f), 0.3f, 5.0f, 60000u, 70);
            fire(on(46.0f), 0.7f, 5.0f, 70000u, 34);
            fire(on(94.0f), 1.0f, 4.0f, 80000u, 26);
        }
        else if (s.hit) // a building, a rock face
        {
            s.sea = false;
            burst(s.at, 0.0f, 1.0f, 100u, 90, 60);
            ball(s.at, 0.0f, 12.0f, 90000u, 80);
            light(rdram, s.at, 0.6f);
            fire(s.at, 0.1f, 4.5f, 60000u, 80);
        }
        else // shot down high up
        {
            ball(s.at, 0.0f, 14.0f, 90000u, 80);
            ball(add(s.at, scale(s.way, 24.0f)), 0.30f, 9.0f, 91000u, 30);
            light(rdram, s.at, 0.6f);
            lump(rdram, s.at, add(scale(s.way, 30.0f), {4.0f, 2.0f, -3.0f}), 0.1f, 4.2f, 6.0f, 110000u, 90); // what is left of the hull
        }
        for (uint32_t k = 0; k < 6u; ++k)
        {
            const float round = (static_cast<float>(k) + r(k * 31u + 5u)) / 6.0f * 6.2832f, fast = 12.0f + 14.0f * r(k * 31u + 6u);
            lump(rdram, add(s.low ? V3{s.at.x, -s.ground, s.at.z} : s.at, {0.0f, s.low ? -4.0f : 0.0f, 0.0f}), add(scale(s.way, 14.0f), {std::cos(round) * fast, s.low ? -20.0f - 12.0f * r(k * 31u + 7u) : -14.0f + 20.0f * r(k * 31u + 7u), std::sin(round) * fast}), 0.05f, 2.6f, 1.6f, 120000u + k * 1000u, 20);
        }
        ps2xJetSound().boom.fetch_add(1u, std::memory_order_relaxed);
        std::fprintf(stderr, "[crash] view %u%s, at %.0f %.0f %.0f, ground %.1f, %.0f m/s, %s%s, parts in %u, puffs %zu\n", view, cut ? " cut" : "", s.at.x, s.at.y, s.at.z, s.ground, s.speed, s.low ? s.sea ? "sea" : "land" : "in the air", s.hit ? ", struck" : ", shot down", s.slot, s.seeds.size());
    }

    void step(uint8_t *rdram)
    {
        ++s.t;
        if (s.low && s.speed > 60.0f && s.t == 14)
            light(rdram, add({s.at.x, -s.ground - 8.0f, s.at.z}, scale(s.way, 44.0f)), 0.5f);
        if (s.low && s.speed > 60.0f && s.t == 32)
            light(rdram, add({s.at.x, -s.ground - 8.0f, s.at.z}, scale(s.way, 92.0f)), 0.4f);
        if (s.t < kHeld)
            ls_dev::wr32(rdram, aSince, std::min(ls_dev::rd32(rdram, aSince), 5u)); // from 21 on it lays white over the picture
        // The camera: back along its own look and up, with a shake that dies away.
        const float t = static_cast<float>(s.t), far = 1.0f - std::exp(-t / 55.0f), shake = std::exp(-t / 22.0f);
        V3 to = add(s.eye, add(scale(s.look, -55.0f * far), {0.0f, -16.0f * far, 0.0f}));
        to.y = std::min(to.y, -surface(rdram, to) - 5.0f);
        const auto wave = [&](float a, float b) { return std::sin(t * a + b) * 0.6f + std::sin(t * a * 1.7f + b * 2.3f) * 0.4f; };
        s_camPos = add(to, scale({wave(0.9f, 0.3f), wave(1.1f, 1.9f), wave(0.8f, 4.1f)}, 0.8f * shake));
        // It turns its look to the wreck: only up or down, for that lies ahead.
        V3 turned = s.angles;
        {
            const float fallen = 3.5f * (t / 60.0f) * (t / 60.0f); // high up it follows what falls
            const V3 aim = add(add(s.at, scale(s.way, 18.0f)), {0.0f, s.low || s.hit ? -14.0f : std::min(fallen, 60.0f), 0.0f}), d = add(aim, scale(to, -1.0f));
            const float want = std::atan2(d.y, std::hypot(d.x, d.z)), is = std::asin(clampf(s.look.y, -1.0f, 1.0f)), u = clampf(t / 26.0f, 0.0f, 1.0f);
            turned.x += kPitch * clampf(want - is, -0.7f, 0.7f) * u * u * (3.0f - 2.0f * u);
        }
        if (static const bool log = std::getenv("PS2X_CRASH_LOG") != nullptr; log && s.t % 15 == 1)
            std::fprintf(stderr, "[crash] step %d look %.3f %.3f %.3f angles %.3f %.3f %.3f\n", s.t, rdF(rdram, 0x3D5B40u), rdF(rdram, 0x3D5B44u), rdF(rdram, 0x3D5B48u), turned.x, turned.y, turned.z);
        s_camAngles = add(turned, scale({wave(1.0f, 0.7f), wave(0.85f, 2.6f), wave(1.2f, 5.0f)}, 0.016f * shake));
        s_camNew = true;
    }

    // Our end goes into the dark, not into white: the colour is only taken away while ours runs.
    void white(uint8_t *rdram, bool away)
    {
        static std::array<uint32_t, 3> was{};
        static bool gone = false;
        if (away == gone)
            return;
        gone = away;
        for (uint32_t k = 0; k < 3u; ++k)
            if (away)
                was[k] = ls_dev::rd32(rdram, aWhite + k * 4u), ls_dev::wr32(rdram, aWhite + k * 4u, 0u);
            else
                ls_dev::wr32(rdram, aWhite + k * 4u, was[k]);
    }

    void hookMyBoom(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        const uint32_t ra = GPR_U32(ctx, 31);
        if (ctx->pc == fnMyBoom && (ra == 0x0017A588u || ra == 0x00179F90u) && on())
        {
            s_hitSomething = true;
            const uint32_t me = ls_dev::rd32(rdram, aHumanId);
            if (ls_dev::rd32(rdram, aView) >= 2u && me < dogfight::kPlanes) // the game breaks the plane up only when it is seen from outside
            {
                const float was = ctx->f[12];
                ctx->f[12] = 0.0f;
                dogfight::call(rdram, ctx, rt, fnParts3, {dogfight::object(rdram, me), me, ra == 0x00179F90u ? 1u : 0u});
                ctx->f[12] = was;
            }
            if (slotAt(rdram, rdV(rdram, GPR_U32(ctx, 4))) < dogfight::kSlots) // else there is no room for ours
            {
                SET_GPR_U32(ctx, 2, 0u);
                ctx->pc = ra;
                return; // ball() in its place
            }
        }
        if (ctx->pc == fnMyBoom && ra == 0x0016650Cu && on()) // shot down, seen from inside; its parts come next (hookParts2)
            for (uint32_t k = 0; k < dogfight::kSlots; ++k)
                if (ls_dev::rd32(rdram, dogfight::aPartCount + k * 4u) == 0u)
                {
                    SET_GPR_U32(ctx, 2, 0u);
                    ctx->pc = ra;
                    return;
                }
        s_origMyBoom(rdram, ctx, rt);
    }
    // barabara2(object, plane, class, size), from damageCheck: the player's plane is shot down. For its finer model the game has only two pieces that fall
    // without fire. barabara3, as in a crash, breaks it into all its parts; it must be here, a step later the model is used up.
    PS2Runtime::RecompiledFunction s_origParts2 = nullptr;
    void hookParts2(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        if (ctx->pc == fnParts2 && GPR_U32(ctx, 31) == 0x00166860u && GPR_U32(ctx, 5) == ls_dev::rd32(rdram, aHumanId) && ls_dev::rd32(rdram, gp - 0x5F0Cu) == 0u && on())
            if (const auto parts3 = rt->lookupFunction(fnParts3))
            {
                SET_GPR_U32(ctx, 6, 0u);
                ctx->f[12] = 0.0f;
                ctx->pc = fnParts3;
                parts3(rdram, ctx, rt);
                return;
            }
        s_origParts2(rdram, ctx, rt);
    }
    // EndJudgement: once in every step of a flight, whoever steers.
    void hookEnd(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        if (ctx->pc == fnEnd)
        {
            static uint32_t seen = 0;
            const uint32_t me = ls_dev::rd32(rdram, aHumanId), since = ls_dev::rd32(rdram, aSince);
            const bool replay = ls_dev::rd32(rdram, gp - 0x5F0Cu) != 0u, paused = ls_dev::rd32(rdram, gp - 0x5D50u) != 0u;
            if (since == 0u || replay)
                s.t = -1, s_camNew = s_noGlance = false, s.seeds.clear(), s.slot = dogfight::kSlots;
            else if (!paused && me < dogfight::kPlanes)
            {
                if (seen == dogfight::s_step) // nobody steers: the others, their sound and the parts go on all the same
                    dogfight::step(rdram, ctx, rt);
                if (s.t < 0 && since < 20u && on())
                    begin(rdram);
                if (s.t >= 0)
                    step(rdram);
            }
            white(rdram, s.t >= 0);
            if (const char *const view = ps2xTestVar("PS2X_TEST_VIEW"); view && since == 0u) // 0..3, see aView; ChangeCockpit takes it over
                ls_dev::wr32(rdram, gp - 0x5D78u, static_cast<uint32_t>(std::atoi(view)));
            seen = dogfight::s_step;
        }
        s_origEnd(rdram, ctx, rt);
    }

    // The puffs of this moment, for dogfight::listPuffs.
    void puffs(uint32_t slot, std::vector<std::array<uint32_t, 12>> &list)
    {
        if (s.t < 0 || slot != s.slot)
            return;
        const float now = static_cast<float>(s.t) / 60.0f;
        size_t n = 0;
        for (const Seed &q : s.seeds)
        {
            const float t = now - q.from, age = t / q.lasts;
            if (t < 0.0f || age >= 1.0f || n >= kPuffsMax)
                continue;
            const float way = q.drag > 0.0f ? (1.0f - std::exp(-q.drag * t)) / q.drag : t;
            V3 at = add(q.at, scale(q.speed, way));
            at.y += 0.5f * q.falls * t * t;
            const float size = q.size * (1.0f + (q.grows - 1.0f) * std::sqrt(age));
            if (q.falls > 0.0f && at.y > q.at.y + 2.0f)
                continue; // back in the water
            const float cover = q.cover * clampf(t / 0.05f, 0.0f, 1.0f) * clampf((1.0f - age) / 0.7f, 0.0f, 1.0f);
            std::array<uint32_t, 12> e{};
            const float place[4] = {at.x, at.y - size * 0.15f, at.z, size / dogfight::kPuffMetres};
            std::memcpy(e.data(), place, 16);
            e[4] = 10u + static_cast<uint32_t>(200.0f * age), e[5] = q.kind, e[6] = static_cast<uint32_t>(128.0f * q.heat), e[7] = static_cast<uint32_t>(128.0f * cover);
            e[8] = static_cast<uint32_t>(r(q.n + 9u) * 255.0f);
            if (e[7] == 0u)
                continue;
            list.push_back(e);
            ++n;
        }
    }
    bool busy(uint32_t slot) { return s.t >= 0 && slot == s.slot; }

    void apply(PS2Runtime &rt)
    {
        const auto hook = [&](uint32_t at, PS2Runtime::RecompiledFunction &orig, PS2Runtime::RecompiledFunction ours) {
            if ((orig = rt.lookupFunction(at)) != nullptr)
                rt.replaceFunction(at, ours);
        };
        hook(fnEnd, s_origEnd, &hookEnd);
        hook(fnParts2, s_origParts2, &hookParts2);
        hook(fnMyBoom, s_origMyBoom, &hookMyBoom);
    }
}
bool crashBusy(uint32_t slot) { return crash::busy(slot); }
void crashPuffs(uint32_t slot, std::vector<std::array<uint32_t, 12>> &list) { crash::puffs(slot, list); }
