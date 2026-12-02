#pragma once
// SAAN の重み blob（model パーティションに書く重み）の大きさを、blob 自身の表から求める。
//
// 起動の画面と [BOOT] voice の行の声の識別（SHA-256 の先頭 8 桁）は、声の値の記録（voice_params.h）に blob の大きさと SHA-256 が
// 入っているとき、それを使う。記録が無い（v5 は記録を使わない）・壊れている・今のモデルと合わないときは、blob そのものの
// SHA-256 を計算する（DLS-162）。そのとき blob の大きさ（model の枠 - 末尾の記録 4096 B より小さい）を知る手段がこれ。
//
// 大きさ = 表の各テンソルの offset + nbytes の最大を 16 B 境界に切り上げた値（表そのものの終わりより小さくならない）。
// 手元の 4 つの blob（pf 前の v5 の female2 / man2 と pf の female2pf / man2pf。v2-excite の重みは消した）で、ファイルの大きさと一致し、先頭からの SHA-256 が
// ファイルの SHA-256 と同じになることを tools/test_blob_sha8.py が確かめる。
//
// レイアウト（third_party/sanoTTS-jp/csrc/nonkitts.c の nonki_weights_open / nonki_tensor と同じ。整数は LE）:
//   0 "SAAN"  4 version u32（1 か 2）  8 n_tensors u32  16 から n_tensors 個の表（1 個 104 B）
//   表の 1 個 = name[64] / dtype u32 / u32 / dims 4×u32 / offset u64 / nbytes u64（offset は blob の先頭から）
// ESP-IDF にも FreeRTOS にも依存しない（ファームとホストの試験で同じ実装を使う）。
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NK_BLOB_NAME_LEN 64u
#define NK_BLOB_HDR_ENT  (NK_BLOB_NAME_LEN + 4u + 4u + 16u + 8u + 8u)   // nonkitts.c の HDR_ENT

static inline uint64_t nk_blob_rd(const uint8_t *p, unsigned bytes) {
    uint64_t v = 0;
    for (unsigned i = bytes; i-- > 0;) v = (v << 8) | p[i];
    return v;
}

// img は blob の先頭（model の写しの先頭）。cap は読んでよい上限（model の枠 - 末尾の記録セクタ）。
// 戻り値 = blob の大きさ。SAAN でない・版が違う・表が cap を超える・テンソルの範囲が溢れる・cap を超える、のどれかなら 0。
static inline size_t nk_blob_bytes(const uint8_t *img, size_t cap) {
    if (!img || cap < 16u || memcmp(img, "SAAN", 4) != 0) return 0;
    const uint64_t version = nk_blob_rd(img + 4, 4);
    if (version != 1u && version != 2u) return 0;
    const uint64_t n = nk_blob_rd(img + 8, 4);
    if (n == 0u || n > (cap - 16u) / NK_BLOB_HDR_ENT) return 0;
    uint64_t end = 16u + n * NK_BLOB_HDR_ENT;
    for (uint64_t i = 0; i < n; ++i) {
        const uint8_t *e = img + 16u + i * NK_BLOB_HDR_ENT + NK_BLOB_NAME_LEN;
        const uint64_t off = nk_blob_rd(e + 24, 8), nbytes = nk_blob_rd(e + 32, 8);
        if (off > cap || nbytes > cap || off + nbytes > cap) return 0;
        if (off + nbytes > end) end = off + nbytes;
    }
    end = (end + 15u) & ~(uint64_t)15u;
    return end <= cap ? (size_t)end : 0;
}

#ifdef __cplusplus
}
#endif
