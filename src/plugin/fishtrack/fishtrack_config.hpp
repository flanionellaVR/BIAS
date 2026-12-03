#ifndef FISHTRACK_CONFIG_HPP
#define FISHTRACK_CONFIG_HPP

#include "fish_tracker.hpp"
#include "rtn_status.hpp"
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

            QVariantMap toMap() const;
            RtnStatus fromMap(QVariantMap configMap);
    };
}

#endif
