#pragma once

#include <stdint.h>

enum class InstallPhase : uint8_t { Waiting, Restart, Space, Replace, Cancelling };

struct InstallTask {
    uint64_t user = 0, device = 0;
    InstallPhase phase = InstallPhase::Waiting;
    bool replace = false;

    bool belongs_to(uint64_t owner, uint64_t binding) const {
        return owner && binding && user == owner && device == binding;
    }
};
