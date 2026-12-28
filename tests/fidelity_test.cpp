#include "retopologizer/eval/fidelity.hpp"
#include "retopologizer/pipeline/remesh_pipeline.hpp"

#include <cmath>
#include <iostream>

namespace {

int failures = 0;

void expect(bool condition, const char* what)
{
    if (condition)
        return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}

retopo::Mesh makePlane(float z)
{
    retopo::Mesh m;
    m.vertices = { {0,0,z}, {1,0,z}, {1,1,z}, {0,1,z} };
    m.faces = { {0,1,2,3} };
    return m;
}

class IdentityEngine final : public retopo::IRemesherEngine {
public:
    const char* name() const override { return "identity"; }
    retopo::RemeshResult run(const retopo::Mesh& input, const retopo::RemeshParams&,
        retopo::ProgressFn, void*) override
    {
        retopo::RemeshResult r;
        r.ok = true;
        r.mesh = input;
        // perturb a vertex to simulate remesher drift
        if (!r.mesh.vertices.empty())
            r.mesh.vertices[0].z += 0.1;
        return r;
    }
};

} // namespace

int main()
{
    const retopo::Mesh ref = makePlane(0.0f);
    const retopo::Mesh drift = makePlane(0.01f);

    const auto fid = retopo::measureFidelity(ref, drift);
    expect(fid.valid, "fidelity valid");
    expect(fid.maxDistance > 0.009 && fid.maxDistance < 0.011, "max distance close to 0.01");
    expect(fid.meanDistance > 0.009 && fid.meanDistance < 0.011, "mean distance close to 0.01");

    const retopo::Mesh projected = retopo::reprojectToReference(drift, ref);
    const auto fid2 = retopo::measureFidelity(ref, projected);
    expect(fid2.maxDistance < 1e-6, "reprojection removes drift");

    IdentityEngine engine;
    retopo::PipelineOptions options;
    options.params.targetQuads = 1;
    options.allowRetry = false;
    options.repairInput = false;
    options.reprojectToInput = true;
    const auto out = retopo::runPipeline(engine, ref, options);
    expect(out.result.ok, "pipeline ok");
    expect(out.reprojected, "pipeline marked reprojected");
    expect(out.fidelity.valid, "pipeline fidelity present");
    expect(std::abs(out.result.mesh.vertices[0].z) < 1e-6, "pipeline reprojected drift");

    if (failures != 0) {
        std::cerr << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "fidelity tests passed\n";
    return 0;
}
