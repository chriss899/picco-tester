#include <Arduino.h>
#include <SPI.h>
#include <Wire.h>
#include <SD_MMC.h>
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_sleep.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "epd_luts.h"
#include "font8x8.h"

#define PIN_PERIPH_EN   0
#define PIN_BAT_ADC     1
#define PIN_BTN_POWER   2
#define PIN_POWER_LATCH 4
#define PIN_BTN_CONFIRM 5
#define PIN_SLIDE_SW    6
#define PIN_I2C_SDA     7
#define PIN_I2C_SCL     8
#define PIN_BTN_DOWN    9
#define PIN_TOUCH_RST   10
#define PIN_TOUCH_INT   11
#define PIN_BTN_UP      21

#define PIN_EPD_BUSY    15
#define PIN_EPD_RST     16
#define PIN_EPD_DC      17
#define PIN_EPD_CS      18
#define PIN_EPD_MOSI    47
#define PIN_EPD_SCLK    48

#define PIN_SD_CD       38
#define PIN_SD_D1       39
#define PIN_SD_D0       40
#define PIN_SD_CLK      41
#define PIN_SD_CMD      42
#define PIN_SD_D3       43
#define PIN_SD_D2       44

#define FB_SIZE 48000

static uint8_t* fbNew = nullptr;
static uint8_t* fbOld = nullptr;
static uint8_t flMode = 0;
static bool chgEnable = true;
static uint16_t lastTchX = 0, lastTchY = 0;
static bool tchPressed = false;
static uint64_t sdSizeMb = 0;
static bool sdOk = false;

void setPx(int x, int y, bool black) {
  if ((unsigned)x >= 480 || (unsigned)y >= 800) return;
  int ex = y, ey = 479 - x;
  uint32_t idx = ey * 100 + (ex >> 3);
  uint8_t m = 0x80 >> (ex & 7);
  if (black) fbNew[idx] &= ~m;
  else       fbNew[idx] |=  m;
}

void drawStr(int x, int y, const char* s, int scale = 2) {
  while (*s) {
    char c = *s++;
    if (c >= 32 && c <= 126) {
      const uint8_t* g = FONT8X8[c - 32];
      for (int row = 0; row < 8; row++) {
        uint8_t bits = pgm_read_byte(&g[row]);
        for (int col = 0; col < 8; col++) {
          if (bits & (1 << col)) {
            for (int sy = 0; sy < scale; sy++)
              for (int sx = 0; sx < scale; sx++)
                setPx(x + col * scale + sx, y + row * scale + sy, true);
          }
        }
      }
    }
    x += 8 * scale;
  }
}

void drawCross(int x, int y) {
  for (int d = -18; d <= 18; d++) { setPx(x + d, y, true); setPx(x, y + d, true); }
}

bool i2cReadReg(uint8_t addr, uint8_t reg, uint8_t& val) {
  Wire.beginTransmission(addr); Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(addr, (uint8_t)1) != 1) return false;
  val = Wire.read(); return true;
}

bool i2cWriteReg(uint8_t addr, uint8_t reg, uint8_t val) {
  Wire.beginTransmission(addr); Wire.write(reg); Wire.write(val);
  return Wire.endTransmission() == 0;
}

bool i2cUpdateReg(uint8_t addr, uint8_t reg, uint8_t mask, uint8_t val) {
  uint8_t cur = 0;
  if (!i2cReadReg(addr, reg, cur)) return false;
  return i2cWriteReg(addr, reg, (cur & ~mask) | (val & mask));
}

void setFrontlightMode(uint8_t mode) {
  i2cUpdateReg(0x38, 0x00, 0x80, 0x00);
  i2cWriteReg(0x38, 0x50, 0x03);
  i2cUpdateReg(0x38, 0x01, 0x07, 0x00);
  i2cWriteReg(0x38, 0x02, 0x38);

  uint8_t cool = (mode == 1) ? 140 : (mode == 3) ? 240 : 0;
  uint8_t warm = (mode == 2) ? 140 : (mode == 3) ? 240 : 0;

  i2cWriteReg(0x38, 0x03, cool);
  i2cWriteReg(0x38, 0x04, warm);
  i2cUpdateReg(0x38, 0x05, 0x1F, cool > 0 ? 0x10 : 0x00);
  i2cUpdateReg(0x38, 0x06, 0x1F, warm > 0 ? 0x10 : 0x00);
  i2cUpdateReg(0x38, 0x00, 0x14, cool > 0 ? 0x04 : 0x00);
  i2cUpdateReg(0x38, 0x00, 0x0B, warm > 0 ? 0x02 : 0x00);
}

static char panelInfo[48] = "EPD: UNKNOWN";

void epdRead3Wire(uint8_t cmd, uint8_t* out, int len) {
  pinMode(PIN_EPD_CS, OUTPUT);   digitalWrite(PIN_EPD_CS, HIGH);
  pinMode(PIN_EPD_SCLK, OUTPUT); digitalWrite(PIN_EPD_SCLK, LOW);
  pinMode(PIN_EPD_DC, OUTPUT);   digitalWrite(PIN_EPD_DC, LOW);
  pinMode(PIN_EPD_MOSI, OUTPUT);

  digitalWrite(PIN_EPD_CS, LOW);
  delayMicroseconds(5);
  for (int b = 7; b >= 0; b--) {
    digitalWrite(PIN_EPD_MOSI, (cmd >> b) & 1);
    delayMicroseconds(2);
    digitalWrite(PIN_EPD_SCLK, HIGH);
    delayMicroseconds(2);
    digitalWrite(PIN_EPD_SCLK, LOW);
  }
  digitalWrite(PIN_EPD_DC, HIGH);
  pinMode(PIN_EPD_MOSI, INPUT);
  delayMicroseconds(5);
  for (int i = 0; i < len; i++) {
    uint8_t v = 0;
    for (int b = 7; b >= 0; b--) {
      digitalWrite(PIN_EPD_SCLK, HIGH);
      delayMicroseconds(2);
      if (digitalRead(PIN_EPD_MOSI)) v |= (1 << b);
      digitalWrite(PIN_EPD_SCLK, LOW);
      delayMicroseconds(2);
    }
    out[i] = v;
  }
  digitalWrite(PIN_EPD_CS, HIGH);
  pinMode(PIN_EPD_MOSI, OUTPUT);
}

void epdWaitBusy();
void probeEpdPanel() {
  pinMode(PIN_EPD_BUSY, INPUT_PULLUP);
  pinMode(PIN_EPD_RST, OUTPUT);
  digitalWrite(PIN_EPD_RST, LOW); delay(10);
  digitalWrite(PIN_EPD_RST, HIGH); delay(10);
  epdWaitBusy();

  uint8_t rev[3] = {0};
  uint8_t id[10] = {0};
  epdRead3Wire(0x70, rev, 3);
  epdRead3Wire(0x2E, id, 10);

  if (rev[0] == 0x07 && rev[1] == 0x01 && rev[2] == 0x01) {
    snprintf(panelInfo, sizeof(panelInfo), "SE0400NQW47 (70:%02X%02X%02X)", rev[0], rev[1], rev[2]);
  } else {
    snprintf(panelInfo, sizeof(panelInfo), "ID:%02X%02X%02X 70:%02X%02X%02X", id[0], id[1], id[2], rev[0], rev[1], rev[2]);
  }
}

void epdCmd(uint8_t c) { digitalWrite(PIN_EPD_DC, LOW); digitalWrite(PIN_EPD_CS, LOW); SPI.transfer(c); digitalWrite(PIN_EPD_CS, HIGH); }
void epdData(uint8_t d) { digitalWrite(PIN_EPD_DC, HIGH); digitalWrite(PIN_EPD_CS, LOW); SPI.transfer(d); digitalWrite(PIN_EPD_CS, HIGH); }
void epdDataBuf(const uint8_t* b, size_t l) { digitalWrite(PIN_EPD_DC, HIGH); digitalWrite(PIN_EPD_CS, LOW); SPI.writeBytes(b, l); digitalWrite(PIN_EPD_CS, HIGH); }
void epdWaitBusy() { uint32_t t0 = millis(); while (digitalRead(PIN_EPD_BUSY) == LOW && millis() - t0 < 4000) delay(2); }

void epdRefresh(bool fast) {
  pinMode(PIN_EPD_CS, OUTPUT); digitalWrite(PIN_EPD_CS, HIGH);
  pinMode(PIN_EPD_DC, OUTPUT); digitalWrite(PIN_EPD_DC, HIGH);
  pinMode(PIN_EPD_BUSY, INPUT_PULLUP);
  pinMode(PIN_EPD_RST, OUTPUT);
  digitalWrite(PIN_EPD_RST, LOW); delay(10); digitalWrite(PIN_EPD_RST, HIGH); delay(10);

  epdCmd(0x00); epdData(0x27); epdData(0x09); delay(10);
  epdCmd(0x83); { uint8_t d[] = {0x00,0x00,0x03,0x1F,0x00,0xC8,0x02,0xA8,0x01}; epdDataBuf(d, 9); }
  epdCmd(0x01); { uint8_t d[] = {0x07,0xF0,0x22,0x20,0x78,0x22}; epdDataBuf(d, 6); }
  epdCmd(0x06); { uint8_t d[] = {0x0F,0x8B,0x93,0xC1}; epdDataBuf(d, 4); }
  epdCmd(0xE7); epdData(0xC1);
  epdCmd(0x50); epdData(0x77);
  epdCmd(0x62); { uint8_t d[] = {0x98,0x98,0x98,0x75,0xCA,0xB2,0x98,0x7E}; epdDataBuf(d, 8); }
  epdCmd(0xE0); epdData(0x10);
  epdCmd(0x65); { uint8_t d[] = {0x00,0x00,0x00,0x00}; epdDataBuf(d, 4); }
  epdCmd(0x30); epdData(0x04);
  epdCmd(0x82); epdData(0x28);
  epdCmd(0xE9); epdData(0x01); delay(10); epdWaitBusy();

  epdCmd(0x10);
  static const uint8_t sp[16] = {0x00,0x01,0x04,0x05,0x10,0x11,0x14,0x15,0x40,0x41,0x44,0x45,0x50,0x51,0x54,0x55};
  uint8_t row2b[200];
  for (uint32_t i = 0; i < FB_SIZE; i += 100) {
    for (int j = 0; j < 100; j++) {
      uint8_t o = fbOld[i + j], n = fbNew[i + j];
      uint16_t p = (((sp[o >> 4] << 8) | sp[o & 0x0F]) << 1) | ((sp[n >> 4] << 8) | sp[n & 0x0F]);
      row2b[2 * j] = p >> 8; row2b[2 * j + 1] = p & 0xFF;
    }
    epdDataBuf(row2b, 200);
  }
  epdCmd(0x20); epdDataBuf(fast ? LUT_PICCO_SE0400_FAST : LUT_PICCO_SE0400_FULL, 535);
  epdCmd(0x04); epdData(0x00); delay(10); epdWaitBusy();
  epdCmd(0x12); epdData(0x00); delay(10); epdWaitBusy();
  epdCmd(0x02); epdData(0x00); delay(10); epdWaitBusy();
  epdCmd(0x07); epdData(0xA5);
  memcpy(fbOld, fbNew, FB_SIZE);
}

void initTouch() {
  pinMode(PIN_TOUCH_INT, INPUT_PULLUP);
  pinMode(PIN_TOUCH_RST, OUTPUT);
  digitalWrite(PIN_TOUCH_RST, HIGH); delay(1);
  digitalWrite(PIN_TOUCH_RST, LOW);  delay(10);
  digitalWrite(PIN_TOUCH_RST, HIGH); delay(50);

  uint8_t buf[64], mode = 0;
  for (int i = 0; i < 3 && mode == 0; i++) {
    Wire.beginTransmission(0x24); Wire.write(0x01); Wire.write(0x00);
    if (Wire.endTransmission() != 0) { delay(80); continue; }
    uint32_t t0 = millis();
    while (digitalRead(PIN_TOUCH_INT) != LOW && millis() - t0 < 250) delay(1);
    if (Wire.requestFrom((uint8_t)0x24, (uint8_t)2) == 2) {
      uint16_t len = Wire.read() | ((uint16_t)Wire.read() << 8);
      if (len >= 3 && len <= 64 && Wire.requestFrom((uint8_t)0x24, (uint8_t)len) == len) {
        for (uint8_t k = 0; k < len; k++) buf[k] = Wire.read();
        mode = buf[2];
      }
    }
  }
  if (mode == 0xFF) {
    uint8_t pkt[] = {0x04,0x00,0x0B,0x00,0x40,0x00,0x01,0x3B,0x00,0x00,0xF5,0x2C,0x17};
    Wire.beginTransmission(0x24); Wire.write(pkt, sizeof(pkt)); Wire.endTransmission();
    delay(50);
  }
  uint8_t wake[] = {0x05,0x00,0x00,0x08};
  Wire.beginTransmission(0x24); Wire.write(wake, sizeof(wake)); Wire.endTransmission();
}

void pollTouch() {
  if (digitalRead(PIN_TOUCH_INT) != LOW) return;
  if (Wire.requestFrom((uint8_t)0x24, (uint8_t)2) != 2) return;
  uint16_t len = Wire.read() | ((uint16_t)Wire.read() << 8);
  if (len < 2) return;
  if (len > 64) { uint8_t d = Wire.requestFrom((uint8_t)0x24, (uint8_t)32); while (d--) Wire.read(); return; }
  uint8_t buf[64];
  if (Wire.requestFrom((uint8_t)0x24, (uint8_t)len) != len) return;
  for (uint8_t i = 0; i < len; i++) buf[i] = Wire.read();
  if (len >= 17 && buf[2] == 0x01 && (buf[5] & 0x1F) > 0 && (((buf[8] >> 5) & 3) != 3)) {
    uint16_t rx = buf[9] | ((uint16_t)buf[10] << 8);
    uint16_t ry = buf[11] | ((uint16_t)buf[12] << 8);
    if (rx <= 480 && ry <= 800) { tchPressed = true; lastTchX = 480 - rx; lastTchY = 800 - ry; }
  } else if (len >= 7 && buf[2] == 0x01) {
    tchPressed = false;
  }
}

void renderDiagnostics(bool fast) {
  memset(fbNew, 0xFF, FB_SIZE);
  char line[64];

  drawStr(16, 16, "PICCO HARDWARE TESTER", 2);
  for (int x = 16; x < 464; x++) setPx(x, 40, true);

  char i2cStr[48] = "I2C:";
  for (uint8_t a = 1; a < 127; a++) {
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) {
      char h[8]; snprintf(h, sizeof(h), " 0x%02X", a);
      if (strlen(i2cStr) + 6 < sizeof(i2cStr)) strcat(i2cStr, h);
    }
  }
  drawStr(16, 50, i2cStr, 2);
  char epdLine[64];
  snprintf(epdLine, sizeof(epdLine), "EPD: %s", panelInfo);
  drawStr(16, 74, epdLine, 2);

  uint32_t mv = analogReadMilliVolts(PIN_BAT_ADC);
  float vbat = (mv / 1000.0f) * 1.977f;
  uint8_t r1 = 0, r8 = 0;
  bool hasAw = i2cReadReg(0x49, 0x01, r1) && i2cReadReg(0x49, 0x08, r8);
  snprintf(line, sizeof(line), "BAT: %.3fV (ADC %lumV)", vbat, (unsigned long)mv);
  drawStr(16, 104, line, 2);
  snprintf(line, sizeof(line), "AW32001: %s R1=%02X R8=%02X", hasAw ? "OK" : "ERR", r1, r8);
  drawStr(16, 130, line, 2);
  snprintf(line, sizeof(line), "USB=%d CHG=%d CEB=%d", (r8 >> 1) & 1, (r8 >> 3) & 3, (r1 >> 3) & 1);
  drawStr(16, 156, line, 2);

  snprintf(line, sizeof(line), "PSRAM: %u KB free", (unsigned)(ESP.getFreePsram() / 1024));
  drawStr(16, 190, line, 2);
  snprintf(line, sizeof(line), "SDMMC: %s (%llu MB)", sdOk ? "OK" : "NONE", sdSizeMb);
  drawStr(16, 216, line, 2);

  snprintf(line, sizeof(line), "BTN: PWR=%d UP=%d DN=%d OK=%d",
           digitalRead(PIN_BTN_POWER)==LOW, digitalRead(PIN_BTN_UP)==LOW,
           digitalRead(PIN_BTN_DOWN)==LOW, digitalRead(PIN_BTN_CONFIRM)==LOW);
  drawStr(16, 250, line, 2);
  snprintf(line, sizeof(line), "SLIDE(GPIO6): %s", digitalRead(PIN_SLIDE_SW)==LOW ? "LOW" : "HIGH");
  drawStr(16, 276, line, 2);

  const char* flNames[] = {"OFF", "COOL 50%", "WARM 50%", "MAX 100%"};
  snprintf(line, sizeof(line), "LED(0x38): %s", flNames[flMode]);
  drawStr(16, 310, line, 2);
  snprintf(line, sizeof(line), "TOUCH: %s X=%u Y=%u", tchPressed ? "DOWN" : "UP  ", lastTchX, lastTchY);
  drawStr(16, 336, line, 2);

  for (int x = 16; x < 464; x++) setPx(x, 660, true);
  drawStr(16, 676, "[UP]   Cycle LED 0x38", 2);
  drawStr(16, 704, "[DOWN] Toggle AW32001 CEB", 2);
  drawStr(16, 732, "[OK]   Full Refresh EPD", 2);
  drawStr(16, 760, "[PWR]  Sleep / 3s Off", 2);

  if (lastTchX > 0 || lastTchY > 0) drawCross(lastTchX, lastTchY);
  epdRefresh(fast);
}

bool isUsbConnected() {
  return (bool)Serial;
}

void printSerialReport() {
  if (!isUsbConnected()) return;
  uint32_t mv = analogReadMilliVolts(PIN_BAT_ADC);
  float vbat = (mv / 1000.0f) * 1.977f;
  uint8_t r1 = 0, r8 = 0;
  bool hasAw = i2cReadReg(0x49, 0x01, r1) && i2cReadReg(0x49, 0x08, r8);
  const char* flNames[] = {"OFF", "COOL_50", "WARM_50", "MAX_100"};
  Serial.printf("[STAT] EPD=%s | BAT=%.3fV (%lumV) | AW32001=%s R01=0x%02X R08=0x%02X (USB=%d CHG=%d CEB=%d) | LED=%s | TOUCH=%d(%u,%u) | BTN=%d%d%d%d SLIDE=%d\n",
                panelInfo, vbat, (unsigned long)mv, hasAw ? "OK" : "ERR", r1, r8,
                (r8 >> 1) & 1, (r8 >> 3) & 3, (r1 >> 3) & 1,
                flNames[flMode], tchPressed, lastTchX, lastTchY,
                digitalRead(PIN_BTN_POWER)==LOW, digitalRead(PIN_BTN_UP)==LOW,
                digitalRead(PIN_BTN_DOWN)==LOW, digitalRead(PIN_BTN_CONFIRM)==LOW,
                digitalRead(PIN_SLIDE_SW)==LOW);
}

void handleUsbSerial(bool& dirty) {
  if (!isUsbConnected()) return;
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r' || c == ' ') continue;
    if (c == 'h' || c == '?') {
      Serial.println("[HELP] USB Commands: [s]=I2C+AW32001 dump | [l]=Cycle LED 0x38 | [c]=Toggle CEB | [f]=Full EPD | [d]=Flash partitions | [z]=Deep Sleep");
    } else if (c == 's') {
      Serial.print("[I2C] Active devices:");
      for (uint8_t a = 1; a < 127; a++) { Wire.beginTransmission(a); if (Wire.endTransmission() == 0) Serial.printf(" 0x%02X", a); }
      Serial.print("\n[AW32001] Registers:");
      for (uint8_t r = 0; r <= 0x0B; r++) { uint8_t v = 0; if (i2cReadReg(0x49, r, v)) Serial.printf(" %02X=%02X", r, v); }
      Serial.println();
    } else if (c == 'l') {
      flMode = (flMode + 1) & 3; setFrontlightMode(flMode); dirty = true;
    } else if (c == 'c') {
      chgEnable = !chgEnable; uint8_t r1 = 0;
      if (i2cReadReg(0x49, 0x01, r1)) i2cWriteReg(0x49, 0x01, chgEnable ? (r1 & ~0x08) : (r1 | 0x08));
      dirty = true;
    } else if (c == 'f') {
      renderDiagnostics(false);
    } else if (c == 'd') {
      const esp_partition_t* run = esp_ota_get_running_partition();
      Serial.printf("[FLASH] Running partition: %s (0x%lX)\n", run ? run->label : "?", run ? (unsigned long)run->address : 0);
      esp_partition_iterator_t it = esp_partition_find(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_ANY, NULL);
      while (it) { const esp_partition_t* p = esp_partition_get(it); Serial.printf("  - APP: %-12s 0x%06lX (%lu KB)\n", p->label, (unsigned long)p->address, (unsigned long)(p->size/1024)); it = esp_partition_next(it); }
    } else if (c == 'z') {
      Serial.println("[PWR] Entering Deep Sleep (wake with POWER button)..."); Serial.flush();
      setFrontlightMode(0); SD_MMC.end(); digitalWrite(PIN_PERIPH_EN, HIGH);
      gpio_hold_en((gpio_num_t)PIN_PERIPH_EN); gpio_hold_en((gpio_num_t)PIN_POWER_LATCH);
      esp_sleep_enable_ext0_wakeup((gpio_num_t)PIN_BTN_POWER, 0); esp_deep_sleep_start();
    }
  }
}

void setup() {
  gpio_hold_dis((gpio_num_t)PIN_POWER_LATCH);
  gpio_hold_dis((gpio_num_t)PIN_PERIPH_EN);
  pinMode(PIN_POWER_LATCH, OUTPUT); digitalWrite(PIN_POWER_LATCH, HIGH);
  pinMode(PIN_PERIPH_EN, OUTPUT);   digitalWrite(PIN_PERIPH_EN, LOW);

  pinMode(PIN_BTN_POWER, INPUT_PULLUP);
  pinMode(PIN_BTN_UP, INPUT_PULLUP);
  pinMode(PIN_BTN_DOWN, INPUT_PULLUP);
  pinMode(PIN_BTN_CONFIRM, INPUT_PULLUP);
  pinMode(PIN_SLIDE_SW, INPUT_PULLUP);
  pinMode(PIN_BAT_ADC, ANALOG);
  analogSetPinAttenuation(PIN_BAT_ADC, ADC_11db);

  Serial.begin(115200);
  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL, 400000);

  fbNew = (uint8_t*)heap_caps_malloc(FB_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  fbOld = (uint8_t*)heap_caps_malloc(FB_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  memset(fbNew, 0xFF, FB_SIZE); memset(fbOld, 0xFF, FB_SIZE);

  uint8_t r5 = 0, r1 = 0;
  if (i2cReadReg(0x49, 0x05, r5)) i2cWriteReg(0x49, 0x05, r5 & 0x9F);
  if (i2cReadReg(0x49, 0x01, r1)) i2cWriteReg(0x49, 0x01, r1 & ~0x08);

  pinMode(PIN_SD_CD, INPUT_PULLUP);
  if (digitalRead(PIN_SD_CD) == LOW) {
    SD_MMC.setPins(PIN_SD_CLK, PIN_SD_CMD, PIN_SD_D0, PIN_SD_D1, PIN_SD_D2, PIN_SD_D3);
    if (SD_MMC.begin("/sdcard", false, false, SDMMC_FREQ_DEFAULT)) { sdOk = true; sdSizeMb = SD_MMC.cardSize() / (1024 * 1024); }
  }

  initTouch();
  setFrontlightMode(0);
  probeEpdPanel();
  SPI.begin(PIN_EPD_SCLK, -1, PIN_EPD_MOSI, PIN_EPD_CS);
  SPI.beginTransaction(SPISettings(20000000, MSBFIRST, SPI_MODE0));
  renderDiagnostics(false);
  delay(800);
  Serial.println("\n=== PICCO USB TESTER READY (type 'h' + Enter for help) ===");
  printSerialReport();
}

void loop() {
  static uint32_t lastRefresh = 0;
  bool dirty = false;
  handleUsbSerial(dirty);

  bool prevTch = tchPressed;
  uint16_t px = lastTchX, py = lastTchY;
  pollTouch();
  if (tchPressed != prevTch || (tchPressed && (abs((int)lastTchX - (int)px) > 15 || abs((int)lastTchY - (int)py) > 15))) dirty = true;

  if (digitalRead(PIN_BTN_UP) == LOW) { flMode = (flMode + 1) & 3; setFrontlightMode(flMode); dirty = true; delay(220); }
  if (digitalRead(PIN_BTN_DOWN) == LOW) {
    chgEnable = !chgEnable; uint8_t r1 = 0;
    if (i2cReadReg(0x49, 0x01, r1)) i2cWriteReg(0x49, 0x01, chgEnable ? (r1 & ~0x08) : (r1 | 0x08));
    dirty = true; delay(220);
  }
  if (digitalRead(PIN_BTN_CONFIRM) == LOW) { renderDiagnostics(false); lastRefresh = millis(); delay(250); return; }
  if (digitalRead(PIN_BTN_POWER) == LOW) {
    uint32_t t0 = millis();
    while (digitalRead(PIN_BTN_POWER) == LOW) {
      if (millis() - t0 > 3000) { digitalWrite(PIN_PERIPH_EN, HIGH); digitalWrite(PIN_POWER_LATCH, LOW); while (1) delay(100); }
      delay(10);
    }
    setFrontlightMode(0); SD_MMC.end(); digitalWrite(PIN_PERIPH_EN, HIGH);
    gpio_hold_en((gpio_num_t)PIN_PERIPH_EN); gpio_hold_en((gpio_num_t)PIN_POWER_LATCH);
    esp_sleep_enable_ext0_wakeup((gpio_num_t)PIN_BTN_POWER, 0); esp_deep_sleep_start();
  }

  if (dirty || millis() - lastRefresh > 2500) {
    printSerialReport();
    renderDiagnostics(true);
    lastRefresh = millis();
  }
  delay(10);
}
