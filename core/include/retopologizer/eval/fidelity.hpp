#pragma once

#include "retopologizer/mesh.hpp"

#include <cstddef>

namespace retopo {

struct FidelityStats {
    // Distance from candidate vertices to the reference surface.
    double maxDistance = 0.0;
    double meanDistance = 0.0;
    double rmsDistance = 0.0;

    // Distance from reference vertices to the candidate surface (catches
    // missing coverage / collapse).
    double maxDistanceToCandidate = 0.0;
    double meanDistanceToCandidate = 0.0;

    double bboxDiagonal = 0.0;
    double maxDistanceRatio = 0.0; // maxDistance / bboxDiagonal

    std::size_t samples = 0;
    bool valid = false;
};

// Measures geometric drift between a remeshed candidate and the original
// reference surface. Distances are absolute units; ratio is normalized by the
// reference bbox diagonal (0 when degenerate).
FidelityStats measureFidelity(const Mesh& reference, const Mesh& candidate);

// Projects each mesh vertex to the nearest point on the reference surface.
// This preserves topology while pulling geometry back onto the original shape.
Mesh reprojectToReference(const Mesh& mesh, const Mesh& reference);

} // namespace retopo
