// Removes plate-comment lines that start with a given prefix from the functions listed in a TSV
// (address, prefix; header row first). Used to take out a bad "Name fixed:" line left by a faulty plan.
// args: <strip.tsv>
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.*;
import java.nio.file.*;
import java.util.*;

public class StripCommentLines extends GhidraScript {
    @Override
    protected void run() throws Exception {
        List<String> lines = Files.readAllLines(Paths.get(getScriptArgs()[0]));
        int removed = 0;
        for (String l : lines.subList(1, lines.size())) {
            String[] p = l.replace("\uFEFF", "").split("\t", -1);
            if (p.length < 2) continue;
            Function f = getFunctionAt(toAddr(p[0]));
            if (f == null || f.getComment() == null) { printf("STRIP skip %s%n", p[0]); continue; }
            List<String> keep = new ArrayList<>();
            for (String c : f.getComment().split("\n", -1)) { if (c.startsWith(p[1])) removed++; else keep.add(c); }
            f.setComment(String.join("\n", keep));
        }
        printf("STRIP removed=%d%n", removed);
    }
}
