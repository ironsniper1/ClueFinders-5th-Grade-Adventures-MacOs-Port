// Types parameters from tools\Plan-ParamTypes.ps1 (address, function, param (1-based, without this), type,
// votes, evidence) as pointers to the class structure. Only a parameter that is still untyped is changed.
// args: <param_types.plan.tsv> [dry]
import ghidra.app.script.GhidraScript;
import ghidra.program.model.data.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import java.nio.file.*;
import java.util.*;

public class ApplyParamTypes extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] a = getScriptArgs();
        boolean dry = a.length > 1 && a[1].equals("dry");
        DataTypeManager dtm = currentProgram.getDataTypeManager();
        int typed = 0, kept = 0, missing = 0;
        List<String> lines = Files.readAllLines(Paths.get(a[0]));
        for (String l : lines.subList(1, lines.size())) {
            String[] p = l.replace("\uFEFF", "").split("\t", -1);
            if (p.length < 6) continue;
            Function f = getFunctionAt(toAddr(p[0]));
            DataType cls = dtm.getDataType(new CategoryPath("/classes"), p[3]);
            if (f == null || !(cls instanceof Structure)) { missing++; continue; }
            List<Parameter> ps = new ArrayList<>();
            for (Parameter q : f.getParameters()) if (!q.isAutoParameter() && !"this".equals(q.getName())) ps.add(q);
            int i = Integer.parseInt(p[2]) - 1;
            if (i < 0 || i >= ps.size()) { missing++; continue; }
            Parameter q = ps.get(i);
            DataType t = q.getDataType();
            boolean untyped = t instanceof Undefined || t.getName().startsWith("undefined") || t.getName().matches("int|uint|long|ulong|dword")
                || (t instanceof Pointer && (((Pointer) t).getDataType() == null || ((Pointer) t).getDataType() instanceof VoidDataType || ((Pointer) t).getDataType().getName().startsWith("undefined") || ((Pointer) t).getDataType().getName().matches("int|uint")));
            if (!untyped || t.getLength() != 4) { kept++; continue; }
            if (!dry) {
                q.setDataType(new PointerDataType(cls, dtm), SourceType.USER_DEFINED);
                String pc = f.getComment() == null ? "" : f.getComment() + "\n";
                f.setComment(pc + "Parameter " + q.getName() + " is a " + p[3] + " (every call site, " + p[4] + "): " + p[5]);
            }
            typed++;
        }
        printf("PTYPES typed=%d keptTyped=%d missing=%d%s%n", typed, kept, missing, dry ? " (dry)" : "");
    }
}
