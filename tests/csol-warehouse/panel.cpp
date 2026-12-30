// SPDX-License-Identifier: GPL-3.0-or-later
// Controlled boundaries for the production warehouse. Record the Surface2
// commands before rasterization, preview calls and WAV dispatch in memory.
// No window, game client, Steam session, audio playback or room connection.
#define main BuyMenuFixture
#include "tests/csol-buy-menu/direct.cpp"
#undef main
#include <mmsystem.h>
#include <iomanip>
// buy_menu.cpp contains a private Image function in the enclosing namespace.
namespace csol::client::roomsui {using csol::Image;}
#include "native/csol/client/rooms/warehouse_panel.hpp"

namespace warehouse_test {
using namespace csol;
using namespace csol::client;
using namespace csol::client::roomsui;
void Diagnostic(const char* format,...) {
    va_list args;
    va_start(args,format);
    std::vfprintf(stderr,format,args);
    va_end(args);
}
unsigned waves{};
const void* wave{};
BOOL CaptureSound(LPCWSTR sound,HMODULE,DWORD flags) {
    if (sound) {
        ++waves;
        wave=sound;
        fixture::Check((flags&SND_MEMORY) && (flags&SND_ASYNC) && !std::memcmp(sound,"RIFF",4),"memory WAV dispatch");
    }
    return TRUE;
}
}
#define PlaySoundW warehouse_test::CaptureSound
#include "native/csol/client/rooms/scene.cpp"
#undef PlaySoundW

namespace warehouse_test {
struct PreviewBoundary {
    inline static std::array<int,3> press{},move{};
    inline static int releases{},up{-1},paint{},selected{},wheel{},ready{};
    inline static bool bound{};
    void Bind(InventoryArt& art) {bound=art.Ready();}
    void Prepare() {fixture::Check(bound,"bind inventory before preparing preview");++ready;}
    void Release() {++releases;}
    void Clear() {selected=0;}
    void Reset() {selected=0;}
    void Press(int x,int y,int b) {press={x,y,b};}
    void Move(int x,int y) {move={x,y};}
    void Up(int b) {up=b;}
    void Wheel(int delta) {wheel+=delta;}
    template<class Owner> void Paint(Rect area,const layout::Canvas&,const buy::Item* item,Owner&,int,int) {
        fixture::Check(area.x==134 && area.y==154 && area.w==493 && area.h==555,"preview bounds");
        ++paint;
        selected=item?item->id:0;
    }
};
struct DrawBoundary final:vgui::SurfaceStub {
    unsigned uploads{},deletes{},quads{},texts{},tabs{};
    int texture{},x{},y{},alpha{};
    std::array<int,4> color{};
    std::ofstream out;
    HDC dc{};
    HANDLE installed{};
    std::array<HFONT,2> faces{};
    explicit DrawBoundary(const std::filesystem::path& file) {
        std::ifstream stream(file,std::ios::binary);
        std::vector<char> bytes{std::istreambuf_iterator<char>{stream},{}};
        DWORD count{};
        installed=AddFontMemResourceEx(bytes.data(),DWORD(bytes.size()),nullptr,&count);
        dc=CreateCompatibleDC(nullptr);
        fixture::Check(installed && count && dc,"process-private inventory font");
        for (int i=0;i<2;++i) {
            faces[i]=CreateFontW(-(14+2*i),0,0,0,0,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
                OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,L"DFYuanW9-GB");
            fixture::Check(faces[i]!=nullptr,"inventory font handle");
        }
    }
    ~DrawBoundary() {
        if (dc) DeleteDC(dc);
        for (auto font:faces) if (font) DeleteObject(font);
        if (installed) RemoveFontMemResourceEx(installed);
    }
    int CreateNewTextureID(bool procedural) override {fixture::Check(procedural,"procedural atlas");return 812;}
    void DrawSetTextureRGBA(int id,const unsigned char* data,int w,int h,int,bool) override {
        fixture::Check(id==812 && data && w==2048 && h==2048,"WIC decoded original atlas exactly once");
        ++uploads;
    }
    void DeleteTextureByID(int id) override {++deletes;fixture::Check(id==812,"exact atlas release");}
    void DrawSetTexture(int id) override {texture=id;}
    void DrawSetColor(int,int,int,int a) override {alpha=a;}
    void DrawTexturedPolygon(int n,vgui::Vertex_t* p) override {
        ++quads;
        fixture::Check(n==4 && texture==812,"one atlas per quad");
        const auto a=p[0],b=p[2];
        fixture::Check(a.m_Position.x<b.m_Position.x && a.m_Position.y<b.m_Position.y &&
            a.m_TexCoord.x>=0 && a.m_TexCoord.x<b.m_TexCoord.x && b.m_TexCoord.x<=1 &&
            a.m_TexCoord.y>=0 && a.m_TexCoord.y<b.m_TexCoord.y && b.m_TexCoord.y<=1,
            "positive quad and valid UV span");
        if (a.m_Position.y==106 && b.m_Position.y==134 && b.m_Position.x-a.m_Position.x==4) {
            const auto left=154+96*int(tabs%12/2)+91*int(tabs%2);
            fixture::Check(a.m_Position.x==left,"type-1 tab caps follow the final group layout");
            ++tabs;
        }
        if (!out.is_open()) return;
        out<<"P "<<int(a.m_Position.x)<<" "<<int(a.m_Position.y)<<" "<<int(b.m_Position.x)<<" "
           <<int(b.m_Position.y)<<" "<<int(a.m_TexCoord.x*2048)<<" "<<int(a.m_TexCoord.y*2048)
           <<" "<<int(b.m_TexCoord.x*2048)<<" "<<int(b.m_TexCoord.y*2048)<<" "<<alpha<<'\n';
    }
    vgui::HFont CreateFont() override {return 1;}
    int GetFontTall(vgui::HFont f) override {return f==2?16:14;}
    void GetTextSize(vgui::HFont f,const wchar_t* value,int& w,int& h) override {
        SelectObject(dc,faces[f==2]);
        SIZE extent{};
        GetTextExtentPoint32W(dc,value,int(std::wcslen(value)),&extent);
        w=extent.cx;
        h=extent.cy;
    }
    void DrawSetTextPos(int a,int b) override {x=a;y=b;}
    void DrawSetTextColor(int r,int g,int b,int a) override {color={r,g,b,a};}
    void DrawPrintText(const wchar_t* text,int n,vgui::FontDrawType_t) override {
        ++texts;
        if (!out.is_open()) return;
        char utf8[512];
        const int count=WideCharToMultiByte(CP_UTF8,0,text,n,utf8,sizeof(utf8),nullptr,nullptr);
        out<<"T "<<x<<" "<<y;
        for (auto c:color) out<<" "<<c;
        out<<" "<<std::string_view(utf8,count)<<'\n';
    }
};

struct PanelFixture:InventoryPanel<PreviewBoundary> {
    void Run(DrawBoundary& drawing) {
        canvas_.ResizeDesktop(1280,768);
        const layout::Inventory ui(canvas_);
        const layout::Desktop desktop(canvas_,true);
        const auto raw=Resource(GetModuleHandleW(nullptr),2301);
        fixture::Check(!raw.empty(),"2301 resource accessible in fixture");
        art_.Prepare(nullptr);
        fixture::Check(art_.inventory.Ready() && drawing.uploads==1,"embedded 2301 independent of RoomLink");
        if (!art_.inventory.Ready()) throw std::runtime_error("inventory atlas missing");
        Fonts(0);
        fonts_.fill(1);
        fonts_[BallotFace]=2;
        PrepareWarehouse();
        PositionWarehouse();
        auto& store=warehouse::Profiles();
        auto poll=[&]() {
            const auto end=GetTickCount64()+5000;
            bool closed=false;
            do {
                closed|=TickWarehouse();
                if (!store.Busy()) return closed;
                Sleep(1);
            } while (GetTickCount64()<end);
            throw std::runtime_error("profile worker timeout");
        };
        auto click=[&](Rect r) {
            const auto x=r.x+r.w/2,y=r.y+r.h/2;
            const bool closed=WarehouseMouse(x,y,0);
            WarehouseUp(x,y,0);
            return closed;
        };
        auto paint=[&](const char* path) {
            drawing.out.open(path,std::ios::binary);
            PaintWarehouse(0,0,true);
            drawing.out.close();
            fixture::Check(drawing.out.good(),"wrote controlled command stream");
        };
        const auto folder=warehouse::files::Folder();
        if (folder.empty() || std::filesystem::exists(folder)) throw std::runtime_error("requires fresh fixture");
        OpenWarehouse();
        fixture::Check(!poll() && store.Editable() && !store.Steam(),"isolated local profile");
        const auto path=warehouse::files::Filename(folder,warehouse::KeyFor(0,"test-warehouse"));
        fixture::Check(std::filesystem::is_regular_file(path),"test uses only its synthetic profile");
        paint("inventory.txt");
        fixture::Check(drawing.tabs==12,"six original inventory tabs, small texture caps");
        fixture::Check(PreviewBoundary::ready==1 && PreviewBoundary::paint==1 && !PreviewBoundary::selected,
            "browse opens preview first");
        WarehouseSearch(L"watergun");
        click(ui.Card(0));
        PaintWarehouse(-1,-1,false);
        fixture::Check(PreviewBoundary::selected==68,"select water gun for preview");
        for (int button:{0,1,2}) {
            WarehouseMouse(ui.preview.x+450,ui.preview.y+18,button);
            fixture::Check(WarehouseCaptured() && PreviewBoundary::press==std::array<int,3>{450,18,button},
                "right, left and middle input relative to model bounds");
            WarehouseMove(ui.preview.x-1,ui.preview.y+31);
            fixture::Check(PreviewBoundary::move[0]==-1 && PreviewBoundary::move[1]==31,
                "captured model drag outside its box");
            WarehouseUp(0,0,button);
            fixture::Check(!WarehouseCaptured() && PreviewBoundary::up==button,"release model capture");
        }
        WarehouseWheel(ui.preview.x+1,ui.preview.y+1,-1);
        fixture::Check(PreviewBoundary::wheel==-1,"model wheel forwarding");
        WarehouseSearch(L"");
        click(ui.toggle);
        click(ui.editor.At(64,3,3,6));
        fixture::Check(wave==art_.inventory.sounds[1].data(),"CT tab dispatches archived audio");
        const auto previewPaint=PreviewBoundary::paint;
        paint("editing.txt");
        fixture::Check(PreviewBoundary::paint==previewPaint,"editor takes preview place");
        WarehouseSearch(L"高压水冲");
        click(ui.Favorite(0));
        fixture::Check(buy::ParseFavorites(fixture::favoriteStrings[1])[0]==68 &&
            !buy::ParseFavorites(fixture::favoriteStrings[0])[0],"favorites route to CT");
        click(ui.Favorite(0));
        fixture::Check(!buy::ParseFavorites(fixture::favoriteStrings[1])[0],"toggle favorite off");
        const auto origin=ui.Card(0);
        WarehouseMouse(origin.x+100,origin.y+35,0);
        fixture::Check(WarehouseCaptured(),"begin drag from actual item card");
        WarehouseCancel();
        fixture::Check(!WarehouseCaptured(),"cancel on capture loss");
        WarehouseMouse(origin.x+100,origin.y+35,0);
        WarehouseMove(ui.Row(0).x+10,ui.Row(0).y+10);
        WarehouseUp(ui.Row(0).x+10,ui.Row(0).y+10,0);
        fixture::Check(!WarehouseCaptured() && wave==art_.inventory.sounds[0].data() && waves==2,"drop dispatches WAV");
        fixture::Check(!store.Current().order.Edited(2,3),"uncommitted draft cannot alter B menu");
        paint("dropped.txt");
        fixture::Check(!click(ui.toggle) && !poll() && store.State()==warehouse::Status::Ready,
            "complete edit preserves warehouse and waits for save");
        const auto& current=store.Current();
        fixture::Check(current.Page(current.order,2,3)[0]==68 && current.Page(current.order,2,3)[5]==195 &&
            !current.order.Edited(1,3),"dragged order committed to CT only");
        WarehouseSearch(L"");
        click(ui.toggle);
        click(ui.Row(1));
        click(ui.erase);
        click(ui.Row(1)); // Delete advances the selection to the next slot.
        WarehouseSearch(L"watergun");
        click(ui.Add(0));
        fixture::Check(waves==3 && wave==art_.inventory.sounds[0].data(),"add-button dispatches original audio");
        fixture::Check(!click(ui.close) && poll() && current.Page(current.order,2,3)[1]==68,
            "close after completing pending write");
        HideWarehouse();
        OpenWarehouse();
        poll();
        click(ui.toggle);
        click(ui.editor.At(64,3,3,6));
        click(ui.reset);
        fixture::Check(!EscapeWarehouse() && current.Page(current.order,2,3)[1]==68,"escape discards draft");
        click(ui.toggle);
        click(ui.editor.At(64,3,3,6));
        click(ui.reset);
        fixture::Check(!click(ui.toggle) && !poll() && !current.order.Edited(2,3),"reset commits only current group");
        const auto handle=ui.Thumb(0,37);
        WarehouseMouse(handle.x+5,handle.y+3,0);
        fixture::Check(WarehouseCaptured(),"thumb capture");
        WarehouseMove(handle.x+5,ui.scroll.Bottom());
        WarehouseUp(0,0,0);
        fixture::Check(!WarehouseCaptured(),"thumb release");
        WarehouseWheel(ui.grid.x+20,ui.grid.y+10,100);
        click(ui.toggle);
        click(ui.sub);
        paint("dropdown.txt");
        fixture::Check(!EscapeWarehouse() && !WarehouseCaptured(),"escape dismisses dropdown first");
        PaintWarehouse(-1,-1,true);
        const auto start=drawing.quads,reads=fixture::reads;
        allocation_probe::calls=0;
        allocation_probe::active=true;
        for (int i=0;i<100;++i) {
            TickWarehouse();
            PaintWarehouse(0,0,true);
        }
        allocation_probe::active=false;
        fixture::Check(!allocation_probe::calls && drawing.uploads==1 && fixture::reads==reads && drawing.quads>start,
            "warehouse frame and paint reuse one upload without new allocations or game reads");
        fixture::Check(!EscapeWarehouse() && EscapeWarehouse(),"escape returns to lobby after leaving editor");
        fixture::Check(!click(desktop.Task(3)) && click(desktop.Task(4)) && click(desktop.Task(0)),
            "only back and inventory on the taskbar close the warehouse");
        click(ui.toggle);
        click(ui.editor.At(64,3,3,6));
        click(ui.erase);
        fixture::Check(!click(desktop.Task(0)) && poll() && current.order.Edited(2,3),
            "return button waits for the CT draft commit");
        HideWarehouse();
        ReleaseWarehouse();
        art_.Release();
        fixture::Check(PreviewBoundary::releases==1 && drawing.deletes==1,"preview and atlas released once");
        store.Shutdown();
        fixture::Check(DeleteFileW(path.c_str()) && RemoveDirectoryW(folder.c_str()),"remove isolated test profile only");
        std::cout<<"warehouse pass100 allocations="<<allocation_probe::calls<<" quads="<<(drawing.quads-start)
            <<" uploads="<<drawing.uploads<<" released="<<drawing.deletes<<" sound_requests="<<waves<<'\n';
    }
};
}
int main(int argc,char** argv) {
    if (argc!=2) return 2;
    fixture::Setup();
    using namespace csol::client;
    engine.Con_Printf=warehouse_test::Diagnostic;
    engine.pfnGetCvarString=[](const char* name) {
        static char player[]="test-warehouse";
        if (!std::strcmp(name,"name")) return player;
        return fixture::favoriteStrings[!std::strcmp(name,"csol_buy_favorites_ct")].data();
    };
    engine.Cvar_Set=[](const char* name,const char* text) {
        fixture::favoriteStrings[!std::strcmp(name,"csol_buy_favorites_ct")]=text;
    };
    warehouse_test::DrawBoundary drawing(argv[1]);
    buy_native::Input cursor;
    g_pVGuiSurface2=&drawing;
    g_pVGuiInput2=&cursor;
    try {
        warehouse_test::PanelFixture panel;
        panel.Run(drawing);
    } catch (const std::exception& e) {
        ++fixture::failures;
        std::cerr<<"EXCEPTION "<<e.what()<<'\n';
    }
    g_pVGuiSurface2=nullptr;
    g_pVGuiInput2=nullptr;
    std::cout<<"checks="<<fixture::checks<<" failures="<<fixture::failures<<'\n';
    return fixture::failures?1:0;
}
