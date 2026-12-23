#pragma once

#include <Arduino.h>

// ──────────────────────────────────────────────
// GitHub Releases auto-updater.
// Every g_settings.updateIntervalSec seconds (0 = disabled) a background task
// fetches https://api.github.com/repos/<OTA_REPO>/releases/latest and, when
// the release is newer, downloads firmware.bin into the inactive partition
// while alert polling continues. The image is only accepted when
// firmware.bin.sig is a valid signature (see ota_key.h). An installed update
// reboots only when no alert is active.
//
// A newly installed image boots on trial and is rolled back unless it gets
// valid data from Pikud HaOref (healthTick).
// ──────────────────────────────────────────────
namespace ota {

void begin();       // once in setup(): signature self-test, trial detection
void healthTick();  // every loop(), in every mode
void tick(bool allowAuto = true);   // every loop(); allowAuto=false in portal mode
void checkNow();    // queue an immediate check (portal button / serial 'u')
void verifyNow();   // download and verify the latest release without installing it
bool installing();  // an update is being downloaded and written

String status();    // diagnostics as JSON (used by the /status route)

}  // namespace ota
