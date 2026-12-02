// Parity gate driver (dev/PARITY_PLAN.md §0 and §4).
//
// For every source S in a corpus and every (optimization, debug) level:
//   B  = luauc(S, O, D)
//   S' = astra(B) with all metadata off (no header, comments, or locators)
//   B' = luauc(S', O, D)
//   pass iff Canonicalize(B) == Canonicalize(B'), byte for byte.
//
// The compiler is an external per-release executable (dev/tools/LuauCompile.cpp,
// built by BuildMatrix.ps1), so this tool needs no Luau sources and one build
// of it covers every release. It also checks that S' carries no comments
// (metadata) and records how often S' matches S modulo whitespace/comments.
//
//   astra-parity --compiler luauc.exe --corpus DIR --out DIR [--tag NAME]
//                [--levels O,D;O,D...] [--jobs N]
#include "Astra/Decompiler.hpp"
#include "Canon.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <mutex>
#include <sstream>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

namespace
{
std::string ReadFile(const fs::path &Path)
{
    std::ifstream In(Path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(In), {});
}

void WriteFile(const fs::path &Path, const std::string &Bytes)
{
    fs::create_directories(Path.parent_path());
    std::ofstream(Path, std::ios::binary) << Bytes;
}

// Runs the per-release compiler over a list of (input, output) pairs.
void CompileAll(const fs::path &Compiler, unsigned O, unsigned D, const std::vector<std::pair<fs::path, fs::path>> &Jobs,
                const fs::path &ListFile)
{
    {
        fs::create_directories(ListFile.parent_path());
        std::ofstream List(ListFile, std::ios::binary);
        for (const auto &[In, Out] : Jobs)
        {
            fs::create_directories(Out.parent_path());
            List << In.string() << '\t' << Out.string() << '\n';
        }
    }
    // cmd.exe strips one outer pair of quotes from the whole command line.
    std::string Command = "\"\"" + Compiler.string() + "\" " + std::to_string(O) + " " + std::to_string(D) + " \"" +
                          ListFile.string() + "\" > \"" + ListFile.string() + ".log\" 2>&1\"";
#ifndef _WIN32
    Command = Command.substr(1, Command.size() - 2);
#endif
    std::system(Command.c_str()); // per-file status is read from the outputs
}

// Lexes Luau just far enough to find comments outside string literals.
bool HasComment(const std::string &S)
{
    auto LongBracket = [&](std::size_t At, std::size_t &Level) -> bool
    {
        if (At >= S.size() || S[At] != '[')
            return false;
        std::size_t I = At + 1;
        Level = 0;
        while (I < S.size() && S[I] == '=')
            ++Level, ++I;
        return I < S.size() && S[I] == '[';
    };
    for (std::size_t I = 0; I < S.size(); ++I)
    {
        char C = S[I];
        std::size_t Level = 0;
        if (C == '-' && I + 1 < S.size() && S[I + 1] == '-')
            return true;
        if (C == '"' || C == '\'' || C == '`')
        {
            for (++I; I < S.size() && S[I] != C; ++I)
                if (S[I] == '\\')
                    ++I;
        }
        else if (LongBracket(I, Level))
        {
            std::string Close = "]" + std::string(Level, '=') + "]";
            auto End = S.find(Close, I + 2 + Level);
            I = End == std::string::npos ? S.size() : End + Close.size() - 1;
        }
    }
    return false;
}

// Source with comments removed and whitespace runs collapsed (text-parity metric).
std::string Normalize(const std::string &S)
{
    std::string Out;
    bool Space = false;
    for (std::size_t I = 0; I < S.size(); ++I)
    {
        char C = S[I];
        if (C == '-' && I + 1 < S.size() && S[I + 1] == '-')
        {
            if (I + 2 < S.size() && S[I + 2] == '[')
            {
                auto Level = S.find_first_not_of('=', I + 3);
                if (Level != std::string::npos && S[Level] == '[')
                {
                    std::string Close = "]" + std::string(Level - I - 3, '=') + "]";
                    auto End = S.find(Close, Level);
                    I = End == std::string::npos ? S.size() : End + Close.size() - 1;
                    Space = true;
                    continue;
                }
            }
            while (I < S.size() && S[I] != '\n')
                ++I;
            Space = true;
            continue;
        }
        if (C == ' ' || C == '\t' || C == '\r' || C == '\n')
        {
            Space = true;
            continue;
        }
        if (Space && !Out.empty())
            Out += ' ';
        Space = false;
        Out += C;
        if (C == '"' || C == '\'' || C == '`')
            for (++I; I < S.size(); ++I)
            {
                Out += S[I];
                if (S[I] == '\\' && I + 1 < S.size())
                    Out += S[++I];
                else if (S[I] == C)
                    break;
            }
    }
    return Out;
}

std::string JsonText(const std::string &Text)
{
    std::string Out = "\"";
    for (unsigned char C : Text)
    {
        if (C == '"' || C == '\\')
            Out += '\\', Out += char(C);
        else if (C < 32)
        {
            char Buffer[8];
            std::snprintf(Buffer, sizeof Buffer, "\\u%04x", C);
            Out += Buffer;
        }
        else
            Out += char(C);
    }
    return Out + "\"";
}

struct Outcome
{
    std::string File, Status, Detail;
    bool Metadata = false, TextEqual = false;
};
} // namespace

int main(int Argc, char **Argv)
{
    fs::path Compiler, Corpus, Out;
    std::string Tag = "unknown";
    std::vector<std::pair<unsigned, unsigned>> Levels;
    unsigned Workers = std::max(1u, std::thread::hardware_concurrency());
    for (int I = 1; I < Argc; ++I)
    {
        std::string Arg = Argv[I];
        auto Value = [&]() -> std::string
        {
            if (I + 1 >= Argc)
                throw std::runtime_error("missing value for " + Arg);
            return Argv[++I];
        };
        if (Arg == "--compiler")
            Compiler = Value();
        else if (Arg == "--corpus")
            Corpus = Value();
        else if (Arg == "--out")
            Out = Value();
        else if (Arg == "--tag")
            Tag = Value();
        else if (Arg == "--jobs")
            Workers = std::max(1, std::atoi(Value().c_str()));
        else if (Arg == "--levels")
        {
            std::stringstream List(Value());
            std::string Pair;
            while (std::getline(List, Pair, ';'))
                if (Pair.size() == 3 && Pair[1] == ',')
                    Levels.emplace_back(unsigned(Pair[0] - '0'), unsigned(Pair[2] - '0'));
        }
        else
        {
            std::fprintf(stderr, "unknown argument %s\n", Arg.c_str());
            return 2;
        }
    }
    if (Compiler.empty() || Corpus.empty() || Out.empty())
    {
        std::fprintf(stderr, "usage: astra-parity --compiler luauc.exe --corpus DIR --out DIR [--tag NAME] [--levels O,D;...] [--jobs N]\n");
        return 2;
    }
    if (Levels.empty())
        for (unsigned O = 0; O <= 2; ++O)
            for (unsigned D = 0; D <= 2; ++D)
                Levels.emplace_back(O, D);

    std::vector<fs::path> Sources;
    for (const auto &Entry : fs::recursive_directory_iterator(Corpus))
        if (Entry.is_regular_file() && (Entry.path().extension() == ".luau" || Entry.path().extension() == ".lua"))
            Sources.push_back(Entry.path());
    std::sort(Sources.begin(), Sources.end());
    fs::create_directories(Out);

    std::ofstream Failures(Out / "failures.tsv", std::ios::binary);
    Failures << "level\tfile\tstatus\tdetail\n";
    std::ostringstream Json;
    Json << "{\"tag\":" << JsonText(Tag) << ",\"files\":" << Sources.size() << ",\"levels\":[";
    std::size_t Gate = 0, Compared = 0;
    for (std::size_t L = 0; L < Levels.size(); ++L)
    {
        auto [O, D] = Levels[L];
        auto Dir = Out / ("O" + std::to_string(O) + "D" + std::to_string(D));
        std::vector<std::pair<fs::path, fs::path>> Jobs;
        auto Relative = [&](const fs::path &Source) { return fs::relative(Source, Corpus); };
        for (const auto &Source : Sources)
            Jobs.emplace_back(fs::absolute(Source), fs::absolute(Dir / "original" / Relative(Source)).replace_extension(".luac"));
        CompileAll(Compiler, O, D, Jobs, fs::absolute(Dir / "original.list"));

        Astra::Options Settings;
        Astra::ApplyOption(Settings, "parity", "true");
        Settings.Naming = Astra::VariableNaming::Debug;
        Settings.Casing = Astra::VariableCase::Preserve;
        Settings.AllowFallback = false;

        std::vector<Outcome> Results(Sources.size());
        std::vector<char> Decompiled(Sources.size(), 0);
        std::atomic<std::size_t> Next{0};
        auto Work = [&]()
        {
            for (std::size_t I; (I = Next++) < Sources.size();)
            {
                auto &R = Results[I];
                R.File = Relative(Sources[I]).generic_string();
                auto Bytes = ReadFile(Jobs[I].second);
                if (Bytes.empty() || Bytes[0] == 0)
                {
                    R.Status = "not-compilable";
                    R.Detail = Bytes.size() > 1 ? Bytes.substr(1, 200) : "no output";
                    continue;
                }
                try
                {
                    auto Result = Astra::Decompile(Bytes, Settings);
                    R.Metadata = HasComment(Result.Source);
                    R.TextEqual = Normalize(Result.Source) == Normalize(ReadFile(Sources[I]));
                    WriteFile(fs::absolute(Dir / "decompiled" / Relative(Sources[I])).replace_extension(".luau"), Result.Source);
                    Decompiled[I] = 1;
                }
                catch (const std::exception &Error)
                {
                    R.Status = "decompile-error";
                    R.Detail = Error.what();
                }
            }
        };
        std::vector<std::thread> Pool;
        for (unsigned W = 0; W < Workers; ++W)
            Pool.emplace_back(Work);
        for (auto &T : Pool)
            T.join();

        std::vector<std::pair<fs::path, fs::path>> Second;
        std::vector<std::size_t> SecondIndex;
        for (std::size_t I = 0; I < Sources.size(); ++I)
            if (Decompiled[I])
            {
                auto Decoded = fs::absolute(Dir / "decompiled" / Relative(Sources[I])).replace_extension(".luau");
                Second.emplace_back(Decoded, fs::absolute(Dir / "recompiled" / Relative(Sources[I])).replace_extension(".luac"));
                SecondIndex.push_back(I);
            }
        CompileAll(Compiler, O, D, Second, fs::absolute(Dir / "recompiled.list"));

        std::map<std::string, std::size_t> Counts;
        std::size_t MetadataHits = 0, TextHits = 0;
        for (std::size_t K = 0; K < Second.size(); ++K)
        {
            auto &R = Results[SecondIndex[K]];
            auto Original = ReadFile(Jobs[SecondIndex[K]].second), Recompiled = ReadFile(Second[K].second);
            if (Recompiled.empty() || Recompiled[0] == 0)
            {
                R.Status = "recompile-error";
                R.Detail = Recompiled.size() > 1 ? Recompiled.substr(1, 200) : "no output";
                continue;
            }
            try
            {
                auto A = AstraParity::Canonicalize(Original), B = AstraParity::Canonicalize(Recompiled);
                auto Difference = AstraParity::FirstDifference(A, B);
                bool Same = A.Bytes() == B.Bytes();
                if (Same != Difference.empty())
                    throw std::runtime_error("canon comparison is inconsistent");
                R.Status = Same ? "pass" : "mismatch";
                R.Detail = Difference;
            }
            catch (const std::exception &Error)
            {
                R.Status = "canon-error";
                R.Detail = Error.what();
            }
        }
        for (const auto &R : Results)
        {
            ++Counts[R.Status];
            if (R.Status == "pass" || R.Status == "mismatch")
            {
                MetadataHits += R.Metadata;
                TextHits += R.TextEqual;
            }
            if (R.Status != "pass" || R.Metadata)
                Failures << "O" << O << "D" << D << '\t' << R.File << '\t' << R.Status << (R.Metadata ? "+metadata" : "") << '\t'
                         << R.Detail << '\n';
        }
        Gate += Counts["pass"];
        Compared += Counts["pass"] + Counts["mismatch"] + Counts["decompile-error"] + Counts["recompile-error"] + Counts["canon-error"];
        Json << (L ? "," : "") << "{\"o\":" << O << ",\"d\":" << D;
        for (const auto &[Status, Count] : Counts)
            Json << "," << JsonText(Status) << ":" << Count;
        Json << ",\"metadata\":" << MetadataHits << ",\"text_equal\":" << TextHits << "}";
        std::printf("%s O%uD%u pass=%zu mismatch=%zu decompile-error=%zu recompile-error=%zu not-compilable=%zu metadata=%zu text=%zu\n",
                    Tag.c_str(), O, D, Counts["pass"], Counts["mismatch"], Counts["decompile-error"], Counts["recompile-error"],
                    Counts["not-compilable"], MetadataHits, TextHits);
        std::fflush(stdout);
    }
    Json << "],\"gate_pass\":" << Gate << ",\"gate_total\":" << Compared << "}\n";
    WriteFile(Out / "summary.json", Json.str());
    return Gate == Compared ? 0 : 1;
}
