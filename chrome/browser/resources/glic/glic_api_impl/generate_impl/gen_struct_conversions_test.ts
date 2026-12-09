// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * Unit tests for gen_struct_conversions.ts using synthetic Mojom AST fixtures.
 * Executed automatically by ../PRESUBMIT.py when generate_impl/ files change,
 * or manually after building `:check_generator_types`:
 *   vpython3 third_party/node/node.py \
 *     out/Default/gen/chrome/browser/resources/glic/glic_api_impl/generate_impl/gen_struct_conversions_test.js
 */

import * as assert from 'assert';

import {MojomModel} from './converter.js';
import {Generator} from './gen_struct_conversions.js';
import type {ConversionErrata} from './gen_struct_conversions.js';
import type {MojomField, MojomModule, MojomStruct, MojomUnion} from './mojom_types.js';

const EMPTY_ERRATA: ConversionErrata = {
  toClient: {},
  fromClient: {},
};

function makeModule(
    structs: MojomStruct[], unions: MojomUnion[] = []): MojomModule {
  return {
    filename: 'chrome/browser/glic/host/glic.mojom',
    imports: [],
    enums: [],
    structs,
    unions,
  };
}

function field(
    name: string, mojomType: MojomField['mojomType'],
    extra: Partial<MojomField> = {}): MojomField {
  return {
    name,
    mojomType,
    isNullable: false,
    comments: [],
    ...extra,
  };
}

function generate(
    structs: MojomStruct[], unions: MojomUnion[] = [],
    errata = EMPTY_ERRATA): string {
  return new Generator(new MojomModel([makeModule(structs, unions)]), errata)
      .generate();
}

function testUnions() {
  const out = generate(
      [{
        name: 'ConversationNeedsAttention',
        comments: ['// @generate glic_api'],
        fields: [field('reason', {kind: 'primitive', name: 'string'})],
      }],
      [
        {
          name: 'ConversationStatus',
          comments: ['// @generate glic_api'],
          isExtensible: true,
          fields: [
            field(
                'unknown', {kind: 'named', name: 'mojo_base.mojom.Empty'},
                {isDefault: true}),
            field(
                'needs_attention',
                {kind: 'named', name: 'ConversationNeedsAttention'}),
          ],
        },
        {
          name: 'StrictStatus',
          comments: ['// @generate glic_api'],
          isExtensible: false,
          fields: [
            field('ok', {kind: 'named', name: 'mojo_base.mojom.Empty'}),
            field('msg', {kind: 'primitive', name: 'string'}),
          ],
        },
        {
          name: 'NullableArmUnion',
          comments: ['// @generate glic_api'],
          isExtensible: false,
          fields: [
            field(
                'maybe_str', {kind: 'primitive', name: 'string'},
                {isNullable: true}),
          ],
        },
        {
          name: 'OriginArmUnion',
          comments: ['// @generate glic_api'],
          isExtensible: false,
          fields: [
            field('origin', {kind: 'named', name: 'url.mojom.Origin'}),
          ],
        },
      ]);

  assert.match(
      out,
      /conversationStatusToClient[\s\S]*if \(v\.unknown != null\) return \{unknown: \{\}\};[\s\S]*return \{unknown: \{\}\};/);
  assert.match(
      out,
      /conversationStatusFromClient[\s\S]*if \(v\.unknown != null\) return \{unknown: \{\}\};[\s\S]*return \{unknown: \{\}\};/);
  assert.match(
      out,
      /strictStatusToClient[\s\S]*throw new Error\('Unknown StrictStatus variant'\);/);
  assert.match(out, /strictStatusFromClient[\s\S]*return null;/);
  assert.doesNotMatch(out, /nullableArmUnion(To|From)Client/);
  assert.match(
      out,
      /originArmUnionToClient[\s\S]*return \{origin: originToClientOpaqueAsNull\(v\.origin\)\};/);
}

function testIdsOriginsAndIgnore() {
  const out = generate([
    {
      name: 'IdAndOrigin',
      comments: ['// @generate glic_api'],
      fields: [
        field(
            'tab_id', {kind: 'primitive', name: 'int32'},
            {comments: ['// @glic_type string']}),
        field(
            'error_code', {kind: 'primitive', name: 'int32'},
            {comments: ['// @glic_type string']}),
        field('origin', {kind: 'named', name: 'url.mojom.Origin'}),
        field(
            'internal_secret', {kind: 'primitive', name: 'string'},
            {comments: ['// @glic_ignore']}),
      ],
    },
  ]);

  assert.match(
      out,
      /idAndOriginToClientBase\(v: mojomGlic\.IdAndOrigin\): Pick<glicApi\.IdAndOrigin, 'tabId'\|'origin'>/);
  assert.match(out, /tabId: idToClient\(v\.tabId\)/);
  assert.match(out, /origin: originToClientOpaqueAsNull\(v\.origin\)/);
  assert.doesNotMatch(out, /\.\.\.v/);
  assert.doesNotMatch(out, /internalSecret/);
  assert.doesNotMatch(out, /errorCode/);
}

function testDefaultExprEdgeCases() {
  const out = generate([
    {
      name: 'Defaults',
      comments: ['// @generate glic_api'],
      fields: [
        field('pos_i64', {kind: 'primitive', name: 'int64'}, {
          comments: ['// @glic_optional'],
          defaultValue: {kind: 'literal', value: '+42'},
        }),
        field('neg_i64', {kind: 'primitive', name: 'int64'}, {
          comments: ['// @glic_optional'],
          defaultValue: {kind: 'literal', value: '-5'},
        }),
        field('plain_str', {kind: 'primitive', name: 'string'}, {
          comments: ['// @glic_optional'],
          defaultValue: {kind: 'literal', value: '"abc\'"'},
        }),
        field('escaped_str', {kind: 'primitive', name: 'string'}, {
          comments: ['// @glic_optional'],
          defaultValue: {kind: 'literal', value: '"a\\\'+evil()+\\\'"'},
        }),
        field('octal_str', {kind: 'primitive', name: 'string'}, {
          comments: ['// @glic_optional'],
          defaultValue: {kind: 'literal', value: '"\\012"'},
        }),
        field('ident_num', {kind: 'primitive', name: 'double'}, {
          comments: ['// @glic_optional'],
          defaultValue: {kind: 'identifier', value: 'double.INFINITY'},
        }),
        field('tab_id', {kind: 'primitive', name: 'int32'}, {
          comments: ['// @glic_type string', '// @glic_optional'],
          defaultValue: {kind: 'literal', value: '-1'},
        }),
      ],
    },
  ]);

  assert.match(
      out,
      /defaultsFromClientBase\(v: glicApi\.Defaults\): Omit<mojomGlic\.Defaults, 'escapedStr'\|'octalStr'\|'identNum'\|'tabId'>/);
  assert.match(out, /posI64: bigIntFromClient\(v\.posI64\) \?\? 42n/);
  assert.match(out, /negI64: bigIntFromClient\(v\.negI64\) \?\? -5n/);
  assert.match(out, /plainStr: v\.plainStr \?\? "abc'"/);
}

function testMapsAndRecursion() {
  const out = generate([
    {
      name: 'WithMap',
      comments: ['// @generate glic_api'],
      fields: [
        field('timestamps', {
          kind: 'map',
          keyType: 'string',
          valueType: {kind: 'named', name: 'mojo_base.mojom.Time'},
        }),
      ],
    },
    {
      name: 'WithNonStringMap',
      comments: ['// @generate glic_api'],
      fields: [
        field('label', {kind: 'primitive', name: 'string'}),
        field('counts', {
          kind: 'map',
          keyType: 'int64',
          valueType: {kind: 'primitive', name: 'string'},
        }),
      ],
    },
    {
      name: 'Node',
      comments: ['// @generate glic_api'],
      fields: [
        field('label', {kind: 'primitive', name: 'string'}),
        field('next', {kind: 'named', name: 'Node'}, {isNullable: true}),
      ],
    },
  ]);

  assert.match(out, /withMapToClient[\s\S]*timeToClient/);
  assert.match(
      out,
      /withNonStringMapToClientBase\([\s\S]*Pick<glicApi\.WithNonStringMap, 'label'>/);
  assert.match(
      out,
      /withNonStringMapFromClientBase\([\s\S]*Omit<mojomGlic\.WithNonStringMap, 'counts'>/);
  assert.match(out, /nodeToClientBase/);
}

function testErrataValidationAndCascade() {
  const structs: MojomStruct[] = [
    {
      name: 'Leaf',
      comments: ['// @generate glic_api'],
      fields: [
        field('keep', {kind: 'primitive', name: 'string'}),
        field('custom', {kind: 'primitive', name: 'string'}),
      ],
    },
    {
      name: 'Outer',
      comments: ['// @generate glic_api'],
      fields: [
        field('leaf', {kind: 'named', name: 'Leaf'}),
        field('label', {kind: 'primitive', name: 'string'}),
      ],
    },
  ];

  const out = generate(structs, [], {
    toClient: {'Leaf': ['custom']},
    fromClient: {},
  });
  assert.match(
      out,
      /leafToClientBase\(v: mojomGlic\.Leaf\): Pick<glicApi\.Leaf, 'keep'>/);
  assert.match(
      out,
      /outerToClientBase\(v: mojomGlic\.Outer\): Pick<glicApi\.Outer, 'label'>/);
  assert.match(out, /leafFromClient\(/);

  const legacyOriginOut = generate([{
    name: 'WithOrigins',
    comments: ['// @generate glic_api'],
    fields: [
      field('safe_origin', {kind: 'named', name: 'url.mojom.Origin'}),
      field('legacy_origin', {kind: 'named', name: 'url.mojom.Origin'}, {
        comments: ['// @glic_type LegacyOrigin'],
      }),
    ],
  }]);
  assert.match(
      legacyOriginOut,
      /safeOrigin: originToClientOpaqueAsNull\(v\.safeOrigin\)/);
  assert.match(
      legacyOriginOut, /legacyOrigin: originToClient\(v\.legacyOrigin\)/);

  assert.throws(
      () => generate(structs, [], {toClient: {'Missing': []}, fromClient: {}}),
      /unknown @generate glic_api type 'Missing'/);
  assert.throws(
      () =>
          generate(structs, [], {toClient: {}, fromClient: {'Leaf': ['nope']}}),
      /unknown field 'nope'/);
}

testUnions();
testIdsOriginsAndIgnore();
testDefaultExprEdgeCases();
testMapsAndRecursion();
testErrataValidationAndCascade();
