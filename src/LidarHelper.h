#pragma once
#include <Arduino.h>
#include <config.h>
#include <TFMPlus.h>

#define LIDAR_SERIAL Serial2
// Only RX is wired: the sensor streams by itself and picks its own range internally.
#ifndef LIDAR_RX
#define LIDAR_RX 23 // sensor TX; away from the relay side of the board, not a strapping pin
#endif

#if defined(DISTANCE_SENSOR_ENABLED) && \
    (LIDAR_RX == LED_red_pin || LIDAR_RX == LED_yellow_pin || LIDAR_RX == LED_green_pin || \
     LIDAR_RX == PED_walk_pin || LIDAR_RX == PED_dont_walk_pin || \
     LIDAR_RX == PED_countdown_walk_pin || LIDAR_RX == PED_countdown_dont_walk_pin || \
     LIDAR_RX == RGB_LED_PIN)
#error "LIDAR_RX is already used by a relay or the RGB LED. Give the sensor a free pin."
#endif

// TF-Luna returns 65535 when the receiver is saturated, and its own spec calls
// anything under 100 unreliable. Both are judged in proximity.cpp, not here -
// this file is just the driver.
static const int16_t LIDAR_STRENGTH_MIN = 100;
static const uint16_t LIDAR_STRENGTH_SATURATED = 65535;

void setupLidar();

// One raw frame, no filtering and no validity policy. Returns false when no
// frame was ready or the library rejected it. Filtering, strength gating and range limits all
// live in proximity.cpp so there is a single place that decides what is real.
bool readRawSample(int16_t &outDist_cm, float &outDist_ft, int16_t &outStr, int16_t &outTemp);

// The TF-Luna streams frames unprompted (100Hz out of the box), so a silent UART means
// there is no sensor. True once bytes have arrived within the last LIDAR_SILENT_MS.
bool lidarConnected();

// Keep presence detection alive while the sensor feature is switched off: note any
// traffic and throw the bytes away.
void lidarPoll();
