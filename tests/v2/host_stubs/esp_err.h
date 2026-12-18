/* Host stand-in for ESP-IDF's esp_err.h: only what amusant_board.h and the board seam code (seam 0002) use.
 * Used by tests/v2/board_rail_test.c; the real header is never on the host include path. */
#pragma once
#include <stdint.h>

typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL (-1)
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_INVALID_RESPONSE 0x104
#define ESP_ERR_TIMEOUT 0x107
#define ESP_ERR_NOT_ALLOWED 0x10E
