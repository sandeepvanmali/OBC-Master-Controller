
#include "master_fsm.h"
#include "scheduler.h"
#include "simulation.h"

static MasterState currentState =
    MasterState::IDLE;

static uint32_t cycleNumber = 0;

void initializeMasterFSM()
{
    currentState = MasterState::IDLE;
    cycleNumber = 0;

    Serial.println("Master FSM initialized");
}

MasterState getMasterState()
{
    return currentState;
}

uint32_t getCycleNumber()
{
    return cycleNumber;
}

void runMasterFSM()
{
    bool simulation = schedulerIsSimulation();

    switch (currentState)
    {
        case MasterState::IDLE:

            cycleNumber++;

            if (simulation)
            {
                Serial.println();
                Serial.println("================");

                Serial.print("Cycle: ");
                Serial.println(cycleNumber);
            }

            currentState =
                MasterState::POLL_STATUS;

            break;

        case MasterState::POLL_STATUS:

            pollAllChannels();

            if (schedulerCycleFailed() &&
                !simulation)
            {
                Serial.println("STATUS POLL FAILED");

                currentState = MasterState::ERROR;
                break;
            }

            if (simulation)
                printChannelStatus();

            currentState =
                MasterState::EVALUATE;

            break;

        case MasterState::EVALUATE:

            evaluateScheduler();

            if (simulation)
                printScheduledTransfers();

            currentState =
                MasterState::TRANSFER;

            break;

        case MasterState::TRANSFER:

            executeScheduledTransfers();

            if (schedulerCycleFailed() &&
                !simulation)
            {
                Serial.println("DATA TRANSFER FAILED");

                currentState = MasterState::ERROR;
                break;
            }

            currentState =
                MasterState::CYCLE_COMPLETE;

            break;

        case MasterState::CYCLE_COMPLETE:

            if (simulation)
            {
                printTransferStatistics();

                simulateIncomingData();

                // Debugging only
                delay(1000);
            }

            // Immediately begin the next cycle
            // during physical operation
            currentState = MasterState::IDLE;

            break;

        case MasterState::ERROR:

            // Remain stopped pending recovery
            break;

        default:

            Serial.println("Invalid FSM state");

            currentState = MasterState::ERROR;

            break;
    }
}
