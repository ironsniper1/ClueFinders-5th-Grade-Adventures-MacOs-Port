// Read-only: prints the instructions of the functions at the given addresses (at most 60 each).
// args: <address> [<address> ...]
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.*;

public class DumpAsm extends GhidraScript {
    @Override
    protected void run() throws Exception {
        for (String a : getScriptArgs()) {
            Function f = getFunctionAt(toAddr(a));
            if (f == null) { printf("ASM %s: no function%n", a); continue; }
            printf("ASM ==== %s %s %s%n", a, f.getName(true), f.getSignature().getPrototypeString());
            int n = 0;
            for (Instruction ins : currentProgram.getListing().getInstructions(f.getBody(), true)) {
                printf("ASM %s  %s%n", ins.getAddress(), ins);
                if (++n >= 60) break;
            }
        }
    }
}
