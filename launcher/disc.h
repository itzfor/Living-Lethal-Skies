// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
#pragma once
// The player's own copy of the disc (an ISO image): checks it and unpacks what the game needs. The ISO is only read.
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <string>

namespace disc
{
    // Unpacks into <root>/disc. Empty when all is there, else why not, for the player to read. The parts lie in <root>/disc.part until the last one is
    // written; the game's program goes over last, so a setup that was broken off never looks finished.
    std::wstring unpack(const std::filesystem::path &iso, const std::filesystem::path &root, std::atomic<uint64_t> &done, std::atomic<uint64_t> &total,
                        const std::atomic<bool> &cancel);
    bool installed(const std::filesystem::path &root);
}
