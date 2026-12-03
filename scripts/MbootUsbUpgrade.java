//@category CHiQTV
import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.symbol.Reference;
import ghidra.program.model.symbol.ReferenceIterator;

public class MbootUsbUpgrade extends GhidraScript {

    private void refsTo(long addr, String label, DecompInterface di) throws Exception {
        Address a = toAddr(addr);
        println("\n===== REFS TO " + label + " @ " + a + " =====");
        ReferenceIterator it = currentProgram.getReferenceManager().getReferencesTo(a);
        int n = 0;
        while (it.hasNext() && n < 20) {
            Reference r = it.next();
            Address from = r.getFromAddress();
            Function f = getFunctionContaining(from);
            println("  from " + from + " in " + (f == null ? "?" : f.getName() + " @" + f.getEntryPoint()));
            n++;
        }
        if (n == 0) println("  (no refs)");
    }

    private void decompileAt(long addr, String label, DecompInterface di) throws Exception {
        Address a = toAddr(addr);
        Function f = getFunctionContaining(a);
        if (f == null) { println("\n=== NO FUNCTION at " + a + " (" + label + ") ==="); return; }
        println("\n===== FUNC " + f.getName() + " @ " + f.getEntryPoint() + " (" + label + ") =====");
        DecompileResults res = di.decompileFunction(f, 60, monitor);
        if (res != null && res.decompileCompleted()) {
            println(res.getDecompiledFunction().getC());
        } else {
            println("<decompile failed>");
        }
    }

    @Override
    public void run() throws Exception {
        DecompInterface di = new DecompInterface();
        di.openProgram(currentProgram);

        // string addresses (file offsets == vaddrs, base 0)
        refsTo(0x21ddbe, "/MstarUpgrade.bin", di);
        refsTo(0x21e43c, "/MstarUpgrade_full.bin", di);
        refsTo(0x224ff7, "/MstarUpgrade_reserve.bin", di);
        refsTo(0x22507f, "/MstarUpgrade_backup.bin", di);
        refsTo(0x21dee3, "/MstarDebug.script", di);
        refsTo(0x21e70d, "UpgradeImage", di);
        refsTo(0x21e7e3, "upgradeFile=%s", di);
        refsTo(0x2143a4, "do_usb_bin_check name", di);

        // candidate function addresses seen in command table
        decompileAt(0x1f604f, "cmd entry near do_usb_bin_check", di);
        decompileAt(0x1f60a0, "cmd entry str 0x214414", di);

        di.dispose();
    }
}
