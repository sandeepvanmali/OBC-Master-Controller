
#include "host_protocol.h"

// ====================================
// 1. BUILD OUTGOING HOST PACKET
// ====================================

bool buildHostFrame(
    HostFrame &frame,
    uint8_t slaveID,
    uint8_t channelID,
    uint32_t sequence,
    const uint8_t *payload,
    uint32_t length)
{
    frame = HostFrame{};

    // Validate source and payload
    if (slaveID >= NUM_SLAVES ||
        channelID >= CHANNELS_PER_SLAVE ||
        sequence == 0 ||
        payload == nullptr ||
        length == 0 ||
        length > HOST_MAX_PAYLOAD)
    {
        return false;
    }

    // Start marker
    frame.header[0] = HOST_MAGIC_1;
    frame.header[1] = HOST_MAGIC_2;

    // Version
    frame.header[2] = HOST_VERSION;

    // Packet type: OBC data
    frame.header[3] = HOST_PACKET_DATA;

    // Slave and channel identification
    frame.header[4] = slaveID;
    frame.header[5] = channelID;

    // Payload length
    frame.header[6] =
        static_cast<uint8_t>(length >> 8);

    frame.header[7] =
        static_cast<uint8_t>(length);

    // Sequence number
    frame.header[8] =
        static_cast<uint8_t>(sequence >> 24);

    frame.header[9] =
        static_cast<uint8_t>(sequence >> 16);

    frame.header[10] =
        static_cast<uint8_t>(sequence >> 8);

    frame.header[11] =
        static_cast<uint8_t>(sequence);

    // Reference actual OBC payload
    frame.payload = payload;
    frame.payloadLength = length;

    // Calculate CRC over header
    uint16_t crc = crc16Update(
        CRC_INITIAL,
        frame.header,
        HOST_HEADER_SIZE
    );

    // Extend CRC calculation over payload
    crc = crc16Update(
        crc,
        payload,
        length
    );

    frame.crc[0] =
        static_cast<uint8_t>(crc >> 8);

    frame.crc[1] =
        static_cast<uint8_t>(crc);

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
           frame.payloadLength +
           HOST_CRC_SIZE;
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

    // Section A: Header
    if (offset < HOST_HEADER_SIZE)
    {
        data = frame.header + offset;

        length = HOST_HEADER_SIZE - offset;

        return true;
    }

    offset -= HOST_HEADER_SIZE;

    // Section B: Actual OBC payload
    if (offset < frame.payloadLength)
    {
        data = frame.payload + offset;

        length = frame.payloadLength - offset;

        return true;
    }

    offset -= frame.payloadLength;

    // Section C: CRC
    data = frame.crc + offset;

    length = HOST_CRC_SIZE - offset;

    return true;
}
