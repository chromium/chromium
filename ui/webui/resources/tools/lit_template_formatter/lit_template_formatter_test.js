// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import assert from 'node:assert';
import {unlinkSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {dirname, join} from 'node:path';
import {after, suite, test} from 'node:test';
import {fileURLToPath} from 'node:url';

import {formatTsExpressions} from './format_expressions.js';
import {prepareHtmlAst} from './format_html.js';
import {EXPR_PREFIX, getClangFormatPath, PROP_PREFIX, TEMPLATE_PREFIX} from './html_utils.js';
import {processTemplate} from './process_lit_template_ts.js';
import {serializeHtmlAst} from './serialize_html.js';

const __filename = fileURLToPath(import.meta.url);
const __dirname = dirname(__filename);
const workspaceRoot = join(__dirname, '../../../../../');
const clangFormatPath = getClangFormatPath(workspaceRoot);

suite('lit_template_formatter', () => {
  let tempFile;

  after(() => {
    if (tempFile) {
      try {
        unlinkSync(tempFile);
      } catch (_e) {
      }
    }
  });

  test('processTemplate', () => {
    tempFile = join(tmpdir(), 'temp_test_file.ts');
    const fileContent = `
      import {html} from '//resources/lit/v3_0/lit.rollup.js';
      export function getHtml(this: DummyTestElement) {
        return html\`
          <div ?disabled="\${this.disabled}" .template="\${this.items.map(item => html\`<span>\${item}</span>\`)}">
          </div>
        \`;
      }
    `;
    writeFileSync(tempFile, fileContent, 'utf-8');
    const {result, map} = processTemplate(tempFile);
    const expectedResult =
        `\n          <div ?disabled="${EXPR_PREFIX}-1" .template="${
            EXPR_PREFIX}-4">\n          </div>\n        `;
    assert.strictEqual(
        result, expectedResult, 'Result HTML string should match exactly');

    const expectedMap = [
      [`${EXPR_PREFIX}-1`, {code: '${this.disabled}'}],
      [`${EXPR_PREFIX}-3`, {code: '${item}'}],
      [
        `${TEMPLATE_PREFIX}-2`,
        {code: '${this.items.map(item => html`', isTemplate: true},
      ],
      [`/${TEMPLATE_PREFIX}-2`, {code: '`)}'}],
      [
        `${EXPR_PREFIX}-4`,
        {
          code: `<${TEMPLATE_PREFIX}-2><span>${EXPR_PREFIX}-3</span></${
              TEMPLATE_PREFIX}-2>`,
          nested: true,
        },
      ],
    ];
    assert.deepStrictEqual(
        Array.from(map.entries()), expectedMap,
        'Placeholder map structure should match exactly');
  });

  test('prepareHtmlAst', () => {
    const template = `
      <div class="container" ?disabled="${EXPR_PREFIX}-1">
        <span>${EXPR_PREFIX}-2</span>
      </div>
    `;
    const map = new Map([
      [`${EXPR_PREFIX}-1`, {code: '${this.disabled}'}],
      [`${EXPR_PREFIX}-2`, {code: '${this.text}'}],
    ]);

    const ast = prepareHtmlAst(template, map);
    assert.ok(ast, 'AST should be constructed');
    assert.strictEqual(
        ast.childNodes.length, 2, 'Should have 2 nodes (text, div)');

    const p1 = map.get(`${EXPR_PREFIX}-1`);
    assert.strictEqual(
        p1.indent, 0, 'Should record indentation metadata for attributes');

    const p2 = map.get(`${EXPR_PREFIX}-2`);
    assert.strictEqual(
        p2.indent, 4,
        'Should record indentation metadata for child text nodes');
  });

  test('prepareHtmlAstRestrictedTags', () => {
    const template = `
      <select>
        <option>${EXPR_PREFIX}-1</option>
      </select>
    `;
    const map = new Map([
      [`${EXPR_PREFIX}-1`, {code: '${this.item}'}],
    ]);

    const ast = prepareHtmlAst(template, map);
    assert.ok(ast, 'AST for restricted tags should be constructed');

    // The select element should have been preprocessed to lit-select
    const selectNode = ast.childNodes.find(c => c.nodeName !== '#text');
    assert.strictEqual(
        selectNode.tagName, 'lit-select',
        'Select tag should be converted to lit-select in AST');
  });

  test('prepareHtmlAstProperties', () => {
    const template = `
      <div .someProp="${EXPR_PREFIX}-1"></div>
    `;
    const map = new Map([
      [`${EXPR_PREFIX}-1`, {code: '${this.value}'}],
    ]);

    const ast = prepareHtmlAst(template, map);
    assert.ok(ast, 'AST for properties should be constructed');

    // The .someProp attribute should have been replaced with a lit-prop
    // placeholder in the AST
    const divNode = ast.childNodes.find(c => c.nodeName !== '#text');
    const attrNames = divNode.attrs.map(a => a.name);
    assert.ok(
        attrNames.includes(`${PROP_PREFIX}-1`),
        `Property binding should be replaced with ${PROP_PREFIX}-1 in AST`);

    const p = map.get(`${PROP_PREFIX}-1`);
    assert.strictEqual(
        p.code, '.someProp',
        'Placeholder mapping must capture original property name .someProp');
  });

  test('formatTsExpressions', async () => {
    const map = new Map([
      [
        `${EXPR_PREFIX}-1`,
        {
          code:
              '${this.someItems.map(item => item.value).filter(item => item.active).reduce((a, b) => a + b, 0)}',
          indent: 20,
        },
      ],
      [
        `${EXPR_PREFIX}-2`,
        {
          code:
              '${this.someVeryLongConditionThatWillMakeItWrapAndExceedTheColumnLimitAndIsEvenLongerThanBeforeAndWillDefinitelyForceAWrap ? html`',
          indent: 6,
        },
      ],
    ]);

    await formatTsExpressions(
        map, clangFormatPath, join(__dirname, 'dummy.ts'));
    const p1 = map.get(`${EXPR_PREFIX}-1`);
    assert.ok(
        p1.code.includes('\n'),
        'Expression should be wrapped across lines by clang-format');
    assert.ok(
        p1.code.includes('    '), 'Wrapped lines should be indented properly');

    const p2 = map.get(`${EXPR_PREFIX}-2`);
    assert.ok(
        p2.code.includes('\n'),
        'Ternary expression should be wrapped across lines by clang-format');
    assert.ok(
        p2.code.endsWith('`'),
        'Ternary expression should end with a single backtick after suffix removal');
    assert.ok(
        !p2.code.includes(': \'\''),
        'Ternary expression should not contain the temporary else branch');

    const invalidMap = new Map([
      [
        `${TEMPLATE_PREFIX}-1`,
        {
          code: '${this.items.map(item => {\n  return html`',
          indent: 4,
          isTemplate: true,
        },
      ],
    ]);
    await assert.rejects(
        formatTsExpressions(
            invalidMap, clangFormatPath, join(__dirname, 'dummy.ts')),
        /Unsupported nested html`\.\.\.` expression:[\s\S]*return html`/);
  });

  test('serializeHtmlAst', () => {
    // Test 1: Attribute wrapping and empty alt attribute preservation
    const template = `
      <img id="logo" class="brand-logo" src="${
        EXPR_PREFIX}-1" alt="" ?disabled="${EXPR_PREFIX}-2">
    `;
    const map = new Map([
      [`${EXPR_PREFIX}-1`, {code: '${this.logoUrl}'}],
      [`${EXPR_PREFIX}-2`, {code: '${this.disabled}'}],
    ]);

    const ast = prepareHtmlAst(template, map);
    const serialized = serializeHtmlAst(ast, map, /* sortAttributes= */ false);

    const expectedSerialized = `
<img id="logo" class="brand-logo" src="\${this.logoUrl}" alt=""
    ?disabled="\${this.disabled}">`;
    assert.strictEqual(
        serialized, expectedSerialized,
        'Serialized output with wrapped attributes must match exactly');

    // Test 2: lit-template-format off/on blocks (including expressions) and
    // void closing tag removal without injecting blank lines.
    const blockTemplate = `
      <div>
        <!-- lit-template-format-off -->
        <span   class="weird-spacing" >${EXPR_PREFIX}-1</span>
        <!-- lit-template-format-on -->
        <img src="foo.png">
        </img>
      </div>
    `;
    const blockMap = new Map([
      [`${EXPR_PREFIX}-1`, {code: '${this.unformattedExpr}'}],
    ]);
    const blockAst = prepareHtmlAst(blockTemplate, blockMap);
    const blockSerialized = serializeHtmlAst(blockAst, blockMap, false);
    assert.ok(
        blockSerialized.includes(
            '<span   class="weird-spacing" >${this.unformattedExpr}</span>'),
        'lit-template-format off block with expressions must be preserved');
    assert.ok(
        blockSerialized.includes('<img src="foo.png">\n</div>'),
        'Removing </img> on its own line must not inject a blank line');

    // Test 3: Partial attribute expressions with prefixes and suffixes
    const mixedAttrTemplate = `
      <div class="static-class-1 ${EXPR_PREFIX}-1 longer-static-class-2 ${
        EXPR_PREFIX}-2"></div>
    `;
    const mixedMap = new Map([
      [
        `${EXPR_PREFIX}-1`,
        {code: '${this.someCondition ? \'first-class\' : \'second-class\'}'},
      ],
      [`${EXPR_PREFIX}-2`, {code: '${this.someOtherClass}'}],
    ]);
    const mixedAst = prepareHtmlAst(mixedAttrTemplate, mixedMap);
    const mixedSerialized = serializeHtmlAst(mixedAst, mixedMap, false);
    const expectedMixed = `
<div
    class="static-class-1 \${
        this.someCondition ? 'first-class' : 'second-class'
    } longer-static-class-2 \${this.someOtherClass}">
</div>`;
    assert.strictEqual(mixedSerialized, expectedMixed);

    // Test 4: Text nodes with static text and expressions exceeding 80 chars
    const mixedTextTemplate = `
      <div>
        Manifest loaded successfully: ${EXPR_PREFIX}-1 version${
        EXPR_PREFIX}-2 available.
      </div>
    `;
    const mixedTextMap = new Map([
      [`${EXPR_PREFIX}-1`, {code: '${this.versionOptions_.length}'}],
      [
        `${EXPR_PREFIX}-2`,
        {code: '${this.versionOptions_.length === 1 ? \'\' : \'s\'}'},
      ],
    ]);
    const mixedTextAst = prepareHtmlAst(mixedTextTemplate, mixedTextMap);
    const mixedTextSerialized =
        serializeHtmlAst(mixedTextAst, mixedTextMap, false);
    const expectedMixedText = `
<div>
  Manifest loaded successfully: \${this.versionOptions_.length} version\${
      this.versionOptions_.length === 1 ? '' : 's'} available.
</div>`;
    assert.strictEqual(mixedTextSerialized, expectedMixedText);
  });

  test('preserveHtmlEntities', () => {
    const entityTemplate = `
      <div>
        <!-- Comment with &amp; and &nbsp; -->
        <span>&nbsp;</span>
        <span>A &amp; B &lt;tag&gt; a > b &harr; &#9888; &#x200B;</span>
        <div title="Foo &quot;bar&quot; &amp; &nbsp;"></div>
      </div>
    `;
    const entityMap = new Map();
    const entityAst = prepareHtmlAst(entityTemplate, entityMap);
    const entitySerialized = serializeHtmlAst(entityAst, entityMap, false);
    const expectedEntities = `
<div>
  <!-- Comment with &amp; and &nbsp; -->
  <span>&nbsp;</span>
  <span>A &amp; B &lt;tag&gt; a > b &harr; &#9888; &#x200B;</span>
  <div title="Foo &quot;bar&quot; &amp; &nbsp;"></div>
</div>`;
    assert.strictEqual(entitySerialized, expectedEntities);
  });

  test('preserveRcdataElements', () => {
    const rcdataTemplate = [
      '<div>',
      '  <textarea id="short"></textarea>',
      '  <textarea id="wrap-for-end-tag" ' +
          'class="thirty-eight-char-class-pushes-over-80"></textarea>',
      '  <textarea id="multiline" autocomplete="off" spellcheck="false" ' +
          `placeholder="Enter text" @paste="${EXPR_PREFIX}-1" ` +
          `@scroll="${EXPR_PREFIX}-2"></textarea>`,
      '  <textarea id="previously-wrapped" rows="4"',
      '      cols="60">',
      '  </textarea>',
      '  <textarea id="preset-multiline">',
      'Line 1',
      '  Indented line 2</textarea>',
      '  <textarea id="leading-blank-line">',
      '',
      'After blank line</textarea>',
      '  <title id="page-title" ' +
          `class="medium-class-name-to-wrap-attrs">${EXPR_PREFIX}-3</title>`,
      '  <svg viewBox="0 0 24 24">',
      '    <title id="svg-title" ' +
          'class="svg-title-is-not-rcdata-and-wraps-across-lines">Icon</title>',
      '  </svg>',
      '</div>',
    ].join('\n');
    const rcdataMap = new Map([
      [`${EXPR_PREFIX}-1`, {code: '${this.onInputPaste_}'}],
      [`${EXPR_PREFIX}-2`, {code: '${this.onInputScroll_}'}],
      [`${EXPR_PREFIX}-3`, {code: '${this.pageTitle}'}],
    ]);
    const rcdataAst = prepareHtmlAst(rcdataTemplate, rcdataMap);
    const rcdataSerialized = serializeHtmlAst(rcdataAst, rcdataMap, false);
    const expectedRcdata = `
<div>
  <textarea id="short"></textarea>
  <textarea id="wrap-for-end-tag"
      class="thirty-eight-char-class-pushes-over-80"></textarea>
  <textarea id="multiline" autocomplete="off" spellcheck="false"
      placeholder="Enter text" @paste="\${this.onInputPaste_}"
      @scroll="\${this.onInputScroll_}"></textarea>
  <textarea id="previously-wrapped" rows="4" cols="60"></textarea>
  <textarea id="preset-multiline">
Line 1
  Indented line 2</textarea>
  <textarea id="leading-blank-line">

After blank line</textarea>
  <title id="page-title"
      class="medium-class-name-to-wrap-attrs">\${this.pageTitle}</title>
  <svg viewBox="0 0 24 24">
    <title id="svg-title"
        class="svg-title-is-not-rcdata-and-wraps-across-lines">
      Icon
    </title>
  </svg>
</div>`;
    assert.strictEqual(rcdataSerialized, expectedRcdata);

    // Re-parse and re-serialize to verify idempotency.
    const secondMap = new Map([
      [`${EXPR_PREFIX}-1`, {code: '${this.onInputPaste_}'}],
      [`${EXPR_PREFIX}-2`, {code: '${this.onInputScroll_}'}],
      [`${EXPR_PREFIX}-3`, {code: '${this.pageTitle}'}],
    ]);
    const reSubstituted =
        expectedRcdata.replace('${this.onInputPaste_}', `${EXPR_PREFIX}-1`)
            .replace('${this.onInputScroll_}', `${EXPR_PREFIX}-2`)
            .replace('${this.pageTitle}', `${EXPR_PREFIX}-3`);
    const secondAst = prepareHtmlAst(reSubstituted, secondMap);
    assert.strictEqual(
        serializeHtmlAst(secondAst, secondMap, false), expectedRcdata);
  });

  test('escapeNonAscii', () => {
    const htmlInput = [
      '<div>',
      '  <!-- Comment • -->',
      '  <span>\u00a0• ⚠️ 🔒</span>',
      '  <input placeholder="• item">',
      '  <textarea>• line</textarea>',
      '  <style>.bullet::after { content: \'•\'; }</style>',
      '  <!-- lit-template-format-off -->',
      '  <a>link</a><span> • </span><style>.a::after { content: \'•\'; }</style>',
      '  <!-- lit-template-format-on -->',
      '</div>',
    ].join('\n');
    const htmlMap = new Map();
    const ast = prepareHtmlAst(htmlInput, htmlMap);
    const serialized = serializeHtmlAst(ast, htmlMap, false);
    const expectedHtml = `
<div>
  <!-- Comment &#x2022; -->
  <span>&nbsp;&#x2022; &#x26a0;&#xfe0f; &#x1f512;</span>
  <input placeholder="&#x2022; item">
  <textarea>&#x2022; line</textarea>
  <style>.bullet::after { content: '•'; }</style>
  <!-- lit-template-format-off -->
  <a>link</a><span> &#x2022; </span><style>.a::after { content: '•'; }</style>
  <!-- lit-template-format-on -->
</div>`;
    assert.strictEqual(serialized, expectedHtml);

    // Verify second-pass idempotency.
    const secondMap = new Map();
    const secondAst = prepareHtmlAst(expectedHtml, secondMap);
    assert.strictEqual(
        serializeHtmlAst(secondAst, secondMap, false), expectedHtml);
  });
});
