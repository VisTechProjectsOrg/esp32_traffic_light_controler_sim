#include "LidarHelper.h"

static TFMPlus tfm;

static const unsigned long LIDAR_SILENT_MS = 1000;
static unsigned long lastTrafficMs = 0;
static bool seenTraffic = false;

void setupLidar()
{
    LIDAR_SERIAL.begin(115200, SERIAL_8N1, LIDAR_RX, LIDAR_TX); // nothing is sent; TX is unused unless wired
    tfm.begin(&LIDAR_SERIAL);
}

static void noteTraffic()
{
    if (LIDAR_SERIAL.available())
    {
        lastTrafficMs = millis();
        seenTraffic = true;
    }
}

bool lidarConnected()
{
    return seenTraffic && millis() - lastTrafficMs < LIDAR_SILENT_MS;
}

void lidarPoll()
{
    noteTraffic();
    while (LIDAR_SERIAL.available())
        LIDAR_SERIAL.read();
}

bool readRawSample(int16_t &outDist_cm, float &outDist_ft, int16_t &outStr, int16_t &outTemp)
{
    int16_t d, s, t;

    // TFMPlus::getData() waits up to a full second for a frame. With the sensor
    // unplugged that stalled the whole loop - lights, web server and ped timing -
    // on every sample. Only ask when a whole frame is already waiting.
    noteTraffic();
    if (LIDAR_SERIAL.available() < TFMP_FRAME_SIZE)
        return false;

    if (!tfm.getData(d, s, t) &&
        tfm.status != TFMP_WEAK && tfm.status != TFMP_STRONG && tfm.status != TFMP_FLOOD)
        return false;

    outDist_cm = d;
    outDist_ft = d * 0.0328084f; // cm -> ft
    outStr = s;
    outTemp = t;
    return true;
}
