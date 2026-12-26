// Raw I/Q capture on the ESP32-S3. Condensed from ESP-SDR's main/targets/esp32s3/receiver.c
// (github.com/ESPARGOS/esp-sdr, GPL-3.0-or-later); the files in esp-sdr/ are unmodified copies.
#include "radio.h"
#include "esp_event.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "heap_memory_layout.h"
#include "soc/soc.h"
#include "rx_bandwidth.h"
#include "rx_lo.h"
#include "rx_recalibration.h"

// The receiver's dump engine writes to this 64 KB SRAM bank.
#define BANK        0x3fcd0000
#define BANK_OWNER  0x600c101c
#define DUMP_CTRL   0x60033d5c      // [14:0] samples, 18 done, 19 trigger, 31 enable
#define DUMP_LANES  0x60033d90
#define UNWRITTEN   0xa5a0055au
#define BANDWIDTH   40              // MHz
SOC_RESERVE_MEMORY_REGION(BANK, BANK + 0x10000, rf_dump);

extern void stop_tx_tone(unsigned);
extern void rom_pbus_workmode(void);
extern void rom_pbus_xpd_rx_on(unsigned);
extern void rom_pbus_xpd_tx_off(void);
extern void rom_set_rxclk_en(unsigned);
extern void set_chanfreq(unsigned, unsigned);
extern void set_rf_freq_offset(unsigned, unsigned, int);
extern bool rx_gain_verified_apply(bool manual, unsigned index);

// Required by the RF test archive.
int cmd_parse(char *cmd, char *name, int *argc, char **argv) { return -1; }

static unsigned filter_saved[2];

void radio_init(void)
{
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_NULL));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));
    ESP_ERROR_CHECK(esp_wifi_set_promiscuous(true));
    ESP_ERROR_CHECK(esp_wifi_set_channel(1, WIFI_SECOND_CHAN_NONE));
}

bool radio_tune(unsigned mhz, unsigned gain)
{
    rx_recalibrate(mhz);
    rx_lo_select(false);
    set_chanfreq(2412, 0);
    set_rf_freq_offset(0, mhz, 0);
    stop_tx_tone(1);
    rom_pbus_workmode();
    rom_pbus_xpd_tx_off();
    rom_pbus_xpd_rx_on(1);
    rom_set_rxclk_en(1);
    esp_rom_delay_us(3000);

    unsigned max = (REG_READ(0x6001c02c) >> 8) & 127;       // highest calibrated gain
    if (max > GAIN_MAX) max = 0;
    bool ok = rx_gain_verified_apply(true, gain < max ? gain : max);

    for (int i = 0; i < 2; i++) {
        filter_saved[i] = rom_chip_i2c_readReg(0x67, 0, 4 + i);
        rom_chip_i2c_writeReg(0x67, 0, 4 + i, (filter_saved[i] & ~63u) | rx_bandwidth_dcap(BANDWIDTH));
    }
    return ok;
}

bool radio_done(void)
{
    for (int i = 0; i < 2; i++)
        rom_chip_i2c_writeReg(0x67, 0, 4 + i, filter_saved[i]);
    return !rx_recalibration_stale();
}

const uint32_t *radio_capture(unsigned n)
{
    volatile uint32_t *iq = (volatile uint32_t *)BANK;
    iq[0] = iq[n - 1] = UNWRITTEN;
    uint32_t owner = REG_READ(BANK_OWNER), ctrl = 1u << 31 | n;
    int64_t start = esp_timer_get_time();
    REG_WRITE(DUMP_CTRL, 0);
    REG_WRITE(DUMP_LANES, 0 | 1 << 6 | 2 << 12 | 3 << 18);
    REG_WRITE(BANK_OWNER, (owner & ~15u) | 4);
    REG_WRITE(DUMP_CTRL, ctrl);
    REG_WRITE(DUMP_CTRL, ctrl | 1u << 19);
    REG_WRITE(DUMP_CTRL, ctrl);
    bool done;
    do
        done = REG_READ(DUMP_CTRL) >> 18 & 1;
    while (!done && esp_timer_get_time() - start < 20000);
    REG_WRITE(DUMP_CTRL, 0);
    REG_WRITE(BANK_OWNER, owner);
    if (!done || iq[0] == UNWRITTEN || iq[n - 1] == UNWRITTEN)
        return NULL;
    return (const uint32_t *)BANK;
}
