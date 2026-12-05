// fish_bout_details: further analysis of the swim bouts in bouts.csv (written by fish_behavior).
//
//   fish_bout_details <doc_dir>
//
// Reads <doc_dir>/bouts.csv and writes into <doc_dir>/details/:
//   details.md          tables
//   *.png               charts
//
// Questions answered (issue flanionellaVR/BIAS#56):
//   - runs of turns in the same direction: how many left (right) turns in a row, compared
//     with the same turns in shuffled order (no memory)
//   - turn angles of left and right turns; turn angle, turn share and turning away from the
//     wall by distance to the wall
//   - active (onset to speed peak) and passive (peak to end) phase of a bout: duration,
//     distance, tail beats and beat frequency
//   - share of bouts that turn
//   - change over time of distance, turn and duration per bout; autocorrelation of these
//     in the long recordings (periodic changes)
#include "plot.hpp"
#include <cstdio>
#include <fstream>
#include <map>
#include <numeric>
#include <random>
#include <sstream>
#include <string>
#include <vector>
#include <filesystem>

static const double NaN = std::numeric_limits<double>::quiet_NaN();
static const double PI = 3.14159265358979323846;
static const double TURN_MIN_DEG = 10.0;   // as fish_behavior
static const double RUN_BREAK_S = 5.0;      // a pause longer than this between bouts ends a run of turns
static const double HALF_TANK_MM = 225.0;
static const int    SHUFFLES = 1000;
static const double TIME_BIN_S = 30.0;      // bins for the change over time
static const double ACF_BIN_S = 10.0;       // bins for the autocorrelation
static const double ACF_MIN_REC_S = 600.0;  // recordings at least this long get an autocorrelation

struct B
{
    std::string rec;
    double t0, dur, dist, peak, dh, pav, maxTail, beatHz, ibi, x, y, wall;
    int beats;
    double actMs, pasMs, actMm, pasMm, actBeats, pasBeats, actHz, pasHz, tailEndMs, h0;
    int dir() const { return !std::isfinite(dh) ? 9 : dh > TURN_MIN_DEG ? 1 : dh < -TURN_MIN_DEG ? -1 : 0; }
};

static double num(const std::string& s) { return s.empty() ? NaN : atof(s.c_str()); }
static double quantile(std::vector<double> v, double q)
{
    v.erase(std::remove_if(v.begin(), v.end(), [](double x) { return !std::isfinite(x); }), v.end());
    if (v.empty()) return NaN;
    std::sort(v.begin(), v.end());
    double p = q * (v.size() - 1); size_t i = (size_t)p;
    return i + 1 < v.size() ? v[i] + (p - i) * (v[i + 1] - v[i]) : v[i];
}
static double mean(const std::vector<double>& v) { double s = 0; size_t n = 0; for (double x : v) if (std::isfinite(x)) { s += x; n++; } return n ? s / n : NaN; }
static size_t nfin(const std::vector<double>& v) { size_t n = 0; for (double x : v) if (std::isfinite(x)) n++; return n; }
static std::string f(double v, int d = 1) { if (!std::isfinite(v)) return "-"; char b[32]; snprintf(b, sizeof b, "%.*f", d, v); return b; }
static double wrap180(double d) { while (d > 180) d -= 360; while (d < -180) d += 360; return d; }
static double clockMin(const std::string& rec) // minutes since 15:00 of the recording start
{
    return (atoi(rec.substr(0, 2).c_str()) - 15) * 60.0 + atoi(rec.substr(3, 2).c_str()) + atoi(rec.substr(6, 2).c_str()) / 60.0;
}

// grouped bars: groups along x, one bar per series in each group
static cv::Mat bars(const std::vector<std::string>& groups, const std::vector<std::vector<double>>& series, const std::vector<std::string>& names,
                    const std::string& title, const std::string& yl, const std::string& note = "")
{
    double mx = 0;
    for (auto& s : series) for (double v : s) if (std::isfinite(v)) mx = std::max(mx, v);
    cv::Size size(640, 340);
    plot::Frame fr; fr.img = cv::Mat(size, CV_8UC3, plot::SURFACE);
    fr.area = cv::Rect(64, 52, size.width - 84, size.height - 106);
    fr.x0 = 0; fr.x1 = (double)groups.size(); fr.y0 = 0; fr.y1 = mx > 0 ? mx * 1.12 : 1;
    plot::text(fr.img, title, cv::Point(12, 22), 0.52);
    for (double t : plot::ticks(fr.y0, fr.y1)) {
        int y = fr.py(t);
        cv::line(fr.img, cv::Point(fr.area.x, y), cv::Point(fr.area.x + fr.area.width, y), plot::GRID, 1);
        plot::text(fr.img, plot::num(t), cv::Point(fr.area.x - 6, y + 4), 0.38, plot::INK2, 2);
    }
    int yb = fr.py(0);
    cv::line(fr.img, cv::Point(fr.area.x, yb), cv::Point(fr.area.x + fr.area.width, yb), plot::INK2, 1);
    size_t ns = series.size();
    for (size_t g = 0; g < groups.size(); g++) {
        int gx0 = fr.px((double)g), gx1 = fr.px(g + 1.0), gw = gx1 - gx0;
        int bw = std::max(3, (int)((gw * 0.8) / ns) - 2);
        int start = gx0 + (int)(gw * 0.1);
        for (size_t s = 0; s < ns; s++) {
            double v = g < series[s].size() ? series[s][g] : NaN;
            if (!std::isfinite(v) || v <= 0) continue;
            int x = start + (int)s * (bw + 2), y = fr.py(v);
            cv::rectangle(fr.img, cv::Rect(x, y, bw, yb - y), plot::SERIES[s % plot::SERIES.size()], cv::FILLED);
        }
        plot::text(fr.img, groups[g], cv::Point((gx0 + gx1) / 2, yb + 18), 0.38, plot::INK2, 1);
    }
    // legend
    int x = fr.area.x;
    for (size_t s = 0; s < ns && s < names.size(); s++) {
        cv::rectangle(fr.img, cv::Rect(x, 32, 10, 10), plot::SERIES[s % plot::SERIES.size()], cv::FILLED);
        plot::text(fr.img, names[s], cv::Point(x + 14, 41), 0.38, plot::INK2);
        int base = 0; x += 30 + cv::getTextSize(names[s], cv::FONT_HERSHEY_SIMPLEX, 0.38, 1, &base).width;
    }
    if (!note.empty()) plot::text(fr.img, note, cv::Point(fr.area.x + fr.area.width, 41), 0.38, plot::INK2, 2);
    plot::text(fr.img, yl, cv::Point(12, size.height - 14), 0.42, plot::INK2);
    return fr.img;
}

// share-of-values density of several samples on shared bins, as lines
static cv::Mat densities(const std::vector<std::vector<double>>& samples, const std::vector<std::string>& names, double lo, double hi, int n,
                         const std::string& title, const std::string& xl)
{
    std::vector<std::vector<cv::Point2d>> s;
    std::vector<std::string> nm;
    for (size_t k = 0; k < samples.size(); k++) {
        std::vector<double> c(n, 0); size_t used = 0;
        for (double v : samples[k]) { if (!std::isfinite(v)) continue; int i = (int)std::floor((v - lo) / (hi - lo) * n); if (i < 0 || i >= n) continue; c[i]++; used++; }
        std::vector<cv::Point2d> l;
        for (int i = 0; i < n; i++) l.push_back({lo + (i + 0.5) * (hi - lo) / n, used ? 100.0 * c[i] / used : 0});
        s.push_back(l);
        char b[96]; snprintf(b, sizeof b, "%s (n=%zu)", names[k].c_str(), used); nm.push_back(b);
    }
    return plot::lines(s, nm, title, xl, "% of bouts", 0, NAN, cv::Size(640, 320));
}

int main(int argc, char** argv)
{
    if (argc < 2) { fprintf(stderr, "usage: fish_bout_details <doc_dir>\n"); return 1; }
    std::string doc = argv[1], out = doc + "/details";
    std::filesystem::create_directories(out);
    std::ifstream in(doc + "/bouts.csv");
    if (!in) { fprintf(stderr, "cannot read %s/bouts.csv\n", doc.c_str()); return 1; }
    std::string line; std::getline(in, line);
    std::vector<B> all;
    while (std::getline(in, line)) {
        std::vector<std::string> c; std::stringstream ss(line); std::string x;
        while (std::getline(ss, x, ',')) c.push_back(x);
        while (c.size() < 25) c.push_back("");
        B b; b.rec = c[0]; b.t0 = num(c[1]); b.dur = num(c[2]); b.dist = num(c[3]); b.peak = num(c[4]); b.dh = num(c[6]); b.pav = num(c[7]);
        b.maxTail = num(c[8]); b.beats = atoi(c[9].c_str()); b.beatHz = num(c[10]); b.ibi = num(c[11]); b.x = num(c[12]); b.y = num(c[13]); b.wall = num(c[14]);
        b.actMs = num(c[15]); b.pasMs = num(c[16]); b.actMm = num(c[17]); b.pasMm = num(c[18]); b.actBeats = num(c[19]); b.pasBeats = num(c[20]);
        b.actHz = num(c[21]); b.pasHz = num(c[22]); b.tailEndMs = num(c[23]); b.h0 = num(c[24]);
        all.push_back(b);
    }
    std::map<std::string, std::vector<B>> byRec;
    for (auto& b : all) byRec[b.rec].push_back(b);
    printf("%zu bouts in %zu recordings\n", all.size(), byRec.size());
    FILE* md = fopen((out + "/details.md").c_str(), "w");
    std::vector<std::pair<std::string, cv::Mat>> charts;

    // ---------- check of the turn direction against the path ----------
    // The heading change of a bout is checked against the change in swimming direction
    // between the previous and this bout (positions, y up): sign agreement tells whether
    // positive heading change is counter-clockwise (left) as seen from above.
    size_t agree = 0, compared = 0;
    for (auto& kv : byRec) {
        auto& v = kv.second;
        for (size_t i = 2; i < v.size(); i++) {
            double ax = v[i - 1].x - v[i - 2].x, ay = v[i - 1].y - v[i - 2].y, bx = v[i].x - v[i - 1].x, by = v[i].y - v[i - 1].y;
            // positions are bout starts: previous bout from i-2 to i-1, the turn of bout i-1 lies between them;
            // so compare bout i-1's heading change with the direction change at bout i-1's end
            if (v[i - 1].dir() == 0 || v[i - 1].dir() == 9) continue;
            if (std::hypot(ax, ay) < 3 || std::hypot(bx, by) < 3) continue;
            if (v[i].t0 - v[i - 2].t0 > 4) continue;
            double cr = ax * by - ay * bx;
            compared++;
            if ((cr > 0) == (v[i - 1].dh > 0)) agree++;
        }
    }
    double agreeShare = compared ? 100.0 * agree / compared : NaN;
    bool flip = compared && agreeShare < 50; // heading change sign is clockwise: swap left and right
    if (flip) for (auto& b : all) b.dh = -b.dh;
    if (flip) for (auto& kv : byRec) for (auto& b : kv.second) b.dh = -b.dh;
    fprintf(md, "## Direction check\n\nThe sign of the heading change per bout was compared with the turn of the path between consecutive bouts "
                "(positions with y pointing up, so a counter-clockwise path turn is a left turn seen from above). "
                "They agree in %s %% of %zu turns%s.\n\n",
            f(agreeShare).c_str(), compared, flip ? "; so the heading change is clockwise-positive and left and right were swapped in this analysis (the earlier report counted them the other way round)" : ", so positive heading change is a left turn (as in the earlier report)");

    // ---------- runs of turns ----------
    // A run: consecutive turns in the same direction. Strict: a forward bout or a pause
    // longer than RUN_BREAK_S ends the run. Forward bouts skipped: only a pause ends it.
    std::vector<size_t> seqRec; // recording index of each sequence (filled by sequences())
    auto sequences = [&](bool skipForward) {
        std::vector<std::vector<int>> seqs; // sequences of +1/-1 without breaks
        seqRec.clear();
        size_t ri = 0;
        for (auto& kv : byRec) {
            size_t before = seqs.size();
            std::vector<int> cur; double last = NaN;
            for (auto& b : kv.second) {
                int d = b.dir();
                bool pause = std::isfinite(last) && b.t0 - last > RUN_BREAK_S;
                last = b.t0 + b.dur / 1000.0;
                if (pause || d == 9 || (d == 0 && !skipForward)) { if (!cur.empty()) seqs.push_back(cur); cur.clear(); }
                if (d == 1 || d == -1) cur.push_back(d);
            }
            if (!cur.empty()) seqs.push_back(cur);
            for (size_t k = before; k < seqs.size(); k++) seqRec.push_back(ri);
            ri++;
        }
        return seqs;
    };
    auto runLengths = [](const std::vector<std::vector<int>>& seqs, int dir, std::vector<double>& hist) { // hist[k] = runs of length k+1 (last = 6+)
        hist.assign(6, 0);
        for (auto& s : seqs) for (size_t i = 0; i < s.size();) {
            size_t j = i; while (j < s.size() && s[j] == s[i]) j++;
            if (s[i] == dir) hist[std::min<size_t>(j - i, 6) - 1]++;
            i = j;
        }
    };
    const char* lab[6] = { "1", "2", "3", "4", "5", "6+" };
    fprintf(md, "## Runs of turns in the same direction\n\nTurns are bouts with a heading change above %.0f deg. "
                "A run ends at a turn in the other direction, at a pause longer than %.0f s, and in the strict count also at a forward bout. "
                "Shuffled: the turns of each recording in random order, put back into the same sequence lengths (%d shuffles); "
                "this keeps each recording's left/right balance and is what a fish without memory of its last turn would do.\n\n",
            TURN_MIN_DEG, RUN_BREAK_S, SHUFFLES);
    std::mt19937 rng(1);
    for (int mode = 0; mode < 2; mode++) {
        bool skip = mode == 1;
        auto seqs = sequences(skip);
        std::vector<double> L, R, LS(6, 0), RS(6, 0);
        runLengths(seqs, 1, L); runLengths(seqs, -1, R);
        size_t same = 0, pairs = 0;
        for (auto& s : seqs) for (size_t i = 1; i < s.size(); i++) { pairs++; if (s[i] == s[i - 1]) same++; }
        double sameShuffled = 0;
        // the turns of each recording, pooled; shuffled and put back into the same sequence slots
        std::map<size_t, std::vector<int>> pool;
        for (size_t q = 0; q < seqs.size(); q++) pool[seqRec[q]].insert(pool[seqRec[q]].end(), seqs[q].begin(), seqs[q].end());
        for (int k = 0; k < SHUFFLES; k++) {
            auto sh = seqs;
            for (auto& pv : pool) std::shuffle(pv.second.begin(), pv.second.end(), rng);
            std::map<size_t, size_t> pos;
            for (size_t q = 0; q < sh.size(); q++) for (auto& d : sh[q]) d = pool[seqRec[q]][pos[seqRec[q]]++];
            size_t sm = 0, pr = 0;
            for (auto& s : sh) for (size_t i = 1; i < s.size(); i++) { pr++; if (s[i] == s[i - 1]) sm++; }
            sameShuffled += pr ? (double)sm / pr : 0;
            std::vector<double> l, r; runLengths(sh, 1, l); runLengths(sh, -1, r);
            for (int i = 0; i < 6; i++) { LS[i] += l[i] / SHUFFLES; RS[i] += r[i] / SHUFFLES; }
        }
        sameShuffled = 100.0 * sameShuffled / SHUFFLES;
        double tl = std::accumulate(L.begin(), L.end(), 0.0), tr = std::accumulate(R.begin(), R.end(), 0.0);
        double tls = std::accumulate(LS.begin(), LS.end(), 0.0), trs = std::accumulate(RS.begin(), RS.end(), 0.0);
        std::vector<double> pL, pR, pLS, pRS;
        for (int i = 0; i < 6; i++) { pL.push_back(100 * L[i] / tl); pR.push_back(100 * R[i] / tr); pLS.push_back(100 * LS[i] / tls); pRS.push_back(100 * RS[i] / trs); }
        fprintf(md, "### %s\n\n", skip ? "Forward bouts skipped" : "Strict (a forward bout ends a run)");
        fprintf(md, "Consecutive turns in the same direction: **%s %%** of %zu pairs (shuffled: %s %%).\n\n", f(100.0 * same / std::max<size_t>(pairs, 1)).c_str(), pairs, f(sameShuffled).c_str());
        fprintf(md, "| run length | left runs | %% of left runs | shuffled %% | right runs | %% of right runs | shuffled %% |\n|---|---:|---:|---:|---:|---:|---:|\n");
        for (int i = 0; i < 6; i++)
            fprintf(md, "| %s | %.0f | %s | %s | %.0f | %s | %s |\n", lab[i], L[i], f(pL[i]).c_str(), f(pLS[i]).c_str(), R[i], f(pR[i]).c_str(), f(pRS[i]).c_str());
        double meanL = 0, meanLS = 0;
        for (int i = 0; i < 6; i++) { meanL += (i + 1) * L[i]; meanLS += (i + 1) * LS[i]; }
        fprintf(md, "\nMean run length (6+ counted as 6): left %s, right %s; shuffled left %s.\n\n", f(meanL / tl, 2).c_str(),
                f([&] { double m = 0; for (int i = 0; i < 6; i++) m += (i + 1) * R[i]; return m / tr; }(), 2).c_str(), f(meanLS / tls, 2).c_str());
        std::vector<std::string> g(lab, lab + 6);
        charts.push_back({skip ? "turn_runs_skip_forward" : "turn_runs",
            bars(g, {pL, pLS, pR, pRS}, {"left", "left shuffled", "right", "right shuffled"},
                 std::string("Runs of turns in the same direction") + (skip ? " (forward bouts skipped)" : ""), "% of runs, by run length (turns in a row)")});
    }
    // alternation by lag: P(same direction as the turn k turns earlier)
    {
        auto seqs = sequences(true);
        fprintf(md, "Same direction as the turn k turns before (forward bouts skipped): ");
        std::vector<cv::Point2d> pts, ref;
        size_t nl = 0, nr = 0; for (auto& s : seqs) for (int d : s) (d > 0 ? nl : nr)++;
        double pl = (double)nl / (nl + nr), chance = 100 * (pl * pl + (1 - pl) * (1 - pl));
        for (int k = 1; k <= 8; k++) {
            size_t sm = 0, pr = 0;
            for (auto& s : seqs) for (size_t i = k; i < s.size(); i++) { pr++; if (s[i] == s[i - k]) sm++; }
            double p = pr ? 100.0 * sm / pr : NaN;
            pts.push_back({(double)k, p}); ref.push_back({(double)k, chance});
            fprintf(md, "k=%d %s %%%s", k, f(p).c_str(), k < 8 ? ", " : "");
        }
        fprintf(md, " (chance %s %%).\n\n", f(chance).c_str());
        charts.push_back({"turn_same_direction_by_lag", plot::lines({pts, ref}, {"observed", "chance"}, "Same turn direction as k turns earlier",
                                                                     "k (turns back)", "% same direction", 40, 100, cv::Size(640, 320))});
    }

    // ---------- does the fish always turn? ----------
    {
        std::vector<double> a; for (auto& b : all) if (std::isfinite(b.dh)) a.push_back(std::abs(b.dh));
        auto share = [&](double lim) { size_t k = 0; for (double v : a) if (v < lim) k++; return 100.0 * k / a.size(); };
        fprintf(md, "## Does every bout turn?\n\nOf %zu bouts, %s %% change the heading by less than 5 deg, %s %% by less than 10 deg (forward bouts), "
                    "%s %% by 10 to 30 deg, %s %% by 30 to 90 deg and %s %% by more than 90 deg. Median |heading change| %s deg.\n\n",
                a.size(), f(share(5)).c_str(), f(share(10)).c_str(), f(share(30) - share(10)).c_str(), f(share(90) - share(30)).c_str(), f(100 - share(90)).c_str(), f(quantile(a, 0.5)).c_str());
        charts.push_back({"abs_turn_hist", plot::histogram(a, 0, 120, 60, "Heading change per bout, absolute", "|heading change| (deg)")});
    }

    // ---------- turn angles, left vs right ----------
    {
        std::vector<double> l, r;
        for (auto& b : all) { if (b.dir() == 1) l.push_back(b.dh); if (b.dir() == -1) r.push_back(-b.dh); }
        // two-sample Kolmogorov-Smirnov statistic
        auto ks = [](std::vector<double> a, std::vector<double> b) {
            std::sort(a.begin(), a.end()); std::sort(b.begin(), b.end());
            size_t i = 0, j = 0; double d = 0;
            while (i < a.size() && j < b.size()) {
                double v = std::min(a[i], b[j]);
                while (i < a.size() && a[i] <= v) i++;
                while (j < b.size() && b[j] <= v) j++;
                d = std::max(d, std::abs((double)i / a.size() - (double)j / b.size()));
            }
            double ne = (double)a.size() * b.size() / (a.size() + b.size());
            double lam = (std::sqrt(ne) + 0.12 + 0.11 / std::sqrt(ne)) * d, p = 0;
            for (int k = 1; k < 100; k++) p += 2 * ((k % 2) ? 1 : -1) * std::exp(-2 * lam * lam * k * k);
            return std::make_pair(d, std::min(1.0, std::max(0.0, p)));
        };
        auto t = ks(l, r);
        fprintf(md, "## Turn angles, left and right\n\n| | turns | median (deg) | mean | 25th pct | 75th pct | 95th pct |\n|---|---:|---:|---:|---:|---:|---:|\n");
        for (int k = 0; k < 2; k++) {
            auto& v = k ? r : l;
            fprintf(md, "| %s | %zu | %s | %s | %s | %s | %s |\n", k ? "right" : "left", v.size(), f(quantile(v, .5)).c_str(), f(mean(v)).c_str(),
                    f(quantile(v, .25)).c_str(), f(quantile(v, .75)).c_str(), f(quantile(v, .95)).c_str());
        }
        fprintf(md, "\nKolmogorov-Smirnov test of left against right turn angles: D = %s, p %s.\n\n", f(t.first, 3).c_str(), t.second < 0.001 ? "< 0.001" : ("= " + f(t.second, 3)).c_str());
        charts.push_back({"turn_angle_left_right", densities({l, r}, {"left", "right"}, 10, 130, 24, "Turn angle of left and right turns", "turn angle (deg)")});
    }

    // ---------- by distance to the wall ----------
    const std::vector<double> WB = { 0, 10, 20, 40, 80, 230 };
    const std::vector<std::string> WN = { "0-10", "10-20", "20-40", "40-80", ">80" };
    auto wallBin = [&](double w) { for (size_t k = 0; k + 1 < WB.size(); k++) if (w >= WB[k] && w < WB[k + 1]) return (int)k; return -1; };
    {
        // turning away from the wall: the nearest wall's outward direction against the turn direction.
        // Heading at the onset comes from the path of the bout (direction of travel), so it
        // does not depend on the heading convention of the tracker.
        fprintf(md, "## By distance to the wall\n\nDistance from the bout start to the nearest wall. "
                    "Turning away: of the turns starting within 40 mm of a wall and travelling towards it or along it (direction of travel within 90 deg of the wall), "
                    "the share that turns away from the wall (the wall is on the side the fish turns from).\n\n");
        fprintf(md, "| wall distance (mm) | bouts | turns (%%) | left of turns (%%) | turn median, abs (deg) | distance median (mm) | active distance median | passive distance median | duration median (ms) | peak speed median (mm/s) | turning away (%%) |\n|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|\n");
        std::vector<double> turnMed(5), distMed(5), turnShare(5), away(5);
        for (int k = 0; k < 5; k++) {
            std::vector<double> at, d, da, dp, du, pk; size_t n = 0, turns = 0, left = 0, aw = 0, awn = 0;
            for (auto& kv : byRec) {
                auto& v = kv.second;
                for (size_t i = 0; i < v.size(); i++) {
                    auto& b = v[i];
                    if (wallBin(b.wall) != k || b.dir() == 9) continue;
                    n++; d.push_back(b.dist); da.push_back(b.actMm); dp.push_back(b.pasMm); du.push_back(b.dur); pk.push_back(b.peak);
                    if (b.dir() != 0) { turns++; if (b.dir() == 1) left++; at.push_back(std::abs(b.dh)); }
                    // turning away: needs the direction of travel before the bout (from the previous bout start) and the nearest wall
                    if (b.dir() != 0 && b.wall < 40 && i > 0 && b.t0 - v[i - 1].t0 < 3) {
                        double tx = b.x - v[i - 1].x, ty = b.y - v[i - 1].y;
                        if (std::hypot(tx, ty) < 2) continue;
                        // outward normal of the nearest wall
                        double dx = HALF_TANK_MM - std::abs(b.x), dy = HALF_TANK_MM - std::abs(b.y);
                        double nx = dx < dy ? (b.x > 0 ? 1 : -1) : 0, ny = dx < dy ? 0 : (b.y > 0 ? 1 : -1);
                        if (tx * nx + ty * ny < 0) continue; // travelling away from the wall already
                        // the wall is to the left if the outward normal is counter-clockwise of the travel direction
                        bool wallLeft = tx * ny - ty * nx > 0;
                        bool turnLeft = b.dir() == 1;
                        awn++; if (wallLeft != turnLeft) aw++;
                    }
                }
            }
            turnMed[k] = quantile(at, .5); distMed[k] = quantile(d, .5); turnShare[k] = n ? 100.0 * turns / n : NaN; away[k] = awn ? 100.0 * aw / awn : NaN;
            fprintf(md, "| %s | %zu | %s | %s | %s | %s | %s | %s | %s | %s | %s |\n", WN[k].c_str(), n, f(turnShare[k]).c_str(), f(turns ? 100.0 * left / turns : NaN).c_str(),
                    f(turnMed[k]).c_str(), f(distMed[k]).c_str(), f(quantile(da, .5)).c_str(), f(quantile(dp, .5)).c_str(), f(quantile(du, .5), 0).c_str(),
                    f(quantile(pk, .5)).c_str(), k < 3 ? (f(away[k]) + " (n=" + std::to_string(awn) + ")").c_str() : "-");
        }
        fprintf(md, "\n");
        charts.push_back({"wall_turn_angle", bars(WN, {turnMed}, {"median |turn| (deg)"}, "Turn angle by distance to the wall", "distance to the nearest wall (mm)")});
        charts.push_back({"wall_bout_distance", bars(WN, {distMed}, {"median distance per bout (mm)"}, "Distance per bout by distance to the wall", "distance to the nearest wall (mm)")});
        std::vector<std::vector<double>> byWall(5);
        for (auto& b : all) { int k = wallBin(b.wall); if (k >= 0 && b.dir() != 0 && b.dir() != 9) byWall[k].push_back(std::abs(b.dh)); }
        charts.push_back({"wall_turn_angle_dist", densities({byWall[0], byWall[1], byWall[2], byWall[3], byWall[4]}, {"0-10 mm", "10-20", "20-40", "40-80", ">80"}, 10, 130, 12,
                                                            "Turn angle by distance to the wall", "turn angle (deg)")});
    }

    // ---------- active and passive phase ----------
    {
        std::vector<double> am, pm, ad, pd, ab, pb, ah, ph, tb, te, shareAct;
        size_t tailIntoPassive = 0, tailN = 0;
        for (auto& b : all) {
            am.push_back(b.actMs); pm.push_back(b.pasMs); ad.push_back(b.actMm); pd.push_back(b.pasMm);
            ab.push_back(b.actBeats); pb.push_back(b.pasBeats); ah.push_back(b.actHz); ph.push_back(b.pasHz); tb.push_back(b.beats); te.push_back(b.tailEndMs);
            if (std::isfinite(b.actMm) && b.dist > 0) shareAct.push_back(100 * b.actMm / b.dist);
            if (std::isfinite(b.tailEndMs)) { tailN++; if (b.tailEndMs > b.actMs) tailIntoPassive++; }
        }
        fprintf(md, "## Active and passive phase of a bout\n\nThe active phase runs from the bout onset to its speed peak (the fish accelerates), "
                    "the passive phase from the peak to the end of the bout (it slows down; gliding if the tail is still). "
                    "Tail beats are half the number of sign changes of the tail angle around its median within the phase (changes within +-3 deg ignored).\n\n");
        fprintf(md, "| | active | passive |\n|---|---:|---:|\n");
        fprintf(md, "| duration median (5th-95th pct), ms | %s (%s-%s) | %s (%s-%s) |\n", f(quantile(am, .5), 0).c_str(), f(quantile(am, .05), 0).c_str(), f(quantile(am, .95), 0).c_str(),
                f(quantile(pm, .5), 0).c_str(), f(quantile(pm, .05), 0).c_str(), f(quantile(pm, .95), 0).c_str());
        fprintf(md, "| distance median (5th-95th pct), mm | %s (%s-%s) | %s (%s-%s) |\n", f(quantile(ad, .5)).c_str(), f(quantile(ad, .05)).c_str(), f(quantile(ad, .95)).c_str(),
                f(quantile(pd, .5)).c_str(), f(quantile(pd, .05)).c_str(), f(quantile(pd, .95)).c_str());
        fprintf(md, "| tail beats per bout, median (mean) | %s (%s) | %s (%s) |\n", f(quantile(ab, .5)).c_str(), f(mean(ab), 2).c_str(), f(quantile(pb, .5)).c_str(), f(mean(pb), 2).c_str());
        fprintf(md, "| tail beat frequency median (5th-95th pct), Hz | %s (%s-%s) | %s (%s-%s) |\n", f(quantile(ah, .5)).c_str(), f(quantile(ah, .05)).c_str(), f(quantile(ah, .95)).c_str(),
                f(quantile(ph, .5)).c_str(), f(quantile(ph, .05)).c_str(), f(quantile(ph, .95)).c_str());
        size_t zeroP = 0, nP = 0; for (double v : pb) if (std::isfinite(v)) { nP++; if (v < 0.5) zeroP++; }
        fprintf(md, "\nShare of the bout distance covered in the active phase: median %s %%. "
                    "In %s %% of bouts the passive phase has no full tail beat (pure glide). "
                    "In %s %% of bouts the tail is still bent more than 10 deg from its median after the speed peak (tail activity continues into the passive phase); "
                    "the last such frame comes a median %s ms after the onset.\n\n",
                f(quantile(shareAct, .5)).c_str(), f(nP ? 100.0 * zeroP / nP : NaN).c_str(), f(tailN ? 100.0 * tailIntoPassive / tailN : NaN).c_str(), f(quantile(te, .5), 0).c_str());
        fprintf(md, "Tail beats per bout (whole bout): ");
        std::vector<double> tbh(8, 0); size_t tbn = 0;
        for (auto& b : all) { tbh[std::min(b.beats, 7)]++; tbn++; }
        for (int k = 0; k < 8; k++) fprintf(md, "%s%d: %s %%%s", k == 7 ? ">=" : "", k, f(100 * tbh[k] / tbn).c_str(), k < 7 ? ", " : ".\n\n");
        charts.push_back({"phase_duration", densities({am, pm}, {"active", "passive"}, 0, 800, 40, "Duration of the active and passive phase", "duration (ms)")});
        charts.push_back({"phase_distance", densities({ad, pd}, {"active", "passive"}, 0, 25, 50, "Distance in the active and passive phase", "distance (mm)")});
        charts.push_back({"phase_beat_hz", densities({ah, ph}, {"active", "passive"}, 0, 30, 30, "Tail beat frequency in the active and passive phase", "tail beat frequency (Hz)")});
        std::vector<std::string> g; for (int k = 0; k < 8; k++) g.push_back(k == 7 ? ">=7" : std::to_string(k));
        std::vector<double> ha(8, 0), hp(8, 0), ht(8, 0); size_t na = 0, np = 0;
        for (auto& b : all) {
            if (std::isfinite(b.actBeats)) { ha[std::min((int)b.actBeats, 7)]++; na++; }
            if (std::isfinite(b.pasBeats)) { hp[std::min((int)b.pasBeats, 7)]++; np++; }
            ht[std::min(b.beats, 7)]++;
        }
        for (int k = 0; k < 8; k++) { ha[k] *= 100.0 / na; hp[k] *= 100.0 / np; ht[k] *= 100.0 / all.size(); }
        charts.push_back({"tail_beats_per_bout", bars(g, {ht, ha, hp}, {"whole bout", "active", "passive"}, "Tail beats per bout", "full tail beats")});
    }

    // ---------- change over time ----------
    {
        std::vector<cv::Point2d> sd, st, su, sn;
        fprintf(md, "## Change over time\n\nBouts in %.0f s bins over the afternoon (x: minutes since 15:00). Each point: mean of the bouts in the bin.\n\n", TIME_BIN_S);
        for (auto& kv : byRec) {
            auto& v = kv.second;
            double c0 = clockMin(kv.first);
            double tEnd = v.back().t0;
            for (double b0 = 0; b0 < tEnd; b0 += TIME_BIN_S) {
                std::vector<double> d, t, u; size_t n = 0;
                for (auto& b : v) if (b.t0 >= b0 && b.t0 < b0 + TIME_BIN_S) { n++; d.push_back(b.dist); if (std::isfinite(b.dh)) t.push_back(std::abs(b.dh)); u.push_back(b.dur); }
                double x = c0 + (b0 + TIME_BIN_S / 2) / 60.0;
                sn.push_back({x, n * 60.0 / TIME_BIN_S});
                sd.push_back({x, n >= 5 ? mean(d) : NaN}); st.push_back({x, n >= 5 ? mean(t) : NaN}); su.push_back({x, n >= 5 ? mean(u) : NaN});
            }
            // break the line between recordings
            double x = c0 + tEnd / 60.0 + 0.01;
            sn.push_back({x, NaN}); sd.push_back({x, NaN}); st.push_back({x, NaN}); su.push_back({x, NaN});
        }
        charts.push_back({"time_bout_distance", plot::lines({sd}, {}, "Distance per bout over the afternoon (30 s bins)", "minutes since 15:00", "mean distance per bout (mm)", 0, NAN)});
        charts.push_back({"time_bout_turn", plot::lines({st}, {}, "Heading change per bout over the afternoon (30 s bins)", "minutes since 15:00", "mean |heading change| (deg)", 0, NAN)});
        charts.push_back({"time_bout_duration", plot::lines({su}, {}, "Bout duration over the afternoon (30 s bins)", "minutes since 15:00", "mean bout duration (ms)", 0, NAN)});
        charts.push_back({"time_bout_rate", plot::lines({sn}, {}, "Bouts per minute over the afternoon (30 s bins)", "minutes since 15:00", "bouts per minute", 0, NAN)});

        // autocorrelation in the long recordings
        fprintf(md, "### Periodic changes\n\nAutocorrelation of the per-bin means (%.0f s bins, linear trend removed) in recordings of at least %.0f min, up to half the recording. "
                    "With no periodic change it stays within the band +-2/sqrt(bins) (shown as the 95 %% bound); "
                    "a change with period P shows as a peak at lag P.\n\n", ACF_BIN_S, ACF_MIN_REC_S / 60);
        fprintf(md, "| recording | measure | bins | 95 %% bound | largest autocorrelation beyond 1 min (lag) | lags beyond the bound (of those beyond 1 min) |\n|---|---|---:|---:|---|---:|\n");
        for (auto& kv : byRec) {
            auto& v = kv.second;
            double tEnd = v.back().t0;
            if (tEnd < ACF_MIN_REC_S) continue;
            int nb = (int)(tEnd / ACF_BIN_S);
            const char* names[3] = { "distance per bout", "abs turn per bout", "bout duration" };
            std::vector<std::vector<cv::Point2d>> acfs;
            for (int m = 0; m < 3; m++) {
                std::vector<double> s(nb, NaN);
                for (int k = 0; k < nb; k++) {
                    std::vector<double> x;
                    for (auto& b : v) if (b.t0 >= k * ACF_BIN_S && b.t0 < (k + 1) * ACF_BIN_S) x.push_back(m == 0 ? b.dist : m == 1 ? std::abs(b.dh) : b.dur);
                    if (nfin(x) >= 2) s[k] = mean(x);
                }
                // remove the linear trend (a slow drift is not a periodic change)
                {
                    double sx = 0, sy = 0, sxx = 0, sxy = 0; size_t m2 = 0;
                    for (int k = 0; k < nb; k++) if (std::isfinite(s[k])) { sx += k; sy += s[k]; sxx += (double)k * k; sxy += k * s[k]; m2++; }
                    double den = m2 * sxx - sx * sx, sl = den > 0 ? (m2 * sxy - sx * sy) / den : 0, ic = m2 ? (sy - sl * sx) / m2 : 0;
                    for (int k = 0; k < nb; k++) if (std::isfinite(s[k])) s[k] -= ic + sl * k;
                }
                double mu = mean(s), var = 0; size_t cnt = 0;
                for (double x : s) if (std::isfinite(x)) { var += (x - mu) * (x - mu); cnt++; }
                var /= std::max<size_t>(cnt, 1);
                std::vector<cv::Point2d> acf;
                double best = -1, bestLag = NaN; int beyond = 0, considered = 0;
                double bound = 2 / std::sqrt((double)cnt);
                for (int lag = 1; lag <= nb / 2; lag++) {
                    double c = 0; size_t n = 0;
                    for (int k = 0; k + lag < nb; k++) if (std::isfinite(s[k]) && std::isfinite(s[k + lag])) { c += (s[k] - mu) * (s[k + lag] - mu); n++; }
                    double r = n && var > 0 ? c / n / var : NaN;
                    acf.push_back({lag * ACF_BIN_S / 60.0, r});
                    if (lag * ACF_BIN_S > 60 && std::isfinite(r)) { considered++; if (std::abs(r) > bound) beyond++; if (r > best) { best = r; bestLag = lag * ACF_BIN_S / 60.0; } }
                }
                acfs.push_back(acf);
                fprintf(md, "| %s:%s:%s | %s | %zu | %s | %s (%s min) | %d of %d |\n", kv.first.substr(0, 2).c_str(), kv.first.substr(3, 2).c_str(), kv.first.substr(6, 2).c_str(),
                        names[m], cnt, f(bound, 2).c_str(), f(best, 2).c_str(), f(bestLag, 1).c_str(), beyond, considered);
            }
            // bound lines
            double bound = 2 / std::sqrt((double)nb);
            std::vector<cv::Point2d> up, dn;
            for (auto& p : acfs[0]) { up.push_back({p.x, bound}); dn.push_back({p.x, -bound}); }
            acfs.push_back(up); acfs.push_back(dn);
            std::string clock = kv.first.substr(0, 2) + ":" + kv.first.substr(3, 2) + ":" + kv.first.substr(6, 2);
            charts.push_back({"acf_" + kv.first, plot::lines(acfs, {"distance", "abs turn", "duration", "+95% bound", "-95% bound"},
                                                            "Autocorrelation of per-bout measures, " + clock + " (10 s bins)", "lag (min)", "autocorrelation", -0.6, 1.0)});
        }
        fprintf(md, "\n");
    }

    for (auto& c : charts) cv::imwrite(out + "/" + c.first + ".png", c.second);
    fclose(md);
    printf("written %zu charts to %s\n", charts.size(), out.c_str());
    return 0;
}
