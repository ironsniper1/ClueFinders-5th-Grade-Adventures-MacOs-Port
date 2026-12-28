// Renames labels from a plan TSV: address, old, new, evidence (header line first). The primary symbol at the
// address must currently be named <old>, or the row is skipped. The evidence is added to the plate comment.
// args: <plan.tsv> [dry]
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.CodeUnit;
import ghidra.program.model.symbol.*;
import java.nio.file.*;
import java.util.*;

public class RenameLabels extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] a = getScriptArgs();
        boolean dry = a.length > 1 && a[1].equals("dry");
        int done = 0, skipped = 0;
        List<String> lines = Files.readAllLines(Paths.get(a[0]));
        for (String l : lines.subList(1, lines.size())) {
            String[] p = l.replace("\uFEFF", "").split("\t", -1);
            if (p.length < 4) continue;
            Address at = toAddr(p[0]);
            Symbol s = currentProgram.getSymbolTable().getPrimarySymbol(at);
            if (s == null || !s.getName().equals(p[1])) { printf("LABELS skip %s: is %s%n", p[0], s == null ? "-" : s.getName()); skipped++; continue; }
            printf("LABELS %s %s -> %s%n", p[0], p[1], p[2]);
            done++;
            if (dry) continue;
            s.setName(p[2], SourceType.USER_DEFINED);
            CodeUnit cu = currentProgram.getListing().getCodeUnitAt(at);
            if (cu != null) {
                String c = cu.getComment(CodeUnit.PLATE_COMMENT);
                cu.setComment(CodeUnit.PLATE_COMMENT, (c == null ? "" : c + "\n") + p[3] + "; was " + p[1]);
            }
        }
        printf("LABELS renamed=%d skipped=%d%s%n", done, skipped, dry ? " (dry)" : "");
    }
}
