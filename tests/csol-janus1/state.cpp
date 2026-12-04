// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../native/csol/weapons/janus1_state.hpp"
#include <array>
#include <bit>
#include <cstdint>
#include <fstream>
#include <iostream>
namespace {
using namespace csol::janus1;
unsigned checks{},failures{};
void Check(bool value,const char* what,unsigned row){++checks;if(!value){++failures;std::cerr<<"row "<<row<<' '<<what<<'\n';}}
void Run(const char* path){
 std::ifstream input(path,std::ios::binary);if(!input)throw std::runtime_error("sealed original vectors missing");
 std::array<std::uint32_t,21> g{};unsigned row{};
 while(input.read(reinterpret_cast<char*>(g.data()),sizeof(g))){
  State s;s.mode=static_cast<Mode>(g[1]);s.clip=int(g[2]);s.counter=std::bit_cast<float>(g[3]);s.deadline=std::bit_cast<float>(g[5]);
  const float now=std::bit_cast<float>(g[4]);Effects fx;bool result{};
  switch(g[0]){case 0:result=Update(s,now,fx);break;case 1:Secondary(s,now,fx);break;case 2:Idle(s,now,fx);break;
    case 3:Primary(s,now,int(g[6]),fx);break;case 4:Holster(s,fx);break;case 5:Reset(s);break;default:throw std::runtime_error("unknown original entry");}
  const std::array<std::uint32_t,8> actual{std::uint32_t(s.mode),std::uint32_t(s.clip),std::bit_cast<std::uint32_t>(s.counter),
    std::bit_cast<std::uint32_t>(s.deadline),std::bit_cast<std::uint32_t>(s.primary),std::bit_cast<std::uint32_t>(s.secondary),
    std::bit_cast<std::uint32_t>(s.idle),std::uint32_t(s.special)};
  for(unsigned n=0;n<actual.size();++n){if(actual[n]!=g[7+n])std::cerr<<"field "<<n<<" got="<<actual[n]<<" expected="<<g[7+n]<<'\n';Check(actual[n]==g[7+n],"state bits",row);}
  Check(fx.animation==int(g[15]),"animation",row);Check(fx.playerAnimation==int(g[16]),"player animation",row);
  Check(fx.playbackAnimation==int(g[17]),"event animation",row);Check(fx.empty==bool(g[18]),"empty sound request",row);
  Check(fx.baseHolster==bool(g[19]),"base holster boundary",row);if(g[0]==0)Check(result==bool(g[20]),"update return",row);++row;
 }
 Check(input.eof()&&input.gcount()==0&&row==432,"all original cases",row);
 std::cout<<"{\"checks\":"<<checks<<",\"failures\":"<<failures<<",\"cases\":"<<row<<"}\n";
}
}
int main(int argc,char** argv){if(argc!=2)return 2;try{Run(argv[1]);return failures?1:0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}}
