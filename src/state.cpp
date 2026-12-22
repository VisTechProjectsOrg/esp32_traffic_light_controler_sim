#include "state.h"
#include <config.h>

Preferences preferences;

static SemaphoreHandle_t stateMutex = xSemaphoreCreateMutex();

StateLock::StateLock(TickType_t wait) : taken(xSemaphoreTake(stateMutex, wait) == pdTRUE) {}

StateLock::~StateLock()
{
  if (taken)
    xSemaphoreGive(stateMutex);
}

LightState currentLightState = OFF;
LightState previousLightState = OFF;
unsigned long previousMillis = 0;
unsigned long currentDelay = 0;
unsigned long LED_delay_red = 0;
unsigned long LED_delay_yellow = 0;
unsigned long LED_delay_green = 0;
bool lamp_test_enabled = true; // run each lamp in turn at power-up
bool lightMode = false;
bool themeMode = false;
bool blinkState = false;
bool blinkAllColors = true; // Default to blinking all colors drop down menu
bool randomBlinkMode = false;
int blinkPin = -1;
unsigned long lastBlinkMillis = 0;

PedState currentPedState = PED_OFF;
unsigned long ped_walk_duration = 7000;  // variable, safe to change at any time
unsigned long ped_walk_effective = 7000; // walk length after trimming to fit the phase
unsigned long ped_fdw_duration = 15000;  // fixed, this is the countdown value
unsigned long ped_dw_duration = 3000;    // steady rest / minimum before the phase ends
unsigned long ped_start_delay = 0;       // chained only: steady hand after the light changes, before WALK
bool ped_chained = true;                 // follow the vehicle cycle vs manual control
bool ped_fit_lights = false;             // chained only: fit the crossing into the light timings rather than hold the light
LightState ped_chain_phase = RED;        // vehicle phase the WALK runs under
unsigned long pedPhaseStart = 0;
bool pedBlinkState = false;

// default distances for the traffic light, get overwritten by the web interface
float distance_max = 0;
float distance_warning = 0;
float distance_danger = 0;
float approach_min = 2.0; // feet a target must close before it counts as a car driving in
bool distance_sensor_enabled = false;
bool distance_sensor_auto = false;

bool testMode = false;
