/* hw_config.c - SD card hardware configuration for RP2040 GNUBoy
 *
 * SD card wiring:
 *   MOSI -> GPIO 19 (SPI0_TX)
 *   MISO -> GPIO 20 (SPI0_RX)
 *   CS   -> GPIO 21 (SPI0_CSn)
 *   CLK  -> GPIO 22 (SPI0_SCK)
 */
#include "hw_config.h"
#include "ff.h"
#include "diskio.h"

static spi_t spis[] = {
    {
        .hw_inst   = spi0,
        .mosi_gpio = 19,
        .miso_gpio = 20,
        .sck_gpio  = 22,
        .baud_rate = 33000 * 1000,  /* 33 MHz – tested at 250 MHz sysclk; revert to 25000 if SD errors appear */
    }
};

static sd_card_t sd_cards[] = {
    {
        .pcName          = "0:",
        .spi             = &spis[0],
        .ss_gpio         = 21,
        .use_card_detect = false,
    }
};

size_t sd_get_num() { return count_of(sd_cards); }
sd_card_t *sd_get_by_num(size_t num) {
    if (num < sd_get_num()) return &sd_cards[num];
    return NULL;
}

size_t spi_get_num() { return count_of(spis); }
spi_t *spi_get_by_num(size_t num) {
    if (num < spi_get_num()) return &spis[num];
    return NULL;
}
