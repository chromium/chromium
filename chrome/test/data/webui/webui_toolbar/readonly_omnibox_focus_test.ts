// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';

import {assertArrayEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';
import {BrowserProxyImpl, EventDispositionFlag, FocusRequestTarget, OmniboxTextColor} from 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';
import type {FocusRequestListener, ReadonlyOmniboxElement} from 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';

import {TestToolbarBrowserProxy} from './test_toolbar_browser_proxy.js';
import type {TestToolbarUiHandler} from './test_toolbar_browser_proxy.js';

class FocusTestToolbarBrowserProxy extends TestToolbarBrowserProxy {
  focusRequestListener: FocusRequestListener|null = null;

  override addFocusRequestListener(listener: FocusRequestListener): number {
    this.focusRequestListener = listener;
    return 0;
  }
}

// These tests care about focus and selection so can't be parallelized.
// TODO(crbug.com/500653057): Since the <input> now keeps track of selection,
// some of these tests should actually move to the regular test.
suite('ReadOnlyOmniboxFocus', function() {
  let omnibox: ReadonlyOmniboxElement;
  let other: HTMLInputElement;  // A focusable sibling element.
  let browserProxy: FocusTestToolbarBrowserProxy;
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

  function getTextInput(): HTMLInputElement|HTMLTextAreaElement {
    return omnibox.$.textInput.inputElement;
  }

  function getStringSelection(): string {
    const inp = getTextInput();
    return inp.value.substring(inp.selectionStart || 0, inp.selectionEnd || 0);
  }

  setup(async () => {
    browserProxy = new FocusTestToolbarBrowserProxy();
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
    // `other` can be any focusable element; it's here for tests that move
    // the focus around.
    other = document.createElement('input');
    document.body.appendChild(omnibox);
    document.body.appendChild(other);
    getTextInput().focus();
    await microtasksFinished();
  });

  test('Setting text with selection', async () => {
    omnibox.omniboxViewState = {
      ...initialState,
      textPieces: [
        {
          text: 'Hello',
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxText,
        },
      ],
      selection: {start: 1, end: 5},
    };
    await microtasksFinished();
    assertEquals('Hello', omnibox.$.textContainer.textContent);
    assertEquals('Hello', getTextInput().value);
    assertEquals('ello', getStringSelection());
    const style = omnibox.$.textContainer.computedStyleMap();
    assertEquals('ellipsis', style.get('text-overflow')?.toString());
  });

  test('Setting multi-piece text with selection', async () => {
    omnibox.omniboxViewState = {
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
      selection: {start: 1, end: 5},
    };
    await microtasksFinished();
    assertEquals('Hello', omnibox.$.textContainer.textContent);
    assertEquals('Hello', getTextInput().value);
    assertEquals('ello', getStringSelection());
  });

  // Focus out and in should not affect selection now (since it's kept track of
  // by the <input> even when not painting it. We also always set long text
  // to ellipsis if too long, since that's just our rich text view and not the
  // <input>.
  test('Selection on focus out and back in', async () => {
    omnibox.omniboxViewState = {
      ...initialState,
      textPieces: [
        {
          text: 'Hello',
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxText,
        },
      ],
      selection: {start: 1, end: 5},
    };
    await microtasksFinished();
    assertEquals('ello', getStringSelection());

    other.focus();
    await microtasksFinished();
    let style = omnibox.$.textContainer.computedStyleMap();
    assertEquals('ellipsis', style.get('text-overflow')?.toString());
    assertEquals('ello', getStringSelection());

    getTextInput().focus();
    await microtasksFinished();
    style = omnibox.$.textContainer.computedStyleMap();
    assertEquals('ellipsis', style.get('text-overflow')?.toString());
    assertEquals('ello', getStringSelection());
  });

  test('Event forwarding via mojo', async () => {
    omnibox.omniboxViewState = {
      ...initialState,
      textPieces: [
        {
          text: 'Hello',
          strikethrough: false,
          color: OmniboxTextColor.kOmniboxText,
        },
      ],
      selection: {start: 1, end: 5},
    };
    await microtasksFinished();

    other.focus();
    uiHandler.reset();

    // Focus us.
    getTextInput().focus();
    await microtasksFinished();
    assertEquals(1, uiHandler.getCallCount('onOmniboxAction'));
    let args = uiHandler.getArgs('onOmniboxAction');

    assertTrue(!!args[0].focusChange);
    assertTrue(args[0].focusChange.hasFocus);
    assertEquals(1, args[0].focusChange.selection.start);
    assertEquals(5, args[0].focusChange.selection.end);

    // Synthesize some events. Note that these do not actually affect the
    // value of the input, but they do trigger forwarding.
    const escDown = new KeyboardEvent('keydown', {
      key: 'Escape',
      bubbles: true,
    });
    getTextInput().dispatchEvent(escDown);
    await microtasksFinished();
    assertEquals(2, uiHandler.getCallCount('onOmniboxAction'));
    args = uiHandler.getArgs('onOmniboxAction');
    assertTrue(!!args[1].key);
    assertEquals(1, args[1].key.selection.start);
    assertEquals(5, args[1].key.selection.end);
    assertEquals(true, args[1].key.isKeyDown);
    assertEquals('Escape', args[1].key.key);
    assertArrayEquals([], args[1].key.modifiers);

    // Synthetic input will report the current actual state.
    getTextInput().value = 'abcdefgh';
    getTextInput().setSelectionRange(2, 3, 'backward');
    const inputEvent = new InputEvent('input', {
      data: 'Does not look at it',
      bubbles: true,
    });
    getTextInput().dispatchEvent(inputEvent);
    await microtasksFinished();
    assertEquals(3, uiHandler.getCallCount('onOmniboxAction'));
    args = uiHandler.getArgs('onOmniboxAction');
    assertTrue(!!args[2].textInput);
    assertEquals(3, args[2].textInput.selection.start);
    assertEquals(2, args[2].textInput.selection.end);
    assertEquals('abcdefgh', args[2].textInput.text);
    assertEquals('', args[2].textInput.inlineAutocompletion);

    const controlUp = new KeyboardEvent('keyup', {
      key: 'Control',
      bubbles: true,
      shiftKey: true,
    });
    getTextInput().dispatchEvent(controlUp);
    await microtasksFinished();
    assertEquals(4, uiHandler.getCallCount('onOmniboxAction'));
    args = uiHandler.getArgs('onOmniboxAction');
    assertTrue(!!args[3].key);
    assertEquals(3, args[3].key.selection.start);
    assertEquals(2, args[3].key.selection.end);
    assertEquals(false, args[3].key.isKeyDown);
    assertEquals('Control', args[3].key.key);
    assertArrayEquals(
        [EventDispositionFlag.kShiftKeyDown], args[3].key.modifiers);

    // Now blur.
    other.focus();
    assertEquals(5, uiHandler.getCallCount('onOmniboxAction'));
    args = uiHandler.getArgs('onOmniboxAction');
    assertTrue(!!args[4].focusChange);
    assertFalse(args[4].focusChange.hasFocus);
    assertEquals(3, args[4].focusChange.selection.start);
    assertEquals(2, args[4].focusChange.selection.end);
  });

  test('Placeholder formatting when focused', async () => {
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
    assertTrue(input.matches(':focus'));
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
    assertTrue(input.matches(':focus'));
    assertEquals('visible', placeHolderStyle.visibility);
  });

  test(
      'Focus request select-all is preserved against stale browser state push',
      async () => {
        omnibox.browserOmniboxState = {
          ...initialState,
          browserVersion: 1,
          uiVersion: 0,
          textPieces: [
            {
              text: 'about:blank',
              strikethrough: false,
              color: OmniboxTextColor.kOmniboxText,
            },
          ],
          formattedFullUrl: 'about:blank',
          selection: {start: 11, end: 11},
          textIsUrl: true,
        };
        await microtasksFinished();
        other.focus();
        await microtasksFinished();
        assertEquals('', getStringSelection());

        assertTrue(browserProxy.focusRequestListener !== null);
        browserProxy.focusRequestListener(
            FocusRequestTarget.kLocationBarUserInitiated);
        await microtasksFinished();
        assertEquals('about:blank', getStringSelection());
        assertEquals(1, omnibox.omniboxViewState.uiVersion);

        // Simulate a browser state push queued during SetFocusWithTarget()
        // (e.g. ApplyCaretVisibility() on focus) before the browser received
        // the WebUI's select-all update.
        omnibox.browserOmniboxState = {
          ...omnibox.browserOmniboxState,
          uiVersion: 0,
          selection: {start: 11, end: 11},
          placeholder: {
            text: 'Search Google or type a URL',
            strikethrough: false,
            color: OmniboxTextColor.kOmniboxText,
          },
        };
        await microtasksFinished();
        assertEquals('about:blank', getStringSelection());
      });

  test('Document blur updates view without sending Mojo blur', async () => {
    uiHandler.reset();
    assertEquals(omnibox.$.textInput, omnibox.shadowRoot.activeElement);

    const originalHasFocus = document.hasFocus;
    document.hasFocus = () => false;
    try {
      getTextInput().dispatchEvent(new FocusEvent('blur'));
      await microtasksFinished();
    } finally {
      document.hasFocus = originalHasFocus;
    }

    assertEquals('0', omnibox.$.textInput.style.opacity);
    assertEquals('1', omnibox.$.textContainer.style.opacity);
    assertEquals(0, uiHandler.getCallCount('onOmniboxAction'));
  });
});
