#pragma once
// DLS-258: ためた曲・保存した曲を、端末の歌の解析器（nk_sing_parse。歌うときと同じ実装）で確かめる。
// 保存の前・試しに歌う前・起動時に使い、読めない曲を保存しない・選ばないための関門にする。ESP-IDF に依存しない（ホストの試験と同じ実装を使う）。
#include <cstddef>
#include <cstdint>
#include <cstring>
#include "nk_sing.h"
#include "song_core.h"

namespace nk {

struct SongCheck {
    uint8_t reason = NK_SONG_OK;   // NK_SONG_OK / NK_SONG_ERR_EMPTY / TOO_BIG / BAD_SONG
    uint16_t line = 0;             // 読めなかった行（1 起点。特定できない・該当しないときは 0）
    char message[NK_SONG_MESSAGE_BYTES] = {};   // 解析器の理由（BAD_SONG のときだけ）
};

// text[0..len) を確かめる。text[len] は NUL であること（解析器は NUL 終端の文字列を読む）。
// work は nk_sing_song 1 個分（約 12 KB。スタックに置かず、呼び出し側が PSRAM などに確保する）。key は曲に key= が無いときの移調。
inline SongCheck song_check(const char *text, size_t len, nk_sing_song *work, int key = kSongDefaultKey)
{
    SongCheck check;
    if (len == 0) { check.reason = NK_SONG_ERR_EMPTY; return check; }
    if (len > NK_SONG_MAX_BYTES) { check.reason = NK_SONG_ERR_TOO_BIG; return check; }
    if (std::memchr(text, '\0', len) != nullptr || text[len] != '\0') {
        check.reason = NK_SONG_ERR_BAD_SONG;
        std::strncpy(check.message, "曲に NUL が入っています", sizeof(check.message) - 1);
        return check;
    }
    char reason[160] = {};   // 理由は文字の途中で切れることがあるので、長めに受けてから文字の切れ目で切る
    if (nk_sing_parse(text, key, work, reason, sizeof(reason)) != 0) {
        check.reason = NK_SONG_ERR_BAD_SONG;
        check.line = static_cast<uint16_t>(song_error_line(reason));
        const size_t n = song_utf8_fit(reason, sizeof(check.message) - 1);
        std::memcpy(check.message, reason, n);
        check.message[n] = '\0';
    }
    return check;
}

} // namespace nk
