# png_pixels.py file.png y x...: the colors (rrggbb) of pixels in row y of an indexed PNG screenshot
import sys, zlib, struct
d = open(sys.argv[1], 'rb').read()[8:]
ch, idat = {}, b''
while d:
    n, t = struct.unpack('>I4s', d[:8])
    if t == b'IDAT': idat += d[8:8 + n]
    else: ch[t] = d[8:8 + n]
    d = d[12 + n:]
w = struct.unpack('>I', ch[b'IHDR'][:4])[0]
y = int(sys.argv[2])
row = zlib.decompress(idat)[y * (w + 1) + 1:][:w]
pl = ch[b'PLTE']
print(' '.join('%02x%02x%02x' % tuple(pl[3 * row[int(x)]:3 * row[int(x)] + 3]) for x in sys.argv[3:]))
