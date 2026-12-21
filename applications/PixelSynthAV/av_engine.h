#pragma once
#include <stdint.h>
#include <stddef.h>
#include <math.h>
#include <atomic>
#include <string.h>

namespace av {
constexpr unsigned Width = 16, Height = 16, Pixels = Width * Height;
constexpr uint32_t SampleRate = 48000;
enum Mode : uint8_t { Ripple, Bounce, Phosphor, Particle, Cell, Orbit, Terrain, Rain, Reaction, Sand, Logic, Matrix, ModeCount };
static_assert(ModeCount<=16,"Queue's packed mode field is four bits");
constexpr const char *ModeNames[ModeCount]={"RIPPLE","BOUNCE","PHOSPHOR","PARTICLE","CELL","ORBIT","TERRAIN","RAIN","REACTION","SAND","LOGIC","MATRIX"};
struct RGB { uint8_t r, g, b; };
struct Stereo { int16_t l, r; };
inline int clamp(int x, int lo, int hi) { return x < lo ? lo : x > hi ? hi : x; }
inline int absInt(int x) { return x < 0 ? -x : x; }
inline uint8_t wrapMode(int mode, int direction) { return uint8_t((mode + direction % int(ModeCount) + ModeCount) % ModeCount); }
inline unsigned xy(unsigned x, unsigned y) { return y * Width + ((y & 1) ? Width - 1 - x : x); }
inline void limitPower(const RGB *pixels, uint32_t *wire, unsigned milliamps = 1000, unsigned maxBrightness = 96) {
  // Estimate 1mA idle/pixel + 20mA per full-scale color channel. Not a hardware fuse.
  uint32_t sum = 0;
  for (unsigned i = 0; i < Pixels; ++i) sum += pixels[i].r + pixels[i].g + pixels[i].b;
  uint32_t scale = maxBrightness > 255 ? 255 : maxBrightness;
  if (milliamps <= Pixels) scale = 0;
  else if (sum) {
    uint32_t budgetScale = uint32_t((uint64_t(milliamps - Pixels) * 255 * 255) / (uint64_t(sum) * 20));
    if (budgetScale < scale) scale = budgetScale;
  }
  for (unsigned y = 0; y < Height; ++y) for (unsigned x = 0; x < Width; ++x) {
    const RGB &c = pixels[y * Width + x];
    uint32_t r = c.r * scale / 255, g = c.g * scale / 255, b = c.b * scale / 255;
    wire[xy(x,y)] = (g << 24) | (r << 16) | (b << 8); // GRB, MSB first; PIO auto-pull 24 bits
  }
}

enum CommandType : uint8_t { Reset, Params, Hit, NoteOn, NoteOff, WavePoint, WaveCommit, Morph, LogicWord };
struct Command { CommandType type; uint8_t mode, key, strength; uint16_t p1, p2; };
// Single producer (UI) and single consumer (audio), no heap or audio-side locks.
class Queue {
  static constexpr uint32_t N = 128;
  Command entries[N]{};
  std::atomic<uint32_t> w{0}, r{0}, overflow{0};
  std::atomic<uint32_t> desired{(2048u<<4)|(2048u<<16)};
public:
  bool push(Command c) {
    if (c.type == Reset) {
      uint32_t d = desired.load(std::memory_order_relaxed);
      desired.store((d & ~15u) | c.mode, std::memory_order_release);
    } else if(c.type == Params) {
      desired.store(unsigned(c.mode)|(uint32_t(c.p1)<<4)|(uint32_t(c.p2)<<16), std::memory_order_release);
    }
    uint32_t p = w.load(std::memory_order_relaxed), next = (p + 1) % N;
    if (next == r.load(std::memory_order_acquire)) { overflow.store(1, std::memory_order_release); return false; }
    entries[p] = c; w.store(next, std::memory_order_release); return true;
  }
  bool pop(Command &c) {
    uint32_t p = r.load(std::memory_order_relaxed);
    if (p == w.load(std::memory_order_acquire)) return false;
    c = entries[p]; r.store((p + 1) % N, std::memory_order_release); return true;
  }
  bool recover(uint32_t &latest) {
    if (!overflow.load(std::memory_order_acquire)) return false;
    overflow.store(0, std::memory_order_release);
    r.store(w.load(std::memory_order_acquire), std::memory_order_release);
    latest = desired.load(std::memory_order_acquire); return true;
  }
};

class Audio {
  struct Voice {
    uint32_t phase[3]{}, inc[3]{};
    int32_t env[3]{}; // Q16 amplitude
    uint16_t decay[3]{};
    uint8_t pan{}, kind{};
    bool gate{};
    uint16_t grainAge{},grainLength{},grainStep{},target{};
    int32_t filter{};
    uint32_t noise{},baseInc{};
    uint8_t instrument{};
  } voices[8]{};
  int16_t sine[256]{};
  uint32_t noteInc[8]{};
  uint16_t p1 = 2048, p2 = 2048;
  uint16_t fade = 128;
  bool resetting = false;
  Mode mode = Ripple, nextMode = Ripple;
  uint32_t tick = 0;
  int16_t waveOld[16]{},waveNew[16]{},wavePending[16]{};
  unsigned waveMix=128;
  uint32_t logicPhase=0,logicInc=0;
  uint8_t logicWord=0,logicOnes=0;
  int32_t logicFilter=0;
  static int32_t interp(const int16_t *w,uint32_t phase) {
    unsigned i=phase>>28, frac=(phase>>20)&255;
    return (int32_t(w[i])*(256-int(frac))+int32_t(w[(i+1)&15])*int(frac))/256;
  }
  int32_t terrainAt(uint32_t phase) const {
    int32_t w=(interp(waveOld,phase)*int(128-waveMix)+interp(waveNew,phase)*int(waveMix))/128;
    return (w*int(p1)+sinAt(phase)*int(4095-p1))/4096;
  }
  static int32_t noiseSample(Voice &v) {
    v.noise^=v.noise<<13; v.noise^=v.noise>>17; v.noise^=v.noise<<5;
    return int32_t(v.noise>>16)-32768;
  }
  void resetAux() {
    memset(waveOld,0,sizeof waveOld);memset(waveNew,0,sizeof waveNew);memset(wavePending,0,sizeof wavePending);waveMix=128;
    logicPhase=0;logicWord=logicOnes=0;logicFilter=0;
  }
  void updateLogicRate() {
    // One full pattern cycle, eight slots. 55-550 Hz.
    logicInc=uint32_t(55u+495u*p1/4095u)*uint32_t(4294967296ull/SampleRate);
  }
  unsigned scopeIndex = 0, scopeCount = 0;
  int16_t scopeMin = 32767, scopeMax = -32768;
  std::atomic<uint32_t> scopePixels[16]{};
  int32_t sinAt(uint32_t phase) const { return sine[phase >> 24]; }
  void clearVoices() { for (auto &v : voices) v = Voice{}; resetAux(); }
  void strike(const Command &c) {
    if (c.key >= 8) return;
    Voice &v = voices[c.key];
    v = Voice{}; v.kind = c.mode; v.pan = uint8_t(24 + c.key * 29);
    v.instrument=c.key;v.noise=0x9e3779b9u ^ ((c.key+1u)*0x10001u) ^ tick;
    if(!v.noise)v.noise=1;
    if(c.mode==Phosphor||c.mode==Terrain) {
      v.inc[0] = noteInc[c.key]; v.inc[1] = v.inc[0] * 2;
      v.gate = true; return;
    }
    uint32_t base = noteInc[c.key];
    if(c.mode>=Particle) {base=noteInc[c.p1&7]; v.pan=uint8_t(c.p2&255);}
    if(c.mode==Particle) {
      v.inc[0]=base*(1+(p1>>11));v.inc[1]=v.inc[0]+(v.inc[0]>>5);
      v.grainLength=uint16_t(960+(p2>>1));
      v.target=uint16_t(c.strength*190u);
      v.grainStep=uint16_t(clamp(int(v.target)*2/v.grainLength,1,200));
      return;
    }
    if(c.mode==Sand) {
      v.env[0]=int32_t(c.strength)*170;v.decay[0]=uint16_t(85+(4095-p2)/64);return;
    }
    if(c.mode==Matrix) {
      static const uint16_t decay[8]={48,96,280,55,75,65,110,85};
      v.env[0]=int32_t(c.strength)*180;v.decay[0]=decay[c.key];
      v.baseInc=(c.key==0?noteInc[0]/2:base);
      v.inc[0]=v.baseInc*(c.key==0?3:1);
      v.inc[1]=v.inc[0]*3;return;
    }
    if(c.mode==Rain) base*=2;
    if (c.mode == Bounce) base = base * (2 + (p1 >> 11));
    v.inc[0] = base;
    v.inc[1] = c.mode == Ripple ? (base / 100) * 207 : (base / 100) * 276;
    v.inc[2] = c.mode == Ripple ? (base / 100) * 381 : (base / 100) * 504;
    if(c.mode==Cell){v.inc[1]=base*2;v.inc[2]=base*3;}
    else if(c.mode==Orbit){v.inc[1]=base*2;v.inc[2]=(base/100)*301;}
    else if(c.mode==Rain){v.inc[1]=(base/100)*183;v.inc[2]=(base/100)*269;}
    v.env[0] = int32_t(c.strength) * 220;
    v.env[1] = v.env[0] / 2; v.env[2] = v.env[0] / 3;
    const unsigned ring = (c.mode == Ripple || c.mode==Cell || c.mode==Rain ? p1 : p2) >> 7;
    v.decay[0] = uint16_t((c.mode==Orbit?35:c.mode==Rain?60:10) + (31 - ring));
    v.decay[1] = uint16_t(v.decay[0] * 2);
    v.decay[2] = uint16_t(v.decay[0] * 4);
  }
  void apply(const Command &c) {
    if (c.type == Reset) { nextMode = Mode(c.mode % ModeCount); resetting = true; return; }
    if (c.mode != mode) return;
    if (c.type == Params) { p1 = c.p1; p2 = c.p2; updateLogicRate(); }
    else if(c.type==WavePoint && c.key<16) wavePending[c.key]=int16_t(c.p1);
    else if(c.type==WaveCommit) {
      // Blend from the current interpolated waveform, even after a burst of control events.
      for(unsigned i=0;i<16;++i) {waveOld[i]=int16_t((int(waveOld[i])*int(128-waveMix)+int(waveNew[i])*int(waveMix))/128);waveNew[i]=wavePending[i];}
      waveMix=0;
    }
    else if(c.type==Morph && c.key<8) {
      Voice &v=voices[c.key];
      if(v.kind!=Reaction){v=Voice{};v.kind=Reaction;v.pan=uint8_t(24+c.key*29);v.inc[0]=noteInc[c.key];v.inc[1]=v.inc[0]*2;v.inc[2]=v.inc[0]*3;}
      v.target=uint16_t(clamp(c.p1,0,4095)*8);
    }
    else if(c.type==LogicWord) {
      logicWord=uint8_t(c.p1);logicOnes=0;for(unsigned i=0;i<8;++i)logicOnes+=uint8_t((logicWord>>i)&1);
    }
    else if (c.type == Hit || c.type == NoteOn) strike(c);
    else if (c.type == NoteOff && c.key < 8) voices[c.key].gate = false;
  }
  void capture(int16_t sample) {
    if (sample < scopeMin) scopeMin = sample;
    if (sample > scopeMax) scopeMax = sample;
    if (++scopeCount == 6) {
      uint32_t packed = uint16_t(scopeMin) | (uint32_t(uint16_t(scopeMax)) << 16);
      scopePixels[scopeIndex].store(packed, std::memory_order_relaxed);
      scopeIndex = (scopeIndex + 1) % 16; scopeCount = 0; scopeMin = 32767; scopeMax = -32768;
    }
  }
public:
  void init() {
    for (unsigned i = 0; i < 256; ++i) sine[i] = int16_t(sinf(float(i) * 6.28318530718f / 256) * 32767);
    // C major pentatonic, extended to eight keys.
    const float frequencies[8] = {130.813f, 146.832f, 164.814f, 195.998f, 220.f, 261.626f, 293.665f, 329.628f};
    for (unsigned i = 0; i < 8; ++i) noteInc[i] = uint32_t(double(frequencies[i]) * 4294967296.0 / SampleRate);
    clearVoices();
    for (auto &s : scopePixels) s.store(0, std::memory_order_relaxed);
  }
  uint32_t scope(unsigned column) const { return scopePixels[column & 15].load(std::memory_order_relaxed); }
  Stereo sample(Queue &q) {
    // Control work every 16 audio frames. Bound event cost, no serial/heap/float math here.
    if (!(tick++ & 15)) {
      uint32_t latest;
      if (q.recover(latest)) {
        // A lost note-off must never leave a stuck voice. Resynchronize mode/knobs.
        clearVoices(); fade = 0; resetting = false;
        mode = Mode((latest & 15u) % ModeCount);
        p1 = uint16_t((latest >> 4) & 4095); p2 = uint16_t((latest >> 16) & 4095); updateLogicRate();
      }
      if (!resetting) {
        Command c;
        for (unsigned n = 0; n < 12 && !resetting && q.pop(c); ++n) apply(c);
      }
    }
    int32_t l = 0, r = 0;
    for (Voice &v : voices) {
      int32_t sig = 0;
      if (v.kind == Phosphor || v.kind==Terrain) {
        if (v.gate && v.env[0] < 60000) v.env[0] = clamp(v.env[0] + 160, 0, 60000);
        else if (!v.gate) v.env[0] = clamp(v.env[0] - 24, 0, 60000);
        if (!v.env[0]) continue;
        v.phase[0] += v.inc[0]; v.phase[1] += v.inc[1];
        if(v.kind==Terrain) sig=(terrainAt(v.phase[0])*v.env[0])>>16;
        else {
          int32_t mod = sinAt(v.phase[1]) * int32_t(500 + p1 * 13);
          sig = (sinAt(v.phase[0] + uint32_t(mod)) * v.env[0]) >> 16;
        }
      } else if(v.kind==Particle) {
        if(v.grainAge>=v.grainLength)continue;
        unsigned age=v.grainAge++;
        if(age<v.grainLength/2)v.env[0]=clamp(v.env[0]+v.grainStep,0,v.target);
        else v.env[0]=clamp(v.env[0]-v.grainStep,0,v.target);
        v.phase[0]+=v.inc[0];v.phase[1]+=v.inc[1];
        sig=(((sinAt(v.phase[0])+sinAt(v.phase[1]))/2)*v.env[0])>>16;
      } else if(v.kind==Reaction) {
        int diff=int(v.target)-v.env[0];
        if(diff) v.env[0]+=(diff/128 ? diff/128 : (diff>0?1:-1));
        if(!v.env[0])continue;
        for(unsigned i=0;i<3;++i)v.phase[i]+=v.inc[i];
        int32_t wave=(sinAt(v.phase[0])*2+(sinAt(v.phase[1])+sinAt(v.phase[2]))*int(p2)/4096)/4;
        sig=(wave*v.env[0])>>16;
      } else if(v.kind==Sand || v.kind==Matrix) {
        if(v.env[0]<=0)continue;
        int32_t noise=noiseSample(v);v.filter+=(noise-v.filter)*int(v.kind==Sand?8+(p1>>5):35)/256;
        int32_t wave=0;
        if(v.kind==Sand) wave=v.filter;
        else {
          if(v.instrument==0 && v.inc[0]>v.baseInc) {
            uint32_t loss=v.inc[0]>>10;v.inc[0]=v.inc[0]-loss<v.baseInc?v.baseInc:v.inc[0]-loss;
          }
          v.phase[0]+=v.inc[0];v.phase[1]+=v.inc[1];
          switch(v.instrument){
            case 0:wave=sinAt(v.phase[0]);break;
            case 1:wave=(noise*2+sinAt(v.phase[0]))/3;break;
            case 2:case 3:wave=(noise-v.filter)/2;break;
            case 4:case 5:wave=(sinAt(v.phase[0])*2+sinAt(v.phase[1]))/3;break;
            case 6:wave=noise;break;
            default:wave=(noise+sinAt(v.phase[1]))/2;break;
          }
        }
        sig=(wave*v.env[0])>>16;
        int32_t loss=(v.env[0]*v.decay[0])>>16;v.env[0]-=loss>0?loss:1;
      } else {
        for (unsigned i = 0; i < 3; ++i) {
          if (v.env[i] <= 0) continue;
          v.phase[i] += v.inc[i];
          sig += (sinAt(v.phase[i]) * v.env[i]) >> 16;
          int32_t loss = (v.env[i] * v.decay[i]) >> 16;
          v.env[i] -= loss > 0 ? loss : 1;
        }
      }
      l += (sig * (255 - v.pan)) >> 8; r += (sig * v.pan) >> 8;
    }
    if(waveMix<128)++waveMix;
    if(mode==Logic) {
      logicPhase+=logicInc;
      int32_t raw=int32_t((logicWord>>(logicPhase>>29))&1u)*32768-int32_t(logicOnes)*4096;
      int32_t diff=raw-logicFilter;
      if(diff)logicFilter+=(diff/8 ? diff/8 : (diff>0?1:-1));
      l+=logicFilter;r+=logicFilter;
    }
    // 8 voice headroom + smooth mode transition.
    l /= 6; r /= 6;
    if (resetting) {
      if (fade) --fade;
      if (!fade) {
        clearVoices(); mode = nextMode; resetting = false;
        if(mode==Phosphor) { for(auto &s:scopePixels)s.store(0,std::memory_order_relaxed); scopeIndex=scopeCount=0; scopeMin=32767; scopeMax=-32768; }
      }
    } else if (fade < 128) ++fade;
    l = l * fade / 128; r = r * fade / 128;
    Stereo out{int16_t(clamp(l, -32767, 32767)), int16_t(clamp(r, -32767, 32767))};
    if (mode == Phosphor) capture(int16_t((l + r) / 2));
    return out;
  }
};

#include "av_extra.h"

class Visual {
  int16_t wave[2][Pixels]{};
  unsigned wavePage = 0;
  struct Ball { int x,y,vx,vy; uint8_t active, flash; } balls[8]{};
  RGB frame[Pixels]{};
  uint8_t trails[Pixels]{};
  uint8_t pressed = 0;
  bool frozen = false;
  Mode mode = Ripple;
  uint16_t p1 = 2048, p2 = 2048;
  Queue &q;
  ExtraVisual extra;
  void put(int x,int y,RGB c) { if (x>=0 && x<16 && y>=0 && y<16) frame[y*16+x]=c; }
  void excite(unsigned k) {
    int x = 2 + (k / 2) * 4, y = 4 + (k % 2) * 7;
    for (int dy=-1;dy<=1;++dy) for(int dx=-1;dx<=1;++dx) {
      unsigned idx = (y + dy)*16 + x + dx;
      wave[wavePage][idx] = int16_t(clamp(wave[wavePage][idx] + (dx || dy ? 2600 : 10500), -16000, 16000));
    }
    q.push({Hit,Ripple,uint8_t(k),220,0,0});
  }
  void launch(unsigned k) {
    Ball &b = balls[k];
    b = Ball{int(2 + (k/2)*4)*256, int(4 + (k%2)*7)*256, (k%2 ? -1 : 1)*int(26+k*9), -int(65+k*5), 1, 255};
    q.push({Hit,Bounce,uint8_t(k),180,0,0});
  }
  void rippleStep() {
    const int16_t *c = wave[wavePage]; int16_t *old = wave[1-wavePage];
    const int damp = 972 + (p2 >> 7);
    for (int y=0;y<16;++y) for (int x=0;x<16;++x) {
      int i=y*16+x;
      int lap = c[y*16+(x ? x-1 : x)] + c[y*16+(x<15 ? x+1 : x)] + c[(y?y-1:y)*16+x] + c[(y<15?y+1:y)*16+x] - 4*c[i];
      old[i] = int16_t(clamp(((2*c[i]-old[i]+lap/4)*damp)/1024,-16000,16000));
    }
    wavePage = 1-wavePage;
  }
  void bounceStep() {
    const int speed = 1 + (p1 >> 10);
    for (unsigned k=0;k<8;++k) {
      Ball &b = balls[k]; if (!b.active) continue;
      b.x += b.vx * speed; b.y += b.vy * speed;
      b.vy += 5; bool collision = false;
      if (b.x < 0 || b.x > 15*256) { b.x=clamp(b.x,0,15*256); b.vx=-b.vx; collision=true; }
      if (b.y < 0 || b.y > 15*256) {
        b.y=clamp(b.y,0,15*256); b.vy=-b.vy;
        if (b.y == 15*256) b.vy = -clamp(absInt(b.vy) * (160+(p2>>6)) / 256, 22, 200);
        collision=true;
      }
      if (collision) {
        b.flash=255; q.push({Hit,Bounce,uint8_t(k),uint8_t(clamp(65+absInt(b.vx)+absInt(b.vy),70,240)),0,0});
      }
      b.vy=clamp(b.vy,-200,200);
    }
  }
public:
  explicit Visual(Queue &queue): q(queue), extra(queue) {}
  Mode currentMode() const { return mode; }
  bool isFrozen() const { return frozen; }
  const RGB *pixels() const { return frame; }
  void select(Mode m) {
    mode=m; pressed=0; frozen=false; wavePage=0;
    memset(wave,0,sizeof wave); memset(balls,0,sizeof balls); memset(frame,0,sizeof frame); memset(trails,0,sizeof trails);
    q.push({Reset,uint8_t(mode),0,0,0,0}); q.push({Params,uint8_t(mode),0,0,p1,p2});
    if(mode>=Particle){extra.select(mode);extra.params(p1,p2);}
  }
  void params(uint16_t a,uint16_t b) {
    p1=uint16_t(clamp(a,0,4095)); p2=uint16_t(clamp(b,0,4095));
    q.push({Params,uint8_t(mode),0,0,p1,p2});
    if(mode>=Particle)extra.params(p1,p2);
  }
  void key(unsigned k,bool down) {
    if(k>=8) return;
    const uint8_t bit=uint8_t(1u<<k);
    if (down) { if(pressed&bit) return; pressed|=bit; }
    else { if(!(pressed&bit)) return; pressed&=uint8_t(~bit); }
    if (mode==Phosphor) q.push({down?NoteOn:NoteOff,Phosphor,uint8_t(k),220,0,0});
    else if (down && mode==Ripple) excite(k);
    else if (down && mode==Bounce) { if(balls[k].active) balls[k].active=0; else launch(k); }
    else if(mode>=Particle)extra.key(k,down);
  }
  void action() { if(mode==Phosphor) memset(trails,0,sizeof trails); else frozen=!frozen; }
  void step(const Audio &audio) {
    if (mode==Ripple) {
      if(!frozen) rippleStep();
      for(unsigned i=0;i<Pixels;++i) {
        int a=wave[wavePage][i], v=clamp(absInt(a)/32,0,255);
        frame[i]=a<0?RGB{uint8_t(v/2),uint8_t(v/12),uint8_t(v)}:RGB{uint8_t(v/10),uint8_t(v),uint8_t(v*3/4)};
      }
    } else if(mode==Bounce) {
      if(!frozen) bounceStep();
      for(auto &p:frame) { p.r=p.r*210/256; p.g=p.g*210/256; p.b=p.b*210/256; }
      for(unsigned k=0;k<8;++k) { Ball &b=balls[k]; if(!b.active) continue;
        const RGB colors[8]={{255,70,20},{255,180,35},{160,255,35},{25,255,180},{25,150,255},{90,45,255},{255,35,160},{255,110,95}};
        int x=b.x/256,y=b.y/256; put(x,y,colors[k]);
        if(b.flash>0) { put(x,y,{255,255,255}); b.flash=uint8_t(b.flash>64?b.flash-64:0); }
      }
    } else if(mode==Phosphor) {
      for (auto &p:trails) p=uint8_t((unsigned(p)*(180+(p2>>6)))/256);
      for(unsigned x=0;x<16;++x) {
        uint32_t s=audio.scope(x); int lo=int16_t(s&0xffff),hi=int16_t(s>>16);
        int y0=clamp(8-hi/450,0,15), y1=clamp(8-lo/450,0,15);
        for(int y=y0;y<=y1;++y) trails[y*16+x]=uint8_t(pressed?255:110);
      }
      for(unsigned i=0;i<Pixels;++i) { uint8_t v=trails[i]; frame[i]={uint8_t(v/8),v,uint8_t(v/3)}; }
    } else extra.step(frame,pressed,frozen);
  }
};
}
