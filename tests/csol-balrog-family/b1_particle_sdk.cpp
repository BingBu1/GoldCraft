// SPDX-License-Identifier: GPL-3.0-or-later
// Reuse the existing actual-runtime SDK fixture without copying its source.
#define main ExistingParticleCases
#include "../csol-teddy-sparks/client.cpp"
#undef main
namespace {
using namespace csol::client;
model_t originalB1Models[3]{};
decltype(engine.pfnSPR_Load) priorSpriteLoad{};
decltype(engine.GetSpritePointer) priorSpritePointer{};
void PrepareB1()
{
    test::Fresh();
    for(unsigned i=0;i<3;++i){originalB1Models[i]={};originalB1Models[i].type=mod_sprite;originalB1Models[i].numframes=i==2?39:18;}
    priorSpriteLoad=engine.pfnSPR_Load;priorSpritePointer=engine.GetSpritePointer;
    engine.pfnSPR_Load=[](const char* name){
        for(unsigned i=0;i<b1::Sprites.size();++i)if(name==b1::Sprites[i])
        {++test::loadCalls;test::ResetCallback("load");return int(20+i);}
        return priorSpriteLoad(name);};
    engine.GetSpritePointer=[](int handle)->const model_t*{
        if(handle<20||handle>22)return priorSpritePointer(handle);
        ++test::modelCalls;test::ResetCallback("model");return test::noModel?nullptr:&originalB1Models[handle-20];};
    test::triangles.SpriteTexture=[](model_t* model,int frame){
        for(unsigned i=0;i<3;++i)if(model==&originalB1Models[i]){test::binds.push_back({int(i+20),frame});return 1;}
        test::binds.push_back({int(model-test::models),frame});return 1;};
}
}
int main(int argc,char** argv)
{
    if(argc!=2)return 2;
    if(ExistingParticleCases(1,argv)!=0)return 1;
    try{
        std::ifstream input(argv[1]);if(!input)throw std::runtime_error("missing original packet fixture");
        std::string line;unsigned packets{};std::vector<std::uint8_t> first;
        while(std::getline(input,line)){
            if(!line.starts_with("C "))continue;
            auto bytes=test::HexPacket(line.substr(2));const auto event=b1::Read(bytes);test::Check(bool(event),"original B1 input");
            PrepareB1();test::Check(Receive("TempEmit",int(bytes.size()),bytes.data())==1&&test::Pending()==1,"actual B1 Receive and shared Add");
            test::Check(test::loadCalls==1&&test::modelCalls==1&&!test::rngCalls,"cold B1 resource preparation only");
            test::Frame(10);test::Check(!particlePool.ActiveCount(),"original strict emitter time");
            test::Frame(10.01f);test::Check(particlePool.ActiveCount()==1,"actual B1 Frame creates correct particle type");
            auto visit=[&](const Slot& slot){const auto* p=std::get_if<B1Particle>(&slot.particle);test::Check(p&&p->value.sprite==event->sprite,"exact runtime B1 sprite");};particlePool.VisitActive(visit);
            DrawParticleEffects();test::Check(test::begins==1&&test::ends==1&&test::vertices==4,"actual B1 transparent draw");
            if(event->Smoke())test::Check(test::traceCalls==1&&test::hullCalls==1,"actual smoke trace callbacks");
            for(int i=1;i<event->Count();++i)test::Frame(10.01f+float(i)*.11f);
            test::Check(particlePool.ActiveCount()==std::size_t(event->Count()),"actual original 1 or4 emissions");
            test::Check(test::loadCalls==1&&test::modelCalls==1,"no repeated particle frame resource calls");
            ResetParticleEffects();test::Check(!particlePool.ActiveCount()&&!test::Pending(),"B1 map reset clears owned particles and emitters");
            PrepareB1();auto malformed=bytes;malformed.pop_back();test::Check(Receive("TempEmit",int(malformed.size()),malformed.data())==1&&!test::Pending(),"owned malformed B1 payload stops before resources");
            test::Check(!test::loadCalls&&!test::modelCalls,"malformed B1 does no resource work");
            PrepareB1();originalB1Models[event->sprite].numframes=1;Receive("TempEmit",int(bytes.size()),bytes.data());test::Frame(10.01f);
            test::Check(!particlePool.ActiveCount(),"incorrect original sprite frame count rejects emission");
            PrepareB1();Receive("TempEmit",int(bytes.size()),bytes.data());test::resetRandom=true;test::Frame(10.01f);
            test::Check(!particlePool.ActiveCount()&&!test::Pending(),"callback epoch change cancels B1 creation");
            if(first.empty())first=bytes;++packets;
        }
        PrepareB1();Receive("TempEmit",int(first.size()),first.data());auto spark=test::Packet();test::Send(spark);test::Frame(10.01f);
        test::Check(particlePool.ActiveCount()==2,"B1 and existing sparks coexist in one bounded pool");
        test::Check(packets==8,"all original B1 payload variants");
        std::cout<<"{\"checks\":"<<test::checks<<",\"failures\":0,\"packets\":"<<packets<<"}\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
