#include "retopologizer/pipeline/remesh_pipeline.hpp"

#include <iostream>
#include <string>
#include <vector>

namespace {

int failures = 0;

void expect(bool condition, const char* what)
{
    if (condition)
        return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}

retopo::Mesh makeQuadGrid(int nx, int ny)
{
    retopo::Mesh mesh;
    for (int y = 0; y <= ny; ++y) {
        for (int x = 0; x <= nx; ++x) {
            mesh.vertices.push_back({ static_cast<double>(x),
                static_cast<double>(y), 0.0 });
        }
    }
    const auto id = [nx](int x, int y) {
        return static_cast<std::uint32_t>(y * (nx + 1) + x);
    };
    for (int y = 0; y < ny; ++y) {
        for (int x = 0; x < nx; ++x) {
            mesh.faces.push_back({ id(x, y), id(x + 1, y), id(x + 1, y + 1),
                id(x, y + 1) });
        }
    }
    return mesh;
}

class FixedEngine final : public retopo::IRemesherEngine {
public:
    FixedEngine(std::string name, retopo::RemeshResult result)
        : m_name(std::move(name))
        , m_result(std::move(result))
    {
    }

    const char* name() const override { return m_name.c_str(); }

    retopo::RemeshResult run(const retopo::Mesh&, const retopo::RemeshParams&,
        retopo::ProgressFn, void*) override
    {
        ++calls;
        lastParams = lastSeen;
        return m_result;
    }

    // Capture params by running through pipeline; easier to inspect via hook.
    retopo::RemeshResult runCapture(const retopo::Mesh&, const retopo::RemeshParams& params)
    {
        lastSeen = params;
        ++calls;
        return m_result;
    }

    int calls = 0;
    retopo::RemeshParams lastSeen;
    retopo::RemeshParams lastParams;

private:
    std::string m_name;
    retopo::RemeshResult m_result;
};

// A small engine wrapper that records calls and can return different meshes.
class ScriptedEngine final : public retopo::IRemesherEngine {
public:
    explicit ScriptedEngine(std::string name)
        : m_name(std::move(name))
    {
    }

    const char* name() const override { return m_name.c_str(); }

    retopo::RemeshResult run(const retopo::Mesh&, const retopo::RemeshParams& params,
        retopo::ProgressFn, void*) override
    {
        seen.push_back(params);
        if (index < results.size())
            return results[index++];
        return results.empty() ? retopo::RemeshResult {} : results.back();
    }

    std::vector<retopo::RemeshParams> seen;
    std::vector<retopo::RemeshResult> results;
    std::size_t index = 0;

private:
    std::string m_name;
};

retopo::RemeshResult okResult(const retopo::Mesh& mesh)
{
    retopo::RemeshResult r;
    r.ok = true;
    r.mesh = mesh;
    return r;
}

retopo::RemeshResult badResult()
{
    retopo::RemeshResult r;
    r.ok = false;
    r.diagnostics = "boom";
    return r;
}

} // namespace

int main()
{
    const retopo::Mesh input = makeQuadGrid(2, 2);
    const retopo::Mesh good = makeQuadGrid(4, 4);   // 16 quads
    const retopo::Mesh tiny = makeQuadGrid(1, 1);   // 1 quad

    // 1) Fallback to second engine when first fails.
    {
        ScriptedEngine first("first");
        first.results = { badResult() };
        ScriptedEngine second("second");
        second.results = { okResult(good) };

        retopo::PipelineOptions options;
        options.params.targetQuads = 16;
        options.allowRetry = false;
        options.repairInput = false;
        std::vector<retopo::IRemesherEngine*> engines = { &first, &second };
        const auto out = retopo::runPipeline(engines, input, options);

        expect(out.result.ok, "fallback result ok");
        expect(out.engineName == "second", "fallback selected second engine");
        expect(out.usedFallback, "fallback marked used");
        expect(out.attempts == 2, "fallback tried both engines");
        expect(out.result.mesh.quadCount() == 16, "fallback kept second mesh");
    }

    // 2) Do not fall back when first engine produces a usable result.
    {
        ScriptedEngine first("first");
        first.results = { okResult(good) };
        ScriptedEngine second("second");
        second.results = { okResult(tiny) };

        retopo::PipelineOptions options;
        options.params.targetQuads = 16;
        options.allowRetry = false;
        options.repairInput = false;
        std::vector<retopo::IRemesherEngine*> engines = { &first, &second };
        const auto out = retopo::runPipeline(engines, input, options);

        expect(out.engineName == "first", "kept first engine");
        expect(second.seen.empty(), "did not call second engine");
        expect(out.result.mesh.quadCount() == 16, "kept first mesh");
    }

    // 3) Pick the better scoring result across engines when primary is pathological.
    {
        ScriptedEngine first("first");
        first.results = { okResult(tiny) }; // pathological undershoot for target 100
        ScriptedEngine second("second");
        second.results = { okResult(good) };

        retopo::PipelineOptions options;
        options.params.targetQuads = 16;
        options.allowRetry = false;
        options.repairInput = false;
        std::vector<retopo::IRemesherEngine*> engines = { &first, &second };
        const auto out = retopo::runPipeline(engines, input, options);

        expect(out.engineName == "second", "selected better engine");
        expect(out.result.mesh.quadCount() == 16, "selected better mesh");
        expect(out.attempts == 2, "evaluated both engines");
    }

    // 4) Single-engine convenience still works.
    {
        ScriptedEngine only("only");
        only.results = { okResult(good) };
        retopo::PipelineOptions options;
        options.params.targetQuads = 16;
        options.allowRetry = false;
        options.repairInput = false;
        const auto out = retopo::runPipeline(only, input, options);
        expect(out.result.ok, "single-engine ok");
        expect(out.engineName == "only", "single-engine name");
    }

    if (failures != 0) {
        std::cerr << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "pipeline tests passed\n";
    return 0;
}
