// 5th Grade: names script-engine functions from their registration calls.
// args: plan.tsv with columns entry, name, evidence (header line first) [redo].
//  - "Class::member" names go into that class namespace (created if missing).
//  - If no function starts at entry yet (Ghidra left a LAB_ there), the code is disassembled and a
//    function is created first; if that fails the row is counted as "failed" and skipped.
//  - Only FUN_/LAB_/thunk_ default names are replaced; any other existing name is kept and the new name
//    is added to the plate comment instead.
// Every touched function gets the plate line "Script name: <name> (<evidence>)".
// @category Analysis
import ghidra.app.script.GhidraScript;
import ghidra.app.cmd.disassemble.DisassembleCommand;
import ghidra.app.cmd.function.CreateFunctionCmd;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import ghidra.util.exception.DuplicateNameException;
import java.nio.file.*;
import java.util.*;

public class ApplyScriptNames extends GhidraScript {
    boolean redo;   // 2nd arg "redo": also replace names this script set earlier (plate line "Script name:")
    Namespace ns(String path) throws Exception {
        Namespace cur = currentProgram.getGlobalNamespace();
        SymbolTable st = currentProgram.getSymbolTable();
        for (String part : path.split("::")) {
            Namespace n = st.getNamespace(part, cur);
            if (n == null) n = st.createNameSpace(cur, part, SourceType.ANALYSIS);
            cur = n;
        }
        return cur;
    }

    void addPlate(Function f, String line) {
        String c = f.getComment();
        if (c != null && c.contains(line)) return;
        f.setComment(c == null || c.isEmpty() ? line : c + "\n" + line);
    }

    static boolean isDefault(String n) {
        return n.startsWith("FUN_") || n.startsWith("LAB_") || n.startsWith("thunk_FUN_") || n.startsWith("SUB_");
    }

    @Override
    public void run() throws Exception {
        List<String> lines = Files.readAllLines(Paths.get(getScriptArgs()[0]));
        redo = getScriptArgs().length > 1 && getScriptArgs()[1].equals("redo");
        int renamed = 0, created = 0, kept = 0, dup = 0, failed = 0;
        for (String line : lines.subList(1, lines.size())) {
            if (line.trim().isEmpty()) continue;
            String[] c = line.split("\t", -1);
            Address a = toAddr(c[0]);
            String name = c[1], ev = c.length > 2 ? c[2] : "registration call";
            Function f = getFunctionAt(a);
            if (f == null) {
                Function inside = getFunctionContaining(a);
                if (inside != null) { failed++; printf("APPLYSCRIPTNAMES inside %s: %s %s%n", inside.getName(), a, name); continue; }
                if (getInstructionAt(a) == null) new DisassembleCommand(a, null, true).applyTo(currentProgram, monitor);
                if (new CreateFunctionCmd(a).applyTo(currentProgram, monitor)) f = getFunctionAt(a);
                if (f == null) { failed++; printf("APPLYSCRIPTNAMES failed %s %s%n", a, name); continue; }
                created++;
            }
            String old = f.getName(true);
            String plate = f.getComment() == null ? "" : f.getComment();
            boolean ours = redo && plate.contains("Script name: ");
            if (ours) {
                if (old.equals(name)) { continue; }
                // drop the earlier "Script name:" line (and its wrapped continuation) before adding the new one
                StringBuilder keep = new StringBuilder();
                boolean skipping = false;
                for (String pl : plate.split("\n")) {
                    if (pl.startsWith("Script name: ")) { skipping = !pl.trim().endsWith(")") && !pl.contains("; was "); continue; }
                    if (skipping) { skipping = !pl.trim().endsWith(")") && !pl.contains("; was "); continue; }
                    keep.append(keep.length() > 0 ? "\n" : "").append(pl);
                }
                f.setComment(keep.toString());
            }
            if (!ours && !isDefault(f.getName())) { addPlate(f, "Script name: " + name + " (" + ev + ")"); kept++; continue; }
            int k = name.lastIndexOf("::");
            Namespace n = k < 0 ? currentProgram.getGlobalNamespace() : ns(name.substring(0, k));
            String base = k < 0 ? name : name.substring(k + 2);
            try { f.getSymbol().setNameAndNamespace(base, n, SourceType.ANALYSIS); }
            catch (DuplicateNameException e) { f.getSymbol().setNameAndNamespace(base + "_" + a.toString(), n, SourceType.ANALYSIS); dup++; }
            addPlate(f, "Script name: " + name + " (" + ev + "); was " + old);
            renamed++;
        }
        printf("APPLYSCRIPTNAMES renamed=%d createdFunctions=%d keptOtherName=%d duplicateNames=%d failed=%d%n",
            renamed, created, kept, dup, failed);
    }
}
