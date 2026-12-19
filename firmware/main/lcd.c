#include "lcd.h"

#include <string.h>

#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "lcd";
static spi_device_handle_t dev;
static bool bus_up, ledc_up;
static lcd_pins_t pins;
static uint8_t level = 200;
static SemaphoreHandle_t mutex;
static uint8_t line[LCD_W * 2];  // one row of pixels, also the fill buffer

// GPIOs the board brings out (its silkscreen): IO0..IO7, IO9, IO10, IO18. 11..17 are the
// chip's own flash, 19/20 the serial port, 8 isn't brought out.
bool lcd_pin_ok(int pin, bool optional) {
  if (pin == -1) return optional;
  return (pin >= 0 && pin <= 7) || pin == 9 || pin == 10 || pin == 18;
}

const char *lcd_check(const lcd_pins_t *p) {
  if (!lcd_pin_ok(p->sck, false)) return "clock pin not usable";
  if (!lcd_pin_ok(p->mosi, false)) return "data pin not usable";
  if (!lcd_pin_ok(p->dc, false)) return "DC pin not usable";
  if (!lcd_pin_ok(p->rst, true)) return "reset pin not usable";
  if (!lcd_pin_ok(p->cs, true)) return "CS pin not usable";
  if (!lcd_pin_ok(p->bl, true)) return "backlight pin not usable";
  const int8_t v[6] = {p->sck, p->mosi, p->dc, p->rst, p->cs, p->bl};
  for (int i = 0; i < 6; i++)
    for (int j = i + 1; j < 6; j++)
      if (v[i] >= 0 && v[i] == v[j]) return "two signals on the same pin";
  if (p->spi_mode != 0 && p->spi_mode != 3) return "SPI mode must be 0 or 3";
  return NULL;
}

void lcd_lock(void) { xSemaphoreTakeRecursive(mutex, portMAX_DELAY); }
bool lcd_try_lock(int ms) { return xSemaphoreTakeRecursive(mutex, pdMS_TO_TICKS(ms)) == pdTRUE; }
void lcd_unlock(void) { xSemaphoreGiveRecursive(mutex); }
bool lcd_ready(void) { return dev != NULL; }

static void tx(const uint8_t *data, size_t len, int is_data) {
  if (!dev || !len) return;
  gpio_set_level(pins.dc, is_data);
  while (len) {
    size_t n = len > 4000 ? 4000 : len;
    spi_transaction_t t = {.length = n * 8, .tx_buffer = data};
    spi_device_polling_transmit(dev, &t);
    data += n;
    len -= n;
  }
}

static void cmd(uint8_t c, const uint8_t *args, size_t n) {
  tx(&c, 1, 0);
  if (n) tx(args, n, 1);
}

void lcd_backlight(uint8_t v) {
  level = v;
  if (!ledc_up) return;
  uint32_t duty = pins.bl_active_low ? 255 - v : v;
  ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, duty);
  ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

void lcd_set_invert(bool on) {
  lcd_lock();
  pins.invert = on;
  cmd(on ? 0x21 : 0x20, NULL, 0);
  lcd_unlock();
}

void lcd_set_rotation(uint8_t r) {
  static const uint8_t madctl[4] = {0x00, 0x60, 0xC0, 0xA0};
  lcd_lock();
  pins.rotation = r & 3;
  cmd(0x36, &madctl[pins.rotation], 1);
  lcd_unlock();
}

static void release(void) {
  if (dev) { spi_bus_remove_device(dev); dev = NULL; }
  if (bus_up) { spi_bus_free(SPI2_HOST); bus_up = false; }
  if (ledc_up) { ledc_stop(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, 0); ledc_up = false; }
  const int8_t v[6] = {pins.sck, pins.mosi, pins.dc, pins.rst, pins.cs, pins.bl};
  for (int i = 0; i < 6; i++)
    if (lcd_pin_ok(v[i], false)) gpio_reset_pin(v[i]);  // back to a harmless input
}

bool lcd_init(const lcd_pins_t *p) {
  if (!mutex) mutex = xSemaphoreCreateRecursiveMutex();
  if (lcd_check(p)) return false;
  lcd_lock();
  release();
  pins = *p;
  if (!pins.mhz) pins.mhz = 20;

  if (pins.bl >= 0) {  // backlight off while the panel starts
    ledc_timer_config_t t = {.speed_mode = LEDC_LOW_SPEED_MODE, .timer_num = LEDC_TIMER_0,
                             .duty_resolution = LEDC_TIMER_8_BIT, .freq_hz = 5000, .clk_cfg = LEDC_AUTO_CLK};
    ledc_channel_config_t c = {.speed_mode = LEDC_LOW_SPEED_MODE, .channel = LEDC_CHANNEL_0, .timer_sel = LEDC_TIMER_0,
                               .gpio_num = pins.bl, .duty = pins.bl_active_low ? 255 : 0};
    ledc_up = ledc_timer_config(&t) == ESP_OK && ledc_channel_config(&c) == ESP_OK;
  }

  gpio_config_t out = {.mode = GPIO_MODE_OUTPUT, .pin_bit_mask = 1ULL << pins.dc};
  if (pins.rst >= 0) out.pin_bit_mask |= 1ULL << pins.rst;
  gpio_config(&out);

  spi_bus_config_t bus = {.mosi_io_num = pins.mosi, .miso_io_num = -1, .sclk_io_num = pins.sck,
                          .quadwp_io_num = -1, .quadhd_io_num = -1, .max_transfer_sz = 4096};
  spi_device_interface_config_t d = {.clock_speed_hz = pins.mhz * 1000000, .mode = pins.spi_mode,
                                     .spics_io_num = pins.cs, .queue_size = 1};
  esp_err_t e = spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO);
  bus_up = e == ESP_OK;
  if (bus_up) e = spi_bus_add_device(SPI2_HOST, &d, &dev);
  if (e != ESP_OK) {
    ESP_LOGE(TAG, "spi: %s", esp_err_to_name(e));
    release();
    lcd_unlock();
    return false;
  }

  if (pins.rst >= 0) {
    gpio_set_level(pins.rst, 1); vTaskDelay(pdMS_TO_TICKS(5));
    gpio_set_level(pins.rst, 0); vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(pins.rst, 1); vTaskDelay(pdMS_TO_TICKS(150));
  }
  cmd(0x01, NULL, 0); vTaskDelay(pdMS_TO_TICKS(150));  // software reset
  cmd(0x11, NULL, 0); vTaskDelay(pdMS_TO_TICKS(120));  // sleep out
  cmd(0x3A, (uint8_t[]){0x55}, 1);                     // 16 bits a pixel
  lcd_set_rotation(pins.rotation);
  cmd(pins.invert ? 0x21 : 0x20, NULL, 0);
  cmd(0x13, NULL, 0);                                  // normal display
  lcd_fill(0, 0, LCD_W, LCD_H, BLACK);
  cmd(0x29, NULL, 0);                                  // display on
  lcd_backlight(level);
  lcd_unlock();
  return true;
}

void lcd_window(int x, int y, int w, int h) {
  // the panel's memory is 240x320; turned upside down the picture starts 80 rows in
  int ox = pins.rotation == 3 ? 80 : 0, oy = pins.rotation == 2 ? 80 : 0;
  int x0 = x + ox, x1 = x + w - 1 + ox, y0 = y + oy, y1 = y + h - 1 + oy;
  cmd(0x2A, (uint8_t[]){x0 >> 8, x0, x1 >> 8, x1}, 4);
  cmd(0x2B, (uint8_t[]){y0 >> 8, y0, y1 >> 8, y1}, 4);
  cmd(0x2C, NULL, 0);
}

void lcd_pixels(const uint8_t *data, size_t bytes) { tx(data, bytes, 1); }

void lcd_fill(int x, int y, int w, int h, uint16_t c) {
  if (x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > LCD_W || y + h > LCD_H) return;
  lcd_lock();
  for (int i = 0; i < w; i++) { line[i * 2] = c >> 8; line[i * 2 + 1] = c; }
  lcd_window(x, y, w, h);
  for (int r = 0; r < h; r++) tx(line, w * 2, 1);
  lcd_unlock();
}

// 5x7 font, ASCII 32..126, one byte a column, bit 0 at the top
static const uint8_t font[95][5] = {
  {0x00,0x00,0x00,0x00,0x00},{0x00,0x00,0x5F,0x00,0x00},{0x00,0x07,0x00,0x07,0x00},{0x14,0x7F,0x14,0x7F,0x14},
  {0x24,0x2A,0x7F,0x2A,0x12},{0x23,0x13,0x08,0x64,0x62},{0x36,0x49,0x55,0x22,0x50},{0x00,0x05,0x03,0x00,0x00},
  {0x00,0x1C,0x22,0x41,0x00},{0x00,0x41,0x22,0x1C,0x00},{0x14,0x08,0x3E,0x08,0x14},{0x08,0x08,0x3E,0x08,0x08},
  {0x00,0x50,0x30,0x00,0x00},{0x08,0x08,0x08,0x08,0x08},{0x00,0x60,0x60,0x00,0x00},{0x20,0x10,0x08,0x04,0x02},
  {0x3E,0x51,0x49,0x45,0x3E},{0x00,0x42,0x7F,0x40,0x00},{0x42,0x61,0x51,0x49,0x46},{0x21,0x41,0x45,0x4B,0x31},
  {0x18,0x14,0x12,0x7F,0x10},{0x27,0x45,0x45,0x45,0x39},{0x3C,0x4A,0x49,0x49,0x30},{0x01,0x71,0x09,0x05,0x03},
  {0x36,0x49,0x49,0x49,0x36},{0x06,0x49,0x49,0x29,0x1E},{0x00,0x36,0x36,0x00,0x00},{0x00,0x56,0x36,0x00,0x00},
  {0x08,0x14,0x22,0x41,0x00},{0x14,0x14,0x14,0x14,0x14},{0x00,0x41,0x22,0x14,0x08},{0x02,0x01,0x51,0x09,0x06},
  {0x32,0x49,0x79,0x41,0x3E},{0x7E,0x11,0x11,0x11,0x7E},{0x7F,0x49,0x49,0x49,0x36},{0x3E,0x41,0x41,0x41,0x22},
  {0x7F,0x41,0x41,0x22,0x1C},{0x7F,0x49,0x49,0x49,0x41},{0x7F,0x09,0x09,0x09,0x01},{0x3E,0x41,0x49,0x49,0x7A},
  {0x7F,0x08,0x08,0x08,0x7F},{0x00,0x41,0x7F,0x41,0x00},{0x20,0x40,0x41,0x3F,0x01},{0x7F,0x08,0x14,0x22,0x41},
  {0x7F,0x40,0x40,0x40,0x40},{0x7F,0x02,0x0C,0x02,0x7F},{0x7F,0x04,0x08,0x10,0x7F},{0x3E,0x41,0x41,0x41,0x3E},
  {0x7F,0x09,0x09,0x09,0x06},{0x3E,0x41,0x51,0x21,0x5E},{0x7F,0x09,0x19,0x29,0x46},{0x46,0x49,0x49,0x49,0x31},
  {0x01,0x01,0x7F,0x01,0x01},{0x3F,0x40,0x40,0x40,0x3F},{0x1F,0x20,0x40,0x20,0x1F},{0x3F,0x40,0x38,0x40,0x3F},
  {0x63,0x14,0x08,0x14,0x63},{0x07,0x08,0x70,0x08,0x07},{0x61,0x51,0x49,0x45,0x43},{0x00,0x7F,0x41,0x41,0x00},
  {0x02,0x04,0x08,0x10,0x20},{0x00,0x41,0x41,0x7F,0x00},{0x04,0x02,0x01,0x02,0x04},{0x40,0x40,0x40,0x40,0x40},
  {0x00,0x01,0x02,0x04,0x00},{0x20,0x54,0x54,0x54,0x78},{0x7F,0x48,0x44,0x44,0x38},{0x38,0x44,0x44,0x44,0x20},
  {0x38,0x44,0x44,0x48,0x7F},{0x38,0x54,0x54,0x54,0x18},{0x08,0x7E,0x09,0x01,0x02},{0x0C,0x52,0x52,0x52,0x3E},
  {0x7F,0x08,0x04,0x04,0x78},{0x00,0x44,0x7D,0x40,0x00},{0x20,0x40,0x44,0x3D,0x00},{0x7F,0x10,0x28,0x44,0x00},
  {0x00,0x41,0x7F,0x40,0x00},{0x7C,0x04,0x18,0x04,0x78},{0x7C,0x08,0x04,0x04,0x78},{0x38,0x44,0x44,0x44,0x38},
  {0x7C,0x14,0x14,0x14,0x08},{0x08,0x14,0x14,0x18,0x7C},{0x7C,0x08,0x04,0x04,0x08},{0x48,0x54,0x54,0x54,0x20},
  {0x04,0x3F,0x44,0x40,0x20},{0x3C,0x40,0x40,0x20,0x7C},{0x1C,0x20,0x40,0x20,0x1C},{0x3C,0x40,0x30,0x40,0x3C},
  {0x44,0x28,0x10,0x28,0x44},{0x0C,0x50,0x50,0x50,0x3C},{0x44,0x64,0x54,0x4C,0x44},{0x00,0x08,0x36,0x41,0x00},
  {0x00,0x00,0x7F,0x00,0x00},{0x00,0x41,0x36,0x08,0x00},{0x10,0x08,0x08,0x10,0x08},
};

void lcd_text(int x, int y, const char *s, uint16_t fg, uint16_t bg, int scale) {
  if (scale < 1) scale = 1;
  if (scale > 4) scale = 4;
  int cw = 6 * scale, ch = 8 * scale;
  lcd_lock();
  for (; *s; s++, x += cw) {
    if (x < 0 || y < 0 || x + cw > LCD_W || y + ch > LCD_H) break;
    uint8_t c = (uint8_t)*s;
    const uint8_t *g = font[(c < 32 || c > 126) ? 0 : c - 32];
    lcd_window(x, y, cw, ch);
    for (int row = 0; row < 8; row++) {
      for (int col = 0; col < 6; col++) {
        bool on = col < 5 && row < 7 && ((g[col] >> row) & 1);
        uint16_t px = on ? fg : bg;
        for (int k = 0; k < scale; k++) { line[(col * scale + k) * 2] = px >> 8; line[(col * scale + k) * 2 + 1] = px; }
      }
      for (int k = 0; k < scale; k++) tx(line, cw * 2, 1);
    }
  }
  lcd_unlock();
}
