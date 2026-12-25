#pragma once
// When did a drop land on the sample in a recording, and when was it gone?
//
// On an absorbing film the result is a time, not an angle, and a film's bumps and curled ends look like drops. So the
// sample is compared with itself just before the landing: a drop is only what was not there before. Works on
// reduced frames (about 480 columns, averaged, so that the added dark height is still known to parts of a pixel):
// 1. The needle: the dark region that hangs from the picture's upper edge, with the drop on it.
// 2. Landing: dark matter added on top of the sample below the needle, or the hanging drop touching the sample.
// 3. When it leaves the needle: the dark region that hangs from above no longer reaches the sample.
// 4. From then on the added area is followed until it is gone (the film looks as before, or only thicker: what is left
//    is low and does not change any more), the sample is moved, or the recording ends.
// 5. What comes after that is another drop, compared with the film the first one left behind.
#include <QString>
#include <vector>

#include "image.h"

namespace ld {

struct Landing {
    enum Kind {
        Unknown,       // no needle in the picture and nothing landed: a drop may have been there from the start
        NoDrop,        // a needle, but nothing landed on the sample
        SoakedIn,      // landed, then gone; the sample stayed
        Stayed,        // still there at the end of the recording
        Moved,         // the sample or something else moved before the drop was gone: the measurement ends there
        RanOut,        // left the picture at its side
        NotSeen,       // a drop left the needle, but was not seen on the sample
        NoneLeft       // a single picture: needle and sample are seen, and no drop is on the sample
    };
    bool joined = false;     // Stayed: until the next drop from the needle joined it
    Kind kind = Unknown;
    bool flat = false;                   // the bare sample is one straight edge across the whole picture
    int first = -1, last = -1;           // frames with the drop on the sample
    double tLanded = 0;                  // s since the start of the recording: it touches the sample
    double tFree = 0;                    // it is off the needle (earlier than tLanded if it fell); NaN: never
    double tEnd = 0;                     // gone, or the end of what was followed
    double frame = 0;                    // s between frames there
    double sigma = 0;                    // of duration() (s)
    double x0 = 0, x1 = 0;               // columns the drop covered (px of the full picture)
    std::vector<Landing> later;          // the drops after this one, in order (their own `later` is empty)
    bool landed() const { return kind == SoakedIn || kind == Stayed || kind == Moved || kind == RanOut; }
    bool hung() const;                   // it was on the sample and on the needle at once, longer than while it broke off
    double start() const { return tFree > tLanded ? tFree : tLanded; }   // free on the sample
    double duration() const { return tEnd - start(); }                   // from then on
    bool fasterThanCamera() const;       // gone within three frames
    std::vector<const Landing*> all() const;   // this drop and the later ones
    QString id() const;                  // for tables: soaked-in, no-drop, …
    QString sentence(bool wet = false) const;   // this drop's; wet: another one was there before
    QString text() const;                // for the user, a line for each drop; empty for Unknown
};

struct SmallFrame {
    int w = 0, h = 0, k = 1;             // k: full pixels per pixel
    double t = 0;
    std::vector<unsigned char> px;
    int at(int x, int y) const { return px[std::size_t(y) * w + x]; }
};
SmallFrame smallFrame(const GrayImage& im, double t);

Landing findLanding(const std::vector<SmallFrame>& frames);

// One picture: the needle and the sample below it.
struct SetupView {
    bool needle = false;                 // comes in from above and ends above the sample
    bool sample = false;                 // a surface below it, across the needle's surroundings
    bool sheet = false;                  // it is a sheet or film with light below it (else it may be the stage under glass)
    bool even = false;                   // nothing stands on it below the needle, and nothing darker lies in front of it
    double x = 0, end = 0;               // where the needle ends (px)
    double tip = 0;                      // the lowest point of what hangs on it (px)
    double width = 0;                    // the needle's (px)
    double tilt = 0;                     // from the vertical (degrees; positive: its end is further right)
    double surface = 0;                  // y of the sample below the needle (px)
};
SetupView lookAtSetup(const GrayImage& im);

// Before recording: what to change so that the drop will land well; empty when all is fine or not enough is known.
// volumeUl 0: not noted (then the largest drop such a needle holds). densityDiff (kg/m³) and tension (mN/m) 0: water's;
// negative: a liquid whose values are not known, so nothing is said about how far its drop hangs down.
QString setupHint(const SetupView& v, double pxPerMm, double volumeUl, double densityDiff = 0, double tension = 0);

// A live hint that does not flicker: shown when it was given for a second without a break, taken away the same way.
// Another number in the same sentence replaces the old one only when it has stood for a second, too.
class SteadyHint {
public:
    QString update(const QString& hint, qint64 ms);   // the hint of the picture at this time; returns the one to show
    QString shown() const { return shown_; }

private:
    QString shown_, next_, nextKind_;
    qint64 since_ = 0, kindSince_ = 0;
};

}  // namespace ld
