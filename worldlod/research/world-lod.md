# World LOD: replacing the upper-Shift base mesh

Updated: 2026-11-05

Goal: upper Shift levels (user levels 3/4, internal 4/5) draw the city's low
"base" LOD, which looks poor, mainly the ground and the textures. The plan is to
bake a better base LOD offline from the detailed regions and write it into
`Install/san_francisco.dngc` in place of the stock one, so the engine keeps its
single global base owner and none of the capacity work from the archived
full-city loader (`archive/shift-map-2026-10-03`) is needed.

Evidence tags: `static` (read from data or Driver.exe 1.04), `runtime`
(measured in game), `hypothesis`. Addresses are VAs (image base 0x400000).

Code: the `worldlod` pipeline in this folder (`../README.md`). `worldlod render
--cell R_360` draws the stock and the built base LOD over the same cell.

## Archive layout (static)

`san_francisco.dngc` root: 566 `GEIR` regions (`R_xxx`), one `GEGR`
(`Region_Global`), `GEGL` (grid mapping, see the archive branch's
`gegl_mapping.md`), `RNLP`, `BINF`, `DMWK`. Every region is `MDXN` (renderer
resources: `DRSP` groups of `VXCK`/`IXCK`/`SBMC`/`TEXC`/`MACO`/`GPCH`) plus
`NONR` (`MODL`, `GEBI`, `SCND`, `GRTD`, ...). This is the same container family
as the cars in driversf-forza (`research/vehicle-model.md`), so its CHNK
reader/writer and VXCK/IXCK/SBMC knowledge apply directly.

Tag names from driver-tools: GEBI BuildingInstanceData, SCND RegionSceneData,
GRTD RegionTerrainData, GEPM PhysicsModelData, PROP PropData, HINF HeightInfo.

### GEGR is more than the low LOD

| Content | Size |
| --- | --- |
| 527 materials (`MACO`), 483 shaders (`GPCH`), 172 textures | DRSP 0-11 |
| 2,700 MODL parts: base LOD blocks plus a prop library | DRSP 12-34 geometry |
| 7,564 submodels, 1.12M vertices, 2.5M triangles (index count) | |

All 445 materials used by detailed regions live in GEGR, so baked geometry can
use them unchanged. Regions have no MACO or GPCH of their own. Regions also
instance 377 GEGR mesh ranges (24k triangles, 31,907 placements); these are the
shared props (lamp posts, trees, ...), drawn with a per-region second vertex
stream (`SBBH +0x18`, stride-4 colour).

DRSP groups hold at most 1,100 children and are about 2.6 MB each; the writer
must keep both limits (driversf-forza `research/spool-limits.md`).

## Formats (static)

### MODL

Same as the vehicle MODL: `{u32 parts, u32 lods, u32 lod_table, u32 0}`, parts
x 0x60 `{float box[16], u64 uid, u32 lod_count, u32 lod_offset, ..., u32
trailer @+0x5C}`, LOD records `{u32 mask, u32 count, u32 uid_list, u32
extra_list}`. For world parts the box is a corner (row 0) plus three full edge
vectors (rows 1-3), not half-axes.

LOD masks seen: regions mostly 2 (also 4/8/16/6); GEGR 7 (1,798 parts), 2
(806, the prop library), 6+2, 1+7. Trailer values: GEGR 9 (building
megamesh), 1 and 5 (terrain, sea, trees), 17, 3. Meanings of mask bits and
trailer are not decoded.

### Vertex positions

`int16 x4` positions are 1/64 m (measured against the MODL boxes: raw extent =
64 x box size; matches the archive branch's shader capture). `w` is 64 on the
stride-12 terrain buffers and varies on building buffers (packed data,
unknown). Some GEGR buffers use `float16 x4` or `float32 x3` positions.

### SCND

`+0x14 float cell_size (512), float min_x, float min_z`. Cells are centred on
multiples of 512 (R_360: x -1280..-768, z 768..1280).

### GEBI (decoded, static)

Header (version 16; `GebiResourceWrapper_LoadAndDispatchAdd` 0x48C2B0 rebases
`+0x04`, `+0x20`, `+0x24`, `+0x28`):

| Offset | Field |
| --- | --- |
| +0x04 u32 | offset of the instance records |
| +0x08 u16, +0x0A u16 | cell column, row (world node `+0x0C`; GEGR has 0xFFFE, 0xFFFE) |
| +0x0C u16 | instance count (loader ORs 0x8000) |
| +0x0E u16[9] | cumulative counts per category; instances in [+0x10, +0x16) and [+0x18, count) get render class 6 |
| +0x1E u16 | model UID count |
| +0x20 u32 | offset of the u64 model UID table |
| +0x24, +0x28 u32 | two more tables (+0x24 is indexed per model in EmitDrawMetadata) |

Instance record, 20 bytes (`ShiftSector_BuildRenderState` 0x6B7490):

| Offset | Field |
| --- | --- |
| +0x00 u32 | rotation: yaw-only when bit 31 of +0x04 is set (high u16 cos, low u16 sin, each `(v - 0x7FFF) / 32767`; high u16 0xFFFE = identity, 0x6B9610); otherwise a smallest-three quaternion (0xBA8AD0): bits 30-31 largest index, bits 28-29 index of the 10-bit component `((v >> 18) & 0x3FF) - 0x1FF) * 0.0013824`, the other two 9-bit `(v & 0x1FF) - 0xFF) * 0.0022597` from shift 9 then 0 |
| +0x04 u32 | bits 0-19 x, bits 20-30 flags, bit 31 yaw-only |
| +0x08 u16 | y |
| +0x0A u16 | model index into the UID table |
| +0x0C u32 | bits 0-19 z, bits 20-31 unknown (increase through the table) |
| +0x10 u32 | scale x/y/z = bits 22-31 / 12-21 / 2-11, each `v * 1.5 / 1023 + 0.5`; bit 1 mirrors X (0x6B9380) |

Position (0x48D4C0): `x, z = (v - 0x5A000) / 64`, `y = (v - 0x3200) / 128`, in
world space. The matrix is row-vector: rows 0-2 = rotation rows scaled by
(sx * mirror, sy, sz), row 3 = position. Flags `(+0x04 >> 20) & 0x19`: 1 and 8
select render classes; `& 0x66` is passed to the draw.

Checked on R_360: all 927 instances fall inside the cell; the flattened cell
draws coherent streets, kerbs, crossings and lamp posts.

## What the base LOD is (static)

GEGR's GEBI places 778 instances, all scale 1 at y 0, one or more per cell
centre. Per cell there is a building block (trailer 9) and a terrain block
(trailer 1 or 5). By material family (instanced, most detailed LOD):

| Family | Base triangles | Detail triangles |
| --- | ---: | ---: |
| Buildings\Specular | 440,064 | 8,655,693 |
| Terrain\VertColourLowPolyTerrrain | 166,411 | 0 |
| Buildings\Not_Atlased, Opacity | 24,874 | 1,004,884 |
| HyperLowTree / trees and foliage | 4,118 | ~2.7M |
| Water\LowPolySea_01 | 1,207 | |
| Terrain\Blends, TERR_*, Roads\* | 0 | ~1.4M+ |
| Total | 636,686 | 14,793,987 (153,875 instances) |

So the upper-Shift ground is a vertex-coloured heightfield with no textures
(`VertColourLowPolyTerrrain`, stride-12 position + one ubyte4 element). The
building shells are the base megamesh with atlas materials
(`alley_01_cream_groundfloor`, `ALLEY_01_Cream_Window`, `ROOFTOP_CORNER`).
Material names come from `MACO/MATX`, which holds the source `.matxml` path.

Images (R_360, from an early preview stage since removed, colour = material,
flat shading, 45-degree view from the south;
`img/world-lod-R_360-base.png`, `img/world-lod-R_360-detail.png`). The base
terrain looks speckled only because the preview point-samples its huge
triangles sparsely. The detail cell has roads,
kerbs, paving, the freeway deck, props and some building detail; the large
building shells are only in the base.

## How the engine switches base and detail (static)

`ShiftSector_EmitDrawMetadata` (0x6BACB0), for a base descriptor
(`descriptor +0x10` set) and an instance in render group 0: it reads the model's
packed cell id from render state `+0x1E7B0`, then searches the live detailed
world nodes. If that cell is resident the model keeps its technique key; if not,
the key becomes `DAT_00F4069C` (a "far" technique). Group 1 always uses the far
key. So the base shells are drawn at every level and only the technique
changes, which matches the user's observation that tall buildings are shared
across Shift levels and only their textures change. How the base terrain is
hidden under resident detail is not traced yet.

## Per-region textures (static)

Each GEIR carries up to two textures:

- 528x528 DXT1 with mips (532 regions): a top-down map of the cell, red on
  buildings and yellow-green on streets, darker next to buildings. Probably
  baked sky visibility or shadow (`hypothesis`).
- 512x512 DXT5 (316 regions): an atlas of small lightmap patches, used by
  detail meshes through their second UV set (semantic 9) (`hypothesis`; the
  archive branch identified per-cell `g_texLightMap` binding).

Total 182 MB. None of it is resident for distant cells.

## Implications for the bake

1. Ground first: replace each cell's terrain block (`VertColourLowPolyTerrrain`)
   with the region's ground geometry (Terrain\*, Roads\*, freeway decks),
   flattened to world space, merged per material and simplified. Merging per
   cell and material gives about 12,640 draws for everything; ground only is far
   fewer.
2. Keep the building shells. Their upper-level look is the far technique;
   improving it is a separate problem (per-cell textures or a different
   technique for non-resident cells).
3. Props: drop small ones, keep large trees (maybe simplified).
4. Lighting: detail materials expect the per-region colour stream and, for some,
   the per-cell lightmap. Bake into vertex colour where the material allows.
5. GEGR is always resident (gameplay too) in a 32-bit process: keep the added
   geometry modest.

## Open questions

- LOD mask bits and the MODL trailer: which parts each Shift level draws.
- What hides the base terrain block when its cell is resident, and what the
  far technique `DAT_00F4069C` samples.
- Whether detail materials render correctly from the base owner without their
  region's colour stream and lightmap.
- GEBI tables at `+0x24`/`+0x28`, record `+0x0C` high bits.
- What the 95 region parts that GEBI doesn't place are for (6k triangles in R_360).
- Re-packing a modified GEGR (the unchanged archive already round-trips, below).

## Re-packing (static)

`worldlod pack --verify` rewrites `san_francisco.dngc` from its parsed tree and
gets a byte-identical file (532,107,264 bytes, SHA-256 equal). It needed one
rule the driversf-forza writer lacks: 190 `NONR` containers (e.g. R_208's)
end at their last entry's own alignment (PVSR, 16 bytes) instead of being
padded to the largest alignment among their entries (128). The reader records
this per container (`pad_end`) and the writer reproduces it. dngvehicles.sp
only has the padded form, so the forza writer would grow this archive by
20,480 bytes.

## Writing GEGR (static, verified offline)

What the bake needs to know, and how `dsfworld/gegr.py` uses it:

- **Techniques.** `MACO/MARC/MARH` starts with a technique key; `+0x10` is the
  u64 UID of the GPU program (`GPCH/GPCI`), whose `GPVD` lists the vertex
  inputs in VDCL form. All 311 detailed ground materials have the same six
  keys as the stock terrain material (`4E7019C2`, `81A34B93`, `F59DDF6D`,
  `55B3FEFD`, `13DC0D80`, `71240C6E`), so the base's far technique finds them.
- **Ground vertex inputs.** The main technique wants `(0, 5, 8, 9)` or
  `(0, 5, 8)` (position, normal, two UV sets) or `(0, 8, 19)` (colour in the
  buffer). Semantic 9 is a second tiling UV, not a lightmap UV. Only 7 ground
  placements in the city use the separate per-region stream (`SBBH +0x18`);
  the bake folds that stream into the copied vertices.
- **Part trailer = per-cell binding mode** (`FUN_006BA750`): bit 2 (4) looks up
  a per-cell material binding (passed whether the cell is resident), bit 3 (8)
  a per-model binding, bit 5 (0x20) a cached command list. Stock terrain parts
  have trailer 1 or 5, buildings 9. Baked ground mostly has flag 5, like the
  trailer-5 stock terrain, so distant cells take the same path.
- **Base instance flags.** Terrain and sea instances have GEBI flags 1, which
  `EmitDrawMetadata` always gives the far technique; buildings have 0x80 (render
  group 0: technique by cell residency). Technique key `F59DDF6D` gets no
  per-cell binding.
- **MODL layout:** header, parts, LOD table, all UID lists, then all flag lists.
  `build_modl` reproduces all 533 stock MODLs byte for byte.
- **VXDP** is n dependent submodel UIDs then n zero bytes; **IXDP** n UIDs;
  **IXHD** ends in 8 bytes copied from a stock IXHD.
- **MDID** lists every renderer UID of GEGR (483 GPCH, 527 MACO, 172 TEXC,
  7,564 SBMC, 18 VXCK, 6 IXCK, and 106 UIDs interleaved with the GPCH that
  match nothing). New UIDs go after the last stock UID of their kind.
- **New UIDs** follow driversf-forza's stock-looking form (byte 1 0x12, byte 7
  0x2D, top bit of byte 7 clear: the engine marks resolved slots with it),
  prefix "WLD", checked against the 197,118 UIDs in the archive.

Stock terrain coverage: 420 of the 532 detailed cells have exactly one terrain
part centred on the cell. 136 of those bake no ground: sea, bay bridge and
container yards, whose detail uses the same low-poly terrain material; they keep
their stock terrain. The 112 cells without a terrain part hold 2,784 ground
triangles in all (sea edge and the map border).

Result of the first bake (ground only, not simplified, no fill; 2026-10-28,
since superseded): 284 parts replaced, 7,480 submodels, 1,572,683 triangles,
42.4 MB of buffers in 23 new DRSP groups; the archive grew from 532 MB to
576 MB. `pack --verify` re-reads it and finds every reference intact,
and a preview of the packed archive drew the new ground under the stock building
shells.

### Open for the in-game test

- (Answered above: the base is not drawn at Shift level 2 and below.) Whether the engine hides the base terrain where a cell's detail is loaded.
  The stock terrain is not consistently below the detail ground (R_360: median
  2 m below, above in 14% of 4 m bins; R_208: above in 65%), so something
  must hide it in gameplay; it is not the GRTD (a 24 x 24 grid of 21.3 m cells,
  probably heights). `[bake] height_offset` moves the baked ground: positive
  (default 0.05 m) puts it above, so in upper Shift the base hides the few
  loaded detail cells and the map looks uniform; negative lets loaded detail
  win, which is safer if the base turns out to draw in gameplay too.
- What the per-cell binding (lightmap) does for a distant cell with the
  detailed ground materials.
- Memory: GEGR is resident in gameplay too; that first bake added 42 MB of
  managed buffers to a 32-bit process (the current default adds 239 MB; see
  the submodel table note below for the peak).

## When the base is drawn (runtime, user observation)

The base LOD is drawn only at the upper Shift levels, together with the detailed
cells the game loads around the cursor. At user level 2 and below the global
map is despawned. So the baked ground can't z-fight with gameplay; at the upper
levels it overlaps only the cells loaded around the cursor. `[bake]
height_offset` (default +0.05 m) puts the bake above them, so the map looks the
same inside and outside the loaded area.

**Correction (runtime, 2026-11-05):** the base is drawn while driving too, not
only in upper Shift; see "Distant flicker while driving" below.

## Bake fixes and optimisation (static, verified offline)

- **Stock terrain parts share their LOD with other stock geometry.** 160 of the
  420 terrain parts also hold the shared sea (`water/lowpolysea_01`), 22 the
  low-detail trees, 10 both. The bake replaces only the submodels whose material
  matches `[bake] replace` and keeps the rest; replacing the whole LOD had
  removed the sea around those cells.
- **Detail regions draw the low-poly terrain material too** (119 regions, 27.9
  km^2: hills, waterfront, the bridge approaches), so it is class `ground`, not
  `skip`.
- **Gap fill.** Some cells' detail has little ground (R_703, the bay bridge:
  one parking garage). The bake keeps the stock terrain triangles that the baked
  geometry leaves at least 5% uncovered seen from above (2 m grid), moved down
  by `[bake] fill_drop` (2 m) so they stay under the baked ground where the two
  meet. Stock-base area left uncovered per cell went from up to 96% (median
  0.1%) to at most 0.3%.
- **Simplification** (meshoptimizer, attribute-aware, absolute error). Ground is
  thin strips of different materials (lanes, kerbs, trims, paving): 78-99% of a
  material's vertices lie on its boundary, so per-material simplification with
  locked borders barely helps (84% of triangles kept at 0.5 m on 30 sample
  cells). Simplifying a whole cell as one mesh turns material boundaries into
  seams, which meshoptimizer collapses on both sides together without cracks:
  69% kept at 0.5 m with normal weight 0.5, 62% with 0.1; colour weight hardly
  matters. Outer cell edges stay locked so neighbours meet.
  `meshoptimizer` 0.2.30a0 doesn't declare ctypes argtypes for
  `meshopt_simplifyWithAttributes`; `dsfworld/simplify.py` declares them.

Result with these fixes (ground only; 2026-10-28, since superseded): 403 parts
replaced, 7,995 submodels, 1,049,811 triangles (931k baked ground and 118k stock
fill; 1.57M before simplification), 30.6 MB of buffers in 20 DRSP groups.

Current default (ground, trees, all building detail and road text, ground not
simplified): 408 parts get a bake, 14,424 submodels, 8,491,887 triangles, 32
cloned materials, 260 MB of buffers in 125 new DRSP groups, a 352 MB streamer
budget. v1.2.0 left out building detail under 2 m and simplified the ground at
0.5 m: 7,637,965 triangles and 239 MB; keeping the small detail adds 0.21M
triangles and 7 MB, the exact ground 0.65M and 14 MB. The 12 cells that bake nothing keep their part
as it is; a cell that bakes no ground (5) keeps its stock terrain submodels
next to what it bakes.

## Trees and building detail (2026-10-28)

- **Leaf-card lighting.** Of all GEGR materials, the far technique
  (0xF59DDF6D) of exactly 32 reads `g_vLightMapSingleSample`: the leaf-card
  foliage (bushes, park and urban trees). Every other material, buildings and
  props included, reads `g_vLightMapOffsetScale` like the ground. The single
  sample is set only by the dynamic-object renderers, so those 32 drew black in
  the base; `[bake] leaf_cards = "flat"` draws them as flat quads with clones of
  `trees/palm_02` (lit in game, 2026-10-28).
- **Winding.** Stock GEGR terrain and palms are wound so that
  cross(b - a, c - a) points along the stored normal (172,008 of 172,058
  terrain triangles), so the flat cards are wound that way facing up.
- **Building detail.** With `buildings` baked (2 m minimum model size, Bay and
  Carquinez girders left out): 5.0M of the 7.6M triangles, 72% of those in one
  atlas material, `alley_01_cream_groundfloor` (storefronts, rooftop units,
  signs). That material spans 48,470 distinct models, mostly placed once; the
  40 largest contribute 4%, so no per-model cut helps much. Cell-wide
  simplification of the buildings keeps 82% at 0.5 m with locked borders, 69%
  unlocked (23 sample cells): small open meshes.
- **Submodel table limit.** The engine's table of loaded submodels (UID ->
  submodel; owner pointer 0x19BBA74, table at +0x30) takes its 24-byte nodes
  from a pool of 15,000 (table +0x10..+0x57E50) with no end check, followed by
  its 15,013 buckets. The SBMC loader inserts (0xBBB6C5 -> 0xBBBE40), releasing
  a submodel erases (0xBBBCA0). The full build (21,845 GEGR submodels) faulted
  at 0xBBBE70 while loading; DSF Enhanced `[Limits] SubmodelTableExtraNodes`
  continues the pool in an extension block. With it, the VM run loaded, drove
  and Shifted; the table peaked at 15,523. Peak process memory: 1,873 MB
  virtual (ground only 1,432 MB); Driver.exe is large-address-aware.

## Building detail z-fighting with the shells (2026-10-29)

The user saw some distant buildings flicker in upper Shift with the full map,
and not with `--no-buildings`. `worldlod overlaps` counts what could fight:
pairs of faces that face the same way (normals within 5 degrees), overlap seen
along the second face's normal by more than 1 cm, and have every corner within
a band of the second face's plane.

- **Detail against the shells (static).** The detailed regions' storefronts,
  facade panels, signs and roof plates lie on walls close to the base's
  building shells but not on them: of the 5.21M building detail faces baked
  (250 cells), 13,186 pairs with a shell face lie within 2 cm, 31,490 within
  5 cm, 53,508 within 10 cm and 165,501 within 30 cm. In R_360, of the pairs
  within 10 cm, the median face is 2 mm in front of the shell, 5-95% from 7 cm
  behind to 8 cm in front. Copies of shell faces: 2. Hundreds of metres away
  the depth buffer can't separate such surfaces. The worst cells (R_267,
  R_564, R_300, R_361, R_333) have 680-960 pairs within 5 cm.
- **Detail against detail.** 106,017 pairs within 2 cm, about nine in ten of
  them inside one placed model and mostly in one atlas material
  (`alley_01_cream_groundfloor`: layered panels and trims). Repeats of a face
  in the same material: 773 pairs. Repeats across regions (a model placed by
  two neighbouring cells): 43 triangles in the whole city.
- **Depth bias.** 35 materials (28 buildings, 7 terrain) are
  `detail_zbias_*` / `decal_zbias_*` variants: fences, fire-escape rails,
  roof stains, some storefront and window panels, kerbs and road paint. Their
  MARPs equal the plain variant's; only the GPU programs differ, and those of
  all six techniques (the far 0xF59DDF6D included) read a shader constant
  `g_zbias` that no material sets (GPPM lists it like `s_CamPos`, so the
  engine supplies it). No MACO sets the `rs_zbias` render state, a name
  Driver.exe knows. The bake draws building detail with its own MACOs (only
  leaf cards are cloned, from `trees/palm_02`), so it keeps whatever bias the
  engine applies; whether the engine sets `g_zbias` for base draws is not
  traced.

**Fix** (`dsfworld/walls.py`; `[bake] wall_offset = 0.3`, `wall_classes`,
`drop_duplicates`). In each region, before welding, a placed model of
`wall_classes` whose faces lie within `wall_offset` of a shell face (in front or
behind, same facing, overlapping) is pushed out along that face's normal, by
`wall_offset` plus how far its deepest such face lay behind. One translation
moves the whole model when one fits every wall it touches (least squares over
the walls' normals, clustered within 30 degrees). A face that the translation
puts near another shell face (a second wall in front of the first, an opposite
wall, or a wall it slides along into overlap) asks to clear that one too, for up
to four more tries, if it lay no more than `wall_offset` behind it, so no push
exceeds 2 x `wall_offset`. A model that no translation fits (it wraps a
building: faces on opposite walls) moves per vertex: vertices welded by position
(1 mm), each pushed off the walls of its faces, with the same retries; vertices
that share a position move alike, so no crack opens. The model's pieces of other
classes move with it. Before the push, faces of `wall_classes` that repeat a
shell face or an earlier baked face of the same material (corners within 2 cm, matched one to
one in winding order; candidates share a cell of 4 cm for their centroid in one
of eight staggered grids) are left out, and a submodel left empty is dropped.
The shells are the base LOD's own submodels of `wall_classes` (465k
triangles), indexed once per run. With `wall_offset = 0` and
`drop_duplicates = false` the build is the previous default byte for byte.

| | before | after |
| --- | ---: | ---: |
| shell pairs within 2 cm | 13,186 | 49 |
| within 5 cm | 31,490 | 269 |
| within 10 cm | 53,508 | 700 |
| within 30 cm | 165,501 | 10,150 |
| copies of shell faces | 2 | 0 |
| baked pairs within 2 cm (mostly inside one model) | 106,017 | 107,031 |
| baked repeats (same material) | 773 | 42 |
| triangles | 8,491,887 | 8,490,921 |
| submodels | 14,424 | 14,424 |
| archive | 795,455,488 B | 795,435,008 B |
| geometry | 260 MB in 125 groups | 260 MB in 125 groups |
| GEGR streamer budget | 352 MB | 352 MB |
| build at idle priority | 1:53 | 3:28 |

10,969 models moved as a whole, 3,086 per vertex (38 vertices found no
translation); 964 repeated faces and 2 copies of shell faces left out, no
submodel emptied. The 30 cm band keeps faces that end just short of 0.3 m
(pushes are accepted at 90%, and int16 positions round to 1/64 m). Of the 269
pairs left within 5 cm, 157 are in R_570: faces 0.31 m behind a shell that a
push of their model brings onto it. Pairs inside one model (layered trims of
one atlas) stay as the game has them.

**Choosing `wall_offset`.** Shell pairs left in the ten worst cells (R_267,
R_564, R_300, R_361, R_333, R_570, R_239, R_591, R_360, R_332):

| `wall_offset` | within 2 cm | within 5 cm | within 10 cm |
| --- | ---: | ---: | ---: |
| 0 (before) | 3,332 | 6,529 | 9,602 |
| 0.2 m | 4 | 66 | 367 |
| 0.3 m | 27 | 164 | 208 |
| 0.5 m | 9 | 9 | 19 |

0.2 m leaves more within 10 cm; 0.3 and 0.5 m are alike but for R_570 (157 of
0.3 m's 164 pairs within 5 cm), whose 0.31 m recess only the larger band
reaches. 0.3 m is the default: half the displacement of 0.5 m at the closest
upper-Shift level, for the same result elsewhere.

**VM check** (runtime, 2026-10-29; `run-series.ps1 -Vm`, 1600 x 900, the
save's Shift overview held for 25 shots 3 s apart: `vm1-20261029-103205` before,
`vm1-20261029-122946` after). Both builds load and hold the overview; the
buildings, their detail and the trees look the same
(`img/zfight-vm-overview.jpg`). At that height a building is a few pixels, and
from one shot to the next the overview's animated haze and glare change the
picture far more than any wall could
(`img/zfight-vm-downtown.jpg`, two consecutive shots of downtown at 2x): pixels
whose high-pass value jumps in at least a third of the pairs are 0.05% of the
city before and 0.09% after, both haze. So the VM shows no flicker either way
and can't confirm the fix; the lower upper-Shift level, where the user saw it,
wasn't reached (a zoom tap at 2-3 frames a second is lost, or the probe's car
takes the game out of the overview).

## Distant flicker while driving (2026-11-05)

The user saw surfaces flicker in the distance while driving with the full map,
and others flicker close by. Tools: DSF Enhanced `[Debug] WorldBaseKey`
(`src/world_base.inl`), a hook on the two calls of
`ShiftSector_EmitDrawMetadata` (0x6BACB0, cdecl, 7 arguments; callers 0x6BB7DF,
0x6BB9DE) that leaves out chosen base draws and logs counts every 2 s. Modes:
BASE ALL (as the game), BASE NONE (no base draws), BASE SHELLS (the terrain
parts, where worldlod's bake lives, left out) and BASE FAR (the terrain parts
left out where the cell's own detail is drawn).

What the function reads (static, decompiled; the hook reads the same):

- sector `+0x94` = descriptor; descriptor `+0x10` != 0 for the base, `+0x1C`
  owner, `+0x18` render state. Owner `+8` is the GEBI header (its `+4`, `+0x24`
  and `+0x28` are the rebased tables).
- instance `i = first + index`: GEBI record `owner[+8][+4] +
  owner[+0x2C0C][i] * 0x14`. Its group, `(record +4 >> 20) & 0x19`, is 0 for
  the building shells (technique by cell residency) and 1 for the terrain parts
  (always the far technique).
- the base instance's cell: render state `+0x1E7B0 + i * 2`, packed as
  `(cell / 29, cell % 29)`. A detailed cell is loaded when that pair is in the
  list at `context[+0xD4] +0x347EC` (end `+0x347E8`). A region model's cell is
  its GEBI header's `+0x08` column and `+0x0A` row, the same pair.

Findings (runtime, the user's machine, 1 session):

| Question | Answer |
| --- | --- |
| Is the base drawn while driving? | Yes: about 300-1,700 shell draws and 200-3,000 terrain-part draws a second. The earlier note (base only at upper Shift) was wrong. |
| Do base and detail overlap? | Yes: most terrain parts drawn are in loaded cells (470 of 477 in one sample), so worldlod's bake and the cell's own geometry are drawn in the same place. |
| Is the distant flicker the bake? | Yes: BASE FAR stopped it. The user narrowed it to the building detail, not the ground. |
| Does hiding the bake per cell fix it? | It stops the flicker but loses detail (`img/flicker-base-far-vs-all.jpg`: BASE FAR above, BASE ALL below; storefronts, windows and roof detail go). The game draws only part of a loaded cell's detail at a distance, and the bake is one part per 512 m cell. Testing "loaded" alone also emptied Shift around the cursor, where cells stay loaded while their detail isn't drawn; "loaded and its models drawn in the last 150 ms" fixed that. |
| Does a depth push fix it? | No. Draws with the far technique's vertex shaders (24 of its 36 are used by no other technique, 94% of the baked building triangles; FNV-1a hashes matched the game's) were given `D3DRS_DEPTHBIAS` toward the camera, 2 to 16 steps of the 24-bit buffer. No step changed the flicker, so the copies are most likely not fighting each other (that the bias reached the GPU was not checked: the game goes through a d3d9.dll wrapper). |
| Does the stock map flicker? | Yes, at other distances and less noticeably. |
| The close flicker | No mode changed it: not the base. |

**Conclusion.** The flicker that remains is most likely the game's own
building detail, not worldlod's copy fighting the cell's copy. Inside one model,
layered panels and trims lie within 2 cm of each other (106,017 pairs in the
bake, nine in ten inside one placed model, see "Building detail z-fighting with
the shells"). The stock game draws those models only close by, where the depth
buffer separates the layers (about 1.6 cm per step at 200 m with the 0.15 m near
plane, `d^2 / (near * 2^24)`). worldlod draws them out to the map's edge, where
a step is tens of centimetres, so the layers fight. Separating them by that
much would visibly change the models, and leaving out the covered layer needs
clipping faces and risks holes, so this is not pursued. Per-cell hiding
(BASE FAR) stays a debug mode only: it trades the flicker for the detail that
worldlod adds.

If it is picked up again: a bake option to drop the lower of two coplanar
faces of the same model where one covers the other completely (the overlap
stage already finds the pairs) would remove part of it without holes.

## Street-level flicker fix (2026-12-25 / 2026-12-28)

Re-examining the 2026-11-05 findings against the built archive, `Driver.exe`,
and a follow-up driving session (`2026-12-27`) exposed four distinct issues:

1. **Baked copy vs loaded `GEIR` detail.** While driving, `GEGR` terrain parts
   are drawn in cells whose detailed `GEIR` region is already loaded and
   drawing. Because `height_offset = +0.05 m` only shifts Y, every vertical
   wall not pushed by `walls.py` (~70% of building detail; 17k-35.5k triangles
   per downtown cell) sits at **0.000 m** normal distance from `GEIR`'s wall
   with shifted UVs and far-technique shading.
2. **Unloaded far cells at street-level `z_near = 0.15 m`.** Even with loaded
   cells filtered out (`BASE FAR`), 227-600 terrain part calls/s while driving
   are in unloaded cells 800-3,000 m away. In upper Shift `z_near` is ~108 m
   (1 depth step = 1.2 mm at 1.5 km), so `wall_offset = 0.30 m` is 250 steps;
   at street level `z_near` is 0.15 m, so 1 depth step is **40 cm at 1 km** and
   **89 cm at 1.5 km**—larger than `wall_offset` and orders of magnitude larger
   than the 106k intra-model building pairs (0-2 cm).
3. **`ShiftRenderCache` (`DAT_00F10D76 = 1`) bypassing `EmitDrawMetadata`.**
   `ShiftSector_BuildRecordResources` caches `GEGR` quadtree nodes via
   `FUN_00BB67C0` and replays them directly via `ShiftRenderCache_FinalizeEntry`
   (`0x00BB6DA0`) on cache hits without calling `ShiftSector_EmitDrawMetadata`,
   so any per-draw filter was bypassed whenever a cached node hit.
4. **Missed baked-vs-shell overlaps in `walls.py` (for upper Shift).**
   `walls.py` only tested normals within `5°` and required all three corners in
   `[-offset, offset)`, missing 1,016 shell pairs within 5 cm at `5-15°` and
   2,040 straddling faces; retries stopped at `s.min >= -offset`.

**Fix:**

- **Keep stock terrain as `WLS` (`dsfworld/gegr.py`, `stages/bake.py`,
  `formats/uid.py`).** Each replaced cell keeps an unmodified copy of its stock
  `VertColourLowPolyTerrrain` submodel(s) under UID prefix `WLS`
  (`0x2D574C53`), alongside the baked upper-Shift submodels (`WLD`,
  `0x2D574C44`) and kept stock sea/trees (~2 MB total).
- **Switch `WLD` vs `WLS` by Shift level with cache invalidation and stock
  lightmap restoration (`src/world_base.inl`,
  `[Quality] HideFarBakeWhereLoaded=1`).** Reads each rendering viewport's own
  player Zap level (`sector + 0x04` / `ShiftRenderCache` key bit 31, populated
  from `ShiftRenderOwner_GetActiveViewportIndexClamped` `0x697CF0` via
  `ShiftRequest_Activate` `0x6B8A75` and `ShiftRequest_StoreActiveRenderConfig`
  `0x6B94B0`) from `EngineSingleton` (`0xFE7228` -> `+0x678` player array,
  stride `0xEE4`, `+0x39C` `PlayerZapState`, `+0x14` current / `+0x18`
  requested), with per-player `g_cell_detail_drawn_at` timestamps and cache
  generations so split-screen viewports operate independently without
  cross-viewport interference. All 8 hook call sites are validated before
  patching and installed atomically (with rollback on any failure).
  - Stock maps incur zero `GEGR` cache evictions in normal modes (`0`/`3`)
    unless debug mode `1`/`2` (`BASE NONE`/`BASE SHELLS`, tracked via
    `g_world_base_debug_used`, e.g. via `F9` / `WorldBaseKey`) was used:
    `GEGR` eviction and `BASE SHIFT` filtering are gated on
    `g_worldlod_map_detected` (set on the first `WLD`/`WLS` submodel seen via
    `g_ModelBoundsTable` `0x113A1F8` or enqueue).
  - Older `worldlod` archives lacking `WLS` are handled per terrain part: while
    driving (`level < 4`), `WLD` is skipped only in `loaded && drawn` cells and
    kept in unloaded distant cells (avoiding terrain holes), with a one-time
    log warning recommending a rebuild.
  - At street level and low Shift (`level < 4`) on current `worldlod` maps:
    - `ProxyEnqueueSubmodel` (`0x6BA880`, callers `0x6BABA6`/`0x6BAC1B`/`0x6BAC70`)
      skips all `WLD` submodels everywhere, and also skips `WLS`
      (`VertColourLowPolyTerrrain`) in `loaded && drawn` cells (where `GEIR`
      already renders the detailed roads and hills, preventing `WLS` from poking
      through under `worldlod`'s expanded `part.box`), keeping untouched stock
      sea/trees in loaded cells and drawing `WLS` + stock sea/trees in unloaded
      distant cells.
    - `ProxyResolveLightmapParamBlock` (`0x6BB1A0` -> `0x6BA750`) restores each
      terrain part's exact stock `part.trailer` (`model + 0x5C`, OR of non-`WLD`
      flags — `0x1` or `0x5`, 0/408 mismatches) on a local copy whenever `WLD`
      is skipped so `WLD`'s `0x02`/`0x08` building-lightmap bits don't bind
      building lightmaps onto `WLS` terrain or stock sea/trees while driving.
    - `ProxyRenderCacheFinalize` (`0x6BB960` -> `0xBB6DA0`) records
      `g_cell_detail_drawn_at[player][cell]` for cached `GEIR` cells
      (`(key & 0xFFFF) != 0xFFFF`, `col < 29`, `row < 64`, `player = key >> 31`)
      only when at least one draw passes Driver.exe's visibility + LOD-mask
      replay check (`0xBB72D0..0xBB72FA` before `DrawQueue_Push` `0xBB7301`);
      uncached `GEIR` draws (`(flag & 0xFF) == 0`, normalizing `flag` to its
      low byte to match `0x6BB1A8`) arm TLS post-enqueue tracking around the
      real `ShiftSector_EmitDrawMetadata` call and stamp in
      `ProxyEmitDrawMetadata` only if `ProxyEnqueueSubmodel` actually forwards
      at least one submodel.
    - `ProxyRenderCacheLookup` (`0x6BB535` -> `0xBB67C0`) evicts `GEGR` keys
      (`(key & 0xFFFF) == 0xFFFF`) via `ShiftRenderCache_EvictEntry`
      (`0xBB68B0`) before lookup while that viewport's player is driving on a
      `worldlod` map so loaded/drawn cell changes take effect immediately.
  - In upper Shift (`level 4-5`), it skips `WLS`, draws all `WLD` submodels +
    stock sea/trees with the full baked `part.trailer`, and caches `GEGR`
    normally (evicting once per mode/player-Shift generation change using a
    Murmur3 `fmix32` hash of the full 32-bit `key` mixed with `cache`).
  - Note on literal load/unload when entering/exiting a car: `dsf_DngcRegionLoader`
    (`Engine+0x20C`, `0x5A5DF0..0x5A61A0`) loads `san_francisco.dngc`'s `GEGR`
    chunk once during city startup (`ShiftTerrainManager_Initialize`). Because
    `GEGR` holds all shared city materials, shaders, textures, building shells,
    and props (~355 MB on disk with `worldlod`), unloading/reloading it on car
    entry/exit is impractical; runtime filtering + stock `part.trailer`
    restoration achieves the same street-level behavior with zero streaming
    stall.
- **Improved `walls.py` (`VERSION = 11`).** Widened `TOLERANCE.angle` to `15°`,
  flagged faces with nearest corner in `[-offset, offset)`, and allowed retries
  from `-2 * offset` (capped at `2 * offset`). Citywide across all 420 baked
  cells, building-vs-shell pairs within 5 cm (`<= 15°`) dropped from 1,285 to
  195 (-85%), straddling pairs from 2,040 to 263 (-87%), and the worst cell
  from 631 (`R_570`) to 15 (`R_443`).

