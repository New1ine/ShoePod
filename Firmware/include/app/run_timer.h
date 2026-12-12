#pragma once

#include <stdint.h>

class RunTimer {
public:
    void start(uint32_t now, uint32_t duration) {
        startedAt = now;
        durationMs = duration;
    }

    void stop() {
        durationMs = 0;
    }

    bool active() const {
        return durationMs != 0;
    }

    uint32_t remaining(uint32_t now) const {
        const uint32_t elapsed = now - startedAt;
        return elapsed < durationMs ? durationMs - elapsed : 0;
    }

    uint32_t adjustLimit(uint32_t now, uint32_t maximum) const {
        const uint32_t elapsed = now - startedAt;
        return elapsed < durationMs && elapsed < maximum ? maximum - elapsed : 0;
    }

    bool adjust(uint32_t now, uint32_t remainingMs, uint32_t maximum) {
        if (remainingMs == 0 || remainingMs > adjustLimit(now, maximum)) {
            return false;
        }
        durationMs = (now - startedAt) + remainingMs;
        return true;
    }

private:
    uint32_t startedAt = 0;
    uint32_t durationMs = 0;
};
