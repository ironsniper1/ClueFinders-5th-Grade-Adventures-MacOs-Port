// Names constructors and destructors from notes\classes\ctor_dtor.plan.tsv (address, class, kind, evidence):
// a function still named ctor_or_dtor* inside class X becomes X::X (ctor) or X::~X (dtor), with the evidence
// on its plate. Functions with any other name are left alone.
// args: <ctor_dtor.plan.tsv> [dry]
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import java.nio.file.*;
import java.util.*;

public class ApplyCtorDtorNames extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] a = getScriptArgs();
        boolean dry = a.length > 1 && a[1].equals("dry");
        int ctors = 0, dtors = 0, skipped = 0;
        List<String> lines = Files.readAllLines(Paths.get(a[0]));
        for (String l : lines.subList(1, lines.size())) {
            String[] p = l.replace("\uFEFF", "").split("\t", -1);
            if (p.length < 4) continue;
            Function f = getFunctionAt(toAddr(p[0]));
            if (f == null || !f.getName().startsWith("ctor_or_dtor") || !f.getParentNamespace().getName().equals(p[1])) { skipped++; continue; }
            String nn = p[2].equals("dtor") ? "~" + p[1] : p[1];
            if (!dry) {
                String old = f.getName();
                f.setName(nn, SourceType.ANALYSIS);
                String pc = f.getComment() == null ? "" : f.getComment() + "\n";
                f.setComment(pc + (p[2].equals("dtor") ? "Destructor" : "Constructor") + ": " + p[3] + "; was " + old);
            }
            if (p[2].equals("dtor")) dtors++; else ctors++;
        }
        printf("CTORDTOR constructors=%d destructors=%d skipped=%d%s%n", ctors, dtors, skipped, dry ? " (dry)" : "");
    }
}
