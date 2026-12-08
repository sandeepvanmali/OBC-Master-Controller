
#include "spi_transaction.h"
#include "spi_bus.h"
#include "protocol.h"

// ====================================
// 1. COMMON TRANSACTION STATE MACHINE
// ====================================

static bool runSPITransaction(
    uint8_t slaveID,
    uint8_t channelID,
    bool readPayload,
    uint32_t requestedBytes,
    uint8_t *payload,
    uint32_t payloadCapacity,
    uint32_t responseWaitUs,
    uint32_t &result,
    uint8_t *responseHeader)
{
    result = 0;

    // Initialize response header output
    if (responseHeader != nullptr)
    {
        *responseHeader = 0;
    }

    // Validate addresses
    if (slaveID >= NUM_SLAVES ||
        channelID >= CHANNELS_PER_SLAVE)
    {
        return false;
    }

    // Request and response buffers
    uint8_t request[DATA_REQUEST_SIZE] = {0};

    uint8_t response[STATUS_RESPONSE_SIZE] = {0};

    uint32_t requestLength = 0;

    // Prepare the correct request
    if (readPayload)
    {
        if (payload == nullptr ||
            requestedBytes == 0 ||
            requestedBytes > payloadCapacity)
        {
            return false;
        }

        if (!buildDataRequest(
            slaveID,
            channelID,
            requestedBytes,
            request))
        {
            return false;
        }

        requestLength = DATA_REQUEST_SIZE;
    }
    else
    {
        request[0] = encodeCommand(
            slaveID,
            channelID,
            CMD_GET_STATUS,
            0
        );

        requestLength = STATUS_REQUEST_SIZE;
    }

    StatusResponse decoded = {};

    SPITransactionState state =
        SPITransactionState::SEND_REQUEST;

    bool ownsTransaction = false;

    while (true)
    {
        switch (state)
        {
            // ============================
            // STATE 1: SEND REQUEST
            // ============================

            case SPITransactionState::SEND_REQUEST:

                if (!beginSlaveTransaction(slaveID))
                {
                    state = SPITransactionState::ERROR;
                    break;
                }

                ownsTransaction = true;

                if (!spiTransferBytes(
                    request,
                    nullptr,
                    requestLength))
                {
                    state = SPITransactionState::ERROR;
                    break;
                }

                endSlaveTransaction();

                ownsTransaction = false;

                state =
                    SPITransactionState::WAIT_RESPONSE;

                break;


            // ============================
            // STATE 2: WAIT FOR FPGA
            // ============================

            case SPITransactionState::WAIT_RESPONSE:

                // Temporary response preparation delay
                if (responseWaitUs > 0)
                {
                    delayMicroseconds(responseWaitUs);
                }

                state =
                    SPITransactionState::READ_HEADER;

                break;


            // ============================
            // STATE 3: RECEIVE HEADER
            // ============================

            case SPITransactionState::READ_HEADER:

                if (!beginSlaveTransaction(slaveID))
                {
                    state = SPITransactionState::ERROR;
                    break;
                }

                ownsTransaction = true;

                if (!spiTransferBytes(
                    nullptr,
                    response,
                    STATUS_RESPONSE_SIZE))
                {
                    state = SPITransactionState::ERROR;
                    break;
                }

                state =
                    SPITransactionState::VALIDATE_HEADER;

                break;


            // ============================
            // STATE 4: VALIDATE RESPONSE
            // ============================

            case SPITransactionState::VALIDATE_HEADER:

                decoded =
                    decodeStatusResponse(response);

                if (decoded.header.ack != ACK_OK ||
                    decoded.header.slaveID != slaveID ||
                    decoded.header.channelID != channelID ||
                    decoded.occupancy > CHANNEL_BUFFER_SIZE)
                {
                    state = SPITransactionState::ERROR;
                    break;
                }

                if (readPayload)
                {
                    // Verify returned payload length
                    if (decoded.occupancy != requestedBytes)
                    {
                        state =
                            SPITransactionState::ERROR;
                        break;
                    }

                    state =
                        SPITransactionState::READ_PAYLOAD;
                }
                else
                {
                    result = decoded.occupancy;

                    state =
                        SPITransactionState::COMPLETE;
                }

                break;


            // ============================
            // STATE 5: RECEIVE PAYLOAD
            // ============================

            case SPITransactionState::READ_PAYLOAD:

                if (!spiTransferBytes(
                    nullptr,
                    payload,
                    requestedBytes))
                {
                    state = SPITransactionState::ERROR;
                    break;
                }

                result = requestedBytes;

                state =
                    SPITransactionState::COMPLETE;

                break;


            // ============================
            // STATE 6: COMPLETE
            // ============================

            case SPITransactionState::COMPLETE:

                if (ownsTransaction)
                {
                    endSlaveTransaction();
                }

                // Preserve the original FPGA
                // packed response header.
                if (readPayload &&
                    responseHeader != nullptr)
                {
                    *responseHeader = response[0];
                }

                return true;


            // ============================
            // STATE 7: ERROR
            // ============================

            case SPITransactionState::ERROR:

            default:

                if (ownsTransaction)
                {
                    endSlaveTransaction();
                }

                result = 0;

                return false;
        }
    }
}


// ====================================
// 2. STATUS REQUEST FUNCTION
// ====================================

bool spiReadStatus(
    uint8_t slaveID,
    uint8_t channelID,
    uint32_t responseWaitUs,
    uint32_t &occupancy)
{
    return runSPITransaction(
        slaveID,
        channelID,
        false,
        0,
        nullptr,
        0,
        responseWaitUs,
        occupancy,
        nullptr
    );
}


// ====================================
// 3. DATA REQUEST FUNCTION
// ====================================

bool spiReadPayload(
    uint8_t slaveID,
    uint8_t channelID,
    uint32_t requestedBytes,
    uint8_t *payload,
    uint32_t payloadCapacity,
    uint32_t responseWaitUs,
    uint32_t &receivedBytes,
    uint8_t *responseHeader)
{
    return runSPITransaction(
        slaveID,
        channelID,
        true,
        requestedBytes,
        payload,
        payloadCapacity,
        responseWaitUs,
        receivedBytes,
        responseHeader
    );
}
