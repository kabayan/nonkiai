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
    assert(conv("wu") == "う" && conv("tsa") == "つぁ" && conv("nyi") == "にぃ" && conv("kwa") == "くぁ");
    assert(conv("qa") == "あ" && conv("cka") == "か");   // 表で続けられない英字は捨てる（英字のまま残さない）
    assert(conv("3ji") == "3じ");                       // 数字は残す
    assert(conv("ka", false) == "か");
    nk::RomajiInput r;
    for (char c : std::string("kyo")) r.feed(c);
    r.feed('k');
    assert(r.text() == "きょ" && r.pending == "k");
    r.backspace();
    assert(r.pending.empty() && r.text() == "きょ");
    r.backspace();
    assert(r.text().empty());
    // 上限つきの feed は、上限を超える字を打つ前の状態に戻す
    {
        nk::RomajiInput q;
        for (char c : std::string("aaa")) assert(q.feed_within(c, 3, 100));
        assert(!q.feed_within('a', 3, 100) && q.text() == "あああ" && q.pending.empty());
        nk::RomajiInput n;                       // 「n」を残して 2 単位: Enter で「ん」になる分を数えるので、上限 3 なら「n」は打てる
        assert(n.feed_within('a', 3, 100) && n.feed_within('a', 3, 100) && n.feed_within('n', 3, 100));
        assert(!n.feed_within('k', 3, 100) && n.units.size() == 2 && n.pending == "n");   // 「ん」+「k」は 4 単位ぶん → 打つ前のまま
        nk::RomajiInput ky;                      // 「ky」+「a」で上限を超えるなら、「ky」は残る（きゃごと消えない）
        assert(ky.feed_within('a', 1, 100) && !ky.feed_within('k', 1, 100) && ky.pending.empty());
        nk::RomajiInput b;                       // バイトの上限: 「あ」3 B + 残り「k」を 3 B と数えて 6 B
        assert(b.feed_within('a', 10, 6) && b.feed_within('k', 10, 6));
        assert(!b.feed_within('a', 10, 5) && b.text() == "あ" && b.pending == "k");   // 「か」で 6 B > 5 B → 打つ前のまま
    }
    {   // bytes() は text().size() と同じ
        nk::RomajiInput t;
        for (char c : std::string("kyouhaiitenki,3ji")) t.feed(c);
        assert(t.bytes() == t.text().size());
    }
    std::puts("ok");
}
