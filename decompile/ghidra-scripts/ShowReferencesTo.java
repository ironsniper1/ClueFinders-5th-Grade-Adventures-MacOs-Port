// Read-only: for each address, prints the function there and every reference to it (type and source function),
// and whether the instruction before it can fall through into it.
// args: <address> [address ...]
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;

public class ShowReferencesTo extends GhidraScript {
    @Override
    protected void run() throws Exception {
        for (String s : getScriptArgs()) {
            Address a = toAddr(s);
            Function f = getFunctionAt(a);
            Instruction prev = getInstructionBefore(a);
            printf("REFS %s function %s body %s; before: %s %s (falls through: %s)%n", a, f == null ? "-" : f.getName(), f == null ? "-" : f.getBody().toString(),
                prev == null ? "-" : prev.getAddress(), prev, prev != null && prev.getFallThrough() != null && prev.getFallThrough().equals(a));
            for (Reference r : getReferencesTo(a)) {
                Function src = getFunctionContaining(r.getFromAddress());
                printf("REFS   from %s %s in %s%n", r.getFromAddress(), r.getReferenceType(), src == null ? "-" : src.getName() + " @ " + src.getEntryPoint());
            }
        }
    }
}
