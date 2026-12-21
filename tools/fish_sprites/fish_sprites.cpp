// Builds the sprite library of the simulated fish (FishTrack plugin, modes "Mouse follow" and
// "Simulate") from recordings that fish_measure has analysed (tools/fish_analysis in the analysis
// branch): its <prefix>_frames.csv, _info.txt and _background.png next to the .ufmf recording.
//
//   fish_sprites <out.bin> <bouts.csv> <analysis_dir> [sprites_per_stratum=7] [prefix ...]
//
// Without prefixes every <prefix>_info.txt in analysis_dir is used; with them only those recordings
// (a prefix is the path of a recording without "_info.txt", e.g. D:\out\17_15_47).
//
// A sprite is the fish cut out of a frame: a canvas of CANVAS_W x CANVAS_H pixels with the ellipse
// centre of the tracker at (U0, V0) and the head to the right, as the relative contrast
// (frame - background) / background, which is 0 outside of the fish. The plugin pastes it into a
// frame as frame * (1 + contrast), so it takes on the brightness of the scene it is put into.
// The strata are rest, slow, swimming and fast frames, spread over the range of tail angles.
// The library also holds the bouts of bouts.csv (duration, distance, turn, interval) that the
// simulated bouts are drawn from.
//
// File (little endian): "FISHSPR1", uint32 nSprites, uint16 W, H, U0, V0, float mmPerPx,
// per sprite: float speed_mm_s, float tail_deg, float length_px, then W*H int8 (contrast*127);
// then uint32 nBouts and per bout 5 floats: duration_ms, distance_mm, peak_speed_mm_s,
// heading_change_deg, ibi_s (start to start; NaN: first bout of a recording).
#include "ufmf_reader.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <random>
#include <sstream>
#include <fstream>
#include <filesystem>

namespace fs = std::filesystem;
static const int CANVAS_W = 100, CANVAS_H = 60, U0 = 64, V0 = 30;
static const double PI = 3.14159265358979323846;
static const double MM_PER_PX_DEFAULT = 0.1356;

struct Sprite { float speed, tail, length; std::vector<int8_t> px; };

static std::vector<std::string> split(const std::string& s, char sep)
{
    std::vector<std::string> out;
    std::stringstream ss(s);
    std::string item;
    while (std::getline(ss, item, sep)) out.push_back(item);
    if (!s.empty() && s.back() == sep) out.push_back("");
    return out;
}

struct Table
{
    std::map<std::string, int> col;
    std::vector<std::vector<std::string>> rows;
    bool load(const std::string& path)
    {
        std::ifstream in(path);
        if (!in) return false;
        std::string line;
        std::getline(in, line);
        auto head = split(line, ',');
        for (size_t i = 0; i < head.size(); i++) col[head[i]] = (int)i;
        while (std::getline(in, line)) { if (!line.empty()) rows.push_back(split(line, ',')); }
        return true;
    }
    double num(size_t r, const char* name) const
    {
        auto it = col.find(name);
        if (it == col.end() || it->second >= (int)rows[r].size() || rows[r][it->second].empty()) return NAN;
        return atof(rows[r][it->second].c_str());
    }
};

// the sprite of one frame; false if the fish is cut off or not clean
static bool cutSprite(const cv::Mat& frame, const cv::Mat& bg, double cx, double cy, double theta, Sprite& out)
{
    double c = std::cos(theta), s = std::sin(theta);
    cv::Matx23d M(c, -s, cx - U0 * c + V0 * s, s, c, cy - U0 * s - V0 * c);
    cv::Mat f, b;
    cv::warpAffine(frame, f, cv::Mat(M), cv::Size(CANVAS_W, CANVAS_H), cv::INTER_LINEAR | cv::WARP_INVERSE_MAP, cv::BORDER_REPLICATE);
    cv::warpAffine(bg, b, cv::Mat(M), cv::Size(CANVAS_W, CANVAS_H), cv::INTER_LINEAR | cv::WARP_INVERSE_MAP, cv::BORDER_REPLICATE);
    cv::Mat ff, bf, diff;
    f.convertTo(ff, CV_32F); b.convertTo(bf, CV_32F);
    diff = ff - bf;
    // the fish: pixels that differ from the background, the connected piece at the centre
    cv::Mat fg = cv::abs(diff) >= 10.0;
    cv::morphologyEx(fg, fg, cv::MORPH_CLOSE, cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(5, 5)));
    cv::Mat labels, stats, cents;
    int n = cv::connectedComponentsWithStats(fg, labels, stats, cents, 8, CV_32S);
    int best = -1, bestArea = 0;
    for (int k = 1; k < n; k++) {
        int area = stats.at<int>(k, cv::CC_STAT_AREA);
        cv::Rect r(stats.at<int>(k, cv::CC_STAT_LEFT), stats.at<int>(k, cv::CC_STAT_TOP), stats.at<int>(k, cv::CC_STAT_WIDTH), stats.at<int>(k, cv::CC_STAT_HEIGHT));
        if (r.contains(cv::Point(U0, V0)) && area > bestArea) { best = k; bestArea = area; }
    }
    if (best < 0 || bestArea < 150 || bestArea > 2500) return false;
    cv::Mat body = labels == best;
    cv::Rect box = cv::boundingRect(body);
    if (box.x <= 1 || box.y <= 1 || box.x + box.width >= CANVAS_W - 1 || box.y + box.height >= CANVAS_H - 1) return false; // cut off
    cv::Mat alpha;
    cv::dilate(body, alpha, cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(7, 7)));
    alpha.convertTo(alpha, CV_32F, 1.0 / 255.0);
    cv::GaussianBlur(alpha, alpha, cv::Size(5, 5), 0);
    cv::Mat rel = diff / cv::max(bf, 20.0f);
    rel = rel.mul(alpha);
    out.px.resize((size_t)CANVAS_W * CANVAS_H);
    for (int v = 0; v < CANVAS_H; v++) for (int u = 0; u < CANVAS_W; u++)
        out.px[(size_t)v * CANVAS_W + u] = (int8_t)std::lround(std::max(-1.0f, std::min(1.0f, rel.at<float>(v, u))) * 127.0f);
    out.length = (float)box.width;
    return true;
}

int main(int argc, char** argv)
{
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc < 4) {
        printf("usage: fish_sprites <out.bin> <bouts.csv> <analysis_dir> [sprites_per_stratum=7] [prefix ...]\n"
               "  without prefixes every *_info.txt of analysis_dir is used; a prefix is the path of a recording without _info.txt\n");
        return 1;
    }
    const std::string outPath = argv[1], boutsPath = argv[2];
    const fs::path dir = argv[3];
    const int perStratum = argc > 4 ? atoi(argv[4]) : 7;
    std::mt19937 rng(12345);
    std::vector<Sprite> sprites;

    std::vector<fs::path> infos;
    if (argc > 5) {
        for (int k = 5; k < argc; k++) infos.push_back(fs::path(std::string(argv[k]) + "_info.txt"));
    }
    else {
        for (auto& e : fs::directory_iterator(dir)) if (e.path().filename().string().size() > 9 && e.path().string().rfind("_info.txt") == e.path().string().size() - 9) infos.push_back(e.path());
    }
    std::sort(infos.begin(), infos.end());
    for (const fs::path& infoPath : infos) {
        std::string prefix = infoPath.string().substr(0, infoPath.string().size() - 9);
        std::map<std::string, std::vector<std::string>> info;
        {
            std::ifstream in(infoPath);
            std::string line;
            while (std::getline(in, line)) {
                std::stringstream ss(line);
                std::string key, tok;
                ss >> key;
                while (ss >> tok) info[key].push_back(tok);
            }
        }
        if (!info.count("video") || !info.count("crop_offset")) continue;
        // the path may hold spaces; the first token of the line is not enough
        std::string videoPath;
        {
            std::ifstream in(infoPath);
            std::string line;
            while (std::getline(in, line)) if (line.rfind("video ", 0) == 0) videoPath = line.substr(6);
            while (!videoPath.empty() && (videoPath.back() == '\r' || videoPath.back() == '\n')) videoPath.pop_back();
        }
        double mm = info.count("mm_per_px") ? atof(info["mm_per_px"][0].c_str()) : MM_PER_PX_DEFAULT;
        int offX = atoi(info["crop_offset"][0].c_str()), offY = atoi(info["crop_offset"][1].c_str());
        Table T;
        cv::Mat bg = cv::imread(prefix + "_background.png", cv::IMREAD_GRAYSCALE);
        UfmfReader video;
        if (!T.load(prefix + "_frames.csv") || bg.empty() || !video.open(videoPath)) { printf("skip %s\n", prefix.c_str()); continue; }
        size_t N = T.rows.size();
        std::vector<double> sx(N, NAN), sy(N, NAN), t(N, NAN);
        for (size_t i = 0; i < N; i++) { sx[i] = T.num(i, "cx_px") - offX; sy[i] = T.num(i, "cy_px") - offY; t[i] = T.num(i, "t"); }
        // candidates per stratum: rest, slow, swimming, fast
        std::vector<size_t> strata[4];
        std::vector<double> speedOf(N, NAN);
        for (size_t i = 2; i + 2 < N; i++) {
            if (!std::isfinite(sx[i - 2]) || !std::isfinite(sx[i + 2]) || !std::isfinite(sx[i])) continue;
            double v = std::hypot(sx[i + 2] - sx[i - 2], sy[i + 2] - sy[i - 2]) * mm / (t[i + 2] - t[i - 2]);
            speedOf[i] = v;
            if (T.num(i, "found") != 1 || T.num(i, "body_ok") != 1 || T.num(i, "eyes_ok") != 1 || !(T.num(i, "lfish") > 0.4)) continue;
            if (!std::isfinite(T.num(i, "tail_angle_deg")) || !std::isfinite(T.num(i, "heading_deg"))) continue;
            if (std::abs(T.num(i, "x_mm")) > 190 || std::abs(T.num(i, "y_mm")) > 190) continue; // away from the walls
            int k = v < 4 ? 0 : v < 25 ? 1 : v < 60 ? 2 : 3;
            strata[k].push_back(i);
        }
        std::vector<size_t> chosen;
        for (int k = 0; k < 4; k++) {
            auto& c = strata[k];
            if (c.empty()) continue;
            std::sort(c.begin(), c.end(), [&](size_t a, size_t b) { return T.num(a, "tail_angle_deg") < T.num(b, "tail_angle_deg"); });
            int want = std::min<int>(perStratum, (int)c.size());
            for (int j = 0; j < want; j++) { // evenly over the tail angles, a little jitter
                size_t pos = (size_t)((j + 0.5) / want * c.size());
                size_t jit = std::uniform_int_distribution<size_t>(0, std::max<size_t>(1, c.size() / (2 * want)))(rng);
                chosen.push_back(c[std::min(c.size() - 1, pos + jit % std::max<size_t>(1, c.size() / want))]);
            }
        }
        std::sort(chosen.begin(), chosen.end());
        int kept = 0;
        for (size_t i : chosen) {
            Sprite sp;
            double theta = -T.num(i, "heading_deg") * PI / 180.0;
            bool ok = false;
            video.forEach([&](size_t, const cv::Mat& img) { ok = cutSprite(img, bg, sx[i], sy[i], theta, sp); }, i, i + 1);
            if (!ok) continue;
            sp.speed = (float)speedOf[i];
            sp.tail = (float)T.num(i, "tail_angle_deg");
            sprites.push_back(std::move(sp));
            kept++;
        }
        printf("%s: %d sprites of %zu chosen (%zu / %zu / %zu / %zu candidates)\n", prefix.c_str(), kept, chosen.size(),
               strata[0].size(), strata[1].size(), strata[2].size(), strata[3].size());
    }
    if (sprites.empty()) { printf("no sprites\n"); return 1; }

    // the bouts
    struct Bout { float duration, distance, peak, turn, ibi; };
    std::vector<Bout> bouts;
    Table B;
    if (!B.load(boutsPath)) { printf("cannot read %s\n", boutsPath.c_str()); return 1; }
    for (size_t r = 0; r < B.rows.size(); r++) {
        double d = B.num(r, "duration_ms"), dist = B.num(r, "distance_mm"), pk = B.num(r, "peak_speed_mm_s"), turn = B.num(r, "heading_change_deg"), ibi = B.num(r, "ibi_s");
        if (!(d > 60) || !std::isfinite(dist) || !std::isfinite(pk)) continue;
        bouts.push_back({(float)d, (float)dist, (float)pk, std::isfinite(turn) ? (float)turn : 0.0f, std::isfinite(ibi) ? (float)ibi : -1.0f});
    }

    std::ofstream out(outPath, std::ios::binary);
    out.write("FISHSPR1", 8);
    uint32_t n = (uint32_t)sprites.size();
    out.write((const char*)&n, 4);
    uint16_t dims[4] = {CANVAS_W, CANVAS_H, U0, V0};
    out.write((const char*)dims, 8);
    float mm = (float)MM_PER_PX_DEFAULT;
    out.write((const char*)&mm, 4);
    for (const Sprite& sp : sprites) {
        out.write((const char*)&sp.speed, 4);
        out.write((const char*)&sp.tail, 4);
        out.write((const char*)&sp.length, 4);
        out.write((const char*)sp.px.data(), sp.px.size());
    }
    uint32_t nb = (uint32_t)bouts.size();
    out.write((const char*)&nb, 4);
    for (const Bout& b : bouts) out.write((const char*)&b, sizeof b);
    printf("%zu sprites, %zu bouts -> %s (%.1f MB)\n", sprites.size(), bouts.size(), outPath.c_str(), (double)out.tellp() / 1e6);
    return 0;
}
