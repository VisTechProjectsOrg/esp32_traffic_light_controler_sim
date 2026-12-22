#include <Arduino.h>
#include <WiFi.h>
#include <SPIFFS.h>
#include <ESPmDNS.h>
#include <config.h>

#include "state.h"
#include "signals.h"
#include "traffic.h"
#include "ped.h"
#include "proximity.h"
#include "webserver.h"
#include "bench.h"
#include "WiFiManager.h"
#include <ota_updater.h>

// **** ANY VARIBLE CHANGES, MODIFY THE CONFIG.H FILE ****
// **** Remeber to build and upload all SPIFFS files!!! ****

// Which network to join or offer. A build flashed from someone's config.h saves its choice
// in the settings; a release build (made from the example config, flagged RELEASE_BUILD)
// uses that saved choice, so updating from GitHub never moves a board off its network.
// A board with nothing saved falls back to the build's own config.
static void startWifi()
{
#if defined(WIFI_SSID) && defined(WIFI_PASS)
  const char *builtMode = "sta", *builtSsid = WIFI_SSID, *builtPass = WIFI_PASS;
#elif defined(AP_PASS)
  const char *builtMode = "ap", *builtSsid = AP_SSID, *builtPass = AP_PASS;
#else
  const char *builtMode = "ap", *builtSsid = AP_SSID, *builtPass = ""; // open access point
#endif
  static String mode, ssid, pass; // the WiFi stack keeps pointers into these

#ifdef RELEASE_BUILD
  bool saved = preferences.isKey("wifi_mode");
  mode = saved ? preferences.getString("wifi_mode", builtMode) : String(builtMode);
  ssid = saved ? preferences.getString("wifi_ssid", builtSsid) : String(builtSsid);
  pass = saved ? preferences.getString("wifi_pass", builtPass) : String(builtPass);
  Serial.println(saved ? "WiFi: using the board's saved network" : "WiFi: nothing saved, using the release default");
#else
  mode = builtMode;
  ssid = builtSsid;
  pass = builtPass;
  // Only write when it changed, not on every boot.
  if (preferences.getString("wifi_mode", "") != mode || preferences.getString("wifi_ssid", "") != ssid ||
      preferences.getString("wifi_pass", "") != pass)
  {
    preferences.putString("wifi_mode", mode);
    preferences.putString("wifi_ssid", ssid);
    preferences.putString("wifi_pass", pass);
    Serial.println("WiFi: saved this build's network for later updates");
  }
#endif

  if (mode == "sta")
    WifiManager::beginStation(ssid.c_str(), pass.c_str(), server);
  else
    WifiManager::beginAP(ssid.c_str(), pass.c_str(), server);
}

void setup()
{
  Serial.begin(115200);
  Serial.println("Starting");

  setupSignalPins();
  setupProximity();


// 1) Prevent ambiguous dual‑modes:
#if defined(WIFI_SSID) && defined(WIFI_PASS) && defined(AP_SSID)
#error "You cannot define both WIFI_SSID/PASS and AP_SSID (with or without AP_PASS)."
#endif

#if !(defined(WIFI_SSID) && defined(WIFI_PASS)) && !defined(AP_SSID)
#error "You must define either WIFI_SSID/PASS or AP_SSID (optionally AP_PASS) in config.h"
#endif

  // Settings first: the WiFi choice may come from them.
  preferences.begin("traffic-light", false);
  startWifi();

  if (!MDNS.begin("trafficlights"))
  {
    Serial.println("Error setting up MDNS responder!");
  }

  if (!SPIFFS.begin(false))
  {
    // Carry on: the lights need no files, and /update is the way to put them back.
    Serial.println("Failed to mount file system");
  }

  // Load timing delays, or the defaults on a board that has none saved
  LED_delay_red = preferences.getULong("delay_red", 5000);
  LED_delay_yellow = preferences.getULong("delay_yellow", 3000);
  LED_delay_green = preferences.getULong("delay_green", 6000);

  lamp_test_enabled = preferences.getBool("lamp_test", true);
  if (lamp_test_enabled)
    runLampTest();

// Distance sensor: if programaticly enabled, load status from preferences
#ifdef DISTANCE_SENSOR_ENABLED
  distance_sensor_auto = !preferences.isKey("dist_sens_en");
  distance_sensor_enabled = preferences.getBool("dist_sens_en", false);
#else
  distance_sensor_enabled = false;
#endif

  Serial.println("Distance sensor enabled: " + String(distance_sensor_enabled ? "true" : "false"));

  distance_max = preferences.getFloat("dist_max", 15.0);
  distance_warning = preferences.getFloat("dist_warn", 5.0);
  distance_danger = preferences.getFloat("dist_dang", 2.0);
  approach_min = preferences.getFloat("appr_min", 2.0);

#ifdef PED_SIGNAL_ENABLED
  ped_walk_duration = preferences.getULong("ped_walk", 7000);
  ped_walk_effective = ped_walk_duration;
  ped_fdw_duration = preferences.getULong("ped_fdw", 15000);
  ped_dw_duration = preferences.getULong("ped_dw", 3000);
  ped_start_delay = preferences.getULong("ped_delay", 0);
  ped_chained = preferences.getBool("ped_chained", true);
  ped_fit_lights = preferences.getBool("ped_fit", false);
  ped_chain_phase = (LightState)preferences.getInt("ped_chain_ph", RED);
  setPedState(PED_DONT_WALK);
#endif

  setupWebServer();

  Serial.println("IDENTITY " + identityJson());
}

static void runPass()
{
  pollSerialConsole();

  // Taken after the console, which stamps its flash timer with its own millis().
  unsigned long now = millis();

  cleanupWebClients();

  WifiManager::captivePortalLoop(); // no-op unless the captive DNS actually started (AP mode)

  // Before the test mode return, or an update sent in test mode would never take effect.
  if (shouldReboot && (long)(now - rebootTime) >= 0)
  {
    Serial.println("ESP Rebooting now...");
    ESP.restart();
  }

  if (testMode)
  {
    proximityIdle();
    updateTestFlash(now); // the bench GUI or the serial console owns the outputs
    return;
  }

  // Proximity can borrow the vehicle lamps, but nothing stops a clock. The traffic
  // phase machine and the pedestrian phase both advance every pass regardless; all
  // proximity decides is who writes the vehicle lamps right now. When it hands them
  // back the cycle repaints at whatever phase it has reached in the meantime.
  bool proximityOwnsLamps = false;
  if (otaPagePausesProximity())
    proximityIdle();
  else
    proximityOwnsLamps = proximityUpdate(now);

  setTrafficOutputOwner(proximityOwnsLamps);
  cycleLights();

#ifdef PED_SIGNAL_ENABLED
  updatePedSignal(now);
#endif
}

void loop()
{
  {
    StateLock lock;
    runPass();
  }
  delay(1); // without a gap loop() retakes the lock before a waiting web handler gets it
}
