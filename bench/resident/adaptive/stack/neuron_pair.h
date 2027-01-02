#pragma once
#include "motion_pair.h"
#include "../pipeline.h"

namespace neuron_pair {
using namespace zr;
using namespace zr::adaptive;
namespace mp = motion_pair;
static_assert(W==mp::width && H==mp::height && nx==mp::columns && ny==mp::rows);

// The producer may be older or newer than the modes verified by this adapter.
inline constexpr int tested_through=71;
inline constexpr int last_mode=zr::latest_mode<tested_through ? zr::latest_mode : tested_through;

// Match the host Work::run prefix through the endpoint and cut decision.
// Draw plans and phase rendering cannot change the fields we export.
// Modes 60 through 71 can use plan storage for a display overlay. In
// modes 64 through 71 the full path can also cache screen-edge votes there. The
// estimator recomputes those votes without plans. check_neuron_pair
// compares the endpoint records against a full render with plans.
// Modes 69–71 use the pair interval for synthesis only. Do not advance
// the producer clock a second time when consuming the same endpoints.
inline void estimate(Work& w) {
    for (int j=0; j<eh; ++j) w.prepare_row(j);
    w.prepared();
    if (w.kind==Pair::Maybe)
        for (int j=0; j<eh; ++j) w.compare(j);
    w.checked();
    if (w.moving())
        for (int j=0; j<ny; ++j) w.search_row(j);
    w.searched();
    w.separate_serial();
    if (w.moving() && !w.job.cut)
        for (int j=0; j<ny; ++j) w.refine(j);
    w.refined();
}

inline mp::Record describe(const Work& w, unsigned frame, uint32_t first, uint32_t second) {
    mp::Record result;
    result.index=frame;
    result.first=first;
    result.second=second;
    if (w.job.cut) {
        result.flags=mp::reset;
        return result;
    }
    if (w.camera.valid && w.camera.guide) result.flags|=mp::camera;
    // Scroll populates fine with one verified translation. Other fitted
    // paths can skip refinement, leaving a field unsuitable for reuse.
    if (w.moving() || w.scroll.active) result.flags|=mp::local;
    for (int j=0; j<ny; ++j) for (int i=0; i<nx; ++i) {
        auto& s=result.grid[j][i];
        if (result.flags & mp::local) {
            // The raw fine search compares endpoint-anchored stripes. Its
            // forward integer proposal is a seed, not an exact inverse.
            auto m=w.job.s->fine[j][i];
            s.dx=int16_t(-16*m.x);
            s.dy=int16_t(-16*m.y);
        }
        if (result.flags & mp::camera) {
            // Evaluate at B with a full negative time step. This preserves
            // curvature, projection shape and the estimator's own rounding.
            Project::Step step(View::coord(i*32+16-W/2),View::coord(j*32+16-H/2),w.camera.model);
            auto a=step.tap(0,-1.f);
            int dx=a.x*16+a.fx, dy=a.y*16+a.fy;
            if (dx < -32768 || dy < -32768 || dx > 32767 || dy > 32767) {
                result.flags &= ~mp::camera;
                continue;
            }
            s.camera_x=int16_t(dx);
            s.camera_y=int16_t(dy);
        }
    }
    return result;
}
} // namespace neuron_pair
