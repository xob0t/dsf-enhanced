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
// Why we hook four 5-byte call sites and call ImposterViewport_ConfigureRing (0x006B2F70)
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
//   4. ShiftMap_RenderFrame reads viewport->ring[0].inner_radius at 0x0049BDBF (to clamp the
//      world render far clip / enable imposters) BEFORE calling ImposterViewport_UpdateCamera
//      at 0x0049C033. Hooking the ImposterManager_GetViewport call at 0x0049BD77 (every path to
//      0x0049BDBF passes through it) applies the override before 0x0049BDBF with zero 1-frame
//      discrepancy after viewport re-init, while retaining 0x0049C033 covers the 0x0049BB43 ->
//      0x0049BFCE branch that skips 0x0049BD77.
//   5. Lua Imposters.SetDistance (0x006418F1 -> 0x006B2C40, sole caller) bypasses 0x006B3560 /
//      ConfigureRing and calls ImposterRing_SetRadialBounds (0x006B4240) directly. Hooking
//      0x006418F1 keeps ring 0 pinned to ImposterDrawDistance and preserves the 500 m minimum
//      ring depth.
constexpr std::uint32_t kImageBase = 0x00400000u;

constexpr std::uint32_t kGetViewportRva = 0x002B24F0u;                 // ImposterManager_GetViewport (0x006B24F0)
constexpr std::uint32_t kRenderFrameGetViewportCallRva = 0x0009BD77u;  // ShiftMap_RenderFrame pre-0x0049BDBF call (0x0049BD77)
constexpr std::uint32_t kUpdateCameraRva = 0x002B35E0u;                // ImposterViewport_UpdateCamera (0x006B35E0)
constexpr std::uint32_t kUpdateCameraCallRva = 0x0009C033u;            // sole call site in ShiftMap_RenderFrame (0x0049C033)
constexpr std::uint32_t kConfigureRingRva = 0x002B2F70u;               // ImposterViewport_ConfigureRing (0x006B2F70)
constexpr std::uint32_t kConfigureRingCallRva = 0x002B3582u;           // ring 0 ConfigureRing call inside 0x006B3560 (0x006B3582)
constexpr std::uint32_t kSetRingDistanceRva = 0x002B2C40u;             // ImposterViewport_SetRingDistance (0x006B2C40)
constexpr std::uint32_t kLuaSetDistanceCallRva = 0x002418F1u;          // sole call site in LuaWrap_Imposters_SetDistance (0x006418F1)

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
    return std::isfinite(target_distance) && target_distance > 0.0f;
}

inline float ClampConfigDistance(float raw_distance)
{
    if (!std::isfinite(raw_distance)) {
        return kUnchanged;
    }
    return std::max(kUnchanged, std::min(raw_distance, kMaxDrawDistance));
}

// Plans a direct ImposterViewport_ConfigureRing(vp, 0, -1.0f, near_dist, far_dist) call when
// ring 0's bounds do not match the configured target (e.g. after viewport init, graphics reset,
// or non-finite runtime state). Returns apply=false when ring 0 already matches.
inline RingConfigurePlan PlanUpdateCameraApply(float current_inner, float current_outer, float target_inner)
{
    if (!IsEnabled(target_inner)) {
        return {false, kUnchanged, kUnchanged};
    }

    const bool need_near =
        !std::isfinite(current_inner) ||
        std::fabs(current_inner - target_inner) > kDistanceEpsilon;
    const float min_outer = target_inner + kMinRingDepth;
    const bool need_far =
        !std::isfinite(current_outer) ||
        current_outer < min_outer - kDistanceEpsilon;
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
// otherwise make ConfigureRing rebuild SetRadialBounds every call), preserving outer_radius
// >= target_inner + kMinRingDepth, and repairing/dropping non-finite runtime or caller radii.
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

    const bool inner_matches =
        std::isfinite(current_inner) &&
        std::fabs(current_inner - target_inner) <= kDistanceEpsilon;
    const float out_near = inner_matches ? kUnchanged : target_inner;

    const float min_outer = target_inner + kMinRingDepth;
    const bool caller_sets_far = std::isfinite(caller_far) && caller_far > 0.0f;
    const bool caller_far_non_finite = !std::isfinite(caller_far);
    const float effective_outer = caller_sets_far ? caller_far : current_outer;
    const bool need_far_clamp =
        !std::isfinite(effective_outer) ||
        effective_outer < min_outer - kDistanceEpsilon;

    float out_far = caller_far;
    if (need_far_clamp) {
        out_far = min_outer;
    } else if (caller_far_non_finite) {
        out_far = kUnchanged;
    }

    const bool modifies_radii = (out_near > 0.0f) || need_far_clamp;
    return {modifies_radii, out_near, out_far};
}

} // namespace imposterdistance
