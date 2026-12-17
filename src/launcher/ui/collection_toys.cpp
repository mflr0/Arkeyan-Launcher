// A real portal while no game runs (docs/collection_ui.md, "A real portal"): the toys put on it come into the page, each
// with a dump the sheet edits (its copy in the collection when copies are kept, else a scratch file), and a Save goes to
// the toy as well.
#include "launcher/ui/launcher_app.h"
#include "launcher/game_install.h"
#include "launcher/ui/launcher_ui.h"
#include "shared/collection/datadir.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstring>

namespace launcher_ui
{
    namespace fs = std::filesystem;
    using collection::Figure;

    namespace
    {
        bool SameBlock(const FigureData& a, const FigureData& b, int block)
        {
            return memcmp(a.data() + block * FigureBlockSize, b.data() + block * FigureBlockSize, FigureBlockSize) == 0;
        }

        // A toy's scratch dump when no copy is kept: outside the collection, gone when the toy is lifted.
        std::string ScratchPath(int slot)
        {
            return datadir::Text(LauncherDataFolder() / "portal-toys" / ("slot-" + std::to_string(slot) + ".sky"));
        }
    }

    bool CollectionPage::RealPortalShown() const
    {
        return m_app.m_portalToys.Running() && !m_model.Live() && !m_app.m_portalToys.Current().portal.empty();
    }

    const CollectionPage::PortalToy* CollectionPage::PortalToyOf(const std::string& path) const
    {
        if (path.empty())
            return nullptr;
        for (const PortalToy& toy : m_portalToys)
            if (toy.path == path)
                return &toy;
        return nullptr;
    }

    std::optional<Figure> CollectionPage::JoinedHalf(size_t seat) const
    {
        if (!m_model.Live() || seat >= m_model.liveSeats.size() || m_model.liveSeats[seat].realHalfType == 0)
            return std::nullopt;
        const toyboxlink::Seat& live = m_model.liveSeats[seat];
        Figure half;
        half.type = live.realHalfType;
        half.variant = live.realHalfVariant;
        half.toy = collection::Catalogue::Get().Find(half.type);
        half.variantInfo = collection::Catalogue::Get().Describe(half.toy, half.variant);
        return half;
    }

    bool CollectionPage::LoneOnPortal(const Figure& figure) const
    {
        const collection::Card card = CardOf(figure);
        const Figure* other = card.first == &figure ? card.second : card.first;
        return card.Swapper() && PortalToyOf(figure.path) != nullptr && PortalToyOf(other->path) == nullptr;
    }

    std::vector<const CollectionPage::PortalToy*> CollectionPage::ShownPortalToys() const
    {
        std::vector<const PortalToy*> shown;
        for (const PortalToy& toy : m_portalToys)
        {
            const Figure* figure = m_model.Find(toy.path);
            const collection::Card card = figure != nullptr ? CardOf(*figure) : collection::Card{};
            if (card.Swapper() && card.second == figure && PortalToyOf(card.first->path) != nullptr)
                continue; // shown on its top's tile
            shown.push_back(&toy);
        }
        return shown;
    }

    void CollectionPage::PairToyHalves()
    {
        std::vector<std::pair<int, Figure*>> halves;
        for (Figure& f : m_model.portalToys)
            for (const PortalToy& toy : m_portalToys)
                if (toy.path == f.path && (f.IsSwapTop() || f.IsSwapBottom()))
                    halves.push_back({ toy.slot, &f });
        PairHalvesBySlot(halves);
    }

    void CollectionPage::PairHalvesBySlot(const std::vector<std::pair<int, Figure*>>& halves)
    {
        // Toys read here are no collection's: linked in memory only. A link holds while both halves stay. The portal
        // reads a swapper's bottom just before its top, so a free top goes with the nearest free bottom below it (not
        // its sold half: Wash Zone and Blast Buckler stay as built), else the nearest free bottom.
        auto find = [&](const std::string& file) -> Figure* {
            for (const auto& [slot, f] : halves)
                if (!file.empty() && f->file == file)
                    return f;
            return nullptr;
        };
        for (const auto& [slot, f] : halves)
            if (const Figure* other = find(f->partner); other == nullptr || other->partner != f->file)
                f->partner.clear();
        std::vector<std::pair<int, Figure*>> tops;
        for (const auto& half : halves)
            if (half.second->IsSwapTop() && half.second->partner.empty())
                tops.push_back(half);
        std::sort(tops.begin(), tops.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        for (const auto& [slot, top] : tops)
        {
            const int topSlot = slot; // a lambda cannot capture a structured binding before C++20 in clang 15
            const std::pair<int, Figure*>* best = nullptr;
            auto rank = [&](int slot) { return slot < topSlot ? topSlot - slot : 1000 + slot - topSlot; };
            for (const auto& half : halves)
                if (half.second->IsSwapBottom() && half.second->partner.empty() &&
                    (best == nullptr || rank(half.first) < rank(best->first)))
                    best = &half;
            if (best == nullptr)
                break;
            top->partner = best->second->file;
            best->second->partner = top->file;
        }
    }

    bool CollectionPage::PortalNeedsYou()
    {
        if (m_model.Live())
            return false;
        SyncPortalToys();
        return RealPortalShown() && std::any_of(m_portalToys.begin(), m_portalToys.end(),
                                        [](const PortalToy& toy) { return toy.unreadable || toy.path.empty(); });
    }

    void CollectionPage::SyncPortalToys()
    {
        portaltoys::Client& client = m_app.m_portalToys;
        TookToyWrites();
        if (client.Changes() == m_portalToysSeen && (client.Running() || m_portalToys.empty()))
            return;
        m_portalToysSeen = client.Changes();
        const portaltoys::State state = client.Running() ? client.Current() : portaltoys::State{};
        // The same toy stays (its serial, block 0); one lifted or put in its place goes.
        auto present = [&](int slot, const FigureData& toy, bool unreadable) {
            return std::any_of(state.toys.begin(), state.toys.end(), [&](const portaltoys::Toy& now) {
                return now.slot == slot && now.unreadable == unreadable && (unreadable || SameBlock(now.data, toy, 0));
            });
        };
        for (auto it = m_portalToys.begin(); it != m_portalToys.end();)
        {
            if (present(it->slot, it->toy, it->unreadable))
            {
                ++it;
                continue;
            }
            DropPortalToy(*it);
            it = m_portalToys.erase(it);
        }
        std::erase_if(m_toyChoices, [&](const ToyChoice& choice) { return !present(choice.slot, choice.toy, false); });
        const bool keepCopies = ParseBool(SettingGet(m_app.m_config, "portal", "keep_real_copies", "0"));
        bool added = false;
        for (const portaltoys::Toy& toy : state.toys)
        {
            if (std::any_of(m_portalToys.begin(), m_portalToys.end(),
                    [&](const PortalToy& known) { return known.slot == toy.slot; }))
            {
                for (PortalToy& known : m_portalToys)
                    if (known.slot == toy.slot && !toy.unreadable)
                        known.toy = toy.data;
                continue;
            }
            added = true;
            if (toy.unreadable)
            {
                m_portalToys.push_back({ toy.slot, {}, false, true });
                continue;
            }
            collection::RealCopy copy;
            if (keepCopies)
            {
                std::string error;
                copy = collection::SyncRealCopy(toy.data, &error);
                if (!error.empty())
                    SDL_Log("portal toys: no copy for the toy in slot %d: %s", toy.slot, error.c_str());
                if (copy.side == collection::RealSide::Both)
                {
                    m_toyChoices.push_back({ toy.slot, copy.path, toy.data });
                    m_portalToys.push_back({ toy.slot, {}, false, false, toy.data });
                    continue;
                }
            }
            ShowPortalToy(toy.slot, toy.data, copy);
        }
        PairToyHalves();
        if (added)
            Reload();
    }

    void CollectionPage::ShowPortalToy(int slot, const FigureData& toy, const collection::RealCopy& copy)
    {
        PortalToy entry{ slot, {}, false, false, toy };
        if (!copy.path.empty())
        {
            entry.path = copy.path;
            entry.copy = true;
            // The copy was played since: the toy gets what it lacks.
            if (copy.write != 0 && m_app.m_portalToys.Write(slot, copy.image))
                m_toyWrites.push_back({ slot, copy.path, true, true, toy, copy.image });
            std::vector<std::string> onPortal{ copy.path };
            for (const PortalToy& other : m_portalToys)
                if (other.copy)
                    onPortal.push_back(other.path);
            collection::PairRealHalves(copy.path, onPortal);
        }
        else
        {
            const std::string path = ScratchPath(slot);
            std::error_code error;
            fs::create_directories(datadir::FromText(path).parent_path(), error);
            Figure figure;
            if (SDL_SaveFile(path.c_str(), toy.data(), toy.size()) && collection::Read(path, figure))
            {
                std::erase_if(m_model.portalToys, [&](const Figure& f) { return f.path == path; });
                m_model.portalToys.push_back(figure);
                entry.path = path;
            }
            else
                SDL_Log("portal toys: cannot keep the toy in slot %d in %s", slot, path.c_str());
        }
        m_portalToys.push_back(entry);
        std::sort(m_portalToys.begin(), m_portalToys.end(),
            [](const PortalToy& a, const PortalToy& b) { return a.slot < b.slot; });
    }

    void CollectionPage::DropPortalToy(const PortalToy& toy)
    {
        std::erase_if(m_toyWrites, [&](const ToyWrite& write) { return write.slot == toy.slot; });
        if (toy.path.empty() || toy.copy)
            return; // a copy stays on the shelf
        if (m_overlay == Overlay::Figure && m_figure == toy.path)
        {
            m_overlay = Overlay::None;
            m_editing = false;
            Toast(Tr("The figure was lifted off the portal"));
        }
        std::erase_if(m_model.portalToys, [&](const Figure& f) { return f.path == toy.path; });
        std::error_code error;
        fs::remove(datadir::FromText(toy.path), error);
    }

    void CollectionPage::WriteToToys(const collection::Card& card)
    {
        bool sent = false, failed = false;
        for (const Figure* half : card.Halves())
        {
            const PortalToy* toy = PortalToyOf(half->path);
            if (toy == nullptr)
                continue;
            FigureData image{};
            size_t size = 0;
            void* bytes = SDL_LoadFile(toy->path.c_str(), &size);
            const bool read = bytes != nullptr && size >= image.size();
            if (read)
                memcpy(image.data(), bytes, image.size());
            SDL_free(bytes);
            if (!toy->copy)
            {
                Figure figure;
                if (collection::Read(toy->path, figure))
                    for (Figure& shown : m_model.portalToys)
                        if (shown.path == toy->path)
                        {
                            figure.partner = shown.partner; // a swapper's link is in memory only (PairToyHalves)
                            shown = figure;
                        }
            }
            std::erase_if(m_toyWrites, [&](const ToyWrite& write) { return write.slot == toy->slot; });
            const bool wrote = read && m_app.m_portalToys.Write(toy->slot, image);
            if (wrote)
            {
                m_toyWrites.push_back({ toy->slot, toy->path, toy->copy, false, toy->toy, image });
                sent = true;
            }
            else
                failed = true;
        }
        if (failed)
            Toast(Tr("Saved here, but not to the toy: keep it on the portal, then save again"), ui::ToastKind::Error);
        else if (sent)
            Toast(Tr("Saving to the toy..."));
    }

    void CollectionPage::TookToyWrites()
    {
        for (const portaltoys::Written& written : m_app.m_portalToys.TakeWritten())
        {
            auto found = std::find_if(m_toyWrites.begin(), m_toyWrites.end(),
                [&](const ToyWrite& write) { return write.slot == written.slot; });
            if (found == m_toyWrites.end())
                continue;
            const ToyWrite write = *found;
            m_toyWrites.erase(found);
            if (write.copy)
            {
                // What reached the toy, block by block: the next placement sends again what did not.
                for (int block = 1; block < int(FigureBlockCount); block++)
                    if (block % 4 != 3 && !SameBlock(write.image, write.before, block))
                        collection::RealCopyWritten(write.path, write.image, block,
                            written.known && SameBlock(written.data, write.image, block));
            }
            for (PortalToy& toy : m_portalToys)
                if (toy.slot == written.slot && written.known)
                    toy.toy = written.data;
            if (written.ok && !write.quiet)
                Toast(Tr("Saved to the toy"), ui::ToastKind::Success);
            else if (!written.ok && !write.quiet)
                Toast(
                    Tr("Saved here, but not to the toy: keep it on the portal, then save again"), ui::ToastKind::Error);
            else if (!written.ok)
                SDL_Log("portal toys: the toy in slot %d did not take its copy's changes", written.slot);
        }
    }

    void CollectionPage::DrawToyChoice()
    {
        if (m_toyChoices.empty() || m_overlay != Overlay::None)
            return;
        // A swapper with both halves in question: one dialog, a choice for each half.
        std::vector<ToyChoice> group{ m_toyChoices.front() };
        const Figure* first = m_model.Find(group[0].path);
        for (size_t i = 1; i < m_toyChoices.size() && first != nullptr; i++)
            if (const Figure* other = m_model.Find(m_toyChoices[i].path);
                other != nullptr &&
                ((first->IsSwapTop() && other->IsSwapBottom()) || (first->IsSwapBottom() && other->IsSwapTop())))
            {
                group.push_back(m_toyChoices[i]);
                break;
            }
        if (group.size() == 2 && first->IsSwapBottom())
            std::swap(group[0], group[1]); // the top first
        const Figure* top = m_model.Find(group[0].path);
        const Figure* bottom = group.size() == 2 ? m_model.Find(group[1].path) : nullptr;
        if (m_toyChoiceKeep.size() != group.size())
            m_toyChoiceKeep.assign(group.size(), 0);
        bool open = true;
        ui::ModalResult result = ui::ModalResult::None;
        if (ui::BeginModal("##toychoice", Tr("Which progress do you keep?"), &open, ui::ModalSize::Small))
        {
            if (bottom != nullptr && top != nullptr)
            {
                const std::string body =
                    Tf("{} was played on the toy and here since they were last together. Choose each "
                       "half's progress; the other one is backed up first.",
                        collection::SwapperName(top->DisplayName(), bottom->DisplayName()));
                ui::Text(ui::TextStyle::Body, body.c_str(), ui::color::InkSoft);
                const char* const sides[] = { Tr("The toy's"), Tr("This copy's") };
                for (size_t i = 0; i < group.size(); i++)
                {
                    ui::Text(ui::TextStyle::Label, Name(i == 0 ? *top : *bottom).c_str(), ui::color::Ink);
                    int keep = m_toyChoiceKeep[i];
                    ImGui::PushID(int(i));
                    if (ui::Segmented("##keep", sides, &keep))
                        m_toyChoiceKeep[i] = keep;
                    ImGui::PopID();
                }
                result = ui::ModalActions(&open, Tr("Keep"), Tr("Cancel"));
            }
            else
            {
                const std::string body = Tf("{} was played on the toy and here since they were last together. Which "
                                            "progress do you keep? The other one is backed up first.",
                    top != nullptr ? Name(*top) : std::string(Tr("This figure")));
                ui::Text(ui::TextStyle::Body, body.c_str(), ui::color::InkSoft);
                result = ui::ModalActions(&open, Tr("The toy's"), Tr("This copy's"));
            }
            ui::EndModal();
        }
        if (result == ui::ModalResult::None && open)
            return;
        // Closed without a choice: the toy's progress, so nothing the toy holds is replaced unasked.
        std::vector<bool> keepToy(group.size(), true);
        if (group.size() == 1)
            keepToy[0] = result != ui::ModalResult::Cancel;
        else if (result == ui::ModalResult::Confirm)
            for (size_t i = 0; i < group.size(); i++)
                keepToy[i] = m_toyChoiceKeep[i] == 0;
        m_toyChoiceKeep.clear();
        for (size_t i = 0; i < group.size(); i++)
        {
            const ToyChoice& choice = group[i];
            std::erase_if(m_toyChoices, [&](const ToyChoice& c) { return c.slot == choice.slot; });
            std::string error;
            const collection::RealCopy copy = collection::ChooseRealCopy(choice.path, choice.toy, keepToy[i], &error);
            if (copy.path.empty())
                Toast(Tr("Couldn't update the copy: ") + error, ui::ToastKind::Error);
            std::erase_if(m_portalToys, [&](const PortalToy& toy) { return toy.slot == choice.slot; });
            ShowPortalToy(choice.slot, choice.toy, copy);
        }
        Reload();
    }
}
