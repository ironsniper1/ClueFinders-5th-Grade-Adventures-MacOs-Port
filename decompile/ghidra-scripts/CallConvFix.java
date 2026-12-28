// Recomputes calling conventions for MSVC code from two facts:
//   * is ECX (and EDX) live on entry: read on some path from the entry before being written, where a call
//     or tail jump passes it on only if the callee itself takes ECX (iterated to a fixed point);
//   * the RET immediate (bytes the callee pops).
// Rules: ECX live + EDX live -> left alone (CRT register helpers, reported); ECX live -> __thiscall with
// RET n / 4 stack params; ECX not live, RET n > 0 -> __stdcall with n / 4 params; ECX not live, RET 0 ->
// __cdecl keeping Ghidra's stack params. Without a single RET immediate the stack params are kept.
// Existing stack parameters keep their names/types; missing ones are added as undefined4, extra ones dropped.
// Functions whose name starts with '_' (library/CRT) and thunks are skipped.
// args: <out.tsv> [dry]
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.data.*;
import ghidra.program.model.lang.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import java.io.*;
import java.util.*;

public class CallConvFix extends GhidraScript {
    Register ecx, edx;
    Map<Address, Boolean> takesEcx = new HashMap<>();   // current belief, by function entry
    Listing lst;

    boolean sameBase(Object o, Register r) {
        return o instanceof Register && ((Register) o).getBaseRegister().equals(r.getBaseRegister());
    }

    // write-only idioms that formally read the register
    boolean idiomWrite(Instruction ins, Register r) {
        String m = ins.getMnemonicString();
        if (ins.getNumOperands() != 2) return false;
        String a = ins.getDefaultOperandRepresentation(0), b = ins.getDefaultOperandRepresentation(1);
        Object[] o0 = ins.getOpObjects(0);
        if (o0.length != 1 || !sameBase(o0[0], r)) return false;
        if ((m.equals("XOR") || m.equals("SUB") || m.equals("SBB")) && a.equals(b)) return true;
        if (m.equals("OR") && (b.equals("0xffffffff") || b.equals("-0x1"))) return true;
        if (m.equals("AND") && b.equals("0x0")) return true;
        return false;
    }

    // MSVC reserves one local with PUSH ECX as the first instruction, or right after PUSH EBP; MOV EBP,ESP.
    // Anywhere else a PUSH ECX passes the value on.
    boolean isReservation(Function f, Instruction ins) {
        if (!ins.toString().equals("PUSH ECX")) return false;
        Address entry = f.getEntryPoint();
        if (ins.getAddress().equals(entry)) return true;
        Instruction i0 = lst.getInstructionAt(entry);
        Instruction i1 = i0 == null ? null : i0.getNext();
        return i0 != null && i1 != null && i0.toString().equals("PUSH EBP") && i1.toString().equals("MOV EBP,ESP")
            && i1.getNext() != null && i1.getNext().getAddress().equals(ins.getAddress());
    }

    Function target(Address a) {
        Function f = getFunctionAt(a);
        int n = 0;
        while (f != null && f.isThunk() && n++ < 5) f = f.getThunkedFunction(false);
        return f;
    }

    boolean calleeTakes(Function f, Register r) {
        if (f == null || f.isExternal()) return false;
        if (r == ecx) {
            Boolean b = takesEcx.get(f.getEntryPoint());
            if (b != null) return b;
            String c = f.getCallingConventionName();
            return c.equals("__thiscall") || c.equals("__fastcall");
        }
        return f.getCallingConventionName().equals("__fastcall") && f.getParameterCount() >= 2;
    }

    // live-in test for register r
    boolean liveIn(Function f, Register r) {
        AddressSetView body = f.getBody();
        Deque<Address> work = new ArrayDeque<>();
        Set<Address> seen = new HashSet<>();
        work.push(f.getEntryPoint());
        int steps = 0;
        while (!work.isEmpty() && steps++ < 20000) {
            Address a = work.pop();
            if (!seen.add(a)) continue;
            Instruction ins = lst.getInstructionAt(a);
            if (ins == null) continue;
            String m = ins.getMnemonicString();
            FlowType ft = ins.getFlowType();
            boolean read = false, write = false;
            if (!(m.equals("PUSH") && r == ecx && isReservation(f, ins))) {
                for (Object o : ins.getInputObjects()) if (sameBase(o, r)) read = true;
            }
            for (Object o : ins.getResultObjects()) if (sameBase(o, r)) write = true;
            if (idiomWrite(ins, r)) read = false;
            // for calls, register operands are the call target, not a use of the argument register
            if (ft.isCall()) {
                if (ft.isComputed()) {
                    // CALL [ECX+n] reads it; CALL EBX (an import kept in a register) or CALL [EAX+n] does not
                    // pass it on: a virtual call on the incoming object reads ECX first (MOV EAX,[ECX])
                    if (read) return true;
                } else {
                    for (Address t : ins.getFlows()) if (calleeTakes(target(t), r)) return true;
                    if (read) return true;
                }
                if (ins.getFallThrough() != null) {
                    // calls clobber ECX/EDX; later reads are not live-in -> path ends
                }
                continue;
            }
            if (read) return true;
            if (write) continue;
            if (ft.isTerminal() && !ft.isJump()) continue;   // RET
            for (Address t : ins.getFlows()) {
                if (body.contains(t)) work.push(t);
                else if (calleeTakes(target(t), r)) return true;   // tail jump
            }
            if (ft.isJump() && ft.isUnConditional()) continue;
            Address ftA = ins.getFallThrough();
            if (ftA != null && body.contains(ftA)) work.push(ftA);
        }
        return false;
    }

    @Override
    protected void run() throws Exception {
        String[] args = getScriptArgs();
        boolean dry = args.length > 1 && args[1].equals("dry");
        lst = currentProgram.getListing();
        ecx = currentProgram.getRegister("ECX");
        edx = currentProgram.getRegister("EDX");
        List<Function> fns = new ArrayList<>();
        for (Function f : currentProgram.getFunctionManager().getFunctions(true))
            if (!f.isThunk() && !f.isExternal()) fns.add(f);

        for (int round = 1; round <= 8; round++) {
            int changed = 0;
            for (Function f : fns) {
                boolean v = liveIn(f, ecx);
                Boolean old = takesEcx.put(f.getEntryPoint(), v);
                if (old == null || old != v) changed++;
            }
            printf("CCFIX round %d: %d beliefs changed%n", round, changed);
            if (changed == 0) break;
        }

        PrintWriter out = new PrintWriter(new FileWriter(args[0]));
        out.println("address\tname\told\tnew\toldStackBytes\tnewStackBytes\tret\tnote");
        Map<String, Integer> counts = new TreeMap<>();
        DataType u4 = Undefined4DataType.dataType;
        for (Function f : fns) {
            String oldConv = f.getCallingConventionName();
            boolean e = takesEcx.get(f.getEntryPoint());
            boolean d = liveIn(f, edx);
            Set<Long> rets = new TreeSet<>();
            for (Instruction ins : lst.getInstructions(f.getBody(), true))
                if (ins.getMnemonicString().equals("RET"))
                    rets.add(ins.getNumOperands() > 0 ? ins.getScalar(0).getUnsignedValue() : 0L);
            long purge = rets.size() == 1 ? rets.iterator().next() : -1;
            List<Parameter> stack = new ArrayList<>();
            int oldBytes = 0;
            for (Parameter p : f.getParameters()) if (p.isStackVariable()) { stack.add(p); oldBytes += Math.max(4, (p.getLength() + 3) & ~3); }
            String note = "";
            String conv;
            if (f.getName().startsWith("_")) { counts.merge("skip library name", 1, Integer::sum); continue; }
            if (e && d) { conv = null; note = "ECX and EDX live: register convention, left alone"; }
            // the statically linked C runtime (from 004a296e, where the 16-byte alignment of the game's own
            // objects ends) is C: ECX live there means an x87 helper's register convention, not a this
            else if (f.getEntryPoint().getOffset() >= 0x4a296eL && (e || oldConv.equals("__fastcall"))) { conv = null; note = "C runtime with ECX live or __fastcall (x87 helpers): register convention, left alone"; }
            else if (e) conv = "__thiscall";
            else if (purge > 0) conv = "__stdcall";
            else if (purge == 0) conv = "__cdecl";
            else conv = oldConv.equals("__thiscall") || oldConv.equals("__fastcall") ? (purge < 0 && rets.isEmpty() ? "__cdecl" : null) : oldConv;
            if (conv == null) {
                if (note.isEmpty()) note = "several RET immediates";
                counts.merge("leave: " + note, 1, Integer::sum);
                out.printf("%s\t%s\t%s\t-\t%d\t-\t%s\t%s%n", f.getEntryPoint(), f.getName(true), oldConv, oldBytes, rets, note);
                continue;
            }
            int newBytes = oldBytes;
            boolean calleeClean = conv.equals("__thiscall") || conv.equals("__stdcall");
            if (calleeClean && purge >= 0) newBytes = (int) purge;
            if (conv.equals("__thiscall") && purge == 0 && oldBytes > 0) note = "RET 0 but stack params read (varargs?)";
            boolean regParams = false;
            for (Parameter p : f.getParameters()) if (p.isRegisterVariable() && !p.isAutoParameter()) regParams = true;
            if (conv.equals(oldConv) && newBytes == oldBytes && !regParams) { counts.merge("ok " + conv, 1, Integer::sum); continue; }
            // with no stack parameters __stdcall and __cdecl are the same call; leave Ghidra's choice
            if (conv.equals("__cdecl") && oldConv.equals("__stdcall") && oldBytes == 0 && !regParams) { counts.merge("ok stdcall without params", 1, Integer::sum); continue; }
            if (note.startsWith("RET 0 but")) { counts.merge("leave: " + note, 1, Integer::sum);
                out.printf("%s\t%s\t%s\t-\t%d\t-\t%s\t%s%n", f.getEntryPoint(), f.getName(true), oldConv, oldBytes, rets, note); continue; }
            String key = oldConv + " -> " + conv + (newBytes != oldBytes ? " (stack " + (newBytes > oldBytes ? "+" : "-") + ")" : "");
            counts.merge(key, 1, Integer::sum);
            out.printf("%s\t%s\t%s\t%s\t%d\t%d\t%s\t%s%n", f.getEntryPoint(), f.getName(true), oldConv, conv, oldBytes, newBytes, rets, note);
            if (dry) continue;
            List<Variable> params = new ArrayList<>();
            int bytes = 0;
            for (Parameter p : stack) {
                int len = Math.max(4, (p.getLength() + 3) & ~3);
                if (bytes + len > newBytes) break;
                params.add(new ParameterImpl(p.getName(), p.getDataType(), currentProgram, SourceType.ANALYSIS));
                bytes += len;
            }
            int k = params.size() + 1;
            while (bytes + 4 <= newBytes) {
                params.add(new ParameterImpl("param_" + k++, u4, currentProgram, SourceType.ANALYSIS));
                bytes += 4;
            }
            try {
                f.updateFunction(conv, f.getReturn(), params,
                    Function.FunctionUpdateType.DYNAMIC_STORAGE_ALL_PARAMS, true, SourceType.ANALYSIS);
                // updateFunction can let the first listed parameter stand in for the auto `this`; top up
                int have = 0;
                for (Parameter p : f.getParameters()) if (p.isStackVariable()) have += Math.max(4, (p.getLength() + 3) & ~3);
                while (have + 4 <= newBytes) {
                    f.insertParameter(f.getParameterCount(),
                        new ParameterImpl("param_" + (f.getParameterCount() + (conv.equals("__thiscall") ? 0 : 1)), u4, currentProgram, SourceType.ANALYSIS),
                        SourceType.ANALYSIS);
                    have += 4;
                }
                if (have != newBytes && calleeClean && purge >= 0) { counts.merge("stack size still off", 1, Integer::sum);
                    printf("CCFIX stack off %s: have %d want %d%n", f.getEntryPoint(), have, newBytes); }
            } catch (Exception ex) {
                counts.merge("failed", 1, Integer::sum);
                printf("CCFIX failed %s: %s%n", f.getEntryPoint(), ex.getMessage());
            }
        }
        out.close();
        for (Map.Entry<String, Integer> en : counts.entrySet()) printf("CCFIX %s = %d%n", en.getKey(), en.getValue());
        if (dry) printf("CCFIX (dry)%n");
    }
}
