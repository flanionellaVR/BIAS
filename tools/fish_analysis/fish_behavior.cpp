// fish_behavior <doc_dir> <prefix> [<prefix> ...]
//
// Behaviour metrics from the per-frame tables of fish_measure (<prefix>_frames.csv
// and <prefix>_info.txt): speed, swim bouts, turns, angular velocity and body
// saccades, tail bend and curvature, tail beat frequency, eye angles and eye
// saccades, place in the tank and thigmotaxis, rest and activity over time.
//
// Writes into <doc_dir>: report.md (tables), bouts.csv (every bout), recordings.csv
// (one row per recording), and charts as .png.
// Settings (all in the code below, under "Settings") are described in the report.
#include "plot.hpp"
#include <cstdio>
#include <fstream>
#include <map>
#include <numeric>
#include <sstream>
#include <string>
#include <vector>

static const double PI = 3.14159265358979323846;
static const double NaN = std::numeric_limits<double>::quiet_NaN();

// ---------------------------------------------------------------- Settings
static const int    MAX_GAP_FRAMES = 5;       // gaps of the track up to this are interpolated
static const int    SMOOTH_FRAMES = 5;        // centred moving mean of the position (about 54 ms at 93 fps)
static const double MAX_STEP_SPEED = 600.0;   // mm/s; faster steps are tracking jumps, not swimming
static const double BOUT_ON = 5.0;            // mm/s; a bout starts above this (the dip of the speed histogram between rest and swimming)
static const double BOUT_OFF_SHARE = 0.5;     // ... and ends below this share of it
static const double BOUT_MIN_S = 0.04;        // shorter excursions are not bouts
static const double BOUT_MERGE_S = 0.03;      // bouts closer than this are one bout
static const double TURN_MIN_DEG = 10.0;      // a bout that changes the heading by more is a turn
static const double LARGE_TURN_DEG = 90.0;    // ... by more than this, a large turn (escape-like if also fast)
static const double ESCAPE_ANG_VEL = 3000.0;  // deg/s peak angular velocity of an escape-like turn
static const double SACCADE_ANG_VEL = 600.0;  // deg/s; body saccade: heading changes faster than this ...
static const double SACCADE_MIN_DEG = 15.0;   // ... by at least this much
static const double C_BEND_DEG = 90.0;        // body curvature (head to tail) of a C-bend
static const double REST_S[3] = { 1.0, 10.0, 60.0 };
static const double WALL_NEAR_MM[2] = { 10.0, 20.0 };
static const double EYE_SACCADE_DEG = 10.0;   // conjugate eye angle step (mean of both eyes) within ...
static const double EYE_SACCADE_S = 0.05;     // ... this time
static const double HALF_TANK_MM = 225.0;

struct Row
{
    long frame; double t; bool found;
    double x, y, heading, a, b, area, lik, lfish, lmask;
    bool bodyOk; double len, tail, curvTotal, curvSigned, curvMax, tailLat;
    bool eyesOk; double eyeL, eyeR, eyeDist, eyeArea;
};

struct Bout
{
    std::string rec;
    double t0, t1, dur, dist, peakSpeed, meanSpeed, dHeading, peakAngVel, maxTail, beatHz, ibi;
    double x0, y0, wallDist;
    int beats;
    // active (onset to the speed peak: the fish accelerates) and passive (peak to the end: it glides) phase
    double durAct = NaN, durPas = NaN, distAct = NaN, distPas = NaN, beatsAct = NaN, beatsPas = NaN, hzAct = NaN, hzPas = NaN;
    double tailEnd = NaN; // seconds from the onset to the last frame with the tail bent more than 10 deg from its median
    double heading0 = NaN; // heading at the onset (deg, 0 = east, counter-clockwise)
};

struct Rec
{
    std::string name, clock;
    std::vector<Row> rows;
    double mmPerPx = 0, duration = 0;
    std::map<std::string, double> m; // metrics
    std::vector<Bout> bouts;
    std::vector<double> speed, angVel, tail, curv, eyeVerg, eyeL, eyeR, eyeDist, wallDist, xs, ys, tt;
};

static double field(const std::string& s) { return s.empty() ? NaN : atof(s.c_str()); }

static bool load(const std::string& prefix, Rec& r)
{
    std::string line;
    double ox = 0, oy = 0;
    {
        std::ifstream info(prefix + "_info.txt");
        while (std::getline(info, line)) {
            std::stringstream ss(line); std::string k; ss >> k;
            if (k == "mm_per_px") ss >> r.mmPerPx;
            if (k == "duration_s") ss >> r.duration;
            if (k == "origin_px") ss >> ox >> oy;
        }
    }
    std::ifstream in(prefix + "_frames.csv");
    if (!in) return false;
    std::getline(in, line);
    while (std::getline(in, line)) {
        std::vector<std::string> c;
        std::stringstream ss(line); std::string x;
        while (std::getline(ss, x, ',')) c.push_back(x);
        while (c.size() < 30) c.push_back("");
        Row w;
        w.frame = atol(c[0].c_str()); w.t = field(c[1]); w.found = c[2] == "1";
        // the centre of the ellipse: steadier than the eye midpoint, which switches between
        // the eyes seen and their learned place
        w.x = (field(c[5]) - ox) * r.mmPerPx; w.y = (oy - field(c[6])) * r.mmPerPx; w.heading = field(c[9]); w.a = field(c[10]); w.b = field(c[11]);
        w.area = field(c[12]); w.lik = field(c[13]); w.lfish = field(c[14]); w.lmask = field(c[15]);
        w.bodyOk = c[17] == "1"; w.len = field(c[18]); w.tail = field(c[19]); w.curvTotal = field(c[20]);
        w.curvSigned = field(c[21]); w.curvMax = field(c[22]); w.tailLat = field(c[23]);
        w.eyesOk = c[24] == "1"; w.eyeL = field(c[25]); w.eyeR = field(c[26]); w.eyeDist = field(c[27]); w.eyeArea = field(c[28]);
        r.rows.push_back(w);
    }
    size_t s = prefix.find_last_of("/\\");
    r.name = s == std::string::npos ? prefix : prefix.substr(s + 1);
    r.clock = r.name.substr(0, 2) + ":" + r.name.substr(3, 2) + ":" + r.name.substr(6, 2);
    return !r.rows.empty();
}

static double quantile(std::vector<double> v, double q)
{
    v.erase(std::remove_if(v.begin(), v.end(), [](double x) { return !std::isfinite(x); }), v.end());
    if (v.empty()) return NaN;
    std::sort(v.begin(), v.end());
    double p = q * (v.size() - 1);
    size_t i = (size_t)p;
    return i + 1 < v.size() ? v[i] + (p - i) * (v[i + 1] - v[i]) : v[i];
}
static double mean(const std::vector<double>& v)
{
    double s = 0; size_t n = 0;
    for (double x : v) if (std::isfinite(x)) { s += x; n++; }
    return n ? s / n : NaN;
}
static size_t count(const std::vector<double>& v) { size_t n = 0; for (double x : v) if (std::isfinite(x)) n++; return n; }
static double wrap180(double d) { while (d > 180) d -= 360; while (d < -180) d += 360; return d; }
static double wallDistance(double x, double y) { return std::min(HALF_TANK_MM - std::abs(x), HALF_TANK_MM - std::abs(y)); }

static void analyse(Rec& r)
{
    const size_t n = r.rows.size();
    std::vector<double> t(n), x(n), y(n), h(n);
    for (size_t i = 0; i < n; i++) {
        t[i] = r.rows[i].t;
        x[i] = r.rows[i].found ? r.rows[i].x : NaN;
        y[i] = r.rows[i].found ? r.rows[i].y : NaN;
        h[i] = r.rows[i].found ? r.rows[i].heading : NaN;
    }
    // tracking quality
    size_t found = 0, gaps = 0, longGaps = 0; double longest = 0;
    for (size_t i = 0; i < n; i++) if (r.rows[i].found) found++;
    for (size_t i = 0; i < n;) {
        if (r.rows[i].found) { i++; continue; }
        size_t j = i; while (j < n && !r.rows[j].found) j++;
        gaps++;
        double len = (j < n ? t[j] : t[n - 1]) - (i > 0 ? t[i - 1] : t[0]);
        if (len > 1.0) longGaps++;
        longest = std::max(longest, len);
        // interpolate short gaps between two found frames
        if (i > 0 && j < n && (int)(j - i) <= MAX_GAP_FRAMES) {
            double hd = wrap180(h[j] - h[i - 1]);
            for (size_t k = i; k < j; k++) {
                double f = (t[k] - t[i - 1]) / (t[j] - t[i - 1]);
                x[k] = x[i - 1] + f * (x[j] - x[i - 1]);
                y[k] = y[i - 1] + f * (y[j] - y[i - 1]);
                h[k] = h[i - 1] + f * hd;
            }
        }
        i = j;
    }
    // jumps: steps faster than MAX_STEP_SPEED are removed (the frame after the jump starts a new segment)
    size_t jumps = 0;
    for (size_t i = 1; i < n; i++) {
        if (!std::isfinite(x[i]) || !std::isfinite(x[i - 1])) continue;
        double v = std::hypot(x[i] - x[i - 1], y[i] - y[i - 1]) / (t[i] - t[i - 1]);
        if (v > MAX_STEP_SPEED) { jumps++; x[i] = y[i] = h[i] = NaN; }
    }
    // unwrap heading within segments, smooth position and heading
    for (size_t i = 1; i < n; i++)
        if (std::isfinite(h[i]) && std::isfinite(h[i - 1])) h[i] = h[i - 1] + wrap180(h[i] - h[i - 1]);
    std::vector<double> xs(n, NaN), ys(n, NaN), hs(n, NaN);
    const int hw = SMOOTH_FRAMES / 2;
    for (size_t i = 0; i < n; i++) {
        double sx = 0, sy = 0, sh = 0; int c = 0; bool ok = true;
        for (int k = -hw; k <= hw; k++) {
            long j = (long)i + k;
            if (j < 0 || j >= (long)n || !std::isfinite(x[j])) { ok = false; break; }
            sx += x[j]; sy += y[j]; sh += h[j]; c++;
        }
        if (ok) { xs[i] = sx / c; ys[i] = sy / c; hs[i] = sh / c; }
    }
    // speed and angular velocity (central differences)
    std::vector<double> sp(n, NaN), av(n, NaN);
    for (size_t i = 1; i + 1 < n; i++) {
        if (!std::isfinite(xs[i - 1]) || !std::isfinite(xs[i + 1])) continue;
        double dt = t[i + 1] - t[i - 1];
        sp[i] = std::hypot(xs[i + 1] - xs[i - 1], ys[i + 1] - ys[i - 1]) / dt;
        av[i] = (hs[i + 1] - hs[i - 1]) / dt;
    }
    r.speed = sp; r.angVel = av; r.xs = xs; r.ys = ys; r.tt = t;
    double tracked = 0;
    for (size_t i = 1; i < n; i++) if (std::isfinite(sp[i])) tracked += t[i] - t[i - 1];

    // body length (median of the midline), for speeds in body lengths
    std::vector<double> lens;
    for (auto& w : r.rows) if (w.bodyOk) lens.push_back(w.len * r.mmPerPx);
    double bl = quantile(lens, 0.5);

    // bout detection: hysteresis on the smoothed speed
    double on = BOUT_ON, off = BOUT_OFF_SHARE * on;
    std::vector<std::pair<size_t, size_t>> raw;
    for (size_t i = 0; i < n; i++) {
        if (!(sp[i] > on)) continue;
        size_t a = i, b = i;
        while (a > 0 && sp[a - 1] > off) a--;
        while (b + 1 < n && sp[b + 1] > off) b++;
        raw.push_back({a, b});
        i = b;
    }
    std::vector<std::pair<size_t, size_t>> merged;
    for (auto& q : raw) {
        if (!merged.empty() && t[q.first] - t[merged.back().second] < BOUT_MERGE_S) merged.back().second = q.second;
        else merged.push_back(q);
    }
    // a swim episode without a full stop is split at deep speed minima between two peaks:
    // the minimum below SPLIT_SHARE of the lower of the two neighbouring peaks, both above the onset
    const double SPLIT_SHARE = 0.4;
    std::vector<std::pair<size_t, size_t>> bouts;
    for (auto& q : merged) {
        size_t a = q.first;
        double peakBefore = 0; size_t minAt = a; double minV = 1e300; bool haveMin = false;
        for (size_t i = q.first; i <= q.second; i++) {
            double v = sp[i];
            if (!std::isfinite(v)) continue;
            if (!haveMin) {
                if (v > peakBefore) peakBefore = v;
                else if (peakBefore > on && v < SPLIT_SHARE * peakBefore) { haveMin = true; minV = v; minAt = i; }
            }
            else {
                if (v < minV) { minV = v; minAt = i; }
                // a new peak after the minimum: split there once it is high enough
                if (v > on && minV < SPLIT_SHARE * std::min(peakBefore, v) && i > minAt + 2) {
                    bouts.push_back({a, minAt});
                    a = minAt + 1; peakBefore = v; haveMin = false; minV = 1e300;
                }
            }
        }
        bouts.push_back({a, q.second});
    }
    bouts.erase(std::remove_if(bouts.begin(), bouts.end(), [&](const std::pair<size_t, size_t>& q) {
        return t[q.second] - t[q.first] < BOUT_MIN_S; }), bouts.end());
    double prevStart = NaN;
    std::vector<bool> inBout(n, false);
    const double MICRO_PEAK_FACTOR = 2.0; // bouts must peak above this times the onset threshold
    size_t micro = 0;
    for (auto& q : bouts) {
        Bout b; b.rec = r.name;
        size_t a = q.first, e = q.second;
        b.t0 = t[a]; b.t1 = t[e]; b.dur = b.t1 - b.t0;
        b.dist = 0; b.peakSpeed = 0; b.peakAngVel = 0; b.maxTail = 0;
        double ss = 0; int c = 0;
        for (size_t i = a; i < e; i++) if (std::isfinite(xs[i]) && std::isfinite(xs[i + 1])) b.dist += std::hypot(xs[i + 1] - xs[i], ys[i + 1] - ys[i]);
        for (size_t i = a; i <= e; i++) {
            if (std::isfinite(sp[i])) { b.peakSpeed = std::max(b.peakSpeed, sp[i]); ss += sp[i]; c++; }
            if (std::isfinite(av[i])) b.peakAngVel = std::max(b.peakAngVel, std::abs(av[i]));
            if (r.rows[i].bodyOk) b.maxTail = std::max(b.maxTail, std::abs(r.rows[i].tail));
        }
        b.meanSpeed = c ? ss / c : NaN;
        if (b.peakSpeed < MICRO_PEAK_FACTOR * on) { micro++; continue; } // a small shift, not a swim bout
        for (size_t i = a; i <= e; i++) inBout[i] = true;
        // heading change: 3 frames before the onset to 3 frames after the end
        size_t ha = a >= 3 ? a - 3 : 0, hb = std::min(n - 1, e + 3);
        b.dHeading = std::isfinite(hs[ha]) && std::isfinite(hs[hb]) ? hs[hb] - hs[ha] : NaN;
        // tail beats: sign changes of the tail angle around its median within the bout
        std::vector<double> ta;
        for (size_t i = a; i <= e; i++) if (r.rows[i].bodyOk) ta.push_back(r.rows[i].tail);
        double med = quantile(ta, 0.5);
        int changes = 0; double prev = NaN;
        for (double v : ta) {
            double d = v - med;
            if (std::abs(d) < 3.0) continue; // ignore jitter around the median
            if (std::isfinite(prev) && (d > 0) != (prev > 0)) changes++;
            prev = d;
        }
        b.beats = changes / 2;
        b.beatHz = b.dur > 0 && ta.size() > 5 ? 0.5 * changes / b.dur : NaN;
        // active and passive phase, split at the speed peak
        {
            size_t pk = a;
            for (size_t i = a; i <= e; i++) if (std::isfinite(sp[i]) && (!std::isfinite(sp[pk]) || sp[i] > sp[pk])) pk = i;
            auto distOf = [&](size_t u, size_t v) { double d = 0; for (size_t i = u; i < v; i++) if (std::isfinite(xs[i]) && std::isfinite(xs[i + 1])) d += std::hypot(xs[i + 1] - xs[i], ys[i + 1] - ys[i]); return d; };
            auto halfBeats = [&](size_t u, size_t v, int& nOk) {
                int ch = 0; double pv = NaN; nOk = 0;
                for (size_t i = u; i <= v; i++) {
                    if (!r.rows[i].bodyOk) continue;
                    nOk++;
                    double d = r.rows[i].tail - med;
                    if (std::abs(d) < 3.0) continue;
                    if (std::isfinite(pv) && (d > 0) != (pv > 0)) ch++;
                    pv = d;
                }
                return ch;
            };
            b.durAct = t[pk] - t[a]; b.durPas = t[e] - t[pk];
            b.distAct = distOf(a, pk); b.distPas = distOf(pk, e);
            int na = 0, np = 0;
            int ca = halfBeats(a, pk, na), cp = halfBeats(pk, e, np);
            if (std::isfinite(med)) {
                b.beatsAct = 0.5 * ca; b.beatsPas = 0.5 * cp;
                b.hzAct = b.durAct > 0.02 && na > 2 ? 0.5 * ca / b.durAct : NaN;
                b.hzPas = b.durPas > 0.02 && np > 2 ? 0.5 * cp / b.durPas : NaN;
                for (size_t i = a; i <= e; i++) if (r.rows[i].bodyOk && std::abs(r.rows[i].tail - med) > 10.0) b.tailEnd = t[i] - t[a];
            }
            b.heading0 = std::isfinite(hs[a]) ? std::fmod(std::fmod(hs[a], 360.0) + 360.0, 360.0) : NaN;
        }
        b.ibi = std::isfinite(prevStart) ? b.t0 - prevStart : NaN;
        prevStart = b.t0;
        b.x0 = xs[a]; b.y0 = ys[a];
        b.wallDist = std::isfinite(b.x0) ? wallDistance(b.x0, b.y0) : NaN;
        r.bouts.push_back(b);
    }
    // body saccades: runs where |angular velocity| > SACCADE_ANG_VEL with a heading change of SACCADE_MIN_DEG or more
    size_t saccades = 0; std::vector<double> saccAmp, saccDur;
    for (size_t i = 0; i < n; i++) {
        if (!(std::abs(av[i]) > SACCADE_ANG_VEL)) continue;
        size_t j = i; while (j + 1 < n && std::abs(av[j + 1]) > SACCADE_ANG_VEL && (av[j + 1] > 0) == (av[i] > 0)) j++;
        double amp = std::isfinite(hs[j + 1 < n ? j + 1 : j]) && std::isfinite(hs[i > 0 ? i - 1 : i]) ? hs[j + 1 < n ? j + 1 : j] - hs[i > 0 ? i - 1 : i] : NaN;
        if (std::abs(amp) >= SACCADE_MIN_DEG) { saccades++; saccAmp.push_back(amp); saccDur.push_back(t[j] - t[i] + (t[1] - t[0])); }
        i = j;
    }
    // rest episodes: time between bouts while tracked
    std::vector<double> rests;
    for (size_t k = 1; k < r.bouts.size(); k++) rests.push_back(r.bouts[k].t0 - r.bouts[k - 1].t1);
    // tail, curvature and eyes
    std::vector<double> tail, curv, cmax, lat, eL, eR, verg, eD;
    size_t cBends = 0; bool inC = false;
    for (size_t i = 0; i < n; i++) {
        auto& w = r.rows[i];
        if (w.bodyOk) {
            tail.push_back(w.tail); curv.push_back(w.curvSigned); cmax.push_back(w.curvMax / r.mmPerPx); lat.push_back(w.tailLat * r.mmPerPx);
            bool c = std::abs(w.curvSigned) > C_BEND_DEG;
            if (c && !inC) cBends++;
            inC = c;
        }
        if (w.eyesOk) { eL.push_back(w.eyeL); eR.push_back(w.eyeR); verg.push_back(w.eyeL - w.eyeR); eD.push_back(w.eyeDist * r.mmPerPx); }
        else { eL.push_back(NaN); eR.push_back(NaN); verg.push_back(NaN); }
    }
    r.tail = tail; r.curv = curv; r.eyeVerg = verg; r.eyeL = eL; r.eyeR = eR; r.eyeDist = eD;
    // eye saccades: conjugate (mean) eye angle, median over 5 frames, steps of EYE_SACCADE_DEG within EYE_SACCADE_S
    std::vector<double> conj(n, NaN);
    for (size_t i = 0; i < n; i++) {
        std::vector<double> v;
        for (long k = (long)i - 2; k <= (long)i + 2; k++) if (k >= 0 && k < (long)n && std::isfinite(eL[k])) v.push_back(0.5 * (eL[k] + eR[k]));
        if (v.size() >= 3) conj[i] = quantile(v, 0.5);
    }
    size_t eyeSacc = 0; int lag = std::max(1, (int)std::lround(EYE_SACCADE_S / std::max(1e-3, (t[n - 1] - t[0]) / (n - 1))));
    for (size_t i = lag; i < n; i++) {
        if (std::isfinite(conj[i]) && std::isfinite(conj[i - lag]) && std::abs(conj[i] - conj[i - lag]) > EYE_SACCADE_DEG) { eyeSacc++; i += 2 * lag; }
    }
    // place in the tank
    std::vector<double> wd; double near[2] = { 0, 0 }, centre = 0, quad[4] = { 0, 0, 0, 0 }, placed = 0, alongWall = 0, nearN = 0;
    for (size_t i = 1; i < n; i++) {
        if (!std::isfinite(xs[i])) continue;
        double dt = t[i] - t[i - 1], d = wallDistance(xs[i], ys[i]);
        wd.push_back(d); placed += dt;
        for (int k = 0; k < 2; k++) if (d < WALL_NEAR_MM[k]) near[k] += dt;
        if (std::abs(xs[i]) < HALF_TANK_MM / 2 && std::abs(ys[i]) < HALF_TANK_MM / 2) centre += dt;
        quad[(xs[i] >= 0 ? 0 : 1) + (ys[i] >= 0 ? 0 : 2)] += dt;
        if (d < WALL_NEAR_MM[1] && std::isfinite(hs[i])) {
            // heading against the nearest wall: parallel within 30 degrees counts as along the wall
            bool xWall = HALF_TANK_MM - std::abs(xs[i]) < HALF_TANK_MM - std::abs(ys[i]);
            double hd = std::fmod(std::abs(hs[i]), 180.0);
            double toWallAxis = xWall ? std::abs(hd - 90.0) : std::min(hd, 180.0 - hd); // 0 = parallel
            if (toWallAxis < 30.0) alongWall += dt;
            nearN += dt;
        }
    }
    r.wallDist = wd;
    // path
    double path = 0, net = NaN;
    size_t firstOk = n, lastOk = 0;
    for (size_t i = 1; i < n; i++) if (std::isfinite(xs[i]) && std::isfinite(xs[i - 1])) path += std::hypot(xs[i] - xs[i - 1], ys[i] - ys[i - 1]);
    for (size_t i = 0; i < n; i++) if (std::isfinite(xs[i])) { firstOk = std::min(firstOk, i); lastOk = i; }
    if (firstOk < n) net = std::hypot(xs[lastOk] - xs[firstOk], ys[lastOk] - ys[firstOk]);
    // tortuosity over 10 s windows: path / straight line
    std::vector<double> tort;
    for (double w0 = t[0]; w0 + 10.0 <= t[n - 1]; w0 += 10.0) {
        double p = 0; size_t a = n, b = 0;
        for (size_t i = 1; i < n; i++) {
            if (t[i] < w0 || t[i] >= w0 + 10.0) continue;
            if (std::isfinite(xs[i]) && std::isfinite(xs[i - 1])) p += std::hypot(xs[i] - xs[i - 1], ys[i] - ys[i - 1]);
            if (std::isfinite(xs[i])) { a = std::min(a, i); b = i; }
        }
        if (a < n && p > 20.0) { double s = std::hypot(xs[b] - xs[a], ys[b] - ys[a]); if (s > 1.0) tort.push_back(p / s); }
    }
    // turns
    std::vector<double> dh, absdh; size_t left = 0, right = 0, fwd = 0, large = 0, escape = 0, same = 0, pairs = 0;
    int prevDir = 0; double prevEnd = NaN;
    for (auto& b : r.bouts) {
        if (!std::isfinite(b.dHeading)) { prevDir = 0; continue; }
        dh.push_back(b.dHeading); absdh.push_back(std::abs(b.dHeading));
        int dir = b.dHeading > TURN_MIN_DEG ? 1 : b.dHeading < -TURN_MIN_DEG ? -1 : 0;
        if (dir == 1) left++; else if (dir == -1) right++; else fwd++;
        if (std::abs(b.dHeading) > LARGE_TURN_DEG) { large++; if (b.peakAngVel > ESCAPE_ANG_VEL) escape++; }
        if (dir != 0 && prevDir != 0 && std::isfinite(prevEnd) && b.t0 - prevEnd < 2.0) { pairs++; if (dir == prevDir) same++; }
        if (dir != 0) prevDir = dir;
        prevEnd = b.t1;
    }
    // moving share over time (per minute)
    double moving = 0;
    for (size_t i = 1; i < n; i++) if (inBout[i]) moving += t[i] - t[i - 1];

    auto& m = r.m;
    double dur = t[n - 1] - t[0];
    m["duration_s"] = dur; m["frames"] = (double)n; m["fps"] = (n - 1) / dur;
    m["found_pct"] = 100.0 * found / n; m["gaps"] = (double)gaps; m["gaps_over_1s"] = (double)longGaps; m["longest_gap_s"] = longest;
    m["jumps_removed"] = (double)jumps; m["tracked_s"] = tracked;
    m["body_length_mm"] = bl;
    m["speed_mean_mm_s"] = mean(sp); m["speed_median_mm_s"] = quantile(sp, 0.5);
    m["speed_p05_mm_s"] = quantile(sp, 0.05); m["speed_p95_mm_s"] = quantile(sp, 0.95); m["speed_p99_mm_s"] = quantile(sp, 0.99);
    m["speed_min_mm_s"] = quantile(sp, 0.0); m["speed_max_mm_s"] = quantile(sp, 1.0);
    m["speed_max_bl_s"] = quantile(sp, 1.0) / bl; m["speed_median_bl_s"] = quantile(sp, 0.5) / bl;
    m["bout_threshold_mm_s"] = on; m["micro_movements"] = (double)micro;
    m["micro_movements_per_min"] = tracked > 0 ? 60.0 * micro / tracked : NaN;
    m["bouts"] = (double)r.bouts.size(); m["bout_rate_per_min"] = tracked > 0 ? 60.0 * r.bouts.size() / tracked : NaN;
    std::vector<double> bd, bdist, bpeak, bibi, bhz, bmaxtail, bpav;
    for (auto& b : r.bouts) { bd.push_back(b.dur * 1000); bdist.push_back(b.dist); bpeak.push_back(b.peakSpeed); bibi.push_back(b.ibi); bhz.push_back(b.beatHz); bmaxtail.push_back(b.maxTail); bpav.push_back(b.peakAngVel); }
    m["bout_duration_median_ms"] = quantile(bd, 0.5); m["bout_duration_p95_ms"] = quantile(bd, 0.95);
    m["bout_distance_median_mm"] = quantile(bdist, 0.5); m["bout_distance_p95_mm"] = quantile(bdist, 0.95);
    m["bout_peak_speed_median_mm_s"] = quantile(bpeak, 0.5); m["bout_peak_speed_max_mm_s"] = quantile(bpeak, 1.0);
    m["ibi_median_s"] = quantile(bibi, 0.5); m["ibi_p05_s"] = quantile(bibi, 0.05); m["ibi_p95_s"] = quantile(bibi, 0.95);
    m["tail_beat_hz_median"] = quantile(bhz, 0.5); m["bout_max_tail_median_deg"] = quantile(bmaxtail, 0.5);
    m["moving_pct"] = tracked > 0 ? 100.0 * moving / tracked : NaN;
    m["turns_left"] = (double)left; m["turns_right"] = (double)right; m["forward_bouts"] = (double)fwd;
    m["left_turn_share_pct"] = left + right ? 100.0 * left / (left + right) : NaN;
    m["turn_chaining_same_dir_pct"] = pairs ? 100.0 * same / pairs : NaN; m["turn_pairs"] = (double)pairs;
    m["turn_abs_median_deg"] = quantile(absdh, 0.5); m["turn_abs_p95_deg"] = quantile(absdh, 0.95);
    m["large_turns"] = (double)large; m["escape_like_turns"] = (double)escape;
    m["ang_vel_abs_median_deg_s"] = 0; { std::vector<double> a; for (double v : av) a.push_back(std::abs(v)); m["ang_vel_abs_median_deg_s"] = quantile(a, 0.5); m["ang_vel_abs_p99_deg_s"] = quantile(a, 0.99); m["ang_vel_abs_max_deg_s"] = quantile(a, 1.0); }
    m["body_saccades"] = (double)saccades; m["body_saccades_per_min"] = tracked > 0 ? 60.0 * saccades / tracked : NaN;
    { std::vector<double> a; for (double v : saccAmp) a.push_back(std::abs(v)); m["body_saccade_amp_median_deg"] = quantile(a, 0.5); }
    m["body_saccade_dur_median_ms"] = quantile(saccDur, 0.5) * 1000;
    m["tail_angle_abs_p50_deg"] = 0; { std::vector<double> a; for (double v : tail) a.push_back(std::abs(v)); m["tail_angle_abs_p50_deg"] = quantile(a, 0.5); m["tail_angle_abs_p95_deg"] = quantile(a, 0.95); m["tail_angle_abs_max_deg"] = quantile(a, 1.0); }
    { std::vector<double> a; for (double v : curv) a.push_back(std::abs(v)); m["curvature_abs_p50_deg"] = quantile(a, 0.5); m["curvature_abs_p95_deg"] = quantile(a, 0.95); }
    m["curvature_local_max_p95_per_mm"] = quantile(cmax, 0.95);
    m["tail_tip_lateral_abs_p95_mm"] = 0; { std::vector<double> a; for (double v : lat) a.push_back(std::abs(v)); m["tail_tip_lateral_abs_p95_mm"] = quantile(a, 0.95); }
    m["c_bends"] = (double)cBends;
    m["eyes_measured_pct"] = 100.0 * count(eL) / n;
    m["eye_left_median_deg"] = quantile(eL, 0.5); m["eye_right_median_deg"] = quantile(eR, 0.5);
    m["eye_vergence_median_deg"] = quantile(verg, 0.5); m["eye_vergence_p95_deg"] = quantile(verg, 0.95);
    m["eye_distance_median_mm"] = quantile(eD, 0.5);
    m["eye_saccades"] = (double)eyeSacc; m["eye_saccades_per_min"] = tracked > 0 ? 60.0 * eyeSacc / tracked : NaN;
    for (int k = 0; k < 3; k++) {
        size_t c = 0; for (double v : rests) if (v >= REST_S[k]) c++;
        char key[48]; snprintf(key, sizeof key, "rests_over_%gs", REST_S[k]); m[key] = (double)c;
    }
    m["longest_rest_s"] = rests.empty() ? NaN : *std::max_element(rests.begin(), rests.end());
    m["path_m"] = path / 1000.0; m["net_displacement_mm"] = net;
    m["tortuosity_10s_median"] = quantile(tort, 0.5);
    m["wall_dist_median_mm"] = quantile(wd, 0.5);
    m["near_wall_10mm_pct"] = placed > 0 ? 100.0 * near[0] / placed : NaN;
    m["near_wall_20mm_pct"] = placed > 0 ? 100.0 * near[1] / placed : NaN;
    m["centre_quarter_pct"] = placed > 0 ? 100.0 * centre / placed : NaN;
    m["along_wall_pct_of_near"] = nearN > 0 ? 100.0 * alongWall / nearN : NaN;
    const char* qn[4] = { "quadrant_NE_pct", "quadrant_NW_pct", "quadrant_SE_pct", "quadrant_SW_pct" };
    for (int k = 0; k < 4; k++) m[qn[k]] = placed > 0 ? 100.0 * quad[k] / placed : NaN;
}

static std::string fmt(double v, int d = 1)
{
    if (!std::isfinite(v)) return "-";
    char b[32]; snprintf(b, sizeof b, "%.*f", d, v); return b;
}

// Track of a recording in the tank, coloured by speed (light slow, dark fast)
static cv::Mat trackImage(const Rec& r, int size = 300)
{
    cv::Mat m(size + 26, size, CV_8UC3, plot::SURFACE);
    auto P = [&](double x, double y) { return cv::Point2d((x + HALF_TANK_MM) / (2 * HALF_TANK_MM) * (size - 20) + 10, 26 + (HALF_TANK_MM - y) / (2 * HALF_TANK_MM) * (size - 20) + 10); };
    cv::rectangle(m, P(-HALF_TANK_MM, HALF_TANK_MM), P(HALF_TANK_MM, -HALF_TANK_MM), plot::INK2, 1, cv::LINE_AA);
    double vmax = 100.0;
    for (size_t i = 1; i < r.xs.size(); i++) {
        if (!std::isfinite(r.xs[i]) || !std::isfinite(r.xs[i - 1])) continue;
        double v = std::isfinite(r.speed[i]) ? r.speed[i] : 0;
        cv::line(m, P(r.xs[i - 1], r.ys[i - 1]), P(r.xs[i], r.ys[i]), plot::ramp(std::sqrt(v / vmax)), 1, cv::LINE_AA);
    }
    char b[96]; snprintf(b, sizeof b, "%s  %.0f s  %.1f m", r.clock.c_str(), r.m.at("duration_s"), r.m.at("path_m"));
    plot::text(m, b, cv::Point(10, 18), 0.42);
    return m;
}

int main(int argc, char** argv)
{
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc < 3) { printf("usage: fish_behavior <doc_dir> <prefix> [<prefix> ...]\n"); return 1; }
    std::string doc = argv[1];
    std::vector<Rec> recs;
    for (int k = 2; k < argc; k++) {
        Rec r;
        if (!load(argv[k], r)) { printf("skip %s (no frames)\n", argv[k]); continue; }
        if (r.rows.size() < 200) { printf("skip %s (only %zu frames)\n", argv[k], r.rows.size()); continue; }
        analyse(r);
        printf("%s: %zu frames, %zu bouts\n", r.name.c_str(), r.rows.size(), r.bouts.size());
        recs.push_back(std::move(r));
    }
    std::sort(recs.begin(), recs.end(), [](const Rec& a, const Rec& b) { return a.name < b.name; });
    if (recs.empty()) return 1;
    // recordings where the fish was found in fewer than MIN_FOUND_PCT of the frames are in the
    // per-recording tables, but not in the pooled results and charts
    const double MIN_FOUND_PCT = 50.0;
    std::vector<Rec> allRecs = recs;
    recs.erase(std::remove_if(recs.begin(), recs.end(), [&](const Rec& r) { return r.m.at("found_pct") < MIN_FOUND_PCT; }), recs.end());
    std::string excluded;
    for (auto& r : allRecs) if (r.m.at("found_pct") < MIN_FOUND_PCT) excluded += (excluded.empty() ? "" : ", ") + r.clock;
    if (recs.empty()) return 1;

    // tables
    FILE* rc = fopen((doc + "/recordings.csv").c_str(), "w");
    fprintf(rc, "recording");
    for (auto& kv : recs[0].m) fprintf(rc, ",%s", kv.first.c_str());
    fprintf(rc, "\n");
    for (auto& r : allRecs) { fprintf(rc, "%s", r.name.c_str()); for (auto& kv : r.m) fprintf(rc, ",%.4g", kv.second); fprintf(rc, "\n"); }
    fclose(rc);
    FILE* bc = fopen((doc + "/bouts.csv").c_str(), "w");
    fprintf(bc, "recording,t_start_s,duration_ms,distance_mm,peak_speed_mm_s,mean_speed_mm_s,heading_change_deg,peak_ang_vel_deg_s,max_tail_deg,tail_beats,tail_beat_hz,ibi_s,x_mm,y_mm,wall_dist_mm,"
                "active_ms,passive_ms,active_mm,passive_mm,active_beats,passive_beats,active_hz,passive_hz,tail_end_ms,heading_start_deg\n");
    std::vector<Bout> all;
    auto cell = [](double v, int d) { if (!std::isfinite(v)) return std::string(); char s[32]; snprintf(s, sizeof s, "%.*f", d, v); return std::string(s); };
    for (auto& r : recs) for (auto& b : r.bouts) {
        all.push_back(b);
        fprintf(bc, "%s,%.3f,%.0f,%.2f,%.1f,%.1f,%s,%.0f,%.1f,%d,%s,%s,%s,%s,%s", b.rec.c_str(), b.t0, b.dur * 1000, b.dist, b.peakSpeed,
                b.meanSpeed, cell(b.dHeading, 1).c_str(), b.peakAngVel, b.maxTail, b.beats, cell(b.beatHz, 1).c_str(), cell(b.ibi, 3).c_str(),
                cell(b.x0, 1).c_str(), cell(b.y0, 1).c_str(), cell(b.wallDist, 1).c_str());
        fprintf(bc, ",%s,%s,%s,%s,%s,%s,%s,%s,%s,%s\n", cell(b.durAct * 1000, 0).c_str(), cell(b.durPas * 1000, 0).c_str(), cell(b.distAct, 2).c_str(),
                cell(b.distPas, 2).c_str(), cell(b.beatsAct, 1).c_str(), cell(b.beatsPas, 1).c_str(), cell(b.hzAct, 1).c_str(), cell(b.hzPas, 1).c_str(),
                cell(b.tailEnd * 1000, 0).c_str(), cell(b.heading0, 1).c_str());
    }
    fclose(bc);

    // pooled distributions
    std::vector<double> sp, av, tail, curv, verg, eL, eR, wd, bd, bdist, bpeak, ibi, dh, hz, pav, mtail;
    for (auto& r : recs) {
        for (double v : r.speed) if (std::isfinite(v)) sp.push_back(v);
        for (double v : r.angVel) if (std::isfinite(v)) av.push_back(v);
        tail.insert(tail.end(), r.tail.begin(), r.tail.end());
        curv.insert(curv.end(), r.curv.begin(), r.curv.end());
        for (double v : r.eyeVerg) if (std::isfinite(v)) verg.push_back(v);
        for (double v : r.eyeL) if (std::isfinite(v)) eL.push_back(v);
        for (double v : r.eyeR) if (std::isfinite(v)) eR.push_back(v);
        wd.insert(wd.end(), r.wallDist.begin(), r.wallDist.end());
    }
    for (auto& b : all) { bd.push_back(b.dur * 1000); bdist.push_back(b.dist); bpeak.push_back(b.peakSpeed); ibi.push_back(b.ibi); dh.push_back(b.dHeading); hz.push_back(b.beatHz); pav.push_back(b.peakAngVel); mtail.push_back(b.maxTail); }

    std::vector<std::pair<std::string, cv::Mat>> charts;
    charts.push_back({"speed_hist", plot::histogram(sp, 0.1, 1000, 60, "Swimming speed, all tracked frames", "speed (mm/s, log scale)", true)});
    charts.push_back({"bout_duration_hist", plot::histogram(bd, 0, 1000, 50, "Bout duration", "duration (ms)")});
    charts.push_back({"bout_distance_hist", plot::histogram(bdist, 0, 30, 60, "Distance per bout", "distance (mm)")});
    charts.push_back({"bout_peak_speed_hist", plot::histogram(bpeak, 0, 400, 50, "Peak speed per bout", "peak speed (mm/s)")});
    charts.push_back({"ibi_hist", plot::histogram(ibi, 0.05, 100, 50, "Inter-bout interval (start to start)", "interval (s, log scale)", true)});
    charts.push_back({"turn_angle_hist", plot::histogram(dh, -180, 180, 72, "Heading change per bout (+ left, - right)", "heading change (deg)")});
    charts.push_back({"bout_ang_vel_hist", plot::histogram(pav, 10, 20000, 50, "Peak angular velocity per bout", "peak |angular velocity| (deg/s, log scale)", true)});
    charts.push_back({"tail_beat_hist", plot::histogram(hz, 0, 80, 40, "Tail beat frequency per bout", "frequency (Hz)")});
    charts.push_back({"tail_angle_hist", plot::histogram(tail, -90, 90, 90, "Tail angle, all frames (+ tail bent to the right)", "tail angle (deg)")});
    charts.push_back({"curvature_hist", plot::histogram(curv, -180, 180, 90, "Body curvature head to tail, all frames", "curvature (deg)")});
    charts.push_back({"eye_vergence_hist", plot::histogram(verg, -90, 90, 60, "Eye vergence (left minus right eye angle)", "vergence (deg)", false, "low resolution, see text")});
    charts.push_back({"wall_distance_hist", plot::histogram(wd, 0, 225, 45, "Distance to the nearest wall", "distance (mm)")});

    // occupancy heat map, 5 mm bins
    {
        const int nb = 90; std::vector<double> occ(nb * nb, 0); double mx = 0;
        for (auto& r : recs) for (size_t i = 1; i < r.xs.size(); i++) {
            if (!std::isfinite(r.xs[i])) continue;
            int bx = (int)((r.xs[i] + HALF_TANK_MM) / (2 * HALF_TANK_MM) * nb), by = (int)((HALF_TANK_MM - r.ys[i]) / (2 * HALF_TANK_MM) * nb);
            if (bx < 0 || by < 0 || bx >= nb || by >= nb) continue;
            occ[by * nb + bx] += r.tt[i] - r.tt[i - 1];
        }
        for (double v : occ) mx = std::max(mx, v);
        int cell = 5; cv::Mat m(nb * cell + 60, nb * cell + 20, CV_8UC3, plot::SURFACE);
        for (int by = 0; by < nb; by++) for (int bx = 0; bx < nb; bx++) {
            double v = occ[by * nb + bx]; if (v <= 0) continue;
            cv::rectangle(m, cv::Rect(10 + bx * cell, 40 + by * cell, cell, cell), plot::ramp(std::log10(1 + 99 * v / mx) / 2), cv::FILLED);
        }
        cv::rectangle(m, cv::Rect(10, 40, nb * cell, nb * cell), plot::INK2, 1);
        plot::text(m, "Time in each 5 mm square, all recordings (light little, dark much, log scale)", cv::Point(10, 24), 0.42);
        plot::text(m, "tank 450 x 450 mm, top = +y", cv::Point(10, nb * cell + 56), 0.38, plot::INK2);
        charts.push_back({"occupancy", m});
    }
    // tracks of every recording
    {
        std::vector<cv::Mat> tiles;
        for (auto& r : recs) tiles.push_back(trackImage(r));
        charts.push_back({"tracks", plot::grid(tiles, 5)});
    }
    // activity over the afternoon: share of time in bouts and median speed, per minute of clock time
    {
        std::vector<cv::Point2d> act, spd;
        for (auto& r : recs) {
            int hh = atoi(r.name.substr(0, 2).c_str()), mm = atoi(r.name.substr(3, 2).c_str()), ss = atoi(r.name.substr(6, 2).c_str());
            double start = hh * 60 + mm + ss / 60.0;
            std::vector<double> inb(r.tt.size(), 0);
            for (auto& b : r.bouts) for (size_t i = 0; i < r.tt.size(); i++) if (r.tt[i] >= b.t0 && r.tt[i] <= b.t1) inb[i] = 1;
            for (double w = 0; w + 60 <= r.tt.back() + 1e-9; w += 60) {
                double tot = 0, mv = 0; std::vector<double> v;
                for (size_t i = 1; i < r.tt.size(); i++) if (r.tt[i] >= w && r.tt[i] < w + 60 && std::isfinite(r.speed[i])) { double dt = r.tt[i] - r.tt[i - 1]; tot += dt; mv += inb[i] * dt; v.push_back(r.speed[i]); }
                if (tot > 20) { act.push_back({(start + w / 60 + 0.5) / 60.0, 100 * mv / tot}); spd.push_back({(start + w / 60 + 0.5) / 60.0, quantile(v, 0.95)}); }
            }
            act.push_back({NaN, NaN}); spd.push_back({NaN, NaN});
        }
        // a NaN x breaks the line between recordings
        auto clean = [](std::vector<cv::Point2d> v) { std::vector<cv::Point2d> o; for (auto& p : v) o.push_back(std::isfinite(p.x) ? p : cv::Point2d(o.empty() ? 0 : o.back().x, NaN)); return o; };
        charts.push_back({"activity_over_time", plot::lines({clean(act)}, {}, "Share of time in swim bouts, per minute", "clock time (h)", "% of time in bouts", 0, NaN)});
        charts.push_back({"speed_p95_over_time", plot::lines({clean(spd)}, {}, "95th percentile of speed, per minute", "clock time (h)", "speed (mm/s)", 0, NaN)});
    }
    // example traces: 20 s with many bouts from the longest recording
    {
        const Rec* best = &recs[0];
        for (auto& r : recs) if (r.m.at("tracked_s") > best->m.at("tracked_s")) best = &r;
        double bestT = 0; size_t bestN = 0;
        for (double w = 0; w + 20 <= best->tt.back(); w += 5) { size_t c = 0; for (auto& b : best->bouts) if (b.t0 >= w && b.t0 < w + 20) c++; if (c > bestN) { bestN = c; bestT = w; } }
        std::vector<cv::Point2d> s, h, ta;
        double h0 = NaN;
        for (size_t i = 0; i < best->tt.size(); i++) {
            double t = best->tt[i]; if (t < bestT || t > bestT + 20) continue;
            s.push_back({t, best->speed[i]});
            ta.push_back({t, best->rows[i].bodyOk ? best->rows[i].tail : NaN});
        }
        charts.push_back({"example_speed", plot::lines({s}, {}, "Speed, " + best->clock + ", 20 s with many bouts", "time in recording (s)", "speed (mm/s)", 0, NaN)});
        charts.push_back({"example_tail", plot::lines({ta}, {}, "Tail angle, same 20 s", "time in recording (s)", "tail angle (deg)", -60, 60)});
        // a single bout, zoomed: the one with the most tail beats in this window
        const Bout* bb = nullptr;
        for (auto& b : best->bouts) if (b.t0 >= bestT && b.t0 < bestT + 20 && (!bb || b.beats > bb->beats)) bb = &b;
        if (bb) {
            std::vector<cv::Point2d> z;
            for (size_t i = 0; i < best->tt.size(); i++) { double t = best->tt[i]; if (t >= bb->t0 - 0.1 && t <= bb->t1 + 0.1) z.push_back({(t - bb->t0) * 1000, best->rows[i].bodyOk ? best->rows[i].tail : NaN}); }
            charts.push_back({"example_bout_tail", plot::lines({z}, {}, "Tail angle during one bout (" + fmt(bb->beatHz, 0) + " Hz, " + std::to_string(bb->beats) + " beats)", "time from bout onset (ms)", "tail angle (deg)", NaN, NaN, cv::Size(560, 300))});
        }
        (void)h0; (void)h;
    }
    for (auto& c : charts) if (!c.second.empty()) cv::imwrite(doc + "/" + c.first + ".png", c.second);

    // report
    FILE* md = fopen((doc + "/report_tables.md").c_str(), "w");
    auto table = [&](const char* title, const std::vector<std::pair<std::string, std::string>>& cols, int digits) {
        fprintf(md, "### %s\n\n| Recording |", title);
        for (auto& c : cols) fprintf(md, " %s |", c.second.c_str());
        fprintf(md, "\n|---|"); for (size_t k = 0; k < cols.size(); k++) fprintf(md, "---:|"); fprintf(md, "\n");
        for (auto& r : allRecs) {
            fprintf(md, "| %s%s |", r.clock.c_str(), r.m.at("found_pct") < MIN_FOUND_PCT ? " (excluded)" : "");
            for (auto& c : cols) { auto it = r.m.find(c.first); fprintf(md, " %s |", it == r.m.end() ? "-" : fmt(it->second, digits).c_str()); }
            fprintf(md, "\n");
        }
        fprintf(md, "\n");
    };
    table("Tracking", {{"duration_s", "duration (s)"}, {"fps", "frames/s"}, {"found_pct", "fish found (%)"}, {"gaps_over_1s", "gaps > 1 s"}, {"longest_gap_s", "longest gap (s)"}, {"jumps_removed", "jumps removed"}, {"body_length_mm", "body length (mm)"}}, 1);
    table("Speed", {{"speed_median_mm_s", "median (mm/s)"}, {"speed_mean_mm_s", "mean"}, {"speed_p95_mm_s", "95th pct"}, {"speed_p99_mm_s", "99th pct"}, {"speed_max_mm_s", "max"}, {"speed_min_mm_s", "min"}, {"speed_max_bl_s", "max (BL/s)"}, {"path_m", "path (m)"}, {"tortuosity_10s_median", "tortuosity 10 s"}}, 1);
    table("Swim bouts", {{"bouts", "bouts"}, {"bout_rate_per_min", "per min"}, {"moving_pct", "time in bouts (%)"}, {"bout_duration_median_ms", "duration median (ms)"}, {"bout_distance_median_mm", "distance median (mm)"}, {"bout_peak_speed_median_mm_s", "peak speed median (mm/s)"}, {"ibi_median_s", "IBI median (s)"}, {"tail_beat_hz_median", "tail beat median (Hz)"}, {"micro_movements_per_min", "small shifts /min"}}, 1);
    table("Turns and saccades", {{"turns_left", "left"}, {"turns_right", "right"}, {"forward_bouts", "forward"}, {"left_turn_share_pct", "left share (%)"}, {"turn_chaining_same_dir_pct", "same direction as previous (%)"}, {"turn_abs_median_deg", "|turn| median (deg)"}, {"large_turns", "> 90 deg"}, {"escape_like_turns", "escape-like"}, {"body_saccades_per_min", "body saccades /min"}, {"ang_vel_abs_p99_deg_s", "|ang. vel.| 99th pct (deg/s)"}}, 1);
    table("Tail and body shape", {{"tail_angle_abs_p50_deg", "|tail| median (deg)"}, {"tail_angle_abs_p95_deg", "|tail| 95th pct"}, {"tail_angle_abs_max_deg", "|tail| max"}, {"curvature_abs_p95_deg", "|curvature| 95th pct (deg)"}, {"curvature_local_max_p95_per_mm", "local curvature 95th pct (rad/mm)"}, {"tail_tip_lateral_abs_p95_mm", "tail tip offset 95th pct (mm)"}, {"c_bends", "C-bends"}}, 1);
    table("Eyes", {{"eyes_measured_pct", "measured (%)"}, {"eye_left_median_deg", "left median (deg)"}, {"eye_right_median_deg", "right median (deg)"}, {"eye_vergence_median_deg", "vergence median (deg)"}, {"eye_distance_median_mm", "eye distance (mm)"}, {"eye_saccades_per_min", "eye saccades /min"}}, 1);
    table("Rest", {{"rests_over_1s", "rests > 1 s"}, {"rests_over_10s", "> 10 s"}, {"rests_over_60s", "> 60 s"}, {"longest_rest_s", "longest (s)"}}, 1);
    table("Place in the tank", {{"wall_dist_median_mm", "wall distance median (mm)"}, {"near_wall_10mm_pct", "< 10 mm from wall (%)"}, {"near_wall_20mm_pct", "< 20 mm (%)"}, {"along_wall_pct_of_near", "along the wall, of < 20 mm (%)"}, {"centre_quarter_pct", "central quarter (%)"}, {"quadrant_NE_pct", "NE (%)"}, {"quadrant_NW_pct", "NW (%)"}, {"quadrant_SE_pct", "SE (%)"}, {"quadrant_SW_pct", "SW (%)"}}, 1);

    // pooled summary
    double tracked = 0, path = 0; size_t nb = all.size(), left = 0, right = 0;
    for (auto& r : recs) { tracked += r.m["tracked_s"]; path += r.m["path_m"]; left += (size_t)r.m["turns_left"]; right += (size_t)r.m["turns_right"]; }
    fprintf(md, "### All recordings together\n\nWithout the recordings where the fish was found in fewer than %.0f %% of the frames%s%s%s.\n\n| Metric | Value |\n|---|---:|\n",
            MIN_FOUND_PCT, excluded.empty() ? "" : " (", excluded.c_str(), excluded.empty() ? "" : ")");
    fprintf(md, "| recordings | %zu |\n| tracked time | %s min |\n| path | %s m |\n| bouts | %zu (%s per min) |\n", recs.size(), fmt(tracked / 60, 1).c_str(), fmt(path, 1).c_str(), nb, fmt(60.0 * nb / tracked, 1).c_str());
    fprintf(md, "| speed median / 95th / 99th pct / max | %s / %s / %s / %s mm/s |\n", fmt(quantile(sp, 0.5)).c_str(), fmt(quantile(sp, 0.95)).c_str(), fmt(quantile(sp, 0.99)).c_str(), fmt(quantile(sp, 1.0)).c_str());
    fprintf(md, "| bout duration median (5th-95th pct) | %s ms (%s-%s) |\n", fmt(quantile(bd, 0.5), 0).c_str(), fmt(quantile(bd, 0.05), 0).c_str(), fmt(quantile(bd, 0.95), 0).c_str());
    fprintf(md, "| bout distance median (5th-95th pct) | %s mm (%s-%s) |\n", fmt(quantile(bdist, 0.5)).c_str(), fmt(quantile(bdist, 0.05)).c_str(), fmt(quantile(bdist, 0.95)).c_str());
    fprintf(md, "| inter-bout interval median (5th-95th pct) | %s s (%s-%s) |\n", fmt(quantile(ibi, 0.5), 2).c_str(), fmt(quantile(ibi, 0.05), 2).c_str(), fmt(quantile(ibi, 0.95), 2).c_str());
    fprintf(md, "| peak speed per bout median / max | %s / %s mm/s |\n", fmt(quantile(bpeak, 0.5)).c_str(), fmt(quantile(bpeak, 1.0)).c_str());
    fprintf(md, "| tail beat frequency median (5th-95th pct) | %s Hz (%s-%s) |\n", fmt(quantile(hz, 0.5)).c_str(), fmt(quantile(hz, 0.05)).c_str(), fmt(quantile(hz, 0.95)).c_str());
    { std::vector<double> a; for (double v : dh) if (std::isfinite(v)) a.push_back(std::abs(v)); fprintf(md, "| heading change per bout, median abs (95th pct) | %s deg (%s) |\n", fmt(quantile(a, 0.5)).c_str(), fmt(quantile(a, 0.95)).c_str()); }
    fprintf(md, "| left turns of all turns | %s %% (%zu left, %zu right) |\n", fmt(left + right ? 100.0 * left / (left + right) : NaN).c_str(), left, right);
    { std::vector<double> a; for (double v : av) a.push_back(std::abs(v)); fprintf(md, "| angular velocity, abs 99th pct / max | %s / %s deg/s |\n", fmt(quantile(a, 0.99), 0).c_str(), fmt(quantile(a, 1.0), 0).c_str()); }
    { std::vector<double> a; for (double v : tail) a.push_back(std::abs(v)); fprintf(md, "| tail angle, abs median / 95th pct / max | %s / %s / %s deg |\n", fmt(quantile(a, 0.5)).c_str(), fmt(quantile(a, 0.95)).c_str(), fmt(quantile(a, 1.0)).c_str()); }
    fprintf(md, "| eye vergence median (5th-95th pct) | %s deg (%s-%s) |\n", fmt(quantile(verg, 0.5)).c_str(), fmt(quantile(verg, 0.05)).c_str(), fmt(quantile(verg, 0.95)).c_str());
    fprintf(md, "| distance to the wall, median | %s mm |\n\n", fmt(quantile(wd, 0.5)).c_str());
    fclose(md);
    printf("written %zu recordings, %zu bouts to %s\n", recs.size(), all.size(), doc.c_str());
    return 0;
}
