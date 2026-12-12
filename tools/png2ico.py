# PNG -> .ico holding that PNG as its one image (Windows Vista and later read these).
# make runs it for media/icon.ico; usage: python3 tools/png2ico.py in.png out.ico
import struct, sys
png = open(sys.argv[1], 'rb').read()
w, h = struct.unpack('>II', png[16:24])
out = struct.pack('<HHH', 0, 1, 1) + struct.pack('<BBBBHHII', w % 256, h % 256, 0, 0, 1, 32, len(png), 22) + png
open(sys.argv[2], 'wb').write(out)
