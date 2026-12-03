//@category CHiQTV
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.Instruction;

public class DumpNearby extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] addrs = {"435b49ec", "43602478", "436020a8"};
        for (String a : addrs) {
            Address x = toAddr(a);
            println("=== NEAR " + a + " ===");
            Instruction ins = currentProgram.getListing().getInstructionAt(x);
            if (ins == null) ins = currentProgram.getListing().getInstructionContaining(x);
            Instruction start = ins;
            for (int i=0; i<120 && start != null; i++) start = start.getPrevious();
            if (start == null) start = ins;
            for (int i=0; i<180 && start != null; i++) { println(start.getAddress()+" "+start); start = start.getNext(); }
        }
    }
}
