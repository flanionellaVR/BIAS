// Test of the simulated fish without BIAS and without a camera.
//
//   test_fish_simulator <sprite library> <background image> [seconds=40]
//
// The simulated fish is pasted into a crop of the background image at 93 frames/s, in both
// modes, and FishTracker has to follow it: the program prints how often the tracker finds
// the fish and how far its position is from the simulated one, and returns 1 if a check fails.

#include "fish_simulator.hpp"
#include "fish_tracker.hpp"
#include <opencv2/opencv.hpp>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

using namespace bias;

static int failures = 0;
static void check(bool ok, const char* what)
{
    printf("  %s: %s\n", ok ? "ok" : "FAILED", what);
    if (!ok) failures++;
}

int main(int argc, char** argv)
{
    if (argc < 3) {
        printf("usage: test_fish_simulator <sprite library> <background image> [seconds]\n");
        return 1;
    }
    double seconds = argc > 3 ? atof(argv[3]) : 40.0;
    FishSimulator sim;
    std::string error;
    check(sim.loadLibrary(argv[1], error), "sprite library loads");
    if (!error.empty()) printf("  %s\n", error.c_str());
    check(!sim.loadLibrary("no_such_file.bin", error), "a missing library is refused");
    check(sim.loadLibrary(argv[1], error) && sim.spriteCount() > 100 && sim.boutCount() > 1000, "library holds sprites and bouts");
    cv::Mat full = cv::imread(argv[2], cv::IMREAD_GRAYSCALE);
    if (full.empty()) { printf("cannot read %s\n", argv[2]); return 1; }
    // a 1600 x 1600 part: the middle of the tank
    cv::Rect part((full.cols - 1600) / 2, (full.rows - 1600) / 2, 1600, 1600);
    cv::Mat bg = full(part).clone();
    const double fps = 93.0;

    for (int mode = FISH_SIM_MOUSE; mode <= FISH_SIM_SIMULATE; mode++) {
        printf("%s\n", mode == FISH_SIM_MOUSE ? "mouse follow (the mouse goes round a circle with the button held)" : "simulate");
        FishTracker tracker;
        FishTrackParams params;
        params.roiType = FISH_ROI_NONE;
        tracker.setBackground(bg, params);
        check(tracker.isReady(), "tracker is ready");
        sim.setMmPerPixel(0.1356);
        sim.setArena(cv::Rect2d(100, 100, 1400, 1400)); // the tank, in the pixels of the crop
        sim.setSeed(7);
        sim.start((FishSimMode)mode, 0.0);
        int n = (int)(seconds * fps), found = 0, near = 0, moving = 0, movingFound = 0;
        double errSum = 0, errMax = 0, distTravelled = 0;
        cv::Point2d prev;
        bool havePrev = false;
        int turnsLeft = 0, turnsRight = 0;
        double prevHeading = 0;
        for (int i = 0; i < n; i++) {
            double t = i / fps;
            // the mouse: a circle of 500 px radius round the centre, 4 s a round, the button held in turns
            double ang = 2 * 3.14159265358979 * t / 20.0;
            sim.setMouse(cv::Point2d(800 + 500 * std::cos(ang), 800 + 500 * std::sin(ang)), true, std::fmod(t, 10.0) < 8.0);
            sim.advance(t);
            cv::Mat frame = bg.clone();
            sim.render(frame, cv::Point(0, 0));
            FishEllipse e = tracker.track(frame, t);
            FishSimTruth truth = sim.truth();
            if (havePrev) distTravelled += std::hypot(truth.x - prev.x, truth.y - prev.y);
            prev = cv::Point2d(truth.x, truth.y);
            havePrev = true;
            bool isMoving = truth.speedMmS > 20.0;
            if (isMoving) moving++;
            if (e.found && i > 3 * fps) { // the tracker learns the fish in the first seconds
                found++;
                double err = std::hypot(e.centerX - truth.x, e.centerY - truth.y);
                errSum += err;
                errMax = std::max(errMax, err);
                if (err < 20.0) near++;
                if (isMoving) movingFound++;
            }
            (void)turnsLeft; (void)turnsRight; (void)prevHeading;
        }
        int counted = n - (int)(3 * fps);
        printf("  frames %d, found %d (%.1f %%), within 20 px of the truth %d, mean error %.1f px, max %.1f px\n", counted, found,
               100.0 * found / counted, near, found ? errSum / found : 0.0, errMax);
        printf("  distance swum %.0f mm, frames above 20 mm/s: %d\n", distTravelled * 0.1356, moving);
        check(found > 0.9 * counted, "the tracker finds the simulated fish in more than 90 % of the frames");
        check(near > 0.9 * found, "and its position is within 20 px of the truth");
        check(distTravelled * 0.1356 > 100.0, "the fish moves");
    }
    // inside the arena
    sim.start(FISH_SIM_SIMULATE, 0.0);
    sim.setSeed(3);
    bool inside = true;
    for (int i = 0; i < 20 * 93 * 5; i++) {
        sim.advance(i / 93.0);
        FishSimTruth t = sim.truth();
        if (t.x < 100 || t.x > 1500 || t.y < 100 || t.y > 1500) inside = false;
    }
    check(inside, "the simulated fish stays inside the tank over 5 minutes");
    printf(failures ? "FAILED\n" : "all ok\n");
    return failures ? 1 : 0;
}
