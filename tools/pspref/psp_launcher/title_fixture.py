# SPDX-License-Identifier: MIT
"""Authored consumer data for host-contract tests; no retail identity."""
import copy
from pspllr_title import XMB

TITLE=copy.deepcopy(XMB)
TITLE.update(target='test-title',title='Authored PSP test title',disc_id='TEST00001',
             disc_version='1.00',region='Test',save_namespace='test-title',boot_target='image',
             input=dict(format='iso',byte_size=32,sha256='ab'*32),diagnostic_recording=True,frame_interpolation=False,
             widescreen_feature='test.widescreen',
             mod_features=[dict(id='test.widescreen',title='Widescreen',description='Authored projection option.',
                 enabled_by_default=True,options=[dict(id='aspect',type='choice',default='adaptive',choices=[
                     dict(value=x,label='Fit to screen' if x=='adaptive' else x) for x in ('adaptive','16:9','21:9','32:9')])])],
             cover=dict(path='assets/boxart.jpg',sha256='cd'*32,notice_path='assets/README.md',notice_sha256='ef'*32))
ADMISSIONS={x['target']:(x['input']['sha256'],x['input']['byte_size'],x['title']) for x in (XMB,TITLE)}
def load(path=None,target='xmb'):
    if target not in ADMISSIONS:raise ValueError('Unsupported authored test title')
    value=copy.deepcopy(XMB if target=='xmb' else TITLE)
    digest,size,title=ADMISSIONS[target]
    value['input'].update(sha256=digest,byte_size=size);value['title']=title
    return value
