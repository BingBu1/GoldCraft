// SPDX-License-Identifier: GPL-3.0-or-later
// Include the unmodified client Matches and DrawSprite bodies produced by
// tests/csol-hud-style/prepare.py::extract. Supply the game's sprites/hud.txt.
#include <cstdio>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <stdexcept>

namespace
{
struct wrect_t { int left, right, top, bottom; };
struct Sprite { int handle{}; wrect_t rect{}; };
Sprite nativeBuyZone, nativeVitals[5], nativeDigits[10], ammoIcon;
int spriteR{}, spriteG{}, spriteB{}, wideAmmoDraws{}, active{}, currentSprite{}, nativeDigitSprites[10]{};
bool drawingNative=true, visible=true;
struct { bool enabled{}, drawn{}, hasClip{}, infinite{}; int value{}, x{}, clipX{}, y{}, width{}, height{}, shift{}; } wideAmmo;
int draws{}, checks{}, hiddenChecks{}, lastX{}, lastY{}, lastFrame{};
const wrect_t* lastRect{};
bool ScenarioItemHudActive() { return visible; }
bool HideStyledSprite(int,int,const wrect_t*) { ++hiddenChecks; return false; }
bool AmmoArea(int,int) { return false; }
bool DrawCharacterSkillInfiniteAmmo(int,int,int,int,int,int) { return false; }
bool HudStyleMoneyVisible() { return true; }
bool NativeMoneySprite(int,int,const wrect_t*) { return false; }
int MoneySpriteY(int,int y,const wrect_t*) { return y; }
void originalSet(int,int,int,int) { throw std::runtime_error("unexpected sprite change"); }
struct { decltype(&originalSet) pfnSPR_Set = originalSet; } engine;
void originalDraw(int f,int x,int y,const wrect_t* r)
{
    ++draws; lastFrame=f; lastX=x; lastY=y; lastRect=r;
}
#include "generated/cart.inc"

void Require(bool valid)
{
    ++checks;
    if(!valid) throw std::runtime_error("cart check "+std::to_string(checks));
}
void Draw(const wrect_t* rect, int expected=0)
{
    draws=hiddenChecks=0;
    DrawSprite(3,14,328,rect);
    Require(draws==1 && lastFrame==3 && lastRect==rect);
    Require(lastX==(expected ? expected : 14) && lastY==(expected ? 192 : 328));
    Require(hiddenChecks==(expected ? 0 : 1));
}
void Run(const char* path, int res)
{
    std::ifstream file(path);
    std::string line, name, texture;
    int count=0;
    while(std::getline(file,line))
    {
        int width{},height{},x{},y{},bucket{};
        std::istringstream row(line);
        if(!(row>>name>>bucket>>texture>>x>>y>>width>>height) || bucket!=res) continue;
        if(name!="buyzone" && name!="cross") continue;
        auto& sprite=name=="cross" ? nativeVitals[0] : nativeBuyZone;
        sprite={texture=="640hud7" ? 11 : 17,{x,x+width,y,y+height}};
        ++count;
    }
    Require(count==2 && nativeBuyZone.handle==11 && nativeVitals[0].handle);
    currentSprite=nativeBuyZone.handle;
    const int expected=res==320 ? 8 : 12;
    wrect_t rect=nativeBuyZone.rect;
    Draw(&rect,expected);
    visible=false; Draw(&rect); visible=true;
    drawingNative=false; Draw(&rect); drawingNative=true;
    ++currentSprite; Draw(&rect); --currentSprite;
    for(auto field:{&wrect_t::left,&wrect_t::right,&wrect_t::top,&wrect_t::bottom})
    {
        ++(rect.*field); Draw(&rect); --(rect.*field);
    }
    Draw(nullptr);
    Draw(&nativeVitals[0].rect);
    const auto cross=nativeVitals[0];
    nativeVitals[0].handle=0; Draw(&rect);
    nativeVitals[0]=cross;
    nativeVitals[0].rect.right=cross.rect.left; Draw(&rect);
    nativeVitals[0]=cross; Draw(&rect,expected);
    nativeBuyZone={}; Draw(&rect);
}
}
int main(int argc,char** argv)
{
    if(argc!=2) return 2;
    Run(argv[1],320); Run(argv[1],640); Run(argv[1],320);
    std::cout<<"scenario_cart checks="<<checks<<" failures=0\n";
}
