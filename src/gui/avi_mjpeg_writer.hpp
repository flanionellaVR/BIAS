#ifndef BIAS_AVI_MJPEG_WRITER_HPP
#define BIAS_AVI_MJPEG_WRITER_HPP

#include <opencv2/core/core.hpp>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace bias
{
    // Motion-JPEG .avi writer that compresses frames on several threads.
    //
    // cv::VideoWriter compresses MJPG on one thread (about 17 fps at 4504x4504), so the
    // logger queue overflows at the camera's frame rate. This writer hands each frame to a
    // pool of JPEG encoders and writes the compressed frames in their original order.
    //
    // The file is an OpenDML (AVI 2.0) file: RIFF segments of at most 1 GB, each with its
    // own standard index (ix00), a super index (indx) in the header, and an idx1 index in
    // the first segment for players that only read AVI 1.0. Players such as VLC, FFmpeg and
    // OpenCV's VideoCapture read files of any size.
    class AviMjpegWriter
    {
        public:
            AviMjpegWriter() = default;
            ~AviMjpegWriter();
            AviMjpegWriter(const AviMjpegWriter&) = delete;
            AviMjpegWriter& operator=(const AviMjpegWriter&) = delete;

            // threads <= 0 picks half the hardware threads (at most 24)
            bool open(const std::string& fileName, int width, int height, double fps,
                    int quality = 90, int threads = 0);
            bool isOpened() const { return file_ != nullptr; }

            // Queues one frame (8-bit gray or BGR). Blocks while 2 frames per encoder are
            // waiting, so the caller's own queue grows instead of memory here.
            void write(const cv::Mat& image);

            // Writes the queued frames, the indexes and the final headers
            void close();

            bool failed() const { return failed_; }
            int64_t framesWritten() const { return framesWritten_; }

        private:
            struct Segment { int64_t indexPos = 0; uint32_t indexSize = 0; uint32_t frames = 0; };

            void encodeLoop();
            void writeLoop();
            void writeFrame(const std::vector<uchar>& jpeg);
            void beginSegment();
            void endSegment();
            void writeHeader();
            void finishHeader();

            void put32(uint32_t v);
            void put16(uint16_t v);
            void put64(uint64_t v);
            void putFourcc(const char* f);
            int64_t tell();
            void seek(int64_t pos);
            void patch32(int64_t pos, uint32_t v);

            std::FILE* file_ = nullptr;
            std::vector<char> fileBuffer_;
            int width_ = 0;
            int height_ = 0;
            double fps_ = 30.0;
            int quality_ = 90;
            std::atomic<bool> failed_{false};

            // threads
            std::vector<std::thread> encoders_;
            std::thread writer_;
            std::mutex mutex_;
            std::condition_variable jobReady_;
            std::condition_variable frameDone_;
            std::condition_variable spaceFree_;
            std::deque<std::pair<int64_t, cv::Mat>> jobs_;
            std::map<int64_t, std::vector<uchar>> done_;
            int64_t submitted_ = 0;
            size_t maxPending_ = 0;
            bool stopping_ = false;
            bool encodersDone_ = false;

            // file layout (used by the writer thread only)
            int64_t framesWritten_ = 0;
            uint32_t maxFrameSize_ = 0;
            int64_t riffPos_ = 0;          // start of the current RIFF chunk
            int64_t moviPos_ = 0;          // start of the current LIST movi chunk
            std::vector<std::pair<uint32_t, uint32_t>> segmentIndex_;  // offset from movi data, size
            std::vector<Segment> segments_;
            uint32_t firstSegmentFrames_ = 0;
            int64_t avihFramesPos_ = 0;
            int64_t avihBufferPos_ = 0;
            int64_t strhLengthPos_ = 0;
            int64_t strhBufferPos_ = 0;
            int64_t superIndexPos_ = 0;
            int64_t dmlhFramesPos_ = 0;

            static const int64_t MAX_SEGMENT_BYTES;
            static const uint32_t SUPER_INDEX_ENTRIES;
    };
}

#endif // #ifndef BIAS_AVI_MJPEG_WRITER_HPP
