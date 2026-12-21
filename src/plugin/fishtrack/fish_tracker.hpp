#ifndef FISH_TRACKER_HPP
#define FISH_TRACKER_HPP

// Tracking of one fish by background subtraction, made to keep up with the frame
// rate of a large camera image. This file depends on OpenCV only (no Qt), so the
// tracker can be tested and timed outside of BIAS (see test_fish_tracker.cpp).
//
// Each frame:
//  1. Foreground: pixels which differ from the background image by a fraction of
//     the background brightness (and at least a few gray levels). This is done on
//     a reduced image, see FishTrackAlgorithm.
//  2. Candidates: the largest blobs of the foreground, each fitted at full
//     resolution in a box around it.
//  3. Two likelihoods per candidate, each between 0 and 1:
//      - "fish": contrast to the background, area and elongation compared with
//        the running average of the fish, and the distance from the last position
//        compared with what a fish can swim in the time between the frames;
//      - "mask": similarity of the shape to the fish mask, the running average of
//        the fish pixels with the fish centred and turned head to the right.
//     The candidate with the highest product is the fish.
//  4. Frames with a high product, in which the fish is not cut by the wall, update
//     the mask and the running averages.
// For the first frames of a capture there is no mask, the largest blob is the fish.

#include <opencv2/core/core.hpp>
#include <deque>
#include <string>
#include <vector>

namespace bias
{
    // How the foreground is found in the frame
    enum FishTrackAlgorithm
    {
        // every n-th pixel of every n-th row is compared with the background
        FISH_ALG_SUBSAMPLE,
        // the frame is scaled down with averaging (cv::resize, INTER_AREA), then compared
        FISH_ALG_RESIZE_AREA,
        // the whole frame is compared at full resolution
        FISH_ALG_FULL_RES,
        // the whole frame is compared on the GPU (OpenCL), the result is scaled down
        FISH_ALG_OPENCL
    };
    const int N_FISH_TRACK_ALGORITHMS = 4;

    enum FishVsBgMode { FISH_DARKER_THAN_BG, FISH_BRIGHTER_THAN_BG, FISH_ANY_DIFFERENCE_BG };
    const int N_FISH_VS_BG_MODES = 3;

    enum FishRoiType { FISH_ROI_NONE, FISH_ROI_CIRCLE, FISH_ROI_RECTANGLE };
    const int N_FISH_ROI_TYPES = 3;

    std::string fishRoiTypeToString(FishRoiType roiType);
    bool fishRoiTypeFromString(const std::string& name, FishRoiType& roiType);
    std::string fishTrackAlgorithmToString(FishTrackAlgorithm algorithm);
    bool fishTrackAlgorithmFromString(const std::string& name, FishTrackAlgorithm& algorithm);
    std::string fishVsBgModeToString(FishVsBgMode mode);
    bool fishVsBgModeFromString(const std::string& name, FishVsBgMode& mode);

    struct FishTrackParams
    {
        FishTrackAlgorithm algorithm = FISH_ALG_SUBSAMPLE;
        int downsampleFactor = 8;     // n for the algorithms that work on a smaller image
        bool refineFullRes = true;    // fit the candidates at full resolution in a box around them
        FishVsBgMode fishVsBgMode = FISH_ANY_DIFFERENCE_BG;
        // A pixel is foreground if it differs from the background by this fraction of
        // the background brightness, and by at least backgroundThreshold gray levels
        double relativeThreshold = 0.15;
        int backgroundThreshold = 12;
        int minArea = 200;            // minimum area of the fish, in pixels of the full image
        FishRoiType roiType = FISH_ROI_NONE; // only look for the fish inside a circle or rectangle
        double roiCenterX = 0.0;      // circle
        double roiCenterY = 0.0;
        double roiRadius = 0.0;
        double roiLeft = 0.0;         // rectangle
        double roiTop = 0.0;
        double roiWidth = 0.0;
        double roiHeight = 0.0;
        bool headFromShape = true;    // without a mask: point theta at the heavier end of the fish
        int maxCandidates = 5;        // blobs scored per frame
        // Speed (pixels per second) at which the distance part of the fish likelihood
        // is 0.6; it is 0.14 at twice this speed. 200 mm/s at 1.7 pixels per mm is 330.
        double speedScale = 400.0;
        int maskAdaptFrames = 500;    // frames the mask and the running averages are averaged over
        double maskUpdateLikelihood = 0.3; // likelihood a frame needs to update the mask
        // The background follows the scene: what does not move fades into it within
        // about this time (seconds); the fish itself is left out. 0: fixed background.
        double bgFadeTime = 60.0;
        // Waves move the image of the background by a few pixels, which changes it
        // most where it has edges. The threshold is raised to this many times the
        // gradient of the background (gray levels per pixel). 0: off.
        double edgeThreshold = 0.0;
        // Blobs closer than this many cells of the reduced image are taken as one
        // candidate, so that a fish which falls apart into pieces stays one. 0: off.
        int mergeCells = 1;
        // Candidates larger than this (pixels) are never the fish (an arm, a lighting
        // change); once the fish is known also those larger than maxAreaFactor times
        // its area. 0: no limit.
        double maxArea = 20000.0;
        double maxAreaFactor = 0.0;
        // Candidates are chosen near the last position of the fish, not by size
        bool rankByDistance = false;
        // Below this likelihood no candidate is taken as the fish: found is false
        double minLikelihood = 0.0;
        // Spread of the area and of the elongation of the fish, as a standard deviation
        // of the logarithm: 0.35 is a factor of about 1.4
        double shapeSigma = 0.35;
        double areaSigma = 0.8;     // the same for the area alone
        // Jitter of the position (pixels), not counted as distance moved by the fish
        double positionNoise = 20.0;
        // Likelihood a fish needs to be the place where the fish is looked for next
        // (the distance it may have moved is counted from there). 0: every fish found.
        double confirmLikelihood = 0.0;
        // Smallest distance likelihood, however far the candidate is from the fish
        double distanceFloor = 0.0;
        // Not found for longer than this (seconds): the fish is lost. A lost fish is
        // looked for anywhere, but taken only with at least acquireLikelihood. 0: off.
        double lostAfter = 0.5;
        double acquireLikelihood = 0.0;
        // Path tracking: the fish is the end of the most likely path through the
        // candidates of all frames so far, instead of the most likely candidate now.
        // pathMissLikelihood: likelihood of a frame in which the fish is not visible;
        // pathEnterLikelihood: of the fish appearing anywhere after it was not visible.
        bool pathTracking = true;
        double pathMissLikelihood = 0.001;
        double pathEnterLikelihood = 0.001;
        // Learn the mask from frames in which the fish is where it can be (near the last
        // position) and is somewhat like the mask, instead of from frames with a high likelihood
        bool learnFromContinuity = false;
        // A pixel is foreground only if it is darker than the darkest or brighter than
        // the brightest background pixel within this many pixels: waves which move the
        // image of the background by up to this much are ignored. 0: off.
        int shiftTolerance = 8;
        // Besides the candidates near the last position, this many blobs anywhere which
        // are most like the fish in size, to find it again when it was lost
        int globalCandidates = 1;
        // Gaps up to about twice this many pixels in the outline of a candidate are
        // closed and its holes filled, so that it is measured as a solid shape. 0: off.
        int fillHoles = 6;
        // While there is no fish mask yet (the first MASK_BOOTSTRAP_FRAMES frames the
        // fish is learned from), only a blob this large (pixels; 0: no limit) and at
        // least this elongated (length over width) can be the fish. Otherwise a wave
        // or a glint can be learned as the fish, and it is then never let go. 100 lets
        // a larva (about 700 pixels at 4504 x 4504) be learned as well as a fish.
        double bootstrapMinArea = 100.0;
        double bootstrapMaxArea = 15000.0;
        double bootstrapMinElongation = 2.0;
        // If over about this many seconds the fish found mostly did not have the size
        // and shape above (fewer than a quarter of the frames), the wrong thing was
        // learned: the mask and the shape are forgotten and learned again. 0: never.
        double relearnAfter = 5.0;
        // The fish moves. If what was learned has not moved a tenth of its length within
        // this many seconds, it is something that does not move: most often a ghost,
        // where the background image shows what is no longer there. It is forgotten,
        // and its place is not learned again until the background has faded there
        // (twice bgFadeTime). 0: never.
        double mustMoveWithin = 5.0;
        // true: whatever is followed is forgotten once it stays for mustMoveWithin
        // (without showing eyes), not only right after it was learned. Off: it also
        // dropped a resting larva whose eyes were missed (15_30_25: 89.8 against 98.1 %).
        bool stillAnywhere = false;
        // Continuity: the fish cannot be farther from where it was last found than
        // maxSpeed * (time since then) + reachSlack. Larvae (15_30_25, 15_45_04): 99.9 %
        // of the steps below 2000 px/s, almost none between 3000 and 10000, the rest are
        // jumps of the track. Candidates farther away are not the fish (a hard limit). 0: no limit.
        double maxSpeed = 2000.0;
        double reachSlack = 80.0;
        // Once the fish was not found for longer than this (s; 0.1 lost a resting larva
        // too often, 15_30_25: 88.6 against 97.9 %), a candidate is only taken if it is
        // seen to move: each candidate is followed from frame to frame, and it moves once
        // it was more than movedRadius away from where it is within the last movedWindow
        // seconds. Something that appears in place (a crescent at the edge of a drifting
        // ring as the background follows it, a ghost, a stimulus) does not count as
        // moving. A static or semi-static object is never picked up instead; a lost fish
        // only when it moves again. 0: off.
        double moveToAcquireAfter = 0.5;
        double movedWindow = 1.0;
        double movedRadius = 25.0;
        // Taking a candidate after a loss also needs at least this fish likelihood
        // (contrast, area, elongation of the learned fish). The crescent of the ring had
        // 0.06, the larva about 0.87. 0: any.
        double acquireMinFishLikelihood = 0.3;
        // What was picked up after a loss must leave its place within mustMoveWithin
        // too (as right after learning); else it is dropped and its place is not taken
        // again until the background has faded there.
        bool pickedUpMustMove = true;
        // ... and leaving means a swim bout: half a semi-axis within boutWindow seconds.
        // Dirt drifting with the water (about 3 px/s) moves on as well, but never that
        // fast; the larva swims in bouts of 100 px/s and more. 0: any movement counts.
        double boutWindow = 0.3;
        // Whatever is followed is dropped as not the fish once its fish likelihood,
        // averaged over about fishLikelihoodWindow seconds, falls below this. Drifting
        // dirt had 0 to 0.15, the larva 0.5 to 0.85. 0: off.
        double minFollowFishLikelihood = 0.2;
        double fishLikelihoodWindow = 3.0;
        // Of two candidates closer than this many semi-axes (of the larger one), only the
        // one nearer the centre of the ROI is kept: the other is the fish mirrored by the
        // glass wall. 0: off.
        double reflectionDistance = 3.0;
        // The inside of the tank (the floor within the glass walls), in pixels of the
        // background image; 0 width: not known. Beyond it the glass mirrors the fish, but
        // depending on the water depth and the camera the real fish can show there too.
        // So a candidate outside is only taken while the fish is being followed (it got
        // there within the speed limit, not after a loss) and if it is about as dark as
        // the fish was inside: at least outsideMinContrast of its mean contrast there.
        double tankLeft = 0.0, tankTop = 0.0, tankWidth = 0.0, tankHeight = 0.0;
        double outsideMinContrast = 0.9; // 0.6 still let reflections in (15_45_04)
        // Larvae: the front (eyes, swim bladder) is dark and keeps its shape, the tail
        // is nearly transparent and beats. With weightByContrast the centre and the
        // axis of a candidate are taken with each pixel weighted by its difference to
        // the background, so that the tail hardly moves them, and the head is the end
        // towards which the dark mass lies (instead of the shape, headFromShape).
        // a, b and the area stay those of all the pixels of the candidate.
        bool weightByContrast = true;
        // The fish mask is compared cell by cell, a cell weighted by how stable it
        // has been: one which was nearly always or nearly never fish counts fully,
        // one which was fish half of the time (the beating tail) counts this much.
        // 1: all cells count the same.
        double unstableCellWeight = 0.25;

        // Number of fish in the tank. With 1 the fish is tracked as described above
        // (mask, path tracking, eyes). With more, trackAll() finds them by size and
        // contrast and follows each from frame to frame (see trackAll()).
        int numFish = 1;
        // Pulsed light: a frame is only tracked if its brightness inside the ROI is at
        // least this fraction of the background's. Darker frames are "unlit": not
        // tracked and not counted. A lit frame darker or brighter than the background
        // is scaled to its brightness before it is compared. 0: every frame is tracked.
        double minLitFraction = 0.0;
        // Several fish: a candidate at least this many times the area of one fish can
        // be two fish touching each other; it is then split in two.
        double splitAreaFactor = 1.6;
        // Several fish: a fish not found for longer than this is lost; it is then
        // picked up again anywhere, by size and contrast.
        double fishLostAfter = 1.0;
    };

    struct FishEllipse
    {
        bool found = false;
        // The tracked fish (track()): the midpoint between its eyes, in pixels of the full
        // image; where the eyes are not seen, the place where they are within the fish
        // (as learned while they were seen). A candidate: the centre of the ellipse.
        double x = 0.0;
        double y = 0.0;
        double centerX = 0.0; // centre of the ellipse
        double centerY = 0.0;
        bool eyesSeen = false; // x, y is where the eyes were seen in this frame
        double a = 0.0;     // semi-major axis (2 standard deviations)
        double b = 0.0;     // semi-minor axis
        double theta = 0.0; // direction of the major axis (rad), towards the head if known
        double area = 0.0;  // area in pixels of the full image
        double likelihoodFish = 0.0; // contrast, area, elongation and distance moved
        double likelihoodMask = 0.0; // similarity to the fish mask; 0 while there is no mask
        double likelihood = 0.0;     // the product; likelihoodFish alone while there is no mask
        int maskFrames = 0;          // frames the mask was built from so far
        // the factors of likelihoodFish
        double likelihoodContrast = 1.0;
        double likelihoodArea = 1.0;
        double likelihoodElongation = 1.0;
        double likelihoodDistance = 1.0;
    };

    class FishTracker
    {
        public:

            // size of the fish mask in cells
            static const int MASK_WIDTH = 120;  // 5 semi-axes (96 cells were 4)
            static const int MASK_HEIGHT = 32;
            // frames the mask needs before it is used to choose the fish
            static const int MASK_BOOTSTRAP_FRAMES = 25;

            FishTracker();

            // Set the background image (8 bit, one channel) and the parameters. This
            // prepares the images the frames are compared with and has to be called
            // again when a parameter changes. The fish mask is kept. The image is copied.
            void setBackground(const cv::Mat& bgImage, const FishTrackParams& params);
            bool isReady() const;
            cv::Size getImageSize() const;
            const FishTrackParams& getParams() const;

            // Find the fish in a frame of the size of the background image.
            // timeStamp: time of the frame in seconds, for the speed of the fish.
            FishEllipse track(const cv::Mat& frame, double timeStamp);

            // All numFish fish in a frame, one entry per fish (found or not). The order
            // follows the fish from frame to frame as long as they are told apart; which
            // fish is which is not known otherwise. x, y is the centre of the bright (or
            // dark) mass of the fish, theta points to its head. With numFish 1 this is
            // track() in a vector.
            std::vector<FishEllipse> trackAll(const cv::Mat& frame, double timeStamp);

            // Pulsed light (minLitFraction): brightness of a frame inside the ROI relative
            // to the background (1: as bright), on a coarse grid; and whether it is lit.
            double frameBrightness(const cv::Mat& frame) const;
            bool isLit(const cv::Mat& frame) const;
            // whether the last frame given to track() or trackAll() was lit
            bool lastFrameLit() const { return lastLit_; }

            // Forget the fish: mask, running averages and last position (start of a capture)
            void reset();

            // Foreground mask of the last frame as it was searched: 255 for foreground,
            // reduced by getMaskScale() relative to the full image
            const cv::Mat& getMask() const;
            int getMaskScale() const;

            // Background image as it is now (see bgFadeTime), 8 bit
            const cv::Mat& getBackground() const;

            // Fish mask: MASK_HEIGHT x MASK_WIDTH, CV_32F, share of the frames in which
            // the cell was fish, with the head to the right. Empty before the first fish.
            const cv::Mat& getFishMask() const;
            int getFishMaskFrames() const;
            // The part of frame where the fish is, turned like the fish mask (head to the
            // right, the same cells), at outSize. frame and fish in the same coordinates.
            cv::Mat cropLikeFishMask(const cv::Mat& frame, const FishEllipse& fish, cv::Size outSize) const;
            // From a pixel of that crop to the frame (its inverse gives where a point of the
            // frame is in the crop)
            cv::Matx23d cropLikeFishMaskTransform(const FishEllipse& fish, cv::Size outSize) const;
            // how often the fish was forgotten and learned again (relearnAfter, mustMoveWithin)
            int getRelearnCount() const { return relearnCount_; }

            // true if FISH_ALG_OPENCL was asked for and no OpenCL device was usable, so
            // that FISH_ALG_SUBSAMPLE was used instead
            bool usedOpenCLFallback() const;

            // The candidates of the last frame with their likelihoods, for tests
            const std::vector<FishEllipse>& getLastCandidates() const { return lastCandidates_; }

            // Several fish: the model of fish i (outline and features, head to the right,
            // see trackAll) and the frames it was built from; empty before the first
            const cv::Mat& getFishOutline(int i) const;
            const cv::Mat& getFishFeatures(int i) const;
            int getFishModelFrames(int i) const;

        private:

            // A blob which may be the fish
            struct Candidate
            {
                FishEllipse ellipse;   // theta is the axis only, between -pi/2 and pi/2
                double skewness = 0.0; // along theta: positive if the blob thins out towards theta
                // along theta, in semi-axes: where the contrast-weighted centre lies from
                // the centre of all pixels (weightByContrast); positive towards theta
                double darkShift = 0.0;
                bool haveDarkShift = false;
                // the eyes: a pair of dark spots across the axis (weightByContrast);
                // their midpoint along theta from the centre, in semi-axes
                bool haveEyes = false;
                bool moving = false; // seen to move (followCandidates)
                double eyesAlong = 0.0;
                double eyeX = 0.0, eyeY = 0.0; // the midpoint of the eyes, in the full image
                cv::Mat blob;         // pixels of the blob, 255
                double scale = 1.0;    // size of a blob pixel in pixels of the full image
                double originX = 0.0;  // position of blob pixel (0,0) in the full image
                double originY = 0.0;
                double contrast = 1.0; // mean difference to the background relative to the threshold
                double simKeep = 0.0;  // similarity to the fish mask with the head at theta
                double simFlip = 0.0;  // and with the head at theta + pi
                // difference to the background over the box of blob (scale 1 only), and
                // how alike it is to the gray-level fish mask with the head at theta and
                // at theta + pi
                cv::Mat diff;
                bool haveGray = false;
                double grayKeep = 0.0;
                double grayFlip = 0.0;
                double likelihoodDistance = 1.0;
                double likelihoodFish = 0.0;
                double likelihoodMask = 0.0;
                double likelihood = 0.0;
            };

            FishTrackParams params_;
            bool ready_;
            cv::Size imageSize_;

            // A pixel is foreground if it is below lower or above upper. The fish
            // versus background mode, the threshold and the ROI are all folded into
            // these two images, so a frame takes one comparison per pixel and mode.
            cv::Mat bgFull_, thresholdFull_;
            cv::Mat edgeFull_;    // edgeThreshold times the gradient of the background, 8 bit
            cv::Mat bg16_;        // background times 256, to follow the scene in small steps
            cv::Mat roiOutside_;  // 255 outside of the ROI; empty without a ROI
            cv::Mat roiOutsideSmall_;
            int bandRows_;        // the background is updated one band of rows per frame
            int nextBand_;
            std::vector<double> bandTime_; // time of the last update of each band
            cv::Mat lowerFull_, upperFull_;
            cv::Mat lowerSmall_, upperSmall_;
            cv::UMat lowerGpu_, upperGpu_;

            cv::Mat mask_;
            cv::Mat smallFrame_;
            int maskScale_;
            bool openCLFallback_;
            std::vector<FishEllipse> lastCandidates_;

            // what is known about the fish
            cv::Mat fishMask_;      // see getFishMask
            int fishMaskFrames_;
            // mean difference to the background in each mask cell, relative to the mean
            // over the fish: dark eyes and swim bladder at the front, a pale tail. It tells
            // the head from the tail where the outline of the fish looks alike both ways.
            cv::Mat grayMask_;
            int grayMaskFrames_ = 0;
            double maskCellSize_;   // size of a mask cell in pixels of the full image
            double meanLogArea_;
            double meanLogElongation_;
            bool havePrev_;
            double prevX_, prevY_, prevTheta_, prevTime_, prevA_;
            // path tracking, see updatePaths
            struct PathState { double x = 0.0, y = 0.0, cost = 0.0; };
            std::vector<PathState> pathStates_;
            bool pathInit_;
            double pathMissCost_, pathTime_;
            int updatePaths(const std::vector<Candidate>& candidates, double timeStamp);
            bool haveFound_;      // the fish was found since the start
            double lastFoundTime_;
            double lastFoundX_ = 0.0, lastFoundY_ = 0.0;
            double meanInsideContrast_ = 0.0; // of the fish while inside the tank (outsideMinContrast)
            bool haveInsideContrast_ = false;
            bool insideTank(double x, double y) const;
            // positions of all candidates of the last seconds (for moveToAcquireAfter)
            // every candidate followed from frame to frame (for moveToAcquireAfter)
            struct Tracklet { double x, y, lastTime; std::deque<cv::Point3d> history; }; // x, y, time
            std::vector<Tracklet> tracklets_;
            void followCandidates(std::vector<Candidate>& candidates, double timeStamp);
            bool acquiring_ = false;        // this frame the fish is to be picked up (it was lost)
            bool pickedUp_ = false;         // what is followed was picked up after a loss ...
            double pickedUpTime_ = 0.0;     // ... then, at
            double pickedUpX_ = 0.0, pickedUpY_ = 0.0;
            std::deque<cv::Point3d> pickedUpPath_;  // x, y, time since the pick-up
            // where the eyes are within the fish: from the centre of the ellipse, along and
            // across theta, in semi-axes; learned while they are seen
            double eyesAlongMean_ = 0.8;
            double eyesAcrossMean_ = 0.0;
            int eyesSeenFrames_ = 0;
            double fishLikelihoodMean_ = 1.0;      // of what is followed, over fishLikelihoodWindow
            double fishLikelihoodTime_ = -1.0;      // when it was last updated (< 0: not yet)
            void applyContinuity(std::vector<Candidate>& candidates, double timeStamp);
            bool lost_;           // not found for longer than lostAfter (this frame)
            bool haveAnchor_;     // place and time from which the fish has not moved a body length
            double anchorX_, anchorY_, anchorTime_;
            // share of the frames found lately in which the fish had the size and shape
            // of a fish (see relearnAfter), and the time since it was (re)learned
            double fishLikeShare_;
            double sinceLearnedTime_;
            double lastTrackTime_;
            bool haveTrackTime_;
            int relearnCount_;
            // where the fish was learned, and whether it has moved from there since
            // (mustMoveWithin); places of things learned which did not move
            double learnedX_, learnedY_;
            bool movedSinceLearned_;
            long framesSinceLearned_, eyeFramesSinceLearned_; // frames found, and with eyes
            double stillSinceTime_; // since when it has stayed at learnedX_, learnedY_
            struct StaticSpot { double x, y, radius, time; };
            std::vector<StaticSpot> staticSpots_;
            bool inStaticSpot(const Candidate& candidate, double timeStamp);
            void forgetFish();
            bool fishLikeForBootstrap(const Candidate& candidate) const;

            void compareSmall(const cv::Mat& frame, const cv::Mat& lower, const cv::Mat& upper,
                    int step, cv::Mat& mask) const;
            bool compareOpenCL(const cv::Mat& frame, cv::Mat& mask);
            void weightFitByContrast(const cv::Mat& diff, Candidate& candidate) const;
            void findEyes(const cv::Mat& weight, Candidate& candidate) const;
            bool fitBlob(const cv::Mat& labels, const cv::Rect& box, int label, int area,
                    double scale, cv::Point offset, Candidate& candidate) const;
            void findCandidates(const cv::Mat& frame, const cv::Mat& mask, double scale, cv::Point offset,
                    double minAreaMask, bool refine, double timeStamp, std::vector<Candidate>& candidates) const;
            double maxCandidateArea() const;
            void sampleAligned(const Candidate& candidate, double theta, cv::Mat& aligned) const;
            void sampleAligned(const Candidate& candidate, double theta, double cellSize, cv::Mat& aligned) const;
            double maskSimilarity(const cv::Mat& aligned) const;
            double maskSimilarity(const cv::Mat& aligned, const cv::Mat& mask) const;
            bool sampleAlignedGray(const Candidate& candidate, double theta, cv::Mat& aligned) const;
            bool sampleAlignedGray(const Candidate& candidate, double theta, double cellSize, cv::Mat& aligned) const;
            double graySimilarity(const cv::Mat& aligned) const;
            static double graySimilarity(const cv::Mat& aligned, const cv::Mat& mask);
            void scoreCandidate(Candidate& candidate, double timeStamp) const;
            bool touchesWall(const Candidate& candidate) const;
            void rebuildBounds(int row0, int row1);
            void updateBackground(const cv::Mat& frame, double timeStamp, const Candidate* fish);
            void updateBackground(const cv::Mat& frame, double timeStamp, const std::vector<const Candidate*>& fishes);

            // Pulsed light: the frame to compare (frame, or scaled to the brightness of the
            // background), or nullptr if it is unlit. Sets lastLit_.
            const cv::Mat* litFrame(const cv::Mat& frame);
            bool lastLit_ = true;
            cv::Mat scaledFrame_;
            cv::Rect brightnessBox_;    // inside of the ROI, on the full image
            double bgBrightness_ = 0.0; // mean of the background on the grid of frameBrightness
            // the foreground mask of a frame (step 1 of track()); scale, offset and refine
            // as findCandidates() needs them
            void foreground(const cv::Mat& frame, double& scale, cv::Point& offset, bool& refine);

            // Several fish (trackAll()). One per fish, in the order of the result.
            struct FishState
            {
                bool active = false;    // found within fishLostAfter
                double x = 0.0, y = 0.0; // last position (centre of the mass)
                double theta = 0.0;     // last heading, towards the head
                bool haveTheta = false;
                double lastTime = 0.0;  // when it was last found
                std::deque<cv::Point3d> history; // x, y, time over the last MULTI_MOTION_WINDOW
                double flipEvidence = 0.0; // running mean of the votes against the heading
                // The model of the fish, with its head to the right, MASK_HEIGHT x MASK_WIDTH
                // cells of cellSize px: its outline (share of the frames each cell was
                // fish, CV_32F) and its features (the contrast inside it, CV_32F, mean 1)
                cv::Mat outline;
                cv::Mat features;
                int outlineFrames = 0;
                int featureFrames = 0;
                double cellSize = 0.0;
            };
            std::vector<FishState> fishStates_;
            double multiLogArea_ = 0.0; // running mean of the log of the area of one fish
            int multiAreaFrames_ = 0;
            std::vector<FishEllipse> trackSeveral(const cv::Mat& frame, double timeStamp);
            double chooseHead(FishState& state, double x, double y, double axis, double a,
                    double tail, double model, double timeStamp, double& agreement) const;
            // similarity of a candidate with the model of a fish, its head at theta (0 to 1);
            // -1 if the model is not built yet
            double modelSimilarity(const Candidate& candidate, const FishState& state, double theta) const;
            void learnModel(const Candidate& candidate, FishState& state, double theta);
            void splitCandidate(const Candidate& candidate, const FishState& state0, const FishState& state1,
                    Candidate& part0, Candidate& part1) const;
            // The tail: faint contrast along the axis beyond one end of the fish. From -1
            // (the tail lies towards axis, the head at axis + pi) to 1 (the head at axis).
            double tailVote(const cv::Mat& frame, double cx, double cy, double axis, double a) const;
    };

    // Per pixel median of images of the same size (8 bit, one channel)
    cv::Mat medianOfImages(const std::vector<cv::Mat>& images);

    // Guess of the ROI from a background image (8 bit, one channel): the lit tank,
    // inside the straight walls near its border. Made for a lit square tank seen
    // from above; may be wrong for other setups. Empty if nothing was found.
    cv::Rect autoFitRoi(const cv::Mat& background);
}

#endif
