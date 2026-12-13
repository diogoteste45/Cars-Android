#include "frame_profile.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
int main(int argc,char** argv){
 if(argc!=2)return 1;
 using namespace cars::perf;
 std::filesystem::create_directories(argv[1]);
 profile.begin(argv[1]);
 for(unsigned f=1;f<=120;f++){
  phase=(f-1)/30;
  profile.sample(12345);
  {Scope call(Hle);Scope work(Draw);}
  {Scope code(Interpreter);Scope geom(Vertex);}
  profile.frame(f);
 }
 if(!profile.out)return 2;
 std::fflush(profile.out);
 std::ifstream in(std::string(argv[1])+"/perfil-quadro.tsv");
 std::string line;
 unsigned n=0;
 while(std::getline(in,line)){
  if(std::count(line.begin(),line.end(),'\t')!=13)return 3;
  n++;
 }
 std::cout<<n<<" rows incl header\n";
 return n!=121;
}
