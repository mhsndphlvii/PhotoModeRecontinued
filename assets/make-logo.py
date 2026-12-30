"""Puts assets/logo.png into the plugin, as logo.h. Needs Pillow. Run from the project's folder."""
import io
from PIL import Image
im = Image.open("assets/logo.png").convert("RGBA")
im = im.resize((800, round(im.height * 800 / im.width)), Image.LANCZOS)
b = io.BytesIO(); im.quantize(255, method=Image.Quantize.FASTOCTREE).save(b, "PNG", optimize=True); b = b.getvalue()
with open("logo.h", "w", newline="\n") as f:
    f.write("// Made by assets/make-logo.py from assets/logo.png.\n#pragma once\nconstexpr float logoShape=%d.f/%d;\nconstexpr unsigned char logoPng[]={\n" % im.size)
    for i in range(0, len(b), 32): f.write(",".join(map(str, b[i:i + 32])) + ",\n")
    f.write("};\n")
print(im.size, len(b))
