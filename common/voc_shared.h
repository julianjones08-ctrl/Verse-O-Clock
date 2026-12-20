#pragma once
#include <Arduino.h>

// Device must implement this to init SPI/display and set rotation.
void vocDeviceBegin();

// Deep sleep (Daily verse mode). The panel is already hibernating when
// vocDevicePreSleep() runs: park the display pins so nothing floats or wakes
// it while the chip sleeps. vocDevicePostWake() runs first thing at start-up,
// before vocDeviceBegin(): release those pins, and return 1 if the panel was
// still in its deep sleep, 0 if it was not, -1 if the device cannot tell.
// Devices that have not been tested with deep sleep leave these empty.
void vocDevicePreSleep();
int  vocDevicePostWake();

namespace voc {
  void setup();
  void loop();
}
