#include "extract.h"
#include <windows.h>
#include <chrono>
#include <fstream>
#include <thread>
#include <iostream>

// Exercises cancellation and destination races through the public core API.
int wmain(int argc, wchar_t** argv) {
  if (argc != 4) return 2;
  std::atomic_bool cancel{false};
  const xboxextract::Options options{argv[2], argv[3]};
  const std::wstring mode = argv[1];
  bool triggered = false;
  std::jthread reader;
  try {
    xboxextract::Extract(options, [&](const xboxextract::Progress& progress) {
      if (triggered || progress.done == 0) return;
      triggered = true;
      if (mode == L"cancel") cancel = true;
      else if (mode == L"destination-race") {
        std::filesystem::create_directory(options.output);
        std::ofstream(options.output / "keep.txt") << "existing data";
      } else if (mode == L"temporary-reader") {
        for (const auto& entry : std::filesystem::directory_iterator(options.output.parent_path())) {
          if (!entry.path().filename().wstring().starts_with(L".xbox360-extract-")) continue;
          HANDLE handle = CreateFileW(entry.path().c_str(), FILE_READ_ATTRIBUTES,
              FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
          if (handle == INVALID_HANDLE_VALUE) throw std::runtime_error("Could not hold staging directory");
          reader = std::jthread([handle] {
            std::this_thread::sleep_for(std::chrono::milliseconds(240));
            CloseHandle(handle);
          });
          break;
        }
        if (!reader.joinable()) throw std::runtime_error("Staging directory missing during extraction");
      } else throw std::runtime_error("Unknown test mode");
    }, cancel);
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return triggered && (mode == L"cancel" || mode == L"destination-race") ? 0 : 3;
  }
  return mode == L"temporary-reader" && reader.joinable() ? 0 : 4;
}
