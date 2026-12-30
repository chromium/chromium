#!/usr/bin/env python3
# Copyright 2022 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import argparse
import collections.abc
import glob
import json
import copy
import os
import re
import sys

# This script runs in Chromium and ChromiumOS.
try:
    # Chromium.
    _SRC_PATH = os.path.abspath(
        os.path.join(os.path.dirname(__file__), '..', '..', '..')
    )
    sys.path.append(os.path.join(_SRC_PATH, 'third_party'))
    import pyyaml
except ImportError:
    # ChromiumOS.
    # Some consumers (ChromiumOS ebuilds) of this script have pyyaml already in
    # their environment and may not have access to the full Chromium repository
    # nor the exact file structure. Import based on the Chromium third_party may
    # not always be possible.
    # Those consumers may install pyyaml in their environment and import it with
    # the name of the module instead as per the library documentation.
    # For compatibility reasons, please refer to
    # https://source.chromium.org/chromium/chromium/src/+/main:third_party/pyyaml/README.chromium
    # to know which version of pyyaml to use.
    import yaml as pyyaml


class _UniqueKeySafeLoader(pyyaml.SafeLoader):
    '''SafeLoader subclass that rejects duplicate YAML mapping keys.'''

    def construct_mapping(self, node, deep=False):
        if isinstance(node, pyyaml.MappingNode):
            self.flatten_mapping(node)
            seen_keys = set()
            for key_node, _ in node.value:
                key = self.construct_object(key_node, deep=deep)
                if isinstance(key, collections.abc.Hashable):
                    if key in seen_keys:
                        raise pyyaml.constructor.ConstructorError(
                            'while constructing a mapping',
                            node.start_mark,
                            f'found duplicate key {key!r}',
                            key_node.start_mark,
                        )
                    seen_keys.add(key)
        return super().construct_mapping(node, deep=deep)


def LoadPolicyYamlStrict(stream):
    '''Loads a YAML document, raising ConstructorError on duplicate keys.'''
    return pyyaml.load(stream, Loader=_UniqueKeySafeLoader)


def _SafeListDir(directory):
    '''Wrapper around os.listdir() that ignores files created by Finder.app.'''
    # On macOS, Finder.app creates .DS_Store files when a user visit a
    # directory causing failure of the script laters on because there
    # are no such group as .DS_Store. Skip the file to prevent the error.
    return filter(
        lambda name: name != '.DS_Store', sorted(os.listdir(directory))
    )


TEMPLATES_PATH = os.path.relpath(
    os.path.join(os.path.dirname(__file__), 'templates')
)

DEFAULT_TEMPLATES_GEN_PATH = os.path.join(
    os.path.dirname(__file__), 'policy_templates.json'
)

POLICY_DEFINITIONS_KEY = 'policy_definitions'

# Notices will be appended to sensitive policy descriptions
# in the order they appear here.
# LINT.IfChange(sensitive_policy_notices)
SENSITIVE_POLICY_NOTICES = {
    'win': (
        'On <ph name="MS_WIN_NAME">Microsoft® Windows®</ph>, this policy '
        'is only available on instances that are joined to a <ph '
        'name="MS_AD_NAME">Microsoft® Active Directory®</ph> domain, '
        'joined to <ph name="MS_AAD_NAME">Microsoft® Azure® Active '
        'Directory®</ph> or enrolled in <ph '
        'name="CHROME_ENTERPRISE_CORE_NAME">Chrome Enterprise '
        'Core</ph>.'
    ),
    'mac': (
        'On <ph name="MAC_OS_NAME">macOS</ph>, this policy is only '
        'available on instances that are managed via MDM, joined to a '
        'domain via MCX or enrolled in <ph '
        'name="CHROME_ENTERPRISE_CORE_NAME">Chrome Enterprise '
        'Core</ph>.'
    ),
}
# LINT.ThenChange(/docs/enterprise/description_guidelines.md:sensitive_policy_notices)

# Used to detect sensitive policies that already have notices
# manually added to their descriptions.
SENSITIVE_POLICIES_WITH_MANUAL_NOTICE_PATTERN = {
    'win': (
        r"^\s*On <ph name=\"MS_WIN_NAME\">Microsoft® Windows®</ph>, this "
        r"policy is only available on instances"
    ),
    'mac': (
        r"^\s*On <ph name=\"MAC_OS_NAME\">macOS</ph>, this policy is only "
        r"available on instances"
    ),
}


# List of policies which are type 'dict' but should be type 'external'
# according to their schema. There are several reasons for such exceptions:
# - The file being downloaded is large (on the order of GB)
# - The downloaded file shouldn't be publicly accessible
EXTERNAL_TYPE_MISMATCH_ALLOWLIST = ['PluginVmImage']


def GetPolicyTypeFromSchema(policy, schemas_by_id=None):
    '''Deduces the policy type string from the policy's schema and sibling
    `items` field.

    Args:
      policy: Dictionary representing a single policy definition.
      schemas_by_id: Optional dictionary mapping common schema IDs to schemas.

    Raises:
      NotImplementedError: If the policy has no schema or references an unknown
        `$ref`.
    '''
    if schemas_by_id is None:
        schemas_by_id = {}

    schema = policy.get('schema')
    if not schema:
        raise NotImplementedError(
            'Policy %s does not have a schema. A schema must be implemented '
            'for all non-group type policies.' % policy.get('name')
        )

    if '$ref' in schema:
        ref_name = schema['$ref']
        if ref_name not in schemas_by_id:
            raise NotImplementedError(
                'Policy %s uses unknown $ref %s in schema. If you are '
                'removing a $ref that is no longer used, please remove it in a '
                'separate CL.' % (policy.get('name'), ref_name)
            )
        schema = schemas_by_id[ref_name]

    schema_type = schema.get('type')
    if schema_type == 'boolean':
        return 'main'
    elif schema_type == 'integer':
        if policy.get('items'):
            return 'int-enum'
        return 'int'
    elif schema_type == 'string':
        if policy.get('items'):
            return 'string-enum'
        return 'string'
    elif schema_type == 'array':
        schema_items = schema.get('items')
        if schema_items.get('type') == 'string' and schema_items.get('enum'):
            return 'string-enum-list'
        elif schema_items.get('type') == 'object' and schema_items.get(
            'properties'
        ):
            return 'dict'
        elif (
            '$ref' in schema_items
            and schemas_by_id[schema_items['$ref']].get('type') == 'object'
        ):
            return 'dict'
        return 'list'
    elif schema_type == 'object':
        schema_properties = schema.get('properties')
        if (
            schema_properties
            and schema_properties.get('url')
            and schema_properties.get('hash')
            and policy.get('name') not in EXTERNAL_TYPE_MISMATCH_ALLOWLIST
        ):
            return 'external'
        return 'dict'
    return None


def _SubstituteSchemaRefNames(
    node, child_key, common_schema, parent_refs, refs_seen
):
    '''Converts recursively objects with the key '$ref' into their actual schema.'''

    if (
        not isinstance(node, dict)
        or child_key not in node
        or not isinstance(node[child_key], dict)
    ):
        return
    if '$ref' in node[child_key]:
        ref_name = node[child_key]['$ref']
        # If the parent has the same id as child, leave the child's ref to avoid
        # infinite loop.
        if ref_name not in parent_refs:
            node[child_key] = copy.deepcopy(common_schema[ref_name])
            parent_refs.add(ref_name)
        # If the schema has been seen already, only keep a reference to the first to
        # avoid having the same ref defined at multiple places.
        if ref_name not in refs_seen:
            node[child_key]['id'] = ref_name
        refs_seen.add(ref_name)

    for ck in sorted(node[child_key].keys()):
        # Copy parents ref so that parents are unique for each child branch and do
        # not mix with sibling nodes.
        _SubstituteSchemaRefNames(
            node[child_key], ck, common_schema, parent_refs.copy(), refs_seen
        )


def _SubstituteSchemaRefs(policies, common_schema):
    '''Converts objects with the key '$ref' into their actual schema.

    Args:
      policies: List of policies.
      common_schema: Dictionary of schemas by their ref names.'''
    policy_list = [policy for policy in policies if 'schema' in policy]

    refs_seen = set()
    for policy in sorted(policy_list, key=lambda policy: policy['id']):
        parent_refs = set()
        _SubstituteSchemaRefNames(
            policy, 'schema', common_schema, parent_refs, refs_seen
        )
        parent_refs = set()
        _SubstituteSchemaRefNames(
            policy, 'validation_schema', common_schema, parent_refs, refs_seen
        )


def _ContainsSensitivePolicyNotices(policy):
    '''
    Returns True if the sensitive policy contains
    any of the required notices in its description.
    '''

    for pattern in SENSITIVE_POLICIES_WITH_MANUAL_NOTICE_PATTERN.values():
        if re.search(pattern, policy['desc'], re.MULTILINE):
            return True

    return False


def _AppendSensitivePolicyNotices(policy):
    '''
    Appends required notices to the description of
    the given sensitive policy, based on the platforms
    it supports or where it's under development.
    '''

    vspace = "\n\n"

    supported_platforms = " ".join(
        policy.get('supported_on', []) + policy.get('future_on', [])
    )

    is_supported = lambda platform: (  # noqa: E731
        'chrome.*' in supported_platforms or platform in supported_platforms
    )

    for platform, notice in SENSITIVE_POLICY_NOTICES.items():
        if is_supported(platform):
            policy['desc'] += vspace + notice


def _BuildPolicyTemplate(data):
    '''
    Converts data into the format of the old policy_templates.json so that it
    can be used in policy_templates.grd

    Schema : {
      "policy_definitions": {
        "type": "list",
        "items": {
          "id": { "type": "number" },
          "name": "string",
          "policies": { "type": "list", "items": "string" } // for policy groups.
          // See components/policy/resources/new_policy_templates/policy.yaml
          // for the other variables/
        }
      },
      "messages": {
        "type": "Object",
        "patternProperties": {
          "[A-Za-z]": { "desc": "string", "text": "String" }
        }
      },
      //components/policy/resources/templates/manual_device_policy_proto_map.yaml
      // Includes policies where generate_device_proto is true.
      "device_policy_proto_map": {
        "type": "Object",
        "patternProperties": {
          "[A-Za-z]": { "type": "Object", "properties": "String" }
        }
      },
      // Only lists of 2 items
      "legacy_device_policy_proto_map": { "type": "list", "items": "String" },
      //components/policy/resources/templates/messages.yaml
      "messages": {
        "type": "Object",
        "patternProperties": {
          "[A-Za-z]": {
            "type": "Object",
            "properties": { "text": string, "description": "string" }
        }
      },
      "risk_tag_definitions": {
        "type": "list",
        "items": {
          "name": "string",
          "description": "string",
          "user-description": "string"
        }
      },
      "policy_atomic_group_definitions": {
        "type": "list",
        "items": {
          "id": { "type": "number" },
          "name": "string",
          "caption": "string",
          "policies": { "type": "list", "items": "string" } // for policy groups.
          // See components/policy/resources/new_policy_templates/policy.yaml
          // for the other variables/
        }
      },
      "placeholders": { "type": "list" },
      "deleted_policy_ids": { "type": "list", "items": { "type": "number" } },
      "deleted_atomic_policy_group_ids": {
        "type": "list",
        "items": { "type": "number" }
      },
      "highest_id_currently_used": {  "type": "number" },
      "highest_atomic_group_id_currently_used": {  "type": "number" },
      // A list of sensitive policies that already have notices
      // manually added to their descriptions.
      "sensitive_policies_with_manual_notices": {
        "type": "list",
        "items": "string"
      },
    }
    '''

    policy_name_id = {
        name: id for id, name in data['policies']['policies'].items() if name
    }
    atomic_group_name_id = {
        name: id
        for id, name in data['policies']['atomic_groups'].items()
        if name
    }

    policy_groups = [
        {
            'name': group_name,
            'type': 'group',
            'caption': group['caption'],
            'desc': group['desc'],
            'policies': list(group['policies']),
        }
        for group_name, group in data[POLICY_DEFINITIONS_KEY].items()
    ]

    sensitive_policies_with_manual_notices = []
    policies = []
    atomic_groups = []
    for group in data[POLICY_DEFINITIONS_KEY].values():
        for policy_name, policy in group['policies'].items():
            if policy.get('sensitive', False):
                if _ContainsSensitivePolicyNotices(policy):
                    sensitive_policies_with_manual_notices.append(policy_name)
                else:
                    _AppendSensitivePolicyNotices(policy)

            policy_dict = {
                'id': policy_name_id[policy_name],
                'name': policy_name,
                **policy,
            }
            policy_type = GetPolicyTypeFromSchema(
                policy_dict, data['common_schemas']
            )
            if policy_type is None:
                raise ValueError(
                    f'Could not deduce policy type for {policy_name}'
                )
            policy_dict['type'] = policy_type
            policies.append(policy_dict)

        for name, atomic_group in group['policy_atomic_groups'].items():
            atomic_groups.append(
                {'id': atomic_group_name_id[name], 'name': name, **atomic_group}
            )

    device_policy_proto_map = data['manual_device_policy_proto_map'].copy()

    for policy in policies:
        if not policy.get('device_only', False):
            continue

        if not policy.get('generate_device_proto', True):
            continue

        device_policy_proto_map[policy['name']] = policy['name'] + '.value'

    result = {
        POLICY_DEFINITIONS_KEY: policies + policy_groups,
        'deleted_policy_ids': [
            id for id, name in data['policies']['policies'].items() if not name
        ],
        'highest_id_currently_used': len(data['policies']['policies']),
        'policy_atomic_group_definitions': atomic_groups,
        'deleted_atomic_policy_group_ids': [
            id
            for id, name in data['policies']['atomic_groups'].items()
            if not name
        ],
        'highest_atomic_group_id_currently_used': len(
            data['policies']['atomic_groups']
        ),
        'placeholders': [],
        'legacy_device_policy_proto_map': [],
        'device_policy_proto_map': device_policy_proto_map,
        'messages': data['messages'],
        'risk_tag_definitions': [
            {'name': name, **value}
            for name, value in data['risk_tag_definitions'].items()
        ],
        'sensitive_policies_with_manual_notices': (
            sorted(sensitive_policies_with_manual_notices)
        ),
    }
    for key, values in data['legacy_device_policy_proto_map'].items():
        for item in values:
            result['legacy_device_policy_proto_map'].append([key, item])

    _SubstituteSchemaRefs(
        result[POLICY_DEFINITIONS_KEY], data['common_schemas']
    )

    return result


def _GetMetadata():
    '''Returns an object containing the policy metadata in order to build the
    policy definition template.'''
    result = {}
    for file in _SafeListDir(TEMPLATES_PATH):
        filename = os.fsdecode(file)
        file_basename, file_extension = os.path.splitext(filename)
        if not file_extension == ".yaml":
            continue
        with open(
            os.path.join(TEMPLATES_PATH, filename), encoding='utf-8'
        ) as f:
            result[file_basename] = LoadPolicyYamlStrict(f)
    return result


def _GetPoliciesAndGroups():
    '''Returns an object containing the policy groups with their details, policies
    and atomic policy groups in order to build the policy definition template.
    '''
    result = {}
    policy_definitions_path = os.path.join(
        TEMPLATES_PATH, POLICY_DEFINITIONS_KEY
    )
    for group_name in _SafeListDir(policy_definitions_path):
        group_path = os.path.join(policy_definitions_path, group_name)
        if not os.path.isdir(group_path) or not os.path.exists(
            os.path.join(group_path, ".group.details.yaml")
        ):
            continue
        result[group_name] = {"policies": {}, "policy_atomic_groups": {}}
        for file in _SafeListDir(group_path):
            filename = os.fsdecode(file)
            file_basename, file_extension = os.path.splitext(filename)
            file_path = os.path.join(group_path, filename)

            if file_extension != '.yaml':
                continue

            with open(file_path, encoding='utf-8') as f:
                data = LoadPolicyYamlStrict(f)
            if file_basename == '.group.details':
                result[group_name].update(data)
            elif file_basename == 'policy_atomic_groups':
                result[group_name]['policy_atomic_groups'].update(data)
            else:
                result[group_name]['policies'][file_basename] = data
    return result


def _LoadPolicies():
    '''
    Loads all the yaml files used to define policies and their metadata into a
    single object. This is a direct representation of the data structure of the
    directories and their files.

    Schema : {
      //components/policy/resources/templates/policies.yaml
      "policies":{
        // Map of policy atomic group ID to policy atomic group name.
        "atomic_groups": {
          "type": "Object",
          "patternProperties": {
            "[A-Za-z]": { "type": "Object", "properties": "String" }
          }
        }
        // Map of policy ID to policy name.
        "policies": {
          "type": "Object",
          "patternProperties": {
            "[A-Za-z]": { "type": "Object", "properties": "String" }
          }
        }
      }
      "policy_definitions": {
          "type": "Object",
          "patternProperties": {
            // Dictionary of policy groups
            "[A-Za-z]": {
              "type": "Object",
              // c/policy/resources/new_policy_templates/.groups.details.yaml
              "properties": {
                "caption": {"type": "string"},
                "description": {"type": "string"}
              },
              "patternProperties": {
                // Dictionary of policies
                "[A-Za-z]": {
                  "type": "Object",
                  "properties": {
                    // c/policy/resources/new_policy_templates/policy.yaml
                  }
                }
              }
            }
          }
        }
      },
      // components/policy/resources/templates/manual_device_policy_proto_map.yaml
      "manual_device_policy_proto_map": {
        "type": "Object",
        "patternProperties": {
          "[A-Za-z]": { "type": "Object", "properties": "String" }
        }
      },
      // components/policy/resources/templates/legacy_device_policy_proto_map.yaml
      "legacy_device_policy_proto_map": {
        "type": "Object",
        "patternProperties": {
          "[A-Za-z]": { "type": "list", "items": "String" }
        }
      },
      // components/policy/resources/templates/messages.yaml
      "messages": {
        "type": "Object",
        "patternProperties": {
          "[A-Za-z]": {
            "type": "Object",
            "properties": { "text": string, "description": "string" }
          }
        }
      },
      // components/policy/resources/templates/risk_tag_definitions.yaml
      "risk_tag_definitions": {
        "type": "Object",
        "patternProperties": {
          "[A-Za-z]": {
            "type": "Object",
            "properties": { "description": string, "user-description": "string" }
          }
        }
      }
    }
    '''
    return {POLICY_DEFINITIONS_KEY: _GetPoliciesAndGroups(), **_GetMetadata()}


def GetPolicyTemplates():
    '''Returns an object containing the policy templates.'''
    template = _LoadPolicies()
    return _BuildPolicyTemplate(template)


def _WriteDepFile(dep_file, target, source_files):
    '''Writes a dep file for `target` at `dep_file` with `source_files` as the
     dependencies.

    Args:
      dep_file: A path to the dependencies file for this script.
      target: The build target.
      source_files: A list of the dependencies for the build target.
    '''
    with open(dep_file, "w") as f:
        f.write(target)
        f.write(": ")
        f.write(' '.join(source_files))


def main():
    '''Generates the a JSON file at `dest` with all the policy definitions.
     If `dest` is not specified, a file name 'policy_templates.json' will be
     generated in the same directory as the script.

    Args:
      dest: A path to the policy templates generated definitions.
      depfile: A path to the dependencies file for this script.
    '''
    parser = argparse.ArgumentParser()
    parser.add_argument('--dest', dest='dest')
    parser.add_argument('--depfile', dest='deps_file')

    args = parser.parse_args()
    if args.dest:
        path = os.path.join(args.dest)
    else:
        path = DEFAULT_TEMPLATES_GEN_PATH

    policy_templates = GetPolicyTemplates()
    with open(path, 'w+', encoding='utf-8') as dest:
        json.dump(policy_templates, dest, indent=2, sort_keys=True)

    files = sorted(
        [
            f.replace('\\', '/')
            for f in glob.glob(TEMPLATES_PATH + '/**/*.yaml', recursive=True)
        ]
    )

    if args.deps_file:
        _WriteDepFile(args.deps_file, args.dest, files)


if '__main__' == __name__:
    sys.exit(main())
