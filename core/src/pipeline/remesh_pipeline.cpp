#include "retopologizer/pipeline/remesh_pipeline.hpp"

#include "retopologizer/repair/mesh_repair.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace retopo {
namespace {

bool nearlyEqual(double a, double b)
{
    return std::abs(a - b) <= 1e-9;
}

bool sameParams(const RemeshParams& a, const RemeshParams& b)
{
    return a.targetQuads == b.targetQuads
        && nearlyEqual(a.edgeScaling, b.edgeScaling)
        && nearlyEqual(a.adaptivity, b.adaptivity)
        && nearlyEqual(a.anisotropy, b.anisotropy)
        && nearlyEqual(a.sharpEdgeDegrees, b.sharpEdgeDegrees)
        && nearlyEqual(a.smoothNormalDegrees, b.smoothNormalDegrees)
        && a.modelType == b.modelType;
}

// True when a result is bad enough that another attempt is likely to help:
// failed, structurally broken, or far from the requested density.
bool isPathological(const RemeshResult& result, const MeshStats& stats,
    int targetQuads, const PipelineOptions& options)
{
    if (!result.ok)
        return true;
    if (!stats.structurallySound)
        return true;
    if (targetQuads > 0) {
        if (stats.quads < targetQuads * options.minTargetFraction)
            return true;
        if (stats.quads > targetQuads * options.maxTargetMultiple)
            return true;
    }
    return false;
}

// Builds a safer/adjusted parameter set for the next attempt.
//   1. If adaptive density was requested, first fall back to uniform density,
//      which is far more stable at low target counts.
//   2. Otherwise nudge the edge scale toward the requested density.
RemeshParams makeFallback(const RemeshParams& p, const MeshStats& stats, int targetQuads)
{
    RemeshParams q = p;

    if (q.adaptivity > 0.0) {
        q.adaptivity = 0.0;
        return q;
    }

    if (targetQuads > 0) {
        double factor = 1.0;
        if (stats.quads > 0) {
            // quads ~ 1 / edgeLength^2, so edge scale moves with sqrt(quads/target).
            factor = std::sqrt(static_cast<double>(stats.quads)
                / static_cast<double>(targetQuads));
        } else {
            factor = 0.7; // no output at all: push denser
        }
        factor = std::clamp(factor, 0.5, 1.5);
        q.edgeScaling = std::clamp(p.edgeScaling * factor, 0.25, 4.0);
    }

    return q;
}

std::string describeRetry(const RemeshParams& from, const RemeshParams& to,
    const MeshStats& stats, int targetQuads)
{
    std::ostringstream s;
    if (from.adaptivity > 0.0 && to.adaptivity == 0.0) {
        s << "falling back to uniform density (adaptivity 0)";
    } else {
        s << "adjusting edge scale " << std::fixed << std::setprecision(2)
          << from.edgeScaling << " -> " << to.edgeScaling;
    }
    s << "; previous " << stats.quads << " quads vs target " << targetQuads;
    return s.str();
}

} // namespace

double scoreResult(const MeshStats& stats, bool ok, int targetQuads)
{
    if (!ok)
        return 0.0;

    double score = 0.0;
    score += stats.quadRatio * 35.0; // quad purity

    if (stats.manifold)
        score += 10.0;
    if (stats.structurallySound)
        score += 10.0;
    if (stats.closed)
        score += 5.0;
    if (stats.consistentlyOriented)
        score += 5.0;

    score -= std::min(10.0, static_cast<double>(stats.orientationConflicts) * 3.0);
    score -= std::min(10.0, static_cast<double>(stats.nonManifoldEdges) * 5.0);
    score -= std::min(10.0, static_cast<double>(stats.degenerateFaces) * 5.0);
    score -= std::min(10.0, static_cast<double>(stats.duplicateFaces) * 5.0);

    // Edge-length uniformity: well-shaped quad meshes have low variation.
    score += 10.0
        * (1.0 - std::clamp(stats.edgeLengthCov / 0.6, 0.0, 1.0));

    if (targetQuads > 0) {
        const double ratio = static_cast<double>(stats.quads)
            / static_cast<double>(targetQuads);
        const double closeness = 1.0 - std::min(1.0, std::abs(ratio - 1.0));
        score += 25.0 * closeness;
    } else {
        score += 25.0;
    }

    return std::clamp(score, 0.0, 100.0);
}

PipelineResult runPipeline(const std::vector<IRemesherEngine*>& engines,
    const Mesh& input,
    const PipelineOptions& options,
    ProgressFn progress, void* tag)
{
    PipelineResult out;

    // Repair the input once, before any attempts. Clean meshes are untouched.
    Mesh working = input;
    if (options.repairInput) {
        RepairReport report;
        working = repairMesh(input, RepairOptions {}, &report);
        out.repaired = report.changed();
        out.repairSummary = report.summary();
    }

    const int maxAttempts = std::max(1, options.maxAttempts);
    double bestScore = -1.0;
    int bestAttempt = -1;
    bool haveUsable = false;

    for (std::size_t engineIndex = 0; engineIndex < engines.size(); ++engineIndex) {
        IRemesherEngine* engine = engines[engineIndex];
        if (!engine)
            continue;

        // If we already have a non-pathological result, don't spend time on
        // later fallback engines.
        if (engineIndex > 0 && haveUsable)
            break;
        if (engineIndex > 0 && !out.log.empty())
            out.usedFallback = true;

        RemeshParams current = options.params;
        for (int attempt = 1; attempt <= maxAttempts; ++attempt) {
            RemeshResult result = engine->run(working, current, progress, tag);

            AttemptInfo info;
            info.attempt = static_cast<int>(out.log.size()) + 1;
            info.engine = engine->name() ? engine->name() : "";
            info.params = current;
            info.ok = result.ok;
            if (result.ok)
                info.stats = computeStats(result.mesh);
            info.score = scoreResult(info.stats, result.ok, current.targetQuads);

            const bool pathological = isPathological(
                result, info.stats, current.targetQuads, options);

            out.log.push_back(info);
            out.attempts = static_cast<int>(out.log.size());

            if (info.score > bestScore) {
                bestScore = info.score;
                bestAttempt = info.attempt;
                out.result = result;
                out.score = info.score;
                out.engineName = info.engine;
            }

            if (!pathological)
                haveUsable = true;

            if (!options.allowRetry || attempt >= maxAttempts)
                break;
            if (!pathological)
                break;

            RemeshParams next = makeFallback(current, info.stats, current.targetQuads);
            if (sameParams(next, current))
                break;

            out.log.back().note = describeRetry(current, next, info.stats, current.targetQuads);
            out.usedFallback = true;
            current = next;
        }
    }

    if (out.result.ok && !out.result.mesh.empty()) {
        if (options.reprojectToInput) {
            out.result.mesh = reprojectToReference(out.result.mesh, working);
            out.reprojected = true;
        }
        out.fidelity = measureFidelity(working, out.result.mesh);
    }

    std::ostringstream summary;
    if (!out.repairSummary.empty())
        summary << out.repairSummary << "\n";
    if (bestAttempt <= 0) {
        summary << "no remeshing engine produced a result";
    } else {
        summary << "selected attempt " << bestAttempt << "/" << out.attempts
                << " (" << out.engineName << ") with score " << std::fixed
                << std::setprecision(1) << out.score;
    }
    if (out.usedFallback)
        summary << " (fallback/retry)";
    if (out.reprojected)
        summary << ", reprojected";
    if (out.fidelity.valid) {
        summary << "\n  fidelity: max " << std::setprecision(6) << out.fidelity.maxDistance
                << " (ratio " << std::setprecision(4) << out.fidelity.maxDistanceRatio
                << "), mean " << std::setprecision(6) << out.fidelity.meanDistance
                << ", ref->out max " << out.fidelity.maxDistanceToCandidate;
    }
    for (const auto& entry : out.log) {
        if (!entry.note.empty())
            summary << "\n  attempt " << entry.attempt << " [" << entry.engine
                    << "]: " << entry.note;
        else if (!entry.ok)
            summary << "\n  attempt " << entry.attempt << " [" << entry.engine
                    << "]: failed";
    }
    out.summary = summary.str();

    return out;
}

PipelineResult runPipeline(IRemesherEngine& engine, const Mesh& input,
    const PipelineOptions& options,
    ProgressFn progress, void* tag)
{
    std::vector<IRemesherEngine*> engines = { &engine };
    return runPipeline(engines, input, options, progress, tag);
}

} // namespace retopo
