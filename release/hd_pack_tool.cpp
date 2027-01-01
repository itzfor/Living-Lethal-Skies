// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
// hd_pack_tool <root> <game|launcher> <install|twice|zip|check|make|look|none> [zip file] [cancel at this many bytes or pictures of a stage "downloading|extracting|making"=n]
// The shared texture service without a window, for hd_pack_test.py. Prints the stages it went through and the end.
#include "../recomp/PS2Recomp/ps2xRuntime/src/hdpack/hd_pack.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
int main(int n, char **a)
{
    if (n < 4)
        return 2;
    using namespace hdpack;
    const std::string what = a[3];
    const bool inGame = !std::strcmp(a[2], "game");
    if (inGame)
        std::printf("pending: %d\n", finishPending(a[1]));
    open(a[1], inGame);
    const auto wait = [] { while (status().busy() && status().state != State::elsewhere) std::this_thread::sleep_for(std::chrono::milliseconds(2)); };
    wait();
    if (what == "look")
    {
        look();
        std::this_thread::sleep_for(std::chrono::milliseconds(1500));
    }
    if (what == "twice") install(), wait();
    if (what == "install" || what == "twice") install();
    if (what == "check") check();
    if (what == "zip") installZip(a[4]);
    if (what == "make") make();
    const char *const at = n > 5 ? a[5] : "";
    const unsigned long long limit = std::strchr(at, '=') ? std::strtoull(std::strchr(at, '=') + 1, nullptr, 10) : ~0ull;
    std::string last;
    float bar = 0.0f;
    std::string back;
    for (Status s = status(); s.busy() && s.state != State::elsewhere; s = status())
    {
        if (s.stage != last)
            std::printf("stage: %s\n", (last = s.stage).c_str()), std::fflush(stdout);
        if (s.part() < bar - 0.0001f || s.part() > 1.0001f)
            back = " WENT BACK in " + s.stage;
        bar = std::max(bar, s.part());
        const State stop = at[0] == 'd' ? State::downloading : at[0] == 'e' ? State::extracting : State::making;
        if (s.state == stop && s.done >= limit)
            cancel();
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    const Status s = status();
    std::printf("bar: %.2f%s\n", bar, back.c_str());
    std::printf("end: %s | %s | installed=%s available=%s %s\n", headline(s).c_str(), s.message.c_str(), s.installed.c_str(), s.available.c_str(), s.hint.c_str());
    close();
    return s.state == State::failed;
}
