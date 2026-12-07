
#ifndef OBC_WRITE_TRANSACTION_H
#define OBC_WRITE_TRANSACTION_H

#include "config.h"

// Result of a write transaction
enum class WriteResult : uint8_t
{
    ACCEPTED,
    INVALID_ARGUMENT,
    NOT_SENT,
    REJECTED,
    UNCONFIRMED
};

// Communication bus interface
struct WriteBus
{
    bool (*begin)(uint8_t slaveID);

    void (*end)();

    bool (*transfer)(
        const uint8_t *tx,
        uint8_t *rx,
        uint32_t length
    );

    void (*wait)(uint32_t us);
};

// Common write transaction function
WriteResult writePayloadViaBus(
    const WriteBus &bus,
    uint8_t slaveID,
    uint8_t channelID,
    const uint8_t *payload,
    uint32_t length,
    uint32_t responseWaitUs,
    uint32_t &acceptedBytes
);

// Physical SPI write function
WriteResult spiWritePayload(
    uint8_t slaveID,
    uint8_t channelID,
    const uint8_t *payload,
    uint32_t length,
    uint32_t responseWaitUs,
    uint32_t &acceptedBytes
);

#endif
