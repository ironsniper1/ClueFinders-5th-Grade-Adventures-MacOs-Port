// Fixes the one function the decompiler could not handle: 004a4b82, the C runtime's x87 log helper
// (called by the _CIlog-style wrapper at 004a4b60). It takes its argument in EAX and on the stack, returns in
// ST0, and reads overlapping pieces of its stack (dwords at +0xc, bytes at +0xe/+0xf/+0x16), so any prototype
// with fixed stack parameters fails with "Overlapping input varnodes". With no formal parameters (the
// decompiler infers the stack reads) and an 80-bit return in ST0 it decompiles
// (tested with TryDecompileFixes.java).
// args: [address, default 004a4b82]
import ghidra.app.script.GhidraScript;
import ghidra.program.model.data.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import java.util.*;

public class FixFpuHelperPrototype extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String a = getScriptArgs().length > 0 ? getScriptArgs()[0] : "004a4b82";
        Function f = getFunctionAt(toAddr(a));
        String before = f.getSignature().getPrototypeString();
        if (f.getComment() != null && f.getComment().contains("C runtime x87 helper")) before = "(see above)";
        // the result really is in ST0: custom storage, or Ghidra adds a hidden __return_storage_ptr__ for 10 bytes
        ghidra.program.model.lang.Register st0 = currentProgram.getRegister("ST0");
        ReturnParameterImpl ret = new ReturnParameterImpl(Float10DataType.dataType, new VariableStorage(currentProgram, st0), currentProgram);
        f.setCustomVariableStorage(true);
        f.updateFunction("__cdecl", ret, new ArrayList<ParameterImpl>(), Function.FunctionUpdateType.CUSTOM_STORAGE, true, SourceType.USER_DEFINED);
        ghidra.app.decompiler.DecompInterface ifc = new ghidra.app.decompiler.DecompInterface(); ifc.openProgram(currentProgram);
        ghidra.app.decompiler.DecompileResults r = ifc.decompileFunction(f, 60, monitor);
        printf("FPUFIX decompiles: %s%n", r.decompileCompleted() ? "yes" : "no: " + r.getErrorMessage());
        ifc.dispose();
        String pc = f.getComment() == null ? "" : f.getComment();
        int mark = pc.indexOf("C runtime x87 helper");
        if (mark >= 0) {   // re-run: keep the first note's "was", drop every copy
            String m = pc.substring(mark); int w = m.indexOf("; was ");
            if (w >= 0) before = m.substring(w + 6, m.indexOf(".\n", w) > 0 ? m.indexOf(".\n", w) : m.length() - 1);
            pc = pc.substring(0, mark);
        }
        if (!pc.isEmpty() && !pc.endsWith("\n")) pc += "\n";
        f.setComment(pc + "C runtime x87 helper: argument in EAX and on the stack, result in ST0. Prototype set to float10 (void) because fixed "
            + "stack parameters make the decompiler fail (Overlapping input varnodes); was " + before + ".");
        printf("FPUFIX %s: %s -> %s%n", f.getName(true), before, f.getSignature().getPrototypeString());
    }
}
