#include "simulation.h"
#include "protocol.h"
#include "master_buffer.h"
#include "capture_scratch.h"

// Single allocation shared by simulation and hardware capture. Defined
// here so existing desktop simulation build commands still link unchanged.
uint8_t capturePayloadScratch[CAPTURE_SCRATCH_CAPACITY];

static uint32_t simulatedBuffers[NUM_SLAVES][CHANNELS_PER_SLAVE];
static uint64_t readSequence[NUM_SLAVES][CHANNELS_PER_SLAVE];
static bool simulationOverflow = false;

static const uint32_t initial[NUM_SLAVES][CHANNELS_PER_SLAVE] =
{
    {528, 64, 1024, 0},
    {256, 85, 32, 410},
    {0, 128, 96, 2048},
    {512, 16, 0, 120}
};

static const uint32_t arrivals[NUM_SLAVES][CHANNELS_PER_SLAVE] =
{
    {128, 0, 256, 0},
    {64, 32, 0, 128},
    {0, 128, 16, 512},
    {256, 0, 0, 32}
};

static bool validChannel(uint8_t s, uint8_t c)
{
    return s < NUM_SLAVES && c < CHANNELS_PER_SLAVE;
}

void initializeSimulation()
{
    simulationOverflow = false;
    for (uint8_t s = 0; s < NUM_SLAVES; ++s)
    {
        for (uint8_t c = 0; c < CHANNELS_PER_SLAVE; ++c)
        {
            simulatedBuffers[s][c] = initial[s][c];
            readSequence[s][c] = 0;
        }
    }
}


bool simulatedStatusRequest(
    uint8_t s,
    uint8_t c,
    uint32_t &occupancy)
{
    occupancy = 0;

    if (!validChannel(s, c) || simulationOverflow)
        return false;

    const uint8_t request =
        encodeCommand(s, c, CMD_GET_STATUS, 0);

    const CommandFields cmd =
        decodeCommand(request);

    if (cmd.slaveID != s ||
        cmd.channelID != c ||
        cmd.command != CMD_GET_STATUS)
        return false;

    uint8_t response[STATUS_RESPONSE_SIZE];

    if (!encodeStatusResponse(
            s, c, ACK_OK, 0,
            simulatedBuffers[s][c],
            response))
        return false;

    const StatusResponse status =
        decodeStatusResponse(response);

    // Expected saturated occupancy
    const uint32_t expectedOccupancy =
        simulatedBuffers[s][c] > 65535UL
        ? 65535UL
        : simulatedBuffers[s][c];

    if (status.header.slaveID != s ||
        status.header.channelID != c ||
        status.header.ack != ACK_OK ||
        status.occupancy != expectedOccupancy)
        return false;

    occupancy = status.occupancy;

    return true;
}


void simulateIncomingData()
{
    if (simulationOverflow)
        return;

    // Detect overflow before adding the next cycle's arrivals. Report a
    // fault rather than silently clipping data and claiming no loss.
    for (uint8_t s = 0; s < NUM_SLAVES; ++s)
    {
        for (uint8_t c = 0; c < CHANNELS_PER_SLAVE; ++c)
        {
            if (arrivals[s][c] > CHANNEL_BUFFER_SIZE - simulatedBuffers[s][c])
            {
                simulationOverflow = true;
                Serial.println("SIMULATED FPGA BUFFER OVERFLOW");
                return;
            }
        }
    }

    for (uint8_t s = 0; s < NUM_SLAVES; ++s)
        for (uint8_t c = 0; c < CHANNELS_PER_SLAVE; ++c)
            simulatedBuffers[s][c] += arrivals[s][c];
}

bool simulatedDataRequest(uint8_t s, uint8_t c, uint32_t requestedBytes,
                          uint32_t &receivedBytes)
{
    receivedBytes = 0;
    if (!validChannel(s, c) || simulationOverflow ||
        requestedBytes == 0 || requestedBytes > CAPTURE_SCRATCH_CAPACITY ||
        requestedBytes > simulatedBuffers[s][c] ||
        masterBufferFree() < requestedBytes + MASTER_RECORD_HEADER_SIZE)
        return false;

    uint8_t request[DATA_REQUEST_SIZE];
    if (!buildDataRequest(s, c, requestedBytes, request))
        return false;

    const DataRequest cmd = decodeDataRequest(request);
    if (cmd.header.slaveID != s || cmd.header.channelID != c ||
        cmd.header.command != CMD_READ_DATA ||
        cmd.requestedBytes != requestedBytes)
        return false;

    // Reproduce the previously verified deterministic byte pattern.
    for (uint32_t i = 0; i < requestedBytes; ++i)
    {
        const uint64_t position = readSequence[s][c] + i;
        capturePayloadScratch[i] = static_cast<uint8_t>(
            position ^ (position >> 8) ^ (position >> 16) ^
            (position >> 24) ^ (s * 61 + c * 17));
    }

    // enqueuePayload copies the bytes into the independent master ring.
    // Advance the simulated FPGA only after the copy succeeds.
    if (!enqueuePayload(s, c, capturePayloadScratch, requestedBytes))
        return false;

    simulatedBuffers[s][c] -= requestedBytes;
    readSequence[s][c] += requestedBytes;
    receivedBytes = requestedBytes;
    return true;
}
