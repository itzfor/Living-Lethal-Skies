// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
// The English messages of the game that speak of a PlayStation 2 and its memory card, in words for a PC (included by ps2_runtime.cpp, once the program is in memory).
// A message is a table of pointers to its lines, ended by a zero; every line starts with two bytes of 1. The new lines are written over the old ones, so nothing has to move.
// living_skies/tests/messages.py lists them all.
namespace ls_messages
{
    constexpr uint32_t kFirst = 0x00100000u, kLast = 0x00499000u;

    struct Rule
    {
        const char *has;                 // a piece of the old message (its lines joined with /)
        std::vector<const char *> lines; // "=<text>": the old line with this text in it, as it is
    };

    const std::vector<Rule> &rules()
    {
        static const std::vector<Rule> r = {
            {"Start without saving?", {"Not enough free space", "to save your game.", "=Start without"}},
            {"button to start anyway", {"The save folder", "cannot be found.", "Press \xfd\xd7  to start anyway"}},
            {"To start as is/", {"The game needs free space", "to save your progress.", "To start without it", "press \xfd\xd7"}},
            {"To save game data, you need/to insert a", {"The save folder", "cannot be found.", "The game cannot save.", "=Start anyway"}},
            {"is not inserted in", {"The save folder", "cannot be found.", "The game cannot save.", "=Start anyway"}},
            {"unformatted/Start anyway?", {"The save folder", "is not ready.", "=Start anyway"}},
            {"Game data not found on this", {"No saved game found.", "=Start anyway"}},
            {"Game data damaged/and cannot", {"Your saved game is damaged", "=and cannot", "=Start anyway"}},
            {"Saving data./Do not remove", {"=Saving", "Do not close the game"}},
            {"Saving/Do not remove", {"=Saving", "Do not close the game"}},
            {"Loading/Do not remove", {"=Loading", "Do not close the game"}},
            {"Formatting./Do not remove", {"Preparing", "Do not close the game"}},
            {"Formatting/Do not remove", {"Preparing", "Do not close the game"}},
            {"Format the Memory Card", {"The save folder", "is not ready.", "Prepare it now?"}},
            {"Format now?", {"The save folder", "is not ready.", "Prepare it now?"}},
            {"To abort saving replay data", {"Not enough free space", "to save the replay.", "To go on without saving it", "press \xfd\xd7"}},
            {"to save new replay data/Part of", {"Not enough free space", "=to save new", "=Part of", "=to save", "=Continue"}},
            {"to save new replay data/Data can", {"Not enough free space", "=to save new", "=Data can", "=Continue"}},
            {"to save new game data/Data can", {"Not enough free space", "=to save new", "=Data can", "=Continue"}},
            {"If replay data is saved", {"Little space is left", "=If replay", "=enough room", "=Save replay"}},
            {"has been removed", {"The save folder", "cannot be found."}},
            {"was removed", {"The save folder", "not found"}},
            {"MEMORY CARD slot 1", {"The save folder", "cannot be found."}},
        };
        return r;
    }

    void rewrite(uint8_t *rdram)
    {
        auto word = [&](uint32_t p) { uint32_t w; std::memcpy(&w, rdram + p, 4); return w; };
        auto line = [&](uint32_t p) { return p >= kFirst && p < kLast && rdram[p] == 1u && rdram[p + 1u] == 1u && strnlen(reinterpret_cast<const char *>(rdram + p), 81u) <= 80u; };
        auto text = [&](uint32_t p) { return std::string(reinterpret_cast<const char *>(rdram + p + 2u)); };
        int done = 0, left = 0;
        for (uint32_t p = kFirst; p < kLast; p += 4u)
        {
            std::vector<uint32_t> lines;
            std::string all;
            for (uint32_t q = p; q < kLast && line(word(q)); q += 4u)
            {
                lines.push_back(word(q));
                all += (all.empty() ? "" : "/") + text(word(q));
            }
            if (lines.empty() || word(p + 4u * static_cast<uint32_t>(lines.size())) != 0u)
            {
                p += 4u * static_cast<uint32_t>(lines.size());
                continue;
            }
            const uint32_t table = p;
            p += 4u * static_cast<uint32_t>(lines.size());
            if (lines.size() == 1 && all.rfind("Format ", 0) == 0) // "Format failed", "Format successful.", "Format complete"
            {
                const bool dot = all.back() == '.';
                const std::string now = std::string("\x01\x01") + (all.find("failed") != std::string::npos ? "Setup failed" : "Setup complete") + (dot ? "." : "");
                if (now.size() <= all.size() + 2u)
                    std::memcpy(rdram + lines[0], now.c_str(), now.size() + 1u), ++done;
                continue;
            }
            if (all.find("(for PlayStation") == std::string::npos)
                continue;
            for (const Rule &rule : rules())
            {
                if (all.find(rule.has) == std::string::npos)
                    continue;
                // The room of each old line; the ones that stay keep their own, the longest new one gets the longest of the others.
                std::vector<uint32_t> now(rule.lines.size(), 0u), room;
                std::vector<size_t> fresh;
                std::vector<bool> used(lines.size(), false);
                size_t from = 0;
                bool good = rule.lines.size() <= lines.size();
                for (size_t i = 0; i < rule.lines.size() && good; ++i)
                {
                    if (rule.lines[i][0] != '=')
                    {
                        fresh.push_back(i);
                        continue;
                    }
                    while (from < lines.size() && text(lines[from]).find(rule.lines[i] + 1) == std::string::npos)
                        ++from;
                    good = from < lines.size();
                    if (good)
                        now[i] = lines[from], used[from++] = true;
                }
                for (size_t i = 0; i < lines.size(); ++i)
                    if (!used[i])
                        room.push_back(lines[i]);
                std::stable_sort(room.begin(), room.end(), [&](uint32_t a, uint32_t b) { return text(a).size() > text(b).size(); });
                std::stable_sort(fresh.begin(), fresh.end(), [&](size_t a, size_t b) { return std::strlen(rule.lines[a]) > std::strlen(rule.lines[b]); });
                good = good && fresh.size() <= room.size();
                for (size_t i = 0; i < fresh.size() && good; ++i)
                    good = std::strlen(rule.lines[fresh[i]]) <= text(room[i]).size();
                if (!good)
                {
                    ++left;
                    std::fprintf(stderr, "[messages] no room at 0x%x: %s\n", table, all.c_str());
                    break;
                }
                for (size_t i = 0; i < fresh.size(); ++i)
                {
                    now[fresh[i]] = room[i];
                    std::memcpy(rdram + room[i] + 2u, rule.lines[fresh[i]], std::strlen(rule.lines[fresh[i]]) + 1u);
                }
                for (size_t i = 0; i < lines.size(); ++i)
                {
                    const uint32_t w = i < now.size() ? now[i] : 0u;
                    std::memcpy(rdram + table + 4u * i, &w, 4);
                }
                ++done;
                break;
            }
        }
        std::fprintf(stderr, "[messages] %d in words for a PC, %d not\n", done, left);
        if (const char *file = std::getenv("PS2X_TEST_MESSAGES")) // the changed program, for messages.py
            if (FILE *f = std::fopen(file, "wb"))
            {
                const std::vector<uint8_t> head(0x1000u, 0u);
                std::fwrite(head.data(), 1, head.size(), f);
                std::fwrite(rdram + kFirst, 1, 0x3995c5u, f);
                std::fclose(f);
            }
    }
}
