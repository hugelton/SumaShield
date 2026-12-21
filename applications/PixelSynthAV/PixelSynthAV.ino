#include <Arduino.h>
#include <I2S.h>
#include <Wire.h>
#include <U8g2lib.h>
#include "av_engine.h"
#include "ws2812_dma.h"

using namespace av;
constexpr unsigned LED_PIN=2; // GP2 (Pico physical pin 4); BTN B stays on GP8
constexpr unsigned POT1=26, POT2=27, ROT_SW=9, ROT_CLK=10, ROT_DT=11, BTN_A=7;
constexpr unsigned COLS[4]={12,13,14,15}, ROWS[2]={16,17};
constexpr uint8_t KEY_MAP[8]={0,4,1,5,2,6,3,7}; // Same mapping as original SumaDrums

const char *const P1_NAMES[ModeCount]={"RING","SPEED","FM","PITCH","RING","TEMPO","MIX","RING","FEED","TONE","CLOCK","TEMPO"};
const char *const P2_NAMES[ModeCount]={"DAMP","BOUNCE","TRAIL","DENSITY","RATE","RADIUS","DEPTH","DENSITY","KILL","FLOW","OP","CHANCE"};
U8G2_SSD1306_72X40_ER_F_HW_I2C oled(U8G2_R0,U8X8_PIN_NONE);
I2S i2s(OUTPUT);
Queue commands;
Audio audio;
Visual visual(commands);
MatrixDMA matrix;
std::atomic<uint32_t> audioStatus{0}; // 0 starting, 1 ready, 2 failed
bool matrixReady=false;
uint16_t p1=2048,p2=2048,lastP1=0xffff,lastP2=0xffff;
uint32_t lastScan=0,lastFrame=0,lastPot=0,lastOled=0;
uint8_t keyIntegrators[8]{}, stableKeys=0;
uint8_t aIntegrator=0, swIntegrator=0;
bool aStable=false, swStable=false;
volatile int32_t encoderDelta=0;
volatile uint8_t encoderPrev=0;
volatile int8_t encoderSteps=0;

// Full quadrature decoding in ISR so OLED transfers do not lose steps.
void encoderISR() {
  static const int8_t transitions[16]={0,-1,1,0,1,0,0,-1,-1,0,0,1,0,1,-1,0};
  uint8_t curr=(digitalRead(ROT_CLK)?2:0)|(digitalRead(ROT_DT)?1:0);
  encoderSteps += transitions[(encoderPrev<<2)|curr]; encoderPrev=curr;
  if (encoderSteps>=4) { ++encoderDelta; encoderSteps=0; }
  if (encoderSteps<=-4) { --encoderDelta; encoderSteps=0; }
}

bool debounce(bool raw,uint8_t &integrator,bool old) {
  if(raw) { if(integrator<4) ++integrator; }
  else if(integrator) --integrator;
  return integrator==4?true:integrator==0?false:old;
}
void scanControls() {
  // Match existing firmware: columns are inputs, rows driven active-low.
  // Release inactive row to high impedance to avoid row-to-row contention.
  uint8_t raw=0;
  for(unsigned r=0;r<2;++r) {
    digitalWrite(ROWS[r],LOW); pinMode(ROWS[r],OUTPUT); delayMicroseconds(5);
    for(unsigned c=0;c<4;++c) if(!digitalRead(COLS[c])) raw|=uint8_t(1u<<KEY_MAP[r*4+c]);
    pinMode(ROWS[r],INPUT);
  }
  // Mode changes release prior voices. Require held keys to be released/re-pressed.
  for(unsigned k=0;k<8;++k) {
    const uint8_t bit=uint8_t(1u<<k);
    bool prev=stableKeys&bit, next=debounce(raw&bit,keyIntegrators[k],prev);
    if(next!=prev) { if(next)stableKeys|=bit; else stableKeys&=uint8_t(~bit); visual.key(k,next); }
  }
  bool next=debounce(!digitalRead(BTN_A),aIntegrator,aStable);
  if(next&&!aStable)visual.action();
  aStable=next;
  next=debounce(!digitalRead(ROT_SW),swIntegrator,swStable);
  if(next&&!swStable)visual.select(visual.currentMode());
  swStable=next;
}
void drawOLED() {
  oled.clearBuffer(); oled.setFont(u8g2_font_5x7_tr);
  Mode m=visual.currentMode();
  oled.setCursor(0,8); oled.print(ModeNames[m]);
  oled.setCursor(0,19); oled.print(P1_NAMES[m]); oled.print(' '); oled.print(unsigned(p1)*100/4095);
  oled.setCursor(0,29); oled.print(P2_NAMES[m]); oled.print(' '); oled.print(unsigned(p2)*100/4095);
  oled.setCursor(0,39);
  if(audioStatus.load(std::memory_order_acquire)==2) oled.print("AUDIO ERR");
  else if(!matrixReady) oled.print("LED ERR");
  else if(visual.isFrozen()) oled.print("HOLD");
  else { oled.print(unsigned(m)+1); oled.print('/'); oled.print(unsigned(ModeCount)); }
  oled.sendBuffer();
}
void setup() {
  Serial.begin(115200);
  pinMode(BTN_A,INPUT_PULLUP); pinMode(ROT_SW,INPUT_PULLUP);
  pinMode(ROT_CLK,INPUT_PULLUP); pinMode(ROT_DT,INPUT_PULLUP);
  for(unsigned pin:COLS)pinMode(pin,INPUT_PULLUP);
  for(unsigned pin:ROWS)pinMode(pin,INPUT);
  encoderPrev=(digitalRead(ROT_CLK)?2:0)|(digitalRead(ROT_DT)?1:0);
  attachInterrupt(digitalPinToInterrupt(ROT_CLK),encoderISR,CHANGE);
  attachInterrupt(digitalPinToInterrupt(ROT_DT),encoderISR,CHANGE);
  analogReadResolution(12);
  p1=analogRead(POT1); p2=analogRead(POT2);
  Wire.setSDA(4); Wire.setSCL(5); oled.setBusClock(400000); oled.begin();
  // Let the Arduino I2S implementation claim its PIO/DMA resources first.
  uint32_t started=millis();
  while(!audioStatus.load(std::memory_order_acquire) && millis()-started<3000)delay(1);
  if(audioStatus.load(std::memory_order_acquire)==1) matrixReady=matrix.begin(LED_PIN);
  visual.select(Ripple); visual.params(p1,p2);
  if(matrixReady) matrix.show(visual.pixels(),micros());
  drawOLED();
}
void loop() {
  uint32_t now=micros();
  noInterrupts(); int32_t delta=encoderDelta; encoderDelta=0; interrupts();
  if(delta) {
    int next=(int(visual.currentMode())+int(delta%int(ModeCount))+ModeCount)%ModeCount;
    visual.select(Mode(next));
  }
  if(uint32_t(now-lastScan)>=1000) { lastScan=now; scanControls(); }
  if(uint32_t(now-lastPot)>=5000) {
    lastPot=now;
    p1=uint16_t((3u*p1+analogRead(POT1))/4); p2=uint16_t((3u*p2+analogRead(POT2))/4);
    if(absInt(int(p1)-lastP1)>16||absInt(int(p2)-lastP2)>16) {
      visual.params(p1,p2); lastP1=p1; lastP2=p2;
    }
  }
  if(uint32_t(now-lastFrame)>=16667) {
    lastFrame=now; visual.step(audio);
    if(matrixReady)matrix.show(visual.pixels(),micros());
  }
  if(uint32_t(now-lastOled)>=100000) { lastOled=now; drawOLED(); }
}
void setup1() {
  audio.init();
  // PT8211 LSBJ configuration taken from the SumaShield SumaDrums example.
  i2s.setDATA(19); i2s.setBCLK(20); i2s.swapClocks();
  i2s.setLSBJFormat(); i2s.setBitsPerSample(16);
  i2s.setBuffers(4,64,0);
  bool ok=i2s.begin(SampleRate);
  audioStatus.store(ok?1:2,std::memory_order_release);
}
void loop1() {
  if(audioStatus.load(std::memory_order_relaxed)!=1) { delay(10); return; }
  Stereo out=audio.sample(commands); i2s.write16(out.l,out.r);
}
