// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {CrSearchFieldMixinLit} from 'chrome://resources/cr_elements/cr_search_field/cr_search_field_mixin_lit.js';
import {CrLitElement, html} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {MockTimer} from 'chrome://webui-test/mock_timer.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

const TestElementBase = CrSearchFieldMixinLit(CrLitElement);

interface TestSearchFieldElement {
  $: {
    searchInput: HTMLInputElement,
  };
}

class TestSearchFieldElement extends TestElementBase {
  static get is() {
    return 'test-search-field';
  }

  override render() {
    return html`
      <input id="searchInput" type="search"
          @search="${this.onSearchTermSearch}"
          @input="${this.onSearchTermInput}">
    `;
  }

  override getSearchInput(): HTMLInputElement {
    return this.$.searchInput;
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'test-search-field': TestSearchFieldElement;
  }
}

customElements.define(TestSearchFieldElement.is, TestSearchFieldElement);

suite('CrSearchFieldMixinLit', function() {
  let element: TestSearchFieldElement;
  let searches: string[];

  setup(function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    element = document.createElement('test-search-field');
    searches = [];
    element.addEventListener('search-changed', (e: Event) => {
      searches.push((e as CustomEvent<string>).detail);
    });
    document.body.appendChild(element);
  });

  test('DefaultStateAndProperties', function() {
    assertEquals('', element.label);
    assertEquals('', element.clearLabel);
    assertFalse(element.hasSearchText);
    assertFalse(element.hasAttribute('has-search-text'));
    assertEquals(undefined, element.searchDelay);
    assertEquals('', element.getValue());

    element.label = 'Search items';
    element.clearLabel = 'Clear search';
    assertEquals('Search items', element.label);
    assertEquals('Clear search', element.clearLabel);
  });

  test('SetValueNormalizesAndNotifies', async function() {
    assertFalse(element.hasSearchText);
    assertDeepEquals([], searches);

    element.setValue('hello');
    await microtasksFinished();
    assertEquals('hello', element.getValue());
    assertTrue(element.hasSearchText);
    assertTrue(element.hasAttribute('has-search-text'));
    assertDeepEquals(['hello'], searches);

    // Duplicate value does not re-fire search-changed.
    element.setValue('hello');
    assertDeepEquals(['hello'], searches);

    // Leading whitespace is stripped and consecutive spaces collapse to one.
    element.setValue('   foo   bar ');
    assertEquals('foo bar ', element.getValue());
    assertDeepEquals(['hello', 'foo bar '], searches);

    // Effectively identical whitespace variation does not re-fire.
    element.setValue('  foo  bar   ');
    assertEquals('foo bar ', element.getValue());
    assertDeepEquals(['hello', 'foo bar '], searches);

    // noEvent suppresses search-changed while still updating the input.
    element.setValue('quiet', true);
    assertEquals('quiet', element.getValue());
    assertDeepEquals(['hello', 'foo bar '], searches);

    // Clearing the value updates hasSearchText and fires search-changed.
    element.setValue('');
    await microtasksFinished();
    assertEquals('', element.getValue());
    assertFalse(element.hasSearchText);
    assertFalse(element.hasAttribute('has-search-text'));
    assertDeepEquals(['hello', 'foo bar ', ''], searches);
  });

  test('SetValueEmptyClearsWhitespaceOnlyInput', function() {
    element.$.searchInput.value = '   ';
    element.onSearchTermInput();
    assertTrue(element.hasSearchText);

    element.setValue('');
    assertEquals('', element.getValue());
    assertFalse(element.hasSearchText);
    assertDeepEquals([], searches);
  });

  test('OnSearchTermSearchNormalizesAndPreservesInputValue', function() {
    // Whitespace-only input does not fire search-changed and preserves input.
    element.$.searchInput.value = '   ';
    element.onSearchTermSearch();
    assertEquals('   ', element.getValue());
    assertDeepEquals([], searches);

    // Leading/repeated whitespace is normalized in search-changed while
    // preserving the raw input value.
    element.$.searchInput.value = '   foo   bar ';
    element.onSearchTermSearch();
    assertEquals('   foo   bar ', element.getValue());
    assertDeepEquals(['foo bar '], searches);

    // Effectively identical whitespace variation does not re-fire.
    element.$.searchInput.value = '  foo  bar   ';
    element.onSearchTermSearch();
    assertEquals('  foo  bar   ', element.getValue());
    assertDeepEquals(['foo bar '], searches);

    // A distinct effective query fires search-changed with normalized text.
    element.$.searchInput.value = 'next   query';
    element.onSearchTermSearch();
    assertEquals('next   query', element.getValue());
    assertDeepEquals(['foo bar ', 'next query'], searches);
  });

  suite('SearchDelay', function() {
    let mockTimer: MockTimer;

    setup(function() {
      mockTimer = new MockTimer();
      mockTimer.install();
    });

    teardown(function() {
      mockTimer.uninstall();
    });

    test('DefaultDebounceDelaysScaleWithQueryLength', function() {
      const cases: Array<[string, number]> = [
        ['a', 500],
        ['ab', 400],
        ['abc', 300],
        ['abcd', 200],
        ['abcde', 200],
      ];

      for (const [value, delayMs] of cases) {
        searches = [];
        element.$.searchInput.value = value;
        element.onSearchTermInput();
        assertTrue(element.hasSearchText);

        mockTimer.tick(delayMs - 1);
        assertDeepEquals([], searches);

        mockTimer.tick(1);
        assertDeepEquals([value], searches);
      }

      // Empty value dispatches immediately on the next tick.
      searches = [];
      element.$.searchInput.value = '';
      element.onSearchTermInput();
      assertFalse(element.hasSearchText);
      assertDeepEquals([], searches);

      mockTimer.tick(0);
      assertDeepEquals([''], searches);
    });

    test('SubsequentInputResetsPendingDebounceTimer', function() {
      element.$.searchInput.value = 'a';
      element.onSearchTermInput();

      mockTimer.tick(250);
      assertDeepEquals([], searches);

      element.$.searchInput.value = 'ab';
      element.onSearchTermInput();

      mockTimer.tick(399);
      assertDeepEquals([], searches);

      mockTimer.tick(1);
      assertDeepEquals(['ab'], searches);
    });

    test('CustomSearchDelayOverridesDefaultDebounce', function() {
      element.searchDelay = 100;
      element.$.searchInput.value = 'a';
      element.onSearchTermInput();

      mockTimer.tick(99);
      assertDeepEquals([], searches);

      mockTimer.tick(1);
      assertDeepEquals(['a'], searches);

      // searchDelay of 0 fires on next tick.
      element.searchDelay = 0;
      element.$.searchInput.value = 'b';
      element.onSearchTermInput();
      assertDeepEquals(['a'], searches);

      mockTimer.tick(0);
      assertDeepEquals(['a', 'b'], searches);

      // Empty query still fires on 0ms regardless of searchDelay.
      element.searchDelay = 500;
      element.$.searchInput.value = '';
      element.onSearchTermInput();
      assertDeepEquals(['a', 'b'], searches);

      mockTimer.tick(0);
      assertDeepEquals(['a', 'b', ''], searches);
    });
  });
});
