#include "reliable_transaction.h"
#include <iostream>
#include <vector>
#include <cstring>
#include <cstdlib>

static const uint8_t testData[] =
{
    0x11, 0x22, 0x33, 0x44, 0x55
};

static std::vector<uint8_t> txFrame;
static std::vector<uint8_t> rxFrame;

static std::vector<uint8_t> writtenData;

static bool selected = false;
static bool responding = false;
static bool responsePending = false;
static bool dropResponse = false;

static bool dropWriteAck = true;
static bool corruptRead = true;
static bool dropCommitAck = true;

static uint32_t readSequence = 0;
static uint32_t writeSequence = 0;

static bool readHeld = false;
static bool readCommitted = false;

static uint32_t readRequests = 0;
static uint32_t commitRequests = 0;

static uint32_t writeAccepted = 0;
static uint32_t commitAccepted = 0;

static size_t rxPosition = 0;
static bool allPassed = true;

static void check(const char *name, bool passed)
{
    std::cout << name << ": "
              << (passed ? "PASS" : "FAIL")
              << "\n";

    allPassed &= passed;
}

static void require(bool condition)
{
    if (!condition)
    {
        std::cerr << "INVALID MOCK REQUEST\n";
        std::abort();
    }
}

// Generate simulated FPGA response
static void makeResponse(
    uint16_t length,
    uint32_t sequence,
    uint8_t flags,
    const uint8_t *payload,
    uint32_t payloadLength)
{
    uint8_t header[RELIABLE_HEADER_SIZE];
    uint8_t crc[CRC_SIZE];

    encodeReliableHeader(
        encodeResponseHeader(
            1, 2, ACK_OK, flags
        ),
        length,
        sequence,
        header
    );

    require(buildPacketCRC(
        header,
        payload,
        payloadLength,
        crc
    ));

    rxFrame.assign(
        header,
        header + RELIABLE_HEADER_SIZE
    );

    if (payloadLength > 0)
    {
        rxFrame.insert(
            rxFrame.end(),
            payload,
            payload + payloadLength
        );
    }

    rxFrame.insert(
        rxFrame.end(),
        crc,
        crc + CRC_SIZE
    );

    responsePending = true;
}

// Process request at virtual FPGA
static void processRequest()
{
    require(
        txFrame.size() >=
        RELIABLE_HEADER_SIZE + CRC_SIZE
    );

    ReliableHeader header =
        decodeReliableHeader(txFrame.data());

    CommandFields command =
        decodeCommand(header.control);

    require(command.slaveID == 1);
    require(command.channelID == 2);
    require(header.length == sizeof(testData));

    uint32_t payloadLength =
        command.command == CMD_WRITE_DATA
        ? header.length : 0;

    require(
        txFrame.size() ==
        RELIABLE_HEADER_SIZE +
        payloadLength + CRC_SIZE
    );

    const uint8_t *payload =
        txFrame.data() + RELIABLE_HEADER_SIZE;

    require(verifyPacketCRC(
        txFrame.data(),
        payload,
        payloadLength,
        payload + payloadLength
    ));

    dropResponse = false;

    // WRITE with duplicate suppression
    if (command.command == CMD_WRITE_DATA)
    {
        require(command.flags == RELIABLE_FLAG);

        if (writeAccepted == 0)
        {
            writtenData.assign(
                payload,
                payload + payloadLength
            );

            writeSequence = header.sequence;
            writeAccepted++;
        }
        else
        {
            require(
                writeSequence == header.sequence
            );

            require(memcmp(
                writtenData.data(),
                payload,
                payloadLength
            ) == 0);
        }

        makeResponse(
            header.length,
            header.sequence,
            RELIABLE_FLAG,
            nullptr,
            0
        );

        if (dropWriteAck)
        {
            dropResponse = true;
            dropWriteAck = false;
        }
    }

    // READ without releasing slave data
    else if (command.command == CMD_READ_DATA)
    {
        require(command.flags == RELIABLE_FLAG);
        require(!readCommitted);

        readRequests++;

        if (!readHeld)
        {
            readHeld = true;
            readSequence = header.sequence;
        }

        require(
            readSequence == header.sequence
        );

        makeResponse(
            header.length,
            header.sequence,
            RELIABLE_FLAG,
            testData,
            sizeof(testData)
        );

        if (corruptRead)
        {
            // Corrupt payload after CRC generation
            rxFrame[RELIABLE_HEADER_SIZE] ^= 0x01;

            corruptRead = false;
        }
    }

    // READ COMMIT with duplicate suppression
    else if (command.command == CMD_CONTROL)
    {
        require(command.flags == COMMIT_FLAGS);

        require(
            readSequence == header.sequence
        );

        commitRequests++;

        if (!readCommitted)
        {
            require(readHeld);

            readHeld = false;
            readCommitted = true;

            commitAccepted++;
        }

        makeResponse(
            header.length,
            header.sequence,
            COMMIT_FLAGS,
            nullptr,
            0
        );

        if (dropCommitAck)
        {
            dropResponse = true;
            dropCommitAck = false;
        }
    }
    else
    {
        require(false);
    }
}

// Simulated SPI bus functions
static bool mockBegin(uint8_t slaveID)
{
    if (selected || slaveID != 1)
        return false;

    selected = true;
    responding = responsePending;

    rxPosition = 0;
    txFrame.clear();

    return true;
}

static void mockEnd()
{
    require(selected);

    selected = false;

    if (responding)
    {
        responsePending = false;
        responding = false;
    }
    else
    {
        processRequest();
    }
}

static void mockWait(uint32_t)
{
}

// Simulated SPI byte transfer
static bool mockTransfer(
    const uint8_t *tx,
    uint8_t *rx,
    uint32_t length)
{
    if (!selected)
        return false;

    if (responding)
    {
        if (dropResponse ||
            tx != nullptr ||
            rx == nullptr ||
            rxPosition + length > rxFrame.size())
        {
            return false;
        }

        memcpy(
            rx,
            rxFrame.data() + rxPosition,
            length
        );

        rxPosition += length;

        return true;
    }

    if (tx == nullptr || rx != nullptr)
        return false;

    txFrame.insert(
        txFrame.end(),
        tx,
        tx + length
    );

    return true;
}

int main()
{
    std::cout
        << "OBC RELIABLE RECOVERY TEST\n"
        << "==========================\n";

    const WriteBus bus =
    {
        mockBegin,
        mockEnd,
        mockTransfer,
        mockWait
    };

    initializeMasterBuffer();

    // TEST 1: Lost WRITE acknowledgement
    ReliableResult result = reliableWrite(
        bus, 1, 2,
        testData, sizeof(testData),
        25, 50
    );

    check(
        "Lost WRITE ACK detected",
        result == ReliableResult::RETRY_REQUIRED &&
        writeAccepted == 1
    );

    // TEST 2: Retry same WRITE
    result = reliableWrite(
        bus, 1, 2,
        testData, sizeof(testData),
        25, 50
    );

    check(
        "WRITE retry accepted",
        result == ReliableResult::COMPLETE
    );

    check(
        "Duplicate WRITE prevented",
        writeAccepted == 1 &&
        writtenData.size() == sizeof(testData) &&
        memcmp(
            writtenData.data(),
            testData,
            sizeof(testData)
        ) == 0
    );

    // TEST 3: Corrupted READ payload
    ReliableReadState state;

    uint8_t scratch[32];
    uint32_t received = 0;

    result = reliableRead(
        bus, state, 1, 2,
        sizeof(testData), 26,
        scratch, sizeof(scratch),
        50, received
    );

    check(
        "Corrupted READ rejected",
        result == ReliableResult::RETRY_REQUIRED &&
        masterBufferUsed() == 0 &&
        state.active &&
        !state.stored &&
        received == 0
    );

    check(
        "Slave retained unread data",
        readHeld && !readCommitted
    );

    // TEST 4: READ retry, then lost COMMIT ACK
    result = reliableRead(
        bus, state, 1, 2,
        sizeof(testData), 26,
        scratch, sizeof(scratch),
        50, received
    );

    check(
        "Lost COMMIT ACK detected",
        result == ReliableResult::RETRY_REQUIRED &&
        state.active &&
        state.stored &&
        masterBufferUsed() == 9 &&
        received == 0
    );

    // TEST 5: Prevent conflicting transaction
    result = reliableRead(
        bus, state, 1, 2,
        sizeof(testData), 27,
        scratch, sizeof(scratch),
        50, received
    );

    check(
        "Conflicting READ rejected",
        result == ReliableResult::CONFLICT
    );

    // TEST 6: Retry COMMIT only
    result = reliableRead(
        bus, state, 1, 2,
        sizeof(testData), 26,
        scratch, sizeof(scratch),
        50, received
    );

    check(
        "COMMIT retry successful",
        result == ReliableResult::COMPLETE &&
        received == sizeof(testData) &&
        !state.active
    );

    check(
        "Duplicate master storage prevented",
        readRequests == 2 &&
        masterBufferUsed() == 9
    );

    check(
        "Duplicate slave release prevented",
        commitRequests == 2 &&
        commitAccepted == 1 &&
        readCommitted
    );

    // TEST 7: Verify final stored payload
    PayloadInfo info = {};

    bool dequeued = dequeuePayload(
        info,
        scratch,
        sizeof(scratch)
    );

    check(
        "Final payload integrity",
        dequeued &&
        info.slaveID == 1 &&
        info.channelID == 2 &&
        info.length == sizeof(testData) &&
        memcmp(
            scratch,
            testData,
            sizeof(testData)
        ) == 0 &&
        masterBufferUsed() == 0
    );

    // TEST 8: Full master buffer protection
    static uint8_t fillData[65532];

    bool filled =
        enqueuePayload(0, 0, fillData, 65532) &&
        enqueuePayload(0, 1, fillData, 65532);

    uint32_t oldReadRequests = readRequests;

    result = reliableRead(
        bus, state, 1, 2,
        sizeof(testData), 27,
        scratch, sizeof(scratch),
        50, received
    );

    check(
        "Full master buffer protection",
        filled &&
        result == ReliableResult::NO_SPACE &&
        readRequests == oldReadRequests &&
        !state.active
    );

    initializeMasterBuffer();

    std::cout
        << "==========================\n"
        << "WRITE acceptances: "
        << writeAccepted << "\n"
        << "READ requests: "
        << readRequests << "\n"
        << "COMMIT requests: "
        << commitRequests << "\n"
        << "Slave data releases: "
        << commitAccepted << "\n"
        << "FINAL RECOVERY TEST: "
        << (allPassed ? "PASS" : "FAIL")
        << "\n";

    return allPassed ? 0 : 1;
}
