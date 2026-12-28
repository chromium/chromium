// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';

import {assertArrayEquals, assertDeepEquals, assertEquals, assertFalse, assertGE, assertLE, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {eventToPromise, microtasksFinished} from 'chrome://webui-test/test_util.js';
import {BrowserProxyImpl, OmniboxTextColor, TrackedElementManager} from 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';
import type {AdjustOmniboxTextForCopyResult, ReadonlyOmniboxElement} from 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';

import {TestToolbarBrowserProxy} from './test_toolbar_browser_proxy.js';
import type {TestToolbarUiHandler} from './test_toolbar_browser_proxy.js';

suite('ReadonlyOmnibox', function() {
  let omnibox: ReadonlyOmniboxElement;
  let uiHandler: TestToolbarUiHandler;

  const initialState = {
    browserVersion: 0,
    uiVersion: 0,
    tabSwitchVersion: 0,
    textPieces: [],
    placeholder: null,
    inlineAutocompletion: '',
    additionalText: '',
    a11yFriendlySuggestionText: '',
    formattedFullUrl: '',
    selection: null,
    textIsUrl: false,
    userInputInProgress: false,
    hasTemporaryText: false,
  };

  function getTextPieces(): NodeListOf<HTMLElement> {
    return omnibox.shadowRoot.querySelectorAll<HTMLElement>(
        '#textContainer span');
  }

  function checkPiece(
      piece: HTMLElement|undefined, expectText: string, expectStrike: boolean,
      expectColor: string): void {
    assertTrue(piece !== undefined);
    assertEquals(expectText, piece.textContent);
    const style = piece.computedStyleMap();
    assertEquals(
        expectStrike ? 'line-through' : 'none',
        style.get('text-decoration')?.toString());
    assertEquals(expectColor, style.get('color')?.toString());
  }

  function getTextInput(): HTMLInputElement|HTMLTextAreaElement {
    return omnibox.$.textInput.inputElement;
  }

  function getStringSelection(): string {
    const inp = getTextInput();
    return inp.value.substring(inp.selectionStart || 0, inp.selectionEnd || 0);
  }

  function fakeKeyDown(key: string, shiftDown: boolean = false) {
    const ev = new KeyboardEvent('keydown', {key, shiftKey: shiftDown});
    getTextInput().dispatchEvent(ev);
  }

  // Tests that the bounding boxes of `first` and `second` have the same
  // vertical bounds, and `first` is directly to the left of `second`.
  function assertLinedUp(first: HTMLElement, second: HTMLElement): void {
    const firstBounds = first.getBoundingClientRect();
    const secondBounds = second.getBoundingClientRect();
    assertLE(Math.abs(firstBounds.top - secondBounds.top), 0.1);
    assertLE(Math.abs(firstBounds.bottom - secondBounds.bottom), 0.1);
    assertLE(Math.abs(firstBounds.right - secondBounds.left), 0.1);
  }

  // buttons = 1 by default here, and 0 on up, since that's the current
  // state of the button during the respective event.
  function fakeLeftMouseDown(buttons = 1) {
    const evDown = new MouseEvent('mousedown', {detail: 1, button: 0, buttons});
    getTextInput().dispatchEvent(evDown);
  }

  function fakeLeftMouseUp(buttons = 0) {
    // Bubbles out of the shadow DOM like a real event, since the omnibox
    // listens for releases on the window.
    const evUp = new MouseEvent(
        'mouseup',
        {detail: 1, button: 0, buttons, bubbles: true, composed: true});
    getTextInput().dispatchEvent(evUp);
  }

  function fakePointerDown(
      pointerId: number, pointerType: string, clientX = 0, clientY = 0) {
    const evDown = new PointerEvent('pointerdown', {
      pointerId,
      pointerType,
      clientX,
      clientY,
      bubbles: true,
      cancelable: true,
    });
    getTextInput().dispatchEvent(evDown);
  }

  function fakePointerUp(
      pointerId: number, pointerType: string, clientX = 0, clientY = 0) {
    const evUp = new PointerEvent('pointerup', {
      pointerId,
      pointerType,
      clientX,
      clientY,
      bubbles: true,
      cancelable: true,
    });
    getTextInput().dispatchEvent(evUp);
  }

  function fakePointerCancel(pointerId: number, pointerType: string) {
    const evCancel = new PointerEvent('pointercancel', {
      pointerId,
      pointerType,
      bubbles: true,
      cancelable: true,
    });
    getTextInput().dispatchEvent(evCancel);
  }

  setup(() => {
    const browserProxy = new TestToolbarBrowserProxy();
    uiHandler = browserProxy.toolbarUIHandler;
    BrowserProxyImpl.setInstance(browserProxy);

    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    omnibox = document.createElement('readonly-omnibox');

    omnibox.style.setProperty('--color-omnibox-text', 'rgb(0, 255, 255)');
    omnibox.style.setProperty('--color-omnibox-text-dimmed', 'rgb(0, 255, 0)');
    omnibox.style.setProperty(
        '--color-omnibox-foreground-disabled', 'rgb(0, 0, 255)');
    omnibox.style.setProperty(
        '--color-omnibox-security-chip-dangerous', 'rgb(255, 0, 0)');
    document.body.appendChild(omnibox);
  });

  test('Setting text without selection', async () => {
    omnibox.browserOmniboxState = {
      ...initialState,
      textPieces: [
        {
          text: 'Hello',
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxText,
        },
      ],
      selection: null,
    };
    await microtasksFinished();
    assertEquals('Hello', omnibox.$.textContainer.textContent);
    assertEquals('Hello', getTextInput().value);

    // Now set to blank
    omnibox.browserOmniboxState = Object.assign(initialState);
    await microtasksFinished();
    assertEquals('', omnibox.$.textContainer.textContent);
    assertEquals('', getTextInput().value);
  });

  test('Setting text with multiple pieces', async () => {
    omnibox.browserOmniboxState = {
      ...initialState,
      textPieces: [
        {
          text: 'He',
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxText,
        },
        {
          text: 'llo',
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxText,
        },
      ],
      selection: null,
    };
    await microtasksFinished();
    assertEquals('Hello', omnibox.$.textContainer.textContent);
    assertEquals('Hello', getTextInput().value);
  });

  test('Text formatting', async () => {
    omnibox.browserOmniboxState = {
      ...initialState,
      textPieces: [
        {
          text: 'A0',
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxText,
        },
        {
          text: 'A1',
          strikethrough: true,
          color: OmniboxTextColor.kOmniboxText,
        },
        {
          text: 'B0',
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxTextDimmed,
        },
        {
          text: 'B1',
          strikethrough: true,
          color: OmniboxTextColor.kOmniboxTextDimmed,
        },
        {
          text: 'C0',
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxForegroundDisabled,
        },
        {
          text: 'C1',
          strikethrough: true,
          color: OmniboxTextColor.kOmniboxForegroundDisabled,
        },
        {
          text: 'D0',
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxSecurityChipDangerous,
        },
        {
          text: 'D1',
          strikethrough: true,
          color: OmniboxTextColor.kOmniboxSecurityChipDangerous,
        },
      ],
      selection: null,
    };
    await microtasksFinished();
    assertEquals('A0A1B0B1C0C1D0D1', omnibox.$.textContainer.textContent);
    assertEquals('A0A1B0B1C0C1D0D1', getTextInput().value);
    const pieces = getTextPieces();
    assertEquals(8, pieces.length);
    checkPiece(pieces[0], 'A0', false, 'rgb(0, 255, 255)');
    checkPiece(pieces[1], 'A1', true, 'rgb(0, 255, 255)');
    checkPiece(pieces[2], 'B0', false, 'rgb(0, 255, 0)');
    checkPiece(pieces[3], 'B1', true, 'rgb(0, 255, 0)');
    checkPiece(pieces[4], 'C0', false, 'rgb(0, 0, 255)');
    checkPiece(pieces[5], 'C1', true, 'rgb(0, 0, 255)');
    checkPiece(pieces[6], 'D0', false, 'rgb(255, 0, 0)');
    checkPiece(pieces[7], 'D1', true, 'rgb(255, 0, 0)');

    // Check CSS highlights.
    function verifyHighlight(
        hlName: string, expectText: string[], expectColor: string,
        expectStrike: boolean, expectPriority: number) {
      const hl = CSS.highlights.get(hlName);
      assertTrue(!!hl);
      assertEquals(expectPriority, hl.priority);
      assertEquals(expectText.length, hl.size);
      const text = [];
      for (const range of hl.values()) {
        text.push(
            getTextInput().value.substring(range.startOffset, range.endOffset));
        const hlStyle =
            getComputedStyle(getTextInput(), `::highlight(${hlName})`);
        assertEquals(expectColor, hlStyle.color);
        assertEquals(
            expectStrike ? 'line-through' : 'none', hlStyle.textDecorationLine);
      }
      expectText.sort();
      text.sort();
      assertArrayEquals(expectText, text);
    }

    // The color highlight ranges don't include the strikethrough state (since
    // that's a separate highlight).
    verifyHighlight(
        'toolbar-omnibox-dim', ['B0', 'B1'], 'rgb(0, 255, 0)',
        /*expectStrike=*/ false, /*expectPriority=*/ 0);
    verifyHighlight(
        'toolbar-omnibox-disabled', ['C0', 'C1'], 'rgb(0, 0, 255)',
        /*expectStrike=*/ false, /*expectPriority=*/ 0);
    verifyHighlight(
        'toolbar-omnibox-danger', ['D0', 'D1'], 'rgb(255, 0, 0)',
        /*expectStrike=*/ false, /*expectPriority=*/ 0);

    // Likewise strikethrough doesn't set color, so it gets the default.
    verifyHighlight(
        'toolbar-omnibox-strike', ['A1', 'B1', 'C1', 'D1'], 'rgb(0, 255, 255)',
        /*expectStrike=*/ true, /*expectPriority=*/ 1);
  });

  test('Placeholder formatting', async () => {
    omnibox.browserOmniboxState = {
      ...initialState,
      textPieces: [],
      placeholder: {
        text: 'Search your Default Search Engine',
        strikethrough: false,
        color: OmniboxTextColor.kOmniboxText,
      },
    };
    const input = getTextInput();
    await microtasksFinished();
    let placeHolderStyle = getComputedStyle(input, '::placeholder');
    assertEquals('rgb(0, 255, 255)', placeHolderStyle.color);
    assertEquals('Search your Default Search Engine', input.placeholder);
    assertEquals('visible', placeHolderStyle.visibility);

    omnibox.browserOmniboxState = {
      ...initialState,
      textPieces: [],
      placeholder: {
        text: 'Some other placeholder hint',
        strikethrough: false,
        color: OmniboxTextColor.kOmniboxForegroundDisabled,
      },
    };
    await microtasksFinished();
    placeHolderStyle = getComputedStyle(getTextInput(), '::placeholder');
    assertEquals('rgb(0, 0, 255)', placeHolderStyle.color);
    assertEquals('Some other placeholder hint', input.placeholder);
    assertEquals('visible', placeHolderStyle.visibility);
  });

  test('Null placeholder means empty', async () => {
    omnibox.browserOmniboxState = {
      ...initialState,
      textPieces: [],
      placeholder: null,
    };
    const input = getTextInput();
    await microtasksFinished();
    assertEquals('', input.placeholder);
  });

  test('RTL mode handling', async () => {
    omnibox.style.setProperty('direction', 'rtl');
    omnibox.browserOmniboxState = {
      ...initialState,
      textPieces: [
        {
          text: 'example.com',
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxText,
        },
        {
          text: '/articles/1/',
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxTextDimmed,
        },
      ],
      selection: null,
      textIsUrl: true,
    };
    await microtasksFinished();
    assertEquals(
        'example.com/articles/1/', omnibox.$.textContainer.textContent);
    assertEquals('example.com/articles/1/', getTextInput().value);

    const omniboxBounds = omnibox.getBoundingClientRect();
    const pieces = getTextPieces();
    assertEquals(pieces.length, 2);
    assertTrue(!!pieces[0]);
    const spanBound1 = pieces[0].getBoundingClientRect();
    assertTrue(!!pieces[1]);
    const spanBound2 = pieces[1].getBoundingClientRect();

    // If the URL is rendered as LTR, the two pieces should be right next to
    // each other. (If not, they're nested and one of the slashes ends up in
    // the wrong place).
    assertLE(Math.abs(spanBound1.right - spanBound2.x), 2);

    // And since the box should be RTL, the URL should be vaguely right aligned.
    assertGE(spanBound1.x, omniboxBounds.x + omniboxBounds.width * 0.6);
    assertGE(spanBound2.x, omniboxBounds.x + omniboxBounds.width * 0.6);
  });

  test(
      'Omnibox dir and text-align match URL state and UI direction',
      async () => {
        const input = getTextInput();
        const textContainer = omnibox.$.textContainer;
        omnibox.dir = 'rtl';

        // URLs stay forced-LTR in RTL UI locales while remaining right-aligned.
        omnibox.browserOmniboxState = {
          ...initialState,
          browserVersion: 1,
          textPieces: [{
            text: 'example.com/\u05d0/path',
            strikethrough: false,
            color: OmniboxTextColor.kOmniboxText,
          }],
          textIsUrl: true,
        };
        await microtasksFinished();
        assertEquals('ltr', input.dir);
        assertEquals('ltr', getComputedStyle(input).direction);
        assertEquals('right', getComputedStyle(input).textAlign);
        assertEquals('ltr', textContainer.dir);
        assertEquals('ltr', getComputedStyle(textContainer).direction);

        // Non-URL queries use `auto` directionality so Latin text resolves to
        // LTR instead of inheriting the RTL UI, while staying aligned to UI
        // start.
        omnibox.browserOmniboxState = {
          ...initialState,
          browserVersion: 2,
          textPieces: [{
            text: 'hello world!',
            strikethrough: false,
            color: OmniboxTextColor.kOmniboxText,
          }],
          textIsUrl: false,
        };
        await microtasksFinished();
        assertEquals('auto', input.dir);
        assertEquals('ltr', getComputedStyle(input).direction);
        assertEquals('right', getComputedStyle(input).textAlign);
        assertEquals('auto', textContainer.dir);
        assertEquals('ltr', getComputedStyle(textContainer).direction);

        // Empty input inherits the UI direction.
        omnibox.browserOmniboxState = {
          ...initialState,
          browserVersion: 3,
          textPieces: [],
          inlineAutocompletion: '',
          textIsUrl: true,
        };
        await microtasksFinished();
        assertEquals('', input.dir);
        assertEquals('rtl', getComputedStyle(input).direction);
        assertEquals('right', getComputedStyle(input).textAlign);
        assertEquals('', textContainer.dir);
        assertEquals('rtl', getComputedStyle(textContainer).direction);

        // Inline autocompletion counts as non-empty text, and LTR UI aligns
        // left.
        omnibox.dir = 'ltr';
        omnibox.browserOmniboxState = {
          ...initialState,
          browserVersion: 4,
          textPieces: [],
          inlineAutocompletion: 'example.com',
          textIsUrl: true,
        };
        await microtasksFinished();
        assertEquals('ltr', input.dir);
        assertEquals('ltr', textContainer.dir);
        assertEquals('left', getComputedStyle(input).textAlign);
      });

  test('Inline completion', async () => {
    omnibox.browserOmniboxState = {
      ...initialState,
      textPieces: [
        {
          text: 'example.com',
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxText,
        },
        {
          text: '/artic',
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxTextDimmed,
        },
      ],
      inlineAutocompletion: 'les/1/',
      selection: {start: 1, end: 2},
      textIsUrl: true,
    };
    await microtasksFinished();

    // The inline autocompletion gets rendered as selected text in the input,
    // overriding the selection field.
    assertEquals('example.com/artic', omnibox.$.textContainer.textContent);
    assertEquals('example.com/articles/1/', getTextInput().value);
    assertEquals('les/1/', getStringSelection());

    // Typing 'l' should accept one character from inline completion, and
    // send a textInput event over mojo.
    fakeKeyDown('l');
    await microtasksFinished();
    assertEquals(1, uiHandler.getCallCount('onOmniboxAction'));
    let args = uiHandler.getArgs('onOmniboxAction');
    assertTrue(!!args[0].textInput);
    const kExpectedInput1 = 'example.com/articl';
    assertEquals(kExpectedInput1, args[0].textInput.text);
    assertEquals(kExpectedInput1.length, args[0].textInput.selection.start);
    assertEquals(kExpectedInput1.length, args[0].textInput.selection.end);
    assertEquals('es/1/', args[0].textInput.inlineAutocompletion);
    // Version updated with new input.
    assertEquals(1, omnibox.omniboxViewState.uiVersion);

    // The <input> got its selection shifted, and the readonly view got updated
    // with new character.
    assertEquals('example.com/articl', omnibox.$.textContainer.textContent);
    assertEquals('example.com/articles/1/', getTextInput().value);
    assertEquals('es/1/', getStringSelection());

    // Now a mismatching one should be handled as any key press.
    // (And as it's not something the browser end cares about, it doesn't
    // get sent over mojo).
    fakeKeyDown('o');
    await microtasksFinished();
    assertEquals(1, uiHandler.getCallCount('onOmniboxAction'));

    // Since it's a fake key, the <input> doesn't actually update, so we
    // have to simulate it.
    const input = getTextInput();
    input.value = kExpectedInput1 + 'o';
    input.selectionStart = kExpectedInput1.length + 1;
    input.selectionEnd = kExpectedInput1.length + 1;
    input.dispatchEvent(new InputEvent('input'));
    await microtasksFinished();
    assertEquals(2, uiHandler.getCallCount('onOmniboxAction'));
    args = uiHandler.getArgs('onOmniboxAction');
    assertTrue(!!args[1].textInput);
    assertEquals(kExpectedInput1 + 'o', args[1].textInput.text);
    assertEquals(kExpectedInput1.length + 1, args[1].textInput.selection.start);
    assertEquals(kExpectedInput1.length + 1, args[1].textInput.selection.end);
    assertEquals('', args[1].textInput.inlineAutocompletion);
    assertEquals('example.com/articlo', omnibox.$.textContainer.textContent);
    assertEquals('example.com/articlo', getTextInput().value);
    assertEquals('', getStringSelection());
    // Likewise version updated on the non-inline character path.
    assertEquals(2, omnibox.omniboxViewState.uiVersion);
  });

  test('Render inline completion w/IME active', async () => {
    getTextInput().dispatchEvent(new CompositionEvent('compositionstart'));
    omnibox.browserOmniboxState = {
      ...initialState,
      textPieces: [
        {
          text: 'example.com',
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxText,
        },
        {
          text: '/artic',
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxTextDimmed,
        },
      ],
      inlineAutocompletion: 'les/1/',
      selection: {start: 17, end: 17},
      textIsUrl: true,
    };
    await microtasksFinished();

    // Since IME is active, inline autocomplete gets rendered separately...
    assertEquals('example.com/artic', omnibox.$.textContainer.textContent);
    assertEquals('example.com/artic', getTextInput().value);
    assertEquals('', getStringSelection());

    assertEquals('les/1/', omnibox.$.inlineAutocomplete.textContent);
    // And it should be visible.
    let style = omnibox.$.inlineAutocomplete.computedStyleMap();
    assertEquals('visible', style.get('visibility')?.toString());

    getTextInput().dispatchEvent(new CompositionEvent('compositionend'));
    await microtasksFinished();

    // Ending composition immediately transitions inline autocompletion from the
    // standalone span to selected text in the input.
    assertEquals('example.com/articles/1/', getTextInput().value);
    assertEquals('les/1/', getStringSelection());
    style = omnibox.$.inlineAutocomplete.computedStyleMap();
    assertEquals('hidden', style.get('visibility')?.toString());

    // Now try with IME uninvolved.
    omnibox.browserOmniboxState = {
      ...initialState,
      textPieces: [
        {
          text: 'example.com',
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxText,
        },
        {
          text: '/articl',
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxTextDimmed,
        },
      ],
      inlineAutocompletion: 'es/1/',
      selection: {start: 18, end: 18},
      textIsUrl: true,
    };
    await microtasksFinished();

    // Now this should show up as selection
    assertEquals('example.com/articl', omnibox.$.textContainer.textContent);
    assertEquals('example.com/articles/1/', getTextInput().value);
    assertEquals('es/1/', getStringSelection());

    // The separate inline autocomplete label should be hidden
    // (but still set, for positioning).
    assertEquals('es/1/', omnibox.$.inlineAutocomplete.textContent);
    style = omnibox.$.inlineAutocomplete.computedStyleMap();
    assertEquals('hidden', style.get('visibility')?.toString());
  });

  test('IME composition deflicker', async () => {
    // 1. Set up initial state with some text and completion.
    omnibox.browserOmniboxState = {
      ...initialState,
      textPieces: [
        {
          text: 'example.com/artic',
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxText,
        },
      ],
      inlineAutocompletion: 'les/1/',
      additionalText: ' - Wikipedia',
      selection: {start: 17, end: 17},
      uiVersion: 1,
      browserVersion: 1,
    };
    await microtasksFinished();

    assertEquals(' - Wikipedia', omnibox.$.additionalText.textContent);

    // Start composition.
    omnibox.isComposing = true;

    // Set the input value to match.
    getTextInput().value = 'example.com/artic';

    // 2. Simulate user typing next character of completion via IME.
    // The IME updates the input value to 'example.com/articl'.
    getTextInput().value = 'example.com/articl';

    // Trigger the input event.
    getTextInput().dispatchEvent(new InputEvent('input'));

    // 3. Verify that the inline autocompletion was NOT cleared,
    // but instead sliced to 'es/1/'.
    assertEquals('es/1/', omnibox.omniboxViewState.inlineAutocompletion);
    // Verify additional text is preserved.
    assertEquals(' - Wikipedia', omnibox.omniboxViewState.additionalText);
    assertEquals(' - Wikipedia', omnibox.$.additionalText.textContent);

    // 4. Verify that we sent the updated input to the browser.
    assertEquals(1, uiHandler.getCallCount('onOmniboxAction'));
    const args = uiHandler.getArgs('onOmniboxAction');
    assertTrue(!!args[0].textInput);
    assertEquals('example.com/articl', args[0].textInput.text);
    assertEquals('es/1/', args[0].textInput.inlineAutocompletion);
    // Version should be incremented.
    assertEquals(2, omnibox.omniboxViewState.uiVersion);
  });

  test('Additional text', async () => {
    omnibox.browserOmniboxState = {
      ...initialState,
      textPieces: [
        {
          text: 'popula',
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxText,
        },
      ],
      inlineAutocompletion: 'r page',
      additionalText: ' - uk.wikipedia.org',
      selection: {start: 0, end: 0},
      textIsUrl: true,
    };
    await microtasksFinished();

    // Inline autocompletion rendered as selection.
    assertEquals('popula', omnibox.$.textContainer.textContent);
    assertEquals('popular page', getTextInput().value);
    assertEquals('r page', getStringSelection());
    // And there is also a hidden box for inline completion (with the visible
    // portion of the completion coming from the <input>), and a visible
    // one for additional text.
    assertEquals('r page', omnibox.$.inlineAutocomplete.textContent);
    assertEquals(' - uk.wikipedia.org', omnibox.$.additionalText.textContent);

    const inlineAutocompleteStyle =
        omnibox.$.inlineAutocomplete.computedStyleMap();
    assertEquals(
        'hidden', inlineAutocompleteStyle.get('visibility')?.toString());

    // Check that our 3 boxes are all lined up. This really wants to check
    // against what's inside the <input>, but that doesn't seem possible.
    assertLinedUp(omnibox.$.textContainer, omnibox.$.inlineAutocomplete);
    assertLinedUp(omnibox.$.inlineAutocomplete, omnibox.$.additionalText);

    const right1 = omnibox.$.additionalText.getBoundingClientRect().right;

    // Advance completion and make sure stuff is still reasonable.
    fakeKeyDown('r');
    await microtasksFinished();
    assertEquals('popular', omnibox.$.textContainer.textContent);
    assertEquals('popular page', getTextInput().value);
    assertEquals(' page', getStringSelection());
    assertEquals(' page', omnibox.$.inlineAutocomplete.textContent);
    assertEquals(' - uk.wikipedia.org', omnibox.$.additionalText.textContent);
    assertLinedUp(omnibox.$.textContainer, omnibox.$.inlineAutocomplete);
    assertLinedUp(omnibox.$.inlineAutocomplete, omnibox.$.additionalText);
    const right2 = omnibox.$.additionalText.getBoundingClientRect().right;

    // And the space.
    fakeKeyDown(' ');
    await microtasksFinished();
    assertEquals('popular ', omnibox.$.textContainer.textContent);
    assertEquals('popular page', getTextInput().value);
    assertEquals('page', getStringSelection());
    assertEquals('page', omnibox.$.inlineAutocomplete.textContent);
    assertEquals(' - uk.wikipedia.org', omnibox.$.additionalText.textContent);
    assertLinedUp(omnibox.$.textContainer, omnibox.$.inlineAutocomplete);
    assertLinedUp(omnibox.$.inlineAutocomplete, omnibox.$.additionalText);
    const right3 = omnibox.$.additionalText.getBoundingClientRect().right;

    // If we didn't screw up the whitespace, the right edge of the box
    // should be basically the same. (It seemed exactly the same when
    // writing this test).
    assertLE(Math.abs(right1 - right2), 0.1);
    assertLE(Math.abs(right2 - right3), 0.1);
  });

  test('Clear additional text on delete', async () => {
    omnibox.browserOmniboxState = {
      ...initialState,
      textPieces: [
        {
          text: 'popula',
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxText,
        },
      ],
      inlineAutocompletion: 'r page',
      additionalText: ' - uk.wikipedia.org',
    };
    await microtasksFinished();

    assertEquals(' - uk.wikipedia.org', omnibox.$.additionalText.textContent);

    // Simulate user pressing backspace, which deletes the selection.
    // The input value becomes "popula".
    getTextInput().value = 'popula';
    getTextInput().dispatchEvent(
        new Event('input', {bubbles: true, composed: true}));

    await microtasksFinished();

    // Verify that additional text is cleared locally.
    assertEquals('', omnibox.omniboxViewState.additionalText);
    assertEquals('', omnibox.$.additionalText.textContent);
  });

  test('Inline completion race vs. browser handling', async () => {
    omnibox.browserOmniboxState = {
      ...initialState,
      textPieces: [
        {
          text: 'example.com',
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxText,
        },
        {
          text: '/artic',
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxTextDimmed,
        },
      ],
      inlineAutocompletion: 'les/1/',
      selection: {start: 1, end: 2},
      textIsUrl: true,
    };
    await microtasksFinished();

    // The inline autocompletion gets rendered as selected text in the input,
    // overriding the selection field.
    assertEquals('example.com/artic', omnibox.$.textContainer.textContent);
    assertEquals('example.com/articles/1/', getTextInput().value);
    assertEquals('les/1/', getStringSelection());

    // Typing 'l' should accept one character from inline completion, and
    // send a textInput event over mojo.
    fakeKeyDown('l');
    await microtasksFinished();
    assertEquals(1, uiHandler.getCallCount('onOmniboxAction'));
    {
      const lastArgs = uiHandler.getArgs('onOmniboxAction').at(-1);
      assertTrue(!!lastArgs.textInput);
      const kExpectedInput1 = 'example.com/articl';
      assertEquals(kExpectedInput1, lastArgs.textInput.text);
      assertEquals(kExpectedInput1.length, lastArgs.textInput.selection.start);
      assertEquals(kExpectedInput1.length, lastArgs.textInput.selection.end);
      assertEquals(0, lastArgs.textInput.browserVersion);
      assertEquals(1, lastArgs.textInput.uiVersion);
      assertEquals('es/1/', lastArgs.textInput.inlineAutocompletion);

      // And input is updated appropriately.
      assertEquals('example.com/articl', omnibox.$.textContainer.textContent);
      assertEquals('example.com/articles/1/', getTextInput().value);
      assertEquals('es/1/', getStringSelection());
    }

    // Similarly simulate 'e'.
    fakeKeyDown('e');
    await microtasksFinished();
    assertEquals(2, uiHandler.getCallCount('onOmniboxAction'));
    {
      const lastArgs = uiHandler.getArgs('onOmniboxAction').at(-1);
      assertTrue(!!lastArgs.textInput);
      const kExpectedInput2 = 'example.com/article';
      assertEquals(kExpectedInput2, lastArgs.textInput.text);
      assertEquals(kExpectedInput2.length, lastArgs.textInput.selection.start);
      assertEquals(kExpectedInput2.length, lastArgs.textInput.selection.end);
      assertEquals(0, lastArgs.textInput.browserVersion);
      assertEquals(2, lastArgs.textInput.uiVersion);
      assertEquals('s/1/', lastArgs.textInput.inlineAutocompletion);
      assertEquals('example.com/article', omnibox.$.textContainer.textContent);
      assertEquals('example.com/articles/1/', getTextInput().value);
      assertEquals('s/1/', getStringSelection());
    }

    // Now an update comes from the browser that's after the 'l'. It should
    // get ignored.
    omnibox.browserOmniboxState = {
      ...initialState,
      browserVersion: 0,
      uiVersion: 1,
      textPieces: [
        {
          text: 'example.com',
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxText,
        },
        {
          text: '/articl',
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxTextDimmed,
        },
      ],
      inlineAutocompletion: 'es/1/',
      selection: {start: 1, end: 2},
      textIsUrl: true,
    };
    await microtasksFinished();

    assertEquals('example.com/article', omnibox.$.textContainer.textContent);
    assertEquals('example.com/articles/1/', getTextInput().value);
    assertEquals('s/1/', getStringSelection());

    // If something totally different gets loaded, however, it should get
    // honored due to bumped browserVersion.
    omnibox.browserOmniboxState = {
      ...initialState,
      browserVersion: 1,
      uiVersion: 0,
      textPieces: [
        {
          text: 'example.org',
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxText,
        },
        {
          text: '/ess',
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxTextDimmed,
        },
      ],
      inlineAutocompletion: 'ay',
      selection: {start: 1, end: 2},
      textIsUrl: true,
    };
    await microtasksFinished();

    assertEquals('example.org/ess', omnibox.$.textContainer.textContent);
    assertEquals('example.org/essay', getTextInput().value);
    assertEquals('ay', getStringSelection());

    // Similate a. This should advance completion and send updates with
    // new browserVersion numbers.
    fakeKeyDown('a');
    await microtasksFinished();
    assertEquals(3, uiHandler.getCallCount('onOmniboxAction'));
    {
      const lastArgs = uiHandler.getArgs('onOmniboxAction').at(-1);
      assertTrue(!!lastArgs.textInput);
      const kExpectedInput3 = 'example.org/essa';
      assertEquals(kExpectedInput3, lastArgs.textInput.text);
      assertEquals(kExpectedInput3.length, lastArgs.textInput.selection.start);
      assertEquals(kExpectedInput3.length, lastArgs.textInput.selection.end);
      assertEquals(1, lastArgs.textInput.browserVersion);
      assertEquals(1, lastArgs.textInput.uiVersion);
      assertEquals('y', lastArgs.textInput.inlineAutocompletion);
      assertEquals('example.org/essa', omnibox.$.textContainer.textContent);
      assertEquals('example.org/essay', getTextInput().value);
      assertEquals('y', getStringSelection());
    }
  });

  // A matching-uiVersion browser update arriving before selectionchange must
  // neither clobber the input's unsynced caret nor record it as already
  // synced, so the subsequent selectionchange still forwards it to the browser.
  test(
      'Disregarding browser selection when ui-controlled properly',
      async () => {
        const input = getTextInput();
        input.focus();
        const initialSelectionChange =
            eventToPromise('selectionchange', document);
        omnibox.browserOmniboxState = {
          ...initialState,
          textPieces: [
            {
              text: 'www.example.',
              strikethrough: false,
              color: OmniboxTextColor.kOmniboxText,
            },
          ],
          selection: {start: 0, end: 3},
          textIsUrl: true,
        };
        await omnibox.updateComplete;
        await initialSelectionChange;

        // Pretend we typed in ftp
        const typingSelectionChange =
            eventToPromise('selectionchange', document);
        input.value = 'ftp.example.';
        input.dispatchEvent(new InputEvent('input'));
        await typingSelectionChange;
        assertEquals(1, omnibox.omniboxViewState.uiVersion);

        uiHandler.reset();

        // and that we changed the caret on mouse down or arrow, etc., which
        // didn't get synced yet before the browser update runs Lit's microtask.
        const caretSelectionChange =
            eventToPromise('selectionchange', document);
        input.setSelectionRange(4, 4);

        // Browser sends out-of-dated selection for some reason.
        omnibox.browserOmniboxState = {
          ...initialState,
          textPieces: [
            {
              text: 'ftp.example.',
              strikethrough: false,
              color: OmniboxTextColor.kOmniboxText,
            },
          ],
          selection: {start: 3, end: 3},
          textIsUrl: true,
          uiVersion: 1,
          userInputInProgress: true,
        };
        await omnibox.updateComplete;

        // input's selection isn't restored to wrong value, and selectionchange
        // hasn't fired yet.
        assertEquals(4, input.selectionStart);
        assertEquals(4, input.selectionEnd);
        assertEquals(0, uiHandler.getCallCount('onOmniboxAction'));

        // Once selectionchange fires, the local caret move is still sent.
        await caretSelectionChange;
        assertEquals(1, uiHandler.getCallCount('onOmniboxAction'));
        const args = uiHandler.getArgs('onOmniboxAction');
        assertTrue(!!args[0].textInput);
        assertEquals('ftp.example.', args[0].textInput.text);
        assertFalse(args[0].textInput.unelision);
        assertEquals(4, args[0].textInput.selection.start);
        assertEquals(4, args[0].textInput.selection.end);
        assertEquals(2, args[0].textInput.uiVersion);
      });

  // Mouse drag-selection sends the updated range via sendInputToBrowser() and
  // updates the tracked synced selection, so selectionchange does not resend it
  // and a later move back to the pre-drag caret is still forwarded.
  test(
      'Mouse selection updates synced selection across matching browser echo',
      async () => {
        const baseState = {
          ...initialState,
          textPieces: [
            {
              text: 'hello',
              strikethrough: false,
              color: OmniboxTextColor.kOmniboxText,
            },
          ],
          formattedFullUrl: 'hello',
          selection: {start: 5, end: 5},
        };
        const input = getTextInput();
        input.focus();
        const initialSelectionChange =
            eventToPromise('selectionchange', document);
        omnibox.browserOmniboxState = baseState;
        await omnibox.updateComplete;
        await initialSelectionChange;

        uiHandler.reset();

        // Drag-select (2, 5) so mouseup sends it without select-all/unelision.
        const dragSelectionChange = eventToPromise('selectionchange', document);
        fakeLeftMouseDown();
        input.dispatchEvent(new MouseEvent('mousemove', {clientX: 10}));
        input.setSelectionRange(2, 5);
        fakeLeftMouseUp();

        omnibox.browserOmniboxState = {
          ...baseState,
          selection: {start: 2, end: 5},
          uiVersion: 1,
        };
        await omnibox.updateComplete;
        await dragSelectionChange;

        // Only pointerdown, mouseup textInput, and pointerup should be sent;
        // selectionchange must not send a duplicate textInput.
        assertEquals(3, uiHandler.getCallCount('onOmniboxAction'));
        const dragArgs = uiHandler.getArgs('onOmniboxAction');
        assertTrue(!!dragArgs[1].textInput);
        assertEquals(2, dragArgs[1].textInput.selection.start);
        assertEquals(5, dragArgs[1].textInput.selection.end);

        // Moving the caret back to the pre-drag position (5, 5) must still be
        // detected and sent.
        uiHandler.reset();
        const moveBackSelectionChange =
            eventToPromise('selectionchange', document);
        input.setSelectionRange(5, 5);
        await moveBackSelectionChange;

        assertEquals(1, uiHandler.getCallCount('onOmniboxAction'));
        const moveBackArgs = uiHandler.getArgs('onOmniboxAction');
        assertTrue(!!moveBackArgs[0].textInput);
        assertEquals(5, moveBackArgs[0].textInput.selection.start);
        assertEquals(5, moveBackArgs[0].textInput.selection.end);
        assertEquals(2, moveBackArgs[0].textInput.uiVersion);
      });

  test('Unelision on home', async () => {
    omnibox.browserOmniboxState = {
      ...initialState,
      textPieces: [
        {
          text: 'example.com',
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxText,
        },
        {
          text: '/article',
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxTextDimmed,
        },
      ],
      inlineAutocompletion: '',
      formattedFullUrl: 'https://example.com/article',
      selection: {start: 1, end: 1},
      textIsUrl: true,
    };
    await microtasksFinished();

    const input = getTextInput();

    assertEquals('example.com/article', input.value);
    // The state set the caret to 1 so we can see home moving the caret.
    assertEquals(1, input.selectionStart!);
    assertEquals(1, input.selectionEnd!);

    // Pressing home moves caret and unelides (both versions).
    fakeKeyDown('Home');
    await microtasksFinished();
    assertEquals('https://example.com/article', input.value);
    assertEquals(
        'https://example.com/article', omnibox.$.textContainer.textContent);
    assertEquals(0, input.selectionStart!);
    assertEquals(0, input.selectionEnd!);
    // It also updated the ui-side version #, since text changed.
    assertEquals(1, omnibox.omniboxViewState.uiVersion);

    // ... Home unelides even if all is selected.
    const testShortUrl = 'example.com';
    omnibox.browserOmniboxState = {
      ...initialState,
      textPieces: [
        {
          text: testShortUrl,
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxText,
        },
      ],
      inlineAutocompletion: '',
      formattedFullUrl: 'https://example.com',
      selection: {start: 0, end: testShortUrl.length},
      textIsUrl: true,
      browserVersion: 1,
    };
    await microtasksFinished();
    assertEquals(testShortUrl, input.value);
    assertEquals(0, input.selectionStart!);
    assertEquals(testShortUrl.length, input.selectionEnd!);
    fakeKeyDown('Home');
    await microtasksFinished();
    assertEquals('https://example.com', input.value);
    assertEquals('https://example.com', omnibox.$.textContainer.textContent);
    assertEquals(0, input.selectionStart!);
    assertEquals(0, input.selectionEnd!);
    assertEquals(1, omnibox.omniboxViewState.uiVersion);

    // Now test shift-home (forward selection dir).
    omnibox.browserOmniboxState = {
      ...initialState,
      textPieces: [
        {
          text: testShortUrl,
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxText,
        },
      ],
      inlineAutocompletion: '',
      formattedFullUrl: 'https://example.com',
      selection: {start: 1, end: 3},
      textIsUrl: true,
      browserVersion: 2,
    };
    await microtasksFinished();
    assertEquals(1, input.selectionStart);
    assertEquals(3, input.selectionEnd);
    assertEquals('forward', input.selectionDirection);

    fakeKeyDown('Home', /*shiftDown=*/ true);
    await microtasksFinished();
    assertEquals('https://e', getStringSelection());
    assertEquals(1, omnibox.omniboxViewState.uiVersion);

    // Now test shift-home (backward selection dir).
    omnibox.browserOmniboxState = {
      ...initialState,
      textPieces: [
        {
          text: testShortUrl,
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxText,
        },
      ],
      inlineAutocompletion: '',
      formattedFullUrl: 'https://example.com',
      selection: {start: 3, end: 1},
      textIsUrl: true,
      browserVersion: 3,
    };
    await microtasksFinished();
    assertEquals(1, input.selectionStart);
    assertEquals(3, input.selectionEnd);
    assertEquals('backward', input.selectionDirection);

    fakeKeyDown('Home', /*shiftDown=*/ true);
    await microtasksFinished();
    assertEquals('https://exa', getStringSelection());
    assertEquals(1, omnibox.omniboxViewState.uiVersion);
  });

  test('Unelision on mouse release', async () => {
    omnibox.browserOmniboxState = {
      ...initialState,
      textPieces: [
        {
          text: 'example.com',
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxText,
        },
      ],
      inlineAutocompletion: '',
      formattedFullUrl: 'https://example.com',
      selection: {start: 0, end: 0},
      textIsUrl: true,
    };
    await microtasksFinished();
    const input = getTextInput();
    assertEquals('example.com', input.value);
    assertEquals('example.com', omnibox.$.textContainer.textContent);
    assertEquals('', getStringSelection());

    // Just clicking should not unelide, but should select all.
    fakeLeftMouseDown();
    fakeLeftMouseUp();
    await microtasksFinished();
    assertEquals('example.com', input.value);
    assertEquals('example.com', omnibox.$.textContainer.textContent);
    assertEquals('example.com', getStringSelection());
    assertEquals(1, omnibox.omniboxViewState.uiVersion);

    // Reset the omnibox in between subtests.
    omnibox.browserOmniboxState = {
      ...omnibox.browserOmniboxState,
      browserVersion: 1,
    };
    await microtasksFinished();
    assertEquals('example.com', input.value);
    assertEquals('example.com', omnibox.$.textContainer.textContent);
    assertEquals('', getStringSelection());

    // Simulate drag-select. (We currently don't handle it properly with real
    // events, but this at least exercises the relevant code for updating
    // selection). To get this to happen and not hit the select-all path
    // we can act as if the middle button is down continuously.
    // Here, 5 = middle + left, 4 = middle.
    fakeLeftMouseDown(/*buttons=*/ 5);
    input.setSelectionRange(1, 5, 'forward');
    fakeLeftMouseUp(/*buttons=*/ 4);
    await microtasksFinished();
    assertEquals('https://example.com', input.value);
    assertEquals('https://example.com', omnibox.$.textContainer.textContent);
    // 2 due to user selection + unelide both changing it.
    assertEquals(2, omnibox.omniboxViewState.uiVersion);
    // Selection value is preserved if it's in the middle.
    assertEquals('xamp', getStringSelection());
    assertEquals('forward', input.selectionDirection);

    // Reset the omnibox in between subtests.
    omnibox.browserOmniboxState = {
      ...omnibox.browserOmniboxState,
      browserVersion: 2,
    };
    await microtasksFinished();

    // Drag-select to beginning. Should also include https:// in the selection
    // after unelision, and preserve the direction.
    fakeLeftMouseDown(/*buttons=*/ 5);
    input.setSelectionRange(0, 5, 'backward');
    fakeLeftMouseUp(/*buttons=*/ 4);
    await microtasksFinished();
    assertEquals('https://example.com', input.value);
    assertEquals('https://example.com', omnibox.$.textContainer.textContent);
    // Selection value is preserved if it's in the middle.
    assertEquals('https://examp', getStringSelection());
    assertEquals('backward', input.selectionDirection);
    // 2 due to user selection + unelide both changing it.
    assertEquals(2, omnibox.omniboxViewState.uiVersion);
  });

  test('Unelision of intranet domains', async () => {
    omnibox.browserOmniboxState = {
      ...initialState,
      textPieces: [
        {
          text: 'example/',
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxText,
        },
      ],
      inlineAutocompletion: '',
      formattedFullUrl: 'https://example',
      selection: {start: 0, end: 0},
      textIsUrl: true,
    };
    await microtasksFinished();
    const input = getTextInput();
    assertEquals('example/', input.value);
    assertEquals('example/', omnibox.$.textContainer.textContent);

    // Simulate drag-select.
    fakeLeftMouseDown(/*buttons=*/ 5);
    input.setSelectionRange(1, 5);
    fakeLeftMouseUp(/*buttons=*/ 4);
    await microtasksFinished();
    assertEquals('https://example', input.value);
    assertEquals('https://example', omnibox.$.textContainer.textContent);
    // Selection value is preserved if it's in the middle.
    assertEquals('xamp', getStringSelection());
  });

  test('Unelision of https://https', async () => {
    omnibox.browserOmniboxState = {
      ...initialState,
      textPieces: [
        {
          text: 'https',
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxText,
        },
      ],
      inlineAutocompletion: '',
      formattedFullUrl: 'https://https',
      selection: {start: 0, end: 0},
      textIsUrl: true,
    };
    await microtasksFinished();
    const input = getTextInput();
    assertEquals('https', input.value);
    assertEquals('https', omnibox.$.textContainer.textContent);

    // Simulate drag-select.
    fakeLeftMouseDown(/*buttons=*/ 5);
    input.setSelectionRange(1, 5);
    fakeLeftMouseUp(/*buttons=*/ 4);
    await microtasksFinished();
    assertEquals('https://https', input.value);
    assertEquals('https://https', omnibox.$.textContainer.textContent);
    // Selection value is preserved if it's in the middle.
    assertEquals('ttps', getStringSelection());
    // And it's selecting the second copy, not the first one.
    assertEquals(9, input.selectionStart);
    assertEquals(13, input.selectionEnd);

    // Reset, and repeat with trailing /
    omnibox.browserOmniboxState = {
      ...initialState,
      textPieces: [
        {
          text: 'https/',
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxText,
        },
      ],
      inlineAutocompletion: '',
      formattedFullUrl: 'https://https',
      selection: {start: 0, end: 0},
      textIsUrl: true,
      browserVersion: 1,
    };
    await microtasksFinished();
    assertEquals('https/', input.value);
    assertEquals('https/', omnibox.$.textContainer.textContent);

    // Simulate drag-select, including the trailing /
    fakeLeftMouseDown(/*buttons=*/ 5);
    input.setSelectionRange(1, 6);
    fakeLeftMouseUp(/*buttons=*/ 4);
    await microtasksFinished();
    assertEquals('https://https', input.value);
    assertEquals('https://https', omnibox.$.textContainer.textContent);
    // Selection value is preserved (sans the trailing /).
    assertEquals('ttps', getStringSelection());
    // And it's selecting the second copy, not the first one.
    assertEquals(9, input.selectionStart);
    assertEquals(13, input.selectionEnd);
  });

  test('Do not unelide temporary text', async () => {
    omnibox.browserOmniboxState = {
      ...initialState,
      textPieces: [
        {
          text: 'suggestion',
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxText,
        },
      ],
      inlineAutocompletion: '',
      formattedFullUrl: '',
      selection: {start: 10, end: 10},
      textIsUrl: false,
      hasTemporaryText: true,
    };
    await microtasksFinished();

    // Simulate user pressing left button. The fake left key press won't
    // actually update the selection, but the key up will make us check it w/o
    // needing focus.
    const input = getTextInput();
    fakeKeyDown('ArrowLeft');
    input.setSelectionRange(9, 9);
    input.dispatchEvent(new KeyboardEvent('keyup', {key: 'ArrowLeft'}));
    await microtasksFinished();

    // This should send a selection input update, which is not an unelision.
    assertEquals(1, uiHandler.getCallCount('onOmniboxAction'));
    const args = uiHandler.getArgs('onOmniboxAction');
    assertTrue(!!args[0].textInput);
    assertEquals('suggestion', args[0].textInput.text);
    assertEquals(9, args[0].textInput.selection.start);
    assertEquals(9, args[0].textInput.selection.end);
    assertFalse(args[0].textInput.unelision);
  });

  test('Single touch tap selects all and triggers zero-suggest', async () => {
    uiHandler.reset();
    omnibox.browserOmniboxState = {
      ...initialState,
      textPieces: [
        {
          text: 'example.com',
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxText,
        },
      ],
      selection: {start: 0, end: 0},
    };
    await microtasksFinished();
    const input = getTextInput();
    assertEquals('example.com', input.value);
    assertEquals('', getStringSelection());

    fakePointerDown(/*pointerId=*/ 1, 'touch');
    fakePointerUp(/*pointerId=*/ 1, 'touch');
    await microtasksFinished();

    assertEquals('example.com', getStringSelection());
    assertEquals(3, uiHandler.getCallCount('onOmniboxAction'));
    const lastArgs = uiHandler.getArgs('onOmniboxAction').at(-1);
    assertTrue(!!lastArgs.pointer);
    assertEquals(false, lastArgs.pointer.isPointerDown);
    assertEquals(true, lastArgs.pointer.startZeroSuggest);
  });

  test('Single pen tap selects all and triggers zero-suggest', async () => {
    uiHandler.reset();
    omnibox.browserOmniboxState = {
      ...initialState,
      textPieces: [
        {
          text: 'example.com',
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxText,
        },
      ],
      selection: {start: 0, end: 0},
    };
    await microtasksFinished();
    const input = getTextInput();
    assertEquals('example.com', input.value);
    assertEquals('', getStringSelection());

    fakePointerDown(/*pointerId=*/ 1, 'pen');
    fakePointerUp(/*pointerId=*/ 1, 'pen');
    await microtasksFinished();

    assertEquals('example.com', getStringSelection());
    assertEquals(3, uiHandler.getCallCount('onOmniboxAction'));
    const lastArgs = uiHandler.getArgs('onOmniboxAction').at(-1);
    assertTrue(!!lastArgs.pointer);
    assertEquals(false, lastArgs.pointer.isPointerDown);
    assertEquals(true, lastArgs.pointer.startZeroSuggest);
  });

  test('Multi-finger touch sequence cancels automatic select-all', async () => {
    uiHandler.reset();
    omnibox.browserOmniboxState = {
      ...initialState,
      textPieces: [
        {
          text: 'example.com',
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxText,
        },
      ],
      selection: {start: 0, end: 0},
    };
    await microtasksFinished();

    // First finger touches down.
    fakePointerDown(/*pointerId=*/ 1, 'touch');
    // Second finger touches down (multi-finger pinch/tap gesture).
    fakePointerDown(/*pointerId=*/ 2, 'touch');

    // First finger lifts.
    fakePointerUp(/*pointerId=*/ 1, 'touch');
    await microtasksFinished();
    // Second finger remains on screen, so select-all should not happen yet.
    assertEquals('', getStringSelection());

    // Second finger lifts.
    fakePointerUp(/*pointerId=*/ 2, 'touch');
    await microtasksFinished();

    // Multi-finger sequence must not trigger automatic select-all.
    assertEquals('', getStringSelection());
    const lastArgs = uiHandler.getArgs('onOmniboxAction').at(-1);
    assertTrue(!!lastArgs.pointer);
    assertEquals(false, lastArgs.pointer.startZeroSuggest);
  });

  test('Pointercancel fallback cancels touch selection', async () => {
    uiHandler.reset();
    omnibox.browserOmniboxState = {
      ...initialState,
      textPieces: [
        {
          text: 'example.com',
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxText,
        },
      ],
      selection: {start: 0, end: 0},
    };
    await microtasksFinished();

    fakePointerDown(/*pointerId=*/ 1, 'touch');
    // System cancels pointer (e.g. gesture scroll or pinch takeover).
    fakePointerCancel(/*pointerId=*/ 1, 'touch');
    fakePointerUp(/*pointerId=*/ 1, 'touch');
    await microtasksFinished();

    // Select-all should be cancelled by pointercancel fallback.
    assertEquals('', getStringSelection());
  });

  test(
      'Pasting text/plain sanitizes javascript schema and newlines',
      async () => {
        const input = getTextInput();
        input.focus();

        const clipboardData = new DataTransfer();
        clipboardData.setData(
            'text/plain', '  javascript:javascript:alert(1)\r\nhello world\n');
        const pasteEvent = new ClipboardEvent('paste', {
          clipboardData,
          bubbles: true,
          cancelable: true,
        });

        input.dispatchEvent(pasteEvent);
        await microtasksFinished();

        assertTrue(pasteEvent.defaultPrevented);
        assertEquals('alert(1) hello world', input.value);
      });

  test(
      'Pasting text/uri-list fallback sanitizes javascript schema',
      async () => {
        const input = getTextInput();
        input.focus();

        const clipboardData = new DataTransfer();
        clipboardData.setData('text/uri-list', 'javascript:alert(1)');
        const pasteEvent = new ClipboardEvent('paste', {
          clipboardData,
          bubbles: true,
          cancelable: true,
        });

        input.dispatchEvent(pasteEvent);
        await microtasksFinished();

        assertTrue(pasteEvent.defaultPrevented);
        assertEquals('alert(1)', input.value);
      });

  test('Clear input', async () => {
    getTextInput().focus();
    getTextInput().dispatchEvent(new Event('focus'));
    getTextInput().value = 'test input';
    getTextInput().dispatchEvent(new Event('input'));
    await microtasksFinished();

    uiHandler.reset();
    omnibox.clearInput();
    await microtasksFinished();

    assertEquals('', getTextInput().value);
    assertEquals('', omnibox.$.textContainer.textContent);
    assertEquals(1, uiHandler.getCallCount('onOmniboxAction'));
    const args = uiHandler.getArgs('onOmniboxAction');
    assertTrue(!!args[0].textInput);
    assertEquals('', args[0].textInput.text);
    assertEquals(omnibox.$.textInput, omnibox.shadowRoot.activeElement);
  });

  test(
      'Arrow and Page keys with modifiers do not forward or preventDefault',
      async () => {
        uiHandler.reset();
        const input = getTextInput();
        const arrowModifiersList = [
          {ctrlKey: true},
          {altKey: true},
          {modifierAltGraph: true},
          {shiftKey: true},
          {metaKey: true},
          {metaKey: true, altKey: true},
        ];

        for (const key of ['ArrowUp', 'ArrowDown']) {
          for (const modifiers of arrowModifiersList) {
            const ev = new KeyboardEvent('keydown', {
              key,
              cancelable: true,
              ...modifiers,
            });
            input.dispatchEvent(ev);
            await microtasksFinished();
            assertFalse(ev.defaultPrevented);
            assertEquals(0, uiHandler.getCallCount('onOmniboxAction'));
          }
        }

        const pageModifiersList = [
          {ctrlKey: true},
          {altKey: true},
          {modifierAltGraph: true},
          {shiftKey: true},
        ];

        for (const key of ['PageUp', 'PageDown']) {
          for (const modifiers of pageModifiersList) {
            const ev = new KeyboardEvent('keydown', {
              key,
              cancelable: true,
              ...modifiers,
            });
            input.dispatchEvent(ev);
            await microtasksFinished();
            assertFalse(ev.defaultPrevented);
            assertEquals(0, uiHandler.getCallCount('onOmniboxAction'));
          }
        }

        // Plain keys without modifiers should preventDefault and forward.
        for (const key of ['ArrowUp', 'ArrowDown', 'PageUp', 'PageDown']) {
          uiHandler.reset();
          const ev = new KeyboardEvent('keydown', {
            key,
            cancelable: true,
          });
          input.dispatchEvent(ev);
          await microtasksFinished();
          assertTrue(ev.defaultPrevented);
          assertEquals(1, uiHandler.getCallCount('onOmniboxAction'));
          const lastArgs = uiHandler.getArgs('onOmniboxAction').at(-1);
          assertTrue(!!lastArgs.key);
          assertEquals(key, lastArgs.key.key);
        }
      });

  // https://crbug.com/565552101: Keys used by the IME during composition (e.g.
  // Enter to commit raw Pinyin text) must not be forwarded to the browser.
  test('Keys during IME composition are not forwarded', async () => {
    const input = getTextInput();
    for (const key
             of ['Enter', 'Escape', 'ArrowUp', 'ArrowDown', ' ', 'Backspace',
                 'Tab', 'PageUp', 'PageDown']) {
      uiHandler.reset();
      input.dispatchEvent(new KeyboardEvent('keydown', {
        key,
        cancelable: true,
        isComposing: true,
      }));
      await microtasksFinished();
      assertEquals(0, uiHandler.getCallCount('onOmniboxAction'), key);
    }

    // Enter outside of composition is forwarded.
    uiHandler.reset();
    input.dispatchEvent(new KeyboardEvent('keydown', {
      key: 'Enter',
      cancelable: true,
    }));
    await microtasksFinished();
    assertEquals(1, uiHandler.getCallCount('onOmniboxAction'));
    const lastArgs = uiHandler.getArgs('onOmniboxAction').at(-1);
    assertTrue(!!lastArgs.key);
    assertEquals('Enter', lastArgs.key.key);
  });

  test('Dragging plain text allows copy and move', async () => {
    const input = getTextInput();
    input.focus();
    input.value = 'hello world';
    input.setSelectionRange(0, input.value.length);
    omnibox.adjustedCopyResult = {
      adjustedText: 'hello world',
      adjustedUrl: null,
      pageTitle: null,
    };
    await microtasksFinished();

    // Blink ignores writes to `effectAllowed` on a DataTransfer created with
    // `new DataTransfer()`, since it is not tied to a drag; it always reads
    // back 'none'. Use a fake instead, so that the test can check the
    // `effectAllowed` set by the dragstart handler.
    const data = new Map<string, string>();
    const dataTransfer = {
      effectAllowed: 'uninitialized',
      setData: (type: string, value: string) => data.set(type, value),
      getData: (type: string) => data.get(type) ?? '',
      setDragImage: () => {},
    };
    const dragStartEvent =
        new DragEvent('dragstart', {bubbles: true, cancelable: true});
    Object.defineProperty(
        dragStartEvent, 'dataTransfer', {value: dataTransfer});
    omnibox.dispatchEvent(dragStartEvent);

    // Matches the native omnibox, which allows both copy and move for a plain
    // text drag and writes no URL.
    assertEquals('copyMove', dataTransfer.effectAllowed);
    assertEquals('hello world', dataTransfer.getData('text/plain'));
    assertEquals('', dataTransfer.getData('text/uri-list'));
  });

  test('Dragging a URL writes the displayed text and the URL', async () => {
    const input = getTextInput();
    input.focus();
    input.value = 'example.com';
    input.setSelectionRange(0, input.value.length);
    // Let the selection change trigger its own copy result refresh first, so
    // it does not overwrite the result set below.
    await uiHandler.whenCalled('adjustOmniboxTextForCopy');
    await microtasksFinished();
    omnibox.adjustedCopyResult = {
      adjustedText: 'https://example.com/',
      adjustedUrl: 'https://example.com/',
      pageTitle: 'Example Domain',
    };
    await microtasksFinished();

    // Blink ignores writes to `effectAllowed` on a DataTransfer created with
    // `new DataTransfer()`, since it is not tied to a drag; it always reads
    // back 'none'. Use a fake instead, so that the test can check the
    // `effectAllowed` set by the dragstart handler.
    const data = new Map<string, string>();
    const dataTransfer = {
      effectAllowed: 'uninitialized',
      setData: (type: string, value: string) => data.set(type, value),
      getData: (type: string) => data.get(type) ?? '',
      setDragImage: () => {},
    };
    const dragStartEvent =
        new DragEvent('dragstart', {bubbles: true, cancelable: true});
    Object.defineProperty(
        dragStartEvent, 'dataTransfer', {value: dataTransfer});
    omnibox.dispatchEvent(dragStartEvent);

    // Matches the native omnibox: the plain text is the selected text as
    // displayed, while the URL is the adjusted, canonical URL.
    assertEquals('copyMove', dataTransfer.effectAllowed);
    assertEquals('example.com', dataTransfer.getData('text/plain'));
    assertEquals('https://example.com/', dataTransfer.getData('text/uri-list'));
  });

  test('Dropping into the omnibox works after dragging out', async () => {
    const input = getTextInput();
    input.focus();
    input.value = 'hello world';
    input.setSelectionRange(0, input.value.length);
    omnibox.adjustedCopyResult = {
      adjustedText: 'hello world',
      adjustedUrl: null,
      pageTitle: null,
    };
    await microtasksFinished();

    omnibox.dispatchEvent(new DragEvent('dragstart', {
      bubbles: true,
      cancelable: true,
      dataTransfer: new DataTransfer(),
    }));
    omnibox.dispatchEvent(new DragEvent('dragend', {bubbles: true}));
    await microtasksFinished();

    // Once the drag out ended, the omnibox no longer treats drags as its own,
    // so it forwards text dropped into it from outside to the browser.
    uiHandler.reset();
    const dataTransfer = new DataTransfer();
    dataTransfer.setData('text/plain', 'dropped text');
    omnibox.dispatchEvent(
        new DragEvent('drop', {bubbles: true, cancelable: true, dataTransfer}));
    await microtasksFinished();

    assertEquals(1, uiHandler.getCallCount('onOmniboxAction'));
    const args = uiHandler.getArgs('onOmniboxAction');
    assertTrue(!!args[0].dropText);
    assertEquals('dropped text', args[0].dropText.text);
  });

  // Like the native omnibox, a drop within the omnibox puts the caret after the
  // dropped text and sends it to the browser right away rather than waiting for
  // selectionchange.
  test('Dropping on self sends the caret after the dropped text', async () => {
    const input = getTextInput();
    input.focus();
    input.value = 'helloworld';
    input.setSelectionRange(5, 10);
    await microtasksFinished();

    fakeLeftMouseDown();
    omnibox.dispatchEvent(new DragEvent('dragstart', {
      bubbles: true,
      cancelable: true,
      dataTransfer: new DataTransfer(),
    }));
    omnibox.dispatchEvent(new DragEvent('drop', {
      bubbles: true,
      cancelable: true,
      dataTransfer: new DataTransfer(),
    }));
    // The input moves the dropped text and selects it.
    input.value = 'worldhello';
    input.setSelectionRange(0, 5);
    uiHandler.reset();
    omnibox.dispatchEvent(new DragEvent('dragend', {bubbles: true}));

    // Checked before the asynchronous selectionchange event.
    assertEquals(5, input.selectionStart);
    assertEquals(5, input.selectionEnd);
    assertEquals(1, uiHandler.getCallCount('onOmniboxAction'));
    const args = uiHandler.getArgs('onOmniboxAction').at(-1);
    assertTrue(!!args.textInput);
    assertEquals(5, args.textInput.selection.start);
    assertEquals(5, args.textInput.selection.end);
  });

  // A dropped link is forwarded as a URL drop, without the URL: the browser
  // uses the URL it captured from the drag, rather than the one the WebUI sees,
  // e.g. about:blank#blocked in place of a javascript: link.
  test('Dropping a link forwards a URL drop', async () => {
    uiHandler.reset();
    const dataTransfer = new DataTransfer();
    dataTransfer.setData('text/uri-list', 'about:blank#blocked');
    dataTransfer.setData('text/plain', 'javascript:alert(1)');
    omnibox.dispatchEvent(
        new DragEvent('drop', {bubbles: true, cancelable: true, dataTransfer}));
    await microtasksFinished();

    assertEquals(1, uiHandler.getCallCount('onOmniboxAction'));
    const args = uiHandler.getArgs('onOmniboxAction');
    assertTrue(!!args[0].dropUrl);
  });

  // Like OmniboxViewViews::PerformDrop(), a drop carrying several kinds of data
  // is forwarded as a single action, preferring a URL, then files, then plain
  // text.
  test('Dropping a URL, a file and text forwards the URL', async () => {
    uiHandler.reset();
    const dataTransfer = new DataTransfer();
    dataTransfer.setData('text/uri-list', 'https://example.com/');
    dataTransfer.setData('text/plain', 'dropped text');
    dataTransfer.items.add(new File([''], 'test.html'));
    omnibox.dispatchEvent(
        new DragEvent('drop', {bubbles: true, cancelable: true, dataTransfer}));
    await microtasksFinished();

    assertEquals(1, uiHandler.getCallCount('onOmniboxAction'));
    const args = uiHandler.getArgs('onOmniboxAction');
    assertTrue(!!args[0].dropUrl);
  });

  test('Dropping a file and text forwards the file', async () => {
    uiHandler.reset();
    const dataTransfer = new DataTransfer();
    dataTransfer.setData('text/plain', 'dropped text');
    dataTransfer.items.add(new File([''], 'test.html'));
    omnibox.dispatchEvent(
        new DragEvent('drop', {bubbles: true, cancelable: true, dataTransfer}));
    await microtasksFinished();

    assertEquals(1, uiHandler.getCallCount('onOmniboxAction'));
    const args = uiHandler.getArgs('onOmniboxAction');
    assertTrue(!!args[0].dropFile);
  });

  // Like the native omnibox, which ignores a drop's empty URLs, a drop with an
  // empty `text/uri-list` falls back to its plain text.
  test('Dropping an empty URL and text forwards the text', async () => {
    uiHandler.reset();
    const dataTransfer = new DataTransfer();
    dataTransfer.setData('text/uri-list', '');
    dataTransfer.setData('text/plain', 'dropped text');
    omnibox.dispatchEvent(
        new DragEvent('drop', {bubbles: true, cancelable: true, dataTransfer}));
    await microtasksFinished();

    assertEquals(1, uiHandler.getCallCount('onOmniboxAction'));
    const args = uiHandler.getArgs('onOmniboxAction');
    assertTrue(!!args[0].dropText);
    assertEquals('dropped text', args[0].dropText.text);
  });

  // Like the native omnibox, dragging text out asks the browser to close the
  // suggestions popup, so that it does not cover the drop target.
  test('Dragging text notifies the browser', async () => {
    const input = getTextInput();
    input.focus();
    input.value = 'hello world';
    input.setSelectionRange(0, input.value.length);
    omnibox.adjustedCopyResult = {
      adjustedText: 'hello world',
      adjustedUrl: null,
      pageTitle: null,
    };
    await microtasksFinished();

    uiHandler.reset();
    omnibox.dispatchEvent(new DragEvent('dragstart', {
      bubbles: true,
      cancelable: true,
      dataTransfer: new DataTransfer(),
    }));
    await microtasksFinished();

    assertEquals(1, uiHandler.getCallCount('onOmniboxAction'));
    const args = uiHandler.getArgs('onOmniboxAction');
    assertTrue(!!args[0].dragStart);
  });

  // The adjusted copy result is fetched asynchronously, so a drag can start
  // before it is set. The selected text is still dragged, so the browser is
  // still notified.
  test(
      'Dragging text before the adjusted copy result is set notifies the ' +
          'browser',
      async () => {
        const input = getTextInput();
        input.focus();
        input.value = 'hello world';
        input.setSelectionRange(0, input.value.length);
        // Let the selection change trigger its own copy result refresh first,
        // so that it does not overwrite the result cleared below.
        await uiHandler.whenCalled('adjustOmniboxTextForCopy');
        await microtasksFinished();
        omnibox.adjustedCopyResult = null;
        await microtasksFinished();

        uiHandler.reset();
        omnibox.dispatchEvent(new DragEvent('dragstart', {
          bubbles: true,
          cancelable: true,
          dataTransfer: new DataTransfer(),
        }));
        await microtasksFinished();

        assertEquals(1, uiHandler.getCallCount('onOmniboxAction'));
        const args = uiHandler.getArgs('onOmniboxAction');
        assertTrue(!!args[0].dragStart);
      });

  // A drag without selected text carries no text, so it does not notify the
  // browser.
  test(
      'Dragging without selected text does not notify the browser',
      async () => {
        const input = getTextInput();
        input.focus();
        input.value = 'hello world';
        input.setSelectionRange(0, 0);
        omnibox.adjustedCopyResult = {
          adjustedText: '',
          adjustedUrl: null,
          pageTitle: null,
        };
        await microtasksFinished();

        uiHandler.reset();
        omnibox.dispatchEvent(new DragEvent('dragstart', {
          bubbles: true,
          cancelable: true,
          dataTransfer: new DataTransfer(),
        }));
        await microtasksFinished();

        assertEquals(0, uiHandler.getCallCount('onOmniboxAction'));
      });

  // On Linux and Mac the native context menu opens on mouse press and takes
  // the release, so no mouseup follows. Selection changes must still refresh
  // the copy result afterwards.
  test('Context menu does not leave the right button pressed', async () => {
    const input = getTextInput();
    input.focus();
    input.value = 'example.com';
    await microtasksFinished();

    input.dispatchEvent(
        new MouseEvent('mousedown', {detail: 1, button: 2, buttons: 2}));
    input.dispatchEvent(new PointerEvent(
        'contextmenu',
        {bubbles: true, cancelable: true, composed: true, button: 2}));
    await microtasksFinished();

    uiHandler.reset();
    input.setSelectionRange(0, input.value.length);
    const [text, selectionStart] =
        await uiHandler.whenCalled('adjustOmniboxTextForCopy');
    assertEquals('example.com', text);
    assertEquals(0, selectionStart);
  });

  // On Mac, Ctrl+left click also opens the context menu on mouse press, and
  // the native menu takes the release.
  test(
      'Context menu does not leave the left button pressed on Ctrl+click',
      async () => {
        const input = getTextInput();
        input.focus();
        input.value = 'example.com';
        await microtasksFinished();

        input.dispatchEvent(new MouseEvent(
            'mousedown', {detail: 1, button: 0, buttons: 1, ctrlKey: true}));
        input.dispatchEvent(new PointerEvent('contextmenu', {
          bubbles: true,
          cancelable: true,
          composed: true,
          button: 0,
          ctrlKey: true,
        }));
        await microtasksFinished();

        uiHandler.reset();
        input.setSelectionRange(0, input.value.length);
        const [text, selectionStart] =
            await uiHandler.whenCalled('adjustOmniboxTextForCopy');
        assertEquals('example.com', text);
        assertEquals(0, selectionStart);
      });

  test('Blur does not leave a mouse button pressed', async () => {
    const input = getTextInput();
    input.focus();
    input.value = 'example.com';
    fakeLeftMouseDown();
    // Dispatched directly, since focus events need the window to be focused.
    input.dispatchEvent(new FocusEvent('blur'));
    await microtasksFinished();

    uiHandler.reset();
    input.setSelectionRange(0, input.value.length);
    const [text] = await uiHandler.whenCalled('adjustOmniboxTextForCopy');
    assertEquals('example.com', text);
  });

  // A press that focuses the omnibox selects all on release, but not if focus
  // was lost before the release.
  test('Blur cancels select-all on mouse release', async () => {
    omnibox.browserOmniboxState = {
      ...initialState,
      textPieces: [{
        text: 'example.com',
        strikethrough: false,
        color: OmniboxTextColor.kOmniboxText,
      }],
      selection: {start: 0, end: 0},
    };
    await microtasksFinished();

    fakeLeftMouseDown();
    // Dispatched directly, since focus events need the window to be focused.
    getTextInput().dispatchEvent(new FocusEvent('blur'));
    fakeLeftMouseUp();
    await microtasksFinished();

    assertEquals('', getStringSelection());
  });

  // Drag-selecting past the end of the input releases the button over another
  // element.
  test('Mouse release outside the input is handled', async () => {
    const input = getTextInput();
    input.focus();
    input.value = 'example.com';
    fakeLeftMouseDown();
    document.body.dispatchEvent(new MouseEvent(
        'mouseup', {detail: 1, button: 0, bubbles: true, composed: true}));
    await microtasksFinished();

    uiHandler.reset();
    input.setSelectionRange(0, input.value.length);
    const [text] = await uiHandler.whenCalled('adjustOmniboxTextForCopy');
    assertEquals('example.com', text);
  });

  test('Mouse release without a press on the input is ignored', async () => {
    omnibox.browserOmniboxState = {
      ...initialState,
      textPieces: [{
        text: 'example.com',
        strikethrough: false,
        color: OmniboxTextColor.kOmniboxText,
      }],
      selection: {start: 0, end: 0},
    };
    await microtasksFinished();

    uiHandler.reset();
    document.body.dispatchEvent(new MouseEvent(
        'mouseup', {detail: 1, button: 0, bubbles: true, composed: true}));
    await microtasksFinished();

    assertEquals(0, uiHandler.getCallCount('onOmniboxAction'));
  });

  // A touch whose release is lost must not turn later taps into multi-touch
  // gestures, which don't select all.
  for (const [name, loseRelease] of [
           [
             'context menu',
             () => {
               getTextInput().dispatchEvent(new PointerEvent('contextmenu', {
                 bubbles: true,
                 cancelable: true,
                 composed: true,
                 pointerType: 'touch',
               }));
             },
           ],
           [
             'blur',
             () => getTextInput().dispatchEvent(new FocusEvent('blur')),
           ],
  ] as Array<[string, () => void]>) {
    test(`Tap selects all after a lost touch release on ${name}`, async () => {
      omnibox.browserOmniboxState = {
        ...initialState,
        textPieces: [{
          text: 'example.com',
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxText,
        }],
        selection: {start: 0, end: 0},
      };
      await microtasksFinished();

      fakePointerDown(/*pointerId=*/ 1, 'touch');
      loseRelease();
      fakePointerDown(/*pointerId=*/ 2, 'touch');
      fakePointerUp(/*pointerId=*/ 2, 'touch');
      await microtasksFinished();

      assertEquals('example.com', getStringSelection());
    });
  }

  // While a mouse button is down the copy result is not refreshed, so it must
  // not be used for a selection it was not computed for.
  test(
      'Selection change with a mouse button down drops the copy result',
      async () => {
        const input = getTextInput();
        input.focus();
        input.value = 'example.com/path';
        input.setSelectionRange(0, input.value.length);
        await uiHandler.whenCalled('adjustOmniboxTextForCopy');
        await microtasksFinished();
        omnibox.adjustedCopyResult = {
          adjustedText: 'https://example.com/path',
          adjustedUrl: 'https://example.com/path',
          pageTitle: null,
        };
        await microtasksFinished();

        fakeLeftMouseDown();
        const selectionChanged = eventToPromise('selectionchange', document);
        input.setSelectionRange(0, 7);
        await selectionChanged;
        assertEquals(null, omnibox.adjustedCopyResult);

        const clipboardData = new DataTransfer();
        const copyEvent = new ClipboardEvent(
            'copy', {bubbles: true, cancelable: true, clipboardData});
        input.dispatchEvent(copyEvent);
        assertFalse(copyEvent.defaultPrevented);
        assertEquals('', clipboardData.getData('text/plain'));
      });

  test('Copy result responses for an older selection are dropped', async () => {
    const resolvers: Array<(result: AdjustOmniboxTextForCopyResult) => void> =
        [];
    uiHandler.adjustOmniboxTextForCopy = (text, selectionStart) => {
      uiHandler.methodCalled(
          'adjustOmniboxTextForCopy', [text, selectionStart]);
      return new Promise(resolve => resolvers.push(resolve));
    };

    const input = getTextInput();
    input.focus();
    input.value = 'example.com/path';
    input.setSelectionRange(0, 7);
    await uiHandler.whenCalled('adjustOmniboxTextForCopy');
    uiHandler.resetResolver('adjustOmniboxTextForCopy');
    input.setSelectionRange(0, input.value.length);
    await uiHandler.whenCalled('adjustOmniboxTextForCopy');
    assertEquals(2, resolvers.length);

    resolvers[0]!({
      adjustedText: 'example',
      adjustedUrl: null,
      pageTitle: null,
    });
    await microtasksFinished();
    assertEquals(null, omnibox.adjustedCopyResult);

    const latestResult = {
      adjustedText: 'https://example.com/path',
      adjustedUrl: 'https://example.com/path',
      pageTitle: null,
    };
    resolvers[1]!(latestResult);
    await microtasksFinished();
    assertDeepEquals(latestResult, omnibox.adjustedCopyResult);
  });

  // Selects all of `text` for a page at `url` and sets a copy result for it,
  // then has the browser push `nextText`, all selected, for a page at
  // `nextUrl`, like a navigation does. Checks that the copy result is fetched
  // again for `nextText` and that copying uses it, rather than the result for
  // the old page.
  async function checkBrowserUpdateRefreshesCopyResult(
      text: string, url: string, nextText: string,
      nextUrl: string): Promise<void> {
    omnibox.browserOmniboxState = {
      ...initialState,
      browserVersion: 1,
      textPieces: [{
        text,
        strikethrough: false,
        color: OmniboxTextColor.kOmniboxText,
      }],
      formattedFullUrl: url,
    };
    await microtasksFinished();

    const input = getTextInput();
    input.focus();
    input.setSelectionRange(0, input.value.length);
    await uiHandler.whenCalled('adjustOmniboxTextForCopy');
    await microtasksFinished();
    omnibox.adjustedCopyResult = {
      adjustedText: url,
      adjustedUrl: url,
      pageTitle: null,
    };
    await microtasksFinished();

    uiHandler.reset();
    omnibox.browserOmniboxState = {
      ...initialState,
      browserVersion: 2,
      textPieces: [{
        text: nextText,
        strikethrough: false,
        color: OmniboxTextColor.kOmniboxText,
      }],
      formattedFullUrl: nextUrl,
      selection: {start: 0, end: nextText.length},
    };
    const [requestedText] =
        await uiHandler.whenCalled('adjustOmniboxTextForCopy');
    assertEquals(nextText, requestedText);
    await microtasksFinished();

    // The test handler returns the requested text unchanged.
    assertEquals(nextText, omnibox.adjustedCopyResult?.adjustedText);
    const clipboardData = new DataTransfer();
    input.dispatchEvent(new ClipboardEvent(
        'copy', {bubbles: true, cancelable: true, clipboardData}));
    assertEquals(nextText, clipboardData.getData('text/plain'));
  }

  test('Text update from the browser refreshes the copy result', async () => {
    await checkBrowserUpdateRefreshesCopyResult(
        'first.example/page', 'https://first.example/page',
        'second.example/page', 'https://second.example/page');
  });

  // http:// and https:// URLs elide to the same text, so only the URL tells
  // the pages apart.
  test('URL update from the browser refreshes the copy result', async () => {
    await checkBrowserUpdateRefreshesCopyResult(
        'example.com', 'https://example.com/', 'example.com',
        'http://example.com/');
  });

  test('Copying all text notifies browser with copyOrCutAll', async () => {
    omnibox.browserOmniboxState = {
      ...initialState,
      browserVersion: 3,
      textPieces: [{
        text: 'example.com/path',
        strikethrough: false,
        color: OmniboxTextColor.kOmniboxText,
      }],
      formattedFullUrl: 'https://example.com/path',
      selection: null,
    };
    await microtasksFinished();

    const input = getTextInput();
    input.focus();
    input.setSelectionRange(0, input.value.length);
    await uiHandler.whenCalled('adjustOmniboxTextForCopy');
    await microtasksFinished();
    // Even if the asynchronous adjusted copy result has not resolved yet,
    // copying all text still notifies the browser with the current version.
    omnibox.adjustedCopyResult = null;
    await microtasksFinished();

    uiHandler.reset();
    input.dispatchEvent(new ClipboardEvent('copy', {
      bubbles: true,
      cancelable: true,
      clipboardData: new DataTransfer(),
    }));
    await microtasksFinished();

    assertEquals(1, uiHandler.getCallCount('onOmniboxAction'));
    const [action] = uiHandler.getArgs('onOmniboxAction');
    assertDeepEquals({copyOrCutAll: 3}, action);
  });

  test('Copying partial selection does not send copyOrCutAll', async () => {
    omnibox.browserOmniboxState = {
      ...initialState,
      textPieces: [{
        text: 'example.com/path',
        strikethrough: false,
        color: OmniboxTextColor.kOmniboxText,
      }],
      formattedFullUrl: 'https://example.com/path',
      selection: null,
    };
    await microtasksFinished();

    const input = getTextInput();
    input.focus();
    input.setSelectionRange(2, 7);
    await uiHandler.whenCalled('adjustOmniboxTextForCopy');
    await microtasksFinished();

    uiHandler.reset();
    input.dispatchEvent(new ClipboardEvent('copy', {
      bubbles: true,
      cancelable: true,
      clipboardData: new DataTransfer(),
    }));
    await microtasksFinished();

    assertEquals(0, uiHandler.getCallCount('onOmniboxAction'));
  });

  test('Copying empty omnibox does not send copyOrCutAll', async () => {
    const input = getTextInput();
    input.focus();
    input.setSelectionRange(0, 0);
    await microtasksFinished();

    uiHandler.reset();
    input.dispatchEvent(new ClipboardEvent('copy', {
      bubbles: true,
      cancelable: true,
      clipboardData: new DataTransfer(),
    }));
    await microtasksFinished();

    assertEquals(0, uiHandler.getCallCount('onOmniboxAction'));
  });

  test(
      'Cutting all text notifies browser with copyOrCutAll before textInput',
      async () => {
        omnibox.browserOmniboxState = {
          ...initialState,
          browserVersion: 5,
          textPieces: [{
            text: 'example.com/path',
            strikethrough: false,
            color: OmniboxTextColor.kOmniboxText,
          }],
          formattedFullUrl: 'https://example.com/path',
          selection: null,
        };
        await microtasksFinished();

        const input = getTextInput();
        input.focus();
        input.setSelectionRange(0, input.value.length);
        await uiHandler.whenCalled('adjustOmniboxTextForCopy');
        await microtasksFinished();
        omnibox.adjustedCopyResult = {
          adjustedText: 'https://example.com/path',
          adjustedUrl: 'https://example.com/path',
          pageTitle: 'Example',
        };
        await microtasksFinished();

        uiHandler.reset();
        input.dispatchEvent(new ClipboardEvent('cut', {
          bubbles: true,
          cancelable: true,
          clipboardData: new DataTransfer(),
        }));
        await microtasksFinished();

        const actions = uiHandler.getArgs('onOmniboxAction');
        assertEquals(2, actions.length);
        assertDeepEquals({copyOrCutAll: 5}, actions[0]);
        assertTrue('textInput' in actions[1]);
        assertEquals('', actions[1].textInput.text);
      });

  test('RetracksElementOnReconnect', async () => {
    omnibox.remove();
    const startTrackingCalls: Array<[HTMLElement, string]> = [];
    const stopTrackingCalls: HTMLElement[] = [];
    TrackedElementManager.setInstance({
      startTracking: (element: HTMLElement, nativeId: string) => {
        startTrackingCalls.push([element, nativeId]);
      },
      stopTracking: (element: HTMLElement) => {
        stopTrackingCalls.push(element);
      },
      notifyElementActivated: () => {},
    } as unknown as TrackedElementManager);

    let el: HTMLElement|null = null;
    try {
      const created = document.createElement('readonly-omnibox');
      el = created;
      document.body.appendChild(created);
      await created.updateComplete;

      assertEquals(1, startTrackingCalls.length);
      assertEquals(created.$.textInput, startTrackingCalls[0]![0]);
      assertEquals('kOmniboxElementId', startTrackingCalls[0]![1]);
      assertEquals(0, stopTrackingCalls.length);

      created.remove();
      assertEquals(1, stopTrackingCalls.length);
      assertEquals(created.$.textInput, stopTrackingCalls[0]);

      document.body.appendChild(created);
      await created.updateComplete;

      assertEquals(2, startTrackingCalls.length);
      assertEquals(created.$.textInput, startTrackingCalls[1]![0]);
      assertEquals('kOmniboxElementId', startTrackingCalls[1]![1]);

      created.remove();
      assertEquals(2, stopTrackingCalls.length);
    } finally {
      el?.remove();
      TrackedElementManager.setInstance(undefined);
    }
  });
});
