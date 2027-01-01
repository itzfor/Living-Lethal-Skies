// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
#ifndef PS2_PLACES_H
#define PS2_PLACES_H

// Where the program finds and leaves its own files. Two ways of lying about:
//   workshop      the current folder holds textures/remaster, logs beside it, the disc's files are named on the command line
//   clean folder  <root>/bin/<this program>, <root>/data (our models, lists, light), <root>/HD Textures (pictures the player made), <root>/disc,
//                 <root>/Saves, <root>/logs. Made by release/make_release.py, filled by the launcher.

#include <filesystem>
#include <string>
#if defined(_WIN32)
// By hand: windows.h and raylib do not go together.
extern "C" __declspec(dllimport) unsigned long __stdcall GetModuleFileNameW(struct HINSTANCE__ *, wchar_t *, unsigned long);
extern "C" __declspec(dllimport) void *__stdcall CreateMutexW(struct _SECURITY_ATTRIBUTES *, int, const wchar_t *);
extern "C" __declspec(dllimport) unsigned long __stdcall GetLastError();
#endif

namespace ps2x_places
{
    // Empty in the workshop.
    inline const std::filesystem::path &root()
    {
        static const std::filesystem::path found = []() -> std::filesystem::path {
#if defined(_WIN32)
            wchar_t exe[4096] = {};
            const unsigned long n = GetModuleFileNameW(nullptr, exe, 4096u);
            std::error_code ec;
            const std::filesystem::path bin = n > 0u && n < 4096u ? std::filesystem::path(exe).parent_path() : std::filesystem::path{};
            if (bin.filename() == L"bin" && std::filesystem::exists(bin.parent_path() / "data" / "hud.txt", ec))
                return bin.parent_path();
#endif
            return {};
        }();
        return found;
    }
    inline bool released() { return !root().empty(); }

    // First thing in main: everything else is found from the current folder.
    inline void enter()
    {
        if (!released())
            return;
        std::error_code ec;
        std::filesystem::current_path(root(), ec);
        std::filesystem::create_directories("logs", ec);
    }

    // One of our files or pictures, "looks/plane.txt", "world/plane_f14d_h_gray.png". Ours come first: old lists copied into HD Textures do no harm.
    inline std::string art(const std::string &name)
    {
        if (!released())
            return "textures/remaster/" + name;
        std::error_code ec;
        const std::string ours = "data/" + name;
        return std::filesystem::exists(root() / ours, ec) ? /* from the root: some ask before enter() */ ours : "HD Textures/" + name;
    }
    // A folder of pictures made from the game's own.
    inline std::string made(const std::string &folder) { return (released() ? "HD Textures/" : "textures/remaster/") + folder; }
    inline std::string log(const std::string &name) { return released() ? "logs/" + name : name; }
}

#endif
