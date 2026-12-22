#include "settings.h"

#include <Preferences.h>

#include "areas_data.h"

Settings g_settings;

namespace {

Preferences prefs;
const char* NS = "alert-lamp";
const char SEP = '\n';
const char* LEVEL_NAMES[4] = {"ERROR", "WARN", "INFO", "DEBUG"};

String join(const std::vector<String>& v) {
  String out;
  for (size_t i = 0; i < v.size(); i++) {
    if (i) out += SEP;
    out += v[i];
  }
  return out;
}

std::vector<String> split(const String& s) {
  std::vector<String> out;
  int start = 0;
  while (start <= (int)s.length()) {
    int end = s.indexOf(SEP, start);
    if (end < 0) end = s.length();
    String part = s.substring(start, end);
    part.trim();
    if (part.length()) out.push_back(part);
    start = end + 1;
  }
  return out;
}

}  // namespace

namespace {
bool has(const std::vector<String>& v, const String& s) {
  for (const String& a : v) if (a == s) return true;
  return false;
}
}  // namespace

// Labels oref uses for alerts that are not tied to one place. They sit in the
// official list under a single region but concern everyone, so they are never
// offered for selection (web_ui.h hides them) and always trigger.
char cfg::nationwideLevel(const String& area) {
  if (area == "כל הארץ" || area == "ברחבי הארץ") return 'p';
  if (area == "בחלק מהאזורים בארץ") return 's';  // "some areas": location unknown
  return 0;
}

char Settings::levelOf(const String& area) const {
  char nation = cfg::nationwideLevel(area);
  if (nation) return nation;
  if (has(primary, area)) return 'p';
  if (has(secondary, area)) return 's';
  if (has(excluded, area)) return 0;
  if (regionP.empty() && regionS.empty()) return 0;
  for (int i = 0; i < AREAS_COUNT; i++) {
    if (area != AREAS[i].label) continue;
    String region = AREAS_DISTRICTS[AREAS[i].district];
    if (has(regionP, region)) return 'p';
    if (has(regionS, region)) return 's';
    return 0;
  }
  return 0;
}

namespace cfg {

void load() {
  prefs.begin(NS, true);
  g_settings.ssid      = prefs.getString("ssid", "");
  g_settings.pass      = prefs.getString("pass", "");
  g_settings.primary   = split(prefs.getString("primary", ""));
  g_settings.secondary = split(prefs.getString("secondary", ""));
  g_settings.regionP   = split(prefs.getString("reg_p", ""));
  g_settings.regionS   = split(prefs.getString("reg_s", ""));
  g_settings.excluded  = split(prefs.getString("excl", ""));
  g_settings.ledPin    = prefs.getInt("led_pin", g_settings.ledPin);
  g_settings.ledCount  = prefs.getInt("led_count", g_settings.ledCount);
  g_settings.ledBri    = prefs.getInt("led_bri", g_settings.ledBri);
  g_settings.updateIntervalSec = prefs.getInt("upd_int", g_settings.updateIntervalSec);
  g_settings.logLevel          = prefs.getInt("loglvl", g_settings.logLevel);
  g_settings.wifiSleep         = prefs.getBool("wsleep", g_settings.wifiSleep);
  prefs.end();

  if (g_settings.ledCount < 1) g_settings.ledCount = 1;
  if (g_settings.ledCount > 1024) g_settings.ledCount = 1024;
  if (g_settings.ledBri < 1) g_settings.ledBri = 1;
  if (g_settings.ledBri > 100) g_settings.ledBri = 100;
  if (g_settings.updateIntervalSec < 0) g_settings.updateIntervalSec = 0;
  if (g_settings.updateIntervalSec > 0 && g_settings.updateIntervalSec < 60)
    g_settings.updateIntervalSec = 60;  // GitHub allows 60 unauthenticated calls/hour
  if (g_settings.logLevel < 0) g_settings.logLevel = 0;
  if (g_settings.logLevel > 3) g_settings.logLevel = 3;
}

bool save() {
  const size_t NVS_STR_MAX = 3999;  // hard NVS limit per string (4000 incl. NUL)
  const char* keys[] = {"ssid", "pass", "primary", "secondary", "reg_p", "reg_s", "excl"};
  String vals[] = {g_settings.ssid, g_settings.pass, join(g_settings.primary),
                   join(g_settings.secondary), join(g_settings.regionP),
                   join(g_settings.regionS), join(g_settings.excluded)};
  for (const String& v : vals) if (v.length() > NVS_STR_MAX) return false;  // nothing written

  if (!prefs.begin(NS, false)) return false;
  bool ok = true;
  for (int i = 0; i < 7; i++) {
    prefs.putString(keys[i], vals[i]);
    if (prefs.getString(keys[i], "") != vals[i]) ok = false;  // read back: putString("") returns 0
  }
  ok &= prefs.putInt("led_pin", g_settings.ledPin) > 0;
  ok &= prefs.putInt("led_count", g_settings.ledCount) > 0;
  ok &= prefs.putInt("led_bri", g_settings.ledBri) > 0;
  ok &= prefs.putInt("upd_int", g_settings.updateIntervalSec) > 0;
  ok &= prefs.putInt("loglvl", g_settings.logLevel) > 0;
  ok &= prefs.putBool("wsleep", g_settings.wifiSleep) > 0;
  prefs.end();
  return ok;
}

void clearWifi() {
  prefs.begin(NS, false);
  prefs.remove("ssid");
  prefs.remove("pass");
  prefs.end();
  g_settings.ssid = "";
  g_settings.pass = "";
}

void factoryReset() {
  prefs.begin(NS, false);
  prefs.clear();
  prefs.end();
  g_settings = Settings();
}

String dump() {
  int ll = g_settings.logLevel;
  if (ll < 0) ll = 0;
  if (ll > 3) ll = 3;
  String out = "ssid='" + g_settings.ssid + "' primary=" + String(g_settings.primary.size()) +
               " secondary=" + String(g_settings.secondary.size()) + " regions=" +
               String(g_settings.regionP.size() + g_settings.regionS.size()) + " led=GPIO" +
               String(g_settings.ledPin) + "x" + String(g_settings.ledCount) + "@" +
               String(g_settings.ledBri) + "% log=" + LEVEL_NAMES[ll] +
               " wifi_sleep=" + (g_settings.wifiSleep ? "on" : "off");
  return out;  // never includes the password
}

}  // namespace cfg
