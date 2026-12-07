
#include "protocol.h"

// ====================================
// 1. COMMAND ENCODING
// ====================================

uint8_t encodeCommand(
    uint8_t slaveID,
    uint8_t channelID,
    uint8_t command,
    uint8_t flags)
{
    return ((slaveID & 0x03) << 6) |
           ((channelID & 0x03) << 4) |
           ((command & 0x03) << 2) |
           (flags & 0x03);
}

// ====================================
// 2. COMMAND DECODING
// ====================================

CommandFields decodeCommand(uint8_t value)
{
    CommandFields result;

    result.slaveID = (value >> 6) & 0x03;
    result.channelID = (value >> 4) & 0x03;
    result.command = (value >> 2) & 0x03;
    result.flags = value & 0x03;

    return result;
}

// ====================================
// 3. RESPONSE HEADER ENCODING
// ====================================

uint8_t encodeResponseHeader(
    uint8_t slaveID,
    uint8_t channelID,
    uint8_t ack,
    uint8_t flags)
{
    return ((slaveID & 0x03) << 6) |
           ((channelID & 0x03) << 4) |
           ((ack & 0x03) << 2) |
           (flags & 0x03);
}

// ====================================
// 4. RESPONSE HEADER DECODING
// ====================================

ResponseHeader decodeResponseHeader(
    uint8_t value)
{
    ResponseHeader result;

    result.slaveID = (value >> 6) & 0x03;
    result.channelID = (value >> 4) & 0x03;
    result.ack = (value >> 2) & 0x03;
    result.flags = value & 0x03;

    return result;
}

// ====================================
// 5. STATUS RESPONSE ENCODING
// ====================================

bool encodeStatusResponse(
    uint8_t slaveID,
    uint8_t channelID,
    uint8_t ack,
    uint8_t flags,
    uint32_t occupancy,
    uint8_t *packet)
{
    if (packet == nullptr ||
        slaveID >= NUM_SLAVES ||
        channelID >= CHANNELS_PER_SLAVE ||
        ack > 3 || flags > 3 ||
        occupancy > 65535UL)
    {
        return false;
    }

    packet[0] = encodeResponseHeader(
        slaveID,
        channelID,
        ack,
        flags
    );

    packet[1] = (occupancy >> 8) & 0xFF;
    packet[2] = occupancy & 0xFF;

    return true;
}

// ====================================
// 6. STATUS RESPONSE DECODING
// ====================================

StatusResponse decodeStatusResponse(
    const uint8_t *packet)
{
    StatusResponse response;

    response.header =
        decodeResponseHeader(packet[0]);

    response.occupancy =
        ((uint32_t)packet[1] << 8) |
        packet[2];

    return response;
}

// ====================================
// 7. BUILD DATA REQUEST
// ====================================

bool buildDataRequest(
    uint8_t slaveID,
    uint8_t channelID,
    uint32_t requestedBytes,
    uint8_t *packet)
{
    if (packet == nullptr ||
        slaveID >= NUM_SLAVES ||
        channelID >= CHANNELS_PER_SLAVE ||
        requestedBytes == 0 ||
        requestedBytes > 65535UL)
    {
        return false;
    }

    packet[0] = encodeCommand(
        slaveID,
        channelID,
        CMD_READ_DATA,
        0
    );

    packet[1] =
        (requestedBytes >> 8) & 0xFF;

    packet[2] =
        requestedBytes & 0xFF;

    return true;
}

// ====================================
// 8. DECODE DATA REQUEST
// ====================================

DataRequest decodeDataRequest(
    const uint8_t *packet)
{
    DataRequest request;

    request.header =
        decodeCommand(packet[0]);

    request.requestedBytes =
        ((uint32_t)packet[1] << 8) |
        packet[2];

    return request;
}

// ====================================
// 9. PROTOCOL TEST
// ====================================

void testProtocol()
{
    Serial.println();
    Serial.println("PROTOCOL TEST");

    // Test status request
    uint8_t command = encodeCommand(
        0,
        2,
        CMD_GET_STATUS,
        0
    );

    Serial.print("Status command: 0x");
    Serial.println(command, HEX);

    // Test status response
    uint8_t statusPacket[STATUS_RESPONSE_SIZE];

    if (!encodeStatusResponse(
        0, 2, ACK_OK, 0, 528,
        statusPacket))
    {
        Serial.println("Status encoding failed");
        return;
    }

    StatusResponse response =
        decodeStatusResponse(statusPacket);

    Serial.print("Reported occupancy: ");
    Serial.println(response.occupancy);

    // Test data request
    uint8_t requestPacket[DATA_REQUEST_SIZE];

    if (!buildDataRequest(
        0, 2, response.occupancy,
        requestPacket))
    {
        Serial.println("Request encoding failed");
        return;
    }

    Serial.println("Data request packet:");

    for (uint8_t i = 0;
         i < DATA_REQUEST_SIZE; i++)
    {
        Serial.print("0x");
        Serial.println(requestPacket[i], HEX);
    }

    DataRequest request =
        decodeDataRequest(requestPacket);

    Serial.print("Requested bytes: ");
    Serial.println(request.requestedBytes);

    bool passed =
        response.occupancy == 528 &&
        response.header.slaveID == 0 &&
        response.header.channelID == 2 &&
        response.header.ack == ACK_OK &&
        request.header.command == CMD_READ_DATA &&
        request.header.slaveID == 0 &&
        request.header.channelID == 2 &&
        request.requestedBytes == 528;

    Serial.println(
        passed ? "PROTOCOL TEST PASSED" :
                 "PROTOCOL TEST FAILED"
    );
}

