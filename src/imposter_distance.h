#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace imposterdistance {

// Driver.exe PC 1.04 (ImageBase 0x00400000) cylindrical imposter system (Engine+0x18,
// dsf_ImposterManager = 2 x dsf_ImposterViewport, stride 0x43F0).
//
// Stock g_PlayerRenderViewPresets (0x0123FA80, initialized by 0x00D68370):
//   ring[0].inner_radius = 700.0f m   (where 3D world geometry transitions to billboard imposters)
//   ring[0].outer_radius = 20000.0f m (card capture far bound; viewport->outer_far_dist +0x43E0)
//   ring_count           = 1
//   current_fov_rad      = 1.8326f rad
//
// ImposterViewport_SetInnerRadius (0x006B2970) and SetOuterRadius (0x006B2A60) enforce a
// minimum ring depth of 500.0f m (0x00E1826C): if outer - inner < 500.0f, outer is pushed to
// inner + 500.0f and viewport->outer_far_dist (+0x43E0) is updated.
//
// Why we hook the render-thread call sites and call ImposterViewport_ConfigureRing (0x006B2F70)
// directly rather than calling 0x006B3560(vp, -1.0f, dist) from InitThread:
//   1. 0x006B3560 unconditionally stores arg1 (fov_rad) to viewport->current_fov_rad (+0x43A8),
//      so passing -1.0f clobbers the cached FOV and forces a redundant full ring reconfigure on
//      the next ImposterViewport_UpdateCamera (0x006B35E0).
//   2. Calling ring reconfiguration from InitThread races with ImposterViewport_UpdateCamera /
//      ImposterViewport_UpdateRings on the render thread.
//   3. Inside ImposterViewport_ConfigureRing (0x006B2F70), any near_dist > 0 sets the dirty flag
//      before calling 0x006B2970, unconditionally rebuilding all 180 sector offsets and clearing
//      the visible slice list (0x006B4240) even if inner_radius already matched. Skipping the
//      call (or passing -1.0f) when ring 0 already matches avoids per-frame ring thrashing.
constexpr std::uint32_t kImageBase = 0x00400000u;

constexpr std::uint32_t kUpdateCameraRva = 0x002B35E0u;      // ImposterViewport_UpdateCamera (0x006B35E0)
constexpr std::uint32_t kUpdateCameraCallRva = 0x0009C033u;  // sole call site in PlayerViewportRenderer (0x0049C033)
constexpr std::uint32_t kConfigureRingRva = 0x002B2F70u;     // ImposterViewport_ConfigureRing (0x006B2F70)
constexpr std::uint32_t kConfigureRingCallRva = 0x002B3582u; // ring 0 ConfigureRing call inside 0x006B3560 (0x006B3582)

// dsf_ImposterViewport field offsets (verified against Driver.exe 1.04).
constexpr std::uint32_t kRing0InnerRadiusOffset = 0x42CCu;   // ring[0] (+0x1FD0) + inner_radius (+0x22FC)
constexpr std::uint32_t kRing0OuterRadiusOffset = 0x42D0u;   // ring[0] (+0x1FD0) + outer_radius (+0x2300)
constexpr std::uint32_t kCurrentFovRadOffset = 0x43A8u;      // float current_fov_rad
constexpr std::uint32_t kViewportIndexOffset = 0x43B4u;      // int32_t viewport_idx (0 or 1)
constexpr std::uint32_t kIsInitializedOffset = 0x43B9u;      // bool8_t is_initialized
constexpr std::uint32_t kRingCountOffset = 0x43C4u;          // int32_t ring_count (stock: 1)

constexpr float kStockInnerRadius = 700.0f;
constexpr float kStockOuterRadius = 20000.0f;
constexpr float kMinRingDepth = 500.0f;
constexpr float kMaxDrawDistance = 7000.0f;
constexpr float kUnchanged = -1.0f;
constexpr float kDistanceEpsilon = 1e-3f;

struct RingConfigurePlan
{
    bool apply;
    float near_dist;
    float far_dist;
};

inline bool IsEnabled(float target_distance)
{
    return target_distance > 0.0f;
}

inline float ClampConfigDistance(float raw_distance)
{
    return std::max(-1.0f, std::min(raw_distance, kMaxDrawDistance));
}

// Plans a direct ImposterViewport_ConfigureRing(vp, 0, -1.0f, near_dist, far_dist) call from
// ImposterViewport_UpdateCamera when ring 0's bounds do not match the configured target (e.g.
// after viewport init or graphics reset). Returns apply=false when ring 0 already matches.
inline RingConfigurePlan PlanUpdateCameraApply(float current_inner, float current_outer, float target_inner)
{
    if (!IsEnabled(target_inner)) {
        return {false, kUnchanged, kUnchanged};
    }

    const bool need_near = std::fabs(current_inner - target_inner) > kDistanceEpsilon;
    const float min_outer = target_inner + kMinRingDepth;
    const bool need_far = current_outer < min_outer - kDistanceEpsilon;
    if (!need_near && !need_far) {
        return {false, kUnchanged, kUnchanged};
    }

    return {
        true,
        need_near ? target_inner : kUnchanged,
        need_far ? min_outer : kUnchanged,
    };
}

// Filters ring 0's near/far arguments when 0x006B3560 calls ImposterViewport_ConfigureRing
// (from Camera_SetViewport, CutsceneWorldTrack_*, or ImposterViewport_UpdateCamera FOV changes).
// Keeps ring 0 pinned to target_inner while suppressing redundant near_dist writes (which would
// otherwise make ConfigureRing rebuild SetRadialBounds every call) and preserving outer_radius
// >= target_inner + kMinRingDepth.
inline RingConfigurePlan FilterConfigureRingCall(
    int ring_idx,
    float current_inner,
    float current_outer,
    float caller_near,
    float caller_far,
    float target_inner
)
{
    if (ring_idx != 0 || !IsEnabled(target_inner)) {
        return {false, caller_near, caller_far};
    }

    const bool inner_matches = std::fabs(current_inner - target_inner) <= kDistanceEpsilon;
    const float out_near = inner_matches ? kUnchanged : target_inner;

    const float min_outer = target_inner + kMinRingDepth;
    const float effective_outer = caller_far > 0.0f ? caller_far : current_outer;
    const bool need_far_clamp = effective_outer < min_outer - kDistanceEpsilon;
    const float out_far = need_far_clamp ? min_outer : caller_far;

    const bool modifies_radii = (out_near > 0.0f) || need_far_clamp;
    return {modifies_radii, out_near, out_far};
}

} // namespace imposterdistance
