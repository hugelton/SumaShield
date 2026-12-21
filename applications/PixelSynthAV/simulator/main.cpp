#include <SDL.h>
#include "../av_engine.h"
#include <cstdio>
using namespace av;
struct Host { Queue q; Audio audio; Visual visual; Host(): visual(q) {} };
static void callback(void *ctx, Uint8 *buffer, int len) {
  auto &h=*static_cast<Host*>(ctx);
  auto *out=reinterpret_cast<int16_t*>(buffer);
  for(int i=0;i<len/4;++i) { Stereo s=h.audio.sample(h.q); out[2*i]=s.l; out[2*i+1]=s.r; }
}
static int keyIndex(SDL_Keycode code) {
  // Physical 4x2, left to right columns: Q/A W/S E/D R/F.
  const SDL_Keycode keys[]={SDLK_q,SDLK_a,SDLK_w,SDLK_s,SDLK_e,SDLK_d,SDLK_r,SDLK_f};
  for(int i=0;i<8;++i)if(code==keys[i])return i;
  return -1;
}
int main(int, char**) {
  if(SDL_Init(SDL_INIT_VIDEO|SDL_INIT_AUDIO|SDL_INIT_TIMER)) { std::fprintf(stderr,"%s\n",SDL_GetError());return 1; }
  Host host; host.audio.init(); host.visual.select(Ripple);
  SDL_AudioSpec want{}; want.freq=SampleRate; want.format=AUDIO_S16SYS; want.channels=2; want.samples=256; want.callback=callback; want.userdata=&host;
  SDL_AudioDeviceID dev=SDL_OpenAudioDevice(nullptr,0,&want,nullptr,0);
  SDL_Window *win=SDL_CreateWindow("PixelSynthAV",SDL_WINDOWPOS_CENTERED,SDL_WINDOWPOS_CENTERED,480,480,SDL_WINDOW_RESIZABLE);
  SDL_Renderer *renderer=win?SDL_CreateRenderer(win,-1,SDL_RENDERER_ACCELERATED|SDL_RENDERER_PRESENTVSYNC):nullptr;
  if(win&&!renderer)renderer=SDL_CreateRenderer(win,-1,SDL_RENDERER_SOFTWARE);
  if(!dev||!renderer) {
    std::fprintf(stderr,"%s\n",SDL_GetError()); if(dev)SDL_CloseAudioDevice(dev); if(renderer)SDL_DestroyRenderer(renderer); if(win)SDL_DestroyWindow(win); SDL_Quit();return 1;
  }
  SDL_RenderSetLogicalSize(renderer,480,480);
  SDL_PauseAudioDevice(dev,0);
  bool running=true; uint16_t p1=2048,p2=2048; uint32_t last=SDL_GetTicks(); int lastMode=-1, lastP1=-1,lastP2=-1; bool lastFrozen=false;
  const char* names[]={"RIPPLE","BOUNCE","PHOSPHOR"};
  while(running) {
    SDL_Event e;
    while(SDL_PollEvent(&e)) {
      if(e.type==SDL_QUIT)running=false;
      if(e.type==SDL_WINDOWEVENT&&e.window.event==SDL_WINDOWEVENT_FOCUS_LOST)for(unsigned k=0;k<8;++k)host.visual.key(k,false);
      if(e.type==SDL_MOUSEWHEEL && e.wheel.y) host.visual.select(Mode(wrapMode(host.visual.currentMode(),e.wheel.y>0?1:-1)));
      if(e.type!=SDL_KEYDOWN&&e.type!=SDL_KEYUP)continue;
      if(e.key.repeat)continue;
      SDL_Keycode code=e.key.keysym.sym; int k=keyIndex(code);
      bool down=e.type==SDL_KEYDOWN;
      if(k>=0)host.visual.key(unsigned(k),down);
      else if(down) {
        if(code==SDLK_ESCAPE) running=false;
        else if(code==SDLK_LEFT||code==SDLK_RIGHT)host.visual.select(Mode(wrapMode(host.visual.currentMode(),code==SDLK_RIGHT?1:-1)));
        else if(code==SDLK_RETURN)host.visual.select(host.visual.currentMode());
        else if(code==SDLK_SPACE)host.visual.action();
        else if(code==SDLK_z||code==SDLK_x) {p1=uint16_t(clamp(int(p1)+(code==SDLK_x?256:-256),0,4095));host.visual.params(p1,p2);}
        else if(code==SDLK_c||code==SDLK_v) {p2=uint16_t(clamp(int(p2)+(code==SDLK_v?256:-256),0,4095));host.visual.params(p1,p2);}
      }
    }
    uint32_t now=SDL_GetTicks(); if(now-last<16) {SDL_Delay(1);continue;} last=now;
    host.visual.step(host.audio);
    if(lastMode!=host.visual.currentMode()||lastP1!=p1||lastP2!=p2||lastFrozen!=host.visual.isFrozen()) {
      char title[160]; std::snprintf(title,sizeof title,"PixelSynthAV - %s | P1 %u%% P2 %u%%%s",names[host.visual.currentMode()],unsigned(p1)*100/4095,unsigned(p2)*100/4095,host.visual.isFrozen()?" | HOLD":""); SDL_SetWindowTitle(win,title);
      lastMode=host.visual.currentMode();lastP1=p1;lastP2=p2;lastFrozen=host.visual.isFrozen();
    }
    SDL_SetRenderDrawColor(renderer,7,9,13,255); SDL_RenderClear(renderer);
    const RGB *p=host.visual.pixels();
    for(unsigned y=0;y<16;++y)for(unsigned x=0;x<16;++x) {
      const RGB &c=p[y*16+x]; SDL_Rect rect{int(x*30+2),int(y*30+2),26,26};
      SDL_SetRenderDrawColor(renderer,uint8_t(12+c.r*243/255),uint8_t(12+c.g*243/255),uint8_t(12+c.b*243/255),255);SDL_RenderFillRect(renderer,&rect);
    }
    SDL_RenderPresent(renderer);
  }
  SDL_CloseAudioDevice(dev); SDL_DestroyRenderer(renderer); SDL_DestroyWindow(win); SDL_Quit(); return 0;
}
