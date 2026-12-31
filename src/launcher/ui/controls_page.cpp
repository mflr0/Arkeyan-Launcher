// The keys, mouse and pad: a game's Keyboard and Controller tabs (its Settings) and, in the gear's Settings > Controls, the
// global layout every game inherits (game_keys.h): "All games" (the moves, Back, Pause: a Keyboard and a Controller
// column, stored in [input]), the mouse switch, the rumble and the Toy Box's keys. A game's own actions are set on its
// tabs only. On a game's tab every value reads the same (dimmed read as disabled); one it sets has a dot and a reset arrow
// (docs/settings.md, "The global layout and each game's keys").
#include "launcher/ui/launcher_app.h"
#include <fmt/format.h>
#include <imgui_internal.h>

namespace launcher_ui
{
    namespace
    {
        namespace strings
        {
            constexpr const char* ResetKeys = N_("Reset to defaults");
            constexpr const char* ResetKeysHint = N_("Hold to reset every key of this game.");
            constexpr const char* ResetPadHint = N_("Hold to reset every button of this game.");
            constexpr const char* UseCommon = N_("Back to the common setting");
            constexpr const char* UseDefault = N_("Use the default");
            constexpr const char* DotLegend = N_("A dot marks what was changed for this game.");
            constexpr const char* GlobalIntro = N_("Games use these unless their own settings change them.");
            constexpr const char* Buttons = N_("Buttons");
            constexpr const char* StatsInfo = N_("Stats / Info"); // Back: each game names it its own way
            constexpr const char* RemoveKey = N_("Remove the key");
        }

        enum class Hit
        {
            None,
            Pressed,
            Reset,
            Clear // the key taken away (NoKey)
        };

        constexpr const char* Dash = "\xE2\x80\x94";

        // Room left of a game's rows for their dots, so a label does not move when its value changes.
        constexpr float DotGutter = ui::space::M;

        // A table of keys and pad buttons (the global layout, the Toy Box): its last column is a settings row's.
        constexpr float KeyColumn = 170, PadColumn = ui::height::SettingControl;
        // A game's table of selects: room for a reset arrow, so that its selects are as wide as the global layout's.
        constexpr float OwnColumn = PadColumn + ui::height::Normal + ui::space::XS;

        // The reset arrow's words.
        // an action only this game has goes back to its default: it has no common setting.
        const char* ResetTip(bool own, bool shared)
        {
            return own ? Tr(shared ? strings::UseCommon : strings::UseDefault) : nullptr;
        }

        // The dot of a value set for this game, in the gutter before `x`.
        void OwnDot(float x, float middle)
        {
            const ImVec2 at = ImGui::GetWindowPos(), size = ImGui::GetWindowSize();
            ImDrawList* draw = ImGui::GetWindowDrawList();
            draw->PushClipRect(at, ImVec2(at.x + size.x, at.y + size.y)); // a table clips at its labels' edge
            draw->AddCircleFilled(
                ImVec2(x - DotGutter / 2, std::round(middle)), ui::space::XXS * 0.75f, ui::Col(ui::Ctx().accent));
            draw->PopClipRect();
        }

        // Right after SettingRow, before the row's control (`height`).
        void MarkOwnRow(bool own, float height = ui::height::Normal)
        {
            if (!own)
                return;
            ImGui::TableSetColumnIndex(0);
            const ImVec2 at = ImGui::GetCursorScreenPos();
            OwnDot(at.x, at.y + height / 2);
            ImGui::TableSetColumnIndex(1);
        }

        void DrawDotLegend()
        {
            const ImVec2 at = ImGui::GetCursorScreenPos();
            OwnDot(at.x, at.y + ui::CapMiddle(ui::TextStyle::Caption));
            ui::Text(ui::TextStyle::Caption, Tr(strings::DotLegend), ui::color::Dim);
        }

        // True when the pad's X is pressed on the focused key cap `id` (in the current ID scope): it takes the key away.
        bool PadRemovesKey(ImGuiID id)
        {
            return ImGui::GetFocusID() == id && ImGui::GetIO().NavVisible &&
                   ui::PadAction(ui::PadButton::West, Tr(strings::RemoveKey));
        }

        // A key cap on the control column's right edge, the reset arrow and the cross that takes the key away (`clearTip`,
        // null for none) before it.
        Hit KeyCapControl(const char* id, const char* shown, const ui::KeyButtonOptions& options, const char* resetTip,
            const char* clearTip = nullptr)
        {
            const float capW = ui::KeyButtonWidth(shown, options);
            const float buttons = (resetTip != nullptr ? ui::height::Normal + ui::space::XS : 0) +
                                  (clearTip != nullptr ? ui::height::Normal + ui::space::XS : 0);
            Hit hit = Hit::None;
            ImGui::PushID(id);
            ui::AlignRight(buttons + capW);
            if (resetTip != nullptr)
            {
                if (ui::IconButton("##reset", ui::Icon::Reset, resetTip))
                    hit = Hit::Reset;
                ImGui::SameLine(0, ui::space::XS);
            }
            if (clearTip != nullptr)
            {
                ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true); // the pad's: X on the cap
                if (ui::IconButton("##clear", ui::Icon::Cross, clearTip))
                    hit = Hit::Clear;
                ImGui::PopItemFlag();
                ImGui::SameLine(0, ui::space::XS);
            }
            const ImGuiID cap = ImGui::GetID("##key");
            if (ui::KeyButton("##key", shown, options))
                hit = Hit::Pressed;
            if (clearTip != nullptr && PadRemovesKey(cap))
                hit = Hit::Clear;
            ImGui::PopID();
            return hit;
        }

        // A switch on the control column's right edge, the reset arrow before it.
        Hit ToggleControl(const char* id, bool* value, const char* resetTip)
        {
            const float toggleW = std::round(ui::height::Small * 1.75f);
            Hit hit = Hit::None;
            ImGui::PushID(id);
            if (resetTip != nullptr)
            {
                ui::AlignRight(ui::height::Small + ui::space::XS + toggleW);
                if (ui::IconButton("##reset", ui::Icon::Reset, resetTip, { .size = ui::Size::Small }))
                    hit = Hit::Reset;
                ImGui::SameLine(0, ui::space::XS);
            }
            if (ui::Toggle("##toggle", value))
                hit = Hit::Pressed;
            ImGui::PopID();
            return hit;
        }

        // A settings row's select on the control column's right edge, the reset arrow before it. True when the select is open.
        bool SelectControl(const char* id, const char* preview, const char* resetTip, bool* reset)
        {
            const float resetW = resetTip != nullptr ? ui::height::Normal + ui::space::XS : 0;
            ui::SelectOptions options;
            options.width = std::min(float(ui::height::SettingControl), ImGui::GetContentRegionAvail().x - resetW);
            ui::AlignRight(resetW + options.width);
            if (resetTip != nullptr)
            {
                ImGui::PushID(id);
                *reset = ui::IconButton("##reset", ui::Icon::Reset, resetTip);
                ImGui::PopID();
                ImGui::SameLine(0, ui::space::XS);
            }
            return ui::BeginSelect(id, preview, options);
        }

        // A quiet dash as tall as a control: the column has nothing for that row. On the key caps' right edge, or where a
        // select's text starts.
        void NoControl(bool right)
        {
            ui::PushText(ui::TextStyle::Body);
            const float w = ImGui::CalcTextSize(Dash).x;
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const float x = right ? at.x + ImGui::GetContentRegionAvail().x - w - ui::space::S : at.x + ui::space::M;
            ui::DrawText(ImGui::GetWindowDrawList(),
                ImVec2(std::round(x), std::round(at.y + ui::height::Normal / 2 - ui::CapMiddle(ui::TextStyle::Body))),
                ui::Col(ui::color::Dim), Dash);
            ui::PopText();
            ImGui::Dummy(ImVec2(0, ui::height::Normal));
        }

        // What a key is for, in words: the right stick's directions are named by the stick (their rows say "Same").
        std::string Purpose(const GameKey& key, PadFamily family)
        {
            return std::string_view(key.action).starts_with("right_") ? PadButtonName(key, family)
                                                                      : std::string(Tr(key.label));
        }

        // An "All games" row's words: the game's, but Back's, which every game names differently.
        std::string GlobalPurpose(const GameKey& key)
        {
            return std::string_view(key.action) == "back" ? std::string(Tr(strings::StatsInfo))
                                                          : std::string(Tr(key.label));
        }

        const GameKey* FindKey(std::span<const GameKey> keys, std::string_view action)
        {
            for (const GameKey& key : keys)
                if (action == key.action)
                    return &key;
            return nullptr;
        }

        int PadIndex(std::string_view name)
        {
            const std::span<const char* const> buttons = PadButtons();
            for (size_t i = 0; i < buttons.size(); i++)
                if (name == buttons[i])
                    return int(i);
            return -1;
        }

        // "All games" rows: every game has them, so one game's list gives their keys and pad buttons.
        std::span<const GameKey> SharedKeys() { return GameKeys(g_games[0].id); }
    }

    // The movement (the left stick) as a cross of four keys, the right stick's as another, side by side: a title (the
    // action, the stick after it, a reset arrow when the game sets one of the four itself), then up over down, left and
    // right beside it.
    void App::DrawKeyCrosses(const std::string& game, std::span<const GameKey> keys)
    {
        const PadFamily family = PadFamilyNow();
        auto shown = [&](const GameKey& key) { return KeyDisplayName(GameKeyName(m_config, game, key)); };
        auto optionsOf = [&](const GameKey& key) {
            ui::KeyButtonOptions options;
            options.capturing = m_capturing == &key && m_captureGame == game;
            options.conflict = GameKeyConflict(m_config, game, key);
            return options;
        };
        auto capWidth = [&](const GameKey* key) { return ui::KeyButtonWidth(shown(*key).c_str(), optionsOf(*key)); };
        // A cap with a key shows a small cross on its corner while it is pointed at or has the pad's focus.
        auto keyCap = [&](const GameKey& key) {
            ui::KeyButtonOptions options = optionsOf(key);
            const std::string tip = Purpose(key, family);
            options.tooltip = options.conflict ? Tr("This key is used by another action") : tip.c_str();
            const bool bound = !options.capturing && GameKeyName(m_config, game, key) != NoKey;
            ImGui::PushID(key.action);
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const ImGuiID cap = ImGui::GetID("##key");
            if (bound)
                ImGui::SetNextItemAllowOverlap(); // the cross over its corner takes the pointer
            if (ui::KeyButton("##key", shown(key).c_str(), options))
            {
                m_toyboxPadCapturing = nullptr;
                m_capturing = &key;
                m_captureGame = game;
            }
            bool clear = bound && PadRemovesKey(cap);
            constexpr float Badge = 20;
            const ImVec2 centre(at.x + capWidth(&key) - ui::space::XXS, at.y + ui::space::XXS);
            const ImVec2 badgeMin(centre.x - Badge / 2, centre.y - Badge / 2);
            const bool pointed =
                ImGui::IsWindowHovered() &&
                (ImGui::IsMouseHoveringRect(at, ImVec2(at.x + capWidth(&key), at.y + ui::height::Normal)) ||
                    ImGui::IsMouseHoveringRect(badgeMin, ImVec2(badgeMin.x + Badge, badgeMin.y + Badge)));
            if (bound && (pointed || ImGui::GetFocusID() == cap))
            {
                ImGui::SetCursorScreenPos(badgeMin);
                ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
                clear = ui::Hit("##clear", ImVec2(Badge, Badge)) || clear;
                ImGui::PopItemFlag();
                const bool over = ImGui::IsItemHovered();
                ImDrawList* draw = ImGui::GetWindowDrawList();
                draw->AddCircleFilled(centre, Badge / 2, ui::Col(over ? ui::color::RaisedHover : ui::color::Raised));
                draw->AddCircle(centre, Badge / 2 - 0.5f, ui::Col(ui::color::Edge), 0, ui::stroke::Hairline);
                ui::DrawIcon(draw, ui::Icon::Cross, centre, ui::icon::Small * 0.75f, ui::Col(ui::color::Ink));
            }
            ImGui::PopID();
            if (clear)
            {
                SetGameKey(m_config, game, key, NoKey);
                if (!SaveConfig())
                    Toast(Tr("Couldn't save the settings"), ui::ToastKind::Error);
            }
        };

        struct Cross
        {
            std::string title, note;
            const GameKey *up, *left, *down, *right;
        };
        std::vector<Cross> crosses;
        if (const GameKey* up = FindKey(keys, "left_up");
            up != nullptr && FindKey(keys, "left_down") && FindKey(keys, "left_left") && FindKey(keys, "left_right"))
            crosses.push_back({ Tr("Movement"), "(" + PadButtonName(*up, family) + ")", up, FindKey(keys, "left_left"),
                FindKey(keys, "left_down"), FindKey(keys, "left_right") });
        if (const GameKey* up = FindKey(keys, "right_up");
            up != nullptr && FindKey(keys, "right_down") && FindKey(keys, "right_left") && FindKey(keys, "right_right"))
            crosses.push_back({ Tr(up->label), "(" + std::string(Tr("R stick")) + ")", up, FindKey(keys, "right_left"),
                FindKey(keys, "right_down"), FindKey(keys, "right_right") });
        if (crosses.empty())
            return;
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const float columnW = ImGui::GetContentRegionAvail().x / 2;
        const float crossH = ui::type::Body + ui::space::S + 2 * ui::height::Normal + ui::space::XS;
        ImDrawList* draw = ImGui::GetWindowDrawList();
        for (size_t i = 0; i < crosses.size(); i++)
        {
            const Cross& cross = crosses[i];
            const GameKey* four[] = { cross.up, cross.left, cross.down, cross.right };
            const float x = origin.x + float(i) * columnW;
            ui::PushText(ui::TextStyle::Body, true);
            ui::DrawText(draw, ImVec2(x, origin.y), ui::Col(ui::color::Ink), cross.title.c_str());
            const float titleEnd = x + ImGui::CalcTextSize(cross.title.c_str()).x;
            ui::PopText();
            ui::PushText(ui::TextStyle::Caption);
            ui::DrawText(draw,
                ImVec2(titleEnd + ui::space::XS,
                    origin.y + ui::Baseline(ui::TextStyle::Body, true) - ui::Baseline(ui::TextStyle::Caption)),
                ui::Col(ui::color::Dim), cross.note.c_str());
            const float noteEnd = titleEnd + ui::space::XS + ImGui::CalcTextSize(cross.note.c_str()).x;
            ui::PopText();
            bool own = false;
            for (const GameKey* key : four)
                own = own || GameKeyOwn(m_config, game, *key);
            if (own)
                OwnDot(x, origin.y + ui::CapMiddle(ui::TextStyle::Body, true));
            if (const char* tip = ResetTip(own, SharedAction(cross.up->action)))
            {
                ImGui::SetCursorScreenPos(ImVec2(noteEnd + ui::space::XS,
                    std::round(origin.y + ui::CapMiddle(ui::TextStyle::Body, true) - ui::height::Small / 2)));
                ImGui::PushID(cross.up->action);
                if (ui::IconButton("##resetcross", ui::Icon::Reset, tip, { .size = ui::Size::Small }))
                {
                    for (const GameKey* key : four)
                        ClearGameKey(m_config, game, *key);
                    if (!SaveConfig())
                        Toast(Tr("Couldn't save the settings"), ui::ToastKind::Error);
                }
                ImGui::PopID();
            }
            const float wL = capWidth(cross.left), wD = capWidth(cross.down), wU = capWidth(cross.up);
            const float top = origin.y + ui::type::Body + ui::space::S,
                        below = top + ui::height::Normal + ui::space::XS;
            // The keys' row starts on the title's edge; the top key over the middle one.
            const float middle = x + wL + ui::space::XS + wD / 2;
            ImGui::SetCursorScreenPos(ImVec2(std::round(middle - wU / 2), top));
            keyCap(*cross.up);
            ImGui::SetCursorScreenPos(ImVec2(x, below));
            keyCap(*cross.left);
            ImGui::SetCursorScreenPos(ImVec2(x + wL + ui::space::XS, below));
            keyCap(*cross.down);
            ImGui::SetCursorScreenPos(ImVec2(x + wL + wD + 2 * ui::space::XS, below));
            keyCap(*cross.right);
        }
        // A hairline (M below the keys) parts them from the list, like the list's rows from each other.
        const float line = origin.y + crossH + ui::space::M;
        draw->AddLine(ImVec2(origin.x, line + 0.5f), ImVec2(origin.x + ImGui::GetContentRegionAvail().x, line + 0.5f),
            ui::Col(ui::color::Hairline, 110.0f / 255), ui::stroke::Hairline);
        ImGui::SetCursorScreenPos(ImVec2(origin.x, line + ui::stroke::Hairline));
    }

    // A key cap of one action: the game's (`game`), or the global layout's (empty); a press waits for a key.
    void App::DrawKeyCap(const std::string& game, const GameKey& key, const std::string& purpose)
    {
        const bool global = game.empty();
        const std::string stored = global ? GlobalKeyName(m_config, key) : GameKeyName(m_config, game, key);
        const std::string shown = KeyDisplayName(stored);
        const bool own = !global && GameKeyOwn(m_config, game, key);
        ui::KeyButtonOptions options;
        options.capturing = m_capturing == &key && m_captureGame == game;
        options.conflict = global ? GlobalKeyConflict(m_config, key) : GameKeyConflict(m_config, game, key);
        options.tooltip = options.conflict ? Tr("This key is used by another action") : purpose.c_str();
        const char* clearTip = !options.capturing && stored != NoKey ? Tr(strings::RemoveKey) : nullptr;
        switch (KeyCapControl(
            key.action, shown.c_str(), options, global ? nullptr : ResetTip(own, SharedAction(key.action)), clearTip))
        {
        case Hit::Pressed:
            m_toyboxPadCapturing = nullptr;
            m_capturing = &key;
            m_captureGame = game;
            break;
        case Hit::Reset:
            ClearGameKey(m_config, game, key);
            if (!SaveConfig())
                Toast(Tr("Couldn't save the settings"), ui::ToastKind::Error);
            break;
        case Hit::Clear:
            if (global)
                SetGlobalKey(m_config, key, NoKey);
            else
                SetGameKey(m_config, game, key, NoKey);
            if (!SaveConfig())
                Toast(Tr("Couldn't save the settings"), ui::ToastKind::Error);
            break;
        case Hit::None: break;
        }
    }

    // The other actions: a settings row each, named as the game names it, the pad's button after the name, the key at the
    // control column's edge.
    void App::DrawKeyRows(const std::string& game, std::span<const GameKey> keys)
    {
        const PadFamily family = PadFamilyNow();
        bool any = false;
        for (const GameKey& key : keys)
            any = any || (!std::string_view(key.action).starts_with("left_") &&
                             !std::string_view(key.action).starts_with("right_"));
        if (!any || !ui::BeginSettings(("##keys" + game).c_str()))
            return;
        for (const GameKey& key : keys)
        {
            const std::string_view name = key.action;
            if (name.starts_with("left_") || name.starts_with("right_"))
                continue;
            const std::string pad = "(" + PadButtonName(key, family) + ")";
            ui::SettingRow(Tr(key.label), nullptr, pad.c_str());
            MarkOwnRow(GameKeyOwn(m_config, game, key));
            DrawKeyCap(game, key, Purpose(key, family));
        }
        ui::EndSettings();
    }

    // Inside a settings table: a row per action with its mouse button (or the wheel), a dash for none.
    void App::DrawMouseRows(const std::string& game, std::span<const GameKey> keys)
    {
        const PadFamily family = PadFamilyNow();
        for (const GameKey& key : keys)
        {
            ui::SettingRow(Purpose(key, family).c_str(), nullptr, ("(" + PadButtonName(key, family) + ")").c_str());
            const bool capturing = m_mouseCapturing == &key && m_mouseCaptureGame == game;
            const std::string stored = GameMouseName(m_config, game, key);
            const std::string shown = capturing        ? std::string(Tr("Click or turn the wheel"))
                                      : stored.empty() ? std::string(Dash)
                                                       : MouseDisplayName(stored);
            const bool own = GameMouseButtonOwn(m_config, game, key);
            MarkOwnRow(own);
            ui::KeyButtonOptions options;
            options.capturing = capturing;
            options.tooltip = Tr("Click, then press a mouse button or turn the wheel (Escape cancels).");
            const std::string id = std::string("mouse_") + key.action;
            switch (KeyCapControl(id.c_str(), shown.c_str(), options, ResetTip(own, SharedAction(key.action))))
            {
            case Hit::Pressed:
                m_toyboxPadCapturing = nullptr;
                m_mouseCapturing = &key;
                m_mouseCaptureGame = game;
                m_mouseArmed = false;
                break;
            case Hit::Reset:
                ClearGameMouseButton(m_config, game, key);
                if (!SaveConfig())
                    Toast(Tr("Couldn't save the settings"), ui::ToastKind::Error);
                break;
            case Hit::Clear:
            case Hit::None: break;
            }
        }
    }

    // What one pad button does, as a select: the game's (`game`) or the global layout's (empty).
    void App::DrawPadSelect(const std::string& game, int button)
    {
        const bool global = game.empty();
        const PadFamily family = PadFamilyNow();
        // "B (Attack 3 / Back)": a button as the pad prints it, then the game's word for its job (for "All games" the
        // one every game shares).
        auto describe = [&](int other) {
            const std::string word =
                global ? (SharedPadButton(other) ? PadActionName(g_games[0].id, other) : std::string())
                       : PadActionName(game, other);
            const std::string name = PadButtonLabel(other, family);
            return word.empty() ? name : name + " (" + word + ")";
        };
        const int target = global ? GlobalPadTarget(m_config, button) : PadTarget(m_config, game, button);
        // A game's row names the button it really acts as: its own name when nothing remaps it.
        const std::string preview = target == button
                                        ? (global ? std::string(Tr("Default")) : PadButtonLabel(button, family))
                                    : target < 0 ? std::string(Tr("Nothing"))
                                                 : describe(target);
        const bool own = !global && PadOwn(m_config, game, button);
        bool reset = false;
        ImGui::PushID(button);
        if (SelectControl("##job", preview.c_str(), global ? nullptr : ResetTip(own, SharedPadButton(button)), &reset))
        {
            int chosen = -2;
            const std::string ownName = global ? std::string(Tr("Default")) : describe(button);
            if (button < PadButtonTotal && ui::SelectOption((ownName + "##own").c_str(), target == button))
                chosen = button;
            for (int other = 0; other < PadButtonTotal; other++)
                if (other != button &&
                    ui::SelectOption((describe(other) + "##" + std::to_string(other)).c_str(), target == other))
                    chosen = other;
            if (ui::SelectOption(Tr("Nothing"), target < 0))
                chosen = -1;
            ui::EndSelect();
            if (chosen != -2)
            {
                if (global)
                    SetGlobalPadTarget(m_config, button, chosen);
                else
                    SetPadTarget(m_config, game, button, chosen);
                if (!SaveConfig())
                    Toast(Tr("Couldn't save the settings"), ui::ToastKind::Error);
            }
        }
        ImGui::PopID();
        if (reset)
        {
            SetPadTarget(m_config, game, button, GlobalPadTarget(m_config, button));
            if (!SaveConfig())
                Toast(Tr("Couldn't save the settings"), ui::ToastKind::Error);
        }
    }

    // Inside a settings table: a row per pad button (its name, the game's word for its job after it, what it does now).
    void App::DrawPadRows(const std::string& game)
    {
        const PadFamily family = PadFamilyNow();
        for (int button = 0; button < PadSourceTotal; button++)
        {
            const std::string word = PadActionName(game, button);
            const std::string note = word.empty() ? std::string() : "(" + word + ")";
            const std::string name = PadButtonLabel(button, family);
            ui::SettingRow(name.c_str(), nullptr, note.empty() ? nullptr : note.c_str());
            MarkOwnRow(PadOwn(m_config, game, button));
            DrawPadSelect(game, button);
        }
    }

    // Inside a settings table: the rumble of players 1 and 2 (`scope`: a game, empty for the global layout).
    void App::DrawRumbleRows(const std::string& scope)
    {
        const std::span<const char* const> levels = RumbleLevels();
        for (int player = 0; player < 2; player++)
        {
            ui::SettingRow(Tr(player == 0 ? N_("Player 1") : N_("Player 2")), nullptr);
            const std::string level =
                scope.empty() ? GlobalRumbleLevel(m_config, player) : RumbleLevel(m_config, scope, player);
            const char* preview = "";
            for (const Choice& choice : RumbleChoices)
                if (level == choice.value)
                    preview = Tr(choice.label);
            const bool own = !scope.empty() && RumbleOwn(m_config, scope, player);
            MarkOwnRow(own);
            bool reset = false;
            ImGui::PushID(player);
            if (SelectControl("##rumble", preview, ResetTip(own, true), &reset))
            {
                for (size_t i = 0; i < levels.size(); i++)
                    if (ui::SelectOption(Tr(RumbleChoices[i].label), level == levels[i]))
                    {
                        SetRumbleLevel(m_config, scope, player, levels[i]);
                        if (!SaveConfig())
                            Toast(Tr("Couldn't save the settings"), ui::ToastKind::Error);
                    }
                ui::EndSelect();
            }
            ImGui::PopID();
            if (reset)
            {
                SetRumbleLevel(m_config, scope, player, GlobalRumbleLevel(m_config, player));
                if (!SaveConfig())
                    Toast(Tr("Couldn't save the settings"), ui::ToastKind::Error);
            }
        }
    }

    // A game's keys and mouse ([<game>.input] over the global layout; game_keys.h).
    void App::DrawGameKeyboard()
    {
        const std::string& game = m_s->game.id;
        const std::span<const GameKey> keys = GameKeys(game);
        const PadFamily family = PadFamilyNow();
        const bool capturing = m_capturing != nullptr && m_captureGame == game;
        ui::Text(ui::TextStyle::Body,
            capturing ? Tf("Press a key for \"{}\" (Escape cancels)", Purpose(*m_capturing, family)).c_str()
                      : Tr("Choose a key to change it."),
            capturing ? ui::color::Ink : ui::color::Dim);
        ImGui::Indent(DotGutter);
        DrawDotLegend();
        ImGui::Dummy(ImVec2(0, ui::space::XS));
        DrawKeyCrosses(game, keys);
        DrawKeyRows(game, keys);

        // The mouse: a switch (off by default); once on, a button or the wheel for any action, attacks on the clicks by default.
        // Moving the mouse does nothing in the game.
        // In a 3DS game it is the finger on the bottom screen.
        const bool ctr = IsCtrGame(game);
        if (!ctr)
            ui::SectionHeader(
                Tr("Mouse"), Tr("Left click: attack 1. Right click: attack 2. The game keeps the pointer."));
        if (!ctr && ui::BeginSettings("##mouse"))
        {
            ui::SettingRow(Tr("Use the mouse"), nullptr);
            bool on = GameMouseOn(m_config, game);
            const bool own = GameMouseOwn(m_config, game);
            MarkOwnRow(own, ui::height::Small);
            const Hit hit = ToggleControl("##mouseon", &on, ResetTip(own, true));
            if (hit != Hit::None)
            {
                if (hit == Hit::Reset)
                    SetGameMouseOn(m_config, game, GlobalMouseOn(m_config));
                else
                    SetGameMouseOn(m_config, game, on);
                if (!SaveConfig())
                    Toast(Tr("Couldn't save the settings"), ui::ToastKind::Error);
                m_mouseCapturing = nullptr;
            }
            if (GameMouseOn(m_config, game))
                DrawMouseRows(game, keys);
            ui::EndSettings();
        }

        ImGui::Dummy(ImVec2(0, ui::space::XS));
        ui::ButtonOptions reset;
        reset.kind = ui::ButtonKind::Danger;
        reset.hold = true;
        reset.tooltip = Tr(strings::ResetKeysHint);
        if (ui::Button(Tr(strings::ResetKeys), reset))
        {
            ResetGameKeys(m_config, game);
            if (!SaveConfig())
                Toast(Tr("Couldn't save the settings"), ui::ToastKind::Error);
            m_capturing = nullptr;
            m_mouseCapturing = nullptr;
            Toast(Tr("Keyboard bindings reset"), ui::ToastKind::Success);
        }
        ImGui::Unindent(DotGutter);
    }

    // A game's rumble and pad buttons ([<game>.input] over the global layout; game_keys.h).
    void App::DrawGameController()
    {
        const std::string& game = m_s->game.id;
        ui::Text(ui::TextStyle::Body, Tr("Choose what each button does."), ui::color::Dim);
        ImGui::Indent(DotGutter);
        DrawDotLegend();
        ui::SectionHeader(Tr("Rumble"), nullptr, false);
        if (ui::BeginSettings("##rumble", OwnColumn))
        {
            DrawRumbleRows(game);
            ui::EndSettings();
        }
        ui::SectionHeader(Tr(strings::Buttons));
        if (ui::BeginSettings("##padmap", OwnColumn))
        {
            DrawPadRows(game);
            ui::EndSettings();
        }
        ImGui::Dummy(ImVec2(0, ui::space::XS));
        ui::ButtonOptions reset;
        reset.kind = ui::ButtonKind::Danger;
        reset.hold = true;
        reset.tooltip = Tr(strings::ResetPadHint);
        if (ui::Button(Tr(strings::ResetKeys), reset))
        {
            ResetPadMap(m_config, game);
            if (!SaveConfig())
                Toast(Tr("Couldn't save the settings"), ui::ToastKind::Error);
            Toast(Tr("Controller buttons reset"), ui::ToastKind::Success);
        }
        ImGui::Unindent(DotGutter);
    }

    // A section that starts folded. True: draw it, then ui::EndDisclosure().
    bool App::DrawFold(const char* title, bool* open)
    {
        const bool wasOpen = *open;
        const bool shown = ui::BeginDisclosure(title, title, open);
        if (*open != wasOpen)
        {
            m_capturing = nullptr; // a key being waited for would be out of sight
            m_toyboxCapturing = nullptr;
            m_toyboxPadCapturing = nullptr;
        }
        return shown;
    }

    // Settings > Controls, under the controller choice: the mouse switch, the rumble, then folded "Keys for all games" (a
    // row per shared action, its key and its pad button side by side, then the pad buttons no game names: the sticks'
    // clicks, the D-pad) and the Toy Box's shortcuts, all in [input].
    void App::DrawGlobalControls()
    {
        ui::SectionHeader(Tr("Mouse"), Tr("Left click: attack 1. Right click: attack 2. The game keeps the pointer."));
        if (ui::BeginSettings("##globalmouse"))
        {
            ui::SettingRow(Tr("Use the mouse"), nullptr);
            bool on = GlobalMouseOn(m_config);
            if (ToggleControl("##mouseon", &on, nullptr) == Hit::Pressed)
            {
                SetGameMouseOn(m_config, "", on);
                if (!SaveConfig())
                    Toast(Tr("Couldn't save the settings"), ui::ToastKind::Error);
            }
            ui::EndSettings();
        }
#if defined(__ANDROID__)
        // [input] touch, touch_size, touch_opacity, touch_stick: the game draws the buttons (its host/touch.h).
        ui::SectionHeader(
            Tr("Touch buttons"), Tr("To play without a controller. They hide when a controller is used."));
        if (ui::BeginSettings("##globaltouch"))
        {
            ui::SettingRow(Tr("Show on screen"), nullptr);
            bool on = SettingInt(m_config, "input", "touch", 0) == 1;
            if (ToggleControl("##touchon", &on, nullptr) == Hit::Pressed)
                Set("input", "touch", on ? "1" : "0");
            if (on)
            {
                ui::SettingRow(Tr("Size"), nullptr);
                int size = std::clamp(SettingInt(m_config, "input", "touch_size", 100), 50, 150);
                if (ui::Slider("##touchsize", &size, 50, 150, { .step = 10 }))
                    Set("input", "touch_size", std::to_string(size));
                ui::SettingRow(Tr("Opacity"), nullptr);
                int opacity = std::clamp(SettingInt(m_config, "input", "touch_opacity", 50), 10, 100);
                if (ui::Slider("##touchopacity", &opacity, 10, 100, { .step = 10 }))
                    Set("input", "touch_opacity", std::to_string(opacity));
                ui::SettingRow(Tr("Stick"), Tr("Floating: it appears where your thumb lands."));
                SettingSelect("##touchstick", "input", "touch_stick", TouchStickChoices, 0);
            }
            ui::EndSettings();
        }
#endif
        ui::SectionHeader(Tr("Rumble"));
        if (ui::BeginSettings("##globalrumble"))
        {
            DrawRumbleRows("");
            ui::EndSettings();
        }
        if (DrawFold(Tr("Keys for all games"), &m_globalKeysOpen))
        {
            DrawGlobalKeys();
            ui::EndDisclosure();
        }
        if (DrawFold(Tr("Toy Box shortcuts"), &m_toyboxShortcutsOpen))
        {
            DrawToyboxKeys();
            ui::EndDisclosure();
        }
        // Under no fold: it resets the buttons and the rumble above as well as the shortcuts.
        ImGui::Dummy(ImVec2(0, ui::space::XS));
        ui::ButtonOptions reset;
        reset.kind = ui::ButtonKind::Danger;
        reset.hold = true;
        reset.tooltip = Tr("Hold to reset the controller buttons for all games.");
        if (ui::Button(Tr(strings::ResetKeys), reset))
        {
            ResetPadMap(m_config, "");
            m_toyboxPadCapturing = nullptr;
            if (!SaveConfig())
                Toast(Tr("Couldn't save the settings"), ui::ToastKind::Error);
            Toast(Tr("Controller buttons reset"), ui::ToastKind::Success);
        }
    }

    void App::DrawGlobalKeys()
    {
        const PadFamily family = PadFamilyNow();
        const bool capturing = m_capturing != nullptr && m_captureGame.empty();
        ui::Text(ui::TextStyle::Caption,
            capturing ? Tf("Press a key for \"{}\" (Escape cancels)", GlobalPurpose(*m_capturing)).c_str()
                      : Tr(strings::GlobalIntro),
            capturing ? ui::color::Ink : ui::color::Dim);
        if (ui::BeginSettings("##allgames", KeyColumn, PadColumn))
        {
            ImGui::TableNextRow();
            for (int column = 1; column <= 2; column++)
            {
                ImGui::TableSetColumnIndex(column);
                const char* title = column == 1 ? Tr("Keyboard") : Tr("Controller");
                if (column == 1) // over the key caps' right edge; the pad's over its selects' text
                    ui::AlignRight(ui::TextSize(ui::TextStyle::Caption, title).x);
                else
                    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ui::space::M);
                ui::Text(ui::TextStyle::Caption, title, ui::color::Dim);
            }
            const std::span<const GameKey> keys = SharedKeys();
            for (const char* action : { "left_up", "left_down", "left_left", "left_right", "back", "start" })
            {
                const GameKey* key = FindKey(keys, action);
                if (key == nullptr)
                    continue;
                const std::string pad = "(" + PadButtonName(*key, family) + ")";
                const std::string purpose = GlobalPurpose(*key);
                ui::SettingRow(purpose.c_str(), nullptr, pad.c_str());
                ImGui::PushID(action);
                DrawKeyCap("", *key, purpose);
                ImGui::TableSetColumnIndex(2);
                if (const int button = PadIndex(action); button >= 0)
                    DrawPadSelect("", button);
                else
                    NoControl(false); // the stick moves; only its click is a button
                ImGui::PopID();
            }
            for (int button = 0; button < PadSourceTotal; button++)
            {
                const std::string_view source = PadSources()[size_t(button)];
                if (!SharedPadButton(button) || source == "back" || source == "start")
                    continue;
                const std::string name = PadButtonLabel(button, family);
                ui::SettingRow(name.c_str(), nullptr);
                NoControl(true);
                ImGui::TableSetColumnIndex(2);
                DrawPadSelect("", button);
            }
            ui::EndSettings();
        }
    }

    // With no keyboard, waiting is the only way out of a controller capture: every button is taken as the binding.
    constexpr uint64_t PadCaptureMs = 5000;

    void App::ExpireToyboxPadCapture(uint64_t now)
    {
        if (m_toyboxPadCapturing != nullptr && now >= m_toyboxPadUntil)
            m_toyboxPadCapturing = nullptr;
    }

    bool App::CaptureToyboxPad(const SDL_Event& event)
    {
        if (m_toyboxPadCapturing == nullptr)
            return false;
        m_toyboxPadBlockInput = true;
        if ((event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_ESCAPE) ||
            event.type == SDL_EVENT_WINDOW_FOCUS_LOST || event.type == SDL_EVENT_GAMEPAD_REMOVED)
        {
            m_toyboxPadCapturing = nullptr;
            return event.type == SDL_EVENT_KEY_DOWN;
        }
        int button = -1;
        if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN)
        {
            switch (event.gbutton.button)
            {
            case SDL_GAMEPAD_BUTTON_SOUTH: button = 0; break;
            case SDL_GAMEPAD_BUTTON_EAST: button = 1; break;
            case SDL_GAMEPAD_BUTTON_WEST: button = 2; break;
            case SDL_GAMEPAD_BUTTON_NORTH: button = 3; break;
            case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: button = 4; break;
            case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: button = 5; break;
            case SDL_GAMEPAD_BUTTON_START: button = 8; break;
            case SDL_GAMEPAD_BUTTON_BACK: button = 9; break;
            case SDL_GAMEPAD_BUTTON_LEFT_STICK: button = 10; break;
            case SDL_GAMEPAD_BUTTON_RIGHT_STICK: button = 11; break;
            case SDL_GAMEPAD_BUTTON_DPAD_UP: button = 12; break;
            case SDL_GAMEPAD_BUTTON_DPAD_DOWN: button = 13; break;
            case SDL_GAMEPAD_BUTTON_DPAD_LEFT: button = 14; break;
            case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: button = 15; break;
            case SDL_GAMEPAD_BUTTON_GUIDE: button = PadHome; break;
            default: break;
            }
        }
        else if (event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION && (event.gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER ||
                                                                    event.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER))
        {
            const size_t trigger = event.gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER ? 0 : 1;
            const bool down = event.gaxis.value > 16000;
            if (down && !m_toyboxPadTriggers[trigger])
                button = int(trigger) + 6;
            m_toyboxPadTriggers[trigger] = down;
        }
        if (button >= 0)
        {
            if (m_toyboxPadCapturing->buttons == 2 && m_toyboxPadFirst < 0)
            {
                m_toyboxPadFirst = button;
                m_toyboxPadUntil = SDL_GetTicks() + PadCaptureMs;
            }
            else
            {
                // The same button twice: that button alone.
                SetToyboxPad(m_config, *m_toyboxPadCapturing,
                    m_toyboxPadFirst < 0 || button == m_toyboxPadFirst
                        ? std::array<int, 2>{ button, -1 }
                        : std::array<int, 2>{ m_toyboxPadFirst, button });
                if (!SaveConfig())
                    Toast(Tr("Couldn't save the settings"), ui::ToastKind::Error);
                else if (button == PadHome || m_toyboxPadFirst == PadHome)
                    Toast(Tr("Game Bar and Steam can open with this button too: turn it off in their settings"),
                        ui::ToastKind::Warning);
                m_toyboxPadCapturing = nullptr;
            }
        }
        return event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || event.type == SDL_EVENT_GAMEPAD_BUTTON_UP ||
               event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION;
    }

    void App::DrawToyboxKeys()
    {
        const auto keys = ToyboxKeys();
        const auto pads = ToyboxPads();
        if (ui::BeginSettings("##toyboxkeys", KeyColumn, PadColumn))
        {
            // Physical shortcuts stay independent of the games' button remaps. The actions with a key first, in the
            // keys' order, then the swap wheel and the game menu, which have no key of their own here.
            constexpr size_t Shown[] = { 1, 3, 4, 5, 6, 0, 2 };
            for (size_t row = 0; row < std::size(Shown); row++)
            {
                const ToyboxPad* pad = &pads[Shown[row]];
                const ToyboxKey* key = row < keys.size() ? &keys[row] : nullptr;
                const char* label = key != nullptr ? key->label : pad->label;
                ui::SettingRow(Tr(label), pad == &pads[0]   ? Tr("Hold to open the swap wheel.")
                                          : pad == &pads[6] ? Tr("The GamePad's screen, in the Wii U games.")
                                                            : nullptr);
                if (key != nullptr)
                {
                    ui::KeyButtonOptions options;
                    options.capturing = m_toyboxCapturing == key;
                    options.conflict = ToyboxKeyConflict(m_config, *key);
                    if (options.conflict)
                        options.tooltip = Tr("This key is used by another action");
                    const std::string stored = ToyboxKeyName(m_config, *key);
                    const std::string name = KeyDisplayName(stored);
                    const char* clearTip = !options.capturing && stored != NoKey ? Tr(strings::RemoveKey) : nullptr;
                    const Hit hit = KeyCapControl(key->line, name.c_str(), options, nullptr, clearTip);
                    if (hit == Hit::Pressed)
                    {
                        m_toyboxPadCapturing = nullptr;
                        m_capturing = nullptr;
                        m_mouseCapturing = nullptr;
                        m_toyboxCapturing = key;
                    }
                    else if (hit == Hit::Clear)
                        Set("input", key->line, NoKey);
                }
                else if (pad == &pads[2])
                {
                    ui::AlignRight(ui::KeyButtonWidth("F3"));
                    ImGui::BeginDisabled();
                    ui::KeyButton("##menu-key", "F3");
                    ImGui::EndDisabled();
                }
                else
                    NoControl(true);
                ImGui::TableSetColumnIndex(2);
                ui::KeyButtonOptions options;
                options.capturing = m_toyboxPadCapturing == pad;
                options.conflict = ToyboxPadConflict(m_config, *pad);
                options.tooltip = options.conflict ? Tr("This button is used by another action")
                                  : pad->buttons == 1
                                      ? Tr("Press a button, or wait to cancel.")
                                      : Tr("Press two buttons in order or one twice, or wait to cancel.");
                std::string name = ToyboxPadName(m_config, *pad, PadFamilyNow());
                if (name.empty())
                    name = Dash;
                if (options.capturing && m_toyboxPadFirst >= 0)
                    name = PadButtonLabel(m_toyboxPadFirst, PadFamilyNow()) + " + ...";
                const Hit hit = KeyCapControl(
                    pad->line, name.c_str(), options, ToyboxPadOwn(m_config, *pad) ? Tr(strings::UseDefault) : nullptr);
                if (hit == Hit::Reset)
                {
                    ResetToyboxPad(m_config, *pad);
                    m_toyboxPadCapturing = nullptr;
                    if (!SaveConfig())
                        Toast(Tr("Couldn't save the settings"), ui::ToastKind::Error);
                }
                else if (hit == Hit::Pressed)
                {
                    m_capturing = nullptr;
                    m_mouseCapturing = nullptr;
                    m_toyboxCapturing = nullptr;
                    m_toyboxPadCapturing = pad;
                    m_toyboxPadBlockInput = true;
                    m_toyboxPadFirst = -1;
                    m_toyboxPadTriggers = {};
                    m_toyboxPadUntil = SDL_GetTicks() + PadCaptureMs;
                }
            }
            ui::EndSettings();
        }
        if (m_toyboxCapturing != nullptr)
            ui::Text(ui::TextStyle::Caption,
                Tf("Press a key for \"{}\" (Escape cancels)", Tr(m_toyboxCapturing->label)).c_str(), ui::color::Ink);
        if (m_toyboxPadCapturing != nullptr)
            ui::Text(ui::TextStyle::Caption,
                Tr(m_toyboxPadFirst >= 0 ? N_("Press a second button, or the same one to use it alone.")
                    : m_toyboxPadCapturing->buttons == 1
                        ? N_("Press a button, or wait to cancel.")
                        : N_("Press two buttons in order or one twice, or wait to cancel.")),
                ui::color::Ink);
    }
}
