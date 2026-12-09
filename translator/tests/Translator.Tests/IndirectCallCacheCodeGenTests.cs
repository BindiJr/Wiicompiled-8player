using System;
using System.Collections.Generic;
using Translator.Core.Analysis;
using Translator.Core.Analysis.Representation;
using Translator.Core.Analysis.Ssa;
using Translator.Core.CodeGen;
using Translator.Core.Ir;
using Translator.Core.Representation;
using Xunit;

namespace Translator.Tests;

/// <summary>
/// Indirect call site inline caches (CxxLinearCodeGenerator.IndirectCallCache.cs): every bctrl and bctr site
/// gets its own block-scoped static cache and calls the cached invoker; --no-indirect-call-cache keeps the
/// plain invokers. The flush and reload around the site are the same either way.
/// </summary>
public sealed class IndirectCallCacheCodeGenTests
{
    private static string Emit(IrFunction function, bool cache)
    {
        var previous = CxxLinearCodeGenerator.IndirectCallCacheOverride;
        CxxLinearCodeGenerator.IndirectCallCacheOverride = cache;
        try
        {
            return new CxxLinearCodeGenerator().Emit(
                0x80001000u,
                new SsaTransformer().Convert(function),
                new FunctionAbiClassification(function.Name, ValueRepresentation.Void),
                new RepresentationEnvironment(new Dictionary<string, ValueRepresentation>()));
        }
        finally
        {
            CxxLinearCodeGenerator.IndirectCallCacheOverride = previous;
        }
    }

    private static IrFunction TwoCallsAndATailJump() => new("indirect_sites", "entry", new[]
    {
        new IrBasicBlock("entry", new IrInstruction[]
        {
            new IrBinary("r3", IrValue.Register("r3"), IrValue.Register("r4"), "add"),
            new IrIndirectCall(string.Empty, IrValue.Register("r12"), Array.Empty<IrValue>()),
            new IrBinary("r3", IrValue.Register("r3"), IrValue.Register("r4"), "add"),
            new IrIndirectCall(string.Empty, IrValue.Register("r12"), Array.Empty<IrValue>()),
            new IrIndirectJump(IrValue.Register("r3"))
        })
    });

    private static int Count(string text, string needle) => text.Split(needle, StringSplitOptions.None).Length - 1;

    [Fact]
    public void EverySiteGetsItsOwnCache()
    {
        var code = Emit(TwoCallsAndATailJump(), cache: true);

        Assert.Equal(3, Count(code, "static IndirectCallSiteCache indirect_site;"));
        Assert.Equal(2, Count(code, "InvokeIndirectCpuCached(r12, ctx, indirect_site);"));
        Assert.Equal(1, Count(code, "InvokeIndirectJumpCached(r3, ctx, indirect_site);"));
        Assert.DoesNotContain("InvokeIndirectCpu(r12, ctx);", code, StringComparison.Ordinal);
        Assert.DoesNotContain("InvokeIndirectJump(r3, ctx);", code, StringComparison.Ordinal);
        // The site keeps its flush before and reload after.
        var flush = code.IndexOf("ctx->gpr[3] = r3;", StringComparison.Ordinal);
        var call = code.IndexOf("InvokeIndirectCpuCached(r12, ctx, indirect_site);", StringComparison.Ordinal);
        var reload = code.IndexOf("r3 = ctx->gpr[3];", call, StringComparison.Ordinal);
        Assert.True(flush > 0 && call > flush && reload > call);
    }

    [Fact]
    public void OptionOffKeepsThePlainInvokers()
    {
        var code = Emit(TwoCallsAndATailJump(), cache: false);

        Assert.DoesNotContain("IndirectCallSiteCache", code, StringComparison.Ordinal);
        Assert.Equal(2, Count(code, "InvokeIndirectCpu(r12, ctx);"));
        Assert.Equal(1, Count(code, "InvokeIndirectJump(r3, ctx);"));
    }

    [Fact]
    public void BothFormsAreTheSameApartFromTheSites()
    {
        var on = Emit(TwoCallsAndATailJump(), cache: true);
        var off = Emit(TwoCallsAndATailJump(), cache: false);
        var normalized = on
            .Replace("static IndirectCallSiteCache indirect_site;", string.Empty, StringComparison.Ordinal)
            .Replace("InvokeIndirectCpuCached(r12, ctx, indirect_site);", "InvokeIndirectCpu(r12, ctx);", StringComparison.Ordinal)
            .Replace("InvokeIndirectJumpCached(r3, ctx, indirect_site);", "InvokeIndirectJump(r3, ctx);", StringComparison.Ordinal);
        static string Squash(string s) => string.Join("\n", Array.FindAll(
            Array.ConvertAll(s.Split('\n'), l => l.Trim()), l => l.Length > 0 && l != "{" && l != "}"));
        Assert.Equal(Squash(off), Squash(normalized));
    }
}
