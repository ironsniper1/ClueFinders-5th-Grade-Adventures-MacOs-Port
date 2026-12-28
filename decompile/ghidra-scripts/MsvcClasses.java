// Finds C++ classes in an MSVC 6 program that has no RTTI (5THAD32.EXE), from code alone:
//  1. vtable stores: "MOV dword ptr [R(+d)], imm32" where imm32 is in a read-only data block and points
//     at a code address. The function doing it is a constructor or destructor of that vtable's class.
//     d = 0 is the primary vtable; d != 0 is a secondary one (multiple inheritance), recorded only.
//  2. vtable extent: consecutive dwords from the start that point at function entries (or thunks), up
//     to the next stored vtable.
//  3. base class: a ctor/dtor of V that calls a ctor/dtor of W on the same object (ECX not reloaded
//     from anything but the register the vtable is stored through) -> W is V's base. A ctor calls its
//     base before storing V, a dtor after; both directions are accepted.
//  4. size: "PUSH n / CALL operator_new" followed (within 48 instructions, tracking the pointer through
//     register moves; other calls clobber only EAX/ECX/EDX) by a call with ECX = the returned pointer;
//     that callee is a constructor and n the object size.
//  5. names: registered script classes from their factory (Class::factory): the constructor it calls
//     after operator_new gives the vtable. Other classes are named Class_<vtable address>.
// args: <outDir> [apply]   writes <outDir>/classes.tsv, vtables.txt. With "apply": the vtable gets
//     the label vtable_<Class>, ctor/dtor functions named "uses_<vtable>"/FUN_ get Class::ctor_or_dtor.
// @category Analysis
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.lang.Register;
import ghidra.program.model.listing.*;
import ghidra.program.model.mem.*;
import ghidra.program.model.scalar.Scalar;
import ghidra.program.model.symbol.*;
import java.io.*;
import java.util.*;

public class MsvcClasses extends GhidraScript {
    static class V {
        long addr; String name; int size; V base; String baseHow = "";
        Set<Function> ctors = new LinkedHashSet<>();     // functions storing this vtable at [R+0]
        Set<Function> sized = new LinkedHashSet<>();     // of those: called right after operator_new
        List<Function> slots = new ArrayList<>();
        Set<String> secondary = new TreeSet<>();          // "+d:vtable" stores at d != 0 in its ctors
        String registered;                               // script class name, if any
    }
    Memory mem; Listing listing; FunctionManager fm;
    Map<Long, V> vt = new TreeMap<>();
    Map<Function, V> ctorOf = new HashMap<>();

    boolean inRo(long a) {
        MemoryBlock b = mem.getBlock(toAddr(a));
        return b != null && b.isInitialized() && !b.isExecute() && !b.isWrite() || (b != null && b.getName().equals(".rdata"));
    }
    Function codeFunc(long a) {
        try {
            Function f = fm.getFunctionAt(toAddr(a));
            return f;
        } catch (Exception e) { return null; }
    }
    long u32(long a) throws Exception { return mem.getInt(toAddr(a)) & 0xffffffffL; }
    Function resolve(Function f) {
        if (f == null) return null;
        Function t = f.isThunk() ? f.getThunkedFunction(true) : f;
        return t == null ? f : t;
    }
    Function callTarget(Instruction in) {
        if (!in.getFlowType().isCall()) return null;
        Address[] fl = in.getFlows();
        if (fl == null || fl.length == 0) return null;
        return resolve(fm.getFunctionAt(fl[0]));
    }
    // last instruction before `call` (same function, linear, up to 12 back) that writes ECX
    Instruction lastEcxWrite(Instruction call) {
        Instruction p = call.getPrevious();
        for (int i = 0; i < 12 && p != null; i++, p = p.getPrevious()) {
            if (p.getFlowType().isCall() || p.getFlowType().isTerminal()) return null;
            for (Object o : p.getResultObjects()) if (o instanceof Register && ((Register) o).getBaseRegister().getName().equals("ECX")) return p;
        }
        return null;
    }
    Register reg(Object o) { return o instanceof Register ? ((Register) o).getBaseRegister() : null; }

    @Override
    protected void run() throws Exception {
        String[] args = getScriptArgs();
        File out = new File(args[0]); out.mkdirs();
        boolean apply = args.length > 1 && args[1].equals("apply");
        mem = currentProgram.getMemory(); listing = currentProgram.getListing(); fm = currentProgram.getFunctionManager();
        SymbolTable symt = currentProgram.getSymbolTable();

        // 1. vtable stores
        Map<Function, List<Object[]>> stores = new HashMap<>();   // f -> {Instruction, vtable, disp, baseReg}
        for (Instruction in : listing.getInstructions(true)) {
            if (!in.getMnemonicString().equals("MOV") || in.getNumOperands() != 2) continue;
            Object[] dst = in.getOpObjects(0), src = in.getOpObjects(1);
            if (src.length != 1 || !(src[0] instanceof Scalar) || in.getOperandRefType(0) == null) continue;
            if ((in.getOperandType(0) & ghidra.program.model.lang.OperandType.DYNAMIC) == 0) continue;
            long imm = ((Scalar) src[0]).getUnsignedValue();
            if (!inRo(imm)) continue;
            long first; try { first = u32(imm); } catch (Exception e) { continue; }
            Function slot0 = codeFunc(first);
            if (slot0 == null) continue;
            Register base = null; long disp = 0;
            for (Object o : dst) { if (o instanceof Register) base = reg(o); else if (o instanceof Scalar) disp = ((Scalar) o).getSignedValue(); }
            if (base == null || base.getName().equals("ESP") || base.getName().equals("EBP")) continue;
            Function f = fm.getFunctionContaining(in.getAddress());
            if (f == null) continue;
            stores.computeIfAbsent(f, k -> new ArrayList<>()).add(new Object[] { in, imm, disp, base });
        }
        for (Map.Entry<Function, List<Object[]>> e : stores.entrySet()) {
            for (Object[] s : e.getValue()) {
                long d = (Long) s[2];
                if (d != 0) continue;
                long a = (Long) s[1];
                V v = vt.computeIfAbsent(a, k -> { V n = new V(); n.addr = k; return n; });
                v.ctors.add(e.getKey());
            }
        }
        // 2. vtable extent (needed below to order inlined base/derived pairs)
        for (V v : vt.values()) {
            for (int i = 0; i < 512; i++) {
                long p = v.addr + 4L * i;
                if (i > 0 && vt.containsKey(p)) break;
                long t; try { t = u32(p); } catch (Exception e) { break; }
                Function f = codeFunc(t);
                if (f == null) break;
                v.slots.add(f);
            }
        }
        // which class does a vtable-storing function belong to? One distinct primary vtable: that one.
        // Several (a base ctor/dtor inlined): a constructor stores the base first and its own last, a
        // destructor its own first and the base last. Only functions called right after operator_new are
        // known to be constructors (step 4); the others are ordered by their vtables: the derived one is
        // at least as long and repeats the base's entries.
        Map<Function, List<V>> prims = new HashMap<>();
        for (Map.Entry<Function, List<Object[]>> e : stores.entrySet()) {
            List<V> l = new ArrayList<>();
            for (Object[] s : e.getValue()) if ((Long) s[2] == 0) { V v = vt.get((Long) s[1]); if (!l.contains(v)) l.add(v); }
            if (l.isEmpty()) continue;
            prims.put(e.getKey(), l);
            if (l.size() == 1) ctorOf.put(e.getKey(), l.get(0));
        }
        // 4. sizes from operator_new sites (done before the base search: it tells constructors apart)
        Function opNew = null;
        for (Function f : fm.getFunctions(true)) if (f.getName().equals("operator_new")) { opNew = f; break; }
        int newSites = 0, sizedSites = 0;
        Map<Function, Integer> sizeOfCtor = new HashMap<>();
        Map<Function, Function> factoryCtor = new HashMap<>();
        if (opNew != null) {
            for (Reference r : getReferencesTo(opNew.getEntryPoint())) {
                if (!r.getReferenceType().isCall()) continue;
                Instruction call = getInstructionAt(r.getFromAddress());
                if (call == null) continue;
                newSites++;
                Instruction p = call.getPrevious();
                Long n = null;
                for (int i = 0; i < 4 && p != null; i++, p = p.getPrevious()) {
                    if (p.getMnemonicString().equals("PUSH") && p.getOpObjects(0).length == 1 && p.getOpObjects(0)[0] instanceof Scalar) { n = ((Scalar) p.getOpObjects(0)[0]).getUnsignedValue(); break; }
                }
                if (n == null || n <= 0 || n > 0x100000) continue;
                // follow: registers holding the new pointer, starting with EAX
                Set<String> holds = new HashSet<>(Collections.singleton("EAX"));
                Instruction q = call.getNext();
                for (int i = 0; i < 48 && q != null && !holds.isEmpty(); i++, q = q.getNext()) {
                    String m = q.getMnemonicString();
                    if (m.equals("MOV") && q.getNumOperands() == 2) {
                        Register d = reg(q.getOpObjects(0).length == 1 ? q.getOpObjects(0)[0] : null);
                        Register s = reg(q.getOpObjects(1).length == 1 ? q.getOpObjects(1)[0] : null);
                        if (d != null && s != null && holds.contains(s.getName())) holds.add(d.getName());
                        else if (d != null) holds.remove(d.getName());
                    }
                    Function g = callTarget(q);
                    if (g != null) {
                        if (holds.contains("ECX") && prims.containsKey(g)) {
                            sizeOfCtor.merge(g, n.intValue(), Math::max); sizedSites++;
                            Function caller = fm.getFunctionContaining(call.getAddress());
                            if (caller != null && caller.getName().equals("factory")) factoryCtor.put(caller, g);
                            break;
                        }
                        // some other call (an argument being computed): it clobbers EAX/ECX/EDX only
                        holds.remove("EAX"); holds.remove("ECX"); holds.remove("EDX");
                        continue;
                    }
                    if (q.getFlowType().isTerminal()) break;
                }
            }
        }
        // several primary vtables in one function
        int inlinedCtor = 0, inlinedBySlots = 0, inlinedUnknown = 0;
        for (Map.Entry<Function, List<V>> e : prims.entrySet()) {
            List<V> l = e.getValue();
            if (l.size() < 2) continue;
            if (sizeOfCtor.containsKey(e.getKey())) {
                // a constructor: base(s) first, own class last
                V own = l.get(l.size() - 1);
                ctorOf.put(e.getKey(), own);
                if (own.base == null) { own.base = l.get(l.size() - 2); own.baseHow = "inlined base constructor in " + e.getKey().getName(); }
                inlinedCtor++;
                continue;
            }
            // not known to be a constructor: order the pair by the vtables, else treat it as a destructor
            V a = l.get(0), b = l.get(1);
            V base = null, der = null; String why = null;
            if (a.slots.size() < b.slots.size() && isPrefix(a, b)) { base = a; der = b; why = "shorter vtable that the other repeats"; }
            else if (b.slots.size() < a.slots.size() && isPrefix(b, a)) { base = b; der = a; why = "shorter vtable that the other repeats"; }
            else if (pureSlots(a) > 0 && pureSlots(b) < pureSlots(a)) { base = a; der = b; why = "pure virtual slots the other fills in"; }
            else if (pureSlots(b) > 0 && pureSlots(a) < pureSlots(b)) { base = b; der = a; why = "pure virtual slots the other fills in"; }
            else if (b.slots.size() <= a.slots.size()) { der = a; base = b; why = "destructor: own vtable stored first, base last"; }
            if (base == null) { inlinedUnknown++; continue; }
            if (!ctorOf.containsKey(e.getKey())) ctorOf.put(e.getKey(), der);
            if (der.base == null) { der.base = base; der.baseHow = "inlined base vtable store in " + e.getKey().getName() + " (" + why + ")"; }
            inlinedBySlots++;
        }
        for (Map.Entry<Function, Integer> e : sizeOfCtor.entrySet()) {
            V v = ctorOf.get(e.getKey());
            if (v == null) continue;
            v.sized.add(e.getKey());
            v.size = Math.max(v.size, e.getValue());
        }
        for (Map.Entry<Function, List<Object[]>> e : stores.entrySet()) {
            V own = ctorOf.get(e.getKey());
            if (own == null) continue;
            for (Object[] s : e.getValue()) if ((Long) s[2] != 0) own.secondary.add(String.format("+0x%x:%08x", (Long) s[2], (Long) s[1]));
        }
        // 3. base class through calls
        for (Map.Entry<Function, V> e : ctorOf.entrySet()) {
            V v = e.getValue();
            if (v.base != null) continue;
            Register thisReg = null;
            for (Object[] s : stores.get(e.getKey())) if ((Long) s[2] == 0) thisReg = (Register) s[3];
            for (Instruction in : listing.getInstructions(e.getKey().getBody(), true)) {
                Function g = callTarget(in);
                if (g == null || g == e.getKey()) continue;
                V w = ctorOf.get(g);
                if (w == null || w == v) continue;
                Instruction ew = lastEcxWrite(in);
                boolean same = ew == null;            // ECX still holds the incoming this
                if (ew != null && ew.getMnemonicString().equals("MOV")) {
                    Register r = reg(ew.getOpObjects(1).length == 1 ? ew.getOpObjects(1)[0] : null);
                    same = r != null && thisReg != null && r.equals(thisReg);
                }
                if (!same) continue;
                // the base's vtable is never longer than the derived one
                if (w.slots.size() > v.slots.size()) continue;
                v.base = w; v.baseHow = "calls " + g.getName() + " on the same object";
                break;
            }
        }
        // no cycles: drop the weakest link (anything but a constructor-based one) on any loop
        int cyclesBroken = 0;
        for (V v : vt.values()) {
            Set<V> seen = new HashSet<>();
            V x = v;
            while (x != null && seen.add(x)) x = x.base;
            if (x == null) continue;
            V cut = x, y = x;
            do { if (!y.baseHow.startsWith("inlined base constructor")) cut = y; y = y.base; } while (y != x);
            printf("MSVCCLASSES cycle at %08x: dropped base of %08x (%s)%n", x.addr, cut.addr, cut.baseHow);
            cut.base = null; cut.baseHow = ""; cyclesBroken++;
        }
        printf("MSVCCLASSES inlinedCtor=%d inlinedBySlots=%d inlinedUnordered=%d cyclesBroken=%d%n", inlinedCtor, inlinedBySlots, inlinedUnknown, cyclesBroken);
        // 5. names
        int registered = 0;
        for (Map.Entry<Function, Function> e : factoryCtor.entrySet()) {
            Namespace ns = e.getKey().getParentNamespace();
            V v = ctorOf.get(e.getValue());
            if (v == null || ns == null || ns.isGlobal()) continue;
            if (v.registered != null && !v.registered.equals(ns.getName())) { printf("MSVCCLASSES conflict %08x %s/%s%n", v.addr, v.registered, ns.getName()); continue; }
            v.registered = ns.getName(); registered++;
        }
        for (V v : vt.values()) v.name = v.registered != null ? v.registered : String.format("Class_%08x", v.addr);
        // a base is never bigger than its derived class: when both sizes are measured and disagree, the
        // link is wrong (reported and dropped)
        for (V v : vt.values()) if (v.base != null && v.size > 0 && v.base.size > v.size) {
            printf("MSVCCLASSES base %s (0x%x) bigger than %s (0x%x): link dropped (%s)%n", String.format("%08x", v.base.addr), v.base.size, String.format("%08x", v.addr), v.size, v.baseHow);
            v.base = null; v.baseHow = "";
        }

        // report
        PrintWriter tsv = new PrintWriter(new FileWriter(new File(out, "classes.tsv")));
        tsv.println("vtable\tname\tsize\tsizeFrom\tbase\tslots\tctors\tsecondary\tbaseEvidence");
        PrintWriter txt = new PrintWriter(new FileWriter(new File(out, "vtables.txt")));
        int withBase = 0, withSize = 0;
        for (V v : vt.values()) {
            if (v.base != null) withBase++;
            if (v.size > 0) withSize++;
            StringBuilder cs = new StringBuilder();
            for (Function f : v.ctors) cs.append(cs.length() > 0 ? "," : "").append(f.getEntryPoint());
            tsv.printf("%08x\t%s\t%d\t%s\t%s\t%d\t%s\t%s\t%s%n", v.addr, v.name, v.size, v.sized.isEmpty() ? (v.size > 0 ? "derived" : "") : "operator_new",
                v.base == null ? "" : v.base.name, v.slots.size(), cs, String.join(",", v.secondary), v.baseHow);
            txt.printf("%s vtable=%08x size=0x%x base=%s%n", v.name, v.addr, v.size, v.base == null ? "-" : v.base.name);
            for (int i = 0; i < v.slots.size(); i++) {
                Function f = v.slots.get(i);
                boolean inherited = v.base != null && i < v.base.slots.size() && v.base.slots.get(i) == f;
                txt.printf("  [%2d] %s%s @ %s%n", i, f.getName(true), inherited ? "  (inherited)" : "", f.getEntryPoint());
            }
        }
        tsv.close(); txt.close();
        printf("MSVCCLASSES vtables=%d withBase=%d withSize=%d registered=%d newSites=%d sizedSites=%d ctorFunctions=%d%n",
            vt.size(), withBase, withSize, registered, newSites, sizedSites, ctorOf.size());

        if (!apply) return;
        int labels = 0, renamed = 0;
        for (V v : vt.values()) {
            Address a = toAddr(v.addr);
            if (symt.getPrimarySymbol(a) == null || !symt.getPrimarySymbol(a).getName().equals("vtable_" + v.name)) {
                symt.createLabel(a, "vtable_" + v.name, SourceType.ANALYSIS).setPrimary(); labels++;
            }
        }
        // names, only for functions that still carry an automatic name (FUN_, or NameAuto's "Auto name")
        Map<Function, Set<V>> ctorClasses = new HashMap<>();
        for (V v : vt.values()) for (Function f : v.ctors) ctorClasses.computeIfAbsent(f, k -> new HashSet<>()).add(v);
        // a virtual function belongs to the class whose vtable first has it in that slot (not inherited)
        Map<Function, Set<String>> slotOwners = new HashMap<>();
        for (V v : vt.values()) {
            for (int i = 0; i < v.slots.size(); i++) {
                Function f = v.slots.get(i);
                boolean inherited = v.base != null && i < v.base.slots.size() && v.base.slots.get(i) == f;
                if (!inherited) slotOwners.computeIfAbsent(f, k -> new TreeSet<>()).add(v.name + "\t" + i);
            }
        }
        int ctorNamed = 0, vfNamed = 0, shared = 0;
        for (Map.Entry<Function, Set<V>> e : ctorClasses.entrySet()) {
            Function f = e.getKey();
            V own = ctorOf.get(f);
            if (!autoNamed(f) || own == null) continue;
            rename(f, own.name, "ctor_or_dtor", "stores vtable_" + own.name + " at offset 0 (constructor or destructor)");
            ctorNamed++;
        }
        for (Map.Entry<Function, Set<String>> e : slotOwners.entrySet()) {
            Function f = e.getKey();
            if (!autoNamed(f) || ctorClasses.containsKey(f)) continue;
            if (e.getValue().size() != 1) { shared++; continue; }        // the same body in unrelated vtables
            String[] p = e.getValue().iterator().next().split("\t");
            rename(f, p[0], "vf" + p[1], "slot " + p[1] + " of vtable_" + p[0] + " (first class to have it there)");
            vfNamed++;
        }
        printf("MSVCCLASSES labels=%d ctorOrDtor=%d virtuals=%d sharedSlotBodiesKept=%d%n", labels, ctorNamed, vfNamed, shared);
    }

    // _purecall: the function that fills two or more slots of one vtable in at least three vtables
    Function pure; boolean pureDone;
    int pureSlots(V v) {
        if (!pureDone) {
            pureDone = true;
            Map<Function, Integer> rep = new HashMap<>();
            for (V x : vt.values()) {
                Map<Function, Integer> n = new HashMap<>();
                for (Function f : x.slots) n.merge(f, 1, Integer::sum);
                for (Map.Entry<Function, Integer> e : n.entrySet()) if (e.getValue() >= 2) rep.merge(e.getKey(), 1, Integer::sum);
            }
            int best = 2;
            for (Map.Entry<Function, Integer> e : rep.entrySet()) if (e.getValue() > best) { best = e.getValue(); pure = e.getKey(); }
            if (pure != null) printf("MSVCCLASSES purecall=%s @ %s (repeated in %d vtables)%n", pure.getName(), pure.getEntryPoint(), best);
        }
        int k = 0;
        for (Function f : v.slots) if (f == pure) k++;
        return k;
    }

    // every non-empty slot of the shorter vtable holds the same function in the longer one,
    // except slots the derived class overrides; require at least half to be shared
    boolean isPrefix(V base, V der) {
        int same = 0;
        for (int i = 0; i < base.slots.size(); i++) if (der.slots.get(i) == base.slots.get(i)) same++;
        return base.slots.size() > 0 && same * 2 >= base.slots.size();
    }

    boolean autoNamed(Function f) {
        if (f.isThunk()) return false;
        String n = f.getName();
        if (n.startsWith("FUN_")) return true;
        String c = f.getComment();
        return c != null && c.contains("Auto name (") && f.getParentNamespace().isGlobal();
    }
    void rename(Function f, String cls, String base, String why) throws Exception {
        SymbolTable st = currentProgram.getSymbolTable();
        Namespace ns = st.getNamespace(cls, currentProgram.getGlobalNamespace());
        if (ns == null) ns = st.createNameSpace(currentProgram.getGlobalNamespace(), cls, SourceType.ANALYSIS);
        String old = f.getName(true);
        try { f.getSymbol().setNameAndNamespace(base, ns, SourceType.ANALYSIS); }
        catch (ghidra.util.exception.DuplicateNameException e) { f.getSymbol().setNameAndNamespace(base + "_" + f.getEntryPoint(), ns, SourceType.ANALYSIS); }
        String line = "Class name: " + cls + "::" + base + " (" + why + "); was " + old;
        String c = f.getComment();
        f.setComment(c == null || c.isEmpty() ? line : c + "\n" + line);
    }
}
