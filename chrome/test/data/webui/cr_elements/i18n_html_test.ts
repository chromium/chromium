// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html, resetI18nHtmlCacheForTesting} from 'chrome://resources/cr_elements/i18n_html.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {CrLitElement, render} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import {assertEquals, assertNotEquals, assertThrows, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

class TestI18nHtmlElement extends CrLitElement {
  static get is() {
    return 'test-i18n-html';
  }

  override render() {
    return html`
      <div id="basic" title="$i18n{attrTitle}">$i18n{greeting}</div>
      <div id="multi">$i18n{greeting} - $i18n{farewell}</div>
      <div id="escaped" data-val="$i18n{htmlChars}"
          data-single='$i18n{htmlChars}'
          title="$i18n{htmlChars} ${this.dynamicValue}">$i18n{htmlChars}</div>
      <div id="mixed">$i18n{prefix} ${this.dynamicValue} $i18n{suffix}</div>
      <div id="plain">static text only</div>
    `;
  }

  static override get properties() {
    return {
      dynamicValue: {type: String},
    };
  }

  accessor dynamicValue: string = 'initial';
}

customElements.define(TestI18nHtmlElement.is, TestI18nHtmlElement);

suite('I18nHtmlTest', function() {
  const initialStrings = {
    attrTitle: 'Tooltip & "quotes"',
    greeting: 'Hello',
    farewell: 'Goodbye',
    htmlChars: '<img src=x onerror=alert(1)> & "a" \'b\'',
    prefix: 'Start:',
    suffix: ':End',
    rawHtml: '<a href="https://example.com">link</a>',
  };

  let element: TestI18nHtmlElement;

  setup(async function() {
    resetI18nHtmlCacheForTesting();
    loadTimeData.resetForTesting({...initialStrings});
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    element = document.createElement('test-i18n-html') as TestI18nHtmlElement;
    document.body.appendChild(element);
    await microtasksFinished();
  });

  // Verifies text, attributes, and multiple placeholders are substituted.
  test('basicSubstitutions', function() {
    const basic = element.shadowRoot.querySelector('#basic')!;
    assertEquals('Hello', basic.textContent);
    assertEquals('Tooltip & "quotes"', basic.getAttribute('title'));

    const multi = element.shadowRoot.querySelector('#multi')!;
    assertEquals('Hello - Goodbye', multi.textContent);

    const plain = element.shadowRoot.querySelector('#plain')!;
    assertEquals('static text only', plain.textContent);
  });

  // Verifies HTML special characters are escaped in text and double/single
  // quoted attributes (including mixed static $i18n{} + dynamic ${...}).
  test('escapesHtml', function() {
    const escaped = element.shadowRoot.querySelector('#escaped')!;
    assertEquals(0, escaped.children.length);
    assertEquals(initialStrings.htmlChars, escaped.textContent);
    assertEquals(initialStrings.htmlChars, escaped.getAttribute('data-val'));
    assertEquals(initialStrings.htmlChars, escaped.getAttribute('data-single'));
    assertEquals(
        `${initialStrings.htmlChars} initial`, escaped.getAttribute('title'));
  });

  // Verifies dynamic expressions interleave with $i18n{} without adding extra
  // Lit comment marker nodes.
  test('interleavesDynamicExpressions', async function() {
    const mixed = element.shadowRoot.querySelector('#mixed')!;
    assertEquals('Start: initial :End', mixed.textContent);

    // Only 1 dynamic Lit ChildPart exists in #mixed (1 marker comment),
    // and 0 comment nodes exist in #basic or #multi.
    const countComments = (node: Node): number => {
      let count = 0;
      for (let c = node.firstChild; c; c = c.nextSibling) {
        if (c.nodeType === Node.COMMENT_NODE) {
          count++;
        }
      }
      return count;
    };
    assertEquals(1, countComments(mixed));
    assertEquals(0, countComments(element.shadowRoot.querySelector('#basic')!));
    assertEquals(0, countComments(element.shadowRoot.querySelector('#multi')!));

    // Re-rendering updates dynamic values in place without recreating
    // static DOM nodes (confirming Lit template caching works).
    const basicBefore = element.shadowRoot.querySelector('#basic');
    element.dynamicValue = 'updated';
    await microtasksFinished();
    assertEquals('Start: updated :End', mixed.textContent);
    assertEquals(basicBefore, element.shadowRoot.querySelector('#basic'));
  });

  // Verifies loadTimeData.overrideValues() after initial render does not
  // invalidate cached templates unless reset explicitly in tests.
  test('ignoresOverrideValuesAfterInitialRender', async function() {
    const basicBefore = element.shadowRoot.querySelector('#basic')!;
    assertEquals('Hello', basicBefore.textContent);

    // Overriding loadTimeData after initial render (whether unrelated or
    // referenced by the template) must not alter cached templates or tear
    // down existing DOM nodes, matching C++ $i18n{} semantics.
    loadTimeData.overrideValues({isManaged: true, greeting: 'Bonjour'});
    element.requestUpdate();
    await microtasksFinished();
    assertEquals(basicBefore, element.shadowRoot.querySelector('#basic'));
    assertEquals('Hello', basicBefore.textContent);

    // Resetting the cache explicitly in tests re-resolves from updated
    // loadTimeData.
    resetI18nHtmlCacheForTesting();
    element.requestUpdate();
    await microtasksFinished();

    const basicAfter = element.shadowRoot.querySelector('#basic')!;
    assertEquals('Bonjour', basicAfter.textContent);
    assertNotEquals(basicBefore, basicAfter);
  });

  // Verifies the original TemplateStringsArray is reused when a template has no
  // $i18n{} placeholders.
  test('reusesStringsWithoutPlaceholders', function() {
    const capture = (s: TemplateStringsArray) => s;
    const orig = capture`<div>no placeholders</div>`;
    assertTrue(Array.isArray(orig));
    assertTrue(Object.isFrozen(orig));
    assertEquals(orig, html(orig).strings);
    assertEquals(orig, html(orig).strings);

    // Unrelated loadTimeData overrides still return the exact original array.
    loadTimeData.overrideValues({unrelatedKey: 'changed'});
    assertEquals(orig, html(orig).strings);
  });

  // Verifies lazy backfill of leading static segments (i > 0) and copying of
  // trailing static segments around later placeholders.
  test('leadingAndTrailingStaticSegments', function() {
    const container = document.createElement('div');
    render(
        html`<div>${'head'} $i18n{greeting} ${'tail'} static</div>`, container);
    assertEquals('head Hello tail static', container.textContent);
  });

  // Verifies $i18n{} and $i18nRaw{} tokens inside loadTimeData strings or
  // dynamic ${...} expressions render verbatim without re-expansion.
  test('noSecondOrderExpansion', function() {
    loadTimeData.overrideValues({
      nestedI18n: '$i18n{greeting} $i18nRaw{rawHtml}',
    });
    const container = document.createElement('div');
    const dynamicPayload = '$i18n{greeting} $i18nRaw{rawHtml}';
    render(html`<div>$i18n{nestedI18n} | ${dynamicPayload}</div>`, container);
    assertEquals(
        '$i18n{greeting} $i18nRaw{rawHtml} | $i18n{greeting} $i18nRaw{rawHtml}',
        container.textContent);
  });

  // Verifies $i18nRaw, malformed placeholders, C++ template markers, and forged
  // or malformed TemplateStringsArray inputs are rejected.
  test('rejectsInvalidInputs', function() {
    // $i18nRaw is intentionally disallowed (both standalone and after a valid
    // $i18n{} placeholder in the same segment).
    assertThrows(
        () => html`<div>$i18nRaw{rawHtml}</div>`,
        '$i18nRaw{} is not supported');
    assertThrows(
        () => html`<div>$i18n{greeting} $i18nRaw{rawHtml}</div>`,
        '$i18nRaw{} is not supported');

    // Placeholder split across a dynamic expression.
    assertThrows(
        () => html`<div>$i18n{${'greeting'}}</div>`,
        'Unclosed $i18n placeholder.');

    // Missing key in loadTimeData.
    assertThrows(
        () => html`<div>$i18n{doesNotExist}</div>`,
        'Could not find value for doesNotExist');

    // Empty key.
    assertThrows(() => html`<div>$i18n{}</div>`, 'Empty $i18n key.');

    // Unclosed brace.
    assertThrows(
        () => html`<div>$i18n{greeting</div>`, 'Unclosed $i18n placeholder.');

    // Malformed syntax after $i18n.
    assertThrows(
        () => html`<div>$i18n(greeting)</div>`, 'Malformed $i18n placeholder');

    // Non-string loadTimeData key.
    loadTimeData.overrideValues({boolKey: true});
    assertThrows(() => html`<div>$i18n{boolKey}</div>`, 'is not a string');

    // Plain array without own `raw` property.
    const missingRaw = ['<div>$i18n{greeting}</div>'];
    assertThrows(
        () => html(missingRaw as unknown as TemplateStringsArray),
        'Invalid template strings array.');

    // Array with prototype-inherited `raw` property.
    const inheritedRaw = Object.setPrototypeOf(
        ['<div>$i18n{greeting}</div>'], {raw: ['<div>$i18n{greeting}</div>']});
    assertThrows(
        () => html(inheritedRaw as unknown as TemplateStringsArray),
        'Invalid template strings array.');

    // Array with a non-array own `raw` property.
    const nonArrayRaw =
        Object.assign(['<div>$i18n{greeting}</div>'], {raw: 'x'});
    assertThrows(
        () => html(nonArrayRaw as unknown as TemplateStringsArray),
        'Invalid template strings array.');

    // Empty array with own `raw` property.
    const empty: string[] = [];
    Object.defineProperty(empty, 'raw', {value: []});
    assertThrows(
        () => html(empty as unknown as TemplateStringsArray),
        'Invalid template strings array.');

    // Template literal with an invalid JS escape sequence (`strings[0]` is
    // `undefined`).
    assertThrows(() => html`\u`, 'Invalid template strings array.');

    // Sparse array with own `raw`.
    const sparse = new Array<string>(1);
    Object.defineProperty(sparse, 'raw', {value: ['']});
    assertThrows(
        () => html(sparse as unknown as TemplateStringsArray),
        'Invalid template strings array.');

    // Array with a non-string element spoofing `includes`/`indexOf`.
    const nonString = [{
      includes: () => false,
      indexOf: () => -1,
      toString: () => '<img src=x onerror=alert(1)>',
    }];
    Object.defineProperty(nonString, 'raw', {value: ['']});
    assertThrows(
        () => html(nonString as unknown as TemplateStringsArray),
        'Invalid template strings array.');

    // C++ i18n template markers must be removed to prevent double
    // replacement (including when C++ already expanded all placeholders).
    assertThrows(
        () => html`<!--_html_template_start_--><div>$i18n{greeting}</div>`,
        'Remove <!--_html_template_start_-->');
    assertThrows(
        () => html`<!--_html_template_start_--><div>already expanded</div>`,
        'Remove <!--_html_template_start_-->');
  });
});
