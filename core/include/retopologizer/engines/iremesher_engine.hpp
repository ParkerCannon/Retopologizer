#pragma once

#include "retopologizer/mesh.hpp"

#include <string>

namespace retopo {

enum class ModelType {
    Organic,
    HardSurface,
};

struct RemeshParams {
    int targetQuads = 10000;
    double edgeScaling = 1.0;

    // Curvature-adaptive density in [0, 1]. Default 0 (uniform) because
    // AutoRemesher's 1.0 setting severely under-produces at low target
    // counts. Users can opt into adaptivity for dense, curvature-aware
    // output; the pipeline guards against pathological results.
    double adaptivity = 0.0;

    double anisotropy = 1.0;
    double sharpEdgeDegrees = 90.0;
    double smoothNormalDegrees = 0.0;
    ModelType modelType = ModelType::Organic;

    // When true, the adapter suppresses engine chatter (stderr/stdout).
    // The captured text is still available via RemeshResult::diagnostics.
    bool quiet = false;
};

// Progress callback, invoked from worker threads. Must be thread-safe.
using ProgressFn = void (*)(void* tag, float progress, const char* status);

struct RemeshResult {
    bool ok = false;
    Mesh mesh;
    std::string diagnostics;
};

class IRemesherEngine {
public:
    virtual ~IRemesherEngine() = default;
    virtual const char* name() const = 0;
    virtual RemeshResult run(const Mesh& input, const RemeshParams& params,
        ProgressFn progress = nullptr, void* tag = nullptr) = 0;
};

} // namespace retopo
