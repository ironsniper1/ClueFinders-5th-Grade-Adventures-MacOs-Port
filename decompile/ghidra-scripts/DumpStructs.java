// Read-only: prints the named fields of the given structures.
// Args: struct names (comma separated). Output lines: "STRUCT <name>\t0x<offset>\t<field>\t<type>"
// @category CF5
import ghidra.app.script.GhidraScript;
import ghidra.program.model.data.*;
import java.util.*;

public class DumpStructs extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        Set<String> want = new HashSet<>();
        if (args.length > 0) for (String s : args[0].split(",")) want.add(s.trim());
        DataTypeManager dtm = currentProgram.getDataTypeManager();
        Iterator<Structure> it = dtm.getAllStructures();
        while (it.hasNext()) {
            Structure st = it.next();
            if (!want.isEmpty() && !want.contains(st.getName())) continue;
            for (DataTypeComponent c : st.getDefinedComponents()) {
                String n = c.getFieldName();
                if (n == null || n.startsWith("field_0x") || n.startsWith("field") && n.matches("field\\d+_0x.*")) continue;
                println(String.format("STRUCT %s\t0x%x\t%s\t%s", st.getName(), c.getOffset(), n, c.getDataType().getName()));
            }
        }
    }
}
