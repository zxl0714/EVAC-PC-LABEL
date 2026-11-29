#include "community/client.h"
#include <cstdio>
#include <exception>
#include <string_view>

int main(int argc, char** argv) {
    using namespace kt::community;
    try {
        if (argc == 2) return ClientSelfTest(argv[1]) ? 0 : 1;
        if (argc == 5 && std::string_view(argv[1]) == "scores")
            return ClientSmoke(argv[2], argv[3], argv[4]) ? 0 : 1;
        if (argc == 5 && std::string_view(argv[1]) == "replays")
            return ClientReplayEnvelopeSmoke(argv[2], argv[3], argv[4]) ? 0 : 1;
        if (argc == 4 && std::string_view(argv[1]) == "cancel")
            return ClientCancelSmoke(argv[2], argv[3]) ? 0 : 1;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
    }
    return 1;
}
