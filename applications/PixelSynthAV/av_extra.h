#pragma once
// Included by av_engine.h inside namespace av, after Queue and Audio.
// Simulation state lives only on Core 0. All audio updates use the SPSC queue.
class ExtraVisual {
  Queue &q;
  Mode mode=Particle;
  uint16_t p1=2048,p2=2048;
  uint32_t frameNo=0, rng=0x94b5a7c3u;
  struct Dot { int16_t x,y,vx,vy; uint8_t life,key; };
  Dot dots[48]{};
  uint8_t dotHead=0, cells[Pixels]{}, nextCells[Pixels]{};
  uint16_t orbitPhase[8]{}, matrix[8]{};
  uint8_t orbitMask=0, orbitFlash[8]{}, stepIndex=0, logicBits=0, logicWord=0, logicScroll=0;
  int16_t terrain[16]{};
  uint16_t chemical[2][2][Pixels]{}; // page, species (U,V), cell; Q12
  unsigned page=0, periodCounter=0;
  static int cx(unsigned k) { return int(k/2)*4+2; }
  static int cy(unsigned k) { return int(k%2)*7+4; }
  static unsigned region(int x,int y) { return unsigned(x/4*2+y/8); }
  uint32_t randomWord() { rng^=rng<<13; rng^=rng>>17; rng^=rng<<5; return rng; }
  static void glow(RGB *f,int x,int y,RGB c) {
    if(x<0||x>=16||y<0||y>=16)return;
    RGB &p=f[y*16+x]; p.r=uint8_t(clamp(p.r+c.r,0,255)); p.g=uint8_t(clamp(p.g+c.g,0,255)); p.b=uint8_t(clamp(p.b+c.b,0,255));
  }
  static void fadeFrame(RGB *f,unsigned factor) {
    for(unsigned i=0;i<Pixels;++i) {
      f[i].r=uint8_t(unsigned(f[i].r)*factor/256);
      f[i].g=uint8_t(unsigned(f[i].g)*factor/256);
      f[i].b=uint8_t(unsigned(f[i].b)*factor/256);
    }
  }
  void hit(unsigned slot,int strength,int note,int pan) {
    q.push({Hit,uint8_t(mode),uint8_t(slot&7),uint8_t(clamp(strength,0,255)),uint16_t(clamp(note,0,7)),uint16_t(clamp(pan,0,255))});
  }
  void spawn(unsigned k,bool rain) {
    Dot &d=dots[dotHead++%48]; unsigned slot=(dotHead-1u)&7;
    if(rain) {
      d=Dot{int16_t(clamp(cx(k)*256+int(randomWord()%513)-256,0,3840)),0,0,int16_t(160+(randomWord()&63)),100,uint8_t(k)};
    } else {
      int speed=36+(p1>>6);
      d=Dot{int16_t(cx(k)*256),int16_t(cy(k)*256),int16_t(int(randomWord()%unsigned(2*speed+1))-speed),
        int16_t(int(randomWord()%unsigned(2*speed+1))-speed),uint8_t(24+(randomWord()&31)),uint8_t(k)};
      hit(slot,130+int(randomWord()&63),clamp(int(k)+(p1>>11)-1,0,7),cx(k)*17);
    }
  }
  void particleStep(RGB *f,uint8_t keys,bool frozen,bool rain) {
    if(!frozen) {
      unsigned interval=rain?unsigned(3+(4095-p2)/512):unsigned(4+(4095-p2)/384);
      if(frameNo%interval==0)for(unsigned k=0;k<8;++k)if(keys&(1u<<k))spawn(k,rain);
      fadeFrame(f,rain?190:218);
      for(unsigned i=0;i<48;++i) {
        Dot &d=dots[i]; if(!d.life)continue;
        int x=d.x+d.vx,y=d.y+d.vy;
        if(rain) {
          d.vy=int16_t(clamp(d.vy+12,0,360));
          if(y>=3840) { hit(d.key,clamp(75+d.vy/2,0,255),d.key,clamp(x/15,0,255)); glow(f,x/256,15,{50,120,255});d.life=0;continue; }
        } else {
          bool collision=x<0||x>3840||y<0||y>3840;
          if(x<0||x>3840){d.vx=-d.vx;x=clamp(x,0,3840);}
          if(y<0||y>3840){d.vy=-d.vy;y=clamp(y,0,3840);}
          if(collision)hit(i&7,120,clamp((15-y/256)/2,0,7),clamp(x/15,0,255));
        }
        d.x=int16_t(clamp(x,0,3840));d.y=int16_t(clamp(y,0,3840));--d.life;
      }
    }
    for(const Dot &d:dots)if(d.life) {
      int x=d.x/256,y=d.y/256;
      if(rain){glow(f,x,y,{35,120,255});glow(f,x,y-1,{10,45,95});}
      else glow(f,x,y,{uint8_t(160+d.key*10),uint8_t(60+d.life*3),uint8_t(190-d.key*15)});
    }
  }
  void seedCell(unsigned k) {
    static const int8_t glider[5][2]={{0,-1},{1,0},{-1,1},{0,1},{1,1}};
    for(const auto &point:glider)cells[((cy(k)+point[1]+16)&15)*16+((cx(k)+point[0]+16)&15)]=1;
    hit(k,150,k,cx(k)*17);
  }
  void cellStep(RGB *f,bool frozen) {
    if(!frozen&&frameNo%unsigned(3+(4095-p2)/320)==0) {
      unsigned births[8]{};
      for(int y=0;y<16;++y)for(int x=0;x<16;++x) {
        int n=0;
        for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx)if(dx||dy)n+=cells[((y+dy+16)&15)*16+((x+dx+16)&15)]!=0;
        unsigned i=unsigned(y*16+x); bool born=!cells[i]&&n==3;
        nextCells[i]=uint8_t(born||(cells[i]&&(n==2||n==3)));
        if(born)++births[region(x,y)];
      }
      memcpy(cells,nextCells,sizeof cells);
      for(unsigned k=0;k<8;++k)if(births[k])hit(k,clamp(65+int(births[k])*20,70,235),k,cx(k)*17);
    }
    fadeFrame(f,190);
    for(unsigned i=0;i<Pixels;++i)if(cells[i])f[i]={35,240,90};
  }
  void orbitStep(RGB *f,bool frozen) {
    static const int8_t circle[32][2]={{7,0},{7,1},{6,3},{6,4},{5,5},{4,6},{3,6},{1,7},{0,7},{-1,7},{-3,6},{-4,6},{-5,5},{-6,4},{-6,3},{-7,1},{-7,0},{-7,-1},{-6,-3},{-6,-4},{-5,-5},{-4,-6},{-3,-6},{-1,-7},{0,-7},{1,-7},{3,-6},{4,-6},{5,-5},{6,-4},{6,-3},{7,-1}};
    fadeFrame(f,185);
    int bpm=45+int(p1)*155/4095;
    for(unsigned k=0;k<8;++k)if(orbitMask&(1u<<k)) {
      int radius=2+int(k%4)+(p2>>11);
      if(!frozen) {
        uint16_t old=orbitPhase[k];
        orbitPhase[k]=uint16_t(old+unsigned(bpm)*65536u*(k+1)/14400u);
        if(orbitPhase[k]<old){orbitFlash[k]=4;hit(k,175,k,clamp(128+circle[(old>>11)&31][0]*radius*2,0,255));}
      }
      unsigned a=orbitPhase[k]>>11; int x=7+circle[a][0]*radius/7,y=7+circle[a][1]*radius/7;
      glow(f,7,7,{15,20,40});glow(f,x,y,orbitFlash[k]?RGB{255,230,130}:RGB{uint8_t(40+k*23),uint8_t(180-k*13),255});
      if(orbitFlash[k]&&!frozen)--orbitFlash[k];
    }
  }
  static int baseTerrain(unsigned x) { int t=int((x+4)&15);return (t<8?t:16-t)*700-2800; }
  void terrainStep(RGB *f,uint8_t keys,bool frozen) {
    if(!frozen)for(unsigned i=0;i<16;++i) {
      int target=baseTerrain(i);
      for(unsigned k=0;k<8;++k)if(keys&(1u<<k)) {
        int d=absInt(int(i)-int(k*2));if(d>8)d=16-d;
        if(d<3)target+=(k&1?-1:1)*(int(p2)+600)*(3-d)/3;
      }
      terrain[i]=int16_t(clamp((int(terrain[i])*7+target)/8,-7000,7000));
    }
    if(frameNo%2==0) {
      int mean=0;for(auto h:terrain)mean+=h;mean/=16;
      for(unsigned i=0;i<16;++i)q.push({WavePoint,Terrain,uint8_t(i),0,uint16_t(int16_t(clamp((int(terrain[i])-mean)*4,-32767,32767))),0});
      q.push({WaveCommit,Terrain,0,0,0,0});
    }
    memset(f,0,sizeof(RGB)*Pixels);
    for(int x=0;x<16;++x) {
      int y=clamp(8-terrain[x]/950,0,15); glow(f,x,y,{255,180,35});
      for(int yy=y+1;yy<16;++yy)glow(f,x,yy,{uint8_t(18+(15-yy)*4),uint8_t(8+(15-yy)*2),30});
    }
  }
  void seedChemical(unsigned k) {
    for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx) {
      int i=(cy(k)+dy)*16+cx(k)+dx;chemical[page][0][i]=1800;chemical[page][1][i]=2500;
    }
  }
  void reactionStep(RGB *f,bool frozen) {
    if(!frozen) {
      // Gray-Scott, four explicit iterations per frame, periodic boundary conditions, Q12.
      int feed=110+(p1>>5),kill=180+(p2>>6);
      for(unsigned iter=0;iter<4;++iter) {
        const uint16_t *u=chemical[page][0],*v=chemical[page][1];uint16_t *un=chemical[1-page][0],*vn=chemical[1-page][1];
        for(int y=0;y<16;++y)for(int x=0;x<16;++x) {
          int i=y*16+x,a=u[i],b=v[i];
          int du=u[y*16+((x+15)&15)]+u[y*16+((x+1)&15)]+u[((y+15)&15)*16+x]+u[((y+1)&15)*16+x]-4*a;
          int dv=v[y*16+((x+15)&15)]+v[y*16+((x+1)&15)]+v[((y+15)&15)*16+x]+v[((y+1)&15)*16+x]-4*b;
          int react=((a*b)/4096*b)/4096;
          un[i]=uint16_t(clamp(a+du*655/4096-react+feed*(4096-a)/4096,0,4096));
          vn[i]=uint16_t(clamp(b+dv*328/4096+react-(feed+kill)*b/4096,0,4096));
        }
        page=1-page;
      }
    }
    const uint16_t *v=chemical[page][1];unsigned sum[8]{};
    for(int y=0;y<16;++y)for(int x=0;x<16;++x) {
      int i=y*16+x,a=clamp(v[i]/8,0,255);
      f[i]={uint8_t(a),uint8_t(a*3/5),uint8_t(clamp(a*2,0,255))};sum[region(x,y)]+=v[i];
    }
    if(frameNo%3==0)for(unsigned k=0;k<8;++k)q.push({Morph,Reaction,uint8_t(k),0,uint16_t(clamp(int(sum[k]/16),0,4095)),0});
  }
  void sandStep(RGB *f,uint8_t keys,bool frozen) {
    if(!frozen) {
      unsigned moves[8]{};
      if(frameNo%unsigned(2+(4095-p2)/700)==0)for(unsigned k=0;k<8;++k)if(keys&(1u<<k))cells[clamp(cx(k)+int(randomWord()%3)-1,0,15)]=uint8_t(k+1);
      for(int y=14;y>=0;--y)for(int col=0;col<16;++col) {
        int x=(frameNo&1)?15-col:col,i=y*16+x;if(!cells[i])continue;
        int next=(y+1)*16+x;
        if(cells[next]) {
          int d=(randomWord()&1)?1:-1;int a=x+d,b=x-d;
          if(a>=0&&a<16&&!cells[(y+1)*16+a])next=(y+1)*16+a;
          else if(b>=0&&b<16&&!cells[(y+1)*16+b])next=(y+1)*16+b;
          else continue;
        }
        ++moves[region(x,y)];cells[next]=cells[i];cells[i]=0;
      }
      if(frameNo%4==0)for(unsigned k=0;k<8;++k)if(moves[k])hit(k,clamp(90+int(moves[k])*8,0,210),k,cx(k)*17);
    }
    for(unsigned i=0;i<Pixels;++i) {
      int a=cells[i];f[i]=a?RGB{uint8_t(150+a*12),uint8_t(70+a*13),uint8_t(18+a*4)}:RGB{0,0,0};
    }
  }
  void updateLogic() {
    unsigned shift=1+(logicScroll&3);uint8_t rot=uint8_t((unsigned(logicBits)<<shift)|(logicBits>>(8-shift)));
    switch(p2>>10){case 0:logicWord=uint8_t(logicBits^rot);break;case 1:logicWord=uint8_t(logicBits&rot);break;case 2:logicWord=uint8_t(logicBits|rot);break;default:logicWord=logicBits?uint8_t(~rot):0;break;}
    q.push({LogicWord,Logic,0,0,logicWord,0});
  }
  void logicStep(RGB *f,bool frozen) {
    unsigned period=3+(4095-p1)/256;
    if(!frozen&&++periodCounter>=period){periodCounter=0;++logicScroll;updateLogic();
      memmove(f+3*16,f+2*16,sizeof(RGB)*13*16);
      for(unsigned x=0;x<16;++x)f[32+x]=(logicWord&(1u<<(x/2)))?RGB{20,195,120}:RGB{3,12,18};
    }
    for(unsigned x=0;x<16;++x) {
      f[x]=(logicBits&(1u<<(x/2)))?RGB{255,100,15}:RGB{20,8,2};
      f[16+x]=(logicWord&(1u<<(x/2)))?RGB{60,160,255}:RGB{5,15,20};
    }
  }
  void matrixStep(RGB *f,bool frozen) {
    unsigned bpm=45+unsigned(p1)*155/4095, period=900/bpm;
    if(!frozen&&++periodCounter>=period) {
      periodCounter=0;stepIndex=uint8_t((stepIndex+1)&15);
      for(unsigned k=0;k<8;++k)if((matrix[k]&(1u<<stepIndex))&&(randomWord()&255u)<=128u+(p2>>5))hit(k,210,k,cx(k)*17);
    }
    for(unsigned y=0;y<16;++y)for(unsigned x=0;x<16;++x) {
      bool on=(matrix[y/2]&(1u<<x))!=0;
      bool cursor=x==stepIndex;
      f[y*16+x]=on?(cursor?RGB{255,245,200}:RGB{uint8_t(80+(y/2)*20),50,uint8_t(220-(y/2)*20)}):
        (cursor?RGB{20,45,60}:RGB{uint8_t(x%4==0?9:3),3,9});
    }
  }
public:
  explicit ExtraVisual(Queue &queue):q(queue){}
  void select(Mode m) {
    mode=m;frameNo=0;periodCounter=0;dotHead=0;page=0;stepIndex=0;orbitMask=logicBits=logicWord=logicScroll=0;
    memset(dots,0,sizeof dots);memset(cells,0,sizeof cells);memset(nextCells,0,sizeof nextCells);
    memset(orbitPhase,0,sizeof orbitPhase);memset(orbitFlash,0,sizeof orbitFlash);memset(matrix,0,sizeof matrix);
    for(unsigned i=0;i<16;++i)terrain[i]=int16_t(baseTerrain(i));
    memset(chemical,0,sizeof chemical);
    for(unsigned p=0;p<2;++p)for(unsigned i=0;i<Pixels;++i)chemical[p][0][i]=4096;
  }
  void params(uint16_t a,uint16_t b) {p1=a;p2=b;if(mode==Logic)updateLogic();}
  void key(unsigned k,bool down) {
    if(mode==Terrain) {q.push({down?NoteOn:NoteOff,Terrain,uint8_t(k),220,0,0});return;}
    if(!down)return;
    switch(mode) {
      case Particle:spawn(k,false);break;
      case Rain:spawn(k,true);break;
      case Cell:seedCell(k);break;
      case Orbit:orbitMask^=uint8_t(1u<<k);if(orbitMask&(1u<<k)){orbitPhase[k]=uint16_t(k*8192);orbitFlash[k]=4;hit(k,180,k,cx(k)*17);}break;
      case Reaction:seedChemical(k);break;
      case Sand:cells[cx(k)]=uint8_t(k+1);break;
      case Logic:logicBits^=uint8_t(1u<<k);updateLogic();break;
      case Matrix:matrix[k]^=uint16_t(1u<<stepIndex);if(matrix[k]&(1u<<stepIndex))hit(k,225,k,cx(k)*17);break;
      default:break;
    }
  }
  void step(RGB *f,uint8_t keys,bool frozen) {
    if(!frozen)++frameNo;
    switch(mode) {
      case Particle:particleStep(f,keys,frozen,false);break;
      case Cell:cellStep(f,frozen);break;
      case Orbit:orbitStep(f,frozen);break;
      case Terrain:terrainStep(f,keys,frozen);break;
      case Rain:particleStep(f,keys,frozen,true);break;
      case Reaction:reactionStep(f,frozen);break;
      case Sand:sandStep(f,keys,frozen);break;
      case Logic:logicStep(f,frozen);break;
      case Matrix:matrixStep(f,frozen);break;
      default:break;
    }
  }
};
