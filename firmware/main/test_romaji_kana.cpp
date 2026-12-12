// ホストで試す: c++ -std=c++17 -I main main/test_romaji_kana.cpp -o /tmp/t && /tmp/t
#include <cassert>
#include <cstdio>
#include <string>
#include "romaji_kana.h"

static std::string conv(const char *in, bool flush = true) {
    nk::RomajiInput r;
    for (const char *p = in; *p; ++p) r.feed(*p);
    if (flush) r.flush();
    return r.text();
}

int main() {
    assert(conv("konnnichiha") == "こんにちは");
    assert(conv("kon'nichiha") == "こんにちは");
    assert(conv("ohayou") == "おはよう");
    assert(conv("kitte") == "きって");
    assert(conv("matcha") == "まっちゃ");
    assert(conv("hon") == "ほん");              // 末尾の n は確定で「ん」
    assert(conv("kanji") == "かんじ");          // n + 子音
    assert(conv("shashin") == "しゃしん");
    assert(conv("tsukue,ra-men.") == "つくえ、らーめん。");
    assert(conv("NONKI") == "のんき");
    assert(conv("ka", false) == "か");
    nk::RomajiInput r;
    for (char c : std::string("kyo")) r.feed(c);
    r.feed('k');
    assert(r.text() == "きょ" && r.pending == "k");
    r.backspace();
    assert(r.pending.empty() && r.text() == "きょ");
    r.backspace();
    assert(r.text().empty());
    std::puts("ok");
}
