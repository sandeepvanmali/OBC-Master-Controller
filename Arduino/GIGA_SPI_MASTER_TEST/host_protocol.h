
#ifndef OBC_HOST_PROTOCOL_H
#define OBC_HOST_PROTOCOL_H

#include "config.h"
#include "protocol.h"

// ====================================
// 1. COMPACT HOST PROTOCOL CONFIGURATION
// ====================================

constexpr uint32_t HOST_HEADER_SIZE = 3;
constexpr uint32_t HOST_MAX_PAYLOAD = 65535;

// ====================================
// 2. OUTGOING HOST FRAME
// ====================================

struct HostFrame
{
    uint8_t header[HOST_HEADER_SIZE] = {};

    const uint8_t *payload = nullptr;

    uint32_t payloadLength = 0;

    bool valid = false;
};

// ====================================
// 3. FUNCTION DECLARATIONS
// ====================================

bool buildHostFrame(
    HostFrame &frame,
    uint8_t responseHeader,
    const uint8_t *payload,
    uint32_t length
);

uint32_t hostFrameSize(
    const HostFrame &frame
);

bool hostFrameChunk(
    const HostFrame &frame,
    uint32_t offset,
    const uint8_t *&data,
    uint32_t &length
);

#endif
