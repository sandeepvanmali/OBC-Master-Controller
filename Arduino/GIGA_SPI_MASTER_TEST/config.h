
#ifndef OBC_CONFIG_H
#define OBC_CONFIG_H

#include <Arduino.h>

// ====================================
// 1. SYSTEM CONFIGURATION
// ====================================

constexpr uint8_t NUM_SLAVES = 4;
constexpr uint8_t CHANNELS_PER_SLAVE = 4;

constexpr uint16_t TOTAL_CHANNELS =
    NUM_SLAVES * CHANNELS_PER_SLAVE;


// ====================================
// 2. SLAVE BUFFER CONFIGURATION
// ====================================

constexpr uint32_t CHANNEL_BUFFER_SIZE =
    64UL * 1024UL;

constexpr uint32_t SLAVE_BUFFER_SIZE =
    CHANNEL_BUFFER_SIZE * CHANNELS_PER_SLAVE;

constexpr uint32_t TOTAL_BUFFER_SIZE =
    SLAVE_BUFFER_SIZE * NUM_SLAVES;


// ====================================
// 3. SCHEDULING CONFIGURATION
// ====================================

constexpr uint32_t MIN_FLUSH_THRESHOLD = 128;

constexpr uint8_t STALE_CYCLE_LIMIT = 3;

constexpr uint8_t MAX_OCCUPANCY_PERCENT = 50;

constexpr uint32_t MAX_SAFE_OCCUPANCY =
    CHANNEL_BUFFER_SIZE * MAX_OCCUPANCY_PERCENT / 100;


// ====================================
// 4. SPI CONFIGURATION
// ====================================

constexpr uint32_t SPI_CLOCK_HZ = 20000000UL;

constexpr uint8_t SPI_EFFICIENCY_PERCENT = 90;

constexpr uint32_t EFFECTIVE_SPI_BPS =
    SPI_CLOCK_HZ * SPI_EFFICIENCY_PERCENT / 100;


// ====================================
// 5. DATA RATE CONFIGURATION
// ====================================

constexpr uint32_t CHANNEL_DATA_RATE = 128000UL;

constexpr uint32_t TOTAL_DATA_RATE =
    CHANNEL_DATA_RATE * TOTAL_CHANNELS;


// ====================================
// 6. DEBUG CONFIGURATION
// ====================================

constexpr uint32_t DEBUG_BAUD_RATE = 115200;

#endif
