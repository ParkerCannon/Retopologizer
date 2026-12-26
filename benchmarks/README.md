# Benchmarking (M1)

The benchmark harness scores the retopology pipeline against a fixed corpus so
we can detect regressions and compare engines objectively.

## Run it

```powershell
# Generate the procedural corpus (once, or after changing the generator)
powershell -ExecutionPolicy Bypass -File scripts/gen-test-assets.ps1

# Build + run the scorecard
powershell -ExecutionPolicy Bypass -File scripts/run-bench.ps1 -Build

# Try a denser target (target quads = input triangles * ratio)
powershell -ExecutionPolicy Bypass -File scripts/run-bench.ps1 -TargetRatio 0.5
```

Results land in `benchmarks/out/`:

| File | Meaning |
|------|---------|
| `scorecard.txt` | Human-readable table + summary |
| `scorecard.csv` | Machine-readable per-file metrics |
| `meshes/` | Retopologized OBJ for visual inspection |

## Corpus

`scripts/gen-test-assets.ps1` generates deterministic meshes into
`tests/assets/corpus/`:

| Mesh | Class | Why |
|------|-------|-----|
| `cube.obj` | hard-surface | Planar faces, sharp 90° edges |
| `cylinder.obj` | hard-surface | Circular silhouette + caps |
| `cone.obj` | hard-surface | Single singularity at apex |
| `sphere.obj` | organic | Smooth, uniform curvature |
| `torus.obj` | organic | Genus-1 topology |
| `plane.obj` | open | Boundary handling (not watertight) |

## Metrics (current + planned)

Implemented now (see `core/src/eval/mesh_stats.cpp`):

- quad purity (`quads / faces`)
- closed vs. open (boundary edge count, boundary-loop count)
- non-manifold edge count
- orientation conflicts (inconsistent winding across shared edges)
- edge-length coefficient of variation (uniformity)
- degenerate / duplicate faces
- isolated vertices, out-of-range indices
- whether input repair changed anything (`rep` column / `repaired` field)

Planned for the full M1 scorecard:

- Hausdorff distance (both directions) vs. the input surface
- edge-length coefficient of variation (uniformity)
- self-intersection count
- sharp-edge / symmetry preservation error
- runtime and peak memory
- determinism (repeat-run output hash)

## Interpreting results

A result is **valid** when it is manifold, free of degenerate/duplicate faces,
and has no out-of-range indices. Open inputs (e.g. `plane.obj`) are expected to
produce open outputs; that is not a defect.

`target quads` is approximate. AutoRemesher derives an internal target edge
length from the requested count and surface area, so actual output can
undershoot or overshoot, especially at very coarse or very fine densities.
