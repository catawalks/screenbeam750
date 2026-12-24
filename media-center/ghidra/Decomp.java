// Decompile functions by address or name and print the C. Headless:
//   analyzeHeadless <proj> ScreenBeamMC -process DvdPlayer -noanalysis -readOnly -scriptPath <scripts> -postScript Decomp.java 5b45d0 thread_usbkbd
// With no arguments prints program statistics.
//@category ScreenBeam
import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.Function;
import java.util.List;

public class Decomp extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        println("functions: " + currentProgram.getFunctionManager().getFunctionCount());
        DecompInterface di = new DecompInterface();
        di.openProgram(currentProgram);
        for (String a : args) {
            Function f = null;
            try { f = getFunctionContaining(toAddr(Long.parseLong(a, 16))); } catch (NumberFormatException e) { }
            if (f == null) { List<Function> l = getGlobalFunctions(a); if (!l.isEmpty()) f = l.get(0); }
            if (f == null) { println("no function for " + a); continue; }
            DecompileResults r = di.decompileFunction(f, 120, monitor);
            println("=== " + f.getName() + " @ " + f.getEntryPoint() + "\n" +
                    (r.decompileCompleted() ? r.getDecompiledFunction().getC() : "DECOMPILE FAILED: " + r.getErrorMessage()));
        }
        di.dispose();
    }
}
