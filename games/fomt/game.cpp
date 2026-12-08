#include <nx/game.h>

namespace nx {

const game::Info game::kInfo = {
    "fomt",
    "Story of Seasons: Friends of Mineral Town",
    0x0100ED400EEC2000ull,
    "io.github.fomt.recomp",
    "private/fomt",
    0,
    "9587AA1DA8220111"
};

// FoMT-specific startup hooks. Keep them empty until game-specific patches are needed.
void game::after_init() {}
void game::renderer_start() {}
void game::first_frame() {}

} // namespace nx
