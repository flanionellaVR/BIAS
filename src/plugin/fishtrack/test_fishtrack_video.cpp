// The Fish Track tracker on a recorded video, without BIAS and without a camera:
// for tuning the settings on a recording and for checking a change of the tracker.
//
//   test_fishtrack_video <video> <output folder> [key=value ...]
//
// The background is the median of lit frames spread over the video (or bg=<image>).
// Every frame is tracked with FishTracker::trackAll(). The program writes, into the
// output folder:
//   background.png  the background used
//   track.csv       one line per frame: lit, fish found, and x, y, theta, a, b, area
//                   of each fish (empty if not found), and the time tracking took
//   overlay_*.png   frames with the fish drawn: every overlayEvery-th frame, and up
//                   to 40 frames in which not all fish were found
// and prints the share of the lit frames with all fish found in each 10 s of the
// video and in its last 10 s, and the time per frame.
//
// Keys, as in FishTrackParams: numFish, algorithm (subsample, resize_area, full_res),
// downsampleFactor, fishVsBgMode (darker, brighter, any), relativeThreshold,
// backgroundThreshold, minArea, maxArea, maxCandidates, mergeCells, shiftTolerance,
// fillHoles, minLitFraction, bgFadeTime, maxSpeed, reachSlack, areaSigma,
// splitAreaFactor, fishLostAfter, weightByContrast (0 or 1), refineFullRes (0 or 1).
// Others: roi=<left>,<top>,<width>,<height> (a rectangle ROI), bg=<image file>,
// bgFrames=<frames in the median> (200), fps=<frame rate> (default: the video's),
// start=<first frame> (0), count=<frames> (all), overlayEvery=<frames> (0: none),
// crop=1 (track only the box of the ROI, as the plugin does with the camera crop).

#include "fish_tracker.hpp"
#include <opencv2/opencv.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <string>
#include <vector>

using namespace bias;

static const double PI = 3.14159265358979323846;
static const int MAX_MISS_OVERLAYS = 40;

static cv::Mat toGray(const cv::Mat& frame)
{
    if (frame.channels() == 1) return frame;
    cv::Mat gray;
    cv::cvtColor(frame, gray, cv::COLOR_BGR2GRAY);
    return gray;
}

// Median of lit frames spread over the video, each scaled to the brightness of the brightest
static cv::Mat backgroundFromVideo(const std::string& path, int nFrames, double minLitFraction)
{
    cv::VideoCapture cap(path);
    int total = (int)cap.get(cv::CAP_PROP_FRAME_COUNT);
    if (!cap.isOpened() || total <= 0) return cv::Mat();
    int step = std::max(1, total / std::max(1, nFrames));
    std::vector<cv::Mat> frames;
    std::vector<double> means;
    cv::Mat frame;
    for (int i = 0; i < total; i++) {
        if (i % step != 0) {
            if (!cap.grab()) break;
            continue;
        }
        if (!cap.read(frame)) break;
        cv::Mat gray = toGray(frame).clone();
        means.push_back(cv::mean(gray)[0]);
        frames.push_back(gray);
    }
    if (frames.empty()) return cv::Mat();
    double maxMean = *std::max_element(means.begin(), means.end());
    std::vector<cv::Mat> lit;
    for (size_t i = 0; i < frames.size(); i++) {
        if (means[i] >= std::max(0.5, minLitFraction) * maxMean) {
            cv::Mat scaled;
            frames[i].convertTo(scaled, CV_8U, maxMean / std::max(1.0, means[i]));
            lit.push_back(scaled);
        }
    }
    printf("background: median of %d of %d frames (brightness at least %.0f%% of the brightest)\n",
            (int)lit.size(), (int)frames.size(), 100.0 * std::max(0.5, minLitFraction));
    return medianOfImages(lit);
}

static void drawFish(cv::Mat& image, const std::vector<FishEllipse>& fishes)
{
    static const cv::Scalar colors[] = {cv::Scalar(0, 0, 255), cv::Scalar(0, 255, 0), cv::Scalar(255, 128, 0), cv::Scalar(0, 255, 255)};
    for (size_t i = 0; i < fishes.size(); i++) {
        const FishEllipse& f = fishes[i];
        if (!f.found) continue;
        cv::Scalar color = colors[i % 4];
        double cx = (f.centerX != 0.0 || f.centerY != 0.0) ? f.centerX : f.x;
        double cy = (f.centerX != 0.0 || f.centerY != 0.0) ? f.centerY : f.y;
        cv::ellipse(image, cv::Point2d(cx, cy), cv::Size2d(std::max(1.0, f.a), std::max(1.0, f.b)),
                f.theta * 180.0 / PI, 0, 360, color, 1, cv::LINE_AA);
        cv::Point2d p(f.x, f.y);
        cv::Point2d head(f.x + 1.2 * f.a * std::cos(f.theta), f.y + 1.2 * f.a * std::sin(f.theta));
        cv::arrowedLine(image, p, head, color, 1, cv::LINE_AA, 0, 0.3);
        cv::putText(image, std::to_string(i + 1), p + cv::Point2d(8, -8), cv::FONT_HERSHEY_SIMPLEX, 0.5, color, 1, cv::LINE_AA);
    }
}

int main(int argc, char** argv)
{
    if (argc < 3) {
        fprintf(stderr, "usage: test_fishtrack_video <video> <output folder> [key=value ...]\n");
        return 2;
    }
    std::string videoPath = argv[1];
    std::string outDir = argv[2];

    FishTrackParams params;
    std::string bgPath;
    int bgFrames = 200;
    double fps = 0.0;
    long start = 0, count = -1;
    int overlayEvery = 0;
    bool crop = false;
    long debugFrom = -1, debugTo = -1; // frames whose candidates are printed
    std::vector<long> dumpFrames;
    std::string saveModelsPath, loadModelsPath; // the models of the fish: written at the end, read at the start
    int candidatesEvery = 0;           // every n-th frame all candidates are written to candidates.csv
    std::map<std::string, std::function<void(const std::string&)>> keys = {
        {"numFish", [&](const std::string& v) { params.numFish = std::stoi(v); }},
        {"algorithm", [&](const std::string& v) { fishTrackAlgorithmFromString(v, params.algorithm); }},
        {"downsampleFactor", [&](const std::string& v) { params.downsampleFactor = std::stoi(v); }},
        {"fishVsBgMode", [&](const std::string& v) {
            params.fishVsBgMode = v == "darker" ? FISH_DARKER_THAN_BG : v == "brighter" ? FISH_BRIGHTER_THAN_BG : FISH_ANY_DIFFERENCE_BG; }},
        {"relativeThreshold", [&](const std::string& v) { params.relativeThreshold = std::stod(v); }},
        {"backgroundThreshold", [&](const std::string& v) { params.backgroundThreshold = std::stoi(v); }},
        {"minArea", [&](const std::string& v) { params.minArea = std::stoi(v); }},
        {"maxArea", [&](const std::string& v) { params.maxArea = std::stod(v); }},
        {"maxCandidates", [&](const std::string& v) { params.maxCandidates = std::stoi(v); }},
        {"mergeCells", [&](const std::string& v) { params.mergeCells = std::stoi(v); }},
        {"shiftTolerance", [&](const std::string& v) { params.shiftTolerance = std::stoi(v); }},
        {"fillHoles", [&](const std::string& v) { params.fillHoles = std::stoi(v); }},
        {"minLitFraction", [&](const std::string& v) { params.minLitFraction = std::stod(v); }},
        {"bgFadeTime", [&](const std::string& v) { params.bgFadeTime = std::stod(v); }},
        {"maxSpeed", [&](const std::string& v) { params.maxSpeed = std::stod(v); }},
        {"reachSlack", [&](const std::string& v) { params.reachSlack = std::stod(v); }},
        {"areaSigma", [&](const std::string& v) { params.areaSigma = std::stod(v); }},
        {"splitAreaFactor", [&](const std::string& v) { params.splitAreaFactor = std::stod(v); }},
        {"fishLostAfter", [&](const std::string& v) { params.lostAfter = std::stod(v); }}, // its name before the merge
        {"speedScale", [&](const std::string& v) { params.speedScale = std::stod(v); }},
        {"mustMoveWithin", [&](const std::string& v) { params.mustMoveWithin = std::stod(v); }},
        {"moveToAcquireAfter", [&](const std::string& v) { params.moveToAcquireAfter = std::stod(v); }},
        {"reflectionDistance", [&](const std::string& v) { params.reflectionDistance = std::stod(v); }},
        {"relearnAfter", [&](const std::string& v) { params.relearnAfter = std::stod(v); }},
        {"minFollowFishLikelihood", [&](const std::string& v) { params.minFollowFishLikelihood = std::stod(v); }},
        {"lostAfter", [&](const std::string& v) { params.lostAfter = std::stod(v); }},
        {"acquireLikelihood", [&](const std::string& v) { params.acquireLikelihood = std::stod(v); }},
        {"maskUpdateLikelihood", [&](const std::string& v) { params.maskUpdateLikelihood = std::stod(v); }},
        {"minLikelihood", [&](const std::string& v) { params.minLikelihood = std::stod(v); }},
        {"confirmLikelihood", [&](const std::string& v) { params.confirmLikelihood = std::stod(v); }},
        {"positionNoise", [&](const std::string& v) { params.positionNoise = std::stod(v); }},
        {"shapeSigma", [&](const std::string& v) { params.shapeSigma = std::stod(v); }},
        {"bootstrapMinArea", [&](const std::string& v) { params.bootstrapMinArea = std::stod(v); }},
        {"bootstrapMaxArea", [&](const std::string& v) { params.bootstrapMaxArea = std::stod(v); }},
        {"bootstrapMinElongation", [&](const std::string& v) { params.bootstrapMinElongation = std::stod(v); }},
        {"maxAreaFactor", [&](const std::string& v) { params.maxAreaFactor = std::stod(v); }},
        {"acquireMinFishLikelihood", [&](const std::string& v) { params.acquireMinFishLikelihood = std::stod(v); }},
        {"pathMissLikelihood", [&](const std::string& v) { params.pathMissLikelihood = std::stod(v); }},
        {"pathEnterLikelihood", [&](const std::string& v) { params.pathEnterLikelihood = std::stod(v); }},
        {"pathTracking", [&](const std::string& v) { params.pathTracking = std::stoi(v) != 0; }},
        {"pickedUpMustMove", [&](const std::string& v) { params.pickedUpMustMove = std::stoi(v) != 0; }},
        {"stillAnywhere", [&](const std::string& v) { params.stillAnywhere = std::stoi(v) != 0; }},
        {"rankByDistance", [&](const std::string& v) { params.rankByDistance = std::stoi(v) != 0; }},
        {"headFromShape", [&](const std::string& v) { params.headFromShape = std::stoi(v) != 0; }},
        {"learnFromContinuity", [&](const std::string& v) { params.learnFromContinuity = std::stoi(v) != 0; }},
        {"globalCandidates", [&](const std::string& v) { params.globalCandidates = std::stoi(v); }},
        {"maskAdaptFrames", [&](const std::string& v) { params.maskAdaptFrames = std::stoi(v); }},
        {"weightByContrast", [&](const std::string& v) { params.weightByContrast = std::stoi(v) != 0; }},
        {"refineFullRes", [&](const std::string& v) { params.refineFullRes = std::stoi(v) != 0; }},
        {"roi", [&](const std::string& v) {
            std::vector<double> values;
            size_t from = 0;
            while (from <= v.size()) {
                size_t comma = v.find(',', from);
                values.push_back(std::stod(v.substr(from, comma == std::string::npos ? std::string::npos : comma - from)));
                if (comma == std::string::npos) break;
                from = comma + 1;
            }
            if (values.size() == 4) {
                params.roiType = FISH_ROI_RECTANGLE;
                params.roiLeft = values[0]; params.roiTop = values[1]; params.roiWidth = values[2]; params.roiHeight = values[3];
            } }},
        // the corners of the area: x1,y1,x2,y2,x3,y3,x4,y4
        {"roiCorners", [&](const std::string& v) {
            std::vector<double> values;
            size_t from = 0;
            while (from <= v.size()) {
                size_t comma = v.find(',', from);
                values.push_back(std::stod(v.substr(from, comma == std::string::npos ? std::string::npos : comma - from)));
                if (comma == std::string::npos) break;
                from = comma + 1;
            }
            if (values.size() >= 6 && values.size() % 2 == 0) {
                params.roiType = FISH_ROI_CORNERS;
                params.roiCorners.clear();
                for (size_t i = 0; i + 1 < values.size(); i += 2) {
                    params.roiCorners.push_back(cv::Point2d(values[i], values[i + 1]));
                }
            } }},
        {"roiInset", [&](const std::string& v) { params.roiInset = std::stod(v); }},
        {"headWeightOutline", [&](const std::string& v) { params.headWeightOutline = std::stod(v); }},
        {"headWeightFeatures", [&](const std::string& v) { params.headWeightFeatures = std::stod(v); }},
        {"headWeightModel", [&](const std::string& v) { params.headWeightModel = std::stod(v); }},
        {"headModelVoteFull", [&](const std::string& v) { params.headModelVoteFull = std::stod(v); }},
        {"headWeightEyes", [&](const std::string& v) { params.headWeightEyes = std::stod(v); }},
        {"headWeightMass", [&](const std::string& v) { params.headWeightMass = std::stod(v); }},
        {"headWeightShape", [&](const std::string& v) { params.headWeightShape = std::stod(v); }},
        {"headWeightMotion", [&](const std::string& v) { params.headWeightMotion = std::stod(v); }},
        {"headWeightContinuity", [&](const std::string& v) { params.headWeightContinuity = std::stod(v); }},
        {"headWeightTail", [&](const std::string& v) { params.headWeightTail = std::stod(v); }},
        {"headMotionWindow", [&](const std::string& v) { params.headMotionWindow = std::stod(v); }},
        {"headMotionMinMove", [&](const std::string& v) { params.headMotionMinMove = std::stod(v); }},
        {"headFlipTime", [&](const std::string& v) { params.headFlipTime = std::stod(v); }},
        {"headFlipStillTime", [&](const std::string& v) { params.headFlipStillTime = std::stod(v); }},
        {"headSlowMotion", [&](const std::string& v) { params.headSlowMotion = std::stod(v); }},
        {"headMinElongation", [&](const std::string& v) { params.headMinElongation = std::stod(v); }},
        {"headFlipThreshold", [&](const std::string& v) { params.headFlipThreshold = std::stod(v); }},
        {"minHeadVoteForLearning", [&](const std::string& v) { params.minHeadVoteForLearning = std::stod(v); }},
        {"learnClearance", [&](const std::string& v) { params.learnClearance = std::stod(v); }},
        {"distanceFloor", [&](const std::string& v) { params.distanceFloor = std::stod(v); }},
        {"learnNeedsHeadAtStart", [&](const std::string& v) { params.learnNeedsHeadAtStart = std::stoi(v) != 0; }},
        {"likelihoodFromContrast", [&](const std::string& v) { params.likelihoodFromContrast = std::stoi(v) != 0; }},
        {"pathResumeNear", [&](const std::string& v) { params.pathResumeNear = std::stoi(v) != 0; }},
        {"fitPosition", [&](const std::string& v) { params.fitPosition = std::stoi(v) != 0; }},
        {"headSlowTime", [&](const std::string& v) { params.headSlowTime = std::stod(v); }},
        {"growThreshold", [&](const std::string& v) { params.growThreshold = std::stod(v); }},
        {"growReach", [&](const std::string& v) { params.growReach = std::stod(v); }},
        {"bgKeepLost", [&](const std::string& v) { params.bgKeepLost = std::stod(v); }},
        {"stealAfterStill", [&](const std::string& v) { params.stealAfterStill = std::stod(v); }},
        {"predictFor", [&](const std::string& v) { params.predictFor = std::stod(v); }},
        {"headingFilterHz", [&](const std::string& v) { params.headingFilterHz = std::stod(v); }},
        {"headingFilterBeta", [&](const std::string& v) { params.headingFilterBeta = std::stod(v); }},
        {"likelihoodFromPeak", [&](const std::string& v) { params.likelihoodFromPeak = std::stoi(v) != 0; }},
        {"peakSigma", [&](const std::string& v) { params.peakSigma = std::stod(v); }},
        {"minPeak", [&](const std::string& v) { params.minPeak = std::stod(v); }},
        {"staticSpotsBlock", [&](const std::string& v) { params.staticSpotsBlock = std::stoi(v) != 0; }},
        {"fishLikelihoodWindow", [&](const std::string& v) { params.fishLikelihoodWindow = std::stod(v); }},
        {"bgKeepFollowsLight", [&](const std::string& v) { params.bgKeepFollowsLight = std::stoi(v) != 0; }},
        {"headSlowTail", [&](const std::string& v) { params.headSlowTail = std::stod(v); }},
        {"headSlowMass", [&](const std::string& v) { params.headSlowMass = std::stod(v); }},
        {"headSlowReverse", [&](const std::string& v) { params.headSlowReverse = std::stod(v); }},
        {"fadeRestingFish", [&](const std::string& v) { params.fadeRestingFish = std::stoi(v) != 0; }},
        {"positionPoint", [&](const std::string& v) { fishPositionPointFromString(v, params.positionPoint); }},
        {"fishType", [&](const std::string&) {}}, // applied before the other settings, see below
        {"candidatesEvery", [&](const std::string& v) { candidatesEvery = std::stoi(v); }},
        {"dumpFrames", [&](const std::string& v) {
            // frames of which a crop around each fish is written: the frame, its
            // difference to the background (4 x, gray is none) and where that is more
            // than 4 gray levels brighter (white) or darker (black)
            size_t at = 0;
            while (at < v.size()) {
                size_t comma = v.find(',', at);
                if (comma == std::string::npos) comma = v.size();
                dumpFrames.push_back(std::stol(v.substr(at, comma - at)));
                at = comma + 1;
            }
        }},
        {"saveModels", [&](const std::string& v) { saveModelsPath = v; }},
        {"loadModels", [&](const std::string& v) { loadModelsPath = v; }},
        {"debugFrom", [&](const std::string& v) { debugFrom = std::stol(v); }},
        {"debugTo", [&](const std::string& v) { debugTo = std::stol(v); }},
        {"bg", [&](const std::string& v) { bgPath = v; }},
        {"bgFrames", [&](const std::string& v) { bgFrames = std::stoi(v); }},
        {"fps", [&](const std::string& v) { fps = std::stod(v); }},
        {"start", [&](const std::string& v) { start = std::stol(v); }},
        {"count", [&](const std::string& v) { count = std::stol(v); }},
        {"overlayEvery", [&](const std::string& v) { overlayEvery = std::stoi(v); }},
        {"crop", [&](const std::string& v) { crop = std::stoi(v) != 0; }},
    };
    // The kind of fish presets the settings which depend on it; the other settings
    // are set after it. Not given: a larva with one fish, an adult with several (what
    // the two rigs used before there was this setting).
    {
        int numFish = 1;
        FishType fishType = FISH_TYPE_LARVA;
        bool given = false;
        for (int i = 3; i < argc; i++) {
            std::string arg = argv[i];
            if (arg.compare(0, 8, "numFish=") == 0) numFish = std::stoi(arg.substr(8));
            if (arg.compare(0, 9, "fishType=") == 0) {
                if (!fishTypeFromString(arg.substr(9), fishType)) {
                    fprintf(stderr, "unknown fish type %s\n", arg.substr(9).c_str());
                    return 2;
                }
                given = true;
            }
        }
        applyFishType(given ? fishType : (numFish > 1 ? FISH_TYPE_ADULT : FISH_TYPE_LARVA), params);
    }
    for (int i = 3; i < argc; i++) {
        std::string arg = argv[i];
        size_t eq = arg.find('=');
        auto it = eq == std::string::npos ? keys.end() : keys.find(arg.substr(0, eq));
        if (it == keys.end()) {
            fprintf(stderr, "unknown argument %s\n", argv[i]);
            return 2;
        }
        it->second(arg.substr(eq + 1));
    }

    cv::Mat bg = bgPath.empty() ? backgroundFromVideo(videoPath, bgFrames, params.minLitFraction)
                                : cv::imread(bgPath, cv::IMREAD_GRAYSCALE);
    if (bg.empty()) {
        fprintf(stderr, "no background image\n");
        return 1;
    }
    cv::imwrite(outDir + "/background.png", bg);
    const cv::Mat fullBg = bg;

    // camera crop: the box of the ROI with the margin the plugin adds
    cv::Rect cropRect(0, 0, bg.cols, bg.rows);
    FishTrackParams trackParams = params;
    if (crop && params.roiType == FISH_ROI_RECTANGLE) {
        int margin = params.shiftTolerance + 2 * params.downsampleFactor;
        cropRect = cv::Rect(cvRound(params.roiLeft) - margin, cvRound(params.roiTop) - margin,
                cvRound(params.roiWidth) + 2 * margin, cvRound(params.roiHeight) + 2 * margin) & cropRect;
        bg = fullBg(cropRect).clone();
        trackParams.roiLeft -= cropRect.x;
        trackParams.roiTop -= cropRect.y;
        printf("crop: %d x %d at (%d, %d)\n", cropRect.width, cropRect.height, cropRect.x, cropRect.y);
    }
    if (crop && params.roiType == FISH_ROI_CORNERS && params.roiCorners.size() >= 3) {
        // the box around the corners, with the same margin
        int margin = params.shiftTolerance + 2 * params.downsampleFactor;
        double x0 = params.roiCorners[0].x, x1 = x0, y0 = params.roiCorners[0].y, y1 = y0;
        for (const cv::Point2d& p : params.roiCorners) {
            x0 = std::min(x0, p.x); x1 = std::max(x1, p.x);
            y0 = std::min(y0, p.y); y1 = std::max(y1, p.y);
        }
        cropRect = cv::Rect(cvFloor(x0) - margin, cvFloor(y0) - margin, cvCeil(x1 - x0) + 2 * margin, cvCeil(y1 - y0) + 2 * margin) & cropRect;
        bg = fullBg(cropRect).clone();
        for (cv::Point2d& p : trackParams.roiCorners) {
            p.x -= cropRect.x;
            p.y -= cropRect.y;
        }
        printf("crop: %d x %d at (%d, %d)\n", cropRect.width, cropRect.height, cropRect.x, cropRect.y);
    }

    cv::VideoCapture cap(videoPath);
    if (!cap.isOpened()) {
        fprintf(stderr, "could not open %s\n", videoPath.c_str());
        return 1;
    }
    if (fps <= 0.0) fps = cap.get(cv::CAP_PROP_FPS);
    if (fps <= 0.0) fps = 150.0;
    if (start > 0) cap.set(cv::CAP_PROP_POS_FRAMES, (double)start);

    FishTracker tracker;
    tracker.setBackground(bg, trackParams);
    if (!tracker.isReady()) {
        fprintf(stderr, "tracker not ready (background %d x %d)\n", bg.cols, bg.rows);
        return 1;
    }
    if (!loadModelsPath.empty()) {
        bool loaded = tracker.loadModels(loadModelsPath);
        printf("models of the fish %s %s\n", loaded ? "read from" : "NOT read from", loadModelsPath.c_str());
    }
    FILE* csv = nullptr;
#ifdef _MSC_VER
    if (fopen_s(&csv, (outDir + "/track.csv").c_str(), "w") != 0) csv = nullptr;
#else
    csv = fopen((outDir + "/track.csv").c_str(), "w");
#endif
    if (csv == nullptr) {
        fprintf(stderr, "could not write to %s\n", outDir.c_str());
        return 1;
    }
    fprintf(csv, "frame,time,lit,found");
    for (int i = 1; i <= std::max(1, params.numFish); i++) {
        fprintf(csv, ",x%d,y%d,theta%d,a%d,b%d,area%d", i, i, i, i, i, i);
    }
    fprintf(csv, ",proc_ms\n");
    // more per fish, in a file of its own so that track.csv stays comparable between
    // versions: the centre of the blob, the middle of the fitted model, and flags
    FILE* extra = nullptr;
#ifdef _MSC_VER
    if (fopen_s(&extra, (outDir + "/extra.csv").c_str(), "w") != 0) extra = nullptr;
#else
    extra = fopen((outDir + "/extra.csv").c_str(), "w");
#endif
    FILE* cands = nullptr;
    if (candidatesEvery > 0) {
#ifdef _MSC_VER
        if (fopen_s(&cands, (outDir + "/candidates.csv").c_str(), "w") != 0) cands = nullptr;
#else
        cands = fopen((outDir + "/candidates.csv").c_str(), "w");
#endif
        if (cands) fprintf(cands, "frame,x,y,a,b,area,peak,moving\n");
    }
    if (extra) {
        fprintf(extra, "frame");
        for (int i = 1; i <= std::max(1, params.numFish); i++) {
            fprintf(extra, ",cx%d,cy%d,bx%d,by%d,fitted%d,fitq%d,shared%d,axis%d,tail%d,model%d,motion%d,mass%d,vote%d,slow%d,peak%d,predicted%d,px%d,py%d,hx%d,hy%d", i, i, i, i, i, i, i, i, i, i, i, i, i, i, i, i, i, i, i, i);
        }
        fprintf(extra, "\n");
    }

    struct FrameResult { double time; bool lit; bool all; };
    std::vector<FrameResult> frames;
    std::vector<double> procMs;
    int missOverlays = 0;
    cv::Mat frame;
    for (long n = start; count < 0 || n < start + count; n++) {
        if (!cap.read(frame)) break;
        cv::Mat gray = toGray(frame);
        if (gray.size() != fullBg.size()) {
            fprintf(stderr, "frame %ld is %d x %d, background %d x %d\n", n, gray.cols, gray.rows, fullBg.cols, fullBg.rows);
            return 1;
        }
        cv::Mat cropped = gray(cropRect).clone(); // as the camera would send it
        double t = n / fps;
        auto t0 = std::chrono::steady_clock::now();
        std::vector<FishEllipse> fishes = tracker.trackAll(cropped, t);
        if (cands && n % candidatesEvery == 0) {
            for (const FishEllipse& c : tracker.getFrameCandidates()) {
                fprintf(cands, "%ld,%.1f,%.1f,%.1f,%.1f,%.0f,%.2f,%d\n", n, c.x + cropRect.x, c.y + cropRect.y, c.a, c.b, c.area, c.peak, c.likelihood > 0.5 ? 1 : 0);
            }
        }
        if (n >= debugFrom && n <= debugTo) {
            printf("frame %ld:", n);
            for (const FishEllipse& f : fishes) printf(" [%s %.0f,%.0f mask %d]", f.found ? "found" : "none", f.x, f.y, f.maskFrames);
            printf("\n");
            for (const FishEllipse& c : tracker.getLastCandidates()) {
                printf("    candidate %.0f,%.0f a %.1f b %.1f area %.0f: contrast %.3f area %.3f elongation %.3f distance %.3f mask %.3f -> %.4f\n",
                        c.x, c.y, c.a, c.b, c.area, c.likelihoodContrast, c.likelihoodArea, c.likelihoodElongation,
                        c.likelihoodDistance, c.likelihoodMask, c.likelihood);
            }
        }
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        for (FishEllipse& f : fishes) {
            f.x += cropRect.x;
            f.y += cropRect.y;
            f.centerX += cropRect.x;
            f.centerY += cropRect.y;
            f.bodyX += cropRect.x;
            f.bodyY += cropRect.y;
            f.headX += cropRect.x;
            f.headY += cropRect.y;
        }
        if (extra) {
            fprintf(extra, "%ld", n);
            for (const FishEllipse& f : fishes) {
                if (f.found) fprintf(extra, ",%.2f,%.2f,%.2f,%.2f,%d,%.3f,%d,%.4f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.2f", f.centerX, f.centerY, f.bodyX, f.bodyY, f.fitted ? 1 : 0, f.fitQuality, f.shared ? 1 : 0,
                        f.cueAxis, f.cueTail, f.cueModel, f.cueMotion, f.cueMass, f.headVote, f.slowEvidence, f.peak);
                else fprintf(extra, ",,,,,,,,,,,,,,,");
                // a fish which is not found but carried along its path
                if (f.predicted) fprintf(extra, ",1,%.2f,%.2f", f.x, f.y);
                else fprintf(extra, ",0,,");
                // its head end
                if (f.found || f.predicted) fprintf(extra, ",%.2f,%.2f", f.headX, f.headY);
                else fprintf(extra, ",,");
            }
            fprintf(extra, "\n");
        }
        if (std::find(dumpFrames.begin(), dumpFrames.end(), n) != dumpFrames.end()) {
            const cv::Mat& background = tracker.getBackground();
            for (size_t i = 0; i < fishes.size(); i++) {
                const FishEllipse& f = fishes[i];
                if (!f.found) continue;
                const int S = 100;
                cv::Rect box(cvRound(f.centerX - cropRect.x) - S / 2, cvRound(f.centerY - cropRect.y) - S / 2, S, S);
                box &= cv::Rect(0, 0, cropped.cols, cropped.rows);
                if (box.area() == 0) continue;
                cv::Mat a16, b16, diff, shown, sign, stretched, row;
                cropped(box).convertTo(a16, CV_16S);
                background(box).convertTo(b16, CV_16S);
                cv::Mat d = a16 - b16;
                d.convertTo(shown, CV_8U, 4.0, 128.0);
                sign = cv::Mat(box.size(), CV_8U, cv::Scalar(128));
                cv::Mat smooth;
                cv::blur(d, smooth, cv::Size(3, 3));
                sign.setTo(255, smooth > 4);
                sign.setTo(0, smooth < -4);
                cropped(box).convertTo(stretched, CV_8U, 4.0, -220.0);
                std::vector<cv::Mat> panels = { stretched, shown, sign };
                cv::hconcat(panels, row);
                cv::resize(row, row, cv::Size(), 5.0, 5.0, cv::INTER_NEAREST);
                cv::cvtColor(row, row, cv::COLOR_GRAY2BGR);
                // the heading reported, from the centre of the blob
                cv::Point2d c(5.0 * (f.centerX - cropRect.x - box.x), 5.0 * (f.centerY - cropRect.y - box.y));
                cv::arrowedLine(row, c, c + 5.0 * 1.5 * f.a * cv::Point2d(std::cos(f.theta), std::sin(f.theta)), cv::Scalar(0, 255, 0), 1, cv::LINE_AA);
                cv::ellipse(row, cv::RotatedRect(cv::Point2f((float)c.x, (float)c.y), cv::Size2f((float)(10.0 * f.a), (float)(10.0 * f.b)), (float)(f.theta * 180.0 / 3.14159265)), cv::Scalar(0, 200, 255), 1, cv::LINE_AA);
                char name[64];
                snprintf(name, sizeof(name), "/dump_%06ld_fish%d.png", n, (int)i + 1);
                cv::imwrite(outDir + name, row);
            }
        }
        bool lit = tracker.lastFrameLit();
        int found = 0;
        for (const FishEllipse& f : fishes) found += f.found ? 1 : 0;
        bool all = lit && found == (int)fishes.size();
        frames.push_back({t, lit, all});
        if (n > start) procMs.push_back(ms);

        fprintf(csv, "%ld,%.4f,%d,%d", n, t, lit ? 1 : 0, found);
        for (const FishEllipse& f : fishes) {
            if (f.found) fprintf(csv, ",%.2f,%.2f,%.4f,%.2f,%.2f,%.0f", f.x, f.y, f.theta, f.a, f.b, f.area);
            else fprintf(csv, ",,,,,,");
        }
        fprintf(csv, ",%.3f\n", ms);

        bool miss = lit && !all && missOverlays < MAX_MISS_OVERLAYS;
        if ((overlayEvery > 0 && (n - start) % overlayEvery == 0) || miss) {
            cv::Mat color;
            cv::cvtColor(gray, color, cv::COLOR_GRAY2BGR);
            if (params.roiType == FISH_ROI_RECTANGLE) {
                cv::rectangle(color, cv::Rect2d(params.roiLeft, params.roiTop, params.roiWidth, params.roiHeight),
                        cv::Scalar(0, 200, 255), 1);
            }
            if (params.roiType == FISH_ROI_CORNERS) {
                std::vector<cv::Point> outline;
                for (const cv::Point2d& p : fishRoiPolygon(params, true)) {
                    outline.push_back(cv::Point(cvRound(p.x), cvRound(p.y)));
                }
                if (outline.size() >= 3) {
                    cv::polylines(color, std::vector<std::vector<cv::Point>>(1, outline), true, cv::Scalar(0, 200, 255), 1);
                }
            }
            for (const FishEllipse& c : tracker.getLastCandidates()) {
                cv::circle(color, cv::Point2d(c.x + cropRect.x, c.y + cropRect.y), 3, cv::Scalar(255, 0, 255), 1, cv::LINE_AA);
            }
            drawFish(color, fishes);
            char name[64];
            snprintf(name, sizeof(name), "/overlay_%s%06ld.png", miss ? "miss_" : "", n);
            cv::imwrite(outDir + name, color);
            if (miss) missOverlays++;
        }
    }
    fclose(csv);
    if (extra) fclose(extra);
    if (cands) fclose(cands);

    // the model of each fish (several fish): outline and features, head to the right, 4 x
    for (int i = 0; i < params.numFish && params.numFish > 1; i++) {
        const cv::Mat& outline = tracker.getFishOutline(i);
        const cv::Mat& features = tracker.getFishFeatures(i);
        if (outline.empty()) continue;
        cv::Mat a, b, both;
        outline.convertTo(a, CV_8U, 255.0);
        if (!features.empty()) {
            double maxValue = 0.0;
            cv::minMaxLoc(features, nullptr, &maxValue);
            features.convertTo(b, CV_8U, maxValue > 0.0 ? 255.0 / maxValue : 0.0);
        }
        else {
            b = cv::Mat::zeros(a.size(), CV_8U);
        }
        cv::vconcat(a, b, both);
        cv::resize(both, both, cv::Size(), 4.0, 4.0, cv::INTER_NEAREST);
        cv::imwrite(outDir + "/model_fish" + std::to_string(i + 1) + ".png", both);
        printf("model of fish %d: %d frames\n", i + 1, tracker.getFishModelFrames(i));
        if (i == 0) printf("a fish which lay still gave way to something that moved: %d times\n", tracker.getStealCount());
    }
    if (!saveModelsPath.empty()) {
        bool saved = tracker.saveModels(saveModelsPath);
        printf("models of the fish %s %s\n", saved ? "written to" : "NOT written to", saveModelsPath.c_str());
    }
    if (!loadModelsPath.empty()) {
        printf("models read which were dropped as not those of the fish: %d\n", tracker.getLoadedModelsDropped());
    }
    if (frames.empty()) {
        fprintf(stderr, "no frames read\n");
        return 1;
    }

    // share of the lit frames with all fish, per 10 s and in the last 10 s
    auto share = [&](double t0, double t1, long& lit, long& all) {
        lit = all = 0;
        for (const FrameResult& f : frames) {
            if (f.time >= t0 && f.time < t1 && f.lit) {
                lit++;
                if (f.all) all++;
            }
        }
        return lit > 0 ? 100.0 * all / lit : 0.0;
    };
    double tEnd = frames.back().time + 1e-9;
    long lit = 0, all = 0, unlit = 0;
    for (const FrameResult& f : frames) unlit += f.lit ? 0 : 1;
    double minShare = 100.0;
    for (double t0 = frames.front().time; t0 < tEnd; t0 += 10.0) {
        double s = share(t0, std::min(t0 + 10.0, tEnd), lit, all);
        if (lit > 0) {
            printf("  %6.1f - %6.1f s: %5.1f%% (%ld of %ld lit frames)\n", t0, std::min(t0 + 10.0, tEnd), s, all, lit);
            if (t0 + 10.0 <= tEnd) minShare = std::min(minShare, s);
        }
    }
    double whole = share(frames.front().time, tEnd, lit, all);
    printf("all frames: %.1f%% (%ld of %ld lit frames, %ld unlit)\n", whole, all, lit, unlit);
    double last = share(tEnd - 10.0, tEnd, lit, all);
    printf("last 10 s: %.1f%% (%ld of %ld lit frames); worst full 10 s: %.1f%%\n", last, all, lit, minShare);
    if (!procMs.empty()) {
        std::vector<double> sorted = procMs;
        std::sort(sorted.begin(), sorted.end());
        auto q = [&](double p) { return sorted[std::min(sorted.size() - 1, (size_t)(p * sorted.size()))]; };
        printf("time per frame: median %.2f ms, 95th percentile %.2f ms, 99th %.2f ms, max %.2f ms\n",
                q(0.5), q(0.95), q(0.99), sorted.back());
    }
    return 0;
}
