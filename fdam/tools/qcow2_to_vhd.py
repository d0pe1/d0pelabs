"""Convert a qcow2 disk image (e.g. an Ubuntu cloud image) to a fixed VHD that Hyper-V can attach.

Usage: python qcow2_to_vhd.py IN.qcow2 OUT.vhd

Standard library only. Handles qcow2 v2/v3 with zlib-compressed or plain clusters, no backing file, no
encryption, no extended L2, no zstd. The output is the raw disk followed by a 512-byte VHD footer (a "fixed"
VHD); convert it to a dynamic VHDX with Convert-VHD afterwards. Read-only on IN.
"""
import struct
import sys
import time
import uuid
import zlib


def read_qcow2(path, out):
    with open(path, "rb") as f:
        h = f.read(112)
        magic, version, backing_off, _, cluster_bits, size, crypt, l1_size, l1_off = struct.unpack(">4sIQIIQIIQ", h[:48])
        if magic != b"QFI\xfb":
            sys.exit("not a qcow2 file")
        if backing_off or crypt:
            sys.exit("backing files and encryption are not supported")
        if version >= 3:
            incompat = struct.unpack(">Q", h[72:80])[0]
            hdr_len = struct.unpack(">I", h[100:104])[0]
            if incompat & ~0b1011:  # bits 0 dirty, 1 corrupt, 3 compression type; bit 2 external data, 4 extended L2
                sys.exit(f"unsupported incompatible features 0x{incompat:x}")
            if hdr_len > 104 and h[104] != 0:
                sys.exit("zstd compression is not supported")
        cs = 1 << cluster_bits
        f.seek(l1_off)
        l1 = struct.unpack(f">{l1_size}Q", f.read(8 * l1_size))
        per_l2 = cs // 8
        x = 62 - (cluster_bits - 8)
        out.truncate(size)
        written = 0
        for i, l1e in enumerate(l1):
            l2_off = l1e & 0x00FFFFFFFFFFFE00
            if not l2_off:
                continue
            f.seek(l2_off)
            l2 = struct.unpack(f">{per_l2}Q", f.read(cs))
            for j, e in enumerate(l2):
                vaddr = (i * per_l2 + j) * cs
                if vaddr >= size:
                    break
                if e & (1 << 62):  # compressed cluster: raw deflate
                    host = e & ((1 << x) - 1)
                    nsec = ((e >> x) & ((1 << (cluster_bits - 8)) - 1)) + 1
                    f.seek(host)
                    data = zlib.decompressobj(-15).decompress(f.read(nsec * 512 - (host & 511)))[:cs]
                else:
                    host = e & 0x00FFFFFFFFFFFE00
                    if (e & 1) or not host:  # zero flag or unallocated: leave the hole
                        continue
                    f.seek(host)
                    data = f.read(cs)
                out.seek(vaddr)
                out.write(data[: size - vaddr])
                written += len(data)
        return size, written


def chs(size):
    total = min(size // 512, 65535 * 16 * 255)
    if total >= 65535 * 16 * 63:
        spt, heads = 255, 16
        cth = total // spt
    else:
        spt = 17
        cth = total // spt
        heads = max((cth + 1023) // 1024, 4)
        if cth >= heads * 1024 or heads > 16:
            spt, heads = 31, 16
            cth = total // spt
        if cth >= heads * 1024:
            spt, heads = 63, 16
            cth = total // spt
    return cth // heads, heads, spt


def footer(size):
    c, h, s = chs(size)
    ts = int(time.time()) - 946684800  # seconds since 2000-01-01 UTC
    f = bytearray(struct.pack(">8sIIQI4sI4sQQHBBII16sB", b"conectix", 2, 0x00010000, 0xFFFFFFFFFFFFFFFF, ts,
                              b"py  ", 0x00010000, b"Wi2k", size, size, c, h, s, 2, 0, uuid.uuid4().bytes, 0))
    f += bytes(512 - len(f))
    struct.pack_into(">I", f, 64, ~sum(f) & 0xFFFFFFFF)
    return bytes(f)


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    with open(sys.argv[2], "wb") as out:
        size, written = read_qcow2(sys.argv[1], out)
        out.seek(size)
        out.write(footer(size))
    print(f"virtual size {size} bytes, {written} bytes of data, fixed VHD written")


if __name__ == "__main__":
    main()
