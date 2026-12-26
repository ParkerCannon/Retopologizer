#pragma once

#include "retopologizer/engines/iremesher_engine.hpp"

namespace retopo {

// Adapter around the pinned AutoRemesher (MIT) field-aligned quad remesher.
class AutoRemesherEngine final : public IRemesherEngine {
public:
    const char* name() const override { return "autoremesher"; }

    RemeshResult run(const Mesh& input, const RemeshParams& params,
        ProgressFn progress = nullptr, void* tag = nullptr) override;
};

} // namespace retopo
