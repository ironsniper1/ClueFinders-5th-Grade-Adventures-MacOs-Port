// Types fields and globals from tools\Plan-FieldTypes.ps1 (kind, owner, at, type, votes, evidence) as pointers
// to the class structure. Only a field or global that is still untyped (undefined*, int, uint, pointer to
// undefined/void) is changed: an existing class type is never replaced. A struct field is changed in the owner
// and in every flattened subclass (description "Flattened: fields of ... owner ...") while the copy is untyped.
// args: <field_types.plan.tsv> [dry]
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.data.*;
import ghidra.program.model.listing.*;
import java.nio.file.*;
import java.util.*;

public class ApplyFieldTypes extends GhidraScript {
    static boolean untyped(DataType t) {
        if (t == null) return true;
        if (t instanceof Pointer) { DataType p = ((Pointer) t).getDataType(); return p == null || p instanceof Undefined || p instanceof VoidDataType || p.getName().startsWith("undefined"); }
        String n = t.getName();
        return t instanceof Undefined || n.startsWith("undefined") || n.equals("int") || n.equals("uint") || n.equals("dword");
    }
    @Override
    protected void run() throws Exception {
        String[] a = getScriptArgs();
        boolean dry = a.length > 1 && a[1].equals("dry");
        DataTypeManager dtm = currentProgram.getDataTypeManager();
        CategoryPath cat = new CategoryPath("/classes");
        List<Structure> flat = new ArrayList<>();
        for (DataType d : dtm.getCategory(cat).getDataTypes()) if (d instanceof Structure && d.getDescription() != null && d.getDescription().contains("Flattened: fields of ")) flat.add((Structure) d);
        int fields = 0, copies = 0, globals = 0, kept = 0, missing = 0;
        List<String> lines = Files.readAllLines(Paths.get(a[0]));
        for (String l : lines.subList(1, lines.size())) {
            String[] p = l.replace("\uFEFF", "").split("\t", -1);
            if (p.length < 6) continue;
            DataType cls = dtm.getDataType(cat, p[3]);
            if (!(cls instanceof Structure)) { missing++; continue; }
            DataType ptr = new PointerDataType(cls, dtm);
            String cmt = "holds a " + p[3] + " (" + p[4] + " uses): " + p[5];
            if (p[0].equals("struct")) {
                List<Structure> targets = new ArrayList<>();
                DataType o = dtm.getDataType(cat, p[1]);
                if (o instanceof Structure) targets.add((Structure) o);
                for (Structure d : flat) {
                    String desc = d.getDescription();
                    String ch = desc.substring(desc.indexOf("Flattened: fields of ") + 21).split(" inlined")[0];
                    if (Arrays.asList(ch.split(" : ")).contains(p[1])) targets.add(d);
                }
                int off = Integer.decode(p[2]);
                for (Structure s : targets) {
                    DataTypeComponent c = s.getComponentAt(off);
                    if (c == null || c.getOffset() != off || c.getLength() != 4 || !untyped(c.getDataType())) { kept++; continue; }
                    if (!dry) s.replaceAtOffset(off, ptr, 4, c.getFieldName(), (c.getComment() == null ? "" : c.getComment() + "; ") + cmt);
                    if (s == o) fields++; else copies++;
                }
            } else {
                Address ad = null;
                if (p[2].startsWith("DAT_")) ad = toAddr(p[2].substring(4));
                else for (ghidra.program.model.symbol.Symbol sy : currentProgram.getSymbolTable().getGlobalSymbols(p[2])) ad = sy.getAddress();
                if (ad == null) { missing++; continue; }
                Data d = getDataAt(ad);
                if (d != null && !untyped(d.getDataType())) { kept++; continue; }
                if (!dry) {
                    clearListing(ad, ad.add(3));
                    createData(ad, ptr);
                    setEOLComment(ad, cmt);
                }
                globals++;
            }
        }
        printf("FTYPES fields=%d subclassCopies=%d globals=%d keptTyped=%d missing=%d%s%n", fields, copies, globals, kept, missing, dry ? " (dry)" : "");
    }
}
