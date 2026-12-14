#include "core/animator.h"
#include "core/cat_sprite.h"

#include <algorithm>

namespace cpu_cat {

void Animator::Update(float deltaSeconds, float targetLoad) {
    deltaSeconds = std::min(deltaSeconds, 0.1f);
    targetLoad = std::max(0.0f, std::min(1.0f, targetLoad));

    // Smoothly interpolate load so sudden CPU spikes don't make the cat jitter
    constexpr float kSmoothing = 0.15f;
    smoothedLoad_ += (targetLoad - smoothedLoad_) * kSmoothing;

    // Rest on frame 0 when usage is effectively zero (e.g. idle or fan off)
    if (smoothedLoad_ < 0.02f) {
        currentFrame_ = 0;
        accumulator_ = 0.0f;
        return;
    }

    // Map load [0.02, 1.0] to frames-per-second [6.0 fps trot, 24.0 fps sprint]
    constexpr float kMinFps = 6.0f;
    constexpr float kMaxFps = 24.0f;
    const float fps = kMinFps + smoothedLoad_ * (kMaxFps - kMinFps);

    accumulator_ += deltaSeconds;
    const float frameDuration = 1.0f / fps;
    if (accumulator_ >= frameDuration) {
        accumulator_ -= frameDuration;
        currentFrame_ = (currentFrame_ + 1) % kFrameCount;
    }
}

} // namespace cpu_cat
