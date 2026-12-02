// WebAssembly entry points for the website's in-browser decompiler.
// Options arrive as a plain object of strings and go through Astra::ApplyOption,
// so the page accepts exactly the keys documented in docs/OPTIONS.md.
#include "Astra/Decompiler.hpp"

#include <chrono>
#include <emscripten/bind.h>
#include <emscripten/val.h>
#include <string>

using emscripten::val;

namespace
{
Astra::Options Settings(const val &Options)
{
    Astra::Options S;
    auto Keys = val::global("Object").call<val>("keys", Options);
    for (unsigned I = 0, N = Keys["length"].as<unsigned>(); I < N; ++I)
    {
        auto Key = Keys[I].as<std::string>();
        Astra::ApplyOption(S, Key, Options[Key].as<std::string>());
    }
    return S;
}

val Failure(const std::string &Message)
{
    val Out = val::object();
    Out.set("ok", false);
    Out.set("error", Message);
    return Out;
}

val Decompile(const std::string &Bytes, const val &Options)
{
    try
    {
        auto Start = std::chrono::steady_clock::now();
        auto Result = Astra::Decompile(Bytes, Settings(Options));
        val Out = val::object();
        Out.set("ok", true);
        Out.set("source", Result.Source);
        Out.set("bytecodeVersion", Result.BytecodeVersion);
        Out.set("functions", unsigned(Result.FunctionCount));
        Out.set("encoding", std::string(Result.Encoding == Astra::OpcodeEncoding::Roblox ? "Roblox" : "plain"));
        Out.set("milliseconds", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - Start).count());
        return Out;
    }
    catch (const std::exception &Error)
    {
        return Failure(Error.what());
    }
}

val Disassemble(const std::string &Bytes, const val &Options)
{
    try
    {
        val Out = val::object();
        Out.set("ok", true);
        Out.set("source", Astra::Disassemble(Bytes, Settings(Options)));
        return Out;
    }
    catch (const std::exception &Error)
    {
        return Failure(Error.what());
    }
}
} // namespace

EMSCRIPTEN_BINDINGS(Astra)
{
    emscripten::function("decompile", &Decompile);
    emscripten::function("disassemble", &Disassemble);
}
