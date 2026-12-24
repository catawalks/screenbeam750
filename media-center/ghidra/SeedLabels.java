// Seed function names found by hand in the stock ScreenBeam DvdPlayer (see MEDIA_CENTER.md).
// Run headless as -postScript SeedLabels.java, or from the Script Manager. Safe to re-run.
//@category ScreenBeam
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.symbol.SourceType;

public class SeedLabels extends GhidraScript {
    private void name(long va, String n, String comment) throws Exception {
        Address a = toAddr(va);
        Function f = getFunctionAt(a);
        if (f == null) { disassemble(a); f = createFunction(a, n); }
        if (f == null) { println("could not create function at " + a + " (" + n + ")"); return; }
        f.setName(n, SourceType.USER_DEFINED);
        if (comment != null) f.setComment(comment);
        println("named " + a + " " + n);
    }

    @Override
    public void run() throws Exception {
        name(0x434620L, "GetAPByName", "AP *GetAPByName(const char *name)");
        name(0x437b04L, "SwitchAP", "SwitchAP(this(ignored), AP *ap, param) -> manager");
        name(0x437b70L, "GetCurrentAP", "returns NULL when only MenuBarAP is up (vendor code does not check)");
        name(0x5c34b4L, "GetAPManager", "AP manager singleton");
        name(0x5c32bc, "APManager_ActivateByName", "(mgr, name, x): FindByName then Activate");
        name(0x5c2f80L, "APManager_FindByName", null);
        name(0x5c2a70L, "APManager_Activate", "(mgr, ap, x); debug-prints ap name before its NULL check");
        name(0x4672acL, "AP_GetName", "returns *(ap+8); patched NULL-safe (P5)");
        name(0x5abc48L, "AbstractAP_SwitchToHome", "vendor: hard-wired to WfdDisplayAP; patched to return (P1), body reused for P2 helper at 0x5abc50");
        name(0x5b45d0L, "Vendor_ActivateWfdDisplayAP", "called from boot at 0x5b5dc8 right after '###### - script pParam'; P2 retargets that call");
        name(0x5b5350L, "AbstractAP_BootEnterMenu", "boot function: this at 160(s8), menu param at 48(s8), rss path at 44(s8)");
        name(0x43eb44L, "thread_usbkbd", "USBKBD_MONITOR: waits while byte 0x17b3dd1 != 0, then reads /dev/vc/0 (K_XLATE, raw termios)");
        name(0x10818b0L, "printf_like", null);
        name(0x1090030L, "usleep_like", null);
    }
}
