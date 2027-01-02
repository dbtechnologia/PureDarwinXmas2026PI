#!/usr/bin/env python3
"""The look every Markdown page shares: a banner with Hexley, a menu, and links that look like buttons.

github.com drops CSS, so there a button is <kbd> inside the link, the screenshots are images in a line that breaks
by itself, and a narrow screen gets its own banner. The site (_layouts/default.html, assets/docs/site.css) has the
full responsive layout and leaves this header out.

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
         ("Kernel", "docs/kernel-functions.md"), ("Testes", "docs/qemu-boot-evidence.md"), ("Arquitetura", "architecture.md"),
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
    links = "\n  ".join(f"<kbd><b>{name}</b></kbd>" if path == page else f'<a href="{to(path)}"><kbd>{name}</kbd></a>'
                        for name, path in LINKS)
    lines = [START, '<p align="center">',
             f'  <a href="{to("README.md")}"><picture>'
             f'<source media="(max-width: 600px)" srcset="{to("assets/docs/banner-small.png")}">'
             f'<img src="{to("assets/docs/banner.png")}" width="100%" '
             'alt="Hexley e as sete listras do PureDarwin 2026 para Raspberry Pi 2, 3 e 3B+"></picture></a>',
             "</p>", f'<p align="center">\n  {links}\n</p>']
    if page == "README.md":
        # 270 fits three side by side on a computer and one under the other on a phone
        shots = "\n  ".join(f'<a href="assets/docs/{name}.png"><img src="assets/docs/{name}.png" width="270" '
                            f'alt="{title}"></a>' for name, title in SHOTS)
        lines += [f'<p align="center">\n  {shots}\n</p>',
                  '<p align="center"><sub>Partida, login e área de trabalho da imagem atual no emulador, '
                  'com o DTB do Pi 3B+.</sub></p>']
    return "\n".join(lines + [END]) + "\n\n"


def buttons(text):
    """Every Markdown link outside of code becomes a button."""
    parts = re.split(r"(^```.*?^```[^\n]*$)", text, flags=re.S | re.M)
    link = re.compile(r"(?<!!)\[(?!<kbd>|!\[)([^\[\]\n]+)\](\([^()\s]*(?:\([^()\s]*\)[^()\s]*)*\))")
    return "".join(part if i % 2 else link.sub(r"[<kbd>\1</kbd>]\2", part) for i, part in enumerate(parts))


def with_header(page, text):
    text = re.sub(re.escape(START) + ".*?" + re.escape(END) + "\n*", "", text, flags=re.S)
    return header(page) + buttons(text)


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

    hexley = Image.open(os.path.join(out, "hexley.png")).convert("RGBA")
    # the desktop's picture fades in from the right, behind Hexley
    art = screen("desktop").filter(ImageFilter.MedianFilter(17))  # takes the mouse pointer out

    def font(size, bold):
        return ImageFont.truetype("DejaVuSans-Bold.ttf" if bold else "DejaVuSans.ttf", size)

    def banner(name, width, height, mascot, at, lines):
        picture = Image.new("RGB", (width, height), "#0b0b10")
        draw = ImageDraw.Draw(picture)
        side = width * 5 // 8
        fade = Image.linear_gradient("L").rotate(90).resize((side, height))
        cover = art.resize((max(side, height * 16 // 9), max(side * 9 // 16, height)), Image.LANCZOS)
        picture.paste(cover.crop((0, 0, side, height)), (width - side, 0), fade)
        small = hexley.resize((hexley.width * mascot // hexley.height, mascot), Image.LANCZOS)
        picture.paste(small, (width - small.width - at[0], at[1]), small)
        for place, words, color, size, bold in lines:
            draw.text(place, words, color, font(size, bold))
        for i, color in enumerate(STRIPES):
            draw.rectangle((i * width // 7, height - height // 24, (i + 1) * width // 7 - 1, height), color)
        picture.save(os.path.join(out, name), optimize=True)

    banner("banner.png", 1600, 340, hexley.height, (90, 34), [
        ((80, 70), "PureDarwin 2026", "#ffffff", 76, True),
        ((84, 170), "Raspberry Pi 2 v1.2  ·  3B  ·  3B+", STRIPES[1], 34, True),
        ((84, 224), "Darwin 25.5.0  ·  XNU 12377.121.6  ·  IOKit  ·  AppKit", STRIPES[2], 26, False)])
    banner("banner-small.png", 800, 420, 250, (24, 130), [
        ((36, 30), "PureDarwin 2026", "#ffffff", 74, True),
        ((38, 150), "Raspberry Pi", STRIPES[1], 48, True),
        ((38, 212), "2 v1.2 · 3B · 3B+", STRIPES[1], 48, True),
        ((38, 310), "Darwin 25.5.0", STRIPES[2], 40, False)])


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
