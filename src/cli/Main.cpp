#include "Astra/Decompiler.hpp"
#include "BatchFiles.hpp"
#include "Tray.hpp"
#include "WebSocketServer.hpp"
#include <charconv>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <set>

#ifndef ASTRA_VERSION
#define ASTRA_VERSION "dev"
#endif

namespace
{
constexpr const char *HelpText =
    "Astra Luau decompiler " ASTRA_VERSION "\n"
    "Usage: astra INPUT.luac [-o OUTPUT.luau] [options]\n"
    "       astra --serve [--port N] [--no-tray] [--own-window]\n"
    "       astra --batch --output-dir DIR INPUT... [--jobs N]\n\n"
    "  --serve                      Start the local WebSocket bridge (Windows)\n"
    "  --port N                     Bridge port (default: 8877)\n"
    "  --no-tray                    Bridge: no notification-area icon or minimize-to-tray\n"
    "  --own-window                 Bridge: if this console cannot hide to the tray (Windows\n"
    "                               Terminal), reopen in a classic console window that can\n"
    "  --encoding auto|plain|roblox   Decode opcode bytes (default: auto)\n"
    "  --disassemble                Print bytecode instructions\n"
    "  --state-machine              Opt into forced diagnostic state-machine output\n"
    "  --indent N                   Spaces per indentation level (1..16)\n"
    "  --no-metadata                Omit header, all comments, and locators (parity output)\n"
    "  --parity                     Recompilable output for byte parity (implies --no-metadata)\n"
    "  --no-header                  Omit generator header\n"
    "  --no-lines                   Omit function line comments\n"
    "  --no-filtergc                Omit inline function lookup expressions\n"
    "  --filter-line Line|StartLine  Select the executor's filtergc line field\n"
    "  --module-path EXPR           Module Instance expression for require lookups\n"
    "  --no-upvalues                Omit capture comments\n"
    "  --casing pascal|camel|snake|preserve\n"
    "  --naming inferred|debug|generic\n"
    "  --no-gc-locators             Omit filtergc lookups only\n"
    "  --no-require-locators        Omit require lookups only\n"
    "  --no-type-names              Use ValueN for anonymous locals\n"
    "  --no-preserve-function-names Apply casing to function bindings too\n"
    "  --no-method-syntax           Keep explicit self parameters\n"
    "  --no-native-captures         Use reference boxes for all mutable captures\n"
    "  --no-infer-members           Disable property-name hints\n"
    "  --no-infer-calls             Disable constructor/service/result hints\n"
    "  --local-prefix NAME          Anonymous local prefix (default Value)\n"
    "  --argument-prefix NAME       Parameter prefix (default Argument)\n"
    "  --compact-upvalues true      Use one-line capture comments (default: multiline)\n"
    "  --no-upvalue-indexes         Hide capture indexes in either comment style\n"
    "  --no-group-spacing           Omit statement-group blank lines\n"
    "  --compact-arrays true        Shorten safe sequential array prefixes (default true)\n"
    "  --vector-constructor PATH    Spell constant vectors (default Vector3.new)\n"
    "  --use-tabs true              Indent with tabs instead of spaces\n"
    "  --blank-lines-between-groups N  Group spacing (0..3; default 1)\n"
    "  --space-inside-table-braces true  Pad inline table braces (default true)\n"
    "  --optimization-passes N      Simplification passes (0..8; default 5)\n"
    "  --fallback true              Permit diagnostic state-machine output (default false)\n"
    "  --no-fallback                Reject state-machine output (default)\n"
    "  --max-input-bytes N          Input cap (1..268435456)\n"
    "  --max-output-bytes N         Source cap (1..268435456)\n"
    "  --max-analysis-cells N       Per-function analysis cap (1..64000000)\n"
    "  --max-analysis-work N        Per-request graph/dataflow work cap (default 32000000;\n"
    "                               very large modules may need up to 256000000)\n"
    "  --max-nesting N              Closure nesting cap (1..128)\n"
    "  --stats                      Print stage timings and counts to stderr\n"
    "  --batch --output-dir DIR      Decompile multiple files in input order\n"
    "  --jobs N                     Batch workers (0=auto, 1..32; default 1)\n"
    "  --overwrite                  Allow replacing existing batch outputs\n"
    "  --version                    Print the version and exit\n"
    "Boolean options also accept --KEY true|false. See docs/OPTIONS.md.\n";

// Option names accepted as `--no-NAME`, which sets the decompiler option NAME to false.
const std::set<std::string, std::less<>> NegatableOptions = {
    "header",           "lines",           "upvalues",      "locators",        "gc-locators",
    "require-locators", "type-names",      "preserve-function-names",          "fallback",
    "state-machine",    "method-syntax",   "native-captures", "infer-members", "infer-calls",
    "compact-upvalues", "upvalue-indexes", "group-spacing", "compact-arrays",  "use-tabs",
    "space-inside-table-braces",           "metadata",      "legacy-class-opcodes", "preserve-registers"};

enum class Mode
{
    Decompile,
    Disassemble,
    Serve,
    Batch,
    Help,
    Version
};

struct CommandLine
{
    Mode Action = Mode::Decompile;
    Astra::Options Settings;
    std::vector<std::string> Inputs;
    std::string Output;
    std::string OutputDirectory;
    unsigned Jobs = 1;
    unsigned Port = 8877;
    bool Overwrite = false;
    bool Stats = false;
    bool Tray = true;
    bool OwnWindow = false;
    // Every argument except --own-window, for reopening in a classic console.
    std::vector<std::string> Forwarded;
    // Mode-specific flags seen, so conflicting combinations can be reported.
    bool Disassemble = false, Serve = false, Batch = false;
};

unsigned ParseUnsigned(std::string_view Text, unsigned Minimum, unsigned Maximum, const char *What)
{
    unsigned Value = 0;
    auto [End, Failure] = std::from_chars(Text.data(), Text.data() + Text.size(), Value);
    if (Failure != std::errc{} || End != Text.data() + Text.size() || Value < Minimum || Value > Maximum)
        throw Astra::Error(std::string(What) + " must be " + std::to_string(Minimum) + ".." + std::to_string(Maximum));
    return Value;
}

CommandLine Parse(int Argc, char **Argv)
{
    CommandLine Command;
    auto &Settings = Command.Settings;
    for (int I = 1; I < Argc; ++I)
        if (std::string_view(Argv[I]) != "--own-window")
            Command.Forwarded.push_back(Argv[I]);
    for (int I = 1; I < Argc; ++I)
    {
        std::string Arg = Argv[I];
        auto Value = [&]() -> std::string
        {
            if (++I == Argc)
                throw Astra::Error("Missing value for " + Arg);
            return Argv[I];
        };
        if (Arg == "--help" || Arg == "-h")
            Command.Action = Mode::Help;
        else if (Arg == "--version" || Arg == "-v")
            Command.Action = Mode::Version;
        else if (Arg == "-o" || Arg == "--output")
            Command.Output = Value();
        else if (Arg == "--batch")
            Command.Batch = true;
        else if (Arg == "--overwrite")
            Command.Overwrite = true;
        else if (Arg == "--output-dir")
            Command.OutputDirectory = Value();
        else if (Arg == "--jobs")
            Command.Jobs = ParseUnsigned(Value(), 0, 32, "Jobs");
        else if (Arg == "--parity")
            Astra::ApplyOption(Settings, "parity", "true");
        else if (Arg == "--disassemble")
            Command.Disassemble = true;
        else if (Arg == "--serve")
            Command.Serve = true;
        else if (Arg == "--port")
            Command.Port = ParseUnsigned(Value(), 1, 65535, "Port");
        else if (Arg == "--no-tray")
            Command.Tray = false;
        else if (Arg == "--own-window")
        {
            Command.OwnWindow = true;
            continue;
        }
        else if (Arg == "--stats")
            Command.Stats = true;
        else if (Arg == "--no-filtergc")
            Settings.IncludeFunctionLocators = false;
        else if (Arg == "--state-machine")
        {
            // Bare flag forces the state machine; `--state-machine true|false` is the ordinary option.
            if (I + 1 < Argc && (std::string_view(Argv[I + 1]) == "true" || std::string_view(Argv[I + 1]) == "false"))
                Astra::ApplyOption(Settings, "state-machine", Value());
            else
                Settings.ForceStateMachine = true;
            if (Settings.ForceStateMachine)
                Settings.AllowFallback = true;
        }
        else if (Arg.starts_with("--no-"))
        {
            auto Key = Arg.substr(5);
            if (!NegatableOptions.contains(Key))
                throw Astra::Error("Unknown flag " + Arg + "; see --help");
            Astra::ApplyOption(Settings, Key, "false");
        }
        else if (Arg.starts_with("--"))
        {
            // Validate the name before consuming a value, so a typo is reported as such.
            auto Key = Astra::CanonicalOptionKey(std::string_view(Arg).substr(2));
            Astra::ApplyOption(Settings, Key, Value());
        }
        else if (Arg.starts_with('-'))
            throw Astra::Error("Unknown option " + Arg + "; see --help");
        else
            Command.Inputs.push_back(Arg);
    }
    if (Command.Action == Mode::Help || Command.Action == Mode::Version)
        return Command;
    Astra::ValidateOptions(Settings);

    if (Command.Batch)
    {
        if (Command.Serve || Command.Disassemble || Command.Stats || !Command.Output.empty())
            throw Astra::Error("--batch cannot be combined with --serve, --disassemble, --stats, or -o");
        Command.Action = Mode::Batch;
        return Command;
    }
    if (!Command.OutputDirectory.empty() || Command.Overwrite || Command.Jobs != 1)
        throw Astra::Error("--output-dir, --overwrite, and --jobs require --batch");
    if (Command.Inputs.size() > 1)
        throw Astra::Error("Multiple inputs require --batch");
    if (Command.Serve)
    {
        if (!Command.Inputs.empty() || !Command.Output.empty() || Command.Disassemble || Command.Stats)
            throw Astra::Error("--serve cannot be combined with file input/output, --disassemble, or --stats");
        Command.Action = Mode::Serve;
        return Command;
    }
    if (!Command.Tray || Command.OwnWindow)
        throw Astra::Error("--no-tray and --own-window only apply to --serve");
    if (Command.Inputs.empty())
        throw Astra::Error("Usage: astra INPUT.luac [-o OUTPUT.luau]; see --help");
    Command.Action = Command.Disassemble ? Mode::Disassemble : Mode::Decompile;
    return Command;
}

std::string ReadInput(const std::string &Path, std::size_t Limit)
{
    std::error_code Failure;
    auto Size = std::filesystem::file_size(Path, Failure);
    if (Failure)
        throw Astra::Error("Cannot open input: " + Path);
    if (Size > Limit)
        throw Astra::Error("Input is " + std::to_string(Size) + " bytes, over the " + std::to_string(Limit) +
                           "-byte limit; raise it with --max-input-bytes");
    std::ifstream File(Path, std::ios::binary);
    if (!File)
        throw Astra::Error("Cannot open input: " + Path);
    return std::string((std::istreambuf_iterator<char>(File)), {});
}

void WriteOutput(const CommandLine &Command, const std::string &Source)
{
    if (Command.Output.empty())
    {
        std::cout << Source;
        return;
    }
    std::error_code Ignored;
    if (std::filesystem::equivalent(Command.Inputs.front(), Command.Output, Ignored))
        throw Astra::Error("Input and output must be different files");
    std::ofstream Out(Command.Output, std::ios::binary);
    if (!Out || !Out.write(Source.data(), std::streamsize(Source.size())))
        throw Astra::Error("Cannot write output: " + Command.Output);
}

int DecompileOne(const CommandLine &Command)
{
    auto Bytes = ReadInput(Command.Inputs.front(), Command.Settings.MaxInputBytes);
    if (Command.Action == Mode::Disassemble)
    {
        WriteOutput(Command, Astra::Disassemble(Bytes, Command.Settings));
        return 0;
    }
    auto Result = Astra::Decompile(Bytes, Command.Settings);
    if (Command.Stats)
        std::cerr << "astra: decode_ms=" << Result.Stats.DecodeMilliseconds << " reconstruct_ms=" << Result.Stats.ReconstructionMilliseconds
                  << " finalize_ms=" << Result.Stats.FinalizationMilliseconds << " instructions=" << Result.Stats.InstructionCount
                  << " symbols=" << Result.Stats.SymbolCount << " analysis_work=" << Result.Stats.AnalysisWork
                  << " fallbacks=" << Result.StateMachineFunctions << '\n';
    for (const auto &Diagnostic : Result.Diagnostics)
        std::cerr << "astra: " << Diagnostic << '\n';
    WriteOutput(Command, Result.Source);
    return 0;
}
} // namespace

int main(int Argc, char **Argv)
{
    try
    {
        auto Command = Parse(Argc, Argv);
        switch (Command.Action)
        {
        case Mode::Help:
            std::cout << HelpText;
            return 0;
        case Mode::Version:
            std::cout << "astra " ASTRA_VERSION "\n";
            return 0;
        case Mode::Batch:
            return Astra::DecompileFiles(Command.Inputs, Command.OutputDirectory, Command.Settings, Command.Jobs, Command.Overwrite);
        case Mode::Serve:
        {
            // Windows Terminal windows cannot be hidden by the program inside them.
            // Hand the server to a classic console window, which can minimize to the tray.
            if (Command.OwnWindow && Command.Tray && !Astra::ConsoleCanHide() && !Astra::InClassicConsoleCopy() &&
                Astra::OpenInClassicConsole(Command.Forwarded))
            {
                std::cout << "Astra opened in its own window, which can minimize to the notification area.\n";
                return 0;
            }
            std::optional<Astra::TrayIcon> Tray;
            if (Command.Tray)
                Tray.emplace("Astra bridge - ws://127.0.0.1:" + std::to_string(Command.Port) + "/decompile");
            return Astra::ServeWebSocket(Command.Port, Command.Settings, Tray ? Tray->Hint() : std::string());
        }
        case Mode::Decompile:
        case Mode::Disassemble:
            return DecompileOne(Command);
        }
        return 1;
    }
    catch (const std::exception &Error)
    {
        std::cerr << "astra: " << Error.what() << '\n';
        // A window opened by --own-window closes with the process; keep the error readable.
        if (Astra::InClassicConsoleCopy())
        {
            std::cerr << "Press Enter to close this window.";
            std::cin.get();
        }
        return 1;
    }
}
