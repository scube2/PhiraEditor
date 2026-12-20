#include <windows.h>
#include <cstdio>
#include <cmath>
#include <vector>
#include <cstdint>
#include <string>
static const double PI=3.14159265358979323846;
static unsigned int rng=0x1234567u;
static float rf(){ rng=rng*1664525u+1013904223u; return ((float)((rng>>8)&0xFFFF)/32767.5f)-1.0f; }
static void writeWav(const wchar_t* path,const std::vector<int16_t>& pcm,int sr,int ch){
  FILE* f=_wfopen(path,L"wb"); if(!f) return;
  unsigned int dataSize=(unsigned int)(pcm.size()*2), riffSize=36+dataSize;
  fwrite("RIFF",1,4,f); fwrite(&riffSize,4,1,f); fwrite("WAVEfmt ",1,8,f);
  unsigned int fmtSize=16; fwrite(&fmtSize,4,1,f); unsigned short tag=1; fwrite(&tag,2,1,f); unsigned short c=(unsigned short)ch; fwrite(&c,2,1,f);
  unsigned int r=(unsigned int)sr; fwrite(&r,4,1,f); unsigned int br=r*c*2; fwrite(&br,4,1,f); unsigned short ba=(unsigned short)(c*2); fwrite(&ba,2,1,f); unsigned short bits=16; fwrite(&bits,2,1,f);
  fwrite("data",1,4,f); fwrite(&dataSize,4,1,f); fwrite(&pcm[0],2,pcm.size(),f); fclose(f);
}
int wmain(int argc,wchar_t**argv){
  if(argc<2) return 1; std::wstring dir=argv[1];
  const int SR=44100;
  for(int kind=0;kind<3;kind++){
    int n=kind==0?(int)(SR*0.085):(kind==1?(int)(SR*0.060):(int)(SR*0.130));
    std::vector<int16_t> out((size_t)n*2); float lp=0;
    for(int i=0;i<n;i++){
      double t=(double)i/SR; float v=0;
      if(kind==0){ float env=(float)exp(-t/0.010), env2=(float)exp(-t/0.022); float nz=rf();
        v=(float)sin(2*PI*1750*t)*env*0.55f+(float)sin(2*PI*430*t)*env2*0.35f+nz*env*0.35f; }
      else if(kind==1){ float env=(float)exp(-t/0.007); v=(float)sin(2*PI*1100*t)*env*0.40f+rf()*env*0.18f; }
      else { float env=(float)exp(-t/0.035); double freq=2600-1700*(t/0.130); lp+=0.35f*(rf()-lp);
        v=(float)sin(2*PI*freq*t)*env*0.45f+lp*env*0.5f+(float)sin(2*PI*700*t)*(float)exp(-t/0.02)*0.25f; }
      if(v>0.98f)v=0.98f; if(v<-0.98f)v=-0.98f; int16_t s=(int16_t)(v*30000.0f); out[(size_t)i*2]=s; out[(size_t)i*2+1]=s;
    }
    const wchar_t* names[3]={L"\\click.wav",L"\\drag.wav",L"\\flick.wav"};
    writeWav((dir+names[kind]).c_str(),out,SR,2);
  }
  wprintf(L"done\n"); return 0;
}

