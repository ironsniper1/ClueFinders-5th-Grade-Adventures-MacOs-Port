// Read-only. Finds MSVC scalar deleting destructors around destructors that already have a name (~X): a small
// function with an automatic name that calls exactly two functions, ~X and operator delete, and tests bit 0 of
// its flag. Writes method_names.fix.tsv rows naming it X::scalar_deleting_destructor (for ApplyMethodFixes.java).
// args: <out.tsv> <operator delete address>
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import java.io.PrintWriter;
import java.util.*;
import java.util.regex.Pattern;

public class PlanDeletingDtors extends GhidraScript {
    static final Pattern AUTO = Pattern.compile("^(uses_|call_|calls_|helper_|leaf_|part_of_|callback_of_|get_field_|set_field_|return_|do_nothing|vf\\d|ctor_or_dtor|FUN_|wrap_).*");

    Function resolve(Function f) { while (f != null && f.isThunk()) f = f.getThunkedFunction(false); return f; }

    @Override
    protected void run() throws Exception {
        String[] a = getScriptArgs();
        Function del = getFunctionAt(toAddr(a[1]));
        SymbolTable st = currentProgram.getSymbolTable();
        int n = 0;
        try (PrintWriter out = new PrintWriter(a[0], "UTF-8")) {
            out.println("address\texpect\tclass\tname\tevidence");
            for (Function w : currentProgram.getFunctionManager().getFunctions(true)) {
                if (w.isThunk() || !AUTO.matcher(w.getName()).matches() || w.getBody().getNumAddresses() > 64) continue;
                Set<Function> called = new HashSet<>();
                for (Function g : w.getCalledFunctions(monitor)) called.add(resolve(g));
                if (called.size() != 2 || !called.contains(del)) continue;
                Function d = null;
                for (Function g : called) if (g != del) d = g;
                if (d == null || !d.getName().startsWith("~") || d.getParentNamespace().isGlobal()) continue;
                boolean test1 = false;
                for (Instruction in : currentProgram.getListing().getInstructions(w.getBody(), true))
                    if (in.getMnemonicString().equals("TEST") && in.toString().endsWith(",0x1")) test1 = true;
                if (!test1) continue;
                Namespace ns = d.getParentNamespace();
                String name = "scalar_deleting_destructor";
                int k = 1;
                while (!getSymbols(k == 1 ? name : name + "_" + k, ns).isEmpty()) k++;
                out.println(w.getEntryPoint() + "\t" + w.getParentNamespace().getName() + "::" + w.getName() + "\t" + ns.getName() + "\t" + (k == 1 ? name : name + "_" + k)
                    + "\tcalls " + ns.getName() + "::" + d.getName() + " @ " + d.getEntryPoint() + " on this, then operator delete when bit 0 of its flag is set (MSVC scalar deleting destructor)");
                n++;
            }
        }
        printf("DELDTOR planned=%d%n", n);
    }
}
