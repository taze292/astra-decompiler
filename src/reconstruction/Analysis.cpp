#include "Reconstruction.hpp"
#include <iterator>

namespace Astra::Detail
{
Function::Function(Engine &Owner, unsigned Proto, std::vector<Upvalue> Captures, unsigned Nesting)
    : E(Owner), P(E.C.Prototypes.at(Proto)), Flow(P, E.Settings.MaxAnalysisCells, E.Analysis), Id(Proto), Depth(Nesting),
      Upvalues(std::move(Captures))
{
    if (Depth > E.Settings.MaxNesting)
        throw Error("Function nesting exceeds configured limit");
    RecoveredInline = std::any_of(P.Instructions.begin(), P.Instructions.end(), [](const auto &I) { return I.Op == LOP_CMPPROTO; });
    for (const auto &I : P.Instructions)
        for (auto [Kind, R] : I.Captures)
            if (Kind == LCT_REF)
                Cells.insert(R);
            else if (Kind == LCT_VAL)
                HasCopyCaptures = true;
    // A reference local can use native lexical capture while each closed
    // lifetime is followed by a fresh definition before the register is read.
    // This also permits per-iteration locals: native block scope closes them,
    // and SSA keeps the next register lifetime separate.
    if (E.Settings.NativeCaptures && !E.Settings.ForceStateMachine)
        for (auto It = Cells.begin(); It != Cells.end();)
        {
            unsigned R = *It;
            bool Safe = true;
            for (unsigned J = 0; Safe && J < P.Instructions.size(); ++J)
            {
                const auto &I = P.Instructions[J];
                bool Capture =
                    std::any_of(I.Captures.begin(), I.Captures.end(), [&](auto C) { return C.first == LCT_REF && C.second == R; });
                bool Close = I.Op == LOP_CLOSEUPVALS && R >= I.A;
                if (!Capture && !Close)
                    continue;
                std::vector<bool> Seen(P.Instructions.size());
                std::vector<unsigned> Pending(Flow.Successors[J]);
                std::vector<std::pair<unsigned, unsigned>> OpenBackedges;
                bool ReadsClosed = false, EffectsAfterClose = false;
                bool RepeatedCapture = false, WritesWhileOpen = false;
                while (Safe && !Pending.empty())
                {
                    unsigned N = Pending.back();
                    Pending.pop_back();
                    if (N >= P.Instructions.size() || Seen[N])
                        continue;
                    Seen[N] = true;
                    E.Analysis.Spend(1);
                    const auto &Next = P.Instructions[N];
                    auto Written = Writes(Next, P);
                    if (Capture && Next.Op == LOP_CLOSEUPVALS && R >= Next.A)
                        continue;
                    auto Read = Close && Next.Op != LOP_CLOSEUPVALS ? Reads(Next, P) : std::vector<unsigned>{};
                    bool WritesRegister = std::find(Written.begin(), Written.end(), R) != Written.end();
                    bool ReadsRegister = std::find(Read.begin(), Read.end(), R) != Read.end();
                    if (Capture)
                    {
                        RepeatedCapture |= N == J;
                        WritesWhileOpen |= WritesRegister;
                    }
                    if (Close && WritesRegister && !ReadsRegister)
                        continue; // The detached value is never read on this path.
                    if (Close)
                    {
                        ReadsClosed |= ReadsRegister;
                        // A just-closed return is safe. Other operations can
                        // mutate the detached upvalue or capture it anew.
                        switch (Next.Op)
                        {
                        case LOP_NOP:
                        case LOP_CLOSEUPVALS:
                        case LOP_RETURN:
                        case LOP_MOVE:
                        case LOP_LOADNIL:
                        case LOP_LOADB:
                        case LOP_LOADN:
                        case LOP_LOADK:
                        case LOP_LOADKX:
                        case LOP_JUMP:
                        case LOP_JUMPBACK:
                        case LOP_JUMPIF:
                        case LOP_JUMPIFNOT:
                            break;
                        default:
                            EffectsAfterClose = true;
                        }
                    }
                    if ((Close && WritesRegister) || (ReadsClosed && EffectsAfterClose))
                        Safe = false;
                    if (Capture)
                        for (unsigned Target : Flow.Successors[N])
                        {
                            Pending.push_back(Target);
                            if (Target <= N)
                                OpenBackedges.emplace_back(Target, N);
                        }
                    else
                        Pending.insert(Pending.end(), Flow.Successors[N].begin(), Flow.Successors[N].end());
                }
                // A capture without CLOSEUPVALS has one identity across repeat
                // visits, even when the register is reassigned. Keep its native
                // declaration outside every open backedge. A close cuts the
                // traversal, so per-iteration closed locals remain independent.
                if (RepeatedCapture && WritesWhileOpen)
                {
                    auto &Headers = CaptureLoopHeaders[{J, R}];
                    E.Analysis.Spend(OpenBackedges.size());
                    for (const auto &[Header, Tail] : OpenBackedges)
                        if (Seen[Header] && Flow.Dominates(Header, Tail) && Flow.Dominates(Header, J))
                            Headers.insert(Header);
                    if (Headers.empty())
                        Safe = false;
                }
            }
            if (Safe)
            {
                ScalarReferences.insert(R);
                It = Cells.erase(It);
            }
            else
                ++It;
        }
    for (unsigned R = 0; R < P.Stack; ++R)
    {
        std::string Name = R < P.Parameters ? "Argument" + std::to_string(R + 1) : "Value" + std::to_string(R + 1);
        bool Debug = false;
        for (const auto &L : P.Locals)
            if (L.Register == R && ((R < P.Parameters && L.Start <= 1) || Cells.count(R)))
            {
                Name = L.Name;
                Debug = true;
                break;
            }
        Registers.push_back(E.New(Name, Id, R < P.Parameters, R < P.Parameters, Cells.count(R) != 0, false, Debug));
        if (R < P.Parameters)
            Parameters.push_back(Registers.back());
    }
    // Debug locals can number in the thousands when a script reuses a few
    // registers across many short scopes. Index definitions once instead of
    // rescanning the complete function for every local's initializer.
    std::vector<std::vector<unsigned>> LocalDefinitions(P.Locals.empty() ? 0 : P.Stack);
    if (!P.Locals.empty())
        for (const auto &I : P.Instructions)
        {
            auto Written = Writes(I, P);
            E.Analysis.Spend(1 + Written.size());
            for (unsigned R : Written)
                LocalDefinitions[R].push_back(I.Pc);
        }
    LocalSymbols.reserve(P.Locals.size());
    LocalStarts.reserve(P.Locals.size());
    for (const auto &L : P.Locals)
    {
        if (L.Start <= 1 && L.Register < P.Parameters)
        {
            LocalSymbols.push_back(Registers[L.Register]);
            LocalStarts.push_back(0);
            continue;
        }
        unsigned Start = L.Start;
        // Debug ranges start after initialization. Include the last defining instruction in this local's lifetime.
        const auto &Definitions = LocalDefinitions[L.Register];
        auto Definition = std::lower_bound(Definitions.begin(), Definitions.end(), L.Start);
        if (Definition != Definitions.begin())
            Start = *std::prev(Definition);
        // Generic preparation is one word; its output locals start immediately
        // after it and are initialized by the loop tail rather than a prior use
        // of the same physical register.
        int Before = L.Start ? P.AtPc(L.Start - 1) : -1;
        if (Before >= 0)
        {
            const auto &I = P.Instructions[unsigned(Before)];
            if ((I.Op == LOP_FORGPREP || I.Op == LOP_FORGPREP_NEXT || I.Op == LOP_FORGPREP_INEXT) && L.Register >= I.A + 3)
                Start = L.Start;
        }
        LocalStarts.push_back(Start);
        LocalSymbols.push_back(Cells.count(L.Register) ? Registers[L.Register] : E.New(L.Name, Id, true, false, false, false, true));
    }
    PackSymbol = E.New("Results", Id, true);
    // Open-result storage is reassigned by raw lowering statements. Treat it
    // as mutable so a fixed-result snapshot cannot sink past the next call.
    E.Symbols[PackSymbol].ReferenceAlias = true;
    TopSymbol = E.New("ResultBase", Id, true);
    VarargsSymbol = E.New("Arguments", Id, true);
    while (Upvalues.size() < P.Upvalues)
        throw Error("Main prototype has unbound upvalues");
    BuildDataflow();
    CountDefinitions();
    // Backedge intervals conservatively mark closure sites that may execute
    // repeatedly. Compute once instead of scanning all instructions per capture.
    if (HasCopyCaptures)
    {
        std::vector<int> LoopDeltas(P.Instructions.size() + 1);
        for (unsigned J = 0; J < P.Instructions.size(); ++J)
        {
            const auto &I = P.Instructions[J];
            if (I.Target() >= 0 && I.Target() < int(I.Pc))
            {
                ++LoopDeltas[Index(unsigned(I.Target()))];
                --LoopDeltas[J + 1];
            }
        }
        int Active = 0;
        for (unsigned J = 0; J < P.Instructions.size(); ++J)
        {
            Active += LoopDeltas[J];
            LoopCaptures.push_back(Active > 0);
        }
    }
    if (E.AnalyzeExports())
    {
        std::vector<unsigned> Captures;
        for (const auto &U : Upvalues)
        {
            auto Refs = Tokens(U.Value);
            Captures.push_back(!U.Reference && Refs.size() == 1 ? Refs.front() : std::numeric_limits<unsigned>::max());
        }
        ExportFrame = E.ExportGraph.Record(P, Flow, Id, ReadSymbols, WriteSymbols, Captures, Parameters);
        if (Depth == 0)
            E.MainExportFrame = ExportFrame;
    }
}

void Function::CountDefinitions()
{
    if (!HasCopyCaptures)
        return;
    DefinitionCounts.clear();
    for (auto S : Parameters)
        ++DefinitionCounts[S];
    for (const auto &I : P.Instructions)
        for (auto R : Writes(I, P))
            ++DefinitionCounts[SymbolAt(R, I.Pc, true)];
}

void Function::BuildDataflow()
{
    const unsigned Count = unsigned(P.Instructions.size());
    if (std::uint64_t(Count) * P.Stack > E.Settings.MaxAnalysisCells)
        throw Error("Function dataflow exceeds analysis limit");
    E.Analysis.Spend(std::size_t(Count) * P.Stack * 3);
    std::vector<unsigned> Parent;
    auto New = [&]()
    {
        auto Id = unsigned(Parent.size());
        Parent.push_back(Id);
        return Id;
    };
    std::function<unsigned(unsigned)> Find = [&](unsigned Id) -> unsigned
    {
        unsigned Root = Id;
        while (Parent[Root] != Root)
            Root = Parent[Root];
        while (Parent[Id] != Id)
        {
            auto Next = Parent[Id];
            Parent[Id] = Root;
            Id = Next;
        }
        return Root;
    };
    auto Union = [&](unsigned A, unsigned B)
    {
        A = Find(A);
        B = Find(B);
        if (A != B)
            Parent[std::max(A, B)] = std::min(A, B);
    };
    std::vector<unsigned> Initial;
    for (unsigned R = 0; R < P.Stack; ++R)
        Initial.push_back(New());
    std::vector<std::vector<std::pair<unsigned, unsigned>>> Definitions(Count);
    for (unsigned J = 0; J < Count; ++J)
        for (unsigned R : Writes(P.Instructions[J], P))
        {
            auto D = New();
            Definitions[J].emplace_back(R, D);
            if (Cells.count(R))
                Union(D, Initial[R]);
        }
    ReadSymbols.resize(Count);
    WriteSymbols.resize(Count);
    std::vector<bool> Visited(Count, false);
    ReadSymbols[0] = Initial;
    Visited[0] = true;
    std::queue<unsigned> Queue;
    Queue.push(0);
    while (!Queue.empty())
    {
        unsigned J = Queue.front();
        Queue.pop();
        auto State = ReadSymbols[J];
        for (auto [R, D] : Definitions[J])
            State[R] = D;
        WriteSymbols[J] = State;
        for (unsigned Next : Flow.Successors[J])
        {
            if (Next >= Count)
                continue;
            if (!Visited[Next])
            {
                ReadSymbols[Next] = State;
                Visited[Next] = true;
                Queue.push(Next);
            }
            else
                for (unsigned R = 0; R < P.Stack; ++R)
                    if (Flow.LiveIn[Next].test(R))
                        Union(ReadSymbols[Next][R], State[R]);
        }
    }
    // Join only the captured value and subsequent writes while that upvalue is
    // open. Earlier values in the same physical register remain independent.
    std::set<unsigned> CapturedDefinitions;
    constexpr unsigned Missing = std::numeric_limits<unsigned>::max();
    if (!ScalarReferences.empty())
    {
        std::vector<std::vector<unsigned>> CaptureSites(P.Stack);
        for (unsigned J = 0; J < Count; ++J)
            if (Visited[J])
                for (auto [Kind, R] : P.Instructions[J].Captures)
                    if (Kind == LCT_REF && ScalarReferences.count(R))
                        CaptureSites[R].push_back(J);
        // Unions connect definitions of one physical register only, so register
        // groups commute. Reuse a completed traversal only for an already equal
        // root; a different lifetime or register cannot acquire a cache hit.
        std::vector<unsigned> ReachedBy(Count, Missing), Pending;
        for (unsigned R : ScalarReferences)
            for (unsigned J : CaptureSites[R])
            {
                unsigned D = (R == P.Instructions[J].A ? WriteSymbols : ReadSymbols)[J][R];
                CapturedDefinitions.insert(D);
                Pending.assign(Flow.Successors[J].begin(), Flow.Successors[J].end());
                while (!Pending.empty())
                {
                    unsigned N = Pending.back();
                    Pending.pop_back();
                    if (N >= Count || !Visited[N] || (ReachedBy[N] != Missing && Find(ReachedBy[N]) == Find(D)))
                        continue;
                    ReachedBy[N] = D;
                    E.Analysis.Spend(1);
                    const auto &I = P.Instructions[N];
                    if (I.Op == LOP_CLOSEUPVALS && R >= I.A)
                        continue;
                    for (auto [Register, Definition] : Definitions[N])
                        if (Register == R)
                            Union(D, Definition);
                    Pending.insert(Pending.end(), Flow.Successors[N].begin(), Flow.Successors[N].end());
                }
            }
    }
    // Luau never reuses a live local's register as a temporary, so every write to
    // that register inside the local's debug range is an assignment to it (a
    // swap such as x, y = y, x writes both locals in place).
    if (E.Settings.PreserveRegisters)
        for (const auto &L : P.Locals)
        {
            auto It = std::lower_bound(P.Instructions.begin(), P.Instructions.end(), L.Start,
                                       [](const Instruction &I, unsigned Pc) { return I.Pc < Pc; });
            if (It == P.Instructions.end() || L.Register >= P.Stack)
                continue;
            auto Index = std::size_t(It - P.Instructions.begin());
            if (!Visited[Index])
                continue;
            unsigned Start = ReadSymbols[Index][L.Register];
            for (auto J = Index; J < Count && P.Instructions[J].Pc < L.End; ++J)
                if (Visited[J])
                    for (auto [Register, Definition] : Definitions[J])
                        if (Register == L.Register)
                            Union(Start, Definition);
        }
    std::vector<unsigned> RootSymbol(Parent.size(), Missing);
    for (unsigned R = 0; R < P.Stack; ++R)
        if (R < P.Parameters || Cells.count(R))
            RootSymbol[Find(Initial[R])] = Registers[R];
    // Recover debug names from the values alive in their ranges, rather than treating a register as one permanent variable.
    for (unsigned J = 0; J < P.Locals.size(); ++J)
    {
        const auto &L = P.Locals[J];
        auto It = std::lower_bound(P.Instructions.begin(), P.Instructions.end(), L.Start,
                                   [](const Instruction &I, unsigned Pc) { return I.Pc < Pc; });
        if (It == P.Instructions.end())
            continue;
        auto Index = std::size_t(It - P.Instructions.begin());
        if (ReadSymbols[Index].empty())
            continue;
        auto Root = Find(ReadSymbols[Index][L.Register]);
        if (RootSymbol[Root] == Missing)
            RootSymbol[Root] = LocalSymbols[J];
    }
    auto Resolve = [&](unsigned Definition, unsigned R)
    {
        unsigned Root = Find(Definition);
        if (RootSymbol[Root] != Missing)
            return RootSymbol[Root];
        unsigned S = E.New("Value" + std::to_string(R + 1), Id);
        RootSymbol[Root] = S;
        return S;
    };
    for (unsigned J = 0; J < Count; ++J)
    {
        if (!Visited[J])
        {
            ReadSymbols[J] = Initial;
            WriteSymbols[J] = Initial;
        }
        for (unsigned R = 0; R < P.Stack; ++R)
        {
            ReadSymbols[J][R] = Resolve(ReadSymbols[J][R], R);
            WriteSymbols[J][R] = Resolve(WriteSymbols[J][R], R);
        }
    }

    for (const auto &L : P.Locals)
    {
        auto It = std::lower_bound(P.Instructions.begin(), P.Instructions.end(), L.Start,
                                   [](const Instruction &I, unsigned Pc) { return I.Pc < Pc; });
        if (It != P.Instructions.end() && L.Register < P.Stack)
            DebugStarts.emplace(ReadSymbols[std::size_t(It - P.Instructions.begin())][L.Register], L.Start);
    }
    for (auto D : CapturedDefinitions)
    {
        auto &S = E.Symbols[RootSymbol[Find(D)]];
        S.Keep = true;
        S.ReferenceAlias = true;
    }
    // Without debug locals, recover locals from Luau's register discipline:
    // locals sit below temporaries and a temporary is consumed exactly once by
    // an instruction whose result lands at or below it. A value that is read
    // twice, copied upward by MOVE, or read by an instruction writing a higher
    // register therefore lived in a local; keep it so recompiling allocates it.
    if (E.Settings.PreserveRegisters && P.Locals.empty())
    {
        std::unordered_map<unsigned, unsigned> ReadCount;
        for (unsigned J = 0; J < Count; ++J)
        {
            const auto &I = P.Instructions[J];
            if (!Visited[J] || I.Op == LOP_FORNPREP || I.Op == LOP_FORNLOOP || I.Op == LOP_FORGPREP || I.Op == LOP_FORGPREP_NEXT ||
                I.Op == LOP_FORGPREP_INEXT || I.Op == LOP_FORGLOOP)
                continue;
            auto Written = Writes(I, P);
            unsigned Low = Written.empty() ? P.Stack : *std::min_element(Written.begin(), Written.end());
            for (unsigned R : Reads(I, P))
            {
                if (R >= P.Stack)
                    continue;
                auto &S = E.Symbols[ReadSymbols[J][R]];
                if (S.Parameter || S.Cell)
                    continue;
                bool Upward = I.Op == LOP_MOVE ? I.A > R : !Written.empty() && Low > R;
                if (++ReadCount[ReadSymbols[J][R]] > 1 || Upward)
                    S.Keep = true;
            }
        }
    }
    for (const auto &[Capture, Headers] : CaptureLoopHeaders)
    {
        const auto [J, R] = Capture;
        if (!ScalarReferences.count(R) || !Visited[J])
            continue;
        const unsigned Symbol = (R == P.Instructions[J].A ? WriteSymbols : ReadSymbols)[J][R];
        for (unsigned Header : Headers)
            LoopReferenceHoists[P.Instructions[Header].Pc].insert(Symbol);
    }
    if (!E.Settings.UseTypeNames)
        return;
    // Union possible types over all definitions, including loop/branch joins. Only
    // specialize anonymous names when every reaching definition agrees.
    std::map<unsigned, unsigned> Types;
    std::map<unsigned, std::vector<unsigned>> Copies;
    std::queue<unsigned> Pending;
    auto Add = [&](unsigned S, unsigned Mask)
    {
        if ((Types[S] | Mask) != Types[S])
        {
            Types[S] |= Mask;
            Pending.push(S);
        }
    };
    auto ConstantType = [&](unsigned K)
    {
        switch (P.Constants[K].Tag)
        {
        case LBC_CONSTANT_TABLE:
        case LBC_CONSTANT_TABLE_WITH_CONSTANTS:
            return 2u;
        case LBC_CONSTANT_CLOSURE:
            return 4u;
        case LBC_CONSTANT_STRING:
            return 8u;
        case LBC_CONSTANT_NUMBER:
            return 16u;
        case LBC_CONSTANT_BOOLEAN:
            return 32u;
        case LBC_CONSTANT_VECTOR:
            return 64u;
        case LBC_CONSTANT_INTEGER:
            return 128u;
        default:
            return 1u;
        }
    };
    for (unsigned R = 0; R < P.Stack; ++R)
        Add(Resolve(Initial[R], R), 1);
    for (unsigned J = 0; J < Count; ++J)
    {
        if (!Visited[J])
            continue;
        const auto &I = P.Instructions[J];
        for (auto R : Writes(I, P))
        {
            auto S = WriteSymbols[J][R];
            if (I.Op == LOP_MOVE)
            {
                Copies[ReadSymbols[J][I.B]].push_back(S);
                continue;
            }
            unsigned Mask = 1;
            if (R == I.A)
                switch (I.Op)
                {
                case LOP_NEWTABLE:
                    Mask = 2;
                    break;
                case LOP_NEWCLOSURE:
                case LOP_DUPCLOSURE:
                    Mask = 4;
                    break;
                case LOP_LOADK:
                case LOP_DUPTABLE:
                    Mask = ConstantType(unsigned(I.D));
                    break;
                case LOP_LOADKX:
                    Mask = ConstantType(I.Aux);
                    break;
                case LOP_LOADN:
                    Mask = 16;
                    break;
                case LOP_LOADB:
                case LOP_NOT:
                    Mask = 32;
                    break;
                default:
                    break;
                }
            Add(S, Mask);
        }
    }
    while (!Pending.empty())
    {
        auto S = Pending.front();
        Pending.pop();
        for (auto Destination : Copies[S])
            Add(Destination, Types[S]);
    }
    const std::map<unsigned, std::string> Categories = {{2, "Table"},    {4, "Function"}, {8, "String"},   {16, "Number"},
                                                        {32, "Boolean"}, {64, "Vector"},  {128, "Integer"}};
    for (const auto &[S, Mask] : Types)
        if (auto It = Categories.find(Mask); It != Categories.end())
            E.Symbols[S].Category = It->second;
    // Reference captures are represented by an actual one-element table in
    // generated source, regardless of the type of the captured value.
    for (auto &S : E.Symbols)
        if (S.Owner == Id && S.Cell)
            S.Category = "Table";
}

} // namespace Astra::Detail
