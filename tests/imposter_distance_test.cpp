// Unit tests for ImposterDrawDistance ring planning (src/imposter_distance.h). Built and run by
// build.ps1. With the path of Driver.exe 1.04 it also reads the file (never writes it) and checks
// that all four hooked call sites match the expected targets and that UpdateCamera and
// SetRingDistance have no other direct call sites:
//   build\imposter_distance_test.exe "D:\Games\Driver San Francisco\Driver.exe"
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <vector>

#include "../src/imposter_distance.h"

namespace {

int g_failures = 0;

#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++g_failures; } } while (0)

bool Near(float a, float b)
{
    return std::fabs(a - b) <= 1e-4f;
}

std::uint32_t Read32(const std::vector<std::uint8_t>& data, std::size_t offset)
{
    std::uint32_t value = 0;
    if (offset + 4 <= data.size()) {
        std::memcpy(&value, data.data() + offset, sizeof(value));
    }
    return value;
}

std::uint16_t Read16(const std::vector<std::uint8_t>& data, std::size_t offset)
{
    std::uint16_t value = 0;
    if (offset + 2 <= data.size()) {
        std::memcpy(&value, data.data() + offset, sizeof(value));
    }
    return value;
}

void CheckConfigClamping()
{
    using namespace imposterdistance;
    const float kNan = std::numeric_limits<float>::quiet_NaN();
    const float kPosInf = std::numeric_limits<float>::infinity();
    const float kNegInf = -std::numeric_limits<float>::infinity();

    CHECK(!IsEnabled(-1.0f));
    CHECK(!IsEnabled(0.0f));
    CHECK(!IsEnabled(kNan));
    CHECK(!IsEnabled(kPosInf));
    CHECK(!IsEnabled(kNegInf));
    CHECK(IsEnabled(1.0f));
    CHECK(IsEnabled(2800.0f));

    CHECK(Near(ClampConfigDistance(-100.0f), -1.0f));
    CHECK(Near(ClampConfigDistance(-1.0f), -1.0f));
    CHECK(Near(ClampConfigDistance(0.0f), 0.0f));
    CHECK(Near(ClampConfigDistance(2800.0f), 2800.0f));
    CHECK(Near(ClampConfigDistance(7000.0f), 7000.0f));
    CHECK(Near(ClampConfigDistance(99999.0f), 7000.0f));
    CHECK(Near(ClampConfigDistance(kNan), kUnchanged));
    CHECK(Near(ClampConfigDistance(kPosInf), kUnchanged));
    CHECK(Near(ClampConfigDistance(kNegInf), kUnchanged));
}

void CheckUpdateCameraPlan()
{
    using namespace imposterdistance;

    // Disabled config: never reconfigure.
    {
        const RingConfigurePlan p = PlanUpdateCameraApply(700.0f, 20000.0f, -1.0f);
        CHECK(!p.apply);
        CHECK(Near(p.near_dist, kUnchanged));
        CHECK(Near(p.far_dist, kUnchanged));
    }
    {
        const RingConfigurePlan p = PlanUpdateCameraApply(700.0f, 20000.0f, 0.0f);
        CHECK(!p.apply);
    }

    // Fresh stock viewport (700..20000) -> raise inner to 2800, leave outer unchanged.
    {
        const RingConfigurePlan p = PlanUpdateCameraApply(700.0f, 20000.0f, 2800.0f);
        CHECK(p.apply);
        CHECK(Near(p.near_dist, 2800.0f));
        CHECK(Near(p.far_dist, kUnchanged));
    }

    // Steady state (2800..20000) -> no-op so ConfigureRing does not thrash SetRadialBounds.
    {
        const RingConfigurePlan p = PlanUpdateCameraApply(2800.0f, 20000.0f, 2800.0f);
        CHECK(!p.apply);
        CHECK(Near(p.near_dist, kUnchanged));
        CHECK(Near(p.far_dist, kUnchanged));
    }

    // Shrunk outer_radius below target + 500 -> push outer_radius to target + 500 too.
    {
        const RingConfigurePlan p = PlanUpdateCameraApply(700.0f, 2000.0f, 2800.0f);
        CHECK(p.apply);
        CHECK(Near(p.near_dist, 2800.0f));
        CHECK(Near(p.far_dist, 3300.0f));
    }

    // Inner matches, outer too close -> push outer_radius only.
    {
        const RingConfigurePlan p = PlanUpdateCameraApply(2800.0f, 3000.0f, 2800.0f);
        CHECK(p.apply);
        CHECK(Near(p.near_dist, kUnchanged));
        CHECK(Near(p.far_dist, 3300.0f));
    }

    // Max configured distance (7000) still fits inside stock 20000 outer_radius.
    {
        const RingConfigurePlan p = PlanUpdateCameraApply(700.0f, 20000.0f, 7000.0f);
        CHECK(p.apply);
        CHECK(Near(p.near_dist, 7000.0f));
        CHECK(Near(p.far_dist, kUnchanged));
    }

    // Non-finite runtime radii must be repaired rather than silently skipped.
    const float kNan = std::numeric_limits<float>::quiet_NaN();
    const float kPosInf = std::numeric_limits<float>::infinity();
    const float kNegInf = -std::numeric_limits<float>::infinity();
    for (float bad : {kNan, kPosInf, kNegInf}) {
        {
            const RingConfigurePlan p = PlanUpdateCameraApply(bad, 20000.0f, 2800.0f);
            CHECK(p.apply);
            CHECK(Near(p.near_dist, 2800.0f));
            CHECK(Near(p.far_dist, kUnchanged));
        }
        {
            const RingConfigurePlan p = PlanUpdateCameraApply(2800.0f, bad, 2800.0f);
            CHECK(p.apply);
            CHECK(Near(p.near_dist, kUnchanged));
            CHECK(Near(p.far_dist, 3300.0f));
        }
        {
            const RingConfigurePlan p = PlanUpdateCameraApply(bad, bad, 2800.0f);
            CHECK(p.apply);
            CHECK(Near(p.near_dist, 2800.0f));
            CHECK(Near(p.far_dist, 3300.0f));
        }
        {
            const RingConfigurePlan p = PlanUpdateCameraApply(700.0f, 20000.0f, bad);
            CHECK(!p.apply);
        }
    }
}

void CheckConfigureRingFilter()
{
    using namespace imposterdistance;

    // Non-zero ring index passes through untouched.
    {
        const RingConfigurePlan p = FilterConfigureRingCall(1, 700.0f, 20000.0f, 1500.0f, 5000.0f, 2800.0f);
        CHECK(!p.apply);
        CHECK(Near(p.near_dist, 1500.0f));
        CHECK(Near(p.far_dist, 5000.0f));
    }

    // Disabled target passes through untouched.
    {
        const RingConfigurePlan p = FilterConfigureRingCall(0, 700.0f, 20000.0f, 700.0f, -1.0f, -1.0f);
        CHECK(!p.apply);
        CHECK(Near(p.near_dist, 700.0f));
        CHECK(Near(p.far_dist, -1.0f));
    }

    // Camera_SetViewport on fresh stock viewport: overrides 700 -> 2800.
    {
        const RingConfigurePlan p = FilterConfigureRingCall(0, 700.0f, 20000.0f, 700.0f, -1.0f, 2800.0f);
        CHECK(p.apply);
        CHECK(Near(p.near_dist, 2800.0f));
        CHECK(Near(p.far_dist, -1.0f));
    }

    // Cutscene / Camera_SetViewport when viewport is already at target: suppresses 700 and avoids
    // passing near_dist > 0 so ConfigureRing skips redundant SetRadialBounds.
    {
        const RingConfigurePlan p = FilterConfigureRingCall(0, 2800.0f, 20000.0f, 700.0f, -1.0f, 2800.0f);
        CHECK(!p.apply);
        CHECK(Near(p.near_dist, kUnchanged));
        CHECK(Near(p.far_dist, -1.0f));
    }

    // FOV-only UpdateCamera reconfigure when viewport already at target: no radius change.
    {
        const RingConfigurePlan p = FilterConfigureRingCall(0, 2800.0f, 20000.0f, -1.0f, -1.0f, 2800.0f);
        CHECK(!p.apply);
        CHECK(Near(p.near_dist, kUnchanged));
        CHECK(Near(p.far_dist, -1.0f));
    }

    // FOV-only UpdateCamera reconfigure after viewport re-init: applies target in the same pass.
    {
        const RingConfigurePlan p = FilterConfigureRingCall(0, 700.0f, 20000.0f, -1.0f, -1.0f, 2800.0f);
        CHECK(p.apply);
        CHECK(Near(p.near_dist, 2800.0f));
        CHECK(Near(p.far_dist, -1.0f));
    }

    // Caller tries to shrink far_dist below target + 500 -> clamped up to target + 500.
    {
        const RingConfigurePlan p = FilterConfigureRingCall(0, 2800.0f, 20000.0f, -1.0f, 3000.0f, 2800.0f);
        CHECK(p.apply);
        CHECK(Near(p.near_dist, kUnchanged));
        CHECK(Near(p.far_dist, 3300.0f));
    }

    // Caller passes valid larger far_dist -> preserved.
    {
        const RingConfigurePlan p = FilterConfigureRingCall(0, 2800.0f, 20000.0f, -1.0f, 25000.0f, 2800.0f);
        CHECK(!p.apply);
        CHECK(Near(p.near_dist, kUnchanged));
        CHECK(Near(p.far_dist, 25000.0f));
    }

    // Non-finite runtime or caller radii are repaired or dropped safely.
    const float kNan = std::numeric_limits<float>::quiet_NaN();
    const float kPosInf = std::numeric_limits<float>::infinity();
    const float kNegInf = -std::numeric_limits<float>::infinity();
    for (float bad : {kNan, kPosInf, kNegInf}) {
        // Non-finite current_inner -> force target_inner.
        {
            const RingConfigurePlan p = FilterConfigureRingCall(0, bad, 20000.0f, -1.0f, -1.0f, 2800.0f);
            CHECK(p.apply);
            CHECK(Near(p.near_dist, 2800.0f));
            CHECK(Near(p.far_dist, -1.0f));
        }
        // Non-finite current_outer with unchanged caller_far -> clamp up to target + 500.
        {
            const RingConfigurePlan p = FilterConfigureRingCall(0, 2800.0f, bad, -1.0f, -1.0f, 2800.0f);
            CHECK(p.apply);
            CHECK(Near(p.near_dist, kUnchanged));
            CHECK(Near(p.far_dist, 3300.0f));
        }
        // Valid current_outer with non-finite caller_far -> drop caller_far to unchanged (-1).
        {
            const RingConfigurePlan p = FilterConfigureRingCall(0, 2800.0f, 20000.0f, -1.0f, bad, 2800.0f);
            CHECK(!p.apply);
            CHECK(Near(p.near_dist, kUnchanged));
            CHECK(Near(p.far_dist, kUnchanged));
        }
        // Non-finite current_outer AND non-finite caller_far -> repair to target + 500.
        {
            const RingConfigurePlan p = FilterConfigureRingCall(0, 2800.0f, bad, -1.0f, bad, 2800.0f);
            CHECK(p.apply);
            CHECK(Near(p.near_dist, kUnchanged));
            CHECK(Near(p.far_dist, 3300.0f));
        }
        // Non-finite current_outer with valid caller_far -> allow caller's valid far_dist.
        {
            const RingConfigurePlan p = FilterConfigureRingCall(0, 2800.0f, bad, -1.0f, 20000.0f, 2800.0f);
            CHECK(!p.apply);
            CHECK(Near(p.near_dist, kUnchanged));
            CHECK(Near(p.far_dist, 20000.0f));
        }
        // Non-finite target_inner -> treated as disabled, passes through untouched.
        {
            const RingConfigurePlan p = FilterConfigureRingCall(0, 700.0f, 20000.0f, 700.0f, -1.0f, bad);
            CHECK(!p.apply);
            CHECK(Near(p.near_dist, 700.0f));
            CHECK(Near(p.far_dist, -1.0f));
        }
    }
}

bool LoadImage(
    const char* path,
    std::vector<std::uint8_t>* image,
    std::uint32_t* image_base,
    std::uint32_t* text_rva,
    std::uint32_t* text_size
)
{
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        std::printf("FAIL cannot open %s\n", path);
        return false;
    }
    const std::vector<std::uint8_t> raw((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    const std::uint32_t pe = Read32(raw, 0x3C);
    if (Read32(raw, pe) != 0x00004550u || Read16(raw, pe + 4) != 0x014C) {
        std::printf("FAIL %s is not a 32-bit PE file\n", path);
        return false;
    }
    const std::uint16_t sections = Read16(raw, pe + 6);
    const std::uint16_t optional_size = Read16(raw, pe + 20);
    const std::size_t optional = pe + 24;
    *image_base = Read32(raw, optional + 28);
    const std::uint32_t image_size = Read32(raw, optional + 56);
    image->assign(image_size, 0);
    *text_rva = 0;
    *text_size = 0;
    const std::size_t table = optional + optional_size;
    for (std::uint16_t i = 0; i < sections; ++i) {
        const std::size_t header = table + i * 40u;
        const std::uint32_t virtual_address = Read32(raw, header + 12);
        const std::uint32_t raw_size = Read32(raw, header + 16);
        const std::uint32_t raw_offset = Read32(raw, header + 20);
        if (raw_offset + raw_size > raw.size() || virtual_address + raw_size > image->size()) {
            std::printf("FAIL section %u lies outside the file or image\n", i);
            return false;
        }
        std::memcpy(image->data() + virtual_address, raw.data() + raw_offset, raw_size);
        if (std::memcmp(raw.data() + header, ".text\0\0\0", 8) == 0) {
            *text_rva = virtual_address;
            *text_size = raw_size;
        }
    }
    return true;
}

void CheckGame(const char* path)
{
    using namespace imposterdistance;
    std::vector<std::uint8_t> image;
    std::uint32_t image_base = 0;
    std::uint32_t text_rva = 0;
    std::uint32_t text_size = 0;
    if (!LoadImage(path, &image, &image_base, &text_rva, &text_size)) {
        ++g_failures;
        return;
    }
    CHECK(image_base == kImageBase);
    CHECK(text_rva != 0 && text_size != 0);

    auto check_call = [&](std::uint32_t call_rva, std::uint32_t target_rva) {
        CHECK(call_rva + 8 <= image.size());
        CHECK(image[call_rva] == 0xE8);
        const auto rel = static_cast<std::int32_t>(Read32(image, call_rva + 1));
        CHECK(static_cast<std::uint32_t>(call_rva + 5 + rel) == target_rva);
    };

    check_call(kRenderFrameGetViewportCallRva, kGetViewportRva);
    check_call(kUpdateCameraCallRva, kUpdateCameraRva);
    check_call(kConfigureRingCallRva, kConfigureRingRva);
    check_call(kLuaSetDistanceCallRva, kSetRingDistanceRva);

    // Verify kUpdateCameraCallRva is the sole direct call/jmp to ImposterViewport_UpdateCamera,
    // and kLuaSetDistanceCallRva is the sole direct call/jmp to ImposterViewport_SetRingDistance.
    int update_camera_callers = 0;
    int set_ring_distance_callers = 0;
    for (std::uint32_t rva = text_rva; rva + 5 <= text_rva + text_size; ++rva) {
        if (image[rva] == 0xE8 || image[rva] == 0xE9) {
            const auto rel = static_cast<std::int32_t>(Read32(image, rva + 1));
            const std::uint32_t target = static_cast<std::uint32_t>(rva + 5 + rel);
            if (target == kUpdateCameraRva) {
                ++update_camera_callers;
                CHECK(rva == kUpdateCameraCallRva);
            }
            if (target == kSetRingDistanceRva) {
                ++set_ring_distance_callers;
                CHECK(rva == kLuaSetDistanceCallRva);
            }
        }
    }
    CHECK(update_camera_callers == 1);
    CHECK(set_ring_distance_callers == 1);
    std::printf(
        "Driver.exe: verified GetViewport (0x%08X), UpdateCamera (0x%08X), ConfigureRing (0x%08X), and LuaSetDistance (0x%08X)\n",
        kImageBase + kRenderFrameGetViewportCallRva,
        kImageBase + kUpdateCameraCallRva,
        kImageBase + kConfigureRingCallRva,
        kImageBase + kLuaSetDistanceCallRva
    );
}

} // namespace

int main(int argc, char** argv)
{
    CheckConfigClamping();
    CheckUpdateCameraPlan();
    CheckConfigureRingFilter();
    for (int i = 1; i < argc; ++i) {
        CheckGame(argv[i]);
    }
    if (g_failures != 0) {
        std::printf("imposter_distance_test: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("imposter_distance_test: ok\n");
    return 0;
}
