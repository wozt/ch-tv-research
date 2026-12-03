// Ghidra headless helper: list functions that reference media parser warnings.
//@category CHiQTV
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.Data;
import ghidra.program.model.listing.Function;
import ghidra.program.model.address.Address;
import ghidra.program.model.symbol.Reference;

public class FindMediaStringRefs extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] needles = {"overflow", "too large", "header size", "table data", "Name length", "StaticTable", "superblock", "font size", "tx3g", "Subtitle", "Output buffer too small", "bad width", "truncated"};
        for (Data d : currentProgram.getListing().getDefinedData(true)) {
            Object v = d.getValue();
            if (!(v instanceof String)) continue;
            String s = (String)v;
            String low = s.toLowerCase();
            boolean hit = false;
            for (String n : needles) if (low.contains(n)) { hit = true; break; }
            if (!hit) continue;
            println("STRING " + d.getAddress() + " " + s.replace('\n', ' '));
            for (Reference ref : getReferencesTo(d.getAddress())) {
                Address from = ref.getFromAddress();
                Function f = getFunctionContaining(from);
                println("  REF " + from + " -> " + (f == null ? "<no function>" : f.getName() + " @ " + f.getEntryPoint()));
            }
        }
    }
}
