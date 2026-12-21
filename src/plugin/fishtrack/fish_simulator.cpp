#include "fish_simulator.hpp"
#include <opencv2/imgproc/imgproc.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>

namespace bias
{
    namespace
    {
        const double PI = 3.14159265358979323846;
        const double WALL_MARGIN_MM = 12.0;
        // mouse follow
        const double MOUSE_MAX_SPEED_MM_S = 100.0;
        const double MOUSE_ACCEL_MM_S2 = 800.0;
        const double MOUSE_TURN_RATE = 900.0 * PI / 180.0; // radians per second
        const double MOUSE_STOP_MM = 1.5;

        double wrapPi(double a)
        {
            while (a > PI) a -= 2.0 * PI;
            while (a < -PI) a += 2.0 * PI;
            return a;
        }

        // distance covered by a bout of the shape p(tau) = (tau/tp) exp(1 - tau/tp) after
        // tau seconds, as the share of the distance after duration seconds: a quick start
        // and a glide, as in the recorded bouts (peak speed about 0.15 of the duration in)
        double boutShare(double tau, double duration, double tp)
        {
            auto g = [tp](double x) { return 1.0 - (1.0 + x / tp) * std::exp(-x / tp); };
            tau = std::max(0.0, std::min(tau, duration));
            return g(tau) / g(duration);
        }

        template <typename T> bool readValue(std::ifstream& in, T& value)
        {
            in.read(reinterpret_cast<char*>(&value), sizeof(T));
            return (bool)in;
        }
    }

    FishSimulator::FishSimulator()
    {
        rng_.seed(std::random_device()());
    }

    void FishSimulator::setSeed(unsigned seed)
    {
        rng_.seed(seed != 0 ? seed : std::random_device()());
    }

    bool FishSimulator::loadLibrary(const std::string& path, std::string& error)
    {
        std::ifstream in(path, std::ios::binary);
        if (!in) {
            error = "cannot open " + path;
            return false;
        }
        char magic[8];
        in.read(magic, 8);
        if (!in || std::memcmp(magic, "FISHSPR1", 8) != 0) {
            error = path + " is not a fish sprite library (tools/fish_sprites)";
            return false;
        }
        uint32_t n = 0;
        uint16_t dims[4];
        float mm = 0.0f;
        if (!readValue(in, n) || !in.read(reinterpret_cast<char*>(dims), 8) || !readValue(in, mm) || n == 0 || n > 100000 || dims[0] == 0 || dims[1] == 0) {
            error = path + ": the header is damaged";
            return false;
        }
        std::vector<Sprite> sprites;
        sprites.reserve(n);
        std::vector<int8_t> raw((size_t)dims[0] * dims[1]);
        for (uint32_t i = 0; i < n; i++) {
            Sprite sp;
            if (!readValue(in, sp.speed) || !readValue(in, sp.tail) || !readValue(in, sp.length)
                    || !in.read(reinterpret_cast<char*>(raw.data()), (std::streamsize)raw.size())) {
                error = path + ": the file ends inside sprite " + std::to_string(i);
                return false;
            }
            sp.contrast = cv::Mat(dims[1], dims[0], CV_32F);
            for (int v = 0; v < dims[1]; v++) for (int u = 0; u < dims[0]; u++)
                sp.contrast.at<float>(v, u) = raw[(size_t)v * dims[0] + u] / 127.0f;
            sprites.push_back(std::move(sp));
        }
        std::vector<Bout> bouts;
        uint32_t nb = 0;
        if (readValue(in, nb) && nb < 10000000) {
            bouts.resize(nb);
            if (nb > 0 && !in.read(reinterpret_cast<char*>(bouts.data()), (std::streamsize)(nb * sizeof(Bout)))) {
                error = path + ": the file ends inside the bouts";
                return false;
            }
        }
        if (bouts.size() < 20) {
            error = path + " holds too few bouts to simulate swimming";
            return false;
        }
        sprites_ = std::move(sprites);
        bouts_ = std::move(bouts);
        canvasW_ = dims[0]; canvasH_ = dims[1]; u0_ = dims[2]; v0_ = dims[3];
        libMmPerPx_ = mm > 0.0f ? mm : 0.1356;
        heldSprite_ = -1;
        return true;
    }

    void FishSimulator::start(FishSimMode mode, double t, cv::Point2d pos)
    {
        mode_ = mode;
        time_ = t;
        speed_ = 0.0;
        inBout_ = false;
        heldSprite_ = -1;
        tailPhase_ = 0.0;
        tailOffset_ = 0.0;
        mouseActive_ = false;
        if (std::isfinite(pos.x) && std::isfinite(pos.y)) {
            pos_ = pos;
        }
        else {
            pos_ = cv::Point2d(arena_.x + arena_.width / 2.0, arena_.y + arena_.height / 2.0);
        }
        heading_ = randomUniform(-PI, PI);
        nextBout_ = t + randomUniform(0.2, 1.0);
        lastBoutDuration_ = 0.3;
    }

    void FishSimulator::setMouse(cv::Point2d pos, bool inside, bool down)
    {
        mousePos_ = pos;
        mouseActive_ = inside && down;
    }

    FishSimTruth FishSimulator::truth() const
    {
        FishSimTruth truth;
        truth.valid = mode_ != FISH_SIM_OFF && hasLibrary();
        truth.x = pos_.x;
        truth.y = pos_.y;
        truth.theta = -heading_;
        truth.speedMmS = speed_;
        truth.inBout = inBout_;
        return truth;
    }

    void FishSimulator::advance(double t)
    {
        if (mode_ == FISH_SIM_OFF || !hasLibrary()) {
            time_ = t;
            return;
        }
        double dt = std::max(0.0, std::min(t - time_, 0.1)); // a gap of more than 0.1 s is not simulated
        time_ = t;
        if (mode_ == FISH_SIM_MOUSE) advanceMouse(dt);
        else advanceSimulate(dt);
        keepInArena();
        // the tail beats while the fish swims
        if (speed_ > 5.0) tailPhase_ += 2.0 * PI * tailHz_ * dt;
    }

    void FishSimulator::keepInArena()
    {
        if (arena_.width <= 0.0 || arena_.height <= 0.0) {
            return;
        }
        double m = 2.0 / mmPerPx_;
        pos_.x = std::max(arena_.x + m, std::min(arena_.x + arena_.width - m, pos_.x));
        pos_.y = std::max(arena_.y + m, std::min(arena_.y + arena_.height - m, pos_.y));
    }

    void FishSimulator::moveBy(double distanceMm, double dt)
    {
        double px = distanceMm / mmPerPx_;
        pos_.x += px * std::cos(heading_);
        pos_.y -= px * std::sin(heading_); // image y points down
        speed_ = dt > 0.0 ? distanceMm / dt : 0.0;
    }

    void FishSimulator::startBout()
    {
        const Bout& b = bouts_[std::uniform_int_distribution<size_t>(0, bouts_.size() - 1)(rng_)];
        boutDuration_ = std::max(0.12, std::min(1.5, (double)b.duration / 1000.0));
        boutDistance_ = std::max(0.5, std::min(80.0, (double)b.distance));
        boutTurn_ = (double)b.turn * PI / 180.0;
        // from a wall: turn towards the middle of the tank instead
        if (arena_.width > 0.0 && arena_.height > 0.0) {
            double reach = boutDistance_ / mmPerPx_;
            double margin = WALL_MARGIN_MM / mmPerPx_;
            cv::Point2d end(pos_.x + reach * std::cos(heading_ + boutTurn_), pos_.y - reach * std::sin(heading_ + boutTurn_));
            if (end.x < arena_.x + margin || end.x > arena_.x + arena_.width - margin
                    || end.y < arena_.y + margin || end.y > arena_.y + arena_.height - margin) {
                cv::Point2d centre(arena_.x + arena_.width / 2.0, arena_.y + arena_.height / 2.0);
                double toCentre = std::atan2(-(centre.y - pos_.y), centre.x - pos_.x);
                boutTurn_ = wrapPi(toCentre - heading_ + std::normal_distribution<double>(0.0, 0.25)(rng_));
                boutTurn_ = std::max(-0.85 * PI, std::min(0.85 * PI, boutTurn_));
            }
        }
        inBout_ = true;
        boutStart_ = time_;
        turnDone_ = 0.0;
        distDone_ = 0.0;
        tailHz_ = randomUniform(9.0, 14.0);
        tailAmp_ = randomUniform(8.0, 16.0);
        // a tail that bends to the side of the turn (left = positive, as the heading); about 2.3 degrees of turn per degree
        tailOffset_ = std::max(-18.0, std::min(18.0, boutTurn_ * 180.0 / PI / 2.3));
        heldSprite_ = -1;
        lastBoutDuration_ = boutDuration_;
    }

    void FishSimulator::advanceSimulate(double dt)
    {
        if (!inBout_) {
            speed_ = 0.0;
            if (time_ >= nextBout_) {
                startBout();
            }
            else {
                return;
            }
        }
        double tau = time_ - boutStart_;
        double tpMove = 0.14 * boutDuration_, tpTurn = 0.05 * boutDuration_ + 0.01;
        double turnShare = boutShare(tau, boutDuration_, tpTurn);
        double distShare = boutShare(tau, boutDuration_, tpMove);
        heading_ = wrapPi(heading_ + boutTurn_ * (turnShare - turnDone_));
        turnDone_ = turnShare;
        double step = boutDistance_ * (distShare - distDone_);
        distDone_ = distShare;
        moveBy(step, dt);
        if (tau >= boutDuration_) {
            inBout_ = false;
            speed_ = 0.0;
            // rest: the interval to the next bout of a recorded bout (start to start) less the duration
            double ibi = -1.0;
            for (int tries = 0; tries < 20 && ibi <= 0.0; tries++) {
                ibi = bouts_[std::uniform_int_distribution<size_t>(0, bouts_.size() - 1)(rng_)].ibi;
            }
            nextBout_ = time_ + std::max(0.03, (ibi > 0.0 ? ibi : 1.0) - boutDuration_);
            tailOffset_ = 0.0;
        }
    }

    void FishSimulator::advanceMouse(double dt)
    {
        double desiredSpeed = 0.0;
        double turnTarget = 0.0;
        if (mouseActive_) {
            double dxMm = (mousePos_.x - pos_.x) * mmPerPx_;
            double dyMm = (mousePos_.y - pos_.y) * mmPerPx_;
            double d = std::hypot(dxMm, dyMm);
            if (d > MOUSE_STOP_MM) {
                double wanted = std::atan2(-dyMm, dxMm);
                double diff = wrapPi(wanted - heading_);
                heading_ = wrapPi(heading_ + std::max(-MOUSE_TURN_RATE * dt, std::min(MOUSE_TURN_RATE * dt, diff)));
                turnTarget = diff;
                // slower while it still has to turn round, and when close
                double aligned = std::max(0.0, std::cos(diff));
                desiredSpeed = std::min(MOUSE_MAX_SPEED_MM_S, 5.0 * d) * aligned * aligned;
            }
        }
        double dv = desiredSpeed - speed_;
        speed_ += std::max(-MOUSE_ACCEL_MM_S2 * dt, std::min(MOUSE_ACCEL_MM_S2 * dt, dv));
        speed_ = std::max(0.0, speed_);
        double step = speed_ * dt;
        pos_.x += step / mmPerPx_ * std::cos(heading_);
        pos_.y -= step / mmPerPx_ * std::sin(heading_);
        inBout_ = speed_ > 5.0;
        tailHz_ = 8.0 + speed_ / 12.0;
        tailAmp_ = 10.0;
        tailOffset_ = std::max(-15.0, std::min(15.0, turnTarget * 180.0 / PI / 2.3));
    }

    const FishSimulator::Sprite& FishSimulator::pickSprite(double speed, double tailTarget, bool& mirror)
    {
        // at rest the same sprite stays
        if (speed < 3.0 && heldSprite_ >= 0) {
            mirror = heldMirror_;
            return sprites_[heldSprite_];
        }
        struct Cost { double cost; int index; bool mirror; };
        Cost best[4];
        for (Cost& c : best) c = {1e30, -1, false};
        double speedScale = std::max(8.0, 0.4 * speed);
        for (size_t i = 0; i < sprites_.size(); i++) {
            for (int m = 0; m < 2; m++) {
                double tail = m ? -sprites_[i].tail : sprites_[i].tail;
                double cost = std::abs(sprites_[i].speed - speed) / speedScale + std::abs(tail - tailTarget) / 6.0;
                for (int k = 0; k < 4; k++) {
                    if (cost < best[k].cost) {
                        for (int j = 3; j > k; j--) best[j] = best[j - 1];
                        best[k] = {cost, (int)i, m == 1};
                        break;
                    }
                }
            }
        }
        const Cost& pick = best[std::uniform_int_distribution<int>(0, 3)(rng_)];
        mirror = pick.mirror;
        if (speed < 3.0) {
            heldSprite_ = pick.index;
            heldMirror_ = pick.mirror;
        }
        return sprites_[pick.index];
    }

    cv::Rect FishSimulator::render(cv::Mat& frame, cv::Point offset)
    {
        if (mode_ == FISH_SIM_OFF || !hasLibrary() || frame.empty() || frame.type() != CV_8UC1) {
            return cv::Rect();
        }
        double tailTarget = speed_ > 5.0 ? tailAmp_ * std::sin(tailPhase_) + tailOffset_ : 0.0;
        bool mirror = false;
        const Sprite& sprite = pickSprite(speed_, tailTarget, mirror);
        cv::Mat contrast = sprite.contrast;
        if (mirror) {
            cv::flip(contrast, contrast, 0); // across the body axis: the other side
        }
        // frame = (u, v) of the sprite -> pixels of the frame, scaled to the pixel size, turned to the heading
        double k = libMmPerPx_ / mmPerPx_;
        double theta = -heading_;
        double c = std::cos(theta) * k, s = std::sin(theta) * k;
        cv::Point2d centre(pos_.x - offset.x, pos_.y - offset.y);
        cv::Matx23d A(c, -s, centre.x - c * u0_ + s * v0_,
                      s, c, centre.y - s * u0_ - c * v0_);
        // the box of the canvas in the frame
        std::vector<cv::Point2d> corners = {{0, 0}, {(double)canvasW_, 0}, {(double)canvasW_, (double)canvasH_}, {0, (double)canvasH_}};
        double x0 = 1e30, y0 = 1e30, x1 = -1e30, y1 = -1e30;
        for (const cv::Point2d& q : corners) {
            double X = A(0, 0) * q.x + A(0, 1) * q.y + A(0, 2), Y = A(1, 0) * q.x + A(1, 1) * q.y + A(1, 2);
            x0 = std::min(x0, X); y0 = std::min(y0, Y); x1 = std::max(x1, X); y1 = std::max(y1, Y);
        }
        cv::Rect box(cvFloor(x0) - 1, cvFloor(y0) - 1, cvCeil(x1 - x0) + 3, cvCeil(y1 - y0) + 3);
        cv::Rect inside = box & cv::Rect(0, 0, frame.cols, frame.rows);
        if (inside.empty()) {
            return cv::Rect();
        }
        cv::Matx23d B = A;
        B(0, 2) -= inside.x;
        B(1, 2) -= inside.y;
        cv::Mat patch;
        cv::warpAffine(contrast, patch, cv::Mat(B), inside.size(), cv::INTER_LINEAR, cv::BORDER_CONSTANT, cv::Scalar(0));
        cv::Mat roi = frame(inside), f;
        roi.convertTo(f, CV_32F);
        f = f.mul(patch + 1.0f);
        f.convertTo(roi, CV_8U);
        return inside;
    }
}
