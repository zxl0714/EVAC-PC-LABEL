#include <rex/input/late_sample.h>
#include <stdexcept>
#include <thread>
#include <atomic>

int main() {
  rex::input::FirstPollHistory history;
  std::atomic<unsigned> next{0};
  unsigned candidates = 0, windows = 0;
  auto poll = [&](unsigned parity) {
    for (unsigned i = parity; i < 600; i += 2) {
      while (next.load() != i) std::this_thread::yield();
      rex::input::LateSampleSimulation::Stats stats;
      if (history.Record([i](auto& simulation) {
            const uint64_t now = 100000 + i * 16667;
            return simulation.Observe(i, now, now + 16000, now - 16667 + 4000);
          }, stats)) {
        candidates += stats.candidates;
        ++windows;
      }
      ++next;
    }
  };
  std::thread odd(poll, 1);
  poll(0);
  odd.join();
  if (windows != 2 || candidates != 583) throw std::runtime_error("Split first-poll history");

  rex::input::LateSampleBudget budget;
  uint64_t time=100000;
  auto step=[&](uint64_t frame,uint64_t available,uint64_t cost,uint64_t expected){
    auto delay=budget.Begin(frame,time,available?time+available:0,time-16667+cost);
    if(delay!=expected || budget.Begin(frame,time,time+16000,time-1)!=0)
      throw std::runtime_error("Unexpected sampling budget");
    budget.Sampled(time);
    time+=16667;
  };
  for(unsigned i=0;i<16;++i)step(i,16000,4000,0);
  step(16,16000,4000,2000);
  step(17,7500,4000,500);
  step(18,0,4000,0);
  step(19,16000,14000,0);
  step(20,16000,4000,0);
  step(22,16000,4000,0);
  for(unsigned i=23;i<39;++i)step(i,16000,4000,i==38?2000:0);
  step(39,16000,0,0);
  step(40,16000,4000,0);
  for(unsigned i=41;i<56;++i)step(i,16000,4000,i==55?2000:0);
  step(56,18000,4000,0);
  step(57,16000,4000,0);
  step(58,0,4000,0);
  step(59,16000,4000,0);
  for(unsigned i=60;i<76;++i)step(i,16000,4000,i==74 || i==75?2000:0);
  time-=10000;
  step(76,6000,12000,0);
  step(77,16000,4000,0);

  for (unsigned outcome=0; outcome<3; ++outcome) {
    rex::input::LateSampleSimulation simulation;
    for (unsigned i=0; i<17; ++i) {
      simulation.Observe(i,time,time+16000,time-16667+4000);
      simulation.Observe(i,time+1,time+16000,time-16667+4000);
      time+=16667;
    }
    const auto swap=time-16667+(outcome==0?4000:outcome==1?14000:0);
    simulation.Observe(17,time,time+16000,swap);
    const auto stats=simulation.TakeStats();
    if(stats.polls!=18 || stats.candidates!=1 || stats.misses!=(outcome==1) ||
       stats.unknown!=(outcome==2) || simulation.TakeStats().polls!=0)
      throw std::runtime_error("Incorrect simulated deadline accounting");
  }
}
