# Retopologizer — Architecture

## Goal

Turn arbitrary triangle/polygon meshes into clean, manifold, quad-dominant topology
locally and deterministically, with a Quad Remesher-style experience. Because no
algorithm is flawless on every mesh, the system's contract is **robustness, not magic**:

- never crash or hang silently;
- always emit a valid mesh or a precise diagnostic;
- preserve silhouette within a tunable tolerance;
- be deterministic (same input + params → same output);
- repair + retry + score, so bad results are caught, not shipped.

## Layers

```
┌───────────────────────────────────────────────────────────────┐
│ app/        Qt 6 GUI: viewport, params, A/B overlay, report   │
├───────────────────────────────────────────────────────────────┤
│ cli/        headless batch + benchmark scorecard runner       │
├───────────────────────────────────────────────────────────────┤
│ core/                                                        │
│   io        import/export (OBJ/PLY/STL/GLB; FBX via Blender)  │
│   repair    weld, degenerates, non-manifold, holes, watertight│
│   engines   IRemesherEngine + adapters (autoremesher/...)     │
│   eval      validity, purity, Hausdorff, uniformity, symmetry │
│   pipeline  diagnose → repair → attempt → score → select      │
│   post      reproject, constrained smooth, attribute transfer │
├───────────────────────────────────────────────────────────────┤
│ third_party/  pinned AutoRemesher 1.2.0 (MIT), libigl, ...    │
└───────────────────────────────────────────────────────────────┘
```

## Engine interface

```cpp
struct RemeshParams {
    int    targetQuads          = 10000;
    double edgeScaling          = 1.0;
    double adaptivity           = 0.0;   // 0 = uniform (default), 1 = curvature-adaptive
    double anisotropy           = 1.0;
    double sharpEdgeDegrees     = 90.0;  // feature preservation angle
    double smoothNormalDegrees  = 0.0;
    ModelType modelType         = ModelType::Organic; // or HardSurface
    bool   quiet                = false; // suppress engine chatter
};

struct RemeshResult {
    Mesh  mesh;
    bool  ok;
    std::string diagnostics;
};

class IRemesherEngine {
public:
    virtual ~IRemesherEngine() = default;
    virtual std::string name() const = 0;
    virtual RemeshResult run(const Mesh& in, const RemeshParams& p) = 0;
};
```

Engine adapters are subprocess-first (crash-isolated, hard timeouts), linkable
in-process later.

## Quality metrics (the "flawless" instrument)

| Group | Metric |
|-------|--------|
| Validity | non-manifold edges, boundary holes/loops, flipped faces (orientation conflicts), degenerate/duplicate faces |
| Purity | all-quad ratio, leftover triangles, irregular-vertex share, valence histogram |
| Uniformity | edge-length coefficient of variation |
| Fidelity | Hausdorff distance both directions, silhouette error |
| Quality | self-intersections |
| Features | sharp-edge angle match, symmetry error |
| Cost | runtime, peak memory, repeat-run hash |

## Test corpus

cube, cylinder, sphere, torus, open plane, creased block, bumpy plane, genus-N,
multi-component, thin shell, non-manifold scan, self-intersecting kitbash, high-poly
sculpt, plus degenerate / duplicate / flipped-normal edge cases.

## Robustness loop

1. Diagnose input class (closed/organic, open, CAD, multi-shell, broken scan).
2. Repair minimally but sufficiently; watertight only when needed.
3. Attempt primary engine with a small symmetric parameter sweep.
4. Validate; on failure, retry alternates (QuadriFlow / Instant Meshes).
5. Select the best score; post-process (reproject, smooth, transfer attributes).
6. Emit a report explaining the choice.

## Input repair

Before any engine attempt the pipeline cleans the input (`repairInput`, on by
default; CLI `--no-repair` disables it). Repair is deliberately conservative —
it fixes structural garbage that makes engines fail but never moves real
geometry:

- **Weld** coincident vertices (tolerance `1e-6 × bbox diagonal`) using a spatial
  hash, merging the duplicated seam vertices exporters create for UV/normal
  splits.
- **Drop degenerate faces** (repeated corners, near-zero area via Newell).
- **Drop duplicate faces** (identical vertex set, order-independent).
- **Drop out-of-range faces** (guards meshes built programmatically; the OBJ
  loader already rejects these at parse time).
- **Fix inconsistent winding** — propagate orientation across shared manifold
  edges and flip the minority per connected component, so the surface has
  coherent normals without inverting the intended global orientation.
- **Compact** vertices that end up unreferenced.

Clean meshes are returned byte-identical (`RepairReport::changed()` is false), so
repair never perturbs a good input. On a deliberately broken cube it welds 18
split verts and removes a degenerate + duplicate face + 2 isolated verts,
turning a 94.4 %-purity result into a clean 100 % one.

Validation now also reports **boundary loops**, **orientation conflicts**, and
**edge-length uniformity** (coefficient of variation), and the pipeline score
rewards coherent orientation and uniform edge lengths while penalizing conflicts
— so a broken candidate is ranked below a clean one even when both have similar
quad counts.

## Update and distribution

The updater is deliberately separate from the remeshing core:

```
app (Check for updates) → UpdateChecker → manifest + archive over HTTPS
        │                                    │
        │  QProcess::startDetached           │ SHA-256 verified download
        ▼                                    ▼
update.ps1 → wait for exit → backup → copy new files → restart
```

The app never mutates its own files while running. It downloads to a per-user
updates folder, verifies the checksum, then starts `update.ps1` detached; that
script waits for the process to exit, snapshots the install, extracts the archive
and restarts the app. Failures restore the snapshot, so a partial copy cannot
brick the install. Only the manifest fetch and archive download use the network,
and only when the user asks.

`scripts/setup.ps1` and `scripts/launch.ps1` keep deployment out of the core:
setup bootstraps an admin-free toolchain (winget for Git/VS, portable
CMake/Ninja/Python, aqt for Qt) and copies the deployed runtime to
`%LOCALAPPDATA%\Retopologizer\app`; the launcher prefers that install, then the
repo build, and offers setup if neither exists.

## Milestones

- **M0** Foundation — repo, toolchain, pinned deps, build script, smoke test. *(done)*
- **M1** Benchmark harness — corpus + metrics + scorecard. *(structural metrics + scorecard done)*
- **M2** Robustness pipeline v1 — repair + AutoRemesher + validate + retry. *(repair + validate + retry/select done)*
- **M3** Multi-engine — QuadriFlow, Instant Meshes, scoring/selection.
- **M4** Desktop GUI v1 — viewport, Remesh It, A/B overlay, export, report. *(done: open/drag-drop, params, repair toggle, background remesh + progress, original/result, save OBJ + report, quality readout, update button)*
- **M5** UX parity — target quads, adaptive size, symmetry, sharp angle, density paint, guides.
- **M6** Post-process — reprojection, attribute transfer, optional bake.
- **M7** Batch/CLI + installer. *(done: batch CLI, one-click setup/launcher, updater + release packaging)*
- **M8** Custom solver track — cross-field → integer param → extraction, benchmarked.

## Legal

Quad Remesher's engine is proprietary and its EULA forbids SDK/automation use; we do
not touch it and only emulate the UX. AutoRemesher (MIT), QuadriFlow (BSD-3) and
Instant Meshes (BSD-3) are safe to ship. QuadWild (GPL-3) is out of scope for now.
