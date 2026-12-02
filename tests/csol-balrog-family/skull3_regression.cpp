// SPDX-License-Identifier: GPL-3.0-or-later
// Preserve the existing SKULL3 cases; provide its current host presentation edges.
#define main OriginalSkull3PredictionChecks
#include "../csol-skull3/client_prediction.cpp"
#undef main
namespace csol::client {
const WeaponCurrent& CurrentExtendedWeapon()
{static WeaponCurrent current;current.id=activeId;current.state=1;return current;}
void ReconcileWeaponAnimation(int id,int,int sequence,int body,bool)
{if(WeaponPresentationAllowed(id)&&engine.pfnWeaponAnim)engine.pfnWeaponAnim(sequence,body);}
}
int main(){return OriginalSkull3PredictionChecks();}
