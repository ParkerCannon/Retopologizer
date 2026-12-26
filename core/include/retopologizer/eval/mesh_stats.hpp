#pragma once

#include "retopologizer/mesh.hpp"

#include <cstddef>

namespace retopo {

// Structural quality statistics for a polygon mesh. These are the
// "validity" metrics from the architecture doc: cheap, objective, and
// engine-independent, so they can score any candidate result.
struct MeshStats {
    std::size_t vertices = 0;
    std::size_t faces = 0;
    std::size_t triangles = 0;
    std::size_t quads = 0;
    std::size_t nonQuads = 0; // faces with >= 3 sides that are not quads

    std::size_t outOfRangeIndices = 0; // face corners referencing missing vertices
    std::size_t degenerateFaces = 0;   // fewer than 3 distinct vertex indices
    std::size_t duplicateFaces = 0;    // same vertex set as an earlier face
    std::size_t isolatedVertices = 0;  // vertices referenced by no face

    std::size_t boundaryEdges = 0;    // edges used by exactly one face
    std::size_t nonManifoldEdges = 0; // edges used by three or more faces
    std::size_t boundaryLoops = 0;    // connected boundary components (holes/rims)

    // Manifold edges (shared by exactly two faces) whose two faces traverse the
    // edge in the *same* direction. These are winding/orientation conflicts; a
    // consistently-oriented surface has zero.
    std::size_t orientationConflicts = 0;

    // Coefficient of variation of edge lengths (stddev / mean). Lower is more
    // uniform; a good quad mesh is typically well under ~0.4. Zero when there
    // are no edges.
    double edgeLengthCov = 0.0;

    // Derived flags. "manifold" means no edge is shared by more than two
    // faces. "closed" additionally requires no boundary edges. An open
    // surface (e.g. a plane) is still structurally sound: boundaries are
    // legitimate, only non-manifold/degenerate/duplicate geometry is not.
    bool manifold = false;
    bool closed = false;
    bool structurallySound = false;
    bool consistentlyOriented = false;

    double quadRatio = 0.0; // quads / faces, in [0, 1]
};

// Computes structural statistics. Never throws; tolerates malformed input
// (out-of-range indices are counted and skipped for edge analysis).
MeshStats computeStats(const Mesh& mesh);

} // namespace retopo
