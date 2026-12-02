// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../native/csol/weapons/balrog1_particle.hpp"
#include <fstream>
#include <iostream>
#include <vector>
#include <string>
namespace {
namespace b=csol::balrog1_particles;
unsigned checks{},failures{};
void Check(bool good,const char* label){++checks;if(!good){++failures;std::cerr<<"FAIL "<<label<<'\n';}}
float Float(std::istream& in){std::uint32_t bits{};if(!(in>>bits))throw std::runtime_error("truncated original float");return std::bit_cast<float>(bits);}
void Match(std::istream& in,float actual,const char* label){const float expected=Float(in);Check(std::bit_cast<std::uint32_t>(actual)==std::bit_cast<std::uint32_t>(expected),label);}
struct Random{unsigned at{};float operator()(float low,float high){constexpr float values[]{.25f,-.75f,.5f,1.25f};Check(at<4 && low==(at==3?1.f:-1.f)&&high==(at==3?1.5f:1.f),"original factory RNG order and arguments");return values[at++%4];}};
struct World{csol::teddy_blackhole_smoke::Trace operator()(int hull,const b::Vec3& start,const b::Vec3& end,int flags,int ignore){Check(hull==2&&flags==10&&ignore==-1,"original smoke trace contract");return {1.f,end,{0,0,1},0};}};
}
int main(int argc,char** argv)
{
 try{
  if(argc!=2)return 2;std::ifstream input(argv[1]);if(!input)throw std::runtime_error("missing original replay input");
  b::Emitter emitter;b::Particle particle;char tag;unsigned cases{},ticks{};
  while(input>>tag){
   if(tag=='C'){
    std::string hex;input>>hex;std::vector<std::uint8_t> bytes;
    for(std::size_t i=0;i<hex.size();i+=2)bytes.push_back(std::uint8_t(std::stoul(hex.substr(i,2),nullptr,16)));
    const auto parsed=b::Read(bytes);Check(bool(parsed),"actual MP payload accepted");if(!parsed)return 1;emitter=*parsed;
    auto invalid=bytes;invalid.pop_back();Check(!b::Read(invalid),"truncated network payload rejected");invalid=bytes;invalid.push_back(0);Check(!b::Read(invalid),"extended network payload rejected");++cases;
   }else if(tag=='P'){
    const float born=Float(input),die=Float(input);Random random;particle=b::Spawn(emitter,born,born,random);
    Check(particle.die==die,"original particle lifetime");
    for(float v:particle.origin)Match(input,v,"original birth position");for(float v:particle.velocity)Match(input,v,"original velocity RNG");
    Match(input,particle.size,"original initial size");Match(input,particle.alpha,"original initial alpha");
   }else if(tag=='T'){
    int frame,vertexCount;input>>frame>>vertexCount;const float now=Float(input),previous=Float(input);World world;
    b::Tick(particle,now,previous,800.f,emitter.Frames(),world);Check(particle.frame==frame,"original frame");
    for(float v:particle.origin)Match(input,v,"original updated position");for(float v:particle.velocity)Match(input,v,"original gravity");
    Match(input,particle.size,"original growth");Match(input,particle.alpha,"original alpha");Match(input,particle.die,"original death clock");Match(input,particle.roll,"original roll");
    const auto vertices=csol::teddy_sparks::Corners(particle,{0,-1,0},{0,0,1});
    Check(vertexCount==(particle.die==now?0:12),"original draw suppresses exact death clock");
    if(vertexCount)for(const auto& vertex:vertices)for(float v:vertex)Match(input,v,"original draw vertex");++ticks;
   }else throw std::runtime_error("invalid original record");
  }
  Check(cases==8&&ticks==88,"all original base blue and RNG cases");
  std::cout<<"{\"checks\":"<<checks<<",\"failures\":"<<failures<<",\"cases\":"<<cases<<",\"ticks\":"<<ticks<<"}\n";return failures?1:0;
 }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}
}
