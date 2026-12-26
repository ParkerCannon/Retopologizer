#pragma once

#include "retopologizer/mesh.hpp"

#include <cstddef>
#include <string>

namespace retopo {

// Options controlling how aggressively the input is cleaned before remeshing.
// Repair is intentionally conservative: it fixes structural garbage that makes
// engines fail, but never moves real geometry (welding only merges vertices
// that are already within tolerance of each other).
struct RepairOptions {
    // Relative weld tolerance as a fraction of the mesh bounding-box diagonal.
    // 0 disables welding entirely. ~1e-6 merges duplicate seam vertices that
    // exporters split for UVs/normals while leaving real detail untouched.
    double weldTolerance = 1e-6;

    bool removeDegenerateFaces = true; // repeated corners / near-zero area
    bool removeDuplicateFaces = true;  // same vertex set as an earlier face
    bool removeIsolatedVertices = true;
    bool orientFaces = true; // make winding consistent across shared edges
};

// What repair actually did. All counts are zero for an already-clean mesh.
struct RepairReport {
    std::size_t inputVertices = 0;
    std::size_t inputFaces = 0;
    std::size_t weldedVertices = 0;          // duplicates merged away
    std::size_t removedDegenerateFaces = 0;  // collinear / repeated corners
    std::size_t removedDuplicateFaces = 0;   // same vertex set
    std::size_t removedInvalidFaces = 0;     // out-of-range indices
    std::size_t removedIsolatedVertices = 0; // unreferenced after cleanup
    std::size_t flippedFaces = 0;            // winding reversed for consistency
    std::size_t outputVertices = 0;
    std::size_t outputFaces = 0;

    bool changed() const
    {
        return weldedVertices > 0 || removedDegenerateFaces > 0
            || removedDuplicateFaces > 0 || removedInvalidFaces > 0
            || removedIsolatedVertices > 0 || flippedFaces > 0;
    }

    // Human-readable one-line description (empty when nothing changed).
    std::string summary() const;
};

// Returns a cleaned copy of `input`. Never throws. When nothing needs fixing
// the input is returned unchanged (and `report->changed()` is false), so clean
// meshes keep their exact vertex/index layout.
Mesh repairMesh(const Mesh& input, const RepairOptions& options = {},
    RepairReport* report = nullptr);

} // namespace retopo
