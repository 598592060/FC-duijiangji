#!/usr/bin/env python3
"""Convert real LVGL host-renderer RGB565 frames to reviewable PNGs."""
import struct
from pathlib import Path
from PIL import Image, ImageDraw

root=Path(__file__).resolve().parents[1]/'build/ui-preview'
names=['home','home-battery','home-ap','transmit','receive','offline','wan','settings','settings-cycle','settings-extra','rooms','room-editor','upgrade','lan','group','history','nickname','transmit-no-peer','button-test','button-test-down','button-test-ok','button-test-done','button-test-return','locked','low-battery','audio-settings']
sheet=Image.new('RGB',(len(names)*264,370),'#e7edf4')
draw=ImageDraw.Draw(sheet)
for i,name in enumerate(names):
    f=root/(name+'.rgb565')
    pixels=struct.unpack('<76800H',f.read_bytes())
    rgb=bytes(c for v in pixels for c in (((v>>11)&31)*255//31,((v>>5)&63)*255//63,(v&31)*255//31))
    image=Image.frombytes('RGB',(240,320),rgb)
    image.save(f.with_suffix('.png'))
    sheet.paste(image,(i*264+12,36)); draw.text((i*264+12,10),name,fill='black')
sheet.save(root/'screens.png')
print(f'Converted {len(names)} LVGL frames at {root}')
