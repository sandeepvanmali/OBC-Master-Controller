#ifndef OBC_CAPTURE_SYNC_H
#define OBC_CAPTURE_SYNC_H

#ifdef ARDUINO
#include <mbed.h>

inline rtos::Mutex &captureQueueMutex()
{
    static rtos::Mutex mutex;
    return mutex;
}
#endif

// Desktop simulation is single-threaded. On Arduino, protect the
// queue and its access gate with the same mutex.
class CaptureQueueGuard
{
public:
    CaptureQueueGuard()
    {
#ifdef ARDUINO
        captureQueueMutex().lock();
#endif
    }

    ~CaptureQueueGuard()
    {
#ifdef ARDUINO
        captureQueueMutex().unlock();
#endif
    }

    CaptureQueueGuard(const CaptureQueueGuard &) = delete;
    CaptureQueueGuard &operator=(const CaptureQueueGuard &) = delete;
};

// Read and write this flag only while holding CaptureQueueGuard.
inline bool &captureQueueBlocked()
{
    static bool blocked = false;
    return blocked;
}

#endif
