// Moves functions into the class found by tools\Plan-MethodClasses.ps1 (address, name, class, votes, round,
// evidence) and makes them __thiscall, so `this` is typed with the class's structure from /classes.
// A function already inside a class is left alone. If Ghidra would type `this` with anything other than the
// /classes structure of that name, the change is undone for that function.
// args: <method_classes.plan.tsv> [dry]
import ghidra.app.script.GhidraScript;
import ghidra.app.util.NamespaceUtils;
import ghidra.program.model.data.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import java.nio.file.*;
import java.util.*;

public class ApplyMethodClasses extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] a = getScriptArgs();
        boolean dry = a.length > 1 && a[1].equals("dry");
        SymbolTable st = currentProgram.getSymbolTable();
        DataTypeManager dtm = currentProgram.getDataTypeManager();
        List<String> lines = Files.readAllLines(Paths.get(a[0]));
        int moved = 0, already = 0, noClass = 0, badThis = 0, shown = 0;
        for (String l : lines.subList(1, lines.size())) {
            String[] p = l.replace("\uFEFF", "").split("\t", -1);
            if (p.length < 6) continue;
            Function f = getFunctionAt(toAddr(p[0]));
            if (f == null) continue;
            if (f.getParentNamespace() instanceof GhidraClass) { already++; continue; }
            DataType want = dtm.getDataType(new CategoryPath("/classes"), p[2]);
            if (!(want instanceof Structure)) { noClass++; continue; }
            int tx = currentProgram.startTransaction("class " + p[2]);
            boolean keep = false;
            try {
                Namespace ns = st.getNamespace(p[2], currentProgram.getGlobalNamespace());
                if (ns == null) ns = st.createClass(currentProgram.getGlobalNamespace(), p[2], SourceType.USER_DEFINED);
                else if (!(ns instanceof GhidraClass)) ns = NamespaceUtils.convertNamespaceToClass(ns);
                f.setParentNamespace(ns);
                f.setCallingConvention("__thiscall");
                Parameter t = f.getParameterCount() > 0 ? f.getParameter(0) : null;
                DataType got = t == null ? null : t.getDataType();
                boolean ok = got instanceof Pointer && ((Pointer) got).getDataType() != null && ((Pointer) got).getDataType().isEquivalent(want)
                    && ((Pointer) got).getDataType().getCategoryPath().equals(want.getCategoryPath());
                if (!ok) { badThis++; if (shown++ < 10) printf("MCLASS %s: this would be %s, not /classes/%s; left%n", f.getName(), got, p[2]); }
                else {
                    String pc = f.getComment() == null ? "" : f.getComment() + "\n";
                    f.setComment(pc + "Class " + p[2] + " (" + p[3] + " call" + (p[3].equals("1") ? "" : "s") + "): " + p[5]);
                    keep = !dry; moved++;
                }
            } catch (Exception e) { printf("MCLASS %s: %s%n", f.getName(), e.getMessage()); }
            finally { currentProgram.endTransaction(tx, keep); }
        }
        printf("MCLASS moved=%d alreadyInClass=%d noStruct=%d thisNotClassStruct=%d%s%n", moved, already, noClass, badThis, dry ? " (dry)" : "");
    }
}
