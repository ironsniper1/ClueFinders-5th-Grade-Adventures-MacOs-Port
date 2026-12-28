// Read-only: for each "Removing unreachable block (ram,0x...)" warning in an export, explains the block:
// how it can be entered (references to it, fall-through from the instruction before) and, when the
// instruction before is a CALL to a function marked non-returning, whether that function really never
// returns (it has a RET instruction -> the mark is suspect).
// args: <export .c file>
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import java.nio.file.*;
import java.util.*;
import java.util.regex.*;

public class CheckUnreachableBlocks extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String text = new String(Files.readAllBytes(Paths.get(getScriptArgs()[0])), "UTF-8");
        Matcher m = Pattern.compile("// ---- (\\S+) @ ([0-9a-f]{8})|Removing unreachable block \\(ram,0x([0-9a-f]+)\\)").matcher(text);
        String fn = "?"; Map<String, String> kinds = new TreeMap<>(); int n = 0;
        Map<String, Integer> tally = new TreeMap<>();
        while (m.find()) {
            if (m.group(1) != null) { fn = m.group(1) + " @ " + m.group(2); continue; }
            Address b = toAddr(m.group(3)); n++;
            Instruction prev = getInstructionBefore(b);
            boolean falls = prev != null && prev.getFallThrough() != null && prev.getFallThrough().equals(b);
            List<String> from = new ArrayList<>();
            for (Reference r : getReferencesTo(b)) if (r.getReferenceType().isFlow()) from.add(r.getFromAddress() + " " + r.getReferenceType());
            String kind;
            Function callee = null;
            if (prev != null && prev.getFlowType().isCall()) for (Reference r : prev.getReferencesFrom()) { Function c = getFunctionAt(r.getToAddress()); if (c != null) callee = c.isThunk() ? c.getThunkedFunction(true) : c; }
            if (from.isEmpty() && !falls) kind = "no way in (dead code)";
            else if (callee != null && callee.hasNoReturn()) {
                boolean ret = false;
                if (!callee.isExternal()) for (Instruction i : currentProgram.getListing().getInstructions(callee.getBody(), true)) if (i.getFlowType().isTerminal() && i.getMnemonicString().startsWith("RET")) ret = true;
                kind = ret ? "after call to " + callee.getName() + " marked no-return BUT IT HAS A RET" : "after call to " + callee.getName() + " (really does not return)";
            } else kind = "entered by " + (falls ? "fall-through " : "") + from + " (decompiler proved the condition constant)";
            String k = kind.replaceAll("\\[.*\\]", "[..]").replaceAll("0x[0-9a-f]+", "N");
            tally.merge(k.length() > 90 ? k.substring(0, 90) : k, 1, Integer::sum);
            printf("UNR %s in %s: %s; before: %s%n", b, fn, kind, prev);
        }
        printf("UNR total %d%n", n);
        for (Map.Entry<String, Integer> e : tally.entrySet()) printf("UNR kind %3d  %s%n", e.getValue(), e.getKey());
    }
}
