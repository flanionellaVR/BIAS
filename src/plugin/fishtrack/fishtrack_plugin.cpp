#include "fishtrack_plugin.hpp"
#include "camera_window.hpp"
#include <opencv2/imgproc/imgproc.hpp>
#include <opencv2/imgcodecs.hpp>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>
#include <opencv2/videoio.hpp>
#include <algorithm>
#include <chrono>
#include <condition_variable>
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

    static const int PREVIEW_LOCK_TRY_MS = 1;
    static const int STATS_TIMER_MS = 500;

    // Outline of the ROI in an image which is the full image times scale
    static void drawRoi(cv::Mat& image, const FishTrackParams& params, double scale, const cv::Scalar& color, int thickness)
    {
        if (params.roiType == FISH_ROI_CIRCLE) {
            cv::circle(image, cv::Point(cvRound(params.roiCenterX * scale), cvRound(params.roiCenterY * scale)),
                    std::max(0, cvRound(params.roiRadius * scale)), color, thickness, cv::LINE_AA);
        }
        else if (params.roiType == FISH_ROI_RECTANGLE) {
            cv::rectangle(image, cv::Point(cvRound(params.roiLeft * scale), cvRound(params.roiTop * scale)),
                    cv::Point(cvRound((params.roiLeft + params.roiWidth) * scale), cvRound((params.roiTop + params.roiHeight) * scale)),
                    color, thickness, cv::LINE_AA);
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
        json += QString("\"x\": %1,").arg(ell.x, 0, 'f', 3);
        json += QString("\"y\": %1,").arg(ell.y, 0, 'f', 3);
        json += QString("\"a\": %1,").arg(ell.a, 0, 'f', 3);
        json += QString("\"b\": %1,").arg(ell.b, 0, 'f', 3);
        json += QString("\"theta\": %1,").arg(ell.theta, 0, 'f', 5);
        json += QString("\"area\": %1,").arg(ell.area, 0, 'f', 0);
        json += QString("\"likelihood_fish\": %1,").arg(ell.likelihoodFish, 0, 'f', 4);
        json += QString("\"likelihood_mask\": %1,").arg(ell.likelihoodMask, 0, 'f', 4);
        json += QString("\"likelihood\": %1,").arg(ell.likelihood, 0, 'f', 4);
        json += QString("\"mask_frames\": %1,").arg(ell.maskFrames);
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
        result_ = FishTrackResult();
        haveFrame_ = false;
        warnedNotReady_ = false;
        bgFrames_.clear();
        bgSkip_ = std::max(1, config_.nFramesSkipBgEst);
        lastBgFrame_ = 0;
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
        stats_.framesSkipped += frameList.size() - 1;
        StampedImage latestFrame = frameList.back();
        frameList.clear();
        currentImage_ = latestFrame.image;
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
        cv::resize(currentImage_, gray, previewSize, 0, 0, cv::INTER_NEAREST);
        cv::cvtColor(gray, preview, cv::COLOR_GRAY2BGR);
        const double scale = 1.0 / step;

        QString text;
        if (config_.computeBgMode) {
            text = QString("Background: %1 frames collected").arg(bgFrames_.size());
        }
        else {
            if (config_.showForeground && !tracker_.getMask().empty()) {
                cv::Mat mask;
                cv::resize(tracker_.getMask(), mask, previewSize, 0, 0, cv::INTER_NEAREST);
                preview.setTo(cv::Scalar(255, 128, 0), mask);
            }
            const FishTrackParams& params = config_.track;
            drawRoi(preview, params, scale, cv::Scalar(0, 255, 255), 1);
            const FishEllipse& ell = result_.ellipse;
            if (ell.found) {
                cv::Point centre(cvRound(ell.x * scale), cvRound(ell.y * scale));
                cv::Size axes(std::max(1, cvRound(ell.a * scale)), std::max(1, cvRound(ell.b * scale)));
                cv::ellipse(preview, centre, axes, ell.theta * 180.0 / CV_PI, 0, 360, cv::Scalar(0, 0, 255), 2, cv::LINE_AA);
                cv::Point head(cvRound((ell.x + ell.a * std::cos(ell.theta)) * scale),
                        cvRound((ell.y + ell.a * std::sin(ell.theta)) * scale));
                cv::drawMarker(preview, head, cv::Scalar(0, 255, 0), cv::MARKER_CROSS, 12, 2);
            }
            double meanMs = stats_.framesProcessed > 0 ? stats_.sumMs / stats_.framesProcessed : 0.0;
            if (!tracker_.isReady()) {
                text = QString("No background image");
            }
            else {
                text = QString("%1 ms/frame, %2 skipped").arg(meanMs, 0, 'f', 2).arg(stats_.framesSkipped);
                if (ell.found) {
                    text += QString(", fish %1, mask %2").arg(ell.likelihoodFish, 0, 'f', 2).arg(ell.likelihoodMask, 0, 'f', 2);
                }
                else {
                    text += QString(", no fish");
                }
                drawFishMaskInset(preview);
            }
        }
        cv::putText(preview, text.toStdString(), cv::Point(8, 24), cv::FONT_HERSHEY_SIMPLEX, 0.6,
                cv::Scalar(0, 0, 255), 2, cv::LINE_AA);

        lastFramePreviewed_ = (long long)frameCount_;
        releaseLock();
        lastImagePreviewed_ = preview;
        return preview;
    }

    // The fish mask (head to the right) in the lower left corner of the preview.
    // lock is held by the caller.
    void FishTrackPlugin::drawFishMaskInset(cv::Mat& preview)
    {
        const cv::Mat& fishMask = tracker_.getFishMask();
        if (fishMask.empty()) {
            return;
        }
        const int zoom = 2;
        const int margin = 8;
        cv::Size insetSize(fishMask.cols * zoom, fishMask.rows * zoom);
        if (preview.cols < insetSize.width + 2 * margin || preview.rows < insetSize.height + 2 * margin + 20) {
            return;
        }
        cv::Mat gray, inset;
        fishMask.convertTo(gray, CV_8U, 255.0);
        cv::resize(gray, gray, insetSize, 0, 0, cv::INTER_NEAREST);
        cv::cvtColor(gray, inset, cv::COLOR_GRAY2BGR);
        cv::Rect place(margin, preview.rows - margin - insetSize.height, insetSize.width, insetSize.height);
        inset.copyTo(preview(place));
        cv::rectangle(preview, place, cv::Scalar(0, 255, 255), 1);
        QString label = QString("fish mask, %1 frames").arg(tracker_.getFishMaskFrames());
        cv::putText(preview, label.toStdString(), cv::Point(place.x, place.y - 6), cv::FONT_HERSHEY_SIMPLEX, 0.5,
                cv::Scalar(0, 255, 255), 1, cv::LINE_AA);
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

        acquireLock();
        config_ = config;
        if (!newBgImage.empty()) {
            bgImage_ = newBgImage;
            loadedBgPath_ = path;
        }
        if (!bgImage_.empty()) {
            setDefaultRoi();
            tracker_.setBackground(bgImage_, config_.track);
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
        if (canTrack) {
            auto start = std::chrono::steady_clock::now();
            result.ellipse = tracker_.track(frame.image, frame.timeStamp);
            result.procMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        }
        if (canTrack && bgVideoWriter_ && frame.timeStamp >= nextBgVideoTime_) {
            bgVideoWriter_->push(tracker_.getBackground().clone());
            nextBgVideoTime_ = frame.timeStamp + config_.bgVideoInterval;
        }
        result.trackedTime = QDateTime::currentMSecsSinceEpoch();
        result_ = result;

        stats_.framesProcessed++;
        stats_.sumMs += result.procMs;
        // the first frame includes one-off work (OpenCL start, memory), it is not typical
        if (stats_.framesProcessed > 1) {
            stats_.maxMs = std::max(stats_.maxMs, result.procMs);
        }
        if (result.ellipse.found) {
            stats_.framesFound++;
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
        tracker_.setBackground(bgImage_, config_.track);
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

        trackFilePathLineEdit_ = new QLineEdit(this);
        trackFilePathLineEdit_->setToolTip("File for the track. Empty: next to the video file, if logging is on");
        trackFilePathButton_ = new QPushButton("...", this);
        trackFilePathButton_->setMaximumWidth(32);
        QHBoxLayout *trackLayout = new QHBoxLayout();
        trackLayout->addWidget(trackFilePathLineEdit_);
        trackLayout->addWidget(trackFilePathButton_);

        statsLabel_ = new QLabel(this);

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
        formLayout->addRow("Wave tolerance (pixels)", shiftToleranceSpinBox_);
        formLayout->addRow("ROI", roiTypeComboBox_);
        formLayout->addRow("Circle", roiLayout);
        formLayout->addRow("Rectangle", roiRectLayout);
        formLayout->addRow("Background fade time (s)", bgFadeTimeSpinBox_);
        formLayout->addRow("Candidates per frame", maxCandidatesSpinBox_);
        formLayout->addRow("Speed scale (pixels per second)", speedScaleSpinBox_);
        formLayout->addRow("Mask averaged over (frames)", maskAdaptFramesSpinBox_);
        formLayout->addRow("Mask update likelihood", maskUpdateLikelihoodSpinBox_);
        formLayout->addRow("", pathTrackingCheckBox_);
        formLayout->addRow("", headFromShapeCheckBox_);
        formLayout->addRow("", showForegroundCheckBox_);
        formLayout->addRow("Track file", trackLayout);
        formLayout->addRow("Tracking", statsLabel_);

        QPushButton *applyButton = new QPushButton("Apply", this);
        QPushButton *doneButton = new QPushButton("Done", this);
        QPushButton *cancelButton = new QPushButton("Cancel", this);
        doneButton->setDefault(true);
        QHBoxLayout *buttonLayout = new QHBoxLayout();
        buttonLayout->addWidget(applyButton);
        buttonLayout->addWidget(doneButton);
        buttonLayout->addWidget(cancelButton);

        QVBoxLayout *controlsLayout = new QVBoxLayout();
        controlsLayout->addLayout(formLayout);
        controlsLayout->addStretch(1);
        controlsLayout->addLayout(buttonLayout);

        // background image with the ROI, scaled to the label with its aspect ratio kept
        bgPreviewLabel_ = new QLabel(this);
        bgPreviewLabel_->setMinimumSize(400, 400);
        bgPreviewLabel_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        bgPreviewLabel_->setAlignment(Qt::AlignCenter);
        bgPreviewLabel_->setFrameShape(QFrame::StyledPanel);
        bgPreviewLabel_->setText("No background image");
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
        connect(modeComboBox_, SIGNAL(currentIndexChanged(int)), this, SLOT(uiSelectionChanged()));
        connect(algorithmComboBox_, SIGNAL(currentIndexChanged(int)), this, SLOT(uiSelectionChanged()));
        connect(roiTypeComboBox_, SIGNAL(currentIndexChanged(int)), this, SLOT(uiSelectionChanged()));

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
        maxAreaSpinBox_->setValue((int)config.track.maxArea);
        shiftToleranceSpinBox_->setValue(config.track.shiftTolerance);
        pathTrackingCheckBox_->setChecked(config.track.pathTracking);
        roiTypeComboBox_->setCurrentIndex((int)config.track.roiType);
        roiLeftSpinBox_->setValue(config.track.roiLeft);
        roiTopSpinBox_->setValue(config.track.roiTop);
        roiWidthSpinBox_->setValue(config.track.roiWidth);
        roiHeightSpinBox_->setValue(config.track.roiHeight);
        bgFadeTimeSpinBox_->setValue(config.track.bgFadeTime);
        roiCenterXSpinBox_->setValue(config.track.roiCenterX);
        roiCenterYSpinBox_->setValue(config.track.roiCenterY);
        roiRadiusSpinBox_->setValue(config.track.roiRadius);
        headFromShapeCheckBox_->setChecked(config.track.headFromShape);
        showForegroundCheckBox_->setChecked(config.showForeground);
        trackFilePathLineEdit_->setText(config.trackFilePath);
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
        FishTrackParams params = config_.track;
        releaseLock();
        if (bgImage.empty()) {
            bgPreviewPixmap_ = QPixmap();
            bgPreviewLabel_->setPixmap(QPixmap());
            bgPreviewLabel_->setText("No background image");
            return;
        }
        int step = std::max(1, (std::max(bgImage.cols, bgImage.rows) + BG_PREVIEW_MAX_SIZE - 1) / BG_PREVIEW_MAX_SIZE);
        cv::Mat gray, rgb;
        cv::resize(bgImage, gray, cv::Size(std::max(1, bgImage.cols / step), std::max(1, bgImage.rows / step)),
                0, 0, cv::INTER_AREA);
        cv::cvtColor(gray, rgb, cv::COLOR_GRAY2RGB);
        drawRoi(rgb, params, 1.0 / step, cv::Scalar(255, 255, 0), 2);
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
        bgPreviewLabel_->setPixmap(bgPreviewPixmap_.scaled(size, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    }

    // Scale the background image again when its label changes size
    bool FishTrackPlugin::eventFilter(QObject *watched, QEvent *event)
    {
        if (watched == bgPreviewLabel_ && event->type() == QEvent::Resize) {
            scaleBgPreview();
        }
        return BiasPlugin::eventFilter(watched, event);
    }

    // Values of the dialog; values without a widget are left as they are in config
    void FishTrackPlugin::getUiValues(FishTrackConfig& config)
    {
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
        config.track.maxArea = maxAreaSpinBox_->value();
        config.track.shiftTolerance = shiftToleranceSpinBox_->value();
        config.track.pathTracking = pathTrackingCheckBox_->isChecked();
        config.track.roiType = (FishRoiType)roiTypeComboBox_->currentIndex();
        config.track.roiLeft = roiLeftSpinBox_->value();
        config.track.roiTop = roiTopSpinBox_->value();
        config.track.roiWidth = roiWidthSpinBox_->value();
        config.track.roiHeight = roiHeightSpinBox_->value();
        config.track.bgFadeTime = bgFadeTimeSpinBox_->value();
        config.track.roiCenterX = roiCenterXSpinBox_->value();
        config.track.roiCenterY = roiCenterYSpinBox_->value();
        config.track.roiRadius = roiRadiusSpinBox_->value();
        config.track.headFromShape = headFromShapeCheckBox_->isChecked();
        config.showForeground = showForegroundCheckBox_->isChecked();
        config.trackFilePath = trackFilePathLineEdit_->text().trimmed();
    }

    void FishTrackPlugin::setUiEnabled()
    {
        bool trackMode = modeComboBox_->currentIndex() == 0;
        bool fullRes = algorithmComboBox_->currentData().toInt() == FISH_ALG_FULL_RES;
        bool circle = roiTypeComboBox_->currentIndex() == FISH_ROI_CIRCLE;
        bool rectangle = roiTypeComboBox_->currentIndex() == FISH_ROI_RECTANGLE;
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
        maxAreaSpinBox_->setEnabled(trackMode);
        shiftToleranceSpinBox_->setEnabled(trackMode);
        pathTrackingCheckBox_->setEnabled(trackMode);
        roiTypeComboBox_->setEnabled(trackMode);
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

    void FishTrackPlugin::uiSelectionChanged()
    {
        setUiEnabled();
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
