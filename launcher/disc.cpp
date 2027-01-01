// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
#include "disc.h"
#include <algorithm>
#include <cstring>
#include <fstream>
#include <system_error>
#include <vector>
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#pragma comment(lib, "bcrypt.lib")

namespace fs = std::filesystem;
namespace
{
    constexpr uint32_t kSector = 2048u, kProgramSize = 7536986u;
    constexpr const char *kProgram = "SLUS_203.86", *kProgramMd5 = "26e02db704fa3651e5a28331f6512f6f";
    constexpr const char *kFiller = "DVDUMMY.BIN"; // 1 GB of nothing, which put the rest where the console reads fastest
    constexpr const char *kTops[] = {"DATA", "MODULE", "SOUND", "SYSTEM.CNF", kProgram}; // the program last

    struct Entry
    {
        std::string name; // "DATA/DUAL/..."
        uint32_t at = 0, size = 0;
        bool folder = false;
    };
    uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | static_cast<uint32_t>(p[3]) << 24; }

    struct Image
    {
        std::ifstream in;
        uint64_t size = 0;
        bool read(uint64_t at, void *to, size_t n)
        {
            in.clear();
            in.seekg(static_cast<std::streamoff>(at));
            in.read(static_cast<char *>(to), static_cast<std::streamsize>(n));
            return static_cast<size_t>(in.gcount()) == n;
        }
    };

    // Only names a PS2 disc can have: nothing that leads out of the folder.
    bool nameOk(const std::string &n)
    {
        return !n.empty() && n[0] != '.' && std::all_of(n.begin(), n.end(), [](unsigned char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || c == '-' || c == '.'; });
    }
    bool list(Image &image, uint32_t at, uint32_t size, const std::string &under, int depth, std::vector<Entry> &out)
    {
        if (depth > 8 || size > 4u << 20 || out.size() > 20000u)
            return false;
        std::vector<uint8_t> d(size);
        if (!image.read(uint64_t(at) * kSector, d.data(), size))
            return false;
        for (size_t i = 0; i < size;)
        {
            const size_t n = d[i];
            if (n == 0) // the rest of this sector is empty
            {
                i = (i / kSector + 1) * kSector;
                continue;
            }
            if (n < 34 || i + n > size || 33u + d[i + 32] > n)
                return false;
            Entry e;
            e.at = le32(&d[i + 2]), e.size = le32(&d[i + 10]), e.folder = (d[i + 25] & 2) != 0;
            std::string name(reinterpret_cast<const char *>(&d[i + 33]), d[i + 32]);
            i += n;
            if (name.size() == 1 && (name[0] == 0 || name[0] == 1))
                continue; // the folder itself and the one above
            name = name.substr(0, name.find(';'));
            if (!nameOk(name))
                return false;
            e.name = under + name;
            out.push_back(e);
            if (e.folder && !list(image, e.at, e.size, e.name + "/", depth + 1, out))
                return false;
        }
        return true;
    }

    std::string md5(const std::vector<uint8_t> &data)
    {
        uint8_t sum[16] = {};
        if (BCryptHash(BCRYPT_MD5_ALG_HANDLE, nullptr, 0, const_cast<PUCHAR>(data.data()), static_cast<ULONG>(data.size()), sum, 16) != 0)
            return {};
        std::string text;
        for (const uint8_t b : sum)
            text += "0123456789abcdef"[b >> 4], text += "0123456789abcdef"[b & 15];
        return text;
    }
    std::wstring wide(const std::string &s)
    {
        std::wstring w(static_cast<size_t>(MultiByteToWideChar(CP_ACP, 0, s.data(), static_cast<int>(s.size()), nullptr, 0)), L' ');
        MultiByteToWideChar(CP_ACP, 0, s.data(), static_cast<int>(s.size()), w.data(), static_cast<int>(w.size()));
        return w;
    }
    std::wstring cannotWrite(const std::error_code &ec)
    {
        return L"Windows does not let the launcher write into its own folder. Move the Living Lethal Skies folder somewhere else, for example to C:\\Games.\n(" + wide(ec.message()) + L")";
    }

    std::wstring work(const fs::path &iso, const fs::path &root, const fs::path &part, std::atomic<uint64_t> &done, std::atomic<uint64_t> &total, const std::atomic<bool> &cancel)
    {
        const std::wstring notIso = L"This file is not an ISO image of a disc. If it is packed (zip, 7z, chd, cso), unpack it first.";
        const std::wstring cutOff = L"This ISO is damaged or not complete. Make or copy it again.";
        std::error_code ec;
        Image image;
        image.in.open(iso, std::ios::binary);
        image.size = fs::file_size(iso, ec);
        if (!image.in || ec)
            return L"The ISO cannot be opened. Is another program using it?";
        uint8_t head[kSector];
        if (!image.read(16u * kSector, head, sizeof(head)) || std::memcmp(head + 1, "CD001", 5) != 0)
            return notIso;
        std::vector<Entry> all;
        if (!list(image, le32(head + 158), le32(head + 166), "", 0, all))
            return cutOff;
        const auto find = [&](const char *name) { return std::find_if(all.begin(), all.end(), [&](const Entry &e) { return e.name == name; }); };
        const auto program = find(kProgram), about = find("SYSTEM.CNF");
        if (program == all.end())
        {
            std::string text(about != all.end() ? std::min(about->size, 512u) : 0u, ' ');
            if (!text.empty())
                image.read(uint64_t(about->at) * kSector, text.data(), text.size());
            const size_t from = text.find("cdrom0:\\");
            std::string id = from == std::string::npos ? "" : text.substr(from + 8, text.find(';', from) - from - 8);
            id = nameOk(id) && id.size() < 24 ? id : "";
            return L"This is another disc" + (id.empty() ? L"" : L" (" + wide(id) + L")") + L". The game needs the US version of Lethal Skies: Elite Pilot - Team SW (SLUS_203.86).";
        }
        for (const Entry &e : all)
            if (uint64_t(e.at) * kSector + e.size > image.size)
                return cutOff;
        std::vector<uint8_t> buffer(program->size == kProgramSize ? kProgramSize : 0u);
        if (buffer.empty() || !image.read(uint64_t(program->at) * kSector, buffer.data(), buffer.size()) || md5(buffer) != kProgramMd5)
            return L"This is the right game, but a changed or damaged copy. The game needs an ISO made from the original US disc.";

        uint64_t need = 0;
        for (const Entry &e : all)
            need += e.folder || e.name == kFiller ? 0u : e.size;
        total = need;
        fs::remove_all(part, ec); // left by a setup that was broken off
        fs::create_directories(part, ec);
        if (ec)
            return cannotWrite(ec);
        if (const fs::space_info space = fs::space(root, ec); !ec && space.available < need + (100u << 20))
            return L"There is not enough room on this drive: the game needs " + std::to_wstring((need + (100u << 20)) / 1000000u) + L" MB.";
        buffer.resize(4u << 20);
        for (const Entry &e : all)
        {
            if (e.name == kFiller)
                continue;
            const fs::path to = part / e.name;
            if (e.folder)
            {
                fs::create_directories(to, ec);
                if (ec)
                    return cannotWrite(ec);
                continue;
            }
            std::ofstream out(to, std::ios::binary);
            for (uint64_t k = 0; k < e.size;)
            {
                if (cancel)
                    return L"Setup was stopped. Nothing is lost: choose the ISO again when you like.";
                const size_t n = static_cast<size_t>(std::min<uint64_t>(buffer.size(), e.size - k));
                if (!image.read(uint64_t(e.at) * kSector + k, buffer.data(), n))
                    return cutOff;
                out.write(reinterpret_cast<const char *>(buffer.data()), static_cast<std::streamsize>(n));
                k += n;
                done += n;
            }
            out.close();
            if (!out || fs::file_size(to, ec) != e.size)
                return L"A file could not be written. Is the drive full?";
        }
        // Only these names are replaced: whatever else lies in the folder, perhaps the ISO itself, is left alone.
        const fs::path disc = root / "disc";
        fs::create_directories(disc, ec);
        fs::remove(disc / kProgram, ec);
        for (const char *const top : kTops)
        {
            if (!fs::exists(part / top, ec))
                return cutOff;
            fs::remove_all(disc / top, ec);
            fs::rename(part / top, disc / top, ec);
            for (int k = 0; ec && k < 20; ++k) // a virus scanner may still be reading the new files
            {
                Sleep(250);
                fs::rename(part / top, disc / top, ec);
            }
            if (ec)
                return cannotWrite(ec);
        }
        return {};
    }
}

bool disc::installed(const fs::path &root)
{
    std::error_code ec;
    for (const char *const top : kTops)
        if (!fs::exists(root / "disc" / top, ec))
            return false;
    return fs::file_size(root / "disc" / kProgram, ec) == kProgramSize && !ec;
}

std::wstring disc::unpack(const fs::path &iso, const fs::path &root, std::atomic<uint64_t> &done, std::atomic<uint64_t> &total, const std::atomic<bool> &cancel)
{
    const fs::path part = root / "disc.part";
    std::wstring why;
    done = total = 0;
    try
    {
        why = work(iso, root, part, done, total, cancel);
    }
    catch (const std::exception &e)
    {
        why = L"Setup failed: " + wide(e.what());
    }
    std::error_code ec;
    fs::remove_all(part, ec);
    return why;
}
