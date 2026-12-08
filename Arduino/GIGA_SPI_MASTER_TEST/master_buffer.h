
#ifndef OBC_MASTER_BUFFER_H
#define OBC_MASTER_BUFFER_H

#include "config.h"

// Master circular buffer capacity
constexpr uint32_t MASTER_BUFFER_CAPACITY =
    128UL * 1024UL;

// Internal metadata header size
constexpr uint32_t MASTER_RECORD_HEADER_SIZE = 3;

// Payload identification
struct PayloadInfo
{
    uint8_t slaveID;
    uint8_t channelID;
    uint16_t length;
    uint8_t responseHeader;
};
bool enqueuePayloadWithHeader(
    uint8_t responseHeader,
    const uint8_t *payload,
    uint32_t length
);

// Initialize master buffer
void initializeMasterBuffer();

// Store a complete payload record
bool enqueuePayload(
    uint8_t slaveID,
    uint8_t channelID,
    const uint8_t *payload,
    uint32_t length
);

// Retrieve oldest payload record
bool dequeuePayload(
    PayloadInfo &info,
    uint8_t *payload,
    uint32_t capacity
);

// Buffer statistics
uint32_t masterBufferUsed();
uint32_t masterBufferFree();

// Buffer self-test
bool testMasterBuffer();

#endif
