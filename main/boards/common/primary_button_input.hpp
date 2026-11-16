#pragma once
#include <cstdint>

struct PrimaryButtonInput {
    struct Edge {
        bool down;
        int64_t at_us;
    };
    static constexpr unsigned capacity = 8;
    Edge edges[capacity]{};
    unsigned count = 0;
    bool down = false;
    bool overflow = false;
};

class PrimaryButtonSampler {
public:
    void Sample(bool raw, int64_t now) {
        if (raw != raw_) {
            raw_ = raw;
            changed_at_ = now;
        }
        if (raw == input_.down || now - changed_at_ < 10000)
            return;
        input_.down = raw;
        if (input_.count == PrimaryButtonInput::capacity) {
            input_.count = 0;
            input_.overflow = true;
        }
        if (!input_.overflow)
            input_.edges[input_.count++] = {raw, now};
    }
    PrimaryButtonInput Take() {
        const auto input = input_;
        input_.count = 0;
        input_.overflow = false;
        return input;
    }

private:
    bool raw_ = false;
    int64_t changed_at_ = 0;
    PrimaryButtonInput input_;
};
