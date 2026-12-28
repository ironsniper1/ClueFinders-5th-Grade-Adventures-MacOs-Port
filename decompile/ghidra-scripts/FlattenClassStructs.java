// Flattens the class structures in /classes so that every class has a vtable pointer of its own type.
// RecoverStructsMsvc.java embedded each class's primary base as a member super_<Base> at offset 0, so the
// vtable pointer always had the root class's type and calls to derived virtual functions printed as
// this->super_A.super_B.vtable[2].x. For each class with super_<Base> at offset 0, bases first:
//   1. <Class>_vtbl is built from vtable_<Class> the way RecoverStructsMsvc does it (one typed pointer per
//      slot, named after the current function name, up to the next vtable_ label);
//   2. super_<Base> is replaced by the base's own (already flattened) fields at the same offsets, and the
//      vtable field at 0 points to <Class>_vtbl.
// The struct's description records the base chain. Base structs themselves are kept for base methods.
// args: [dry]
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.data.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.mem.*;
import ghidra.program.model.symbol.*;
import java.util.*;

public class FlattenClassStructs extends GhidraScript {
    DataTypeManager dtm; CategoryPath cat = new CategoryPath("/classes");
    Map<String, Structure> structs = new HashMap<>();

    private String baseOf(Structure s) {
        DataTypeComponent c = s.getComponentAt(0);
        if (c == null || c.getFieldName() == null || !c.getFieldName().startsWith("super_")) return null;
        return c.getDataType() instanceof Structure ? c.getDataType().getName() : null;
    }
    private int depth(String n, int guard) {
        Structure s = structs.get(n); if (s == null || guard > 30) return 0;
        String b = baseOf(s); return b == null ? 0 : 1 + depth(b, guard + 1);
    }
    private String chain(String n) {
        StringBuilder sb = new StringBuilder(); int g = 0;
        for (String b = structs.containsKey(n) ? baseOf(structs.get(n)) : null; b != null && g++ < 30; b = structs.containsKey(b) ? baseOf(structs.get(b)) : null) sb.append(sb.length() == 0 ? "" : " : ").append(b);
        return sb.toString();
    }

    @Override
    protected void run() throws Exception {
        boolean dry = getScriptArgs().length > 0 && getScriptArgs()[0].equals("dry");
        dtm = currentProgram.getDataTypeManager();
        SymbolTable symt = currentProgram.getSymbolTable();
        Memory mem = currentProgram.getMemory();
        FunctionManager fm = currentProgram.getFunctionManager();
        for (DataType dt : dtm.getCategory(cat).getDataTypes())
            if (dt instanceof Structure && !dt.getName().endsWith("_vtbl")) structs.put(dt.getName(), (Structure) dt);
        List<String> todo = new ArrayList<>();
        for (String n : structs.keySet()) if (baseOf(structs.get(n)) != null) todo.add(n);
        // bases first; the chain is recorded before anything changes
        Map<String, String> chains = new HashMap<>();
        for (String n : todo) chains.put(n, chain(n));
        todo.sort(Comparator.comparingInt((String n) -> depth(n, 0)).thenComparing(n -> n));
        int flat = 0, vtbls = 0, slots = 0, noVt = 0, fields = 0;
        for (String n : todo) {
            Structure s = structs.get(n);
            String bn = baseOf(s);
            // the embedded type itself (a base can live outside /classes, e.g. after a namespace merge)
            Structure b = (Structure) s.getComponentAt(0).getDataType();
            if (!b.getCategoryPath().equals(cat)) printf("FLATTEN %s: base %s is in %s%n", n, bn, b.getCategoryPath());
            // 1. own vtable type
            DataType vptr = null;
            Address va = null;
            for (Symbol sym : symt.getGlobalSymbols("vtable_" + n)) va = sym.getAddress();
            if (va != null) {
                StructureDataType vs = new StructureDataType(cat, n + "_vtbl", 0, dtm);
                Set<String> names = new HashSet<>();
                for (int i = 0; i < 400; i++) {
                    Address p = va.add(4L * i);
                    if (i > 0 && symt.getPrimarySymbol(p) != null && symt.getPrimarySymbol(p).getName().startsWith("vtable_")) break;
                    Function f;
                    try { f = fm.getFunctionAt(toAddr(mem.getInt(p) & 0xffffffffL)); } catch (Exception e) { break; }
                    if (f == null) break;
                    Function t = f.isThunk() ? f.getThunkedFunction(true) : null;
                    String fnm = (t != null ? t : f).getName();
                    if (fnm.startsWith("~")) fnm = "dtor_" + fnm.substring(1);
                    String nm = fnm.replaceAll("[^A-Za-z0-9_]", "_"), nn = nm; int k = 2;
                    while (!names.add(nn)) nn = nm + "_" + k++;
                    FunctionDefinitionDataType fd = new FunctionDefinitionDataType(t != null ? t : f, false);
                    fd.setCategoryPath(new CategoryPath("/classes/vfuncs"));
                    fd.setName(n + "_" + nn);
                    vs.add(new PointerDataType(fd, dtm), 4, nn, "slot " + i + ": " + (t != null ? t : f).getName(true) + " @ " + (t != null ? t : f).getEntryPoint());
                    slots++;
                }
                if (vs.getNumComponents() > 0) {
                    if (!dry) vptr = new PointerDataType(dtm.addDataType(vs, DataTypeConflictHandler.REPLACE_HANDLER), dtm);
                    vtbls++;
                }
            } else noVt++;
            if (dry) { flat++; continue; }
            // 2. inline the base
            DataTypeComponent sup = s.getComponentAt(0);
            s.clearComponent(sup.getOrdinal());
            for (DataTypeComponent c : b.getDefinedComponents()) {
                DataType t = c.getDataType();
                String fname = c.getFieldName(), cmt = c.getComment();
                if (c.getOffset() == 0 && "vtable".equals(fname) && vptr != null) { t = vptr; cmt = "virtual function table vtable_" + n; }
                s.replaceAtOffset(c.getOffset(), t, c.getLength(), fname, cmt);
                fields++;
            }
            String d = s.getDescription() == null ? "" : s.getDescription();
            s.setDescription((d.isEmpty() ? "" : d + "\n") + "Flattened: fields of " + chains.get(n) + " inlined at 0x0-0x" + Integer.toHexString(b.getLength()) + " (was member super_" + bn + ")");
            flat++;
        }
        printf("FLATTEN structs=%d newVtbls=%d slots=%d noVtableLabel=%d fieldsCopied=%d%s%n", flat, vtbls, slots, noVt, fields, dry ? " (dry)" : "");
    }
}
