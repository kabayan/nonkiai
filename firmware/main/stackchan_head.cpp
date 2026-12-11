// DLS-284: StackChan のビルドだけ（main/CMakeLists.txt が NK_BOARD_STACKCHAN のときだけ SRCS に入れる）。nonkiai-stackchan-dev（ab4668f）の stackchan_head.cpp を写した
// （向こうの AtomS3R 比較ビルド用の空の関数は持たない。このリポジトリの既定のビルドは、呼び出し側が CONFIG_NK_BOARD_STACKCHAN の中でだけ呼ぶ）。
#include "stackchan_head.h"

#if CONFIG_NK_BOARD_STACKCHAN
#include <M5Unified.hpp>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "voice_player.h"
#include "voice_config.h"

namespace {

constexpr char kTag[] = "nk-head";

// 機体（公式ファーム m5stack/StackChan の hal_servo.cpp・hal_io_expander.cpp と同じ。raw/20261207_chat_sing_head_motion.md §3）
constexpr uart_port_t kUart = UART_NUM_1;
constexpr int kTxPin = 6, kRxPin = 7;
constexpr uint8_t kYawId = 1, kPitchId = 2;
constexpr uint8_t kPGain = 35;               // 位置の比例ゲイン（既定 15。scs_set_p_gain）
constexpr uint8_t kIoeAddr = 0x6F;           // PY32 IO エキスパンダ。0番ピンがサーボの電源（VM EN）
constexpr float kRawPerDeg = 3.2f;           // 1 段 0.3125°
constexpr int kDefaultZero[2] = {460, 620};  // NVS に原点が無いときの公式の既定

// 振り付け（DLS-083。ユーザー指定。上下の正面は 18°: pitch は 3°〜87° しか動けず、0° から下へうなずけない）
constexpr float kFrontPitch = 18.0f;
constexpr float kSwayDeg = 15.0f;            // 曲名と歌の左右の振れ（片側）
constexpr float kNodDeg = 5.0f;              // カウントのうなずき（正面から下へ。ユーザー指定で 15° から 5° に）
constexpr float kSongUpDeg = 15.0f;          // 歌っている間に上を向く量
constexpr float kTitleSwayPeriodS = 2.4f;
constexpr float kSongSwayPeriodS = 5.0f;     // 口が開いている間だけ進む（ユーザー: ゆっくりに。3 秒から 5 秒）
constexpr float kSongBobDeg = 5.0f;          // 歌の間の上下のゆらぎ（上を向いた位置から ±5°、1/f）
// 1/f の値は 8 段の平均と二段の遅れで中央に寄り、そのままでは標準偏差 1.6°・10 秒の振れ 3.2° しか動かず、下へ向くのが
// 見えなかった（ユーザー）。3 倍して tanh で ±1 に滑らかに収め、標準偏差 3.0°・10 秒の振れ 6.1° にする（ホストの模擬）
constexpr float kSongBobGain = 3.0f;
constexpr int kPinkTickMs = 100;             // 1/f ゆらぎを更新する間（8 段で 5 Hz〜約 0.02 Hz）
constexpr int32_t kNodMs = 400;
constexpr float kPitchMin = 5.0f, kPitchMax = 85.0f, kYawLimit = 60.0f;
// 目標へは一定の速さでなく、臨界減衰のばねで寄せる（動き出しと止まりが滑らか。ユーザー: 移動速度が一定でぎくしゃくする）。
// ω [rad/s] が大きいほど硬い。落ち着くまでの目安は約 4.7 / ω 秒
constexpr float kMoveOmega = 5.0f;           // 正面へ寄せる・戻る・歌い出しで上を向く（約 1 秒。ユーザー: 速すぎる）
constexpr float kSwayOmega = 8.0f;           // 曲名と歌の左右の揺れ・歌の上下のゆらぎ
constexpr float kNodOmega = 25.0f;           // うなずき（0.4 秒の山に追いつく）
constexpr float kMaxDegPerS = 120.0f;        // 速さの安全の上限
constexpr int kPeriodMs = 20;                // 50 Hz（公式と同じ）
constexpr int kMoveTimeMs = 30;              // サーボに渡す移動時間（公式は 20 ms。周期と同じだと書くたびに止まって段になる）
constexpr float kPinkTau = 0.7f;             // 1/f ゆらぎの二段の遅れの時定数
constexpr float kGateOmega = 3.0f;           // 口の開閉で左右の揺れの速さを上げ下げする二次のばね（約 1.5 秒で落ち着く S 字）
constexpr float kSongOmega = 5.0f;           // 歌の間の首の追従（柔らかく、慣性のある動き）
constexpr int64_t kReleaseAfterUs = 1000000; // 正面で止まってからトルクを切るまで
// 通常の発話（ユーザー指定: 口を開けたところで下へ 3° 向き、すぐ戻す。話し終わったら正面。DLS-086 で閉じる側から変えた）
constexpr float kSpeechDipDeg = 3.0f;
constexpr int64_t kDipUs = 300000;           // 下を向いて戻るまで
constexpr int64_t kOpenConfirmUs = 40000;    // これだけ開き続けたら「口を開けた」とする（一瞬の開きではうなずかない）
constexpr int64_t kCloseMinUs = 60000;       // これ以上閉じた後に開いたときだけうなずく（音節の切れ目の短い閉じでは数えない）
constexpr int64_t kDipGapUs = 500000;        // うなずきどうしの最小の間
constexpr int64_t kSpeechHoldUs = 300000;    // 音が止まってからこれだけたったら話し終わりとする

struct Timeline {
    bool active = false;
    int64_t title_start = 0, title_end = 0;
    int64_t count_start = 0;
    int32_t onset_ms[4] = {};
    int n_onsets = 0;
    int64_t song_start = 0;
};

portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
Timeline s_tl;
bool s_ready = false;
std::atomic<int64_t> s_up_ready_us{0};   // カウントの後に上を向いて止まった時刻（まだなら 0）
int s_zero[2] = {kDefaultZero[0], kDefaultZero[1]};

// ---- Feetech SCS（SCSCL）: FF FF ID LEN INST PARAMS... CHK、値は上位バイトが先 ----
void scs_send(uint8_t id, uint8_t inst, const uint8_t *params, size_t n) {
    uint8_t buf[40];
    if (n + 6 > sizeof buf) return;
    buf[0] = 0xFF; buf[1] = 0xFF; buf[2] = id; buf[3] = static_cast<uint8_t>(n + 2); buf[4] = inst;
    uint8_t sum = id + buf[3] + inst;
    for (size_t i = 0; i < n; ++i) { buf[5 + i] = params[i]; sum += params[i]; }
    buf[5 + n] = static_cast<uint8_t>(~sum);
    uart_flush_input(kUart);
    uart_write_bytes(kUart, buf, n + 6);
    uart_wait_tx_done(kUart, pdMS_TO_TICKS(5));
}

// 現在位置（0〜1000）。読めなければ -1
int scs_read_pos_once(uint8_t id) {
    const uint8_t p[2] = {56, 2};
    scs_send(id, 0x02, p, 2);
    uint8_t r[8];
    const int got = uart_read_bytes(kUart, r, sizeof r, pdMS_TO_TICKS(20));
    if (got != 8 || r[0] != 0xFF || r[1] != 0xFF || r[2] != id || r[3] != 4) return -1;
    const uint8_t sum = static_cast<uint8_t>(~(r[2] + r[3] + r[4] + r[5] + r[6]));
    if (sum != r[7]) return -1;
    return (r[5] << 8) | r[6];
}

// 任意の番地を読む。応答の状態バイト（過負荷・過熱・電圧などの印）を *err に返す。読めなければ false
bool scs_read(uint8_t id, uint8_t addr, uint8_t len, uint8_t *out, uint8_t *err) {
    const uint8_t p[2] = {addr, len};
    scs_send(id, 0x02, p, 2);
    uint8_t r[16];
    const int want = 6 + len;
    if (want > (int)sizeof r) return false;
    const int got = uart_read_bytes(kUart, r, want, pdMS_TO_TICKS(20));
    if (got != want || r[0] != 0xFF || r[1] != 0xFF || r[2] != id || r[3] != len + 2) return false;
    uint8_t sum = r[2] + r[3] + r[4];
    for (int i = 0; i < len; ++i) sum += r[5 + i];
    if (static_cast<uint8_t>(~sum) != r[5 + len]) return false;
    *err = r[4];
    std::memcpy(out, r + 5, len);
    return true;
}

bool scs_read_retry(uint8_t id, uint8_t addr, uint8_t len, uint8_t *out, uint8_t *err) {
    for (int i = 0; i < 3; ++i) if (scs_read(id, addr, len, out, err)) return true;
    return false;
}

// 1 台へ書く（応答は読み捨てる）
void scs_write(uint8_t id, uint8_t addr, const uint8_t *data, uint8_t len) {
    uint8_t p[1 + 8];
    if (len > 8) return;
    p[0] = addr; std::memcpy(p + 1, data, len);
    scs_send(id, 0x03, p, 1 + len);
    uint8_t r[6];
    uart_read_bytes(kUart, r, sizeof r, pdMS_TO_TICKS(20));
}

// 位置の比例ゲイン P（番地 21）を起動のたびに上げる（DLS-088）。既定の 15 では目標の 6 段手前で止まり、
// 発話のうなずき 3°（10 段）が動かない。35 で止まり残り 1 段。ロック（番地 48）が 1 のまま書くので EEPROM には
// 保存されず、サーボの電源を切ると 15 に戻る。ロックが 1 でなければ（EEPROM に残ってしまうので）書かない。
void scs_set_p_gain() {
    for (uint8_t id : {kYawId, kPitchId}) {
        uint8_t lock = 0, err = 0, before = 0, after = 0;
        if (!scs_read_retry(id, 48, 1, &lock, &err) || lock != 1) {
            ESP_LOGW(kTag, "首のサーボ %u: ロックが 1 でない（%u）か読めない: P は既定のまま", id, lock);
            continue;
        }
        scs_read_retry(id, 21, 1, &before, &err);
        scs_write(id, 21, &kPGain, 1);
        const bool ok = scs_read_retry(id, 21, 1, &after, &err);
        uint8_t st[8] = {};
        scs_read_retry(id, 56, 8, st, &err);
        ESP_LOGI(kTag, "首のサーボ %u: P %u → %u%s / 状態 0x%02X 電圧 %.1f V 温度 %u ℃", id, before, after,
                 ok && after == kPGain ? "" : "（書けていない）", err, st[6] / 10.0, st[7]);
    }
}

// 応答がときどき欠ける（実機で4回中2回、yaw が -1）ので3回まで読み直す
int scs_read_pos(uint8_t id) {
    int pos = -1;
    for (int i = 0; i < 3 && pos < 0; ++i) pos = scs_read_pos_once(id);
    return pos;
}

// 2台へ同時に書く（同期書き込み、応答なし）
void scs_sync_write(uint8_t addr, const uint8_t *yaw, const uint8_t *pitch, uint8_t len) {
    uint8_t p[2 + 2 * 7];
    p[0] = addr; p[1] = len;
    p[2] = kYawId; std::memcpy(p + 3, yaw, len);
    p[3 + len] = kPitchId; std::memcpy(p + 4 + len, pitch, len);
    scs_send(0xFE, 0x83, p, 2 + 2 * (1 + len));
}

void scs_torque(bool on) {
    const uint8_t v = on ? 1 : 0;
    scs_sync_write(40, &v, &v, 1);
}

int angle_to_raw(int axis, float deg) {
    const int raw = s_zero[axis] + static_cast<int>(std::lround(deg * kRawPerDeg));
    return std::clamp(raw, 0, 1000);
}

void scs_write_angles(float yaw, float pitch) {
    auto pack = [](uint8_t *b, int raw) {
        b[0] = static_cast<uint8_t>(raw >> 8); b[1] = static_cast<uint8_t>(raw & 0xFF);
        b[2] = 0; b[3] = kMoveTimeMs; // 周期より少し長くして、書き込みの間をつなぐ
        b[4] = 0; b[5] = 0;           // 速さ 0
    };
    uint8_t y[6], p[6];
    pack(y, angle_to_raw(0, yaw));
    pack(p, angle_to_raw(1, pitch));
    scs_sync_write(42, y, p, 6);
}

// 臨界減衰のばね。x は角度、v は角速度
void spring(float &x, float &v, float target, float omega, float dt) {
    const float acc = omega * omega * (target - x) - 2.0f * omega * v;
    v = std::clamp(v + acc * dt, -kMaxDegPerS, kMaxDegPerS);
    x += v * dt;
}

void read_zero_from_nvs() {
    nvs_handle_t h;
    if (nvs_open("servo", NVS_READONLY, &h) != ESP_OK) {
        ESP_LOGW(kTag, "NVS に servo が無い: 原点は既定 %d / %d", s_zero[0], s_zero[1]);
        return;
    }
    const char *keys[2] = {"zero_pos_1", "zero_pos_2"};
    for (int i = 0; i < 2; ++i) {
        int32_t v = -1;
        if (nvs_get_i32(h, keys[i], &v) == ESP_OK && v >= 0 && v <= 1000) s_zero[i] = v;
        else ESP_LOGW(kTag, "NVS の %s を読めない: 既定 %d", keys[i], s_zero[i]);
    }
    nvs_close(h);
}

// 1/f ゆらぎ（Voss-McCartney）。8 段の乱数を、段 k は 2^k 回に1回だけ引き直して平均する。
// 値はおよそ -1〜1。段の引き直しで値が段差になるので、使う側で一次の遅れを通して滑らかにする。
struct Pink {
    float rows[8] = {};
    uint32_t counter = 0;
    float smooth = 0;
    static float uni() { return static_cast<float>(esp_random() % 20001) / 10000.0f - 1.0f; }
    void reset() { for (auto &r : rows) r = uni(); counter = 0; smooth = 0; smooth2 = 0; }
    void tick() {
        ++counter;
        const int k = std::min(__builtin_ctz(counter), 7);
        rows[k] = uni();
    }
    float value() const {
        float sum = 0;
        for (float r : rows) sum += r;
        return std::clamp(sum / 8.0f * 2.0f, -1.0f, 1.0f);   // 平均は中央に寄るので 2 倍に広げる
    }
    float smooth2 = 0;
    // 二段の一次遅れ（段差の角を残さない。ユーザー: 歌の動きがぎこちない）
    float follow(float dt, float tau) {
        smooth += (value() - smooth) * std::min(1.0f, dt / tau);
        smooth2 += (smooth - smooth2) * std::min(1.0f, dt / tau);
        return smooth2;
    }
};

bool power_on() {
    const uint8_t ver = M5.In_I2C.readRegister8(kIoeAddr, 0x02, 100000);
    if (ver == 0 || ver == 0xFF) return false;
    // 0番ピン: 出力・プルアップ・High（公式の io_expander_init と同じ順）
    M5.In_I2C.bitOn(kIoeAddr, 0x03, 0x01, 100000);   // GPIO_M_L: 出力
    M5.In_I2C.bitOff(kIoeAddr, 0x0B, 0x01, 100000);  // GPIO_PD_L
    M5.In_I2C.bitOn(kIoeAddr, 0x09, 0x01, 100000);   // GPIO_PU_L
    M5.In_I2C.bitOn(kIoeAddr, 0x05, 0x01, 100000);   // GPIO_O_L: High
    ESP_LOGI(kTag, "サーボの電源を入れた（IO エキスパンダ 0x%02X）", ver);
    return true;
}

void head_task(void *) {
    float yaw = 0, pitch = kFrontPitch, yaw_v = 0, pitch_v = 0;
    float song_phase = 0;
    Pink pink_speed, pink_amp, pink_bob;
    int64_t next_pink_us = 0;
    float mouth_gate = 0, mouth_gate_v = 0;
    bool torque = false, was_active = false;
    int64_t settled_at = 0;
    int last_nod = -1;
    int64_t last_speech_us = 0, open_since = 0, closed_since = 0, dip_start = 0, last_dip = 0;
    bool dip_armed = false;
    bool was_speech = false;
    // 起動したら、起動のあいさつの前に正面（上下 18°）へ寄せる（ユーザー指定）。着いて止まったらトルクを切って終わる
    bool homing = nk_voice_config_get_servo_enabled() != 0;
    TickType_t wake = xTaskGetTickCount();
    while (true) {
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(kPeriodMs));
        Timeline tl;
        portENTER_CRITICAL(&s_mux);
        tl = s_tl;
        portEXIT_CRITICAL(&s_mux);
        const int64_t now = esp_timer_get_time();
        // WebUI の「サーボ」のスイッチ（CTRL 0x29、StackChan では首の入り切り）。切なら歌も発話も動かさない
        const bool enabled = nk_voice_config_get_servo_enabled() != 0;
        if (!tl.active && voice_player_is_playing()) last_speech_us = now;
        const bool singing = enabled && tl.active;
        const bool speech = enabled && !tl.active && last_speech_us && now - last_speech_us < kSpeechHoldUs;
        if ((singing || speech || homing) && !torque) {
            // 今の姿勢から寄せ始める（読めなければ正面にいるとみなす）
            const int ry = scs_read_pos(kYawId), rp = scs_read_pos(kPitchId);
            if (ry >= 0) yaw = (ry - s_zero[0]) / kRawPerDeg;
            if (rp >= 0) pitch = (rp - s_zero[1]) / kRawPerDeg;
            yaw_v = pitch_v = 0;
            ESP_LOGI(kTag, "%s: 開始 raw yaw=%d pitch=%d（原点 %d / %d）",
                     singing ? "歌の首" : speech ? "発話の首" : "起動の首", ry, rp, s_zero[0], s_zero[1]);
            scs_torque(true);
            torque = true;
        }
        if (speech && !was_speech) { open_since = closed_since = 0; dip_start = 0; last_dip = 0; dip_armed = false; }
        was_speech = speech;
        if (tl.active && !was_active) {
            song_phase = 0;
            pink_speed.reset(); pink_amp.reset(); pink_bob.reset();
            next_pink_us = 0;
            mouth_gate = mouth_gate_v = 0;
            last_nod = -1;
        }
        if (!tl.active && was_active) settled_at = 0;
        was_active = tl.active;
        if (!torque) continue;

        float ty = 0, tp = kFrontPitch, pitch_omega = kMoveOmega, yaw_omega = kMoveOmega;
        if (speech) {
            // 通常の発話: 正面を向き、口を開けたところで下へ 3° 向いてすぐ戻す（ユーザー指定）。
            // 音節ごとの開閉ではうなずかない: 話し始めか 60 ms 以上閉じた後に、40 ms 開き続けたら1回、次は 500 ms あける
            if (voice_player_mouth_open()) {
                if (!open_since) {
                    open_since = now;
                    dip_armed = closed_since == 0 ? last_dip == 0 : now - closed_since >= kCloseMinUs;
                    closed_since = 0;
                }
                if (dip_armed && now - open_since >= kOpenConfirmUs && now - last_dip >= kDipGapUs) {
                    dip_start = last_dip = now;
                    dip_armed = false;
                    ESP_LOGI(kTag, "発話の首: 口を開けた");
                }
            } else {
                if (!closed_since) closed_since = now;
                open_since = 0;
            }
            if (dip_start && now - dip_start < kDipUs) {
                const float u = static_cast<float>(now - dip_start) / kDipUs;
                tp = kFrontPitch - kSpeechDipDeg * std::sin(static_cast<float>(M_PI) * u);
                pitch_omega = kNodOmega;
            }
        } else if (singing) {
            if (tl.song_start && now >= tl.song_start) {
                if (now >= next_pink_us) {
                    pink_speed.tick(); pink_amp.tick(); pink_bob.tick();
                    next_pink_us = now + kPinkTickMs * 1000LL;
                }
                const float dt_s = kPeriodMs / 1000.0f;
                const float speed = 1.0f + 0.5f * pink_speed.follow(dt_s, kPinkTau);   // 揺れる速さ 0.5〜1.5 倍
                const float amp = kSwayDeg * (0.75f + 0.25f * pink_amp.follow(dt_s, kPinkTau));   // 振れ幅 7.5°〜15°
                tp = kFrontPitch + kSongUpDeg + kSongBobDeg * std::tanh(kSongBobGain * pink_bob.follow(dt_s, kPinkTau));
                // 歌の間は柔らかいばねで追い、慣性のある動きにする（ユーザー: モーメントがあるように）
                pitch_omega = yaw_omega = kSongOmega;
                // 口が開いている間に揺れる。揺れの速さは二次のばねで上げ下げし、動き出しと止まる前をゆっくりにする
                const float gate_target = voice_player_mouth_open() ? 1.0f : 0.0f;
                mouth_gate_v += (kGateOmega * kGateOmega * (gate_target - mouth_gate) - 2.0f * kGateOmega * mouth_gate_v) * dt_s;
                mouth_gate = std::clamp(mouth_gate + mouth_gate_v * dt_s, 0.0f, 1.0f);
                song_phase += 2.0f * static_cast<float>(M_PI) * dt_s / kSongSwayPeriodS * speed * mouth_gate;
                ty = amp * std::sin(song_phase);
            } else if (tl.count_start && now >= tl.count_start) {
                pitch_omega = kNodOmega;
                // 最後のうなずきが終わったら上へ向き、着いて止まった時刻を歌の側へ知らせる（歌はその 0.5 秒後に歌い出す）
                int64_t nods_end = tl.count_start;
                if (tl.n_onsets > 0) nods_end += (static_cast<int64_t>(tl.onset_ms[tl.n_onsets - 1]) + kNodMs) * 1000;
                if (now >= nods_end) {
                    tp = kFrontPitch + kSongUpDeg;
                    pitch_omega = kMoveOmega;
                    if (!s_up_ready_us.load() && std::fabs(pitch - tp) < 0.5f && std::fabs(pitch_v) < 1.0f) {
                        s_up_ready_us.store(now);
                        ESP_LOGI(kTag, "歌の首: 上を向いた（最後のうなずきの終わりから %d ms）", (int)((now - nods_end) / 1000));
                    }
                }
                for (int i = 0; i < tl.n_onsets; ++i) {
                    const int64_t on = tl.count_start + static_cast<int64_t>(tl.onset_ms[i]) * 1000;
                    int32_t dur = kNodMs;
                    if (i + 1 < tl.n_onsets) dur = std::min<int32_t>(dur, (tl.onset_ms[i + 1] - tl.onset_ms[i]) * 4 / 5);
                    if (dur > 0 && now >= on && now < on + static_cast<int64_t>(dur) * 1000) {
                        const float u = static_cast<float>(now - on) / (dur * 1000.0f);
                        tp = kFrontPitch - kNodDeg * std::sin(static_cast<float>(M_PI) * u);
                        if (i != last_nod) {
                            last_nod = i;
                            ESP_LOGI(kTag, "歌の首: うなずき %d（カウントの頭から %d ms、pitch 今 %.1f°）", i + 1,
                                     (int)((now - tl.count_start) / 1000), pitch);
                        }
                    }
                }
            } else if (tl.title_start && now >= tl.title_start && now < tl.title_end) {
                ty = kSwayDeg * std::sin(2.0f * static_cast<float>(M_PI) * (now - tl.title_start) / 1e6f / kTitleSwayPeriodS);
                yaw_omega = kSwayOmega;
            }
        }
        ty = std::clamp(ty, -kYawLimit, kYawLimit);
        tp = std::clamp(tp, kPitchMin, kPitchMax);
        const float dt = kPeriodMs / 1000.0f;
        spring(yaw, yaw_v, ty, yaw_omega, dt);
        spring(pitch, pitch_v, tp, pitch_omega, dt);
        scs_write_angles(yaw, pitch);

        if (!singing && !speech) {
            // 歌い終わり・話し終わり・スイッチを切ったとき: 正面に着いて止まったら、しばらくしてトルクを切る（公式も止まると切る）
            const bool at_front = std::fabs(yaw - ty) < 0.5f && std::fabs(pitch - tp) < 0.5f
                && std::fabs(yaw_v) < 1.0f && std::fabs(pitch_v) < 1.0f;
            if (!at_front) settled_at = 0;
            else if (!settled_at) settled_at = now;
            else if (now - settled_at >= kReleaseAfterUs) {
                scs_torque(false);
                torque = false;
                homing = false;
                ESP_LOGI(kTag, "首: 正面で止めてトルクを切った");
            }
        }
    }
}

void update(void (*fn)(Timeline &, const void *), const void *arg) {
    portENTER_CRITICAL(&s_mux);
    fn(s_tl, arg);
    portEXIT_CRITICAL(&s_mux);
}

}  // namespace

void nk_head_init(void) {
    if (!power_on()) {
        ESP_LOGW(kTag, "IO エキスパンダが応えない: 首は動かさない");
        return;
    }
    read_zero_from_nvs();
    const uart_config_t cfg = {
        .baud_rate = 1000000,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .rx_flow_ctrl_thresh = 0,
        .source_clk = UART_SCLK_DEFAULT,
        .flags = {},
    };
    if (uart_driver_install(kUart, 256, 256, 0, nullptr, 0) != ESP_OK
        || uart_param_config(kUart, &cfg) != ESP_OK
        || uart_set_pin(kUart, kTxPin, kRxPin, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) != ESP_OK) {
        ESP_LOGW(kTag, "UART を開けない: 首は動かさない");
        return;
    }
    vTaskDelay(pdMS_TO_TICKS(200));  // 電源を入れてからサーボが応えるまで（公式も 200 ms 待つ）
    ESP_LOGI(kTag, "首のサーボ: yaw raw=%d pitch raw=%d / 原点 %d / %d", scs_read_pos(kYawId), scs_read_pos(kPitchId),
             s_zero[0], s_zero[1]);
    scs_set_p_gain();
    if (xTaskCreatePinnedToCore(head_task, "nk_head", 3072, nullptr, 3, nullptr, 0) != pdPASS) {
        ESP_LOGW(kTag, "首のタスクを作れない");
        return;
    }
    s_ready = true;
}

void nk_head_sing_begin(void) {
    if (!s_ready) return;
    s_up_ready_us.store(0);
    update([](Timeline &t, const void *) { t = Timeline{}; t.active = true; }, nullptr);
}

int64_t nk_head_sing_up_ready_us(void) {
    return s_ready && nk_voice_config_get_servo_enabled() ? s_up_ready_us.load() : -1;
}

void nk_head_sing_title(int64_t start_us, int64_t voiced_end_us) {
    if (!s_ready) return;
    const int64_t a[2] = {start_us, voiced_end_us};
    update([](Timeline &t, const void *p) {
        const auto *v = static_cast<const int64_t *>(p);
        t.title_start = v[0]; t.title_end = v[1];
    }, a);
}

void nk_head_sing_title_end(int64_t voiced_end_us) {
    if (!s_ready) return;
    update([](Timeline &t, const void *p) { t.title_end = *static_cast<const int64_t *>(p); }, &voiced_end_us);
}

void nk_head_sing_count(int64_t start_us, const int32_t *onset_ms, int n) {
    if (!s_ready) return;
    struct Arg { int64_t start; const int32_t *on; int n; } a{start_us, onset_ms, n};
    update([](Timeline &t, const void *p) {
        const auto *v = static_cast<const Arg *>(p);
        t.count_start = v->start;
        t.n_onsets = std::min(v->n, 4);
        for (int i = 0; i < t.n_onsets; ++i) t.onset_ms[i] = v->on[i];
    }, &a);
    ESP_LOGI(kTag, "歌の首: カウント %d 回（音の頭は今から %d ms）、頭 %d / %d / %d ms", n,
             (int)((start_us - esp_timer_get_time()) / 1000), n > 0 ? (int)onset_ms[0] : -1,
             n > 1 ? (int)onset_ms[1] : -1, n > 2 ? (int)onset_ms[2] : -1);
}

void nk_head_sing_song(int64_t start_us) {
    if (!s_ready) return;
    int64_t count_start;
    portENTER_CRITICAL(&s_mux);
    count_start = s_tl.count_start;
    portEXIT_CRITICAL(&s_mux);
    ESP_LOGI(kTag, "歌の首: 歌い出し（カウントの頭から %d ms）", count_start ? (int)((start_us - count_start) / 1000) : -1);
    update([](Timeline &t, const void *p) { t.song_start = *static_cast<const int64_t *>(p); }, &start_us);
}

void nk_head_sing_end(void) {
    if (!s_ready) return;
    update([](Timeline &t, const void *) { t.active = false; }, nullptr);
}

// 頭のタッチ（DLS-097）。Si12T の静電容量センサー（I2C 0x68、3 区画）。設定は公式ファーム m5stack/StackChan の
// hal/drivers/Si12T と hal_head_touch.cpp と同じ（感度は低い側の 3 段、出力は区画ごとに 2 ビットの強さ 0〜3）。
namespace {
constexpr uint8_t kTouchAddr = 0x68;
constexpr uint32_t kTouchFreq = 100000;
bool s_touch_ok = false;
bool s_touch_was = false;
}  // namespace

bool nk_head_touch_init(void) {
    uint8_t probe = 0;
    if (!M5.In_I2C.readRegister(kTouchAddr, 0x10, &probe, 1, kTouchFreq)) {
        ESP_LOGW(kTag, "頭のタッチ: Si12T（0x%02X）が応答しない", kTouchAddr);
        return false;
    }
    bool ok = true;
    // 区画の基準の校正・区画・校正の保持をすべて有効（0 = 有効）
    for (uint8_t reg = 0x0A; reg <= 0x0F; ++reg) ok &= M5.In_I2C.writeRegister8(kTouchAddr, reg, 0x00, kTouchFreq);
    ok &= M5.In_I2C.writeRegister8(kTouchAddr, 0x09, 0x0F, kTouchFreq);  // CTRL2: ソフトリセット
    ok &= M5.In_I2C.writeRegister8(kTouchAddr, 0x09, 0x07, kTouchFreq);  // CTRL2: リセット解除・スリープ可
    ok &= M5.In_I2C.writeRegister8(kTouchAddr, 0x08, 0x22, kTouchFreq);  // CTRL1: 自動モード
    for (uint8_t reg = 0x02; reg <= 0x06; ++reg) ok &= M5.In_I2C.writeRegister8(kTouchAddr, reg, 0x33, kTouchFreq);  // 感度
    s_touch_ok = ok;
    ESP_LOGI(kTag, "頭のタッチ: Si12T の初期化 %s", ok ? "完了" : "失敗");
    return ok;
}

bool nk_head_touch_poll(void) {
    if (!s_touch_ok) return false;
    uint8_t out = 0;
    if (!M5.In_I2C.readRegister(kTouchAddr, 0x10, &out, 1, kTouchFreq)) return false;
    const bool now = (out & 0x3F) != 0;  // 3 区画のどれかが強さ 1 以上
    const bool pressed = now && !s_touch_was;
    s_touch_was = now;
    if (pressed) ESP_LOGI(kTag, "頭のタッチ: 触れた（出力 0x%02X）", out);
    return pressed;
}

#endif  // CONFIG_NK_BOARD_STACKCHAN
