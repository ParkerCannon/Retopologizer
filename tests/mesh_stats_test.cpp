// Unit tests for structural mesh statistics. These guard the validator that
// the whole quality story depends on: if it is wrong, every "valid" claim is
// wrong. Built as the `retopologizer_tests` target and run via CTest.

#include "retopologizer/eval/mesh_stats.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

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

retopo::Mesh makeTriangle()
{
    retopo::Mesh m;
    m.vertices = { { 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 } };
    m.faces = { { 0, 1, 2 } };
    return m;
}

retopo::Mesh makeTetrahedron()
{
    retopo::Mesh m;
    m.vertices = { { 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
    m.faces = { { 0, 2, 1 }, { 0, 1, 3 }, { 1, 2, 3 }, { 0, 3, 2 } };
    return m;
}

retopo::Mesh makeCube()
{
    retopo::Mesh m;
    for (int x = -1; x <= 1; x += 2)
        for (int y = -1; y <= 1; y += 2)
            for (int z = -1; z <= 1; z += 2)
                m.vertices.push_back({ double(x), double(y), double(z) });
    // Index mapping: bit0=x, bit1=y, bit2=z (0 = -1, 1 = +1).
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

void testSingleTriangle()
{
    std::printf("single triangle\n");
    const auto s = retopo::computeStats(makeTriangle());
    CHECK(s.vertices == 3);
    CHECK(s.faces == 1);
    CHECK(s.triangles == 1);
    CHECK(s.quads == 0);
    CHECK(s.boundaryEdges == 3);
    CHECK(s.nonManifoldEdges == 0);
    CHECK(s.manifold);
    CHECK(!s.closed);
    CHECK(s.structurallySound); // open surfaces are sound
}

void testTetrahedron()
{
    std::printf("tetrahedron (closed)\n");
    const auto s = retopo::computeStats(makeTetrahedron());
    CHECK(s.faces == 4);
    CHECK(s.boundaryEdges == 0);
    CHECK(s.nonManifoldEdges == 0);
    CHECK(s.manifold);
    CHECK(s.closed);
    CHECK(s.structurallySound);
}

void testCube()
{
    std::printf("cube (closed quads)\n");
    const auto s = retopo::computeStats(makeCube());
    CHECK(s.faces == 6);
    CHECK(s.quads == 6);
    CHECK(s.triangles == 0);
    CHECK(s.boundaryEdges == 0);
    CHECK(s.nonManifoldEdges == 0);
    CHECK(s.quadRatio == 1.0);
    CHECK(s.closed);
    CHECK(s.structurallySound);
}

void testNonManifold()
{
    std::printf("non-manifold edge\n");
    retopo::Mesh m;
    m.vertices = { { 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 } };
    m.faces = { { 0, 1, 2 }, { 0, 1, 3 }, { 0, 1, 4 } };
    const auto s = retopo::computeStats(m);
    CHECK(s.nonManifoldEdges == 1);
    CHECK(!s.manifold);
    CHECK(!s.structurallySound);
}

void testDuplicate()
{
    std::printf("duplicate faces\n");
    retopo::Mesh m = makeTriangle();
    m.faces.push_back(m.faces[0]);
    const auto s = retopo::computeStats(m);
    CHECK(s.duplicateFaces == 1);
    CHECK(!s.structurallySound);
}

void testDegenerate()
{
    std::printf("degenerate face\n");
    retopo::Mesh m;
    m.vertices = { { 0, 0, 0 }, { 1, 0, 0 } };
    m.faces = { { 0, 1, 1 } };
    const auto s = retopo::computeStats(m);
    CHECK(s.degenerateFaces == 1);
    CHECK(!s.structurallySound);
}

void testOutOfRange()
{
    std::printf("out-of-range index\n");
    retopo::Mesh m = makeTriangle();
    m.faces.push_back({ 0, 1, 99 });
    const auto s = retopo::computeStats(m);
    CHECK(s.outOfRangeIndices >= 1);
    CHECK(!s.structurallySound);
}

void testIsolated()
{
    std::printf("isolated vertex\n");
    retopo::Mesh m = makeCube();
    m.vertices.push_back({ 5, 5, 5 });
    const auto s = retopo::computeStats(m);
    CHECK(s.isolatedVertices == 1);
    // A lone unused vertex is a nuisance, not a topology defect.
    CHECK(s.structurallySound);
}

void testOrientationConflict()
{
    std::printf("orientation conflict (reversed face)\n");
    retopo::Mesh m = makeCube();
    std::reverse(m.faces[0].begin(), m.faces[0].end()); // reverse one face
    const auto s = retopo::computeStats(m);
    // The reversed face shares 4 edges, each now traversed the same way by
    // both adjacent faces.
    CHECK(s.orientationConflicts == 4);
    CHECK(!s.consistentlyOriented);
    // Orientation is not a manifoldness defect; the mesh is still closed.
    CHECK(s.manifold);
    CHECK(s.closed);
    CHECK(s.structurallySound);
}

void testConsistentOrientation()
{
    std::printf("consistent orientation\n");
    const auto cube = retopo::computeStats(makeCube());
    CHECK(cube.orientationConflicts == 0);
    CHECK(cube.consistentlyOriented);
    const auto tetra = retopo::computeStats(makeTetrahedron());
    CHECK(tetra.consistentlyOriented);
}

void testBoundaryLoops()
{
    std::printf("boundary loops\n");
    const auto tri = retopo::computeStats(makeTriangle());
    CHECK(tri.boundaryLoops == 1);

    // Two disjoint triangles => two separate boundary loops.
    retopo::Mesh m;
    m.vertices = { { 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 },
        { 5, 0, 0 }, { 6, 0, 0 }, { 5, 1, 0 } };
    m.faces = { { 0, 1, 2 }, { 3, 4, 5 } };
    const auto two = retopo::computeStats(m);
    CHECK(two.boundaryLoops == 2);

    const auto cube = retopo::computeStats(makeCube());
    CHECK(cube.boundaryLoops == 0); // closed: no boundary
}

void testEdgeLengthCov()
{
    std::printf("edge length uniformity\n");
    const auto cube = retopo::computeStats(makeCube());
    CHECK(cube.edgeLengthCov < 1e-9); // all edges are length 2

    // Right isosceles triangle: edges 1, 1, sqrt(2) — non-uniform.
    const auto tri = retopo::computeStats(makeTriangle());
    CHECK(tri.edgeLengthCov > 0.1);
}

} // namespace

int main()
{
    testSingleTriangle();
    testTetrahedron();
    testCube();
    testNonManifold();
    testDuplicate();
    testDegenerate();
    testOutOfRange();
    testIsolated();
    testOrientationConflict();
    testConsistentOrientation();
    testBoundaryLoops();
    testEdgeLengthCov();

    if (g_failures == 0) {
        std::printf("\nAll mesh_stats tests passed.\n");
        return 0;
    }
    std::printf("\n%d check(s) failed.\n", g_failures);
    return 1;
}
