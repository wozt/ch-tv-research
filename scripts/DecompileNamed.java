//@category CHiQTV
import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.Function;

public class DecompileNamed extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] names = {"MS_OMX_ComponentLoad", "MS_OSAL_dlopen", "MS_OSAL_dlsym", "OMX_GetHandle", "MS_OMX_ComponentNameEnum", "MS_OMX_GetComponentsOfRole", "MS_OMX_GetRolesOfComponent"};
        DecompInterface di = new DecompInterface();
        di.openProgram(currentProgram);
        for (String name : names) {
            Function f = getGlobalFunctions(name).isEmpty() ? null : getGlobalFunctions(name).get(0);
            if (f == null) { println("MISSING " + name); continue; }
            println("=== FUNCTION " + f.getName() + " @ " + f.getEntryPoint() + " ===");
            DecompileResults r = di.decompileFunction(f, 30, monitor);
            if (r != null && r.decompileCompleted()) println(r.getDecompiledFunction().getC());
            else println("<decompile failed>");
        }
        di.dispose();
    }
}
