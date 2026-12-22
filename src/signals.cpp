#include "signals.h"
#include "state.h"
#include "notify.h"
#include <config.h>

#ifdef RGB_LED_ENABLED
#include <FastLED.h>
CRGB rgbLed[1];

void setRgbLedColor(bool red, bool yellow, bool green)
{
  if (red)
    rgbLed[0] = CRGB(255, 0, 0);
  else if (yellow)
    rgbLed[0] = CRGB(255, 180, 0);
  else if (green)
    rgbLed[0] = CRGB(0, 255, 0);
  else if (testMode)
    rgbLed[0] = CRGB(0, 0, 255); // dark lamps because the cycle is suspended, not because it is off
  else
    rgbLed[0] = CRGB(0, 0, 0);
  FastLED.show();
}
#endif

// Relay inputs are active low: set the pin high before it becomes an output, so it never
// sits at 0 V, even for a moment.
static void relayPinOff(int pin)
{
  digitalWrite(pin, HIGH);
  pinMode(pin, OUTPUT);
}

void setupSignalPins()
{
  relayPinOff(LED_red_pin);
  relayPinOff(LED_yellow_pin);
  relayPinOff(LED_green_pin);
  set_traffic_light(0, 0, 0);

#ifdef PED_SIGNAL_ENABLED
  relayPinOff(PED_walk_pin);
  relayPinOff(PED_dont_walk_pin);
  relayPinOff(PED_countdown_walk_pin);
  relayPinOff(PED_countdown_dont_walk_pin);
  set_ped_signal(0, 0);
  set_countdown_signal(0, 0);
#endif

#ifdef RGB_LED_ENABLED
  FastLED.addLeds<WS2812, RGB_LED_PIN, GRB>(rgbLed, 1);
  FastLED.setBrightness(RGB_LED_BRIGHTNESS);
#endif
}

void runLampTest()
{
  const unsigned long step = 500;

  set_traffic_light(1, 0, 0);
  delay(step);
  set_traffic_light(0, 1, 0);
  delay(step);
  set_traffic_light(0, 0, 1);
  delay(step);
  set_traffic_light(0, 0, 0);

#ifdef PED_SIGNAL_ENABLED
  // The countdown stays dark: it would try to learn a clearance interval from this.
  set_ped_signal(0, 1);
  delay(step);
  set_ped_signal(1, 0);
  delay(step);
  set_ped_signal(0, 0);
#endif
}

static bool litRed = false, litYellow = false, litGreen = false;

const char *lampStateName()
{
  if (litRed && litYellow && litGreen)
    return "all_on";
  if (litRed)
    return "red";
  if (litYellow)
    return "yellow";
  if (litGreen)
    return "green";
  return "all_off";
}

void set_traffic_light(boolean LED_red_state, boolean LED_yellow_state, boolean LED_green_state)
{
  // Test mode is part of the comparison because it changes the onboard LED's dark colour.
  static bool written = false, writtenTestMode = false;
  if (written && writtenTestMode == testMode && LED_red_state == litRed &&
      LED_yellow_state == litYellow && LED_green_state == litGreen)
    return;
  written = true;
  writtenTestMode = testMode;
  litRed = LED_red_state;
  litYellow = LED_yellow_state;
  litGreen = LED_green_state;

  // output and invert the logic here for relays
  digitalWrite(LED_red_pin, !LED_red_state);
  digitalWrite(LED_yellow_pin, !LED_yellow_state);
  digitalWrite(LED_green_pin, !LED_green_state);

#ifdef RGB_LED_ENABLED
  setRgbLedColor(LED_red_state, LED_yellow_state, LED_green_state);
#endif

  notifyLightState(lampStateName());
}

#ifdef PED_SIGNAL_ENABLED
void set_ped_signal(boolean walk_state, boolean dont_walk_state)
{
  // The combo module drives one symbol at a time. Energizing both hots lights both
  // symbols and draws 15W, so refuse it rather than pass it to the relays.
  if (walk_state && dont_walk_state)
    dont_walk_state = false;

  digitalWrite(PED_walk_pin, !walk_state);
  digitalWrite(PED_dont_walk_pin, !dont_walk_state);
}

void set_countdown_signal(boolean walk_state, boolean dont_walk_state)
{
  if (walk_state && dont_walk_state)
    dont_walk_state = false;

  digitalWrite(PED_countdown_walk_pin, !walk_state);
  digitalWrite(PED_countdown_dont_walk_pin, !dont_walk_state);
}
#endif
