import java.math.BigInteger;

import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.lang.Register;
import ghidra.program.model.lang.RegisterValue;
import ghidra.program.model.listing.Function;

// Usage: postScript CreateFunc.java <hexaddr[:t]> [<hexaddr[:t]> ...]
// Creates a function at each given address. Append ":t" to set the ARM
// TMode register (Thumb state) before seeding — required for raw Thumb
// blobs imported with the default ARM processor mode.
public class CreateFunc extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        int ok = 0;
        for (String a : args) {
            String spec = a;
            boolean thumb = false;
            if (a.endsWith(":t")) {
                spec = a.substring(0, a.length() - 2);
                thumb = true;
            }
            Address addr = currentProgram.getAddressFactory().getAddress(spec);
            if (addr == null) {
                println("CreateFunc: bad address '" + a + "'");
                continue;
            }
            if (thumb) {
                Register tmode = currentProgram.getLanguage().getRegister("TMode");
                if (tmode != null) {
                    currentProgram.getProgramContext().setRegisterValue(addr, addr,
                        new RegisterValue(tmode, BigInteger.ONE));
                    println("CreateFunc: TMode=1 set at " + spec);
                } else {
                    println("CreateFunc: WARNING no TMode register, importing as-is");
                }
            }
            Function f = createFunction(addr, "entry_" + spec);
            println("CreateFunc: " + spec + (thumb ? ":t" : "") + " -> " + (f != null ? "OK " + f.getName() : "FAILED"));
            if (f != null) ok++;
        }
        println("CreateFunc: created " + ok + "/" + args.length);
    }
}
