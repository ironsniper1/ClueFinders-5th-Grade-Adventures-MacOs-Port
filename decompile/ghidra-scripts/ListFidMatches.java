// Read-only. Searches Ghidra's Function ID databases (Visual Studio runtime libraries) for every function and
// prints the candidates: FID <addr> <current name> <score> <library> <name>[|<name>...]. A line is "unique"
// when every match above the threshold has the same name (after dropping a leading '_' difference is NOT done:
// names must be identical). args: [threshold, default 14.6 as in Ghidra's Function ID analyzer]
import ghidra.app.script.GhidraScript;
import ghidra.feature.fid.service.*;
import ghidra.feature.fid.db.*;
import ghidra.program.model.listing.Function;
import java.util.*;

public class ListFidMatches extends GhidraScript {
    @Override
    protected void run() throws Exception {
        float thr = getScriptArgs().length > 0 ? Float.parseFloat(getScriptArgs()[0]) : 14.6f;
        FidService service = new FidService();
        FidQueryService q = service.openFidQueryService(new FidProgramID(currentProgram, false), false);
        try {
            FidProgramSeeker seeker = service.getProgramSeeker(currentProgram, q, thr);
            List<FidSearchResult> res = seeker.search(monitor);
            int uniq = 0, multi = 0;
            for (FidSearchResult r : res) {
                Function f = r.function;
                if (r.matches == null || r.matches.isEmpty()) continue;
                TreeSet<String> names = new TreeSet<>(); float best = 0; String lib = "";
                for (FidMatch m : r.matches) {
                    if (m.getOverallScore() < thr) continue;
                    names.add(m.getFunctionRecord().getName());
                    if (m.getOverallScore() > best) { best = m.getOverallScore(); LibraryRecord l = m.getLibraryRecord(); lib = l == null ? "?" : l.getLibraryFamilyName() + "-" + l.getLibraryVersion(); }
                }
                if (names.isEmpty()) continue;
                if (names.size() == 1) uniq++; else multi++;
                printf("FID %s %s %.1f %s %s%n", f.getEntryPoint(), f.getName(true), best, lib.replace(' ', '_'), String.join("|", names));
            }
            printf("FIDSUM results=%d unique=%d ambiguous=%d%n", res.size(), uniq, multi);
        } finally { q.close(); }
    }
}
