#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "libslic3r/Model.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/StackCopies.hpp"
#include "libslic3r/TriangleMesh.hpp"

#include <cmath>
#include <set>
#include <string>
#include <vector>

using namespace Slic3r;
using Catch::Matchers::WithinAbs;

namespace {

// An object of one 20 x 20 x `height` box, on the bed
ModelObject *add_box(Model &model, double height)
{
    ModelObject *object = model.add_object();
    object->add_volume(TriangleMesh(its_make_cube(20., 20., height)));
    object->add_instance();
    object->ensure_on_bed();
    return object;
}

// 0.2 mm layers, separators of 2 layers of filament 2
StackCopiesParams params(int copies)
{
    StackCopiesParams p;
    p.copies             = copies;
    p.separator_filament = 2;
    p.separator_layers   = 2;
    p.layer_height       = 0.2;
    p.first_layer_height = 0.2;
    return p;
}

// The Z span on the bed of `volume` of `object`'s first instance
std::pair<double, double> z_span(const ModelObject &object, const ModelVolume &volume)
{
    const BoundingBoxf3 box = volume.mesh().transformed_bounding_box(object.instances.front()->get_matrix() * volume.get_matrix());
    return {box.min.z(), box.max.z()};
}

bool on_layer_grid(double z) { return std::abs(z / 0.2 - std::round(z / 0.2)) < 1e-4; }

} // namespace

TEST_CASE("Stacked copies sit on separators of the separator filament", "[StackCopies]")
{
    // A 5 mm box, three copies: copy 2 on a 0.4 mm separator at 5 mm, copy 3 one copy and separator higher.
    Model        model;
    ModelObject *object = add_box(model, 5.);
    const StackCopiesResult result = stack_object_copies(*object, params(3));
    REQUIRE(result.status == StackCopiesResult::Status::Stacked);
    CHECK(result.flat);
    CHECK_THAT(result.height, WithinAbs(3 * 5. + 2 * 0.4, 1e-6));

    // The original, then per copy its separator and the copied box
    REQUIRE(object->volumes.size() == 5);
    const ModelVolume &separator1 = *object->volumes[1];
    const ModelVolume &copy2      = *object->volumes[2];
    const ModelVolume &separator2 = *object->volumes[3];
    const ModelVolume &copy3      = *object->volumes[4];
    for (const ModelVolume *separator : {&separator1, &separator2}) {
        CHECK(separator->is_model_part());
        REQUIRE(separator->config.has("extruder"));
        CHECK(separator->config.extruder() == 2);
    }
    CHECK_FALSE(copy2.config.has("extruder"));

    CHECK_THAT(z_span(*object, separator1).first, WithinAbs(5., 1e-4));
    CHECK_THAT(z_span(*object, separator1).second, WithinAbs(5.4, 1e-4));
    CHECK_THAT(z_span(*object, copy2).first, WithinAbs(5.4, 1e-4));
    CHECK_THAT(z_span(*object, copy2).second, WithinAbs(10.4, 1e-4));
    CHECK_THAT(z_span(*object, separator2).first, WithinAbs(10.4, 1e-4));
    CHECK_THAT(z_span(*object, copy3).first, WithinAbs(10.8, 1e-4));

    // The separator covers the box's footprint.
    const BoundingBoxf3 separator_box = separator1.mesh().transformed_bounding_box(object->instances.front()->get_matrix() * separator1.get_matrix());
    const BoundingBoxf3 box           = object->volumes[0]->mesh().transformed_bounding_box(object->instances.front()->get_matrix() * object->volumes[0]->get_matrix());
    CHECK_THAT(separator_box.min.x(), WithinAbs(box.min.x(), 1e-3));
    CHECK_THAT(separator_box.max.y(), WithinAbs(box.max.y(), 1e-3));

    REQUIRE(object->config.has("interface_shells"));
    CHECK(object->config.get().opt_bool("interface_shells"));
}

TEST_CASE("A copy whose height is not whole layers starts its separator on the layer grid", "[StackCopies]")
{
    Model        model;
    ModelObject *object = add_box(model, 5.13);
    REQUIRE(stack_object_copies(*object, params(3)).status == StackCopiesResult::Status::Stacked);
    for (size_t idx = 1; idx < object->volumes.size(); ++idx) {
        INFO(object->volumes[idx]->name);
        CHECK(on_layer_grid(z_span(*object, *object->volumes[idx]).first));
    }
    // The separator starts at the layer boundary nearest the box's top: no slicing plane falls between them.
    CHECK(std::abs(z_span(*object, *object->volumes[1]).first - 5.13) <= 0.1 + 1e-6);
}

TEST_CASE("Stacking keeps a turned instance's copies above it on the bed", "[StackCopies]")
{
    Model        model;
    ModelObject *object = add_box(model, 4.);
    object->instances.front()->set_rotation(Vec3d(0., 0., M_PI / 4.));
    object->instances.front()->set_scaling_factor(Vec3d(1., 1., 1.5)); // 6 mm high on the bed
    REQUIRE(stack_object_copies(*object, params(2)).status == StackCopiesResult::Status::Stacked);
    CHECK_THAT(z_span(*object, *object->volumes[1]).first, WithinAbs(6., 1e-4));
    CHECK_THAT(z_span(*object, *object->volumes[2]).first, WithinAbs(6.4, 1e-4));
    CHECK_THAT(z_span(*object, *object->volumes[2]).second, WithinAbs(12.4, 1e-4));
}

TEST_CASE("Stacking leaves an object it can't stack unchanged", "[StackCopies]")
{
    SECTION("variable layer height")
    {
        Model        model;
        ModelObject *object = add_box(model, 5.);
        object->layer_height_profile.set({0., 0.2, 5., 0.1});
        CHECK(stack_object_copies(*object, params(2)).status == StackCopiesResult::Status::CustomLayering);
        CHECK(object->volumes.size() == 1);
    }
    SECTION("instances turned differently")
    {
        Model        model;
        ModelObject *object = add_box(model, 5.);
        object->add_instance()->set_rotation(Vec3d(M_PI / 2., 0., 0.));
        CHECK(stack_object_copies(*object, params(2)).status == StackCopiesResult::Status::MixedInstances);
        CHECK(object->volumes.size() == 1);
    }
    SECTION("fewer than two copies")
    {
        Model        model;
        ModelObject *object = add_box(model, 5.);
        CHECK(stack_object_copies(*object, params(1)).status == StackCopiesResult::Status::BadParams);
        CHECK(object->volumes.size() == 1);
    }
}

TEST_CASE("A part narrower at the top than at the bottom is reported as not flat", "[StackCopies]")
{
    Model        model;
    ModelObject *object = model.add_object();
    object->add_volume(TriangleMesh(its_make_pyramid(20.f, 10.f)));
    object->add_instance();
    object->ensure_on_bed();
    const StackCopiesResult result = stack_object_copies(*object, params(2));
    REQUIRE(result.status == StackCopiesResult::Status::Stacked);
    CHECK_FALSE(result.flat);
}

TEST_CASE("The stack height counts each copy and separator", "[StackCopies]")
{
    CHECK_THAT(stacked_height(5., params(1)), WithinAbs(5., 1e-9)); // not a stack
    CHECK_THAT(stacked_height(5., params(2)), WithinAbs(10.4, 1e-9));
    CHECK_THAT(stacked_height(5., params(4)), WithinAbs(4 * 5. + 3 * 0.4, 1e-9));
}

TEST_CASE("A mirrored instance's separator faces outwards", "[StackCopies]")
{
    Model        model;
    ModelObject *object = add_box(model, 5.);
    object->instances.front()->set_mirror(Vec3d(-1., 1., 1.));
    REQUIRE(stack_object_copies(*object, params(2)).status == StackCopiesResult::Status::Stacked);
    CHECK(its_volume(object->volumes[1]->mesh().its) > 0.f);
    CHECK_THAT(z_span(*object, *object->volumes[2]).first, WithinAbs(5.4, 1e-4));
}

TEST_CASE("Every stacked copy is a volume of its own", "[StackCopies]")
{
    // The slicer keeps the slices of a volume by its ID: a copy sharing the original's would print as the original.
    Model        model;
    ModelObject *object = add_box(model, 5.);
    REQUIRE(stack_object_copies(*object, params(3)).status == StackCopiesResult::Status::Stacked);
    std::set<size_t> ids;
    for (const ModelVolume *volume : object->volumes) {
        ids.insert(volume->id().id);
        ids.insert(volume->config.id().id);
    }
    CHECK(ids.size() == 2 * object->volumes.size());
}
