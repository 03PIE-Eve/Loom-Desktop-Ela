"""Rebuild the Ela desktop's first-party fallback images."""

from pathlib import Path
from random import Random

from PIL import Image, ImageDraw


OUTPUT = Path(__file__).resolve().parents[1] / "third_party/ela/ElaWidgetTools/Image"


def avatar():
    size = 480
    image = Image.new("RGBA", (size, size))
    draw = ImageDraw.Draw(image)
    draw.ellipse((8, 8, 472, 472), fill="#27384e")
    draw.ellipse((178, 111, 302, 235), fill="#d7e3f0")
    draw.rounded_rectangle((116, 260, 364, 371), 55, fill="#d7e3f0")
    image.resize((160, 160), Image.Resampling.LANCZOS).save(OUTPUT / "DefaultAvatar.png")


def mica():
    width, height = 480, 270
    image = Image.new("RGB", (width, height))
    colors = []
    for y in range(height):
        for x in range(width):
            position = (x / (width - 1) + y / (height - 1)) / 2
            cool = max(0, 1 - 3 * abs(position - 0.4))
            colors.append((int(121 - 24 * cool), int(132 + 3 * cool), int(155 + 22 * cool)))
    image.putdata(colors)
    image.save(OUTPUT / "MicaBase.png", optimize=True)


def noise():
    size = 128
    image = Image.new("RGBA", (size, size))
    random = Random(13)
    data = []
    for _ in range(size * size):
        value = random.choice((0, 255))
        data.append((value, value, value, random.randrange(32)))
    image.putdata(data)
    image.save(OUTPUT / "noise.png", optimize=True)


if __name__ == "__main__":
    avatar()
    mica()
    noise()
