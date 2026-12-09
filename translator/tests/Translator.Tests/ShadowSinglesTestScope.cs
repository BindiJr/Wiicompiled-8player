using System;
using Translator.Core.CodeGen;

namespace Translator.Tests;

/// <summary>
/// Runs an emission with the shadow singles (CxxLinearCodeGenerator.KnownSingleFpr.cs) off, so tests about
/// the double float forms keep asserting those; the shadow forms have their own tests in
/// <see cref="KnownSingleFprCodeGenTests"/>. The override is per thread, so parallel test classes do not
/// disturb one another.
/// </summary>
internal static class ShadowSinglesTestScope
{
    public static string WithDoubleForms(Func<string> emit)
    {
        var previous = CxxLinearCodeGenerator.ShadowSinglesOverride;
        CxxLinearCodeGenerator.ShadowSinglesOverride = false;
        try
        {
            return emit();
        }
        finally
        {
            CxxLinearCodeGenerator.ShadowSinglesOverride = previous;
        }
    }
}
