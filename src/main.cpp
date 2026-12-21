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

// 2) Station mode if both creds are set
#if defined(WIFI_SSID) && defined(WIFI_PASS)
  WifiManager::beginStation(WIFI_SSID, WIFI_PASS, server);
// 3) AP mode if SSID is set
#elif defined(AP_SSID)
// 3a) Secured AP if password provided
#ifdef AP_PASS
  WifiManager::beginAP(AP_SSID, AP_PASS, server);
// 3b) Open AP otherwise
#else
  WifiManager::beginAP(AP_SSID, /* open‑auth */ "", server);
#endif
// 4) Error if neither mode was configured
#else
#error "You must define either WIFI_SSID/PASS or AP_SSID (optionally AP_PASS) in config.h"
#endif

  if (!MDNS.begin("trafficlights"))
  {
    Serial.println("Error setting up MDNS responder!");
  }

  if (!SPIFFS.begin(false))
  {
    // Carry on: the lights need no files, and /update is the way to put them back.
    Serial.println("Failed to mount file system");
  }

  preferences.begin("traffic-light", false);

  // Load timing delays, or the defaults on a board that has none saved
  LED_delay_red = preferences.getULong("delay_red", 5000);
  LED_delay_yellow = preferences.getULong("delay_yellow", 3000);
  LED_delay_green = preferences.getULong("delay_green", 6000);

  lamp_test_enabled = preferences.getBool("lamp_test", true);
  if (lamp_test_enabled)
    runLampTest();

// Distance sensor: if programaticly enabled, load status from preferences
#ifdef DISTANCE_SENSOR_ENABLED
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
#endif

#ifdef PED_SIGNAL_ENABLED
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

#ifdef AP_SSID
  WifiManager::captivePortalLoop(); // no-op unless the captive DNS actually started
#endif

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
