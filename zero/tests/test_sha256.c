// shim/sha256.c の試験（FIPS 180-4 の例と、ブロックの境目をまたぐ長さ）
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "mbedtls/sha256.h"

static void hex(const unsigned char *d, char *out) { for (int i = 0; i < 32; ++i) sprintf(out + 2 * i, "%02x", d[i]); }

static void check(const char *msg, size_t n, const char *want) {
    unsigned char d[32];
    char h[65];
    assert(mbedtls_sha256((const unsigned char *)msg, n, d, 0) == 0);
    hex(d, h);
    if (strcmp(h, want) != 0) { fprintf(stderr, "got %s\nwant %s\n", h, want); assert(0); }
}

int main(void) {
    check("", 0, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    check("abc", 3, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    check("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56,
          "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    // 100 万個の 'a' を 1 バイトずつ足す（足し方で答えが変わらないこと）
    mbedtls_sha256_context c;
    unsigned char d[32];
    char h[65];
    mbedtls_sha256_init(&c);
    mbedtls_sha256_starts(&c, 0);
    for (int i = 0; i < 1000000; ++i) mbedtls_sha256_update(&c, (const unsigned char *)"a", 1);
    mbedtls_sha256_finish(&c, d);
    hex(d, h);
    assert(strcmp(h, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0") == 0);
    puts("ok");
    return 0;
}
