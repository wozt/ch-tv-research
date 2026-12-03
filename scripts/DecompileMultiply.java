//@category CHiQTV
import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.Function;

public class DecompileMultiply extends GhidraScript {
    @Override
    public void run() throws Exception {
        Function f = getFunctionAt(toAddr("4361a2d4"));
        if (f == null) { println("missing"); return; }
        DecompInterface di = new DecompInterface(); di.openProgram(currentProgram);
        DecompileResults r = di.decompileFunction(f, 30, monitor);
        println(r.getDecompiledFunction().getC());
        di.dispose();
    }
}
