import struct

d = open('disk/system/Backgrounds/placeholder1.png', 'rb').read()
w, h = struct.unpack('>II', d[16:24])
print('dims', w, 'x', h, '=', w * h, 'pixels')
