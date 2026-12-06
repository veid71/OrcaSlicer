#include <catch2/catch_all.hpp>
#include <algorithm>
#include "libslic3r/TriangleMesh.hpp"
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <ios>
#include <limits>
#include <sstream>
#include <string>
#include <tuple>
#include "libslic3r/Point.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_message.hpp>
#include <catch2/generators/catch_generators.hpp>
#include "libslic3r/Model.hpp"
#include "libslic3r/Format/STL.hpp"
#include "test_utils.hpp"
#include <boost/nowide/fstream.hpp>

using namespace Slic3r;

static inline std::string stl_path(const char* path)
{
	return std::string(TEST_DATA_DIR) + "/test_stl/" + path;
}

SCENARIO("Reading an STL file", "[stl]") {
	GIVEN("umlauts in the path of a binary STL file, Czech characters in the file name") {
        WHEN("STL file is read") {
			Slic3r::Model model;
			THEN("load should succeed") {
                REQUIRE(Slic3r::load_stl(stl_path("Geräte/20mmbox-čřšřěá.stl").c_str(), &model));
				REQUIRE(is_approx(model.objects.front()->volumes.front()->mesh().size(), Vec3d(20, 20, 20)));
            }
        }
    }
	GIVEN("in ASCII format") {
		WHEN("line endings LF") {
			Slic3r::Model model;
			THEN("load should succeed") {
				REQUIRE(Slic3r::load_stl(stl_path("ASCII/20mmbox-LF.stl").c_str(), &model));
				REQUIRE(is_approx(model.objects.front()->volumes.front()->mesh().size(), Vec3d(20, 20, 20)));
			}
		}
		WHEN("line endings CRLF") {
			Slic3r::Model model;
			THEN("load should succeed") {
				REQUIRE(Slic3r::load_stl(stl_path("ASCII/20mmbox-CRLF.stl").c_str(), &model));
				REQUIRE(is_approx(model.objects.front()->volumes.front()->mesh().size(), Vec3d(20, 20, 20)));
			}
		}
#if 0
		// ASCII STLs ending with just carriage returns are not supported. These were used by the old Macs, while the Unix based MacOS uses LFs as any other Unix.
		WHEN("line endings CR") {
			Slic3r::Model model;
			THEN("load should succeed") {
				REQUIRE(Slic3r::load_stl(stl_path("ASCII/20mmbox-CR.stl").c_str(), &model));
				REQUIRE(is_approx(model.objects.front()->volumes.front()->mesh().size(), Vec3d(20, 20, 20)));
			}
		}

#endif
		WHEN("nonstandard STL file (text after ending tags, invalid normals, for example infinities)") {
			Slic3r::Model model;
			THEN("load should succeed") {
				REQUIRE(Slic3r::load_stl(stl_path("ASCII/20mmbox-nonstandard.stl").c_str(), &model));
				REQUIRE(is_approx(model.objects.front()->volumes.front()->mesh().size(), Vec3d(20, 20, 20)));
			}
		}
	}
}

TEST_CASE("A binary STL whose facet bytes never exceed 127 is read as binary", "[stl]")
{
    const indexed_triangle_set cube = its_make_cube(10., 10., 10.);
    std::string stl(80, '\0');
    const auto append = [&stl](const auto &value) { stl.append(reinterpret_cast<const char *>(&value), sizeof(value)); };
    append(uint32_t(cube.indices.size()));
    const stl_normal zero_normal = stl_normal::Zero();
    for (const stl_triangle_vertex_indices &facet : cube.indices) {
        append(zero_normal);
        for (int i = 0; i < 3; ++i)
            append(cube.vertices[facet[i]]);
        append(uint16_t(0));
    }
    REQUIRE(std::none_of(stl.begin() + 84, stl.begin() + 84 + 128, [](unsigned char c) { return c > 127; }));

    ScopedTemporaryFile file(".stl");
    boost::nowide::ofstream(file.string(), std::ios::binary) << stl;
    Model model;
    REQUIRE(load_stl(file.string().c_str(), &model));
    REQUIRE(is_approx(model.objects.front()->volumes.front()->mesh().size(), Vec3d(10, 10, 10)));
}

// Every vertex of the loaded model is finite and within the loaders' range.
static bool vertices_in_range(const Model &model)
{
    for (const ModelObject *object : model.objects)
        for (const ModelVolume *volume : object->volumes)
            for (const stl_vertex &v : volume->mesh().its.vertices)
                if (!v.allFinite() || v.cwiseAbs().maxCoeff() > 1e9f)
                    return false;
    return true;
}

TEST_CASE("An ASCII STL skips the facets of a vertex that is not finite or out of range", "[STL][Regression]")
{
    // 1e40 is past the float range and parses as inf; 1e30 is a finite float whose scaled
    // coordinate would overflow coord_t. 1e5 mm is large, but a valid coordinate.
    const auto        row        = GENERATE(table<std::string, bool>({
        { "inf", false }, { "-1e40", false }, { "1e30", false }, { "-1e30", false }, { "1e5", true } }));
    const std::string coordinate = std::get<0>(row);
    const bool        valid      = std::get<1>(row);
    INFO("vertex x = " << coordinate);

    // A 10 mm cube whose last facet has the coordinate under test as the x of its first vertex. ASCII STL writes the
    // vertices per facet, so only that facet changes; the other facets keep the mesh connected, so it still loads.
    const indexed_triangle_set cube = its_make_cube(10., 10., 10.);
    std::ostringstream         stl;
    stl << "solid t\n";
    for (size_t f = 0; f < cube.indices.size(); ++f) {
        stl << "facet normal 0 0 0\nouter loop\n";
        for (int i = 0; i < 3; ++i) {
            const stl_vertex &v = cube.vertices[cube.indices[f][i]];
            stl << "vertex ";
            if (f + 1 == cube.indices.size() && i == 0)
                stl << coordinate;
            else
                stl << v.x();
            stl << " " << v.y() << " " << v.z() << "\n";
        }
        stl << "endloop\nendfacet\n";
    }
    stl << "endsolid t\n";

    ScopedTemporaryFile file(".stl");
    boost::nowide::ofstream(file.string(), std::ios::binary) << stl.str();
    Model model;
    // The facets without that vertex still load.
    REQUIRE(load_stl(file.string().c_str(), &model));
    CHECK(vertices_in_range(model));
    // Only a valid vertex is kept.
    CHECK((model.objects.front()->volumes.front()->mesh().bounding_box().max.x() > 1000.) == valid);
}

TEST_CASE("A binary STL skips the facet of a non-finite or out-of-range vertex", "[STL][Regression]")
{
    // Only NaN used to be skipped: an infinite or huge vertex reached the mesh.
    const float coordinate = GENERATE(std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), 1e30f);
    INFO("vertex x = " << coordinate);

    const indexed_triangle_set cube = its_make_cube(10., 10., 10.);
    std::string stl(80, '\0');
    const auto append = [&stl](const auto &value) { stl.append(reinterpret_cast<const char *>(&value), sizeof(value)); };
    append(uint32_t(cube.indices.size()));
    const stl_normal zero_normal = stl_normal::Zero();
    for (size_t f = 0; f < cube.indices.size(); ++f) {
        append(zero_normal);
        for (int i = 0; i < 3; ++i) {
            stl_vertex v = cube.vertices[cube.indices[f][i]];
            if (f + 1 == cube.indices.size() && i == 0)
                v.x() = coordinate;
            append(v);
        }
        append(uint16_t(0));
    }

    ScopedTemporaryFile file(".stl");
    boost::nowide::ofstream(file.string(), std::ios::binary) << stl;
    Model model;
    REQUIRE(load_stl(file.string().c_str(), &model));
    CHECK(vertices_in_range(model));
}
