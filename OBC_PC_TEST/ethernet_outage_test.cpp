#include "config.h"
#include "scheduler.h"
#include "simulation.h"
#include "master_fsm.h"
#include "protocol.h"
#include "master_buffer.h"
#include "host_manager.h"
#include <iostream>

#include <cstdlib>
#include <iomanip>

// ====================================
// SIMULATION CONFIGURATION
// ====================================

constexpr uint64_t WIRE_BYTES_PER_SEC =
    EFFECTIVE_SPI_BPS / 8;

constexpr uint64_t NS_PER_SEC = 1000000000ULL;

constexpr uint32_t TEST_CYCLES = 500;

// Additional response preparation delay
static uint32_t responseWaitUs = 0;

struct TimingChannel
{
    uint32_t occupancy = 0;
    uint32_t peak = 0;
    uint64_t generated = 0;
    uint64_t collected = 0;
    uint64_t dropped = 0;
    uint64_t fraction = 0;
};

static TimingChannel buffers[NUM_SLAVES]
                            [CHANNELS_PER_SLAVE];

static uint64_t nowNs = 0;

static uint64_t ethernetRate = 3000000;

static constexpr uint64_t outageStartNs =
    2000000000ULL;

static uint64_t outageDurationNs = 0;
static uint64_t networkBudget = 0;
static uint64_t networkFraction = 0;

static uint32_t peakMasterQueue = 0;
static uint32_t peakRetainedPayload = 0;

static uint64_t backpressureEvents = 0;
static uint64_t backpressureWaitNs = 0;

static bool captureStopped = false;
static bool hostFault = false;

static uint8_t testPayload[65535];

static bool networkConnected()
{
    return true;
}

static int networkWrite(
    const uint8_t *data,
    uint32_t length)
{
    (void)data;

    uint32_t accepted = length;

    if (accepted > networkBudget)
        accepted = networkBudget;

    networkBudget -= accepted;

    return static_cast<int>(accepted);
}

static const HostLink stressLink =
{
    networkConnected,
    networkWrite
};

static void recordMemoryUsage()
{
    uint32_t used = masterBufferUsed();

    if (used > peakMasterQueue)
        peakMasterQueue = used;

    uint32_t retained = hostRetainedPayloadBytes();

    if (retained > peakRetainedPayload)
        peakRetainedPayload = retained;
}

static void pumpHost()
{
    recordMemoryUsage();

    while (masterBufferUsed() > 0 ||
           hostHasPendingFrame())
    {
        uint64_t before = hostTransmittedWireBytes();

        if (!serviceHost(stressLink, true))
        {
            hostFault = true;
            captureStopped = true;
            break;
        }

        recordMemoryUsage();

        if (hostTransmittedWireBytes() == before)
            break;
    }
}

static void advanceHost(uint64_t ns)
{
    uint64_t credit =
        ((outageDurationNs > 0 &&
          nowNs - ns >= outageStartNs &&
          nowNs - ns < outageStartNs + outageDurationNs)
         ? 0ULL : ethernetRate * ns)
        + networkFraction;

    networkBudget = credit / NS_PER_SEC;
    networkFraction = credit % NS_PER_SEC;

    pumpHost();

    // Do not accumulate unused bandwidth.
    networkBudget = 0;
}

static uint32_t peakOccupancy = 0;
static uint8_t peakSlave = 0;
static uint8_t peakChannel = 0;

static uint64_t failedTransactions = 0;

// ====================================
// ADVANCE SIMULATED TIME
// ====================================

static void advanceTime(uint64_t ns)
{
    // Split simulated intervals at outage boundaries.

    const uint64_t outageEndNs =
        outageStartNs + outageDurationNs;

    if (outageDurationNs > 0)
    {
        if (nowNs < outageStartNs &&
            ns > outageStartNs - nowNs)
        {
            uint64_t first = outageStartNs - nowNs;

            advanceTime(first);
            advanceTime(ns - first);
            return;
        }

        if (nowNs >= outageStartNs &&
            nowNs < outageEndNs &&
            ns > outageEndNs - nowNs)
        {
            uint64_t first = outageEndNs - nowNs;

            advanceTime(first);
            advanceTime(ns - first);
            return;
        }
    }

    nowNs += ns;

    advanceHost(ns);

    // Every channel receives data continuously
    for (uint8_t s = 0; s < NUM_SLAVES; s++)
    {
        for (uint8_t c = 0;
             c < CHANNELS_PER_SLAVE; c++)
        {
            TimingChannel &ch = buffers[s][c];

            uint64_t value =
                (uint64_t)CHANNEL_DATA_RATE * ns
                + ch.fraction;

            uint64_t incoming =
                value / NS_PER_SEC;

            ch.fraction = value % NS_PER_SEC;

            ch.generated += incoming;

            uint64_t newOccupancy =
                ch.occupancy + incoming;

            // Detect and count buffer overflow
            if (newOccupancy > CHANNEL_BUFFER_SIZE)
            {
                ch.dropped +=
                    newOccupancy - CHANNEL_BUFFER_SIZE;

                newOccupancy = CHANNEL_BUFFER_SIZE;
            }

            ch.occupancy = newOccupancy;

            if (ch.occupancy > ch.peak)
                ch.peak = ch.occupancy;

            // Track maximum occupancy
            if (ch.occupancy > peakOccupancy)
            {
                peakOccupancy = ch.occupancy;
                peakSlave = s;
                peakChannel = c;
            }
        }
    }
}

// ====================================
// SIMULATE SPI TRANSFER DURATION
// ====================================

static void transferBytes(uint32_t bytes)
{
    uint64_t durationNs =
        ((uint64_t)bytes * NS_PER_SEC
         + WIRE_BYTES_PER_SEC - 1)
        / WIRE_BYTES_PER_SEC;

    advanceTime(durationNs);
}

static void waitForResponse()
{
    advanceTime(
        (uint64_t)responseWaitUs * 1000ULL
    );
}

// ====================================
// INITIALIZE VIRTUAL FPGA SLAVES
// ====================================

void initializeSimulation()
{
    nowNs = 0;
    peakOccupancy = 0;
    peakSlave = 0;
    peakChannel = 0;
    failedTransactions = 0;

    for (uint8_t s = 0; s < NUM_SLAVES; s++)
    {
        for (uint8_t c = 0;
             c < CHANNELS_PER_SLAVE; c++)
        {
            buffers[s][c] = TimingChannel{};
        }
    }
}

// ====================================
// STATUS REQUEST
// ====================================

bool simulatedStatusRequest(
    uint8_t slaveID,
    uint8_t channelID,
    uint32_t &occupancy)
{
    occupancy = 0;

    if (slaveID >= NUM_SLAVES ||
        channelID >= CHANNELS_PER_SLAVE)
    {
        failedTransactions++;
        return false;
    }

    // TURN 1: Status command - 1 byte
    transferBytes(STATUS_REQUEST_SIZE);

    waitForResponse();

    // Snapshot occupancy before response
    uint32_t snapshot =
        buffers[slaveID][channelID].occupancy;

    // TURN 2: Status response - 3 bytes
    transferBytes(STATUS_RESPONSE_SIZE);

    // Saturate occupancy to the 16-bit maximum
    occupancy = snapshot > 65535UL
        ? 65535UL : snapshot;

    return true;
}

// ====================================
// DATA REQUEST AND RECEPTION
// ====================================

bool simulatedDataRequest(
    uint8_t slaveID,
    uint8_t channelID,
    uint32_t requestedBytes,
    uint32_t &receivedBytes)
{
    receivedBytes = 0;

    if (captureStopped || hostFault)
        return false;

    if (slaveID >= NUM_SLAVES ||
        channelID >= CHANNELS_PER_SLAVE ||
        requestedBytes == 0 ||
        requestedBytes > 65535UL)
    {
        failedTransactions++;
        return false;
    }

    TimingChannel &ch =
        buffers[slaveID][channelID];

    // Model master RAM backpressure before READ.

    uint32_t required =
        requestedBytes + MASTER_RECORD_HEADER_SIZE;

    if (masterBufferFree() < required)
    {
        ++backpressureEvents;

        uint32_t waited = 0;

        while (masterBufferFree() < required &&
               waited < 10 && !hostFault)
        {
            advanceTime(1000000ULL);
            backpressureWaitNs += 1000000ULL;
            ++waited;
        }

        if (masterBufferFree() < required ||
            hostFault)
        {
            captureStopped = true;
            ++failedTransactions;
            return false;
        }
    }

    // TURN 3: Data request - 3 bytes
    transferBytes(DATA_REQUEST_SIZE);

    waitForResponse();

    if (requestedBytes > ch.occupancy)
    {
        failedTransactions++;
        return false;
    }

    // TURN 4: Response header + payload
    transferBytes(
        DATA_RESPONSE_HEADER_SIZE + requestedBytes
    );

    // Conservative assumption:
    // Slave buffer is released only after full read
    if (!enqueuePayload(
            slaveID,
            channelID,
            testPayload,
            requestedBytes))
    {
        captureStopped = true;
        ++failedTransactions;
        return false;
    }

    recordMemoryUsage();

    // Allow the host manager to stage pending data.
    networkBudget = 0;
    pumpHost();

    ch.occupancy -= requestedBytes;
    ch.collected += requestedBytes;

    receivedBytes = requestedBytes;

    return true;
}

// Existing FSM calls this after every cycle.
// New data is already generated continuously.
void simulateIncomingData()
{
}

// ====================================
// MAIN TIMING TEST
// ====================================

int main(int argc, char **argv)
{
    if (argc > 1)
    {
        responseWaitUs =
            static_cast<uint32_t>(
                std::strtoul(argv[1], nullptr, 10)
            );
    }

    if (argc > 2)
    {
        ethernetRate =
            std::strtoull(argv[2], nullptr, 10)
            * 1000ULL;
    }

    if (argc > 3)
    {
        outageDurationNs =
            std::strtoull(argv[3], nullptr, 10)
            * 1000000ULL;
    }

    std::cout << "Ethernet outage: "
              << outageDurationNs / 1000000
              << " ms\n";

    initializeMasterBuffer();

    std::cout << "Ethernet application rate: "
              << ethernetRate / 1000
              << " KB/s\n";

    initializeScheduler();
    initializeSimulation();
    initializeMasterFSM();

    uint32_t completedCycles = 0;

    uint64_t longestCycle = 0;
    uint64_t shortestCycle = UINT64_MAX;

    uint32_t longestCycleNumber = 0;

    for (uint32_t cycle = 1;
         cycle <= TEST_CYCLES; cycle++)
    {
        uint64_t start = nowNs;

        // Reuse existing master FSM
        for (int state = 0; state < 5; state++)
        {
            runMasterFSM();

            if (captureStopped || hostFault)
                break;
        }

        if (captureStopped || hostFault)
            break;

        if (getMasterState() != MasterState::IDLE ||
            getCycleNumber() != cycle)
        {
            std::cout << "FSM TEST FAILED\n";
            return 1;
        }

        ++completedCycles;

        uint64_t duration = nowNs - start;

        if (duration > longestCycle)
        {
            longestCycle = duration;
            longestCycleNumber = cycle;
        }

        if (duration < shortestCycle)
        {
            shortestCycle = duration;
        }

        std::cout << "TIMING Cycle "
                  << cycle << ": "
                  << duration / 1000000.0
                  << " ms\n";
    }

    uint64_t totalGenerated = 0;
    uint64_t totalCollected = 0;
    uint64_t totalRemaining = 0;
    uint64_t totalDropped = 0;

    bool accountingPassed = true;

    std::cout << "\nPER CHANNEL RESULTS\n";

    for (uint8_t s = 0; s < NUM_SLAVES; s++)
    {
        for (uint8_t c = 0;
             c < CHANNELS_PER_SLAVE; c++)
        {
            TimingChannel &ch = buffers[s][c];

            totalGenerated += ch.generated;
            totalCollected += ch.collected;
            totalRemaining += ch.occupancy;
            totalDropped += ch.dropped;

            if (ch.generated !=
                ch.collected + ch.occupancy +
                ch.dropped)
            {
                accountingPassed = false;
            }

            if (channels[s][c].totalReceivedBytes
                != ch.collected)
            {
                accountingPassed = false;
            }

            std::cout
                << "S" << int(s + 1)
                << " CH" << int(c + 1)
                << " | Generated: " << ch.generated
                << " | Collected: " << ch.collected
                << " | Left: " << ch.occupancy
                << " | Lost: " << ch.dropped
                    << " | Peak: " << ch.peak
                    << " B"
                << "\n";
        }
    }

    double peakPercent =
        100.0 * peakOccupancy / CHANNEL_BUFFER_SIZE;

    double seconds = nowNs / 1e9;

    // Snapshot the end of the timed test.
    uint64_t transmittedDuringTest =
        hostTransmittedBytes();

    uint32_t remainingMaster =
        masterBufferUsed();

    uint32_t retainedTX =
        hostRetainedPayloadBytes();

    // Offline drain for accounting only.
    // This is NOT part of the timed simulation.
    networkBudget = 1000000000ULL;
    pumpHost();

    bool hostAccounting =
        hostTransmittedBytes() == totalCollected &&
        masterBufferUsed() == 0 &&
        !hostHasPendingFrame() &&
        !hostFault;

    std::cout
        << "\nMASTER AND ETHERNET STATISTICS\n"
        << "Ethernet rate: "
        << ethernetRate / 1000 << " KB/s\n"
        << "Peak master queue: "
        << peakMasterQueue << " B\n"
        << "Peak retained TX payload: "
        << peakRetainedPayload << " B\n"
        << "Backpressure events: "
        << backpressureEvents << "\n"
        << "Backpressure waiting: "
        << backpressureWaitNs / 1000000.0 << " ms\n"
        << "Capture stopped: "
        << (captureStopped ? "YES" : "NO") << "\n"
        << "Payload accepted during test: "
        << transmittedDuringTest << " B\n"
        << "Remaining master queue: "
        << remainingMaster << " B\n"
        << "Remaining TX payload: "
        << retainedTX << " B\n"
        << "Offline host accounting: "
        << (hostAccounting ? "PASS" : "FAIL")
        << "\n";

    bool passed =
        completedCycles == TEST_CYCLES &&
        !captureStopped &&
        !hostFault &&
        hostAccounting &&
        accountingPassed &&
        totalDropped == 0 &&
        failedTransactions == 0 &&
        peakOccupancy < MAX_SAFE_OCCUPANCY;

    std::cout << std::fixed
              << std::setprecision(4);

    std::cout
        << "\n================================\n"
        << "FINAL ETHERNET OUTAGE REPORT\n"
        << "================================\n"
        << "Completed cycles: " << completedCycles << "\n"
        << "Response wait: " << responseWaitUs << " us\n"
        << "Simulated time: " << seconds << " s\n"
        << "Generated bytes: " << totalGenerated << "\n"
        << "Collected bytes: " << totalCollected << "\n"
        << "Remaining slave bytes: " << totalRemaining << "\n"
        << "Dropped bytes: " << totalDropped << "\n"
        << "Failed transactions: "
        << failedTransactions << "\n"
        << "Average cycle: "
        << (completedCycles ? nowNs / 1000000.0 / completedCycles : 0) << " ms\n"
        << "Shortest cycle: "
        << shortestCycle / 1000000.0 << " ms\n"
        << "Longest cycle: "
        << longestCycle / 1000000.0 << " ms\n"
        << "Longest cycle number: "
        << longestCycleNumber << "\n"
        << "Peak occupancy: " << peakOccupancy << " B\n"
        << "Peak channel: S" << int(peakSlave + 1)
        << " CH" << int(peakChannel + 1) << "\n"
        << "Peak occupancy percentage: "
        << peakPercent << "%\n"
        << "Average collected rate: "
        << totalCollected / seconds / 1000.0
        << " KB/s\n"
        << "Byte accounting: "
        << (accountingPassed ? "PASS" : "FAIL") << "\n"
        << "50% occupancy requirement: "
        << (peakOccupancy < MAX_SAFE_OCCUPANCY
            ? "PASS" : "FAIL") << "\n"
        << "FINAL RESULT: "
        << (passed ? "PASS" : "FAIL") << "\n";

    return passed ? 0 : 1;
}
