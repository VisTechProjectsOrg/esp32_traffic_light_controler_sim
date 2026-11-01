#pragma once

#include "state.h"

// What the subsystems tell the open pages. Only webserver.cpp implements these, so the
// relay and sensor code never touches the websocket or builds the message JSON.

// "red", "yellow", "green", "all_on" or "all_off". Cat mode is added on the way out.
void notifyLightState(const String &state);

#ifdef PED_SIGNAL_ENABLED
void notifyPedState(PedState state);
#endif

void notifySensorConnected(bool connected);
void notifyProximityBaseline(float baseline);

// The sensor card's diagnostics, then the distance and sensor temperature.
void notifyProximity();
