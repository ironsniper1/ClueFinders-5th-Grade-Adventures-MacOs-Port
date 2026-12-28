// Names functions as class methods from a plan TSV: address, class, name, evidence (header line first).
// A function is renamed only while its name is still automatic (FUN_..., a plate that starts with
// "Auto name (", or Class::vf<slot>); it is moved into the class namespace (made a GhidraClass, so the
// decompiler types `this`), a one-parameter __fastcall becomes __thiscall, and the evidence is added
// to the plate comment as "Method name: ...; was ...".
// args: <plan.tsv> [dry]
import ghidra.app.script.GhidraScript;
import ghidra.app.util.NamespaceUtils;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import java.nio.file.*;
import java.util.*;

public class ApplyMethodNames extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] args = getScriptArgs();
        boolean dry = args.length > 1 && args[1].equals("dry");
        List<String> lines = Files.readAllLines(Paths.get(args[0]));
        SymbolTable st = currentProgram.getSymbolTable();
        int renamed = 0, kept = 0, missing = 0, conv = 0, same = 0;
        for (String line : lines.subList(1, lines.size())) {
            String[] p = line.replace("\uFEFF", "").split("\t", -1);
            if (p.length < 4) continue;
            Address a = toAddr(p[0]);
            Function f = getFunctionAt(a);
            if (f == null) { missing++; printf("METHODS no function at %s%n", p[0]); continue; }
            String old = f.getName(true);
            String plate = f.getComment() == null ? "" : f.getComment();
            boolean auto = f.getName().startsWith("FUN_") || f.getName().matches("vf\\d+")
                || (plate.startsWith("Auto name (") && f.getParentNamespace().isGlobal())
                || plate.contains("Method name: ");   // a name this script gave earlier may be revised
            if (old.equals(p[1] + "::" + p[2]) || (p[1].equals("-") && old.equals(p[2]))) { same++; continue; }
            if (!auto) { kept++; printf("METHODS kept %s @ %s (wanted %s::%s)%n", old, p[0], p[1], p[2]); continue; }
            printf("METHODS %s -> %s::%s%n", old, p[1], p[2]);
            if (dry) { renamed++; continue; }
            if (p[1].equals("-")) {   // class "-": a plain function in the global namespace
                f.setParentNamespace(currentProgram.getGlobalNamespace());
                f.setName(p[2], SourceType.ANALYSIS);
                String note = "Function name: " + p[2] + " (" + p[3] + "); was " + old;
                f.setComment(plate.isEmpty() ? note : plate + "\n" + note);
                renamed++;
                continue;
            }
            Namespace ns = st.getNamespace(p[1], currentProgram.getGlobalNamespace());
            if (ns == null) ns = st.createClass(currentProgram.getGlobalNamespace(), p[1], SourceType.ANALYSIS);
            else if (!(ns instanceof GhidraClass)) ns = NamespaceUtils.convertNamespaceToClass(ns);
            f.setParentNamespace(ns);
            f.setName(p[2], SourceType.ANALYSIS);
            if ("__fastcall".equals(f.getCallingConventionName()) && f.getParameterCount() <= 1) {
                // the one ECX parameter becomes the auto `this`: drop it, or it turns into a stack argument
                f.updateFunction("__thiscall", f.getReturn(), new ArrayList<Variable>(),
                    Function.FunctionUpdateType.DYNAMIC_STORAGE_ALL_PARAMS, true, SourceType.ANALYSIS);
                conv++;
            }
            String note = "Method name: " + p[1] + "::" + p[2] + " (" + p[3] + "); was " + old;
            f.setComment(plate.isEmpty() ? note : plate + "\n" + note);
            renamed++;
        }
        printf("METHODS renamed=%d keptOtherName=%d noFunction=%d fastcallToThiscall=%d%s%n",
            renamed, kept, missing, conv, dry ? " (dry)" : "");
    }
}
