#include "talkputer_types.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>
using namespace std;
using Bytes = vector<uint8_t>;
map<string,Bytes> disk;
bool full=false, locked=false, failCommit=false;
enum {FILE_READ, FILE_WRITE};
struct File {
  Bytes* b;
  size_t pos=0;
  File(Bytes* data):b(data){}
  operator bool() const { return b; }
  size_t size(){return b->size();}
  size_t position(){return pos;}
  size_t available(){return size()-pos;}
  void close(){b=nullptr;}
  bool seek(size_t n){if(n>size())return false; pos=n;return true;}
  size_t read(uint8_t* p,size_t n){
    n=min(n,available()); if(n) memcpy(p,b->data()+pos,n);pos+=n;return n;
  }
  size_t write(const uint8_t* p,size_t n){
    if(full) n/=2;
    b->resize(max(size(),pos+n));memcpy(b->data()+pos,p,n);pos+=n;return n;
  }
};
struct Card {
  bool exists(string p){return disk.count(p);}
  File open(string p,int mode){
    if(mode==FILE_WRITE)disk[p].clear();
    return File(exists(p)?&disk[p]:nullptr);
  }
  bool remove(string p){return !locked && disk.erase(p);}
  bool rename(string a,string b){
    if(!exists(a)||exists(b)||(failCommit && a.find(".part")!=string::npos))return false;
    disk[b]=disk[a];disk.erase(a);return true;
  }
} SD;
string title;
void bubble(const char* t,const char*,int,int=0){title=t;}
void scanTapes(){}
void stopPlayback(){}
uint32_t millis(){return 100;}
uint32_t esp_random(){static uint32_t seed=123;return seed+=21567;}
vector<int16_t> played;
struct Device {
  struct Audio {
    int isPlaying(int){return 0;}
    void playRaw(int16_t* p,size_t n,int,bool,int,int,bool){
      played.insert(played.end(),p,p+n);
      assert(played.size()<960000);
    }
  } Speaker;
} M5Cardputer;
#include "sketch.inc"

int main(){
  int16_t samples[20000];
  recBuf=samples; recCap=20000; recLen=4000; sdOK=true;
  for(int i=0;i<4000;i++) samples[i]=i*11-22000;
  string path="/Talkputer/TAKE_001.wav";
  saveTake(false);
  Bytes wav=disk.at(path);
  char msg[64];
  memset(samples,0,sizeof samples);
  assert(loadWav(path.c_str(),msg,sizeof msg));
  assert(recLen==4000 && !memcmp(samples,wav.data()+44,8000));
  for(int fx=0;fx<=FX_COUNT;fx++){
    if(fx==FX_COUNT){
      CustomFx c={"MIX",0.7f,1,1,1,1,1,true};
      customs[nCustom++]=c;
    }
    curFx=fx;
    for(float speed:{0.5f,1.f,2.f}){
      speedKnob=speed;disk.clear();played.clear();
      resetPlayer(false);pumpPlayback();saveTake(true);
      assert(disk.size()==1 && !played.empty());
      Bytes& out=disk.begin()->second;
      assert(out.size()==44+played.size()*2 && get32(out.data()+40)==played.size()*2);
      assert(!memcmp(out.data()+44,played.data(),played.size()*2));
    }
  }
  puts("PASS clean round trip and 33 playback/export comparisons");
  disk.clear();
  for(int i=1;i<=999;i++){
    char name[48];snprintf(name,sizeof name,"/Talkputer/TAKE_%03d.wav",i);
    disk[name]={42};
  }
  auto before=disk; saveTake(false);assert(disk==before && title=="NO FREE NUMBER");
  disk.clear();full=true;saveTake(false);assert(disk.empty() && title=="SAVE FAILED");
  full=false;
  CustomFx c=customs[0];assert(writeCustomEffect(c));before=disk;c.rate=1.7f;
  full=true;assert(!writeCustomEffect(c) && disk==before);full=false;
  failCommit=true;assert(!writeCustomEffect(c) && disk==before);failCommit=false;
  assert(writeCustomEffect(c) && disk!=before && disk.size()==1);
  nTapes=2;strcpy(tapeNames[0],"A.wav");strcpy(tapeNames[1],"B.wav");
  disk["/Talkputer/B.wav"]=wav;
  Keys del={},down={};del.del=true;down.ch[0]='.';down.n=1;
  filesInput(del);filesInput(down);filesInput(del);assert(title=="DELETE IT?");
  locked=true;filesInput(del);assert(title=="DELETE FAILED");locked=false;
  filesInput(del);filesInput(del);assert(title=="DELETED" && !disk.count("/Talkputer/B.wav"));
  puts("PASS full numbering, short writes, effect rollback and delete confirmation");
  disk[path]=wav;disk[path].pop_back();
  auto oldLen=recLen;auto oldSample=samples[0];
  assert(!loadWav(path.c_str(),msg,sizeof msg) && recLen==oldLen && samples[0]==oldSample);
  for(unsigned rate:{4000u,11025u,16000u,44100u,48000u}){
    for(int channels:{1,2})for(int bits:{8,16}){
      int frame=channels*bits/8;
      Bytes data(44+rate*frame,0);
      auto h=data.data();wavHeader(h,rate*frame);
      put16(h+22,channels);put32(h+24,rate);put32(h+28,rate*frame);
      put16(h+32,frame);put16(h+34,bits);
      for(size_t i=44;i<data.size();i+=frame){
        if(bits==8)data[i]=132;else put16(h+i,1024);
        if(channels==2 && bits==8)data[i+1]=128;
      }
      disk[path]=data;
      assert(loadWav(path.c_str(),msg,sizeof msg) && recLen==16000);
      for(size_t i=0;i<recLen;i++)assert(samples[i]==1024/channels);
      recCap=15999;
      assert(loadWav(path.c_str(),msg,sizeof msg) && recLen==15999 && strstr(msg,"tape full"));
      recCap=20000;
    }
  }
  // A stereo ramp tests interpolation phase, channel mixing and buffer boundaries.
  Bytes ramp(44+44100*4);
  wavHeader(ramp.data(),44100*4);
  put16(ramp.data()+22,2);put32(ramp.data()+24,44100);
  put32(ramp.data()+28,176400);put16(ramp.data()+32,4);
  for(int i=0;i<44100;i++){
    put16(ramp.data()+44+i*4,i-23000);
    put16(ramp.data()+46+i*4,i-21000);
  }
  disk[path]=ramp;
  assert(loadWav(path.c_str(),msg,sizeof msg) && recLen==16000);
  for(int i=0;i<16000;i++){
    int expected=int(i*44100.0/16000-22000);
    assert(abs(int(samples[i])-expected)<=1);
  }
  puts("PASS 44.1 kHz stereo ramp phase and channel averaging");
  puts("PASS truncated input and 20 WAV formats at full and limited capacity");
}
