#include <Arduino.h>
#include <SPI.h>
#include <GxEPD2_BW.h>
#include <Fonts/FreeSans9pt7b.h>
#include <Fonts/FreeSans12pt7b.h>
#include <Fonts/FreeSans18pt7b.h>
#include <Fonts/FreeSans24pt7b.h>

#include <driver/gpio.h>

#include "verseoclock_version.h"
#include "../../common/voc_shared.h"

// -----------------------
// Pins (device-specific)
// -----------------------
static const int PIN_EPD_CS   = D1;
static const int PIN_EPD_DC   = D3;
static const int PIN_EPD_RST  = D0;
// BUSY is on D2 (GPIO4), low while the panel is working. It was D4 here
// before, which is not connected on this board: the firmware never waited for
// a refresh to finish, and the panel's "power off" was sent mid-refresh and
// ignored. (Measured on the panel: D4 follows the chip's own pull resistors,
// D2 goes low for the 1.6 s of a refresh.)
static const int PIN_EPD_BUSY = D2;

static const int PIN_SPI_SCK  = D8;
static const int PIN_SPI_MISO = D9;
static const int PIN_SPI_MOSI = D10;

// -----------------------
// Display instance (device-specific)
// -----------------------
GxEPD2_BW<GxEPD2_750_GDEY075T7, GxEPD2_750_GDEY075T7::HEIGHT> g_display(
  GxEPD2_750_GDEY075T7(PIN_EPD_CS, PIN_EPD_DC, PIN_EPD_RST, PIN_EPD_BUSY)
);

// Device hook called by shared core.
void vocDeviceBegin() {
  SPI.begin(PIN_SPI_SCK, PIN_SPI_MISO, PIN_SPI_MOSI);
  g_display.init(0);
  // Core expects landscape orientation
  g_display.setRotation(0);
}

// Deep sleep hooks (Daily verse mode). RST and CS are held high through deep
// sleep so the hibernating panel is neither reset nor selected by a floating
// pin. Both are RTC-domain pins on the ESP32-C3, so the hold costs nothing.
void vocDevicePreSleep() {
  pinMode(PIN_EPD_RST, OUTPUT);
  digitalWrite(PIN_EPD_RST, HIGH);
  pinMode(PIN_EPD_CS, OUTPUT);
  digitalWrite(PIN_EPD_CS, HIGH);
  gpio_hold_en((gpio_num_t)PIN_EPD_RST);
  gpio_hold_en((gpio_num_t)PIN_EPD_CS);
}

int vocDevicePostWake() {
  // The panel holds BUSY low for as long as it is in deep sleep.
  pinMode(PIN_EPD_BUSY, INPUT);
  int slept = (digitalRead(PIN_EPD_BUSY) == LOW) ? 1 : 0;
  gpio_hold_dis((gpio_num_t)PIN_EPD_RST);
  gpio_hold_dis((gpio_num_t)PIN_EPD_CS);
  return slept;
}

// This device's deep sleep has been tested: offer (and default to) Daily verse mode.
#define VOC_DAILY_SUPPORTED 1

// Provide the shared code a name for the concrete display object.
#define VOC_DISPLAY g_display
#include "../../common/voc_shared.ino"
#undef VOC_DISPLAY

void setup() {
  voc::setup();
}

void loop() {
  voc::loop();
}
