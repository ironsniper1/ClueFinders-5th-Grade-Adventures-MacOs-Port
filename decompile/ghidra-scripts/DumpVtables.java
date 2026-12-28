// Read-only. Dumps every vtable that starts at a global label vtable_<C>: one line per slot until the first entry
// that is not a function or the next vtable_ label.   VT <C> <slot> <fn addr> <ns::name>
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.symbol.*;
import java.util.*;

public class DumpVtables extends GhidraScript {
    @Override
    protected void run() throws Exception {
        TreeMap<Address, String> vt = new TreeMap<>();
        for (Symbol s : currentProgram.getSymbolTable().getAllSymbols(false))
            if (s.getName().startsWith("vtable_") && s.getParentNamespace().isGlobal()) vt.put(s.getAddress(), s.getName().substring(7));
        for (Map.Entry<Address, String> e : vt.entrySet()) {
            Address next = vt.higherKey(e.getKey());
            for (int k = 0; k < 400; k++) {
                Address p = e.getKey().add(4L * k);
                if (next != null && p.compareTo(next) >= 0) break;
                Function f = getFunctionAt(toAddr(getInt(p) & 0xffffffffL));
                if (f == null) break;
                while (f.isThunk()) { Function t = f.getThunkedFunction(false); if (t == null) break; f = t; }
                printf("VT %s %d %s %s::%s%n", e.getValue(), k, f.getEntryPoint(), f.getParentNamespace().getName(), f.getName());
            }
        }
    }
}
