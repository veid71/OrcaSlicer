#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "libslic3r/Format/ResourcePathUtils.hpp"

#include "test_utils.hpp"

#include <boost/filesystem/operations.hpp>
#include <boost/filesystem/path.hpp>
#include <boost/nowide/fstream.hpp>

#include <ios>
#include <string>
#include <vector>

using namespace Slic3r;
namespace fs = boost::filesystem;

namespace {

void write_file(const fs::path &path, const std::string &content = "x")
{
    fs::create_directories(path.parent_path());
    boost::nowide::ofstream out(path.string(), std::ios::binary);
    out << content;
}

bool same_file(const fs::path &a, const fs::path &b) { return fs::equivalent(a, b); }

} // namespace

TEST_CASE("A resource inside the model's folder resolves", "[ResourcePath]")
{
    ScopedTemporaryDir dir("orca_resource_path");
    const fs::path     model = dir.path() / "model";
    write_file(model / "textures" / "a.png");
    write_file(model / "a.mtl");

    const std::string reference = GENERATE(std::string("textures/a.png"), std::string("textures\\a.png"),
                                           std::string("./textures/a.png"), std::string("TEXTURES/A.png"));
    INFO("reference " << reference);
    const fs::path resolved = resource_path::resolve_external_resource_path(model, reference);
    REQUIRE_FALSE(resolved.empty());
    CHECK(same_file(resolved, model / "textures" / "a.png"));

    const fs::path mtl = resource_path::resolve_resource_in_directory(model, "a.mtl");
    REQUIRE_FALSE(mtl.empty());
    CHECK(same_file(mtl, model / "a.mtl"));
}

TEST_CASE("An absolute reference into the model's folder resolves", "[ResourcePath]")
{
    ScopedTemporaryDir dir("orca_resource_path");
    write_file(dir.path() / "textures" / "a.png");

    const fs::path resolved = resource_path::resolve_resource_in_directory(dir.path(), (dir.path() / "textures" / "a.png").string());
    REQUIRE_FALSE(resolved.empty());
    CHECK(same_file(resolved, dir.path() / "textures" / "a.png"));
}

TEST_CASE("A resource up to two folders above the model's folder resolves", "[ResourcePath][Regression]")
{
    // Downloads keep the model and its textures in sibling folders, e.g. source/model.obj with
    // map_Kd ../textures/a.png.
    ScopedTemporaryDir dir("orca_resource_path");
    const fs::path     model = dir.path() / "pack" / "source";
    fs::create_directories(model);
    write_file(dir.path() / "pack" / "textures" / "a.png");
    write_file(dir.path() / "b.png");

    CHECK(same_file(resource_path::resolve_external_resource_path(model, "../textures/a.png"), dir.path() / "pack" / "textures" / "a.png"));
    CHECK(same_file(resource_path::resolve_external_resource_path(model, "..\\textures\\a.png"), dir.path() / "pack" / "textures" / "a.png"));
    CHECK(same_file(resource_path::resolve_external_resource_path(model, "../../b.png"), dir.path() / "b.png"));
    CHECK(same_file(resource_path::resolve_external_resource_path(model, (dir.path() / "b.png").string()), dir.path() / "b.png"));
}

TEST_CASE("A resource outside the allowed folders does not resolve", "[ResourcePath][Regression]")
{
    // A network path would make Windows send the user's credentials to that host, so it is refused
    // before anything touches it. A path more than two folders above the model's folder falls back
    // to a file of the same name near it, which does not exist here.
    ScopedTemporaryDir dir("orca_resource_path");
    const fs::path     model = dir.path() / "a" / "b" / "model";
    fs::create_directories(model);
    write_file(dir.path() / "secret.png");

    // The generated values outlive this run's temporary folder, so the absolute references are
    // spelled here: "<abs>" is the file's absolute path, "<abs-up>" the same reached through "..".
    const std::string generated = GENERATE(
        std::string("\\\\host\\share\\secret.png"), std::string("//host/share/secret.png"),
        std::string("\\\\?\\C:\\secret.png"), std::string("\\\\.\\C:\\secret.png"),
        std::string("file://host/share/secret.png"),
        std::string("../../../secret.png"), std::string("textures/../../../../secret.png"),
        std::string("<abs>"), std::string("<abs-up>"));
    const std::string reference = generated == "<abs>"    ? (dir.path() / "secret.png").string() :
                                  generated == "<abs-up>" ? (model / ".." / ".." / ".." / "secret.png").string() :
                                                            generated;
    INFO("reference " << reference);
    CHECK(resource_path::resolve_external_resource_path(model, reference).empty());
}

TEST_CASE("A network reference does not fall back to a file of the same name", "[ResourcePath][Regression]")
{
    ScopedTemporaryDir dir("orca_resource_path");
    write_file(dir.path() / "a.png");

    const std::string reference = GENERATE(std::string("\\\\host\\share\\a.png"), std::string("file://host/share/a.png"));
    INFO("reference " << reference);
    CHECK(resource_path::resolve_external_resource_path(dir.path(), reference).empty());
}

TEST_CASE("A reference that leaves the allowed folders falls back to a file of the same name near the model", "[ResourcePath]")
{
    ScopedTemporaryDir dir("orca_resource_path");
    const fs::path     model = dir.path() / "a" / "b" / "model";
    const std::string  where = GENERATE(std::string("x.png"), std::string("textures/x.png"), std::string("../textures/x.png"));
    const fs::path     file  = (model / where).lexically_normal();
    write_file(file);

    const std::string reference = GENERATE(std::string("/elsewhere/x.png"), std::string("C:\\elsewhere\\x.png"),
                                           std::string("../../../x.png"), std::string("missing/x.png"));
    INFO("file " << file << ", reference " << reference);
    const fs::path resolved = resource_path::resolve_external_resource_path(model, reference);
    REQUIRE_FALSE(resolved.empty());
    CHECK(same_file(resolved, file));
}

TEST_CASE("A model may open its own files but not one on a network path", "[ResourcePath][Regression]")
{
    // Assimp opens the buffers and images a glTF/FBX/DAE names through this check.
    CHECK(resource_path::may_open_model_resource("/models/a.gltf", "/models/a.bin"));
    CHECK(resource_path::may_open_model_resource("C:\\models\\a.gltf", "C:\\models\\..\\b.bin"));
    CHECK_FALSE(resource_path::may_open_model_resource("/models/a.gltf", "\\\\host\\share\\a.bin"));
    CHECK_FALSE(resource_path::may_open_model_resource("/models/a.gltf", "//host/share/a.bin"));
    CHECK_FALSE(resource_path::may_open_model_resource("/models/a.gltf", "file://host/share/a.bin"));
    CHECK_FALSE(resource_path::may_open_model_resource("/models/a.gltf", "%5C%5Chost%5Cshare%5Ca.bin"));
    // A model the user opened from a share may read its own folder there, and nothing else.
    CHECK(resource_path::may_open_model_resource("\\\\nas\\models\\a.gltf", "\\\\nas\\models\\a.gltf"));
    CHECK(resource_path::may_open_model_resource("\\\\nas\\models\\a.gltf", "\\\\NAS\\models\\tex\\a.png"));
    CHECK_FALSE(resource_path::may_open_model_resource("\\\\nas\\models\\a.gltf", "\\\\nas\\models\\..\\other\\a.bin"));
    CHECK_FALSE(resource_path::may_open_model_resource("\\\\nas\\models\\a.gltf", "\\\\evil\\models\\a.bin"));
}


TEST_CASE("A resource file is read whole", "[ResourcePath]")
{
    ScopedTemporaryDir dir("orca_resource_path");
    write_file(dir.path() / "a.png", "abc");

    std::vector<unsigned char> data;
    REQUIRE(resource_path::read_resource_file(dir.path() / "a.png", data, "test"));
    CHECK(data == std::vector<unsigned char>{ 'a', 'b', 'c' });
}
