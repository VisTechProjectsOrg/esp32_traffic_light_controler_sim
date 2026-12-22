#pragma once

#include "state.h"
#include <ESPAsyncWebServer.h>

// All HTTP routes, handlers and the websocket live here. Call setupWebServer()
// after preferences are up.

extern AsyncWebServer server; // main.cpp hands it to the WiFi manager

void setupWebServer();

// Drop websocket clients that went away. Call from the main loop.
void cleanupWebClients();

// One line of JSON saying what this board is and what it runs. Served at /identify,
// printed at boot, and printed again whenever "id" arrives on the serial port - so a
// board can be told apart from another project's before anything is flashed to it.
String identityJson();


