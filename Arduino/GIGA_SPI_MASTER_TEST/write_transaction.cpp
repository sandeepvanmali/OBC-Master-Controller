
#include "write_transaction.h"
#include "protocol.h"

#ifdef ARDUINO
#include "spi_bus.h"
#endif

// ====================================
// COMMON WRITE TRANSACTION
// ====================================

WriteResult writePayloadViaBus(
    const WriteBus &bus,
    uint8_t slaveID,
    uint8_t channelID,
    const uint8_t *payload,
    uint32_t length,
    uint32_t responseWaitUs,
    uint32_t &acceptedBytes)
{
    acceptedBytes = 0;

    // Validate arguments
    if (slaveID >= NUM_SLAVES ||
        channelID >= CHANNELS_PER_SLAVE ||
        payload == nullptr ||
        length == 0 ||
        length > 65535UL ||
        bus.begin == nullptr ||
        bus.end == nullptr ||
        bus.transfer == nullptr ||
        bus.wait == nullptr)
    {
        return WriteResult::INVALID_ARGUMENT;
    }

    // Build 3-byte WRITE request
    uint8_t request[3];

    request[0] = encodeCommand(
        slaveID,
        channelID,
        CMD_WRITE_DATA,
        0
    );

    request[1] =
        static_cast<uint8_t>(length >> 8);

    request[2] =
        static_cast<uint8_t>(length & 0xFF);

    // =================================
    // STATE 1: SELECT SLAVE
    // =================================

    if (!bus.begin(slaveID))
    {
        return WriteResult::NOT_SENT;
    }

    // =================================
    // STATE 2: SEND WRITE HEADER
    // =================================

    if (!bus.transfer(request, nullptr, 3))
    {
        bus.end();

        return WriteResult::UNCONFIRMED;
    }

    // =================================
    // STATE 3: SEND PAYLOAD
    // =================================

    if (!bus.transfer(payload, nullptr, length))
    {
        bus.end();

        return WriteResult::UNCONFIRMED;
    }

    bus.end();

    // =================================
    // STATE 4: WAIT FOR SLAVE RESPONSE
    // =================================

    bus.wait(responseWaitUs);

    // =================================
    // STATE 5: READ ACKNOWLEDGEMENT
    // =================================

    if (!bus.begin(slaveID))
    {
        return WriteResult::UNCONFIRMED;
    }

    uint8_t response[3] = {};

    bool responseReceived =
        bus.transfer(nullptr, response, 3);

    bus.end();

    if (!responseReceived)
    {
        return WriteResult::UNCONFIRMED;
    }

    // =================================
    // STATE 6: VALIDATE RESPONSE
    // =================================

    StatusResponse ack =
        decodeStatusResponse(response);

    // Validate slave and channel address
    if (ack.header.slaveID != slaveID ||
        ack.header.channelID != channelID)
    {
        return WriteResult::UNCONFIRMED;
    }

    // Explicit rejection
    if (ack.header.ack != ACK_OK)
    {
        if (ack.occupancy == 0)
        {
            return WriteResult::REJECTED;
        }

        return WriteResult::UNCONFIRMED;
    }

    // Verify complete payload acceptance
    if (ack.occupancy != length)
    {
        return WriteResult::UNCONFIRMED;
    }

    acceptedBytes = length;

    return WriteResult::ACCEPTED;
}

// ====================================
// PHYSICAL ARDUINO SPI INTERFACE
// ====================================

#ifdef ARDUINO

static void physicalResponseWait(uint32_t us)
{
    delayMicroseconds(us);
}

WriteResult spiWritePayload(
    uint8_t slaveID,
    uint8_t channelID,
    const uint8_t *payload,
    uint32_t length,
    uint32_t responseWaitUs,
    uint32_t &acceptedBytes)
{
    const WriteBus physicalBus =
    {
        beginSlaveTransaction,
        endSlaveTransaction,
        spiTransferBytes,
        physicalResponseWait
    };

    return writePayloadViaBus(
        physicalBus,
        slaveID,
        channelID,
        payload,
        length,
        responseWaitUs,
        acceptedBytes
    );
}

#endif
