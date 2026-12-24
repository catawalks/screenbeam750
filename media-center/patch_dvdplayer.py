#!/usr/bin/env python3
"""patch_dvdplayer.py <DvdPlayer copy> : binary patches for running the stock app as a media center.
P1 (2026-12-13): AbstractAP::SwitchToHome() (VA 0x5abc48) is hard-wired to GetAP("WfdDisplayAP") + switch,
    i.e. "home" on this product is the mirroring screen. Make it return immediately so the app stays on
    MenuBarAP with the home-menu RSS it loaded first.  (Not on the boot path - harmless, kept so HOME does
    not drop into mirroring mode.)
P2 (2026-12-13): the boot function (0x5b5350) prints "###### - script pParam: <home rss>" and then calls the
    vendor routine 0x5b45d0(param) = activate "WfdDisplayAP". The standby-warning path (0x5b9e68) shows the
    original idiom: SwitchAP(this, GetAP("MenuBarAP"), param)  [GetAP = got 13048 -> 0x434620,
    SwitchAP = got -9980 -> 0x437b04]. We place a small helper (this, param) in the dead body of
    SwitchToHome at 0x5abc50 and retarget the boot call to it (this is at 160(s8), param at 48(s8)).
P3 (2026-12-13): with MenuBarAP as the first AP, a command handler at 0x5bb958 calls GetCurrentAP()
    (0x437b70) and invokes vtable slot 6 on the result without a NULL check; there is no "current AP" yet
    (stock always has WfdDisplayAP) -> SIGSEGV in MAIN (epc 0x5bb96c). Make the call NULL-safe.
P4 (2026-12-13): same defect at other sites (next one: epc 0x5bbd88). Pattern-patch every
    "GetCurrentAP(); vcall slot N with no args" sequence (gcc -O0 shape) to skip the call when NULL.
P5 (2026-12-13): RETURN on the top-level menu -> manager switch (0x5c2a70) with ap == NULL; it NULL-checks
    only after a debug print that calls the name getter 0x4672ac (reads ap->8) -> SIGSEGV (epc 0x4672c0).
    Make the getter return NULL for a NULL object.
P6 (optional, MC_DGTRACE=1 at staging time): the Realtek graphics layer (DGDFB_*) prints "+<function>:" traces
    when its debug getter 0x8874bc (returns the int at 0x17c1acc) is non-zero. Make it return 1.
P7 (2026-12-13): inside the P2 helper, after switching to MenuBarAP, call RtkBootUP::DestroyInstance() (0x596358)
    when the loading instance is alive (byte 0x17baf19 == 1, as FUN_00593728 checks). Removes the stale band.
P8 (2026-12-13): HOME / Return-at-top-level did nothing because P1 made SwitchToHome a no-op. Give it a real
    target: the dead vendor routine at 0x5b45d0 becomes GoHome() = SwitchAP(0, GetAP("MenuBarAP"), &{0x22, 4,
    "rss_file://./home_menu/skin4/scripts/HomeMenu_noDB.rss"}) (same request the boot code builds), and
    SwitchToHome (0x5abc48) jumps to it.
P9 (2026-12-13): MenuBarAP::ProcessKey (0x4696d0) case key 3 (= HOME; the USB-keyboard table maps Tab to it) only
    acts when m_link (this+0x68) is set and differs from the home page; on our path it is NULL, so HOME did nothing.
    Make the case call GoHome() (P8) unconditionally.
NOTE: P8 and P9 are OPT-IN (MC_EXPERIMENTAL=1): tested 2026-12-13, they did not make HOME/Return-at-top work
    (Tab is read by thread_usbkbd but never dispatched; Return at a top level never reaches SwitchToHome).
P10 (trace, MC_KEYTRACE=1; not with MC_EXPERIMENTAL): hook MenuBarAP::ProcessKey (0x4696d0) through a trampoline in
    the dead vendor routine at 0x5b45d0; every call prints "[MenuBarAP.cpp <cmd>]MenuBarAp Deactivate" (an existing
    format string reused as a marker) where <cmd> is the signed command byte.
P11 (2026-12-14, default ON unless MC_KEYTRACE/MC_EXPERIMENTAL): HOME key. Traced facts: thread_usbkbd runs in
    "text mode" (DAT_01725790 != 0): only Enter(0x17) Esc(0x18) arrows(0x13-0x16) and 8-byte "ESC [ R M xxxx" remote
    codes are translated, so command 3 (HOME) can never be produced; and MenuBarAP::ProcessKey's own home logic for
    0x11/0x12/3 keys off m_startPage (this+0x68), which is NULL on our path. Hook MenuBarAP::ProcessKey entry
    (trampoline at 0x5b45d0): if cmd == 3 (sent by remote code "ESC[RM0143" thanks to P12; was 0x11 until 2026-12-14) tail-call
    AbstractAP::ProcessKey (0x5b9888), whose case 3 builds the home request and switches to MenuBarAP.
P13 (2026-12-14): hot-plug notifications (cmd -0x32 / -0x7d) arriving while a MenuBarAP page is active are
    forwarded to FUN_0046b554() (the AP "under" the menu) without a NULL check; it is NULL on our path ->
    SIGSEGV in MAIN, epc 0x46a524, when a USB partition is announced on the home menu. Fall through to the
    default handling when it is NULL.
P14 (2026-12-14): picture gate. The video firmware's vo_receive drops every decoded picture unless byte 116 of the
    shared REFCLOCK is 0xAE (show as decoded) or 0xAF (one picture per display refresh) - see VIDEO_DECODE.md. Only the
    vendor's mirroring player sets it. Both CReferenceClock constructors (0x684f78 used, 0x6852e8) end with
    WriteULONG_BE(core + 0x74, 0); make that value 0xAF000000 (MC_MAGIC=ae for 0xAE, MC_NOP14=1 to skip).
Set MC_NOPATCH=1 to skip all, MC_NOP2=1 to skip P2."""
import struct, sys, os
p = sys.argv[1]; d = bytearray(open(p, 'rb').read())
phoff = struct.unpack('<I', d[28:32])[0]; phentsize, phnum = struct.unpack('<HH', d[42:46])
def va2off(va):
    for i in range(phnum):
        t, off, v, pa, fsz, msz, fl, al = struct.unpack('<8I', d[phoff + i * phentsize: phoff + i * phentsize + 32])
        if t == 1 and v <= va < v + fsz: return off + va - v
    raise SystemExit('va %#x not mapped' % va)
def patch(va, old, new, name):
    o = va2off(va); cur = bytes(d[o:o + len(old)])
    if cur == new[:len(old)] and bytes(d[o:o + len(new)]) == new: print(name, 'already applied'); return
    if cur != old: raise SystemExit('%s: unexpected bytes %s at %#x' % (name, cur.hex(), va))
    d[o:o + len(new)] = new; print(name, 'applied at', hex(va))
if not os.environ.get('MC_NOPATCH'):
    # addiu sp,sp,-32 ; sw ra,28(sp)   ->   jr ra ; nop
    patch(0x5abc48, struct.pack('<II', 0x27bdffe0, 0xafbf001c), struct.pack('<II', 0x03e00008, 0), 'P1 SwitchToHome->ret')
if not os.environ.get('MC_NOPATCH') and not os.environ.get('MC_NOP2'):
    helper = [0x27bdffe0, 0xafbf001c, 0xafb00018, 0xafb10014,   # addiu sp,-32; sw ra,28; sw s0,24; sw s1,20
              0x3c1c017a, 0x279c8a30, 0xafbc0010,               # lui gp; addiu gp; sw gp,16(sp)
              0x00808021, 0x00a08821,                           # move s0,a0 (this); move s1,a1 (param)
              0x3c04013f, 0x8f9932f8, 0x0320f809, 0x2484da20,   # a0="MenuBarAP"; t9=GetAP; jalr
              0x8fbc0010, 0x02002021, 0x00402821, 0x02203021,   # lw gp; a0=this; a1=ap; a2=param
              0x8f99d904, 0x0320f809, 0x00000000,               # t9=SwitchAP; jalr; nop
              # P7: tear down the boot 'System Loading' UI (RtkBootUP) - stock only does it when mirroring is ready,
              # so its activity-bar window stayed on screen as a stale band. if (*(char*)0x17baf19 == 1) DestroyInstance();
              0x3c02017c, 0x9042af19, 0x10400003, 0x00000000, 0x0c1658d6, 0x00000000,
              0x8fbf001c, 0x8fb10014, 0x8fb00018, 0x03e00008, 0x27bd0020]
    o = va2off(0x13f0000 - 9696); assert bytes(d[o:o + 10]) == b'MenuBarAP\0', 'MenuBarAP string moved'
    patch(0x5abc50, struct.pack('<I', 0xafbe0018), struct.pack('<%dI' % len(helper), *helper), 'P2 helper')
    patch(0x5b5dc4, struct.pack('<III', 0x8fc40030, 0x0c16d174, 0), struct.pack('<III', 0x8fc400a0, 0x0c16af14, 0x8fc50030), 'P2 boot call -> MenuBarAP')
if not os.environ.get('MC_NOPATCH') and not os.environ.get('MC_NOP3'):
    patch(0x5bb968, struct.pack('<7I', 0x00401821, 0x8c620000, 0x24420018, 0x8c590000, 0x00602021, 0x0320f809, 0),
          struct.pack('<7I', 0x10400006, 0x00402021, 0x8c820000, 0x8c590018, 0x0320f809, 0, 0), 'P3 null-safe current AP')
if not os.environ.get('MC_NOPATCH') and not os.environ.get('MC_NOP4'):
    tva = toff = tsz = None
    for i in range(phnum):
        t, off, v, pa, fsz, msz, fl, al = struct.unpack('<8I', d[phoff + i * phentsize: phoff + i * phentsize + 32])
        if t == 1 and fl & 1: tva, toff, tsz = v, off, fsz
    n = 0; sites = []
    for o in range(toff, toff + tsz - 44, 4):
        w = struct.unpack('<11I', d[o:o + 44])
        if (w[0] == 0x8f999b0c and w[1] == 0x0320f809 and w[2] == 0 and (w[3] >> 16) in (0x8fdc, 0x8fbc)
                and w[4] == 0x00401821 and w[5] == 0x8c620000 and (w[6] >> 16) == 0x2442 and w[7] == 0x8c590000
                and w[8] == 0x00602021 and w[9] == 0x0320f809 and w[10] == 0):
            slot = w[6] & 0xffff
            d[o + 16:o + 44] = struct.pack('<7I', 0x10400006, 0x00402021, 0x8c820000, 0x8c590000 | slot, 0x0320f809, 0, 0)
            n += 1; sites.append(hex(tva + o - toff))
    print('P4 null-safe GetCurrentAP vcalls:', n, ' '.join(sites[:60]))
if not os.environ.get('MC_NOPATCH') and not os.environ.get('MC_NOP5'):
    patch(0x4672ac, struct.pack('<5I', 0x27bdfff8, 0xafbe0004, 0x03a0f021, 0xafc40008, 0x8fc20008),
          struct.pack('<5I', 0x10800002, 0x00001021, 0x8c820008, 0x03e00008, 0), 'P5 null-safe AP name getter')
if os.environ.get('MC_DGTRACE'):
    patch(0x8874bc, struct.pack('<2I', 0x3c1c00f1, 0x279c1574), struct.pack('<2I', 0x03e00008, 0x24020001), 'P6 DGDFB trace on')
if os.environ.get('MC_EXPERIMENTAL') and not os.environ.get('MC_NOPATCH'):
    RSS = 0x13d4d90
    o = va2off(RSS); assert bytes(d[o:o + 20]) == b'rss_file://./home_me', 'home rss string moved'
    gohome = [0x27bdffd8, 0xafbf0024, 0x3c1c017a, 0x279c8a30, 0xafbc0010,      # frame, gp
              0x24020022, 0xafa20018, 0x24020004, 0xafa2001c,                  # param = {0x22, 4, rss}
              0x3c020000 | 0x13d, 0x24420000 | 0x4d90, 0xafa20020,
              0x3c04013f, 0x8f9932f8, 0x0320f809, 0x2484da20,                  # ap = GetAP("MenuBarAP")
              0x8fbc0010, 0x00402821, 0x27a60018, 0x8f99d904, 0x0320f809, 0x00002021,   # SwitchAP(0, ap, &param)
              0x8fbf0024, 0x03e00008, 0x27bd0028]
    patch(0x5b45d0, struct.pack('<I', 0x27bdffe0), struct.pack('<%dI' % len(gohome), *gohome), 'P8 GoHome at 0x5b45d0')
    patch(0x5abc48, struct.pack('<2I', 0x03e00008, 0), struct.pack('<2I', 0x0816d174, 0), 'P8 SwitchToHome -> GoHome')
if os.environ.get('MC_EXPERIMENTAL') and not os.environ.get('MC_NOPATCH') and not os.environ.get('MC_NOP9'):
    patch(0x46a14c, struct.pack('<6I', 0x8fc200a8, 0x8c420068, 0x10400017, 0, 0x8fc200a8, 0x8c500068),
          struct.pack('<6I', 0x0c16d174, 0, 0x8fdc0018, 0xafc00070, 0x10000133, 0), 'P9 HOME key -> GoHome')
if os.environ.get('MC_KEYTRACE') and not os.environ.get('MC_EXPERIMENTAL'):
    tramp = [0x27bdffe0, 0xafbf001c, 0xafa40018, 0xafa50014, 0x3c190108, 0x373918b0,
             0x3c04013d, 0x24845268, 0x3c05013d, 0x24a55288, 0x8fa20014, 0x80460001, 0x0320f809, 0,
             0x8fbf001c, 0x8fa40018, 0x8fa50014, 0x27bd0020, 0x27bdff58, 0x0811a5b6, 0xafbf00a4]
    patch(0x5b45d0, struct.pack('<I', 0x27bdffe0), struct.pack('<%dI' % len(tramp), *tramp), 'P10 key-trace trampoline')
    patch(0x4696d0, struct.pack('<2I', 0x27bdff58, 0xafbf00a4), struct.pack('<2I', 0x0816d174, 0), 'P10 hook MenuBarAP::ProcessKey')
if not (os.environ.get('MC_NOPATCH') or os.environ.get('MC_KEYTRACE') or os.environ.get('MC_EXPERIMENTAL') or os.environ.get('MC_NOP11')):
    tramp = [0x80a20001, 0x24030003, 0x14430007, 0, 0x24020003, 0xa0a20001, 0x3c19005c, 0x27399888, 0x03200008, 0,
             0x27bdff58, 0x0811a5b6, 0xafbf00a4]
    patch(0x5b45d0, struct.pack('<I', 0x27bdffe0), struct.pack('<%dI' % len(tramp), *tramp), 'P11 home-key trampoline')
    patch(0x4696d0, struct.pack('<2I', 0x27bdff58, 0xafbf00a4), struct.pack('<2I', 0x0816d174, 0), 'P11 hook MenuBarAP::ProcessKey')
    # AbstractAP::ProcessKey case 3 is really the SETUP key (page index 5 = setup.rss). Use index 2 (HomeMenu_noDB.rss; table: 1 HomeMenu, 2 HomeMenu_noDB, 3-4 GuideMenu, 5 setup, 6 init wizard,
    # the page the boot code picks) so the rewritten command goes HOME. Setup stays reachable from the home menu.
    patch(0x5baad0, struct.pack('<I', 0x24050005), struct.pack('<I', 0x24050002), 'P11 case-3 page index 5 -> 2 (home)')
    # P12: make the keyboard able to SEND command 3: remote code "ESC[RM0143" (text-mode table, block at 0x43f608,
    # reached only for that code) yields 3 instead of 0x11. Command 3 is then HOME in every AP that passes unhandled
    # keys to AbstractAP::ProcessKey; the MenuBarAP trampoline above forwards 3 itself (its own case 3 is dead).
    patch(0x43f608, struct.pack('<I', 0x24020011), struct.pack('<I', 0x24020003), 'P12 remote code 0143 -> cmd 3 (HOME)')
if not os.environ.get('MC_NOPATCH') and not os.environ.get('MC_NOP13'):
    patch(0x46a520, struct.pack('<8I', 0x00401821, 0x8c620000, 0x2442000c, 0x8c590000, 0x00602021, 0x8fc500ac, 0x0320f809, 0),
          struct.pack('<8I', 0x1040000b, 0x00402021, 0x8c820000, 0x8c59000c, 0x8fc500ac, 0x0320f809, 0, 0), 'P13 null-safe hot-plug forward')
# P16 (2026-12-15): MPEG program streams (.mpg/.vob). mpeg_plugin_propertySetGet (InputMPEG.c:1765) asserts
# "outDataSize == sizeof(NAVAUDIOSTATUS)" (0x288) and aborts the app as soon as such a file is opened; the video
# player asks with a different size (the MKV plugin does not check). Drop the size test, keep the NULL test: the
# plugin only writes 8 + 40 bytes per audio stream. MC_NOP16=1 skips.
if not os.environ.get('MC_NOPATCH') and not os.environ.get('MC_NOP16'):
    patch(0xb0fac0, struct.pack('<I', 0x14620003), struct.pack('<I', 0), 'P16 InputMPEG audio-status size assert')
# P17 (2026-12-15): program/transport streams. CMPEG2InputPin::PrivateInfo case 0x22 (SET_ERROR_LEVEL, two longs)
# asserts "length == (sizeof(long)*2)" (CMPEG2InputPin.cpp:218); the MPEG/DTV demuxers pass a different length and the
# app aborts. Only the first two longs are used, so always take the "length ok" branch. MC_NOP17=1 skips.
if not os.environ.get('MC_NOPATCH') and not os.environ.get('MC_NOP17'):
    patch(0x9e6420, struct.pack('<I', 0x10e2000a), struct.pack('<I', 0x1000000a), 'P17 PrivateInfo error-level length assert')
# P18 (2026-12-15): transport streams with 188-byte packets. CDemuxMPEGTransport::Parse hands every buffer to a
# helper object at this+0x475c (vtable slot 6, with an optional key: a descrambler/capture hook) that this build never
# creates -> NULL dereference at 0xbe47c8 as soon as a .ts file is opened. Skip the hook (192-byte m2ts packets never
# took it). MC_NOP18=1 skips.
if not os.environ.get('MC_NOPATCH') and not os.environ.get('MC_NOP18'):
    patch(0xbe47c0, struct.pack('<I', 0x8fc20100), struct.pack('<I', 0x10000167), 'P18 TS demux: skip the missing packet hook')
    patch(0xbe47c4, struct.pack('<I', 0x8c42475c), struct.pack('<I', 0), 'P18 delay slot')
if not os.environ.get('MC_NOPATCH') and not os.environ.get('MC_NOP14'):
    magic = 0xae00 if os.environ.get('MC_MAGIC', '').lower() == 'ae' else 0xaf00
    for va in (0x68523c, 0x6855ac):
        patch(va, struct.pack('<I', 0x00002821), struct.pack('<I', 0x3c050000 | magic), 'P14 REFCLOCK[116] magic at %#x' % va)
# P15 (opt-in MC_P15=1): video FEED THROTTLE. CMPEG2InputPin::PrivateInfo (0x9e5e54), the DECODE case (param_2==0x17)
# fetches the 90kHz clock (FUN_00675024, stored sp+16) and commits each video ES chunk to the ring via
# FUN_009e7400 at 0x9e6734, with the frame PTS at sp+56/sp+60. We hook 0x9e670c -> a routine in the .data cave
# 0x01725490 that sleeps (FUN_0067a744 = usleep(ms*1000)) until realtime reaches the frame PTS, then jumps to the
# commit. Anchor word (clock-pts offset, set on 1st frame / re-set when |wait|>~5s) at 0x017259a0. This starves the
# decoder to 1x so video stops racing and does not EOS early -> audio plays the full clip. clock+pts both 90kHz;
# pts_lo = sp56|sp60 (high word is 0 for <13h/<47000s values, so OR picks the low word whatever the hi/lo order).
# Frame-counter pacer: the DECODE hook fires once per video frame, so pace to the content rate. State at
# 0x017259a0 (counter) and 0x017259a4 (clock0). expected = clock0 + counter*TPF (TPF=3000 ticks/frame=30fps);
# if realtime (clock, 90kHz) is behind expected, usleep the gap. Resets (counter=0,clock0=now) when drift
# exceeds ~5s (first frame / seek / replay). MC_P15_TPF overrides ticks-per-frame (3000=30fps, 1500=60fps).
if os.environ.get('MC_P15_FIXED') and not os.environ.get('MC_NOPATCH'):
    # Fixed-sleep pacer at the per-frame PTS command (param_2==1) hook 0x9e6080 (orig sw v0,64(sp)): sleep a fixed
    # ms per frame (no clock call -> no deadlock). If the PTS command is per-frame, ms=33 -> ~30fps = 1x.
    ms = int(os.environ.get('MC_P15_FIXED'))
    routine = [
        0xAFA20040,              # sw   v0,64(sp)   ; redo replaced store
        0x8FBC0020,              # lw   gp,32(sp)
        0x34040000 | (ms & 0xffff),  # ori a0,zero,ms
        0x0C19E9D1,              # jal  0x67a744    ; usleep(ms*1000)
        0x00000000,              # nop
        0x8FBC0020,              # lw   gp,32(sp)
        0x8EA40064,              # lw   a0,100(s5)  ; reload a0 for handler
        0x082799A2,              # j    0x9e6088    ; continue handler
        0x00000000,              # nop
    ]
    patch(0x01725490, b'\x00' * (4 * len(routine)), struct.pack('<%dI' % len(routine), *routine), 'P15 FIXED-sleep diagnostic (PTS hook)')
    patch(0x9e6080, struct.pack('<I', 0xafa20040), struct.pack('<I', 0x085c9524), 'P15 hook PTS (fixed diagnostic)')
elif os.environ.get('MC_P15') and not os.environ.get('MC_NOPATCH'):
    # Frame-counter pacer at the (safe-to-sleep) DECODE hook 0x9e670c. clock at sp+16 (90kHz). Count DECODE hits,
    # pace to expected = clock0 + counter*TPF; sleep the deficit. Reset only when |wait| > ~16s (first frame / seek
    # / replay) - the old 5.1s threshold reset the pacing mid-catch-up. TPF ticks/frame (3000=30fps) via MC_P15_TPF.
    tpf = int(os.environ.get('MC_P15_TPF', '3000'))
    routine = [
        0x8FA80010,              # lw   t0,16(sp)        ; clock
        0x3C0A0172,              # lui  t2,0x172
        0x8D4B59A0,              # lw   t3,0x59a0(t2)    ; counter
        0x8D4959A4,              # lw   t1,0x59a4(t2)    ; clock0
        0x34000C00 | (tpf & 0xffff),  # ori t4,zero,TPF
        0x016C0019,              # multu t3,t4
        0x00006812,              # mflo t5
        0x012D6821,              # addu t5,t1,t5         ; expected = clock0 + counter*TPF
        0x01A86023,              # subu t4,t5,t0         ; wait = expected - clock
        0x000C77C3,              # sra  t6,t4,31
        0x018E7826,              # xor  t7,t4,t6
        0x01EE7823,              # subu t7,t7,t6         ; abs(wait)
        0x3C180016,              # lui  t8,0x16          ; 0x160000 (~16s)
        0x01F8C02B,              # sltu t8,t7,t8
        0x17000006,              # bnez t8,NORESET(+0x54)
        0x00000000,              # nop
        0xAD4859A4,              # sw   t0,0x59a4(t2)    ; reset: clock0 = now
        0xAD4059A0,              # sw   zero,0x59a0(t2)  ; counter = 0
        0x00005821,              # move t3,zero
        0x00006021,              # move t4,zero          ; wait = 0
        0x00000000,              # nop
        0x256B0001,              # NORESET: addiu t3,t3,1 ; counter++
        0xAD4B59A0,              # sw   t3,0x59a0(t2)
        0x19800006,              # blez t4,DONE(+0x78)
        0x00000000,              # nop
        0x340F005A,              # ori  t7,zero,90
        0x018F001B,              # divu zero,t4,t7
        0x00002012,              # mflo a0
        0x0C19E9D1,              # jal  0x67a744         ; usleep(ms*1000)
        0x00000000,              # nop
        0x8FBC0020,              # DONE: lw gp,32(sp)
        0x082799CD,              # j    0x9e6734         ; commit
        0x00000000,              # nop
    ]
    patch(0x01725490, b'\x00' * (4 * len(routine)), struct.pack('<%dI' % len(routine), *routine), 'P15 frame-pacer routine (.data cave)')
    patch(0x9e670c, struct.pack('<I', 0x3c040149), struct.pack('<I', 0x085c9524), 'P15 hook video feed throttle')
open(p, 'wb').write(d)
