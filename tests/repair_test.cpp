// Unit tests for the input-repair stage. Repair is the guard that lets the
// engine accept dirty exports (split seams, stray degenerate/duplicate faces)
// without changing clean meshes. Built as `retopologizer_repair_tests`.

#include "retopologizer/repair/mesh_repair.hpp"

#include "retopologizer/eval/mesh_stats.hpp"

#include <algorithm>
#include <cstdio>

namespace {

int g_failures = 0;

void check(bool condition, const char* expr, int line)
{
    if (!condition) {
        std::fprintf(stderr, "  FAIL line %d: %s\n", line, expr);
        ++g_failures;
    }
}

#define CHECK(cond) check((cond), #cond, __LINE__)

retopo::Mesh makeQuadGrid()
{
    // Unit square split into two triangles with a duplicated seam vertex (v4
    // duplicates v2), as many exporters produce for UV/normal splits.
    retopo::Mesh m;
    m.vertices = {
        { 0, 0, 0 }, // 0
        { 1, 0, 0 }, // 1
        { 1, 1, 0 }, // 2
        { 0, 1, 0 }, // 3
        { 1, 1, 0 }, // 4 (duplicate of 2)
    };
    m.faces = { { 0, 1, 2 }, { 0, 4, 3 } };
    return m;
}

retopo::Mesh makeCube()
{
    retopo::Mesh m;
    for (int x = -1; x <= 1; x += 2)
        for (int y = -1; y <= 1; y += 2)
            for (int z = -1; z <= 1; z += 2)
                m.vertices.push_back({ double(x), double(y), double(z) });
    auto v = [](int x, int y, int z) { return (x) | (y << 1) | (z << 2); };
    m.faces = {
        { v(0, 0, 0), v(0, 1, 0), v(1, 1, 0), v(1, 0, 0) },
        { v(0, 0, 1), v(1, 0, 1), v(1, 1, 1), v(0, 1, 1) },
        { v(0, 0, 0), v(1, 0, 0), v(1, 0, 1), v(0, 0, 1) },
        { v(0, 1, 0), v(0, 1, 1), v(1, 1, 1), v(1, 1, 0) },
        { v(0, 0, 0), v(0, 0, 1), v(0, 1, 1), v(0, 1, 0) },
        { v(1, 0, 0), v(1, 1, 0), v(1, 1, 1), v(1, 0, 1) },
    };
    return m;
}

void testCleanMeshUnchanged()
{
    std::printf("clean mesh unchanged\n");
    const retopo::Mesh cube = makeCube();
    retopo::RepairReport report;
    const retopo::Mesh out = retopo::repairMesh(cube, {}, &report);
    CHECK(!report.changed());
    CHECK(report.summary().empty());
    CHECK(out.vertices.size() == cube.vertices.size());
    CHECK(out.faces.size() == cube.faces.size());
    CHECK(out.faces == cube.faces);
}

void testWeldSplitSeam()
{
    std::printf("weld duplicated seam vertex\n");
    const retopo::Mesh in = makeQuadGrid();
    retopo::RepairReport report;
    const retopo::Mesh out = retopo::repairMesh(in, {}, &report);
    CHECK(report.weldedVertices == 1);
    CHECK(report.changed());
    CHECK(out.vertices.size() == 4);
    CHECK(out.faces.size() == 2);
    CHECK(!report.summary().empty());
}

void testRemoveDegenerate()
{
    std::printf("remove degenerate face\n");
    retopo::Mesh m;
    m.vertices = { { 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 } };
    m.faces = { { 0, 1, 2 }, { 0, 1, 1 } };
    retopo::RepairReport report;
    const retopo::Mesh out = retopo::repairMesh(m, {}, &report);
    CHECK(report.removedDegenerateFaces == 1);
    CHECK(out.faces.size() == 1);
}

void testRemoveZeroArea()
{
    std::printf("remove zero-area (collinear) face\n");
    retopo::Mesh m;
    m.vertices = { { 0, 0, 0 }, { 1, 0, 0 }, { 2, 0, 0 } };
    m.faces = { { 0, 1, 2 } };
    retopo::RepairReport report;
    const retopo::Mesh out = retopo::repairMesh(m, {}, &report);
    CHECK(report.removedDegenerateFaces == 1);
    CHECK(out.faces.empty());
}

void testRemoveDuplicate()
{
    std::printf("remove duplicate face\n");
    retopo::Mesh m;
    m.vertices = { { 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 } };
    m.faces = { { 0, 1, 2 }, { 0, 1, 2 } };
    retopo::RepairReport report;
    const retopo::Mesh out = retopo::repairMesh(m, {}, &report);
    CHECK(report.removedDuplicateFaces == 1);
    CHECK(out.faces.size() == 1);
}

void testRemoveInvalid()
{
    std::printf("remove out-of-range face\n");
    retopo::Mesh m;
    m.vertices = { { 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 } };
    m.faces = { { 0, 1, 2 }, { 0, 1, 99 } };
    retopo::RepairReport report;
    const retopo::Mesh out = retopo::repairMesh(m, {}, &report);
    CHECK(report.removedInvalidFaces == 1);
    CHECK(out.faces.size() == 1);
}

void testRemoveIsolated()
{
    std::printf("remove isolated vertex\n");
    retopo::Mesh m;
    m.vertices = { { 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 }, { 9, 9, 9 } };
    m.faces = { { 0, 1, 2 } };
    retopo::RepairReport report;
    const retopo::Mesh out = retopo::repairMesh(m, {}, &report);
    CHECK(report.removedIsolatedVertices == 1);
    CHECK(out.vertices.size() == 3);
    CHECK(out.faces.size() == 1);
}

void testIdempotent()
{
    std::printf("repair is idempotent\n");
    const retopo::Mesh once = retopo::repairMesh(makeQuadGrid(), {});
    retopo::RepairReport second;
    const retopo::Mesh twice = retopo::repairMesh(once, {}, &second);
    CHECK(!second.changed());
    CHECK(twice.faces == once.faces);
    CHECK(twice.vertices.size() == once.vertices.size());
}

void testOrientInconsistent()
{
    std::printf("fix inconsistent winding\n");
    retopo::Mesh cube = makeCube();
    std::reverse(cube.faces[0].begin(), cube.faces[0].end());

    // Precondition: the input really is inconsistently wound.
    CHECK(retopo::computeStats(cube).orientationConflicts > 0);

    retopo::RepairReport report;
    const retopo::Mesh out = retopo::repairMesh(cube, {}, &report);
    CHECK(report.flippedFaces == 1);
    CHECK(report.changed());
    CHECK(out.faces.size() == cube.faces.size());
    CHECK(retopo::computeStats(out).orientationConflicts == 0);
    CHECK(retopo::computeStats(out).consistentlyOriented);
}

void testOrientCleanUnchanged()
{
    std::printf("consistent mesh is not re-wound\n");
    retopo::RepairReport report;
    const retopo::Mesh out = retopo::repairMesh(makeCube(), {}, &report);
    CHECK(report.flippedFaces == 0);
    CHECK(!report.changed());
    CHECK(out.faces == makeCube().faces);
}

void testOrientCanBeDisabled()
{
    std::printf("orientation repair can be disabled\n");
    retopo::Mesh cube = makeCube();
    std::reverse(cube.faces[0].begin(), cube.faces[0].end());
    retopo::RepairOptions opts;
    opts.orientFaces = false;
    retopo::RepairReport report;
    const retopo::Mesh out = retopo::repairMesh(cube, opts, &report);
    CHECK(report.flippedFaces == 0);
    CHECK(retopo::computeStats(out).orientationConflicts > 0);
}

} // namespace

int main()
{
    testCleanMeshUnchanged();
    testWeldSplitSeam();
    testRemoveDegenerate();
    testRemoveZeroArea();
    testRemoveDuplicate();
    testRemoveInvalid();
    testRemoveIsolated();
    testIdempotent();
    testOrientInconsistent();
    testOrientCleanUnchanged();
    testOrientCanBeDisabled();

    if (g_failures == 0) {
        std::printf("\nAll mesh_repair tests passed.\n");
        return 0;
    }
    std::printf("\n%d check(s) failed.\n", g_failures);
    return 1;
}
