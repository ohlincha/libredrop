#pragma once
// A drop on a thin sample that is not flat: a curled or tilted film, a film shorter than the picture, a film on
// reflecting glass. The sample's edge far from the drop then says nothing about the surface under the drop, so the
// drop itself is found first and the baseline is the line through its own two contact points.
//
// 1. Apex: a crest in the upper edge of the dark regions with bright background above it (a needle, a drop still
//    hanging on it and mirror images have none), from which the outline falls on both sides along a circle.
// 2. Outline: followed outwards from the apex on each side, each point predicted from the arc before it.
// 3. Contact point, left and right separately: where the outline leaves the arc (a kink), refined to the point where
//    the arc meets the sample's edge beside the drop.
// 4. The camera looks slightly down on the sample: its rear edge may cross the drop's outline above the contact
//    points. Then the drop's darker outline goes on in front of the sample, and the light through the drop is seen
//    below the line between the crossing points. The outline is followed further if it can be; if not, the contact
//    points are hidden and no angle can be given.
#include <vector>

#include "drop.h"
#include "image.h"

namespace ld {

struct FilmDrop {
    std::vector<Pt> outline;          // image coordinates, from the left contact over the apex to the right one
    Pt left, right;                   // contact points
    double sigmaL = 1.5, sigmaR = 1.5;  // how well each is known (px along the outline)
    double xc = 0, yc = 0, radius = 0;  // circle through the upper part
    double phiL = 0, phiR = 0;        // polar angle of the contact points from the apex (degrees)
    double background = 0, dark = 0;
    double windowBelow = 0;           // light through the drop seen below the line between the contact points (px)
    double hiddenL = 0, hiddenR = 0;  // the outline goes on beyond the contact point, in front of the sample (px)
    double below = 0;                 // round: the contact points were found this far below the film's rear edge (px)
    bool flat = false;                // found as a flat drop (column by column)
    bool lower = false;               // flat: it stands lower than the film's upper edge in the picture, contact points found there
    bool between = false;             // flat: it may stand anywhere from that edge to a little lower (in the sigmas)
    bool atEdge = false;              // flat: it stands on that edge (neither: the film is too dark to tell)
    double unsure = 0;                // overhanging: how far the possible contact points lie apart (degrees); only the outline tells
    bool inFront = false;             // the outline was followed in front of the film to the contact points
    double doubt = 0;                 // it may stand a little lower than the corners that are seen: the angle's change (degrees)
    bool sameDark = false;            // flat: the film is as dark as the drop, a rear edge behind the drop would not be seen
    bool window = false;              // a bright middle was found
    bool hidden = false;              // the contact points cannot be seen: no angle
    Baseline baseline() const;
};

// Every such drop, left to right. minWidthPx: smaller ones are specks.
// doubtful: domes on the sample that may be drops, but whose ends are not clear enough to say so.
std::vector<FilmDrop> findFilmDrops(const GrayImage& im, double minWidthPx = 40, std::vector<FilmDrop>* doubtful = nullptr);

// What cannot be told about the baseline (doubt, sameDark), added to a drop's result; not on a plain flat surface.
void takeDoubt(const FilmDrop& f, DropAnalysis* a);

// A drop measured on the surface's straight edge: is its dark seen below that line, in front of the film? Then it stands
// lower: a wider uncertainty, or no angle.
void lookBelow(const GrayImage& im, DropAnalysis* a);

// The drop measured on its own outline and baseline (image coordinates).
DropAnalysis measureFilmDrop(const GrayImage& im, const FilmDrop& f, const DropOptions& opt);

// A low hump measured on a flat surface's baseline that findFilmDrops does not know as a drop: it does not meet the
// surface at a corner on both sides. A bump or a curl of the film.
bool lowHump(const DropAnalysis& a);

// Does a result on a flat surface's baseline (found the usual way; its image starts at column x0) have the same
// contact points as the drop found by its outline? Then it is kept.
bool keepFlat(const GrayImage& im, const DropAnalysis& a, double x0, const FilmDrop& f);

}  // namespace ld
