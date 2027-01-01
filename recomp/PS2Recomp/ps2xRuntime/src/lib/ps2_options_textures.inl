// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
    // ---- the page "HD Textures" ----
    // Only shows and calls the service that the launcher uses too (src/hdpack). Its work goes on when the page, or the whole menu, is left.
    // Part of ps2_options_graphics.inl.

    void drawPill(const Rectangle &r, const char *s, bool selected, bool enabled, bool arrows, float a); // further down

    int s_hdCursor = 0;
    bool s_hdAsk = false; // the question before the restart is up

    void openTextures()
    {
        s_hdCursor = 0;
        s_hdAsk = false;
        hdpack::look();
    }

    struct HdChoice
    {
        const char *label;
        const char *help;
        int what; // 0 download, 1 ZIP, 2 cancel the work, 3 look for an update, 4 no, 5 restart, 6 yes, restart
        bool enabled;
    };
    std::vector<HdChoice> hdChoices(const hdpack::Status &s)
    {
        using hdpack::State;
        if (s.busy())
            return {{"Cancel", "What was done so far is kept.", 2, s.state != State::elsewhere && s.state != State::finishing && s.state != State::choosing}};
        if (s.state == State::restartNeeded) // it is all there: never the download once more
        {
            if (s_hdAsk)
                return {{"Restart now", "Closes the game and starts it again.", 6, true}, {"Not now", "They are installed the next time the game starts.", 4, true}};
            return {{"Restart and install", "Closes the game, installs the textures and starts it again.", 5, true}};
        }
        s_hdAsk = false;
        if (s.state == State::installed)
            return {{"Check for updates", s.offered ? "Looks for a newer version of the textures." : "No download has been set up for this version of the game.", 3, s.offered},
                    {"Reinstall", "Downloads all of them again, if something is wrong with them.", 0, s.offered}};
        return {{s.state == State::updateAvailable ? "Download the update" : "Download",
                 s.offered ? "Downloads the HD Texture Pack and installs it." : "No download has been set up for this version of the game.", 0, s.offered},
                {"Install from ZIP", "Opens a window of Windows to choose the file (mouse).", 1, !ps2x_places::root().empty()}};
    }

    bool texturesEvent(uint16_t b) // true: with a sound
    {
        const hdpack::Status s = hdpack::status();
        const std::vector<HdChoice> all = hdChoices(s);
        const int n = static_cast<int>(all.size());
        s_hdCursor = std::clamp(s_hdCursor, 0, n - 1);
        if (b & (kUp | kDown | kLeft | kRight))
        {
            s_hdCursor = cycle(s_hdCursor, b & (kUp | kLeft) ? -1 : 1, n);
            return n > 1;
        }
        if (!(b & kConfirm) || !all[s_hdCursor].enabled)
            return false;
        switch (all[s_hdCursor].what)
        {
        case 0: hdpack::install(); break;
        case 1: hdpack::chooseZip(nullptr); break;
        case 2: hdpack::cancel(); break;
        case 3: hdpack::check(); break;
        case 5: s_hdAsk = true; break;
        case 6:
            if (!quitting() && hdpack::startAgain())
                quitGame();
            break;
        default: s_hdAsk = false; break;
        }
        s_hdCursor = 0;
        return true;
    }

    // Lines that fit the width; returns the baseline below the last one.
    float drawWrapped(const std::string &s, float x, float baseline, float wide, float size, Color c)
    {
        std::string line;
        for (size_t at = 0; at <= s.size();)
        {
            const size_t end = std::min(s.find(' ', at), s.size());
            const std::string word = s.substr(at, end - at), longer = line.empty() ? word : line + " " + word;
            if (!line.empty() && textWidth(s_fonts.text, longer.c_str(), size, 0.7f) > wide)
            {
                text(s_fonts.text, line.c_str(), x, baseline, size, 0.7f, c);
                baseline += size * 1.45f;
                line = word;
            }
            else
                line = longer;
            at = end + 1;
        }
        text(s_fonts.text, line.c_str(), x, baseline, size, 0.7f, c);
        return baseline + size * 1.45f;
    }

    void drawTexturesPage(float a)
    {
        const hdpack::Status s = hdpack::status();
        text(s_fonts.label, "HD Textures", kLabelX, 52.7f, kLabelSize, 0.4f, rgba(255, 255, 255, a));
        drawPanel(Rectangle{64.0f, 61.0f, 540.0f, 311.0f}, a);
        const float x = 95.0f, wide = 478.0f;
        const bool bad = s.state == hdpack::State::failed;
        text(s_fonts.label, hdpack::headline(s).c_str(), x, 92.0f, 19.0f, 0.4f, bad ? rgba(255, 214, 120, a) : hdpack::good(s) ? rgba(150, 255, 160, a) : rgba(255, 255, 255, a));
        separator(78.0f, 590.0f, 103.0f, 0.8f * a);
        const Color soft = rgba(205, 236, 255, 0.95f * a);
        if (s.busy())
        {
            const Rectangle bar{x, 122.0f, wide, 12.0f};
            DrawRectangleRounded(bar, 0.6f, 8, rgba(4, 50, 128, 0.9f * a));
            if (s.part() > 0.0f)
                DrawRectangleRounded(Rectangle{bar.x, bar.y, std::max(bar.height, bar.width * s.part()), bar.height}, 0.6f, 8, rgba(226, 146, 32, a));
            text(s_fonts.text, hdpack::amount(s).c_str(), x, 154.0f, 14.5f, 0.7f, soft);
            if (s.total || s.from > 0.0f)
            {
                const std::string part = "Total " + std::to_string(static_cast<int>(s.part() * 100.0f)) + "%";
                text(s_fonts.label, part.c_str(), x + wide - textWidth(s_fonts.label, part.c_str(), 14.5f, 0.3f), 154.0f, 14.5f, 0.3f, rgba(255, 255, 255, a));
            }
            drawWrapped("You can close this page and play on. New textures are loaded when the game is started the next time.", x, 186.0f, wide, 14.0f, soft);
        }
        else if (s_hdAsk)
            drawWrapped("The game closes, installs the textures and starts again by itself. This can take a minute. If you are in a mission, it is lost; your saved games stay.", x, 128.0f, wide, 14.5f, rgba(255, 255, 255, a));
        else
        {
            float y = 128.0f;
            if (!s.message.empty())
                y = drawWrapped(s.message, x, y, wide, 14.5f, bad ? rgba(255, 232, 160, a) : rgba(255, 255, 255, a)) + 6.0f;
            if (!s.hint.empty())
                y = drawWrapped(s.hint, x, y, wide, 14.5f, rgba(255, 232, 160, a)) + 6.0f;
            y = drawWrapped(s.state == hdpack::State::installed ? "All files are there. The game uses them." : "Optional, hosted separately: sharper pictures for planes, ground, menus and films. They can also be made from your own disc, with the launcher.", x, y, wide, 14.0f, soft) + 6.0f;
            if (const std::string size = hdpack::notice(s); s.offered && !size.empty() && s.state != hdpack::State::restartNeeded && s.state != hdpack::State::installed)
                drawWrapped("Download: " + size, x, y, wide, 14.0f, soft);
        }
        const std::vector<HdChoice> all = hdChoices(s);
        s_hdCursor = std::clamp(s_hdCursor, 0, static_cast<int>(all.size()) - 1);
        separator(78.0f, 590.0f, 262.0f, 0.8f * a);
        for (int i = 0; i < static_cast<int>(all.size()); ++i)
            drawPill(Rectangle{x, 272.0f + 30.0f * static_cast<float>(i), 230.0f, 23.0f}, all[i].label, i == s_hdCursor, all[i].enabled, false, a);
        separator(78.0f, 590.0f, 338.0f, 0.8f * a);
        text(s_fonts.text, all[s_hdCursor].help, x, 357.0f, 13.5f, 0.7f, soft);
    }
