#pragma once
// Where a reflecting surface lies, from the picture's symmetry: below the line the drop is seen again, upside down, lighter
// or as dark. Every line is tried: the grey levels below it are compared with those above it, folded over. At the surface
// the two halves are the same picture but for brightness and contrast. That takes the whole outline of drop and mirror image
// into account, the step to a lighter mirror image, and anything else on the surface; it needs no kink at the contact
// points, so that it holds near 90 degrees, too.
#include "drop.h"
#include "image.h"

namespace ld {

struct MirrorLine {
    bool found = false;        // a mirror image is there
    Pt p0;                     // on the surface, in the middle of the drop
    double angle = 0;          // radians, as in Baseline
    double low = 0, high = 0;  // the lines that explain the picture nearly as well: how far (px) above (< 0) and below p0
    double misfit = 1;         // between the halves (0: the same picture)
    double strength = 0;       // contrast of the mirror image, part of the drop's
    bool sure() const { return found && high - low < 5; }
};

MirrorLine findMirrorLine(const GrayImage& im, double T);

}  // namespace ld
