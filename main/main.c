// 2.4 GHz spectrum analyzer and waterfall for the M5Stack Cardputer (first version).
#include <stdio.h>
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "dsps_fft2r.h"
#include "esp_check.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "radio.h"
#include "spectrum.h"
#include "view.h"

#define CAPTURES 8                  // per tuning, spread out in time to catch bursts

// ---- display ----------------------------------------------------------------

static esp_lcd_panel_handle_t lcd;
static SemaphoreHandle_t sent;

static bool on_sent(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *event, void *ctx)
{
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(sent, &woken);
    return woken;
}

static void lcd_init(void)
{
    sent = xSemaphoreCreateBinary();
    spi_bus_config_t bus = {
        .sclk_io_num = 36, .mosi_io_num = 35, .miso_io_num = -1,
        .quadwp_io_num = -1, .quadhd_io_num = -1, .max_transfer_sz = sizeof fb,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI3_HOST, &bus, SPI_DMA_CH_AUTO));
    esp_lcd_panel_io_handle_t io;
    esp_lcd_panel_io_spi_config_t spi = {
        .cs_gpio_num = 37, .dc_gpio_num = 34, .pclk_hz = 40000000,
        .trans_queue_depth = 4, .lcd_cmd_bits = 8, .lcd_param_bits = 8,
        .on_color_trans_done = on_sent,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI3_HOST, &spi, &io));
    esp_lcd_panel_dev_config_t dev = {
        .reset_gpio_num = 33, .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB, .bits_per_pixel = 16,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(io, &dev, &lcd));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(lcd));
    ESP_ERROR_CHECK(esp_lcd_panel_init(lcd));
    ESP_ERROR_CHECK(esp_lcd_panel_invert_color(lcd, true));
    ESP_ERROR_CHECK(esp_lcd_panel_swap_xy(lcd, true));
    ESP_ERROR_CHECK(esp_lcd_panel_mirror(lcd, true, false));
    ESP_ERROR_CHECK(esp_lcd_panel_set_gap(lcd, 40, 53));
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(lcd, true));
}

// Returns when the frame is out: harmonics of the 40 MHz display clock fall at 2400, 2440 and
// 2480 MHz, so it must not run during a capture.
static void show(const char *right)
{
    view_draw(right);
    ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(lcd, 0, 0, W, H, fb));
    xSemaphoreTake(sent, portMAX_DELAY);
}

// ---- keyboard: 4 rows of 14 keys behind a 74HC138 ---------------------------

static const char keymap[4][15] = {
    "`1234567890-=\b",
    "\tqwertyuiop[]\\",
    "\1\1asdfghjkl;'\n",
    "\1\1\1zxcvbnm,./ ",
};
static const int key_out[3] = {8, 9, 11};
static const int key_in[7] = {13, 15, 3, 4, 5, 6, 7};

static void keys_init(void)
{
    for (int i = 0; i < 3; i++) {
        gpio_reset_pin(key_out[i]);
        gpio_set_direction(key_out[i], GPIO_MODE_OUTPUT);
    }
    for (int i = 0; i < 7; i++) {
        gpio_reset_pin(key_in[i]);
        gpio_set_direction(key_in[i], GPIO_MODE_INPUT);
        gpio_set_pull_mode(key_in[i], GPIO_PULLUP_ONLY);
    }
}

// Returns a newly pressed key, or 0. Call every 10 ms or so.
static char key_get(void)
{
    static uint64_t before, held;
    uint64_t now = 0;
    for (int i = 0; i < 8; i++) {
        for (int b = 0; b < 3; b++)
            gpio_set_level(key_out[b], i >> b & 1);
        esp_rom_delay_us(10);
        for (int j = 0; j < 7; j++)
            if (!gpio_get_level(key_in[j]))
                now |= 1ULL << ((3 - i % 4) * 14 + j * 2 + (i < 4));
    }
    uint64_t steady = now & before, fresh = steady & ~held;
    held = steady | (held & now);
    before = now;
    if (!fresh)
        return 0;
    int k = __builtin_ctzll(fresh);
    return keymap[k / 14][k % 14];
}

// ---- the analyzer -----------------------------------------------------------

static unsigned gain = 62;
static bool paused;

static void keys(void)
{
    switch (key_get()) {
    case ';': if (gain + 2 <= GAIN_MAX) gain += 2; break;       // up arrow
    case '.': if (gain >= 2) gain -= 2; break;                  // down arrow
    case 'b': view_baseline(); break;
    case 'c': view_next_channels(); break;
    case 'r': view_reset_peaks(); break;
    case ' ': paused = !paused; break;
    }
}

void fft(float *iq)
{
    dsps_fft2r_fc32(iq, NFFT);
    dsps_bit_rev_fc32(iq, NFFT);
}

// One pass over the band. False if a capture failed.
static bool sweep(float *db, bool *gain_ok)
{
    *gain_ok = true;
    for (int t = 0; t < TUNINGS; t++) {
        bool settled = false;
        for (int attempt = 0; attempt < 3 && !settled; attempt++) {
            *gain_ok &= radio_tune(LO(t), gain);
            spectrum_clear();
            for (int i = 0; i < CAPTURES; i++) {
                const uint32_t *iq = radio_capture(CAPTURE);
                if (!iq) {
                    radio_done();
                    return false;
                }
                spectrum_add(iq);
            }
            settled = radio_done();
        }
        spectrum_place(t, db);
        keys();
    }
    return true;
}

void app_main(void)
{
    static float db[PIXELS];
    char status[32];
    lcd_init();
    view_init();
    show("STARTING");
    gpio_reset_pin(38);
    gpio_set_direction(38, GPIO_MODE_OUTPUT);
    gpio_set_level(38, 1);          // backlight on
    keys_init();
    spectrum_init();
    ESP_ERROR_CHECK(dsps_fft2r_init_fc32(NULL, NFFT));
    radio_init();
    for (;;) {
        int64_t start = esp_timer_get_time();
        bool gain_ok;
        if (paused) {
            keys();
            show("PAUSED");
        } else if (sweep(db, &gain_ok)) {
            view_sweep(db);
            static float ms;        // of the previous round, display included
            char g[8] = "AUTO";     // the gain did not take, so the hardware picks it
            if (gain_ok)
                snprintf(g, sizeof g, "%u", gain);
            snprintf(status, sizeof status, "GAIN %s  %.1f/S", g, ms > 0 ? 1000 / ms : 0);
            show(status);
            ms = (esp_timer_get_time() - start) / 1000.0f;
        } else {
            show("CAPTURE FAILED");
            vTaskDelay(pdMS_TO_TICKS(100));
        }
    }
}
