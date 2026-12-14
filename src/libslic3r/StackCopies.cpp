#include "StackCopies.hpp"

#include "ClipperUtils.hpp"
#include "ExPolygon.hpp"
#include "Geometry.hpp"
#include "Model.hpp"
#include "ObjectID.hpp"
#include "PrintConfig.hpp"
#include "Tesselate.hpp"
#include "TriangleMesh.hpp"
#include "TriangleMeshSlicer.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <vector>

namespace Slic3r {

namespace {

// A closed mesh of `polys` extruded from `z0` up to `z1`.
indexed_triangle_set extrude_expolygons(const ExPolygons &polys, double z0, double z1)
{
    indexed_triangle_set its;
    auto add_triangle = [&its](const Vec3d &a, const Vec3d &b, const Vec3d &c) {
        const int idx = int(its.vertices.size());
        its.vertices.emplace_back(a.cast<float>());
        its.vertices.emplace_back(b.cast<float>());
        its.vertices.emplace_back(c.cast<float>());
        its.indices.emplace_back(idx, idx + 1, idx + 2);
    };
    const std::vector<Vec3d> bottom = triangulate_expolygons_3d(polys, z0, NORMALS_DOWN);
    const std::vector<Vec3d> top    = triangulate_expolygons_3d(polys, z1, NORMALS_UP);
    for (size_t i = 0; i + 2 < bottom.size(); i += 3)
        add_triangle(bottom[i], bottom[i + 1], bottom[i + 2]);
    for (size_t i = 0; i + 2 < top.size(); i += 3)
        add_triangle(top[i], top[i + 1], top[i + 2]);
    // The walls face out: a contour runs counter-clockwise and a hole clockwise, so the outside is on the right.
    auto add_walls = [&add_triangle, z0, z1](const Polygon &polygon) {
        const Points &pts = polygon.points;
        for (size_t i = 0; i < pts.size(); ++i) {
            const Vec2d a = unscaled(pts[i]);
            const Vec2d b = unscaled(pts[(i + 1) % pts.size()]);
            const Vec3d a0(a.x(), a.y(), z0), b0(b.x(), b.y(), z0), a1(a.x(), a.y(), z1), b1(b.x(), b.y(), z1);
            add_triangle(a0, b0, b1);
            add_triangle(a0, b1, a1);
        }
    };
    for (const ExPolygon &expoly : polys) {
        add_walls(expoly.contour);
        for (const Polygon &hole : expoly.holes)
            add_walls(hole);
    }
    its_merge_vertices(its);
    return its;
}

// The layer boundary nearest to `z`, on the grid of a first layer `first` high and layers `layer` high above it.
double nearest_layer_boundary(double z, double first, double layer)
{
    if (z <= first)
        return first;
    return first + std::max(0., std::round((z - first) / layer)) * layer;
}

// Where copy `idx` (0 is the original) starts, above the original's bottom: copy 0 at 0, each next one on a separator
// starting at the layer boundary nearest to the top of the copy below.
double copy_bottom(size_t idx, double height, const StackCopiesParams &params)
{
    if (idx == 0)
        return 0.;
    const double separator    = params.separator_layers * params.layer_height;
    const double first_bottom = nearest_layer_boundary(height, params.first_layer_height, params.layer_height) + separator;
    // Above the first layer, a copy spans a whole number of layers.
    const double period = std::max(1., std::round(height / params.layer_height)) * params.layer_height + separator;
    return first_bottom + double(idx - 1) * period;
}

bool params_valid(const StackCopiesParams &params)
{
    return params.copies >= 2 && params.separator_layers >= 1 && params.separator_filament >= 1 && params.layer_height > 0. &&
           params.first_layer_height > 0.;
}

} // namespace

double stacked_height(double object_height, const StackCopiesParams &params)
{
    if (!params_valid(params))
        return object_height;
    return copy_bottom(size_t(params.copies - 1), object_height, params) + object_height;
}

StackCopiesResult::Status check_stackable(const ModelObject &object, const StackCopiesParams &params)
{
    if (!params_valid(params) || object.instances.empty())
        return StackCopiesResult::Status::BadParams;
    if (object.has_custom_layering())
        return StackCopiesResult::Status::CustomLayering;
    const Transform3d linear = object.instances.front()->get_matrix_no_offset();
    for (const ModelInstance *instance : object.instances)
        if (!instance->get_matrix_no_offset().isApprox(linear, 1e-9))
            return StackCopiesResult::Status::MixedInstances;
    TriangleMesh placed = object.raw_mesh();
    if (placed.empty())
        return StackCopiesResult::Status::NoParts;
    placed.transform(linear);
    if (placed.bounding_box().size().z() < params.layer_height)
        return StackCopiesResult::Status::TooThin;
    return StackCopiesResult::Status::Stacked;
}

StackCopiesResult stack_object_copies(ModelObject &object, const StackCopiesParams &params)
{
    StackCopiesResult result;
    result.status = check_stackable(object, params);
    if (result.status != StackCopiesResult::Status::Stacked)
        return result;
    result.status = StackCopiesResult::Status::BadParams;

    // The parts as placed on the bed, relative to the instance's position. The instances share the volumes, so all
    // are turned the same way (check_stackable()).
    const Transform3d linear = object.instances.front()->get_matrix_no_offset();
    TriangleMesh      placed = object.raw_mesh();
    placed.transform(linear);
    const BoundingBoxf3 box    = placed.bounding_box();
    const double        height = box.size().z();

    // Each separator has the object's footprint, so the copy on it stands on it everywhere.
    const double near_bottom = box.min.z() + std::min(params.first_layer_height, height) / 2.;
    const double near_top    = box.max.z() - std::min(params.layer_height, height) / 2.;
    const std::vector<ExPolygons> sections =
        slice_mesh_ex(placed.its, {float(near_bottom), float(near_top)}, MeshSlicingParamsEx{});
    const ExPolygons &footprint = sections[0];
    if (footprint.empty()) {
        result.status = StackCopiesResult::Status::NoParts;
        return result;
    }
    const double footprint_area = area(footprint);
    result.flat = footprint_area <= 0. || area(intersection_ex(footprint, sections[1])) >= 0.9 * footprint_area;

    // The volumes are placed in the object's coordinates, which the instance turns: a lift along the bed's Z is this
    // vector there.
    const Transform3d to_object  = linear.inverse();
    const Vec3d       object_up  = to_object.linear() * Vec3d::UnitZ();
    const size_t      originals  = object.volumes.size();
    const double      separator  = params.separator_layers * params.layer_height;
    for (size_t copy = 1; copy < size_t(params.copies); ++copy) {
        const double bottom = copy_bottom(copy, height, params);

        TriangleMesh separator_mesh(extrude_expolygons(footprint, box.min.z() + bottom - separator, box.min.z() + bottom));
        // A mirrored instance's inverse is left-handed: keep the triangles facing out.
        separator_mesh.transform(to_object, true);
        ModelVolume *sep = object.add_volume(std::move(separator_mesh), ModelVolumeType::MODEL_PART);
        sep->name        = "Separator " + std::to_string(copy);
        sep->config.set_key_value("extruder", new ConfigOptionInt(int(params.separator_filament)));

        std::map<ObjectID, ObjectID> copied_ids; // an original volume's ID -> its copy's in this copy
        std::vector<ModelVolume *>   added_volumes;
        for (size_t idx = 0; idx < originals; ++idx) {
            const ModelVolume &original = *object.volumes[idx];
            ModelVolume       *added    = object.add_volume(original);
            // A copied volume keeps the original's IDs, and the slicer reuses the slices of a volume by its ID. Renewing
            // a part's ID moves the painted modifiers on it to the new ID: they stay on the original.
            std::vector<ModelVolume *> hosted;
            for (ModelVolume *v : object.volumes)
                if (v->painted_modifier_host == original.id())
                    hosted.push_back(v);
            added->set_new_unique_id();
            for (ModelVolume *v : hosted)
                v->painted_modifier_host = original.id();
            copied_ids[original.id()] = added->id();
            added_volumes.push_back(added);

            Geometry::Transformation trafo = original.get_transformation();
            trafo.set_offset(trafo.get_offset() + object_up * bottom);
            added->set_transformation(trafo);
            added->name = original.name + " (" + std::to_string(copy + 1) + ")";
        }
        // The copied painted modifiers go on the copied parts.
        for (ModelVolume *added : added_volumes)
            if (const auto it = copied_ids.find(added->painted_modifier_host); it != copied_ids.end())
                added->painted_modifier_host = it->second;
    }
    // Each copy keeps its top and bottom surfaces against the separators rather than filling into them.
    object.config.set_key_value("interface_shells", new ConfigOptionBool(true));
    object.invalidate_bounding_box();

    result.status = StackCopiesResult::Status::Stacked;
    result.height = stacked_height(height, params);
    return result;
}

} // namespace Slic3r
