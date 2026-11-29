#include "storage/save_store.h"
#include <array>
#include <cstdlib>
#include <iostream>
#include <sys/wait.h>
#include <unistd.h>

namespace fs = std::filesystem;
using kt::save::Store;

namespace {
void Require(bool okay, const char* message) { if (!okay) throw std::runtime_error(message); }

void Save(Store& store, unsigned char value) {
    bool created{};
    auto slot = store.MountSlot("SlotA", true, true, false, 96, created);
    auto file = store.Open(slot, "data.bin", {.write=true, .create=true, .truncate=true});
    std::uint64_t end{};
    std::byte byte{value};
    Require(file->WriteAt(0, {&byte, 1}, end) == 1 && end == 1, "Save write failed");
    file.reset();
    store.SetParams(slot, {"Save", "", "", value});
    store.Unmount(slot);
}

void Verify(Store& store, unsigned char expected) {
    bool created{};
    auto slot = store.MountSlot("slota", false, false, false, 0, created);
    auto file = store.Open(slot, "data.bin", {.read=true});
    std::byte byte{};
    Require(!created && file->ReadAt(0, {&byte, 1}) == 1 && byte == std::byte{expected} &&
            store.Describe(slot).params.user == expected, "Recovered metadata and payload do not match");
    file.reset();
    store.Unmount(slot);
}

void InterruptedCommit(const fs::path& root, std::string_view checkpoint, unsigned char expected) {
    Store::CreateRoot(root);
    { Store store(root); Save(store, 1); }
    const auto pid = fork();
    if (pid < 0) throw std::runtime_error("Cannot start save writer");
    if (!pid) {
        try {
            Store writer(root, [&](std::string_view stage) { if (stage == checkpoint) _exit(41); });
            Save(writer, 2);
        } catch (...) { _exit(42); }
        _exit(43);
    }
    int status{};
    Require(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 41,
            "Writer did not reach the selected checkpoint");
    Store recovered(root);
    Verify(recovered, expected);
}

void ExclusiveMount(const fs::path& root) {
    Store::CreateRoot(root);
    Store writer(root), other(root);
    bool created{};
    auto first = writer.MountSlot("Shared", true, true, true, 96, created);
    bool busy = false;
    try { other.MountSlot("shared", true, true, false, 96, created); }
    catch (const kt::save::Failure& failure) { busy = failure.error == kt::save::Error::Busy; }
    Require(busy, "Two stores acquired the same slot");
    writer.Unmount(first);
    auto next = other.MountSlot("SHARED", false, false, false, 0, created);
    Require(!created && next->Name() == "Shared", "Could not mount the committed slot from a second store");
    other.Unmount(next);
}
}

int main() {
    auto pattern = (fs::temp_directory_path() / "evac-ps4-save-XXXXXX").string();
    if (!mkdtemp(pattern.data())) return 1;
    try {
        const fs::path root(pattern);
        InterruptedCommit(root / "unprepared", "commit_file_flush", 1);
        InterruptedCommit(root / "ready", "ready", 2);
        InterruptedCommit(root / "moved", "previous_moved", 2);
        InterruptedCommit(root / "published", "published", 2);
        ExclusiveMount(root / "lease");
        fs::remove_all(root);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << " (fixture " << pattern << ")\n";
        return 1;
    }
}
