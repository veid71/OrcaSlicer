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

TEST_CASE("A resource outside the model's folder does not resolve", "[ResourcePath][Regression]")
{
    // A network path would make Windows send the user's credentials to that host, so it is refused
    // before anything touches it. Any other path that leaves the folder falls back to a file of the
    // same name inside it, which does not exist here.
    ScopedTemporaryDir dir("orca_resource_path");
    const fs::path     model = dir.path() / "model";
    fs::create_directories(model);
    write_file(dir.path() / "secret.png");
    const std::string absolute       = (dir.path() / "secret.png").string();
    const std::string through_parent  = (model / ".." / "secret.png").string();

    const std::string reference = GENERATE_COPY(
        std::string("\\\\host\\share\\secret.png"), std::string("//host/share/secret.png"),
        std::string("file://host/share/secret.png"), std::string("../secret.png"), std::string("textures/../../secret.png"),
        absolute, through_parent);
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

TEST_CASE("A reference that leaves the folder falls back to a file of the same name inside it", "[ResourcePath]")
{
    ScopedTemporaryDir dir("orca_resource_path");
    const fs::path     model = dir.path() / "model";
    write_file(model / "a.png");

    const std::string reference = GENERATE(std::string("/elsewhere/a.png"), std::string("C:\\elsewhere\\a.png"), std::string("../a.png"));
    INFO("reference " << reference);
    const fs::path resolved = resource_path::resolve_external_resource_path(model, reference);
    REQUIRE_FALSE(resolved.empty());
    CHECK(same_file(resolved, model / "a.png"));
}

TEST_CASE("A resource file is read whole", "[ResourcePath]")
{
    ScopedTemporaryDir dir("orca_resource_path");
    write_file(dir.path() / "a.png", "abc");

    std::vector<unsigned char> data;
    REQUIRE(resource_path::read_resource_file(dir.path() / "a.png", data, "test"));
    CHECK(data == std::vector<unsigned char>{ 'a', 'b', 'c' });
}
