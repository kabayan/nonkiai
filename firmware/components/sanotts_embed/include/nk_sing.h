/* nonkiTTS に歌わせるための、曲のテキストの解釈・長さと高さの計画・音量の補正（sing32 DLS-010 / DLS-011）。
 *
 * ESP-IDF にも OS にも依存しない C99。PC の道具（server/tools/nonki/sing_host.c）と nonkiact2 のファームが同じ実装を使う。
 * 静的な領域は持たない。作業領域は呼び出し側が確保して渡す（端末では PSRAM）。
 *
 * 流れ:
 *   nk_sing_parse()        曲のテキスト（かな:音名:拍）を、句（休符で区切る）と単位（1 かな = 1 モーラ）にする
 *   nk_sing_arm()          1 句ぶんの計画を、nonkiTTS のコアの入口（patch_core.py が足す nonki_sing_*）に仕掛ける
 *     → nonki_stream_init() の中で、長さの予測の直後に計画が走る（音符に合わせた長さ・高さ・モーラの高さの入力）
 *   nk_sing_disarm()       仕掛けを外す（外さないと、次のふつうの発話が歌の設定で走る）
 *   nk_sing_level()        1 句の PCM の、小さい音を持ち上げる
 *
 * 曲のテキストの書式は server/song.py と同じ（bpm= / transpose= / 歌詞:音名:拍 / -:R:拍 / # 以降はコメント）に、歌わせ方の 2 行を足したもの:
 *   key=<半音>   全体の移調（声の高さに合わせる）。書けば、呼び出し側が渡す既定の移調の代わりに使う。音符より前に書く
 *   hold=<N>     音の中の位置を止めるフレーム（1〜32）。書けば、声の既定値の代わりに使う
 *   title=<曲名>  端末が歌う前に相づちに続けて「<曲名>を歌うね。」と言うための名前（行の終わりまで。歌には使わない）
 */
#ifndef NK_SING_H
#define NK_SING_H

#include <stddef.h>
#include <stdint.h>
#include "nonkitts.h"
#include "mora_f0.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NK_SING_MAX_UNITS   640      /* 1 曲の単位（モーラ）の上限 */
#define NK_SING_MAX_PHRASES 96       /* 1 曲の句の上限 */
#define NK_SING_TEXT_BYTES  4096     /* 句ごとのかな（NUL 終端）を並べる領域 */
#define NK_SING_MAX_FRAMES  4096     /* 1 句のフレームの上限（約 47 秒） */
#define NK_SING_MAX_MORAS   128      /* 1 句のモーラの上限 */
#define NK_SING_MAX_IDS     600      /* 1 句の記号の上限 */

typedef struct { float hz, t0, dur; } nk_sing_unit;           /* 高さ（Hz。移調込み）・始まり（曲の頭から秒）・長さ（秒） */
typedef struct { uint16_t first, count, text_off; } nk_sing_phrase;

typedef struct {
    float bpm, total_s;
    int transpose, n_units, n_phrases, text_used;
    int key;                 /* 実際に使った移調（key= の行があればその値、無ければ渡された既定） */
    int hold;                /* hold= の行の値。無ければ -1（声の既定を使う） */
    nk_sing_unit unit[NK_SING_MAX_UNITS];
    nk_sing_phrase phrase[NK_SING_MAX_PHRASES];
    char text[NK_SING_TEXT_BYTES];
} nk_sing_song;

/* 声ごとの値と歌い方。v_slope / v_icpt は、その声の話し声で求めた「モーラの高さの入力 v = v_slope·ln(Hz) + v_icpt」 */
typedef struct {
    float v_slope, v_icpt;
    int pos_hold;            /* 音の中の位置をこのフレームで止める（DLS-011。0 = 止めない） */
    int vibrato;             /* 0 / 1 */
    int level;               /* 小さい音の持ち上げ 0 / 1 */
    int key;                 /* 既定の移調（半音）。曲の真ん中を声のふだんの高さに寄せる値 */
} nk_sing_voice;

/* female2pf-v5 の値（sing32 の raw/20261203_chat_k1_judgement.md §2 の K1） */
#define NK_SING_VOICE_FEMALE2PF { 4.100501f, -24.545619f, 3, 1, 1, 5 }
/* man2pf-v5 の値（raw/20261203_probe_device_dry_and_man2.md §5 の L4） */
#define NK_SING_VOICE_MAN2PF    { 6.362227f, -33.160412f, 2, 1, 1, -7 }

/* 1 句ぶんの作業領域。呼び出し側が確保する（約 40 KB） */
typedef struct {
    const nk_sing_unit *u; int n;                 /* この句の単位 */
    nk_sing_voice voice;
    int status;                                   /* 計画の結果: 0 = 成功 / 負 = 失敗（NK_SING_ERR_*） */
    int n_ids, n_mora, n_frames, lead;            /* lead = 句の頭の拍より前に出るフレーム数 */
    int n_quiet;                                  /* nk_sing_level が数えた、持ち上げても足りない音（句の中央の 0.14 倍未満）の数 */
    nonki_mora mo[NK_SING_MAX_MORAS];
    nonki_mora_f0 mf[NK_SING_MAX_MORAS];
    int32_t d[NK_SING_MAX_IDS];                   /* 計画した長さ（音量の補正が使う） */
    float f0[NK_SING_MAX_FRAMES];                 /* フレームごとの高さ（Hz） */
    float rms[NK_SING_MAX_FRAMES];                /* 音量の補正の作業用 */
    float gx[NK_SING_MAX_MORAS], gg[NK_SING_MAX_MORAS];
    int lv_k, lv_np, lv_ng, lv_seg;               /* nk_sing_level_feed の進み: 次に測るモーラ / 測った数 / 倍率を決めた数 / 補間の区間 */
    size_t lv_done;                               /* 倍率を掛け終えた標本の数 */
} nk_sing_work;

/* 曲の頭からここまでの母音の大きさ（小さい順）。nk_sing_level_feed が、小さい音の基準（中央の値）に使う。曲の頭で n = 0 にする */
#define NK_SING_HIST 640
typedef struct { float v[NK_SING_HIST]; int n; } nk_sing_hist;

#define NK_SING_ERR_SYNTAX   -1   /* 曲のテキストが読めない */
#define NK_SING_ERR_TOO_BIG  -2   /* 上限を超えた */
#define NK_SING_ERR_MORA     -3   /* 句のかなの数と、TTS が数えたモーラの数が合わない */

/* 曲のテキストを解釈する。key は全体に足す半音（声の高さに合わせる移調）。失敗したら負を返し、err に理由を書く */
int nk_sing_parse(const char *score, int key, nk_sing_song *song, char *err, size_t err_n);

/* 曲のテキストの title= の行の値を out に写す（前後の空白は除く）。無ければ空にして 0 を返す */
int nk_sing_title(const char *score, char *out, size_t out_n);

/* 句 p を歌わせる準備をする。この後 nonki_g2p(song->text + phrase.text_off) で作った ids で nonki_stream_init を呼ぶ */
void nk_sing_arm(nk_sing_work *w, const nk_sing_song *song, int p, const nk_sing_voice *voice);
void nk_sing_disarm(void);

/* 1 句の PCM（nk_sing_arm で作った句。n 標本）の小さい音を持ち上げる。voice.level が 0 なら数えるだけ（w->n_quiet）で、音は変えない */
void nk_sing_level(nk_sing_work *w, int16_t *pcm, size_t n);

/* 合成しながら鳴らすための、同じ補正の前から順に決める版（sing32 DLS-015）。
 *   nk_sing_level_begin()  句の合成を始める前（nonki_stream_init の後）に呼ぶ
 *   nk_sing_level_feed()   句の PCM の先頭から n 標本までできたら呼ぶ（final = 句の最後まで来た）。返す値は、倍率を掛け終えて
 *                          もう変わらない標本の数（先頭から）。そこまでは鳴らしてよい
 * 小さい音の基準は、句の中央ではなく「曲の頭から、その音の次の音までの母音の大きさの中央」。ある音の倍率は次の音を測った時に決まるので、
 * 結果は PCM をどう区切って渡しても同じ（PC と端末で同じ音になる）。 */
void nk_sing_level_begin(nk_sing_work *w);
size_t nk_sing_level_feed(nk_sing_work *w, nk_sing_hist *h, int16_t *pcm, size_t n, int final);

#ifdef __cplusplus
}
#endif
#endif
