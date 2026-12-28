// Experiments on a function that fails to decompile: applies one candidate change at a time inside a
// transaction that is rolled back, decompiles, and reports whether it worked. Meant for -readOnly runs.
// args: <address>
import ghidra.app.decompiler.*;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.data.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import java.util.*;

public class TryDecompileFixes extends GhidraScript {
    DecompInterface ifc;
    String test(Function f) {
        DecompileResults r = ifc.decompileFunction(f, 60, monitor);
        if (r != null && r.decompileCompleted() && r.getDecompiledFunction() != null) return "OK " + r.getDecompiledFunction().getC().split("\n").length + " lines";
        return "FAIL " + (r == null ? "null" : r.getErrorMessage().trim().replace('\n', ' '));
    }
    interface Change { void apply(Function f) throws Exception; }
    void attempt(String label, Function f, Change ch) {
        int tx = currentProgram.startTransaction("try " + label);
        try { ch.apply(f); ifc.flushCache(); printf("TRY %-44s %s%n", label, test(f)); }
        catch (Exception e) { printf("TRY %-44s error %s%n", label, e.getMessage()); }
        finally { currentProgram.endTransaction(tx, false); ifc.flushCache(); }
    }
    @Override
    protected void run() throws Exception {
        ifc = new DecompInterface(); ifc.toggleCCode(true); ifc.openProgram(currentProgram);
        Function f = getFunctionAt(toAddr(getScriptArgs()[0]));
        printf("TRY %-44s %s%n", "as is", test(f));
        Program p = currentProgram;
        attempt("return float10, no params", f, g -> g.updateFunction("__cdecl", new ReturnParameterImpl(Float10DataType.dataType, p), new ArrayList<ParameterImpl>(), Function.FunctionUpdateType.DYNAMIC_STORAGE_FORMAL_PARAMS, true, SourceType.USER_DEFINED));
        attempt("return double, no params", f, g -> g.updateFunction("__cdecl", new ReturnParameterImpl(DoubleDataType.dataType, p), new ArrayList<ParameterImpl>(), Function.FunctionUpdateType.DYNAMIC_STORAGE_FORMAL_PARAMS, true, SourceType.USER_DEFINED));
        attempt("void, no params", f, g -> g.updateFunction("__cdecl", new ReturnParameterImpl(VoidDataType.dataType, p), new ArrayList<ParameterImpl>(), Function.FunctionUpdateType.DYNAMIC_STORAGE_FORMAL_PARAMS, true, SourceType.USER_DEFINED));
        attempt("return float10, (double)", f, g -> g.updateFunction("__cdecl", new ReturnParameterImpl(Float10DataType.dataType, p), List.of(new ParameterImpl("x", DoubleDataType.dataType, p)), Function.FunctionUpdateType.DYNAMIC_STORAGE_FORMAL_PARAMS, true, SourceType.USER_DEFINED));
        attempt("void, 4 undefined4", f, g -> { List<ParameterImpl> ps = new ArrayList<>(); for (int i = 0; i < 4; i++) ps.add(new ParameterImpl("param_" + (i + 1), Undefined4DataType.dataType, p)); g.updateFunction("__cdecl", new ReturnParameterImpl(VoidDataType.dataType, p), ps, Function.FunctionUpdateType.DYNAMIC_STORAGE_FORMAL_PARAMS, true, SourceType.USER_DEFINED); });
        // the shared tail as a body range of its own
        AddressSetView body = f.getBody();
        if (body.getNumAddressRanges() > 1) {
            attempt("body without the far range", f, g -> {
                AddressRange first = body.getFirstRange();
                g.setBody(new AddressSet(first));
            });
            attempt("far range as own function, return float10", f, g -> {
                AddressRange first = body.getFirstRange(), last = body.getLastRange();
                g.setBody(new AddressSet(first));
                createFunction(last.getMinAddress(), null);
                g.updateFunction("__cdecl", new ReturnParameterImpl(Float10DataType.dataType, p), new ArrayList<ParameterImpl>(), Function.FunctionUpdateType.DYNAMIC_STORAGE_FORMAL_PARAMS, true, SourceType.USER_DEFINED);
            });
            attempt("far range own function, void no params", f, g -> {
                AddressRange first = body.getFirstRange(), last = body.getLastRange();
                g.setBody(new AddressSet(first));
                createFunction(last.getMinAddress(), null);
                g.updateFunction("__cdecl", new ReturnParameterImpl(VoidDataType.dataType, p), new ArrayList<ParameterImpl>(), Function.FunctionUpdateType.DYNAMIC_STORAGE_FORMAL_PARAMS, true, SourceType.USER_DEFINED);
            });
        }
        ifc.dispose();
    }
}
