#pragma once
// Reads a BIAS .ufmf file (variable box size). A frame is rebuilt as the latest
// background keyframe with the frame's boxes pasted in.
#include <opencv2/opencv.hpp>
#include <cstdio>
#include <cstdint>
#include <string>
#include <vector>

class UfmfReader
{
public:
    struct Frame { double time; long long pos; };
    std::vector<Frame> frames;  // time from the first frame, in s
    int width = 0, height = 0;

    bool open(const std::string& p)
    {
        path_ = p;
        FILE* f = fopen(p.c_str(), "rb");
        if (!f) return false;
        std::vector<char> buf(16 << 20); setvbuf(f, buf.data(), _IOFBF, buf.size()); // before any reading
        char magic[4]; uint32_t version; uint64_t indexLoc; uint16_t w, h; uint8_t fixed, ccLen;
        fread(magic, 1, 4, f); fread(&version, 4, 1, f); fread(&indexLoc, 8, 1, f);
        fread(&w, 2, 1, f); fread(&h, 2, 1, f); fread(&fixed, 1, 1, f); fread(&ccLen, 1, 1, f);
        _fseeki64(f, ccLen, SEEK_CUR);
        if (fixed) { fclose(f); return false; }
        width = w; height = h;
        while (true) {
            long long pos = _ftelli64(f);
            if (indexLoc && (uint64_t)pos >= indexLoc) break;
            int id = fgetc(f);
            if (id == EOF) break;
            if (id == 0) {
                uint8_t tl; if (fread(&tl, 1, 1, f) != 1) break; _fseeki64(f, tl + 1, SEEK_CUR);
                uint16_t kw, kh; double ts; fread(&kw, 2, 1, f); fread(&kh, 2, 1, f); fread(&ts, 8, 1, f);
                keys_.push_back({pos, frames.size()});
                _fseeki64(f, (long long)kw * kh, SEEK_CUR);
            }
            else if (id == 1) {
                double ts; uint32_t n;
                if (fread(&ts, 8, 1, f) != 1 || fread(&n, 4, 1, f) != 1) break;
                frames.push_back({ts, pos});
                bool ok = true;
                for (uint32_t b = 0; b < n && ok; b++) {
                    uint16_t box[4]; ok = fread(box, 2, 4, f) == 4;
                    _fseeki64(f, (long long)box[2] * box[3], SEEK_CUR);
                }
                if (!ok) { frames.pop_back(); break; }
            }
            else break;
        }
        fclose(f);
        if (!frames.empty()) { double t0 = frames[0].time; for (auto& e : frames) e.time -= t0; }
        return !frames.empty() && !keys_.empty();
    }

    // Calls f(i, frame) for frames first..last-1, every step-th
    template <class F>
    void forEach(F f, size_t first = 0, size_t last = (size_t)-1, size_t step = 1)
    {
        last = std::min(last, frames.size());
        FILE* file = fopen(path_.c_str(), "rb");
        std::vector<char> buf(16 << 20); setvbuf(file, buf.data(), _IOFBF, buf.size());
        cv::Mat bg(height, width, CV_8UC1, cv::Scalar(0));
        size_t k = 0;
        auto loadKey = [&](size_t j) {
            _fseeki64(file, keys_[j].pos + 1, SEEK_SET);
            uint8_t tl; fread(&tl, 1, 1, file); _fseeki64(file, tl + 1, SEEK_CUR);
            uint16_t kw, kh; double ts; fread(&kw, 2, 1, file); fread(&kh, 2, 1, file); fread(&ts, 8, 1, file);
            fread(bg.data, 1, (size_t)kw * kh, file);
        };
        while (k + 1 < keys_.size() && keys_[k + 1].firstFrame <= first) k++;
        loadKey(k);
        std::vector<uint8_t> data;
        cv::Mat img;
        for (size_t i = first; i < last; i++) {
            if (k + 1 < keys_.size() && keys_[k + 1].firstFrame <= i) { k++; loadKey(k); }
            if ((i - first) % step) continue;
            bg.copyTo(img);
            _fseeki64(file, frames[i].pos + 9, SEEK_SET);
            uint32_t n; fread(&n, 4, 1, file);
            for (uint32_t b = 0; b < n; b++) {
                uint16_t box[4]; fread(box, 2, 4, file); // col, row, width, height
                data.resize((size_t)box[2] * box[3]);
                fread(data.data(), 1, data.size(), file);
                cv::Mat patch(box[3], box[2], CV_8UC1, data.data());
                cv::Rect r(box[0], box[1], box[2], box[3]);
                r &= cv::Rect(0, 0, width, height);
                if (r.area() > 0) patch(cv::Rect(0, 0, r.width, r.height)).copyTo(img(r));
            }
            f(i, img);
        }
        fclose(file);
    }

private:
    struct Key { long long pos; size_t firstFrame; };
    std::string path_;
    std::vector<Key> keys_;
};
