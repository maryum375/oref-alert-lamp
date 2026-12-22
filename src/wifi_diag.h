#pragma once

#include <ArduinoJson.h>

// Wi-Fi link diagnostics: disconnects (with the reason the chip reports),
// beacon timeouts and access-point / channel changes. Observation only: it
// never changes how the lamp connects.
namespace wifidiag {
void begin();                 // register the event handlers (call once, before WiFi starts)
void tick();                  // log what happened since the last call (main task)
void fill(JsonObject out);    // counters for /status
}  // namespace wifidiag
