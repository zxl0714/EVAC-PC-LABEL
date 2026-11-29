#pragma once
#include "common/catalogue.h"
#include <chrono>
#include <stdexcept>
#ifdef _WIN32
#include <Windows.h>
#else
#include <unistd.h>
#endif

struct DataFixture {
  cave::fs::path directory,root,data;
  DataFixture() {
    const auto temporary=cave::fs::canonical(cave::fs::temp_directory_path());
#ifdef _WIN32
    const auto pid=GetCurrentProcessId();
#else
    const auto pid=getpid();
#endif
    directory=temporary/("evac-data-test-"+std::to_string(pid)+"-"+
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if(!cave::fs::create_directory(directory))throw std::runtime_error("Fixture directory collision");
    root=directory/L"collection";data=directory/L"originals";
    cave::fs::create_directory(root);cave::fs::create_directory(data);
  }
  ~DataFixture() {
    try {
      const auto actual=cave::fs::canonical(directory),temporary=cave::fs::canonical(cave::fs::temp_directory_path());
      if(actual.parent_path()==temporary && actual.filename().string().starts_with("evac-data-test-"))cave::fs::remove_all(actual);
    } catch(...) {}
  }
};
