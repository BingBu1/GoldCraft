// SPDX-License-Identifier: GPL-3.0-or-later
// Drives the real CSOWpnCur, HUD_PostRunCmd and animation reconciliation.
void SoulEffectChecks()
{
    namespace s=csol::soul;
    SetupBeamCapture();
    now=30;
    temps.clear();
    static std::array<model_t,s::Guard+1> studioEffects;
    effectPaths.clear();
    engine.CL_LoadModel=[](const char* path,int* id)->model_t*
    {
        effectPaths.emplace_back(path);
        for (int i=0; i<int(std::size(s::Visuals)); ++i)
        {
            if (std::strcmp(path,s::Visuals[i])) continue;
            *id=1+i;
            if (i>s::Guard) return &beamSprite;
            auto& model=studioEffects[i];
            model.type=mod_studio;
            std::strcpy(model.name,path);
            return &model;
        }
        return nullptr;
    };
    efx_api_t fx{};
    engine.pEfxAPI=&fx;
    fx.CL_TempEntAlloc=[](float*,model_t* model)->TEMPENTITY*
    {
        temps.emplace_back();
        auto& t=temps.back();
        t.entity.model=model;
        std::fill_n(t.entity.angles,3,-84.f);
        return &t;
    };
    model_t gun{};
    std::strcpy(gun.name,s::View);
    weaponView.model=&gun;
    weaponView.attachment[0][0]=120;
    weaponView.attachment[0][1]=27;
    weaponView.attachment[0][2]=30;
    SoulFrame();
    const auto paths=effectPaths.size();
    Check(paths==std::size(s::Visuals));
    const auto send=[](s::Event e,int owner,int flag,float x,float y=0,float z=0)
    {
        unsigned char bytes[s::EventBytes]{static_cast<unsigned char>(owner),static_cast<unsigned char>(e),0,
            static_cast<unsigned char>(flag)};
        const float coords[]{100,20,30,100+x,20+y,30+z};
        for(int i=0;i<6;++i)
        {
            const auto value=s::Position(coords[i],s::PositionScale(e,i>=3));
            std::memcpy(bytes+4+2*i,&value,2);
        }
        Check(messages.at(s::Message)(s::Message,sizeof(bytes),bytes)==1);
    };
    send(s::Event::Fire,1,0,0,200,200);
    Check(temps.size()==1);
    auto& fan=temps.front();
    Check(fan.entity.model==&studioEffects[s::Fan] && fan.frameMax==21 && fan.die==now+.35f);
    Check(std::abs(fan.entity.curstate.scale-2.2f)<.001f && fan.entity.angles[1]==90 &&
        std::abs(fan.entity.angles[0]-45.f)<.001f && BeamEffectIdentity(&fan.entity));
    for(int crouch : {0,1})
    {
        send(s::Event::Activate,1,crouch,0);
        auto& ring=temps.back();
        Check(ring.entity.model==&studioEffects[s::Ring] && ring.entity.origin[2]==(crouch?14:-2) &&
            ring.entity.angles[0]==0 && ring.frameMax==27 && ring.die==now+.5f);
        Check((ring.flags&FTENT_FADEOUT) && ring.fadeSpeed==5 && ring.entity.baseline.renderamt==255);
        now=ring.die+.1f;
        ring.entity.curstate.renderamt=127;
        PruneBeamEffects();
        Check(BeamEffectIdentity(&ring.entity));
        now=ring.die+.2f;
        PruneBeamEffects();
        Check(!BeamEffectIdentity(&ring.entity));
    }
    struct Sample {float distance; int segments;};
    constexpr Sample shots[]={{1394.13f,5},{1352.17f,5},{1365.62f,5},{1361.16f,5},
        {883.66f,4},{873.83f,4},{875.04f,4},{1113.97f,5},{1252.98f,5}};
    for (const auto& shot:shots)
    {
        now+=2;
        ClearBeamCapture();
        const auto at=temps.size();
        send(s::Event::Strike,1,1,shot.distance);
        Check(temps.size()==at+shot.segments);
        for (int i=0; i<shot.segments; ++i)
        {
            auto& seg=temps[at+i];
            Check(seg.entity.model==&studioEffects[i?s::PillarSecond:s::Pillar] && seg.frameMax==31);
            Check(std::abs(seg.entity.origin[0]-(120.f+314.96f*i))<.01f && seg.entity.origin[1]==27 &&
                seg.entity.origin[2]==30 && seg.entity.angles[0]==0 && seg.entity.angles[1]==0);
            Check(seg.entity.baseline.origin[0]==1 && seg.entity.baseline.origin[1]==0 && !seg.entity.baseline.origin[2]);
            Check(BeamEffectIdentity(&seg.entity) && std::abs(seg.entity.curstate.scale-48.f/7)<.001f &&
                seg.die==now+.97f);
        }
        // The network clock can lead the interpolated render clock. A
        // pre-birth callback must not revoke any of the new segments.
        const float eventTime=now;
        now-=.008f;
        PruneBeamEffects();
        for (int i=0; i<shot.segments; ++i)
        {
            auto& seg=temps[at+i];
            Check(seg.callback!=nullptr);
            seg.callback(&seg,.016f,now);
            Check(BeamEffectIdentity(&seg.entity) && !(seg.flags&FTENT_NOMODEL));
        }
        DrawBeamgunTracers();
        ClearBeamCapture();
        now=eventTime;
        send(s::Event::Holster,1,0,0);
        DrawBeamgunTracers();
        Check(beamFrames==std::vector<int>{0} && !beamVertices.empty() && beamVertices.front()[0]==120);
        // The strip normal is perpendicular to the projected ray. With a
        // muzzle off the optical axis it has both lateral and vertical terms.
        const float dy=beamVertices.front()[1]-27, dz=beamVertices.front()[2]-30;
        Check(std::abs(beamVertices.back()[0]-(100+shot.distance))<.26f &&
              std::abs(std::sqrt(dy*dy+dz*dz)-20)<.001f);
        now+=.125f;
        ClearBeamCapture();
        DrawBeamgunTracers();
        Check(beamFrames==std::vector<int>{3});
        now+=.5f;
        ClearBeamCapture();
        DrawBeamgunTracers();
        Check(beamFrames.empty() && BeamEffectIdentity(&temps[at].entity));
        now+=.4f;
        Check(!BeamEffectIdentity(&temps[at].entity));
    }
    const auto count=temps.size();
    send(s::Event::Strike,2,0,0);
    Check(temps.size()==count);
    send(s::Event::Strike,2,0,4000);
    Check(temps.size()==count+7);
    const auto& first=temps[count].entity;
    Check(first.origin[0]==140 && first.origin[1]==20 && first.origin[2]==29.5f);
    DrawBeamgunTracers();
    Check(beamFrames.size()==1 && !beamVertices.empty() && beamVertices.front()[0]==140);
    Check(std::abs(beamVertices.back()[0]-140-s::StrikeRange)<.01f);
    Check(effectPaths.size()==paths);
    EndBeamCapture();
    Check(!BeamEffectIdentity(&first));
    // A real sprite callback must keep a local jade hidden until the camera
    // moves behind the owner, then recompute all slots from owner yaw.
    SetupBeamCapture();
    temps.clear();
    engine.pEfxAPI=&fx;
    static bool exhausted{};
    fx.R_TempSprite=[](float*,float*,float scale,int index,int mode,int,float,float life,int flags)->TEMPENTITY*
    {
        if (exhausted) return nullptr;
        auto& t=temps.emplace_back();
        t.entity.model=&beamSprite;
        t.entity.curstate.scale=scale;
        t.entity.curstate.rendermode=mode;
        t.entity.curstate.modelindex=index;
        t.die=now+life;
        t.flags=flags;
        return &t;
    };
    auto receive=[](s::Event event,int owner,int jade)
    {
        std::array<unsigned char,s::EventBytes> bytes{static_cast<unsigned char>(owner),
            static_cast<unsigned char>(event),static_cast<unsigned char>(jade)};
        Check(messages.at(s::Message)(s::Message,int(bytes.size()),bytes.data())==1);
    };
    now=36;
    players[1].model=players[2].model=&effectModel;
    players[1].curstate.weaponmodel=players[2].curstate.weaponmodel=1;
    players[1].curstate.solid=players[2].curstate.solid=3;
    receive(s::Event::Draw,1,27);
    Check(temps.size()==3);
    auto tick=[](TEMPENTITY& t) { Check(t.callback!=nullptr); t.callback(&t,.01f,now); };
    for(auto& t:temps)
    {
        Check(t.frameMax==45 && t.die>now+60 && t.entity.curstate.rendermode==kRenderTransTexture &&
              t.entity.curstate.scale==.03f && t.entity.curstate.framerate==30 && !t.entity.curstate.renderamt);
        tick(t);
        Check((t.flags&FTENT_NOMODEL) && t.entity.curstate.renderamt==5);
    }
    auto close=[](float a,float b){return std::abs(a-b)<.001f;};
    testThirdPerson=1;
    for(auto& t:temps) { tick(t);Check(!(t.flags&FTENT_NOMODEL)); }
    Check(close(temps[0].entity.origin[0],-10) && close(temps[0].entity.origin[1],10) &&
          close(temps[0].entity.origin[2],16) && close(temps[1].entity.origin[1],-5) &&
          close(temps[1].entity.origin[2],24.660254f) && close(temps[2].entity.origin[2],7.339746f));
    now+=.9f;
    players[1].origin[0]=23;
    players[1].angles[1]=90;
    for(int i=0;i<52;++i)tick(temps[0]);
    Check(close(temps[0].entity.origin[0],23) && close(temps[0].entity.origin[1],-10) &&
          close(temps[0].entity.origin[2],26) && temps[0].entity.curstate.renderamt==255);
    receive(s::Event::Charge,1,18);
    tick(temps[1]);Check(close(temps[1].entity.origin[2],6));
    receive(s::Event::Charge,1,27);
    Check(temps.size()==5);
    tick(temps[2]);Check(temps[2].die==now && (temps[2].flags&FTENT_NOMODEL));
    tick(temps[4]);Check(temps[4].frameMax==27 && temps[4].entity.curstate.scale==.1f &&
        close(temps[4].entity.origin[2],16) && close(temps[4].die,now+1));
    receive(s::Event::Holster,1,27);
    tick(temps[0]);Check(temps[0].die==now);
    testThirdPerson=0;
    receive(s::Event::Draw,2,9);
    Check(temps.size()==6);
    tick(temps.back());Check(!(temps.back().flags&FTENT_NOMODEL));
    players[2].curstate.messagenum=70;
    tick(temps.back());Check((temps.back().flags&FTENT_NOMODEL) && temps.back().die>now);
    players[2].curstate.messagenum=players[1].curstate.messagenum;
    tick(temps.back());Check(!(temps.back().flags&FTENT_NOMODEL));
    players[2].curstate.effects=EF_NODRAW;
    tick(temps.back());Check(temps.back().die==now);
    players[2].curstate.effects=0;
    exhausted=true;
    receive(s::Event::Draw,2,18);
    Check(temps.size()==6);
    exhausted=false;
    receive(s::Event::Charge,2,18);
    Check(temps.size()==8);
    receive(s::Event::Charge,2,18);
    Check(temps.size()==8);
    WeaponVideoInit();
    SoulFrame();
    Check(temps.size()==10);
    tick(temps[6]);Check(temps[6].die==now);
    tick(temps[8]);Check(temps[8].die>now);
    players[2].curstate.weaponmodel=0;
    tick(temps[8]);Check(temps[8].die==now);
    receive(s::Event::Holster,2,18);
    tick(temps[9]);Check(temps[9].die==now);
    EndBeamCapture();
    engine.pEfxAPI=nullptr;
    weaponView.model=nullptr;
    temps.clear();
}
void SoulSoundChecks()
{
    namespace s=csol::soul;
    static int heard,other;
    static bool enabled=true;
    heard=other=0;
    event_api_t ev{};
    auto* savedApi=engine.pEventAPI;
    auto savedLocal=engine.GetLocalPlayer;
    auto savedCvar=engine.pfnGetCvarFloat;
    auto savedRand=engine.pfnRandomLong;
    ev.EV_PlaySound=[](int id,float*,int channel,const char* path,float volume,float attenuation,int,int pitch)
    {
        Check(!std::strcmp(path,s::Sounds[0]) && channel==CHAN_WEAPON && pitch==109 && volume==1 && attenuation==.64f);
        if (id==1)++heard;else ++other;
    };
    engine.pEventAPI=&ev;
    engine.pfnRandomLong=[](int lo,int hi){Check(lo==0 && hi==15);return hi;};
    engine.pfnGetCvarFloat=[](const char* key)->float{return std::strcmp(key,"cl_lw") || enabled ? 1.f : 0.f;};
    players[1].index=1;
    engine.GetLocalPlayer=[]()->cl_entity_t*{return &players[1];};
    Send(WeaponCurrentMessage,EncodeWeaponCurrent({s::Id,1,80,200,10}));
    auto send=[](s::Event e,int owner,int jade)
    {
        unsigned char b[s::EventBytes]{static_cast<unsigned char>(owner),static_cast<unsigned char>(e),
            static_cast<unsigned char>(jade)};
        Check(messages.at(s::Message)(s::Message,sizeof(b),b)==1);
    };
    send(s::Event::Draw,1,0);
    auto fire=[](int index,int run)
    {
        local_state_t src{};
        src.client.m_iId=src.weapondata[0].m_iId=s::Id;
        src.client.health=100;src.client.viewmodel=42;src.client.iuser3=1;
        s::State state;state.clip=s::Clip-index;state.jade=index;
        s::Write(state,src.weapondata[0]);
        auto dest=src;
        usercmd_t cmd{};cmd.msec=10;cmd.buttons=IN_ATTACK;
        WeaponPostRunCmd(&src,&dest,&cmd,run,now,20+index);
        Check(dest.weapondata[0].m_iClip==s::Clip-index-1);
    };
    fire(0,0);Check(!heard);
    fire(0,1);Check(heard==1);
    fire(0,1);fire(0,0);Check(heard==1);
    now+=.19f;fire(1,1);Check(heard==2);
    send(s::Event::Fire,2,1);Check(heard==2 && other==1);
    send(s::Event::Fire,1,1);
    Send(WeaponCurrentMessage,EncodeWeaponCurrent({16,1,12,52,0}));
    send(s::Event::Fire,1,2);Check(heard==2);
    send(s::Event::Holster,1,2);
    Send(WeaponCurrentMessage,EncodeWeaponCurrent({s::Id,1,78,200,10}));
    send(s::Event::Draw,1,2);
    enabled=false;fire(2,1);Check(heard==2);
    send(s::Event::Fire,1,3);Check(heard==3);
    enabled=true;engine.pEventAPI=nullptr;fire(3,1);
    engine.pEventAPI=&ev;send(s::Event::Fire,1,4);Check(heard==4);
    fire(10,1);
    send(s::Event::Fire,1,2); // auto-launched nine jade units between commands
    Check(heard==5);
    fire(11,1);
    send(s::Event::Holster,1,3);
    send(s::Event::Draw,1,0);
    send(s::Event::Fire,1,1);
    Check(heard==7); // retire an unconfirmed prediction when the weapon left
    engine.pEventAPI=savedApi;engine.GetLocalPlayer=savedLocal;
    engine.pfnGetCvarFloat=savedCvar;engine.pfnRandomLong=savedRand;
}
int SoulPredictionChecks()
{
    namespace s = csol::soul;
    Send(WeaponDefinitionMessage, EncodeWeaponDefinition({s::Id,0,1,15,16,200,s::MaxEnergy,s::Clip,16,s::Classname}));
    Check(FindWeaponDefinition(s::Id) != nullptr);
    std::vector<std::byte> pistol;
    for (char ch : "weapon_usp") pistol.push_back(std::byte(ch));
    for (int n : {6,100,255,255,1,4,16,0}) pistol.push_back(std::byte(n));
    Send("WeaponList",pistol);
    Check(FindWeaponDefinition(16) != nullptr);
    engine.GetViewModel=[]()->cl_entity_t*{return &weaponView;};
    model_t model{};
    std::strcpy(model.name,s::View);
    weaponView = {};
    weaponView.model = &model;
    weaponView.curstate.body = 2;
    struct Sample { float draw, remaining; int clip, jade; };
    // Seven returns from strike and the low-energy draw. Weapon timers
    // must continue counting down independently of the 100 ms draw.
    constexpr Sample samples[]{{.01f,.79f,59,27},{.05f,.79f,58,27},{.06f,.84f,56,27},
        {.06f,-.001f,54,27},{.06f,.83f,36,27},{.06f,.84f,18,8},{.02f,.74f,18,8},{.02f,.75f,17,9}};
    for (const auto& sample : samples)
    {
        Send(WeaponCurrentMessage, EncodeWeaponCurrent({s::Id,1,sample.clip,200,23}));
        local_state_t state{};
        state.client.m_iId = s::Id;
        state.client.viewmodel = 42;
        state.client.health = 100;
        state.client.iuser3 = 1;
        state.client.weaponanim = s::Draw;
        state.client.m_flNextAttack = sample.draw;
        state.weapondata[0].m_iId = s::Id;
        state.weapondata[0].m_fReloadTime = 7;
        s::State value;
        value.primary = value.secondary = value.strikeLock = sample.remaining;
        value.clip = sample.clip; value.jade = sample.jade; value.energy = 23;
        s::Write(value,state.weapondata[0]);
        usercmd_t cmd{};
        cmd.buttons = IN_ATTACK;
        cmd.msec = 5;
        const auto step=[&](int run)
        {
            auto to = state;
            WeaponPostRunCmd(&state,&to,&cmd,run,10,17);
            Check(state.client.m_iId==s::Id && to.client.m_iId==s::Id);
            Check(to.weapondata[0].m_fReloadTime==7);
            return to;
        };
        weaponAnimations.clear();
        step(0); Check(weaponAnimations.empty());
        state = step(1);
        Check(weaponAnimations.size()==1 && weaponAnimations.front()[0]==s::Draw);
        Check(SoulViewSkin(&weaponView)==0);
        const float limit = std::max(sample.draw,sample.remaining);
        int frames=1;
        while (state.weapondata[0].m_iClip==sample.clip && frames<205)
        {
            Check(s::Read(state.weapondata[0]).jade==sample.jade);
            state = step(1);
            ++frames;
        }
        const float fired=(frames-1)*.005f;
        Check(std::abs(limit-fired)<.006f);
        Check(state.weapondata[0].m_iClip==sample.clip-1);
        Check(weaponAnimations.size()==2 && weaponAnimations.back()[0]==s::Shoot);
        // The authoritative active pistol has priority over a replayed primary.
        Send(WeaponCurrentMessage, EncodeWeaponCurrent({16,1,12,52,0}));
        Check(CurrentExtendedWeapon().id==16 && !WeaponPresentationAllowed(s::Id));
        const auto animations = weaponAnimations.size();
        cmd.buttons=IN_ATTACK|IN_ATTACK2;
        state.weapondata[0].iuser1=80;
        step(1);
        Check(SoulViewSkin(&weaponView)==-1 && weaponAnimations.size()==animations);
    }
    // The freeze can end on the server before the local command gains
    // permission. In that case ShootC first appears in the snapshot.
    {
        Send(WeaponCurrentMessage, EncodeWeaponCurrent({s::Id,1,80,200,52}));
        local_state_t state{};
        state.client.m_iId = state.weapondata[0].m_iId = s::Id;
        state.client.health = 100;
        state.client.viewmodel = 42;
        state.client.weaponanim = s::Draw;
        state.client.iuser3 = 3;
        s::State value;
        value.energy = 52;
        s::Write(value,state.weapondata[0]);
        usercmd_t cmd{};
        cmd.msec = 5;
        cmd.buttons = IN_ATTACK | IN_ATTACK2;
        const auto step=[&](int run = 1)
        {
            auto next = state;
            WeaponPostRunCmd(&state,&next,&cmd,run,10,17);
            if (run) state = next;
        };
        weaponAnimations.clear();
        step();
        Check(weaponAnimations.size()==1 && weaponAnimations.back()[0]==s::Draw);
        Check(SoulViewSkin(&weaponView)==2);
        Check(value.Input(true,true,false).action==s::Action::Start);
        s::Write(value,state.weapondata[0]);
        state.client.weaponanim = s::ShootC;
        state.client.iuser3 = 1;
        Send(WeaponCurrentMessage, EncodeWeaponCurrent({s::Id,1,80,200,32}));
        step(0);
        Check(weaponAnimations.size()==1);
        step();
        Check(weaponAnimations.size()==2 && weaponAnimations.back()[0]==s::ShootC);
        // Material selection must follow the committed studio sequence
        // even if a previous draw or a later energy update is visible.
        for (int sequence=s::Idle; sequence<=s::ChangeCA; ++sequence)
        {
            weaponView.curstate.sequence=sequence;
            const bool modeC=sequence>=s::ThrowC && sequence<=s::ReloadC;
            Check(SoulViewSkin(&weaponView)==(modeC?1:2));
            step();
            Check(weaponAnimations.size()==2);
        }
        weaponView.curstate.sequence = s::ShootC;
        // Holding left must restart a real second shot with the same id.
        state.weapondata[0].m_flNextPrimaryAttack = 0;
        step();
        Check(weaponAnimations.size()==3 && weaponAnimations.back()[0]==s::ShootC);
        step();
        Check(weaponAnimations.size()==3);
        cmd.buttons = 0;
        state.client.weaponanim = s::ChangeCA;
        value.striking = false;
        value.energy = 0;
        s::Write(value,state.weapondata[0]);
        step(0);
        Check(weaponAnimations.size()==3);
        step();
        Check(weaponAnimations.size()==4 && weaponAnimations.back()[0]==s::ChangeCA);
        for (int sequence=s::Idle; sequence<=s::ChangeCA; ++sequence)
        {
            weaponView.curstate.sequence=sequence;
            const bool modeC=sequence>=s::ThrowC && sequence<=s::ReloadC;
            Check(SoulViewSkin(&weaponView)==(modeC?1:0));
        }
        step();
        Check(weaponAnimations.size()==4 && state.weapondata[0].m_iClip==80);
    }
    Send(WeaponCurrentMessage,EncodeWeaponCurrent({s::Id,1,79,200,31}));
    std::array<unsigned char,s::EventBytes> packet{1,static_cast<unsigned char>(s::Event::Draw),9};
    Check(messages.at(s::Message)(s::Message,16,packet.data())==1);
    Check(messages.at(s::Message)(s::Message,15,packet.data())==0);
    packet[3]=s::DrawStrike|s::DrawShield;
    Check(messages.at(s::Message)(s::Message,16,packet.data())==1);
    packet[1]=static_cast<unsigned char>(s::Event::Fire);
    Check(messages.at(s::Message)(s::Message,16,packet.data())==0);
    packet[1]=static_cast<unsigned char>(s::Event::Draw);
    packet[3]=0;
    for(int offset : {0,1,2,3})
    {
        const auto saved = packet[offset];
        packet[offset]=255;
        Check(messages.at(s::Message)(s::Message,16,packet.data())==0);
        packet[offset]=saved;
    }
    SoulSoundChecks();
    SoulEffectChecks();
    ResetWeapons(true);
    Check(SoulViewSkin(&weaponView)==-1);
    std::cout << "PASS soulreaperex 8 swaps " << checks << " checks\n";
    return 0;
}
