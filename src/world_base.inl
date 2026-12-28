// [Quality] HideFarBakeWhereLoaded and [Debug] WorldBaseKey: switches the city's global "base"
// LOD (GEGR, the region worldlod rebuilds) between stock terrain while driving and worldlod's
// high-detail bake in upper Shift (user levels 3/4, internal Zap levels 4/5).
//
// Why: worldlod's map is built for upper Shift (z_near ~ 108 m, 1 depth step ~ 1.2 mm at 1.5 km).
// While driving at street level, the engine still draws GEGR terrain parts for both loaded cells
// (where worldlod's copy overlaps GEIR's geometry at 0 mm on vertical walls) and unloaded far
// cells (800-3,000 m away, where z_near = 0.15 m makes 1 depth step 40-160 cm, so baked building
// detail z-fights with building shells and itself). worldlod keeps each replaced cell's unmodified
// stock low-poly terrain under WLS UIDs (high dword 0x2D574C53) alongside the WLD bake (high dword
// 0x2D574C44). At street level (Zap level < 4):
//  - In loaded+drawn cells (where GEIR already renders detailed roads and ground), we skip BOTH
//    WLD and WLS, leaving only untouched stock sea/trees. (Because worldlod expands part.box up
//    to +322 m Y to wrap baked skyscrapers, drawing WLS in loaded cells causes low-poly terrain
//    to poke through detailed hills/roads.)
//  - In unloaded/non-drawn far cells, we skip WLD and draw WLS + stock sea/trees.
//  - For ShiftSector_ResolveLightmapParamBlock (0x6BA750), we restore each terrain part's stock
//    part.trailer (model +0x5C, without WLD's 0x02/0x08 building-lightmap bits) on a local copy.
// In upper Shift (Zap level 4-5) we skip WLS and draw all WLD submodels + stock sea/trees with
// the full baked part.trailer. On a stock map neither prefix exists, so nothing is skipped.
//
// Hooks in Driver.exe 1.04:
//  - ShiftSector_EmitDrawMetadata (0x6BACB0, cdecl, 7 args; callers 0x6BB7DF, 0x6BB9DE): classifies
//    base terrain parts (group 1) and sets the thread-local submodel filter for the call.
//  - ShiftSector_ResolveLightmapParamBlock (0x6BA750, cdecl, 10 args; caller 0x6BB1A0): restores
//    the stock non-WLD part.trailer (+0x5C) while driving so WLS and stock sea/trees don't bind
//    WLD's building lightmap bits.
//  - ShiftDrawMetadata_Enqueue (0x6BA880, cdecl, 12 args; all 3 callers in ShiftRenderClasses_Emit:
//    0x6BABA6, 0x6BAC1B, 0x6BAC70): skips WLD and/or WLS submodels and rewinds the render-cache
//    mask cursor (sector +0xA0) when caching so ShiftRenderCache_FinalizeEntry stays aligned.
//  - ShiftRenderCache_BeginEntry (0xBB67C0, thiscall, ret 8; caller 0x6BB535 in
//    ShiftSector_BuildRecordResources): GEGR keys have (key & 0xFFFF) == 0xFFFF (col/row 0xFFFE
//    clamped to 0xFF); GEIR cells have col 0..28, row 0..63. For GEIR lookups we refresh
//    g_cell_detail_drawn_at so cache-hit cells still count as drawn. For GEGR lookups, in
//    BASE SHIFT while driving we evict before lookup so loaded+drawn cell changes take effect
//    immediately; in upper Shift and other modes we evict once per mode/Shift generation change
//    via ShiftRenderCache_EvictEntry (0xBB68B0, thiscall, ret 4).
//
// Shift level: EngineSingleton (0xFE7228) -> +0x744 active player count ptr, +0x678 player array
// (stride 0xEE4), +0x39C PlayerZapState (+0x14 current level, +0x18 requested level).
//
// Modes (WorldBaseKey cycles through them; WorldBaseMode sets the starting mode):
//  0 BASE ALL     draws WLD everywhere (skips WLS), including while driving
//  1 BASE NONE    skips all base draws (shells and terrain)
//  2 BASE SHELLS  skips all base terrain parts (shells only)
//  3 BASE SHIFT   street/low Shift (level < 4): skips WLD everywhere and WLS in loaded+drawn cells,
//                 draws WLS in far unloaded cells + stock sea/trees with stock lightmap flags;
//                 upper Shift (level 4-5): skips WLS, draws WLD high-detail map + sea/trees

constexpr DWORD kEmitDrawMetadataRva = 0x002BACB0;
constexpr DWORD kEmitDrawMetadataCallRvas[] = {0x002BB7DF, 0x002BB9DE};
constexpr DWORD kResolveLightmapRva = 0x002BA750;
constexpr DWORD kResolveLightmapCallRva = 0x002BB1A0;
constexpr DWORD kEnqueueSubmodelRva = 0x002BA880;
constexpr DWORD kEnqueueSubmodelCallRvas[] = {0x002BABA6, 0x002BAC1B, 0x002BAC70};
constexpr DWORD kRenderCacheLookupRva = 0x007B67C0;
constexpr DWORD kRenderCacheLookupCallRva = 0x002BB535;
constexpr DWORD kRenderCacheInvalidateRva = 0x007B68B0;
constexpr DWORD kEngineSingletonPtrRva = 0x00BE7228;

constexpr std::uint32_t kWorldLodUidHigh = 0x2D574C44u;       // 0x2D + "WLD" (baked upper-Shift)
constexpr std::uint32_t kWorldLodStockUidHigh = 0x2D574C53u;  // 0x2D + "WLS" (stock low-poly terrain)
constexpr int kWorldBaseModes = 4;
const char* const kWorldBaseModeNames[kWorldBaseModes] = {"BASE ALL", "BASE NONE", "BASE SHELLS", "BASE SHIFT"};

using EmitDrawMetadataFn = void (__cdecl*)(int, int, int*, int*, std::uint8_t*, std::uint8_t*, std::uint32_t);
using ResolveLightmapFn = void* (__cdecl*)(
    std::uint32_t, const std::uint32_t*, const void*, std::int32_t, std::uint32_t, std::uint32_t,
    std::uint32_t, void*, std::uint32_t, std::uint32_t);
using EnqueueSubmodelFn = void (__cdecl*)(
    std::uint32_t, std::uint32_t, void*, std::uint32_t, void*, std::uint32_t, std::uint32_t, std::uint32_t,
    std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t);
using RenderCacheLookupFn = std::uint32_t (__thiscall*)(void*, std::uint32_t, std::uint32_t*);
using RenderCacheInvalidateFn = void (__thiscall*)(void*, std::uint32_t);

EmitDrawMetadataFn g_emit_draw_metadata = nullptr;
ResolveLightmapFn g_resolve_lightmap = nullptr;
EnqueueSubmodelFn g_enqueue_submodel = nullptr;
RenderCacheLookupFn g_render_cache_lookup = nullptr;
RenderCacheInvalidateFn g_render_cache_invalidate = nullptr;
const std::uint8_t* g_world_base_exe = nullptr;

bool g_hide_far_bake_where_loaded = true;
volatile LONG g_world_base_mode = 3;
int g_world_base_vk = 0;
char g_world_base_key_name[16] = {};
DWORD g_world_base_shown_at = 0;
volatile bool g_world_base_showing = false;

volatile LONG g_world_base_upper_shift = 0;
volatile LONG g_world_base_last_level = -1;
volatile LONG g_world_base_cache_gen = 1;
volatile LONG g_world_base_cache_invalidations = 0;

// Calls per kind since the last log line: WorldBaseClassify's result (kind | 4 when loaded, | 16
// when the cell's detail was drawn lately, | 8 on a fault), plus skipped submodels/calls.
volatile LONG g_world_base_counts[32] = {};
volatile LONG g_world_base_skipped_wld = 0;
volatile LONG g_world_base_skipped_wls = 0;
volatile LONG g_world_base_skipped_parts = 0;

constexpr int kWorldBaseCells = 29 * 64;
constexpr DWORD kWorldBaseDrawnMs = 300;
volatile DWORD g_cell_detail_drawn_at[kWorldBaseCells] = {};
DWORD g_world_base_logged_at = 0;

enum WorldBaseSubmodelFilter
{
    kFilterNone = 0,
    kFilterSkipWld = 1,        // far unloaded cells while driving: skip WLD bake, draw WLS + sea/trees
    kFilterSkipWls = 2,        // upper Shift / BASE ALL: skip WLS stock terrain, draw WLD bake
    kFilterSkipWldAndWls = 3,  // loaded+drawn cells while driving: skip WLD and WLS, keep stock sea/trees
};

thread_local int g_world_base_filter = kFilterNone;
thread_local std::uint32_t* g_world_base_mask_cursor = nullptr;

struct WorldBaseCacheSlot
{
    void* cache;
    std::uint32_t key;
    LONG gen;
};

constexpr size_t kWorldBaseCacheSlots = 8192;
CRITICAL_SECTION g_world_base_cache_lock = {};
bool g_world_base_cache_lock_ready = false;
WorldBaseCacheSlot g_world_base_cache_slots[kWorldBaseCacheSlots] = {};

enum WorldBaseKind
{
    kWorldBaseRegion = 0,   // a detailed region's model
    kWorldBaseShell = 1,    // base, group 0: the building shells
    kWorldBaseTerrain = 2,  // base, group 1: the terrain parts (worldlod's bake is in these)
    kWorldBaseOther = 3,    // base, another group
    kWorldBaseLoaded = 4,
    kWorldBaseFault = 8,
    kWorldBaseDrawn = 16,
};

template <typename T>
T WorldBaseRead(const std::uint8_t* address)
{
    T value;
    std::memcpy(&value, address, sizeof(value));
    return value;
}

int WorldBaseReadMaxShiftLevel()
{
    if (g_world_base_exe == nullptr) {
        return -1;
    }
    __try {
        const auto* singleton = WorldBaseRead<const std::uint8_t*>(g_world_base_exe + kEngineSingletonPtrRva);
        if (singleton == nullptr) {
            return -1;
        }
        const auto* count_ptr = WorldBaseRead<const std::uint8_t*>(singleton + 0x744);
        const auto* players = WorldBaseRead<const std::uint8_t*>(singleton + 0x678);
        if (count_ptr == nullptr || players == nullptr) {
            return -1;
        }
        const int count = ClampInt(WorldBaseRead<int>(count_ptr), 0, 2);
        int best = -1;
        for (int i = 0; i < count; ++i) {
            const auto* zap = players + i * 0xEE4 + 0x39C;
            const int cur = WorldBaseRead<int>(zap + 0x14);
            const int req = WorldBaseRead<int>(zap + 0x18);
            if (cur > best) {
                best = cur;
            }
            if (req > best) {
                best = req;
            }
        }
        return best;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

bool WorldBaseUpdateShiftState()
{
    const int level = WorldBaseReadMaxShiftLevel();
    InterlockedExchange(&g_world_base_last_level, static_cast<LONG>(level));
    const LONG upper = (level == 4 || level == 5) ? 1 : 0;
    if (InterlockedExchange(&g_world_base_upper_shift, upper) != upper) {
        InterlockedIncrement(&g_world_base_cache_gen);
    }
    return upper != 0;
}

std::uint32_t WorldBaseSubmodelUidHigh(std::uint32_t sub_lo, std::uint32_t sub_hi)
{
    __try {
        if (static_cast<std::int32_t>(sub_hi) >= 0) {
            return sub_hi;
        }
        if ((sub_lo & sub_hi) == 0xFFFFFFFFu || sub_lo == 0) {
            return 0;
        }
        const auto* sub = reinterpret_cast<const std::uint8_t*>(static_cast<std::uintptr_t>(sub_lo));
        return WorldBaseRead<std::uint32_t>(sub + 0x14);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

std::uint32_t* WorldBaseMaskCursor(const std::uint8_t* sector)
{
    __try {
        return WorldBaseRead<std::uint32_t*>(sector + 0xA0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

void WorldBaseRewindMaskCursor(std::uint32_t* cursor)
{
    if (cursor == nullptr) {
        return;
    }
    __try {
        if (*cursor >= 4) {
            *cursor -= 4;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

std::uint32_t WorldBaseStockTrailer(const void* model_bounds, int filter)
{
    __try {
        const auto* model = static_cast<const std::uint8_t*>(model_bounds);
        const std::uint32_t orig_trailer = WorldBaseRead<std::uint32_t>(model + 0x5C);
        const std::uint32_t lod_count = WorldBaseRead<std::uint32_t>(model + 0x48);
        const auto* lods = WorldBaseRead<const std::uint8_t*>(model + 0x4C);
        if (lod_count == 0 || lod_count > 16 || lods == nullptr) {
            return orig_trailer & 0x5u;
        }
        std::uint32_t stock_trailer = 0;
        bool saw_flag_array = false;
        for (std::uint32_t i = 0; i < lod_count; ++i) {
            const auto* lod = lods + i * 0x10;
            const std::uint32_t count_field = WorldBaseRead<std::uint32_t>(lod + 0x04);
            const std::uint32_t count = count_field & 0x7FFFFFFFu;
            if ((count_field & 0x80000000u) == 0 || count > 4096) {
                continue;
            }
            const auto* subs = WorldBaseRead<const std::uint32_t*>(lod + 0x08);
            const auto* flags = WorldBaseRead<const std::uint32_t*>(lod + 0x0C);
            if (subs == nullptr || flags == nullptr) {
                continue;
            }
            saw_flag_array = true;
            for (std::uint32_t j = 0; j < count; ++j) {
                const std::uint32_t hi = WorldBaseSubmodelUidHigh(subs[j * 2], subs[j * 2 + 1]);
                if (hi == kWorldLodUidHigh) {
                    continue;
                }
                if (filter == kFilterSkipWldAndWls && hi == kWorldLodStockUidHigh) {
                    continue;
                }
                stock_trailer |= flags[j];
            }
        }
        return saw_flag_array ? stock_trailer : (orig_trailer & 0x5u);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

void* __cdecl ProxyResolveLightmapParamBlock(
    std::uint32_t lightmap_cell, const std::uint32_t* pass_hash, const void* model_bounds,
    std::int32_t frame_token, std::uint32_t instance_category, std::uint32_t instance_subflags,
    std::uint32_t is_lod_sector, void* sector_pool, std::uint32_t bld_tex_lo, std::uint32_t bld_tex_hi)
{
    const int filter = g_world_base_filter;
    if ((filter == kFilterSkipWld || filter == kFilterSkipWldAndWls) && model_bounds != nullptr) {
        // ShiftSector_ResolveLightmapParamBlock (0x6BA750) only reads model_bounds+0x5C (part.trailer).
        alignas(16) std::uint8_t fake_model[0x60] = {};
        const std::uint32_t stock_trailer = WorldBaseStockTrailer(model_bounds, filter);
        std::memcpy(fake_model + 0x5C, &stock_trailer, sizeof(stock_trailer));
        return g_resolve_lightmap(
            lightmap_cell, pass_hash, fake_model, frame_token, instance_category, instance_subflags,
            is_lod_sector, sector_pool, bld_tex_lo, bld_tex_hi);
    }
    return g_resolve_lightmap(
        lightmap_cell, pass_hash, model_bounds, frame_token, instance_category, instance_subflags,
        is_lod_sector, sector_pool, bld_tex_lo, bld_tex_hi);
}

std::uint32_t __fastcall ProxyRenderCacheLookup(void* cache, void*, std::uint32_t key, std::uint32_t* mask_out)
{
    // GEGR keys clamp col=0xFFFE and row=0xFFFE to 0xFF, so (key & 0xFFFF) == 0xFFFF.
    // GEIR keys carry col in bits 0..7 (0..28) and row in bits 8..15 (0..63).
    if ((key & 0xFFFFu) != 0xFFFFu) {
        const std::uint32_t col = key & 0xFFu;
        const std::uint32_t row = (key >> 8) & 0xFFu;
        if (col < 29 && row < 64) {
            g_cell_detail_drawn_at[row * 29 + col] = GetTickCount();
        }
        return g_render_cache_lookup(cache, key, mask_out);
    }
    if (g_render_cache_invalidate != nullptr && g_world_base_cache_lock_ready) {
        const bool upper = WorldBaseUpdateShiftState();
        const int mode = g_world_base_mode;
        if (mode == 3 && !upper) {
            // While driving in BASE SHIFT, loaded+drawn cell residency changes as the player moves,
            // so evict GEGR nodes before lookup to prevent stale WLS draws in newly loaded cells.
            g_render_cache_invalidate(cache, key);
            InterlockedIncrement(&g_world_base_cache_invalidations);
            return g_render_cache_lookup(cache, key, mask_out);
        }
        const LONG gen = InterlockedCompareExchange(&g_world_base_cache_gen, 0, 0);
        const size_t base = ((reinterpret_cast<std::uintptr_t>(cache) >> 4) ^ (key * 2654435761u)) & (kWorldBaseCacheSlots - 1);
        bool stale = true;
        EnterCriticalSection(&g_world_base_cache_lock);
        size_t target_slot = base;
        for (size_t probe = 0; probe < 4; ++probe) {
            const size_t idx = (base + probe) & (kWorldBaseCacheSlots - 1);
            WorldBaseCacheSlot& s = g_world_base_cache_slots[idx];
            if (s.cache == cache && s.key == key) {
                target_slot = idx;
                stale = (s.gen != gen);
                break;
            }
            if (s.gen != gen) {
                target_slot = idx;
            }
        }
        if (stale) {
            g_world_base_cache_slots[target_slot] = {cache, key, gen};
        }
        LeaveCriticalSection(&g_world_base_cache_lock);
        if (stale) {
            g_render_cache_invalidate(cache, key);
            InterlockedIncrement(&g_world_base_cache_invalidations);
        }
    }
    return g_render_cache_lookup(cache, key, mask_out);
}

void __cdecl ProxyEnqueueSubmodel(
    std::uint32_t sub_lo, std::uint32_t sub_hi, void* param_3, std::uint32_t param_4, void* param_5,
    std::uint32_t param_6, std::uint32_t param_7, std::uint32_t param_8, std::uint32_t param_9,
    std::uint32_t param_10, std::uint32_t param_11, std::uint32_t param_12)
{
    const int filter = g_world_base_filter;
    if (filter != kFilterNone) {
        const std::uint32_t hi = WorldBaseSubmodelUidHigh(sub_lo, sub_hi);
        if ((filter == kFilterSkipWld || filter == kFilterSkipWldAndWls) && hi == kWorldLodUidHigh) {
            WorldBaseRewindMaskCursor(g_world_base_mask_cursor);
            InterlockedIncrement(&g_world_base_skipped_wld);
            return;
        }
        if ((filter == kFilterSkipWls || filter == kFilterSkipWldAndWls) && hi == kWorldLodStockUidHigh) {
            WorldBaseRewindMaskCursor(g_world_base_mask_cursor);
            InterlockedIncrement(&g_world_base_skipped_wls);
            return;
        }
    }
    g_enqueue_submodel(
        sub_lo, sub_hi, param_3, param_4, param_5, param_6, param_7, param_8, param_9, param_10, param_11, param_12);
}

int WorldBaseClassify(int first, int index, const std::uint8_t* sector, const std::uint8_t* context, bool need_residency)
{
    __try {
        const auto* descriptor = WorldBaseRead<const std::uint8_t*>(sector + 0x94);
        const auto* owner = WorldBaseRead<const std::uint8_t*>(descriptor + 0x1C);
        if (descriptor[0x10] == 0) {
            if (need_residency) {
                const auto* gebi = WorldBaseRead<const std::uint8_t*>(owner + 8);
                const auto column = WorldBaseRead<std::uint16_t>(gebi + 0x08);
                const auto row = WorldBaseRead<std::uint16_t>(gebi + 0x0A);
                if (column < 29 && row * 29 + column < kWorldBaseCells) {
                    g_cell_detail_drawn_at[row * 29 + column] = GetTickCount();
                }
            }
            return kWorldBaseRegion;
        }
        const auto* state = WorldBaseRead<const std::uint8_t*>(descriptor + 0x18);
        const int i = first + index;
        const auto record_index = WorldBaseRead<std::uint16_t>(WorldBaseRead<const std::uint8_t*>(owner + 0x2C0C) + i * 2);
        const auto* records = WorldBaseRead<const std::uint8_t*>(WorldBaseRead<const std::uint8_t*>(owner + 8) + 4);
        const std::uint32_t group = (WorldBaseRead<std::uint32_t>(records + record_index * 0x14 + 4) >> 20) & 0x19;
        const int kind = group == 0 ? kWorldBaseShell : group == 1 ? kWorldBaseTerrain : kWorldBaseOther;

        if (!need_residency) {
            return kind;
        }
        const auto cell = WorldBaseRead<std::uint16_t>(state + 0x1E7B0 + i * 2);
        const int drawn = cell < kWorldBaseCells && GetTickCount() - g_cell_detail_drawn_at[cell] < kWorldBaseDrawnMs
            ? kWorldBaseDrawn : 0;
        const std::uint32_t key = (static_cast<std::uint32_t>(cell / 29) << 16) | (cell % 29);
        const auto* world = WorldBaseRead<const std::uint8_t*>(context + 0xD4);
        const std::uint8_t* end = world + 0x347E8;
        const auto* node = WorldBaseRead<const std::uint8_t*>(world + 0x347EC);
        for (int guard = 0; node != end && node != nullptr && guard < 4096; ++guard) {
            if (WorldBaseRead<std::uint32_t>(node + 0x0C) == key) {
                return kind | kWorldBaseLoaded | drawn;
            }
            node = WorldBaseRead<const std::uint8_t*>(node + 4);
        }
        return kind | drawn;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return kWorldBaseOther | kWorldBaseFault;
    }
}

int WorldBaseMode()
{
    return g_world_base_mode;
}

void __cdecl ProxyEmitDrawMetadata(int first, int index, int* list, int* technique, std::uint8_t* sector,
    std::uint8_t* context, std::uint32_t flag)
{
    const int mode = WorldBaseMode();
    const bool need_residency = (mode == 3) || (g_world_base_vk != 0);
    const int kind = WorldBaseClassify(first, index, sector, context, need_residency);
    if (g_world_base_vk != 0) {
        InterlockedIncrement(&g_world_base_counts[kind & 31]);
    }
    const int base_kind = kind & 3;
    bool skip = false;
    int filter = kFilterNone;
    switch (mode) {
    case 0:
        if (base_kind == kWorldBaseTerrain) {
            filter = kFilterSkipWls;
        }
        break;
    case 1:
        skip = base_kind != kWorldBaseRegion;
        break;
    case 2:
        skip = base_kind == kWorldBaseTerrain;
        break;
    case 3:
        if (base_kind == kWorldBaseTerrain) {
            const bool upper = WorldBaseUpdateShiftState();
            if (g_enqueue_submodel != nullptr) {
                if (upper) {
                    filter = kFilterSkipWls;
                } else {
                    const bool cell_covered = (kind & (kWorldBaseLoaded | kWorldBaseDrawn)) == (kWorldBaseLoaded | kWorldBaseDrawn);
                    filter = cell_covered ? kFilterSkipWldAndWls : kFilterSkipWld;
                }
            } else if (!upper) {
                skip = true;
            }
        }
        break;
    default:
        break;
    }
    if (skip) {
        InterlockedIncrement(&g_world_base_skipped_parts);
        return;
    }
    if (filter != kFilterNone && g_enqueue_submodel != nullptr) {
        const int prev_filter = g_world_base_filter;
        std::uint32_t* const prev_cursor = g_world_base_mask_cursor;
        g_world_base_filter = filter;
        g_world_base_mask_cursor = flag != 0 ? WorldBaseMaskCursor(sector) : nullptr;
        g_emit_draw_metadata(first, index, list, technique, sector, context, flag);
        g_world_base_filter = prev_filter;
        g_world_base_mask_cursor = prev_cursor;
        return;
    }
    g_emit_draw_metadata(first, index, list, technique, sector, context, flag);
}

void LoadWorldBaseConfig(const char* ini_path)
{
    g_hide_far_bake_where_loaded = GetPrivateProfileIntA("Quality", "HideFarBakeWhereLoaded", 1, ini_path) != 0;
    GetPrivateProfileStringA("Debug", "WorldBaseKey", "", g_world_base_key_name, sizeof(g_world_base_key_name), ini_path);
    const int vk = ToggleParseKey(g_world_base_key_name);
    if (vk < 0) {
        Log("WorldBase: [Debug] WorldBaseKey=%s is not a key name or code; off", g_world_base_key_name);
    }
    g_world_base_vk = std::max(vk, 0);
    const int raw_mode = GetPrivateProfileIntA("Debug", "WorldBaseMode", -1, ini_path);
    if (raw_mode < 0 || (g_world_base_vk == 0 && raw_mode == 0)) {
        g_world_base_mode = g_hide_far_bake_where_loaded ? 3 : 0;
    } else {
        g_world_base_mode = ClampInt(raw_mode, 0, kWorldBaseModes - 1);
    }
}

DWORD WINAPI WorldBaseKeyThread(LPVOID)
{
    bool was_down = false;
    for (;;) {
        const bool down = (GetAsyncKeyState(g_world_base_vk) & 0x8000) != 0;
        if (down && !was_down && ToggleGameInFront()) {
            const LONG mode = (WorldBaseMode() + 1) % kWorldBaseModes;
            InterlockedExchange(&g_world_base_mode, mode);
            InterlockedIncrement(&g_world_base_cache_gen);
            g_world_base_shown_at = GetTickCount();
            g_world_base_showing = true;
            Log("WorldBase: mode %ld, %s (%s)", static_cast<long>(mode), kWorldBaseModeNames[mode], g_world_base_key_name);
        }
        was_down = down;
        Sleep(20);
    }
}

void ApplyWorldBasePatch(const ModuleRange& range)
{
    if (!IsRvaInRange(range, kEmitDrawMetadataRva, 16)) {
        Log("WorldBase: Driver.exe is not the expected build; off");
        return;
    }
    g_world_base_exe = range.base;

    std::uint8_t* const target = range.base + kEmitDrawMetadataRva;
    CodePatch patches[2];
    for (int i = 0; i < 2; ++i) {
        std::uint8_t* const site = range.base + kEmitDrawMetadataCallRvas[i];
        if (!IsRvaInRange(range, kEmitDrawMetadataCallRvas[i], 5) || !CallsTarget(site, target)) {
            Log("WorldBase: call site RVA 0x%08lX does not call ShiftSector_EmitDrawMetadata; off",
                static_cast<unsigned long>(kEmitDrawMetadataCallRvas[i]));
            return;
        }
        patches[i] = MakeCodePatch(site, 5);
        SetRel32(patches[i], 0xE8, reinterpret_cast<const void*>(&ProxyEmitDrawMetadata));
    }
    g_emit_draw_metadata = reinterpret_cast<EmitDrawMetadataFn>(target);
    if (!WriteCodePatches(patches, 2, "WorldBase")) {
        return;
    }

    // Per-submodel filter (WLD vs WLS; stock sea/trees untouched).
    if (IsRvaInRange(range, kEnqueueSubmodelRva, 16)) {
        std::uint8_t* const enqueue_target = range.base + kEnqueueSubmodelRva;
        CodePatch enqueue_patches[3];
        bool ok = true;
        for (int i = 0; i < 3; ++i) {
            std::uint8_t* const site = range.base + kEnqueueSubmodelCallRvas[i];
            if (!IsRvaInRange(range, kEnqueueSubmodelCallRvas[i], 5) || !CallsTarget(site, enqueue_target)) {
                Log("WorldBase: call site RVA 0x%08lX does not call ShiftDrawMetadata_Enqueue; falling back to whole-part skip",
                    static_cast<unsigned long>(kEnqueueSubmodelCallRvas[i]));
                ok = false;
                break;
            }
            enqueue_patches[i] = MakeCodePatch(site, 5);
            SetRel32(enqueue_patches[i], 0xE8, reinterpret_cast<const void*>(&ProxyEnqueueSubmodel));
        }
        if (ok) {
            g_enqueue_submodel = reinterpret_cast<EnqueueSubmodelFn>(enqueue_target);
            if (!WriteCodePatches(enqueue_patches, 3, "WorldBaseEnqueue")) {
                g_enqueue_submodel = nullptr;
            }
        }
    }

    // Stock part.trailer restoration for ShiftSector_ResolveLightmapParamBlock while driving.
    if (IsRvaInRange(range, kResolveLightmapRva, 16) && IsRvaInRange(range, kResolveLightmapCallRva, 5)) {
        std::uint8_t* const lm_target = range.base + kResolveLightmapRva;
        std::uint8_t* const lm_site = range.base + kResolveLightmapCallRva;
        if (CallsTarget(lm_site, lm_target)) {
            CodePatch lm_patch = MakeCodePatch(lm_site, 5);
            SetRel32(lm_patch, 0xE8, reinterpret_cast<const void*>(&ProxyResolveLightmapParamBlock));
            g_resolve_lightmap = reinterpret_cast<ResolveLightmapFn>(lm_target);
            if (!WriteCodePatches(&lm_patch, 1, "WorldBaseLightmap")) {
                g_resolve_lightmap = nullptr;
            }
        }
    }

    // GEGR ShiftRenderCache invalidation on driving <-> upper-Shift transitions and mode switches.
    if (IsRvaInRange(range, kRenderCacheLookupRva, 16) && IsRvaInRange(range, kRenderCacheInvalidateRva, 16)
        && IsRvaInRange(range, kRenderCacheLookupCallRva, 5)) {
        std::uint8_t* const lookup_target = range.base + kRenderCacheLookupRva;
        std::uint8_t* const lookup_site = range.base + kRenderCacheLookupCallRva;
        if (CallsTarget(lookup_site, lookup_target)) {
            InitializeCriticalSection(&g_world_base_cache_lock);
            g_world_base_cache_lock_ready = true;
            CodePatch cache_patch = MakeCodePatch(lookup_site, 5);
            SetRel32(cache_patch, 0xE8, reinterpret_cast<const void*>(&ProxyRenderCacheLookup));
            g_render_cache_lookup = reinterpret_cast<RenderCacheLookupFn>(lookup_target);
            g_render_cache_invalidate = reinterpret_cast<RenderCacheInvalidateFn>(range.base + kRenderCacheInvalidateRva);
            if (!WriteCodePatches(&cache_patch, 1, "WorldBaseCache")) {
                g_render_cache_lookup = nullptr;
                g_render_cache_invalidate = nullptr;
            }
        }
    }

    g_world_base_logged_at = GetTickCount();
    if (g_world_base_vk != 0) {
        const HANDLE thread = CreateThread(nullptr, 0, WorldBaseKeyThread, nullptr, 0, nullptr);
        if (thread != nullptr) {
            CloseHandle(thread);
        }
    }
    Log("WorldBase: hook in, mode %ld (%s), submodel filter %s, lightmap hook %s, cache hook %s, key %s",
        static_cast<long>(g_world_base_mode), kWorldBaseModeNames[g_world_base_mode],
        g_enqueue_submodel != nullptr ? "WLD/WLS" : "whole-part",
        g_resolve_lightmap != nullptr ? "on" : "off",
        g_render_cache_lookup != nullptr ? "on" : "off",
        g_world_base_vk != 0 ? g_world_base_key_name : "none");
}

// InitThread, every 250 ms: keep Shift state fresh and log every 2 s when WorldBaseKey is set.
void LogWorldBaseStats()
{
    if (g_emit_draw_metadata == nullptr) {
        return;
    }
    WorldBaseUpdateShiftState();
    if (g_world_base_vk == 0) {
        return;
    }
    const DWORD now = GetTickCount();
    if (now - g_world_base_logged_at < 2000) {
        return;
    }
    const DWORD seconds_x10 = std::max<DWORD>(1, (now - g_world_base_logged_at) / 100);
    g_world_base_logged_at = now;
    LONG all[4] = {}, loaded[4] = {}, drawn[4] = {};
    LONG faults = 0;
    const LONG skipped_wld = InterlockedExchange(&g_world_base_skipped_wld, 0);
    const LONG skipped_wls = InterlockedExchange(&g_world_base_skipped_wls, 0);
    const LONG skipped_parts = InterlockedExchange(&g_world_base_skipped_parts, 0);
    const LONG inv = InterlockedExchange(&g_world_base_cache_invalidations, 0);
    LONG total = skipped_wld + skipped_wls + skipped_parts;
    for (int i = 0; i < 32; ++i) {
        const LONG n = InterlockedExchange(&g_world_base_counts[i], 0);
        total += n;
        if ((i & kWorldBaseFault) != 0) {
            faults += n;
            continue;
        }
        all[i & 3] += n;
        loaded[i & 3] += (i & kWorldBaseLoaded) != 0 ? n : 0;
        drawn[i & 3] += (i & kWorldBaseDrawn) != 0 ? n : 0;
    }
    if (total == 0 && inv == 0) {
        return;
    }
    auto per_s = [seconds_x10](LONG n) { return static_cast<long>(n * 10 / static_cast<LONG>(seconds_x10)); };
    Log("WorldBase: mode %ld shift %ld (upper %ld) inv %ld; calls/s: region %ld, base shells %ld (loaded %ld, drawn %ld), "
        "base terrain %ld (loaded %ld, drawn %ld), faults %ld; skipped wld %ld wls %ld parts %ld",
        static_cast<long>(WorldBaseMode()),
        static_cast<long>(g_world_base_last_level),
        static_cast<long>(g_world_base_upper_shift),
        static_cast<long>(inv),
        per_s(all[0]), per_s(all[1]), per_s(loaded[1]), per_s(drawn[1]),
        per_s(all[2]), per_s(loaded[2]), per_s(drawn[2]),
        per_s(faults), per_s(skipped_wld), per_s(skipped_wls), per_s(skipped_parts));
}

// TogglesFrameEnd (with DLSS 5 or DLAA on, whose Present hook it runs from): the mode for 2 s
// after a press, under the DLSS 5 and DLAA lines.
void WorldBaseFrameEnd(IDirect3DDevice9* device)
{
    if (!g_world_base_showing) {
        return;
    }
    if (GetTickCount() - g_world_base_shown_at >= kToggleIndicatorMs) {
        g_world_base_showing = false;
        return;
    }
    IDirect3DSurface9* back = nullptr;
    D3DSURFACE_DESC desc = {};
    if (FAILED(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back)) || back == nullptr || FAILED(back->GetDesc(&desc))) {
        D5SafeRelease(back);
        return;
    }
    g_d5_internal = true;
    D5SavedTargets saved;
    D5SaveTargets(device, &saved);
    D3DVIEWPORT9 viewport = {};
    device->GetViewport(&viewport);
    DWORD scissor = FALSE;
    DWORD write_mask = 0xF;
    device->GetRenderState(D3DRS_SCISSORTESTENABLE, &scissor);
    device->GetRenderState(D3DRS_COLORWRITEENABLE, &write_mask);
    device->SetRenderTarget(0, back);
    for (DWORD i = 1; i < 4; ++i) {
        device->SetRenderTarget(i, nullptr);
    }
    device->SetDepthStencilSurface(nullptr);
    device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    device->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);

    const LONG scale = std::max<LONG>(2, static_cast<LONG>(desc.Height) / 240);
    const char* text = kWorldBaseModeNames[WorldBaseMode()];
    const LONG x = 8 * scale;
    const LONG y = 8 * scale + 2 * 13 * scale;   // below the DLSS 5 and DLAA lines
    const LONG width = static_cast<LONG>(std::strlen(text)) * 6 * scale - scale;
    const D3DRECT box = {x - 2 * scale, y - 2 * scale, x + width + 2 * scale, y + 9 * scale};
    g_d5_clear(device, 1, &box, D3DCLEAR_TARGET, D3DCOLOR_XRGB(0, 0, 0), 1.0f, 0);
    D3DRECT rects[256];
    const int count = ToggleTextRects(text, x, y, scale, rects, 0, 256);
    g_d5_clear(device, static_cast<DWORD>(count), rects, D3DCLEAR_TARGET, D3DCOLOR_XRGB(255, 220, 0), 1.0f, 0);

    D5RestoreTargets(device, &saved);
    device->SetViewport(&viewport);
    device->SetRenderState(D3DRS_SCISSORTESTENABLE, scissor);
    device->SetRenderState(D3DRS_COLORWRITEENABLE, write_mask);
    g_d5_internal = false;
    back->Release();
}
