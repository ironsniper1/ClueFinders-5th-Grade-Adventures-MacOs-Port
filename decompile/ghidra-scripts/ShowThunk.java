// Read-only: thunk details for functions at the given addresses (isThunk, target, inline flags, body).
// args: <address> [address ...]
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.*;

public class ShowThunk extends GhidraScript {
    @Override
    protected void run() throws Exception {
        for (String s : getScriptArgs()) {
            Function f = getFunctionAt(toAddr(s));
            Function t = f.isThunk() ? f.getThunkedFunction(false) : null;
            printf("THUNK %s %s isThunk=%s inline=%s body=%s target=%s targetInline=%s targetNoReturn=%s firstInstr=%s%n", s, f.getName(), f.isThunk(), f.isInline(),
                f.getBody(), t == null ? "-" : t.getName() + " @ " + t.getEntryPoint(), t != null && t.isInline(), t != null && t.hasNoReturn(), getInstructionAt(f.getEntryPoint()));
        }
    }
}
