// Cuts each /classes/<C>_vtbl struct back to the length of C's real table (vtable_<C> up to the next vtable_
// label or the first entry that is not a function pointer; see CheckVtableExtents.java). Entries past that
// end are padding for subclasses; SyncVtableSlotNames.java used to rename them from the bytes that follow the
// table (the next class's functions), and overwrote their "added for subclasses" comments. Run
// PadVtablesForSubclasses.java afterwards to add the padding back with the subclasses' names and prototypes.
// args: [dry]
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.data.*;
import ghidra.program.model.listing.Function;
import ghidra.program.model.symbol.*;

public class TrimVtableStructs extends GhidraScript {
    int realSlots(Address va, int max) throws Exception {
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

    @Override
    protected void run() throws Exception {
        boolean dry = getScriptArgs().length > 0 && getScriptArgs()[0].equals("dry");
        DataTypeManager dtm = currentProgram.getDataTypeManager();
        Category cat = dtm.getCategory(new CategoryPath("/classes"));
        int tables = 0, removed = 0;
        for (DataType dt : cat.getDataTypes()) {
            if (!(dt instanceof Structure) || !dt.getName().endsWith("_vtbl")) continue;
            String c = dt.getName().substring(0, dt.getName().length() - 5);
            SymbolIterator it = currentProgram.getSymbolTable().getSymbols("vtable_" + c);
            if (!it.hasNext()) continue;
            Structure s = (Structure) dt;
            int real = realSlots(it.next().getAddress(), s.getLength() / 4);
            if (real == 0 || s.getLength() <= 4 * real) continue;
            tables++;
            int n = (s.getLength() - 4 * real) / 4;
            removed += n;
            printf("TRIM %s %d -> %d slots%n", c, s.getLength() / 4, real);
            if (!dry) { while (s.getLength() > 4 * real) s.deleteAtOffset(s.getLength() - 1); }
        }
        printf("TRIMVT tables=%d entriesRemoved=%d%s%n", tables, removed, dry ? " (dry)" : "");
    }
}
