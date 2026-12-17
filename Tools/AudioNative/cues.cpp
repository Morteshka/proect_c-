#include "audio.h"
#include <windows.h>
#include <wincrypt.h>
#include <bcrypt.h>
#include <rapidjson/document.h>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <numbers>
#include <sstream>
#include <stdexcept>

namespace audio {
namespace {
constexpr double pi = std::numbers::pi;
const fs::path charDir = L"Tools/CharGen";
const fs::path sfx = charDir / "sfx";
const fs::path kenney = charDir / "wardrobe_foley/kenney_rpg_audio";

struct Session {
    fs::path root, dest;
    void output(const fs::path& path, const Samples& pcm, Encoding mode = Encoding::FloorNormalized,
                int hz = rate) const {
        save(dest / path, hz, pcm, mode);
    }
};

double fade(double t, double last, double attack, double release) {
    return std::clamp(std::min(t / attack, (last - t) / release), 0., 1.);
}
void wardrobeLayer(const Session& s, Samples& mix, const fs::path& path, double start, double speed,
                   double low, double high, double gain, double attack, double release) {
    auto [hz, mono] = read(s.root / path);
    auto take = resample(mono, hz * speed / rate);
    bandpass(take, rate, low, high);
    const int first = frames(start);
    take.resize(std::min(take.size(), mix.size() - first));
    const double last = double(take.size() - 1) / rate;
    const double p = peak(take);
    for (size_t i = 0; i < take.size(); ++i)
        mix[first + i] += take[i] * fade(double(i) / rate, last, attack, release) * gain / p;
}
void wardrobe(const Session& s) {
    // Rubberduck wood recordings; Kenney RPG Audio creaks and cloth (CC0).
    Samples drag(frames(2.2)), cloth(frames(4.8));
    wardrobeLayer(s, drag, charDir / "sfx_s65/S_LidCreak.wav", .015, .53, 58, 1300, .39, .13, .22);
    wardrobeLayer(s, drag, kenney / "creak2.ogg", .16, .64, 82, 1760, .23, .11, .13);
    wardrobeLayer(s, drag, kenney / "creak1.ogg", 1.12, .70, 65, 1500, .17, .08, .11);
    wardrobeLayer(s, drag, charDir / "sfx_s65/S_LidThud.wav", 2.015, .91, 56, 410, .10, .012, .075);
    struct Shift {
        double progress;
        const char* sample;
        double speed, gain;
    };
    const Shift shifts[] = {{.080, "cloth4", .85, .09}, {.225, "cloth1", 1.08, .16},
                            {.415, "cloth3", .86, .14}, {.59, "cloth2", .97, .15},
                            {.765, "cloth1", .92, .12}, {.89, "cloth4", 1.03, .09}};
    for (const Shift& step : shifts) {
        const double phase = .5 - std::sin(std::asin(1 - 2 * step.progress) / 3);
        wardrobeLayer(s, cloth, kenney / (std::string(step.sample) + ".ogg"), phase * 4.8, step.speed, 130,
                      3400, step.gain, .030, .085);
    }
    s.output(sfx / "S_WardrobeDrag.wav", drag);
    s.output(sfx / "S_CrackCloth.wav", cloth);
}
void bed(const Session& s) {
    Samples mix(frames(1.56));
    auto contact = [&](const char* file, double start, double cutIn, double cutOut, double speed, double low,
                       double high, double gain) {
        auto [hz, mono] = read(s.root / kenney / file);
        const int begin = frames(cutIn, hz), end = std::min(int(mono.size()), frames(cutOut, hz));
        if (end - begin < 2)
            throw std::runtime_error(std::string(file) + ": recording ends before bed contact");
        Samples cut(mono.begin() + begin, mono.begin() + end);
        auto take = resample(cut, speed * hz / rate);
        bandpass(take, rate, low, high);
        const double last = double(take.size() - 1) / rate;
        for (size_t i = 0; i < take.size(); ++i)
            take[i] *= fade(double(i) / rate, last, .035, .09);
        const double scale = gain / peak(take);
        for (size_t i = 0; i < take.size(); ++i)
            mix.at(frames(start) + i) += take[i] * scale;
    };
    contact("cloth4.ogg", .06, .015, .35, .78, 105, 3500, .28);
    contact("creak1.ogg", .36, .12, .55, .82, 95, 1400, .12);
    contact("cloth1.ogg", .71, .045, .55, .70, 105, 2900, .22);
    s.output(sfx / "S_BedWakeCloth.wav", mix);
}
Samples read44(const fs::path& path) {
    auto [hz, pcm] = read(path, true);
    if (hz != rate)
        throw std::runtime_error(path.string() + ": expected 44.1 kHz");
    return pcm;
}
void shield(const Session& s) {
    Samples mix(frames(.51));
    auto impact = [&](const char* file, double duration, double cutoff, double start, double gain) {
        auto pcm = read44(s.root / charDir / file);
        for (double& v : pcm)
            v /= 32768.;
        const double threshold = .06 * peak(pcm);
        int onset =
            int(std::find_if(pcm.begin(), pcm.end(), [&](double v) { return std::abs(v) > threshold; }) -
                pcm.begin());
        onset = std::max(0, onset - int(.002 * rate));
        Samples layer(pcm.begin() + onset, pcm.begin() + std::min(int(pcm.size()), onset + frames(duration)));
        const double alpha = 1 - std::exp(-2 * pi * cutoff / rate);
        double previous = 0;
        for (size_t i = 0; i < layer.size(); ++i) {
            previous += alpha * (layer[i] - previous);
            layer[i] = previous * std::min({1., i / (.0015 * rate), (layer.size() - 1 - i) / (.045 * rate)});
        }
        gain /= peak(layer);
        for (size_t i = 0; i < layer.size(); ++i)
            mix.at(frames(start) + i) += layer[i] * gain;
    };
    impact("sfx_s111/S_Blunt1_0.wav", .46, 2500, 0, .83);
    impact("sfx_s65/S_ShieldTap.wav", .22, 3700, .009, .25);
    impact("sfx_s111/S_Shove_0.wav", .34, 1700, .032, .15);
    const double scale = 32767 * .79 / peak(mix);
    for (double& v : mix)
        v *= scale;
    s.output(sfx / "S_ShieldBodyImpact.wav", mix, Encoding::RoundPcm);
}
void fire(const Session& s) {
    const fs::path folder = "RawAssets/Audio";
    auto [hz, pcm] = read(s.root / folder / "CitadelFire_WorkWithSounds.ogg");
    auto cue = [&](const char* name, double start, double seconds, double high) {
        const int end = frames(start + seconds, hz);
        if (end > int(pcm.size()))
            throw std::runtime_error(std::string(name) + ": original fire recording too short");
        Samples clip(pcm.begin() + frames(start, hz), pcm.begin() + end);
        bandpass(clip, hz, 70, high);
        const double gain = .64 / std::max(.01, peak(clip));
        for (double& v : clip)
            v *= gain;
        const int attack = frames(.36, hz), release = frames(.85, hz);
        for (int i = 0; i < attack; ++i)
            clip[i] *= std::pow(std::sin(i * (pi / 2 / (attack - 1))), 2);
        for (int i = 0; i < release; ++i)
            clip[clip.size() - release + i] *= std::pow(std::cos(i * (pi / 2 / (release - 1))), 2);
        s.output(folder / name, clip, Encoding::FloorNormalized, hz);
    };
    cue("S_CitadelFireFirst.wav", 5.1, 5.6, 4800);
    cue("S_CitadelFireReturn.wav", 25., 13., 6400);
}
std::string bytes(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in)
        throw std::runtime_error("Missing " + path.string());
    return {std::istreambuf_iterator<char>(in), {}};
}
struct VoiceLine {
    std::string speaker, text;
};
VoiceLine voiceLine(const fs::path& path, const char* id) {
    const std::string input = bytes(path);
    rapidjson::Document doc;
    doc.Parse(input.c_str());
    if (doc.IsArray())
        for (const auto& row : doc.GetArray()) {
            if (row.IsObject() && row.HasMember("id") && row["id"].IsString() &&
                std::string(row["id"].GetString()) == id && row.HasMember("speaker") &&
                row["speaker"].IsString() && row.HasMember("text") && row["text"].IsString())
                return {row["speaker"].GetString(), row["text"].GetString()};
        }
    throw std::runtime_error("Missing or invalid voice entry " + std::string(id));
}
std::string md5(const std::string& data) {
    BYTE digest[16];
    DWORD len = sizeof(digest);
    if (!CryptHashCertificate2(BCRYPT_MD5_ALGORITHM, 0, nullptr, reinterpret_cast<const BYTE*>(data.data()),
                               DWORD(data.size()), digest, &len))
        throw std::runtime_error("MD5 failed");
    std::ostringstream out;
    out << std::setfill('0') << std::hex;
    for (auto b : digest)
        out << std::setw(2) << int(b);
    return out.str();
}
void farewell(const Session& s) {
    const fs::path archive = s.root / "Tools/Pending/s117e/x";
    auto original = voiceLine(archive / "story/ch1a.voices.json", "V_ch1a_45");
    auto current = voiceLine(s.root / "Story/ch1a.voices.json", "V_ch1a_45_take3");
    auto split = original.text.find(". ");
    if (original.speaker != "mom" || current.speaker != "mom" || split == std::string::npos ||
        original.text.substr(split + 2) != current.text)
        throw std::runtime_error("Mother's recorded dialogue no longer matches");
    for (std::string id : {"V_ch1a_37", "V_ch1a_40", "V_ch1a_42"}) {
        const auto hash = md5(bytes(archive / "story_voice" / (id + ".wav")));
        if (bytes(s.root / "Content/TunnelWar/Audio/Voice" / (id + ".uasset")).find(hash) ==
            std::string::npos)
            throw std::runtime_error("Mother voice source fingerprint mismatch: " + id);
    }
    auto [hz, pcm] = read(archive / "story_voice/V_ch1a_45.wav", true);
    const int cut = frames(2.43, hz), ramp = frames(.015, hz);
    if (cut + std::max(ramp, 100) >= int(pcm.size()))
        throw std::runtime_error("Short farewell recording");
    for (int i = cut - 100; i < cut + 100; ++i)
        if (std::abs(pcm[i]) >= 1000)
            throw std::runtime_error("Farewell cut outside original pause");
    Samples clip(pcm.begin() + cut, pcm.end());
    for (int i = 0; i < ramp; ++i)
        clip[i] = std::nearbyint(clip[i] * (i * (1. / (ramp - 1))));
    s.output("Tools/Story/voice/V_ch1a_45_take3.wav", clip, Encoding::RoundPcm, hz);
}
void mine(const Session& s) {
    farewell(s);
    Samples mix(frames(5.4));
    auto layer = [&](const char* file, double delay, double gain, double cutoff) {
        Samples pcm = read44(s.root / charDir / file);
        lowpass3(pcm, rate, cutoff);
        gain /= peak(pcm);
        const size_t start = frames(delay), count = std::min(pcm.size(), mix.size() - start);
        for (size_t i = 0; i < count; ++i)
            mix[start + i] += pcm[i] * gain;
    };
    layer("sfx_s99/S_Explosion_far_0.wav", 0, .77, 850);
    layer("sfx_s98/S_Debris0.wav", .95, .45, 1250);
    layer("sfx_s98/S_AmbPebbles0.wav", 1.85, .22, 1650);
    layer("sfx_s98/S_AmbPebbles0.wav", 2.19, .085, 720);
    for (int i = 0; i < rate / 4; ++i)
        mix[mix.size() - rate / 4 + i] *= 1. - double(i) / (rate / 4 - 1);
    const auto last = std::find_if(mix.rbegin(), mix.rend(), [](double v) { return std::abs(v) > .0003; });
    if (last == mix.rend())
        throw std::runtime_error("Silent mine recording");
    mix.resize(std::min(mix.size(), size_t(last.base() - mix.begin() - 1) + rate / 10));
    const double gain = .80 * 32767 / peak(mix);
    for (double& v : mix)
        v *= gain;
    s.output(sfx / "S_DistantMineFall.wav", mix, Encoding::RoundPcm);
}
} // namespace
void render(const std::string& cue, const fs::path& root, const fs::path& dest) {
    const Session s{root, dest};
    if (cue == "bed_wake_foley")
        bed(s);
    else if (cue == "shield_foley")
        shield(s);
    else if (cue == "wardrobe_foley")
        wardrobe(s);
    else if (cue == "mine_audio")
        mine(s);
    else if (cue == "citadel_fire_audio")
        fire(s);
    else
        throw std::runtime_error("Unknown cue: " + cue);
}
} // namespace audio
