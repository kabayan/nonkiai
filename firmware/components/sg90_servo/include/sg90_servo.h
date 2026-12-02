// SG90 サーボを LEDC の 50Hz PWM で動かす（DLS-250。元は sg90 プロジェクトの DLS-002）。
// ESP-IDF の LEDC と GPIO だけに依存する。nonkiact2 では Grove の GPIO2 を外付け IR（RMT）と取り合うので、
// 付ける（init）・外す（deinit）の両方を持ち、外した後のパッドは普通の GPIO の出力 0（LOW）にする。
#pragma once

#include <stdint.h>
#include "driver/ledc.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int gpio;                  // 信号ピン。AtomS3R の Grove 黄線 = G2
    ledc_timer_t timer;        // M5GFX のバックライト（Light_PWM は channel 7 / timer 3。AtomS3R は I2C 式で LEDC を使わない）と重ならないもの
    ledc_channel_t channel;
    uint16_t min_pulse_us;     // 0° のパルス幅
    uint16_t max_pulse_us;     // 180° のパルス幅
} sg90_servo_config_t;

// AtomS3R の Grove G2、LEDC timer1 / channel1、0.5–2.4ms（0–180°）、50Hz・14bit。
#define SG90_SERVO_CONFIG_DEFAULT() {      \
    .gpio = 2,                             \
    .timer = LEDC_TIMER_1,                 \
    .channel = LEDC_CHANNEL_1,             \
    .min_pulse_us = 500,                   \
    .max_pulse_us = 2400,                  \
}

// PWM を出し始める。initial_deg の幅の最初のパルスから出るので、サーボは初期位置へ（今の位置から全速で）動く。
// 0–180 を超える値は 180 に丸める。GPIO を他の周辺機器（RMT）が持っていても、予約を外して LEDC の信号を配線し直す。
esp_err_t sg90_servo_init(const sg90_servo_config_t *cfg, uint8_t initial_deg);
// 0–180 を超える値は 180 に丸める。init していなければ ESP_ERR_INVALID_STATE。
esp_err_t sg90_servo_set_angle(uint8_t deg);
uint8_t sg90_servo_get_angle(void);
// PWM を止めて GPIO を放す。パッドは LEDC から切り離して、普通の GPIO の出力 0 にする（外付けの機器から見て、
// PWM が止まって LOW のまま）。サーボはその位置で止まり、支えを失う。init していなければ ESP_ERR_INVALID_STATE。
esp_err_t sg90_servo_deinit(void);
// 角度 → パルス幅（試験用に公開）。
uint32_t sg90_servo_pulse_us(const sg90_servo_config_t *cfg, uint8_t deg);

#ifdef __cplusplus
}
#endif
