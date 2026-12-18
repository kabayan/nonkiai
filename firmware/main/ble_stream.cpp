#include "ble_stream.h"

#include <stdio.h>
#include <string.h>
#include <atomic>
#include <algorithm>

#include "esp_log.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "esp_mac.h"
#include "esp_app_desc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "host/ble_gatt.h"
#include "host/ble_hs.h"
#include "host/ble_uuid.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

#include "audio_cue.h"
#include "board.h"
#include "device_clock.h"
#include "device_weather.h"
#include "direction_ir.h"
#include "imu_sampler.h"
#include "listen_intents.h"
#include "listen_messages.h"   // DLS-336: 物語の文（CTRL 0x37）
#include "model_writer.h"
#include "servo_option.h"
#include "sdkconfig.h"
#if CONFIG_NK_BOARD_STACKCHAN
#include "subtitle.h"   // DLS-284: 字幕を出せるか（nk_subtitle_available）。StackChan のビルドだけ
#endif
#include "song_core.h"
#include "song_store.h"
#include "reply_edit.h"
#include "wire_format.h"
#include "voice_config.h"
#include "nk_tts.h"
#include "voice_player.h"

static const char *const kTag = "nk-ble";
static const char *const kDeviceName = "nonkiai";

// BLE_UUID128_INIT は canonical 表記の逆順 (little-endian) でバイトを取る。
// canonical: a1b2000X-5d3f-4e8a-9c21-7f6e5d4c3b2a
#define NK_UUID128(lsb0, lsb1)                                     \
    BLE_UUID128_INIT(0x2a, 0x3b, 0x4c, 0x5d, 0x6e, 0x7f, 0x21,     \
                     0x9c, 0x8a, 0x4e, 0x3f, 0x5d, lsb0, lsb1, 0xb2, 0xa1)

static const ble_uuid128_t kSvcUuid    = NK_UUID128(0x00, 0x00);
static const ble_uuid128_t kStreamUuid = NK_UUID128(0x01, 0x00);
static const ble_uuid128_t kCtrlUuid   = NK_UUID128(0x02, 0x00);
static const ble_uuid128_t kStatusUuid = NK_UUID128(0x03, 0x00);
static const ble_uuid128_t kInfoUuid   = NK_UUID128(0x04, 0x00);
static const ble_uuid128_t kModelUuid  = NK_UUID128(0x05, 0x00);
static const ble_uuid128_t kModelStateUuid = NK_UUID128(0x06, 0x00);

static uint16_t s_stream_handle = 0;
static uint16_t s_status_handle = 0;
static uint16_t s_model_state_handle = 0;
static bool s_model_subscribed = false;
static uint16_t s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
static std::atomic<uint32_t> s_connection_generation{0};
static bool s_stream_subscribed = false;
static bool s_status_subscribed = false;
static uint8_t s_own_addr_type = 0;

static void start_advertising(void);

// ---------------------------------------------------------------- GATT

static int model_access(uint16_t conn_handle, uint16_t, struct ble_gatt_access_ctxt *ctxt, void *)
{
    s_conn_handle = conn_handle;
    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        char json[513];
        const uint16_t mtu = ble_att_mtu(conn_handle);
        const uint16_t max_data = mtu > 12 ? std::min<unsigned>(NK_MODEL_DATA_BYTES, mtu - 12) : 0;
        const int len = nk_model_writer_info(json, sizeof(json), max_data);
        if (len <= 0 || (size_t)len >= sizeof(json)) return BLE_ATT_ERR_UNLIKELY;
        return os_mbuf_append(ctxt->om, json, len) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) return BLE_ATT_ERR_UNLIKELY;
    uint8_t payload[NK_MODEL_PACKET_BYTES]; uint16_t len = 0;
    if (ble_hs_mbuf_to_flat(ctxt->om, payload, sizeof(payload), &len) != 0)
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    return nk_model_writer_submit(payload, len, s_connection_generation.load()) ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

static int model_state_access(uint16_t conn_handle, uint16_t, struct ble_gatt_access_ctxt *ctxt, void *)
{
    s_conn_handle = conn_handle;
    if (ctxt->op != BLE_GATT_ACCESS_OP_READ_CHR) return BLE_ATT_ERR_READ_NOT_PERMITTED;
    uint8_t state[NK_MODEL_STATE_BYTES]; nk_model_writer_status(state);
    return os_mbuf_append(ctxt->om, state, sizeof(state)) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

// INFO の JSON の "app" に入れる、端末で動いているアプリの版（DLS-214）。
// esp_app_desc_t.version は idf.py が git describe から埋める（最大 31 字 + NUL）。JSON の文字列を壊さないよう、
// 英数字と . - _ + 以外（二重引用符・バックスラッシュ・制御文字・非 ASCII）は _ に置き換える。out_size は NUL を含めた大きさ。
static void app_version_json_safe(char *out, size_t out_size)
{
    if (out_size == 0) return;
    size_t n = 0;
    const esp_app_desc_t *desc = esp_app_get_description();
    if (desc != nullptr) {
        for (size_t i = 0; i < sizeof(desc->version) && desc->version[i] != '\0' && n + 1 < out_size; ++i) {
            const char c = desc->version[i];
            const bool plain = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                               c == '.' || c == '-' || c == '_' || c == '+';
            out[n++] = plain ? c : '_';
        }
    }
    out[n] = '\0';
}

static int info_access(uint16_t conn_handle, uint16_t attr_handle,
                       struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)attr_handle; (void)arg;
    // A failed GAP connect callback can leave the cached handle unset even
    // while GATT access is active. This callback supplies the live handle.
    s_conn_handle = conn_handle;
    if (ctxt->op != BLE_GATT_ACCESS_OP_READ_CHR) {
        return BLE_ATT_ERR_UNLIKELY;
    }

    float accel_res = 0.0f, gyro_res = 0.0f, mag_res = 0.0f;
    nk_imu_convert_param(&accel_res, &gyro_res, &mag_res);

    // ブラウザ側が ADC→物理量の換算と wire の解釈を自己完結でできるように、
    // スケール係数とパケット諸元を JSON で持たせる。
    // DLS-234: LittleFS を無くしたので、容量は常に 0。キー fs_total / fs_used は wire のまま残す（webui/record.html は fs_total が 0 のとき
    // ストレージ容量の欄を出さない）。
    const size_t fs_total = 0, fs_used = 0;

    // "fw" は record.html が使う固定の 0.1.0 のまま残し、ビルドごとの版は "app" に入れる（index.html が接続時に出す）。
    char app_ver[sizeof(esp_app_desc_t::version)];
    app_version_json_safe(app_ver, sizeof(app_ver));

    // 最悪の長さ: 固定部 209 B + app 40 B（`,"app":""` の 9 B + 31 字）+ 数値（unsigned は 10 桁、%.9g の float は 15 字が上限）
    // で 339 B。実際は 300 B ほど。ATT の属性は 512 B までなので、余裕を持たせて 448 B にする。
    char json[448];
    const int len = snprintf(json, sizeof(json),
        "{\"wire\":%d,\"fw\":\"0.1.0\",\"app\":\"%s\",\"imu\":\"BMI270+BMM150\","
        "\"odr_hz\":%u,\"mag_odr_hz\":30,\"sample_bytes\":%d,\"hdr_bytes\":%d,"
        "\"n_max\":%u,\"axes\":\"sensor-native\",\"calibrated\":false,"
        "\"accel_res\":%.9g,\"gyro_res\":%.9g,\"mag_res\":%.9g,"
        "\"fs_total\":%u,\"fs_used\":%u}",
        NK_WIRE_VERSION, app_ver, (unsigned)nk_imu_get_odr(),
        NK_SAMPLE_BYTES, NK_PKT_HEADER_BYTES,
        (unsigned)nk_ble_max_samples_per_pkt(),
        accel_res, gyro_res, mag_res,
        (unsigned)fs_total, (unsigned)fs_used);

    if (len <= 0 || (size_t)len >= sizeof(json)) {
        return BLE_ATT_ERR_UNLIKELY;
    }
    return os_mbuf_append(ctxt->om, json, (uint16_t)len) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

// DLS-222: 天気の返事（最長 381 B）は声の合成にも画面（0x89）にもそのまま届く。画面へ知らせる文の上限は、声の合成へ渡せる文の上限と同じ。
static_assert(NK_SPEECH_TEXT_MAX_BYTES == NK_VOICE_PLAYER_TEXT_MAX_BYTES, "the speech notification and the voice player take the same text");

static void notify_status(const uint8_t *data, size_t len);
static bool notify_status_retry(const uint8_t *data, size_t len);

static void reply_result(uint8_t op, uint8_t group, uint8_t index, nk_reply::Result result)
{
    const uint8_t frame[] = {NK_STATUS_REPLY_RESULT, op, group, index, result};
    notify_status(frame, sizeof(frame));
}

void nk_ble_notify_reply_editor()
{
    if (!nk_reply::ready()) return;
    reply_result(NK_CTRL_REPLY_READ, 0xff, 0xff, nk_reply::Ok);
    reply_result(NK_CTRL_STORY_BODY_READ, 0xff, 0xff, nk_reply::Ok);
}

static void reply_control(uint16_t conn, const uint8_t *payload, size_t len)
{
    using namespace nk_reply;
    const uint8_t op = payload[0], group = len >= 2 ? payload[1] : 0xff, index = len >= 3 ? payload[2] : 0xff;
    const auto category = static_cast<ReplyGroup>(group);
    const auto set = nk_voice_config_reply_set();
    Transfer *stage = transfer();
    const auto result = [&](Result reason) { reply_result(op, group, index, reason); };
    if (!stage) { result(Storage); return; }
    const bool wide = op == NK_CTRL_STORY_BODY_READ || op == NK_CTRL_STORY_BODY_WRITE;
    if (op != NK_CTRL_REPLY_RESET && wide != (category == ReplyGroup::StoryBody)) {
        stage->clear();
        result(Address);
        return;
    }
    if (op == NK_CTRL_REPLY_READ || op == NK_CTRL_STORY_BODY_READ) {
        stage->clear();
        if (len != 3) { result(Sequence); return; }
        uint8_t flags;
        const char *text = read(set, category, index, flags);
        if (!text) { result(Address); return; }
        const size_t total = strlen(text);
        const unsigned mtu = ble_att_mtu(conn);
        const unsigned header = wide ? 8 : 6;
        if (mtu <= 3 + header) { result(Sequence); return; }
        auto &frame = stage->read_frame;
        frame[0] = wide ? NK_STATUS_STORY_BODY_LINE : NK_STATUS_REPLY_LINE;
        frame[1] = group;
        frame[2] = index;
        frame[3] = flags;
        frame[4] = static_cast<uint8_t>(total);
        for (size_t offset = 0; offset < total;) {
            const size_t chunk = std::min<size_t>(total - offset, mtu - 3 - header);
            if (wide) {
                frame[5] = total >> 8;
                frame[6] = static_cast<uint8_t>(offset);
                frame[7] = offset >> 8;
            } else {
                frame[5] = static_cast<uint8_t>(offset);
            }
            memcpy(frame + header, text + offset, chunk);
            if (!notify_status_retry(frame, header + chunk)) { result(Busy); return; }
            offset += chunk;
        }
        return;
    }
    if (op == NK_CTRL_REPLY_RESET) {
        stage->clear();
        if (len != 1) { result(Sequence); return; }
        result(nk_model_writer_busy() ? Busy : reset(set));
        return;
    }

    const size_t header = wide ? 7 : 5;
    if (len < header || index >= count(category)) {
        stage->clear();
        result(len < header ? Sequence : Address);
        return;
    }
    bool complete;
    const unsigned total = wide ? payload[3] | (payload[4] << 8) : payload[3];
    const unsigned offset = wide ? payload[5] | (payload[6] << 8) : payload[4];
    const Result appended = stage->append(group, index, total, offset, payload + header, len - header, complete);
    if (appended != Ok) result(appended);
    else if (complete) result(nk_model_writer_busy() ? Busy : save(set, category, index, stage->text, total));
}

static int ctrl_access(uint16_t conn_handle, uint16_t attr_handle,
                       struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)attr_handle; (void)arg;
    s_conn_handle = conn_handle;
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) {
        return BLE_ATT_ERR_UNLIKELY;
    }

    // 受け口は 160 B まで読む。歌の 1 行（[0x2D] + 150 B = 151 B）だけが 128 B を超えて通り、ほかの命令は今までどおり 128 B までで拒否する。
    uint8_t payload[160] = {0};
    uint16_t len = 0;
    if (ble_hs_mbuf_to_flat(ctxt->om, payload, sizeof(payload), &len) != 0 || len < 1) {
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }
    if (len > 128 && payload[0] != NK_CTRL_SONG_ADD) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;

    if (nk_model_writer_busy() && (payload[0] == NK_CTRL_BEEP || payload[0] == NK_CTRL_VOICE_SAY ||
        payload[0] == NK_CTRL_VOICE_TEST_QUANT || payload[0] == NK_CTRL_VOICE_SAY_WAV ||
        payload[0] == NK_CTRL_LISTEN_DIAGNOSTIC || payload[0] == NK_CTRL_STORY_SAY)) return BLE_ATT_ERR_UNLIKELY;

    switch (payload[0]) {
        case NK_CTRL_START:
            nk_imu_set_streaming(true);
            ESP_LOGI(kTag, "CTRL start");
            nk_ble_notify_status_state();
            return 0;

        case NK_CTRL_STOP:
            nk_imu_set_streaming(false);
            ESP_LOGI(kTag, "CTRL stop");
            nk_ble_notify_status_state();
            return 0;

        case NK_CTRL_SET_ODR: {
            if (len < 3) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            const uint16_t hz = (uint16_t)(payload[1] | (payload[2] << 8));
            if (!nk_imu_set_odr(hz)) {
                ESP_LOGW(kTag, "CTRL set_odr rejected: %u", (unsigned)hz);
                return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            }
            nk_ble_notify_status_state();
            return 0;
        }

        case NK_CTRL_MARKER: {
            if (len < 5) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            const uint32_t id = (uint32_t)payload[1] | ((uint32_t)payload[2] << 8)
                              | ((uint32_t)payload[3] << 16) | ((uint32_t)payload[4] << 24);
            // マーカーを打った瞬間の seq / デバイス時刻を返す。ブラウザ時刻と
            // デバイス時刻の対応が取れ、ラベル窓を seq 基準で正確に切り出せる。
            nk_ble_notify_status_marker(id, nk_imu_seq(), (uint32_t)esp_timer_get_time());
            return 0;
        }

        case NK_CTRL_BEEP: {
            if (len < 5) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            const uint16_t freq1 = (uint16_t)(payload[1] | (payload[2] << 8));
            const uint16_t ms1   = (uint16_t)(payload[3] | (payload[4] << 8));
            // 第 2 音は省略可。9 バイト来ていれば 2 音の誘導音として鳴らす。
            uint16_t freq2 = 0, ms2 = 0;
            if (len >= 9) {
                freq2 = (uint16_t)(payload[5] | (payload[6] << 8));
                ms2   = (uint16_t)(payload[7] | (payload[8] << 8));
            }
            // 鳴らす直前の seq / デバイス時刻を控えてから鳴らす。スピーカーは
            // おもちゃ内で IMU と同じ筐体に載るため、ビープの振動が加速度に乗る。
            // P3 でその区間を識別できるように位置を残す (DLS-008)。
            const uint32_t seq = nk_imu_seq();
            const uint32_t t_us = (uint32_t)esp_timer_get_time();
            if (!nk_audio_beep(freq1, ms1, freq2, ms2)) {
                ESP_LOGW(kTag, "CTRL beep ignored (speaker not ready)");
                return 0;
            }
            nk_ble_notify_status_beep(seq, t_us, freq1, (uint16_t)(ms1 + ms2));
            return 0;
        }

        case NK_CTRL_VOICE_CFG_SET: {
            // payload: [0x10][action_key\0][text\0]
            if (len < 3) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            const char *key = (const char *)&payload[1];
            size_t key_len = strnlen(key, len - 1);
            if (1 + key_len + 1 >= len) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            const char *text = (const char *)&payload[1 + key_len + 1];
            ESP_LOGI(kTag, "CTRL set voice cfg: '%s' -> '%s'", key, text);
            nk_voice_config_set_text_by_key(key, text);
            return 0;
        }

        case NK_CTRL_VOICE_CFG_SAVE: {
            ESP_LOGI(kTag, "CTRL save voice cfg to NVS");
            const esp_err_t save_err = nk_voice_config_save();
            nk_ble_notify_voice_volume(nk_voice_config_get_volume());
            nk_ble_notify_voice_dsp();
            nk_ble_notify_voice_rate();
            nk_ble_notify_all_voice_configs();
            // The legacy page ignores this newer status packet; the simple
            // page uses it when persisting the volume through the existing
            // configuration save command.
            nk_ble_notify_name_result(NK_NAME_OP_CONFIG_SAVE, save_err);
            return 0;
        }

        case NK_CTRL_VOICE_CFG_LOAD: {
            ESP_LOGI(kTag, "CTRL load voice cfg from NVS");
            nk_voice_config_load();
            uint8_t vol = nk_voice_config_get_volume();
            voice_player_set_volume(vol);
            nk_ble_notify_voice_volume(vol);
            voice_player_apply_dsp_config();
            nk_ble_notify_voice_dsp();
            voice_player_apply_rate_config();
            nk_ble_notify_voice_rate();
            nk_ble_notify_replies();
            nk_ble_notify_all_voice_configs();
            return 0;
        }

        case NK_CTRL_VOICE_SAY: {
            if (len < 2) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            char text[128] = {0};
            size_t tlen = len - 1;
            if (tlen >= sizeof(text)) tlen = sizeof(text) - 1;
            memcpy(text, &payload[1], tlen);
            text[tlen] = 0;
            ESP_LOGI(kTag, "CTRL test say: %s", text);
            voice_player_say(text);
            return 0;
        }

        case NK_CTRL_STORY_SAY: {
            // DLS-336: [0x37][index]。「おはなし」と同じ文を、本体の声の言語で話す（設定の画面の「物語を試しに話す」）
            if (len != 2 || payload[1] >= kListenStoryCount) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            // DLS-338: 「お話を始めるね」→ 間 → 題名 → 本文（聞き取りの「おはなし」と同じ流れ）。発話中などで受け付けなければ拒否する
            const nk_say_result_t result = voice_player_tell_story(payload[1]);
            ESP_LOGI(kTag, "CTRL story say: %u（%s）", (unsigned)payload[1], voice_player_say_result_text(result));
            return result == NK_SAY_OK ? 0 : BLE_ATT_ERR_UNLIKELY;
        }

        case NK_CTRL_VOICE_SET_VOL: {
            if (len < 2) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            uint8_t vol = payload[1];
            ESP_LOGI(kTag, "CTRL set voice vol: %u", (unsigned)vol);
            voice_player_set_volume(vol);
            nk_voice_config_set_volume(vol);
            nk_ble_notify_voice_volume(vol);
            return 0;
        }

        case NK_CTRL_VOICE_RATE: {
            // DLS-223: [0x28][rate_x100:u8 70..150、5 の倍数]。範囲外・刻み外・長さ違いは拒否して変えない。
            if (len != 2 || !nk_voice_config_set_rate_x100(payload[1])) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            ESP_LOGI(kTag, "CTRL set voice rate: %u (x100)", (unsigned)payload[1]);
            voice_player_apply_rate_config();
            nk_ble_notify_voice_rate();
            return 0;
        }

        case NK_CTRL_REPLIES: {
            if (len != 2 || payload[1] > 2) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            const esp_err_t err = nk_voice_config_save_reply_setting(payload[1]);
            nk_ble_notify_replies();
            return err == ESP_OK ? 0 : BLE_ATT_ERR_UNLIKELY;
        }

        case NK_CTRL_REPLY_READ:
        case NK_CTRL_REPLY_WRITE:
        case NK_CTRL_REPLY_RESET:
        case NK_CTRL_STORY_BODY_READ:
        case NK_CTRL_STORY_BODY_WRITE:
            reply_control(conn_handle, payload, len);
            return 0;

        case NK_CTRL_VOICE_DSP: {
            // DLS-221: [0x27][limiter:u8 0/1][eq:u8 0/1][eq_cut_db:u8 0..10]。範囲外・長さ違いは拒否して変えない。
            if (len != 4 || !nk_voice_config_set_dsp(payload[1], payload[2], payload[3])) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            ESP_LOGI(kTag, "CTRL set voice dsp: limiter=%u eq=%u cut=%u dB", (unsigned)payload[1], (unsigned)payload[2], (unsigned)payload[3]);
            voice_player_apply_dsp_config();
            nk_ble_notify_voice_dsp();
            return 0;
        }

        case NK_CTRL_VOICE_TEST_QUANT: {
            if (len < 2) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            uint8_t mode = payload[1];
            char text[128] = {0};
            if (len > 2) {
                size_t tlen = len - 2;
                if (tlen >= sizeof(text)) tlen = sizeof(text) - 1;
                memcpy(text, &payload[2], tlen);
                text[tlen] = 0;
            }
            ESP_LOGI(kTag, "CTRL test quant: mode=%u text='%s'", (unsigned)mode, text);
            voice_player_play_test_quant(mode, text[0] != '\0' ? text : nullptr);
            return 0;
        }

        case NK_CTRL_VOICE_SAY_WAV: {
            if (len < 2) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            char text[128] = {0};
            size_t tlen = len - 1;
            if (tlen >= sizeof(text)) tlen = sizeof(text) - 1;
            memcpy(text, &payload[1], tlen);
            text[tlen] = 0;
            ESP_LOGI(kTag, "CTRL test say wav only: %s", text);
            voice_player_say_wav_only(text);
            return 0;
        }

        case NK_CTRL_NAME_SET: {
            // payload: [0x17][utf8_name\0]. This changes RAM only; NAME_SAVE
            // is the explicit NVS operation used by the simple settings page.
            if (len < 2) {
                nk_ble_notify_name_result(NK_NAME_OP_SET, ESP_ERR_INVALID_ARG);
                return 0;
            }
            const char *name = reinterpret_cast<const char *>(&payload[1]);
            const size_t name_len = strnlen(name, len - 1);
            esp_err_t err = (1 + name_len + 1 == len)
                ? nk_voice_config_set_name(name) : ESP_ERR_INVALID_ARG;
            if (err == ESP_OK) nk_ble_notify_name();
            nk_ble_notify_name_result(NK_NAME_OP_SET, err);
            return 0;
        }

        case NK_CTRL_NAME_SAVE: {
            // Accept an optional name so the UI can perform set+save as one
            // user action. An empty payload saves the current RAM name.
            esp_err_t err = ESP_OK;
            if (len > 1) {
                const char *name = reinterpret_cast<const char *>(&payload[1]);
                const size_t name_len = strnlen(name, len - 1);
                if (1 + name_len + 1 != len) {
                    err = ESP_ERR_INVALID_ARG;
                } else {
                    err = nk_voice_config_set_name(name);
                }
            }
            if (err == ESP_OK) {
                err = nk_voice_config_save_name();
            }
            // Always report the current RAM value as well as the result. On a
            // storage failure this lets the page keep the unsaved preview
            // distinct while offering a retry with the same name.
            nk_ble_notify_name();
            nk_ble_notify_name_result(NK_NAME_OP_SAVE, err);
            return 0;
        }

        case NK_CTRL_NAME_LOAD: {
            ESP_LOGI(kTag, "CTRL load name/config from NVS");
            const esp_err_t err = nk_voice_config_load();
            voice_player_set_volume(nk_voice_config_get_volume());
            voice_player_apply_dsp_config();
            voice_player_apply_rate_config();
            nk_ble_notify_name();
            nk_ble_notify_voice_volume(nk_voice_config_get_volume());
            nk_ble_notify_voice_dsp();
            nk_ble_notify_voice_rate();
            nk_ble_notify_replies();
            nk_ble_notify_name_result(NK_NAME_OP_LOAD, err);
            return 0;
        }

        case NK_CTRL_SWAP_NOD_TILT: {
            if (len != 2 || payload[1] > 1) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            const bool enabled = payload[1] != 0;
            nk_imu_set_swap_nod_tilt(enabled);
            nk_voice_config_set_swap_nod_tilt(enabled);
            const esp_err_t err = nk_voice_config_save();
            if (err != ESP_OK) {
                ESP_LOGW(kTag, "CTRL swap nod/tilt save failed: %s", esp_err_to_name(err));
            }
            nk_ble_notify_swap_nod_tilt();
            ESP_LOGI(kTag, "CTRL swap nod/tilt: %s", enabled ? "on" : "off");
            return 0;
        }

        case NK_CTRL_SERVO: {
            // DLS-250: [0x29][enabled:u8 0/1]。長さ違い・0/1 以外・排他違反（ir_pin=1 のとき有効にする）は拒否して何も変えない。
            // 通ったらハードに反映して NVS へ保存し、STATUS 0xA0 で今の値を返す（拒否した排他違反でも今の値を返す）。
            if (len != 2 || !nk_voice_config_change_servo_enabled(payload[1])) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            ESP_LOGI(kTag, "CTRL servo: %s", payload[1] != 0 ? "on" : "off");
            return 0;
        }

        case NK_CTRL_SERVO_ANGLE: {
            // DLS-253: [0x2A][deg:u8 20..65]。長さ違い・可動域の外・サーボが付いていない（無効・付け損ね）は拒否して何も出さない。
            // 通ったらその角度へ寄せ始める（動かすのはサーボのタスク。瞬きの寄せと同じ 2°/25 ms で、着いたらその場で止まる）。保存せず、STATUS も出さない。
            if (len != 2 || !nk_servo_goto(payload[1])) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            ESP_LOGI(kTag, "CTRL servo angle: %u", (unsigned)payload[1]);
            return 0;
        }

        case NK_CTRL_SERVO_BLINK: {
            // DLS-254: [0x2B][enabled:u8 0/1]。長さ違い・0/1 以外は拒否。通ったら動きの状態へ即時に合わせて NVS へ保存し、STATUS 0xA1 で今の値を返す
            // （保存に失敗したら元に戻して拒否し、元の値を返す）。サーボの有効・無効や外付け IR とは独立（排他は無い）。
            if (len != 2 || !nk_voice_config_change_servo_blink(payload[1])) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            ESP_LOGI(kTag, "CTRL servo blink: %s", payload[1] != 0 ? "on" : "off");
            return 0;
        }

#if CONFIG_NK_BOARD_STACKCHAN
        case NK_CTRL_SUBTITLE: {
            // DLS-284（nonkiai-stackchan-dev DLS-095）: [0x35][speech:u8 0/1][song:u8 0/1]。長さ違い・0/1 以外・字を出せない（font 区画を貼れていない）は拒否して何も変えない。
            // 通ったら即時に効かせて NVS へ保存し、STATUS 0xA4 で今の値を返す（保存に失敗したら元に戻して拒否し、元の値を返す）。StackChan のビルドだけ。
            if (len != 3 || !nk_subtitle_available() || !nk_voice_config_change_subtitle(payload[1], payload[2]))
                return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            ESP_LOGI(kTag, "CTRL subtitle: speech=%u song=%u", (unsigned)payload[1], (unsigned)payload[2]);
            return 0;
        }

        case NK_CTRL_MIC_GAIN: {
            // DLS-331: [0x36][level:u8 0..6]。長さ違い・範囲外は拒否して何も変えない。通ったら NVS へ保存し、STATUS 0xA7 で今の値を返す
            // （保存に失敗したら元に戻して拒否し、元の値を返す）。次にマイクを開くときから効く。StackChan のビルドだけ。
            if (len != 2 || !nk_voice_config_change_mic_gain(payload[1])) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            ESP_LOGI(kTag, "CTRL mic gain: level=%u", (unsigned)payload[1]);
            return 0;
        }

#endif
        case NK_CTRL_TALK_TONE:
            if (len != 2 || !nk_voice_config_change_talk_tone(static_cast<int8_t>(payload[1])))
                return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            return 0;
        case NK_CTRL_IR_PIN: {
            if (len != 2 || !nk_voice_config_change_ir_pin(payload[1])) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            return 0;
        }

        case NK_CTRL_LISTEN_MODE: {
            if (len != 2 || !nk_voice_config_change_listen_mode(payload[1])) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            return 0;
        }

        case NK_CTRL_TIME_SYNC: {
            if (len != 11) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            uint64_t raw_unix_ms = 0;
            for (int i = 0; i < 8; ++i) {
                raw_unix_ms |= static_cast<uint64_t>(payload[1 + i]) << (8 * i);
            }
            const int16_t offset_minutes = static_cast<int16_t>(
                static_cast<uint16_t>(payload[9]) |
                (static_cast<uint16_t>(payload[10]) << 8));
            const esp_err_t err = nk_clock_sync(static_cast<int64_t>(raw_unix_ms), offset_minutes)
                ? ESP_OK : ESP_ERR_INVALID_ARG;
            nk_ble_notify_time_result(err);
            ESP_LOGI(kTag, "CTRL time sync: %s", esp_err_to_name(err));
            return 0;
        }

        case NK_CTRL_WEATHER_SET: {
            // DLS-222: [0x1C] + 2 日（今日・明日）× [year:u16 LE][month][day][code][tmax:i8][tmin:i8] + [place_len:u8][place]。
            // 長さは 16 + place_len（place_len は 1..NK_WEATHER_PLACE_MAX_BYTES）で、それ以外（旧 11 B の形も）は拒否する。
            nk_weather_forecast_t forecast = {};
            if (!nk_weather_decode_set(&payload[1], len - 1, &forecast)) {
                nk_ble_notify_weather_result(ESP_ERR_INVALID_ARG, nullptr);
                return 0;
            }
            const esp_err_t err = nk_weather_set_forecast(&forecast) ? ESP_OK : ESP_ERR_INVALID_ARG;
            nk_ble_notify_weather_result(err, &forecast);
            ESP_LOGI(kTag, "CTRL weather set %04u-%02u-%02u code=%u %d/%d / %04u-%02u-%02u code=%u %d/%d place=%s: %s",
                     forecast.today.year, forecast.today.month, forecast.today.day, forecast.today.code,
                     forecast.today.tmax, forecast.today.tmin,
                     forecast.tomorrow.year, forecast.tomorrow.month, forecast.tomorrow.day,
                     forecast.tomorrow.code, forecast.tomorrow.tmax, forecast.tomorrow.tmin,
                     err == ESP_OK ? forecast.place : "(rejected)", esp_err_to_name(err));
            return 0;
        }

#ifdef NONKI_LISTEN_DIAGNOSTICS
        case NK_CTRL_LISTEN_DIAGNOSTIC:
            if (len != 2 || payload[1] > 1) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            return nk_imu_request_listen(payload[1] != 0) ? 0 : BLE_ATT_ERR_UNLIKELY;
#endif

        case NK_CTRL_WEATHER_GET:
            if (len != 1) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            nk_ble_notify_weather_state();
            return 0;

        case NK_CTRL_IR_TEST: {
            if (len != 6) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            uint32_t request = 0;
            memcpy(&request, payload + 2, sizeof(request));
            const uint32_t generation = s_connection_generation.load();
            const esp_err_t err = nk_ir_request(payload[1], request, generation);
            if (err != ESP_OK) nk_ble_notify_ir_result(payload[1], request, err, generation);
            return 0;
        }

        case NK_CTRL_IR_HOLD: {
            if (len != 10) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            const uint16_t interval_ms = static_cast<uint16_t>(payload[4]) |
                (static_cast<uint16_t>(payload[5]) << 8);
            const uint32_t request = static_cast<uint32_t>(payload[6]) |
                (static_cast<uint32_t>(payload[7]) << 8) |
                (static_cast<uint32_t>(payload[8]) << 16) |
                (static_cast<uint32_t>(payload[9]) << 24);
            const uint32_t generation = s_connection_generation.load();
            const esp_err_t err = nk_ir_request_hold(payload[1], payload[2], payload[3],
                                                      interval_ms, request, generation);
            if (err != ESP_OK) nk_ble_notify_ir_result(payload[1], request, err, generation);
            return 0;
        }

        case NK_CTRL_VOICE_F0K: {
            // 声の高さの倍率 k。NVS（フラッシュ）を書くので、モデル書き込み中と発話中は受け付けない。
            if (len != 1 && len != 5) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            if (nk_model_writer_busy() || voice_player_is_playing()) return BLE_ATT_ERR_UNLIKELY;
            esp_err_t err;
            if (len == 1) {
                err = nk_tts_reset_k();
            } else {
                float k32;
                memcpy(&k32, payload + 1, sizeof(k32));
                err = nk_tts_set_k(static_cast<double>(k32));
            }
            ESP_LOGI(kTag, "CTRL voice k: %s", esp_err_to_name(err));
            return err == ESP_OK ? 0 : BLE_ATT_ERR_UNLIKELY;
        }

        // DLS-258: 歌（設定の画面の「歌」）。長さ違い・範囲外の番号は拒否して何も変えず、形が合うものは結果を STATUS [0xA2] で返す
        // （成功も失敗も。reason は NK_SONG_*。BUSY は歌っている間・NVS を書けない間など）。
        case NK_CTRL_SONG_CLEAR: {
            if (len != 1) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            nk_song_result_t result;
            nk_song_clear(&result);
            nk_ble_notify_song_result(NK_SONG_OP_CLEAR, result.reason, result.line, result.bytes, result.message);
            return 0;
        }

        case NK_CTRL_SONG_ADD: {
            // [0x2D][line 1..150 B]。行の中身（NUL・改行・上限）は nk_song_add が見る。
            if (len < 2 || len - 1 > NK_SONG_LINE_MAX) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            nk_song_result_t result;
            nk_song_add(&payload[1], len - 1, &result);
            nk_ble_notify_song_result(NK_SONG_OP_ADD, result.reason, result.line, result.bytes, result.message);
            return 0;
        }

        case NK_CTRL_SONG_TRY: {
            if (len != 1) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            nk_song_result_t result;
            nk_song_try(&result);
            nk_ble_notify_song_result(NK_SONG_OP_TRY, result.reason, result.line, result.bytes, result.message);
            return 0;
        }

        case NK_CTRL_SONG_STOP: {
            if (len != 1) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            nk_song_result_t result;
            nk_song_stop(&result);
            nk_ble_notify_song_result(NK_SONG_OP_STOP, result.reason, result.line, result.bytes, result.message);
            return 0;
        }

        case NK_CTRL_SONG_SAVE: {
            if (len != 1) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            nk_song_result_t result;
            nk_song_save(&result);
            nk_ble_notify_song_result(NK_SONG_OP_SAVE, result.reason, result.line, result.bytes, result.message);
            if (result.reason == NK_SONG_OK) nk_ble_notify_song_list();      // 保存で一覧が変わる
            return 0;
        }

        case NK_CTRL_SONG_LIST:
            if (len != 1) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            nk_ble_notify_song_list();
            return 0;

        case NK_CTRL_SONG_DELETE: {
            // [0x32][id 0..5]。範囲外の番号は拒否（空の番号・消してある本体の曲は受け付けて reason = NO_SUCH。歌える最後の 1 曲は reason = LAST_SONG）。
            // 本体の曲（id 0..2）は「歌わない」印を保存し、足した曲（id 3..5）は NVS から消す。
            if (len != 2 || payload[1] >= NK_SONG_ID_COUNT) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            nk_song_result_t result;
            nk_song_delete(payload[1], &result);
            nk_ble_notify_song_result(NK_SONG_OP_DELETE, result.reason, result.line, result.bytes, result.message);
            if (result.reason == NK_SONG_OK) nk_ble_notify_song_list();      // 消して一覧が変わる
            return 0;
        }

        case NK_CTRL_SONG_PLAY: {
            // [0x33][id 0..5]。一覧の曲を選んで歌う（ためた曲は変えない）。範囲外の番号は拒否（空の番号・消してある本体の曲は reason = NO_SUCH）。
            if (len != 2 || payload[1] >= NK_SONG_ID_COUNT) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            nk_song_result_t result;
            nk_song_play(payload[1], &result);
            nk_ble_notify_song_result(NK_SONG_OP_PLAY, result.reason, result.line, result.bytes, result.message);      // 一覧は変わらないので通知しない
            return 0;
        }

        case NK_CTRL_SONG_RESTORE: {
            // [0x34][id 0..5]。消してある本体の曲の印を外す。範囲外の番号は拒否（印の無い曲・足した曲は reason = NO_SUCH）。
            if (len != 2 || payload[1] >= NK_SONG_ID_COUNT) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            nk_song_result_t result;
            nk_song_restore(payload[1], &result);
            nk_ble_notify_song_result(NK_SONG_OP_RESTORE, result.reason, result.line, result.bytes, result.message);
            if (result.reason == NK_SONG_OK) nk_ble_notify_song_list();      // 戻して一覧が変わる
            return 0;
        }

        default:
            return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }
}

static int notify_only_access(uint16_t conn_handle, uint16_t attr_handle,
                              struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle; (void)attr_handle; (void)ctxt; (void)arg;
    return BLE_ATT_ERR_READ_NOT_PERMITTED;
}

// C++ の指示付き初期化は宣言順を守る必要がある
// (ble_gatt_chr_def: uuid, access_cb, arg, descriptors, flags, min_key_size, val_handle, cpfd)
static const struct ble_gatt_chr_def kChrs[] = {
    {
        .uuid = &kStreamUuid.u,
        .access_cb = notify_only_access,
        .flags = BLE_GATT_CHR_F_NOTIFY,
        .val_handle = &s_stream_handle,
    },
    {
        .uuid = &kCtrlUuid.u,
        .access_cb = ctrl_access,
        .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
    },
    {
        .uuid = &kStatusUuid.u,
        .access_cb = notify_only_access,
        .flags = BLE_GATT_CHR_F_NOTIFY,
        .val_handle = &s_status_handle,
    },
    {
        .uuid = &kInfoUuid.u,
        .access_cb = info_access,
        .flags = BLE_GATT_CHR_F_READ,
    },
    {
        .uuid = &kModelUuid.u,
        .access_cb = model_access,
        .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
    },
    {
        .uuid = &kModelStateUuid.u,
        .access_cb = model_state_access,
        .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY,
        .val_handle = &s_model_state_handle,
    },
    { 0 },
};

static const struct ble_gatt_svc_def kSvcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &kSvcUuid.u,
        .characteristics = kChrs,
    },
    { 0 },
};

// ---------------------------------------------------------------- GAP

static int gap_event(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    switch (event->type) {
        case BLE_GAP_EVENT_CONNECT:
            if (event->connect.status == 0) {
                s_conn_handle = event->connect.conn_handle;
                ESP_LOGI(kTag, "connected (handle=%d)", s_conn_handle);
            } else {
                ESP_LOGW(kTag, "connect failed status=%d", event->connect.status);
                start_advertising();
            }
            return 0;

        case BLE_GAP_EVENT_DISCONNECT:
            if (auto *upload = nk_reply::transfer()) upload->clear();
            ESP_LOGI(kTag, "disconnected reason=%d", event->disconnect.reason);
            s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
            s_connection_generation.fetch_add(1);
            nk_model_writer_disconnected(s_connection_generation.load());
            s_model_subscribed = false;
            s_stream_subscribed = false;
            s_status_subscribed = false;
            nk_imu_set_streaming(false);
            start_advertising();
            return 0;

        case BLE_GAP_EVENT_SUBSCRIBE:
            if (event->subscribe.cur_notify != 0) {
                s_conn_handle = event->subscribe.conn_handle;
            }
            if (event->subscribe.attr_handle == s_stream_handle) {
                s_stream_subscribed = event->subscribe.cur_notify != 0;
                ESP_LOGI(kTag, "stream notify %s", s_stream_subscribed ? "on" : "off");
            }
            if (event->subscribe.attr_handle == s_model_state_handle)
                s_model_subscribed = event->subscribe.cur_notify != 0;
            if (event->subscribe.attr_handle == s_status_handle)
                s_status_subscribed = event->subscribe.cur_notify != 0;
            if (event->subscribe.attr_handle == s_status_handle &&
                event->subscribe.cur_notify != 0) {
                // STATUS はイベントが発生するまで何も送らないため、接続時点で
                // sleep / 較正 / 発声中を画面が知れるよう初回スナップショットを返す。
                nk_ble_notify_board();        // DLS-280: つないだ機種。画面が項目を出し分ける材料なので、取りこぼしにくい先頭で送る
                nk_ble_notify_reply_editor();
                nk_ble_notify_lang();         // DLS-315: 声の言語（画面が既定の文の言語を決める）
                nk_ble_notify_status_detector_state();
                nk_ble_notify_status_posture();
                nk_ble_notify_swap_nod_tilt();
                nk_ble_notify_listen_mode();
                nk_ble_notify_ir_pin();
                nk_ble_notify_servo();        // DLS-250: サーボの有効・無効（0x9D の ir_pin と同じ場所）
                nk_ble_notify_servo_blink();  // DLS-254: 瞬きに合わせて動く設定（0xA0 の次）
#if CONFIG_NK_BOARD_STACKCHAN
                nk_ble_notify_subtitle();     // DLS-284（DLS-095）: 字幕の入切（0xA1 の次。字幕を出せないときは送らない）
                nk_ble_notify_mic_gain();     // DLS-331: マイクの感度（0xA4 の次）
#endif
                nk_ble_notify_talk_tone();
                nk_ble_notify_voice_rate();   // DLS-223: 話す速さ（70〜150）。画面がつないだ直後に読み込む
                nk_ble_notify_replies();
            }
            return 0;

        case BLE_GAP_EVENT_MTU:
            ESP_LOGI(kTag, "MTU=%d -> %u samples/pkt",
                     event->mtu.value, (unsigned)nk_ble_max_samples_per_pkt());
            return 0;

        case BLE_GAP_EVENT_ADV_COMPLETE:
            start_advertising();
            return 0;

        default:
            return 0;
    }
}

static void start_advertising(void)
{
    // adv には 128bit サービス UUID を載せる (ブラウザの
    // requestDevice({filters:[{services:[...]}]}) がこれを見る)。
    // 31 byte に名前が同居できないので、名前は scan response に回す。
    struct ble_hs_adv_fields adv = {};
    adv.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    adv.uuids128 = (ble_uuid128_t *)&kSvcUuid;
    adv.num_uuids128 = 1;
    adv.uuids128_is_complete = 1;

    int rc = ble_gap_adv_set_fields(&adv);
    if (rc != 0) {
        ESP_LOGE(kTag, "adv_set_fields rc=%d", rc);
        return;
    }

    struct ble_hs_adv_fields rsp = {};
    rsp.name = (const uint8_t *)kDeviceName;
    rsp.name_len = (uint8_t)strlen(kDeviceName);
    rsp.name_is_complete = 1;
    rc = ble_gap_adv_rsp_set_fields(&rsp);
    if (rc != 0) {
        ESP_LOGE(kTag, "adv_rsp_set_fields rc=%d", rc);
        return;
    }

    struct ble_gap_adv_params params = {};
    params.conn_mode = BLE_GAP_CONN_MODE_UND;
    params.disc_mode = BLE_GAP_DISC_MODE_GEN;

    rc = ble_gap_adv_start(s_own_addr_type, NULL, BLE_HS_FOREVER, &params, gap_event, NULL);
    if (rc != 0) {
        ESP_LOGE(kTag, "adv_start rc=%d", rc);
        return;
    }
    ESP_LOGI(kTag, "advertising as %s", kDeviceName);
}

static void on_sync(void)
{
    int rc = ble_hs_util_ensure_addr(0);
    if (rc != 0) {
        ESP_LOGE(kTag, "ensure_addr rc=%d", rc);
        return;
    }
    rc = ble_hs_id_infer_auto(0, &s_own_addr_type);
    if (rc != 0) {
        ESP_LOGE(kTag, "infer_auto rc=%d", rc);
        return;
    }
    start_advertising();
}

static void on_reset(int reason)
{
    ESP_LOGW(kTag, "nimble reset reason=%d", reason);
}

static void host_task(void *param)
{
    (void)param;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

// ---------------------------------------------------------------- API

esp_err_t nk_ble_init(void)
{
    esp_err_t err = nimble_port_init();
    if (err != ESP_OK) {
        ESP_LOGE(kTag, "nimble_port_init failed: %s", esp_err_to_name(err));
        return err;
    }

    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.reset_cb = on_reset;

    ble_svc_gap_init();
    ble_svc_gatt_init();

    int rc = ble_gatts_count_cfg(kSvcs);
    if (rc != 0) {
        ESP_LOGE(kTag, "gatts_count_cfg rc=%d", rc);
        return ESP_FAIL;
    }
    rc = ble_gatts_add_svcs(kSvcs);
    if (rc != 0) {
        ESP_LOGE(kTag, "gatts_add_svcs rc=%d", rc);
        return ESP_FAIL;
    }
    rc = ble_svc_gap_device_name_set(kDeviceName);
    if (rc != 0) {
        ESP_LOGE(kTag, "device_name_set rc=%d", rc);
        return ESP_FAIL;
    }

    // BLE controller の内部 DRAM 確保を先に済ませてから常駐タスクを作る。
    const esp_err_t model_err = nk_model_writer_init();
    if (model_err != ESP_OK) ESP_LOGW(kTag, "モデル書き込みを使えません: %s", esp_err_to_name(model_err));
    nimble_port_freertos_init(host_task);
    return ESP_OK;
}

void nk_ble_notify_model_state(const uint8_t *data, size_t len, uint32_t generation)
{
    if (generation != s_connection_generation.load() || s_conn_handle == BLE_HS_CONN_HANDLE_NONE ||
        !s_model_subscribed) return;
    struct os_mbuf *om = ble_hs_mbuf_from_flat(data, len);
    if (om) ble_gatts_notify_custom(s_conn_handle, s_model_state_handle, om);
}

void nk_ble_model_transfer_mode(bool active, uint32_t generation)
{
    if (generation != s_connection_generation.load() || s_conn_handle == BLE_HS_CONN_HANDLE_NONE) return;
    // 転送中だけ短い接続間隔を要求し、終了時は元の値へ戻す。採否は PC 側が決める。
    static ble_gap_upd_params normal{};
    static uint32_t saved_generation = UINT32_MAX;
    ble_gap_upd_params params{};
    if (active) {
        ble_gap_conn_desc desc{};
        if (ble_gap_conn_find(s_conn_handle, &desc) != 0) return;
        normal.itvl_min = normal.itvl_max = desc.conn_itvl;
        normal.latency = desc.conn_latency;
        normal.supervision_timeout = desc.supervision_timeout;
        saved_generation = generation;
        params.itvl_min = 6; params.itvl_max = 12; // 7.5〜15 ms
        params.latency = 0; params.supervision_timeout = 600;
        const int data_rc = ble_gap_set_data_len(s_conn_handle, 251, 2120);
        if (data_rc) ESP_LOGI(kTag, "モデル転送のデータ長要求: 結果=%d", data_rc);
    } else {
        if (saved_generation != generation) return;
        params = normal;
    }
    const int rc = ble_gap_update_params(s_conn_handle, &params);
    if (rc) ESP_LOGI(kTag, "モデル転送の接続間隔要求: 結果=%d", rc);
}

bool nk_ble_stream_ready(void)
{
    return s_conn_handle != BLE_HS_CONN_HANDLE_NONE && s_stream_subscribed;
}

uint8_t nk_ble_max_samples_per_pkt(void)
{
    uint16_t mtu = 23;
    if (s_conn_handle != BLE_HS_CONN_HANDLE_NONE) {
        const uint16_t m = ble_att_mtu(s_conn_handle);
        if (m > mtu) mtu = m;
    }
    const int payload = (int)mtu - 3;
    int n = (payload - NK_PKT_HEADER_BYTES) / NK_SAMPLE_BYTES;
    if (n < 1) n = 1;
    if (n > NK_MAX_SAMPLES_PER_PKT) n = NK_MAX_SAMPLES_PER_PKT;
    return (uint8_t)n;
}

bool nk_ble_notify_stream(const uint8_t *data, size_t len)
{
    if (!nk_ble_stream_ready()) {
        return false;
    }
    struct os_mbuf *om = ble_hs_mbuf_from_flat(data, (uint16_t)len);
    if (om == NULL) {
        return false;  // msys 枯渇。呼び手が dropped として数える
    }
    return ble_gatts_notify_custom(s_conn_handle, s_stream_handle, om) == 0;
}

static void notify_status(const uint8_t *data, size_t len)
{
    if (s_conn_handle == BLE_HS_CONN_HANDLE_NONE || s_status_handle == 0 || !s_status_subscribed) {
        return;
    }
    struct os_mbuf *om = ble_hs_mbuf_from_flat(data, (uint16_t)len);
    if (om != NULL) {
        ble_gatts_notify_custom(s_conn_handle, s_status_handle, om);
    }
}

void nk_ble_notify_ir_result(uint8_t direction, uint32_t request, int32_t err, uint32_t generation)
{
    if (generation != s_connection_generation.load()) return;
    uint8_t buf[10] = {NK_STATUS_IR_RESULT, direction};
    memcpy(buf + 2, &request, sizeof(request));
    memcpy(buf + 6, &err, sizeof(err));
    notify_status(buf, sizeof(buf));
}

void nk_ble_notify_status_beep(uint32_t seq, uint32_t t_us, uint16_t freq_hz, uint16_t ms)
{
    uint8_t buf[13];
    buf[0] = NK_STATUS_BEEP;
    memcpy(&buf[1], &seq, 4);
    memcpy(&buf[5], &t_us, 4);
    memcpy(&buf[9], &freq_hz, 2);
    memcpy(&buf[11], &ms, 2);
    notify_status(buf, sizeof(buf));
}

void nk_ble_notify_status_marker(uint32_t marker_id, uint32_t seq, uint32_t t_us)
{
    uint8_t buf[13];
    buf[0] = NK_STATUS_MARKER;
    memcpy(&buf[1], &marker_id, 4);
    memcpy(&buf[5], &seq, 4);
    memcpy(&buf[9], &t_us, 4);
    notify_status(buf, sizeof(buf));
}

void nk_ble_notify_status_state(void)
{
    const uint16_t odr = nk_imu_get_odr();
    const uint32_t dropped = nk_imu_dropped();
    uint8_t buf[8];
    buf[0] = NK_STATUS_STATE;
    buf[1] = nk_imu_is_streaming() ? 1 : 0;
    memcpy(&buf[2], &odr, 2);
    memcpy(&buf[4], &dropped, 4);
    notify_status(buf, sizeof(buf));
}

void nk_ble_notify_status_motion(uint8_t event_id, uint32_t seq, uint32_t t_us)
{
    uint8_t buf[10];
    buf[0] = NK_STATUS_MOTION;
    buf[1] = event_id;
    memcpy(&buf[2], &seq, 4);
    memcpy(&buf[6], &t_us, 4);
    notify_status(buf, sizeof(buf));
}

// DLS-280: [0xA5][board:u8], 2B。購読を始めたときに 1 回だけ（機種は変わらない）。NK_BOARD_UNKNOWN（0）も送る（画面は 0 と、0xA5 が届かないことを同じに扱う）。
void nk_ble_notify_board(void)
{
    const uint8_t buf[2] = {NK_STATUS_BOARD, nk_board_kind()};
    notify_status(buf, sizeof(buf));
}

// DLS-315: [0xA6][lang:u8], 2B。TTS が使えない（言語が決まらない）ときは NK_LANG_UNKNOWN（0）
void nk_ble_notify_lang(void)
{
    const uint8_t lang = !nk_tts_is_ready() ? NK_LANG_UNKNOWN : nk_tts_lang_en() ? NK_LANG_EN : NK_LANG_JA;
    const uint8_t buf[2] = {NK_STATUS_LANG, lang};
    notify_status(buf, sizeof(buf));
}

void nk_ble_notify_status_detector_state(void)
{
    uint8_t buf[9];
    const uint32_t seq = nk_imu_seq();
    buf[0] = NK_STATUS_DETECTOR_STATE;
    buf[1] = nk_imu_motion_state();
    buf[2] = nk_imu_is_sleeping() ? 1 : 0;
    buf[3] = nk_imu_is_suspended() ? 1 : 0;
    buf[4] = voice_player_is_playing() ? 1 : 0;
    memcpy(&buf[5], &seq, sizeof(seq));
    notify_status(buf, sizeof(buf));
}

void nk_ble_notify_status_posture(void)
{
    uint8_t buf[8];
    const uint16_t angle_cdeg = nk_imu_posture_angle_cdeg();
    const uint32_t seq = nk_imu_seq();
    buf[0] = NK_STATUS_POSTURE;
    buf[1] = nk_imu_posture_state();
    memcpy(&buf[2], &angle_cdeg, sizeof(angle_cdeg));
    memcpy(&buf[4], &seq, sizeof(seq));
    notify_status(buf, sizeof(buf));
}

void nk_ble_notify_swap_nod_tilt(void)
{
    const uint8_t buf[2] = {
        NK_STATUS_SWAP_NOD_TILT,
        static_cast<uint8_t>(nk_imu_swap_nod_tilt() ? 1 : 0),
    };
    notify_status(buf, sizeof(buf));
}

void nk_ble_notify_servo(void)
{
    const uint8_t buf[2] = {NK_STATUS_SERVO, nk_voice_config_get_servo_enabled()};
    notify_status(buf, sizeof(buf));
}

void nk_ble_notify_servo_blink(void)
{
    const uint8_t buf[2] = {NK_STATUS_SERVO_BLINK, nk_voice_config_get_servo_blink()};
    notify_status(buf, sizeof(buf));
}

#if CONFIG_NK_BOARD_STACKCHAN
void nk_ble_notify_subtitle(void)
{
    if (!nk_subtitle_available()) return;   // 字幕を出せない（font 区画を貼れていない）ときは、画面が字幕の節を出さないように何も送らない
    const uint8_t buf[3] = {NK_STATUS_SUBTITLE, nk_voice_config_get_subtitle_speech(), nk_voice_config_get_subtitle_song()};
    notify_status(buf, sizeof(buf));
}

void nk_ble_notify_mic_gain(void)
{
    const uint8_t buf[2] = {NK_STATUS_MIC_GAIN, nk_voice_config_get_mic_gain()};   // DLS-331
    notify_status(buf, sizeof(buf));
}
#endif

void nk_ble_notify_talk_tone(void)
{
    const uint8_t buf[] = {NK_STATUS_TALK_TONE, uint8_t(nk_voice_config_get_talk_tone()),
                          uint8_t(nk_voice_config_talk_tone_min()), uint8_t(nk_voice_config_talk_tone_max())};
    notify_status(buf, sizeof(buf));
}

void nk_ble_notify_ir_pin(void)
{
    const uint8_t buf[2] = {NK_STATUS_IR_PIN, nk_voice_config_get_ir_pin()};
    notify_status(buf, sizeof(buf));
}

void nk_ble_notify_listen_mode(void)
{
    const uint8_t buf[2] = {
        NK_STATUS_LISTEN_MODE,
        nk_voice_config_get_listen_mode(),
    };
    notify_status(buf, sizeof(buf));
}

void nk_ble_notify_intent(uint8_t event_id, uint32_t seq, uint8_t intent, uint8_t reason,
                          uint8_t raw1, uint8_t raw2, float score1, float score2)
{
    if (reason > 3 || (reason == 0 ? intent >= NK_LISTEN_COUNT : intent != NK_LISTEN_NONE)
        || (raw1 >= NK_LISTEN_COUNT && raw1 != NK_LISTEN_NONE)
        || (raw2 >= NK_LISTEN_COUNT && raw2 != NK_LISTEN_NONE)) return;
    const auto per_mille = [](float score) -> uint16_t {
        if (!(score > 0.0f)) return 0; // Also handles NaN.
        if (score >= 1.0f) return 1000;
        return static_cast<uint16_t>(score * 1000.0f + 0.5f);
    };
    uint8_t packet[14] = {NK_STATUS_INTENT, event_id};
    for (unsigned i = 0; i < 4; ++i) packet[2 + i] = static_cast<uint8_t>(seq >> (8 * i));
    packet[6] = intent;
    packet[7] = reason;
    packet[8] = raw1;
    packet[9] = raw2;
    const uint16_t scores[] = {per_mille(score1), per_mille(score2)};
    for (unsigned i = 0; i < 2; ++i) {
        packet[10 + 2 * i] = static_cast<uint8_t>(scores[i]);
        packet[11 + 2 * i] = static_cast<uint8_t>(scores[i] >> 8);
    }
    notify_status(packet, sizeof(packet));
}

void nk_ble_notify_motion_speech(uint8_t event_id, uint32_t seq, const char *text, bool accepted)
{
    if (text == nullptr) text = "";
    const size_t len = strnlen(text, NK_SPEECH_TEXT_MAX_BYTES + 1);
    if (len > NK_SPEECH_TEXT_MAX_BYTES) return;
    const size_t total = len == 0 ? 1 : (len + NK_SPEECH_NOTIFY_CHUNK_BYTES - 1) / NK_SPEECH_NOTIFY_CHUNK_BYTES;
    for (size_t part = 0; part < total; ++part) {
        const size_t offset = part * NK_SPEECH_NOTIFY_CHUNK_BYTES;
        const size_t remaining = len - offset;
        const size_t chunk = remaining < NK_SPEECH_NOTIFY_CHUNK_BYTES ? remaining : NK_SPEECH_NOTIFY_CHUNK_BYTES;
        uint8_t packet[9 + NK_SPEECH_NOTIFY_CHUNK_BYTES];
        packet[0] = NK_STATUS_MOTION_SPEECH;
        packet[1] = event_id;
        for (unsigned i = 0; i < 4; ++i) packet[2 + i] = static_cast<uint8_t>(seq >> (8 * i));
        packet[6] = len == 0 ? 0 : (accepted ? 1 : 2);
        packet[7] = static_cast<uint8_t>(part);
        packet[8] = static_cast<uint8_t>(total);
        memcpy(packet + 9, text + offset, chunk);
        notify_status(packet, 9 + chunk);
        // Let NimBLE drain its notification queue, including on MTU=23 peers.
        // DLS-222: 12 個を超える長い文（天気、最大 35 個）は、NimBLE の msys（CONFIG_BT_NIMBLE_MSYS_1_BLOCK_COUNT = 24 ブロック）を
        // 使い切って通知を落とさないよう、間隔を広げる。
        if (part + 1 < total) vTaskDelay(pdMS_TO_TICKS(total > 12 ? 10 : 1));
    }
}

// DLS-321: 声の設定の一覧（16 件）は、BLE のホストタスクの外の短い作業タスクから、1 件ずつ notify_status_retry で送る。
// ホストタスクの中（CTRL の書き込みの処理）で続けて出すと、送り終えた通知の mbuf をホストタスクが返せず msys が尽き、
// 終わりの件（toy_left など）が黙って落ちて、画面が「設定を読み込み中…（15/16）」で止まった（日本語・英語の両方の端末で再現）。
// 送っている間にもう一度頼まれたら、送り終えた後にもう一度全部送る（画面は同じ件を重ねて受けても同じに扱う）。
static std::atomic<bool> s_cfg_list_busy{false};
static std::atomic<bool> s_cfg_list_again{false};

static void send_all_voice_configs(void)
{
    const size_t total = nk_voice_config_count();
    unsigned failed = 0;
    for (size_t i = 0; i < total; ++i) {
        const nk_action_voice_config_t *cfg = nk_voice_config_get_at(i);
        if (!cfg) continue;
        uint8_t buf[128];
        buf[0] = NK_STATUS_VOICE_CFG_ITEM;
        buf[1] = (uint8_t)i;
        buf[2] = (uint8_t)total;
        size_t klen = strlen(cfg->key_name);
        size_t tlen = strlen(cfg->text);
        if (3 + klen + 1 + tlen + 1 > sizeof(buf)) continue;
        memcpy(&buf[3], cfg->key_name, klen + 1);
        memcpy(&buf[3 + klen + 1], cfg->text, tlen + 1);
        if (!notify_status_retry(buf, 3 + klen + 1 + tlen + 1)) {
            if (s_conn_handle == BLE_HS_CONN_HANDLE_NONE || !s_status_subscribed) return;   // 切れた
            ++failed;   // 1 件送れなくても残りは送る（画面は 1 件ずつ受ける）
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    if (failed) ESP_LOGW(kTag, "声の設定の一覧: %u 件を送れなかった（全 %u 件）", failed, (unsigned)total);
}

static void voice_config_list_task(void *)
{
    for (;;) {
        s_cfg_list_again.store(false);
        send_all_voice_configs();
        if (s_cfg_list_again.load()) continue;
        s_cfg_list_busy.store(false);
        if (!s_cfg_list_again.load() || s_cfg_list_busy.exchange(true)) break;   // 手放した直後に頼まれた分も落とさない
    }
    vTaskDelete(nullptr);
}

void nk_ble_notify_all_voice_configs(void)
{
    if (s_cfg_list_busy.exchange(true)) { s_cfg_list_again.store(true); return; }
    if (xTaskCreate(voice_config_list_task, "nk_cfg_list", 4096, nullptr, 5, nullptr) != pdPASS) {
        ESP_LOGW(kTag, "声の設定の一覧の作業タスクを作れない: ホストタスクから送る");
        send_all_voice_configs();
        s_cfg_list_busy.store(false);
    }
}

// 一覧のように続けて出す通知用（notify_status は送り損ねを黙って捨てる。画面は一覧が全部そろうまで確定しないので、1 件落ちると止まる）。
// mbuf が取れない、または NimBLE が「メモリ不足」などの一時的な理由で断ったときは、5 ms 待って送り直す（待ちの合計は 100 ms まで）。
// 戻り値: true = 送れた / false = 送れなかった（接続・購読が無い、一時的でない理由で断られた、100 ms 待っても送れなかった）。
// 接続・購読が無いときと、切れて ENOTCONN になったときは notify_status と同じく黙る。ほかは WARN に rc（-1 = mbuf を確保できなかった）と msys の空きを残す。
// ble_gatts_notify_custom は om を成否にかかわらず引き取る（失敗でも NimBLE が解放する。ble_gattc.c / ble_gatt.h の「consumes the supplied mbuf regardless of the outcome」）。
// なので失敗した om は触らず、送り直しは om を取り直して行う（二重解放にもリークにもならない）。
// vTaskDelay で待つ。NimBLE のホストタスクの GATT 書き込みの処理から呼ばれる曲の一覧（nk_ble_notify_song_list）と返事の文の読み出し（reply_control）、声の設定の一覧の作業タスクが使う。
// 声の設定の一覧（nk_ble_notify_all_voice_configs）は、ホストタスクの外の作業タスクから 1 件ずつこれで送る（DLS-321。送れない件があっても残りは送る）。
// ほかの notify_status の呼び出し元（タイマー・別タスク）も変えない。
// 限界: ホストタスクの中で待つ間は、コントローラーが返す送信枠（Number of Completed Packets。NimBLE はホストタスクで処理する）も、続けて届いた書き込みも進まない。
// なので、枠を使い切って mbuf が尽きた失敗は待っても直らない（WARN に残り、続きは送らず、画面が頼み直す）。待って直るのは、ほかのタスクが握る mbuf の一時的な不足など。
static bool notify_status_retry(const uint8_t *data, size_t len)
{
    constexpr int kNoMbuf = -1;           // rc の代わりに残す印: ble_hs_mbuf_from_flat が NULL（msys 枯渇）
    constexpr unsigned kWaitMs = 5;       // 1 回の待ち
    constexpr unsigned kWaitMaxMs = 100;  // 待ちの合計の上限
    unsigned waited_ms = 0;
    int first_rc = 0;
    for (;;) {
        if (s_conn_handle == BLE_HS_CONN_HANDLE_NONE || s_status_handle == 0 || !s_status_subscribed) {
            return false;
        }
        struct os_mbuf *om = ble_hs_mbuf_from_flat(data, (uint16_t)len);
        const int rc = om != NULL ? ble_gatts_notify_custom(s_conn_handle, s_status_handle, om) : kNoMbuf;
        if (rc == 0) {
            if (waited_ms != 0) ESP_LOGI(kTag, "通知を送り直して届けた: 最初の結果=%d、待ち %u ms", first_rc, waited_ms);
            return true;
        }
        if (first_rc == 0) first_rc = rc;
        const bool temporary = rc == kNoMbuf || rc == BLE_HS_ENOMEM || rc == BLE_HS_EAGAIN || rc == BLE_HS_EBUSY || rc == BLE_HS_ENOMEM_EVT;
        if (!temporary || waited_ms >= kWaitMaxMs) {
            if (rc != BLE_HS_ENOTCONN) {
                ESP_LOGW(kTag, "通知を送れなかった: 結果=%d（-1 は mbuf を確保できなかった）、待ち %u ms、msys の空き（2 プールの合計）=%d", rc, waited_ms, os_msys_num_free());
            }
            return false;
        }
        vTaskDelay(pdMS_TO_TICKS(kWaitMs));
        waited_ms += kWaitMs;
    }
}

// DLS-258: 歌の命令の結果。[0xA2][op][ok][reason][line:u16 LE][bytes:u16 LE][message NUL 終端]（9〜104 B。形は nk::song_encode_result）。
void nk_ble_notify_song_result(uint8_t op, uint8_t reason, uint16_t line, uint16_t bytes, const char *message)
{
    uint8_t buf[9 + NK_SONG_MESSAGE_BYTES - 1];
    const size_t n = nk::song_encode_result(buf, sizeof(buf), op, reason, line, bytes, message);
    if (n != 0) notify_status(buf, n);
}

// DLS-258: 曲の一覧（本体の 3 曲と足した曲）。[0xA3][idx][total][id][flags][bytes:u16 LE][title NUL 終端] を 1 件ずつ（形は nk::song_encode_item。最長 55 B）。
// 曲の置き場が使えないときは [0xA3][0][0] を 1 件。NK_STATUS_VOICE_CFG_ITEM と同じく、件の間は 10 ms あける（NimBLE の msys を使い切らない）。
// 画面は全件そろうまで一覧を確定しないので、notify_status_retry で送る（送り損ねたら少し待って送り直す）。それでも送れなければ続きは送らない（画面が頼み直す）。
void nk_ble_notify_song_list(void)
{
    // 最大 6 件 ×（約 52 B）を、BLE のホストタスクのスタック（4 KB。最小の空きは数百 B）に置かず、静的な領域に置く。
    // 呼ぶのは GATT の書き込みの処理（ctrl_access。NimBLE のホストタスクの 1 本）だけで、同時に 2 つは走らない。
    static nk_song_info_t items[NK_SONG_ID_COUNT];
    const size_t total = nk_song_list(items, NK_SONG_ID_COUNT);
    uint8_t buf[8 + NK_SONG_TITLE_BYTES - 1];
    if (total == 0) {
        const size_t n = nk::song_encode_item(buf, sizeof(buf), 0, 0, 0, 0, 0, nullptr);
        if (n != 0) notify_status_retry(buf, n);
        return;
    }
    for (size_t i = 0; i < total; ++i) {
        const size_t n = nk::song_encode_item(buf, sizeof(buf), static_cast<uint8_t>(i), static_cast<uint8_t>(total), items[i].id, items[i].flags, items[i].bytes, items[i].title);
        if (n != 0 && !notify_status_retry(buf, n)) return;      // 送り直しても送れない（または接続・購読が無い）: 続きも送れないので、ここで止める
        if (i + 1 < total) vTaskDelay(pdMS_TO_TICKS(10));
    }
}

void nk_ble_notify_voice_volume(uint8_t volume)
{
    uint8_t buf[2];
    buf[0] = NK_STATUS_VOICE_VOL;
    buf[1] = volume;
    notify_status(buf, sizeof(buf));
}

void nk_ble_notify_voice_rate(void)
{
    const uint8_t buf[2] = {NK_STATUS_VOICE_RATE, nk_voice_config_get_rate_x100()};
    notify_status(buf, sizeof(buf));
}

void nk_ble_notify_replies(void)
{
    if (!nk_voice_config_replies_ready()) return;
    const uint8_t setting = nk_voice_config_get_reply_setting();
    const uint8_t buf[] = {NK_STATUS_REPLIES, setting,
        static_cast<uint8_t>(nk_voice_config_reply_set()), nk_voice_config_get_next_reply_set(setting)};
    notify_status(buf, sizeof(buf));
}

void nk_ble_notify_voice_dsp(void)
{
    const nk_voice_dsp_config_t dsp = nk_voice_config_get_dsp();
    const uint8_t buf[4] = {NK_STATUS_VOICE_DSP, dsp.limiter, dsp.eq, dsp.eq_cut_db};
    notify_status(buf, sizeof(buf));
}

void nk_ble_notify_name(void)
{
    const char *name = nk_voice_config_get_name();
    const size_t len = name != nullptr ? strlen(name) : 0;
    const size_t total = (len + NK_NAME_NOTIFY_CHUNK_BYTES - 1)
                       / NK_NAME_NOTIFY_CHUNK_BYTES;
    if (total == 0 || total > 255) return;

    for (size_t part = 0; part < total; ++part) {
        const size_t offset = part * NK_NAME_NOTIFY_CHUNK_BYTES;
        const size_t chunk = (len - offset > NK_NAME_NOTIFY_CHUNK_BYTES)
                           ? NK_NAME_NOTIFY_CHUNK_BYTES : len - offset;
        uint8_t buf[3 + NK_NAME_NOTIFY_CHUNK_BYTES];
        buf[0] = NK_STATUS_NAME;
        buf[1] = (uint8_t)part;
        buf[2] = (uint8_t)total;
        memcpy(&buf[3], name + offset, chunk);
        notify_status(buf, 3 + chunk);
        if (part + 1 < total) vTaskDelay(pdMS_TO_TICKS(5));
    }
}

void nk_ble_notify_name_result(uint8_t operation, int32_t err)
{
    uint8_t buf[6];
    const uint32_t code = static_cast<uint32_t>(err);
    buf[0] = NK_STATUS_NAME_RESULT;
    buf[1] = operation;
    memcpy(&buf[2], &code, sizeof(code));
    notify_status(buf, sizeof(buf));
}

void nk_ble_notify_time_result(int32_t err)
{
    uint8_t buf[13];
    const uint32_t code = static_cast<uint32_t>(err);
    const int64_t local_ms = err == ESP_OK ? nk_clock_now_local_ms() : -1;
    buf[0] = NK_STATUS_TIME_RESULT;
    memcpy(&buf[1], &code, sizeof(code));
    memcpy(&buf[5], &local_ms, sizeof(local_ms));
    notify_status(buf, sizeof(buf));
}

// DLS-222: 天気の通知は場所の読みを含み、最大 68 B になる（RESULT は 20 + place_len = 最大 68、STATE は 18 + place_len = 最大 66）。
// NimBLE は MTU を超える通知を黙って切り詰める（ble_att_truncate_to_mtu）ので、画面は長さが合わない通知を捨てて「確認できない」と示す。
// 原因を残すため、今の ATT payload（MTU - 3）に収まらないときは警告を出す。
static void warn_if_weather_notify_truncated(size_t length)
{
    if (s_conn_handle == BLE_HS_CONN_HANDLE_NONE) return;
    const uint16_t mtu = ble_att_mtu(s_conn_handle);
    if (mtu >= 3 && length > static_cast<size_t>(mtu - 3)) {
        ESP_LOGW(kTag, "weather notify %u B exceeds the ATT payload %u B (MTU %u): the page cannot confirm it",
                 static_cast<unsigned>(length), static_cast<unsigned>(mtu - 3), static_cast<unsigned>(mtu));
    }
}

void nk_ble_notify_weather_result(int32_t err, const nk_weather_forecast_t *forecast)
{
    // [0x97] + [esp_err_t:u32 LE] + 2 日 × 7 B + [place_len:u8][place]。失敗は place_len = 0 で日付以降すべて 0（20 B）。形は nk_weather_encode_result。
    uint8_t buf[1 + 4 + 2 * NK_WEATHER_DAY_BYTES + 1 + NK_WEATHER_PLACE_MAX_BYTES];
    buf[0] = NK_STATUS_WEATHER_RESULT;
    const size_t body = nk_weather_encode_result(err, forecast, &buf[1], sizeof(buf) - 1);
    if (body == 0) return;
    warn_if_weather_notify_truncated(1 + body);
    notify_status(buf, 1 + body);
}

void nk_ble_notify_weather_state(void)
{
    // [0x98] + 2 日 × ([known:u8] + 7 B) + [place_len:u8][place]。どちらも未知なら place_len = 0（18 B）。形は nk_weather_encode_state。
    uint8_t buf[1 + 2 * (1 + NK_WEATHER_DAY_BYTES) + 1 + NK_WEATHER_PLACE_MAX_BYTES];
    buf[0] = NK_STATUS_WEATHER_STATE;
    nk_weather_snapshot_t current;
    nk_weather_get_current(&current);
    const size_t body = nk_weather_encode_state(&current, &buf[1], sizeof(buf) - 1);
    if (body == 0) return;
    warn_if_weather_notify_truncated(1 + body);
    notify_status(buf, 1 + body);
}
