#pragma once

#include "retopologizer/engines/iremesher_engine.hpp"

#include <string>
#include <vector>

namespace retopo {

// Runs an external remesher as a subprocess (crash-isolated, engine-agnostic).
//
// The command template is a list of argv tokens. Supported placeholders:
//   {input}       path to a temporary input OBJ
//   {output}      path where the engine must write an OBJ
//   {quads}       target quad count
//   {triangles}   target quad count * 2
//   {scale}       edge scaling
//   {adaptivity}  adaptivity [0..1]
//
// Example (Instant Meshes-style):
//   exe = InstantMeshes.exe
//   args = {"-o","{output}","-f","{quads}","-D","{input}"}
//
// The engine writes the input mesh to a temp OBJ, invokes the command, then
// loads the output OBJ. Non-zero exit or a missing/invalid output is reported
// as a failed RemeshResult (never throws).
class ExternalCommandEngine final : public IRemesherEngine {
public:
    ExternalCommandEngine(std::string name, std::string executable,
        std::vector<std::string> argsTemplate);

    const char* name() const override;
    RemeshResult run(const Mesh& input, const RemeshParams& params,
        ProgressFn progress = nullptr, void* tag = nullptr) override;

    const std::string& executable() const { return m_executable; }

private:
    std::string m_name;
    std::string m_executable;
    std::vector<std::string> m_argsTemplate;
};

// A reasonable default argv template for Instant Meshes builds that support the
// common CLI (-o output, -f faces, -D dominant, input last).
std::vector<std::string> instantMeshesDefaultArgs();

// Locates an executable by explicit path, then next to the running program,
// then on PATH. Returns empty string when not found.
std::string findEngineExecutable(const std::string& explicitPath,
    const std::vector<std::string>& names);

} // namespace retopo
