// Re-syncs the entries of each <Class>_vtbl structure (RecoverStructsMsvc.java) with the current names of
// the functions in the vtable: slot k of vtable_<Class> holds function F (thunks followed), so field k
// becomes F's short name. Automatic names (FUN_..., vf<n>) and abstract slots (_purecall) are left as they are, a name used twice in one
// table gets _<slot>, and characters a field name cannot have are replaced (~X -> dtor_X, operator= ->
// operator_assign). The field comment records slot and address. Entries past the real end of the table (padding
// from PadVtablesForSubclasses.java) are left alone: the bytes after a table belong to the next class.
// args: [dry]
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.data.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import java.util.*;

public class SyncVtableSlotNames extends GhidraScript {
    private String fieldName(String n) {
        if (n.startsWith("~")) n = "dtor_" + n.substring(1);
        n = n.replace("operator=", "operator_assign").replace("operator==", "operator_eq");
        n = n.replaceAll("[^A-Za-z0-9_]", "_");
        if (n.isEmpty() || Character.isDigit(n.charAt(0))) n = "_" + n;
        return n;
    }

    @Override
    protected void run() throws Exception {
        boolean dry = getScriptArgs().length > 0 && getScriptArgs()[0].equals("dry");
        DataTypeManager dtm = currentProgram.getDataTypeManager();
        SymbolTable st = currentProgram.getSymbolTable();
        List<Structure> vt = new ArrayList<>();
        dtm.getAllStructures().forEachRemaining(s -> { if (s.getName().endsWith("_vtbl")) vt.add(s); });
        int tables = 0, renamed = 0, same = 0, auto = 0, noTable = 0, padded = 0;
        for (Structure s : vt) {
            String cls = s.getName().substring(0, s.getName().length() - 5);
            Address va = null;
            for (Symbol sym : st.getGlobalSymbols("vtable_" + cls)) va = sym.getAddress();
            if (va == null) { noTable++; continue; }
            tables++;
            int real = realSlots(va, s.getLength() / 4);
            Set<String> used = new HashSet<>();
            for (DataTypeComponent c : s.getDefinedComponents()) {
                int k = c.getOffset() / 4;
                // entries past the real table are padding for subclasses (PadVtablesForSubclasses.java): the
                // bytes there are the next class's table, so their names are not read from memory
                if (k >= real) { padded++; continue; }
                Address slot = va.add(c.getOffset());
                int ptr;
                try { ptr = getInt(slot); } catch (Exception e) { continue; }
                Function f = getFunctionAt(toAddr(ptr & 0xffffffffL));
                if (f == null) continue;
                if (f.isThunk() && f.getThunkedFunction(true) != null) f = f.getThunkedFunction(true);
                String n = f.getName();
                if (n.startsWith("FUN_") || n.matches("vf\\d+")) { auto++; continue; }
                // an abstract slot keeps the name its overrides give it (Plan-AbstractSlotNames.ps1)
                if (n.equals("_purecall")) { auto++; continue; }
                String fn = fieldName(n);
                if (used.contains(fn)) fn = fn + "_" + k;
                used.add(fn);
                if (fn.equals(c.getFieldName())) { same++; continue; }
                if (!dry) {
                    c.setFieldName(fn);
                    c.setComment("slot " + k + ": " + f.getName(true) + " @ " + f.getEntryPoint());
                }
                renamed++;
            }
        }
        printf("VTSLOTS tables=%d renamed=%d unchanged=%d automatic=%d noVtableLabel=%d paddingSkipped=%d%s%n", tables, renamed, same, auto, noTable, padded, dry ? " (dry)" : "");
    }

    // C's real table: vtable_<C> up to the next vtable_ label or the first entry that is not a function pointer
    private int realSlots(Address va, int max) {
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
}
