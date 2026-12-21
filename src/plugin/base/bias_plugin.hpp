#ifndef BIAS_PLUGIN_HPP
#define BIAS_PLUGIN_HPP
#include <QDialog>
#include <QWidget>
#include <QList>
#include "lockable.hpp"
#include "stamped_image.hpp"
#include "rtn_status.hpp"
#include <QDir>
#include <QTextStream>
#include <QRect>

namespace cv
{
    class Mat;
}

namespace bias
{

    class CameraWindow;

    class BiasPlugin : public QDialog, public Lockable<Empty>
    {
        Q_OBJECT

        public:

            static const QString PLUGIN_NAME;
            static const QString PLUGIN_DISPLAY_NAME;
            static const QString LOG_FILE_EXTENSION;
            static const QString LOG_FILE_POSTFIX;

            BiasPlugin(QWidget *parent=0);
            bool pluginsEnabled();
            void setPluginsEnabled(bool value);

            bool requireTimer();
            bool isActive();
            QPointer<CameraWindow> getCameraWindow();

            virtual void reset();
            virtual void stop();
            virtual void setActive(bool value);
            virtual void processFrames(QList<StampedImage> frameList);
            virtual void setFileAutoNamingString(QString autoNamingString);
            virtual void setFileVersionNumber(unsigned verNum);
            virtual cv::Mat getCurrentImage();
            virtual QString getName();
            virtual QString getDisplayName();
            virtual QVariantMap getConfigAsMap();  
            virtual RtnStatus setConfigFromMap(QVariantMap configMap);
            virtual RtnStatus setConfigFromJson(QByteArray jsonArray);
            virtual RtnStatus runCmdFromMap(QVariantMap cmdMap, bool showErrorDlg=true, QString& value=QString(""));
            virtual QString getLogFileExtension();
            virtual QString getLogFilePostfix();
            virtual QString getLogFileName(bool includeAutoNaming);
            virtual QString getLogFileFullPath(bool includeAutoNaming);

            // Part of the camera image the plugin needs during a capture, in pixels of
            // the image as the camera delivers it now. The camera window crops the
            // camera to it (rounded to what the camera allows) before the capture
            // starts. Empty: the whole image.
            virtual QRect getCameraCropRequest();
            // Where the image the camera delivers now lies on its sensor, and the size of
            // the sensor; set before getCameraCropRequest(). A plugin whose reference
            // image was taken of the whole sensor finds the camera image in it from this.
            virtual void setCameraImageArea(QRect area, QSize sensorSize);
            // The crop in effect for this capture, in the same coordinates, set before
            // reset(). Empty: frames are the whole image.
            virtual void setCameraCrop(QRect crop);
            // A whole camera image taken after a capture with a crop ended, so that the
            // preview does not keep showing the crop
            virtual void showStillImage(const cv::Mat& image);
            // For a zoom on the plugin preview where the mouse is: the camera pixels (8 bit
            // gray, size x size) around imagePos, in pixels of the image from
            // getCurrentImage; cameraPos the centre pixel in the whole camera image,
            // videoSize the part of that image that is the video. False: no zoom there.
            virtual bool getPreviewZoom(QPointF imagePos, int size, cv::Mat& pixels, QPoint& cameraPos, QSize& videoSize);
            // The mouse over the plugin preview, for plugins that use it: imagePos in pixels of
            // the preview image (as in getPreviewZoom), whether it is over the video, and whether
            // the left button is held. Called in the GUI thread on every mouse move and click.
            virtual void setPreviewMouse(QPointF imagePos, bool inside, bool leftDown);
            // True if the plugin makes images for its preview without a capture (then
            // getCurrentImage is called while the camera is not capturing)
            virtual bool wantsIdlePreview();
            // A widget with information to show next to the plugin preview image, as Qt
            // elements and not drawn into the image, so that it is not rotated or flipped
            // with the image. The plugin owns it and updates it in getCurrentImage (GUI
            // thread). The camera window puts it beside the image while this plugin is the
            // current one and enabled, and takes it out again afterwards (it may do so
            // many times: the widget must survive that). nullptr: no panel.
            virtual QWidget* getPreviewPanel();

        signals:

            void setCaptureDurationRequest(unsigned long);

        protected:

            bool active_;
            bool requireTimer_;
            cv::Mat currentImage_;

            double timeStamp_;
            unsigned long frameCount_;

            QString fileAutoNamingString_;
            unsigned int fileVersionNumber_;

            QDir logFileDir_;
            bool loggingEnabled_;
            QFile logFile_;
            QTextStream logStream_;

            void setRequireTimer(bool value);
            void openLogFile();
            void closeLogFile();



    };

}


#endif 


