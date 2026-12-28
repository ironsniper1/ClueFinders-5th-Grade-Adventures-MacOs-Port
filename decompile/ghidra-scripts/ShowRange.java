// Read-only: prints the instructions in an address range, with the memory block (and its write flag) of any
// absolute memory operand, to see why the decompiler treats a value as constant.
// args: <start> <end>
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.mem.*;
import ghidra.program.model.symbol.*;

public class ShowRange extends GhidraScript {
    @Override
    protected void run() throws Exception {
        AddressSet r = new AddressSet(toAddr(getScriptArgs()[0]), toAddr(getScriptArgs()[1]));
        for (Instruction i : currentProgram.getListing().getInstructions(r, true)) {
            StringBuilder ex = new StringBuilder();
            for (Reference ref : i.getReferencesFrom()) {
                if (!ref.getReferenceType().isData()) continue;
                MemoryBlock b = getMemoryBlock(ref.getToAddress());
                Symbol s = getSymbolAt(ref.getToAddress());
                ex.append("  [").append(ref.getToAddress()).append(" ").append(s == null ? "" : s.getName()).append(" in ").append(b == null ? "?" : b.getName() + (b.isWrite() ? " rw" : " READ-ONLY")).append("]");
            }
            printf("RANGE %s  %-40s%s%n", i.getAddress(), i, ex);
        }
    }
}
