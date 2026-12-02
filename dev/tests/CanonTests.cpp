// Unit tests for the parity gate's canonical form (dev/tools/Canon.hpp):
// it must ignore exactly line information, and detect any other change.
#include "Canon.hpp"
#include "Astra/Decompiler.hpp"
#include "Luau/Compiler.h"

#include <iostream>
#include <string>

namespace
{
int Failures = 0;
void Check(bool Condition, const std::string &Message)
{
    if (!Condition)
    {
        ++Failures;
        std::cerr << "FAIL " << Message << '\n';
    }
}

std::string Compile(const std::string &Source, int O, int D)
{
    Luau::CompileOptions Options;
    Options.optimizationLevel = O;
    Options.debugLevel = D;
    return Luau::compile(Source, Options);
}
} // namespace

int main()
{
    using namespace AstraParity;
    const std::string Tight = "local t = {}\nfor i = 1, 3 do t[i] = i * 2 end\nlocal function f(a) return a .. 'x' end\nreturn f(#t)";
    const std::string Loose = "local t = {}\n\n\nfor i = 1, 3 do\n  t[i] = i * 2\nend\n\nlocal function f(a)\n  return a .. 'x'\nend\n\nreturn f(#t)";
    for (int O = 0; O <= 2; ++O)
        for (int D = 0; D <= 2; ++D)
        {
            auto Level = " O" + std::to_string(O) + "D" + std::to_string(D);
            auto A = Compile(Tight, O, D), B = Compile(Loose, O, D);
            Check(Canonicalize(A).Bytes() == Canonicalize(A).Bytes(), "canon is deterministic" + Level);
            // Layout only moves line numbers; canon must not see it.
            auto CA = Canonicalize(A), CB = Canonicalize(B);
            Check(CA.Bytes() == CB.Bytes() && FirstDifference(CA, CB).empty(), "line layout is excluded" + Level);
            if (D >= 1)
                Check(A != B, "fixture really differs in line info" + Level);

            // One flipped bit in an instruction word must be caught and located.
            auto Code = CA.Functions.back().Code;
            auto Flipped = A;
            auto At = Flipped.find(Code);
            Check(At != std::string::npos, "code located in blob" + Level);
            if (At != std::string::npos)
            {
                Flipped[At + 9] ^= 1; // third word, operand byte
                auto CF = Canonicalize(Flipped);
                auto Difference = FirstDifference(CA, CF);
                Check(CA.Bytes() != CF.Bytes(), "flipped code bit is detected" + Level);
                Check(Difference.find("code word 2") != std::string::npos, "difference is located: " + Difference + Level);
            }

            // A different constant, a different local name (D2), and a different upvalue capture are all caught.
            auto K = Canonicalize(Compile("local t = {}\nfor i = 1, 3 do t[i] = i * 3 end\nlocal function f(a) return a .. 'x' end\nreturn f(#t)", O, D));
            Check(CA.Bytes() != K.Bytes(), "constant change is detected" + Level);
            if (D == 2)
            {
                auto N = Canonicalize(Compile("local u = {}\nfor i = 1, 3 do u[i] = i * 2 end\nlocal function f(a) return a .. 'x' end\nreturn f(#u)", O, D));
                Check(CA.Bytes() != N.Bytes(), "local name change is detected at D2" + Level);
            }
            auto Ref = Canonicalize(Compile("local n = 0\nlocal function f() n += 1 end\nf()\nreturn n", O, D));
            auto Val = Canonicalize(Compile("local n = 0\nlocal function f() return n + 1 end\nf()\nreturn n", O, D));
            Check(Ref.Bytes() != Val.Bytes(), "capture kind change is detected" + Level);
        }
    // Parity mode fixtures: each construct must survive decompile + recompile
    // byte for byte (canonical form) at the levels listed.
    struct Fixture
    {
        const char *Name, *Source;
        std::vector<std::pair<int, int>> Levels;
    };
    const Fixture Fixtures[] = {
        // Debug locals with one start pc form one declaration; the conflict temporary is a multiple assignment.
        {"swap", "local x, y = 1, 2\nx, y = y, x\nprint(x, y)", {{0, 2}, {1, 2}, {2, 2}}},
        // Reassignments in a nested block are not declarations: merging them into
        // `x, y = y + 1, x` would read the old x and change behavior.
        {"dependent writes", "local x, y = ...\nif x then\n    x = y + 1\n    y = x\nend\nprint(x, y)", {{0, 2}, {1, 2}, {2, 2}}},
        // Integer keys stored with SETTABLEN stay explicit instead of becoming a SETLIST array.
        {"explicit keys", "local u = {[1] = \"x\", [2] = \"y\"}\nprint(u)", {{0, 0}, {1, 0}, {1, 2}, {2, 2}}},
        // A closure installed in a global keeps its temporary register.
        {"global function", "function add(a, b) return a + b end\nprint(add(1, 2))", {{0, 0}, {1, 0}, {1, 1}, {2, 0}, {2, 1}}},
    };
    for (const auto &F : Fixtures)
        for (auto [O, D] : F.Levels)
        {
            auto Level = std::string(" ") + F.Name + " O" + std::to_string(O) + "D" + std::to_string(D);
            auto Original = Compile(F.Source, O, D);
            Astra::Options Settings;
            Astra::ApplyOption(Settings, "parity", "true");
            auto Output = Astra::Decompile(Original, Settings);
            Check(Output.Source.find("--") == std::string::npos, "parity output has no comments" + Level);
            auto Recompiled = Compile(Output.Source, O, D);
            auto A = Canonicalize(Original), B = Canonicalize(Recompiled);
            Check(A.Bytes() == B.Bytes(), "parity round trip: " + FirstDifference(A, B) + Level + "\n" + Output.Source);
        }
    std::cout << (Failures ? "" : "ok ") << Failures << " failures\n";
    return Failures ? 1 : 0;
}
