// Recovers a switch that Ghidra missed: JMP dword ptr [reg*4 + table]. The case count comes from the
// bound check before the jump (CMP reg,N then JA -> N+1 cases); without one, entries are read while they
// point into the same function's block. The table becomes an array of pointers, each target gets a
// computed-jump reference from the JMP, and the function body is regrown so the cases become part of it.
// args: <jmp address> [dry] [also <function address>,...]   (not also=: analyzeHeadless.bat splits arguments at =)
//   also: other functions whose decompile reaches the jump
//   (a thunk decompiles into its target; a function that jumps into another one's body) get the same override
import ghidra.app.cmd.function.CreateFunctionCmd;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.data.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.mem.*;
import ghidra.program.model.scalar.Scalar;
import ghidra.program.model.symbol.*;
import java.util.*;

public class FixJumpTable extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] a = getScriptArgs();
        boolean dry = false; List<Function> also = new ArrayList<>();
        for (int k = 1; k < a.length; k++) { if (a[k].equals("dry")) dry = true; else if (a[k].equals("also") && k + 1 < a.length) { for (String x : a[++k].split(",")) also.add(getFunctionAt(toAddr(x))); } }
        Address ja = toAddr(a[0]);
        Instruction jmp = getInstructionAt(ja);
        Function f = getFunctionContaining(ja);
        printf("JT %s  %s  in %s%n", ja, jmp, f == null ? "no function" : f.getName() + " @ " + f.getEntryPoint());
        // table address = the displacement of the memory operand
        Address table = null;
        for (Object o : jmp.getOpObjects(0)) if (o instanceof Scalar) table = toAddr(((Scalar) o).getUnsignedValue());
        // bound: CMP reg,imm before the jump (a few instructions back)
        int count = -1; Instruction p = jmp;
        for (int i = 0; i < 6 && p != null; i++) {
            p = p.getPrevious();
            if (p != null) printf("JT   before: %s  %s%n", p.getAddress(), p);
            if (count < 0 && p != null && p.getMnemonicString().equals("CMP") && p.getScalar(1) != null) count = (int) p.getScalar(1).getValue() + 1;
        }
        MemoryBlock blk = currentProgram.getMemory().getBlock(ja);
        List<Address> targets = new ArrayList<>();
        int max = count > 0 ? count : 256;
        for (int i = 0; i < max; i++) {
            long v = getInt(table.add(4L * i)) & 0xffffffffL;
            Address t = toAddr(v);
            if (!blk.contains(t)) break;
            if (count < 0 && i > 0 && getInstructionAt(table.add(4L * i)) != null) break;
            targets.add(t);
        }
        printf("JT table %s, bound %d, entries %d: %s%n", table, count, targets.size(), targets);
        if (dry || targets.isEmpty()) return;
        // the table as data
        clearListing(table, table.add(4L * targets.size() - 1));
        createData(table, new ArrayDataType(new PointerDataType(), targets.size(), 4));
        createLabel(table, "switchdataD_" + table.toString(), true);
        // the cases as code, with references from the jump
        ReferenceManager rm = currentProgram.getReferenceManager();
        for (Address t : targets) {
            if (getInstructionAt(t) == null) disassemble(t);
            rm.addMemoryReference(ja, t, RefType.COMPUTED_JUMP, SourceType.USER_DEFINED, 0);
        }
        if (f != null) {
            CreateFunctionCmd.fixupFunctionBody(currentProgram, f, monitor);
            printf("JT %s body now %d bytes%n", f.getName(), f.getBody().getNumAddresses());
            // tell the decompiler the cases: it gives up ("Too many branches") when it cannot bound the index,
            // e.g. a loop counter with no CMP before the jump
            new ghidra.program.model.pcode.JumpTable(ja, new ArrayList<>(targets), true, 0).writeOverride(f);
            for (Function g : also) { new ghidra.program.model.pcode.JumpTable(ja, new ArrayList<>(targets), true, 0).writeOverride(g); printf("JT override also written in %s @ %s%n", g.getName(), g.getEntryPoint()); }
            ghidra.app.decompiler.DecompInterface ifc = new ghidra.app.decompiler.DecompInterface();
            ifc.toggleCCode(true); ifc.openProgram(currentProgram);
            ghidra.app.decompiler.DecompileResults r = ifc.decompileFunction(f, 120, monitor);
            String c = r.decompileCompleted() ? r.getDecompiledFunction().getC() : "";
            int cases = 0; java.util.regex.Matcher cm = java.util.regex.Pattern.compile("\\bcase \\w+:").matcher(c); while (cm.find()) cases++;
            printf("JT override written: decompiles %s, switch %s, %d case labels, jumptable warning %s%n", r.decompileCompleted() ? "yes" : "NO " + r.getErrorMessage(),
                c.contains("switch") ? "yes" : "no", cases, c.contains("Could not recover jumptable at 0x" + ja.toString().replaceFirst("^0+", "")) ? "STILL THERE" : "gone");
            ifc.dispose();
        }
    }
}
