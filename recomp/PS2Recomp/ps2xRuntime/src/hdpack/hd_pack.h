// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
#pragma once
// HD textures for the player: download, install from a ZIP, make them from the disc. ONE service for the launcher and the game's options:
// both only call these functions and show status(). Everything slow happens on its own thread. Design: docs/superpowers/specs/2026-12-27-hd-textures-design.md
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <string>

namespace hdpack
{
    enum class State
    {
        notInstalled,
        updateAvailable,
        incomplete, // some of the files the game looks for are not there
        installed,
        restartNeeded, // unpacked; goes to its place when the game starts the next time
        failed,        // the last try; message says why
        checking,      // from here on: busy
        choosing,      // the player looks for a ZIP
        downloading,
        merging,
        extracting,
        making,
        finishing,
        elsewhere, // the other program (launcher or game) is at it
    };
    struct Status
    {
        State state = State::notInstalled;
        std::string installed;   // version; empty: none, or the player has put the files there by hand (state tells)
        std::string available;   // version of the manifest; empty: not known
        std::string stage;       // "Step 1 of 3: Downloading"
        std::string message;     // how the last work ended, for the player to read
        std::string hint;        // something is wrong with the folder
        uint32_t found = 0, wanted = 0; // files of the HD textures: there, and named by the game's lists (0: no lists)
        uint64_t done = 0, total = 0; // of this stage: bytes, or pictures while making
        uint64_t download = 0, unpacked = 0; // sizes of the pack on offer
        float from = 0.0f, to = 1.0f; // of the whole work: where this stage begins and ends. One bar for everything, it never goes back
        bool pictures = false;   // done and total count pictures
        bool offered = false;    // an address for the download is set
        bool upToDate = false;   // the player has asked, and there is nothing newer
        bool canMake = false;    // the maker is there
        bool busy() const { return state >= State::checking; }
        float part() const { return total ? from + (to - from) * static_cast<float>(std::min(1.0, static_cast<double>(done) / static_cast<double>(total))) : from; } // of the whole work
    };

    // root: the folder with "HD Textures" and "data". inGame: finished textures wait for the next start.
    void open(const std::filesystem::path &root, bool inGame);
    Status status();

    void look();               // asks the server for the version on offer (quietly)
    void install();            // download, or go on with one; once more when all is there ("Reinstall")
    void check();              // is there a newer version? The answer is the message, or the state updateAvailable
    void installZip(const std::filesystem::path &zip);
    void chooseZip(void *ownerWindow); // the same, asks for the file first
    void make();               // from the player's disc; launcher only
    void putInPlace();         // unpacked textures that wait (restartNeeded); launcher only
    void cancel();
    void close();              // stops and waits: at the end of the launcher

    // Puts unpacked textures in their place. False: nothing waited, or it could not be done yet. Only while the game does not use them.
    bool finishPending(const std::filesystem::path &root);

    // The game again, for textures that wait: starts it a second time; that one waits in waitForFirst until this one has ended.
    bool startAgain();
    void waitForFirst();

    // The same words in both programs.
    inline bool good(const Status &s) { return s.state == State::updateAvailable || (s.state == State::installed && s.upToDate); } // the headline in green
    std::string headline(const Status &s); // "Installed (v1.0)"
    std::string amount(const Status &s);   // "812 MB of 4.4 GB"
    std::string notice(const Status &s);   // what a download needs: "4.4 GB, needs 9.7 GB of free space." Empty: not known yet
}
