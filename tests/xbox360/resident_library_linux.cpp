#include <rex/platform/dynlib.h>
#include <iostream>

int main(int argc, char** argv) {
    if (argc != 2) return 1;
    rex::platform::DynamicLibrary owner, probe;
    if (probe.LoadIfPresent(argv[1])) {
        std::cerr << "An installed library was activated by the probe\n";
        return 2;
    }
    if (!owner.Load(argv[1]) || !probe.LoadIfPresent(argv[1])) return 3;
    owner.Close();
    if (!probe.LoadIfPresent(argv[1])) return 4;
    auto fn = probe.GetSymbol<int (*)()>("EvacProbe");
    if (!fn || fn() != 69) return 5;
    probe.Close();
    if (probe.LoadIfPresent(argv[1])) {
        std::cerr << "Probe leaked a reference\n";
        return 6;
    }
    return 0;
}
