# Copyright 2019 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import unittest

import make_runtime_features_utilities as util
from blinkbuild.name_style_converter import NameStyleConverter


def _feature(
    name, depends_on=[], implied_by=[], origin_trial_feature_name=None
):
    return {
        'name': name,
        'depends_on': depends_on,
        'implied_by': implied_by,
        'origin_trial_feature_name': origin_trial_feature_name,
    }


class MakeRuntimeFeaturesUtilitiesTest(unittest.TestCase):
    def test_cycle(self):
        # Cycle: 'c' => 'd' => 'e' => 'c'
        with self.assertRaisesRegexp(
            AssertionError, 'Cycle found in depends_on/implied_by graph'
        ):
            util.origin_trials(
                [
                    _feature('a', depends_on=['b']),
                    _feature('b'),
                    _feature('c', implied_by=['a', 'd']),
                    _feature('d', depends_on=['e']),
                    _feature('e', implied_by=['c']),
                ]
            )

    def test_bad_dependency(self):
        with self.assertRaisesRegexp(
            AssertionError, 'a: Depends on non-existent-feature: x'
        ):
            util.origin_trials([_feature('a', depends_on=['x'])])

    def test_bad_implication(self):
        with self.assertRaisesRegexp(
            AssertionError, 'a: Implied by non-existent-feature: x'
        ):
            util.origin_trials([_feature('a', implied_by=['x'])])
        with self.assertRaisesRegexp(
            AssertionError,
            'a: A feature must be in origin trial if implied by an origin trial feature: b',
        ):
            util.origin_trials(
                [
                    _feature('a', implied_by=['b']),
                    _feature('b', origin_trial_feature_name='b'),
                ]
            )

    def test_both_dependency_and_implication(self):
        with self.assertRaisesRegexp(
            AssertionError,
            'c: Only one of implied_by and depends_on is allowed',
        ):
            util.origin_trials(
                [
                    _feature('a'),
                    _feature('b'),
                    _feature('c', depends_on=['a'], implied_by=['b']),
                ]
            )

    def test_origin_trials(self):
        features = [
            _feature(NameStyleConverter('a')),
            _feature(
                NameStyleConverter('b'),
                depends_on=['a'],
                origin_trial_feature_name='b',
            ),
            _feature(NameStyleConverter('c'), depends_on=['b']),
            _feature(NameStyleConverter('d'), depends_on=['b']),
            _feature(NameStyleConverter('e'), depends_on=['d']),
        ]
        self.assertSetEqual(util.origin_trials(features), {'b', 'c', 'd', 'e'})

        features = [
            _feature('a'),
            _feature('b', depends_on=['x', 'y']),
            _feature('c', depends_on=['y', 'z']),
            _feature('x', depends_on=['a']),
            _feature('y', depends_on=['x'], origin_trial_feature_name='y'),
            _feature('z', depends_on=['y']),
        ]
        self.assertSetEqual(util.origin_trials(features), {'b', 'c', 'y', 'z'})

    def test_resolve_enterprise_policy_name(self):
        self.assertEqual(
            util.resolve_enterprise_policy_name(
                {'name': 'BoolFeature', 'enterprise_policy': True}
            ),
            'BoolFeatureEnabled',
        )
        self.assertEqual(
            util.resolve_enterprise_policy_name(
                {'name': 'StrFeature', 'enterprise_policy': 'CustomEnabled'}
            ),
            'CustomEnabled',
        )
        self.assertEqual(
            util.resolve_enterprise_policy_name(
                {'name': 'FalseStrFeature', 'enterprise_policy': 'False'}
            ),
            'False',
        )
        self.assertIsNone(
            util.resolve_enterprise_policy_name({'name': 'OmittedFeature'})
        )
        self.assertIsNone(
            util.resolve_enterprise_policy_name(
                {'name': 'FalseFeature', 'enterprise_policy': False}
            )
        )
        self.assertIsNone(
            util.resolve_enterprise_policy_name(
                {'name': 'EmptyFeature', 'enterprise_policy': ''}
            )
        )

    def test_validate_enterprise_policy(self):
        util.validate_enterprise_policy(
            {
                'name': 'ValidBoolPolicyFeature',
                'enterprise_policy': True,
                'browser_process_read_access': False,
                'browser_process_read_write_access': False,
                'implied_by': [],
                'depends_on': [],
            }
        )
        util.validate_enterprise_policy(
            {
                'name': 'ValidPolicyFeature',
                'enterprise_policy': 'ValidPolicyEnabled',
                'browser_process_read_access': False,
                'browser_process_read_write_access': False,
                'implied_by': [],
                'depends_on': [],
            }
        )
        util.validate_enterprise_policy(
            {
                'name': 'FalseStringPolicyFeature',
                'enterprise_policy': 'False',
                'browser_process_read_access': False,
                'browser_process_read_write_access': False,
                'implied_by': [],
                'depends_on': [],
            }
        )
        with self.assertRaisesRegex(
            AssertionError,
            'enterprise_policy must be true or a non-empty policy name string',
        ):
            util.validate_enterprise_policy(
                {
                    'name': 'FalsePolicyFeature',
                    'enterprise_policy': False,
                    'browser_process_read_access': False,
                    'browser_process_read_write_access': False,
                    'implied_by': [],
                    'depends_on': [],
                }
            )
        with self.assertRaisesRegex(
            AssertionError,
            'enterprise_policy must be true or a non-empty policy name string',
        ):
            util.validate_enterprise_policy(
                {
                    'name': 'EmptyPolicyFeature',
                    'enterprise_policy': '',
                    'browser_process_read_access': False,
                    'browser_process_read_write_access': False,
                    'implied_by': [],
                    'depends_on': [],
                }
            )
        with self.assertRaisesRegex(
            AssertionError,
            'enterprise_policy must be true or a non-empty policy name string',
        ):
            util.validate_enterprise_policy(
                {
                    'name': 'InvalidTypePolicyFeature',
                    'enterprise_policy': 123,
                    'browser_process_read_access': False,
                    'browser_process_read_write_access': False,
                    'implied_by': [],
                    'depends_on': [],
                }
            )
        with self.assertRaisesRegex(
            AssertionError,
            'enterprise_policy is not supported for features readable or '
            'writable through RuntimeFeatureStateOverrideContext',
        ):
            util.validate_enterprise_policy(
                {
                    'name': 'InvalidReadPolicyFeature',
                    'enterprise_policy': 'InvalidReadPolicyEnabled',
                    'browser_process_read_access': True,
                    'browser_process_read_write_access': False,
                    'implied_by': [],
                    'depends_on': [],
                }
            )
        with self.assertRaisesRegex(
            AssertionError,
            'enterprise_policy is not supported for features readable or '
            'writable through RuntimeFeatureStateOverrideContext',
        ):
            util.validate_enterprise_policy(
                {
                    'name': 'InvalidReadWritePolicyFeature',
                    'enterprise_policy': 'InvalidReadWritePolicyEnabled',
                    'browser_process_read_access': False,
                    'browser_process_read_write_access': True,
                    'implied_by': [],
                    'depends_on': [],
                }
            )
        with self.assertRaisesRegex(
            AssertionError,
            'enterprise_policy cannot be used with implied_by',
        ):
            util.validate_enterprise_policy(
                {
                    'name': 'InvalidImpliedByPolicyFeature',
                    'enterprise_policy': True,
                    'browser_process_read_access': False,
                    'browser_process_read_write_access': False,
                    'implied_by': ['OtherFeature'],
                    'depends_on': [],
                }
            )
        with self.assertRaisesRegex(
            AssertionError,
            'enterprise_policy cannot be used with depends_on',
        ):
            util.validate_enterprise_policy(
                {
                    'name': 'InvalidDependsOnPolicyFeature',
                    'enterprise_policy': True,
                    'browser_process_read_access': False,
                    'browser_process_read_write_access': False,
                    'implied_by': [],
                    'depends_on': ['OtherFeature'],
                }
            )

    def test_unique_enterprise_policy_features(self):
        features = [
            {'name': 'SharedPolicy', 'enterprise_policy': True},
            {'name': 'FeatureB', 'enterprise_policy': 'SharedPolicyEnabled'},
            {'name': 'OtherPolicy', 'enterprise_policy': True},
            {'name': 'FeatureD', 'enterprise_policy': 'CustomPolicyEnabled'},
        ]
        unique = util.unique_enterprise_policy_features(features)
        self.assertEqual(
            [f['name'] for f in unique],
            ['SharedPolicy', 'OtherPolicy', 'FeatureD'],
        )


if __name__ == "__main__":
    unittest.main()
