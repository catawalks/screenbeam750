#!/usr/bin/env python3
# Package our kernel for the stock secure bootloader:
#   pad vmlinux.bin to 16B -> AES-128-CBC encrypt (gKIMG, IV=0) -> v01 VERONA table.
# Outputs the table image and the encrypted-kernel image + a write plan.
import struct, subprocess, os, sys

# usage: package_kernel.py <vmlinux.bin> <output-dir>
if len(sys.argv) != 3:
    sys.exit("usage: package_kernel.py <vmlinux.bin> <output-dir>")
KERNEL   = sys.argv[1]
OUTDIR   = sys.argv[2]
GKIMG    = "d23e6278f4ed8d61be4418d34e078309"
TABLE_OFF   = 0x1000000      # VERONA table NAND offset
HDR_PAD     = 0x20000        # 'paddings' = header region size before kernel
KERNEL_OFF  = TABLE_OFF + HDR_PAD   # 0x1020000
BOOT_RSV    = 0x1000000      # boot_reserved_size (bootcode12M + factory4M)
ERASE       = 0x20000
TARGET      = 0x80100000

os.makedirs(OUTDIR, exist_ok=True)
k = open(KERNEL, "rb").read()
pad = (-len(k)) % 16
kp = k + b"\x00"*pad
print("kernel %d bytes, padded +%d -> %d (0x%x)" % (len(k), pad, len(kp), len(kp)))

# AES-128-CBC encrypt, key=gKIMG as-is, IV=0, no padding (len is 16x)
tmp_in = os.path.join(OUTDIR, "_kpad.bin"); open(tmp_in,"wb").write(kp)
enc_out = os.path.join(OUTDIR, "kernel_enc.bin")
subprocess.check_call(["openssl","enc","-aes-128-cbc","-e","-K",GKIMG,
                       "-iv","00000000000000000000000000000000","-nopad",
                       "-in",tmp_in,"-out",enc_out])
enc = open(enc_out,"rb").read()
assert len(enc) == len(kp)
os.remove(tmp_in)

klen   = len(kp)
kpadsz = (klen + ERASE - 1) & ~(ERASE-1)      # block-aligned allocation
off_field = KERNEL_OFF                          # golinux: image = table_base + (off - BOOT_RSV); table@TABLE_OFF

# fw_desc_entry_v1_t (32B), big-endian multibyte
def fw_entry():
    b  = bytes([2, 0])                          # type=KERNEL(2), flags=0 (lzma=0,ro=0)
    b += struct.pack(">I", 0)                   # version
    b += struct.pack(">I", TARGET)              # target_addr
    b += struct.pack(">I", off_field)           # offset
    b += struct.pack(">I", klen)                # length
    b += struct.pack(">I", kpadsz)              # paddings (alloc size)
    b += struct.pack(">I", 0)                   # checksum (stock kernel uses 0 -> not verified)
    b += b"\x00"*6                              # reserved_1[6]
    assert len(b)==32, len(b); return b

# part_desc_entry_v1_t (48B)
def part_entry():
    b  = bytes([1, 0])                          # type=PART_TYPE_FW(1), flags=0
    b += struct.pack(">I", kpadsz)              # length
    b += bytes([1, 2])                          # fw_count=1, fw_type=KERNEL(2)
    b += b"\x00"*8                              # reserved_1[8]
    b += b"\x00"*32                             # mount_point[32]
    assert len(b)==48, len(b); return b

part_list = part_entry()
fw_list   = fw_entry()
# fw_desc_table_v1_t (32B): sig[8],checksum u32,version u8,reserved[7],paddings,part_list_len,fw_list_len
hdr  = b"VERONA__"
hdr += struct.pack(">I", 0)                     # checksum placeholder
hdr += bytes([0x01]) + b"\x00"*7                # version=1, reserved[7]
hdr += struct.pack(">I", HDR_PAD)               # paddings
hdr += struct.pack(">I", len(part_list))        # part_list_len=48
hdr += struct.pack(">I", len(fw_list))          # fw_list_len=32
assert len(hdr)==32, len(hdr)

blob = hdr + part_list + fw_list
# checksum = sum of bytes from offset 12 (version) to end of lists
csum = sum(blob[12:]) & 0xffffffff
blob = blob[:8] + struct.pack(">I", csum) + blob[12:]
print("table checksum = 0x%08x over %d bytes" % (csum, len(blob)-12))

table_out = os.path.join(OUTDIR, "verona_table.bin")
open(table_out,"wb").write(blob)

print("\n=== WRITE PLAN (to /dev/mtdblock/disc, i.e. full NAND) ===")
print("  table : %d bytes  -> NAND 0x%08x" % (len(blob), TABLE_OFF))
print("  kernel: %d bytes  -> NAND 0x%08x .. 0x%08x" % (len(enc), KERNEL_OFF, KERNEL_OFF+len(enc)))
print("  kernel alloc (paddings) = 0x%x (%d blocks of 0x%x)" % (kpadsz, kpadsz//ERASE, ERASE))
print("  outputs: %s , %s" % (table_out, enc_out))
# sanity: decrypt first block back and show
dec = subprocess.run(["openssl","enc","-aes-128-cbc","-d","-K",GKIMG,
                      "-iv","00000000000000000000000000000000","-nopad"],
                     input=enc[:64], capture_output=True).stdout
print("  self-check: enc->dec first16 = %s  (kernel first16 = %s)" %
      (dec[:16].hex(), kp[:16].hex()))
print("  MATCH" if dec[:16]==kp[:16] else "  MISMATCH!!")
