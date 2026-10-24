#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Supervisor failure scenarios with authored observations, not firmware proof."""
from types import SimpleNamespace
import unittest
from unittest.mock import patch

import xmb_debug_validate as runner


class ObservationPath:
    def __truediv__(self,name):return self
    def exists(self):return False


class SessionAlarms(unittest.TestCase):
    def simulate(self,kind='progress',driver=None):
        clock=[0.0];record={'schema':'authored-supervision-case','resource_samples':[],
            'resource_growth_limits':{'private_bytes':64*1024*1024,'handles':32}}
        self.record=record;self.clock=clock
        core=SimpleNamespace(poll=lambda:1 if kind=='native_exit' else None)
        server=SimpleNamespace(poll=lambda:1 if kind=='server_exit' else None)
        def health(command):
            self.assertEqual(command,'status')
            return {'latest':None if kind=='missing' else {'status':{
                'us':0 if kind=='stalled' else int(clock[0]*1e6),
                'stepping':kind=='stepping','paused':kind=='paused'}},
                'input_fault':{'uncertain':True} if kind=='input_fault' else None,
                'sample_age_ms':5001 if kind=='stale' else 0}
        def resources(child):
            self.assertIs(child,core)
            return {'private_bytes':100000000+(67108865 if kind=='memory' and clock[0]>=62 else 0),
                    'handles':100+(33 if kind=='handles' and clock[0]>=62 else 0)}
        def sleep(seconds):clock[0]+=seconds
        with patch.object(runner.time,'perf_counter',side_effect=lambda:clock[0]), \
             patch.object(runner.time,'perf_counter_ns',side_effect=lambda:int(clock[0]*1e9)), \
             patch.object(runner.time,'sleep',side_effect=sleep), \
             patch.object(runner,'process_resources',side_effect=resources), \
             patch.object(runner,'write'):
            runner._supervise_session_loop(SimpleNamespace(session_seconds=80),ObservationPath(),
                record,core,server,SimpleNamespace(call=health),0,0,None,None,driver)
        return record

    def test_healthy_progress_reaches_bound(self):
        record=self.simulate()
        self.assertTrue(record['controlled_session_stop'])
        self.assertEqual(len(record['resource_samples']),80)

    def test_native_loss(self):
        with self.assertRaisesRegex(ValueError,'Native process ended'):self.simulate('native_exit')

    def test_server_loss(self):
        with self.assertRaisesRegex(ValueError,'TCP server ended'):self.simulate('server_exit')

    def test_stuck_guest_retains_first_failure_observation(self):
        with self.assertRaisesRegex(ValueError,'No guest-time progress'):self.simulate('stalled')
        self.assertEqual(self.clock[0],16)
        self.assertEqual(self.record['resource_samples'][-1]['elapsed_seconds'],16)

    def test_input_uncertainty(self):
        with self.assertRaisesRegex(ValueError,'Input completion'):self.simulate('input_fault')

    def test_missing_observation(self):
        with self.assertRaisesRegex(ValueError,'debugger observation stopped'):self.simulate('missing')

    def test_stale_observation(self):
        with self.assertRaisesRegex(ValueError,'debugger observation stopped'):self.simulate('stale')

    def test_unexpected_cpu_stops(self):
        for kind in ('paused','stepping'):
            with self.subTest(kind=kind),self.assertRaisesRegex(ValueError,'Unexpected native CPU stop'):
                self.simulate(kind)

    def test_memory_growth_after_warmup(self):
        with self.assertRaisesRegex(ValueError,'growth alarm: private_bytes'):self.simulate('memory')
        self.assertEqual(self.clock[0],62)
        self.assertEqual(self.record['resource_samples'][-1]['resources']['private_bytes'],167108865)

    def test_handle_growth_after_warmup(self):
        with self.assertRaisesRegex(ValueError,'growth alarm: handles'):self.simulate('handles')
        self.assertEqual(self.clock[0],62)
        self.assertEqual(self.record['resource_samples'][-1]['resources']['handles'],133)

    def test_driver_completion(self):
        record=self.simulate(driver=SimpleNamespace(poll=lambda:0,returncode=0))
        self.assertEqual(record['stop_reason'],'bounded menu actions completed')

    def test_driver_rejection(self):
        with self.assertRaisesRegex(ValueError,'Menu driver rejected'):
            self.simulate(driver=SimpleNamespace(poll=lambda:1,returncode=1))

    def test_driver_wall_limit(self):
        with self.assertRaisesRegex(TimeoutError,'Menu driver exceeded'):
            self.simulate(driver=SimpleNamespace(poll=lambda:None))


if __name__=='__main__':unittest.main(verbosity=2)
