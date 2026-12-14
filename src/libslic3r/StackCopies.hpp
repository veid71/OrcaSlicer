#pragma once

#include <string>

namespace Slic3r {

class ModelObject;

// Stacks copies of an object on top of each other, separated by a few layers of another filament that doesn't bond to
// the object's (PETG between PLA, for example), so that a batch of short parts prints in the height of the printer
// rather than across its bed. The copies and separators are parts of the one object, laid out on its layer grid so
// that each slicing plane falls inside one copy or one separator. The object prints with interface shells, so each
// copy keeps its own top and bottom surfaces against the separators.
struct StackCopiesParams
{
    int      copies             = 2;   // copies in the stack, the original included; at least 2
    unsigned separator_filament = 2;   // the separators' filament, 1-based
    int      separator_layers   = 2;   // separator thickness in layers; at least 1
    double   layer_height       = 0.2; // the object's layer height
    double   first_layer_height = 0.2; // the height of the object's first layer: the layer height where it is on a raft
};

struct StackCopiesResult
{
    enum class Status {
        Stacked,
        NoParts,          // the object has no model part
        TooThin,          // the object is lower than a layer
        CustomLayering,   // variable layer height or layer ranges: the copies couldn't line up with the layers
        MixedInstances,   // instances with different rotation or scale share the parts, so can't all be stacked
        BadParams,
    };
    Status status = Status::BadParams;
    double height = 0.;      // the stack's height
    bool   flat   = true;    // the object's top covers its bottom, so each copy stands fully on the separator below
};

// The height of a stack of `params.copies` copies of an object `object_height` high, as stack_object_copies() lays it
// out: each separator starts at the layer boundary nearest the top of the copy below it.
double stacked_height(double object_height, const StackCopiesParams &params);

// Whether stack_object_copies() can stack `object`: Stacked where it can, otherwise the reason it would give.
StackCopiesResult::Status check_stackable(const ModelObject &object, const StackCopiesParams &params);

// Adds `params.copies - 1` copies of every volume of `object` above it, each on a separator of `params.separator_layers`
// layers of `params.separator_filament` in the shape of the object's footprint, and turns on interface shells.
// Leaves `object` unchanged unless the result is Stacked.
StackCopiesResult stack_object_copies(ModelObject &object, const StackCopiesParams &params);

} // namespace Slic3r
