"""Font inventory and generated-asset identity; bitmap rendering tested separately."""
import hashlib
import json
import re
import unittest
from pathlib import Path

ROOT=Path(__file__).resolve().parents[1]
class FontTest(unittest.TestCase):
    def test_ui_inventory_and_identity(self):
        source=(ROOT/'main/intercom_ui.c').read_text(encoding='utf-8')
        text=''.join(re.findall(r'"((?:[^"\\]|\\.)*)"',source))
        needed=set(range(32,127))|{ord(c) for c in text if ord(c)>127}
        # Retained S3 bitmap assets keep their provenance and bitmap checks.
        original=(ROOT/'assets/display/esp32s3_zh_font.h').read_text(encoding='utf-8')
        covered={int(x,16) for x in re.findall(r'\{\s*0x([0-9a-fA-F]+),',original)}
        self.assertTrue(covered)
        provenance=json.loads((ROOT/'assets/display/provenance.json').read_text())
        self.assertEqual(hashlib.sha256((ROOT/'assets/display/esp32s3_zh_font.h').read_bytes()).hexdigest(),provenance['../esp32s3_intercom/zh_font.h'])
        bitmaps={int(code,16):[int(x,16) for x in re.findall(r'0x[0-9a-fA-F]+',body)] for code,body in re.findall(r'\{\s*0x([0-9a-fA-F]+),\s*\{([^}]+)\}',original)}
        for code in bitmaps:
            if code>127:
                self.assertEqual(32,len(bitmaps[code]))
                self.assertTrue(any(bitmaps[code]))
        self.assertEqual(95,len(re.findall(r'^\{', (ROOT/'assets/display/esp32s3_ascii.h').read_text(),re.M)))
        for size in [20,30,32]:
            native=json.loads((ROOT/f'assets/fonts/intercom_native_{size}.json').read_text())
            expected=needed if size==30 else set(range(32,127))
            self.assertLessEqual(expected,set(native['codepoints']))
            generated=ROOT/f'assets/fonts/intercom_native_{size}.c'
            self.assertEqual(hashlib.sha256(generated.read_bytes()).hexdigest(),native['generated_sha256'])
            self.assertIn(f'&intercom_native_{size}',source)
        self.assertNotIn('static uint8_t pixels',source)
        self.assertNotIn('ui_pixel_',source)
        cmake=(ROOT/'main/CMakeLists.txt').read_text()
        self.assertIn('intercom_app.c',cmake); self.assertNotIn('"main.c"',cmake)
        self.assertNotIn('lv_font_montserrat',source)

if __name__=='__main__': unittest.main()
