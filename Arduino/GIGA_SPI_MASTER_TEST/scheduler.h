
#ifndef OBC_SCHEDULER_H
#define OBC_SCHEDULER_H

#include "config.h"

struct ChannelStatus
{
    uint8_t slaveID;
    uint8_t channelID;

    uint32_t currentOccupancy;
    uint32_t previousOccupancy;

    uint8_t unchangedCycles;

    bool statusValid;
    bool previousValid;
    bool readPending;

    uint32_t requestedBytes;

    uint64_t totalReceivedBytes;
};

extern ChannelStatus channels[NUM_SLAVES]
                             [CHANNELS_PER_SLAVE];

// Communication interface function types
using StatusReadFn = bool (*)(
    uint8_t,
    uint8_t,
    uint32_t &
);

using PayloadReadFn = bool (*)(
    uint8_t,
    uint8_t,
    uint32_t,
    uint32_t &
);

// Select communication interface
void configureSchedulerTransport(
    StatusReadFn statusFunction,
    PayloadReadFn payloadFunction,
    bool simulationMode
);

bool schedulerIsSimulation();
bool schedulerCycleFailed();

// Initialization
void initializeScheduler();

// Status polling
void pollAllChannels();
void printChannelStatus();

// Scheduling
void evaluateScheduler();
void printScheduledTransfers();

// Data collection
void executeScheduledTransfers();
void printTransferStatistics();

#endif
