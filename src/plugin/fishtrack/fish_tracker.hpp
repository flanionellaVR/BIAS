#ifndef FISH_TRACKER_HPP
#define FISH_TRACKER_HPP

// Tracking of one or several fish by background subtraction, made to keep up with
// the frame rate of a large camera image. This file depends on OpenCV only (no Qt), so the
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
//
// Every fish has its own model (the two masks, its size, where its eyes are) and
// is followed by the same steps. With several fish (numFish) each one chooses among
// the candidates it can be; where two choose the same one, the choice is made for
// all of them together, and a blob large enough to be two fish is split.
// What kind of fish it is (FishType) sets which cues tell its head from its tail,
// which point of it is reported and when a frame is learned; see applyFishType().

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

    enum FishRoiType { FISH_ROI_NONE, FISH_ROI_CIRCLE, FISH_ROI_RECTANGLE, FISH_ROI_CORNERS };
    const int N_FISH_ROI_TYPES = 4;

    // The kind of fish: a preset of the settings which depend on it (applyFishType).
    //  larva:  dark on a bright background, two dark eyes, a transparent tail
    //  adult:  brighter than the background, bright features inside the body, a faint tail
    //  custom: no preset, every setting as given
    enum FishType { FISH_TYPE_LARVA, FISH_TYPE_ADULT, FISH_TYPE_CUSTOM };
    const int N_FISH_TYPES = 3;

    // Which point of the fish x, y is: the midpoint between its eyes, the centre of its
    // mass (of its pixels weighted by their contrast, see weightByContrast), or its
    // head end (the front end of its outline mask, laid on the fish)
    enum FishPositionPoint { FISH_POSITION_EYES, FISH_POSITION_CENTER, FISH_POSITION_HEAD, FISH_POSITION_BODY };
    const int N_FISH_POSITION_POINTS = 4;

    struct FishTrackParams;
    // The corners of a FISH_ROI_CORNERS area in order around it, moved inwards by
    // roiInset if inset is true (each side by that much; the corners are where
    // neighbouring sides then meet). Empty with fewer than 3 corners.
    std::vector<cv::Point2d> fishRoiPolygon(const FishTrackParams& params, bool inset);
    std::string fishRoiTypeToString(FishRoiType roiType);
    bool fishRoiTypeFromString(const std::string& name, FishRoiType& roiType);
    std::string fishTypeToString(FishType fishType);
    bool fishTypeFromString(const std::string& name, FishType& fishType);
    std::string fishPositionPointToString(FishPositionPoint point);
    bool fishPositionPointFromString(const std::string& name, FishPositionPoint& point);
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
        // only look for the fish inside a circle, a rectangle or the area between corners
        FishRoiType roiType = FISH_ROI_NONE;
        double roiCenterX = 0.0;      // circle
        double roiCenterY = 0.0;
        double roiRadius = 0.0;
        double roiLeft = 0.0;         // rectangle
        double roiTop = 0.0;
        double roiWidth = 0.0;
        double roiHeight = 0.0;
        // FISH_ROI_CORNERS: the corners of the area, in any order (at least 3; with fewer
        // the whole image is searched). For a tank which is not a rectangle along the
        // image: a square tank seen at a slight angle.
        std::vector<cv::Point2d> roiCorners;
        // The border of the ROI is moved inwards by this many pixels, so that the bright
        // line where a wall of the tank meets its bottom is outside of it. 0: off.
        double roiInset = 0.0;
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
        // looked for anywhere, but taken only with at least acquireLikelihood (0: off).
        // Its last heading and the way it swam no longer count for its head either.
        double lostAfter = 0.5;
        double acquireLikelihood = 0.0;
        // Path tracking: the fish is the end of the most likely path through the
        // candidates of all frames so far, instead of the most likely candidate now.
        // pathMissLikelihood: likelihood of a frame in which the fish is not visible;
        // pathEnterLikelihood: of the fish appearing anywhere after it was not visible.
        bool pathTracking = true;
        double pathMissLikelihood = 0.001;
        double pathEnterLikelihood = 0.001;
        // A fish which was not visible for up to 0.1 s is taken back, without
        // pathEnterLikelihood, where it can have swum to since it was last found
        // (speedScale), if the candidate is clearly like it (likelihood without the
        // distance at least 0.2). Otherwise it is found again one frame late after
        // every frame it was missed in.
        bool pathResumeNear = false;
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

        // Number of fish in the tank. Each has its own model and is followed in the same
        // way; see trackAll() for what happens where two would be the same candidate.
        int numFish = 1;
        // Pulsed light: a frame is only tracked if its brightness inside the ROI is at
        // least this fraction of the background's. Darker frames are "unlit": not
        // tracked and not counted. A lit frame darker or brighter than the background
        // is scaled to its brightness before it is compared. 0: every frame is tracked.
        double minLitFraction = 0.0;
        // Several fish: a candidate at least this many times the area of one fish can
        // be two fish touching each other; if two fish choose it, it is split in two.
        double splitAreaFactor = 1.6;

        // A fish which is not found is carried along its path for up to this many
        // seconds: its position is where it would be at the speed it last had. Such a
        // result has found false and predicted true, and x, y, theta and the sizes of
        // the frame it was last found in. 0: off.
        double predictFor = 0.1;

        // The kind of fish these settings were preset for (applyFishType); not used by
        // the tracker itself.
        FishType fishType = FISH_TYPE_LARVA;
        // Head or tail: the ellipse gives the axis of the fish, the votes below which
        // end of it is the head. Each weight is that of one cue; 0 switches it off.
        //  outline, features: similarity to that mask of the fish with the head at one
        //    end minus with the head at the other
        //  model: the same for both masks together (their mean), counted fully from a
        //    difference of headModelVoteFull
        //  eyes: the side of the eyes (a pair of strong spots across the axis)
        //  mass: the side the contrast-weighted mass lies on (only if no eyes are seen)
        //  shape: the thicker end of the blob (only before there is a model, headFromShape)
        //  motion: it swims head first
        //  continuity: the heading of the frame before, if that was less than 0.1 s ago
        //  tail: the faint tail beyond one end of the blob (see tailVote)
        double headWeightOutline = 1.0;
        double headWeightFeatures = 3.0;
        double headWeightModel = 0.0;
        double headModelVoteFull = 0.1;
        double headWeightEyes = 1.0;
        double headWeightMass = 0.3;
        double headWeightShape = 0.3;
        double headWeightMotion = 0.5;
        double headWeightContinuity = 2.0;
        double headWeightTail = 0.0;
        // Motion: with headMotionWindow 0 the step from the frame before counts, if it
        // is faster than a quarter of speedScale. Otherwise the way swum over this many
        // seconds counts, once it is longer than headMotionMinMove semi-axes.
        double headMotionWindow = 0.0;
        double headMotionMinMove = 0.5;
        // headFlipTime 0: the votes of each frame decide. Otherwise a fish that is
        // followed keeps the end nearest to its last heading, and turns to the other
        // end only once the running mean of the votes for it (over about this many
        // seconds) exceeds headFlipThreshold.
        double headFlipTime = 0.0;
        // ... and while the fish is not seen to swim (no motion cue), over this long
        // instead: a fish does not turn round on the spot, so the other cues have to
        // speak against its heading for longer. 0: headFlipTime.
        double headFlipStillTime = 0.0;
        double headFlipThreshold = 0.8;
        // The slow evidence for the head: the running mean, over about headSlowTime
        // seconds, of the cues which do not depend on the model: headSlowTail times the
        // tail vote plus headSlowMass times the side the mass lies on (-1 to 1; a
        // negative headSlowMass: the mass lies towards the tail). It is kept relative to
        // the heading. Below -headSlowReverse the fish is turned round, and its model
        // with it: a model learned with head and tail swapped would otherwise keep
        // voting for itself. A frame is learned only while the evidence does not speak
        // against the heading. 0: off.
        double headSlowTime = 0.0;
        double headSlowTail = 1.0;
        double headSlowMass = 0.0;
        double headSlowReverse = 0.15;
        // The weight of the way it swims (the motion cue) in the slow evidence.
        double headSlowMotion = 0.0;
        // A blob less elongated than this (semi-major over semi-minor axis) has no
        // axis to go by: only the brightest part of the fish passed the threshold.
        // The heading is then the way the fish swims, or the heading it had; its body
        // point is where the model has it from its brightest part, and nothing is
        // learned from the frame. 0: off.
        double headMinElongation = 0.0;
        // A frame is learned only if the votes agree with the heading by at least this
        // much, and the fish did not turn around against the frame before ...
        double minHeadVoteForLearning = 0.3;
        // ... also while there is no model yet (off: every frame is learned until there is one)
        bool learnNeedsHeadAtStart = false;
        // Several fish: a frame is learned only if no other fish is within this many
        // semi-axes (their pixels would get into the model)
        double learnClearance = 6.0;
        // Hysteresis: a candidate is grown into the pixels within growReach of it which
        // differ from the background by growThreshold times the threshold (on the frame
        // smoothed over 3 x 3 pixels) and are joined to it. For fish of which only the
        // brightest (or darkest) parts pass the threshold. 0: off.
        double growThreshold = 0.0;
        double growReach = 40.0;
        // The strongest part of a candidate (FishEllipse::peak) counts for how much it is
        // like the fish: weaker than that of the fish by peakSigma (as a factor, in
        // logarithms) it is 0.6 as likely, by twice that 0.14. For fish with a part that
        // stands out however faint the rest is. minPeak: before a fish has a model, only
        // a candidate with at least this peak is taken for it. 0: off.
        bool likelihoodFromPeak = false;
        double peakSigma = 0.5;
        double minPeak = 0.0;
        // A place where something was dropped as not the fish (it stayed, or it did not
        // look like the fish) is not taken by any fish until the background has faded
        // there (twice bgFadeTime), also while the fish is not being picked up.
        bool staticSpotsBlock = false;
        // The contrast of a candidate to the background counts for how much it is like
        // the fish (0.4 just above the threshold, 0.8 at twice the threshold). Off for
        // fish which are hardly above the threshold all the time.
        bool likelihoodFromContrast = true;
        // The heading reported (theta) is smoothed: a low pass whose cut-off is
        // headingFilterHz while the fish does not turn and rises by headingFilterBeta Hz
        // per rad/s it turns at (a "one-euro" filter), so that a turn is followed with
        // little delay and a fish which holds its heading is steady. The head end
        // reported (FISH_POSITION_HEAD) lies along this heading. A heading turned to
        // the other end is taken at once. 0: off, theta is the heading of the frame.
        double headingFilterHz = 0.0;
        double headingFilterBeta = 3.0;
        // Which point of the fish x, y is
        FishPositionPoint positionPoint = FISH_POSITION_EYES;
        // The place of the fish along its axis is taken from its features, not from the
        // centre of its blob: the feature mask of its model is laid on the candidate
        // where the two agree best (see fitAlong). The masks are then learned in that
        // frame, headX, headY of the result is the front end of the outline mask laid
        // there, and bodyX, bodyY is its middle.
        bool fitPosition = false;
        // A fish which rests for longer than bgFadeTime fades into the background, which
        // also ends the tracking of something that is not a fish. Off: a fish keeps
        // its background for as long as it is found.
        bool fadeRestingFish = true;
        // A fish which is not found keeps the background where it was last found for
        // this many seconds: one which rests there would otherwise fade into the
        // background within bgFadeTime and not be found again until it moves. 0: off.
        double bgKeepLost = 0.0;
        // The places which keep their background get brighter and darker with the rest
        // of the image, so that they do not go stale while the light drifts.
        bool bgKeepFollowsLight = false;
        // What is followed as a fish and has not moved for this many seconds gives way
        // to a candidate of the size of a fish, far from all fish found, which keeps
        // moving and which no fish took: then the thing that lies still is not the
        // fish. Uses movedWindow and movedRadius for what moving is. 0: off.
        double stealAfterStill = 0.0;
    };

    // Sets the settings which depend on the kind of fish (head cues, the point reported,
    // when a frame is learned, the rules for what is not the fish) to their values for
    // that kind. FISH_TYPE_CUSTOM changes nothing. Settings given explicitly are set
    // after this.
    void applyFishType(FishType fishType, FishTrackParams& params);

    struct FishEllipse
    {
        bool found = false;
        // The tracked fish, in pixels of the full image. With FISH_POSITION_EYES the
        // midpoint between its eyes; where the eyes are not seen, the place where they
        // are within the fish (as learned while they were seen). With
        // FISH_POSITION_CENTER the centre of its mass, with FISH_POSITION_HEAD headX,
        // headY, with FISH_POSITION_BODY bodyX, bodyY. A candidate: the centre of the ellipse.
        double x = 0.0;
        double y = 0.0;
        double centerX = 0.0; // centre of the ellipse
        double centerY = 0.0;
        bool eyesSeen = false; // x, y is where the eyes were seen in this frame
        bool shared = false;   // found as one half of a blob it shares with another fish
        // not found in this frame: where it would be if it had swum on as before
        // (predictFor). found is false.
        bool predicted = false;
        // The middle of the frame of the model of the fish, laid on it by its features
        // (fitPosition); the centre of its mass where that was not done. fitted: it was.
        double bodyX = 0.0;
        double bodyY = 0.0;
        // Its head end: the front end of the outline mask of its model laid there, along
        // the heading reported; before there is a mask, the front end of the ellipse.
        double headX = 0.0;
        double headY = 0.0;
        bool fitted = false;
        double fitQuality = 0.0; // correlation of the features of the fish and of its model there
        // What told the head, for tests: the axis the votes are for (its end cueAxis,
        // positive, or the other end), the single votes, and their weighted sum
        double cueAxis = 0.0, cueTail = 0.0, cueModel = 0.0, cueMotion = 0.0, cueMass = 0.0, headVote = 0.0;
        double slowEvidence = 0.0; // headSlowTime: the slow evidence for this heading
        double a = 0.0;     // semi-major axis (2 standard deviations)
        double b = 0.0;     // semi-minor axis
        double theta = 0.0; // direction of the major axis (rad), towards the head if known
        double area = 0.0;  // area in pixels of the full image
        // its strongest part: the largest difference to the background over 3 x 3
        // pixels, in thresholds (1: just at the threshold)
        double peak = 0.0;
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

    // What one fish looks like, learned while it is tracked. The masks are in the
    // frame of the fish: MASK_HEIGHT x MASK_WIDTH cells of cellSize pixels, its head
    // to the right.
    struct FishModel
    {
        cv::Mat outline;       // CV_32F, share of the frames in which the cell was fish
        int outlineFrames = 0; // frames it was built from
        // CV_32F, difference to the background of each cell relative to its mean over
        // the fish: the eyes and swim bladder of a larva, the bright features of an adult
        cv::Mat features;
        int featureFrames = 0;
        double cellSize = 1.0; // size of a mask cell in pixels of the full image
        double meanLogPeak = 0.0;       // running mean of the log of its peak (FishEllipse::peak)
        int peakFrames = 0;
        double meanLogArea = 0.0;       // running means of the log of its area (pixels)
        double meanLogElongation = 0.0; // and of its length over its width
        // where the eyes are within the fish: from the centre of the ellipse, along and
        // across its axis, in semi-axes; learned while they are seen
        double eyesAlongMean = 0.8;
        double eyesAcrossMean = 0.0;
        int eyesSeenFrames = 0;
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

            // Find the fish in a frame of the size of the background image, one entry per
            // fish (found or not). timeStamp: time of the frame in seconds, for the speed
            // of the fish. The order follows the fish from frame to frame as long as
            // they are told apart; which fish is which is not known otherwise.
            // Where two fish choose the same candidate, the choice is made for all fish
            // together: the cheapest in the costs each fish gave its candidates plus how
            // far each would be from where it was last found. Two fish may take the same
            // candidate if it is large enough to be both (splitAreaFactor); it is then
            // split between them, and those frames are not learned.
            std::vector<FishEllipse> trackAll(const cv::Mat& frame, double timeStamp);
            // The first fish (numFish 1: the fish)
            FishEllipse track(const cv::Mat& frame, double timeStamp);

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

            // Outline mask of the first fish (see FishModel). Empty before it is learned.
            const cv::Mat& getFishMask() const;
            int getFishMaskFrames() const;
            // The part of frame where the fish is, turned like the masks of fish index
            // (head to the right, the same cells), at outSize. frame and fish in the same
            // coordinates.
            cv::Mat cropLikeFishMask(const cv::Mat& frame, const FishEllipse& fish, cv::Size outSize, int index = 0) const;
            // From a pixel of that crop to the frame (its inverse gives where a point of the
            // frame is in the crop)
            cv::Matx23d cropLikeFishMaskTransform(const FishEllipse& fish, cv::Size outSize, int index = 0) const;
            // how often the fish was forgotten and learned again (relearnAfter, mustMoveWithin)
            int getRelearnCount() const { return relearnCount_; }
            static constexpr double LOADED_MODEL_TRY_SECONDS = 1.0;
            static constexpr double LOADED_MODEL_MIN_FOUND = 0.9;
            // how often a fish which lay still gave way to something that moved (stealAfterStill)
            int getStealCount() const { return stealCount_; }

            // true if FISH_ALG_OPENCL was asked for and no OpenCL device was usable, so
            // that FISH_ALG_SUBSAMPLE was used instead
            bool usedOpenCLFallback() const;

            // The candidates of the last frame with their likelihoods, for tests
            const std::vector<FishEllipse>& getLastCandidates() const { return lastCandidates_; }
            // every candidate of the last frame, before any fish chose (likelihood: 1 if
            // it is seen to move), for tests
            const std::vector<FishEllipse>& getFrameCandidates() const { return frameCandidates_; }

            // The model of fish i: its masks and the frames the outline was built from
            // (empty, 0 before it is learned), and all of it
            const cv::Mat& getFishOutline(int i) const;
            const cv::Mat& getFishFeatures(int i) const;
            int getFishModelFrames(int i) const;
            // The models of the fish (their outline and feature masks, their size and
            // where their eyes are) in a file (.json or .yml), so that a capture can
            // start with the fish and their head ends known. saveModels: false if no
            // fish has a model yet (nothing is written) or the file cannot be written.
            // loadModels (after setBackground): false if the file cannot be read or is
            // not for this kind and number of fish; nothing is changed then. The fish
            // start as not found, each with its model, and go on learning. A model with
            // which its fish is found in fewer than LOADED_MODEL_MIN_FOUND of the frames of
            // the first LOADED_MODEL_TRY_SECONDS of tracking is dropped, and the fish is
            // learned as without a file (other fish in the tank, or another light).
            bool saveModels(const std::string& path) const;
            bool loadModels(const std::string& path);
            // how many of the models loaded were dropped as not those of the fish
            int getLoadedModelsDropped() const { return loadedModelsDropped_; }
            int getNumModels() const { return (int)fish_.size(); }
            const FishModel& getModel(int i) const;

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
                double followedFor = 0.0; // for how long it has been followed from frame to frame (s)
                double eyesAlong = 0.0;
                double eyeX = 0.0, eyeY = 0.0; // the midpoint of the eyes, in the full image
                cv::Mat blob;         // pixels of the blob, 255
                double scale = 1.0;    // size of a blob pixel in pixels of the full image
                double originX = 0.0;  // position of blob pixel (0,0) in the full image
                double originY = 0.0;
                double contrast = 1.0; // mean difference to the background relative to the threshold
                double simKeep = 0.0;  // similarity to the fish mask with the head at theta
                double simFlip = 0.0;  // and with the head at theta + pi
                // fitPosition: where the frame of the model lies from the centre of the
                // candidate (pixels towards the head) with the head at theta and at
                // theta + pi, how well the features agree there, and whether that is used
                double fitShiftKeep = 0.0, fitShiftFlip = 0.0;
                double fitQualityKeep = 0.0, fitQualityFlip = 0.0;
                bool fitKeep = false, fitFlip = false;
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
            std::vector<cv::Point2f> roiPolygon_; // FISH_ROI_CORNERS: the area, with the inset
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
            std::vector<FishEllipse> frameCandidates_;

            // path tracking, see updatePaths
            struct PathState { double x = 0.0, y = 0.0, cost = 0.0; };

            // One fish: what it looks like, where it is, and what is known about what
            // is followed as this fish
            struct FishTrack
            {
                FishModel model;
                bool havePrev = false; // where it is looked for next, and its heading there
                double prevX = 0.0, prevY = 0.0, prevTheta = 0.0, prevTime = 0.0, prevA = 0.0;
                std::vector<PathState> pathStates;
                bool pathInit = false;
                double pathMissCost = 0.0, pathTime = 0.0;
                bool haveFound = false; // it was found since the start
                double lastFoundTime = 0.0;
                double lastFoundX = 0.0, lastFoundY = 0.0;
                double meanInsideContrast = 0.0; // while inside the tank (outsideMinContrast)
                bool haveInsideContrast = false;
                bool acquiring = false;    // this frame it is to be picked up (it was lost)
                bool pickedUp = false;     // what is followed was picked up after a loss ...
                double pickedUpTime = 0.0; // ... then, at
                double pickedUpX = 0.0, pickedUpY = 0.0;
                std::deque<cv::Point3d> pickedUpPath; // x, y, time since the pick-up
                double fishLikelihoodMean = 1.0;  // of what is followed, over fishLikelihoodWindow
                double fishLikelihoodTime = -1.0; // when it was last updated (< 0: not yet)
                bool lost = false;       // not found for longer than lostAfter (this frame)
                bool haveAnchor = false; // place and time from which it has not moved a body length
                double anchorX = 0.0, anchorY = 0.0, anchorTime = 0.0;
                // share of the frames found lately in which it had the size and shape of a
                // fish (see relearnAfter), and the time since it was (re)learned
                double fishLikeShare = 1.0;
                double sinceLearnedTime = 0.0;
                // where it was learned, and whether it has moved from there since
                // (mustMoveWithin)
                double learnedX = 0.0, learnedY = 0.0;
                bool movedSinceLearned = false;
                long framesSinceLearned = 0, eyeFramesSinceLearned = 0; // frames found, and with eyes
                double stillSinceTime = 0.0; // since when it has stayed at learnedX, learnedY
                // head: where it was over the last headMotionWindow (x, y, time), and the
                // running mean of the votes against its heading (headFlipTime)
                std::deque<cv::Point3d> history;
                double flipEvidence = 0.0;
                // how far ahead of the centre of its blob its head end last was (pixels)
                bool haveHeadOffset = false;
                double headOffset = 0.0;
                // loadModels: the model is from a file and the fish was not found with it
                // yet; since when it is tried (the first frame tracked after loading)
                bool modelLoaded = false;
                bool haveLoadedSince = false;
                double loadedSince = 0.0;
                int loadedFrames = 0, loadedFound = 0; // frames tracked and found since then
                // headingFilterHz: the smoothed heading, how fast it turns (rad/s), and when
                bool haveSmoothTheta = false;
                double smoothTheta = 0.0, smoothThetaRate = 0.0, smoothThetaTime = 0.0;
                // headMinElongation: where its blob was (x, y, time) in the last frames in
                // a row in which it had no axis
                std::deque<cv::Point3d> axislessHistory;
                // headSlowTime: the running mean of the model-free head cues relative to
                // its heading, and for how long it was gathered (s)
                double slowEvidence = 0.0;
                double slowSeconds = 0.0;
                // where it has lain since restSince (stealAfterStill)
                bool haveRest = false;
                double restX = 0.0, restY = 0.0, restSince = 0.0;
                double lastStealTime = -1.0; // when it last gave way to something that moved
                // predictFor: the last frame it was found in, and its speed then (pixels per second)
                bool haveLastResult = false;
                FishEllipse lastResult;
                double lastResultTime = 0.0;
                bool haveSpeed = false;
                double speedX = 0.0, speedY = 0.0;
                // the place which last kept its background for this fish, and when
                bool haveKeepRect = false;
                cv::Rect keepRect;
                double keepTime = 0.0;
            };
            std::vector<FishTrack> fish_; // one per fish, in the order of the result

            // What one fish chose in a frame
            struct Pick
            {
                std::vector<Candidate> mine; // the candidates it can be, with its likelihoods
                std::vector<int> origin;     // their index in the candidates of the frame
                int best = -1;               // the one it takes (index in mine); -1: none
                bool useMask = false;        // its model is used to choose
                // what taking each of mine costs it, and taking none (see resolveConflicts)
                std::vector<double> cost;
                double missCost = 0.0;
                bool shared = false;         // it shares the candidate with another fish:
                Candidate part;              // its half of it
            };

            // every candidate followed from frame to frame (for moveToAcquireAfter)
            struct Tracklet { double x, y, lastTime; std::deque<cv::Point3d> history; double firstTime; }; // x, y, time
            std::vector<Tracklet> tracklets_;
            void followCandidates(std::vector<Candidate>& candidates, double timeStamp);
            double lastTrackTime_;
            bool haveTrackTime_;
            int relearnCount_;
            // places of things learned which did not move
            struct StaticSpot { double x, y, radius, time; };
            std::vector<StaticSpot> staticSpots_;
            bool inStaticSpot(const Candidate& candidate, double timeStamp);
            void forgetFish(FishTrack& f) const;
            bool fishLikeForBootstrap(const Candidate& candidate) const;
            bool brightestPartAlone(const Candidate& candidate) const;
            bool insideTank(double x, double y) const;

            void compareSmall(const cv::Mat& frame, const cv::Mat& lower, const cv::Mat& upper,
                    int step, cv::Mat& mask) const;
            bool compareOpenCL(const cv::Mat& frame, cv::Mat& mask);
            void weightFitByContrast(const cv::Mat& diff, Candidate& candidate) const;
            void findEyes(const cv::Mat& weight, Candidate& candidate) const;
            bool fitBlob(const cv::Mat& labels, const cv::Rect& box, int label, int area,
                    double scale, cv::Point offset, Candidate& candidate) const;
            void findCandidates(const cv::Mat& frame, const cv::Mat& mask, double scale, cv::Point offset,
                    double minAreaMask, bool refine, double timeStamp, std::vector<Candidate>& candidates) const;
            bool growCandidate(const cv::Mat& frame, bool widened, cv::Mat& claimed, Candidate& candidate) const;
            double maxCandidateArea() const;
            // shift: the frame of the mask lies this many pixels from the centre of the
            // candidate, towards theta
            void sampleAligned(const Candidate& candidate, double theta, double cellSize, cv::Mat& aligned,
                    double shift = 0.0) const;
            double maskSimilarity(const cv::Mat& aligned, const cv::Mat& mask) const;
            bool sampleAlignedGray(const Candidate& candidate, double theta, double cellSize, cv::Mat& aligned,
                    double shift = 0.0) const;
            bool fitAlong(const Candidate& candidate, const FishModel& model, double theta,
                    double& shift, double& quality) const;
            static double graySimilarity(const cv::Mat& aligned, const cv::Mat& mask);

            // The steps of trackAll(), see there
            void scoreCandidate(const FishTrack& f, Candidate& candidate, double timeStamp) const;
            int updatePaths(FishTrack& f, const std::vector<Candidate>& candidates, double timeStamp) const;
            void dropReflections(std::vector<Candidate>& candidates) const;
            void eligibleFor(FishTrack& f, const std::vector<Candidate>& all, double timeStamp,
                    std::vector<Candidate>& mine, std::vector<int>& origin);
            void chooseFor(FishTrack& f, const std::vector<Candidate>& all, double timeStamp, Pick& pick);
            // several fish: the mean log area of those whose model is built (this frame)
            bool haveKnownArea_ = false;
            double knownLogArea_ = 0.0;
            double likeKnownFish(const Candidate& candidate) const;
            void resolveConflicts(std::vector<Pick>& picks, const std::vector<Candidate>& all) const;
            void giveWayToMovers(std::vector<Pick>& picks, const std::vector<Candidate>& all, double timeStamp);
            int stealCount_ = 0;
            int loadedModelsDropped_ = 0;
            // the single votes of headVote, each for the end `axis` of the fish (positive)
            // or the other end; mass is where the mass lies along the axis (semi-axes)
            struct HeadCues { double axis = 0.0, tail = 0.0, model = 0.0, motion = 0.0, mass = 0.0; };
            double headVote(FishTrack& f, const Candidate& fish, bool scored, bool useMask, bool followed,
                    const cv::Mat& frame, double timeStamp, bool& flip, HeadCues& cues) const;
            void reverseModel(FishModel& model) const;
            FishEllipse finishFor(int index, std::vector<Pick>& picks, const cv::Mat& frame, double timeStamp,
                    double dt, std::vector<cv::Rect>& keep);
            bool touchesWall(const Candidate& candidate) const;
            void rebuildBounds(int row0, int row1);
            cv::Rect keepRect(const Candidate& fish, const FishModel& model) const;
            void updateBackground(const cv::Mat& frame, double timeStamp, const std::vector<cv::Rect>& places);

            // Pulsed light: the frame to compare (frame, or scaled to the brightness of the
            // background), or nullptr if it is unlit. Sets lastLit_.
            const cv::Mat* litFrame(const cv::Mat& frame);
            bool lastLit_ = true;
            cv::Mat scaledFrame_;
            cv::Rect brightnessBox_;    // inside of the ROI, on the full image
            double bgBrightness_ = 0.0; // mean of the background on the grid of frameBrightness
            // the foreground mask of a frame (step 1 of trackAll()); scale, offset and refine
            // as findCandidates() needs them
            void foreground(const cv::Mat& frame, double& scale, cv::Point& offset, bool& refine);

            // Two fish in one candidate: its pixels shared out between where the two were
            void splitCandidate(const Candidate& candidate, cv::Point2d where0, cv::Point2d where1,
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
