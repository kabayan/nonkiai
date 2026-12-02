#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// M5Unified を初期化する (M5.begin)。IMU とスピーカーの両方が M5.config を通るため、
// 個々のサブシステムではなくここで一度だけ呼ぶ。
//
// 呼ぶ順序: nk_ble_init() の後、nk_imu_init() / nk_audio_init() の前。
// (notif DLS-190: BLE controller は内部 DRAM の連続ブロックを要求する。M5.begin は
//  M5GFX を含む重い初期化なので、BLE init より前に置くと GATT discovery が壊れる)
void nk_board_init(void);

// 載っている部品の有無。機種名ではなく、M5.begin() が実際に見つけた部品で
// nk_board_init() の中で一度だけ決め、以後は読むだけ。nk_board_init() より前は両方 false。
//   AtomS3R + Echo Base: 画面あり / IMU あり
//   EchoS3R            : 画面なし / IMU なし
bool nk_board_has_display(void);
bool nk_board_has_imu(void);

// ES8311 (マイク・スピーカーのコーデック) が載っている I2C のピン。コーデックのレジスタを
// 触るとき、I2C port1 を一時的にここへ切り替える。
//   AtomS3R + Echo Base: 外部バス SDA38 / SCL39
//   EchoS3R            : 内部バス SDA45 / SCL0
// nk_board_init() より前は Echo Base の値を返す。
int nk_board_codec_sda(void);
int nk_board_codec_scl(void);

// ES8311 のレジスタを 1 つ読む／書く（DLS-221: 声の DAC 音量 REG32 を Speaker.begin() の後で書き直す）。
// I2C port1 を codec のピンへ一時的に切り替える（voice_listen の configure_codec と同じ。同じピンなら何もしない）。
// 呼ぶ前に IMU を止めて idle を待つこと（imu_sampler の nk_imu_suspend + nk_imu_wait_idle。EchoS3R は IMU なしで不要）。
// write は書いた後に読み直し、*read_back に入れる（NULL 可）。書き込みと読み直しの両方が成功したときだけ true。
// 書き込み自体が成功したかは *wrote に入る（NULL 可）。*wrote = true で戻り値が false は「書けたが読み戻せなかった」で、
// レジスタの実際の値は分からない（新しい値になっているかもしれない）。呼び出し側は、読み直して確かめられるまで旧い値を前提にしないこと。
bool nk_board_codec_read_reg(uint8_t reg, uint8_t *value);
bool nk_board_codec_write_reg(uint8_t reg, uint8_t value, uint8_t *read_back, bool *wrote);

#ifdef __cplusplus
}
#endif
