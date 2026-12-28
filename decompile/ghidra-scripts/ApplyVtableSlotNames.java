// Names entries of <Class>_vtbl structures from tools\Plan-VtableSlotNames.ps1 (vtbl, slot, name, evidence).
// The entry takes the engine's virtual method name; the comment keeps the evidence and the function that
// is actually in the slot. Overloads in one table get _<slot>. As a check, a slot whose function already
// has a non-automatic name is compared with the planned name (agree / differ, the differences printed).
// args: <vslots.plan.tsv> [dry]
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.data.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import java.nio.file.*;
import java.util.*;

public class ApplyVtableSlotNames extends GhidraScript {
    static boolean automatic(String n) {
        return n.matches("(FUN_|vf\\d|do_nothing|call_amsg_exit|return_|uses_|get_field_|set_field_|helper_|part_of_|str_|ctor_or_dtor|thunk_|wrap_|api_|calls_|call_|leaf_|registerScriptMembers).*");
    }
    @Override
    protected void run() throws Exception {
        String[] a = getScriptArgs();
        boolean dry = a.length > 1 && a[1].equals("dry");
        DataTypeManager dtm = currentProgram.getDataTypeManager();
        SymbolTable st = currentProgram.getSymbolTable();
        CategoryPath cat = new CategoryPath("/classes");
        Map<String, List<String[]>> byVt = new LinkedHashMap<>();
        List<String> lines = Files.readAllLines(Paths.get(a[0]));
        for (String l : lines.subList(1, lines.size())) {
            String[] p = l.replace("\uFEFF", "").split("\t", -1);
            if (p.length >= 4) byVt.computeIfAbsent(p[0], k -> new ArrayList<>()).add(p);
        }
        int fixedFuzzy = 0, renamed = 0, same = 0, noStruct = 0, noSlot = 0, agree = 0, differ = 0, shown = 0;
        for (Map.Entry<String, List<String[]>> e : byVt.entrySet()) {
            DataType dt = dtm.getDataType(cat, e.getKey());
            if (!(dt instanceof Structure)) { noStruct++; continue; }
            Structure s = (Structure) dt;
            String cls = e.getKey().substring(0, e.getKey().length() - 5);
            Address va = null;
            for (Symbol sym : st.getGlobalSymbols("vtable_" + cls)) va = sym.getAddress();
            Set<String> used = new HashSet<>();
            for (String[] p : e.getValue()) {
                int k = Integer.parseInt(p[1]);
                DataTypeComponent c = s.getComponentAt(4 * k);
                if (c == null || c.getOffset() != 4 * k) { noSlot++; continue; }
                String fn = "?";
                if (va != null) {
                    try {
                        Function f = getFunctionAt(toAddr(getInt(va.add(4L * k)) & 0xffffffffL));
                        if (f != null && f.isThunk() && f.getThunkedFunction(true) != null) f = f.getThunkedFunction(true);
                        if (f != null) {
                            fn = f.getName(true) + " @ " + f.getEntryPoint();
                            String sn = f.getName();
                            if (!automatic(sn)) {
                                String base = sn.startsWith("~") ? "dtor" : sn;
                                if (base.equals(p[2]) || (p[2].equals("dtor") && sn.startsWith("~"))) agree++;
                                else {
                                    differ++; if (shown++ < 400) printf("VSLOT differ %s slot %d: plan %s, function %s%n", e.getKey(), k, p[2], f.getName(true));
                                    // a name from the fuzzy tier loses to the aligned vtable slot
                                    String pc = f.getComment();
                                    if (pc != null && pc.contains("matched by fuzzy") && !p[2].equals("dtor")) {
                                        if (!dry) {
                                            String old = f.getName(true);
                                            f.setName(p[2], SourceType.USER_DEFINED);
                                            f.setComment(pc + "\nCorrected by vtable slot: " + p[3] + "; the fuzzy match had named it " + old + ".");
                                        }
                                        fixedFuzzy++;
                                        printf("VSLOT fuzzy name corrected: %s -> %s%n", f.getName(true), p[2]);
                                    }
                                }
                            }
                        }
                    } catch (Exception ex) { }
                }
                String nm = p[2];
                if (used.contains(nm)) nm = nm + "_" + k;
                used.add(nm);
                if (nm.equals(c.getFieldName())) { same++; continue; }
                if (!dry) { c.setFieldName(nm); c.setComment("slot " + k + ": " + p[3] + "; holds " + fn); }
                renamed++;
            }
        }
        printf("VSLOT fuzzyNamesCorrected=%d renamed=%d unchanged=%d agreeWithFunctionName=%d differ=%d noStruct=%d noSlot=%d%s%n", fixedFuzzy, renamed, same, agree, differ, noStruct, noSlot, dry ? " (dry)" : "");
    }
}
