// Types and names the fields and globals that hold objects the program creates itself (5THAD32.EXE).
// In every function that calls operator_new, the decompiler's pcode is followed from a call to a class
// constructor (Class::ctor_or_dtor, from MsvcClasses.java) whose `this` comes from operator_new: the
// new pointer (or the constructor's result, which is the same pointer) is tracked through casts, copies
// and the null-check merge to where it is stored:
//   - a field of the function's own `this` (offset from the start of the object; the base structure
//     that holds that offset gets the change)  -> field type <Class> *, name <class> if still field_0x..
//   - a global                                  -> type <Class> *, name g_<class> if still DAT_..
// A field or global that receives objects of several classes gets their nearest common base, or is left
// alone if there is none. Names: a leading R / OM before a capital is dropped (RGraph -> graph,
// OMAnimation -> animation), Class_004cb288 -> obj_004cb288; duplicates in one structure get _2, _3 ...
// args: <outDir> [dry]   writes <outDir>/new_objects.txt
import ghidra.app.decompiler.*;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.data.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.pcode.*;
import ghidra.program.model.symbol.*;
import java.io.*;
import java.util.*;

public class TypeNewObjects extends GhidraScript {
    DataTypeManager dtm;
    CategoryPath cat = new CategoryPath("/classes");
    Map<String, Structure> structs = new HashMap<>();
    Map<String, String> baseOf = new HashMap<>();   // class -> base class (from super_ at offset 0)
    // target -> class -> evidence
    Map<String, Map<String, List<String>>> votes = new TreeMap<>();

    Long thisOffset(Varnode v, HighVariable thisVar, int depth) {
        if (v == null || depth > 10) return null;
        if (thisVar != null && v.getHigh() == thisVar) return 0L;
        PcodeOp d = v.getDef();
        if (d == null) return null;
        switch (d.getOpcode()) {
            case PcodeOp.CAST: case PcodeOp.COPY: return thisOffset(d.getInput(0), thisVar, depth + 1);
            case PcodeOp.PTRSUB: case PcodeOp.INT_ADD: {
                Varnode k = d.getInput(1);
                if (!k.isConstant()) return null;
                Long b = thisOffset(d.getInput(0), thisVar, depth + 1);
                return b == null ? null : b + k.getOffset();
            }
            case PcodeOp.PTRADD: {
                Varnode i = d.getInput(1), s = d.getInput(2);
                if (!i.isConstant() || !s.isConstant()) return null;
                Long b = thisOffset(d.getInput(0), thisVar, depth + 1);
                return b == null ? null : b + i.getOffset() * s.getOffset();
            }
        }
        return null;
    }
    Address globalAddr(Varnode v, int depth) {
        if (v == null || depth > 6) return null;
        if (v.isConstant()) return toAddr(v.getOffset());
        PcodeOp d = v.getDef();
        if (d == null) return null;
        if (d.getOpcode() == PcodeOp.CAST || d.getOpcode() == PcodeOp.COPY) return globalAddr(d.getInput(0), depth + 1);
        if (d.getOpcode() == PcodeOp.PTRSUB && d.getInput(0).isConstant() && d.getInput(0).getOffset() == 0 && d.getInput(1).isConstant()) return toAddr(d.getInput(1).getOffset());
        return null;
    }
    boolean fromNew(Varnode v, Function opNew, int depth) {
        if (v == null || depth > 6) return false;
        PcodeOp d = v.getDef();
        if (d == null) return false;
        if (d.getOpcode() == PcodeOp.CAST || d.getOpcode() == PcodeOp.COPY) return fromNew(d.getInput(0), opNew, depth + 1);
        if (d.getOpcode() == PcodeOp.MULTIEQUAL) { for (Varnode in : d.getInputs()) if (fromNew(in, opNew, depth + 1)) return true; return false; }
        if (d.getOpcode() == PcodeOp.CALL) return d.getInput(0).getAddress().equals(opNew.getEntryPoint()) || isThunkTo(d.getInput(0).getAddress(), opNew);
        return false;
    }
    boolean isThunkTo(Address a, Function target) {
        Function f = getFunctionAt(a);
        return f != null && f.isThunk() && f.getThunkedFunction(true) == target;
    }
    Function realCallee(PcodeOp op) {
        Function f = getFunctionAt(op.getInput(0).getAddress());
        if (f != null && f.isThunk()) f = f.getThunkedFunction(true);
        return f;
    }
    void vote(String target, String cls, String ev) {
        votes.computeIfAbsent(target, k -> new TreeMap<>()).computeIfAbsent(cls, k -> new ArrayList<>()).add(ev);
    }
    String shortName(String cls) {
        if (cls.startsWith("Class_")) return "obj_" + cls.substring(6);
        String s = cls;
        if (s.length() > 2 && s.startsWith("OM") && Character.isUpperCase(s.charAt(2))) s = s.substring(2);
        else if (s.length() > 1 && s.charAt(0) == 'R' && Character.isUpperCase(s.charAt(1))) s = s.substring(1);
        return Character.toLowerCase(s.charAt(0)) + s.substring(1);
    }
    List<String> chain(String c) { List<String> l = new ArrayList<>(); while (c != null && !l.contains(c)) { l.add(c); c = baseOf.get(c); } return l; }
    String commonBase(Collection<String> cs) {
        List<String> common = null;
        for (String c : cs) { List<String> ch = chain(c); if (common == null) common = new ArrayList<>(ch); else common.retainAll(ch); }
        return common == null || common.isEmpty() ? null : common.get(0);
    }
    // the innermost component of st that starts exactly at off, descending through base structures
    Object[] fieldAt(Structure st, int off) {
        for (int guard = 0; guard < 16; guard++) {
            DataTypeComponent hit = null;
            for (DataTypeComponent c : st.getDefinedComponents())
                if (c.getOffset() <= off && off < c.getOffset() + c.getLength()) { hit = c; break; }
            if (hit == null) return null;
            if (hit.getFieldName() != null && hit.getFieldName().startsWith("super_") && hit.getDataType() instanceof Structure) {
                off -= hit.getOffset(); st = (Structure) hit.getDataType(); continue;
            }
            return hit.getOffset() == off ? new Object[] { st, hit } : null;
        }
        return null;
    }

    @Override
    protected void run() throws Exception {
        String[] args = getScriptArgs();
        File out = new File(args[0]); out.mkdirs();
        boolean dry = args.length > 1 && args[1].equals("dry");
        dtm = currentProgram.getDataTypeManager();
        Category cc = dtm.getCategory(cat);
        for (DataType dt : cc.getDataTypes()) if (dt instanceof Structure && !dt.getName().endsWith("_vtbl")) {
            Structure s = (Structure) dt; structs.put(s.getName(), s);
            DataTypeComponent c0 = s.getNumDefinedComponents() > 0 ? s.getDefinedComponents()[0] : null;
            if (c0 != null && c0.getOffset() == 0 && c0.getFieldName() != null && c0.getFieldName().startsWith("super_")) baseOf.put(s.getName(), c0.getDataType().getName());
        }
        FunctionManager fm = currentProgram.getFunctionManager();
        Function opNew = null;
        for (Function f : fm.getFunctions(true)) if (f.getName().equals("operator_new") && !f.isThunk()) { opNew = f; break; }
        if (opNew == null) { printf("NEWOBJ no operator_new%n"); return; }
        Set<Function> users = new LinkedHashSet<>();
        Set<Address> entries = new HashSet<>(); entries.add(opNew.getEntryPoint());
        for (Function f : fm.getFunctions(true)) if (f.isThunk() && f.getThunkedFunction(true) == opNew) entries.add(f.getEntryPoint());
        for (Address e : entries) for (Reference r : getReferencesTo(e)) {
            Function f = fm.getFunctionContaining(r.getFromAddress());
            if (f != null && !f.isThunk()) users.add(f);
        }
        DecompInterface di = new DecompInterface(); di.openProgram(currentProgram);
        int decompiled = 0, ctorCalls = 0, stores = 0, makerCalls = 0;
        // rounds: functions that return a new object ("makers") are sources for their callers too
        Map<Function, String> makers = new HashMap<>();
        Set<Function> done = new HashSet<>();
        List<Function> todo = new ArrayList<>(users);
        for (int round = 0; round < 4 && !todo.isEmpty(); round++) {
        int makersBefore = makers.size();
        for (Function f : todo) {
            if (!done.add(f)) continue;
            if (monitor.isCancelled()) break;
            DecompileResults dr = di.decompileFunction(f, 60, monitor);
            HighFunction hf = dr.getHighFunction();
            if (hf == null) continue;
            decompiled++;
            Namespace ns = f.getParentNamespace();
            String myCls = ns != null && structs.containsKey(ns.getName()) ? ns.getName() : null;
            HighVariable thisVar = null;
            if (myCls != null && hf.getLocalSymbolMap().getNumParams() > 0) thisVar = hf.getLocalSymbolMap().getParamSymbol(0).getHighVariable();
            for (Iterator<PcodeOpAST> it = hf.getPcodeOps(); it.hasNext(); ) {
                PcodeOpAST op = it.next();
                if (op.getOpcode() != PcodeOp.CALL || op.getNumInputs() < 2) continue;
                Function g = realCallee(op);
                if (g == null) continue;
                String cls; Varnode obj;
                if (makers.containsKey(g)) {
                    cls = makers.get(g); obj = op.getOutput();
                    if (obj == null) continue;
                    makerCalls++;
                } else {
                    if (!g.getName().equals("ctor_or_dtor") || g.getParentNamespace() == null) continue;
                    cls = g.getParentNamespace().getName();
                    if (!structs.containsKey(cls)) continue;
                    obj = op.getInput(1);
                    if (!fromNew(obj, opNew, 0)) continue;
                    ctorCalls++;
                }
                // the values that are this object
                Set<Varnode> same = new HashSet<>();
                Deque<Varnode> work = new ArrayDeque<>();
                work.add(obj); if (op.getOutput() != null) work.add(op.getOutput());
                PcodeOp od = obj.getDef();   // the pointer as it came from operator_new
                while (od != null && (od.getOpcode() == PcodeOp.CAST || od.getOpcode() == PcodeOp.COPY)) { work.add(od.getInput(0)); od = od.getInput(0).getDef(); }
                while (!work.isEmpty()) {
                    Varnode v = work.poll();
                    if (!same.add(v)) continue;
                    for (Iterator<PcodeOp> di2 = v.getDescendants(); di2.hasNext(); ) {
                        PcodeOp u = di2.next();
                        int oc = u.getOpcode();
                        if ((oc == PcodeOp.CAST || oc == PcodeOp.COPY || oc == PcodeOp.MULTIEQUAL) && u.getOutput() != null) work.add(u.getOutput());
                    }
                }
                for (Varnode v : same) {
                    for (Iterator<PcodeOp> di2 = v.getDescendants(); di2.hasNext(); ) {
                        PcodeOp u = di2.next();
                        String ev = String.format("%s @ %s", f.getName(true), u.getSeqnum().getTarget());
                        if (u.getOpcode() == PcodeOp.RETURN && u.getNumInputs() > 1 && u.getInput(1) == v && !f.getName().equals("factory")) {
                            String had = makers.get(f);
                            makers.put(f, had == null || had.equals(cls) ? cls : "?");
                            continue;
                        }
                        if (u.getOpcode() == PcodeOp.STORE && u.getInput(2) == v) {
                            Long off = myCls == null ? null : thisOffset(u.getInput(1), thisVar, 0);
                            if (off != null) { vote("F|" + myCls + "|" + off, cls, ev); stores++; continue; }
                            Address ga = globalAddr(u.getInput(1), 0);
                            if (ga != null && currentProgram.getMemory().contains(ga) && !currentProgram.getMemory().getBlock(ga).isExecute()) { vote("G|" + ga, cls, ev); stores++; }
                        } else if ((u.getOpcode() == PcodeOp.COPY || u.getOpcode() == PcodeOp.INDIRECT) && u.getOutput() != null && u.getOutput().getAddress().isMemoryAddress() && u.getOutput().isPersistent()) {
                            vote("G|" + u.getOutput().getAddress(), cls, ev); stores++;
                        }
                    }
                }
            }
        }
        // next round: callers of new makers (a maker returning objects of several classes is dropped)
        makers.values().removeIf(c -> c.equals("?"));
        todo = new ArrayList<>();
        if (makers.size() == makersBefore) break;
        for (Function m : makers.keySet()) {
            Set<Address> es = new HashSet<>(); es.add(m.getEntryPoint());
            for (Address th : m.getFunctionThunkAddresses(true) == null ? new Address[0] : m.getFunctionThunkAddresses(true)) es.add(th);
            for (Address e : es) for (Reference r : getReferencesTo(e)) {
                Function c = fm.getFunctionContaining(r.getFromAddress());
                if (c != null && !c.isThunk()) { if (done.contains(c)) done.remove(c); todo.add(c); }
            }
        }
        }
        di.dispose();
        printf("NEWOBJ functions=%d decompiled=%d ctorCallsOnNew=%d makers=%d makerCalls=%d stores=%d targets=%d%n", done.size(), decompiled, ctorCalls, makers.size(), makerCalls, stores, votes.size());

        // apply
        PrintWriter rep = new PrintWriter(new FileWriter(new File(out, "new_objects.txt")));
        int fTyped = 0, fNamed = 0, gTyped = 0, gNamed = 0, mixed = 0, noField = 0;
        SymbolTable st = currentProgram.getSymbolTable();
        Listing listing = currentProgram.getListing();
        for (Map.Entry<String, Map<String, List<String>>> e : votes.entrySet()) {
            Set<String> cs = e.getValue().keySet();
            String cls = cs.size() == 1 ? cs.iterator().next() : commonBase(cs);
            String ev = e.getValue().values().iterator().next().get(0) + (e.getValue().values().stream().mapToInt(List::size).sum() > 1 ? " (+" + (e.getValue().values().stream().mapToInt(List::size).sum() - 1) + " more)" : "");
            if (cls == null) { mixed++; rep.printf("%-40s MIXED %s%n", e.getKey(), cs); continue; }
            Structure cs2 = structs.get(cls);
            DataType pt = new PointerDataType(cs2, dtm);
            String why = "holds a new " + cls + (cs.size() > 1 ? " (common base of " + cs + ")" : "") + ": " + ev;
            String[] k = e.getKey().split("\\|");
            if (k[0].equals("F")) {
                Structure owner = structs.get(k[1]);
                Object[] fa = fieldAt(owner, Integer.parseInt(k[2]));
                if (fa == null) { noField++; rep.printf("%-40s no 4-byte field there%n", e.getKey()); continue; }
                Structure hs = (Structure) fa[0]; DataTypeComponent c = (DataTypeComponent) fa[1];
                if (c.getLength() != 4) { noField++; rep.printf("%-40s field is %d bytes%n", e.getKey(), c.getLength()); continue; }
                String name = c.getFieldName();
                boolean rename = name == null || name.startsWith("field_0x");
                if (rename) {
                    String base = shortName(cls), nn = base; int n = 2;
                    Set<String> used = new HashSet<>();
                    for (DataTypeComponent x : hs.getDefinedComponents()) if (x.getFieldName() != null) used.add(x.getFieldName());
                    while (used.contains(nn)) nn = base + "_" + n++;
                    name = nn;
                }
                rep.printf("%-40s %s.%s +0x%x : %s *  (%s)%n", e.getKey(), hs.getName(), name, c.getOffset(), cls, why);
                if (!dry) {
                    hs.replaceAtOffset(c.getOffset(), pt, 4, name, (c.getComment() != null && !c.getComment().isEmpty() ? c.getComment() + "; " : "") + why);
                }
                fTyped++; if (rename) fNamed++;
            } else {
                Address ga = toAddr(k[1]);
                Symbol s = st.getPrimarySymbol(ga);
                String name = s == null ? null : s.getName();
                boolean rename = name == null || name.startsWith("DAT_");
                String nn = rename ? "g_" + shortName(cls) : name;
                if (rename) { int n = 2; String b = nn; while (!st.getGlobalSymbols(nn).isEmpty()) nn = b + "_" + n++; }
                rep.printf("%-40s %s : %s *  (%s)%n", e.getKey(), nn, cls, why);
                if (!dry) {
                    try {
                        listing.clearCodeUnits(ga, ga.add(3), false);
                        listing.createData(ga, pt);
                        if (rename) st.createLabel(ga, nn, SourceType.ANALYSIS).setPrimary();
                        String pc = listing.getComment(CodeUnit.PLATE_COMMENT, ga);
                        listing.setComment(ga, CodeUnit.PLATE_COMMENT, (pc == null ? "" : pc + "\n") + why);
                    } catch (Exception ex) { rep.printf("   failed: %s%n", ex.getMessage()); continue; }
                }
                gTyped++; if (rename) gNamed++;
            }
        }
        rep.close();
        printf("NEWOBJ fieldsTyped=%d fieldsNamed=%d globalsTyped=%d globalsNamed=%d mixedNoCommonBase=%d noField=%d%s%n", fTyped, fNamed, gTyped, gNamed, mixed, noField, dry ? " (dry run)" : "");
    }
}
