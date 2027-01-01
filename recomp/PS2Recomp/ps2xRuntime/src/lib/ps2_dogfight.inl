// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
// Fighting against planes and ships, arcade mode only (user, 25 Dec 2026). Included by ps2_arcade_flight.inl.
//   hits:  a bullet no longer pushes or bends the player's flight (arcHitBend, 1 = the game's own);
//   guns:  whatever shoots from the ground or a ship aims where the player was a moment ago and flies on straight, and in bursts (arcGunSkill, 1 = the game's own);
//   sound: the nearest other planes are heard, with the game's own engine sounds (arcJetSound);
//   parts: what falls from a destroyed plane burns, smokes and tumbles (arcDebris);
//   lines: the white lines from the wing tips of other planes, as strong as they turn (arcVapour).
bool crashBusy(uint32_t slot); // ps2_crash.inl
void crashPuffs(uint32_t slot, std::vector<std::array<uint32_t, 12>> &list);
V3 s_lastFlight; // the speed of the player's plane while it flew, metres a second
namespace dogfight
{
    constexpr uint32_t gp = 0x0049EC70u;
    constexpr uint32_t kPlanes = 48u;
    constexpr float kPuffMetres = 32.0f; // how wide a puff of size 1 is
    constexpr uint32_t aPlanePointers = 0x00410720u;
    float hitBend() { return arcadeOn() ? ps2xGraphics().arcade.hitBend : 1.0f; }
    float gunSkill() { return arcadeOn() ? ps2xGraphics().arcade.gunSkill : 1.0f; }

    uint32_t record(const uint8_t *rdram, uint32_t id) { return ls_dev::rd32(rdram, aObjectInfo) + id * 0x160u; }
    uint32_t object(const uint8_t *rdram, uint32_t id) { return ls_dev::rd32(rdram, aObjects) + id * 0x130u; }
    // One of the planes, in the air and whole.
    bool alive(const uint8_t *rdram, uint32_t id)
    {
        const uint32_t rec = record(rdram, id);
        return rdS16(rdram, rec) == static_cast<int16_t>(id) && rdS16(rdram, rec + 0x24u) == 0 && ls_dev::rd32(rdram, rec + 0x13Cu) == object(rdram, id) &&
               (ls_dev::rd32(rdram, object(rdram, id)) & 0xBFFFFFFFu) == 0u;
    }

    // ---- where every plane was, step by step (60 a second) ----
    struct Track
    {
        V3 at{}, speed{};      // metres, metres a second
        float turn = 0.0f;     // how hard it turns, m/s2, eased
        int steps = 0;         // known for so long without a jump
    } s_tracks[kPlanes];
    constexpr int kPast = 64;
    struct Past
    {
        V3 at{}, speed{};
    } s_past[kPast]; // the player's
    uint32_t s_step = 0;
    int s_pastKnown = 0;

    bool flyer(uint32_t id, Flyer &f)
    {
        if (id >= kPlanes || s_tracks[id].steps < 10)
            return false;
        f = {s_tracks[id].at, s_tracks[id].speed, s_tracks[id].turn};
        return true;
    }
    void track(const uint8_t *rdram)
    {
        ++s_step;
        for (uint32_t id = 0; id < kPlanes; ++id)
        {
            Track &t = s_tracks[id];
            if (!alive(rdram, id))
            {
                t = Track{};
                continue;
            }
            const V3 at = rdV(rdram, object(rdram, id) + 0x20u), way = add(at, scale(t.at, -1.0f));
            if (t.steps == 0 || !(len(way) < 40.0f)) // new, or put somewhere else
            {
                t = Track{};
                t.at = at, t.steps = 1;
                continue;
            }
            const V3 speed = scale(way, 60.0f), more = scale(add(speed, scale(t.speed, -1.0f)), 60.0f);
            const float fast = std::max(len(speed), 1.0f);
            if (++t.steps > 3)
                t.turn += 0.12f * (std::min(len(add(more, scale(speed, -dot(more, speed) / (fast * fast)))), 200.0f) - t.turn);
            t.speed = t.steps > 3 ? add(scale(t.speed, 0.7f), scale(speed, 0.3f)) : speed;
            t.at = at;
        }
        const uint32_t me = ls_dev::rd32(rdram, aHumanId);
        s_pastKnown = me < kPlanes && s_tracks[me].steps > 1 ? std::min(s_pastKnown + 1, kPast) : 0;
        if (me < kPlanes && s_tracks[me].steps > 3)
            s_lastFlight = s_tracks[me].speed;
        if (s_pastKnown > 0)
            s_past[s_step % kPast] = {s_tracks[me].at, s_tracks[me].speed};
    }

    // ---- hits on the player ----
    PS2Runtime::RecompiledFunction s_origPlaneDamage = nullptr, s_origPush = nullptr;
    constexpr uint32_t fnPlaneDamage = 0x001ADF48u, fnPush = 0x001969D8u, raPush = 0x00166DF4u;
    bool mine(const uint8_t *rdram, uint32_t id) { return id == ls_dev::rd32(rdram, aHumanId) && id < kPlanes; }
    // PlaneDamage(plane, part, how much 0..1): that engine loses power, or that wing lift, for the rest of the flight.
    void hookPlaneDamage(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        const uint32_t ra = GPR_U32(ctx, 31), me = ls_dev::rd32(rdram, aHumanId);
        if (ctx->pc == fnPlaneDamage && me < kPlanes && GPR_U32(ctx, 4) == ls_dev::rd32(rdram, aPlanePointers + me * 4u))
        {
            ctx->f[12] *= hitBend();
            if (ctx->f[12] <= 0.0f)
            {
                SET_GPR_U32(ctx, 2, 0u);
                ctx->pc = ra;
                return;
            }
        }
        s_origPlaneDamage(rdram, ctx, rt);
    }
    // RigidBody_AddPower(place, power, matrix, speed, turning), from damageCheck: the bullet's push. $s3 is the plane that was hit.
    void hookPush(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        const uint32_t power = GPR_U32(ctx, 5);
        if (ctx->pc == fnPush && GPR_U32(ctx, 31) == raPush && mine(rdram, GPR_U32(ctx, 19)))
        {
            const V3 was = rdV(rdram, power);
            wrV(rdram, power, scale(was, hitBend()));
            s_origPush(rdram, ctx, rt);
            wrV(rdram, power, was);
            return;
        }
        s_origPush(rdram, ctx, rt);
    }

    // ---- guns on the ground and on ships ----
    // move_group_weapon knows the player's place, speed and even the turn, and works out where the plane will be: hardly any shot missed.
    constexpr uint32_t fnTurnGun = 0x0016C9F0u, fnFixedGun = 0x0016CE78u, raTurnGun = 0x0016E748u, raFixedGun = 0x0016E75Cu, fnShoot = 0x0016D098u, raShoot = 0x0016E900u;
    constexpr uint32_t aWeaponKind = gp - 0x5560u; // 1 = gun
    PS2Runtime::RecompiledFunction s_origTurnGun = nullptr, s_origFixedGun = nullptr, s_origShoot = nullptr;
    struct
    {
        int shots = 0, held = 0;
    } s_gunCount;

    bool atMe(const uint8_t *rdram, uint32_t shooter, uint32_t group)
    {
        if (ls_dev::rd32(rdram, aWeaponKind) != 1u || shooter >= 1024u || group >= 32u)
            return false;
        const uint32_t groups = ls_dev::rd32(rdram, ls_dev::rd32(rdram, gp - 0x5B50u) + shooter * 0x180u + 0x130u);
        return groups >= 0x100000u && groups < 0x2000000u && mine(rdram, static_cast<uint32_t>(rdS16(rdram, groups + group * 0x4Cu)));
    }

    // The gunner sees the plane late, takes it to fly on straight, and the harder it is to follow the more the gun wavers.
    V3 aimAt(const V3 &gun, uint32_t shooter, uint32_t group, float skill)
    {
        const float less = 1.0f - skill;
        const int late = std::min(static_cast<int>(30.0f * less), s_pastKnown - 1);
        const Past &p = s_past[(s_step + kPast - static_cast<uint32_t>(late)) % kPast];
        const V3 line = add(p.at, scale(gun, -1.0f));
        const float far = std::max(len(line), 1.0f);
        const V3 to = add(p.at, scale(p.speed, late / 60.0f + far / 1500.0f));
        const V3 along = scale(line, 1.0f / far), across = add(p.speed, scale(along, -dot(p.speed, along)));
        const float wide = less * (0.006f + 0.045f * std::min(len(across) / far, 1.0f)) * far; // metres
        const float t = static_cast<float>(s_step) / 60.0f, own = static_cast<float>(shooter * 7u + group * 3u);
        V3 side{along.z, 0.0f, -along.x};
        side = scale(side, 1.0f / std::max(len(side), 0.05f));
        const V3 up{along.y * side.z - along.z * side.y, along.z * side.x - along.x * side.z, along.x * side.y - along.y * side.x};
        const float a = std::sin(t * 2.3f + own) + 0.6f * std::sin(t * 5.1f + own * 1.7f), b = std::sin(t * 1.9f + own * 2.1f) + 0.6f * std::sin(t * 4.3f + own * 0.6f);
        return add(to, add(scale(side, a * wide), scale(up, b * wide)));
    }

    // For the tests (PS2X_HIT_LOG): where the game aimed and where we do, and later how far the player was from there when a bullet would have come.
    struct Aim
    {
        uint32_t when;
        V3 theirs, ours;
    };
    std::vector<Aim> s_aims;
    int s_aimed[2][4] = {};
    void aimsCheck()
    {
        for (size_t k = 0; k < s_aims.size();)
        {
            if (s_aims[k].when > s_step)
            {
                ++k;
                continue;
            }
            if (s_pastKnown > 0)
                for (int who = 0; who < 2; ++who)
                {
                    const float d = len(add(who ? s_aims[k].ours : s_aims[k].theirs, scale(s_past[s_step % kPast].at, -1.0f)));
                    ++s_aimed[who][d < 10.0f ? 0 : d < 25.0f ? 1 : d < 60.0f ? 2 : 3];
                }
            s_aims[k] = s_aims.back();
            s_aims.pop_back();
        }
    }

    void hookGunAim(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt, uint32_t entry, uint32_t back, PS2Runtime::RecompiledFunction orig)
    {
        static const bool log = std::getenv("PS2X_GUN_LOG") != nullptr;
        if (static int n = 0; log && n++ % 97 == 0)
        {
            const uint32_t id = GPR_U32(ctx, 4), group = GPR_U32(ctx, 5), groups = ls_dev::rd32(rdram, ls_dev::rd32(rdram, gp - 0x5B50u) + id * 0x180u + 0x130u), muzzle = ls_dev::rd32(rdram, gp - 0x5564u);
            std::fprintf(stderr, "[gun] pc %x ra %x shooter %u class %d group %u weapon %u target %d part %d, from the muzzle to me %.0f, aims %.0f beside me\n", ctx->pc, GPR_U32(ctx, 31), id, rdS16(rdram, record(rdram, id) + 0x24u), group, ls_dev::rd32(rdram, aWeaponKind),
                         rdS16(rdram, groups + group * 0x4Cu), rdS16(rdram, groups + group * 0x4Cu + 2u), len(add(rdV(rdram, muzzle + 0x120u), scale(s_past[s_step % kPast].at, -1.0f))), len(add(rdV(rdram, GPR_U32(ctx, 6)), scale(s_past[s_step % kPast].at, -1.0f))));
        }
        if (ctx->pc == entry && GPR_U32(ctx, 31) == back && s_pastKnown > 1)
            if (const float skill = gunSkill(); skill < 1.0f && atMe(rdram, GPR_U32(ctx, 4), GPR_U32(ctx, 5)))
                if (const uint32_t muzzle = ls_dev::rd32(rdram, gp - 0x5564u); muzzle >= 0x100000u && muzzle < 0x2000000u)
                {
                    const V3 gun = rdV(rdram, muzzle + 0x120u), theirs = rdV(rdram, GPR_U32(ctx, 6)), ours = aimAt(gun, GPR_U32(ctx, 4), GPR_U32(ctx, 5), skill);
                    const float far = len(add(theirs, scale(gun, -1.0f)));
                    if (static const bool hits = std::getenv("PS2X_HIT_LOG") != nullptr; hits && far < 1500.0f)
                        s_aims.push_back({s_step + static_cast<uint32_t>(far / 25.0f), theirs, ours});
                    wrV(rdram, GPR_U32(ctx, 6), ours);
                }
        orig(rdram, ctx, rt);
    }
    void hookTurnGun(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt) { hookGunAim(rdram, ctx, rt, fnTurnGun, raTurnGun, s_origTurnGun); }
    void hookFixedGun(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt) { hookGunAim(rdram, ctx, rt, fnFixedGun, raFixedGun, s_origFixedGun); }

    // For the tests (PS2X_HIT_LOG): how close each bullet from the ground or a ship comes to the player.
    int s_passes[4] = {}; // within 10, 25, 60 m, farther
    void bulletSeen(const uint8_t *rdram, uint32_t bullet)
    {
        static std::map<uint32_t, std::pair<uint32_t, float>> flying; // age, nearest so far
        const uint32_t owner = ls_dev::rd32(rdram, bullet + 8u), age = ls_dev::rd32(rdram, bullet);
        if (owner == 0u || rdS16(rdram, owner + 0x24u) < 1 || s_pastKnown < 1)
            return;
        const V3 way = add(rdV(rdram, bullet + 0x60u), scale(s_past[s_step % kPast].at, -1.0f)), along = rdV(rdram, bullet + 0xA0u);
        const float ahead = clampf(-dot(way, along), -25.0f, 25.0f), near = len(add(way, scale(along, ahead)));
        auto [it, fresh] = flying.try_emplace(bullet, age, near);
        if (!fresh && age < it->second.first) // a new one in the same place
        {
            const float d = it->second.second;
            ++s_passes[d < 10.0f ? 0 : d < 25.0f ? 1 : d < 60.0f ? 2 : 3];
            it->second.second = near;
        }
        it->second.first = age;
        it->second.second = std::min(it->second.second, near);
    }

    // Bursts: at the lowest skill a second and a half of fire, then three of rest; each gun in its own time.
    void hookShoot(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        const uint32_t shooter = ls_dev::rd32(rdram, GPR_U32(ctx, 4)) & 0xFFFFu, group = GPR_U32(ctx, 18); // its record
        if (ctx->pc == fnShoot && GPR_U32(ctx, 31) == raShoot && atMe(rdram, shooter, group))
        {
            const float skill = gunSkill(), share = 0.33f + 0.67f * skill;
            if (skill < 1.0f && static_cast<float>((s_step + shooter * 97u + group * 41u) % 270u) >= 270.0f * share)
            {
                ++s_gunCount.held;
                ctx->pc = GPR_U32(ctx, 31);
                return;
            }
            ++s_gunCount.shots;
        }
        s_origShoot(rdram, ctx, rt);
    }

    // ---- sound ----
    // swSeOn's table has fixed places for the player's own sounds and gives the others places below 0x30. These are above both.
    constexpr uint32_t fnSoundOn = 0x0011FE38u, fnSoundOff = 0x0011FF60u, fnSoundPitch = 0x00120000u, fnSoundVol = 0x00120060u, fnSoundPan = 0x001200C0u;
    constexpr uint32_t kFirstPlace = 0x60u, aPlaces = 0x006132A0u;
    constexpr uint32_t kHeard = 3u;
    // Two of the game's sounds for each: the whine of the engine (0) ahead of the plane, its roar (2) behind it.
    constexpr uint32_t kLayers = 2u, kSounds[kLayers] = {0u, 2u};
    struct Voice
    {
        int plane = -1;
        float vol[kLayers] = {}, pan = 64.0f, pitch = 0.0f;
    } s_voices[kHeard];
    uint32_t s_soundStep = 0;

    void call(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt, uint32_t fn, std::initializer_list<uint32_t> args)
    {
        const auto f = rt->lookupFunction(fn);
        if (!f)
            return;
        const R5900Context was = *ctx;
        SET_GPR_U32(ctx, 29, (GPR_U32(ctx, 29) - 0x400u) & ~15u);
        uint32_t r = 4;
        for (const uint32_t a : args)
        {
            SET_GPR_U32(ctx, r, a); // a macro: no r++ in it
            ++r;
        }
        // A long function may stop in the middle, when the runtime wants to look after other things, and expects to be entered again where it stopped.
        const uint32_t back = GPR_U32(ctx, 31), stack = GPR_U32(ctx, 29);
        ctx->pc = fn;
        f(rdram, ctx, rt);
        for (int guard = 0; guard < 100000 && !(ctx->pc == back && GPR_U32(ctx, 29) == stack); ++guard)
            if (const auto rest = rt->lookupFunction(ctx->pc))
                rest(rdram, ctx, rt);
            else
                break;
        static const bool log = std::getenv("PS2X_CALL_LOG") != nullptr;
        if (log)
            std::fprintf(stderr, "[call] %x ended at %x, back is %x\n", fn, ctx->pc, GPR_U32(ctx, 31));
        *ctx = was;
    }
    void wr32(uint8_t *rdram, uint32_t at, uint32_t v) { std::memcpy(rdram + (at & 0x1FFFFFFu), &v, 4); }

    void silence(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        ps2xJetSound().quiet();
        for (uint32_t k = 0; k < kHeard; ++k)
            for (uint32_t l = 0; l < kLayers; ++l)
                if (s_voices[k].vol[l] > 0.0f)
                {
                    s_voices[k].vol[l] = 0.0f;
                    call(rdram, ctx, rt, fnSoundVol, {kFirstPlace + k * kLayers + l, 0u});
                }
    }

    struct Heard
    {
        float loud, pan, ratio, behind, far;
    };
    // How a plane sounds from the camera. Its engine blows backwards: from in front it is hardly heard, and roars once it is past.
    Heard heard(const uint8_t *rdram, const Track &t, const V3 &ear, const V3 &earSpeed)
    {
        const V3 line = add(t.at, scale(ear, -1.0f));
        const float far = std::max(len(line), 1.0f), fast = std::max(len(t.speed), 1.0f);
        const V3 along = scale(line, 1.0f / far);
        const float behind = 0.5f + 0.5f * dot(t.speed, along) / fast; // 1 = we are behind it
        float loud = 1.0f / (1.0f + std::pow(far / 600.0f, 2.0f)) * clampf((2600.0f - far) / 1200.0f, 0.0f, 1.0f);
        loud *= clampf((fast - 40.0f) / 80.0f, 0.0f, 1.0f); // not those parked
        const float apart = dot(add(t.speed, scale(earSpeed, -1.0f)), along);
        const V3 right = rdV(rdram, 0x3D5B20u);
        return {loud, 64.0f + 56.0f * clampf(dot(along, right) * clampf(far / 40.0f, 0.0f, 1.0f), -1.0f, 1.0f), 340.0f / (340.0f + clampf(apart, -200.0f, 340.0f) * 0.55f), behind, far};
    }

    void sounds(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        const float size = arcadeOn() ? ps2xGraphics().arcade.jetSound : 0.0f;
        const uint32_t me = ls_dev::rd32(rdram, aHumanId), master = ls_dev::rd32(rdram, gp - 0x64D8u);
        s_soundStep = s_step;
        if (size <= 0.0f || me >= kPlanes || ls_dev::rd32(rdram, gp - 0x5D50u) != 0u)
        {
            silence(rdram, ctx, rt);
            return;
        }
        ps2xJetSound().steps.fetch_add(1u, std::memory_order_relaxed);
        const V3 ear = rdV(rdram, aCamPos);
        Heard all[kPlanes];
        for (uint32_t id = 0; id < kPlanes; ++id)
            all[id] = id != me && s_tracks[id].steps > 8 ? heard(rdram, s_tracks[id], ear, s_tracks[me].speed) : Heard{0.0f, 64.0f, 1.0f, 0.0f, 9999.0f};
        const auto taken = [&](uint32_t id) { return std::any_of(std::begin(s_voices), std::end(s_voices), [&](const Voice &v) { return v.plane == static_cast<int>(id); }); };
        for (uint32_t k = 0; k < kHeard; ++k)
        {
            Voice &v = s_voices[k];
            const uint32_t place = kFirstPlace + k * kLayers;
            if (v.plane >= 0 && static_cast<int32_t>(ls_dev::rd32(rdram, aPlaces + place * 4u)) < 0) // the game has stopped all sounds
                v = Voice{};
            if (v.plane < 0 || (v.vol[0] + v.vol[1] < 2.0f && all[v.plane].loud < 0.02f)) // free: the loudest without a voice
            {
                uint32_t best = kPlanes;
                for (uint32_t id = 0; id < kPlanes; ++id)
                    if (all[id].loud > 0.03f && !taken(id) && (best == kPlanes || all[id].loud > all[best].loud))
                        best = id;
                if (best == kPlanes)
                {
                    if (v.plane >= 0)
                    {
                        for (uint32_t l = 0; l < kLayers; ++l)
                        {
                            call(rdram, ctx, rt, fnSoundOff, {place + l});
                            wr32(rdram, aPlaces + (place + l) * 4u, 0xFFFFFFFFu);
                        }
                        v = Voice{};
                    }
                    ps2xJetSound().want[k].loud.store(0.0f, std::memory_order_relaxed);
                    continue;
                }
                if (v.plane < 0)
                    for (uint32_t l = 0; l < kLayers; ++l) // SoundIdSeOn(place, sound, note, 0x7F, pitch, volume, pan)
                    {
                        call(rdram, ctx, rt, fnSoundOn, {place + l, kSounds[l], 60u, 0x7Fu, 0x2000u, 0u, 64u});
                        wr32(rdram, aPlaces + (place + l) * 4u, 9999u); // so the game stops it with all others when the flight ends
                    }
                v = Voice{};
                v.plane = static_cast<int>(best);
                v.pan = all[best].pan, v.pitch = all[best].ratio;
            }
            const Heard &h = all[v.plane];
            v.pan += clampf(h.pan - v.pan, -8.0f, 8.0f);
            v.pitch += (h.ratio - v.pitch) * 0.2f;
            const float layer[kLayers] = {0.45f * (1.0f - 0.7f * h.behind), 0.15f + 0.85f * h.behind};
            for (uint32_t l = 0; l < kLayers; ++l)
            {
                v.vol[l] += clampf(static_cast<float>(master) * std::min(h.loud * layer[l] * size, 1.0f) - v.vol[l], -9.0f, 9.0f);
                call(rdram, ctx, rt, fnSoundVol, {place + l, static_cast<uint32_t>(clampf(v.vol[l], 0.0f, 127.0f))});
                call(rdram, ctx, rt, fnSoundPan, {place + l, static_cast<uint32_t>(clampf(v.pan, 0.0f, 127.0f))});
                call(rdram, ctx, rt, fnSoundPitch, {place + l, static_cast<uint32_t>(clampf(8192.0f + 8192.0f * std::log2(v.pitch), 0.0f, 16383.0f))});
            }
            // The afterburner: from in front a low growl, behind it the full roar. The slider goes up to 2.
            Ps2xJetSound::Want &w = ps2xJetSound().want[k];
            w.loud.store(static_cast<float>(master) / 127.0f * h.loud * size * (0.30f + 0.70f * h.behind * h.behind), std::memory_order_relaxed);
            w.side.store((v.pan - 64.0f) / 56.0f, std::memory_order_relaxed);
            w.pitch.store(v.pitch, std::memory_order_relaxed);
            w.near_.store(1.0f / (1.0f + std::pow(h.far / 260.0f, 2.0f)), std::memory_order_relaxed);
            static const bool log = std::getenv("PS2X_JET_LOG") != nullptr;
            if (log && s_step % 6u == 0u)
                std::fprintf(stderr, "[jet] step %u voice %u plane %d far %.0f vol %.0f %.0f pan %.0f pitch %.2f master %u\n", s_step, k, v.plane, len(add(s_tracks[v.plane].at, scale(ear, -1.0f))), v.vol[0], v.vol[1], v.pan, v.pitch, master);
        }
    }
    // Every picture: paused, or the flight over, and no step has come for a while.
    void soundsIdle(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        static uint32_t last = 0;
        static int same = 0;
        same = last == s_step ? same + 1 : 0;
        last = s_step;
        if (same == 6)
            silence(rdram, ctx, rt);
    }

    // ---- lines from the wing tips ----
    constexpr uint32_t fnLine = 0x001368B0u, raLine = 0x00145CA4u;
    PS2Runtime::RecompiledFunction s_origLine = nullptr;
    // vaper_set_ai(line, wing tip, strength 0..128): the next point of a plane's line. $t5: the plane.
    void hookLine(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        if (const uint32_t id = GPR_U32(ctx, 13); ctx->pc == fnLine && GPR_U32(ctx, 31) == raLine && id < kPlanes && arcadeOn())
            ctx->f[12] = std::min(128.0f, std::max(ctx->f[12], 128.0f * ps2xGraphics().arcade.vapour * clampf((s_tracks[id].turn - 25.0f) / 45.0f, 0.0f, 1.0f)));
        s_origLine(rdram, ctx, rt);
    }

    // ---- parts of destroyed planes ----
    // barabara2 (0x1685A8) throws up to 16 parts of a plane, 8 planes at once; the game's own flight then lets them fall until they meet the ground.
    // Behind each it lays 52 puffs, one every second step (bakuha_anim), all alike and grey, 15 m apart. Here only the hull, the wings and a few splinters
    // burn, and they share all the puffs of their plane: laid evenly along the way, fire first, then dark smoke. hookString writes them into the game's
    // lists just before they are drawn; the renderer knows them by their colour (fireball in gs_hw_renderer.inl).
    constexpr uint32_t fnPuffs = 0x001244A8u, raPuffs = 0x00125698u, kPuffs = 52u, kSlots = 8u, kParts = 16u;
    constexpr uint32_t aPartCount = 0x002EAB40u, aPartAge = 0x002EAB20u, aPartObject = 0x002EABE0u, aPartLife = 0x002EADE0u;
    PS2Runtime::RecompiledFunction s_origPuffs = nullptr;
    struct Puff
    {
        V3 at{};
        int born = 0;
        float much = 0.0f;
        uint32_t seed = 0;
    };
    struct Part
    {
        uint32_t object = 0;
        float size = 0.0f;       // of its smoke when new, metres; 0 = none
        float burns = 0.0f;      // for so many steps
        float lasts = 1.0f;      // each puff, steps
        size_t room = 0;         // puffs at most
        uint32_t flames = 0;     // puffs between the last one and the part itself, which has flown on since: they go with it
        int steps = 0;
        bool down = false;       // it has met the ground: only the smoke is left
        bool towards = false;    // it flies toward the camera: the oldest puffs are the farthest
        V3 spin{};               // axis times radians a step
        V3 last{}, way{};        // where it was, and how far it goes in a step
        float carry = 0.0f;      // metres since the last puff
        std::deque<Puff> puffs;  // the newest at the back
    } s_parts[kSlots][kParts];
    std::vector<std::array<uint32_t, 12>> s_puffList[kSlots]; // as the game keeps them: place, size, colour, turn; the farthest first
    float chance(uint32_t n) // 0..1, always the same for a number
    {
        n = (n ^ 61u) ^ (n >> 16), n *= 9u, n ^= n >> 4, n *= 0x27D4EB2Du, n ^= n >> 15;
        return static_cast<float>(n & 0xFFFFu) / 65535.0f;
    }
    void wr16(uint8_t *rdram, uint32_t at, uint16_t v) { std::memcpy(rdram + (at & 0x1FFFFFFu), &v, 2); }
    bool ourParts() { return arcadeOn() && ps2xGraphics().arcade.debris && g_ps2xPuffs.load(std::memory_order_relaxed); }
    bool inRam(uint32_t at) { return at >= 0x100000u && at < 0x2000000u; }

    void startPart(uint8_t *rdram, Part &q, uint32_t o, bool hull, float reach, uint32_t k, uint32_t count)
    {
        const uint32_t seed = s_step * 16u + k, all = count * kPuffs;
        const bool wing = !hull && reach > 1.0f;
        q = Part{};
        q.object = o;
        q.last = rdV(rdram, o + 0x60u);
        if (hull)
            q.size = 5.5f, q.burns = 1000.0f, q.lasts = 200.0f, q.room = all / 2u;
        else if (wing)
            q.size = 3.6f, q.burns = 150.0f + 120.0f * chance(seed), q.lasts = 75.0f, q.room = all / 7u;
        else if (k % 5u == 3u)
            q.size = 2.4f, q.burns = 50.0f + 90.0f * chance(seed), q.lasts = 34.0f, q.room = all / 15u;
        // End over end, and a little round its length.
        const float turn = (hull ? 0.028f : 0.05f) * (0.7f + 0.6f * chance(seed + 7u));
        q.spin = add(scale(rdV(rdram, o + 0x30u), turn * (chance(seed + 1u) < 0.5f ? -1.0f : 1.0f)), scale(rdV(rdram, o + 0x50u), turn * 1.4f * (chance(seed + 2u) - 0.5f)));
    }
    void stepPart(uint8_t *rdram, Part &q)
    {
        const uint32_t o = q.object, flags = ls_dev::rd32(rdram, o);
        ++q.steps;
        while (!q.puffs.empty() && static_cast<float>(q.steps - q.puffs.front().born) >= q.lasts)
            q.puffs.pop_front();
        if ((flags & 0x80000000u) != 0u)
        {
            if (flags == 0x80000000u) // still not drawn, but the game would take its smoke away at once
                wr32(rdram, o, 0x80000001u);
            q.down = true;
            return;
        }
        const V3 at = rdV(rdram, o + 0x60u), way = add(at, scale(q.last, -1.0f));
        const float far = len(way), left = clampf((q.burns - static_cast<float>(q.steps)) / 60.0f, 0.0f, 1.0f);
        if (q.room > 0u && left > 0.0f && far > 0.01f && far < 60.0f)
        {
            const float apart = std::max(q.size * 0.35f, far * q.lasts / static_cast<float>(q.room));
            float to = apart - q.carry;
            for (; to <= far; to += apart)
            {
                if (q.puffs.size() >= q.room)
                    q.puffs.pop_front();
                q.puffs.push_back({add(q.last, scale(way, to / far)), q.steps, left, static_cast<uint32_t>(q.steps) * 64u + static_cast<uint32_t>(to / apart)});
            }
            q.carry = far - (to - apart);
        }
        q.last = at, q.way = way;
        if (const float a = len(q.spin); a > 1e-5f)
        {
            const float c = std::cos(a), s = std::sin(a);
            const V3 n = scale(q.spin, 1.0f / a);
            for (uint32_t r = 0; r < 3u; ++r)
            {
                const V3 v = rdV(rdram, o + 0x30u + r * 16u), across{n.y * v.z - n.z * v.y, n.z * v.x - n.x * v.z, n.x * v.y - n.y * v.x};
                wrV(rdram, o + 0x30u + r * 16u, add(add(scale(v, c), scale(across, s)), scale(n, dot(n, v) * (1.0f - c))));
            }
        }
    }
    void listPuffs(const uint8_t *rdram, uint32_t slot)
    {
        const V3 eye = rdV(rdram, aCamPos);
        const auto away = [&](V3 p) { return len(add(p, scale(eye, -1.0f))); };
        std::vector<std::pair<float, Part *>> order;
        for (Part &q : s_parts[slot])
            if (q.object != 0u && !q.puffs.empty())
            {
                q.flames = q.down ? 0u : 6u;
                const float front = away(q.puffs.back().at), back = away(q.puffs.front().at);
                if (std::fabs(front - back) > 3.0f)
                    q.towards = front < back;
                order.emplace_back(-away(q.puffs[q.puffs.size() / 2u].at), &q);
            }
        std::stable_sort(order.begin(), order.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
        auto &list = s_puffList[slot];
        list.clear();
        for (const auto &[far, part] : order)
            for (size_t n = 0, all = part->puffs.size() + part->flames; n < all; ++n)
            {
                const size_t m = part->towards ? n : all - 1u - n;
                Puff p;
                if (m < part->puffs.size())
                    p = part->puffs[m];
                else // from the newest puff to where the part is drawn
                    p = {add(part->last, scale(part->way, static_cast<float>(m - part->puffs.size() + 1u) / static_cast<float>(part->flames))), part->steps, part->puffs.back().much, static_cast<uint32_t>(m - part->puffs.size())};
                const float age = clampf(static_cast<float>(part->steps - p.born) / part->lasts, 0.0f, 1.0f), one = chance(p.seed);
                const float size = part->size * (0.75f + 0.5f * one) * (0.6f + 2.2f * std::sqrt(age));
                const float cover = 0.8f * p.much * clampf((1.0f - age) / 0.8f, 0.0f, 1.0f);
                const float drift = part->size * 1.2f * age;
                const V3 at = add(p.at, {(one - 0.5f) * drift, -drift, (chance(p.seed + 5u) - 0.5f) * drift}); // it spreads and rises (y points down)
                std::array<uint32_t, 12> e{};
                const float place[4] = {at.x, at.y, at.z, size / kPuffMetres};
                std::memcpy(e.data(), place, 16);
                e[4] = 10u + static_cast<uint32_t>(200.0f * age), e[5] = 3u, e[6] = static_cast<uint32_t>(128.0f * p.much), e[7] = static_cast<uint32_t>(128.0f * cover);
                e[8] = static_cast<uint32_t>(chance(p.seed + 9u) * 255.0f);
                list.push_back(e);
            }
        if (crashBusy(slot)) // the player's own: with what is thrown up and burns, all in one order
        {
            const size_t room = kPuffs * kParts;
            std::vector<std::array<uint32_t, 12>> more;
            crashPuffs(slot, more);
            if (list.size() + more.size() > room)
                list.erase(list.begin(), list.begin() + static_cast<std::ptrdiff_t>(std::min(list.size(), list.size() + more.size() - room)));
            list.insert(list.end(), more.begin(), more.end());
            const auto far = [&](const std::array<uint32_t, 12> &e) {
                float q[3];
                std::memcpy(q, e.data(), 12);
                return away({q[0], q[1], q[2]});
            };
            std::stable_sort(list.begin(), list.end(), [&](const auto &a, const auto &b) { return far(a) > far(b); });
        }
    }
    // Once a step.
    void parts(uint8_t *rdram)
    {
        for (uint32_t slot = 0; slot < kSlots; ++slot)
        {
            const uint32_t count = std::min(ls_dev::rd32(rdram, aPartCount + slot * 4u), kParts);
            const bool fresh = count != 0u && ls_dev::rd32(rdram, aPartAge + slot * 4u) < 3u;
            uint32_t hull = kParts;
            float reach[kParts] = {};
            for (uint32_t k = 0; k < count; ++k)
                if (const uint32_t o = ls_dev::rd32(rdram, aPartObject + slot * 64u + k * 4u); inRam(o))
                    if (const uint32_t mesh = ls_dev::rd32(rdram, o + 0xD4u); inRam(mesh))
                        if (reach[k] = rdF(rdram, mesh + 0x1Cu); hull == kParts || reach[k] > reach[hull])
                            hull = k;
            for (uint32_t k = 0; k < kParts; ++k)
            {
                Part &q = s_parts[slot][k];
                const uint32_t o = k < count ? ls_dev::rd32(rdram, aPartObject + slot * 64u + k * 4u) : 0u;
                if (!inRam(o) || !ourParts())
                {
                    if (q.object != 0u)
                        q = Part{};
                    continue;
                }
                if (q.object != o || (fresh && q.steps > 6))
                {
                    if (!fresh) // switched on in the middle of a fall
                        continue;
                    startPart(rdram, q, o, k == hull, reach[k], k, count);
                }
                wr16(rdram, aPartLife + slot * 32u + k * 2u, 0x600u); // its list of puffs is in use as long as the wreck
                if (ls_dev::rd32(rdram, gp - 0x5D50u) == 0u)
                    stepPart(rdram, q);
            }
        }
    }

    // Whose string of puffs lies there, if its smoke is ours.
    bool ourString(const uint8_t *rdram, uint32_t list, uint32_t &slot, uint32_t &k)
    {
        const uint32_t from = list - ls_dev::rd32(rdram, gp - 0x6484u);
        slot = from / 0x9C00u, k = from % 0x9C00u / 0x9C0u;
        return slot < kSlots && k < kParts && s_parts[slot][k].object != 0u && ourParts();
    }
    // bakuhaSpriteColorSub(puffs, change, 52): the game lets a string of puffs grow older, every second step. Ours are written by hookString.
    void hookPuffs(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        uint32_t slot, k;
        if (ctx->pc == fnPuffs && GPR_U32(ctx, 31) == raPuffs && ourString(rdram, GPR_U32(ctx, 4), slot, k))
            ctx->pc = GPR_U32(ctx, 31);
        else
            s_origPuffs(rdram, ctx, rt);
    }
    // ---- fires of destroyed targets ----
    // The game keeps up to 128 (firebakuha_set, fire_set): in use, place and size, steps left (-1 = for ever, as on bases; else 400 or 480), and whose they are
    // (-1 = nobody's: the flames on the chimneys of a refinery). There was never any smoke over them. Now a dark column rises, drifts and gets thin. Those
    // with a time are on ships that sink (missions 1 and 3): their time is right, no longer. Its puffs lie in free places of the game's own list of 1000 smokes while that is drawn. All from
    // numbers that depend on the time alone, so nothing flickers.
    constexpr uint32_t aFireOn = 0x005B5B90u, aFirePlace = 0x005B6790u, aFireLeft = 0x005B7990u, aFireWhose = 0x005B8590u, raSmokes = 0x00124F18u, kFires = 128u, kSmokes = 1000u;
    constexpr int kPuffEvery = 18, kPuffLasts = 900;
    constexpr float kFlareTimes = 1.8f;
    struct Fire
    {
        V3 at{};
        float size = 0.0f;
        int steps = -1; // since it began, -1 = none
        int ended = -1; // when it went out, -1 = it burns
    } s_fires[kFires];
    float s_grown[kFires] = {}; // 0 = its target is only damaged, 1 = destroyed; -1 = no fire
    std::vector<uint32_t> s_smokesUsed; // places in the game's list that hold ours
    void firesOut(); // a flight begins
    void stepFires(uint8_t *rdram)
    {
        static uint32_t seen = 0;
        if (std::exchange(seen, s_step) == s_step)
            return;
        for (uint32_t k = 0; k < kFires; ++k)
        {
            Fire &f = s_fires[k];
            // The flames on chimneys (missions 8 and 15) were as wide as the mouth and not higher: now a tall flame that stands in it.
            if (const uint32_t mission = ls_dev::rd32(rdram, gp - 0x64F0u); (mission == 8u || mission == 15u) && ls_dev::rd32(rdram, aFireOn + k * 0x18u) != 0u && static_cast<int>(ls_dev::rd32(rdram, aFireWhose + k * 4u)) == -1)
            {
                static float s_flare[kFires] = {}; // ours: any other size is the game's own
                const uint32_t place = aFirePlace + k * 32u;
                if (const float size = rdF(rdram, place + 12u); size != s_flare[k] && size > 0.0f)
                {
                    s_flare[k] = size * kFlareTimes;
                    wrF(rdram, place + 12u, s_flare[k]);
                    wrF(rdram, place + 4u, rdF(rdram, place + 4u) - size * kPuffMetres * (0.36f * (kFlareTimes - 1.0f) - 0.10f)); // its foot stays, a little lower: in the mouth
                }
            }
            // The burning city of mission 10: twenty equal torches, three times as high as the houses, without smoke. Now each its own size, its foot where it was, and with smoke.
            const bool city = ls_dev::rd32(rdram, gp - 0x64F0u) == 10u && ls_dev::rd32(rdram, aFireOn + k * 0x18u) != 0u && static_cast<int>(ls_dev::rd32(rdram, aFireWhose + k * 4u)) == -1;
            if (city)
            {
                static float s_cityFire[kFires] = {}; // ours: any other size is the game's own
                const uint32_t place = aFirePlace + k * 32u;
                if (const float size = rdF(rdram, place + 12u); size != s_cityFire[k] && size > 0.0f)
                {
                    const float times = 0.42f + 0.30f * chance(k * 7u + 3u);
                    s_cityFire[k] = size * times;
                    wrF(rdram, place + 12u, s_cityFire[k]);
                    wrF(rdram, place + 4u, rdF(rdram, place + 4u) + size * kPuffMetres * 0.36f * (1.0f - times));
                }
            }
            const bool burns = city || (ls_dev::rd32(rdram, aFireOn + k * 0x18u) != 0u && static_cast<int>(ls_dev::rd32(rdram, aFireWhose + k * 4u)) >= 0);
            if (burns)
            {
                const uint32_t place = aFirePlace + k * 32u;
                if (f.steps < 0 || f.ended >= 0) // a new one
                {
                    f = Fire{};
                    f.steps = city ? kPuffLasts : 0; // the city has long been burning: its smoke stands from the start
                    const int left = static_cast<int>(ls_dev::rd32(rdram, aFireLeft + k * 4u));
                    if (static const bool log = std::getenv("PS2X_FLIGHT_LOG") != nullptr; log)
                        std::fprintf(stderr, "[fires] %u at %.0f %.0f %.0f size %.2f, %d steps, of %d\n", k, rdF(rdram, place), rdF(rdram, place + 4u), rdF(rdram, place + 8u), rdF(rdram, place + 12u), left, static_cast<int>(ls_dev::rd32(rdram, aFireWhose + k * 4u)));
                }
                f.at = rdV(rdram, place), f.size = rdF(rdram, place + 12u); // some are on ships
            }
            else if (f.steps >= 0 && f.ended < 0)
                f.ended = f.steps;
            if (f.steps >= 0)
                ++f.steps;
            if (f.ended >= 0 && f.steps > f.ended + kPuffLasts)
                f.steps = f.ended = -1;
        }
    }
    void takeSmokes(uint8_t *rdram, uint32_t list) // ours out of the game's list again
    {
        for (const uint32_t i : s_smokesUsed)
            wr32(rdram, list + i * 0x30u + 0x1Cu, 0u);
        s_smokesUsed.clear();
    }
    // Mission 15: steam out of the vents of the big base (entotuSmokeDispM15). The game's were plain white puffs without the light of the place: grey in a red world, and
    // only one now and then. Now a plume over each, green 7 as over the chimneys of mission 8. A destroyed one gets thin and ends.
    constexpr uint32_t fnVents = 0x001232A0u, aVents = 0x002EC310u, kVents = 16u;
    constexpr int kSteamEvery = 16, kSteamLasts = 560;
    int64_t s_ventEnd[kVents] = {}; // the step it was destroyed, 0 = not
    V3 s_ventAt[kVents] = {};
    PS2Runtime::RecompiledFunction s_origVents = nullptr;
    void hookVents(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        if (ctx->pc == fnVents && ourParts())
            ctx->pc = GPR_U32(ctx, 31);
        else
            s_origVents(rdram, ctx, rt);
    }
    void firesOut()
    {
        std::fill(std::begin(s_fires), std::end(s_fires), Fire{});
        std::fill(std::begin(s_grown), std::end(s_grown), -1.0f);
        std::fill(std::begin(s_ventAt), std::end(s_ventAt), V3{});
        std::fill(std::begin(s_ventEnd), std::end(s_ventEnd), 0);
    }
    void listSteam(uint8_t *rdram, const V3 &eye, std::vector<std::pair<float, std::array<uint32_t, 12>>> &all)
    {
        if (ls_dev::rd32(rdram, gp - 0x64F0u) != 15u)
            return;
        const int64_t now = s_step;
        for (uint32_t k = 0, vents = std::min(ls_dev::rd32(rdram, gp - 0x6480u), kVents); k < vents; ++k)
        {
            const uint32_t object = ls_dev::rd32(rdram, aVents + k * 4u);
            if (object != 0u && (ls_dev::rd32(rdram, object) & 0xBFFFFFFFu) == 0u)
                s_ventAt[k] = rdV(rdram, object + 0x120u), s_ventEnd[k] = 0;
            else if (s_ventEnd[k] == 0)
                s_ventEnd[k] = std::max<int64_t>(now, 1);
            const int64_t last = s_ventEnd[k] != 0 ? std::min(s_ventEnd[k], now) : now;
            if ((s_ventAt[k].x == 0.0f && s_ventAt[k].z == 0.0f) || now - last > kSteamLasts)
                continue;
            for (int64_t n = std::max<int64_t>(0, now - kSteamLasts + k * 5) / kSteamEvery; n * kSteamEvery + k * 5 <= last; ++n)
            {
                const int old = static_cast<int>(now - n * kSteamEvery - k * 5);
                const float age = static_cast<float>(old) / static_cast<float>(kSteamLasts), t = static_cast<float>(old) / 60.0f;
                if (age >= 1.0f || old < 0)
                    continue;
                const uint32_t seed = 0x40000u + k * 65536u + static_cast<uint32_t>(n & 8191) * 8u;
                const float one = chance(seed), round = chance(seed + 1u) * 6.2832f, out = 17.0f * chance(seed + 2u);
                const float up = (30.0f + 10.0f * one) * (1.0f - std::exp(-0.13f * t)) / 0.13f, drift = 0.45f * t * t + 0.8f * t; // fast at the mouth, then the wind takes it
                const V3 at = add(s_ventAt[k], {std::cos(round) * out * (1.0f + age) + drift, 6.0f - up, std::sin(round) * out * (1.0f + age) + drift * 0.35f});
                const float size = (58.0f + 20.0f * one) * (0.75f + 1.9f * std::pow(age, 0.7f));
                const float cover = 0.55f * clampf(static_cast<float>(old) / 30.0f, 0.0f, 1.0f) * std::pow(1.0f - age, 1.2f);
                std::array<uint32_t, 12> e{};
                const float place[4] = {at.x, at.y, at.z, size / kPuffMetres};
                std::memcpy(e.data(), place, 16);
                e[4] = 10u + static_cast<uint32_t>(200.0f * age), e[5] = 7u, e[7] = static_cast<uint32_t>(128.0f * cover);
                e[8] = static_cast<uint32_t>(chance(seed + 3u) * 255.0f);
                if (e[7] != 0u)
                    all.emplace_back(-len(add(at, scale(eye, -1.0f))), e);
            }
        }
    }
    void putSmokes(uint8_t *rdram, uint32_t list)
    {
        const V3 eye = rdV(rdram, aCamPos);
        std::vector<std::pair<float, std::array<uint32_t, 12>>> all;
        std::vector<std::pair<float, uint32_t>> near;
        // The twenty fires of mission 10's city stand so close that a thousand puffs lay over one another: 26 pictures a second in the middle of them. There every
        // other fire has a column, of fewer and larger puffs, and those right before the eye thin out.
        const bool city = ls_dev::rd32(rdram, gp - 0x64F0u) == 10u;
        const int every = city ? 50 : kPuffEvery;
        for (uint32_t k = 0; k < kFires; ++k)
            if (s_fires[k].steps >= 0 && !ps2xTestVar("PS2X_TEST_NO_SMOKE") && !(city && static_cast<int>(ls_dev::rd32(rdram, aFireWhose + k * 4u)) == -1 && k % 2u != 0u))
                near.emplace_back(len(add(s_fires[k].at, scale(eye, -1.0f))), k);
        std::sort(near.begin(), near.end());
        if (near.size() > 19u) // more than there is room for: the nearest
            near.resize(19u);
        for (const auto &[away, k] : near)
        {
            const Fire &f = s_fires[k];
            const int stops = f.ended >= 0 ? f.ended : f.steps;
            const float grown = clampf(s_grown[k], 0.0f, 1.0f); // over a damaged target it is thinner
            const float wide = clampf(f.size * 22.0f, 13.0f, 62.0f) * (0.45f + 0.55f * grown);
            for (int n = std::max(0, (f.steps - kPuffLasts) / every); n * every <= stops; ++n)
            {
                const int old = f.steps - n * every;
                const float age = static_cast<float>(old) / static_cast<float>(kPuffLasts);
                if (age >= 1.0f)
                    continue;
                const uint32_t seed = (k + 1u) * 4096u + static_cast<uint32_t>(n) * 8u;
                const float t = static_cast<float>(old) / 60.0f, one = chance(seed), round = chance(seed + 1u) * 6.2832f, out = wide * 0.4f * chance(seed + 2u);
                const float up = (0.55f + 0.011f * wide) * (17.0f + 5.0f * one) * (1.0f - std::exp(-0.10f * t)) / 0.10f, drift = 0.24f * t * t + 0.8f * t; // it slows down above, and the wind takes it
                const V3 at = add(f.at, {std::cos(round) * out + drift, -wide * 0.35f - up, std::sin(round) * out + drift * 0.35f});
                const float size = wide * (0.8f + 0.35f * one) * (0.7f + 2.0f * std::sqrt(age)) * (city ? 1.2f : 1.0f);
                const float before = city ? clampf((len(add(at, scale(eye, -1.0f))) - size * 0.7f) / (size * 0.9f), 0.0f, 1.0f) : 1.0f;
                const float ends = f.ended < 0 ? 1.0f : clampf(1.0f - static_cast<float>(f.steps - f.ended) / static_cast<float>(kPuffLasts), 0.0f, 1.0f); // out: it gets thin
                const float cover = 0.78f * clampf(static_cast<float>(old) / 25.0f, 0.0f, 1.0f) * clampf((1.0f - age) / 0.75f, 0.0f, 1.0f) * (0.25f + 0.75f * ends) * before * (0.75f + 0.25f * grown);
                std::array<uint32_t, 12> e{};
                const float place[4] = {at.x, at.y, at.z, size / kPuffMetres};
                std::memcpy(e.data(), place, 16);
                e[4] = 10u + static_cast<uint32_t>(200.0f * age), e[5] = 6u, e[6] = static_cast<uint32_t>(70.0f * ends), e[7] = static_cast<uint32_t>(128.0f * cover);
                e[8] = static_cast<uint32_t>(chance(seed + 3u) * 255.0f);
                if (e[7] != 0u)
                    all.emplace_back(-len(add(at, scale(eye, -1.0f))), e);
            }
        }
        listSteam(rdram, eye, all);
        std::stable_sort(all.begin(), all.end(), [](const auto &a, const auto &b) { return a.first < b.first; }); // the farthest first
        size_t n = 0;
        for (uint32_t i = 0; i < kSmokes && n < all.size(); ++i)
            if (static_cast<int>(ls_dev::rd32(rdram, list + i * 0x30u + 0x1Cu)) <= 0)
            {
                std::memcpy(rdram + ((list + i * 0x30u) & 0x1FFFFFFu), all[n++].second.data(), 0x24);
                s_smokesUsed.push_back(i);
            }
    }

    // Mission 4: the spray of the waterfalls is in the same list, and the game draws it itself, glowing. Ours in it were laid on with their marks as colours: pink.
    constexpr uint32_t raFoam = 0x001267B8u;
    bool s_foamNow = false;
    uint32_t s_foamStep = 0u; // when it last did

    // GsSortRotPolySprite(string, display list): draws one, every step.
    // The corners of all turned sprites, 64 turns of 90/64 degrees, as the game keeps them (setSpriteVert). It divides all four corners by the distance of the first, so they
    // must lie square to the view. In the crash of the player's plane the camera is ours and moves, but the game's corners keep the tilt from before: fire and smoke
    // shrank to flat streaks where the ground rises. Here they are made anew for the camera this picture is drawn with.
    void faceCamera(uint8_t *rdram)
    {
        const V3 right = rdV(rdram, 0x3D5B20u), down = rdV(rdram, 0x3D5B30u), look = rdV(rdram, 0x3D5B40u);
        const V3 seen{rdF(rdram, 0x2E2E4Cu), rdF(rdram, 0x2E2E5Cu), rdF(rdram, 0x2E2E6Cu)}; // the distance's row of the matrix the sprites go through
        if (len(add(seen, scale(look, -1.0f))) > 0.02f)
            return; // the small picture of the target: it has a camera of its own
        for (uint32_t r = 0; r < 64u; ++r)
        {
            const float turn = static_cast<float>(r) * 6.2831853f / 256.0f, c = std::cos(turn), s = std::sin(turn);
            for (uint32_t k = 0; k < 4u; ++k)
            {
                const float x = k & 1u ? 16.0f : -16.0f, y = k & 2u ? 16.0f : -16.0f;
                wrV(rdram, 0x2E3380u + (r * 4u + k) * 16u, add(scale(right, x * c - y * s), scale(down, x * s + y * c)));
            }
        }
    }
    constexpr uint32_t fnString = 0x001870D8u, raString = 0x00125710u;
    PS2Runtime::RecompiledFunction s_origString = nullptr;
    void hookString(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        uint32_t slot, k;
        const uint32_t string = GPR_U32(ctx, 4);
        if (ctx->pc == fnString && GPR_U32(ctx, 31) == raSmokes)
        {
            const uint32_t list = ls_dev::rd32(rdram, string + 0xCu);
            takeSmokes(rdram, list);
            if (ourParts() && !s_foamNow)
            {
                stepFires(rdram);
                putSmokes(rdram, list);
            }
        }
        if (ctx->pc == fnString && GPR_U32(ctx, 31) == raString)
            if (const uint32_t list = ls_dev::rd32(rdram, string + 0xCu); ourString(rdram, list, slot, k))
            {
                bool first = true;
                for (uint32_t before = 0; before < k; ++before)
                    first = first && s_parts[slot][before].object == 0u;
                if (first)
                    listPuffs(rdram, slot);
                const auto &all = s_puffList[slot];
                if (crashBusy(slot))
                    faceCamera(rdram);
                for (uint32_t i = 0; i < kPuffs; ++i)
                {
                    const size_t n = k * kPuffs + i;
                    static constexpr std::array<uint32_t, 12> kNone{};
                    std::memcpy(rdram + ((list + i * 0x30u) & 0x1FFFFFFu), n < all.size() ? all[n].data() : kNone.data(), 0x24);
                }
                wr32(rdram, string, kPuffs);
                wr32(rdram, string + 4u, 0u); // drawn from the first on
            }
        s_origString(rdram, ctx, rt);
    }

    // smoke_anim: lets the game's smokes grow older. Not ours: they are taken out before.
    constexpr uint32_t fnSmokes = 0x00124DE0u, aSmokes = 0x002EC590u;
    PS2Runtime::RecompiledFunction s_origSmokes = nullptr;
    void hookSmokes(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        if (ctx->pc == fnSmokes)
        {
            takeSmokes(rdram, aSmokes);
            if (GPR_U32(ctx, 31) == raFoam)
                s_foamNow = true, s_foamStep = s_step;
        }
        s_origSmokes(rdram, ctx, rt);
        if (ctx->pc == raFoam)
            s_foamNow = false;
    }
    // A target that is only damaged (the guns of the fortress in mission 20) has a fire too, but the game drew no flames for it: only our smoke hung over it, high up and lit orange by
    // flames that were not there. While the game draws, such a fire gets flames of half the size that stand lower, on the target; when it is destroyed they grow in a second and a half.
    constexpr uint32_t fnFires = 0x00124F38u, aFireFrom = 0x005B7B90u, aFireOff = 0x005B7D90u, aFireFlames = 0x005B8990u;
    constexpr float kHurtFlames = 0.5f;
    PS2Runtime::RecompiledFunction s_origFires = nullptr;
    void hookFires(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        if (ctx->pc != fnFires || !ourParts())
        {
            s_origFires(rdram, ctx, rt);
            return;
        }
        struct Was
        {
            uint32_t k, at;
            float up, size;
            uint32_t flames;
        };
        static uint32_t seen = 0;
        const bool step = std::exchange(seen, s_step) != s_step;
        std::vector<Was> was;
        for (uint32_t k = 0; k < kFires; ++k)
        {
            float &grown = s_grown[k];
            if (ls_dev::rd32(rdram, aFireOn + k * 0x18u) == 0u || static_cast<int>(ls_dev::rd32(rdram, aFireWhose + k * 4u)) < 0)
            {
                grown = -1.0f;
                continue;
            }
            const uint32_t flames = ls_dev::rd32(rdram, aFireFlames + k * 4u);
            if (grown < 0.0f)
                grown = flames != 0u ? 1.0f : 0.0f;
            else if (flames != 0u && step)
                grown = std::min(1.0f, grown + 1.0f / 90.0f);
            if (grown >= 1.0f)
                continue;
            const uint32_t at = ls_dev::rd32(rdram, aFireFrom + k * 4u) != 0u ? aFireOff + k * 16u : aFirePlace + k * 32u; // it goes with its target, or stands
            const Was w{k, at, rdF(rdram, at + 4u), rdF(rdram, at + 12u), flames};
            was.push_back(w);
            const float times = kHurtFlames + (1.0f - kHurtFlames) * grown;
            wrF(rdram, at + 4u, w.up + w.size * kPuffMetres * 0.36f * (1.0f - times));
            wrF(rdram, at + 12u, w.size * times);
            wr32(rdram, aFireFlames + k * 4u, 1u);
        }
        s_origFires(rdram, ctx, rt);
        for (const Was &w : was)
            wrF(rdram, w.at + 4u, w.up), wrF(rdram, w.at + 12u, w.size), wr32(rdram, aFireFlames + w.k * 4u, w.flames);
    }
    // The first thing bakuha_anim does is to set the blend of all smoke. Its list of smokes is drawn after that in five missions only; here in all with a fire.
    // Mission 15: a volcano throws up 1000 sparks (volcanoDraw), all of one size and one dark red, as squares. Their colour and size are never written again by the game,
    // so here each gets its own size and cools while it flies: yellow, orange, red, dark. Green 8 is their mark: red says how hot, and the renderer (ember) makes them round and gives the colour.
    constexpr uint32_t fnVolcano = 0x0013BFF8u, fnSprites = 0x00186B38u, aSparks = 0x003FEA70u, aSparkFlight = 0x004067E0u, kSparks = 1000u;
    PS2Runtime::RecompiledFunction s_origVolcano = nullptr, s_origSprites = nullptr;
    void hookVolcano(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        // PS2X_TEST_VOLCANO=<0..4>: that one is always active.
        if (const char *const test = ps2xTestVar("PS2X_TEST_VOLCANO"); test && ctx->pc == fnVolcano && static_cast<int>(ls_dev::rd32(rdram, gp - 0x5AACu)) < 0)
            wr32(rdram, gp - 0x5CB4u, static_cast<uint32_t>(std::atoi(test))), wr32(rdram, gp - 0x5AACu, 900u), wr32(rdram, gp - 0x5AB0u, 0u);
        s_origVolcano(rdram, ctx, rt);
    }
    void hookSprites(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        if (ctx->pc == fnSprites && GPR_U32(ctx, 4) == aSparks && ls_dev::rd32(rdram, gp - 0x64F0u) == 15u && ourParts()) // the snow of mission 19 has the same list
            for (uint32_t k = 0; k < kSparks; ++k)
            {
                const uint32_t e = aSparks + 0x20u + k * 0x20u;
                const float age = clampf(rdF(rdram, aSparkFlight + k * 16u + 12u) / 100.0f + 1.0f, 0.0f, 1.0f); // it flies 100 steps
                const float heat = clampf(1.15f - age * (0.75f + 0.5f * chance(k * 3u + 7u)), 0.0f, 1.0f), big = chance(k * 3u + 8u);
                const float size = 1.9f * (0.45f + 1.0f * big * big * big) * (0.65f + 0.35f * heat); // with the glow round it
                std::memcpy(rdram + e + 0xCu, &size, 4);
                wr32(rdram, e + 0x10u, 40u + static_cast<uint32_t>(200.0f * heat)), wr32(rdram, e + 0x14u, 8u), wr32(rdram, e + 0x18u, 0u);
            }
        s_origSprites(rdram, ctx, rt);
    }
    // PS2X_TEST_WINDOW=<object>: the small picture at the bottom right stays on that one, as if it were locked. (cameraEyeSet)
    constexpr uint32_t fnEyeSet = 0x0012B298u;
    PS2Runtime::RecompiledFunction s_origEyeSet = nullptr;
    void hookEyeSet(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        if (const char *const test = ps2xTestVar("PS2X_TEST_WINDOW"); test && ctx->pc == fnEyeSet)
        {
            const uint32_t who = static_cast<uint32_t>(std::atoi(test)), object = ls_dev::rd32(rdram, gp - 0x5C28u) + who * 0x130u;
            wr32(rdram, gp - 0x6478u, 1u), wr32(rdram, gp - 0x6474u, who), wr32(rdram, gp - 0x5B80u, 0x0031E30Cu);
            static uint32_t was = 1u;
            if (const uint32_t flags = ls_dev::rd32(rdram, object); std::exchange(was, flags) != flags)
                std::fprintf(stderr, "[window] object %u flags %x\n", who, flags);
        }
        // A locked plane that somebody else shot down: the game went on showing its empty place in the sky, with its name. Half a second after, our own plane, as without a lock.
        if (ctx->pc == fnEyeSet && ls_dev::rd32(rdram, gp - 0x6478u) == 1u)
            if (const uint32_t who = ls_dev::rd32(rdram, gp - 0x6474u); who < 0x30u && (ls_dev::rd32(rdram, ls_dev::rd32(rdram, gp - 0x62E0u) + who * 0x160u + 0x24u) & 0xFFFFu) == 0u &&
                                                                        (ls_dev::rd32(rdram, ls_dev::rd32(rdram, gp - 0x5C28u) + who * 0x130u) & 0xBFFFFFFFu) > 30u)
                wr32(rdram, gp - 0x6478u, 0u);
        s_origEyeSet(rdram, ctx, rt);
    }
    // GsSortRotPolySpriteFog0 and Fog1(string, display list): the steam over the chimneys of a refinery (entotuSmokeDisp): 32 puffs, each takes the place of the next every 16 steps.
    // Their cover went down in jumps, their picture is 32 dots wide and they were white at night too. Now each has the age that goes with its place.
    constexpr uint32_t fnSteam = 0x00122A08u, fnSteam1 = 0x00122E58u, aSteam = 0x005E8E70u, kSteams = 32u;
    PS2Runtime::RecompiledFunction s_origSteam = nullptr, s_origSteam1 = nullptr;
    void hookSteam(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        const bool second = ctx->pc == fnSteam1;
        if ((second || ctx->pc == fnSteam) && GPR_U32(ctx, 4) == aSteam && ourParts())
            for (uint32_t k = 0, list = ls_dev::rd32(rdram, aSteam + 0xCu); k < kSteams; ++k)
            {
                const float age = std::min(1.0f, (static_cast<float>(k) + static_cast<float>(ls_dev::rd32(rdram, gp - 0x5D04u) & 15u) / 16.0f) / 20.0f);
                const float cover = 0.62f * clampf(age / 0.04f, 0.0f, 1.0f) * std::pow(1.0f - age, 1.3f);
                const uint32_t e = list + k * 0x30u;
                wr32(rdram, e + 0x10u, 10u + static_cast<uint32_t>(200.0f * age)), wr32(rdram, e + 0x14u, 7u), wr32(rdram, e + 0x18u, 0u), wr32(rdram, e + 0x1Cu, static_cast<uint32_t>(128.0f * cover));
            }
        (second ? s_origSteam1 : s_origSteam)(rdram, ctx, rt);
    }
    constexpr uint32_t fnBlend = 0x001082C8u, raBlend = 0x00124F7Cu;
    PS2Runtime::RecompiledFunction s_origBlend = nullptr;
    void hookBlend(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        const bool ours = ctx->pc == fnBlend && GPR_U32(ctx, 31) == raBlend && ls_dev::rd32(rdram, GPR_U32(ctx, 29) + 0x60u) == 0u;
        s_origBlend(rdram, ctx, rt);
        if (!ours || ctx->pc != raBlend || !ourParts())
            return;
        if (const uint32_t mission = ls_dev::rd32(rdram, gp - 0x64F0u); mission == 5u || mission == 7u || mission == 15u || mission == 18u || mission == 19u)
            return; // the game does it itself
        stepFires(rdram);
        if (std::any_of(std::begin(s_fires), std::end(s_fires), [](const Fire &f) { return f.steps >= 0; }))
        {
            // The spray has its own turn: left in here too it would be drawn twice, and grow old twice as fast.
            std::vector<uint8_t> spray;
            uint8_t *const list = rdram + (aSmokes & 0x1FFFFFFu);
            if (s_foamStep != 0u && s_step - s_foamStep <= 5u)
            {
                takeSmokes(rdram, aSmokes);
                spray.assign(list, list + kSmokes * 0x30u);
                for (uint32_t k = 0; k < kSmokes; ++k)
                    wr32(rdram, aSmokes + k * 0x30u + 0x1Cu, 0u);
            }
            call(rdram, ctx, rt, fnSmokes, {});
            if (!spray.empty())
            {
                std::memcpy(list, spray.data(), spray.size());
                s_smokesUsed.clear();
            }
        }
    }

    // ---- tests ----
    void hit(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt, uint32_t target, uint32_t by, uint32_t part)
    {
        const uint8_t was = rdram[aShot + 0x4Du];
        // The bullet's way: from the left, a little from above, 3 m before the middle of the plane.
        const V3 at = add(rdV(rdram, object(rdram, target) + 0x20u), scale(rdV(rdram, object(rdram, target) + 0x50u), 3.0f));
        const V3 way[3] = {{0.0f, 0.0f, -1.0f}, {-0.3f, 0.954f, 0.0f}, {0.954f, 0.3f, 0.0f}};
        for (uint32_t k = 0; k < 3u; ++k)
            wrV(rdram, 0x003E4DA0u + k * 16u, way[k]);
        wrV(rdram, 0x003E4DD0u, at);
        wrF(rdram, record(rdram, target) + 0xF8u + part * 4u, std::max(rdF(rdram, record(rdram, target) + 0xF8u + part * 4u), 12.0f)); // hit before
        rdram[aShot + 0x4Du] = static_cast<uint8_t>(part);
        call(rdram, ctx, rt, fnDamage, {record(rdram, target), by, 0x1Fu, record(rdram, by)});
        rdram[aShot + 0x4Du] = was;
        std::fprintf(stderr, "[testhit] step %u plane %u part %u by %u: damage %.1f, off %u %u, share %.2f\n", s_step, target, part, by, rdF(rdram, record(rdram, target) + 0xF8u + part * 4u), ls_dev::rd32(rdram, gp - 0x5D40u), ls_dev::rd32(rdram, gp - 0x5D38u), rdF(rdram, aDamageShare));
    }
    // Here, after the bullets' turn, every plane stands where it is drawn; damageCheck's parts of a wreck start from there.
    PS2Runtime::RecompiledFunction s_origWorldSound = nullptr;
    void hookWorldSound(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        const uint32_t me = ls_dev::rd32(rdram, aHumanId);
        // PS2X_MOVE_LOG=1: how far each plane and the camera went since the player's plane had its turn in this step (vapour::kOthersAhead).
        if (static const bool log = std::getenv("PS2X_MOVE_LOG") != nullptr; log && s_step % 30u == 0u)
            for (uint32_t id = 0; id < kPlanes; ++id)
                if (s_tracks[id].steps > 10)
                {
                    const V3 v = s_tracks[id].speed, went = add(rdV(rdram, object(rdram, id) + 0x20u), scale(s_tracks[id].at, -1.0f));
                    std::fprintf(stderr, "[move] step %u plane %u%s: %.3f of a step\n", s_step, id, id == me ? " (me)" : "", dot(went, v) * 60.0f / std::max(dot(v, v), 1.0f));
                }
        if (const char *const test = ps2xTestVar("PS2X_TEST_SHOTDOWN"); test)
        {
            static int seen = -1;
            int who = 0, when = 0;
            std::sscanf(test, "%d,%d", &who, &when);
            const char *const close = ps2xTestVar("PS2X_TEST_SHOTDOWN_NEAR"); // only once it is so near
            const bool here = close == nullptr || (who >= 0 && who < static_cast<int>(kPlanes) && s_tracks[who].steps > 5 && len(add(s_tracks[who].at, scale(rdV(rdram, aCamPos), -1.0f))) < std::atof(close));
            if (here && seen != who && static_cast<int>(s_step) >= when && who >= 0 && who < static_cast<int>(kPlanes) && alive(rdram, static_cast<uint32_t>(who)))
            {
                seen = who;
                wrF(rdram, record(rdram, static_cast<uint32_t>(who)) + 0xFCu, 100.0f);
                hit(rdram, ctx, rt, static_cast<uint32_t>(who), me, 1u);
                std::fprintf(stderr, "[shotdown] plane %d, flags now %x\n", who, ls_dev::rd32(rdram, object(rdram, static_cast<uint32_t>(who))));
            }
        }
        s_origWorldSound(rdram, ctx, rt);
    }

    void tests(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        const uint32_t me = ls_dev::rd32(rdram, aHumanId);
        static int n = 0;
        ++n;
        // PS2X_TEST_SOUNDS=<number>,<number>...: these sounds of the game (first column of the table at 0x3CA958), two seconds each, with "[sound]" at each start.
        if (static const char *const list = std::getenv("PS2X_TEST_SOUNDS"); list && n % 120 == 30)
        {
            static const char *next = list;
            constexpr uint32_t place = kFirstPlace + 8u;
            call(rdram, ctx, rt, fnSoundOff, {place});
            if (*next)
            {
                const uint32_t sound = static_cast<uint32_t>(std::strtoul(next, const_cast<char **>(&next), 10));
                next += *next == ',';
                call(rdram, ctx, rt, fnSoundOn, {place, sound, 60u, 0x7Fu, 0x2000u, 0x7Fu, 64u});
                std::fprintf(stderr, "[sound] %u\n", sound);
            }
        }
        if (static const char *const level = std::getenv("PS2X_TEST_LEVEL"); level) // difficulty: 0 easy, 1, 2 the hardest
            wr32(rdram, gp - 0x64E8u, static_cast<uint32_t>(std::atoi(level)));
        // PS2X_TEST_HITME=<steps>[,<first>]: every so many steps a bullet of an enemy on the ground hits the player, one part after the other, by the game's own damageCheck.
        // PS2X_TEST_SHOTDOWN=<plane>,<steps>: that plane is shot down by the player so long after the start.
        if (static const char *const test = std::getenv("PS2X_TEST_HITME"); test && me < kPlanes)
        {
            static int every = 0, first = 600, count = 0;
            if (every == 0)
                std::sscanf(test, "%d,%d", &every, &first);
            if (n >= first && every > 0 && n % every == 0)
            {
                uint32_t rec = ls_dev::rd32(rdram, aObjectInfo); // a tank, ship or base: 7 points a bullet
                for (int guard = 0; rec != 0u && guard < 1024 && !(rdS16(rdram, rec) >= 0 && groundEnemy(rdram, rec)); ++guard)
                    rec = ls_dev::rd32(rdram, rec + 0x138u);
                if (rec != 0u)
                    hit(rdram, ctx, rt, me, static_cast<uint32_t>(rdS16(rdram, rec)), static_cast<uint32_t>(count++ % 12) + 1u);
            }
        }
        if (static const bool war = std::getenv("PS2X_TEST_WAR") != nullptr; war && me < kPlanes) // but the player never falls
            for (uint32_t k = 0; k < 13u; ++k)
                wrF(rdram, record(rdram, me) + 0xF8u + k * 4u, std::min(rdF(rdram, record(rdram, me) + 0xF8u + k * 4u), 30.0f));
        aimsCheck();
        if (static const bool log = std::getenv("PS2X_PIECES_LOG") != nullptr; log && n % 5 == 0) // the parts of destroyed planes (barabara2)
            for (uint32_t slot = 0; slot < 8u; ++slot)
                if (const int count = static_cast<int>(ls_dev::rd32(rdram, 0x2EAB40u + slot * 4u)); count > 0 && count <= 16)
                    for (int k = 0; k < count; ++k)
                        if (const uint32_t piece = ls_dev::rd32(rdram, 0x2EABE0u + slot * 64u + k * 4u); piece != 0u)
                        {
                            const V3 q = rdV(rdram, piece + 0x60u), c = rdV(rdram, aCamPos);
                            std::fprintf(stderr, "[piece] step %d slot %u part %d of %d at %x flags %x life %d age %u place %.1f %.1f %.1f from the camera %.0f, size %.1f\n", n, slot, k, count, piece, ls_dev::rd32(rdram, piece), rdS16(rdram, 0x2EADE0u + slot * 32u + k * 2u), ls_dev::rd32(rdram, 0x2EAB20u + slot * 4u), q.x, q.y, q.z, len(add(q, scale(c, -1.0f))), rdF(rdram, ls_dev::rd32(rdram, piece + 0xD4u) + 0x1Cu));
                        }
        if (static const bool log = std::getenv("PS2X_HIT_LOG") != nullptr; log && n % 60 == 0)
        {
            for (int who = 0; who < 2; ++who)
                std::fprintf(stderr, "[aims] %s: off by less than 10 m %d, 25 m %d, 60 m %d, more %d\n", who ? "ours" : "game", s_aimed[who][0], s_aimed[who][1], s_aimed[who][2], s_aimed[who][3]);
            std::fprintf(stderr, "[guns] shots at me %d, held back %d; bullets passed within 10 m %d, 25 m %d, 60 m %d, farther %d\n", s_gunCount.shots, s_gunCount.held, s_passes[0], s_passes[1], s_passes[2], s_passes[3]);
        }
    }

    // Once per step of the player's plane.
    void step(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        track(rdram);
        tests(rdram, ctx, rt);
        sounds(rdram, ctx, rt);
        parts(rdram);
        if (static const bool log = std::getenv("PS2X_PIECES_LOG") != nullptr; log && s_step == 60u)
            for (uint32_t c = 0; c < 4u; ++c)
                std::fprintf(stderr, "[quad] %.2f %.2f %.2f %.2f\n", rdF(rdram, 0x2E3380u + c * 16u), rdF(rdram, 0x2E3384u + c * 16u), rdF(rdram, 0x2E3388u + c * 16u), rdF(rdram, 0x2E338Cu + c * 16u));
    }

    void apply(PS2Runtime &rt)
    {
        const auto hook = [&](uint32_t at, PS2Runtime::RecompiledFunction &orig, PS2Runtime::RecompiledFunction ours) {
            if ((orig = rt.lookupFunction(at)) != nullptr)
                rt.replaceFunction(at, ours);
        };
        hook(fnPlaneDamage, s_origPlaneDamage, &hookPlaneDamage);
        hook(fnPush, s_origPush, &hookPush);
        hook(fnTurnGun, s_origTurnGun, &hookTurnGun);
        hook(fnFixedGun, s_origFixedGun, &hookFixedGun);
        hook(fnShoot, s_origShoot, &hookShoot);
        hook(fnLine, s_origLine, &hookLine);
        hook(fnPuffs, s_origPuffs, &hookPuffs);
        hook(fnString, s_origString, &hookString);
        hook(fnSmokes, s_origSmokes, &hookSmokes);
        hook(fnBlend, s_origBlend, &hookBlend);
        hook(fnFires, s_origFires, &hookFires);
        hook(fnVolcano, s_origVolcano, &hookVolcano);
        hook(fnSprites, s_origSprites, &hookSprites);
        hook(fnEyeSet, s_origEyeSet, &hookEyeSet);
        hook(fnVents, s_origVents, &hookVents);
        hook(fnSteam, s_origSteam, &hookSteam);
        hook(fnSteam1, s_origSteam1, &hookSteam);
        if (std::getenv("PS2X_REMOTE") != nullptr)
            hook(0x00186400u, s_origWorldSound, &hookWorldSound); // envSndCtrl
    }
}
void dogfightStep(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt) { dogfight::step(rdram, ctx, rt); }
void dogfightIdle(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt) { dogfight::soundsIdle(rdram, ctx, rt); }
