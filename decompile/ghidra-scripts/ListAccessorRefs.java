// Read-only. For every function named get_field_0x*/set_field_0x* (any namespace) lists who uses it, through the
// function itself and its thunks:
//   ACC <addr> <ns::name> <offset> <get|set>
//   ACCVT <addr> <Class> <slot>          (a pointer inside the vtable that starts at label vtable_<Class>)
//   ACCCALL <addr> <caller ns::name>    (a call)
//   ACCFLD <addr> <Class> <offset> <field name or ->   (the field of /classes/<Class> at that offset)
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.data.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import java.util.*;

public class ListAccessorRefs extends GhidraScript {
    TreeMap<Address, String> vtStarts = new TreeMap<>();

    @Override
    protected void run() throws Exception {
        SymbolTable st = currentProgram.getSymbolTable();
        for (Symbol s : st.getAllSymbols(false)) {
            if (s.getName().startsWith("vtable_") && s.getParentNamespace().isGlobal()) vtStarts.put(s.getAddress(), s.getName().substring(7));
        }
        DataTypeManager dtm = currentProgram.getDataTypeManager();
        FunctionManager fm = currentProgram.getFunctionManager();
        ReferenceManager rm = currentProgram.getReferenceManager();
        for (Function f : fm.getFunctions(true)) {
            if (f.isThunk()) continue;
            java.util.regex.Matcher m = java.util.regex.Pattern.compile("^(get|set)_field_0x([0-9a-f]+)(_\\d+)?$").matcher(f.getName());
            if (!m.matches()) continue;
            int off = Integer.parseInt(m.group(2), 16);
            String a = f.getEntryPoint().toString();
            printf("ACC %s %s::%s %d %s%n", a, f.getParentNamespace().getName(), f.getName(), off, m.group(1));
            List<Address> targets = new ArrayList<>();
            targets.add(f.getEntryPoint());
            for (Address t : f.getFunctionThunkAddresses(true) == null ? new Address[0] : f.getFunctionThunkAddresses(true)) targets.add(t);
            Set<String> classes = new TreeSet<>();
            for (Address t : targets) {
                for (Reference r : rm.getReferencesTo(t)) {
                    Address from = r.getFromAddress();
                    Function cf = fm.getFunctionContaining(from);
                    if (r.getReferenceType().isCall() || r.getReferenceType().isJump()) {
                        if (cf != null && !cf.isThunk()) printf("ACCCALL %s %s::%s%n", a, cf.getParentNamespace().getName(), cf.getName());
                        continue;
                    }
                    if (cf != null) { printf("ACCPTR %s %s::%s %s%n", a, cf.getParentNamespace().getName(), cf.getName(), from); continue; }
                    Map.Entry<Address, String> e = vtStarts.floorEntry(from);
                    long d = e == null ? -1 : from.subtract(e.getKey());
                    if (e == null || d < 0 || d % 4 != 0 || d > 4 * 200) { Symbol ps = st.getPrimarySymbol(from); printf("ACCDATA %s %s %s%n", a, from, ps == null ? "-" : ps.getName()); continue; }
                    // the table must be function pointers all the way from its start to here
                    boolean ok = true;
                    for (long k = 0; k < d; k += 4) {
                        Address p = toAddr(getInt(e.getKey().add(k)) & 0xffffffffL);
                        if (getFunctionAt(p) == null) { ok = false; break; }
                    }
                    if (!ok) continue;
                    printf("ACCVT %s %s %d%n", a, e.getValue(), d / 4);
                    classes.add(e.getValue());
                }
            }
            if (!f.getParentNamespace().isGlobal()) classes.add(f.getParentNamespace().getName());
            for (String c : classes) {
                DataType dt = dtm.getDataType(new CategoryPath("/classes"), c);
                String fn = "-";
                if (dt instanceof Structure) {
                    Structure s = (Structure) dt;
                    if (off < s.getLength()) {
                        DataTypeComponent comp = s.getComponentContaining(off);
                        if (comp != null && comp.getOffset() == off && comp.getFieldName() != null) fn = comp.getFieldName();
                    }
                }
                printf("ACCFLD %s %s %d %s%n", a, c, off, fn);
            }
        }
    }
}
