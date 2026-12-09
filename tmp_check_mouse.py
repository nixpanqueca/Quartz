s = open('/tmp/screen.ppm', 'rb').read()
parts = s.split(b'\n', 3)
w, h = map(int, parts[1].split())
px = parts[3]
print('screen', w, 'x', h)

whites = []
for y in range(h):
    for x in range(w):
        i = (y * w + x) * 3
        if px[i] == 255 and px[i + 1] == 255 and px[i + 2] == 255:
            whites.append((x, y))

print('white pixels:', len(whites))
if whites:
    xs = [p[0] for p in whites]
    ys = [p[1] for p in whites]
    print('bounding box: x', min(xs), '..', max(xs), ' y', min(ys), '..', max(ys))
    print('sample:', whites[:10])
