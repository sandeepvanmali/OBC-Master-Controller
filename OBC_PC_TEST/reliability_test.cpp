#include "reliable_protocol.h"
#include <iostream>
#include <cstring>

static bool allPassed = true;

static void check(const char *name, bool result)
{
    std::cout << name << ": "
              << (result ? "PASS" : "FAIL")
              << "\n";

    if (!result)
        allPassed = false;
}

int main()
{
    std::cout
        << "OBC RELIABLE PROTOCOL TEST\n"
        << "==========================\n";

    // 1. Standard CRC reference test
    const uint8_t reference[] =
    {
        '1','2','3','4','5','6','7','8','9'
    };

    uint16_t crc = crc16Update(
        CRC_INITIAL,
        reference,
        sizeof(reference)
    );

    check(
        "Standard CRC-16 reference",
        crc == 0x29B1
    );

    // 2. Create extended WRITE header
    uint8_t header[RELIABLE_HEADER_SIZE];

    uint8_t payload[] =
    {
        0x11, 0x22, 0x33, 0x44, 0x55
    };

    uint8_t command = encodeCommand(
        1,
        2,
        CMD_WRITE_DATA,
        RELIABLE_FLAG
    );

    encodeReliableHeader(
        command,
        sizeof(payload),
        1,
        header
    );

    ReliableHeader decoded =
        decodeReliableHeader(header);

    check(
        "Reliable header encoding",
        decoded.control == 0x69 &&
        decoded.length == 5 &&
        decoded.sequence == 1
    );

    // 3. Generate packet CRC
    uint8_t trailer[CRC_SIZE];

    bool built = buildPacketCRC(
        header,
        payload,
        sizeof(payload),
        trailer
    );

    check(
        "Packet CRC generation",
        built
    );

    check(
        "Valid payload verification",
        verifyPacketCRC(
            header,
            payload,
            sizeof(payload),
            trailer
        )
    );

    // 4. Corrupt one payload bit
    payload[2] ^= 0x01;

    check(
        "Corrupted payload detection",
        !verifyPacketCRC(
            header,
            payload,
            sizeof(payload),
            trailer
        )
    );

    payload[2] ^= 0x01;

    // 5. Corrupt header
    header[0] ^= 0x10;

    check(
        "Corrupted header detection",
        !verifyPacketCRC(
            header,
            payload,
            sizeof(payload),
            trailer
        )
    );

    header[0] ^= 0x10;

    // 6. Corrupt sequence
    header[6] ^= 0x01;

    check(
        "Corrupted sequence detection",
        !verifyPacketCRC(
            header,
            payload,
            sizeof(payload),
            trailer
        )
    );

    header[6] ^= 0x01;

    // 7. Corrupt CRC itself
    trailer[0] ^= 0x01;

    check(
        "Corrupted CRC detection",
        !verifyPacketCRC(
            header,
            payload,
            sizeof(payload),
            trailer
        )
    );

    trailer[0] ^= 0x01;

    // 8. Create valid acknowledgement
    uint8_t ackHeader[RELIABLE_HEADER_SIZE];

    uint8_t ackCRC[CRC_SIZE];

    uint8_t ackControl = encodeResponseHeader(
        1,
        2,
        ACK_OK,
        RELIABLE_FLAG
    );

    encodeReliableHeader(
        ackControl,
        5,
        1,
        ackHeader
    );

    buildPacketCRC(
        ackHeader,
        nullptr,
        0,
        ackCRC
    );

    check(
        "Valid write acknowledgement",
        validateWriteAck(
            ackHeader,
            ackCRC,
            1, 2, 5, 1
        )
    );

    // 9. Old acknowledgement
    check(
        "Stale acknowledgement rejection",
        !validateWriteAck(
            ackHeader,
            ackCRC,
            1, 2, 5, 2
        )
    );

    // 10. Wrong destination
    check(
        "Incorrect address rejection",
        !validateWriteAck(
            ackHeader,
            ackCRC,
            0, 2, 5, 1
        )
    );

    // 11. Incorrect accepted length
    check(
        "Incorrect length rejection",
        !validateWriteAck(
            ackHeader,
            ackCRC,
            1, 2, 4, 1
        )
    );

    std::cout
        << "==========================\n"
        << "FINAL RELIABILITY TEST: "
        << (allPassed ? "PASS" : "FAIL")
        << "\n";

    return allPassed ? 0 : 1;
}
