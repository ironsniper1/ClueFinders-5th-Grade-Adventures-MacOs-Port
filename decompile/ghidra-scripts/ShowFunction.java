// Read-only: prints the instructions of the function at an address, with its signature and calling convention.
// args: <address> [maxInstructions]
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.*;

public class ShowFunction extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] a = getScriptArgs();
        Function f = getFunctionAt(toAddr(a[0]));
        int max = a.length > 1 ? Integer.parseInt(a[1]) : 200;
        printf("SHOW %s | %s | cc=%s purge=%d body=%s%n", f.getName(true), f.getSignature().getPrototypeString(), f.getCallingConventionName(), f.getStackPurgeSize(), f.getBody());
        for (Parameter p : f.getParameters()) printf("SHOW param %s %s @ %s%n", p.getDataType(), p.getName(), p.getVariableStorage());
        printf("SHOW return %s @ %s%n", f.getReturnType(), f.getReturn().getVariableStorage());
        int n = 0;
        for (Instruction i : currentProgram.getListing().getInstructions(f.getBody(), true)) {
            if (n++ >= max) break;
            printf("SHOW %s  %s%n", i.getAddress(), i);
        }
        for (Function c : f.getCallingFunctions(monitor)) printf("SHOW caller %s @ %s%n", c.getName(true), c.getEntryPoint());
    }
}
