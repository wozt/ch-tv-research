//@category CHiQTV
import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.Function;

public class DecompileAt extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] addrs = {"435b4a34", "436007ec", "43605444"};
        DecompInterface di = new DecompInterface();
        di.openProgram(currentProgram);
        for (String a : addrs) {
            Function f = getFunctionAt(toAddr(a));
            if (f == null) f = createFunction(toAddr(a), "Candidate_" + a);
            if (f == null) { println("MISSING @ " + a); continue; }
            println("=== FUNCTION " + f.getName() + " @ " + f.getEntryPoint() + " ===");
            DecompileResults r = di.decompileFunction(f, 45, monitor);
            if (r != null && r.decompileCompleted()) println(r.getDecompiledFunction().getC());
            else println("<decompile failed>");
        }
        di.dispose();
    }
}
