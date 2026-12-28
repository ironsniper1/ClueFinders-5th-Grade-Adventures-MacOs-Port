// Names fields of the recovered class structures (category /classes) from a plan TSV:
// struct, offset (0x..), name, evidence (header line first). A field is renamed only while it still has
// its recovered name field_0x<offset>; the evidence becomes the field comment.
// args: <field_names.plan.tsv>
import ghidra.app.script.GhidraScript;
import ghidra.program.model.data.*;
import java.nio.file.*;
import java.util.*;

public class ApplyFieldNames extends GhidraScript {
    @Override
    protected void run() throws Exception {
        List<String> lines = Files.readAllLines(Paths.get(getScriptArgs()[0]));
        DataTypeManager dtm = currentProgram.getDataTypeManager();
        CategoryPath cat = new CategoryPath("/classes");
        int renamed = 0, noStruct = 0, noField = 0, kept = 0;
        for (String line : lines.subList(1, lines.size())) {
            String[] p = line.replace("\uFEFF", "").split("\t", -1);
            if (p.length < 4) continue;
            DataType dt = dtm.getDataType(cat, p[0]);
            if (!(dt instanceof Structure)) { noStruct++; printf("FIELDS no structure %s%n", p[0]); continue; }
            Structure st = (Structure) dt;
            int off = Integer.decode(p[1]);
            DataTypeComponent dc = null;
            for (DataTypeComponent x : st.getDefinedComponents()) if (x.getOffset() == off) dc = x;
            if (dc == null) { noField++; printf("FIELDS no field %s+0x%x for %s%n", p[0], off, p[2]); continue; }
            if (!dc.getFieldName().equals(String.format("field_0x%x", off))) { kept++; continue; }
            dc.setFieldName(p[2]);
            dc.setComment(p[3]);
            renamed++;
        }
        // FlattenClassStructs.java copied each base's fields into its derived classes, so a field named in a
        // base is also named in every class whose description lists that base ("Flattened: fields of A : B"),
        // while the copy still has its recovered name.
        int inherited = 0;
        List<Structure> flat = new ArrayList<>();
        for (DataType dt : dtm.getCategory(cat).getDataTypes())
            if (dt instanceof Structure && dt.getDescription() != null && dt.getDescription().contains("Flattened: fields of ")) flat.add((Structure) dt);
        for (String line : lines.subList(1, lines.size())) {
            String[] p = line.replace("\uFEFF", "").split("\t", -1);
            if (p.length < 4) continue;
            DataType base = dtm.getDataType(cat, p[0]);
            if (!(base instanceof Structure)) continue;
            int off = Integer.decode(p[1]);
            if (off >= base.getLength()) continue;
            for (Structure d : flat) {
                String desc = d.getDescription();
                String ch = desc.substring(desc.indexOf("Flattened: fields of ") + 21).split(" inlined")[0];
                if (!Arrays.asList(ch.split(" : ")).contains(p[0])) continue;
                for (DataTypeComponent x : d.getDefinedComponents())
                    if (x.getOffset() == off && String.format("field_0x%x", off).equals(x.getFieldName())) {
                        x.setFieldName(p[2]); x.setComment(p[3] + " (inherited from " + p[0] + ")"); inherited++;
                    }
            }
        }
        printf("FIELDS renamed=%d keptOtherName=%d noStructure=%d noField=%d inheritedCopies=%d%n", renamed, kept, noStruct, noField, inherited);
    }
}
