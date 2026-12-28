// After ApplyEngineNames.java: renames what RecoverStructsMsvc.java derived from each old class name.
//   data types   Class_X_vtbl, Class_X_vf3 (function definitions), Class_X_... -> New_vtbl, New_vf3, ...
//   fields       super_Class_X (base-class member of a derived struct)       -> super_New
//                Class_X_vf3 (vtable struct entries)                         -> New_vf3
//   labels       vtable_Class_X                                              -> vtable_New
// Comments keep the old names (they record what a thing was called).
// args: <classes.plan.tsv> [dry]
import ghidra.app.script.GhidraScript;
import ghidra.program.model.data.*;
import ghidra.program.model.symbol.*;
import java.nio.file.*;
import java.util.*;

public class RenameClassArtifacts extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] args = getScriptArgs();
        boolean dry = args.length > 1 && args[1].equals("dry");
        Map<String, String> map = new LinkedHashMap<>();
        List<String> lines = Files.readAllLines(Paths.get(args[0]));
        for (String l : lines.subList(1, lines.size())) { String[] p = l.replace("\uFEFF", "").split("\t", -1); if (p.length >= 2) map.put(p[0], p[1]); }
        DataTypeManager dtm = currentProgram.getDataTypeManager();
        int types = 0, fields = 0, labels = 0, clash = 0;
        List<DataType> all = new ArrayList<>();
        dtm.getAllDataTypes().forEachRemaining(all::add);
        for (DataType dt : all) {
            if (dt instanceof Pointer || dt instanceof Array || dt instanceof TypeDef) continue;
            String n = dt.getName();
            for (Map.Entry<String, String> e : map.entrySet()) {
                if (!n.startsWith(e.getKey() + "_")) continue;
                String nn = e.getValue() + n.substring(e.getKey().length());
                if (dtm.getDataType(dt.getCategoryPath(), nn) != null) { clash++; printf("ARTIFACTS type %s exists; %s kept%n", nn, n); break; }
                if (!dry) dt.setName(nn);
                types++; break;
            }
        }
        for (DataType dt : all) {
            if (!(dt instanceof Structure)) continue;
            for (DataTypeComponent c : ((Structure) dt).getDefinedComponents()) {
                String f = c.getFieldName(); if (f == null) continue;
                for (Map.Entry<String, String> e : map.entrySet()) {
                    String nn = null;
                    if (f.equals("super_" + e.getKey())) nn = "super_" + e.getValue();
                    else if (f.startsWith(e.getKey() + "_")) nn = e.getValue() + f.substring(e.getKey().length());
                    if (nn == null) continue;
                    if (!dry) c.setFieldName(nn);
                    fields++; break;
                }
            }
        }
        SymbolTable st = currentProgram.getSymbolTable();
        for (Map.Entry<String, String> e : map.entrySet()) {
            for (Symbol s : st.getGlobalSymbols("vtable_" + e.getKey())) {
                if (!dry) s.setName("vtable_" + e.getValue(), SourceType.ANALYSIS);
                labels++;
            }
        }
        printf("ARTIFACTS types=%d fields=%d labels=%d clashes=%d%s%n", types, fields, labels, clash, dry ? " (dry)" : "");
    }
}
