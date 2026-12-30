"""Порівняння знімків кадрів PC-еталону (hm_sdl) і PS2-рендера (hm_gssim / PCSX2).

    python3 -I tools/cmp_shots.py PC.ppm PS2.ppm            — PS2 640×448 з letterbox 1.6× (смуга зверху 19.2 px)
    python3 -I tools/cmp_shots.py PC.ppm PS2.ppm --same     — однакова геометрія (два знімки hm_gssim)

Виводить середню |різницю| по каналах (0..255) і частку пікселів з різницею > 32.
"""
import sys
from PIL import Image, ImageChops, ImageStat


def main():
    pc = Image.open(sys.argv[1]).convert("RGB")
    ps2 = Image.open(sys.argv[2]).convert("RGB")
    if "--same" not in sys.argv:
        oy = 19.2
        h = round(768 * 640 / 1200)
        ps2 = ps2.crop((0, round(oy), 640, round(oy) + h)).resize(pc.size)
    d = ImageChops.difference(pc, ps2)
    hist = d.convert("L").histogram()
    n = sum(hist)
    print("середня |різниця| R,G,B = %s; частка пікселів > 32: %.4f; bbox різниці %s"
          % ([round(m, 2) for m in ImageStat.Stat(d).mean], sum(hist[33:]) / n, d.getbbox()))


if __name__ == "__main__":
    main()
