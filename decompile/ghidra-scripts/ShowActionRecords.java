// Read-only. For each action-name string ("...Action"), finds the ActionCreateRecord {char *name; Action *(*create)(int)}
// that points at it and the vtables the create function writes (itself and its callees, 3 levels deep).
// Also handles Action::registerAction(name, create) called from code (5th Grade).
// Prints: ACTREC <name> record=<addr> create=<addr> vtables=<v1,v2,...>   (in the order written)
// args: <classes.tsv>
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.mem.*;
import ghidra.program.model.scalar.Scalar;
import ghidra.program.model.symbol.*;
import java.nio.file.*;
import java.util.*;

public class ShowActionRecords extends GhidraScript {
    Set<Long> vts = new HashSet<>();
    void scan(Function f, int depth, Set<Function> seen, List<String> out) {
        if (f == null || !seen.add(f)) return;
        if (f.isThunk()) { scan(f.getThunkedFunction(false), depth, seen, out); return; }
        for (Instruction in : currentProgram.getListing().getInstructions(f.getBody(), true)) {
            if (in.getMnemonicString().equals("MOV") && in.getNumOperands() == 2) {
                Object[] o = in.getOpObjects(1);
                if (o.length == 1 && o[0] instanceof Scalar && vts.contains(((Scalar) o[0]).getUnsignedValue()) && in.getDefaultOperandRepresentation(0).startsWith("dword ptr ["))
                    out.add(String.format("%08x", ((Scalar) o[0]).getUnsignedValue()));
            }
            if (depth > 0 && in.getFlowType().isCall())
                for (Address t : in.getFlows()) scan(getFunctionAt(t), depth - 1, seen, out);
        }
    }
    @Override
    protected void run() throws Exception {
        for (String l : Files.readAllLines(Paths.get(getScriptArgs()[0])).subList(1, 0 + Files.readAllLines(Paths.get(getScriptArgs()[0])).size()))
            vts.add(Long.parseLong(l.split("\t")[0], 16));
        Memory mem = currentProgram.getMemory();
        for (Data d : currentProgram.getListing().getDefinedData(true)) {
            Object v = d.getValue();
            if (!(v instanceof String)) continue;
            String s = (String) v;
            if (!s.matches("[A-Za-z][A-Za-z0-9]{2,39}Action")) continue;
            for (Reference r : getReferencesTo(d.getAddress())) {
                Address ra = r.getFromAddress();
                String kind = getInstructionAt(ra) != null ? "code" : "data";
                if (kind.equals("code")) {
                    // registerAction(name, create): the create function is the other pushed address in the same function
                    Function reg = getFunctionContaining(ra);
                    for (Instruction in : currentProgram.getListing().getInstructions(reg.getBody(), true)) {
                        if (!in.getMnemonicString().equals("PUSH")) continue;
                        Object[] o = in.getOpObjects(0);
                        if (o.length != 1 || !(o[0] instanceof Scalar)) continue;
                        Function cf = getFunctionAt(toAddr(((Scalar) o[0]).getUnsignedValue()));
                        if (cf == null) continue;
                        List<String> out = new ArrayList<>();
                        scan(cf, 3, new HashSet<>(), out);
                        printf("ACTREC %s register=%s create=%s(%s) vtables=%s%n", s, reg.getEntryPoint(), cf.getEntryPoint(), cf.getName(), String.join(",", out));
                    }
                    continue;
                }
                long fp = mem.getInt(ra.add(4)) & 0xffffffffL;
                Function cf = getFunctionAt(toAddr(fp));
                List<String> out = new ArrayList<>();
                scan(cf, 3, new HashSet<>(), out);
                printf("ACTREC %s record=%s create=%08x(%s) vtables=%s%n", s, ra, fp, cf == null ? "-" : cf.getName(), String.join(",", out));
            }
        }
    }
}
