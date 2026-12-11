#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// DLS-222: 天気の場所の読み（かな）の上限。UTF-8 のバイト数で、NUL を含めない。BLE の SET（CTRL 0x1C）の place_len の上限と同じ。
#define NK_WEATHER_PLACE_MAX_BYTES 48

typedef struct {
    uint16_t year;
    uint8_t month;
    uint8_t day;
    uint8_t code;
    int8_t tmax;  // DLS-222: 最高気温（℃、整数。int8 の全域を受ける）
    int8_t tmin;  // DLS-222: 最低気温
} nk_weather_t;

typedef struct {
    nk_weather_t today;
    nk_weather_t tomorrow;
    // DLS-222: 2 日分の予報の場所。端末が話す読み（かな、UTF-8、NUL 終端）。2 日分と一緒に置き換わる。
    char place[NK_WEATHER_PLACE_MAX_BYTES + 1];
} nk_weather_forecast_t;

// DLS-128 / DLS-222: 同じ時計の読みで揃えた今日・明日（BLE の読み出しと返事の文の材料）。
// 未知の枠は 0 埋めで、place は今日・明日のどちらかが既知のときだけ入る（両方未知なら空）。
typedef struct {
    nk_weather_forecast_t forecast;
    bool today_known;
    bool tomorrow_known;
} nk_weather_snapshot_t;

// Start each boot without a forecast. No NVS writes are made.
void nk_weather_init(void);

// Both supported WMO codes and consecutive Tokyo dates must be valid.
// DLS-222: the place must be non-empty, NUL-terminated within place[] with only zeros after the NUL, at most
// NK_WEATHER_PLACE_MAX_BYTES bytes of well-formed UTF-8 without control characters. Temperatures take any int8.
// Either both days and the place replace the previous forecast or none of it does (DLS-127).
bool nk_weather_set_forecast(const nk_weather_forecast_t *forecast);

// Returns false when nothing was received, the clock is unsynced, or the
// stored date has expired. The caller's output is untouched on false.
bool nk_weather_get_today(nk_weather_t *out);
bool nk_weather_get_tomorrow(nk_weather_t *out);

// Read both slots against one clock snapshot, for a coherent BLE state reply and the spoken reply.
// `out` is zeroed first; it must be non-null.
void nk_weather_get_current(nk_weather_snapshot_t *out);

// DLS-222: BLE の天気の形（firmware/main/wire_format.h）のバイト列との変換。BLE から切り離してホストで試験できるようここに置く。
// どれも先頭の opcode（CTRL 0x1C / STATUS 0x97 / 0x98 の 1 バイト目）を除いた中身で、opcode は呼び出し側が付け外しする。
// 1 日分は 7 バイト: year:u16 LE・month・day・code・tmax:i8・tmin:i8。
#define NK_WEATHER_DAY_BYTES 7

// CTRL 0x1C の中身: 2 日 × 7 B + [place_len:u8][place]（15 + place_len バイト）。長さがちょうどで place_len が
// 1..NK_WEATHER_PLACE_MAX_BYTES、かつ受信した place の place_len バイトの中に NUL（0x00）が 1 つも無いときだけ true を返して
// out に書く（false なら out は変えない）。NUL は末尾でも途中でも拒否する（短い場所として通ると、送った内容と違う場所が保存される）。
// 日付・コード・UTF-8・制御文字の検査は nk_weather_set_forecast が行う。
bool nk_weather_decode_set(const uint8_t *body, size_t length, nk_weather_forecast_t *out);

// STATUS 0x97 の中身: [esp_err_t:u32 LE] + 2 日 × 7 B + [place_len:u8][place]。err が 0 で forecast があれば受理した内容そのまま
// （19 + place_len バイト）、そうでなければ日付以降がすべて 0 で place_len = 0（19 バイト）。書いた長さを返す（capacity が足りなければ 0）。
size_t nk_weather_encode_result(int32_t err, const nk_weather_forecast_t *forecast, uint8_t *out, size_t capacity);

// STATUS 0x98 の中身: 2 日 × ([known:u8] + 7 B) + [place_len:u8][place]（17 + place_len バイト）。未知の日は known = 0 で 7 B も 0。
// 今日・明日のどちらも未知なら place_len = 0。書いた長さを返す（capacity が足りなければ 0）。
size_t nk_weather_encode_state(const nk_weather_snapshot_t *snapshot, uint8_t *out, size_t capacity);

// DLS-222: 天気コード（WMO）の名詞形。返事の文は「くもり」「強い雨」のように名詞で組み立てる（旧 description の「なの」なし）。
// 対応していないコードは NULL。nk_weather_set_forecast が受けるコードはこの表と同じ。
// DLS-227: 晴れ・おおむね晴れは平仮名で書く。文中の「晴れ」を漢字で書くと抑揚が下上（平板）にならない（読み＝音素は同じ）。
// 「晴れとくもり」は漢字のままで下上になるので変えない。画面の表示用の表（webui の WEATHER_CODES）は声に関係しないので漢字のまま。
static inline const char *nk_weather_code_name(uint8_t code)
{
    switch (code) {
        case 0: return "はれ";
        case 1: return "おおむねはれ";
        case 2: return "晴れとくもり";
        case 3: return "くもり";
        case 45: case 48: return "霧";
        case 51: case 53: case 55: return "霧雨";
        case 56: case 57: return "凍る霧雨";
        case 61: return "小雨";
        case 63: return "雨";
        case 65: return "強い雨";
        case 66: case 67: return "凍る雨";
        case 71: return "小雪";
        case 73: return "雪";
        case 75: return "強い雪";
        case 77: return "雪粒";
        case 80: case 81: case 82: return "にわか雨";
        case 85: case 86: return "にわか雪";
        case 95: return "雷雨";
        case 96: case 99: return "雷雨とひょう";
        default: return 0;
    }
}

// DLS-311: 英語の声の端末の天気の名前（コードの組は nk_weather_code_name と同じ。どちらかが null なら両方 null）
static inline const char *nk_weather_code_name_en(uint8_t code)
{
    switch (code) {
        case 0: return "clear";
        case 1: return "mostly clear";
        case 2: return "partly cloudy";
        case 3: return "cloudy";
        case 45: case 48: return "foggy";
        case 51: case 53: case 55: return "drizzle";
        case 56: case 57: return "freezing drizzle";
        case 61: return "light rain";
        case 63: return "rain";
        case 65: return "heavy rain";
        case 66: case 67: return "freezing rain";
        case 71: return "light snow";
        case 73: return "snow";
        case 75: return "heavy snow";
        case 77: return "snow grains";
        case 80: case 81: case 82: return "rain showers";
        case 85: case 86: return "snow showers";
        case 95: return "thunderstorms";
        case 96: case 99: return "thunderstorms with hail";
        default: return 0;
    }
}

#ifdef __cplusplus
}
#endif
