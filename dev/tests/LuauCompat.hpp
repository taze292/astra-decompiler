#pragma once
// Bridges Luau API differences between releases for the compiler/VM tests.
// cmake/Tests.cmake probes the configured checkout and defines:
//   ASTRA_LUAU_HAS_BYTECODE_ENCODER     Luau::BytecodeEncoder exists (removed in 0.747)
//   ASTRA_LUAU_HAS_CALL_FEEDBACK_FLAG   FFlag::LuauEmitCallFeedback exists (always on from 0.748)

#include "Astra/Decompiler.hpp"
#include "Bytecode.hpp"
#include "Luau/Common.h"
#include "Luau/Compiler.h"

#include <cstring>
#include <string>

#if ASTRA_LUAU_HAS_CALL_FEEDBACK_FLAG
LUAU_FASTFLAG(LuauEmitCallFeedback)
#endif

namespace AstraTest
{
// Enables call-feedback emission for the current scope where the release still gates it.
class CallFeedbackScope
{
  public:
    CallFeedbackScope()
    {
#if ASTRA_LUAU_HAS_CALL_FEEDBACK_FLAG
        Saved = FFlag::LuauEmitCallFeedback.value;
        FFlag::LuauEmitCallFeedback.value = true;
#endif
    }
    ~CallFeedbackScope()
    {
#if ASTRA_LUAU_HAS_CALL_FEEDBACK_FLAG
        FFlag::LuauEmitCallFeedback.value = Saved;
#endif
    }
    CallFeedbackScope(const CallFeedbackScope &) = delete;
    CallFeedbackScope &operator=(const CallFeedbackScope &) = delete;

  private:
    [[maybe_unused]] bool Saved = false;
};

// Applies Roblox's opcode encoding (opcode * 227 mod 256) to every instruction
// and CAPTURE word of plain serialized bytecode, leaving AUX words untouched.
// This is what Luau::BytecodeEncoder did before 0.747 removed it.
inline std::string RobloxEncode(std::string Bytes)
{
    Astra::Options Plain;
    Plain.Encoding = Astra::OpcodeEncoding::Plain;
    auto C = Astra::ReadBytecode(Bytes, Plain);
    auto Encode = [&](const Astra::Prototype &P, unsigned Pc)
    {
        auto &Byte = Bytes[P.CodeOffset + std::size_t(Pc) * 4];
        Byte = char((unsigned(static_cast<unsigned char>(Byte)) * 227) & 255);
    };
    for (const auto &P : C.Prototypes)
        for (const auto &I : P.Instructions)
        {
            Encode(P, I.Pc);
            for (unsigned K = 0; K < I.Captures.size(); ++K)
                Encode(P, I.Next - unsigned(I.Captures.size()) + K);
        }
    return Bytes;
}

inline std::string CompileRoblox(const std::string &Source, const Luau::CompileOptions &Options)
{
    return RobloxEncode(Luau::compile(Source, Options));
}
} // namespace AstraTest
