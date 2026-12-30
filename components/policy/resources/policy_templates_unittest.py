# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import unittest

import policy_templates as pt


class TestSensitivePolicyNoticeAppender(unittest.TestCase):
    def testContainsSensitivePolicyNotices_NoNotices(self):
        policy = {'desc': "Some text.\n More text."}

        self.assertFalse(pt._ContainsSensitivePolicyNotices(policy))

    def testContainsSensitivePolicyNotices_SingleNotice(self):
        policy = {
            'desc': f"Some text.\n{pt.SENSITIVE_POLICY_NOTICES['win']} More text."
        }

        self.assertTrue(pt._ContainsSensitivePolicyNotices(policy))

    def testContainsSensitivePolicyNotices_MultipleNotices(self):
        policy = {
            'desc': (
                f"Some text.\n{pt.SENSITIVE_POLICY_NOTICES['win']}\n"
                f"{pt.SENSITIVE_POLICY_NOTICES['mac']}"
            )
        }

        self.assertTrue(pt._ContainsSensitivePolicyNotices(policy))

    def testAppendSensitivePolicyNotices_PlatformWithNoSensitiveNotice(self):
        policy_orig_desc = "Original desc."
        policy = {
            'desc': policy_orig_desc,
            'supported_on': ['chrome.linux:80-'],
        }

        pt._AppendSensitivePolicyNotices(policy)

        self.assertEqual(policy['desc'], policy_orig_desc)

    def testAppendSensitivePolicyNotices_SinglePlatform(self):
        policy = {'desc': "Original desc.", 'supported_on': ['chrome.win:80-']}

        pt._AppendSensitivePolicyNotices(policy)

        expected_desc = (
            f"Original desc.\n\n{pt.SENSITIVE_POLICY_NOTICES['win']}"
        )
        self.assertEqual(policy['desc'], expected_desc)

    def testAppendSensitivePolicyNotices_AppendMultiplePlatformsInOrder(self):
        policy = {
            'desc': "Original desc.",
            'supported_on': ['chrome.mac:80-'],
            'future_on': ['chrome.*:80-'],
        }

        pt._AppendSensitivePolicyNotices(policy)

        expected_desc = (
            "Original desc.\n\n"
            f"{pt.SENSITIVE_POLICY_NOTICES['win']}\n\n"
            f"{pt.SENSITIVE_POLICY_NOTICES['mac']}"
        )
        self.assertEqual(policy['desc'], expected_desc)


class TestGetPolicyTypeFromSchema(unittest.TestCase):
    def testBooleanSchema(self):
        policy = {'name': 'BoolPolicy', 'schema': {'type': 'boolean'}}
        self.assertEqual(pt.GetPolicyTypeFromSchema(policy), 'main')

    def testIntegerSchema(self):
        policy = {'name': 'IntPolicy', 'schema': {'type': 'integer'}}
        self.assertEqual(pt.GetPolicyTypeFromSchema(policy), 'int')

    def testIntegerEnumSchema(self):
        policy = {
            'name': 'IntEnumPolicy',
            'schema': {'type': 'integer', 'enum': [0, 1]},
            'items': [
                {'name': 'Zero', 'value': 0},
                {'name': 'One', 'value': 1},
            ],
        }
        self.assertEqual(pt.GetPolicyTypeFromSchema(policy), 'int-enum')

    def testStringSchema(self):
        policy = {'name': 'StringPolicy', 'schema': {'type': 'string'}}
        self.assertEqual(pt.GetPolicyTypeFromSchema(policy), 'string')

    def testStringEnumSchema(self):
        policy = {
            'name': 'StringEnumPolicy',
            'schema': {'type': 'string', 'enum': ['a', 'b']},
            'items': [
                {'name': 'OptionA', 'value': 'a'},
                {'name': 'OptionB', 'value': 'b'},
            ],
        }
        self.assertEqual(pt.GetPolicyTypeFromSchema(policy), 'string-enum')

    def testArrayOfStringsSchema(self):
        policy = {
            'name': 'ListPolicy',
            'schema': {'type': 'array', 'items': {'type': 'string'}},
        }
        self.assertEqual(pt.GetPolicyTypeFromSchema(policy), 'list')

    def testArrayOfStringEnumsSchema(self):
        policy = {
            'name': 'StringEnumListPolicy',
            'schema': {
                'type': 'array',
                'items': {'type': 'string', 'enum': ['one', 'two']},
            },
        }
        self.assertEqual(pt.GetPolicyTypeFromSchema(policy), 'string-enum-list')

    def testArrayOfObjectsWithPropertiesSchema(self):
        policy = {
            'name': 'ObjectListPolicy',
            'schema': {
                'type': 'array',
                'items': {
                    'type': 'object',
                    'properties': {'key': {'type': 'string'}},
                },
            },
        }
        self.assertEqual(pt.GetPolicyTypeFromSchema(policy), 'dict')

    def testArrayOfObjectRefSchema(self):
        common_schemas = {
            'ItemObject': {
                'type': 'object',
                'properties': {'key': {'type': 'string'}},
            },
            'ItemString': {'type': 'string'},
        }
        object_ref_policy = {
            'name': 'ObjectRefListPolicy',
            'schema': {'type': 'array', 'items': {'$ref': 'ItemObject'}},
        }
        self.assertEqual(
            pt.GetPolicyTypeFromSchema(object_ref_policy, common_schemas),
            'dict',
        )

        string_ref_policy = {
            'name': 'StringRefListPolicy',
            'schema': {'type': 'array', 'items': {'$ref': 'ItemString'}},
        }
        self.assertEqual(
            pt.GetPolicyTypeFromSchema(string_ref_policy, common_schemas),
            'list',
        )

    def testObjectSchemaWithoutUrlAndHashIsDict(self):
        policy = {
            'name': 'DictPolicy',
            'schema': {
                'type': 'object',
                'properties': {'foo': {'type': 'string'}},
            },
        }
        self.assertEqual(pt.GetPolicyTypeFromSchema(policy), 'dict')

    def testAllowlistedObjectSchemaWithUrlAndHashIsDict(self):
        policy = {
            'name': 'PluginVmImage',
            'schema': {
                'type': 'object',
                'properties': {
                    'url': {'type': 'string'},
                    'hash': {'type': 'string'},
                },
            },
        }
        self.assertEqual(pt.GetPolicyTypeFromSchema(policy), 'dict')

    def testObjectSchemaWithUrlAndHashIsExternal(self):
        policy = {
            'name': 'ExternalPolicy',
            'schema': {
                'type': 'object',
                'properties': {
                    'url': {'type': 'string'},
                    'hash': {'type': 'string'},
                },
            },
        }
        self.assertEqual(pt.GetPolicyTypeFromSchema(policy), 'external')

    def testTopLevelRefResolution(self):
        common_schemas = {
            'CommonBool': {'type': 'boolean'},
        }
        policy = {
            'name': 'RefPolicy',
            'schema': {'$ref': 'CommonBool'},
        }
        self.assertEqual(
            pt.GetPolicyTypeFromSchema(policy, common_schemas), 'main'
        )

    def testMissingSchemaRaisesNotImplementedError(self):
        with self.assertRaises(NotImplementedError):
            pt.GetPolicyTypeFromSchema({'name': 'NoSchemaPolicy'})

        with self.assertRaises(NotImplementedError):
            pt.GetPolicyTypeFromSchema({})

    def testUnknownTopLevelRefRaisesNotImplementedError(self):
        with self.assertRaises(NotImplementedError):
            pt.GetPolicyTypeFromSchema({'schema': {'$ref': 'UnknownRef'}}, {})

    def testBuildPolicyTemplateDeducesType(self):
        template_data = {
            'policies': {
                'policies': {1: 'RefArrayPolicy', 2: 'ExplicitTypePolicy'},
                'atomic_groups': {},
            },
            'policy_definitions': {
                'TestGroup': {
                    'caption': 'Test Group',
                    'desc': 'Test Group Description',
                    'policies': {
                        'RefArrayPolicy': {
                            'schema': {
                                'type': 'array',
                                'items': {'$ref': 'CommonObject'},
                            },
                        },
                        'ExplicitTypePolicy': {
                            'type': 'main',
                            'schema': {'type': 'boolean'},
                        },
                    },
                    'policy_atomic_groups': {},
                },
            },
            'common_schemas': {
                'CommonObject': {
                    'type': 'object',
                    'properties': {'value': {'type': 'string'}},
                },
            },
            'manual_device_policy_proto_map': {},
            'legacy_device_policy_proto_map': {},
            'messages': {},
            'risk_tag_definitions': {},
        }

        built = pt._BuildPolicyTemplate(template_data)
        policies_by_name = {
            entry['name']: entry for entry in built['policy_definitions']
        }
        self.assertEqual(policies_by_name['RefArrayPolicy']['type'], 'dict')
        self.assertEqual(policies_by_name['ExplicitTypePolicy']['type'], 'main')

    def testBuildPolicyTemplateRaisesOnUnknownSchemaType(self):
        template_data = {
            'policies': {
                'policies': {1: 'BadSchemaPolicy'},
                'atomic_groups': {},
            },
            'policy_definitions': {
                'TestGroup': {
                    'caption': 'Test Group',
                    'desc': 'Test Group Description',
                    'policies': {
                        'BadSchemaPolicy': {'schema': {'type': 'unknown'}},
                    },
                    'policy_atomic_groups': {},
                },
            },
            'common_schemas': {},
            'manual_device_policy_proto_map': {},
            'legacy_device_policy_proto_map': {},
            'messages': {},
            'risk_tag_definitions': {},
        }
        with self.assertRaises(ValueError):
            pt._BuildPolicyTemplate(template_data)


class TestLoadPolicyYamlStrict(unittest.TestCase):
    def testValidYaml(self):
        yaml_text = (
            'caption: Example\n'
            'tags:\n'
            '  - google-sharing\n'
            'example_value:\n'
            '  - name: rule1\n'
            '    destinations:\n'
            '      - os_clipboard\n'
            '  - name: rule2\n'
            '    destinations:\n'
            '      - file_download\n'
        )
        data = pt.LoadPolicyYamlStrict(yaml_text)
        self.assertEqual(data['caption'], 'Example')
        self.assertEqual(data['tags'], ['google-sharing'])
        self.assertEqual(len(data['example_value']), 2)

    def testDuplicateTopLevelKeyRaises(self):
        yaml_text = 'caption: Example\ntags:\n  - google-sharing\ntags: []\n'
        with self.assertRaises(pt.pyyaml.constructor.ConstructorError) as ctx:
            pt.LoadPolicyYamlStrict(yaml_text)
        self.assertIn("found duplicate key 'tags'", str(ctx.exception))

    def testDuplicateNestedKeyRaises(self):
        yaml_text = (
            'schema:\n'
            '  type: object\n'
            '  properties:\n'
            '    foo:\n'
            '      type: string\n'
            '    foo:\n'
            '      type: integer\n'
        )
        with self.assertRaises(pt.pyyaml.constructor.ConstructorError) as ctx:
            pt.LoadPolicyYamlStrict(yaml_text)
        self.assertIn("found duplicate key 'foo'", str(ctx.exception))

    def testDuplicateKeyInListOfMappingsRaises(self):
        yaml_text = (
            'example_value:\n'
            '  - name: rule1\n'
            '    destinations:\n'
            '      - os_clipboard\n'
            '    destinations:\n'
            '      - file_download\n'
        )
        with self.assertRaises(pt.pyyaml.constructor.ConstructorError) as ctx:
            pt.LoadPolicyYamlStrict(yaml_text)
        self.assertIn("found duplicate key 'destinations'", str(ctx.exception))

    def testUnhashableKeyRaisesConstructorError(self):
        with self.assertRaises(pt.pyyaml.constructor.ConstructorError):
            pt.LoadPolicyYamlStrict('[1, 2]: value\n')


if __name__ == '__main__':
    unittest.main()
