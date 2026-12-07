
#ifndef OBC_RELIABLE_PROTOCOL_H
#define OBC_RELIABLE_PROTOCOL_H

#include "config.h"
#include "protocol.h"

// ====================================
// 1. RELIABLE PROTOCOL CONFIGURATION
// ====================================

constexpr uint8_t RELIABLE_FLAG = 0x01;

constexpr uint8_t RELIABLE_HEADER_SIZE = 7;

constexpr uint8_t CRC_SIZE = 2;

constexpr uint16_t CRC_INITIAL = 0xFFFF;

constexpr uint16_t CRC_POLYNOMIAL = 0x1021;

// ====================================
// 2. RELIABLE HEADER STRUCTURE
// ====================================

struct ReliableHeader
{
    uint8_t control;
    uint16_t length;
    uint32_t sequence;
};

// ====================================
// 3. CRC-16 CALCULATION
// ====================================


inline uint16_t crc16Update(
    uint16_t crc,
    const uint8_t *data,
    uint32_t length)
{
    static constexpr uint16_t table[16] =
    {
        0x0000, 0x1021, 0x2042, 0x3063,
        0x4084, 0x50A5, 0x60C6, 0x70E7,
        0x8108, 0x9129, 0xA14A, 0xB16B,
        0xC18C, 0xD1AD, 0xE1CE, 0xF1EF
    };

    for (uint32_t i = 0; i < length; i++)
    {
        crc ^= (uint16_t)data[i] << 8;

        crc = (uint16_t)(
            (crc << 4) ^
            table[(crc >> 12) & 0x0F]
        );

        crc = (uint16_t)(
            (crc << 4) ^
            table[(crc >> 12) & 0x0F]
        );
    }

    return crc;
}

// ====================================
// 4. ENCODE RELIABLE HEADER
// ====================================

inline void encodeReliableHeader(
    uint8_t control,
    uint16_t length,
    uint32_t sequence,
    uint8_t *header)
{
    header[0] = control;

    header[1] = (uint8_t)(length >> 8);
    header[2] = (uint8_t)length;

    header[3] = (uint8_t)(sequence >> 24);
    header[4] = (uint8_t)(sequence >> 16);
    header[5] = (uint8_t)(sequence >> 8);
    header[6] = (uint8_t)sequence;
}

// ====================================
// 5. DECODE RELIABLE HEADER
// ====================================

inline ReliableHeader decodeReliableHeader(
    const uint8_t *header)
{
    ReliableHeader result;

    result.control = header[0];

    result.length =
        ((uint16_t)header[1] << 8) |
        header[2];

    result.sequence =
        ((uint32_t)header[3] << 24) |
        ((uint32_t)header[4] << 16) |
        ((uint32_t)header[5] << 8) |
        header[6];

    return result;
}

// ====================================
// 6. GENERATE PACKET CRC
// ====================================

inline bool buildPacketCRC(
    const uint8_t *header,
    const uint8_t *payload,
    uint32_t payloadLength,
    uint8_t *trailer)
{
    if (header == nullptr ||
        trailer == nullptr ||
        payloadLength > 65535UL ||
        (payloadLength > 0 &&
         payload == nullptr))
    {
        return false;
    }

    uint16_t crc = crc16Update(
        CRC_INITIAL,
        header,
        RELIABLE_HEADER_SIZE
    );

    crc = crc16Update(
        crc,
        payload,
        payloadLength
    );

    trailer[0] = (uint8_t)(crc >> 8);
    trailer[1] = (uint8_t)crc;

    return true;
}

// ====================================
// 7. VERIFY RECEIVED PACKET CRC
// ====================================

inline bool verifyPacketCRC(
    const uint8_t *header,
    const uint8_t *payload,
    uint32_t payloadLength,
    const uint8_t *trailer)
{
    if (trailer == nullptr)
        return false;

    uint8_t expected[CRC_SIZE];

    if (!buildPacketCRC(
        header,
        payload,
        payloadLength,
        expected))
    {
        return false;
    }

    return expected[0] == trailer[0] &&
           expected[1] == trailer[1];
}

// ====================================
// 8. VALIDATE SUCCESSFUL WRITE ACK
// ====================================

inline bool validateWriteAck(
    const uint8_t *header,
    const uint8_t *trailer,
    uint8_t slaveID,
    uint8_t channelID,
    uint16_t expectedLength,
    uint32_t expectedSequence)
{
    if (!verifyPacketCRC(
        header,
        nullptr,
        0,
        trailer))
    {
        return false;
    }

    ReliableHeader packet =
        decodeReliableHeader(header);

    ResponseHeader response =
        decodeResponseHeader(packet.control);

    return response.slaveID == slaveID &&
           response.channelID == channelID &&
           response.ack == ACK_OK &&
           (response.flags & RELIABLE_FLAG) != 0 &&
           packet.length == expectedLength &&
           packet.sequence == expectedSequence;
}

#endif
