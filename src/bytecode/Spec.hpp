// Astra-owned definition of the serialized Luau bytecode format.
//
// The decompiler library does not include Luau headers: their opcode and
// builtin numbering changed between releases (dev/luau-versions.json lists
// every release and its layout), so building against one checkout would
// either fail to compile on another or silently misread its bytecode.
//
// Numbering below is the current one (Luau 0.735 and newer, layout L21-L24).
// Opcode slots that older bytecode versions used for different operations are
// translated on read; see ReadOpcode in Bytecode.cpp:
//   bytecode v1/v2: 60 FORGLOOP_INEXT, 62 FORGLOOP_NEXT, 71 JUMPIFEQK, 72 JUMPIFNOTEQK
//   bytecode v100 from Luau 0.732-0.734: 89 NEWCLASS (Options::LegacyClassOpcodes)
// dev/tests/SpecTests.cpp checks these tables against the configured Luau.
#pragma once

#include <cstdint>

namespace Astra
{
enum LuauOpcode
{
    LOP_NOP = 0,
    LOP_BREAK = 1,
    LOP_LOADNIL = 2,
    LOP_LOADB = 3,
    LOP_LOADN = 4,
    LOP_LOADK = 5,
    LOP_MOVE = 6,
    LOP_GETGLOBAL = 7,
    LOP_SETGLOBAL = 8,
    LOP_GETUPVAL = 9,
    LOP_SETUPVAL = 10,
    LOP_CLOSEUPVALS = 11,
    LOP_GETIMPORT = 12,
    LOP_GETTABLE = 13,
    LOP_SETTABLE = 14,
    LOP_GETTABLEKS = 15,
    LOP_SETTABLEKS = 16,
    LOP_GETTABLEN = 17,
    LOP_SETTABLEN = 18,
    LOP_NEWCLOSURE = 19,
    LOP_NAMECALL = 20,
    LOP_CALL = 21,
    LOP_RETURN = 22,
    LOP_JUMP = 23,
    LOP_JUMPBACK = 24,
    LOP_JUMPIF = 25,
    LOP_JUMPIFNOT = 26,
    LOP_JUMPIFEQ = 27,
    LOP_JUMPIFLE = 28,
    LOP_JUMPIFLT = 29,
    LOP_JUMPIFNOTEQ = 30,
    LOP_JUMPIFNOTLE = 31,
    LOP_JUMPIFNOTLT = 32,
    LOP_ADD = 33,
    LOP_SUB = 34,
    LOP_MUL = 35,
    LOP_DIV = 36,
    LOP_MOD = 37,
    LOP_POW = 38,
    LOP_ADDK = 39,
    LOP_SUBK = 40,
    LOP_MULK = 41,
    LOP_DIVK = 42,
    LOP_MODK = 43,
    LOP_POWK = 44,
    LOP_AND = 45,
    LOP_OR = 46,
    LOP_ANDK = 47,
    LOP_ORK = 48,
    LOP_CONCAT = 49,
    LOP_NOT = 50,
    LOP_MINUS = 51,
    LOP_LENGTH = 52,
    LOP_NEWTABLE = 53,
    LOP_DUPTABLE = 54,
    LOP_SETLIST = 55,
    LOP_FORNPREP = 56,
    LOP_FORNLOOP = 57,
    LOP_FORGLOOP = 58,
    LOP_FORGPREP_INEXT = 59,
    LOP_FASTCALL3 = 60,
    LOP_FORGPREP_NEXT = 61,
    LOP_NATIVECALL = 62,
    LOP_GETVARARGS = 63,
    LOP_DUPCLOSURE = 64,
    LOP_PREPVARARGS = 65,
    LOP_LOADKX = 66,
    LOP_JUMPX = 67,
    LOP_FASTCALL = 68,
    LOP_COVERAGE = 69,
    LOP_CAPTURE = 70,
    LOP_SUBRK = 71,
    LOP_DIVRK = 72,
    LOP_FASTCALL1 = 73,
    LOP_FASTCALL2 = 74,
    LOP_FASTCALL2K = 75,
    LOP_FORGPREP = 76,
    LOP_JUMPXEQKNIL = 77,
    LOP_JUMPXEQKB = 78,
    LOP_JUMPXEQKN = 79,
    LOP_JUMPXEQKS = 80,
    LOP_IDIV = 81,
    LOP_IDIVK = 82,
    LOP_GETUDATAKS = 83,
    LOP_SETUDATAKS = 84,
    LOP_NAMECALLUDATA = 85,
    LOP_NEWCLASSMEMBER = 86,
    LOP_CALLFB = 87,
    LOP_CMPPROTO = 88,
    LOP_FASTPCALL = 89,
    LOP_NEWCLASS = 90,
    LOP_CONSTRUCT = 91,
    LOP_FINCONSTRUCT = 92,
    LOP_GETPRIVATEFIELD = 93,
    LOP_SETPRIVATEFIELD = 94,

    LOP__COUNT = 95
};

// Opcodes that only exist in bytecode versions 1 and 2, kept outside the
// current numbering. The reader rewrites them into their version-3
// equivalents before analysis, so later stages never see them.
enum LegacyOpcode
{
    LEGACY_FORGLOOP_INEXT = 60,
    LEGACY_FORGLOOP_NEXT = 62,
    LEGACY_JUMPIFEQK = 71,
    LEGACY_JUMPIFNOTEQK = 72,
    LEGACY_NEWCLASS = 89,
};

enum LuauBytecodeTag
{
    LBC_CONSTANT_NIL = 0,
    LBC_CONSTANT_BOOLEAN = 1,
    LBC_CONSTANT_NUMBER = 2,
    LBC_CONSTANT_STRING = 3,
    LBC_CONSTANT_IMPORT = 4,
    LBC_CONSTANT_TABLE = 5,
    LBC_CONSTANT_CLOSURE = 6,
    LBC_CONSTANT_VECTOR = 7,
    LBC_CONSTANT_TABLE_WITH_CONSTANTS = 8,
    LBC_CONSTANT_INTEGER = 9,
    LBC_CONSTANT_CLASS_SHAPE = 10,
    LBC_CONSTANT_VECTORD = 11,

    LBC_CONSTANT__COUNT = 12
};

enum LuauCaptureType
{
    LCT_VAL = 0,
    LCT_REF,
    LCT_UPVAL,
};

enum LuauProtoFlag
{
    LPF_NATIVE_MODULE = 1 << 0,
    LPF_NATIVE_COLD = 1 << 1,
    LPF_NATIVE_FUNCTION = 1 << 2,
    LPF_INLINABLE = 1 << 3,
    LPF_USES_EXPORT = 1 << 4,
};

// Builtin ids 0-93 are identical in every release. Ids from 94 up were
// renumbered in 0.747 (integer builtins removed), so they are not named here
// and callers must treat them as unknown.
enum LuauBuiltinFunction
{
    LBF_NONE = 0,
    LBF_ASSERT = 1,
    LBF_MATH_ABS = 2,
    LBF_MATH_ACOS = 3,
    LBF_MATH_ASIN = 4,
    LBF_MATH_ATAN2 = 5,
    LBF_MATH_ATAN = 6,
    LBF_MATH_CEIL = 7,
    LBF_MATH_COSH = 8,
    LBF_MATH_COS = 9,
    LBF_MATH_DEG = 10,
    LBF_MATH_EXP = 11,
    LBF_MATH_FLOOR = 12,
    LBF_MATH_FMOD = 13,
    LBF_MATH_FREXP = 14,
    LBF_MATH_LDEXP = 15,
    LBF_MATH_LOG10 = 16,
    LBF_MATH_LOG = 17,
    LBF_MATH_MAX = 18,
    LBF_MATH_MIN = 19,
    LBF_MATH_MODF = 20,
    LBF_MATH_POW = 21,
    LBF_MATH_RAD = 22,
    LBF_MATH_SINH = 23,
    LBF_MATH_SIN = 24,
    LBF_MATH_SQRT = 25,
    LBF_MATH_TANH = 26,
    LBF_MATH_TAN = 27,
    LBF_BIT32_ARSHIFT = 28,
    LBF_BIT32_BAND = 29,
    LBF_BIT32_BNOT = 30,
    LBF_BIT32_BOR = 31,
    LBF_BIT32_BXOR = 32,
    LBF_BIT32_BTEST = 33,
    LBF_BIT32_EXTRACT = 34,
    LBF_BIT32_LROTATE = 35,
    LBF_BIT32_LSHIFT = 36,
    LBF_BIT32_REPLACE = 37,
    LBF_BIT32_RROTATE = 38,
    LBF_BIT32_RSHIFT = 39,
    LBF_TYPE = 40,
    LBF_STRING_BYTE = 41,
    LBF_STRING_CHAR = 42,
    LBF_STRING_LEN = 43,
    LBF_TYPEOF = 44,
    LBF_STRING_SUB = 45,
    LBF_MATH_CLAMP = 46,
    LBF_MATH_SIGN = 47,
    LBF_MATH_ROUND = 48,
    LBF_RAWSET = 49,
    LBF_RAWGET = 50,
    LBF_RAWEQUAL = 51,
    LBF_TABLE_INSERT = 52,
    LBF_TABLE_UNPACK = 53,
    LBF_VECTOR = 54,
    LBF_BIT32_COUNTLZ = 55,
    LBF_BIT32_COUNTRZ = 56,
    LBF_SELECT_VARARG = 57,
    LBF_RAWLEN = 58,
    LBF_BIT32_EXTRACTK = 59,
    LBF_GETMETATABLE = 60,
    LBF_SETMETATABLE = 61,
    LBF_TONUMBER = 62,
    LBF_TOSTRING = 63,
    LBF_BIT32_BYTESWAP = 64,
    LBF_BUFFER_READI8 = 65,
    LBF_BUFFER_READU8 = 66,
    LBF_BUFFER_WRITEU8 = 67,
    LBF_BUFFER_READI16 = 68,
    LBF_BUFFER_READU16 = 69,
    LBF_BUFFER_WRITEU16 = 70,
    LBF_BUFFER_READI32 = 71,
    LBF_BUFFER_READU32 = 72,
    LBF_BUFFER_WRITEU32 = 73,
    LBF_BUFFER_READF32 = 74,
    LBF_BUFFER_WRITEF32 = 75,
    LBF_BUFFER_READF64 = 76,
    LBF_BUFFER_WRITEF64 = 77,
    LBF_VECTOR_MAGNITUDE = 78,
    LBF_VECTOR_NORMALIZE = 79,
    LBF_VECTOR_CROSS = 80,
    LBF_VECTOR_DOT = 81,
    LBF_VECTOR_FLOOR = 82,
    LBF_VECTOR_CEIL = 83,
    LBF_VECTOR_ABS = 84,
    LBF_VECTOR_SIGN = 85,
    LBF_VECTOR_CLAMP = 86,
    LBF_VECTOR_MIN = 87,
    LBF_VECTOR_MAX = 88,
    LBF_MATH_LERP = 89,
    LBF_VECTOR_LERP = 90,
    LBF_MATH_ISNAN = 91,
    LBF_MATH_ISINF = 92,
    LBF_MATH_ISFINITE = 93,

    LBF_STABLE_COUNT = 94
};

namespace Spec
{
inline unsigned InsnOp(std::uint32_t Insn)
{
    return Insn & 0xff;
}
inline unsigned InsnA(std::uint32_t Insn)
{
    return (Insn >> 8) & 0xff;
}
inline unsigned InsnB(std::uint32_t Insn)
{
    return (Insn >> 16) & 0xff;
}
inline unsigned InsnC(std::uint32_t Insn)
{
    return (Insn >> 24) & 0xff;
}
inline int InsnD(std::uint32_t Insn)
{
    return std::int32_t(Insn) >> 16;
}
inline int InsnE(std::uint32_t Insn)
{
    return std::int32_t(Insn) >> 8;
}

// Instruction length in words (2 when an AUX word follows), current numbering.
inline int OpLength(LuauOpcode Op)
{
    switch (Op)
    {
    case LOP_GETGLOBAL:
    case LOP_SETGLOBAL:
    case LOP_GETIMPORT:
    case LOP_GETTABLEKS:
    case LOP_SETTABLEKS:
    case LOP_NAMECALL:
    case LOP_JUMPIFEQ:
    case LOP_JUMPIFLE:
    case LOP_JUMPIFLT:
    case LOP_JUMPIFNOTEQ:
    case LOP_JUMPIFNOTLE:
    case LOP_JUMPIFNOTLT:
    case LOP_NEWTABLE:
    case LOP_SETLIST:
    case LOP_FORGLOOP:
    case LOP_LOADKX:
    case LOP_FASTCALL2:
    case LOP_FASTCALL2K:
    case LOP_FASTCALL3:
    case LOP_JUMPXEQKNIL:
    case LOP_JUMPXEQKB:
    case LOP_JUMPXEQKN:
    case LOP_JUMPXEQKS:
    case LOP_GETUDATAKS:
    case LOP_SETUDATAKS:
    case LOP_NAMECALLUDATA:
    case LOP_NEWCLASSMEMBER:
    case LOP_CALLFB:
    case LOP_CMPPROTO:
    case LOP_NEWCLASS:
    case LOP_CONSTRUCT:
    case LOP_GETPRIVATEFIELD:
    case LOP_SETPRIVATEFIELD:
        return 2;
    default:
        return 1;
    }
}

inline bool IsFastCall(LuauOpcode Op)
{
    switch (Op)
    {
    case LOP_FASTCALL:
    case LOP_FASTCALL1:
    case LOP_FASTCALL2:
    case LOP_FASTCALL2K:
    case LOP_FASTCALL3:
    case LOP_FASTPCALL:
    case LOP_FINCONSTRUCT:
        return true;
    default:
        return false;
    }
}

inline bool IsJumpD(LuauOpcode Op)
{
    switch (Op)
    {
    case LOP_JUMP:
    case LOP_JUMPIF:
    case LOP_JUMPIFNOT:
    case LOP_JUMPIFEQ:
    case LOP_JUMPIFLE:
    case LOP_JUMPIFLT:
    case LOP_JUMPIFNOTEQ:
    case LOP_JUMPIFNOTLE:
    case LOP_JUMPIFNOTLT:
    case LOP_FORNPREP:
    case LOP_FORNLOOP:
    case LOP_FORGPREP:
    case LOP_FORGLOOP:
    case LOP_FORGPREP_INEXT:
    case LOP_FORGPREP_NEXT:
    case LOP_JUMPBACK:
    case LOP_JUMPXEQKNIL:
    case LOP_JUMPXEQKB:
    case LOP_JUMPXEQKN:
    case LOP_JUMPXEQKS:
    case LOP_CMPPROTO:
        return true;
    default:
        return false;
    }
}
} // namespace Spec
} // namespace Astra
