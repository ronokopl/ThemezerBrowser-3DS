"""Decode HOME Menu badge extdata (BadgeData.dat + BadgeMngFile.dat) into a contact sheet PNG, to check an install."""
import struct, sys
from PIL import Image

def tidx(x, y, tpr):
    return (y // 8) * tpr * 64 + (x // 8) * 64 + ((y >> 2) & 1) * 32 + ((x >> 2) & 1) * 16 + ((y >> 1) & 1) * 8 + ((x >> 1) & 1) * 4 + (y & 1) * 2 + (x & 1)

def main(d, m, out):
    data = open(d, 'rb').read(); mng = open(m, 'rb').read()
    sets, badges = struct.unpack_from('<II', mng, 4)
    print('sets', sets, 'badges', badges, 'nnid', hex(struct.unpack_from('<I', mng, 0x1C)[0]))
    for s in range(sets):
        e = mng[0xA028 + s * 0x30:0xA028 + (s + 1) * 0x30]
        sid, sidx, _, cnt, qty, first = struct.unpack_from('<IIIIII', e, 0x10)
        name = data[s * 0x8A0:s * 0x8A0 + 0x8A].decode('utf-16le').split('\0')[0]
        print(f'set {sid} "{name}" count={cnt} first={first}')
    n = min(badges, 48)
    sheet = Image.new('RGBA', (8 * 68, ((n + 7) // 8) * 100), (40, 40, 40, 255))
    for i in range(n):
        base = 0x318F80 + i * 0x2800
        im = Image.new('RGBA', (64, 64))
        for y in range(64):
            for x in range(64):
                k = tidx(x, y, 8)
                c = struct.unpack_from('<H', data, base + k * 2)[0]
                a = (data[base + 0x2000 + k // 2] >> (4 * (x & 1))) & 15
                im.putpixel((x, y), ((c >> 11) << 3, ((c >> 5) & 63) << 2, (c & 31) << 3, a * 17))
        sheet.alpha_composite(im, ((i % 8) * 68 + 2, (i // 8) * 100 + 2))
        b = 0xCDCF80 + i * 0xA00
        im2 = Image.new('RGBA', (32, 32))
        for y in range(32):
            for x in range(32):
                k = tidx(x, y, 4)
                c = struct.unpack_from('<H', data, b + k * 2)[0]
                a = (data[b + 0x800 + k // 2] >> (4 * (x & 1))) & 15
                im2.putpixel((x, y), ((c >> 11) << 3, ((c >> 5) & 63) << 2, (c & 31) << 3, a * 17))
        sheet.alpha_composite(im2, ((i % 8) * 68 + 18, (i // 8) * 100 + 66))
    sheet.save(out)
    print('badge 0 name:', data[0x35E80:0x35E80 + 0x8A].decode('utf-16le').split('\0')[0])

if __name__ == '__main__':
    main(*sys.argv[1:4])
