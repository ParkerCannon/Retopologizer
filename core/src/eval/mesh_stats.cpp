#include "retopologizer/eval/mesh_stats.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numeric>
#include <set>
#include <vector>

namespace retopo {
namespace {

// An undirected edge keyed by the unordered pair of endpoint indices.
struct EdgeKey {
    std::size_t a = 0;
    std::size_t b = 0;

    bool operator<(const EdgeKey& other) const
    {
        if (a != other.a)
            return a < other.a;
        return b < other.b;
    }
};

// One face's traversal of an edge. `forward` records whether the face walked
// the edge from the lower index to the higher one.
struct EdgeUse {
    EdgeKey key;
    bool forward = true;
};

EdgeKey makeEdge(std::size_t u, std::size_t v)
{
    return u < v ? EdgeKey { u, v } : EdgeKey { v, u };
}

// An order-independent key for a face, used to detect duplicates.
std::vector<std::size_t> faceKey(const std::vector<std::size_t>& face)
{
    std::vector<std::size_t> key = face;
    std::sort(key.begin(), key.end());
    key.erase(std::unique(key.begin(), key.end()), key.end());
    return key;
}

// Minimal disjoint-set over vertex indices, used to count boundary loops.
class UnionFind {
public:
    explicit UnionFind(std::size_t n)
        : m_parent(n)
    {
        std::iota(m_parent.begin(), m_parent.end(), std::size_t { 0 });
    }

    std::size_t find(std::size_t x)
    {
        while (m_parent[x] != x) {
            m_parent[x] = m_parent[m_parent[x]];
            x = m_parent[x];
        }
        return x;
    }

    void unite(std::size_t a, std::size_t b)
    {
        a = find(a);
        b = find(b);
        if (a != b)
            m_parent[a] = b;
    }

private:
    std::vector<std::size_t> m_parent;
};

} // namespace

MeshStats computeStats(const Mesh& mesh)
{
    MeshStats stats;
    stats.vertices = mesh.vertices.size();
    stats.faces = mesh.faces.size();

    std::vector<char> referenced(mesh.vertices.size(), 0);
    std::vector<EdgeUse> edges;
    std::set<std::vector<std::size_t>> seenFaces;

    for (const auto& face : mesh.faces) {
        if (face.size() < 3)
            continue;

        if (face.size() == 3)
            ++stats.triangles;
        else if (face.size() == 4)
            ++stats.quads;
        else
            ++stats.nonQuads;

        // Validate indices and count distinct corners.
        bool valid = true;
        std::size_t distinct = 0;
        {
            std::set<std::size_t> uniq;
            for (const auto idx : face) {
                if (idx >= mesh.vertices.size()) {
                    ++stats.outOfRangeIndices;
                    valid = false;
                    continue;
                }
                referenced[idx] = 1;
                uniq.insert(idx);
            }
            distinct = uniq.size();
        }

        if (!valid)
            continue;
        if (distinct < 3) {
            ++stats.degenerateFaces;
            continue;
        }

        auto key = faceKey(face);
        if (!seenFaces.insert(std::move(key)).second)
            ++stats.duplicateFaces;

        // Collect edges between consecutive corners (wrapping around).
        const std::size_t n = face.size();
        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t a = face[i];
            const std::size_t b = face[(i + 1) % n];
            edges.push_back(EdgeUse { makeEdge(a, b), a < b });
        }
    }

    for (const auto r : referenced)
        if (!r)
            ++stats.isolatedVertices;

    std::sort(edges.begin(), edges.end(), [](const EdgeUse& x, const EdgeUse& y) {
        return x.key < y.key;
    });

    UnionFind boundarySet(mesh.vertices.size());
    double lengthSum = 0.0;
    double lengthSqSum = 0.0;
    std::size_t uniqueEdges = 0;

    for (std::size_t i = 0; i < edges.size();) {
        std::size_t j = i;
        while (j < edges.size() && !(edges[i].key < edges[j].key)
            && !(edges[j].key < edges[i].key))
            ++j;
        const std::size_t count = j - i;
        const EdgeKey& key = edges[i].key;

        if (count == 1) {
            ++stats.boundaryEdges;
            boundarySet.unite(key.a, key.b);
        } else if (count > 2) {
            ++stats.nonManifoldEdges;
        } else if (count == 2) {
            // Consistent orientation means the two faces traverse the shared
            // edge in opposite directions.
            if (edges[i].forward == edges[i + 1].forward)
                ++stats.orientationConflicts;
        }

        // Edge-length uniformity (unique edges only).
        if (key.a < mesh.vertices.size() && key.b < mesh.vertices.size()) {
            const Vec3& p = mesh.vertices[key.a];
            const Vec3& q = mesh.vertices[key.b];
            const double dx = p.x - q.x;
            const double dy = p.y - q.y;
            const double dz = p.z - q.z;
            const double len = std::sqrt(dx * dx + dy * dy + dz * dz);
            lengthSum += len;
            lengthSqSum += len * len;
            ++uniqueEdges;
        }

        i = j;
    }

    // Count distinct boundary loops (connected components of boundary edges).
    std::set<std::size_t> boundaryRoots;
    for (std::size_t i = 0; i < edges.size();) {
        std::size_t j = i;
        while (j < edges.size() && !(edges[i].key < edges[j].key)
            && !(edges[j].key < edges[i].key))
            ++j;
        if (j - i == 1)
            boundaryRoots.insert(boundarySet.find(edges[i].key.a));
        i = j;
    }
    stats.boundaryLoops = boundaryRoots.size();

    if (uniqueEdges > 0) {
        const double mean = lengthSum / static_cast<double>(uniqueEdges);
        if (mean > 1e-12) {
            const double variance = std::max(0.0,
                lengthSqSum / static_cast<double>(uniqueEdges) - mean * mean);
            stats.edgeLengthCov = std::sqrt(variance) / mean;
        }
    }

    stats.manifold = stats.nonManifoldEdges == 0;
    stats.closed = stats.manifold && stats.boundaryEdges == 0;
    stats.consistentlyOriented = stats.orientationConflicts == 0;
    // Boundary edges are legitimate (open surfaces), so they do not by
    // themselves make a mesh unsound; only manifold/validity defects do.
    stats.structurallySound = stats.manifold
        && stats.outOfRangeIndices == 0 && stats.degenerateFaces == 0
        && stats.duplicateFaces == 0;
    stats.quadRatio = stats.faces > 0
        ? static_cast<double>(stats.quads) / static_cast<double>(stats.faces)
        : 0.0;

    return stats;
}

} // namespace retopo
