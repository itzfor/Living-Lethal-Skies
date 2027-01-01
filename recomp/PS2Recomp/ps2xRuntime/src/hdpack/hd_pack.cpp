// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
#include "hd_pack.h"
#include "miniz/miniz.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <vector>
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#include <shobjidl.h>
#include <winhttp.h>
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "shell32.lib")

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace
{
    using hdpack::State;
    constexpr uint64_t kSpare = 200ull << 20, kPartMost = 2ull << 30;
    constexpr const char *kFolders[] = {"ground", "world", "objects", "menu", "films", "surface", "models"};
    constexpr const char *kMadeHere = "made on this PC", *kPartly = "partly made on this PC";
    constexpr const char *kWaiting = "The download is finished. Restart the game to install the textures.";
    constexpr float kFetched = 0.85f, kMerged = 0.88f, kChecked = 0.91f, kUnpacked = 0.99f; // the one bar of a download: how far it is after each step
    constexpr wchar_t kGame[] = L"LivingLethalSkies.game";

    struct Stop // cancelled by the player
    {
    };
    struct Trouble // for the player to read
    {
        std::string why;
    };

    struct Part
    {
        std::string name, url, sha;
        uint64_t size = 0;
    };
    struct Manifest
    {
        std::string version, sha;
        uint64_t total = 0, unpacked = 0;
        std::vector<Part> parts;
    };

    struct Service
    {
        std::mutex mutex; // guards shown, manifest, root, inGame
        hdpack::Status shown;
        Manifest manifest;
        fs::path root;
        bool inGame = false;
        std::atomic<bool> cancel{false}, busy{false};
        std::atomic<uint64_t> done{0}, total{0};
        std::thread worker, looker;
        std::atomic<bool> looking{false};
        ULONGLONG lookedAt = 0; // status(): the other program, the record on disk
        bool elsewhere = false;
        bool failed = false;
        json recordStamp; // of the record that was read last
        std::set<std::string> wanted; // small letters
        json folderStamp; // of the folders when their files were counted
        uint32_t foundAtStart = 0; // what the running game has loaded
    };
    Service &the() // never destroyed: the game may end while a thread is still at it, and everything can be taken up again
    {
        static Service *const s = new Service;
        return *s;
    }

    // ---- small things ----

    std::string narrow(const std::wstring &w)
    {
        std::string s(static_cast<size_t>(WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr)), ' ');
        WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), static_cast<int>(s.size()), nullptr, nullptr);
        return s;
    }
    std::wstring wide(const std::string &s)
    {
        std::wstring w(static_cast<size_t>(MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0)), L' ');
        MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), static_cast<int>(w.size()));
        return w;
    }
    std::string bytes(uint64_t n)
    {
        char t[32];
        if (n >= 1000000000ull)
            std::snprintf(t, sizeof(t), "%.1f GB", static_cast<double>(n) / 1e9);
        else
            std::snprintf(t, sizeof(t), "%.0f MB", static_cast<double>(n) / 1e6);
        return t;
    }
    void checkCancel()
    {
        if (the().cancel)
            throw Stop{};
    }
    void stage(State state, std::string text, float from, float to, uint64_t total = 0, bool pictures = false, uint64_t done = 0)
    {
        Service &s = the();
        const std::lock_guard<std::mutex> hold(s.mutex);
        s.done = done;
        s.total = total;
        s.shown.state = state;
        s.shown.stage = std::move(text);
        s.shown.pictures = pictures;
        s.shown.from = from, s.shown.to = to;
    }
    fs::path workFolder(const fs::path &root) { return root / "HD Textures.work"; }
    fs::path hdFolder(const fs::path &root) { return root / "HD Textures"; }
    fs::path recordFile(const fs::path &root) { return hdFolder(root) / "manifest.installed.json"; }
    uint64_t sizeOf(const fs::path &p)
    {
        std::error_code ec;
        const uint64_t n = fs::file_size(p, ec);
        return ec ? 0u : n;
    }
    json readJson(const fs::path &p)
    {
        std::ifstream in(p, std::ios::binary);
        json j = in ? json::parse(in, nullptr, false) : json();
        return j.is_object() ? j : json::object();
    }
    // Whole or not at all: written beside it, then renamed.
    void writeJson(const fs::path &p, const json &j)
    {
        const fs::path t = p.wstring() + L".tmp";
        std::error_code ec;
        fs::create_directories(p.parent_path(), ec);
        {
            std::ofstream out(t, std::ios::binary);
            out << j.dump();
            if (!out.flush())
                throw Trouble{"A file could not be written. Is the drive full, or the folder protected?"};
        }
        if (!MoveFileExW(t.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            throw Trouble{"A file could not be written. Is the folder protected?"};
    }
    std::string text(const json &j, const char *key)
    {
        const auto at = j.find(key);
        return at != j.end() && at->is_string() ? at->get<std::string>() : std::string();
    }
    uint64_t number(const json &j, const char *key)
    {
        const auto at = j.find(key);
        return at != j.end() && at->is_number_unsigned() ? at->get<uint64_t>() : 0u;
    }
    bool plainName(const std::string &n)
    {
        return !n.empty() && n.size() < 100 && n[0] != '.' && n.back() != '.' && std::all_of(n.begin(), n.end(), [](unsigned char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || c == '-' || c == '.'; });
    }
    // "ground/map01.bin": one of our folders and a picture or its data.
    bool textureName(const std::string &n)
    {
        const size_t cut = n.find('/');
        if (cut == n.npos || std::none_of(std::begin(kFolders), std::end(kFolders), [&](const char *f) { return n.compare(0, cut, f) == 0; }))
            return false;
        const std::string file = n.substr(cut + 1);
        return plainName(file) && (file.ends_with(".png") || file.ends_with(".bin") || file.ends_with(".txt"));
    }

    // One at a time, over both programs. A mutex belongs to its thread: made and let go by the worker.
    struct Lock
    {
        HANDLE h = nullptr;
        Lock(const fs::path &root, DWORD wait) // for this folder
        {
            std::error_code ec;
            const fs::path whole = fs::weakly_canonical(root, ec);
            uint64_t sum = 0xCBF29CE484222325ull;
            for (const wchar_t c : (ec ? root : whole).wstring())
                sum = (sum ^ static_cast<uint64_t>(towlower(c))) * 0x100000001B3ull;
            h = CreateMutexW(nullptr, FALSE, (L"LivingLethalSkies.textures." + std::to_wstring(sum)).c_str());
            const DWORD r = h ? WaitForSingleObject(h, wait) : WAIT_FAILED;
            if (r != WAIT_OBJECT_0 && r != WAIT_ABANDONED && h)
                CloseHandle(h), h = nullptr;
        }
        ~Lock()
        {
            if (h)
                ReleaseMutex(h), CloseHandle(h);
        }
        Lock(const Lock &) = delete;
        Lock &operator=(const Lock &) = delete;
    };
    bool gameRuns()
    {
        const HANDLE h = OpenMutexW(SYNCHRONIZE, FALSE, kGame);
        if (h)
            CloseHandle(h);
        return h != nullptr;
    }

    struct Sha
    {
        BCRYPT_HASH_HANDLE h = nullptr;
        Sha() { BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &h, nullptr, 0, nullptr, 0, 0); }
        ~Sha() { BCryptDestroyHash(h); }
        Sha(const Sha &) = delete;
        Sha &operator=(const Sha &) = delete;
        void add(const void *p, size_t n) { BCryptHashData(h, static_cast<PUCHAR>(const_cast<void *>(p)), static_cast<ULONG>(n), 0); }
        std::string end()
        {
            uint8_t sum[32] = {};
            BCryptFinishHash(h, sum, 32, 0);
            std::string t;
            for (const uint8_t b : sum)
                t += "0123456789abcdef"[b >> 4], t += "0123456789abcdef"[b & 15];
            return t;
        }
    };
    std::string shaOf(const fs::path &p, bool shown = true)
    {
        std::ifstream in(p, std::ios::binary);
        std::vector<char> buffer(4u << 20);
        Sha sha;
        while (in)
        {
            checkCancel();
            in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
            sha.add(buffer.data(), static_cast<size_t>(in.gcount()));
            if (shown)
                the().done += static_cast<uint64_t>(in.gcount());
        }
        return sha.end();
    }

    // ---- network ----

    struct Web
    {
        HINTERNET h = nullptr;
        explicit Web(HINTERNET v) : h(v) {}
        ~Web()
        {
            if (h)
                WinHttpCloseHandle(h);
        }
        Web(const Web &) = delete;
        Web &operator=(const Web &) = delete;
        operator HINTERNET() const { return h; }
    };
    bool urlOk(const std::string &u) // plain http only from this computer: the tests
    {
        return u.size() < 2000 && (u.starts_with("https://") || u.starts_with("http://127.0.0.1:"));
    }

    // GET from byte "from" on. begin(status, begins at this byte): false = not wanted. Returns the HTTP status, 0 when the line broke.
    int get(const std::string &url, uint64_t from, const std::function<bool(int, uint64_t)> &begin, const std::function<void(const char *, size_t)> &data)
    {
        const std::wstring u = wide(url);
        wchar_t host[256] = {}, path[2048] = {};
        URL_COMPONENTS c{sizeof(c)};
        c.lpszHostName = host, c.dwHostNameLength = 256, c.lpszUrlPath = path, c.dwUrlPathLength = 2048;
        if (!urlOk(url) || !WinHttpCrackUrl(u.c_str(), 0, 0, &c))
            throw Trouble{"The address of the download is not valid."};
        const Web session(WinHttpOpen(L"LivingLethalSkies/1", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0));
        WinHttpSetTimeouts(session, 8000, 8000, 8000, 5000); // short: Cancel is seen between two tries
        const Web connection(WinHttpConnect(session, host, c.nPort, 0));
        const Web request(WinHttpOpenRequest(connection, L"GET", path, nullptr, nullptr, nullptr, c.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0));
        if (!request) // (follows 302 by itself, never from https to http)
            return 0;
        const std::wstring range = from ? L"Range: bytes=" + std::to_wstring(from) + L"-" : std::wstring();
        if (!WinHttpSendRequest(request, from ? range.c_str() : nullptr, from ? static_cast<DWORD>(-1) : 0, nullptr, 0, 0, 0) || !WinHttpReceiveResponse(request, nullptr))
            return 0;
        DWORD status = 0, n = sizeof(status);
        WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &n, nullptr);
        uint64_t at = 0;
        if (status == 206)
        {
            wchar_t t[128] = {};
            n = sizeof(t) - 2;
            unsigned long long first = 0;
            if (WinHttpQueryHeaders(request, WINHTTP_QUERY_CONTENT_RANGE, nullptr, t, &n, nullptr) && swscanf_s(t, L"bytes %llu-", &first) == 1)
                at = first;
        }
        if (!begin(static_cast<int>(status), at))
            return static_cast<int>(status);
        std::vector<char> buffer(256u << 10);
        for (;;)
        {
            checkCancel();
            DWORD got = 0;
            if (!WinHttpReadData(request, buffer.data(), static_cast<DWORD>(buffer.size()), &got))
                return 0;
            if (got == 0)
                return static_cast<int>(status);
            data(buffer.data(), got);
        }
    }

    std::string address(const fs::path &root)
    {
        std::ifstream in(root / "data" / "hd_pack.txt");
        for (std::string line; std::getline(in, line);)
        {
            while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
                line.pop_back();
            if (!line.empty() && line[0] != '#')
                return urlOk(line) ? line : std::string();
        }
        return {};
    }

    Manifest fetchManifest(const fs::path &root)
    {
        const std::string url = address(root);
        if (url.empty())
            throw Trouble{"No download has been set up for this version of the game."};
        std::string body;
        const int status = get(url, 0, [](int s, uint64_t) { return s == 200; }, [&](const char *p, size_t n) {
            if (body.size() + n > 1u << 20)
                throw Trouble{"The list of the download cannot be read."};
            body.append(p, n);
        });
        if (status == 0)
            throw Trouble{"No connection to the download server. Is this PC online?"};
        if (status != 200)
            throw Trouble{"The download is not there at the moment (server says " + std::to_string(status) + ")."};
        const json j = json::parse(body, nullptr, false);
        const Trouble bad{"The list of the download cannot be read."};
        if (!j.is_object())
            throw bad;
        Manifest m;
        m.version = text(j, "version"), m.sha = text(j, "sha256"), m.total = number(j, "total_size_bytes"), m.unpacked = number(j, "extracted_size_bytes");
        const auto hex = [](std::string &t) {
            std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return static_cast<char>(tolower(c)); });
            return t.size() == 64 && t.find_first_not_of("0123456789abcdef") == t.npos;
        };
        const auto parts = j.find("parts");
        if (!plainName(m.version) || m.version.size() > 24 || !hex(m.sha) || !m.unpacked || parts == j.end() || !parts->is_array() || parts->empty() || parts->size() > 200)
            throw bad;
        uint64_t sum = 0;
        for (const json &p : *parts)
        {
            Part one;
            if (!p.is_object())
                throw bad;
            one.name = text(p, "name"), one.url = text(p, "url"), one.sha = text(p, "sha256"), one.size = number(p, "size_bytes");
            if (plainName(one.url)) // only a name: the part lies next to the list
                one.url = url.substr(0, url.rfind('/') + 1) + one.url;
            if (!plainName(one.name) || !urlOk(one.url) || !hex(one.sha) || !one.size || one.size > kPartMost)
                throw bad;
            sum += one.size;
            m.parts.push_back(std::move(one));
        }
        if (sum != m.total)
            throw bad;
        return m;
    }

    void remember(const Manifest &m)
    {
        Service &s = the();
        const std::lock_guard<std::mutex> hold(s.mutex);
        s.manifest = m;
        s.shown.available = m.version, s.shown.download = m.total, s.shown.unpacked = m.unpacked;
    }

    void needRoom(const fs::path &root, uint64_t need)
    {
        std::error_code ec;
        const fs::space_info space = fs::space(root, ec);
        if (!ec && space.available < need)
            throw Trouble{"There is not enough room on this drive: " + bytes(need) + " are needed, " + bytes(space.available) + " are free."};
    }

    // ---- download ----

    void downloadPart(const Part &p, const fs::path &file, uint64_t before)
    {
        Service &s = the();
        for (int failures = 0;;)
        {
            checkCancel();
            uint64_t have = sizeOf(file);
            if (have > p.size)
                have = 0;
            s.done = before + have;
            if (have == p.size)
                return;
            HANDLE out = INVALID_HANDLE_VALUE;
            int status = 0;
            const uint64_t had = have;
            struct Closer
            {
                HANDLE &h;
                ~Closer()
                {
                    if (h != INVALID_HANDLE_VALUE)
                        CloseHandle(h);
                }
            };
            {
                const Closer closer{out};
                status = get(p.url, have, [&](int code, uint64_t at) {
                    if (code != 200 && code != 206)
                        return false;
                    if (code == 200 || at != have)
                    {
                        if (code == 206)
                            return false;
                        have = 0; // the server gives it only from the start
                    }
                    out = CreateFileW(file.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
                    LARGE_INTEGER to;
                    to.QuadPart = static_cast<LONGLONG>(have);
                    if (out == INVALID_HANDLE_VALUE || !SetFilePointerEx(out, to, nullptr, FILE_BEGIN) || !SetEndOfFile(out))
                        throw Trouble{"A file could not be written. Is the folder protected?"};
                    s.done = before + have;
                    return true; }, [&](const char *d, size_t n) {
                    DWORD wrote = 0;
                    if (have + n > p.size)
                        throw Trouble{"The server sent more than the list says. Please try again later."};
                    if (!WriteFile(out, d, static_cast<DWORD>(n), &wrote, nullptr) || wrote != n)
                        throw Trouble{"The download could not be written. Is the drive full?"};
                    have += n;
                    s.done = before + have; });
            }
            if (have == p.size)
                return;
            if (status == 416) // there is less than we have
            {
                std::error_code ec;
                fs::remove(file, ec);
            }
            else if (status >= 400 && status < 500 && status != 408 && status != 429)
                throw Trouble{"A part of the download is missing on the server (" + std::to_string(status) + ")."};
            failures = have > had ? 1 : failures + 1; // it moves: patience begins anew
            if (failures > 6)
                throw Trouble{"The connection broke off. What was downloaded is kept: press Download to go on."};
            for (int k = 0; k < failures * 10; ++k)
                checkCancel(), Sleep(100);
        }
    }

    // Leaves work/textures.zip, checked.
    void download(const fs::path &root, const Manifest &m)
    {
        Service &s = the();
        const fs::path work = workFolder(root), zip = work / "textures.zip", mark = work / "pack.json";
        std::error_code ec;
        if (text(readJson(mark), "sha256") != m.sha) // another pack, or none
        {
            fs::remove_all(work, ec);
            fs::create_directories(work, ec);
            if (ec)
                throw Trouble{"Windows does not let the game write into its own folder. Move it somewhere else, for example to C:\\Games."};
            writeJson(mark, {{"sha256", m.sha}, {"version", m.version}});
        }
        fs::remove(work / "ready.json", ec); // unpacked but not yet in place: this one is newer
        fs::remove_all(work / "new", ec);
        // What is there already: whole parts in the archive, then the parts beside it.
        size_t merged = 0;
        uint64_t inZip = 0;
        const uint64_t zipSize = sizeOf(zip);
        while (merged < m.parts.size() && inZip + m.parts[merged].size <= zipSize)
            inZip += m.parts[merged++].size;
        uint64_t missing = 0, largest = 0;
        for (size_t k = merged; k < m.parts.size(); ++k)
        {
            missing += m.parts[k].size - std::min(m.parts[k].size, sizeOf(work / m.parts[k].name));
            largest = std::max(largest, m.parts[k].size);
        }
        needRoom(root, missing + std::max(m.unpacked, largest) + kSpare);

        uint64_t before = inZip;
        for (size_t k = merged; k < m.parts.size(); before += m.parts[k].size, ++k)
            for (int round = 0;; ++round)
            {
                const Part &p = m.parts[k];
                const fs::path file = work / p.name;
                stage(State::downloading, "Step 1 of 3: Downloading", 0.0f, kFetched, m.total, false, before + std::min(p.size, sizeOf(file)));
                downloadPart(p, file, before);
                if (shaOf(file, false) == p.sha) // some seconds; the bar waits
                    break;
                fs::remove(file, ec);
                if (round == 1)
                    throw Trouble{"A part of the download arrived damaged twice. Please try again later."};
            }
        if (merged < m.parts.size())
        {
            stage(State::merging, "Step 2 of 3: Checking the files", kFetched, kMerged, m.total);
            const HANDLE out = CreateFileW(zip.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            LARGE_INTEGER to;
            to.QuadPart = static_cast<LONGLONG>(inZip); // what is behind it: half a part, from a merge that was broken off
            struct Closer
            {
                HANDLE h;
                ~Closer() { CloseHandle(h); }
            } closer{out};
            if (out == INVALID_HANDLE_VALUE || !SetFilePointerEx(out, to, nullptr, FILE_BEGIN) || !SetEndOfFile(out))
                throw Trouble{"A file could not be written. Is the folder protected?"};
            s.done = inZip;
            std::vector<char> buffer(4u << 20);
            for (size_t k = merged; k < m.parts.size(); ++k)
            {
                const fs::path file = work / m.parts[k].name;
                {
                    std::ifstream in(file, std::ios::binary);
                    uint64_t n = 0;
                    while (in)
                    {
                        checkCancel();
                        in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
                        const DWORD got = static_cast<DWORD>(in.gcount());
                        DWORD wrote = 0;
                        if (got && (!WriteFile(out, buffer.data(), got, &wrote, nullptr) || wrote != got))
                            throw Trouble{"The parts could not be put together. Is the drive full?"};
                        n += got;
                        s.done += got;
                    }
                    if (n != m.parts[k].size)
                        throw Trouble{"A part of the download cannot be read. Please try again."};
                }
                FlushFileBuffers(out); // only then is the part no longer needed
                fs::remove(file, ec);
            }
        }
        stage(State::checking, "Step 2 of 3: Checking the files", kMerged, kChecked, m.total);
        if (shaOf(zip) != m.sha)
        {
            fs::remove(zip, ec);
            throw Trouble{"The download is damaged and was deleted. Please try again."};
        }
    }

    // ---- unpacking ----

    struct Zip
    {
        FILE *f = nullptr;
        mz_zip_archive z{};
        bool ok = false;
        explicit Zip(const fs::path &p)
        {
            if (_wfopen_s(&f, p.c_str(), L"rb") != 0 || !f)
                return;
            z.m_pIO_opaque = f;
            z.m_pRead = [](void *o, mz_uint64 at, void *to, size_t n) -> size_t { return _fseeki64(static_cast<FILE *>(o), static_cast<long long>(at), SEEK_SET) ? 0u : fread(to, 1, n, static_cast<FILE *>(o)); };
            ok = mz_zip_reader_init(&z, sizeOf(p), 0) != 0;
        }
        ~Zip()
        {
            if (ok)
                mz_zip_reader_end(&z);
            if (f)
                fclose(f);
        }
        Zip(const Zip &) = delete;
        Zip &operator=(const Zip &) = delete;
    };

    // Unpacks into work/new and leaves work/ready.json. version: empty = as the archive says.
    void extract(const fs::path &root, const fs::path &file, std::string version, const std::string &step, float from)
    {
        const fs::path work = workFolder(root), to = work / "new";
        std::error_code ec;
        stage(State::extracting, step + "Unpacking", from, from);
        fs::remove(work / "ready.json", ec);
        fs::remove_all(to, ec);
        for (const char *const f : kFolders)
            fs::create_directories(to / f, ec);
        if (ec)
            throw Trouble{"Windows does not let the game write into its own folder. Move it somewhere else, for example to C:\\Games."};
        Zip zip(file);
        if (!zip.ok)
            throw Trouble{"This file is not a ZIP archive, or it is damaged."};
        struct Entry
        {
            mz_uint index;
            uint64_t size;
        };
        std::map<std::string, Entry> wanted;
        uint64_t total = 0;
        const mz_uint count = mz_zip_reader_get_num_files(&zip.z);
        if (count > 100000u)
            throw Trouble{"This ZIP does not hold HD textures."};
        for (mz_uint k = 0; k < count; ++k)
        {
            mz_zip_archive_file_stat st;
            if (!mz_zip_reader_file_stat(&zip.z, k, &st))
                throw Trouble{"This ZIP archive is damaged."};
            std::string n = st.m_filename;
            std::replace(n.begin(), n.end(), '\\', '/');
            if (n.empty() || n[0] == '/' || n.find(':') != n.npos || ("/" + n + "/").find("/../") != n.npos)
                throw Trouble{"This ZIP was not made for this game (a file name leads out of the folder). Nothing was changed."};
            if (st.m_is_directory)
                continue;
            if (!textureName(n) && n != "pack.json") // packed with a folder round it: "HD Textures/ground/map01.bin"
                n = n.substr(n.find('/') == n.npos ? 0 : n.find('/') + 1);
            if (n == "pack.json" && version.empty() && st.m_uncomp_size < 4096u)
            {
                char t[4096] = {};
                if (mz_zip_reader_extract_to_mem(&zip.z, k, t, sizeof(t), 0))
                {
                    const json j = json::parse(std::string(t, static_cast<size_t>(st.m_uncomp_size)), nullptr, false);
                    if (j.is_object() && plainName(text(j, "version")) && text(j, "version").size() <= 24)
                        version = text(j, "version");
                }
                continue;
            }
            if (!textureName(n))
                continue; // a READ ME, pictures of something else
            if (!st.m_is_supported || st.m_uncomp_size > kPartMost)
                throw Trouble{"This ZIP is packed in a way the game cannot read. Pack it as a plain ZIP without a password."};
            const auto was = wanted.find(n);
            total += st.m_uncomp_size - (was != wanted.end() ? was->second.size : 0u);
            wanted[n] = {k, st.m_uncomp_size};
        }
        if (wanted.empty())
            throw Trouble{"There are no HD textures in this ZIP."};
        needRoom(root, total + kSpare);
        stage(State::extracting, step + "Unpacking", from, kUnpacked, total);
        json files = json::array();
        for (const auto &[name, e] : wanted)
        {
            checkCancel();
            struct Out
            {
                FILE *f = nullptr;
                uint64_t at = 0, size = 0;
            } out;
            out.size = e.size;
            if (_wfopen_s(&out.f, (to / wide(name)).c_str(), L"wb") != 0 || !out.f)
                throw Trouble{"A texture could not be written. Is the folder protected?"};
            const bool ok = mz_zip_reader_extract_to_callback(&zip.z, e.index, [](void *o, mz_uint64 at, const void *d, size_t n) -> size_t {
                Out &t = *static_cast<Out *>(o);
                if (the().cancel || at != t.at || at + n > t.size || fwrite(d, 1, n, t.f) != n)
                    return 0;
                t.at += n;
                the().done += n;
                return n; }, &out, 0) != 0;
            const bool closed = fclose(out.f) == 0;
            checkCancel();
            if (!ok || !closed || out.at != e.size)
                throw Trouble{out.at < e.size && std::filesystem::space(root, ec).available < kSpare / 4 ? "The textures could not be written. The drive is full." : "This ZIP archive is damaged (" + name + ")."};
            files.push_back(name);
        }
        writeJson(work / "ready.json", {{"version", version.empty() ? "from a ZIP" : version}, {"files", files}});
    }

    // ---- into their place ----

    json stamp(const fs::path &p)
    {
        std::error_code ec;
        const uint64_t size = fs::file_size(p, ec);
        const auto time = ec ? fs::file_time_type{} : fs::last_write_time(p, ec);
        return ec ? json() : json::array({size, static_cast<int64_t>(time.time_since_epoch().count())});
    }
    // Is the file there the one we put there? If not, it is the player's and stays.
    bool ours(const json &record, const std::string &name, const fs::path &p)
    {
        const auto files = record.find("files");
        if (files == record.end() || !files->is_object())
            return false;
        const auto at = files->find(name);
        return at != files->end() && *at == stamp(p);
    }

    bool same(const fs::path &a, const fs::path &b)
    {
        if (sizeOf(a) != sizeOf(b))
            return false;
        std::ifstream x(a, std::ios::binary), y(b, std::ios::binary);
        std::vector<char> p(1u << 20), q(1u << 20);
        while (x && y)
        {
            x.read(p.data(), static_cast<std::streamsize>(p.size())), y.read(q.data(), static_cast<std::streamsize>(q.size()));
            if (x.gcount() != y.gcount() || memcmp(p.data(), q.data(), static_cast<size_t>(x.gcount())) != 0)
                return false;
        }
        return x.eof() && y.eof();
    }

    // The lock must be held and the game must not use the textures. Returns how many of the player's own were kept.
    size_t swap(const fs::path &root)
    {
        const fs::path work = workFolder(root), from = work / "new", hd = hdFolder(root);
        json ready = readJson(work / "ready.json");
        const json record = readJson(recordFile(root));
        std::vector<std::string> names;
        for (const json &n : ready.value("files", json::array()))
            if (n.is_string() && textureName(n.get<std::string>()))
                names.push_back(n.get<std::string>());
        std::error_code ec;
        for (const char *const f : kFolders)
            fs::create_directories(hd / f, ec);
        // Whose is what: decided once, before the first file moves, so that it can go on after a power cut.
        if (!ready.contains("kept"))
        {
            json kept = json::array();
            for (const std::string &n : names)
                if (fs::exists(hd / n, ec) && !ours(record, n, hd / n) && !same(from / n, hd / n)) // the same picture, copied in by hand: ours from now on
                    kept.push_back(n);
            ready["kept"] = kept;
            writeJson(work / "ready.json", ready);
        }
        std::set<std::string> kept;
        for (const json &n : ready["kept"])
            if (n.is_string())
                kept.insert(n.get<std::string>());
        json files = json::object();
        the().total = names.size();
        for (const std::string &n : names)
        {
            ++the().done;
            if (kept.count(n))
                continue;
            const fs::path a = from / n, b = hd / n;
            BOOL ok = TRUE;
            for (int k = 0; fs::exists(a, ec) && !(ok = MoveFileExW(a.c_str(), b.c_str(), MOVEFILE_REPLACE_EXISTING)) && k < 20; ++k)
                Sleep(250); // a virus scanner may be reading it
            const json now = ok ? stamp(b) : json();
            if (now.is_null())
                throw Trouble{"Some textures could not be replaced: another program is using them. They are put in place at the next start."};
            files[n] = now;
        }
        if (const auto old = record.find("files"); old != record.end() && old->is_object())
            for (const auto &[n, was] : old->items()) // of the version before, no longer wanted
                if (textureName(n) && !files.contains(n) && !kept.count(n) && ours(record, n, hd / n))
                    fs::remove(hd / n, ec);
        writeJson(recordFile(root), {{"version", text(ready, "version")}, {"files", files}});
        fs::remove(work / "ready.json", ec);
        fs::remove_all(from, ec);
        if (!fs::exists(work / "pack.json", ec) || !fs::exists(work / "textures.zip", ec))
            fs::remove_all(work, ec);
        return kept.size();
    }

    std::string small_(std::string n)
    {
        std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return static_cast<char>(tolower(c)); });
        return n;
    }
    // Every file the game looks for in "HD Textures": the pictures of its lists that are not in data, and the grounds. (maker/make_hd.py, lists(), reads the same.)
    std::set<std::string> wantedFiles(const fs::path &root)
    {
        std::set<std::string> names;
        std::error_code ec;
        const fs::path data = root / "data";
        for (const char *const list : {"world.txt", "pictures.txt", "menu.txt", "credits.txt", "films.txt"})
        {
            std::ifstream in(data / list);
            for (std::string line; std::getline(in, line);)
                if (const std::string n = line.substr(0, line.find(' ')); textureName(n) && !names.count(small_(n)) && !fs::exists(data / n, ec))
                    names.insert(small_(n));
        }
        std::ifstream in(data / "ground_prints.bin", std::ios::binary);
        const std::string b((std::istreambuf_iterator<char>(in)), {});
        const auto u32 = [&](size_t at) { uint32_t v = 0; memcpy(&v, b.data() + at, 4); return v; };
        for (size_t at = 8, k = b.size() >= 8 ? u32(4) : 0; k && at + 8 <= b.size(); --k)
        {
            char n[32];
            std::snprintf(n, sizeof(n), "ground/map%02u.bin", u32(at));
            names.insert(n);
            at += 8 + 16 * static_cast<size_t>(u32(at + 4));
        }
        return names;
    }
    // What is really in the folder, whoever has put it there. Counted again only when one of the folders has changed.
    void count(Service &s) // mutex held
    {
        std::error_code ec;
        s.shown.wanted = static_cast<uint32_t>(s.wanted.size());
        const fs::path hd = hdFolder(s.root);
        json now = json::array();
        for (const char *const f : kFolders)
        {
            const auto time = fs::last_write_time(hd / f, ec);
            now.push_back(ec ? 0 : static_cast<int64_t>(time.time_since_epoch().count()));
        }
        if (now == s.folderStamp)
            return;
        s.folderStamp = now;
        s.shown.found = 0;
        for (const char *const f : kFolders)
            for (fs::directory_iterator at(hd / f, ec), end; !ec && at != end; at.increment(ec))
                if (s.wanted.count(std::string(f) + "/" + small_(narrow(at->path().filename().wstring()))))
                    ++s.shown.found;
    }

    void refresh(Service &s) // mutex held
    {
        std::error_code ec;
        count(s);
        s.shown.hint = !s.shown.found && (fs::exists(hdFolder(s.root) / "HD Textures" / "world", ec) || fs::exists(hdFolder(s.root) / "HD Textures" / "films", ec))
                           ? "The textures lie one folder too deep. Move what is in \"HD Textures\\HD Textures\" up into \"HD Textures\"."
                           : "";
        if (const json now = stamp(recordFile(s.root)); now != s.recordStamp) // thousands of lines: only when it is another one
        {
            s.recordStamp = now;
            s.shown.installed = text(readJson(recordFile(s.root)), "version");
        }
        s.shown.offered = !address(s.root).empty();
        s.shown.canMake = !s.inGame && fs::exists(s.root / "maker" / "make_hd.py", ec) && fs::exists(s.root / "maker" / "python" / "python.exe", ec);
        if (s.busy)
            return;
        s.shown.state = s.failed ? State::failed
                        : fs::exists(workFolder(s.root) / "ready.json", ec) ? State::restartNeeded
                        : s.shown.wanted && !s.shown.found ? State::notInstalled
                        : !s.shown.wanted && s.shown.installed.empty() ? State::notInstalled
                        : !s.shown.available.empty() && s.shown.available != s.shown.installed && !s.shown.installed.empty() && s.shown.installed != kMadeHere && s.shown.installed != kPartly ? State::updateAvailable
                        : s.shown.wanted ? s.shown.found < s.shown.wanted                ? State::incomplete
                                           : s.inGame && s.shown.found > s.foundAtStart ? State::restartNeeded // copied in while the game runs
                                                                                         : State::installed
                        : s.shown.installed == kPartly ? State::incomplete
                                                       : State::installed;
    }

    // Unpacked: to its place now, or at the next start. Says how it went.
    std::string finish(const fs::path &root, bool inGame)
    {
        if (inGame || gameRuns())
            return kWaiting;
        stage(State::finishing, "Putting the textures in place", kUnpacked, 1.0f);
        const size_t kept = swap(root);
        return "Done." + (kept ? " " + std::to_string(kept) + " pictures of your own were kept." : std::string());
    }

    // Runs the work on its own thread; every way it can end is caught here.
    void run(State first, const char *text, std::function<std::string(const fs::path &, bool)> work)
    {
        Service &s = the();
        if (s.busy.exchange(true))
            return;
        if (s.worker.joinable())
            s.worker.join();
        s.cancel = false;
        s.failed = false;
        stage(first, text, 0.0f, 0.0f);
        fs::path root;
        bool inGame;
        {
            const std::lock_guard<std::mutex> hold(s.mutex);
            s.shown.message.clear();
            s.shown.upToDate = false;
            root = s.root, inGame = s.inGame;
        }
        s.worker = std::thread([=, &s] {
            std::string message;
            bool failed = false;
            try
            {
                const Lock lock(root, 700);
                if (!lock.h)
                    throw Trouble{"The other window is working on the HD textures already."};
                message = work(root, inGame);
            }
            catch (const Stop &)
            {
                message = "Stopped. What was done so far is kept.";
            }
            catch (const Trouble &t)
            {
                message = t.why, failed = true;
            }
            catch (const std::exception &e)
            {
                message = std::string("It did not work: ") + e.what(), failed = true;
            }
            std::error_code ec;
            if (!fs::exists(workFolder(root) / "ready.json", ec)) // half unpacked is worth nothing
                fs::remove_all(workFolder(root) / "new", ec);
            const std::lock_guard<std::mutex> hold(s.mutex);
            s.shown.message = message;
            s.failed = failed;
            s.busy = false;
            refresh(s);
            std::fprintf(stderr, "[hd textures] %s\n", message.c_str());
        });
    }

    std::string fromZip(const fs::path &root, bool inGame, const fs::path &file)
    {
        std::error_code ec;
        fs::create_directories(workFolder(root), ec);
        Manifest m;
        try // the archive of the download, fetched by hand? Then it must be whole.
        {
            if (!address(root).empty())
                m = fetchManifest(root), remember(m);
        }
        catch (const Trouble &)
        {
        } // not online: its own checksums must do
        std::string version;
        const uint64_t size = sizeOf(file);
        if (m.total && size == m.total)
        {
            stage(State::checking, "Step 1 of 2: Checking the ZIP", 0.0f, 0.4f, size);
            if (shaOf(file) != m.sha)
                throw Trouble{"This ZIP is damaged. Download it again."};
            version = m.version;
        }
        extract(root, file, version, version.empty() ? "" : "Step 2 of 2: ", version.empty() ? 0.0f : 0.4f);
        return finish(root, inGame);
    }

    // ---- making them from the disc ----

    // Adds pictures the maker has written to the record: ours, so a later download may replace them.
    void recordMade(const fs::path &root, std::vector<std::string> &names, bool whole = false)
    {
        json record = readJson(recordFile(root));
        const std::string was = text(record, "version"), name = whole ? kMadeHere : kPartly;
        if (names.empty() && (!whole || (!was.empty() && was != kPartly)))
            return;
        if (was.empty() || was == kPartly) // else it completes a pack that was downloaded, or adds to a whole one
            record["version"] = name;
        if (!record["files"].is_object())
            record["files"] = json::object();
        for (const std::string &n : names)
            if (const json now = stamp(hdFolder(root) / n); !now.is_null())
                record["files"][n] = now;
        writeJson(recordFile(root), record);
        names.clear();
    }

    std::string runMaker(const fs::path &root)
    {
        Service &s = the();
        if (gameRuns())
            throw Trouble{"Close the game first: making the textures needs the whole graphics card."};
        std::error_code ec;
        if (!fs::exists(root / "disc" / "SLUS_203.86", ec))
            throw Trouble{"Set the game up with your ISO first: the textures are made from it."};
        needRoom(root, 7000000000ull);
        SECURITY_ATTRIBUTES pass{sizeof(pass), nullptr, TRUE};
        HANDLE in = nullptr, out = nullptr;
        if (!CreatePipe(&in, &out, &pass, 0))
            throw Trouble{"Windows could not start the maker."};
        SetHandleInformation(in, HANDLE_FLAG_INHERIT, 0);
        fs::create_directories(root / "logs", ec);
        const HANDLE log = CreateFileW((root / "logs" / "maker.log").c_str(), GENERIC_WRITE, FILE_SHARE_READ, &pass, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        STARTUPINFOW si{sizeof(si)};
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdOutput = out, si.hStdError = log;
        PROCESS_INFORMATION pi{};
        const fs::path python = root / "maker" / "python" / "python.exe";
        std::wstring line = L"\"" + python.wstring() + L"\" -I -B -X utf8 \"" + (root / "maker" / "make_hd.py").wstring() + L"\" \"" + root.wstring() + L"\"";
        // In a job: everything it starts ends with it.
        const HANDLE job = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit{};
        limit.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limit, sizeof(limit));
        const BOOL ok = CreateProcessW(python.c_str(), line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED | BELOW_NORMAL_PRIORITY_CLASS, nullptr, root.c_str(), &si, &pi);
        CloseHandle(out);
        if (log != INVALID_HANDLE_VALUE)
            CloseHandle(log);
        struct Closer
        {
            HANDLE a, b, c;
            ~Closer()
            {
                CloseHandle(a); // the job: ends what still runs
                if (c)
                    WaitForSingleObject(c, 5000), CloseHandle(c);
                CloseHandle(b);
            }
        } closer{job, in, ok ? pi.hProcess : nullptr};
        if (!ok)
            throw Trouble{"The maker could not be started. Did a virus scanner take it away?"};
        AssignProcessToJobObject(job, pi.hProcess);
        ResumeThread(pi.hThread);
        CloseHandle(pi.hThread);

        std::string rest, trouble;
        std::vector<std::string> made;
        uint64_t count = 0;
        bool finished = false;
        const auto one = [&](const std::string &l) {
            const std::string word = l.substr(0, l.find(' ')), more = l.size() > word.size() ? l.substr(word.size() + 1) : std::string();
            if (word == "stage")
            {
                stage(State::making, more, 0.0f, 1.0f, s.total, true, s.done);
            }
            else if (word == "total")
                s.total = std::strtoull(more.c_str(), nullptr, 10);
            else if (word == "made" && textureName(more))
            {
                made.push_back(more), ++s.done, ++count;
                if (made.size() >= 100)
                    recordMade(root, made);
            }
            else if (word == "error")
                trouble = more.substr(0, 300);
            else if (word == "done")
                finished = true;
        };
        try
        {
            for (;;)
            {
                checkCancel();
                DWORD ready = 0, got = 0;
                if (!PeekNamedPipe(in, nullptr, 0, nullptr, &ready, nullptr))
                    break; // it has ended
                if (!ready)
                {
                    Sleep(50);
                    continue;
                }
                char buffer[4096];
                if (!ReadFile(in, buffer, std::min<DWORD>(ready, sizeof(buffer)), &got, nullptr))
                    break;
                rest.append(buffer, got);
                for (size_t cut; (cut = rest.find('\n')) != rest.npos; rest.erase(0, cut + 1))
                    one(rest.substr(0, cut && rest[cut - 1] == '\r' ? cut - 1 : cut));
            }
        }
        catch (const Stop &)
        {
            recordMade(root, made);
            throw;
        }
        recordMade(root, made, finished);
        if (!finished)
            throw Trouble{trouble.empty() ? "The maker stopped (more in logs\\maker.log). What it made is kept: press again to go on." : trouble};
        return count ? "Done. " + std::to_string(count) + " pictures made from your disc." : "Nothing to do: all pictures are there.";
    }
}

// ---- what the two programs call ----

void hdpack::open(const fs::path &root, bool inGame)
{
    Service &s = the();
    {
        const std::lock_guard<std::mutex> hold(s.mutex);
        s.root = root, s.inGame = inGame;
        s.recordStamp = "none read", s.folderStamp = nullptr;
        s.wanted = wantedFiles(root);
        count(s);
        s.foundAtStart = s.shown.found;
        refresh(s);
    }
    std::error_code ec;
    if (!inGame && fs::exists(workFolder(root) / "ready.json", ec) && !gameRuns())
        run(State::finishing, "Putting the textures in place", finish);
}

hdpack::Status hdpack::status()
{
    Service &s = the();
    const std::lock_guard<std::mutex> hold(s.mutex);
    if (s.root.empty())
        return {};
    if (!s.busy && GetTickCount64() - s.lookedAt > 1000) // what the other program has done meanwhile
    {
        s.lookedAt = GetTickCount64();
        s.elsewhere = !Lock(s.root, 0).h;
        refresh(s);
    }
    Status out = s.shown;
    if (!s.busy && s.elsewhere)
        out.state = State::elsewhere;
    out.done = s.done, out.total = s.total;
    return out;
}

void hdpack::look()
{
    Service &s = the();
    fs::path root;
    {
        const std::lock_guard<std::mutex> hold(s.mutex);
        root = s.root;
    }
    if (root.empty() || address(root).empty() || s.busy || s.looking.exchange(true))
        return;
    if (s.looker.joinable())
        s.looker.join();
    s.looker = std::thread([root, &s] {
        try
        {
            remember(fetchManifest(root));
        }
        catch (...)
        {
        } // not online: said when the player presses Download
        const std::lock_guard<std::mutex> hold(s.mutex);
        s.lookedAt = 0;
        s.looking = false;
    });
}

void hdpack::install()
{
    run(State::checking, "Asking the server", [](const fs::path &root, bool inGame) {
        const Manifest m = fetchManifest(root);
        remember(m);
        const fs::path work = workFolder(root);
        if (text(readJson(work / "ready.json"), "version") == m.version) // this one is unpacked already and waits
            return finish(root, inGame);
        bool again; // all is there and it is no update: "Reinstall"
        {
            Service &s = the();
            const std::lock_guard<std::mutex> hold(s.mutex);
            const std::string &mine = s.shown.installed;
            again = s.shown.wanted && s.shown.found >= s.shown.wanted && (mine.empty() || mine == kMadeHere || mine == kPartly || mine == m.version);
        }
        try
        {
            download(root, m);
            extract(root, work / "textures.zip", m.version, "Step 3 of 3: ", kChecked); // when this fails, the checked archive is kept for the next try
        }
        catch (const Stop &)
        {
            if (!again)
                throw;
            std::error_code gone; // half a download is only in the way
            fs::remove_all(work, gone);
            return std::string("Stopped. The installed textures stay as they are.");
        }
        std::error_code ec;
        fs::remove(work / "textures.zip", ec);
        fs::remove(work / "pack.json", ec);
        return finish(root, inGame);
    });
}

void hdpack::check()
{
    run(State::checking, "Looking for an update", [](const fs::path &root, bool) -> std::string {
        Manifest m;
        try
        {
            m = fetchManifest(root);
        }
        catch (const Trouble &t)
        {
            return "Could not look for an update. " + t.why; // not online: nothing has failed, the textures are there
        }
        remember(m);
        const std::string mine = text(readJson(recordFile(root)), "version");
        if (mine == m.version)
        {
            std::error_code ec;
            const bool whole = [] { Service &s = the(); const std::lock_guard<std::mutex> hold(s.mutex); return s.shown.wanted && s.shown.found >= s.shown.wanted; }();
            if (whole && !fs::exists(workFolder(root) / "ready.json", ec))
                fs::remove_all(workFolder(root), ec); // left over from a download that nobody needs any more
            Service &s = the();
            const std::lock_guard<std::mutex> hold(s.mutex);
            s.shown.upToDate = true;
            return "You have the newest version of the HD textures.";
        }
        if (mine.empty() || mine == kMadeHere || mine == kPartly)
            return "The newest version is " + m.version + ". Which one yours is, is not known: Reinstall gets the newest.";
        return "Version " + m.version + " of the HD textures is out. Press Download the update to get it.";
    });
}

void hdpack::installZip(const fs::path &zip)
{
    run(State::checking, "Checking the ZIP", [zip](const fs::path &root, bool inGame) { return fromZip(root, inGame, zip); });
}

void hdpack::chooseZip(void *owner)
{
    run(State::choosing, "Choose the ZIP in the window that has opened", [owner](const fs::path &root, bool inGame) {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        fs::path file;
        IFileOpenDialog *dialog = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))))
        {
            const COMDLG_FILTERSPEC kinds[] = {{L"ZIP archive (*.zip)", L"*.zip"}};
            dialog->SetFileTypes(1, kinds);
            dialog->SetTitle(L"Choose the ZIP with the HD textures");
            IShellItem *item = nullptr;
            PWSTR path = nullptr;
            if (SUCCEEDED(dialog->Show(static_cast<HWND>(owner))) && SUCCEEDED(dialog->GetResult(&item)) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
                file = path;
            CoTaskMemFree(path);
            if (item)
                item->Release();
            dialog->Release();
        }
        CoUninitialize();
        return file.empty() ? std::string() : fromZip(root, inGame, file);
    });
}

void hdpack::make()
{
    if (!status().canMake)
        return;
    run(State::making, "Starting", [](const fs::path &root, bool) { return runMaker(root); });
}

void hdpack::putInPlace()
{
    run(State::finishing, "Putting the textures in place", [](const fs::path &root, bool inGame) {
        std::error_code ec;
        return gameRuns() ? std::string("Close the game first, then press Install now.") : fs::exists(workFolder(root) / "ready.json", ec) ? finish(root, inGame) : std::string();
    });
}

bool hdpack::startAgain()
{
    wchar_t me[4096] = {};
    if (!GetModuleFileNameW(nullptr, me, 4096))
        return false;
    SetEnvironmentVariableW(L"PS2X_AFTER", std::to_wstring(GetCurrentProcessId()).c_str());
    STARTUPINFOW si{sizeof(si)};
    si.dwFlags = STARTF_USESTDHANDLES; // the log goes on
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE), si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE), si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    PROCESS_INFORMATION pi{};
    std::wstring line = GetCommandLineW();
    const BOOL ok = CreateProcessW(me, line.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi);
    SetEnvironmentVariableW(L"PS2X_AFTER", nullptr);
    if (!ok)
        return false;
    AllowSetForegroundWindow(pi.dwProcessId);
    CloseHandle(pi.hThread), CloseHandle(pi.hProcess);
    return true;
}

void hdpack::waitForFirst()
{
    wchar_t id[24] = {};
    if (!GetEnvironmentVariableW(L"PS2X_AFTER", id, 24))
        return;
    SetEnvironmentVariableW(L"PS2X_AFTER", nullptr);
    if (const HANDLE first = OpenProcess(SYNCHRONIZE, FALSE, wcstoul(id, nullptr, 10)))
        WaitForSingleObject(first, 30000), CloseHandle(first);
}

void hdpack::cancel() { the().cancel = true; }

void hdpack::close()
{
    Service &s = the();
    s.cancel = true;
    if (s.worker.joinable())
        s.worker.join();
    if (s.looker.joinable())
        s.looker.join();
}

bool hdpack::finishPending(const fs::path &root)
{
    std::error_code ec;
    if (root.empty() || !fs::exists(workFolder(root) / "ready.json", ec))
        return false;
    const Lock lock(root, 60000); // the launcher may be at it this moment
    if (!lock.h || !fs::exists(workFolder(root) / "ready.json", ec))
        return false;
    try
    {
        const size_t kept = swap(root);
        std::fprintf(stderr, "[hd textures] new ones put in place, %zu of the player's own kept\n", kept);
        return true;
    }
    catch (const Trouble &t)
    {
        std::fprintf(stderr, "[hd textures] %s\n", t.why.c_str());
    }
    catch (const std::exception &e)
    {
        std::fprintf(stderr, "[hd textures] %s\n", e.what());
    }
    return false;
}

std::string hdpack::headline(const Status &s)
{
    const auto grouped = [](uint32_t n) { std::string t = std::to_string(n); if (t.size() > 3) t.insert(t.size() - 3, ","); return t; };
    const auto v = [](const std::string &t) { return !t.empty() && t[0] >= '0' && t[0] <= '9' ? "v" + t : t; };
    switch (s.state)
    {
    case State::notInstalled: return "Not installed";
    case State::updateAvailable: return "Update available (" + v(s.installed) + " to " + v(s.available) + ")";
    case State::incomplete: return (s.installed == kPartly ? "Partly made on this PC" : "Not complete") + (s.wanted ? " (" + grouped(s.found) + " of " + grouped(s.wanted) + " files)" : std::string());
    case State::installed: return s.upToDate ? "Up to date (" + v(s.installed) + ")" : s.installed.empty() || s.installed == kPartly ? "Installed" : "Installed (" + v(s.installed) + ")";
    case State::restartNeeded: return "Ready to install: restart the game";
    case State::failed: return "Failed";
    case State::elsewhere: return "The other window is working on it";
    default: return s.stage;
    }
}

std::string hdpack::amount(const Status &s)
{
    if (!s.total || (s.state != State::downloading && s.state != State::making))
        return {};
    return s.pictures ? std::to_string(s.done) + " of " + std::to_string(s.total) + " pictures" : bytes(s.done) + " of " + bytes(s.total);
}

std::string hdpack::notice(const Status &s)
{
    return s.download ? bytes(s.download) + ", needs " + bytes(s.download + s.unpacked + kSpare) + " of free space." : std::string();
}
