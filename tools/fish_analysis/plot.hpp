#pragma once
// Small static charts drawn with OpenCV: histograms, line traces, scatter tracks and
// heat maps, on a white surface with recessive axes. Colours follow a fixed
// categorical order (blue first) and a single-hue blue ramp for magnitudes.
#include <opencv2/opencv.hpp>
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace plot
{
    inline cv::Scalar hex(unsigned v) { return cv::Scalar(v & 0xff, (v >> 8) & 0xff, (v >> 16) & 0xff); }
    const cv::Scalar SURFACE = hex(0xffffff), INK = hex(0x191919), INK2 = hex(0x666666), GRID = hex(0xe6e6e6);
    const std::vector<cv::Scalar> SERIES = { hex(0x257de0), hex(0xf47230), hex(0x00b894), hex(0xf2a600),
                                             hex(0xee7fac), hex(0x008a17), hex(0x6a4ce2), hex(0xec4647) };
    // blue ramp, light to dark (steps 150 .. 700)
    const std::vector<unsigned> RAMP = { 0xb6d5f8, 0x9dc8f7, 0x84b9f3, 0x6aabf1, 0x519ced, 0x338ced, 0x257de0,
                                         0x2370cd, 0x1b64be, 0x1757ac, 0x0f4a96, 0x0e3d7e };
    inline cv::Scalar ramp(double f)
    {
        f = std::min(1.0, std::max(0.0, f));
        double x = f * (RAMP.size() - 1);
        size_t i = (size_t)x; double r = x - i;
        if (i + 1 >= RAMP.size()) return hex(RAMP.back());
        cv::Scalar a = hex(RAMP[i]), b = hex(RAMP[i + 1]);
        return a * (1 - r) + b * r;
    }

    inline void text(cv::Mat& m, const std::string& s, cv::Point p, double size = 0.42, cv::Scalar c = INK, int align = 0)
    {
        int base = 0;
        cv::Size sz = cv::getTextSize(s, cv::FONT_HERSHEY_SIMPLEX, size, 1, &base);
        if (align == 1) p.x -= sz.width / 2;
        if (align == 2) p.x -= sz.width;
        cv::putText(m, s, p, cv::FONT_HERSHEY_SIMPLEX, size, c, 1, cv::LINE_AA);
    }

    inline std::string num(double v)
    {
        char b[32];
        double a = std::abs(v);
        if (a >= 1e6 || (a > 0 && a < 0.01)) snprintf(b, sizeof b, "%.3g", v);
        else if (a >= 10 || v == std::floor(v)) snprintf(b, sizeof b, "%.0f", v);
        else snprintf(b, sizeof b, "%.2g", v);
        return b;
    }

    // "nice" tick values (steps of 1, 2, 5) between lo and hi
    inline std::vector<double> ticks(double lo, double hi, int n = 5)
    {
        std::vector<double> t;
        if (!(hi > lo)) return t;
        double raw = (hi - lo) / n, p = std::pow(10.0, std::floor(std::log10(raw)));
        double step = raw / p < 1.5 ? p : raw / p < 3.5 ? 2 * p : raw / p < 7.5 ? 5 * p : 10 * p;
        for (double v = std::ceil(lo / step) * step; v <= hi + 1e-9 * step; v += step) t.push_back(std::abs(v) < 1e-12 ? 0 : v);
        return t;
    }

    struct Frame
    {
        cv::Mat img;
        cv::Rect area; // plot area
        double x0, x1, y0, y1;
        bool logX = false;
        int px(double x) const
        {
            double f = logX ? (std::log10(x) - std::log10(x0)) / (std::log10(x1) - std::log10(x0)) : (x - x0) / (x1 - x0);
            return area.x + (int)std::lround(f * area.width);
        }
        int py(double y) const { return area.y + area.height - (int)std::lround((y - y0) / (y1 - y0) * area.height); }
    };

    inline Frame axes(const std::string& title, const std::string& xl, const std::string& yl,
                      double x0, double x1, double y0, double y1, bool logX = false, cv::Size size = cv::Size(560, 340))
    {
        Frame f;
        f.img = cv::Mat(size, CV_8UC3, SURFACE);
        f.area = cv::Rect(64, 40, size.width - 84, size.height - 94);
        f.x0 = x0; f.x1 = x1; f.y0 = y0; f.y1 = y1; f.logX = logX;
        text(f.img, title, cv::Point(12, 22), 0.52, INK);
        for (double t : ticks(y0, y1)) {
            int y = f.py(t);
            cv::line(f.img, cv::Point(f.area.x, y), cv::Point(f.area.x + f.area.width, y), GRID, 1);
            text(f.img, num(t), cv::Point(f.area.x - 6, y + 4), 0.38, INK2, 2);
        }
        std::vector<double> xt;
        if (logX) { for (double d = std::pow(10.0, std::ceil(std::log10(x0))); d <= x1 * 1.0001; d *= 10) xt.push_back(d); }
        else xt = ticks(x0, x1, 6);
        for (double t : xt) {
            int x = f.px(t);
            cv::line(f.img, cv::Point(x, f.area.y + f.area.height), cv::Point(x, f.area.y + f.area.height + 4), INK2, 1);
            text(f.img, num(t), cv::Point(x, f.area.y + f.area.height + 18), 0.38, INK2, 1);
        }
        cv::line(f.img, cv::Point(f.area.x, f.area.y + f.area.height), cv::Point(f.area.x + f.area.width, f.area.y + f.area.height), INK2, 1);
        text(f.img, xl, cv::Point(f.area.x + f.area.width / 2, size.height - 14), 0.42, INK2, 1);
        // y label, rotated
        int base = 0;
        cv::Size ts = cv::getTextSize(yl, cv::FONT_HERSHEY_SIMPLEX, 0.42, 1, &base);
        cv::Mat lab(ts.height + 8, ts.width + 4, CV_8UC3, SURFACE);
        cv::putText(lab, yl, cv::Point(2, ts.height + 2), cv::FONT_HERSHEY_SIMPLEX, 0.42, INK2, 1, cv::LINE_AA);
        cv::rotate(lab, lab, cv::ROTATE_90_COUNTERCLOCKWISE);
        int y = std::max(0, f.area.y + f.area.height / 2 - lab.rows / 2);
        if (y + lab.rows <= f.img.rows && lab.cols + 4 <= f.img.cols) lab.copyTo(f.img(cv::Rect(4, y, lab.cols, lab.rows)));
        return f;
    }

    // Histogram of values (counts as share in %); edges from lo to hi in n bins
    inline cv::Mat histogram(const std::vector<double>& v, double lo, double hi, int n, const std::string& title,
                             const std::string& xl, bool logX = false, const std::string& note = "")
    {
        std::vector<double> c(n, 0.0);
        size_t used = 0;
        for (double x : v) {
            if (!std::isfinite(x)) continue;
            double f = logX ? (std::log10(std::max(x, 1e-12)) - std::log10(lo)) / (std::log10(hi) - std::log10(lo)) : (x - lo) / (hi - lo);
            int k = (int)std::floor(f * n);
            if (k < 0 || k >= n) continue;
            c[k]++; used++;
        }
        double mx = 0;
        for (double& x : c) { x = used ? 100.0 * x / used : 0; mx = std::max(mx, x); }
        Frame f = axes(title, xl, "% of values", lo, hi, 0, mx > 0 ? mx * 1.1 : 1, logX);
        for (int k = 0; k < n; k++) {
            double a = logX ? lo * std::pow(hi / lo, (double)k / n) : lo + (hi - lo) * k / n;
            double b = logX ? lo * std::pow(hi / lo, (double)(k + 1) / n) : lo + (hi - lo) * (k + 1) / n;
            int xa = f.px(a) + 1, xb = f.px(b) - 1, y = f.py(c[k]), yb = f.py(0);
            if (xb > xa && y < yb) cv::rectangle(f.img, cv::Rect(xa, y, xb - xa, yb - y), SERIES[0], cv::FILLED);
        }
        char b[96]; snprintf(b, sizeof b, "n = %zu", used);
        text(f.img, note.empty() ? b : std::string(b) + ", " + note, cv::Point(f.area.x + f.area.width, f.area.y - 6), 0.38, INK2, 2);
        return f.img;
    }

    // One or more line series over a shared x; names for a legend if more than one
    inline cv::Mat lines(const std::vector<std::vector<cv::Point2d>>& s, const std::vector<std::string>& names,
                         const std::string& title, const std::string& xl, const std::string& yl, double y0 = NAN, double y1 = NAN,
                         cv::Size size = cv::Size(860, 300))
    {
        double x0 = 1e300, x1 = -1e300, lo = 1e300, hi = -1e300;
        for (auto& l : s) for (auto& p : l) if (std::isfinite(p.y)) { x0 = std::min(x0, p.x); x1 = std::max(x1, p.x); lo = std::min(lo, p.y); hi = std::max(hi, p.y); }
        if (!(x1 > x0)) { x0 = 0; x1 = 1; }
        if (std::isnan(y0)) y0 = lo; if (std::isnan(y1)) y1 = hi;
        if (!(y1 > y0)) { y0 -= 1; y1 += 1; }
        Frame f = axes(title, xl, yl, x0, x1, y0, y1, false, size);
        for (size_t k = 0; k < s.size(); k++) {
            cv::Point prev(-1, -1);
            for (auto& p : s[k]) {
                if (!std::isfinite(p.y)) { prev = cv::Point(-1, -1); continue; }
                double yv = std::min(y1, std::max(y0, p.y));
                cv::Point q(f.px(p.x), f.py(yv));
                if (prev.x >= 0) cv::line(f.img, prev, q, SERIES[k % SERIES.size()], 1, cv::LINE_AA);
                prev = q;
            }
        }
        if (s.size() > 1) {
            int x = f.area.x + 8;
            for (size_t k = 0; k < s.size() && k < names.size(); k++) {
                cv::rectangle(f.img, cv::Rect(x, f.area.y - 16, 10, 10), SERIES[k % SERIES.size()], cv::FILLED);
                text(f.img, names[k], cv::Point(x + 14, f.area.y - 7), 0.38, INK2);
                x += 22 + 8 * (int)names[k].size();
            }
        }
        return f.img;
    }

    // Grid of images, each padded to the largest
    inline cv::Mat grid(const std::vector<cv::Mat>& tiles, int cols)
    {
        if (tiles.empty()) return cv::Mat();
        int w = 0, h = 0;
        for (auto& t : tiles) { w = std::max(w, t.cols); h = std::max(h, t.rows); }
        int rows = ((int)tiles.size() + cols - 1) / cols;
        cv::Mat out(rows * h, cols * w, CV_8UC3, SURFACE);
        for (size_t k = 0; k < tiles.size(); k++) tiles[k].copyTo(out(cv::Rect((int)(k % cols) * w, (int)(k / cols) * h, tiles[k].cols, tiles[k].rows)));
        return out;
    }
}
