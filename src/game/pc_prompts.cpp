// The game's own button prompts. Its texts pass 0xE30B0 whole or, as the hints during play do, 0xE3180 in pieces, with the
// characters 0xAF to 0xB8 drawing pictures of the first Xbox's buttons: they become the characters of
// game/button_pictures.h, which draw the button or key in use now, and so do the buttons a text calls by name.
#include <algorithm>
#include <cstring>
#include <iterator>
#include <string>
#include <string_view>

#include "common/keyboard.h"
#include "game/button_pictures.h"
#include "game/pc_menu.h"
#include "kernel/kernel.h"
#include "xdk/hle.h"

namespace pcmenu {
namespace {

using namespace keyboard;
using buttons::Group;

// the control each picture stands for, from 0xAF: B X Y A L-trigger white R-trigger right-stick black left-stick
constexpr wchar_t kFirst = 0xAF;
constexpr Control kPictured[] = {B, X, Y, A, LTrig, White, RTrig, RThumb, Black, LThumb};

struct Named {
    std::u16string_view words;
    wchar_t (*picture)();
};
const Named kNamed[] = {
    {u"START button", [] { return buttons::ControlChar(keyboard::Start); }},
    {u"START", [] { return buttons::ControlChar(keyboard::Start); }},
    {u"D-pad", [] { return buttons::GroupChar(Group::Dpad); }},
    {u"right thumbstick", [] { return buttons::GroupChar(Group::RightStick); }},
    {u"left thumbstick", [] { return buttons::GroupChar(Group::LeftStick); }},
};
// said after a picture, wrong for a key and no loss for a button
constexpr std::u16string_view kAfter[] = {u" thumbstick", u" trigger"};
// one sentence of the Time Dilation screen on two lines: "... the directional", "pad while in Time Dilation ..."
constexpr std::u16string_view kDirectional = u"the directional", kPadWhile = u"pad while in Time Dilation";

// parts of the texts about the gun form that the move list shows in any form
constexpr std::u16string_view kGunTexts[] = {
    u"Gun Form.", u"Gun Form's", u"Gun Node", u"gun node", u"grenade", u"rapid fire", u"Absorb bullets", u"absorb bullets",
    u"acquired guns", u"Swings the gun", u"boomerang shot", u"in Morph Hold"};

bool Rewrite(std::u16string_view in, std::u16string& out) {
    bool changed = false, gun = false;
    for (std::u16string_view part : kGunTexts) gun |= in.find(part) != in.npos;
    if (in.starts_with(kPadWhile)) in.remove_prefix(4), changed = true;
    for (size_t i = 0; i < in.size() && i < 300;) {
        std::u16string_view rest = in.substr(i);
        wchar_t picture = 0;
        size_t taken = 1;
        if (rest[0] >= kFirst && rest[0] < kFirst + std::size(kPictured)) {
            Control control = kPictured[rest[0] - kFirst];
            picture = gun ? buttons::GunChar(control) : buttons::ControlChar(control);
            for (std::u16string_view word : kAfter)
                if (rest.substr(1).starts_with(word)) taken += word.size();
        } else if (rest == kDirectional) {
            out += u"the ";
            picture = buttons::GroupChar(Group::Dpad);
            taken = rest.size();
        } else {
            for (const Named& n : kNamed)
                if (!picture && rest.starts_with(n.words)) picture = n.picture(), taken = n.words.size();
        }
        out += picture ? char16_t(picture) : rest[0];
        changed |= picture != 0;
        i += taken;
    }
    return changed;
}

// the 16-bit string on the stack a text object is about to take in
void RewriteArgument(X86Context& ctx) {
    uint32_t arg = ctx.esp + 4, text = kernel::R32(arg);
    std::u16string out;
    if (g_own_text || !text || !buttons::Ready() || !Rewrite(static_cast<const char16_t*>(kernel::HostPtr(text)), out)) return;
    if (out.size() > 300) out.resize(300);
    // below the stack the function itself uses
    uint32_t copy = (ctx.esp - 0x400) & ~15u;
    std::memcpy(kernel::HostPtr(copy), out.c_str(), (out.size() + 1) * 2);
    kernel::W32(arg, copy);
}

}  // namespace
}  // namespace pcmenu

X86_EXTERN_FUNC(__imp__sub_000E30B0);
X86_EXTERN_FUNC(__imp__sub_000E3180);

X86_FUNC(sub_000E30B0) {  // thiscall: sets a text object's string
    pcmenu::RewriteArgument(ctx);
    __imp__sub_000E30B0(ctx, base);
}

X86_FUNC(sub_000E3180) {  // thiscall: puts a string behind the one a text object has
    pcmenu::RewriteArgument(ctx);
    __imp__sub_000E3180(ctx, base);
}
