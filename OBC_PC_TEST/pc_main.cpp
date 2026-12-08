#include "config.h"
#include "scheduler.h"
#include "simulation.h"
#include "protocol.h"
#include "master_fsm.h"
#include "master_buffer.h"

static uint8_t hostPayload[65535];

static uint64_t hostSequence[NUM_SLAVES]
                            [CHANNELS_PER_SLAVE] = {};

static uint32_t previous[NUM_SLAVES]
                        [CHANNELS_PER_SLAVE] = {};

static uint8_t stableCount[NUM_SLAVES]
                          [CHANNELS_PER_SLAVE] = {};

static uint32_t expectedRead[NUM_SLAVES]
                            [CHANNELS_PER_SLAVE] = {};

// Expected test byte at host PC
static uint8_t expectedByte(
    uint8_t s,
    uint8_t c,
    uint64_t position)
{
    return static_cast<uint8_t>(
        (position ^
         (position >> 8) ^
         (position >> 16) ^
         (position >> 24) ^
         (s * 61 + c * 17)) & 0xFF
    );
}

// Verify master buffer protection
static bool testBackpressure()
{
    initializeMasterBuffer();
    initializeSimulation();

    const uint32_t fillPayload =
        MASTER_BUFFER_CAPACITY / 2 -
        MASTER_RECORD_HEADER_SIZE;

    if (!enqueuePayload(0, 0, hostPayload, fillPayload) ||
        !enqueuePayload(0, 1, hostPayload, fillPayload))
    {
        return false;
    }

    if (masterBufferFree() != 0)
    {
        return false;
    }

    uint32_t before = 0;
    uint32_t after = 0;
    uint32_t received = 0;

    if (!simulatedStatusRequest(0, 0, before))
    {
        return false;
    }

    bool accepted = simulatedDataRequest(
        0, 0, 528, received
    );

    if (!simulatedStatusRequest(0, 0, after))
    {
        return false;
    }

    bool passed =
        !accepted &&
        received == 0 &&
        before == after &&
        masterBufferFree() == 0;

    initializeMasterBuffer();
    initializeSimulation();

    return passed;
}

int main()
{
    Serial.println("================================");
    Serial.println("OBC PAYLOAD INTEGRITY TEST");
    Serial.println("================================");

    if (!testMasterBuffer())
    {
        Serial.println("MASTER BUFFER TEST FAILED");
        return 1;
    }

    Serial.println("MASTER BUFFER TEST PASSED");

    if (!testBackpressure())
    {
        Serial.println("BACKPRESSURE TEST FAILED");
        return 1;
    }

    Serial.println("BACKPRESSURE TEST PASSED");

    initializeScheduler();
    initializeSimulation();
    initializeMasterBuffer();
    initializeMasterFSM();

    testProtocol();

    constexpr uint32_t TEST_CYCLES = 100;

    const uint32_t initial[4][4] =
    {
        {528, 64, 1024, 0},
        {256, 85, 32, 410},
        {0, 128, 96, 2048},
        {512, 16, 0, 120}
    };

    const uint32_t incoming[4][4] =
    {
        {128, 0, 256, 0},
        {64, 32, 0, 128},
        {0, 128, 16, 512},
        {256, 0, 0, 32}
    };

    uint64_t hostReceived = 0;
    uint32_t recordsReceived = 0;
    uint32_t remainingData = 0;
    uint32_t peakMasterUsage = 0;
    uint32_t peakSlaveOccupancy = 0;

    for (uint32_t cycle = 1;
         cycle <= TEST_CYCLES; cycle++)
    {
        // Independently calculate expected decisions
        for (uint8_t s = 0; s < NUM_SLAVES; s++)
        {
            for (uint8_t c = 0;
                 c < CHANNELS_PER_SLAVE; c++)
            {
                uint32_t occ = 0;

                if (!simulatedStatusRequest(s, c, occ))
                {
                    return 1;
                }

                if (occ > peakSlaveOccupancy)
                    peakSlaveOccupancy = occ;

                expectedRead[s][c] = 0;

                if (occ == 0)
                {
                    stableCount[s][c] = 0;
                }
                else if (occ >= 128)
                {
                    expectedRead[s][c] = occ;
                }
                else
                {
                    if (occ == previous[s][c])
                        stableCount[s][c]++;
                    else
                        stableCount[s][c] = 1;

                    if (stableCount[s][c] >= 3)
                        expectedRead[s][c] = occ;
                }

                previous[s][c] = occ;

                if (expectedRead[s][c] > 0)
                {
                    previous[s][c] = 0;
                    stableCount[s][c] = 0;
                }
            }
        }

        // Run one complete master FSM cycle
        for (int state = 0; state < 5; state++)
        {
            runMasterFSM();
        }

        if (getMasterState() != MasterState::IDLE ||
            getCycleNumber() != cycle)
        {
            Serial.println("FSM TEST FAILED");
            return 1;
        }

        uint32_t used = masterBufferUsed();

        if (used > peakMasterUsage)
            peakMasterUsage = used;

        uint32_t cycleHostBytes = 0;
        remainingData = 0;

        // Virtual host receives records in FIFO order
        for (uint8_t s = 0; s < NUM_SLAVES; s++)
        {
            for (uint8_t c = 0;
                 c < CHANNELS_PER_SLAVE; c++)
            {
                uint32_t length = expectedRead[s][c];

                uint64_t actualRead =
                    channels[s][c].totalReceivedBytes
                    - hostSequence[s][c];

                if (actualRead != length)
                {
                    Serial.println(
                        "SCHEDULING TEST FAILED"
                    );
                    return 1;
                }

                if (length > 0)
                {
                    PayloadInfo info = {};

                    if (!dequeuePayload(
                        info,
                        hostPayload,
                        sizeof(hostPayload)))
                    {
                        Serial.println(
                            "HOST DEQUEUE FAILED"
                        );
                        return 1;
                    }

                    // Verify source and record length
                    if (info.slaveID != s ||
                        info.channelID != c ||
                        info.length != length)
                    {
                        Serial.println(
                            "RECORD ORDER TEST FAILED"
                        );
                        return 1;
                    }

                    // Verify every payload byte
                    for (uint32_t i = 0;
                         i < length; i++)
                    {
                        uint8_t expected =
                            expectedByte(
                                s, c,
                                hostSequence[s][c] + i
                            );

                        if (hostPayload[i] != expected)
                        {
                            Serial.println(
                                "PAYLOAD INTEGRITY FAILED"
                            );
                            return 1;
                        }
                    }

                    hostSequence[s][c] += length;
                    hostReceived += length;
                    cycleHostBytes += length;
                    recordsReceived++;
                }

                uint32_t occupancy = 0;

                if (!simulatedStatusRequest(
                    s, c, occupancy))
                {
                    return 1;
                }

                remainingData += occupancy;

                if (occupancy > peakSlaveOccupancy)
                    peakSlaveOccupancy = occupancy;

                // Check byte conservation per channel
                uint64_t generated =
                    initial[s][c] +
                    (uint64_t)incoming[s][c] * cycle;

                if (hostSequence[s][c] + occupancy
                    != generated)
                {
                    Serial.println(
                        "CHANNEL ACCOUNTING FAILED"
                    );
                    return 1;
                }
            }
        }

        // No unconsumed records should remain
        if (masterBufferUsed() != 0)
        {
            Serial.println("UNEXPECTED MASTER DATA");
            return 1;
        }

        Serial.print("Host verified bytes: ");
        Serial.println(cycleHostBytes);

        Serial.println("PAYLOAD INTEGRITY PASSED");
        Serial.println("CYCLE VALIDATION PASSED");
    }

    uint64_t generated =
        5319ULL + 1552ULL * TEST_CYCLES;

    Serial.println();
    Serial.println("================================");
    Serial.println("FINAL PAYLOAD INTEGRITY REPORT");
    Serial.println("================================");

    Serial.print("Completed cycles: ");
    Serial.println(TEST_CYCLES);

    Serial.print("Total generated bytes: ");
    Serial.println(generated);

    Serial.print("Host verified bytes: ");
    Serial.println(hostReceived);

    Serial.print("Records verified: ");
    Serial.println(recordsReceived);

    Serial.print("Remaining slave bytes: ");
    Serial.println(remainingData);

    Serial.print("Remaining master bytes: ");
    Serial.println(masterBufferUsed());

    Serial.print("Peak master buffer usage: ");
    Serial.println(peakMasterUsage);

    Serial.print("Peak slave occupancy: ");
    Serial.println(peakSlaveOccupancy);

    if (hostReceived + remainingData != generated)
    {
        Serial.println("FINAL ACCOUNTING FAILED");
        return 1;
    }

    Serial.println("Unaccounted bytes: 0");
    Serial.println("ALL PAYLOAD CHECKS PASSED");

    return 0;
}
