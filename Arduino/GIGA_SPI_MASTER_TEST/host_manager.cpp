#include "host_manager.h"
#include "capture_sync.h"
#include <string.h>

// Stage 28: batch complete host frames in one contiguous wire buffer.
// A large record is never split into separate protocol frames.
constexpr uint32_t HOST_FRAME_OVERHEAD = HOST_HEADER_SIZE + HOST_CRC_SIZE;
constexpr uint32_t HOST_WIRE_CAPACITY = HOST_MAX_PAYLOAD + HOST_FRAME_OVERHEAD;
constexpr uint32_t HOST_BATCH_TARGET = 8192;
constexpr uint32_t HOST_TX_BUDGET = 8192;
constexpr uint32_t HOST_BATCH_MAX_RECORDS = 64;

// Owned exclusively by the host worker in hardware mode.
// Desktop simulation uses this same manager in a single thread.
static uint8_t wireBuffer[HOST_WIRE_CAPACITY];
static uint32_t wireLength = 0;
static uint32_t txOffset = 0;
static uint32_t accountedOffset = 0;
static uint32_t retainedLength = 0;
static uint32_t nextHostSequence = 1;
static bool connectionSeen = false;
static bool communicationFault = false;

static uint64_t transmittedBytes = 0;
static uint64_t transmittedWireBytes = 0;
static uint64_t transmittedRecords = 0;

bool hostHasFault() { return communicationFault; }
bool hostHasPendingFrame() { return wireLength != 0 || retainedLength != 0; }
uint64_t hostTransmittedBytes() { return transmittedBytes; }
uint64_t hostTransmittedWireBytes() { return transmittedWireBytes; }
uint64_t hostTransmittedRecords() { return transmittedRecords; }
uint32_t hostRetainedPayloadBytes() { return retainedLength; }

// Gather available committed records only; never wait to fill a batch.
// The queue API guarantees that an insufficient output capacity does not
// consume the next record. A large record is retried in a fresh batch.
static bool prepareBatch()
{
    if (wireLength != 0 || retainedLength != 0)
        return false;

    txOffset = 0;
    accountedOffset = 0;

    for (uint32_t n = 0; n < HOST_BATCH_MAX_RECORDS; ++n)
    {
        const uint32_t limit = n == 0 ? HOST_WIRE_CAPACITY : HOST_BATCH_TARGET;
        if (wireLength + HOST_FRAME_OVERHEAD >= limit)
            break;

        const uint32_t capacity = limit - wireLength - HOST_FRAME_OVERHEAD;
        PayloadInfo info = {};
        uint8_t *destination = wireBuffer + wireLength + HOST_HEADER_SIZE;

        {
            CaptureQueueGuard guard;
            // Stage 26/27 producer owns the queue while its gate is closed.
            if (captureQueueBlocked() || masterBufferUsed() == 0)
                break;

            if (nextHostSequence == 0)
            {
                // Finish an already-staged batch before reporting exhaustion.
                if (wireLength != 0)
                    break;
                return false;
            }

            if (!dequeuePayload(info, destination, capacity))
            {
                // The next record may not fit the remaining batch space.
                // On a fresh batch, capacity covers every valid record.
                if (wireLength == 0)
                    return false;
                break;
            }
        }

        // Retain the data even if frame construction fails unexpectedly.
        retainedLength += info.length;

        // CRC generation occurs outside the queue mutex. The payload is
        // already in its final wire location; no extra payload copy needed.
        HostFrame frame;
        if (!buildHostFrame(frame, info.slaveID, info.channelID,
                            nextHostSequence, destination, info.length))
            return false;

        const uint32_t size = hostFrameSize(frame);
        if (size != HOST_FRAME_OVERHEAD + info.length ||
            size > limit - wireLength)
            return false;

        memcpy(wireBuffer + wireLength, frame.header, HOST_HEADER_SIZE);
        memcpy(destination + info.length, frame.crc, HOST_CRC_SIZE);
        wireLength += size;
        ++nextHostSequence;
    }

    return true;
}

// Update payload and record statistics only at complete frame boundaries.
// Bytes accepted for a partial record count only as wire bytes until its
// complete frame has been accepted by the transport.
static bool accountCompletedFrames()
{
    while (accountedOffset < wireLength)
    {
        if (wireLength - accountedOffset < HOST_FRAME_OVERHEAD)
            return false;

        const uint8_t *header = wireBuffer + accountedOffset;
        const uint32_t length = (static_cast<uint32_t>(header[6]) << 8) | header[7];
        const uint32_t size = length + HOST_FRAME_OVERHEAD;

        if (length == 0 || size > wireLength - accountedOffset ||
            length > retainedLength)
            return false;

        if (txOffset < accountedOffset)
            return false;
        if (txOffset - accountedOffset < size)
            break;

        accountedOffset += size;
        retainedLength -= length;
        transmittedBytes += length;
        ++transmittedRecords;
    }
    return true;
}

static bool transmitBatch(const HostLink &link)
{
    uint32_t budget = HOST_TX_BUDGET;

    while (budget > 0 && txOffset < wireLength)
    {
        uint32_t length = wireLength - txOffset;
        if (length > budget)
            length = budget;

        // A single write can span header, payload, CRC and record boundaries.
        const int sent = link.writeBytes(wireBuffer + txOffset, length);
        if (sent < 0 || static_cast<uint32_t>(sent) > length)
            return false;
        if (sent == 0)
            return true; // temporary backpressure; preserve pending bytes

        const uint32_t accepted = static_cast<uint32_t>(sent);
        txOffset += accepted;
        budget -= accepted;
        transmittedWireBytes += accepted;

        if (!accountCompletedFrames())
            return false;
    }

    if (txOffset == wireLength)
    {
        if (accountedOffset != wireLength || retainedLength != 0)
            return false;
        wireLength = 0;
        txOffset = 0;
        accountedOffset = 0;
    }
    return true;
}

bool serviceHost(const HostLink &link, bool allowData)
{
    if (communicationFault)
        return false;
    if (link.connected == nullptr || link.writeBytes == nullptr)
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

    // Do not dequeue a new batch while an earlier batch remains unsent.
    if (wireLength == 0 && !prepareBatch())
    {
        communicationFault = true;
        return false;
    }

    // No queue lock is held during TCP transmission.
    if (!transmitBatch(link))
    {
        communicationFault = true;
        return false;
    }
    return true;
}
