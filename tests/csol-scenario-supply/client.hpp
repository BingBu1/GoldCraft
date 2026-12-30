// SPDX-License-Identifier: GPL-3.0-or-later
// Included by the weapon slot fixture to share its engine, real inventory,
// message handlers, command dispatcher and unaccelerated HUD capture.
namespace supply_client
{
namespace arm = csol::scenario_arms;
namespace road = csol::scenario::supply;
using Event = void (*)(event_args_t*);
std::map<std::string,Event> events;
event_api_t ev{};
efx_api_t fx{};
triangleapi_t tri{};
TEMPENTITY temp{};
cvar_t predict{}, hand{};
std::vector<std::string> sounds, distances;
std::vector<std::array<int,2>> shells;
int spreadCalls{}, waterLocal{}, waterRemote{};
float Shared(unsigned seed, float low, float high)
{
    Check(seed >= 47 && seed <= 50 && low == -.5f && high == .5f);
    ++spreadCalls;
    return low+(high-low)*float(seed-46)/5.f;
}
auto crt = &std::rand;
void Setup()
{
    api->GetClientBase = []() -> void* { return &ev; };
    api->ResolveGameSymbol = [](void*,const char* name,mh_gamesymbol_kind_t,void** address) {
        if (!std::strcmp(name,"UTIL_SharedRandomFloat")) *address = reinterpret_cast<void*>(&Shared);
        else if (!std::strcmp(name,"CSOL_ClientCRTRand")) *address = &crt;
        else return MH_GAMESYMBOL_SYMBOL_NOT_FOUND;
        return MH_GAMESYMBOL_OK;
    };
    InitializeSharedRandom();
    predict.value = hand.value = 1;
    players[1].index = 1;
    engine.GetLocalPlayer = [] { return &players[1]; };
    engine.pfnHookEvent = [](const char* name, Event handler) { events[name] = handler; };
    engine.pfnGetCvarPointer = [](const char* name) -> cvar_t* {
        if (!std::strcmp(name,"cl_lw")) return &predict;
        if (!std::strcmp(name,"cl_righthand")) return &hand;
        return nullptr;
    };
    engine.pfnAngleVectors = [](const float*, float* front, float* right, float* up) {
        front[0] = up[2] = 1; right[1] = -1;
        front[1] = front[2] = right[0] = right[2] = up[0] = up[1] = 0;
    };
    engine.pEventAPI = &ev; engine.pEfxAPI = &fx;
    ev.EV_IsLocal = [](int index) { return int(index == 0); };
    ev.EV_PlaySound = [](int owner, float*, int channel, const char* sound, float volume, float atten, int flags, int pitch) {
        if (!std::strcmp(sound,"weapons/water-1.wav"))
        {
            Check(channel == CHAN_WEAPON && volume == 1 && atten == .64f && !flags && pitch >= 94 && pitch <= 109);
            if (owner == 1) ++waterLocal;
            else { Check(owner == 2); ++waterRemote; }
        }
        sounds.emplace_back(sound);
    };
    ev.EV_FindModelIndex = [](const char* name) {
        if (!std::strcmp(name,arm::Shell)) return 11;
        if (!std::strcmp(name,arm::HeavyShell)) return 12;
        return 0;
    };
    fx.R_TempModel = [](float* origin,float*,float*,float lifetime,int index,int bounce) {
        Check(lifetime == 2 && bounce == TE_BOUNCE_SHELL);
        shells.push_back({index,int(origin[0])});
        return &temp;
    };
    for (int i=1; i<=3; ++i) weaponView.attachment[i][0] = float(i);
}
local_state_t Select(int id, int clip, int secondary = 0)
{
    const auto& gun = *arm::Find(id);
    Send(WeaponCurrentMessage,EncodeWeaponCurrent({id,1,clip,gun.reserve,secondary}));
    Check(ActiveWeaponHudId() == id && WeaponPresentationAllowed(id));
    local_state_t from{};
    from.client.m_iId = id;
    from.client.viewmodel = weaponView.curstate.modelindex = id + 100;
    from.client.weaponanim = gun.drawAnim;
    from.client.health = 100;
    from.client.iuser3 = 1;
    from.client.flags = FL_ONGROUND;
    from.client.fov = 90;
    from.client.vuser4[0] = -1;
    from.client.vuser4[1] = float(gun.reserve);
    auto& weapon = from.weapondata[0];
    weapon.m_iId = id;
    weapon.m_iClip = clip;
    weapon.iuser1 = secondary;
    weapon.fuser1 = arm::InitialAccuracy(id);
    weapon.m_flTimeWeaponIdle = 20;
    if (id == arm::DualMP7 && !(clip&1)) weapon.m_iWeaponState |= arm::Left;
    return from;
}
local_state_t Step(local_state_t from, int buttons, int run=1, int ms=10)
{
    auto to = from;
    usercmd_t cmd{};
    cmd.msec = ms; cmd.buttons = buttons;
    to.client.m_iId = 0; to.client.iuser3 = 0;
    const int id = from.client.m_iId;
    WeaponPostRunCmd(&from,&to,&cmd,run,now,47);
    Check(from.client.m_iId == id && to.client.m_iId == id && to.client.iuser3 == from.client.iuser3);
    Check(to.weapondata[0].m_iId == id && to.client.viewmodel == from.client.viewmodel);
    return to;
}
void GrenadeHud(int count)
{
    const auto state = CurrentWeaponHudState();
    Check(state.clip == 45 && state.reserve == 90 && state.secondary == count);
    spriteColors.clear(); spriteDraws.clear();
    WeaponRedraw(now,0);
    const auto blue = std::array<int,4>{77,114,197,255};
    Check(std::count(spriteColors.begin(),spriteColors.end(),blue) == (count >= 10 ? 3 : 2));
    Check(std::count_if(spriteDraws.begin(),spriteDraws.end(),[](const auto& d) {
        return d[0] == 77 && d[3] == 192 && d[4] == 216 && d[5] == 124 && d[6] == 148;
    }) == 1);
}
void HeldLauncher()
{
    auto frame = Select(arm::Svd,45,60);
    WeaponVideoInit();
    GrenadeHud(60);
    weaponAnimations.clear(); sounds.clear(); shells.clear();
    int left = 60;
    int previous = -1;
    for (int tick=0; left && tick<1900; ++tick)
    {
        const auto before = frame;
        frame = Step(frame,IN_ATTACK2);
        const auto& w = frame.weapondata[0];
        Check(!w.m_fInReload && w.m_iClip == 45 && frame.client.vuser4[1] == 90);
        if (w.iuser1 == left) continue;
        Check(w.iuser1 == --left && frame.client.weaponanim == 6);
        Check(previous < 0 ? tick == 0 : tick-previous >= 30 && tick-previous <= 31);
        previous = tick;
        Check(int(weaponAnimations.size()) == 60-left);
        Check(Step(before,IN_ATTACK2,0).weapondata[0].iuser1 == left);
        Check(Step(before,IN_ATTACK2,1).weapondata[0].iuser1 == left);
        Check(int(weaponAnimations.size()) == 60-left);
        Send(WeaponCurrentMessage,EncodeWeaponCurrent({arm::Svd,1,45,90,left}));
        if (left == 59 || left == 9 || left == 0) GrenadeHud(left);
    }
    Check(left == 0 && weaponAnimations.size() == 60 && sounds.empty() && shells.empty());
    for (int i=0; i<90; ++i) frame = Step(frame,IN_ATTACK2);
    Check(frame.weapondata[0].iuser1 == 0 && weaponAnimations.size() == 60 && sounds.size() == 1);
    GrenadeHud(0);
    frame = Select(arm::Svd,45,60);
    const auto refill = Step(frame,IN_ATTACK2);
    Check(refill.weapondata[0].iuser1 == 59 && weaponAnimations.size() == 61);
    GrenadeHud(59);
    const auto switched = Select(arm::AK,60);
    const int saved = animations;
    Check(Step(frame,IN_ATTACK2).weapondata[0].iuser1 == 59 && animations == saved);
    Check(CurrentWeaponHudState().clip == 60 && ActiveWeaponHudId() == arm::AK);
    Check(Step(switched,IN_ATTACK2).client.fov == 55);
}
void Guns()
{
    sounds.clear(); shells.clear(); weaponAnimations.clear();
    auto f = Select(arm::DualMP7,80);
    for (int i=0; i<80; ++i)
    {
        f = Step(f,IN_ATTACK,1,80);
        Check(f.weapondata[0].m_iClip == 79-i && CurrentWeaponHudState().clip == 79-i);
        Check(weaponAnimations.size() == i+1 && weaponAnimations.back()[0] == (i%2 ? 8 : 2) + (i>=78 ? 5 : 0));
        Check(shells.size() == i+1 && shells.back() == std::array<int,2>{11,i%2 ? 3 : 2});
    }
    Check(sounds.size() == 80 && sounds.back() == arm::FireSounds[1]);
    f = Step(f,IN_RELOAD,1,100);
    Check(f.weapondata[0].m_fInReload && f.client.weaponanim == 14);
    for (int i=0; i<40; ++i) f = Step(f,0,1,100);
    Check(f.weapondata[0].m_iClip == 80 && !f.weapondata[0].m_fInReload && f.client.vuser4[1] == 0);
    const auto a = Step(Select(arm::AK,60),IN_ATTACK);
    Check(a.client.weaponanim >= 3 && a.client.weaponanim <= 5 && sounds.back() == arm::FireSounds[0]);
    const auto s = Step(Select(arm::Svd,45,31),IN_ATTACK);
    Check(s.weapondata[0].m_iClip == 44 && s.weapondata[0].iuser1 == 31 && sounds.back() == arm::FireSounds[2]);
    Check(s.weapondata[0].m_flNextPrimaryAttack == a.weapondata[0].m_flNextPrimaryAttack);
    Check(shells.back() == std::array<int,2>{12,1});
    for (int flags : {0,2,3})
    {
        auto blocked = Select(arm::Svd,45,12);
        blocked.client.iuser3 = flags;
        Check(Step(blocked,IN_ATTACK2).weapondata[0].iuser1 == 12);
        Check(Step(blocked,IN_ATTACK).weapondata[0].m_iClip == 45);
    }
    predict.value = 0;
    auto server = Select(arm::Svd,45,21);
    Check(Step(server,IN_ATTACK2).weapondata[0].iuser1 == 21);
    Check(Step(server,IN_ATTACK).weapondata[0].m_iClip == 45);
    GrenadeHud(21);
    event_args_t args{}; args.entindex = 1;
    weaponAnimations.clear();
    events[arm::Find(arm::Svd)->secondEvent](&args);
    Check(weaponAnimations.size() == 1 && weaponAnimations.back()[0] == 6);
    args.entindex = 2;
    events[arm::Find(arm::Svd)->secondEvent](&args);
    events[arm::Find(arm::DualMP7)->event](&args);
    Check(weaponAnimations.size() == 1 && sounds.back() == arm::FireSounds[1]);
    predict.value = 1;
}
void WaterGun()
{
    shells.clear(); sounds.clear(); weaponAnimations.clear();
    const auto first = Select(arm::WaterGun,40);
    auto current = Step(first,IN_ATTACK2);
    Check(current.weapondata[0].m_iClip == 40 && !waterLocal && current.client.fov == 90);
    current = Step(first,IN_ATTACK | IN_ATTACK2,1,70);
    Check(waterLocal == 1 && shells.empty() && CurrentWeaponHudState().clip == 39);
    const auto count = weaponAnimations.size();
    Check(Step(first,IN_ATTACK,0,70).weapondata[0].m_iClip == 39);
    Check(Step(first,IN_ATTACK,1,70).weapondata[0].m_iClip == 39);
    Check(waterLocal == 1 && weaponAnimations.size() == count);
    for (int n=1;n<40;++n)
    {
        current = Step(current,IN_ATTACK,1,70);
        Check(current.weapondata[0].m_iClip == 39-n && waterLocal == n+1);
        Check(current.client.weaponanim >= 3 && current.client.weaponanim <= 5 && shells.empty());
    }
    current = Step(current,IN_RELOAD,1,100);
    Check(current.weapondata[0].m_fInReload && current.client.weaponanim == 1 && current.weapondata[0].fuser1 == 0);
    for (int n=0;n<28;++n) current = Step(current,0,1,100);
    Check(current.weapondata[0].m_iClip == 40 && current.client.vuser4[1] == 80);
    Check(CurrentWeaponHudState().clip == 40 && CurrentWeaponHudState().reserve == 80);
    const auto event = events.at("events/watergun.sc");
    event_args_t args{};
    args.entindex = 2;
    const auto old = weaponAnimations.size();
    event(&args);
    Check(waterRemote == 1 && waterLocal == 40 && weaponAnimations.size() == old && shells.empty());
    predict.value = 0;
    Check(Step(current,IN_ATTACK).weapondata[0].m_iClip == 40 && waterLocal == 40);
    args.entindex = 1;
    event(&args);
    Check(waterLocal == 41 && shells.empty());
    Select(arm::AK,60);
    const auto switched = weaponAnimations.size();
    event(&args);
    Check(waterLocal == 41 && weaponAnimations.size() == switched);
    args.entindex = 2;
    event(&args);
    Check(waterRemote == 2 && shells.empty() && weaponAnimations.size() == switched);
    predict.value = 1;
}
void Markers()
{
    engine.pTriAPI = &tri;
    tri.WorldToScreen = [](float* world,float* ndc) {
        ndc[0] = world[1] * .01f; ndc[1] = 0.f;
        return int(world[0] < 0.f);
    };
    engine.pfnDrawString = [](int,int,const char* label,int r,int,int) {
        if (r == 176) distances.emplace_back(label);
        return 1;
    };
    view = {}; view.health = 100; view.right[1] = 1; view.up[2] = 1;
    std::vector<std::byte> packet{std::byte{3}};
    for (int value : {394,0,-32, 394,400,-32, -394,-1,-32})
        for (int shift=0; shift<32; shift+=8)
            packet.push_back(std::byte((unsigned(value*8)>>shift)&255));
    int forwarded = nativeMessages;
    sounds.clear();
    engine.pfnPlaySoundByNameAtPitch = [](const char* path, float volume, int pitch) {
        Check(volume == 1.0f && pitch == 100);
        sounds.emplace_back(path);
    };
    const auto announce = [] { Send("MPToCL", {std::byte{15}, std::byte{0}}); };
    Send("MPToCL", {std::byte{15}});
    Send("MPToCL", {std::byte{15},std::byte{3}});
    Send("MPToCL", {std::byte{15},std::byte{0},std::byte{0}});
    Send("MPToCL", {std::byte{27},std::byte{0}});
    Check(sounds.empty() && nativeMessages == forwarded + 4);
    hud = 0;
    announce();
    hud = 1;
    Check(sounds == std::vector<std::string>{"zombi/zombi_box.wav"} && nativeMessages == forwarded + 4);
    Send(road::Message,packet);
    auto draw = [](int intermission) {
        distances.clear(); rectangles.clear(); DrawRoadSupplyMarkers(intermission);
        return distances.size();
    };
    Check(draw(0) == 3 && distances == std::vector<std::string>{"10m","14m","10m"});
    Check(rectangles.size() == 27 && rectangles[9][0] > 1100 && rectangles[18][0] < 100);
    Check(draw(1) == 0);
    view.health = 0; Check(draw(0) == 0); view.health = 100;
    hud = 0; Check(draw(0) == 0); hud = 1;
    InitializeRoadSupplyMarkers(); Check(draw(0) == 3);
    Check(!messages[road::Message](road::Message,2,packet.data()) && draw(0) == 3);
    Send(road::Message,{std::byte{0}}); Check(draw(0) == 0);
    Send(road::Message,packet); Check(draw(0) == 3);
    for (int count = 4; count <= 7; ++count)
    {
        packet[0] = std::byte(count);
        for (int value : {394*count, 0, -32})
            for (int shift = 0; shift < 32; shift += 8)
                packet.push_back(std::byte((unsigned(value*8)>>shift)&255));
        Send(road::Message,packet);
        Check(draw(0) == count && rectangles.size() == 9*count);
        Check(distances.back() == std::to_string(10*count)+"m");
    }
    Check(packet.size() == 85 && !messages[road::Message](road::Message,84,packet.data()));
    packet[0] = std::byte{8};
    packet.resize(97);
    Check(!messages[road::Message](road::Message,97,packet.data()) && draw(0) == 7);
    packet.resize(73);
    packet[0] = std::byte{6};
    Send(road::Message,packet);
    Check(draw(0) == 6 && distances.back() == "60m");
    Check(sounds.size() == 1);
    announce();
    Check(sounds.size() == 2 && sounds.back() == "zombi/zombi_box.wav");
    level = "maps/zs_trap.bsp"; SynchronizeFrameSession(); Check(draw(0) == 0);
    Check(sounds.size() == 2);
    engine.pfnPlaySoundByNameAtPitch = nullptr;
    announce();
    Check(sounds.size() == 2);
}
int Run()
{
    // The standalone fixture has no engine symbol provider at startup.
    engine.GetViewModel = [] { return &weaponView; };
    WeaponOwnership owned{};
    for (const auto& g : arm::Weapons)
    {
        Check(events.contains(g.event) && (!g.secondEvent || events.contains(g.secondEvent)));
        const bool svd = g.id == arm::Svd;
        Send(WeaponDefinitionMessage,EncodeWeaponDefinition({g.id,0,g.position,g.id == arm::DualMP7 ? 37 : g.id == arm::WaterGun ? 39 : 2,
            svd ? 38 : -1,g.reserve,svd ? 60 : -1,g.clip,0,g.classname}));
        Check(FindWeaponDefinition(g.id) && FindWeaponDefinition(g.id)->name == g.classname);
        owned[g.id] = true;
    }
    Owned(owned);
    HeldLauncher();
    Guns();
    Check(spreadCalls == 4*(80+1+1));
    WaterGun();
    Markers();
    ShutdownSharedRandom();
    std::cout << "PASS scenario supply client " << checks << " checks\n";
    return 0;
}
}
