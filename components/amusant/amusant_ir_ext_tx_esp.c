/*
 * Amusant v2: ESP-IDF pin operations of the external emitter gate (GPIO9 output, the RMT TX signal read-back).
 * Compiled only with CONFIG_AMUSANT_IR_EXT_TX (components/amusant/CMakeLists.txt). See amusant_ir_ext_tx.h and design.md 8.4.
 *
 * ESP-IDF v6.0.3 facts this relies on (read in C:\esp\v6.0.3\esp-idf\components):
 *   - rmt_new_tx_channel routes its pad with gpio_func_sel + esp_rom_gpio_connect_out_signal(gpio, tx_sig, invert_out, false)
 *     (esp_driver_rmt/src/rmt_tx.c); tx_sig is RMT_SIG_OUT0_IDX..RMT_SIG_OUT3_IDX = 81..84 on the ESP32-S3 (gpio_sig_map.h).
 *   - gpio_get_io_config(gpio, &cfg).sig_out is the func_out_sel of the pad on the S3 (esp_hal_gpio/esp32s3 gpio_ll.h), so it
 *     reads back the signal the driver just connected.
 *   - esp_rom_gpio_connect_out_signal(gpio, SIG_GPIO_OUT_IDX = 256, ...) disconnects the pad from every peripheral so that only the
 *     GPIO driver controls its level (esp_rom/include/esp_rom_gpio.h).
 */
#include "amusant_ir_ext_tx_esp.h"

#include "amusant_ir_esp.h"
#include "amusant_ir_ext_tx.h"
#include "driver/gpio.h"
#include "esp_rom_gpio.h"
#include "soc/gpio_sig_map.h"

amusant_status_t amusant_ir_ext_tx_esp_pin_low(void *ctx, int gpio)
{
    (void)ctx;
    if (gpio != AMUSANT_IR_EXT_TX_GPIO) {
        return AMUSANT_INVALID; /* the one pin of the gate, nothing else */
    }
    if (gpio_set_level((gpio_num_t)gpio, 0) != ESP_OK) { /* the latch is low before the pad becomes an output */
        return AMUSANT_IO_ERROR;
    }
    esp_rom_gpio_connect_out_signal((uint32_t)gpio, SIG_GPIO_OUT_IDX, false, false);
    const gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << gpio,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    return gpio_config(&cfg) == ESP_OK ? AMUSANT_OK : AMUSANT_IO_ERROR;
}

amusant_status_t amusant_ir_ext_tx_esp_tx_signal(void *ctx, int *sig)
{
    (void)ctx;
    gpio_io_config_t c;
    if (!sig || gpio_get_io_config((gpio_num_t)AMUSANT_IR_TX_GPIO, &c) != ESP_OK) {
        return AMUSANT_IO_ERROR;
    }
    *sig = (int)c.sig_out;
    return AMUSANT_OK;
}

amusant_status_t amusant_ir_ext_tx_esp_pin_connect(void *ctx, int gpio, int sig)
{
    (void)ctx;
    if (gpio != AMUSANT_IR_EXT_TX_GPIO) {
        return AMUSANT_INVALID;
    }
    esp_rom_gpio_connect_out_signal((uint32_t)gpio, (uint32_t)sig, false, false);
    return AMUSANT_OK;
}
