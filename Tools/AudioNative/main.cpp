#include "audio.h"
#include <iostream>
#include <stdexcept>
int wmain(int argc, wchar_t** argv) {
    try {
        if (argc < 3 || argc > 4) {
            std::cerr << "Usage: tw-audio "
                         "<bed_wake_foley|wardrobe_foley|shield_foley|mine_audio|citadel_fire_audio|all> "
                         "PROJECT_ROOT [OUTPUT_ROOT]\n";
            return 2;
        }
        const std::string cue = std::filesystem::path(argv[1]).string();
        const auto root = std::filesystem::absolute(argv[2]);
        const auto dest = argc == 4 ? std::filesystem::absolute(argv[3]) : root;
        if (cue == "all") {
            for (const char* name :
                 {"bed_wake_foley", "wardrobe_foley", "shield_foley", "mine_audio", "citadel_fire_audio"})
                audio::render(name, root, dest);
        } else
            audio::render(cue, root, dest);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
}
