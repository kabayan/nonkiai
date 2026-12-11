// 英語の前処理のつなぎ（DLS-305）。見出しの形は tools/make_en_dict_region.py の docstring と同じ。
#include "nk_en_front.h"

#include <inttypes.h>
#include <string.h>

#include "sdkconfig.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_partition.h"
#include "esp_timer.h"
#include "mbedtls/sha256.h"

#include "en_front.h"

// en_front.c は EN_FRONT_WORK_EXTERN（CMakeLists.txt）で、G2P の作業領域を .bss に置かずに受け取る（nonkiai-dev の DLS-305 で足し、上流 nonkiTTS-dev 08e5b1d に入った）。
// 08e5b1d より古い版へ写し直してこの変更が消えると、en_front_set_work が無くてリンクが止まる（黙って内部 SRAM の
// 静的領域 8,488 B が戻らないように）。
#ifndef EN_FRONT_WORK_EXTERN
#error "en_front.c を EN_FRONT_WORK_EXTERN で組むこと（内部 SRAM の .bss を取らない。DLS-305）"
#endif

// nonki_dict.c と同じ区画（ラベル dict・subtype 0x41）を同じ貼り方で開く。ROM の spi_flash_mmap が選ばれる構成では
// nonki_dict.c が esp_mmu_map に切り替えるが、AtomS3R・StackChan の sdkconfig はどちらも ROM_IMPL を使わない。
// その構成に変えるなら、ここも esp_mmu_map にそろえる（両方の実装を混ぜると vaddr の割り当てがぶつかる。nonki_dict.c の冒頭）。
#if defined(CONFIG_SPI_FLASH_ROM_IMPL) && CONFIG_SPI_FLASH_ROM_IMPL
#error "nk_en_front.c は esp_partition_mmap で dict 区画を貼る。CONFIG_SPI_FLASH_ROM_IMPL=y なら esp_mmu_map にそろえること"
#endif

#define NK_EN_HDR 128u
#define NK_EN_VERSION 1u

static const char *TAG = "nk_en_front";
static en_dict_t s_dict;
static en_g2p_t s_g2p;
static bool s_ok;
static esp_partition_mmap_handle_t s_handle;

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

// 見出しの at（辞書 8 / G2P 48）の位置・長さ・SHA-256 を照らし、blob の先頭と長さを返す
static bool part_blob(const uint8_t *img, size_t part, unsigned at, const char *name, const uint8_t **blob, size_t *n) {
    const uint32_t off = rd32(img + at), len = rd32(img + at + 4);
    if (off < NK_EN_HDR || (off & 15u) || len == 0 || off > part || len > part - off) {
        ESP_LOGE(TAG, "%s の位置 %" PRIu32 " / 長さ %" PRIu32 " が区画 %u B の外", name, off, len, (unsigned)part);
        return false;
    }
    uint8_t dig[32];
    const int64_t t0 = esp_timer_get_time();
    if (mbedtls_sha256(img + off, len, dig, 0) != 0) { ESP_LOGE(TAG, "%s の SHA-256 を計算できない", name); return false; }
    if (memcmp(dig, img + at + 8, 32) != 0) {
        ESP_LOGE(TAG, "%s の SHA-256 が見出しと合わない（焼き損ね・壊れ）", name);
        return false;
    }
    ESP_LOGI(TAG, "%s %" PRIu32 " B の SHA-256 一致（%.0f ms）: %02x%02x%02x%02x…", name, len,
             (double)(esp_timer_get_time() - t0) / 1000.0, dig[0], dig[1], dig[2], dig[3]);
    *blob = img + off;
    *n = len;
    return true;
}

bool nk_en_front_open(void) {
    const esp_partition_t *part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, 0x41, "dict");
    if (!part) { ESP_LOGE(TAG, "区画 dict が無い"); return false; }
    const void *ptr = NULL;
    const esp_err_t err = esp_partition_mmap(part, 0, part->size, ESP_PARTITION_MMAP_DATA, &ptr, &s_handle);
    if (err != ESP_OK || !ptr) { ESP_LOGE(TAG, "esp_partition_mmap 失敗: %s", esp_err_to_name(err)); return false; }
    const uint8_t *img = (const uint8_t *)ptr;
    bool ok = false;
    // G2P の作業領域は PSRAM（内部 SRAM の空きは StackChan の歌の後で数 KB しか残らない。DLS-302 の原本）。英語の声のときだけ取る
    float *work = (float *)heap_caps_aligned_alloc(16, sizeof(float) * EN_FRONT_WORK_FLOATS, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!work) {
        ESP_LOGE(TAG, "G2P の作業領域 %u B を PSRAM に取れない", (unsigned)(sizeof(float) * EN_FRONT_WORK_FLOATS));
        esp_partition_munmap(s_handle);
        return false;
    }
    if (memcmp(img, "NKEN", 4) != 0) {
        ESP_LOGE(TAG, "dict 区画の先頭が NKEN でない（%.4s）。英語の重みには英語の dict 区画（tools/make_en_dict_region.py）を書く。"
                      "日本語の辞書（K1D1）のままでは英文を読めない", memcmp(img, "K1D1", 4) == 0 ? "K1D1" : "?");
    } else if (rd16(img + 4) != NK_EN_VERSION || rd16(img + 6) != NK_EN_HDR) {
        ESP_LOGE(TAG, "英語の dict 区画の版 %u / 見出し %u B がこのファームに合わない", rd16(img + 4), rd16(img + 6));
    } else {
        const uint8_t *db = NULL, *gb = NULL;
        size_t dn = 0, gn = 0;
        if (part_blob(img, part->size, 8, "辞書", &db, &dn) && part_blob(img, part->size, 48, "G2P", &gb, &gn)) {
            const int dr = en_dict_open(&s_dict, db, dn), gr = en_g2p_open(&s_g2p, gb, gn);
            if (dr != EN_FRONT_OK || gr != EN_FRONT_OK) {
                ESP_LOGE(TAG, "en_dict_open=%d / en_g2p_open=%d（blob の形が違う）", dr, gr);
            } else {
                ESP_LOGI(TAG, "英語の前処理 OK: 辞書 %" PRIu32 " 語・G2P 隠れ %d（区画 %u B）", s_dict.n_words, s_g2p.hid,
                         (unsigned)part->size);
                en_front_set_work(work);
                ok = true;
            }
        }
    }
    if (!ok) {
        heap_caps_free(work);
        esp_partition_munmap(s_handle);
    }
    s_ok = ok;
    return ok;
}

int nk_en_front_to_ids(const char *text, size_t n, int32_t *ids, int32_t cap, int32_t *n_ids, int *n_g2p) {
    if (!s_ok) return EN_FRONT_ERR_ARG;
    return (int)en_text_to_ids(&s_dict, &s_g2p, text, n, ids, cap, n_ids, n_g2p);
}
