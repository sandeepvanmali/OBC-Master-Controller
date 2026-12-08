
#ifndef OBC_SPI_TRANSACTION_H
#define OBC_SPI_TRANSACTION_H

#include "config.h"

// SPI transaction states
enum class SPITransactionState : uint8_t
{
    SEND_REQUEST,
    WAIT_RESPONSE,
    READ_HEADER,
    VALIDATE_HEADER,
    READ_PAYLOAD,
    COMPLETE,
    ERROR
};

// Request channel occupancy
bool spiReadStatus(
    uint8_t slaveID,
    uint8_t channelID,
    uint32_t responseWaitUs,
    uint32_t &occupancy
);

// Request actual payload
bool spiReadPayload(
    uint8_t slaveID,
    uint8_t channelID,
    uint32_t requestedBytes,
    uint8_t *payload,
    uint32_t payloadCapacity,
    uint32_t responseWaitUs,
    uint32_t &receivedBytes,
    uint8_t *responseHeader = nullptr
);

#endif
