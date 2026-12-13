// Linux: nonki_dict.c は CONFIG_SPI_FLASH_ROM_IMPL のときだけ esp_mmu_map を使う。ここでは型だけ
#pragma once
#include <stdint.h>
typedef uint32_t esp_paddr_t;
