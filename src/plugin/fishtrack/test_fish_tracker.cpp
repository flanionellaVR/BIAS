// Test and timing of FishTracker without BIAS and without a camera.
//
//   test_fish_tracker [background image] [OpenCV threads]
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
            cv::Point p(rng.uniform(bg.cols / 8, bg.cols * 7 / 8), rng.uniform(bg.rows / 8, bg.rows * 7 / 8));
            cv::circle(frame, p, rng.uniform(1, 3), cv::Scalar(0), -1);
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
        tracker.track(frames[0], 0.0); // warm up (OpenCL compiles its kernels here)

        double totalMs = 0.0, maxMs = 0.0, maxErr = 0.0, maxDTheta = 0.0;
        int nTimed = 0;
        bool allFound = true;
        const int repeats = 10;
        for (int r = 0; r < repeats; r++) {
            for (size_t i = 0; i < frames.size(); i++) {
                tracker.reset(); // each frame on its own: the head has to come from the shape
                Clock::time_point start = Clock::now();
                FishEllipse ell = tracker.track(frames[i], 0.0);
                double ms = msSince(start);
                totalMs += ms;
                maxMs = std::max(maxMs, ms);
                nTimed++;
                if (!ell.found) {
                    allFound = false;
                    continue;
                }
                maxErr = std::max(maxErr, std::hypot(ell.x - truth[i].x, ell.y - truth[i].y));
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
        FishEllipse ell = tracker.track(frames[4], 0.0);
        printf("\nfish outside of the ROI is ignored: %s\n", ell.found ? "FAILED" : "ok");
        if (ell.found) failures++;
        ell = tracker.track(bg, 0.0);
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
            FishEllipse ell = tracker.track(frame, f / fps);
            double ms = msSince(start);
            totalMs += ms;
            if (f > 0 && ms > maxMs) { maxMs = ms; maxMsFrame = f; }
            double err = ell.found ? std::hypot(ell.x - m.m10 / m.m00, ell.y - m.m01 / m.m00) : 1e9;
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
        FishEllipse ell = tracker.track(frame, nFrames / fps);
        bool jumpOk = !ell.found;
        printf("fish which jumps 1500 px in one frame, path tracking: %s: %s\n",
                ell.found ? "found" : "not found", jumpOk ? "ok" : "FAILED");
        if (!jumpOk) failures++;
        params.pathTracking = false;
        FishTracker plain;
        plain.setBackground(bg, params);
        for (int f = 0; f < 10; f++) {
            cv::Mat near = bg.clone();
            drawFish(near, cx + radius, cy + 4.0 * f, PI / 2.0, halfLength, cv::Scalar(0));
            plain.track(near, f / fps);
        }
        ell = plain.track(frame, 10 / fps);
        jumpOk = ell.found && ell.likelihoodFish < 0.01;
        printf("fish which jumps 1500 px in one frame, no path tracking: fish likelihood %.4f: %s\n",
                ell.likelihoodFish, jumpOk ? "ok" : "FAILED");
        if (!jumpOk) failures++;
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
            FishEllipse ell = tracker.track(frame, 0.0);
            bool ok = ell.found && std::hypot(ell.x - 500, ell.y - 500) < 30.0; // the centre of the fish is not where it was drawn from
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
        FishTracker tracker;
        tracker.setBackground(bgWithFish, params);
        const double fps = 75.8;
        bool foundAtStart = false, foundAtEnd = true;
        double lastFound = -1.0;
        for (int f = 0; f < (int)(8.0 * fps); f++) {
            FishEllipse ell = tracker.track(bg, f / fps); // the scene without the fish
            if (f == 5) foundAtStart = ell.found;
            if (ell.found) lastFound = f / fps;
            foundAtEnd = ell.found;
        }
        bool ok = foundAtStart && !foundAtEnd;
        printf("ghost in the background fades (fade time 1 s): %s (last seen after %.1f s)\n", ok ? "ok" : "FAILED", lastFound);
        if (!ok) failures++;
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
        FishEllipse inside = tracker.track(frames[0], 0.0);  // fish at the centre
        tracker.reset();
        FishEllipse outside = tracker.track(frames[4], 0.0); // fish 700 px off the centre
        bool ok = inside.found && !outside.found;
        printf("rectangle ROI: fish inside is found, fish outside is ignored: %s\n", ok ? "ok" : "FAILED");
        if (!ok) failures++;
    }

    printf("\n%s\n", failures == 0 ? "all checks passed" : "CHECKS FAILED");
    return failures == 0 ? 0 : 1;
}
