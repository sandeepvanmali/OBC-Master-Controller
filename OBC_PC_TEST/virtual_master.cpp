#include "config.h"
#include "scheduler.h"
#include "simulation.h"
#include "master_fsm.h"
#include "master_buffer.h"
#include "host_manager.h"

#include <iostream>
#include <cerrno>
#include <csignal>

#include <sys/socket.h>
#include <arpa/inet.h>
#include <unistd.h>

// ====================================
// 1. TEST CONFIGURATION
// ====================================

constexpr uint32_t TEST_CYCLES = 100;

constexpr uint16_t TCP_PORT = 5001;

static int socketFD = -1;

static bool networkConnected = false;

// ====================================
// 2. CONNECT TO HOST RECEIVER
// ====================================

static bool connectToHost()
{
    socketFD = socket(
        AF_INET,
        SOCK_STREAM,
        0
    );

    if (socketFD < 0)
        return false;

    sockaddr_in address = {};

    address.sin_family = AF_INET;

    address.sin_port = htons(TCP_PORT);

    inet_pton(
        AF_INET,
        "127.0.0.1",
        &address.sin_addr
    );

    if (connect(
        socketFD,
        reinterpret_cast<sockaddr*>(&address),
        sizeof(address)) < 0)
    {
        close(socketFD);
        socketFD = -1;

        return false;
    }

    networkConnected = true;

    return true;
}

// ====================================
// 3. VIRTUAL NETWORK INTERFACE
// ====================================

static bool virtualConnected()
{
    return networkConnected;
}

static int virtualWrite(
    const uint8_t *data,
    uint32_t length)
{
    if (!networkConnected)
        return -1;

    // Deliberately send small chunks
    // to exercise partial transmission.

    if (length > 37)
        length = 37;

    ssize_t sent;

    do
    {
        sent = send(
            socketFD,
            data,
            length,
            0
        );
    }
    while (sent < 0 && errno == EINTR);

    if (sent <= 0)
    {
        networkConnected = false;

        return -1;
    }

    return static_cast<int>(sent);
}

static const HostLink virtualLink =
{
    virtualConnected,
    virtualWrite
};

// ====================================
// 4. COMPLETE HOST TRANSMISSION
// ====================================

static bool drainHost()
{
    uint32_t attempts = 0;

    while (masterBufferUsed() > 0 ||
           hostHasPendingFrame())
    {
        if (!serviceHost(
            virtualLink,
            true))
        {
            return false;
        }

        if (++attempts > 100000)
            return false;
    }

    return true;
}

// ====================================
// 5. MAIN INTEGRATED SIMULATION
// ====================================

int main()
{
    signal(SIGPIPE, SIG_IGN);

    std::cout
        << "VIRTUAL OBC MASTER\n"
        << "==========================\n";

    if (!connectToHost())
    {
        std::cerr
            << "HOST CONNECTION FAILED\n";

        return 1;
    }

    std::cout
        << "HOST CONNECTED\n";

    initializeMasterBuffer();

    initializeScheduler();

    initializeSimulation();

    configureSchedulerTransport(
        simulatedStatusRequest,
        simulatedDataRequest,
        true
    );

    initializeMasterFSM();

    uint32_t peakMasterRAM = 0;

    uint32_t steps = 0;

    bool success = true;

    // Execute complete scheduler cycles
    while (getCycleNumber() < TEST_CYCLES ||
           getMasterState() != MasterState::IDLE)
    {
        runMasterFSM();

        if (getMasterState() ==
            MasterState::ERROR)
        {
            success = false;
            break;
        }

        uint32_t used =
            masterBufferUsed() +
            hostRetainedPayloadBytes();

        if (used > peakMasterRAM)
            peakMasterRAM = used;

        if (!serviceHost(
            virtualLink,
            true))
        {
            success = false;
            break;
        }

        if (++steps > TEST_CYCLES * 20)
        {
            success = false;
            break;
        }
    }

    if (success)
        success = drainHost();

    // =================================
    // 6. CHECK FPGA BUFFER OCCUPANCY
    // =================================

    uint64_t remainingSlaveBytes = 0;

    for (uint8_t s = 0;
         s < NUM_SLAVES; s++)
    {
        for (uint8_t c = 0;
             c < CHANNELS_PER_SLAVE; c++)
        {
            uint32_t occupancy = 0;

            if (!simulatedStatusRequest(
                s, c, occupancy))
            {
                success = false;
            }

            remainingSlaveBytes += occupancy;
        }
    }

    // Initial simulation data + arrivals
    uint64_t generatedBytes =
        5319ULL +
        1552ULL * getCycleNumber();

    uint64_t accountedBytes =
        hostTransmittedBytes() +
        remainingSlaveBytes;

    bool accountingOK =
        generatedBytes == accountedBytes &&
        masterBufferUsed() == 0 &&
        hostRetainedPayloadBytes() == 0;

    // Close TCP connection
    shutdown(socketFD, SHUT_WR);
    close(socketFD);

    networkConnected = false;

    success = success &&
              accountingOK &&
              getCycleNumber() == TEST_CYCLES;

    // =================================
    // 7. FINAL REPORT
    // =================================

    std::cout
        << "\n==========================\n"
        << "FINAL VIRTUAL MASTER REPORT\n"
        << "==========================\n";

    std::cout
        << "Completed cycles: "
        << getCycleNumber() << "\n";

    std::cout
        << "Generated payload: "
        << generatedBytes << " B\n";

    std::cout
        << "Transmitted payload: "
        << hostTransmittedBytes() << " B\n";

    std::cout
        << "Transmitted wire bytes: "
        << hostTransmittedWireBytes() << " B\n";

    std::cout
        << "Transmitted records: "
        << hostTransmittedRecords() << "\n";

    std::cout
        << "Remaining slave data: "
        << remainingSlaveBytes << " B\n";

    std::cout
        << "Remaining master buffer: "
        << masterBufferUsed() << " B\n";

    std::cout
        << "Retained TX payload: "
        << hostRetainedPayloadBytes() << " B\n";

    std::cout
        << "Peak master buffered bytes: "
        << peakMasterRAM << " B\n";

    std::cout
        << "Data accounting: "
        << (accountingOK ? "PASS" : "FAIL")
        << "\n";

    std::cout
        << "FINAL INTEGRATION TEST: "
        << (success ? "PASS" : "FAIL")
        << "\n";

    return success ? 0 : 1;
}
