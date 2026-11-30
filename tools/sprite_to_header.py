#!/usr/bin/env python3
import sys
from PIL import Image

def main():
    if len(sys.argv) != 4:
        print("usage: sprite_to_header.py <src> <out.h> <target_height>", file=sys.stderr)
        return 1
    src, out, th = sys.argv[1], sys.argv[2], int(sys.argv[3])
    im = Image.open(src).convert("RGBA")
    w, h = im.size
    tw = max(1, round(w * th / h))
    im = im.resize((tw, th), Image.LANCZOS)
    data = im.tobytes()
    with open(out, "w") as f:
        f.write("/* auto-generated, do not edit */\n")
        f.write("#ifndef SAYORI_SPRITE_H\n#define SAYORI_SPRITE_H\n")
        f.write(f"#define SPRITE_W {tw}\n#define SPRITE_H {th}\n")
        f.write(f"static const unsigned char SPRITE_RGBA[{len(data)}] = {{\n")
        for i in range(0, len(data), 16):
            chunk = data[i:i+16]
            f.write("  " + ",".join(str(b) for b in chunk) + ",\n")
        f.write("};\n#endif\n")
    return 0

if __name__ == "__main__":
    sys.exit(main())
