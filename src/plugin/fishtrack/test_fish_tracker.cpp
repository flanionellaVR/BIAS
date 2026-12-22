// Test and timing of FishTracker without BIAS and without a camera.
//
//   test_fish_tracker [background image] [OpenCV threads] [dump file]
//
// With a dump file every result of the tracker is written to it, one line per call,
// so that two versions of the tracker can be compared call by call ("-" as the
// background image: the generated one).
//
// A fish is drawn into the background image (or into a generated 4504x4504
// background if none is given) at several positions and directions, together with
// sensor noise and small specks. Each algorithm has to find the fish; the program
// prints the error and the time per frame and returns 1 if a check fails.

#include "fish_tracker.hpp"
#include <opencv2/opencv.hpp>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace bias;

static const double PI = 3.14159265358979323846;

typedef std::chrono::steady_clock Clock;

static double msSince(Clock::time_point start)
{
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

// Fish seen from above: thick at the head, thinning out to the tail. theta points
// from the tail to the head. halfLength in pixels.
static void drawFish(cv::Mat& image, double x, double y, double theta, double halfLength, const cv::Scalar& color)
{
    double maxRadius = 0.2 * halfLength;
    for (int i = -(int)halfLength; i <= (int)halfLength; i++) {
        double u = i / halfLength; // -1 at the tail, 1 at the head
        double profile;
        if (u >= 0.4) {
            double v = (u - 0.4) / 0.6;
            profile = 0.15 + 0.85 * std::sqrt(std::max(0.0, 1.0 - v * v));
        }
        else {
            profile = 0.15 + 0.85 * (u + 1.0) / 1.4;
        }
        cv::Point centre(cvRound(x + i * std::cos(theta)), cvRound(y + i * std::sin(theta)));
        cv::circle(image, centre, std::max(1, cvRound(maxRadius * profile)), color, -1);
    }
}

struct Case
{
    double x, y, theta;
};

static double angleDiff(double a, double b)
{
    return std::abs(std::remainder(a - b, 2.0 * PI));
}

static FILE* dumpFile = nullptr;
static long dumpCall = 0;

static void openDump(const char* path)
{
#ifdef _MSC_VER
    if (fopen_s(&dumpFile, path, "w") != 0) dumpFile = nullptr;
#else
    dumpFile = fopen(path, "w");
#endif
    if (dumpFile) {
        fprintf(dumpFile, "call,time,found,x,y,centerX,centerY,a,b,theta,area,likelihoodFish,likelihoodMask,likelihood,maskFrames,eyesSeen\n");
    }
}

// track(), and one line per call in the dump file, if there is one
static FishEllipse trackDump(FishTracker& tracker, const cv::Mat& frame, double timeStamp)
{
    FishEllipse e = tracker.track(frame, timeStamp);
    if (dumpFile) {
        fprintf(dumpFile, "%ld,%.6f,%d,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.5f,%.1f,%.6f,%.6f,%.6f,%d,%d\n",
                dumpCall, timeStamp, e.found ? 1 : 0, e.x, e.y, e.centerX, e.centerY, e.a, e.b, e.theta, e.area,
                e.likelihoodFish, e.likelihoodMask, e.likelihood, e.maskFrames, e.eyesSeen ? 1 : 0);
    }
    dumpCall++;
    return e;
}

// A larva as the camera sees it from above: two dark eyes side by side at the front,
// a dark body behind them and a faint tail. strength 1: as dark as a larva; less: its
// image in the glass wall.
static void drawLarva(cv::Mat& frame, const cv::Mat& bg, cv::Point2d centre, double theta, double strength)
{
    int px = std::max(0, std::min(bg.cols - 1, cvRound(centre.x)));
    int py = std::max(0, std::min(bg.rows - 1, cvRound(centre.y)));
    const double bgValue = bg.at<uchar>(py, px);
    cv::Point2d axis(std::cos(theta), std::sin(theta)), across(-axis.y, axis.x);
    auto at = [&](double along, double side) { cv::Point2d p = centre + along * axis + side * across; return cv::Point(cvRound(p.x), cvRound(p.y)); };
    auto gray = [&](double darker) { return cv::Scalar(std::max(0.0, bgValue - strength * darker)); };
    cv::line(frame, at(-15, 0), at(-75, 0), gray(25.0), 6); // faint tail
    cv::ellipse(frame, at(0, 0), cv::Size(16, 6), theta * 180.0 / PI, 0, 360, gray(80.0), -1); // body
    cv::circle(frame, at(28, 7), 5, gray(bgValue), -1); // eyes
    cv::circle(frame, at(28, -7), 5, gray(bgValue), -1);
}

int main(int argc, char** argv)
{
    cv::Mat bg;
    if (argc > 1 && std::string(argv[1]) != "-") {
        bg = cv::imread(argv[1], cv::IMREAD_GRAYSCALE);
        if (bg.empty()) {
            fprintf(stderr, "could not read %s\n", argv[1]);
            return 1;
        }
    }
    else {
        // bright background with a gradient
        bg.create(4504, 4504, CV_8UC1);
        for (int y = 0; y < bg.rows; y++) {
            uchar* row = bg.ptr<uchar>(y);
            for (int x = 0; x < bg.cols; x++) {
                row[x] = (uchar)(150 + 60 * x / bg.cols + 30 * y / bg.rows);
            }
        }
    }
    if (argc > 2) {
        cv::setNumThreads(atoi(argv[2]));
    }
    if (argc > 3) {
        openDump(argv[3]);
    }
    printf("image %d x %d, OpenCV threads %d\n", bg.cols, bg.rows, cv::getNumThreads());

    const double halfLength = 100.0;
    std::vector<Case> cases;
    const double cx = bg.cols / 2.0, cy = bg.rows / 2.0;
    cases.push_back({ cx + 0.3, cy + 0.7, 0.6 });
    cases.push_back({ cx - 500.5, cy + 320.2, 2.5 });
    cases.push_back({ cx + 410.0, cy - 610.4, -1.2 });
    cases.push_back({ cx - 250.8, cy - 400.1, -2.9 });
    cases.push_back({ cx + 700.6, cy + 650.9, 1.5708 });

    // frames and the true position of the fish (centre of the pixels drawn)
    std::vector<cv::Mat> frames;
    std::vector<Case> truth;
    cv::RNG rng(1);
    for (const Case& c : cases) {
        cv::Mat frame = bg.clone();
        cv::Mat noise(bg.size(), CV_8SC1);
        rng.fill(noise, cv::RNG::NORMAL, 0, 3);
        cv::add(frame, noise, frame, cv::noArray(), CV_8U);
        for (int i = 0; i < 300; i++) {
            // one random number per statement: the order in which the arguments of a
            // call are evaluated is up to the compiler, and the frames would differ with it
            int px = rng.uniform(bg.cols / 8, bg.cols * 7 / 8);
            int py = rng.uniform(bg.rows / 8, bg.rows * 7 / 8);
            int speck = rng.uniform(1, 3);
            cv::circle(frame, cv::Point(px, py), speck, cv::Scalar(0), -1);
        }
        drawFish(frame, c.x, c.y, c.theta, halfLength, cv::Scalar(0));
        cv::Mat fishOnly = cv::Mat::zeros(bg.size(), CV_8UC1);
        drawFish(fishOnly, c.x, c.y, c.theta, halfLength, cv::Scalar(255));
        cv::Moments m = cv::moments(fishOnly, true);
        frames.push_back(frame);
        truth.push_back({ m.m10 / m.m00, m.m01 / m.m00, c.theta });
    }

    struct Setup
    {
        const char* name;
        FishTrackAlgorithm algorithm;
        int downsample;
        bool refine;
        double maxError; // pixels
    };
    std::vector<Setup> setups = {
        { "full_res", FISH_ALG_FULL_RES, 1, false, 1.0 },
        { "subsample 1/4", FISH_ALG_SUBSAMPLE, 4, false, 4.0 },
        { "subsample 1/4 + refine", FISH_ALG_SUBSAMPLE, 4, true, 1.0 },
        { "subsample 1/8", FISH_ALG_SUBSAMPLE, 8, false, 8.0 },
        { "subsample 1/8 + refine", FISH_ALG_SUBSAMPLE, 8, true, 1.0 },
        { "subsample 1/16 + refine", FISH_ALG_SUBSAMPLE, 16, true, 1.0 },
        { "resize_area 1/4", FISH_ALG_RESIZE_AREA, 4, false, 4.0 },
        { "resize_area 1/8 + refine", FISH_ALG_RESIZE_AREA, 8, true, 1.0 },
        { "opencl 1/8 + refine", FISH_ALG_OPENCL, 8, true, 1.0 },
    };

    int failures = 0;
    printf("\n%-26s %9s %9s %10s %10s\n", "algorithm", "mean ms", "max ms", "max err px", "max dtheta");
    for (const Setup& setup : setups) {
        FishTrackParams params;
        params.algorithm = setup.algorithm;
        params.downsampleFactor = setup.downsample;
        params.refineFullRes = setup.refine;
        params.minArea = 200;
        // the accuracy of each algorithm itself: no wave tolerance, which widens the
        // fish by up to shiftTolerance pixels where it lies over edges of the background
        params.shiftTolerance = 0;
        params.fillHoles = 0;
        params.mergeCells = 0;
        // single frames: nothing can be seen to move
        params.moveToAcquireAfter = 0.0;
        params.roiType = FISH_ROI_CIRCLE;
        params.roiCenterX = cx;
        params.roiCenterY = cy;
        params.roiRadius = 0.48 * std::min(bg.cols, bg.rows);
        FishTracker tracker;
        tracker.setBackground(bg, params);
        if (!tracker.isReady()) {
            printf("%-26s tracker not ready\n", setup.name);
            failures++;
            continue;
        }
        trackDump(tracker, frames[0], 0.0); // warm up (OpenCL compiles its kernels here)

        double totalMs = 0.0, maxMs = 0.0, maxErr = 0.0, maxDTheta = 0.0;
        int nTimed = 0;
        bool allFound = true;
        const int repeats = 10;
        for (int r = 0; r < repeats; r++) {
            for (size_t i = 0; i < frames.size(); i++) {
                tracker.reset(); // each frame on its own: the head has to come from the shape
                Clock::time_point start = Clock::now();
                FishEllipse ell = trackDump(tracker, frames[i], 0.0);
                double ms = msSince(start);
                totalMs += ms;
                maxMs = std::max(maxMs, ms);
                nTimed++;
                if (!ell.found) {
                    allFound = false;
                    continue;
                }
                maxErr = std::max(maxErr, std::hypot(ell.centerX - truth[i].x, ell.centerY - truth[i].y));
                maxDTheta = std::max(maxDTheta, angleDiff(ell.theta, truth[i].theta));
            }
        }
        bool ok = allFound && maxErr <= setup.maxError && maxDTheta < 0.1;
        printf("%-26s %9.2f %9.2f %10.2f %10.3f  %s%s\n", setup.name, totalMs / nTimed, maxMs, maxErr, maxDTheta,
                ok ? "ok" : "FAILED", tracker.usedOpenCLFallback() ? " (no OpenCL, subsample used)" : "");
        fflush(stdout);
        if (!ok) {
            failures++;
        }
    }

    // fish outside of the ROI, and no fish: nothing may be found
    {
        FishTrackParams params;
        params.roiType = FISH_ROI_CIRCLE;
        params.roiCenterX = cx;
        params.roiCenterY = cy;
        params.roiRadius = 300;
        FishTracker tracker;
        tracker.setBackground(bg, params);
        FishEllipse ell = trackDump(tracker, frames[4], 0.0);
        printf("\nfish outside of the ROI is ignored: %s\n", ell.found ? "FAILED" : "ok");
        if (ell.found) failures++;
        ell = trackDump(tracker, bg, 0.0);
        printf("background alone gives no fish: %s\n", ell.found ? "FAILED" : "ok");
        if (ell.found) failures++;
    }

    // median background: the fish is at a different place in each frame
    {
        Clock::time_point start = Clock::now();
        cv::Mat median = medianOfImages(frames);
        double ms = msSince(start);
        cv::Mat diff;
        cv::absdiff(median, bg, diff);
        // specks are drawn at random places, so they vanish as well
        int nWrong = cv::countNonZero(diff > 15);
        bool ok = nWrong == 0;
        printf("median of %d frames removes the fish: %s (%d pixels differ, %.0f ms)\n",
                (int)frames.size(), ok ? "ok" : "FAILED", nWrong, ms);
        if (!ok) failures++;
    }

    // A fish swimming in a circle. After 40 frames a round blob of twice the area of
    // the fish appears somewhere else: the largest blob is then not the fish, the
    // likelihoods have to keep the tracker on the fish.
    {
        FishTrackParams params;
        FishTracker tracker;
        tracker.setBackground(bg, params);
        const double fps = 75.8;
        const double pixelsPerFrame = 4.0; // 300 pixels per second
        const double radius = 300.0;
        const int nFrames = 120;
        const int distractorFrom = 40;
        double maxErr = 0.0, maxDTheta = 0.0, totalMs = 0.0, maxMs = 0.0;
        double minLikelihoodFish = 1.0, minLikelihoodMask = 1.0;
        int nWrong = 0, lastMaskFrames = 0, maxMsFrame = 0;
        for (int f = 0; f < nFrames; f++) {
            double angle = f * pixelsPerFrame / radius;
            double x = cx + radius * std::cos(angle);
            double y = cy + radius * std::sin(angle);
            double theta = angle + PI / 2.0; // swims along the circle
            cv::Mat frame = bg.clone();
            drawFish(frame, x, y, theta, halfLength, cv::Scalar(0));
            if (f >= distractorFrom) {
                cv::circle(frame, cv::Point(cvRound(cx - 900), cvRound(cy - 700)), 60, cv::Scalar(0), -1);
            }
            cv::Mat fishOnly = cv::Mat::zeros(bg.size(), CV_8UC1);
            drawFish(fishOnly, x, y, theta, halfLength, cv::Scalar(255));
            cv::Moments m = cv::moments(fishOnly, true);

            Clock::time_point start = Clock::now();
            FishEllipse ell = trackDump(tracker, frame, f / fps);
            double ms = msSince(start);
            totalMs += ms;
            if (f > 0 && ms > maxMs) { maxMs = ms; maxMsFrame = f; }
            double err = ell.found ? std::hypot(ell.centerX - m.m10 / m.m00, ell.centerY - m.m01 / m.m00) : 1e9;
            if (err > 2.0) {
                nWrong++;
                continue;
            }
            maxErr = std::max(maxErr, err);
            maxDTheta = std::max(maxDTheta, angleDiff(ell.theta, theta));
            if (f >= distractorFrom) {
                minLikelihoodFish = std::min(minLikelihoodFish, ell.likelihoodFish);
                minLikelihoodMask = std::min(minLikelihoodMask, ell.likelihoodMask);
            }
            lastMaskFrames = ell.maskFrames;
        }
        bool ok = nWrong == 0 && maxDTheta < 0.1 && lastMaskFrames > FishTracker::MASK_BOOTSTRAP_FRAMES;
        printf("\nmoving fish with a larger distractor: %s\n", ok ? "ok" : "FAILED");
        printf("  wrong frames %d of %d, max err %.2f px, max dtheta %.3f, mask built from %d frames\n",
                nWrong, nFrames, maxErr, maxDTheta, lastMaskFrames);
        printf("  with the distractor: fish likelihood at least %.2f, mask likelihood at least %.2f\n",
                minLikelihoodFish, minLikelihoodMask);
        printf("  %.2f ms per frame on average, %.2f ms at most\n", totalMs / nFrames, maxMs);
        if (!ok) failures++;

        // the fish jumps across the image: path tracking takes a single such frame for a
        // frame without the fish; without it, the fish likelihood has to collapse
        cv::Mat frame = bg.clone();
        drawFish(frame, cx + 1200, cy + 900, 0.3, halfLength, cv::Scalar(0));
        FishEllipse ell = trackDump(tracker, frame, nFrames / fps);
        bool jumpOk = !ell.found;
        printf("fish which jumps 1500 px in one frame, path tracking: %s: %s\n",
                ell.found ? "found" : "not found", jumpOk ? "ok" : "FAILED");
        if (!jumpOk) failures++;
        {
            // the hard limit: such a jump is never taken, with or without path tracking
            FishTrackParams limited = params;
            limited.pathTracking = false;
            FishTracker hard;
            hard.setBackground(bg, limited);
            for (int f = 0; f < 10; f++) {
                cv::Mat near = bg.clone();
                drawFish(near, cx + radius, cy + 4.0 * f, PI / 2.0, halfLength, cv::Scalar(0));
                trackDump(hard, near, f / fps);
            }
            FishEllipse far = trackDump(hard, frame, 10 / fps);
            bool limitOk = !far.found;
            printf("fish which jumps 1500 px in one frame, speed limit %.0f px/s: %s: %s\n",
                    limited.maxSpeed, far.found ? "found" : "not found", limitOk ? "ok" : "FAILED");
            if (!limitOk) failures++;
        }
        params.pathTracking = false;
        params.maxSpeed = 0.0; // the likelihood is checked here, not the hard limit
        FishTracker plain;
        plain.setBackground(bg, params);
        for (int f = 0; f < 10; f++) {
            cv::Mat near = bg.clone();
            drawFish(near, cx + radius, cy + 4.0 * f, PI / 2.0, halfLength, cv::Scalar(0));
            trackDump(plain, near, f / fps);
        }
        ell = trackDump(plain, frame, 10 / fps);
        jumpOk = ell.found && ell.likelihoodFish < 0.01;
        printf("fish which jumps 1500 px in one frame, no path tracking: fish likelihood %.4f: %s\n",
                ell.likelihoodFish, jumpOk ? "ok" : "FAILED");
        if (!jumpOk) failures++;
    }

    // A round blob larger than the fish is there from the first frame: the fish is
    // learned from the fish, not from the largest blob
    {
        FishTrackParams params;
        FishTracker tracker;
        tracker.setBackground(bg, params);
        const double fps = 75.8;
        int nWrong = 0;
        FishEllipse ell;
        for (int f = 0; f < 60; f++) {
            cv::Mat frame = bg.clone();
            double x = cx - 300 + 3.0 * f, y = cy + 200;
            drawFish(frame, x, y, 0.0, halfLength, cv::Scalar(0));
            cv::circle(frame, cv::Point(cvRound(cx + 500), cvRound(cy - 400)), 55, cv::Scalar(0), -1);
            ell = trackDump(tracker, frame, f / fps);
            if (!ell.found || std::hypot(ell.centerX - x, ell.centerY - y) > 30.0) nWrong++;
        }
        bool ok = nWrong == 0 && ell.maskFrames > FishTracker::MASK_BOOTSTRAP_FRAMES;
        printf("round blob larger than the fish from the start: %s (wrong frames %d of 60)\n", ok ? "ok" : "FAILED", nWrong);
        if (!ok) failures++;
    }

    // Something else is learned as the fish (the fish is not there yet and nothing
    // else stops it), then is never shaped like a fish again: the fish is forgotten
    // after relearnAfter, and the real fish is learned when it comes
    {
        FishTrackParams params;
        params.relearnAfter = 2.0;
        // with path tracking the blob is mostly taken as "fish not visible"; without
        // it, it is tracked, which is what the relearning has to end
        params.pathTracking = false;
        FishTracker tracker;
        tracker.setBackground(bg, params);
        const double fps = 75.8;
        cv::RNG rng(7);
        double relearnedAt = -1.0;
        int nRightAtEnd = 0;
        const int fishFrom = (int)(6.0 * fps);
        const int nFrames = fishFrom + (int)(3.0 * fps);
        for (int f = 0; f < nFrames; f++) {
            cv::Mat frame = bg.clone();
            cv::Point wrong(cvRound(cx + 400), cvRound(cy - 300));
            double x = cx - 300 + 2.0 * (f % 200), y = cy + 250;
            if (f < 40) {
                // learned instead of the fish: a blob as elongated and large as one
                cv::ellipse(frame, wrong, cv::Size(130, 35), 30.0, 0, 360, cv::Scalar(0), -1);
            }
            else {
                // ... which then flickers like a wave; later the real fish swims
                // one random number per statement, as above
                int blobDx = rng.uniform(-6, 7);
                int blobDy = rng.uniform(-6, 7);
                int blobRadius = rng.uniform(20, 45);
                cv::circle(frame, wrong + cv::Point(blobDx, blobDy), blobRadius, cv::Scalar(0), -1);
                if (f >= fishFrom) drawFish(frame, x, y, 0.0, halfLength, cv::Scalar(0));
            }
            FishEllipse ell = trackDump(tracker, frame, f / fps);
            if (relearnedAt < 0.0 && tracker.getRelearnCount() > 0) relearnedAt = f / fps;
            if (f >= nFrames - 75 && ell.found && std::hypot(ell.centerX - x, ell.centerY - y) < 30.0) nRightAtEnd++;
        }
        bool ok = relearnedAt > 0.0 && relearnedAt < fishFrom / fps && nRightAtEnd >= 70;
        printf("wrong thing learned first, then forgotten: %s (relearned after %.1f s, fish found in %d of the last 75 frames)\n",
                ok ? "ok" : "FAILED", relearnedAt, nRightAtEnd);
        if (!ok) failures++;
    }

    // The background image shows something which is gone when tracking starts: a
    // ghost of the size and shape of a fish which never moves. It is learned first,
    // forgotten after mustMoveWithin, and the fish which comes later is tracked
    // (default settings, with path tracking)
    {
        cv::Mat ghostBg = bg.clone();
        cv::Point ghost(cvRound(cx + 400), cvRound(cy - 300));
        cv::ellipse(ghostBg, ghost, cv::Size(110, 35), 30.0, 0, 360, cv::Scalar(255), -1);
        FishTrackParams params;
        params.mustMoveWithin = 3.0;
        FishTracker tracker;
        tracker.setBackground(ghostBg, params);
        const double fps = 75.8;
        double forgotAt = -1.0;
        int nRightAtEnd = 0;
        const int fishFrom = (int)(5.0 * fps);
        const int nFrames = fishFrom + (int)(4.0 * fps);
        for (int f = 0; f < nFrames; f++) {
            cv::Mat frame = bg.clone(); // the ghost is gone
            double x = cx - 400 + 2.0 * (f - fishFrom), y = cy + 250;
            if (f >= fishFrom) drawFish(frame, x, y, 0.0, halfLength, cv::Scalar(0));
            FishEllipse ell = trackDump(tracker, frame, f / fps);
            if (forgotAt < 0.0 && tracker.getRelearnCount() > 0) forgotAt = f / fps;
            if (f >= nFrames - 75 && ell.found && std::hypot(ell.centerX - x, ell.centerY - y) < 30.0) nRightAtEnd++;
        }
        bool ok = forgotAt > 0.0 && forgotAt < fishFrom / fps && nRightAtEnd >= 70;
        printf("ghost of the background learned first, forgotten as it does not move: %s (forgotten after %.1f s, fish found in %d of the last 75 frames)\n",
                ok ? "ok" : "FAILED", forgotAt, nRightAtEnd);
        if (!ok) failures++;
    }

    // A larva: two dark eyes side by side at the front, a dark body behind them and a
    // faint tail. It drifts slowly sideways, so its motion does not tell the head:
    // the eyes do, in every frame.
    {
        FishTrackParams params;
        params.minArea = 60;
        params.downsampleFactor = 4;
        params.mergeCells = 6;
        const double bgValue = cv::mean(bg(cv::Rect(cvRound(cx) - 150, cvRound(cy) - 350, 400, 300)))[0];
        FishTracker tracker;
        tracker.setBackground(bg, params);
        const double fps = 75.8;
        double maxEyeErr = 0.0;
        int nWrong = 0, nFound = 0;
        for (int f = 0; f < 150; f++) {
            cv::Mat frame = bg.clone();
            double theta = 0.4 + 2.0 * PI * f / 150.0; // turns once
            cv::Point2d axis(std::cos(theta), std::sin(theta)), across(-axis.y, axis.x);
            cv::Point2d centre(cx + 0.3 * f, cy - 200.0);
            auto at = [&](double along, double side) { cv::Point2d p = centre + along * axis + side * across; return cv::Point(cvRound(p.x), cvRound(p.y)); };
            cv::line(frame, at(-15, 0), at(-75, 0), cv::Scalar(std::max(0.0, bgValue - 25.0)), 6); // faint tail
            cv::ellipse(frame, at(0, 0), cv::Size(16, 6), theta * 180.0 / PI, 0, 360, cv::Scalar(std::max(0.0, bgValue - 80.0)), -1); // body
            cv::circle(frame, at(28, 7), 5, cv::Scalar(0), -1); // eyes
            cv::circle(frame, at(28, -7), 5, cv::Scalar(0), -1);
            FishEllipse ell = trackDump(tracker, frame, f / fps);
            if (!ell.found) continue;
            nFound++;
            if (angleDiff(ell.theta, theta) > PI / 2.0) nWrong++;
            cv::Point2d eyes = centre + 28.0 * axis; // the midpoint of the eyes
            if (f >= 25) maxEyeErr = std::max(maxEyeErr, std::hypot(ell.x - eyes.x, ell.y - eyes.y));
        }
        bool ok = nFound >= 145 && nWrong == 0 && maxEyeErr < 3.0;
        printf("larva turning in place, head from the eyes: %s (found %d of 150, head wrong in %d, position at most %.1f px from between the eyes)\n", ok ? "ok" : "FAILED", nFound, nWrong, maxEyeErr);
        if (!ok) failures++;
    }

    // A fish in a dark part of the tank differs from the background by a few gray
    // levels only, and may be darker or brighter than it
    {
        cv::Mat darkBg(1000, 1000, CV_8UC1, cv::Scalar(60));
        FishTrackParams params;
        FishTracker tracker;
        tracker.setBackground(darkBg, params);
        for (int value : { 46, 74 }) {
            cv::Mat frame = darkBg.clone();
            drawFish(frame, 500, 500, 1.0, halfLength, cv::Scalar(value));
            tracker.reset();
            FishEllipse ell = trackDump(tracker, frame, 0.0);
            bool ok = ell.found && std::hypot(ell.centerX - 500, ell.centerY - 500) < 30.0; // the centre of the fish is not where it was drawn from
            printf("fish of brightness %d on a background of 60: %s\n", value, ok ? "ok" : "FAILED");
            if (!ok) failures++;
        }
    }

    // A fish which was in the tank while the background was computed is part of the
    // background image. When it has left, its old place differs from the background
    // for good: this ghost has to fade as the background follows the scene.
    {
        cv::Mat bgWithFish = bg.clone();
        drawFish(bgWithFish, cx + 300, cy - 200, 0.4, halfLength, cv::Scalar(0));
        FishTrackParams params;
        params.bgFadeTime = 1.0;
        // the wave tolerance makes the ghost thinner than a fish: it is the fading
        // which is tested here, not whether the ghost is learned as a fish
        params.bootstrapMinArea = 0.0;
        FishTracker tracker;
        tracker.setBackground(bgWithFish, params);
        const double fps = 75.8;
        bool foundAtStart = false, foundAtEnd = true;
        double lastFound = -1.0;
        for (int f = 0; f < (int)(8.0 * fps); f++) {
            FishEllipse ell = trackDump(tracker, bg, f / fps); // the scene without the fish
            if (f == 5) foundAtStart = ell.found;
            if (ell.found) lastFound = f / fps;
            foundAtEnd = ell.found;
        }
        bool ok = foundAtStart && !foundAtEnd;
        printf("ghost in the background fades (fade time 1 s): %s (last seen after %.1f s)\n", ok ? "ok" : "FAILED", lastFound);
        if (!ok) failures++;
    }

    // A larva in a glass tank, as on the rig: it swims in bouts, rests for longer than
    // mustMoveWithin (its eyes show it is still the fish), swims along a wall where
    // the glass mirrors it, is hidden for a second and shows again elsewhere. Dirt
    // drifts through the tank and a spot (a stimulus) appears in place. The tracker
    // has to stay on the larva: this covers the rules that reject what is not the fish.
    {
        const double half = std::min(1000.0, std::min(cx, cy) - 150.0);
        if (half >= 400.0) {
            FishTrackParams params;
            params.minArea = 60;
            params.downsampleFactor = 4;
            params.mergeCells = 6;
            params.tankLeft = cx - half;
            params.tankTop = cy - half;
            params.tankWidth = 2.0 * half;
            params.tankHeight = 2.0 * half;
            params.roiType = FISH_ROI_RECTANGLE;
            params.roiLeft = cx - half - 100.0;
            params.roiTop = cy - half - 100.0;
            params.roiWidth = 2.0 * half + 200.0;
            params.roiHeight = 2.0 * half + 200.0;
            FishTracker tracker;
            tracker.setBackground(bg, params);
            const double fps = 93.0;
            const double wall = cx + half; // the right wall
            cv::RNG rng(7);
            cv::Point2d centre(wall - 330.0, cy);
            double theta = 0.0;
            double boutUntil = -1.0, nextBout = 0.2;
            const int nFrames = (int)(15.5 * fps);
            int nVisible = 0, nFound = 0, nWrongPlace = 0, nWrongHead = 0, nFoundHidden = 0;
            double totalMs = 0.0;
            for (int f = 0; f < nFrames; f++) {
                const double t = f / fps;
                // where the larva heads in each part of the run
                const bool resting = t >= 6.0 && t < 12.0;
                const bool hidden = t >= 13.0 && t < 14.0;
                if (f == (int)(14.0 * fps)) {
                    centre += cv::Point2d(-250.0, 180.0); // shows again elsewhere
                    nextBout = t + 0.3;
                }
                if (!resting && !hidden && t >= nextBout && t > boutUntil) {
                    double target = t < 3.0 ? 0.0 : t < 5.0 ? PI / 2.0 : t < 6.0 ? PI : rng.uniform(-PI, PI);
                    theta = target + rng.uniform(-0.3, 0.3);
                    boutUntil = t + 0.15;
                    nextBout = t + 0.6;
                }
                if (t <= boutUntil) {
                    centre += (400.0 / fps) * cv::Point2d(std::cos(theta), std::sin(theta));
                    // it does not swim through the glass
                    centre.x = std::min(centre.x, wall - 35.0);
                    centre.y = std::max(cy - half + 90.0, std::min(cy + half - 90.0, centre.y));
                    centre.x = std::max(centre.x, cx - half + 90.0);
                }
                cv::Mat frame = bg.clone();
                // dirt drifting with the water, about 3 px/s
                cv::Point2d dirt(cx - 0.5 * half + 3.0 * t, cy + 0.4 * half + 1.0 * t);
                cv::ellipse(frame, cv::Point(cvRound(dirt.x), cvRound(dirt.y)), cv::Size(14, 7), 30.0, 0, 360,
                        cv::Scalar(std::max(0.0, bg.at<uchar>(cvRound(dirt.y), cvRound(dirt.x)) - 45.0)), -1);
                // a spot which appears in place
                if (t >= 6.5) {
                    cv::Point spot(cvRound(cx + 0.2 * half), cvRound(cy - 0.5 * half));
                    cv::circle(frame, spot, 12, cv::Scalar(std::max(0.0, bg.at<uchar>(spot.y, spot.x) - 70.0)), -1);
                }
                if (!hidden) {
                    drawLarva(frame, bg, centre, theta, 1.0);
                    if (wall - centre.x < 120.0) {
                        // its image in the glass, beyond the wall
                        drawLarva(frame, bg, cv::Point2d(2.0 * wall - centre.x, centre.y), PI - theta, 0.6);
                    }
                }
                Clock::time_point start = Clock::now();
                FishEllipse ell = trackDump(tracker, frame, t);
                totalMs += msSince(start);
                cv::Point2d eyes = centre + 28.0 * cv::Point2d(std::cos(theta), std::sin(theta));
                if (hidden) {
                    if (ell.found) nFoundHidden++;
                    continue;
                }
                nVisible++;
                if (!ell.found) continue;
                nFound++;
                if (std::hypot(ell.x - eyes.x, ell.y - eyes.y) > 15.0) nWrongPlace++;
                else if (angleDiff(ell.theta, theta) > PI / 2.0) nWrongHead++;
            }
            printf("larva in a tank (bouts, rests, mirror image, dirt, a spot, hidden for 1 s):\n");
            printf("  found in %d of %d frames it is visible in, elsewhere in %d, head wrong in %d, found while hidden in %d; %.2f ms per frame\n",
                    nFound, nVisible, nWrongPlace, nWrongHead, nFoundHidden, totalMs / nFrames);
        }
    }

    // rectangle ROI
    {
        FishTrackParams params;
        params.roiType = FISH_ROI_RECTANGLE;
        params.roiLeft = cx - 400;
        params.roiTop = cy - 400;
        params.roiWidth = 800;
        params.roiHeight = 800;
        FishTracker tracker;
        tracker.setBackground(bg, params);
        FishEllipse inside = trackDump(tracker, frames[0], 0.0);  // fish at the centre
        tracker.reset();
        FishEllipse outside = trackDump(tracker, frames[4], 0.0); // fish 700 px off the centre
        bool ok = inside.found && !outside.found;
        printf("rectangle ROI: fish inside is found, fish outside is ignored: %s\n", ok ? "ok" : "FAILED");
        if (!ok) failures++;
    }

    // A fish which is not found for a few frames is carried along its path
    // (predictFor): it swims straight at 300 pixels per second, is hidden for 5
    // frames, shows again, and is then hidden for good.
    {
        FishTrackParams params;
        FishTracker tracker;
        tracker.setBackground(bg, params);
        const double fps = 75.8;
        const double pixelsPerFrame = 4.0;
        int nPredicted = 0, nFoundHidden = 0, nPredictedLate = 0;
        double maxErr = 0.0;
        double offsetX = 0.0, offsetY = 0.0; // of the point reported from where the fish is drawn, while it is found
        bool foundAgain = false;
        for (int f = 0; f < 80; f++) {
            double x = cx - 300.0 + f * pixelsPerFrame;
            double y = cy + 200.0;
            bool hidden = (f >= 50 && f < 55) || f >= 62;
            cv::Mat frame = bg.clone();
            if (!hidden) drawFish(frame, x, y, 0.0, halfLength, cv::Scalar(0));
            FishEllipse ell = trackDump(tracker, frame, f / fps);
            // (it is taken up again a frame after it shows: path tracking takes a single
            // frame for a chance find)
            if (f == 57) foundAgain = ell.found;
            if (!hidden) {
                if (ell.found) {
                    offsetX = ell.x - x;
                    offsetY = ell.y - y;
                }
                continue;
            }
            if (ell.found) nFoundHidden++;
            bool within = (f >= 50 && f < 55) || (f - 61) / fps <= params.predictFor;
            if (ell.predicted && within) {
                nPredicted++;
                // where it would be: as far from where it would be drawn as in the last
                // frame it was found in
                if (f < 55) maxErr = std::max(maxErr, std::hypot(ell.x - x - offsetX, ell.y - y - offsetY));
            }
            if (ell.predicted && !within) nPredictedLate++;
        }
        bool ok = nPredicted >= 5 + 6 && nFoundHidden == 0 && nPredictedLate == 0 && foundAgain && maxErr < 2.0;
        printf("fish hidden for 5 frames is carried along its path, and no longer than predictFor: %s (predicted in %d frames, at most %.1f px off, %d too late, found while hidden %d)\n",
                ok ? "ok" : "FAILED", nPredicted, maxErr, nPredictedLate, nFoundHidden);
        if (!ok) failures++;
    }

    // The model of the fish is written to a file and read by another tracker, which
    // then knows the fish and its head end from its first frame. A file for another
    // number of fish is not read.
    {
        FishTrackParams params;
        FishTracker tracker;
        tracker.setBackground(bg, params);
        const double fps = 75.8;
        const double radius = 300.0;
        auto frameAt = [&](int f, double& theta) {
            double angle = f * 4.0 / radius;
            theta = angle + PI / 2.0;
            cv::Mat frame = bg.clone();
            drawFish(frame, cx + radius * std::cos(angle), cy + radius * std::sin(angle), theta, halfLength, cv::Scalar(0));
            return frame;
        };
        double theta = 0.0;
        for (int f = 0; f < 60; f++) {
            cv::Mat frame = frameAt(f, theta);
            trackDump(tracker, frame, f / fps);
        }
        const std::string path = "test_fish_tracker_models.json";
        bool saved = tracker.saveModels(path);
        FishTracker second;
        second.setBackground(bg, params);
        bool loaded = second.loadModels(path);
        bool sameFrames = second.getFishModelFrames(0) == tracker.getFishModelFrames(0);
        cv::Mat frame = frameAt(60, theta);
        FishEllipse ell = trackDump(second, frame, 60 / fps);
        bool known = ell.found && ell.likelihoodMask > 0.5 && angleDiff(ell.theta, theta) < 0.1;
        FishTrackParams two = params;
        two.numFish = 2;
        FishTracker third;
        third.setBackground(bg, two);
        bool notForTwo = !third.loadModels(path);
        FishTracker fourth;
        fourth.setBackground(bg, params);
        bool noFile = !fourth.loadModels("no_such_file.json") && !fourth.saveModels(path + ".none.json");
        remove(path.c_str());
        bool ok = saved && loaded && sameFrames && known && notForTwo && noFile;
        printf("model of the fish written to a file and read: %s (written %d, read %d, %d frames, found with it at once %d (mask likelihood %.2f), not read for 2 fish %d, no file %d)\n",
                ok ? "ok" : "FAILED", saved, loaded, second.getFishModelFrames(0), known, ell.likelihoodMask, notForTwo, noFile);
        if (!ok) failures++;
    }

    // ROI between four corners (a tank which is not straight in the image), and its
    // border moved inwards (roiInset)
    {
        const double s = 0.8 * std::min(cx, cy);
        FishTrackParams params;
        params.roiType = FISH_ROI_CORNERS;
        // given out of order; the top side falls by 0.2 px per px to the right
        params.roiCorners = { cv::Point2d(cx + s, cy + s), cv::Point2d(cx - s, cy - s),
                cv::Point2d(cx + s, cy - 0.6 * s), cv::Point2d(cx - s, cy + 0.6 * s) };
        const double x = cx + 0.6 * s, topSide = cy - 0.68 * s; // the top side at x
        cv::Mat frameAbove = bg.clone(), frameBelow = bg.clone();
        drawFish(frameAbove, x, topSide - 80.0, 0.0, halfLength, cv::Scalar(0)); // in the box around the corners, not between them
        drawFish(frameBelow, x, topSide + 100.0, 0.0, halfLength, cv::Scalar(0));
        FishTracker tracker;
        tracker.setBackground(bg, params);
        FishEllipse above = trackDump(tracker, frameAbove, 0.0);
        tracker.reset();
        FishEllipse below = trackDump(tracker, frameBelow, 0.0);
        params.roiInset = 150.0;
        FishTracker inner;
        inner.setBackground(bg, params);
        FishEllipse belowInset = trackDump(inner, frameBelow, 0.0);
        // the corners in order, each moved to where its two sides meet after both moved inwards
        params.roiInset = 10.0;
        std::vector<cv::Point2d> ordered = fishRoiPolygon(params, false), moved = fishRoiPolygon(params, true);
        bool geometry = ordered.size() == 4 && moved.size() == 4;
        double worst = 0.0;
        for (size_t i = 0; geometry && i < 4; i++) {
            // distance of the moved corner from the two sides which meet at the corner
            for (size_t k : { (i + 3) % 4, i }) {
                cv::Point2d a = ordered[k], b = ordered[(k + 1) % 4];
                double distance = std::abs((b.x - a.x) * (moved[i].y - a.y) - (b.y - a.y) * (moved[i].x - a.x)) / std::hypot(b.x - a.x, b.y - a.y);
                worst = std::max(worst, std::abs(distance - 10.0));
            }
        }
        geometry = geometry && worst < 1e-6;
        params.roiCorners.resize(2);
        bool tooFew = fishRoiPolygon(params, true).empty();
        bool ok = !above.found && below.found && !belowInset.found && geometry && tooFew;
        printf("ROI between four corners: fish between them is found %d, fish beside a slanted side is ignored %d, "
                "with the border moved in by 150 px the first is ignored %d, moved corners 10 px from their sides %d (off by %.1e), "
                "no area with 2 corners %d: %s\n", below.found, !above.found, !belowInset.found, geometry, worst, tooFew, ok ? "ok" : "FAILED");
        if (!ok) failures++;
    }

    printf("\n%s\n", failures == 0 ? "all checks passed" : "CHECKS FAILED");
    return failures == 0 ? 0 : 1;
}
