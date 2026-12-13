// Cardputer のキーボードのローマ字入力をひらがなにする（main/cardputer_input.cpp が使う）。ESP-IDF に依らないのでホストで試せる（main/test_romaji_kana.cpp）。
// 打った文字を 1 字ずつ feed し、かなになった分を units に 1 単位（「きゃ」「っ」「ん」など）ずつ積む。まだ決まらないローマ字は pending に残る。
// 後退は pending があればその 1 字、無ければ最後の 1 単位を消す。
#pragma once

#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace nk {

struct RomajiEntry { const char *romaji; const char *kana; };

// 綴りが長いものも短いものも混ぜてよい（完全一致と前方一致で引く）
inline constexpr RomajiEntry kRomajiTable[] = {
    {"a", "あ"}, {"i", "い"}, {"u", "う"}, {"e", "え"}, {"o", "お"},
    {"ka", "か"}, {"ki", "き"}, {"ku", "く"}, {"ke", "け"}, {"ko", "こ"},
    {"kya", "きゃ"}, {"kyu", "きゅ"}, {"kyo", "きょ"},
    {"sa", "さ"}, {"si", "し"}, {"shi", "し"}, {"su", "す"}, {"se", "せ"}, {"so", "そ"},
    {"sha", "しゃ"}, {"shu", "しゅ"}, {"she", "しぇ"}, {"sho", "しょ"}, {"sya", "しゃ"}, {"syu", "しゅ"}, {"syo", "しょ"},
    {"ta", "た"}, {"ti", "ち"}, {"chi", "ち"}, {"tu", "つ"}, {"tsu", "つ"}, {"te", "て"}, {"to", "と"},
    {"cha", "ちゃ"}, {"chu", "ちゅ"}, {"che", "ちぇ"}, {"cho", "ちょ"}, {"tya", "ちゃ"}, {"tyu", "ちゅ"}, {"tyo", "ちょ"},
    {"thi", "てぃ"}, {"dhi", "でぃ"}, {"twu", "とぅ"},
    {"tha", "てゃ"}, {"thu", "てゅ"}, {"tho", "てょ"}, {"dha", "でゃ"}, {"dhu", "でゅ"}, {"dho", "でょ"},
    {"tsa", "つぁ"}, {"tsi", "つぃ"}, {"tse", "つぇ"}, {"tso", "つぉ"},
    {"na", "な"}, {"ni", "に"}, {"nu", "ぬ"}, {"ne", "ね"}, {"no", "の"},
    {"nya", "にゃ"}, {"nyi", "にぃ"}, {"nyu", "にゅ"}, {"nye", "にぇ"}, {"nyo", "にょ"}, {"nn", "ん"}, {"n'", "ん"},
    {"ha", "は"}, {"hi", "ひ"}, {"hu", "ふ"}, {"fu", "ふ"}, {"he", "へ"}, {"ho", "ほ"},
    {"hya", "ひゃ"}, {"hyu", "ひゅ"}, {"hyo", "ひょ"},
    {"fa", "ふぁ"}, {"fi", "ふぃ"}, {"fe", "ふぇ"}, {"fo", "ふぉ"},
    {"ma", "ま"}, {"mi", "み"}, {"mu", "む"}, {"me", "め"}, {"mo", "も"},
    {"mya", "みゃ"}, {"myu", "みゅ"}, {"myo", "みょ"},
    {"ya", "や"}, {"yu", "ゆ"}, {"ye", "いぇ"}, {"yo", "よ"},
    {"ra", "ら"}, {"ri", "り"}, {"ru", "る"}, {"re", "れ"}, {"ro", "ろ"},
    {"rya", "りゃ"}, {"ryu", "りゅ"}, {"ryo", "りょ"},
    {"wa", "わ"}, {"wi", "うぃ"}, {"wu", "う"}, {"we", "うぇ"}, {"wo", "を"},
    {"kwa", "くぁ"}, {"gwa", "ぐぁ"},
    {"ga", "が"}, {"gi", "ぎ"}, {"gu", "ぐ"}, {"ge", "げ"}, {"go", "ご"},
    {"gya", "ぎゃ"}, {"gyu", "ぎゅ"}, {"gyo", "ぎょ"},
    {"za", "ざ"}, {"zi", "じ"}, {"ji", "じ"}, {"zu", "ず"}, {"ze", "ぜ"}, {"zo", "ぞ"},
    {"ja", "じゃ"}, {"ju", "じゅ"}, {"je", "じぇ"}, {"jo", "じょ"}, {"zya", "じゃ"}, {"zyu", "じゅ"}, {"zyo", "じょ"},
    {"da", "だ"}, {"di", "ぢ"}, {"du", "づ"}, {"de", "で"}, {"do", "ど"},
    {"dya", "ぢゃ"}, {"dyu", "ぢゅ"}, {"dyo", "ぢょ"},
    {"ba", "ば"}, {"bi", "び"}, {"bu", "ぶ"}, {"be", "べ"}, {"bo", "ぼ"},
    {"bya", "びゃ"}, {"byu", "びゅ"}, {"byo", "びょ"},
    {"pa", "ぱ"}, {"pi", "ぴ"}, {"pu", "ぷ"}, {"pe", "ぺ"}, {"po", "ぽ"},
    {"pya", "ぴゃ"}, {"pyu", "ぴゅ"}, {"pyo", "ぴょ"},
    {"va", "ゔぁ"}, {"vi", "ゔぃ"}, {"vu", "ゔ"}, {"ve", "ゔぇ"}, {"vo", "ゔぉ"},
    {"xa", "ぁ"}, {"xi", "ぃ"}, {"xu", "ぅ"}, {"xe", "ぇ"}, {"xo", "ぉ"},
    {"xya", "ゃ"}, {"xyu", "ゅ"}, {"xyo", "ょ"}, {"xtu", "っ"}, {"xtsu", "っ"},
    {"la", "ぁ"}, {"li", "ぃ"}, {"lu", "ぅ"}, {"le", "ぇ"}, {"lo", "ぉ"},
    {"lya", "ゃ"}, {"lyu", "ゅ"}, {"lyo", "ょ"}, {"ltu", "っ"}, {"ltsu", "っ"},
    {"-", "ー"}, {",", "、"}, {".", "。"}, {"?", "？"}, {"!", "！"}, {" ", "　"},
};

class RomajiInput {
public:
    std::vector<std::string> units;   // 決まったかな（1 単位ずつ）
    std::string pending;              // まだ決まらないローマ字

    void feed(char c) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        pending.push_back(c);
        resolve();
    }

    // 上限つきの feed: 打ったあとの長さ（残りのローマ字は Enter で「ん」1 字〔3 B〕になりうるとして数える）が
    // max_units 単位・max_bytes バイトを超えるなら、打つ前に戻して false を返す。backspace() では feed() を取り消せない
    // （「n」+「k」は「ん」を確定して「k」を残し、「ky」+「a」は「きゃ」を確定する）ので、丸ごと写して戻す
    bool feed_within(char c, size_t max_units, size_t max_bytes) {
        RomajiInput before = *this;   // 写せなければ（確保に失敗）、何も変えずに例外を返す
        try {
            feed(c);
        } catch (...) {                // 途中で確保に失敗したら打つ前に戻す（move は確保しない）
            *this = std::move(before);
            throw;
        }
        const size_t extra = pending.empty() ? 0 : 1;
        if (units.size() + extra <= max_units && bytes() + 3 * extra <= max_bytes) return true;
        *this = std::move(before);
        return false;
    }

    void backspace() {
        if (!pending.empty()) pending.pop_back();
        else if (!units.empty()) units.pop_back();
    }

    // 確定（Enter）: 残った "n" は「ん」にし、ほかの決まらない字は捨てる
    void flush() {
        if (pending == "n") units.emplace_back("ん");
        pending.clear();
    }

    void clear() { units.clear(); pending.clear(); }

    // 決まったかなの UTF-8 のバイト数（text().size() と同じ。文字列を作らないので確保しない: feed_within の上限の確かめで使う）
    size_t bytes() const {
        size_t n = 0;
        for (const auto &u : units) n += u.size();
        return n;
    }

    std::string text() const {
        std::string s;
        for (const auto &u : units) s += u;
        return s;
    }

private:
    static bool is_vowel(char c) { return c == 'a' || c == 'i' || c == 'u' || c == 'e' || c == 'o'; }

    void resolve() {
        while (!pending.empty()) {
            bool prefix = false;
            const char *exact = nullptr;
            for (const auto &e : kRomajiTable) {
                if (pending == e.romaji) exact = e.kana;
                else if (std::strncmp(e.romaji, pending.c_str(), pending.size()) == 0) prefix = true;
            }
            if (prefix) return;   // もっと長い綴りになりうる（"n" は "na" の頭でもあるので、次の字を待つ）
            if (exact != nullptr) { units.emplace_back(exact); pending.clear(); return; }
            const char c0 = pending[0];
            if (pending.size() >= 2 && c0 == 'n' && !is_vowel(pending[1]) && pending[1] != 'y') {
                units.emplace_back("ん");          // n + 子音: 「ん」
            } else if (pending.size() >= 2 && ((c0 == pending[1] && c0 >= 'a' && c0 <= 'z' && !is_vowel(c0)) ||
                                               (c0 == 't' && pending[1] == 'c'))) {   // "tch"（まっちゃ）も促音
                units.emplace_back("っ");          // 子音の重ね: 促音
            } else if (c0 < 'a' || c0 > 'z') {
                units.emplace_back(1, c0);          // 表に無い字（数字・記号）はそのまま
            }                                       // 表で続けられない英字（"wq" の w など）は捨てる。英字のまま話させない
            pending.erase(0, 1);
        }
    }
};

}  // namespace nk
