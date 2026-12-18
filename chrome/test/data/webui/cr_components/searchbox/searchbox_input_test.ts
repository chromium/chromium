// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {adjustUrlEmphasisForEdit} from 'chrome://resources/cr_components/searchbox/searchbox_input.js';
import type {SearchboxInputElement} from 'chrome://resources/cr_components/searchbox/searchbox_input.js';
import {afterNextPaint} from 'chrome://resources/cr_components/searchbox/utils.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {KeywordType, UrlDeemphasisMode} from 'chrome://resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import {assertDeepEquals, assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {assertIconMaskImageUrl, createClipboardEvent, createSearchMatch, createUrlMatch} from './searchbox_test_utils.js';

async function createInput(properties: Partial<SearchboxInputElement> = {}):
    Promise<SearchboxInputElement> {
  document.body.innerHTML = window.trustedTypes!.emptyHTML;
  const input = document.createElement('cr-searchbox-input');
  Object.assign(input, {placeholderText: 'Search'}, properties);
  document.body.appendChild(input);
  await input.updateComplete;
  return input;
}

suite('SearchboxInputTest', () => {
  let input: SearchboxInputElement;

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
  });

  test('default loupe icon', async () => {
    loadTimeData.resetForTesting({
      isLensSearchbox: false,
      isTopChromeSearchbox: false,
    });
    input = await createInput(
        {searchboxIcon: 'search.svg', placeholderText: 'Search'});
    assertIconMaskImageUrl(input.$.icon, 'search.svg');
    assertEquals('true', input.$.icon.getAttribute('aria-hidden'));
  });

  test('Lens searchbox icon has aria-hidden', async () => {
    loadTimeData.resetForTesting({
      isLensSearchbox: true,
      isTopChromeSearchbox: false,
    });
    input = await createInput({
      searchboxIcon:
          '//resources/cr_components/searchbox/icons/google_g_gradient.svg',
      placeholderText: 'Search',
    });
    assertEquals('true', input.$.icon.getAttribute('aria-hidden'));
    assertEquals('true', input.$.icon.$.container.getAttribute('aria-hidden'));
  });

  test('Copying or cutting empty input fails', async () => {
    input = await createInput();
    input.inputElement.value = '';

    const copyEvent = createClipboardEvent('copy');
    input.inputElement.dispatchEvent(copyEvent);
    assertFalse(copyEvent.defaultPrevented);

    const cutEvent = createClipboardEvent('cut');
    input.inputElement.dispatchEvent(cutEvent);
    assertFalse(cutEvent.defaultPrevented);
  });

  test('Copying or cutting search match fails', async () => {
    input = await createInput();
    input.setInput({text: 'hello ', inline: 'world'});
    input.selectedMatch = createSearchMatch({
      allowedToBeDefaultMatch: true,
      inlineAutocompletion: 'world',
    });
    input.inputHasMatches = true;

    assertEquals('hello world', input.inputElement.value);

    // Select the entire input.
    input.setSelectionRange(0, input.inputElement.value.length);

    const copyEvent = createClipboardEvent('copy');
    input.inputElement.dispatchEvent(copyEvent);
    assertFalse(copyEvent.defaultPrevented);

    const cutEvent = createClipboardEvent('cut');
    input.inputElement.dispatchEvent(cutEvent);
    assertFalse(cutEvent.defaultPrevented);
  });

  test('Copying or cutting URL match succeeds', async () => {
    input = await createInput();
    input.setInput({text: 'hello', inline: 'world.com'});
    input.selectedMatch = createUrlMatch({
      allowedToBeDefaultMatch: true,
      inlineAutocompletion: 'world.com',
    });
    input.inputHasMatches = true;

    assertEquals('helloworld.com', input.inputElement.value);

    const copyEvent = createClipboardEvent('copy');
    input.inputElement.dispatchEvent(copyEvent);
    assertFalse(copyEvent.defaultPrevented);

    const cutEvent = createClipboardEvent('cut');
    input.inputElement.dispatchEvent(cutEvent);
    assertFalse(cutEvent.defaultPrevented);

    // Select the entire input.
    input.setSelectionRange(0, input.inputElement.value.length);

    let textUpdatedEventCount = 0;
    input.addEventListener('searchbox-input-text-updated', () => {
      textUpdatedEventCount++;
    });

    input.inputElement.dispatchEvent(copyEvent);
    assertTrue(copyEvent.defaultPrevented);
    assertEquals(
        'https://helloworld.com/',
        copyEvent.clipboardData!.getData('text/plain'));
    assertEquals(0, textUpdatedEventCount);

    input.inputElement.dispatchEvent(cutEvent);
    assertTrue(cutEvent.defaultPrevented);
    assertEquals(
        'https://helloworld.com/',
        cutEvent.clipboardData!.getData('text/plain'));

    // Cut should update the text to empty.
    assertEquals(1, textUpdatedEventCount);
    assertEquals('', input.inputElement.value);
  });

  test('Tabbing or clicking fires event', async () => {
    input = await createInput();
    input.inputElement.value = 'hello';

    let eventCount = 0;
    let eventValue = '';
    input.addEventListener('input-focus-changed', (e: Event) => {
      eventCount++;
      eventValue = (e as CustomEvent<{value: string}>).detail.value;
    });

    const mousedownEvent = new MouseEvent('mousedown', {button: 0});
    input.inputElement.dispatchEvent(mousedownEvent);
    assertEquals(
        1, eventCount, 'Expected one event to be fired after mousedown');
    assertEquals('hello', eventValue);

    const mousedownEventRightClick = new MouseEvent('mousedown', {button: 1});
    input.inputElement.dispatchEvent(mousedownEventRightClick);
    assertEquals(
        1, eventCount, 'Expected one event to be fired after right-click');

    const keyupEvent = new KeyboardEvent('keyup', {key: 'Tab'});
    input.inputElement.dispatchEvent(keyupEvent);
    assertEquals(2, eventCount);
    assertEquals('hello', eventValue);

    const keyupEventOther = new KeyboardEvent('keyup', {key: 'Enter'});
    input.inputElement.dispatchEvent(keyupEventOther);
    assertEquals(2, eventCount);
  });

  test('Pasting file fires event', async () => {
    input = await createInput({allowFilePaste: true});

    let eventCount = 0;
    let eventFiles: FileList|null = null;
    input.addEventListener('searchbox-input-files-pasted', (e: Event) => {
      eventCount++;
      eventFiles = (e as CustomEvent<{files: FileList}>).detail.files;
    });

    const file = new File([''], 'test.png', {type: 'image/png'});
    const dataTransfer = new DataTransfer();
    dataTransfer.items.add(file);
    const pasteEvent = new ClipboardEvent('paste', {
      clipboardData: dataTransfer,
      cancelable: true,
    });

    input.inputElement.dispatchEvent(pasteEvent);
    assertTrue(pasteEvent.defaultPrevented);
    assertEquals(1, eventCount);
    assertTrue(!!eventFiles);
    assertEquals(1, (eventFiles as unknown as FileList).length);
    assertEquals('test.png', (eventFiles as unknown as FileList)[0]!.name);
  });

  test('Typing over inline autocompletion', async () => {
    loadTimeData.overrideValues({
      reportMetrics: false,
    });
    input = await createInput();
    input.setInput({text: 'hel', inline: 'lo'});

    let textUpdatedEventCount = 0;
    let textUpdatedValue = '';
    input.addEventListener('searchbox-input-text-updated', (e: Event) => {
      textUpdatedEventCount++;
      textUpdatedValue = (e as CustomEvent<{value: string}>).detail.value;
    });

    // Press 'l' which is the next char in inline autocompletion 'lo'.
    const keydownEvent = new KeyboardEvent('keydown', {
      key: 'l',
      cancelable: true,
    });
    input.inputElement.dispatchEvent(keydownEvent);

    assertTrue(keydownEvent.defaultPrevented);
    assertEquals(1, textUpdatedEventCount);
    assertEquals('hell', textUpdatedValue);
    assertEquals('hello', input.inputElement.value);

    // The selection should now highlight 'o'.
    assertEquals(4, input.inputElement.selectionStart);
    assertEquals(5, input.inputElement.selectionEnd);
  });


  test('Typing key shortcut over inline autocompletion', async () => {
    loadTimeData.overrideValues({
      reportMetrics: false,
    });
    input = await createInput();
    input.setInput({text: 'hel', inline: 'lo'});

    let textUpdatedEventCount = 0;
    input.addEventListener('searchbox-input-text-updated', (_e: Event) => {
      textUpdatedEventCount++;
    });

    // Press 'ctrl-l' which shares the next char in inline autocompletion 'lo',
    // but shouldn't advance completion.
    const keydownEvent = new KeyboardEvent('keydown', {
      key: 'l',
      ctrlKey: true,
      cancelable: true,
    });
    input.inputElement.dispatchEvent(keydownEvent);

    // Nothing should change --- no text update, selection isn't moved, etc.
    assertFalse(keydownEvent.defaultPrevented);
    assertEquals(0, textUpdatedEventCount);
    assertEquals('hello', input.inputElement.value);
    assertEquals(3, input.inputElement.selectionStart);
    assertEquals(5, input.inputElement.selectionEnd);
  });

  test('Text input type', async () => {
    // By default, the input is a search field.
    input = await createInput();
    assertEquals('search', input.inputElement.type);
    assertFalse(input.inputElement.hasAttribute('inputmode'));

    // Otherwise, it's a text field with the given input mode.
    input.textInputType = 'url';
    await input.updateComplete;
    assertEquals('text', input.inputElement.type);
    assertEquals('url', input.inputElement.inputMode);
    input.textInputType = 'search';
    await input.updateComplete;
    assertEquals('text', input.inputElement.type);
    assertEquals('search', input.inputElement.inputMode);

    // Multi-line inputs only have the input mode.
    input = await createInput({multiLineEnabled: true});
    assertFalse(input.inputElement.hasAttribute('inputmode'));
    input.textInputType = 'url';
    await input.updateComplete;
    assertEquals('url', input.inputElement.inputMode);
  });

  test('Accessible name and placeholder', async () => {
    // By default, the input has neither.
    input = await createInput();
    assertFalse(input.inputElement.hasAttribute('aria-label'));
    assertFalse(input.inputElement.hasAttribute('aria-placeholder'));

    input.searchboxAriaLabel = 'Name';
    input.searchboxAriaPlaceholder = 'Hint';
    await input.updateComplete;
    assertEquals('Name', input.inputElement.getAttribute('aria-label'));
    assertEquals('Hint', input.inputElement.getAttribute('aria-placeholder'));

    // Multi-line inputs have them too.
    input = await createInput({
      multiLineEnabled: true,
      searchboxAriaLabel: 'Name',
      searchboxAriaPlaceholder: 'Hint',
    });
    assertEquals('Name', input.inputElement.getAttribute('aria-label'));
    assertEquals('Hint', input.inputElement.getAttribute('aria-placeholder'));
  });

  test('Reports committed composition text unless blurred', async () => {
    input = await createInput();
    const updates: Array<{value: string, isComposing: boolean}> = [];
    input.addEventListener('searchbox-input-text-updated', (e: Event) => {
      const {value, isComposing} =
          (e as CustomEvent<{value: string, isComposing: boolean}>).detail;
      updates.push({value, isComposing});
    });
    function commit() {
      input.inputElement.dispatchEvent(
          new CompositionEvent('compositionend', {data: 'にほん'}));
    }

    // Committing a composition reports its text again, as typed.
    input.inputElement.value = 'にほん';
    commit();
    assertDeepEquals([{value: 'にほん', isComposing: false}], updates);

    // A composition that ends because the input loses focus isn't reported,
    // e.g. when the window loses focus, which blurs the input first...
    input.inputElement.dispatchEvent(new FocusEvent('blur'));
    commit();
    // ...or when the input is blurred, which ends the composition first.
    input.inputElement.dispatchEvent(new FocusEvent('focus'));
    input.blur();
    commit();
    assertEquals(1, updates.length);
  });

  // Text updates report the text from before the edit, without any inline
  // autocompletion the edit replaced.
  test('Reports previous text with text updates', async () => {
    loadTimeData.overrideValues({reportMetrics: false});
    input = await createInput();
    let previousText: string|null = null;
    input.addEventListener('searchbox-input-text-updated', (e: Event) => {
      previousText =
          (e as CustomEvent<{previousText: string}>).detail.previousText;
    });

    // Typing.
    input.setInput({text: 'hel', inline: ''});
    input.inputElement.value = 'help';
    input.inputElement.dispatchEvent(new InputEvent('input'));
    assertEquals('hel', previousText);

    // Typing over inline autocompletion.
    input.setInput({text: 'wor', inline: 'ld'});
    previousText = null;
    input.inputElement.dispatchEvent(
        new KeyboardEvent('keydown', {key: 'l', cancelable: true}));
    assertEquals('worl', input.lastInput().text);
    assertEquals('wor', previousText);

    // Committing a composition.
    input.setInput({text: 'にほん', inline: ''});
    previousText = null;
    input.inputElement.dispatchEvent(
        new CompositionEvent('compositionend', {data: 'にほん'}));
    assertEquals('にほん', previousText);

    // Cutting a URL match.
    input.setInput({text: 'hello', inline: 'world.com'});
    input.selectedMatch = createUrlMatch({
      allowedToBeDefaultMatch: true,
      inlineAutocompletion: 'world.com',
    });
    input.inputHasMatches = true;
    input.setSelectionRange(0, input.inputElement.value.length);
    previousText = null;
    const cutEvent = createClipboardEvent('cut');
    input.inputElement.dispatchEvent(cutEvent);
    assertTrue(cutEvent.defaultPrevented);
    assertEquals('', input.inputElement.value);
    assertEquals('hello', previousText);
  });

  test('allows empty string placeholder without fallback', async () => {
    // Set `placeholderText` to empty string.
    input = await createInput({placeholderText: ''});
    assertEquals('', input.inputElement.placeholder);

    // Update `placeholderText` dynamically.
    input.placeholderText = 'Updated Search';
    await input.updateComplete;
    assertEquals('Updated Search', input.inputElement.placeholder);

    // Reset `placeholderText` to empty string'', to suppress it again.
    input.placeholderText = '';
    await input.updateComplete;
    assertEquals('', input.inputElement.placeholder);
  });

  test('Fires searchbox-input-pasted event on paste', async () => {
    input = await createInput();

    let pasteEventCount = 0;
    input.addEventListener('searchbox-input-pasted', () => {
      pasteEventCount++;
    });

    const pasteEvent = createClipboardEvent('paste');
    input.inputElement.dispatchEvent(pasteEvent);
    await microtasksFinished();

    assertEquals(1, pasteEventCount);
  });

  test('Keyword mode displays generic keyword search loupe', async () => {
    loadTimeData.resetForTesting({
      isLensSearchbox: false,
      isTopChromeSearchbox: false,
    });
    input = await createInput({
      searchboxIcon: 'google_g.svg',
    });

    // Enter keyword mode.
    input.inputKeywordModel = {
      type: KeywordType.kInKeyword,
      keyword: '@bookmarks',
      displayText: 'Search Bookmarks',
      iconPath: '',
      placeholder: '',
    };
    // Even if a URL match with a destination URL is selected, keyword mode
    // should use the generic search loupe rather than the match's favicon.
    input.selectedMatch = createUrlMatch({
      destinationUrl: 'https://youtube.com/',
    });
    await input.updateComplete;
    await input.$.icon.updateComplete;

    assertTrue(input.$.icon.inKeywordMode);
    assertEquals(
        '//resources/cr_components/searchbox/icons/search_cr23.svg',
        input.$.icon.defaultIcon);
    assertIconMaskImageUrl(
        input.$.icon,
        '//resources/cr_components/searchbox/icons/search_cr23.svg');
    assertFalse(isVisible(input.$.icon.$.faviconImage));
  });

  test('Keyword mode displays custom keyword icon if set', async () => {
    loadTimeData.resetForTesting({
      isLensSearchbox: false,
      isTopChromeSearchbox: false,
    });
    input = await createInput({
      searchboxIcon: 'google_g.svg',
    });

    // Enter keyword mode with custom icon path (e.g. @gemini).
    input.inputKeywordModel = {
      type: KeywordType.kInKeyword,
      keyword: '@gemini',
      displayText: 'Gemini',
      iconPath: '//resources/cr_components/searchbox/icons/spark.svg',
      placeholder: '',
    };
    await input.updateComplete;
    await input.$.icon.updateComplete;

    assertTrue(input.$.icon.inKeywordMode);
    assertEquals(
        '//resources/cr_components/searchbox/icons/spark.svg',
        input.$.icon.defaultIcon);
    assertIconMaskImageUrl(
        input.$.icon, '//resources/cr_components/searchbox/icons/spark.svg');
    assertFalse(isVisible(input.$.icon.$.faviconImage));
  });

  test('Exiting keyword mode restores default icon', async () => {
    loadTimeData.resetForTesting({
      isLensSearchbox: false,
      isTopChromeSearchbox: false,
    });
    input = await createInput({
      searchboxIcon: 'google_g.svg',
    });

    input.inputKeywordModel = {
      type: KeywordType.kInKeyword,
      keyword: '@bookmarks',
      displayText: 'Search Bookmarks',
      iconPath: '',
      placeholder: '',
    };
    await input.updateComplete;
    await input.$.icon.updateComplete;
    assertTrue(input.$.icon.inKeywordMode);
    assertIconMaskImageUrl(
        input.$.icon,
        '//resources/cr_components/searchbox/icons/search_cr23.svg');

    // Exit keyword mode.
    input.inputKeywordModel = null;
    await input.updateComplete;
    await input.$.icon.updateComplete;

    assertFalse(input.$.icon.inKeywordMode);
    assertEquals('google_g.svg', input.$.icon.defaultIcon);
  });

  test('Keyword mode displays keyword placeholder', async () => {
    input = await createInput({placeholderText: 'Default Search'});
    assertEquals('Default Search', input.inputElement.placeholder);
    assertFalse(input.hasAttribute('in-keyword-mode'));

    // Enter keyword mode with placeholder.
    input.inputKeywordModel = {
      type: KeywordType.kInKeyword,
      keyword: '@bookmarks',
      displayText: 'Search Bookmarks',
      iconPath: '',
      placeholder: 'Search Bookmarks',
    };
    await input.updateComplete;

    assertTrue(input.hasAttribute('in-keyword-mode'));
    assertEquals('Search Bookmarks', input.inputElement.placeholder);

    // Enter keyword mode with empty placeholder -> placeholder becomes empty
    // string.
    input.inputKeywordModel = {
      type: KeywordType.kInKeyword,
      keyword: '@bookmarks',
      displayText: 'Search Bookmarks',
      iconPath: '',
      placeholder: '',
    };
    await input.updateComplete;

    assertTrue(input.hasAttribute('in-keyword-mode'));
    assertEquals('', input.inputElement.placeholder);

    // Exit keyword mode restores default placeholder.
    input.inputKeywordModel = null;
    await input.updateComplete;

    assertFalse(input.hasAttribute('in-keyword-mode'));
    assertEquals('Default Search', input.inputElement.placeholder);
  });

  test(
      'singleLineOnInlineAutocomplete and force-single-line with show-ellipsis',
      async () => {
        input = await createInput({
          multiLineEnabled: true,
          singleLineOnInlineAutocomplete: true,
        });
        input.focus();
        assertTrue(input.singleLineOnInlineAutocomplete);
        assertFalse(input.isMultiline());
        assertFalse(input.hasAttribute('force-single-line'));
        assertFalse(input.hasAttribute('show-ellipsis'));

        Object.defineProperty(input.inputElement, 'clientWidth', {
          get: () => 200,
          configurable: true,
        });
        let mockScrollWidth = 300;
        Object.defineProperty(input.inputElement, 'scrollWidth', {
          get: () => mockScrollWidth,
          configurable: true,
        });

        input.setInput({text: 'm', inline: 'essages.google.com'});
        await input.updateComplete;

        assertTrue(input.hasAttribute('force-single-line'));
        assertTrue(input.hasAttribute('show-ellipsis'));
        assertEquals('messages.google.com', input.inputElement.value);
        assertEquals(
            'clip', window.getComputedStyle(input.inputElement).textOverflow);
        const ellipsisIndicator =
            input.shadowRoot.querySelector<HTMLElement>('#ellipsisIndicator');
        assertTrue(!!ellipsisIndicator);
        assertEquals(
            'block', window.getComputedStyle(ellipsisIndicator).display);

        // Moving caret into the middle of text clears inline autocomplete and
        // force-single-line mode.
        input.setSelectionRange(5, 5);
        document.dispatchEvent(new Event('selectionchange'));
        await input.updateComplete;
        assertFalse(input.hasAttribute('force-single-line'));
        assertFalse(input.hasAttribute('show-ellipsis'));
        assertEquals(
            'clip', window.getComputedStyle(input.inputElement).textOverflow);
        assertEquals(
            'none', window.getComputedStyle(ellipsisIndicator).display);

        // Setting inline autocomplete again.
        input.setInput({text: 'm', inline: 'essages.google.com'});
        await input.updateComplete;
        assertTrue(input.hasAttribute('force-single-line'));
        assertTrue(input.hasAttribute('show-ellipsis'));

        // Moving caret to the end clears inline autocomplete and
        // force-single-line mode.
        input.setSelectionRange(
            input.inputElement.value.length, input.inputElement.value.length);
        document.dispatchEvent(new Event('selectionchange'));
        await input.updateComplete;
        assertFalse(input.hasAttribute('force-single-line'));
        assertFalse(input.hasAttribute('show-ellipsis'));
        assertEquals(
            'clip', window.getComputedStyle(input.inputElement).textOverflow);

        // Short inline autocomplete that fits within width (non-overflowing).
        mockScrollWidth = 100;
        input.setInput({text: 'm', inline: 'ail'});
        await input.updateComplete;
        assertTrue(input.hasAttribute('force-single-line'));
        assertFalse(input.hasAttribute('show-ellipsis'));
        assertEquals(
            'ellipsis',
            window.getComputedStyle(input.inputElement).textOverflow);
        assertEquals(
            'none', window.getComputedStyle(ellipsisIndicator).display);

        input.setInput({text: 'm', inline: ''});
        await input.updateComplete;

        assertFalse(input.hasAttribute('force-single-line'));
        assertFalse(input.hasAttribute('show-ellipsis'));
        assertEquals(
            'clip', window.getComputedStyle(input.inputElement).textOverflow);
      });

  test(
      'isMatchPreview forces single line when user input is single line',
      async () => {
        input = await createInput({
          multiLineEnabled: true,
          singleLineOnInlineAutocomplete: true,
        });
        input.focus();

        input.setInput({text: 'user query', inline: ''});
        await input.updateComplete;
        assertFalse(input.hasAttribute('force-single-line'));

        // Simulating selecting a long suggestion match.
        input.setInput({
          text: 'user query that has a very long suggestion match',
          inline: '',
          isMatchPreview: true,
        });
        await input.updateComplete;

        assertTrue(input.hasAttribute('force-single-line'));
        assertFalse(input.hasAttribute('has-inline-selection'));
        assertFalse(input.isMultiline());

        // Navigating back to unselected user text.
        input.setInput({
          text: 'user query',
          inline: '',
          isMatchPreview: false,
        });
        await input.updateComplete;
        assertFalse(input.hasAttribute('force-single-line'));

        // Previewing match again.
        input.setInput({
          text: 'user query that has a very long suggestion match',
          inline: '',
          isMatchPreview: true,
        });
        await input.updateComplete;
        assertTrue(input.hasAttribute('force-single-line'));

        // Clicking in to edit the preview clears force-single-line.
        input.setSelectionRange(5, 5);
        document.dispatchEvent(new Event('selectionchange'));
        await input.updateComplete;
        assertFalse(input.hasAttribute('force-single-line'));
      });

  test(
      'isMatchPreview does not force single line when user input was multiline',
      async () => {
        input = await createInput({
          multiLineEnabled: true,
          singleLineOnInlineAutocomplete: true,
        });
        input.focus();

        input.setInput({text: 'first line\nsecond line', inline: ''});
        await input.updateComplete;
        assertFalse(input.hasAttribute('force-single-line'));

        input.setInput({
          text: 'some suggestion match',
          inline: '',
          isMatchPreview: true,
        });
        await input.updateComplete;

        assertFalse(input.hasAttribute('force-single-line'));
        Object.defineProperty(input.inputElement, 'scrollHeight', {
          get: () => 64,
          configurable: true,
        });
        assertTrue(input.isMultiline());
      });

  test('Emphasizes URL components in mirror element', async () => {
    input = await createInput({urlEmphasisEnabled: true});
    input.setInput({text: 'https://www.google.com/search?q=test', inline: ''});
    input.urlEmphasis = {
      textIsUrl: true,
      deemphasisMode: UrlDeemphasisMode.kAllButHost,
      schemeRange: {start: 0, end: 0},
      hostRange: {start: 8, end: 22},
      schemeStrikeThrough: false,
      schemeDangerous: false,
    };
    await input.updateComplete;

    const mirror = input.shadowRoot.querySelector<HTMLElement>('#mirror');
    assertTrue(!!mirror);
    assertEquals('ltr', mirror.dir);
    assertEquals('ltr', input.inputElement.dir);
    const spans = mirror.querySelectorAll('span');
    assertEquals(3, spans.length);

    assertEquals('https://', spans[0]!.textContent);
    assertTrue(spans[0]!.classList.contains('dimmed'));

    assertEquals('www.google.com', spans[1]!.textContent);
    assertFalse(spans[1]!.classList.contains('dimmed'));

    assertEquals('/search?q=test', spans[2]!.textContent);
    assertTrue(spans[2]!.classList.contains('dimmed'));
  });


  test(
      'Emphasizes scheme with security dangerous and strikethrough styling',
      async () => {
        input = await createInput({urlEmphasisEnabled: true});
        input.setInput({text: 'https://expired.badssl.com/', inline: ''});
        input.urlEmphasis = {
          textIsUrl: true,
          deemphasisMode: UrlDeemphasisMode.kAllButHost,
          schemeRange: {start: 0, end: 5},
          hostRange: {start: 8, end: 26},
          schemeStrikeThrough: true,
          schemeDangerous: true,
        };
        await input.updateComplete;

        const mirror = input.shadowRoot.querySelector('#mirror');
        assertTrue(!!mirror);
        const spans = mirror.querySelectorAll('span');
        assertEquals(4, spans.length);

        assertEquals('https', spans[0]!.textContent);
        assertTrue(spans[0]!.classList.contains('dangerous'));
        assertTrue(spans[0]!.classList.contains('strikethrough'));
        assertFalse(spans[0]!.classList.contains('dimmed'));

        assertEquals('://', spans[1]!.textContent);
        assertTrue(spans[1]!.classList.contains('dimmed'));
        assertFalse(spans[1]!.classList.contains('dangerous'));
        assertFalse(spans[1]!.classList.contains('strikethrough'));

        assertEquals('expired.badssl.com', spans[2]!.textContent);
        assertFalse(spans[2]!.classList.contains('dimmed'));
        assertEquals('/', spans[3]!.textContent);
        assertTrue(spans[3]!.classList.contains('dimmed'));
      });

  test(
      'Does not deemphasize user input in progress for search queries',
      async () => {
        input = await createInput({urlEmphasisEnabled: true});
        input.setInput({text: 'search query text', inline: ''});
        input.urlEmphasis = {
          textIsUrl: false,
          deemphasisMode: UrlDeemphasisMode.kNothing,
          schemeRange: {start: 0, end: 0},
          hostRange: {start: 0, end: 0},
          schemeStrikeThrough: false,
          schemeDangerous: false,
        };
        await input.updateComplete;

        const mirror = input.shadowRoot.querySelector<HTMLElement>('#mirror');
        assertTrue(!!mirror);
        assertEquals('auto', mirror.dir);
        assertEquals('auto', input.inputElement.dir);
        const spans = mirror.querySelectorAll('span');
        assertEquals(1, spans.length);

        assertEquals('search query text', spans[0]!.textContent);
        assertFalse(spans[0]!.classList.contains('dimmed'));
      });

  // The ellipsis that elides overflowing text while the input is unfocused is
  // painted in the mirror's own color, so it should match the trailing text.
  test('Styles mirror like its trailing text', async () => {
    input = await createInput({urlEmphasisEnabled: true});
    const mirror = input.shadowRoot.querySelector<HTMLElement>('#mirror');
    assertTrue(!!mirror);
    function assertMirrorColorMatchesTrailingText(dimmed: boolean) {
      const lastSpan = mirror!.lastElementChild!;
      assertEquals(dimmed, lastSpan.classList.contains('dimmed'));
      assertEquals(dimmed, mirror!.classList.contains('dimmed'));
      assertEquals(
          getComputedStyle(lastSpan).color, getComputedStyle(mirror!).color);
    }

    // A URL whose (trailing) path is de-emphasized.
    input.setInput({text: 'https://www.google.com/search?q=test', inline: ''});
    input.urlEmphasis = {
      textIsUrl: true,
      deemphasisMode: UrlDeemphasisMode.kAllButHost,
      schemeRange: {start: 0, end: 5},
      hostRange: {start: 8, end: 22},
      schemeStrikeThrough: false,
      schemeDangerous: false,
    };
    await input.updateComplete;
    assertMirrorColorMatchesTrailingText(/*dimmed=*/ true);

    // A URL whose (trailing) host is emphasized.
    input.setInput({text: 'https://www.google.com', inline: ''});
    input.urlEmphasis = {
      textIsUrl: true,
      deemphasisMode: UrlDeemphasisMode.kAllButHost,
      schemeRange: {start: 0, end: 5},
      hostRange: {start: 8, end: 22},
      schemeStrikeThrough: false,
      schemeDangerous: false,
    };
    await input.updateComplete;
    assertMirrorColorMatchesTrailingText(/*dimmed=*/ false);

    // A search query, which is never de-emphasized.
    input.setInput({text: 'search query text', inline: ''});
    input.urlEmphasis = null;
    await input.updateComplete;
    assertMirrorColorMatchesTrailingText(/*dimmed=*/ false);
  });

  test('Emphasizes data URL scheme in mirror element', async () => {
    input = await createInput({urlEmphasisEnabled: true});
    input.setInput({text: 'data:text/html,hello', inline: ''});
    input.urlEmphasis = {
      textIsUrl: true,
      deemphasisMode: UrlDeemphasisMode.kAllButScheme,
      schemeRange: {start: 0, end: 4},
      hostRange: {start: 0, end: 0},
      schemeStrikeThrough: false,
      schemeDangerous: false,
    };
    await input.updateComplete;

    const mirror = input.shadowRoot.querySelector('#mirror');
    assertTrue(!!mirror);
    const spans = mirror.querySelectorAll('span');
    assertEquals(2, spans.length);

    assertEquals('data', spans[0]!.textContent);
    assertFalse(spans[0]!.classList.contains('dimmed'));

    assertEquals(':text/html,hello', spans[1]!.textContent);
    assertTrue(spans[1]!.classList.contains('dimmed'));
  });

  test(
      'Styles only the inner scheme of view-source: URLs in mirror element',
      async () => {
        input = await createInput({urlEmphasisEnabled: true});
        input.setInput(
            {text: 'view-source:https://example.com/path', inline: ''});
        input.urlEmphasis = {
          textIsUrl: true,
          deemphasisMode: UrlDeemphasisMode.kAllButHost,
          schemeRange: {start: 12, end: 17},
          hostRange: {start: 20, end: 31},
          schemeStrikeThrough: true,
          schemeDangerous: false,
        };
        await input.updateComplete;

        const mirror = input.shadowRoot.querySelector('#mirror');
        assertTrue(!!mirror);
        const spans = mirror.querySelectorAll('span');
        assertEquals(5, spans.length);

        // The "view-source:" prefix is not part of the scheme range, so it
        // gets the base (dimmed) style and no security styling.
        assertEquals('view-source:', spans[0]!.textContent);
        assertTrue(spans[0]!.classList.contains('dimmed'));
        assertFalse(spans[0]!.classList.contains('strikethrough'));

        assertEquals('https', spans[1]!.textContent);
        assertFalse(spans[1]!.classList.contains('dimmed'));
        assertTrue(spans[1]!.classList.contains('strikethrough'));

        assertEquals('://', spans[2]!.textContent);
        assertTrue(spans[2]!.classList.contains('dimmed'));

        assertEquals('example.com', spans[3]!.textContent);
        assertFalse(spans[3]!.classList.contains('dimmed'));

        assertEquals('/path', spans[4]!.textContent);
        assertTrue(spans[4]!.classList.contains('dimmed'));
      });

  test(
      'Emphasizes only the inner data: scheme of view-source: URLs',
      async () => {
        input = await createInput({urlEmphasisEnabled: true});
        input.setInput({text: 'view-source:data:text/html,hi', inline: ''});
        input.urlEmphasis = {
          textIsUrl: true,
          deemphasisMode: UrlDeemphasisMode.kAllButScheme,
          schemeRange: {start: 12, end: 16},
          hostRange: null,
          schemeStrikeThrough: false,
          schemeDangerous: false,
        };
        await input.updateComplete;

        const mirror = input.shadowRoot.querySelector('#mirror');
        assertTrue(!!mirror);
        const spans = mirror.querySelectorAll('span');
        assertEquals(3, spans.length);

        assertEquals('view-source:', spans[0]!.textContent);
        assertTrue(spans[0]!.classList.contains('dimmed'));

        assertEquals('data', spans[1]!.textContent);
        assertFalse(spans[1]!.classList.contains('dimmed'));

        assertEquals(':text/html,hi', spans[2]!.textContent);
        assertTrue(spans[2]!.classList.contains('dimmed'));
      });

  test('Clears mirror element contents when input is empty', async () => {
    input = await createInput({urlEmphasisEnabled: true});
    input.setInput({text: 'https://example.com', inline: ''});
    input.urlEmphasis = {
      textIsUrl: true,
      deemphasisMode: UrlDeemphasisMode.kAllButHost,
      schemeRange: {start: 0, end: 5},
      hostRange: {start: 8, end: 19},
      schemeStrikeThrough: false,
      schemeDangerous: false,
    };
    await input.updateComplete;

    input.setInput({text: '', inline: ''});
    await input.updateComplete;

    const mirror = input.shadowRoot.querySelector<HTMLElement>('#mirror');
    assertTrue(!!mirror);
    const spans = mirror.querySelectorAll('span');
    assertEquals(0, spans.length);
    assertEquals('', mirror.textContent);
    assertEquals('', mirror.dir);
    assertEquals('', input.inputElement.dir);
  });

  test(
      'Renders non-URL text as undimmed single span matching Views Omnibox',
      async () => {
        input = await createInput({urlEmphasisEnabled: true});
        input.setInput({text: 'exampleexampleexample', inline: ''});
        input.urlEmphasis = null;
        await input.updateComplete;

        const mirror = input.shadowRoot.querySelector('#mirror');
        assertTrue(!!mirror);
        const spans = mirror.querySelectorAll('span');
        assertEquals(1, spans.length);

        assertEquals('exampleexampleexample', spans[0]!.textContent);
        assertFalse(spans[0]!.classList.contains('dimmed'));
      });

  test('Mirror preserves whitespace like the underlying input', async () => {
    input = await createInput({urlEmphasisEnabled: true});
    const mirror = input.shadowRoot.querySelector<HTMLElement>('#mirror');
    assertTrue(!!mirror);

    // The mirror must preserve whitespace and never wrap, matching how the
    // <input> renders its value.
    const mirrorStyle = window.getComputedStyle(mirror);
    assertEquals(
        'preserve', mirrorStyle.getPropertyValue('white-space-collapse'));
    assertEquals('nowrap', mirrorStyle.getPropertyValue('text-wrap-mode'));

    // Leading and consecutive spaces must take up space in the mirror (as they
    // do in the <input>) so the visible text stays aligned with the caret.
    input.setInput({text: 'foo bar', inline: ''});
    await input.updateComplete;
    const singleSpaced = mirror.querySelector('span');
    assertTrue(!!singleSpaced);
    const singleSpacedWidth = singleSpaced.getBoundingClientRect().width;

    input.setInput({text: '  foo    bar', inline: ''});
    await input.updateComplete;
    const multiSpaced = mirror.querySelector('span');
    assertTrue(!!multiSpaced);
    assertEquals('  foo    bar', multiSpaced.textContent);
    assertTrue(multiSpaced.getBoundingClientRect().width > singleSpacedWidth);
  });

  test('Clears urlEmphasis on setInput when edit invalidates it', async () => {
    input = await createInput({urlEmphasisEnabled: true});
    input.setInput({text: 'https://oldurl.com', inline: ''});
    input.urlEmphasis = {
      textIsUrl: true,
      deemphasisMode: UrlDeemphasisMode.kAllButHost,
      schemeRange: {start: 0, end: 5},
      hostRange: {start: 8, end: 18},
      schemeStrikeThrough: false,
      schemeDangerous: false,
    };
    await input.updateComplete;

    input.setInput({text: 'https://', inline: ''});
    assertEquals(null, input.urlEmphasis);
  });

  // Until the browser sends the emphasis for the edited text, the previous
  // emphasis is carried over so that deemphasized text doesn't flicker.
  test('Keeps URL emphasis in mirror element while typing', async () => {
    input = await createInput({urlEmphasisEnabled: true});
    input.setInput({text: 'https://example.com', inline: ''});
    input.urlEmphasis = {
      textIsUrl: true,
      deemphasisMode: UrlDeemphasisMode.kAllButHost,
      schemeRange: {start: 0, end: 5},
      hostRange: {start: 8, end: 19},
      schemeStrikeThrough: false,
      schemeDangerous: false,
    };
    await input.updateComplete;

    // Editing a pathless host shifts its end while keeping the scheme dimmed.
    input.setInput({text: 'https://example.co', inline: ''});
    const mirror = input.shadowRoot.querySelector<HTMLElement>('#mirror');
    assertTrue(!!mirror);
    // The mirror is updated synchronously, before the next render.
    let spans = mirror.querySelectorAll('span');
    assertDeepEquals(
        ['https', '://', 'example.co'],
        Array.from(spans, span => span.textContent));
    assertTrue(spans[0]!.classList.contains('dimmed'));
    assertTrue(spans[1]!.classList.contains('dimmed'));
    assertFalse(spans[2]!.classList.contains('dimmed'));

    // Typing in the path keeps both the scheme and path deemphasized.
    input.setInput({text: 'https://example.co/a', inline: ''});
    input.urlEmphasis = {
      textIsUrl: true,
      deemphasisMode: UrlDeemphasisMode.kAllButHost,
      schemeRange: {start: 0, end: 5},
      hostRange: {start: 8, end: 18},
      schemeStrikeThrough: false,
      schemeDangerous: false,
    };
    await input.updateComplete;
    input.setInput({text: 'https://example.co/ab', inline: ''});
    spans = mirror.querySelectorAll('span');
    assertDeepEquals(
        ['https', '://', 'example.co', '/ab'],
        Array.from(spans, span => span.textContent));
    assertTrue(spans[0]!.classList.contains('dimmed'));
    assertTrue(spans[1]!.classList.contains('dimmed'));
    assertFalse(spans[2]!.classList.contains('dimmed'));
    assertTrue(spans[3]!.classList.contains('dimmed'));
  });

  test('Adjusts URL emphasis for edits', () => {
    const emphasis = {
      textIsUrl: true,
      deemphasisMode: UrlDeemphasisMode.kAllButHost,
      schemeRange: {start: 0, end: 5},
      hostRange: {start: 8, end: 19},
      schemeStrikeThrough: true,
      schemeDangerous: true,
    };
    const oldText = 'https://example.com/path';

    // Unchanged text keeps emphasis (including security styling) as is.
    assertEquals(
        emphasis, adjustUrlEmphasisForEdit(emphasis, oldText, oldText));

    // Edits after `hostRange.end` when a tail exists keep ranges and drop
    // security styling.
    const expectedPathEditEmphasis = {
      ...emphasis,
      schemeStrikeThrough: false,
      schemeDangerous: false,
    };
    assertDeepEquals(
        expectedPathEditEmphasis,
        adjustUrlEmphasisForEdit(emphasis, oldText, 'https://example.com/pat'));
    assertDeepEquals(
        expectedPathEditEmphasis,
        adjustUrlEmphasisForEdit(
            emphasis, oldText, 'https://example.com/apath'));
    assertDeepEquals(
        expectedPathEditEmphasis,
        adjustUrlEmphasisForEdit(
            emphasis, oldText, 'https://example.com/path/more'));
    assertDeepEquals(
        expectedPathEditEmphasis,
        adjustUrlEmphasisForEdit(emphasis, oldText, 'https://example.com'));

    // Edits in the host shift `hostRange.end` and drop the security styling.
    assertDeepEquals(
        {
          ...emphasis,
          hostRange: {start: 8, end: 20},
          schemeStrikeThrough: false,
          schemeDangerous: false,
        },
        adjustUrlEmphasisForEdit(
            emphasis, oldText, 'https://examples.com/path'));
    assertDeepEquals(
        {start: 8, end: 22},
        adjustUrlEmphasisForEdit(
            emphasis, oldText, 'https://example.com.uk/path')
            ?.hostRange);
    assertDeepEquals(
        {start: 8, end: 14},
        adjustUrlEmphasisForEdit(emphasis, oldText, 'https://ex.com/path')
            ?.hostRange);
    assertDeepEquals(
        {start: 8, end: 23},
        adjustUrlEmphasisForEdit(
            emphasis, 'https://example.com', 'https://www.example.com')
            ?.hostRange);
    assertDeepEquals(
        {start: 8, end: 18},
        adjustUrlEmphasisForEdit(
            emphasis, 'https://example.com', 'https://example.co')
            ?.hostRange);
    assertDeepEquals(
        {start: 8, end: 20},
        adjustUrlEmphasisForEdit(
            emphasis, 'https://example.com', 'https://example.com/')
            ?.hostRange);

    // Edits overlapping the scheme null `schemeRange` and shift `hostRange`.
    assertDeepEquals(
        {
          ...emphasis,
          schemeRange: null,
          hostRange: {start: 7, end: 18},
          schemeStrikeThrough: false,
          schemeDangerous: false,
        },
        adjustUrlEmphasisForEdit(emphasis, oldText, 'http://example.com/path'));

    // Edits in the separator keep `schemeRange` and shift `hostRange`.
    assertDeepEquals(
        {
          ...emphasis,
          schemeRange: {start: 0, end: 5},
          hostRange: {start: 7, end: 18},
          schemeStrikeThrough: false,
          schemeDangerous: false,
        },
        adjustUrlEmphasisForEdit(emphasis, oldText, 'https:/example.com/path'));

    // Edits before `schemeRange` shift both `schemeRange` and `hostRange`.
    const viewSourceEmphasis = {
      textIsUrl: true,
      deemphasisMode: UrlDeemphasisMode.kAllButHost,
      schemeRange: {start: 12, end: 17},
      hostRange: {start: 20, end: 31},
      schemeStrikeThrough: false,
      schemeDangerous: false,
    };
    assertDeepEquals(
        {
          ...viewSourceEmphasis,
          schemeRange: {start: 11, end: 16},
          hostRange: {start: 19, end: 30},
        },
        adjustUrlEmphasisForEdit(
            viewSourceEmphasis, 'view-source:https://example.com',
            'view-sourc:https://example.com'));

    // Hostless `data:` URLs preserve `schemeRange` across payload edits, and
    // clear emphasis if the scheme itself is edited.
    const dataEmphasis = {
      textIsUrl: true,
      deemphasisMode: UrlDeemphasisMode.kAllButScheme,
      schemeRange: {start: 0, end: 4},
      hostRange: null,
      schemeStrikeThrough: false,
      schemeDangerous: false,
    };
    assertDeepEquals(
        dataEmphasis,
        adjustUrlEmphasisForEdit(
            dataEmphasis, 'data:text/html,foo', 'data:text/plain,foo'));
    assertDeepEquals(
        dataEmphasis, adjustUrlEmphasisForEdit(dataEmphasis, 'data', 'data:'));
    assertEquals(
        null,
        adjustUrlEmphasisForEdit(
            dataEmphasis, 'data:text/html,foo', 'dat:text/html,foo'));

    // Edits spanning across `hostRange` boundaries, replacing the text, or
    // emptying the host clear the emphasis.
    assertEquals(
        null,
        adjustUrlEmphasisForEdit(emphasis, oldText, 'https://example.co'));
    assertEquals(
        null, adjustUrlEmphasisForEdit(emphasis, oldText, 'https:com/path'));
    assertEquals(null, adjustUrlEmphasisForEdit(emphasis, oldText, 'foo'));
    assertEquals(null, adjustUrlEmphasisForEdit(emphasis, oldText, 'https://'));
    assertEquals(
        null, adjustUrlEmphasisForEdit(emphasis, oldText, 'https:///path'));

    // Without URL emphasis, there's nothing to carry over.
    assertEquals(null, adjustUrlEmphasisForEdit(null, oldText, oldText + 'x'));
    assertEquals(
        null,
        adjustUrlEmphasisForEdit(
            {...emphasis, textIsUrl: false}, oldText, oldText + 'x'));
  });

  // Like the native omnibox, the additional text (e.g. the URL of a page whose
  // title is inline autocompleted) is shown right after the input's text.
  test('Shows additional text after the text in mirror element', async () => {
    loadTimeData.overrideValues({reportMetrics: false});
    input = await createInput({urlEmphasisEnabled: true});
    input.setInput({
      text: 'king',
      inline: ' Arthur - Wikipedia',
      additionalText: ' - en.wikipedia.org/wiki/King_Arthur',
    });
    await input.updateComplete;

    // The additional text isn't part of the input's value.
    assertEquals('king Arthur - Wikipedia', input.inputElement.value);
    assertEquals(4, input.inputElement.selectionStart);
    assertEquals(23, input.inputElement.selectionEnd);

    const mirror = input.shadowRoot.querySelector<HTMLElement>('#mirror');
    assertTrue(!!mirror);
    assertEquals(
        'king Arthur - Wikipedia - en.wikipedia.org/wiki/King_Arthur',
        mirror.textContent);
    const additionalText = mirror.querySelector<HTMLElement>('#additionalText');
    assertTrue(!!additionalText);
    assertEquals(mirror.lastElementChild, additionalText);
    assertEquals(
        ' - en.wikipedia.org/wiki/King_Arthur', additionalText.textContent);
    assertTrue(isVisible(additionalText));

    // It starts where the input's text ends, and is painted in the color of
    // URLs in the matches.
    const textSpan = additionalText.previousElementSibling!;
    assertTrue(
        Math.abs(
            textSpan.getBoundingClientRect().right -
            additionalText.getBoundingClientRect().left) < 1);
    additionalText.style.setProperty(
        '--color-omnibox-results-url', 'rgb(1, 2, 3)');
    assertEquals('rgb(1, 2, 3)', getComputedStyle(additionalText).color);
    additionalText.style.removeProperty('--color-omnibox-results-url');

    // Typing the next character of the inline autocompletion keeps showing it,
    // since the input still shows the same match.
    const keydownEvent = new KeyboardEvent('keydown', {
      key: ' ',
      cancelable: true,
    });
    input.inputElement.dispatchEvent(keydownEvent);
    assertTrue(keydownEvent.defaultPrevented);
    assertEquals('king ', input.lastInput().text);
    assertEquals(
        ' - en.wikipedia.org/wiki/King_Arthur',
        mirror.querySelector('#additionalText')?.textContent);

    // Any other update clears it, e.g. when another match is selected.
    input.setInput({text: 'king arthur legend', inline: ''});
    await input.updateComplete;
    assertEquals(null, mirror.querySelector('#additionalText'));
    assertEquals('king arthur legend', mirror.textContent);
  });

  test('Clears additional text when the user edits the input', async () => {
    loadTimeData.overrideValues({reportMetrics: false});
    input = await createInput({urlEmphasisEnabled: true});
    input.setInput({
      text: 'king',
      inline: ' Arthur - Wikipedia',
      additionalText: ' - en.wikipedia.org/wiki/King_Arthur',
    });
    await input.updateComplete;
    const mirror = input.shadowRoot.querySelector<HTMLElement>('#mirror');
    assertTrue(!!mirror);
    assertTrue(!!mirror.querySelector('#additionalText'));

    input.inputElement.value = 'kin';
    input.inputElement.dispatchEvent(new InputEvent('input'));
    await input.updateComplete;
    assertEquals(null, mirror.querySelector('#additionalText'));
    assertEquals('kin', mirror.textContent);
  });

  test('clearAdditionalText() clears additional text', async () => {
    input = await createInput({urlEmphasisEnabled: true});
    input.setInput({
      text: 'king',
      inline: ' Arthur - Wikipedia',
      additionalText: ' - en.wikipedia.org/wiki/King_Arthur',
    });
    await input.updateComplete;
    const mirror = input.shadowRoot.querySelector<HTMLElement>('#mirror');
    assertTrue(!!mirror);
    assertTrue(!!mirror.querySelector('#additionalText'));

    input.clearAdditionalText();
    assertEquals(null, mirror.querySelector('#additionalText'));
    assertEquals('king Arthur - Wikipedia', mirror.textContent);
    // The input itself is unchanged.
    assertEquals('king Arthur - Wikipedia', input.inputElement.value);
    assertEquals(' Arthur - Wikipedia', input.lastInput().inline);
  });

  // Returns a `KeyboardEvent` using `target` to populate `composedPath`.
  function keydown(
      init: KeyboardEventInit,
      target: EventTarget = input.inputElement): KeyboardEvent {
    const e = new KeyboardEvent('keydown', init);
    e.composedPath = () => [target];
    return e;
  }

  // Right and End conditionally accept the additional text.
  test(
      'Accepts additional text with ArrowRight or End at the end', async () => {
        input = await createInput({urlEmphasisEnabled: true});
        input.setInput({
          text: '123',
          inline: '',
          additionalText: ' - abc.com/123',
        });
        await input.updateComplete;
        input.setSelectionRange(3, 3);
        for (const key of ['ArrowRight', 'End']) {
          assertTrue(input.shouldAcceptAdditionalText(keydown({key})));
        }

        // Not for other keys.
        for (const key of ['ArrowLeft', 'Home', 'a']) {
          assertFalse(input.shouldAcceptAdditionalText(keydown({key})));
        }

        // Not with modifiers.
        for (const modifier
                 of [{shiftKey: true}, {ctrlKey: true}, {altKey: true},
                     {metaKey: true}]) {
          assertFalse(input.shouldAcceptAdditionalText(
              keydown({key: 'ArrowRight', ...modifier})));
        }

        // Not during IME composition.
        assertFalse(input.shouldAcceptAdditionalText(
            keydown({key: 'End', isComposing: true})));

        // Not for keys pressed outside the input, e.g. on a slotted button.
        assertFalse(input.shouldAcceptAdditionalText(
            keydown({key: 'ArrowRight'}, input)));

        // Not when the caret isn't at the end.
        input.setSelectionRange(2, 2);
        assertFalse(
            input.shouldAcceptAdditionalText(keydown({key: 'ArrowRight'})));

        // Not when text is selected.
        input.setSelectionRange(2, 3);
        assertFalse(input.shouldAcceptAdditionalText(keydown({key: 'End'})));
      });

  test('Does not accept additional text unless shown alone', async () => {
    input = await createInput({urlEmphasisEnabled: true});
    function shouldAccept(): boolean {
      const length = input.inputElement.value.length;
      input.setSelectionRange(length, length);
      return input.shouldAcceptAdditionalText(keydown({key: 'End'}));
    }

    // Not without additional text.
    input.setInput({text: '123', inline: ''});
    await input.updateComplete;
    assertFalse(shouldAccept());

    // Not with inline autocompletion, which Right and End accept instead.
    input.setInput({
      text: 'king',
      inline: ' Arthur - Wikipedia',
      additionalText: ' - en.wikipedia.org/wiki/King_Arthur',
    });
    await input.updateComplete;
    assertFalse(shouldAccept());

    // Not if the additional text isn't shown, i.e. without the #mirror.
    input = await createInput({urlEmphasisEnabled: false});
    input.setInput({
      text: '123',
      inline: '',
      additionalText: ' - abc.com/123',
    });
    await input.updateComplete;
    assertFalse(shouldAccept());
  });

  // Like the native omnibox's additional text label, additional text that
  // doesn't fit after the text is elided with an ellipsis, rather than cut off
  // (or pushing the text out of view).
  test('Elides additional text that does not fit', async () => {
    input = await createInput({urlEmphasisEnabled: true});
    input.style.width = '400px';
    const mirror = input.shadowRoot.querySelector<HTMLElement>('#mirror');
    assertTrue(!!mirror);

    // Where the text is painted without additional text.
    input.setInput({text: 'king', inline: ' Arthur - Wikipedia'});
    await input.updateComplete;
    const textRect = mirror.querySelector('span')!.getBoundingClientRect();

    const additionalText = ' - en.wikipedia.org/wiki/King_Arthur' +
        '/a/very/long/path'.repeat(10);
    input.setInput({
      text: 'king',
      inline: ' Arthur - Wikipedia',
      additionalText,
    });
    await input.updateComplete;

    // The text is painted exactly where it was, i.e. still over the input's
    // own (transparent) text, and in full.
    const mirrorText = mirror.querySelector<HTMLElement>('#mirrorText');
    assertTrue(!!mirrorText);
    const span = mirrorText.querySelector('span')!;
    assertEquals('king Arthur - Wikipedia', mirrorText.textContent);
    const spanRect = span.getBoundingClientRect();
    assertTrue(Math.abs(textRect.left - spanRect.left) < 0.5);
    assertTrue(Math.abs(textRect.top - spanRect.top) < 0.5);
    assertTrue(Math.abs(textRect.width - spanRect.width) < 0.5);
    assertTrue(mirrorText.scrollWidth <= mirrorText.clientWidth);

    // The additional text fills the rest of the #mirror's content box, and is
    // elided with an ellipsis.
    const additionalTextEl =
        mirror.querySelector<HTMLElement>('#additionalText');
    assertTrue(!!additionalTextEl);
    assertEquals(additionalText, additionalTextEl.textContent);
    assertEquals('ellipsis', getComputedStyle(additionalTextEl).textOverflow);
    assertTrue(
        additionalTextEl.scrollWidth > additionalTextEl.clientWidth,
        'additional text should be truncated');
    const mirrorStyle = getComputedStyle(mirror);
    const mirrorRect = mirror.getBoundingClientRect();
    const additionalTextRect = additionalTextEl.getBoundingClientRect();
    assertTrue(Math.abs(spanRect.right - additionalTextRect.left) < 1);
    assertTrue(
        Math.abs(
            mirrorRect.right - parseFloat(mirrorStyle.paddingRight) -
            additionalTextRect.right) < 1,
        `additional text ends at ${additionalTextRect.right}px, not at the ` +
            'end of the #mirror\'s content box');
    assertEquals(0, mirror.scrollLeft);
  });

  test(
      'Does not clear urlEmphasis on setInput if value does not change',
      async () => {
        input = await createInput({urlEmphasisEnabled: true});
        input.setInput({text: 'https://newurl.com', inline: ''});
        await input.updateComplete;

        input.urlEmphasis = {
          textIsUrl: true,
          deemphasisMode: UrlDeemphasisMode.kAllButHost,
          schemeRange: {start: 0, end: 8},
          hostRange: {start: 8, end: 18},
          schemeStrikeThrough: false,
          schemeDangerous: false,
        };
        await input.updateComplete;

        // Calling setInput() with identical full value.
        input.setInput({text: 'https://newurl.com', inline: ''});
        assertNotEquals(null, input.urlEmphasis);
      });

  test('Selected text is painted above the mirror element', async () => {
    input = await createInput({urlEmphasisEnabled: true});
    const selectionForeground = 'rgb(255, 255, 255)';
    input.style.setProperty(
        '--color-searchbox-selection-foreground', selectionForeground);
    input.setInput({text: 'chrome://flags', inline: ''});
    await input.updateComplete;

    const mirror = input.shadowRoot.querySelector<HTMLElement>('#mirror');
    assertTrue(!!mirror);
    assertTrue(isVisible(mirror));

    // The mirror must be painted beneath the input, so that the input's
    // selection highlight and selected text are drawn on top of it rather than
    // being covered by the mirror's emphasis-colored text.
    const mirrorZIndex = Number(window.getComputedStyle(mirror).zIndex);
    const inputZIndex =
        Number(window.getComputedStyle(input.inputElement).zIndex);
    assertTrue(
        mirrorZIndex < inputZIndex,
        `mirror z-index ${mirrorZIndex} >= input z-index ${inputZIndex}`);

    // Unselected input text is transparent (the mirror renders it instead),
    // but selected text must remain visible.
    assertEquals(
        'rgba(0, 0, 0, 0)', window.getComputedStyle(input.inputElement).color);
    assertEquals(
        selectionForeground,
        window.getComputedStyle(input.inputElement, '::selection').color);
  });

  // Blink paints the default composition underline in the input's text color,
  // so the input must paint its own text while composing.
  test('Input paints its own text while composing', async () => {
    for (const multiLineEnabled of [false, true]) {
      const message = `multiLineEnabled: ${multiLineEnabled}`;
      input = await createInput({urlEmphasisEnabled: true, multiLineEnabled});
      const textColor = 'rgb(1, 2, 3)';
      input.style.setProperty('--color-omnibox-text', textColor);
      input.setInput({text: 'https://example.com/', inline: ''});
      await input.updateComplete;
      const mirror = input.shadowRoot.querySelector<HTMLElement>('#mirror');
      assertTrue(!!mirror);
      function assertInputPaintsText(paintsText: boolean) {
        assertEquals(
            paintsText ? textColor : 'rgba(0, 0, 0, 0)',
            window.getComputedStyle(input.inputElement).color, message);
        assertEquals(
            paintsText ? 'hidden' : 'visible',
            window.getComputedStyle(mirror!).visibility, message);
      }
      assertInputPaintsText(false);

      input.inputElement.dispatchEvent(
          new CompositionEvent('compositionstart', {data: ''}));
      await input.updateComplete;
      assertInputPaintsText(true);

      input.inputElement.dispatchEvent(
          new CompositionEvent('compositionend', {data: 'に'}));
      await input.updateComplete;
      assertInputPaintsText(false);

      // Setting the input's value drops the composition, without a
      // 'compositionend' event.
      input.inputElement.dispatchEvent(
          new CompositionEvent('compositionstart', {data: ''}));
      await input.updateComplete;
      assertInputPaintsText(true);
      input.setInput({text: 'https://example.org/', inline: ''});
      await input.updateComplete;
      assertInputPaintsText(false);
    }
  });

  test('Input background never covers the mirror element', async () => {
    for (const multiLineEnabled of [false, true]) {
      input = await createInput({urlEmphasisEnabled: true, multiLineEnabled});
      // Embedders such as Lens set this to give the input a background, which
      // would hide the mirror painted beneath the input.
      input.style.setProperty(
          '--color-cr-searchbox-input-textarea', 'rgb(255, 0, 0)');
      await input.updateComplete;

      assertEquals(
          'rgba(0, 0, 0, 0)',
          window.getComputedStyle(input.inputElement).backgroundColor,
          `multiLineEnabled: ${multiLineEnabled}`);
    }
  });

  test('Input shrinks to keep slotted controls inside the box', async () => {
    input = await createInput({multiLineEnabled: true});
    // Text with a large min-content width (a single long word).
    input.setInput({text: 'a'.repeat(100), inline: ''});

    const button = document.createElement('button');
    button.slot = 'action-buttons';
    button.style.flexShrink = '0';
    button.style.width = '100px';
    input.appendChild(button);
    input.style.width = '200px';
    await input.updateComplete;
    await microtasksFinished();

    const container =
        input.shadowRoot.querySelector<HTMLElement>('#inputInnerContainer');
    assertTrue(!!container);
    const containerRect = container.getBoundingClientRect();
    const buttonRect = button.getBoundingClientRect();
    const inputRect = input.inputElement.getBoundingClientRect();
    assertTrue(
        buttonRect.right <= containerRect.right,
        `button right ${buttonRect.right} overflows container right ${
            containerRect.right}`);
    assertTrue(
        inputRect.right <= buttonRect.left,
        `input right ${inputRect.right} overlaps button left ${
            buttonRect.left}`);
  });

  test('Hides placeholder-overlay slot when input is non-empty', async () => {
    input = await createInput({placeholderText: 'Search'});
    const overlay = document.createElement('div');
    overlay.slot = 'placeholder-overlay';
    overlay.textContent = 'Overlay';
    input.appendChild(overlay);
    await input.updateComplete;
    await microtasksFinished();

    const slot = input.shadowRoot.querySelector<HTMLSlotElement>(
        'slot[name="placeholder-overlay"]');
    assertTrue(!!slot);
    assertNotEquals('none', window.getComputedStyle(slot).display);

    // Even a single space makes :placeholder-shown false and hides the slot.
    input.setInput({text: ' ', inline: ''});
    await input.updateComplete;
    assertEquals('none', window.getComputedStyle(slot).display);

    // Match preview also sets input.value and hides the slot.
    input.setInput(
        {text: 'https://example.com', inline: '', isMatchPreview: true});
    await input.updateComplete;
    assertEquals('none', window.getComputedStyle(slot).display);

    // Clearing the input shows the slot again.
    input.setInput({text: '', inline: ''});
    await input.updateComplete;
    assertNotEquals('none', window.getComputedStyle(slot).display);
  });

  test('Scrolls to end when setInput sets long RTL text', async () => {
    input = await createInput({urlEmphasisEnabled: true});
    input.style.width = '200px';
    await input.updateComplete;

    const inputEl = input.inputElement;
    const mirror = input.shadowRoot.querySelector<HTMLElement>('#mirror');
    assertTrue(!!mirror);
    const longRtl = 'مرحبا بالعالم '.repeat(25) + 'مرحبا chrome world 123';

    // While unfocused, the input stays at its start, where the #mirror elides
    // the text.
    input.setInput({text: longRtl, inline: '', moveCursorToEnd: true});
    await input.updateComplete;
    assertEquals('rtl', getComputedStyle(inputEl).direction);
    assertTrue(inputEl.scrollWidth > inputEl.clientWidth);
    assertEquals(0, inputEl.scrollLeft);
    assertEquals(0, mirror.scrollLeft);

    // While focused, it scrolls to the caret at the end, on the left.
    input.focus();
    input.setInput({text: longRtl, inline: '', moveCursorToEnd: true});
    await input.updateComplete;
    assertTrue(inputEl.scrollLeft < 0);
    assertTrue(
        Math.abs(
            inputEl.scrollLeft -
            -(inputEl.scrollWidth - inputEl.clientWidth)) <= 1);
    assertTrue(
        Math.abs(
            mirror.scrollLeft - -(mirror.scrollWidth - mirror.clientWidth)) <=
        1);
  });

  test('Keeps caret in view when edit flips direction to RTL', async () => {
    input = await createInput({urlEmphasisEnabled: true});
    input.style.width = '200px';
    await input.updateComplete;

    const inputEl = input.inputElement;
    const mirror = input.shadowRoot.querySelector<HTMLElement>('#mirror');
    assertTrue(!!mirror);
    const longRtl = 'مرحبا بالعالم '.repeat(25) + 'مرحبا chrome world 123';

    // Inserting long RTL text into an empty focused input (where dir=""
    // inherits LTR) flips the input's direction to RTL during the input event.
    input.focus();
    assertEquals('', inputEl.dir);
    document.execCommand('insertText', false, longRtl);
    await input.updateComplete;

    assertEquals('auto', inputEl.dir);
    assertEquals('rtl', getComputedStyle(inputEl).direction);
    assertEquals(longRtl.length, inputEl.selectionStart);
    assertEquals(longRtl.length, inputEl.selectionEnd);
    assertTrue(inputEl.scrollWidth > inputEl.clientWidth);
    assertTrue(inputEl.scrollLeft < 0);
    assertTrue(
        Math.abs(
            inputEl.scrollLeft -
            -(inputEl.scrollWidth - inputEl.clientWidth)) <= 1);
    assertTrue(
        Math.abs(
            mirror.scrollLeft - -(mirror.scrollWidth - mirror.clientWidth)) <=
        1);

    // Replacing a focused selected URL (dir="ltr") with long RTL text also
    // flips direction to RTL and must keep the caret at the end in view.
    input.setInput({text: 'https://example.com', inline: ''});
    input.urlEmphasis = {
      textIsUrl: true,
      deemphasisMode: UrlDeemphasisMode.kAllButHost,
      schemeRange: {start: 0, end: 5},
      hostRange: {start: 8, end: 19},
      schemeStrikeThrough: false,
      schemeDangerous: false,
    };
    await input.updateComplete;
    assertEquals('ltr', inputEl.dir);
    input.select();

    document.execCommand('insertText', false, longRtl);
    await input.updateComplete;

    assertEquals('auto', inputEl.dir);
    assertEquals('rtl', getComputedStyle(inputEl).direction);
    assertEquals(longRtl.length, inputEl.selectionStart);
    assertEquals(longRtl.length, inputEl.selectionEnd);
    assertTrue(inputEl.scrollLeft < 0);
    assertTrue(
        Math.abs(
            inputEl.scrollLeft -
            -(inputEl.scrollWidth - inputEl.clientWidth)) <= 1);
    assertTrue(
        Math.abs(
            mirror.scrollLeft - -(mirror.scrollWidth - mirror.clientWidth)) <=
        1);

    // Flipping direction while unfocused must not scroll away from the start
    // (where the #mirror elides the overflowing end with an ellipsis).
    input.blur();
    inputEl.scrollLeft = 0;
    input.urlEmphasis = {
      textIsUrl: true,
      deemphasisMode: UrlDeemphasisMode.kNothing,
      schemeRange: {start: 0, end: 0},
      hostRange: {start: 0, end: 0},
      schemeStrikeThrough: false,
      schemeDangerous: false,
    };
    await input.updateComplete;
    assertEquals('ltr', getComputedStyle(inputEl).direction);
    assertEquals(0, inputEl.scrollLeft);
    assertEquals(0, mirror.scrollLeft);
  });

  test(
      'Keeps caret in view when edit flips direction to LTR in RTL UI',
      async () => {
        input = await createInput({urlEmphasisEnabled: true});
        input.dir = 'rtl';
        input.style.width = '200px';
        await input.updateComplete;

        const inputEl = input.inputElement;
        const mirror = input.shadowRoot.querySelector<HTMLElement>('#mirror');
        assertTrue(!!mirror);
        const longLtr = 'hello world '.repeat(30);

        input.focus();
        assertEquals('', inputEl.dir);
        assertEquals('rtl', getComputedStyle(inputEl).direction);
        document.execCommand('insertText', false, longLtr);
        await input.updateComplete;

        assertEquals('auto', inputEl.dir);
        assertEquals('ltr', getComputedStyle(inputEl).direction);
        assertEquals(longLtr.length, inputEl.selectionStart);
        assertEquals(longLtr.length, inputEl.selectionEnd);
        assertTrue(inputEl.scrollWidth > inputEl.clientWidth);
        assertTrue(inputEl.scrollLeft > 0);
        assertTrue(
            Math.abs(
                inputEl.scrollLeft -
                (inputEl.scrollWidth - inputEl.clientWidth)) <= 1);
        assertTrue(
            Math.abs(
                mirror.scrollLeft -
                (mirror.scrollWidth - mirror.clientWidth)) <= 1);
      });

  test(
      'Keeps caret in view when dir=auto flips LTR to RTL on insertText',
      async () => {
        input = await createInput({urlEmphasisEnabled: true});
        input.style.width = '200px';
        await input.updateComplete;

        const inputEl = input.inputElement;
        const mirror = input.shadowRoot.querySelector<HTMLElement>('#mirror');
        assertTrue(!!mirror);
        const longRtl = 'مرحبا بالعالم '.repeat(25) + 'مرحبا chrome world 123';

        input.focus();
        input.setInput({text: 'hello', inline: ''});
        await input.updateComplete;
        assertEquals('auto', inputEl.dir);
        assertEquals('ltr', getComputedStyle(inputEl).direction);
        input.select();

        document.execCommand('insertText', false, longRtl);
        await input.updateComplete;

        assertEquals('auto', inputEl.dir);
        assertEquals('rtl', getComputedStyle(inputEl).direction);
        assertEquals(longRtl.length, inputEl.selectionStart);
        assertEquals(longRtl.length, inputEl.selectionEnd);
        assertTrue(inputEl.scrollLeft < 0);
        assertTrue(
            Math.abs(
                inputEl.scrollLeft -
                -(inputEl.scrollWidth - inputEl.clientWidth)) <= 1);
        assertTrue(
            Math.abs(
                mirror.scrollLeft -
                -(mirror.scrollWidth - mirror.clientWidth)) <= 1);
      });

  test('Each selection label is narrated by a new labeled option', async () => {
    input = await createInput();
    const inputElement = input.inputElement;
    const listbox = input.$.selectionListbox;
    const paintFinished = () => {
      return new Promise<void>(resolve => afterNextPaint(resolve));
    };
    // Screen readers narrate a focus change onto the new option, and some
    // narrate changes to the focused option's name too, so options must not
    // change once added, except for replaced ones being unselected: a name
    // change would be narrated on top of the focus change by some screen
    // readers, and not at all by VoiceOver.
    const optionMutations: MutationRecord[] = [];
    const isReplacedOptionUnselected = (record: MutationRecord) => {
      return record.attributeName === 'aria-selected' &&
          (record.target as Element).getAttribute('aria-selected') === 'false';
    };
    const observer = new MutationObserver(records => {
      optionMutations.push(...records.filter(record => {
        return record.target !== listbox && !isReplacedOptionUnselected(record);
      }));
    });
    observer.observe(listbox, {
      attributes: true,
      characterData: true,
      childList: true,
      subtree: true,
    });
    // Nothing is notified on top of the focus change.
    const notifications: string[] = [];
    document.ariaNotify = (message: string) => {
      notifications.push(message);
    };
    function assertActiveOption(label: string): Element {
      const option = inputElement.ariaActiveDescendantElement;
      assertTrue(!!option);
      assertEquals(listbox, option.parentElement);
      assertEquals('option', option.getAttribute('role'));
      assertEquals('true', option.getAttribute('aria-selected'));
      assertEquals('1', option.getAttribute('aria-posinset'));
      assertEquals('1', option.getAttribute('aria-setsize'));
      assertEquals(label, option.textContent);
      assertFalse(listbox.hidden);
      // It is the only selected option, even while replaced ones remain, so
      // screen readers that follow the listbox's selection stay on it.
      assertDeepEquals(
          [option],
          Array.from(listbox.querySelectorAll('[aria-selected=true]')));
      for (const replaced of listbox.children) {
        if (replaced !== option) {
          assertEquals('false', replaced.getAttribute('aria-selected'));
        }
      }
      return option;
    }

    try {
      // The first selection moves screen readers onto an option holding its
      // label, which braille and "read current item" present while it lasts.
      input.setSelectionA11yLabel('cats, search suggestion, 2 of 10');
      const first = assertActiveOption('cats, search suggestion, 2 of 10');

      // A later selection, e.g. of a button, moves them onto a new option,
      // rather than changing the focused option's name. The replaced option
      // stays until after the next paint, so they don't see the option they
      // are on disappear.
      input.setSelectionA11yLabel('Switch to this tab');
      const second = assertActiveOption('Switch to this tab');
      assertNotEquals(first, second);
      assertDeepEquals([first, second], Array.from(listbox.children));
      await paintFinished();
      assertDeepEquals([second], Array.from(listbox.children));

      // The same label again is still a new option, so it is narrated again.
      input.setSelectionA11yLabel('Switch to this tab');
      const third = assertActiveOption('Switch to this tab');
      assertNotEquals(second, third);

      // Rapid selections leave only the last one's option.
      input.setSelectionA11yLabel('one');
      input.setSelectionA11yLabel('two');
      const two = assertActiveOption('two');
      await paintFinished();
      assertDeepEquals([two], Array.from(listbox.children));

      // Clearing the label returns screen readers to the input, silently.
      input.setSelectionA11yLabel('');
      assertEquals(null, inputElement.ariaActiveDescendantElement);
      assertTrue(listbox.hidden);
      assertEquals(0, listbox.children.length);

      await microtasksFinished();
      assertDeepEquals([], optionMutations);
      assertDeepEquals([], notifications);
    } finally {
      observer.disconnect();
      // Remove the stub of the native ariaNotify().
      delete document.ariaNotify;
    }
  });

  test(
      'Replaced options stay until the paint after their replacement',
      async () => {
        input = await createInput();
        const listbox = input.$.selectionListbox;
        input.setSelectionA11yLabel('zero');
        input.setSelectionA11yLabel('one');
        const [zero, one] = Array.from(listbox.children);
        assertTrue(!!zero);
        assertTrue(!!one);

        // The next selection comes after the frame that is to remove `zero`,
        // but before the removal itself, as a quick key press may.
        await new Promise(resolve => requestAnimationFrame(resolve));
        input.setSelectionA11yLabel('two');
        const two = input.inputElement.ariaActiveDescendantElement;
        assertTrue(!!two);
        await new Promise(resolve => setTimeout(resolve, 0));
        // Only `zero` is removed: `one` stays until the paint that follows its
        // own replacement, so screen readers don't see it disappear in the
        // update that moves them off it.
        assertDeepEquals([one, two], Array.from(listbox.children));

        await new Promise<void>(resolve => afterNextPaint(resolve));
        assertDeepEquals([two], Array.from(listbox.children));
      });

  test('Clearing the label with a removal pending', async () => {
    input = await createInput();
    const listbox = input.$.selectionListbox;
    input.setSelectionA11yLabel('a');
    input.setSelectionA11yLabel('b');
    // Clearing removes every option right away, including the one whose
    // removal is pending, and the next label starts afresh.
    input.setSelectionA11yLabel('');
    assertEquals(0, listbox.children.length);
    assertTrue(listbox.hidden);
    input.setSelectionA11yLabel('c');
    const c = input.inputElement.ariaActiveDescendantElement;
    assertTrue(!!c);
    assertEquals('c', c.textContent);
    assertEquals('true', c.getAttribute('aria-selected'));
    assertFalse(listbox.hidden);

    // The pending removal leaves the new option alone.
    await new Promise<void>(resolve => afterNextPaint(resolve));
    assertDeepEquals([c], Array.from(listbox.children));
    assertEquals(c, input.inputElement.ariaActiveDescendantElement);
    assertEquals('true', c.getAttribute('aria-selected'));
  });
});
