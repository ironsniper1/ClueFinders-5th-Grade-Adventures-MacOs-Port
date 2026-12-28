// Attaches one of the compiler spec's call fixups to a function, so the decompiler models what it really does
// (e.g. "alloca_probe" for MSVC's _alloca_probe/__chkstk, which moves ESP down by EAX). Lists the fixups the
// compiler spec offers, then decompiles every caller before and after and counts "Removing unreachable block"
// warnings and failures. With "dry" the change is rolled back.
// args: <function address | find> <fixup name> [name for the function] [dry]
//   find: locate MSVC's _alloca_probe by its first bytes (PUSH ECX; CMP EAX,0x1000; LEA ECX,[ESP+0x8])
import ghidra.app.decompiler.*;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.lang.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import java.util.*;

public class SetCallFixup extends GhidraScript {
    DecompInterface ifc;
    int[] score(Set<Function> fs) {
        int unr = 0, fail = 0, lines = 0;
        for (Function c : fs) {
            DecompileResults r = ifc.decompileFunction(c, 60, monitor);
            if (!r.decompileCompleted()) { fail++; continue; }
            String s = r.getDecompiledFunction().getC();
            int i = -1; while ((i = s.indexOf("Removing unreachable block", i + 1)) >= 0) unr++;
            lines += s.split("\n").length;
        }
        return new int[] { unr, fail, lines };
    }
    @Override
    protected void run() throws Exception {
        String[] a = getScriptArgs();
        boolean dry = Arrays.asList(a).contains("dry");
        Function f;
        if (a[0].equals("find")) {
            ghidra.program.model.address.Address hit = currentProgram.getMemory().findBytes(currentProgram.getMinAddress(), new byte[] { 0x51, 0x3d, 0x00, 0x10, 0x00, 0x00, (byte) 0x8d, 0x4c, 0x24, 0x08 }, null, true, monitor);
            if (hit == null) { printf("FIXUP no _alloca_probe in this binary%n"); return; }
            f = getFunctionAt(hit);
            if (f == null) { printf("FIXUP probe bytes at %s are not a function entry%n", hit); return; }
            if (a[1].equals(f.getCallFixup())) { printf("FIXUP %s @ %s already has %s%n", f.getName(), hit, a[1]); return; }
        } else f = getFunctionAt(toAddr(a[0]));
        PcodeInjectLibrary lib = currentProgram.getCompilerSpec().getPcodeInjectLibrary();
        printf("FIXUP available: %s%n", String.join(", ", lib.getCallFixupNames()));
        ifc = new DecompInterface(); ifc.toggleCCode(true); ifc.openProgram(currentProgram);
        Set<Function> callers = f.getCallingFunctions(monitor);
        int[] before = score(callers);
        int tx = currentProgram.startTransaction("call fixup");
        boolean commit = false;
        try {
            f.setCallFixup(a[1]);
            if (a.length > 2 && !a[2].equals("dry")) f.setName(a[2], SourceType.USER_DEFINED);
            if (!dry) {
                String pc = f.getComment() == null ? "" : f.getComment() + "\n";
                f.setComment(pc + "MSVC stack probe for _alloca: allocates EAX bytes by moving ESP. Call fixup \"" + a[1] + "\" set so the decompiler models the ESP change; without it the code after each _alloca was misread and parts of " + callers.size() + " callers were dropped as unreachable.");
            }
            ifc.flushCache();
            int[] after = score(callers);
            printf("FIXUP %s callers=%d  unreachable-block warnings %d -> %d, failures %d -> %d, lines %d -> %d%s%n", f.getName(), callers.size(), before[0], after[0], before[1], after[1], before[2], after[2], dry ? " (dry)" : "");
            commit = !dry;
        } finally { currentProgram.endTransaction(tx, commit); ifc.dispose(); }
    }
}
