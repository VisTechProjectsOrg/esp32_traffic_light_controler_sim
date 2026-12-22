#pragma once
#include <ESPAsyncWebServer.h>

extern volatile bool otaPageActive;

// The update page pauses distance sensing. Closing the tab sends nothing, so the pause
// also runs out by itself.
bool otaPagePausesProximity();

extern volatile bool shouldReboot;

extern volatile unsigned long rebootTime;

void setupOTA(AsyncWebServer &server);
void handleFirmwareUpdate(AsyncWebServerRequest *request);
