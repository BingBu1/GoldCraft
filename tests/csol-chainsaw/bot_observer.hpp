// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Explicit receiver fixture, not a replacement for production Bot AI.
struct ChainsawBotObserver final:CBotManager {
 unsigned calls{};GameEventType event=EVENT_INVALID;CBaseEntity *actor{},*other{};
 void ClientDisconnect(CBasePlayer*)override{}
 BOOL ClientCommand(CBasePlayer*,const char*)override{return FALSE;}
 void ServerActivate()override{} void ServerDeactivate()override{}
 void ServerCommand(const char*)override{} void AddServerCommand(const char*)override{} void AddServerCommands()override{}
 unsigned int GetPlayerPriority(CBasePlayer*)const override{return 0;}
 void OnEvent(GameEventType value,CBaseEntity* first=nullptr,CBaseEntity* second=nullptr)override
 {++calls;event=value;actor=first;other=second;}
};
