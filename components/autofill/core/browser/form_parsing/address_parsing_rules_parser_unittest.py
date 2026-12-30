# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

# Unit tests for address_parsing_rules_parser.py.

import io
import pathlib
import sys
import unittest

sys.path.append(str(pathlib.Path(__file__).resolve().parent))
import address_parsing_rules_parser as rules_parser


def _minimal_config():
    return {
        'default': {
            'prefer_label': False,
            'skip_score': -0.01,
            'tier_offsets': {
                'name_and_high_label': 0.1,
                'preferred_only': 0.05,
                'other_only': 0.0,
                'low_label_only': -0.05,
            },
            'allow_interior_empty_label_skip': True,
        },
    }


class AddressParsingRulesParserTest(unittest.TestCase):
    # Verifies a valid `default` config parses scalar fields and tier offsets.
    def test_valid_default_config_parses_all_fields(self):
        default_scope, countries = rules_parser.parse_config(_minimal_config())
        self.assertFalse(default_scope['prefer_label'])
        self.assertEqual(default_scope['skip_score'], -0.01)
        self.assertEqual(
            default_scope['tier_offsets']['name_and_high_label'], 0.1
        )
        self.assertTrue(default_scope['allow_interior_empty_label_skip'])
        self.assertEqual(countries, {})

    # Verifies unknown scope keys and missing `tier_offsets` keys are rejected.
    def test_rejects_unknown_and_missing_keys(self):
        cfg = _minimal_config()
        cfg['default']['bogus'] = 1
        with self.assertRaisesRegex(ValueError, 'unknown key'):
            rules_parser.parse_config(cfg)

        cfg = _minimal_config()
        del cfg['default']['tier_offsets']['low_label_only']
        with self.assertRaisesRegex(ValueError, 'missing tier_offsets'):
            rules_parser.parse_config(cfg)

    # Verifies booleans and non-finite floats are rejected as numeric scores.
    def test_rejects_bool_and_non_finite_numbers(self):
        cfg = _minimal_config()
        cfg['default']['skip_score'] = True
        with self.assertRaisesRegex(ValueError, 'expected number'):
            rules_parser.parse_config(cfg)

        cfg = _minimal_config()
        cfg['default']['skip_score'] = float('inf')
        with self.assertRaisesRegex(ValueError, 'expected finite number'):
            rules_parser.parse_config(cfg)

    # Verifies `load_yaml` rejects duplicate mapping keys instead of silently
    # overwriting earlier entries.
    def test_load_yaml_rejects_duplicate_keys(self):
        with self.assertRaisesRegex(ValueError, 'duplicate key'):
            rules_parser.load_yaml(io.StringIO('a: 1\na: 2\n'))

    # Verifies `load_yaml` supports YAML merge-key (`<<`) overrides while still
    # rejecting duplicate explicit keys in the overriding mapping.
    def test_load_yaml_handles_merge_key_overrides(self):
        doc = (
            'a: &a\n'
            '  x: 1\n'
            '  y: 2\n'
            'b: &b\n'
            '  x: 10\n'
            '  z: 3\n'
            'single:\n'
            '  <<: *a\n'
            '  x: 99\n'
            'multi:\n'
            '  <<: [*a, *b]\n'
        )
        parsed = rules_parser.load_yaml(io.StringIO(doc))
        self.assertEqual(parsed['single'], {'x': 99, 'y': 2})
        self.assertEqual(parsed['multi'], {'x': 1, 'y': 2, 'z': 3})

        dup_override = 'a: &a\n  x: 1\nchild:\n  <<: *a\n  x: 2\n  x: 3\n'
        with self.assertRaisesRegex(ValueError, 'duplicate key'):
            rules_parser.load_yaml(io.StringIO(dup_override))

    # Verifies non-mapping `!!map` nodes and unhashable keys raise PyYAML's
    # `ConstructorError` rather than raw `TypeError`/`ValueError`.
    def test_load_yaml_rejects_non_mapping_and_unhashable_keys(self):
        ctor_error = rules_parser.pyyaml.constructor.ConstructorError
        with self.assertRaises(ctor_error):
            rules_parser.load_yaml(io.StringIO('!!map 123\n'))
        with self.assertRaises(ctor_error):
            rules_parser.load_yaml(io.StringIO('{[1, 2]: a}\n'))


if __name__ == '__main__':
    unittest.main()
