#include "retopologizer/repair/mesh_repair.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace retopo {
namespace {

constexpr std::size_t kUnassigned = static_cast<std::size_t>(-1);

double bboxDiagonal(const Mesh& mesh)
{
    if (mesh.vertices.empty())
        return 0.0;

    double minX = mesh.vertices[0].x, maxX = minX;
    double minY = mesh.vertices[0].y, maxY = minY;
    double minZ = mesh.vertices[0].z, maxZ = minZ;
    for (const auto& v : mesh.vertices) {
        minX = std::min(minX, v.x);
        maxX = std::max(maxX, v.x);
        minY = std::min(minY, v.y);
        maxY = std::max(maxY, v.y);
        minZ = std::min(minZ, v.z);
        maxZ = std::max(maxZ, v.z);
    }
    const double dx = maxX - minX;
    const double dy = maxY - minY;
    const double dz = maxZ - minZ;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

struct CellKey {
    int x = 0;
    int y = 0;
    int z = 0;

    bool operator==(const CellKey& other) const
    {
        return x == other.x && y == other.y && z == other.z;
    }
};

struct CellHash {
    std::size_t operator()(const CellKey& k) const
    {
        // Simple integer mixing; collisions are harmless (handled by distance).
        std::uint64_t h = static_cast<std::uint64_t>(static_cast<std::uint32_t>(k.x)) * 73856093ull;
        h ^= static_cast<std::uint64_t>(static_cast<std::uint32_t>(k.y)) * 19349663ull;
        h ^= static_cast<std::uint64_t>(static_cast<std::uint32_t>(k.z)) * 83492791ull;
        return static_cast<std::size_t>(h);
    }
};

struct WeldResult {
    std::vector<Vec3> positions;      // unique representative positions
    std::vector<std::size_t> map;     // original vertex -> unique index
    std::size_t merged = 0;
};

WeldResult weldVertices(const Mesh& mesh, double eps)
{
    WeldResult out;
    const std::size_t n = mesh.vertices.size();
    out.map.resize(n);

    if (eps <= 0.0 || n == 0) {
        out.positions = mesh.vertices;
        for (std::size_t i = 0; i < n; ++i)
            out.map[i] = i;
        out.merged = 0;
        return out;
    }

    const double eps2 = eps * eps;
    std::unordered_map<CellKey, std::vector<std::size_t>, CellHash> grid;

    for (std::size_t i = 0; i < n; ++i) {
        const Vec3& p = mesh.vertices[i];
        const CellKey base {
            static_cast<int>(std::floor(p.x / eps)),
            static_cast<int>(std::floor(p.y / eps)),
            static_cast<int>(std::floor(p.z / eps)),
        };

        bool found = false;
        std::size_t uniqueIndex = 0;
        for (int dx = -1; dx <= 1 && !found; ++dx) {
            for (int dy = -1; dy <= 1 && !found; ++dy) {
                for (int dz = -1; dz <= 1 && !found; ++dz) {
                    const auto it = grid.find({ base.x + dx, base.y + dy, base.z + dz });
                    if (it == grid.end())
                        continue;
                    for (const std::size_t candidate : it->second) {
                        const Vec3& q = out.positions[candidate];
                        const double ddx = p.x - q.x;
                        const double ddy = p.y - q.y;
                        const double ddz = p.z - q.z;
                        if (ddx * ddx + ddy * ddy + ddz * ddz <= eps2) {
                            found = true;
                            uniqueIndex = candidate;
                            break;
                        }
                    }
                }
            }
        }

        if (found) {
            out.map[i] = uniqueIndex;
        } else {
            uniqueIndex = out.positions.size();
            out.positions.push_back(p);
            grid[base].push_back(uniqueIndex);
            out.map[i] = uniqueIndex;
        }
    }

    out.merged = n - out.positions.size();
    return out;
}

// Twice the polygon area via Newell's method (stable for non-planar n-gons).
double doubledArea(const std::vector<std::size_t>& face,
    const std::vector<Vec3>& positions)
{
    const std::size_t n = face.size();
    double nx = 0.0, ny = 0.0, nz = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        const Vec3& a = positions[face[i]];
        const Vec3& b = positions[face[(i + 1) % n]];
        nx += (a.y - b.y) * (a.z + b.z);
        ny += (a.z - b.z) * (a.x + b.x);
        nz += (a.x - b.x) * (a.y + b.y);
    }
    return std::sqrt(nx * nx + ny * ny + nz * nz);
}

// Canonical, order-independent key for duplicate detection.
std::vector<std::size_t> faceKey(const std::vector<std::size_t>& face)
{
    std::vector<std::size_t> key = face;
    std::sort(key.begin(), key.end());
    key.erase(std::unique(key.begin(), key.end()), key.end());
    return key;
}

struct VecHash {
    std::size_t operator()(const std::vector<std::size_t>& v) const
    {
        std::size_t h = 1469598103934665603ull;
        for (const auto x : v) {
            h ^= x;
            h *= 1099511628211ull;
        }
        return h;
    }
};

// Canonical undirected edge key for orientation propagation.
struct EdgePair {
    std::size_t a = 0;
    std::size_t b = 0;

    bool operator==(const EdgePair& other) const
    {
        return a == other.a && b == other.b;
    }
};

struct EdgePairHash {
    std::size_t operator()(const EdgePair& e) const
    {
        std::size_t h = e.a * 1469598103934665603ull;
        h ^= e.b + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
        return h;
    }
};

EdgePair makeEdgePair(std::size_t u, std::size_t v)
{
    return u < v ? EdgePair { u, v } : EdgePair { v, u };
}

// Makes face winding consistent across manifold (two-face) edges. Returns the
// number of faces whose winding was reversed. Faces are connected through
// edges they share; a non-manifold edge (3+ faces) is left as a boundary of
// the propagation, so it is never used to decide orientation.
std::size_t orientConsistently(std::vector<std::vector<std::size_t>>& faces)
{
    struct Incidence {
        std::size_t face = 0;
        bool forward = true; // face walks the edge from lower to higher index
    };

    std::unordered_map<EdgePair, std::vector<Incidence>, EdgePairHash> edgeFaces;
    edgeFaces.reserve(faces.size() * 2);

    for (std::size_t f = 0; f < faces.size(); ++f) {
        const auto& face = faces[f];
        const std::size_t n = face.size();
        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t a = face[i];
            const std::size_t b = face[(i + 1) % n];
            edgeFaces[makeEdgePair(a, b)].push_back(Incidence { f, a < b });
        }
    }

    // Adjacency: for each two-face edge, record (neighbor, sameDirection).
    struct Neighbor {
        std::size_t face = 0;
        bool sameDirection = false;
    };
    std::vector<std::vector<Neighbor>> adjacency(faces.size());
    for (const auto& [edge, incidences] : edgeFaces) {
        (void)edge;
        if (incidences.size() != 2)
            continue;
        const Incidence& x = incidences[0];
        const Incidence& y = incidences[1];
        if (x.face == y.face)
            continue;
        const bool same = (x.forward == y.forward);
        adjacency[x.face].push_back(Neighbor { y.face, same });
        adjacency[y.face].push_back(Neighbor { x.face, same });
    }

    std::vector<char> flipped(faces.size(), 0);
    std::vector<char> visited(faces.size(), 0);
    std::vector<std::size_t> stack;
    std::vector<std::size_t> component;

    for (std::size_t seed = 0; seed < faces.size(); ++seed) {
        if (visited[seed])
            continue;

        // Assign a relative flip state to every face in this connected
        // component (parity from the seed).
        component.clear();
        visited[seed] = 1;
        stack.push_back(seed);
        component.push_back(seed);
        while (!stack.empty()) {
            const std::size_t f = stack.back();
            stack.pop_back();
            for (const Neighbor& nb : adjacency[f]) {
                if (visited[nb.face])
                    continue;
                // Flip the neighbor iff the shared edge is currently traversed
                // in the same direction by both faces.
                flipped[nb.face] = flipped[f] ^ (nb.sameDirection ? 1 : 0);
                visited[nb.face] = 1;
                stack.push_back(nb.face);
                component.push_back(nb.face);
            }
        }

        // Keep the dominant (original) orientation: if more than half the
        // component would flip, flip the complement instead. This minimizes
        // edits and preserves the intended global winding (e.g. outward).
        std::size_t flippedInComponent = 0;
        for (const std::size_t f : component)
            if (flipped[f])
                ++flippedInComponent;
        if (flippedInComponent * 2 > component.size()) {
            for (const std::size_t f : component)
                flipped[f] = !flipped[f];
        }
    }

    std::size_t count = 0;
    for (std::size_t f = 0; f < faces.size(); ++f) {
        if (flipped[f]) {
            std::reverse(faces[f].begin(), faces[f].end());
            ++count;
        }
    }
    return count;
}

} // namespace

std::string RepairReport::summary() const
{
    if (!changed())
        return {};

    std::ostringstream s;
    s << "repaired input:";
    bool first = true;
    auto append = [&](const std::string& text) {
        s << (first ? " " : ", ") << text;
        first = false;
    };
    auto plural = [](std::size_t count, const char* singular, const char* pluralWord) {
        return std::to_string(count) + ' ' + (count == 1 ? singular : pluralWord);
    };

    if (weldedVertices > 0)
        append("welded " + plural(weldedVertices, "vertex", "vertices"));
    if (removedDegenerateFaces > 0)
        append("removed " + plural(removedDegenerateFaces, "degenerate face", "degenerate faces"));
    if (removedDuplicateFaces > 0)
        append("removed " + plural(removedDuplicateFaces, "duplicate face", "duplicate faces"));
    if (removedInvalidFaces > 0)
        append("removed " + plural(removedInvalidFaces, "invalid face", "invalid faces"));
    if (removedIsolatedVertices > 0)
        append("removed " + plural(removedIsolatedVertices, "isolated vertex", "isolated vertices"));
    if (flippedFaces > 0)
        append("flipped " + plural(flippedFaces, "face", "faces") + " for consistent winding");
    return s.str();
}

Mesh repairMesh(const Mesh& input, const RepairOptions& options, RepairReport* report)
{
    RepairReport local;
    RepairReport& r = report ? *report : local;
    r = RepairReport {};
    r.inputVertices = input.vertices.size();
    r.inputFaces = input.faces.size();
    r.outputVertices = input.vertices.size();
    r.outputFaces = input.faces.size();

    if (input.vertices.empty() || input.faces.empty())
        return input;

    const double diag = bboxDiagonal(input);
    const double eps = options.weldTolerance > 0.0
        ? options.weldTolerance * (diag > 0.0 ? diag : 1.0)
        : 0.0;
    const double areaEps = std::max(1e-20, 1e-12 * diag * diag);

    const WeldResult weld = weldVertices(input, eps);
    r.weldedVertices = weld.merged;

    const std::size_t originalCount = input.vertices.size();
    std::vector<std::vector<std::size_t>> faces;
    faces.reserve(input.faces.size());

    std::unordered_set<std::vector<std::size_t>, VecHash> seen;
    if (options.removeDuplicateFaces)
        seen.reserve(input.faces.size());

    for (const auto& raw : input.faces) {
        if (raw.size() < 3) {
            ++r.removedDegenerateFaces;
            continue;
        }

        bool invalid = false;
        std::vector<std::size_t> face;
        face.reserve(raw.size());
        for (const auto idx : raw) {
            if (idx >= originalCount) {
                invalid = true;
                break;
            }
            const std::size_t remapped = weld.map[idx];
            if (face.empty() || face.back() != remapped)
                face.push_back(remapped);
        }

        if (invalid) {
            ++r.removedInvalidFaces;
            continue;
        }

        // Close the loop: drop a wrap-around duplicate corner.
        while (face.size() >= 2 && face.front() == face.back())
            face.pop_back();

        if (face.size() < 3) {
            ++r.removedDegenerateFaces;
            continue;
        }

        // Need at least three distinct corners and non-negligible area.
        std::vector<std::size_t> distinct = face;
        std::sort(distinct.begin(), distinct.end());
        distinct.erase(std::unique(distinct.begin(), distinct.end()), distinct.end());
        if (distinct.size() < 3 || doubledArea(face, weld.positions) <= areaEps) {
            ++r.removedDegenerateFaces;
            continue;
        }

        if (options.removeDuplicateFaces) {
            auto key = faceKey(face);
            if (!seen.insert(std::move(key)).second) {
                ++r.removedDuplicateFaces;
                continue;
            }
        }

        faces.push_back(std::move(face));
    }

    // Make winding consistent across shared manifold edges. This runs after
    // face cleanup so it never reasons about degenerate/duplicate faces.
    if (options.orientFaces && faces.size() > 1)
        r.flippedFaces = orientConsistently(faces);

    // Determine which vertices are actually referenced.
    std::vector<char> used(weld.positions.size(), 0);
    for (const auto& face : faces)
        for (const auto idx : face)
            used[idx] = 1;

    std::size_t unused = 0;
    for (const char u : used)
        if (!u)
            ++unused;

    const bool needCompaction = options.removeIsolatedVertices && unused > 0;
    const bool changed = weld.merged > 0 || r.removedDegenerateFaces > 0
        || r.removedDuplicateFaces > 0 || r.removedInvalidFaces > 0
        || r.flippedFaces > 0
        || (options.removeIsolatedVertices && unused > 0);

    if (!changed) {
        // Nothing to fix: preserve the input exactly.
        r.outputVertices = input.vertices.size();
        r.outputFaces = input.faces.size();
        return input;
    }

    Mesh out;
    if (needCompaction) {
        std::vector<std::size_t> remap(weld.positions.size(), kUnassigned);
        for (auto& face : faces) {
            for (auto& idx : face) {
                if (remap[idx] == kUnassigned) {
                    remap[idx] = out.vertices.size();
                    out.vertices.push_back(weld.positions[idx]);
                }
                idx = remap[idx];
            }
        }
        r.removedIsolatedVertices = weld.positions.size() - out.vertices.size();
    } else {
        out.vertices = weld.positions;
        r.removedIsolatedVertices = 0;
    }

    out.faces = std::move(faces);
    r.outputVertices = out.vertices.size();
    r.outputFaces = out.faces.size();
    return out;
}

} // namespace retopo
