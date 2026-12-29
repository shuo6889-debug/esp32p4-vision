"""可选。python tools/font.py C:/Windows/Fonts/NotoSansSC-VF.ttf 重新生成内嵌点阵。依赖 Pillow、fonttools。"""
import struct
import sys
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont
from fontTools.ttLib import TTFont

# 24x24，2bpp；ASCII 使用 12 像素行进，其他字符 24 像素。按码位二分查找。
path = sys.argv[1]
cmap = TTFont(path).getBestCmap()
ranges = [(32,126),(0xa0,0xff),(0x2000,0x206f),(0x2100,0x22ff),
          (0x2460,0x25ff),(0x3000,0x30ff),(0x4e00,0x9fff),(0xff01,0xff60)]
codes = [cp for a,b in ranges for cp in range(a,b+1) if cp in cmap]
out = Path(__file__).resolve().parents[1]/'main/glyphs.bin'
font = ImageFont.truetype(path, 22)
font.set_variation_by_axes([500])
latin = ImageFont.truetype(path, 17)
latin.set_variation_by_axes([550])
lut = [(x+42)//85 for x in range(256)]
with out.open("wb") as fp:
    fp.write(struct.pack('<I',len(codes)))
    fp.write(struct.pack('<%dH'%len(codes),*codes))
    for cp in codes:
        im = Image.new('L',(24,24))
        c = chr(cp)
        if cp < 128:
            w = round(latin.getlength(c))
            sub = Image.new('L',(max(12,w),24))
            ImageDraw.Draw(sub).text((max(w,12)//2,18),c,font=latin,anchor='ms',fill=255)
            im.paste(sub.resize((12,24)))
        else:
            ImageDraw.Draw(im).text((12,20),c,font=font,anchor='ms',fill=255)
        d = im.point(lut).tobytes()
        fp.write(bytes(d[i]*64+d[i+1]*16+d[i+2]*4+d[i+3] for i in range(0,576,4)))
print(len(codes), out.stat().st_size)
