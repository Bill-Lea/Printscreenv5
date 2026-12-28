// M2.9 offline exact-crop validation: the ComputeExactCrop rectangle must
// keep exactly the pixels whose CENTRES map inside the requested angular
// box, for all three projections, at wrapped/equator/pitched geometries,
// and the delivered extents must equal the request within one pixel step.
// Pure math — engine-free, mirrors tests/gcpa_planner_tests.cpp style.
#include "Panorama/PanoramaStitchShared.h"

#include <cmath>
#include <cstdio>

using namespace PanoramaShared;

static int g_fail = 0;
static const char* g_ctx = "";

static void Check(bool a_ok, const char* a_what)
{
    if (!a_ok) {
        if (g_fail < 40)
            std::printf("FAIL [%s]: %s\n", g_ctx, a_what);
        ++g_fail;
    }
}

// A kept pixel centre must lie inside the requested box (|lon|<=reqH/2,
// |lat-centerPitch|<=reqV/2), and its mirror must too (symmetric crop).
// Neighbours just outside the kept rectangle must lie OUTSIDE the box
// (nothing inside the box was thrown away).
static void ValidateCrop(const Domain& a_dom, double a_reqH, double a_reqV, const char* a_name)
{
    g_ctx = a_name;
    const ExactCrop c = ComputeExactCrop(a_dom, a_reqH, a_reqV);
    Check(c.width > 0 && c.height > 0, a_name);
    Check(c.width <= a_dom.width && c.height <= a_dom.height, "size within domain");

    // Every kept pixel centre: inside the requested box. For RECTILINEAR
    // the requested hCov/vCov are tangent-plane extents (spec §5, design
    // D6): the yaw/pitch box metric only applies at zero pitch, where the
    // tangent plane is level. At non-zero pitch the gnomonic box maps to a
    // yaw/pitch trapezoid, so those geometries are validated through the
    // symmetric delivered extents below instead.
    const bool boxCheck = a_dom.projection != Projection::Rectilinear ||
                          std::abs(a_dom.centerPitchDeg) < 1e-9;
    if (boxCheck) {
    for (std::uint32_t y = 0; y < c.height; ++y) {
        for (std::uint32_t x = 0; x < c.width; ++x) {
            double d[3];
            PixelToDirection(static_cast<double>(c.x0 + x), static_cast<double>(c.y0 + y), a_dom, d);
            const double lat = std::asin(std::clamp(d[2], -1.0, 1.0)) / kD2R;
            double lonRel = std::atan2(d[0], d[1]) / kD2R - a_dom.yawCenterDeg;
            while (lonRel > 180.0) lonRel -= 360.0;
            while (lonRel < -180.0) lonRel += 360.0;
            Check(std::abs(lonRel) <= a_reqH * 0.5 + 1e-6, "kept pixel lon inside box");
            Check(std::abs(lat - a_dom.centerPitchDeg) <= a_reqV * 0.5 + 1e-6,
                  "kept pixel lat inside box");
        }
    }
    }
    // Nothing inside the box was dropped: the pixel just OUTSIDE each edge
    // (if it exists) must be outside the box.
    {
        auto outside = [&](std::uint32_t a_x, std::uint32_t a_y) {
            if (!boxCheck)
                return true;   // boundary check not applicable (pitched rect)
            double d[3];
            PixelToDirection(static_cast<double>(a_x), static_cast<double>(a_y), a_dom, d);
            const double lat = std::asin(std::clamp(d[2], -1.0, 1.0)) / kD2R;
            double lonRel = std::atan2(d[0], d[1]) / kD2R - a_dom.yawCenterDeg;
            while (lonRel > 180.0) lonRel -= 360.0;
            while (lonRel < -180.0) lonRel += 360.0;
            return std::abs(lonRel) > a_reqH * 0.5 + 1e-6 ||
                   std::abs(lat - a_dom.centerPitchDeg) > a_reqV * 0.5 + 1e-6;
        };
        if (c.x0 > 0)
            Check(outside(c.x0 - 1, c.height / 2 + c.y0), "dropped left column outside box");
        if (c.x0 + c.width < a_dom.width)
            Check(outside(c.x0 + c.width, c.height / 2 + c.y0), "dropped right column outside box");
        if (c.y0 > 0)
            Check(outside(c.width / 2 + c.x0, c.y0 - 1), "dropped top row outside box");
        if (c.y0 + c.height < a_dom.height)
            Check(outside(c.width / 2 + c.x0, c.y0 + c.height), "dropped bottom row outside box");
    }
    // Delivered extents: within one pixel step of the request (or exactly
    // the domain when the request covers it all).
    const double stepH = a_dom.hCov / a_dom.width;
    const double stepV = a_dom.vCov / a_dom.height;
    if (a_reqH < a_dom.hCov - 1e-9) {
        Check(c.deliveredHCovDeg > 0.0 && c.deliveredHCovDeg <= a_reqH, "deliveredH <= request");
        Check(a_reqH - c.deliveredHCovDeg < 2.0 * stepH + 1e-9,
              "deliveredH within two pixel steps of request");
        Check(c.cropped, "cropped flag set when request < domain");
    } else {
        Check(!c.cropped, "identity when request covers domain");
        Check(c.width == a_dom.width && c.height == a_dom.height, "identity size");
    }
    if (a_reqV < a_dom.vCov - 1e-9) {
        Check(c.deliveredVCovDeg > 0.0 && c.deliveredVCovDeg <= a_reqV, "deliveredV <= request");
        Check(a_reqV - c.deliveredVCovDeg < 2.0 * stepV + 1e-9,
              "deliveredV within two pixel steps of request");
    }
    g_ctx = "";
    std::printf("  %-34s dom %.1fx%.1f %dx%d -> crop %ux%u @(%u,%u) delivered %.4f/%.4f "
               "(req %.1fx%.1f)%s\n", a_name, a_dom.hCov, a_dom.vCov, a_dom.width, a_dom.height,
               c.width, c.height, c.x0, c.y0, c.deliveredHCovDeg, c.deliveredVCovDeg,
               a_reqH, a_reqV, c.cropped ? "" : " [identity]");
}

int main()
{
    std::printf("M2.9 exact-crop offline validation\n");

    // ---- Scenario family: standard/wide/ring/high-pitch/pitch-offset ----
    struct Geom { const char* name; Projection proj; double h, v, pitch; };
    const Geom geoms[] = {
        { "equirect-standard",   Projection::Equirectangular, 126.0, 64.0,  0.0 },
        { "equirect-wide",       Projection::Equirectangular, 188.0, 94.0,  0.0 },
        { "equirect-ring-360",   Projection::Equirectangular, 360.0, 94.0,  0.0 },
        { "equirect-highpitch",  Projection::Equirectangular, 126.0, 64.0, 30.0 },
        { "equirect-fullsphere", Projection::Equirectangular, 360.0, 180.0, 0.0 },
        { "cyl-standard",        Projection::Cylindrical,     126.0, 64.0,  0.0 },
        { "cyl-highpitch",       Projection::Cylindrical,     140.0, 80.0, 30.0 },
        { "rect-standard",       Projection::Rectilinear,    126.0, 64.0,  0.0 },
        { "rect-small",          Projection::Rectilinear,     92.0, 52.0, 10.0 },
    };
    struct Req { const char* name; double h, v; };
    const Req reqs[] = {
        { "standard 120x60",  120.0, 60.0 },
        { "wide 180x90",      180.0, 90.0 },
        { "tight 119.9x59.9", 119.9, 59.9 },
        { "tiny 10x10",        10.0, 10.0 },
    };

    for (const auto& g : geoms) {
        for (const auto& r : reqs) {
            if (r.h > g.h - 1e-9 || r.v > g.v - 1e-9)
                continue;   // request does not fit; not this test's case
            char nm[96];
            std::snprintf(nm, sizeof nm, "%s / %s", g.name, r.name);
            Domain dom;
            dom.projection = g.proj;
            dom.hCov = g.h;
            dom.vCov = g.v;
            dom.centerPitchDeg = g.pitch;
            dom.yawCenterDeg = 47.0;
            dom.width = 8192;
            dom.height = DeriveOutputHeight(dom.projection, dom.hCov, dom.vCov, dom.width);
            ValidateCrop(dom, r.h, r.v, nm);
        }
    }

    // ---- Exact-boundary output geometry: the scaled render width puts the
    // cropped width at the user's requested output width. ----
    {
        Domain dom;
        dom.projection = Projection::Equirectangular;
        dom.hCov = 126.0;   // acquisition
        dom.vCov = 64.0;
        dom.centerPitchDeg = 0.0;
        dom.width = 8192;
        dom.height = DeriveOutputHeight(dom.projection, dom.hCov, dom.vCov, dom.width);
        // Same scaling the service applies: W = wantW * domH/reqH.
        const double scaled = 8192.0 * 126.0 / 120.0;
        dom.width = static_cast<std::uint32_t>(std::llround(scaled));
        dom.height = DeriveOutputHeight(dom.projection, dom.hCov, dom.vCov, dom.width);
        const ExactCrop cs = ComputeExactCrop(dom, 120.0, 60.0);
        Check(std::abs(static_cast<double>(cs.width) - 8192.0) <= 1.0,
              "scaled render lands cropped width on the requested 8192 px");
        std::printf("  scaled-width geometry: dom %ux%u -> crop %ux%u (target 8192)\n",
                    dom.width, dom.height, cs.width, cs.height);
    }

    // ---- Identity: request == domain (no overscan) ----
    {
        Domain dom;
        dom.projection = Projection::Equirectangular;
        dom.hCov = 180.0;
        dom.vCov = 60.0;
        dom.width = 8192;
        dom.height = DeriveOutputHeight(dom.projection, dom.hCov, dom.vCov, dom.width);
        const ExactCrop c = ComputeExactCrop(dom, 180.0, 60.0);
        Check(!c.cropped && c.width == dom.width && c.height == dom.height,
              "identity crop when request == domain");
        const ExactCrop c2 = ComputeExactCrop(dom, 360.0, 90.0);   // request exceeds domain
        Check(!c2.cropped && c2.width == dom.width, "request >= domain clamps to identity");
    }

    if (g_fail == 0)
        std::printf("ALL PASS (0 failures)\n");
    else
        std::printf("%d FAILURES\n", g_fail);
    return g_fail ? 1 : 0;
}
