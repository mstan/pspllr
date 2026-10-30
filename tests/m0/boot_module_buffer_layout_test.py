"""Original Init's cleanup constraints on producer buffer placement.

These structural fixtures do not stand in for a firmware boot. The actual
owned-input run and original-code evidence are recorded separately.
"""
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools/boot"))
import derive_boot_layout as layout


class ModuleBufferLayoutTests(unittest.TestCase):
    def test_default_packing_uses_upper_init_branch_and_preserves_inputs(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "kd").mkdir()
            first = b"~PSP" + bytes(65)
            second = b"~PSP" + bytes(60)
            (root / "kd/a.prx").write_bytes(first)
            (root / "kd/b.prx").write_bytes(second)
            modules = [layout.ModuleRecord(i, i * 16, (), f"/kd/{name}.prx", 0x00010001)
                       for i, name in enumerate(("a", "b"))]
            mode = layout.ModeRecord(0, 2, 1, 2, ())
            rows = layout.derive_module_descriptors(root, modules, mode,
                btcnf_guest_address=0x88651000, descriptor_base=0x88652000,
                module_buffer_base=layout.STRUCT_LAYOUT["module_buffer_base"], unknown24=0)
            self.assertEqual([r["buffer_address"] for r in rows], ["0x89000000", "0x89000080"])
            self.assertEqual([r["raw_size"] for r in rows], [69, 64])
            self.assertEqual((root / "kd/a.prx").read_bytes(), first)
            self.assertEqual((root / "kd/b.prx").read_bytes(), second)

    def test_previous_packing_reproduces_wrapped_cleanup_and_rejects(self):
        # These are the retained failing range's original start/end, not
        # invented hardware values or an execution success fixture.
        end = 0x889B85B0
        self.assertGreater((0x88800000 - end) & 0xFFFFFFFF, 0x02000000)
        with self.assertRaisesRegex(layout.LayoutError, "Init cleanup wrap"):
            layout.validate_module_buffer_span(0x88800000, end, 0)

    def test_lower_buffer_span_must_fit_cleanup_boundaries(self):
        layout.validate_module_buffer_span(0x88600000, 0x88800000, 0)
        for start, end in ((0x885FFFC0, 0x88600000), (0x887FFFC0, 0x88800040),
                           (0x88800000, 0x88800040), (0x88900000, 0x88900040)):
            with self.subTest(start=start, end=end), self.assertRaises(layout.LayoutError):
                layout.validate_module_buffer_span(start, end, 0)

    def test_upper_branch_and_unknown24_cannot_erase_live_buffers(self):
        layout.validate_module_buffer_span(0x89000000, 0x8A000000, 0)
        layout.validate_module_buffer_span(0x88800000, 0x88900000, 1)
        for start, end in ((0x88600000, 0x88700000), (0x885FFFC0, 0x88600040)):
            with self.subTest(start=start, end=end), self.assertRaisesRegex(layout.LayoutError, "unconditional"):
                layout.validate_module_buffer_span(start, end, 1)

    def test_out_of_ram_and_wrapping_spans_reject(self):
        for start, end in ((0x87FFFFFF, 0x88900000), (0x88900000, 0x8A000001),
                           (0x88900000, 0x88800000)):
            with self.subTest(start=start, end=end), self.assertRaisesRegex(layout.LayoutError, "K0 Main RAM"):
                layout.validate_module_buffer_span(start, end, 0)

    def test_original_init_uses_only_unknown24_low_byte(self):
        with self.assertRaisesRegex(layout.LayoutError, "Init cleanup wrap"):
            layout.validate_module_buffer_span(0x88800000, 0x88800040, 0x100)
        layout.validate_module_buffer_span(0x88800000, 0x88800040, 0x101)

    def test_descriptor_pipeline_rejects_the_previous_default(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "kd").mkdir()
            (root / "kd/a.prx").write_bytes(b"~PSP" + bytes(60))
            with self.assertRaisesRegex(layout.LayoutError, "Init cleanup wrap"):
                layout.derive_module_descriptors(root,
                    [layout.ModuleRecord(0, 0, (), "/kd/a.prx", 0x00010001)],
                    layout.ModeRecord(0, 1, 1, 2, ()), btcnf_guest_address=0x88651000,
                    descriptor_base=0x88652000, module_buffer_base=0x88800000, unknown24=0)


if __name__ == "__main__":
    unittest.main()
