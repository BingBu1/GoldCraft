// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
struct event_args_s;
namespace csol::client {
// Returns whether this event fired the currently presented local viewmodel.
bool PlayBalrog1FireEvent(event_args_s* args);
bool PlayBalrog3FireEvent(event_args_s* args);
bool PlayBalrog5FireEvent(event_args_s* args);
bool PlayBalrog7FireEvent(event_args_s* args);
bool PlayChainsawTrace(event_args_s* args);
bool PlaySfsniperFireEvent(event_args_s* args);
}
