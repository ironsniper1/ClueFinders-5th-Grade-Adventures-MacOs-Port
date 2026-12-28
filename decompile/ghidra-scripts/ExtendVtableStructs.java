// Grows a /classes/<C>_vtbl struct that is shorter than C's real table (vtable_<C> up to the next vtable_ label
// or the first entry that is not a function pointer) with the missing slots: a pointer to the signature of
// the function there (thunks followed), named vf<k> for SyncVtableSlotNames.java to rename.
// args: [dry]
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.data.*;
import ghidra.program.model.listing.Function;
import ghidra.program.model.symbol.*;

public class ExtendVtableStructs extends GhidraScript {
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

    @Override
    protected void run() throws Exception {
        boolean dry = getScriptArgs().length > 0 && getScriptArgs()[0].equals("dry");
        DataTypeManager dtm = currentProgram.getDataTypeManager();
        Category cat = dtm.getCategory(new CategoryPath("/classes"));
        int tables = 0, added = 0;
        for (DataType dt : cat.getDataTypes()) {
            if (!(dt instanceof Structure) || !dt.getName().endsWith("_vtbl")) continue;
            String c = dt.getName().substring(0, dt.getName().length() - 5);
            SymbolIterator it = currentProgram.getSymbolTable().getSymbols("vtable_" + c);
            if (!it.hasNext()) continue;
            Address va = it.next().getAddress();
            Structure s = (Structure) dt;
            if (s.getLength() % 4 != 0) continue;
            int len = s.getLength() / 4, real = realSlots(va, len);
            if (real <= len) continue;
            tables++;
            for (int k = len; k < real; k++) {
                Function f = getFunctionAt(toAddr(getInt(va.add(4L * k)) & 0xffffffffL));
                if (f.isThunk() && f.getThunkedFunction(true) != null) f = f.getThunkedFunction(true);
                printf("EXTEND %s slot %d %s%n", c, k, f.getName(true));
                added++;
                if (dry) continue;
                FunctionDefinitionDataType fd = new FunctionDefinitionDataType(f, false);
                fd.setCategoryPath(new CategoryPath("/classes/vfuncs"));
                fd.setName(c.replaceAll("[^A-Za-z0-9_]", "_") + "_vf" + k);
                DataType t = new PointerDataType(dtm.addDataType(fd, DataTypeConflictHandler.REPLACE_HANDLER), dtm);
                s.add(t, 4, "vf" + k, "slot " + k + ": " + f.getName(true) + " @ " + f.getEntryPoint());
            }
        }
        printf("EXTENDVT tables=%d entriesAdded=%d%s%n", tables, added, dry ? " (dry)" : "");
    }
}
