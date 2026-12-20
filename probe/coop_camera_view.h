#pragma once

#include <algorithm>

// Passed synchronously from the co-op plugin to the hosted game profile.
// Rows use world-space right, forward, up and position, respectively.
struct alignas(16) CoopCameraView {
    float pose[4][4];
    float fovDegrees;
    float velocity[3]{};
    // What the view rides along with, and where that was when the view was made. The host moves the view
    // by as much as it has really moved by the time a frame is drawn; velocity is the fallback.
    float anchorAt[3]{};
    unsigned long long anchor[2]{};
};

inline void extrapolate_coop_camera(CoopCameraView& view, float elapsedSeconds) {
    const float elapsed = std::clamp(elapsedSeconds, 0.0f, 0.05f);
    for (int axis = 0; axis < 3; ++axis)
        view.pose[3][axis] += view.velocity[axis] * elapsed;
}

// now: where the anchor is at this moment. False when that cannot be right, and nothing is changed.
inline bool follow_coop_anchor(CoopCameraView& view, const float now[3], float elapsedSeconds) {
    const float elapsed = std::clamp(elapsedSeconds, 0.0f, 0.1f);
    float moved[2]{};
    for (int axis = 0; axis < 2; ++axis) {
        moved[axis] = now[axis] - view.anchorAt[axis];
        const float off = moved[axis] - view.velocity[axis] * elapsed;
        if (!(off > -3.0f && off < 3.0f)) return false;
    }
    for (int axis = 0; axis < 2; ++axis) view.pose[3][axis] += moved[axis];
    return true;
}

// The invoker returns a zero-filled result when an engine call fails.
inline constexpr int kCoopViewApplied = 1;
