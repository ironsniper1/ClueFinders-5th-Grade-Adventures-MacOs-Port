// Applies the engine's own prototypes to the game functions named by ApplyEngineNames.java. Their plate keeps
// the DLL export's demangled signature ("public: virtual int __thiscall OMTrinket::overlaps(class OMRect const &)const").
// Types: class/struct X * or & -> pointer to the structure X (from /classes, else any category, else void *);
// primitives map to Ghidra's built-ins; function pointers -> void *. A class returned or passed by value,
// varargs, or an unknown type -> the function is skipped.
// Guards: the calling convention must be __thiscall/__stdcall/__cdecl/__fastcall; for callee-cleans
// conventions the parameter sizes must equal the function's stack purge (ret N) when Ghidra knows it.
// A function matched by the fuzzy tier is applied only when that purge check could be made.
// Then every entry of every <Class>_vtbl is re-typed with the current prototype of the function in its slot
// (field names kept), so virtual calls get the prototypes too.
// args: [dry]
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.data.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import java.util.*;
import java.util.regex.*;

public class ApplyEngineSignatures extends GhidraScript {
    DataTypeManager dtm;
    Map<String, DataType> structByName = new HashMap<>();

    DataType prim(String t) {
        switch (t) {
            case "void": return VoidDataType.dataType;
            case "char": case "signed char": return CharDataType.dataType;
            case "unsigned char": return UnsignedCharDataType.dataType;
            case "short": return ShortDataType.dataType;
            case "unsigned short": case "wchar_t": return UnsignedShortDataType.dataType;
            case "int": return IntegerDataType.dataType;
            case "unsigned int": return UnsignedIntegerDataType.dataType;
            case "long": return LongDataType.dataType;
            case "unsigned long": return UnsignedLongDataType.dataType;
            case "bool": return BooleanDataType.dataType;
            case "float": return FloatDataType.dataType;
            case "double": return DoubleDataType.dataType;
            case "__int64": return LongLongDataType.dataType;
            case "unsigned __int64": return UnsignedLongLongDataType.dataType;
        }
        return null;
    }

    /** null = cannot express */
    DataType type(String t) {
        t = t.trim().replaceAll("\\s+const\\b", "").replaceAll("^const\\s+", "").replaceAll("\\s+volatile\\b", "").trim();
        if (t.contains("(")) return t.endsWith("*") || t.contains("*)") ? new PointerDataType(VoidDataType.dataType, dtm) : null;
        int ptr = 0;
        while (t.endsWith("*") || t.endsWith("&")) { ptr++; t = t.substring(0, t.length() - 1).trim(); t = t.replaceAll("\\s+const$", "").trim(); }
        DataType base;
        Matcher m = Pattern.compile("^(?:class|struct|union|enum)\\s+(\\w+)$").matcher(t);
        if (m.matches()) {
            base = structByName.get(m.group(1));
            if (t.startsWith("enum") && ptr == 0) return IntegerDataType.dataType;
            if (base == null) { if (ptr == 0) return null; base = VoidDataType.dataType; }
            else if (ptr == 0) return null;   // by value
        } else {
            base = prim(t);
            if (base == null) return null;
        }
        DataType r = base;
        for (int i = 0; i < ptr; i++) r = new PointerDataType(r, dtm);
        return r;
    }

    List<String> splitArgs(String s) {
        List<String> out = new ArrayList<>(); int depth = 0; StringBuilder cur = new StringBuilder();
        for (char c : s.toCharArray()) {
            if (c == '(' || c == '<') depth++;
            if (c == ')' || c == '>') depth--;
            if (c == ',' && depth == 0) { out.add(cur.toString().trim()); cur.setLength(0); } else cur.append(c);
        }
        if (cur.length() > 0) out.add(cur.toString().trim());
        return out;
    }

    @Override
    protected void run() throws Exception {
        boolean dry = getScriptArgs().length > 0 && getScriptArgs()[0].equals("dry");
        dtm = currentProgram.getDataTypeManager();
        dtm.getAllStructures().forEachRemaining(s -> {
            if (s.getName().endsWith("_vtbl")) return;
            DataType old = structByName.get(s.getName());
            if (old == null || s.getCategoryPath().getPath().equals("/classes")) structByName.put(s.getName(), s);
        });
        Pattern sig = Pattern.compile("(?:public|protected|private):\\s*(?:static\\s+|virtual\\s+)?(.*?)\\s*(__thiscall|__cdecl|__stdcall|__fastcall)\\s+[\\w:~]+?(?:operator\\s*[^\\s(]+)?\\((.*)\\)\\s*(?:const\\s*)?$");
        int applied = 0, skippedType = 0, skippedPurge = 0, skippedFuzzy = 0, skippedParse = 0, ctorDtor = 0, failed = 0, shown = 0;
        for (Function f : currentProgram.getFunctionManager().getFunctions(true)) {
            String pc = f.getComment();
            if (pc == null || !pc.contains("Engine name:")) continue;
            // the signature follows "instructions);" up to "; was"
            String flat = pc.replaceAll("\\s+", " ");
            int a = flat.indexOf("instructions); "), b = a < 0 ? -1 : flat.indexOf("; was ", a + 15);
            if (a < 0) { skippedParse++; continue; }
            String s = (b > a ? flat.substring(a + 15, b) : flat.substring(a + 15)).trim();
            Matcher m = sig.matcher(s);
            if (!m.matches()) { skippedParse++; if (shown++ < 8) printf("SIG unparsed %s: %s%n", f.getName(true), s); continue; }
            String ret = m.group(1).trim(), cc = m.group(2), args = m.group(3).trim();
            if (ret.isEmpty()) {   // constructors and destructors: no written return type
                ctorDtor++;
                // an MSVC constructor returns this in EAX, and callers use it; a destructor returns nothing
                String cn = f.getParentNamespace().getName();
                ret = f.getName().startsWith("~") || !structByName.containsKey(cn) ? "void" : "class " + cn + " *";
            }
            boolean fuzzy = flat.contains("matched by fuzzy");
            DataType rt = type(ret);
            List<DataType> pts = new ArrayList<>();
            boolean ok = rt != null;
            if (ok && !args.equals("void") && !args.isEmpty()) {
                for (String x : splitArgs(args)) { if (x.equals("...")) { ok = false; break; } DataType t = type(x); if (t == null) { ok = false; break; } pts.add(t); }
            }
            if (!ok) { skippedType++; continue; }
            int bytes = 0; for (DataType t : pts) bytes += Math.max(4, (t.getLength() + 3) & ~3);
            int purge = f.getStackPurgeSize();
            boolean calleeCleans = cc.equals("__thiscall") || cc.equals("__stdcall");
            boolean checked = calleeCleans && purge != Function.UNKNOWN_STACK_DEPTH_CHANGE && purge != Function.INVALID_STACK_DEPTH_CHANGE;
            if (checked && purge != bytes) { skippedPurge++; if (shown++ < 30) printf("SIG purge %s: ret %d, prototype %d (%s)%n", f.getName(true), purge, bytes, s); continue; }
            if (fuzzy && !checked) { skippedFuzzy++; continue; }
            if (!dry) {
                try {
                    String ccName = cc.equals("__thiscall") && !(f.getParentNamespace() instanceof GhidraClass) ? "__fastcall" : cc;
                    if (cc.equals("__thiscall") && f.getParentNamespace().isGlobal()) { failed++; continue; }
                    List<ParameterImpl> ps = new ArrayList<>();
                    for (int i = 0; i < pts.size(); i++) {
                        String nm = "param_" + (i + 1);
                        for (Parameter q : f.getParameters()) if (!q.isAutoParameter() && q.getOrdinal() == i && q.getName() != null && !q.getName().startsWith("param_")) nm = q.getName();
                        ps.add(new ParameterImpl(nm, pts.get(i), currentProgram));
                    }
                    f.updateFunction(cc.equals("__thiscall") ? "__thiscall" : ccName, new ReturnParameterImpl(rt, currentProgram), ps,
                        Function.FunctionUpdateType.DYNAMIC_STORAGE_FORMAL_PARAMS, true, SourceType.USER_DEFINED);
                } catch (Exception e) { failed++; if (shown++ < 40) printf("SIG failed %s: %s%n", f.getName(true), e.getMessage()); continue; }
            }
            applied++;
        }
        printf("SIG applied=%d skippedType=%d skippedPurge=%d skippedFuzzyUnchecked=%d unparsed=%d ctorDtor=%d failed=%d%s%n",
            applied, skippedType, skippedPurge, skippedFuzzy, skippedParse, ctorDtor, failed, dry ? " (dry)" : "");
        if (dry) return;
        // refresh vtable entry prototypes
        SymbolTable st = currentProgram.getSymbolTable();
        int entries = 0;
        List<Structure> vts = new ArrayList<>();
        dtm.getAllStructures().forEachRemaining(x -> { if (x.getName().endsWith("_vtbl")) vts.add(x); });
        for (Structure vs : vts) {
            String cls = vs.getName().substring(0, vs.getName().length() - 5);
            Address va = null;
            for (Symbol sym : st.getGlobalSymbols("vtable_" + cls)) va = sym.getAddress();
            if (va == null) continue;
            for (DataTypeComponent c : vs.getDefinedComponents()) {
                Function f;
                try { f = getFunctionAt(toAddr(getInt(va.add(c.getOffset())) & 0xffffffffL)); } catch (Exception e) { continue; }
                if (f == null) continue;
                if (f.isThunk() && f.getThunkedFunction(true) != null) f = f.getThunkedFunction(true);
                if (f.getSignatureSource() != SourceType.USER_DEFINED) continue;
                FunctionDefinitionDataType fd = new FunctionDefinitionDataType(f, false);
                fd.setCategoryPath(new CategoryPath("/classes/vfuncs"));
                fd.setName(cls + "_" + c.getFieldName());
                DataType added = dtm.addDataType(fd, DataTypeConflictHandler.REPLACE_HANDLER);
                vs.replaceAtOffset(c.getOffset(), new PointerDataType(added, dtm), 4, c.getFieldName(), c.getComment());
                entries++;
            }
        }
        printf("SIG vtableEntriesRetyped=%d%n", entries);
    }
}
