#include "game.hpp"
#include <switch.h>

extern "C" void userAppInit() {
    socketInitializeDefault();
}

extern "C" void userAppExit() {
    socketExit();
}

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;

    ss::Game game;
    if (!game.init()) {
        return 1;
    }

    u64 prevTicks = armGetSystemTick();
    const double tickFreq = static_cast<double>(armGetSystemTickFreq());

    while (appletMainLoop()) {
        u64 nowTicks = armGetSystemTick();
        float dt = static_cast<float>(static_cast<double>(nowTicks - prevTicks) / tickFreq);
        prevTicks = nowTicks;

        if (!game.tick(dt)) {
            break;
        }
    }

    game.shutdown();
    return 0;
}
