#include "write_transaction.h"
#include <cstring>
#include <iostream>

static const uint8_t testPayload[] =
{
    0x11, 0x22, 0x33, 0x44, 0x55
};

static uint8_t response[3];

static int phase = 0;
static bool selected = false;
static bool failResponse = false;
static bool failSelect = false;

static bool mockBegin(uint8_t slaveID)
{
    if (failSelect ||
        selected ||
        slaveID != 1)
    {
        return false;
    }

    selected = true;

    return true;
}

static void mockEnd()
{
    selected = false;
}

static void mockWait(uint32_t us)
{
    // No physical delay required
}

static bool mockTransfer(
    const uint8_t *tx,
    uint8_t *rx,
    uint32_t length)
{
    if (!selected)
        return false;

    if (phase == 0)
    {
        const uint8_t expected[] =
        {
            0x68, 0x00, 0x05
        };

        if (tx == nullptr ||
            rx != nullptr ||
            length != 3 ||
            memcmp(tx, expected, 3) != 0)
        {
            return false;
        }

        phase++;

        return true;
    }

    if (phase == 1)
    {
        if (tx == nullptr ||
            rx != nullptr ||
            length != sizeof(testPayload) ||
            memcmp(
                tx,
                testPayload,
                length
            ) != 0)
        {
            return false;
        }

        phase++;

        return true;
    }

    if (phase == 2)
    {
        if (failResponse ||
            tx != nullptr ||
            rx == nullptr ||
            length != 3)
        {
            return false;
        }

        memcpy(rx, response, 3);

        phase++;

        return true;
    }

    return false;
}

static bool runTest(
    const char *name,
    uint8_t header,
    uint16_t acceptedLength,
    bool responseFailure,
    bool selectionFailure,
    WriteResult expected)
{
    phase = 0;
    selected = false;

    failResponse = responseFailure;
    failSelect = selectionFailure;

    response[0] = header;
    response[1] = acceptedLength >> 8;
    response[2] = acceptedLength & 0xFF;

    const WriteBus bus =
    {
        mockBegin,
        mockEnd,
        mockTransfer,
        mockWait
    };

    uint32_t accepted = 0;

    WriteResult result = writePayloadViaBus(
        bus,
        1,
        2,
        testPayload,
        sizeof(testPayload),
        50,
        accepted
    );

    uint32_t expectedAccepted =
        expected == WriteResult::ACCEPTED
        ? sizeof(testPayload) : 0;

    bool passed =
        result == expected &&
        accepted == expectedAccepted &&
        !selected;

    std::cout << name << ": "
              << (passed ? "PASS" : "FAIL")
              << "\n";

    return passed;
}

int main()
{
    bool passed = true;

    std::cout
        << "OBC WRITE TRANSACTION TEST\n"
        << "==========================\n";

    passed &= runTest(
        "Successful write",
        0x60, 5, false, false,
        WriteResult::ACCEPTED
    );

    passed &= runTest(
        "Slave busy rejection",
        0x68, 0, false, false,
        WriteResult::REJECTED
    );

    passed &= runTest(
        "Invalid address response",
        0x20, 5, false, false,
        WriteResult::UNCONFIRMED
    );

    passed &= runTest(
        "Incorrect accepted length",
        0x60, 3, false, false,
        WriteResult::UNCONFIRMED
    );

    passed &= runTest(
        "Missing acknowledgement",
        0x60, 5, true, false,
        WriteResult::UNCONFIRMED
    );

    passed &= runTest(
        "Slave selection failure",
        0x60, 5, false, true,
        WriteResult::NOT_SENT
    );

    std::cout
        << "==========================\n"
        << "FINAL WRITE TEST: "
        << (passed ? "PASS" : "FAIL")
        << "\n";

    return passed ? 0 : 1;
}
