// Extends each <Class>_vtbl with the slots that its subclasses add, so that a virtual call on a base pointer
// to a method only subclasses have reads as a named entry instead of vtable[1].overlaps_16 (an index past the
// end of the table, with a wrong prototype). Subclasses are found from the "Flattened: fields of A : B ..."
// descriptions written by FlattenClassStructs.java. Slot k past the end of A's table:
//   every subclass of A that has slot k names it the same (ignoring a _<n> suffix) and the name is not
//   automatic -> that name, with that subclass entry's prototype;
//   otherwise -> derived_slot_<k>, a __thiscall varargs function pointer (arguments taken from the call).
// Re-running first removes entries this script added (comment starts "added for subclasses").
// args: [dry]
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.data.*;
import ghidra.program.model.listing.Function;
import ghidra.program.model.symbol.*;
import java.util.*;

public class PadVtablesForSubclasses extends GhidraScript {
    // C's real table: vtable_<C> up to the next vtable_ label or the first entry that is not a function pointer
    int realSlots(Address va, int max) {
        SymbolTable st = currentProgram.getSymbolTable();
        int k = 0;
        for (; k < max + 64; k++) {
            Address a = va.add(4L * k);
            if (k > 0) { boolean next = false; for (Symbol y : st.getSymbols(a)) if (y.getName().startsWith("vtable_")) next = true; if (next) break; }
            long p;
            try { p = getInt(a) & 0xffffffffL; } catch (Exception e) { break; }
            Function f;
            try { f = getFunctionAt(toAddr(p)); } catch (Exception e) { break; }
            if (f == null) break;
        }
        return k;
    }
    static boolean automatic(String n) {
        return n.matches("(FUN_|vf\\d|do_nothing|call_amsg_exit|return_|uses_|get_field_|set_field_|helper_|part_of_|leaf_|str_|ctor_or_dtor|thunk_|wrap_|api_|calls_|call_|derived_slot_).*");
    }
    @Override
    protected void run() throws Exception {
        boolean dry = getScriptArgs().length > 0 && getScriptArgs()[0].equals("dry");
        DataTypeManager dtm = currentProgram.getDataTypeManager();
        CategoryPath cat = new CategoryPath("/classes");
        Map<String, Structure> vt = new HashMap<>();
        Map<String, List<String>> chain = new HashMap<>();   // class -> its bases, nearest first
        dtm.getAllStructures().forEachRemaining(s -> {
            if (!s.getCategoryPath().equals(cat)) return;
            if (s.getName().endsWith("_vtbl")) vt.put(s.getName().substring(0, s.getName().length() - 5), s);
            else if (s.getDescription() != null && s.getDescription().contains("Flattened: fields of ")) {
                String d = s.getDescription();
                String ch = d.substring(d.indexOf("Flattened: fields of ") + 21).split(" inlined")[0];
                chain.put(s.getName(), Arrays.asList(ch.split(" : ")));
            }
        });
        // undo an earlier run
        int removed = 0;
        for (Map.Entry<String, Structure> ve : vt.entrySet()) {
            Structure s = ve.getValue();
            // never below the class's real table (an old marker can sit on a real entry after a class merge)
            int keep = 0;
            for (Symbol y : currentProgram.getSymbolTable().getGlobalSymbols("vtable_" + ve.getKey())) keep = 4 * realSlots(y.getAddress(), s.getLength() / 4);
            for (DataTypeComponent c : s.getDefinedComponents())
                if (c.getComment() == null || !c.getComment().startsWith("added for subclasses")) keep = Math.max(keep, c.getOffset() + c.getLength());
            if (keep < s.getLength()) {
                int n = s.getLength();
                if (!dry) { while (s.getLength() > keep) s.deleteAtOffset(s.getLength() - 1); }
                removed += (n - keep) / 4;
            }
        }
        // subclasses of each class
        Map<String, List<String>> subs = new HashMap<>();
        for (Map.Entry<String, List<String>> e : chain.entrySet())
            for (String b : e.getValue()) subs.computeIfAbsent(b, k -> new ArrayList<>()).add(e.getKey());
        int tables = 0, named = 0, generic = 0;
        for (Map.Entry<String, List<String>> e : subs.entrySet()) {
            Structure a = vt.get(e.getKey()); if (a == null) continue;
            int len = a.getLength() / 4, max = len;
            List<Structure> ds = new ArrayList<>();
            for (String d : e.getValue()) { Structure s = vt.get(d); if (s != null) { ds.add(s); max = Math.max(max, s.getLength() / 4); } }
            if (max == len) continue;
            tables++;
            Set<String> used = new HashSet<>();
            for (DataTypeComponent c : a.getDefinedComponents()) used.add(c.getFieldName());
            for (int k = len; k < max; k++) {
                String nm = null; DataType t = null; boolean same = true; int n = 0;
                for (Structure s : ds) {
                    if (s.getLength() / 4 <= k) continue;
                    DataTypeComponent c = s.getComponentAt(4 * k);
                    if (c == null || c.getFieldName() == null) { same = false; continue; }
                    String fn = c.getFieldName().replaceAll("_\\d+$", "");
                    n++;
                    if (nm == null) { nm = fn; t = c.getDataType(); } else if (!nm.equals(fn)) same = false;
                }
                String cmt;
                if (same && nm != null && !automatic(nm)) { named++; cmt = "added for subclasses: slot " + k + " is " + nm + " in all " + n + " subclasses that have it"; }
                else {
                    generic++; nm = "derived_slot_" + k; cmt = "added for subclasses: slot " + k + " (first defined by a subclass; " + n + " subclasses, names differ)";
                    FunctionDefinitionDataType fd = new FunctionDefinitionDataType(new CategoryPath("/classes/vfuncs"), e.getKey() + "_derived_slot_" + k, dtm);
                    fd.setVarArgs(true);
                    try { fd.setCallingConvention("__thiscall"); } catch (Exception ex) { }
                    fd.setReturnType(Undefined4DataType.dataType);
                    t = dry ? null : new PointerDataType(dtm.addDataType(fd, DataTypeConflictHandler.REPLACE_HANDLER), dtm);
                }
                String u = nm; if (used.contains(u)) u = nm + "_" + k; used.add(u);
                if (!dry) a.add(t, 4, u, cmt);
            }
        }
        printf("PADVT tables=%d namedFromSubclasses=%d derivedSlots=%d removedFromEarlierRun=%d%s%n", tables, named, generic, removed, dry ? " (dry)" : "");
    }
}
