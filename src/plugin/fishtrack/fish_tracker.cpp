#include "fish_tracker.hpp"
#include <opencv2/imgproc/imgproc.hpp>
#include <opencv2/core/ocl.hpp>
#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>

namespace bias
{
    static const double FISH_PI = 3.14159265358979323846;

    // Pulsed light: the brightness of a frame is measured on every this many pixels of
    // every this many rows inside the ROI
    static const int BRIGHTNESS_GRID = 8;
    // A lit frame within this fraction of the background's brightness is not scaled
    static const double BRIGHTNESS_TOLERANCE = 0.02;

    // Head of a fish from its tail (headWeightTail): the tail of a small transparent
    // fish is a long faint line (often below the threshold) behind the part found, the
    // head a short part ahead of it. The contrast is averaged along the axis from
    // TAIL_FROM to TAIL_TO semi-axes from the centre, TAIL_HALF_WIDTH px to each side,
    // at both ends. The difference of the two means is fully counted from TAIL_Z_FULL
    // standard errors. (Measured on 2 adult Danionella seen from above, brighter than
    // the background: the head reaches about 1.2 semi-axes ahead of the centre, the
    // tail about 3 behind it at about 1 gray level.)
    static const double TAIL_FROM = 2.0;
    static const double TAIL_TO = 4.0;
    static const int TAIL_HALF_WIDTH = 2;
    static const double TAIL_Z_FULL = 6.0;
    // iterations of the 2-means split of two fish in one candidate
    static const int SPLIT_ITERATIONS = 10;
    // Several fish, while a fish has no model (see resolveConflicts): what taking a
    // candidate costs it, what one cut by the wall costs more, and what taking none
    // costs. A fish which is followed pays more for losing its candidate (its path
    // costs, about 7 with the default pathMissLikelihood) than a fish without a model
    // saves by taking it: the one which is followed keeps it.
    static const double BOOTSTRAP_TAKE_COST = 1.0;
    static const double BOOTSTRAP_WALL_COST = 0.5;
    static const double BOOTSTRAP_MISS_COST = 2.0;
    // ... and the most its size costs a candidate which may be the brightest part alone
    // of a fish: with BOOTSTRAP_TAKE_COST just less than none
    static const double BOOTSTRAP_PART_COST = 0.9;
    // ... and the most a fish pays for a candidate far from where it was last found:
    // enough to leave a candidate to the fish which is followed there, less than a
    // lost fish pays for staying lost
    static const double RESOLVE_FAR_COST_MAX = 3.0;
    // pathResumeNear: a fish is taken back without the cost of entering for this long
    // after it was last found (s): the frames a faint fish drops out for
    static const double PATH_RESUME_WITHIN = 0.1;
    // ... and only as what is clearly like the fish (its likelihood without the
    // distance): a speck of dirt next to where the fish dropped out has to stay for
    // some frames like anything else which appears
    static const double PATH_RESUME_MIN_LIKELIHOOD = 0.2;
    // fitPosition: the frame of the model is looked for up to this many mask cells from
    // the centre of the candidate (20 of 120 cells: 0.8 semi-axes), and the place found
    // is used if the two profiles correlate at least this much there
    static const int FIT_RANGE_CELLS = 20;
    static const double FIT_MIN_QUALITY = 0.5;
    // headSlowTime: the side of the mass counts fully from this many semi-axes off the
    // centre; before there is a model a frame is learned only once the slow evidence
    // was gathered for this long (s)
    // growThreshold: the most a candidate may grow, in its area
    static const double GROW_MAX_FACTOR = 5.0;
    // headingFilterHz: the low pass of how fast the heading turns (Hz), and from which
    // turn in one frame on the heading is taken as it is (rad): turned to the other end
    static const double HEADING_FILTER_RATE_HZ = 1.0;
    static const double HEADING_FILTER_MAX_TURN = 2.0;
    // saveModels, loadModels
    static const char* const MODEL_FILE_FORMAT = "bias-fishtrack-models";
    static const int MODEL_FILE_VERSION = 1;
    // predictFor: the speed of a fish is the mean of its steps over about this long (s),
    // and it is only known while the fish is found without gaps longer than this (s)
    static const double PREDICT_SPEED_TIME = 0.03;
    static const double PREDICT_SPEED_MAX_GAP = 0.05;
    // stealAfterStill: for how long a candidate has to have kept moving (s)
    static const double STEAL_MIN_MOVING = 1.0;
    // ... how much it has to be like the model of a fish (area, elongation and mask),
    // and the time between two such moves of one fish (s)
    static const double STEAL_MIN_LIKELIHOOD = 0.4;
    static const double STEAL_MIN_INTERVAL = 5.0;
    static const double HEAD_SLOW_MASS_FULL = 0.1;
    static const double HEAD_SLOW_MIN_SECONDS = 0.3;

    // Mean of img on every step-th pixel of every step-th row of box
    static double gridMean(const cv::Mat& img, cv::Rect box, int step)
    {
        double sum = 0.0;
        long count = 0;
        for (int y = box.y; y < box.y + box.height; y += step) {
            const uchar* row = img.ptr<uchar>(y);
            for (int x = box.x; x < box.x + box.width; x += step) {
                sum += row[x];
                count++;
            }
        }
        return count > 0 ? sum / count : 0.0;
    }

    // Without a mask the head is taken from the shape only if the fish is clearly
    // asymmetric along its axis
    static const double MIN_SKEWNESS_FOR_HEAD = 0.15;
    // (mustMoveWithin) what was learned has moved once it has left its place by this many
    // semi-major axes (a tenth of its length). A resting fish drifts and turns by more
    // (54 px in 5 s in the test recording); a ghost stays within the fitting noise (5 px).
    static const double MOVED_SEMI_AXES = 0.2;
    static const int EYES_POSITION_FRAMES = 200; // where the eyes are within the fish: mean over about this many frames
    // below this share of fish-like frames the fish is learned again (relearnAfter)
    static const double RELEARN_FISH_LIKE_SHARE = 0.25;

    // Share of foreground pixels a block needs to count as foreground when a full
    // resolution mask is scaled down (FISH_ALG_OPENCL), in gray levels of 255
    static const int MIN_BLOCK_FOREGROUND = 64;

    // The mask covers this many semi-major axes of the first fish along the fish
    static const double MASK_LENGTH_IN_SEMI_AXES = 5.0; // 3.0 cut off the end of the transparent tail; 4.0 still some
    // of which this many in front of the centre of the ellipse (the head needs less room than the tail)
    static const double MASK_FRONT_IN_SEMI_AXES = 1.5;
    // the centre of the mask behind the centre of the ellipse, in cells
    static const double MASK_SHIFT_CELLS = FishTracker::MASK_WIDTH * (MASK_FRONT_IN_SEMI_AXES / MASK_LENGTH_IN_SEMI_AXES - 0.5);

    // Spread of the area and of the elongation of the fish, as a standard deviation
    // of the logarithm: 0.35 is a factor of about 1.4

    // Head direction: the fish swims head first, which counts if it is faster than
    // this share of the speed scale. The weight is relative to a difference of 1 in
    // the similarity to the mask of the two directions.
    static const double MIN_SPEED_FOR_HEAD = 0.25;
    static const double HEAD_WEIGHT_MOTION = 0.5;
    static const double HEAD_WEIGHT_SHAPE = 0.3;
    // weightByContrast: the head is the end the dark mass lies towards, if it lies
    // this many semi-axes off the centre of all pixels
    static const double HEAD_WEIGHT_DARK = 0.3;
    static const double MIN_DARK_SHIFT_FOR_HEAD = 0.03;
    // Eyes (weightByContrast): spots of at least this share of the largest difference
    // to the background, at least EYE_MIN_AREA pixels, the larger at most this many
    // times the smaller, between these many semi-axes apart, their connecting line at
    // most this share along the axis, and their midpoint this many semi-axes off the
    // centre. Found eyes decide the head with this weight.
    static const double EYE_DARKNESS = 0.6;
    static const double EYE_MIN_AREA = 4.0;
    static const double EYE_MAX_AREA_RATIO = 3.0;
    static const double EYE_MIN_SPACING = 0.1;
    static const double EYE_MAX_SPACING = 0.8;
    static const double EYE_MAX_ALONG = 0.5;
    static const double EYE_MIN_ALONG_OFFSET = 0.2;
    static const double HEAD_WEIGHT_EYES = 1.0;
    // (mustMoveWithin) something that does not move is still the fish if its eyes
    // were found in more than this share of the frames since it was learned
    static const double EYES_SHARE_FOR_FISH = 0.5;
    static const double MIN_HEAD_VOTE = 0.02;
    // the gray-level mask: weight of (similarity keeping theta - similarity turned
    // around) in the head vote, and the frames it needs before it votes
    static const double HEAD_WEIGHT_GRAY = 3.0;
    static const int MIN_GRAY_MASK_FRAMES = 20;
    // a frame is added to the fish masks only if its head direction is this sure
    // (absolute head vote) and it does not turn the fish around against the frame before
    static const double MIN_HEAD_VOTE_FOR_LEARNING = 0.3;
    // the direction of the frame before counts too, if it is this recent (s)
    static const double HEAD_WEIGHT_CONTINUITY = 2.0;
    static const double MAX_GAP_FOR_HEAD_CONTINUITY = 0.1;

    static const char* ALGORITHM_NAMES[N_FISH_TRACK_ALGORITHMS] = { "subsample", "resize_area", "full_res", "opencl" };
    static const char* MODE_NAMES[N_FISH_VS_BG_MODES] = { "fish_darker_than_bg", "fish_brighter_than_bg", "fish_any_difference_bg" };

    std::string fishTrackAlgorithmToString(FishTrackAlgorithm algorithm)
    {
        return ALGORITHM_NAMES[algorithm];
    }

    bool fishTrackAlgorithmFromString(const std::string& name, FishTrackAlgorithm& algorithm)
    {
        for (int i = 0; i < N_FISH_TRACK_ALGORITHMS; i++) {
            if (name == ALGORITHM_NAMES[i]) {
                algorithm = (FishTrackAlgorithm)i;
                return true;
            }
        }
        return false;
    }

    std::string fishVsBgModeToString(FishVsBgMode mode)
    {
        return MODE_NAMES[mode];
    }

    bool fishVsBgModeFromString(const std::string& name, FishVsBgMode& mode)
    {
        for (int i = 0; i < N_FISH_VS_BG_MODES; i++) {
            if (name == MODE_NAMES[i]) {
                mode = (FishVsBgMode)i;
                return true;
            }
        }
        return false;
    }

    static const char* ROI_NAMES[N_FISH_ROI_TYPES] = { "none", "circle", "rectangle", "corners" };

    std::string fishRoiTypeToString(FishRoiType roiType)
    {
        return ROI_NAMES[roiType];
    }

    bool fishRoiTypeFromString(const std::string& name, FishRoiType& roiType)
    {
        for (int i = 0; i < N_FISH_ROI_TYPES; i++) {
            if (name == ROI_NAMES[i]) {
                roiType = (FishRoiType)i;
                return true;
            }
        }
        return false;
    }

    static const char* FISH_TYPE_NAMES[N_FISH_TYPES] = { "larva", "adult", "custom" };

    std::string fishTypeToString(FishType fishType)
    {
        return FISH_TYPE_NAMES[fishType];
    }

    bool fishTypeFromString(const std::string& name, FishType& fishType)
    {
        for (int i = 0; i < N_FISH_TYPES; i++) {
            if (name == FISH_TYPE_NAMES[i]) {
                fishType = (FishType)i;
                return true;
            }
        }
        return false;
    }

    static const char* POSITION_POINT_NAMES[N_FISH_POSITION_POINTS] = { "eyes", "center", "head", "body" };

    std::string fishPositionPointToString(FishPositionPoint point)
    {
        return POSITION_POINT_NAMES[point];
    }

    bool fishPositionPointFromString(const std::string& name, FishPositionPoint& point)
    {
        for (int i = 0; i < N_FISH_POSITION_POINTS; i++) {
            if (name == POSITION_POINT_NAMES[i]) {
                point = (FishPositionPoint)i;
                return true;
            }
        }
        return false;
    }

    void applyFishType(FishType fishType, FishTrackParams& params)
    {
        params.fishType = fishType;
        if (fishType == FISH_TYPE_CUSTOM) {
            return;
        }
        // a larva: the defaults of FishTrackParams
        const FishTrackParams larva;
        params.headWeightOutline = larva.headWeightOutline;
        params.headWeightFeatures = larva.headWeightFeatures;
        params.headWeightModel = larva.headWeightModel;
        params.headModelVoteFull = larva.headModelVoteFull;
        params.headWeightEyes = larva.headWeightEyes;
        params.headWeightMass = larva.headWeightMass;
        params.headWeightShape = larva.headWeightShape;
        params.headWeightMotion = larva.headWeightMotion;
        params.headWeightContinuity = larva.headWeightContinuity;
        params.headWeightTail = larva.headWeightTail;
        params.headMotionWindow = larva.headMotionWindow;
        params.headMotionMinMove = larva.headMotionMinMove;
        params.headFlipTime = larva.headFlipTime;
        params.headFlipStillTime = larva.headFlipStillTime;
        params.headSlowMotion = larva.headSlowMotion;
        params.headMinElongation = larva.headMinElongation;
        params.headFlipThreshold = larva.headFlipThreshold;
        params.headSlowTime = larva.headSlowTime;
        params.headSlowTail = larva.headSlowTail;
        params.headSlowMass = larva.headSlowMass;
        params.headSlowReverse = larva.headSlowReverse;
        params.minHeadVoteForLearning = larva.minHeadVoteForLearning;
        params.learnNeedsHeadAtStart = larva.learnNeedsHeadAtStart;
        params.positionPoint = larva.positionPoint;
        params.headingFilterHz = larva.headingFilterHz;
        params.headingFilterBeta = larva.headingFilterBeta;
        params.fitPosition = larva.fitPosition;
        params.fadeRestingFish = larva.fadeRestingFish;
        params.speedScale = larva.speedScale;
        params.lostAfter = larva.lostAfter;
        params.mustMoveWithin = larva.mustMoveWithin;
        params.moveToAcquireAfter = larva.moveToAcquireAfter;
        params.pickedUpMustMove = larva.pickedUpMustMove;
        params.minFollowFishLikelihood = larva.minFollowFishLikelihood;
        params.relearnAfter = larva.relearnAfter;
        params.reflectionDistance = larva.reflectionDistance;
        params.bootstrapMinElongation = larva.bootstrapMinElongation;
        params.likelihoodFromContrast = larva.likelihoodFromContrast;
        params.growThreshold = larva.growThreshold;
        params.likelihoodFromPeak = larva.likelihoodFromPeak;
        params.minPeak = larva.minPeak;
        params.staticSpotsBlock = larva.staticSpotsBlock;
        params.shapeSigma = larva.shapeSigma;
        params.pathResumeNear = larva.pathResumeNear;
        params.bgKeepLost = larva.bgKeepLost;
        params.bgKeepFollowsLight = larva.bgKeepFollowsLight;
        params.stealAfterStill = larva.stealAfterStill;
        if (fishType == FISH_TYPE_ADULT) {
            // Adult Danionella seen from above, brighter than the background. No eyes to
            // go by: the head is told by the faint tail, by both masks together and by
            // the way the fish swims, and it turns to the other end only once the votes
            // for that persist.
            params.headWeightOutline = 0.0;
            params.headWeightFeatures = 0.0;
            params.headWeightModel = 2.0;
            params.headWeightEyes = 0.0;
            params.headWeightShape = 0.0;
            // The way it swims is the surest cue (right in 98 to 99% of the frames in
            // which it is seen, also in dim light, where the model was right in 64 to
            // 100% of them): it outweighs the model.
            params.headWeightMotion = 3.0;
            params.headMotionWindow = 0.1;
            params.headWeightContinuity = 0.0;
            // The faint tail is right in two frames of three only, and the bright mass
            // lies towards the tail in four of five (the swim bladder): they count
            // little in a single frame and are averaged over 2 s (headSlowTime).
            // Measured on 19 recordings where the fish swim fast; with 1 s and a
            // threshold of 0.15 the fish were turned round too often.
            params.headWeightTail = 0.5;
            params.headWeightMass = -0.5;
            params.headSlowTime = 2.0;
            params.headSlowTail = 1.0;
            params.headSlowMass = -1.0;
            params.headSlowReverse = 0.3;
            params.headSlowMotion = 4.0;
            params.headFlipTime = 0.1;
            // while it is not seen to swim, the other cues have to speak against its
            // heading for about a second: it does not turn round on the spot
            params.headFlipStillTime = 1.0;
            // In dim light the body can be darker than the background while its
            // brightest part (the ring) is brighter: the blob is then that part alone,
            // nearly round (a quarter of the frames of a recording at night), and its
            // axis is noise.
            params.headMinElongation = 1.25;
            params.minHeadVoteForLearning = 0.5;
            params.learnNeedsHeadAtStart = true;
            // its faint rear comes and goes above the threshold: the place of the fish
            // is taken from its bright features, and the middle of its model laid there
            // is reported. The head end (headX, headY of the result) is 25 px ahead of
            // it and swings with the heading: in the 19 recordings it was off the line
            // between its neighbours by more than 3 px in 1,499 frames, the middle in 459.
            params.fitPosition = true;
            params.positionPoint = FISH_POSITION_BODY;
            // The axis of the blob wobbles by a few degrees from frame to frame, and the
            // head end is 25 px from the middle of the fish: the heading reported is
            // smoothed. 20 Hz while the fish holds its heading (10 Hz was no steadier),
            // rising with the speed of a turn.
            params.headingFilterHz = 20.0;
            params.headingFilterBeta = 3.0;
            params.fadeRestingFish = false;
            // they swim up to 30 pixels per frame at 150 frames per second
            params.speedScale = 2000.0;
            params.lostAfter = 1.0;
            // an adult rests for long and shows no eyes: the rules which take what
            // does not move for something else are off
            params.mustMoveWithin = 0.0;
            params.moveToAcquireAfter = 0.0;
            params.pickedUpMustMove = false;
            params.relearnAfter = 0.0;
            // two fish swim side by side: one of them is not a mirror image of the other
            params.reflectionDistance = 0.0;
            // the body found is short and nearly round where its rear is faint
            params.bootstrapMinElongation = 0.0;
            // a faint fish is missed for single frames: it is taken back at once where
            // it can have swum to, not a frame late
            params.pathResumeNear = true;
            // a fish which rests and is lost keeps its background for a minute, and the
            // places kept follow the light
            params.bgKeepLost = 60.0;
            params.bgKeepFollowsLight = true;
            // a fish which has not moved for 2 s gives way to something of the size of a
            // fish which keeps moving and is no fish yet
            params.stealAfterStill = 2.0;
            // a faint fish is hardly above the threshold: its contrast says nothing
            // about whether it is the fish
            params.likelihoodFromContrast = false;
            // ... and only its brightest parts pass the threshold: the candidates are
            // grown into what passes 0.4 times the threshold around them
            params.growThreshold = 0.4;
            // What tells a fish from dirt is its bright ring: the strongest part of a
            // fish is 2 to 14 times the threshold (1.7 at its faintest), that of a speck
            // or a smudge below 1.6 to 1.9 in 99 of 100 (measured on four recordings). It counts instead of the mean contrast, a
            // thing without it is not learned as a fish, and what is followed is
            // dropped once it is unlike the fish for some seconds, its place with it.
            params.likelihoodFromPeak = true;
            params.minPeak = 1.5;
            params.minFollowFishLikelihood = 0.2;
            params.staticSpotsBlock = true;
            // the body found is nearly round where only the ring shows
            params.shapeSigma = 0.7;
        }
    }

    // The background is updated in this many bands, one per frame
    static const int N_BACKGROUND_BANDS = 64;

    // Images a frame is compared with: a pixel is foreground if it is below lower or
    // above upper. threshold is the difference a pixel needs. outside is 255 where
    // nothing is to be found (outside of the ROI), or empty. The three results have
    // to be allocated with the size of bg.
    static void makeBounds(const cv::Mat& bg, const FishTrackParams& params, const cv::Mat& outside,
            const cv::Mat& edge, const cv::Mat& bgLow, const cv::Mat& bgHigh,
            cv::Mat lower, cv::Mat upper, cv::Mat threshold)
    {
        bg.convertTo(threshold, CV_8U, std::max(0.0, params.relativeThreshold));
        cv::max(threshold, cv::Scalar(std::max(1, params.backgroundThreshold)), threshold);
        if (!edge.empty()) {
            cv::max(threshold, edge, threshold);
        }
        // saturating: a bound of 0 or 255 can never be passed
        cv::subtract(bgLow.empty() ? bg : bgLow, threshold, lower);
        cv::add(bgHigh.empty() ? bg : bgHigh, threshold, upper);
        if (params.fishVsBgMode == FISH_DARKER_THAN_BG) {
            upper.setTo(255);
        }
        if (params.fishVsBgMode == FISH_BRIGHTER_THAN_BG) {
            lower.setTo(0);
        }
        if (!outside.empty()) {
            lower.setTo(0, outside);
            upper.setTo(255, outside);
        }
    }

    std::vector<cv::Point2d> fishRoiPolygon(const FishTrackParams& params, bool inset)
    {
        std::vector<cv::Point2d> points = params.roiCorners;
        const size_t n = points.size();
        if (n < 3) {
            return std::vector<cv::Point2d>();
        }
        cv::Point2d centre(0.0, 0.0);
        for (const cv::Point2d& p : points) {
            centre += p;
        }
        centre *= 1.0 / n;
        std::sort(points.begin(), points.end(), [&](const cv::Point2d& a, const cv::Point2d& b) {
            return std::atan2(a.y - centre.y, a.x - centre.x) < std::atan2(b.y - centre.y, b.x - centre.x);
        });
        if (!inset || params.roiInset <= 0.0) {
            return points;
        }
        std::vector<cv::Point2d> moved(n);
        for (size_t i = 0; i < n; i++) {
            // the sides which meet at this corner: from the corner before, to the corner after
            const cv::Point2d a = points[(i + n - 1) % n], b = points[i], next = points[(i + 1) % n];
            cv::Point2d d1 = b - a, d2 = next - b;
            const double l1 = std::hypot(d1.x, d1.y), l2 = std::hypot(d2.x, d2.y);
            if (l1 < 1e-9 || l2 < 1e-9) {
                return std::vector<cv::Point2d>(); // two corners at the same place
            }
            d1 *= 1.0 / l1;
            d2 *= 1.0 / l2;
            // across each side, towards the inside
            cv::Point2d n1(-d1.y, d1.x), n2(-d2.y, d2.x);
            if (n1.dot(centre - a) < 0.0) n1 = -n1;
            if (n2.dot(centre - b) < 0.0) n2 = -n2;
            const cv::Point2d p1 = a + n1 * params.roiInset, p2 = b + n2 * params.roiInset;
            const double cross = d1.x * d2.y - d1.y * d2.x;
            if (std::abs(cross) < 1e-9) {
                moved[i] = b + n1 * params.roiInset; // the two sides are one line
                continue;
            }
            const double t = ((p2.x - p1.x) * d2.y - (p2.y - p1.y) * d2.x) / cross;
            moved[i] = p1 + d1 * t;
        }
        return moved;
    }

    // 255 outside of the ROI, empty without a ROI
    static cv::Mat makeRoiOutside(cv::Size size, const FishTrackParams& params)
    {
        cv::Mat outside;
        if (params.roiType == FISH_ROI_NONE) {
            return outside;
        }
        outside = cv::Mat(size, CV_8U, cv::Scalar(255));
        if (params.roiType == FISH_ROI_CIRCLE) {
            cv::circle(outside, cv::Point(cvRound(params.roiCenterX), cvRound(params.roiCenterY)),
                    std::max(0, cvRound(params.roiRadius)), cv::Scalar(0), -1);
        }
        else if (params.roiType == FISH_ROI_CORNERS) {
            const std::vector<cv::Point2d> polygon = fishRoiPolygon(params, false);
            if (polygon.size() < 3) {
                return cv::Mat(); // no area yet: the whole image
            }
            std::vector<std::vector<cv::Point>> filled(1);
            for (const cv::Point2d& p : polygon) {
                filled[0].push_back(cv::Point(cvRound(p.x), cvRound(p.y)));
            }
            cv::fillPoly(outside, filled, cv::Scalar(0));
        }
        else {
            cv::Rect rect(cvRound(params.roiLeft), cvRound(params.roiTop),
                    std::max(0, cvRound(params.roiWidth)), std::max(0, cvRound(params.roiHeight)));
            rect &= cv::Rect(0, 0, size.width, size.height);
            if (rect.area() > 0) {
                outside(rect).setTo(0);
            }
        }
        // the border moved inwards: the outside grows by roiInset
        const int inset = cvRound(params.roiInset);
        if (inset > 0) {
            cv::dilate(outside, outside, cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(2 * inset + 1, 2 * inset + 1)));
        }
        return outside;
    }

    FishTracker::FishTracker()
    {
        ready_ = false;
        maskScale_ = 1;
        openCLFallback_ = false;
        bandRows_ = 1;
        nextBand_ = 0;
        reset();
    }

    void FishTracker::setBackground(const cv::Mat& bgImage, const FishTrackParams& params)
    {
        ready_ = false;
        params_ = params;
        params_.downsampleFactor = std::max(1, params.downsampleFactor);
        params_.maxCandidates = std::max(1, params.maxCandidates);
        params_.maskAdaptFrames = std::max(1, params.maskAdaptFrames);
        if (bgImage.empty() || bgImage.type() != CV_8UC1) {
            return;
        }
        int n = params_.downsampleFactor;
        if (bgImage.cols / n < 1 || bgImage.rows / n < 1) {
            return;
        }
        imageSize_ = bgImage.size();
        bgFull_ = bgImage.clone(); // it is changed as the background follows the scene
        bgFull_.convertTo(bg16_, CV_16U, 256.0);
        roiOutside_ = makeRoiOutside(imageSize_, params_);
        roiPolygon_.clear();
        if (params_.roiType == FISH_ROI_CORNERS) {
            for (const cv::Point2d& p : fishRoiPolygon(params_, true)) {
                roiPolygon_.push_back(cv::Point2f((float)p.x, (float)p.y));
            }
        }
        cv::Size smallSize(bgImage.cols / n, bgImage.rows / n);
        roiOutsideSmall_ = cv::Mat();
        if (!roiOutside_.empty()) {
            cv::resize(roiOutside_(cv::Rect(0, 0, smallSize.width * n, smallSize.height * n)), roiOutsideSmall_,
                    smallSize, 0, 0, cv::INTER_NEAREST);
        }
        thresholdFull_.create(imageSize_, CV_8U);
        edgeFull_.create(imageSize_, CV_8U);
        lowerFull_.create(imageSize_, CV_8U);
        upperFull_.create(imageSize_, CV_8U);
        lowerSmall_.create(smallSize, CV_8U);
        upperSmall_.create(smallSize, CV_8U);
        rebuildBounds(0, imageSize_.height);

        // bands of whole rows of the reduced image
        bandRows_ = ((imageSize_.height / N_BACKGROUND_BANDS) / n + 1) * n;
        int nBands = (imageSize_.height + bandRows_ - 1) / bandRows_;
        bandTime_.assign(nBands, -1.0);
        nextBand_ = 0;

        // where the brightness of a frame is measured (pulsed light): inside the ROI
        cv::Rect all(0, 0, imageSize_.width, imageSize_.height);
        brightnessBox_ = all;
        if (params_.roiType == FISH_ROI_CIRCLE && params_.roiRadius > 0.0) {
            int r = cvRound(params_.roiRadius / std::sqrt(2.0)); // the square inside the circle
            brightnessBox_ = cv::Rect(cvRound(params_.roiCenterX) - r, cvRound(params_.roiCenterY) - r, 2 * r, 2 * r) & all;
        }
        else if (params_.roiType == FISH_ROI_RECTANGLE && params_.roiWidth > 0.0 && params_.roiHeight > 0.0) {
            brightnessBox_ = cv::Rect(cvRound(params_.roiLeft), cvRound(params_.roiTop),
                    cvRound(params_.roiWidth), cvRound(params_.roiHeight)) & all;
        }
        else if (params_.roiType == FISH_ROI_CORNERS && params_.roiCorners.size() >= 3) {
            // the middle two thirds of the box around the corners
            double x0 = params_.roiCorners[0].x, x1 = x0, y0 = params_.roiCorners[0].y, y1 = y0;
            for (const cv::Point2d& p : params_.roiCorners) {
                x0 = std::min(x0, p.x); x1 = std::max(x1, p.x);
                y0 = std::min(y0, p.y); y1 = std::max(y1, p.y);
            }
            brightnessBox_ = cv::Rect(cvRound(x0 + (x1 - x0) / 6.0), cvRound(y0 + (y1 - y0) / 6.0),
                    cvRound((x1 - x0) * 2.0 / 3.0), cvRound((y1 - y0) * 2.0 / 3.0)) & all;
        }
        if (brightnessBox_.area() == 0) {
            brightnessBox_ = all;
        }
        bgBrightness_ = gridMean(bgFull_, brightnessBox_, BRIGHTNESS_GRID);

        // uploaded by the thread that tracks, with the first frame
        lowerGpu_ = cv::UMat();
        upperGpu_ = cv::UMat();
        openCLFallback_ = false;
        ready_ = true;
    }

    double FishTracker::frameBrightness(const cv::Mat& frame) const
    {
        if (!ready_ || frame.size() != imageSize_ || frame.type() != CV_8UC1 || bgBrightness_ <= 0.0) {
            return 1.0;
        }
        return gridMean(frame, brightnessBox_, BRIGHTNESS_GRID) / bgBrightness_;
    }

    bool FishTracker::isLit(const cv::Mat& frame) const
    {
        return params_.minLitFraction <= 0.0 || frameBrightness(frame) >= params_.minLitFraction;
    }

    const cv::Mat* FishTracker::litFrame(const cv::Mat& frame)
    {
        lastLit_ = true;
        if (params_.minLitFraction <= 0.0) {
            return &frame;
        }
        double brightness = frameBrightness(frame);
        if (brightness < params_.minLitFraction) {
            lastLit_ = false;
            return nullptr;
        }
        if (std::abs(brightness - 1.0) <= BRIGHTNESS_TOLERANCE) {
            return &frame;
        }
        // light that was on for only part of the exposure: as bright as the background
        frame.convertTo(scaledFrame_, CV_8U, 1.0 / brightness);
        return &scaledFrame_;
    }

    // Images the frames are compared with, for rows row0 to row1 - 1 of the
    // background. row0 is a multiple of the reduction factor.
    void FishTracker::rebuildBounds(int row0, int row1)
    {
        const int n = params_.downsampleFactor;
        row1 = std::min(row1, imageSize_.height);
        cv::Range rows(row0, row1);
        cv::Mat outside = roiOutside_.empty() ? cv::Mat() : roiOutside_.rowRange(rows);
        cv::Mat edge;
        if (params_.edgeThreshold > 0.0) {
            // gradient of the smoothed background, with a margin for the filters
            const int margin = 4;
            int r0 = std::max(0, row0 - margin);
            int r1 = std::min(imageSize_.height, row1 + margin);
            cv::Mat smooth, dx, dy, magnitude;
            cv::GaussianBlur(bgFull_.rowRange(r0, r1), smooth, cv::Size(5, 5), 1.0);
            cv::Sobel(smooth, dx, CV_32F, 1, 0, 3, 1.0 / 8.0);
            cv::Sobel(smooth, dy, CV_32F, 0, 1, 3, 1.0 / 8.0);
            cv::magnitude(dx, dy, magnitude);
            // the largest gradient nearby: the edge moves by a few pixels
            cv::dilate(magnitude, magnitude, cv::getStructuringElement(cv::MORPH_RECT, cv::Size(5, 5)));
            magnitude.rowRange(row0 - r0, row1 - r0).convertTo(edgeFull_.rowRange(rows), CV_8U, params_.edgeThreshold);
            edge = edgeFull_.rowRange(rows);
        }
        cv::Mat bgLow, bgHigh;
        if (params_.shiftTolerance > 0) {
            // an edge of the background which moves by up to shiftTolerance pixels stays
            // between the darkest and the brightest background pixel nearby
            const int r = params_.shiftTolerance;
            int r0 = std::max(0, row0 - r);
            int r1 = std::min(imageSize_.height, row1 + r);
            cv::Mat kernel = cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(2 * r + 1, 2 * r + 1));
            cv::Mat low, high;
            cv::erode(bgFull_.rowRange(r0, r1), low, kernel);
            cv::dilate(bgFull_.rowRange(r0, r1), high, kernel);
            bgLow = low.rowRange(row0 - r0, row1 - r0);
            bgHigh = high.rowRange(row0 - r0, row1 - r0);
        }
        makeBounds(bgFull_.rowRange(rows), params_, outside, edge, bgLow, bgHigh,
                lowerFull_.rowRange(rows), upperFull_.rowRange(rows), thresholdFull_.rowRange(rows));

        cv::Size smallSize = lowerSmall_.size();
        int smallRow0 = row0 / n;
        int smallRow1 = std::min(row1 / n, smallSize.height);
        if (smallRow1 <= smallRow0) {
            return;
        }
        if (params_.algorithm == FISH_ALG_RESIZE_AREA) {
            cv::Mat bgSmall, thresholdSmall(smallRow1 - smallRow0, smallSize.width, CV_8U);
            cv::Rect region(0, smallRow0 * n, smallSize.width * n, (smallRow1 - smallRow0) * n);
            cv::resize(bgFull_(region), bgSmall, cv::Size(smallSize.width, smallRow1 - smallRow0), 0, 0, cv::INTER_AREA);
            cv::Range smallRows(smallRow0, smallRow1);
            cv::Mat outsideSmall = roiOutsideSmall_.empty() ? cv::Mat() : roiOutsideSmall_.rowRange(smallRows);
            cv::Mat edgeSmall;
            if (!edge.empty()) {
                cv::resize(edgeFull_(region), edgeSmall, bgSmall.size(), 0, 0, cv::INTER_AREA);
            }
            makeBounds(bgSmall, params_, outsideSmall, edgeSmall, cv::Mat(), cv::Mat(),
                    lowerSmall_.rowRange(smallRows), upperSmall_.rowRange(smallRows), thresholdSmall);
        }
        else {
            // the same pixels as compareSmall takes from the frame
            int offset = n / 2;
            for (int y = smallRow0; y < smallRow1; y++) {
                const uchar* lowerRow = lowerFull_.ptr<uchar>(y * n + offset);
                const uchar* upperRow = upperFull_.ptr<uchar>(y * n + offset);
                uchar* lowerSmallRow = lowerSmall_.ptr<uchar>(y);
                uchar* upperSmallRow = upperSmall_.ptr<uchar>(y);
                for (int x = 0; x < smallSize.width; x++) {
                    lowerSmallRow[x] = lowerRow[x * n + offset];
                    upperSmallRow[x] = upperRow[x * n + offset];
                }
            }
        }
    }

    // Let the background follow the scene: each frame one band of rows is blended
    // towards the frame, so that what does not move fades into the background within
    // about bgFadeTime. The fish is left out. Blending is done at 16 bit, a step is
    // far less than a gray level.
    // The place of a fish which keeps its background while the rest follows the scene.
    // Where a fish keeps its background for as long as it is found (not
    // fadeRestingFish), the place is as long as the masks of its model: the faint parts
    // of a resting fish beyond the blob found would otherwise fade into the
    // background, and the blob found would shrink with them.
    cv::Rect FishTracker::keepRect(const Candidate& fish, const FishModel& model) const
    {
        int pad = std::max(16, cvRound(0.5 * fish.ellipse.a));
        if (!params_.fadeRestingFish && model.outlineFrames >= MASK_BOOTSTRAP_FRAMES) {
            pad = std::max(pad, cvRound(0.5 * MASK_WIDTH * model.cellSize));
        }
        return cv::Rect(cvRound(fish.originX) - pad, cvRound(fish.originY) - pad,
                cvRound(fish.blob.cols * fish.scale) + 2 * pad, cvRound(fish.blob.rows * fish.scale) + 2 * pad);
    }

    void FishTracker::updateBackground(const cv::Mat& frame, double timeStamp, const std::vector<cv::Rect>& places)
    {
        if (params_.bgFadeTime <= 0.0 || bandTime_.empty()) {
            return;
        }
        int band = nextBand_;
        nextBand_ = (nextBand_ + 1) % (int)bandTime_.size();
        double lastTime = bandTime_[band];
        bandTime_[band] = timeStamp;
        if (lastTime < 0.0 || timeStamp <= lastTime) {
            return;
        }
        double alpha = 1.0 - std::exp(-(timeStamp - lastTime) / params_.bgFadeTime);
        int row0 = band * bandRows_;
        int row1 = std::min(row0 + bandRows_, imageSize_.height);
        cv::Rect bandRect(0, row0, imageSize_.width, row1 - row0);

        // the parts of the band where the fish are keep their background
        std::vector<cv::Rect> fishRects;
        std::vector<cv::Mat> fishBackgrounds;
        for (cv::Rect fishRect : places) {
            fishRect &= bandRect;
            if (fishRect.area() > 0) {
                fishRects.push_back(fishRect);
                fishBackgrounds.push_back(bg16_(fishRect).clone());
            }
        }
        cv::Mat frame16;
        frame(bandRect).convertTo(frame16, CV_16U, 256.0);
        cv::Mat band16 = bg16_(bandRect);
        // bgKeepFollowsLight: how much brighter or darker the band gets outside of the
        // places kept; these are scaled by as much, so that they follow the light
        double light = 1.0;
        cv::Mat elsewhere;
        if (params_.bgKeepFollowsLight && !fishRects.empty()) {
            elsewhere = cv::Mat(bandRect.size(), CV_8U, cv::Scalar(255));
            for (const cv::Rect& r : fishRects) {
                elsewhere(cv::Rect(r.x - bandRect.x, r.y - bandRect.y, r.width, r.height)).setTo(0);
            }
            light = cv::mean(band16, elsewhere)[0];
        }
        cv::addWeighted(band16, 1.0 - alpha, frame16, alpha, 0.0, band16);
        if (!elsewhere.empty()) {
            light = light > 0.0 ? cv::mean(band16, elsewhere)[0] / light : 1.0;
        }
        for (size_t i = 0; i < fishRects.size(); i++) {
            if (light != 1.0) {
                fishBackgrounds[i].convertTo(fishBackgrounds[i], CV_16U, light);
            }
            fishBackgrounds[i].copyTo(bg16_(fishRects[i]));
        }
        band16.convertTo(bgFull_(bandRect), CV_8U, 1.0 / 256.0);
        rebuildBounds(row0, row1);
        if (band == (int)bandTime_.size() - 1) {
            // the copy on the GPU is stale, upload it again with the next frame
            lowerGpu_ = cv::UMat();
            upperGpu_ = cv::UMat();
            // and the brightness the frames are compared with (pulsed light) follows
            bgBrightness_ = gridMean(bgFull_, brightnessBox_, BRIGHTNESS_GRID);
        }
    }

    const cv::Mat& FishTracker::getBackground() const
    {
        return bgFull_;
    }

    bool FishTracker::isReady() const
    {
        return ready_;
    }

    cv::Size FishTracker::getImageSize() const
    {
        return imageSize_;
    }

    const FishTrackParams& FishTracker::getParams() const
    {
        return params_;
    }

    void FishTracker::reset()
    {
        fish_.assign(std::max(1, params_.numFish), FishTrack());
        tracklets_.clear();
        haveTrackTime_ = false;
        lastTrackTime_ = 0.0;
        relearnCount_ = 0;
        stealCount_ = 0;
        loadedModelsDropped_ = 0;
        staticSpots_.clear();
        lastLit_ = true;
    }

    // Everything learned about a fish, and where it was: it is learned again
    void FishTracker::forgetFish(FishTrack& f) const
    {
        f.model = FishModel();
        f.havePrev = false;
        f.prevX = f.prevY = f.prevTheta = f.prevTime = f.prevA = 0.0;
        f.haveFound = false;
        f.lastFoundTime = 0.0;
        f.pickedUp = false;
        f.lost = false;
        f.pathStates.clear();
        f.pathInit = false;
        f.pathMissCost = 0.0;
        f.pathTime = 0.0;
        f.fishLikeShare = 1.0;
        f.sinceLearnedTime = 0.0;
        f.learnedX = f.learnedY = 0.0;
        f.movedSinceLearned = false;
        f.stillSinceTime = 0.0;
        f.framesSinceLearned = f.eyeFramesSinceLearned = 0;
        f.history.clear();
        f.flipEvidence = 0.0;
        f.haveHeadOffset = false;
        f.headOffset = 0.0;
        f.slowEvidence = 0.0;
        f.slowSeconds = 0.0;
        f.haveKeepRect = false;
        f.haveRest = false;
        f.haveLastResult = false;
        f.haveSpeed = false;
        f.axislessHistory.clear();
        f.haveSmoothTheta = false;
    }

    // In a place where something was learned which did not move, while the
    // background there may still show what is no longer there
    bool FishTracker::inStaticSpot(const Candidate& candidate, double timeStamp)
    {
        double keep = 2.0 * params_.bgFadeTime;
        staticSpots_.erase(std::remove_if(staticSpots_.begin(), staticSpots_.end(), [&](const StaticSpot& s) {
            return keep > 0.0 && timeStamp - s.time > keep;
        }), staticSpots_.end());
        for (const StaticSpot& s : staticSpots_) {
            if (std::hypot(candidate.ellipse.x - s.x, candidate.ellipse.y - s.y) < s.radius) return true;
        }
        return false;
    }

    // While the fish is learned: only blobs of the size and shape of a fish
    // A candidate which may be the brightest part alone of a fish (headMinElongation):
    // a round blob bright enough to be taken for a fish before there is a model
    // (minPeak), not cut by the border of the ROI (the glare of the water's edge is
    // round and bright in places too).
    bool FishTracker::brightestPartAlone(const Candidate& candidate) const
    {
        const FishEllipse& e = candidate.ellipse;
        return params_.headMinElongation > 0.0 && params_.minPeak > 0.0 && candidate.scale == 1.0
                && e.a < params_.headMinElongation * std::max(1e-6, e.b) && e.peak >= params_.minPeak
                && !touchesWall(candidate);
    }

    bool FishTracker::fishLikeForBootstrap(const Candidate& candidate) const
    {
        const FishEllipse& e = candidate.ellipse;
        if (params_.bootstrapMinArea > 0.0 && e.area < params_.bootstrapMinArea) return false;
        if (params_.bootstrapMaxArea > 0.0 && e.area > params_.bootstrapMaxArea) return false;
        if (params_.bootstrapMinElongation > 0.0 && e.a < params_.bootstrapMinElongation * std::max(0.5, e.b)) return false;
        return true;
    }

    const cv::Mat& FishTracker::getMask() const
    {
        return mask_;
    }

    int FishTracker::getMaskScale() const
    {
        return maskScale_;
    }

    const cv::Mat& FishTracker::getFishMask() const
    {
        return getFishOutline(0);
    }

    int FishTracker::getFishMaskFrames() const
    {
        return getFishModelFrames(0);
    }

    cv::Mat FishTracker::cropLikeFishMask(const cv::Mat& frame, const FishEllipse& fish, cv::Size outSize, int index) const
    {
        if (frame.empty() || outSize.width <= 0 || outSize.height <= 0) {
            return cv::Mat();
        }
        cv::Mat out;
        cv::warpAffine(frame, out, cv::Mat(cropLikeFishMaskTransform(fish, outSize, index)), outSize,
                cv::INTER_LINEAR | cv::WARP_INVERSE_MAP, cv::BORDER_CONSTANT, cv::Scalar(0));
        return out;
    }

    cv::Matx23d FishTracker::cropLikeFishMaskTransform(const FishEllipse& fish, cv::Size outSize, int index) const
    {
        // the cells of the mask; before it is learned, as they will be for this fish
        const FishModel& model = getModel(index);
        double cell = model.outlineFrames > 0 ? model.cellSize
                : std::max(0.25, MASK_LENGTH_IN_SEMI_AXES * fish.a / MASK_WIDTH);
        double zx = (double)outSize.width / MASK_WIDTH;
        double zy = (double)outSize.height / MASK_HEIGHT;
        double c = std::cos(fish.theta), s = std::sin(fish.theta);
        // output pixel (i, j) is cell u = (i + 0.5) / zx, v = (j + 0.5) / zy; see the mask sampling
        double au = cell / zx, av = cell / zy;
        double along0 = (0.5 / zx - MASK_WIDTH / 2.0 + MASK_SHIFT_CELLS) * cell;
        double across0 = (0.5 / zy - MASK_HEIGHT / 2.0) * cell;
        // around the centre of the ellipse (x, y of a tracked fish is between its eyes)
        const double cx = (fish.centerX != 0.0 || fish.centerY != 0.0) ? fish.centerX : fish.x;
        const double cy = (fish.centerX != 0.0 || fish.centerY != 0.0) ? fish.centerY : fish.y;
        return cv::Matx23d(au * c, -av * s, cx + along0 * c - across0 * s,
                           au * s,  av * c, cy + along0 * s + across0 * c);
    }

    bool FishTracker::usedOpenCLFallback() const
    {
        return openCLFallback_;
    }

    // mask(y,x) = foreground at pixel (y*step + step/2, x*step + step/2) of the frame.
    // Only these pixels of the frame are read.
    void FishTracker::compareSmall(const cv::Mat& frame, const cv::Mat& lower, const cv::Mat& upper,
            int step, cv::Mat& mask) const
    {
        mask.create(lower.size(), CV_8U);
        const int offset = step / 2;
        const bool useLower = params_.fishVsBgMode != FISH_BRIGHTER_THAN_BG;
        const bool useUpper = params_.fishVsBgMode != FISH_DARKER_THAN_BG;
        cv::parallel_for_(cv::Range(0, mask.rows), [&](const cv::Range& range) {
            for (int y = range.start; y < range.end; y++) {
                const uchar* src = frame.ptr<uchar>(y * step + offset) + offset;
                const uchar* lo = lower.ptr<uchar>(y);
                const uchar* up = upper.ptr<uchar>(y);
                uchar* dst = mask.ptr<uchar>(y);
                const int cols = mask.cols;
                if (useLower && useUpper) {
                    for (int x = 0; x < cols; x++) {
                        uchar v = src[x * step];
                        dst[x] = (v < lo[x] || v > up[x]) ? 255 : 0;
                    }
                }
                else if (useLower) {
                    for (int x = 0; x < cols; x++) {
                        dst[x] = (src[x * step] < lo[x]) ? 255 : 0;
                    }
                }
                else {
                    for (int x = 0; x < cols; x++) {
                        dst[x] = (src[x * step] > up[x]) ? 255 : 0;
                    }
                }
            }
        });
    }

    // Foreground of a full resolution image or part of it, with OpenCV functions
    static void compareFull(const cv::Mat& frame, const cv::Mat& lower, const cv::Mat& upper,
            FishVsBgMode mode, cv::Mat& mask)
    {
        if (mode == FISH_DARKER_THAN_BG) {
            cv::compare(frame, lower, mask, cv::CMP_LT);
        }
        else if (mode == FISH_BRIGHTER_THAN_BG) {
            cv::compare(frame, upper, mask, cv::CMP_GT);
        }
        else {
            cv::Mat above;
            cv::compare(frame, lower, mask, cv::CMP_LT);
            cv::compare(frame, upper, above, cv::CMP_GT);
            cv::bitwise_or(mask, above, mask);
        }
    }

    // Compare the whole frame on the GPU and scale the mask down there, so that only
    // the small mask comes back. Returns false if OpenCL can not be used.
    bool FishTracker::compareOpenCL(const cv::Mat& frame, cv::Mat& mask)
    {
        try {
            if (!cv::ocl::haveOpenCL()) {
                return false;
            }
            cv::ocl::setUseOpenCL(true);
            if (lowerGpu_.empty()) {
                lowerFull_.copyTo(lowerGpu_);
                upperFull_.copyTo(upperGpu_);
            }
            cv::UMat frameGpu, maskGpu, smallGpu;
            frame.copyTo(frameGpu);
            if (params_.fishVsBgMode == FISH_DARKER_THAN_BG) {
                cv::compare(frameGpu, lowerGpu_, maskGpu, cv::CMP_LT);
            }
            else if (params_.fishVsBgMode == FISH_BRIGHTER_THAN_BG) {
                cv::compare(frameGpu, upperGpu_, maskGpu, cv::CMP_GT);
            }
            else {
                cv::UMat above;
                cv::compare(frameGpu, lowerGpu_, maskGpu, cv::CMP_LT);
                cv::compare(frameGpu, upperGpu_, above, cv::CMP_GT);
                cv::bitwise_or(maskGpu, above, maskGpu);
            }
            int n = params_.downsampleFactor;
            cv::Size smallSize(frame.cols / n, frame.rows / n);
            cv::resize(maskGpu(cv::Rect(0, 0, smallSize.width * n, smallSize.height * n)), smallGpu,
                    smallSize, 0, 0, cv::INTER_AREA);
            cv::Mat small;
            smallGpu.copyTo(small);
            cv::compare(small, cv::Scalar(MIN_BLOCK_FOREGROUND), mask, cv::CMP_GE);
            return true;
        }
        catch (const cv::Exception&) {
            return false;
        }
    }

    // Ellipse of one connected component. A pixel (x,y) of the labelled image is
    // pixel (x*scale + offset.x/2, y*scale + offset.y/2) of the full image: the
    // offset is given in half pixels to place the centre of a block.
    bool FishTracker::fitBlob(const cv::Mat& labels, const cv::Rect& box, int label, int area,
            double scale, cv::Point offset, Candidate& candidate) const
    {
        candidate.blob = labels(box) == label;
        cv::Moments m = cv::moments(candidate.blob, true);
        if (m.m00 <= 0.0) {
            return false;
        }
        double cx = m.m10 / m.m00;
        double cy = m.m01 / m.m00;
        double mu20 = m.mu20 / m.m00;
        double mu02 = m.mu02 / m.m00;
        double mu11 = m.mu11 / m.m00;
        double common = std::sqrt((mu20 - mu02) * (mu20 - mu02) + 4.0 * mu11 * mu11);
        double lambda1 = (mu20 + mu02 + common) / 2.0;
        double lambda2 = std::max(0.0, (mu20 + mu02 - common) / 2.0);

        candidate.scale = scale;
        candidate.originX = box.x * scale + 0.5 * offset.x;
        candidate.originY = box.y * scale + 0.5 * offset.y;
        FishEllipse& ell = candidate.ellipse;
        ell.found = true;
        ell.x = candidate.originX + cx * scale;
        ell.y = candidate.originY + cy * scale;
        ell.a = 2.0 * std::sqrt(lambda1) * scale;
        ell.b = 2.0 * std::sqrt(lambda2) * scale;
        ell.theta = 0.5 * std::atan2(2.0 * mu11, mu20 - mu02);
        ell.area = area * scale * scale;
        ell.centerX = ell.x; // weightFitByContrast moves x, y to the centre of the contrast
        ell.centerY = ell.y;

        // third moment along the major axis: positive if the blob thins out towards theta
        candidate.skewness = 0.0;
        if (lambda1 > 0.0) {
            double c = std::cos(ell.theta);
            double s = std::sin(ell.theta);
            double m3 = c * c * c * m.mu30 + 3.0 * c * c * s * m.mu21 + 3.0 * c * s * s * m.mu12 + s * s * s * m.mu03;
            candidate.skewness = (m3 / m.m00) / std::pow(lambda1, 1.5);
        }
        return true;
    }

    // Centre and axis of a candidate (full resolution) with each pixel weighted by
    // its difference to the background (diff, the size of the blob image): the dark
    // front of a larva counts, its transparent tail hardly. Keeps a, b and the area.
    void FishTracker::weightFitByContrast(const cv::Mat& diff, Candidate& candidate) const
    {
        cv::Mat weight;
        diff.convertTo(weight, CV_32F);
        weight.setTo(0.0f, candidate.blob == 0);
        cv::Moments m = cv::moments(weight, false);
        if (m.m00 <= 0.0) {
            return;
        }
        FishEllipse& ell = candidate.ellipse;
        double wx = candidate.originX + m.m10 / m.m00;
        double wy = candidate.originY + m.m01 / m.m00;
        double mu20 = m.mu20 / m.m00;
        double mu02 = m.mu02 / m.m00;
        double mu11 = m.mu11 / m.m00;
        double theta = 0.5 * std::atan2(2.0 * mu11, mu20 - mu02);
        double common = std::sqrt((mu20 - mu02) * (mu20 - mu02) + 4.0 * mu11 * mu11);
        double lambda1 = (mu20 + mu02 + common) / 2.0;
        double lambda2 = std::max(0.0, (mu20 + mu02 - common) / 2.0);
        if (lambda1 <= 1.5 * lambda2) {
            return; // the weighted pixels are round: the axis of all pixels is better
        }
        // where the dark mass lies along the axis, from the centre of all pixels
        candidate.darkShift = ((wx - ell.x) * std::cos(theta) + (wy - ell.y) * std::sin(theta)) / std::max(1.0, ell.a);
        candidate.haveDarkShift = true;
        ell.x = wx;
        ell.y = wy;
        ell.theta = theta;
        if (params_.headWeightEyes != 0.0 || params_.positionPoint == FISH_POSITION_EYES) {
            findEyes(weight, candidate);
        }
    }

    // The eyes of a larva: the two darkest spots of the candidate, of about the same
    // size, side by side across its axis and close together. Their side of the centre
    // is the head. (How they lie to each other also tells how the head turns; not used.)
    void FishTracker::findEyes(const cv::Mat& weight, Candidate& candidate) const
    {
        candidate.haveEyes = false;
        double maxWeight = 0.0;
        cv::minMaxLoc(weight, nullptr, &maxWeight);
        if (maxWeight <= 0.0) {
            return;
        }
        cv::Mat dark = weight >= EYE_DARKNESS * maxWeight;
        cv::Mat labels, stats, centroids;
        int n = cv::connectedComponentsWithStats(dark, labels, stats, centroids, 8, CV_32S);
        if (n < 3 || n > 40) {
            return;
        }
        // darkness of each spot
        std::vector<double> sum(n, 0.0);
        for (int y = 0; y < labels.rows; y++) {
            const int* l = labels.ptr<int>(y);
            const float* w = weight.ptr<float>(y);
            for (int x = 0; x < labels.cols; x++) {
                if (l[x] > 0) sum[l[x]] += w[x];
            }
        }
        const FishEllipse& ell = candidate.ellipse;
        const double c = std::cos(ell.theta);
        const double s = std::sin(ell.theta);
        double bestScore = 0.0;
        for (int i = 1; i < n; i++) {
            for (int j = i + 1; j < n; j++) {
                double ai = stats.at<int>(i, cv::CC_STAT_AREA);
                double aj = stats.at<int>(j, cv::CC_STAT_AREA);
                if (std::min(ai, aj) < EYE_MIN_AREA || std::max(ai, aj) > EYE_MAX_AREA_RATIO * std::min(ai, aj)) continue;
                double dx = centroids.at<double>(j, 0) - centroids.at<double>(i, 0);
                double dy = centroids.at<double>(j, 1) - centroids.at<double>(i, 1);
                double dist = std::hypot(dx, dy);
                if (dist < EYE_MIN_SPACING * ell.a || dist > EYE_MAX_SPACING * ell.a) continue;
                // across the axis
                if (std::abs(dx * c + dy * s) > EYE_MAX_ALONG * dist) continue;
                double score = sum[i] + sum[j];
                if (score > bestScore) {
                    bestScore = score;
                    double mx = candidate.originX + 0.5 * (centroids.at<double>(i, 0) + centroids.at<double>(j, 0));
                    double my = candidate.originY + 0.5 * (centroids.at<double>(i, 1) + centroids.at<double>(j, 1));
                    candidate.eyesAlong = ((mx - ell.x) * c + (my - ell.y) * s) / std::max(1.0, ell.a);
                    candidate.eyeX = mx;
                    candidate.eyeY = my;
                    candidate.haveEyes = std::abs(candidate.eyesAlong) > EYE_MIN_ALONG_OFFSET;
                }
            }
        }
    }

    // The largest blobs of the foreground mask, largest first. With refine each is
    // fitted again at full resolution in a box around it.
    // Largest area a candidate may have, in pixels of the full image; 0: no limit
    double FishTracker::maxCandidateArea() const
    {
        double limit = params_.maxArea > 0.0 ? params_.maxArea : 0.0;
        if (params_.maxAreaFactor > 0.0) {
            // of the largest fish whose model is built
            double largest = 0.0;
            for (const FishTrack& f : fish_) {
                if (f.model.outlineFrames >= MASK_BOOTSTRAP_FRAMES) {
                    largest = std::max(largest, std::exp(f.model.meanLogArea));
                }
            }
            if (largest > 0.0) {
                double byFish = params_.maxAreaFactor * largest;
                limit = limit > 0.0 ? std::min(limit, byFish) : byFish;
            }
        }
        return limit;
    }

    void FishTracker::findCandidates(const cv::Mat& frame, const cv::Mat& mask, double scale, cv::Point offset,
            double minAreaMask, bool refine, double timeStamp, std::vector<Candidate>& candidates) const
    {
        candidates.clear();
        cv::Mat labels, stats, centroids;
        cv::Mat merged = mask;
        if (params_.mergeCells > 0) {
            int size = 2 * params_.mergeCells + 1;
            cv::dilate(mask, merged, cv::getStructuringElement(cv::MORPH_RECT, cv::Size(size, size)));
        }
        int nLabels = cv::connectedComponentsWithStats(merged, labels, stats, centroids, 8, CV_32S);
        // foreground cells of each blob, without the cells added to merge them
        std::vector<int> cells(nLabels, 0);
        if (params_.mergeCells > 0) {
            for (int y = 0; y < mask.rows; y++) {
                const uchar* m = mask.ptr<uchar>(y);
                const int* l = labels.ptr<int>(y);
                for (int x = 0; x < mask.cols; x++) {
                    if (m[x]) cells[l[x]]++;
                }
            }
        }
        else {
            for (int i = 1; i < nLabels; i++) cells[i] = stats.at<int>(i, cv::CC_STAT_AREA);
        }
        double maxArea = maxCandidateArea();
        // the small mask misses the border of the fish: a blob may be somewhat larger
        double maxCells = maxArea > 0.0 ? 1.5 * maxArea / (scale * scale) : 0.0;

        // which blobs to look at: by default the largest; near the fish once they are known
        std::vector<const FishTrack*> known;
        if (params_.rankByDistance) {
            for (const FishTrack& f : fish_) {
                if (f.havePrev && timeStamp > f.prevTime) known.push_back(&f);
            }
        }
        const bool byDistance = !known.empty();
        bool anyModel = false;
        for (const FishTrack* f : known) {
            anyModel = anyModel || f->model.outlineFrames > 0;
        }
        std::vector<std::pair<double, int>> blobs; // priority, label
        for (int i = 1; i < nLabels; i++) {
            int area = cells[i];
            if (area < minAreaMask || (maxCells > 0.0 && area > maxCells)) {
                continue;
            }
            double priority = area;
            if (byDistance) {
                double cx = (centroids.at<double>(i, 0) + 0.5) * scale;
                double cy = (centroids.at<double>(i, 1) + 0.5) * scale;
                priority = 0.0;
                for (const FishTrack* f : known) {
                    // how far the fish may have swum (soft), at least a body length
                    double reach = std::max(2.0 * f->prevA, params_.speedScale * (timeStamp - f->prevTime));
                    double d = std::hypot(cx - f->prevX, cy - f->prevY) / reach;
                    double p = std::exp(-0.5 * d * d);
                    if (f->model.outlineFrames > 0) {
                        double dArea = (std::log(area * scale * scale) - f->model.meanLogArea) / (3.0 * params_.shapeSigma);
                        p *= std::exp(-0.5 * dArea * dArea);
                    }
                    priority = std::max(priority, p);
                }
            }
            blobs.push_back(std::make_pair(priority, i));
        }
        size_t nKeep = std::min(blobs.size(), (size_t)params_.maxCandidates);
        std::partial_sort(blobs.begin(), blobs.begin() + nKeep, blobs.end(),
                [](const std::pair<double, int>& a, const std::pair<double, int>& b) { return a.first > b.first; });
        if (byDistance && anyModel && blobs.size() > nKeep && params_.globalCandidates > 0) {
            // and the blobs most like a fish in size anywhere, to find it again when it was lost
            size_t nGlobal = std::min(blobs.size() - nKeep, (size_t)params_.globalCandidates);
            for (size_t k = nKeep; k < blobs.size(); k++) {
                double logArea = std::log(cells[blobs[k].second] * scale * scale);
                double nearest = 1e300;
                for (const FishTrack* f : known) {
                    if (f->model.outlineFrames > 0) {
                        nearest = std::min(nearest, std::abs(logArea - f->model.meanLogArea));
                    }
                }
                blobs[k].first = -nearest;
            }
            std::partial_sort(blobs.begin() + nKeep, blobs.begin() + nKeep + nGlobal, blobs.end(),
                    [](const std::pair<double, int>& a, const std::pair<double, int>& b) { return a.first > b.first; });
            nKeep += nGlobal;
        }

        cv::Mat claimed; // growThreshold: the pixels of the candidates grown so far
        if (params_.growThreshold > 0.0) {
            claimed = cv::Mat::zeros(frame.size(), CV_8U);
        }
        for (size_t k = 0; k < nKeep; k++) {
            int label = blobs[k].second;
            cv::Rect box(stats.at<int>(label, cv::CC_STAT_LEFT), stats.at<int>(label, cv::CC_STAT_TOP),
                    stats.at<int>(label, cv::CC_STAT_WIDTH), stats.at<int>(label, cv::CC_STAT_HEIGHT));
            Candidate candidate;
            bool ok = false;
            if (refine && params_.mergeCells > 0) {
                // all foreground pixels of the merged blob, at full resolution
                int n = (int)scale;
                cv::Rect boxP(box.x - 1, box.y - 1, box.width + 2, box.height + 2);
                boxP &= cv::Rect(0, 0, labels.cols, labels.rows);
                cv::Mat select = labels(boxP) == label;
                cv::dilate(select, select, cv::Mat());
                cv::Mat selectFull;
                cv::resize(select, selectFull, cv::Size(boxP.width * n, boxP.height * n), 0, 0, cv::INTER_NEAREST);
                cv::Rect fullBox(boxP.x * n, boxP.y * n, boxP.width * n, boxP.height * n);
                cv::Rect clipped = fullBox & cv::Rect(0, 0, frame.cols, frame.rows);
                cv::Mat boxMask;
                compareFull(frame(clipped), lowerFull_(clipped), upperFull_(clipped), params_.fishVsBgMode, boxMask);
                cv::bitwise_and(boxMask, selectFull(cv::Rect(clipped.x - fullBox.x, clipped.y - fullBox.y,
                        clipped.width, clipped.height)), boxMask);
                if (params_.fillHoles > 0) {
                    // the outline of the fish: over some backgrounds only its edges differ
                    int size = 2 * params_.fillHoles + 1;
                    cv::morphologyEx(boxMask, boxMask, cv::MORPH_CLOSE,
                            cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(size, size)));
                    cv::Mat outside(boxMask.rows + 2, boxMask.cols + 2, CV_8U, cv::Scalar(0));
                    boxMask.copyTo(outside(cv::Rect(1, 1, boxMask.cols, boxMask.rows)));
                    cv::floodFill(outside, cv::Point(0, 0), cv::Scalar(128));
                    cv::Mat holes = outside(cv::Rect(1, 1, boxMask.cols, boxMask.rows)) == 0;
                    boxMask.setTo(255, holes);
                }
                int area = cv::countNonZero(boxMask);
                if (area >= params_.minArea && (maxArea <= 0.0 || area <= maxArea)) {
                    cv::Rect blobBox = cv::boundingRect(boxMask);
                    ok = fitBlob(boxMask, blobBox, 255, area, 1.0, cv::Point(2 * clipped.x, 2 * clipped.y), candidate);
                }
            }
            else if (refine) {
                int n = (int)scale;
                int pad = 2 * n;
                cv::Rect fullBox(box.x * n - pad, box.y * n - pad, box.width * n + 2 * pad, box.height * n + 2 * pad);
                fullBox &= cv::Rect(0, 0, frame.cols, frame.rows);
                cv::Mat boxMask, boxLabels, boxStats, boxCentroids;
                compareFull(frame(fullBox), lowerFull_(fullBox), upperFull_(fullBox), params_.fishVsBgMode, boxMask);
                int nBoxLabels = cv::connectedComponentsWithStats(boxMask, boxLabels, boxStats, boxCentroids, 8, CV_32S);
                int best = 0;
                int bestArea = 0;
                for (int i = 1; i < nBoxLabels; i++) {
                    int area = boxStats.at<int>(i, cv::CC_STAT_AREA);
                    if (area > bestArea) {
                        bestArea = area;
                        best = i;
                    }
                }
                if (best != 0 && bestArea >= params_.minArea) {
                    cv::Rect blobBox(boxStats.at<int>(best, cv::CC_STAT_LEFT), boxStats.at<int>(best, cv::CC_STAT_TOP),
                            boxStats.at<int>(best, cv::CC_STAT_WIDTH), boxStats.at<int>(best, cv::CC_STAT_HEIGHT));
                    ok = fitBlob(boxLabels, blobBox, best, bestArea, 1.0,
                            cv::Point(2 * fullBox.x, 2 * fullBox.y), candidate);
                }
            }
            else {
                ok = fitBlob(labels, box, label, cells[label], scale, offset, candidate); // the area in cells, not the priority
            }
            if (!ok) {
                continue;
            }
            if (params_.growThreshold > 0.0 && candidate.scale == 1.0) {
                // (at full resolution the blob has the pixels which join its pieces, see mergeCells)
                bool widened = scale == 1.0 && !refine && params_.mergeCells > 0;
                if (!growCandidate(frame, widened, claimed, candidate)) {
                    continue; // a piece of a candidate which was grown before
                }
            }
            // contrast: mean difference to the background, relative to the threshold
            if (candidate.scale == 1.0) {
                cv::Rect region(cvRound(candidate.originX), cvRound(candidate.originY),
                        candidate.blob.cols, candidate.blob.rows);
                cv::Mat diff;
                cv::absdiff(frame(region), bgFull_(region), diff);
                candidate.diff = diff;
                double meanDiff = cv::mean(diff, candidate.blob)[0];
                double meanThreshold = cv::mean(thresholdFull_(region), candidate.blob)[0];
                candidate.contrast = meanThreshold > 0.0 ? meanDiff / meanThreshold : 1.0;
                // its brightest (or darkest) part: the largest difference over 3 x 3
                // pixels, relative to the threshold
                cv::Mat smoothDiff;
                cv::blur(diff, smoothDiff, cv::Size(3, 3));
                double peak = 0.0;
                cv::minMaxLoc(smoothDiff, nullptr, &peak, nullptr, nullptr, candidate.blob);
                candidate.ellipse.peak = meanThreshold > 0.0 ? peak / meanThreshold : 1.0;
                if (params_.weightByContrast) {
                    weightFitByContrast(diff, candidate);
                }
            }
            candidates.push_back(candidate);
        }
    }

    // Hysteresis (growThreshold): a faint fish shows only its brightest parts above the
    // threshold. The candidate is grown into the pixels around it (up to growReach)
    // which pass a lower threshold, growThreshold times the threshold, on the frame
    // smoothed over 3 x 3 pixels, and which are joined to it. It is then measured as
    // that larger blob. widened: the blob of the candidate has the pixels added which
    // join its pieces (mergeCells), and the grown one gets them too, so that both are
    // measured alike. A candidate which grows to more than GROW_MAX_FACTOR times its
    // area is no fish growing into its faint body (light on the water does that, at
    // the walls) and stays as it was. claimed: the pixels of the candidates grown
    // before; false if this one is a piece of one of them.
    bool FishTracker::growCandidate(const cv::Mat& frame, bool widened, cv::Mat& claimed, Candidate& candidate) const
    {
        const cv::Rect image(0, 0, frame.cols, frame.rows);
        cv::Rect seedRect(cvRound(candidate.originX), cvRound(candidate.originY), candidate.blob.cols, candidate.blob.rows);
        if ((seedRect & image) != seedRect) {
            return true;
        }
        // the pixels of the candidate which pass the threshold itself
        cv::Mat seed;
        compareFull(frame(seedRect), lowerFull_(seedRect), upperFull_(seedRect), params_.fishVsBgMode, seed);
        cv::bitwise_and(seed, candidate.blob, seed);
        const int seedArea = cv::countNonZero(seed);
        if (seedArea == 0) {
            return true;
        }
        cv::Mat taken;
        cv::bitwise_and(seed, claimed(seedRect), taken);
        if (2 * cv::countNonZero(taken) > seedArea) {
            return false;
        }
        const int pad = std::max(1, cvRound(params_.growReach));
        cv::Rect box(seedRect.x - pad, seedRect.y - pad, seedRect.width + 2 * pad, seedRect.height + 2 * pad);
        box &= image;
        cv::Mat smooth, less;
        cv::blur(frame(box), smooth, cv::Size(3, 3));
        thresholdFull_(box).convertTo(less, CV_8U, 1.0 - std::min(1.0, params_.growThreshold)); // how much lower the threshold is
        cv::Mat low = cv::Mat::zeros(box.size(), CV_8U);
        if (params_.fishVsBgMode != FISH_DARKER_THAN_BG) {
            cv::Mat bound, above;
            cv::subtract(upperFull_(box), less, bound);
            cv::compare(smooth, bound, above, cv::CMP_GT);
            cv::bitwise_or(low, above, low);
        }
        if (params_.fishVsBgMode != FISH_BRIGHTER_THAN_BG) {
            cv::Mat bound, below;
            cv::add(lowerFull_(box), less, bound);
            cv::compare(smooth, bound, below, cv::CMP_LT);
            cv::bitwise_or(low, below, low);
        }
        if (!roiOutside_.empty()) {
            low.setTo(0, roiOutside_(box));
        }
        const cv::Rect inBox(seedRect.x - box.x, seedRect.y - box.y, seedRect.width, seedRect.height);
        cv::Mat lowSeed = low(inBox);
        cv::bitwise_or(lowSeed, seed, lowSeed);
        // what is joined to the seed
        cv::Mat labels;
        const int n = cv::connectedComponents(low, labels, 8, CV_32S);
        std::vector<uchar> joined(n, 0);
        for (int y = 0; y < seed.rows; y++) {
            const uchar* s = seed.ptr<uchar>(y);
            const int* l = labels.ptr<int>(y + inBox.y) + inBox.x;
            for (int x = 0; x < seed.cols; x++) {
                if (s[x]) joined[l[x]] = 1;
            }
        }
        cv::Mat grown(box.size(), CV_8U);
        for (int y = 0; y < grown.rows; y++) {
            uchar* g = grown.ptr<uchar>(y);
            const int* l = labels.ptr<int>(y);
            for (int x = 0; x < grown.cols; x++) {
                g[x] = (l[x] > 0 && joined[l[x]]) ? 255 : 0;
            }
        }
        cv::Mat shape = grown;
        if (widened) {
            int size = 2 * params_.mergeCells + 1;
            cv::dilate(grown, shape, cv::getStructuringElement(cv::MORPH_RECT, cv::Size(size, size)));
        }
        const int area = cv::countNonZero(shape);
        const double maxArea = maxCandidateArea();
        Candidate fitted;
        if (area > GROW_MAX_FACTOR * candidate.ellipse.area || (maxArea > 0.0 && area > maxArea)
                || !fitBlob(shape, cv::boundingRect(shape), 255, area, 1.0, cv::Point(2 * box.x, 2 * box.y), fitted)) {
            // as it was
            cv::Mat view = claimed(seedRect);
            cv::bitwise_or(view, seed, view);
            return true;
        }
        candidate = fitted;
        cv::Mat view = claimed(box);
        cv::bitwise_or(view, grown, view);
        return true;
    }

    // The pixels of a candidate in the frame of the fish mask: with theta
    // pointing to the right. aligned is MASK_HEIGHT x MASK_WIDTH, 255 where the
    // candidate is.
    void FishTracker::sampleAligned(const Candidate& candidate, double theta, double cellSize, cv::Mat& aligned,
            double shift) const
    {
        aligned.create(MASK_HEIGHT, MASK_WIDTH, CV_8U);
        const double c = std::cos(theta);
        const double s = std::sin(theta);
        const double x0 = candidate.ellipse.x + shift * c;
        const double y0 = candidate.ellipse.y + shift * s;
        const cv::Mat& blob = candidate.blob;
        for (int v = 0; v < MASK_HEIGHT; v++) {
            uchar* row = aligned.ptr<uchar>(v);
            double across = (v - MASK_HEIGHT / 2 + 0.5) * cellSize;
            for (int u = 0; u < MASK_WIDTH; u++) {
                double along = (u - MASK_WIDTH / 2 + 0.5 + MASK_SHIFT_CELLS) * cellSize;
                double px = x0 + along * c - across * s;
                double py = y0 + along * s + across * c;
                int bx = cvRound((px - candidate.originX) / candidate.scale);
                int by = cvRound((py - candidate.originY) / candidate.scale);
                bool inside = bx >= 0 && by >= 0 && bx < blob.cols && by < blob.rows;
                row[u] = inside ? blob.at<uchar>(by, bx) : 0;
            }
        }
    }

    // Overlap of the pixels of a candidate with the fish mask, between 0 and 1: the
    // sum of the smaller of the two values of each cell over the sum of the larger,
    // each cell weighted by how stable it is (unstableCellWeight)
    double FishTracker::maskSimilarity(const cv::Mat& aligned, const cv::Mat& mask) const
    {
        double sumMin = 0.0;
        double sumMax = 0.0;
        const double unstable = std::min(1.0, std::max(0.0, params_.unstableCellWeight));
        for (int v = 0; v < MASK_HEIGHT; v++) {
            const uchar* row = aligned.ptr<uchar>(v);
            const float* maskRow = mask.ptr<float>(v);
            for (int u = 0; u < MASK_WIDTH; u++) {
                float value = row[u] ? 1.0f : 0.0f;
                double w = unstable + (1.0 - unstable) * std::abs(2.0 * maskRow[u] - 1.0);
                sumMin += w * std::min(value, maskRow[u]);
                sumMax += w * std::max(value, maskRow[u]);
            }
        }
        return sumMax > 0.0 ? sumMin / sumMax : 0.0;
    }

    // The difference to the background of a candidate in the frame of the fish mask
    // (see sampleAligned), 0 outside of the blob, divided by its mean over the blob.
    // False without the difference (blob not at full resolution).
    bool FishTracker::sampleAlignedGray(const Candidate& candidate, double theta, double cellSize, cv::Mat& aligned,
            double shift) const
    {
        if (candidate.diff.empty() || candidate.scale != 1.0) {
            return false;
        }
        aligned.create(MASK_HEIGHT, MASK_WIDTH, CV_32F);
        const double c = std::cos(theta);
        const double s = std::sin(theta);
        const double x0 = candidate.ellipse.x + shift * c;
        const double y0 = candidate.ellipse.y + shift * s;
        const cv::Mat& blob = candidate.blob;
        const cv::Mat& diff = candidate.diff;
        double sum = 0.0;
        int n = 0;
        for (int v = 0; v < MASK_HEIGHT; v++) {
            float* row = aligned.ptr<float>(v);
            double across = (v - MASK_HEIGHT / 2 + 0.5) * cellSize;
            for (int u = 0; u < MASK_WIDTH; u++) {
                double along = (u - MASK_WIDTH / 2 + 0.5 + MASK_SHIFT_CELLS) * cellSize;
                double px = x0 + along * c - across * s;
                double py = y0 + along * s + across * c;
                int bx = cvRound(px - candidate.originX);
                int by = cvRound(py - candidate.originY);
                bool inside = bx >= 0 && by >= 0 && bx < blob.cols && by < blob.rows && blob.at<uchar>(by, bx);
                row[u] = inside ? (float)diff.at<uchar>(by, bx) : 0.0f;
                if (inside) {
                    sum += row[u];
                    n++;
                }
            }
        }
        if (n == 0 || sum <= 0.0) {
            return false;
        }
        aligned *= n / sum;
        return true;
    }

    // How alike a candidate (sampleAlignedGray) is to the gray-level fish mask: the
    // cosine of the two, between 0 and 1
    double FishTracker::graySimilarity(const cv::Mat& aligned, const cv::Mat& mask)
    {
        double dot = aligned.dot(mask);
        double norm = cv::norm(aligned) * cv::norm(mask);
        return norm > 0.0 ? dot / norm : 0.0;
    }

    // Where a fish lies along its axis (fitPosition). The centre of its blob moves
    // along the fish as its faint rear comes and goes above the threshold; its bright
    // features do not. The feature mask of the model and the candidate are each summed
    // across the fish (a profile along it), and the candidate is shifted to where the
    // two agree best. shift: how far the frame of the model lies from the centre of the
    // candidate, towards theta (pixels). quality: their correlation there (0 to 1).
    bool FishTracker::fitAlong(const Candidate& candidate, const FishModel& model, double theta,
            double& shift, double& quality) const
    {
        cv::Mat gray;
        if (model.featureFrames < MIN_GRAY_MASK_FRAMES || !sampleAlignedGray(candidate, theta, model.cellSize, gray)) {
            return false;
        }
        double pc[MASK_WIDTH], pm[MASK_WIDTH];
        double normC = 0.0, normM = 0.0;
        for (int u = 0; u < MASK_WIDTH; u++) {
            pc[u] = pm[u] = 0.0;
            for (int v = 0; v < MASK_HEIGHT; v++) {
                pc[u] += gray.at<float>(v, u);
                pm[u] += model.features.at<float>(v, u);
            }
            normC += pc[u] * pc[u];
            normM += pm[u] * pm[u];
        }
        if (normC <= 0.0 || normM <= 0.0) {
            return false;
        }
        const double norm = std::sqrt(normC * normM);
        double corr[2 * FIT_RANGE_CELLS + 1];
        int best = 0;
        for (int k = -FIT_RANGE_CELLS; k <= FIT_RANGE_CELLS; k++) {
            double dot = 0.0;
            for (int u = std::max(0, -k); u < std::min(MASK_WIDTH, MASK_WIDTH - k); u++) {
                dot += pc[u + k] * pm[u];
            }
            corr[k + FIT_RANGE_CELLS] = dot / norm;
            if (corr[k + FIT_RANGE_CELLS] > corr[best]) best = k + FIT_RANGE_CELLS;
        }
        double cells = best - FIT_RANGE_CELLS;
        if (best > 0 && best < 2 * FIT_RANGE_CELLS) {
            // between the cells: the top of the parabola through the best and its neighbours
            double l = corr[best - 1], m = corr[best], r = corr[best + 1];
            double bend = l - 2.0 * m + r;
            if (bend < 0.0) cells += 0.5 * (l - r) / bend;
        }
        shift = cells * model.cellSize;
        quality = corr[best];
        return true;
    }

    // Likelihoods of a candidate for one fish: how much it is like that fish
    void FishTracker::scoreCandidate(const FishTrack& f, Candidate& candidate, double timeStamp) const
    {
        const FishModel& model = f.model;
        const FishEllipse& ell = candidate.ellipse;

        // contrast: 0.4 just above the threshold, 0.8 at twice the threshold
        double likelihoodContrast = 1.0;
        if (candidate.scale == 1.0 && params_.likelihoodFromContrast) {
            likelihoodContrast = std::min(1.0, std::max(0.0, 1.0 - std::exp(-(candidate.contrast - 0.5))));
        }
        if (candidate.scale == 1.0 && params_.likelihoodFromPeak && model.peakFrames > 0 && ell.peak > 0.0) {
            // its strongest part is as strong as that of the fish: a speck of dirt or a
            // faint smudge is much weaker (stronger than the fish does not count against it)
            double d = (std::log(ell.peak) - model.meanLogPeak) / std::max(1e-6, params_.peakSigma);
            if (d < 0.0) {
                likelihoodContrast *= std::exp(-0.5 * d * d);
            }
        }

        double likelihoodArea = 1.0;
        double likelihoodElongation = 1.0;
        candidate.likelihoodMask = 0.0;
        if (model.outlineFrames > 0) {
            double dArea = (std::log(std::max(1.0, ell.area)) - model.meanLogArea) / params_.areaSigma;
            likelihoodArea = std::exp(-0.5 * dArea * dArea);
            double elongation = ell.a / std::max(0.5, ell.b);
            double dElongation = (std::log(elongation) - model.meanLogElongation) / params_.shapeSigma;
            likelihoodElongation = std::exp(-0.5 * dElongation * dElongation);

            // fitPosition: the masks are compared where the features of the candidate
            // lie on those of the model, for either end as the head
            candidate.fitKeep = candidate.fitFlip = false;
            candidate.fitShiftKeep = candidate.fitShiftFlip = 0.0;
            candidate.fitQualityKeep = candidate.fitQualityFlip = 0.0;
            if (params_.fitPosition && model.outlineFrames >= MASK_BOOTSTRAP_FRAMES) {
                candidate.fitKeep = fitAlong(candidate, model, ell.theta, candidate.fitShiftKeep, candidate.fitQualityKeep)
                        && candidate.fitQualityKeep >= FIT_MIN_QUALITY;
                candidate.fitFlip = fitAlong(candidate, model, ell.theta + FISH_PI, candidate.fitShiftFlip, candidate.fitQualityFlip)
                        && candidate.fitQualityFlip >= FIT_MIN_QUALITY;
                if (!candidate.fitKeep) candidate.fitShiftKeep = 0.0;
                if (!candidate.fitFlip) candidate.fitShiftFlip = 0.0;
            }
            cv::Mat aligned, flipped;
            sampleAligned(candidate, ell.theta, model.cellSize, aligned, candidate.fitShiftKeep);
            sampleAligned(candidate, ell.theta + FISH_PI, model.cellSize, flipped, candidate.fitShiftFlip); // the head at theta + pi (the mask is not centred: sampled again)
            candidate.simKeep = maskSimilarity(aligned, model.outline);
            candidate.simFlip = maskSimilarity(flipped, model.outline);
            candidate.likelihoodMask = std::max(candidate.simKeep, candidate.simFlip);
        }
        candidate.haveGray = false;
        if (model.featureFrames >= MIN_GRAY_MASK_FRAMES) {
            cv::Mat gray, grayFlipped;
            if (sampleAlignedGray(candidate, ell.theta, model.cellSize, gray, candidate.fitShiftKeep)
                    && sampleAlignedGray(candidate, ell.theta + FISH_PI, model.cellSize, grayFlipped, candidate.fitShiftFlip)) {
                candidate.grayKeep = graySimilarity(gray, model.features);
                candidate.grayFlip = graySimilarity(grayFlipped, model.features);
                candidate.haveGray = true;
            }
        }

        // a fish can not be far from where it was in the frame before
        double likelihoodDistance = 1.0;
        if (f.havePrev && !f.lost && timeStamp > f.prevTime && params_.speedScale > 0.0) {
            // the centre of the blob jitters by a few pixels from frame to frame
            double moved = std::max(0.0, std::hypot(ell.x - f.prevX, ell.y - f.prevY) - params_.positionNoise);
            double speed = moved / (timeStamp - f.prevTime);
            double d = speed / params_.speedScale;
            likelihoodDistance = std::exp(-0.5 * d * d);
            // a soft penalty: a candidate much more like the fish than those nearby may be
            // the fish even far away, when the one followed so far was something else
            likelihoodDistance = std::max(likelihoodDistance, params_.distanceFloor);
        }
        candidate.likelihoodDistance = likelihoodDistance;

        candidate.likelihoodFish = likelihoodContrast * likelihoodArea * likelihoodElongation * likelihoodDistance;
        candidate.ellipse.likelihoodContrast = likelihoodContrast;
        candidate.ellipse.likelihoodArea = likelihoodArea;
        candidate.ellipse.likelihoodElongation = likelihoodElongation;
        candidate.ellipse.likelihoodDistance = likelihoodDistance;
        if (model.outlineFrames >= MASK_BOOTSTRAP_FRAMES) {
            candidate.likelihood = candidate.likelihoodFish * candidate.likelihoodMask;
        }
        else {
            candidate.likelihood = candidate.likelihoodFish;
        }
    }

    // Path tracking: every candidate of this frame is the end of the cheapest path
    // through the candidates of the frames before (or of a path which ends with the
    // fish not being visible). The cost of a candidate is -log of its likelihood without
    // the distance; a step costs by how far it is for the time between the frames.
    // Returns the candidate at the end of the cheapest path, or -1 if the cheapest
    // path is the one in which the fish is not visible now. Each fish has its own paths.
    int FishTracker::updatePaths(FishTrack& f, const std::vector<Candidate>& candidates, double timeStamp) const
    {
        const double missCost = -std::log(std::max(1e-12, params_.pathMissLikelihood));
        const double enterCost = -std::log(std::max(1e-12, params_.pathEnterLikelihood));
        double minPrev = 1e300;
        for (const PathState& s : f.pathStates) minPrev = std::min(minPrev, s.cost);
        double dt = f.pathInit ? std::max(1e-3, timeStamp - f.pathTime) : 1e-3;
        double reach = std::max(1e-6, params_.speedScale * dt);

        std::vector<PathState> next(candidates.size());
        for (size_t k = 0; k < candidates.size(); k++) {
            const Candidate& c = candidates[k];
            const FishEllipse& e = c.ellipse;
            double shape = e.likelihoodContrast * e.likelihoodArea * e.likelihoodElongation * c.likelihoodMask;
            double emission = -std::log(std::max(1e-12, shape));
            // in the first frame the fish may be anywhere: appearing costs nothing yet
            double cost = f.pathInit ? f.pathMissCost + enterCost : 0.0;
            for (const PathState& s : f.pathStates) {
                double moved = std::max(0.0, std::hypot(e.x - s.x, e.y - s.y) - params_.positionNoise);
                double d = moved / reach;
                cost = std::min(cost, s.cost + 0.5 * d * d);
            }
            if (params_.pathResumeNear && f.pathInit && f.haveFound && timeStamp > f.lastFoundTime
                    && timeStamp - f.lastFoundTime <= PATH_RESUME_WITHIN && shape >= PATH_RESUME_MIN_LIKELIHOOD) {
                // the path of the fish not being visible goes on where the fish can have
                // swum to since it was last found, for the cost of that step alone
                double reachSince = std::max(1e-6, params_.speedScale * (timeStamp - f.lastFoundTime));
                double moved = std::max(0.0, std::hypot(e.x - f.lastFoundX, e.y - f.lastFoundY) - params_.positionNoise);
                double d = moved / reachSince;
                cost = std::min(cost, f.pathMissCost + 0.5 * d * d);
            }
            next[k].x = e.x;
            next[k].y = e.y;
            next[k].cost = cost + emission;
        }
        double nextMiss = (f.pathInit ? std::min(f.pathMissCost, minPrev) : 0.0) + missCost;

        int chosen = -1;
        double lowest = nextMiss;
        for (size_t k = 0; k < next.size(); k++) {
            if (next[k].cost < lowest) {
                lowest = next[k].cost;
                chosen = (int)k;
            }
        }
        // only the differences count; this keeps the numbers small
        for (PathState& s : next) s.cost -= lowest;
        f.pathMissCost = nextMiss - lowest;
        f.pathStates = next;
        f.pathTime = timeStamp;
        f.pathInit = true;
        return chosen;
    }

    // Follows every candidate from frame to frame: each one continues the nearest
    // tracklet it can have swum from (maxSpeed), or starts a new one. It moves if the
    // tracklet was more than movedRadius from where it is now within the last
    // movedWindow seconds; a new one has not moved yet.
    void FishTracker::followCandidates(std::vector<Candidate>& candidates, double timeStamp)
    {
        const double window = params_.movedWindow;
        const double forgetAfter = 0.3; // a tracklet not continued for this long ends
        tracklets_.erase(std::remove_if(tracklets_.begin(), tracklets_.end(),
                [&](const Tracklet& t) { return timeStamp - t.lastTime > forgetAfter || timeStamp < t.lastTime; }),
                tracklets_.end());
        std::vector<bool> used(tracklets_.size(), false);
        std::vector<Tracklet> started;
        for (Candidate& c : candidates) {
            const FishEllipse& e = c.ellipse;
            int nearest = -1;
            double nearestDist = 1e300;
            for (size_t k = 0; k < tracklets_.size(); k++) {
                if (used[k]) continue;
                const Tracklet& t = tracklets_[k];
                double reach = (params_.maxSpeed > 0.0 ? params_.maxSpeed : 2000.0) * (timeStamp - t.lastTime) + params_.reachSlack;
                double d = std::hypot(e.x - t.x, e.y - t.y);
                if (d <= reach && d < nearestDist) {
                    nearest = (int)k;
                    nearestDist = d;
                }
            }
            Tracklet* t = nullptr;
            if (nearest >= 0) {
                used[nearest] = true;
                t = &tracklets_[nearest];
            }
            else {
                started.push_back(Tracklet{e.x, e.y, timeStamp, {}, timeStamp});
                t = &started.back();
            }
            c.followedFor = timeStamp - t->firstTime;
            t->x = e.x;
            t->y = e.y;
            t->lastTime = timeStamp;
            t->history.push_back(cv::Point3d(e.x, e.y, timeStamp));
            while (!t->history.empty() && timeStamp - t->history.front().z > window) {
                t->history.pop_front();
            }
            double r = std::max(params_.movedRadius, 0.3 * e.a);
            c.moving = false;
            for (const cv::Point3d& h : t->history) {
                if (std::hypot(e.x - h.x, e.y - h.y) > r) {
                    c.moving = true;
                    break;
                }
            }
        }
        tracklets_.insert(tracklets_.end(), started.begin(), started.end());
    }

    // true if the point is inside the tank, or the tank is not known (tankWidth)
    bool FishTracker::insideTank(double x, double y) const
    {
        if (params_.tankWidth <= 0.0 || params_.tankHeight <= 0.0) {
            return true;
        }
        return x >= params_.tankLeft && y >= params_.tankTop
                && x < params_.tankLeft + params_.tankWidth && y < params_.tankTop + params_.tankHeight;
    }

    // Reflections: near a wall the glass mirrors the fish. Of two candidates close
    // enough to be a fish and its mirror image, the one nearer the inside of the
    // tank (the centre of the ROI) is the fish; the other one is dropped.
    void FishTracker::dropReflections(std::vector<Candidate>& candidates) const
    {
        if (params_.reflectionDistance <= 0.0 || candidates.size() < 2) {
            return;
        }
        double cx = 0.5 * imageSize_.width, cy = 0.5 * imageSize_.height;
        if (params_.tankWidth > 0.0 && params_.tankHeight > 0.0) {
            cx = params_.tankLeft + 0.5 * params_.tankWidth;
            cy = params_.tankTop + 0.5 * params_.tankHeight;
        }
        else if (params_.roiType == FISH_ROI_RECTANGLE && params_.roiWidth > 0.0 && params_.roiHeight > 0.0) {
            cx = params_.roiLeft + 0.5 * params_.roiWidth;
            cy = params_.roiTop + 0.5 * params_.roiHeight;
        }
        else if (params_.roiType == FISH_ROI_CIRCLE && params_.roiRadius > 0.0) {
            cx = params_.roiCenterX;
            cy = params_.roiCenterY;
        }
        else if (params_.roiType == FISH_ROI_CORNERS && params_.roiCorners.size() >= 3) {
            cx = cy = 0.0;
            for (const cv::Point2d& p : params_.roiCorners) {
                cx += p.x / params_.roiCorners.size();
                cy += p.y / params_.roiCorners.size();
            }
        }
        std::vector<bool> drop(candidates.size(), false);
        for (size_t i = 0; i < candidates.size(); i++) {
            for (size_t j = i + 1; j < candidates.size(); j++) {
                const FishEllipse& p = candidates[i].ellipse;
                const FishEllipse& q = candidates[j].ellipse;
                double reach = params_.reflectionDistance * std::max(p.a, q.a);
                if (std::hypot(p.x - q.x, p.y - q.y) > reach) continue;
                double dp = std::hypot(p.x - cx, p.y - cy), dq = std::hypot(q.x - cx, q.y - cy);
                drop[dp > dq ? i : j] = true;
            }
        }
        std::vector<Candidate> inner;
        for (size_t i = 0; i < candidates.size(); i++) {
            if (!drop[i]) inner.push_back(std::move(candidates[i]));
        }
        candidates.swap(inner);
    }

    // The candidates one fish can be: not farther than it can swim since it was found,
    // and, once it was lost, only what is seen to move (see maxSpeed, moveToAcquireAfter).
    // mine: copies of them, origin: their index in all.
    void FishTracker::eligibleFor(FishTrack& f, const std::vector<Candidate>& all, double timeStamp,
            std::vector<Candidate>& mine, std::vector<int>& origin)
    {
        double since = timeStamp - f.lastFoundTime;
        bool lostNow = !f.haveFound || since > params_.moveToAcquireAfter;
        // only a fish that was followed and is lost: at the start (or after forgetFish) the
        // fish is learned, and mustMoveWithin drops what was learned and does not move
        f.acquiring = params_.moveToAcquireAfter > 0.0 && f.haveFound && lostNow;
        for (size_t k = 0; k < all.size(); k++) {
            const Candidate& c = all[k];
            // beyond the glass: only the fish followed out there, about as dark as inside
            if (!insideTank(c.ellipse.x, c.ellipse.y)) {
                bool followed = f.haveFound && !lostNow;
                bool darkEnough = f.haveInsideContrast
                        && c.contrast >= params_.outsideMinContrast * f.meanInsideContrast;
                if (!followed || !darkEnough) continue;
            }
            if (f.haveFound && params_.maxSpeed > 0.0) {
                double reach = params_.maxSpeed * std::max(0.0, since) + params_.reachSlack;
                if (std::hypot(c.ellipse.x - f.lastFoundX, c.ellipse.y - f.lastFoundY) > reach) continue;
            }
            // picking up the lost fish: only what is seen to move, not where something
            // was dropped for staying in place
            // where the fish was lost it may show again in place: that is the same fish
            bool whereLost = std::hypot(c.ellipse.x - f.lastFoundX, c.ellipse.y - f.lastFoundY) <= params_.reachSlack;
            if (f.acquiring && !whereLost && (!c.moving || inStaticSpot(c, timeStamp))) continue;
            // staticSpotsBlock: where something was dropped as not the fish, nothing is taken
            if (params_.staticSpotsBlock && inStaticSpot(c, timeStamp)) continue;
            mine.push_back(c);
            origin.push_back((int)k);
        }
    }

    // true if the candidate may be cut by the border of the image or of the ROI
    bool FishTracker::touchesWall(const Candidate& candidate) const
    {
        double margin = candidate.scale + 1.0;
        double x0 = candidate.originX - 0.5 * candidate.scale;
        double y0 = candidate.originY - 0.5 * candidate.scale;
        double x1 = x0 + candidate.blob.cols * candidate.scale;
        double y1 = y0 + candidate.blob.rows * candidate.scale;
        if (x0 < margin || y0 < margin || x1 > imageSize_.width - margin || y1 > imageSize_.height - margin) {
            return true;
        }
        const double inset = std::max(0.0, params_.roiInset); // the border of the ROI is that far inside
        if (params_.roiType == FISH_ROI_RECTANGLE) {
            if (x0 < params_.roiLeft + inset + margin || y0 < params_.roiTop + inset + margin
                    || x1 > params_.roiLeft + params_.roiWidth - inset - margin
                    || y1 > params_.roiTop + params_.roiHeight - inset - margin) {
                return true;
            }
        }
        if (params_.roiType == FISH_ROI_CIRCLE) {
            double fromCentre = std::hypot(candidate.ellipse.x - params_.roiCenterX, candidate.ellipse.y - params_.roiCenterY);
            if (fromCentre + candidate.ellipse.a > params_.roiRadius - inset) {
                return true;
            }
        }
        if (params_.roiType == FISH_ROI_CORNERS && roiPolygon_.size() >= 3) {
            // a corner of its box nearer than margin to a side of the area, or outside of it
            for (const cv::Point2f& corner : { cv::Point2f((float)x0, (float)y0), cv::Point2f((float)x1, (float)y0),
                    cv::Point2f((float)x0, (float)y1), cv::Point2f((float)x1, (float)y1) }) {
                if (cv::pointPolygonTest(roiPolygon_, corner, true) < margin) {
                    return true;
                }
            }
        }
        return false;
    }

    // Step 1 of trackAll(): the foreground mask of a frame in mask_
    void FishTracker::foreground(const cv::Mat& frame, double& scale, cv::Point& offset, bool& refine)
    {
        const int n = params_.downsampleFactor;
        FishTrackAlgorithm algorithm = params_.algorithm;
        if (n == 1 && algorithm != FISH_ALG_OPENCL) {
            algorithm = FISH_ALG_FULL_RES;
        }
        scale = n;
        offset = cv::Point(n - 1, n - 1); // centre of a mask pixel in the full image, in half pixels
        refine = params_.refineFullRes;
        if (algorithm == FISH_ALG_OPENCL) {
            if (!compareOpenCL(frame, mask_)) {
                openCLFallback_ = true;
                algorithm = FISH_ALG_SUBSAMPLE;
            }
        }
        if (algorithm == FISH_ALG_FULL_RES) {
            compareFull(frame, lowerFull_, upperFull_, params_.fishVsBgMode, mask_);
            scale = 1.0;
            offset = cv::Point(0, 0);
            refine = false;
        }
        else if (algorithm == FISH_ALG_SUBSAMPLE) {
            compareSmall(frame, lowerSmall_, upperSmall_, n, mask_);
            offset = cv::Point(2 * (n / 2), 2 * (n / 2));
        }
        else if (algorithm == FISH_ALG_RESIZE_AREA) {
            cv::Size smallSize = lowerSmall_.size();
            cv::resize(frame(cv::Rect(0, 0, smallSize.width * n, smallSize.height * n)), smallFrame_,
                    smallSize, 0, 0, cv::INTER_AREA);
            compareFull(smallFrame_, lowerSmall_, upperSmall_, params_.fishVsBgMode, mask_);
        }
        maskScale_ = (int)scale;
    }

    // How much the area of a candidate is like that of the fish whose models are built
    // (knownLogArea_), from 0 to 1
    double FishTracker::likeKnownFish(const Candidate& candidate) const
    {
        double d = (std::log(std::max(1.0, candidate.ellipse.area)) - knownLogArea_) / std::max(1e-6, params_.areaSigma);
        return std::exp(-0.5 * d * d);
    }

    // What one fish chooses among the candidates of a frame: pick.best, or none.
    void FishTracker::chooseFor(FishTrack& f, const std::vector<Candidate>& all, double timeStamp, Pick& pick)
    {
        std::vector<Candidate>& candidates = pick.mine;
        std::vector<int>& origin = pick.origin;
        eligibleFor(f, all, timeStamp, candidates, origin);
        const bool useMask = f.model.outlineFrames >= MASK_BOOTSTRAP_FRAMES;
        pick.useMask = useMask;
        if (candidates.empty()) {
            if (params_.pathTracking && useMask) {
                updatePaths(f, candidates, timeStamp);
            }
            return;
        }

        // likelihoods; without a model the largest fish-like candidate is the fish.
        // Several fish are about the same size: once another fish is known, a candidate
        // has to be about as large as that one (within areaSigma times the square root of 2).
        if (!useMask) {
            std::vector<Candidate> fishLike;
            std::vector<int> fishLikeOrigin;
            for (size_t k = 0; k < candidates.size(); k++) {
                if (haveKnownArea_ && likeKnownFish(candidates[k]) < std::exp(-1.0) && !brightestPartAlone(candidates[k])) continue;
                if (params_.minPeak > 0.0 && candidates[k].scale == 1.0 && candidates[k].ellipse.peak < params_.minPeak) continue;
                if (fishLikeForBootstrap(candidates[k]) && !inStaticSpot(candidates[k], timeStamp)) {
                    fishLike.push_back(std::move(candidates[k]));
                    fishLikeOrigin.push_back(origin[k]);
                }
            }
            candidates.swap(fishLike);
            origin.swap(fishLikeOrigin);
            if (candidates.empty()) {
                // nothing like a fish: better not found than something else learned
                return;
            }
        }
        // lost: not found for a while. Then the distance does not count, but the fish
        // needs a higher likelihood to be taken as the fish again.
        f.lost = useMask && params_.acquireLikelihood > 0.0
                && (!f.haveFound || timeStamp - f.lastFoundTime > params_.lostAfter);
        size_t best = 0;
        for (size_t i = 0; i < candidates.size(); i++) {
            scoreCandidate(f, candidates[i], timeStamp);
            if (useMask) {
                if (candidates[i].likelihood > candidates[best].likelihood) best = i;
            }
            else {
                // a blob cut by the wall never updates the mask, so it must not be chosen
                // while the mask is built, if there is another candidate
                bool wall = touchesWall(candidates[i]);
                bool bestWall = touchesWall(candidates[best]);
                if ((bestWall && !wall) || (wall == bestWall && candidates[i].ellipse.area > candidates[best].ellipse.area)) best = i;
            }
        }
        // picking up the lost fish: only something like the fish learned
        if (f.acquiring && useMask && params_.acquireMinFishLikelihood > 0.0) {
            std::vector<Candidate> like;
            std::vector<int> likeOrigin;
            for (size_t k = 0; k < candidates.size(); k++) {
                if (!(candidates[k].likelihoodFish < params_.acquireMinFishLikelihood)) {
                    like.push_back(std::move(candidates[k]));
                    likeOrigin.push_back(origin[k]);
                }
            }
            candidates.swap(like);
            origin.swap(likeOrigin);
            if (candidates.empty()) {
                if (params_.pathTracking) {
                    updatePaths(f, candidates, timeStamp);
                }
                return;
            }
            best = 0;
            for (size_t i = 1; i < candidates.size(); i++) {
                if (candidates[i].likelihood > candidates[best].likelihood) best = i;
            }
        }
        for (const Candidate& c : candidates) {
            FishEllipse e = c.ellipse;
            e.likelihoodFish = c.likelihoodFish;
            e.likelihoodMask = c.likelihoodMask;
            e.likelihood = c.likelihood;
            lastCandidates_.push_back(e);
        }
        bool pathMiss = false;
        if (params_.pathTracking && useMask) {
            int chosen = updatePaths(f, candidates, timeStamp);
            if (chosen < 0) {
                pathMiss = true;
            }
            else {
                best = (size_t)chosen;
            }
        }
        const double threshold = f.lost ? params_.acquireLikelihood : params_.minLikelihood;

        // What each candidate, and none, costs this fish; only the differences count.
        // They are compared between the fish where two choose the same candidate.
        pick.cost.assign(candidates.size(), 0.0);
        if (params_.pathTracking && useMask) {
            for (size_t k = 0; k < candidates.size(); k++) {
                pick.cost[k] = f.pathStates[k].cost;
            }
            pick.missCost = f.pathMissCost;
        }
        else if (useMask) {
            for (size_t k = 0; k < candidates.size(); k++) {
                pick.cost[k] = -std::log(std::max(1e-12, candidates[k].likelihood));
            }
            pick.missCost = -std::log(std::max(1e-12, threshold));
        }
        else {
            // no model yet: the one most like the fish known so far (else the largest),
            // rather not one cut by the wall
            double largest = 1.0;
            for (const Candidate& c : candidates) largest = std::max(largest, c.ellipse.area);
            for (size_t k = 0; k < candidates.size(); k++) {
                double unlike = haveKnownArea_ ? -std::log(std::max(1e-9, likeKnownFish(candidates[k])))
                        : std::log(largest / std::max(1.0, candidates[k].ellipse.area));
                // The brightest part of a fish alone is a third of its size. It is taken
                // where nothing of the size of a fish is to be had: dearer than that,
                // cheaper than none.
                if (brightestPartAlone(candidates[k])) unlike = std::min(unlike, BOOTSTRAP_PART_COST);
                pick.cost[k] = BOOTSTRAP_TAKE_COST + (touchesWall(candidates[k]) ? BOOTSTRAP_WALL_COST : 0.0) + unlike;
            }
            pick.missCost = BOOTSTRAP_MISS_COST;
        }

        if (pathMiss || (!(params_.pathTracking && useMask) && candidates[best].likelihood < threshold)) {
            // nothing here is the fish (hidden, or lost): it keeps its last position
            return;
        }
        pick.best = (int)best;
    }

    // Two fish chose the same candidate: the choice is made again for all fish together.
    // Every fish takes one of its candidates or none; the cheapest choice in the costs
    // of the fish (pick.cost, pick.missCost) plus how far each would then be from where
    // it was last found (in reachSlack, at most RESOLVE_FAR_COST_MAX) is taken. Two fish
    // may take the same candidate only if it is large enough to be both
    // (splitAreaFactor times the area of one fish); it is then split between them.
    void FishTracker::resolveConflicts(std::vector<Pick>& picks, const std::vector<Candidate>& all) const
    {
        const int nFish = (int)picks.size();
        const int nCand = (int)all.size();
        std::vector<int> wanted(nCand, 0);
        bool conflict = false;
        for (const Pick& p : picks) {
            if (p.best >= 0 && ++wanted[p.origin[p.best]] > 1) {
                conflict = true;
            }
        }
        if (!conflict) {
            return;
        }
        // a candidate much larger than one fish (of those whose model is built) can be two
        std::vector<bool> canShare(nCand, false);
        if (haveKnownArea_ && params_.splitAreaFactor > 0.0) {
            const double fishArea = std::exp(knownLogArea_);
            for (int k = 0; k < nCand; k++) {
                canShare[k] = all[k].ellipse.area >= params_.splitAreaFactor * fishArea;
            }
        }
        const double unit = std::max(1.0, params_.reachSlack);
        auto takeCost = [&](int i, int m) {
            const FishTrack& f = fish_[i];
            const FishEllipse& e = picks[i].mine[m].ellipse;
            double far = f.haveFound ? std::hypot(e.x - f.lastFoundX, e.y - f.lastFoundY) / unit : 0.0;
            return picks[i].cost[m] + std::min(far, RESOLVE_FAR_COST_MAX);
        };
        std::vector<int> choice(nFish, -1), bestChoice(nFish, -1);
        std::vector<int> users(nCand, 0);
        double bestCost = std::numeric_limits<double>::infinity();
        std::function<void(int, double)> search = [&](int i, double total) {
            if (total >= bestCost) {
                return;
            }
            if (i == nFish) {
                bestCost = total;
                bestChoice = choice;
                return;
            }
            const Pick& p = picks[i];
            for (int m = 0; m < (int)p.cost.size(); m++) {
                int k = p.origin[m];
                if (users[k] >= 2 || (users[k] == 1 && !canShare[k])) continue;
                users[k]++;
                choice[i] = m;
                search(i + 1, total + takeCost(i, m));
                users[k]--;
            }
            choice[i] = -1;
            search(i + 1, total + p.missCost);
        };
        search(0, 0.0);

        for (int i = 0; i < nFish; i++) {
            picks[i].best = bestChoice[i];
        }
        // a candidate taken by two fish is split between them, around where each was
        for (int k = 0; k < nCand; k++) {
            std::vector<int> owners;
            for (int i = 0; i < nFish; i++) {
                if (picks[i].best >= 0 && picks[i].origin[picks[i].best] == k) owners.push_back(i);
            }
            if (owners.size() != 2) continue;
            const FishEllipse& e = all[k].ellipse;
            cv::Point2d where[2];
            for (int q = 0; q < 2; q++) {
                const FishTrack& f = fish_[owners[q]];
                const double side = q == 0 ? 1.0 : -1.0;
                where[q] = f.haveFound ? cv::Point2d(f.lastFoundX, f.lastFoundY)
                        : cv::Point2d(e.x + side * e.a * std::cos(e.theta), e.y + side * e.a * std::sin(e.theta));
            }
            Pick& p0 = picks[owners[0]];
            Pick& p1 = picks[owners[1]];
            splitCandidate(all[k], where[0], where[1], p0.part, p1.part);
            Pick* both[2] = {&p0, &p1};
            for (Pick* p : both) {
                if (!p->part.ellipse.found) {
                    p->best = -1; // nothing of it was left for this fish
                    continue;
                }
                // its likelihoods are those it gave the whole candidate
                const Candidate& whole = p->mine[p->best];
                p->part.likelihoodDistance = whole.likelihoodDistance;
                p->part.likelihoodFish = whole.likelihoodFish;
                p->part.likelihoodMask = whole.likelihoodMask;
                p->part.likelihood = whole.likelihood;
                p->part.moving = whole.moving;
                p->shared = true;
            }
        }
    }

    // The masks of a model turned round: for a fish whose head was taken for its tail.
    // The frame of the masks reaches further behind the centre than ahead of it, so
    // the far rear of the turned model is not known (0) and is learned again.
    void FishTracker::reverseModel(FishModel& model) const
    {
        const int shift = cvRound(2.0 * MASK_SHIFT_CELLS); // cell u lies at u + this from the mirror of cell 0
        for (cv::Mat* mask : { &model.outline, &model.features }) {
            if (mask->empty()) continue;
            cv::Mat turned = cv::Mat::zeros(mask->size(), mask->type());
            for (int v = 0; v < MASK_HEIGHT; v++) {
                for (int u = 0; u < MASK_WIDTH; u++) {
                    int from = MASK_WIDTH - 1 - u - shift;
                    if (from >= 0 && from < MASK_WIDTH) {
                        turned.at<float>(v, u) = mask->at<float>(MASK_HEIGHT - 1 - v, from);
                    }
                }
            }
            *mask = turned;
        }
        model.eyesAlongMean = -model.eyesAlongMean;
        model.eyesAcrossMean = -model.eyesAcrossMean;
    }

    // stealAfterStill: what is followed as a fish may be something else which looks
    // like one and lies still (a clump of dirt at the wall), while the fish swims
    // elsewhere, out of its reach. A candidate which no fish took, which is of the
    // size of a fish, far from all fish found, like the model of a fish, and which has
    // kept moving for STEAL_MIN_MOVING seconds, is taken by the fish which has lain
    // still longest (at least stealAfterStill). A fish which rests is not moved by this as long as
    // every other thing that moves is a fish already.
    void FishTracker::giveWayToMovers(std::vector<Pick>& picks, const std::vector<Candidate>& all, double timeStamp)
    {
        const int nFish = (int)picks.size();
        std::vector<bool> taken(all.size(), false);
        for (const Pick& p : picks) {
            if (p.best >= 0) taken[p.origin[p.best]] = true;
        }
        for (size_t k = 0; k < all.size(); k++) {
            const Candidate& c = all[k];
            if (taken[k] || !c.moving || c.followedFor < STEAL_MIN_MOVING) continue;
            if (haveKnownArea_ ? likeKnownFish(c) < std::exp(-1.0) : !fishLikeForBootstrap(c)) continue;
            // not a piece or a mirror image of a fish which is found
            bool apart = true;
            for (int j = 0; j < nFish && apart; j++) {
                if (picks[j].best < 0) continue;
                const FishEllipse& e = picks[j].mine[picks[j].best].ellipse;
                apart = std::hypot(e.x - c.ellipse.x, e.y - c.ellipse.y) > params_.learnClearance * std::max(1.0, std::max(e.a, c.ellipse.a));
            }
            if (!apart) continue;
            int still = -1;
            for (int j = 0; j < nFish; j++) {
                const FishTrack& f = fish_[j];
                if (picks[j].best < 0 || !f.haveRest || timeStamp - f.restSince < params_.stealAfterStill) continue;
                if (f.lastStealTime >= 0.0 && timeStamp - f.lastStealTime < STEAL_MIN_INTERVAL) continue;
                if (still < 0 || f.restSince < fish_[still].restSince) still = j;
            }
            if (still < 0) continue;
            // ... and it has to look like a fish: like the model of one of them (light
            // on the water moves too, and is of any shape)
            bool fishLike = false;
            for (int j = 0; j < nFish && !fishLike; j++) {
                if (fish_[j].model.outlineFrames < MASK_BOOTSTRAP_FRAMES) continue;
                Candidate probe = c;
                scoreCandidate(fish_[j], probe, timeStamp);
                const FishEllipse& pe = probe.ellipse;
                fishLike = pe.likelihoodContrast * pe.likelihoodArea * pe.likelihoodElongation * probe.likelihoodMask >= STEAL_MIN_LIKELIHOOD;
            }
            if (!fishLike) continue;
            FishTrack& f = fish_[still];
            Pick& p = picks[still];
            const FishEllipse& old = p.mine[p.best].ellipse;
            staticSpots_.push_back({old.x, old.y, 2.0 * old.a, timeStamp});
            f.lastStealTime = timeStamp;
            Candidate mover = c;
            scoreCandidate(f, mover, timeStamp);
            p.mine.push_back(mover);
            p.origin.push_back((int)k);
            p.best = (int)p.mine.size() - 1;
            p.shared = false;
            // it is somewhere else now: nothing of where it was and how it lay counts
            f.pathStates.clear();
            f.pathInit = false;
            f.pathMissCost = 0.0;
            f.havePrev = false;
            f.history.clear();
            f.flipEvidence = 0.0;
            f.slowEvidence = 0.0;
            f.slowSeconds = 0.0;
            f.haveRest = false;
            f.haveHeadOffset = false;
            f.pickedUp = false;
            f.haveLastResult = false;
            f.haveSpeed = false;
            taken[k] = true;
            stealCount_++;
        }
    }

    // Head or tail: the votes for the end theta of the axis of the fish (positive) or
    // the other end (negative), see the head weights of FishTrackParams. flip: the head
    // is at the other end. scored: the candidate has the likelihoods of this fish (not
    // one half of a shared candidate). followed: the fish was found not long ago.
    double FishTracker::headVote(FishTrack& f, const Candidate& fish, bool scored, bool useMask, bool followed,
            const cv::Mat& frame, double timeStamp, bool& flip, HeadCues& cues) const
    {
        const FishEllipse& e = fish.ellipse;
        double vote = 0.0;
        cues = HeadCues();
        cues.axis = e.theta;
        if (fish.haveDarkShift) cues.mass = fish.darkShift;
        if (scored && useMask) {
            vote += params_.headWeightOutline * (fish.simKeep - fish.simFlip);
        }
        if (scored && fish.haveGray) {
            vote += params_.headWeightFeatures * (fish.grayKeep - fish.grayFlip);
        }
        if (scored && useMask && params_.headWeightModel != 0.0) {
            // both masks together
            double keep = fish.simKeep, turned = fish.simFlip;
            if (fish.haveGray) {
                keep = 0.5 * (keep + std::max(0.0, fish.grayKeep));
                turned = 0.5 * (turned + std::max(0.0, fish.grayFlip));
            }
            double full = std::max(1e-6, params_.headModelVoteFull);
            cues.model = std::max(-1.0, std::min(1.0, (keep - turned) / full));
            vote += params_.headWeightModel * cues.model;
        }
        if (fish.haveEyes && params_.headWeightEyes != 0.0) {
            vote += fish.eyesAlong > 0.0 ? params_.headWeightEyes : -params_.headWeightEyes;
        }
        else if (fish.haveDarkShift && params_.headWeightMass != 0.0 && std::abs(fish.darkShift) > MIN_DARK_SHIFT_FOR_HEAD) {
            // larvae: the eyes and the swim bladder are at the front, the tail is transparent
            vote += fish.darkShift > 0.0 ? params_.headWeightMass : -params_.headWeightMass;
        }
        else if (!useMask && params_.headFromShape && params_.headWeightShape != 0.0
                && std::abs(fish.skewness) > MIN_SKEWNESS_FOR_HEAD) {
            // seen from above a fish is heavy at the head and thins out to the tail
            vote += fish.skewness > 0.0 ? -params_.headWeightShape : params_.headWeightShape;
        }
        if (params_.headMotionWindow > 0.0) {
            // the way it swam over the last headMotionWindow
            if (!f.history.empty()) {
                const cv::Point3d& then = f.history.front();
                double dx = e.x - then.x;
                double dy = e.y - then.y;
                double moved = std::hypot(dx, dy);
                if (moved > params_.headMotionMinMove * std::max(1.0, e.a)) {
                    cues.motion = (dx * std::cos(e.theta) + dy * std::sin(e.theta)) / moved;
                    vote += params_.headWeightMotion * cues.motion;
                }
            }
        }
        else if (f.havePrev && timeStamp > f.prevTime && params_.speedScale > 0.0) {
            double dx = e.x - f.prevX;
            double dy = e.y - f.prevY;
            double speed = std::hypot(dx, dy) / (timeStamp - f.prevTime);
            if (speed > MIN_SPEED_FOR_HEAD * params_.speedScale) {
                vote += params_.headWeightMotion * std::cos(e.theta - std::atan2(dy, dx));
            }
        }
        if (f.havePrev && timeStamp > f.prevTime && timeStamp - f.prevTime < MAX_GAP_FOR_HEAD_CONTINUITY) {
            // a fish does not turn around between two frames
            vote += params_.headWeightContinuity * std::cos(e.theta - f.prevTheta);
        }
        if (params_.headWeightTail != 0.0) {
            cues.tail = tailVote(frame, e.centerX, e.centerY, e.theta, e.a);
            vote += params_.headWeightTail * cues.tail;
        }

        flip = vote < 0.0;
        if (params_.headFlipTime > 0.0) {
            if (!followed) {
                f.flipEvidence = 0.0;
            }
            else {
                // the end nearest to its last heading, and the votes against it
                bool keepAxis = std::cos(f.prevTheta - e.theta) >= 0.0;
                double against = keepAxis ? -vote : vote;
                double dt = std::max(0.0, timeStamp - f.prevTime);
                // a fish which is not seen to swim does not turn round: slower
                double flipTime = params_.headFlipStillTime > 0.0 && cues.motion == 0.0 ? params_.headFlipStillTime : params_.headFlipTime;
                double alpha = 1.0 - std::exp(-dt / flipTime);
                f.flipEvidence += alpha * (against - f.flipEvidence);
                if (f.flipEvidence > params_.headFlipThreshold) {
                    keepAxis = !keepAxis;
                    f.flipEvidence = 0.0;
                }
                flip = !keepAxis;
            }
        }
        else if (std::abs(vote) < MIN_HEAD_VOTE && f.havePrev) {
            // nothing to go by: the direction closest to the previous frame
            flip = std::abs(std::remainder(e.theta - f.prevTheta, 2.0 * FISH_PI)) > FISH_PI / 2.0;
        }
        return vote;
    }

    // The fish found as the candidate it chose: what is not the fish is rejected, its
    // head, what is learned from the frame, and the point reported. keep: the
    // candidates which keep their background.
    FishEllipse FishTracker::finishFor(int index, std::vector<Pick>& picks, const cv::Mat& frame, double timeStamp,
            double dt, std::vector<cv::Rect>& keep)
    {
        FishTrack& f = fish_[index];
        FishModel& model = f.model;
        Pick& pick = picks[index];
        const bool useMask = pick.useMask;
        const Candidate& whole = pick.mine[pick.best];
        const bool scored = !pick.shared;
        const Candidate& fish = pick.shared ? pick.part : whole;
        const bool wall = touchesWall(whole);
        const bool followed = f.havePrev && f.haveFound && timeStamp - f.lastFoundTime <= params_.lostAfter;
        FishEllipse none;
        none.maskFrames = model.outlineFrames;

        FishEllipse result = fish.ellipse;
        result.shared = pick.shared;
        if (f.acquiring && useMask && std::hypot(result.x - f.lastFoundX, result.y - f.lastFoundY) > params_.reachSlack) {
            // picked up after a loss: it has to leave this place within mustMoveWithin
            f.pickedUp = true;
            f.pickedUpTime = timeStamp;
            f.pickedUpX = result.x;
            f.pickedUpY = result.y;
            f.pickedUpPath.clear();
            f.pickedUpPath.emplace_back(result.x, result.y, timeStamp);
            f.fishLikelihoodMean = fish.likelihoodFish;
            f.fishLikelihoodTime = timeStamp;
        }
        else if (f.pickedUp) {
            bool movedOn;
            if (params_.boutWindow > 0.0) {
                // a swim bout: half a semi-axis within boutWindow
                f.pickedUpPath.emplace_back(result.x, result.y, timeStamp);
                while (f.pickedUpPath.size() > 1 && timeStamp - f.pickedUpPath.front().z > params_.boutWindow) {
                    f.pickedUpPath.pop_front();
                }
                movedOn = false;
                for (const cv::Point3d& p : f.pickedUpPath) {
                    if (std::hypot(result.x - p.x, result.y - p.y) > 0.5 * result.a) {
                        movedOn = true;
                        break;
                    }
                }
            }
            else {
                movedOn = std::hypot(result.x - f.pickedUpX, result.y - f.pickedUpY) > MOVED_SEMI_AXES * result.a;
            }
            if (movedOn) {
                f.pickedUp = false; // it moved on: what it does from now on is not a pick-up
                f.pickedUpPath.clear();
            }
        }
        // what is followed has to keep looking like the fish
        bool unlike = false;
        // ... but a blob which is only the brightest part of the fish (headMinElongation),
        // and bright enough to be taken for a fish before there is a model (minPeak), is
        // neither like nor unlike the fish in its size and shape: such a frame does not
        // count. In dim light a fish can show like this for seconds (its brightest part
        // then about half as bright as in a frame which shows all of it), and was
        // dropped as not the fish after 3 s of it.
        const bool brightestPartOnly = params_.headMinElongation > 0.0
                && fish.ellipse.a < params_.headMinElongation * std::max(1e-6, fish.ellipse.b)
                && (params_.minPeak <= 0.0 || fish.ellipse.peak >= params_.minPeak);
        if (brightestPartOnly) {
            if (f.fishLikelihoodTime >= 0.0) {
                f.fishLikelihoodTime = timeStamp;
            }
        }
        else if (useMask && params_.minFollowFishLikelihood > 0.0 && params_.fishLikelihoodWindow > 0.0) {
            if (f.fishLikelihoodTime < 0.0) {
                f.fishLikelihoodMean = std::max(fish.likelihoodFish, params_.minFollowFishLikelihood);
            }
            else {
                double w = 1.0 - std::exp(-std::max(0.0, timeStamp - f.fishLikelihoodTime) / params_.fishLikelihoodWindow);
                f.fishLikelihoodMean += w * (fish.likelihoodFish - f.fishLikelihoodMean);
            }
            f.fishLikelihoodTime = timeStamp;
            unlike = f.fishLikelihoodMean < params_.minFollowFishLikelihood;
        }
        bool stayed = f.pickedUp && params_.pickedUpMustMove && params_.mustMoveWithin > 0.0
                && timeStamp - f.pickedUpTime > params_.mustMoveWithin;
        if (stayed || unlike) {
            // it stayed, or it does not look like the fish: not the fish. Lost again, and
            // this place is not taken again.
            if (stayed) {
                staticSpots_.push_back({f.pickedUpX, f.pickedUpY, 2.0 * result.a, timeStamp});
            }
            staticSpots_.push_back({result.x, result.y, 2.0 * result.a, timeStamp});
            f.pickedUp = false;
            f.pickedUpPath.clear();
            f.fishLikelihoodTime = -1.0;
            f.lastFoundTime = timeStamp - params_.moveToAcquireAfter - 1.0;
            f.haveLastResult = false; // what was followed was not the fish: it is not carried on
            f.haveSpeed = false;
            if (params_.staticSpotsBlock) {
                // the fish is somewhere else: its paths do not go on from here
                f.pathStates.clear();
                f.pathInit = false;
                f.pathMissCost = 0.0;
                f.havePrev = false;
                f.haveRest = false;
            }
            return none;
        }
        f.haveFound = true;
        f.lastFoundTime = timeStamp;
        f.lastFoundX = result.x;
        f.lastFoundY = result.y;
        // since when it has lain where it is (stealAfterStill)
        if (!f.haveRest || std::hypot(result.x - f.restX, result.y - f.restY) > std::max(params_.movedRadius, 0.3 * result.a)) {
            f.haveRest = true;
            f.restX = result.x;
            f.restY = result.y;
            f.restSince = timeStamp;
        }
        if (insideTank(result.x, result.y) && !wall) {
            // how dark the fish is inside the tank, over about the last hundred such frames
            f.meanInsideContrast = f.haveInsideContrast ? 0.99 * f.meanInsideContrast + 0.01 * fish.contrast : fish.contrast;
            f.haveInsideContrast = true;
        }
        result.likelihoodFish = fish.likelihoodFish;
        result.likelihoodMask = fish.likelihoodMask;
        result.likelihood = fish.likelihood;

        // Head: the ellipse gives the axis of the fish, not which end is the head.
        if (!followed) {
            f.history.clear();
        }
        bool flip = false;
        HeadCues cues;
        const double flipEvidenceBefore = f.flipEvidence;
        const double vote = headVote(f, fish, scored, useMask, followed, frame, timeStamp, flip, cues);
        // headMinElongation: a blob with no axis to go by
        const bool noAxis = params_.headMinElongation > 0.0 && followed
                && fish.ellipse.a < params_.headMinElongation * std::max(1e-6, fish.ellipse.b);
        double swumX = 0.0, swumY = 0.0;
        bool swims = false;
        if (noAxis) {
            f.flipEvidence = flipEvidenceBefore; // the votes were for an axis which is none
            // The way it swam over the last headMotionWindow, if that is further than half
            // the semi-axis of the whole fish. Only frames with such a blob are compared:
            // its centre is the brightest part of the fish, that of a whole blob is not,
            // and the step between the two is not the fish swimming.
            const double window = params_.headMotionWindow > 0.0 ? params_.headMotionWindow : 0.1;
            while (!f.axislessHistory.empty() && timeStamp - f.axislessHistory.front().z > window) {
                f.axislessHistory.pop_front();
            }
            if (!f.axislessHistory.empty()) {
                const cv::Point3d& then = f.axislessHistory.front();
                swumX = result.x - then.x;
                swumY = result.y - then.y;
                double wholeA = useMask ? MASK_WIDTH * model.cellSize / MASK_LENGTH_IN_SEMI_AXES : result.a;
                swims = std::hypot(swumX, swumY) > params_.headMotionMinMove * std::max(1.0, wholeA);
            }
            f.axislessHistory.emplace_back(result.x, result.y, timeStamp);
        }
        else {
            f.axislessHistory.clear();
        }
        result.cueAxis = cues.axis;
        result.cueTail = cues.tail;
        result.cueModel = cues.model;
        result.cueMotion = cues.motion;
        result.cueMass = cues.mass;
        result.headVote = vote;
        if (params_.headMotionWindow > 0.0) {
            f.history.emplace_back(result.x, result.y, timeStamp);
            while (f.history.size() > 1 && timeStamp - f.history.front().z > params_.headMotionWindow) {
                f.history.pop_front();
            }
        }
        if (flip) {
            result.theta += FISH_PI;
        }
        result.theta = std::remainder(result.theta, 2.0 * FISH_PI);
        // how much the votes of this frame agree with the heading
        double agreement = flip ? -vote : vote;
        if (noAxis) {
            result.theta = std::remainder(swims ? std::atan2(swumY, swumX) : f.prevTheta, 2.0 * FISH_PI);
            agreement = 0.0; // nothing is learned from such a frame
        }

        // The slow evidence for the head (headSlowTime): the cues which do not depend
        // on the model, the faint tail and the side the mass lies on, are wrong in many
        // single frames but right on average. Their running mean is kept relative to
        // the heading of the fish. If it speaks against the heading, the model was
        // learned the wrong way round (or the heading got stuck): both are turned.
        bool reversed = false;
        if (params_.headSlowTime > 0.0) {
            if (!followed) {
                f.slowEvidence = 0.0;
                f.slowSeconds = 0.0;
            }
            else if (std::cos(result.theta - f.prevTheta) < 0.0) {
                f.slowEvidence = -f.slowEvidence; // the heading turned: the evidence is relative to it
            }
            const double rel = flip ? -1.0 : 1.0; // the cues are for the end cues.axis
            const double massSide = std::max(-1.0, std::min(1.0, cues.mass / HEAD_SLOW_MASS_FULL));
            const double evidence = rel * (params_.headSlowTail * cues.tail + params_.headSlowMass * massSide
                    + params_.headSlowMotion * cues.motion);
            // (a blob with no axis has no cues for its ends)
            const double step = followed && !noAxis ? std::max(0.0, std::min(0.1, timeStamp - f.prevTime)) : 0.0;
            const double alpha = 1.0 - std::exp(-step / params_.headSlowTime);
            f.slowEvidence += alpha * (evidence - f.slowEvidence);
            f.slowSeconds += step;
            if (!noAxis && f.slowSeconds >= params_.headSlowTime && f.slowEvidence < -params_.headSlowReverse) {
                reversed = true;
                flip = !flip;
                result.theta = std::remainder(result.theta + FISH_PI, 2.0 * FISH_PI);
                f.slowEvidence = -f.slowEvidence;
                f.flipEvidence = 0.0;
                f.haveHeadOffset = false;
                reverseModel(model);
                agreement = 0.0; // nothing is learned from the frame the fish is turned in
            }
        }
        result.slowEvidence = f.slowEvidence;

        // where the fish lies along its axis: the frame of its model on the candidate
        double fitShift = 0.0;
        bool fitted = false;
        if (params_.fitPosition && scored && useMask) {
            // as it was found for this end as the head when the candidate was compared
            fitted = flip ? fish.fitFlip : fish.fitKeep;
            fitShift = flip ? fish.fitShiftFlip : fish.fitShiftKeep;
            result.fitQuality = flip ? fish.fitQualityFlip : fish.fitQualityKeep;
        }
        bool placedByPeak = false;
        if (noAxis) {
            // The blob is the brightest part of the fish: the middle of the frame of its
            // model is as far ahead of it as that part lies behind the middle in the model.
            fitted = false;
            fitShift = 0.0;
            result.fitQuality = 0.0;
            if (params_.fitPosition && useMask && model.featureFrames > 0 && !model.features.empty()) {
                int brightest = -1;
                double most = 0.0;
                for (int u = 1; u + 1 < MASK_WIDTH; u++) {
                    double sum = 0.0;
                    for (int v = 0; v < MASK_HEIGHT; v++) {
                        for (int du = -1; du <= 1; du++) {
                            sum += std::abs((double)model.features.at<float>(v, u + du));
                        }
                    }
                    if (sum > most) {
                        most = sum;
                        brightest = u;
                    }
                }
                if (brightest >= 0) {
                    fitShift = -(brightest - MASK_WIDTH / 2 + 0.5 + MASK_SHIFT_CELLS) * model.cellSize;
                    placedByPeak = true;
                }
            }
        }
        result.fitted = fitted;

        // learn from this frame
        bool good = params_.learnFromContinuity
                ? (fish.likelihoodDistance >= 0.5 && fish.likelihoodMask >= params_.maskUpdateLikelihood)
                : fish.likelihood >= params_.maskUpdateLikelihood;
        bool turnedAround = f.havePrev && timeStamp > f.prevTime && timeStamp - f.prevTime < MAX_GAP_FOR_HEAD_CONTINUITY
                && std::cos(result.theta - f.prevTheta) < 0.0;
        bool headSure = agreement >= params_.minHeadVoteForLearning && !turnedAround && !reversed;
        if (params_.headSlowTime > 0.0) {
            // ... and the slow evidence must not speak against the heading; before there
            // is a model it has to speak for it
            headSure = headSure && (useMask ? f.slowEvidence >= 0.0
                    : (f.slowSeconds >= HEAD_SLOW_MIN_SECONDS && f.slowEvidence >= params_.headSlowReverse));
        }
        // not from one half of a shared candidate, nor with another fish near it
        bool alone = scored;
        for (int j = 0; j < (int)picks.size() && alone; j++) {
            if (j == index || picks[j].best < 0) continue;
            const FishEllipse& other = picks[j].shared ? picks[j].part.ellipse : picks[j].mine[picks[j].best].ellipse;
            alone = std::hypot(other.x - fish.ellipse.x, other.y - fish.ellipse.y)
                    > params_.learnClearance * std::max(1.0, result.a);
        }
        bool learn = useMask ? (good && headSure) : (!params_.learnNeedsHeadAtStart || headSure);
        learn = learn && !wall && alone;
        if (learn) {
            if (model.outlineFrames == 0) {
                model.cellSize = std::max(0.25, MASK_LENGTH_IN_SEMI_AXES * result.a / MASK_WIDTH);
                model.outline = cv::Mat::zeros(MASK_HEIGHT, MASK_WIDTH, CV_32F);
                f.learnedX = result.x;
                f.learnedY = result.y;
                f.movedSinceLearned = false;
                f.framesSinceLearned = f.eyeFramesSinceLearned = 0;
                f.stillSinceTime = timeStamp;
            }
            cv::Mat aligned, alignedFloat;
            sampleAligned(fish, result.theta, model.cellSize, aligned, fitShift);
            aligned.convertTo(alignedFloat, CV_32F, 1.0 / 255.0);
            double alpha = 1.0 / std::min(model.outlineFrames + 1, params_.maskAdaptFrames);
            cv::addWeighted(model.outline, 1.0 - alpha, alignedFloat, alpha, 0.0, model.outline);
            double logArea = std::log(std::max(1.0, result.area));
            double logElongation = std::log(result.a / std::max(0.5, result.b));
            model.meanLogArea = (1.0 - alpha) * model.meanLogArea + alpha * logArea;
            model.meanLogElongation = (1.0 - alpha) * model.meanLogElongation + alpha * logElongation;
            model.outlineFrames++;
            if (fish.ellipse.peak > 0.0) {
                double peakAlpha = 1.0 / std::min(model.peakFrames + 1, params_.maskAdaptFrames);
                model.meanLogPeak = (1.0 - peakAlpha) * model.meanLogPeak + peakAlpha * std::log(fish.ellipse.peak);
                model.peakFrames++;
            }
            cv::Mat gray;
            if (sampleAlignedGray(fish, result.theta, model.cellSize, gray, fitShift)) {
                if (model.featureFrames == 0) {
                    model.features = cv::Mat::zeros(MASK_HEIGHT, MASK_WIDTH, CV_32F);
                }
                double grayAlpha = 1.0 / std::min(model.featureFrames + 1, params_.maskAdaptFrames);
                cv::addWeighted(model.features, 1.0 - grayAlpha, gray, grayAlpha, 0.0, model.features);
                model.featureFrames++;
            }
        }
        result.maskFrames = model.outlineFrames;

        // What is tracked has mostly not had the size and shape of a fish for a
        // while: the wrong thing was learned. (The likelihood is no guide: the real
        // fish can stay below maskUpdateLikelihood for many seconds where it looks
        // different from where it was learned.)
        if (useMask) {
            f.sinceLearnedTime += dt;
        }
        if (useMask && params_.relearnAfter > 0.0) {
            double alpha = 1.0 - std::exp(-dt / params_.relearnAfter);
            f.fishLikeShare = (1.0 - alpha) * f.fishLikeShare + alpha * (fishLikeForBootstrap(fish) ? 1.0 : 0.0);
            if (f.sinceLearnedTime > params_.relearnAfter && f.fishLikeShare < RELEARN_FISH_LIKE_SHARE) {
                forgetFish(f);
                relearnCount_++;
                result.maskFrames = 0;
            }
        }
        // What is followed has not moved for mustMoveWithin: it is not the fish. The
        // place it stays at (learnedX, learnedY) moves on whenever it leaves it; this
        // also catches a ghost the track jumped to after the fish was learned.
        if (model.outlineFrames > 0 && std::hypot(result.x - f.learnedX, result.y - f.learnedY) > MOVED_SEMI_AXES * result.a) {
            f.learnedX = result.x;
            f.learnedY = result.y;
            f.stillSinceTime = timeStamp;
            f.framesSinceLearned = f.eyeFramesSinceLearned = 0;
            f.movedSinceLearned = true;
        }
        // a resting larva does not move either, but it shows its eyes; a ghost does not
        if (model.outlineFrames > 0) {
            f.framesSinceLearned++;
            if (fish.haveEyes) f.eyeFramesSinceLearned++;
        }
        bool showsEyes = f.framesSinceLearned > 0 && f.eyeFramesSinceLearned > EYES_SHARE_FOR_FISH * f.framesSinceLearned;
        bool still = params_.stillAnywhere ? timeStamp - f.stillSinceTime > params_.mustMoveWithin
                : (!f.movedSinceLearned && f.sinceLearnedTime > params_.mustMoveWithin);
        if (useMask && params_.mustMoveWithin > 0.0 && still && !showsEyes) {
            staticSpots_.push_back({f.learnedX, f.learnedY, 2.0 * result.a, timeStamp});
            forgetFish(f);
            relearnCount_++;
            result.maskFrames = 0;
            f.haveAnchor = false; // its background is no longer kept: the ghost fades
        }

        // The fish keeps its background, so that it does not fade while it rests. With
        // fadeRestingFish, a fish which has not left its place for longer than the fade
        // time fades like everything else: this also ends tracking of something which
        // is not a fish.
        if (!f.haveAnchor || std::hypot(result.x - f.anchorX, result.y - f.anchorY) > 2.0 * result.a) {
            f.haveAnchor = true;
            f.anchorX = result.x;
            f.anchorY = result.y;
            f.anchorTime = timeStamp;
        }
        if (!params_.fadeRestingFish || timeStamp - f.anchorTime < params_.bgFadeTime) {
            f.keepRect = keepRect(whole, model);
            f.keepTime = timeStamp;
            f.haveKeepRect = true;
            keep.push_back(f.keepRect);
        }

        // only a sure fish is where the next one is looked for: a doubtful one which
        // is something else would otherwise pull the search away from the fish
        if (!useMask || fish.likelihood >= params_.confirmLikelihood) {
            f.havePrev = true;
            f.prevX = result.x;
            f.prevY = result.y;
            f.prevTheta = result.theta;
            f.prevTime = timeStamp;
            f.prevA = result.a;
        }

        // The point of the fish which is reported
        double c = std::cos(result.theta), s = std::sin(result.theta);
        const double a = std::max(1.0, result.a);
        // the middle of the frame of its model (fitPosition), else the centre of its mass
        result.bodyX = result.x + fitShift * c;
        result.bodyY = result.y + fitShift * s;
        if (params_.headingFilterHz > 0.0) {
            // the heading reported is smoothed; the points along the fish are laid along it
            const double step = timeStamp - f.smoothThetaTime;
            const double turn = std::remainder(result.theta - f.smoothTheta, 2.0 * FISH_PI);
            if (!f.haveSmoothTheta || !followed || step <= 0.0 || step > MAX_GAP_FOR_HEAD_CONTINUITY
                    || std::abs(turn) > HEADING_FILTER_MAX_TURN) {
                // a new start, or turned to the other end: as it is
                f.smoothTheta = result.theta;
                f.smoothThetaRate = 0.0;
            }
            else {
                const double rateAlpha = 1.0 / (1.0 + 1.0 / (2.0 * FISH_PI * HEADING_FILTER_RATE_HZ * step));
                f.smoothThetaRate += rateAlpha * (turn / step - f.smoothThetaRate);
                const double cutOff = params_.headingFilterHz + params_.headingFilterBeta * std::abs(f.smoothThetaRate);
                const double alpha = 1.0 / (1.0 + 1.0 / (2.0 * FISH_PI * cutOff * step));
                f.smoothTheta = std::remainder(f.smoothTheta + alpha * turn, 2.0 * FISH_PI);
            }
            f.haveSmoothTheta = true;
            f.smoothThetaTime = timeStamp;
            result.theta = f.smoothTheta;
            c = std::cos(result.theta);
            s = std::sin(result.theta);
            if (params_.positionPoint == FISH_POSITION_HEAD) {
                // the head end: from the body point on along the smoothed heading
                result.x = result.bodyX - fitShift * c;
                result.y = result.bodyY - fitShift * s;
            }
        }
        // Its head end: the front end of its outline mask, laid on the fish where its
        // features are (fitPosition). Where the mask could not be laid on it in this
        // frame, as far ahead of the centre as it last was; before there is a mask, the
        // front end of the ellipse.
        {
            double front = f.haveHeadOffset ? f.headOffset : a;
            // (a fish forgotten above, in this frame, has no mask any more)
            if (useMask && !model.outline.empty() && (fitted || placedByPeak || !params_.fitPosition)) {
                for (int u = MASK_WIDTH - 1; u >= 0; u--) {
                    double most = 0.0;
                    for (int v = 0; v < MASK_HEIGHT; v++) {
                        most = std::max(most, (double)model.outline.at<float>(v, u));
                    }
                    if (most >= 0.5) {
                        front = fitShift + (u - MASK_WIDTH / 2 + 1.0 + MASK_SHIFT_CELLS) * model.cellSize;
                        if (!placedByPeak) {
                            f.headOffset = front;
                            f.haveHeadOffset = true;
                        }
                        break;
                    }
                }
            }
            // from the centre of the fish, laid along the heading reported
            result.headX = (result.bodyX - fitShift * c) + front * c;
            result.headY = (result.bodyY - fitShift * s) + front * s;
        }
        if (params_.positionPoint == FISH_POSITION_EYES) {
            // between its eyes. Where they are not seen, where they were within the fish
            // (along and across its axis) while they were seen.
            result.centerX = result.x;
            result.centerY = result.y;
            if (fish.haveEyes) {
                double dx = fish.eyeX - result.x, dy = fish.eyeY - result.y;
                double along = (dx * c + dy * s) / a;
                double across = (-dx * s + dy * c) / a;
                if (along > 0.0) {
                    // on the head side: learn where the eyes are within the fish
                    double w = 1.0 / std::min(model.eyesSeenFrames + 1, EYES_POSITION_FRAMES);
                    model.eyesAlongMean += w * (along - model.eyesAlongMean);
                    model.eyesAcrossMean += w * (across - model.eyesAcrossMean);
                    model.eyesSeenFrames++;
                }
                result.x = fish.eyeX;
                result.y = fish.eyeY;
                result.eyesSeen = true;
            }
            else {
                result.x += a * (model.eyesAlongMean * c - model.eyesAcrossMean * s);
                result.y += a * (model.eyesAlongMean * s + model.eyesAcrossMean * c);
            }
        }
        else if (params_.positionPoint == FISH_POSITION_HEAD) {
            result.x = result.headX;
            result.y = result.headY;
        }
        else if (params_.positionPoint == FISH_POSITION_BODY) {
            // the middle of the model of the fish laid on it by its features (fitPosition):
            // the steadiest point of a fish whose faint ends come and go
            result.x = result.bodyX;
            result.y = result.bodyY;
        }
        // FISH_POSITION_CENTER: x, y is the centre of its mass, as the candidate has it
        return result;
    }

    FishEllipse FishTracker::track(const cv::Mat& frame, double timeStamp)
    {
        return trackAll(frame, timeStamp)[0];
    }

    std::vector<FishEllipse> FishTracker::trackAll(const cv::Mat& frameIn, double timeStamp)
    {
        const int nFish = std::max(1, params_.numFish);
        if ((int)fish_.size() != nFish) {
            fish_.assign(nFish, FishTrack());
        }
        std::vector<FishEllipse> results(nFish);
        for (int i = 0; i < nFish; i++) {
            results[i].maskFrames = fish_[i].model.outlineFrames;
        }
        if (!ready_ || frameIn.size() != imageSize_ || frameIn.type() != CV_8UC1) {
            return results;
        }
        // pulsed light: an unlit frame is not tracked and changes nothing
        const cv::Mat* lit = litFrame(frameIn);
        if (lit == nullptr) {
            return results;
        }
        const cv::Mat& frame = *lit;

        // 1. foreground mask
        double scale;
        cv::Point offset;
        bool refine;
        foreground(frame, scale, offset, refine);

        // 2. candidates. The small mask misses the border of the fish, so half the
        // area is enough there if the candidates are fitted at full resolution.
        double minAreaMask = std::max(1.0, (refine ? 0.5 : 1.0) * params_.minArea / (scale * scale));
        std::vector<Candidate> candidates;
        findCandidates(frame, mask_, scale, offset, minAreaMask, refine, timeStamp, candidates);
        // which candidates are seen to move (all of them, before any is dropped), and
        // without the mirror images in the glass
        if (params_.moveToAcquireAfter > 0.0 || params_.stealAfterStill > 0.0) {
            followCandidates(candidates, timeStamp);
        }
        dropReflections(candidates);
        double dt = haveTrackTime_ ? std::max(0.0, std::min(0.5, timeStamp - lastTrackTime_)) : 0.0;
        haveTrackTime_ = true;
        lastTrackTime_ = timeStamp;
        lastCandidates_.clear();
        frameCandidates_.clear();
        for (const Candidate& c : candidates) {
            FishEllipse e = c.ellipse;
            e.likelihood = c.moving ? 1.0 : 0.0; // for tests: seen to move
            frameCandidates_.push_back(e);
        }

        // loadModels: a model from a file is tried for LOADED_MODEL_TRY_SECONDS. If its
        // fish is then found with it in fewer than LOADED_MODEL_MIN_FOUND of the frames,
        // it is not the model of this fish as it looks now (other fish in the tank,
        // another light): it is dropped and the fish is learned as without a file,
        // which finds it within a few frames.
        for (FishTrack& f : fish_) {
            if (!f.modelLoaded) continue;
            if (!f.haveLoadedSince) {
                f.haveLoadedSince = true;
                f.loadedSince = timeStamp;
                f.loadedFrames = f.loadedFound = 0;
            }
            else if (timeStamp - f.loadedSince >= LOADED_MODEL_TRY_SECONDS) {
                f.modelLoaded = false;
                if (f.loadedFound < LOADED_MODEL_MIN_FOUND * f.loadedFrames) {
                    forgetFish(f);
                    loadedModelsDropped_++;
                }
            }
        }

        // 3. each fish chooses among the candidates it can be; where two chose the
        // same one, the choice is made for all of them together
        haveKnownArea_ = false;
        if (nFish > 1) {
            // the size of a fish, from those whose model is built
            double sum = 0.0;
            int n = 0;
            for (const FishTrack& f : fish_) {
                if (f.model.outlineFrames >= MASK_BOOTSTRAP_FRAMES) {
                    sum += f.model.meanLogArea;
                    n++;
                }
            }
            if (n > 0) {
                haveKnownArea_ = true;
                knownLogArea_ = sum / n;
            }
        }
        std::vector<Pick> picks(nFish);
        for (int i = 0; i < nFish; i++) {
            chooseFor(fish_[i], candidates, timeStamp, picks[i]);
        }
        if (nFish > 1) {
            resolveConflicts(picks, candidates);
            // A candidate another fish took is no place this fish can have been: its
            // paths do not go on from there. (Otherwise the other fish, where it looks
            // more like the model of this one than this one does, stays the cheapest
            // path of this fish for good, and its own candidate is never taken.)
            for (int i = 0; i < nFish; i++) {
                const Pick& p = picks[i];
                std::vector<PathState>& states = fish_[i].pathStates;
                if (!(params_.pathTracking && p.useMask) || states.size() != p.mine.size()) {
                    continue;
                }
                std::vector<PathState> own;
                for (size_t m = 0; m < states.size(); m++) {
                    bool taken = false;
                    for (int j = 0; j < nFish && !taken; j++) {
                        taken = j != i && picks[j].best >= 0 && picks[j].origin[picks[j].best] == p.origin[m]
                                && p.best != (int)m;
                    }
                    if (!taken) {
                        own.push_back(states[m]);
                    }
                }
                states.swap(own);
            }
        }

        if (params_.stealAfterStill > 0.0) {
            giveWayToMovers(picks, candidates, timeStamp);
        }

        // 4. the fish found, and what is learned from the frame
        std::vector<cv::Rect> keep;
        for (int i = 0; i < nFish; i++) {
            if (picks[i].best >= 0) {
                results[i] = finishFor(i, picks, frame, timeStamp, dt, keep);
            }
        }
        if (params_.bgKeepLost > 0.0) {
            // a fish which is not found keeps the background where it was last found for
            // a while: one which rests there would fade into it, and never be found again
            for (int i = 0; i < nFish; i++) {
                const FishTrack& f = fish_[i];
                if (!results[i].found && f.haveKeepRect && timeStamp >= f.keepTime && timeStamp - f.keepTime <= params_.bgKeepLost) {
                    keep.push_back(f.keepRect);
                }
            }
        }
        updateBackground(frame, timeStamp, keep);

        // 5. a fish which is not found is carried along its path for a short while
        // (predictFor): it is where it would be at its last speed. It is not found
        // (found stays false) but predicted.
        for (int i = 0; i < nFish; i++) {
            FishTrack& f = fish_[i];
            if (f.modelLoaded) {
                f.loadedFrames++;
                if (results[i].found) f.loadedFound++;
            }
            if (results[i].found) {
                const FishEllipse& now = results[i];
                if (f.haveLastResult && timeStamp > f.lastResultTime && timeStamp - f.lastResultTime < PREDICT_SPEED_MAX_GAP) {
                    double dtFound = timeStamp - f.lastResultTime;
                    double vx = (now.bodyX - f.lastResult.bodyX) / dtFound;
                    double vy = (now.bodyY - f.lastResult.bodyY) / dtFound;
                    // over a few frames: the single steps jitter
                    double w = f.haveSpeed ? 1.0 - std::exp(-dtFound / PREDICT_SPEED_TIME) : 1.0;
                    f.speedX += w * (vx - f.speedX);
                    f.speedY += w * (vy - f.speedY);
                    f.haveSpeed = true;
                }
                else {
                    f.speedX = f.speedY = 0.0;
                    f.haveSpeed = false;
                }
                f.lastResult = now;
                f.lastResultTime = timeStamp;
                f.haveLastResult = true;
            }
            else if (params_.predictFor > 0.0 && f.haveLastResult && f.haveFound && timeStamp > f.lastResultTime
                    && timeStamp - f.lastResultTime <= params_.predictFor) {
                FishEllipse guess = f.lastResult;
                double ahead = timeStamp - f.lastResultTime;
                double sx = f.haveSpeed ? f.speedX : 0.0;
                double sy = f.haveSpeed ? f.speedY : 0.0;
                double speed = std::hypot(sx, sy);
                if (params_.maxSpeed > 0.0 && speed > params_.maxSpeed) {
                    sx *= params_.maxSpeed / speed;
                    sy *= params_.maxSpeed / speed;
                }
                guess.x += sx * ahead;
                guess.y += sy * ahead;
                guess.centerX += sx * ahead;
                guess.centerY += sy * ahead;
                guess.bodyX += sx * ahead;
                guess.bodyY += sy * ahead;
                guess.headX += sx * ahead;
                guess.headY += sy * ahead;
                guess.found = false;
                guess.predicted = true;
                guess.eyesSeen = false;
                guess.fitted = false;
                guess.shared = false;
                guess.maskFrames = results[i].maskFrames;
                results[i] = guess;
            }
        }
        return results;
    }

    const cv::Mat& FishTracker::getFishOutline(int i) const
    {
        static const cv::Mat none;
        return i >= 0 && i < (int)fish_.size() ? fish_[i].model.outline : none;
    }

    const cv::Mat& FishTracker::getFishFeatures(int i) const
    {
        static const cv::Mat none;
        return i >= 0 && i < (int)fish_.size() ? fish_[i].model.features : none;
    }

    bool FishTracker::saveModels(const std::string& path) const
    {
        bool any = false;
        for (const FishTrack& f : fish_) {
            any = any || f.model.outlineFrames >= MASK_BOOTSTRAP_FRAMES;
        }
        if (!any) {
            return false;
        }
        try {
            cv::FileStorage fs(path, cv::FileStorage::WRITE);
            if (!fs.isOpened()) {
                return false;
            }
            fs << "format" << MODEL_FILE_FORMAT << "version" << MODEL_FILE_VERSION;
            fs << "fishType" << fishTypeToString(params_.fishType);
            fs << "maskWidth" << MASK_WIDTH << "maskHeight" << MASK_HEIGHT;
            fs << "fish" << "[";
            for (const FishTrack& f : fish_) {
                const FishModel& m = f.model;
                fs << "{";
                fs << "outlineFrames" << m.outlineFrames << "featureFrames" << m.featureFrames;
                fs << "cellSize" << m.cellSize;
                fs << "meanLogPeak" << m.meanLogPeak << "peakFrames" << m.peakFrames;
                fs << "meanLogArea" << m.meanLogArea << "meanLogElongation" << m.meanLogElongation;
                fs << "eyesAlongMean" << m.eyesAlongMean << "eyesAcrossMean" << m.eyesAcrossMean;
                fs << "eyesSeenFrames" << m.eyesSeenFrames;
                fs << "outline" << m.outline << "features" << m.features;
                fs << "}";
            }
            fs << "]";
            fs.release();
        }
        catch (const cv::Exception&) {
            return false;
        }
        return true;
    }

    bool FishTracker::loadModels(const std::string& path)
    {
        const int nFish = std::max(1, params_.numFish);
        std::vector<FishModel> models;
        try {
            cv::FileStorage fs(path, cv::FileStorage::READ);
            if (!fs.isOpened()) {
                return false;
            }
            std::string format, fishType;
            int version = 0, width = 0, height = 0;
            fs["format"] >> format;
            fs["version"] >> version;
            fs["fishType"] >> fishType;
            fs["maskWidth"] >> width;
            fs["maskHeight"] >> height;
            if (format != MODEL_FILE_FORMAT || version != MODEL_FILE_VERSION || width != MASK_WIDTH || height != MASK_HEIGHT
                    || fishType != fishTypeToString(params_.fishType)) {
                return false;
            }
            cv::FileNode list = fs["fish"];
            if (list.type() != cv::FileNode::SEQ || (int)list.size() != nFish) {
                return false;
            }
            for (cv::FileNodeIterator it = list.begin(); it != list.end(); ++it) {
                FishModel m;
                (*it)["outlineFrames"] >> m.outlineFrames;
                (*it)["featureFrames"] >> m.featureFrames;
                (*it)["cellSize"] >> m.cellSize;
                (*it)["meanLogPeak"] >> m.meanLogPeak;
                (*it)["peakFrames"] >> m.peakFrames;
                (*it)["meanLogArea"] >> m.meanLogArea;
                (*it)["meanLogElongation"] >> m.meanLogElongation;
                (*it)["eyesAlongMean"] >> m.eyesAlongMean;
                (*it)["eyesAcrossMean"] >> m.eyesAcrossMean;
                (*it)["eyesSeenFrames"] >> m.eyesSeenFrames;
                (*it)["outline"] >> m.outline;
                (*it)["features"] >> m.features;
                const bool none = m.outlineFrames == 0 && m.outline.empty();
                const bool outlineOk = m.outline.rows == MASK_HEIGHT && m.outline.cols == MASK_WIDTH && m.outline.type() == CV_32F;
                const bool featuresOk = m.features.empty()
                        || (m.features.rows == MASK_HEIGHT && m.features.cols == MASK_WIDTH && m.features.type() == CV_32F);
                if (!none && (!outlineOk || !featuresOk || !(m.cellSize > 0.0) || m.outlineFrames < 0)) {
                    return false;
                }
                models.push_back(none ? FishModel() : m);
            }
        }
        catch (const cv::Exception&) {
            return false;
        }
        fish_.assign(nFish, FishTrack());
        for (int i = 0; i < nFish; i++) {
            fish_[i].model = models[i];
            fish_[i].modelLoaded = models[i].outlineFrames >= MASK_BOOTSTRAP_FRAMES;
        }
        return true;
    }

    int FishTracker::getFishModelFrames(int i) const
    {
        return i >= 0 && i < (int)fish_.size() ? fish_[i].model.outlineFrames : 0;
    }

    const FishModel& FishTracker::getModel(int i) const
    {
        static const FishModel none;
        return i >= 0 && i < (int)fish_.size() ? fish_[i].model : none;
    }

    double FishTracker::tailVote(const cv::Mat& frame, double cx, double cy, double axis, double a) const
    {
        const double c = std::cos(axis);
        const double s = std::sin(axis);
        const double from = TAIL_FROM * a;
        const double to = TAIL_TO * a;
        double sum[2] = {0.0, 0.0}, sum2[2] = {0.0, 0.0}, count[2] = {0.0, 0.0};
        for (int end = 0; end < 2; end++) {
            const double dir = end == 0 ? 1.0 : -1.0;
            for (double t = from; t <= to; t += 1.0) {
                for (int w = -TAIL_HALF_WIDTH; w <= TAIL_HALF_WIDTH; w++) {
                    int x = cvRound(cx + dir * t * c - w * s);
                    int y = cvRound(cy + dir * t * s + w * c);
                    if (x < 0 || y < 0 || x >= frame.cols || y >= frame.rows) continue;
                    if (!roiOutside_.empty() && roiOutside_.at<uchar>(y, x)) continue;
                    int d = (int)frame.at<uchar>(y, x) - (int)bgFull_.at<uchar>(y, x);
                    if (params_.fishVsBgMode == FISH_DARKER_THAN_BG) d = -d;
                    else if (params_.fishVsBgMode == FISH_ANY_DIFFERENCE_BG) d = std::abs(d);
                    sum[end] += d;
                    sum2[end] += (double)d * d;
                    count[end] += 1.0;
                }
            }
        }
        if (count[0] < 2.0 || count[1] < 2.0) {
            return 0.0;
        }
        double mean[2], var[2];
        for (int end = 0; end < 2; end++) {
            mean[end] = sum[end] / count[end];
            var[end] = std::max(0.0, sum2[end] / count[end] - mean[end] * mean[end]);
        }
        double se = std::sqrt(var[0] / count[0] + var[1] / count[1]);
        // the tail is where the mean is larger: the head is at the other end
        double z = (mean[1] - mean[0]) / std::max(0.05, se);
        return std::max(-1.0, std::min(1.0, z / TAIL_Z_FULL));
    }

    // Two fish touching each other in one candidate: 2-means of its pixels (weighted
    // by their contrast where it is known), started at where0 and where1. Each
    // part gets its ellipse (x, y the centre of its mass, centerX, centerY the centre
    // of its pixels) and the shift of its mass along its axis.
    void FishTracker::splitCandidate(const Candidate& candidate, cv::Point2d where0, cv::Point2d where1,
            Candidate& part0, Candidate& part1) const
    {
        const bool weighted = !candidate.diff.empty() && candidate.diff.size() == candidate.blob.size();
        std::vector<cv::Point2d> points;
        std::vector<double> weights;
        for (int v = 0; v < candidate.blob.rows; v++) {
            const uchar* b = candidate.blob.ptr<uchar>(v);
            const uchar* d = weighted ? candidate.diff.ptr<uchar>(v) : nullptr;
            for (int u = 0; u < candidate.blob.cols; u++) {
                if (b[u]) {
                    points.emplace_back(candidate.originX + u * candidate.scale, candidate.originY + v * candidate.scale);
                    weights.push_back(weighted ? std::max(1.0, (double)d[u]) : 1.0);
                }
            }
        }
        cv::Point2d means[2] = {where0, where1};
        std::vector<int> labels(points.size(), 0);
        for (int iteration = 0; iteration < SPLIT_ITERATIONS; iteration++) {
            cv::Point2d sum[2];
            double sumWeight[2] = {0.0, 0.0};
            for (size_t j = 0; j < points.size(); j++) {
                cv::Point2d d0 = points[j] - means[0];
                cv::Point2d d1 = points[j] - means[1];
                int q = d1.dot(d1) < d0.dot(d0) ? 1 : 0;
                labels[j] = q;
                sum[q] += weights[j] * points[j];
                sumWeight[q] += weights[j];
            }
            for (int q = 0; q < 2; q++) {
                if (sumWeight[q] > 0.0) {
                    means[q] = sum[q] * (1.0 / sumWeight[q]);
                }
            }
        }
        Candidate* parts[2] = {&part0, &part1};
        for (int q = 0; q < 2; q++) {
            Candidate& part = *parts[q];
            part = Candidate();
            double n = 0.0, ux = 0.0, uy = 0.0, sw = 0.0, wx = 0.0, wy = 0.0;
            for (size_t j = 0; j < points.size(); j++) {
                if (labels[j] != q) continue;
                n += 1.0;
                ux += points[j].x;
                uy += points[j].y;
                sw += weights[j];
                wx += weights[j] * points[j].x;
                wy += weights[j] * points[j].y;
            }
            if (n < 1.0) {
                continue; // found stays false
            }
            ux /= n;
            uy /= n;
            double cxx = 0.0, cyy = 0.0, cxy = 0.0;
            for (size_t j = 0; j < points.size(); j++) {
                if (labels[j] != q) continue;
                double dx = points[j].x - ux;
                double dy = points[j].y - uy;
                cxx += dx * dx;
                cyy += dy * dy;
                cxy += dx * dy;
            }
            cxx /= n;
            cyy /= n;
            cxy /= n;
            double common = std::sqrt((cxx - cyy) * (cxx - cyy) + 4.0 * cxy * cxy);
            double lambda1 = (cxx + cyy + common) / 2.0;
            double lambda2 = std::max(0.0, (cxx + cyy - common) / 2.0);
            FishEllipse& ell = part.ellipse;
            ell.found = true;
            ell.centerX = ux;
            ell.centerY = uy;
            ell.x = wx / sw;
            ell.y = wy / sw;
            ell.a = 2.0 * std::sqrt(lambda1);
            ell.b = 2.0 * std::sqrt(lambda2);
            ell.theta = 0.5 * std::atan2(2.0 * cxy, cxx - cyy);
            ell.area = n * candidate.scale * candidate.scale;
            part.darkShift = ((ell.x - ux) * std::cos(ell.theta) + (ell.y - uy) * std::sin(ell.theta)) / std::max(1.0, ell.a);
            part.haveDarkShift = weighted;
            part.contrast = candidate.contrast;
        }
    }

    cv::Mat medianOfImages(const std::vector<cv::Mat>& images)
    {
        cv::Mat median;
        if (images.empty()) {
            return median;
        }
        const int n = (int)images.size();
        median.create(images[0].size(), CV_8UC1);
        cv::parallel_for_(cv::Range(0, median.rows), [&](const cv::Range& range) {
            std::vector<uchar> values(n);
            std::vector<const uchar*> rows(n);
            for (int y = range.start; y < range.end; y++) {
                for (int i = 0; i < n; i++) {
                    rows[i] = images[i].ptr<uchar>(y);
                }
                uchar* dst = median.ptr<uchar>(y);
                for (int x = 0; x < median.cols; x++) {
                    for (int i = 0; i < n; i++) {
                        values[i] = rows[i][x];
                    }
                    std::nth_element(values.begin(), values.begin() + n / 2, values.end());
                    dst[x] = values[n / 2];
                }
            }
        });
        return median;
    }

    namespace
    {
        // per row (or column) median brightness
        std::vector<double> medianProfile(const cv::Mat& image, bool columns)
        {
            int len = columns ? image.cols : image.rows;
            std::vector<double> profile(len);
            std::vector<uchar> values;
            for (int i = 0; i < len; i++) {
                cv::Mat line = (columns ? image.col(i) : image.row(i)).clone();
                values.assign(line.begin<uchar>(), line.end<uchar>());
                std::nth_element(values.begin(), values.begin() + values.size() / 2, values.end());
                profile[i] = values[values.size() / 2];
            }
            return profile;
        }

        // From the centre outwards, the rows (columns) brighter than a quarter of the
        // way from the darkest one to the centre of the image
        void litExtent(const cv::Mat& image, bool columns, int& lo, int& hi)
        {
            std::vector<double> p = medianProfile(image, columns);
            int len = (int)p.size();
            double darkest = *std::min_element(p.begin(), p.end());
            std::vector<double> centre(p.begin() + len / 4, p.begin() + 3 * len / 4);
            std::nth_element(centre.begin(), centre.begin() + centre.size() / 2, centre.end());
            double threshold = darkest + 0.25 * (centre[centre.size() / 2] - darkest);
            lo = hi = len / 2;
            for (int i = len / 2; i >= 0 && p[i] > threshold; i--) lo = i;
            for (int i = len / 2; i < len && p[i] > threshold; i++) hi = i;
        }

        int strongestIn(const std::vector<double>& p, int from, int to)
        {
            from = std::max(0, from);
            to = std::min((int)p.size(), to);
            int best = from;
            for (int i = from; i < to; i++) {
                if (p[i] > p[best]) best = i;
            }
            return best;
        }
    }

    cv::Rect autoFitRoi(const cv::Mat& background)
    {
        if (background.empty() || background.type() != CV_8UC1) {
            return cv::Rect();
        }
        const int n = std::max(1, std::max(background.cols, background.rows) / 600);
        cv::Mat small, blurred;
        cv::resize(background, small, cv::Size(background.cols / n, background.rows / n), 0, 0, cv::INTER_AREA);
        cv::GaussianBlur(small, blurred, cv::Size(0, 0), 3);
        if (blurred.cols < 20 || blurred.rows < 20) {
            return cv::Rect();
        }

        // the lit tank
        int x0, x1, y0, y1;
        litExtent(blurred, true, x0, x1);
        litExtent(blurred, false, y0, y1);
        cv::Rect outer(x0, y0, x1 - x0 + 1, y1 - y0 + 1);
        if (outer.width < blurred.cols / 4 || outer.height < blurred.rows / 4) {
            return cv::Rect();
        }

        // Its walls: the strongest straight edge parallel to each side, in the outer
        // 15 % but not at the border itself. The profiles average the gradient over
        // the middle half of the tank, so only long straight edges stand out.
        cv::Mat gx, gy;
        cv::Sobel(blurred, gx, CV_32F, 1, 0);
        cv::Sobel(blurred, gy, CV_32F, 0, 1);
        gx = cv::abs(gx);
        gy = cv::abs(gy);
        cv::Mat px, py;
        cv::reduce(gx(cv::Rect(outer.x, outer.y + outer.height / 4, outer.width, outer.height / 2)), px, 0, cv::REDUCE_AVG, CV_64F);
        cv::reduce(gy(cv::Rect(outer.x + outer.width / 4, outer.y, outer.width / 2, outer.height)), py, 1, cv::REDUCE_AVG, CV_64F);
        std::vector<double> profileX(px.begin<double>(), px.end<double>());
        std::vector<double> profileY(py.begin<double>(), py.end<double>());
        int bandX = std::max(3, outer.width * 15 / 100), skipX = std::max(1, outer.width * 3 / 100);
        int bandY = std::max(3, outer.height * 15 / 100), skipY = std::max(1, outer.height * 3 / 100);
        int left = strongestIn(profileX, skipX, bandX);
        int right = strongestIn(profileX, outer.width - bandX, outer.width - skipX);
        int top = strongestIn(profileY, skipY, bandY);
        int bottom = strongestIn(profileY, outer.height - bandY, outer.height - skipY);
        const int margin = 2; // inside the wall
        cv::Rect inner(outer.x + left + margin, outer.y + top + margin,
                right - left - 2 * margin, bottom - top - 2 * margin);
        if (inner.width < outer.width / 2 || inner.height < outer.height / 2) {
            inner = outer; // no walls found: the lit area
        }
        cv::Rect roi(inner.x * n, inner.y * n, inner.width * n, inner.height * n);
        return roi & cv::Rect(0, 0, background.cols, background.rows);
    }
}
