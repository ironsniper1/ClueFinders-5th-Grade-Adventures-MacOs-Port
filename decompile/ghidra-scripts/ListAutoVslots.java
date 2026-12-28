// Read-only. For each /classes/<C>_vtbl struct, lists entries whose name is automatic, with the slot index and the
// function that C's vtable (label vtable_<C>) holds there.  Output lines: AVS <C> <slot> <entry> <fn addr> <fn name>
// args: <name,name,...> or *
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.data.*;
import ghidra.program.model.listing.Function;
import ghidra.program.model.symbol.Symbol;
import java.util.*;

public class ListAutoVslots extends GhidraScript {
    @Override
    protected void run() throws Exception {
        // comma-separated entry names, or "*" for every automatic name (a | would break the .bat launcher)
        String arg = getScriptArgs()[0];
        String re = arg.equals("*")
            ? "^(uses_|call_|calls_|helper_|leaf_|part_of_|callback_of_|str_|get_field_|set_field_|return_|do_nothing|vf\\d|ctor_or_dtor|FUN_|wrap_|api_).*"
            : "^(" + String.join("|", arg.split(",")) + ")$";
        DataTypeManager dtm = currentProgram.getDataTypeManager();
        Category cat = dtm.getCategory(new CategoryPath("/classes"));
        for (DataType dt : cat.getDataTypes()) {
            if (!(dt instanceof Structure) || !dt.getName().endsWith("_vtbl")) continue;
            String c = dt.getName().substring(0, dt.getName().length() - 5);
            List<Symbol> vs = getSymbols("vtable_" + c, null);
            Address vt = vs.isEmpty() ? null : vs.get(0).getAddress();
            for (DataTypeComponent comp : ((Structure) dt).getDefinedComponents()) {
                String n = comp.getFieldName();
                if (n == null || !n.matches(re)) continue;
                int slot = comp.getOffset() / 4;
                String fa = "-", fname = "-";
                if (vt != null) {
                    Address p = toAddr(getInt(vt.add(comp.getOffset())) & 0xffffffffL);
                    Function f = getFunctionAt(p);
                    while (f != null && f.isThunk()) f = f.getThunkedFunction(false);
                    if (f != null) { fa = f.getEntryPoint().toString(); fname = f.getParentNamespace().getName() + "::" + f.getName(); }
                }
                printf("AVS %s %d %s %s %s%n", c, slot, n, fa, fname);
            }
        }
    }
}
