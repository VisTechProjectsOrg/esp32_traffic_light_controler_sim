#include "traffic.h"
#include "signals.h"
#include "ped.h"
#include "notify.h"
#include <config.h>

// Proximity may own the lamps without stopping the clock. While it does, the phase
// machine keeps running and its writes are suppressed; the moment it lets go, one
// forced repaint puts the current phase back on the lamps rather than waiting for
// the next phase boundary.
static bool outputSuppressed = false;
static bool repaintPending = false;

void setTrafficOutputOwner(bool proximityOwnsLamps)
{
  if (outputSuppressed && !proximityOwnsLamps)
    repaintPending = true;
  outputSuppressed = proximityOwnsLamps;
}

void requestLampRepaint()
{
  repaintPending = true;
}

void cycleLights()
{
  if (testMode)
    return;

  unsigned long currentMillis = millis();
  if (lightMode)
  {
    if (currentMillis - lastBlinkMillis >= blinkInterval)
    {
      lastBlinkMillis = currentMillis;
      blinkState = !blinkState;
      if (randomBlinkMode && !blinkAllColors)
      {
        const int pins[] = {LED_red_pin, LED_yellow_pin, LED_green_pin};
        blinkPin = pins[random(3)];
        blinkState = true; // always one lamp lit, a different one each time
      }

      if (!outputSuppressed)
        set_traffic_light(blinkState && (blinkAllColors || blinkPin == LED_red_pin),
                          blinkState && (blinkAllColors || blinkPin == LED_yellow_pin),
                          blinkState && (blinkAllColors || blinkPin == LED_green_pin));
    }
    return;
  }

  if (currentMillis - previousMillis >= currentDelay) // only change the light stated after a timmed delay
  {
    previousMillis = currentMillis;
    previousLightState = currentLightState; // Update previous state immediately

    switch (currentLightState)
    {
    case RED: // if red turn it to green
      currentLightState = GREEN;
      currentDelay = LED_delay_green;
      break;
    case GREEN: // if green turn it to yellow
      currentLightState = YELLOW;
      currentDelay = LED_delay_yellow;
      break;
    case YELLOW: // if yellow turn it to red
      currentLightState = RED;
      currentDelay = LED_delay_red;
      break;
    case OFF: // if off turn it to red?
      currentLightState = RED;
      currentDelay = LED_delay_red;
      break;
    }
  }

  bool phaseChanged = currentLightState != previousLightState;
  previousLightState = currentLightState;

  if ((phaseChanged || repaintPending) && !outputSuppressed)
  {
    repaintPending = false;
    switch (currentLightState)
    {
    case RED:
      set_traffic_light(1, 0, 0);
      break;
    case GREEN:
      set_traffic_light(0, 0, 1);
      break;
    case YELLOW:
      set_traffic_light(0, 1, 0);
      break;
    case OFF:
      set_traffic_light(0, 0, 0);
      break;
    }
  }

#ifdef PED_SIGNAL_ENABLED
  // Only a real phase change starts or ends a crossing, whoever has the vehicle lamps. A
  // repaint part way through a phase must not: the new movement would be cut short.
  if (phaseChanged && ped_chained)
  {
    if (currentLightState == ped_chain_phase)
    {
      // A pedestrian cannot be hurried across. Real controllers let the clearance
      // interval set a floor under the concurrent vehicle phase, so the configured
      // delay is a minimum here rather than an absolute - otherwise a snappy cycle
      // means the ped phase never gets served at all. The steady hand is not part of
      // the floor: it runs under the next phase. In fit mode the light timings win
      // instead, and startPedPhase skips a movement that does not fit.
      unsigned long needed = ped_start_delay + ped_walk_duration + ped_fdw_duration;
      if (!ped_fit_lights && currentDelay < needed)
      {
        Serial.println("Vehicle phase held to " + String(needed) +
                       "ms for the pedestrian movement (configured " +
                       String(currentDelay) + "ms)");
        currentDelay = needed;
      }
      startPedPhase(currentDelay);
    }
    else if (currentPedState != PED_DONT_WALK)
      setPedState(PED_DONT_WALK);
  }
#endif
}
