#include "../av_engine.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <chrono>
using namespace av;

int main() {
  Queue q; Audio audio; audio.init(); Visual v(q);
  unsigned peakLit=0;
  auto run=[&](unsigned count) { uint64_t energy=0; for(unsigned s=0;s<count;++s) {
    Stereo out=audio.sample(q); energy+=absInt(out.l)+absInt(out.r);
    if(s%800==0){v.step(audio);unsigned lit=0;for(unsigned i=0;i<Pixels;++i)if(v.pixels()[i].r||v.pixels()[i].g||v.pixels()[i].b)++lit;if(lit>peakLit)peakLit=lit;}
  } return energy; };
  for(unsigned mode=0; mode<ModeCount; ++mode) {
    v.select(Mode(mode)); v.params(2200,2300); run(2400);
    for(unsigned key=0;key<8;++key)if(mode!=Logic||key==0||key==2||key==5)v.key(key,true);
    peakLit=0;uint64_t energy=run(48000); assert(energy>100000); unsigned lit=peakLit;
    assert(lit>0); printf("mode %u (%s): energy=%llu, lit=%u\n",mode,ModeNames[mode],(unsigned long long)energy,lit);
    for(unsigned key=0;key<8;++key)v.key(key,false);
    if(mode==Phosphor||mode==Terrain) { run(5000); assert(run(4096)==0); }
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
  // LOGIC: partial bit word is audible, clearing toggles returns to silence.
  v.select(Logic);v.params(2000,0);run(2400);v.key(1,true);v.key(1,false);assert(run(12000)>10000);
  v.key(1,true);v.key(1,false);run(2400);assert(run(4096)==0);
  // MATRIX: recording a step and launching playback must be audible; reset must clear it.
  v.select(Matrix);v.params(3000,4095);run(2400);v.key(0,true);v.key(0,false);assert(run(12000)>10000);
  v.select(Matrix);run(2400);assert(run(48000)==0);
  // Every mode survives hold/unhold and controls at both extremes for ten simulated seconds.
  for(unsigned m=0;m<ModeCount;++m) {
    v.select(Mode(m));v.params(0,4095);run(2400);
    for(unsigned k=0;k<8;k+=2)v.key(k,true);
    run(SampleRate*5);v.action();v.params(4095,0);run(SampleRate);
    v.action();run(SampleRate*4);
    for(unsigned k=0;k<8;++k)v.key(k,false);
  }
  // Rapid switching remains safe; test all pots and all key indexes.
  for(unsigned i=0;i<120;++i) { v.select(Mode(i%ModeCount)); v.params(i&1?0:4095,i&1?4095:0); run(300); v.key(i%8,true); run(1700); v.key(i%8,false); }
  auto start=std::chrono::steady_clock::now(); v.select(Phosphor); run(2400); for(unsigned k=0;k<8;++k)v.key(k,true); run(SampleRate*10);
  printf("10s desktop DSP+simulation: %.3f s\n",std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count());
  puts("PASS");
}
