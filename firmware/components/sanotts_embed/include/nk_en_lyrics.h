/* DLS-320: 英語の歌詞の曲（lang=en、1 音符に 1 音節の英字の歌詞）を、端末の上で音素の譜（nk_sing.h の英語の譜）にする。
 * nonkiTTS-dev bb2cd78 の PC の前処理（tools/sing/meta/en_score.py の build と sing_en.c の cut）を C に移したもの。
 * 規則は同じ: 句（休符で区切る）ごとに語をつないだ英文を英語の前処理（en_text_to_ids）で ids にし、nonki_build_syllables_en の音節の頭で切り、
 * 語ごとに音節の数（母音の数）と書いた音符の数を照らす。合えば音符ごとの歌詞を記号を . でつないだもの（D.AE1 / SH.IH0.NG.|）に置き換える。
 * 句読点（, ; . ! ?）は前処理に渡さない（話し声の休止が音符の時間を食う、nonkiTTS-dev DLS-585）。
 * 音素の譜（歌詞に強勢の数字がある。PC の前処理が書いたもの）はそのまま読む（置き換えは要らない）。
 * ESP-IDF に依存しない（ホストの試験 tools/test_en_lyrics.py で同じ実装を使う）。英語の前処理は呼び手が渡す（端末は dict 区画の辞書と G2P）。 */
#ifndef NK_EN_LYRICS_H
#define NK_EN_LYRICS_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 英文 → ids（en_text_to_ids と同じ）。0 = 成功 */
typedef int (*nk_en_ids_fn)(void *ctx, const char *text, size_t n, int32_t *ids, int32_t cap, int32_t *n_ids);

/* lang=en の曲で、歌詞が英字の音符（強勢の数字の無い歌詞）があれば 1（音素の譜にする要がある）。それ以外は 0 */
int nk_en_lyrics_needed(const char *score);

/* score（英字の歌詞の曲）を音素の譜にして out に書く（見出しの行はそのまま、コメントは除く。行の数は変えない）。0 = 成功。
 * 失敗は -1 で、err に理由（行が分かれば「N 行目: …」。合わない語は「「fire」は 2 音節（F AY1 ER0）、書いた音符は 1」）を書く */
int nk_en_lyrics_convert(const char *score, char *out, size_t out_n, nk_en_ids_fn to_ids, void *ctx, char *err, size_t err_n);

/* 英語の前処理なしでできる検査だけ（歌詞の字・音符の形・休符をまたぐ語・lang=en）。0 = 通る。音節の数は照らさない
 * （英語の前処理が開いていないとき = 起動の途中・日本語の声の端末で、曲を確かめるのに使う） */
int nk_en_lyrics_check(const char *score, char *err, size_t err_n);

/* 字幕に出す句ごとの歌詞（英字の歌詞の曲から）。句（休符で区切る）を '\n' でつなぎ、語は空白で、- で続く音節はつなげる
 * （Twin- kle, → Twinkle,）。句の数を返す（読めない・入りきらないときは -1） */
int nk_en_lyrics_display(const char *score, char *out, size_t out_n);

#ifdef __cplusplus
}
#endif

#endif
