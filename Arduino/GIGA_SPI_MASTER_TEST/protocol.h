
#ifndef OBC_PROTOCOL_H
#define OBC_PROTOCOL_H

#include "config.h"

// ====================================
// 1. COMMAND TYPES
// ====================================

enum CommandType : uint8_t
{
    CMD_GET_STATUS = 0x00,
    CMD_READ_DATA  = 0x01,
    CMD_WRITE_DATA = 0x02,
    CMD_CONTROL    = 0x03
};

// ====================================
// 2. ACKNOWLEDGEMENT TYPES
// ====================================

enum AckType : uint8_t
{
    ACK_OK      = 0x00,
    ACK_ERROR   = 0x01,
    ACK_BUSY    = 0x02,
    ACK_INVALID = 0x03
};

// ====================================
// 3. PACKET SIZES
// ====================================

constexpr uint8_t STATUS_REQUEST_SIZE = 1;
constexpr uint8_t STATUS_RESPONSE_SIZE = 3;
constexpr uint8_t DATA_REQUEST_SIZE = 3;
constexpr uint8_t DATA_RESPONSE_HEADER_SIZE = 3;

// ====================================
// 4. COMMAND STRUCTURE
// ====================================

struct CommandFields
{
    uint8_t slaveID;
    uint8_t channelID;
    uint8_t command;
    uint8_t flags;
};

// ====================================
// 5. RESPONSE HEADER STRUCTURE
// ====================================

struct ResponseHeader
{
    uint8_t slaveID;
    uint8_t channelID;
    uint8_t ack;
    uint8_t flags;
};

// ====================================
// 6. STATUS RESPONSE STRUCTURE
// ====================================

struct StatusResponse
{
    ResponseHeader header;
    uint32_t occupancy;
};

// ====================================
// 7. DATA REQUEST STRUCTURE
// ====================================

struct DataRequest
{
    CommandFields header;
    uint32_t requestedBytes;
};

// ====================================
// 8. FUNCTION DECLARATIONS
// ====================================

uint8_t encodeCommand(
    uint8_t slaveID,
    uint8_t channelID,
    uint8_t command,
    uint8_t flags
);

CommandFields decodeCommand(uint8_t value);

uint8_t encodeResponseHeader(
    uint8_t slaveID,
    uint8_t channelID,
    uint8_t ack,
    uint8_t flags
);

ResponseHeader decodeResponseHeader(
    uint8_t value
);

bool encodeStatusResponse(
    uint8_t slaveID,
    uint8_t channelID,
    uint8_t ack,
    uint8_t flags,
    uint32_t occupancy,
    uint8_t *packet
);

StatusResponse decodeStatusResponse(
    const uint8_t *packet
);

bool buildDataRequest(
    uint8_t slaveID,
    uint8_t channelID,
    uint32_t requestedBytes,
    uint8_t *packet
);

DataRequest decodeDataRequest(
    const uint8_t *packet
);

void testProtocol();

#endif
