#include <rex/thread.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <semaphore>
#include <thread>

using namespace std::chrono_literals;
using rex::thread::Thread;
using rex::thread::Wait;
using rex::thread::WaitResult;

static void Require(bool ok, const char* message) {
  if (!ok) {
    std::fprintf(stderr, "%s\n", message);
    std::exit(1);
  }
}

int main() {
  Thread::CreationParameters params;
  params.create_suspended = true;
  uint32_t count = 0;

  // The caller may resume a new thread immediately after Create returns.
  for (int i = 0; i < 128; ++i) {
    std::atomic<bool> ran = false;
    auto worker = Thread::Create(params, [&] { ran = true; });
    Require(worker && !ran, "Worker ran before its initial resume");
    Require(worker->Resume(&count) && count == 1, "Initial resume lost the suspend count");
    Require(Wait(worker.get(), false, 2s) == WaitResult::kSuccess && ran, "Worker did not finish");
  }

  // An early resume must release only the initial suspension.
  std::binary_semaphore suspending(0);
  auto worker = Thread::Create(params, [&] {
    suspending.release();
    Thread::GetCurrentThread()->Suspend();
  });
  Require(worker && worker->Resume(&count) && count == 1, "Cannot start self-suspending worker");
  Require(suspending.try_acquire_for(2s), "Worker never reached its second suspension");
  Require(Wait(worker.get(), false, 50ms) == WaitResult::kTimeout,
          "Initial resume also released the second suspension");
  const auto deadline = std::chrono::steady_clock::now() + 2s;
  while (!worker->Resume(&count)) {
    Require(std::chrono::steady_clock::now() < deadline, "Worker did not suspend itself");
    std::this_thread::yield();
  }
  Require(count == 1 && Wait(worker.get(), false, 2s) == WaitResult::kSuccess,
          "Second resume did not release the worker");

  // A second suspend before the thread starts adds a hold, without a second wakeup.
  worker = Thread::Create(params, [] {});
  Require(worker && worker->Suspend(&count) && count == 1, "Nested suspend lost the initial count");
  Require(worker->Resume(&count) && count == 2, "First nested resume reported the wrong count");
  Require(Wait(worker.get(), false, 50ms) == WaitResult::kTimeout, "One resume removed both holds");
  Require(worker->Resume(&count) && count == 1 && Wait(worker.get(), false, 2s) == WaitResult::kSuccess,
          "Final resume did not release the worker");
}
