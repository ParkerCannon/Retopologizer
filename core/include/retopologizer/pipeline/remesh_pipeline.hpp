#pragma once

#include "retopologizer/engines/iremesher_engine.hpp"
#include "retopologizer/eval/fidelity.hpp"
#include "retopologizer/eval/mesh_stats.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace retopo {

struct PipelineOptions {
    RemeshParams params;

    // Clean the input (weld seam vertices, drop degenerate/duplicate faces)
    // before running the engine. Clean meshes pass through unchanged.
    bool repairInput = true;

    // Project the result back onto the original (repaired) reference surface.
    // This preserves topology while tightening geometric drift from remeshing
    // and smoothing.
    bool reprojectToInput = true;

    // Retry with adjusted parameters when a result is pathological (failed,
    // structurally invalid, or far from the requested density).
    bool allowRetry = true;
    int maxAttempts = 3;

    // A result with fewer than this fraction of the requested quads is
    // considered a pathological undershoot and triggers a retry.
    double minTargetFraction = 0.4;
    // Overshoot beyond this multiple of the requested quads also triggers
    // a retry, but is lower priority than undershoot.
    double maxTargetMultiple = 2.5;
};

struct AttemptInfo {
    int attempt = 0;
    std::string engine;
    RemeshParams params;
    MeshStats stats;
    bool ok = false;
    double score = 0.0;
    std::string note; // why a retry happened / what changed
};

struct PipelineResult {
    RemeshResult result; // geometry of the best attempt
    int attempts = 0;
    bool usedFallback = false;
    bool repaired = false;
    bool reprojected = false;
    double score = 0.0;
    std::string engineName;
    std::string repairSummary; // what input repair changed (empty if clean)
    std::string summary;       // human-readable explanation of the selection
    FidelityStats fidelity;
    std::vector<AttemptInfo> log;
};

// Runs one or more engines, validates and scores each result, retries with a
// safer/adjusted parameter set when allowed, and selects the best attempt.
// Engines are tried in order; later engines are used as fallbacks when the
// best result so far is pathological or missing. Deterministic for a given
// input and options.
PipelineResult runPipeline(const std::vector<IRemesherEngine*>& engines,
    const Mesh& input,
    const PipelineOptions& options,
    ProgressFn progress = nullptr, void* tag = nullptr);

// Convenience for a single engine.
PipelineResult runPipeline(IRemesherEngine& engine, const Mesh& input,
    const PipelineOptions& options,
    ProgressFn progress = nullptr, void* tag = nullptr);

// Quality score in [0, 100]; higher is better. Exposed for tests/inspection.
double scoreResult(const MeshStats& stats, bool ok, int targetQuads);

} // namespace retopo
