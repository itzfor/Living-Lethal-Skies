// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
// How much vapour stands on the player's plane, and where: see gs_hw_vapour.inl. Included by ps2_arcade_flight.inl.
// In a hard turn the pressure over the wings drops so far that the air's water shows as mist. The wings' outline comes from the game's own collision
// shape of the plane, part by part as it stands at that moment, so it fits every plane and the F-14's wings at any sweep.
namespace dogfight // ps2_dogfight.inl
{
    struct Flyer
    {
        V3 at{}, speed{};
        float turn = 0.0f; // m/s2
    };
    bool flyer(uint32_t id, Flyer &f); // false: no such plane in the air
}
namespace vapour
{
    float s_much = 0.0f;      // 0..1, eased
    float s_seconds = 0.0f;
    constexpr float kOthersAhead = 0.0f; // steps other planes fly on between here and the picture

    struct Placed
    {
        V3 x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1}, at{0, 0, 0};
        V3 operator()(V3 v) const { return add(add(scale(x, v.x), scale(y, v.y)), add(scale(z, v.z), at)); }
    };
    // Where a part stands, seen from the whole plane: each hangs on another (+4), up to the plane's object.
    Placed placed(const uint8_t *rdram, uint32_t part, uint32_t object)
    {
        Placed all;
        for (int guard = 0; part != object && part >= 0x100000u && part < 0x2000000u && guard < 12; ++guard, part = ls_dev::rd32(rdram, part + 4u))
        {
            const Placed one{rdV(rdram, part + 0x30u), rdV(rdram, part + 0x40u), rdV(rdram, part + 0x50u), rdV(rdram, part + 0x60u)};
            const auto turned = [&](V3 v) { return add(add(scale(one.x, v.x), scale(one.y, v.y)), scale(one.z, v.z)); };
            all = {turned(all.x), turned(all.y), turned(all.z), one(all.at)};
        }
        return all;
    }

    // The plan of the vapour over the right half of the plane. False: this plane has no shape to go by.
    bool plan(const uint8_t *rdram, uint32_t object, Ps2xVapour &v)
    {
        struct Face
        {
            V3 p[3];
        };
        std::vector<Face> faces, partFaces;
        std::vector<V3> points;
        const uint32_t first = ls_dev::rd32(rdram, object + 0xE0u);
        float half = 0.0f;
        std::vector<std::pair<float, std::vector<Face>>> parts; // how far out each reaches
        float biggest = 0.0f;
        size_t body = 0;
        for (uint32_t part = first, guard = 0; part != 0u && guard < 64u; ++guard, part = ls_dev::rd32(rdram, part + 0xE0u))
        {
            const uint32_t mesh = ls_dev::rd32(rdram, part + 0xD4u);
            if (mesh < 0x100000u || mesh >= 0x2000000u || (ls_dev::rd32(rdram, part) & 0x80000000u) != 0u)
                continue;
            const uint32_t count = ls_dev::rd32(rdram, mesh), list = mesh + 0x20u + count * 16u;
            if (count == 0u || count > 512u)
                continue;
            const Placed place = placed(rdram, part, object);
            const V3 pivot = rdV(rdram, part + 0x70u);
            points.resize(count);
            float reach = 0.0f;
            for (uint32_t k = 0; k < count; ++k)
            {
                points[k] = place(add(rdV(rdram, mesh + 0x20u + k * 16u), pivot));
                points[k].y = -points[k].y; // the game's y points down
                reach = std::max(reach, points[k].x);
            }
            partFaces.clear();
            const uint32_t n = std::min(ls_dev::rd32(rdram, list), 1024u);
            for (uint32_t f = 0; f < n; ++f)
            {
                const uint32_t word = ls_dev::rd32(rdram, list + 4u + f * 4u), a = word >> 5 & 0x1FFu, b = word >> 14 & 0x1FFu, c = word >> 23 & 0x1FFu;
                if (a < count && b < count && c < count)
                    partFaces.push_back({{points[a], points[b], points[c]}});
            }
            if (const float round = rdF(rdram, mesh + 0x1Cu); round > biggest)
                biggest = round, body = parts.size();
            half = std::max(half, reach);
            parts.emplace_back(reach, partFaces);
        }
        if (parts.empty() || !(half > 2.0f && half < 40.0f))
            return false;
        for (size_t k = 0; k < parts.size(); ++k)
            if (k == body || parts[k].first > 0.75f * half) // not the tail's planes and the small ones in front
                faces.insert(faces.end(), parts[k].second.begin(), parts[k].second.end());
        float noseZ = -1e9f, tailZ = 1e9f;
        for (const Face &f : faces)
            for (const V3 &p : f.p)
            {
                noseZ = std::max(noseZ, p.z);
                tailZ = std::min(tailZ, p.z);
            }
        constexpr int W = Ps2xVapour::kWide, L = Ps2xVapour::kLong;
        v.half = half + 0.6f;
        v.front = noseZ + 0.5f;
        v.back = tailZ - 3.5f;
        const float cellX = v.half / W, cellZ = (v.front - v.back) / L;
        constexpr float kNone = -1e9f;
        std::vector<float> top(W * L, kNone);
        for (const Face &f : faces)
        {
            const V3 &a = f.p[0], &b = f.p[1], &c = f.p[2];
            const V3 u{b.x - a.x, b.y - a.y, b.z - a.z}, w{c.x - a.x, c.y - a.y, c.z - a.z};
            const V3 n{u.y * w.z - u.z * w.y, u.z * w.x - u.x * w.z, u.x * w.y - u.y * w.x};
            if (std::fabs(n.y) < 0.35f * len(n) || std::fabs(n.y) < 1e-5f) // fins stand upright
                continue;
            const int i0 = std::max(0, static_cast<int>(std::min({a.x, b.x, c.x}) / cellX - 0.5f)), i1 = std::min(W - 1, static_cast<int>(std::max({a.x, b.x, c.x}) / cellX + 0.5f));
            const int j0 = std::max(0, static_cast<int>((v.front - std::max({a.z, b.z, c.z})) / cellZ - 0.5f)), j1 = std::min(L - 1, static_cast<int>((v.front - std::min({a.z, b.z, c.z})) / cellZ + 0.5f));
            const float area = u.x * w.z - w.x * u.z;
            for (int j = j0; j <= j1; ++j)
                for (int i = i0; i <= i1; ++i)
                {
                    const float x = (i + 0.5f) * cellX - a.x, z = v.front - (j + 0.5f) * cellZ - a.z;
                    const float s = (x * w.z - w.x * z) / area, t = (u.x * z - x * u.z) / area;
                    if (s < -0.02f || t < -0.02f || s + t > 1.02f)
                        continue;
                    float &h = top[j * W + i];
                    h = std::max(h, a.y + s * u.y + t * w.y);
                }
        }
        // The wing's front and back edge in each strip, from the tip inward; the body before and behind it is no wing.
        float frontAt = kNone, backAt = kNone;
        std::fill_n(&v.plan[0][0], W * L * 4, 0.0f);
        for (int i = W - 1; i >= 0; --i)
        {
            int from = -1, to = -1;
            for (int j = 0; j < L; ++j)
                if (top[j * W + i] > kNone * 0.5f)
                    from = from < 0 ? j : from, to = j;
            if (from < 0)
                continue;
            const float f = v.front - from * cellZ, b = v.front - (to + 1) * cellZ;
            frontAt = frontAt < kNone * 0.5f ? f : std::min(f, frontAt + 2.4f * cellX);
            backAt = backAt < kNone * 0.5f ? b : std::max(b, backAt - 0.45f * cellX);
            const float chord = std::max(frontAt - backAt, 0.5f), out = (i + 0.5f) * cellX / half;
            const auto smooth = [](float a, float b2, float x) { const float t = clampf((x - a) / (b2 - a), 0.0f, 1.0f); return t * t * (3.0f - 2.0f * t); };
            const float spread = (1.0f - 0.55f * smooth(0.45f, 0.98f, out)) * (0.16f + 0.84f * smooth(0.06f, 0.24f, out)); // most over the wing's root, little on the back
            float height = top[from * W + i];
            for (int j = 0; j < L; ++j)
            {
                const float z = v.front - (j + 0.5f) * cellZ, behind = std::max(backAt - z, 0.0f), s = clampf((frontAt - z) / chord, 0.0f, 1.0f);
                if (behind <= 0.0f && top[j * W + i] > kNone * 0.5f)
                    height = top[j * W + i];
                float *const q = v.plan[j * W + i];
                q[0] = height;
                q[1] = spread * smooth(0.06f + 0.16f * out, 0.42f + 0.14f * out, s) * std::exp(-behind * behind / 3.2f);
                q[2] = 0.28f + (0.95f - 0.60f * out) * s + 0.18f * behind;
                q[3] = behind;
            }
        }
        // Strips beyond the tip take their neighbour's height, so that nothing is mixed with 0.
        for (int i = 1; i < W; ++i)
            for (int j = 0; j < L; ++j)
                if (v.plan[j * W + i][2] == 0.0f)
                {
                    v.plan[j * W + i][0] = v.plan[j * W + i - 1][0];
                    v.plan[j * W + i][2] = v.plan[j * W + i - 1][2];
                }
        v.noseTip = noseZ;
        v.noseEnd = (noseZ - tailZ) * 0.50f;
        // The front of the body, cut through 4 to 6 metres behind the tip: how wide it is, and its middle, a half width over the belly (the cockpit's glass does not count).
        float wide = 0.0f, belly = 0.0f;
        int cuts = 0;
        for (float back = 4.0f; back < 6.1f; back += 0.5f)
        {
            const float z = noseZ - back;
            float lowest = 1e9f, side = 0.0f;
            for (const Face &f : parts[body].second)
                for (int k = 0; k < 3; ++k)
                {
                    const V3 &a = f.p[k], &b = f.p[(k + 1) % 3];
                    if ((a.z - z) * (b.z - z) > 0.0f || std::fabs(a.z - b.z) < 1e-4f)
                        continue;
                    const float t = (z - a.z) / (b.z - a.z), x = std::fabs(a.x + t * (b.x - a.x)), y = a.y + t * (b.y - a.y);
                    side = std::max(side, x);
                    if (x < 0.6f)
                        lowest = std::min(lowest, y);
                }
            if (lowest > 1e8f)
                continue;
            const float h = clampf(side, 0.45f, 0.95f);
            wide += h, belly += lowest + h, ++cuts;
        }
        v.bodyHalf = cuts ? wide / cuts : 0.7f;
        v.bodyUp = cuts ? belly / cuts : 0.0f;
        if (static bool told = false; !std::exchange(told, true))
            std::fprintf(stderr, "[vapour] half span %.2f, nose %.2f, body half %.2f at height %.2f\n", half, noseZ, v.bodyHalf, v.bodyUp);
        return true;
    }

    void put(float *to, V3 a, float sign) { to[0] = sign * a.x, to[1] = -sign * a.y, to[2] = -sign * a.z; }
    // at, x, y, z: the plane's place and axes.
    void stand(Ps2xVapour &v, const Ps2xCamera &eye, V3 at, V3 x, V3 y, V3 z)
    {
        put(v.side, x, 1.0f);
        put(v.up, y, -1.0f);
        put(v.nose, z, 1.0f);
        v.at[0] = at.x - eye.mapAt[0], v.at[1] = -at.y, v.at[2] = -at.z - eye.mapAt[1];
        v.seconds = s_seconds;
    }

    // The same over the wings of other planes that turn hard (dogfight::track), the nearest four within 1.6 km.
    struct Other
    {
        uint32_t shape = 0;                 // which plane the plan is of
        int age = 0;                        // steps since it was made
        float much = 0.0f;
        std::shared_ptr<Ps2xVapour> plan;   // null: no shape to go by
    } s_others[48];
    void others(const uint8_t *rdram, float size, Ps2xCamera &eye, std::vector<std::pair<float, std::shared_ptr<const Ps2xVapour>>> &all)
    {
        static const char *const test = std::getenv("PS2X_TEST_VAPOUR_OTHERS"); // 0..1: that much all the time
        const V3 from{eye.place[0], eye.place[1], eye.place[2]};
        for (uint32_t id = 0; id < 48u; ++id)
        {
            Other &o = s_others[id];
            dogfight::Flyer t;
            if (id == ls_dev::rd32(rdram, aHumanId) || !dogfight::flyer(id, t))
            {
                o = Other{};
                continue;
            }
            const float far = len(add(t.at, scale(from, -1.0f)));
            float want = clampf((t.turn - 38.0f) / 42.0f, 0.0f, 1.0f) * clampf((len(t.speed) - 120.0f) / 80.0f, 0.0f, 1.0f);
            if (test)
                want = static_cast<float>(std::atof(test));
            o.much += clampf(want - o.much, -1.0f / 24.0f, 1.0f / 12.0f);
            const float seen = o.much * size * clampf((1600.0f - far) / 400.0f, 0.0f, 1.0f);
            if (seen < 0.01f)
                continue;
            const uint32_t object = ls_dev::rd32(rdram, aObjects) + id * 0x130u, shape = ls_dev::rd32(rdram, object + 0xE0u);
            if (o.shape != shape || ++o.age > 40) // an F-14 moves its wings
            {
                o.shape = shape, o.age = 0;
                o.plan = std::make_shared<Ps2xVapour>();
                if (!plan(rdram, object, *o.plan))
                    o.plan = nullptr;
            }
            if (!o.plan)
                continue;
            auto v = std::make_shared<Ps2xVapour>(*o.plan);
            const V3 at = add(rdV(rdram, object + 0x20u), scale(t.speed, kOthersAhead / 60.0f));
            stand(*v, eye, at, rdV(rdram, object + 0x30u), rdV(rdram, object + 0x40u), rdV(rdram, object + 0x50u));
            v->wings = seen;
            v->beside = seen * 0.6f;
            all.emplace_back(far, std::move(v));
        }
    }

    // Once per step, before the camera is noted. hard: how far the high-G turn is in, 0..1.
    void step(uint8_t *rdram, uint32_t plane, float hard, Ps2xCamera &eye)
    {
        const float size = ps2xGraphics().arcade.vapour;
        const float rate = std::fabs(rdF(rdram, plane + oRate)), speed = rdF(rdram, plane + oSpeed);
        float want = hard * (0.40f + 0.60f * clampf(rate / 0.9f, 0.0f, 1.0f)) * clampf((speed - 120.0f) / 80.0f, 0.0f, 1.0f);
        if (const char *test = ps2xTestVar("PS2X_TEST_VAPOUR")) // 0..1: that much all the time
            want = std::max(want, static_cast<float>(std::atof(test)));
        if (size <= 0.0f)
            want = 0.0f;
        s_much += clampf(want - s_much, -1.0f / 24.0f, 1.0f / 9.0f);
        s_seconds = std::fmod(s_seconds + 1.0f / 60.0f, 62.0f * 24.0f * 5.0f / 11.0f); // a whole number of turns of every pattern (62, 24, 12.4, 40 m)
        std::vector<std::pair<float, std::shared_ptr<const Ps2xVapour>>> all;
        if (size > 0.0f && arcadeOn())
            others(rdram, size, eye, all);
        std::sort(all.begin(), all.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
        if (all.size() > Ps2xCamera::kVapours - 1u)
            all.resize(Ps2xCamera::kVapours - 1u);
        if (s_much >= 0.003f && size > 0.0f && ls_dev::rd32(rdram, aViewNo) < 2u) // nothing on the own plane from the cockpit
            if (auto v = std::make_shared<Ps2xVapour>(); plan(rdram, ls_dev::rd32(rdram, aObjects) + ls_dev::rd32(rdram, aHumanId) * 0x130u, *v))
            {
                stand(*v, eye, rdV(rdram, plane + oPos), rdV(rdram, plane + oAxisX), rdV(rdram, plane + oAxisY), rdV(rdram, plane + oAxisZ));
                v->wings = s_much * size;
                v->beside = s_much * size * 0.75f;
                all.emplace(all.begin(), 0.0f, std::move(v));
            }
        for (auto &[far, v] : all)
            eye.vapours.push_back(std::move(v));
    }
}
