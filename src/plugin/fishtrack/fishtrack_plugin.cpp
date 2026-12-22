#include "fishtrack_plugin.hpp"
#include "camera_window.hpp"
#include <opencv2/imgproc/imgproc.hpp>
#include <opencv2/imgcodecs.hpp>
#include <QCheckBox>
#include <QLineF>
#include <QPainter>
#include <QComboBox>
#include <QDateTime>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFontMetrics>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QPolygonF>
#include <QJsonDocument>
#include <QJsonObject>
#include <QApplication>
#include <QLabel>
#include <QMouseEvent>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>
#include <opencv2/videoio.hpp>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include <cmath>
#include <cstdio>

namespace bias
{
    const QString FishTrackPlugin::PLUGIN_NAME = QString("FishTrack");
    const QString FishTrackPlugin::PLUGIN_DISPLAY_NAME = QString("Fish Track");
    const QString FishTrackPlugin::LOG_FILE_EXTENSION = QString("json");
    const QString FishTrackPlugin::LOG_FILE_POSTFIX = QString("fishtrack");

    // Frames kept for the background image. When this many are collected, every
    // second one is dropped and the interval between frames is doubled, so memory
    // stays bounded for a capture of any length.
    const int FishTrackPlugin::MAX_BG_FRAMES = 31;
    const double FishTrackPlugin::MOTION_PLOT_SECONDS = 300.0;

    static const int PREVIEW_LOCK_TRY_MS = 1;
    static const int STATS_TIMER_MS = 500;

    // Outline of the ROI in an image which is the full image times scale: where the
    // fish is looked for, so with the border moved inwards by roiInset
    static void drawRoi(cv::Mat& image, const FishTrackParams& params, double scale, const cv::Scalar& color, int thickness)
    {
        const double inset = std::max(0.0, params.roiInset);
        if (params.roiType == FISH_ROI_CIRCLE) {
            cv::circle(image, cv::Point(cvRound(params.roiCenterX * scale), cvRound(params.roiCenterY * scale)),
                    std::max(0, cvRound((params.roiRadius - inset) * scale)), color, thickness, cv::LINE_AA);
        }
        else if (params.roiType == FISH_ROI_RECTANGLE) {
            cv::rectangle(image, cv::Point(cvRound((params.roiLeft + inset) * scale), cvRound((params.roiTop + inset) * scale)),
                    cv::Point(cvRound((params.roiLeft + params.roiWidth - inset) * scale),
                        cvRound((params.roiTop + params.roiHeight - inset) * scale)),
                    color, thickness, cv::LINE_AA);
        }
        else if (params.roiType == FISH_ROI_CORNERS) {
            std::vector<cv::Point> outline;
            for (const cv::Point2d& p : fishRoiPolygon(params, true)) {
                outline.push_back(cv::Point(cvRound(p.x * scale), cvRound(p.y * scale)));
            }
            if (outline.size() >= 3) {
                cv::polylines(image, std::vector<std::vector<cv::Point>>(1, outline), true, color, thickness, cv::LINE_AA);
            }
        }
    }

    // The ROI in the coordinates of a part of the image which starts at offset
    static FishTrackParams shiftRoi(FishTrackParams params, cv::Point offset)
    {
        params.roiCenterX -= offset.x;
        params.roiCenterY -= offset.y;
        params.roiLeft -= offset.x;
        params.roiTop -= offset.y;
        for (cv::Point2d& corner : params.roiCorners) {
            corner.x -= offset.x;
            corner.y -= offset.y;
        }
        params.tankLeft -= offset.x;
        params.tankTop -= offset.y;
        return params;
    }

    // ROI "four corners": the corners of the area are the origin points
    static void setRoiCorners(FishTrackConfig& config)
    {
        config.track.roiCorners.clear();
        if (config.track.roiType == FISH_ROI_CORNERS) {
            for (const QPointF& p : config.originPoints) {
                config.track.roiCorners.push_back(cv::Point2d(p.x(), p.y()));
            }
        }
    }

    // Writes background images to one video file (Motion JPEG in an AVI container,
    // one image per second of video) on a thread of its own: compressing an image
    // of the camera takes longer than the time between two frames.
    class BgVideoWriter
    {
        public:

            BgVideoWriter(const std::string& path, cv::Size size) : path_(path), size_(size), done_(false), nWritten_(0)
            {
                thread_ = std::thread([this]() { run(); });
            }

            ~BgVideoWriter()
            {
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    done_ = true;
                }
                condition_.notify_one();
                thread_.join();
            }

            // image must not be changed afterwards (pass a copy)
            void push(const cv::Mat& image)
            {
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    queue_.push_back(image);
                }
                condition_.notify_one();
            }

            int getNumWritten()
            {
                std::lock_guard<std::mutex> lock(mutex_);
                return nWritten_;
            }

        private:

            void run()
            {
                cv::VideoWriter writer;
                bool failed = false;
                while (true) {
                    cv::Mat image;
                    {
                        std::unique_lock<std::mutex> lock(mutex_);
                        condition_.wait(lock, [this]() { return done_ || !queue_.empty(); });
                        if (queue_.empty()) {
                            break; // done
                        }
                        image = queue_.front();
                        queue_.pop_front();
                    }
                    if (failed) {
                        continue;
                    }
                    try {
                        if (!writer.isOpened()) {
                            writer.open(path_, cv::CAP_OPENCV_MJPEG, cv::VideoWriter::fourcc('M', 'J', 'P', 'G'), 1.0, size_, true);
                            if (!writer.isOpened()) {
                                fprintf(stderr, "FishTrack: could not open background video %s\n", path_.c_str());
                                failed = true;
                                continue;
                            }
                            writer.set(cv::VIDEOWRITER_PROP_QUALITY, 95);
                        }
                        // OpenCV's MJPEG encoder fails on large greyscale frames
                        // (assertion in put_bits) and writes them correctly as colour
                        cv::Mat colorImage;
                        cv::cvtColor(image, colorImage, cv::COLOR_GRAY2BGR);
                        writer.write(colorImage);
                        std::lock_guard<std::mutex> lock(mutex_);
                        nWritten_++;
                    }
                    catch (const cv::Exception& e) {
                        fprintf(stderr, "FishTrack: error writing background video: %s\n", e.what());
                        failed = true;
                    }
                }
            }

            std::string path_;
            cv::Size size_;
            std::thread thread_;
            std::mutex mutex_;
            std::condition_variable condition_;
            std::deque<cv::Mat> queue_;
            bool done_;
            int nWritten_;
    };

    QString fishTrackResultToJson(const FishTrackResult& result)
    {
        const FishEllipse& ell = result.ellipse;
        QString json = QString("{");
        json += QString("\"frame\": %1,").arg(result.frame);
        json += QString("\"timestamp\": %1,").arg(result.trackedTime);
        json += QString("\"capture_time\": %1,").arg(result.captureTime, 0, 'f', 6);
        json += QString("\"found\": %1,").arg(ell.found ? "true" : "false");
        json += QString("\"lit\": %1,").arg(result.lit ? "true" : "false");
        // with an origin: from it, x to the right, y up, so theta turns the other way
        double x = result.haveOrigin ? ell.x - result.originX : ell.x;
        double y = result.haveOrigin ? result.originY - ell.y : ell.y;
        double theta = result.haveOrigin ? -ell.theta : ell.theta;
        // not found: null (JSON's NA), as 0 is a valid position with an origin
        auto number = [&](double value, int decimals) {
            return (ell.found || ell.predicted) ? QString::number(value, 'f', decimals) : QString("null");
        };
        json += QString("\"x\": %1,").arg(number(x, 3));
        json += QString("\"y\": %1,").arg(number(y, 3));
        json += QString("\"a\": %1,").arg(number(ell.a, 3));
        json += QString("\"b\": %1,").arg(number(ell.b, 3));
        json += QString("\"theta\": %1,").arg(number(theta, 5));
        json += QString("\"area\": %1,").arg(number(ell.area, 0));
        json += QString("\"likelihood_fish\": %1,").arg(ell.likelihoodFish, 0, 'f', 4);
        json += QString("\"likelihood_mask\": %1,").arg(ell.likelihoodMask, 0, 'f', 4);
        json += QString("\"likelihood\": %1,").arg(ell.likelihood, 0, 'f', 4);
        json += QString("\"mask_frames\": %1,").arg(ell.maskFrames);
        // not found, but carried along its path (predictFor): x, y are where it would be
        json += QString("\"predicted\": %1,").arg(ell.predicted ? "true" : "false");
        if (result.fishes.size() > 1) {
            // all fish: the fields above are those of the first
            int nFound = 0;
            QStringList fishJson;
            for (const FishEllipse& fish : result.fishes) {
                nFound += fish.found ? 1 : 0;
                auto value = [&](double v, int decimals) {
                    return (fish.found || fish.predicted) ? QString::number(v, 'f', decimals) : QString("null");
                };
                double fx = result.haveOrigin ? fish.x - result.originX : fish.x;
                double fy = result.haveOrigin ? result.originY - fish.y : fish.y;
                double ftheta = result.haveOrigin ? -fish.theta : fish.theta;
                // the centre of its blob as well: x, y is the point set by positionPoint
                double cx = result.haveOrigin ? fish.centerX - result.originX : fish.centerX;
                double cy = result.haveOrigin ? result.originY - fish.centerY : fish.centerY;
                // ... and the middle of its model laid on it (the centre of its blob where there is none)
                double bx = result.haveOrigin ? fish.bodyX - result.originX : fish.bodyX;
                double by = result.haveOrigin ? result.originY - fish.bodyY : fish.bodyY;
                // ... and its head end
                double hx = result.haveOrigin ? fish.headX - result.originX : fish.headX;
                double hy = result.haveOrigin ? result.originY - fish.headY : fish.headY;
                fishJson << QString("{\"found\": %1,\"x\": %2,\"y\": %3,\"a\": %4,\"b\": %5,\"theta\": %6,\"area\": %7,\"likelihood\": %8,\"center_x\": %9,\"center_y\": %10,\"predicted\": %11,\"body_x\": %12,\"body_y\": %13,\"head_x\": %14,\"head_y\": %15}")
                        .arg(fish.found ? "true" : "false").arg(value(fx, 3)).arg(value(fy, 3)).arg(value(fish.a, 3))
                        .arg(value(fish.b, 3)).arg(value(ftheta, 5)).arg(value(fish.area, 0)).arg(fish.likelihood, 0, 'f', 4)
                        .arg(value(cx, 3)).arg(value(cy, 3)).arg(fish.predicted ? "true" : "false")
                        .arg(value(bx, 3)).arg(value(by, 3)).arg(value(hx, 3)).arg(value(hy, 3));
            }
            json += QString("\"n_found\": %1,").arg(nFound);
            json += QString("\"fish\": [%1],").arg(fishJson.join(","));
        }
        json += QString("\"proc_ms\": %1").arg(result.procMs, 0, 'f', 3);
        json += QString("}");
        return json;
    }

    // Public
    // ------------------------------------------------------------------------

    FishTrackPlugin::FishTrackPlugin(QWidget *parent) : BiasPlugin(parent)
    {
        active_ = false;
        loggingEnabled_ = false;
        fileVersionNumber_ = 0;
        timeStamp_ = 0.0;
        frameCount_ = 0;
        bgSkip_ = 1;
        lastBgFrame_ = 0;
        haveFrame_ = false;
        warnedNotReady_ = false;
        modelsLoadTried_ = false;
        firstLogEntry_ = true;
        lastFramePreviewed_ = -1;
        nextBgVideoTime_ = 0.0;
        trackDequePtr_ = std::make_shared<LockableDeque<FishTrackResult>>();
        setRequireTimer(false);
        setupUi();
        updateUiFromConfig();
    }

    // Start of a capture
    void FishTrackPlugin::reset()
    {
        acquireLock();
        stats_ = FishTrackStats();
        recent_.clear();
        std::fill(msHistogram_.begin(), msHistogram_.end(), 0);
        fishStats_.assign((size_t)std::max(1, config_.track.numFish), FishStats());
        result_ = FishTrackResult();
        haveFrame_ = false;
        warnedNotReady_ = false;
        modelsLoadTried_ = false;
        bgFrames_.clear();
        bgSkip_ = std::max(1, config_.nFramesSkipBgEst);
        lastBgFrame_ = 0;
        bgMaxMean_ = 0.0;
        tracker_.reset();
        FishTrackConfig config = config_;
        releaseLock();
        lastFramePreviewed_ = -1;

        trackDequePtr_->acquireLock();
        trackDequePtr_->clear();
        trackDequePtr_->releaseLock();

        // read the background image if it was not there when the configuration was set
        applyConfig(config);
        if (!config.computeBgMode && !tracker_.isReady()) {
            fprintf(stderr, "FishTrack: no background image, the fish can not be tracked. "
                    "Set a background image file or compute one (mode \"Compute Background Image\").\n");
        }
        openTrackFile();

        // the background as it follows the scene, as a video next to the background image
        bgVideoWriter_.reset();
        nextBgVideoTime_ = 0.0;
        if (!config.computeBgMode && tracker_.isReady() && config.track.bgFadeTime > 0.0
                && config.bgVideoInterval > 0.0 && !config.bgImageFilePath.isEmpty()) {
            QFileInfo bgInfo(config.bgImageFilePath);
            QString videoPath = bgInfo.absolutePath() + "/" + bgInfo.completeBaseName() + "_updates_"
                + QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss") + ".avi";
            bgVideoWriter_ = std::make_shared<BgVideoWriter>(videoPath.toStdString(), tracker_.getImageSize());
            printf("FishTrack: writing the background every %.0f s to %s\n", config.bgVideoInterval, videoPath.toStdString().c_str());
            fflush(stdout);
        }
    }

    // End of a capture, called when the plugin thread has finished
    void FishTrackPlugin::stop()
    {
        closeTrackFile();
        if (!config_.computeBgMode && !config_.fishModelFilePath.isEmpty() && modelsLoadTried_) {
            // the models of the fish as they are at the end of this capture, for the
            // next one; into a second file first, so that the old one stays whole if
            // writing fails
            QFileInfo info(config_.fishModelFilePath);
            QString partPath = info.absolutePath() + "/" + info.completeBaseName() + "_writing." + info.suffix();
            bool saved = tracker_.saveModels(partPath.toStdString());
            if (saved) {
                QFile::remove(config_.fishModelFilePath);
                saved = QFile::rename(partPath, config_.fishModelFilePath);
            }
            printf("FishTrack: models of the fish %s %s\n", saved ? "written to" : "not written (no fish learned, or the file can not be written) to",
                    config_.fishModelFilePath.toStdString().c_str());
            fflush(stdout);
        }
        if (bgVideoWriter_) {
            // the background at the end of the capture; waits until the file is written
            bgVideoWriter_->push(tracker_.getBackground().clone());
            bgVideoWriter_.reset();
        }
        FishTrackStats stats = getStats();
        if (stats.framesReceived > 0) {
            printf("FishTrack: %lu frames received, %lu tracked, %lu skipped, fish found in %lu, "
                    "%.2f ms per frame on average, %.2f ms at most\n",
                    stats.framesReceived, stats.framesProcessed, stats.framesSkipped, stats.framesFound,
                    stats.framesProcessed > 0 ? stats.sumMs / stats.framesProcessed : 0.0, stats.maxMs);
            fflush(stdout);
        }
        if (config_.computeBgMode) {
            finishComputeBgMode();
        }
        // the camera sends the whole image again
        acquireLock();
        if (cameraCrop_ != wholeCameraImage()) {
            cameraCrop_ = wholeCameraImage();
            setTrackerBackground();
        }
        releaseLock();
    }

    // Bounding box of the ROI with a margin, in pixels of the background image.
    // Empty if the camera is not to be cropped. lock is held by the caller.
    cv::Rect FishTrackPlugin::cropRectFor(const FishTrackConfig& config) const
    {
        const FishTrackParams& params = config.track;
        if (!config.cropCamera || config.computeBgMode || bgImage_.empty()) {
            return cv::Rect();
        }
        double x0, y0, x1, y1;
        if (params.roiType == FISH_ROI_CIRCLE && params.roiRadius > 0.0) {
            x0 = params.roiCenterX - params.roiRadius;
            y0 = params.roiCenterY - params.roiRadius;
            x1 = params.roiCenterX + params.roiRadius;
            y1 = params.roiCenterY + params.roiRadius;
        }
        else if (params.roiType == FISH_ROI_RECTANGLE && params.roiWidth > 0.0 && params.roiHeight > 0.0) {
            x0 = params.roiLeft;
            y0 = params.roiTop;
            x1 = params.roiLeft + params.roiWidth;
            y1 = params.roiTop + params.roiHeight;
        }
        else if (params.roiType == FISH_ROI_CORNERS && params.roiCorners.size() >= 3) {
            // the box around the corners
            x0 = x1 = params.roiCorners[0].x;
            y0 = y1 = params.roiCorners[0].y;
            for (const cv::Point2d& corner : params.roiCorners) {
                x0 = std::min(x0, corner.x);
                y0 = std::min(y0, corner.y);
                x1 = std::max(x1, corner.x);
                y1 = std::max(y1, corner.y);
            }
        }
        else {
            return cv::Rect();
        }
        // room for the wave tolerance and the reduced image at the border of the ROI
        double margin = params.shiftTolerance + 2.0 * params.downsampleFactor;
        cv::Rect rect(cvFloor(x0 - margin), cvFloor(y0 - margin), cvCeil(x1 - x0 + 2 * margin), cvCeil(y1 - y0 + 2 * margin));
        return rect & cv::Rect(0, 0, bgImage_.cols, bgImage_.rows);
    }

    // Where the camera image starts in the background image: at its place on the
    // sensor if the background shows the whole sensor and the camera only part of it
    cv::Point FishTrackPlugin::cameraImageOrigin() const
    {
        if (!bgImage_.empty() && !cameraImageArea_.empty() && bgImage_.size() == sensorSize_
                && cameraImageArea_.size() != sensorSize_) {
            return cameraImageArea_.tl();
        }
        return cv::Point(0, 0);
    }

    // The part of the background the uncropped camera image shows; empty: all of it
    cv::Rect FishTrackPlugin::wholeCameraImage() const
    {
        cv::Point origin = cameraImageOrigin();
        if (origin == cv::Point(0, 0)) {
            return cv::Rect();
        }
        return cv::Rect(origin, cameraImageArea_.size()) & cv::Rect(0, 0, bgImage_.cols, bgImage_.rows);
    }

    void FishTrackPlugin::setCameraImageArea(QRect area, QSize sensorSize)
    {
        acquireLock();
        cameraImageArea_ = cv::Rect(area.x(), area.y(), area.width(), area.height());
        sensorSize_ = cv::Size(sensorSize.width(), sensorSize.height());
        cv::Point origin = cameraImageOrigin();
        releaseLock();
        if (origin != cv::Point(0, 0)) {
            printf("FishTrack: the background image shows the whole sensor, the camera image starts at (%d, %d) in it\n",
                    origin.x, origin.y);
            fflush(stdout);
        }
    }

    // In pixels of the camera image as it is now
    QRect FishTrackPlugin::getCameraCropRequest()
    {
        acquireLock();
        cv::Rect rect = cropRectFor(config_);
        cv::Point origin = cameraImageOrigin();
        releaseLock();
        if (rect.empty()) {
            return QRect();
        }
        return QRect(rect.x - origin.x, rect.y - origin.y, rect.width, rect.height);
    }

    // Called by the camera window before reset() at the start of a capture
    void FishTrackPlugin::setCameraCrop(QRect crop)
    {
        acquireLock();
        cv::Point origin = cameraImageOrigin();
        if (crop.isEmpty()) {
            cameraCrop_ = wholeCameraImage();
        }
        else {
            cameraCrop_ = cv::Rect(crop.x() + origin.x, crop.y() + origin.y, crop.width(), crop.height());
        }
        if (!bgImage_.empty()) {
            cameraCrop_ &= cv::Rect(0, 0, bgImage_.cols, bgImage_.rows);
        }
        setTrackerBackground();
        releaseLock();
        if (!cameraCrop_.empty()) {
            printf("FishTrack: camera cropped to %d x %d at (%d, %d), tracking that part of the background\n",
                    cameraCrop_.width, cameraCrop_.height, cameraCrop_.x, cameraCrop_.y);
            fflush(stdout);
        }
    }

    // 8 bit greyscale of a camera image. Colour cameras (e.g. Lucid ATV124S-C) can send three or
    // four channels, some modes 16 bit; tracking and the preview work on 8 bit mono.
    static cv::Mat toGray8(const cv::Mat& image)
    {
        cv::Mat gray = image;
        if (gray.channels() == 3) cv::cvtColor(gray, gray, cv::COLOR_BGR2GRAY);
        else if (gray.channels() == 4) cv::cvtColor(gray, gray, cv::COLOR_BGRA2GRAY);
        if (gray.depth() == CV_16U) gray.convertTo(gray, CV_8U, 1.0 / 256.0);
        else if (gray.depth() != CV_8U) gray.convertTo(gray, CV_8U);
        return gray;
    }

    void FishTrackPlugin::showStillImage(const cv::Mat& image)
    {
        if (image.empty()) {
            return;
        }
        cv::Mat gray = toGray8(image);
        acquireLock();
        currentImage_ = gray;
        currentImageOffset_ = cameraImageOrigin();
        showingStill_ = true;
        haveFrame_ = true;
        frameCount_ = frameCount_ + 1; // a new image for the preview
        releaseLock();
        lastFramePreviewed_ = -1;
    }

    // The background of the frames the camera sends. lock is held by the caller.
    void FishTrackPlugin::setTrackerBackground()
    {
        if (bgImage_.empty()) {
            return;
        }
        if (cameraCrop_.empty()) {
            tracker_.setBackground(bgImage_, config_.track);
        }
        else {
            tracker_.setBackground(bgImage_(cameraCrop_).clone(), shiftRoi(config_.track, cameraCrop_.tl()));
        }
    }

    void FishTrackPlugin::processFrames(QList<StampedImage> frameList)
    {
        if (frameList.isEmpty()) {
            return;
        }
        acquireLock();
        // Only the newest frame is used: the position of the fish is wanted for now,
        // not for every frame, if tracking ever falls behind the camera.
        stats_.framesReceived += frameList.size();
        int chosen = frameList.size() - 1;
        unsigned long counted = frameList.size(); // frames which count: the lit ones
        if (!config_.computeBgMode && config_.track.minLitFraction > 0.0 && tracker_.isReady()) {
            // pulsed light: the newest lit frame; unlit frames are neither tracked nor counted
            chosen = -1;
            counted = 0;
            for (int i = 0; i < frameList.size(); i++) {
                const cv::Mat& image = frameList[i].image;
                if (image.type() != CV_8UC1 || image.size() != tracker_.getImageSize() || tracker_.isLit(image)) {
                    counted++;
                    chosen = i;
                }
            }
            stats_.framesUnlit += frameList.size() - counted;
            if (chosen < 0) {
                timeStamp_ = frameList.back().timeStamp;
                releaseLock();
                return;
            }
        }
        stats_.framesSkipped += counted - 1;
        batchReceived_ = counted;
        StampedImage latestFrame = frameList[chosen];
        frameList.clear();
        if (latestFrame.image.type() != CV_8UC1) {
            if (!warnedFormat_) {
                warnedFormat_ = true;
                fprintf(stderr, "FishTrack: camera images have type %d (%d channels), converting to 8 bit mono\n",
                        latestFrame.image.type(), latestFrame.image.channels());
            }
            latestFrame.image = toGray8(latestFrame.image);
        }
        currentImage_ = latestFrame.image;
        currentImageOffset_ = cameraCrop_.tl();
        showingStill_ = false;
        timeStamp_ = latestFrame.timeStamp;
        frameCount_ = latestFrame.frameCount;
        haveFrame_ = true;
        if (config_.computeBgMode) {
            collectBackgroundFrame(latestFrame);
        }
        else {
            trackFrame(latestFrame);
        }
        releaseLock();
    }

    // Top left corner of a zoom of size x size in an image of width x height: its centre on
    // the line from the mouse (mx, my) to the centre of the image, so far from the mouse
    // that the mouse is offset pixels outside of the zoom along that line; kept inside the image
    static cv::Point zoomCornerTowardsCentre(double mx, double my, int width, int height, int size, int offset)
    {
        double dx = width / 2.0 - mx, dy = height / 2.0 - my;
        double length = std::hypot(dx, dy);
        if (length < 1.0) { dx = 1.0; dy = 0.0; length = 1.0; }
        // from the centre of the square to its edge along the line: size / 2 straight
        // across, up to size / sqrt(2) along a diagonal
        double toEdge = size / 2.0 / std::max(std::abs(dx), std::abs(dy)) * length;
        double distance = toEdge + offset;
        int x = cvRound(mx + dx / length * distance - size / 2.0);
        int y = cvRound(my + dy / length * distance - size / 2.0);
        return cv::Point(std::max(0, std::min(width - size, x)), std::max(0, std::min(height - size, y)));
    }

    // The camera pixels around imagePos (pixels of the image from getCurrentImage), size x
    // size, black beyond the frame; false outside of the image or without a frame.
    // cameraPos: the pixel at the centre, in the whole camera image. videoSize: the part
    // of the preview image that is the video (all of it; the panel is a widget beside it).
    bool FishTrackPlugin::getPreviewZoom(QPointF imagePos, int size, cv::Mat& pixels, QPoint& cameraPos, QSize& videoSize)
    {
        acquireLock();
        bool ok = !previewFrame_.empty() && previewScale_ > 0.0 && previewFrame_.type() == CV_8UC1
            && imagePos.x() >= 0.0 && imagePos.y() >= 0.0
            && imagePos.x() < previewVideoSize_.width && imagePos.y() < previewVideoSize_.height;
        if (ok) {
            int cx = (int)(imagePos.x() / previewScale_), cy = (int)(imagePos.y() / previewScale_);
            cv::Rect wanted(cx - size / 2, cy - size / 2, size, size);
            cv::Rect inside = wanted & cv::Rect(0, 0, previewFrame_.cols, previewFrame_.rows);
            pixels = cv::Mat(size, size, CV_8UC1, cv::Scalar(0));
            if (!inside.empty()) {
                previewFrame_(inside).copyTo(pixels(cv::Rect(inside.x - wanted.x, inside.y - wanted.y, inside.width, inside.height)));
            }
            cameraPos = QPoint(cx + previewFrameOffset_.x, cy + previewFrameOffset_.y);
            videoSize = QSize(previewVideoSize_.width, previewVideoSize_.height);
        }
        releaseLock();
        return ok;
    }

    // The panel beside the preview image: Qt widgets, so that it is not rotated or
    // flipped with the video. A heading and an image for the mask and the live fish and
    // a plot of the speed, a rose of the directions next to them, and the lines of text
    // below.
    namespace
    {
        const QColor PANEL_BG(40, 40, 40);
        const QColor PLOT_BG(25, 25, 25);
        const QColor PANEL_FRAME(90, 90, 90);
        const QColor HEADING_COLOUR(255, 255, 0);
        const QColor TEXT_COLOUR(230, 230, 230);
        const QColor GREEN(0, 255, 0);

        // an image at a fixed size with a frame
        class InsetView : public QWidget
        {
            public:
                InsetView(QSize size, QWidget *parent) : QWidget(parent) { setFixedSize(size); }
                void setImage(const QImage& image) { image_ = image; update(); }
            protected:
                void paintEvent(QPaintEvent *) override
                {
                    QPainter painter(this);
                    painter.fillRect(rect(), PANEL_BG);
                    if (!image_.isNull()) {
                        painter.drawImage(rect(), image_);
                    }
                    painter.setPen(HEADING_COLOUR);
                    painter.drawRect(rect().adjusted(0, 0, -1, -1));
                }
            private:
                QImage image_;
        };

        // The speed of the fish over the last plotSeconds, now at the right: per column of
        // pixels the median (line) and the maximum (faint) of the frames in it. The scale
        // goes to the 99th percentile of the speeds shown.
        class SpeedPlot : public QWidget
        {
            public:
                SpeedPlot(QSize size, QWidget *parent) : QWidget(parent) { setFixedSize(size); }
                void setData(const std::vector<FishMotionSample>& motion, double plotSeconds)
                {
                    motion_ = motion;
                    plotSeconds_ = plotSeconds;
                    update();
                }
            protected:
                void paintEvent(QPaintEvent *) override
                {
                    QPainter painter(this);
                    painter.fillRect(rect(), PANEL_BG);
                    // the y axis with its labels takes the left, the plot the rest
                    QFont axisFont = font();
                    axisFont.setPixelSize(11);
                    painter.setFont(axisFont);
                    const QFontMetrics metrics(axisFont);
                    const QColor axisColour(200, 200, 200);
                    const int axisWidth = metrics.horizontalAdvance("00000") + 6;
                    const QRect outer = rect();
                    const QRect place(axisWidth, 0, std::max(1, outer.width() - axisWidth), outer.height());
                    painter.fillRect(place, PLOT_BG);
                    painter.setPen(PANEL_FRAME);
                    painter.drawRect(place.adjusted(0, 0, -1, -1));
                    if (motion_.empty()) {
                        return;
                    }
                    const double secondsPerColumn = plotSeconds_ / std::max(1, place.width());
                    const long long nowBin = (long long)std::floor(motion_.back().time / secondsPerColumn);
                    std::vector<std::vector<float>> columns(place.width());
                    std::vector<float> all;
                    // smoothed: the mean over a sliding window of the last SMOOTH frames with a speed
                    const size_t SMOOTH = 10;
                    std::deque<float> window;
                    double windowSum = 0.0;
                    for (const FishMotionSample& m : motion_) {
                        if (m.speed < 0.0f) continue;
                        window.push_back(m.speed);
                        windowSum += m.speed;
                        if (window.size() > SMOOTH) {
                            windowSum -= window.front();
                            window.pop_front();
                        }
                        float smoothed = (float)(windowSum / window.size());
                        // Columns are fixed spans of time (not offsets from now), so a frame stays in its
                        // column and the plot moves by whole columns: old values do not change.
                        long long bin = (long long)std::floor(m.time / secondsPerColumn);
                        int column = place.width() - 1 - (int)(nowBin - bin);
                        if (column < 0 || column >= place.width()) continue;
                        columns[column].push_back(smoothed);
                        all.push_back(smoothed);
                    }
                    if (all.empty()) {
                        return;
                    }
                    size_t k = std::min(all.size() - 1, (size_t)(0.99 * all.size()));
                    std::nth_element(all.begin(), all.begin() + k, all.end());
                    // the scale in steps of 1, 2, 5 times a power of 10, so it changes rarely
                    double top = std::max(10.0, (double)all[k]);
                    double step = std::pow(10.0, std::floor(std::log10(top)));
                    top = top <= step ? step : top <= 2.0 * step ? 2.0 * step : top <= 5.0 * step ? 5.0 * step : 10.0 * step;
                    auto yFor = [&](double v) { return place.y() + place.height() - 1 - (int)std::min(place.height() - 1.0, v / top * (place.height() - 1)); };
                    // y axis: 0, half and the top of the scale (px/s), right-aligned next to the plot
                    for (double v : {0.0, top / 2.0, top}) {
                        QString label = QString::number(v, 'f', 0);
                        int textHeight = metrics.ascent();
                        int yv = yFor(v);
                        int ty = std::min(outer.bottom(), std::max(outer.y() + textHeight, yv + textHeight / 2));
                        painter.setPen(axisColour);
                        painter.drawText(place.x() - 4 - metrics.horizontalAdvance(label), ty, label);
                        painter.drawLine(place.x() - 3, yv, place.x(), yv);
                        // a thin grid line across the plot, under the curve
                        painter.setPen(QColor(60, 60, 60));
                        painter.drawLine(place.x() + 1, yv, place.x() + place.width() - 2, yv);
                    }
                    // x axis: a tick every 30 s of capture time, longer at every minute; they move with the plot
                    painter.setPen(axisColour);
                    const long long firstTick = (long long)std::ceil((nowBin - place.width() + 1) * secondsPerColumn / 30.0);
                    for (long long tick = std::max(0ll, firstTick); tick * 30.0 <= (nowBin + 1) * secondsPerColumn; tick++) {
                        int column = place.width() - 1 - (int)(nowBin - (long long)std::floor(tick * 30.0 / secondsPerColumn));
                        if (column < 0 || column >= place.width()) continue;
                        int length = tick % 2 == 0 ? std::max(6, place.height() / 6) : std::max(3, place.height() / 14);
                        int bottom = place.y() + place.height() - 1;
                        painter.drawLine(place.x() + column, bottom, place.x() + column, bottom - length);
                    }
                    bool haveLast = false;
                    QPointF last;
                    for (int c = 0; c < place.width(); c++) {
                        std::vector<float>& v = columns[c];
                        if (v.empty()) { haveLast = false; continue; }
                        std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
                        float median = v[v.size() / 2];
                        float max = *std::max_element(v.begin(), v.end());
                        painter.setRenderHint(QPainter::Antialiasing, false);
                        painter.setPen(QColor(70, 110, 70));
                        painter.drawLine(place.x() + c, yFor(median), place.x() + c, yFor(max));
                        QPointF p(place.x() + c + 0.5, yFor(median) + 0.5);
                        painter.setRenderHint(QPainter::Antialiasing, true);
                        painter.setPen(GREEN);
                        if (haveLast) painter.drawLine(last, p);
                        else painter.drawPoint(p);
                        last = p;
                        haveLast = true;
                    }
                }
            private:
                std::vector<FishMotionSample> motion_;
                double plotSeconds_ = 300.0;
        };

        // A rose of the directions the head pointed to over the last plotSeconds, in 36
        // sectors of 10 deg, as in the image (0 deg to the right, y down); the radius of a
        // sector goes with the square root of its share, so the area does. The current
        // direction is a line.
        class DirectionRose : public QWidget
        {
            public:
                DirectionRose(QWidget *parent) : QWidget(parent) { setMinimumSize(230, 230); }
                void setData(const std::vector<FishMotionSample>& motion)
                {
                    motion_ = motion;
                    update();
                }
            protected:
                void paintEvent(QPaintEvent *) override
                {
                    const int sectors = 36;
                    QPainter painter(this);
                    painter.fillRect(rect(), PLOT_BG);
                    painter.setPen(PANEL_FRAME);
                    painter.drawRect(rect().adjusted(0, 0, -1, -1));
                    painter.setRenderHint(QPainter::Antialiasing, true);
                    const QPointF centre(width() / 2.0, height() / 2.0);
                    const double radius = std::min(width(), height()) / 2.0 - 4.0;
                    painter.setPen(QColor(70, 70, 70));
                    painter.drawEllipse(centre, radius, radius);
                    painter.setPen(QColor(55, 55, 55));
                    painter.drawEllipse(centre, radius / 2, radius / 2);
                    std::vector<int> counts(sectors, 0);
                    for (const FishMotionSample& m : motion_) {
                        if (!m.found) continue;
                        double a = std::fmod(m.theta + 2.0 * CV_PI, 2.0 * CV_PI);
                        counts[std::min(sectors - 1, (int)(a / (2.0 * CV_PI) * sectors))]++;
                    }
                    int most = *std::max_element(counts.begin(), counts.end());
                    if (most == 0 || motion_.empty()) {
                        return;
                    }
                    painter.setPen(Qt::NoPen);
                    painter.setBrush(QColor(60, 140, 200));
                    for (int i = 0; i < sectors; i++) {
                        if (counts[i] == 0) continue;
                        double r = radius * std::sqrt((double)counts[i] / most);
                        QPolygonF sector;
                        sector << centre;
                        for (int s = 0; s <= 4; s++) {
                            double a = (i + s / 4.0) * 2.0 * CV_PI / sectors;
                            sector << QPointF(centre.x() + r * std::cos(a), centre.y() + r * std::sin(a));
                        }
                        painter.drawPolygon(sector);
                    }
                    const FishMotionSample& last = motion_.back();
                    if (last.found) {
                        painter.setPen(QPen(GREEN, 2));
                        painter.drawLine(centre, QPointF(centre.x() + radius * std::cos(last.theta), centre.y() + radius * std::sin(last.theta)));
                    }
                }
            private:
                std::vector<FishMotionSample> motion_;
        };

        QLabel* makeHeadingLabel(const QString& text, QWidget *parent)
        {
            QLabel *label = new QLabel(text, parent);
            label->setStyleSheet("color: #ffff00;");
            return label;
        }
    }

    namespace
    {
        // the colour fish i has in the video: the first red, then orange, magenta, cyan
        QColor fishColour(size_t i)
        {
            static const QColor colours[] = {QColor(255, 0, 0), QColor(255, 128, 0), QColor(255, 0, 255), QColor(0, 255, 255)};
            return colours[i % 4];
        }

        // The plots of one fish: its mask and the live fish, a plot of its speed, and
        // next to them a rose of its directions. With several fish, a title in the
        // colour the fish has in the video.
        class FishBlock : public QWidget
        {
            public:
                FishBlock(QWidget *parent) : QWidget(parent)
                {
                    const QSize insetSize(FishTracker::MASK_WIDTH * 2, FishTracker::MASK_HEIGHT * 2);
                    QGridLayout *grid = new QGridLayout(this);
                    grid->setContentsMargins(0, 0, 0, 0);
                    titlePtr_ = new QLabel(this);
                    titlePtr_->hide();
                    maskLabelPtr_ = makeHeadingLabel("fish mask", this);
                    fishLabelPtr_ = makeHeadingLabel("live fish", this);
                    maskPtr_ = new InsetView(insetSize, this);
                    fishPtr_ = new InsetView(insetSize, this);
                    speedPtr_ = new SpeedPlot(insetSize, this);
                    rosePtr_ = new DirectionRose(this);
                    grid->addWidget(titlePtr_, 0, 0, 1, 2);
                    grid->addWidget(maskLabelPtr_, 1, 0);
                    grid->addWidget(maskPtr_, 2, 0);
                    grid->addWidget(fishLabelPtr_, 3, 0);
                    grid->addWidget(fishPtr_, 4, 0);
                    grid->addWidget(makeHeadingLabel("speed, last 5 min", this), 5, 0);
                    grid->addWidget(speedPtr_, 6, 0);
                    grid->addWidget(makeHeadingLabel("direction, last 5 min", this), 1, 1);
                    grid->addWidget(rosePtr_, 2, 1, 5, 1);
                }

                // an empty title is not shown (one fish)
                void setTitle(const QString& text, const QColor& colour)
                {
                    if (text != titlePtr_->text()) {
                        titlePtr_->setText(text);
                        titlePtr_->setStyleSheet(QString("color: %1; font-weight: bold;").arg(colour.name()));
                    }
                    titlePtr_->setVisible(!text.isEmpty());
                }

                void setData(const FishPanelFish& fish, double plotSeconds)
                {
                    maskLabelPtr_->setText(fish.maskLabel);
                    fishLabelPtr_->setText(fish.fishLabel);
                    maskPtr_->setImage(fish.mask);
                    fishPtr_->setImage(fish.fish);
                    speedPtr_->setData(fish.motion, plotSeconds);
                    rosePtr_->setData(fish.motion);
                }

            private:
                QLabel *titlePtr_, *maskLabelPtr_, *fishLabelPtr_;
                InsetView *maskPtr_, *fishPtr_;
                SpeedPlot *speedPtr_;
                DirectionRose *rosePtr_;
        };
    }

    // A block of plots for each fish, one below the other, and the lines of text below
    // them. As wide as its content; where the window is lower than the content, it scrolls.
    class FishPanel : public QScrollArea
    {
        public:
            FishPanel() : QScrollArea(nullptr)
            {
                contentPtr_ = new QWidget;
                contentPtr_->setAutoFillBackground(true);
                QPalette palette = contentPtr_->palette();
                palette.setColor(QPalette::Window, PANEL_BG);
                contentPtr_->setPalette(palette);
                setPalette(palette);
                setAutoFillBackground(true);

                plotsPtr_ = new QWidget(contentPtr_);
                blocksLayoutPtr_ = new QVBoxLayout(plotsPtr_);
                blocksLayoutPtr_->setContentsMargins(0, 0, 0, 0);
                blocksLayoutPtr_->setSpacing(12);

                textPtr_ = new QLabel(contentPtr_);
                textPtr_->setTextFormat(Qt::RichText);
                textPtr_->setStyleSheet("color: #e6e6e6;");
                textPtr_->setAlignment(Qt::AlignTop | Qt::AlignLeft);

                QVBoxLayout *layout = new QVBoxLayout(contentPtr_);
                layout->setContentsMargins(8, 8, 8, 8);
                layout->addWidget(plotsPtr_);
                layout->addWidget(textPtr_);
                layout->addStretch(1);

                setWidget(contentPtr_);
                setWidgetResizable(true);
                setFrameShape(QFrame::NoFrame);
                setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
                setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
                setData(FishPanelData());
            }

            // as wide as the content and a scroll bar, so that nothing is cut off when it scrolls
            QSize sizeHint() const override
            {
                const QSize content = contentPtr_->sizeHint();
                return QSize(content.width() + verticalScrollBar()->sizeHint().width(), content.height());
            }

            QSize minimumSizeHint() const override
            {
                return QSize(sizeHint().width(), 150);
            }

            void setData(const FishPanelData& data)
            {
                plotsPtr_->setVisible(data.plots);
                if (data.plots) {
                    while (blocks_.size() < data.fishes.size()) {
                        FishBlock *block = new FishBlock(plotsPtr_);
                        blocksLayoutPtr_->addWidget(block);
                        blocks_.push_back(block);
                    }
                    for (size_t i = 0; i < blocks_.size(); i++) {
                        blocks_[i]->setVisible(i < data.fishes.size());
                        if (i < data.fishes.size()) {
                            blocks_[i]->setTitle(data.fishes.size() > 1 ? QString("FISH %1").arg(i + 1) : QString(), fishColour(i));
                            blocks_[i]->setData(data.fishes[i], data.plotSeconds);
                        }
                    }
                }
                if (data.lines != lines_) {
                    lines_ = data.lines;
                    textPtr_->setText(linesToHtml(lines_));
                }
                // the layout the panel is in gives it the width of its content
                const QSize hint = contentPtr_->sizeHint();
                if (hint != lastHint_) {
                    lastHint_ = hint;
                    updateGeometry();
                }
            }

        private:
            // A line without a tab is a heading; one with tabs a row in columns, indented
            // under the heading.
            static QString linesToHtml(const QStringList& lines)
            {
                auto cell = [](QString text) { return text.toHtmlEscaped().replace(' ', "&nbsp;"); };
                QString html("<table cellspacing=\"0\" cellpadding=\"0\">");
                int columns = 1;
                for (const QString& line : lines) {
                    columns = std::max(columns, (int)line.split('\t').size());
                }
                bool first = true;
                for (const QString& line : lines) {
                    QStringList parts = line.split('\t');
                    if (parts.size() == 1) {
                        html += QString("<tr><td colspan=\"%1\" style=\"padding-top: %2px;\"><font color=\"#ffff00\">%3</font></td></tr>")
                                .arg(columns).arg(first ? 0 : 7).arg(cell(line));
                    }
                    else {
                        html += "<tr>";
                        for (int i = 0; i < columns; i++) {
                            html += QString("<td style=\"padding-left: 16px;\">%1</td>").arg(i < parts.size() ? cell(parts[i]) : QString());
                        }
                        html += "</tr>";
                    }
                    first = false;
                }
                return html + "</table>";
            }

            QWidget *contentPtr_, *plotsPtr_;
            QVBoxLayout *blocksLayoutPtr_;
            std::vector<FishBlock*> blocks_;
            QLabel *textPtr_;
            QStringList lines_;
            QSize lastHint_;
    };

    // Image for the "Plugin Preview" tab. The frame is reduced before anything is
    // drawn, the GUI thread never handles a full size image.
    cv::Mat FishTrackPlugin::getCurrentImage()
    {
        if (!tryLock(PREVIEW_LOCK_TRY_MS)) {
            return lastImagePreviewed_;
        }
        if (!haveFrame_ || currentImage_.empty() || (long long)frameCount_ == lastFramePreviewed_) {
            releaseLock();
            return lastImagePreviewed_;
        }
        int maxSide = std::max(currentImage_.cols, currentImage_.rows);
        int step = std::max(1, (maxSide + config_.previewMaxSize - 1) / config_.previewMaxSize);
        cv::Size previewSize(std::max(1, currentImage_.cols / step), std::max(1, currentImage_.rows / step));
        cv::Mat gray, preview;
        cv::resize(toGray8(currentImage_), gray, previewSize, 0, 0, cv::INTER_NEAREST);
        cv::cvtColor(gray, preview, cv::COLOR_GRAY2BGR);
        const double scale = 1.0 / step;

        QString text;
        if (config_.computeBgMode) {
            text = QString("Background: %1 frames collected").arg(bgFrames_.size());
        }
        else {
            // the foreground belongs to the frame tracked last: not to a still image
            if (config_.showForeground && !tracker_.getMask().empty() && !showingStill_) {
                cv::Mat mask;
                cv::resize(tracker_.getMask(), mask, previewSize, 0, 0, cv::INTER_NEAREST);
                preview.setTo(cv::Scalar(255, 128, 0), mask);
            }
            // the frame may be a crop of the camera image: draw in its coordinates
            const FishTrackParams params = shiftRoi(config_.track, currentImageOffset_);
            drawRoi(preview, params, scale, cv::Scalar(0, 255, 255), 1);
            drawOrigin(preview, config_, scale, cv::Point2d(currentImageOffset_.x, currentImageOffset_.y));
            std::vector<FishEllipse> fishes = result_.fishes;
            if (fishes.empty()) {
                fishes.push_back(result_.ellipse);
            }
            // several fish: the first red, then orange, magenta, cyan, with a line to the head
            static const cv::Scalar fishColors[] = {cv::Scalar(0, 0, 255), cv::Scalar(0, 128, 255),
                    cv::Scalar(255, 0, 255), cv::Scalar(255, 255, 0)};
            for (size_t i = 0; i < fishes.size(); i++) {
                FishEllipse ell = fishes[i];
                if (!ell.found) continue;
                ell.x -= currentImageOffset_.x;
                ell.y -= currentImageOffset_.y;
                ell.centerX -= currentImageOffset_.x;
                ell.centerY -= currentImageOffset_.y;
                const cv::Scalar& color = fishColors[i % 4];
                cv::Point centre(cvRound(ell.centerX * scale), cvRound(ell.centerY * scale));
                cv::Size axes(std::max(1, cvRound(ell.a * scale)), std::max(1, cvRound(ell.b * scale)));
                cv::ellipse(preview, centre, axes, ell.theta * 180.0 / CV_PI, 0, 360, color, 2, cv::LINE_AA);
                // the point reported (positionPoint)
                cv::Point head(cvRound(ell.x * scale), cvRound(ell.y * scale));
                cv::drawMarker(preview, head, cv::Scalar(0, 255, 0), cv::MARKER_CROSS, 12, 2);
                if (fishes.size() > 1) {
                    cv::Point tip(cvRound((ell.x + 1.5 * ell.a * std::cos(ell.theta)) * scale),
                            cvRound((ell.y + 1.5 * ell.a * std::sin(ell.theta)) * scale));
                    cv::line(preview, head, tip, color, 2, cv::LINE_AA);
                }
            }
            // the inside of the tank (tankLeft ...): beyond it a fish may be a reflection
            if (params.tankWidth > 0.0 && params.tankHeight > 0.0) {
                cv::rectangle(preview, cv::Point(cvRound(params.tankLeft * scale), cvRound(params.tankTop * scale)),
                        cv::Point(cvRound((params.tankLeft + params.tankWidth) * scale), cvRound((params.tankTop + params.tankHeight) * scale)),
                        cv::Scalar(255, 0, 255), 1);
            }
        }
        // all texts go to the panel next to the image, none over it
        QStringList lines;
        if (config_.computeBgMode) {
            lines << text;
        }
        else if (!tracker_.isReady()) {
            lines << QString("No background image");
        }
        else {
            // Sections: a heading, then rows "label\tvalue[\tshare]" drawn in columns
            const FishEllipse& ell = result_.ellipse;
            auto percent = [](unsigned long part, unsigned long all) {
                return all > 0 ? QString("%1%").arg(100.0 * part / all, 0, 'f', 2) : QString("-");
            };
            // the value below which share q of the entries lie (bin index; -1: none yet)
            auto quantile = [](const std::vector<unsigned long>& histogram, double q) {
                unsigned long total = 0;
                for (unsigned long n : histogram) total += n;
                if (total == 0) return -1.0;
                unsigned long target = (unsigned long)std::ceil(q * total), sum = 0;
                for (size_t i = 0; i < histogram.size(); i++) {
                    sum += histogram[i];
                    if (sum >= std::max(1ul, target)) return (double)i;
                }
                return (double)(histogram.size() - 1);
            };
            auto areaText = [](double area) { return area >= 0.0 ? QString("%1 px").arg(area, 0, 'f', 0) : QString("-"); };
            auto msText = [](double bin) { return bin >= 0.0 ? QString("%1 ms").arg(bin / 100.0, 0, 'f', 2) : QString("-"); };
            lines << QString("FISH");
            auto speedText = [](double v) { return v >= 0.0 ? QString("%1 px/s").arg(v, 0, 'f', 0) : QString("-"); };
            if (fishStats_.size() > 1) {
                // several fish: the same rows, with a column for each fish
                const size_t nFish = fishStats_.size();
                const unsigned long countedFrames = stats_.framesReceived - stats_.framesUnlit;
                auto fishAt = [&](size_t i) { return i < result_.fishes.size() ? result_.fishes[i] : FishEllipse(); };
                auto row = [&](const QString& label, const std::function<QString(size_t)>& value) {
                    QString line = label;
                    for (size_t i = 0; i < nFish; i++) {
                        line += QString("\t") + value(i);
                    }
                    lines << line;
                };
                row("fish", [&](size_t i) { return QString::number(i + 1); });
                row(result_.haveOrigin ? "position from origin" : "position", [&](size_t i) {
                    const FishEllipse fish = fishAt(i);
                    if (showingStill_) return QString("still image");
                    if (!fish.found && !fish.predicted) return QString("not found");
                    // with an origin: from it, y up (as in the track file)
                    QString text = result_.haveOrigin
                        ? QString("(%1, %2)").arg(fish.x - result_.originX, 0, 'f', 0).arg(result_.originY - fish.y, 0, 'f', 0)
                        : QString("(%1, %2)").arg(fish.x, 0, 'f', 0).arg(fish.y, 0, 'f', 0);
                    return fish.found ? text : text + QString(" predicted");
                });
                row(result_.haveOrigin ? "orientation, counterclockwise" : "orientation", [&](size_t i) {
                    const FishEllipse fish = fishAt(i);
                    if (showingStill_ || !fish.found) return QString("-");
                    double degrees = result_.haveOrigin ? std::fmod(-fish.theta * 180.0 / CV_PI + 360.0, 360.0)
                        : fish.theta * 180.0 / CV_PI;
                    return QString("%1 deg").arg(degrees, 0, 'f', 0);
                });
                row("likelihood fish / mask", [&](size_t i) {
                    const FishEllipse fish = fishAt(i);
                    if (showingStill_ || !fish.found) return QString("-");
                    return QString("%1 / %2").arg(fish.likelihoodFish, 0, 'f', 2).arg(fish.likelihoodMask, 0, 'f', 2);
                });
                row("found", [&](size_t i) { return percent(fishStats_[i].framesFound, countedFrames); });
                for (double window : {10.0, 60.0}) {
                    unsigned long received = 0;
                    std::vector<unsigned long> found(nFish, 0);
                    for (auto it = recent_.rbegin(); it != recent_.rend() && timeStamp_ - it->time <= window; ++it) {
                        received += it->received;
                        for (size_t i = 0; i < nFish && i < 32; i++) {
                            if (it->fishFound & (1u << i)) found[i]++;
                        }
                    }
                    row(QString("  last %1 s").arg(window, 0, 'f', 0), [&](size_t i) { return percent(found[i], received); });
                }
                if (config_.track.predictFor > 0.0) {
                    row("predicted frames", [&](size_t i) { return QString::number(fishStats_[i].framesPredicted); });
                }
                row("area now", [&](size_t i) {
                    const FishEllipse fish = fishAt(i);
                    return fish.found && !showingStill_ ? areaText(fish.area) : QString("-");
                });
                row("area median", [&](size_t i) { return areaText(quantile(fishStats_[i].areaHistogram, 0.5)); });
                row("area 95th percentile", [&](size_t i) { return areaText(quantile(fishStats_[i].areaHistogram, 0.95)); });
                row("area max", [&](size_t i) {
                    return fishStats_[i].framesFound > 0 ? areaText(fishStats_[i].maxArea) : QString("-");
                });
                row("velocity now", [&](size_t i) { return showingStill_ ? QString("-") : speedText(fishStats_[i].speed); });
                row("velocity median", [&](size_t i) { return speedText(quantile(fishStats_[i].speedHistogram, 0.5)); });
                row("velocity 95th percentile", [&](size_t i) { return speedText(quantile(fishStats_[i].speedHistogram, 0.95)); });
                row("velocity max", [&](size_t i) {
                    return quantile(fishStats_[i].speedHistogram, 0.5) >= 0.0 ? speedText(fishStats_[i].maxSpeed) : QString("-");
                });
            }
            else {
                const FishStats& one = fishStats_[0];
                if (showingStill_) {
                    lines << QString("position\tstill image, not tracked");
                }
                else if (ell.found) {
                    if (result_.haveOrigin) {
                        // from the origin, y up (as in the track file)
                        lines << QString("position\t(%1, %2) from origin").arg(ell.x - result_.originX, 0, 'f', 0)
                                .arg(result_.originY - ell.y, 0, 'f', 0);
                        double degrees = std::fmod(-ell.theta * 180.0 / CV_PI + 360.0, 360.0);
                        lines << QString("orientation\t%1 deg, counterclockwise").arg(degrees, 0, 'f', 0);
                    }
                    else {
                        lines << QString("position\t(%1, %2)").arg(ell.x, 0, 'f', 0).arg(ell.y, 0, 'f', 0);
                        lines << QString("orientation\t%1 deg").arg(ell.theta * 180.0 / CV_PI, 0, 'f', 0);
                    }
                    lines << QString("likelihood\tfish %1 / mask %2").arg(ell.likelihoodFish, 0, 'f', 2).arg(ell.likelihoodMask, 0, 'f', 2);
                }
                else {
                    lines << QString("position\tnot in this frame");
                }
                lines << QString("area now\t%1").arg(ell.found && !showingStill_ ? areaText(ell.area) : QString("-"));
                lines << QString("area median\t%1").arg(areaText(quantile(one.areaHistogram, 0.5)));
                lines << QString("area 95th percentile\t%1").arg(areaText(quantile(one.areaHistogram, 0.95)));
                lines << QString("area max\t%1").arg(one.framesFound > 0 ? areaText(one.maxArea) : QString("-"));
                double speedMedian = quantile(one.speedHistogram, 0.5);
                lines << QString("velocity now\t%1").arg(showingStill_ ? QString("-") : speedText(one.speed));
                lines << QString("velocity median\t%1").arg(speedText(speedMedian));
                lines << QString("velocity 95th percentile\t%1").arg(speedText(quantile(one.speedHistogram, 0.95)));
                lines << QString("velocity max\t%1").arg(speedMedian >= 0.0 ? speedText(one.maxSpeed) : QString("-"));
            }
            if (tracker_.getRelearnCount() > 0) {
                lines << QString("learned again\t%1 times").arg(tracker_.getRelearnCount());
            }
            lines << QString("FRAMES");
            {
                long seconds = (long)std::max(0.0, timeStamp_);
                lines << QString("time since start\t%1:%2:%3").arg(seconds / 3600)
                        .arg((seconds / 60) % 60, 2, 10, QChar('0')).arg(seconds % 60, 2, 10, QChar('0'));
            }
            lines << QString("received\t%1").arg(stats_.framesReceived);
            if (stats_.framesUnlit > 0) {
                lines << QString("unlit, not counted\t%1\t%2").arg(stats_.framesUnlit).arg(percent(stats_.framesUnlit, stats_.framesReceived));
            }
            unsigned long counted = stats_.framesReceived - stats_.framesUnlit;
            lines << QString(config_.track.numFish > 1 ? "with all fish\t%1\t%2" : "with the fish\t%1\t%2")
                    .arg(stats_.framesFound).arg(percent(stats_.framesFound, counted));
            for (double window : {10.0, 60.0}) {
                unsigned long received = 0, found = 0;
                for (auto it = recent_.rbegin(); it != recent_.rend() && timeStamp_ - it->time <= window; ++it) {
                    received += it->received;
                    if (it->found) found++;
                }
                lines << QString("  last %1 s\t%2 of %3\t%4").arg(window, 0, 'f', 0).arg(found).arg(received).arg(percent(found, received));
            }
            lines << QString("skipped\t%1\t%2").arg(stats_.framesSkipped).arg(percent(stats_.framesSkipped, stats_.framesReceived));
            lines << QString("FRAME PROCESSING");
            lines << QString("median\t%1").arg(msText(quantile(msHistogram_, 0.5)));
            lines << QString("95th percentile\t%1").arg(msText(quantile(msHistogram_, 0.95)));
            lines << QString("99th percentile\t%1").arg(msText(quantile(msHistogram_, 0.99)));
            lines << QString("max\t%1").arg(stats_.framesProcessed > 1 ? QString("%1 ms").arg(stats_.maxMs, 0, 'f', 2) : QString("-"));
            if (!cameraCrop_.empty()) {
                lines << QString("SETUP");
                lines << QString("camera crop\t%1 x %2 at (%3, %4)").arg(cameraCrop_.width).arg(cameraCrop_.height)
                        .arg(cameraCrop_.x).arg(cameraCrop_.y);
            }
        }
        // for getPreviewZoom: the frame of this preview and where its video is
        previewFrame_ = currentImage_;
        previewFrameOffset_ = currentImageOffset_;
        previewScale_ = scale;
        previewVideoSize_ = preview.size();
        // the panel beside the image (getPreviewPanel); getCurrentImage is in the GUI thread
        FishPanelData panelData = makePanelData(lines);

        lastFramePreviewed_ = (long long)frameCount_;
        releaseLock();
        static_cast<FishPanel*>(getPreviewPanel())->setData(panelData);
        lastImagePreviewed_ = preview;
        return preview;
    }

    QWidget* FishTrackPlugin::getPreviewPanel()
    {
        if (panel_.isNull()) {
            FishPanel *panel = new FishPanel;
            panel_ = panel;
        }
        return panel_;
    }

    FishTrackPlugin::~FishTrackPlugin()
    {
        delete panel_.data();
    }

    // What the panel shows besides the lines of text: the fish mask (head to the right)
    // and, at the same size, the live fish cropped and turned the same way, and the
    // motion of the last MOTION_PLOT_SECONDS for the plots. lock is held by the caller.
    FishPanelData FishTrackPlugin::makePanelData(const QStringList& lines)
    {
        const int cols = FishTracker::MASK_WIDTH, rows = FishTracker::MASK_HEIGHT;
        const cv::Size insetSize(cols * 2, rows * 2);
        FishPanelData data;
        data.lines = lines;
        data.plotSeconds = MOTION_PLOT_SECONDS;
        data.plots = !config_.computeBgMode && tracker_.isReady();
        if (!data.plots) {
            return data;
        }
        // each fish: its mask, the live fish and its motion
        data.fishes.resize(fishStats_.size());
        for (size_t i = 0; i < fishStats_.size(); i++) {
            FishStats& stats = fishStats_[i];
            FishPanelFish& out = data.fishes[i];
            out.motion.assign(stats.motion.begin(), stats.motion.end());

            // the mask
            const cv::Mat& fishMask = tracker_.getFishOutline((int)i);
            out.maskLabel = QString("fish mask");
            if (!fishMask.empty()) {
                cv::Mat gray;
                fishMask.convertTo(gray, CV_8U, 255.0);
                cv::resize(gray, gray, insetSize, 0, 0, cv::INTER_NEAREST);
                out.mask = QImage(gray.data, gray.cols, gray.rows, (int)gray.step, QImage::Format_Grayscale8).copy();
                out.maskLabel += QString(", %1 frames").arg(tracker_.getFishModelFrames((int)i));
            }
            else {
                out.maskLabel += QString(": not learned");
            }

            // the live fish, where it was found last if it is not found now
            out.fishLabel = QString("live fish");
            FishEllipse fish = i < result_.fishes.size() ? result_.fishes[i] : (i == 0 ? result_.ellipse : FishEllipse());
            if (fish.found && !showingStill_) {
                stats.lastShown = fish;
            }
            else {
                fish = stats.lastShown;
                out.fishLabel += fish.found ? QString(" (last found)") : QString(": not found yet");
            }
            if (fish.found && !currentImage_.empty()) {
                fish.x -= currentImageOffset_.x;
                fish.y -= currentImageOffset_.y;
                fish.centerX -= currentImageOffset_.x; // the crop is around the centre of the ellipse
                fish.centerY -= currentImageOffset_.y;
                cv::Mat crop = tracker_.cropLikeFishMask(currentImage_, fish, insetSize, (int)i), inset;
                if (!crop.empty()) {
                    cv::normalize(crop, crop, 0, 255, cv::NORM_MINMAX); // a faint larva shows too
                    cv::cvtColor(crop, inset, cv::COLOR_GRAY2BGR);
                    // Green ticks at the borders: extended, they meet where the green cross
                    // (the point reported) is in the video
                    cv::Mat toCrop;
                    cv::invertAffineTransform(cv::Mat(tracker_.cropLikeFishMaskTransform(fish, insetSize, (int)i)), toCrop);
                    double hx = fish.x;
                    double hy = fish.y;
                    int px = cvRound(toCrop.at<double>(0, 0) * hx + toCrop.at<double>(0, 1) * hy + toCrop.at<double>(0, 2));
                    int py = cvRound(toCrop.at<double>(1, 0) * hx + toCrop.at<double>(1, 1) * hy + toCrop.at<double>(1, 2));
                    const int tick = std::max(4, insetSize.height / 8);
                    const cv::Scalar green(0, 255, 0);
                    if (px >= 0 && px < inset.cols) {
                        cv::line(inset, cv::Point(px, 0), cv::Point(px, tick), green, 1);
                        cv::line(inset, cv::Point(px, inset.rows - 1 - tick), cv::Point(px, inset.rows - 1), green, 1);
                    }
                    if (py >= 0 && py < inset.rows) {
                        cv::line(inset, cv::Point(0, py), cv::Point(tick, py), green, 1);
                        cv::line(inset, cv::Point(inset.cols - 1 - tick, py), cv::Point(inset.cols - 1, py), green, 1);
                    }
                    cv::cvtColor(inset, inset, cv::COLOR_BGR2RGB);
                    out.fish = QImage(inset.data, inset.cols, inset.rows, (int)inset.step, QImage::Format_RGB888).copy();
                }
            }
        }
        return data;
    }

    QString FishTrackPlugin::getName()
    {
        return PLUGIN_NAME;
    }

    QString FishTrackPlugin::getDisplayName()
    {
        return PLUGIN_DISPLAY_NAME;
    }

    QVariantMap FishTrackPlugin::getConfigAsMap()
    {
        acquireLock();
        QVariantMap configMap = config_.toMap();
        releaseLock();
        return configMap;
    }

    RtnStatus FishTrackPlugin::setConfigFromMap(QVariantMap configMap)
    {
        acquireLock();
        FishTrackConfig config = config_;
        releaseLock();
        RtnStatus rtnStatus = config.fromMap(configMap);
        if (!rtnStatus.success) {
            return rtnStatus;
        }
        return applyConfig(config);
    }

    RtnStatus FishTrackPlugin::setConfigFromJson(QByteArray jsonArray)
    {
        RtnStatus rtnStatus;
        QJsonParseError parseError;
        QJsonDocument doc = QJsonDocument::fromJson(jsonArray, &parseError);
        if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
            rtnStatus.success = false;
            rtnStatus.message = QString("FishTrack: unable to parse configuration json: %1").arg(parseError.errorString());
            return rtnStatus;
        }
        return setConfigFromMap(doc.object().toVariantMap());
    }

    // Set the configuration and prepare the tracker for it. The background image is
    // read if its file changed (or always with reloadBackground).
    RtnStatus FishTrackPlugin::applyConfig(FishTrackConfig config, bool reloadBackground)
    {
        RtnStatus rtnStatus;
        cv::Mat newBgImage;
        const QString path = config.bgImageFilePath;
        bool wantRead = !path.isEmpty() && (reloadBackground || path != loadedBgPath_ || bgImage_.empty());
        // in "compute background" mode the file is the output, it need not exist yet
        if (wantRead && (QFileInfo::exists(path) || !config.computeBgMode)) {
            try {
                newBgImage = cv::imread(path.toStdString(), cv::IMREAD_GRAYSCALE);
            }
            catch (const cv::Exception& e) {
                fprintf(stderr, "FishTrack: error reading background image: %s\n", e.what());
            }
            if (newBgImage.empty()) {
                rtnStatus.success = false;
                rtnStatus.message = QString("FishTrack: could not read background image %1").arg(path);
                fprintf(stderr, "%s\n", rtnStatus.message.toStdString().c_str());
            }
            else {
                printf("FishTrack: background image %s, %d x %d\n", path.toStdString().c_str(), newBgImage.cols, newBgImage.rows);
                fflush(stdout);
            }
        }

        setRoiCorners(config);
        acquireLock();
        config_ = config;
        if (fishStats_.size() != (size_t)std::max(1, config.track.numFish)) {
            // the number of fish was changed: their statistics start again
            fishStats_.assign((size_t)std::max(1, config.track.numFish), FishStats());
        }
        if (!newBgImage.empty()) {
            bgImage_ = newBgImage;
            loadedBgPath_ = path;
        }
        if (!bgImage_.empty()) {
            setDefaultRoi();
            setTrackerBackground();
        }
        releaseLock();
        lastFramePreviewed_ = -1;
        updateUiFromConfig();
        return rtnStatus;
    }

    FishTrackStats FishTrackPlugin::getStats()
    {
        acquireLock();
        FishTrackStats stats = stats_;
        for (auto it = recent_.rbegin(); it != recent_.rend() && timeStamp_ - it->time <= 10.0; ++it) {
            stats.last10sReceived += it->received;
            if (it->found) stats.last10sFound++;
        }
        for (const FishStats& fish : fishStats_) {
            stats.fishFramesFound.push_back(fish.framesFound);
        }
        releaseLock();
        return stats;
    }

    // Commands of the HTTP interface (plugin-cmd). The track commands have the names
    // and meaning of the FlyTrack plugin.
    RtnStatus FishTrackPlugin::runCmdFromMap(QVariantMap cmdMap, bool showErrorDlg, QString& value)
    {
        RtnStatus rtnStatus;
        QString errMsgTitle("Plugin runCmdFromMap Error");
        if (!cmdMap.contains("cmd") || !cmdMap["cmd"].canConvert<QString>()) {
            rtnStatus.success = false;
            rtnStatus.message = QString("FishTrackPlugin::runCmdFromMap: cmd not found in map");
        }
        else {
            QString cmd = cmdMap["cmd"].toString();
            if (cmd == "pop-front-track" || cmd == "pop-back-track" || cmd == "get-last-clear-track") {
                trackDequePtr_->acquireLock();
                if (trackDequePtr_->empty()) {
                    rtnStatus.success = false;
                    rtnStatus.message = QString("Track queue empty");
                }
                else if (cmd == "pop-front-track") {
                    value = fishTrackResultToJson(trackDequePtr_->front());
                    trackDequePtr_->pop_front();
                }
                else {
                    value = fishTrackResultToJson(trackDequePtr_->back());
                    if (cmd == "pop-back-track") trackDequePtr_->pop_back();
                    else trackDequePtr_->clear();
                }
                trackDequePtr_->releaseLock();
                return rtnStatus; // an empty queue is no reason for a dialog
            }
            else if (cmd == "get-arena-params") {
                acquireLock();
                FishTrackResult arena;
                const FishTrackParams& params = config_.track;
                if (params.roiType == FISH_ROI_CIRCLE) {
                    arena.ellipse.found = true;
                    arena.ellipse.x = params.roiCenterX;
                    arena.ellipse.y = params.roiCenterY;
                    arena.ellipse.a = params.roiRadius;
                    arena.ellipse.b = params.roiRadius;
                }
                else if (params.roiType == FISH_ROI_RECTANGLE) {
                    // centre and half sides of the rectangle
                    arena.ellipse.found = true;
                    arena.ellipse.x = params.roiLeft + params.roiWidth / 2.0;
                    arena.ellipse.y = params.roiTop + params.roiHeight / 2.0;
                    arena.ellipse.a = params.roiWidth / 2.0;
                    arena.ellipse.b = params.roiHeight / 2.0;
                }
                else if (params.roiType == FISH_ROI_CORNERS && params.roiCorners.size() >= 3) {
                    // centre and half sides of the box around the corners
                    double x0 = params.roiCorners[0].x, x1 = x0, y0 = params.roiCorners[0].y, y1 = y0;
                    for (const cv::Point2d& corner : params.roiCorners) {
                        x0 = std::min(x0, corner.x);
                        y0 = std::min(y0, corner.y);
                        x1 = std::max(x1, corner.x);
                        y1 = std::max(y1, corner.y);
                    }
                    arena.ellipse.found = true;
                    arena.ellipse.x = (x0 + x1) / 2.0;
                    arena.ellipse.y = (y0 + y1) / 2.0;
                    arena.ellipse.a = (x1 - x0) / 2.0;
                    arena.ellipse.b = (y1 - y0) / 2.0;
                }
                releaseLock();
                value = fishTrackResultToJson(arena);
            }
            else if (cmd == "get-stats") {
                value = statsToJson(getStats());
            }
            else {
                rtnStatus.success = false;
                rtnStatus.message = QString("FishTrackPlugin::runCmdFromMap: unknown cmd %1").arg(cmd);
            }
        }
        if (!rtnStatus.success && showErrorDlg) {
            QMessageBox::critical(this, errMsgTitle, rtnStatus.message);
        }
        return rtnStatus;
    }

    QString FishTrackPlugin::getLogFileExtension()
    {
        return LOG_FILE_EXTENSION;
    }

    QString FishTrackPlugin::getLogFilePostfix()
    {
        return LOG_FILE_POSTFIX;
    }

    QString FishTrackPlugin::getLogFileFullPath(bool includeAutoNaming)
    {
        if (!config_.trackFilePath.isEmpty()) {
            return config_.trackFilePath;
        }
        return BiasPlugin::getLogFileFullPath(includeAutoNaming);
    }

    // Protected
    // ------------------------------------------------------------------------

    void FishTrackPlugin::showEvent(QShowEvent *event)
    {
        QDialog::showEvent(event);
        updateUiFromConfig();
    }

    // lock is held by the caller
    void FishTrackPlugin::trackFrame(const StampedImage& frame)
    {
        FishTrackResult result;
        result.frame = frame.frameCount;
        result.captureTime = frame.timeStamp;

        bool canTrack = tracker_.isReady() && frame.image.size() == tracker_.getImageSize()
            && frame.image.type() == CV_8UC1;
        if (!canTrack && !warnedNotReady_) {
            warnedNotReady_ = true;
            if (!tracker_.isReady()) {
                fprintf(stderr, "FishTrack: no background image, frames are not tracked\n");
            }
            else {
                fprintf(stderr, "FishTrack: frame is %d x %d (type %d), background image is %d x %d (8 bit mono), frames are not tracked\n",
                        frame.image.cols, frame.image.rows, frame.image.type(),
                        tracker_.getImageSize().width, tracker_.getImageSize().height);
            }
        }
        if (canTrack && !modelsLoadTried_) {
            // The models of the fish of the last capture: read with the first frame,
            // when the tracker has the background of this capture (the camera's crop).
            modelsLoadTried_ = true;
            if (!config_.fishModelFilePath.isEmpty() && QFileInfo::exists(config_.fishModelFilePath)) {
                bool loaded = tracker_.loadModels(config_.fishModelFilePath.toStdString());
                printf("FishTrack: models of the fish %s %s\n", loaded ? "read from" : "NOT read (not for this kind and number of fish) from",
                        config_.fishModelFilePath.toStdString().c_str());
                fflush(stdout);
            }
        }
        if (canTrack) {
            auto start = std::chrono::steady_clock::now();
            if (config_.track.numFish > 1) {
                result.fishes = tracker_.trackAll(frame.image, frame.timeStamp);
            }
            else {
                result.fishes.assign(1, tracker_.track(frame.image, frame.timeStamp));
            }
            result.lit = tracker_.lastFrameLit();
            // positions in pixels of the whole camera image, cropped or not
            for (FishEllipse& fish : result.fishes) {
                fish.x += cameraCrop_.x;
                fish.y += cameraCrop_.y;
                fish.centerX += cameraCrop_.x;
                fish.centerY += cameraCrop_.y;
                fish.bodyX += cameraCrop_.x;
                fish.bodyY += cameraCrop_.y;
                fish.headX += cameraCrop_.x;
                fish.headY += cameraCrop_.y;
            }
            result.ellipse = result.fishes.empty() ? FishEllipse() : result.fishes[0];
            result.procMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        }
        if (canTrack && bgVideoWriter_ && frame.timeStamp >= nextBgVideoTime_) {
            bgVideoWriter_->push(tracker_.getBackground().clone());
            nextBgVideoTime_ = frame.timeStamp + config_.bgVideoInterval;
        }
        result.trackedTime = QDateTime::currentMSecsSinceEpoch();
        QPointF originPos;
        if (config_.origin(originPos)) {
            result.haveOrigin = true;
            result.originX = originPos.x();
            result.originY = originPos.y();
        }
        result_ = result;

        stats_.framesProcessed++;
        stats_.sumMs += result.procMs;
        // the first frame includes one-off work (OpenCL start, memory), it is not typical
        if (stats_.framesProcessed > 1) {
            stats_.maxMs = std::max(stats_.maxMs, result.procMs);
            msHistogram_[std::min(msHistogram_.size() - 1, (size_t)std::max(0.0, result.procMs * 100.0))]++;
        }
        // with several fish a frame counts if all of them were found
        bool allFound = !result.fishes.empty();
        for (const FishEllipse& fish : result.fishes) {
            allFound = allFound && fish.found;
        }
        if (allFound) {
            stats_.framesFound++;
        }
        // each fish: its area, its speed and its heading
        if (!result.fishes.empty() && result.fishes.size() != fishStats_.size()) {
            fishStats_.resize(result.fishes.size());
        }
        unsigned int fishFound = 0;
        for (size_t i = 0; i < fishStats_.size(); i++) {
            FishStats& stats = fishStats_[i];
            const FishEllipse fish = i < result.fishes.size() ? result.fishes[i] : FishEllipse();
            if (fish.found) {
                if (i < 32) {
                    fishFound |= 1u << i;
                }
                stats.framesFound++;
                stats.areaHistogram[std::min(stats.areaHistogram.size() - 1, (size_t)std::max(0.0, fish.area))]++;
                stats.maxArea = std::max(stats.maxArea, fish.area);
                double dt = result.captureTime - stats.prevTime;
                stats.speed = -1.0;
                if (stats.havePrev && dt > 0.0) {
                    stats.speed = std::hypot(fish.x - stats.prevX, fish.y - stats.prevY) / dt;
                    stats.speedHistogram[std::min(stats.speedHistogram.size() - 1, (size_t)stats.speed)]++;
                    stats.maxSpeed = std::max(stats.maxSpeed, stats.speed);
                }
                stats.havePrev = true;
                stats.prevX = fish.x;
                stats.prevY = fish.y;
                stats.prevTime = result.captureTime;
            }
            else {
                if (fish.predicted) {
                    stats.framesPredicted++;
                }
                stats.havePrev = false;
                stats.speed = -1.0;
            }
            stats.motion.push_back({result.captureTime, (float)stats.speed, (float)fish.theta, fish.found});
            while (!stats.motion.empty() && result.captureTime - stats.motion.front().time > MOTION_PLOT_SECONDS) {
                stats.motion.pop_front();
            }
        }
        // for the share of the last 10 s and 60 s; frames skipped count as not found,
        // unlit frames do not count
        if (result.lit) {
            recent_.push_back({frame.timeStamp, batchReceived_, allFound, fishFound});
        }
        while (!recent_.empty() && frame.timeStamp - recent_.front().time > 60.0) {
            recent_.pop_front();
        }

        trackDequePtr_->acquireLock();
        while ((int)trackDequePtr_->size() >= config_.maxTrackQueueLength) {
            trackDequePtr_->pop_front();
        }
        trackDequePtr_->push_back(result);
        trackDequePtr_->releaseLock();

        if (loggingEnabled_ && logFile_.isOpen()) {
            if (!firstLogEntry_) {
                logStream_ << ",\n";
            }
            firstLogEntry_ = false;
            logStream_ << "    " << fishTrackResultToJson(result);
        }
    }

    // lock is held by the caller
    void FishTrackPlugin::collectBackgroundFrame(const StampedImage& frame)
    {
        if (frame.image.empty() || frame.image.type() != CV_8UC1) {
            return;
        }
        if (!bgFrames_.empty()) {
            if (frame.image.size() != bgFrames_[0].size()) {
                return;
            }
            if (frame.frameCount < lastBgFrame_ + bgSkip_) {
                return;
            }
        }
        if (config_.track.minLitFraction > 0.0) {
            // pulsed light: only frames about as bright as the brightest so far
            double mean = cv::mean(frame.image)[0];
            bgMaxMean_ = std::max(bgMaxMean_, mean);
            if (mean < config_.track.minLitFraction * bgMaxMean_) {
                return;
            }
        }
        bgFrames_.push_back(frame.image.clone());
        lastBgFrame_ = frame.frameCount;
        if ((int)bgFrames_.size() > MAX_BG_FRAMES) {
            std::vector<cv::Mat> kept;
            for (size_t i = 0; i < bgFrames_.size(); i += 2) {
                kept.push_back(bgFrames_[i]);
            }
            bgFrames_.swap(kept);
            bgSkip_ *= 2;
        }
    }

    // Median of the frames collected, saved to the background image file and used as
    // the background from now on. Runs on the GUI thread after the capture stopped.
    void FishTrackPlugin::finishComputeBgMode()
    {
        acquireLock();
        std::vector<cv::Mat> frames;
        frames.swap(bgFrames_);
        QString path = config_.bgImageFilePath;
        releaseLock();
        if (frames.empty()) {
            fprintf(stderr, "FishTrack: no frames collected, no background image computed\n");
            return;
        }
        if (config_.track.minLitFraction > 0.0) {
            // pulsed light: drop frames darker than minLitFraction of the brightest (kept
            // before a brighter one came), and scale the others to its brightness
            std::vector<double> means;
            double maxMean = 0.0;
            for (const cv::Mat& f : frames) {
                means.push_back(cv::mean(f)[0]);
                maxMean = std::max(maxMean, means.back());
            }
            std::vector<cv::Mat> lit;
            for (size_t i = 0; i < frames.size(); i++) {
                if (means[i] >= config_.track.minLitFraction * maxMean && means[i] > 0.0) {
                    cv::Mat scaled;
                    frames[i].convertTo(scaled, CV_8U, maxMean / means[i]);
                    lit.push_back(scaled);
                }
            }
            frames.swap(lit);
        }
        printf("FishTrack: computing background image from %d frames\n", (int)frames.size());
        fflush(stdout);
        cv::Mat median = medianOfImages(frames);
        frames.clear();

        if (path.isEmpty()) {
            path = QFileDialog::getSaveFileName(this, "Save Background Image File", QString(),
                    "Image Files (*.png *.jpg *.bmp)");
        }
        bool saved = false;
        if (!path.isEmpty()) {
            try {
                saved = cv::imwrite(path.toStdString(), median);
            }
            catch (const cv::Exception& e) {
                fprintf(stderr, "FishTrack: error writing background image: %s\n", e.what());
            }
        }
        if (saved) {
            printf("FishTrack: background image saved to %s\n", path.toStdString().c_str());
            fflush(stdout);
        }
        else {
            fprintf(stderr, "FishTrack: background image not saved, file path: '%s'\n", path.toStdString().c_str());
            QMessageBox::warning(this, QString("Background image not saved"),
                    QString("Could not save the background image to file '%1'. "
                        "It is used for tracking until BIAS closes, but it is not on disk.").arg(path));
        }

        acquireLock();
        bgImage_ = median;
        if (saved) {
            config_.bgImageFilePath = path;
            loadedBgPath_ = path;
        }
        setDefaultRoi();
        setTrackerBackground();
        releaseLock();
        updateUiFromConfig();
    }

    // A ROI without a size would hide the whole image: use the largest circle which
    // fits into the image, or the whole image. lock is held by the caller.
    void FishTrackPlugin::setDefaultRoi()
    {
        FishTrackParams& params = config_.track;
        if (bgImage_.empty()) {
            return;
        }
        if (params.roiType == FISH_ROI_CIRCLE && params.roiRadius <= 0.0) {
            params.roiCenterX = bgImage_.cols / 2.0;
            params.roiCenterY = bgImage_.rows / 2.0;
            params.roiRadius = std::min(bgImage_.cols, bgImage_.rows) / 2.0;
        }
        if (params.roiType == FISH_ROI_RECTANGLE && (params.roiWidth <= 0.0 || params.roiHeight <= 0.0)) {
            params.roiLeft = 0.0;
            params.roiTop = 0.0;
            params.roiWidth = bgImage_.cols;
            params.roiHeight = bgImage_.rows;
        }
    }

    // The track is written if logging is on in BIAS or a track file is set
    void FishTrackPlugin::openTrackFile()
    {
        loggingEnabled_ = false;
        firstLogEntry_ = true;
        if (config_.computeBgMode) {
            return;
        }
        if (!getCameraWindow()->isLoggingEnabled() && config_.trackFilePath.isEmpty()) {
            return;
        }
        QString path = getLogFileFullPath(true);
        logFile_.setFileName(path);
        if (logFile_.open(QIODevice::WriteOnly | QIODevice::Text)) {
            logStream_.setDevice(&logFile_);
            logStream_ << "{\n  \"track\": [\n";
            loggingEnabled_ = true;
            printf("FishTrack: writing track to %s\n", path.toStdString().c_str());
            fflush(stdout);
        }
        else {
            fprintf(stderr, "FishTrack: failed to open track file %s\n", path.toStdString().c_str());
        }
    }

    void FishTrackPlugin::closeTrackFile()
    {
        if (loggingEnabled_ && logFile_.isOpen()) {
            logStream_ << "\n  ]\n}\n";
            logStream_.flush();
            logFile_.close();
        }
        loggingEnabled_ = false;
    }

    QString FishTrackPlugin::statsToJson(const FishTrackStats& stats)
    {
        acquireLock();
        QString algorithm = QString::fromStdString(fishTrackAlgorithmToString(config_.track.algorithm));
        bool openCLFallback = tracker_.usedOpenCLFallback();
        releaseLock();
        QString json = QString("{");
        json += QString("\"frames_received\": %1,").arg(stats.framesReceived);
        json += QString("\"frames_processed\": %1,").arg(stats.framesProcessed);
        json += QString("\"frames_skipped\": %1,").arg(stats.framesSkipped);
        json += QString("\"frames_found\": %1,").arg(stats.framesFound);
        QStringList fishFound;
        for (unsigned long n : stats.fishFramesFound) {
            fishFound << QString::number(n);
        }
        json += QString("\"fish_frames_found\": [%1],").arg(fishFound.join(","));
        json += QString("\"frames_unlit\": %1,").arg(stats.framesUnlit);
        json += QString("\"last_10s_received\": %1,").arg(stats.last10sReceived);
        json += QString("\"last_10s_found\": %1,").arg(stats.last10sFound);
        json += QString("\"last_10s_share\": %1,").arg(stats.last10sReceived > 0
                ? (double)stats.last10sFound / stats.last10sReceived : 0.0, 0, 'f', 4);
        json += QString("\"mean_ms\": %1,").arg(stats.framesProcessed > 0 ? stats.sumMs / stats.framesProcessed : 0.0, 0, 'f', 3);
        json += QString("\"max_ms\": %1,").arg(stats.maxMs, 0, 'f', 3);
        json += QString("\"algorithm\": \"%1\",").arg(algorithm);
        json += QString("\"opencl_fallback\": %1").arg(openCLFallback ? "true" : "false");
        json += QString("}");
        return json;
    }

    // Settings dialog
    // ------------------------------------------------------------------------

    void FishTrackPlugin::setupUi()
    {
        setWindowTitle(QString("Fish Track Settings"));

        modeComboBox_ = new QComboBox(this);
        modeComboBox_->addItem("Track Fish");
        modeComboBox_->addItem("Compute Background Image");

        bgImageFilePathLineEdit_ = new QLineEdit(this);
        bgImageFilePathLineEdit_->setMinimumWidth(320);
        bgImageFilePathButton_ = new QPushButton("...", this);
        bgImageFilePathButton_->setMaximumWidth(32);
        loadBgButton_ = new QPushButton("Load", this);
        QHBoxLayout *bgLayout = new QHBoxLayout();
        bgLayout->addWidget(bgImageFilePathLineEdit_);
        bgLayout->addWidget(bgImageFilePathButton_);
        bgLayout->addWidget(loadBgButton_);

        nFramesSkipSpinBox_ = new QSpinBox(this);
        nFramesSkipSpinBox_->setRange(1, 1000000);
        nFramesSkipSpinBox_->setToolTip("Frames between two frames kept for the background image");

        algorithmComboBox_ = new QComboBox(this);
        algorithmComboBox_->addItem("Subsample (every n-th pixel)", FISH_ALG_SUBSAMPLE);
        algorithmComboBox_->addItem("Resize (average of n x n pixels)", FISH_ALG_RESIZE_AREA);
        algorithmComboBox_->addItem("Full resolution", FISH_ALG_FULL_RES);
        algorithmComboBox_->addItem("GPU (OpenCL)", FISH_ALG_OPENCL);

        downsampleSpinBox_ = new QSpinBox(this);
        downsampleSpinBox_->setRange(1, 64);
        downsampleSpinBox_->setToolTip("n: the fish is searched on an image reduced by this factor");
        refineCheckBox_ = new QCheckBox("Fit the fish at full resolution", this);
        refineCheckBox_->setToolTip("Fit the ellipse at full resolution in a box around the fish found on the reduced image");

        fishVsBgComboBox_ = new QComboBox(this);
        fishVsBgComboBox_->addItem("Fish darker than background", FISH_DARKER_THAN_BG);
        fishVsBgComboBox_->addItem("Fish brighter than background", FISH_BRIGHTER_THAN_BG);
        fishVsBgComboBox_->addItem("Any difference", FISH_ANY_DIFFERENCE_BG);

        relativeThresholdSpinBox_ = new QDoubleSpinBox(this);
        relativeThresholdSpinBox_->setRange(0.0, 1.0);
        relativeThresholdSpinBox_->setDecimals(2);
        relativeThresholdSpinBox_->setSingleStep(0.05);
        relativeThresholdSpinBox_->setToolTip("A pixel is foreground if it differs from the background by this fraction of the background brightness");
        thresholdSpinBox_ = new QSpinBox(this);
        thresholdSpinBox_->setRange(0, 255);
        thresholdSpinBox_->setToolTip("... and by at least this many gray levels");
        maxCandidatesSpinBox_ = new QSpinBox(this);
        maxCandidatesSpinBox_->setRange(1, 100);
        maxCandidatesSpinBox_->setToolTip("Largest blobs which are scored per frame");
        speedScaleSpinBox_ = new QDoubleSpinBox(this);
        speedScaleSpinBox_->setRange(1.0, 1000000.0);
        speedScaleSpinBox_->setDecimals(0);
        speedScaleSpinBox_->setSingleStep(50.0);
        speedScaleSpinBox_->setToolTip("Speed at which the fish likelihood is 0.6; it is 0.14 at twice this speed");
        maskAdaptFramesSpinBox_ = new QSpinBox(this);
        maskAdaptFramesSpinBox_->setRange(1, 1000000);
        maskAdaptFramesSpinBox_->setToolTip("Frames the fish mask is averaged over");
        maskUpdateLikelihoodSpinBox_ = new QDoubleSpinBox(this);
        maskUpdateLikelihoodSpinBox_->setRange(0.0, 1.0);
        maskUpdateLikelihoodSpinBox_->setDecimals(2);
        maskUpdateLikelihoodSpinBox_->setSingleStep(0.05);
        maskUpdateLikelihoodSpinBox_->setToolTip("Likelihood (fish x mask) a frame needs to update the fish mask");
        minAreaSpinBox_ = new QSpinBox(this);
        minAreaSpinBox_->setRange(1, 100000000);
        minAreaSpinBox_->setToolTip("Smallest area of the fish, in pixels of the full image");
        mergeCellsSpinBox_ = new QSpinBox(this);
        mergeCellsSpinBox_->setRange(0, 50);
        mergeCellsSpinBox_->setToolTip("Pieces of the foreground this many cells (of the downsample factor) apart are one candidate: a larva falls apart into eyes, body and tail. 0: none");
        bootstrapMinAreaSpinBox_ = new QSpinBox(this);
        bootstrapMinAreaSpinBox_->setRange(0, 100000000);
        bootstrapMinAreaSpinBox_->setSingleStep(100);
        bootstrapMinAreaSpinBox_->setToolTip("While the fish is learned, only a candidate of at least this area (pixels) is taken as the fish");
        maxAreaSpinBox_ = new QSpinBox(this);
        maxAreaSpinBox_->setRange(0, 100000000);
        maxAreaSpinBox_->setSingleStep(1000);
        maxAreaSpinBox_->setToolTip("Blobs larger than this (pixels of the full image) are never the fish, "
                "for example an arm or a change of the light. 0: no limit");
        shiftToleranceSpinBox_ = new QSpinBox(this);
        shiftToleranceSpinBox_->setRange(0, 50);
        shiftToleranceSpinBox_->setToolTip("Waves on the surface move the image of the background by a few pixels. "
                "A pixel only counts if it is darker or brighter than all background pixels within this distance. 0: off");
        pathTrackingCheckBox_ = new QCheckBox("Path tracking: the fish is the end of the most likely path over all frames", this);
        pathTrackingCheckBox_->setToolTip("Instead of the most likely blob in this frame. A single frame in which something "
                "else looks like the fish does not take the track away, and the fish is reported as not found while it is hidden");

        roiTypeComboBox_ = new QComboBox(this);
        roiTypeComboBox_->addItem("None");
        roiTypeComboBox_->addItem("Circle");
        roiTypeComboBox_->addItem("Rectangle");
        roiTypeComboBox_->addItem("Four corners");
        roiTypeComboBox_->setToolTip("Only the inside of the ROI is searched. Four corners: the area between 4 points "
                "you click on the corners of the tank floor (\"Set corners\"), for a tank which is not straight in "
                "the image; the origin is the mean of the 4 points.");
        roiInsetSpinBox_ = new QDoubleSpinBox(this);
        roiInsetSpinBox_->setObjectName("roiInsetSpinBox");
        roiInsetSpinBox_->setRange(0.0, 500.0);
        roiInsetSpinBox_->setDecimals(0);
        roiInsetSpinBox_->setToolTip("The border of the ROI is moved inwards by this many pixels, so that the bright line "
                "where a wall of the tank meets its bottom is outside of it. The yellow outline shows the border as moved. 0: off");
        roiCenterXSpinBox_ = new QDoubleSpinBox(this);
        roiCenterYSpinBox_ = new QDoubleSpinBox(this);
        roiRadiusSpinBox_ = new QDoubleSpinBox(this);
        roiLeftSpinBox_ = new QDoubleSpinBox(this);
        roiTopSpinBox_ = new QDoubleSpinBox(this);
        roiWidthSpinBox_ = new QDoubleSpinBox(this);
        roiHeightSpinBox_ = new QDoubleSpinBox(this);
        for (QDoubleSpinBox *spinBox : { roiCenterXSpinBox_, roiCenterYSpinBox_, roiRadiusSpinBox_,
                roiLeftSpinBox_, roiTopSpinBox_, roiWidthSpinBox_, roiHeightSpinBox_ }) {
            spinBox->setRange(0.0, 100000.0);
            spinBox->setDecimals(1);
        }
        QHBoxLayout *roiLayout = new QHBoxLayout();
        roiLayout->addWidget(new QLabel("Center X", this));
        roiLayout->addWidget(roiCenterXSpinBox_);
        roiLayout->addWidget(new QLabel("Center Y", this));
        roiLayout->addWidget(roiCenterYSpinBox_);
        roiLayout->addWidget(new QLabel("Radius", this));
        roiLayout->addWidget(roiRadiusSpinBox_);
        QHBoxLayout *roiRectLayout = new QHBoxLayout();
        roiRectLayout->addWidget(new QLabel("Left", this));
        roiRectLayout->addWidget(roiLeftSpinBox_);
        roiRectLayout->addWidget(new QLabel("Top", this));
        roiRectLayout->addWidget(roiTopSpinBox_);
        roiRectLayout->addWidget(new QLabel("Width", this));
        roiRectLayout->addWidget(roiWidthSpinBox_);
        roiRectLayout->addWidget(new QLabel("Height", this));
        roiRectLayout->addWidget(roiHeightSpinBox_);

        bgFadeTimeSpinBox_ = new QDoubleSpinBox(this);
        bgFadeTimeSpinBox_->setRange(0.0, 1000000.0);
        bgFadeTimeSpinBox_->setDecimals(0);
        bgFadeTimeSpinBox_->setSingleStep(10.0);
        bgFadeTimeSpinBox_->setToolTip("The background follows the scene: what does not move fades into it within about this time. "
                "0: the background image is not changed");

        headFromShapeCheckBox_ = new QCheckBox("Before the mask is built: head at the thicker end of the fish", this);
        showForegroundCheckBox_ = new QCheckBox("Show foreground pixels in the plugin preview", this);

        // The kind of fish presets many settings (applyFishType). Most of them have no
        // widget; they are set with Apply, once another kind was chosen here.
        fishTypeComboBox_ = new QComboBox(this);
        fishTypeComboBox_->setObjectName("fishTypeComboBox");
        fishTypeComboBox_->addItem("Larva", FISH_TYPE_LARVA);
        fishTypeComboBox_->addItem("Adult Danionella", FISH_TYPE_ADULT);
        fishTypeComboBox_->addItem("Custom (nothing preset)", FISH_TYPE_CUSTOM);
        fishTypeComboBox_->setToolTip("Presets how the fish is told from other things and how its head is found. "
                "Larva: a fish with two eyes to find. Adult Danionella: seen from above, no eye marks, often only "
                "its brightest parts show. With Apply, another kind than the one in use sets all its values, also "
                "those which are only in the configuration file. Custom: nothing is preset.");
        numFishSpinBox_ = new QSpinBox(this);
        numFishSpinBox_->setObjectName("numFishSpinBox");
        numFishSpinBox_->setRange(1, 100);
        numFishSpinBox_->setToolTip("Number of fish in the tank. Each has its own model and its own track; "
                "a frame counts as found only if all of them were found. Tested with 1 and 2 fish.");
        positionPointComboBox_ = new QComboBox(this);
        positionPointComboBox_->setObjectName("positionPointComboBox");
        positionPointComboBox_->addItem("Between the eyes", FISH_POSITION_EYES);
        positionPointComboBox_->addItem("Centre of the blob", FISH_POSITION_CENTER);
        positionPointComboBox_->addItem("Head end of the fish", FISH_POSITION_HEAD);
        positionPointComboBox_->addItem("Middle of the fish", FISH_POSITION_BODY);
        positionPointComboBox_->setToolTip("Which point of the fish x, y is. Between the eyes: for larvae. Head end and "
                "middle: from the model of the fish laid on it by its features, for adults; the middle is the steadier "
                "of the two, the head end swings with the heading.");
        maxSpeedSpinBox_ = new QDoubleSpinBox(this);
        maxSpeedSpinBox_->setObjectName("maxSpeedSpinBox");
        maxSpeedSpinBox_->setRange(0.0, 1000000.0);
        maxSpeedSpinBox_->setDecimals(0);
        maxSpeedSpinBox_->setSingleStep(100.0);
        maxSpeedSpinBox_->setToolTip("A fish cannot be farther from where it was last found than this speed x the time "
                "since then + the reach slack. 0: no limit");
        reachSlackSpinBox_ = new QDoubleSpinBox(this);
        reachSlackSpinBox_->setObjectName("reachSlackSpinBox");
        reachSlackSpinBox_->setRange(0.0, 100000.0);
        reachSlackSpinBox_->setDecimals(0);
        reachSlackSpinBox_->setSingleStep(5.0);
        reachSlackSpinBox_->setToolTip("Added to the distance the fish can have moved at the largest speed");
        fillHolesSpinBox_ = new QSpinBox(this);
        fillHolesSpinBox_->setObjectName("fillHolesSpinBox");
        fillHolesSpinBox_->setRange(0, 100);
        fillHolesSpinBox_->setToolTip("Gaps up to about twice this size in the outline of a candidate are closed "
                "and its holes filled. 0: off");
        minLitFractionSpinBox_ = new QDoubleSpinBox(this);
        minLitFractionSpinBox_->setObjectName("minLitFractionSpinBox");
        minLitFractionSpinBox_->setRange(0.0, 1.0);
        minLitFractionSpinBox_->setDecimals(2);
        minLitFractionSpinBox_->setSingleStep(0.05);
        minLitFractionSpinBox_->setToolTip("Pulsed light: a frame darker than this fraction of the background (inside "
                "the ROI) is unlit. It is not tracked and not counted. 0: off");

        autoFitRoiButton_ = new QPushButton("Auto-fit", this);
        autoFitRoiButton_->setToolTip("Guess the ROI from the background image: the lit tank inside its walls. "
                "Check the result; drag the ROI on the image to correct it.");
        cropCameraCheckBox_ = new QCheckBox("While tracking, the camera sends only the ROI (higher frame rate)", this);
        cropCameraCheckBox_->setToolTip("At the start of a capture the camera is cropped to the ROI and set back "
                "afterwards. If it ran at its highest frame rate, it runs at the higher maximum of the smaller image. "
                "Recorded videos are cropped as well.");

        originPointsButton_ = new QPushButton("Set origin points", this);
        originPointsButton_->setCheckable(true);
        originPointsButton_->setToolTip("While pressed: on the background image a left click adds a point, a right click "
                "removes the nearest one. Rectangle ROI: 4 points, the origin (0,0) is their mean. Four corners ROI: the 4 "
                "corners of the tank floor, where its walls meet the bottom; the ROI is the area between them. Circle ROI: 3 points on "
                "the circumference, the origin is the centre of the circle. Positions are then from the origin, "
                "x to the right, y up, in camera pixels.");
        originLabel_ = new QLabel(this);
        QHBoxLayout *originLayout = new QHBoxLayout();
        originLayout->addWidget(originPointsButton_);
        originLayout->addWidget(originLabel_, 1);

        trackFilePathLineEdit_ = new QLineEdit(this);
        trackFilePathLineEdit_->setToolTip("File for the track. Empty: next to the video file, if logging is on");
        trackFilePathButton_ = new QPushButton("...", this);
        trackFilePathButton_->setMaximumWidth(32);
        QHBoxLayout *trackLayout = new QHBoxLayout();
        trackLayout->addWidget(trackFilePathLineEdit_);
        trackLayout->addWidget(trackFilePathButton_);

        fishModelFilePathLineEdit_ = new QLineEdit(this);
        fishModelFilePathLineEdit_->setObjectName("fishModelFilePathLineEdit");
        fishModelFilePathLineEdit_->setToolTip("File with the models of the fish: read at the start of a capture and "
                "written at its end, so that the fish and their head ends are known from the first frame. "
                "Use it where the light stays the same. Empty: no file");
        fishModelFilePathButton_ = new QPushButton("...", this);
        fishModelFilePathButton_->setMaximumWidth(32);
        QHBoxLayout *modelLayout = new QHBoxLayout();
        modelLayout->addWidget(fishModelFilePathLineEdit_);
        modelLayout->addWidget(fishModelFilePathButton_);

        statsLabel_ = new QLabel(this);

        // Two columns, so that the dialog stays lower than the screen. Left: the image,
        // the background, what is foreground, the ROI.
        QFormLayout *formLayout = new QFormLayout();
        formLayout->addRow("Mode", modeComboBox_);
        formLayout->addRow("Background image", bgLayout);
        formLayout->addRow("Background frame interval", nFramesSkipSpinBox_);
        formLayout->addRow("Algorithm", algorithmComboBox_);
        formLayout->addRow("Reduce image by", downsampleSpinBox_);
        formLayout->addRow("", refineCheckBox_);
        formLayout->addRow("Comparison", fishVsBgComboBox_);
        formLayout->addRow("Threshold (fraction of background)", relativeThresholdSpinBox_);
        formLayout->addRow("Threshold (gray levels, at least)", thresholdSpinBox_);
        formLayout->addRow("Minimum area (pixels)", minAreaSpinBox_);
        formLayout->addRow("Maximum area (pixels)", maxAreaSpinBox_);
        formLayout->addRow("Smallest fish to learn (pixels)", bootstrapMinAreaSpinBox_);
        formLayout->addRow("Merge pieces within (cells)", mergeCellsSpinBox_);
        formLayout->addRow("Fill holes (pixels)", fillHolesSpinBox_);
        formLayout->addRow("Wave tolerance (pixels)", shiftToleranceSpinBox_);
        formLayout->addRow("Unlit frame below (fraction of background)", minLitFractionSpinBox_);
        QHBoxLayout *roiTypeLayout = new QHBoxLayout();
        roiTypeLayout->addWidget(roiTypeComboBox_, 1);
        roiTypeLayout->addWidget(autoFitRoiButton_);
        formLayout->addRow("ROI", roiTypeLayout);
        formLayout->addRow("Circle", roiLayout);
        formLayout->addRow("Rectangle", roiRectLayout);
        formLayout->addRow("ROI inset (pixels)", roiInsetSpinBox_);
        formLayout->addRow("", cropCameraCheckBox_);
        formLayout->addRow("Origin", originLayout);

        // Right: the fish, how it is followed, the files
        QFormLayout *fishLayout = new QFormLayout();
        fishLayout->addRow("Kind of fish", fishTypeComboBox_);
        fishLayout->addRow("Number of fish", numFishSpinBox_);
        fishLayout->addRow("Position reported", positionPointComboBox_);
        fishLayout->addRow("Background fade time (s)", bgFadeTimeSpinBox_);
        fishLayout->addRow("Candidates per frame", maxCandidatesSpinBox_);
        fishLayout->addRow("Speed scale (pixels per second)", speedScaleSpinBox_);
        fishLayout->addRow("Largest speed (pixels per second)", maxSpeedSpinBox_);
        fishLayout->addRow("Reach slack (pixels)", reachSlackSpinBox_);
        fishLayout->addRow("Mask averaged over (frames)", maskAdaptFramesSpinBox_);
        fishLayout->addRow("Mask update likelihood", maskUpdateLikelihoodSpinBox_);
        fishLayout->addRow("", pathTrackingCheckBox_);
        fishLayout->addRow("", headFromShapeCheckBox_);
        fishLayout->addRow("", showForegroundCheckBox_);
        fishLayout->addRow("Fish model file", modelLayout);
        fishLayout->addRow("Track file", trackLayout);
        fishLayout->addRow("Tracking", statsLabel_);

        QPushButton *applyButton = new QPushButton("Apply", this);
        QPushButton *doneButton = new QPushButton("Done", this);
        QPushButton *cancelButton = new QPushButton("Cancel", this);
        doneButton->setDefault(true);
        QHBoxLayout *buttonLayout = new QHBoxLayout();
        buttonLayout->addWidget(applyButton);
        buttonLayout->addWidget(doneButton);
        buttonLayout->addWidget(cancelButton);

        // each column keeps its rows at the top
        QVBoxLayout *leftLayout = new QVBoxLayout();
        leftLayout->addLayout(formLayout);
        leftLayout->addStretch(1);
        QVBoxLayout *rightLayout = new QVBoxLayout();
        rightLayout->addLayout(fishLayout);
        rightLayout->addStretch(1);
        QHBoxLayout *columnsLayout = new QHBoxLayout();
        columnsLayout->addLayout(leftLayout);
        columnsLayout->addSpacing(16);
        columnsLayout->addLayout(rightLayout);

        QVBoxLayout *controlsLayout = new QVBoxLayout();
        controlsLayout->addLayout(columnsLayout, 1);
        controlsLayout->addLayout(buttonLayout);

        // background image with the ROI, scaled to the label with its aspect ratio kept
        bgPreviewLabel_ = new QLabel(this);
        bgPreviewLabel_->setMinimumSize(400, 400);
        bgPreviewLabel_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        bgPreviewLabel_->setAlignment(Qt::AlignCenter);
        bgPreviewLabel_->setFrameShape(QFrame::StyledPanel);
        bgPreviewLabel_->setText("No background image");
        bgPreviewLabel_->setToolTip("Drag the edges, corners or inside of the ROI to change it; "
                "drag outside of it to draw a new rectangle");
        bgPreviewLabel_->setMouseTracking(true);
        bgPreviewLabel_->installEventFilter(this);

        QHBoxLayout *mainLayout = new QHBoxLayout(this);
        mainLayout->addLayout(controlsLayout);
        mainLayout->addWidget(bgPreviewLabel_, 1);

        connect(applyButton, SIGNAL(clicked()), this, SLOT(applyPushButtonClicked()));
        connect(doneButton, SIGNAL(clicked()), this, SLOT(donePushButtonClicked()));
        connect(cancelButton, SIGNAL(clicked()), this, SLOT(cancelPushButtonClicked()));
        connect(loadBgButton_, SIGNAL(clicked()), this, SLOT(loadBgPushButtonClicked()));
        connect(bgImageFilePathButton_, SIGNAL(clicked()), this, SLOT(bgImageFilePathButtonClicked()));
        connect(trackFilePathButton_, SIGNAL(clicked()), this, SLOT(trackFilePathButtonClicked()));
        connect(fishModelFilePathButton_, SIGNAL(clicked()), this, SLOT(fishModelFilePathButtonClicked()));
        connect(fishTypeComboBox_, SIGNAL(currentIndexChanged(int)), this, SLOT(fishTypeSelectionChanged()));
        connect(modeComboBox_, SIGNAL(currentIndexChanged(int)), this, SLOT(uiSelectionChanged()));
        connect(algorithmComboBox_, SIGNAL(currentIndexChanged(int)), this, SLOT(uiSelectionChanged()));
        connect(roiTypeComboBox_, SIGNAL(currentIndexChanged(int)), this, SLOT(uiSelectionChanged()));
        connect(autoFitRoiButton_, SIGNAL(clicked()), this, SLOT(autoFitRoiButtonClicked()));
        connect(originPointsButton_, SIGNAL(toggled(bool)), this, SLOT(originPointsButtonToggled(bool)));
        for (QDoubleSpinBox *box : { roiCenterXSpinBox_, roiCenterYSpinBox_, roiRadiusSpinBox_,
                roiLeftSpinBox_, roiTopSpinBox_, roiWidthSpinBox_, roiHeightSpinBox_, roiInsetSpinBox_ }) {
            connect(box, SIGNAL(valueChanged(double)), this, SLOT(roiValuesChanged()));
        }

        statsTimer_ = new QTimer(this);
        connect(statsTimer_, SIGNAL(timeout()), this, SLOT(updateStatsLabel()));
        statsTimer_->start(STATS_TIMER_MS);
    }

    void FishTrackPlugin::updateUiFromConfig()
    {
        acquireLock();
        FishTrackConfig config = config_;
        releaseLock();
        modeComboBox_->setCurrentIndex(config.computeBgMode ? 1 : 0);
        bgImageFilePathLineEdit_->setText(config.bgImageFilePath);
        nFramesSkipSpinBox_->setValue(config.nFramesSkipBgEst);
        algorithmComboBox_->setCurrentIndex(algorithmComboBox_->findData(config.track.algorithm));
        downsampleSpinBox_->setValue(config.track.downsampleFactor);
        refineCheckBox_->setChecked(config.track.refineFullRes);
        fishVsBgComboBox_->setCurrentIndex(fishVsBgComboBox_->findData(config.track.fishVsBgMode));
        relativeThresholdSpinBox_->setValue(config.track.relativeThreshold);
        thresholdSpinBox_->setValue(config.track.backgroundThreshold);
        maxCandidatesSpinBox_->setValue(config.track.maxCandidates);
        speedScaleSpinBox_->setValue(config.track.speedScale);
        maskAdaptFramesSpinBox_->setValue(config.track.maskAdaptFrames);
        maskUpdateLikelihoodSpinBox_->setValue(config.track.maskUpdateLikelihood);
        minAreaSpinBox_->setValue(config.track.minArea);
        mergeCellsSpinBox_->setValue(config.track.mergeCells);
        bootstrapMinAreaSpinBox_->setValue((int)config.track.bootstrapMinArea);
        maxAreaSpinBox_->setValue((int)config.track.maxArea);
        shiftToleranceSpinBox_->setValue(config.track.shiftTolerance);
        pathTrackingCheckBox_->setChecked(config.track.pathTracking);
        roiTypeComboBox_->setCurrentIndex((int)config.track.roiType);
        roiLeftSpinBox_->setValue(config.track.roiLeft);
        roiTopSpinBox_->setValue(config.track.roiTop);
        roiWidthSpinBox_->setValue(config.track.roiWidth);
        roiHeightSpinBox_->setValue(config.track.roiHeight);
        roiInsetSpinBox_->setValue(config.track.roiInset);
        bgFadeTimeSpinBox_->setValue(config.track.bgFadeTime);
        roiCenterXSpinBox_->setValue(config.track.roiCenterX);
        roiCenterYSpinBox_->setValue(config.track.roiCenterY);
        roiRadiusSpinBox_->setValue(config.track.roiRadius);
        headFromShapeCheckBox_->setChecked(config.track.headFromShape);
        showForegroundCheckBox_->setChecked(config.showForeground);
        cropCameraCheckBox_->setChecked(config.cropCamera);
        trackFilePathLineEdit_->setText(config.trackFilePath);
        {
            // the kind in use, not a choice made in the dialog: nothing is preset
            QSignalBlocker blocker(fishTypeComboBox_);
            fishTypeComboBox_->setCurrentIndex(fishTypeComboBox_->findData(config.track.fishType));
        }
        numFishSpinBox_->setValue(config.track.numFish);
        positionPointComboBox_->setCurrentIndex(positionPointComboBox_->findData(config.track.positionPoint));
        maxSpeedSpinBox_->setValue(config.track.maxSpeed);
        reachSlackSpinBox_->setValue(config.track.reachSlack);
        fillHolesSpinBox_->setValue(config.track.fillHoles);
        minLitFractionSpinBox_->setValue(config.track.minLitFraction);
        fishModelFilePathLineEdit_->setText(config.fishModelFilePath);
        uiOriginPoints_ = config.originPoints;
        updateOriginLabel();
        setUiEnabled();
        updateBgPreview();
    }

    // Show the background image in use, with the ROI, in the dialog. The image is
    // reduced first: the pixmap kept is at most BG_PREVIEW_MAX_SIZE pixels wide.
    void FishTrackPlugin::updateBgPreview()
    {
        const int BG_PREVIEW_MAX_SIZE = 1024;
        acquireLock();
        cv::Mat bgImage = bgImage_; // shares the pixels, which are not changed once set
        FishTrackConfig config = config_;
        releaseLock();
        if (bgImage.empty()) {
            bgPreviewPixmap_ = QPixmap();
            bgPreviewGray_ = cv::Mat();
            bgPreviewSource_ = nullptr;
            bgPreviewLabel_->setPixmap(QPixmap());
            bgPreviewLabel_->setText("No background image");
            return;
        }
        // reduced once per background image: the ROI is redrawn while it is dragged
        if (bgImage.data != bgPreviewSource_ || bgPreviewGray_.empty()) {
            bgPreviewStep_ = std::max(1, (std::max(bgImage.cols, bgImage.rows) + BG_PREVIEW_MAX_SIZE - 1) / BG_PREVIEW_MAX_SIZE);
            cv::resize(bgImage, bgPreviewGray_, cv::Size(std::max(1, bgImage.cols / bgPreviewStep_), std::max(1, bgImage.rows / bgPreviewStep_)),
                    0, 0, cv::INTER_AREA);
            bgPreviewSource_ = bgImage.data;
            bgPreviewFullSize_ = bgImage.size();
        }
        // the ROI as it is in the dialog, applied or not
        getUiValues(config);
        cv::Mat rgb;
        cv::cvtColor(bgPreviewGray_, rgb, cv::COLOR_GRAY2RGB);
        drawRoi(rgb, config.track, 1.0 / bgPreviewStep_, cv::Scalar(255, 255, 0), 2);
        drawOrigin(rgb, config, 1.0 / bgPreviewStep_, cv::Point2d(0.0, 0.0));
        if (config.cropCamera && config.track.roiType != FISH_ROI_NONE) {
            // what the camera will send
            acquireLock();
            cv::Rect crop = cropRectFor(config);
            releaseLock();
            if (!crop.empty()) {
                double s = 1.0 / bgPreviewStep_;
                cv::rectangle(rgb, cv::Point(cvRound(crop.x * s), cvRound(crop.y * s)),
                        cv::Point(cvRound(crop.br().x * s), cvRound(crop.br().y * s)), cv::Scalar(255, 128, 0), 1);
            }
        }
        QImage image(rgb.data, rgb.cols, rgb.rows, (int)rgb.step, QImage::Format_RGB888);
        bgPreviewPixmap_ = QPixmap::fromImage(image); // copies the pixels
        scaleBgPreview();
    }

    void FishTrackPlugin::scaleBgPreview()
    {
        if (bgPreviewPixmap_.isNull()) {
            return;
        }
        QSize size = bgPreviewLabel_->contentsRect().size();
        if (size.isEmpty()) {
            return;
        }
        QPixmap scaled = bgPreviewPixmap_.scaled(size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        acquireLock();
        cv::Mat bgImage = bgImage_;
        releaseLock();
        if (zoomVisible_ && originPointsButton_->isChecked() && !bgImage.empty() && bgImage.type() == CV_8UC1) {
            // The pixels around the mouse, one camera pixel per screen pixel, in the corner
            // of the image opposite to the mouse; a crosshair where the mouse is
            const int zoomSize = std::min(240, std::min(scaled.width(), scaled.height()) / 2);
            int cx = cvRound(zoomImagePos_.x()), cy = cvRound(zoomImagePos_.y());
            cv::Rect wanted(cx - zoomSize / 2, cy - zoomSize / 2, zoomSize, zoomSize);
            cv::Rect inside = wanted & cv::Rect(0, 0, bgImage.cols, bgImage.rows);
            cv::Mat zoom(zoomSize, zoomSize, CV_8UC1, cv::Scalar(0));
            if (!inside.empty()) {
                bgImage(inside).copyTo(zoom(cv::Rect(inside.x - wanted.x, inside.y - wanted.y, inside.width, inside.height)));
            }
            cv::Mat zoomRgb;
            cv::cvtColor(zoom, zoomRgb, cv::COLOR_GRAY2RGB);
            // the points clicked so far
            for (const QPointF& p : uiOriginPoints_) {
                cv::Point q(cvRound(p.x()) - wanted.x, cvRound(p.y()) - wanted.y);
                cv::circle(zoomRgb, q, 4, cv::Scalar(255, 0, 255), 1, cv::LINE_AA);
            }
            const int c = zoomSize / 2;
            // a small crosshair: arms of 6 pixels, 2 pixels from the mouse pixel
            const int arm = 6, gap = 2;
            cv::line(zoomRgb, cv::Point(c, c - gap - arm), cv::Point(c, c - gap), cv::Scalar(0, 255, 0), 1);
            cv::line(zoomRgb, cv::Point(c, c + gap), cv::Point(c, c + gap + arm), cv::Scalar(0, 255, 0), 1);
            cv::line(zoomRgb, cv::Point(c - gap - arm, c), cv::Point(c - gap, c), cv::Scalar(0, 255, 0), 1);
            cv::line(zoomRgb, cv::Point(c + gap, c), cv::Point(c + gap + arm, c), cv::Scalar(0, 255, 0), 1);
            cv::rectangle(zoomRgb, cv::Rect(0, 0, zoomSize, zoomSize), cv::Scalar(255, 255, 0), 1);
            QImage zoomImage(zoomRgb.data, zoomRgb.cols, zoomRgb.rows, (int)zoomRgb.step, QImage::Format_RGB888);
            const int offset = 30; // the mouse stays at least this far outside of the zoom
            double shownScale = (double)scaled.width() / bgImage.cols;
            cv::Point corner = zoomCornerTowardsCentre(zoomImagePos_.x() * shownScale, zoomImagePos_.y() * shownScale,
                    scaled.width(), scaled.height(), zoomSize, offset);
            int x = corner.x, y = corner.y;
            x = std::max(0, std::min(scaled.width() - zoomSize, x));
            y = std::max(0, std::min(scaled.height() - zoomSize, y));
            QPainter painter(&scaled);
            painter.drawImage(x, y, zoomImage);
            painter.setPen(QColor(255, 255, 0));
            painter.drawText(x + 4, y + zoomSize - 6, QString("(%1, %2)").arg(cx).arg(cy));
        }
        bgPreviewLabel_->setPixmap(scaled);
    }

    // The points of the origin (white rings) and the origin (magenta cross). scale: image
    // pixels per pixel of the configuration; offset: where the image is in those pixels.
    void FishTrackPlugin::drawOrigin(cv::Mat& image, const FishTrackConfig& config, double scale, cv::Point2d offset) const
    {
        for (const QPointF& p : config.originPoints) {
            cv::Point q(cvRound((p.x() - offset.x) * scale), cvRound((p.y() - offset.y) * scale));
            cv::circle(image, q, 5, cv::Scalar(255, 255, 255), 1, cv::LINE_AA);
        }
        QPointF originPos;
        if (config.origin(originPos)) {
            cv::Point q(cvRound((originPos.x() - offset.x) * scale), cvRound((originPos.y() - offset.y) * scale));
            cv::drawMarker(image, q, cv::Scalar(255, 0, 255), cv::MARKER_CROSS, 9, 1);
        }
    }

    void FishTrackPlugin::updateOriginLabel()
    {
        int needed = FishTrackConfig::originPointsNeeded((FishRoiType)roiTypeComboBox_->currentIndex());
        if (needed == 0) {
            originLabel_->setText("needs a ROI");
            return;
        }
        const bool corners = roiTypeComboBox_->currentIndex() == FISH_ROI_CORNERS;
        FishTrackConfig config;
        config.track.roiType = (FishRoiType)roiTypeComboBox_->currentIndex();
        config.originPoints = uiOriginPoints_;
        QPointF originPos;
        if (config.origin(originPos)) {
            originLabel_->setText(QString(corners ? "%1 corners, origin at (%2, %3)" : "%1 points, origin at (%2, %3)").arg(needed)
                    .arg(originPos.x(), 0, 'f', 1).arg(originPos.y(), 0, 'f', 1));
        }
        else if (corners) {
            originLabel_->setText(QString("%1 of %2 corners: %3").arg(uiOriginPoints_.size()).arg(needed)
                    .arg(uiOriginPoints_.size() >= 3 ? "camera pixels" : "no ROI yet, the whole image is searched"));
        }
        else {
            originLabel_->setText(QString("%1 of %2 points: camera pixels").arg(uiOriginPoints_.size()).arg(needed));
        }
    }

    void FishTrackPlugin::originPointsButtonToggled(bool checked)
    {
        zoomVisible_ = false;
        bgPreviewLabel_->setCursor(checked ? Qt::CrossCursor : Qt::ArrowCursor);
        scaleBgPreview();
    }

    // Left click: add a point (up to the number the ROI needs); right click: remove the
    // nearest point; moving: the zoom follows the mouse
    bool FishTrackPlugin::handleOriginMouse(QEvent *event)
    {
        if (!originPointsButton_->isChecked()) {
            return false;
        }
        QEvent::Type type = event->type();
        if (type == QEvent::Leave) {
            zoomVisible_ = false;
            scaleBgPreview();
            return false;
        }
        if (type != QEvent::MouseButtonPress && type != QEvent::MouseMove && type != QEvent::MouseButtonRelease) {
            return false;
        }
        QMouseEvent *mouse = static_cast<QMouseEvent*>(event);
        QPointF p;
        if (!previewToImage(mouse->pos(), p)) {
            return true;
        }
        bool onImage = p.x() >= 0.0 && p.y() >= 0.0 && p.x() < bgPreviewFullSize_.width && p.y() < bgPreviewFullSize_.height;
        if (type == QEvent::MouseButtonPress && onImage) {
            int needed = FishTrackConfig::originPointsNeeded((FishRoiType)roiTypeComboBox_->currentIndex());
            if (mouse->button() == Qt::LeftButton && uiOriginPoints_.size() < needed) {
                uiOriginPoints_.append(QPointF(std::floor(p.x()), std::floor(p.y())));
            }
            else if (mouse->button() == Qt::RightButton && !uiOriginPoints_.isEmpty()) {
                int nearest = 0;
                for (int i = 1; i < uiOriginPoints_.size(); i++) {
                    if (QLineF(p, uiOriginPoints_[i]).length() < QLineF(p, uiOriginPoints_[nearest]).length()) nearest = i;
                }
                uiOriginPoints_.removeAt(nearest);
            }
            updateOriginLabel();
            updateBgPreview();
        }
        zoomVisible_ = onImage;
        zoomImagePos_ = p;
        scaleBgPreview();
        return true;
    }

    // Scale the background image again when its label changes size; mouse editing of the ROI
    bool FishTrackPlugin::eventFilter(QObject *watched, QEvent *event)
    {
        if (watched == bgPreviewLabel_) {
            if (event->type() == QEvent::Resize) {
                scaleBgPreview();
            }
            else if (handleOriginMouse(event) || handlePreviewMouse(event)) {
                return true;
            }
        }
        return BiasPlugin::eventFilter(watched, event);
    }

    // label pixels per pixel of the background image
    double FishTrackPlugin::previewScale() const
    {
        const QPixmap shown = bgPreviewLabel_->pixmap(Qt::ReturnByValue);
        if (shown.isNull() || bgPreviewFullSize_.width <= 0) {
            return 0.0;
        }
        return (double)shown.width() / bgPreviewFullSize_.width;
    }

    bool FishTrackPlugin::previewToImage(QPoint labelPos, QPointF& imagePos) const
    {
        const QPixmap shown = bgPreviewLabel_->pixmap(Qt::ReturnByValue);
        double scale = previewScale();
        if (scale <= 0.0) {
            return false;
        }
        // the pixmap is centred in the label
        QRect area = bgPreviewLabel_->contentsRect();
        double x0 = area.x() + (area.width() - shown.width()) / 2.0;
        double y0 = area.y() + (area.height() - shown.height()) / 2.0;
        imagePos = QPointF((labelPos.x() - x0) / scale, (labelPos.y() - y0) / scale);
        return true;
    }

    // The part of the ROI at imagePos: edges and corners (ROI_DRAG_LEFT | ROI_DRAG_TOP ...),
    // the inside, or the rim of a circle. tolerance in pixels of the image.
    int FishTrackPlugin::roiPartAt(const FishTrackParams& params, QPointF p, double tolerance) const
    {
        if (params.roiType == FISH_ROI_CIRCLE) {
            double d = std::hypot(p.x() - params.roiCenterX, p.y() - params.roiCenterY);
            if (std::abs(d - params.roiRadius) <= tolerance) return ROI_DRAG_RADIUS;
            if (d < params.roiRadius) return ROI_DRAG_MOVE;
            return ROI_DRAG_NONE;
        }
        if (params.roiType == FISH_ROI_RECTANGLE) {
            double x0 = params.roiLeft, y0 = params.roiTop;
            double x1 = x0 + params.roiWidth, y1 = y0 + params.roiHeight;
            bool insideX = p.x() > x0 - tolerance && p.x() < x1 + tolerance;
            bool insideY = p.y() > y0 - tolerance && p.y() < y1 + tolerance;
            if (!insideX || !insideY) return ROI_DRAG_NONE;
            int part = ROI_DRAG_NONE;
            if (std::abs(p.x() - x0) <= tolerance) part |= ROI_DRAG_LEFT;
            else if (std::abs(p.x() - x1) <= tolerance) part |= ROI_DRAG_RIGHT;
            if (std::abs(p.y() - y0) <= tolerance) part |= ROI_DRAG_TOP;
            else if (std::abs(p.y() - y1) <= tolerance) part |= ROI_DRAG_BOTTOM;
            return part == ROI_DRAG_NONE ? ROI_DRAG_MOVE : part;
        }
        return ROI_DRAG_NONE;
    }

    // Put a ROI into the dialog (not applied until Apply or Done)
    void FishTrackPlugin::setUiRoi(const FishTrackParams& params)
    {
        for (QDoubleSpinBox *box : { roiCenterXSpinBox_, roiCenterYSpinBox_, roiRadiusSpinBox_,
                roiLeftSpinBox_, roiTopSpinBox_, roiWidthSpinBox_, roiHeightSpinBox_ }) {
            box->blockSignals(true);
        }
        roiCenterXSpinBox_->setValue(params.roiCenterX);
        roiCenterYSpinBox_->setValue(params.roiCenterY);
        roiRadiusSpinBox_->setValue(params.roiRadius);
        roiLeftSpinBox_->setValue(params.roiLeft);
        roiTopSpinBox_->setValue(params.roiTop);
        roiWidthSpinBox_->setValue(params.roiWidth);
        roiHeightSpinBox_->setValue(params.roiHeight);
        for (QDoubleSpinBox *box : { roiCenterXSpinBox_, roiCenterYSpinBox_, roiRadiusSpinBox_,
                roiLeftSpinBox_, roiTopSpinBox_, roiWidthSpinBox_, roiHeightSpinBox_ }) {
            box->blockSignals(false);
        }
        if (roiTypeComboBox_->currentIndex() != (int)params.roiType) {
            roiTypeComboBox_->setCurrentIndex((int)params.roiType); // updates the preview
        }
        else {
            updateBgPreview();
        }
    }

    bool FishTrackPlugin::handlePreviewMouse(QEvent *event)
    {
        QEvent::Type type = event->type();
        if (type != QEvent::MouseButtonPress && type != QEvent::MouseMove && type != QEvent::MouseButtonRelease) {
            return false;
        }
        QMouseEvent *mouse = static_cast<QMouseEvent*>(event);
        QPointF p;
        if (modeComboBox_->currentIndex() != 0 || !previewToImage(mouse->pos(), p)) {
            return false;
        }
        if (roiTypeComboBox_->currentIndex() == FISH_ROI_CORNERS) {
            return false; // its corners are clicked ("Set corners"), not dragged
        }
        FishTrackConfig config;
        getUiValues(config);
        FishTrackParams params = config.track;
        const double tolerance = 8.0 / previewScale(); // 8 pixels on the screen
        const double w = bgPreviewFullSize_.width, h = bgPreviewFullSize_.height;
        p.setX(std::max(0.0, std::min(w, p.x())));
        p.setY(std::max(0.0, std::min(h, p.y())));

        if (type == QEvent::MouseButtonPress) {
            if (mouse->button() != Qt::LeftButton) {
                return false;
            }
            roiDragPart_ = roiPartAt(params, p, tolerance);
            if (roiDragPart_ == ROI_DRAG_NONE) {
                // outside of the ROI: draw a new rectangle (a circle stays a circle)
                roiDragPart_ = ROI_DRAG_NEW;
            }
            roiDragStart_ = p;
            roiDragStartParams_ = params;
            return true;
        }

        if (type == QEvent::MouseMove && roiDragPart_ == ROI_DRAG_NONE) {
            // cursor shape for what a drag would change
            int part = roiPartAt(params, p, tolerance);
            Qt::CursorShape shape = Qt::CrossCursor;
            if (part == ROI_DRAG_MOVE) shape = Qt::SizeAllCursor;
            else if (part == ROI_DRAG_RADIUS) shape = Qt::SizeFDiagCursor;
            else if (part == (ROI_DRAG_LEFT | ROI_DRAG_TOP) || part == (ROI_DRAG_RIGHT | ROI_DRAG_BOTTOM)) shape = Qt::SizeFDiagCursor;
            else if (part == (ROI_DRAG_RIGHT | ROI_DRAG_TOP) || part == (ROI_DRAG_LEFT | ROI_DRAG_BOTTOM)) shape = Qt::SizeBDiagCursor;
            else if (part & (ROI_DRAG_LEFT | ROI_DRAG_RIGHT)) shape = Qt::SizeHorCursor;
            else if (part & (ROI_DRAG_TOP | ROI_DRAG_BOTTOM)) shape = Qt::SizeVerCursor;
            bgPreviewLabel_->setCursor(shape);
            return false;
        }

        if (roiDragPart_ == ROI_DRAG_NONE) {
            return false;
        }
        const FishTrackParams& start = roiDragStartParams_;
        double dx = p.x() - roiDragStart_.x(), dy = p.y() - roiDragStart_.y();
        if (roiDragPart_ == ROI_DRAG_NEW) {
            if (start.roiType == FISH_ROI_CIRCLE) {
                params.roiCenterX = roiDragStart_.x();
                params.roiCenterY = roiDragStart_.y();
                params.roiRadius = std::hypot(dx, dy);
            }
            else {
                params.roiType = FISH_ROI_RECTANGLE;
                params.roiLeft = std::min(p.x(), roiDragStart_.x());
                params.roiTop = std::min(p.y(), roiDragStart_.y());
                params.roiWidth = std::abs(dx);
                params.roiHeight = std::abs(dy);
            }
        }
        else if (roiDragPart_ == ROI_DRAG_MOVE) {
            if (start.roiType == FISH_ROI_CIRCLE) {
                params.roiCenterX = start.roiCenterX + dx;
                params.roiCenterY = start.roiCenterY + dy;
            }
            else {
                params.roiLeft = std::max(0.0, std::min(w - start.roiWidth, start.roiLeft + dx));
                params.roiTop = std::max(0.0, std::min(h - start.roiHeight, start.roiTop + dy));
            }
        }
        else if (roiDragPart_ == ROI_DRAG_RADIUS) {
            params.roiRadius = std::hypot(p.x() - start.roiCenterX, p.y() - start.roiCenterY);
        }
        else {
            double x0 = start.roiLeft, y0 = start.roiTop;
            double x1 = x0 + start.roiWidth, y1 = y0 + start.roiHeight;
            if (roiDragPart_ & ROI_DRAG_LEFT) x0 = p.x();
            if (roiDragPart_ & ROI_DRAG_RIGHT) x1 = p.x();
            if (roiDragPart_ & ROI_DRAG_TOP) y0 = p.y();
            if (roiDragPart_ & ROI_DRAG_BOTTOM) y1 = p.y();
            params.roiLeft = std::min(x0, x1);
            params.roiTop = std::min(y0, y1);
            params.roiWidth = std::abs(x1 - x0);
            params.roiHeight = std::abs(y1 - y0);
        }
        // whole pixels
        params.roiCenterX = std::round(params.roiCenterX);
        params.roiCenterY = std::round(params.roiCenterY);
        params.roiRadius = std::round(params.roiRadius);
        params.roiLeft = std::round(params.roiLeft);
        params.roiTop = std::round(params.roiTop);
        params.roiWidth = std::round(params.roiWidth);
        params.roiHeight = std::round(params.roiHeight);
        if (type == QEvent::MouseButtonRelease) {
            roiDragPart_ = ROI_DRAG_NONE;
            // a click without a drag does not make an empty ROI
            bool empty = (params.roiType == FISH_ROI_CIRCLE && params.roiRadius < 1.0)
                || (params.roiType == FISH_ROI_RECTANGLE && (params.roiWidth < 1.0 || params.roiHeight < 1.0));
            if (empty) {
                setUiRoi(start);
                return true;
            }
        }
        setUiRoi(params);
        return true;
    }

    // Values of the dialog; values without a widget are left as they are in config
    void FishTrackPlugin::getUiValues(FishTrackConfig& config)
    {
        // Another kind of fish than the one in use presets its settings first, also
        // those without a widget; the values of the dialog are set after it
        FishType fishType = (FishType)fishTypeComboBox_->currentData().toInt();
        if (fishType != config.track.fishType) {
            applyFishType(fishType, config.track);
        }
        config.track.numFish = numFishSpinBox_->value();
        config.track.positionPoint = (FishPositionPoint)positionPointComboBox_->currentData().toInt();
        config.track.maxSpeed = maxSpeedSpinBox_->value();
        config.track.reachSlack = reachSlackSpinBox_->value();
        config.track.fillHoles = fillHolesSpinBox_->value();
        config.track.minLitFraction = minLitFractionSpinBox_->value();
        config.fishModelFilePath = fishModelFilePathLineEdit_->text().trimmed();
        config.computeBgMode = modeComboBox_->currentIndex() == 1;
        config.bgImageFilePath = bgImageFilePathLineEdit_->text().trimmed();
        config.nFramesSkipBgEst = nFramesSkipSpinBox_->value();
        config.track.algorithm = (FishTrackAlgorithm)algorithmComboBox_->currentData().toInt();
        config.track.downsampleFactor = downsampleSpinBox_->value();
        config.track.refineFullRes = refineCheckBox_->isChecked();
        config.track.fishVsBgMode = (FishVsBgMode)fishVsBgComboBox_->currentData().toInt();
        config.track.relativeThreshold = relativeThresholdSpinBox_->value();
        config.track.backgroundThreshold = thresholdSpinBox_->value();
        config.track.maxCandidates = maxCandidatesSpinBox_->value();
        config.track.speedScale = speedScaleSpinBox_->value();
        config.track.maskAdaptFrames = maskAdaptFramesSpinBox_->value();
        config.track.maskUpdateLikelihood = maskUpdateLikelihoodSpinBox_->value();
        config.track.minArea = minAreaSpinBox_->value();
        config.track.mergeCells = mergeCellsSpinBox_->value();
        config.track.bootstrapMinArea = bootstrapMinAreaSpinBox_->value();
        config.track.maxArea = maxAreaSpinBox_->value();
        config.track.shiftTolerance = shiftToleranceSpinBox_->value();
        config.track.pathTracking = pathTrackingCheckBox_->isChecked();
        config.track.roiType = (FishRoiType)roiTypeComboBox_->currentIndex();
        config.track.roiLeft = roiLeftSpinBox_->value();
        config.track.roiTop = roiTopSpinBox_->value();
        config.track.roiWidth = roiWidthSpinBox_->value();
        config.track.roiHeight = roiHeightSpinBox_->value();
        config.track.roiInset = roiInsetSpinBox_->value();
        config.track.bgFadeTime = bgFadeTimeSpinBox_->value();
        config.track.roiCenterX = roiCenterXSpinBox_->value();
        config.track.roiCenterY = roiCenterYSpinBox_->value();
        config.track.roiRadius = roiRadiusSpinBox_->value();
        config.track.headFromShape = headFromShapeCheckBox_->isChecked();
        config.showForeground = showForegroundCheckBox_->isChecked();
        config.cropCamera = cropCameraCheckBox_->isChecked();
        config.trackFilePath = trackFilePathLineEdit_->text().trimmed();
        config.originPoints = uiOriginPoints_;
        setRoiCorners(config);
    }

    void FishTrackPlugin::setUiEnabled()
    {
        bool trackMode = modeComboBox_->currentIndex() == 0;
        bool fullRes = algorithmComboBox_->currentData().toInt() == FISH_ALG_FULL_RES;
        bool circle = roiTypeComboBox_->currentIndex() == FISH_ROI_CIRCLE;
        bool rectangle = roiTypeComboBox_->currentIndex() == FISH_ROI_RECTANGLE;
        bool corners = roiTypeComboBox_->currentIndex() == FISH_ROI_CORNERS;
        nFramesSkipSpinBox_->setEnabled(!trackMode);
        loadBgButton_->setEnabled(trackMode);
        algorithmComboBox_->setEnabled(trackMode);
        downsampleSpinBox_->setEnabled(trackMode && !fullRes);
        refineCheckBox_->setEnabled(trackMode && !fullRes);
        fishVsBgComboBox_->setEnabled(trackMode);
        relativeThresholdSpinBox_->setEnabled(trackMode);
        thresholdSpinBox_->setEnabled(trackMode);
        maxCandidatesSpinBox_->setEnabled(trackMode);
        speedScaleSpinBox_->setEnabled(trackMode);
        maskAdaptFramesSpinBox_->setEnabled(trackMode);
        maskUpdateLikelihoodSpinBox_->setEnabled(trackMode);
        minAreaSpinBox_->setEnabled(trackMode);
        mergeCellsSpinBox_->setEnabled(trackMode);
        bootstrapMinAreaSpinBox_->setEnabled(trackMode);
        maxAreaSpinBox_->setEnabled(trackMode);
        shiftToleranceSpinBox_->setEnabled(trackMode);
        pathTrackingCheckBox_->setEnabled(trackMode);
        roiTypeComboBox_->setEnabled(trackMode);
        autoFitRoiButton_->setEnabled(trackMode && !corners && !bgPreviewPixmap_.isNull());
        roiInsetSpinBox_->setEnabled(trackMode && (circle || rectangle || corners));
        originPointsButton_->setText(corners ? "Set corners" : "Set origin points");
        cropCameraCheckBox_->setEnabled(trackMode);
        bool originPossible = trackMode && (circle || rectangle || corners) && !bgPreviewPixmap_.isNull();
        if (!originPossible && originPointsButton_->isChecked()) {
            originPointsButton_->setChecked(false);
        }
        originPointsButton_->setEnabled(originPossible);
        roiCenterXSpinBox_->setEnabled(trackMode && circle);
        roiCenterYSpinBox_->setEnabled(trackMode && circle);
        roiRadiusSpinBox_->setEnabled(trackMode && circle);
        roiLeftSpinBox_->setEnabled(trackMode && rectangle);
        roiTopSpinBox_->setEnabled(trackMode && rectangle);
        roiWidthSpinBox_->setEnabled(trackMode && rectangle);
        roiHeightSpinBox_->setEnabled(trackMode && rectangle);
        bgFadeTimeSpinBox_->setEnabled(trackMode);
        headFromShapeCheckBox_->setEnabled(trackMode);
        showForegroundCheckBox_->setEnabled(trackMode);
        trackFilePathLineEdit_->setEnabled(trackMode);
        trackFilePathButton_->setEnabled(trackMode);
        fishTypeComboBox_->setEnabled(trackMode);
        numFishSpinBox_->setEnabled(trackMode);
        positionPointComboBox_->setEnabled(trackMode);
        maxSpeedSpinBox_->setEnabled(trackMode);
        reachSlackSpinBox_->setEnabled(trackMode);
        fillHolesSpinBox_->setEnabled(trackMode);
        fishModelFilePathLineEdit_->setEnabled(trackMode);
        fishModelFilePathButton_->setEnabled(trackMode);
        // minLitFractionSpinBox_ stays enabled: unlit frames are left out of the background too
    }

    // Private slots
    // ------------------------------------------------------------------------

    void FishTrackPlugin::applyPushButtonClicked()
    {
        acquireLock();
        FishTrackConfig config = config_;
        releaseLock();
        getUiValues(config);
        RtnStatus rtnStatus = applyConfig(config);
        if (!rtnStatus.success) {
            QMessageBox::critical(this, QString("Fish Track Settings"), rtnStatus.message);
        }
    }

    void FishTrackPlugin::donePushButtonClicked()
    {
        applyPushButtonClicked();
        close();
    }

    void FishTrackPlugin::cancelPushButtonClicked()
    {
        close();
    }

    void FishTrackPlugin::loadBgPushButtonClicked()
    {
        acquireLock();
        FishTrackConfig config = config_;
        releaseLock();
        getUiValues(config);
        RtnStatus rtnStatus = applyConfig(config, true);
        if (!rtnStatus.success) {
            QMessageBox::critical(this, QString("Error loading background image"), rtnStatus.message);
        }
    }

    void FishTrackPlugin::bgImageFilePathButtonClicked()
    {
        QString dir = QFileInfo(bgImageFilePathLineEdit_->text()).absolutePath();
        // the file is written in "compute background" mode, so it need not exist
        QString path = QFileDialog::getSaveFileName(this, "Select Background Image File", dir,
                "Image Files (*.png *.jpg *.bmp)", NULL, QFileDialog::DontConfirmOverwrite);
        if (!path.isEmpty()) {
            bgImageFilePathLineEdit_->setText(path);
        }
    }

    void FishTrackPlugin::trackFilePathButtonClicked()
    {
        QString dir = QFileInfo(trackFilePathLineEdit_->text()).absolutePath();
        QString path = QFileDialog::getSaveFileName(this, "Select Track File", dir, "JSON Files (*.json)");
        if (!path.isEmpty()) {
            trackFilePathLineEdit_->setText(path);
        }
    }

    void FishTrackPlugin::fishModelFilePathButtonClicked()
    {
        QString dir = QFileInfo(fishModelFilePathLineEdit_->text()).absolutePath();
        // the file is written at the end of a capture, so it need not exist
        QString path = QFileDialog::getSaveFileName(this, "Select Fish Model File", dir,
                "JSON Files (*.json)", NULL, QFileDialog::DontConfirmOverwrite);
        if (!path.isEmpty()) {
            fishModelFilePathLineEdit_->setText(path);
        }
    }

    // A kind of fish was chosen in the dialog. The two settings it presets which have
    // a widget show what Apply will set: the preset of another kind than the one in
    // use, the values in use for that kind itself (and for "custom", which presets
    // nothing).
    void FishTrackPlugin::fishTypeSelectionChanged()
    {
        acquireLock();
        FishTrackParams shown = config_.track;
        releaseLock();
        FishType fishType = (FishType)fishTypeComboBox_->currentData().toInt();
        if (fishType != shown.fishType) {
            applyFishType(fishType, shown);
        }
        speedScaleSpinBox_->setValue(shown.speedScale);
        positionPointComboBox_->setCurrentIndex(positionPointComboBox_->findData(shown.positionPoint));
    }

    void FishTrackPlugin::uiSelectionChanged()
    {
        setUiEnabled();
        updateOriginLabel();
        updateBgPreview();
    }

    void FishTrackPlugin::roiValuesChanged()
    {
        updateBgPreview();
    }

    // Guess the ROI from the background image; a circle ROI becomes the largest
    // circle in the rectangle found, any other becomes that rectangle
    void FishTrackPlugin::autoFitRoiButtonClicked()
    {
        acquireLock();
        cv::Mat bgImage = bgImage_;
        releaseLock();
        if (bgImage.empty()) {
            QMessageBox::information(this, QString("Auto-fit ROI"), QString("Load a background image first."));
            return;
        }
        QApplication::setOverrideCursor(Qt::WaitCursor);
        cv::Rect fit = autoFitRoi(bgImage);
        QApplication::restoreOverrideCursor();
        if (fit.empty()) {
            QMessageBox::information(this, QString("Auto-fit ROI"),
                    QString("No lit area found in the background image. Draw the ROI on the image instead."));
            return;
        }
        FishTrackConfig config;
        getUiValues(config);
        FishTrackParams params = config.track;
        if (params.roiType == FISH_ROI_CIRCLE) {
            params.roiCenterX = fit.x + fit.width / 2.0;
            params.roiCenterY = fit.y + fit.height / 2.0;
            params.roiRadius = std::min(fit.width, fit.height) / 2.0;
        }
        else {
            params.roiType = FISH_ROI_RECTANGLE;
            params.roiLeft = fit.x;
            params.roiTop = fit.y;
            params.roiWidth = fit.width;
            params.roiHeight = fit.height;
        }
        setUiRoi(params);
        printf("FishTrack: auto-fit ROI %d, %d, %d x %d (applied with Apply or Done)\n", fit.x, fit.y, fit.width, fit.height);
        fflush(stdout);
    }

    void FishTrackPlugin::updateStatsLabel()
    {
        if (!isVisible()) {
            return;
        }
        if (!tryLock(PREVIEW_LOCK_TRY_MS)) {
            return;
        }
        FishTrackStats stats = stats_;
        bool ready = tracker_.isReady();
        bool openCLFallback = tracker_.usedOpenCLFallback();
        cv::Size size = tracker_.getImageSize();
        releaseLock();
        QString text;
        if (!ready) {
            text = QString("no background image");
        }
        else if (stats.framesProcessed == 0) {
            text = QString("background image %1 x %2").arg(size.width).arg(size.height);
        }
        else {
            text = QString("%1 ms per frame (max %2), %3 of %4 frames skipped")
                .arg(stats.sumMs / stats.framesProcessed, 0, 'f', 2).arg(stats.maxMs, 0, 'f', 2)
                .arg(stats.framesSkipped).arg(stats.framesReceived);
            if (openCLFallback) {
                text += QString(", no OpenCL device: subsample used");
            }
        }
        statsLabel_->setText(text);
    }
}
