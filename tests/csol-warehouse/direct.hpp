// SPDX-License-Identifier: GPL-3.0-or-later
// Included in tests/csol-buy-menu/direct.cpp inside fixture. This exercises
// the same client and asynchronous store as the actual B menu.
namespace wh=::csol::client::warehouse;
void WarehouseEditorTests(const wh::Profile& profile) {
    wh::Editor ui;
    ui.Open(profile,4);
    Check(!ui.editing && ui.revision==4 && ui.Size()==81 && ui.Range()==37,"81 host items in two columns");
    for (const auto& item:Catalog()) {
        const auto* card=ui.Lookup(item.id);
        Check(bool(card)==wh::Eligible(item),"catalog and inventory match");
        if (!card) continue;
        Check(card->name[0] && card->type>=0 && card->type<int(wh::GroupFor.size()) &&
            wh::GroupFor[card->type]==item.category,"item label and shortcut group");
    }
    ui.Search(profile,L"高压水冲");
    Check(ui.Size()==1 && ui.At(0)==ui.Lookup(68) && !ui.At(1),"Chinese search");
    ui.Search(profile,L"WaTeRgUn");
    Check(ui.Size()==1 && ui.At(0)==ui.Lookup(68),"alias search");
    ui.Search(profile,L"");
    ui.Scroll(1000);
    Check(ui.offset==37 && ui.At(6) && !ui.At(7) && !ui.At(-1) && !ui.At(8),"partial bottom row");
    ui.Scroll(-1);
    Check(!ui.offset,"scroll clamps at zero");
    for (int category=0;category<int(wh::Browse.size());++category) {
        ui.Category(profile,category);
        const auto all=ui.Size();
        Check(all>0 && ui.sub==-1,"category aggregate");
        if (ui.SubTypes().size()<2) continue;
        int count=0;
        for (int type=1;type<int(ui.SubTypes().size());++type) {
            ui.SubCategory(profile,type);
            count+=ui.Size();
        }
        Check(count==all,"subcategory coverage");
    }
    ui.Mode(profile,true);
    for (int side:{1,2}) for (int category:{0,1}) {
        ui.Team(profile,side);
        ui.Category(profile,category);
        for (int i=0;i<int(ui.SubTypes().size());++i) {
            ui.SubCategory(profile,i);
            const auto group=wh::GroupFor[ui.sub];
            Check(ui.slots==profile.Page(profile.order,side,group),"tab loads nine host positions");
            for (int off=0;off<=ui.Range();++off) {
                ui.Scroll(off);
                for (int c=0;c<8;++c) if (auto card=ui.At(c))
                    Check(card->type==ui.sub && profile.Allows(card->item,side,group),"filter respects side and ownership");
            }
        }
    }
    ui.Category(profile,0);
    Check(ui.team==2 && !ui.position && !ui.offset && !ui.sub,"CT SMG page");
    Check(!ui.Put(profile,ui.Lookup(68),9,false) && !ui.Put(profile,nullptr,0,false) &&
        !ui.Put(profile,ui.Lookup(16),0,false) && !ui.Put(profile,ui.Lookup(7),0,false),
        "invalid drops rejected");
    Check(ui.Put(profile,ui.Lookup(68),0,false) && ui.slots[0]==68 && ui.slots[5]==195 &&
        !ui.position,"drop exchanges slots without advancing");
    ui.position=8;
    ui.Erase(profile);
    Check(!ui.slots[8] && ui.position==0,"delete wraps to first slot");
    ui.position=3;
    ui.Erase(profile);
    Check(!ui.slots[3] && ui.position==4,"delete advances");
    Check(ui.Put(profile,ui.Lookup(195),4,true) && ui.position==3,"add selects first free slot");
    ui.Team(profile,1);
    Check(ui.slots==profile.Page(profile.order,1,3) && !ui.position,"T order independent");
    ui.Team(profile,2);
    Check(ui.slots[0]==68 && !ui.slots[3] && !ui.slots[8],"CT draft survives team switch");
    ui.Reset(profile);
    Check(ui.draft==profile.order,"reset clears just the edited group");
    Check(ui.Put(profile,ui.Lookup(68),0,true) && ui.position==1,"full group advances one place");
    ui.position=8;
    Check(ui.Put(profile,ui.Lookup(68),8,true) && ui.position==8,"full group clamps at nine");
    ui.SubCategory(profile,2);
    ui.Erase(profile);
    const auto rifle=ui.slots;
    ui.SubCategory(profile,3);
    Check(ui.slots==rifle,"assault and sniper share B4");
    ui.Reset(profile);
    Check(ui.draft.Edited(2,3) && !ui.draft.Edited(2,4),"reset leaves unrelated drafts");
    ui.Category(profile,1);
    ui.Erase(profile);
    const auto gear=ui.slots;
    ui.SubCategory(profile,1);
    Check(ui.slots==gear,"equipment families share B8");
    auto restricted=profile;
    std::erase(restricted.owned,68);
    ui.Open(restricted,5);
    ui.Search(restricted,L"watergun");
    Check(ui.Size()==0 && ui.revision==5 && !ui.editing && ui.draft==profile.order,
        "profile change clears old draft and hides unowned items");

    namespace layout=::csol::client::roomsui::layout;
    layout::Canvas canvas;
    for (auto [w,h]:{std::pair{640,480},{800,600},{1024,768},{1280,720},{1366,768},
                      {1440,900},{1920,1080},{2560,1440},{3440,1440},{3840,2160}}) {
        canvas.ResizeDesktop(w,h);
        const layout::Inventory pane(canvas);
        const layout::Desktop desktop(canvas,true);
        const auto button=desktop.Task(4);
        const auto inBounds=[&](layout::Rect r) {
            return canvas.X(r.x)>=0 && canvas.Y(r.y)>=0 && canvas.X(r.Right())<=w &&
                canvas.Y(r.Bottom())<=h;
        };
        Check(inBounds(pane.root) && inBounds(pane.close) && inBounds(button) && button.x==desktop.first+4*62 &&
            button.y+53==pane.root.y && (!desktop.extension || desktop.users.y>=pane.root.Bottom()) &&
            button.w==62 && button.h==64 && pane.root.h==709,"scaled inventory reachable");
        Check(pane.grid.x==128+505 && pane.grid.y-pane.root.y==123 &&
            pane.toggle.y-pane.root.y==648 && pane.search.x==128+851 &&
            pane.editor.x==128+32 && pane.editor.y-pane.root.y==125,"original tab parent");
        const auto px=[&](int x){return canvas.LocalX(canvas.X(x));};
        const auto py=[&](int y){return canvas.LocalY(canvas.Y(y));};
        for (int c=0;c<8;++c) for (auto rect:{pane.Card(c),pane.Add(c),pane.Favorite(c)}) {
            const int x=px(rect.x+rect.w/2),y=py(rect.y+rect.h/2);
            Check(pane.Cell(x,y)==c && rect.Contains(x,y),"projected inventory card hit");
        }
        for (int i=0;i<9;++i) {
            const auto r=pane.Row(i);
            const auto x=px(r.x+r.w/2),y=py(r.y+r.h/2);
            Check(pane.Slot(x,y,false)==i && pane.Slot(x,y,true)==i,"projected slot hit");
            Check(pane.Slot(x,r.Bottom(),false)<0 && pane.Slot(x,r.Bottom(),true)==(i==8?-1:i+1),
                "drag and click respect different gap hit rules");
        }
        for (int range=0;range<=37;++range) for (int off=0;off<=range;++off) {
            const auto thumb=pane.Thumb(off,range);
            Check(pane.Drag(py(thumb.y+3),3,range)==off &&
                pane.Cell(thumb.x,thumb.y)==-1,"scaled thumb round trip");
        }
    }
}
void WarehouseTests() {
    using wh::DecodeResult;
    using wh::Status;
    wh::Profile base;
    WarehouseEditorTests(base);
    const auto initial=wh::Encode(base);
    Check(!base.Owns(48) && !base.Owns(50) && !base.Owns(72),"random primary weapons excluded");
    Check(base.Owns(68) && base.Owns(197),"Water Gun and K3 granted");
    for (int i=896;i<=912;++i) Check(base.Owns(i),"all guest firearms and melee included");
    for (const auto& item:Catalog())
        Check(base.Owns(item.id)==wh::Collectible(item),"ownership matches purchase table");
    for (int side:{1,2}) for (int id:wh::Groups) {
        const auto display=base.Page(base.order,side,id);
        for (auto weapon:display)
            Check(!weapon || base.Allows(Find(weapon),side,id),"default side, category and ownership match");
    }
    Check(base.Page(base.order,2,3)[5]==68,"CT B36 default shortcut");
    wh::Order draft;
    Check(!base.Assign(draft,1,3,0,23) && !base.Assign(draft,2,3,0,7) &&
        !base.Assign(draft,2,1,0,68) && !base.Assign(draft,2,3,9,68) &&
        !base.Assign(draft,3,3,0,68) && !base.Assign(draft,2,7,0,68),"invalid editor requests rejected");
    Check(base.Assign(draft,2,3,0,68) && base.Page(draft,2,3)[5]==195 &&
        base.Page(draft,2,3)[0]==68 && !draft.Edited(1,3),"moving existing weapon exchanges two CT cells");
    Check(base.Assign(draft,2,3,1,0) && base.Page(draft,2,3)[1]==0 &&
        !draft.Edited(2,1),"clear one position");
    auto saved=base;
    saved.order=draft;
    auto document=wh::Encode(saved);
    wh::Profile parsed;
    Check(wh::Decode(document,parsed)==DecodeResult::Valid && parsed==saved,"ordered profile round trip");
    for (std::size_t i=0;i<document.size();++i)
        Check(wh::Decode(std::string_view(document).substr(0,i),parsed)==DecodeResult::Damaged && parsed==saved,
            "all truncations rejected atomically");
    Check(wh::Decode("Warehouse 4\n",parsed)==DecodeResult::Newer &&
        wh::Decode(std::string(wh::MaxBytes+1,' '),parsed)==DecodeResult::Damaged &&
        wh::Decode(document+"suffix",parsed)==DecodeResult::Damaged && parsed==saved,
        "future, oversized and trailing data preserve current profile");
    auto stale=document;
    stale.replace(stale.find("2.3 "),stale.find('\n',stale.find("2.3 "))-stale.find("2.3 "),
        "2.3 68 68 7 48 50 72 0 65535 16");
    Check(wh::Decode(stale,parsed)==DecodeResult::Update &&
        parsed.Page(parsed.order,2,3)==wh::Slots{68},"stale, duplicate and ineligible slots do not grant items");
    const auto v1=std::string("Warehouse 1\nmenu 1 2 3 4 5 6 7 8 9\n1\n2\n3 68 68 50 72 7 23\n4\n5\n6\n7\n8\n9\nend\n");
    Check(wh::Decode(v1,parsed)==DecodeResult::Update && parsed.Page(parsed.order,2,3)==wh::Slots{68,23} &&
        parsed.Page(parsed.order,1,3)==wh::Slots{68,7},"migrate old single list to separate teams");
    auto v2=v1;
    v2.replace(0,12,"Warehouse 2\nknown 68 195 48 50 72\nowned 195 72\n");
    Check(wh::Decode(v2,parsed)==DecodeResult::Update && !parsed.Owns(68) && !parsed.Owns(72) &&
        parsed.Owns(197) && parsed.Owns(195),"old absences retained, new weapons granted once");
    auto reset=draft;
    reset.Reset(2,3);
    Check(reset==base.order,"default restores this group");
    auto key=wh::KeyFor(0,std::to_string(GetCurrentProcessId())+"-fixture-"+std::to_string(GetTickCount64()));
    auto other=wh::KeyFor(key.tag,"");
    Check(key && other && key!=other && other==wh::KeyFor(key.tag,"renamed") &&
        key!=wh::KeyFor(0,"renamed") && !wh::KeyFor(0,""),"per-player identity and rename isolation");
    const auto root=wh::files::Folder();
    if (root.empty()) throw std::runtime_error("no isolated profile folder");
    const auto first=wh::files::Filename(root,key),second=wh::files::Filename(root,other);
    if (std::filesystem::exists(first) || std::filesystem::exists(second))
        throw std::runtime_error("fixture profile already exists");
    const bool existing=std::filesystem::exists(root);
    auto wait=[](wh::Store& store) {
        const auto start=GetTickCount64();
        while (store.Busy() && GetTickCount64()-start<10000) {store.Poll();Sleep(1);}
        Check(!store.Busy(),"background profile operation finished");
        return store.State();
    };
    auto& store=wh::Profiles();
    store.Select(key);
    store.Select(other);
    Check(wait(store)==Status::Ready && store.Steam() && store.Current()==base,"late load cannot switch players");
    store.Select(key);
    Check(wait(store)==Status::Ready && !store.Steam() && store.Current()==base,"load local profile");
    std::string content;
    Check(wh::files::Load(first,content)==wh::files::Read::Found && content==initial,"first use materializes profile");
    const auto revision=store.Revision();
    Check(!store.Save(draft,revision+1),"reject stale editor revision");
    auto bad=draft;
    bad.teams[1][2].slots[3]=68;
    Check(!store.Save(bad,revision),"refuse duplicated order");
    wh::Store concurrent;
    concurrent.Select(key);
    Check(wait(concurrent)==Status::Ready && concurrent.Current()==base,"concurrent profile snapshot");
    Check(store.Save(draft,revision) && !store.Save(draft,revision),"only one write in flight");
    Check(wait(store)==Status::Ready && store.Current()==saved,"commit full snapshot");
    Check(concurrent.Save(wh::Order{},concurrent.Revision()) && wait(concurrent)==Status::Conflict &&
        !concurrent.Editable(),"second writer sees changed bytes");
    concurrent.Shutdown();
    store.Shutdown();
    store.Select(key);
    Check(wait(store)==Status::Ready && store.Current()==saved,"load persisted order after client restart");
    if (std::filesystem::is_regular_file(ResourcePath(ArsenalPresentationResource))) {
        Deliver(Kind::Capability,ArsenalPresentationRevision);
        Check(Load(),"use current full catalog");
        team=2;Fresh();Layout();Key('3',true);
        const auto& rows=Rows();
        Check(rows.size()>9 && rows[0]==Find(68) && !rows[1] && rows[5]==Find(195) && rows[9]==Find(245),
            "CT page preserves empty slot and overflow order");
        Check(std::count(rows.begin(),rows.end(),Find(68))==1,"pinned weapon is not duplicated on later pages");
        const auto previous=favorites;
        hover=1;detailItem=68;UpdateDetail();Paint();EditFavorite(1);Key('2',true);
        Check(visible && commands.empty() && detailItem==0 && favorites==previous,"blank slot ignores hover, favorite and digit");
        Key('1',true);
        Check(!visible && commands==std::vector<std::string>{"csol_buy 7 68\n"},"B31 sends the selected Water Gun");
        Fresh();Layout();ClickSlot(2);ClickSlot(0);
        Check(!visible && commands==std::vector<std::string>{"csol_buy 7 68\n"},"mouse and digit order match");
        Fresh();Select(2);Click(11);Select(0);
        Check(commands==std::vector<std::string>{"csol_buy 7 245\n"},"displaced item remains on continuation page");
        Fresh();Select(2);Click(20);
        Check(team==1 && Rows().front()==Find(195),"T order remains untouched");
        Click(21);
        Check(team==2 && Rows().front()==Find(68),"CT order restored after team switch");
        query=L"watergun";rowsCategory=-2;
        Check(Rows()==std::vector<const Item*>{Find(68)},"search bypasses blank cells");
        Fresh();offers.erase(68);Select(2);Select(0);
        Check(visible && Rows()[0]==nullptr && commands.empty(),"missing quote cannot buy a pinned item");
        Fresh();offers[68].result=Result::Unavailable;Select(2);Select(0);
        Check(visible && commands.empty(),"server eligibility wins");
        Fresh();balance=0;Select(2);Select(0);
        Check(visible && commands.empty(),"balance still checked");
        for (int slot:{5,6}) {
            Fresh();Select(slot);
            Check(commands==std::vector<std::string>{slot==5?"csol_buy 7 2001\n":"csol_buy 7 2002\n"},
                "ammunition shortcuts stay fixed");
        }
        Fresh();Select(2);EditFavorite(0);Check(std::find(favorites.begin(),favorites.end(),68)!=favorites.end(),
            "favorites use the displayed item");
        favorites=previous;SaveFavorites();
        Deliver(Kind::Capability);Check(Load(),"restore ordinary menu");
    }
    Check(store.Save(wh::Order{},store.Revision()),"submit save before player switch");
    store.Select(other);
    Check(wait(store)==Status::Ready && store.Steam() && store.Current()==base,"late save stays with old player");
    store.Select(key);
    Check(wait(store)==Status::Ready && store.Current()==base,"save completed under original identity");
    {
        const wh::files::Handle locked(CreateFileW((first+L".lock").c_str(),DELETE,0,nullptr,
            CREATE_NEW,FILE_FLAG_DELETE_ON_CLOSE,nullptr));
        Check(bool(locked) && store.Save(draft,store.Revision()) && wait(store)==Status::WriteFailed &&
            store.Current()==base,"lock failure leaves applied order untouched");
    }
    Check(store.Save(draft,store.Revision()) && wait(store)==Status::Ready,"retry after release");
    Check(wh::files::Write(first,"Warehouse 50\n",true) && store.Save(wh::Order{},store.Revision()) &&
        wait(store)==Status::Newer && !store.Editable() && wh::files::Load(first,content)==wh::files::Read::Found &&
        content=="Warehouse 50\n","external upgrade protected");
    Check(wh::files::Write(first,"",true),"simulate empty profile");
    store.Select(key,true);
    Check(wait(store)==Status::Damaged && !store.Editable() &&
        wh::files::Load(first,content)==wh::files::Read::Found && content.empty(),"empty profile left intact");
    {
        const wh::files::Handle file(CreateFileW(first.c_str(),GENERIC_WRITE,0,nullptr,
            OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
        Check(bool(file) && wh::files::Plain(file.h,false) && SetFilePointer(file.h,wh::MaxBytes+1,nullptr,FILE_BEGIN)==wh::MaxBytes+1 &&
            SetEndOfFile(file.h),"simulate oversized profile in isolated fixture");
    }
    store.Select(key,true);
    Check(wait(store)==Status::ReadFailed && !store.Editable() &&
        std::filesystem::file_size(first)==wh::MaxBytes+1,"oversized profile left intact");
    store.Shutdown();
    Check(DeleteFileW(first.c_str()) && DeleteFileW(second.c_str()),"remove the two synthetic profiles only");
    if (!existing) Check(RemoveDirectoryW(root.c_str()),"synthetic profile directory is empty");
    std::cout<<"warehouse sides=2 groups=7 slots=9 owned="<<base.owned.size()<<" bytes="<<initial.size()<<"\n";
}
