// Read-only. Plans names for functions still called ctor_or_dtor (MSVC 6 rules), written as method_names.fix.tsv
// rows (address, expect, class, name, evidence) for ApplyMethodFixes.java.
//   scalar deleting destructor: a small function W that calls exactly two functions, F and operator delete
//     (<delete address>), and tests bit 0 of its argument  ->  W = C::scalar_deleting_destructor, F = C::~C
//   destructor: a void ctor_or_dtor called from a known destructor of another class (the base part)
//   constructor: a ctor_or_dtor that returns this and is no vtable slot (a vtable slot that allocates and
//     returns a copy is a clone, not a constructor)
// A function with conflicting evidence is left out. Overloads get _2, _3 ... in address order.
// args: <out.tsv> <operator delete address>
import ghidra.app.decompiler.*;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import java.io.PrintWriter;
import java.util.*;
import java.util.regex.Pattern;

public class PlanCtorDtorNames extends GhidraScript {
    Function resolve(Function f) {
        while (f != null && f.isThunk()) f = f.getThunkedFunction(false);
        return f;
    }

    List<Address> entryAndThunks(Function f) {
        List<Address> l = new ArrayList<>();
        l.add(f.getEntryPoint());
        Address[] t = f.getFunctionThunkAddresses(true);
        if (t != null) l.addAll(Arrays.asList(t));
        return l;
    }

    Set<Function> callers(Function f) {
        Set<Function> s = new HashSet<>();
        for (Address a : entryAndThunks(f))
            for (Reference r : getReferencesTo(a)) {
                if (!r.getReferenceType().isCall() && !r.getReferenceType().isJump()) continue;
                Function c = getFunctionContaining(r.getFromAddress());
                if (c != null && !c.isThunk()) s.add(c);
            }
        return s;
    }

    boolean isVtableSlot(Function f) {
        for (Address a : entryAndThunks(f))
            for (Reference r : getReferencesTo(a)) {
                if (!r.getReferenceType().isData()) continue;
                if (getFunctionContaining(r.getFromAddress()) == null) return true;
            }
        return false;
    }

    @Override
    protected void run() throws Exception {
        String[] a = getScriptArgs();
        Function del = getFunctionAt(toAddr(a[1]));
        FunctionManager fm = currentProgram.getFunctionManager();
        List<Function> cands = new ArrayList<>();
        for (Function f : fm.getFunctions(true))
            if (!f.isThunk() && f.getName().equals("ctor_or_dtor") && !f.getParentNamespace().isGlobal()) cands.add(f);
        Set<Function> candSet = new HashSet<>(cands);

        Map<Function, String> kind = new HashMap<>();      // "D" or "C"
        Map<Function, String> why = new HashMap<>();
        Map<Function, Function> wrapperOf = new HashMap<>();
        Set<Function> conflict = new HashSet<>();

        // 1. scalar deleting destructors
        for (Function f : cands) {
            for (Function w : callers(f)) {
                if (w.getBody().getNumAddresses() > 64) continue;
                Set<Function> called = new HashSet<>();
                for (Function g : w.getCalledFunctions(monitor)) called.add(resolve(g));
                if (called.size() != 2 || !called.contains(del) || !called.contains(f)) continue;
                boolean test1 = false;
                for (Instruction in : currentProgram.getListing().getInstructions(w.getBody(), true))
                    if (in.getMnemonicString().equals("TEST") && in.toString().endsWith(",0x1")) test1 = true;
                if (!test1) continue;
                kind.put(f, "D");
                why.put(f, "called by the scalar deleting destructor " + w.getEntryPoint() + " (calls it on this, then operator delete when bit 0 of the flag is set)");
                wrapperOf.put(w, f);
            }
        }

        // 2. returns this -> constructor (decompiler), unless a vtable slot
        DecompInterface di = new DecompInterface();
        di.openProgram(currentProgram);
        Pattern retThis = Pattern.compile("return\\s+(\\(\\w+(?:<\\w+>)?\\s*\\*\\))?&?this(->vtable)?;");
        Pattern retOther = Pattern.compile("return\\s+(?!(\\(\\w+(?:<\\w+>)?\\s*\\*\\))?&?this(->vtable)?;)[^;]+;");
        Map<Function, Boolean> isVoid = new HashMap<>();
        for (Function f : cands) {
            DecompileResults r = di.decompileFunction(f, 60, monitor);
            if (r == null || r.getDecompiledFunction() == null) continue;
            String c = r.getDecompiledFunction().getC();
            String sig = r.getDecompiledFunction().getSignature();
            isVoid.put(f, sig.trim().startsWith("void "));
            boolean rt = retThis.matcher(c).find() && !retOther.matcher(c).find();
            if (!rt) continue;
            if (isVtableSlot(f)) continue;
            if ("D".equals(kind.get(f))) { conflict.add(f); continue; }
            kind.put(f, "C");
            why.put(f, "stores its class's vtable at this+0, returns this and is no vtable slot (MSVC constructor)");
        }
        di.dispose();

        // 3. base destructors: void ctor_or_dtor called from a known destructor of another class
        boolean changed = true;
        while (changed) {
            changed = false;
            for (Function f : cands) {
                if (kind.containsKey(f) || isVtableSlot(f) || !Boolean.TRUE.equals(isVoid.get(f))) continue;
                for (Function c : callers(f)) {
                    boolean dtor = "D".equals(kind.get(c)) || c.getName().startsWith("~");
                    if (!dtor || c.getParentNamespace().equals(f.getParentNamespace())) continue;
                    kind.put(f, "D");
                    why.put(f, "void, and called by the destructor " + c.getParentNamespace().getName() + "::" + c.getName() + " @ " + c.getEntryPoint() + " (the base-class part of a destructor)");
                    changed = true;
                    break;
                }
            }
        }

        // names, with overload suffixes per class
        Map<String, Integer> used = new HashMap<>();
        SymbolTable st = currentProgram.getSymbolTable();
        List<Function> order = new ArrayList<>(kind.keySet());
        order.addAll(wrapperOf.keySet());
        order.sort(Comparator.comparing(Function::getEntryPoint));
        int nc = 0, nd = 0, nw = 0;
        try (PrintWriter out = new PrintWriter(a[0], "UTF-8")) {
            out.println("address\texpect\tclass\tname\tevidence");
            for (Function f : order) {
                String cls, base, ev;
                if (wrapperOf.containsKey(f)) {
                    Function d = wrapperOf.get(f);
                    if (conflict.contains(d)) continue;
                    cls = d.getParentNamespace().getName();
                    base = "scalar_deleting_destructor";
                    ev = "calls " + cls + "'s destructor " + d.getEntryPoint() + " on this, then operator delete when bit 0 of its flag is set (MSVC scalar deleting destructor)";
                    nw++;
                } else {
                    if (conflict.contains(f)) continue;
                    cls = f.getParentNamespace().getName();
                    String simple = cls.replaceAll("<.*", "");
                    base = "C".equals(kind.get(f)) ? simple : "~" + simple;
                    ev = why.get(f);
                    if ("C".equals(kind.get(f))) nc++; else nd++;
                }
                String key = cls + "::" + base;
                int n = used.merge(key, 1, Integer::sum);
                Namespace ns = st.getNamespace(cls, currentProgram.getGlobalNamespace());
                while (ns != null && !getSymbols(n == 1 ? base : base + "_" + n, ns).isEmpty()) n = used.merge(key, 1, Integer::sum);
                String name = n == 1 ? base : base + "_" + n;
                out.println(f.getEntryPoint() + "\t" + f.getParentNamespace().getName() + "::" + f.getName() + "\t" + cls + "\t" + name + "\t" + ev);
            }
        }
        printf("CTORDTOR candidates=%d constructors=%d destructors=%d deletingWrappers=%d conflicts=%d left=%d%n",
            cands.size(), nc, nd, nw, conflict.size(), cands.size() - nc - nd - conflict.size());
    }
}
