
#include "host_protocol.h"

// ====================================
// 1. BUILD COMPACT HOST PACKET
// ====================================

bool buildHostFrame(
    HostFrame &frame,
    uint8_t responseHeader,
    const uint8_t *payload,
    uint32_t length)
{
    frame = HostFrame{};

    ResponseHeader decoded =
        decodeResponseHeader(responseHeader);

    // Validate source and payload
    if (decoded.slaveID >= NUM_SLAVES ||
        decoded.channelID >= CHANNELS_PER_SLAVE ||
        decoded.ack != ACK_OK ||
        payload == nullptr ||
        length == 0 ||
        length > HOST_MAX_PAYLOAD)
    {
        return false;
    }

    // Preserve original packed FPGA header
    frame.header[0] = responseHeader;

    // Payload length: MSB followed by LSB
    frame.header[1] = (length >> 8) & 0xFF;
    frame.header[2] = length & 0xFF;

    // Reference original OBC payload
    frame.payload = payload;
    frame.payloadLength = length;

    frame.valid = true;

    return true;
}

// ====================================
// 2. COMPLETE PACKET SIZE
// ====================================

uint32_t hostFrameSize(
    const HostFrame &frame)
{
    if (!frame.valid)
        return 0;

    return HOST_HEADER_SIZE +
           frame.payloadLength;
}

// ====================================
// 3. ACCESS PACKET SECTIONS
// ====================================

bool hostFrameChunk(
    const HostFrame &frame,
    uint32_t offset,
    const uint8_t *&data,
    uint32_t &length)
{
    data = nullptr;
    length = 0;

    if (!frame.valid ||
        offset >= hostFrameSize(frame))
    {
        return false;
    }

    // Section A: Three-byte header
    if (offset < HOST_HEADER_SIZE)
    {
        data = frame.header + offset;
        length = HOST_HEADER_SIZE - offset;

        return true;
    }

    // Section B: Original OBC payload
    offset -= HOST_HEADER_SIZE;

    data = frame.payload + offset;
    length = frame.payloadLength - offset;

    return true;
}
