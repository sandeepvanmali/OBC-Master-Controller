#include "config.h"
#include "scheduler.h"
#include "simulation.h"
#include "protocol.h"
#include "master_fsm.h"
#include "spi_bus.h"
#include "spi_transaction.h"
#include "master_buffer.h"
#include "write_transaction.h"
#include "reliable_transaction.h"
#include "host_protocol.h"
#include "host_manager.h"
#include "ethernet_link.h"
#include "capture_sync.h"
#include "capture_scratch.h"
#include <atomic>
#include <chrono>

// ====================================
// 1. OPERATING MODES
// ====================================
enum OperatingMode : uint8_t
{
    MODE_SIMULATION,
    MODE_SPI_DIAGNOSTIC,
    MODE_HARDWARE_CAPTURE
};

// Keep simulation selected until hardware is available.
static volatile OperatingMode requestedMode = MODE_SIMULATION;
static OperatingMode activeMode = MODE_SIMULATION;

// Provisional development parameters; hardware timing is not validated.
constexpr uint32_t RESPONSE_WAIT_US = 50;
constexpr uint8_t MAX_ATTEMPTS = 3;
constexpr uint32_t SPACE_WAIT_MS = 10;

static bool systemReady = false;
static bool captureFault = false;
static uint32_t nextSequence = 1;
static ReliableReadState pendingRead;

static uint64_t statusRetries = 0;
static uint64_t dataRetries = 0;
static uint64_t communicationFailures = 0;
static uint64_t backpressureEvents = 0;

// ====================================
// 2. INDEPENDENT ETHERNET WORKER
// ====================================
static std::atomic<bool> stopHostWorker(false);
static std::atomic<bool> hostWorkerFault(false);
static rtos::Thread hostThread(osPriorityNormal, 8192);

static void hostWorker()
{
    while (!stopHostWorker.load())
    {
        const uint64_t previous = hostTransmittedWireBytes();

        if (!serviceHost(getEthernetHostLink(), true))
        {
            hostWorkerFault.store(true);
            break;
        }

        if (hostTransmittedWireBytes() == previous)
        {
            rtos::ThisThread::sleep_for(std::chrono::milliseconds(1));
        }
        else
        {
            rtos::ThisThread::yield();
        }
    }
}

// ====================================
// 3. SEQUENCE MANAGEMENT
// ====================================
static uint32_t allocateSequence()
{
    // Stop rather than reuse transaction IDs after wraparound.
    if (nextSequence == 0)
        return 0;
    return nextSequence++;
}

// ====================================
// 4. CHECK MASTER BUFFER CAPACITY
// ====================================
static bool ensureMasterSpace(uint32_t requiredBytes)
{
    const uint32_t start = millis();
    bool counted = false;

    while (!hostWorkerFault.load())
    {
        {
            CaptureQueueGuard guard;
            if (masterBufferFree() >= requiredBytes)
                return true;
        }

        if (!counted)
        {
            backpressureEvents++;
            counted = true;
        }

        if (millis() - start >= SPACE_WAIT_MS)
            break;

        rtos::ThisThread::sleep_for(std::chrono::milliseconds(1));
    }

    captureFault = true;
    Serial.println("MASTER BACKPRESSURE LIMIT");
    return false;
}

// ====================================
// 5. RELIABLE STATUS REQUEST
// ====================================
static bool hardwareStatusRequest(uint8_t slaveID,
                                  uint8_t channelID,
                                  uint32_t &occupancy)
{
    occupancy = 0;
    if (captureFault || hostWorkerFault.load())
        return false;

    const uint32_t sequence = allocateSequence();
    if (sequence == 0)
        return false;

    const WriteBus &bus = physicalReliableBus();

    for (uint8_t attempt = 0; attempt < MAX_ATTEMPTS; attempt++)
    {
        if (hostWorkerFault.load())
            return false;
        if (attempt > 0)
            statusRetries++;

        if (reliableStatus(bus, slaveID, channelID, sequence,
                           RESPONSE_WAIT_US, occupancy))
            return true;
    }

    communicationFailures++;
    Serial.println("RELIABLE STATUS FAILED");
    return false;
}

// ====================================
// 6. RELIABLE DATA COLLECTION
// ====================================
static bool hardwareDataRequest(uint8_t slaveID,
                                uint8_t channelID,
                                uint32_t requestedBytes,
                                uint32_t &receivedBytes)
{
    receivedBytes = 0;
    if (captureFault || hostWorkerFault.load() ||
        slaveID >= NUM_SLAVES || channelID >= CHANNELS_PER_SLAVE ||
        requestedBytes == 0 || requestedBytes > sizeof(capturePayloadScratch))
        return false;

    if (pendingRead.active)
    {
        Serial.println("UNRESOLVED READ TRANSACTION");
        return false;
    }

    if (!ensureMasterSpace(requestedBytes + MASTER_RECORD_HEADER_SIZE))
        return false;

    const uint32_t sequence = allocateSequence();
    if (sequence == 0)
        return false;

    const WriteBus &bus = physicalReliableBus();

    // Close the queue gate under the same mutex used by the consumer.
    // Once closed, only this producer accesses master_buffer until COMMIT.
    // This permits the consumer to send a previously staged frame without
    // holding or waiting on the queue mutex for the complete SPI operation.
    {
        CaptureQueueGuard guard;
        captureQueueBlocked() = true;
    }

    for (uint8_t attempt = 0; attempt < MAX_ATTEMPTS; attempt++)
    {
        if (attempt > 0)
            dataRetries++;

        const ReliableResult result = reliableRead(
            bus, pendingRead, slaveID, channelID,
            static_cast<uint16_t>(requestedBytes),
            sequence, capturePayloadScratch, sizeof(capturePayloadScratch),
            RESPONSE_WAIT_US, receivedBytes);

        if (result == ReliableResult::COMPLETE)
        {
            if (receivedBytes != requestedBytes)
            {
                // Keep gate closed on an unexpected inconsistent result.
                communicationFailures++;
                return false;
            }

            {
                CaptureQueueGuard guard;
                captureQueueBlocked() = false;
            }

            rtos::ThisThread::yield();
            return true;
        }

        if (result != ReliableResult::RETRY_REQUIRED)
        {
            communicationFailures++;
            return false;
        }
        // Keep the gate closed and the same sequence on every retry.
    }

    // Preserve pending READ state and keep the gate closed on failure.
    communicationFailures++;
    Serial.println("READ RETRY LIMIT REACHED");
    return false;
}

// ====================================
// 7. SIMULATED HOST CONSUMPTION
// ====================================
static bool drainSimulationBuffer()
{
    // The Ethernet worker is not started in simulation mode.
    PayloadInfo info = {};
    while (masterBufferUsed() > 0)
    {
        if (!dequeuePayload(info, capturePayloadScratch, sizeof(capturePayloadScratch)))
            return false;
    }
    return true;
}

// ====================================
// 8. ERROR HANDLING
// ====================================
static void stopCapture()
{
    captureFault = true;
    systemReady = false;
    stopHostWorker.store(true);

    uint32_t buffered = 0;
    {
        CaptureQueueGuard guard;
        captureQueueBlocked() = true;
        buffered = masterBufferUsed();
    }

    Serial.println("MASTER CAPTURE STOPPED");
    Serial.print("Buffered RAM bytes: ");
    Serial.println(buffered);

    // Do not reset queue, pending READ or staged host data.
    // The worker may finish an already-running network call before stopping.
}

// ====================================
// 9. INITIALIZATION
// ====================================
void setup()
{
    Serial.begin(DEBUG_BAUD_RATE);
    Serial.println("================================");
    Serial.println("OBC MASTER CONTROLLER - STAGE 27");
    Serial.println("================================");

    activeMode = requestedMode;
    initializeMasterBuffer();

    if (!testMasterBuffer())
    {
        Serial.println("MASTER BUFFER TEST FAILED");
        return;
    }
    Serial.println("MASTER BUFFER TEST PASSED");
    initializeScheduler();

    switch (activeMode)
    {
        case MODE_SIMULATION:
            Serial.println("SIMULATION MODE");
            initializeSimulation();
            configureSchedulerTransport(simulatedStatusRequest,
                                        simulatedDataRequest, true);
            testProtocol();
            initializeMasterFSM();
            break;

        case MODE_SPI_DIAGNOSTIC:
            Serial.println("SPI DIAGNOSTIC MODE");
            initializeSPIBus();
            break;

        case MODE_HARDWARE_CAPTURE:
            Serial.println("HARDWARE CAPTURE MODE");
            initializeSPIBus();
            if (!initializeEthernetLink())
            {
                Serial.println("HOST INITIALIZATION FAILED");
                return;
            }
            configureSchedulerTransport(hardwareStatusRequest,
                                        hardwareDataRequest, false);
            initializeMasterFSM();
            {
                CaptureQueueGuard guard;
                captureQueueBlocked() = false;
            }
            stopHostWorker.store(false);
            hostWorkerFault.store(false);
            if (hostThread.start(mbed::callback(hostWorker)) != osOK)
            {
                Serial.println("HOST THREAD START FAILED");
                return;
            }
            break;

        default:
            Serial.println("INVALID MODE");
            return;
    }

    systemReady = true;
    Serial.println("SYSTEM READY");
}

// ====================================
// 10. APPLICATION LOOP
// ====================================
void loop()
{
    if (!systemReady)
    {
        // Allow the worker to exit after a capture fault.
        rtos::ThisThread::sleep_for(std::chrono::milliseconds(1));
        return;
    }

    switch (activeMode)
    {
        case MODE_SIMULATION:
            runMasterFSM();
            if (getMasterState() == MasterState::IDLE)
            {
                if (!drainSimulationBuffer())
                {
                    Serial.println("SIMULATED HOST FAILED");
                    systemReady = false;
                }
            }
            break;

        case MODE_SPI_DIAGNOSTIC:
        {
            uint32_t occupancy = 0;
            if (hardwareStatusRequest(0, 2, occupancy))
            {
                Serial.print("Occupancy: ");
                Serial.println(occupancy);
            }
            else
            {
                Serial.println("SPI STATUS FAILED");
            }
            delay(1000);
            break;
        }

        case MODE_HARDWARE_CAPTURE:
            if (captureFault || hostWorkerFault.load() ||
                getMasterState() == MasterState::ERROR)
            {
                stopCapture();
                break;
            }

            runMasterFSM();

            if (captureFault || hostWorkerFault.load() ||
                getMasterState() == MasterState::ERROR)
            {
                stopCapture();
                break;
            }
            rtos::ThisThread::yield();
            break;

        default:
            systemReady = false;
            break;
    }
}
