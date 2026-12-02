#include "device_weather.h"

#include <string.h>
#include <time.h>

#include "device_clock.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"

namespace {
portMUX_TYPE s_weather_lock = portMUX_INITIALIZER_UNLOCKED;
nk_weather_forecast_t s_forecast = {};
bool s_known = false;

bool valid_date(uint16_t year, uint8_t month, uint8_t day)
{
    if (year < 2000 || year > 2099 || month < 1 || month > 12) return false;
    static const uint8_t days[] = {0, 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const bool leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
    const uint8_t last_day = days[month] + (month == 2 && leap ? 1 : 0);
    return day >= 1 && day <= last_day;
}

bool tokyo_date(int64_t utc_ms, uint8_t days_ahead, uint16_t *year, uint8_t *month, uint8_t *day)
{
    if (utc_ms < 0) return false;
    const time_t tokyo_seconds = static_cast<time_t>(utc_ms / 1000 + 9 * 60 * 60 +
                                                       static_cast<int64_t>(days_ahead) * 24 * 60 * 60);
    struct tm date;
    if (gmtime_r(&tokyo_seconds, &date) == nullptr) return false;
    *year = static_cast<uint16_t>(date.tm_year + 1900);
    *month = static_cast<uint8_t>(date.tm_mon + 1);
    *day = static_cast<uint8_t>(date.tm_mday);
    return true;
}

bool matches_date(const nk_weather_t &weather, int64_t utc_ms, uint8_t days_ahead)
{
    uint16_t year;
    uint8_t month, day;
    return tokyo_date(utc_ms, days_ahead, &year, &month, &day) &&
           weather.year == year && weather.month == month && weather.day == day;
}

// DLS-222: 場所の読みの検査用。正しい UTF-8（過長表現・サロゲート・U+10FFFF 超・途切れを拒否）で、制御文字（U+0000..U+001F、
// U+007F..U+009F）を含まない。端末はこの文字列をそのまま声の合成に渡すので、読めない並びは受け付けない。
bool well_formed_text(const uint8_t *bytes, size_t length)
{
    size_t i = 0;
    while (i < length) {
        const uint8_t lead = bytes[i];
        uint32_t code_point;
        size_t size;
        if (lead < 0x80) { code_point = lead; size = 1; }
        else if (lead >= 0xC2 && lead <= 0xDF) { code_point = lead & 0x1F; size = 2; }
        else if (lead >= 0xE0 && lead <= 0xEF) { code_point = lead & 0x0F; size = 3; }
        else if (lead >= 0xF0 && lead <= 0xF4) { code_point = lead & 0x07; size = 4; }
        else return false;
        if (length - i < size) return false;
        for (size_t k = 1; k < size; ++k) {
            if ((bytes[i + k] & 0xC0) != 0x80) return false;
            code_point = (code_point << 6) | (bytes[i + k] & 0x3F);
        }
        if ((size == 3 && code_point < 0x800) || (size == 4 && code_point < 0x10000) ||
            code_point > 0x10FFFF || (code_point >= 0xD800 && code_point <= 0xDFFF)) return false;
        if (code_point < 0x20 || (code_point >= 0x7F && code_point <= 0x9F)) return false;
        i += size;
    }
    return true;
}

// 場所の読みの検査。空・NUL が配列の中に無い・NUL の後ろに 0 以外が残る（途中に NUL がある）・不正な文字列なら false。
// 配列は NK_WEATHER_PLACE_MAX_BYTES + 1 バイトなので、NUL が配列の中にあれば上限（48 バイト）を超えない。
bool valid_place(const char (&place)[NK_WEATHER_PLACE_MAX_BYTES + 1])
{
    const void *end = memchr(place, '\0', sizeof(place));
    if (end == nullptr) return false;
    const size_t length = static_cast<size_t>(static_cast<const char *>(end) - place);
    if (length == 0 || length > NK_WEATHER_PLACE_MAX_BYTES) return false;
    for (size_t i = length; i < sizeof(place); ++i) {
        if (place[i] != '\0') return false;
    }
    return well_formed_text(reinterpret_cast<const uint8_t *>(place), length);
}

bool get_day(uint8_t days_ahead, nk_weather_t *out)
{
    if (out == nullptr) return false;
    nk_weather_snapshot_t current;
    nk_weather_get_current(&current);
    if (days_ahead == 0 && !current.today_known) return false;
    if (days_ahead == 1 && !current.tomorrow_known) return false;
    *out = days_ahead == 0 ? current.forecast.today : current.forecast.tomorrow;
    return true;
}
}  // namespace

void nk_weather_init(void)
{
    portENTER_CRITICAL(&s_weather_lock);
    s_forecast = {};
    s_known = false;
    portEXIT_CRITICAL(&s_weather_lock);
}

bool nk_weather_set_forecast(const nk_weather_forecast_t *forecast)
{
    const int64_t utc_ms = nk_clock_now_utc_ms();
    if (forecast == nullptr ||
        !valid_date(forecast->today.year, forecast->today.month, forecast->today.day) ||
        !valid_date(forecast->tomorrow.year, forecast->tomorrow.month, forecast->tomorrow.day) ||
        nk_weather_code_name(forecast->today.code) == nullptr ||
        nk_weather_code_name(forecast->tomorrow.code) == nullptr ||
        !matches_date(forecast->today, utc_ms, 0) ||
        !matches_date(forecast->tomorrow, utc_ms, 1)) return false;
    if (!valid_place(forecast->place)) return false;

    portENTER_CRITICAL(&s_weather_lock);
    s_forecast = *forecast;
    s_known = true;
    portEXIT_CRITICAL(&s_weather_lock);
    return true;
}

bool nk_weather_get_today(nk_weather_t *out)
{
    return get_day(0, out);
}

bool nk_weather_get_tomorrow(nk_weather_t *out) { return get_day(1, out); }

void nk_weather_get_current(nk_weather_snapshot_t *out)
{
    *out = {};
    const int64_t utc_ms = nk_clock_now_utc_ms();
    if (utc_ms < 0) return;

    nk_weather_forecast_t saved;
    bool known;
    portENTER_CRITICAL(&s_weather_lock);
    saved = s_forecast;
    known = s_known;
    portEXIT_CRITICAL(&s_weather_lock);
    if (!known) return;

    for (uint8_t offset = 0; offset <= 1; ++offset) {
        nk_weather_t *slot = offset == 0 ? &out->forecast.today : &out->forecast.tomorrow;
        bool *slot_known = offset == 0 ? &out->today_known : &out->tomorrow_known;
        if (matches_date(saved.today, utc_ms, offset)) {
            *slot = saved.today;
            *slot_known = true;
        } else if (matches_date(saved.tomorrow, utc_ms, offset)) {
            *slot = saved.tomorrow;
            *slot_known = true;
        }
    }
    // 場所は 2 日分と一緒に保存した 1 つだけ。どちらの日も期限切れなら返さない（読み出しの「未知」は全部ゼロ）。
    if (out->today_known || out->tomorrow_known) memcpy(out->forecast.place, saved.place, sizeof(out->forecast.place));
}

// ---- DLS-222: BLE の天気の形（バイト列との変換）----
namespace {
void put_day(uint8_t *out, const nk_weather_t &weather)
{
    out[0] = static_cast<uint8_t>(weather.year);
    out[1] = static_cast<uint8_t>(weather.year >> 8);
    out[2] = weather.month;
    out[3] = weather.day;
    out[4] = weather.code;
    out[5] = static_cast<uint8_t>(weather.tmax);
    out[6] = static_cast<uint8_t>(weather.tmin);
}

nk_weather_t read_day(const uint8_t *in)
{
    nk_weather_t weather = {};
    weather.year = static_cast<uint16_t>(in[0] | (in[1] << 8));
    weather.month = in[2];
    weather.day = in[3];
    weather.code = in[4];
    weather.tmax = static_cast<int8_t>(in[5]);
    weather.tmin = static_cast<int8_t>(in[6]);
    return weather;
}
}  // namespace

bool nk_weather_decode_set(const uint8_t *body, size_t length, nk_weather_forecast_t *out)
{
    constexpr size_t kPlaceLenAt = 2 * NK_WEATHER_DAY_BYTES;
    if (body == nullptr || out == nullptr || length <= kPlaceLenAt + 1) return false;
    const size_t place_len = body[kPlaceLenAt];
    if (place_len < 1 || place_len > NK_WEATHER_PLACE_MAX_BYTES || length != kPlaceLenAt + 1 + place_len) return false;
    const uint8_t *place = body + kPlaceLenAt + 1;
    // 受信した place_len バイトの中に NUL があれば、位置にかかわらず拒否する。ゼロ初期化の配列へ写してから検査すると、末尾の NUL
    // （place_len = 3 の "a\0\0"）が短い文字列「a」として通り、送った内容と違う場所が保存され、RESULT も送信内容より短くなる。
    if (memchr(place, '\0', place_len) != nullptr) return false;
    nk_weather_forecast_t forecast = {};
    forecast.today = read_day(body);
    forecast.tomorrow = read_day(body + NK_WEATHER_DAY_BYTES);
    memcpy(forecast.place, place, place_len);  // 後ろは {} の 0。中身（UTF-8・制御文字）の検査は nk_weather_set_forecast が行う
    *out = forecast;
    return true;
}

size_t nk_weather_encode_result(int32_t err, const nk_weather_forecast_t *forecast, uint8_t *out, size_t capacity)
{
    constexpr size_t kPlaceLenAt = 4 + 2 * NK_WEATHER_DAY_BYTES;
    const bool accepted = err == 0 && forecast != nullptr;
    const size_t place_len = accepted ? strnlen(forecast->place, NK_WEATHER_PLACE_MAX_BYTES) : 0;
    const size_t length = kPlaceLenAt + 1 + place_len;
    if (out == nullptr || capacity < length) return 0;
    memset(out, 0, length);
    const uint32_t code = static_cast<uint32_t>(err);
    for (size_t i = 0; i < 4; ++i) out[i] = static_cast<uint8_t>(code >> (8 * i));
    if (accepted) {
        put_day(out + 4, forecast->today);
        put_day(out + 4 + NK_WEATHER_DAY_BYTES, forecast->tomorrow);
        out[kPlaceLenAt] = static_cast<uint8_t>(place_len);
        memcpy(out + kPlaceLenAt + 1, forecast->place, place_len);
    }
    return length;
}

size_t nk_weather_encode_state(const nk_weather_snapshot_t *snapshot, uint8_t *out, size_t capacity)
{
    constexpr size_t kDayWithFlag = 1 + NK_WEATHER_DAY_BYTES;
    constexpr size_t kPlaceLenAt = 2 * kDayWithFlag;
    if (snapshot == nullptr || out == nullptr) return 0;
    const bool any_known = snapshot->today_known || snapshot->tomorrow_known;
    const size_t place_len = any_known ? strnlen(snapshot->forecast.place, NK_WEATHER_PLACE_MAX_BYTES) : 0;
    const size_t length = kPlaceLenAt + 1 + place_len;
    if (capacity < length) return 0;
    memset(out, 0, length);
    if (snapshot->today_known) {
        out[0] = 1;
        put_day(out + 1, snapshot->forecast.today);
    }
    if (snapshot->tomorrow_known) {
        out[kDayWithFlag] = 1;
        put_day(out + kDayWithFlag + 1, snapshot->forecast.tomorrow);
    }
    out[kPlaceLenAt] = static_cast<uint8_t>(place_len);
    memcpy(out + kPlaceLenAt + 1, snapshot->forecast.place, place_len);
    return length;
}
