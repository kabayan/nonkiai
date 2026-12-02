#include "sg90_servo.h"

#include <stdbool.h>

#include "driver/gpio.h"
#include "esp_log.h"

// IDF 5.4 の LEDC / RMT は、使う GPIO を「予約」して、すでに予約されていると "GPIO n is not usable, maybe conflict with others" と警告する。
// Grove の GPIO2 は外付け IR の RMT チャネルが起動時から予約しているので、LEDC へ渡す前に予約を外し、放すときも外す
// （RMT が GPIO2 をつなぎ直すとき rmt_tx_switch_gpio が予約し直す）。内部 API なので、無ければ何もしない（警告が 1 行出るだけ）。
#if defined(__has_include)
#if __has_include("esp_private/esp_gpio_reserve.h")
#include "esp_private/esp_gpio_reserve.h"
#define SG90_HAVE_GPIO_RESERVE 1
#endif
#endif

static const char *const kTag = "sg90";

#define SG90_FREQ_HZ 50
#define SG90_PERIOD_US 20000
#define SG90_DUTY_BITS LEDC_TIMER_14_BIT

static sg90_servo_config_t s_cfg;
static bool s_ready = false;
static uint8_t s_angle = 0;

uint32_t sg90_servo_pulse_us(const sg90_servo_config_t *cfg, uint8_t deg)
{
    if (deg > 180) deg = 180;
    const uint32_t span = (uint32_t)(cfg->max_pulse_us - cfg->min_pulse_us);
    return cfg->min_pulse_us + (span * deg + 90) / 180;
}

static uint32_t duty_for(uint8_t deg)
{
    const uint32_t full = 1u << SG90_DUTY_BITS;
    return (sg90_servo_pulse_us(&s_cfg, deg) * full + SG90_PERIOD_US / 2) / SG90_PERIOD_US;
}

static void revoke_gpio_reservation(int gpio)
{
#ifdef SG90_HAVE_GPIO_RESERVE
    esp_gpio_revoke(1ULL << gpio);
#else
    (void)gpio;
#endif
}

esp_err_t sg90_servo_init(const sg90_servo_config_t *cfg, uint8_t initial_deg)
{
    if (s_ready) return ESP_ERR_INVALID_STATE;
    s_cfg = *cfg;
    if (initial_deg > 180) initial_deg = 180;

    const ledc_timer_config_t timer = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = SG90_DUTY_BITS,
        .timer_num = s_cfg.timer,
        .freq_hz = SG90_FREQ_HZ,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    esp_err_t err = ledc_timer_config(&timer);
    if (err != ESP_OK) {
        ESP_LOGE(kTag, "ledc_timer_config: %s", esp_err_to_name(err));
        return err;
    }

    revoke_gpio_reservation(s_cfg.gpio);
    const ledc_channel_config_t ch = {
        .gpio_num = s_cfg.gpio,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = s_cfg.channel,
        .intr_type = LEDC_INTR_DISABLE,
        .timer_sel = s_cfg.timer,
        .duty = duty_for(initial_deg),
        .hpoint = 0,
    };
    err = ledc_channel_config(&ch);
    if (err != ESP_OK) {
        ESP_LOGE(kTag, "ledc_channel_config: %s", esp_err_to_name(err));
        // パッドを触る前に失敗した形に戻す（普通の GPIO の出力 0）。
        gpio_set_level((gpio_num_t)s_cfg.gpio, 0);
        gpio_set_direction((gpio_num_t)s_cfg.gpio, GPIO_MODE_OUTPUT);
        return err;
    }
    s_angle = initial_deg;
    s_ready = true;
    ESP_LOGI(kTag, "servo on GPIO%d, %u-%u us, start %u deg",
             s_cfg.gpio, s_cfg.min_pulse_us, s_cfg.max_pulse_us, initial_deg);
    return ESP_OK;
}

esp_err_t sg90_servo_set_angle(uint8_t deg)
{
    if (!s_ready) return ESP_ERR_INVALID_STATE;
    if (deg > 180) deg = 180;
    esp_err_t err = ledc_set_duty(LEDC_LOW_SPEED_MODE, s_cfg.channel, duty_for(deg));
    if (err == ESP_OK) err = ledc_update_duty(LEDC_LOW_SPEED_MODE, s_cfg.channel);
    if (err == ESP_OK) s_angle = deg;
    return err;
}

uint8_t sg90_servo_get_angle(void)
{
    return s_angle;
}

esp_err_t sg90_servo_deinit(void)
{
    if (!s_ready) return ESP_ERR_INVALID_STATE;
    // 先に PWM を止め（アイドルは LOW）、パッドを LEDC から切り離して普通の GPIO の出力 0 にする。
    // 順序はこのとおり: パッドは止める前から後まで LOW のままで、外付けの機器に余計なパルスを見せない
    // （nk_ir_init が RMT にパッドを渡す前に作る状態と同じ）。
    const esp_err_t err = ledc_stop(LEDC_LOW_SPEED_MODE, s_cfg.channel, 0);
    gpio_set_level((gpio_num_t)s_cfg.gpio, 0);
    gpio_set_direction((gpio_num_t)s_cfg.gpio, GPIO_MODE_OUTPUT);
    revoke_gpio_reservation(s_cfg.gpio);
    s_ready = false;
    ESP_LOGI(kTag, "servo off, GPIO%d released (last %u deg)", s_cfg.gpio, s_angle);
    return err;
}
