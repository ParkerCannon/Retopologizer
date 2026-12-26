#include "retopologizer/io/obj_io.hpp"

#include <cctype>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <string>

namespace retopo {
namespace {

bool parseFaceVertex(const std::string& token, std::size_t vertexCount, std::size_t& out)
{
    if (token.empty())
        return false;
    const std::size_t slash = token.find('/');
    const std::string v = (slash == std::string::npos) ? token : token.substr(0, slash);
    if (v.empty())
        return false;

    long long idx = 0;
    try {
        idx = std::stoll(v);
    } catch (...) {
        return false;
    }

    if (idx > 0) {
        if (static_cast<std::size_t>(idx) > vertexCount)
            return false;
        out = static_cast<std::size_t>(idx) - 1;
        return true;
    }
    if (idx < 0) {
        const long long rel = static_cast<long long>(vertexCount) + idx;
        if (rel < 0)
            return false;
        out = static_cast<std::size_t>(rel);
        return true;
    }
    return false;
}

} // namespace

bool loadObj(const std::string& path, Mesh& out, std::string* error)
{
    std::ifstream in(path);
    if (!in) {
        if (error)
            *error = "cannot open input file: " + path;
        return false;
    }

    Mesh mesh;
    std::string line;
    std::size_t lineNo = 0;

    while (std::getline(in, line)) {
        ++lineNo;
        if (!line.empty() && line.back() == '\r')
            line.pop_back();

        std::size_t i = 0;
        while (i < line.size() && std::isspace(static_cast<unsigned char>(line[i])))
            ++i;
        if (i >= line.size() || line[i] == '#')
            continue;

        const char c = line[i];
        const bool hasArg = (i + 1 < line.size())
            && std::isspace(static_cast<unsigned char>(line[i + 1]));

        if (c == 'v' && hasArg) {
            std::istringstream ss(line.substr(i + 1));
            double x = 0.0, y = 0.0, z = 0.0;
            if (!(ss >> x >> y >> z)) {
                if (error) {
                    std::ostringstream msg;
                    msg << "malformed vertex at line " << lineNo;
                    *error = msg.str();
                }
                return false;
            }
            mesh.vertices.push_back({ x, y, z });
        } else if (c == 'f' && hasArg) {
            std::istringstream ss(line.substr(i + 1));
            std::vector<std::size_t> face;
            std::string token;
            while (ss >> token) {
                std::size_t idx = 0;
                if (!parseFaceVertex(token, mesh.vertices.size(), idx)) {
                    if (error) {
                        std::ostringstream msg;
                        msg << "malformed face index at line " << lineNo;
                        *error = msg.str();
                    }
                    return false;
                }
                face.push_back(idx);
            }
            if (face.size() >= 3)
                mesh.faces.push_back(std::move(face));
        }
    }

    if (mesh.vertices.empty() || mesh.faces.empty()) {
        if (error)
            *error = "mesh contains no usable geometry (v/f)";
        return false;
    }

    out = std::move(mesh);
    return true;
}

bool saveObj(const std::string& path, const Mesh& mesh, std::string* error)
{
    std::ofstream out(path);
    if (!out) {
        if (error)
            *error = "cannot open output file: " + path;
        return false;
    }

    out << "# Retopologizer\n";
    out << std::setprecision(10);

    for (const auto& v : mesh.vertices)
        out << "v " << v.x << ' ' << v.y << ' ' << v.z << '\n';

    for (const auto& f : mesh.faces) {
        out << 'f';
        for (const auto idx : f)
            out << ' ' << (idx + 1);
        out << '\n';
    }

    if (!out) {
        if (error)
            *error = "failed while writing output file: " + path;
        return false;
    }
    return true;
}

} // namespace retopo
