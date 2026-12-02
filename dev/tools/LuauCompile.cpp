// Per-release Luau compiler driver for the build matrix (dev/tools/BuildMatrix.ps1).
//
// Built once per Luau tag from that tag's Ast/Compiler sources only, so it
// relies on nothing but `Luau::compile(source, options)` and the
// optimizationLevel/debugLevel fields, which every release since 0.501 has.
//
//   luauc <optimization 0-2> <debug 0-2> <list-file>
//
// Each line of <list-file> is "<input>\t<output>". Every input is compiled and
// the serialized result (or Luau's 0-prefixed error blob) is written to its
// output. One line per input goes to stdout: "ok <output>" or "error <output>".
#include "Luau/Compiler.h"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

int main(int Argc, char **Argv)
{
    if (Argc != 4)
    {
        std::fprintf(stderr, "usage: luauc <O> <D> <list-file>\n");
        return 2;
    }
    Luau::CompileOptions Options;
    Options.optimizationLevel = std::atoi(Argv[1]);
    Options.debugLevel = std::atoi(Argv[2]);
    std::ifstream List(Argv[3], std::ios::binary);
    if (!List)
    {
        std::fprintf(stderr, "cannot open %s\n", Argv[3]);
        return 2;
    }
    int Failures = 0;
    std::string Line;
    while (std::getline(List, Line))
    {
        if (!Line.empty() && Line.back() == '\r')
            Line.pop_back();
        auto Tab = Line.find('\t');
        if (Tab == std::string::npos)
            continue;
        std::string Input = Line.substr(0, Tab), Output = Line.substr(Tab + 1);
        std::ifstream In(Input, std::ios::binary);
        std::string Source((std::istreambuf_iterator<char>(In)), {});
        std::string Bytes;
        try
        {
            Bytes = Luau::compile(Source, Options);
        }
        catch (const std::exception &Error)
        {
            Bytes = std::string(1, '\0') + "exception: " + Error.what();
        }
        std::ofstream(Output, std::ios::binary) << Bytes;
        bool Ok = !Bytes.empty() && Bytes[0] != 0;
        Failures += !Ok;
        std::printf("%s %s\n", Ok ? "ok" : "error", Output.c_str());
    }
    return Failures ? 1 : 0;
}
