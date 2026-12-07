
#include "reliable_transaction.h"

#ifdef ARDUINO
#include "spi_bus.h"
#endif

// ====================================
// 1. VALIDATE COMMUNICATION INTERFACE
// ====================================

static bool validBus(const WriteBus &bus)
{
    return bus.begin != nullptr &&
           bus.end != nullptr &&
           bus.transfer != nullptr &&
           bus.wait != nullptr;
}

// ====================================
// 2. SEND RELIABLE PACKET
// ====================================

static bool sendPacket(
    const WriteBus &bus,
    uint8_t slaveID,
    uint8_t control,
    uint16_t length,
    uint32_t sequence,
    const uint8_t *payload,
    uint32_t payloadLength,
    uint32_t waitUs)
{
    uint8_t header[RELIABLE_HEADER_SIZE];
    uint8_t crc[CRC_SIZE];

    encodeReliableHeader(
        control,
        length,
        sequence,
        header
    );

    if (!buildPacketCRC(
        header,
        payload,
        payloadLength,
        crc))
    {
        return false;
    }

    if (!bus.begin(slaveID))
        return false;

    bool success = bus.transfer(
        header,
        nullptr,
        RELIABLE_HEADER_SIZE
    );

    if (success && payloadLength > 0)
    {
        success = bus.transfer(
            payload,
            nullptr,
            payloadLength
        );
    }

    if (success)
    {
        success = bus.transfer(
            crc,
            nullptr,
            CRC_SIZE
        );
    }

    bus.end();

    if (success)
        bus.wait(waitUs);

    return success;
}

// ====================================
// 3. RECEIVE AND VALIDATE PACKET
// ====================================

static bool receivePacket(
    const WriteBus &bus,
    uint8_t slaveID,
    uint8_t channelID,
    uint16_t expectedLength,
    uint32_t expectedSequence,
    uint8_t expectedFlags,
    uint8_t *payload,
    uint32_t payloadLength)
{
    uint8_t header[RELIABLE_HEADER_SIZE];
    uint8_t crc[CRC_SIZE];

    if (!bus.begin(slaveID))
        return false;

    bool success = bus.transfer(
        nullptr,
        header,
        RELIABLE_HEADER_SIZE
    );

    if (success)
    {
        ReliableHeader packet =
            decodeReliableHeader(header);

        ResponseHeader response =
            decodeResponseHeader(packet.control);

        success =
            response.slaveID == slaveID &&
            response.channelID == channelID &&
            response.ack == ACK_OK &&
            response.flags == expectedFlags &&
            packet.length == expectedLength &&
            packet.sequence == expectedSequence;
    }

    // Receive only the expected payload size
    if (success && payloadLength > 0)
    {
        success = bus.transfer(
            nullptr,
            payload,
            payloadLength
        );
    }

    if (success)
    {
        success = bus.transfer(
            nullptr,
            crc,
            CRC_SIZE
        );
    }

    // Always release chip select
    bus.end();

    if (!success)
        return false;

    return verifyPacketCRC(
        header,
        payload,
        payloadLength,
        crc
    );
}

// ====================================
// 4. RELIABLE WRITE
// ====================================

ReliableResult reliableWrite(
    const WriteBus &bus,
    uint8_t slaveID,
    uint8_t channelID,
    const uint8_t *payload,
    uint16_t length,
    uint32_t sequence,
    uint32_t waitUs)
{
    if (!validBus(bus) ||
        slaveID >= NUM_SLAVES ||
        channelID >= CHANNELS_PER_SLAVE ||
        payload == nullptr ||
        length == 0)
    {
        return ReliableResult::INVALID_ARGUMENT;
    }

    uint8_t control = encodeCommand(
        slaveID,
        channelID,
        CMD_WRITE_DATA,
        RELIABLE_FLAG
    );

    if (!sendPacket(
        bus,
        slaveID,
        control,
        length,
        sequence,
        payload,
        length,
        waitUs))
    {
        return ReliableResult::RETRY_REQUIRED;
    }

    if (!receivePacket(
        bus,
        slaveID,
        channelID,
        length,
        sequence,
        RELIABLE_FLAG,
        nullptr,
        0))
    {
        return ReliableResult::RETRY_REQUIRED;
    }

    return ReliableResult::COMPLETE;
}

// ====================================
// 5. RELIABLE READ AND COMMIT
// ====================================

ReliableResult reliableRead(
    const WriteBus &bus,
    ReliableReadState &state,
    uint8_t slaveID,
    uint8_t channelID,
    uint16_t length,
    uint32_t sequence,
    uint8_t *scratch,
    uint32_t scratchCapacity,
    uint32_t waitUs,
    uint32_t &receivedBytes)
{
    receivedBytes = 0;

    if (!validBus(bus) ||
        slaveID >= NUM_SLAVES ||
        channelID >= CHANNELS_PER_SLAVE ||
        length == 0 ||
        scratch == nullptr ||
        scratchCapacity < length)
    {
        return ReliableResult::INVALID_ARGUMENT;
    }

    // An unfinished READ must be resolved
    // before starting another transaction.
    if (state.active)
    {
        if (state.slaveID != slaveID ||
            state.channelID != channelID ||
            state.length != length ||
            state.sequence != sequence)
        {
            return ReliableResult::CONFLICT;
        }
    }
    else
    {
        if (masterBufferFree() <
            length + MASTER_RECORD_HEADER_SIZE)
        {
            return ReliableResult::NO_SPACE;
        }

        state.active = true;
        state.stored = false;

        state.slaveID = slaveID;
        state.channelID = channelID;
        state.length = length;
        state.sequence = sequence;
    }

    // =================================
    // PHASE A: READ AND STORE
    // =================================

    if (!state.stored)
    {
        if (masterBufferFree() <
            length + MASTER_RECORD_HEADER_SIZE)
        {
            return ReliableResult::NO_SPACE;
        }

        uint8_t control = encodeCommand(
            slaveID,
            channelID,
            CMD_READ_DATA,
            RELIABLE_FLAG
        );

        // READ request carries no payload
        if (!sendPacket(
            bus,
            slaveID,
            control,
            length,
            sequence,
            nullptr,
            0,
            waitUs))
        {
            return ReliableResult::RETRY_REQUIRED;
        }

        // Receive data and verify CRC
        if (!receivePacket(
            bus,
            slaveID,
            channelID,
            length,
            sequence,
            RELIABLE_FLAG,
            scratch,
            length))
        {
            return ReliableResult::RETRY_REQUIRED;
        }

        // Store only validated payload
        if (!enqueuePayload(
            slaveID,
            channelID,
            scratch,
            length))
        {
            return ReliableResult::NO_SPACE;
        }

        // Prevent duplicate master storage
        state.stored = true;
    }

    // =================================
    // PHASE B: COMMIT
    // =================================

    uint8_t commit = encodeCommand(
        slaveID,
        channelID,
        CMD_CONTROL,
        COMMIT_FLAGS
    );

    if (!sendPacket(
        bus,
        slaveID,
        commit,
        length,
        sequence,
        nullptr,
        0,
        waitUs))
    {
        return ReliableResult::RETRY_REQUIRED;
    }

    if (!receivePacket(
        bus,
        slaveID,
        channelID,
        length,
        sequence,
        COMMIT_FLAGS,
        nullptr,
        0))
    {
        return ReliableResult::RETRY_REQUIRED;
    }

    // Commit confirmed.
    // Clear unfinished transaction state.
    receivedBytes = length;

    state = ReliableReadState{};

    return ReliableResult::COMPLETE;
}

// ====================================
// 6. PHYSICAL ARDUINO SPI INTERFACE
// ====================================

#ifdef ARDUINO

static void reliableWait(uint32_t us)
{
    delayMicroseconds(us);
}

const WriteBus &physicalReliableBus()
{
    static const WriteBus bus =
    {
        beginSlaveTransaction,
        endSlaveTransaction,
        spiTransferBytes,
        reliableWait
    };

    return bus;
}

#endif

// ====================================
// 7. RELIABLE STATUS POLLING
// ====================================

bool reliableStatus(
    const WriteBus &bus,
    uint8_t slaveID,
    uint8_t channelID,
    uint32_t sequence,
    uint32_t waitUs,
    uint32_t &occupancy)
{
    occupancy = 0;

    if (!validBus(bus) ||
        slaveID >= NUM_SLAVES ||
        channelID >= CHANNELS_PER_SLAVE)
    {
        return false;
    }

    uint8_t command = encodeCommand(
        slaveID,
        channelID,
        CMD_GET_STATUS,
        RELIABLE_FLAG
    );

    // Send CRC-protected status request
    if (!sendPacket(
        bus,
        slaveID,
        command,
        0,
        sequence,
        nullptr,
        0,
        waitUs))
    {
        return false;
    }

    uint8_t header[RELIABLE_HEADER_SIZE];
    uint8_t crc[CRC_SIZE];

    if (!bus.begin(slaveID))
        return false;

    bool success = bus.transfer(
        nullptr,
        header,
        RELIABLE_HEADER_SIZE
    );

    if (success)
    {
        success = bus.transfer(
            nullptr,
            crc,
            CRC_SIZE
        );
    }

    bus.end();

    if (!success)
        return false;

    // Validate response CRC
    if (!verifyPacketCRC(
        header,
        nullptr,
        0,
        crc))
    {
        return false;
    }

    ReliableHeader packet =
        decodeReliableHeader(header);

    ResponseHeader response =
        decodeResponseHeader(packet.control);

    // Validate response identity
    if (response.slaveID != slaveID ||
        response.channelID != channelID ||
        response.ack != ACK_OK ||
        packet.sequence != sequence)
    {
        return false;
    }

    // Normal occupancy: 0 to 65535 bytes
    if (response.flags == RELIABLE_FLAG)
    {
        occupancy = packet.length;
    }

    // Extended representation of full 64 KiB
    else if (response.flags == 0x03 &&
             packet.length == 0)
    {
        occupancy = CHANNEL_BUFFER_SIZE;
    }

    else
    {
        return false;
    }

    return occupancy <= CHANNEL_BUFFER_SIZE;
}
