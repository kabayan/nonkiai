// Linux: firmware の TTS が使う mbedtls 3 の SHA-256 の API だけを持つ（shim/sha256.c）。
// 外の mbedtls は版で API が違う（2.x は mbedtls_sha256() が void を返す）ので使わない
#pragma once
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    uint32_t state[8];
    uint64_t total;          // 入れたバイト数
    unsigned char buf[64];
    size_t used;
} mbedtls_sha256_context;
void mbedtls_sha256_init(mbedtls_sha256_context *ctx);
void mbedtls_sha256_free(mbedtls_sha256_context *ctx);
int mbedtls_sha256_starts(mbedtls_sha256_context *ctx, int is224);   // is224 は 0 だけ（SHA-224 は使わない）
int mbedtls_sha256_update(mbedtls_sha256_context *ctx, const unsigned char *input, size_t ilen);
int mbedtls_sha256_finish(mbedtls_sha256_context *ctx, unsigned char output[32]);
int mbedtls_sha256(const unsigned char *input, size_t ilen, unsigned char output[32], int is224);
#ifdef __cplusplus
}
#endif
