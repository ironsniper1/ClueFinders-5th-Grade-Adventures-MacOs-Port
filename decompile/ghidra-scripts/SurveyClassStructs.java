// Read-only: for each structure in /classes, prints whether it embeds a base at offset 0 (super_X), any
// other super_ members, whether it has a vtable field and of what type, and whether <name>_vtbl exists.
import ghidra.app.script.GhidraScript;
import ghidra.program.model.data.*;
import java.util.*;

public class SurveyClassStructs extends GhidraScript {
    @Override
    protected void run() throws Exception {
        DataTypeManager dtm = currentProgram.getDataTypeManager();
        Category cat = dtm.getCategory(new CategoryPath("/classes"));
        int n = 0, primary = 0, secondary = 0, ownVtbl = 0, noVtbl = 0;
        Map<String, Integer> vtTypes = new TreeMap<>();
        for (DataType dt : cat.getDataTypes()) {
            if (!(dt instanceof Structure) || dt.getName().endsWith("_vtbl")) continue;
            Structure s = (Structure) dt; n++;
            boolean hasPrimary = false;
            for (DataTypeComponent c : s.getDefinedComponents()) {
                String f = c.getFieldName() == null ? "" : c.getFieldName();
                if (f.startsWith("super_")) { if (c.getOffset() == 0) { primary++; hasPrimary = true; } else secondary++; }
                if (f.equals("vtable") && c.getOffset() == 0) vtTypes.merge(c.getDataType().getName(), 1, Integer::sum);
            }
            if (dtm.getDataType(new CategoryPath("/classes"), s.getName() + "_vtbl") != null) ownVtbl++; else noVtbl++;
        }
        printf("SURVEY structs=%d withPrimaryBase=%d secondaryBases=%d ownVtbl=%d noVtbl=%d%n", n, primary, secondary, ownVtbl, noVtbl);
        for (Map.Entry<String, Integer> e : vtTypes.entrySet()) printf("SURVEY vtable field type %s x%d%n", e.getKey(), e.getValue());
    }
}
