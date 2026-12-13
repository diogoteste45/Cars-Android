#pragma once
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <string>
#include <map>
#include <vector>
#include <ctime>
namespace cars::perf {
enum Kind {Guest,Interpreter,Hle,Lock,Vertex,Draw,Present,Audio,Video,Count};
inline std::atomic<unsigned> phase{0};
using Tick=long long;
inline Tick wall(){return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();}
inline Tick cpu(){timespec t{};clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t);return t.tv_sec*1000000000LL+t.tv_nsec;}
struct Profile {
 std::string path;
 FILE* out=nullptr;
 Tick start=0,prev=0,last=0,total[Count]{},present=0;
 Kind active=Guest;
 std::map<unsigned,unsigned> samples[4];
 ~Profile(){if(out)std::fclose(out);}
 void begin(std::string dir){
  path=dir;
  out=std::fopen((dir+"/perfil-quadro.tsv").c_str(),"w");
  if(!out)return;
  std::fprintf(out,"quadro\tfase\tquadro_ms\tgerado_residual_cpu\tinterpretador_cpu\thle_cpu\tlock_copia_cpu\tvertices_cpu\tenvio_cpu\tpresent_cpu\taudio_cpu\tvideo_cpu\tpresent_parede_ms\tgpu_ms\n");
  start=wall();prev=last=cpu();phase=0;
 }
 void change(Kind next){
  auto now=cpu();total[active]+=now-last;last=now;active=next;
 }
 void sample(unsigned ip){
  if(!out)return;
#if __has_include("profile_ranges.inc")
  static constexpr unsigned starts[]={
#include "profile_ranges.inc"
  };
  auto it=std::upper_bound(std::begin(starts),std::end(starts),ip);
  if(it!=std::begin(starts)&&ip-it[-1]<4096)ip=it[-1];
#endif
  ++samples[phase.load()%4][ip];
 }
 void frame(unsigned id){
  if(!out)return;
  change(Guest);
  auto now=wall();const unsigned p=total[Video]>0?3:phase.load()%4;
  std::fprintf(out,"%u\t%u\t%.3f",id,p,(now-start)/1e6);
  for(auto& v:total){std::fprintf(out,"\t%.3f",v/1e6);v=0;}
  std::fprintf(out,"\t%.3f\tNA\n",present/1e6);
  if(id%30==0||now-start>100000000)std::fflush(out);
  if(id%120==0||now-start>500000000){
   auto tmp=path+"/perfil-funcoes.tmp";
   if(auto f=std::fopen(tmp.c_str(),"w")){
    std::fputs("fase\tinicio_estimado\tamostras\tms_estimados_2ms\n",f);
    for(unsigned i=0;i<4;++i){
     std::vector<std::pair<unsigned,unsigned>> rows;
     for(auto [ip,n]:samples[i])rows.emplace_back(n,ip);
     std::sort(rows.rbegin(),rows.rend());
     for(auto [n,ip]:rows)std::fprintf(f,"%u\t%08x\t%u\t%u\n",i,ip,n,n*2);
    }
    std::fclose(f);std::rename(tmp.c_str(),(path+"/perfil-funcoes.tsv").c_str());
   }
  }
  start=now;present=0;last=cpu();
 }
};
inline thread_local Profile profile;
struct Scope {
 Kind old;
 explicit Scope(Kind k):old(profile.active){if(profile.out)profile.change(k);}
 ~Scope(){if(profile.out)profile.change(old);}
};
}
