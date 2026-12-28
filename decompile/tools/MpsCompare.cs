// Structural comparison of two compiled .mps files. Fields the Mac compiler left uninitialised (and the
// interpreter never reads) are ignored: the operand of 0D/0F instructions and the unused third operand slot
// of a one-pipe kind-3 symbol ("Name|p").
using System;
using System.Collections.Generic;
using System.Text;

namespace Cf4 {
public static class MpsCompare {
    public static List<string> Diff(MpsScript a, MpsScript b, int max) {
        var d = new List<string>();
        Action<string> add = s => { if (d.Count < max) d.Add(s); };
        if (a.Code.Count != b.Code.Count) add(string.Format("instruction count {0} vs {1}", a.Code.Count, b.Code.Count));
        for (int i = 0; i < Math.Min(a.Code.Count, b.Code.Count); i++) {
            var x = a.Code[i]; var y = b.Code[i];
            bool argIgnored = x.Op == 0x0D || x.Op == 0x0F;
            if (x.Op != y.Op || (!argIgnored && x.Arg != y.Arg))
                add(string.Format("pc {0}: {1:X2} {2} vs {3:X2} {4}   [{5}] vs [{6}]", i, x.Op, x.Arg, y.Op, y.Arg,
                    MpsOps.ArgIsPc(x.Op) || MpsOps.NoArg(x.Op) ? "" : a.StatementText(x.Arg), MpsOps.ArgIsPc(y.Op) || MpsOps.NoArg(y.Op) ? "" : b.StatementText(y.Arg)));
        }
        if (a.Words.Length != b.Words.Length) add(string.Format("word count {0} vs {1}", a.Words.Length, b.Words.Length));
        for (int i = 0; i < Math.Min(a.Words.Length, b.Words.Length); i++)
            if (a.Words[i] != b.Words[i]) { add(string.Format("word {0}: {1} ({2}) vs {3} ({4})", i, a.Words[i], a.Sym(a.Words[i]), b.Words[i], b.Sym(b.Words[i]))); }
        if (a.SymbolCount != b.SymbolCount) add(string.Format("symbol count {0} vs {1}", a.SymbolCount, b.SymbolCount));
        for (int i = 3; i < Math.Min(a.SymbolCount, b.SymbolCount); i++) {
            var x = a.Symbols[i]; var y = b.Symbols[i];
            var why = new List<string>();
            if (x.Name != y.Name) why.Add("name '" + x.Name + "' vs '" + y.Name + "'");
            if (x.Kind != y.Kind) why.Add("kind " + x.Kind + " vs " + y.Kind);
            if (x.Type != y.Type) why.Add("type " + x.Type + " vs " + y.Type);
            if (x.Type == 3 && x.IntValue != y.IntValue) why.Add("int " + x.IntValue + " vs " + y.IntValue);
            if (x.Type == 4 && x.FloatText != y.FloatText) why.Add("float '" + x.FloatText + "' vs '" + y.FloatText + "'");
            if (x.F5 != y.F5) why.Add("f5 " + x.F5 + " vs " + y.F5);
            if (x.F4 != y.F4) why.Add("f4 " + x.F4 + " vs " + y.F4);
            if (x.F0 != y.F0) why.Add("f0 " + x.F0 + " vs " + y.F0);
            if (x.F3 != y.F3) why.Add("f3 " + x.F3 + " vs " + y.F3);
            if (x.Postfix != y.Postfix) why.Add("str '" + x.Postfix + "' vs '" + y.Postfix + "'");
            var xo = x.Operands; var yo = y.Operands;
            if ((xo == null) != (yo == null) || (xo != null && xo.Length != yo.Length)) why.Add("ops count");
            else if (xo != null) {
                int n = xo.Length; if (x.Kind == 3 && x.F0 == 1) n = 2;
                for (int k = 0; k < n; k++) if (xo[k] != yo[k]) { why.Add("ops[" + k + "] " + xo[k] + " vs " + yo[k]); break; }
            }
            if (why.Count > 0) add("sym " + i + " (" + x.Name + "): " + string.Join(", ", why.ToArray()));
        }
        return d;
    }
}
}
