// Applies tools\Plan-EngineNames.ps1's plan: the engine DLLs' real names for the game's copy of the engine.
// 1. classes.plan.tsv (old, new, evidence): renames the class namespace and the structure data type of
//    the same name (made by RecoverStructsMsvc.java), and notes it on the vtable label's plate.
// 2. names.plan.tsv (address, class, name, mode, note): mode "rename" names the function and moves it into
//    the class namespace (class "-" = global), turning a one-parameter __fastcall into __thiscall;
//    mode "note" keeps the name. Both add the note line to the plate comment (once).
// args: <classes.plan.tsv> <names.plan.tsv> [dry]
import ghidra.app.script.GhidraScript;
import ghidra.app.util.NamespaceUtils;
import ghidra.program.model.address.Address;
import ghidra.program.model.data.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import java.nio.file.*;
import java.util.*;

public class ApplyEngineNames extends GhidraScript {
    private void addNote(Function f, String note) {
        String plate = f.getComment() == null ? "" : f.getComment();
        if (plate.contains(note)) return;
        f.setComment(plate.isEmpty() ? note : plate + "\n" + note);
    }

    @Override
    protected void run() throws Exception {
        String[] args = getScriptArgs();
        boolean dry = args.length > 2 && args[2].equals("dry");
        SymbolTable st = currentProgram.getSymbolTable();
        Namespace global = currentProgram.getGlobalNamespace();
        DataTypeManager dtm = currentProgram.getDataTypeManager();
        int classes = 0, types = 0, classSkip = 0, classDone = 0, merged = 0;
        for (String line : Files.readAllLines(Paths.get(args[0])).subList(1, Files.readAllLines(Paths.get(args[0])).size())) {
            String[] p = line.replace("\uFEFF", "").split("\t", -1);
            if (p.length < 2) continue;
            Namespace ns = st.getNamespace(p[0], global);
            if (ns == null && st.getNamespace(p[1], global) != null) { classDone++; continue; }   // renamed in an earlier run
            if (ns == null) { printf("CLASSES no namespace %s%n", p[0]); classSkip++; continue; }
            Namespace into = st.getNamespace(p[1], global);
            if (into != null) {
                // an earlier run made the namespace for matched functions: merge the Class_ members into it
                printf("CLASSES %s merged into existing %s%n", p[0], p[1]);
                if (dry) { classes++; continue; }
                if (!(into instanceof GhidraClass)) into = NamespaceUtils.convertNamespaceToClass(into);
                List<Symbol> syms = new ArrayList<>();
                st.getSymbols(ns).forEachRemaining(syms::add);
                for (Symbol s : syms) { s.setNamespace(into); if (s.getName().equals(p[0])) s.setName(p[1], SourceType.ANALYSIS); else if (s.getName().equals("~" + p[0])) s.setName("~" + p[1], SourceType.ANALYSIS); }   // constructors named after the old class
                ns.getSymbol().delete();
                classes++; merged++;
                List<DataType> olds = new ArrayList<>(), news = new ArrayList<>();
                dtm.getAllDataTypes().forEachRemaining(dt -> { if (dt instanceof Pointer) return; if (dt.getName().equals(p[0])) olds.add(dt); else if (dt.getName().equals(p[1])) news.add(dt); });
                for (DataType dt : olds) {
                    DataType placeholder = null;
                    for (DataType n : news) if (n.isNotYetDefined() || n.getLength() <= 1) placeholder = n;
                    if (placeholder != null) dtm.replaceDataType(placeholder, dt, true);
                    if (dtm.getDataType(dt.getCategoryPath(), p[1]) != null) { printf("CLASSES type %s exists in %s; %s kept%n", p[1], dt.getCategoryPath(), p[0]); continue; }
                    dt.setName(p[1]); types++;
                }
                continue;
            }
            printf("CLASSES %s -> %s%n", p[0], p[1]);
            if (dry) { classes++; continue; }
            ns.getSymbol().setName(p[1], SourceType.ANALYSIS);
            { List<Symbol> cs = new ArrayList<>(); st.getSymbols(ns).forEachRemaining(cs::add); for (Symbol s : cs) { if (s.getName().equals(p[0])) s.setName(p[1], SourceType.ANALYSIS); else if (s.getName().equals("~" + p[0])) s.setName("~" + p[1], SourceType.ANALYSIS); } }   // constructors named after the old class
            classes++;
            List<DataType> found = new ArrayList<>();
            dtm.getAllDataTypes().forEachRemaining(dt -> { if (dt.getName().equals(p[0]) && !(dt instanceof Pointer)) found.add(dt); });
            for (DataType dt : found) {
                if (dtm.getDataType(dt.getCategoryPath(), p[1]) != null) { printf("CLASSES type %s exists in %s%n", p[1], dt.getCategoryPath()); continue; }
                dt.setName(p[1]); types++;
                if (dt instanceof Structure && p.length > 2) {
                    String d = dt.getDescription() == null ? "" : dt.getDescription();
                    dt.setDescription((d.isEmpty() ? "" : d + "\n") + "Engine class " + p[1] + "; was " + p[0] + " (" + p[2] + ")");
                }
            }
        }
        List<String> lines = Files.readAllLines(Paths.get(args[1]));
        int renamed = 0, noted = 0, same = 0, missing = 0, conv = 0;
        for (String line : lines.subList(1, lines.size())) {
            String[] p = line.replace("\uFEFF", "").split("\t", -1);
            if (p.length < 5) continue;
            Function f = getFunctionAt(toAddr(p[0]));
            if (f == null) { missing++; printf("NAMES no function at %s%n", p[0]); continue; }
            String old = f.getName(true);
            if (dry) { if (p[3].equals("rename")) renamed++; else noted++; continue; }
            if (p[3].equals("rename")) {
                String want = p[1].equals("-") ? p[2] : p[1] + "::" + p[2];
                if (old.equals(want)) { same++; addNote(f, p[4]); continue; }
                Namespace ns = global;
                if (!p[1].equals("-")) {
                    ns = st.getNamespace(p[1], global);
                    if (ns == null) ns = st.createClass(global, p[1], SourceType.ANALYSIS);
                    else if (!(ns instanceof GhidraClass)) ns = NamespaceUtils.convertNamespaceToClass(ns);
                }
                f.setParentNamespace(ns);
                f.setName(p[2], SourceType.ANALYSIS);
                if (!p[1].equals("-") && "__fastcall".equals(f.getCallingConventionName()) && f.getParameterCount() <= 1) {
                    f.updateFunction("__thiscall", f.getReturn(), new ArrayList<Variable>(),
                        Function.FunctionUpdateType.DYNAMIC_STORAGE_ALL_PARAMS, true, SourceType.ANALYSIS);
                    conv++;
                }
                addNote(f, p[4] + "; was " + old);
                renamed++;
            } else { addNote(f, p[4]); noted++; }
        }
        printf("ENGINE classes renamed=%d (merged %d, already %d) types renamed=%d classes skipped=%d; functions renamed=%d alreadyNamed=%d noted=%d noFunction=%d fastcallToThiscall=%d%s%n",
            classes, merged, classDone, types, classSkip, renamed, same, noted, missing, conv, dry ? " (dry)" : "");
    }
}
