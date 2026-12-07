
#include "scheduler.h"
#include "simulation.h"

// ====================================
// 1. CHANNEL STATUS TABLE
// ====================================

ChannelStatus channels[NUM_SLAVES]
                      [CHANNELS_PER_SLAVE];

// Default communication interface
static StatusReadFn readStatus =
    simulatedStatusRequest;

static PayloadReadFn readPayload =
    simulatedDataRequest;

static bool simulationMode = true;
static bool cycleFailed = false;

// ====================================
// 2. COMMUNICATION INTERFACE SELECTION
// ====================================

void configureSchedulerTransport(
    StatusReadFn statusFunction,
    PayloadReadFn payloadFunction,
    bool useSimulation)
{
    if (statusFunction == nullptr ||
        payloadFunction == nullptr)
    {
        return;
    }

    readStatus = statusFunction;
    readPayload = payloadFunction;

    simulationMode = useSimulation;
}

bool schedulerIsSimulation()
{
    return simulationMode;
}

bool schedulerCycleFailed()
{
    return cycleFailed;
}

// ====================================
// 3. INITIALIZE SCHEDULER
// ====================================

void initializeScheduler()
{
    cycleFailed = false;

    for (uint8_t s = 0; s < NUM_SLAVES; s++)
    {
        for (uint8_t c = 0;
             c < CHANNELS_PER_SLAVE; c++)
        {
            channels[s][c] = ChannelStatus{};

            channels[s][c].slaveID = s;
            channels[s][c].channelID = c;
        }
    }
}

// ====================================
// 4. POLL ALL CHANNELS
// ====================================

void pollAllChannels()
{
    cycleFailed = false;

    for (uint8_t s = 0; s < NUM_SLAVES; s++)
    {
        for (uint8_t c = 0;
             c < CHANNELS_PER_SLAVE; c++)
        {
            ChannelStatus &ch = channels[s][c];

            uint32_t occupancy = 0;

            ch.previousOccupancy =
                ch.currentOccupancy;

            ch.previousValid = ch.statusValid;

            ch.statusValid =
                readStatus(s, c, occupancy);

            if (ch.statusValid &&
                occupancy <= CHANNEL_BUFFER_SIZE)
            {
                ch.currentOccupancy = occupancy;
            }
            else
            {
                ch.statusValid = false;
                ch.previousValid = false;
                ch.unchangedCycles = 0;
                cycleFailed = true;
            }
        }
    }
}

// ====================================
// 5. DISPLAY CHANNEL STATUS
// ====================================

void printChannelStatus()
{
    Serial.println("SLAVE | CHANNEL | OCCUPANCY");

    for (uint8_t s = 0; s < NUM_SLAVES; s++)
    {
        for (uint8_t c = 0;
             c < CHANNELS_PER_SLAVE; c++)
        {
            ChannelStatus &ch = channels[s][c];

            Serial.print(s + 1);
            Serial.print("     | ");

            Serial.print(c + 1);
            Serial.print("       | ");

            if (ch.statusValid)
            {
                Serial.print(ch.currentOccupancy);
                Serial.println(" B");
            }
            else
            {
                Serial.println("INVALID");
            }
        }
    }
}

// ====================================
// 6. FINAL SCHEDULING ALGORITHM
// ====================================

void evaluateScheduler()
{
    for (uint8_t s = 0; s < NUM_SLAVES; s++)
    {
        for (uint8_t c = 0;
             c < CHANNELS_PER_SLAVE; c++)
        {
            ChannelStatus &ch = channels[s][c];

            ch.readPending = false;
            ch.requestedBytes = 0;

            // Ignore invalid or empty channels
            if (!ch.statusValid ||
                ch.currentOccupancy == 0)
            {
                ch.unchangedCycles = 0;
                continue;
            }

            // Normal flushing
            if (ch.currentOccupancy >=
                MIN_FLUSH_THRESHOLD)
            {
                ch.readPending = true;

                ch.requestedBytes =
                    ch.currentOccupancy;

                ch.unchangedCycles = 0;

                continue;
            }

            // Residual data below 128 B
            if (ch.previousValid &&
                ch.currentOccupancy ==
                ch.previousOccupancy)
            {
                if (ch.unchangedCycles <
                    STALE_CYCLE_LIMIT)
                {
                    ch.unchangedCycles++;
                }
            }
            else
            {
                ch.unchangedCycles = 1;
            }

            // Three consecutive equal observations
            if (ch.unchangedCycles >=
                STALE_CYCLE_LIMIT)
            {
                ch.readPending = true;

                ch.requestedBytes =
                    ch.currentOccupancy;
            }
        }
    }
}

// ====================================
// 7. DISPLAY SCHEDULED TRANSFERS
// ====================================

void printScheduledTransfers()
{
    uint32_t totalRequested = 0;
    uint8_t selectedChannels = 0;

    Serial.println("SCHEDULED TRANSFERS");

    for (uint8_t s = 0; s < NUM_SLAVES; s++)
    {
        for (uint8_t c = 0;
             c < CHANNELS_PER_SLAVE; c++)
        {
            ChannelStatus &ch = channels[s][c];

            if (!ch.readPending)
                continue;

            selectedChannels++;
            totalRequested += ch.requestedBytes;

            Serial.print("Slave ");
            Serial.print(s + 1);

            Serial.print(" | CH ");
            Serial.print(c + 1);

            Serial.print(" | READ ");
            Serial.print(ch.requestedBytes);
            Serial.print(" B");

            if (ch.requestedBytes <
                MIN_FLUSH_THRESHOLD)
            {
                Serial.println(" | RESIDUAL");
            }
            else
            {
                Serial.println(" | NORMAL");
            }
        }
    }

    Serial.print("Selected channels: ");
    Serial.println(selectedChannels);

    Serial.print("Total requested bytes: ");
    Serial.println(totalRequested);
}

// ====================================
// 8. EXECUTE SELECTED TRANSFERS
// ====================================

void executeScheduledTransfers()
{
    uint32_t cycleReceivedBytes = 0;
    uint8_t successfulTransfers = 0;
    uint8_t failedTransfers = 0;

    for (uint8_t s = 0; s < NUM_SLAVES; s++)
    {
        for (uint8_t c = 0;
             c < CHANNELS_PER_SLAVE; c++)
        {
            ChannelStatus &ch = channels[s][c];

            if (!ch.readPending)
                continue;

            uint32_t receivedBytes = 0;

            bool success = readPayload(
                s,
                c,
                ch.requestedBytes,
                receivedBytes
            );

            if (success &&
                receivedBytes == ch.requestedBytes)
            {
                successfulTransfers++;

                cycleReceivedBytes += receivedBytes;

                ch.totalReceivedBytes += receivedBytes;

                if (simulationMode)
                {
                    Serial.print("Slave ");
                    Serial.print(s + 1);

                    Serial.print(" | CH ");
                    Serial.print(c + 1);

                    Serial.print(" | Received ");
                    Serial.print(receivedBytes);

                    Serial.println(" B | SUCCESS");
                }
            }
            else
            {
                failedTransfers++;
                cycleFailed = true;

                Serial.print("Transfer failed: S");
                Serial.print(s + 1);

                Serial.print(" CH");
                Serial.println(c + 1);
            }

            ch.unchangedCycles = 0;
            ch.readPending = false;
            ch.requestedBytes = 0;

            ch.statusValid = false;
            ch.previousValid = false;

            // Stop physical collection on failure.
            // Reliable recovery will be added later.
            if (cycleFailed && !simulationMode)
            {
                return;
            }
        }
    }

    if (simulationMode)
    {
        Serial.print("Successful transfers: ");
        Serial.println(successfulTransfers);

        Serial.print("Failed transfers: ");
        Serial.println(failedTransfers);

        Serial.print("Cycle received bytes: ");
        Serial.println(cycleReceivedBytes);
    }
}

// ====================================
// 9. CUMULATIVE TRANSFER STATISTICS
// ====================================

void printTransferStatistics()
{
    uint64_t totalBytes = 0;

    for (uint8_t s = 0; s < NUM_SLAVES; s++)
    {
        for (uint8_t c = 0;
             c < CHANNELS_PER_SLAVE; c++)
        {
            totalBytes +=
                channels[s][c].totalReceivedBytes;
        }
    }

    char message[80];

    snprintf(
        message,
        sizeof(message),
        "Total collected bytes: %llu",
        (unsigned long long)totalBytes
    );

    Serial.println(message);
}
