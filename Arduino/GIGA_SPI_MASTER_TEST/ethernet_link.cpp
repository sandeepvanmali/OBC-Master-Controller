
#include "ethernet_link.h"

#include <SPI.h>
#include <Ethernet.h>

// ====================================
// 1. ETHERNET CONFIGURATION
// ====================================

constexpr uint8_t ETHERNET_CS_PIN = 10;

constexpr uint16_t HOST_TCP_PORT = 5001;

// Temporary direct LAN configuration
static IPAddress masterIP(192, 168, 10, 2);
static IPAddress hostIP(192, 168, 10, 1);

static IPAddress subnet(255, 255, 255, 0);
static IPAddress gateway(0, 0, 0, 0);
static IPAddress dns(0, 0, 0, 0);

// Locally administered MAC address
static uint8_t macAddress[] =
{
    0x02, 0x4F, 0x42,
    0x43, 0x00, 0x01
};

static EthernetClient client;

static bool ethernetInitialized = false;

// ====================================
// 2. INITIALIZE ETHERNET CONNECTION
// ====================================

bool initializeEthernetLink()
{
    if (ethernetInitialized)
        return ethernetLinkConnected();

    pinMode(ETHERNET_CS_PIN, OUTPUT);
    digitalWrite(ETHERNET_CS_PIN, HIGH);

    // Default SPI bus for Ethernet
    SPI.begin();

    Ethernet.init(ETHERNET_CS_PIN);

    Ethernet.begin(
        macAddress,
        masterIP,
        dns,
        gateway,
        subnet
    );

    if (Ethernet.hardwareStatus() ==
        EthernetNoHardware)
    {
        Serial.println(
            "ETHERNET HARDWARE NOT FOUND"
        );

        return false;
    }

    if (Ethernet.hardwareStatus() !=
        EthernetW5500)
    {
        Serial.println(
            "EXPECTED W5500 CONTROLLER"
        );

        return false;
    }

    if (Ethernet.linkStatus() == LinkOFF)
    {
        Serial.println(
            "ETHERNET CABLE NOT CONNECTED"
        );

        return false;
    }

    client.setConnectionTimeout(1000);

    Serial.println(
        "CONNECTING TO HOST PC"
    );

    if (!client.connect(
        hostIP,
        HOST_TCP_PORT))
    {
        Serial.println(
            "TCP CONNECTION FAILED"
        );

        return false;
    }

    ethernetInitialized = true;

    Serial.println("ETHERNET CONNECTED");

    return true;
}

// ====================================
// 3. CHECK NETWORK CONNECTION
// ====================================

bool ethernetLinkConnected()
{
    return ethernetInitialized &&
           client.connected() &&
           Ethernet.linkStatus() != LinkOFF;
}

// ====================================
// 4. TRANSMIT DATA TO HOST
// ====================================

static int ethernetWriteBytes(
    const uint8_t *data,
    uint32_t length)
{
    if (!ethernetLinkConnected())
        return -1;

    if (data == nullptr)
        return -1;

    if (length == 0)
        return 0;

    int available =
        client.availableForWrite();

    if (available <= 0)
        return 0;

    uint32_t sendLength = length;

    if (sendLength >
        static_cast<uint32_t>(available))
    {
        sendLength =
            static_cast<uint32_t>(available);
    }

    size_t sent = client.write(
        data,
        sendLength
    );

    if (sent == 0 ||
        sent > sendLength)
    {
        return -1;
    }

    return static_cast<int>(sent);
}

// ====================================
// 5. HOST COMMUNICATION INTERFACE
// ====================================

const HostLink &getEthernetHostLink()
{
    static const HostLink link =
    {
        ethernetLinkConnected,
        ethernetWriteBytes
    };

    return link;
}