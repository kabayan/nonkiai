#pragma once
// 声の出口の信号処理（DLS-221）: 5 kHz のピーキング EQ（B）と、利得の組み替え＋リミッタ（A）。
// DLS-246: ES8311 の板では、音量を M5Unified のソフトの減衰ではなく ES8311 の DAC 音量 REG32 で下げる（plan_chain）。
// ESP-IDF にも FreeRTOS にも依存しない（ファームとホストの試験 tools/test_voice_dsp.cpp で同じ実装を使う）。
//
// ■ 声の信号の鎖（AtomS3R + Echo Base / EchoS3R。M5Unified の Speaker）
//     声の PCM（int16）→ [このヘッダの処理] → M5.Speaker の再生タスク → ES8311 の DAC → NS4168 → スピーカー
//   M5Unified の再生タスク（Speaker_Class.cpp の spk_task）は、標本ごとに
//       out = in × mag × v² × ch² / 2^36        （v = M5.Speaker.setVolume の 0〜255、ch = チャンネル音量 255）
//   を掛けて int16 に収め、I2S へ出す。mag は Speaker の config の magnification で、Echo Base も EchoS3R も 1
//   （既定の 16 なら v = 255 で 1.0 倍になる値。この板は 1 なので v = 255 でも 1/16 倍 = -24.2 dB に下がる）。
//   音量 v は声の PCM を処理した「後」に、必ず 1 倍以下（減衰だけ）で掛かる。
//   さらに M5Unified は Speaker.begin() のたびに ES8311 の REG32（DAC 音量。0xBF = 0 dB、0.5 dB 刻み、
//   0xFF = +32 dB）へ 0xFF を書く。
//
// ■ 旧い鎖（M5 の音量 = v、REG32 = 0xFF。REG32 を書けない・分からない間の今の鎖）。総利得は
//       G_old(v) = mag × v² × 255² / 2^36 × 10^(32/20)     （v = 255 で 2.45、v = 100 で 0.377、v >= 163 で 1 を超える）
//   で、int16 の満点の入力が DAC で満点を超える（ES8311 の中で割れる）のは G_old(v) > 1、つまり v >= 163 のときだけ。
//   この鎖は低い音量でざらざらする（DLS-246）。v = 30 では声の PCM が M5 の減衰で -61 dB まで下がり、int16 の丸めの雑音（ビット落ち）が、
//   その後ろの DAC の +32 dB でそのまま持ち上がる。
//
// ■ 新しい鎖（DLS-246）: M5 の音量を 255 に固定し、減衰は REG32（ES8311 の中のデジタル減衰）で行う。
//       REG32 = 0xFF + round(40·log10(v/255) / 0.5)    （v = 30 で 0xB5、v = 100 で 0xDE、v >= 254 で 0xFF）
//   総利得 mag × 255⁴ / 2^36 × D(REG32) は、0.5 dB 刻みの丸めで G_old(v) と ±0.25 dB 以内に合う（全音量）。声の PCM は M5 の減衰 -24.2 dB
//   だけで DAC へ入る。v = 0 は M5 の音量 0 で消音（REG32 は触らない）。音量の保存値（NVS・BLE・画面・serial の 0〜255）の意味は変わらない。
//   REG32 を書けない・値が分からない間は旧い鎖に戻す（M5 の音量 = v、REG32 は 0xFF として見る）。実際の REG32 は 0xFF 以下なので、
//   旧い鎖より大きくなることはない（m5_for_reg）。
//   M5.Speaker.setVolume を呼ぶのは voice_player.cpp の dsp_set_m5_volume_locked だけ（唯一の入口。値は 255 / 0 / 旧い鎖の値）。
//   REG32 は I2C なので、IMU を止めた場所（発話の頭と Speaker.begin の後）でだけ書く。音量を上げる変更は、そこまで遅らせる。下げる変更は、
//   基準（最後に鎖を合わせたときの M5 の音量とその音量）から M5 の音量を比例して下げ、すぐ効かせる（scale_m5。次の発話の頭で REG32 に移る）。
//   Speaker.begin() が REG32 を 0xFF に戻すので、M5 の音量 255 のまま begin すると、REG32 を書き直すまで 255 × 0xFF = G_old(255) = 2.45 倍の鎖
//   になる。だから begin の前に M5 の音量を v（旧い鎖）へ戻し、begin の後に REG32 を書いて確かめてから 255 へ上げる
//   （REG32 を先に下げ、M5 の音量を後で上げる。voice_player_before_speaker_begin / voice_player_after_speaker_begin）。
//   end の後は、begin されていない Speaker に playRaw / tone が来ると M5Unified が暗黙に begin し、そのときも REG32 を 0xFF に戻す（after_speaker_begin を通らない）。
//   だから end の前にも M5 の音量を v へ戻して鎖を旧い鎖として記録し（voice_player_before_speaker_end）、スピーカーが止まっている間（M5.Speaker.isRunning() が偽）は
//   dsp_reconcile も I2C を使わず旧い鎖のままにする（止まっている間に M5 の音量を 255 へ上げると、暗黙の begin で 255 × 0xFF になる）。
//
// ■ A（利得の組み替え＋リミッタ。DLS-221）も同じ計画に入る。
//   リミッタ入のとき、REG32 は「音量の目標値」と「M5 の減衰 × DAC 利得が 1 倍以下になる最大の値（reg32_limit。mag = 1 で 0xEF）」の小さいほう。
//   上限で止めた分（目標値 - 実際の値）は、ソフトの利得 S で声の PCM に足して総利得を保つ。リミッタは S の後ろに置く。音量 v は後で減衰だけを
//   するので、リミッタの出力はその後でも ES8311 でも割れない。目標値が上限以下（mag = 1 で v <= 163）なら S = 1 で、リミッタは何もしない
//   （切のときとビット一致）。
//   リミッタの膝・上限・時定数は、実際の声（docs/event/female2 の 22,050 Hz の WAV 10 本）に旧い鎖の利得（v = 175〜255）を
//   掛けて比べて決めた: 膝を満点の 0.88 に置くと、旧い鎖が割れない振幅にも利得の低下がかかる（v = 200 で RMS -1.1 dB）。
//   膝 0.965・上限 0.995・アタック 0.5 ms・リリース 100 ms は、割れ（窓ごとの波形の残差）が旧い鎖より小さく（v = 200 で
//   -28.8 → -32.9 dB、v = 255 で -17.2 → -25.8 dB）、大きさの下がりも小さい（RMS -0.65 dB / -1.98 dB）。
//   0xBF（0 dB）まで一気に下げないのは、M5 の減衰が 24 dB あるため、下げた分（+32 dB）を声の PCM（int16）に足すと、満点の 1/40 を超えた
//   標本が全部リミッタにかかり、旧い鎖で割れない音量でも音が変わってしまうから。M5 の減衰 × DAC 利得 = 1 倍（mag = 1 なら REG32 = 0xEF）に
//   そろえると、S は最大 +8 dB で済み、リミッタが働くのは旧い鎖で ES8311 が割れていた標本だけになる。
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace nk {
namespace dsp {

// ---- 鎖の利得の計算（ES8311 と M5Unified の掛け方）----
constexpr uint8_t kDacRegUnity = 0xBF;  // ES8311 REG32: DAC 音量 0 dB
constexpr uint8_t kDacRegMax = 0xFF;    // +32 dB。M5Unified が Speaker.begin() のたびに書く値
constexpr float kDacStepDb = 0.5f;
constexpr float kCeiling = 0.995f;      // リミッタの出力の上限（int16 の満点 = 1.0 に対する割合。32604 / 32768）
constexpr float kKneeRatio = 0.97f;     // 膝 = 上限 × 0.97（満点の 0.965）。これ以下の標本は変えない（切のときとビット一致）
constexpr float kEqCenterHz = 5000.0f;
constexpr float kEqQ = 4.0f;
constexpr uint8_t kEqCutMaxDb = 10;
constexpr uint8_t kEqCutDefaultDb = 5;

// REG32 の値 → DAC の利得（倍）
inline float dac_gain(uint8_t reg) {
    return std::pow(10.0f, (static_cast<int>(reg) - static_cast<int>(kDacRegUnity)) * kDacStepDb / 20.0f);
}

// M5Unified の再生タスクが標本に掛ける倍率（チャンネル音量は 255）。volume = M5.Speaker.getVolume()、
// magnification = M5.Speaker.config().magnification。
inline float m5_gain(uint8_t volume, uint8_t magnification) {
    const float v = static_cast<float>(volume);
    return static_cast<float>(magnification) * v * v * (255.0f * 255.0f) / 68719476736.0f;  // 2^36
}

// 旧い鎖（REG32 = 0xFF、ソフトの処理なし）の総利得
inline float old_chain_gain(uint8_t volume, uint8_t magnification) {
    return m5_gain(volume, magnification) * dac_gain(kDacRegMax);
}

// ---- DLS-246: 音量の計画（M5 の音量を 255 に固定し、減衰は REG32 で行う）----
constexpr uint8_t kM5VolumeFixed = 255;  // REG32 で音量を下げている間の M5 の音量

// 音量 v（1〜255）の REG32 の目標値: 総利得を旧い鎖の G_old(v) に合わせる 0xFF + round(40·log10(v/255) / 0.5)。
// M5 の減衰（255）が G_old(255) に対して一定なので、v² に比例する分がそのまま REG32 の減衰になる（mag に依らない）。0.5 dB 刻みなので総利得は ±0.25 dB ずれる。
// v = 0 は呼ばない（M5 の音量 0 で消音する）。double で計算する（丸めの境目から 5e-4 段以上離れていることを試験で確かめてある）。
inline uint8_t reg32_for_volume(uint8_t volume) {
    if (volume == 0) return 0;
    const double steps = 40.0 * std::log10(static_cast<double>(volume) / 255.0) / static_cast<double>(kDacStepDb);   // 0 以下
    long reg = static_cast<long>(kDacRegMax) + std::lround(steps);
    if (reg < 0) reg = 0;
    if (reg > kDacRegMax) reg = kDacRegMax;
    return static_cast<uint8_t>(reg);
}

// リミッタ入のとき REG32 に許す最大値: (M5 の音量 255 の減衰) × (DAC 利得) が 1 倍以下になる最大の値（0.5 dB 刻みで切り捨て）。
// 満点の入力が DAC の満点を超えない。mag = 1 なら 0xEF（+24 dB）。M5 の減衰が小さい（0xFF でも 1 倍以下）ときは 0xFF。
inline uint8_t reg32_limit(uint8_t magnification) {
    const float k = m5_gain(kM5VolumeFixed, magnification);
    if (!(k * dac_gain(kDacRegMax) > 1.0f)) return kDacRegMax;
    const float need_db = -20.0f * std::log10(k);  // k = 0 は上で返しているので有限。k >= 1 なら 0 以下
    int steps = static_cast<int>(std::floor(need_db / kDacStepDb + 1e-3f));
    if (steps < 0) steps = 0;
    const int max_steps = kDacRegMax - kDacRegUnity;
    if (steps > max_steps) steps = max_steps;
    return static_cast<uint8_t>(kDacRegUnity + steps);
}

struct ChainPlan {
    uint8_t m5;     // M5.Speaker.setVolume に渡す値。0 = 消音（音量 0）、それ以外は kM5VolumeFixed
    uint8_t reg32;  // ES8311 の REG32 に書く値（消音のときは使わない。0xFF）
    float gain;     // ソフトの利得 S（倍）。リミッタ入で REG32 を上限で止めた分: 10^((目標値 - reg32) × 0.5 / 20)。それ以外は 1
};

// 音量 v のときの計画（REG32 を書けて確かめられるとき）。総利得 S × (M5 の減衰) × (DAC 利得) = 旧い鎖の G_old(v) に 0.5 dB 刻みで合う。
//   リミッタ切: REG32 = 目標値、S = 1（v >= 164 では M5 × DAC が 1 倍を超え、旧い鎖と同じく ES8311 の中で割れる）。
//   リミッタ入: REG32 = min(目標値, reg32_limit)、足りない分を S（v = 255 → 0xEF / S = 2.51（+8 dB）、v = 200 → 0xEF / S = 1.58）。
//   目標値が上限以下（mag = 1 で v <= 163）なら切と同じ（S = 1）。v = 0 は M5 の音量 0（消音）。
inline ChainPlan plan_chain(uint8_t volume, uint8_t magnification, bool limiter) {
    if (volume == 0) return {0, kDacRegMax, 1.0f};
    const uint8_t target = reg32_for_volume(volume);
    uint8_t reg = target;
    float gain = 1.0f;
    if (limiter) {
        const uint8_t limit = reg32_limit(magnification);
        if (target > limit) {
            reg = limit;
            gain = std::pow(10.0f, static_cast<float>(target - limit) * kDacStepDb / 20.0f);
        }
    }
    return {kM5VolumeFixed, reg, gain};
}

// REG32 を書けない・値が分からない（または計画の値になっていない）ときの M5 の音量。実際の REG32（reg_effective。分からなければ 0xFF）に
// 合わせて、総利得が旧い鎖の G_old(v) を超えない最大の音量（切り捨て）。reg_effective = 0xFF なら v（旧い鎖そのもの）。
// 実際の REG32 が 0xFF より低くても（分かっているとき）、M5 の音量で補って音量を保つ。255 を超える分は補えず、小さくなる。
//   総利得 K(m) × D(r) = K(v) × D(0xFF) → m = v × 10^((0xFF - r) × 0.5 / 40)
inline uint8_t m5_for_reg(uint8_t volume, uint8_t reg_effective) {
    if (volume == 0) return 0;
    const double f = std::pow(10.0, static_cast<double>(kDacRegMax - reg_effective) * static_cast<double>(kDacStepDb) / 40.0);
    const double m = static_cast<double>(volume) * f;
    if (m >= 255.0) return 255;
    return static_cast<uint8_t>(m + 1e-9);
}

// 鎖を合わせたときの基準（base_m5: そのときの M5 の音量、base_v: そのときの音量 v）から、音量 v へ下げたときの M5 の音量。
// 後ろの利得（M5 の減衰 × DAC 利得）は M5 の音量の 2 乗に比例するので、音量に比例して M5 の音量を下げれば、
// 声の PCM に掛かっているソフトの利得 S（計画のときの値）のまま総利得が G_old(v) に合う。基準から計算するので、続けて下げても誤差がたまらない。
// 基準が消音（base_v = 0）なら旧い鎖（M5 の音量 = v）。v >= 1 なら 1 以上を返す（消音と取り違えない）。
inline uint8_t scale_m5(uint8_t base_m5, uint8_t base_v, uint8_t volume) {
    if (volume == 0) return 0;
    if (base_v == 0) return volume;
    uint32_t m = (static_cast<uint32_t>(base_m5) * volume + base_v / 2u) / base_v;   // 四捨五入
    if (m < 1) m = 1;
    if (m > 255) m = 255;
    return static_cast<uint8_t>(m);
}

// scale_m5 の逆: 基準（base_m5, base_v）の鎖で、M5 の音量が m5 のときに鳴っている音量。scale_m5(base_m5, base_v, v) <= m5 になる最大の v（v <= base_v）。
// M5 の音量を上げられない（鳴っている）とき、鎖が実現している音量として applied に使う（鳴っているより大きい音量を報告しない）。
// m5 = 0 は消音（0）。m5 >= 1 は 1 以上を返す（消音と取り違えない）。基準が消音・旧い鎖（base_v = 0）なら M5 の音量 = v なので m5 そのもの。
inline uint8_t volume_for_m5(uint8_t base_m5, uint8_t base_v, uint8_t m5) {
    if (m5 == 0) return 0;
    if (base_m5 == 0 || base_v == 0) return m5;
    uint32_t v = static_cast<uint32_t>(base_v) * m5 / base_m5;   // 切り捨ての見当（scale_m5 は v について単調非減少なので、前後の数段で合わせる）
    if (v > base_v) v = base_v;
    if (v < 1) v = 1;
    while (v < base_v && scale_m5(base_m5, base_v, static_cast<uint8_t>(v + 1)) <= m5) ++v;
    while (v > 1 && scale_m5(base_m5, base_v, static_cast<uint8_t>(v)) > m5) --v;
    return static_cast<uint8_t>(v);
}

// 音量の変更を、今すぐ M5.Speaker へ渡してよいか。
//   鎖が REG32 で下げられている、またはリミッタが入っている（guarded）間、鎖は「その音量のときの REG32・ソフトの利得・リミッタの上限」に合わせてある。
//   音量を上げるには REG32 を上げ直す（リミッタ入ならソフトの利得も替える）必要があり、M5 の音量は 255 を超えられない。REG32 は I2C なので、
//   IMU を止めた次の発話の頭（か Speaker.begin の後）にしか書けない。しかも、すでにキューに入っている PCM（リミッタを通した後のものや、
//   割れない音量だからと素通しにしたもの。フィラーは全体を 1 回で投入する）に、後ろの利得（M5 の減衰 × DAC 利得）の増えた分がそのまま掛かり、
//   ES8311 の中で割れる。だから上げる変更は、キューが空の次の発話の頭（REG32 とソフトの利得を合わせ直すとき）まで遅らせる。
//   下げる変更は後ろの利得を減らすだけなので、いつでもすぐ効かせてよい（M5 の音量を比例して下げる。immediate_m5）。
//   guarded = false（リミッタ切で、REG32 が 0xFF と確かめられた・分からない）は旧い鎖と同じ（M5 の音量 = v。上げ下げともすぐ）。
constexpr bool volume_change_immediate(bool guarded, uint8_t current, uint8_t requested) {
    return !guarded || requested <= current;
}

// すぐ効かせる変更（volume_change_immediate が真）のときの M5 の音量。
//   guarded = false: 旧い鎖（REG32 は 0xFF）なので M5 の音量 = v。
//   guarded = true: 下げる変更だけ。基準（base_m5, base_v）から比例して下げる（scale_m5）。今の M5 の音量（m5_now）は超えない。
inline uint8_t immediate_m5(bool guarded, uint8_t base_m5, uint8_t base_v, uint8_t m5_now, uint8_t volume) {
    if (!guarded) return volume;
    const uint8_t m = scale_m5(base_m5, base_v, volume);
    return m < m5_now ? m : m5_now;
}

// 鎖を合わせた結果から、音量の状態（鎖が実現している音量・遅らせる音量・M5 の音量）を決める。
//   latest: 最新の要求（遅らせている音量があればそれ、なければ今の音量）。鎖を合わせている間（I2C の数 ms）に来た要求も入る。
//   v_real, m_real: 合わせた鎖が実現した音量と、そのときの M5 の音量（計画どおりなら 255 / 0、旧い鎖に戻したなら m5_for_reg の値）。
//   最新の要求が実現した音量より低ければ、その音量へ比例して下げる（scale_m5）。高ければ、実現した音量までを入れ、残りは遅らせる。
//   queue_empty = false（鳴っている音がある）のときは M5 の音量を上げない（鳴っている音の後ろの利得を動かさない）。そのとき applied は、要求の音量ではなく、
//   実際に鳴っている音量（実現した鎖で M5 の音量が m5_now のときの音量。volume_for_m5）までにし、取り込めなかった要求は pending に残す（次の発話の頭で取り込む）。
//   applied が実際より大きいと、続けて来る要求（実際の音量と applied の間）を「下げる変更」と取り違え、M5 の音量が動かないまま要求が捨てられる。
struct VolumeCommit {
    uint8_t applied;  // 鎖が実現している音量（実際に鳴っている音量）
    int pending;      // 遅らせる音量（-1 = なし）
    uint8_t m5;       // M5.Speaker.setVolume に渡す値
};
inline VolumeCommit commit_volume(int latest, uint8_t v_real, uint8_t m_real, uint8_t m5_now, bool queue_empty) {
    VolumeCommit r;
    r.applied = latest < v_real ? static_cast<uint8_t>(latest) : v_real;
    r.m5 = r.applied == v_real ? m_real : scale_m5(m_real, v_real, r.applied);
    if (!queue_empty && r.m5 > m5_now) {
        r.m5 = m5_now;                                                          // 鳴っている間は上げない
        const uint8_t playing = volume_for_m5(m_real, v_real, m5_now);         // 実際に鳴っている音量
        if (playing < r.applied) r.applied = playing;
    }
    r.pending = latest > r.applied ? latest : -1;
    return r;
}

// リミッタの上限（int16 の満点に対する割合）。リミッタの出力は、この後で音量 v の減衰と DAC の利得を受ける。
// DAC の出力が満点を超えない上限 = dac_ceiling / (k × DAC 利得)。計画どおりなら k × DAC 利得 <= 1 で int16 の上限（0.995）。
// REG32 を計画の値にできず旧い鎖（M5 の音量 = v、REG32 は 0xFF として見る）に戻ったときだけ、それより低くなる。
inline float limiter_ceiling(uint8_t volume, uint8_t magnification, uint8_t reg32, float dac_ceiling = kCeiling) {
    const float d = m5_gain(volume, magnification) * dac_gain(reg32);
    return d > 1.0f ? dac_ceiling / d : dac_ceiling;
}

// ---- 設定の要求（BLE・NVS から声へ）----
// 3 つの値（リミッタの入切・EQ の入切・EQ で削る量 dB）を 1 つの 32 bit に詰める。atomic に置けば、書き手と読み手が別のタスクでも 3 つが揃う。
//   bit0 = リミッタ、bit1 = EQ、bit16..23 = EQ で削る量（dB）
constexpr uint32_t pack_request(bool limiter, bool eq, uint8_t eq_cut_db) {
    return (limiter ? 1u : 0u) | (eq ? 2u : 0u) | (static_cast<uint32_t>(eq_cut_db) << 16);
}
constexpr bool request_limiter(uint32_t request) { return (request & 1u) != 0; }
constexpr bool request_eq(uint32_t request) { return (request & 2u) != 0; }
constexpr uint8_t request_eq_cut_db(uint32_t request) { return static_cast<uint8_t>((request >> 16) & 0xFF); }

// ---- ソフトクリップ ----
// 膝以下は恒等（傾き 1）。膝を超えたら、上限へ漸近する（t / (1 + t)）。出力の絶対値は常に上限未満。
inline float soft_clip(float y, float knee, float ceiling) {
    const float a = std::fabs(y);
    if (a <= knee) return y;
    const float t = (a - knee) / (ceiling - knee);
    const float o = knee + (ceiling - knee) * (t / (1.0f + t));
    return y < 0 ? -o : o;
}

// ---- 5 kHz のピーキング EQ（RBJ の双二次。転置直接形 II）----
struct PeakingEq {
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;  // a0 で割った係数
    float z1 = 0, z2 = 0;

    // fs: 標本化周波数、gain_db: 中心での利得（削るときは負）。状態は戻さない（呼び出し側が決める）
    void design(uint32_t fs, float f0, float q, float gain_db) {
        const double pi = 3.14159265358979323846;
        const double a = std::pow(10.0, static_cast<double>(gain_db) / 40.0);
        const double w0 = 2.0 * pi * static_cast<double>(f0) / static_cast<double>(fs);
        const double alpha = std::sin(w0) / (2.0 * static_cast<double>(q));
        const double c = std::cos(w0);
        const double a0 = 1.0 + alpha / a;
        b0 = static_cast<float>((1.0 + alpha * a) / a0);
        b1 = static_cast<float>(-2.0 * c / a0);
        b2 = static_cast<float>((1.0 - alpha * a) / a0);
        a1 = static_cast<float>(-2.0 * c / a0);
        a2 = static_cast<float>((1.0 - alpha / a) / a0);
    }
    void reset() { z1 = z2 = 0; }
    float process(float x) {
        const float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
    // 試験用: この係数の周波数 f（Hz）での利得（dB）
    double response_db(double f, uint32_t fs) const {
        const double pi = 3.14159265358979323846;
        const double w = 2.0 * pi * f / static_cast<double>(fs);
        const double c1 = std::cos(w), s1 = std::sin(w), c2 = std::cos(2 * w), s2 = std::sin(2 * w);
        const double nr = b0 + b1 * c1 + b2 * c2, ni = -(b1 * s1 + b2 * s2);
        const double dr = 1.0 + a1 * c1 + a2 * c2, di = -(a1 * s1 + a2 * s2);
        return 10.0 * std::log10((nr * nr + ni * ni) / (dr * dr + di * di));
    }
};

// ---- リミッタ（先読みなし。速いアタックの 1 次の平滑＋ソフトクリップ）----
// 利得 g は、標本が膝を超えたら「膝 / 標本」へ速く（アタック 0.5 ms）、超えなければ 1 へゆっくり（リリース 100 ms）動く。
// アタックの間に残る超過分は、ソフトクリップが上限未満に収める。遅延は 0、1 標本あたり 乗算 数回と除算 1 回。
struct Limiter {
    float g = 1.0f;
    float k_att = 0.1f, k_rel = 5e-4f;
    float knee = kCeiling * kKneeRatio, ceiling = kCeiling;

    void design(uint32_t fs, float ceil_, float attack_ms = 0.5f, float release_ms = 100.0f) {
        ceiling = ceil_;
        knee = ceil_ * kKneeRatio;
        k_att = 1.0f - std::exp(-1.0f / (attack_ms * 1e-3f * static_cast<float>(fs)));
        k_rel = 1.0f - std::exp(-1.0f / (release_ms * 1e-3f * static_cast<float>(fs)));
    }
    void reset() { g = 1.0f; }
    float process(float u) {
        const float a = std::fabs(u);
        const float t = a > knee ? knee / a : 1.0f;
        g += (t - g) * (t < g ? k_att : k_rel);
        return soft_clip(u * g, knee, ceiling);
    }
};

// ---- 声の出口の処理（EQ → 利得 → リミッタ）----
class VoiceDsp {
public:
    struct Config {
        bool limiter = false;        // A: 利得の後ろにリミッタ
        bool eq = false;             // B: 5 kHz の EQ
        uint8_t eq_cut_db = kEqCutDefaultDb;  // B で削る量（dB、0〜10）。0 は EQ なしと同じ
        float gain = 1.0f;           // ソフトの利得（倍）。plan_gain の gain
        float ceiling = kCeiling;    // リミッタの上限（int16 の満点に対する割合）
        float eq_hz = kEqCenterHz;
        float eq_q = kEqQ;
    };
    struct Stats {
        uint32_t samples = 0;     // 見た標本の数
        uint32_t engaged = 0;     // リミッタの利得が 0.995 を下回っていた標本の数
        uint32_t would_clip = 0;  // 旧い鎖なら ES8311 で割れた標本の数（入力の絶対値 > would_clip_level）
        int peak_in = 0;          // 入力の絶対値の最大（int16 の値。-32768 は 32768）
        int peak_out = 0;         // 出力の絶対値の最大
    };

    // 設定を入れて、状態（EQ の遅れ・リミッタの利得）を戻す。発話の頭で呼ぶ。
    void configure(const Config &c) {
        cfg_ = c;
        eq_on_ = c.eq && c.eq_cut_db > 0;
        ceiling_ = c.ceiling;
        limiter_needed_ = true;
        fs_eq_ = fs_lim_ = 0;
        reset_state();
    }
    // リミッタの今の上限と、要るか（鎖の利得が 1 倍以下でソフトの利得も 1 倍なら、満点の入力でも割れないので要らない）。
    // 音量は発話の途中でも変わるので、ブロックごとに呼んでよい。リミッタの利得は変えない。
    void set_live(float ceiling, bool limiter_needed) {
        ceiling_ = ceiling;
        limiter_needed_ = limiter_needed;
    }
    // 何か処理をするか。しなければ process は呼ばなくてよく、PCM はビット一致で素通し
    bool active() const { return eq_on_ || cfg_.gain != 1.0f || (cfg_.limiter && limiter_needed_); }
    bool eq_on() const { return eq_on_; }
    bool limiter_on() const { return cfg_.limiter; }
    const Config &config() const { return cfg_; }
    // 無音の区間（文の間・発話の終わり）で状態だけ戻す
    void reset_state() {
        eq_.reset();
        lim_.reset();
    }

    // 入力が int16 でこれを超えるものを、旧い鎖で割れた標本として数える（0 なら数えない）。
    void set_would_clip_level(int level) { would_clip_level_ = level; }
    void reset_stats() { stats_ = Stats(); }
    const Stats &stats() const { return stats_; }

    // 何も処理せず、統計だけ取る（切のとき）。バッファは変えない。
    void observe(const int16_t *buf, size_t n) {
        for (size_t i = 0; i < n; ++i) {
            const int a = abs_i16(buf[i]);
            if (a > stats_.peak_in) stats_.peak_in = a;
            if (would_clip_level_ > 0 && a > would_clip_level_) ++stats_.would_clip;
        }
        if (stats_.peak_out < stats_.peak_in) stats_.peak_out = stats_.peak_in;
        stats_.samples += static_cast<uint32_t>(n);
    }

    // buf の n 標本を書き換える。fs が前回と違えば係数を作り直す（EQ の遅れは戻す。リミッタの利得は保つ）。
    // ブロックの境目では EQ の遅れとリミッタの利得を引き継ぐので、何回に分けて呼んでも 1 回で呼んだときと同じ出力。
    void process(int16_t *buf, size_t n, uint32_t fs) {
        if (n == 0) return;
        if (eq_on_ && fs != fs_eq_) {
            eq_.design(fs, cfg_.eq_hz, cfg_.eq_q, -static_cast<float>(cfg_.eq_cut_db));
            eq_.reset();
            fs_eq_ = fs;
        }
        const bool use_lim = cfg_.limiter && limiter_needed_;
        if (use_lim) {
            if (fs != fs_lim_) {
                lim_.design(fs, ceiling_);
                fs_lim_ = fs;
            } else {
                lim_.ceiling = ceiling_;
                lim_.knee = ceiling_ * kKneeRatio;
            }
        }
        constexpr float kInv = 1.0f / 32768.0f;
        const bool use_eq = eq_on_;
        const float gain = cfg_.gain;
        for (size_t i = 0; i < n; ++i) {
            const int in = buf[i];
            const int a_in = abs_i16(in);
            if (a_in > stats_.peak_in) stats_.peak_in = a_in;
            if (would_clip_level_ > 0 && a_in > would_clip_level_) ++stats_.would_clip;
            float x = static_cast<float>(in) * kInv;
            if (use_eq) x = eq_.process(x);
            x *= gain;
            if (use_lim) {
                x = lim_.process(x);
                if (lim_.g < 0.995f) ++stats_.engaged;
            }
            int32_t y = static_cast<int32_t>(std::lrintf(x * 32768.0f));
            if (y > 32767) y = 32767;
            if (y < -32768) y = -32768;
            buf[i] = static_cast<int16_t>(y);
            const int a_out = abs_i16(y);
            if (a_out > stats_.peak_out) stats_.peak_out = a_out;
        }
        stats_.samples += static_cast<uint32_t>(n);
    }

private:
    static int abs_i16(int v) { return v < 0 ? -v : v; }

    Config cfg_;
    bool eq_on_ = false;
    bool limiter_needed_ = true;
    float ceiling_ = kCeiling;
    uint32_t fs_eq_ = 0, fs_lim_ = 0;
    int would_clip_level_ = 0;
    PeakingEq eq_;
    Limiter lim_;
    Stats stats_;
};

}  // namespace dsp
}  // namespace nk
