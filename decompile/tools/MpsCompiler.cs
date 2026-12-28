// Compiler for trinkets engine scripts (.mps source -> compiled .mps), ClueFinders' 4th Grade.
// A port of the engine's own source compiler in 4THADV32.EXE so that output matches the shipped files:
//   FUN_0047e585 statement / FUN_0047e40c line / FUN_0047e447 token / FUN_0047e2dc block close
//   FUN_0047ebaa + FUN_0047ea40/ea86/eacc expression -> reversed postfix ("s#tt") + operand list
//   FUN_00486365 find-or-create symbol (+ array child scan) / FUN_00478f73 token classifier
//   FUN_00486288 compound symbols / FUN_00485fe5 array element / FUN_004794e2 value assignment
// Differences from the engine (all deliberate): comments may follow code on a line; the uninitialised
// operands the Mac compiler left in 0D/0F instructions and in 1-pipe kind-3 symbols are written as 0;
// a zero-argument constructor ("x=RWorldPort") has its class name repeated, matching every shipped file.
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Text;
using System.Text.RegularExpressions;

namespace Cf4 {

public class MpsCompileError : Exception {
    public MpsCompileError(int line, string msg) : base("line " + line + ": " + msg) { }
}

public class CSym {
    public int Kind = 5, Type, F5, F4, F0 = -1, F3;
    public long Int;
    public double Dbl;
    public string Name, Str;
    public short[] Ops;
}

public class MpsCompiler {
    // keyword -> compile code (table at 004eb7fc; each code is read from the previous slot)
    static readonly string[] KwNames = { "if", "else", "call", "for", "procedure", "break", "continue", "yield", "play", "set", "get",
        "suspend", "resume", "drop", "schedule", "idle", "wait", "pause", "relay", "say", "exit", "debug", "quit" };
    static readonly int[] KwCodes = { 0x01, 0x11, 0x06, 0x02, 0x04, 0x03, 0x05, 0x25, 0x28, 0x23, 0x24,
        0x1A, 0x1B, 0x13, 0x18, 0x17, 0x16, 0x1C, 0x2D, 0x0E, 0x19, 0x1D, 0x2E };
    const string Ops1 = "+-<>=#", Ops2 = "*/\\%@^!", Ops3 = "~$";

    readonly List<CSym> T = new List<CSym>();
    readonly List<int[]> code = new List<int[]>();   // {op, arg}
    readonly List<ushort> words = new List<ushort>();
    readonly Stack<int> blocks = new Stack<int>();
    string[] lines; int li; int lineNo;

    public static byte[] CompileFile(string path) { return new MpsCompiler().Compile(File.ReadAllText(path, MpsScript.TextEncoding)); }

    public byte[] Compile(string src) {
        try { return CompileInner(src); }
        catch (MpsCompileError) { throw; }
        catch (Exception e) { throw new MpsCompileError(lineNo, e.GetType().Name + ": " + e.Message + " in: " + (lineNo > 0 && lineNo <= lines.Length ? lines[lineNo - 1].Trim() : "")); }
    }

    byte[] CompileInner(string src) {
        foreach (var n in MpsScript.BuiltinNames) FindOrCreate(n);
        T[0].Str = "WIN"; T[0].F0 = 3; T[0].Type = 2; T[0].F3 = 1; T[1].F3 = -1;
        words.Add(0); words.Add(1); words.Add(2);
        lines = src.Replace("\r\n", "\n").Replace('\r', '\n').Split('\n');
        li = 0;
        while (true) {
            int r = Statement();
            if (r == 0) break;                       // EOF
            if (r == -1) throw new MpsCompileError(lineNo, "unexpected ']'");
        }
        if (blocks.Count != 0) throw new MpsCompileError(lineNo, "unclosed block");
        return Write();
    }

    // ---------------------------------------------------------------- lines and tokens
    // Next non-blank, non-comment line (comment stripped), or null at EOF.
    string NextLine() {
        while (li < lines.Length) {
            string l = StripComment(lines[li++]); lineNo = li;
            if (l.Trim().Length > 0) return l;
        }
        return null;
    }
    static string StripComment(string l) {
        char q = '\0';
        for (int i = 0; i < l.Length; i++) {
            char c = l[i];
            if (q != '\0') { if (c == q) q = '\0'; }
            else if (c == '"' || c == '\'') q = c;
            else if (c == ';') return l.Substring(0, i);
        }
        return l;
    }
    // FUN_0047cb94: token length; stops at control/space/>=0x7f (and '=' when stopAtEq) outside quotes.
    static int TokenLen(string s, int p, bool stopAtEq, out bool endedAtEq) {
        bool sq = false, dq = false; int n = 0; endedAtEq = false;
        while (p + n < s.Length) {
            char c = s[p + n];
            if (c < 0x20) break;
            if (c >= 0x7f) { if (!sq && !dq) break; }
            else if (c == '"') { if (!sq) dq = !dq; }
            else if (c == '\'') { if (!dq) sq = !sq; }
            else if (c == ' ' && !sq && !dq) break;
            else if (c == '=' && stopAtEq && !sq && !dq) { endedAtEq = true; break; }
            n++;
        }
        if (sq || dq) throw new InvalidDataException("unterminated quote in: " + s.Substring(p));
        return n;
    }
    static List<string> Tokens(string s, int p) {
        var r = new List<string>();
        while (true) {
            while (p < s.Length && (s[p] <= ' ' || s[p] >= 0x7f)) p++;
            if (p >= s.Length) break;
            bool eq; int n = TokenLen(s, p, false, out eq);
            if (n == 0) { p++; continue; }
            r.Add(s.Substring(p, n)); p += n;
        }
        return r;
    }

    // ---------------------------------------------------------------- statements (FUN_0047e585)
    // returns 1 = statement compiled, 0 = EOF, -1 = ']'
    int Statement() {
        string l = NextLine();
        if (l == null) return 0;
        string t = l.Trim();
        if (t == "[") {
            int r;
            while ((r = Statement()) == 1) { }
            if (r == 0) throw new MpsCompileError(lineNo, "missing ']'");
            return 1;
        }
        if (t == "]") return -1;
        if (t.StartsWith("include ")) throw new MpsCompileError(lineNo, "include is not supported; paste the file in");

        int p = 0; while (p < l.Length && l[p] <= ' ') p++;
        bool eq; int n = TokenLen(l, p, true, out eq);
        string first = l.Substring(p, n);
        if (eq) { Assignment(l, first, p + n + 1); return 1; }

        for (int k = 0; k < KwNames.Length; k++) {
            if (first != KwNames[k]) continue;   // engine: prefix match followed by a char < '!' == whole-token match
            Keyword(KwCodes[k], l, p + n);
            return 1;
        }
        Emit(0x15, 0);
        Line(Tokens(l, p), false);
        return 1;
    }

    void Assignment(string l, string name, int p) {
        int v = FindOrCreate(name);
        if (p < l.Length && l[p] == '[') { ArrayInit(v, l, p + 1); return; }
        Emit(0x12, 0);
        words.Add((ushort)v);
        if (p < l.Length && l[p] == '&') { p++; T[v].F3 = 1; }
        var toks = Tokens(l, p);
        // zero-arg constructor (class names: RWorldPort, RQueue, OMMultiTrinket...; not ALLCAPS like RESULT)
        if (toks.Count == 1 && Regex.IsMatch(toks[0], "^[A-Z][A-Za-z0-9_]*$") && Regex.IsMatch(toks[0], "[a-z]")) toks.Add(toks[0]);
        Line(toks, false);
    }

    // name=[v1 v2 ...   (FUN_0047e585 '[' branch). A trailing ']' token or suffix is accepted and ignored.
    void ArrayInit(int parent, string l, int p) {
        var toks = Tokens(l, p);
        if (toks.Count > 0 && toks[toks.Count - 1] == "]") toks.RemoveAt(toks.Count - 1);
        else if (toks.Count > 0 && toks[toks.Count - 1].EndsWith("]") && !toks[toks.Count - 1].EndsWith("\"]")) toks[toks.Count - 1] = toks[toks.Count - 1].TrimEnd(']');
        foreach (var tok in toks) {
            int child = NextChild(parent);
            if (T[child].Kind == 2) {
                // 5th Grade: element of a named-index array ("kCharEntryID.ICLUE1=[..."): the value goes into a
                // new plain symbol of the same name, created right after the kind-2 path symbol
                var v = new CSym { Name = T[child].Name, Kind = 0 };
                T.Add(v); child = T.Count - 1;
            }
            Assign(T[child], ValueText(tok));
        }
    }

    // value of a temporary symbol built from an initializer token (FUN_004785ec + FUN_004798d2)
    string ValueText(string tok) {
        char c = tok[0];
        if (c == '"' || c == '\'') return tok.Length >= 2 ? tok.Substring(1, tok.Length - 2) : "";
        if (IsNumStart(c) || c == '?') return tok;
        if (tok.IndexOf('|') >= 0 || (tok.IndexOf('.') >= 0 && !AllNumericParts(tok)))
            throw new MpsCompileError(lineNo, "array initializer value '" + tok + "' must be a literal or plain name");
        return tok;                                   // plain identifier: its own name (string)
    }

    void Keyword(int kc, string l, int p) {
        blocks.Push(code.Count);                      // FUN_0047c877
        bool block = false, proc = false;
        switch (kc) {
            case 1: Emit(0x0C, 0); Emit(0x0A, 0); block = true; break;
            case 2: Emit(0x08, 0); Emit(0x09, 0); Emit(0x0A, 0); block = true; break;
            case 3: Emit(0x0B, -1); break;
            case 4: Emit(0x07, 0); proc = true; block = true; break;
            case 5: Emit(0x0B, -2); break;
            case 0x11: block = true; Emit(0x11, 0); break;
            default: Emit(kc, 0); break;
        }
        Line(Tokens(l, p), proc);
        if (block) {
            int r = Statement();
            if (r == 0) throw new MpsCompileError(lineNo, "block body missing");
            if (r == -1) throw new MpsCompileError(lineNo, "unexpected ']'");
        }
        CloseBlock();
    }

    // FUN_0047e40c: encode tokens, then the 0xFFFF terminator
    void Line(List<string> toks, bool proc) {
        bool first = true;
        foreach (var tok in toks) {
            int w = TokenWord(tok);
            if (proc && first) Assign(T[w], "+" + (code.Count - 1));   // procedure symbol = its pc (FUN_0047e4bd)
            first = false;
        }
        words.Add(0xFFFF);
    }

    void Emit(int op, int arg) { code.Add(new[] { op, arg == 0 ? words.Count : arg }); }

    // FUN_0047e2dc
    void CloseBlock() {
        if (blocks.Count == 0) return;
        int s = blocks.Pop();
        switch (code[s][0]) {
            case 0x07: code.Add(new[] { 0x0F, 0 }); break;
            case 0x08: {
                int cont = s + 1, pc = code.Count;
                for (int i = cont; i < pc; i++) {
                    if (code[i][1] == -2) code[i][1] = cont;
                    if (code[i][1] == -1) code[i][1] = pc + 1;
                }
                code.Add(new[] { 0x0B, cont });
                code[s + 2][1] = code.Count;
                break;
            }
            case 0x0C:
                code.Add(new[] { 0x0D, 0 });
                code[s + 1][1] = code.Count;
                break;
            case 0x11:
                if (s == 0 || code[s - 1][0] != 0x0D) throw new MpsCompileError(lineNo, "else without if");
                code[s][0] = 0x0D;
                code[s - 1][0] = 0x0B; code[s - 1][1] = code.Count;
                break;
        }
    }

    // ---------------------------------------------------------------- tokens and expressions
    readonly List<short> exprOps = new List<short>();
    readonly StringBuilder rpn = new StringBuilder();   // built reversed, like the engine's backwards buffer

    // FUN_0047e447
    int TokenWord(string tok) {
        // 4th Grade engine limit is 0x7f; the TLC Launcher's start.mps (5th Grade disc) has a 160-char token
        if (tok.Length == 0 || tok.Length > 0x3ff) throw new MpsCompileError(lineNo, "bad token length: " + tok);
        exprOps.Clear(); rpn.Clear();
        // 5th Grade (Windows compiler): a lone "!" after a class name ("x=RWorldPort !") is a plain symbol
        if (tok == "!") { int bang = FindOrCreate(tok); words.Add((ushort)bang); return bang; }
        Split(tok, Ops1, 1);
        string post = Reverse(rpn.ToString());
        int w;
        if (post.Length > 0 && post[0] == 's') w = Compound(tok, post);
        else if (exprOps.Count > 0) w = exprOps[0];
        else throw new MpsCompileError(lineNo, "cannot encode token: " + tok);
        words.Add((ushort)w);
        return w;
    }
    static string Reverse(string s) { var a = s.ToCharArray(); Array.Reverse(a); return new string(a); }
    void Push(char c) { rpn.Append(c); }

    // FUN_0047ebaa: split at depth-0 operators of 'set' outside quotes; level 1/2/3 callbacks
    void Split(string s, string set, int level) {
        var segs = new List<Tuple<char, string>>();
        int depth = 0; char q = '\0'; char prevOp = '\0'; int start = 0;
        for (int i = 0; i < s.Length; i++) {
            char c = s[i];
            if (c == '"' || c == '\'') { if (q == '\0') q = c; else if (c == q) q = '\0'; }
            else if (c == '(') depth++;
            else if (c == ')') { depth--; if (depth < 0) throw new MpsCompileError(lineNo, "unbalanced ')' in " + s); }
            else if (depth == 0 && q == '\0' && set.IndexOf(c) >= 0) {
                if (i == start) {
                    if (prevOp != '\0') throw new MpsCompileError(lineNo, "missing operand in " + s);
                    if (Ops3.IndexOf(c) < 0) Push('z');
                } else segs.Add(Tuple.Create(prevOp, s.Substring(start, i - start)));
                prevOp = c; start = i + 1;
            }
        }
        if (depth != 0 || q != '\0') throw new MpsCompileError(lineNo, "unbalanced parentheses/quotes in " + s);
        if (start < s.Length) segs.Add(Tuple.Create(prevOp, s.Substring(start)));
        foreach (var seg in segs) {
            if (level == 1) { Split(seg.Item2, Ops2, 2); }
            else if (level == 2) { Split(seg.Item2, Ops3, 3); }
            else Leaf(seg.Item2);
            if (seg.Item1 != '\0') { Push(seg.Item1); Push('s'); }
        }
    }

    // FUN_0047eacc (operator push for the segment is done by the caller loop above)
    void Leaf(string t) {
        if (t[0] == '(') {
            if (t[t.Length - 1] != ')') throw new MpsCompileError(lineNo, "bad parentheses: " + t);
            Split(t.Substring(1, t.Length - 2), Ops1, 1);
            return;
        }
        exprOps.Add((short)FindOrCreate(t));
        Push('t');
    }

    // FUN_00486288 (kind 4). The engine compares the expression text with strcmp while the token is still
    // embedded in the source line (not NUL-terminated), so it never finds a match: every occurrence of a
    // compound expression gets its own symbol (verified: none of the 3,987 shipped compounds is reused).
    int Compound(string text, string post) {
        var y = new CSym { Kind = 4, Name = text, Str = post, Ops = exprOps.ToArray(), F0 = exprOps.Count };
        T.Add(y);
        return T.Count - 1;
    }

    // ---------------------------------------------------------------- symbols
    int Lookup(string name) { for (int i = 0; i < T.Count; i++) if (T[i].Name == name) return i; return -1; }

    // FUN_00486365
    int FindOrCreate(string name) {
        int i = Lookup(name);
        if (i >= 0) return i;
        var y = new CSym { Name = name };
        Classify(y);
        if (y.Kind == 5) y.Kind = 0;
        for (int k = 0; k < T.Count; k++) {
            var c = T[k];
            if (c.Kind != 0 || c.Name.Length <= name.Length || !c.Name.StartsWith(name, StringComparison.Ordinal)) continue;
            if (c.Name.LastIndexOf('.') != name.Length) continue;
            if (y.F4 == 0) y.F4 = k;
            int v = AtoI(c.Name.Substring(name.Length + 1));
            if (y.F5 < v) y.F5 = v;
        }
        T.Add(y);
        return T.Count - 1;
    }

    static bool IsNumStart(char c) { return (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '+'; }
    static bool AllNumericParts(string n) {
        var parts = n.Split('.');
        for (int i = 1; i < parts.Length; i++) { if (parts[i].Length == 0 || !IsNumStart(parts[i][0])) return false; }
        return true;
    }

    // FUN_00478f73
    void Classify(CSym y) {
        string n = y.Name;
        int bar = n.IndexOf('|');
        if (bar >= 0) {
            y.Kind = 3; y.F0 = 0; y.Ops = new short[3];
            y.Ops[0] = (short)FindOrCreate(n.Substring(0, bar));
            int bar2 = n.IndexOf('|', bar + 1);
            if (bar2 >= 0) {
                y.Ops[1] = bar2 == bar + 1 ? (short)-1 : (short)FindOrCreate(n.Substring(bar + 1, bar2 - bar - 1));
                y.F0++; bar = bar2;
            }
            y.F0++;
            y.Ops[y.F0] = (short)FindOrCreate(n.Substring(bar + 1));
            return;
        }
        char c = n[0];
        bool num = IsNumStart(c);
        if (num || c == '"' || c == '\'' || c == '?') {
            y.Kind = 1; y.F0 = n.Length;
            if (num) { y.Dbl = ScanF(n); y.Type = 4; IntCheck(y); } else y.Type = 2;
            return;
        }
        int dot = n.IndexOf('.');
        if (dot >= 0) {
            var parts = n.Substring(dot + 1).Split('.');
            int numeric = 0;
            foreach (var p in parts) if (p.Length > 0 && IsNumStart(p[0])) numeric++;
            if (numeric == parts.Length) { y.Kind = 0; y.F0 = -1; return; }
            y.Kind = 2; y.F0 = parts.Length; y.Ops = new short[parts.Length];
            for (int i = parts.Length - 1; i >= 0; i--) y.Ops[i] = (short)FindOrCreate(parts[i]);
            return;
        }
        y.Kind = 0;
    }

    // FUN_004794e2 for a plain variable with a value string
    void Assign(CSym y, string text) {
        if (y.Kind != 0) return;
        y.Str = text; y.F0 = text.Length;
        if (text.Length > 0 && IsNumStart(text[0])) { y.Dbl = ScanF(text); y.Type = 4; IntCheck(y); }
        else y.Type = 2;
    }

    // FUN_00478f13
    static void IntCheck(CSym y) {
        if (y.Type == 4 && y.F0 < 11 && y.Dbl <= 2e9 && y.Dbl >= -2e9) {
            long t = (long)y.Dbl;
            if (t == y.Dbl) { y.Int = t; y.Type = 3; }
        }
    }

    static double ScanF(string s) {   // sscanf("%lf")
        var m = Regex.Match(s, @"^[+-]?(\d+\.?\d*|\.\d+)([eE][+-]?\d+)?");
        double d;
        return m.Success && double.TryParse(m.Value, NumberStyles.Float, CultureInfo.InvariantCulture, out d) ? d : 0;
    }
    static int AtoI(string s) {
        var m = Regex.Match(s, @"^\s*[+-]?\d+"); int v;
        return m.Success && int.TryParse(m.Value, out v) ? v : 0;
    }

    // FUN_00485fe5
    int NextChild(int parent) {
        var p = T[parent];
        if (p.F5 == 0) p.F4 = T.Count;
        p.F5++;
        string name = p.Name + "." + p.F5;
        int i = Lookup(name);
        if (i >= 0) return i;
        var y = new CSym { Name = name };
        Classify(y);
        if (y.Kind == 5) y.Kind = 0;
        T.Add(y);
        return T.Count - 1;
    }

    // ---------------------------------------------------------------- output (big-endian, like the shipped files)
    byte[] Write() {
        var ms = new MemoryStream();
        Action<uint> u32 = v => { ms.WriteByte((byte)(v >> 24)); ms.WriteByte((byte)(v >> 16)); ms.WriteByte((byte)(v >> 8)); ms.WriteByte((byte)v); };
        Action<int> u16 = v => { ms.WriteByte((byte)(v >> 8)); ms.WriteByte((byte)v); };
        Action<string> str = s => {
            if (s == null) { u32(0xFFFFFFFF); return; }
            var b = MpsScript.TextEncoding.GetBytes(s); u32((uint)b.Length); ms.Write(b, 0, b.Length);
        };
        ms.WriteByte(1);
        u32((uint)code.Count);
        foreach (var c in code) { ms.WriteByte((byte)c[0]); u16(c[1]); }
        u32((uint)words.Count);
        foreach (var w in words) u16(w);
        u32((uint)T.Count);
        for (int i = 3; i < T.Count; i++) {
            var y = T[i];
            u32((uint)y.Kind); u32((uint)y.Type);
            if (y.Type == 3) u32((uint)y.Int);
            else if (y.Type == 4) { var f = Encoding.ASCII.GetBytes(FormatG15(y.Dbl)); u16(f.Length); ms.Write(f, 0, f.Length); }
            u32((uint)y.F5); u32((uint)y.F4); u32((uint)y.F0); u32((uint)y.F3);
            str(y.Name); str(y.Str);
            if (y.Ops == null) u32(0xFFFFFFFF);
            else { u32((uint)y.Ops.Length); foreach (var o in y.Ops) u16(o); }
        }
        return ms.ToArray();
    }

    // printf("%.15g")
    public static string FormatG15(double d) {
        string s = d.ToString("G15", CultureInfo.InvariantCulture);
        if (s.Contains("E")) {
            var m = Regex.Match(s, @"^(-?[\d.]+)E([+-])(\d+)$");
            if (m.Success) s = m.Groups[1].Value + "e" + m.Groups[2].Value + m.Groups[3].Value.PadLeft(2, '0');
        }
        return s;
    }
}
}
