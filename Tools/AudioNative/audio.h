#pragma once
#include <filesystem>
#include <string>
#include <vector>

namespace audio {
namespace fs = std::filesystem;
using Samples = std::vector<double>;
inline constexpr int rate = 44100;
struct Recording {
    int hz;
    Samples mono;
};
enum class Encoding { FloorNormalized, RoundPcm };
int frames(double seconds, int hz = rate);
Recording read(const fs::path& path, bool pcm16 = false);
void save(const fs::path& path, int hz, const Samples& samples, Encoding mode);
double peak(const Samples& x);
Samples resample(const Samples& x, double step);
void bandpass(Samples& x, int hz, double low, double high);
void lowpass3(Samples& x, int hz, double cutoff);
void render(const std::string& cue, const fs::path& root, const fs::path& dest);
} // namespace audio
