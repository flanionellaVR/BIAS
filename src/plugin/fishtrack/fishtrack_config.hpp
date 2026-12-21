#ifndef FISHTRACK_CONFIG_HPP
#define FISHTRACK_CONFIG_HPP

#include "fish_tracker.hpp"
#include "rtn_status.hpp"
#include <QList>
#include <QPointF>
#include <QString>
#include <QVariantMap>

namespace bias
{
    class FishTrackConfig
    {
        public:

            FishTrackConfig();

            bool computeBgMode;      // collect frames for the background image instead of tracking
            QString bgImageFilePath; // background image, read for tracking and written in computeBgMode
            int nFramesSkipBgEst;    // frames between two frames kept for the background image
            FishTrackParams track;   // algorithm and its parameters
            int maxTrackQueueLength; // tracked frames kept for pop-front-track and the other commands
            QString trackFilePath;   // file for the track; empty: next to the video, if logging is on
            bool showForeground;     // mark the foreground pixels in the plugin preview
            int previewMaxSize;      // longer side of the plugin preview image in pixels
            // While tracking, the camera sends only the part of the image around the ROI
            // (a higher frame rate is possible, logged videos are cropped as well)
            bool cropCamera;
            // While the background follows the scene (track.bgFadeTime), it is added to a
            // video file next to the background image every this many seconds. 0: no video.
            double bgVideoInterval;
            // The simulated fish of the modes "Mouse follow" and "Simulate" (the mode itself is
            // chosen in the plugin panel and never saved): the sprite library written by
            // tools/fish_sprites, the seed of the random numbers (0: a new one every time), the
            // size of a pixel of the camera image (the walls are the tank rectangle of the
            // tracking parameters), and the frame rate of the synthetic frames made while no
            // camera is capturing.
            QString simLibraryPath;
            int simSeed;
            double simMmPerPixel;
            double simFps;
            // Points clicked on the background image (its pixels) that define the origin
            // (0,0) of the coordinates in the track file and in the preview: with a
            // rectangle ROI 4 points, the origin is their mean; with a circle ROI 3 points
            // on the circumference, the origin is the centre of their circle. x points to
            // the right, y up. Without the right number of points: camera pixels as before.
            QList<QPointF> originPoints;

            static int originPointsNeeded(FishRoiType roiType); // 0: none for this ROI
            bool origin(QPointF& originPos) const;

            QVariantMap toMap() const;
            RtnStatus fromMap(QVariantMap configMap);
    };
}

#endif
