// Reader / disassembler for compiled "trinkets" engine scripts (*.mps) used by
// ClueFinders' 4th Grade Adventures (The Learning Company, 1998).
// Format reversed from 4THADV32.EXE: FUN_0047bdf4 (file reader), FUN_00478676 (symbol record),
// FUN_0047e585 (source compiler), FUN_0047e2dc (block close / jump patching).
using System;
using System.Collections.Generic;
using System.IO;
using System.Text;

namespace Cf4 {

public class MpsSymbol {
    public int Index;
    public int Kind;        // [6] 0 = identifier, 1 = literal, 4 = compound expression (others seen: see notes)
    public int Type;        // [7] 0/2 = none/string, 3 = int (procedures: value = instruction index), 4 = float
    public long IntValue;   // type 3
    public string FloatText; // type 4 (stored as text, parsed with atof)
    public int F5, F4, F0, F3;
    public string Name;     // source text of the token / expression
    public string Postfix;  // compound: RPN template ('s' = operand, 't' = term) ; procedures: "+<pc>"
    public ushort[] Operands; // compound: operand symbol indices
}

public class MpsInstr { public int Op; public int Arg; }

public class MpsScript {
    public string Path;
    public bool BigEndian;
    public List<MpsInstr> Code = new List<MpsInstr>();
    public ushort[] Words;
    public Dictionary<int, MpsSymbol> Symbols = new Dictionary<int, MpsSymbol>();
    public int SymbolCount;

    byte[] b; int p;
    uint U32() { uint v = BigEndian ? (uint)(b[p] << 24 | b[p+1] << 16 | b[p+2] << 8 | b[p+3])
                                     : (uint)(b[p] | b[p+1] << 8 | b[p+2] << 16 | b[p+3] << 24); p += 4; return v; }
    ushort U16() { ushort v = BigEndian ? (ushort)(b[p] << 8 | b[p+1]) : (ushort)(b[p] | b[p+1] << 8); p += 2; return v; }
    string Str() { uint l = U32(); if (l == 0xFFFFFFFF) return null; string s = TextEncoding.GetString(b, p, (int)l); p += (int)l; return s; }

    // Script text is Mac Roman on disc. Latin-1 maps every byte 1:1, so decompile -> edit -> compile is
    // lossless; decompiled .src.mps files are written in this encoding too.
    public static readonly Encoding TextEncoding = Encoding.GetEncoding(28591);

    public static MpsScript Load(string path) {
        var s = new MpsScript { Path = path, b = File.ReadAllBytes(path) };
        s.Parse(); return s;
    }

    void Parse() {
        if (b.Length == 0 || (b[0] != 1 && b[0] != 2)) throw new InvalidDataException("not a compiled script (first byte " + (b.Length > 0 ? b[0].ToString() : "EOF") + "); probably plain-text source");
        BigEndian = b[0] == 1; p = 1;
        uint n = U32();
        for (int i = 0; i < n; i++) { int op = b[p++]; Code.Add(new MpsInstr { Op = op, Arg = (short)U16() }); }
        uint nw = U32(); Words = new ushort[nw];
        for (int i = 0; i < nw; i++) Words[i] = U16();
        SymbolCount = (int)U32();
        for (int i = 3; i < SymbolCount; i++) {
            var y = new MpsSymbol { Index = i };
            y.Kind = (int)U32(); y.Type = (int)U32();
            if (y.Type == 3) y.IntValue = (int)U32();
            else if (y.Type == 4) { int l = U16(); y.FloatText = Encoding.ASCII.GetString(b, p, l); p += l; }
            y.F5 = (int)U32(); y.F4 = (int)U32(); y.F0 = (int)U32(); y.F3 = (int)U32();
            y.Name = Str(); y.Postfix = Str();
            uint c = U32();
            if (c != 0xFFFFFFFF) { y.Operands = new ushort[c]; for (int k = 0; k < c; k++) y.Operands[k] = U16(); }
            Symbols[i] = y;
        }
        if (p != b.Length) throw new InvalidDataException(string.Format("{0} trailing bytes at 0x{1:X}", b.Length - p, p));
    }

    public string Sym(int i) {
        MpsSymbol y;
        if (Symbols.TryGetValue(i, out y)) return y.Name ?? ("<sym" + i + ">");
        return i >= 0 && i < BuiltinNames.Length ? BuiltinNames[i] : "$" + i;
    }

    // Symbols 0..2 are created by the engine (FUN_00485ee1) and never stored in the file.
    // SYSTEM has the value "WIN"; RESULT receives the result of a bare command (e.g. RandomNumber 1 6).
    public static readonly string[] BuiltinNames = { "SYSTEM", "RECEIVER", "RESULT" };

    // Highest symbol index referenced by symbol i, following operand links (kinds 2-4).
    public int MaxRef(int i, Dictionary<int, int> memo) {
        int r;
        if (memo.TryGetValue(i, out r)) return r;
        r = i; memo[i] = r;
        MpsSymbol y;
        if (Symbols.TryGetValue(i, out y) && y.Operands != null && (y.Kind == 2 || y.Kind == 3 || y.Kind == 4)) {
            int n = y.Kind == 3 ? Math.Min(y.Operands.Length, y.F0 + 1) : y.Operands.Length;
            for (int k = 0; k < n; k++) if (y.Operands[k] != 0xFFFF) r = Math.Max(r, MaxRef(y.Operands[k], memo));
        }
        memo[i] = r;
        return r;
    }

    public List<int> Statement(int wordPos) {
        var r = new List<int>();
        for (int i = wordPos; i >= 0 && i < Words.Length && Words[i] != 0xFFFF; i++) r.Add(Words[i]);
        return r;
    }
    public string StatementText(int wordPos) {
        var parts = new List<string>();
        foreach (var w in Statement(wordPos)) parts.Add(Sym(w));
        return string.Join(" ", parts.ToArray());
    }
}

public static class MpsOps {
    // Emitted opcodes. Names marked ? are inferred from the compiler, not yet confirmed in the interpreter.
    public static readonly Dictionary<int, string> Names = new Dictionary<int, string> {
        {0x06,"call"}, {0x07,"procedure"}, {0x08,"for.init"}, {0x09,"for.cond"}, {0x0A,"branch_false"},
        {0x0B,"jump"}, {0x0C,"if"}, {0x0D,"end"}, {0x0E,"say"}, {0x0F,"return"}, {0x11,"else"},
        {0x12,"assign"}, {0x13,"drop"}, {0x15,"cmd"}, {0x16,"wait"}, {0x17,"idle"}, {0x18,"schedule"},
        {0x19,"exit"}, {0x1A,"suspend"}, {0x1B,"resume"}, {0x1C,"pause"}, {0x1D,"debug"},
        {0x23,"set"}, {0x24,"get"}, {0x25,"yield"}, {0x28,"play"}, {0x2D,"relay"}, {0x2E,"quit"},
    };
    // opcodes whose operand is an instruction index rather than a word-stream offset
    public static bool ArgIsPc(int op) { return op == 0x0A || op == 0x0B; }
    public static bool NoArg(int op) { return op == 0x0D || op == 0x0F; }
    public static string Name(int op) { string n; return Names.TryGetValue(op, out n) ? n : string.Format("op_{0:X2}", op); }
}

// Rebuilds source text in the original syntax (see INSTALL\COM.MPS, AUTORUN.MPS, SORTER.MPS):
//   procedure name args / [ ... ] ; if cond / [ ... ] / else / [ ... ] ; for var from to / [ ... ]
//   x=Class args ; play obj method args ; set obj prop value ; get obj prop args resultVar ; call p ; relay "x.mps"
public class MpsDecompiler {
    readonly MpsScript s;
    readonly StringBuilder sb = new StringBuilder();
    public int Unstructured;
    public MpsDecompiler(MpsScript s) { this.s = s; }

    static readonly Dictionary<int, string> Kw = new Dictionary<int, string> {
        {0x06,"call"}, {0x0E,"say"}, {0x13,"drop"}, {0x16,"wait"}, {0x17,"idle"}, {0x18,"schedule"},
        {0x19,"exit"}, {0x1A,"suspend"}, {0x1B,"resume"}, {0x1C,"pause"}, {0x1D,"debug"},
        {0x23,"set"}, {0x24,"get"}, {0x25,"yield"}, {0x28,"play"}, {0x2D,"relay"}, {0x2E,"quit"},
    };

    void Line(int ind, string text, int pc) {
        sb.Append(new string(' ', ind * 2)).Append(text);
        sb.Append('\n');
    }
    void Raw(int ind, int pc, string why) {
        var i = s.Code[pc];
        Unstructured++;
        Line(ind, string.Format(";?? pc{0} {1} {2} ({3})", pc, MpsOps.Name(i.Op),
            MpsOps.ArgIsPc(i.Op) ? "-> " + i.Arg : MpsOps.NoArg(i.Op) ? "" : s.StatementText(i.Arg), why), pc);
    }
    MpsInstr At(int pc) { return pc >= 0 && pc < s.Code.Count ? s.Code[pc] : null; }

    // Array initializers ("name=[v1 v2 v3") run at compile time and emit no instructions; their only trace
    // is the parent symbol (f4 = first element index > parent index, f5 = count) and typed element symbols.
    // They are re-emitted just before the first statement that creates a symbol newer than the parent, so a
    // recompile recreates the same symbol order.
    // pc -> initializer lines to emit before it, keyed by the symbol index they were created at
    readonly SortedDictionary<int, SortedDictionary<int, string>> initAt = new SortedDictionary<int, SortedDictionary<int, string>>();

    void PlanInitializers() {
        var byName = new Dictionary<string, MpsSymbol>();
        foreach (var y in s.Symbols.Values) if (y.Name != null && !byName.ContainsKey(y.Name)) byName[y.Name] = y;
        // 5th Grade: an array whose name has a named index ("kCharEntryID.ICLUE1=[...") is a kind-2 parent; each
        // element is a kind-2 path symbol immediately followed by a kind-0 symbol of the same name holding the value.
        var valueByName = new Dictionary<string, MpsSymbol>();
        foreach (var y in s.Symbols.Values) if (y.Kind == 0 && y.Name != null && y.Postfix != null && !valueByName.ContainsKey(y.Name)) valueByName[y.Name] = y;
        var memo = new Dictionary<int, int>();
        // highest symbol index each instruction's statement touches, as a running maximum in code order
        var maxAt = new int[s.Code.Count];
        int run = 2;
        for (int pc = 0; pc < s.Code.Count; pc++) {
            var ins = s.Code[pc];
            if (!MpsOps.ArgIsPc(ins.Op) && !MpsOps.NoArg(ins.Op))
                foreach (var w in s.Statement(ins.Arg)) run = Math.Max(run, s.MaxRef(w, memo));
            maxAt[pc] = run;
        }
        foreach (var y in s.Symbols.Values) {
            if ((y.Kind != 0 && y.Kind != 2) || y.F5 <= 0 || y.F4 <= y.Index) continue;
            bool named = y.Kind == 2;
            int step = named ? 2 : 1;
            var kids = new List<MpsSymbol>();
            for (int k = 1; k <= y.F5; k++) {
                MpsSymbol c;
                var dict = named ? valueByName : byName;
                if (!dict.TryGetValue(y.Name + "." + k, out c) || c.Postfix == null) { kids = null; break; }
                kids.Add(c);
            }
            if (kids == null) continue;
            // An array may be initialised by several statements (element numbering continues across them);
            // each run of consecutively-created elements is one statement.
            int startK = 0;
            while (startK < kids.Count) {
                int endK = startK + 1;
                while (endK < kids.Count && kids[endK].Index == kids[endK - 1].Index + step) endK++;
                var vals = new List<string>();
                for (int k = startK; k < endK; k++) vals.Add(InitValue(kids[k]));
                int key = startK == 0 ? y.Index : kids[startK].Index;
                int at = s.Code.Count;
                for (int pc = 0; pc < s.Code.Count; pc++) if (maxAt[pc] > key) { at = pc; break; }
                SortedDictionary<int, string> l;
                if (!initAt.TryGetValue(at, out l)) initAt[at] = l = new SortedDictionary<int, string>();
                l[key] = y.Name + "=[" + string.Join(" ", vals.ToArray());
                startK = endK;
            }
        }
        Initializers = 0; foreach (var l in initAt.Values) Initializers += l.Count;
    }
    public int Initializers;

    // Element value as an initializer token: bare when it is a plain number, quoted otherwise (the compiler
    // strips the quotes and re-derives the type from the first character, so both forms give the same symbol).
    static string InitValue(MpsSymbol c) {
        return System.Text.RegularExpressions.Regex.IsMatch(c.Postfix, @"^[+-]?[0-9.]+$") ? c.Postfix : "\"" + c.Postfix + "\"";
    }

    void FlushInit(int pc, int ind) {
        while (initAt.Count > 0) {
            int first = -1; foreach (var k in initAt.Keys) { first = k; break; }
            if (first > pc) break;
            foreach (var line in initAt[first].Values) Line(ind, line, -1);
            initAt.Remove(first);
        }
    }

    public string Run() {
        sb.AppendFormat(";{0}  (decompiled from compiled trinkets script)\n", System.IO.Path.GetFileName(s.Path));
        sb.Append(";array initializers are written \"name=[v1 v2 ...\" with no closing bracket, as the engine's compiler expects\n\n");
        PlanInitializers();
        Block(0, s.Code.Count, 0, -1, -1);
        FlushInit(int.MaxValue, 0);
        return sb.ToString();
    }

    void Open(int ind) { Line(ind, "[", -1); }
    void Close(int ind) { Line(ind, "]", -1); }

    // loopCond/loopEnd: pc of the enclosing for.cond and first pc after the loop (for break/continue)
    void Block(int start, int end, int ind, int loopCond, int loopEnd) {
        int pc = start;
        while (pc < end) {
            var i = s.Code[pc];
            FlushInit(pc, ind);
            switch (i.Op) {
            case 0x07: {
                int ret = pc + 1;
                while (ret < s.Code.Count && s.Code[ret].Op != 0x0F && s.Code[ret].Op != 0x07) ret++;
                if (pc > 0) Line(0, "", pc);
                Line(ind, "procedure " + s.StatementText(i.Arg), pc);
                Open(ind);
                Block(pc + 1, Math.Min(ret, end), ind + 1, -1, -1);
                Close(ind);
                pc = (ret < s.Code.Count && s.Code[ret].Op == 0x0F) ? ret + 1 : ret;
                continue;
            }
            case 0x08: {
                var c = At(pc + 1); var br = At(pc + 2);
                if (c != null && c.Op == 0x09 && br != null && br.Op == 0x0A && br.Arg > pc + 2 && br.Arg <= end) {
                    int t = br.Arg; var back = At(t - 1);
                    Line(ind, "for " + s.StatementText(i.Arg), pc);
                    Open(ind);
                    int bodyEnd = (back != null && back.Op == 0x0B && back.Arg == pc + 1) ? t - 1 : t;
                    Block(pc + 3, bodyEnd, ind + 1, pc + 1, t);
                    Close(ind);
                    pc = t; continue;
                }
                Raw(ind, pc, "for without cond/branch"); pc++; continue;
            }
            case 0x0C: {
                var br = At(pc + 1);
                if (br != null && br.Op == 0x0A && br.Arg > pc + 1 && br.Arg <= end) {
                    int t = br.Arg; var last = At(t - 1); var atT = At(t);
                    Line(ind, "if " + s.StatementText(i.Arg), pc);
                    Open(ind);
                    if (last != null && last.Op == 0x0D) {
                        Block(pc + 2, t - 1, ind + 1, loopCond, loopEnd);
                        Close(ind);
                        pc = t; continue;
                    }
                    if (last != null && last.Op == 0x0B && last.Arg > t && last.Arg <= end && atT != null && atT.Op == 0x0D) {
                        Block(pc + 2, t - 1, ind + 1, loopCond, loopEnd);
                        Close(ind);
                        Line(ind, "else", t);
                        Open(ind);
                        Block(t + 1, last.Arg, ind + 1, loopCond, loopEnd);
                        Close(ind);
                        pc = last.Arg; continue;
                    }
                    Block(pc + 2, t, ind + 1, loopCond, loopEnd);
                    Close(ind);
                    Raw(ind, pc, "if block end not recognised");
                    pc = t; continue;
                }
                Raw(ind, pc, "if without branch"); pc++; continue;
            }
            case 0x0B:
                if (loopEnd >= 0 && i.Arg == loopEnd) { Line(ind, "break", pc); pc++; continue; }
                if (loopCond >= 0 && i.Arg == loopCond) { Line(ind, "continue", pc); pc++; continue; }
                Raw(ind, pc, "stray jump"); pc++; continue;
            case 0x12: {
                var w = s.Statement(i.Arg);
                if (w.Count >= 1) {
                    var rhs = new List<string>();
                    int from = 1;
                    if (w.Count == 3 && w[1] == w[2]) from = 2; // zero-arg constructor: class name repeated
                    for (int k = from; k < w.Count; k++) rhs.Add(s.Sym(w[k]));
                    // 5th Grade: "x=&value" marks the target (symbol field F3 = 1), e.g. joni=&character.1
                    MpsSymbol tgt;
                    string amp = s.Symbols.TryGetValue(w[0], out tgt) && tgt.F3 == 1 ? "&" : "";
                    Line(ind, s.Sym(w[0]) + "=" + amp + string.Join(" ", rhs.ToArray()), pc);
                } else Raw(ind, pc, "empty assignment");
                pc++; continue;
            }
            case 0x15:
                Line(ind, s.StatementText(i.Arg), pc); pc++; continue;
            default: {
                string kw;
                if (Kw.TryGetValue(i.Op, out kw)) {
                    string rest = s.StatementText(i.Arg);
                    Line(ind, rest.Length > 0 ? kw + " " + rest : kw, pc);
                } else Raw(ind, pc, "unhandled opcode");
                pc++; continue;
            }
            }
        }
    }
}

public static class MpsDump {
    public static string Disassemble(MpsScript s) {
        var sb = new StringBuilder();
        var procAt = new Dictionary<int, string>();
        foreach (var y in s.Symbols.Values) if (y.Type == 3 && y.Kind == 0 && y.Postfix != null && y.Postfix.StartsWith("+")) procAt[(int)y.IntValue] = y.Name;

        sb.AppendFormat("; {0}\n; {1}-endian, {2} instructions, {3} words, {4} symbols\n\n",
            System.IO.Path.GetFileName(s.Path), s.BigEndian ? "big" : "little", s.Code.Count, s.Words.Length, s.SymbolCount);
        for (int pc = 0; pc < s.Code.Count; pc++) {
            var ins = s.Code[pc];
            string lbl; if (procAt.TryGetValue(pc, out lbl)) sb.AppendFormat("\n{0}:\n", lbl);
            string arg;
            if (MpsOps.NoArg(ins.Op)) arg = "";
            else if (MpsOps.ArgIsPc(ins.Op)) arg = "-> " + ins.Arg;
            else arg = string.Format("[w{0}] {1}", ins.Arg, s.StatementText(ins.Arg));
            sb.AppendFormat("{0,5}  {1:X2} {2,-13} {3}\n", pc, ins.Op, MpsOps.Name(ins.Op), arg);
        }
        sb.Append("\n; ---- symbols ----\n");
        foreach (var y in s.Symbols.Values) {
            sb.AppendFormat("; {0,4} kind={1} type={2}", y.Index, y.Kind, y.Type);
            if (y.Type == 3) sb.AppendFormat(" int={0}", y.IntValue);
            if (y.Type == 4) sb.AppendFormat(" float={0}", y.FloatText);
            sb.AppendFormat(" f5={0} f4={1} f0={2} f3={3}  {4}", y.F5, y.F4, y.F0, y.F3, y.Name);
            if (y.Postfix != null) sb.AppendFormat("   rpn='{0}'", y.Postfix);
            if (y.Operands != null && y.Operands.Length > 0) sb.Append("  ops=[" + string.Join(",", Array.ConvertAll(y.Operands, o => o.ToString())) + "]");
            sb.Append('\n');
        }
        return sb.ToString();
    }
}
}
