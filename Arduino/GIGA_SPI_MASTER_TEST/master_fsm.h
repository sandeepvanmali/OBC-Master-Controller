
#ifndef OBC_MASTER_FSM_H
#define OBC_MASTER_FSM_H

#include "config.h"

// Master FSM states
enum class MasterState : uint8_t
{
    IDLE,
    POLL_STATUS,
    EVALUATE,
    TRANSFER,
    CYCLE_COMPLETE,
    ERROR
};

// Initialize master FSM
void initializeMasterFSM();

// Execute current FSM state
void runMasterFSM();

// Get current FSM state
MasterState getMasterState();

// Get current cycle number
uint32_t getCycleNumber();

#endif
