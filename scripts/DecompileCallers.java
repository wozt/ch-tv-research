//@category CHiQTV
import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.symbol.Reference;
import java.util.HashSet;
import java.util.Set;

public class DecompileCallers extends GhidraScript {
    @Override
    public void run() throws Exception {
        Function target = getFunctionAt(toAddr("435a4994"));
        if (target == null) { println("target missing"); return; }
        Set<Function> callers = new HashSet<>();
        for (Reference r : getReferencesTo(target.getEntryPoint())) {
            Function f = getFunctionContaining(r.getFromAddress());
            if (f != null) callers.add(f);
            println("CALL " + r.getFromAddress() + " <- " + (f == null ? "<none>" : f.getName()));
        }
        DecompInterface di = new DecompInterface();
        di.openProgram(currentProgram);
        for (Function f : callers) {
            println("=== CALLER " + f.getName() + " @ " + f.getEntryPoint() + " ===");
            DecompileResults d = di.decompileFunction(f, 30, monitor);
            if (d != null && d.decompileCompleted()) println(d.getDecompiledFunction().getC());
        }
        di.dispose();
    }
}
