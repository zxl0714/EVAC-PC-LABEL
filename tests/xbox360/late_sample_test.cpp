#include <rex/input/late_sample.h>
#include <stdexcept>

int main() {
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
}
