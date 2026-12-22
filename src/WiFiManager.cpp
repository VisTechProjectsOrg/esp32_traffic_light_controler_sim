// WifiManager.cpp
#include "WiFiManager.h"
#include <DNSServer.h>
#include <ESPmDNS.h>

using namespace WifiManager;

static AsyncWebServer* _serverPtr = nullptr;
static String          _mdnsName;

// Called when station gets an IP
static void onGotIP(arduino_event_id_t event, arduino_event_info_t info) {
    Serial.printf("STA connected, IP %s\n",
                  WiFi.localIP().toString().c_str());
    if (MDNS.begin(_mdnsName.c_str())) {
        Serial.printf("mDNS started as %s.local\n",
                      _mdnsName.c_str());
    }
    // The web server is started by setupWebServer() once its routes exist; starting it
    // here answered early requests with a 500 while the lamp test was still running.
}

// Called when station disconnects
static void onLostIP(arduino_event_id_t event, arduino_event_info_t info) {
    Serial.println("STA lost, reconnecting");
    WiFi.reconnect();
}

// Called when AP starts
static void onAPStart(arduino_event_id_t event, arduino_event_info_t info) {
    Serial.printf("AP started, IP %s\n",
                  WiFi.softAPIP().toString().c_str());
}

void WifiManager::beginStation(const char* ssid, const char* pass,
                               AsyncWebServer &server,
                               const char* mdnsName) {
    _serverPtr = &server;
    _mdnsName  = mdnsName;

    WiFi.onEvent(onGotIP,  ARDUINO_EVENT_WIFI_STA_GOT_IP);
    WiFi.onEvent(onLostIP, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);

    WiFi.begin(ssid, pass);
    Serial.printf("Connecting to STA %s…\n", ssid);
}

static DNSServer dnsServer;
static bool dnsRunning = false;

void WifiManager::captivePortalLoop() {
    if (dnsRunning) dnsServer.processNextRequest();
}

void WifiManager::beginAP(const char* ssid, const char* pass,
                          AsyncWebServer &server) {
    _serverPtr = &server;

    WiFi.onEvent(onAPStart, ARDUINO_EVENT_WIFI_AP_START);

    WiFi.mode(WIFI_AP);
    WiFi.softAP(ssid, pass);
    Serial.printf("Starting AP %s…\n", ssid);

    // Answer every DNS query with our own address. Clients on this AP already use us
    // as their DNS server because we handed that out with the lease, so any hostname
    // typed into a browser lands here - no IP to remember, and no mDNS to wait on.
    IPAddress ip = WiFi.softAPIP();
    if (dnsServer.start(53, "*", ip)) {
        dnsRunning = true;
        Serial.printf("Captive DNS up on %s - any hostname reaches the device\n",
                      ip.toString().c_str());
    } else {
        Serial.println("Captive DNS failed to start; reach the device by IP");
    }
}
