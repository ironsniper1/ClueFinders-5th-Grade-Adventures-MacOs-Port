// Read-only. Writes one row per non-thunk, non-external function, for matching the same code across
// binaries built from the same sources (5THAD32.EXE's static copy of the trinket engine vs the
// launcher's engine DLLs):
//   addr, qualified name, instruction count, byte size,
//   full hash   - mnemonics + operands, with branch targets, referenced addresses and large constants
//                 (>= 0x10000) replaced by placeholders, so code at another base address hashes the same,
//   shape hash  - mnemonics only,
//   callees     - in instruction order: @addr for an internal function (thunks followed through),
//                 X:name for an imported one (the IAT name, e.g. X:OMScriptableObject::sobAddDataProperty),
//                 ? for an unresolved indirect call,
//   strings     - text of the strings the function references (in order, \u0001-separated, 60 chars each),
//   plate       - first line of the plate comment (the demangled signature for a DLL export).
// args: <out.tsv>
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import java.io.*;
import java.security.MessageDigest;
import java.util.*;
import java.util.regex.*;

public class FuncFingerprints extends GhidraScript {
    static final Pattern BIGHEX = Pattern.compile("0x[0-9a-fA-F]{5,}");
    // registers abstracted for the loose per-instruction tokens (register allocation may differ between builds)
    static final Pattern REG = Pattern.compile("\\b(E?[ABCD]X|[ABCD][LH]|E?SI|E?DI|ST\\d?|MM\\d)\\b");

    private String hash(String s) throws Exception {
        byte[] d = MessageDigest.getInstance("MD5").digest(s.getBytes("UTF-8"));
        StringBuilder b = new StringBuilder();
        for (int i = 0; i < 8; i++) b.append(String.format("%02x", d[i]));
        return b.toString();
    }

    private String clean(String s) {
        s = s.replace('\t', ' ').replace('\n', ' ').replace('\r', ' ').replace('\u0001', ' ');
        return s.length() > 60 ? s.substring(0, 60) : s;
    }

    private String calleeOf(Address a) {
        ReferenceManager rm = currentProgram.getReferenceManager();
        if (a.isExternalAddress()) {
            Symbol s = currentProgram.getSymbolTable().getPrimarySymbol(a);
            return s == null ? "?" : "X:" + s.getName(true).replaceFirst("^[^:]*\\.(dll|DLL|tlc|TLC|exe|EXE)::", "");
        }
        Function f = getFunctionAt(a);
        if (f == null) {
            // an IAT slot: follow its reference to the external
            for (Reference r : rm.getReferencesFrom(a)) if (r.getToAddress().isExternalAddress()) return calleeOf(r.getToAddress());
            return "?";
        }
        if (f.isThunk()) {
            Function t = f.getThunkedFunction(true);
            if (t != null) f = t;
        }
        if (f.isExternal()) return "X:" + f.getName(true).replaceFirst("^[^:]*\\.(dll|DLL|tlc|TLC|exe|EXE)::", "");
        return "@" + f.getEntryPoint().toString();
    }

    @Override
    public void run() throws Exception {
        String out = getScriptArgs()[0];
        Listing lst = currentProgram.getListing();
        int n = 0;
        try (PrintWriter w = new PrintWriter(new OutputStreamWriter(new FileOutputStream(out), "UTF-8"))) {
            w.println("addr\tname\tninstr\tsize\tfull\tshape\tcallees\tstrings\tplate\ttokens");
            for (Function f : currentProgram.getFunctionManager().getFunctions(true)) {
                if (f.isThunk() || f.isExternal()) continue;
                StringBuilder full = new StringBuilder(), shape = new StringBuilder();
                List<String> callees = new ArrayList<>(), strs = new ArrayList<>();
                StringBuilder toks = new StringBuilder(); StringBuilder one = new StringBuilder();
                int ni = 0;
                for (Instruction ins : lst.getInstructions(f.getBody(), true)) {
                    ni++;
                    String m = ins.getMnemonicString();
                    shape.append(m).append(';');
                    full.append(m);
                    boolean flow = ins.getFlowType().isCall() || ins.getFlowType().isJump();
                    for (int i = 0; i < ins.getNumOperands(); i++) {
                        String op;
                        if (flow) op = "T";
                        else if (ins.getOperandReferences(i).length > 0) {
                            // keep the shape of a memory operand ([K + ECX*4]) but not the address
                            op = BIGHEX.matcher(ins.getDefaultOperandRepresentation(i)).replaceAll("K");
                            if (op.matches("0x[0-9a-fA-F]+")) op = "K";
                        } else op = BIGHEX.matcher(ins.getDefaultOperandRepresentation(i)).replaceAll("K");
                        full.append(i == 0 ? ' ' : ',').append(op);
                    }
                    full.append(';');
                    one.setLength(0); one.append(m);
                    for (int i = 0; i < ins.getNumOperands(); i++) one.append(i == 0 ? ' ' : ',').append(flow ? "T" : REG.matcher(BIGHEX.matcher(ins.getDefaultOperandRepresentation(i)).replaceAll("K")).replaceAll("r"));
                    if (toks.length() > 0) toks.append(' ');
                    toks.append(String.format("%04x", one.toString().hashCode() & 0xffff));
                    if (ins.getFlowType().isCall()) {
                        Address[] fl = ins.getFlows();
                        if (fl != null && fl.length > 0) callees.add(calleeOf(fl[0]));
                        else {
                            String c = "?";
                            for (Reference r : ins.getReferencesFrom()) {
                                if (r.getReferenceType().isCall() || r.getReferenceType().isData() || r.getReferenceType().isRead()) {
                                    String x = calleeOf(r.getToAddress());
                                    if (!x.equals("?")) { c = x; break; }
                                }
                            }
                            callees.add(c);
                        }
                    }
                    for (Reference r : ins.getReferencesFrom()) {
                        if (!r.getReferenceType().isData() && !r.getReferenceType().isRead()) continue;
                        Data d = lst.getDataAt(r.getToAddress());
                        if (d != null && d.hasStringValue()) {
                            Object v = d.getValue();
                            if (v != null) strs.add(clean(v.toString()));
                        }
                    }
                }
                String plate = f.getComment() == null ? "" : f.getComment().replaceAll("\\s+", " ");
                if (plate.length() > 300) plate = plate.substring(0, 300);
                long size = f.getBody().getNumAddresses();
                w.println(f.getEntryPoint() + "\t" + f.getSymbol().getName(true) + "\t" + ni + "\t" + size + "\t"
                    + hash(full.toString()) + "\t" + hash(shape.toString()) + "\t" + String.join(";", callees) + "\t"
                    + String.join("\u0001", strs) + "\t" + plate.replace("\t", " ") + "\t" + toks);
                n++;
            }
        }
        printf("FINGERPRINTS functions=%d -> %s%n", n, out);
    }
}
