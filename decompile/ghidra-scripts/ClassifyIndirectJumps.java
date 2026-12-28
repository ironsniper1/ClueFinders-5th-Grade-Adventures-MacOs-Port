// Read-only: classifies the indirect jumps the decompiler could not recover (addresses from the export's
// "Could not recover jumptable at 0x..." warnings) by instruction form:
//   table    JMP [reg*4 + const]      a switch: its case code is missing from the C unless recovered
//   tail     JMP [reg + disp] / JMP reg / JMP [const]   an indirect tail call: "treat as call" is right
// For table jumps it also reports whether the case targets lie inside the function body.
// args: <export .c file> [list]
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.scalar.Scalar;
import ghidra.program.model.lang.Register;
import java.nio.file.*;
import java.util.*;
import java.util.regex.*;

public class ClassifyIndirectJumps extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] a = getScriptArgs();
        boolean list = a.length > 1 && a[1].equals("list");
        String text = new String(Files.readAllBytes(Paths.get(a[0])), "UTF-8");
        Matcher m = Pattern.compile("Could not recover jumptable at 0x([0-9a-f]+)").matcher(text);
        Set<String> sites = new TreeSet<>();
        while (m.find()) sites.add(m.group(1));
        int table = 0, tail = 0, other = 0, inBody = 0;
        for (String s : sites) {
            Address ad = toAddr(s);
            Instruction i = getInstructionAt(ad);
            if (i == null) { other++; continue; }
            String op = i.getDefaultOperandRepresentation(0);
            Function f = getFunctionContaining(ad);
            boolean isTable = op.matches(".*\\[\\w+\\*0x4 \\+ 0x[0-9a-f]+\\].*");
            // JMP reg, with reg loaded from a table a few instructions back
            if (!isTable && op.matches("[A-Z]{3}")) {
                Instruction p = i;
                for (int k = 0; k < 4 && p != null; k++) {
                    p = p.getPrevious();
                    if (p != null && p.getMnemonicString().equals("MOV") && p.getDefaultOperandRepresentation(0).equals(op)
                            && p.getDefaultOperandRepresentation(1).matches(".*\\[\\w+\\*0x4 \\+ 0x[0-9a-f]+\\].*")) {
                        printf("IJ regtable %s %s <- %s %s in %s%n", ad, i, p.getAddress(), p, f == null ? "-" : f.getName());
                        other++;
                        break;
                    }
                }
            }
            if (isTable) {
                table++;
                long t = -1;
                for (Object o : i.getOpObjects(0)) if (o instanceof Scalar) t = ((Scalar) o).getUnsignedValue();
                long first = getInt(toAddr(t)) & 0xffffffffL;
                boolean ib = f != null && f.getBody().contains(toAddr(first));
                if (ib) inBody++;
                if (list) printf("IJ table %s %s  %s  first case %08x %s%n", ad, i, f == null ? "-" : f.getName(), first, ib ? "in body" : "NOT in body");
            } else { tail++; if (list) printf("IJ tail %s %s%n", ad, i); }
        }
        printf("IJ sites=%d table=%d (cases in body %d) tailOrPointer=%d other=%d%n", sites.size(), table, inBody, tail, other);
    }
}
