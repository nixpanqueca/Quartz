s = open('/tmp/screen.ppm', 'rb').read()
parts = s.split(b'\n', 3)
w, h = map(int, parts[1].split())
px = parts[3]
print('screen', w, 'x', h)


def get(x, y):
    i = (y * w + x) * 3
    return (px[i], px[i + 1], px[i + 2])


for pt in [(5, 5), (100, 5), (400, 200)]:
    print('pixel', pt, '=', get(*pt))
