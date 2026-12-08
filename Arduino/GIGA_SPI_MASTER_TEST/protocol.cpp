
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
        occupancy > CHANNEL_BUFFER_SIZE)
    {
        return false;
    }

    // Saturate full-buffer occupancy
    // to the maximum 16-bit value.
    if (occupancy > 65535UL)
    {
        occupancy = 65535UL;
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
    
    // ====================================
    // OCCUPANCY BOUNDARY TEST
    // ====================================

    Serial.println();
    Serial.println("OCCUPANCY BOUNDARY TEST");

    const uint32_t testValues[] = {
        0, 127, 128, 528, 32768,
        65534, 65535, 65536, 65537
    };

    bool boundaryPassed = true;

    for (uint8_t i = 0; i < 9; i++)
    {
        uint32_t actual = testValues[i];

        uint8_t packet[STATUS_RESPONSE_SIZE];

        bool encoded = encodeStatusResponse(
            0, 0, ACK_OK, 0,
            actual, packet
        );

        bool valid;

        Serial.print("Actual occupancy: ");
        Serial.print(actual);

        if (actual > CHANNEL_BUFFER_SIZE)
        {
            valid = !encoded;
            Serial.print(" | Expected rejection");
        }
        else
        {
            uint32_t expected =
                actual > 65535UL ?
                65535UL : actual;

            valid = false;

            if (encoded)
            {
                StatusResponse decoded =
                    decodeStatusResponse(packet);

                valid =
                    decoded.occupancy == expected;

                Serial.print(" | Reported: ");
                Serial.print(decoded.occupancy);
            }
        }

        Serial.println(
            valid ? " | PASS" : " | FAIL"
        );

        boundaryPassed =
            boundaryPassed && valid;
    }

    // Verify READ request boundaries

    uint8_t readPacket[DATA_REQUEST_SIZE];

    bool readLimitPassed =
        buildDataRequest(
            0, 0, 65535UL, readPacket
        ) &&
        decodeDataRequest(
            readPacket
        ).requestedBytes == 65535UL &&
        !buildDataRequest(
            0, 0, 65536UL, readPacket
        ) &&
        !buildDataRequest(
            0, 0, 0, readPacket
        );

    Serial.println(
        readLimitPassed ?
        "READ LENGTH LIMIT TEST PASSED" :
        "READ LENGTH LIMIT TEST FAILED"
    );

    Serial.println(
        boundaryPassed ?
        "BOUNDARY TEST PASSED" :
        "BOUNDARY TEST FAILED"
    );

    passed = passed &&
             boundaryPassed &&
             readLimitPassed;

    Serial.println(
        passed ? "PROTOCOL TEST PASSED" :
                 "PROTOCOL TEST FAILED"
    );
}

