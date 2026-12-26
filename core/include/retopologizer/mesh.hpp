#pragma once

#include <cstddef>
#include <vector>

namespace retopo {

struct Vec3 {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

// A polygon mesh. Faces may be triangles, quads, or n-gons.
struct Mesh {
    std::vector<Vec3> vertices;
    std::vector<std::vector<std::size_t>> faces;

    bool empty() const { return vertices.empty() || faces.empty(); }

    std::size_t faceCount() const { return faces.size(); }

    std::size_t triangleCount() const
    {
        std::size_t n = 0;
        for (const auto& f : faces)
            if (f.size() >= 3)
                n += f.size() - 2;
        return n;
    }

    std::size_t quadCount() const
    {
        std::size_t n = 0;
        for (const auto& f : faces)
            if (f.size() == 4)
                ++n;
        return n;
    }

    std::size_t nonQuadCount() const
    {
        std::size_t n = 0;
        for (const auto& f : faces)
            if (f.size() >= 3 && f.size() != 4)
                ++n;
        return n;
    }
};

} // namespace retopo
