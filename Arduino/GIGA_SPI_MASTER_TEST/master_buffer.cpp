
#include "master_buffer.h"
#include "protocol.h"
#include <string.h>

// ====================================
// 1. MASTER RAM ALLOCATION
// ====================================

static uint8_t masterBuffer[
    MASTER_BUFFER_CAPACITY
];

static uint32_t writePosition = 0;
static uint32_t readPosition = 0;
static uint32_t usedBytes = 0;


// ====================================
// 2. INITIALIZATION
// ====================================

void initializeMasterBuffer()
{
    writePosition = 0;
    readPosition = 0;
    usedBytes = 0;
}


// ====================================
// 3. BUFFER STATISTICS
// ====================================

uint32_t masterBufferUsed()
{
    return usedBytes;
}

uint32_t masterBufferFree()
{
    return MASTER_BUFFER_CAPACITY - usedBytes;
}


// ====================================
// 4. INTERNAL CIRCULAR WRITE
// ====================================

static void writeToRing(
    const uint8_t *data,
    uint32_t length)
{
    uint32_t firstPart =
        MASTER_BUFFER_CAPACITY - writePosition;

    if (firstPart > length)
    {
        firstPart = length;
    }

    memcpy(
        &masterBuffer[writePosition],
        data,
        firstPart
    );

    // Wrap around to beginning if required
    if (length > firstPart)
    {
        memcpy(
            masterBuffer,
            data + firstPart,
            length - firstPart
        );
    }

    writePosition =
        (writePosition + length) %
        MASTER_BUFFER_CAPACITY;
}


// ====================================
// 5. INTERNAL CIRCULAR READ
// ====================================

static void readFromRing(
    uint32_t &position,
    uint8_t *data,
    uint32_t length)
{
    uint32_t firstPart =
        MASTER_BUFFER_CAPACITY - position;

    if (firstPart > length)
    {
        firstPart = length;
    }

    memcpy(
        data,
        &masterBuffer[position],
        firstPart
    );

    if (length > firstPart)
    {
        memcpy(
            data + firstPart,
            masterBuffer,
            length - firstPart
        );
    }

    position =
        (position + length) %
        MASTER_BUFFER_CAPACITY;
}


// ====================================
// 6. STORE PAYLOAD RECORD
// ====================================


bool enqueuePayloadWithHeader(
    uint8_t responseHeader,
    const uint8_t *payload,
    uint32_t length)
{
    ResponseHeader decoded =
        decodeResponseHeader(responseHeader);

    // Validate input
    if (decoded.slaveID >= NUM_SLAVES ||
        decoded.channelID >= CHANNELS_PER_SLAVE ||
        decoded.ack != ACK_OK ||
        payload == nullptr ||
        length == 0 ||
        length > 65535UL)
    {
        return false;
    }

    uint32_t recordSize =
        MASTER_RECORD_HEADER_SIZE + length;

    // Prevent overwriting unread data
    if (recordSize > masterBufferFree())
    {
        return false;
    }

    // Compact three-byte record header
    uint8_t header[MASTER_RECORD_HEADER_SIZE];

    header[0] = responseHeader;
    header[1] = (length >> 8) & 0xFF;
    header[2] = length & 0xFF;

    // Store header followed by payload
    writeToRing(header, sizeof(header));
    writeToRing(payload, length);

    usedBytes += recordSize;

    return true;
}

// Compatibility function for simulation
// and existing software tests.
bool enqueuePayload(
    uint8_t slaveID,
    uint8_t channelID,
    const uint8_t *payload,
    uint32_t length)
{
    if (slaveID >= NUM_SLAVES ||
        channelID >= CHANNELS_PER_SLAVE)
    {
        return false;
    }

    uint8_t header = encodeResponseHeader(
        slaveID,
        channelID,
        ACK_OK,
        0
    );

    return enqueuePayloadWithHeader(
        header,
        payload,
        length
    );
}


// ====================================
// 7. RETRIEVE OLDEST PAYLOAD
// ====================================


bool dequeuePayload(
    PayloadInfo &info,
    uint8_t *payload,
    uint32_t capacity)
{
    if (usedBytes < MASTER_RECORD_HEADER_SIZE ||
        payload == nullptr)
    {
        return false;
    }

    // Temporary read pointer
    uint32_t position = readPosition;

    uint8_t header[MASTER_RECORD_HEADER_SIZE];

    readFromRing(
        position,
        header,
        sizeof(header)
    );

    // Decode packed response header
    ResponseHeader decoded =
        decodeResponseHeader(header[0]);

    // Decode payload length
    uint32_t length =
        ((uint32_t)header[1] << 8) |
        header[2];

    uint32_t recordSize =
        MASTER_RECORD_HEADER_SIZE + length;

    // Validate complete record
    if (decoded.slaveID >= NUM_SLAVES ||
        decoded.channelID >= CHANNELS_PER_SLAVE ||
        decoded.ack != ACK_OK ||
        length == 0 ||
        length > capacity ||
        recordSize > usedBytes)
    {
        return false;
    }

    // Retrieve original OBC payload
    readFromRing(position, payload, length);

    // Return source information
    info.slaveID = decoded.slaveID;
    info.channelID = decoded.channelID;
    info.length = length;
    info.responseHeader = header[0];

    // Commit read operation
    readPosition = position;
    usedBytes -= recordSize;

    return true;
}

// ====================================
// 8. MASTER BUFFER SELF-TEST
// ====================================


// ====================================
// 8. MASTER BUFFER SELF-TEST
// ====================================

bool testMasterBuffer()
{
    initializeMasterBuffer();

    // Force wrap-around during testing
    writePosition = MASTER_BUFFER_CAPACITY - 6;
    readPosition = writePosition;

    const uint8_t data1[] =
    {
        0x11, 0x22, 0x33, 0x44, 0x55
    };

    const uint8_t data2[] =
    {
        0xAA, 0xBB, 0xCC
    };

    uint8_t output[5] = {0};

    PayloadInfo info = {};

    // Store two different channel records
    bool passed =
        enqueuePayloadWithHeader(
            0x03, data1, sizeof(data1)) &&
        enqueuePayload(
            1, 2, data2, sizeof(data2)) &&
        masterBufferUsed() == 14;

    // An undersized output must not consume data
    passed = passed &&
        !dequeuePayload(info, output, 2) &&
        masterBufferUsed() == 14;

    // Verify first record
    passed = passed &&
        dequeuePayload(info, output, sizeof(output)) &&
        info.slaveID == 0 &&
        info.channelID == 0 &&
        info.responseHeader == 0x03 &&
        info.length == sizeof(data1) &&
        memcmp(output, data1, sizeof(data1)) == 0;

    // Verify second record
    passed = passed &&
        dequeuePayload(info, output, sizeof(output)) &&
        info.slaveID == 1 &&
        info.channelID == 2 &&
        info.responseHeader == 0x60 &&
        info.length == sizeof(data2) &&
        memcmp(output, data2, sizeof(data2)) == 0;

    // Verify empty buffer
    passed = passed &&
        masterBufferUsed() == 0 &&
        !dequeuePayload(info, output, sizeof(output));

    initializeMasterBuffer();

    return passed;
}
