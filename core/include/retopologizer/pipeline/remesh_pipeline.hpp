#pragma once

#include "retopologizer/engines/iremesher_engine.hpp"
#include "retopologizer/eval/mesh_stats.hpp"

#include <string>
#include <vector>

namespace retopo {

struct PipelineOptions {
    RemeshParams params;

    // Clean the input (weld seam vertices, drop degenerate/duplicate faces)
    // before running the engine. Clean meshes pass through unchanged.
    bool repairInput = true;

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
    double score = 0.0;
    std::string repairSummary; // what input repair changed (empty if clean)
    std::string summary;       // human-readable explanation of the selection
    std::vector<AttemptInfo> log;
};

// Runs the engine, validates and scores the result, and (when allowed)
// retries with a safer/adjusted parameter set before selecting the best
// attempt. Deterministic for a given input and options.
PipelineResult runPipeline(IRemesherEngine& engine, const Mesh& input,
    const PipelineOptions& options,
    ProgressFn progress = nullptr, void* tag = nullptr);

// Quality score in [0, 100]; higher is better. Exposed for tests/inspection.
double scoreResult(const MeshStats& stats, bool ok, int targetQuads);

} // namespace retopo
