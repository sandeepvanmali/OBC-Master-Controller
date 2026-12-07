
#ifndef OBC_RELIABLE_TRANSACTION_H
#define OBC_RELIABLE_TRANSACTION_H

#include "reliable_protocol.h"
#include "write_transaction.h"
#include "master_buffer.h"

constexpr uint8_t COMMIT_FLAGS = 0x03;

enum class ReliableResult : uint8_t
{
    COMPLETE,
    RETRY_REQUIRED,
    NO_SPACE,
    INVALID_ARGUMENT,
    CONFLICT
};

// Retains the progress of an unfinished READ
struct ReliableReadState
{
    bool active = false;
    bool stored = false;

    uint8_t slaveID = 0;
    uint8_t channelID = 0;

    uint16_t length = 0;
    uint32_t sequence = 0;
};

// Reliable WRITE
ReliableResult reliableWrite(
    const WriteBus &bus,
    uint8_t slaveID,
    uint8_t channelID,
    const uint8_t *payload,
    uint16_t length,
    uint32_t sequence,
    uint32_t waitUs
);

// Reliable READ with safe COMMIT
ReliableResult reliableRead(
    const WriteBus &bus,
    ReliableReadState &state,
    uint8_t slaveID,
    uint8_t channelID,
    uint16_t length,
    uint32_t sequence,
    uint8_t *scratch,
    uint32_t scratchCapacity,
    uint32_t waitUs,
    uint32_t &receivedBytes
);

#ifdef ARDUINO
const WriteBus &physicalReliableBus();
#endif

#endif

bool reliableStatus(
    const WriteBus &bus,
    uint8_t slaveID,
    uint8_t channelID,
    uint32_t sequence,
    uint32_t waitUs,
    uint32_t &occupancy
);
