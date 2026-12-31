#define UB_MENU_TEST
#undef NDEBUG
#include "../src/ui/menu.cpp"
#include <cassert>
#include <string_view>
#include "menu_parts.h"

static ub::Module* installed;
ub::Module* ub::Registered(const char* name) {
    for (auto m = installed; m; m = m->next) if (!strcmp(name, m->name)) return m;
    return nullptr;
}

static void Subsets() {
    char temp[MAX_PATH], path[MAX_PATH];
    assert(GetTempPathA(MAX_PATH, temp) && GetTempFileNameA(temp, "ubm", 0, path));
    for (unsigned mask = 0; mask <= ub::parts::Players; ++mask) {
        installed = menu_test::Modules(mask);
        const bool graphics = (mask & ub::parts::Graphics) != 0;
        assert(ub::preset::Available() == graphics);
        assert(Changes{}.Allows(Ultra) == graphics);
        for (auto& listener : listeners) listener = [](const char*) {};
        for (bool file : {false,true}) {
            for (bool spk : {false,true}) for (bool extra : {false,true}) {
                menu_test::vulkan = file;
                hasSpeaker = spk ? +[] { return true; } : nullptr;
                hasExtras = extra ? +[] { return true; } : nullptr;
                Tabs tabs;
                tabs.Build(graphics, Present);
                assert(bool(tabs.num) == bool(mask));
                assert((tabs.list[Performance].num && tabs.list[Performance].items[1] == presetRow) == graphics);
                for (int i = 0; i < count; ++i) {
                    const auto& row = settings[i];
                    auto entry = ub::parts::Lookup(row.module);
                    assert(entry);
                    bool expected = (entry->hosts & mask) != 0;
                    if (!strcmp(row.key, "Backend")) expected &= file;
                    if (!strcmp(row.key, "AntiLag")) expected &= (mask & ub::parts::Rate) != 0;
                    if (!strcmp(row.key, "ControllerSpeaker") || !strcmp(row.key, "ControllerVolume")) expected &= spk;
                    if (row.choices == padButtons) expected &= extra;
                    assert(Present(i) == expected);
                    assert(tabs.available[i] == expected);
                }
            }
        }
        hasSpeaker = nullptr;
        hasExtras = nullptr;
        FILE* f = fopen(path, "wb");
        assert(f);
        fputs("[Menu]\r\n; retain this comment\r\nPreset=ultra\r\nPresetVersion=0\r\nKeep=  7\r\n[Rate]\r\nLimit=0\r\n", f);
        fclose(f);
        auto before = menu_test::MenuSection(path);
        menu_test::SaveBoth(path,mask);
        assert((menu_test::MenuSection(path) != before) == graphics);
    }
    assert(DeleteFileA(path));
    // An installed module with no live handler must not produce a dead control.
    int live = 0;
    for (int i = 0; i < count; ++i) if (settings[i].mode != Restart) {
        auto owner = ub::Registered(settings[i].module);
        assert(owner);
        owner->on = false;
        assert(!Present(i));
        owner->on = true;
        listeners[i] = nullptr;
        assert(!Present(i));
        ++live;
    }
    assert(live);
    assert(PageEnabled());
}


// These are fractions of the 16:9 settings panel, not of the whole monitor.
void Layouts() {
    Tabs all;
    all.Build(true, [](int){ return true; });
    assert(all.largest >= 0);
    const int maximum = all.list[all.largest].num;
    static_assert(Input + 1 == Controller && Controller + 1 == Interface && Practice + 1 == Speedrun && tabCount == 13 && count == 119);
    assert(all.list[Practice].num == 5 && all.list[Input].num == 8 && all.list[Controller].num == 15 && all.list[Interface].num == 14);
    assert(maximum <= 15); // Group and at most 14 rows
    struct View { int w, h; };
    for (auto v : {View{1280,720},{1920,1080},{2560,1440},{3840,2160},{1024,768},{3440,1440}}) {
        float scale = std::min(v.w / 1280.f, v.h / 720.f);
        for (int n = 2; n <= maximum; ++n) {
            float previous = 0;
            for (int i = 0; i < n; ++i) {
                auto y = Placement(i,n);
                assert(y.start > previous && y.end <= 1);
                assert((y.end-y.start)*363*scale > 21*scale);
                previous = y.end;
            }
        }
    }
}

constexpr int Index(const char* key) {
    for (int i = 0; i < count; ++i) if (std::string_view(settings[i].key) == key) return i;
    return -1;
}

bool Installed(int i, int mask) {
    const char* optional[] = {"CharacterModels","GlassReflections","FloorReflections","CharacterShadows","SceneryDistance"};
    for (int bit = 0; bit < (int)std::size(optional); ++bit)
        if (!strcmp(settings[i].key,optional[bit])) return mask & (1 << bit);
    return true;
}
void Sections() {
    Tabs tabs;
    for (int mask = 0; mask < 32; ++mask) {
        auto present = [=](int i) { return Installed(i,mask); };
        int seen[count]{};
        tabs.Build(true,present);
        assert(tabs.first == Performance && tabs.num == tabCount);
        assert(tabs.largest >= 0);
        int t = tabs.first;
        do {
            const auto& visible = tabs.list[t];
            assert(tabs.list[tabs.largest].num >= visible.num);
            assert(visible.num > 1 && visible.items[0] == selector && tabs.Restore(t) == t);
            for (int r = 1; r < visible.num; ++r) {
                int i = visible.items[r];
                if (t == Performance && r == 1) { assert(i == presetRow); continue; }
                assert(i >= 0 && i < count && tabs.available[i] && settings[i].tab == t);
                assert(*settings[i].title && *settings[i].help);
                ++seen[i];
            }
            int next = tabs.Next(t,1);
            assert(tabs.Next(next,-1) == t);
            t = next;
        } while (t != tabs.first);
        for (int i = 0; i < count; ++i) assert(seen[i] == int(present(i)));
    }
    tabs.Build(false, [](int i){return settings[i].tab == World || settings[i].tab == Speedrun;});
    assert(tabs.num == 2 && tabs.Next(World,1) == Speedrun && tabs.Next(Speedrun,1) == World);
    assert(tabs.Restore(Camera) == World && tabs.Restore(-1) == World);
    tabs.Build(false, [](int i){return settings[i].tab == World;});
    assert(tabs.num == 1 && tabs.first == World && tabs.Next(World,-1) == World);
    tabs.Build(false, [](int){return false;});
    assert(!tabs.num && tabs.largest < 0);
    tabs.Build(true, [](int){return false;});
    assert(tabs.num == 1 && tabs.list[Performance].items[1] == presetRow);
    assert(lightStrength.n == 21 && !strcmp(lightStrength.items[10].value,"1.0"));
    assert(!wcscmp(lightStrength.items[20].caption,L"200%"));
    assert(!strcmp(softness.items[1].value,"0.25") && !strcmp(softness.items[6].value,"1.5"));
}

void Presets() {
    Changes open;
    for (int i = 0; i < 7; ++i) {
        open.preset = i > highest ? Preset(i - highest) : Custom;
        for (int step : {-1,1})
            assert(open.NextPreset(step,[](Preset){return true;}) == Cycle(open.preset,3,step));
        for (int step : {-1,1})
            assert(open.NextQuality(std::min(i,highest),step,[](Preset){return true;}) == (i+step+7)%7);
    }
    assert(Samples(Frames,2,3)==0 && Samples(Ultra,2,3)==2);
    for (int missing : {-1,0}) for (int current : {0,1,3})
        assert(Samples(Ultra,missing,current)==current);
    assert(OffersCity(true,UbCityVersion) && !OffersCity(false,UbCityVersion) && !OffersCity(true,0) && !OffersCity(true,UbCityVersion-1));
    assert(!strcmp(Value("CharacterShadows",Frames),"0") && !strcmp(Value("CharacterShadows",Ultra),"1"));
    assert(!strcmp(Value("SceneryDistance",Frames),"0") && !strcmp(Value("SceneryDistance",Ultra),"1"));
    for (const auto& v : values) {
        int occurrences = 0;
        for (const auto& other : values) occurrences += !strcmp(v.key,other.key);
        assert(occurrences == 1);
        if (strcmp(v.key,"AntiAliasing")) {
            bool found = false;
            for (const auto& s : settings) if (!strcmp(s.key,v.key)) found = true;
            assert(found);
        }
    }
    for (const char* key : {"Limit","KeepFps","SmallestScene","FrameRate","Backend","AntiLag","HDR","PaperWhite","Peak",
                            "RawMouse","MouseSmoothing","ButtonPrompts","SkipIntro","LateInput","EngineRate"})
        assert(!Value(key,Frames) && !Value(key,Ultra));
    for (const auto& s : settings) if (!strcmp(s.key,"MouseSmoothing")) {
        assert(!strcmp(s.fallback,"auto") && s.mode==Live && s.count==3);
        assert(!strcmp(s.choices[0].value,"auto") && !strcmp(s.choices[1].value,"0") && !strcmp(s.choices[2].value,"1"));
    }
    for (int mask = 0; mask < 64; ++mask) {
        Changes changes;
        bool city = (mask & 32) != 0;
        for (int i=0; i<count; ++i) {
            auto& s=settings[i];
            changes.used[i] = Installed(i,mask);
            changes.edits[i].Begin(s,s.fallback,0,false,city);
        }
        int changesSeen[count]{};
        for (Preset preset : {Frames, Ultra, Frames}) {
            changes.Stage(preset,[&](int i) { assert(changes.used[i]); ++changesSeen[i]; });
            assert(changes.preset==preset && changes.Matches(preset));
            for (int i=0; i<count; ++i) {
                auto& e = changes.edits[i];
                const auto& s = settings[i];
                auto v = changes.Target(i,preset);
                if (!v) assert(!e.Dirty() && !changesSeen[i]);
                else {
                    assert(e.selected < e.options && !strcmp(e.Current(s).value,v));
                    e.Step(1);
                    assert(!changes.Matches(preset));
                    e.Step(-1);
                }
            }
            if (changes.used[Index("FloorReflections")]) assert(changes.edits[Index("FloorReflections")].selected == (preset == Ultra));
            if (changes.used[Index("GlassReflections")] && !city) assert(changes.edits[Index("GlassReflections")].selected < 3);
        }
        for (auto& e : changes.edits) { e.Cancel(); assert(!e.Dirty()); }
        assert(!changes.RestartPending());
        changes.edits[Index("Reflections")].Begin(settings[Index("Reflections")],"special",0,true);
        changes.Stage(Frames,[](int){assert(false);});
        for (auto& e : changes.edits) assert(!e.Dirty());
    }
    Edit e{};
    e.Begin(settings[Index("GlassReflections")],"3",0);                                    // saved with the city, opened without it: works as Mirror and stays in the file
    assert(!wcscmp(e.Current(settings[Index("GlassReflections")]).caption,L"Mirror") && !e.Dirty() && !strcmp(e.initial,"3"));
    e.Begin(settings[Index("GlassReflections")],"3",0,false,true);
    assert(!wcscmp(e.Current(settings[Index("GlassReflections")]).caption,L"All buildings"));
}

void FeatureRows() {
    struct Row { const char* key; Tab tab; Mode mode; const char *initial, *changed; int options; };
    const Row rows[] = {
        {"Supersampling", Performance, Restart, "100", "150", 5},
        {"Bloom", Camera, Live, "100", "0", 21},
        {"CameraMotion", Camera, Live, "100", "75", 5},
        {"Key", Camera, Live, "F11", "0", 6},
        {"ButtonPrompts", Input, Prompts, "follow", "playstation", 4},
        {"EvenMouse", Input, Live, "0", "1", 2},
        {"MouseSpeed", Input, Live, "1.00", "0.05", 80},
        {"Spatial", Audio, Restart, "1", "0", 2},
        {"SharpHUD", Interface, Live, "0", "1", 2},
        {"Backup", Interface, Restart, "1", "0", 2},
        {"Keep", Interface, Restart, "10", "20", 5},
        {"OfflineTrials", Interface, Restart, "0", "1", 2},
        {"ExactClock", Speedrun, Live, "1", "0", 2},
        {"ControllerFeel", Controller, Live, "2", "1", 3},
        {"Touchpad", Controller, Live, "1", "0", 2},
        {"TouchLook", Controller, Live, "100", "0", 7},
        {"GyroLook", Controller, Live, "0", "1.5", 7},
        {"ButtonL4", Controller, Live, "x", "lt", 17},
        {"ButtonR4", Controller, Live, "y", "rt", 17},
        {"ButtonL5", Controller, Live, "b", "back", 17},
        {"ButtonR5", Controller, Live, "a", "0", 17},
        {"ControllerSpeaker", Controller, Live, "1", "2", 3},
        {"ControllerVolume", Controller, Live, "100", "150", 7},
        {"StickDeadZone", Controller, Live, "-1", "10", 10},
        {"LookCurve", Controller, Live, "100", "125", 7},
        {"LookSpeed", Controller, Live, "100", "85", 7},
        {"InvertStick", Controller, Live, "0", "1", 2},
        {"SubtitleSize", Interface, Live, "100", "150", 6},
        {"SubtitleBox", Interface, Live, "0", "1", 2},
        {"CentreDot", Interface, Live, "100", "125", 7},
        {"Enabled", Practice, Live, "0", "1", 2},
        {"Speedometer", Practice, Live, "0", "1", 2},
        {"Keys", Practice, Live, "0", "1", 2},
        {"Timing", Practice, Live, "0", "1", 2},
        {"Panel", Speedrun, Live, "0", "1", 2},
        {"LiveSplit", Speedrun, Live, "0", "1", 2},
        {"Countdown", Speedrun, Live, "3", "1", 3},
        {"UnlockTrials", Speedrun, Restart, "0", "1", 2},
    };
    for (auto row : rows) {
        const int index = Index(row.key);
        assert(index >= 0);
        const auto& s = settings[index];
        assert(s.tab == row.tab && s.mode == row.mode && s.scope == Unbound);
        assert(!strcmp(s.fallback, row.initial) && s.count == row.options);
        Edit edit{};
        edit.Begin(s, row.changed, 0);
        assert(edit.saved < s.count && !edit.Dirty());
        edit.Reset(s);
        assert(edit.Dirty() && !strcmp(edit.Current(s).value, row.initial));
        edit.Cancel();
        assert(!edit.Dirty() && !strcmp(edit.Current(s).value, row.changed));
    }
    static_assert(Index("Supersampling") == Index("SceneScale") + 1);
    static_assert(Index("Touchpad") == Index("ControllerFeel") + 1);
    static_assert(Index("TouchLook") == Index("Touchpad") + 1 && Index("GyroLook") == Index("TouchLook") + 1);
    static_assert(Index("ButtonL4") == Index("GyroLook") + 1 && Index("ButtonR4") == Index("ButtonL4") + 1);
    static_assert(Index("ButtonL5") == Index("ButtonR4") + 1 && Index("ButtonR5") == Index("ButtonL5") + 1);
    static_assert(Index("ControllerSpeaker") == Index("ButtonR5") + 1 && Index("ButtonShare") == -1);
    static_assert(Index("ControllerVolume") == Index("ControllerSpeaker") + 1);
    static_assert(Index("StickDeadZone") == Index("ControllerVolume") + 1);
    {
        const auto& swipe = settings[Index("TouchLook")];
        const auto& gyro = settings[Index("GyroLook")];
        assert(!wcscmp(swipe.title,L"Touchpad look") && !wcscmp(gyro.title,L"Gyro look"));
        const char* touchValues[] = {"0","50","75","100","125","150","200"};
        const char* gyroValues[] = {"0","1","1.5","2","3","4","5"};
        for (int i = 0; i < 7; ++i) {
            assert(!strcmp(swipe.choices[i].value,touchValues[i]));
            assert(!strcmp(gyro.choices[i].value,gyroValues[i]));
        }
        for (auto s : {&swipe,&gyro}) {
            const char* custom = s == &swipe ? "137.5" : "2.25";
            Edit edit{};
            edit.Begin(*s,custom,0);
            edit.Step(1);
            edit.Cancel();
            assert(!edit.Dirty() && !strcmp(edit.Current(*s).value,custom));
        }
        for (int i = Index("ButtonL4"); i <= Index("ButtonR5"); ++i) {
            auto prior = listeners[i];
            listeners[i] = [](const char*) {};
            hasExtras = [] { return false; };
            assert(settings[i].choices == padButtons && !Present(i));
            hasExtras = [] { return true; };
            assert(Present(i));
            hasExtras = nullptr;
            listeners[i] = prior;
        }
    }
    {
        const int spk = Index("ControllerSpeaker"), vol = Index("ControllerVolume");
        auto prior = listeners[spk], priorVolume = listeners[vol];
        listeners[spk] = listeners[vol] = [](const char*) {};
        hasSpeaker = nullptr;
        assert(!Present(spk) && !Present(vol));
        hasSpeaker = [] { return false; };
        assert(!Present(spk) && !Present(vol));
        hasSpeaker = [] { return true; };
        assert(Present(spk) && Present(vol));
        hasSpeaker = nullptr;
        listeners[spk] = prior;
        listeners[vol] = priorVolume;
        // Captions and file values of the two rows. Old files keep their meaning: 0 Off, 1 Both.
        const auto& mode = settings[spk];
        assert(mode.count == 3 && !wcscmp(mode.title, L"Radio on controller"));
        assert(!strcmp(mode.choices[0].value, "0") && !wcscmp(mode.choices[0].caption, L"Off"));
        assert(!strcmp(mode.choices[1].value, "1") && !wcscmp(mode.choices[1].caption, L"Both"));
        assert(!strcmp(mode.choices[2].value, "2") && !wcscmp(mode.choices[2].caption, L"Controller only"));
        const auto& volume = settings[vol];
        const char* volumes[] = {"25", "50", "75", "100", "125", "150", "200"};
        assert(volume.count == 7 && !wcscmp(volume.title, L"Radio volume") && !strcmp(volume.fallback, "100"));
        for (int i = 0; i < 7; ++i) assert(!strcmp(volume.choices[i].value, volumes[i]));
        // The volume row stops while the mode shows Off, also when Off comes from the file, and moves again after.
        Changes c{};
        c.used[spk] = c.used[vol] = true;
        c.edits[spk].Begin(mode, "0", 0);
        c.edits[vol].Begin(volume, "100", 0);
        assert(c.Idle(vol) && c.Frozen(vol) && !c.Frozen(spk) && !c.Idle(spk));
        c.edits[spk].Step(1);
        assert(!strcmp(c.edits[spk].Current(mode).value, "1") && !c.Frozen(vol));
        c.edits[spk].Step(1);
        assert(!strcmp(c.edits[spk].Current(mode).value, "2") && !c.Frozen(vol));
        c.edits[spk].Begin(mode, "5", 0); // an old "on" written by hand stays a custom value, not Off
        assert(!c.Frozen(vol));
        c.edits[vol].Begin(volume, "60", 0); // a value outside the list is kept as Custom
        assert(!strcmp(c.edits[vol].Current(volume).value, "60") && !c.edits[vol].Dirty());
    }
    auto scale = ub::Registered("SceneScale");
    assert(scale && scale->on && Present(Index("Supersampling")));
    scale->on = false;
    assert(!Present(Index("Supersampling")));
    scale->on = true;
    assert(!wcscmp(bloom.items[20].caption, L"200%") && !strcmp(bloom.items[1].value, "10"));
    assert(!wcscmp(prompts[3].caption, L"PlayStation") && SonyAvailable());
    auto hud = ub::Registered("SharpHUD");
    hud->on = false;
    const auto& buttons = settings[Index("ButtonPrompts")];
    Edit e{};
    e.Begin(buttons, "playstation", 0, false, false, SonyAvailable());
    assert(!e.Dirty() && e.Size() == 3 && !strcmp(e.initial, "playstation"));
    assert(!wcscmp(e.Current(buttons).caption, L"Xbox"));
    hud->on = true;
    assert(!strcmp(mouseSpeeds.items[79].value, "4.00") && !wcscmp(mouseSpeeds.items[19].caption, L"1.00"));
    const auto& mouse = settings[Index("MouseSpeed")];
    wchar_t help[160];
    assert(MouseHelp(mouse, help) == mouse.help);
    mouseTurnCm = []{ return 0.; };
    assert(MouseHelp(mouse, help) == mouse.help);
    mouseTurnCm = []{ return 15.739; };
    assert(wcsstr(MouseHelp(mouse, help), L"15.74 cm per full turn."));
    mouseTurnCm = []{ return 1.e110; };
    assert(MouseHelp(mouse, help) == mouse.help);
    mouseTurnCm = nullptr;
}

void ReviewCases() {
    constexpr int edge = Index("EdgeSmoothing");
    const auto& method = settings[edge];
    assert(method.mode==Restart && method.count==6 && method.choices==smoothingMethods);
    Edit choice{};
    for (bool available : {false,true}) {
        choice.Begin(method,"3",0,false,false,true,available);
        assert(choice.options==(available?3:2) && !choice.Dirty());
        assert(!strcmp(choice.Current(method).value,available?"3":"1"));
        assert(!strcmp(choice.initial,"3"));
        choice.Begin(method,"0",0,false,false,true,available);
        assert(choice.Find(method,"1")==1 && choice.Find(method,"3")==2);
    }
    for (const char* reserved : {"4", "5", "6"}) {
        choice.Begin(method,reserved,0,false,false,true,true);
        assert(!strcmp(choice.initial,reserved) && !choice.Dirty());
        assert(!strcmp(choice.Current(method).value,"1"));
    }
    for (unsigned bits = 0; bits < 8; ++bits) {
        choice.Begin(method,"6",0,false,false,true,true);
        choice.Offer(method,bits<<4);
        int n = 3;
        for (int k=3; k<6; ++k) {
            bool offered = bits & (1u << (k-3));
            assert(choice.Find(method,smoothingMethods[k].value)==(offered ? n++ : choice.options));
        }
        assert(choice.options==n && choice.Size()==n && !choice.Dirty());
        assert(!strcmp(choice.Current(method).value,(bits & 4) ? "6" : "1"));
        choice.Begin(method,"6",0,false,false,true,false,bits<<4);
        assert(choice.options==2 && !strcmp(choice.Current(method).value,"1"));
    }
    choice.Begin(method,"4",0,false,false,true,true);
    choice.Step(1);
    choice.Offer(method,1u<<4);
    assert(choice.Dirty() && !strcmp(choice.Current(method).value,"3"));
    choice.Cancel();
    assert(!strcmp(choice.Current(method).value,"4"));
    assert(!strcmp(Value("EdgeSmoothing",Frames),"0"));
    assert(!strcmp(Value("AntiAliasing",Frames),"0"));
    assert(!strcmp(Value("EdgeSmoothing",Ultra),"1"));
    assert(!strcmp(Value("AntiAliasing",Ultra),"4"));
    assert(!strcmp(Value("EdgeSmoothing",Ultra,true),"3") && Samples(Ultra,2,3,true)==0);
    assert(!strcmp(Value("EdgeSmoothing",Frames,true),"0") && Samples(Frames,2,3,true)==0);
    Changes linked{};
    constexpr int size = Index("SceneScale");
    linked.used[edge] = linked.used[size] = true;
    assert(!linked.Target(size,Ultra) && !strcmp(linked.Target(edge,Ultra),"1"));
    linked.nativeUltra = true;
    assert(!strcmp(linked.Target(size,Ultra),"100") && !strcmp(linked.Target(edge,Ultra),"3"));
    assert(!linked.Target(size,Frames));
    Changes page;
    for (int i = 0; i < count; ++i) {
        auto& s = settings[i];
        page.used[i] = true;
        page.edits[i].Begin(s,s.fallback,0,i==edge);
    }
    int calls = 0;
    auto allow = [&](Preset p) { assert(p==Ultra); ++calls; return true; };
    assert(page.NextQuality(highest,1,allow)==highest+Ultra && calls==1);
    page.Stage(Frames,[](int){assert(false);});
    assert(page.preset==Custom);
    page.edits[edge].Begin(settings[edge],"0",0,true);
    assert(page.NextQuality(0,-1,[](Preset p){assert(p==Frames);return true;})==highest+Frames);
    page.edits[edge].Begin(settings[edge],"other",0,true);
    auto blocked = [](Preset){assert(false);return true;};
    assert(page.NextQuality(0,-1,blocked)==highest && page.NextQuality(highest,1,blocked)==0);
    assert(page.NextPreset(-1,blocked) == Custom && page.NextPreset(1,blocked) == Custom);
    // The stock control declines PhysX. Neither the texture nor AA change may leak.
    page.edits[edge].Begin(settings[edge],"0",0);
    StockValues before{1,highest,3,0}, controls=before;
    auto refuse = [&](Preset p) {
        return TryStockPreset(Samples(p,2,controls.aa),[&]{return controls;},
            [&](StockValues v){ controls=v; controls.physx=0; });
    };
    assert(page.NextQuality(highest,1,refuse)==0 && controls==before);
    assert(TryStockPreset(2,[&]{return controls;},[&](StockValues v){controls=v;}));
    assert((controls==StockValues{highest,highest,2,1}));
    // A detached Video page or disabled GraphicsEffects must never
    // overwrite the preset name even if some linked rows are installed.
    char directory[MAX_PATH], path[MAX_PATH];
    assert(GetTempPathA(MAX_PATH,directory) && GetTempFileNameA(directory,"ubm",0,path));
    assert(WritePrivateProfileStringA("Menu","Preset","frames",path));
    auto beforeMenu = menu_test::MenuSection(path);
    auto accepted = [](Preset p) {return p == Ultra;};
    // Ultra already matches the shipped values of all restart switches.
    // Start with one of them turned off to exercise the restart notice.
    constexpr int precision = Index("HighPrecision");
    page.edits[precision].Begin(settings[precision],"0",0);
    page.Stage(Ultra,[](int){});
    assert(page.Matches(Ultra) && page.RestartPending());
    page.Finish(false,false,path,true,accepted);
    for (auto& e : page.edits) assert(!e.Dirty());
    assert(!strcmp(page.edits[precision].Current(settings[precision]).value,"0"));
    assert(menu_test::MenuSection(path) == beforeMenu);
    page.Stage(Ultra,[](int){});
    page.Finish(true,true,path,false,accepted);
    assert(menu_test::MenuSection(path) == beforeMenu);
    page.Finish(true,true,path,true,accepted);
    assert(menu_test::MenuSection(path).find("Preset=ultra") != std::string::npos);
    page.Finish(true,true,path,true,[](Preset){return false;});
    assert(page.preset == Custom && menu_test::MenuSection(path).find("ultra") == std::string::npos);
    assert(DeleteFileA(path));
}

static void CustomMaps() {
    for (auto path : {L"Edge_p.me1",L"TT_EscapeA01_p.me1",L"Subway_FanP-Lobby.me1",L"TdMainMenu.me1",
                      L"Entry.me1",L"../A.upk",L"X.me1.bak",L".me1",L"-flag.me1",L"two words.me1",
                      L"X?game=foo.me1",L"X|quit.me1",L"X\nquit.me1",L"X:7777.me1",L"<markup>.me1",
                      L"127.0.0.1.me1",L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ123456789012.me1"})
        assert(CustomMap(path).empty());
    assert(CustomMap(L"..\\TdGame\\CookedPC\\Maps\\New\\Rooftops-2_p.ME1") == L"Rooftops-2_p");
    assert(CustomMap(L"Mods/TT_Custom_p.me1") == L"TT_Custom_p");
    assert(CustomMap(L"Edgeway.me1") == L"Edgeway");
    MapList list{{L"Zoo",L"alpha",L"ZOO"}};
    list.Sort();
    assert(!list.selected && list.names.size() == 2);
    list.Step(-1);
    assert(!_wcsicmp(list.Current(),L"Zoo"));
    list.Step(1);
    assert(!list.selected);
    list.Step(1);
    assert(!wcscmp(list.Current(),L"alpha"));
    Tabs tabs;
    tabs.Build(true,[](int){return true;},true);
    assert(tabs.list[Interface].num == 15 && tabs.list[Interface].items[14] == mapRow);
    tabs.Build(true,[](int){return true;},false);
    assert(tabs.list[Interface].num == 14);
}

int main() {
    CustomMaps();
    Subsets();
    Layouts();
    Sections();
    Presets();
    ReviewCases();
    FeatureRows();
    assert(settings[Index("SmoothArms")].mode == Live);
    assert(settings[Index("CharacterDetail")].count == 3);
    assert(settings[Index("CharacterLight")].mode == Live);
    const char* rates[] = {"0", "60", "120", "144", "240", "360", "500", "700", "1000"};
    static_assert(std::size(rates) == std::size(targets));
    for (size_t i = 0; i < std::size(rates); ++i) assert(!strcmp(rates[i], targets[i].value));
    assert(!strcmp(settings[Index("KeepFps")].fallback, "0"));
    assert(!strcmp(settings[Index("SmallestScene")].fallback, "67"));
    int engineRows=0;
    for (const Setting& s:settings) if (!strcmp(s.key,"EngineRate")) {
        ++engineRows;
        assert(s.tab==Speedrun && !strcmp(s.section,"Rate") && s.mode==Live);
        assert(!strcmp(s.fallback,"0") && s.count==2);
        Edit setting{};
        setting.Begin(s,"0",0);
        setting.Step(1);
        assert(setting.Dirty() && !strcmp(setting.Current(s).value,"62"));
        setting.Cancel();
        assert(!setting.Dirty() && !strcmp(setting.Current(s).value,"0"));
        setting.Begin(s,"62",0);
        setting.Reset(s);
        assert(setting.Dirty() && !strcmp(setting.Current(s).value,"0"));
        setting.Cancel();
        assert(!setting.Dirty() && !strcmp(setting.Current(s).value,"62"));
    }
    assert(engineRows==1);
    const Setting& limit = settings[Index("Limit")];
    Edit e{};
    for (int hz : {0, 1, 60, 144, 360, 480, 500}) {
        e.Begin(limit, "0", hz);
        assert(e.Size() == limit.count && !e.Dirty());
    }
    e.Begin(limit, "175", 175);
    assert(e.Size() == limit.count + 1 && !wcscmp(e.Current(limit).caption, L"175"));
    e.Step(1);
    assert(e.Dirty() && !strcmp(e.Current(limit).value, "0"));
    e.Step(-1);
    assert(!e.Dirty());
    {
        const int i = Index("Limit");
        auto prior = listeners[i];
        static bool restored;
        listeners[i] = [](const char* v) { restored = !strcmp(v, "120.5"); };
        Changes edits{};
        edits.used[i] = true;
        edits.edits[i].Begin(limit, "120,5", 0);
        edits.edits[i].Step(1);
        edits.Finish(false, false, nullptr, false, [](Preset) { return false; });
        assert(restored && !strcmp(edits.edits[i].initial, "120,5"));
        listeners[i] = prior;
    }
    e.Begin(limit, "73.25", 175);
    assert(e.Size() == limit.count + 2 && !strcmp(e.Current(limit).value, "73.25"));
    e.Reset(limit);
    assert(e.Dirty() && !strcmp(e.Current(limit).value, "0"));
    e.Cancel();
    assert(!e.Dirty() && !strcmp(e.Current(limit).value, "73.25"));
    const char* caps[] = {"0", "60", "120", "144", "165", "240", "360", "480", "500"};
    e.Begin(limit, "0", 60);
    for (auto cap : caps) {
        assert(!strcmp(e.Current(limit).value, cap));
        e.Step(1);
    }
    assert(!e.Dirty() && e.Size() == (int)std::size(caps));
    assert(Cycle(0, count, -1) == count - 1 && Cycle(count - 1, count, 1) == 0);
    for (auto& s : settings) {
        assert((s.scope == Video) == (Value(s.key,Frames) != nullptr));
        e.Begin(s,s.fallback,0,false,true,true,true);
        assert(s.count > 1 && e.Find(s, s.fallback) < s.count);
        for (auto& other : settings)
            assert(&s == &other || strcmp(s.section, other.section) || strcmp(s.key, other.key));
        for (int i = 0; i < s.count; ++i) {
            e.Begin(s, s.choices[i].value, 175, false, true,true,true,0x70);
            assert(e.selected == i && !e.Dirty() && *e.Current(s).caption);
            e.Step(-1);
            assert(e.Dirty());
            e.Step(1);
            assert(!e.Dirty());
            e.Reset(s);
            assert(!strcmp(e.Current(s).value, s.fallback));
            e.Cancel();
            assert(!e.Dirty() && e.selected == i);
            e.Begin(s, s.choices[i].value, 175, true, true,true,true,0x70);
            e.Step(1);
            e.Reset(s);
            assert(!e.Dirty() && e.selected == i);
        }
        e.Begin(s, "unknown", 0, false, true,true,true,0x70);
        assert(!e.Dirty() && e.Size() == s.count + 1);
        e.Step(1);
        assert(e.Dirty() && e.selected == 0);
        if (s.mode == Prompts) {
            e.Begin(s, "stock", 0);
            assert(!wcscmp(e.Current(s).caption, L"Game default"));
            for (auto v : {"follow", "keyboard", "controller", "playstation", "stock"}) {
                e.Step(1);
                assert(!strcmp(e.Current(s).value, v));
            }
            assert(!e.Dirty());
        }
        if (!strcmp(s.key, "Backend")) {
            e.Begin(s, "DXVK", 0);
            assert(!wcscmp(e.Current(s).caption, L"Vulkan"));
            e.Step(1);
            assert(!strcmp(e.Current(s).value, "native"));
        }
    }
    puts("menu helpers passed");
}
