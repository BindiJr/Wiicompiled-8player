using System;
using System.Text;

namespace Translator.Core.CodeGen;

public sealed partial class CxxLinearCodeGenerator
{
    // Indirect call site inline caches (docs/8-player/50-float-emulation.md, "Translator: next win").
    // Every bctrl (IrIndirectCall) and bctr (IrIndirectJump) site gets its own function-local static
    // IndirectCallSiteCache (runtime/include/guest_abi/dispatch.h), constant-initialized so it needs no
    // guard. The runtime remembers the last unguarded record the site dispatched to; a site that keeps
    // calling one target skips the shared hash-table lookup. Same calls in the same order: the raw
    // dispatch table never changes after Finalize. The translate command's --no-indirect-call-cache
    // option emits the plain InvokeIndirectCpu / InvokeIndirectJump calls instead.

    /// <summary>Process-wide setting, from the command line (Translator.Cli: --no-indirect-call-cache clears it).</summary>
    public static bool IndirectCallCacheEnabled { get; set; } = true;

    /// <summary>Per-thread override of <see cref="IndirectCallCacheEnabled"/>, for the code generation tests.</summary>
    [ThreadStatic]
    internal static bool? IndirectCallCacheOverride;

    private static bool IndirectCallCacheConfigured => IndirectCallCacheOverride ?? IndirectCallCacheEnabled;

    private static void EmitIndirectCallSite(StringBuilder sb, string pad, string invoker, string target)
    {
        if (!IndirectCallCacheConfigured)
        {
            sb.AppendLine($"{pad}{invoker}({target}, ctx);");
            return;
        }
        // A block of its own, so every site's static has the same name without clashing.
        sb.AppendLine($"{pad}{{");
        sb.AppendLine($"{pad}    static IndirectCallSiteCache indirect_site;");
        sb.AppendLine($"{pad}    {invoker}Cached({target}, ctx, indirect_site);");
        sb.AppendLine($"{pad}}}");
    }
}
