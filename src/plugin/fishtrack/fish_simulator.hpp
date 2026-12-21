#ifndef FISH_SIMULATOR_HPP
#define FISH_SIMULATOR_HPP

// A simulated fish for the FishTrack plugin: it is pasted into camera frames as the fish
// of a recording, so tracking and everything after it can be tested without a fish.
//
//   FISH_SIM_MOUSE     follows the mouse in the preview (only while the left button is held)
//   FISH_SIM_SIMULATE  swims by itself: bouts drawn from the bouts of the recordings
//
// The images come from a sprite library written by tools/fish_sprites (the fish cut out of
// recorded frames as contrast against the background); the movement of the model from the
// bouts stored in the same file. Not thread safe: the plugin calls it under its lock.

#include <opencv2/core/core.hpp>
#include <random>
#include <string>
#include <vector>

namespace bias
{
    enum FishSimMode { FISH_SIM_OFF = 0, FISH_SIM_MOUSE = 1, FISH_SIM_SIMULATE = 2 };

    // Where the simulated fish is, in the pixels of the background image
    struct FishSimTruth
    {
        bool valid = false;
        double x = 0.0, y = 0.0;   // centre of the ellipse of the fish
        double theta = 0.0;        // heading, radians in image coordinates (as FishEllipse::theta)
        double speedMmS = 0.0;
        bool inBout = false;
    };

    class FishSimulator
    {
        public:

            FishSimulator();

            // false with a message if the file is missing or not a sprite library
            bool loadLibrary(const std::string& path, std::string& error);
            bool hasLibrary() const { return !sprites_.empty(); }
            size_t spriteCount() const { return sprites_.size(); }
            size_t boutCount() const { return bouts_.size(); }

            void setMmPerPixel(double mmPerPixel) { mmPerPx_ = mmPerPixel > 0.0 ? mmPerPixel : 0.1356; }
            // the tank (walls), in pixels of the background image
            void setArena(const cv::Rect2d& arena) { arena_ = arena; }
            void setSeed(unsigned seed);

            // Starts a mode (also FISH_SIM_OFF) at time t (s); the fish starts at pos, or at the
            // centre of the arena if pos is NaN
            void start(FishSimMode mode, double t, cv::Point2d pos = cv::Point2d(NAN, NAN));
            FishSimMode mode() const { return mode_; }

            // mouse position (pixels of the background image), whether it is over the preview,
            // whether the button is held
            void setMouse(cv::Point2d pos, bool inside, bool down);
            // moves the fish on to time t (s)
            void advance(double t);
            // pastes the fish into frame; offset: where the frame is in the background image
            // returns the part of the frame that was changed (empty: none)
            cv::Rect render(cv::Mat& frame, cv::Point offset);

            FishSimTruth truth() const;

        private:

            struct Sprite { float speed, tail, length; cv::Mat contrast; }; // contrast: CV_32F, (frame - background) / background
            struct Bout { float duration, distance, peak, turn, ibi; };

            void startBout();
            void advanceSimulate(double dt);
            void advanceMouse(double dt);
            const Sprite& pickSprite(double speed, double tailTarget, bool& mirror);
            double randomUniform(double a, double b) { return std::uniform_real_distribution<double>(a, b)(rng_); }
            void moveBy(double distanceMm, double dt);
            void keepInArena();

            std::vector<Sprite> sprites_;
            std::vector<Bout> bouts_;
            int canvasW_ = 0, canvasH_ = 0, u0_ = 0, v0_ = 0;
            double libMmPerPx_ = 0.1356;
            double mmPerPx_ = 0.1356;
            cv::Rect2d arena_;
            std::mt19937 rng_;

            FishSimMode mode_ = FISH_SIM_OFF;
            double time_ = 0.0;
            cv::Point2d pos_;          // pixels of the background image
            double heading_ = 0.0;     // radians, y up, counter-clockwise (as the heading in the track analysis)
            double speed_ = 0.0;       // mm/s
            // tail animation
            double tailPhase_ = 0.0, tailHz_ = 11.0, tailAmp_ = 12.0, tailOffset_ = 0.0;
            int heldSprite_ = -1;      // sprite kept while the fish rests
            bool heldMirror_ = false;
            // mouse
            cv::Point2d mousePos_;
            bool mouseActive_ = false;
            // bouts
            bool inBout_ = false;
            double boutStart_ = 0.0, boutDuration_ = 0.0, boutDistance_ = 0.0, boutTurn_ = 0.0; // s, mm, radians
            double turnDone_ = 0.0, distDone_ = 0.0;
            double nextBout_ = 0.0;
            double lastBoutDuration_ = 0.3;
    };
}

#endif
