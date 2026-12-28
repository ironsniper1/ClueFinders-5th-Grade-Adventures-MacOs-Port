// Read-only. For each /classes/<C>_vtbl struct with a vtable_<C> label, finds where C's table really ends: the
// first slot (after slot 0) that carries another vtable_ label (PTR_ labels inside a table don't count: code
// refers to single entries) or that does not hold a pointer to a function. Struct entries past that end are padding for subclasses
// (PadVtablesForSubclasses.java); their names must come from the subclasses, not from the bytes there.
// Output: VTEXT <C> real=<slots> struct=<slots> marked=<entries past the end still commented "added for subclasses">
//         VTPAD <C> <slot> <field> <comment>   for each entry past the end
// args: [quiet]   (quiet: VTEXT lines only for tables with entries past the end)
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.data.*;
import ghidra.program.model.listing.Function;
import ghidra.program.model.symbol.*;

public class CheckVtableExtents extends GhidraScript {
    static int realSlots(GhidraScript s, Address va, int max) throws Exception {
        SymbolTable st = s.getCurrentProgram().getSymbolTable();
        int k = 0;
        for (; k < max + 64; k++) {
            Address a = va.add(4L * k);
            if (k > 0) { boolean next = false; for (Symbol y : st.getSymbols(a)) if (y.getName().startsWith("vtable_")) next = true; if (next) break; }
            long p;
            try { p = s.getInt(a) & 0xffffffffL; } catch (Exception e) { break; }
            Function f;
            try { f = s.getFunctionAt(s.toAddr(p)); } catch (Exception e) { break; }
            if (f == null) break;
        }
        return k;
    }

    @Override
    protected void run() throws Exception {
        boolean quiet = getScriptArgs().length > 0 && getScriptArgs()[0].equals("quiet");
        DataTypeManager dtm = currentProgram.getDataTypeManager();
        Category cat = dtm.getCategory(new CategoryPath("/classes"));
        int tables = 0, padded = 0, entries = 0, marked = 0;
        for (DataType dt : cat.getDataTypes()) {
            if (!(dt instanceof Structure) || !dt.getName().endsWith("_vtbl")) continue;
            String c = dt.getName().substring(0, dt.getName().length() - 5);
            SymbolIterator it = currentProgram.getSymbolTable().getSymbols("vtable_" + c);
            if (!it.hasNext()) continue;
            Address va = it.next().getAddress();
            Structure s = (Structure) dt;
            int real = realSlots(this, va, s.getLength() / 4);
            tables++;
            int past = 0, mk = 0;
            for (DataTypeComponent comp : s.getDefinedComponents()) {
                if (comp.getOffset() / 4 < real) continue;
                past++;
                String cm = comp.getComment() == null ? "" : comp.getComment();
                if (cm.startsWith("added for subclasses")) mk++;
                printf("VTPAD %s %d %s %s%n", c, comp.getOffset() / 4, comp.getFieldName(), cm.replace('\n', ' '));
            }
            if (past > 0) { padded++; entries += past; marked += mk; }
            if (!quiet || past > 0) printf("VTEXT %s real=%d struct=%d past=%d marked=%d%n", c, real, s.getLength() / 4, past, mk);
        }
        printf("VTEXTENTS tables=%d withEntriesPastEnd=%d entriesPastEnd=%d stillMarked=%d%n", tables, padded, entries, marked);
    }
}
