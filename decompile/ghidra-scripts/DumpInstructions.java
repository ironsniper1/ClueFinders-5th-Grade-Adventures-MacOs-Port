// Read-only. Prints the instructions of the function containing each address, from the function's start
// (or from <address> when "here" is given), at most <count> instructions.
// args: <address> <count> [here]
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.*;

public class DumpInstructions extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] a = getScriptArgs();
        Address at = toAddr(a[0]);
        int count = Integer.parseInt(a[1]);
        Function f = getFunctionContaining(at);
        Address start = (a.length > 2 && a[2].equals("here")) || f == null ? at : f.getEntryPoint();
        Instruction in = getInstructionAt(start);
        if (in == null) in = getInstructionAfter(start);
        for (int i = 0; i < count && in != null; i++, in = in.getNext()) {
            if (f != null && !f.getBody().contains(in.getAddress())) break;
            printf("DUMP %s  %s%n", in.getAddress(), in.toString());
        }
    }
}
