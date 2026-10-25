# SPDX-License-Identifier: MIT
"""Reject misleading content/cadence receipts using authored observations."""
import copy
import unittest
from xmb_content_report import summarize


def authored():
    return dict(schema='psprecomp.xmb-content-observations.v1',capacity=4096,overflow=0,
        loopNs=5000000,loopCalls=1441,housekeepingNs=1000000,
        rows=[dict(hostNs=1000000000+i*10000000,guestUs=i*16667,observeNs=1000,
            clockHz=222000000,buttons=0,vblanks=i,flips=i,
            changedPixels=-1 if i==0 else (10 if i%2==0 else 0),
            rgbFingerprintFNV1a64=f'{i//2:016x}') for i in range(1441)])


class ContentReportTests(unittest.TestCase):
    def call(self,r):return summarize(r,resume_ns=900000000,exit_ns=16000000000)
    def test_repeated_images_do_not_count_as_changes(self):
        r=self.call(authored())
        self.assertGreater(r['post_warmup_repeated_images'],400)
        self.assertGreater(r['post_warmup_changed_images'],400)
        self.assertEqual(r['changed_image_guest_intervals_ms']['p50'],33.334)
        self.assertFalse(r['desktop_performance_audio_latency_lle_or_original_hardware_qualified'])
    def test_invalid_receipts_reject(self):
        cases=[('overflow',lambda r:r.update(overflow=1)),
            ('clock',lambda r:r['rows'][800].update(clockHz=333000000)),
            ('readback gap',lambda r:r['rows'][800].update(changedPixels=-2)),
            ('out of order',lambda r:r['rows'][800].update(hostNs=r['rows'][799]['hostNs'])),
            ('out of process',lambda r:r['rows'][800].update(hostNs=999999999999)),
            ('pixel bound',lambda r:r['rows'][800].update(changedPixels=130561)),
            ('fingerprint',lambda r:r['rows'][801].update(rgbFingerprintFNV1a64='ffffffffffffffff')),
            ('timing overlap',lambda r:r.update(loopNs=16000000000)),
            ('truncated',lambda r:r.update(rows=r['rows'][:500])),
            ('stale baseline',lambda r:r['rows'][2].update(changedPixels=-2))]
        for name,mutate in cases:
            with self.subTest(name=name):
                r=copy.deepcopy(authored());mutate(r)
                with self.assertRaises(ValueError):self.call(r)


if __name__=='__main__':unittest.main()
