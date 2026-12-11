#pragma once
// DLS-258: 歌の曲の選び方・ためる場所・通知の組み立て。ESP-IDF にも NVS にも解析器（nk_sing）にも依存しない
// （ファームとホストの試験 tools/test_song_store.cpp で同じ実装を使う。解析器を使う確かめは song_check.h）。
//
// 曲は 6 つの ID で数える: 0〜2 = 本体に入っている 3 曲（firmware/data/songs）、3〜5 = 保存した曲の番号 1〜3（NVS）。
// 保存した曲を消しても番号は詰めない。ID は曲が替わるまで同じ曲を指すので、「前に歌った曲」の ID が別の曲を指して、
// 前と同じ曲を歌ってしまうことが起きない（nk_listen_choose_index は 0 起点の連番しか扱えない）。
// 画面（BLE）も同じ ID で曲を指す（一覧 [0xA3]・消す・戻す・選んで歌う。wire_format.h）。
// 本体の曲を「消す」のは、曲そのもの（アプリの中の読み取り専用のデータ）ではなく「歌わない」印（preset_off。ID 0〜2 の bit）で、
// 印の付いた曲は「歌って」の候補からも選んで歌うことからも外れる。歌える曲 = 印の無い本体の曲 + 歌える（解析器で読めた）足した曲。
#include <cstddef>
#include <cstdint>
#include <cstring>
#include "wire_format.h"

namespace nk {

constexpr unsigned kSongPresetCount = NK_SONG_PRESET_COUNT;
constexpr unsigned kSongIdCount = kSongPresetCount + NK_SONG_MAX_ADDED;
static_assert(kSongIdCount == NK_SONG_ID_COUNT, "NK_SONG_ID_COUNT = NK_SONG_PRESET_COUNT + NK_SONG_MAX_ADDED");
constexpr uint8_t kSongPresetMask = static_cast<uint8_t>((1u << kSongPresetCount) - 1u);       // 本体の曲の bit（ID 0〜2）
constexpr uint8_t kSongAddedMask = static_cast<uint8_t>((1u << NK_SONG_MAX_ADDED) - 1u);       // 足した曲の bit（足した曲の番号 1〜3 = bit 0〜2）
// 曲に key= が無いときの移調（半音）。基準の声（female2pf）の既定の移調と、シリアルの sing の既定に同じ値。key= があれば曲の値が使われる（nk_sing.h）。
// どちらも基準の声で歌うときの値で、別の声（man6qx など）で歌うときは、声の既定との差が足される（nk_sing_adapt_voice。DLS-290）。
constexpr int kSongDefaultKey = 5;
// 曲を歌の領域（voice_player_song_append）へ 1 行ずつ移すときの行の入れ物（NUL を含む）。画面から足す行は NK_SONG_LINE_MAX（150 B）までだが、
// 本体の曲はコメントの行が長く、最長は英語の組（DLS-318）の E01 の 381 B（tools/test_song_store.cpp が、6 曲とも 1 行がこの入れ物に収まることを確かめる）。
constexpr size_t kSongPlayerLineBytes = 512;

inline int song_id_of_slot(unsigned slot)
{
    return slot >= 1 && slot <= NK_SONG_MAX_ADDED ? static_cast<int>(kSongPresetCount + slot - 1) : -1;
}
inline unsigned song_slot_of_id(int id)
{
    return id >= static_cast<int>(kSongPresetCount) && id < static_cast<int>(kSongIdCount)
         ? static_cast<unsigned>(id) - kSongPresetCount + 1 : 0;
}

// 「歌って」で歌う 1 曲を選ぶ。mask の bit i が立っている ID i が候補（song_singable_mask: 印の無い本体の曲と、読めた保存した曲）。
// previous = 前に歌った曲の ID（無ければ -1。候補にない ID・範囲外も「無い」と同じ。印を付けた曲が前の曲なら、候補に無いので除かれない）。random は 32 bit の一様な乱数。
// 候補が 2 曲以上なら previous を除いた中から等確率で選ぶ（前と同じ曲は歌わない）。候補が 1 曲ならその曲（前と同じでも）、候補が無ければ -1。
// 0..n-1 への写しは random * n >> 32（偏りは n / 2^32 以下。n ≤ 6 では無視できる）で、棄却して引き直す必要がない。
inline int song_choose(uint8_t mask, uint32_t random, int previous)
{
    mask = static_cast<uint8_t>(mask & ((1u << kSongIdCount) - 1u));
    unsigned count = 0;
    for (unsigned i = 0; i < kSongIdCount; ++i) count += (mask >> i) & 1u;
    if (count == 0) return -1;
    const bool avoid = count >= 2 && previous >= 0 && previous < static_cast<int>(kSongIdCount)
                    && ((mask >> previous) & 1u) != 0;
    const unsigned available = count - (avoid ? 1u : 0u);
    unsigned pick = static_cast<unsigned>((static_cast<uint64_t>(random) * available) >> 32);
    for (unsigned i = 0; i < kSongIdCount; ++i) {
        if (((mask >> i) & 1u) == 0 || (avoid && static_cast<int>(i) == previous)) continue;
        if (pick == 0) return static_cast<int>(i);
        --pick;
    }
    return -1;
}

// 保存する番号（1〜NK_SONG_MAX_ADDED）。空いている最も小さい番号を返し、全部埋まっていれば 0（保存した曲が上限）。
inline unsigned song_free_slot(const bool used[NK_SONG_MAX_ADDED])
{
    for (unsigned slot = 1; slot <= NK_SONG_MAX_ADDED; ++slot) {
        if (!used[slot - 1]) return slot;
    }
    return 0;
}

// 置き場の状態。曲の選び方・消す・戻す・選んで歌うの判定（下の song_*_check）が見る。NVS・解析器には依存しない（song_store.cpp が、持っている状態からこれを作る）。
struct SongState {
    uint8_t preset_off = 0;      // bit i = 本体の曲 i（ID i）に「歌わない」印がある（NVS のキー preset_off と同じ並び）
    uint8_t added_used = 0;      // bit i = 足した曲の番号 i + 1（ID 3 + i）が NVS にある
    uint8_t added_ok = 0;        // bit i = その曲が歌える（解析器で読めた）。added_used の部分集合として扱う（読めない曲は一覧に残すが、歌わない）
    uint8_t added_en = 0;        // bit i = その曲が英語の曲（lang=en の行がある。DLS-314）。本体の 3 曲は日本語
    bool voice_en = false;       // 声が英語（語彙 85）。声と言語の違う曲は「歌って」の候補にも、選んで歌う曲にもしない（DLS-314）
};

// DLS-314: 曲の言語。lang=en の行（頭の空白と # 以降のコメントを除いて、ちょうど lang=en）があれば英語、無ければ日本語。
// 書式は nonkiTTS-dev の英語の曲（tools/sing/meta/en_score.py。bpm= などと同じ形の 1 行）と同じ
inline bool song_text_lang_en(const char *text, size_t len)
{
    size_t pos = 0;
    const char *line;
    size_t n;
    while (pos < len) {
        size_t end = pos;
        while (end < len && text[end] != '\n') ++end;
        line = text + pos; n = end - pos;
        pos = end < len ? end + 1 : end;
        size_t a = 0;
        while (a < n && (line[a] == ' ' || line[a] == '\t')) ++a;
        size_t b = a;
        while (b < n && !(line[b] == '#' && (b == a || line[b - 1] == ' ' || line[b - 1] == '\t'))) ++b;
        while (b > a && (line[b - 1] == ' ' || line[b - 1] == '\t' || line[b - 1] == '\r')) --b;
        if (b - a == 7 && std::strncmp(line + a, "lang=en", 7) == 0) return true;
    }
    return false;
}

// 声の言語の曲を ID の bit で返す（足した曲は added_en の bit で決まる）。歌えるか（印・読めるか）は見ない。
// 本体の曲（ID 0〜2）は声の言語の組を使う（日本語の声は日本語の 3 曲、英語の声は英語の 3 曲。song_store.cpp。DLS-318）ので、いつも声の言語の曲
inline uint8_t song_lang_mask(const SongState &state)
{
    const unsigned presets = kSongPresetMask;
    const unsigned added = static_cast<unsigned>(state.voice_en ? state.added_en : ~state.added_en) & kSongAddedMask;
    return static_cast<uint8_t>(presets | (added << kSongPresetCount));
}

// 歌える曲を ID の bit で返す（本体の曲は印の無いもの、足した曲は NVS にあって読めたもの）。「歌って」の候補と、最後の 1 曲の判定が使う。
inline uint8_t song_singable_mask(const SongState &state)
{
    const unsigned presets = static_cast<unsigned>(~state.preset_off) & kSongPresetMask;
    const unsigned added = static_cast<unsigned>(state.added_used & state.added_ok) & kSongAddedMask;
    return static_cast<uint8_t>(presets | (added << kSongPresetCount));
}

// 「歌って」の候補（DLS-314）: 歌える曲のうち、声の言語の曲。最後の 1 曲の判定（song_delete_check）は言語を見ない（声を書き替えると候補が変わるので、
// 言語で数えると、別の言語の声のときに曲を消せてしまったり消せなかったりする）。
inline uint8_t song_sing_mask(const SongState &state)
{
    return static_cast<uint8_t>(song_singable_mask(state) & song_lang_mask(state));
}

// 一覧の曲を選んで歌わせる（PLAY）。NK_SONG_OK（歌える）か、NO_SUCH（範囲外・足した曲の番号が空・本体の曲に印がある）か、BAD_SONG（足した曲が読めない）か、
// OTHER_LANG（曲の言語が声の言語と違う。DLS-314）。
inline uint8_t song_play_check(const SongState &state, unsigned id)
{
    if (id >= kSongIdCount) return NK_SONG_ERR_NO_SUCH;
    if (id < kSongPresetCount) {
        if ((state.preset_off >> id) & 1u) return NK_SONG_ERR_NO_SUCH;
    } else {
        const unsigned bit = id - kSongPresetCount;
        if (((state.added_used >> bit) & 1u) == 0) return NK_SONG_ERR_NO_SUCH;
        if (((state.added_ok >> bit) & 1u) == 0) return NK_SONG_ERR_BAD_SONG;
    }
    return ((song_lang_mask(state) >> id) & 1u) ? NK_SONG_OK : NK_SONG_ERR_OTHER_LANG;
}

// 消す（DELETE）。NK_SONG_OK（消せる）か、NO_SUCH（範囲外・足した曲の番号が空・本体の曲が消してある）か、
// LAST_SONG（歌える最後の 1 曲。消すと「歌って」で歌う曲が無くなる）。読めない足した曲は歌える曲に数えないので、いつでも消せる。
inline uint8_t song_delete_check(const SongState &state, unsigned id)
{
    if (id >= kSongIdCount) return NK_SONG_ERR_NO_SUCH;
    if (id < kSongPresetCount) {
        if ((state.preset_off >> id) & 1u) return NK_SONG_ERR_NO_SUCH;
    } else if (((state.added_used >> (id - kSongPresetCount)) & 1u) == 0) {
        return NK_SONG_ERR_NO_SUCH;
    }
    const unsigned singable = song_singable_mask(state);
    if (((singable >> id) & 1u) != 0 && (singable & ~(1u << id)) == 0) return NK_SONG_ERR_LAST_SONG;
    return NK_SONG_OK;
}

// 戻す（RESTORE）。印のある本体の曲だけ NK_SONG_OK。それ以外（印が無い・足した曲・範囲外）は NO_SUCH。戻すと歌える曲が増えるだけなので、最後の 1 曲の制限は無い。
inline uint8_t song_restore_check(const SongState &state, unsigned id)
{
    return id < kSongPresetCount && ((state.preset_off >> id) & 1u) ? NK_SONG_OK : NK_SONG_ERR_NO_SUCH;
}

// ためる場所。CTRL [0x2C]（空にする）と [0x2D]（1 行足す）が使う。1 行ごとに 1 B の改行を数え、NK_SONG_MAX_BYTES を超える行は足さない。
// 歌の領域（voice_player の song）とは別なので、起動語の「歌って」が歌う曲を替えても、画面でためた曲は変わらない。
struct SongStage {
    char text[NK_SONG_MAX_BYTES + 1];
    size_t len;          // text の長さ（NUL を含まない）
    unsigned lines;      // 足した行の数
};

inline void song_stage_clear(SongStage *stage)
{
    stage->len = 0;
    stage->lines = 0;
    stage->text[0] = '\0';
}

// 1 行を足す。戻り値は NK_SONG_OK（足した）か理由。足さなかったときは何も変えない。
//   BAD_SONG: 空・NK_SONG_LINE_MAX を超える・NUL か改行が入っている（行番号が狂うので改行は入れさせない）
//   TOO_BIG: 足すと NK_SONG_MAX_BYTES（改行を含む）を超える
inline uint8_t song_stage_add(SongStage *stage, const uint8_t *line, size_t n)
{
    if (n == 0 || n > NK_SONG_LINE_MAX) return NK_SONG_ERR_BAD_SONG;
    for (size_t i = 0; i < n; ++i) {
        if (line[i] == 0 || line[i] == '\n') return NK_SONG_ERR_BAD_SONG;
    }
    if (stage->len + n + 1 > NK_SONG_MAX_BYTES) return NK_SONG_ERR_TOO_BIG;
    std::memcpy(stage->text + stage->len, line, n);
    stage->len += n;
    stage->text[stage->len++] = '\n';
    stage->text[stage->len] = '\0';
    ++stage->lines;
    return NK_SONG_OK;
}

// text（長さ len）の次の 1 行を [*pos, 行末) として取り出す（改行は含まない）。取り出したら true、*pos を次の行の頭へ進める。終わりなら false。
inline bool song_next_line(const char *text, size_t len, size_t *pos, const char **line, size_t *n)
{
    if (*pos >= len) return false;
    size_t end = *pos;
    while (end < len && text[end] != '\n') ++end;
    *line = text + *pos;
    *n = end - *pos;
    *pos = end < len ? end + 1 : end;
    return true;
}

// nk_sing_parse の理由（"12 行目: …"）から行番号を取り出す。行の付かない理由（曲が長すぎる・楽譜が空）は 0。
inline unsigned song_error_line(const char *err)
{
    unsigned value = 0;
    size_t digits = 0;
    while (err[digits] >= '0' && err[digits] <= '9' && digits < 5) value = value * 10 + static_cast<unsigned>(err[digits++] - '0');
    return digits > 0 && std::strncmp(err + digits, " 行目", 7) == 0 ? value : 0;
}

// s の先頭から max_bytes 以内の、UTF-8 の文字の切れ目までの長さ（文字の途中で切らない）。
inline size_t song_utf8_fit(const char *s, size_t max_bytes)
{
    size_t n = std::strlen(s);
    if (n <= max_bytes) return n;
    n = max_bytes;
    while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;
    return n;
}

// STATUS [0xA2]: [op][ok][reason][line:u16 LE][bytes:u16 LE][message NUL 終端]。書いた長さを返す（cap が足りなければ 0）。
// message は NK_SONG_MESSAGE_BYTES - 1 B まで（文字の途中で切らない）。null は空。
inline size_t song_encode_result(uint8_t *out, size_t cap, uint8_t op, uint8_t reason, uint16_t line, uint16_t bytes, const char *message)
{
    const size_t mlen = message ? song_utf8_fit(message, NK_SONG_MESSAGE_BYTES - 1) : 0;
    if (cap < 9 + mlen) return 0;
    out[0] = NK_STATUS_SONG_RESULT;
    out[1] = op;
    out[2] = reason == NK_SONG_OK ? 1 : 0;
    out[3] = reason;
    out[4] = static_cast<uint8_t>(line & 0xFF);
    out[5] = static_cast<uint8_t>(line >> 8);
    out[6] = static_cast<uint8_t>(bytes & 0xFF);
    out[7] = static_cast<uint8_t>(bytes >> 8);
    if (mlen) std::memcpy(out + 8, message, mlen);
    out[8 + mlen] = '\0';
    return 9 + mlen;
}

// STATUS [0xA3]: [idx][total][id][flags][bytes:u16 LE][title NUL 終端]。total = 0 のときは [0xA3][0][0] の 3 B（一覧が空 = 曲の置き場が使えない）。
// title は NK_SONG_TITLE_BYTES - 1 B まで（文字の途中で切らない）。null は空。書いた長さを返す（cap が足りなければ 0）。最長 55 B。
inline size_t song_encode_item(uint8_t *out, size_t cap, uint8_t idx, uint8_t total, uint8_t id, uint8_t flags, uint16_t bytes, const char *title)
{
    if (total == 0) {
        if (cap < 3) return 0;
        out[0] = NK_STATUS_SONG_ITEM; out[1] = 0; out[2] = 0;
        return 3;
    }
    const size_t tlen = title ? song_utf8_fit(title, NK_SONG_TITLE_BYTES - 1) : 0;
    if (cap < 8 + tlen) return 0;
    out[0] = NK_STATUS_SONG_ITEM;
    out[1] = idx;
    out[2] = total;
    out[3] = id;
    out[4] = flags;
    out[5] = static_cast<uint8_t>(bytes & 0xFF);
    out[6] = static_cast<uint8_t>(bytes >> 8);
    if (tlen) std::memcpy(out + 7, title, tlen);
    out[7 + tlen] = '\0';
    return 8 + tlen;
}

} // namespace nk
