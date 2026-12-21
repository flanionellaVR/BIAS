#ifndef FISHTRACK_PLUGIN_HPP
#define FISHTRACK_PLUGIN_HPP

#include "bias_plugin.hpp"
#include "fish_simulator.hpp"
#include "fish_tracker.hpp"
#include "fishtrack_config.hpp"
#include "lockable.hpp"
#include "rtn_status.hpp"
#include "stamped_image.hpp"
#include <opencv2/core/core.hpp>
#include <QPixmap>
#include <QImage>
#include <QPointer>
#include <QStringList>
#include <atomic>
#include <chrono>
#include <deque>
#include <memory>
#include <string>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QTimer;

namespace bias
{
    class BgVideoWriter;
    class FishPanel;

    // One tracked frame for the plots of the speed and the direction (speed -1: not
    // known; theta only where found)
    struct FishMotionSample { double time; float speed; float theta; bool found; };

    // What the panel next to the preview shows, taken under the plugin lock and handed
    // to the panel in the GUI thread
    struct FishPanelData
    {
        bool plots = false;            // the mask, the live fish and the plots; else only the text
        QStringList lines;             // headings, and rows with tabs between the columns
        QImage mask, fish;             // empty: none
        QString maskLabel, fishLabel;
        std::vector<FishMotionSample> motion;
        double plotSeconds = 300.0;    // time span of the plots
    };

    // Result of tracking one frame
    struct FishTrackResult
    {
        unsigned long frame = 0;
        double captureTime = 0.0; // time stamp of the frame (s since the start of the capture)
        qint64 trackedTime = 0;   // when tracking of the frame finished (ms since epoch)
        double procMs = 0.0;      // time tracking of the frame took
        FishEllipse ellipse;
        // origin of the coordinates in the track file (FishTrackConfig::originPoints), in
        // pixels of the whole camera image; without one the file has camera pixels
        bool haveOrigin = false;
        double originX = 0.0, originY = 0.0;
        // a simulated fish was in the frame: where it was (pixels of the whole camera image,
        // theta as FishEllipse::theta), for comparison with what was tracked
        bool simulated = false;
        double simX = 0.0, simY = 0.0, simTheta = 0.0;
    };

    QString fishTrackResultToJson(const FishTrackResult& result);

    // Counters since the start of the capture
    struct FishTrackStats
    {
        unsigned long framesReceived = 0;  // frames handed to the plugin
        unsigned long framesProcessed = 0; // frames tracked
        unsigned long framesSkipped = 0;   // frames dropped because a newer one was waiting
        unsigned long framesFound = 0;     // frames in which a fish was found
        double sumMs = 0.0;
        double maxMs = 0.0;
    };

    // Tracks one fish by background subtraction. Made for large camera images: the
    // fish is located on a reduced image and then fitted at full resolution in a box
    // around it (see fish_tracker.hpp), so tracking keeps up with the frame rate.
    class FishTrackPlugin : public BiasPlugin
    {
        Q_OBJECT

        public:

            static const QString PLUGIN_NAME;
            static const QString PLUGIN_DISPLAY_NAME;
            static const QString LOG_FILE_EXTENSION;
            static const QString LOG_FILE_POSTFIX;
            static const int MAX_BG_FRAMES;

            FishTrackPlugin(QWidget *parent=0);
            virtual ~FishTrackPlugin();

            virtual void reset();
            virtual void stop();
            virtual void processFrames(QList<StampedImage> frameList);
            virtual cv::Mat getCurrentImage();
            virtual QString getName();
            virtual QString getDisplayName();
            virtual QVariantMap getConfigAsMap();
            virtual RtnStatus setConfigFromMap(QVariantMap configMap);
            virtual RtnStatus setConfigFromJson(QByteArray jsonArray);
            virtual RtnStatus runCmdFromMap(QVariantMap cmdMap, bool showErrorDlg=true, QString& value=QString(""));
            virtual QString getLogFileExtension();
            virtual QString getLogFilePostfix();
            virtual QString getLogFileFullPath(bool includeAutoNaming);
            virtual QRect getCameraCropRequest();
            virtual void setCameraCrop(QRect crop);
            virtual void setCameraImageArea(QRect area, QSize sensorSize);
            virtual void showStillImage(const cv::Mat& image);
            virtual bool getPreviewZoom(QPointF imagePos, int size, cv::Mat& pixels, QPoint& cameraPos, QSize& videoSize);
            virtual QWidget* getPreviewPanel();
            virtual void setPreviewMouse(QPointF imagePos, bool inside, bool leftDown);
            virtual bool wantsIdlePreview() { return simActive_; }

            // The simulated fish: Real fish, Mouse follow or Simulate (see fish_simulator.hpp). The
            // mode is not part of the configuration and is "Real fish" at every start.
            void setSimMode(FishSimMode mode);
            FishSimMode getSimMode();

            RtnStatus applyConfig(FishTrackConfig config, bool reloadBackground=false);
            FishTrackStats getStats();

        protected:

            virtual void showEvent(QShowEvent *event);
            virtual bool eventFilter(QObject *watched, QEvent *event);

            // The plugin lock (acquireLock) guards everything down to the preview
            // members: the plugin thread tracks while the GUI thread changes the
            // configuration and draws the preview.
            FishTrackConfig config_;
            FishTracker tracker_;
            cv::Mat bgImage_;
            QString loadedBgPath_;         // file bgImage_ was read from or written to
            std::vector<cv::Mat> bgFrames_; // frames kept for the background image
            unsigned long bgSkip_;         // frames between two frames kept
            unsigned long lastBgFrame_;
            FishTrackResult result_;       // of the current frame
            FishTrackStats stats_;
            // the last 60 s of frames: time stamp, frames received, whether the fish was found
            struct RecentFrames { double time; unsigned long received; bool found; };
            std::deque<RecentFrames> recent_;
            unsigned long batchReceived_ = 0; // frames received with the frame being tracked
            // since the start of the capture, for the median and percentiles: frame
            // processing time in steps of 0.01 ms, area of the fish found in steps of 1 px
            // (the last bin holds everything larger)
            std::vector<unsigned long> msHistogram_ = std::vector<unsigned long>(20000, 0);
            std::vector<unsigned long> areaHistogram_ = std::vector<unsigned long>(50000, 0);
            double maxArea_ = 0.0;
            // speed of the fish between two consecutive tracked frames that both have it,
            // in steps of 1 px/s; -1: not known for the current frame
            std::vector<unsigned long> speedHistogram_ = std::vector<unsigned long>(20000, 0);
            double maxSpeed_ = 0.0;
            double speed_ = -1.0;
            bool havePrevFish_ = false;
            double prevFishX_ = 0.0, prevFishY_ = 0.0, prevFishTime_ = 0.0;
            // the last 5 min of tracked frames, for the plots of the speed and the direction
            // (speed -1: not known; theta only where found)
            typedef FishMotionSample MotionSample;
            std::deque<MotionSample> motion_;
            static const double MOTION_PLOT_SECONDS;
            bool haveFrame_;
            bool warnedNotReady_;
            bool warnedFormat_ = false;
            bool firstLogEntry_;
            std::shared_ptr<BgVideoWriter> bgVideoWriter_; // background as it follows the scene
            // Part of the background image the camera sends during this capture; empty:
            // all of it. The tracker then works on that part, results are moved back.
            cv::Rect cameraCrop_;
            // Where the image the camera delivers (without the crop) is on its sensor, and
            // the sensor size. A background image of the whole sensor is used at that place.
            cv::Rect cameraImageArea_;
            FishEllipse lastShownFish_; // for the live fish in the preview while it is not found
            cv::Size sensorSize_;
            cv::Point cameraImageOrigin() const;
            cv::Rect wholeCameraImage() const;
            cv::Point currentImageOffset_; // where currentImage_ is in the whole camera image
            bool showingStill_ = false;    // currentImage_ is a still image, not a tracked frame
            // the frame shown in the preview last, for getPreviewZoom
            cv::Mat previewFrame_;
            cv::Point previewFrameOffset_;
            double previewScale_ = 0.0;   // preview pixels per pixel of previewFrame_
            cv::Size previewVideoSize_;   // the preview image
            cv::Rect cropRectFor(const FishTrackConfig& config) const;
            void setTrackerBackground();
            double nextBgVideoTime_;

            // GUI thread only
            long long lastFramePreviewed_;
            cv::Mat lastImagePreviewed_;

            // the panel beside the preview (see getPreviewPanel); created when first asked for
            QPointer<FishPanel> panel_;
            // what the panel shows for the current frame; the plugin lock is held by the caller
            FishPanelData makePanelData(const QStringList& lines);

            std::shared_ptr<LockableDeque<FishTrackResult>> trackDequePtr_;

            // The simulated fish (see fish_simulator.hpp). Under the plugin lock, except where noted.
            FishSimulator sim_;
            std::atomic<bool> simActive_{false}; // sim_ is not off (readable without the lock)
            std::string simLoadedPath_;        // the library sim_ holds
            QString simStatus_;                // what the panel says about it (problems)
            FishSimTruth simTruth_;            // of the frame being tracked
            QTimer *simTimer_ = nullptr;       // synthetic frames while no camera is capturing
            std::chrono::steady_clock::time_point lastCameraFrame_;
            std::chrono::steady_clock::time_point simClockStart_;
            unsigned long simFrame_ = 0;
            cv::Mat simBase_, simCanvas_;      // synthetic frames: the background, and the frame with the fish in it
            cv::Rect simDirty_;                // where the fish is in simCanvas_
            const uchar *simCanvasSource_ = nullptr; // pixels of bgImage_ simBase_ was made from
            void showSimSource(int source, const QString& status);
            bool ensureSimLibrary();         // loads the library if needed; false: not usable, simStatus_ says why
            cv::Rect2d simArena() const;       // the tank, else the ROI, else the whole background; background pixels
            void processFramesImpl(QList<StampedImage> frameList, bool synthetic);
            void trackFrame(const StampedImage& frame);
            void collectBackgroundFrame(const StampedImage& frame);
            void finishComputeBgMode();
            void setDefaultRoi();
            void openTrackFile();
            void closeTrackFile();
            QString statsToJson(const FishTrackStats& stats);

            // Settings dialog
            void setupUi();
            void updateUiFromConfig();
            void getUiValues(FishTrackConfig& config);
            void setUiEnabled();
            void updateBgPreview();
            void scaleBgPreview();

            QComboBox *modeComboBox_;
            QLineEdit *bgImageFilePathLineEdit_;
            QPushButton *bgImageFilePathButton_;
            QPushButton *loadBgButton_;
            QSpinBox *nFramesSkipSpinBox_;
            QComboBox *algorithmComboBox_;
            QSpinBox *downsampleSpinBox_;
            QCheckBox *refineCheckBox_;
            QComboBox *fishVsBgComboBox_;
            QDoubleSpinBox *relativeThresholdSpinBox_;
            QSpinBox *thresholdSpinBox_;
            QSpinBox *maxCandidatesSpinBox_;
            QDoubleSpinBox *speedScaleSpinBox_;
            QSpinBox *maskAdaptFramesSpinBox_;
            QDoubleSpinBox *maskUpdateLikelihoodSpinBox_;
            QSpinBox *minAreaSpinBox_;
            QSpinBox *mergeCellsSpinBox_;
            QSpinBox *bootstrapMinAreaSpinBox_;
            QSpinBox *maxAreaSpinBox_;
            QSpinBox *shiftToleranceSpinBox_;
            QCheckBox *pathTrackingCheckBox_;
            QComboBox *roiTypeComboBox_;
            QPushButton *autoFitRoiButton_;
            QCheckBox *cropCameraCheckBox_;
            QDoubleSpinBox *roiCenterXSpinBox_;
            QDoubleSpinBox *roiCenterYSpinBox_;
            QDoubleSpinBox *roiRadiusSpinBox_;
            QDoubleSpinBox *roiLeftSpinBox_;
            QDoubleSpinBox *roiTopSpinBox_;
            QDoubleSpinBox *roiWidthSpinBox_;
            QDoubleSpinBox *roiHeightSpinBox_;
            QDoubleSpinBox *bgFadeTimeSpinBox_;
            QCheckBox *headFromShapeCheckBox_;
            QCheckBox *showForegroundCheckBox_;
            QLineEdit *trackFilePathLineEdit_;
            QPushButton *trackFilePathButton_;
            QLineEdit *simLibraryLineEdit_;
            QPushButton *simLibraryButton_;
            QLabel *statsLabel_;
            QLabel *bgPreviewLabel_;
            QPixmap bgPreviewPixmap_; // background image with the ROI, before it is scaled to the label
            cv::Mat bgPreviewGray_;   // the background image reduced for the preview
            const uchar *bgPreviewSource_ = nullptr; // pixels it was reduced from
            int bgPreviewStep_ = 1;   // reduction factor
            cv::Size bgPreviewFullSize_;

            // Editing the ROI with the mouse on the background preview
            enum RoiDragPart { ROI_DRAG_NONE = 0, ROI_DRAG_LEFT = 1, ROI_DRAG_RIGHT = 2, ROI_DRAG_TOP = 4,
                ROI_DRAG_BOTTOM = 8, ROI_DRAG_MOVE = 16, ROI_DRAG_RADIUS = 32, ROI_DRAG_NEW = 64 };
            int roiDragPart_ = ROI_DRAG_NONE;
            QPointF roiDragStart_;     // in pixels of the background image
            FishTrackParams roiDragStartParams_;
            bool previewToImage(QPoint labelPos, QPointF& imagePos) const;
            double previewScale() const; // label pixels per image pixel
            int roiPartAt(const FishTrackParams& params, QPointF imagePos, double tolerance) const;
            void setUiRoi(const FishTrackParams& params);
            bool handlePreviewMouse(QEvent *event);
            QTimer *statsTimer_;

            // Clicking the points of the origin on the background preview: a left click adds
            // one, a right click removes the nearest; a zoom of the pixels around the mouse
            QPushButton *originPointsButton_;
            QLabel *originLabel_;
            QList<QPointF> uiOriginPoints_; // in the dialog, applied with Apply or Done
            bool zoomVisible_ = false;
            QPointF zoomImagePos_;           // mouse position, in pixels of the background image
            bool handleOriginMouse(QEvent *event);
            void updateOriginLabel();
            void drawOrigin(cv::Mat& image, const FishTrackConfig& config, double scale, cv::Point2d offset) const;

        private slots:

            void applyPushButtonClicked();
            void donePushButtonClicked();
            void cancelPushButtonClicked();
            void loadBgPushButtonClicked();
            void bgImageFilePathButtonClicked();
            void trackFilePathButtonClicked();
            void simLibraryButtonClicked();
            void simTimerTick();
            void uiSelectionChanged();
            void autoFitRoiButtonClicked();
            void roiValuesChanged();
            void updateStatsLabel();
            void originPointsButtonToggled(bool checked);
    };
}

#endif
