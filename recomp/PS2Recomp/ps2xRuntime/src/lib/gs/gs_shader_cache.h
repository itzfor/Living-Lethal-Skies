// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
#pragma once
// Shaders take seconds to compile (the big ones 4 s and more). Compiled once, their code is kept in the folder shader_cache beside the program, under a
// name made of everything it depends on: source, defines, entry, target, flags, compiler. A changed shader is simply another file.
// The folder may be deleted at any time. PS2X_NO_SHADER_CACHE=1: compile always.
#include <d3dcompiler.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

inline HRESULT cachedD3DCompile(const void *source, SIZE_T size, const char *name, const D3D_SHADER_MACRO *defines, ID3DInclude *include, const char *entry,
                                const char *target, UINT flags, UINT flags2, ID3DBlob **code, ID3DBlob **errors)
{
    static const bool off = std::getenv("PS2X_NO_SHADER_CACHE") != nullptr;
    if (off || include)
        return D3DCompile(source, size, name, defines, include, entry, target, flags, flags2, code, errors);
    uint64_t a = 14695981039346656037ull, b = 0x9E3779B97F4A7C15ull;
    const auto add = [&](const void *data, size_t n) {
        const auto *p = static_cast<const uint8_t *>(data);
        for (size_t i = 0; i < n; ++i)
            a = (a ^ p[i]) * 1099511628211ull, b = (b + p[i] + 1u) * 0xD6E8FEB86659FD93ull, b ^= b >> 32;
    };
    const auto text = [&](const char *t) { t = t ? t : ""; add(t, std::strlen(t) + 1u); };
    const auto sumOf = [](const void *data, size_t n) {
        uint64_t h = 14695981039346656037ull;
        for (size_t i = 0; i < n; ++i)
            h = (h ^ static_cast<const uint8_t *>(data)[i]) * 1099511628211ull;
        return h;
    };
    const uint64_t numbers[] = {size, flags, flags2, D3D_COMPILER_VERSION};
    add(numbers, sizeof(numbers));
    add(source, size);
    text(entry), text(target);
    for (const D3D_SHADER_MACRO *d = defines; d && d->Name; ++d)
        text(d->Name), text(d->Definition);

    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::error_code ec;
    const std::filesystem::path folder = std::filesystem::path(exe).parent_path() / L"shader_cache";
    char file[64];
    std::snprintf(file, sizeof(file), "%016llx%016llx.bin", static_cast<unsigned long long>(a), static_cast<unsigned long long>(b));
    const std::filesystem::path path = folder / file;
    {
        std::ifstream in(path, std::ios::binary);
        std::vector<char> kept((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        uint64_t sum = 0; // the last 8 bytes: a damaged file is made anew
        if (kept.size() > 8u)
            std::memcpy(&sum, kept.data() + kept.size() - 8u, 8u), kept.resize(kept.size() - 8u);
        if (sum && sum == sumOf(kept.data(), kept.size()) && SUCCEEDED(D3DCreateBlob(kept.size(), code)))
        {
            std::memcpy((*code)->GetBufferPointer(), kept.data(), kept.size());
            if (errors)
                *errors = nullptr;
            return S_OK;
        }
    }
    const HRESULT made = D3DCompile(source, size, name, defines, include, entry, target, flags, flags2, code, errors);
    if (SUCCEEDED(made) && code && *code)
    {
        // Written under another name first: two games, or one that is closed meanwhile, never leave half a file behind.
        static std::atomic<uint32_t> number{0};
        const std::filesystem::path part = folder / (std::string(file) + "." + std::to_string(GetCurrentProcessId()) + "." + std::to_string(++number));
        std::filesystem::create_directories(folder, ec);
        bool good = false;
        {
            std::ofstream out(part, std::ios::binary);
            out.write(static_cast<const char *>((*code)->GetBufferPointer()), static_cast<std::streamsize>((*code)->GetBufferSize()));
            const uint64_t sum = sumOf((*code)->GetBufferPointer(), (*code)->GetBufferSize());
            out.write(reinterpret_cast<const char *>(&sum), 8);
            out.close();
            good = !out.fail();
        }
        if (good)
            std::filesystem::rename(part, path, ec);
        if (!good || ec)
            std::filesystem::remove(part, ec);
    }
    return made;
}
