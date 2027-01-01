#include "emulator/core/iop_memory.h"
#include "emulator/core/iop_spu2.h"
#include "emulator/core/iop_spu2_pacer.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string_view>
#include <vector>

namespace
{
    using namespace ps2x::iop::detail;

    constexpr uint32_t kSpu = 0x1F900000u;
    constexpr uint32_t kCore1 = 0x400u;

    bool expect(bool condition, std::string_view message)
    {
        if (condition)
            return true;
        std::cerr << "FAIL: " << message << '\n';
        return false;
    }

    // Builds one ADPCM block; nibbles are given in playback order.
    std::vector<uint16_t> adpcmBlock(uint8_t shift, uint8_t filter, uint8_t flags, const std::vector<uint8_t> &nibbles)
    {
        std::vector<uint16_t> block(8u, 0u);
        block[0] = static_cast<uint16_t>((shift & 0x0Fu) | ((filter & 0x07u) << 4u) | (flags << 8u));
        for (size_t i = 0; i < 28u && i < nibbles.size(); ++i)
            block[1u + i / 4u] |= static_cast<uint16_t>((nibbles[i] & 0x0Fu) << ((i & 3u) * 4u));
        return block;
    }

    void writeSpuRam(IopMemory &memory, uint32_t core, uint32_t address, const std::vector<uint16_t> &words)
    {
        const uint32_t base = kSpu + core * kCore1;
        memory.write16(base + 0x1A8u, static_cast<uint16_t>(address >> 16u));
        memory.write16(base + 0x1AAu, static_cast<uint16_t>(address));
        for (const uint16_t word : words)
            memory.write16(base + 0x1ACu, word);
    }

    void setVolume(IopMemory &memory, uint32_t reg, uint16_t value)
    {
        memory.write16(kSpu + reg, value);
        memory.write16(kSpu + reg + 2u, value);
    }

    bool testAdpcmDecode()
    {
        // Shift 12 leaves the raw signed nibble; filter 1 then adds 60/64 of the previous sample.
        const std::vector<uint16_t> raw = adpcmBlock(12u, 0u, 0u, {1u, 7u, 8u, 0xFu});
        int16_t out[28];
        AdpcmHistory history;
        decodeAdpcmBlock(raw.data(), out, history);
        if (!expect(out[0] == 1 && out[1] == 7 && out[2] == -8 && out[3] == -1 && out[4] == 0,
                    "shift 12 / filter 0 should decode signed nibbles unchanged"))
            return false;

        const std::vector<uint16_t> filtered = adpcmBlock(12u, 1u, 0u, {7u, 0u, 0u});
        history = {};
        decodeAdpcmBlock(filtered.data(), out, history);
        if (!expect(out[0] == 7 && out[1] == 7 && out[2] == 7, "filter 1 should carry (prev * 60 + 32) >> 6"))
            return false;

        // Shift 0 puts the nibble in the top bits; the result saturates instead of wrapping.
        const std::vector<uint16_t> loud = adpcmBlock(0u, 4u, 0u, {7u, 7u, 7u});
        history = {};
        decodeAdpcmBlock(loud.data(), out, history);
        return expect(out[0] == 0x7000 && out[1] == 0x7FFF && out[2] == 0x7FFF,
                      "filter 4 on loud input should clamp to 16 bits");
    }

    // Core 1 voice 0 plays a two-block one-shot sample at 1:1 pitch with a near-instant attack.
    void setupOneShotVoice(IopMemory &memory, uint32_t address)
    {
        std::vector<uint16_t> data = adpcmBlock(0u, 0u, 0u, std::vector<uint8_t>(28u, 7u));
        const std::vector<uint16_t> last = adpcmBlock(0u, 0u, 0x01u, std::vector<uint8_t>(28u, 7u));
        data.insert(data.end(), last.begin(), last.end());
        writeSpuRam(memory, 1u, address, data);

        const uint32_t voice = kSpu + kCore1;
        memory.write16(voice + 0x00u, 0x3FFFu); // VOLL
        memory.write16(voice + 0x02u, 0x3FFFu); // VOLR
        memory.write16(voice + 0x04u, 0x1000u); // PITCH 1.0
        memory.write16(voice + 0x06u, 0x000Fu); // ADSR1: fastest linear attack, full sustain level
        memory.write16(voice + 0x08u, 0x1FC0u); // ADSR2: sustain held
        memory.write16(voice + 0x1C0u, static_cast<uint16_t>(address >> 16u));
        memory.write16(voice + 0x1C2u, static_cast<uint16_t>(address));
        memory.write16(voice + 0x188u, 1u); // VMIXL
        memory.write16(voice + 0x190u, 1u); // VMIXR
        memory.write16(voice + 0x198u, 0x0C00u); // MMIX: voices to dry out
        setVolume(memory, 0x788u, 0x3FFFu); // core 1 MVOL
    }

    // The IOP runs in bursts, one per game frame, and its driver acts four times in each. The samples mixed between
    // those moments must be even (a quarter frame each), and the total must follow the real clock at any frame rate.
    bool testPacerSpreadsSound(double gameFps)
    {
        Spu2Pacer pacer;
        constexpr uint64_t kStep = 768u * 16u, kFrameCycles = 614400u; // 50 steps
        const double frameSeconds = 1.0 / gameFps;
        const double wanted = 48000.0 * frameSeconds / 4.0; // per quarter frame
        double total = 0.0, worst = 0.0;
        uint64_t cycles = 0u, nextTick = kFrameCycles / 4u;
        uint32_t sinceTick = 0u;
        for (int frame = 0; frame < 300; ++frame)
        {
            for (uint64_t at = 0; at < kFrameCycles; at += kStep)
            {
                // The burst itself takes 0.5 ms of real time; the rest of the frame passes before it starts.
                const uint32_t mixed = pacer.step(kStep, at == 0u ? frameSeconds - 0.00049 : 0.00001);
                sinceTick += mixed;
                if (frame >= 60)
                    total += mixed;
                cycles += kStep;
                if (cycles < nextTick)
                    continue;
                nextTick += kFrameCycles / 4u;
                if (frame >= 60)
                    worst = std::max(worst, std::abs(sinceTick - wanted));
                sinceTick = 0u;
            }
        }
        const double seconds = 240.0 * frameSeconds;
        return expect(worst < wanted * 0.15, "the driver's steps must be evenly spaced in the sound") &&
               expect(std::abs(total / seconds - 48000.0) < 240.0, "the sound must keep up with the real clock");
    }

    // Reverb with a single echo 0x400 steps (2048 samples) later: a short voice sent only to it comes back once, at that
    // time, and not at all with the effect volume at zero.
    bool testReverbEcho()
    {
        const auto play = [](uint16_t effectVolume)
        {
            IopMemory memory;
            setupOneShotVoice(memory, 0x5000u);
            const uint32_t core = kSpu + kCore1;
            const auto address = [&](uint32_t reg, uint32_t value)
            {
                memory.write16(core + reg, static_cast<uint16_t>(value >> 16u));
                memory.write16(core + reg + 2u, static_cast<uint16_t>(value));
            };
            memory.write16(core + 0x188u, 0u); // no dry voices
            memory.write16(core + 0x190u, 0u);
            memory.write16(core + 0x18Cu, 1u); // voice 0 to the reverb
            memory.write16(core + 0x194u, 1u);
            memory.write16(core + 0x198u, 0x0F00u);
            address(0x2E0u, 0x10000u); // work area 0x10000-0x1FFFF
            memory.write16(core + 0x33Cu, 1u);
            address(0x2E4u, 1u); // all-pass filters as one-step delays
            address(0x2E8u, 1u);
            for (uint32_t side = 0; side < 2u; ++side)
            {
                const uint32_t shift = side * 0x4000u;
                address(0x2ECu + side * 4u, 0x1500u + shift); // written here
                address(0x2F4u + side * 4u, 0x1100u + shift); // heard 0x400 steps later
                address(0x30Cu + side * 4u, 0x2500u + shift);
                address(0x32Cu + side * 4u, 0x3000u + shift);
                address(0x334u + side * 4u, 0x3800u + shift);
            }
            memory.write16(kSpu + 0x79Cu, 0x7FFFu); // IIR: pass the input straight through
            memory.write16(kSpu + 0x79Eu, 0x7FFFu); // first echo at full strength
            memory.write16(kSpu + 0x7ACu, 0x7FFFu); // input left, right
            memory.write16(kSpu + 0x7AEu, 0x7FFFu);
            setVolume(memory, 0x78Cu, effectVolume);
            memory.write16(core + 0x19Au, 0xC080u); // ATTR: reverb writes on
            memory.write16(core + 0x1A0u, 1u);
            std::vector<int16_t> out;
            memory.mixSpu2(4096u, out);
            return out;
        };
        const auto peak = [](const std::vector<int16_t> &out, uint32_t from, uint32_t to)
        {
            int best = 0;
            for (uint32_t i = from * 2u; i < to * 2u; ++i)
                best = std::max(best, std::abs(static_cast<int>(out[i])));
            return best;
        };
        const std::vector<int16_t> silent = play(0u), echo = play(0x7FFFu);
        return expect(peak(silent, 0u, 4096u) == 0, "reverb at zero volume must not be heard") &&
               expect(peak(echo, 0u, 2040u) < 0x200, "the echo must not come early") &&
               expect(peak(echo, 2040u, 2200u) > 0x2800, "the echo must come back after its delay") &&
               expect(peak(echo, 2300u, 4096u) < 0x200, "a single echo must end");
    }

    // A single loud sample must come out spread over its neighbours with the chip's own weights.
    bool testGaussianSmoothing()
    {
        IopMemory memory;
        setupOneShotVoice(memory, 0x5000u);
        std::vector<uint8_t> nibbles(28u, 0u);
        nibbles[14] = 7u; // 0x7000
        writeSpuRam(memory, 1u, 0x5000u, adpcmBlock(0u, 0u, 0u, nibbles));
        writeSpuRam(memory, 1u, 0x5008u, adpcmBlock(0u, 0u, 1u, {}));
        memory.write16(kSpu + kCore1 + 0x1A0u, 1u);
        std::vector<int16_t> out;
        memory.mixSpu2(40u, out);
        size_t top = 0;
        for (size_t i = 0; i < 40u; ++i)
            if (out[i * 2u] > out[top * 2u])
                top = i;
        const auto near = [&](size_t i, int weight) { return std::abs(out[i * 2u] - 0x7000 * weight / 0x8000) <= 8; };
        return expect(top > 1u && near(top, 0x59B3) && near(top - 1u, 0x1307) && near(top + 1u, 0x12C7) && near(top + 2u, 0),
                      "a lone sample must be smoothed with the SPU's Gaussian weights");
    }

    // NON: the voice plays the core's noise instead of its sample. ATTR's clock (shift 10, step 4) gives a new level every
    // 32 samples; each level is the last one doubled plus a parity bit.
    bool testNoise()
    {
        IopMemory memory;
        setupOneShotVoice(memory, 0x5000u);
        writeSpuRam(memory, 1u, 0x5000u, adpcmBlock(0u, 0u, 0x07u, std::vector<uint8_t>(28u, 7u))); // constant, looping
        const uint32_t core = kSpu + kCore1;
        memory.write16(core + 0x184u, 1u);
        memory.write16(core + 0x19Au, 0xE800u);
        memory.write16(core + 0x1A0u, 1u);
        std::vector<int16_t> out;
        memory.mixSpu2(32u * 200u, out);

        std::vector<size_t> changes;
        for (size_t i = 32u * 20u; i < 32u * 200u; ++i)
            if (out[i * 2u] != out[i * 2u - 2u])
                changes.push_back(i);
        if (!expect(changes.size() > 170u, "a noise voice must keep changing level"))
            return false;
        bool steady = true, doubles = true;
        for (size_t k = 1; k < changes.size(); ++k)
        {
            steady = steady && (changes[k] - changes[k - 1u]) % 32u == 0u;
            const int before = out[changes[k] * 2u - 2u], after = out[changes[k] * 2u];
            const int wrapped = static_cast<int16_t>(static_cast<uint16_t>(before * 2));
            if (std::abs(before) < 0x3F00)
                doubles = doubles && std::abs(after - wrapped) <= 16;
        }
        return expect(steady, "the noise clock must follow ATTR") && expect(doubles, "each noise level must be the last one shifted");
    }

    // PMON: voice 1's pitch follows voice 0's output, as sirens and lock alarms use it. Voice 0 holds a steady high
    // level, so voice 1 must play nearly twice as fast and reach its end early.
    bool testPitchModulation()
    {
        const auto endsEarly = [](bool modulated)
        {
            IopMemory memory;
            setupOneShotVoice(memory, 0x5000u);
            // Voice 0 loops a constant 0x7000; voice 1 plays the 56-sample one-shot at 1:1.
            writeSpuRam(memory, 1u, 0x6000u, adpcmBlock(0u, 0u, 0x07u, std::vector<uint8_t>(28u, 7u)));
            const uint32_t core = kSpu + kCore1;
            memory.write16(core + 0x1C0u, 0u);
            memory.write16(core + 0x1C2u, 0x6000u);
            memory.write16(core + 0x10u, 0x3FFFu);
            memory.write16(core + 0x12u, 0x3FFFu);
            memory.write16(core + 0x14u, 0x1000u);
            memory.write16(core + 0x16u, 0x000Fu);
            memory.write16(core + 0x18u, 0x1FC0u);
            memory.write16(core + 0x1CCu, 0u);
            memory.write16(core + 0x1CEu, 0x5000u);
            memory.write16(core + 0x180u, modulated ? 2u : 0u); // PMON voice 1
            memory.write16(core + 0x1A0u, 3u);                  // KON voices 0 and 1
            std::vector<int16_t> out;
            memory.mixSpu2(44u, out);
            return (memory.read16(core + 0x340u) & 2u) != 0u;
        };
        return expect(!endsEarly(false), "without PMON a 56-sample voice must still play after 44 frames") &&
               expect(endsEarly(true), "with PMON a high modulator must speed the next voice up");
    }

    bool testVoicePlaysAndEnds()
    {
        IopMemory memory;
        setupOneShotVoice(memory, 0x5000u);
        memory.write16(kSpu + kCore1 + 0x1A0u, 1u); // KON voice 0

        std::vector<int16_t> out;
        memory.mixSpu2(40u, out);
        const int16_t peak = *std::max_element(out.begin(), out.end());
        if (!expect(peak > 0x3000, "a keyed-on voice should reach the DAC at close to its sample level") ||
            !expect(memory.read16(kSpu + kCore1 + 0x0Au) == 0x7FFFu, "ENVX should report the finished attack") ||
            !expect(memory.read16(kSpu + kCore1 + 0x340u) == 0u, "ENDX must stay clear mid-sample"))
            return false;

        out.clear();
        memory.mixSpu2(40u, out);
        if (!expect((memory.read16(kSpu + kCore1 + 0x340u) & 1u) != 0u, "ENDX should flag the voice after the loop-end block") ||
            !expect(memory.read16(kSpu + kCore1 + 0x0Au) == 0u, "a loop end without repeat silences the voice"))
            return false;
        out.clear();
        memory.mixSpu2(16u, out);
        if (!expect(std::all_of(out.begin(), out.end(), [](int16_t sample)
                                { return sample == 0; }),
                    "a stopped voice must not keep sounding"))
            return false;

        // Core 0 voices reach the DAC only through core 1's external input.
        memory.write16(kSpu + kCore1 + 0x198u, 0x0000u);
        out.clear();
        memory.write16(kSpu + kCore1 + 0x1A0u, 1u);
        memory.mixSpu2(20u, out);
        return expect(std::all_of(out.begin(), out.end(), [](int16_t sample)
                                  { return sample == 0; }),
                      "MMIX gates the voice sum");
    }

    bool testVoiceIrqAndKeyOff()
    {
        IopMemory memory;
        setupOneShotVoice(memory, 0x6000u);
        memory.write16(kSpu + kCore1 + 0x19Cu, 0u);
        memory.write16(kSpu + kCore1 + 0x19Eu, 0x6008u); // IRQA at the second block
        memory.write16(kSpu + kCore1 + 0x19Au, 0x8040u); // ATTR: core on, IRQ enabled
        memory.write16(kSpu + kCore1 + 0x1A0u, 1u);

        std::vector<int16_t> out;
        memory.mixSpu2(20u, out);
        if (!expect(!memory.takeDmaStart().has_value(), "the IRQ must wait for the voice to reach IRQA"))
            return false;
        memory.mixSpu2(20u, out);
        const auto irq = memory.takeDmaStart();
        if (!expect(irq && irq->irq == IopSpu2::kIrq, "reading the IRQA block should raise the SPU2 interrupt") ||
            !expect(memory.read16(kSpu + 0x7C2u) == 8u, "IRQINFO should name core 1") ||
            !expect(memory.read16(kSpu + 0x7C2u) == 0u, "IRQINFO clears once read"))
            return false;

        // Key off releases instead of cutting.
        memory.write16(kSpu + kCore1 + 0x08u, 0x1FC0u | 0x000Au);
        memory.write16(kSpu + kCore1 + 0x1A0u, 1u);
        memory.mixSpu2(10u, out);
        memory.write16(kSpu + kCore1 + 0x1A4u, 1u);
        memory.mixSpu2(1u, out);
        const uint16_t released = memory.read16(kSpu + kCore1 + 0x0Au);
        return expect(released > 0u && released < 0x7FFFu, "KOFF should start a gradual release");
    }

    bool testDmaWritesSoundRam()
    {
        IopMemory memory;
        std::vector<uint8_t> payload(256u);
        for (size_t i = 0; i < payload.size(); ++i)
            payload[i] = static_cast<uint8_t>(i * 3u);
        if (!expect(memory.writeRam(0x40000u, payload.data(), payload.size()), "test payload should fit in IOP RAM"))
            return false;

        memory.write16(kSpu + 0x1A8u, 0x0001u);
        memory.write16(kSpu + 0x1AAu, 0x2345u); // TSA 0x12345
        memory.write32(0x1F8010C0u, 0x40000u); // ch4 MADR
        memory.write32(0x1F8010C4u, (4u << 16u) | 16u); // 4 blocks of 16 words
        memory.write32(0x1F8010C8u, 0x01000201u); // to SPU, start

        const auto irq = memory.takeDmaStart();
        const std::span<uint16_t> ram = memory.spu2().ram();
        return expect(irq && irq->irq == 0x24, "a finished voice transfer should raise the channel 4 IRQ") &&
               expect(ram[0x12345u] == (payload[0] | (payload[1] << 8u)), "DMA should land at TSA") &&
               expect(ram[0x12345u + 127u] == (payload[254] | (payload[255] << 8u)), "DMA should copy the whole BCR size") &&
               expect(memory.read16(kSpu + 0x1AAu) == 0x23C5u, "TSA should advance past the transfer");
    }

    bool testAutoDmaStreamsPcm()
    {
        IopMemory memory;
        // Two 256-frame blocks: left at +1000, right at -1000.
        std::vector<int16_t> pcm(1024u);
        for (size_t block = 0; block < 2u; ++block)
            for (size_t i = 0; i < 256u; ++i)
            {
                pcm[block * 512u + i] = 1000;
                pcm[block * 512u + 256u + i] = -1000;
            }
        if (!expect(memory.writeRam(0x50000u, pcm.data(), pcm.size() * 2u), "PCM should fit in IOP RAM"))
            return false;

        memory.write16(kSpu + 0x1B0u, 1u); // core 0 ADMAS
        memory.write16(kSpu + 0x198u, 0x00C0u); // core 0 MMIX: sound data input to dry out
        memory.write16(kSpu + kCore1 + 0x198u, 0x000Cu); // core 1 MMIX: core 0 to dry out
        setVolume(memory, 0x760u, 0x3FFFu); // core 0 MVOL
        setVolume(memory, 0x76Cu, 0x7FFFu); // core 0 BVOL, plain signed 16-bit unlike MVOL
        setVolume(memory, 0x788u, 0x3FFFu); // core 1 MVOL
        setVolume(memory, 0x790u, 0x7FFFu); // core 1 AVOL

        memory.write32(0x1F8010C0u, 0x50000u);
        memory.write32(0x1F8010C4u, (32u << 16u) | 16u); // 2048 bytes
        memory.write32(0x1F8010C8u, 0x01000201u);
        if (!expect(!memory.takeDmaStart().has_value(), "AutoDMA must not complete before playback drains it") ||
            !expect((memory.read32(0x1F8010C8u) & 0x01000000u) != 0u, "CHCR should stay busy while streaming"))
            return false;

        std::vector<int16_t> out;
        memory.mixSpu2(256u, out);
        if (!expect(out[0] > 900 && out[1] < -900 && out[510] > 900 && out[511] < -900,
                    "streamed PCM should reach both channels through core 1") ||
            !expect(memory.read32(0x1F8010C0u) == 0x50400u, "MADR should advance one block per 256 frames") ||
            !expect(!memory.takeDmaStart().has_value(), "the transfer still has a block left"))
            return false;

        out.clear();
        memory.mixSpu2(256u, out);
        const auto irq = memory.takeDmaStart();
        if (!expect(irq && irq->irq == 0x24, "draining the last block should complete channel 4") ||
            !expect((memory.read32(0x1F8010C8u) & 0x01000000u) == 0u, "CHCR should go idle after the last block"))
            return false;

        out.clear();
        memory.mixSpu2(256u, out);
        if (!expect(std::all_of(out.begin(), out.end(), [](int16_t sample)
                                { return sample == 0; }),
                    "an idle AutoDMA input plays silence"))
            return false;

        // Clearing STR mid-stream aborts it: no more blocks are pulled and no completion is raised.
        memory.write32(0x1F8010C0u, 0x50000u);
        memory.write32(0x1F8010C4u, (32u << 16u) | 16u);
        memory.write32(0x1F8010C8u, 0x01000201u);
        memory.mixSpu2(256u, out);
        memory.write32(0x1F8010C8u, 0x00000201u);
        out.clear();
        memory.mixSpu2(512u, out);
        return expect(!memory.takeDmaStart().has_value(), "an aborted AutoDMA must not complete") &&
               expect(std::all_of(out.begin(), out.end(), [](int16_t sample)
                                  { return sample == 0; }),
                      "an aborted AutoDMA must stop feeding the mix");
    }
}

int main()
{
    if (!testAdpcmDecode() || !testPitchModulation() || !testReverbEcho() || !testGaussianSmoothing() || !testNoise() || !testPacerSpreadsSound(60.0) || !testPacerSpreadsSound(40.0) ||
        !testPacerSpreadsSound(25.0) || !testVoicePlaysAndEnds() || !testVoiceIrqAndKeyOff() || !testDmaWritesSoundRam() ||
        !testAutoDmaStreamsPcm())
        return EXIT_FAILURE;
    std::cout << "ps2xIOP SPU2 tests passed\n";
    return EXIT_SUCCESS;
}
