#!/usr/bin/env python3
"""Build the original ESP32-S3 web shell with the ESP-IDF API adapter."""
import argparse,hashlib,json
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
def generate():
    data=json.loads((ROOT/'assets/web/esp32s3-original-ui.json').read_text(encoding='utf-8'))
    assert hashlib.sha256(data['css'].encode()).hexdigest()==data['css_sha256']
    nick=data.pop('nick_script');css=data['css']
    adapter=(ROOT/'main/intercom_web.js').read_text(encoding='utf-8')
    encoded=json.dumps(data,ensure_ascii=False,separators=(',',':')).replace('<','\\u003c')
    extra_css='.health-head{display:flex;align-items:center;justify-content:space-between}.health-pill{padding:3px 9px;border-radius:99px;background:#12483e;color:#a7f3d0;font-size:12px}.health-pill.alert{background:#5a252b;color:#fecdd3}.health-grid{display:grid;grid-template-columns:1fr 1fr;gap:12px;margin-top:14px}.health-grid div{min-width:0}.health-grid small{display:block;color:var(--mut)}.health-grid b{display:block;font-size:17px;overflow-wrap:anywhere}.health-hint{margin:14px 0 0;color:var(--mut);font-size:13px}.ota-alert{margin-bottom:14px;padding:11px 12px;border:1px solid #7f1d1d;border-radius:9px;background:#35191d;color:#fecdd3;font-size:13px;line-height:1.55}.ota-alert code{color:#fff;font-weight:700;overflow-wrap:anywhere}.ota-alert b{color:#fff}'
    return '<!DOCTYPE html><html lang="zh-CN"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1"><title>对讲机设置</title><style>'+css+'</style><style>'+extra_css+'</style></head><body><div id="app"></div><script>const ORIGINAL='+encoded+';\nfunction initOriginalNickname(){'+nick+'}\n'+adapter+'</script></body></html>\n'
def main():
    parser=argparse.ArgumentParser();parser.add_argument('--check',action='store_true');args=parser.parse_args()
    dest=ROOT/'main/intercom_web.html';html=generate()
    if args.check:
        if dest.read_text(encoding='utf-8')!=html:raise SystemExit('Web HTML is stale; run tools/build_original_web.py')
        print('Original web assets and generated HTML: PASS')
    else:dest.write_text(html,encoding='utf-8');print('Generated',dest)
if __name__=='__main__':main()
