#pragma once

#include <algorithm>
#include <cmath>

namespace anim {

inline constexpr float maxFrameSeconds = 0.033f;

struct Spring {
    float value{}, target{}, velocity{};
    float stiffness{460.0f};
    float damping{33.0f};
    float eps{0.001f};

    void snap(float v) { value = target = v; velocity = 0.0f; }

    bool active() const {
        return std::abs(target - value) > eps || std::abs(velocity) > eps;
    }

    bool step(float dt) {
        if (value == target && velocity == 0.0f) return false;
        dt = std::clamp(dt, 0.0f, maxFrameSeconds);
        constexpr float maxSubstep = 0.008f;
        const int steps = std::max(1, static_cast<int>(std::ceil(dt / maxSubstep)));
        const float h = dt / static_cast<float>(steps);
        for (int i = 0; i < steps; ++i) {
            velocity += (stiffness * (target - value) - damping * velocity) * h;
            value += velocity * h;
        }
        if (!active()) snap(target);
        return true;
    }
};

struct Tween {
    float value{}, target{};

    void snap(float v) { value = target = v; }
    bool active() const { return value != target; }

    bool step(float dt, float speed = 16.0f, float eps = 0.01f) {
        if (!active()) return false;
        value = std::lerp(value, target, -std::expm1(-speed * dt));
        if (std::abs(value - target) <= eps) snap(target);
        return true;
    }
};

inline float easeOut(float t) {
    const float remaining = 1.0f - std::clamp(t, 0.0f, 1.0f);
    return 1.0f - remaining * remaining * remaining;
}

} // namespace anim
