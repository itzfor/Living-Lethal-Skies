// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
// Living Lethal Skies: the launcher. Asks for the player's ISO once, unpacks it (disc.cpp), then starts bin\LivingLethalSkies.exe.
// An ISO can also be dropped on the window or on the program.
#include "disc.h"
#include "../recomp/PS2Recomp/ps2xRuntime/src/hdpack/hd_pack.h"
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <algorithm>
#include <fstream>
#include <memory>
#include <mutex>
#include <thread>
namespace Gdiplus { using std::max; using std::min; }
#include <gdiplus.h>
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "advapi32.lib")

#ifndef VERSION
#define VERSION L"1.0"
#endif

namespace fs = std::filesystem;
namespace
{
    constexpr int kWide = 640, kHigh = 424; // at 96 dpi
    constexpr int kMain = 1, kIso = 3, kZip = 4, kMake = 5, kOpen = 6, kReturn = 7, kFolder = 8; // 2 is Esc (IDCANCEL); 1, 3 and 8 on the first page, 1 and 4 to 7 on the one of the HD textures
    constexpr UINT_PTR kTick = 1;
    constexpr wchar_t kGameMutex[] = L"LivingLethalSkies.game"; // main.cpp of the game
    enum class State { needIso, working, ready, starting };

    fs::path s_root;
    HWND s_window, s_main, s_folder, s_iso, s_zip, s_make, s_open, s_back;
    bool s_textures = false; // the page of the HD textures is open
    hdpack::Status s_hd;
    int s_dpi = 96;
    State s_state = State::needIso;
    std::wstring s_trouble; // shown in place of the usual line
    std::unique_ptr<Gdiplus::Image> s_plane;
    std::thread s_worker;
    std::atomic<uint64_t> s_done, s_total;
    std::atomic<bool> s_cancel, s_finished;
    std::wstring s_result; // of the worker, once s_finished
    HANDLE s_game = nullptr;
    ULONGLONG s_startedAt = 0;
    int s_hot = 0;

    int px(int v) { return MulDiv(v, s_dpi, 96); }

    void setText(HWND h, const wchar_t *text)
    {
        wchar_t was[60] = {};
        GetWindowTextW(h, was, 60);
        if (wcscmp(was, text) != 0)
            SetWindowTextW(h, text), InvalidateRect(h, nullptr, FALSE);
    }
    void enable(HWND h, bool on)
    {
        if ((IsWindowEnabled(h) != FALSE) != on)
            EnableWindow(h, on), InvalidateRect(h, nullptr, FALSE);
    }

    void place();

    // All is there: nothing to make, the second button gets the pack once more.
    bool reinstall() { return s_hd.state == hdpack::State::installed && s_hd.offered; }

    // Making them was stopped before the end.
    bool partly() { return s_hd.state == hdpack::State::incomplete && s_hd.installed.rfind("partly", 0) == 0; }

    // The page of the HD textures: everything on it follows the service (hd_pack.h). At rest three wide buttons, one for each way to get them; at work only Cancel.
    void showTextures()
    {
        using hdpack::State;
        const bool busy = s_hd.busy(), stoppable = busy && s_hd.state != State::elsewhere && s_hd.state != State::finishing && s_hd.state != State::choosing;
        setText(s_main, busy ? L"Cancel" : s_hd.state == State::restartNeeded ? L"Install now" : s_hd.state == State::updateAvailable ? L"Download the update" : s_hd.state == State::installed ? L"Check for updates" : L"Download");
        enable(s_main, busy ? stoppable : s_hd.offered || s_hd.state == State::restartNeeded);
        setText(s_make, reinstall() ? L"Reinstall" : partly() ? L"Go on making from my disc" : L"Make from my disc");
        enable(s_make, reinstall() || s_hd.canMake);
        place();
        const HWND focus = GetFocus();
        for (const HWND h : {s_folder, s_iso})
            ShowWindow(h, SW_HIDE);
        for (const HWND h : {s_zip, s_make})
            ShowWindow(h, busy ? SW_HIDE : SW_SHOWNA);
        ShowWindow(s_back, busy && s_hd.state != State::elsewhere ? SW_HIDE : SW_SHOWNA);
        ShowWindow(s_open, SW_SHOWNA);
        if (focus && !IsWindowVisible(focus) && IsWindowVisible(s_window))
            SetFocus(s_main);
    }

    void show(State state)
    {
        s_state = state;
        for (const HWND h : {s_zip, s_make, s_open, s_back})
            ShowWindow(h, SW_HIDE);
        place();
        const bool ready = state == State::ready || state == State::starting;
        SetWindowTextW(s_main, state == State::needIso ? L"Choose ISO" : state == State::working ? L"Cancel" : state == State::ready ? L"Play" : L"Starting");
        EnableWindow(s_main, state != State::starting);
        EnableWindow(s_folder, state != State::starting), EnableWindow(s_iso, state != State::starting);
        ShowWindow(s_folder, ready ? SW_SHOWNA : SW_HIDE);
        ShowWindow(s_iso, ready ? SW_SHOWNA : SW_HIDE);
        InvalidateRect(s_window, nullptr, FALSE);
        for (const HWND h : {s_main, s_folder, s_iso})
            InvalidateRect(h, nullptr, FALSE);
    }

    // The way to the textures that is lit up: 0 = none, they are there.
    int advised() { return partly() ? s_hd.canMake ? kMake : 0 : s_hd.busy() || s_hd.state == hdpack::State::installed ? 0 : s_hd.offered || s_hd.state == hdpack::State::restartNeeded ? kMain : s_hd.canMake ? kMake : kZip; }

    // The line under the name of a wide button.
    std::wstring describe(int id)
    {
        const std::string needs = hdpack::notice(s_hd);
        const std::wstring size = L" " + std::wstring(needs.begin(), needs.end());
        if (id == kMake && reinstall())
            return needs.empty() ? std::wstring(L"Only if something is wrong with them: downloads all again.") : L"Downloads all again, if something is wrong:" + size;
        if (id == kMake)
            return s_hd.canMake ? L"Takes much longer: about an hour on a fast graphics card, more on a slow one." : L"Not possible: the folder \"maker\" is missing.";
        if (id == kZip)
            return L"For a texture pack that is already on this PC.";
        if (s_hd.state == hdpack::State::restartNeeded)
            return L"The download is finished. This puts the textures in place; the game must be closed.";
        if (!s_hd.offered)
            return L"Not available in this version.";
        if (s_hd.state == hdpack::State::installed)
            return L"Looks for a newer version of the textures. Nothing is downloaded yet.";
        return L"Recommended: the quickest way." + size;
    }

    void openTextures(bool open)
    {
        s_textures = open;
        s_hd = hdpack::status();
        if (open)
            hdpack::look(), showTextures();
        else
            show(s_state);
        SetFocus(!open || s_hd.offered ? s_main : s_hd.canMake ? s_make : s_zip);
        RedrawWindow(s_window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
    }

    bool ask(const std::string &text, const wchar_t *yes)
    {
        const std::wstring t(text.begin(), text.end()); // plain letters only
        const TASKDIALOG_BUTTON buttons[] = {{IDOK, yes}, {IDCANCEL, L"Not now"}};
        TASKDIALOGCONFIG c{sizeof(c)};
        c.hwndParent = s_window, c.pszWindowTitle = L"HD textures", c.pszContent = t.c_str();
        c.cButtons = 2, c.pButtons = buttons, c.nDefaultButton = IDOK;
        c.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
        int pressed = 0;
        return SUCCEEDED(TaskDialogIndirect(&c, &pressed, nullptr, nullptr)) && pressed == IDOK;
    }

    void texturesCommand(int id)
    {
        s_hd = hdpack::status();
        if (id == kMain && s_hd.busy())
            hdpack::cancel();
        else if (id == kOpen)
            ShellExecuteW(s_window, L"open", (s_root / L"HD Textures").c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        else if (id == kReturn && (!s_hd.busy() || s_hd.state == hdpack::State::elsewhere))
            return openTextures(false);
        else if (s_hd.busy())
            return;
        else if (id == kMain && s_hd.state == hdpack::State::restartNeeded)
            hdpack::putInPlace();
        else if (id == kMain && s_hd.offered)
            s_hd.state == hdpack::State::installed ? hdpack::check() : hdpack::install();
        else if (id == kMake && reinstall())
            hdpack::install();
        else if (id == kZip)
            hdpack::chooseZip(s_window);
        else if (id == kMake && s_hd.canMake)
        {
            if (ask(std::string("This takes much longer than downloading: about an hour on a fast graphics card, and more on a slow one. The graphics card is fully busy all the time, and about 7 GB of free space are needed.\n\n") +
                        (s_hd.offered ? "The download is usually quicker. It also has some pictures that cannot be made from the disc.\n\n" : "") +
                        "You can stop at any time and go on later. Pictures that are there already are left as they are.",
                    L"Make them"))
                hdpack::make();
        }
        s_hd = hdpack::status();
        showTextures();
        RedrawWindow(s_window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
    }

    void unpack(const fs::path &iso)
    {
        if (s_state == State::working || s_state == State::starting || s_textures)
            return;
        if (s_worker.joinable())
            s_worker.join();
        s_trouble.clear();
        s_cancel = s_finished = false;
        s_done = s_total = 0;
        s_worker = std::thread([iso] { s_result = disc::unpack(iso, s_root, s_done, s_total, s_cancel), s_finished = true; });
        show(State::working);
    }

    void chooseIso()
    {
        IFileOpenDialog *dialog = nullptr;
        if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))))
            return;
        const COMDLG_FILTERSPEC kinds[] = {{L"Disc image (*.iso)", L"*.iso"}, {L"All files", L"*.*"}};
        dialog->SetFileTypes(2, kinds);
        dialog->SetTitle(L"Choose your ISO of Lethal Skies: Elite Pilot - Team SW (US)");
        IShellItem *item = nullptr;
        PWSTR path = nullptr;
        if (SUCCEEDED(dialog->Show(s_window)) && SUCCEEDED(dialog->GetResult(&item)) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
            unpack(path);
        CoTaskMemFree(path);
        if (item)
            item->Release();
        dialog->Release();
    }

    // The last thing the game said that sounds like a reason.
    std::wstring reason()
    {
        std::ifstream in(s_root / "logs" / "game.log");
        std::string found;
        for (std::string line; std::getline(in, line);)
            if (line.find("fatal") != line.npos || line.find("Failed") != line.npos || line.find("terminate") != line.npos)
                found = line.substr(0, 160);
        while (!found.empty() && found.back() == '\r')
            found.pop_back();
        return std::wstring(found.begin(), found.end());
    }

    void play()
    {
        if (const HANDLE there = OpenMutexW(SYNCHRONIZE, FALSE, kGameMutex))
        {
            CloseHandle(there);
            s_trouble = L"The game is already running.";
            return show(State::ready);
        }
        s_trouble.clear();
        std::error_code ec;
        fs::create_directories(s_root / "logs", ec);
        SECURITY_ATTRIBUTES pass{sizeof(pass), nullptr, TRUE};
        const HANDLE log = CreateFileW((s_root / "logs" / "game.log").c_str(), GENERIC_WRITE, FILE_SHARE_READ, &pass, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        STARTUPINFOW si{sizeof(si)};
        si.dwFlags = log != INVALID_HANDLE_VALUE ? STARTF_USESTDHANDLES : 0;
        si.hStdOutput = si.hStdError = log;
        PROCESS_INFORMATION pi{};
        const fs::path game = s_root / "bin" / "LivingLethalSkies.exe";
        std::wstring line = L"\"" + game.wstring() + L"\"";
        const BOOL ok = CreateProcessW(game.c_str(), line.data(), nullptr, nullptr, TRUE, 0, nullptr, s_root.c_str(), &si, &pi);
        const DWORD error = GetLastError();
        if (log != INVALID_HANDLE_VALUE)
            CloseHandle(log);
        if (!ok)
        {
            s_trouble = error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? L"The game's program is missing (bin\\LivingLethalSkies.exe). Did a virus scanner take it away?"
                                                                                      : L"Windows could not start the game (error " + std::to_wstring(error) + L").";
            return show(State::ready);
        }
        AllowSetForegroundWindow(pi.dwProcessId);
        CloseHandle(pi.hThread);
        s_game = pi.hProcess;
        s_startedAt = GetTickCount64();
        show(State::starting);
    }

    void tick()
    {
        if (s_textures)
        {
            const hdpack::Status was = s_hd;
            s_hd = hdpack::status();
            if (was.state != s_hd.state || was.done != s_hd.done || was.total != s_hd.total || was.stage != s_hd.stage || was.message != s_hd.message || was.available != s_hd.available || was.found != s_hd.found || was.hint != s_hd.hint || was.upToDate != s_hd.upToDate)
            {
                showTextures();
                const bool all = was.state != s_hd.state || was.available != s_hd.available || was.found != s_hd.found; // else only the bar moves
                RedrawWindow(s_window, nullptr, nullptr, RDW_INVALIDATE | (all ? RDW_ALLCHILDREN : RDW_NOCHILDREN));
            }
            if (was.busy() && !s_hd.busy() && s_hd.state != hdpack::State::elsewhere && was.state != hdpack::State::choosing)
                MessageBeep(MB_OK);
        }
        else if (s_state == State::ready && (hdpack::status().state != s_hd.state || hdpack::status().found != s_hd.found)) // copied in by hand, or textures that waited for this start go to their place
        {
            s_hd = hdpack::status();
            enable(s_main, !s_hd.busy());
            InvalidateRect(s_window, nullptr, FALSE);
        }
        else if (s_state == State::working)
        {
            RECT bar{0, px(200), px(kWide), px(320)};
            InvalidateRect(s_window, &bar, FALSE);
            if (s_finished)
            {
                s_worker.join();
                s_trouble = s_result;
                show(disc::installed(s_root) ? State::ready : State::needIso);
                MessageBeep(MB_OK);
            }
        }
        else if (s_state == State::starting)
        {
            DWORD code = STILL_ACTIVE;
            const ULONGLONG since = GetTickCount64() - s_startedAt;
            if (WaitForSingleObject(s_game, 0) == WAIT_OBJECT_0)
            {
                GetExitCodeProcess(s_game, &code);
                CloseHandle(s_game);
                s_game = nullptr;
                if (code == 0)
                    return static_cast<void>(DestroyWindow(s_window));
                wchar_t number[24];
                swprintf_s(number, code > 0xFFFFu ? L"0x%08X" : L"%u", code);
                const std::wstring why = reason();
                s_trouble = L"The game closed right after its start (code " + std::wstring(number) + L").\n" + (why.empty() ? L"More in logs\\game.log. An up-to-date graphics driver often helps." : why);
                ShowWindow(s_window, SW_SHOW);
                show(State::ready);
            }
            else if (since > 10000)
                DestroyWindow(s_window);
            else if (since > 2500)
                ShowWindow(s_window, SW_HIDE);
        }
    }

    // ---- drawing ----

    Gdiplus::Color ink(int alpha = 255) { return Gdiplus::Color(static_cast<BYTE>(alpha), 255, 255, 255); }
    const Gdiplus::Color kBack(255, 8, 9, 11);

    void write(Gdiplus::Graphics &g, const std::wstring &text, float x, float y, float w, float h, float size, bool bold, Gdiplus::Color colour, int align = 0) // 1: to the right, 2: in the middle
    {
        const float k = static_cast<float>(s_dpi) / 96.0f;
        const Gdiplus::FontFamily first(L"Bahnschrift"), second(L"Segoe UI");
        const Gdiplus::Font font(first.IsAvailable() ? &first : &second, size * k, bold ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        const Gdiplus::SolidBrush brush(colour);
        Gdiplus::StringFormat format;
        format.SetTrimming(Gdiplus::StringTrimmingEllipsisWord);
        if (align == 1)
            format.SetAlignment(Gdiplus::StringAlignmentFar);
        else if (align == 2)
            format.SetAlignment(Gdiplus::StringAlignmentCenter), format.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        g.DrawString(text.c_str(), -1, &font, Gdiplus::RectF(x * k, y * k, w * k, h * k), &format, &brush);
    }

    void quality(Gdiplus::Graphics &g)
    {
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAlias);
    }

    void paint(HDC to, const RECT &all)
    {
        Gdiplus::Bitmap page(all.right, all.bottom, PixelFormat32bppRGB);
        Gdiplus::Graphics g(&page);
        quality(g);
        g.Clear(kBack);
        const float k = static_cast<float>(s_dpi) / 96.0f;
        std::wstring line = s_trouble;
        const Gdiplus::Color warning(255, 255, 178, 92);
        const auto bar = [&](float y, float part) {
            const Gdiplus::SolidBrush under(ink(38)), over(ink());
            g.FillRectangle(&under, 40 * k, y * k, 560 * k, 6 * k);
            g.FillRectangle(&over, 40 * k, y * k, 560 * k * part, 6 * k);
        };
        if (s_plane)
            g.DrawImage(s_plane.get(), s_textures ? Gdiplus::RectF(32 * k, 18 * k, 80 * k, 80 * k) : Gdiplus::RectF(28 * k, 36 * k, 152 * k, 152 * k));
        if (!s_textures)
        {
            write(g, L"LIVING", 200, 58, 420, 30, 21, false, ink(170));
            write(g, L"LETHAL SKIES", 196, 80, 430, 56, 45, true, ink());
            write(g, L"Version " VERSION L"   |   created by itzfor", 202, 138, 400, 22, 13, false, ink(130));
            // NOTICE.txt, 1: this line has to stay
            write(g, L"Living Lethal Skies, \u00A9 2026 itzfor. Built on PS2Recomp. GNU GPL 3, no warranty: see folder licences.", 38, 396, 590, 20, 11.0f, false, ink(110));
        }
        if (s_textures)
        {
            const auto w = [](const std::string &s) { return std::wstring(s.begin(), s.end()); };
            const Gdiplus::Color colour = s_hd.state == hdpack::State::failed ? warning : hdpack::good(s_hd) ? Gdiplus::Color(255, 122, 222, 132) : ink(230);
            write(g, L"HD TEXTURES", 126, 20, 470, 34, 25, true, ink());
            if (s_hd.busy())
            {
                const float part = s_hd.part();
                write(g, L"Sharper pictures for planes, ground, menus and films.", 128, 54, 470, 40, 14, false, ink(170));
                write(g, w(hdpack::headline(s_hd)), 38, 140, 560, 28, 19, true, colour);
                bar(178, part);
                write(g, w(hdpack::amount(s_hd)), 38, 194, 400, 22, 14, false, ink(180));
                if (s_hd.total || s_hd.from > 0.0f)
                    write(g, L"Total " + std::to_wstring(static_cast<int>(part * 100.0f)) + L"%", 440, 194, 160, 22, 14, false, ink(180), 1);
                if (s_hd.state == hdpack::State::making)
                    write(g, L"This takes about an hour on a fast graphics card, and more on a slow one. The bar can stand still for some minutes.\nLeave this window open. You can cancel at any time and go on later.", 38, 236, 562, 80, 14, false, ink(200));
                else if (s_hd.state == hdpack::State::merging || s_hd.state == hdpack::State::checking || s_hd.state == hdpack::State::extracting)
                    write(g, L"Nothing is downloaded any more. This takes a minute or two.", 38, 236, 562, 60, 14, false, ink(200));
                else if (s_hd.state == hdpack::State::downloading)
                    write(g, L"Leave this window open. You can cancel at any time and go on later.", 38, 236, 562, 60, 14, false, ink(200));
            }
            else
            {
                write(g, w(hdpack::headline(s_hd)), 128, 52, 470, 22, 15, true, colour);
                write(g, !s_hd.hint.empty() ? w(s_hd.hint) : !s_hd.message.empty() ? w(s_hd.message) : s_hd.state == hdpack::State::installed ? L"All files are there. The game uses them." : L"Optional, hosted separately: sharper pictures for planes, ground, menus and films.", 128, 74, 472, 42, 14, false, ink(s_hd.message.empty() ? 180 : 230));
            }
        }
        else if (s_state == State::working)
        {
            const uint64_t total = s_total, done = s_done;
            const float part = total ? static_cast<float>(static_cast<double>(done) / static_cast<double>(total)) : 0.0f;
            write(g, total ? L"Copying the game from your ISO" : L"Checking your ISO", 38, 218, 400, 24, 16, false, ink(220));
            write(g, std::to_wstring(static_cast<int>(part * 100.0f)) + L"%", 540, 218, 60, 24, 16, false, ink(220), 1);
            bar(250, part);
        }
        else if (line.empty())
        {
            if (s_state == State::needIso)
                line = L"Choose the ISO of your own disc to set the game up. You do this only once.\nIt must be the US version of Lethal Skies: Elite Pilot - Team SW.";
            else
                line = !s_hd.hint.empty() ? std::wstring(s_hd.hint.begin(), s_hd.hint.end())
                       : s_hd.state == hdpack::State::incomplete ? L"Ready to fly. Some HD textures are missing: the game shows its original pictures there. More under HD textures."
                       : s_hd.state != hdpack::State::notInstalled && s_hd.state != hdpack::State::failed ? L"Ready to fly. HD textures installed."
                       : L"Ready to fly. No HD textures yet, so the game shows its original ones. You can get them under HD textures.";
        }
        if (s_state != State::working && !s_textures)
            write(g, line, 38, 222, 562, 84, 16, false, s_trouble.empty() ? ink(210) : warning);
        Gdiplus::Graphics(to).DrawImage(&page, 0, 0);
    }

    void button(const DRAWITEMSTRUCT &d)
    {
        const int w = d.rcItem.right, h = d.rcItem.bottom;
        Gdiplus::Bitmap page(w, h, PixelFormat32bppRGB);
        Gdiplus::Graphics g(&page);
        quality(g);
        g.Clear(kBack);
        wchar_t text[40];
        GetWindowTextW(d.hwndItem, text, 40);
        const int id = static_cast<int>(d.CtlID);
        const bool wide = s_textures && !s_hd.busy() && (id == kMain || id == kMake || id == kZip), main = wide ? id == advised() : id == kMain;
        const bool hot = s_hot == id, down = (d.itemState & ODS_SELECTED) != 0, off = (d.itemState & ODS_DISABLED) != 0;
        const float k = static_cast<float>(s_dpi) / 96.0f, W = static_cast<float>(w), H = static_cast<float>(h);
        const int v = main ? off ? 70 : down ? 190 : hot ? 255 : 232 : off ? 13 : down ? 24 : hot ? 46 : 26;
        const Gdiplus::SolidBrush fill(Gdiplus::Color(255, static_cast<BYTE>(v), static_cast<BYTE>(v), static_cast<BYTE>(main ? v : v + 4)));
        g.FillRectangle(&fill, 0.0f, 0.0f, W, H);
        if (!main)
        {
            const Gdiplus::Pen edge(ink(off ? 24 : hot ? 130 : 60), k);
            g.DrawRectangle(&edge, k / 2, k / 2, W - k, H - k);
        }
        const Gdiplus::Color colour = main ? off ? ink(150) : kBack : ink(off ? 90 : down ? 170 : hot ? 255 : 225);
        if (wide)
        {
            write(g, text, 16, 10, W / k - 32, 24, 17, true, colour);
            write(g, describe(id), 16, 34, W / k - 32, 20, 13.5f, false, main ? Gdiplus::Color(255, 52, 54, 58) : ink(off ? 80 : 165));
        }
        else
            write(g, text, 0, 0, W / k, H / k + 1, main ? 19.0f : H / k > 40 ? 16.0f : 14.0f, main, colour, 2);
        if ((d.itemState & ODS_FOCUS) && !(d.itemState & ODS_NOFOCUSRECT))
        {
            const Gdiplus::Pen ring(main ? kBack : ink(150), 1.5f * k);
            g.DrawRectangle(&ring, 3 * k, 3 * k, W - 6 * k, H - 6 * k);
        }
        Gdiplus::Graphics(d.hDC).DrawImage(&page, 0, 0);
    }

    // The buttons light up under the mouse.
    LRESULT CALLBACK overButton(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR)
    {
        if (m == WM_MOUSEMOVE && s_hot != static_cast<int>(id))
        {
            s_hot = static_cast<int>(id);
            TRACKMOUSEEVENT t{sizeof(t), TME_LEAVE, h, 0};
            TrackMouseEvent(&t);
            InvalidateRect(h, nullptr, FALSE);
        }
        else if (m == WM_MOUSELEAVE)
        {
            s_hot = 0;
            InvalidateRect(h, nullptr, FALSE);
        }
        else if (m == WM_SETCURSOR)
            return SetCursor(LoadCursorW(nullptr, IDC_HAND)), TRUE;
        else if (m == WM_ERASEBKGND)
            return 1;
        return DefSubclassProc(h, m, w, l);
    }

    // Everything stands on one grid: 40 to 600, 10 between two buttons.
    void place()
    {
        const auto at = [](HWND h, int x, int y, int w, int high) { SetWindowPos(h, nullptr, px(x), px(y), px(w), px(high), SWP_NOZORDER | SWP_NOACTIVATE); };
        const bool choice = s_textures && !s_hd.busy();
        choice ? at(s_main, 40, 126, 560, 64) : at(s_main, 40, 332, 240, 52);
        at(s_make, 40, 200, 560, 64);
        at(s_zip, 40, 274, 560, 64);
        at(s_folder, 290, 332, 150, 52);
        at(s_iso, 450, 332, 150, 52);
        choice ? at(s_back, 40, 356, 150, 38) : at(s_back, 290, 332, 150, 52);
        choice ? at(s_open, 450, 356, 150, 38) : at(s_open, 450, 332, 150, 52);
    }

    LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l)
    {
        switch (m)
        {
        case WM_COMMAND:
            if (const HWND focus = GetFocus(); LOWORD(w) == IDOK && !l && focus && GetParent(focus) == h) // Enter: the button that has the focus
                w = static_cast<WPARAM>(GetDlgCtrlID(focus));
            if (s_textures && LOWORD(w) == IDCANCEL && (!s_hd.busy() || s_hd.state == hdpack::State::elsewhere))
                openTextures(false); // Esc
            else if (s_textures && LOWORD(w) != IDCANCEL)
                texturesCommand(LOWORD(w));
            else if (LOWORD(w) == kMain || LOWORD(w) == IDOK)
            {
                if (s_state == State::needIso)
                    chooseIso();
                else if (s_state == State::working)
                    s_cancel = true;
                else if (s_state == State::ready)
                    play();
            }
            else if (LOWORD(w) == kFolder && s_state == State::ready)
                openTextures(true);
            else if (LOWORD(w) == kIso && s_state == State::ready)
                chooseIso();
            else if (LOWORD(w) == IDCANCEL)
                SendMessageW(h, WM_CLOSE, 0, 0);
            return 0;
        case WM_DROPFILES:
        {
            wchar_t path[4096] = {};
            if (DragQueryFileW(reinterpret_cast<HDROP>(w), 0, path, 4096))
                unpack(path);
            DragFinish(reinterpret_cast<HDROP>(w));
            return 0;
        }
        case WM_TIMER:
            tick();
            return 0;
        case WM_ACTIVATE:
            if (LOWORD(w) != WA_INACTIVE && s_state == State::ready)
                InvalidateRect(h, nullptr, FALSE); // HD textures may have come meanwhile
            break;
        case WM_DRAWITEM:
            button(*reinterpret_cast<DRAWITEMSTRUCT *>(l));
            return TRUE;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
        {
            PAINTSTRUCT p;
            const HDC dc = BeginPaint(h, &p);
            RECT all;
            GetClientRect(h, &all);
            paint(dc, all);
            EndPaint(h, &p);
            return 0;
        }
        case WM_DPICHANGED:
        {
            s_dpi = HIWORD(w);
            const RECT &r = *reinterpret_cast<RECT *>(l);
            SetWindowPos(h, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
            place();
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        }
        case WM_CLOSE:
            if (s_hd.busy() && s_hd.state != hdpack::State::elsewhere && s_textures && !ask("The HD textures are not finished yet. What was done so far is kept, and you can go on the next time.", L"Close anyway"))
                return 0;
            break;
        case WM_DESTROY:
            hdpack::close();
            s_cancel = true;
            if (s_worker.joinable())
                s_worker.join();
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(h, m, w, l);
    }

    std::unique_ptr<Gdiplus::Image> loadPlane(HINSTANCE self)
    {
        const HRSRC at = FindResourceW(self, L"PLANE", MAKEINTRESOURCEW(10)); // RT_RCDATA
        IStream *stream = nullptr;
        const DWORD size = at ? SizeofResource(self, at) : 0;
        const HGLOBAL copy = size ? GlobalAlloc(GMEM_MOVEABLE, size) : nullptr;
        if (!copy)
            return nullptr;
        memcpy(GlobalLock(copy), LockResource(LoadResource(self, at)), size);
        GlobalUnlock(copy);
        if (FAILED(CreateStreamOnHGlobal(copy, TRUE, &stream)))
            return nullptr;
        auto image = std::make_unique<Gdiplus::Image>(stream); // it keeps the stream
        stream->Release();
        return image;
    }
    std::string toUtf8(const std::wstring &w)
    {
        if (w.empty())
            return {};
        const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
        std::string s(n > 0 ? static_cast<size_t>(n) : 0u, '\0');
        if (n > 0)
            WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
        return s;
    }

    void writeLine(const std::string &line)
    {
        const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
        if (!out || out == INVALID_HANDLE_VALUE)
            return;
        std::string buf = line + "\n";
        DWORD written = 0;
        WriteFile(out, buf.data(), static_cast<DWORD>(buf.size()), &written, nullptr);
    }

    // Windowless setup mode for launchers (e.g. RecompLauncher): --prepare [--game=<iso> | --game <iso>]
    int runPrepare(const fs::path &root, const std::wstring &isoArg)
    {
        if (disc::installed(root))
        {
            writeLine("progress 1 Already built");
            return 0;
        }
        if (isoArg.empty())
        {
            writeLine("wrong-input game Missing path to your US Lethal Skies ISO (SLUS-20386).");
            return 1;
        }
        writeLine("progress 0.01 Checking your ISO");
        std::atomic<uint64_t> done = 0, total = 0;
        std::atomic<bool> cancel = false, finished = false;
        std::wstring result;
        std::thread worker([&] { result = disc::unpack(isoArg, root, done, total, cancel), finished = true; });
        int lastPct = -1;
        while (!finished)
        {
            const uint64_t t = total, d = done;
            if (t > 0)
            {
                const int pct = static_cast<int>(std::min<uint64_t>(99, d * 100 / t));
                if (pct != lastPct)
                {
                    lastPct = pct;
                    const double frac = 0.02 + 0.96 * (static_cast<double>(d) / static_cast<double>(t));
                    char line[96];
                    snprintf(line, sizeof(line), "progress %.2f Unpacking game files (%d%%)", frac, pct);
                    writeLine(line);
                }
            }
            Sleep(100);
        }
        worker.join();
        if (!result.empty())
        {
            std::string msg = toUtf8(result);
            for (char &c : msg)
                if (c == '\r' || c == '\n')
                    c = ' ';
            const bool badInput = result.rfind(L"This file is not an ISO", 0) == 0 ||
                                  result.rfind(L"This ISO is damaged", 0) == 0 ||
                                  result.rfind(L"This is another disc", 0) == 0 ||
                                  result.rfind(L"This is the right game, but", 0) == 0 ||
                                  result.rfind(L"The ISO cannot be opened", 0) == 0;
            writeLine((badInput ? "wrong-input game " : "") + msg);
            return 1;
        }
        writeLine("progress 1 Ready to play");
        return 0;
    }
}

int WINAPI wWinMain(HINSTANCE self, HINSTANCE, PWSTR, int)
{
    wchar_t me[4096] = {};
    GetModuleFileNameW(nullptr, me, 4096);
    s_root = fs::path(me).parent_path();
    int argc = 0;
    PWSTR *const argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    bool prepareMode = false;
    std::wstring gameArg;
    if (argv)
    {
        for (int i = 1; i < argc; ++i)
        {
            const std::wstring a = argv[i];
            if (a == L"--prepare")
                prepareMode = true;
            else if (a.rfind(L"--game=", 0) == 0)
                gameArg = a.substr(7);
            else if (a == L"--game" && i + 1 < argc)
                gameArg = argv[++i];
        }
    }
    if (prepareMode)
    {
        const int rc = runPrepare(s_root, gameArg);
        if (argv)
            LocalFree(argv);
        return rc;
    }
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ULONG_PTR token = 0;
    const Gdiplus::GdiplusStartupInput input;
    Gdiplus::GdiplusStartup(&token, &input, nullptr);
    s_plane = loadPlane(self);

    WNDCLASSEXW c{sizeof(c)};
    c.lpfnWndProc = proc;
    c.hInstance = self;
    c.hIcon = LoadIconW(self, MAKEINTRESOURCEW(1));
    c.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    c.lpszClassName = L"LivingLethalSkiesLauncher";
    RegisterClassExW(&c);
    // Started twice: the first one comes to the front.
    if (const HWND other = FindWindowW(c.lpszClassName, nullptr); other && IsWindowVisible(other))
        return SetForegroundWindow(other), 0;

    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    s_dpi = static_cast<int>(GetDpiForSystem());
    RECT r{0, 0, px(kWide), px(kHigh)};
    AdjustWindowRectExForDpi(&r, style, FALSE, 0, static_cast<UINT>(s_dpi));
    const int w = r.right - r.left, h = r.bottom - r.top;
    s_window = CreateWindowExW(0, c.lpszClassName, L"Living Lethal Skies", style, (GetSystemMetrics(SM_CXSCREEN) - w) / 2, (GetSystemMetrics(SM_CYSCREEN) - h) / 2, w, h, nullptr, nullptr, self, nullptr);
    const BOOL dark = TRUE;
    DwmSetWindowAttribute(s_window, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
    const auto make = [&](const wchar_t *text, int id) {
        const HWND b = CreateWindowExW(0, L"BUTTON", text, WS_CHILD | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 10, 10, s_window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), self, nullptr);
        SetWindowSubclass(b, overButton, static_cast<UINT_PTR>(id), 0);
        return b;
    };
    s_main = make(L"Choose ISO", kMain), s_folder = make(L"HD textures", kFolder), s_iso = make(L"Set up again", kIso);
    s_make = make(L"Make from my disc", kMake), s_zip = make(L"Install from ZIP", kZip), s_back = make(L"Back", kReturn), s_open = make(L"Open folder", kOpen); // in the order of the Tab key
    place();
    ShowWindow(s_main, SW_SHOWNA);
    DragAcceptFiles(s_window, TRUE);
    hdpack::open(s_root, false);
    s_hd = hdpack::status();
    show(disc::installed(s_root) ? State::ready : State::needIso);
    ShowWindow(s_window, SW_SHOWNORMAL);
    SetFocus(s_main);
    SetTimer(s_window, kTick, 100, nullptr);
    if (argv && argc > 1)
        unpack(argv[1]); // an ISO dropped on the program
    if (argv)
        LocalFree(argv);

    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0)
        if (!IsDialogMessageW(s_window, &m))
        {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    s_plane.reset();
    Gdiplus::GdiplusShutdown(token);
    CoUninitialize();
    return 0;
}
