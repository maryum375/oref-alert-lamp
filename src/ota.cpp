#include "ota.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <Update.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_ota_ops.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <mbedtls/pk.h>
#include <mbedtls/sha256.h>

#include "alerts.h"
#include "log.h"
#include "ota_key.h"
#include "settings.h"
#include "version.h"

// The Arduino core marks a freshly installed image valid at boot unless this
// returns true. We keep it on trial instead and decide in healthTick().
extern "C" bool verifyRollbackLater() { return true; }

namespace {

// GitHub "get the latest published release" endpoint. Unauthenticated calls
// are rate-limited to 60/hour/IP, hence the 60 s floor on the interval.
const char* API_URL = "https://api.github.com/repos/" OTA_REPO "/releases/latest";

const char* TAG = "ota";

// Every network step has its own limit, so nothing can hang for minutes.
// The transfer runs in its own task: alert polling continues meanwhile.
const uint32_t CONNECT_TIMEOUT_MS = 10000;
const uint32_t HANDSHAKE_TIMEOUT_S = 15;   // TLS default is 120 s
const uint32_t READ_TIMEOUT_MS = 15000;
const uint32_t DL_TIMEOUT_MS = 240000;     // whole image
const uint32_t IDLE_TIMEOUT_MS = 20000;    // no bytes at all → stalled
const uint32_t TASK_STACK = 12288;
const size_t MAX_SIG = 128;                // a DER ECDSA P-256 signature is 70-72 bytes

// A new image stays on trial until it gets valid data from Pikud HaOref.
// If it is online this long without any, it is rolled back.
const uint32_t TRIAL_ONLINE_LIMIT_MS = 10UL * 60UL * 1000UL;

SemaphoreHandle_t lock = nullptr;  // guards the Strings below (read by /status)
String latestTag;      // newest release tag we saw ("" = never checked)
String lastError;
String lastVerify;     // result of the last verify-only run

uint32_t lastCheckAt = 0;
bool checkedOnce = false;
volatile uint32_t checks = 0;
volatile uint32_t fails = 0;
volatile int lastCode = 0;
volatile bool forceCheck = false;     // set by checkNow()
volatile bool verifyRequested = false;
volatile bool taskRunning = false;    // a check, download or verify is in progress
volatile bool updating = false;       // an install is being downloaded/written

bool trial = false;
uint32_t trialOnlineMs = 0;
uint32_t lastTrialTickAt = 0;
bool selfTestOk = false;

void setStr(String& dst, const String& v) {
  xSemaphoreTake(lock, portMAX_DELAY);
  dst = v;
  xSemaphoreGive(lock);
}

String getStr(const String& src) {
  xSemaphoreTake(lock, portMAX_DELAY);
  String v = src;
  xSemaphoreGive(lock);
  return v;
}

void fail(const String& e) {
  fails++;
  setStr(lastError, e);
  LOGE(TAG, e);
}

bool alertActive() {
  return alerts::primaryActive() || alerts::secondaryActive() || alerts::preWarningActive() ||
         alerts::simulating();
}

// Compare two "1.2.3" version strings (a leading 'v'/'V' is ignored).
// Returns -1 when a<b, 0 when equal, +1 when a>b.
int cmpVersion(String a, String b) {
  a.trim(); b.trim();
  if (a.startsWith("v") || a.startsWith("V")) a = a.substring(1);
  if (b.startsWith("v") || b.startsWith("V")) b = b.substring(1);
  for (int part = 0; part < 3; part++) {
    int da = a.indexOf('.'), db = b.indexOf('.');
    String pa = da < 0 ? a : a.substring(0, da);
    String pb = db < 0 ? b : b.substring(0, db);
    a = da < 0 ? "0" : a.substring(da + 1);
    b = db < 0 ? "0" : b.substring(db + 1);
    int va = pa.toInt(), vb = pb.toInt();
    if (va != vb) return va < vb ? -1 : 1;
  }
  return 0;
}

// ── signature ────────────────────────────────
bool verifySignature(const uint8_t hash[32], const uint8_t* sig, size_t sigLen, String& err) {
  mbedtls_pk_context pk;
  mbedtls_pk_init(&pk);
  int rc = mbedtls_pk_parse_public_key(&pk, (const unsigned char*)OTA_PUBKEY_PEM,
                                       sizeof(OTA_PUBKEY_PEM));  // PEM length includes the NUL
  if (rc == 0) rc = mbedtls_pk_verify(&pk, MBEDTLS_MD_SHA256, hash, 32, sig, sigLen);
  mbedtls_pk_free(&pk);
  if (rc != 0) {
    err = "signature rejected (mbedtls -0x" + String(-rc, HEX) + ")";
    return false;
  }
  return true;
}

// Same steps as an install: hash the body, then the tag, then verify.
bool runSelfTest() {
  mbedtls_sha256_context sha;
  uint8_t hash[32];
  mbedtls_sha256_init(&sha);
  mbedtls_sha256_starts(&sha, 0);
  mbedtls_sha256_update(&sha, (const uint8_t*)OTA_SELFTEST_BODY, strlen(OTA_SELFTEST_BODY));
  mbedtls_sha256_update(&sha, (const uint8_t*)OTA_SELFTEST_TAG, strlen(OTA_SELFTEST_TAG));
  mbedtls_sha256_finish(&sha, hash);
  mbedtls_sha256_free(&sha);
  String err;
  bool ok = verifySignature(hash, OTA_SELFTEST_SIG, sizeof(OTA_SELFTEST_SIG), err);
  // A tampered message must fail, or the verifier proves nothing.
  hash[0] ^= 1;
  String err2;
  bool forged = verifySignature(hash, OTA_SELFTEST_SIG, sizeof(OTA_SELFTEST_SIG), err2);
  if (!ok) LOGE(TAG, "signature self-test FAILED: " + err);
  else if (forged) LOGE(TAG, "signature self-test FAILED: a changed message was accepted");
  return ok && !forged;
}

// ── HTTP ─────────────────────────────────────
// TLS is not verified here; the image signature is what protects an install.
void prepare(WiFiClientSecure& client, HTTPClient& http) {
  client.setInsecure();
  client.setHandshakeTimeout(HANDSHAKE_TIMEOUT_S);
  http.setReuse(false);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  http.setConnectTimeout(CONNECT_TIMEOUT_MS);
  http.setTimeout(READ_TIMEOUT_MS);
  http.setUserAgent("oref-alert-lamp/" FW_VERSION);
}

// Read exactly `want` bytes of the body (or until it ends), giving each chunk
// to `sink`. Stops on the idle and total limits.
template <typename Sink>
bool readBody(HTTPClient& http, size_t want, uint32_t totalLimitMs, Sink sink, String& err) {
  WiFiClient* stream = http.getStreamPtr();
  uint8_t buf[1024];
  size_t got = 0, lastPct = 0;
  uint32_t t0 = millis(), lastByteAt = millis();
  while (got < want) {
    size_t avail = stream->available();
    if (avail) {
      size_t n = want - got;
      if (n > sizeof(buf)) n = sizeof(buf);
      if (n > avail) n = avail;
      int rd = stream->read(buf, n);
      if (rd <= 0) { err = "read error"; return false; }
      if (!sink(buf, (size_t)rd)) return false;
      got += rd;
      lastByteAt = millis();
      size_t pct = got * 100 / want;
      if (want > 4096 && pct >= lastPct + 10) {
        lastPct = pct - pct % 10;
        LOGD(TAG, "download " + String(pct) + "%");
      }
      continue;
    }
    if (!http.connected()) { err = "connection closed after " + String(got) + " of " + String(want) + " bytes"; return false; }
    if (millis() - lastByteAt > IDLE_TIMEOUT_MS) { err = "download stalled at " + String(got) + " bytes"; return false; }
    if (millis() - t0 > totalLimitMs) { err = "download timed out at " + String(got) + " bytes"; return false; }
    vTaskDelay(pdMS_TO_TICKS(5));
  }
  return true;
}

bool fetchSignature(const String& url, uint8_t* out, size_t& len, String& err) {
  WiFiClientSecure client;
  HTTPClient http;
  prepare(client, http);
  if (!http.begin(client, url)) { err = "signature: begin() failed"; return false; }
  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    err = "signature download HTTP " + String(code);
    http.end();
    return false;
  }
  int size = http.getSize();
  if (size <= 0 || size > (int)MAX_SIG) {
    err = "signature has an unexpected size (" + String(size) + ")";
    http.end();
    return false;
  }
  len = 0;
  bool ok = readBody(http, size, READ_TIMEOUT_MS, [&](const uint8_t* b, size_t n) {
    memcpy(out + len, b, n);
    len += n;
    return true;
  }, err);
  http.end();
  return ok;
}

// ── one check, run in its own task ───────────
void runCheck(bool verifyOnly) {
  checks++;
  WiFiClientSecure client;
  HTTPClient http;
  prepare(client, http);
  if (!http.begin(client, API_URL)) { fail("release lookup setup failed"); return; }
  http.addHeader("Accept", "application/vnd.github+json");

  uint32_t t0 = millis();
  int code = http.GET();
  lastCode = code;
  if (code != HTTP_CODE_OK) {
    String e = "release lookup HTTP " + String(code) + " (" + http.errorToString(code) + ")";
    if (code == 403 || code == 429) e += " (rate limited?)";
    http.end();
    fail(e);
    return;
  }
  String payload = http.getString();
  http.end();

  // Keep only what we use: release notes can be several KB.
  JsonDocument filter;
  filter["tag_name"] = true;
  filter["assets"][0]["name"] = true;
  filter["assets"][0]["size"] = true;
  filter["assets"][0]["browser_download_url"] = true;
  JsonDocument doc;
  if (deserializeJson(doc, payload, DeserializationOption::Filter(filter))) {
    fail("release metadata not valid JSON");
    return;
  }
  payload = String();

  String tag = doc["tag_name"] | "";
  if (!tag.length()) { fail("no published release found"); return; }
  setStr(latestTag, tag);

  int cmp = cmpVersion(tag, FW_VERSION);
  LOGI(TAG, "latest release " + tag + " vs current v" FW_VERSION " -> " +
                (cmp > 0 ? "UPDATE AVAILABLE" : cmp == 0 ? "up to date" : "older than local build") +
                " (" + String(millis() - t0) + " ms)" + (verifyOnly ? ", verify only" : ""));
  if (!verifyOnly && cmp <= 0) { setStr(lastError, ""); return; }

  // Never take the lamp offline while it is warning you about something.
  if (!verifyOnly && alertActive()) {
    setStr(lastError, "update deferred - alert active");
    LOGW(TAG, "deferring install while an alert is active");
    return;
  }

  String binUrl, sigUrl;
  int binSize = 0;
  for (JsonObject a : doc["assets"].as<JsonArray>()) {
    String name = a["name"] | "";
    if (name == "firmware.bin") { binUrl = a["browser_download_url"] | ""; binSize = a["size"] | 0; }
    else if (name == "firmware.bin.sig") sigUrl = a["browser_download_url"] | "";
  }
  if (!binUrl.length() || binSize <= 0) { fail("release " + tag + " has no firmware.bin"); return; }
  if (!sigUrl.length()) { fail("release " + tag + " is not signed - refusing it"); return; }

  uint8_t sig[MAX_SIG];
  size_t sigLen = 0;
  String err;
  if (!fetchSignature(sigUrl, sig, sigLen, err)) { fail(err); return; }

  if (!http.begin(client, binUrl)) { fail("download setup failed"); return; }
  code = http.GET();
  if (code != HTTP_CODE_OK) {
    http.end();
    fail("download HTTP " + String(code));
    return;
  }
  int size = http.getSize();
  if (size > 0 && size != binSize) {
    http.end();
    fail("download size " + String(size) + " does not match the release (" + String(binSize) + ")");
    return;
  }

  if (!verifyOnly) {
    if (!Update.begin(binSize)) {
      http.end();
      fail(String("not enough space: ") + Update.errorString());
      return;
    }
    updating = true;
    LOGI(TAG, "installing " + tag + " (" + String(binSize) + " bytes)");
  } else {
    LOGI(TAG, "verifying " + tag + " (" + String(binSize) + " bytes, nothing is installed)");
  }

  mbedtls_sha256_context sha;
  mbedtls_sha256_init(&sha);
  mbedtls_sha256_starts(&sha, 0);
  uint32_t dl0 = millis();
  bool ok = readBody(http, binSize, DL_TIMEOUT_MS, [&](const uint8_t* b, size_t n) {
    mbedtls_sha256_update(&sha, b, n);
    if (!verifyOnly && Update.write((uint8_t*)b, n) != n) {
      err = String("write failed: ") + Update.errorString();
      return false;
    }
    return true;
  }, err);
  http.end();

  uint8_t hash[32];
  mbedtls_sha256_update(&sha, (const uint8_t*)tag.c_str(), tag.length());
  mbedtls_sha256_finish(&sha, hash);
  mbedtls_sha256_free(&sha);

  if (ok) ok = verifySignature(hash, sig, sigLen, err);
  if (!ok) {
    if (!verifyOnly) Update.abort();
    updating = false;
    if (verifyOnly) setStr(lastVerify, tag + ": " + err);
    fail(String(verifyOnly ? "verify " : "update ") + tag + " failed: " + err);
    return;
  }
  LOGI(TAG, tag + " signature OK (" + String((millis() - dl0) / 1000) + " s download)");

  if (verifyOnly) {
    setStr(lastVerify, tag + ": signature OK");
    setStr(lastError, "");
    return;
  }

  if (!Update.end()) {
    updating = false;
    fail(String("image check failed: ") + Update.errorString());
    return;
  }
  setStr(lastError, "");
  LOGI(TAG, "image written - restarting into " + tag + " once the lamp is calm");
  while (alertActive()) vTaskDelay(pdMS_TO_TICKS(1000));  // installed: reboot only when calm
  vTaskDelay(pdMS_TO_TICKS(1000));                         // let the rainbow and the log show it
  ESP.restart();
}

void otaTask(void* arg) {
  runCheck(arg != nullptr);
  taskRunning = false;
  vTaskDelete(nullptr);
}

}  // namespace

namespace ota {

void begin() {
  if (!lock) lock = xSemaphoreCreateMutex();
  selfTestOk = runSelfTest();
  LOGI(TAG, String("signature self-test ") + (selfTestOk ? "passed" : "FAILED"));

  const esp_partition_t* running = esp_ota_get_running_partition();
  esp_ota_img_states_t state;
  if (running && esp_ota_get_state_partition(running, &state) == ESP_OK &&
      state == ESP_OTA_IMG_PENDING_VERIFY) {
    trial = true;
    LOGW(TAG, "v" FW_VERSION " is on trial: it is kept once Pikud HaOref data arrives, "
              "and rolled back after 10 min online without it");
  }
}

void healthTick() {
  if (!trial) return;
  // This image could never install another update: go back at once.
  if (!selfTestOk) {
    LOGE(TAG, "rolling back: the signature check does not work in this build");
    delay(300);
    esp_ota_mark_app_invalid_rollback_and_reboot();
  }
  uint32_t now = millis();
  if (alerts::dataOk()) {
    esp_ota_mark_app_valid_cancel_rollback();
    trial = false;
    LOGI(TAG, "trial passed: v" FW_VERSION " receives alerts, keeping it");
    return;
  }
  if (WiFi.status() == WL_CONNECTED && lastTrialTickAt) trialOnlineMs += now - lastTrialTickAt;
  lastTrialTickAt = now;
  if (trialOnlineMs > TRIAL_ONLINE_LIMIT_MS) {
    LOGE(TAG, "rolling back: no data from Pikud HaOref in 10 min online");
    delay(300);
    esp_ota_mark_app_invalid_rollback_and_reboot();
  }
}

void tick(bool allowAuto) {
  if (taskRunning) return;
  if (WiFi.status() != WL_CONNECTED) return;

  bool verify = verifyRequested;
  bool manual = forceCheck || verify;
  if (!allowAuto && !manual) return;          // portal mode: manual checks only

  uint32_t now = millis();
  if (!manual) {
    uint32_t intervalMs = (uint32_t)g_settings.updateIntervalSec * 1000UL;
    if (intervalMs == 0) return;              // 0 = automatic checks off
    if (!checkedOnce) {
      if (now < 20000) return;                // first check ~20 s after boot
    } else if ((uint32_t)(now - lastCheckAt) < intervalMs) {
      return;
    }
  }
  forceCheck = false;
  verifyRequested = false;
  lastCheckAt = now;
  checkedOnce = true;

  taskRunning = true;
  if (xTaskCreate(otaTask, "ota", TASK_STACK, verify ? (void*)1 : nullptr, 1, nullptr) != pdPASS) {
    taskRunning = false;
    fail("could not start the update task");
  }
}

void checkNow() { forceCheck = true; }
void verifyNow() { verifyRequested = true; }
bool installing() { return updating; }

String status() {
  JsonDocument doc;
  doc["current"] = FW_VERSION;
  // expose the tag without the leading 'v' so UIs can compare it with
  // FW_VERSION directly (the download URL keeps the raw tag)
  String tagShown = getStr(latestTag);
  if (tagShown.startsWith("v") || tagShown.startsWith("V")) tagShown = tagShown.substring(1);
  doc["latest"] = tagShown;
  doc["interval_s"] = g_settings.updateIntervalSec;
  doc["checks"] = checks;
  doc["fails"] = fails;
  doc["http"] = lastCode;
  doc["last_error"] = getStr(lastError);
  doc["busy"] = (bool)taskRunning;
  doc["updating"] = (bool)updating;
  doc["checked_ms_ago"] = checkedOnce ? (millis() - lastCheckAt) : 0;
  doc["sig_selftest"] = selfTestOk;
  doc["last_verify"] = getStr(lastVerify);
  doc["trial"] = trial;
  String out;
  serializeJson(doc, out);
  return out;
}

}  // namespace ota
