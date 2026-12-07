#ifndef OBC_CAPTURE_SCRATCH_H
#define OBC_CAPTURE_SCRATCH_H

#include "config.h"

// Simulation and hardware capture are mutually exclusive. Only the
// main task uses this buffer. The Ethernet worker retains its own buffer.
constexpr uint32_t CAPTURE_SCRATCH_CAPACITY = 65535UL;
extern uint8_t capturePayloadScratch[CAPTURE_SCRATCH_CAPACITY];

#endif
