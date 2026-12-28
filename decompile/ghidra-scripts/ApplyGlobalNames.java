// Names global data from a plan TSV: address, name, evidence (header line first). A label is replaced
// only while the primary symbol there is still Ghidra's default (DAT_..., _DAT_..., or none); the
// evidence becomes the address's plate comment.
// args: <plan.tsv> [dry]
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.CodeUnit;
import ghidra.program.model.symbol.*;
import java.nio.file.*;
import java.util.*;

public class ApplyGlobalNames extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] args = getScriptArgs();
        boolean dry = args.length > 1 && args[1].equals("dry");
        List<String> lines = Files.readAllLines(Paths.get(args[0]));
        SymbolTable st = currentProgram.getSymbolTable();
        int renamed = 0, kept = 0;
        for (String line : lines.subList(1, lines.size())) {
            String[] p = line.replace("\uFEFF", "").split("\t", -1);
            if (p.length < 3) continue;
            Address a = toAddr(p[0]);
            Symbol s = st.getPrimarySymbol(a);
            String old = s == null ? "(none)" : s.getName();
            boolean dflt = s == null || s.getSource() == SourceType.DEFAULT || old.matches("_?DAT_[0-9a-f]{8}");
            if (!dflt) { kept++; printf("GLOBALS kept %s @ %s (wanted %s)%n", old, p[0], p[1]); continue; }
            printf("GLOBALS %s -> %s%n", old, p[1]);
            renamed++;
            if (dry) continue;
            if (s == null || s.getSource() == SourceType.DEFAULT) createLabel(a, p[1], true, SourceType.ANALYSIS);
            else s.setName(p[1], SourceType.ANALYSIS);
            setPlateComment(a, p[2]);
        }
        printf("GLOBALS renamed=%d keptOtherName=%d%s%n", renamed, kept, dry ? " (dry)" : "");
    }
}
