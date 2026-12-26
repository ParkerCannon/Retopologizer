#include "retopologizer/engines/autoremesher_engine.hpp"
#include "retopologizer/eval/mesh_stats.hpp"
#include "retopologizer/io/obj_io.hpp"
#include "retopologizer/pipeline/remesh_pipeline.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

const char* kVersion = "0.1.0";

struct Args {
    std::string input;
    std::string output;
    std::string report;

    // Batch / benchmark mode.
    std::string inputDir;
    std::string outDir;
    std::string csv;
    double targetRatio = 0.25;
    bool targetQuadsExplicit = false;

    retopo::RemeshParams params;
    bool quiet = false;
    bool noRetry = false;
    bool noRepair = false;
    bool showHelp = false;
};

struct ProgressState {
    std::atomic<int> last { -1 };
};

void onProgress(void* tag, float progress, const char* status)
{
    auto* state = static_cast<ProgressState*>(tag);
    const int pct = static_cast<int>(progress * 100.0f + 0.5f);
    if (state->last.exchange(pct) == pct)
        return;
    std::fprintf(stderr, "\r  %3d%%  %-48s", pct, status ? status : "");
    std::fflush(stderr);
}

void printUsage()
{
    std::printf(
        "Retopologizer %s - local automatic quad retopology\n\n"
        "Usage:\n"
        "  retopologizer -i input.obj -o output.obj [options]\n"
        "  retopologizer --input-dir <dir> --out-dir <dir> [--csv <path>] [options]\n\n"
        "Options:\n"
        "  -i, --input <path>        Input mesh (OBJ)\n"
        "  -o, --output <path>       Output mesh (OBJ, quads preserved)\n"
        "      --target-quads <n>    Target quad count (default 10000)\n"
        "      --edge-scaling <f>    Edge scaling factor (default 1.0)\n"
        "      --adaptivity <0..1>   Curvature-adaptive density (default 0 = uniform)\n"
        "      --anisotropy <0..1>   Curvature-adaptive elongation (default 1.0)\n"
        "      --sharp-edge <deg>    Sharp edge threshold (default 90)\n"
        "      --smooth-normal <deg> Smooth normal threshold (default 0)\n"
        "      --hard-surface        Tune for hard-surface / CAD input\n"
        "      --report <path>       Write a text quality report\n"
        "      --input-dir <dir>     Batch mode: remesh every .obj in <dir>\n"
        "      --out-dir <dir>       Batch mode: write <name>_retopo.obj here\n"
        "      --csv <path>          Batch mode: write a scorecard CSV\n"
        "      --target-ratio <f>    Batch mode: target quads = input triangles * f (default 0.25)\n"
        "      --quiet               Suppress progress output\n"
        "      --no-retry            Disable automatic retry on bad results\n"
        "      --no-repair           Disable input cleanup (weld/degenerate/duplicate)\n"
        "  -h, --help                Show this help\n"
        "      --version             Show version\n",
        kVersion);
}

bool parseDouble(const char* s, double& out)
{
    char* end = nullptr;
    const double v = std::strtod(s, &end);
    if (end == s || (end && *end != '\0'))
        return false;
    out = v;
    return true;
}

bool parseInt(const char* s, int& out)
{
    char* end = nullptr;
    const long v = std::strtol(s, &end, 10);
    if (end == s || (end && *end != '\0'))
        return false;
    out = static_cast<int>(v);
    return true;
}

bool parseArgs(int argc, char** argv, Args& args)
{
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&](const char* name) -> const char* {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "Error: %s requires a value\n", name);
                return nullptr;
            }
            return argv[++i];
        };

        if (a == "-h" || a == "--help") {
            args.showHelp = true;
        } else if (a == "--version") {
            std::printf("retopologizer %s\n", kVersion);
            std::exit(0);
        } else if (a == "-i" || a == "--input") {
            const char* v = next("--input");
            if (!v) return false;
            args.input = v;
        } else if (a == "-o" || a == "--output") {
            const char* v = next("--output");
            if (!v) return false;
            args.output = v;
        } else if (a == "--report") {
            const char* v = next("--report");
            if (!v) return false;
            args.report = v;
        } else if (a == "--target-quads") {
            const char* v = next("--target-quads");
            if (!v || !parseInt(v, args.params.targetQuads)) {
                std::fprintf(stderr, "Error: invalid --target-quads\n");
                return false;
            }
            args.targetQuadsExplicit = true;
        } else if (a == "--input-dir") {
            const char* v = next("--input-dir");
            if (!v) return false;
            args.inputDir = v;
        } else if (a == "--out-dir") {
            const char* v = next("--out-dir");
            if (!v) return false;
            args.outDir = v;
        } else if (a == "--csv") {
            const char* v = next("--csv");
            if (!v) return false;
            args.csv = v;
        } else if (a == "--target-ratio") {
            const char* v = next("--target-ratio");
            if (!v || !parseDouble(v, args.targetRatio)) {
                std::fprintf(stderr, "Error: invalid --target-ratio\n");
                return false;
            }
        } else if (a == "--edge-scaling") {
            const char* v = next("--edge-scaling");
            if (!v || !parseDouble(v, args.params.edgeScaling)) {
                std::fprintf(stderr, "Error: invalid --edge-scaling\n");
                return false;
            }
        } else if (a == "--adaptivity") {
            const char* v = next("--adaptivity");
            if (!v || !parseDouble(v, args.params.adaptivity)) {
                std::fprintf(stderr, "Error: invalid --adaptivity\n");
                return false;
            }
        } else if (a == "--anisotropy") {
            const char* v = next("--anisotropy");
            if (!v || !parseDouble(v, args.params.anisotropy)) {
                std::fprintf(stderr, "Error: invalid --anisotropy\n");
                return false;
            }
        } else if (a == "--sharp-edge") {
            const char* v = next("--sharp-edge");
            if (!v || !parseDouble(v, args.params.sharpEdgeDegrees)) {
                std::fprintf(stderr, "Error: invalid --sharp-edge\n");
                return false;
            }
        } else if (a == "--smooth-normal") {
            const char* v = next("--smooth-normal");
            if (!v || !parseDouble(v, args.params.smoothNormalDegrees)) {
                std::fprintf(stderr, "Error: invalid --smooth-normal\n");
                return false;
            }
        } else if (a == "--hard-surface") {
            args.params.modelType = retopo::ModelType::HardSurface;
        } else if (a == "--quiet") {
            args.quiet = true;
        } else if (a == "--no-retry") {
            args.noRetry = true;
        } else if (a == "--no-repair") {
            args.noRepair = true;
        } else {
            std::fprintf(stderr, "Error: unknown option %s\n", a.c_str());
            return false;
        }
    }
    return true;
}

// ---------------------------------------------------------------------------
// Batch / benchmark mode: remesh every .obj in a directory and emit a
// scorecard (text + optional CSV). This is the seed of the M1 benchmark
// harness and the quickest way to spot regressions across a corpus.
// ---------------------------------------------------------------------------
int runBatch(const Args& args)
{
    namespace fs = std::filesystem;

    std::error_code ec;
    if (!fs::is_directory(args.inputDir, ec)) {
        std::fprintf(stderr, "Error: --input-dir is not a directory: %s\n",
            args.inputDir.c_str());
        return 2;
    }

    const std::string outDir = args.outDir.empty()
        ? (fs::path(args.inputDir) / "retopologized").string()
        : args.outDir;
    fs::create_directories(outDir, ec);
    if (ec) {
        std::fprintf(stderr, "Error: cannot create output dir %s: %s\n",
            outDir.c_str(), ec.message().c_str());
        return 1;
    }

    std::vector<fs::path> files;
    for (const auto& entry : fs::directory_iterator(args.inputDir, ec)) {
        if (!entry.is_regular_file())
            continue;
        std::string ext = entry.path().extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (ext == ".obj")
            files.push_back(entry.path());
    }
    std::sort(files.begin(), files.end());

    if (files.empty()) {
        std::fprintf(stderr, "Error: no .obj files found in %s\n", args.inputDir.c_str());
        return 1;
    }

    struct Row {
        std::string name;
        std::size_t inTriangles = 0;
        std::size_t outFaces = 0;
        std::size_t outQuads = 0;
        double purity = 0.0;
        bool closed = false;
        bool valid = false;
        bool repaired = false;
        int attempts = 0;
        double seconds = 0.0;
    };

    std::printf("Batch: %zu file(s) from %s\n", files.size(), args.inputDir.c_str());
    std::printf("Output: %s\n\n", outDir.c_str());
    std::printf("%-18s %8s %8s %8s %7s %6s %4s %5s %7s\n",
        "file", "in_tris", "faces", "quads", "purity", "closed", "rep", "tries", "time");
    std::printf("%-18s %8s %8s %8s %7s %6s %4s %5s %7s\n",
        "----", "-------", "-----", "-----", "------", "------", "----", "-----", "----");

    retopo::AutoRemesherEngine engine;
    std::vector<Row> rows;
    int failures = 0;
    double totalSeconds = 0.0;

    for (const auto& path : files) {
        const std::string fileName = path.filename().string();

        retopo::Mesh input;
        std::string error;
        if (!retopo::loadObj(path.string(), input, &error)) {
            std::fprintf(stderr, "  FAIL %s: %s\n", fileName.c_str(), error.c_str());
            ++failures;
            continue;
        }

        retopo::RemeshParams params = args.params;
        params.quiet = true;
        if (!args.targetQuadsExplicit) {
            const long long scaled =
                static_cast<long long>(input.triangleCount() * args.targetRatio);
            params.targetQuads = static_cast<int>(std::max<long long>(50, scaled));
        }

        retopo::PipelineOptions options;
        options.params = params;
        options.allowRetry = !args.noRetry;
        options.repairInput = !args.noRepair;

        const auto start = std::chrono::steady_clock::now();
        const auto pipeline = retopo::runPipeline(engine, input, options, nullptr, nullptr);
        const double seconds = std::chrono::duration<double>(
            std::chrono::steady_clock::now() - start)
                                   .count();
        const auto& result = pipeline.result;

        if (!result.ok) {
            std::fprintf(stderr, "  FAIL %s: %s\n", fileName.c_str(),
                result.diagnostics.c_str());
            ++failures;
            continue;
        }

        const std::string outPath = (fs::path(outDir)
            / (path.stem().string() + "_retopo.obj"))
                                        .string();
        if (!retopo::saveObj(outPath, result.mesh, &error)) {
            std::fprintf(stderr, "  FAIL %s: %s\n", fileName.c_str(), error.c_str());
            ++failures;
            continue;
        }

        const auto stats = retopo::computeStats(result.mesh);
        Row row;
        row.name = fileName;
        row.inTriangles = input.triangleCount();
        row.outFaces = stats.faces;
        row.outQuads = stats.quads;
        row.purity = stats.quadRatio;
        row.closed = stats.closed;
        row.valid = stats.structurallySound;
        row.repaired = pipeline.repaired;
        row.attempts = pipeline.attempts;
        row.seconds = seconds;
        totalSeconds += seconds;
        rows.push_back(row);

        std::printf("%-18s %8zu %8zu %8zu %6.1f%% %6s %4s %5d %6.2fs\n",
            fileName.c_str(), row.inTriangles, row.outFaces, row.outQuads,
            row.purity * 100.0, row.closed ? "yes" : "no",
            row.repaired ? "yes" : "no", row.attempts, row.seconds);
    }

    double puritySum = 0.0;
    std::size_t validCount = 0;
    for (const auto& row : rows) {
        puritySum += row.purity;
        if (row.valid)
            ++validCount;
    }
    const double avgPurity = rows.empty() ? 0.0 : puritySum / rows.size();

    std::printf("\nSummary: %zu/%zu valid, avg purity %.1f%%, total %.2fs",
        validCount, rows.size(), avgPurity * 100.0, totalSeconds);
    if (failures > 0)
        std::printf(", %d failure(s)", failures);
    std::printf("\n");

    if (!args.csv.empty()) {
        std::ofstream csv(args.csv);
        if (!csv) {
            std::fprintf(stderr, "Error: cannot write CSV %s\n", args.csv.c_str());
            return 1;
        }
        csv << "file,in_triangles,out_faces,out_quads,purity,closed,valid,repaired,attempts,seconds\n";
        for (const auto& row : rows) {
            csv << row.name << ',' << row.inTriangles << ',' << row.outFaces << ','
                << row.outQuads << ',' << row.purity << ','
                << (row.closed ? "yes" : "no") << ','
                << (row.valid ? "yes" : "no") << ','
                << (row.repaired ? "yes" : "no") << ',' << row.attempts << ','
                << row.seconds << '\n';
        }
        std::printf("CSV: %s\n", args.csv.c_str());
    }

    return failures == 0 ? 0 : 1;
}

} // namespace

int main(int argc, char** argv)
{
    Args args;
    if (!parseArgs(argc, argv, args))
        return 2;

    if (args.showHelp) {
        printUsage();
        return 0;
    }

    if (!args.inputDir.empty())
        return runBatch(args);

    if (args.input.empty()) {
        printUsage();
        return 2;
    }
    if (args.output.empty()) {
        std::fprintf(stderr, "Error: --output is required\n");
        return 2;
    }

    const auto wallStart = std::chrono::steady_clock::now();

    retopo::Mesh input;
    std::string error;
    if (!retopo::loadObj(args.input, input, &error)) {
        std::fprintf(stderr, "Error: %s\n", error.c_str());
        return 1;
    }

    const auto inStats = retopo::computeStats(input);

    std::printf("Input : %s\n", args.input.c_str());
    std::printf("        %zu vertices, %zu faces (%zu triangles)\n",
        input.vertices.size(), input.faceCount(), input.triangleCount());
    std::printf("        %s\n", inStats.structurallySound
            ? "structurally sound"
            : "has structural defects (see report)");

    args.params.quiet = args.quiet;

    retopo::AutoRemesherEngine engine;
    ProgressState progress;

    retopo::PipelineOptions options;
    options.params = args.params;
    options.allowRetry = !args.noRetry;
    options.repairInput = !args.noRepair;

    const auto pipeline = retopo::runPipeline(engine, input, options,
        args.quiet ? nullptr : &onProgress,
        args.quiet ? nullptr : &progress);
    const auto& result = pipeline.result;

    if (!args.quiet)
        std::fprintf(stderr, "\n");

    if (!result.ok) {
        std::fprintf(stderr, "Remesh failed for %s\n%s\n", args.input.c_str(),
            result.diagnostics.c_str());
        return 1;
    }

    if (!retopo::saveObj(args.output, result.mesh, &error)) {
        std::fprintf(stderr, "Error: %s\n", error.c_str());
        return 1;
    }

    const double wallSeconds = std::chrono::duration<double>(
        std::chrono::steady_clock::now() - wallStart)
                                   .count();

    const auto outStats = retopo::computeStats(result.mesh);

    std::printf("Output: %s\n", args.output.c_str());
    std::printf("        %zu vertices, %zu faces (%zu quads, %zu non-quads)\n",
        result.mesh.vertices.size(), result.mesh.faceCount(),
        result.mesh.quadCount(), result.mesh.nonQuadCount());
    std::printf("Quality: %.1f%% quads | %s | %s\n",
        outStats.quadRatio * 100.0,
        outStats.closed ? "closed" : "open",
        outStats.structurallySound ? "valid" : "defects");
    std::printf("Engine : %d attempt(s), score %.1f\n",
        pipeline.attempts, pipeline.score);
    if (pipeline.repaired)
        std::printf("Repair : %s\n", pipeline.repairSummary.c_str());
    std::printf("Time  : %.2f s\n", wallSeconds);

    if (!args.report.empty()) {
        std::ofstream out(args.report);
        if (!out) {
            std::fprintf(stderr, "Error: cannot write report %s\n", args.report.c_str());
            return 1;
        }
        out << "Retopologizer report\n"
            << "====================\n\n"
            << "input: " << args.input << "\n"
            << "output: " << args.output << "\n"
            << "target_quads: " << args.params.targetQuads << "\n"
            << "edge_scaling: " << args.params.edgeScaling << "\n"
            << "adaptivity: " << args.params.adaptivity << "\n"
            << "anisotropy: " << args.params.anisotropy << "\n"
            << "sharp_edge_deg: " << args.params.sharpEdgeDegrees << "\n"
            << "smooth_normal_deg: " << args.params.smoothNormalDegrees << "\n"
            << "model_type: "
            << (args.params.modelType == retopo::ModelType::HardSurface ? "hard-surface" : "organic")
            << "\n\n"
            << "input_vertices: " << input.vertices.size() << "\n"
            << "input_faces: " << input.faceCount() << "\n"
            << "input_triangles: " << input.triangleCount() << "\n"
            << "output_vertices: " << result.mesh.vertices.size() << "\n"
            << "output_faces: " << result.mesh.faceCount() << "\n"
            << "output_quads: " << result.mesh.quadCount() << "\n"
            << "output_non_quads: " << result.mesh.nonQuadCount() << "\n"
            << "repaired_input: " << (pipeline.repaired ? "yes" : "no") << "\n";
        if (pipeline.repaired)
            out << "repair_summary: " << pipeline.repairSummary << "\n";
        out << "attempts: " << pipeline.attempts << "\n"
            << "wall_seconds: " << wallSeconds << "\n\n";

        auto writeStats = [&out](const char* prefix, const retopo::MeshStats& s) {
            out << prefix << "quad_ratio: " << s.quadRatio << "\n"
                << prefix << "closed: " << (s.closed ? "yes" : "no") << "\n"
                << prefix << "manifold: " << (s.manifold ? "yes" : "no") << "\n"
                << prefix << "consistently_oriented: " << (s.consistentlyOriented ? "yes" : "no") << "\n"
                << prefix << "boundary_edges: " << s.boundaryEdges << "\n"
                << prefix << "boundary_loops: " << s.boundaryLoops << "\n"
                << prefix << "non_manifold_edges: " << s.nonManifoldEdges << "\n"
                << prefix << "orientation_conflicts: " << s.orientationConflicts << "\n"
                << prefix << "edge_length_cov: " << s.edgeLengthCov << "\n"
                << prefix << "degenerate_faces: " << s.degenerateFaces << "\n"
                << prefix << "duplicate_faces: " << s.duplicateFaces << "\n"
                << prefix << "isolated_vertices: " << s.isolatedVertices << "\n"
                << prefix << "out_of_range_indices: " << s.outOfRangeIndices << "\n"
                << prefix << "structurally_sound: " << (s.structurallySound ? "yes" : "no") << "\n";
        };

        out << "input structure:\n";
        writeStats("  ", inStats);
        out << "\noutput structure:\n";
        writeStats("  ", outStats);
        out << "\npipeline:\n"
            << "  " << pipeline.summary << "\n"
            << "\nengine diagnostics:\n"
            << result.diagnostics;
        std::printf("Report: %s\n", args.report.c_str());
    }

    return 0;
}
