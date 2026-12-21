#include "../av_engine.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <chrono>
using namespace av;

int main() {
  Queue q; Audio audio; audio.init(); Visual v(q);
  auto run=[&](unsigned count) { uint64_t energy=0; for(unsigned s=0;s<count;++s) {
    Stereo out=audio.sample(q); energy+=absInt(out.l)+absInt(out.r);
    if(s%800==0)v.step(audio);
  } return energy; };
  for(unsigned mode=0; mode<ModeCount; ++mode) {
    v.select(Mode(mode)); v.params(2200,2300); run(2400);
    for(unsigned key=0;key<8;++key)v.key(key,true);
    uint64_t energy=run(24000); assert(energy>100000); unsigned lit=0;
    for(unsigned i=0;i<Pixels;++i)if(v.pixels()[i].r||v.pixels()[i].g||v.pixels()[i].b)++lit;
    assert(lit>0); printf("mode %u: energy=%llu, lit=%u\n",mode,(unsigned long long)energy,lit);
    for(unsigned key=0;key<8;++key)v.key(key,false);
    if(mode==Phosphor) { run(5000); assert(run(4096)==0); }
    if(mode==Bounce) { for(unsigned k=0;k<8;++k) {v.key(k,true); v.key(k,false);} run(96000); assert(run(4096)==0); }
    v.select(Mode((mode+1)%ModeCount)); run(2400); assert(run(4096)==0);
  }
  assert(xy(0,0)==0 && xy(15,0)==15 && xy(0,1)==31 && xy(15,1)==16);
  RGB white[Pixels]; for(auto &p:white)p={255,255,255}; uint32_t wire[Pixels];
  limitPower(white,wire); uint32_t sum=0;
  for(auto w:wire)sum+=(w>>24)+((w>>16)&255)+((w>>8)&255);
  assert(Pixels+20*sum/255<=1000); printf("full-white estimated current: %u mA\n",Pixels+20*sum/255);
  RGB colors[Pixels]{}; colors[16]={255,0,0}; limitPower(colors,wire); assert(wire[31]==(96u<<16));
  // Overflow recovery clears a held FM voice and keeps the most recent mode.
  v.select(Phosphor); run(2000); v.key(0,true); assert(run(4096)>0);
  for(unsigned i=0;i<200;++i) v.params(2000+i,2000);
  v.key(0,false); run(2000); assert(run(4096)==0);
  v.key(0,true); assert(run(4096)>0); v.key(0,false);
  v.select(Ripple); run(2000); v.key(0,true); assert(run(4096)>0);
  // Rapid switching remains safe; test all pots and all key indexes.
  for(unsigned i=0;i<120;++i) { v.select(Mode(i%3)); v.params(i&1?0:4095,i&1?4095:0); run(300); v.key(i%8,true); run(1700); v.key(i%8,false); }
  auto start=std::chrono::steady_clock::now(); v.select(Phosphor); run(2400); for(unsigned k=0;k<8;++k)v.key(k,true); run(SampleRate*10);
  printf("10s desktop DSP+simulation: %.3f s\n",std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count());
  puts("PASS");
}
