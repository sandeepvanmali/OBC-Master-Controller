
#ifndef OBC_SIMULATION_H
#define OBC_SIMULATION_H

#include "config.h"

void initializeSimulation();

bool simulatedStatusRequest(
    uint8_t slaveID,
    uint8_t channelID,
    uint32_t &occupancy
);

void simulateIncomingData();

bool simulatedDataRequest(
    uint8_t slaveID,
    uint8_t channelID,
    uint32_t requestedBytes,
    uint32_t &receivedBytes
);

#endif

