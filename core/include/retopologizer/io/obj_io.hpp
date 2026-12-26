#pragma once

#include "retopologizer/mesh.hpp"

#include <string>

namespace retopo {

// Loads Wavefront OBJ geometry (v / f), ignoring normals, UVs, materials.
// Faces are kept as polygons; the engine adapter triangulates as needed.
bool loadObj(const std::string& path, Mesh& out, std::string* error = nullptr);

// Writes vertices and polygon faces as a Wavefront OBJ (quads preserved).
bool saveObj(const std::string& path, const Mesh& mesh, std::string* error = nullptr);

} // namespace retopo
