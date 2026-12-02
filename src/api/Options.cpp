#include "Astra/Decompiler.hpp"
#include <algorithm>
#include <charconv>
#include <limits>
#include <utility>

namespace Astra
{
namespace
{
unsigned Integer(std::string_view Text)
{
    unsigned Value = 0;
    auto [End, Error] = std::from_chars(Text.data(), Text.data() + Text.size(), Value);
    if (Error != std::errc{} || End != Text.data() + Text.size())
        throw Astra::Error("Expected an unsigned decimal integer");
    return Value;
}
bool Boolean(std::string_view Text)
{
    if (Text == "true")
        return true;
    if (Text == "false")
        return false;
    throw Error("Expected true or false");
}
} // namespace

std::string_view CanonicalOptionKey(std::string_view Key)
{
    static constexpr std::pair<std::string_view, std::string_view> Names[] = {
        {"Encoding", "encoding"},
        {"Casing", "casing"},
        {"Naming", "naming"},
        {"IncludeHeader", "header"},
        {"IncludeLineComments", "lines"},
        {"IncludeUpvalueComments", "upvalues"},
        {"IncludeUpvalueIndexes", "upvalue-indexes"},
        {"IncludeFunctionLocators", "locators"},
        {"IncludeGcLocators", "gc-locators"},
        {"IncludeRequireLocators", "require-locators"},
        {"UseTypeNames", "type-names"},
        {"PreserveFunctionNames", "preserve-function-names"},
        {"NativeCaptures", "native-captures"},
        {"MethodSyntax", "method-syntax"},
        {"InferMemberNames", "infer-members"},
        {"InferCallNames", "infer-calls"},
        {"CompactUpvalues", "compact-upvalues"},
        {"CompactArrays", "compact-arrays"},
        {"GroupSpacing", "group-spacing"},
        {"UseTabs", "use-tabs"},
        {"BlankLinesBetweenGroups", "blank-lines-between-groups"},
        {"SpaceInsideTableBraces", "space-inside-table-braces"},
        {"LocalPrefix", "local-prefix"},
        {"ArgumentPrefix", "argument-prefix"},
        {"ForceStateMachine", "state-machine"},
        {"AllowFallback", "fallback"},
        {"LegacyClassOpcodes", "legacy-class-opcodes"},
        {"Metadata", "metadata"},
        {"PreserveRegisters", "preserve-registers"},
        {"Parity", "parity"},
        {"IndentWidth", "indent"},
        {"OptimizationPasses", "optimization-passes"},
        {"MaxNesting", "max-nesting"},
        {"MaxAnalysisCells", "max-analysis-cells"},
        {"MaxAnalysisWork", "max-analysis-work"},
        {"MaxInputBytes", "max-input-bytes"},
        {"MaxOutputBytes", "max-output-bytes"},
        {"FilterLineField", "filter-line"},
        {"VectorConstructor", "vector-constructor"},
        {"ModulePath", "module-path"},
    };
    for (const auto &[Pascal, Cli] : Names)
        if (Key == Pascal || Key == Cli)
            return Cli;
    throw Error("Unknown option: " + std::string(Key));
}

void ApplyOption(Options &S, std::string_view Key, std::string_view Value)
{
    Key = CanonicalOptionKey(Key);
    std::string EnumValue;
    if (Key == "encoding" || Key == "casing" || Key == "naming")
    {
        for (char C : Value)
            EnumValue += C >= 'A' && C <= 'Z' ? char(C - 'A' + 'a') : C;
        if (Key == "casing")
        {
            if (EnumValue == "pascalcase")
                EnumValue = "pascal";
            else if (EnumValue == "camelcase")
                EnumValue = "camel";
            else if (EnumValue == "snake_case" || EnumValue == "snakecase")
                EnumValue = "snake";
        }
        Value = EnumValue;
    }
    if (Key == "encoding")
    {
        if (Value == "auto")
            S.Encoding = OpcodeEncoding::Auto;
        else if (Value == "plain")
            S.Encoding = OpcodeEncoding::Plain;
        else if (Value == "roblox")
            S.Encoding = OpcodeEncoding::Roblox;
        else
            throw Error("Encoding must be auto, plain, or roblox");
    }
    else if (Key == "casing")
    {
        if (Value == "pascal")
            S.Casing = VariableCase::Pascal;
        else if (Value == "camel")
            S.Casing = VariableCase::Camel;
        else if (Value == "snake")
            S.Casing = VariableCase::Snake;
        else if (Value == "preserve")
            S.Casing = VariableCase::Preserve;
        else
            throw Error("Casing must be pascal, camel, snake, or preserve");
    }
    else if (Key == "naming")
    {
        if (Value == "inferred")
            S.Naming = VariableNaming::Inferred;
        else if (Value == "debug")
            S.Naming = VariableNaming::Debug;
        else if (Value == "generic")
            S.Naming = VariableNaming::Generic;
        else
            throw Error("Naming must be inferred, debug, or generic");
    }
    else if (Key == "header")
        S.IncludeHeader = Boolean(Value);
    else if (Key == "lines")
        S.IncludeLineComments = Boolean(Value);
    else if (Key == "upvalues")
        S.IncludeUpvalueComments = Boolean(Value);
    else if (Key == "locators")
        S.IncludeFunctionLocators = Boolean(Value);
    else if (Key == "gc-locators")
        S.IncludeGcLocators = Boolean(Value);
    else if (Key == "require-locators")
        S.IncludeRequireLocators = Boolean(Value);
    else if (Key == "type-names")
        S.UseTypeNames = Boolean(Value);
    else if (Key == "preserve-function-names")
        S.PreserveFunctionNames = Boolean(Value);
    else if (Key == "native-captures")
        S.NativeCaptures = Boolean(Value);
    else if (Key == "method-syntax")
        S.MethodSyntax = Boolean(Value);
    else if (Key == "infer-members")
        S.InferMemberNames = Boolean(Value);
    else if (Key == "infer-calls")
        S.InferCallNames = Boolean(Value);
    else if (Key == "compact-upvalues")
        S.CompactUpvalues = Boolean(Value);
    else if (Key == "compact-arrays")
        S.CompactArrays = Boolean(Value);
    else if (Key == "upvalue-indexes")
        S.IncludeUpvalueIndexes = Boolean(Value);
    else if (Key == "group-spacing")
        S.GroupSpacing = Boolean(Value);
    else if (Key == "use-tabs")
        S.UseTabs = Boolean(Value);
    else if (Key == "blank-lines-between-groups")
        S.BlankLinesBetweenGroups = Integer(Value);
    else if (Key == "space-inside-table-braces")
        S.SpaceInsideTableBraces = Boolean(Value);
    else if (Key == "local-prefix")
        S.LocalPrefix = Value;
    else if (Key == "argument-prefix")
        S.ArgumentPrefix = Value;
    else if (Key == "fallback")
        S.AllowFallback = Boolean(Value);
    else if (Key == "legacy-class-opcodes")
        S.LegacyClassOpcodes = Boolean(Value);
    else if (Key == "preserve-registers")
        S.PreserveRegisters = Boolean(Value);
    else if (Key == "parity")
    {
        // Output meant to recompile to the original bytes: no metadata, debug names
        // as written, table constructors as compiled, and every compiler-kept local.
        // A preset, not a mode: false only clears PreserveRegisters, so it never
        // overrides layout or comment settings applied before or after it.
        S.PreserveRegisters = Boolean(Value);
        if (S.PreserveRegisters)
        {
            ApplyOption(S, "metadata", "false");
            S.CompactArrays = false;
            S.Naming = VariableNaming::Debug;
            S.Casing = VariableCase::Preserve;
            S.AllowFallback = false;
            S.ForceStateMachine = false;
        }
    }
    else if (Key == "metadata")
    {
        // Group switch for every annotation that is not program text: the header,
        // line, upvalue, and upvalue-index comments, and function/GC/require locators.
        bool Enabled = Boolean(Value);
        S.IncludeHeader = S.IncludeLineComments = S.IncludeUpvalueComments = S.IncludeUpvalueIndexes = Enabled;
        S.IncludeFunctionLocators = S.IncludeGcLocators = S.IncludeRequireLocators = Enabled;
    }
    else if (Key == "state-machine")
        S.ForceStateMachine = Boolean(Value);
    else if (Key == "indent")
        S.IndentWidth = Integer(Value);
    else if (Key == "optimization-passes")
        S.OptimizationPasses = Integer(Value);
    else if (Key == "max-nesting")
        S.MaxNesting = Integer(Value);
    else if (Key == "max-analysis-cells")
        S.MaxAnalysisCells = Integer(Value);
    else if (Key == "max-analysis-work")
        S.MaxAnalysisWork = Integer(Value);
    else if (Key == "max-input-bytes")
        S.MaxInputBytes = Integer(Value);
    else if (Key == "max-output-bytes")
        S.MaxOutputBytes = Integer(Value);
    else if (Key == "filter-line")
        S.FilterLineField = Value;
    else if (Key == "vector-constructor")
        S.VectorConstructor = Value;
    else if (Key == "module-path")
        S.ModulePath = Value;
    else
        throw Error("Unknown option: " + std::string(Key));
}

void ValidateOptions(const Options &S)
{
    for (const auto &Prefix : {S.LocalPrefix, S.ArgumentPrefix})
    {
        auto Letter = [](char C) { return (C >= 'a' && C <= 'z') || (C >= 'A' && C <= 'Z') || C == '_'; };
        if (Prefix.empty() || Prefix.size() > 32 || !Letter(Prefix.front()) ||
            !std::all_of(Prefix.begin(), Prefix.end(), [&](char C) { return Letter(C) || (C >= '0' && C <= '9'); }))
            throw Error("Naming prefixes must be ASCII identifiers of 1..32 characters");
    }
    if (S.Encoding != OpcodeEncoding::Auto && S.Encoding != OpcodeEncoding::Plain && S.Encoding != OpcodeEncoding::Roblox)
        throw Error("Invalid opcode encoding");
    if (S.Casing != VariableCase::Pascal && S.Casing != VariableCase::Camel && S.Casing != VariableCase::Snake &&
        S.Casing != VariableCase::Preserve)
        throw Error("Invalid variable casing");
    if (S.Naming != VariableNaming::Inferred && S.Naming != VariableNaming::Debug && S.Naming != VariableNaming::Generic)
        throw Error("Invalid variable naming");
    if (S.FilterLineField != "Line" && S.FilterLineField != "StartLine")
        throw Error("Filter field must be Line or StartLine");
    {
        // A dotted path of ASCII identifiers, such as Vector3.new or vector.create.
        bool Start = true, Valid = !S.VectorConstructor.empty() && S.VectorConstructor.size() <= 64;
        for (char C : S.VectorConstructor)
        {
            bool Letter = (C >= 'a' && C <= 'z') || (C >= 'A' && C <= 'Z') || C == '_';
            if (C == '.' && !Start)
                Start = true;
            else if (Letter || (!Start && C >= '0' && C <= '9'))
                Start = false;
            else
                Valid = false;
        }
        if (!Valid || Start)
            throw Error("Vector constructor must be a dotted identifier path such as Vector3.new");
    }
    if (S.ModulePath.size() > 8192 ||
        std::any_of(S.ModulePath.begin(), S.ModulePath.end(), [](unsigned char C) { return C < 32 || C >= 127; }))
        throw Error("Module path must be a single-line ASCII expression with escaped names (maximum 8192 bytes)");
    if (S.IndentWidth < 1 || S.IndentWidth > 16)
        throw Error("Indent width must be between 1 and 16");
    if (S.BlankLinesBetweenGroups > 3)
        throw Error("Blank lines between groups must be between 0 and 3");
    if (S.OptimizationPasses > 8)
        throw Error("Optimization passes must be between 0 and 8");
    if (S.MaxNesting < 1 || S.MaxNesting > 128)
        throw Error("Max nesting must be between 1 and 128");
    if (S.MaxAnalysisCells < 1 || S.MaxAnalysisCells > 64000000)
        throw Error("Max analysis cells must be between 1 and 64000000");
    if (S.MaxAnalysisWork < 1 || S.MaxAnalysisWork > 256000000)
        throw Error("Max analysis work must be between 1 and 256000000");
    constexpr std::size_t MaxBytes = 256 * 1024 * 1024;
    if (!S.MaxInputBytes || S.MaxInputBytes > MaxBytes || !S.MaxOutputBytes || S.MaxOutputBytes > MaxBytes)
        throw Error("Input/output limits must be between 1 byte and 256 MiB");
    if (S.ForceStateMachine && !S.AllowFallback)
        throw Error("Forced state machine conflicts with disabled fallback");
}
} // namespace Astra
