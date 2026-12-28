// Merges "functions" that are really pieces of another function back into it. A fragment qualifies only when
// nothing references its entry (no call, jump or pointer) and the instruction before it does not fall into
// it. It is then removed and the parent (the function containing the jump into it) regrows its body.
// args: <fragment address> <parent address> [<fragment> <parent> ...]
import ghidra.app.cmd.function.CreateFunctionCmd;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;

public class MergeFragments extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] a = getScriptArgs();
        int merged = 0, refused = 0;
        for (int i = 0; i + 1 < a.length; i += 2) {
            Function frag = getFunctionAt(toAddr(a[i])), parent = getFunctionAt(toAddr(a[i + 1]));
            if (frag == null || parent == null) { printf("MERGE %s: no function%n", a[i]); refused++; continue; }
            int refs = 0; for (Reference r : getReferencesTo(frag.getEntryPoint())) refs++;
            Instruction prev = getInstructionBefore(frag.getEntryPoint());
            boolean falls = prev != null && prev.getFallThrough() != null && prev.getFallThrough().equals(frag.getEntryPoint());
            if (refs > 0 || falls) { printf("MERGE %s refused: %d references, falls through %s%n", frag.getName(), refs, falls); refused++; continue; }
            String name = frag.getName(); AddressSetView fb = frag.getBody();
            long before = parent.getBody().getNumAddresses();
            removeFunction(frag);
            CreateFunctionCmd.fixupFunctionBody(currentProgram, parent, monitor);
            boolean covered = parent.getBody().contains(fb);
            String pc = parent.getComment() == null ? "" : parent.getComment() + "\n";
            parent.setComment(pc + "Includes " + fb + ", which had been split off as " + name + " (no references; reached only by this function's jump).");
            printf("MERGE %s into %s: body %d -> %d bytes, fragment fully inside: %s%n", name, parent.getName(), before, parent.getBody().getNumAddresses(), covered);
            merged++;
        }
        printf("MERGE merged=%d refused=%d%n", merged, refused);
    }
}
