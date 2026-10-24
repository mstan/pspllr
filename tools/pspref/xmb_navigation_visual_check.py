#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check a calibrated English/orange XMB route's visible labels in actual PNGs.

Exact foreground-mask agreement in bounded label regions, not whole-frame
pixel/LLE qualification. Calibration images require explicit visual review.
Different languages/themes/layouts need their own reviewed calibration.
"""
import argparse
import hashlib
import json
from pathlib import Path

import PIL
from PIL import Image
from xmb_foundation import checked,pin,write

REGIONS={
    'game-before.png':('Game',(80,90,155,118)),
    'utility.png':('There is no data.',(90,120,420,150)),
    'game-return.png':('Game',(80,90,155,118)),
    'video-category.png':('Video',(80,90,155,118)),
    'game-after.png':('Game',(80,90,155,118)),
}


def images(receipt):
    d=json.loads(receipt.read_bytes())
    if d.get('schema')!='psprecomp.xmb-tcp-validation.v1' or d.get('status')!='captured':
        raise ValueError('Require completed native capture receipt')
    rows=d['images'];result={Path(r['file']['path']).name:r['file'] for r in rows}
    if len(rows)!=5 or set(result)!=set(REGIONS):raise ValueError('Incomplete/duplicated route images')
    return result


def feature(row,box):
    p=checked(Path(row['path']),row['sha256'])
    with Image.open(p) as im:
        if im.size!=(480,272):raise ValueError('Require native-resolution capture')
        # The pinned orange background is below this neutral-light threshold.
        # Ignore the clock and moving background; retain the label glyphs.
        mask=bytes(min(pixel[:3])>=200 for pixel in im.convert('RGBA').crop(box).get_flattened_data())
    return {'sha256':hashlib.sha256(mask).hexdigest(),'foreground_pixels':sum(mask)}


def run(args):
    if args.output.exists():raise ValueError('Use fresh evidence output')
    if args.reviewed_reference:
        rows=images(args.reviewed_reference);templates={}
        for name,(label,box) in REGIONS.items():
            f=feature(rows[name],box)
            if f['foreground_pixels']<30:raise ValueError('Blank/weak calibration label region')
            templates[name]={'reviewed_label':label,'region':list(box),'image':rows[name],'feature':f}
        r={'schema':'psprecomp.xmb-navigation-visual-calibration.v1','review_basis':'Explicitly visually reviewed real Game/empty utility/Video/Game captures',
           'reference':pin(args.reviewed_reference),'templates':templates,'producer':pin(Path(__file__)),
           'pillow_version':PIL.__version__,'whole_screen_pixel_or_lle_qualified':False}
        write(args.output,r);return 0
    calibration=json.loads(args.calibration.read_bytes())
    if calibration.get('schema')!='psprecomp.xmb-navigation-visual-calibration.v1':raise ValueError('Wrong calibration schema')
    rows=images(args.candidate);checks=[]
    for name,(label,box) in REGIONS.items():
        template=calibration['templates'][name]
        if template['reviewed_label']!=label or template['region']!=list(box):raise ValueError('Calibration label/region changed')
        expected=feature(template['image'],box)
        if expected!=template['feature'] or expected['foreground_pixels']<30:raise ValueError('Calibration pixels changed')
        actual=feature(rows[name],box)
        checks.append({'image':name,'expected_visible_label':label,'expected':expected,'observed':actual,'matched':actual==expected})
    r={'schema':'psprecomp.xmb-navigation-visual-check.v1','status':'matched' if all(c['matched'] for c in checks) else 'rejected',
       'checks':checks,'calibration':pin(args.calibration),'candidate':pin(args.candidate),'producer':pin(Path(__file__)),
       'pillow_version':PIL.__version__,'scope':'Only calibrated label regions; not a full-screen pixel/LLE, broad inventory or performance qualification'}
    write(args.output,r);print(json.dumps({'status':r['status'],'checks':len(checks)}))
    return 0 if r['status']=='matched' else 1


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--reviewed-reference',type=Path)
    p.add_argument('--calibration',type=Path);p.add_argument('--candidate',type=Path)
    p.add_argument('--output',type=Path,required=True)
    a=p.parse_args()
    if bool(a.reviewed_reference)==bool(a.calibration):p.error('Select reviewed calibration creation or existing calibration')
    if a.calibration and not a.candidate:p.error('Existing calibration requires a candidate')
    raise SystemExit(run(a))
