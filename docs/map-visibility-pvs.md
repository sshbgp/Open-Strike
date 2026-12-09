# Map Visibility, Compiled PVS, and Renderer Occlusion Design

This document evaluates Open-Strike's current collision, visibility, and culling systems and defines the future-compatible compiled Potentially Visible Set (PVS) and renderer occlusion architecture.

The design preserves the currently shipping BVH, snapshot visibility, and frustum culling paths until equivalence tests and benchmarks verify every optimization.

## 1. Current System Evaluation

### 1.1 Collision and Wall Line-of-Sight BVHs
- **Physics collision (`engine/collision/aabb_bvh.h`, `engine/collision/collision.cpp`)**: `CollisionWorld` builds separate static `AabbBvh` trees for axis-aligned boxes (`box_bvh_`), slopes (`slope_bvh_`), and convex brushes (`convex_bvh_`), while retaining a small dynamic tail (`boxes_` appended per tick for temporary player hulls via `truncate_boxes`).
- **Combat & snapshot visibility (`engine/weapons/combat.cpp`, `server/simulation/game_server.cpp`)**: `segment_blocked` and `resolve_shot` traverse `WallBvh` (built once at server startup from `config_.combat_walls`), plus stack-allocated active smoke sphere checks in `bot_can_see` before any wall ray queries.
- **Performance**: On a 2,000-wall fully occluded 5v5 benchmark (`GameServerPerf.TenPlayerOccludedMapTickCost`), building all 10 recipients' visibility-filtered snapshots (up to 11 line-of-sight rays per occluded opponent pair) measures ~38.4 µs per tick (`p99` 70.2 µs total tick cost against the 7,812.5 µs 128 Hz budget).

### 1.2 Compiled Map Binary (`game/maps/bsp.cpp`, `docs/map-format.md`)
- `OSBSP1` (`version = 1`) stores the raw `.wmap` JSON payload, FNV-1a checksums, and a 24-byte-per-node spatial brush-centre binary tree (`BuildNode` + `brush_order`).
- **Gap**: `OSBSP1` v1 is a brush spatial index, **not** an empty-space leaf/portal decomposition and carries no cluster PVS matrix. At runtime, clients and servers reload the `.wmap` brush JSON directly.

### 1.3 Client Renderer Culling (`engine/renderer/frustum.h`, `engine/renderer/d3d11_renderer.cpp`)
- World geometry is batched into chunks; the camera pass runs 6-plane AABB frustum culling via `aabb_in_frustum(current_view_proj, chunk.bounds_min, chunk.bounds_max)`.
- **Gap**:
  - Frustum culling alone draws occluded rooms, corridor props, and closed sites behind solid architecture if their AABB intersects the camera frustum.
  - The shadow pass (`d3d11_renderer.cpp`) draws every chunk without frustum or cluster culling (intentionally preserving out-of-frustum shadow casters, at the cost of redundant draw calls on large competitive maps).

## 2. Target Architecture: OSBSP1 v2 Clusters, Portals, and Compiled PVS

All map geometry stays rooted in `.wmap` / Wrench authoring. Compiled visibility is baked as optional backward-compatible sections in `OSBSP1` (`version = 2`), with runtime gracefully falling back to the full `WallBvh` / `aabb_in_frustum` path whenever PVS data is absent or unbuilt.

```
[Authoring .wmap]
       │
       ▼  (Wrench / map_compiler)
[OSBSP1 v2 Binary]
  ├── Legacy Tree (brushes)          ──► Physics CollisionWorld AabbBvh
  └── PVS Lump (v2)
        ├── Portal / BSP Clusters    ──► Fast point -> cluster_id lookup
        ├── Static WallBvh Occluders ──► Server WallBvh
        ├── Compressed PVS Bitset    ──► O(1) cluster[A][B] broad-phase reject
        └── Cluster -> Render Chunks ──► D3D11 Client cluster culling
```

### 2.1 Binary Lump Layout (OSBSP1 v2 Extension)
Keep all existing v1 header fields and checksums untouched; append a tagged PVS directory when `version >= 2`:

| Field | Type | Description |
|---|---|---|
| `cluster_count` | `uint32_t` | Number of convex empty-space visibility clusters (`<= 4096`) |
| `node_count` | `uint32_t` | Half-space BSP decision nodes mapping `(x, y, z) -> cluster_id` (or `0xFFFFFFFF` if solid) |
| `pvs_stride_bytes` | `uint32_t` | `ceil(cluster_count / 64) * 8` bytes per cluster row (word-aligned bitset) |
| `pvs_bitset` | `uint8_t[]` | Uncompressed or LZ4/RLE-compressed bit matrix (`cluster_count * pvs_stride_bytes`) |
| `cluster_chunk_offsets` | `uint32_t[]` |CSR offset array mapping `cluster_id` to visible renderer chunk indices |

### 2.2 Compile-Time PVS Generation Pipeline
1. **Structural Brush Filter**: Exclude non-occluding detail geometry (trim, crates, grates, translucent surfaces, displacements) from portal generation so structural hulls form airtight watertight cells.
2. **Axial / Arbitrary Portal Split**: Partition structural empty space into convex leaves, build inter-leaf portals (`Portal{front_leaf, back_leaf, winding}`), and merge leaves that share open collinear doorways into coarse **clusters** (`kMaxClusterExtent` ~ 512–1024 units) to cap `cluster_count` on competitive maps (`< 1500` clusters).
3. **Conservative Exact-Clipped Portal Flow**: Perform recursive portal-clipping flood fill across visible cluster pairs (2D/3D anti-penumbra clipping, never sampling center-to-center rays alone so angled corridor peeks cannot false-negative).
4. **Verification Invariant**: Every conservative visible cluster pair derived by exact anti-penumbra portal flow is a strict superset of any legal eye-to-hitbox sightline (`P_eye in cluster_A`, `P_target in cluster_B`).

## 3. Server and Client Runtime Integration

### 3.1 Authoritative Server (`server/simulation/game_server.cpp`)
Inside `build_snapshot_for_recipient(...)`:
1. Look up `recipient_cluster = map_pvs.cluster_at(recipient_eye)` once per recipient tick (`O(tree_depth)` ~10 scalar comparisons).
2. For each opponent `other`:
   - Determine `other_clusters` overlapped by `other`'s full standing/crouching bounding hull (not just center point, preventing edge-of-portal pop-in).
   - **PVS Broad-Phase**: If `!(pvs[recipient_cluster] & other_clusters)`, skip all 11 `WallBvh` raycasts immediately and fall back straight to the distance/audio gate!
   - **WallBvh Narrow-Phase**: When PVS marks the pair potentially visible, run the exact existing 11-sample `segment_blocked(..., combat_wall_bvh_)` + dynamic smoke check.
   - Because PVS never filters out a reachable sightline, server anti-wallhack fidelity remains **100% identical** while scaling `O(players^2)` snapshot checks on large 32-player / dense-map servers to `O(1)` bit tests for cross-map pairs.

### 3.2 Client Renderer (`engine/renderer/d3d11_renderer.cpp`)
1. **CPU Broad-Phase**: Resolve `camera_cluster = map_pvs.cluster_at(camera_pos)` once per view. Before testing `aabb_in_frustum`, reject chunks whose structural `cluster_mask` does not intersect `pvs[camera_cluster]`. Fallback when `camera_cluster == kInvalidCluster` (e.g., noclip outside map): draw all frustum-passing chunks.
2. **GPU Hierarchical Z-Buffer (Hi-Z) Occlusion (Optional Tier 2)**:
   - For dynamic props, player hulls, smoke-adjacent cover, and shadow-receiver chunks that share a large open cluster (e.g., mid yard / bombsite), generate a min-depth mip chain from the previous frame's depth buffer after pre-pass / static opaque structural geometry.
   - Cull dynamic instances against the reprojected previous-frame Hi-Z pyramid on CPU or compute indirect draw args on GPU, clamping against camera angular velocity so fast flicks cannot false-cull.
3. **Shadow Map Bounds**: Keep separate caster lists or light-frustum cascade tests (`CSM`) rather than blindly culling shadow chunks by camera PVS so off-screen geometry inside `sun_direction` corridors continues casting shadows into the player's view.

## 4. Rollout & Equivalence Verification Plan

Do **not** enable cluster PVS culling by default until all four verification gates pass:
1. **Anti-Wallhack Equivalence Test**: Random/grid-sample 100,000 `(eye, target_hitbox)` pairs across compiled maps and assert: if `WallBvh` reports line-of-sight unblocked, then `pvs_visible(cluster(eye), clusters(target_hull)) == true` with **zero false negatives**.
2. **Renderer Pixel-Equivalence Check**: Compare `--benchmark --screenshot` RGBA8 captures on `default.wmap` and full competitive maps with `r_pvs 0` vs `r_pvs 1` from multiple camera angles; assert `0` missing visible world triangles.
3. **Graceful Uncompiled Fallback**: Verify maps without a PVS lump (`OSBSP1` v1 or uncompiled `.wmap`) run cleanly through the existing `WallBvh` + `aabb_in_frustum` pipeline.
4. **Before/After Benchmarks**: Measure `TenPlayerOccludedMapTickCost` and D3D11 draw-call/frame-time reductions in `docs/performance.md` before retiring any fallback path.
