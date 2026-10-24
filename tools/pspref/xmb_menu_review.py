#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Audit retained menu evidence and emit the bounded inventory milestone.

PNG semantics still require the documented human/agent visual review. This
checks artifact integrity, process isolation, input witnesses and case scope.
"""
import argparse
from collections import Counter
import json
from pathlib import Path

from PIL import Image
from xmb_foundation import checked,pin,write


def review(root,output):
    if not __debug__:raise ValueError('Run evidence review without Python optimization')
    if output.exists():raise ValueError('Preserve previous review output')
    here=Path(__file__).resolve().parent
    snapshot=root/'review-tools'/output.stem;snapshot.mkdir(parents=True,exist_ok=True)
    for name in ('xmb_menu_review.py','xmb_menu_driver.py','xmb_debug_validate.py',
                 'xmb_debug_validate_test.py','xmb_menu_inventory.json','xmb_menu_settings_actions.json',
                 'xmb_foundation.py'):
        target=snapshot/name;data=(here/name).read_bytes()
        if target.exists():
            if target.read_bytes()!=data:raise ValueError('Prior review producer snapshot differs')
        else:target.write_bytes(data)
    verified={}
    def check(row):
        if row['path'] in verified:
            assert verified[row['path']]==row['sha256'];return
        path=checked(Path(row['path']),row['sha256'])
        assert path.stat().st_size==row['bytes'];verified[row['path']]=row['sha256']
    def read(row):
        check(row);data=json.loads(Path(row['path']).read_bytes())
        for source in data.get('sources',[]):check(source)
        for image in data.get('images',[]):
            check(image['file'])
            with Image.open(image['file']['path']) as im:assert im.size==(480,272) and im.format=='PNG'
            if 'native_host_ns' in image:
                assert image['host_before_ns']<=image['native_host_ns']<=image['host_after_ns']
            for key in ('ocr','selected_text','category_text'):
                if key not in image:continue  # earliest discovery had only full-image OCR
                for kind in ('tsv','stderr'):check(image[key][kind])
        return data
    names=['root-categories-discovery-01','settings-list-discovery-01',
        'settings-entry-discovery-01','settings-entry-discovery-02','settings-entry-discovery-03',
        'other-category-list-discovery-01',*[f'root-item-entry-discovery-{i:02}' for i in range(1,6)],
        'settings-child-list-discovery-01','photo-return-recovery-01']
    discovery=[pin(root/n/'receipt.json') for n in names]
    sessions=[pin(root/n/'receipt.json') for n in ('inventory-session-01','inventory-session-02')]
    for row in discovery+sessions:read(row)
    campaign_pin=pin(root/'settings-fresh-campaign-01.json');campaign=read(campaign_pin)
    assert campaign['status']=='captured' and len(campaign['runs'])==3
    manifest=snapshot/'xmb_menu_settings_actions.json';expected=json.loads(manifest.read_bytes())
    runs=[];identities=set();intervals=Counter()
    for index,run in enumerate(campaign['runs'],1):
        d=read(run['receipt'])
        assert (d['status']=='captured' and d['controlled_session_stop'] and d['menu_exit_code']==0 and
                d['server_exit_code']==0 and d['native_terminated_by_harness'])
        assert not d['initial_native_profile']['enabled'] and d['native_pid'] not in identities
        identities.add(d['native_pid']);m=read(d['menu_receipt']);assert m['status']=='captured'
        check(m['specification']);assert json.loads(Path(m['specification']['path']).read_bytes())==expected
        visits=[x for x in m['actions'] if 'visit' in x['action']]
        assert len(visits)==12 and all(x['completed'] for x in visits) and len(m['images'])==36
        images={x['name']:x for x in m['images']}
        for visit in visits:
            before=images[visit['action']['visit']+'-selected'];after=images[visit['return_captures'][-1]]
            assert before['selected_classification']['label']==visit['action']['expected_selected']==after['selected_classification']['label']
            assert before['selected_foreground']['sha256']!=images[visit['entry_observations'][-1]]['selected_foreground']['sha256']
        assert m['final_frame']['buttons']==0 and d['final_status']['input_lease'] is None and d['final_status']['input_fault'] is None
        for pulse in m['pulses']:
            assert pulse['reply']['frames']==4 and pulse['reply']['released']
            delta=pulse['first_released']['vblanks']-pulse['first_pressed']['vblanks']
            assert delta in (3,4);intervals[delta]+=1
        for sample in d['resource_samples']:
            h=sample['health'];cpu=h['latest']['status']
            assert not h['input_fault'] and not cpu['paused'] and not cpu['stepping'] and cpu['clockHz']==222000000
        runs.append(dict(session=run['receipt'],menu=d['menu_receipt'],native_pid=d['native_pid'],
            images=36,submenu_visits=12,input_pulses=len(m['pulses']),total_command_wall_seconds=run['wall_seconds'],
            post_preflight_wall_seconds=d['wall_seconds'],menu_wall_seconds=m['wall_seconds'],
            reviewed_entry_contact_sheets=[pin(root/f'fresh-settings-review-{index}-{j}.png') for j in (1,2)]))
    sheets=[pin(root/f'{prefix}-{i}.png') for prefix in ('settings-review','settings-child-review','root-inventory-review') for i in (1,2)]
    for row in sheets:check(row)
    catalog=snapshot/'xmb_menu_inventory.json';c=json.loads(catalog.read_bytes())
    assert len(c['items'])==35 and sum(len(x.get('children',[])) for x in c['items'])==46
    summary_pin=pin(root/'inventory-session-summary-01.json');summary=read(summary_pin)
    assert summary['wall_seconds']>=1200 and summary['paused_samples']==0 and summary['errors']==[]
    alarms=pin(root/'session-alarm-tests-01/receipt.json');a=read(alarms)
    assert a['exit_code']==0 and a['tests']==13
    check(a['stdout']);check(a['stderr'])
    result=dict(schema='psprecomp.xmb-menu-inventory-milestone.v1',status='reviewed_partial_scope',
        owning_issue='beads-tud.30.15.2',branch='strategy/native-services-20261020',implementation_parent='fc990ae',
        producer=pin(snapshot/Path(__file__).name),catalog=pin(catalog),settings_manifest=pin(manifest),
        implementation_sources=[pin(snapshot/n) for n in ('xmb_menu_driver.py','xmb_debug_validate.py','xmb_debug_validate_test.py')],
        catalog_counts=dict(categories=8,top_level_entries=35,settings_controls_modes=46,
            top_level_execution_states=dict(Counter(x['execution'] for x in c['items']))),
        fresh_settings_runs=runs,reviewed_fresh_settings_entry_images=36,
        controller_boundary_interval_counts=dict(intervals),discovery_receipts=discovery,discovery_sessions=sessions,
        reviewed_discovery_contact_sheets=sheets,long_session_summary=dict(source=summary_pin,**summary),
        authored_alarm_tests=alarms,classifier_review=pin(root/'settings-recognition-review-01.json'),
        campaign=campaign_pin,verified_artifact_pins=len(verified),
        coverage_and_limits=dict(three_fresh_twelve_settings_submenu_routes_pass=True,
            three_complete_inventory_sweeps_pass=False,settings_edit_persistence_and_device_operations_qualified=False,
            formal_soak_gate_closed=False,exploratory_20_minute_session_observed=True,
            desktop_performance_audio_or_lle_contract_qualified=False,instruction_profile_enabled=False,
            expanded_route_native_instruction_fraction_measured=False,games_hardware_owner_profiles_or_visible_windows_used=False,
            all_native_children_muted_headless=True,no_product_or_strict_gate_closed=True),
        reached_unverified=['Camera entry','Online Instruction Manuals entry','Game Sharing complete wait/dismiss sequence',
            'Other listed network/PSN entries','Deeper control edits/persistence/providers','Model/region/development identity'],
        failures_retained='Exact-mask/OCR return failures and premature async cancellation; failed discovery PNGs/receipts retained.',
        retention='Private G: fixture NAND/profiles, captures, frozen tools and receipts retained for active evidence; no firmware/binaries committed. Clean these exact directories only after replacements/contracts are durable.')
    write(output,result)
    print(json.dumps(dict(status=result['status'],verified_pins=len(verified),fresh_runs=len(runs),output=str(output))))


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--evidence-root',type=Path,required=True);p.add_argument('--output',type=Path,required=True)
    args=p.parse_args();review(args.evidence_root.resolve(strict=True),args.output.resolve())
