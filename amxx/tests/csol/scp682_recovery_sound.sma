#include <amxmodx>
#include <cstrike>
#include <reapi>

new count, lastSource, lastVolume, lastPitch;
new Float:lastTime, Float:lastHealth;

public plugin_init()
{
    register_plugin("SCP-682 recovery sound observer", "1.0", "GoldCraft");
    new ip[32];
    get_cvar_string("ip", ip, charsmax(ip));
    if (!is_dedicated_server() || !equal(ip, "127.0.0.1")) return;
    register_srvcmd("si_recovery_sound", "showRecovery");
    RegisterHookChain(RH_SV_StartSound, "onSound", true);
}

public onSound(recipients, entity, channel, const sample[], volume, Float:attenuation, flags, pitch)
{
    if (channel != CHAN_ITEM || !equal(sample, "scp682/breath.wav") || is_nullent(entity) ||
        !FClassnameIs(entity, "monster_scp682")) return HC_CONTINUE;

    count++;
    lastSource = entity;
    lastTime = get_gametime();
    lastHealth = Float:get_entvar(entity, var_health);
    lastVolume = volume;
    lastPitch = pitch;
    return HC_CONTINUE;
}

public showRecovery()
{
    server_print("cues=%d source=%d last=%.4f health=%.2f volume=%d pitch=%d money=%d active=%d",
        count, lastSource, lastTime, lastHealth, lastVolume, lastPitch,
        is_user_connected(1) ? cs_get_user_money(1) : -1,
        get_member_game(m_bGameStarted) && !get_member_game(m_bFreezePeriod) &&
        !get_member_game(m_bRoundTerminating) && is_user_alive(1));
    return PLUGIN_HANDLED;
}
