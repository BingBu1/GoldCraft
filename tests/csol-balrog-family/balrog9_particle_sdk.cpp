// SPDX-License-Identifier: GPL-3.0-or-later
// Execute every existing B7/B3/shared pool test, then B9's original numeric oracle.
#define CSOL_BALROG7_PARTICLE_NO_MAIN
#include "balrog7.cpp"
#undef CSOL_BALROG7_PARTICLE_NO_MAIN
#include <fstream>
#include "../../native/csol/scenario/bosses/oberon_combat.cpp"
namespace b9_test {
using namespace test;
float Float(std::istream& in){std::uint32_t bits{};if(!(in>>bits))throw std::runtime_error("truncated B9 original float");return std::bit_cast<float>(bits);}
void Match(std::istream& in,float actual){Check(std::bit_cast<std::uint32_t>(actual)==std::bit_cast<std::uint32_t>(Float(in)),"B9 original field and triangle exact comparison");}
void Cases(const char* file)
{
 std::ifstream input(file);if(!input)throw std::runtime_error("missing original B9 inputs");
 b7::Particle particle;unsigned cases{},ticks{};char tag;
 while(input>>tag)
 {
  if(tag=='C')
  {
   std::string hex;input>>hex;auto bytes=bcs_test::Decode(hex);auto event=b7::Read(bytes);
   Check(event&&event->knife,"separate B9 contract recognized");
   b7_test::FreshB7();Send(bytes);Frame(10.01f);particle=b7_test::Active();
   Check(particle.knife&&particle.growth==6,"actual public pool creates original B9 profile");
   auto malformed=bytes;malformed.back()=1;Check(!b7::Read(malformed),"B9 trailing field is strict");
   malformed=bytes;malformed.pop_back();Check(!b7::Read(malformed),"truncated B9 rejected");
   engine.pfnAngleVectors=[](const float*,float* f,float* r,float* u){for(unsigned a=0;a<3;++a){f[a]=a==0;r[a]=a==1?-1.f:0.f;u[a]=a==2;}};
   Check(loadCalls==1&&modelCalls==1&&rngCalls==4,"B9 shares cold resource and original RNG path");++cases;
  }
  else if(tag=='P'){Match(input,particle.born);Match(input,particle.die);}
  else if(tag=='T')
  {
   int frame,vertices;input>>frame>>vertices;const float now=Float(input),previous=Float(input);
   b7::Tick(particle,now,previous,800.f,1);Check(particle.frame==frame,"original B9 frame");
   for(float v:particle.origin)Match(input,v);for(float v:particle.velocity)Match(input,v);
   Match(input,particle.size);Match(input,particle.alpha);Match(input,particle.die);
   clockNow=now;ClearDraw();Slot slot;slot.particle=B7Particle{particle};slot.model=&b7_test::b7Models[particle.sprite];slot.angles={0,0,1};
   ParticleHost{epoch}.Draw(slot);Check(int(positions.size()*3)==vertices,"original B9 draw death boundary");
   for(const auto& vertex:positions)for(float v:vertex)Match(input,v);
   Check(loadCalls==1&&modelCalls==1,"B9 update and draw never reload resources");++ticks;
  }
  else throw std::runtime_error("invalid B9 record");
 }
 Check(cases==2&&ticks==20,"both original B9 selectors and all sampled ages");
 ResetParticleEffects();Check(!particlePool.ActiveCount()&&!Pending(),"B9 clears with existing video/map epoch");
}
}
int main(int argc,char** argv)
{
 if(argc!=2)return 2;b7_test::Cases();bcs_test::Cases();if(CsolPreviousParticleRegressionMain(1,argv))return 1;
 try{b9_test::Cases(argv[1]);std::cout<<"{\"checks\":"<<test::checks<<",\"failures\":0,\"originalCases\":2,\"originalTicks\":20}\n";return 0;}
 catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
