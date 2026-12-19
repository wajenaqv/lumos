// clocktty 0.4 (the firmware under the Lumos light) for the "SDC2" smart weather clock (ESP8684 / ESP32-C2, ST7789 240x240).
//
// Goes on through the stock firmware's update page (file name starting "SDC2"), which writes
// it to the second app slot and leaves the stock firmware in the first. What it does:
//  - joins the Wi-Fi the stock firmware saved, or opens a setup network, "clocktty-setup";
//  - serves a page at http://<clock>/ : screen pins, Wi-Fi, the PC's address, "back to the
//    original firmware", update;
//  - connects out to the PC (default 192.168.70.6:8766) and draws what the PC sends.
//
// The clock has no USB data and its boot loader never takes a bad update back (other projects
// on this clock found that out), so this firmware goes back to the stock one itself:
//  - after 3 restarts in a row that came before it had been reached and had run for a minute;
//  - if, the first time it runs, nothing has reached its web page or its PC link in 10 minutes;
//  - by hand: plug it in and pull the plug within 10 seconds, three times in a row.
//
// Wire protocol (TCP, the clock connects to the PC), numbers little-endian:
//   clock -> PC, once:  "CLK1" u8 proto=1, u16 width, u16 height, u8[6] mac, u8 n, version[n]
//   PC -> clock:        u8 type, u32 len, payload[len]
//     1 BLIT      u16 x, u16 y, u16 w, u16 h, then w*h pixels, RGB565 high byte first
//     2 FILL      u16 x, u16 y, u16 w, u16 h, u16 colour
//     3 BACKLIGHT u8 level
//     4 TEXT      u16 x, u16 y, u16 fg, u16 bg, u8 font (1, 2 or 4), then ASCII text
//     5 PING      anything; echoed back
//     6 INVERT    u8 0|1
//     7 ROTATION  u8 0..3
//     8 LIGHT     28 bytes, fx_params_t (fx.h): the clock draws the light itself
//     9 STATS     nothing; answered with 0x89
//    11 STANDBY   u8[3] colour 1, u8[3] colour 2, u8 24-hour, u8 backlight, then a POSIX time zone
//                 (up to 39 bytes): how the clock's own screen looks when no PC is there. Kept.
//    10 TEXTLAYER u8 slot (0 or 1), u16 x, y, w, h, u16 colour (RGB565), then h rows of (w + 1) / 2 bytes:
//                 text over the light as 16 see-through levels, 4 bits a pixel, the left pixel in the
//                 high half of each byte. One byte only (a slot, or 255 for all): take that text away.
//   clock -> PC:        u8 type, u32 len, payload
//     0x81 BLIT done (u32 bytes)   0x85 PONG   0xEE ERROR (text)
//     0x89 STATS: u16 frames a second x10, u32 free memory, u32 least free memory, u32 seconds up
// The PC must send something (a PING will do) at least every 20 s, or the clock takes the link for dead.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_chip_info.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "esp_netif_sntp.h"
#include "fx.h"
#include "standby.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lcd.h"
#include "lwip/sockets.h"
#include "nvs.h"
#include "nvs_flash.h"

#define VERSION "0.6.0"
#define SETUP_AP "clocktty-setup"
#define WIFI_GIVE_UP_S 30

static const char *TAG = "clocktty";

typedef struct {
  uint32_t magic;
  lcd_pins_t lcd;
  char pc_host[40];
  uint16_t pc_port;
  uint8_t backlight;
  char ssid[33], pass[65];  // a network typed on our page; empty: use the stock firmware's
} config_t;
#define CONFIG_MAGIC 0xC10C0004

// The SDC2's wiring, as three projects that run on it have it (SCLK 1, MOSI 2, DC 0, RST 3,
// CS tied low, backlight 5 on when low, SPI mode 3 at 40 MHz, colours inverted). The page
// can still change it.
static config_t cfg = {
  .magic = CONFIG_MAGIC,
  .lcd = {.sck = 1, .mosi = 2, .dc = 0, .rst = 3, .cs = -1, .bl = 5, .bl_active_low = 1, .spi_mode = 3, .invert = 1, .rotation = 0, .mhz = 40},
  .pc_host = "192.168.70.6",
  .pc_port = 8766,
  .backlight = 200,
};

static bool wifi_up, ap_on, pc_up;
static volatile bool fx_hold;     // the test pattern was asked for: no light until it is asked for again
static volatile bool pc_drew;    // the PC has drawn on the screen: leave it alone
static volatile bool fx_active;  // the light is being drawn
static volatile bool fx_user;    // the light was asked for (by the PC or the page)
static volatile bool standby_on; // our own clock screen is up
static volatile bool standby_dirty = true;  // its look changed: draw it again
static volatile bool tz_changed;  // the PC sent a new time zone: the main loop applies it (setenv needs stack)
static standby_cfg_t sb;         // its look, kept in our settings
static int pc_idle;
static volatile bool status_dirty = true;
static char ip_str[16] = "", ssid_str[33] = "";
static int pc_sock = -1;

// ---------- the way back ----------

#define BAD_STARTS_MAX 3   // starts in a row that didn't last a minute
#define HEALTHY_S 60
#define TRIAL_S 600        // first run: this long for something to reach us
#define HATCH_S 10         // a power-up cut sooner than this counts for the hatch
#define HATCH_COUNT 3

// Survives a crash, a watchdog and a restart; lost when the power goes (the C2 has no RTC memory).
static __NOINIT_ATTR struct { uint32_t magic, bad; } survive;
#define SURVIVE_MAGIC 0xC10C5AFE

static volatile bool reached;  // a web request was served or the PC link came up
static bool kept;              // this firmware has been reached before: no trial
static bool web_ok;
static uint8_t reset_reason, bad_at_boot, pwr_at_boot;

static const esp_partition_t *other_slot(void) { return esp_ota_get_next_update_partition(NULL); }

// what's in the slot we're not running from: the stock firmware, an old clocktty, or nothing
static const char *other_slot_app(esp_app_desc_t *d) {
  const esp_partition_t *o = other_slot();
  if (!o || esp_ota_get_partition_description(o, d) != ESP_OK) return NULL;
  return d->project_name;
}

// Makes the stock firmware the one that starts next. False: it isn't there (or doesn't check out).
static bool stock_select(void) {
  esp_app_desc_t d;
  const char *other = other_slot_app(&d);
  if (!other || !strcmp(other, "clocktty")) return false;
  return esp_ota_set_boot_partition(other_slot()) == ESP_OK;  // checks the image first
}

static void num_set(const char *key, uint32_t v) {
  nvs_handle_t h;
  if (nvs_open("clocktty", NVS_READWRITE, &h) != ESP_OK) return;
  nvs_set_u32(h, key, v);
  nvs_commit(h);
  nvs_close(h);
}

static uint32_t num_get(const char *key) {
  nvs_handle_t h;
  uint32_t v = 0;
  if (nvs_open("clocktty", NVS_READONLY, &h) != ESP_OK) return 0;
  nvs_get_u32(h, key, &v);
  nvs_close(h);
  return v;
}

// this build's own number (from its checksum), never 0: a new build gets a trial of its own
static uint32_t build_id(void) {
  const uint8_t *h = esp_app_get_description()->app_elf_sha256;
  uint32_t id = h[0] | (h[1] << 8) | (h[2] << 16) | ((uint32_t)h[3] << 24);
  return id ? id : 1;
}

// The very first thing at start, before anything that could crash: uses no settings storage.
static void guard_boot(void) {
  reset_reason = esp_reset_reason();
  bool power = reset_reason == ESP_RST_POWERON;
  if (power || survive.magic != SURVIVE_MAGIC) { survive.magic = SURVIVE_MAGIC; survive.bad = 0; }
  else survive.bad++;
  bad_at_boot = survive.bad;
  if (survive.bad >= BAD_STARTS_MAX) {
    survive.bad = 0;
    if (stock_select()) esp_restart();
  }
}

// Once the settings storage is up: the trial and the unplug hatch.
static void guard_settings(void) {
  bool power = reset_reason == ESP_RST_POWERON;
  kept = num_get("kept") == build_id();
  if (power) {
    pwr_at_boot = num_get("pwr") + 1;
    if (pwr_at_boot >= HATCH_COUNT) {
      num_set("pwr", 0);
      if (stock_select()) esp_restart();
    } else {
      num_set("pwr", pwr_at_boot);
    }
  }
}

// Every 250 ms from the main loop.
static void guard_tick(int up_s) {
  static bool hatch_done, healthy;
  if (!hatch_done && up_s >= HATCH_S) {
    hatch_done = true;
    if (pwr_at_boot) num_set("pwr", 0);
  }
  if (!healthy && kept && up_s >= HEALTHY_S && web_ok) {
    healthy = true;
    survive.bad = 0;
  }
  if (!kept && reached && up_s >= 5) {
    kept = true;
    num_set("kept", build_id());
    esp_ota_mark_app_valid_cancel_rollback();  // in case this clock's boot loader does wait for it
  }
  if (!kept && up_s >= TRIAL_S) {
    if (stock_select()) esp_restart();
    kept = true;  // nothing to go back to: stop trying
  }
  if (!web_ok && up_s >= 20) esp_restart();  // no web page is no way in: counts as a bad start
}

// ---------- settings ----------

static void config_load(void) {
  nvs_handle_t h;
  if (nvs_open("clocktty", NVS_READONLY, &h) != ESP_OK) return;
  config_t c;
  size_t n = sizeof c;
  if (nvs_get_blob(h, "cfg", &c, &n) == ESP_OK && n == sizeof c && c.magic == CONFIG_MAGIC && !lcd_check(&c.lcd)) {
    c.pc_host[sizeof c.pc_host - 1] = 0;
    c.ssid[sizeof c.ssid - 1] = 0;
    c.pass[sizeof c.pass - 1] = 0;
    cfg = c;
  }
  nvs_close(h);
}

static void standby_load(void) {
  sb = standby_default;
  nvs_handle_t h;
  if (nvs_open("clocktty", NVS_READONLY, &h) == ESP_OK) {
    standby_cfg_t c;
    size_t n = sizeof c;
    if (nvs_get_blob(h, "standby", &c, &n) == ESP_OK && n == sizeof c && c.magic == STANDBY_MAGIC) { c.tz[sizeof c.tz - 1] = 0; sb = c; }
    nvs_close(h);
  }
  setenv("TZ", sb.tz, 1);
  tzset();
}

static void standby_save(void) {
  nvs_handle_t h;
  if (nvs_open("clocktty", NVS_READWRITE, &h) != ESP_OK) return;
  nvs_set_blob(h, "standby", &sb, sizeof sb);
  nvs_commit(h);
  nvs_close(h);
}

static void config_save(void) {
  nvs_handle_t h;
  if (nvs_open("clocktty", NVS_READWRITE, &h) != ESP_OK) return;
  nvs_set_blob(h, "cfg", &cfg, sizeof cfg);
  nvs_commit(h);
  nvs_close(h);
}

// ---------- screen ----------

static void draw_pattern(void) {
  if (!lcd_ready()) return;
  lcd_lock();
  lcd_fill(0, 0, LCD_W, LCD_H, BLACK);
  const uint16_t colours[4] = {RED, GREEN, BLUE, WHITE};
  const char *names[4] = {"RED", "GREEN", "BLUE", "WHITE"};
  for (int i = 0; i < 4; i++) {
    lcd_fill(i * 60, 0, 60, 48, colours[i]);
    lcd_text(i * 60 + (60 - (int)strlen(names[i]) * 12) / 2, 52, names[i], WHITE, BLACK, 2);
  }
  for (int x = 0; x < LCD_W; x += 4) {  // grey ramp, black on the left
    int v = x * 255 / (LCD_W - 4);
    lcd_fill(x, 72, 4, 14, RGB(v, v, v));
  }
  lcd_text(2, 230, "BOTTOM-LEFT", YELLOW, BLACK, 1);
  lcd_unlock();
}

static void draw_status(void) {
  if (!lcd_ready() || pc_drew || fx_active || standby_on) return;
  char s[48];
  if (!lcd_try_lock(200)) { status_dirty = true; return; }  // the PC is mid-picture: try again later
  lcd_fill(0, 92, LCD_W, 136, BLACK);
  lcd_text(4, 94, "clocktty " VERSION, CYAN, BLACK, 2);
  snprintf(s, sizeof s, "WiFi %.14s", wifi_up ? ssid_str : "connecting");
  lcd_text(4, 116, s, WHITE, BLACK, 2);
  if (wifi_up) { snprintf(s, sizeof s, "IP %s", ip_str); lcd_text(4, 136, s, WHITE, BLACK, 2); }
  snprintf(s, sizeof s, "PC %s", pc_up ? "connected" : "waiting");
  lcd_text(4, 156, s, pc_up ? GREEN : WHITE, BLACK, 2);
  snprintf(s, sizeof s, "%s:%u", cfg.pc_host, cfg.pc_port);
  lcd_text(4, 176, s, WHITE, BLACK, 1);
  if (ap_on) {
    lcd_text(4, 190, "Setup WiFi:", ORANGE, BLACK, 2);
    lcd_text(4, 208, SETUP_AP, ORANGE, BLACK, 2);
  }
  lcd_unlock();
}

static void screen_start(void) {
  if (lcd_init(&cfg.lcd)) {
    lcd_backlight(cfg.backlight);
    pc_drew = false;
    draw_pattern();
    status_dirty = true;
  } else {
    ESP_LOGE(TAG, "screen pins not usable");
  }
}

// ---------- Wi-Fi ----------

static void ap_start(void) {
  if (ap_on) return;
  wifi_config_t ap;
  memset(&ap, 0, sizeof ap);
  strcpy((char *)ap.ap.ssid, SETUP_AP);
  ap.ap.ssid_len = strlen(SETUP_AP);
  ap.ap.channel = 1;
  ap.ap.max_connection = 2;
  ap.ap.authmode = WIFI_AUTH_OPEN;
  esp_wifi_set_mode(WIFI_MODE_APSTA);
  esp_wifi_set_config(WIFI_IF_AP, &ap);
  ap_on = true;
  status_dirty = true;
  ESP_LOGI(TAG, "setup network on");
}

static void on_wifi(void *arg, esp_event_base_t base, int32_t id, void *data) {
  if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
    esp_wifi_connect();
  } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
    wifi_up = false;
    status_dirty = true;
    if (!ap_on) esp_wifi_connect();  // with the setup network on, the main loop retries, slowly
  } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
    ip_event_got_ip_t *e = data;
    snprintf(ip_str, sizeof ip_str, IPSTR, IP2STR(&e->ip_info.ip));
    wifi_config_t c;
    if (esp_wifi_get_config(WIFI_IF_STA, &c) == ESP_OK) snprintf(ssid_str, sizeof ssid_str, "%.32s", (char *)c.sta.ssid);
    wifi_up = true;
    if (ap_on) { esp_wifi_set_mode(WIFI_MODE_STA); ap_on = false; }  // the setup network is open: close it
    status_dirty = true;
  }
}

static void wifi_start(void) {
  esp_netif_init();
  esp_event_loop_create_default();
  esp_netif_create_default_wifi_sta();
  esp_netif_create_default_wifi_ap();
  wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
  esp_wifi_init(&init);  // reads the Wi-Fi settings the stock firmware keeps in flash
  esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_wifi, NULL, NULL);
  esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_wifi, NULL, NULL);
  wifi_config_t c;
  memset(&c, 0, sizeof c);
  bool saved = esp_wifi_get_config(WIFI_IF_STA, &c) == ESP_OK && c.sta.ssid[0];  // the stock firmware's network
  esp_wifi_set_storage(WIFI_STORAGE_RAM);  // from here on nothing of ours is written over the stock firmware's Wi-Fi settings
  esp_wifi_set_mode(WIFI_MODE_STA);
  if (cfg.ssid[0]) {
    memset(&c, 0, sizeof c);
    memcpy(c.sta.ssid, cfg.ssid, strlen(cfg.ssid));
    memcpy(c.sta.password, cfg.pass, strlen(cfg.pass));
    saved = true;
  }
  if (saved) {
    c.sta.threshold.authmode = WIFI_AUTH_OPEN;  // whatever security the saved network has
    c.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    esp_wifi_set_config(WIFI_IF_STA, &c);
  }
  esp_wifi_start();
  if (!saved) ap_start();
}

// ---------- the PC ----------

enum { BLIT = 1, FILL = 2, BACKLIGHT = 3, TEXT = 4, PING = 5, INVERT = 6, ROTATION = 7, LIGHT = 8, STATS = 9, TEXTLAYER = 10, STANDBY = 11 };
enum { BLIT_DONE = 0x81, PONG = 0x85, STATS_R = 0x89, ERR = 0xEE };

static bool send_all(const void *buf, size_t n) {
  const uint8_t *p = buf;
  while (n) {
    int k = send(pc_sock, p, n, 0);
    if (k <= 0) return false;
    p += k;
    n -= k;
  }
  return true;
}

static void send_packet(uint8_t type, const void *data, uint32_t len) {
  uint8_t h[5] = {type, len, len >> 8, len >> 16, len >> 24};
  send_all(h, 5);
  if (len) send_all(data, len);
}

static void send_error(const char *s) { send_packet(ERR, s, strlen(s)); }

// 1: got all n bytes. 0: nothing arrived (only when idle_ok). -1: connection lost or stalled.
static int read_exact(uint8_t *buf, size_t n, bool idle_ok) {
  size_t got = 0;
  int stalls = 0;
  while (got < n) {
    int k = recv(pc_sock, buf + got, n - got, 0);
    if (k > 0) { got += k; stalls = 0; continue; }
    if (k == 0) return -1;
    if (errno != EAGAIN && errno != EWOULDBLOCK) return -1;
    if (got == 0 && idle_ok) return 0;
    if (++stalls > 3) return -1;
  }
  return 1;
}

static inline uint16_t le16(const uint8_t *p) { return p[0] | (p[1] << 8); }

static uint8_t rx[1440];

static bool drain(uint32_t n) {
  while (n) {
    uint32_t k = n > sizeof rx ? sizeof rx : n;
    if (read_exact(rx, k, false) != 1) return false;
    n -= k;
  }
  return true;
}

static bool handle_blit(uint32_t len) {
  uint8_t h[8];
  if (len < 8 || read_exact(h, 8, false) != 1) return false;
  int x = le16(h), y = le16(h + 2), w = le16(h + 4), hh = le16(h + 6);
  uint32_t bytes = len - 8;
  if (!w || !hh || x + w > LCD_W || y + hh > LCD_H || bytes != (uint32_t)w * hh * 2) {
    if (!drain(bytes)) return false;
    send_error("bad blit");
    return true;
  }
  bool ok = true;
  pc_drew = true;
  fx_active = false;
  lcd_lock();
  if (lcd_ready()) lcd_window(x, y, w, hh);
  for (uint32_t left = bytes; left && ok;) {
    uint32_t k = left > sizeof rx ? sizeof rx : left;
    k &= ~1u;
    ok = read_exact(rx, k, false) == 1;
    if (ok && lcd_ready()) lcd_pixels(rx, k);
    left -= k;
  }
  lcd_unlock();
  if (!ok) return false;
  pc_drew = true;
  uint8_t ack[4] = {bytes, bytes >> 8, bytes >> 16, bytes >> 24};
  send_packet(BLIT_DONE, ack, 4);
  return true;
}

// text for over the light: straight into the light's own store
static bool handle_text(uint32_t len) {
  uint8_t h[11];
  if (len == 1) {
    if (read_exact(h, 1, false) != 1) return false;
    lcd_lock();  // (no frame is being drawn while we hold this)
    fx_text_clear(h[0] == 255 ? -1 : h[0]);
    lcd_unlock();
    return true;
  }
  if (len < 11 || read_exact(h, 11, false) != 1) return false;
  uint32_t bytes = len - 11;
  int slot = h[0], x = le16(h + 1), y = le16(h + 3), w = le16(h + 5), hh = le16(h + 7);
  uint8_t *dst = NULL;
  if (w <= LCD_W && hh <= LCD_H && bytes == (uint32_t)hh * ((w + 1) / 2)) {
    lcd_lock();
    dst = fx_text_begin(slot, x, y, w, hh, le16(h + 9));  // the slot is off from here until fx_text_end
    lcd_unlock();
  }
  if (!dst) {
    if (!drain(bytes)) return false;
    send_error("bad text");
    return true;
  }
  if (read_exact(dst, bytes, false) != 1) return false;
  lcd_lock();  // between frames, so no frame shows half of it
  fx_text_end(slot);
  lcd_unlock();
  return true;
}

// false: drop the connection
static bool handle_packet(void) {
  uint8_t h[5];
  int r = read_exact(h, 5, true);
  if (r == 0) return ++pc_idle < 10;  // 20 s without a word, not even a ping: the PC is gone
  if (r < 0) return false;
  pc_idle = 0;
  uint32_t len = h[1] | (h[2] << 8) | (h[3] << 16) | ((uint32_t)h[4] << 24);
  if (len > LCD_W * LCD_H * 2 + 8) return false;
  if (h[0] == BLIT) return handle_blit(len);
  if (h[0] == TEXTLAYER) return handle_text(len);

  static uint8_t p[300];
  if (len > sizeof p - 1) {
    if (!drain(len)) return false;
    send_error("payload too long");
    return true;
  }
  if (len && read_exact(p, len, false) != 1) return false;
  switch (h[0]) {
    case FILL:
      if (len >= 10) { pc_drew = true; fx_active = false; lcd_fill(le16(p), le16(p + 2), le16(p + 4), le16(p + 6), le16(p + 8)); }
      break;
    case BACKLIGHT:
      if (len >= 1) lcd_backlight(p[0]);
      break;
    case TEXT:
      if (len >= 9) {
        p[len] = 0;
        int scale = p[8] == 4 ? 3 : p[8] == 1 ? 1 : 2;
        pc_drew = true;
        fx_active = false;
        if (lcd_ready()) lcd_text(le16(p), le16(p + 2), (char *)p + 9, le16(p + 4), le16(p + 6), scale);
        pc_drew = true;
      }
      break;
    case PING:
      send_packet(PONG, p, len);
      break;
    case LIGHT:
      if (len >= sizeof(fx_params_t)) {
        fx_params_t q;
        memcpy(&q, p, sizeof q);
        if (q.on) { fx_set(&q); fx_user = true; fx_hold = false; pc_drew = false; }
        else { pc_drew = true; fx_active = false; }
      }
      break;
    case STANDBY:
      if (len >= 8 && len <= 8 + sizeof sb.tz - 1) {
        standby_cfg_t c = sb;  // (only the PC task writes sb; the main loop reads it whole)
        memcpy(c.c1, p, 3);
        memcpy(c.c2, p + 3, 3);
        c.h24 = p[6] ? 1 : 0;
        memset(c.tz, 0, sizeof c.tz);
        memcpy(c.tz, p + 8, len - 8);
        if (!c.tz[0]) strcpy(c.tz, standby_default.tz);
        if (memcmp(&c, &sb, sizeof c)) {  // only when something changed: the PC sends this on every connect
          lcd_lock();  // not halfway through drawing the clock screen
          sb = c;
          tz_changed = true;
          lcd_unlock();
          standby_save();
          standby_dirty = true;
        }
        if (p[7] && p[7] != cfg.backlight) { cfg.backlight = p[7]; lcd_backlight(cfg.backlight); config_save(); }
      } else send_error("bad standby");
      break;
    case STATS: {
      uint32_t v[3] = {esp_get_free_heap_size(), esp_get_minimum_free_heap_size(), (uint32_t)(esp_timer_get_time() / 1000000)};
      uint8_t b[14] = {fx_fps_x10 & 0xFF, fx_fps_x10 >> 8};
      memcpy(b + 2, v, 12);
      send_packet(STATS_R, b, 14);
      break;
    }
    case INVERT:
      if (len >= 1 && lcd_ready()) lcd_set_invert(p[0]);
      standby_dirty = true;
      break;
    case ROTATION:
      if (len >= 1 && lcd_ready()) lcd_set_rotation(p[0]);
      standby_dirty = true;
      break;
    default:
      send_error("unknown type");
  }
  return true;
}

static void pc_task(void *arg) {
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(3000));
    if (!wifi_up) continue;
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(cfg.pc_port)};
    if (inet_pton(AF_INET, cfg.pc_host, &a.sin_addr) != 1) continue;
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) continue;
    struct timeval tv = {.tv_sec = 2};
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    if (connect(s, (struct sockaddr *)&a, sizeof a) != 0) { close(s); continue; }
    int one = 1;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    int idle = 5, intvl = 2, cnt = 3;  // and ask the network itself whether the PC is still there
    setsockopt(s, SOL_SOCKET, SO_KEEPALIVE, &one, sizeof one);
    setsockopt(s, IPPROTO_TCP, TCP_KEEPIDLE, &idle, sizeof idle);
    setsockopt(s, IPPROTO_TCP, TCP_KEEPINTVL, &intvl, sizeof intvl);
    setsockopt(s, IPPROTO_TCP, TCP_KEEPCNT, &cnt, sizeof cnt);
    pc_idle = 0;
    pc_sock = s;
    pc_up = true;
    reached = true;
    status_dirty = true;

    uint8_t hello[16] = {'C', 'L', 'K', '1', 1, LCD_W & 0xFF, LCD_W >> 8, LCD_H & 0xFF, LCD_H >> 8};
    esp_read_mac(hello + 9, ESP_MAC_WIFI_STA);
    hello[15] = strlen(VERSION);
    send_all(hello, 16);
    send_all(VERSION, strlen(VERSION));

    while (wifi_up && pc_sock == s && handle_packet()) {}

    close(s);
    if (pc_sock == s) pc_sock = -1;
    pc_up = false;
    lcd_lock();
    fx_text_clear(-1);  // what the PC wrote goes when the PC goes: no stale weather
    lcd_unlock();
    fx_user = false;  // and the light it asked for: our own clock screen comes back
    standby_dirty = true;
    if (pc_drew) { pc_drew = false; lcd_fill(0, 0, LCD_W, LCD_H, BLACK); }  // the PC went away: back to our own screen
    status_dirty = true;
  }
}

// ---------- web page ----------

static void url_decode(char *s) {
  char *o = s;
  for (; *s; s++) {
    if (*s == '+') *o++ = ' ';
    else if (*s == '%' && s[1] && s[2]) { char h[3] = {s[1], s[2], 0}; *o++ = (char)strtol(h, NULL, 16); s += 2; }
    else *o++ = *s;
  }
  *o = 0;
}

// a field from the query string (GET) or the form body (POST), decoded
static bool param(const char *src, const char *key, char *out, size_t n) {
  if (!src || httpd_query_key_value(src, key, out, n) != ESP_OK) return false;
  url_decode(out);
  return true;
}

static char *query_of(httpd_req_t *req, char *buf, size_t n) {
  return httpd_req_get_url_query_str(req, buf, n) == ESP_OK ? buf : NULL;
}

static esp_err_t redirect_home(httpd_req_t *req) {
  httpd_resp_set_status(req, "303 See Other");
  httpd_resp_set_hdr(req, "Location", "/");
  return httpd_resp_send(req, NULL, 0);
}

static esp_err_t page_home(httpd_req_t *req) {
  reached = true;
  char *b = malloc(4096);
  if (!b) return httpd_resp_send_500(req);
  esp_app_desc_t d;
  const char *other = other_slot_app(&d);
  bool stock_there = other && strcmp(other, "clocktty") != 0;
  const lcd_pins_t *l = &cfg.lcd;
  int n = snprintf(b, 4096,
    "<!doctype html><meta name=viewport content='width=device-width'>"
    "<style>body{font:16px system-ui;margin:16px;max-width:30em}input{font:inherit;margin:3px 0}input[type=number]{width:4em}"
    "fieldset{margin:12px 0}a.b{display:inline-block;padding:8px 12px;background:#06c;color:#fff;border-radius:8px;text-decoration:none;margin:3px 0}</style>"
    "<h2>clocktty " VERSION "</h2>"
    "<p>WiFi: %s %s<br>PC: %s:%u %s<br>Screen: %s</p>"
    "<fieldset><legend>Screen pins</legend><form action=/pins>"
    "Clock <input type=number name=sck value=%d> Data <input type=number name=mosi value=%d><br>"
    "DC <input type=number name=dc value=%d> Reset <input type=number name=rst value=%d><br>"
    "CS <input type=number name=cs value=%d> Backlight <input type=number name=bl value=%d><br>"
    "<label><input type=checkbox name=bllow value=1 %s> backlight on when low</label><br>"
    "SPI mode <input type=number name=mode value=%d> MHz <input type=number name=mhz value=%d><br>"
    "<input type=submit value='Try these pins'> (-1 = not connected)</form>"
    "<p>This clock: 1, 2, 0, 3, -1, 5, low, mode 3. Usable pins: 0-7, 9, 10, 18.<br><a href='/invert'>Flip colour inversion</a> | <a href='/rotate'>Rotate</a> | <a href='/pattern'>Test pattern</a><br>Light: <a href='/light?m=0'>calm</a> | <a href='/light?m=1'>warm</a> | <a href='/light?m=2'>rain</a> | <a href='/light?m=3'>night</a> | <a href='/light?m=4'>on air</a> | <a href='/clock'>clock</a></p>"
    "<form action=/bl>Backlight <input type=range name=v min=0 max=255 value=%d onchange='this.form.submit()'></form></fieldset>"
    "<fieldset><legend>WiFi</legend><form method=post action=/wifi>Network <input name=s><br>Password <input name=p type=password><br><input type=submit value=Join></form></fieldset>"
    "<fieldset><legend>PC</legend><form action=/pc>Address <input name=h value='%s'><br>Port <input type=number name=port value=%u style='width:6em'><br><input type=submit value=Save></form></fieldset>"
    "<fieldset><legend>Firmware</legend><p>Other slot: %s%s%s</p>%s"
    "<p><a href='/update'>Install another firmware</a> | <a href='/info'>Details</a></p>"
    "<p>No WiFi? Plug the clock in and pull the plug within 10 seconds, three times. The next start is the original firmware.</p></fieldset>",
    wifi_up ? ssid_str : "not connected", wifi_up ? ip_str : "", cfg.pc_host, cfg.pc_port, pc_up ? "connected" : "waiting",
    lcd_ready() ? "started" : "not started (check pins)",
    l->sck, l->mosi, l->dc, l->rst, l->cs, l->bl, l->bl_active_low ? "checked" : "", l->spi_mode, l->mhz, cfg.backlight,
    cfg.pc_host, cfg.pc_port,
    other ? other : "empty", other ? " " : "", other ? d.version : "",
    stock_there ? "<p><a class=b href='/stock' onclick=\"return confirm('Restart into the original firmware?')\">Back to the original firmware</a></p>" : "");
  if (n > 4095) n = 4095;
  httpd_resp_set_type(req, "text/html");
  esp_err_t e = httpd_resp_send(req, b, n);
  free(b);
  return e;
}

static esp_err_t page_pins(httpd_req_t *req) {
  char q[256], v[8];
  char *s = query_of(req, q, sizeof q);
  lcd_pins_t p = cfg.lcd;
  if (param(s, "sck", v, sizeof v)) p.sck = atoi(v);
  if (param(s, "mosi", v, sizeof v)) p.mosi = atoi(v);
  if (param(s, "dc", v, sizeof v)) p.dc = atoi(v);
  if (param(s, "rst", v, sizeof v)) p.rst = atoi(v);
  if (param(s, "cs", v, sizeof v)) p.cs = atoi(v);
  if (param(s, "bl", v, sizeof v)) p.bl = atoi(v);
  if (param(s, "mode", v, sizeof v)) p.spi_mode = atoi(v);
  if (param(s, "mhz", v, sizeof v)) { int m = atoi(v); p.mhz = m < 1 ? 1 : m > 40 ? 40 : m; }
  p.bl_active_low = param(s, "bllow", v, sizeof v);
  const char *bad = lcd_check(&p);
  if (bad) {
    httpd_resp_set_status(req, "400 Bad Request");
    return httpd_resp_sendstr(req, bad);
  }
  cfg.lcd = p;
  config_save();
  screen_start();
  return redirect_home(req);
}

static esp_err_t page_simple(httpd_req_t *req) {
  char q[128], v[48];
  char *s = query_of(req, q, sizeof q);
  const char *what = req->user_ctx;
  if (!strcmp(what, "bl") && param(s, "v", v, sizeof v)) { cfg.backlight = atoi(v); lcd_backlight(cfg.backlight); config_save(); }
  if (!strcmp(what, "invert")) { cfg.lcd.invert = !cfg.lcd.invert; if (lcd_ready()) lcd_set_invert(cfg.lcd.invert); config_save(); }
  if (!strcmp(what, "rotate")) { cfg.lcd.rotation = (cfg.lcd.rotation + 1) & 3; config_save(); screen_start(); standby_on = false; standby_dirty = true; }
  if (!strcmp(what, "pattern")) { fx_hold = true; fx_user = false; fx_active = false; pc_drew = false; draw_pattern(); status_dirty = true; }
  if (!strcmp(what, "clock")) { fx_user = false; fx_hold = false; standby_dirty = true; }
  if (!strcmp(what, "light")) { fx_preset(param(s, "m", v, sizeof v) ? atoi(v) : 0); fx_user = true; fx_hold = false; pc_drew = false; }
  if (!strcmp(what, "pc")) {
    if (param(s, "h", v, sizeof v) && v[0]) snprintf(cfg.pc_host, sizeof cfg.pc_host, "%.39s", v);
    if (param(s, "port", v, sizeof v) && atoi(v) > 0) cfg.pc_port = atoi(v);
    config_save();
    int old = pc_sock;
    pc_sock = -1;  // makes the PC task reconnect with the new address
    if (old >= 0) shutdown(old, SHUT_RDWR);
    status_dirty = true;
  }
  return redirect_home(req);
}

static esp_err_t page_wifi(httpd_req_t *req) {
  char body[200] = {0}, ssid[33] = {0}, pass[65] = {0};
  int n = httpd_req_recv(req, body, sizeof body - 1);
  if (n <= 0 || !param(body, "s", ssid, sizeof ssid) || !ssid[0]) return redirect_home(req);
  param(body, "p", pass, sizeof pass);
  httpd_resp_sendstr(req, "Joining. The clock shows its new address when it's on.");
  vTaskDelay(pdMS_TO_TICKS(300));
  wifi_config_t c;
  memset(&c, 0, sizeof c);
  memcpy(c.sta.ssid, ssid, strlen(ssid));
  memcpy(c.sta.password, pass, strlen(pass));
  c.sta.threshold.authmode = WIFI_AUTH_OPEN;
  c.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
  esp_wifi_set_config(WIFI_IF_STA, &c);
  snprintf(cfg.ssid, sizeof cfg.ssid, "%s", ssid);
  snprintf(cfg.pass, sizeof cfg.pass, "%s", pass);
  config_save();  // in our own settings, not the stock firmware's
  esp_wifi_disconnect();                 // the disconnect handler connects again, to the new network
  return ESP_OK;
}

static void restart_soon(void *arg) {
  vTaskDelay(pdMS_TO_TICKS(800));
  esp_restart();
}

static esp_err_t page_stock(httpd_req_t *req) {
  if (!stock_select()) {
    httpd_resp_set_status(req, "409 Conflict");
    return httpd_resp_sendstr(req, "The original firmware isn't in the other slot, or doesn't check out.");
  }
  httpd_resp_sendstr(req, "Restarting into the original firmware. If it doesn't rejoin WiFi, unplug the clock and plug it in again.");
  xTaskCreate(restart_soon, "restart", 2048, NULL, 5, NULL);
  return ESP_OK;
}

static esp_err_t page_info(httpd_req_t *req) {
  reached = true;
  char *b = malloc(2048);
  if (!b) return httpd_resp_send_500(req);
  esp_chip_info_t chip;
  esp_chip_info(&chip);
  const esp_partition_t *run = esp_ota_get_running_partition(), *boot = esp_ota_get_boot_partition();
  int n = snprintf(b, 2048, "clocktty %s, IDF %s\nchip model %d revision %d.%d, cores %d\nfree heap %u, lowest %u\nrunning %s, boot %s\n"
                   "last reset reason %d, bad starts before this one %d, quick power-ups %d, kept %d, up %d s\n\npartitions:\n",
                   VERSION, esp_get_idf_version(), chip.model, chip.revision / 100, chip.revision % 100, chip.cores,
                   (unsigned)esp_get_free_heap_size(), (unsigned)esp_get_minimum_free_heap_size(), run ? run->label : "?", boot ? boot->label : "?",
                   reset_reason, bad_at_boot, pwr_at_boot, kept, (int)(esp_timer_get_time() / 1000000));
  esp_partition_iterator_t it = esp_partition_find(ESP_PARTITION_TYPE_ANY, ESP_PARTITION_SUBTYPE_ANY, NULL);
  for (; it && n < 1900; it = esp_partition_next(it)) {
    const esp_partition_t *p = esp_partition_get(it);
    esp_app_desc_t d;
    bool app = p->type == ESP_PARTITION_TYPE_APP && esp_ota_get_partition_description(p, &d) == ESP_OK;
    n += snprintf(b + n, 2048 - n, "%-10s type %d sub 0x%02x at 0x%06x size 0x%06x %s %s\n", p->label, p->type, p->subtype,
                  (unsigned)p->address, (unsigned)p->size, app ? d.project_name : "", app ? d.version : "");
  }
  if (it) esp_partition_iterator_release(it);
  httpd_resp_set_type(req, "text/plain");
  esp_err_t e = httpd_resp_send(req, b, n);
  free(b);
  return e;
}

static esp_err_t page_update_form(httpd_req_t *req) {
  esp_app_desc_t d;
  const char *other = other_slot_app(&d);
  bool stock_there = other && strcmp(other, "clocktty") != 0;
  char *b = malloc(1800);
  if (!b) return httpd_resp_send_500(req);
  int n = snprintf(b, 1800,
    "<!doctype html><meta name=viewport content='width=device-width'><body style='font:16px system-ui;margin:16px;max-width:30em'>"
    "<h2>Install firmware</h2>%s"
    "<input type=file id=f><br><br><button id=go style='font:inherit;padding:8px 14px'>Install</button><p id=m></p>"
    "<script>go.onclick=async()=>{const f=document.getElementById('f').files[0];if(!f)return;"
    "%s"
    "m.textContent='Sending...';try{const r=await fetch('/update%s',{method:'POST',body:f});m.textContent=await r.text()}catch(e){m.textContent='Failed: '+e}}</script>",
    stock_there ? "<p style='color:#b00'><b>This overwrites the original firmware</b>, which is in the other slot. After that there is no way back to it over WiFi.</p>" : "",
    stock_there ? "if(!confirm('This overwrites the original firmware. Go on?'))return;" : "",
    stock_there ? "?overwrite=stock" : "");
  httpd_resp_set_type(req, "text/html");
  esp_err_t e = httpd_resp_send(req, b, n);
  free(b);
  return e;
}

static esp_err_t page_update(httpd_req_t *req) {
  esp_app_desc_t d;
  char q[64], v[16];
  const char *other = other_slot_app(&d);
  bool stock_there = !(other && !strcmp(other, "clocktty"));  // anything not known to be ours counts as stock
  bool allowed = param(query_of(req, q, sizeof q), "overwrite", v, sizeof v) && !strcmp(v, "stock");
  if (stock_there && !allowed) {
    httpd_resp_set_status(req, "409 Conflict");
    return httpd_resp_sendstr(req, "Refused: this would overwrite the original firmware.");
  }
  const esp_partition_t *dst = other_slot();
  if (!dst || req->content_len < 1024 || req->content_len > dst->size) {
    httpd_resp_set_status(req, "400 Bad Request");
    return httpd_resp_sendstr(req, "No room for this file, or it isn't firmware.");
  }
  char *buf = malloc(1024);
  if (!buf) return httpd_resp_send_500(req);
  esp_ota_handle_t h = 0;
  esp_err_t e = ESP_OK;
  size_t left = req->content_len;
  bool begun = false;
  int stalls = 0;
  while (left && e == ESP_OK) {
    int k = httpd_req_recv(req, buf, left > 1024 ? 1024 : left);
    if (k == HTTPD_SOCK_ERR_TIMEOUT && ++stalls < 6) continue;
    if (k <= 0) { e = ESP_FAIL; break; }
    stalls = 0;
    if (!begun) {
      if ((uint8_t)buf[0] != 0xE9) { e = ESP_ERR_INVALID_ARG; break; }
      e = esp_ota_begin(dst, OTA_SIZE_UNKNOWN, &h);
      begun = e == ESP_OK;
      if (!begun) break;
    }
    e = esp_ota_write(h, buf, k);
    left -= k;
  }
  free(buf);
  if (begun) {
    if (e == ESP_OK) e = esp_ota_end(h); else esp_ota_abort(h);  // esp_ota_end checks the image
  }
  if (e == ESP_OK) e = esp_ota_set_boot_partition(dst);
  if (e != ESP_OK) {
    httpd_resp_set_status(req, "500 Internal Server Error");
    return httpd_resp_sendstr(req, esp_err_to_name(e));
  }
  httpd_resp_sendstr(req, "Installed. Restarting.");
  xTaskCreate(restart_soon, "restart", 2048, NULL, 5, NULL);
  return ESP_OK;
}

static bool web_start(void) {
  httpd_config_t c = HTTPD_DEFAULT_CONFIG();
  c.stack_size = 8192;
  c.max_uri_handlers = 16;
  c.lru_purge_enable = true;
  httpd_handle_t s;
  if (httpd_start(&s, &c) != ESP_OK) return false;
  const httpd_uri_t routes[] = {
    {"/", HTTP_GET, page_home, NULL},
    {"/pins", HTTP_GET, page_pins, NULL},
    {"/bl", HTTP_GET, page_simple, "bl"},
    {"/invert", HTTP_GET, page_simple, "invert"},
    {"/rotate", HTTP_GET, page_simple, "rotate"},
    {"/pattern", HTTP_GET, page_simple, "pattern"},
    {"/light", HTTP_GET, page_simple, "light"},
    {"/clock", HTTP_GET, page_simple, "clock"},
    {"/pc", HTTP_GET, page_simple, "pc"},
    {"/wifi", HTTP_POST, page_wifi, NULL},
    {"/stock", HTTP_GET, page_stock, NULL},
    {"/info", HTTP_GET, page_info, NULL},
    {"/update", HTTP_GET, page_update_form, NULL},
    {"/update", HTTP_POST, page_update, NULL},
  };
  for (size_t i = 0; i < sizeof routes / sizeof routes[0]; i++) httpd_register_uri_handler(s, &routes[i]);
  return true;
}

// ---------- main ----------

// Draws the light, a frame at a time, and sleeps a tick between frames so everything else gets its turn.
static void fx_task(void *arg) {
  for (;;) {
    if (fx_active && !pc_drew) fx_frame((uint32_t)(esp_timer_get_time() / 1000), &fx_active);
    vTaskDelay(fx_active ? 1 : pdMS_TO_TICKS(50));
  }
}

void app_main(void) {
  ESP_LOGI(TAG, "clocktty " VERSION);
  guard_boot();
  esp_err_t e = nvs_flash_init();
  if (e != ESP_OK) ESP_LOGE(TAG, "nvs: %s", esp_err_to_name(e));  // never erased: it holds the stock firmware's Wi-Fi
  guard_settings();
  config_load();
  standby_load();

  // Wi-Fi and the web page first: they are the way back, whatever the screen does
  wifi_start();
  web_ok = web_start();
  screen_start();
  esp_sntp_config_t sntp = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");  // the time, from the internet
  esp_netif_sntp_init(&sntp);
  xTaskCreate(pc_task, "pc", 4096, NULL, 5, NULL);
  fx_init();
  xTaskCreate(fx_task, "fx", 3072, NULL, 2, NULL);

  int64_t boot = esp_timer_get_time();
  int retry = 0, shown_min = -1;
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(250));
    int up_s = (int)((esp_timer_get_time() - boot) / 1000000);
    guard_tick(up_s);
    // What the screen shows when the PC isn't drawing on it: the light, when the PC or the page
    // asks for it; else, by itself 15 s after the start, our own clock screen, once we know the time
    // (until then, the light as before). Never over the PC's picture, the setup screen or the test
    // pattern; and by itself only once this firmware has been reached: until then the status
    // screen, with the clock's address, stays up.
    bool free_screen = lcd_ready() && !pc_drew && !ap_on && !fx_hold;
    bool ours = free_screen && !fx_user && kept && up_s >= 15;
    bool time_ok = time(NULL) > 1735689600;  // 2025: the clock has been told the time
    bool want_sb = ours && time_ok;
    bool want = free_screen && (fx_user || (ours && !time_ok));
    if (want && !fx_active) { fx_active = true; if (pc_drew) fx_active = false; }  // (the PC may have drawn meanwhile)
    else if (!want && fx_active) { fx_active = false; if (!pc_drew && !want_sb) { draw_pattern(); status_dirty = true; } }
    if (want_sb) {
      if (!fx_active && lcd_try_lock(200)) {  // (the lock: sb and the time zone are not changing)
        if (tz_changed) { tz_changed = false; setenv("TZ", sb.tz, 1); tzset(); standby_dirty = true; }
        time_t now = time(NULL);
        struct tm t;
        localtime_r(&now, &t);
        int minute = t.tm_yday * 1440 + t.tm_hour * 60 + t.tm_min;
        if ((!standby_on || minute != shown_min || standby_dirty) && !pc_drew && !fx_active) {  // (looked at again with the screen ours)
          standby_dirty = false;
          standby_draw(&t, &sb);
          standby_on = true;
          shown_min = minute;
        }
        lcd_unlock();
      }
    } else if (standby_on) {
      standby_on = false;
      if (!pc_drew && !fx_active && !want) { draw_pattern(); status_dirty = true; }
    }
    if (!wifi_up && !ap_on && esp_timer_get_time() - boot > WIFI_GIVE_UP_S * 1000000LL) ap_start();
    if (!wifi_up && ap_on && ++retry >= 120) { retry = 0; esp_wifi_connect(); }  // every 30 s
    if (status_dirty) { status_dirty = false; draw_status(); }
  }
}
