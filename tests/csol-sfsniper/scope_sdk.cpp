// SPDX-License-Identifier: GPL-3.0-or-later
// Compare the actual production geometry and clock against the separately
// replayed original instructions. Renderer compilation is recorded separately.
#include "../../native/csol/weapons/sfsniper_scope.hpp"
#include <array>
#include <stdexcept>
#include <bit>
#include <fstream>
#include <iostream>
namespace {unsigned checks{},failures{};
void Check(bool v,const char* label){++checks;if(!v){++failures;if(failures<20)std::cerr<<"FAIL "<<checks<<' '<<label<<'\n';}}
}
int main(int argc,char** argv){try{
 if(argc!=2)throw std::runtime_error("pass original vectors");std::ifstream input(argv[1]);if(!input)throw std::runtime_error("missing vectors");
 csol::sfsniper::scope::Clock clock;char tag;unsigned geometry{},clocks{};
 while(input>>tag){if(tag=='G'){
  int width,height,expanded;input>>width>>height>>expanded;const auto g=csol::sfsniper::scope::Geometry(width,height,expanded!=0);
  const std::array<std::uint32_t,16> actual{unsigned(g.left),unsigned(g.right),unsigned(g.top),unsigned(g.bottom),unsigned(g.cx),unsigned(g.cy),
   unsigned(g.movie.x),unsigned(g.movie.y),unsigned(g.movie.width),unsigned(g.movie.height),
   unsigned(g.target.x),unsigned(g.target.y),unsigned(g.target.width),unsigned(g.target.height),std::bit_cast<unsigned>(g.sx),std::bit_cast<unsigned>(g.sy)};
  for(const auto value:actual){long long expected;input>>expected;Check(value==static_cast<unsigned>(expected),"original layout integer/float bits");}++geometry;
 }else if(tag=='S'){unsigned time;input>>time;clock.Start(std::bit_cast<float>(time));}
 else if(tag=='C'){unsigned now,frame,elapsed;input>>now>>frame>>elapsed;clock.Advance(std::bit_cast<float>(now));
  Check(clock.Frame()==int(frame),"original Bink frame");Check(std::bit_cast<unsigned>(clock.Elapsed())==elapsed,"original Bink elapsed bits");++clocks;
 }else throw std::runtime_error("unknown vector kind");}
 Check(geometry==22&&clocks==1800,"complete original vector corpus");
 csol::sfsniper::scope::TargetState target;
 Check(target.Expanded(1,true,true),"first original target expands");Check(target.Expanded(1.025f,true,true),"target first50ms remains expanded");
 Check(!target.Expanded(1.05f,true,true),"target contracts at deadline equality");Check(!target.Expanded(2,true,true),"target remains contracted");
 Check(!target.Expanded(3,true,false),"lost target resets next acquisition");Check(target.Expanded(4,true,true),"next acquisition expands once");
 Check(!target.Expanded(5,false,true),"unzoom resets target acquisition");Check(target.Expanded(6,true,true),"rezoom has fresh original target transition");
 std::cout<<"{\"checks\":"<<checks<<",\"failures\":"<<failures<<"}\n";return failures?1:0;
 }catch(const std::exception& e){std::cerr<<e.what()<<'\n';std::cout<<"{\"checks\":0,\"failures\":1}\n";return 2;}}
