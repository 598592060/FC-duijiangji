#!/usr/bin/env python3
"""Native 20/30/32px 4bpp LVGL 9 font subsets from licensed Noto Sans SC.

Requires Pillow 12.3.0 and fonttools 4.60.1. No system font is used.
Glyphs have independent byte-aligned starts and tightly packed bitmap rows.
"""
import sys
import hashlib
import json
import re
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont
from fontTools.ttLib import TTFont

ROOT=Path(__file__).resolve().parents[1]
FONT=ROOT/'assets/fonts/NotoSansSC-wght.ttf'
SIZE=int(sys.argv[1])
LINE_HEIGHT={20:24,30:32,32:36}[SIZE]
BASELINE={20:4,30:5,32:6}[SIZE]
OUTPUT=ROOT/f'assets/fonts/intercom_native_{SIZE}.c'

def inventory():
    source=(ROOT/'main/intercom_ui.c').read_text(encoding='utf-8')
    text=''.join(re.findall(r'"((?:[^"\\]|\\.)*)"',source))
    return sorted(set(range(32,127)) | {ord(c) for c in text if ord(c)>127})

def main():
    points=inventory() if SIZE==30 else list(range(32,127))
    cmap=TTFont(FONT).getBestCmap()
    missing=[p for p in points if p not in cmap]
    if missing: raise SystemExit(f'Missing source glyphs: {missing}')
    font=ImageFont.truetype(str(FONT),SIZE)
    font.set_variation_by_axes([500])
    bitmap=[]; descriptors=['    {0},']; preview=Image.new('RGB',(640,((len(points)+15)//16)*44),'#101b29')
    draw_preview=ImageDraw.Draw(preview)
    for index,p in enumerate(points):
        ch=chr(p); left,top,right,bottom=font.getbbox(ch,anchor='ls')
        w,h=right-left,bottom-top
        if ch==' ': w=h=0
        start=len(bitmap)
        if w and h:
            image=Image.new('L',(w,h),0); draw=ImageDraw.Draw(image)
            draw.text((-left,-top),ch,font=font,anchor='ls',fill=255)
            if p<128 and w>({20:11,30:28,32:21}[SIZE]):
                w={20:11,30:28,32:21}[SIZE];image=image.resize((w,h),Image.Resampling.LANCZOS)
            values=[value//17 for value in image.get_flattened_data()]
            if not any(values): raise SystemExit(f'Empty visible glyph U+{p:04X}')
            for offset in range(0,len(values),2):
                bitmap.append((values[offset]<<4)|(values[offset+1] if offset+1<len(values) else 0))
        descriptors.append(f'    {{.bitmap_index={start},.adv_w={round(font.getlength(ch)*16)},.box_w={w},.box_h={h},.ofs_x={left},.ofs_y={-bottom}}}, /* U+{p:04X} */')
        draw_preview.text(((index%16)*40,(index//16)*44),ch,font=font,fill='#f4f7fa')
    lines=['/* Generated from Noto Sans SC (SIL OFL 1.1). Do not hand edit. */','#include "lvgl.h"','#include <stddef.h>',
           'static const uint8_t glyph_bitmap[] = {']
    for i in range(0,len(bitmap),16): lines.append('    '+','.join(f'0x{x:02x}' for x in bitmap[i:i+16])+',')
    lines+=['};','static const lv_font_fmt_txt_glyph_dsc_t glyph_dsc[] = {',*descriptors,'};',
            'static const uint16_t unicode_list[] = {', '    '+','.join(str(p-32) for p in points),' };',
            f'static const lv_font_fmt_txt_cmap_t cmaps[] = {{{{.range_start=32,.range_length={points[-1]-31},.glyph_id_start=1,.unicode_list=unicode_list,.list_length={len(points)},.type=LV_FONT_FMT_TXT_CMAP_SPARSE_TINY}}}};',
            'static const lv_font_fmt_txt_dsc_t font_dsc = {.glyph_bitmap=glyph_bitmap,.glyph_dsc=glyph_dsc,.cmaps=cmaps,.cmap_num=1,.bpp=4,.bitmap_format=LV_FONT_FMT_TXT_PLAIN};',
            f'const lv_font_t intercom_native_{SIZE} = {{.get_glyph_dsc=lv_font_get_glyph_dsc_fmt_txt,.get_glyph_bitmap=lv_font_get_bitmap_fmt_txt,.line_height={LINE_HEIGHT},.base_line={BASELINE},.dsc=&font_dsc}};',
            f'const uint32_t intercom_native_{SIZE}_codepoints[] = {{'+','.join(f'0x{p:04x}' for p in points)+'};',
            f'const size_t intercom_native_{SIZE}_codepoint_count={len(points)};','']
    OUTPUT.write_text('\n'.join(lines),encoding='utf-8')
    manifest={'source':'NotoSansSC-wght.ttf','source_sha256':hashlib.sha256(FONT.read_bytes()).hexdigest(),
              'font_size':SIZE,'weight':500,'line_height':LINE_HEIGHT,'bpp':4,'pillow':'12.3.0','fonttools':'4.60.1','codepoints':points,
              'bitmap_bytes':len(bitmap),'generated_sha256':hashlib.sha256(OUTPUT.read_bytes()).hexdigest()}
    (OUTPUT.parent/f'intercom_native_{SIZE}.json').write_text(json.dumps(manifest,indent=2)+'\n',encoding='utf-8')
    dest=ROOT/'build/ui-preview'; dest.mkdir(parents=True,exist_ok=True); preview.save(dest/f'native-glyph-atlas-{SIZE}.png')
    print(f'Font generated: {len(points)} glyphs, {len(bitmap)} bitmap bytes; all source codepoints covered.')

if __name__=='__main__': main()
