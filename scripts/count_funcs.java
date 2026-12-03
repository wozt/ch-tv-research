//@category CHiQTV
import ghidra.app.script.GhidraScript;
public class count_funcs extends GhidraScript {
    public void run() throws Exception {
        println("functions: " + currentProgram.getFunctionManager().getFunctionCount());
        println("instructions: " + currentProgram.getListing().getNumInstructions());
        println("defined data: " + currentProgram.getListing().getNumDefinedData());
    }
}
