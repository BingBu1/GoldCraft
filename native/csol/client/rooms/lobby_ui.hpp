// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
class IVGUI2Extension;
namespace csol::client::roomsui {
void Register(IVGUI2Extension*);
void Unregister(IVGUI2Extension*);
void InitCommands();
void Initialize();
void Frame();
void ServerContact(int port);
void Disconnect();
void Loading(bool active);
void Shutdown();
}
