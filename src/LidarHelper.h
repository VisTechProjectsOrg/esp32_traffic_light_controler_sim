#pragma once
#include <Arduino.h>
#include <config.h>
#include <TFMPlus.h>

#define LIDAR_SERIAL Serial2
// The sensor streams by itself and picks its own range internally, so nothing is ever sent.
// Its TX goes to an input-only pin on the relay side. Its RX goes to LIDAR_TX or to 3.3 V,
// both the serial idle level, so a loose wire cannot pick up noise that reads as a command. GPIO 34 has no
// internal pull-up: with the sensor unplugged the input floats unless a 10k pull-up is fitted.
#ifndef LIDAR_RX
#define LIDAR_RX 34 // from the sensor's TX
#endif
// To the sensor's RX, on the other side of the board. Nothing is sent today; it only idles high,
// so the sensor's RX may go to this pin or straight to 3.3 V. Not 12: a strapping pin held
// high at power-up stops the board booting. -1 leaves it unassigned.
#ifndef LIDAR_TX
#define LIDAR_TX 23
#endif

#if defined(DISTANCE_SENSOR_ENABLED) && \
    (LIDAR_RX == LED_red_pin || LIDAR_RX == LED_yellow_pin || LIDAR_RX == LED_green_pin || \
     LIDAR_RX == PED_walk_pin || LIDAR_RX == PED_dont_walk_pin || \
     LIDAR_RX == PED_countdown_walk_pin || LIDAR_RX == PED_countdown_dont_walk_pin || \
     LIDAR_RX == RGB_LED_PIN)
#error "LIDAR_RX is already used by a relay or the RGB LED. Give the sensor a free pin."
#endif
#if defined(DISTANCE_SENSOR_ENABLED) && LIDAR_TX >= 0 && \
    (LIDAR_TX == 12 || (LIDAR_TX >= 34 && LIDAR_TX <= 39) || LIDAR_TX == LIDAR_RX || \
     LIDAR_TX == LED_red_pin || LIDAR_TX == LED_yellow_pin || LIDAR_TX == LED_green_pin || \
     LIDAR_TX == PED_walk_pin || LIDAR_TX == PED_dont_walk_pin || \
     LIDAR_TX == PED_countdown_walk_pin || LIDAR_TX == PED_countdown_dont_walk_pin || \
     LIDAR_TX == RGB_LED_PIN)
#error "LIDAR_TX cannot be 12, an input-only pin, or a pin already in use."
#endif

// TF-Luna returns 65535 when the receiver is saturated, and its own spec calls
// anything under 100 unreliable. Both are judged in proximity.cpp, not here -
// this file is just the driver.
static const uint16_t LIDAR_STRENGTH_MIN = 100;
static const uint16_t LIDAR_STRENGTH_SATURATED = 65535;

void setupLidar();

// One raw frame, no filtering and no validity policy. Returns false when no
// frame was ready or it was corrupt. Weak, saturated and sunlight-flooded frames
// are passed on: the library flags them, proximity.cpp decides. Filtering, strength gating and range limits all
// live in proximity.cpp so there is a single place that decides what is real.
bool readRawSample(int16_t &outDist_cm, float &outDist_ft, int16_t &outStr, int16_t &outTemp);

// The TF-Luna streams frames unprompted (100Hz out of the box), so a silent UART means
// there is no sensor. True once bytes have arrived within the last LIDAR_SILENT_MS.
bool lidarConnected();

// Keep presence detection alive while the sensor feature is switched off: note any
// traffic and throw the bytes away.
void lidarPoll();
