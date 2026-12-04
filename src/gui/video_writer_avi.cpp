#include "video_writer_avi.hpp"
#include "basic_types.hpp"
#include "exception.hpp"
#include <QFileInfo>
#include <QDir>
#include <iostream>

namespace bias
{ 
    // Static constants
    // -----------------------------------------------------------------
    const QString DUMMY_FILENAME("dummy.avi");
    const double VideoWriter_avi::DEFAULT_FPS = 30.0;
    const double VideoWriter_avi::MIN_ALLOWED_DT_ESTIMATE = 0.00001; 
    const unsigned int VideoWriter_avi::DEFAULT_FRAME_SKIP = 1;
    //const int VideoWriter_avi::DEFAULT_FOURCC = CV_FOURCC('X','V','I','D');
    const int VideoWriter_avi::DEFAULT_FOURCC = cv::VideoWriter::fourcc('M','J','P','G');
    const VideoWriterParams_avi VideoWriter_avi::DEFAULT_PARAMS = 
        VideoWriterParams_avi();

    const int VideoWriter_avi::MJPG_QUALITY = 90;

    QMutex *VideoWriter_avi::videoWriterMutexPtr_ = new QMutex();


    VideoWriter_avi::VideoWriter_avi(QObject *parent) 
        : VideoWriter_avi(DEFAULT_PARAMS,DUMMY_FILENAME,0,parent) 
    {}


    VideoWriter_avi::VideoWriter_avi(
            VideoWriterParams_avi params,
            QString fileName, 
            unsigned int cameraNumber,
            QObject *parent
            ) 
        : VideoWriter(fileName,cameraNumber,parent)
    {
        isFirst_ = true;
        fps_ = DEFAULT_FPS;
        fourcc_ = stringToFourcc(params.codec);
        setFrameSkip(params.frameSkip);
    }


    VideoWriter_avi::~VideoWriter_avi() 
    {
        if (mjpegWriter_)
        {
            mjpegWriter_->close();
        }
        videoWriterMutexPtr_ -> lock();
        bool isOpened = videoWriter_.isOpened();
        if (isOpened)
        {
            videoWriter_.release();
        }
        videoWriterMutexPtr_ -> unlock();
    };


    void VideoWriter_avi::addFrame(StampedImage stampedImg)
    {
        if (isFirst_)
        {
            setupOutput(stampedImg);
            isFirst_ = false;
        }
        if (frameCount_%frameSkip_==0)
        {
            //std::cout << "add frame: " << frameCount_ << std::endl;
            if (mjpegWriter_)
            {
                mjpegWriter_->write(stampedImg.image);
                if (mjpegWriter_->failed())
                {
                    throw RuntimeError(ERROR_VIDEO_WRITER_ADD_FRAME, "avi writer unable to write frame");
                }
            }
            else
            {
                videoWriter_ << stampedImg.image;
            }
        }
        frameCount_++;
    }


    void VideoWriter_avi::finish()
    {
        // MJPG: write the queued frames and the indexes now, so the file is complete
        // when logging stops
        if (mjpegWriter_)
        {
            mjpegWriter_->close();
            if (mjpegWriter_->failed())
            {
                throw RuntimeError(ERROR_VIDEO_WRITER_FINISH, "avi writer unable to write all frames");
            }
        }
    }


    void VideoWriter_avi::setupOutput(StampedImage stampedImg)
    {
        std::string incrFileName = getUniqueFileName().toStdString();
        
        setSize(stampedImg.image.size());

        if (stampedImg.dtEstimate > MIN_ALLOWED_DT_ESTIMATE)
        {
            fps_ = 1.0/(stampedImg.dtEstimate*frameSkip_);
        }
        else
        {
            fps_ = 1.0;
        }

        bool isColorImage;
        if (stampedImg.image.channels() > 1)
        {
            isColorImage = true;
        }
        else
        {
            isColorImage = false;
        }

        // MJPG: compress on several threads and write the .avi file directly, because
        // cv::VideoWriter compresses on one thread (about 17 fps at 4504x4504)
        if (fourcc_ == cv::VideoWriter::fourcc('M','J','P','G'))
        {
            mjpegWriter_.reset(new AviMjpegWriter());
            if (!mjpegWriter_->open(incrFileName, size_.width, size_.height, fps_, MJPG_QUALITY))
            {
                mjpegWriter_.reset();
                isFirst_ = false;
                std::string errorMsg("video writer unable to open file:\n\n");
                errorMsg += incrFileName;
                throw RuntimeError(ERROR_VIDEO_WRITER_INITIALIZE, errorMsg);
            }
            return;
        }

        bool openOK= true;
        
        videoWriterMutexPtr_ -> lock();
        try
        {
            openOK = videoWriter_.open(
                    incrFileName,
                    fourcc_,
                    fps_,
                    size_,
                    isColorImage
                    );
        }
        catch (cv::Exception &e)
        {
            videoWriterMutexPtr_ -> unlock();
            isFirst_ = false;
            unsigned int errorId = ERROR_VIDEO_WRITER_INITIALIZE;
            std::string errorMsg("video writer unable to open file:\n\n"); 
            errorMsg += e.what();
            throw RuntimeError(errorId, errorMsg); 
        }
        videoWriterMutexPtr_ -> unlock();

        if (!openOK)
        {
            isFirst_ = false;
            unsigned int errorId = ERROR_VIDEO_WRITER_INITIALIZE;
            std::string errorMsg("video writer unable to open file:\n\n"); 
            errorMsg += "returned false";
            throw RuntimeError(errorId, errorMsg); 
        }

        videoWriterMutexPtr_ -> lock();
        bool isOpened = videoWriter_.isOpened();
        videoWriterMutexPtr_ -> unlock();

        if (!isOpened)
        {
            isFirst_ = false;
            unsigned int errorId = ERROR_VIDEO_WRITER_INITIALIZE;
            std::string errorMsg("video writer unable to open file:\n\n"); 
            errorMsg += "no exception thrown, but file not opened??";
            throw RuntimeError(errorId, errorMsg); 
        }

    }


    // ---------------------------------------------------------------------
    // TO DO ... the best way to do this would be to query the codecs which 
    // are installed on the system and available to opencv and then return
    // as list of the them ... and somehow create the string to codec map. 
    // ----------------------------------------------------------------------
    QMap<unsigned int, QString> VideoWriter_avi::getFourccToStringMap()
    {
        QMap<unsigned int, QString> map;

        map[0] = QString("NONE"); 
        //map[CV_FOURCC('X','V','I','D')] = QString("XVID");
        //map[CV_FOURCC('D','I','B',' ')] = QString("DIB"); 
        //map[CV_FOURCC('I','4','2','0')] = QString("I420");
        //map[CV_FOURCC('I','Y','U','V')] = QString("IYUV");
        //map[CV_FOURCC('M','P','4','2')] = QString("MP42");
        //map[CV_FOURCC('D','I','V','3')] = QString("DIV3");
        //map[CV_FOURCC('D','I','V','X')] = QString("DIVX");
        //map[CV_FOURCC('U','2','6','3')] = QString("H263");
        //map[CV_FOURCC('F','L','V','1')] = QString("FLV1");
        //map[CV_FOURCC('H','F','Y','U')] = QString("HFYU");

        // added by KB 20250224
        map[cv::VideoWriter::fourcc('M', 'J', 'P', 'G')] = QString("MJPG"); // test 20250224: works
        map[cv::VideoWriter::fourcc('H', '2', '6', '4')] = QString("H264");

        map[cv::VideoWriter::fourcc('X', 'V', 'I', 'D')] = QString("XVID"); // test 20250224: works
        map[cv::VideoWriter::fourcc('D', 'I', 'V', 'X')] = QString("DIVX"); // test 20250224: works
        //map[cv::VideoWriter::fourcc('I','4','2','0')] = QString("I420"); // test 20250224: writing works, but VLC doesn't play it
        //map[cv::VideoWriter::fourcc('I','Y','U','V')] = QString("IYUV"); // test 20250224: writing works, but VLC doesn't play it
		map[cv::VideoWriter::fourcc('M', 'P', '4', '2')] = QString("MP42"); // test 20250224: works
		map[cv::VideoWriter::fourcc('D', 'I', 'V', '3')] = QString("DIV3"); // test 20250224: works
        // map[cv::VideoWriter::fourcc('U','2','6','3')] = QString("H263"); // test 20250224: writing errors
        map[cv::VideoWriter::fourcc('F','L','V','1')] = QString("FLV1"); // test 202050224: works
		map[cv::VideoWriter::fourcc('H', 'F', 'Y', 'U')] = QString("HFYU"); // test 20250224: works

        return map;
    }

    QMap<QString, unsigned int> VideoWriter_avi::getStringToFourccMap()
    {
        QMap<unsigned int, QString> fourccToStringMap = getFourccToStringMap();
        QMap<QString, unsigned int> stringToFourccMap;
        QMap<unsigned int, QString>::iterator it;
        for (it=fourccToStringMap.begin(); it!=fourccToStringMap.end(); it++)
        {
            unsigned int fourcc = it.key();
            QString fourccString = it.value();
            stringToFourccMap[fourccString] = fourcc;
        }
        return stringToFourccMap;
    }

    QStringList VideoWriter_avi::getListOfAllowedCodecs()
    {
        QMap<unsigned int ,QString> codecMap = getFourccToStringMap();
        QStringList codecList = codecMap.values();
        // print codec list
		//QStringList::iterator it;
		//std::cout << "allowed codecs: " << std::endl;
		//for (it = codecList.begin(); it != codecList.end(); it++)
		//{
		//	std::cout << "codec: " << it->toStdString() << std::endl;
		//}


        return codecList;
    }

    bool VideoWriter_avi::isAllowedCodec(QString codecString)
    {
        QStringList allowedCodecList = getListOfAllowedCodecs();
        return allowedCodecList.contains(codecString);
    }


    QString VideoWriter_avi::fourccToString(unsigned int fourcc)
    {
        QMap<unsigned int, QString> codecMap = getFourccToStringMap();
        if (codecMap.contains(fourcc))
        {
            return codecMap[fourcc];
        }
        else
        {
            return QString("unknown");
        }
    }


    unsigned int VideoWriter_avi::stringToFourcc(QString fourccString)
    {
        QMap<QString, unsigned int> stringToFourccMap = getStringToFourccMap();
        if (stringToFourccMap.contains(fourccString))
        {
            return stringToFourccMap[fourccString];
        }
        else
        {
            return 0; //CV_FOURCC('D','I','B',' ');
        }
    }

} // namespace bias

