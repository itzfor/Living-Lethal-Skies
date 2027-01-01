// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
// disc_test <the real iso> <the workshop's folder> <an empty folder to work in>
#include "disc.h"
#include <cstdio>
#include <fstream>
#include <thread>
#include <vector>
namespace fs = std::filesystem;
static int bad = 0;
static void check(bool ok, const char *what, const std::wstring &said = {})
{
    std::printf("%s  %s%s%ls\n", ok ? "ok  " : "BAD ", what, said.empty() ? "" : " -> ", said.c_str());
    bad += !ok;
}
static std::atomic<uint64_t> done, total;
static std::atomic<bool> cancel;
static std::wstring go(const fs::path &iso, const fs::path &to) { cancel = false; return disc::unpack(iso, to, done, total, cancel); }
static bool same(const fs::path &a, const fs::path &b)
{
    std::ifstream x(a, std::ios::binary), y(b, std::ios::binary);
    std::vector<char> p(1 << 20), q(1 << 20);
    if (!x || !y || fs::file_size(a) != fs::file_size(b))
        return false;
    while (x.read(p.data(), p.size()), y.read(q.data(), q.size()), x.gcount() == y.gcount() && x.gcount() > 0)
        if (std::memcmp(p.data(), q.data(), static_cast<size_t>(x.gcount())) != 0)
            return false;
    return x.gcount() == 0 && y.gcount() == 0;
}
int wmain(int, wchar_t **v)
{
    const fs::path iso = v[1], shop = v[2], at = v[3], root = at / L"Spiele é 雨";
    fs::create_directories(root / "disc");
    std::ofstream(root / "disc" / "my own.iso") << "keep me";
    std::vector<char> head(24u << 20);
    std::ifstream(iso, std::ios::binary).read(head.data(), head.size());
    const auto part = [&](const char *name, std::vector<char> d) { std::ofstream(at / name, std::ios::binary).write(d.data(), d.size()); return at / name; };

    std::wstring s = go(part("cut.iso", head), root);
    check(!s.empty() && !disc::installed(root), "an ISO that is cut off", s);
    std::vector<char> other = head;
    for (const char *const id : {"SLUS_203.86", "slus_203.86"})
        for (size_t i = 0; i + 11 < other.size(); ++i)
            if (std::memcmp(&other[i], id, 11) == 0)
                std::memcpy(&other[i], "SLES_123.45", 11);
    s = go(part("other.iso", other), root);
    check(s.find(L"SLES_123.45") != s.npos, "another disc", s);
    s = go(part("text.iso", std::vector<char>(100000, 'x')), root);
    check(s.find(L"not an ISO") != s.npos, "not an ISO", s);
    std::vector<char> evil = head;
    for (size_t i = 600u * 2048u; i + 6 < 700u * 2048u; ++i)
        if (std::memcmp(&evil[i], "MODULE", 6) == 0)
            std::memcpy(&evil[i], "..\\..\\", 6);
    for (size_t i = 0; i + 6 < 600u * 2048u; ++i)
        if (std::memcmp(&evil[i], "MODULE", 6) == 0)
            std::memcpy(&evil[i], "..\\..\\", 6);
    s = go(part("evil.iso", evil), root);
    check(!s.empty() && !disc::installed(root), "names that lead out of the folder", s);
    check(!go(at / "none.iso", root).empty(), "no such file");
    s = go(iso, at / "text.iso" / "x");
    check(!s.empty(), "a folder that cannot be written", s);

    cancel = false;
    std::thread t([&] { s = disc::unpack(iso, root, done, total, cancel); });
    while (done < (200u << 20) && !t.joinable()) {}
    while (done < (200u << 20)) std::this_thread::yield();
    cancel = true;
    t.join();
    check(!s.empty() && !disc::installed(root) && !fs::exists(root / "disc.part"), "broken off half way", s);

    s = go(iso, root);
    check(s.empty() && disc::installed(root) && done == total, "the real one, a second go", s);
    size_t n = 0, differ = 0;
    for (const auto &f : fs::recursive_directory_iterator(root / "disc"))
        if (f.is_regular_file() && f.path().filename() != "my own.iso")
            ++n, differ += !same(f.path(), shop / fs::relative(f.path(), root / "disc"));
    std::printf("      %zu files, %zu differ\n", n, differ);
    check(n == 281 && differ == 0, "every file as in the workshop");
    check(fs::exists(root / "disc" / "my own.iso"), "a file of the player's in disc is left alone");
    std::printf(bad ? "%d BAD\n" : "all ok\n", bad);
    return bad;
}
