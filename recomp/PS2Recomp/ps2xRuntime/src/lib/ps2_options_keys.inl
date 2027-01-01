// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
// Part of ps2_options_graphics.inl (namespace ls_optgfx): the signs of the buttons in our own pages, and the page "Mouse & Keyboard Layout" with the layout of the K&M controls.
// Everything here runs on the window's thread. Coordinates: the game's 640 x 448 pixels.

    // ---- signs ----

    Texture2D s_faces{}; // textures/remaster/signs/faces.png: A B X Y cross circle square triangle

    void ensureFaces()
    {
        static bool tried = false;
        if (tried)
            return;
        tried = true;
        s_faces = LoadTexture(ps2x_places::art("signs/faces.png").c_str());
        if (s_faces.id != 0)
        {
            GenTextureMipmaps(&s_faces);
            SetTextureFilter(s_faces, TEXTURE_FILTER_TRILINEAR);
        }
    }

    // A round button; x is its left edge, y its middle. Returns its width.
    float drawFace(int i, float x, float y, float size, float a)
    {
        ensureFaces();
        const float w = static_cast<float>(s_faces.width) / 8.0f;
        if (s_faces.id != 0)
            DrawTexturePro(s_faces, Rectangle{w * static_cast<float>(i), 0.0f, w, w}, Rectangle{x, y - size * 0.5f, size, size}, Vector2{0.0f, 0.0f}, 0.0f, rgba(255, 255, 255, a));
        return size;
    }

    float capWidth(const char *name, float h) { return std::max(h, textWidth(s_fonts.label, name, h * 0.62f, 0.0f) + h * 0.66f); }

    // A key (light) or a shoulder button (dark); x is its left edge, y its middle.
    float drawCap(const char *name, float x, float y, float h, float a, bool dark = false, Color top = Color{244, 248, 255, 255})
    {
        const float w = capWidth(name, h), size = h * 0.62f;
        DrawRectangleRounded(Rectangle{x, y - h * 0.5f, w, h}, 0.42f, 8, dark ? rgba(196, 210, 230, a) : rgba(40, 52, 76, a));
        if (dark)
            DrawRectangleRounded(Rectangle{x + 0.9f, y - h * 0.5f + 0.9f, w - 1.8f, h - 1.8f}, 0.4f, 8, rgba(28, 34, 48, a));
        else
            DrawRectangleRounded(Rectangle{x + 0.6f, y - h * 0.5f + 0.4f, w - 1.2f, h * 0.84f}, 0.4f, 8, rgba(top.r, top.g, top.b, a));
        const float tw = textWidth(s_fonts.label, name, size, 0.0f);
        text(s_fonts.label, name, x + (w - tw) * 0.5f, y + h * (dark ? 0.21f : 0.15f), size, 0.0f, dark ? rgba(236, 242, 252, a) : rgba(20, 28, 46, a));
        return w;
    }

    constexpr float kMouseSize = 1.22f; // against the keys beside it
    // A small mouse with one of its buttons lit (ps2_keys.h: 1..7).
    float drawMouseSign(int button, float x, float y, float h, float a)
    {
        h *= kMouseSize;
        const float w = h * 0.72f, top = y - h * 0.5f, bh = h * 0.42f;
        const Color lit = rgba(255, 150, 30, a), off = rgba(222, 232, 246, a);
        DrawRectangleRounded(Rectangle{x, top, w, h}, 0.8f, 10, rgba(40, 52, 76, a));
        DrawRectangleRounded(Rectangle{x + 0.7f, top + 0.7f, w * 0.5f - 1.0f, bh}, 0.7f, 6, button == 1 ? lit : off);
        DrawRectangleRounded(Rectangle{x + w * 0.5f + 0.3f, top + 0.7f, w * 0.5f - 1.0f, bh}, 0.7f, 6, button == 2 ? lit : off);
        DrawRectangleRounded(Rectangle{x + 0.7f, top + bh + 1.1f, w - 1.4f, h - bh - 1.8f}, 0.7f, 8, off);
        const Color wheel = button == 3 || button >= 6 ? lit : rgba(70, 84, 112, a);
        DrawRectangleRounded(Rectangle{x + w * 0.5f - h * 0.08f, top + h * 0.12f, h * 0.16f, h * 0.26f}, 1.0f, 6, rgba(40, 52, 76, a));
        DrawRectangleRounded(Rectangle{x + w * 0.5f - h * 0.055f, top + h * 0.145f, h * 0.11f, h * 0.21f}, 1.0f, 6, wheel);
        if (button == 4 || button == 5)
            DrawRectangleRec(Rectangle{x - 0.8f, top + (button == 4 ? 0.62f : 0.46f) * h, 2.2f, h * 0.14f}, lit);
        if (button >= 6) // an arrow beside it
        {
            const float ax = x + w + h * 0.2f, d = button == 6 ? -1.0f : 1.0f, r = h * 0.17f;
            const Vector2 tip{ax, y + d * r}, l{ax - r, y - d * r}, rr{ax + r, y - d * r};
            if (d < 0.0f)
                DrawTriangle(tip, l, rr, lit);
            else
                DrawTriangle(tip, rr, l, lit);
            return w + h * 0.4f;
        }
        return w;
    }

    // The key and the mouse button of an action, side by side. draw = false: only the width.
    float drawBinding(int action, float x, float y, float h, float a, bool draw = true, Color top = Color{244, 248, 255, 255})
    {
        const int *const k = ps2xGraphics().keys[action];
        const char *const name = ps2xKeyName(k[0]);
        float w = 0.0f;
        if (name)
            w += draw ? drawCap(name, x, y, h, a, false, top) : capWidth(name, h);
        if (k[1])
        {
            w += name ? 3.0f : 0.0f;
            w += draw ? drawMouseSign(k[1], x + w, y, h, a) : h * kMouseSize * (k[1] >= 6 ? 1.12f : 0.72f);
        }
        return w;
    }

    // Text with signs in it: {x} {o} {s} {t} the four action buttons, {l1} {r1} {l2} {r2} the shoulder buttons, as they are called on what is used now; with a ! ({!x}) always
    // the controller's. {k:<number>} the keys of an action. Returns the end.
    float drawSigned(const Font &f, const char *s, float x, float baseline, float size, float spacing, Color c, bool draw = true)
    {
        const float a = static_cast<float>(c.a) / 255.0f, y = baseline - 0.33f * size, h = size * 1.24f;
        std::string run;
        auto flush = [&]()
        {
            if (run.empty())
                return;
            if (draw)
                text(f, run.c_str(), x, baseline, size, spacing, c);
            x += textWidth(f, run.c_str(), size, spacing) + spacing;
            run.clear();
        };
        for (const char *p = s; *p; ++p)
        {
            const char *const end = *p == '{' ? std::strchr(p, '}') : nullptr;
            if (!end)
            {
                run += *p;
                continue;
            }
            flush();
            std::string what(p + 1, end);
            p = end;
            const bool pad = what[0] == '!';
            if (pad)
                what.erase(0, 1);
            const int kind = pad ? ps2xPadSigns() : ps2xButtonSigns();
            if (what.rfind("k:", 0) == 0)
                x += drawBinding(std::clamp(std::atoi(what.c_str() + 2), 0, kActCount - 1), x, y, h, a, draw);
            else if (const size_t i = std::string("xost").find(what); what.size() == 1 && i != std::string::npos)
            {
                static const char *const keys[] = {"Enter", "C", "Z", "Bksp"};
                static const int xbox[] = {0, 1, 2, 3}; // A B X Y
                static const int sony[] = {4, 5, 6, 7};
                if (kind == 2)
                    x += draw ? drawCap(keys[i], x, y, h, a) : capWidth(keys[i], h);
                else
                    x += draw ? drawFace(kind == 0 ? xbox[i] : sony[i], x, y, h * 1.08f, a) : h * 1.08f;
            }
            else
            {
                static const char *const names[3][4] = {{"LB", "RB", "LT", "RT"}, {"L1", "R1", "L2", "R2"}, {"Q", "E", "LShift", "RShift"}};
                const char *const n = names[kind][what == "l1" ? 0 : what == "r1" ? 1 : what == "l2" ? 2 : 3];
                x += draw ? drawCap(n, x, y, h, a, kind != 2) : capWidth(n, h);
            }
            x += spacing;
        }
        flush();
        return x;
    }

    // ---- the page "Mouse & Keyboard Layout" ----

    constexpr int kKeyRows = 8, kKeyCells = kActCount + 1; // three columns of eight; the last cell: restore defaults
    int s_keyCursor = 0;
    int s_listen = 0;              // 0 no, 1 waits until everything is let go, 2 waits for a key, 3 has it: until that is let go
    std::string s_keyNote;         // "Space is now Gun"
    long long s_keyNoteMs = 0;
    int s_keyFlash = -1;

    void keyNote(std::string s) { s_keyNote = std::move(s), s_keyNoteMs = ls_dev::nowMs(); }

    const char *mouseName(int b)
    {
        static const char *const n[] = {"", "Left Click", "Right Click", "Middle Click", "Side Button 1", "Side Button 2", "Wheel Up", "Wheel Down"};
        return n[std::clamp(b, 0, 7)];
    }

    // Gives an action a key (slot 0) or a mouse button (slot 1). The action that had it gets the old one in exchange, so nothing is left without.
    void bind(int action, int slot, int code)
    {
        Ps2xGraphicsSettings &g = ps2xGraphics();
        const int old = g.keys[action][slot];
        std::string note = std::string(slot ? mouseName(code) : ps2xKeyName(code)) + " is now " + kPs2xActionInfo[action].label;
        for (int i = 0; i < kActCount; ++i)
            if (i != action && g.keys[i][slot] == code)
            {
                g.keys[i][slot] = old;
                note += g.keys[i][0] || g.keys[i][1] ? std::string(old ? ", changed places with " : ", taken from ") + kPs2xActionInfo[i].label
                                                     : std::string(". ") + kPs2xActionInfo[i].label + " has none now!";
            }
        g.keys[action][slot] = code;
        ls_gfx::changed();
        s_keyFlash = action;
        keyNote(note + ".");
    }

    bool keyCell(int column, int row, int &cell)
    {
        cell = column * kKeyRows + row;
        return cell < kKeyCells;
    }

    bool keysEvent(uint16_t b) // true: with a sound
    {
        int column = s_keyCursor / kKeyRows, row = s_keyCursor % kKeyRows;
        const int before = s_keyCursor;
        if (b & kUp) row = cycle(row, -1, kKeyRows);
        else if (b & kDown) row = cycle(row, +1, kKeyRows);
        else if (b & kLeft) column = cycle(column, -1, 3);
        else if (b & kRight) column = cycle(column, +1, 3);
        else if (b & kConfirm)
        {
            if (s_keyCursor == kActCount)
            {
                ps2xGraphics().defaultKeys();
                ls_gfx::changed();
                s_keyFlash = -1;
                keyNote("All keys are as they were at first.");
            }
            else
            {
                s_listen = 1;
                g_ps2xKeysTaken.store(true);
            }
            return true;
        }
        if (int cell; keyCell(column, row, cell))
            s_keyCursor = cell;
        return s_keyCursor != before;
    }

    // Once per picture while the page is open: the key that is waited for.
    void keysListen(bool open, bool cancel)
    {
        static bool escWas = false;
        const bool esc = ps2xKeyDown(KEY_ESCAPE), escNow = esc && !escWas;
        escWas = esc;
        if (!open)
        {
            if (s_listen)
                s_listen = 0, g_ps2xKeysTaken.store(false);
            return;
        }
        if (s_listen == 0)
            return;
        int key = 0, button = 0;
        for (int k = KEY_SPACE; k <= KEY_KP_EQUAL && !key; ++k)
            if (ps2xKeyName(k) && ps2xKeyDown(k))
                key = k;
        for (int b = 1; b <= 7 && !button; ++b)
            if (ps2xMouseDown(b))
                button = b;
        if (s_listen == 1 && !key && !button)
            s_listen = 2;
        else if (s_listen == 2)
        {
            if (cancel || escNow)
                s_listen = 3;
            else if (key || button)
            {
                bind(s_keyCursor, key ? 0 : 1, key ? key : button);
                s_soundReq.store(true);
                s_listen = 3;
            }
            else if (int other = 0; [&] { for (other = KEY_F1; other <= KEY_F12; ++other) if (IsKeyDown(other)) return true; return IsKeyDown(KEY_LEFT_ALT) || IsKeyDown(KEY_RIGHT_ALT); }())
                keyNote("F1 to F12 and Alt have other jobs. Press another key.");
        }
        else if (s_listen == 3 && !key && !button && !esc)
            s_listen = 0, g_ps2xKeysTaken.store(false);
    }

    Color groupColor(int g, float a)
    {
        static const int c[5][3] = {{255, 138, 120}, {112, 226, 255}, {142, 240, 166}, {255, 214, 104}, {206, 186, 255}};
        return rgba(c[g][0], c[g][1], c[g][2], a);
    }

    // One key of the drawn keyboard.
    void drawBoardKey(int code, float x, float y, float w, float h, float a, float pulse)
    {
        int action = -1;
        for (int i = 0; i < kActCount; ++i)
            if (code && ps2xGraphics().keys[i][0] == code)
                action = i;
        const bool chosen = action >= 0 && action == s_keyCursor, down = code && ps2xKeyDown(code);
        const Rectangle r{x + 0.9f, y + 0.9f, w - 1.8f, h - 1.8f};
        if (chosen)
            DrawRectangleRounded(Rectangle{r.x - 2.2f, r.y - 2.2f, r.width + 4.4f, r.height + 4.4f}, 0.4f, 8, rgba(255, 255, 255, (0.35f + 0.55f * pulse) * a));
        const char *name = code == KEY_LEFT_SHIFT || code == KEY_RIGHT_SHIFT ? "Shift" : code == KEY_LEFT_CONTROL || code == KEY_RIGHT_CONTROL ? "Ctrl" : code ? ps2xKeyName(code) : "";
        const float size = std::strlen(name) > 1 ? 7.6f : 10.0f;
        const float tx = r.x + (r.width - textWidth(s_fonts.label, name, size, 0.0f)) * 0.5f, ty = r.y + r.height * 0.5f + size * 0.3f;
        if (action < 0)
        {
            DrawRectangleRounded(r, 0.3f, 6, rgba(6, 60, 142, (down ? 1.0f : 0.62f) * a));
            text(s_fonts.label, name, tx, ty, size, 0.0f, rgba(170, 206, 250, 0.62f * a));
            return;
        }
        const Color c = groupColor(kPs2xActionInfo[action].group, a);
        DrawRectangleRounded(r, 0.3f, 6, rgba(c.r / 2, c.g / 2, c.b / 2, a));
        DrawRectangleRounded(Rectangle{r.x, r.y, r.width, r.height * (down ? 0.98f : 0.87f)}, 0.32f, 6, c);
        text(s_fonts.label, name, tx, ty - 0.8f, size, 0.0f, rgba(14, 22, 42, a));
    }

    void drawBoard(float x0, float y0, float u, float a, float pulse)
    {
        struct Key
        {
            int code;
            float x, w;
        };
        static const std::vector<Key> rows[5] = {
            {{KEY_GRAVE, 0, 1}, {KEY_ONE, 1, 1}, {KEY_TWO, 2, 1}, {KEY_THREE, 3, 1}, {KEY_FOUR, 4, 1}, {KEY_FIVE, 5, 1}, {KEY_SIX, 6, 1}, {KEY_SEVEN, 7, 1}, {KEY_EIGHT, 8, 1}, {KEY_NINE, 9, 1},
             {KEY_ZERO, 10, 1}, {KEY_MINUS, 11, 1}, {KEY_EQUAL, 12, 1}, {KEY_BACKSPACE, 13, 2}, {KEY_INSERT, 15.4f, 1}, {KEY_HOME, 16.4f, 1}, {KEY_PAGE_UP, 17.4f, 1}},
            {{KEY_TAB, 0, 1.5f}, {KEY_Q, 1.5f, 1}, {KEY_W, 2.5f, 1}, {KEY_E, 3.5f, 1}, {KEY_R, 4.5f, 1}, {KEY_T, 5.5f, 1}, {KEY_Y, 6.5f, 1}, {KEY_U, 7.5f, 1}, {KEY_I, 8.5f, 1}, {KEY_O, 9.5f, 1},
             {KEY_P, 10.5f, 1}, {KEY_LEFT_BRACKET, 11.5f, 1}, {KEY_RIGHT_BRACKET, 12.5f, 1}, {KEY_BACKSLASH, 13.5f, 1.5f}, {KEY_DELETE, 15.4f, 1}, {KEY_END, 16.4f, 1}, {KEY_PAGE_DOWN, 17.4f, 1}},
            {{KEY_CAPS_LOCK, 0, 1.75f}, {KEY_A, 1.75f, 1}, {KEY_S, 2.75f, 1}, {KEY_D, 3.75f, 1}, {KEY_F, 4.75f, 1}, {KEY_G, 5.75f, 1}, {KEY_H, 6.75f, 1}, {KEY_J, 7.75f, 1}, {KEY_K, 8.75f, 1},
             {KEY_L, 9.75f, 1}, {KEY_SEMICOLON, 10.75f, 1}, {KEY_APOSTROPHE, 11.75f, 1}, {KEY_ENTER, 12.75f, 2.25f}},
            {{KEY_LEFT_SHIFT, 0, 2.25f}, {KEY_Z, 2.25f, 1}, {KEY_X, 3.25f, 1}, {KEY_C, 4.25f, 1}, {KEY_V, 5.25f, 1}, {KEY_B, 6.25f, 1}, {KEY_N, 7.25f, 1}, {KEY_M, 8.25f, 1}, {KEY_COMMA, 9.25f, 1},
             {KEY_PERIOD, 10.25f, 1}, {KEY_SLASH, 11.25f, 1}, {KEY_RIGHT_SHIFT, 12.25f, 2.75f}, {KEY_UP, 16.4f, 1}},
            {{KEY_LEFT_CONTROL, 0, 1.75f}, {0, 1.75f, 1.25f}, {0, 3, 1.25f}, {KEY_SPACE, 4.25f, 6.25f}, {0, 10.5f, 1.25f}, {0, 11.75f, 1.5f}, {KEY_RIGHT_CONTROL, 13.25f, 1.75f}, {KEY_LEFT, 15.4f, 1},
             {KEY_DOWN, 16.4f, 1}, {KEY_RIGHT, 17.4f, 1}}};
        // The chosen key last: its glow lies over its neighbours.
        for (int pass = 0; pass < 2; ++pass)
            for (int r = 0; r < 5; ++r)
                for (const Key &k : rows[r])
                    if ((k.code && s_keyCursor < kActCount && ps2xGraphics().keys[s_keyCursor][0] == k.code) == (pass == 1))
                        drawBoardKey(k.code, x0 + k.x * u, y0 + static_cast<float>(r) * u, k.w * u, u, a, pulse);
    }

    void drawBigMouse(float cx, float y0, float w, float h, float a, float pulse)
    {
        const float x0 = cx - w * 0.5f, bh = h * 0.42f;
        auto part = [&](int button, const Rectangle &r, float round)
        {
            int action = -1;
            for (int i = 0; i < kActCount; ++i)
                if (ps2xGraphics().keys[i][1] == button)
                    action = i;
            if (action >= 0 && action == s_keyCursor)
                DrawRectangleRounded(Rectangle{r.x - 2.0f, r.y - 2.0f, r.width + 4.0f, r.height + 4.0f}, round, 12, rgba(255, 255, 255, (0.35f + 0.55f * pulse) * a));
            DrawRectangleRounded(r, round, 12, action >= 0 ? groupColor(kPs2xActionInfo[action].group, a) : rgba(6, 60, 142, 0.9f * a));
        };
        DrawRectangleRounded(Rectangle{x0 - 1.6f, y0 - 1.6f, w + 3.2f, h + 3.2f}, 0.85f, 20, rgba(4, 44, 110, a));
        part(5, Rectangle{x0 - 4.6f, y0 + h * 0.47f, 5.0f, h * 0.13f}, 0.6f);
        part(4, Rectangle{x0 - 4.6f, y0 + h * 0.63f, 5.0f, h * 0.13f}, 0.6f);
        DrawRectangleRounded(Rectangle{x0, y0, w, h}, 0.85f, 20, rgba(24, 104, 206, a));
        part(1, Rectangle{x0 + 1.5f, y0 + 1.5f, w * 0.5f - 2.5f, bh}, 0.6f);
        part(2, Rectangle{cx + 1.0f, y0 + 1.5f, w * 0.5f - 2.5f, bh}, 0.6f);
        DrawRectangleRounded(Rectangle{cx - 6.6f, y0 + 6.0f, 13.2f, bh - 8.0f}, 0.9f, 10, rgba(4, 44, 110, a));
        const float wh = (bh - 12.0f) / 3.0f; // the wheel: up, pressed, down
        part(6, Rectangle{cx - 4.4f, y0 + 8.0f, 8.8f, wh - 1.0f}, 0.7f);
        part(3, Rectangle{cx - 4.4f, y0 + 8.0f + wh, 8.8f, wh - 1.0f}, 0.5f);
        part(7, Rectangle{cx - 4.4f, y0 + 8.0f + 2.0f * wh, 8.8f, wh - 1.0f}, 0.7f);
        // Moving it steers: four arrows.
        const float ay = y0 + h * 0.68f, r = 12.0f, s = 4.2f;
        const Color c = groupColor(2, a);
        DrawTriangle(Vector2{cx, ay - r}, Vector2{cx - s, ay - r + s * 1.3f}, Vector2{cx + s, ay - r + s * 1.3f}, c);
        DrawTriangle(Vector2{cx, ay + r}, Vector2{cx + s, ay + r - s * 1.3f}, Vector2{cx - s, ay + r - s * 1.3f}, c);
        DrawTriangle(Vector2{cx - r, ay}, Vector2{cx - r + s * 1.3f, ay + s}, Vector2{cx - r + s * 1.3f, ay - s}, c);
        DrawTriangle(Vector2{cx + r, ay}, Vector2{cx + r - s * 1.3f, ay - s}, Vector2{cx + r - s * 1.3f, ay + s}, c);
        const char *const say = "Steers";
        text(s_fonts.label, say, cx - textWidth(s_fonts.label, say, 8.5f, 0.2f) * 0.5f, ay + r + 8.4f, 8.5f, 0.2f, rgba(214, 246, 224, a));
    }

    void drawPanel(const Rectangle &panel, float a)
    {
        DrawRectangleRounded(panel, 0.035f, 10, rgba(12, 112, 232, a));
        for (float y = panel.y + 4.0f; y < panel.y + panel.height - 4.0f; y += 5.0f)
            DrawRectangleRec(Rectangle{panel.x + 2.0f, y, panel.width - 4.0f, 2.5f}, rgba(0, 40, 120, 0.06f * a));
        DrawRectangleRounded(Rectangle{panel.x, panel.y, panel.width, 3.2f}, 1.0f, 4, rgba(6, 74, 156, 0.9f * a));
        DrawRectangleRounded(Rectangle{panel.x + 3.0f, panel.y + panel.height - 2.4f, panel.width - 6.0f, 2.4f}, 1.0f, 4, rgba(80, 160, 252, 0.8f * a));
    }

    void drawKeysPage(float a)
    {
        text(s_fonts.label, "Mouse & Keyboard Layout", kLabelX, 52.7f, kLabelSize, 0.4f, rgba(255, 255, 255, a));
        const long long now = ls_dev::nowMs();
        const float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(now % 1400) / 1400.0f * 6.2831853f);
        const Rectangle panel{64.0f, 61.0f, 540.0f, 317.0f};
        drawPanel(panel, a);
        drawBoard(76.0f, 69.0f, 21.6f, a, pulse);
        drawBigMouse(538.0f, 70.0f, 66.0f, 105.0f, a, pulse);
        separator(78.0f, 590.0f, 183.0f, 0.8f * a);

        constexpr float kTop = 188.0f, kRowH = 20.0f, kWide = 172.0f, kFirst = 76.0f;
        const float flash = std::clamp(1.0f - static_cast<float>(now - s_keyNoteMs) / 900.0f, 0.0f, 1.0f);
        for (int i = 0; i < kKeyCells; ++i)
        {
            const float x = kFirst + kWide * static_cast<float>(i / kKeyRows), y = kTop + kRowH * static_cast<float>(i % kKeyRows), middle = y + kRowH * 0.5f;
            const bool sel = i == s_keyCursor;
            const Rectangle cell{x, y + 0.8f, kWide - 5.0f, kRowH - 1.6f};
            DrawRectangleRounded(cell, 0.35f, 8, sel ? rgba(4, 58, 146, 0.95f * a) : rgba(6, 84, 190, 0.45f * a));
            if (i == s_keyFlash && flash > 0.0f)
                DrawRectangleRounded(cell, 0.35f, 8, rgba(255, 255, 255, 0.55f * flash * a));
            if (sel)
                DrawRectangleRoundedLinesEx(cell, 0.35f, 8, 1.6f, rgba(255, 255, 255, a));
            if (i == kActCount)
            {
                const char *const say = "Restore Defaults";
                text(s_fonts.label, say, x + (cell.width - textWidth(s_fonts.label, say, 12.0f, 0.2f)) * 0.5f, middle + 4.0f, 12.0f, 0.2f, rgba(255, 255, 255, (sel ? 1.0f : 0.85f) * a));
                continue;
            }
            const Ps2xActionInfo &info = kPs2xActionInfo[i];
            DrawCircleSector(Vector2{x + 8.0f, middle}, 2.7f, 0.0f, 360.0f, 20, groupColor(info.group, a));
            text(s_fonts.label, info.label, x + 15.0f, middle + 4.0f, 12.0f, 0.2f, rgba(255, 255, 255, (sel ? 1.0f : 0.88f) * a));
            const float w = drawBinding(i, 0.0f, 0.0f, 13.5f, a, false);
            if (w > 0.0f)
                drawBinding(i, x + cell.width - 5.0f - w, middle, 13.5f, a);
            else
                text(s_fonts.label, "None", x + cell.width - 32.0f, middle + 4.0f, 12.0f, 0.2f, rgba(255, 196, 80, a));
        }

        const float line = 368.0f;
        separator(78.0f, 590.0f, 351.0f, 0.8f * a);
        if (!s_keyNote.empty() && now - s_keyNoteMs < 3500)
            text(s_fonts.text, s_keyNote.c_str(), 84.0f, line, 13.5f, 0.7f, rgba(255, 232, 160, a));
        else
        {
            text(s_fonts.text, s_keyCursor < kActCount ? kPs2xActionInfo[s_keyCursor].help : "All keys as they were at first.", 84.0f, line, 13.5f, 0.7f, rgba(205, 236, 255, 0.95f * a));
            if (ps2xGraphics().controls != 2)
            {
                const char *const say = "For Controls: Mouse & Keyboard";
                text(s_fonts.text, say, 592.0f - textWidth(s_fonts.text, say, 11.5f, 0.4f), line, 11.5f, 0.4f, rgba(255, 214, 120, a));
            }
        }

        if (s_listen == 1 || s_listen == 2)
        {
            DrawRectangleRounded(panel, 0.035f, 10, rgba(0, 18, 60, 0.66f * a));
            const Rectangle box{174.0f, 160.0f, 320.0f, 112.0f};
            DrawRectangleRounded(Rectangle{box.x - 3.0f, box.y - 3.0f, box.width + 6.0f, box.height + 6.0f}, 0.14f, 12, rgba(120, 200, 255, (0.25f + 0.45f * pulse) * a));
            DrawRectangleRounded(box, 0.12f, 12, rgba(6, 60, 150, a));
            const Ps2xActionInfo &info = kPs2xActionInfo[std::min(s_keyCursor, kActCount - 1)];
            const float mid = box.x + box.width * 0.5f;
            const float nameW = textWidth(s_fonts.label, info.label, 22.0f, 0.4f);
            DrawCircleSector(Vector2{mid - nameW * 0.5f - 11.0f, box.y + 24.5f}, 4.2f, 0.0f, 360.0f, 24, groupColor(info.group, a));
            text(s_fonts.label, info.label, mid - nameW * 0.5f, box.y + 32.0f, 22.0f, 0.4f, rgba(255, 255, 255, a));
            const char *const say = "Press a key or a mouse button";
            text(s_fonts.label, say, mid - textWidth(s_fonts.label, say, 15.5f, 0.4f) * 0.5f, box.y + 62.0f, 15.5f, 0.4f, rgba(190, 226, 255, (0.55f + 0.45f * pulse) * a));
            const float escW = capWidth("Esc", 14.0f), sayW = textWidth(s_fonts.text, "leaves it as it is", 12.5f, 0.4f), from = mid - (escW + 6.0f + sayW) * 0.5f;
            drawCap("Esc", from, box.y + 89.0f, 14.0f, a);
            text(s_fonts.text, "leaves it as it is", from + escW + 6.0f, box.y + 93.2f, 12.5f, 0.4f, rgba(205, 236, 255, a));
        }
    }

    // Over the pause menu there is no bar of the game's that tells the buttons.
    void drawLegend(float a)
    {
        const char *const say = s_page.load() == 0 ? "{l1} {r1} Tab    {x} Select    {t} Back" : "{x} Select    {t} Back";
        const float w = drawSigned(s_fonts.label, say, 0.0f, 0.0f, 15.0f, 0.4f, WHITE, false);
        drawSigned(s_fonts.label, say, 600.0f - w, 402.0f, 15.0f, 0.4f, rgba(235, 245, 255, a));
    }
