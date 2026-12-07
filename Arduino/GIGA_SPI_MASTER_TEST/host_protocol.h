
#ifndef OBC_HOST_PROTOCOL_H
#define OBC_HOST_PROTOCOL_H

#include "config.h"
#include "reliable_protocol.h"

// ====================================
// HOST PROTOCOL CONFIGURATION
// ====================================

constexpr uint8_t HOST_MAGIC_1 = 0xA5;
constexpr uint8_t HOST_MAGIC_2 = 0x5A;

constexpr uint8_t HOST_VERSION = 1;
constexpr uint8_t HOST_PACKET_DATA = 0x01;

constexpr uint32_t HOST_HEADER_SIZE = 12;
constexpr uint32_t HOST_CRC_SIZE = 2;

constexpr uint32_t HOST_MAX_PAYLOAD = 65535;

// ====================================
// OUTGOING HOST FRAME
// ====================================

struct HostFrame
{
    uint8_t header[HOST_HEADER_SIZE] = {};

    uint8_t crc[HOST_CRC_SIZE] = {};

    const uint8_t *payload = nullptr;

    uint32_t payloadLength = 0;

    bool valid = false;
};

// ====================================
// FUNCTION DECLARATIONS
// ====================================

// Build outgoing OBC data packet
bool buildHostFrame(
    HostFrame &frame,
    uint8_t slaveID,
    uint8_t channelID,
    uint32_t sequence,
    const uint8_t *payload,
    uint32_t length
);

// Return complete packet size
uint32_t hostFrameSize(
    const HostFrame &frame
);

// Access packet sections for transmission
bool hostFrameChunk(
    const HostFrame &frame,
    uint32_t offset,
    const uint8_t *&data,
    uint32_t &length
);

#endif
