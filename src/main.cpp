
#include <Arduino.h>
#include <ESPmDNS.h>
#include <WiFi.h>

#include "alerts.h"
#include "areas_data.h"
#include "led.h"
#include "log.h"
#include "ota.h"
#include "portal.h"
#include "settings.h"
#include "version.h"
#include "wifi_diag.h"

// ──────────────────────────────────────────────
// Hardware / behaviour constants
// ──────────────────────────────────────────────
const int BOOT_BTN_PIN = 9;           // "BOOT" button on the C6-DevKitC-1, active LOW.
                                      // Hold it while resetting → open the portal
                                      // without erasing the stored configuration.
const uint32_t WIFI_TIMEOUT_MS = 20000;   // give up joining after 20 s → portal
const uint32_t WIFI_RETRY_MS = 30000;     // fallback reconnect if the core's own retry stalls
const uint32_t WIFI_DOWN_TO_PORTAL_MS = 120000;  // unreachable for 2 min → portal
const uint32_t STATUS_MS = 10000;
// Portal opened because WiFi failed: keep trying the saved network.
const uint32_t RECOVER_RETRY_MS = 30000;
const uint32_t RECOVER_RETRY_BUSY_MS = 120000;  // a client is on the AP: retry less often
const uint32_t RECOVER_BUSY_MAX_MS = 300000;    // ...but never hold monitoring off forever

// Log tags (see log.h) – the bracketed prefix of the old Serial.println calls
static const char* TAG_BOOT = "boot";
static const char* TAG_CFG = "cfg";
static const char* TAG_HINT = "hint";
static const char* TAG_MDNS = "mdns";
static const char* TAG_PORTAL = "portal";
static const char* TAG_STATUS = "status";
static const char* TAG_WIFI = "wifi";

enum class State { PORTAL, WIFI_WAITING, RUNNING };

State state = State::PORTAL;
uint32_t wifiStartedAt = 0;
uint32_t disconnectedSince = 0;
uint32_t lastWifiRetryAt = 0;
uint32_t lastStatusAt = 0;
bool portalAutoRecover = false;
uint32_t lastRecoverTryAt = 0;
uint32_t recoveredSince = 0;

void startWifi() {
  LOGI(TAG_WIFI, "connecting to '" + g_settings.ssid + "' …");
  // Stored by the core and re-applied on every STA start (portal AP+STA too).
  WiFi.setSleep(g_settings.wifiSleep);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(g_settings.ssid.c_str(), g_settings.pass.c_str());
  wifiStartedAt = millis();
  state = State::WIFI_WAITING;
  led::setMode(LedMode::CONNECTING);
}

void startPortal(const char* reason, bool autoRecover = false) {
  portalAutoRecover = autoRecover;
  lastRecoverTryAt = millis();
  recoveredSince = 0;
  LOGI(TAG_PORTAL, String(reason));
  portal::begin();
  state = State::PORTAL;
  led::setMode(LedMode::PORTAL);
  // Opened on demand: still join the saved network so alerts keep working.
  if (g_settings.hasWifi() && WiFi.status() != WL_CONNECTED)
    WiFi.begin(g_settings.ssid.c_str(), g_settings.pass.c_str());
}

void onWifiUp() {
  LOGI(TAG_WIFI, "connected, IP " + WiFi.localIP().toString() +
                     " RSSI " + String(WiFi.RSSI()) + " dBm");
  alerts::begin();
  portalAutoRecover = false;
  disconnectedSince = 0;
  lastWifiRetryAt = 0;
  state = State::RUNNING;

  portal::beginRuntime();
  if (MDNS.begin("alertlamp")) {
    MDNS.addService("http", "tcp", 80);
    LOGI(TAG_MDNS, "http://alertlamp.local/");
  }
}

// Leave a failure-opened portal as soon as the saved network is back, so a slow
// router after a power cut cannot leave the lamp unmonitored.
void portalRecoverTick() {
  if (!portalAutoRecover) return;
  uint32_t now = millis();
  bool busy = WiFi.softAPgetStationNum() > 0;

  if (WiFi.status() == WL_CONNECTED && WiFi.SSID() == g_settings.ssid) {
    if (!recoveredSince) recoveredSince = now ? now : 1;
    if (busy && (uint32_t)(now - recoveredSince) < RECOVER_BUSY_MAX_MS) return;
    LOGI(TAG_WIFI, "saved network is back - leaving the portal");
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_STA);
    onWifiUp();
    return;
  }
  recoveredSince = 0;
  if (WiFi.status() == WL_CONNECTED) return;  // user is testing another network
  if ((uint32_t)(now - lastRecoverTryAt) < (busy ? RECOVER_RETRY_BUSY_MS : RECOVER_RETRY_MS)) return;
  lastRecoverTryAt = now;
  LOGI(TAG_WIFI, "portal: retrying the saved network");
  WiFi.begin(g_settings.ssid.c_str(), g_settings.pass.c_str());
}

void printStatus() {
  LOGI(TAG_STATUS,
       String("wifi=") + (WiFi.status() == WL_CONNECTED ? "up" : "DOWN") +
           " heap=" + ESP.getFreeHeap() +
           " alerts=" + (alerts::primaryActive() ? "PRIMARY" : "-") +
           (alerts::secondaryActive() ? " SECONDARY" : "") +
           (alerts::preWarningActive() ? " PRE" : "") + " | " + alerts::status());
}

bool areaExists(const String& name) {
  for (int i = 0; i < AREAS_COUNT; i++) {
    if (name == AREAS[i].label) return true;
  }
  return false;
}

void validateAreas(const char* kind, const std::vector<String>& areas) {
  for (const String& a : areas) {
    if (areaExists(a)) {
      LOGD(TAG_CFG, String(kind) + " area OK: '" + a + "'");
    } else {
      LOGW(TAG_CFG, String("WARNING: ") + kind + " '" + a +
                        "' is NOT an official oref area label – it will never match!");
    }
  }
}

// Serial test console: p/s inject a fake alert through the real matching
// code, c clears it, o reopens the portal, ? prints status.
void handleSerial() {
  while (Serial.available()) {
    char c = Serial.read();
    switch (c) {
      case 'p': alerts::simulatePrimary(); break;
      case 's': alerts::simulateSecondary(); break;
      case 'c': alerts::clearSimulation(); break;
      case 'o': startPortal("opened by serial command"); break;
      case 'u': ota::checkNow(); Serial.println("[ota] update check requested"); break;
      case '?': printStatus(); break;
      case '\n': case '\r': case ' ': break;
      default:
        Serial.println("commands: p=sim primary  s=sim secondary  c=clear  o=open portal  u=check update  ?=status");
    }
  }
}

// ══════════════════════════════════════════════
// setup
// ══════════════════════════════════════════════
void setup() {
  // Never let logging stall the lamp: if a USB host stops reading, a write would
  // otherwise block for up to 2 s and delay alert polling.
  Serial.setTxBufferSize(4096);
  Serial.begin(115200);
  Serial.setTxTimeoutMs(0);
  delay(150);
  Serial.println();
  Serial.println("=== Homefront Alert Lamp v" FW_VERSION " ===");

  cfg::load();
  logger::begin();  // pick up the persisted log capture level (NVS)
  LOGI(TAG_CFG, cfg::dump());
  validateAreas("primary", g_settings.primary);
  validateAreas("secondary", g_settings.secondary);
  for (const std::vector<String>* v : {&g_settings.regionP, &g_settings.regionS})
    for (const String& r : *v) {
      bool ok = false;
      for (int i = 0; i < AREAS_DISTRICT_COUNT; i++) if (r == AREAS_DISTRICTS[i]) ok = true;
      if (!ok) LOGW(TAG_CFG, "WARNING: region '" + r + "' is not in the official list and will never match!");
    }

  ota::begin();       // signature self-test; is this image on trial after an update?
  wifidiag::begin();  // before WiFi starts, so the first association is seen too
  led::begin(g_settings.ledPin, g_settings.ledCount, g_settings.ledBri);
  led::update();  // boot flash proves the LED wiring works

  pinMode(BOOT_BTN_PIN, INPUT_PULLUP);
  delay(20);
  bool btnHeld = digitalRead(BOOT_BTN_PIN) == LOW;
  if (btnHeld) LOGI(TAG_BOOT, "BOOT button held");

  if (!g_settings.isComplete() || btnHeld) {
    startPortal(g_settings.isComplete() ? "opened by BOOT button"
                                        : "first run / incomplete configuration");
  } else {
    startWifi();
  }

  LOGI(TAG_HINT,
       "serial commands: p=sim primary alert  s=sim secondary  c=clear  "
       "o=open portal  u=check update  ?=status");
}

// ══════════════════════════════════════════════
// loop – fully non-blocking: the LED keeps animating
// while WiFi and HTTP do their thing.
// ══════════════════════════════════════════════
void loop() {
  handleSerial();
  led::update();
  wifidiag::tick();
  ota::healthTick();  // keep or roll back a freshly installed update

  if (portal::active()) {
    portal::tick();
    portalRecoverTick();
    // Keep protecting while the portal is open (needs a joined network).
    alerts::tick();
    if (alerts::primaryActive()) led::setMode(LedMode::ALERT_PRIMARY);
    else if (alerts::secondaryActive() || alerts::preWarningActive()) led::setMode(LedMode::ALERT_SECONDARY);
    else led::setMode(LedMode::PORTAL);
    ota::tick(false);   // manual "check now" only; never auto-install while configuring
    return;
  }

  uint32_t now = millis();

  if (state == State::WIFI_WAITING) {
    if (WiFi.status() == WL_CONNECTED) {
      onWifiUp();
    } else if (now - wifiStartedAt > WIFI_TIMEOUT_MS) {
      // Don't wipe the credentials: bring the portal up so the user can
      // correct them (the previous firmware deleted them on failure).
      startPortal("WiFi connection failed", true);
    }
    return;
  }

  // ── RUNNING ──
  if (state == State::RUNNING && WiFi.status() != WL_CONNECTED) {
    if (!disconnectedSince) {
      disconnectedSince = now ? now : 1;
      lastWifiRetryAt = now;  // the first fallback waits a full WIFI_RETRY_MS
      LOGW(TAG_WIFI, "lost - the core is reconnecting");
    }

    if (now - disconnectedSince > WIFI_DOWN_TO_PORTAL_MS) {
      startPortal("WiFi unreachable for 2 minutes", true);
      return;
    }

    // The core's auto-reconnect retries by itself. Forcing WiFi.reconnect()
    // as well used to cancel its attempt halfway, and added an ASSOC_LEAVE that
    // hid the real reason. Only step in when the core has stopped (it gives up
    // on some reasons, e.g. a refused association).
    if (now - lastWifiRetryAt > WIFI_RETRY_MS) {
      lastWifiRetryAt = now;
      LOGW(TAG_WIFI, "still down after " + String((now - disconnectedSince) / 1000) +
                         " s - forcing a reconnect");
      WiFi.reconnect();
    }
    led::setMode(alerts::lampMode());  // an alert still being held, else steady orange
    return;
  }
  if (disconnectedSince)
    LOGI(TAG_WIFI, "reconnected after " + String((now - disconnectedSince) / 1000) +
                       " s, IP " + WiFi.localIP().toString());
  disconnectedSince = 0;

  portal::runtimeTick();
  alerts::tick();
  ota::tick();   // starts a background check; a download no longer blocks polling
  LedMode m = alerts::lampMode();
  if (m == LedMode::OFF && ota::installing()) m = LedMode::UPDATING;  // alerts and no-data win
  led::setMode(m);

  if (now - lastStatusAt >= STATUS_MS) {
    lastStatusAt = now;
    printStatus();
  }
}
