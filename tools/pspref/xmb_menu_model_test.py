# SPDX-License-Identifier: MIT
"""A model-specific traversal must reject another or an unknown session model."""
import unittest
from xmb_menu_driver import validate_model_selection


class MenuModelTests(unittest.TestCase):
    def test_matching_and_historical_routes(self):
        validate_model_selection({'psp_model':0},{'configured_model':0})
        validate_model_selection({'psp_model':1},{'configured_model':1})
        validate_model_selection({}, {})
    def test_wrong_missing_or_invalid_model_rejects(self):
        for spec,ready in [({'psp_model':0},{'configured_model':1}),
            ({'psp_model':0},{}),({'psp_model':True},{'configured_model':1}),
            ({'psp_model':2},{'configured_model':2}),({'psp_model':0},{'configured_model':False})]:
            with self.subTest(spec=spec,ready=ready),self.assertRaises(ValueError):
                validate_model_selection(spec,ready)


if __name__=='__main__':unittest.main()
