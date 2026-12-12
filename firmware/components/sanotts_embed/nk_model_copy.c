// nonki_model.h の実装。model パーティションを mmap したあと、全体を PSRAM（16 B 境界）に写し、
// memcmp で照合してから、その写しで nonki_weights_open する。
// 参考: nonkiTTS-dev（旧 sanoTTS-jp-2）の esp32/main/nonki_model.c（パーティション mmap）と nonki_model_rodata.c（PSRAM への写し）。
#include "nonki_model.h"

#include <inttypes.h>
#include <stdint.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_timer.h"
#include "sdkconfig.h"

static const char *TAG = "nonki_model";

#define NONKI_MODEL_PART_LABEL   "model"
#define NONKI_MODEL_PART_SUBTYPE 0x40

static esp_partition_mmap_handle_t s_handle;
static bool s_mapped;
static void *s_copy;
static size_t s_copy_bytes;
static const void *s_image;  // 読む先（PSRAM の写し、または flash の写像）

bool nonki_model_open(nonki_weights *w) {
    const esp_partition_t *part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, NONKI_MODEL_PART_SUBTYPE, NONKI_MODEL_PART_LABEL);
    if (part == NULL) {
        ESP_LOGE(TAG, "パーティション '%s' が無い", NONKI_MODEL_PART_LABEL);
        return false;
    }
    ESP_LOGI(TAG, "model パーティション: offset 0x%08" PRIx32 " size %" PRIu32 " B",
             (uint32_t)part->address, (uint32_t)part->size);

    const void *ptr = NULL;
    esp_err_t err = esp_partition_mmap(part, 0, part->size, ESP_PARTITION_MMAP_DATA, &ptr, &s_handle);
    if (err != ESP_OK || ptr == NULL) {
        ESP_LOGE(TAG, "esp_partition_mmap 失敗: %s", esp_err_to_name(err));
        return false;
    }
    s_mapped = true;

    const size_t n = part->size;
#if !CONFIG_SPIRAM
    // PSRAM の無い機種（Cardputer）: 写さず、flash の写像をそのまま読む（16 B 境界は、写像の番地が 4 KB 境界なので満たす）。
    s_copy_bytes = n;
    nonki_status s0 = nonki_weights_open(w, ptr, n);
    if (s0 != NONKI_OK) {
        ESP_LOGE(TAG, "nonki_weights_open: %s", nonki_strerror(s0));
        return false;
    }
    s_image = ptr;
    ESP_LOGI(TAG, "重み OK（flash の写像を直接読む）: %" PRIu32 " tensors / base %p", w->n_tensors, (const void *)w->base);
    return true;
#endif
    const int64_t t0 = esp_timer_get_time();
    s_copy = heap_caps_aligned_alloc(16, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_copy) {
        ESP_LOGE(TAG, "PSRAM に %u B を確保できない", (unsigned)n);
        return false;
    }
    memcpy(s_copy, ptr, n);
    s_image = s_copy;
    s_copy_bytes = n;
    if (memcmp(s_copy, ptr, n) != 0) {
        ESP_LOGE(TAG, "PSRAM の写しが flash と一致しない");
        return false;
    }
    ESP_LOGI(TAG, "blob %u B を PSRAM (%p) に写して memcmp 一致（%.2f ms）。以後こちらを読む", (unsigned)n, s_copy,
             (double)(esp_timer_get_time() - t0) / 1000.0);

    nonki_status s = nonki_weights_open(w, s_copy, n);
    if (s != NONKI_OK) {
        ESP_LOGE(TAG, "nonki_weights_open: %s", nonki_strerror(s));
        return false;
    }
    ESP_LOGI(TAG, "重み OK: %" PRIu32 " tensors / base %p", w->n_tensors, (const void *)w->base);
    return true;
}

void nonki_model_close(void) {
    if (s_mapped) {
        esp_partition_munmap(s_handle);
        s_mapped = false;
    }
    s_image = NULL;
    if (s_copy) {
        heap_caps_free(s_copy);
        s_copy = NULL;
        s_copy_bytes = 0;
    }
}

const void *nk_model_image(size_t *partition_bytes) {
    if (partition_bytes) *partition_bytes = s_copy_bytes;
    return s_image;
}
