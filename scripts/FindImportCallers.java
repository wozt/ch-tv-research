//@category CHiQTV
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.Function;
import ghidra.program.model.symbol.Reference;
import ghidra.program.model.symbol.Symbol;

public class FindImportCallers extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] needles = {"dlopen", "dlsym", "sprintf", "strcpy", "strcat", "strncpy", "strncat", "memcpy", "malloc"};
        for (Symbol s : currentProgram.getSymbolTable().getAllSymbols(true)) {
            String n = s.getName();
            boolean hit = false;
            for (String x : needles) if (n.toLowerCase().contains(x)) { hit = true; break; }
            if (!hit) continue;
            println("IMPORT " + n + " @ " + s.getAddress());
            for (Reference r : getReferencesTo(s.getAddress())) {
                Function f = getFunctionContaining(r.getFromAddress());
                println("  REF " + r.getFromAddress() + " -> " + (f == null ? "<no function>" : f.getName() + " @ " + f.getEntryPoint()));
            }
        }
    }
}
