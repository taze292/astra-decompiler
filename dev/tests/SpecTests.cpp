// Checks src/bytecode/Spec.hpp against the opcode layout of every Luau release
// (dev/tests/LuauLayouts.inc, generated from dev/luau-versions.json). Needs no
// Luau checkout, so it runs in every build.
//
// For each release layout and opcode slot, one of these must hold:
//   - the slot is a deprecated placeholder (LOP_DEP_*), never emitted;
//   - the slot holds an operation removed in bytecode v3 and the release could
//     only emit v1-v3 bytecode; the reader translates it (LegacyOpcode);
//   - the slot is NEWCLASS at 89 in 0.732-0.734 (Options::LegacyClassOpcodes);
//   - Spec.hpp gives the slot the same name, the same AUX length, and the same
//     jump/fastcall classification as that release.
// Constants must keep their tag numbers, except that 0.748 renamed INTEGER.
#include "Bytecode.hpp"

#include <algorithm>
#include <iostream>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace
{
using Names = std::optional<std::vector<std::string>>;
struct Layout
{
    const char *Id, *First, *Last;
    unsigned MaxBytecode;
    Names Opcodes, Constants, Aux, JumpD, FastCall;
};

const Layout Layouts[] = {
#include "LuauLayouts.inc"
};

int Failures = 0;
void Fail(const Layout &L, const std::string &Message)
{
    ++Failures;
    std::cerr << "FAIL " << L.Id << " (" << L.First << ".." << L.Last << "): " << Message << '\n';
}

bool Contains(const Names &List, const std::string &Name)
{
    return List && std::find(List->begin(), List->end(), Name) != List->end();
}
} // namespace

int main()
{
    using namespace Astra;
    std::set<std::string> Legacy = {"LOP_FORGLOOP_INEXT", "LOP_FORGLOOP_NEXT", "LOP_JUMPIFEQK", "LOP_JUMPIFNOTEQK"};
    unsigned Checked = 0;
    for (const auto &L : Layouts)
    {
        if (!L.Opcodes || L.Opcodes->size() > LOP__COUNT)
        {
            Fail(L, "opcode list missing or longer than Spec.hpp");
            continue;
        }
        for (unsigned Slot = 0; Slot < L.Opcodes->size(); ++Slot)
        {
            const auto &Name = (*L.Opcodes)[Slot];
            ++Checked;
            if (Name.rfind("LOP_DEP_", 0) == 0)
                continue;
            if (Legacy.count(Name))
            {
                bool Translated = (Slot == LEGACY_FORGLOOP_INEXT && Name == "LOP_FORGLOOP_INEXT") ||
                                  (Slot == LEGACY_FORGLOOP_NEXT && Name == "LOP_FORGLOOP_NEXT") ||
                                  (Slot == LEGACY_JUMPIFEQK && Name == "LOP_JUMPIFEQK") ||
                                  (Slot == LEGACY_JUMPIFNOTEQK && Name == "LOP_JUMPIFNOTEQK");
                if (!Translated || L.MaxBytecode > 3)
                    Fail(L, Name + " at slot " + std::to_string(Slot) + " is not covered by the v1/v2 translation");
                continue;
            }
            if (Slot == LEGACY_NEWCLASS && Name == "LOP_NEWCLASS")
            {
                if (std::string(L.First) != "0.732")
                    Fail(L, "NEWCLASS at slot 89 outside 0.732-0.734");
                continue;
            }
            auto Op = LuauOpcode(Slot);
            auto Ours = "LOP_" + OpcodeName(Op);
            if (Ours != Name)
            {
                Fail(L, "slot " + std::to_string(Slot) + " is " + Name + " but Spec.hpp has " + Ours);
                continue;
            }
            if (L.Aux && (Spec::OpLength(Op) == 2) != Contains(L.Aux, Name))
                Fail(L, Name + " AUX length differs");
            if (L.JumpD && Spec::IsJumpD(Op) != Contains(L.JumpD, Name))
                Fail(L, Name + " jump classification differs");
            if (L.FastCall && Spec::IsFastCall(Op) != Contains(L.FastCall, Name))
                Fail(L, Name + " fastcall classification differs");
        }
        if (L.Constants)
        {
            static const char *Ours[] = {"LBC_CONSTANT_NIL",    "LBC_CONSTANT_BOOLEAN", "LBC_CONSTANT_NUMBER",
                                         "LBC_CONSTANT_STRING", "LBC_CONSTANT_IMPORT",  "LBC_CONSTANT_TABLE",
                                         "LBC_CONSTANT_CLOSURE", "LBC_CONSTANT_VECTOR", "LBC_CONSTANT_TABLE_WITH_CONSTANTS",
                                         "LBC_CONSTANT_INTEGER", "LBC_CONSTANT_CLASS_SHAPE", "LBC_CONSTANT_VECTORD"};
            for (unsigned Tag = 0; Tag < L.Constants->size(); ++Tag)
            {
                auto Name = (*L.Constants)[Tag];
                if (Name == "LBC_CONSTANT_INTEGER_DEPRECATED")
                    Name = "LBC_CONSTANT_INTEGER";
                if (Tag >= LBC_CONSTANT__COUNT || Name != Ours[Tag])
                    Fail(L, "constant tag " + std::to_string(Tag) + " is " + Name);
            }
        }
    }
    std::cout << (Failures ? "" : "ok ") << std::size(Layouts) << " layouts, " << Checked << " opcode slots, " << Failures
              << " failures\n";
    return Failures ? 1 : 0;
}
