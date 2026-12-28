// Adds instructions that no reference reaches (dead code the compiler left inside a function, e.g. a loop
// top that the function's own JMP skips) to the body of the function around them, with a note on the
// function, so they are accounted for. Refused when anything references the range.
// args: <start> <length> <function address> [<start> <length> <function> ...]
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;

public class AddUnreachableToBody extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] a = getScriptArgs();
        for (int i = 0; i + 2 < a.length; i += 3) {
            Address s = toAddr(a[i]); int n = Integer.parseInt(a[i + 1]);
            Function f = getFunctionAt(toAddr(a[i + 2]));
            AddressSet r = new AddressSet(s, s.add(n - 1));
            int refs = 0;
            for (Address x : r.getAddresses(true)) for (Reference q : getReferencesTo(x)) refs++;
            if (refs > 0 || getFunctionContaining(s) != null) { printf("DEAD %s refused: %d references, in function %s%n", s, refs, getFunctionContaining(s)); continue; }
            f.setBody(f.getBody().union(r));
            String pc = f.getComment() == null ? "" : f.getComment() + "\n";
            f.setComment(pc + "Unreachable: " + r + " (" + n + " bytes) is never jumped to; the compiler left it before the loop that this function's JMP enters past it.");
            printf("DEAD %s +%d bytes added to %s%n", s, n, f.getName());
        }
    }
}
