#include "config.h"
#include "scheduler.h"
#include "simulation.h"
#include "master_fsm.h"
#include "protocol.h"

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
static uint32_t responseWaitUs = 50;
static uint32_t scenario = 1;

static uint32_t channelRate(uint8_t s, uint8_t c)
{
    uint32_t index = s * CHANNELS_PER_SLAVE + c;

    switch (scenario)
    {
        case 1:
            return 128000;

        case 2:
            return index == 0 ? 250000 : 128000;

        case 3:
            return index < 2 ? 700000 : 20000;

        case 4:
            return index < 3 ? 700000 : 12000;

        case 5:
            return index < 4 ? 700000 : 20000;

        default:
            return 0;
    }
}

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

static uint32_t peakOccupancy = 0;
static uint8_t peakSlave = 0;
static uint8_t peakChannel = 0;

static uint64_t failedTransactions = 0;

// ====================================
// ADVANCE SIMULATED TIME
// ====================================

static void advanceTime(uint64_t ns)
{
    nowNs += ns;

    // Every channel receives data continuously
    for (uint8_t s = 0; s < NUM_SLAVES; s++)
    {
        for (uint8_t c = 0;
             c < CHANNELS_PER_SLAVE; c++)
        {
            TimingChannel &ch = buffers[s][c];

            uint64_t value =
                (uint64_t)channelRate(s, c) * ns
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
        scenario = std::strtoul(argv[2], nullptr, 10);
    }

    if (scenario < 1 || scenario > 5)
    {
        std::cout << "Invalid scenario\n";
        return 1;
    }

    uint32_t aggregateRate = 0;

    for (uint8_t s = 0; s < NUM_SLAVES; s++)
    {
        for (uint8_t c = 0; c < CHANNELS_PER_SLAVE; c++)
        {
            aggregateRate += channelRate(s, c);
        }
    }

    std::cout << "Scenario: " << scenario << "\n";
    std::cout << "Aggregate input: "
              << aggregateRate / 1000.0
              << " KB/s\n";

    initializeScheduler();
    initializeSimulation();
    initializeMasterFSM();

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
        }

        if (getMasterState() != MasterState::IDLE ||
            getCycleNumber() != cycle)
        {
            std::cout << "FSM TEST FAILED\n";
            return 1;
        }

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
                << " | Rate: " << channelRate(s, c) / 1000.0
                    << " KB/s"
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

    bool passed =
        accountingPassed &&
        totalDropped == 0 &&
        failedTransactions == 0 &&
        peakOccupancy < MAX_SAFE_OCCUPANCY;

    std::cout << std::fixed
              << std::setprecision(4);

    std::cout
        << "\n================================\n"
        << "FINAL MIXED TRAFFIC TIMING REPORT\n"
        << "================================\n"
        << "Completed cycles: " << TEST_CYCLES << "\n"
        << "Response wait: " << responseWaitUs << " us\n"
        << "Simulated time: " << seconds << " s\n"
        << "Generated bytes: " << totalGenerated << "\n"
        << "Collected bytes: " << totalCollected << "\n"
        << "Remaining slave bytes: " << totalRemaining << "\n"
        << "Dropped bytes: " << totalDropped << "\n"
        << "Failed transactions: "
        << failedTransactions << "\n"
        << "Average cycle: "
        << nowNs / 1000000.0 / TEST_CYCLES << " ms\n"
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
