// Corrects function names that the game itself contradicts, from notes\classes\method_names.fix.tsv
// (address, expect, class, name, evidence): the function at address must currently be named <expect>
// (Class::name) or it is skipped. It is renamed to <name> and moved into <class>; a return type or a
// parameter typed as a pointer to the old class's structure becomes a pointer to the new class's
// structure (return) or undefined4 (parameter, since the old type came from the wrong prototype).
// The old class namespace is removed if nothing is left in it. The evidence goes on the plate.
// args: <method_names.fix.tsv> [dry]
import ghidra.app.script.GhidraScript;
import ghidra.app.util.NamespaceUtils;
import ghidra.program.model.data.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import java.nio.file.*;
import java.util.*;

public class ApplyMethodFixes extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] a = getScriptArgs();
        boolean dry = a.length > 1 && a[1].equals("dry");
        SymbolTable st = currentProgram.getSymbolTable();
        Namespace global = currentProgram.getGlobalNamespace();
        DataTypeManager dtm = currentProgram.getDataTypeManager();
        int fixed = 0, skipped = 0, retyped = 0, removedNs = 0;
        Set<Namespace> oldNs = new LinkedHashSet<>();
        List<String> lines = Files.readAllLines(Paths.get(a[0]));
        for (String l : lines.subList(1, lines.size())) {
            String[] p = l.replace("\uFEFF", "").split("\t", -1);
            if (p.length < 5) continue;
            // an empty name would reset the function to Ghidra's default FUN_ name
            if (p[3].trim().isEmpty()) { printf("MFIX skip %s: empty name%n", p[0]); skipped++; continue; }
            Function f = getFunctionAt(toAddr(p[0]));
            String cur = f == null ? "-" : f.getParentNamespace().getName() + "::" + f.getName();
            if (f == null || !cur.equals(p[1])) { printf("MFIX skip %s: is %s, expected %s%n", p[0], cur, p[1]); skipped++; continue; }
            // class "Global" (or "-") keeps a global function global
            Namespace to = p[2].equals("Global") || p[2].equals("-") ? global : st.getNamespace(p[2], global);
            if (to == null) { printf("MFIX skip %s: no class %s%n", p[0], p[2]); skipped++; continue; }
            String oldCls = f.getParentNamespace().getName();
            DataType oldDt = null, newDt = null;
            for (DataType t : (Iterable<DataType>) () -> dtm.getAllDataTypes()) {
                if (!(t instanceof Structure)) continue;
                if (t.getName().equals(oldCls) && oldDt == null) oldDt = t;
                if (t.getName().equals(p[2]) && t.getCategoryPath().getPath().equals("/classes")) newDt = t;
            }
            printf("MFIX %s %s -> %s::%s%n", p[0], cur, p[2], p[3]);
            fixed++;
            if (dry) continue;
            if (!f.getParentNamespace().isGlobal()) oldNs.add(f.getParentNamespace());
            if (!to.isGlobal() && !(to instanceof GhidraClass)) to = NamespaceUtils.convertNamespaceToClass(to);
            f.setParentNamespace(to);
            f.setName(p[3], SourceType.USER_DEFINED);
            if (oldDt != null) {
                DataType rt = f.getReturnType();
                if (rt instanceof Pointer && ((Pointer) rt).getDataType() != null && ((Pointer) rt).getDataType().isEquivalent(oldDt) && newDt != null) {
                    f.setReturnType(new PointerDataType(newDt, dtm), SourceType.USER_DEFINED); retyped++;
                }
                for (Parameter q : f.getParameters()) {
                    if (q.isAutoParameter()) continue;
                    DataType qt = q.getDataType();
                    if (qt instanceof Pointer && ((Pointer) qt).getDataType() != null && ((Pointer) qt).getDataType().isEquivalent(oldDt)) {
                        q.setDataType(Undefined4DataType.dataType, SourceType.USER_DEFINED); retyped++;
                    }
                }
            }
            String pc = f.getComment() == null ? "" : f.getComment() + "\n";
            f.setComment(pc + "Name fixed: " + p[4] + "; was " + cur);
        }
        if (!dry) for (Namespace ns : oldNs) {
            if (!st.getSymbols(ns).hasNext()) { ns.getSymbol().delete(); removedNs++; }
        }
        printf("MFIX fixed=%d skipped=%d retyped=%d removedNamespaces=%d%s%n", fixed, skipped, retyped, removedNs, dry ? " (dry)" : "");
    }
}
