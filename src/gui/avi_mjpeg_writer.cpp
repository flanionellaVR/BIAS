#include "avi_mjpeg_writer.hpp"
#include <opencv2/imgcodecs.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace bias
{
    const int64_t AviMjpegWriter::MAX_SEGMENT_BYTES = int64_t(1) << 30;
    const uint32_t AviMjpegWriter::SUPER_INDEX_ENTRIES = 1024;   // 1 TB of 1 GB segments

    AviMjpegWriter::~AviMjpegWriter()
    {
        close();
    }


    bool AviMjpegWriter::open(const std::string& fileName, int width, int height, double fps,
            int quality, int threads)
    {
        close();
#ifdef _WIN32
        if (fopen_s(&file_, fileName.c_str(), "wb") != 0)
        {
            file_ = nullptr;
        }
#else
        file_ = std::fopen(fileName.c_str(), "wb");
#endif
        if (file_ == nullptr)
        {
            return false;
        }
        fileBuffer_.resize(16 << 20);
        std::setvbuf(file_, fileBuffer_.data(), _IOFBF, fileBuffer_.size());
        width_ = width;
        height_ = height;
        fps_ = fps > 0.0 ? fps : 30.0;
        quality_ = std::min(std::max(quality, 1), 100);
        failed_ = false;
        framesWritten_ = 0;
        maxFrameSize_ = 0;
        segments_.clear();
        segmentIndex_.clear();
        firstSegmentFrames_ = 0;
        jobs_.clear();
        done_.clear();
        submitted_ = 0;
        stopping_ = false;
        encodersDone_ = false;

        writeHeader();
        beginSegment();

        if (threads <= 0)
        {
            threads = std::max(1, std::min(24, int(std::thread::hardware_concurrency()) / 2));
        }
        maxPending_ = size_t(2 * threads);
        for (int i = 0; i < threads; i++)
        {
            encoders_.emplace_back(&AviMjpegWriter::encodeLoop, this);
        }
        writer_ = std::thread(&AviMjpegWriter::writeLoop, this);
        return true;
    }


    void AviMjpegWriter::write(const cv::Mat& image)
    {
        if (file_ == nullptr)
        {
            return;
        }
        std::unique_lock<std::mutex> lock(mutex_);
        spaceFree_.wait(lock, [this] { return jobs_.size() + done_.size() < maxPending_ || failed_; });
        jobs_.emplace_back(submitted_++, image);
        jobReady_.notify_one();
    }


    void AviMjpegWriter::close()
    {
        if (file_ == nullptr)
        {
            return;
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stopping_ = true;
        }
        jobReady_.notify_all();
        for (auto& t : encoders_)
        {
            t.join();
        }
        encoders_.clear();
        {
            std::lock_guard<std::mutex> lock(mutex_);
            encodersDone_ = true;
        }
        frameDone_.notify_all();
        writer_.join();

        endSegment();
        finishHeader();
        if (std::fclose(file_) != 0)
        {
            failed_ = true;
        }
        file_ = nullptr;
    }


    void AviMjpegWriter::encodeLoop()
    {
        const std::vector<int> params = {cv::IMWRITE_JPEG_QUALITY, quality_};
        while (true)
        {
            std::pair<int64_t, cv::Mat> job;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                jobReady_.wait(lock, [this] { return !jobs_.empty() || stopping_; });
                if (jobs_.empty())
                {
                    return;
                }
                job = std::move(jobs_.front());
                jobs_.pop_front();
            }
            std::vector<uchar> jpeg;
            try
            {
                cv::imencode(".jpg", job.second, jpeg, params);
            }
            catch (...)
            {
                jpeg.clear();
            }
            job.second.release();
            {
                std::lock_guard<std::mutex> lock(mutex_);
                done_[job.first] = std::move(jpeg);
            }
            frameDone_.notify_all();
        }
    }


    void AviMjpegWriter::writeLoop()
    {
        int64_t next = 0;
        while (true)
        {
            std::vector<uchar> jpeg;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                frameDone_.wait(lock, [&] { return done_.count(next) > 0 || encodersDone_; });
                auto it = done_.find(next);
                if (it == done_.end())
                {
                    return;   // encoders finished and every frame is written
                }
                jpeg = std::move(it->second);
                done_.erase(it);
            }
            spaceFree_.notify_all();
            if (jpeg.empty())
            {
                failed_ = true;
            }
            else
            {
                writeFrame(jpeg);
            }
            next++;
        }
    }


    void AviMjpegWriter::writeFrame(const std::vector<uchar>& jpeg)
    {
        uint32_t size = uint32_t(jpeg.size());
        uint32_t padded = size + (size & 1);
        size_t n = segmentIndex_.size() + 1;
        int64_t indexBytes = 32 + 8 * int64_t(n) + (segments_.empty() ? 8 + 16 * int64_t(n) : 0);
        if (!segmentIndex_.empty() && tell() + 8 + padded + indexBytes > riffPos_ + MAX_SEGMENT_BYTES)
        {
            endSegment();
            beginSegment();
        }
        int64_t pos = tell();
        putFourcc("00dc");
        put32(size);
        if (std::fwrite(jpeg.data(), 1, size, file_) != size)
        {
            failed_ = true;
        }
        if (size & 1)
        {
            std::fputc(0, file_);
        }
        segmentIndex_.emplace_back(uint32_t(pos - moviPos_), size);
        maxFrameSize_ = std::max(maxFrameSize_, size);
        framesWritten_++;
    }


    void AviMjpegWriter::writeHeader()
    {
        uint32_t scale = 1000;
        uint32_t rate = uint32_t(std::lround(fps_ * scale));
        riffPos_ = 0;
        putFourcc("RIFF"); put32(0); putFourcc("AVI ");

        int64_t hdrl = tell();
        putFourcc("LIST"); put32(0); putFourcc("hdrl");
        putFourcc("avih"); put32(56);
        put32(uint32_t(std::lround(1.0e6 / fps_)));  // microseconds per frame
        put32(0);                                   // max bytes per second
        put32(0);                                   // padding granularity
        put32(0x10);                                // AVIF_HASINDEX
        avihFramesPos_ = tell();
        put32(0);                                   // frames in the first RIFF segment
        put32(0);                                   // initial frames
        put32(1);                                   // streams
        avihBufferPos_ = tell();
        put32(0);                                   // suggested buffer size
        put32(width_); put32(height_);
        put32(0); put32(0); put32(0); put32(0);

        int64_t strl = tell();
        putFourcc("LIST"); put32(0); putFourcc("strl");
        putFourcc("strh"); put32(56);
        putFourcc("vids"); putFourcc("MJPG");
        put32(0);                                   // flags
        put16(0); put16(0);                         // priority, language
        put32(0);                                   // initial frames
        put32(scale); put32(rate);
        put32(0);                                   // start
        strhLengthPos_ = tell();
        put32(0);                                   // length in frames
        strhBufferPos_ = tell();
        put32(0);                                   // suggested buffer size
        put32(0xFFFFFFFF);                          // quality: default
        put32(0);                                   // sample size: varies
        put16(0); put16(0); put16(uint16_t(width_)); put16(uint16_t(height_));

        putFourcc("strf"); put32(40);               // BITMAPINFOHEADER
        put32(40); put32(width_); put32(height_);
        put16(1); put16(24);                        // planes, bits per pixel of the decoded image
        putFourcc("MJPG");
        put32(uint32_t(width_) * uint32_t(height_) * 3);
        put32(0); put32(0); put32(0); put32(0);

        putFourcc("indx"); put32(24 + 16 * SUPER_INDEX_ENTRIES);
        put16(4);                                   // longs per entry
        std::fputc(0, file_);                       // index sub type
        std::fputc(0, file_);                       // AVI_INDEX_OF_INDEXES
        superIndexPos_ = tell();
        put32(0);                                   // entries in use
        putFourcc("00dc");
        put32(0); put32(0); put32(0);
        for (uint32_t i = 0; i < SUPER_INDEX_ENTRIES; i++)
        {
            put64(0); put32(0); put32(0);
        }
        patch32(strl + 4, uint32_t(tell() - strl - 8));

        int64_t odml = tell();
        putFourcc("LIST"); put32(0); putFourcc("odml");
        putFourcc("dmlh"); put32(248);
        dmlhFramesPos_ = tell();
        put32(0);
        for (int i = 0; i < 61; i++)
        {
            put32(0);
        }
        patch32(odml + 4, uint32_t(tell() - odml - 8));
        patch32(hdrl + 4, uint32_t(tell() - hdrl - 8));
    }


    void AviMjpegWriter::beginSegment()
    {
        if (!segments_.empty())
        {
            riffPos_ = tell();
            putFourcc("RIFF"); put32(0); putFourcc("AVIX");
        }
        moviPos_ = tell();
        putFourcc("LIST"); put32(0); putFourcc("movi");
        segmentIndex_.clear();
    }


    void AviMjpegWriter::endSegment()
    {
        uint32_t n = uint32_t(segmentIndex_.size());
        int64_t ixPos = tell();
        uint32_t ixSize = 24 + 8 * n;
        putFourcc("ix00"); put32(ixSize);
        put16(2);                                   // longs per entry
        std::fputc(0, file_);                       // index sub type
        std::fputc(1, file_);                       // AVI_INDEX_OF_CHUNKS
        put32(n);
        putFourcc("00dc");
        put64(uint64_t(moviPos_));                  // base offset
        put32(0);
        for (auto& e : segmentIndex_)
        {
            put32(e.first + 8);                     // offset of the frame data from the base
            put32(e.second);                        // key frame: bit 31 clear
        }
        patch32(moviPos_ + 4, uint32_t(tell() - moviPos_ - 8));

        if (segments_.empty())
        {
            putFourcc("idx1"); put32(16 * n);
            for (auto& e : segmentIndex_)
            {
                putFourcc("00dc");
                put32(0x10);                        // AVIIF_KEYFRAME
                put32(e.first - 8);                 // offset from the "movi" fourcc
                put32(e.second);
            }
            firstSegmentFrames_ = n;
        }
        patch32(riffPos_ + 4, uint32_t(tell() - riffPos_ - 8));

        Segment s;
        s.indexPos = ixPos;
        s.indexSize = ixSize + 8;
        s.frames = n;
        segments_.push_back(s);
        segmentIndex_.clear();
    }


    void AviMjpegWriter::finishHeader()
    {
        uint32_t total = uint32_t(framesWritten_);
        uint32_t buffer = maxFrameSize_ + 8;
        patch32(avihFramesPos_, firstSegmentFrames_);
        patch32(avihBufferPos_, buffer);
        patch32(strhLengthPos_, total);
        patch32(strhBufferPos_, buffer);
        patch32(dmlhFramesPos_, total);
        uint32_t used = uint32_t(std::min<size_t>(segments_.size(), SUPER_INDEX_ENTRIES));
        patch32(superIndexPos_, used);
        seek(superIndexPos_ + 20);
        for (uint32_t i = 0; i < used; i++)
        {
            put64(uint64_t(segments_[i].indexPos));
            put32(segments_[i].indexSize);
            put32(segments_[i].frames);
        }
        std::fflush(file_);
    }


    void AviMjpegWriter::put32(uint32_t v)
    {
        unsigned char b[4] = {uchar(v), uchar(v >> 8), uchar(v >> 16), uchar(v >> 24)};
        std::fwrite(b, 1, 4, file_);
    }

    void AviMjpegWriter::put16(uint16_t v)
    {
        unsigned char b[2] = {uchar(v), uchar(v >> 8)};
        std::fwrite(b, 1, 2, file_);
    }

    void AviMjpegWriter::put64(uint64_t v)
    {
        put32(uint32_t(v));
        put32(uint32_t(v >> 32));
    }

    void AviMjpegWriter::putFourcc(const char* f)
    {
        std::fwrite(f, 1, 4, file_);
    }

    int64_t AviMjpegWriter::tell()
    {
#ifdef _WIN32
        return _ftelli64(file_);
#else
        return ftello(file_);
#endif
    }

    void AviMjpegWriter::seek(int64_t pos)
    {
#ifdef _WIN32
        _fseeki64(file_, pos, SEEK_SET);
#else
        fseeko(file_, pos, SEEK_SET);
#endif
    }

    void AviMjpegWriter::patch32(int64_t pos, uint32_t v)
    {
        int64_t here = tell();
        seek(pos);
        put32(v);
        seek(here);
    }
}
