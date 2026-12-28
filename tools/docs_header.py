#!/usr/bin/env python3
"""The look every Markdown page shares: a banner with Hexley and a line of links.

  docs_header.py            rewrite the header of every page
  docs_header.py --check    fail if a page has another header (used in CI)
  docs_header.py --images SCREENS   redraw assets/docs from boot, login, desktop
                                    and terminal .ppm or .png screenshots
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
START, END = "<!-- cabecalho -->", "<!-- /cabecalho -->"
# PureDarwin's seven stripes, left to right, as on the boot screen
STRIPES = ["#ffffff", "#ffe36e", "#70d8f5", "#7ee081", "#b88cf0", "#f0605a", "#4f74e8"]
LINKS = [("Início", "README.md"), ("Catálogo", "docs/catalog.md"),
         ("Auditoria", "docs/implementation-audit.md"), ("Placas", "docs/device-support.md"),
         ("Testes", "docs/qemu-boot-evidence.md"), ("Arquitetura", "architecture.md"),
         ("Pendências", "docs/backlog.md")]
SHOTS = [("boot", "Partida"), ("login", "Login"), ("desktop", "Área de trabalho")]


def pages():
    yield "README.md"
    yield "architecture.md"
    for name in sorted(os.listdir(os.path.join(ROOT, "docs"))):
        if name.endswith(".md"):
            yield "docs/" + name


def header(page):
    def to(path):
        return os.path.relpath(path, os.path.dirname(page) or ".")
    links = " · ".join(f"<b>{name}</b>" if path == page else f'<a href="{to(path)}">{name}</a>'
                       for name, path in LINKS)
    lines = [START, '<p align="center">',
             f'  <a href="{to("README.md")}"><img src="{to("assets/docs/banner.png")}" width="100%" '
             'alt="Hexley e as sete listras do PureDarwin 2026 para Raspberry Pi 2, 3 e 3B+"></a>',
             "</p>", f'<p align="center">{links}</p>']
    if page == "README.md":
        cells = "".join(
            f'\n    <td width="33%" align="center"><a href="assets/docs/{name}.png">'
            f'<img src="assets/docs/{name}.png" alt="{title}"></a><br><sub><b>{title}</b></sub></td>'
            for name, title in SHOTS)
        lines += ["<table>", f"  <tr>{cells}", "  </tr>", "</table>",
                  '<p align="center"><sub>Telas da imagem atual no emulador, com o DTB do Pi 3B+.</sub></p>']
    return "\n".join(lines + [END]) + "\n\n"


def with_header(page, text):
    text = re.sub(re.escape(START) + ".*?" + re.escape(END) + "\n*", "", text, flags=re.S)
    return header(page) + text


def images(folder):
    from PIL import Image, ImageDraw, ImageFilter, ImageFont
    out = os.path.join(ROOT, "assets/docs")

    def screen(name):
        for kind in (".png", ".ppm"):
            path = os.path.join(folder, name + kind)
            if os.path.exists(path):
                return Image.open(path).convert("RGB")
        raise SystemExit(f"no {name} screenshot in {folder}")

    for name, source in (("boot", "boot"), ("login", "login"), ("desktop", "terminal")):
        screen(source).resize((1280, 720), Image.LANCZOS).save(os.path.join(out, name + ".png"), optimize=True)

    width, height = 1600, 340
    banner = Image.new("RGB", (width, height), "#0b0b10")
    draw = ImageDraw.Draw(banner)
    # the desktop's picture fades in from the right, behind Hexley
    art = screen("desktop").resize((1000, 562), Image.LANCZOS).crop((0, 0, 1000, height))
    art = art.filter(ImageFilter.MedianFilter(17))  # takes the mouse pointer out
    fade = Image.linear_gradient("L").rotate(90).resize((1000, height))
    banner.paste(art, (600, 0), fade)
    hexley = Image.open(os.path.join(out, "hexley.png")).convert("RGBA")
    banner.paste(hexley, (width - hexley.width - 90, 34), hexley)

    def font(size, bold):
        return ImageFont.truetype("DejaVuSans-Bold.ttf" if bold else "DejaVuSans.ttf", size)
    draw.text((80, 70), "PureDarwin 2026", "#ffffff", font(76, True))
    draw.text((84, 170), "Raspberry Pi 2 v1.2  ·  3B  ·  3B+", STRIPES[1], font(34, True))
    draw.text((84, 224), "Darwin 25.5.0  ·  XNU 12377.121.6  ·  IOKit  ·  AppKit", STRIPES[2], font(26, False))
    for i, color in enumerate(STRIPES):
        draw.rectangle((i * width // 7, height - 14, (i + 1) * width // 7 - 1, height), color)
    banner.save(os.path.join(out, "banner.png"), optimize=True)


def main():
    if sys.argv[1:2] == ["--images"]:
        images(sys.argv[2])
        return 0
    wrong = []
    for page in pages():
        path = os.path.join(ROOT, page)
        with open(path, encoding="utf-8") as file:
            text = file.read()
        new = with_header(page, text)
        if new != text:
            wrong.append(page)
            if "--check" not in sys.argv:
                with open(path, "w", encoding="utf-8") as file:
                    file.write(new)
    print("\n".join(wrong) or "every page has the shared header")
    return 1 if wrong and "--check" in sys.argv else 0


if __name__ == "__main__":
    sys.exit(main())
