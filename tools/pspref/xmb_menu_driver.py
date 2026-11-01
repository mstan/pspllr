#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Drive an already isolated XMB session; retain actual images and OCR evidence.

Discovery captures require review. OCR is an aid to cataloging screens, not an
LLE/pixel proof. Expected text and reviewed templates must qualify later sweeps.
"""
import argparse
import base64
import csv
import hashlib
import io
import json
import os
from pathlib import Path
import re
import subprocess
import time

import PIL
from PIL import Image
from xmb_debug_client import Client
from xmb_foundation import checked,pin,write

BUTTON_MASKS={'up':0x10,'right':0x20,'down':0x40,'left':0x80,'cross':0x4000,
              'circle':0x2000,'triangle':0x1000,'square':0x8000,'start':8,'select':1,
              'ltrigger':0x100,'rtrigger':0x200}
TESSERACT=Path('C:/Program Files/Tesseract-OCR/tesseract.exe')


def validate_model_selection(spec,ready):
    if 'psp_model' not in spec:return
    model=spec['psp_model']
    if type(model) is not int or model not in (0,1):
        raise ValueError('Menu specification requires a supported explicit model')
    if type(ready.get('configured_model')) is not int or ready['configured_model']!=model:
        raise ValueError('Menu specification differs from the supervised model; no input sent')


def label_key(row,field='selected_text'):
    lines=row[field]['lines']
    if field=='selected_text':
        # Ignore isolated cursor/icon OCR before the actual first text line.
        lines=[line for line in lines if len(re.findall(r'[a-z0-9]',line.casefold()))>2][:1]
    return ' '.join(re.findall(r'[a-z0-9]+',' '.join(lines).casefold()))


def canonical_label(row,labels,prefix=False):
    """Classify OCR against a reviewed vocabulary; refuse ties and distant text.

    This is an operational text classifier, never an LLE or pixel tolerance.
    Keep the raw OCR and all distances so a reviewer can reject its decision.
    """
    selected=' '.join(row['selected_text']['lines']) if prefix else label_key(row)
    observed=''.join(re.findall(r'[a-z0-9]+',selected.casefold()))
    distances=[]
    for label in labels:
        target=''.join(re.findall(r'[a-z0-9]+',label.casefold()))
        previous=list(range(len(target)+1));prefix_scores=[]
        # A Settings row appends its value. Prefix mode is explicit and never
        # searches later words for a label; the same <=2 OCR bound still applies.
        selected=observed[:len(target)+2] if prefix else observed
        for i,char in enumerate(selected,1):
            current=[i]
            for j,want in enumerate(target,1):
                current.append(min(current[-1]+1,previous[j]+1,previous[j-1]+(char!=want)))
            previous=current
            if prefix and i>=max(1,len(target)-2):prefix_scores.append(current[-1])
        distance=min(prefix_scores,default=len(target)) if prefix else previous[-1]
        distances.append({'label':label,'distance':distance})
    distances.sort(key=lambda x:x['distance'])
    accepted=(bool(observed) and bool(distances) and distances[0]['distance']<=2 and
              (len(distances)==1 or distances[0]['distance']<distances[1]['distance']))
    return {'label':distances[0]['label'] if accepted else None,'raw':row['selected_text']['lines'],
            'distances':distances,'rule':'unique minimum edit distance <=2 over reviewed vocabulary'+
                (' at the start of the selected row, excluding its value' if prefix else '')}


def heuristic_entry_changed(before,after):
    """Candidate entry only: reviewed vocabulary must override OCR spelling noise.

    Explicit text/widget proofs and actual image review remain stronger evidence.
    A changed OCR spelling of the same recognized selection is never an entry.
    """
    if before['ui_foreground_sha256']==after['ui_foreground_sha256']:return False
    label=before.get('selected_classification',{}).get('label')
    if label is not None and after.get('selected_classification',{}).get('label')==label:return False
    return label_key(before)!=label_key(after)


def classify_selected(row,labels,prefix,fallback_reader):
    """Retain a second mask only for unreadable text, never override a label.

    Both attempts use the same vocabulary and distance bound. Ambiguous primary
    text still rejects; an expected action label is deliberately not an input.
    """
    primary=canonical_label(row,labels,prefix)
    if primary['label'] is not None or sum(x['distance']<=2 for x in primary['distances'])>1:
        return primary,None
    observed=fallback_reader()
    alternate=canonical_label({'selected_text':observed},labels,prefix)
    return (alternate if alternate['label'] is not None else primary),dict(
        white_threshold=180,ocr=observed,classification=alternate,primary_classification=primary)


def validate_regions(expectations):
    if not isinstance(expectations,list) or not 1<=len(expectations)<=8:
        raise ValueError('Use 1..8 reviewed text regions')
    for item in expectations:
        box=item.get('box') if isinstance(item,dict) else None
        if (not isinstance(box,list) or len(box)!=4 or any(type(v) is not int for v in box) or
            not (0<=box[0]<box[2]<=480 and 0<=box[1]<box[3]<=272) or
            box[2]-box[0]<8 or box[3]-box[1]<8):
            raise ValueError('Text region must be inside the native-resolution image')
        if not isinstance(item.get('text'),str) or not 1<=len(item['text'])<=100:
            raise ValueError('Text region requires an explicit reviewed expectation')
        if not re.findall(r'[a-z0-9]+',item['text'].casefold()):
            raise ValueError('Text region expectation requires letters or digits')
        threshold=item.get('white_threshold',160)
        if type(threshold) is not int or not 160<=threshold<=250:
            raise ValueError('Region OCR threshold must be 160..250')
        choices=item.get('choices')
        if 'choices' in item and (not isinstance(choices,list) or not 2<=len(choices)<=32 or
            any(not isinstance(s,str) or not 3<=len(s)<=100 for s in choices) or
            len(set(choices))!=len(choices) or item['text'] not in choices):
            raise ValueError('Region choices require a reviewed vocabulary containing the expectation')


def check_regions(image_path,expectations,out_prefix):
    """Check reviewed text boxes; retain actual OCR and any label classification.

    Operational UI assertions only, with no rendering or LLE tolerance implied.
    """
    validate_regions(expectations)
    checks=[]
    normalize=lambda s:' '.join(re.findall(r'[a-z0-9]+',s.casefold()))
    for index,item in enumerate(expectations):
        observed=ocr(image_path,out_prefix.with_name(out_prefix.stem+'-region-'+str(index)+'.png'),
                     item['box'],psm='7',white_threshold=item.get('white_threshold',160))
        text=normalize(' '.join(observed['lines']));expected=normalize(item['text'])
        classification=canonical_label({'selected_text':observed},item['choices']) if 'choices' in item else None
        checks.append({'box':item['box'],'expected':expected,'observed':text,
                       'passed':classification['label']==item['text'] if classification else text==expected,
                       'classification':classification,'ocr':observed})
    return checks


def rgb_region_digest(image_path,box):
    """Exact operational template for a reviewed non-text widget, e.g. a palette."""
    validate_regions([{'box':box,'text':'reviewed pixels'}])
    with Image.open(image_path) as im:
        if im.size!=(480,272):raise ValueError('Require native-resolution pixel reference')
        return hashlib.sha256(im.convert('RGB').crop(box).tobytes()).hexdigest()


def parse_ocr_tsv(text):
    words=[];lines={}
    # Tesseract's text cells are literal TSV, including quote characters.
    # CSV quoting can consume subsequent rows after an unmatched literal quote.
    for row in csv.DictReader(io.StringIO(text),delimiter='\t',quoting=csv.QUOTE_NONE):
        value=row['text'].strip()
        if not value:continue
        item={'text':value,'confidence':float(row['conf']),
              'box':[int(row[n])/4 for n in ('left','top','width','height')]}
        words.append(item)
        lines.setdefault(tuple(row[n] for n in ('block_num','par_num','line_num')),[]).append(item)
    return words,[' '.join(x['text'] for x in line) for line in lines.values()]


def validate_cancel_steps(steps):
    if not isinstance(steps,list) or not 1<=len(steps)<=4:
        raise ValueError('Cancel confirmation requires 1..4 guarded steps')
    for step in steps:
        if (not isinstance(step,dict) or not {'press','expect_text'}<=set(step) or
            set(step)-{'press','expect_text','guard_timeout_seconds'}):
            raise ValueError('Cancel confirmation requires a button and explicit visible guard')
        timeout=step.get('guard_timeout_seconds',0)
        if type(timeout) is not int or not 0<=timeout<=10:
            raise ValueError('Cancel guard observation limit must be 0..10 seconds')
        if step['press'] not in ('left','right','cross','circle'):
            raise ValueError('Unsupported confirmation button')
        guards=step['expect_text']
        if (not isinstance(guards,list) or not 1<=len(guards)<=4 or
            any(not isinstance(g,str) or not 3<=len(g)<=100 or not re.findall(r'[a-z0-9]+',g.casefold()) for g in guards)):
            raise ValueError('Cancel confirmation requires reviewed visible text')


def check_cancel_guard(image,step):
    normalize=lambda s:' '.join(re.findall(r'[a-z0-9]+',s.casefold()))
    observed=normalize(' '.join(image['ocr']['lines']))
    if not all(normalize(t) in observed for t in step['expect_text']):
        raise ValueError('Cancel confirmation guard differs; no further button sent')


def ocr(image_path,out,region=None,psm=None,white_threshold=160):
    with Image.open(image_path) as im:
        if im.size!=(480,272):raise ValueError('Require real native-resolution menu image')
        rgb=im.convert('RGB')
        if region:rgb=rgb.crop(region)
        # Reviewed orange/English fixture: isolate the white UI text from the
        # animated background. Retain the original PNG, not only this OCR mask.
        binary=Image.new('L',rgb.size)
        binary.putdata([0 if min(v)>=white_threshold else 255 for v in rgb.get_flattened_data()])
        enlarged=binary.resize((rgb.width*4,rgb.height*4),Image.Resampling.NEAREST)
        buffer=io.BytesIO();enlarged.save(buffer,format='PNG')
    command=[str(TESSERACT),'stdin','stdout','--psm',psm or ('7' if region else '11'),'-l','eng','tsv']
    env=dict(os.environ,OMP_THREAD_LIMIT='1')
    r=subprocess.run(command,input=buffer.getvalue(),capture_output=True,env=env,timeout=20,
                     creationflags=subprocess.CREATE_NO_WINDOW)
    (out.with_suffix('.ocr.tsv')).write_bytes(r.stdout)
    (out.with_suffix('.ocr.stderr')).write_bytes(r.stderr)
    if r.returncode:raise ValueError('OCR failed; retained diagnostic outputs')
    words,lines=parse_ocr_tsv(r.stdout.decode('utf-8'))
    return {'words':words,'lines':lines,
            'tsv':pin(out.with_suffix('.ocr.tsv')),'stderr':pin(out.with_suffix('.ocr.stderr'))}


def run(args):
    producer_bytes={n:Path(__file__).with_name(n).read_bytes() for n in
                    ('xmb_menu_driver.py','xmb_debug_client.py','xmb_debug_server.py','xmb_foundation.py')}
    spec_bytes=args.actions.read_bytes();spec=json.loads(spec_bytes)
    if spec.get('schema')!='psprecomp.xmb-menu-actions.v1' or not 1<=len(spec.get('actions',[]))<=1000:
        raise ValueError('Require bounded menu action specification')
    pixel_templates={}
    for index,action in enumerate(spec['actions']):
        minimum=action.get('minimum_entry_observation_seconds',0)
        if (type(minimum) is not int or not 0<=minimum<=60 or
            minimum and ('visit' not in action or minimum>action.get('entry_timeout_seconds',10))):
            raise ValueError('Minimum entry observation must fit a bounded visit timeout')
        selection_timeout=action.get('selection_timeout_seconds',0)
        if type(selection_timeout) is not int or not 0<=selection_timeout<=10:
            raise ValueError('Selection observation limit must be 0..10 seconds')
        if selection_timeout and ('visit' not in action or 'expected_selected' not in action):
            raise ValueError('Selection observation requires a guarded visit')
        if 'expected_entered_pixels' in action:
            template=action['expected_entered_pixels']
            if 'visit' not in action or not isinstance(template,dict) or set(template)!={'box','reference'}:
                raise ValueError('Pixel entry proof requires a visit, region and pinned reference')
            ref=template['reference'];path=checked(Path(ref['path']),ref['sha256'])
            if path.stat().st_size!=ref['bytes']:raise ValueError('Pixel reference size differs')
            pixel_templates[index]=dict(box=template['box'],reference=ref,
                expected_sha256=rgb_region_digest(path,template['box']))
        if 'cancel_steps' in action:
            if 'visit' not in action:raise ValueError('Cancel steps require a menu visit')
            validate_cancel_steps(action['cancel_steps'])
        if 'expect_regions' in action:
            if 'capture' not in action:raise ValueError('Text region expectation requires a capture')
            validate_regions(action['expect_regions'])
    labels=spec.get('selected_labels',[])
    if (not isinstance(labels,list) or len(labels)>128 or
        any(not isinstance(s,str) or not 3<=len(s)<=100 for s in labels) or len(set(labels))!=len(labels)):
        raise ValueError('Invalid reviewed selected-label vocabulary')
    label_mode=spec.get('selected_label_mode','whole')
    if label_mode not in ('whole','prefix') or label_mode=='prefix' and not labels:
        raise ValueError('Require an explicit reviewed vocabulary for prefix label recognition')
    white_threshold=spec.get('ocr_white_threshold',160)
    if type(white_threshold) is not int or not 160<=white_threshold<=250:
        raise ValueError('Full-image OCR threshold must be 160..250')
    selected_box=spec.get('selected_box',[135,116,475,151])
    validate_regions([{'box':selected_box,'text':'selected label'}])
    ready=json.loads(args.session.read_bytes())
    if (ready.get('schema')!='psprecomp.xmb-debug-session-ready.v1' or ready.get('muted') is not True or
            not (ready.get('headless') is True or
                (ready.get('headless') is False and ready.get('unattended_window') is True))):
        raise ValueError('Require isolated muted headless or unattended owned-window session')
    validate_model_selection(spec,ready)
    out=args.output.resolve()
    if out.exists():raise ValueError('Use fresh evidence output')
    profile=Path(ready['profile_root']).resolve(strict=True)
    if out==profile or out in profile.parents or profile in out.parents:
        raise ValueError('Output must not overlap the running profile')
    out.mkdir(parents=True);(out/'tools').mkdir();(out/'actions.json').write_bytes(spec_bytes)
    for n,data in producer_bytes.items():(out/'tools'/n).write_bytes(data)
    record={'schema':'psprecomp.xmb-menu-actions-run.v1','status':'running','session':pin(args.session),
        'specification':pin(out/'actions.json'),'sources':[pin(out/'tools'/n) for n in producer_bytes],
        'ocr_executable':pin(TESSERACT),'ocr_model':pin(TESSERACT.parent/'tessdata/eng.traineddata'),
        'pillow_version':PIL.__version__,'images':[],'pulses':[],'actions':[],
        'game_hardware_owner_profile_or_visible_window_used':False,'manual_visual_review_required':True,
        'full_inventory_or_stability_or_lle_or_performance_qualified':False}
    started=time.perf_counter();client=None
    try:
        client=Client(ready['tcp_port'])
        identity=client.call('build')
        if identity['expected_pid']!=ready['native_pid'] or identity['build']!=ready['build']:
            raise ValueError('Session native identity differs')
        record['identity']=identity
        def check_budget():
            if time.perf_counter()-started>args.wall_limit:raise TimeoutError('Menu action wall budget')
        def frame():
            data=client.call('live_frames',count=1)
            if not data['enabled'] or not data['rows']:raise ValueError('Live native observation is unavailable')
            return data['rows'][-1]
        def wait_guest(us):
            target=frame()['guestUs']+us;deadline=time.perf_counter()+20
            while frame()['guestUs']<target:
                check_budget()
                h=client.call('status')
                if not h['upstream_verified'] or h['input_fault'] or h['latest']['status']['stepping']:
                    raise ValueError('Native execution stopped during menu wait')
                if time.perf_counter()>deadline:raise TimeoutError('Menu wait stopped progressing')
                time.sleep(.05)
        def pulse(button,settle):
            check_budget()
            before=frame();reply=client.call('press_input',button=button,frames=4)
            if not reply.get('released'):raise ValueError('Input did not complete')
            after=before['seq'];rows=[];pressed=None;released=None;deadline=time.perf_counter()+3
            while time.perf_counter()<deadline:
                for row in client.call('live_frames',after=after,count=128)['rows']:
                    after=row['seq'];rows.append(row)
                    if row['buttons']&BUTTON_MASKS[button] and pressed is None:pressed=row
                    if pressed and row['seq']>pressed['seq'] and not row['buttons']&BUTTON_MASKS[button]:released=row;break
                if released:break
                time.sleep(.01)
            if not released:raise ValueError('Native controller down/up observations missing')
            record['pulses'].append({'button':button,'reply':reply,'first_pressed':pressed,'first_released':released})
            wait_guest(settle)
        def capture(name):
            check_budget()
            if not isinstance(name,str) or not name or len(name)>64 or any(c not in 'abcdefghijklmnopqrstuvwxyz0123456789-' for c in name):
                raise ValueError('Capture names use lowercase letters/digits/hyphens')
            path=out/(name+'.png')
            if path.exists():raise ValueError('Duplicate capture name')
            before=time.perf_counter_ns();r=client.call('screenshot');after=time.perf_counter_ns()
            prefix='data:image/png;base64,'
            if not r.get('uri','').startswith(prefix) or not before<=r['hostNs']<=after:
                raise ValueError('Invalid or noncausal displayed frame capture')
            path.write_bytes(base64.b64decode(r['uri'][len(prefix):],validate=True))
            observed=ocr(path,path,white_threshold=white_threshold)
            selected=ocr(path,out/(name+'-selected.png'),selected_box,psm='6')
            category=ocr(path,out/(name+'-category.png'),(30,88,300,114))
            with Image.open(path) as im:
                selected_mask=bytes(min(v)>=160 for v in im.convert('RGB').crop(selected_box).get_flattened_data())
                ui_mask=bytes(min(v)>=160 for v in im.convert('RGB').crop((0,80,480,260)).get_flattened_data())
            row={'name':name,'file':pin(path),'host_before_ns':before,'native_host_ns':r['hostNs'],
                 'host_after_ns':after,'frame_seq':r['frameSeq'],'guest_us':frame()['guestUs'],'ocr':observed,
                 'selected_text':selected,'category_text':category,
                 'selected_foreground':{'box':list(selected_box),'sha256':hashlib.sha256(selected_mask).hexdigest(),
                                        'foreground_pixels':sum(selected_mask)},
                 'ui_foreground_sha256':hashlib.sha256(ui_mask).hexdigest()}
            if labels:
                selected_classification,fallback=classify_selected(row,labels,label_mode=='prefix',
                    lambda:ocr(path,out/(name+'-selected-fallback.png'),selected_box,psm='6',white_threshold=180))
                row['selected_classification']=selected_classification
                if fallback:row['selected_ocr_fallback']=fallback
            if identity.get('service_history'):row['services']=client.call('services',count=64)
            record['images'].append(row);write(out/'progress.json',record)
            return row
        def walk_menu(direction,maximum,prefix):
            if direction not in ('up','down') or type(maximum) is not int or not 1<=maximum<=48:
                raise ValueError('Invalid bounded menu walk')
            seen={};walk=[];boundary=None
            for step in range(maximum+1):
                if step:pulse(direction,1000000)
                row=capture(prefix+'-'+f'{step:02}');key=label_key(row) or row['selected_foreground']['sha256']
                if label_mode=='prefix':
                    key=row['selected_classification']['label']
                    if key is None:raise ValueError('Unrecognized selected row in reviewed walk')
                if row['selected_foreground']['foreground_pixels']<10:
                    raise ValueError('Selected item region has no reliable foreground; review layout')
                walk.append({'image':row['name'],'selected_text':row['selected_text']['lines'],'key':key})
                if key in seen:
                    boundary={'kind':'clamped' if seen[key]==step-1 else 'cycle',
                              'first_step':seen[key],'repeated_step':step};break
                seen[key]=step
            if boundary is None:raise ValueError('Menu walk reached its bound without a repeated selection')
            return {'walk':walk,'boundary':boundary}
        for index,action in enumerate(spec['actions']):
            if time.perf_counter()-started>args.wall_limit:raise TimeoutError('Menu action wall budget')
            if 'visit' in action:
                prefix=action['visit'];before=capture(prefix+'-selected')
                entry_timeout=action.get('entry_timeout_seconds',10)
                if type(entry_timeout) is not int or not 1<=entry_timeout<=60:
                    raise ValueError('Entry observation limit must be 1..60 seconds')
                if 'expected_selected' in action:
                    if action['expected_selected'] not in labels:
                        raise ValueError('Expected selection requires reviewed vocabulary')
                    selection_observations=[before['name']]
                    deadline=time.perf_counter()+action.get('selection_timeout_seconds',0)
                    while before['selected_classification']['label']!=action['expected_selected'] and time.perf_counter()<deadline:
                        wait_guest(250000);time.sleep(.1)
                        before=capture(prefix+'-selection-wait-'+str(len(selection_observations)))
                        selection_observations.append(before['name'])
                    if before['selected_classification']['label']!=action['expected_selected']:
                        raise ValueError('Selected item differs before entry')
                template=pixel_templates.get(index)
                if template and rgb_region_digest(Path(before['file']['path']),template['box'])==template['expected_sha256']:
                    raise ValueError('Pixel template already matches before entry; no entry proof')
                pulse('cross',2000000);entered=capture(prefix+'-entered')
                def entry_ready(row):
                    if template:
                        observed=rgb_region_digest(Path(row['file']['path']),template['box'])
                        row['entry_pixel_check']=dict(**template,observed_sha256=observed,
                            passed=observed==template['expected_sha256'])
                        if not row['entry_pixel_check']['passed']:return False
                    text=' '.join(re.findall(r'[a-z0-9]+',' '.join(row['ocr']['lines']).casefold()))
                    expected=action.get('expected_entered',[])
                    if expected:
                        return all(' '.join(re.findall(r'[a-z0-9]+',t.casefold())) in text for t in expected)
                    if template:return True
                    return heuristic_entry_changed(before,row)
                # Guest time can advance while an asynchronous host/module load
                # remains pending. Wait for visible content before cancellation.
                now=time.perf_counter();deadline=now+entry_timeout
                observe_until=now+action.get('minimum_entry_observation_seconds',0)
                observations=[entered['name']]
                while (not entry_ready(entered) or time.perf_counter()<observe_until) and time.perf_counter()<deadline:
                    wait_guest(500000);time.sleep(.1)
                    entered=capture(prefix+'-entry-wait-'+str(len(observations)))
                    observations.append(entered['name'])
                changed=entry_ready(entered)
                if not changed:
                    raise ValueError('Visible entry not recognized; retained screen before further navigation')
                children=walk_menu('down',32,prefix+'-child') if action.get('inspect_children') else None
                returned=None;backs=[]
                # Exactly one cancellation, followed only by explicitly reviewed
                # confirmation steps guarded against the actual visible dialog.
                pulse('circle',1500000)
                confirmations=[]
                if action.get('cancel_steps'):
                    row=capture(prefix+'-cancel-dialog')
                    for step_index,step in enumerate(action['cancel_steps']):
                        deadline=time.perf_counter()+step.get('guard_timeout_seconds',0)
                        observation=0
                        while True:
                            try:check_cancel_guard(row,step)
                            except ValueError:
                                if time.perf_counter()>=deadline:raise
                                wait_guest(250000);time.sleep(.1);observation+=1
                                row=capture(prefix+'-cancel-wait-'+str(step_index)+'-'+str(observation))
                            else:break
                        guard=row['file'];pulse(step['press'],1500000)
                        row=capture(prefix+'-cancel-step-'+str(step_index+1))
                        confirmations.append({'guard':guard,'step':step,'after':row['file']})
                deadline=time.perf_counter()+10
                for back in range(1,21):
                    if back>1:wait_guest(500000)
                    row=capture(prefix+'-return-'+str(back));backs.append(row['name'])
                    same_label=(before.get('selected_classification',{}).get('label') is not None and
                        row['selected_classification']['label']==before['selected_classification']['label']) if labels else False
                    same_category=label_key(row,'category_text')==label_key(before,'category_text')
                    if same_category and (same_label or
                        row['selected_foreground']['sha256']==before['selected_foreground']['sha256'] or
                        label_key(row)==label_key(before)):
                        returned=row;break
                    if time.perf_counter()>=deadline:break
                if returned is None:raise ValueError('Parent selection not recognized after one cancel; inspect retained images')
                visit={'index':index,'action':action,'entry_content_changed':changed,
                       'selection_observations':selection_observations if 'expected_selected' in action else [before['name']],
                       'entry_observations':observations,
                       'children':children,
                       'cancel_confirmations':confirmations,
                       'entered_text':entered['ocr']['lines'],'return_captures':backs,
                       'outcome':'different_ui_and_parent_restored' if changed else 'unverified_no_visible_entry',
                       'completed':changed and returned is not None}
                record['actions'].append(visit);write(out/'progress.json',record)
                continue
            if 'walk' in action:
                direction=action['walk'];maximum=action.get('max_steps',32);prefix=action['prefix']
                result=walk_menu(direction,maximum,prefix)
                record['actions'].append({'index':index,'action':action,'completed':True,
                                          **result})
                continue
            if 'press' in action:
                button=action['press'];repeat=action.get('repeat',1);settle=action.get('settle_guest_us',1000000)
                if button not in BUTTON_MASKS or type(repeat) is not int or not 1<=repeat<=32:
                    raise ValueError('Invalid button/repeat')
                if type(settle) is not int or not 100000<=settle<=5000000:raise ValueError('Invalid settle interval')
                for _ in range(repeat):pulse(button,settle)
            image=capture(action['capture']) if 'capture' in action else None
            if 'expect_regions' in action:
                image['region_checks']=check_regions(Path(image['file']['path']),action['expect_regions'],
                                                     out/(action['capture']+'.png'))
                if not all(c['passed'] for c in image['region_checks']):
                    raise ValueError('Reviewed visible text region differs; inspect actual image and OCR')
            if 'expect_text' in action:
                if image is None:raise ValueError('Text expectation requires a capture')
                text=' '.join(image['ocr']['lines']).casefold()
                if not all(t.casefold() in text for t in action['expect_text']):
                    raise ValueError('Expected visible text absent: '+str(action['expect_text']))
            record['actions'].append({'index':index,'action':action,'completed':True})
        record['final_status']=client.call('status');record['final_frame']=frame();record['status']='captured'
    except Exception as exc:
        record.update(status='failed',error=repr(exc))
        if client:
            record['failure_context']={}
            for cmd in ('status','events','frame','services','threads','modules'):
                try:record['failure_context'][cmd]=client.call(cmd)
                except Exception as e:record['failure_context'][cmd]={'error':str(e)}
    finally:
        if client:
            try:client.call('clear_input')
            except Exception:pass
            client.close()
        record['wall_seconds']=time.perf_counter()-started;write(out/'receipt.json',record)
    print(json.dumps({'status':record['status'],'error':record.get('error'),'images':len(record['images']),
                      'pulses':len(record['pulses']),'receipt':str(out/'receipt.json')}))
    return 0 if record['status']=='captured' else 1


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    for n in ('session','actions','output'):p.add_argument('--'+n,type=Path,required=True)
    p.add_argument('--wall-limit',type=int,choices=range(1,1801),default=300)
    raise SystemExit(run(p.parse_args()))
