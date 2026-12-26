#include "retopologizer/engines/autoremesher_engine.hpp"

#include <AutoRemesher/AutoRemesher>

#include <chrono>
#include <iostream>
#include <memory>
#include <sstream>
#include <streambuf>
#include <vector>

namespace retopo {
namespace {

// Swallows engine output while active. The AutoRemesher core writes progress
// directly to std::cerr/std::cout, which would otherwise leak past our own
// progress gating. The redirect is installed before remesh() and removed
// after it returns, so no worker thread races on the stream buffer.
class NullStreambuf final : public std::streambuf {
protected:
    int overflow(int c) override { return c; }
};

class ScopedStreamSilencer {
public:
    ScopedStreamSilencer()
        : m_cerrBuf(std::cerr.rdbuf(&m_null))
        , m_coutBuf(std::cout.rdbuf(&m_null))
    {
    }

    ~ScopedStreamSilencer()
    {
        std::cerr.rdbuf(m_cerrBuf);
        std::cout.rdbuf(m_coutBuf);
    }

    ScopedStreamSilencer(const ScopedStreamSilencer&) = delete;
    ScopedStreamSilencer& operator=(const ScopedStreamSilencer&) = delete;

private:
    NullStreambuf m_null;
    std::streambuf* m_cerrBuf = nullptr;
    std::streambuf* m_coutBuf = nullptr;
};

} // namespace

RemeshResult AutoRemesherEngine::run(const Mesh& input, const RemeshParams& params,
    ProgressFn progress, void* tag)
{
    RemeshResult result;

    if (input.vertices.empty() || input.faces.empty()) {
        result.diagnostics = "empty input mesh\n";
        return result;
    }

    std::vector<AutoRemesher::Vector3> vertices;
    vertices.reserve(input.vertices.size());
    for (const auto& v : input.vertices)
        vertices.emplace_back(v.x, v.y, v.z);

    // The engine consumes triangles; fan-triangulate polygons.
    std::vector<std::vector<std::size_t>> triangles;
    for (const auto& f : input.faces) {
        if (f.size() < 3)
            continue;
        for (std::size_t i = 1; i + 1 < f.size(); ++i)
            triangles.push_back({ f[0], f[i], f[i + 1] });
    }

    if (triangles.empty()) {
        result.diagnostics = "no triangles after triangulation\n";
        return result;
    }

    AutoRemesher::AutoRemesher remesher(vertices, triangles);

    if (params.targetQuads > 0)
        remesher.setTargetTriangleCount(static_cast<std::size_t>(params.targetQuads) * 2);
    if (params.edgeScaling > 0.0)
        remesher.setScaling(params.edgeScaling);

    remesher.setModelType(params.modelType == ModelType::HardSurface
            ? AutoRemesher::ModelType::HardSurface
            : AutoRemesher::ModelType::Organic);
    remesher.setGradientAdaptivity(params.adaptivity);
    remesher.setAnisotropy(params.anisotropy);
    remesher.setSharpEdgeDegrees(params.sharpEdgeDegrees);
    remesher.setSmoothNormalDegrees(params.smoothNormalDegrees);

    if (progress) {
        remesher.setTag(tag);
        remesher.setProgressHandler(progress);
    }

    bool ok = false;
    double seconds = 0.0;
    {
        // Keep the engine quiet unless the caller opted into its chatter.
        std::unique_ptr<ScopedStreamSilencer> silencer;
        if (params.quiet)
            silencer = std::make_unique<ScopedStreamSilencer>();

        const auto started = std::chrono::steady_clock::now();
        ok = remesher.remesh();
        const auto finished = std::chrono::steady_clock::now();
        seconds = std::chrono::duration<double>(finished - started).count();
    }

    std::ostringstream diag;
    diag << "engine=autoremesher\n";
    diag << "elapsed_seconds=" << seconds << '\n';
    for (const auto& line : remesher.phaseReport())
        diag << line << '\n';

    if (!ok) {
        result.diagnostics = diag.str() + "remesh() returned false\n";
        return result;
    }

    const auto& outVertices = remesher.remeshedVertices();
    const auto& outQuads = remesher.remeshedQuads();
    if (outVertices.empty() || outQuads.empty()) {
        result.diagnostics = diag.str() + "engine produced no output geometry\n";
        return result;
    }

    result.mesh.vertices.reserve(outVertices.size());
    for (const auto& v : outVertices)
        result.mesh.vertices.push_back({ v.x(), v.y(), v.z() });

    result.mesh.faces.reserve(outQuads.size());
    for (const auto& f : outQuads)
        result.mesh.faces.push_back(f);

    result.ok = true;
    result.diagnostics = diag.str();
    return result;
}

} // namespace retopo
