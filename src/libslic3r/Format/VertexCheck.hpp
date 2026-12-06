#ifndef slic3r_Format_VertexCheck_hpp_
#define slic3r_Format_VertexCheck_hpp_

#include <Eigen/Core>

namespace Slic3r {

// A vertex coordinate that is not a finite number ("nan", "inf", or a literal past the
// float range, which parses as inf) crashes qhull in ModelVolume's convex hull while the
// file is still loading. A finite one past this bound (in mm, after the unit factor) is
// no printable model either, and scale_() of it can overflow coord_t when sliced.
constexpr float MAX_VERTEX_COORDINATE = 1e9f;

// Returns why a vertex read from a model file cannot be loaded, or nullptr if it can.
// The model loaders refuse the whole file on such a vertex. Takes Eigen's type rather than
// Vec3f so that admesh, which has its own identical stl_vertex, can use it without Point.hpp.
inline const char* invalid_vertex_reason(const Eigen::Matrix<float, 3, 1, Eigen::DontAlign> &v)
{
    if (! v.allFinite())
        return "Invalid vertex coordinate: not a finite number";
    if (v.cwiseAbs().maxCoeff() > MAX_VERTEX_COORDINATE)
        return "Invalid vertex coordinate: out of range";
    return nullptr;
}

} // namespace Slic3r

#endif /* slic3r_Format_VertexCheck_hpp_ */
