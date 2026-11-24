import ghidra.app.script.GhidraScript;
import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileOptions;
import ghidra.app.decompiler.DecompileResults;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.FunctionIterator;
import java.io.File;
import java.io.FileWriter;
import java.io.PrintWriter;

/** Export all decompiled functions to <outdir>/<addr>_<name>.c + _index.csv.
 *  Usage (postScript args): ExportDecomp.java <outdir>
 */
public class ExportDecomp extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        String outDirStr = args.length > 0 ? args[0] : "/work/output/decompiled/default";
        File outDir = new File(outDirStr);
        outDir.mkdirs();
        DecompInterface di = new DecompInterface();
        try {
            di.setOptions(new DecompileOptions());
            di.openProgram(currentProgram);
            FunctionIterator it = currentProgram.getFunctionManager().getFunctions(true);
            PrintWriter idx = new PrintWriter(new FileWriter(new File(outDir, "_index.csv")));
            idx.println("name,address,body_file");
            int n = 0;
            while (it.hasNext()) {
                if (monitor.isCancelled()) break;
                Function f = it.next();
                DecompileResults res = di.decompileFunction(f, 60, monitor);
                String body = null;
                if (res != null && res.decompileCompleted()) {
                    if (res.getDecompiledFunction() != null) {
                        body = res.getDecompiledFunction().getC();
                    }
                }
                String addr = f.getEntryPoint().toString();
                String safe = f.getName().replaceAll("[^A-Za-z0-9_]", "_");
                String fn = addr + "_" + safe + ".c";
                if (body != null && !body.isEmpty()) {
                    PrintWriter pw = new PrintWriter(new FileWriter(new File(outDir, fn)));
                    pw.print(body);
                    pw.close();
                    idx.println(f.getName() + ",0x" + addr + "," + fn);
                    n++;
                }
            }
            idx.close();
            println("ExportDecomp: exported " + n + " functions to " + outDirStr);
        } finally {
            di.dispose();
        }
    }
}
