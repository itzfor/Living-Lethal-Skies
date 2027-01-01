// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
#include "runtime/gs/gs_texture_pack.h"

#include "raylib.h"
#include "ps2_keys.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <future>
#include <map>
#include "ps2_places.h"
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace
{

    struct Picture
    {
        uint32_t w = 0, h = 0;
        std::vector<uint32_t> texels;
    };
    // The HUD's pictures are read at start and stay. The others (32 MB for a plane's skin) are read when the game first draws
    // the original, and let go once they are on the graphics card.
    struct Source
    {
        std::string name;
        std::shared_future<std::shared_ptr<const Picture>> data;
        bool missing = false;
    };
    std::atomic<uint32_t> g_loaded{0};
    struct Area
    {
        Source *source;
        uint32_t sx, sy, px, py, x, y, w, h; // scale; place in the picture and in the game's texture, in the game's texels
        uint64_t print, middle; // fingerprints of the whole area and of its middle row
        bool world;
    };
    // The ground: ground/<map>.bin (textures/make_ground.py) has all 1600 tiles of a map, 64 x 64 texels each, enlarged 4 times
    // with 256 colours a tile. The file of the map being flown (100 to 200 MB) is held in memory, so no tile has to wait.
    struct GroundFile
    {
        std::string name;
        std::shared_future<std::shared_ptr<const std::vector<uint8_t>>> data;
        bool missing = false; // only its tiles are known (loadGroundPrints)
    };
    struct GroundTile
    {
        uint32_t file, alpha; // alpha 0xFFFFFFFF: an alpha plane follows the picture
        uint64_t middle, place;
        uint32_t index; // row * 40 + column on the map
    };
    constexpr uint32_t kGroundSize = 64u, kGroundScale = 4u, kGroundLarge = kGroundSize * kGroundScale;
    // menu.txt, pictures.txt: whole pictures. The game draws them in pieces (GSPicture).
    struct MenuPicture
    {
        Source *source;
        uint32_t scale, px, py, w, h; // place in the file and size, in the game's texels
        uint64_t middle;
        int sign = -1; // one of Pack::signs
    };
    struct MenuSeen // both empty: no remastered picture
    {
        const MenuPicture *picture = nullptr;
        std::shared_ptr<const Picture> text;
        int signs = -1; // a text with the sign of a button in it, drawn for this kind of buttons
    };
    // The letters of the menus' texts (textures/make_font.py). The game writes a line into a picture of its own.
    constexpr uint32_t kLetterW = 16u, kLetterH = 22u, kTextScale = 4u;
    struct Letter
    {
        uint32_t code, first, end, weight; // columns [first, end) are not empty
        uint8_t shades[kLetterH][kLetterW];
    };
    struct Pack
    {
        std::map<std::string, Source> pictures;
        std::vector<Area> areas;
        std::vector<GroundFile> ground;
        std::unordered_multimap<uint64_t, GroundTile> groundTiles; // by the fingerprint of the original
        size_t groundLoaded = ~size_t{0};
        std::unordered_multimap<uint64_t, MenuPicture> menu; // by the fingerprint of the original
        std::unordered_set<uint64_t> menuMiddles;
        std::vector<std::array<Source *, 3>> signs; // signs.txt: pictures that show a button, for each kind (ps2xButtonSigns)
        Source *signLetters = nullptr;
        std::unordered_map<uint64_t, MenuSeen> menuSeen; // by GSPicture::key
        std::vector<Letter> letters;
        Source *letterSheet = nullptr;
        std::vector<std::shared_ptr<const Picture>> texts;
        std::vector<Source *> menuBig; // big pictures in memory, the last used at the end
        std::vector<Source *> film;    // the pictures of a film that are in memory: the one shown and the next ones
    };

    constexpr uint64_t kSumStart = 0xCBF29CE484222325ull;
    uint64_t sum(const uint32_t *texels, uint32_t count, uint64_t value)
    {
        for (uint32_t i = 0; i < count; ++i)
            for (uint32_t shift = 0; shift < 32u; shift += 8u)
                value = (value ^ ((texels[i] >> shift) & 0xFFu)) * 0x100000001B3ull;
        return value;
    }

    std::shared_ptr<const Picture> loadPicture(std::string name)
    {
        auto picture = std::make_shared<Picture>();
        Picture &p = *picture;
        Image image = LoadImage(ps2x_places::art(name).c_str());
        if (!image.data)
        {
            g_loaded.fetch_add(1u);
            return picture;
        }
        ImageFormat(&image, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
        p.w = static_cast<uint32_t>(image.width);
        p.h = static_cast<uint32_t>(image.height);
        const uint32_t *data = static_cast<const uint32_t *>(image.data);
        p.texels.assign(data, data + static_cast<size_t>(p.w) * p.h);
        UnloadImage(image);
        g_loaded.fetch_add(1u);
        return picture;
    }

    void loadList(Pack &pack, const char *list, bool world)
    {
        FILE *f = std::fopen(ps2x_places::art(list).c_str(), "r");
        if (!f)
        {
            std::fprintf(stderr, "[textures] no %s: original pictures\n", ps2x_places::art(list).c_str());
            return;
        }
        char line[320], name[128];
        size_t count = 0;
        while (std::fgets(line, sizeof(line), f))
        {
            Area a{};
            unsigned long long print = 0, middle = 0;
            if (line[0] == '#' || std::sscanf(line, "%127s %u %u %u %u %u %u %u %u %llx %llx", name, &a.sx, &a.sy, &a.px, &a.py, &a.x, &a.y, &a.w, &a.h, &print, &middle) != 11)
                continue;
            if (a.sx < 1u || a.sx > 8u || a.sy < 1u || a.sy > 8u || a.w < 1u || a.h < 1u || a.w > 1024u || a.h > 1024u || a.px > 1024u || a.py > 1024u || a.x > 1024u || a.y > 1024u)
                continue;
            a.print = print;
            a.middle = middle;
            a.world = world;
            auto it = pack.pictures.find(name);
            if (it == pack.pictures.end())
            {
                it = pack.pictures.emplace(name, Source{name, {}, false}).first;
                if (!world)
                    it->second.data = std::async(std::launch::async, loadPicture, it->second.name).share();
            }
            a.source = &it->second;
            pack.areas.push_back(a);
            ++count;
        }
        std::fclose(f);
        std::fprintf(stderr, "[textures] %zu remastered areas from %s\n", count, ps2x_places::art(list).c_str());
    }

    // The tiles of the maps that have no HD ground (textures/ground_prints.py): the camera is found by them, and the land's light, shadows and water.
    void loadGroundPrints(Pack &pack)
    {
        FILE *f = std::fopen(ps2x_places::art("ground_prints.bin").c_str(), "rb");
        if (!f)
            return;
        struct { char magic[4]; uint32_t maps; } head{};
        const size_t there = pack.ground.size();
        if (std::fread(&head, sizeof(head), 1, f) == 1 && std::memcmp(head.magic, "GPR1", 4) == 0)
            for (uint32_t m = 0; m < head.maps && m < 64u; ++m)
            {
                uint32_t map[2]; // number, tiles
                if (std::fread(map, sizeof(map), 1, f) != 1 || map[1] > 1600u * 8u)
                    break;
                std::vector<std::array<uint64_t, 2>> prints(map[1]);
                prints.resize(std::fread(prints.data(), sizeof(prints[0]), prints.size(), f));
                char name[32];
                std::snprintf(name, sizeof(name), "map%02u.bin", map[0] % 100u);
                if (std::any_of(pack.ground.begin(), pack.ground.begin() + static_cast<std::ptrdiff_t>(there), [&](const GroundFile &g) { return g.name.ends_with(name); }))
                    continue;
                for (size_t k = 0; k < prints.size(); ++k)
                    pack.groundTiles.emplace(prints[k][0], GroundTile{static_cast<uint32_t>(pack.ground.size()), 0u, prints[k][1], 0u, static_cast<uint32_t>(k % 1600u)});
                pack.ground.push_back({name, {}, true});
            }
        std::fclose(f);
        std::fprintf(stderr, "[textures] %zu maps with the original ground\n", pack.ground.size() - there);
    }

    void loadGroundLists(Pack &pack)
    {
        const std::string folder = ps2x_places::made("ground");
        if (!DirectoryExists(folder.c_str()))
            return loadGroundPrints(pack);
        FilePathList files = LoadDirectoryFilesEx(folder.c_str(), ".bin", false);
        for (unsigned int i = 0; i < files.count; ++i)
        {
            FILE *f = std::fopen(files.paths[i], "rb");
            if (!f)
                continue;
            struct { char magic[4]; uint32_t tiles, sets; } head{};
            struct Entry { uint64_t whole, middle, place; uint32_t alpha, zero; };
            static_assert(sizeof(Entry) == 32);
            std::vector<Entry> entries;
            if (std::fread(&head, sizeof(head), 1, f) == 1 && std::memcmp(head.magic, "GRD1", 4) == 0 && head.tiles <= 1600u && head.sets <= 8u)
            {
                entries.resize(static_cast<size_t>(head.tiles) * head.sets);
                entries.resize(std::fread(entries.data(), sizeof(Entry), entries.size(), f));
            }
            std::fclose(f);
            for (size_t k = 0; k < entries.size(); ++k)
            {
                const Entry &e = entries[k];
                pack.groundTiles.emplace(e.whole, GroundTile{static_cast<uint32_t>(pack.ground.size()), e.alpha, e.middle, e.place,
                                                             static_cast<uint32_t>(k % 1600u)});
            }
            pack.ground.push_back({files.paths[i], {}});
        }
        UnloadDirectoryFiles(files);
        std::fprintf(stderr, "[textures] ground of %zu maps\n", pack.ground.size());
        loadGroundPrints(pack);
    }

    std::shared_ptr<const std::vector<uint8_t>> loadGround(std::string name)
    {
        auto data = std::make_shared<std::vector<uint8_t>>();
        if (FILE *f = std::fopen(name.c_str(), "rb"))
        {
            std::fseek(f, 0, SEEK_END);
            const long size = std::ftell(f);
            std::fseek(f, 0, SEEK_SET);
            data->resize(size > 0 ? static_cast<size_t>(size) : 0u);
            data->resize(std::fread(data->data(), 1, data->size(), f));
            std::fclose(f);
        }
        std::fprintf(stderr, "[textures] %s read\n", name.c_str());
        g_loaded.fetch_add(1u);
        return data;
    }

    bool applyGround(Pack &pack, const uint32_t *texels, std::vector<uint32_t> &out, gs_texture_pack::Result &result)
    {
        if (pack.groundTiles.empty())
            return false;
        const auto range = pack.groundTiles.equal_range(sum(texels, kGroundSize * kGroundSize, kSumStart));
        const GroundTile *tile = nullptr;
        for (auto it = range.first; it != range.second; ++it)
            if (!tile || it->second.file == pack.groundLoaded) // the same tile in several maps: the one of the map in use
                tile = &it->second;
        if (!tile || sum(texels + kGroundSize * (kGroundSize / 2u), kGroundSize, kSumStart) != tile->middle)
            return false;
        GroundFile &file = pack.ground[tile->file];
        if (file.missing)
        {
            if (pack.groundLoaded != tile->file && pack.groundLoaded < pack.ground.size())
                pack.ground[pack.groundLoaded].data = {};
            pack.groundLoaded = tile->file;
            return false;
        }
        if (!file.data.valid())
        {
            if (pack.groundLoaded < pack.ground.size())
                pack.ground[pack.groundLoaded].data = {}; // the map flown before
            pack.groundLoaded = tile->file;
            file.data = std::async(std::launch::async, loadGround, file.name).share();
        }
        if (file.data.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        {
            result.waiting = true;
            return false;
        }
        const std::vector<uint8_t> &data = *file.data.get();
        constexpr size_t kTexels = static_cast<size_t>(kGroundLarge) * kGroundLarge;
        const bool plane = tile->alpha == 0xFFFFFFFFu;
        if (tile->place + 1024u + kTexels * (plane ? 2u : 1u) > data.size())
            return false;
        uint32_t colours[256];
        std::memcpy(colours, data.data() + tile->place, sizeof(colours));
        for (uint32_t &c : colours)
            c = (c & 0xFFFFFFu) | (plane ? 0u : tile->alpha << 24u);
        const uint8_t *index = data.data() + tile->place + 1024u;
        out.resize(kTexels);
        for (size_t i = 0; i < kTexels; ++i)
            out[i] = colours[index[i]];
        if (plane)
            for (size_t i = 0; i < kTexels; ++i)
                out[i] |= static_cast<uint32_t>(index[kTexels + i]) << 24u;
        result.w = result.h = kGroundLarge;
        result.texels = out.data();
        return true;
    }

    // The original texels sx * sy times as many: whole texels, or smoothly when it is drawn with bilinear filtering.
    // fn(from, to) over n rows, by several threads: a sheet of the city held the picture up for 25 ms.
    template <typename F>
    void byRows(uint32_t n, const F &fn)
    {
        const uint32_t parts = n < 256u ? 1u : 6u;
        std::vector<std::future<void>> others;
        for (uint32_t i = 1; i < parts; ++i)
            others.push_back(std::async(std::launch::async, [&fn, n, parts, i] { fn(n * i / parts, n * (i + 1u) / parts); }));
        fn(0u, n / parts);
        for (auto &o : others)
            o.get();
    }

    void enlargeOriginal(const uint32_t *texels, uint32_t width, uint32_t height, uint32_t sx, uint32_t sy, bool smooth, std::vector<uint32_t> &out)
    {
        const uint32_t outW = width * sx, outH = height * sy;
        out.resize(static_cast<size_t>(outW) * outH);
        if (!smooth)
        {
            for (uint32_t y = 0; y < height; ++y)
            {
                uint32_t *row = out.data() + static_cast<size_t>(y) * sy * outW;
                for (uint32_t x = 0; x < width; ++x)
                    std::fill_n(row + x * sx, sx, texels[static_cast<size_t>(y) * width + x]);
                for (uint32_t i = 1; i < sy; ++i)
                    std::copy_n(row, outW, row + static_cast<size_t>(i) * outW);
            }
        }
        else
        {
            // Bilinear in whole numbers (weights of 256), two channels at a time: a sheet becomes 2 million texels.
            auto place = [](uint32_t i, uint32_t scale, uint32_t size, uint32_t &a, uint32_t &b, uint32_t &k) {
                const float f = std::clamp((static_cast<float>(i) + 0.5f) / static_cast<float>(scale) - 0.5f, 0.0f, static_cast<float>(size - 1u));
                a = static_cast<uint32_t>(f);
                b = std::min(a + 1u, size - 1u);
                k = static_cast<uint32_t>((f - static_cast<float>(a)) * 256.0f + 0.5f);
            };
            auto mix = [](uint32_t a, uint32_t b, uint32_t k) {
                const uint32_t rb = (((a & 0x00FF00FFu) * (256u - k) + (b & 0x00FF00FFu) * k) >> 8u) & 0x00FF00FFu;
                const uint32_t ga = (((a >> 8u) & 0x00FF00FFu) * (256u - k) + ((b >> 8u) & 0x00FF00FFu) * k) & 0xFF00FF00u;
                return rb | ga;
            };
            std::vector<uint32_t> xa(outW), xb(outW), kx(outW);
            for (uint32_t x = 0; x < outW; ++x)
                place(x, sx, width, xa[x], xb[x], kx[x]);
            byRows(outH, [&](uint32_t from, uint32_t to) {
            std::vector<uint32_t> line(width);
            for (uint32_t y = from; y < to; ++y)
            {
                uint32_t ya, yb, ky;
                place(y, sy, height, ya, yb, ky);
                for (uint32_t x = 0; x < width; ++x)
                    line[x] = mix(texels[static_cast<size_t>(ya) * width + x], texels[static_cast<size_t>(yb) * width + x], ky);
                uint32_t *row = out.data() + static_cast<size_t>(y) * outW;
                for (uint32_t x = 0; x < outW; ++x)
                    row[x] = mix(line[xa[x]], line[xb[x]], kx[x]);
            }
            });
        }
    }

    void loadMenuList(Pack &pack, const char *list)
    {
        FILE *f = std::fopen(ps2x_places::art(list).c_str(), "r");
        if (!f)
            return;
        char line[320], name[128];
        size_t count = 0;
        while (std::fgets(line, sizeof(line), f))
        {
            MenuPicture m{};
            unsigned long long print = 0, middle = 0;
            if (line[0] == '#' || std::sscanf(line, "%127s %u %u %u %u %u %llx %llx", name, &m.scale, &m.px, &m.py, &m.w, &m.h, &print, &middle) != 8 || m.scale < 1u || m.scale > 8u ||
                m.w < 1u || m.h < 1u || m.w > 1024u || m.h > 1024u || m.px > 4096u || m.py > 4096u)
                continue;
            m.middle = middle;
            m.source = &pack.pictures.emplace(name, Source{name, {}, false}).first->second;
            pack.menu.emplace(print, m);
            pack.menuMiddles.insert(middle);
            ++count;
        }
        std::fclose(f);
        // The writing and the signs of all menus are in a few sheets: read at start, they stay in memory.
        for (auto &kv : pack.pictures)
            if (kv.first.rfind("menu/sheet", 0) == 0 && !kv.second.data.valid())
                kv.second.data = std::async(std::launch::async, loadPicture, kv.first).share();
        std::fprintf(stderr, "[textures] %zu remastered pictures from %s\n", count, ps2x_places::art(list).c_str());
    }

    void loadLetters(Pack &pack)
    {
        FILE *f = std::fopen(ps2x_places::art("menu/font.bin").c_str(), "rb");
        if (!f)
            return;
        FILE *cross = std::fopen(ps2x_places::art("signs/cross.bin").c_str(), "rb"); // one more: the cross of the messages (textures/make_signs.py)
        for (uint32_t code = 0; code <= 256u; ++code)
        {
            Letter l{code < 256u ? code : 0xD7u, kLetterW, 0u, 0u, {}};
            FILE *const from = code < 256u ? f : cross;
            if (!from || std::fread(l.shades, sizeof(l.shades), 1, from) != 1)
                break;
            for (uint32_t y = 0; y < kLetterH; ++y)
                for (uint32_t x = 0; x < kLetterW; ++x)
                    if (l.shades[y][x])
                    {
                        l.first = std::min(l.first, x);
                        l.end = std::max(l.end, x + 1u);
                        ++l.weight;
                    }
            if (l.weight)
                pack.letters.push_back(l);
        }
        if (cross)
            std::fclose(cross);
        std::fclose(f);
        std::stable_sort(pack.letters.begin(), pack.letters.end(), [](const Letter &a, const Letter &b) { return a.weight > b.weight; });
        pack.letterSheet = &pack.pictures.emplace("menu/sheet_font.png", Source{"menu/sheet_font.png", {}, false}).first->second;
        pack.letterSheet->data = std::async(std::launch::async, loadPicture, pack.letterSheet->name).share();
    }

    // A line of text in one colour: every letter in it is found by its shape and drawn from the enlarged ones. Null when anything
    // in the picture is not a letter.
    std::shared_ptr<const Picture> drawText(Pack &pack, const uint32_t *texels, uint32_t width, bool &waiting, int &signs)
    {
        static const uint8_t kShades[16] = {0, 17, 32, 46, 59, 71, 82, 91, 100, 107, 114, 119, 123, 125, 127, 255};
        std::vector<uint8_t> shade(static_cast<size_t>(width) * kLetterH);
        std::vector<uint8_t> filled(width, 0);
        uint32_t colour = 0;
        bool any = false;
        for (uint32_t y = 0; y < kLetterH; ++y)
            for (uint32_t x = 0; x < width; ++x)
            {
                const uint32_t c = texels[static_cast<size_t>(y) * width + x], alpha = c >> 24u;
                if (alpha == 0u)
                    continue;
                const uint8_t *found = std::find(kShades, kShades + 16, static_cast<uint8_t>(alpha));
                if (found == kShades + 16 || (any && (c & 0xFFFFFFu) != colour))
                    return nullptr;
                colour = c & 0xFFFFFFu;
                any = true;
                shade[static_cast<size_t>(y) * width + x] = static_cast<uint8_t>(found - kShades);
                filled[x] = 1;
            }
        if (!any)
            return nullptr;
        if (pack.letterSheet->data.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        {
            waiting = true;
            return nullptr;
        }
        const Picture &sheet = *pack.letterSheet->data.get();
        constexpr uint32_t kCellW = 32u, kCellH = 38u, kEdge = 8u, k = kTextScale;
        if (sheet.w != 16u * kCellW * k || sheet.h != 16u * kCellH * k)
            return nullptr;
        auto picture = std::make_shared<Picture>();
        picture->w = width * k;
        picture->h = kLetterH * k;
        picture->texels.assign(static_cast<size_t>(picture->w) * picture->h, colour);
        std::vector<uint32_t> buttons; // the middles of the crosses in it: "press the x button"
        for (uint32_t x = 0; x < width;)
        {
            if (!filled[x])
            {
                ++x;
                continue;
            }
            const Letter *letter = nullptr;
            for (const Letter &l : pack.letters) // the ones with most texels first, so that an l is not found in a b
            {
                const uint32_t n = std::min(l.end - l.first, width - x); // the last letter can be cut off by the picture's edge
                bool same = true;
                for (uint32_t y = 0; y < kLetterH && same; ++y)
                    same = std::memcmp(&shade[static_cast<size_t>(y) * width + x], &l.shades[y][l.first], n) == 0;
                if (same)
                {
                    letter = &l;
                    break;
                }
            }
            if (!letter)
            {
                static const bool log = std::getenv("PS2X_PICTURE_LOG") != nullptr;
                for (uint32_t y = 0; log && y < kLetterH; ++y)
                {
                    std::string row;
                    for (uint32_t i = x < 10u ? 0u : x - 10u; i < std::min(width, x + 24u); ++i)
                        row += "0123456789abcdef"[shade[static_cast<size_t>(y) * width + i]];
                    std::fprintf(stderr, "[letter] at %u of %u: %s\n", x, width, row.c_str());
                }
                return nullptr;
            }
            if (letter->code == 0xD7u && pack.signLetters)
            {
                buttons.push_back(x + (letter->end - letter->first) / 2u);
                x += letter->end - letter->first;
                continue;
            }
            const uint32_t *cell = sheet.texels.data() + static_cast<size_t>(letter->code / 16u * kCellH + kEdge) * k * sheet.w + (letter->code % 16u * kCellW + kEdge) * k;
            const int32_t left = (static_cast<int32_t>(x) - static_cast<int32_t>(letter->first)) * static_cast<int32_t>(k);
            for (uint32_t y = 0; y < picture->h; ++y)
                for (int32_t i = -static_cast<int32_t>(k); i < static_cast<int32_t>((kLetterW + 1u) * k); ++i)
                {
                    const int32_t at = left + i;
                    if (at < 0 || at >= static_cast<int32_t>(picture->w))
                        continue;
                    uint32_t &to = picture->texels[static_cast<size_t>(y) * picture->w + static_cast<uint32_t>(at)];
                    const uint32_t alpha = std::max(to >> 24u, cell[static_cast<int64_t>(y) * sheet.w + i] >> 24u);
                    to = colour | alpha << 24u;
                }
            x += letter->end - letter->first;
        }
        if (!buttons.empty())
        {
            if (pack.signLetters->data.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
            {
                waiting = true;
                return nullptr;
            }
            const Picture &s = *pack.signLetters->data.get();
            constexpr uint32_t kWide = 24u * k;
            signs = ps2xButtonSigns();
            if (s.w == 3u * kWide && s.h == picture->h)
                for (const uint32_t middle : buttons)
                    for (uint32_t y = 0; y < s.h; ++y)
                        for (uint32_t i = 0; i < kWide; ++i)
                        {
                            const int32_t at = static_cast<int32_t>(middle * k + i) - static_cast<int32_t>(kWide / 2u);
                            if (at < 0 || at >= static_cast<int32_t>(picture->w))
                                continue;
                            uint32_t &to = picture->texels[static_cast<size_t>(y) * picture->w + static_cast<uint32_t>(at)];
                            to = colour | std::max(to >> 24u, s.texels[static_cast<size_t>(y) * s.w + static_cast<uint32_t>(signs) * kWide + i] >> 24u) << 24u;
                        }
        }
        return picture;
    }

    // signs.txt (textures/make_signs.py): which of the game's pictures show a button, each three times: signs/<name>_x.png Xbox, _p PlayStation, _k keyboard.
    void loadSigns(Pack &pack)
    {
        FILE *f = std::fopen(ps2x_places::art("signs.txt").c_str(), "r");
        if (!f)
            return;
        auto source = [&](const std::string &name) {
            Source &s = pack.pictures.emplace(name, Source{name, {}, false}).first->second;
            if (!s.data.valid())
                s.data = std::async(std::launch::async, loadPicture, name).share();
            return &s;
        };
        char line[320], name[64];
        while (std::fgets(line, sizeof(line), f))
        {
            MenuPicture m{};
            unsigned long long print = 0, middle = 0;
            if (line[0] == '#' || std::sscanf(line, "%63s %u %u %llx %llx", name, &m.w, &m.h, &print, &middle) != 5)
                continue;
            std::array<Source *, 3> three;
            for (int i = 0; i < 3; ++i)
                three[i] = source("signs/" + std::string(name) + "_" + "xpk"[i] + ".png");
            m.scale = 4u;
            m.middle = middle;
            m.source = three[0];
            m.sign = static_cast<int>(pack.signs.size());
            pack.signs.push_back(three);
            pack.menu.erase(print); // in place of the one of menu.txt
            pack.menu.emplace(print, m);
            pack.menuMiddles.insert(middle);
        }
        std::fclose(f);
        pack.signLetters = source("signs/letters.png");
        std::fprintf(stderr, "[textures] %zu signs of buttons\n", pack.signs.size());
    }

    // Which HD pictures are not there is known from the start: looked for one by one, each held the original up for some pictures.
    void findMissing(Pack &pack)
    {
        std::unordered_set<std::string> there;
        for (const char *const folder : {"world/", "objects/", "menu/", "films/"})
            for (const std::string &where : {ps2x_places::made(folder), std::string("data/") + folder}) // the second: ours in a clean folder (the fire)
            {
                std::error_code ec;
                for (std::filesystem::directory_iterator at(where, ec), end; !ec && at != end; at.increment(ec))
                    there.insert(folder + at->path().filename().string());
            }
        size_t missing = 0;
        for (auto &kv : pack.pictures)
        {
            const std::string folder = kv.first.substr(0, kv.first.find('/') + 1u);
            if ((folder == "world/" || folder == "objects/" || folder == "menu/" || folder == "films/") && !there.count(kv.first))
                kv.second.missing = true, ++missing;
        }
        std::fprintf(stderr, "[textures] %zu HD pictures, %zu not there: the original ones\n", pack.pictures.size() - missing, missing);
    }

    Pack loadPack()
    {
        Pack pack; // std::map: the areas' pointers stay good when it is moved
        loadList(pack, "hud.txt", false);
        loadList(pack, "world.txt", true);
        loadGroundLists(pack);
        loadMenuList(pack, "menu.txt");
        loadMenuList(pack, "pictures.txt");
        loadMenuList(pack, "films.txt");
        loadMenuList(pack, "credits.txt");
        loadLetters(pack);
        loadSigns(pack);
        findMissing(pack);
        return pack;
    }

    Pack &thePack()
    {
        static Pack pack = loadPack();
        return pack;
    }
}

namespace gs_texture_pack
{
    uint32_t loadedCount() { return g_loaded.load(); }

    // The briefing's films change 15 times a second: the next pictures are read ahead, so that none has to wait.
    static void readAhead(Pack &pack, Source &shown)
    {
        std::vector<Source *> wanted{&shown};
        const std::string start = shown.name.substr(0, shown.name.size() - 7u); // films/<file>_<film>_, without 000.png
        auto add = [&](std::map<std::string, Source>::iterator at, size_t count) {
            for (; count > 0u && at != pack.pictures.end() && at->first.rfind("films/", 0) == 0; ++at, --count)
                if (std::find(wanted.begin(), wanted.end(), &at->second) == wanted.end())
                    wanted.push_back(&at->second);
        };
        add(std::next(pack.pictures.find(shown.name)), 8u);
        if (std::strncmp(wanted.back()->name.c_str(), start.c_str(), start.size()) != 0)
            add(pack.pictures.lower_bound(start), 4u); // the end: it may start again
        std::vector<Source *> late;
        for (Source *s : pack.film)
            if (std::find(wanted.begin(), wanted.end(), s) == wanted.end())
            {
                if (s->data.valid() && s->data.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
                    late.push_back(s); // letting go of it now would wait for it
                else
                    s->data = {};
            }
        for (Source *s : wanted)
            if (!s->data.valid() && !s->missing)
                s->data = std::async(std::launch::async, loadPicture, s->name).share();
        pack.film = std::move(wanted);
        pack.film.insert(pack.film.end(), late.begin(), late.end());
    }

    // One picture under the texture: which remastered one it is, if any; null while it is still being read (then waiting is set).
    static std::shared_ptr<const Picture> findPicture(Pack &pack, const GSHwTexture &texture, const GSPicture &view, MenuPicture &m, bool &waiting)
    {
        auto seen = pack.menuSeen.find(view.key);
        if (seen != pack.menuSeen.end() && seen->second.signs >= 0 && seen->second.signs != ps2xButtonSigns())
        {
            pack.menuSeen.erase(seen); // another kind of buttons since
            seen = pack.menuSeen.end();
        }
        if (seen == pack.menuSeen.end())
        {
            if (pack.menuSeen.size() > 20000u || pack.texts.size() > 200u)
            {
                pack.menuSeen.clear();
                pack.texts.clear();
            }
            static std::vector<uint32_t> whole;
            MenuSeen found;
            whole.resize(static_cast<size_t>(view.w) * view.h);
            texture.pictures->DecodePicture(view, view.h / 2u, 1u, whole.data()); // the middle row tells nearly all others apart
            const uint64_t middle = sum(whole.data(), view.w, kSumStart);
            if (pack.menuMiddles.count(middle))
            {
                texture.pictures->DecodePicture(view, 0u, view.h, whole.data());
                const auto range = pack.menu.equal_range(sum(whole.data(), view.w * view.h, kSumStart));
                for (auto it = range.first; it != range.second; ++it)
                    if (it->second.w == view.w && it->second.h == view.h && it->second.middle == middle)
                        found.picture = &it->second;
            }
            if (!found.picture && view.h == kLetterH && view.w <= 1024u && !pack.letters.empty())
            {
                texture.pictures->DecodePicture(view, 0u, view.h, whole.data());
                if (auto text = drawText(pack, whole.data(), view.w, waiting, found.signs))
                {
                    pack.texts.push_back(std::move(text));
                    found.text = pack.texts.back();
                }
                else if (waiting)
                    return nullptr;
            }
            static const bool log = std::getenv("PS2X_PICTURE_LOG") != nullptr;
            if (log)
                std::fprintf(stderr, "[picture] tbp=0x%x %ux%u: picture at %d,%d %ux%u %s\n", texture.tbp0, texture.width, texture.height, view.x, view.y, view.w, view.h,
                             found.picture ? found.picture->source->name.c_str() : found.text ? "text" : "NOT REMASTERED");
            seen = pack.menuSeen.emplace(view.key, found).first;
        }
        if (seen->second.text)
        {
            m = {nullptr, kTextScale, 0u, 0u, view.w, view.h, 0u, seen->second.signs >= 0 ? 0 : -1};
            return seen->second.text;
        }
        if (!seen->second.picture)
            return nullptr;
        m = *seen->second.picture;
        if (m.sign >= 0)
            m.source = pack.signs[m.sign][ps2xButtonSigns()];
        Source &s = *m.source;
        if (s.missing)
            return nullptr;
        const bool film = s.name.rfind("films/", 0) == 0 && s.name.size() > 13u;
        if (film)
            readAhead(pack, s);
        if (!s.data.valid())
            s.data = std::async(std::launch::async, loadPicture, s.name).share();
        if (s.data.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        {
            waiting = true;
            return nullptr;
        }
        std::shared_ptr<const Picture> p = s.data.get();
        // Stays in memory, as the next piece of it follows soon; only the last few big pictures do.
        if (!film && m.sign < 0 && s.name.rfind("menu/sheet", 0) != 0 && (pack.menuBig.empty() || pack.menuBig.back() != &s))
        {
            std::erase(pack.menuBig, &s);
            pack.menuBig.push_back(&s);
            if (pack.menuBig.size() > 8u)
            {
                pack.menuBig.front()->data = {};
                pack.menuBig.erase(pack.menuBig.begin());
            }
        }
        if ((m.px + m.w) * m.scale > p->w || (m.py + m.h) * m.scale > p->h)
        {
            std::fprintf(stderr, "[textures] %s is missing or too small\n", s.name.c_str());
            s.missing = true;
            return nullptr;
        }
        return p;
    }

    bool applyPicture(const GSHwTexture &texture, const uint32_t *texels, bool smooth, std::vector<uint32_t> &out, Result &result)
    {
        Pack &pack = thePack();
        result = Result{};
        GSPicture views[8];
        const uint32_t count = pack.menu.empty() || !texture.pictures ? 0u : texture.pictures->FindPictures(texture, views, 8u);
        const uint32_t width = texture.width, height = texture.height;
        const int32_t x0 = static_cast<int32_t>(texture.x0), y0 = static_cast<int32_t>(texture.y0);
        uint32_t k = 0;
        for (uint32_t n = 0; n < count; ++n)
        {
            const GSPicture &view = views[n];
            MenuPicture m{};
            const std::shared_ptr<const Picture> keep = findPicture(pack, texture, view, m, result.waiting);
            if (result.waiting)
                return false;
            if (!keep && k == 0u && m.source && m.source->missing)
                result.name = &m.source->name; // known, though its HD picture is not there
            if (!keep || (k != 0u && m.scale != k))
                continue; // one size for the whole texture
            const Picture &p = *keep;
            result.signs = result.signs || m.sign >= 0;
            // The part of the texture the picture covers, in texels of the texture.
            const uint32_t ax = static_cast<uint32_t>(std::max(0, view.x - x0)), ay = static_cast<uint32_t>(std::max(0, view.y - y0));
            const uint32_t bx = std::min(width, static_cast<uint32_t>(view.x + static_cast<int32_t>(view.w) - x0));
            const uint32_t by = std::min(height, static_cast<uint32_t>(view.y + static_cast<int32_t>(view.h) - y0));
            const uint32_t fromX = m.px + static_cast<uint32_t>(x0 + static_cast<int32_t>(ax) - view.x), fromY = m.py + static_cast<uint32_t>(y0 + static_cast<int32_t>(ay) - view.y);
            const bool all = ax == 0u && ay == 0u && bx == width && by == height;
            if (k == 0u)
            {
                k = m.scale;
                result.name = m.source ? &m.source->name : nullptr; // the renderer knows missiles and giant enemies by it (surfaceOf)
                result.w = width * k;
                result.h = height * k;
                const float pw = static_cast<float>(p.w) / static_cast<float>(k), ph = static_cast<float>(p.h) / static_cast<float>(k);
                result.part[0] = (static_cast<float>(m.px) + static_cast<float>(x0 - view.x)) / pw, result.part[1] = (static_cast<float>(m.py) + static_cast<float>(y0 - view.y)) / ph;
                result.part[2] = static_cast<float>(width) / pw, result.part[3] = static_cast<float>(height) / ph;
                if (all && fromX == 0u && p.w == result.w)
                {
                    result.texels = p.texels.data() + static_cast<size_t>(fromY) * k * p.w; // no copy
                    result.keep = keep;
                    return true;
                }
                if (all)
                    out.resize(static_cast<size_t>(result.w) * result.h);
                else
                    enlargeOriginal(texels, width, height, k, k, smooth, out);
            }
            byRows((by - ay) * k, [&](uint32_t from, uint32_t to) {
                for (uint32_t y = from; y < to; ++y)
                    std::copy_n(p.texels.data() + static_cast<size_t>(fromY * k + y) * p.w + fromX * k, (bx - ax) * k,
                                out.data() + static_cast<size_t>(ay * k + y) * result.w + ax * k);
            });
            if (all)
                break;
        }
        result.texels = k ? out.data() : nullptr;
        return k != 0u;
    }

    Pixels readPixels(const std::string &path)
    {
        Pixels p;
        Image image = LoadImage(path.c_str());
        if (!image.data)
            return p;
        ImageFormat(&image, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
        p.w = static_cast<uint32_t>(image.width);
        p.h = static_cast<uint32_t>(image.height);
        const uint32_t *data = static_cast<const uint32_t *>(image.data);
        p.texels.assign(data, data + static_cast<size_t>(p.w) * p.h);
        UnloadImage(image);
        return p;
    }

    bool groundPlace(const uint32_t *texels, uint32_t width, uint32_t height, float &x, float &y, int &map)
    {
        if (width != kGroundSize || height != kGroundSize)
            return false;
        const Pack &pack = thePack();
        const auto range = pack.groundTiles.equal_range(sum(texels, kGroundSize * kGroundSize, kSumStart));
        const GroundTile *tile = nullptr;
        for (auto it = range.first; it != range.second; ++it)
            if (!tile || it->second.file == pack.groundLoaded)
                tile = &it->second;
        if (!tile)
            return false;
        x = static_cast<float>(tile->index % 40u);
        y = static_cast<float>(tile->index / 40u);
        const std::string &name = pack.ground[tile->file].name;
        map = name.size() >= 6u ? std::atoi(name.c_str() + name.size() - 6u) : 0; // .../map02.bin
        return true;
    }

    bool apply(bool hud, bool world, const uint32_t *texels, uint32_t width, uint32_t height, uint32_t x0, uint32_t y0, bool smooth,
               std::vector<uint32_t> &out, Result &result)
    {
        Pack &pack = thePack();
        std::vector<const Area *> found;
        std::vector<std::shared_ptr<const Picture>> pictures; // of the found areas
        result = Result{};
        if (world && width == kGroundSize && height == kGroundSize && x0 == 0u && y0 == 0u && (applyGround(pack, texels, out, result) || result.waiting))
            return !result.waiting;
        for (const Area &a : pack.areas)
        {
            if (!(a.world ? world : hud) || a.x < x0 || a.y < y0 || a.x + a.w > x0 + width || a.y + a.h > y0 + height)
                continue;
            if (!found.empty() && (a.sx != found[0]->sx || a.sy != found[0]->sy))
                continue; // one size for the whole texture
            // The middle row tells nearly every other picture apart; only then the whole area is read.
            const uint32_t *first = texels + static_cast<size_t>(a.y - y0) * width + (a.x - x0);
            if (sum(first + static_cast<size_t>(a.h / 2u) * width, a.w, kSumStart) != a.middle)
                continue;
            uint64_t print = kSumStart;
            for (uint32_t y = 0; y < a.h; ++y)
                print = sum(first + static_cast<size_t>(y) * width, a.w, print);
            if (print != a.print)
                continue;
            Source &s = *a.source;
            const bool whole = a.world && a.w == width && a.h == height;
            if (s.missing)
            {
                result.name = whole ? &s.name : result.name; // the renderer still has to know a plane when its HD picture is not there
                continue;
            }
            if (!s.data.valid())
                s.data = std::async(std::launch::async, loadPicture, s.name).share();
            if (a.world && s.data.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
            {
                result.waiting = true;
                continue;
            }
            std::shared_ptr<const Picture> p = s.data.get();
            if (a.world)
                s.data = {}; // read again if the graphics card's copy is ever thrown away
            if ((a.px + a.w) * a.sx > p->w || (a.py + a.h) * a.sy > p->h)
            {
                std::fprintf(stderr, "[textures] %s is missing or too small\n", s.name.c_str());
                s.missing = true;
                result.name = whole ? &s.name : result.name;
                continue;
            }
            found.push_back(&a);
            if (a.world)
                std::fprintf(stderr, "[textures] %s shown\n", s.name.c_str());
            pictures.push_back(std::move(p));
        }
        if (found.empty())
            return false;
        const uint32_t sx = found[0]->sx, sy = found[0]->sy;
        const uint32_t outW = result.w = width * sx, outH = result.h = height * sy;
        if (found.size() == 1u && found[0]->w == width && found[0]->h == height && pictures[0]->w == outW && pictures[0]->h == outH)
        {
            result.texels = pictures[0]->texels.data(); // the whole picture: no copy
            result.keep = pictures[0];
            result.name = &found[0]->source->name;
            return true;
        }
        enlargeOriginal(texels, width, height, sx, sy, smooth, out);
        for (size_t i = 0; i < found.size(); ++i)
        {
            const Area *a = found[i];
            for (uint32_t y = 0; y < a->h * sy; ++y)
                std::copy_n(pictures[i]->texels.data() + static_cast<size_t>(a->py * sy + y) * pictures[i]->w + a->px * sx, a->w * sx,
                            out.data() + static_cast<size_t>((a->y - y0) * sy + y) * outW + (a->x - x0) * sx);
        }
        result.texels = out.data();
        return true;
    }
}
