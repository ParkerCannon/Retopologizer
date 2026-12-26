# Retopologizer

Local, offline automatic quad retopology for **any** mesh — organic sculpts and
hard-surface parts alike. Standalone Windows desktop app with a Quad Remesher-style
workflow (load → set target quads → **Remesh It**), plus a headless CLI for batches.

> **Status:** M0 foundation, M1 benchmark harness, M2 robustness pipeline
> (validate + retry/select), an M4 desktop GUI, and the M7 installer/updater are
> in place. The desktop app and headless CLI are both usable today.

## Install and launch

Double-click **`install.cmd`** to install prerequisites, the local toolchain, Qt,
the engine sources and the app in one pass (per-user, under
`%LOCALAPPDATA%\Retopologizer`). After that, double-click **`Retopologizer.cmd`**
or the desktop shortcut. See [`docs/updates.md`](docs/updates.md) for the full
install/update guide.

```powershell
# Or from a terminal
powershell -ExecutionPolicy Bypass -File scripts\setup.ps1
powershell -ExecutionPolicy Bypass -File scripts\launch.ps1

# Update later from the app's "Check for updates" button, or publish with:
powershell -ExecutionPolicy Bypass -File scripts\package-release.ps1
```

## What works today

```powershell
# Desktop app (built when Qt is available)
build\bin\Retopologizer.exe
# …or launch with the local Qt runtime on PATH:
powershell -ExecutionPolicy Bypass -File scripts/run-app.ps1 tests\assets\corpus\sphere.obj

# Headless GUI capture + text report (useful for automation/CI)
powershell -ExecutionPolicy Bypass -File scripts/run-app.ps1 -Screenshot shot.png -Report report.txt -Remesh -TargetQuads 5000 meshes\part.obj

# Headless CLI: remesh a single mesh (quads preserved)
build\bin\retopologizer-cli.exe -i tests\assets\corpus\sphere.obj -o out.obj --target-quads 2000

# Hard-surface tuning + a quality report
build\bin\retopologizer-cli.exe -i part.obj -o part_retopo.obj --target-quads 5000 --hard-surface --report report.txt

# Batch scorecard over a directory of .obj files
build\bin\retopologizer-cli.exe --input-dir tests\assets\corpus --out-dir out --csv scorecard.csv
```

The CLI prints, for each result, quad purity and whether the mesh is closed,
manifold, and structurally valid. See [`benchmarks/README.md`](benchmarks/README.md).

The desktop app supports open/save OBJ, **drag-and-drop**, target-quads and
model-type controls, adaptivity/anisotropy/sharp-edge tuning, a **Clean input**
(repair) toggle, background remeshing with a progress indicator, an
original/result view toggle, **Save report…** (text quality report), and
**Check for updates** (versioned release feed; verified download + self-update).

The GUI can also run headless for verification/screenshots, optionally writing a report:

```powershell
powershell -ExecutionPolicy Bypass -File scripts/run-app.ps1 -Screenshot shot.png -Remesh tests\assets\corpus\sphere.obj
powershell -ExecutionPolicy Bypass -File scripts/run-app.ps1 -Screenshot shot.png -Report report.txt -Remesh -TargetQuads 5000 tests\assets\corpus\sphere.obj
```

## Design in one paragraph

No single quad-remeshing algorithm is flawless, so Retopologizer never pretends to be:
it **repairs** the input, runs the best available engine(s), **scores** every result with
objective metrics, retries/falls back when a result is bad, and **reports** what it did.
The robustness layer is the product. The wrapped engines are the baseline we must beat.

## Engines

| Engine  | License | Role |
|---------|---------|------|
| AutoRemesher 1.2.0 | MIT | Primary quad engine (forked core) |
| QuadriFlow | BSD-3 | Fallback / alternate (planned) |
| Instant Meshes | BSD-3 | Fast fallback (planned) |

QuadWild (GPL-3) is intentionally out of scope for now to keep licensing clean.

## Architecture

See [`docs/architecture.md`](docs/architecture.md). Short version:

```
io → repair → engines (attempt) → eval (score) → pipeline (select) → post → export
```

## Prerequisites

- Windows 10/11 x64
- Visual Studio 2022 with **Desktop development with C++** (setup can install
  this via winget)
- Git (setup can install this via winget)
- CMake and Ninja (installed locally by the bootstrap script)
- Qt 6.5.3 (`msvc2019_64`) — only needed for the desktop GUI, not the CLI

`scripts/setup.ps1` / `install.cmd` performs all of the below automatically.

## Getting started (manual steps)

```powershell
# 1. Local toolchain (CMake, Ninja) and Qt 6.5.3 via aqtinstall
powershell -ExecutionPolicy Bypass -File scripts/bootstrap-toolchain.ps1
powershell -ExecutionPolicy Bypass -File scripts/bootstrap-qt.ps1

# 2. Pinned third-party sources (AutoRemesher 1.2.0)
powershell -ExecutionPolicy Bypass -File scripts/fetch-deps.ps1

# 3. Configure + build (uses the VS 2022 dev environment; also builds tests).
#    Qt is detected via qt.json; the app's Qt runtime is deployed next to the exe.
powershell -ExecutionPolicy Bypass -File scripts/build.ps1

# 4. Launch the desktop app (double-click build\bin\Retopologizer.exe also works)
build\bin\Retopologizer.exe

# 5. Run unit tests and the benchmark scorecard
build\bin\retopologizer_tests.exe
powershell -ExecutionPolicy Bypass -File scripts/run-bench.ps1
```

### Notes on parameters

- `--adaptivity 0` (default) keeps output density uniform and predictable.
  Higher values enable curvature-adaptive density but can severely under-produce
  at low target counts (an AutoRemesher behavior the pipeline will guard against).
- `--target-quads` is approximate: the engine derives an internal edge length from
  the requested count and surface area.
- Input repair is on by default: coincident (split-seam) vertices are welded,
  degenerate/duplicate/invalid faces are dropped, and inconsistent winding is
  fixed before remeshing. Clean meshes pass through untouched. Use `--no-repair`
  to disable it, and `--no-retry` to disable automatic retry on pathological
  results.

## License

MIT. See [`LICENSE`](LICENSE) and [`NOTICE`](NOTICE). AutoRemesher is MIT-licensed;
its copyright notice is preserved.
