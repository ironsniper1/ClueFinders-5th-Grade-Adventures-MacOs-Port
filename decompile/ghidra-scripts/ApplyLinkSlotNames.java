// Names the five vtable slots of every OMLinkToObj<T> class by what their instructions do. The engine DLLs
// export no OMLink method names, so these are role names (4th Grade's notes use the same roles):
//   slot 0 invokeWithArg  RET 0x4; calls fn (+0xc) on the object (+0x8), else fn2 (+0x10) with the caller's argument
//   slot 1 invoke         RET;     calls fn on the object, else fn2 with the stored argument (+0x4)
//   slot 2 clone          calls operator_new and returns the copy
//   slot 3 setTarget      stores its argument at +0x8
//   slot 4 getTarget      returns +0x8
// A slot is renamed only while its name is still an automatic one and its instructions have that shape.
// args: [dry]
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import java.util.*;
import java.util.regex.Pattern;

public class ApplyLinkSlotNames extends GhidraScript {
    static final String[] NAMES = {"invokeWithArg", "invoke", "clone", "setTarget", "getTarget"};
    static final Pattern AUTO = Pattern.compile("^(vf\\d+|ctor_or_dtor|get_field_|set_field_|calls_|call_|uses_|leaf_|part_of_|helper_|return_|do_nothing|callback_of_|FUN_).*");

    List<String> instrs(Function f) {
        List<String> l = new ArrayList<>();
        for (Instruction in : currentProgram.getListing().getInstructions(f.getBody(), true)) l.add(in.toString());
        return l;
    }

    boolean callsName(Function f, String name) {
        for (Function g : f.getCalledFunctions(monitor)) {
            while (g.isThunk()) g = g.getThunkedFunction(false);
            if (g.getName().equals(name)) return true;
        }
        return false;
    }

    boolean shape(int slot, Function f) {
        List<String> in = instrs(f);
        String all = String.join("\n", in);
        switch (slot) {
            case 0: return all.contains("+ 0xc]") && all.contains("+ 0x10]") && all.contains("RET 0x4") && !all.matches("(?s).*\\nRET\\s*(\\n.*)?$") && all.contains("[ESP + 0x4]");
            case 1: return all.contains("+ 0xc]") && all.contains("+ 0x10]") && all.contains("+ 0x4]") && !all.contains("RET 0x4");
            case 2: return callsName(f, "operator_new");
            case 3: return in.size() <= 3 && all.contains("MOV dword ptr [ECX + 0x8],");
            case 4: return in.size() <= 2 && all.contains("MOV EAX,dword ptr [ECX + 0x8]");
        }
        return false;
    }

    @Override
    protected void run() throws Exception {
        boolean dry = getScriptArgs().length > 0 && getScriptArgs()[0].equals("dry");
        SymbolTable st = currentProgram.getSymbolTable();
        int tables = 0, renamed = 0, wrongShape = 0, notAuto = 0;
        Set<Function> done = new HashSet<>();
        for (Symbol s : st.getAllSymbols(false)) {
            if (!s.getName().startsWith("vtable_OMLinkToObj<")) continue;
            tables++;
            Address a = s.getAddress();
            for (int k = 0; k < 5; k++) {
                Address p = toAddr(getInt(a.add(4L * k)) & 0xffffffffL);
                Function f = getFunctionAt(p);
                while (f != null && f.isThunk()) f = f.getThunkedFunction(false);
                if (f == null || done.contains(f)) continue;
                if (!AUTO.matcher(f.getName()).matches()) { notAuto++; continue; }
                if (!shape(k, f)) { wrongShape++; printf("LINKSLOT shape? %s slot %d %s @ %s%n", s.getName(), k, f.getName(), f.getEntryPoint()); continue; }
                done.add(f);
                renamed++;
                if (dry) continue;
                String old = f.getName();
                String name = NAMES[k];
                Namespace ns = f.getParentNamespace();
                int n = 1;
                while (!getSymbols(n == 1 ? name : name + "_" + n, ns).isEmpty()) n++;
                f.setName(n == 1 ? name : name + "_" + n, SourceType.USER_DEFINED);
                String c = f.getComment();
                f.setComment((c == null ? "" : c + "\n") + "Link slot " + k + " of " + s.getName().substring(7) + ": " + NAMES[k] + " (role name from its instructions; the DLLs export no OMLink method names); was " + old);
            }
        }
        printf("LINKSLOT tables=%d renamed=%d wrongShape=%d alreadyNamed=%d%s%n", tables, renamed, wrongShape, notAuto, dry ? " (dry)" : "");
    }
}
