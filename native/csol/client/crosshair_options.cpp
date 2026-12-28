// SPDX-License-Identifier: GPL-3.0-or-later
#include "runtime.hpp"
#include "crosshair.hpp"
#include "crosshair_options.hpp"
#include <vgui_controls/Controls.h>
#include <vgui_controls/Panel.h>
#include <vgui_controls/ComboBox.h>
#include <vgui_controls/CheckButton.h>
#include <vgui_controls/ImagePanel.h>
#include <vgui_controls/Label.h>
#include <VGUI/IPanel.h>
#include <VGUI/IVGui.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>

namespace csol::client::aim_options
{
namespace
{
constexpr const char* Group = "CSOLCrosshairOptions";
constexpr std::array<const char*,5> Original{
    "CrosshairLabel", "CrosshairImage", "CrosshairSizeComboBox",
    "CrosshairColorComboBox", "CrosshairTranslucencyCheckbox"
};
constexpr std::array<const char*,4> Variables{
    "cl_crosshair_size", "cl_crosshair_color", "cl_crosshair_type", "cl_crosshair_translucent"
};

const char* Read(unsigned index)
{
    const auto* s = engine.pfnGetCvarString(Variables[index]);
    return s ? s : "";
}

vgui::VPANEL Find(vgui::VPANEL page,const char* name)
{
    auto* panels = vgui::ipanel();
    for (int i=0;i<panels->GetChildCount(page);++i)
    {
        const auto child=panels->GetChild(page,i);
        const char* id=panels->GetName(child);
        if (id && !std::strcmp(id,name)) return child;
    }
    return 0;
}

class Sample final : public vgui::ImagePanel
{
    crosshair::Style style;
    int width{};
public:
    explicit Sample(vgui::Panel* parent) : ImagePanel(parent, "CrosshairImage")
    {
        SetMouseInputEnabled(false);
        SetKeyBoardInputEnabled(false);
        SetShouldScaleImage(false);
        SetImage("gfx/vgui/crosshair");
    }
    void Update(const Selection& value)
    {
        int height{};
        vgui::surface()->GetScreenSize(width,height);
        const auto* level=engine.pfnGetLevelName ? engine.pfnGetLevelName() : nullptr;
        if (!level || !*level) width=1024;
        const auto& c=Colors[value.color];
        style={GetWide(),GetTall(),crosshair::VirtualWidth(Settings[value.size],width),
               value.type,c.r,c.g,c.b,value.translucent};
        Repaint();
    }
    void Paint() override
    {
        crosshair::Preview(style,width,style.translucent ? engine.pfnFillRGBA : engine.pfnFillRGBABlend);
    }
};

class Options final : public vgui::Panel
{
    // The GameUI page is in another VGUI module. Only the host VPANEL
    // interface may operate its controls; never downcast them to SDK classes.
    vgui::VPanelHandle page, dialog, profile;
    std::array<vgui::VPanelHandle,5> originals;
    vgui::Label* title;
    Sample* sample;
    vgui::ComboBox *size, *color, *shape;
    vgui::CheckButton* translucent;
    Selection saved{}, displayed{};
    std::array<std::string,4> values;
    bool opened{}, applying{};
    std::array<int,4> previousBounds{};
    void FindDialog()
    {
        auto* panels=vgui::ipanel();
        for (auto p=page.Get();p;p=panels->GetParent(p))
            if (const auto* name=panels->GetName(p); name && !std::strcmp(name,"OptionsDialog"))
            { dialog=p; return; }
    }
    bool Layout()
    {
        auto* panels=vgui::ipanel();
        for (auto& control:originals)
            if (auto p=control.Get(); p && panels->IsVisible(p)) panels->SetVisible(p,false);
        int ix{},iy{},iw{},ih{},sx{},sy{},sw{},sh{};
        if (!originals[1].Get() || !originals[2].Get()) return false;
        panels->GetPos(originals[2].Get(),sx,sy);
        panels->GetSize(originals[2].Get(),sw,sh);
        panels->GetSize(originals[1].Get(),iw,ih);
        if (iw<=0 || ih<=0 || sh<=0) return false;
        const auto x=[iw](int n){return (n*iw+32)/64;};
        const auto y=[ih](int n){return (n*ih+32)/64;};
        // Keep the original block together. The Steam player profile link,
        // when present, occupies the space above the stock preview.
        ix=sx+sw-x(196);
        iy=profile.Get() && panels->IsVisible(profile.Get()) ? sy-y(26) : y(14);
        const std::array<int,4> bounds{ix,iy,iw,ih};
        if (previousBounds==bounds) return false;
        previousBounds=bounds;
        SetBounds(ix,iy,x(196),y(159));
        title->SetBounds(0,0,x(181),y(24));
        sample->SetBounds(0,y(26),iw,ih);
        size->SetBounds(x(72),y(26),x(124),sh);
        color->SetBounds(x(72),y(57),x(124),sh);
        shape->SetBounds(x(72),y(88),x(124),sh);
        translucent->SetBounds(x(72),y(121),x(124),y(38));
        return true;
    }
    static int Row(vgui::ComboBox* box, int fallback)
    {
        const int selected=box->GetActiveItem();
        for (int i=0;i<box->GetItemCount();++i)
            if (selected==box->GetItemIDFromRow(i)) return i;
        return fallback;
    }
    Selection Selected() const
    {
        return {Row(size,saved.size),Row(color,saved.color),Row(shape,saved.type),translucent->IsSelected()};
    }
    void Reset()
    {
        int r{},g{},b{};
        const int palette = std::sscanf(Read(1),"%d %d %d",&r,&g,&b)==3 ? Palette(r,g,b) : 0;
        saved=displayed={aim_options::Size(Read(0)),palette,crosshair::Type(engine.pfnGetCvarFloat(Variables[2])),
                         engine.pfnGetCvarFloat(Variables[3])!=0};
        size->ActivateItemByRow(saved.size);
        color->ActivateItemByRow(saved.color);
        shape->ActivateItemByRow(saved.type);
        translucent->SetSelected(saved.translucent);
        sample->Update(displayed);
    }
public:
    explicit Options(vgui::Panel* parent) : Panel(parent,Group)
    {
        SetPaintBackgroundEnabled(false);
        page=parent->GetVPanel();
        for (unsigned i=0;i<originals.size();++i) originals[i]=Find(page.Get(),Original[i]);
        profile=Find(page.Get(),"URLLabel1");
        title=new vgui::Label(this,Original[0],L"准星外观");
        title->SetContentAlignment(vgui::Label::a_west);
        sample=new Sample(this);
        size=new vgui::ComboBox(this,Original[2],int(Sizes.size()),false);
        color=new vgui::ComboBox(this,Original[3],int(Colors.size()),false);
        shape=new vgui::ComboBox(this,"CrosshairTypeComboBox",int(Shapes.size()),false);
        for (const auto* label:Sizes) size->AddItem(label,nullptr);
        for (const auto& item:Colors) color->AddItem(item.caption,nullptr);
        for (const auto* label:Shapes) shape->AddItem(label,nullptr);
        translucent=new vgui::CheckButton(this,Original[4],"");
        translucent->SetText(L"半透明");
        translucent->SetContentAlignment(vgui::Label::a_northwest);
        FindDialog();
        Layout();
        Reset();
    }
    bool Owns(vgui::VPANEL p) { return page.Get()==p; }
    void Frame()
    {
        if (!dialog.Get()) FindDialog();
        const bool visible=dialog.Get() && vgui::ipanel()->IsVisible(dialog.Get());
        if (visible && !opened) Reset();
        opened=visible;
        if (!visible || !page.Get() || !vgui::ipanel()->IsVisible(page.Get())) return;
        const bool moved=Layout();
        const auto selection=Selected();
        if (selection==displayed && !moved) return;
        if (selection!=displayed && selection!=saved)
            vgui::ivgui()->PostMessage(dialog.Get(),new KeyValues("ApplyButtonEnable"),GetVPanel());
        sample->Update(displayed=selection);
    }
    void Commit(bool post)
    {
        if (!post)
        {
            // The hidden stock fields can write their previous color on
            // every Apply. Protect even a custom console RGB or size.
            for (unsigned i=0;i<values.size();++i) values[i]=Read(i);
            applying=true;
            return;
        }
        if (!applying) return;
        applying=false;
        const auto choice=Selected();
        if (choice.size!=saved.size) values[0]=Settings[choice.size];
        if (choice.color!=saved.color) values[1]=Colors[choice.color].setting;
        if (choice.type!=saved.type) values[2]=char('0'+choice.type);
        if (choice.translucent!=saved.translucent) values[3]=choice.translucent ? "1" : "0";
        for (unsigned i=0;i<values.size();++i)
            if (values[i]!=Read(i)) engine.Cvar_Set(Variables[i],values[i].c_str());
        // 10210 GameUI 10036F00 calls 1002C110 for the stock size. Its
        // queued command runs later than the color and checkbox writes.
        if (const char* command=SizeCommand(values[0])) engine.pfnClientCmd(command);
        saved=displayed=choice;
        sample->Update(choice);
    }
};
std::vector<vgui::DHANDLE<Options>> panels;
}

void Create(void* raw)
{
    auto* page=static_cast<vgui::Panel*>(raw);
    if (!page || !engine.Cvar_Set || !engine.pfnClientCmd || !engine.pfnGetCvarString || !engine.pfnGetCvarFloat ||
        !engine.pfnFillRGBA || !engine.pfnFillRGBABlend || Find(page->GetVPanel(),Group)) return;
    for (auto name:Original) if (!Find(page->GetVPanel(),name)) return;
    std::erase_if(panels,[](auto& p){return !p.Get();});
    panels.emplace_back();
    panels.back()=new Options(page);
}
void Apply(void* raw,bool post)
{
    auto* page=static_cast<vgui::Panel*>(raw);
    if (!page) return;
    for (auto& panel:panels) if (panel.Get() && panel->Owns(page->GetVPanel())) panel->Commit(post);
}
void Frame() { for (auto& panel:panels) if (panel.Get()) panel->Frame(); }
void Shutdown()
{
    for (auto& panel:panels) if (panel.Get()) delete panel.Get();
    panels.clear();
}
}
