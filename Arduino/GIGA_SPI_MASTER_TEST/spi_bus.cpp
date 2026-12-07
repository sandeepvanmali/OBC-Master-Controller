
#include "spi_bus.h"
#include <string.h>
// ====================================
// 1. FPGA SPI CONFIGURATION
// ====================================

static const uint8_t slaveCSPins[NUM_SLAVES] =
{
    22, 23, 24, 25
};

static bool transactionActive = false;

static bool busInitialized = false;

// ====================================
// 2. DESELECT ALL FPGA SLAVES
// ====================================

void deselectAllSlaves()
{
    for (uint8_t s = 0;
         s < NUM_SLAVES; s++)
    {
        digitalWrite(
            slaveCSPins[s],
            HIGH
        );
    }
}

// ====================================
// 3. INITIALIZE FPGA SPI BUS
// ====================================

void initializeSPIBus()
{
    if (busInitialized)
        return;

    for (uint8_t s = 0;
         s < NUM_SLAVES; s++)
    {
        pinMode(
            slaveCSPins[s],
            OUTPUT
        );

        digitalWrite(
            slaveCSPins[s],
            HIGH
        );
    }

    // Second SPI interface
    SPI1.begin();

    transactionActive = false;
    busInitialized = true;
}

// ====================================
// 4. SELECT FPGA SLAVE
// ====================================

bool beginSlaveTransaction(
    uint8_t slaveID)
{
    if (!busInitialized ||
        slaveID >= NUM_SLAVES ||
        transactionActive)
    {
        return false;
    }

    deselectAllSlaves();

    SPI1.beginTransaction(
        SPISettings(
            SPI_CLOCK_HZ,
            MSBFIRST,
            SPI_MODE0
        )
    );

    digitalWrite(
        slaveCSPins[slaveID],
        LOW
    );

    transactionActive = true;

    return true;
}

// ====================================
// 5. SPI DATA TRANSFER
// ====================================

bool spiTransferBytes(
    const uint8_t *txData,
    uint8_t *rxData,
    uint32_t length)
{
    if (!transactionActive)
        return false;

    constexpr uint32_t BLOCK_SIZE = 1024;

    static uint8_t scratch[BLOCK_SIZE];

    uint32_t offset = 0;

    while (offset < length)
    {
        uint32_t count = length - offset;

        if (count > BLOCK_SIZE)
            count = BLOCK_SIZE;

        if (rxData != nullptr)
        {
            uint8_t *destination =
                rxData + offset;

            if (txData != nullptr)
            {
                memmove(
                    destination,
                    txData + offset,
                    count
                );
            }
            else
            {
                memset(destination, 0, count);
            }

            SPI1.transfer(
                destination,
                count
            );
        }
        else
        {
            if (txData != nullptr)
            {
                memcpy(
                    scratch,
                    txData + offset,
                    count
                );
            }
            else
            {
                memset(scratch, 0, count);
            }

            SPI1.transfer(
                scratch,
                count
            );
        }

        offset += count;
    }

    return true;
}

// ====================================
// 6. END SPI TRANSACTION
// ====================================

void endSlaveTransaction()
{
    if (!transactionActive)
        return;

    deselectAllSlaves();

    SPI1.endTransaction();

    transactionActive = false;
}

// ====================================
// 7. CHECK TRANSACTION STATE
// ====================================

bool isSPITransactionActive()
{
    return transactionActive;
}
