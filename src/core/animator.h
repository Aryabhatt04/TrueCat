#pragma once

namespace cpu_cat {

class Animator {
public:
    // Updates the animation state given elapsed seconds and normalized load [0.0, 1.0].
    void Update(float deltaSeconds, float targetLoad);

    // Returns the current sprite frame index [0, kFrameCount - 1].
    int CurrentFrame() const { return currentFrame_; }

private:
    float smoothedLoad_ = 0.0f;
    float accumulator_ = 0.0f;
    int currentFrame_ = 0;
};

} // namespace cpu_cat
