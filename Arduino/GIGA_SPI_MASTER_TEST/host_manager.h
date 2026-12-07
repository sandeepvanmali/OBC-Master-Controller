
#ifndef OBC_HOST_MANAGER_H
#define OBC_HOST_MANAGER_H

#include "host_protocol.h"
#include "master_buffer.h"

// ====================================
// HOST NETWORK INTERFACE
// ====================================

struct HostLink
{
    // Check connection status
    bool (*connected)();

    // Transmit bytes
    // Positive: bytes accepted
    // Zero: network temporarily busy
    // Negative: connection failure
    int (*writeBytes)(
        const uint8_t *data,
        uint32_t length
    );
};

// ====================================
// HOST TRANSMISSION FUNCTIONS
// ====================================

// Service outgoing host communication
bool serviceHost(
    const HostLink &link,
    bool allowData
);

// Check communication failure
bool hostHasFault();

// Check pending transmission
bool hostHasPendingFrame();

// ====================================
// TRANSMISSION STATISTICS
// ====================================

// Payload bytes accepted by network interface
uint64_t hostTransmittedBytes();

// Total packet bytes accepted
uint64_t hostTransmittedWireBytes();

// Number of completed outgoing frames
uint64_t hostTransmittedRecords();

// Payload retained in transmission buffer
uint32_t hostRetainedPayloadBytes();

#endif
