//@category CHiQTV
// Headless Ghidra helper for static middleware tracing.
//
// Usage: pass one or more script arguments. "fn:" traces a named function,
// "refs:" lists a named function/symbol's references, "str:" traces a string,
// "addr:" traces references to an address, and "at:" decompiles the function
// containing an address. The script reports direct references and decompiles
// each unique containing function. It never writes to the analyzed input.
import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Data;
import ghidra.program.model.listing.Function;
import ghidra.program.model.symbol.Reference;
import ghidra.program.model.symbol.Symbol;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Locale;
import java.util.Set;

public class TraceMiddleware extends GhidraScript {
    private final Set<Function> hits = new LinkedHashSet<>();

    private void addReference(String source, Reference ref) {
        Function function = getFunctionContaining(ref.getFromAddress());
        println(source + " REF " + ref.getFromAddress() + " -> " +
            (function == null ? "<no containing function>" :
             function.getName() + " @ " + function.getEntryPoint()));
        if (function != null) hits.add(function);
    }

    private void traceFunction(String name) {
        List<Function> functions = getGlobalFunctions(name);
        if (functions.isEmpty()) {
            println("FUNCTION MISSING " + name);
            return;
        }
        for (Function function : functions) {
            println("FUNCTION " + function.getName() + " @ " +
                function.getEntryPoint());
            // The requested function is itself evidence.  Keep it even when
            // no caller was recovered (for example a static helper or a
            // dynamically-dispatched callback).
            hits.add(function);
            for (Reference ref : getReferencesTo(function.getEntryPoint())) {
                addReference("FUNCTION " + name, ref);
            }
        }
        for (Symbol symbol : currentProgram.getSymbolTable().getAllSymbols(true)) {
            if (!name.equals(symbol.getName())) continue;
            for (Reference ref : getReferencesTo(symbol.getAddress())) {
                addReference("SYMBOL " + name, ref);
            }
        }
    }

    private void listFunctionReferences(String name) {
        List<Function> functions = getGlobalFunctions(name);
        boolean found = false;
        for (Function function : functions) {
            found = true;
            println("FUNCTION " + function.getName() + " @ " +
                function.getEntryPoint());
            for (Reference ref : getReferencesTo(function.getEntryPoint())) {
                addReference("FUNCTION " + name, ref);
            }
        }
        for (Symbol symbol : currentProgram.getSymbolTable().getAllSymbols(true)) {
            if (!name.equals(symbol.getName())) continue;
            found = true;
            println("SYMBOL " + symbol.getName() + " @ " + symbol.getAddress());
            for (Reference ref : getReferencesTo(symbol.getAddress())) {
                addReference("SYMBOL " + name, ref);
            }
        }
        if (!found) println("FUNCTION MISSING " + name);
    }

    private void matchNames(String fragment) {
        String needle = fragment.toLowerCase(Locale.ROOT);
        boolean found = false;
        for (Function function : currentProgram.getFunctionManager().getFunctions(true)) {
            if (!function.getName().toLowerCase(Locale.ROOT).contains(needle)) continue;
            found = true;
            println("MATCH FUNCTION " + function.getName() + " @ " +
                function.getEntryPoint());
            hits.add(function);
        }
        for (Symbol symbol : currentProgram.getSymbolTable().getAllSymbols(true)) {
            if (!symbol.getName().toLowerCase(Locale.ROOT).contains(needle)) continue;
            found = true;
            println("MATCH SYMBOL " + symbol.getName() + " @ " + symbol.getAddress());
            for (Reference ref : getReferencesTo(symbol.getAddress())) {
                addReference("MATCH " + fragment, ref);
            }
        }
        if (!found) println("MATCH MISSING " + fragment);
    }

    private void traceString(String fragment) {
        String needle = fragment.toLowerCase(Locale.ROOT);
        boolean found = false;
        for (Data data : currentProgram.getListing().getDefinedData(true)) {
            Object value = data.getValue();
            if (!(value instanceof String)) continue;
            String text = (String) value;
            if (!text.toLowerCase(Locale.ROOT).contains(needle)) continue;
            found = true;
            println("STRING " + data.getAddress() + " " +
                text.replace('\n', ' '));
            for (Reference ref : getReferencesTo(data.getAddress())) {
                addReference("STRING " + fragment, ref);
            }
        }
        if (!found) println("STRING MISSING " + fragment);
    }

    private void traceAddress(String raw) {
        try {
            long value = Long.decode(raw);
            Address address = currentProgram.getAddressFactory()
                .getDefaultAddressSpace().getAddress(value);
            println("ADDRESS " + address);
            for (Reference ref : getReferencesTo(address)) {
                addReference("ADDRESS " + raw, ref);
            }
        } catch (NumberFormatException exception) {
            println("INVALID ADDRESS " + raw);
        }
    }

    private void decompileAt(String raw) {
        try {
            long value = Long.decode(raw);
            Address address = currentProgram.getAddressFactory()
                .getDefaultAddressSpace().getAddress(value);
            Function function = getFunctionContaining(address);
            if (function == null) {
                println("NO FUNCTION AT " + address);
                return;
            }
            println("FUNCTION AT " + address + " -> " + function.getName() +
                " @ " + function.getEntryPoint());
            hits.add(function);
        } catch (NumberFormatException exception) {
            println("INVALID ADDRESS " + raw);
        }
    }

    @Override
    public void run() throws Exception {
        if (getScriptArgs().length == 0) {
            println("Usage: fn:<name>, refs:<name>, match:<fragment>, str:<fragment>, addr:<hex>, or at:<hex>");
            return;
        }
        for (String arg : getScriptArgs()) {
            if (arg.startsWith("fn:")) traceFunction(arg.substring(3));
            else if (arg.startsWith("refs:")) listFunctionReferences(arg.substring(5));
            else if (arg.startsWith("match:")) matchNames(arg.substring(6));
            else if (arg.startsWith("str:")) traceString(arg.substring(4));
            else if (arg.startsWith("addr:")) traceAddress(arg.substring(5));
            else if (arg.startsWith("at:")) decompileAt(arg.substring(3));
            else println("IGNORED ARGUMENT " + arg);
        }

        DecompInterface decompiler = new DecompInterface();
        decompiler.openProgram(currentProgram);
        for (Function function : hits) {
            println("=== DECOMPILE " + function.getName() + " @ " +
                function.getEntryPoint() + " ===");
            DecompileResults result = decompiler.decompileFunction(function, 60,
                monitor);
            if (result != null && result.decompileCompleted()) {
                println(result.getDecompiledFunction().getC());
            } else {
                println("<decompilation failed>");
            }
        }
        decompiler.dispose();
    }
}
