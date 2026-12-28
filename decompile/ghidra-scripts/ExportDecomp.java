// Headless post-script: decompiles every function and writes one C file,
// plus a function list and a strings list.
// @category Export
import ghidra.app.script.GhidraScript;
import ghidra.app.decompiler.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.data.*;
import java.io.*;

public class ExportDecomp extends GhidraScript {
    @Override
    public void run() throws Exception {
        String outDir = getScriptArgs().length > 0 ? getScriptArgs()[0] : ".";
        String name = currentProgram.getName();

        DecompInterface ifc = new DecompInterface();
        DecompileOptions opts = new DecompileOptions();
        opts.grabFromProgram(currentProgram);
        ifc.setOptions(opts);
        ifc.toggleCCode(true);
        ifc.toggleSyntaxTree(true);
        ifc.setSimplificationStyle("decompile");
        ifc.openProgram(currentProgram);

        FunctionManager fm = currentProgram.getFunctionManager();
        int total = fm.getFunctionCount(), done = 0, ok = 0, thunks = 0, failed = 0, warned = 0, externals = 0;
        for (Function x : fm.getExternalFunctions()) externals++;   // imports: counted in total, never visited below
        java.util.List<String> warnList = new java.util.ArrayList<>();

        try (PrintWriter c = new PrintWriter(new FileWriter(new File(outDir, name + ".c")));
             PrintWriter list = new PrintWriter(new FileWriter(new File(outDir, name + ".functions.txt")))) {
            c.println("// Decompiled from " + name + " by Ghidra (headless). " + total + " functions.");
            c.println("// Names like FUN_00401000 are auto-generated: the original names are not in the file.\n");
            for (Function f : fm.getFunctions(true)) {
                if (monitor.isCancelled()) break;
                list.printf("%s  %s%s%n", f.getEntryPoint(), f.getName(), f.isThunk() ? "  (thunk)" : "");
                if (f.isExternal()) { externals++; continue; }
                ghidra.program.model.mem.MemoryBlock blk = currentProgram.getMemory().getBlock(f.getEntryPoint());
                if (blk != null && !blk.isInitialized()) {   // import stub segment: no bytes, nothing to decompile
                    externals++;
                    c.println("// ---- " + f.getName() + " @ " + f.getEntryPoint() + "  (import from another DLL, no code here)\n");
                    continue;
                }
                // a thunk (an incremental-link JMP) would decompile as a full copy of its target's code; print a stub
                // that names the target instead, so each function's code appears once
                if (f.isThunk() && f.getThunkedFunction(false) != null) {
                    Function t = f.getThunkedFunction(false);
                    c.println("// ---- " + f.getName() + " @ " + f.getEntryPoint() + "  (thunk)");
                    c.println("\n/* thunk: jumps to " + t.getName(true) + " @ " + t.getEntryPoint() + (t.isExternal() ? " (import)" : "") + " */");
                    c.println(f.getSignature().getPrototypeString() + ";\n\n");
                    ok++; thunks++;
                    if (++done % 200 == 0) println("decompiled " + done + "/" + total);
                    continue;
                }
                DecompileResults r = ifc.decompileFunction(f, 120, monitor);
                if (r != null && r.decompileCompleted() && r.getDecompiledFunction() != null) {
                    String code = r.getDecompiledFunction().getC();
                    String err = r.getErrorMessage() == null ? "" : r.getErrorMessage().trim();
                    if (!err.isEmpty() || code.contains("WARNING: Bad instruction") || code.contains("halt_baddata")) {
                        warned++;
                        warnList.add(f.getEntryPoint() + "  " + f.getName() + "  " + (err.isEmpty() ? "bad instruction/data in body" : err.replace('\n', ' ')));
                    }
                    c.println("// ---- " + f.getName() + " @ " + f.getEntryPoint() + (f.isThunk() ? "  (thunk)" : ""));
                    c.println(code);
                    ok++;
                } else {
                    failed++;
                    c.println("// ---- " + f.getName() + " @ " + f.getEntryPoint() + " : DECOMPILE FAILED: "
                            + (r == null ? "null" : r.getErrorMessage()) + "\n");
                }
                if (++done % 200 == 0) println("decompiled " + done + "/" + total);
            }
        }

        try (PrintWriter s = new PrintWriter(new FileWriter(new File(outDir, name + ".strings.txt")))) {
            DataIterator it = currentProgram.getListing().getDefinedData(true);
            while (it.hasNext()) {
                Data d = it.next();
                if (d.hasStringValue()) s.printf("%s  %s%n", d.getAddress(), d.getDefaultValueRepresentation());
            }
        }
        java.nio.file.Files.write(new File(outDir, name + ".warnings.txt").toPath(), warnList);
        ifc.dispose();
        println("DONE functions=" + total + " externals(imports, no code)=" + externals + " withCode=" + done + " decompiled=" + ok + " (thunk stubs " + thunks + ")"
                + " failed=" + failed + " withWarnings=" + warned);
    }
}
