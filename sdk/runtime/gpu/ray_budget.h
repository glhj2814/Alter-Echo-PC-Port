#pragma once
// Fewer rays while the graphics card cannot keep the frame rate otherwise. Ultra picks a rate that the usual picture
// leaves room at, but a wall close to the camera costs half as much again.
#include <algorithm>
#include <cstdint>

namespace gpu {

class RayBudget {
public:
    // how far the High settings are lowered: 0 not, 1 half the rays, 2 as many as Low has, 3 those
    // on a coarser grid. used: the card's time for a
    // frame, budget: the time between two; 0 when nothing is to be kept to
    int Add(float used, float budget) {
        if (used <= 0 || budget <= 0) {
            *this = {};
            return 0;
        }
        const float part = std::min(used / budget, 2.0f);  // another program's work now and then counts for little
        load_ += (part - load_) * (load_ == 0 ? 1.0f : kFollow);
        since_++;
        if (since_ < kSettle) return level_;
        if (load_ > kFull && level_ < kLeast) {
            // too early back up: longer until the next try
            if (!lowering_ && since_ < kRegret) patience_ = std::min(patience_ * 2, kLongest);
            Go(level_ + 1, true);
        } else if (load_ < kRoom && level_ > 0) {
            if (++roomy_ >= patience_) Go(level_ - 1, false);
        } else {
            roomy_ = 0;
        }
        if (level_ == 0 && since_ > kRegret) patience_ = kPatience;
        return level_;
    }

private:
    static constexpr int kLeast = 3;
    static constexpr float kFollow = 0.12f;  // some 8 frames
    static constexpr float kFull = 0.88f, kRoom = 0.68f;
    static constexpr uint32_t kSettle = 30, kPatience = 60, kLongest = 1920, kRegret = 360;  // frames
    void Go(int level, bool lowering) {
        level_ = level;
        lowering_ = lowering;
        since_ = roomy_ = 0;
    }
    float load_ = 0;
    int level_ = 0;
    bool lowering_ = true;
    uint32_t since_ = 0, roomy_ = 0, patience_ = kPatience;
};

}  // namespace gpu
