#include "webserver.h"
#include "bench.h"
#include "signals.h"
#include "traffic.h"
#include "ped.h"
#include "proximity.h"
#include "notify.h"
#include <config.h>
#include <SPIFFS.h>
#include <WiFi.h>
#include <ArduinoJson.h>
#include <ota_updater.h>
#include <version.h>
#ifdef DISTANCE_SENSOR_ENABLED
#include <LidarHelper.h>
#endif

bool spiffsPageExists(const char *path)
{
  return SPIFFS.exists(String(path) + ".gz") || SPIFFS.exists(path);
}

AsyncWebServerResponse *spiffsPage(AsyncWebServerRequest *request, const char *path)
{
  String gz = String(path) + ".gz";
  if (SPIFFS.exists(gz))
  {
    AsyncWebServerResponse *res = request->beginResponse(SPIFFS, gz, "text/html; charset=utf-8");
    res->addHeader("Content-Encoding", "gzip");
    return res;
  }
  return request->beginResponse(SPIFFS, path, "text/html; charset=utf-8");
}

AsyncWebServer server(80);
static AsyncWebSocket ws("/ws");

void cleanupWebClients()
{
  static unsigned long last = 0;
  if (millis() - last < 1000)
    return;
  last = millis();
  ws.cleanupClients();
}

// --- notify API (notify.h): every websocket message the pages get is built here ---

void notifyLightState(const String &state)
{
  ws.textAll("{\"state\":\"" + state + (themeMode ? "_cat" : "") + "\"}");
}

#ifdef PED_SIGNAL_ENABLED
void notifyPedState(PedState state)
{
  ws.textAll("{\"ped_state\":\"" + String(pedStateName(state)) + "\"}");
}
#endif

void notifySensorConnected(bool connected)
{
  ws.textAll(String("{\"sensor_disconnected\":") + (connected ? "false" : "true") + "}");
}

void notifyProximityBaseline(float baseline)
{
  ws.textAll("{\"proximity_baseline\":" + String(baseline, 2) + "}");
}

// The sensor card's fields, shared by the websocket push and /proximity_control.
static void fillProximityDiagnostics(JsonObject out)
{
  out["state"] = proximityStateName(proximityState());
  out["zone"] = proximityZoneName(proximityZone());
  out["raw"] = proximityRaw();
  out["filtered"] = proximityFiltered();
  out["strength"] = proximityStrength();
  out["baseline"] = proximityBaseline();
  out["baseline_valid"] = proximityBaselineValid();
  out["connected"] = proximitySensorConnected();
}

void notifyProximity()
{
  JsonDocument doc;
  fillProximityDiagnostics(doc["proximity"].to<JsonObject>());
  String msg;
  serializeJson(doc, msg);
  ws.textAll(msg);

  // -1 means no target this pass.
  float distance = proximityFiltered();
  ws.textAll("{\"distance\":" + (distance == -1 ? String("null") : String(distance)) +
             ",\"sensor_temp\":" + String(proximityTemp()) + "}");
}

void handleRoot(AsyncWebServerRequest *request)
{
  IPAddress requesterIP = request->client()->remoteIP();

  // Get the User-Agent (if present)
  String userAgent = request->header("User-Agent");

  Serial.print("Got root request from IP: ");
  Serial.println(requesterIP);

  Serial.print("User-Agent: ");
  Serial.println(userAgent);

  otaPageActive = false;

#ifdef REDIRECT_MDNS_TO_IP
  // Windows resolves a .local name by asking the router first, waiting out an answer
  // no DNS server can give, then falling back to multicast - about a second in total,
  // and unreliable enough to leave /get_config unresolved and the page half-dead.
  //
  // Bouncing the first request to the IP changes the origin, so every asset, API call
  // and the websocket afterwards need no name resolution at all. The name is resolved
  // once per navigation instead of once per request.
  //
  // macOS and iOS resolve .local natively and quickly, so they keep the friendly name.
  if (userAgent.indexOf("Windows NT") >= 0)
  {
    IPAddress addr = (WiFi.status() == WL_CONNECTED) ? WiFi.localIP() : WiFi.softAPIP();
    String ip = addr.toString();
    String host = request->host();
    int colon = host.indexOf(':');
    if (colon >= 0)
      host = host.substring(0, colon); // a Host header may carry the port

    // Only redirect when we know our address and are not already on it, or the
    // browser would follow the same hop forever.
    if (ip != "0.0.0.0" && host != ip)
    {
      Serial.println("Redirecting " + host + " -> " + ip + " (mDNS is slow on Windows)");
      request->redirect("http://" + ip + "/");
      return;
    }
  }
#endif

  if (spiffsPageExists("/index.html"))
  {
    // Never cache the shell: it carries the versioned asset URLs.
    AsyncWebServerResponse *res = spiffsPage(request, "/index.html");
    res->addHeader("Cache-Control", "no-cache");
    request->send(res);
  }
  else
  {
    Serial.println("index.html not found");
    request->send(spiffsPage(request, "/index_page_not_found.html"));
  }
}

String getSpiffsVersion() {
  File file = SPIFFS.open("/version.txt", "r");
  if (!file) return "0.0";
  String version = file.readStringUntil('\n');
  file.close();
  version.trim();
  return version;
}

// Every output and input pin as built, in wiring order, for the pin map in Settings.
static String pinsJson()
{
  String out = "[";
  auto add = [&out](const char *label, int pin)
  {
    if (out.length() > 1)
      out += ",";
    out += "[\"" + String(label) + "\"," + String(pin) + "]";
  };
  add("Red", LED_red_pin);
  add("Yellow", LED_yellow_pin);
  add("Green", LED_green_pin);
#ifdef PED_SIGNAL_ENABLED
  add("Ped hand", PED_dont_walk_pin);
  add("Ped walk", PED_walk_pin);
  add("Countdown hand", PED_countdown_dont_walk_pin);
  add("Countdown walk", PED_countdown_walk_pin);
#endif
#ifdef DISTANCE_SENSOR_ENABLED
  add("Sensor TX", LIDAR_RX);
  if (LIDAR_TX >= 0)
    add("Sensor RX", LIDAR_TX);
#endif
#ifdef RGB_LED_ENABLED
  add("Status LED", RGB_LED_PIN);
#endif
  return out + "]";
}

String identityJson()
{
  bool ap = WiFi.getMode() == WIFI_AP;
  return "{\"project\":\"esp32_traffic_light_controler_sim\"" +
         String(",\"firmware\":\"") + VERSION_FIRMWARE + "\"" +
         ",\"spiffs\":\"" + getSpiffsVersion() + "\"" +
         ",\"mac\":\"" + WiFi.macAddress() + "\"" +
         ",\"mode\":\"" + (ap ? "ap" : "station") + "\"" +
         ",\"ip\":\"" + (ap ? WiFi.softAPIP() : WiFi.localIP()).toString() + "\"}";
}

void handleGetConfig(AsyncWebServerRequest *request)
{
  Serial.println("Sending get config");

  String jsonResponse = "{\"delay_red\":" + String(LED_delay_red / 1000) +
                        ",\"delay_yellow\":" + String(LED_delay_yellow / 1000) +
                        ",\"delay_green\":" + String(LED_delay_green / 1000) +
                        ",\"distance_max\":" + String(distance_max) +
                        ",\"distance_warning\":" + String(distance_warning) +
                        ",\"distance_danger\":" + String(distance_danger) +
                        ",\"approach_min\":" + String(approach_min) +
                        ",\"lamp_test\":" + String(lamp_test_enabled ? "true" : "false") +
                        ",\"distance_sensor_enabled\":" + String(distance_sensor_enabled ? "true" : "false") +
                        ",\"distance_sensor_connected\":" + String(proximitySensorConnected() ? "true" : "false") +
#ifdef DISTANCE_SENSOR_ENABLED
                        ",\"distance_sensor_built\":true" +
#else
                        ",\"distance_sensor_built\":false" +
#endif
                        ",\"pins\":" + pinsJson() +
                        ",\"version_firmware\":\"" + String(VERSION_FIRMWARE) + "\"" +
                        ",\"version_spiffs\":\"" + getSpiffsVersion() + "\"}";

  request->send(200, "application/json", jsonResponse);
}

// A setting the handlers accept, with the same bounds as the settings form. The form
// already enforces them; this stops a hand-made request saving a zero delay.
struct FieldBound
{
  const char *key;
  float lo, hi;
};

// The first field that is missing, not a number, or out of range, or nullptr if all pass.
static const FieldBound *firstBadField(JsonDocument &doc, const FieldBound *bounds, size_t count)
{
  for (size_t i = 0; i < count; i++)
  {
    JsonVariant v = doc[bounds[i].key];
    if (!v.is<float>() || v.as<float>() < bounds[i].lo || v.as<float>() > bounds[i].hi)
      return &bounds[i];
  }
  return nullptr;
}

// 1, 0.25 or 18: no trailing zeros in a message a person reads.
static String plainNumber(float v)
{
  String s = String(v, 2);
  while (s.endsWith("0"))
    s.remove(s.length() - 1);
  if (s.endsWith("."))
    s.remove(s.length() - 1);
  return s;
}

static void sendBadField(AsyncWebServerRequest *request, const FieldBound *bad)
{
  request->send(400, "application/json", "{\"error\": \"" + String(bad->key) + " must be " +
                                             plainNumber(bad->lo) + " to " + plainNumber(bad->hi) + "\"}");
}

static const FieldBound lightBounds[] = {
    {"delay_red", 1, 600},
    {"delay_yellow", 1, 600},
    {"delay_green", 1, 600},
};

static const FieldBound distanceBounds[] = {
    {"distance_max", 0.25f, 18},
    {"distance_warning", 0.25f, 18},
    {"distance_danger", 0.25f, 18},
    {"approach_min", 0.5f, 5},
};

void handleFormConfig(AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total)
{
  JsonDocument doc;

  DeserializationError error = deserializeJson(doc, (const char *)data, len);

  if (error)
  {
    Serial.println("Failed to parse JSON");
    request->send(400, "application/json", "{\"error\": \"Invalid JSON\"}");
    return;
  }

  String action = doc["action"];

  if (action == "set_config")
  {
    Serial.println("Setting config values...");

    // Check everything before changing anything, so a bad request saves nothing.
#ifdef DISTANCE_SENSOR_ENABLED
    bool sensorOn = doc["distance_sensor_enabled"].as<bool>();
#else
    bool sensorOn = false; // compiled out, there is nothing to switch on
#endif
    const FieldBound *bad = firstBadField(doc, lightBounds, sizeof(lightBounds) / sizeof(lightBounds[0]));
    // With the sensor off the page sends the stored zones back untouched, so they are
    // neither checked nor saved - an old bad value must not block saving the light times.
    if (!bad && sensorOn)
      bad = firstBadField(doc, distanceBounds, sizeof(distanceBounds) / sizeof(distanceBounds[0]));
    if (bad)
    {
      sendBadField(request, bad);
      return;
    }
    // Same cross-checks as the form: each zone sits inside the next, and a car first seen
    // at the green zone has to be able to close the approach distance.
    if (sensorOn && !(doc["distance_danger"].as<float>() < doc["distance_warning"].as<float>() &&
                      doc["distance_warning"].as<float>() < doc["distance_max"].as<float>() &&
                      doc["approach_min"].as<float>() < doc["distance_max"].as<float>()))
    {
      request->send(400, "application/json",
                    "{\"error\": \"zones must be danger < warning < max, and approach_min < max\"}");
      return;
    }

    LED_delay_red = doc["delay_red"].as<unsigned long>() * 1000; // Convert seconds to milliseconds
    LED_delay_yellow = doc["delay_yellow"].as<unsigned long>() * 1000;
    LED_delay_green = doc["delay_green"].as<unsigned long>() * 1000;
    if (sensorOn)
    {
      distance_max = doc["distance_max"].as<float>();
      distance_warning = doc["distance_warning"].as<float>();
      distance_danger = doc["distance_danger"].as<float>();
      approach_min = doc["approach_min"].as<float>();
    }
    distance_sensor_enabled = sensorOn;
    distance_sensor_auto = false; // saved from now on, either way

    Serial.println("Action: " + action);
    Serial.println("delay_red: " + String(LED_delay_red));
    Serial.println("delay_yellow: " + String(LED_delay_yellow));
    Serial.println("delay_green: " + String(LED_delay_green));
    Serial.println("distance_max: " + String(distance_max));
    Serial.println("distance_warning: " + String(distance_warning));
    Serial.println("distance_danger: " + String(distance_danger));
    Serial.println("distance_sensor_enabled: " + String(distance_sensor_enabled));

    // Convert float to unsigned long for storage in Preferences

    // Save to Preferences
    preferences.putULong("delay_red", LED_delay_red);
    preferences.putULong("delay_yellow", LED_delay_yellow);
    preferences.putULong("delay_green", LED_delay_green);
    preferences.putFloat("dist_max", distance_max);
    preferences.putFloat("dist_warn", distance_warning);
    preferences.putFloat("dist_dang", distance_danger);
    preferences.putFloat("appr_min", approach_min);
    // Older pages do not send it; leave the stored choice alone then.
    if (!doc["lamp_test"].isNull())
    {
      lamp_test_enabled = doc["lamp_test"].as<bool>();
      preferences.putBool("lamp_test", lamp_test_enabled);
    }
    preferences.putBool("dist_sens_en", distance_sensor_enabled);

    JsonDocument responseDoc;
    responseDoc["message"] = "Config updated!";
    responseDoc["delay_red"] = preferences.getULong("delay_red", -1);
    responseDoc["delay_yellow"] = preferences.getULong("delay_yellow", -1);
    responseDoc["delay_green"] = preferences.getULong("delay_green", -1);
    responseDoc["distance_max"] = preferences.getFloat("dist_max", -1);
    responseDoc["distance_warning"] = preferences.getFloat("dist_warn", -1);
    responseDoc["distance_danger"] = preferences.getFloat("dist_dang", -1);
    responseDoc["distance_sensor_enabled"] = preferences.getBool("dist_sens_en", false);

    String message;
    serializeJson(responseDoc, message);
    request->send(200, "application/json", message);
  }
  else if (action == "reset_values")
  {
    Serial.println("Resetting values... to be implemented");
    request->send(200, "application/json", "{\"message\": \"Values reset! to be implented...\"}");
  }
  else
  {
    request->send(400, "application/json", "{\"error\": \"Invalid action - " + String(action) + "\"}");
  }
}

void handleGetCurrentState(AsyncWebServerRequest *request)
{
  Serial.println("Sending current state");

  String mode = lightMode ? "blink_mode" : "cycle_mode";
  String theme = themeMode ? "cat_mode" : "normal_mode";

  String state = lampStateName();

  if (themeMode)
  {
    state += "_cat"; // Append "_cat" if cat mode is enabled
  }

  String blinkColor = "none";
  if (blinkPin == LED_red_pin)
    blinkColor = "red";
  else if (blinkPin == LED_yellow_pin)
    blinkColor = "yellow";
  else if (blinkPin == LED_green_pin)
    blinkColor = "green";

  if (blinkAllColors)
    blinkColor = "all";

  if (randomBlinkMode)
    blinkColor = "random";

  String jsonResponse = "{\"light_mode\":\"" + mode + "\","
                                                      "\"theme_mode\":\"" +
                        theme + "\","
                                "\"state\":\"" +
                        state + "\","
                                "\"blink_color\":\"" +
                        blinkColor + "\"}";

  request->send(200, "application/json", jsonResponse);
}

void handlelightMode(AsyncWebServerRequest *request)
{
  if (request->hasParam("color"))
  {
    String color = request->getParam("color")->value();
    if (color == "red")
    {
      blinkPin = LED_red_pin;
      blinkAllColors = false;
      randomBlinkMode = false;
    }
    else if (color == "yellow")
    {
      blinkPin = LED_yellow_pin;
      blinkAllColors = false;
      randomBlinkMode = false;
    }
    else if (color == "green")
    {
      blinkPin = LED_green_pin;
      blinkAllColors = false;
      randomBlinkMode = false;
    }
    else if (color == "all")
    {
      blinkAllColors = true;
      randomBlinkMode = false;
    }
    else if (color == "random")
    {
      Serial.println("Random Blink Mode");
      blinkAllColors = false;
      randomBlinkMode = true;
    }
    else
    {
      request->send(400, "text/plain", "Invalid Color 1: " + color);
      return;
    }

    lightMode = true;
    blinkState = false;
    lastBlinkMillis = millis();

    String jsonResponse = "{\"light_mode\":\"blink_mode\"}";
    ws.textAll(jsonResponse); // Send update to all clients

    jsonResponse = "{\"blink_color\":\"" + color + "\"}";
    ws.textAll(jsonResponse); // Send update to all clients

    request->send(200, "text/plain", "Blink Mode Set: " + color);
  }
  else
  {
    request->send(400, "text/plain", "Invalid Color 2: invalid param");
  }
}

void handleToggleLightMode(AsyncWebServerRequest *request)
{
  Serial.println("Toggling handleToggleLightMode");

  lightMode = !lightMode;

  if (!lightMode)
  {
    requestLampRepaint();
    blinkPin = -1;
  }
  else
  {
    blinkAllColors = true; // Default to blinking all colors
    randomBlinkMode = false;
  }

  Serial.println("Toggling " + String(lightMode ? "Blink Mode" : "Cycle Mode"));

  // Send update to all clients
  String jsonResponse = "{\"light_mode\":\"" + String(lightMode ? "blink_mode" : "cycle_mode") + "\"}";
  ws.textAll(jsonResponse); // Send update to all clients
  if (lightMode)
    ws.textAll("{\"blink_color\":\"all\"}");

  request->send(200, "text/plain", lightMode ? "Blink Mode Enabled" : "Cycle Mode Enabled");
}

void handleToggleThemeMode(AsyncWebServerRequest *request)
{
  themeMode = !themeMode;

  Serial.println("Toggling handleToggleThemeMode: " + String(themeMode ? "cat mode" : "normal mode"));

  String jsonResponse = "{\"theme_mode\":\"" + String(themeMode ? "cat_mode" : "normal_mode") + "\"}";
  ws.textAll(jsonResponse); // Send update to all clients

  request->send(200, "text/plain", themeMode ? "Cat mode enabled" : "normal mode enabled");
}

void handleFirmwareUpdateStateReset(AsyncWebServerRequest *request)
{
  otaPageActive = false;
  Serial.println("OTA Page Active reset to false");
  request->send(200, "application/json", "{\"message\": \"OTA state reset\"}");
}

#ifdef PED_SIGNAL_ENABLED
// Bench test endpoints used by tools/signal_test_gui.py.
// /test_mode suspends the cycle, /set_output asserts one relay channel so you can
// confirm which physical wire each channel actually lights.
void handleTestMode(AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total)
{
  JsonDocument doc;
  if (deserializeJson(doc, (const char *)data, len))
  {
    request->send(400, "application/json", "{\"error\": \"Invalid JSON\"}");
    return;
  }

  setTestMode(doc["enabled"].as<bool>());

  request->send(200, "application/json", "{\"test_mode\":" + String(testMode ? "true" : "false") + "}");
}

void handleSetOutput(AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total)
{
  JsonDocument doc;
  if (deserializeJson(doc, (const char *)data, len))
  {
    request->send(400, "application/json", "{\"error\": \"Invalid JSON\"}");
    return;
  }

  if (!testMode)
  {
    request->send(409, "application/json", "{\"error\": \"Enable test mode first\"}");
    return;
  }

  String output = doc["output"].as<String>();
  bool state = doc["state"].as<bool>();

  // Outputs are held, so the GUI can light several channels at once while ringing out wires.
  if (!setTestOutput(output, state))
  {
    request->send(400, "application/json", "{\"error\": \"Unknown output\"}");
    return;
  }

  JsonDocument out;
  for (const char *name : {"red", "yellow", "green", "walk", "dont_walk", "cd_walk", "cd_dont_walk"})
    out[name] = testOutputHeld(name);
  String body;
  serializeJson(out, body);
  request->send(200, "application/json", body);
}

void handlePedControl(AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total)
{
  JsonDocument doc;
  if (deserializeJson(doc, (const char *)data, len))
  {
    request->send(400, "application/json", "{\"error\": \"Invalid JSON\"}");
    return;
  }

  String action = doc["action"].as<String>();

  if (action == "set_state")
  {
    String state = doc["state"].as<String>();
    if (state == "walk")
      setPedState(PED_WALK);
    else if (state == "fdw")
      setPedState(PED_FDW);
    else if (state == "dont_walk")
      setPedState(PED_DONT_WALK);
    else if (state == "off")
      setPedState(PED_OFF);
    else
    {
      request->send(400, "application/json", "{\"error\": \"Unknown ped state\"}");
      return;
    }
  }
  else if (action == "set_config")
  {
    static const FieldBound pedBounds[] = {
        {"walk", 0, PED_MAX_WALK_S},
        {"fdw", PED_MIN_FDW_S, PED_MAX_FDW_S},
        {"dw", PED_MIN_DW_S, PED_MAX_DW_S},
    };
    static const FieldBound delayBound = {"delay", 0, PED_MAX_START_DELAY_S};
    const FieldBound *bad = firstBadField(doc, pedBounds, sizeof(pedBounds) / sizeof(pedBounds[0]));
    // Older clients do not send a wait; that keeps the stored one below.
    if (!bad && !doc["delay"].isNull())
      bad = firstBadField(doc, &delayBound, 1);
    if (bad)
    {
      sendBadField(request, bad);
      return;
    }
    String phase = doc["chain_phase"].as<String>();
    if (phase != "green" && phase != "red")
    {
      request->send(400, "application/json", "{\"error\": \"chain_phase must be green or red\"}");
      return;
    }

    ped_walk_duration = doc["walk"].as<unsigned long>() * 1000;
    ped_fdw_duration = doc["fdw"].as<unsigned long>() * 1000;
    ped_dw_duration = doc["dw"].as<unsigned long>() * 1000;
    ped_chained = doc["chained"].as<bool>();
    ped_fit_lights = doc["fit"].as<bool>();
    ped_chain_phase = phase == "green" ? GREEN : RED;
    // Chained, the running WALK was fitted to its light; stretching it would cut the FDW.
    if (!ped_chained)
      ped_walk_effective = ped_walk_duration;
    if (!doc["delay"].isNull())
      ped_start_delay = doc["delay"].as<unsigned long>() * 1000;

    preferences.putULong("ped_walk", ped_walk_duration);
    preferences.putULong("ped_delay", ped_start_delay);
    preferences.putULong("ped_fdw", ped_fdw_duration);
    preferences.putULong("ped_dw", ped_dw_duration);
    preferences.putBool("ped_chained", ped_chained);
    preferences.putBool("ped_fit", ped_fit_lights);
    preferences.putInt("ped_chain_ph", ped_chain_phase);

    Serial.println("Ped config: walk=" + String(ped_walk_duration) +
                   "ms fdw=" + String(ped_fdw_duration) +
                   "ms chained=" + String(ped_chained));
  }

  JsonDocument out;
  out["ped_state"] = pedStateName(currentPedState);
  out["walk"] = ped_walk_duration / 1000;
  out["fdw"] = ped_fdw_duration / 1000;
  out["dw"] = ped_dw_duration / 1000;
  out["delay"] = ped_start_delay / 1000;
  out["phase_total"] = pedPhaseDuration() / 1000;
  out["chained"] = ped_chained;
  out["fit"] = ped_fit_lights;
  out["min_walk"] = PED_MIN_WALK_MS / 1000;
  out["chain_phase"] = ped_chain_phase == GREEN ? "green" : "red";
  out["test_mode"] = testMode;
  String body;
  serializeJson(out, body);
  request->send(200, "application/json", body);
}
#endif

void handleProximityControl(AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total)
{
  JsonDocument doc;
  if (deserializeJson(doc, (const char *)data, len))
  {
    request->send(400, "application/json", "{\"error\": \"Invalid JSON\"}");
    return;
  }

  String action = doc["action"].as<String>();

  if (action == "relearn")
  {
    proximityRelearnBaseline();
  }

  JsonDocument out;
  fillProximityDiagnostics(out.to<JsonObject>());

  String body;
  serializeJson(out, body);
  request->send(200, "application/json", body);
}

// Wrappers for the handlers that change state or drive outputs, see StateLock.
static bool lockedOrBusy(const StateLock &lock, AsyncWebServerRequest *request)
{
  if (lock.held())
    return true;
  Serial.println("Busy, refused " + request->url());
  request->send(503, "application/json", "{\"error\": \"The board is busy, try again\"}");
  return false;
}

static ArRequestHandlerFunction locked(ArRequestHandlerFunction handler)
{
  return [handler](AsyncWebServerRequest *request)
  {
    StateLock lock(pdMS_TO_TICKS(1000));
    if (lockedOrBusy(lock, request))
      handler(request);
  };
}

static ArBodyHandlerFunction lockedBody(ArBodyHandlerFunction handler)
{
  return [handler](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total)
  {
    StateLock lock(pdMS_TO_TICKS(1000));
    if (lockedOrBusy(lock, request))
      handler(request, data, len, index, total);
  };
}

void setupWebServer()
{
  server.on("/", HTTP_GET, handleRoot);
  server.on("/update_firmware", HTTP_GET, handleFirmwareUpdate);
  server.on("/reset_ota_state", HTTP_POST, handleFirmwareUpdateStateReset);
  server.on("/get_current_state", HTTP_GET, handleGetCurrentState);
#ifdef PED_SIGNAL_ENABLED
  server.on("/test_mode", HTTP_POST, [](AsyncWebServerRequest *request) {}, NULL, lockedBody(handleTestMode));
  server.on("/set_output", HTTP_POST, [](AsyncWebServerRequest *request) {}, NULL, lockedBody(handleSetOutput));
  server.on("/ped_control", HTTP_POST, [](AsyncWebServerRequest *request) {}, NULL, lockedBody(handlePedControl));
#endif
  server.on("/proximity_control", HTTP_POST, [](AsyncWebServerRequest *request) {}, NULL, lockedBody(handleProximityControl));
  server.on("/get_config", HTTP_GET, handleGetConfig);
  server.on("/identify", HTTP_GET, [](AsyncWebServerRequest *request)
            { request->send(200, "application/json", identityJson()); });
  server.on("/set_config", HTTP_POST, [](AsyncWebServerRequest *request) {}, NULL, lockedBody(handleFormConfig));
  server.on("/blink_mode", HTTP_GET, locked(handlelightMode));
  server.on("/toggle_light_mode", HTTP_GET, locked(handleToggleLightMode));
  server.on("/toggle_theme_mode", HTTP_GET, locked(handleToggleThemeMode));

  // Assets are cached hard - re-fetching them over WiFi is what actually makes a reload slow. That is only safe because
  // tools/bump_spiffs_version.py stamps ?v=<version> onto every CSS and JS
  // reference, so a new SPIFFS build changes the URL. The HTML shell carrying
  // those URLs is sent no-cache (see handleRoot) so the change is picked up at once.
  server.serveStatic("/", SPIFFS, "/").setCacheControl("max-age=604800");
  server.onNotFound([](AsyncWebServerRequest *request)
                    {
    if (request->header("Accept").indexOf("application/json") != -1) {
        request->send(404, "application/json", "{\"error\":\"Not found\"}");
    } else {
        auto res = spiffsPage(request, "/index_page_not_found.html");
        res->setCode(404);
        request->send(res);
    } });

  ws.onEvent([](AsyncWebSocket *server, AsyncWebSocketClient *client, AwsEventType type, void *arg, uint8_t *data, size_t len)
             {
              if (type == WS_EVT_CONNECT) {
                Serial.println("WebSocket client connected");
                otaPageActive = false;
                
                // Send the current modes to the client
                String mode = lightMode ? "blink_mode" : "cycle_mode";
                String jsonResponse = "{\"light_mode\":\"" + mode + "\"}";
                client->text(jsonResponse);
                
                mode = themeMode ? "cat_mode" : "normal_mode";
                jsonResponse = "{\"theme_mode\":\"" + mode + "\"}";
                client->text(jsonResponse);
                
              } 
              else if (type == WS_EVT_DISCONNECT) {
                Serial.println("WebSocket client disconnected");
              } });

  server.addHandler(&ws);

  server.begin();
  Serial.println("HTTP server started");

  setupOTA(server); // Enable OTA route
  Serial.println("OTA setup complete");
}
