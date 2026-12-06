#include <array>
#include <catch2/catch_all.hpp>

#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_message.hpp>
#include <catch2/generators/catch_generators.hpp>
#include "libslic3r/BoundingBox.hpp"
#include "libslic3r/Color.hpp"
#include "libslic3r/TriangleMesh.hpp"
#include "libslic3r/Format/OBJ.hpp"

#include <boost/filesystem/operations.hpp>
#include <boost/filesystem/path.hpp>
#include <boost/nowide/fstream.hpp>
#include <string>
#include <tuple>
#include "libslic3r/Point.hpp"
#include <cstddef>

#include "test_utils.hpp"

using namespace Slic3r;
using Catch::Matchers::WithinAbs;

namespace {

struct LoadedObj
{
    bool         ok{false};
    TriangleMesh mesh;
    ObjInfo      info;
};

// Loads an OBJ made of the given lines, with a material library that defines material "a".
LoadedObj load_textured_obj(const std::string &body, const std::string &materials = "newmtl a\nKd 1 0 0\n")
{
    ScopedTemporaryFile obj(".obj");
    ScopedTemporaryFile mtl(".mtl");
    {
        boost::nowide::ofstream out(mtl.string());
        out << materials;
    }
    {
        boost::nowide::ofstream out(obj.string());
        out << "mtllib " << mtl.path().filename().string() << "\n" << body;
    }
    LoadedObj   loaded;
    std::string message;
    loaded.ok = load_obj(obj.string().c_str(), &loaded.mesh, loaded.info, message);
    return loaded;
}

// A tetrahedron with a material and two texture coordinates, (0.25, 0.5) and (0.75, 1).
// Only the first face and the vt lines are varied; the other three faces reference vt 1.
LoadedObj load_textured_tetrahedron(const std::string &first_face, const std::string &vts = "vt 0.25 0.5\nvt 0.75 1\n")
{
    return load_textured_obj("v 0 0 0\nv 10 0 0\nv 0 10 0\nv 0 0 10\n" + vts + "usemtl a\n" + first_face + "\n" +
                             "f 1/1 2/1 4/1\nf 1/1 4/1 3/1\nf 2/1 3/1 4/1\n");
}

// Texture coordinate n is (n / 10, n / 20), so a UV identifies the vt it came from.
void check_uv_is_vt(const Vec2f &uv, int vt)
{
    CHECK_THAT(uv.x(), WithinAbs(vt / 10., 1e-6));
    CHECK_THAT(uv.y(), WithinAbs(vt / 20., 1e-6));
}

} // namespace

TEST_CASE("An out-of-range texture index falls back to a zero UV and keeps the geometry", "[OBJ][Regression]")
{
    const LoadedObj loaded = load_textured_tetrahedron("f 1/1000000000 3/1 2/1");

    REQUIRE(loaded.ok);
    CHECK(loaded.mesh.facets_count() == 4);
    REQUIRE(loaded.info.uvs.size() == 4);
    const std::array<Vec2f, 3> &uv = loaded.info.uvs.front();
    CHECK_THAT(uv[0].x(), WithinAbs(0., 1e-6));
    CHECK_THAT(uv[0].y(), WithinAbs(0., 1e-6));
    CHECK_THAT(uv[1].x(), WithinAbs(0.25, 1e-6));
    CHECK_THAT(uv[1].y(), WithinAbs(0.5, 1e-6));
}

TEST_CASE("A face without texture indices loads among faces that have them", "[OBJ][Regression]")
{
    const LoadedObj loaded = load_textured_tetrahedron("f 1 3 2");

    REQUIRE(loaded.ok);
    CHECK(loaded.mesh.facets_count() == 4);
    // One UV entry per face, so later faces keep their own coordinates.
    REQUIRE(loaded.info.uvs.size() == 4);
    for (const Vec2f &uv : loaded.info.uvs.front()) {
        CHECK_THAT(uv.x(), WithinAbs(0., 1e-6));
        CHECK_THAT(uv.y(), WithinAbs(0., 1e-6));
    }
    CHECK_THAT(loaded.info.uvs[1][0].x(), WithinAbs(0.25, 1e-6));
    CHECK_THAT(loaded.info.uvs[1][0].y(), WithinAbs(0.5, 1e-6));
}

TEST_CASE("A negative texture index counts back from the last texture coordinate", "[OBJ]")
{
    // -1 is the most recent vt (0.75, 1), -2 the one before it (0.25, 0.5).
    const LoadedObj loaded = load_textured_tetrahedron("f 1/-2 3/-1 2/-1");

    REQUIRE(loaded.ok);
    CHECK(loaded.mesh.facets_count() == 4);
    REQUIRE(loaded.info.uvs.size() == 4);
    const std::array<Vec2f, 3> &uv = loaded.info.uvs.front();
    CHECK_THAT(uv[0].x(), WithinAbs(0.25, 1e-6));
    CHECK_THAT(uv[0].y(), WithinAbs(0.5, 1e-6));
    CHECK_THAT(uv[1].x(), WithinAbs(0.75, 1e-6));
    CHECK_THAT(uv[1].y(), WithinAbs(1., 1e-6));
}

TEST_CASE("Texture coordinates with a w component are kept", "[OBJ][Regression]")
{
    const LoadedObj loaded = load_textured_tetrahedron("f 1/1 3/2 2/2", "vt 0.25 0.5 0\nvt 0.75 1 0\n");

    REQUIRE(loaded.ok);
    CHECK(loaded.mesh.facets_count() == 4);
    REQUIRE(loaded.info.uvs.size() == 4);
    const std::array<Vec2f, 3> &uv = loaded.info.uvs.front();
    CHECK_THAT(uv[0].x(), WithinAbs(0.25, 1e-6));
    CHECK_THAT(uv[0].y(), WithinAbs(0.5, 1e-6));
    CHECK_THAT(uv[1].x(), WithinAbs(0.75, 1e-6));
    CHECK_THAT(uv[1].y(), WithinAbs(1., 1e-6));
}

TEST_CASE("A texture coordinate with w does not shift the indices of the ones after it", "[OBJ][Regression]")
{
    // The w on the first vt used to drop that line, so vt 2 resolved to the third coordinate.
    const LoadedObj loaded = load_textured_tetrahedron("f 1/2 3/3 2/-1", "vt 0.1 0.2 0\nvt 0.25 0.5\nvt 0.75 1\n");

    REQUIRE(loaded.ok);
    REQUIRE(loaded.info.uvs.size() == 4);
    const std::array<Vec2f, 3> &uv = loaded.info.uvs.front();
    CHECK_THAT(uv[0].x(), WithinAbs(0.25, 1e-6));
    CHECK_THAT(uv[0].y(), WithinAbs(0.5, 1e-6));
    CHECK_THAT(uv[1].x(), WithinAbs(0.75, 1e-6));
    CHECK_THAT(uv[1].y(), WithinAbs(1., 1e-6));
    CHECK_THAT(uv[2].x(), WithinAbs(0.75, 1e-6));
    CHECK_THAT(uv[2].y(), WithinAbs(1., 1e-6));
}

TEST_CASE("Both triangles of a quad take the texture coordinates of their own corners", "[OBJ][Regression]")
{
    const LoadedObj loaded = load_textured_obj("v 0 0 0\nv 10 0 0\nv 10 10 0\nv 0 10 0\n"
                                               "vt 0.1 0.05\nvt 0.2 0.1\nvt 0.3 0.15\nvt 0.4 0.2\n"
                                               "usemtl a\n"
                                               "f 1/1 2/2 3/3 4/4\n");

    REQUIRE(loaded.ok);
    REQUIRE(loaded.mesh.facets_count() == 2);
    REQUIRE(loaded.info.uvs.size() == 2);
    check_uv_is_vt(loaded.info.uvs[0][0], 1);
    check_uv_is_vt(loaded.info.uvs[0][1], 2);
    check_uv_is_vt(loaded.info.uvs[0][2], 3);
    check_uv_is_vt(loaded.info.uvs[1][0], 1);
    check_uv_is_vt(loaded.info.uvs[1][1], 3);
    check_uv_is_vt(loaded.info.uvs[1][2], 4);
}

TEST_CASE("Texture coordinates follow the corners of a mesh that is flipped on load", "[OBJ][Regression]")
{
    // The faces wind inwards, so the loader flips them. Vertex n uses vt n.
    const LoadedObj loaded = load_textured_obj("v 0 0 0\nv 10 0 0\nv 0 10 0\nv 0 0 10\n"
                                               "vt 0.1 0.05\nvt 0.2 0.1\nvt 0.3 0.15\nvt 0.4 0.2\n"
                                               "usemtl a\n"
                                               "f 1/1 2/2 3/3\nf 1/1 4/4 2/2\nf 1/1 3/3 4/4\nf 2/2 4/4 3/3\n");

    REQUIRE(loaded.ok);
    const indexed_triangle_set &its = loaded.mesh.its;
    CHECK(its_volume(its) > 0.f);
    REQUIRE(its.indices.size() == 4);
    REQUIRE(loaded.info.uvs.size() == 4);
    for (size_t face = 0; face < its.indices.size(); ++face)
        for (int corner = 0; corner < 3; ++corner)
            check_uv_is_vt(loaded.info.uvs[face][corner], its.indices[face][corner] + 1);
}

TEST_CASE("Numbers with a decimal point load when the process locale uses a decimal comma", "[OBJ][Regression]")
{
    // The GUI sets the process locale from its language. On macOS 13.3 to 14.0, strtod read that locale
    // inside the parser's CNumericLocalesSetter, so it dropped every vertex and the faces failed to load.
    ProcessCommaNumericLocale comma;
    if (! comma.apply())
        SKIP("no locale with a comma decimal separator is installed");
    const LoadedObj loaded = load_textured_obj("v 0.5 0.5 0.5 1 0.5 0.25\nv 10.5 0.5 0.5 1 0.5 0.25\n"
                                               "v 0.5 10.5 0.5 1 0.5 0.25\nv 0.5 0.5 10.5 1 0.5 0.25\n"
                                               "vt 0.25 0.5\n"
                                               "usemtl a\n"
                                               "f 1/1 3/1 2/1\nf 1/1 2/1 4/1\nf 1/1 4/1 3/1\nf 2/1 3/1 4/1\n",
                                               "newmtl a\nKd 0.5 0.25 0.125\n");

    REQUIRE(loaded.ok);
    REQUIRE(loaded.mesh.facets_count() == 4);
    const BoundingBoxf3 box = loaded.mesh.bounding_box();
    for (int axis = 0; axis < 3; ++axis) {
        CHECK_THAT(box.min[axis], WithinAbs(0.5, 1e-6));
        CHECK_THAT(box.max[axis], WithinAbs(10.5, 1e-6));
    }
    REQUIRE(loaded.info.vertex_colors.size() == 4);
    CHECK_THAT(loaded.info.vertex_colors.front()[1], WithinAbs(0.5, 1e-6));
    CHECK_THAT(loaded.info.vertex_colors.front()[2], WithinAbs(0.25, 1e-6));
    REQUIRE(loaded.info.face_colors.size() == 4);
    CHECK_THAT(loaded.info.face_colors.front()[0], WithinAbs(0.5, 1e-6));
    CHECK_THAT(loaded.info.face_colors.front()[2], WithinAbs(0.125, 1e-6));
    REQUIRE(loaded.info.uvs.size() == 4);
    CHECK_THAT(loaded.info.uvs.front()[0].x(), WithinAbs(0.25, 1e-6));
    CHECK_THAT(loaded.info.uvs.front()[0].y(), WithinAbs(0.5, 1e-6));
}

TEST_CASE("An OBJ loads only if its vertex coordinates are finite and in range", "[OBJ][Regression]")
{
    // 1e300 is past the float range and becomes inf; 1e30 is a finite float whose scaled
    // coordinate would overflow coord_t. 1e5 mm is large, but a valid coordinate.
    const auto        row        = GENERATE(table<std::string, bool>({
        { "inf", false }, { "1e300", false }, { "1e30", false }, { "-1e30", false }, { "1e5", true } }));
    const std::string coordinate = std::get<0>(row);
    const bool        valid      = std::get<1>(row);
    INFO("vertex x = " << coordinate);

    ScopedTemporaryFile obj(".obj");
    {
        boost::nowide::ofstream out(obj.string());
        out << "v " << coordinate << " 0 0\nv 10 0 0\nv 0 10 0\nv 0 0 10\nf 1 3 2\nf 1 2 4\nf 1 4 3\nf 2 3 4\n";
    }
    TriangleMesh mesh;
    ObjInfo      info;
    std::string  message;
    CHECK(load_obj(obj.string().c_str(), &mesh, info, message) == valid);
}

namespace {

// Writes model/m.obj, a tetrahedron in material "a" that names the given material library, and
// loads it. Returns whether it loaded; info.face_colors is filled only if the library was read.
bool load_obj_with_mtllib(const boost::filesystem::path &model_dir, const std::string &mtllib, ObjInfo &info)
{
    boost::filesystem::create_directories(model_dir);
    const boost::filesystem::path obj = model_dir / "m.obj";
    {
        boost::nowide::ofstream out(obj.string());
        out << "mtllib " << mtllib << "\nv 0 0 0\nv 10 0 0\nv 0 10 0\nv 0 0 10\nusemtl a\n"
               "f 1 3 2\nf 1 2 4\nf 1 4 3\nf 2 3 4\n";
    }
    TriangleMesh mesh;
    std::string  message;
    return load_obj(obj.string().c_str(), &mesh, info, message);
}

void write_material(const boost::filesystem::path &path)
{
    boost::filesystem::create_directories(path.parent_path());
    boost::nowide::ofstream out(path.string());
    out << "newmtl a\nKd 1 0 0\n";
}

} // namespace

TEST_CASE("A material library in a subfolder of the OBJ is read, with either separator", "[OBJ]")
{
    const std::string mtllib = GENERATE(std::string("materials/a.mtl"), std::string("materials\\a.mtl"), std::string("MATERIALS/A.mtl"));
    INFO("mtllib " << mtllib);
    ScopedTemporaryDir dir("orca_obj_mtl");
    write_material(dir.path() / "materials" / "a.mtl");

    ObjInfo info;
    REQUIRE(load_obj_with_mtllib(dir.path(), mtllib, info));
    CHECK(info.face_colors.size() == 4);
}

TEST_CASE("A material library in the folder above the OBJ is read", "[OBJ][Regression]")
{
    // Downloads often keep the OBJ in a subfolder, e.g. source/model.obj with mtllib ../model.mtl.
    const std::string mtllib = GENERATE(std::string("../a.mtl"), std::string("..\\a.mtl"));
    INFO("mtllib " << mtllib);
    ScopedTemporaryDir dir("orca_obj_mtl");
    write_material(dir.path() / "a.mtl");

    ObjInfo info;
    REQUIRE(load_obj_with_mtllib(dir.path() / "source", mtllib, info));
    CHECK(info.face_colors.size() == 4);
}

TEST_CASE("A material library far outside the OBJ's folder is not read, and the model still loads", "[OBJ][Regression]")
{
    // A network path would make Windows send the user's credentials to that host; a path more than
    // two folders above the OBJ's would read a file the model has no business with. Neither may be
    // looked up.
    ScopedTemporaryDir dir("orca_obj_mtl");
    const boost::filesystem::path outside = dir.path() / "outside.mtl";
    write_material(outside);
    // An empty value stands for the absolute path, which differs between runs.
    const std::string generated = GENERATE(std::string("\\\\host\\share\\outside.mtl"), std::string("//host/share/outside.mtl"),
                                           std::string("../../../outside.mtl"), std::string());
    const std::string mtllib    = generated.empty() ? outside.string() : generated;
    INFO("mtllib " << mtllib);

    ObjInfo info;
    REQUIRE(load_obj_with_mtllib(dir.path() / "a" / "b" / "model", mtllib, info));
    CHECK(info.face_colors.empty());
}
