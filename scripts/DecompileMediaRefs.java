//@category CHiQTV
import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.Data;
import ghidra.program.model.listing.Function;
import ghidra.program.model.symbol.Reference;
import java.util.HashSet;
import java.util.Set;

public class DecompileMediaRefs extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] needles = {"overflow", "too large", "header size", "table data", "Name length", "StaticTable", "superblock", "font size"};
        Set<Function> funcs = new HashSet<>();
        for (Data d : currentProgram.getListing().getDefinedData(true)) {
            Object v = d.getValue();
            if (!(v instanceof String)) continue;
            String s = (String)v;
            String low = s.toLowerCase();
            boolean hit = false;
            for (String n : needles) if (low.contains(n.toLowerCase())) { hit = true; break; }
            if (!hit) continue;
            for (Reference ref : getReferencesTo(d.getAddress())) {
                Function f = getFunctionContaining(ref.getFromAddress());
                if (f != null) funcs.add(f);
            }
        }
        DecompInterface di = new DecompInterface();
        di.openProgram(currentProgram);
        for (Function f : funcs) {
            println("=== FUNCTION " + f.getName() + " @ " + f.getEntryPoint() + " ===");
            DecompileResults r = di.decompileFunction(f, 30, monitor);
            if (r != null && r.decompileCompleted()) println(r.getDecompiledFunction().getC());
            else println("<decompile failed>");
        }
        di.dispose();
    }
}
