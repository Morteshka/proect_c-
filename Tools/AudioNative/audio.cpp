#include "audio.h"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <complex>
#include <iostream>
#include <memory>
#include <numbers>
#include <stdexcept>

// Stable libsndfile C ABI. The UE Win64 distribution includes its DLL and
// import library, but does not ship the public header.
extern "C" {
struct SNDFILE;
struct SF_INFO {
    long long frames;
    int samplerate, channels, format, sections, seekable;
};
SNDFILE* sf_wchar_open(const wchar_t*, int, SF_INFO*);
int sf_close(SNDFILE*);
long long sf_readf_double(SNDFILE*, double*, long long);
long long sf_readf_short(SNDFILE*, short*, long long);
long long sf_writef_short(SNDFILE*, const short*, long long);
const char* sf_strerror(SNDFILE*);
}

namespace audio {
using Handle = std::unique_ptr<SNDFILE, decltype(&sf_close)>;
constexpr double pi = std::numbers::pi;
int frames(double seconds, int hz) { return int(std::nearbyint(seconds * hz)); }

Recording read(const fs::path& path, bool pcm16) {
    SF_INFO info{};
    Handle file(sf_wchar_open(path.c_str(), 0x10, &info), sf_close);
    if (!file || info.frames < 2 || info.channels < 1)
        throw std::runtime_error(path.string() + ": " + sf_strerror(file.get()));
    Samples out(size_t(info.frames), 0.);
    if (pcm16) {
        if (info.channels != 1 || (info.format & 0xffff) != 2)
            throw std::runtime_error(path.string() + ": expected mono PCM16");
        std::vector<short> raw(out.size());
        if (sf_readf_short(file.get(), raw.data(), info.frames) != info.frames)
            throw std::runtime_error("Short PCM read: " + path.string());
        std::copy(raw.begin(), raw.end(), out.begin());
    } else {
        Samples interleaved(out.size() * info.channels);
        if (sf_readf_double(file.get(), interleaved.data(), info.frames) != info.frames)
            throw std::runtime_error("Short audio read: " + path.string());
        for (size_t i = 0; i < out.size(); ++i) {
            for (int ch = 0; ch < info.channels; ++ch) {
                const double value = interleaved[i * info.channels + ch];
                if (!std::isfinite(value))
                    throw std::runtime_error(path.string() + ": non-finite audio at frame " + std::to_string(i) +
                                             ", channel " + std::to_string(ch));
                out[i] += value;
            }
            out[i] /= info.channels;
        }
    }
    return {info.samplerate, std::move(out)};
}

void save(const fs::path& path, int hz, const Samples& samples, Encoding mode) {
    fs::create_directories(path.parent_path());
    auto temporary = path;
    temporary += std::wstring(L".") + std::to_wstring(GetCurrentProcessId()) + L".tmp";
    struct PendingFile {
        fs::path path;
        ~PendingFile() {
            std::error_code error;
            fs::remove(path, error);
        }
    } pending{temporary};
    SF_INFO info{};
    info.samplerate = hz;
    info.channels = 1;
    info.format = 0x010002;
    Handle file(sf_wchar_open(temporary.c_str(), 0x20, &info), sf_close);
    if (!file)
        throw std::runtime_error("Cannot open output: " + path.string());
    std::vector<short> pcm(samples.size());
    for (size_t i = 0; i < pcm.size(); ++i) {
        if (!std::isfinite(samples[i]))
            throw std::runtime_error(path.string() + ": non-finite mix at frame " + std::to_string(i));
        // The reference's normalized clipped conversion first rounds to signed
        // 32-bit PCM, then takes the high 16 bits (including for negative PCM).
        double value = mode == Encoding::FloorNormalized
                           ? std::floor(std::nearbyint(samples[i] * 2147483648.) / 65536.)
                           : std::nearbyint(samples[i]);
        pcm[i] = short(std::clamp(value, mode == Encoding::RoundPcm ? -32767. : -32768., 32767.));
    }
    const auto written = sf_writef_short(file.get(), pcm.data(), pcm.size());
    if (written != static_cast<long long>(samples.size()) || sf_close(file.release()) != 0)
        throw std::runtime_error("Failed writing: " + path.string());
    if (!MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        throw std::system_error(GetLastError(), std::system_category(), "Could not publish " + path.string());
    std::cout << path.filename().string() << " " << samples.size() << " frames, " << hz << " Hz\n";
}

double peak(const Samples& x) {
    double p = 0.;
    for (double v : x)
        p = std::max(p, std::abs(v));
    if (!(p > 0))
        throw std::runtime_error("Empty or silent recording");
    return p;
}
Samples resample(const Samples& x, double step) {
    Samples result(size_t(std::ceil((x.size() - 1) / step)));
    for (size_t i = 0; i < result.size(); ++i) {
        double t = i * step;
        size_t n = std::min(size_t(t), x.size() - 2);
        result[i] = x[n] + (t - n) * (x[n + 1] - x[n]);
    }
    return result;
}

// Direct Form II transposed, zero initial state, matching scipy.signal.sosfilt.
static void section(Samples& x, double b0, double b1, double b2, double a1, double a2) {
    double d1 = 0, d2 = 0;
    for (double& v : x) {
        const double y = b0 * v + d1;
        d1 = b1 * v - a1 * y + d2;
        d2 = b2 * v - a2 * y;
        v = y;
    }
}
using Pole = std::complex<double>;
static Pole digital(Pole s) { return (1. + s) / (1. - s); }
void bandpass(Samples& x, int hz, double low, double high) {
    const double l = std::tan(pi * low / hz), h = std::tan(pi * high / hz);
    const Pole p = std::polar(1., 3 * pi / 4) * (h - l) / 2.;
    const Pole delta = std::sqrt(p * p - l * h);
    Pole a = digital(p + delta), b = digital(p - delta);
    if (std::abs(a) > std::abs(b))
        std::swap(a, b);
    const double gain = std::pow(h - l, 2) / std::norm((1. - p - delta) * (1. - p + delta));
    section(x, gain, 2 * gain, gain, -2 * a.real(), std::norm(a));
    section(x, 1, -2, 1, -2 * b.real(), std::norm(b));
}
void lowpass3(Samples& x, int hz, double cutoff) {
    const double w = std::tan(pi * cutoff / hz);
    const Pole p = std::polar(w, 2 * pi / 3), pair = digital(p);
    const double real = (1 - w) / (1 + w), gain = w * w * w / ((1 + w) * std::norm(1. - p));
    section(x, gain, 2 * gain, gain, -real, 0);
    section(x, 1, 1, 0, -2 * pair.real(), std::norm(pair));
}
} // namespace audio
