// Cardputer Zero（Linux）の ESP-IDF の代わり: 区画（ファイルの mmap）・エラー名・CRC
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include "esp_crc.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_partition.h"

#define MAX_PARTS 8
#define MAX_MAPS 16
static esp_partition_t s_parts[MAX_PARTS];
static int s_nparts;
static struct { void *base; size_t len; } s_maps[MAX_MAPS];

static const char *data_dir(void) {
    const char *d = getenv("NONKIAI_DATA");
    return d && *d ? d : "/usr/share/nonkiai";
}

const esp_partition_t *esp_partition_find_first(esp_partition_type_t type, esp_partition_subtype_t subtype, const char *label) {
    if (!label) return NULL;
    for (int i = 0; i < s_nparts; ++i)
        if (strcmp(s_parts[i].label, label) == 0) return &s_parts[i];
    if (s_nparts >= MAX_PARTS) return NULL;
    char path[512];
    snprintf(path, sizeof path, "%s/%s.bin", data_dir(), label);
    const int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) { ESP_LOGW("shim", "区画 %s のファイル %s が無い", label, path); return NULL; }
    struct stat st;
    if (fstat(fd, &st) != 0) { close(fd); return NULL; }
    esp_partition_t *p = &s_parts[s_nparts++];
    memset(p, 0, sizeof *p);
    p->type = type;
    p->subtype = subtype;
    p->address = 0x1000000u * (uint32_t)s_nparts;   // 区画ごとに重ならない見かけの番地（ログに出るだけ）
    p->size = (uint32_t)st.st_size;
    p->erase_size = 4096;
    snprintf(p->label, sizeof p->label, "%s", label);
    p->fd = fd;
    return p;
}

esp_err_t esp_partition_mmap(const esp_partition_t *part, size_t offset, size_t size, esp_partition_mmap_memory_t memory,
                             const void **out_ptr, esp_partition_mmap_handle_t *out_handle) {
    (void)memory;
    if (!part || !out_ptr || offset + size > part->size) return ESP_ERR_INVALID_ARG;
    const long pg = sysconf(_SC_PAGESIZE);
    const size_t start = offset / (size_t)pg * (size_t)pg;
    const size_t len = size + (offset - start);
    void *base = mmap(NULL, len, PROT_READ, MAP_SHARED, part->fd, (off_t)start);
    if (base == MAP_FAILED) { ESP_LOGE("shim", "mmap %s: %s", part->label, strerror(errno)); return ESP_FAIL; }
    for (int i = 0; i < MAX_MAPS; ++i) {
        if (s_maps[i].base == NULL) {
            s_maps[i].base = base;
            s_maps[i].len = len;
            if (out_handle) *out_handle = (esp_partition_mmap_handle_t)i;
            *out_ptr = (const uint8_t *)base + (offset - start);
            return ESP_OK;
        }
    }
    munmap(base, len);
    return ESP_ERR_NO_MEM;
}

void esp_partition_munmap(esp_partition_mmap_handle_t h) {
    if (h >= MAX_MAPS || s_maps[h].base == NULL) return;
    munmap(s_maps[h].base, s_maps[h].len);
    s_maps[h].base = NULL;
}

esp_err_t esp_partition_read(const esp_partition_t *part, size_t off, void *dst, size_t n) {
    if (!part || off + n > part->size) return ESP_ERR_INVALID_ARG;
    return pread(part->fd, dst, n, (off_t)off) == (ssize_t)n ? ESP_OK : ESP_FAIL;
}

const char *esp_err_to_name(esp_err_t code) {
    switch (code) {
    case ESP_OK: return "ESP_OK";
    case ESP_FAIL: return "ESP_FAIL";
    case ESP_ERR_NO_MEM: return "ESP_ERR_NO_MEM";
    case ESP_ERR_INVALID_ARG: return "ESP_ERR_INVALID_ARG";
    case ESP_ERR_INVALID_STATE: return "ESP_ERR_INVALID_STATE";
    case ESP_ERR_INVALID_SIZE: return "ESP_ERR_INVALID_SIZE";
    case ESP_ERR_NOT_FOUND: return "ESP_ERR_NOT_FOUND";
    case ESP_ERR_NOT_SUPPORTED: return "ESP_ERR_NOT_SUPPORTED";
    case ESP_ERR_INVALID_VERSION: return "ESP_ERR_INVALID_VERSION";
    case ESP_ERR_NVS_NOT_FOUND: return "ESP_ERR_NVS_NOT_FOUND";
    default: return "ESP_ERR_?";
    }
}

// zlib と同じ CRC-32（ESP の ROM の crc32_le と同じ値: 初期値と出力を反転）
uint32_t esp_crc32_le(uint32_t crc, const uint8_t *buf, uint32_t len) {
    crc = ~crc;
    for (uint32_t i = 0; i < len; ++i) {
        crc ^= buf[i];
        for (int k = 0; k < 8; ++k) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}
