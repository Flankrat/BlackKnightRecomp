// The hub's game list: a sortable table or a grid of tiles (game_list.h).
#include "game_list.h"
#include "game.h"
#include "../cpu/game_dll.h"
#include "../external.h"
#include "../install/releases.h"
#include "ui_image.h"
#include "library.h"
#include "game_art.h"

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cstring>

namespace fs = std::filesystem;

namespace
{
// The name players know a console by, from the recipe's console folder (game.h)
const char* ConsoleName(const GameInfo* g)
{
    if (!g || !g->console) return "";
    if (!strcmp(g->console, "gc")) return "GameCube";
    if (!strcmp(g->console, "wii")) return "Wii";
    if (!strcmp(g->console, "x360")) return "Xbox 360";
    if (!strcmp(g->console, "xbox")) return "Xbox";
    return g->console;
}

// A colour per console for its badge, so a long list is easy to scan
ImVec4 ConsoleColor(const std::string& console)
{
    if (console == "GameCube") return ImVec4(0.55f, 0.45f, 0.85f, 1);
    if (console == "Wii") return ImVec4(0.45f, 0.75f, 0.95f, 1);
    if (console == "Xbox 360") return ImVec4(0.50f, 0.85f, 0.35f, 1);
    if (console == "Xbox") return ImVec4(0.30f, 0.65f, 0.30f, 1);
    return ImVec4(0.7f, 0.7f, 0.7f, 1);
}

ImVec4 StatusColor(const GameListEntry& e)
{
    if (e.ready && !e.experimental) return ImVec4(0.45f, 0.80f, 0.40f, 1);   // green: plays
    if (e.ready) return ImVec4(0.95f, 0.75f, 0.30f, 1);                      // amber: experimental
    return ImVec4(0.65f, 0.65f, 0.65f, 1);                                   // grey: needs a build
}

bool ContainsNoCase(const std::string& text, const char* part)
{
    if (!part || !*part) return true;
    auto it = std::search(text.begin(), text.end(), part, part + strlen(part),
                          [](char a, char b) { return std::tolower((unsigned char)a) == std::tolower((unsigned char)b); });
    return it != text.end();
}

// A disc's region from its game ID's 4th character (for discs no recipe knows)
const char* RegionOf(const std::string& id)
{
    if (id.size() < 4) return "";
    switch (id[3])
    {
    case 'E': return "USA";
    case 'J': return "Japan";
    case 'K': return "Korea";
    case 'D': return "Germany";
    case 'F': return "France";
    case 'S': return "Spain";
    case 'I': return "Italy";
    case 'U': return "Australia";
    case 'P': case 'X': case 'Y': case 'Z': return "Europe";
    default: return "";
    }
}

// Where a picture of size `size` goes in a box at pos (box x box), keeping its proportions
// (GameCube banners are 3:1, built games' icons square)
void FitRect(ImVec2 pos, float box, ImVec2 size, ImVec2& a, ImVec2& b)
{
    float s = (size.x > 0 && size.y > 0) ? std::min(box / size.x, box / size.y) : 1.0f;
    ImVec2 d(size.x * s, size.y * s);
    if (size.x <= 0 || size.y <= 0) d = ImVec2(box, box);
    a = ImVec2(pos.x + (box - d.x) * 0.5f, pos.y + (box - d.y) * 0.5f);
    b = ImVec2(a.x + d.x, a.y + d.y);
}

// The right-click menu of a game (both views)
void ContextMenu(int index, GameListAction& act)
{
    if (!ImGui::BeginPopupContextItem()) return;
    act.selected = index;
    if (ImGui::MenuItem("Play")) act.activated = index;
    if (ImGui::MenuItem("Properties")) act.properties = index;
    ImGui::Separator();
    if (ImGui::MenuItem("Open game folder")) act.openFolder = index;
    ImGui::EndPopup();
}
}   // namespace

std::vector<GameListEntry> GameList_Build(const std::vector<fs::path>& installs, const std::vector<LibraryImage>& images)
{
    std::vector<GameListEntry> out;
    std::error_code ec;
    for (const fs::path& p : installs)
    {
        GameListEntry e;
        e.data = p;
        e.id = Release_InstalledId(p);
        e.release = Release_Find(e.id);
        const GameInfo* g = e.release ? e.release->gameInfo : nullptr;
        e.title = g ? g->title : p.filename().string();
        e.region = e.release && !g->experimental ? e.release->name : RegionOf(e.id);
        e.console = ConsoleName(g);
        e.experimental = g && g->experimental;
        if (!g)
            e.status = "Unknown release";
        else if (Game_IsExternal(g))
        {
            // another core's game: plays once its program is built
            e.ready = External_ProgramBuilt(*g);
            e.status = e.ready ? "Ready" : "Program not built";
        }
        else
        {
            // a GameCube/Wii game: plays once its code is built for this program version
            // (whether it was built for this program version shows once it is chosen:
            // launcher.cpp Check loads it and updates the entry)
            e.ready = fs::exists(GameDll_Path(*g), ec);
            e.status = !e.ready ? "Not built yet" : e.experimental ? "Experimental" : "Ready";
        }
        // its picture: the disc banner / channel icon / title image tools/game_icon.py made
        // when its code or program was built (next to the library, as the window icon uses)
        if (g)
        {
            fs::path pic = Game_IsExternal(g) ? External_ProgramPath(*g).parent_path() / "icon.png"
                                              : fs::path(GameDll_Path(*g)).replace_extension(".png");
            if (fs::exists(pic, ec)) { std::u8string u = pic.u8string(); e.icon = "file:" + std::string(u.begin(), u.end()); }
        }
        // not built yet: the disc's own banner (GameCube), made once from the installed files
        if (e.icon.empty() && GameArt_FromInstall(e.id, p)) e.icon = GameArt_Url(e.id);
        out.push_back(std::move(e));
    }
    // the game folders' images of games not installed (one line per game ID: the first image)
    for (const LibraryImage& img : images)
    {
        bool have = std::any_of(out.begin(), out.end(), [&](const GameListEntry& o) { return o.id == img.id; });
        if (have) continue;
        GameListEntry e;
        e.image = img.path;
        e.id = img.id;
        e.release = Release_Find(e.id);
        const GameInfo* g = e.release ? e.release->gameInfo : nullptr;
        e.title = g ? g->title : !img.title.empty() ? img.title : img.path.stem().string();
        e.region = e.release ? e.release->name : RegionOf(e.id);
        e.console = g ? ConsoleName(g)
                      : e.id.size() == 6 ? (e.id[0] == 'R' || e.id[0] == 'S' ? "Wii" : "GameCube") : "";
        // a disc no recipe knows installs as an experimental game (local_games.h)
        e.experimental = !g;
        e.status = "Not installed";
        e.icon = GameArt_Url(e.id);   // (the scan made it from the image: library.cpp)
        out.push_back(std::move(e));
    }
    return out;
}

GameListAction GameList_Draw(const std::vector<GameListEntry>& entries, int current, GameListView view,
                             const char* filter, float width, float height)
{
    GameListAction act;
    // the first frame (and after switching views): the cursor goes to the chosen game
    static GameListView lastView = (GameListView)-1;
    bool focusCurrent = lastView != view;
    lastView = view;
    // which entries the filter lets through
    std::vector<int> shown;
    for (int i = 0; i < (int)entries.size(); i++)
        if (ContainsNoCase(entries[i].title, filter) || ContainsNoCase(entries[i].id, filter)) shown.push_back(i);

    if (view == GameListView::List)
    {
        ImGuiTableFlags flags = ImGuiTableFlags_Sortable | ImGuiTableFlags_Resizable | ImGuiTableFlags_RowBg |
                                ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersOuter;
        if (!ImGui::BeginTable("games", 6, flags, ImVec2(width, height))) return act;
        ImGui::TableSetupScrollFreeze(0, 1);
        // the title takes what the fixed-width columns leave
        auto fixed = [](const char* widest) { return ImGui::CalcTextSize(widest).x + ImGui::GetStyle().CellPadding.x * 2; };
        const float iconSize = ImGui::GetFontSize() * 2.2f;
        ImGui::TableSetupColumn("##icon", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoSort, iconSize);
        ImGui::TableSetupColumn("Title", ImGuiTableColumnFlags_DefaultSort | ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Console", ImGuiTableColumnFlags_WidthFixed, fixed("Xbox 360 "));
        ImGui::TableSetupColumn("Region", ImGuiTableColumnFlags_WidthFixed, fixed("Project+ "));
        ImGui::TableSetupColumn("ID", ImGuiTableColumnFlags_WidthFixed, fixed("RSBEPP "));
        ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed, fixed("Rebuild needed "));
        ImGui::TableHeadersRow();
        // sort by the clicked column (ties: by title)
        if (ImGuiTableSortSpecs* specs = ImGui::TableGetSortSpecs(); specs && specs->SpecsCount)
        {
            const ImGuiTableColumnSortSpecs& s = specs->Specs[0];
            auto key = [&](const GameListEntry& e) -> const std::string& {
                switch (s.ColumnIndex)
                {
                case 2: return e.console;
                case 3: return e.region;
                case 4: return e.id;
                case 5: return e.status;
                default: return e.title;
                }
            };
            std::stable_sort(shown.begin(), shown.end(), [&](int a, int b) {
                int c = key(entries[a]).compare(key(entries[b]));
                if (!c) c = entries[a].title.compare(entries[b].title);
                return s.SortDirection == ImGuiSortDirection_Descending ? c > 0 : c < 0;
            });
        }
        for (int i : shown)
        {
            const GameListEntry& e = entries[i];
            ImGui::PushID(i);
            ImGui::TableNextRow(0, iconSize);
            ImGui::TableNextColumn();
            // the whole row is one selectable (from the icon column); double click plays
            float cellX = ImGui::GetCursorPosX();
            if (ImGui::Selectable("##row", i == current,
                                  ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick,
                                  ImVec2(0, iconSize)))
            {
                act.selected = i;
                if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) act.activated = i;
            }
            // the keyboard/controller cursor starts on the chosen game
            if (i == current && focusCurrent) ImGui::SetKeyboardFocusHere(-1);
            // moving onto a row with the keyboard or a controller shows that game
            if (ImGui::IsItemFocused() && i != current && act.selected < 0 && ImGui::GetIO().NavVisible) act.selected = i;
            ContextMenu(i, act);
            // the icon over the selectable's left end, then the title
            ImGui::SameLine(0, 0);
            ImGui::SetCursorPosX(cellX);
            ImVec2 picSize;
            if (ImTextureID tex = e.icon.empty() ? ImTextureID{} : UiImage_Get(e.icon, &picSize))
            {
                ImVec2 a, b;
                FitRect(ImGui::GetCursorScreenPos(), iconSize, picSize, a, b);
                ImGui::GetWindowDrawList()->AddImage(tex, a, b);
            }
            ImGui::Dummy(ImVec2(iconSize, iconSize));
            auto midText = [&](auto&& draw) {
                // text centred on the taller row
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (iconSize - ImGui::GetTextLineHeight()) * 0.5f);
                draw();
            };
            ImGui::TableNextColumn();
            midText([&] { ImGui::TextUnformatted(e.title.c_str()); });
            ImGui::TableNextColumn();
            midText([&] { ImGui::TextColored(ConsoleColor(e.console), "%s", e.console.c_str()); });
            ImGui::TableNextColumn();
            midText([&] { ImGui::TextUnformatted(e.region.c_str()); });
            ImGui::TableNextColumn();
            midText([&] { ImGui::TextDisabled("%s", e.id.c_str()); });
            ImGui::TableNextColumn();
            midText([&] { ImGui::TextColored(StatusColor(e), "%s", e.status.c_str()); });
            ImGui::PopID();
        }
        ImGui::EndTable();
        return act;
    }

    // grid: tiles sorted by title, as many per row as fit
    std::stable_sort(shown.begin(), shown.end(), [&](int a, int b) { return entries[a].title < entries[b].title; });
    ImGui::BeginChild("grid", ImVec2(width, height), ImGuiChildFlags_NavFlattened);
    const float fs = ImGui::GetFontSize();
    const ImVec2 tile(fs * 17, fs * 6.5f);
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    int perRow = std::max(1, (int)((ImGui::GetContentRegionAvail().x + spacing) / (tile.x + spacing)));
    for (int n = 0; n < (int)shown.size(); n++)
    {
        int i = shown[n];
        const GameListEntry& e = entries[i];
        ImGui::PushID(i);
        if (n % perRow) ImGui::SameLine();
        ImVec2 pos = ImGui::GetCursorScreenPos();
        if (ImGui::Selectable("##tile", i == current, ImGuiSelectableFlags_AllowDoubleClick, tile))
        {
            act.selected = i;
            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) act.activated = i;
        }
        if (i == current && focusCurrent) ImGui::SetKeyboardFocusHere(-1);
        if (ImGui::IsItemFocused() && i != current && act.selected < 0 && ImGui::GetIO().NavVisible) act.selected = i;
        ContextMenu(i, act);
        // the tile's text, drawn over the selectable: title (wrapped), then console and region
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRect(pos, ImVec2(pos.x + tile.x, pos.y + tile.y), ImGui::GetColorU32(ImGuiCol_Border), 4.0f);
        float pad = fs * 0.5f;
        float pic = tile.y - 2 * pad;   // the picture: a square on the left
        ImVec2 picSize;
        if (ImTextureID tex = e.icon.empty() ? ImTextureID{} : UiImage_Get(e.icon, &picSize))
        {
            ImVec2 a, b;
            FitRect(ImVec2(pos.x + pad, pos.y + pad), pic, picSize, a, b);
            dl->AddImage(tex, a, b);
        }
        else
            dl->AddRectFilled(ImVec2(pos.x + pad, pos.y + pad), ImVec2(pos.x + pad + pic, pos.y + pad + pic),
                              ImGui::GetColorU32(ImGuiCol_FrameBg), 4.0f);
        float tx = pos.x + 2 * pad + pic;
        dl->AddText(nullptr, 0, ImVec2(tx, pos.y + pad), ImGui::GetColorU32(ImGuiCol_Text), e.title.c_str(), nullptr,
                    pos.x + tile.x - pad - tx);
        dl->AddText(ImVec2(tx, pos.y + tile.y - fs * 2.6f), ImGui::GetColorU32(ConsoleColor(e.console)),
                    (e.console + "  " + e.region).c_str());
        dl->AddText(ImVec2(tx, pos.y + tile.y - fs * 1.4f), ImGui::GetColorU32(StatusColor(e)), e.status.c_str());
        ImGui::PopID();
    }
    if (shown.empty()) ImGui::TextDisabled("No games match.");
    ImGui::EndChild();
    return act;
}
