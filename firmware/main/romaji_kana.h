// Cardputer のキーボードのローマ字入力をひらがなにする（main/cardputer_input.cpp が使う）。ESP-IDF に依らないのでホストで試せる（main/test_romaji_kana.cpp）。
// 打った文字を 1 字ずつ feed し、かなになった分を units に 1 単位（「きゃ」「っ」「ん」など）ずつ積む。まだ決まらないローマ字は pending に残る。
// 後退は pending があればその 1 字、無ければ最後の 1 単位を消す。
#pragma once

#include <cstring>
#include <string>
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
    {"na", "な"}, {"ni", "に"}, {"nu", "ぬ"}, {"ne", "ね"}, {"no", "の"},
    {"nya", "にゃ"}, {"nyu", "にゅ"}, {"nyo", "にょ"}, {"nn", "ん"}, {"n'", "ん"},
    {"ha", "は"}, {"hi", "ひ"}, {"hu", "ふ"}, {"fu", "ふ"}, {"he", "へ"}, {"ho", "ほ"},
    {"hya", "ひゃ"}, {"hyu", "ひゅ"}, {"hyo", "ひょ"},
    {"fa", "ふぁ"}, {"fi", "ふぃ"}, {"fe", "ふぇ"}, {"fo", "ふぉ"},
    {"ma", "ま"}, {"mi", "み"}, {"mu", "む"}, {"me", "め"}, {"mo", "も"},
    {"mya", "みゃ"}, {"myu", "みゅ"}, {"myo", "みょ"},
    {"ya", "や"}, {"yu", "ゆ"}, {"ye", "いぇ"}, {"yo", "よ"},
    {"ra", "ら"}, {"ri", "り"}, {"ru", "る"}, {"re", "れ"}, {"ro", "ろ"},
    {"rya", "りゃ"}, {"ryu", "りゅ"}, {"ryo", "りょ"},
    {"wa", "わ"}, {"wi", "うぃ"}, {"we", "うぇ"}, {"wo", "を"},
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
            } else {
                units.emplace_back(1, c0);          // 表に無い字（数字など）はそのまま
            }
            pending.erase(0, 1);
        }
    }
};

}  // namespace nk
