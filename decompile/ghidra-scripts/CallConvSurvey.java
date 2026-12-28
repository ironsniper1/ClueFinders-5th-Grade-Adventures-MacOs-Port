// Read-only survey of calling conventions. For every non-thunk, non-external function writes one row:
// address, name, convention, register params, stack params (count, bytes), RET immediates seen,
// whether ECX / EDX are read before being written in the body (first use in address order along
// the entry block chain is approximated by a linear scan from the entry until a write), and whether
// the function is in a class namespace. Then prints counts of the suspicious categories.
// args: <out.tsv>
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.lang.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import java.io.*;
import java.util.*;

public class CallConvSurvey extends GhidraScript {
    // Is the register read before it is written, scanning straight-line from the entry (stops at the
    // first branch/call/ret, which is enough for the usual "mov esi, ecx" / "push edx" prologues)?
    private String regUse(Function f, String reg) {
        Register r = currentProgram.getRegister(reg);
        Listing lst = currentProgram.getListing();
        Instruction ins = lst.getInstructionAt(f.getEntryPoint());
        int n = 0;
        while (ins != null && n++ < 40 && f.getBody().contains(ins.getAddress())) {
            boolean read = false, write = false;
            for (Object o : ins.getInputObjects()) if (o instanceof Register && ((Register) o).getBaseRegister().equals(r.getBaseRegister())) read = true;
            for (Object o : ins.getResultObjects()) if (o instanceof Register && ((Register) o).getBaseRegister().equals(r.getBaseRegister())) write = true;
            String m = ins.getMnemonicString();
            // xor ecx,ecx / sub ecx,ecx is a write, not a read
            if ((m.equals("XOR") || m.equals("SUB")) && ins.getNumOperands() == 2
                && ins.getDefaultOperandRepresentation(0).equals(ins.getDefaultOperandRepresentation(1))) read = false;
            if (read) return "read";
            if (write) return "write";
            FlowType ft = ins.getFlowType();
            if (ft.isCall()) return "call";      // callee may use it; undecided
            if (ft.isJump() || ft.isTerminal()) return "branch";
            ins = ins.getNext();
        }
        return "none";
    }

    @Override
    protected void run() throws Exception {
        PrintWriter out = new PrintWriter(new FileWriter(getScriptArgs()[0]));
        out.println("address\tname\tconv\tregParams\tstackParams\tstackBytes\tret\tecx\tedx\tclass\tcallers");
        Map<String, Integer> counts = new TreeMap<>();
        Listing lst = currentProgram.getListing();
        for (Function f : currentProgram.getFunctionManager().getFunctions(true)) {
            if (f.isThunk() || f.isExternal()) continue;
            String conv = f.getCallingConventionName();
            List<String> regs = new ArrayList<>();
            int stackN = 0, stackBytes = 0;
            for (Parameter p : f.getParameters()) {
                if (p.isRegisterVariable()) regs.add(p.getRegister().getName());
                else if (p.isStackVariable()) { stackN++; stackBytes += Math.max(4, (p.getLength() + 3) & ~3); }
            }
            Set<Long> rets = new TreeSet<>();
            for (Instruction ins : lst.getInstructions(f.getBody(), true)) {
                if (ins.getMnemonicString().equals("RET")) {
                    rets.add(ins.getNumOperands() > 0 ? ins.getScalar(0).getUnsignedValue() : 0L);
                }
            }
            String ecx = regUse(f, "ECX"), edx = regUse(f, "EDX");
            boolean cls = f.getParentNamespace() instanceof GhidraClass;
            int callers = f.getSymbol().getReferenceCount();
            String retS = rets.isEmpty() ? "none" : rets.toString().replace(" ", "");
            out.printf("%s\t%s\t%s\t%s\t%d\t%d\t%s\t%s\t%s\t%s\t%d%n", f.getEntryPoint(), f.getName(true), conv,
                String.join(",", regs), stackN, stackBytes, retS, ecx, edx, cls ? "class" : "", callers);
            counts.merge("conv " + conv, 1, Integer::sum);
            long purge = rets.size() == 1 ? rets.iterator().next() : -1;
            boolean calleeClean = conv.equals("__stdcall") || conv.equals("__thiscall") || conv.equals("__fastcall");
            if (rets.size() > 1) counts.merge("x several RET immediates", 1, Integer::sum);
            if (purge > 0 && conv.equals("__cdecl")) counts.merge("x cdecl but RET n", 1, Integer::sum);
            if (purge == 0 && calleeClean && stackBytes > 0) counts.merge("x " + conv + " with stack params but RET 0", 1, Integer::sum);
            if (purge > 0 && calleeClean && purge != stackBytes) counts.merge("x " + conv + " RET n != stack bytes", 1, Integer::sum);
            if (conv.equals("__fastcall") && !regs.contains("EDX")) counts.merge("x fastcall without EDX param", 1, Integer::sum);
            if (conv.equals("__fastcall") && regs.contains("EDX")) counts.merge("x fastcall with EDX param (edx " + edx + ")", 1, Integer::sum);
            if (!conv.equals("__thiscall") && !conv.equals("__fastcall") && ecx.equals("read")) counts.merge("x " + conv + " but ECX read at entry", 1, Integer::sum);
            if (conv.equals("__thiscall") && !cls) counts.merge("i thiscall outside a class", 1, Integer::sum);
        }
        out.close();
        for (Map.Entry<String, Integer> e : counts.entrySet()) printf("CONV %s = %d%n", e.getKey(), e.getValue());
    }
}
