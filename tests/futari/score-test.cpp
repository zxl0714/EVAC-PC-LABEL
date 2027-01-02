#include "score/score.h"
#include "training/floor.h"
#include <iostream>
#include <sstream>
#include <stdexcept>

using namespace futari::score;

static void check(bool value, const char* failure) {
    if (!value) throw std::runtime_error(failure);
}

int main() {
    using futari::training::total;
    for (unsigned type = 0; type < 5; ++type)
        for (unsigned mode = 0; mode < 3; ++mode) {
            const bool applies = type == 2 && mode == 0;
            for (unsigned level = 0; level <= 10; ++level) {
                const unsigned limit = level * 100000;
                for (unsigned value : {0u, limit - 1, limit, limit + 1, 999999u}) {
                    const bool clamp = applies && level > 0 && level < 10 && value < limit;
                    check(total(level, type, mode, value) == (clamp ? limit : value),
                          "training floor scope and threshold");
                }
            }
        }
    Run run;
    auto native = run.add(0, originalLimit - 10, 10);
    check(native == originalLimit && run.total(0, native) == native, "at cap");
    native = run.add(0, native, 1);
    check(native == originalLimit && run.total(0, native) == 4'000'000'000ull, "past cap");
    native = run.add(0, native, 294'967'296);
    check(run.total(0, native) == (1ull << 32), "32-bit rollover");
    native = run.add(0, native, 940'001'541);
    check(run.total(0, native) == 5'234'968'837ull, "late Ultra score");
    check(run.add(1, 3'900'000'000u, 600'000'000) == originalLimit, "single large award");
    check(run.total(1, native) == 4'500'000'000ull && run.best == run.total(0, native), "2P and high");
    run.reset(0);
    check(run.total(0, native) == originalLimit && run.total(1, native) == 4'500'000'000ull, "reset");
    check(run.add(1, 0, 50) == 50 && run.total(1, native) == native, "native reset");
    for (int i = 0; i < 3; ++i) native = run.add(0, native, 3'000'000'000u);
    check(run.total(0, native) == displayLimit, "ten digits");

    Rankings ranks;
    for (unsigned i = 0; i < 6; ++i) ranks.insert(10, 4'000'000'000ull + i);
    ranks.insert(25, 5'234'968'837ull);
    ranks.insert(0, 4'100'000'000ull);
    check(ranks.get(0, native) == native && ranks.get(15, native) == native, "Ultra only");
    check(ranks.get(10, native) == 4'000'000'005ull && ranks.get(14, native) == 4'000'000'001ull,
          "top five shift");
    ranks.insert(12, 4'000'000'004ull);
    check(ranks.get(11, native) == 4'000'000'004ull && ranks.get(12, native) == 4'000'000'004ull &&
          ranks.get(13, native) == 4'000'000'003ull && ranks.get(14, native) == 4'000'000'002ull,
          "middle insertion keeps the earlier tie");
    Rankings::Keys keys{};
    keys[10] = 1;
    keys[25] = 2;
    std::stringstream file;
    ranks.write(file, keys);
    keys[10] = 3;
    Rankings restored;
    restored.read(file, keys);
    check(restored.get(25, native) == 5'234'968'837ull, "Palm restore");
    check(restored.get(10, native) == native && restored.get(25, 7) == 7, "replaced save");
    std::istringstream bad("100 1 5000000000\n25 2 10000000000\ninvalid");
    restored.read(bad, keys);
    check(restored.get(25, native) == native, "invalid metadata");
    std::cout << "Ultra extended scores and local rankings passed\n";
}
