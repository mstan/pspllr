// SPDX-License-Identifier: MIT
// Host-owned native paths/input, composed into shared System settings.
static void draw_pspllr_system(LauncherModel* m,const LauncherTheme& th){
    auto* h=pspllr_launcher_host;if(!h)return;
    ImGui::TextUnformatted("PSP storage and controls");
    ImGui::TextWrapped("Native Memory Stick saves remain in this folder. Existing saves are never imported, cleared or replaced by this launcher.");
    ImGui::InputText("Memory Stick",h->memstick,sizeof(h->memstick));
    if(ImGui::Button("Choose Memory Stick folder")){
        PickRequest req;req.mode=PickMode::Folder;req.title="Choose native Memory Stick folder";req.start_path=h->memstick;
        req.on_pick=[h](const char* p){if(p)std::snprintf(h->memstick,sizeof(h->memstick),"%s",p);};ui_pick(m,std::move(req));
    }
    ImGui::TextWrapped("NAND is copied into this launcher's private profile on first play. An initialized profile is retained on later launches.");
    ImGui::BeginDisabled(h->nand_locked);
    if(ImGui::InputText("Initial NAND source",h->nand,sizeof(h->nand),ImGuiInputTextFlags_EnterReturnsTrue)&&h->xmb){
        auto image=std::filesystem::u8path(h->nand)/"flash0/vsh/module/vshmain.prx";launcher_model_set_rom(m,image.u8string().c_str());
    }
    if(ImGui::Button("Choose NAND folder")){
        PickRequest req;req.mode=PickMode::Folder;req.title="Choose your private PSP NAND folder";req.start_path=h->nand;
        req.on_pick=[h,m](const char* p){if(p){std::snprintf(h->nand,sizeof(h->nand),"%s",p);if(h->xmb){auto image=std::filesystem::u8path(p)/"flash0/vsh/module/vshmain.prx";launcher_model_set_rom(m,image.u8string().c_str());}}};ui_pick(m,std::move(req));
    }
    ImGui::EndDisabled();
    const char* sources[]={"Automatic (keyboard + XInput)","Keyboard","XInput gamepad","None"};
    ImGui::Combo("Gameplay input",&h->input_source,sources,4);
    if(h->input_source==2){const char* pads[]={"Controller 1","Controller 2","Controller 3","Controller 4"};ImGui::Combo("XInput slot",&h->gamepad_index,pads,4);}
    ImGui::TextWrapped("Keyboard: arrows, Cross X, Circle A, Square Z, Triangle S, L/R Q/W, Start Enter, Select right Shift. XInput: A/B/X/Y and shoulders. Focus controls gameplay input.");
    // Authored vector PSP button glyphs; no third-party controller artwork.
    auto* dl=ImGui::GetWindowDrawList();ImVec2 p=ImGui::GetCursorScreenPos();float y=p.y+12;
    dl->AddTriangle(ImVec2(p.x+10,y-9),ImVec2(p.x+1,y+8),ImVec2(p.x+19,y+8),IM_COL32(110,230,210,255),2);
    dl->AddCircle(ImVec2(p.x+48,y),9,IM_COL32(255,150,170,255),20,2);
    dl->AddLine(ImVec2(p.x+77,y-8),ImVec2(p.x+93,y+8),IM_COL32(140,190,255,255),2);
    dl->AddLine(ImVec2(p.x+93,y-8),ImVec2(p.x+77,y+8),IM_COL32(140,190,255,255),2);
    dl->AddRect(ImVec2(p.x+113,y-8),ImVec2(p.x+129,y+8),IM_COL32(220,160,235,255),0,0,2);ImGui::Dummy(ImVec2(140,28));
    ImGui::TextWrapped("Presentation and quality belong to Mods. Disabled retains the native PSP picture. No firmware/backend switch or unused remap editor is exposed.");
}
