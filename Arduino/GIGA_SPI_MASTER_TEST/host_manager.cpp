
#include "host_manager.h"
#include "host_protocol.h"
#include "master_buffer.h"
#include "capture_sync.h"
#include <string.h>

// ====================================
// 1. HOST TRANSMISSION CONFIGURATION
// ====================================

constexpr uint32_t HOST_FRAME_OVERHEAD =
    HOST_HEADER_SIZE;

constexpr uint32_t HOST_WIRE_CAPACITY =
    HOST_MAX_PAYLOAD + HOST_FRAME_OVERHEAD;

constexpr uint32_t HOST_BATCH_TARGET = 8192;
constexpr uint32_t HOST_TX_BUDGET = 8192;
constexpr uint32_t HOST_BATCH_MAX_RECORDS = 64;

// ====================================
// 2. HOST TRANSMISSION STATE
// ====================================

static uint8_t wireBuffer[HOST_WIRE_CAPACITY];

static uint32_t wireLength = 0;
static uint32_t txOffset = 0;
static uint32_t accountedOffset = 0;
static uint32_t retainedLength = 0;

static bool connectionSeen = false;
static bool communicationFault = false;

static uint64_t transmittedBytes = 0;
static uint64_t transmittedWireBytes = 0;
static uint64_t transmittedRecords = 0;

// ====================================
// 3. HOST STATISTICS
// ====================================

bool hostHasFault()
{
    return communicationFault;
}

bool hostHasPendingFrame()
{
    return wireLength != 0 ||
           retainedLength != 0;
}

uint64_t hostTransmittedBytes()
{
    return transmittedBytes;
}

uint64_t hostTransmittedWireBytes()
{
    return transmittedWireBytes;
}

uint64_t hostTransmittedRecords()
{
    return transmittedRecords;
}

uint32_t hostRetainedPayloadBytes()
{
    return retainedLength;
}

// ====================================
// 4. PREPARE HOST TRANSMISSION BATCH
// ====================================

static bool prepareBatch()
{
    if (wireLength != 0 ||
        retainedLength != 0)
    {
        return false;
    }

    txOffset = 0;
    accountedOffset = 0;

    for (uint32_t n = 0;
         n < HOST_BATCH_MAX_RECORDS;
         ++n)
    {
        const uint32_t limit =
            n == 0
            ? HOST_WIRE_CAPACITY
            : HOST_BATCH_TARGET;

        if (wireLength +
            HOST_FRAME_OVERHEAD >= limit)
        {
            break;
        }

        const uint32_t capacity =
            limit -
            wireLength -
            HOST_FRAME_OVERHEAD;

        PayloadInfo info = {};

        uint8_t *destination =
            wireBuffer +
            wireLength +
            HOST_HEADER_SIZE;

        // Safely retrieve oldest master record
        {
            CaptureQueueGuard guard;

            if (captureQueueBlocked() ||
                masterBufferUsed() == 0)
            {
                break;
            }

            if (!dequeuePayload(
                    info,
                    destination,
                    capacity))
            {
                if (wireLength == 0)
                    return false;

                break;
            }
        }

        // Track payload retained for transmission
        retainedLength += info.length;

        HostFrame frame;

        // Preserve original packed FPGA header
        if (!buildHostFrame(
                frame,
                info.responseHeader,
                destination,
                info.length))
        {
            return false;
        }

        const uint32_t size =
            hostFrameSize(frame);

        if (size !=
                HOST_FRAME_OVERHEAD + info.length ||
            size > limit - wireLength)
        {
            return false;
        }

        // Copy only the original three-byte header.
        // Payload is already in its final position.
        memcpy(
            wireBuffer + wireLength,
            frame.header,
            HOST_HEADER_SIZE
        );

        wireLength += size;
    }

    return true;
}

// ====================================
// 5. ACCOUNT COMPLETED FRAMES
// ====================================

static bool accountCompletedFrames()
{
    while (accountedOffset < wireLength)
    {
        if (wireLength - accountedOffset <
            HOST_FRAME_OVERHEAD)
        {
            return false;
        }

        const uint8_t *header =
            wireBuffer + accountedOffset;

        // Compact header:
        // Byte 0 = packed FPGA header
        // Byte 1 = length MSB
        // Byte 2 = length LSB

        const uint32_t length =
            (static_cast<uint32_t>(header[1]) << 8) |
            header[2];

        const uint32_t size =
            length + HOST_FRAME_OVERHEAD;

        if (length == 0 ||
            size > wireLength - accountedOffset ||
            length > retainedLength)
        {
            return false;
        }

        if (txOffset < accountedOffset)
            return false;

        // Wait until the complete record
        // has been accepted by TCP.
        if (txOffset - accountedOffset < size)
            break;

        accountedOffset += size;
        retainedLength -= length;

        transmittedBytes += length;
        ++transmittedRecords;
    }

    return true;
}

// ====================================
// 6. TRANSMIT HOST BATCH
// ====================================

static bool transmitBatch(const HostLink &link)
{
    uint32_t budget = HOST_TX_BUDGET;

    while (budget > 0 &&
           txOffset < wireLength)
    {
        uint32_t length =
            wireLength - txOffset;

        if (length > budget)
            length = budget;

        const int sent =
            link.writeBytes(
                wireBuffer + txOffset,
                length
            );

        if (sent < 0 ||
            static_cast<uint32_t>(sent) > length)
        {
            return false;
        }

        // Temporary Ethernet backpressure:
        // preserve all remaining pending bytes.
        if (sent == 0)
            return true;

        const uint32_t accepted =
            static_cast<uint32_t>(sent);

        txOffset += accepted;
        budget -= accepted;

        transmittedWireBytes += accepted;

        if (!accountCompletedFrames())
            return false;
    }

    // Entire batch accepted by TCP transport
    if (txOffset == wireLength)
    {
        if (accountedOffset != wireLength ||
            retainedLength != 0)
        {
            return false;
        }

        wireLength = 0;
        txOffset = 0;
        accountedOffset = 0;
    }

    return true;
}

// ====================================
// 7. HOST SERVICE FUNCTION
// ====================================

bool serviceHost(
    const HostLink &link,
    bool allowData)
{
    if (communicationFault)
        return false;

    if (link.connected == nullptr ||
        link.writeBytes == nullptr)
    {
        communicationFault = true;
        return false;
    }

    if (!link.connected())
    {
        if (connectionSeen)
            communicationFault = true;

        return false;
    }

    connectionSeen = true;

    if (!allowData)
        return true;

    // Never dequeue a new batch while
    // an earlier batch is still pending.
    if (wireLength == 0 &&
        !prepareBatch())
    {
        communicationFault = true;
        return false;
    }

    // No queue mutex held during TCP writes.
    if (!transmitBatch(link))
    {
        communicationFault = true;
        return false;
    }

    return true;
}
