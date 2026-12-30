#include "ui/widgets.h"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>

#include "common/button_art.h"

namespace ae::ui {

namespace {
bool g_focus = false;
constexpr float kTextWidth = 700;  // a comfortable line, and the settings' width
}  // namespace

Theme& GetTheme() {
    static Theme t;
    return t;
}

float Px(float at96) { return std::round(at96 * GetTheme().scale); }

namespace {
constexpr struct {
    uint32_t picture;
    const wchar_t* label;
} kHintArt[] = {{buttonart::XboxA, L""}, {buttonart::XboxB, L""}, {buttonart::XboxLB, L""}, {buttonart::XboxRB, L""},
                {buttonart::PsCross, L""}, {buttonart::PsCircle, L""}, {buttonart::PsL1, L""}, {buttonart::PsR1, L""}, {buttonart::Dpad, L""},
                {buttonart::Keys, L"\x01\x02\x03\x04"}, {buttonart::Key, L"Enter"}, {buttonart::Key, L"Esc"}, {buttonart::Key, L"Ctrl"},
                {buttonart::Key, L"PgUp"}, {buttonart::Key, L"PgDn"}};
static_assert(std::size(kHintArt) == size_t(Hint::Count));

void Put(ImDrawList* list, const Art& a, ImVec2 at, ImVec2 size, ImVec2 uv0, ImVec2 uv1, const ImVec4& tint) {
    if (a.w > 0) list->AddImage(a.id, at, {at.x + size.x, at.y + size.y}, uv0, uv1, ImGui::GetColorU32(tint));
}
void Put(ImDrawList* list, const Art& a, ImVec2 at, ImVec2 size, const ImVec4& tint) { Put(list, a, at, size, a.uv0, a.uv1, tint); }
}  // namespace

float HintShape(Hint h) { return buttonart::Shape(kHintArt[size_t(h)].picture, kHintArt[size_t(h)].label); }

std::vector<uint32_t> HintPicture(Hint h, int width, int height) {
    std::vector<uint32_t> px = buttonart::Draw(kHintArt[size_t(h)].picture, uint32_t(width), uint32_t(height), kHintArt[size_t(h)].label);
    for (uint32_t& c : px) c = (c & 0xFF00FF00) | (c >> 16 & 255) | (c & 255) << 16;
    return px;
}

void Backdrop(ImVec2 at, ImVec2 size, float banner) {
    ImDrawList* list = ImGui::GetWindowDrawList();
    const Theme& t = GetTheme();
    const ImVec2 end{at.x + size.x, at.y + size.y};
    float now = t.moving ? float(std::fmod(ImGui::GetTime(), 20000.0)) : 0;
    // before the game is found: its colours alone
    auto shade = [](float r, float g, float b, float a) { return ImGui::GetColorU32(ImVec4(r, g, b, a)); };
    list->AddRectFilledMultiColor(at, end, shade(0.62f, 0.20f, 0.02f, 1), shade(0.80f, 0.33f, 0.03f, 1), shade(0.20f, 0.06f, 0.02f, 1), shade(0.30f, 0.09f, 0.02f, 1));
    // two pictures of fire drift over each other, stretched until they are soft, as in the title menu
    float wide = 0.8f, high = wide * size.y / std::max(size.x, 1.0f);
    ImVec2 uv{0.1f + now * 0.006f, 0.12f + 0.08f * std::sin(now * 0.05f)};
    Put(list, t.back, at, size, uv, {uv.x + wide, uv.y + high}, {1, 0.92f, 0.85f, 1});
    uv = {0.3f - now * 0.009f, 0.35f + 0.06f * std::cos(now * 0.07f)};
    Put(list, t.flames, at, size, uv, {uv.x + wide * 0.6f, uv.y + high * 0.45f}, {0.90f, 0.50f, 0.32f, 0.40f});
    ImU32 clear = shade(0.08f, 0.02f, 0.01f, 0.10f), dark = shade(0.08f, 0.02f, 0.01f, 0.40f);
    list->AddRectFilledMultiColor(at, end, clear, clear, dark, dark);
    // the name on its light, the outlined letters sliding behind it
    list->PushClipRect(at, {end.x, at.y + banner}, true);
    list->AddRectFilledMultiColor({at.x, at.y + banner * 0.18f}, {end.x, at.y + banner * 0.5f}, shade(0.16f, 0.04f, 0.02f, 0), shade(0.16f, 0.04f, 0.02f, 0),
                                  shade(0.16f, 0.04f, 0.02f, 0.7f), shade(0.16f, 0.04f, 0.02f, 0.7f));
    list->AddRectFilledMultiColor({at.x, at.y + banner * 0.5f}, {end.x, at.y + banner * 0.82f}, shade(0.16f, 0.04f, 0.02f, 0.7f),
                                  shade(0.16f, 0.04f, 0.02f, 0.7f), shade(0.16f, 0.04f, 0.02f, 0), shade(0.16f, 0.04f, 0.02f, 0));
    if (t.name.w > 0) {
        float h = banner * 0.62f, w = h * t.name.w / t.name.h, middle = at.y + banner * 0.5f;
        float oh = banner * 1.7f, ow = oh * (t.outline.w > 0 ? t.outline.w / t.outline.h : 1), slide = std::fmod(now * Px(9) + ow * 0.35f, ow);
        for (float x = at.x - slide; x < end.x; x += ow) Put(list, t.outline, {x, middle - oh * 0.5f}, {ow, oh}, {1, 0.85f, 0.6f, 0.75f});
        Put(list, t.streak, {at.x - size.x * 0.05f, middle - h * 0.75f}, {size.x * 1.1f, h * 1.5f}, {1, 0.78f, 0.60f, 0.85f});
        list->AddRectFilled({at.x, middle - Px(1)}, {end.x, middle}, shade(1, 0.85f, 0.4f, 0.55f));
        Put(list, t.name, {at.x + (size.x - w) * 0.5f, middle - h * 0.5f}, {w, h}, color::kName);
    } else {
        if (t.title) ImGui::PushFont(t.title);
        ImVec2 w = ImGui::CalcTextSize("Alter Echo");
        ShadowText(list, {at.x + (size.x - w.x) * 0.5f, at.y + (banner - w.y) * 0.5f}, color::kName, "Alter Echo");
        if (t.title) ImGui::PopFont();
    }
    list->PopClipRect();
}

void ShadowText(ImDrawList* list, ImVec2 at, const ImVec4& color, const char* text) {
    float off = std::max(1.0f, std::round(ImGui::GetFontSize() * 0.07f));
    const char* end = ImGui::FindRenderedTextEnd(text);
    list->AddText({at.x + off, at.y + off}, ImGui::GetColorU32(ImVec4(0.05f, 0.01f, 0.01f, 0.75f)), text, end);
    list->AddText(at, ImGui::GetColorU32(color), text, end);
}

ImVec4 Pulse() {
    if (!GetTheme().moving) return color::kBright;
    float k = float(std::abs(std::cos(ImGui::GetTime() * 3.5)));
    auto mix = [&](float a, float b) { return b + (a - b) * k; };
    const ImVec4 &p = color::kBright, &q = color::kAccentHover;
    return {mix(p.x, q.x), mix(p.y, q.y), mix(p.z, q.z), 1};
}

void Chosen() {
    if (GetTheme().sound) GetTheme().sound(true);
}

void DrawHint(std::initializer_list<Hint> buttons, const char* text) {
    if (GetTheme().control) ImGui::PushFont(GetTheme().control);
    ImDrawList* list = ImGui::GetWindowDrawList();
    ImVec2 at = ImGui::GetCursorScreenPos();
    float line = ImGui::GetTextLineHeight(), x = at.x;
    for (Hint b : buttons) {
        const Art& a = GetTheme().hints[size_t(b)];
        Put(list, a, {x, std::round(at.y + (line - a.h) * 0.5f)}, {a.w, a.h}, {1, 1, 1, 1});
        x += a.w + Px(3);
    }
    x += Px(4);
    ShadowText(list, {x, at.y}, color::kText, text);
    ImGui::Dummy({x - at.x + ImGui::CalcTextSize(text).x + Px(20), line});
    ImGui::SameLine(0, 0);
    if (GetTheme().control) ImGui::PopFont();
}

void ApplyStyle(float scale) {
    GetTheme().scale = scale;
    ImGuiStyle s;
    s.WindowPadding = {8, 8};  // of the open lists; the pages set their own
    s.FramePadding = {12, 7};
    s.ItemSpacing = {10, 8};
    s.ItemInnerSpacing = {8, 6};
    s.ScrollbarSize = 14;
    s.GrabMinSize = 18;
    s.WindowBorderSize = 0;
    s.ChildBorderSize = 0;
    s.PopupBorderSize = 1;
    s.FrameRounding = 3;
    s.PopupRounding = 3;
    s.GrabRounding = 3;
    s.ScrollbarRounding = 4;
    s.DisabledAlpha = 0.5f;
    s.ScaleAllSizes(scale);
    ImVec4* c = s.Colors;
    c[ImGuiCol_Text] = color::kText;
    c[ImGuiCol_TextDisabled] = color::kMuted;
    c[ImGuiCol_WindowBg] = {0, 0, 0, 0};  // Backdrop draws it
    c[ImGuiCol_ChildBg] = {0, 0, 0, 0};
    c[ImGuiCol_PopupBg] = {0.115f, 0.045f, 0.150f, 1.0f};
    c[ImGuiCol_Border] = color::kLine;
    c[ImGuiCol_FrameBg] = color::kField;
    c[ImGuiCol_FrameBgHovered] = color::kFieldHover;
    c[ImGuiCol_FrameBgActive] = color::kFieldHover;
    c[ImGuiCol_Button] = color::kField;
    c[ImGuiCol_ButtonHovered] = color::kFieldHover;
    c[ImGuiCol_ButtonActive] = color::kLine;
    c[ImGuiCol_Header] = color::kField;
    c[ImGuiCol_HeaderHovered] = color::kFieldHover;
    c[ImGuiCol_HeaderActive] = color::kLine;
    c[ImGuiCol_CheckMark] = color::kAccent;
    c[ImGuiCol_SliderGrab] = color::kAccent;
    c[ImGuiCol_SliderGrabActive] = color::kAccentHover;
    c[ImGuiCol_PlotHistogram] = color::kAccent;
    c[ImGuiCol_Separator] = color::kLine;
    c[ImGuiCol_NavHighlight] = color::kAccent;
    c[ImGuiCol_ScrollbarBg] = {0, 0, 0, 0};
    c[ImGuiCol_ScrollbarGrab] = color::kLine;
    c[ImGuiCol_ScrollbarGrabHovered] = color::kMuted;
    c[ImGuiCol_ScrollbarGrabActive] = color::kMuted;
    c[ImGuiCol_TextSelectedBg] = {1.0f, 0.660f, 0.200f, 0.35f};
    c[ImGuiCol_ModalWindowDimBg] = {0, 0, 0, 0.6f};
    ImGui::GetStyle() = s;
}

void AskFocus() { g_focus = true; }
bool FocusAsked() { return g_focus; }

void TakeFocus() {
    if (!g_focus || (ImGui::GetItemFlags() & ImGuiItemFlags_Disabled)) return;
    g_focus = false;
    ImGui::FocusItem();
    // shown, so Enter works at once; a mouse user does not see the frame
    ImGuiContext& g = *ImGui::GetCurrentContext();
    if (g.NavInputSource != ImGuiInputSource_Mouse) g.NavDisableHighlight = false;
}

void Gap(float at96) { ImGui::Dummy({0, Px(at96)}); }

namespace {

void Wrapped(const std::string& text, const ImVec4& color) {
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + std::min(Px(kTextWidth), ImGui::GetContentRegionAvail().x));
    ImGui::TextUnformatted(text.c_str(), text.c_str() + text.size());
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
}

}  // namespace

void Title(const char* text) {
    if (GetTheme().title) ImGui::PushFont(GetTheme().title);
    ShadowText(ImGui::GetWindowDrawList(), ImGui::GetCursorScreenPos(), color::kText, text);
    ImGui::Dummy(ImGui::CalcTextSize(text));
    if (GetTheme().title) ImGui::PopFont();
    Gap(6);
}

void Heading(const char* text) {
    Gap(12);
    if (GetTheme().menu) ImGui::PushFont(GetTheme().menu);
    ShadowText(ImGui::GetWindowDrawList(), ImGui::GetCursorScreenPos(), color::kAccent, text);
    ImGui::Dummy(ImGui::CalcTextSize(text));
    if (GetTheme().menu) ImGui::PopFont();
}

void Body(const std::string& text, const ImVec4& color) { Wrapped(text, color); }

void Muted(const std::string& text) {
    if (GetTheme().small_) ImGui::PushFont(GetTheme().small_);
    Wrapped(text, color::kMuted);
    if (GetTheme().small_) ImGui::PopFont();
}

bool Button(const char* label, bool enabled) {
    ImGui::BeginDisabled(!enabled);
    bool own = GetTheme().control && ImGui::GetFont() != GetTheme().menu;
    if (own) ImGui::PushFont(GetTheme().control);
    bool hit = ImGui::Button(label);
    if (own) ImGui::PopFont();
    if (hit) Chosen();
    TakeFocus();
    ImGui::EndDisabled();
    return hit;
}

bool PrimaryButton(const char* label, bool enabled) {
    ImGui::PushStyleColor(ImGuiCol_Button, color::kAccent);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, color::kAccentHover);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, color::kAccentHover);
    ImGui::PushStyleColor(ImGuiCol_Text, color::kInk);
    // the focus frame has to show against the button's own colour
    ImGui::PushStyleColor(ImGuiCol_NavHighlight, color::kText);
    if (GetTheme().menu) ImGui::PushFont(GetTheme().menu);
    bool hit = Button(label, enabled);
    if (GetTheme().menu) ImGui::PopFont();
    ImGui::PopStyleColor(5);
    return hit;
}

namespace {
float g_row_top = 0, g_row_left = 0;
float Control() { return Px(290); }
float RowWidth() { return std::min(Px(kTextWidth), ImGui::GetContentRegionAvail().x); }
float g_row_width = 0;
ImGuiID g_row_selected = 0;
}  // namespace

void BeginRow(const char* label) {
    ImGui::PushID(label);
    g_row_top = ImGui::GetCursorPosY();
    g_row_left = ImGui::GetCursorPosX();
    g_row_width = RowWidth();
    // the control's own focus is only known once it is drawn: the last frame's tells which row is the selected one
    ImGuiID row = ImGui::GetID("row");
    if (GetTheme().menu) ImGui::PushFont(GetTheme().menu);
    ImVec2 at = ImGui::GetCursorScreenPos();
    ShadowText(ImGui::GetWindowDrawList(), {at.x, at.y + ImGui::GetStyle().FramePadding.y}, g_row_selected == row ? Pulse() : color::kIdle, label);
    if (GetTheme().menu) ImGui::PopFont();
    if (GetTheme().control) ImGui::PushFont(GetTheme().control);
    ImGui::SetCursorPos({g_row_left + g_row_width - Control(), g_row_top});
    ImGui::SetNextItemWidth(Control());
}

void EndRow(const char* help) {
    TakeFocus();
    if (GetTheme().control) ImGui::PopFont();
    ImGuiID row = ImGui::GetID("row");
    const ImGuiContext& g = *ImGui::GetCurrentContext();
    if ((ImGui::IsItemFocused() && !g.NavDisableHighlight) || ImGui::IsItemHovered()) g_row_selected = row;
    else if (g_row_selected == row) g_row_selected = 0;
    ImGui::SetCursorPosX(g_row_left);
    if (help && *help) {
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() - ImGui::GetStyle().ItemSpacing.y * 0.6f);
        if (GetTheme().small_) ImGui::PushFont(GetTheme().small_);
        ImGui::PushStyleColor(ImGuiCol_Text, color::kMuted);
        ImGui::PushTextWrapPos(g_row_left + g_row_width - Control() - Px(20));
        ImGui::TextUnformatted(help);
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
        if (GetTheme().small_) ImGui::PopFont();
    }
    Gap(4);
    ImGui::PopID();
}

bool ListItem(const char* label, bool chosen, bool enabled) {
    bool hit = ImGui::Selectable(label, chosen, enabled ? 0 : ImGuiSelectableFlags_Disabled);
    if (chosen) ImGui::SetItemDefaultFocus();
    if (hit) Chosen();
    return hit;
}

bool ToggleRow(const char* label, const char* help, bool& on) {
    BeginRow(label);
    // both choices stand beside each other, as in the game's options
    ImVec2 at = ImGui::GetCursorScreenPos(), size{Px(130), ImGui::GetFrameHeight()};
    bool hit = ImGui::InvisibleButton("###v", size);
    if (hit) on = !on, Chosen();
    ImDrawList* list = ImGui::GetWindowDrawList();
    ImRect box(at, {at.x + size.x, at.y + size.y});
    if (ImGui::IsItemHovered()) list->AddRectFilled(box.Min, box.Max, ImGui::GetColorU32(color::kField), ImGui::GetStyle().FrameRounding);
    ImGui::RenderNavHighlight(box, ImGui::GetItemID());
    float y = at.y + ImGui::GetStyle().FramePadding.y;
    ImVec4 off_color = color::kIdle;
    off_color.w = 0.55f;
    for (bool choice : {true, false}) {
        float x = at.x + (choice ? Px(12) : Px(68));
        const char* word = choice ? "On" : "Off";
        ShadowText(list, {x, y}, on == choice ? color::kText : off_color, word);
        float w = ImGui::CalcTextSize(word).x;
        if (on == choice) list->AddRectFilled({x, at.y + size.y - Px(5)}, {x + w, at.y + size.y - Px(3)}, ImGui::GetColorU32(color::kAccent));
    }
    EndRow(help);
    return hit;
}

bool Slider(int& value, int least, int most, float width) {
    const Theme& t = GetTheme();
    bool art = t.bar.w > 0 && t.knob.w > 0;
    for (ImGuiCol c : {ImGuiCol_FrameBg, ImGuiCol_FrameBgHovered, ImGuiCol_FrameBgActive, ImGuiCol_SliderGrab, ImGuiCol_SliderGrabActive})
        ImGui::PushStyleColor(c, art ? ImVec4(0, 0, 0, 0) : ImGui::GetStyleColorVec4(c));
    ImGui::SetNextItemWidth(width);
    bool moved = ImGui::SliderInt("##v", &value, least, most, "", ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_NoInput);
    ImGui::PopStyleColor(5);
    if (art) {
        ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        float h = b.y - a.y, half = ImGui::GetStyle().GrabMinSize * 0.5f + 2, part = float(value - least) / float(std::max(most - least, 1));
        float x = a.x + half + (b.x - a.x - 2 * half) * part;  // where ImGui has its own
        ImDrawList* list = ImGui::GetWindowDrawList();
        Put(list, t.bar, {a.x + half, a.y}, {b.x - a.x - 2 * half, h}, {1, 1, 1, 1});
        Put(list, t.knob, {x - h * 0.5f, a.y}, {h, h}, {1, 1, 1, 1});
    }
    return moved;
}

void Bar(float fraction, const std::string& text) {
    if (fraction < 0) fraction = -float(ImGui::GetTime());  // a moving bar
    ImGui::ProgressBar(fraction, {std::min(Px(kTextWidth), ImGui::GetContentRegionAvail().x), Px(10)}, "");
    if (!text.empty()) Muted(text);
}

}  // namespace ae::ui
