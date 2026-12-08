// fish_measure <video.ufmf> <bias_config.json> <sensor_background.png> <out_prefix>
//
// Tracks the fish in a BIAS ufmf recording again, offline, with the Fish Track code
// (src/plugin/fishtrack/fish_tracker.cpp) and the plugin settings of a BIAS
// configuration file, and measures per frame what the live tracker does not: the
// midline of the body (length, tail angle, curvature) and the two eyes.
//
// The recording may be a crop of the sensor (cropCamera). Where the crop lies is
// found by matching the median background of the recording with a background image
// of the whole sensor. The ROI and the origin points of the configuration are in
// sensor pixels. The scale assumes the origin points are the inner corners of the
// 450 x 450 mm tank (FISH_TANK_MM to change).
//
// Writes <out_prefix>_frames.csv (one row per frame), <out_prefix>_info.txt and
// <out_prefix>_qc.jpg (crops of the fish with the midline, every 10 s).
#include "ufmf_reader.hpp"
#include "fish_tracker.hpp"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace bias;

static const double PI = 3.14159265358979323846;

static double tankMm()
{
    const char* e = std::getenv("FISH_TANK_MM");
    return e ? atof(e) : 450.0;
}

// The plugin settings of a BIAS configuration file (plugin.config)
static bool loadParams(const std::string& path, FishTrackParams& p, std::vector<cv::Point2d>& origin)
{
    cv::FileStorage fs(path, cv::FileStorage::READ | cv::FileStorage::FORMAT_JSON);
    if (!fs.isOpened()) return false;
    cv::FileNode c = fs["plugin"]["config"];
    if (c.empty()) return false;
    auto d = [&](const char* k, double& v) { if (!c[k].empty()) v = (double)c[k]; };
    auto i = [&](const char* k, int& v) { if (!c[k].empty()) v = (int)c[k]; };
    auto b = [&](const char* k, bool& v) { if (!c[k].empty()) v = (int)c[k] != 0; };
    std::string s;
    if (!c["algorithm"].empty()) { c["algorithm"] >> s; fishTrackAlgorithmFromString(s, p.algorithm); }
    if (!c["fishVsBgMode"].empty()) { c["fishVsBgMode"] >> s; fishVsBgModeFromString(s, p.fishVsBgMode); }
    if (!c["roiType"].empty()) { c["roiType"] >> s; fishRoiTypeFromString(s, p.roiType); }
    i("downsampleFactor", p.downsampleFactor); b("refineFullRes", p.refineFullRes);
    d("relativeThreshold", p.relativeThreshold); i("backgroundThreshold", p.backgroundThreshold);
    i("minArea", p.minArea); d("roiCenterX", p.roiCenterX); d("roiCenterY", p.roiCenterY); d("roiRadius", p.roiRadius);
    d("roiLeft", p.roiLeft); d("roiTop", p.roiTop); d("roiWidth", p.roiWidth); d("roiHeight", p.roiHeight);
    b("headFromShape", p.headFromShape); i("maxCandidates", p.maxCandidates); d("speedScale", p.speedScale);
    i("maskAdaptFrames", p.maskAdaptFrames); d("maskUpdateLikelihood", p.maskUpdateLikelihood);
    d("bgFadeTime", p.bgFadeTime); i("mergeCells", p.mergeCells); d("maxArea", p.maxArea); d("maxAreaFactor", p.maxAreaFactor);
    d("minLikelihood", p.minLikelihood); d("shapeSigma", p.shapeSigma); d("areaSigma", p.areaSigma);
    d("positionNoise", p.positionNoise); b("pathTracking", p.pathTracking); d("pathMissLikelihood", p.pathMissLikelihood);
    d("pathEnterLikelihood", p.pathEnterLikelihood); i("shiftTolerance", p.shiftTolerance); i("fillHoles", p.fillHoles);
    d("bootstrapMinArea", p.bootstrapMinArea); d("bootstrapMaxArea", p.bootstrapMaxArea);
    d("bootstrapMinElongation", p.bootstrapMinElongation); d("relearnAfter", p.relearnAfter);
    d("mustMoveWithin", p.mustMoveWithin); b("stillAnywhere", p.stillAnywhere); d("maxSpeed", p.maxSpeed);
    d("reachSlack", p.reachSlack); d("moveToAcquireAfter", p.moveToAcquireAfter); d("movedWindow", p.movedWindow);
    d("movedRadius", p.movedRadius); d("acquireMinFishLikelihood", p.acquireMinFishLikelihood);
    b("pickedUpMustMove", p.pickedUpMustMove); d("boutWindow", p.boutWindow);
    d("minFollowFishLikelihood", p.minFollowFishLikelihood); d("fishLikelihoodWindow", p.fishLikelihoodWindow);
    d("reflectionDistance", p.reflectionDistance); d("tankLeft", p.tankLeft); d("tankTop", p.tankTop);
    d("tankWidth", p.tankWidth); d("tankHeight", p.tankHeight); d("outsideMinContrast", p.outsideMinContrast);
    b("weightByContrast", p.weightByContrast); d("unstableCellWeight", p.unstableCellWeight);
    cv::FileNode op = c["originPoints"];
    for (auto it = op.begin(); it != op.end(); ++it) {
        cv::FileNode pt = *it;
        origin.emplace_back((double)pt[0], (double)pt[1]);
    }
    return true;
}

// Where the recording (its median background) lies in the background of the whole sensor
static cv::Point findCropOffset(const cv::Mat& bg, const cv::Mat& sensor, double& score)
{
    score = 1.0;
    if (sensor.empty() || sensor.size() == bg.size()) return cv::Point(0, 0);
    if (sensor.cols < bg.cols || sensor.rows < bg.rows) { score = 0.0; return cv::Point(0, 0); }
    const int n = 8;
    cv::Mat s, b, r;
    cv::resize(sensor, s, cv::Size(sensor.cols / n, sensor.rows / n), 0, 0, cv::INTER_AREA);
    cv::resize(bg, b, cv::Size(bg.cols / n, bg.rows / n), 0, 0, cv::INTER_AREA);
    cv::matchTemplate(s, b, r, cv::TM_CCOEFF_NORMED);
    cv::Point loc; cv::minMaxLoc(r, nullptr, &score, nullptr, &loc);
    // refine at full resolution with the middle of the recording
    cv::Rect mid(bg.cols / 4, bg.rows / 4, bg.cols / 2, bg.rows / 2);
    int x0 = std::max(0, loc.x * n + mid.x - 2 * n), y0 = std::max(0, loc.y * n + mid.y - 2 * n);
    cv::Rect area(x0, y0, mid.width + 4 * n, mid.height + 4 * n);
    area &= cv::Rect(0, 0, sensor.cols, sensor.rows);
    cv::matchTemplate(sensor(area), bg(mid), r, cv::TM_CCOEFF_NORMED);
    cv::Point fine; cv::minMaxLoc(r, nullptr, &score, nullptr, &fine);
    return cv::Point(area.x + fine.x - mid.x, area.y + fine.y - mid.y);
}

struct Body
{
    bool ok = false;
    double lengthPx = 0, tailAngle = 0, curvTotal = 0, curvSigned = 0, curvMax = 0, tailLateralPx = 0;
    int nSeg = 0;
    std::vector<cv::Point2d> midline; // in the aligned crop
    // intensity-weighted centre of the body (weights: difference to the background) from the centre of the
    // ellipse: along the heading (positive towards the head) and across (positive to the fish's left), in px
    double wcAlong = NAN, wcAcross = NAN;
    static const int NSEG_OUT = 15;
    double segAngle[NSEG_OUT] = {}; // direction of each of 15 equal midline segments (head tip to tail tip) against the heading, deg, positive counter-clockwise
    bool eyes = false;
    double eyeAngleL = 0, eyeAngleR = 0, eyeDistPx = 0, eyeAreaMean = 0;
};

// Midline and eyes from the fish aligned with its head to the right (+u). Angles in
// degrees, positive towards the fish's left (counter-clockwise with y up).
static Body measureBody(const cv::Mat& diff, const cv::Mat& thr, cv::Point2d centre)
{
    Body r;
    cv::Mat fg = diff > thr;
    cv::morphologyEx(fg, fg, cv::MORPH_CLOSE, cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(3, 3)));
    cv::Mat labels, stats, cents;
    int n = cv::connectedComponentsWithStats(fg, labels, stats, cents, 8, CV_32S);
    if (n < 2) return r;
    int best = 0; double bestScore = 0;
    for (int k = 1; k < n; k++) {
        double area = stats.at<int>(k, cv::CC_STAT_AREA);
        double dist = std::hypot(cents.at<double>(k, 0) - centre.x, cents.at<double>(k, 1) - centre.y);
        double sc = area / (1.0 + dist * 0.05);
        if (sc > bestScore) { bestScore = sc; best = k; }
    }
    cv::Mat body = labels == best;
    // column-wise weighted centre (columns along the body axis)
    std::vector<double> vs(diff.cols, NAN);
    int uMin = diff.cols, uMax = -1;
    for (int u = 0; u < diff.cols; u++) {
        double sw = 0, sv = 0; int cnt = 0;
        for (int v = 0; v < diff.rows; v++) {
            if (!body.at<uchar>(v, u)) continue;
            double w = diff.at<uchar>(v, u);
            sw += w; sv += w * v; cnt++;
        }
        if (cnt >= 1 && sw > 0) { vs[u] = sv / sw; uMin = std::min(uMin, u); uMax = std::max(uMax, u); }
    }
    if (uMax - uMin < 10) return r;
    {
        double sw = 0, su = 0, sv = 0;
        for (int v = 0; v < diff.rows; v++) for (int u = 0; u < diff.cols; u++) {
            if (!body.at<uchar>(v, u)) continue;
            double w = diff.at<uchar>(v, u);
            sw += w; su += w * u; sv += w * v;
        }
        if (sw > 0) { r.wcAlong = su / sw - centre.x; r.wcAcross = -(sv / sw - centre.y); }
    }
    // fill gaps, smooth over 5 columns
    std::vector<cv::Point2d> pts;
    double last = NAN;
    for (int u = uMin; u <= uMax; u++) { if (!std::isnan(vs[u])) last = vs[u]; else vs[u] = last; }
    for (int u = uMin; u <= uMax; u++) {
        double s = 0; int c = 0;
        for (int k = std::max(uMin, u - 2); k <= std::min(uMax, u + 2); k++) { s += vs[k]; c++; }
        pts.emplace_back(u, s / c);
    }
    // from the head tip backwards, resampled into 10 segments of equal arc length
    std::reverse(pts.begin(), pts.end());
    std::vector<double> arc(pts.size(), 0.0);
    for (size_t k = 1; k < pts.size(); k++) arc[k] = arc[k - 1] + cv::norm(pts[k] - pts[k - 1]);
    double len = arc.back();
    const int N = 10;
    std::vector<cv::Point2d> res;
    size_t j = 0;
    for (int k = 0; k <= N; k++) {
        double s = len * k / N;
        while (j + 1 < arc.size() && arc[j + 1] < s) j++;
        double f = (j + 1 < arc.size() && arc[j + 1] > arc[j]) ? (s - arc[j]) / (arc[j + 1] - arc[j]) : 0.0;
        cv::Point2d a = pts[j], b = j + 1 < pts.size() ? pts[j + 1] : pts[j];
        res.push_back(a + f * (b - a));
    }
    // segment directions with y up; the body points towards -u from the head
    std::vector<double> phi;
    for (int k = 0; k < N; k++) {
        cv::Point2d d = res[k] - res[k + 1]; // towards the head
        phi.push_back(std::atan2(-d.y, d.x));
    }
    for (int k = 1; k < N; k++) { // unwrap
        while (phi[k] - phi[k - 1] > PI) phi[k] -= 2 * PI;
        while (phi[k] - phi[k - 1] < -PI) phi[k] += 2 * PI;
    }
    {   // the same midline in NSEG_OUT equal segments, for the tail kinematics (the columns above stay at 10 segments)
        const int M = Body::NSEG_OUT;
        std::vector<cv::Point2d> rm;
        size_t jm = 0;
        for (int k = 0; k <= M; k++) {
            double s = len * k / M;
            while (jm + 1 < arc.size() && arc[jm + 1] < s) jm++;
            double f = (jm + 1 < arc.size() && arc[jm + 1] > arc[jm]) ? (s - arc[jm]) / (arc[jm + 1] - arc[jm]) : 0.0;
            cv::Point2d a = pts[jm], b = jm + 1 < pts.size() ? pts[jm + 1] : pts[jm];
            rm.push_back(a + f * (b - a));
        }
        std::vector<double> pm;
        for (int k = 0; k < M; k++) { cv::Point2d d = rm[k] - rm[k + 1]; pm.push_back(std::atan2(-d.y, d.x)); }
        for (int k = 1; k < M; k++) {
            while (pm[k] - pm[k - 1] > PI) pm[k] -= 2 * PI;
            while (pm[k] - pm[k - 1] < -PI) pm[k] += 2 * PI;
        }
        for (int k = 0; k < M; k++) r.segAngle[k] = pm[k] * 180.0 / PI;
    }
    double head = (phi[0] + phi[1] + phi[2]) / 3.0;
    double tail = (phi[N - 1] + phi[N - 2]) / 2.0;
    r.tailAngle = (head - tail) * 180.0 / PI; // positive: the tail tip lies on the fish's left (same sign as tail_lateral_px and as a left, counter-clockwise turn)
    r.curvSigned = (phi[0] - phi[N - 1]) * 180.0 / PI;
    double seg = len / N;
    for (int k = 1; k < N; k++) {
        double dphi = phi[k - 1] - phi[k];
        r.curvTotal += std::abs(dphi) * 180.0 / PI;
        r.curvMax = std::max(r.curvMax, std::abs(dphi) / std::max(1e-6, seg));
    }
    // tail tip distance from the line of the head, positive to the fish's left
    cv::Point2d hd(std::cos(head), -std::sin(head)); // image coordinates
    cv::Point2d tt = res[N] - res[0];
    r.tailLateralPx = -(hd.x * tt.y - hd.y * tt.x);
    r.lengthPx = len;
    r.nSeg = N;
    r.midline = res;
    r.ok = true;

    // eyes: the darkest spots in the front 35 % of the body
    double front = uMax - 0.35 * (uMax - uMin);
    cv::Mat w = cv::Mat::zeros(diff.size(), CV_8U);
    double mx = 0;
    for (int v = 0; v < diff.rows; v++) for (int u = (int)front; u <= uMax; u++)
        if (body.at<uchar>(v, u)) mx = std::max(mx, (double)diff.at<uchar>(v, u));
    if (mx <= 0) return r;
    for (int v = 0; v < diff.rows; v++) for (int u = (int)front; u <= uMax; u++)
        if (body.at<uchar>(v, u) && diff.at<uchar>(v, u) >= 0.6 * mx) w.at<uchar>(v, u) = 255;
    cv::Mat el, es, ec;
    int ne = cv::connectedComponentsWithStats(w, el, es, ec, 8, CV_32S);
    std::vector<std::pair<int, int>> spots;
    for (int k = 1; k < ne; k++) if (es.at<int>(k, cv::CC_STAT_AREA) >= 3) spots.push_back({es.at<int>(k, cv::CC_STAT_AREA), k});
    if (spots.size() < 2) return r;
    std::sort(spots.rbegin(), spots.rend());
    int a = spots[0].second, b = spots[1].second;
    cv::Point2d pa(ec.at<double>(a, 0), ec.at<double>(a, 1)), pb(ec.at<double>(b, 0), ec.at<double>(b, 1));
    if (std::abs(pa.y - pb.y) < std::abs(pa.x - pb.x)) return r; // must lie side by side across the body
    // left eye: smaller v (the fish's left, with y up)
    if (pa.y > pb.y) { std::swap(a, b); std::swap(pa, pb); }
    auto orient = [&](int k) {
        cv::Moments m = cv::moments(el == k, true);
        double th = 0.5 * std::atan2(2 * m.mu11, m.mu20 - m.mu02); // image coordinates
        double deg = -th * 180.0 / PI;                              // y up, against the body axis (+u)
        while (deg > 90) deg -= 180;
        while (deg < -90) deg += 180;
        return deg;
    };
    r.eyeAngleL = orient(a);
    r.eyeAngleR = orient(b);
    r.eyeDistPx = cv::norm(pa - pb);
    r.eyeAreaMean = 0.5 * (es.at<int>(a, cv::CC_STAT_AREA) + es.at<int>(b, cv::CC_STAT_AREA));
    r.eyes = true;
    return r;
}

int main(int argc, char** argv)
{
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc < 5) {
        printf("usage: fish_measure <video.ufmf> <bias_config.json> <sensor_background.png> <out_prefix>\n");
        return 1;
    }
    UfmfReader video;
    if (!video.open(argv[1])) { printf("cannot read %s\n", argv[1]); return 1; }
    FishTrackParams p;
    std::vector<cv::Point2d> origin;
    if (!loadParams(argv[2], p, origin)) { printf("cannot read plugin settings from %s\n", argv[2]); return 1; }
    cv::Mat sensor = cv::imread(argv[3], cv::IMREAD_GRAYSCALE);
    std::string out = argv[4];
    printf("%s: %zu frames, %dx%d, %.1f s\n", argv[1], video.frames.size(), video.width, video.height, video.frames.back().time);

    // median background of 31 frames spread over the recording
    std::vector<cv::Mat> some;
    size_t step = std::max<size_t>(1, video.frames.size() / 31);
    video.forEach([&](size_t, const cv::Mat& m) { if (some.size() < 31) some.push_back(m.clone()); }, 0, video.frames.size(), step);
    cv::Mat bg = medianOfImages(some);
    some.clear();
    cv::imwrite(out + "_background.png", bg);

    double matchScore = 0;
    cv::Point off = findCropOffset(bg, sensor, matchScore);
    // ROI and tank in the coordinates of the recording
    p.roiLeft -= off.x; p.roiTop -= off.y; p.roiCenterX -= off.x; p.roiCenterY -= off.y;
    if (p.tankWidth > 0) { p.tankLeft -= off.x; p.tankTop -= off.y; }

    cv::Point2d o(0, 0);
    double mmPerPx = 0;
    if (origin.size() == 4) {
        for (auto& q : origin) o += q * 0.25;
        double side = 0;
        for (int k = 0; k < 4; k++) side += cv::norm(origin[k] - origin[(k + 1) % 4]) / 4.0;
        mmPerPx = tankMm() / side;
    }
    else if (origin.size() == 3) {
        // circle through three points: centre and diameter
        cv::Point2d a = origin[0], b = origin[1], c = origin[2];
        double d = 2 * (a.x * (b.y - c.y) + b.x * (c.y - a.y) + c.x * (a.y - b.y));
        double a2 = a.dot(a), b2 = b.dot(b), c2 = c.dot(c);
        o = cv::Point2d((a2 * (b.y - c.y) + b2 * (c.y - a.y) + c2 * (a.y - b.y)) / d, (a2 * (c.x - b.x) + b2 * (a.x - c.x) + c2 * (b.x - a.x)) / d);
        mmPerPx = tankMm() / (2 * cv::norm(a - o));
    }
    // the tank walls (the origin points) for the distance to the wall
    std::vector<cv::Point2d> wall = origin;

    FILE* info = fopen((out + "_info.txt").c_str(), "w");
    fprintf(info, "video %s\nframes %zu\nsize %d %d\nduration_s %.3f\ncrop_offset %d %d\nmatch_score %.4f\n"
            "origin_px %.2f %.2f\nmm_per_px %.6f\nroi %s %.1f %.1f %.1f %.1f %.1f %.1f %.1f\n",
            argv[1], video.frames.size(), video.width, video.height, video.frames.back().time, off.x, off.y, matchScore,
            o.x, o.y, mmPerPx, fishRoiTypeToString(p.roiType).c_str(), p.roiLeft + off.x, p.roiTop + off.y, p.roiWidth, p.roiHeight,
            p.roiCenterX + off.x, p.roiCenterY + off.y, p.roiRadius);
    fprintf(info, "wall_points_px");
    for (auto& q : wall) fprintf(info, " %.1f %.1f", q.x, q.y);
    fprintf(info, "\n");
    fclose(info);
    printf("crop offset (%d, %d), match %.3f, %.4f mm/px\n", off.x, off.y, matchScore, mmPerPx);

    FishTracker tracker;
    tracker.setBackground(bg, p);
    if (!tracker.isReady()) { printf("tracker not ready\n"); return 1; }

    FILE* csv = fopen((out + "_frames.csv").c_str(), "w");
    fprintf(csv, "frame,t,found,x_px,y_px,cx_px,cy_px,x_mm,y_mm,heading_deg,a_px,b_px,area_px,likelihood,lfish,lmask,eyes_seen,"
            "body_ok,body_len_px,tail_angle_deg,curv_total_deg,curv_signed_deg,curv_max_per_px,tail_lateral_px,"
            "eyes_ok,eye_left_deg,eye_right_deg,eye_dist_px,eye_area_px,ms,wc_along_px,wc_across_px,"
            "seg0_deg,seg1_deg,seg2_deg,seg3_deg,seg4_deg,seg5_deg,seg6_deg,seg7_deg,seg8_deg,seg9_deg,seg10_deg,seg11_deg,seg12_deg,seg13_deg,seg14_deg\n");
    std::vector<cv::Mat> qc;
    double nextQc = 5.0;
    size_t nFound = 0;
    auto start = std::chrono::steady_clock::now();
    video.forEach([&](size_t i, const cv::Mat& img) {
        double t = video.frames[i].time;
        auto t0 = std::chrono::steady_clock::now();
        FishEllipse e = tracker.track(img, t);
        Body body;
        cv::Mat crop;
        if (e.found) {
            nFound++;
            // the fish aligned with its head to the right: 3.5 a behind the centre, 2 a in front, 2 a to the sides
            const cv::Mat& bgNow = tracker.getBackground();
            double a = std::max(8.0, e.a);
            int W = (int)std::ceil(5.5 * a), H = (int)std::ceil(4.0 * a);
            double u0 = 3.5 * a, v0 = 2.0 * a;
            double c = std::cos(e.theta), s = std::sin(e.theta);
            double cx = e.centerX != 0 ? e.centerX : e.x, cy = e.centerY != 0 ? e.centerY : e.y;
            cv::Matx23d M(c, -s, cx - u0 * c + v0 * s, s, c, cy - u0 * s - v0 * c);
            cv::Mat f, b, d, th;
            cv::warpAffine(img, f, cv::Mat(M), cv::Size(W, H), cv::INTER_LINEAR | cv::WARP_INVERSE_MAP, cv::BORDER_REPLICATE);
            cv::warpAffine(bgNow, b, cv::Mat(M), cv::Size(W, H), cv::INTER_LINEAR | cv::WARP_INVERSE_MAP, cv::BORDER_REPLICATE);
            cv::absdiff(f, b, d);
            b.convertTo(th, CV_8U, p.relativeThreshold);
            cv::max(th, cv::Scalar(std::max(1, p.backgroundThreshold)), th);
            body = measureBody(d, th, cv::Point2d(u0, v0));
            crop = f;
        }
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        double xs = e.x + off.x, ys = e.y + off.y;
        double xm = (xs - o.x) * mmPerPx, ym = (o.y - ys) * mmPerPx;
        if (e.found)
            fprintf(csv, "%zu,%.6f,1,%.2f,%.2f,%.2f,%.2f,%.3f,%.3f,%.2f,%.2f,%.2f,%.0f,%.4f,%.4f,%.4f,%d,", i, t, xs, ys,
                    e.centerX + off.x, e.centerY + off.y, xm, ym, -e.theta * 180.0 / PI, e.a, e.b, e.area, e.likelihood,
                    e.likelihoodFish, e.likelihoodMask, e.eyesSeen ? 1 : 0);
        else
            fprintf(csv, "%zu,%.6f,0,,,,,,,,,,,,,,,", i, t);
        if (body.ok)
            fprintf(csv, "1,%.2f,%.2f,%.2f,%.2f,%.4f,%.2f,", body.lengthPx, body.tailAngle, body.curvTotal, body.curvSigned, body.curvMax, body.tailLateralPx);
        else
            fprintf(csv, "0,,,,,,,");
        if (body.eyes)
            fprintf(csv, "1,%.2f,%.2f,%.2f,%.1f,%.3f", body.eyeAngleL, body.eyeAngleR, body.eyeDistPx, body.eyeAreaMean, ms);
        else
            fprintf(csv, "0,,,,,%.3f", ms);
        if (body.ok) {
            fprintf(csv, ",%.3f,%.3f", body.wcAlong, body.wcAcross);
            for (int k = 0; k < Body::NSEG_OUT; k++) fprintf(csv, ",%.2f", body.segAngle[k]);
        } else
            fprintf(csv, ",,,,,,,,,,,,,,,,,");
        fprintf(csv, "\n");
        if (t >= nextQc && qc.size() < 80) {
            nextQc += 10.0;
            cv::Mat tile(120, 165, CV_8UC3, cv::Scalar(255, 255, 255));
            if (!crop.empty()) {
                cv::Mat col; cv::cvtColor(crop, col, cv::COLOR_GRAY2BGR);
                if (body.ok) for (size_t k = 0; k + 1 < body.midline.size(); k++)
                    cv::line(col, body.midline[k], body.midline[k + 1], cv::Scalar(224, 125, 37), 1, cv::LINE_AA);
                double z = std::min(165.0 / col.cols, 100.0 / col.rows);
                cv::resize(col, col, cv::Size(), z, z, cv::INTER_NEAREST);
                col.copyTo(tile(cv::Rect(0, 0, col.cols, col.rows)));
            }
            char txt[64];
            snprintf(txt, sizeof txt, "%.0fs tail %.0f", t, body.ok ? body.tailAngle : 0.0);
            cv::putText(tile, txt, cv::Point(2, 115), cv::FONT_HERSHEY_SIMPLEX, 0.38, cv::Scalar(25, 25, 25), 1, cv::LINE_AA);
            qc.push_back(tile);
        }
        if (i % 20000 == 0 && i > 0) {
            double el = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            printf("  frame %zu of %zu, %.0f s\n", i, video.frames.size(), el);
        }
    });
    fclose(csv);
    if (!qc.empty()) {
        const size_t cols = 8;
        std::vector<cv::Mat> rows;
        for (size_t k = 0; k < qc.size(); k += cols) {
            std::vector<cv::Mat> r;
            for (size_t c = 0; c < cols; c++) r.push_back(k + c < qc.size() ? qc[k + c] : cv::Mat(120, 165, CV_8UC3, cv::Scalar(255, 255, 255)));
            cv::Mat m; cv::hconcat(r, m); rows.push_back(m);
        }
        cv::Mat all; cv::vconcat(rows, all);
        cv::imwrite(out + "_qc.jpg", all);
    }
    double el = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    printf("done: found %.1f %% of %zu frames in %.0f s\n", 100.0 * nFound / video.frames.size(), video.frames.size(), el);
    return 0;
}
