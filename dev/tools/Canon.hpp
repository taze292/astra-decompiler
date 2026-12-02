#pragma once
// Canonical form of serialized Luau bytecode for the parity gate (dev/PARITY_PLAN.md §0).
//
// Canon keeps every byte of the chunk except two things compilation cannot
// preserve through a source round trip:
//   1. line information (Proto::linedefined, lineinfo, abslineinfo), and
//   2. the order of the string table. Strings are only ever referenced by
//      index, so each reference is replaced by the string's text; a pure
//      renumbering of the table then compares equal, while any difference in
//      which strings are referenced, or where, does not.
// Everything else (instruction words, constants and their order, prototype
// headers and tree, capture words, type info, debug locals and upvalue names,
// feedback vectors, inline cost) is copied verbatim.
//
// This parser is deliberately independent of Astra's reader so that the
// system under test is not its own oracle. It follows VM/src/lvmload.cpp for
// bytecode versions 1-14 and 100, type versions 1-3.
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace AstraParity
{
struct CanonFunction
{
    std::string Header;    // maxstack, params, upvalues, vararg, flags
    std::string Types;     // type info blob (v4+)
    std::string Code;      // instruction words, byte for byte
    std::string Constants; // tags and payloads, strings resolved to text
    std::string Children;  // child prototype ids
    std::string Name;      // debug name text (empty when absent)
    std::string Debug;     // locals (name, start, end, register) and upvalue names
    std::string Extra;     // feedback vector (v11+) and inline cost (v12+)
};

struct Canon
{
    unsigned Version = 0, Types = 0, Main = 0;
    std::string UserdataTypes;
    std::vector<CanonFunction> Functions;

    std::string Bytes() const
    {
        std::string Out;
        auto Field = [&](const std::string &Value)
        {
            auto Size = std::uint32_t(Value.size());
            Out.append(reinterpret_cast<const char *>(&Size), 4);
            Out += Value;
        };
        Out += char(Version);
        Out += char(Types);
        Field(UserdataTypes);
        Field(std::to_string(Functions.size()));
        for (const auto &F : Functions)
            for (const auto *Part : {&F.Header, &F.Types, &F.Code, &F.Constants, &F.Children, &F.Name, &F.Debug, &F.Extra})
                Field(*Part);
        Field(std::to_string(Main));
        return Out;
    }
};

class CanonError : public std::runtime_error
{
  public:
    using std::runtime_error::runtime_error;
};

namespace Detail
{
class Cursor
{
  public:
    explicit Cursor(std::string_view Bytes) : Data(Bytes) {}
    std::string_view Data;
    std::size_t Offset = 0;

    std::string_view Take(std::size_t Count)
    {
        if (Count > Data.size() - Offset)
            throw CanonError("truncated at byte " + std::to_string(Offset));
        auto Result = Data.substr(Offset, Count);
        Offset += Count;
        return Result;
    }
    std::uint8_t Byte()
    {
        return std::uint8_t(Take(1)[0]);
    }
    std::uint64_t Var()
    {
        std::uint64_t Value = 0;
        for (unsigned Shift = 0; Shift < 64; Shift += 7)
        {
            auto B = Byte();
            Value |= std::uint64_t(B & 127) << Shift;
            if (!(B & 128))
                return Value;
        }
        throw CanonError("unterminated varint at byte " + std::to_string(Offset));
    }
};

inline void PutVar(std::string &Out, std::uint64_t Value)
{
    do
    {
        auto B = std::uint8_t(Value & 127);
        Value >>= 7;
        Out += char(B | (Value ? 128 : 0));
    } while (Value);
}

inline void PutText(std::string &Out, std::string_view Text)
{
    PutVar(Out, Text.size());
    Out += Text;
}
} // namespace Detail

inline Canon Canonicalize(std::string_view Blob)
{
    using namespace Detail;
    Cursor R(Blob);
    Canon C;
    C.Version = R.Byte();
    if (C.Version == 0)
        throw CanonError("compile error: " + std::string(Blob.substr(1)));
    if (C.Version > 14 && C.Version != 100)
        throw CanonError("unsupported bytecode version " + std::to_string(C.Version));
    if (C.Version >= 4)
        C.Types = R.Byte();

    std::vector<std::string_view> Strings;
    auto StringCount = R.Var();
    for (std::uint64_t I = 0; I < StringCount; ++I)
        Strings.push_back(R.Take(std::size_t(R.Var())));
    // A reference is 1-based; 0 means "no string".
    auto Ref = [&](std::string &Out)
    {
        auto Id = R.Var();
        if (Id > Strings.size())
            throw CanonError("string reference out of range");
        Out += Id ? '\1' : '\0';
        if (Id)
            PutText(Out, Strings[std::size_t(Id - 1)]);
    };

    if (C.Types == 3)
        for (auto Index = R.Byte(); Index != 0; Index = R.Byte())
        {
            C.UserdataTypes += char(Index);
            Ref(C.UserdataTypes);
        }

    auto ProtoCount = R.Var();
    for (std::uint64_t Id = 0; Id < ProtoCount; ++Id)
    {
        CanonFunction F;
        std::size_t End = 0;
        if (C.Version >= 12)
        {
            auto Size = R.Var();
            End = R.Offset + std::size_t(Size);
        }
        F.Header = std::string(R.Take(4));
        auto Upvalues = std::uint8_t(F.Header[2]);
        std::uint8_t Flags = 0;
        if (C.Version >= 4)
        {
            Flags = R.Byte();
            F.Header += char(Flags);
            auto TypeSize = R.Var();
            F.Types = std::string(R.Take(std::size_t(TypeSize)));
        }
        auto CodeCount = R.Var();
        F.Code = std::string(R.Take(std::size_t(CodeCount) * 4));

        auto ConstantCount = R.Var();
        PutVar(F.Constants, ConstantCount);
        for (std::uint64_t K = 0; K < ConstantCount; ++K)
        {
            auto Tag = R.Byte();
            F.Constants += char(Tag);
            switch (Tag)
            {
            case 0: // nil
                break;
            case 1: // boolean
                F.Constants += char(R.Byte());
                break;
            case 2: // number
                F.Constants += R.Take(8);
                break;
            case 3: // string
                Ref(F.Constants);
                break;
            case 4: // import (constant indices, not string ids)
                F.Constants += R.Take(4);
                break;
            case 5: // table
            {
                auto Keys = R.Var();
                PutVar(F.Constants, Keys);
                for (std::uint64_t J = 0; J < Keys; ++J)
                    PutVar(F.Constants, R.Var());
                break;
            }
            case 6: // closure
                PutVar(F.Constants, R.Var());
                break;
            case 7: // vector (float x4)
                F.Constants += R.Take(16);
                break;
            case 8: // table with constants
            {
                auto Keys = R.Var();
                PutVar(F.Constants, Keys);
                for (std::uint64_t J = 0; J < Keys; ++J)
                {
                    PutVar(F.Constants, R.Var());
                    F.Constants += R.Take(4);
                }
                break;
            }
            case 9: // integer (v8 era)
                F.Constants += char(R.Byte());
                PutVar(F.Constants, R.Var());
                break;
            case 10: // class shape
            {
                PutVar(F.Constants, R.Var());
                auto PrivateFields = R.Byte(), PrivateMethods = R.Byte();
                auto Properties = R.Var(), Methods = R.Var();
                F.Constants += char(PrivateFields);
                F.Constants += char(PrivateMethods);
                PutVar(F.Constants, Properties);
                PutVar(F.Constants, Methods);
                auto Members = Properties + Methods;
                if (PrivateFields + PrivateMethods > Members)
                    throw CanonError("invalid class shape");
                for (std::uint64_t J = 0; J < Members - PrivateFields - PrivateMethods; ++J)
                    PutVar(F.Constants, R.Var());
                break;
            }
            case 11: // vector (double x4)
                F.Constants += R.Take(32);
                break;
            default:
                throw CanonError("unknown constant tag " + std::to_string(Tag));
            }
        }

        auto ChildCount = R.Var();
        PutVar(F.Children, ChildCount);
        for (std::uint64_t J = 0; J < ChildCount; ++J)
            PutVar(F.Children, R.Var());

        if (C.Version >= 2)
            R.Var(); // linedefined: excluded
        Ref(F.Name);

        if (R.Byte()) // line info: excluded
        {
            auto Gap = R.Byte();
            if (Gap > 31)
                throw CanonError("invalid line gap");
            R.Take(std::size_t(CodeCount));
            auto Intervals = CodeCount ? ((CodeCount - 1) >> Gap) + 1 : 0;
            R.Take(std::size_t(Intervals) * 4);
        }

        F.Debug += char(R.Byte());
        if (F.Debug.back())
        {
            auto Locals = R.Var();
            PutVar(F.Debug, Locals);
            for (std::uint64_t J = 0; J < Locals; ++J)
            {
                Ref(F.Debug);
                PutVar(F.Debug, R.Var());
                PutVar(F.Debug, R.Var());
                F.Debug += char(R.Byte());
            }
            auto Names = R.Var();
            if (Names != Upvalues)
                throw CanonError("upvalue name count mismatch");
            PutVar(F.Debug, Names);
            for (std::uint64_t J = 0; J < Names; ++J)
                Ref(F.Debug);
        }

        if (C.Version >= 11)
        {
            auto Slots = R.Var();
            PutVar(F.Extra, Slots);
            for (std::uint64_t J = 0; J < Slots; ++J)
            {
                F.Extra += char(R.Byte());
                PutVar(F.Extra, R.Var());
            }
        }
        if (C.Version >= 12)
        {
            if (Flags & (1 << 3)) // LPF_INLINABLE
                PutVar(F.Extra, R.Var());
            if (R.Offset != End)
                throw CanonError("prototype size mismatch");
        }
        C.Functions.push_back(std::move(F));
    }
    C.Main = unsigned(R.Var());
    if (R.Offset != Blob.size())
        throw CanonError("trailing data");
    return C;
}

// First difference between two canonical chunks, or empty when they match.
inline std::string FirstDifference(const Canon &A, const Canon &B)
{
    if (A.Version != B.Version || A.Types != B.Types)
        return "version " + std::to_string(A.Version) + "/" + std::to_string(A.Types) + " vs " + std::to_string(B.Version) + "/" +
               std::to_string(B.Types);
    if (A.UserdataTypes != B.UserdataTypes)
        return "userdata type names";
    if (A.Functions.size() != B.Functions.size())
        return "function count " + std::to_string(A.Functions.size()) + " vs " + std::to_string(B.Functions.size());
    static const char *Names[] = {"header", "types", "code", "constants", "children", "name", "debug", "feedback/cost"};
    for (std::size_t Id = 0; Id < A.Functions.size(); ++Id)
    {
        const auto &X = A.Functions[Id], &Y = B.Functions[Id];
        const std::string *Left[] = {&X.Header, &X.Types, &X.Code, &X.Constants, &X.Children, &X.Name, &X.Debug, &X.Extra};
        const std::string *Right[] = {&Y.Header, &Y.Types, &Y.Code, &Y.Constants, &Y.Children, &Y.Name, &Y.Debug, &Y.Extra};
        for (unsigned Part = 0; Part < 8; ++Part)
        {
            if (*Left[Part] == *Right[Part])
                continue;
            std::string Where = "function " + std::to_string(Id) + " " + Names[Part];
            if (Part == 0)
            {
                static const char *Fields[] = {"maxstack", "params", "upvalues", "vararg", "flags"};
                for (std::size_t B = 0; B < std::min(X.Header.size(), Y.Header.size()); ++B)
                    if (X.Header[B] != Y.Header[B])
                        return Where + " " + Fields[B] + " " + std::to_string(std::uint8_t(X.Header[B])) + " vs " +
                               std::to_string(std::uint8_t(Y.Header[B]));
            }
            if (Part == 2)
            {
                std::size_t Word = 0, Count = std::min(Left[Part]->size(), Right[Part]->size()) / 4;
                while (Word < Count && Left[Part]->compare(Word * 4, 4, *Right[Part], Word * 4, 4) == 0)
                    ++Word;
                Where += " word " + std::to_string(Word) + " (" + std::to_string(Left[Part]->size() / 4) + " vs " +
                         std::to_string(Right[Part]->size() / 4) + " words)";
            }
            return Where;
        }
    }
    if (A.Main != B.Main)
        return "main function";
    return {};
}
} // namespace AstraParity
