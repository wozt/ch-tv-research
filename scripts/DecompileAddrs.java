//@category CHiQTV
import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;

public class DecompileAddrs extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] addrs = {"44c3aaa8", "44c3ab00", "44c3ab24", "44c3aae4", "44c3aa8c", "44c3af00", "44c3a908"};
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
