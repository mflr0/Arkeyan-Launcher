// Player profiles in the window (launcher/profiles.h, docs/profiles.md): the active profile's environment and settings, the
// settings file split between the computer and the player, and a game's settings handed back after it ran.
#include "launcher/ui/launcher_app.h"
#include "launcher/ui/components/avatar.h"
#include "launcher/profiles.h"
#include "shared/collection/datadir.h"
#include "shared/collection/catalogue.h"
#include "shared/env.h"
#include <fmt/format.h>
#include <SDL3/SDL.h>
#include <atomic>
#include <stb_image.h>
#include "shared/collection/icons.h"
#include <ctime>

namespace launcher_ui
{
    namespace
    {
        // The variables a profile sets (profiles::Environment): kept as the launcher found them, put back for the first profile.
        constexpr const char* ProfileVariables[] = { "ARKEYAN_PROFILE_DIR", "ARKEYAN_COLLECTION", "ARKEYAN_PLAYER_NAME",
            "ARKEYAN_PLAYER_XUID", "ARKEYAN_PLAYER_PICTURE", "ARKEYAN_PLAYER2_NAME", "ARKEYAN_PLAYER2_XUID",
            "ARKEYAN_PLAYER2_PICTURE" };
    }

    void App::LoadProfiles()
    {
        for (const char* name : ProfileVariables)
        {
            const char* value = arkeyanenv::Get(name);
            m_profileEnv.emplace_back(name, value != nullptr ? std::optional<std::string>(value) : std::nullopt);
        }
        m_profiles =
            profiles::Load({}); // the first profile unnamed until its player names it: "Player 1" in the shown language
        UseProfileEnvironment();
        if (!m_profiles.Active().First())
            m_config = ProfileConfig();
    }

    void App::UseProfileEnvironment()
    {
        for (const auto& [name, value] : m_profileEnv)
            if (value)
                SetGameVariable(name.c_str(), value->c_str());
            else
                UnsetGameVariable(name.c_str());
        profiles::Profile active = m_profiles.Active();
        active.name = ProfileName(active);
        for (const auto& [name, value] : profiles::Environment(active))
            if (value.empty())
                UnsetGameVariable(name.c_str());
            else
                SetGameVariable(name.c_str(), value.c_str());
    }

    LauncherConfig App::ProfileConfig() const
    {
        // The computer's part from launcher.ini, the player's from the profile's file; the first profile's is launcher.ini.
        const LauncherConfig file = LoadLauncherConfig(m_configPath);
        const profiles::Profile& active = m_profiles.Active();
        if (active.First())
            return file;
        LauncherConfig computer, unused;
        profiles::Split(file, computer, unused);
        return profiles::Merge(computer, LoadLauncherConfig(datadir::Text(profiles::SettingsOf(active))));
    }

    bool App::SaveConfig()
    {
        const profiles::Profile& active = m_profiles.Active();
        if (active.First())
            return SaveLauncherConfig(m_configPath, m_config);
        // The computer's keys go to launcher.ini beside the first profile's own keys there; the player's to its file.
        LauncherConfig computer, personal, fileComputer, filePersonal;
        profiles::Split(m_config, computer, personal);
        profiles::Split(LoadLauncherConfig(m_configPath), fileComputer, filePersonal);
        std::error_code error;
        std::filesystem::create_directories(profiles::FolderOf(active), error);
        return SaveLauncherConfig(m_configPath, profiles::Merge(computer, filePersonal)) &&
               SaveLauncherConfig(datadir::Text(profiles::SettingsOf(active)), personal);
    }

    std::string App::GameSettingsPath() const
    {
        // A profile other than the first gives its game a settings file of its own (the computer's keys and its own), handed
        // back when the game ends (TakeBackGameSettings); the first profile's game reads launcher.ini as before profiles.
        const profiles::Profile& active = m_profiles.Active();
        return active.First() ? m_configPath : datadir::Text(profiles::FolderOf(active) / "game.ini");
    }

    void App::TakeBackGameSettings()
    {
        if (m_profiles.Active().First())
            return;
        const std::filesystem::path file = datadir::FromText(GameSettingsPath());
        std::error_code error;
        if (!std::filesystem::exists(file, error))
            return;
        // What the game changed (its F3 menu writes the video settings) comes back into the launcher's settings; what the
        // launcher changed meanwhile (an install finished, another game's settings) stays.
        MergeGameChanges(m_config, m_gameSettingsGiven, LoadLauncherConfig(datadir::Text(file)));
        if (!SaveConfig())
            Toast(Tr("Couldn't save the settings"), ui::ToastKind::Error);
    }

    void App::SwitchProfile(const std::string& id)
    {
        if (m_profiles.Find(id) == nullptr || id == m_profiles.active || !m_session.Running().empty())
            return;
        if (ConfirmRoomLeave([this, id] { SwitchProfile(id); }))
            return;
        if (!SaveConfig())
            Toast(Tr("Couldn't save the settings"), ui::ToastKind::Error);
        if (!m_online.game.empty() && !m_online.launched)
        {
            CloseOnline();
            if (m_page == Page::Online)
                GoTo(Page::Play);
        }
        m_profiles.active = id;
        profiles::Save(m_profiles);
        UseProfileEnvironment();
        m_config = ProfileConfig();
        for (const GameInfo& each : g_games)
            SeedGameVideo(m_config, each.id);
        MigrateInput(m_config);
        // Its Toy Box, saves, achievements and play time: read again where they are needed.
        for (const auto& slot : m_slots)
        {
            if (slot->collection)
                slot->collection->ProfileChanged();
            slot->saveBackupsLoaded = false;
            slot->dataSizesLoaded = false;
        }
        RefreshProgress(true);
        // Back where this profile left off: its last game.
        const profiles::Profile& active = m_profiles.Active();
        if (const GameInfo* last = !active.lastGame.empty() ? FindEnabledGame(active.lastGame, m_config) : nullptr)
            SelectGame(*last);
        Toast(Tf("Welcome, {}", ProfileName(active)), ui::ToastKind::Success);
    }

    void App::RememberProfileGame(const std::string& game)
    {
        profiles::Profile* active = m_profiles.Find(m_profiles.active);
        if (active == nullptr)
            return;
        active->lastGame = game;
        active->lastPlayed = int64_t(std::time(nullptr));
        profiles::Save(m_profiles);
    }

    std::string App::ProfileName(const profiles::Profile& profile) const
    {
        return profile.name.empty() ? std::string(Tr("Player 1")) : profile.name;
    }

    unsigned App::ProfileColor(const profiles::Profile& profile) const
    {
        return collection::ElementRgb(collection::Element(profile.color));
    }

    void App::DrawAvatar(ImDrawList* draw, ImVec2 center, float radius, const profiles::Profile& profile)
    {
        // The picture in a circle when the profile has one, else its initials on its colour.
        if (profile.hasPicture)
        {
            const std::string path = datadir::Text(profiles::PictureOf(profile));
            auto found = m_avatars.find(path);
            if (found == m_avatars.end())
                found = m_avatars.emplace(path, LoadArt(m_renderer, path, false)).first;
            if (found->second)
            {
                ui::Avatar(draw, center, radius,
                    { .picture = ImTextureRef(ImTextureID(found->second.texture)),
                        .hasPicture = true,
                        .uv0 = found->second.uv0,
                        .uv1 = found->second.uv1 });
                return;
            }
        }
        const std::string initials = profiles::Initials(ProfileName(profile));
        ui::Avatar(draw, center, radius, { .color = ProfileColor(profile), .initials = initials.c_str() });
    }

    void App::DrawProfileButton()
    {
        // Under the title, as the account in the Minecraft launcher: who plays, and a menu to change.
        const profiles::Profile& active = m_profiles.Active();
        const float avatar = 34;
        ui::ListRowOptions row;
        row.subtitle = Tr("Change profile");
        // An open room takes the subtitle (no row of its own: the games keep their room) and the row opens its page.
        const bool room = RoomOpen();
        std::string roomLine;
        ui::Status roomState = ui::Status::Warning;
        if (room)
        {
            const auto& status = m_online.preview ? *m_online.preview : m_online.lobby.Get();
            roomLine = RoomStatusText(status);
            // Something to fix in the room, the friend waiting for you, else a wait for the friend: the loader turns.
            roomState = status.localReady && status.remoteReady ? ui::Status::Success
                        : !m_online.error.empty() || status.lastRefusal.error != online::Error::None
                            ? ui::Status::Warning
                        : status.haveRemote && status.remoteReady ? ui::Status::Info
                                                                  : ui::Status::Neutral;
            row.subtitle = roomLine.c_str();
            row.status = &roomState;
            row.statusIcon = roomState == ui::Status::Neutral ? ui::Icon::Loader : ui::Icon::None;
            row.selected = m_page == Page::Online;
        }
        row.chevron = true;
        row.width = SidebarW - 2 * ui::space::S;
        row.imageWidth = avatar;
        row.leadWidth = avatar + ui::space::S;
        row.image = [&](ImDrawList* draw, ImVec2 at, ImVec2 size) {
            const ImVec2 center(at.x + size.x / 2, at.y + size.y / 2);
            ui::AvatarRing(draw, center, avatar / 2, ProfileColor(active));
            DrawAvatar(draw, center, avatar / 2, active);
        };
        const bool pressed = ui::ListRow((ProfileName(active) + "##profile").c_str(), row);
        if (room)
            ui::Tooltip(Tf("Room · {}", ShortGameName(m_online.game)).c_str());
        if (pressed && room && !m_testOpenProfileMenu)
            OpenRoomPage();
        else if (pressed || m_testOpenProfileMenu)
            ui::OpenMenu("##profiles");
        m_testOpenProfileMenu = false;
        if (ui::BeginMenu("##profiles"))
        {
            const bool running = !m_session.Running().empty();
            for (const profiles::Profile& profile : m_profiles.profiles)
                if (ui::MenuItem((ProfileName(profile) + "##" + profile.id).c_str(),
                        { ui::Icon::None, profile.id == m_profiles.active, false, running }))
                    SwitchProfile(profile.id);
            if (running)
                ui::MenuItem(Tr("Quit the game to change profile"), { ui::Icon::None, false, false, true });
            ui::MenuSeparator();
            if (ui::MenuItem(Tr("Add a profile"), { ui::Icon::Plus, false, false, running }))
                OpenProfileEditor({});
            if (ui::MenuItem(Tr("Edit my profile"), { ui::Icon::None }))
                OpenProfileEditor(m_profiles.active);
            if (ui::MenuItem(Tr("Manage profiles..."), { ui::Icon::Gear }))
                m_profilesOpen = true;
            ui::EndMenu();
        }
    }

    namespace
    {
        // A picture file the player chose (PNG or JPEG), as a square: its middle, the largest that fits, at 256 px.
        bool SquarePicture(const std::string& from, const std::filesystem::path& to)
        {
            collection::Image image = ReadPicture(from);
            if (image.Empty())
                return false;
            const int side = std::min(image.width, image.height);
            collection::Image square{ side, side, std::vector<uint32_t>(size_t(side) * size_t(side)) };
            const int x0 = (image.width - side) / 2, y0 = (image.height - side) / 2;
            for (int y = 0; y < side; y++)
                std::copy_n(image.rgba.begin() + size_t(y0 + y) * image.width + x0, side,
                    square.rgba.begin() + size_t(y) * side);
            std::error_code error;
            std::filesystem::create_directories(to.parent_path(), error);
            return collection::SavePng(collection::Resize(square, 256, 256), datadir::Text(to));
        }
    }

    collection::Image ReadPicture(const std::string& path)
    {
        collection::Image image = collection::LoadPng(path);
        if (!image.Empty())
            return image;
        int w = 0, h = 0, channels = 0;
        if (stbi_uc* pixels = stbi_load(path.c_str(), &w, &h, &channels, 4))
        {
            image.width = w, image.height = h;
            image.rgba.assign(reinterpret_cast<const uint32_t*>(pixels),
                reinterpret_cast<const uint32_t*>(pixels) + size_t(w) * size_t(h));
            stbi_image_free(pixels);
        }
        return image;
    }

    std::string ChoosePicture(SDL_Window* window)
    {
        static const SDL_DialogFileFilter filters[] = { { "Image (PNG, JPEG)", "png;jpg;jpeg" } };
        const std::vector<std::string> paths = ChooseFiles(window, SDL_FILEDIALOG_OPENFILE, nullptr, filters, false);
        return paths.empty() ? std::string() : paths.front();
    }

    void App::OpenProfileEditor(const std::string& id)
    {
        ProfileEditor editor;
        editor.open = true;
        editor.id = id;
        if (const profiles::Profile* profile = m_profiles.Find(id))
        {
            snprintf(editor.name, sizeof(editor.name), "%s", profile->name.c_str());
            editor.color = profile->color;
        }
        else
            editor.color = int(m_profiles.profiles.size() * 3 % 10); // a colour of its own, most of the time
        m_profileEditor = editor;
    }

    void App::DrawProfileEditor()
    {
        ProfileEditor& editor = m_profileEditor;
        if (!editor.open)
            return;
        const profiles::Profile* existing = m_profiles.Find(editor.id);
        bool open = true;
        if (!ui::BeginModal("##profileeditor", existing != nullptr ? Tr("Edit profile") : Tr("New profile"), &open,
                ui::ModalSize::Medium))
        {
            editor.open = open;
            return;
        }
        // The picture as it will be, at the left; the pseudo, the picture's choices and the colour at the right.
        profiles::Profile preview = existing != nullptr ? *existing : profiles::Profile{};
        preview.name = profiles::CleanName(editor.name);
        preview.color = editor.color;
        if (editor.removePicture)
            preview.hasPicture = false;
        const float big = 120;
        const ImVec2 at = ImGui::GetCursorScreenPos();
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const ImVec2 center(at.x + big / 2 + 4, at.y + big / 2 + 4);
        ui::AvatarRing(draw, center, big / 2, ProfileColor(preview));
        if (!editor.picture.empty())
        {
            auto found = m_avatars.find(editor.picture);
            if (found == m_avatars.end())
                found = m_avatars.emplace(editor.picture, LoadArt(m_renderer, editor.picture, false)).first;
            if (found->second)
                ui::Avatar(draw, center, big / 2,
                    { .picture = ImTextureRef(ImTextureID(found->second.texture)),
                        .hasPicture = true,
                        .uv0 = found->second.uv0,
                        .uv1 = found->second.uv1 });
        }
        else
            DrawAvatar(draw, center, big / 2, preview);
        ImGui::SetCursorScreenPos(ImVec2(at.x + big + ui::space::L, at.y));
        ImGui::BeginGroup();
        if (ui::BeginSettings("##profilefields"))
        {
            ui::SettingRow(Tr("Nickname"));
            ui::TextField("##profilename", editor.name, sizeof(editor.name), { .hint = Tr("Player 1") });
            ui::SettingRow(Tr("Picture"));
            const bool canClear = preview.hasPicture || !editor.picture.empty();
            const ui::ButtonOptions import{ .icon = ui::Icon::Folder }, clear{ .kind = ui::ButtonKind::Ghost };
            ui::AlignRight(ui::ButtonWidth(Tr("Import an image..."), import) +
                           (canClear ? ui::space::S + ui::ButtonWidth(Tr("Initials"), clear) : 0));
            if (ui::Button(Tr("Import an image..."), import))
                if (std::string chosen = ChoosePicture(m_window); !chosen.empty())
                {
                    const std::filesystem::path scratch = profiles::Folder() / ".picture.png";
                    if (SquarePicture(chosen, scratch))
                    {
                        m_avatars.erase(datadir::Text(scratch));
                        editor.picture = datadir::Text(scratch);
                        editor.removePicture = false;
                    }
                    else
                        Toast(Tr("Couldn't read this image"), ui::ToastKind::Error);
                }
            if (canClear)
            {
                ImGui::SameLine(0, ui::space::S);
                if (ui::Button(Tr("Initials"), clear))
                    editor.picture.clear(), editor.removePicture = true;
            }
            ui::SettingRow(Tr("Color"));
            const float top = ImGui::GetCursorPosY();
            ImGui::SetCursorPosY(top + (ui::height::Normal - ui::SwatchSize) / 2);
            ui::AlignRight(ui::SwatchesWidth(10));
            for (int color = 0; color < 10; color++)
            {
                if (color > 0)
                    ImGui::SameLine(0, ui::space::XS);
                ImGui::PushID(color);
                if (ui::Swatch("##colour", collection::ElementRgb(collection::Element(color)), editor.color == color))
                    editor.color = color;
                ImGui::PopID();
            }
            ImGui::SetCursorPosY(top); // as high as a control, for the label centred on it
            ImGui::Dummy(ImVec2(0, ui::height::Normal));
            ui::EndSettings();
        }
        ImGui::EndGroup();
        ImGui::SetCursorScreenPos(ImVec2(at.x, std::max(ImGui::GetCursorScreenPos().y, at.y + big + 8) + ui::space::M));
        const bool named = !preview.name.empty();
        const char* confirm = existing != nullptr ? Tr("Save") : Tr("Create the profile");
        if (m_testPadWalk)
            m_drawn["profile-confirm"] = confirm != nullptr ? "shown" : "hidden";
        const ui::ModalResult result = ui::ModalActions(&open, confirm, Tr("Cancel"), ui::ModalKind::Normal, named);
        ui::EndModal();
        if (result == ui::ModalResult::Confirm && named)
        {
            profiles::Profile* profile = existing != nullptr ? m_profiles.Find(editor.id)
                                                             : &profiles::Add(m_profiles, preview.name, editor.color);
            profile->name = preview.name;
            profile->color = editor.color;
            std::error_code error;
            const std::filesystem::path picture = profiles::PictureOf(*profile);
            if (!editor.picture.empty())
            {
                std::filesystem::create_directories(picture.parent_path(), error);
                std::filesystem::rename(datadir::FromText(editor.picture), picture, error);
                profile->hasPicture = !error;
            }
            else if (editor.removePicture)
            {
                std::filesystem::remove(picture, error);
                profile->hasPicture = false;
            }
            m_avatars.erase(datadir::Text(picture));
            if (!profiles::Save(m_profiles))
                Toast(Tr("Couldn't save the settings"), ui::ToastKind::Error);
            if (existing == nullptr)
                SwitchProfile(profile->id);
            else
                UseProfileEnvironment(); // its name or picture for the next game
        }
        editor.open = open && result == ui::ModalResult::None;
    }

    void App::DrawProfiles()
    {
        if (!ui::BeginModal("##profilesdialog", Tr("Profiles"), &m_profilesOpen, ui::ModalSize::Medium))
        {
            DrawProfileEditor(); // opened by itself, from the profile menu
            return;
        }
        // Every profile: its picture, its pseudo, its last game; Edit, and Remove (never the last one, never while a game runs).
        const bool running = !m_session.Running().empty();
        ui::Text(ui::TextStyle::Caption, Tr("Each has its own Toy Box, saves, keys and achievements."), ui::color::Dim);
        ImGui::Dummy(ImVec2(0, ui::space::XS));
        const float avatar = 40, left = ImGui::GetCursorScreenPos().x;
        if (ui::BeginSettings("##profilelist"))
        {
            ImGui::Indent(avatar + ui::space::M); // the labels' column starts after the avatars
            for (const profiles::Profile& profile : m_profiles.profiles)
            {
                const bool active = profile.id == m_profiles.active;
                const GameInfo* last = profile.lastGame.empty() ? nullptr : FindGame(profile.lastGame);
                ui::SettingRow((active ? Tf("{} (active)", ProfileName(profile)) : ProfileName(profile)).c_str(),
                    last != nullptr ? Tf("Last played: {}", GameName(last->id, GameNameForm::Short)).c_str()
                                    : Tr("Not played yet"));
                DrawAvatar(ImGui::GetWindowDrawList(),
                    ImVec2(left + avatar / 2, ImGui::GetCursorScreenPos().y + ui::height::Normal / 2.0f), avatar / 2,
                    profile);
                ImGui::PushID(profile.id.c_str());
                const ui::ButtonOptions remove{ .kind = ui::ButtonKind::Ghost,
                    // The first profile is the data from before profiles, where it always was: it stays.
                    .disabled = profile.First() || running };
                ui::AlignRight(ui::ButtonWidth(Tr("Edit")) + ui::space::S + ui::ButtonWidth(Tr("Remove"), remove));
                if (ui::Button(Tr("Edit")))
                    OpenProfileEditor(profile.id);
                ImGui::SameLine(0, ui::space::S);
                if (ui::Button(Tr("Remove"), remove))
                    m_profileToRemove = profile.id;
                ImGui::PopID();
            }
            ImGui::Unindent(avatar + ui::space::M);
            ui::EndSettings();
        }
        ImGui::Dummy(ImVec2(0, ui::space::XS));
        if (ui::Button(Tr("Add a profile"), { .icon = ui::Icon::Plus }))
            OpenProfileEditor({});
        // Every game's saves of the active profile in one file (a game's own are in its Saves section).
        ImGui::Dummy(ImVec2(0, ui::space::S));
        if (ui::BeginSettings("##profilesaves"))
        {
            const profiles::Profile& active = m_profiles.Active();
            ui::SettingRow(Tr("All saves"), Tf("Every game's saves of {}.", ProfileName(active)).c_str());
            const ui::ButtonOptions exportAll{ .disabled = running };
            const ui::ButtonOptions importAll{ .kind = ui::ButtonKind::Danger,
                .disabled = running,
                .hold = true,
                .tooltip = Tr("Hold to import; your current saves are kept first.") };
            ui::AlignRight(ui::ButtonWidth(Tr("Export..."), exportAll) + ui::space::S +
                           ui::ButtonWidth(Tr("Import..."), importAll));
            if (ui::Button(Tr("Export..."), exportAll))
                ExportSaves(savetransfer::All(), Tf("{} saves", ProfileName(active)));
            ImGui::SameLine(0, ui::space::S);
            if (ui::Button(Tr("Import..."), importAll))
                ImportSaves(savetransfer::All());
            ui::EndSettings();
        }
        if (const profiles::Profile* gone = m_profiles.Find(m_profileToRemove))
        {
            bool open = true;
            const std::string body = Tf("{}'s Toy Box, saves and keys go to the profiles' trash.", ProfileName(*gone));
            const ui::ModalResult result =
                ui::ConfirmDialog("##removeprofile", Tf("Remove {}?", ProfileName(*gone)).c_str(), body.c_str(),
                    Tr("Remove"), Tr("Cancel"), &open, ui::ModalKind::Danger);
            if (result == ui::ModalResult::Confirm)
            {
                const std::string id = m_profileToRemove;
                const bool wasActive = id == m_profiles.active;
                if (wasActive)
                    SwitchProfile(m_profiles.profiles.front().id == id ? m_profiles.profiles[1].id
                                                                       : m_profiles.profiles.front().id);
                // Still the active one (a game running, a room to leave first): it stays.
                if (m_profiles.active == id || !profiles::Remove(m_profiles, id, profiles::Folder() / ".trash") ||
                    !profiles::Save(m_profiles))
                    Toast(Tr("Couldn't remove the profile"), ui::ToastKind::Error);
            }
            if (!open || result != ui::ModalResult::None)
                m_profileToRemove.clear();
        }
        DrawProfileEditor(); // inside this dialog, so that B returns to it
        ui::ModalActions(&m_profilesOpen, nullptr, Tr("Close"));
        ui::EndModal();
        if (!m_profilesOpen)
            m_profileToRemove.clear();
    }

    // ARKEYAN_LAUNCHER_TEST_PROFILES (with ARKEYAN_LAUNCHER_SHOTS, scratch data): a second profile made, the sidebar, the profile menu,
    // the new profile editor, the switch to the second profile, and the profiles dialog.
    void App::TestProfilesScript(uint64_t now)
    {
        switch (m_testStep)
        {
        case 0:
            if (m_profiles.profiles.size() < 2)
            {
                profiles::Add(m_profiles, "Kaos", 7);
                profiles::Save(m_profiles);
            }
            m_page = Page::Home;
            m_testShot = "profiles-01-sidebar";
            break;
        case 1:
            m_testOpenProfileMenu = true;
            m_testShot = "profiles-02-menu";
            break;
        case 2:
            OpenProfileEditor({});
            snprintf(m_profileEditor.name, sizeof(m_profileEditor.name), "%s", "Tessa");
            m_testShot = "profiles-03-new";
            break;
        case 3:
            m_profileEditor.open = false;
            SwitchProfile(m_profiles.profiles.back().id);
            m_testShot = "profiles-04-switched";
            break;
        case 4:
            m_profilesOpen = true;
            m_testShot = "profiles-05-manage";
            break;
        default: m_running = false; return;
        }
        m_testAt = now + 500;
    }
}
