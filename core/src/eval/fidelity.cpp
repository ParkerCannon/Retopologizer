#include "retopologizer/eval/fidelity.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace retopo {
namespace {

struct Vec3d {
    double x = 0;
    double y = 0;
    double z = 0;
};

Vec3d toVec(const Vec3& v) { return { v.x, v.y, v.z }; }
Vec3 fromVec(const Vec3d& v) { return { v.x, v.y, v.z }; }

Vec3d operator+(const Vec3d& a, const Vec3d& b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
Vec3d operator-(const Vec3d& a, const Vec3d& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
Vec3d operator*(const Vec3d& a, double s) { return { a.x * s, a.y * s, a.z * s }; }

double dot(const Vec3d& a, const Vec3d& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3d cross(const Vec3d& a, const Vec3d& b)
{
    return { a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x };
}
double norm2(const Vec3d& a) { return dot(a, a); }
double norm(const Vec3d& a) { return std::sqrt(norm2(a)); }

struct ClosestPoint {
    Vec3d point;
    double distanceSquared = std::numeric_limits<double>::infinity();
};

ClosestPoint closestPointOnTriangle(const Vec3d& p, const Vec3d& a,
    const Vec3d& b, const Vec3d& c)
{
    // Real-Time Collision Detection (Christer Ericson), closest point on tri.
    const Vec3d ab = b - a;
    const Vec3d ac = c - a;
    const Vec3d ap = p - a;
    const double d1 = dot(ab, ap);
    const double d2 = dot(ac, ap);
    if (d1 <= 0.0 && d2 <= 0.0)
        return { a, norm2(p - a) };

    const Vec3d bp = p - b;
    const double d3 = dot(ab, bp);
    const double d4 = dot(ac, bp);
    if (d3 >= 0.0 && d4 <= d3)
        return { b, norm2(p - b) };

    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0 && d1 >= 0.0 && d3 <= 0.0) {
        const double v = d1 / (d1 - d3);
        const Vec3d proj = a + ab * v;
        return { proj, norm2(p - proj) };
    }

    const Vec3d cp = p - c;
    const double d5 = dot(ab, cp);
    const double d6 = dot(ac, cp);
    if (d6 >= 0.0 && d5 <= d6)
        return { c, norm2(p - c) };

    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0 && d2 >= 0.0 && d6 <= 0.0) {
        const double w = d2 / (d2 - d6);
        const Vec3d proj = a + ac * w;
        return { proj, norm2(p - proj) };
    }

    const double va = d3 * d6 - d5 * d4;
    if (va <= 0.0 && (d4 - d3) >= 0.0 && (d5 - d6) >= 0.0) {
        const double w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        const Vec3d proj = b + (c - b) * w;
        return { proj, norm2(p - proj) };
    }

    const double denom = 1.0 / (va + vb + vc);
    const double v = vb * denom;
    const double w = vc * denom;
    const Vec3d proj = a + ab * v + ac * w;
    return { proj, norm2(p - proj) };
}

struct Tri {
    Vec3d a;
    Vec3d b;
    Vec3d c;
    Vec3d centroid;
};

struct Grid {
    std::vector<Tri> tris;
    std::unordered_map<std::uint64_t, std::vector<std::uint32_t>> cells;
    Vec3d min { 0, 0, 0 };
    double cellSize = 1.0;
    bool valid = false;
};

std::uint64_t cellKey(int x, int y, int z)
{
    // Mix 21-bit signed-ish coords into one key.
    const std::uint64_t ux = static_cast<std::uint64_t>(static_cast<std::uint32_t>(x)) & 0x1fffffULL;
    const std::uint64_t uy = static_cast<std::uint64_t>(static_cast<std::uint32_t>(y)) & 0x1fffffULL;
    const std::uint64_t uz = static_cast<std::uint64_t>(static_cast<std::uint32_t>(z)) & 0x1fffffULL;
    return (ux << 42) | (uy << 21) | uz;
}

Vec3d bboxMin(const Mesh& mesh)
{
    Vec3d m { std::numeric_limits<double>::infinity(),
        std::numeric_limits<double>::infinity(),
        std::numeric_limits<double>::infinity() };
    for (const auto& v : mesh.vertices) {
        m.x = std::min(m.x, v.x);
        m.y = std::min(m.y, v.y);
        m.z = std::min(m.z, v.z);
    }
    return m;
}

Vec3d bboxMax(const Mesh& mesh)
{
    Vec3d m { -std::numeric_limits<double>::infinity(),
        -std::numeric_limits<double>::infinity(),
        -std::numeric_limits<double>::infinity() };
    for (const auto& v : mesh.vertices) {
        m.x = std::max(m.x, v.x);
        m.y = std::max(m.y, v.y);
        m.z = std::max(m.z, v.z);
    }
    return m;
}

double bboxDiagonal(const Mesh& mesh)
{
    if (mesh.vertices.empty())
        return 0.0;
    const Vec3d lo = bboxMin(mesh);
    const Vec3d hi = bboxMax(mesh);
    return norm(hi - lo);
}

void addTriangle(Grid& grid, const Vec3d& a, const Vec3d& b, const Vec3d& c)
{
    Tri t;
    t.a = a;
    t.b = b;
    t.c = c;
    t.centroid = (a + b + c) * (1.0 / 3.0);
    const std::uint32_t index = static_cast<std::uint32_t>(grid.tris.size());
    grid.tris.push_back(t);

    // Insert into all cells overlapping the triangle's bbox (conservative).
    const double pad = grid.cellSize * 0.001;
    const Vec3d lo { std::min({ a.x, b.x, c.x }) - pad,
        std::min({ a.y, b.y, c.y }) - pad,
        std::min({ a.z, b.z, c.z }) - pad };
    const Vec3d hi { std::max({ a.x, b.x, c.x }) + pad,
        std::max({ a.y, b.y, c.y }) + pad,
        std::max({ a.z, b.z, c.z }) + pad };
    const int x0 = static_cast<int>(std::floor((lo.x - grid.min.x) / grid.cellSize));
    const int y0 = static_cast<int>(std::floor((lo.y - grid.min.y) / grid.cellSize));
    const int z0 = static_cast<int>(std::floor((lo.z - grid.min.z) / grid.cellSize));
    const int x1 = static_cast<int>(std::floor((hi.x - grid.min.x) / grid.cellSize));
    const int y1 = static_cast<int>(std::floor((hi.y - grid.min.y) / grid.cellSize));
    const int z1 = static_cast<int>(std::floor((hi.z - grid.min.z) / grid.cellSize));
    for (int z = z0; z <= z1; ++z)
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x)
                grid.cells[cellKey(x, y, z)].push_back(index);
}

Grid buildGrid(const Mesh& mesh)
{
    Grid grid;
    if (mesh.vertices.empty() || mesh.faces.empty())
        return grid;

    const Vec3d lo = bboxMin(mesh);
    const Vec3d hi = bboxMax(mesh);
    const Vec3d ext = hi - lo;
    const double diag = norm(ext);
    grid.min = lo - Vec3d { diag * 0.01 + 1e-6, diag * 0.01 + 1e-6, diag * 0.01 + 1e-6 };
    // Heuristic cell size: aim for a few triangles per cell.
    const double maxExt = std::max({ ext.x, ext.y, ext.z, 1e-6 });
    const double targetCells = std::max(8.0, std::cbrt(static_cast<double>(mesh.triangleCount()) / 4.0));
    grid.cellSize = std::max(maxExt / targetCells, diag * 0.01 + 1e-6);

    for (const auto& face : mesh.faces) {
        if (face.size() < 3)
            continue;
        for (std::size_t i = 1; i + 1 < face.size(); ++i) {
            const std::size_t i0 = face[0];
            const std::size_t i1 = face[i];
            const std::size_t i2 = face[i + 1];
            if (i0 >= mesh.vertices.size() || i1 >= mesh.vertices.size()
                || i2 >= mesh.vertices.size())
                continue;
            addTriangle(grid, toVec(mesh.vertices[i0]), toVec(mesh.vertices[i1]),
                toVec(mesh.vertices[i2]));
        }
    }
    grid.valid = !grid.tris.empty();
    return grid;
}

ClosestPoint closestPointOnMesh(const Grid& grid, const Vec3d& p)
{
    ClosestPoint best;
    if (!grid.valid)
        return best;

    const int cx = static_cast<int>(std::floor((p.x - grid.min.x) / grid.cellSize));
    const int cy = static_cast<int>(std::floor((p.y - grid.min.y) / grid.cellSize));
    const int cz = static_cast<int>(std::floor((p.z - grid.min.z) / grid.cellSize));

    // Expand search radius until we provably have the nearest triangle.
    const int maxRing = 20;
    for (int ring = 0; ring <= maxRing; ++ring) {
        for (int dz = -ring; dz <= ring; ++dz) {
            for (int dy = -ring; dy <= ring; ++dy) {
                for (int dx = -ring; dx <= ring; ++dx) {
                    if (ring > 0 && std::abs(dx) != ring && std::abs(dy) != ring
                        && std::abs(dz) != ring)
                        continue;
                    auto it = grid.cells.find(cellKey(cx + dx, cy + dy, cz + dz));
                    if (it == grid.cells.end())
                        continue;
                    for (std::uint32_t idx : it->second) {
                        const Tri& t = grid.tris[idx];
                        const ClosestPoint cp = closestPointOnTriangle(p, t.a, t.b, t.c);
                        if (cp.distanceSquared < best.distanceSquared)
                            best = cp;
                    }
                }
            }
        }
        if (best.distanceSquared < std::numeric_limits<double>::infinity()) {
            // Minimum possible distance to any triangle outside the visited
            // cell shell is at least (ring) * cellSize away from the query's
            // cell boundary. Conservative early-out.
            const double shell = static_cast<double>(ring) * grid.cellSize;
            if (shell * shell > best.distanceSquared)
                break;
            if (ring == maxRing)
                break;
        }
    }

    // Fallback for sparse grids / pathological cases.
    if (!std::isfinite(best.distanceSquared)) {
        for (const Tri& t : grid.tris) {
            const ClosestPoint cp = closestPointOnTriangle(p, t.a, t.b, t.c);
            if (cp.distanceSquared < best.distanceSquared)
                best = cp;
        }
    }
    return best;
}

} // namespace

FidelityStats measureFidelity(const Mesh& reference, const Mesh& candidate)
{
    FidelityStats stats;
    stats.bboxDiagonal = bboxDiagonal(reference);
    if (reference.empty() || candidate.empty())
        return stats;

    const Grid refGrid = buildGrid(reference);
    const Grid candGrid = buildGrid(candidate);
    if (!refGrid.valid || !candGrid.valid)
        return stats;

    double sum = 0.0;
    double sumSq = 0.0;
    std::size_t count = 0;
    for (const auto& v : candidate.vertices) {
        const auto cp = closestPointOnMesh(refGrid, toVec(v));
        const double d = std::sqrt(std::max(0.0, cp.distanceSquared));
        sum += d;
        sumSq += d * d;
        stats.maxDistance = std::max(stats.maxDistance, d);
        ++count;
    }

    double refSum = 0.0;
    std::size_t refCount = 0;
    for (const auto& v : reference.vertices) {
        const auto cp = closestPointOnMesh(candGrid, toVec(v));
        const double d = std::sqrt(std::max(0.0, cp.distanceSquared));
        refSum += d;
        stats.maxDistanceToCandidate = std::max(stats.maxDistanceToCandidate, d);
        ++refCount;
    }

    stats.samples = count;
    stats.meanDistance = count ? (sum / static_cast<double>(count)) : 0.0;
    stats.rmsDistance = count ? std::sqrt(sumSq / static_cast<double>(count)) : 0.0;
    stats.meanDistanceToCandidate = refCount ? (refSum / static_cast<double>(refCount)) : 0.0;
    stats.maxDistanceRatio = stats.bboxDiagonal > 1e-12
        ? (stats.maxDistance / stats.bboxDiagonal)
        : 0.0;
    stats.valid = true;
    return stats;
}

Mesh reprojectToReference(const Mesh& mesh, const Mesh& reference)
{
    if (mesh.empty() || reference.empty())
        return mesh;
    const Grid refGrid = buildGrid(reference);
    if (!refGrid.valid)
        return mesh;

    Mesh out = mesh;
    for (auto& v : out.vertices) {
        const auto cp = closestPointOnMesh(refGrid, toVec(v));
        if (std::isfinite(cp.distanceSquared))
            v = fromVec(cp.point);
    }
    return out;
}

} // namespace retopo
