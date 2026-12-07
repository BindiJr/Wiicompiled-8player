using System;
using System.Collections.Generic;
using System.Text;
using Translator.Core.Analysis;
using Translator.Core.Analysis.Ssa;
using Translator.Core.Ir;

namespace Translator.Core.CodeGen;

/// <summary>
/// Known-single FPR facts: which FPRs provably hold a value exactly representable as a float at a
/// given point, so fmuls can skip rounding its multiplier and single-precision arithmetic and stfs
/// can use host float forms (see the known-single helpers in ppc_isa_float.h and memory_access.h).
/// </summary>
public sealed partial class CxxLinearCodeGenerator
{
    /// <summary>
    /// Per-FPR masks (bit N = fN). <see cref="Single"/>: the value is exactly a float.
    /// <see cref="Rounded"/> (a subset): the value came out of a single-precision rounding in this
    /// function, so under FPSCR[NI] it is never a single subnormal (the rounding flushed it), and
    /// the host's NI mode (DAZ/FZ) cannot read it differently in float arithmetic than in double.
    /// An lfs result is only <see cref="Single"/>: it may be a subnormal that DAZ would zero.
    /// </summary>
    internal readonly record struct KnownSingleFprs(uint Single, uint Rounded)
    {
        public static readonly KnownSingleFprs None = default;

        public KnownSingleFprs Meet(KnownSingleFprs other) => new(Single & other.Single, Rounded & other.Rounded);

        public KnownSingleFprs Set(string? destination, bool single, bool rounded)
        {
            var bit = KnownSingleFprBit(destination);
            if (bit < 0)
            {
                return this;
            }

            var mask = 1u << bit;
            return new(
                single ? Single | mask : Single & ~mask,
                single && rounded ? Rounded | mask : Rounded & ~mask);
        }

        /// <summary>Copies <paramref name="source"/>'s facts to <paramref name="destination"/>.</summary>
        public KnownSingleFprs Copy(string? destination, IrValue source) =>
            Set(destination, IsSet(Single, source), IsSet(Rounded, source));

        public bool IsSingle(IrValue value) => IsSet(Single, value);

        public bool IsRounded(IrValue value) => IsSet(Rounded, value);

        private static bool IsSet(uint mask, IrValue value)
        {
            if (value is not { Kind: "register", RegisterName: { } name })
            {
                return false;
            }

            var bit = KnownSingleFprBit(name);
            return bit >= 0 && (mask & (1u << bit)) != 0;
        }
    }

    /// <summary>
    /// Settled known-single facts at each block entry. <see cref="None"/> disables the analysis
    /// for a body: every block starts unknown and nothing is learned inside one either.
    /// </summary>
    internal sealed record KnownSingleFprFacts(IReadOnlyDictionary<string, KnownSingleFprs> BlockIn, bool Enabled = true)
    {
        public static readonly KnownSingleFprFacts None = new(new Dictionary<string, KnownSingleFprs>(), Enabled: false);

        public KnownSingleFprs In(string blockLabel) =>
            BlockIn.TryGetValue(blockLabel, out var facts) ? facts : KnownSingleFprs.None;

        /// <summary>The facts after <paramref name="ins"/>; always empty when disabled.</summary>
        public KnownSingleFprs Transfer(IrInstruction ins, KnownSingleFprs facts) =>
            Enabled ? TransferKnownSingleFprs(ins, facts) : KnownSingleFprs.None;
    }

    /// <summary>
    /// The known-single facts in front of the instruction being emitted. Set by the block loop in
    /// <c>EmitWithFacts</c> and read by the float arithmetic and store emitters; empty outside it,
    /// so any other emission path sees every FPR as unknown. Thread-static like the other ambient
    /// emission state, since translation runs Parallel.For over functions.
    /// </summary>
    [ThreadStatic]
    private static KnownSingleFprs _knownSingleFprsBefore;

    /// <summary>
    /// Appended to a float32 store helper name (FlatWriteFloat32, FlatWriteRamFloat32,
    /// WriteResolvedFloat32, StackWriteFloat32) to select its known-single form.
    /// </summary>
    private const string KnownSingleFloat32StoreSuffix = "KnownSingle";

    /// <summary>Single-precision arithmetic: the result is rounded to single (and NI-flushed).</summary>
    private static readonly HashSet<string> KnownSingleProducerTargets = new(StringComparer.OrdinalIgnoreCase)
    {
        "PPC_Fadds", "PPC_Fsubs", "PPC_Fmuls", "PPC_Fdivs",
        "PPC_FaddsNoNi", "PPC_FsubsNoNi", "PPC_FmulsNoNi", "PPC_FdivsNoNi",
        "PPC_Fmadds", "PPC_Fmsubs", "PPC_Fnmadds", "PPC_Fnmsubs"
    };

    /// <summary>
    /// FPSCR writers. One can switch FPSCR[NI] (and with it the host flush mode) between producing
    /// a value and consuming it, so a single subnormal rounded under NI=0 could reach float
    /// arithmetic that runs with DAZ.
    /// </summary>
    private static readonly HashSet<string> FpscrWriterTargets = new(StringComparer.OrdinalIgnoreCase)
    {
        "PPC_Mtfsb0", "PPC_Mtfsb1", "PPC_Mtfsf", "PPC_Mtfsfi"
    };

    /// <summary>
    /// Forward must-analysis over the CFG. A value is known single only when it comes from a
    /// float32 load, a single-precision arithmetic result, frsp, or fmr/fneg/fabs of a known-single
    /// value. Function entry, unreachable blocks, guest calls, indirect calls, FPSCR writes and
    /// helpers that may write FPRs through the context make everything (or what they write)
    /// unknown, and a join keeps only what every predecessor (self edges included) agrees on.
    /// </summary>
    internal static KnownSingleFprFacts ComputeKnownSingleFprFacts(IrFunction func, IrCfg cfg)
    {
        var comparer = StringComparer.OrdinalIgnoreCase;
        var blocks = func.Blocks;
        var blockCount = blocks.Count;
        var blockIndices = new Dictionary<string, int>(blockCount, comparer);
        for (var i = 0; i < blockCount; i++)
        {
            blockIndices.TryAdd(blocks[i].Label, i);
        }

        // Anything not reachable from the entry along CFG edges is entered (if at all) some way
        // the CFG does not show, so it starts from nothing known.
        var reachable = new bool[blockCount];
        if (blockIndices.TryGetValue(func.EntryLabel, out var entryIndex))
        {
            var work = new Stack<int>();
            reachable[entryIndex] = true;
            work.Push(entryIndex);
            while (work.Count > 0)
            {
                var current = work.Pop();
                foreach (var successor in cfg.Successors(blocks[current].Label))
                {
                    if (blockIndices.TryGetValue(successor, out var next) && !reachable[next])
                    {
                        reachable[next] = true;
                        work.Push(next);
                    }
                }
            }
        }

        var predecessors = new List<int>[blockCount];
        for (var i = 0; i < blockCount; i++)
        {
            predecessors[i] = new List<int>();
            foreach (var predecessor in cfg.Predecessors(blocks[i].Label))
            {
                if (blockIndices.TryGetValue(predecessor, out var index))
                {
                    predecessors[i].Add(index);
                }
            }
        }

        bool StartsUnknown(int b) =>
            !reachable[b] || b == entryIndex || predecessors[b].Count == 0;

        // Optimistic start for the greatest fixpoint, so a loop can keep a fact the body preserves.
        var all = new KnownSingleFprs(uint.MaxValue, uint.MaxValue);
        var inFacts = new KnownSingleFprs[blockCount];
        var outFacts = new KnownSingleFprs[blockCount];
        for (var i = 0; i < blockCount; i++)
        {
            inFacts[i] = outFacts[i] = StartsUnknown(i) ? KnownSingleFprs.None : all;
        }

        var changed = true;
        while (changed)
        {
            changed = false;
            for (var b = 0; b < blockCount; b++)
            {
                var newIn = KnownSingleFprs.None;
                if (!StartsUnknown(b))
                {
                    newIn = all;
                    foreach (var p in predecessors[b])
                    {
                        newIn = newIn.Meet(outFacts[p]);
                    }
                }

                var newOut = newIn;
                foreach (var ins in blocks[b].Instructions)
                {
                    newOut = TransferKnownSingleFprs(ins, newOut);
                }

                if (newIn != inFacts[b] || newOut != outFacts[b])
                {
                    inFacts[b] = newIn;
                    outFacts[b] = newOut;
                    changed = true;
                }
            }
        }

        var blockIn = new Dictionary<string, KnownSingleFprs>(blockCount, comparer);
        for (var i = 0; i < blockCount; i++)
        {
            blockIn.TryAdd(blocks[i].Label, inFacts[i]);
        }

        return new KnownSingleFprFacts(blockIn);
    }

    /// <summary>One instruction's effect on the known-single facts.</summary>
    internal static KnownSingleFprs TransferKnownSingleFprs(IrInstruction ins, KnownSingleFprs facts)
    {
        switch (ins)
        {
            case IrAssign assign:
                return facts.Copy(assign.Destination, assign.Value);
            case IrBinary bin:
                return bin.Op switch
                {
                    "frsp" or "frsp_noni" => facts.Set(bin.Destination, single: true, rounded: true),
                    "fneg" or "fabs" => facts.Copy(bin.Destination, bin.Left),
                    _ => facts.Set(bin.Destination, single: false, rounded: false)
                };
            case IrLoad load:
                return facts.Set(load.Destination, load.SizeBytes == 4, rounded: false);
            case IrResolvedLoad load:
                return facts.Set(load.Destination, load.SizeBytes == 4, rounded: false);
            case IrResolvedLoadPair pair:
                return facts
                    .Set(pair.FirstDestination, pair.ElementSizeBytes == 4, rounded: false)
                    .Set(pair.SecondDestination, pair.ElementSizeBytes == 4, rounded: false);
            case IrCall call:
                {
                    if (IsGuestCallTarget(call.Target) || FpscrWriterTargets.Contains(call.Target))
                    {
                        // A callee (including the save/restore thunks) is a context boundary,
                        // and an FPSCR write can change the host flush mode.
                        return KnownSingleFprs.None;
                    }

                    // The scalar arithmetic table is always expanded inline with no context
                    // sync, so those targets only redefine their destination.
                    if (!InlineScalarCallSpecs.ContainsKey(call.Target))
                    {
                        var effect = AnalyzeGuestHelperEffect(call);
                        if (effect.BoundaryFlags != GuestCallBoundaryFlags.None)
                        {
                            return KnownSingleFprs.None;
                        }

                        facts = new(facts.Single & ~effect.FprWriteMask, facts.Rounded & ~effect.FprWriteMask);
                    }

                    if (string.IsNullOrWhiteSpace(call.Destination))
                    {
                        return facts;
                    }

                    var produced = KnownSingleProducerTargets.Contains(call.Target);
                    return facts.Set(call.Destination, produced, produced);
                }
            case IrIndirectCall:
            case IrUndefined:
                return KnownSingleFprs.None;
            case IrPhi phi:
                {
                    // The emitter drops phis and works on base registers, so a phi that only
                    // merges versions of its own register is the block-entry join already
                    // applied; anything else is treated as a fresh unknown value.
                    var destinationBit = KnownSingleFprBit(phi.Destination);
                    if (destinationBit < 0)
                    {
                        return facts;
                    }

                    foreach (var source in phi.Sources.Values)
                    {
                        if (KnownSingleFprBit(source) != destinationBit)
                        {
                            return facts.Set(phi.Destination, single: false, rounded: false);
                        }
                    }

                    return facts;
                }
            default:
                // Anything else that defines an FPR (e.g. a paired-single psq load) is unknown.
                foreach (var definition in IrRegisterDataFlow.Definitions(ins))
                {
                    facts = facts.Set(definition, single: false, rounded: false);
                }

                return facts;
        }
    }

    private static int KnownSingleFprBit(string? name) =>
        name is not null && ClassifyRegister(name, out var index) == GuestRegisterClass.Fpr ? index : -1;

    /// <summary>
    /// The paired tag check is redundant with the analysis (paired producers never yield a known
    /// single value) and only keeps the two from ever disagreeing silently.
    /// </summary>
    private static bool IsScalarOperand(IrValue value, IReadOnlyDictionary<string, bool> localPaired) =>
        !IsPairedFloatValue(value, localPaired);

    /// <summary>Whether an operand of the instruction being emitted is exactly a float.</summary>
    private static bool IsKnownSingleOperand(IrValue value, IReadOnlyDictionary<string, bool> localPaired) =>
        _knownSingleFprsBefore.IsSingle(value) && IsScalarOperand(value, localPaired);

    // Shadow singles (ppc_isa_float.h, "Shadow singles"; docs/8-player/50-float-emulation.md). Beside
    // every resident FPR local fN the body declares a float local fsN. Each definition that makes fN
    // known single (lfs, single-precision arithmetic, frsp, a move or sign op of a known single) also
    // writes fsN with the float fN.d is the exact widening of; the double is still written, so
    // every other reader is unchanged and the host compiler drops the widening nobody reads. Where
    // both operands of fadds/fsubs/fmuls/fdivs are known single the op runs in float on the shadows
    // (PpcShadow*Inline), and stfs of a known single stores the shadow's bits (*Single store forms).
    // Only resident bodies have the locals; the context-addressed emission keeps the double forms.
    // The translate command's --no-shadow-singles option turns the whole thing off (a command-line
    // option, so the step provenance sees it; an environment variable would not be recorded).

    /// <summary>Process-wide setting, from the command line (Translator.Cli: --no-shadow-singles clears it).</summary>
    public static bool ShadowSinglesEnabled { get; set; } = true;

    /// <summary>Per-thread override of <see cref="ShadowSinglesEnabled"/>, for the code generation tests.</summary>
    [ThreadStatic]
    internal static bool? ShadowSinglesOverride;

    private static bool ShadowSinglesConfigured => ShadowSinglesOverride ?? ShadowSinglesEnabled;

    /// <summary>
    /// The context-addressed primary body of a state-free leaf variant is rewritten by the leaf register
    /// cache (<c>ctx->fpr[N]</c> becomes <c>cached_fN</c>) and the cache pass declares the shadows for these
    /// FPRs (bit N = fN), so the shadows work there too. Zero outside that emission.
    /// </summary>
    [ThreadStatic]
    private static uint _ctxShadowFprMask;

    private static bool ShadowSinglesActive =>
        ShadowSinglesConfigured && (_activeResidency is not null || _ctxShadowFprMask != 0);

    /// <summary>The float forms of the single-precision ops, taking and returning shadows (ppc_isa_float.h).</summary>
    private static readonly Dictionary<string, string> ShadowSingleHelpers = new(StringComparer.OrdinalIgnoreCase)
    {
        ["PPC_Fadds"] = "PpcShadowFaddsInline",
        ["PPC_Fsubs"] = "PpcShadowFsubsInline",
        ["PPC_Fmuls"] = "PpcShadowFmulsInline",
        ["PPC_Fdivs"] = "PpcShadowFdivsInline"
    };

    /// <summary>The shadow local of FPR <paramref name="index"/>: <c>fs0</c>..<c>fs31</c>.</summary>
    internal static string FprShadowSingleName(int index) => "fs" + index.ToString(System.Globalization.CultureInfo.InvariantCulture);

    /// <summary>The shadow local of an FPR destination or operand name, null for anything else.</summary>
    private static string? ShadowSingleOf(string? registerName)
    {
        var bit = KnownSingleFprBit(registerName);
        if (bit < 0)
        {
            return null;
        }

        // Without residency only the leaf-cached FPRs have a shadow local.
        if (_activeResidency is null && (_ctxShadowFprMask & (1u << bit)) == 0)
        {
            return null;
        }

        return FprShadowSingleName(bit);
    }

    /// <summary>
    /// Whether an operand of the instruction being emitted can be read from its shadow local:
    /// shadows are active, the operand has one, and it is a known single held as a scalar.
    /// </summary>
    private static bool IsShadowedSingleOperand(IrValue value, IReadOnlyDictionary<string, bool> localPaired) =>
        ShadowSinglesActive && IsKnownSingleOperand(value, localPaired) && ShadowSingleOf(value.RegisterName) is not null;

    /// <summary>
    /// The shadow-single spelling of a float32 memory helper: <c>FlatReadFloat32</c> becomes
    /// <c>FlatReadSingle</c>, <c>FlatWriteRamFloat32</c> becomes <c>FlatWriteRamSingle</c>, and so
    /// on (memory_access.h defines each).
    /// </summary>
    private static string SingleLoadHelper(string float32Helper) =>
        float32Helper.Replace("Float32", "Single", StringComparison.Ordinal);

    private static string SingleStoreHelper(string float32Helper) =>
        float32Helper.Replace("Float32", "Single", StringComparison.Ordinal);

    /// <summary>Appends <c>fsN = expression;</c> when shadows are active and the destination is an FPR.</summary>
    private static void AppendShadowSingle(StringBuilder sb, string pad, string? destination, string expression)
    {
        if (!ShadowSinglesActive)
        {
            return;
        }

        if (ShadowSingleOf(destination) is { } shadow)
        {
            sb.AppendLine($"{pad}{shadow} = {expression};");
        }
    }

    /// <summary>
    /// Emits a known-single definition through its shadow: <c>fsN = single; fN.d = widen(fsN);</c>.
    /// <paramref name="widen"/> is <c>static_cast&lt;double&gt;</c> for a rounded single (never a
    /// subnormal the host flush mode could read differently) and PpcWidenSingleExactInline for an
    /// lfs value. Returns false, emitting nothing, when the shadow cannot be used.
    /// </summary>
    private static bool TryEmitShadowSingleDefinition(
        StringBuilder sb, string pad, string? destination, string dest, string singleExpression, bool exactWiden)
    {
        if (!ShadowSinglesActive || ShadowSingleOf(destination) is not { } shadow)
        {
            return false;
        }

        sb.AppendLine($"{pad}{shadow} = {singleExpression};");
        sb.AppendLine(exactWiden
            ? $"{pad}{dest} = PpcWidenSingleExactInline({shadow});"
            : $"{pad}{dest} = static_cast<double>({shadow});");
        return true;
    }

    /// <summary>
    /// Whether an operand of the instruction being emitted is a single-precision result rounded in
    /// the current FP mode (see <see cref="KnownSingleFprs.Rounded"/>).
    /// </summary>
    private static bool IsRoundedSingleOperand(IrValue value, IReadOnlyDictionary<string, bool> localPaired) =>
        _knownSingleFprsBefore.IsRounded(value) && IsScalarOperand(value, localPaired);
}
