// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
// Graphics settings panel (developer tool, opened from F10; players use options > setup > Living Lethal Skies Options), styled after Lethal Skies' cockpit HUD: cyan HUD lines on dark translucent
// panels, amber like the targeting boxes. Included by ps2_debug_panel.cpp after ps2_dev_menu.inl.
// The theme helpers are shared with the F10 developer menu.

#include "ps2_graphics_settings.h"

namespace ls_theme
{
    const ImVec4 kCyan(0.42f, 0.86f, 0.95f, 1.00f);
    const ImVec4 kCyanDim(0.42f, 0.86f, 0.95f, 0.45f);
    const ImVec4 kCyanFaint(0.42f, 0.86f, 0.95f, 0.16f);
    const ImVec4 kAmber(1.00f, 0.84f, 0.26f, 1.00f);
    const ImVec4 kPanel(0.02f, 0.06f, 0.09f, 0.90f);
    const ImVec4 kPanelLight(0.05f, 0.14f, 0.19f, 0.95f);
    const ImVec4 kText(0.82f, 0.95f, 0.98f, 1.00f);

    int s_pushedColors = 0;
    int s_pushedVars = 0;

    void color(ImGuiCol idx, const ImVec4 &c)
    {
        ImGui::PushStyleColor(idx, c);
        ++s_pushedColors;
    }

    void push()
    {
        s_pushedColors = s_pushedVars = 0;
        color(ImGuiCol_WindowBg, kPanel);
        color(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        color(ImGuiCol_PopupBg, kPanel);
        color(ImGuiCol_Border, kCyanDim);
        color(ImGuiCol_Text, kText);
        color(ImGuiCol_TextDisabled, ImVec4(0.42f, 0.62f, 0.68f, 1.0f));
        color(ImGuiCol_TitleBg, ImVec4(0.02f, 0.10f, 0.14f, 0.95f));
        color(ImGuiCol_TitleBgActive, ImVec4(0.04f, 0.20f, 0.27f, 0.98f));
        color(ImGuiCol_TitleBgCollapsed, kPanel);
        color(ImGuiCol_FrameBg, ImVec4(0.04f, 0.12f, 0.16f, 0.90f));
        color(ImGuiCol_FrameBgHovered, ImVec4(0.07f, 0.24f, 0.30f, 0.95f));
        color(ImGuiCol_FrameBgActive, ImVec4(0.10f, 0.32f, 0.40f, 1.00f));
        color(ImGuiCol_Button, ImVec4(0.04f, 0.16f, 0.21f, 0.95f));
        color(ImGuiCol_ButtonHovered, ImVec4(0.10f, 0.34f, 0.42f, 1.00f));
        color(ImGuiCol_ButtonActive, ImVec4(0.55f, 0.45f, 0.10f, 1.00f));
        color(ImGuiCol_Header, ImVec4(0.06f, 0.20f, 0.26f, 0.90f));
        color(ImGuiCol_HeaderHovered, ImVec4(0.10f, 0.32f, 0.40f, 0.95f));
        color(ImGuiCol_HeaderActive, ImVec4(0.14f, 0.40f, 0.48f, 1.00f));
        color(ImGuiCol_CheckMark, kAmber);
        color(ImGuiCol_SliderGrab, kCyan);
        color(ImGuiCol_SliderGrabActive, kAmber);
        color(ImGuiCol_Separator, kCyanDim);
        color(ImGuiCol_Tab, ImVec4(0.03f, 0.11f, 0.15f, 0.95f));
        color(ImGuiCol_TabHovered, ImVec4(0.10f, 0.32f, 0.40f, 1.00f));
        color(ImGuiCol_TabSelected, ImVec4(0.06f, 0.26f, 0.33f, 1.00f));
        color(ImGuiCol_TabSelectedOverline, kAmber);
        color(ImGuiCol_PlotLines, kCyan);
        color(ImGuiCol_ResizeGrip, kCyanFaint);
        color(ImGuiCol_ResizeGripHovered, kCyanDim);
        color(ImGuiCol_ResizeGripActive, kAmber);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_TabRounding, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_GrabRounding, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16.0f, 12.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(10.0f, 7.0f));
        s_pushedVars = 8;
    }

    void pop()
    {
        ImGui::PopStyleVar(s_pushedVars);
        ImGui::PopStyleColor(s_pushedColors);
        s_pushedColors = s_pushedVars = 0;
    }

    // Targeting-box corner brackets around the current window, like the HUD lock-on markers.
    void drawBrackets()
    {
        ImDrawList *dl = ImGui::GetWindowDrawList();
        const ImVec2 a = ImGui::GetWindowPos();
        const ImVec2 sz = ImGui::GetWindowSize();
        const ImVec2 b(a.x + sz.x, a.y + sz.y);
        const ImU32 col = ImGui::GetColorU32(kCyan);
        const float l = 18.0f, t = 2.0f;
        dl->PushClipRectFullScreen();
        dl->AddLine(ImVec2(a.x - 3, a.y - 3), ImVec2(a.x - 3 + l, a.y - 3), col, t);
        dl->AddLine(ImVec2(a.x - 3, a.y - 3), ImVec2(a.x - 3, a.y - 3 + l), col, t);
        dl->AddLine(ImVec2(b.x + 3, a.y - 3), ImVec2(b.x + 3 - l, a.y - 3), col, t);
        dl->AddLine(ImVec2(b.x + 3, a.y - 3), ImVec2(b.x + 3, a.y - 3 + l), col, t);
        dl->AddLine(ImVec2(a.x - 3, b.y + 3), ImVec2(a.x - 3 + l, b.y + 3), col, t);
        dl->AddLine(ImVec2(a.x - 3, b.y + 3), ImVec2(a.x - 3, b.y + 3 - l), col, t);
        dl->AddLine(ImVec2(b.x + 3, b.y + 3), ImVec2(b.x + 3 - l, b.y + 3), col, t);
        dl->AddLine(ImVec2(b.x + 3, b.y + 3), ImVec2(b.x + 3, b.y + 3 - l), col, t);
        dl->PopClipRect();
    }

    // Section title in the HUD's style: "// DISPLAY ------".
    void section(const char *title)
    {
        ImGui::Spacing();
        ImGui::TextColored(kAmber, "// %s", title);
        ImGui::SameLine();
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float right = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
        const float y = p.y + ImGui::GetTextLineHeight() * 0.5f;
        ImGui::GetWindowDrawList()->AddLine(ImVec2(p.x, y), ImVec2(right, y), ImGui::GetColorU32(kCyanDim), 1.0f);
        ImGui::NewLine();
    }

    void hint(const char *text)
    {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.42f, 0.62f, 0.68f, 1.0f));
        ImGui::TextWrapped("%s", text);
        ImGui::PopStyleColor();
    }
}

namespace ls_gfx
{
    bool s_visible = false;
    bool s_dirty = false;
    long long s_lastChangeMs = 0;

    struct Res
    {
        int w, h;
        const char *label;
    };
    const Res kResolutions[] = {
        {960, 720, "960 x 720      4:3"},
        {1280, 960, "1280 x 960     4:3"},
        {1440, 1080, "1440 x 1080    4:3"},
        {1600, 1200, "1600 x 1200    4:3"},
        {1280, 720, "1280 x 720     16:9"},
        {1600, 900, "1600 x 900     16:9"},
        {1920, 1080, "1920 x 1080    16:9"},
        {2560, 1440, "2560 x 1440    16:9"},
        {3840, 2160, "3840 x 2160    16:9"},
    };

    bool visible() { return s_visible; }
    void toggle() { s_visible = !s_visible; }

    void changed()
    {
        s_dirty = true;
        s_lastChangeMs = ls_dev::nowMs();
    }

    void applyPreset(int preset)
    {
        Ps2xGraphicsSettings &g = ps2xGraphics();
        const Ps2xGraphicsSettings keep = g; // display settings are not part of a preset
        g = Ps2xGraphicsSettings{};
        g.displayMode = keep.displayMode;
        g.windowWidth = keep.windowWidth;
        g.windowHeight = keep.windowHeight;
        g.fullscreenWidth = keep.fullscreenWidth;
        g.fullscreenHeight = keep.fullscreenHeight;
        g.vsync = keep.vsync;
        g.frameRate = keep.frameRate;
        g.fpsCounter = keep.fpsCounter;
        g.flightModel = keep.flightModel;
        g.controls = keep.controls;
        g.buttons = keep.buttons;
        std::copy(&keep.keys[0][0], &keep.keys[0][0] + kActCount * 2, &g.keys[0][0]);
        g.arcade = keep.arcade;
        g.aspect = keep.aspect;
        g.integerScale = keep.integerScale;
        switch (preset)
        {
        case 0: // PS2 original
            g.hudRemaster = 0;
            g.hdTextures = 0;
            g.groundDetail = 0.0f;
            g.haze = 0.0f;
            g.groundLight = g.cloudShadows = g.skyLight = g.clouds = g.airLife = 0.0f;
            g.rocks = 0;
            g.buildings = 0;
            g.upscaler = 1;
            g.fxaa = false;
            g.sharpen = 0.0f;
            g.bloom = 0.0f;
            g.contrast = 1.0f;
            g.saturation = 1.0f;
            break;
        case 1: // PC enhanced (defaults)
            break;
        case 2: // Cinematic
            g.sharpen = 0.25f;
            g.bloom = 0.35f;
            g.contrast = 1.12f;
            g.saturation = 1.18f;
            g.gamma = 1.05f;
            g.vignette = 0.35f;
            break;
        case 3: // Retro CRT
            g.hudRemaster = 0;
            g.hdTextures = 0;
            g.groundDetail = 0.0f;
            g.haze = 0.0f;
            g.groundLight = g.cloudShadows = g.skyLight = g.clouds = g.airLife = 0.0f;
            g.rocks = 0;
            g.buildings = 0;
            g.upscaler = 3;
            g.fxaa = false;
            g.sharpen = 0.0f;
            g.bloom = 0.2f;
            g.saturation = 1.15f;
            g.scanlines = 0.55f;
            g.vignette = 0.3f;
            break;
        }
        changed();
    }

    bool sliderF(const char *label, float *v, float mn, float mx, const char *fmt)
    {
        const bool c = ImGui::SliderFloat(label, v, mn, mx, fmt);
        if (c)
            changed();
        return c;
    }

    bool check(const char *label, bool *v)
    {
        const bool c = ImGui::Checkbox(label, v);
        if (c)
            changed();
        return c;
    }

    bool combo(const char *label, int *v, const char *const *items, int count)
    {
        const bool c = ImGui::Combo(label, v, items, count);
        if (c)
            changed();
        return c;
    }

    void tick()
    {
        static bool s_envChecked = false;
        if (!s_envChecked)
        {
            s_envChecked = true;
            s_visible = std::getenv("PS2X_GFX_MENU_OPEN") != nullptr; // automated screenshots of the menu
        }
        // Players change these in the game itself (options > setup > Living Lethal Skies Options, ps2_options_graphics.inl);
        // this panel is for development and is opened from the F10 menu.
        // Save a moment after the last change, so dragging a slider does not write the file every frame.
        if (s_dirty && ls_dev::nowMs() - s_lastChangeMs > 800)
        {
            s_dirty = false;
            ps2xGraphicsSave();
        }
    }

    void draw()
    {
        if (!s_visible)
            return;
        Ps2xGraphicsSettings &g = ps2xGraphics();

        ls_theme::push();
        ImGui::SetNextWindowSize(ImVec2(540.0f, 470.0f), ImGuiCond_FirstUseEver);
        const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
        ImGui::SetNextWindowPos(center, ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
        if (ImGui::Begin("SYSTEM CONFIG  //  GRAPHICS###lsgfx", &s_visible, ImGuiWindowFlags_NoCollapse))
        {
            ls_theme::drawBrackets();

            ls_theme::section("PRESET");
            static const char *presets[] = {"PS2 ORIGINAL", "PC ENHANCED", "CINEMATIC", "RETRO CRT"};
            const float bw = (ImGui::GetContentRegionAvail().x - 3.0f * ImGui::GetStyle().ItemSpacing.x) / 4.0f;
            for (int i = 0; i < 4; ++i)
            {
                if (i)
                    ImGui::SameLine();
                if (ImGui::Button(presets[i], ImVec2(bw, 30.0f)))
                    applyPreset(i);
            }

            if (ImGui::BeginTabBar("##gfxtabs"))
            {
                if (ImGui::BeginTabItem("  DISPLAY  "))
                {
                    ls_theme::section("RENDERER");
                    static const char *renderers[] = {"PS2 ORIGINAL", "PC (HD)"};
                    combo("RENDERER", &g.renderer, renderers, 2);
                    ImGui::BeginDisabled(g.renderer != 1);
                    static const char *scales[] = {"1x  640x448", "2x  1280x896", "3x  1920x1344",
                                                   "4x  2560x1792", "5x  3200x2240", "6x  3840x2688"};
                    int scaleIndex = std::clamp(g.renderScale, 1, 6) - 1;
                    if (combo("INTERNAL RESOLUTION", &scaleIndex, scales, 6))
                        g.renderScale = scaleIndex + 1;
                    static const char *aaModes[] = {"OFF", "2x MSAA", "4x MSAA", "8x MSAA"};
                    int aaIndex = g.msaa >= 8 ? 3 : g.msaa >= 4 ? 2 : g.msaa >= 2 ? 1 : 0;
                    if (combo("ANTI-ALIASING", &aaIndex, aaModes, 4))
                        g.msaa = aaIndex == 0 ? 1 : (1 << aaIndex);
                    static const char *filters[] = {"PS2 (BILINEAR)", "TRILINEAR", "ANISOTROPIC 16x"};
                    combo("TEXTURE FILTERING", &g.texFilter, filters, 3);
                    ImGui::EndDisabled();
                    if (g.renderer == 1)
                        ls_theme::hint("PC renderer: draws the game on your graphics card. Anti-aliasing smooths edges; "
                                       "anisotropic filtering keeps distant ground and sea sharp. F3 shows the PS2 image.");

                    ls_theme::section("SCREEN");
                    static const char *modes[] = {"WINDOWED", "BORDERLESS", "FULLSCREEN"};
                    if (combo("MODE", &g.displayMode, modes, 3))
                        ps2xGraphicsApplyWindow();

                    ImGui::BeginDisabled(g.displayMode != 0);
                    char cur[48];
                    std::snprintf(cur, sizeof(cur), "%d x %d", g.windowWidth, g.windowHeight);
                    if (ImGui::BeginCombo("RESOLUTION", cur))
                    {
                        for (const Res &r : kResolutions)
                        {
                            const bool sel = r.w == g.windowWidth && r.h == g.windowHeight;
                            if (ImGui::Selectable(r.label, sel))
                            {
                                g.windowWidth = r.w;
                                g.windowHeight = r.h;
                                ps2xGraphicsApplyWindow();
                                changed();
                            }
                        }
                        ImGui::EndCombo();
                    }
                    ImGui::EndDisabled();
                    if (g.displayMode == 1)
                        ls_theme::hint("Borderless uses your desktop resolution.");
                    else if (g.displayMode == 2)
                        ls_theme::hint("Fullscreen resolution: options > setup > Living Lethal Skies Options.");
                    if (check("VSYNC", &g.vsync))
                        ps2xGraphicsApplyWindow();
                    {
                        bool cap = g.frameRate == 1;
                        if (check("CAP AT 60 FPS (G-SYNC)", &cap))
                        {
                            g.frameRate = cap ? 1 : 0;
                            ps2xGraphicsApplyWindow();
                        }
                    }

                    {
                        bool arcade = g.flightModel == 1;
                        if (check("ARCADE FLIGHT MODEL", &arcade))
                            g.flightModel = arcade ? 1 : 0;
                    }

                    ls_theme::section("ASPECT");
                    static const char *aspects[] = {"4:3  ORIGINAL", "16:9  WIDESCREEN", "STRETCH TO SCREEN",
                                                    "RAW PIXELS (640x448)"};
                    combo("ASPECT RATIO", &g.aspect, aspects, 4);
                    if (g.aspect == 1)
                        ls_theme::hint("Widescreen widens the camera view in flight (new projection, not a stretch). "
                                       "With the PC renderer the HUD and the menus keep their shape and use the whole "
                                       "width; films stay 4:3. Takes effect immediately.");
                    check("INTEGER SCALING (SHARPEST, MAY ADD BORDERS)", &g.integerScale);
                    ImGui::EndTabItem();
                }

                if (ImGui::BeginTabItem("  IMAGE QUALITY  "))
                {
                    ls_theme::section("UPSCALING");
                    static const char *ups[] = {"NEAREST (BLOCKY)", "BILINEAR (SOFT)", "BICUBIC (SHARP)",
                                                "SHARP BILINEAR (CRISP PIXELS)"};
                    combo("FILTER", &g.upscaler, ups, 4);
                    ls_theme::section("ANTI-ALIASING");
                    check("FXAA  (SMOOTHS JAGGED EDGES)", &g.fxaa);
                    ls_theme::section("DETAIL");
                    sliderF("SHARPENING", &g.sharpen, 0.0f, 1.0f, "%.2f");
                    sliderF("BLOOM", &g.bloom, 0.0f, 1.0f, "%.2f");
                    ls_theme::hint("Sharpening restores detail lost when the 640x448 image is scaled up. Bloom adds "
                                   "glow to the sun, afterburners and explosions.");
                    ImGui::EndTabItem();
                }

                if (ImGui::BeginTabItem("  COLOR  "))
                {
                    ls_theme::section("COLOR GRADING");
                    sliderF("BRIGHTNESS", &g.brightness, -0.5f, 0.5f, "%+.2f");
                    sliderF("CONTRAST", &g.contrast, 0.5f, 1.5f, "%.2f");
                    sliderF("SATURATION", &g.saturation, 0.0f, 2.0f, "%.2f");
                    sliderF("GAMMA", &g.gamma, 0.5f, 2.0f, "%.2f");
                    if (ImGui::Button("RESET COLOR", ImVec2(160.0f, 0.0f)))
                    {
                        const Ps2xGraphicsSettings &d = ps2xGraphicsDefaults();
                        g.brightness = d.brightness;
                        g.contrast = d.contrast;
                        g.saturation = d.saturation;
                        g.gamma = d.gamma;
                        changed();
                    }
                    ImGui::EndTabItem();
                }

                if (ImGui::BeginTabItem("  EFFECTS  "))
                {
                    ls_theme::section("CRT");
                    sliderF("SCANLINES", &g.scanlines, 0.0f, 1.0f, "%.2f");
                    sliderF("VIGNETTE", &g.vignette, 0.0f, 1.0f, "%.2f");
                    ls_theme::hint("For the look of the game on an old TV.");
                    ImGui::EndTabItem();
                }
                ImGui::EndTabBar();
            }

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::TextColored(ls_theme::kCyanDim, "F11 FULLSCREEN   AUTO-SAVED");
            ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - 110.0f);
            if (ImGui::Button("DEFAULTS", ImVec2(110.0f, 0.0f)))
            {
                const Ps2xGraphicsSettings was = g;
                g = ps2xGraphicsDefaults();
                g.buttons = was.buttons;
                std::copy(&was.keys[0][0], &was.keys[0][0] + kActCount * 2, &g.keys[0][0]);
                ps2xGraphicsApplyWindow();
                changed();
            }
        }
        ImGui::End();
        ls_theme::pop();
    }
}
