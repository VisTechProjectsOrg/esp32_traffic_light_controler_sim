#pragma once

#include <Arduino.h>
#include <config.h>
#include <Preferences.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

// Shared state for the controller. The subsystems (traffic, ped, proximity, web)
// read and write these; each owns the ones documented as its own.

enum LightState
{
  RED,
  GREEN,
  YELLOW,
  OFF
};

// Pedestrian phase. WALK length is a traffic-flow number and may vary; FDW is the
// clearance interval and must stay constant, because its length is literally the
// number the countdown module learns and displays.
enum PedState
{
  PED_WALK,
  PED_FDW,
  PED_DONT_WALK,
  PED_OFF
};

extern Preferences preferences;

// Web handlers run on another task than loop(). Whoever changes this state or drives the
// outputs holds the lock while doing it. Handlers must pass a timeout and give up: loop()
// can be waiting on the network stack while holding it, and that may need their task.
class StateLock
{
public:
  explicit StateLock(TickType_t wait = portMAX_DELAY);
  ~StateLock();
  StateLock(const StateLock &) = delete;
  StateLock &operator=(const StateLock &) = delete;
  bool held() const { return taken; }

private:
  bool taken;
};

// --- traffic (owned by traffic.cpp) ---
extern LightState currentLightState;
extern LightState previousLightState;
extern unsigned long previousMillis;
extern unsigned long currentDelay;
extern unsigned long LED_delay_red;
extern unsigned long LED_delay_yellow;
extern unsigned long LED_delay_green;
extern bool lamp_test_enabled;
extern bool lightMode;
extern bool themeMode;
extern bool blinkState;
extern bool blinkAllColors;
extern bool randomBlinkMode;
extern int blinkPin;
extern unsigned long lastBlinkMillis;

// --- pedestrian (owned by ped.cpp) ---
extern PedState currentPedState;
extern unsigned long ped_walk_duration;
extern unsigned long ped_walk_effective;
extern unsigned long ped_fdw_duration;
// Steady DON'T WALK. Connected: the minimum rest before the vehicle phase may end.
// Disconnected: how long the ped head rests before recycling to WALK.
extern unsigned long ped_dw_duration;
extern unsigned long ped_start_delay;
extern bool ped_chained;
extern bool ped_fit_lights;
extern LightState ped_chain_phase;
extern unsigned long pedPhaseStart;
extern bool pedBlinkState;

// --- proximity (owned by proximity.cpp) ---
extern float distance_max;
extern float distance_warning;
extern float distance_danger;
extern float approach_min;
extern bool distance_sensor_enabled;
// No choice saved yet (a fresh install): the sensor switches itself on once one is detected.
extern bool distance_sensor_auto;

// Bench test mode: suspends the automatic cycle so the test GUI can assert
// individual relay channels without the cycle overwriting them.
extern bool testMode;
