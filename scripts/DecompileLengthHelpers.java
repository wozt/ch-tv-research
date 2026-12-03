//@category CHiQTV
import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.Function;

public class DecompileLengthHelpers extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] addrs = {"43581f58", "4357f074", "4357ffa4", "4357e9f4", "4359f67c"};
        DecompInterface di = new DecompInterface();
        di.openProgram(currentProgram);
        for (String a : addrs) {
            Function f = getFunctionAt(toAddr(a));
            if (f == null) { println("MISSING @ " + a); continue; }
            println("=== FUNCTION " + f.getName() + " @ " + f.getEntryPoint() + " ===");
            DecompileResults r = di.decompileFunction(f, 30, monitor);
            if (r != null && r.decompileCompleted()) println(r.getDecompiledFunction().getC());
            else println("<decompile failed>");
        }
        di.dispose();
    }
}
