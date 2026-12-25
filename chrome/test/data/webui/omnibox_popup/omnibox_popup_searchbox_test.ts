// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {isMac} from '//resources/js/platform.js';
import {LatencyJourneyOutcome, MatchesUpdate, MetricsReporterImpl, OmniboxEscapeAction, omniboxPopupBrowserProxyFactory, OmniboxPopupPageHandlerRemote, PlaceholderType, sanitizeTextForPaste, SearchboxBrowserProxy, stripJavascriptSchemas, UrlDeemphasisMode, ZPS_PENDING_MAX_FOCUS_RING_DELAY_MS} from 'chrome://omnibox-popup.top-chrome/omnibox_popup_full.js';
import type {OmniboxInputState, OmniboxPopupContextualEntrypointButtonElement, OmniboxPopupPageRemote, OmniboxPopupSearchboxElement, UrlEmphasis} from 'chrome://omnibox-popup.top-chrome/omnibox_popup_full.js';
import type {ContextualEntrypointAndMenuElement} from 'chrome://resources/cr_components/composebox/contextual_entrypoint_and_menu.js';
import {KeywordModeEntryMethod} from 'chrome://resources/cr_components/searchbox/keyword_mode_manager.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import type {MetricsReporter} from 'chrome://resources/js/metrics_reporter/metrics_reporter.js';
import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
import {KeywordType, RenderType, SelectionDirection, SelectionLineState, SelectionStep, SideType} from 'chrome://resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import type {TabInfo} from 'chrome://resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import {InputType} from 'chrome://resources/mojo/components/omnibox/composebox/composebox_query.mojom-webui.js';
import {assertDeepEquals, assertEquals, assertFalse, assertNotEquals, assertNotReached, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {createAutocompleteResult, createMatchKeywordModel, createSearchMatch, createSuggestTemplateInfo} from 'chrome://webui-test/cr_components/searchbox/searchbox_test_utils.js';
import {MockTimer} from 'chrome://webui-test/mock_timer.js';
import {MockedMetricsReporter} from 'chrome://webui-test/mocked_metrics_reporter.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';
import {$$, eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {createDefaultInputState, TestSearchboxBrowserProxy} from './test_searchbox_browser_proxy.js';

function getContextualEntrypointButton(searchbox: OmniboxPopupSearchboxElement):
    OmniboxPopupContextualEntrypointButtonElement|null {
  const popupEntrypoint = $$(searchbox, 'omnibox-popup-contextual-entrypoint');
  if (!popupEntrypoint) {
    return null;
  }
  return $$<OmniboxPopupContextualEntrypointButtonElement>(
      popupEntrypoint, 'omnibox-popup-contextual-entrypoint-button');
}

function getLensSearchIcon(searchbox: OmniboxPopupSearchboxElement):
    (HTMLElement&{hasVirtualFocus: boolean})|null {
  const popupEntrypoint = $$(searchbox, 'omnibox-popup-contextual-entrypoint');
  if (!popupEntrypoint) {
    return null;
  }
  return $$<HTMLElement&{hasVirtualFocus: boolean}>(
      popupEntrypoint, '#lensSearchIcon');
}

function getCurrentTabChip(searchbox: OmniboxPopupSearchboxElement):
    (HTMLElement&{hasVirtualFocus: boolean})|null {
  const popupEntrypoint = $$(searchbox, 'omnibox-popup-contextual-entrypoint');
  if (!popupEntrypoint) {
    return null;
  }
  return $$<HTMLElement&{hasVirtualFocus: boolean}>(
      popupEntrypoint, '#currentTabChip');
}

function getLensSearchChip(searchbox: OmniboxPopupSearchboxElement):
    (HTMLElement&{hasVirtualFocus: boolean})|null {
  const popupEntrypoint = $$(searchbox, 'omnibox-popup-contextual-entrypoint');
  if (!popupEntrypoint) {
    return null;
  }
  return $$<HTMLElement&{hasVirtualFocus: boolean}>(
      popupEntrypoint, '#lensSearchChip');
}

function createDefaultOmniboxInputState(overrides?: Partial<OmniboxInputState>):
    OmniboxInputState {
  return {
    sequenceNumber: 1,
    tabId: 0,
    text: '',
    selection: {start: 0, end: 0},
    userInputInProgress: false,
    fullUrl: '',
    isFocused: false,
    permanentDisplayText: '',
    showFullUrl: false,
    matchesUpdate: MatchesUpdate.kDefault,
    keywordModel: null,
    isTabSwitch: false,
    urlEmphasis: null,
    unelidedUrlEmphasis: null,
    currentMatch: null,
    prefersUrlInput: true,
    dragUrl: '',
    latencyJourney: null,
    ...overrides,
  };
}

// Returns how far `offset` is from the start of `input`'s text, measured with
// the input's font: from its left edge for LTR text, or from its right edge for
// RTL text. Only valid for text in a single direction, e.g. not for an Arabic
// query that contains a URL.
function getTextOffsetFromStart(
    input: HTMLInputElement|HTMLTextAreaElement, offset: number): number {
  const style = getComputedStyle(input);
  const context = document.createElement('canvas').getContext('2d')!;
  context.font = `${style.fontWeight} ${style.fontSize} ${style.fontFamily}`;
  return context.measureText(input.value.substring(0, offset)).width;
}

// Returns the width of the part of `input` that shows text, i.e. its content
// box. Doesn't use `clientWidth`: for text fields, it already excludes the
// inline padding while the InputClientRectWithoutInlinePadding Blink feature
// is enabled (the default), but includes it otherwise.
function getVisibleTextWidth(input: HTMLInputElement|HTMLTextAreaElement):
    number {
  const style = getComputedStyle(input);
  return input.offsetWidth - parseFloat(style.paddingLeft) -
      parseFloat(style.paddingRight) - parseFloat(style.borderLeftWidth) -
      parseFloat(style.borderRightWidth);
}

// Asserts that `offset` is inside the part of `input` that is scrolled into
// view, allowing 1px for rounding. Like `getTextOffsetFromStart()`, measures
// from the start of the text, which is on the right in an RTL input, whose
// scroll offsets are negative (towards the end of the text, on the left).
function assertTextOffsetVisible(
    input: HTMLInputElement|HTMLTextAreaElement, offset: number) {
  const visibleWidth = getVisibleTextWidth(input);
  const offsetFromStart = getTextOffsetFromStart(input, offset);
  const scrolled = getComputedStyle(input).direction === 'rtl' ?
      -input.scrollLeft :
      input.scrollLeft;
  assertTrue(
      offsetFromStart >= scrolled - 1 &&
          offsetFromStart <= scrolled + visibleWidth + 1,
      `offset at ${offsetFromStart}px is outside the visible ${scrolled}px to ${
          scrolled + visibleWidth}px`);
}

// Returns where `element` is painted relative to the #mirror `mirror`.
function getOffsetInMirror(
    mirror: HTMLElement, element: Element): {x: number, y: number} {
  const mirrorRect = mirror.getBoundingClientRect();
  const rect = element.getBoundingClientRect();
  return {x: rect.left - mirrorRect.left, y: rect.top - mirrorRect.top};
}

const kDefaultSelection = {
  line: -1,
  state: SelectionLineState.kNormal,
  actionIndex: 0,
};

let searchbox: OmniboxPopupSearchboxElement;
let testProxy: TestSearchboxBrowserProxy;
let handler: TestMock<OmniboxPopupPageHandlerRemote>&
    OmniboxPopupPageHandlerRemote;
let callbackRouter: OmniboxPopupPageRemote;

function registerSearchboxSuiteHooks() {
  suiteSetup(async () => {
    if (document.head.querySelector('link[href="layout_constants_v0.css"]')) {
      return;
    }
    const link = document.createElement('link');
    link.rel = 'stylesheet';
    link.href = 'layout_constants_v0.css';
    const loaded = eventToPromise('load', link);
    document.head.appendChild(link);
    await loaded;
  });

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      hideClassicContextButton: false,
      composeboxShowContextMenuDescription: false,
      addContext: 'Add tabs and more',
      contextButtonShapeIsOblong: false,
      omniboxSearchOrTypeUrlPlaceholder: 'Search $1 or type a URL',
      omniboxAskOrTypeUrlPlaceholder: 'Ask $1 or type a URL',
    });
    testProxy = new TestSearchboxBrowserProxy();
    testProxy.handler.setPromiseResolveFor<'getInputState'>('getInputState', {
      state: {
        ...createDefaultInputState(),
        allowedInputTypes: [InputType.kBrowserTab, InputType.kLensImage],
      },
    });
    SearchboxBrowserProxy.setInstance(testProxy);
    handler = TestMock.fromClass(OmniboxPopupPageHandlerRemote);
    // Returns no AIM hint by default. Unlike a result set on the mock, this
    // survives `handler.reset()`.
    handler.requestAimHint = () =>
        handler.methodCalled('requestAimHint') ?? Promise.resolve({hint: ''});
    const {instance, remote} =
        omniboxPopupBrowserProxyFactory.createForTest(handler);
    callbackRouter = remote;
    omniboxPopupBrowserProxyFactory.setInstance(instance);
    searchbox = document.createElement('omnibox-popup-searchbox');
    document.body.appendChild(searchbox);
    await microtasksFinished();
  });
}

function undo() {
  searchbox.$.input.inputElement.dispatchEvent(new InputEvent('beforeinput', {
    inputType: 'historyUndo',
    bubbles: true,
    composed: true,
    cancelable: true,
  }));
}

// Returns the dispatched event. Note that the key's default action doesn't
// run for a synthetic event, so tests check that it was prevented instead.
function dispatchKeydown(init: KeyboardEventInit): KeyboardEvent {
  const event = new KeyboardEvent(
      'keydown', {bubbles: true, cancelable: true, composed: true, ...init});
  searchbox.$.input.inputElement.dispatchEvent(event);
  return event;
}

// Accepts the inline autocompletion by collapsing the selection to the end,
// like ArrowRight's or End's default action.
async function acceptInlineAutocompletion(
    inputEl: HTMLInputElement|HTMLTextAreaElement) {
  inputEl.setSelectionRange(inputEl.value.length, inputEl.value.length);
  document.dispatchEvent(new Event('selectionchange'));
  await microtasksFinished();
}

// Types `text` into the input (appending when `append` is true), which
// queries autocomplete for it.
async function typeIntoInput(text: string, {append = false} = {}) {
  const inputEl = searchbox.getInputElement().inputElement;
  inputEl.value = append ? inputEl.value + text : text;
  inputEl.setSelectionRange(inputEl.value.length, inputEl.value.length);
  inputEl.dispatchEvent(
      new InputEvent('input', {bubbles: true, composed: true}));
  await microtasksFinished();
}

function getLastQueriedText(): string {
  const calls = testProxy.handler.getArgs('queryAutocomplete');
  return calls[calls.length - 1][2];
}

// Each top-level suite below is run by a separate browser test in
// omnibox_popup_browsertest.cc so each finishes well within test timeouts.
suite('OmniboxPopupSearchboxInputAndFocusTest', function() {
  registerSearchboxSuiteHooks();

  // Like the Views omnibox's.
  test('InputHasAccessibleNameAndPlaceholder', () => {
    const input = searchbox.$.input.inputElement;
    assertEquals('Address and search bar', input.getAttribute('aria-label'));
    assertEquals(
        'Press up or down arrow for auto completions. Type to autocomplete.',
        input.getAttribute('aria-placeholder'));
  });

  test('HandlesSetInputState', async () => {
    // Set the input state via Mojo.
    const testText = 'test input';
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: testText,
    }));
    await microtasksFinished();

    // Ensure input element was updated with correct text and selection.
    const lastInput = searchbox.$.input.lastInput();
    assertEquals(testText, lastInput.text);
    const input = searchbox.$.input.inputElement;
    assertEquals(0, input.selectionStart);
    assertEquals(0, input.selectionEnd);
    assertEquals(testText, searchbox.lastQueriedInput);
    assertEquals(-1, searchbox.selection.line);
    assertFalse(searchbox.dropdownIsVisible);
    assertEquals(1, testProxy.handler.getCallCount('stopAutocomplete'));
    assertEquals(0, testProxy.handler.getCallCount('queryAutocomplete'));

    // Verify `MatchesUpdate.kQueryZps` initiates autocomplete query on focus.
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: 'zps query',
      matchesUpdate: MatchesUpdate.kQueryZps,
    }));
    await microtasksFinished();
    assertEquals(1, testProxy.handler.getCallCount('queryAutocomplete'));
    const [, , queryText, , , , isOnFocus] =
        testProxy.handler.getArgs('queryAutocomplete')[0];
    assertEquals('zps query', queryText);
    assertTrue(isOnFocus);
  });

  test('ResetsEditHistoryOnTabSwitch', async () => {
    // Initial state on Tab 1.
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      tabId: 1,
      text: 'tab 1 draft',
      userInputInProgress: true,
    }));
    await microtasksFinished();
    handler.reset();

    // Simulate typing in Tab 1 to create undo history.
    searchbox.$.input.fire('searchbox-input-text-updated', {
      value: 'tab 1 draft edited',
      previousText: 'tab 1 draft',
      isComposing: false,
    });
    await microtasksFinished();

    // Verify edit history has undoable edits on Tab 1.
    let [canUndo, canRedo] = await handler.whenCalled('setEditHistoryState');
    assertTrue(canUndo);
    assertFalse(canRedo);
    handler.resetResolver('setEditHistoryState');

    // Switch to Tab 2 with an in-progress draft.
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      tabId: 2,
      text: 'tab 2 draft',
      userInputInProgress: true,
      isTabSwitch: true,
    }));
    await microtasksFinished();

    // Tab 2 must have its edit history reset, preventing Tab 1 edits from
    // leaking.
    [canUndo, canRedo] = await handler.whenCalled('setEditHistoryState');
    assertFalse(canUndo);
    assertFalse(canRedo);
  });

  test('InFlightWebUiInputMergedWithSetInputState', async () => {
    // User typed 'e' in WebUI while SetInputState('h') was in-flight.
    const input = searchbox.$.input.inputElement;
    input.value = 'e';
    input.setSelectionRange(1, 1);
    input.dispatchEvent(new CustomEvent('input', {
      bubbles: true,
      composed: true,
      detail: {value: 'e', isComposing: false},
    }));
    await microtasksFinished();

    // Verify autocomplete query was deferred before initial SetInputState.
    assertEquals(0, testProxy.handler.getCallCount('queryAutocomplete'));

    // SetInputState with text='h' arrives from native Views.
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: 'h',
      selection: {start: 1, end: 1},
      userInputInProgress: true,
      isFocused: true,
    }));
    await microtasksFinished();

    // Verify that the merged text is 'he' and selection is at end (2, 2).
    assertEquals('he', searchbox.$.input.inputElement.value);
    assertEquals(2, searchbox.$.input.inputElement.selectionStart);
    assertEquals(2, searchbox.$.input.inputElement.selectionEnd);

    // Verify autocomplete query was dispatched for the merged text.
    assertEquals(1, testProxy.handler.getCallCount('queryAutocomplete'));
    assertEquals('he', getLastQueriedText());
  });

  test(
      'InFlightWebUiInputWithInlineAutocompletionMergedWithSetInputState',
      async () => {
        // User typed 'r' in WebUI.
        const input = searchbox.$.input.inputElement;
        input.value = 'r';
        input.setSelectionRange(1, 1);
        input.dispatchEvent(new CustomEvent('input', {
          bubbles: true,
          composed: true,
          detail: {value: 'r', isComposing: false},
        }));
        await microtasksFinished();

        // Autocomplete result arrives for 'r' with inline autocompletion
        // 'eddit.com'.
        testProxy.page.autocompleteResultChanged(createAutocompleteResult({
          input: 'r',
          matches: [
            createSearchMatch({
              allowedToBeDefaultMatch: true,
              inlineAutocompletion: 'eddit.com',
              fillIntoEdit: 'reddit.com',
            }),
          ],
        }));
        await microtasksFinished();
        // Verify that raw typed 'r' was not overwritten by inline
        // autocompletion.
        assertEquals('r', searchbox.$.input.inputElement.value);

        // SetInputState with text='ca' arrives from native Views.
        callbackRouter.setInputState(createDefaultOmniboxInputState({
          text: 'ca',
          selection: {start: 2, end: 2},
          userInputInProgress: true,
          isFocused: true,
        }));
        await microtasksFinished();

        // Verify that only raw typed 'r' was merged with 'ca' to form 'car',
        // ignoring the inline autocompletion ('eddit.com').
        assertEquals('car', searchbox.$.input.inputElement.value);
        assertEquals(3, searchbox.$.input.inputElement.selectionStart);
        assertEquals(3, searchbox.$.input.inputElement.selectionEnd);
      });

  test(
      'InFlightWebUiInputPreservesLongerTextWhenDelayedSetInputStateArrives',
      async () => {
        // User already typed 'planet' in WebUI.
        const input = searchbox.$.input.inputElement;
        input.value = 'planet';
        input.setSelectionRange(6, 6);
        input.dispatchEvent(new CustomEvent('input', {
          bubbles: true,
          composed: true,
          detail: {value: 'planet', isComposing: false},
        }));
        await microtasksFinished();

        // Delayed SetInputState with text='plan' arrives from native Views.
        callbackRouter.setInputState(createDefaultOmniboxInputState({
          text: 'plan',
          selection: {start: 4, end: 4},
          userInputInProgress: true,
          isFocused: true,
        }));
        await microtasksFinished();

        // Verify that the longer WebUI input 'planet' is preserved and not
        // truncated back to 'plan'.
        assertEquals('planet', searchbox.$.input.inputElement.value);
        assertEquals(6, searchbox.$.input.inputElement.selectionStart);
        assertEquals(6, searchbox.$.input.inputElement.selectionEnd);
      });

  test('EnterKeySubmitsVerbatimMatchWhenNoMatchSelected', async () => {
    testProxy.handler.resetResolver('openAutocompleteMatch');

    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: 'chrome://version',
    }));
    await microtasksFinished();

    assertEquals(-1, searchbox.selection.line);

    await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
      key: 'Enter',
      cancelable: true,
    }));
    await microtasksFinished();

    const [
      resultSequenceId,
      line,
      url,
      areMatchesShowing,
      mouseButton,
      modifiers,
      viaKeyboard,
    ] = await testProxy.handler.whenCalled('openAutocompleteMatch');
    assertEquals(0, resultSequenceId);
    assertEquals(-1, line);
    assertEquals('', url);
    assertFalse(areMatchesShowing);
    assertEquals(0, mouseButton);
    assertFalse(modifiers.altKey);
    assertFalse(modifiers.ctrlKey);
    assertFalse(modifiers.metaKey);
    assertFalse(modifiers.shiftKey);
    assertTrue(viaKeyboard);
  });

  // Dispatches a keydown for Ctrl itself, as when the user presses Ctrl while
  // the omnibox has focus.
  function pressCtrlInOmnibox() {
    searchbox.getInputElement().inputElement.dispatchEvent(
        new KeyboardEvent('keydown', {
          key: 'Control',
          ctrlKey: true,
          bubbles: true,
          cancelable: true,
          composed: true,
        }));
  }

  // Presses Enter while Ctrl and `modifiers` are held.
  function pressCtrlEnter(modifiers: Partial<KeyboardEventInit> = {}) {
    searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
      key: 'Enter',
      ctrlKey: true,
      ...modifiers,
      cancelable: true,
    }));
  }

  test(
      'CtrlEnterInKeywordModeSubmitsVerbatimMatchWhenNoMatchSelected',
      async () => {
        testProxy.handler.resetResolver('openAutocompleteMatch');

        callbackRouter.setInputState(createDefaultOmniboxInputState({
          text: '',
          userInputInProgress: true,
          isFocused: true,
          keywordModel: {
            type: KeywordType.kInKeyword,
            keyword: 'youtube.com',
            displayText: 'Search YouTube',
            iconPath: '',
            placeholder: '',
          },
        }));
        await microtasksFinished();
        assertTrue(searchbox.inKeywordMode);
        assertEquals(-1, searchbox.selection.line);

        // Press Ctrl in the omnibox first, so that keyword mode is why
        // Ctrl+Enter acts as a normal Enter.
        pressCtrlInOmnibox();
        await microtasksFinished();
        await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
          key: 'Enter',
          ctrlKey: true,
          cancelable: true,
        }));
        await microtasksFinished();

        assertEquals(0, testProxy.handler.getCallCount('openPopupSelection'));
        const [, line, , , , modifiers, viaKeyboard] =
            await testProxy.handler.whenCalled('openAutocompleteMatch');
        assertEquals(-1, line);
        assertTrue(modifiers.ctrlKey);
        assertTrue(viaKeyboard);
      });

  test('CtrlEnterAddsDotComOnlyIfCtrlWasPressedInOmnibox', async () => {
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: 'zxqv',
      userInputInProgress: true,
      isFocused: true,
    }));
    await microtasksFinished();
    assertEquals(-1, searchbox.selection.line);

    // Ctrl was pressed before the omnibox had focus, e.g. to focus it with
    // Ctrl+L from the page, so only Enter is seen with Ctrl held. Like the
    // native omnibox, that acts as a normal Enter.
    pressCtrlEnter();
    await microtasksFinished();
    assertEquals(0, testProxy.handler.getCallCount('openPopupSelection'));
    const [, line, , , , modifiers] =
        await testProxy.handler.whenCalled('openAutocompleteMatch');
    assertEquals(-1, line);
    assertTrue(modifiers.ctrlKey);

    // Pressing Ctrl in the omnibox, then Enter, adds 'www.' and '.com'.
    pressCtrlInOmnibox();
    await microtasksFinished();
    pressCtrlEnter();
    await microtasksFinished();
    const [, selection] =
        await testProxy.handler.whenCalled('openPopupSelection');
    assertEquals(-1, selection.line);
    assertEquals(SelectionLineState.kCtrlEnter, selection.state);
  });

  test('LosingFocusForgetsCtrlWasPressed', async () => {
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: 'zxqv',
      userInputInProgress: true,
      isFocused: true,
    }));
    await microtasksFinished();

    // Press Ctrl, then lose focus, e.g. by clicking the page. Ctrl may then
    // be released without the omnibox seeing it.
    pressCtrlInOmnibox();
    await microtasksFinished();
    callbackRouter.setFocus(
        false, /*queryZps=*/ false, /*selectAll=*/ false,
        /*showFullUrl=*/ false);
    await microtasksFinished();

    // After refocusing, e.g. with Ctrl+L from the page, Ctrl+Enter acts as a
    // normal Enter.
    callbackRouter.setFocus(
        true, /*queryZps=*/ false, /*selectAll=*/ true,
        /*showFullUrl=*/ false);
    await microtasksFinished();
    pressCtrlEnter();
    await microtasksFinished();
    assertEquals(0, testProxy.handler.getCallCount('openPopupSelection'));
    const [, line, , , , modifiers] =
        await testProxy.handler.whenCalled('openAutocompleteMatch');
    assertEquals(-1, line);
    assertTrue(modifiers.ctrlKey);
  });

  test('CtrlEnterWithModifiersForwardsThemWhenNoMatchSelected', async () => {
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: '',
      userInputInProgress: true,
      isFocused: true,
    }));
    await microtasksFinished();
    assertFalse(searchbox.inKeywordMode);
    assertEquals(-1, searchbox.selection.line);

    pressCtrlInOmnibox();
    await microtasksFinished();
    await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
      key: 'Enter',
      ctrlKey: true,
      shiftKey: true,
      altKey: true,
      cancelable: true,
    }));
    await microtasksFinished();

    // Like the native omnibox, Ctrl+Enter adds 'www.' and '.com' even with
    // other modifiers, which are forwarded to compute the disposition.
    assertEquals(0, testProxy.handler.getCallCount('openAutocompleteMatch'));
    const [, selection, modifiers] =
        await testProxy.handler.whenCalled('openPopupSelection');
    assertEquals(-1, selection.line);
    assertEquals(SelectionLineState.kCtrlEnter, selection.state);
    assertTrue(modifiers.ctrlKey);
    assertTrue(modifiers.shiftKey);
    assertTrue(modifiers.altKey);
    assertFalse(modifiers.metaKey);
  });

  // Types 'a', shows matches and arrows down to preview the second match,
  // 'apple', in the input.
  async function previewSecondMatch() {
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: '',
      isFocused: true,
    }));
    await microtasksFinished();
    const inputEl = searchbox.getInputElement().inputElement;
    inputEl.value = 'a';
    inputEl.dispatchEvent(
        new InputEvent('input', {bubbles: true, composed: true}));
    await microtasksFinished();
    searchbox.onAutocompleteResultChanged(createAutocompleteResult({
      queryId: searchbox.activeQueryId,
      input: 'a',
      matches: [
        createSearchMatch({allowedToBeDefaultMatch: true, fillIntoEdit: 'a'}),
        createSearchMatch({fillIntoEdit: 'apple'}),
      ],
    }));
    await microtasksFinished();
    assertTrue(searchbox.dropdownIsVisible);

    await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
      bubbles: true,
      cancelable: true,
      key: 'ArrowDown',
    }));
    await microtasksFinished();
    assertEquals(1, searchbox.selection.line);
    assertEquals('apple', inputEl.value);
  }

  test('CtrlShiftEnterOnPreviewedMatchFillsInputAndClearsMatches', async () => {
    await previewSecondMatch();

    pressCtrlInOmnibox();
    await microtasksFinished();
    pressCtrlEnter({shiftKey: true});
    await microtasksFinished();

    // Opens the previewed match with 'www.' and '.com' added in a new window,
    // so the input shows the match and the matches are cleared.
    const [, selection, modifiers] =
        await testProxy.handler.whenCalled('openPopupSelection');
    assertEquals(1, selection.line);
    assertEquals(SelectionLineState.kCtrlEnter, selection.state);
    assertTrue(modifiers.ctrlKey);
    assertTrue(modifiers.shiftKey);
    assertEquals('apple', searchbox.getInputElement().inputElement.value);
    assertFalse(searchbox.dropdownIsVisible);
    assertEquals(null, searchbox.result);
  });

  test('CtrlAltShiftEnterOnPreviewedMatchKeepsInputAndMatches', async () => {
    await previewSecondMatch();

    pressCtrlInOmnibox();
    await microtasksFinished();
    pressCtrlEnter({altKey: true, shiftKey: true});
    await microtasksFinished();

    // Opens the previewed match with 'www.' and '.com' added in a background
    // tab, so the input and the matches stay as they were.
    const [, selection, modifiers] =
        await testProxy.handler.whenCalled('openPopupSelection');
    assertEquals(1, selection.line);
    assertEquals(SelectionLineState.kCtrlEnter, selection.state);
    assertTrue(modifiers.ctrlKey);
    assertTrue(modifiers.altKey);
    assertTrue(modifiers.shiftKey);
    assertEquals('apple', searchbox.getInputElement().inputElement.value);
    assertTrue(searchbox.dropdownIsVisible);
    assertEquals(2, searchbox.result?.matches.length);
    assertEquals(1, searchbox.selection.line);
  });

  test('HandlesSelectionChange', async () => {
    // Focus the input so it's the active element.
    const input = searchbox.$.input.inputElement;
    input.focus();
    await microtasksFinished();
    // Set some text in the omnibox popup via Mojo.
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      sequenceNumber: 123,
      text: 'test text',
      userInputInProgress: true,
      isFocused: true,
    }));
    await microtasksFinished();

    // Send `focusin` event to clear `pendingFocusSelection_`.
    searchbox.$.input.dispatchEvent(new Event('focusin', {bubbles: true}));
    await new Promise(resolve => requestAnimationFrame(resolve));
    await microtasksFinished();

    // Set some selection in the HTML.
    input.setSelectionRange(1, 4);
    await microtasksFinished();

    // Ensure handler is notified of the selection change.
    const args = handler.getArgs('onSelectionChanged');
    const [selection, sequenceNumber] = args[args.length - 1];
    assertEquals(123, sequenceNumber);
    assertEquals(1, selection.start);
    assertEquals(4, selection.end);
  });

  test('IgnoresSelectionChangeWhenNotActive', async () => {
    // Ensure input isn't focused.
    const input = searchbox.$.input.inputElement;
    input.blur();
    await microtasksFinished();

    // Set some text and selection.
    input.value = 'test text';
    input.setSelectionRange(1, 4);
    document.dispatchEvent(new Event('selectionchange'));

    // Ensure handler wasn't notified of the non-active selection change.
    assertEquals(0, handler.getCallCount('onSelectionChanged'));
  });

  test('AppliesSelectionImmediately', async () => {
    // Set some input text and ensure it isn't focused.
    const input = searchbox.$.input.inputElement;
    input.value = 'test text';
    await microtasksFinished();
    input.blur();
    await microtasksFinished();

    // Set the input state via Mojo.
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: 'test text',
      selection: {start: 1, end: 4},
    }));
    await microtasksFinished();

    // Ensure selection was applied immediately regardless of focus.
    assertEquals(1, input.selectionStart);
    assertEquals(4, input.selectionEnd);
  });

  test('RejectsFocusWhenUserInputInProgress', async () => {
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: 'edited text',
      userInputInProgress: true,
      isFocused: true,
    }));
    await microtasksFinished();

    searchbox.onInputFocusChanged(new CustomEvent(
        'input-focus-changed',
        {detail: {value: 'edited text', isOnFocus: true}}));
    assertEquals(0, testProxy.handler.getCallCount('queryAutocomplete'));
    assertFalse(searchbox.dropdownIsVisible);

    callbackRouter.setInputState(createDefaultOmniboxInputState({
      sequenceNumber: 2,
      text: 'permanent text',
      isFocused: true,
      permanentDisplayText: '',
    }));
    await microtasksFinished();

    searchbox.onInputFocusChanged(new CustomEvent(
        'input-focus-changed',
        {detail: {value: 'permanent text', isOnFocus: true}}));
    assertEquals(1, testProxy.handler.getCallCount('queryAutocomplete'));
  });

  test('IgnoresStaleAutocompleteResults', async () => {
    // Simulate user typing a custom query.
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: 'custom draft',
      selection: {start: 12, end: 12},
      userInputInProgress: true,
      isFocused: true,
    }));
    await microtasksFinished();

    // Send a stale autocomplete result (from an older query, e.g. "stale").
    testProxy.page.autocompleteResultChanged(createAutocompleteResult({
      input: 'stale',
      matches: [
        createSearchMatch({
          allowedToBeDefaultMatch: true,
          fillIntoEdit: 'https://stale.com',
        }),
      ],
    }));
    await microtasksFinished();

    // Verify draft was protected (not overwritten) and dropdown remains closed.
    assertEquals('custom draft', searchbox.$.input.inputElement.value);
    assertFalse(searchbox.dropdownIsVisible);
  });

  // Shows "exa[mple.com]", i.e. the results for "exa", whose default match
  // inline autocompletes "mple.com".
  async function showInlineAutocompletion() {
    searchbox.lastQueriedInput = 'exa';
    searchbox.activeQueryId = 0;
    testProxy.page.autocompleteResultChanged(createAutocompleteResult({
      input: 'exa',
      matches: [
        createSearchMatch({
          allowedToBeDefaultMatch: true,
          fillIntoEdit: 'example.com',
          inlineAutocompletion: 'mple.com',
        }),
      ],
    }));
    await microtasksFinished();
    assertTrue(searchbox.dropdownIsVisible);
    assertEquals('example.com', searchbox.$.input.inputElement.value);
    const lastInput = searchbox.$.input.lastInput();
    assertEquals('mple.com', lastInput.inline);
  }

  test('ResultsWithoutMatchesKeepInlineAutocompletion', async () => {
    await showInlineAutocompletion();

    // Results without matches arrive, e.g. when moving the window stops
    // autocomplete.
    testProxy.page.autocompleteResultChanged(
        createAutocompleteResult({input: 'exa', matches: []}));
    await microtasksFinished();

    // The dropdown closes, but the inline autocompletion is kept.
    assertFalse(searchbox.dropdownIsVisible);
    assertEquals('example.com', searchbox.$.input.inputElement.value);
    const lastInput = searchbox.$.input.lastInput();
    assertEquals('exa', lastInput.text);
    assertEquals('mple.com', lastInput.inline);
  });

  test(
      'ResultsWithoutMatchesRemoveInlineAutocompletionFromOlderResults',
      async () => {
        await showInlineAutocompletion();

        // The user types the next character of the inline autocompletion,
        // which keeps the rest of it until the results for "exam" arrive.
        searchbox.$.input.setInput({text: 'exam', inline: 'ple.com'});
        searchbox.lastQueriedInput = 'exam';
        await microtasksFinished();

        // Results without matches arrive for "exam". The inline
        // autocompletion came from the results for "exa", so it's removed.
        testProxy.page.autocompleteResultChanged(
            createAutocompleteResult({input: 'exam', matches: []}));
        await microtasksFinished();

        assertFalse(searchbox.dropdownIsVisible);
        assertEquals('exam', searchbox.$.input.inputElement.value);
        const lastInput = searchbox.$.input.lastInput();
        assertEquals('', lastInput.inline);
      });

  test('SuppressesSelectionChangedDuringComposition', async () => {
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: 'CJK text',
      userInputInProgress: true,
      isFocused: true,
    }));
    await microtasksFinished();
    const input = searchbox.$.input.inputElement;
    assertEquals(searchbox.$.input, searchbox.shadowRoot.activeElement);
    // Let the 'selectionchange' events for showing the text be delivered.
    await new Promise(resolve => requestAnimationFrame(resolve));
    await microtasksFinished();

    // Start an IME composition.
    searchbox.$.input.dispatchEvent(new CustomEvent('compositionstart'));
    handler.reset();

    // The browser isn't told about a selection change while composing. Wait for
    // Blink's own 'selectionchange' event, rather than dispatching one, so that
    // it can't arrive after the composition ends.
    const selectionChanged = eventToPromise('selectionchange', document);
    input.setSelectionRange(1, 4);
    await selectionChanged;
    assertEquals(0, handler.getCallCount('onSelectionChanged'));

    // It's told about the selection once the composition ends.
    searchbox.$.input.dispatchEvent(new CustomEvent('compositionend'));
    assertEquals(1, handler.getCallCount('onSelectionChanged'));
    const [selection] = handler.getArgs('onSelectionChanged')[0];
    assertEquals(1, selection.start);
    assertEquals(4, selection.end);
  });

  // Shows tab 1's draft in the focused input. Returns a list that collects the
  // input's text whenever the input loses focus, which is when Blink commits an
  // IME composition.
  async function showFocusedTab1AndRecordBlurs(): Promise<string[]> {
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      tabId: 1,
      text: 'tab 1 draft',
      selection: {start: 11, end: 11},
      userInputInProgress: true,
      isFocused: true,
    }));
    await microtasksFinished();
    assertEquals(searchbox.$.input, searchbox.shadowRoot.activeElement);

    const textsOnBlur: string[] = [];
    const input = searchbox.$.input.inputElement;
    input.addEventListener('blur', () => textsOnBlur.push(input.value));
    return textsOnBlur;
  }

  test('EndsCompositionBeforeShowingAnotherTab', async () => {
    const textsOnBlur = await showFocusedTab1AndRecordBlurs();

    // Compose, then switch to tab 2, whose omnibox is focused too.
    searchbox.$.input.dispatchEvent(new CustomEvent('compositionstart'));
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      sequenceNumber: 2,
      tabId: 2,
      text: 'tab 2 draft',
      selection: {start: 11, end: 11},
      userInputInProgress: true,
      isFocused: true,
      isTabSwitch: true,
    }));
    await microtasksFinished();

    // The input lost focus while it still had tab 1's text. Then it showed tab
    // 2's text and regained focus.
    assertDeepEquals(['tab 1 draft'], textsOnBlur);
    assertEquals('tab 2 draft', searchbox.$.input.inputElement.value);
    assertEquals(searchbox.$.input, searchbox.shadowRoot.activeElement);

    // Compose, then open a New Tab Page, whose omnibox is focused. Unlike
    // switching to an existing tab, this isn't marked as a tab switch.
    searchbox.$.input.dispatchEvent(new CustomEvent('compositionstart'));
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      sequenceNumber: 3,
      tabId: 3,
      isFocused: true,
    }));
    await microtasksFinished();

    assertDeepEquals(['tab 1 draft', 'tab 2 draft'], textsOnBlur);
    assertEquals('', searchbox.$.input.inputElement.value);
    assertEquals(searchbox.$.input, searchbox.shadowRoot.activeElement);
  });

  test('KeepsFocusWithoutCompositionOrTabChange', async () => {
    const textsOnBlur = await showFocusedTab1AndRecordBlurs();

    // Without a composition, switching to a tab whose omnibox is focused keeps
    // the input focused.
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      sequenceNumber: 2,
      tabId: 2,
      text: 'tab 2 draft',
      selection: {start: 11, end: 11},
      userInputInProgress: true,
      isFocused: true,
      isTabSwitch: true,
    }));
    await microtasksFinished();
    assertEquals('tab 2 draft', searchbox.$.input.inputElement.value);

    // A state for the same tab doesn't end a composition.
    searchbox.$.input.dispatchEvent(new CustomEvent('compositionstart'));
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      sequenceNumber: 3,
      tabId: 2,
      text: 'tab 2 draft',
      selection: {start: 11, end: 11},
      userInputInProgress: true,
      isFocused: true,
    }));
    await microtasksFinished();

    assertDeepEquals([], textsOnBlur);
    assertEquals(searchbox.$.input, searchbox.shadowRoot.activeElement);
  });

  // Composes `composedText` at the end of the input's text, like an IME.
  function compose(composedText: string) {
    const input = searchbox.$.input.inputElement;
    input.dispatchEvent(new CompositionEvent(
        'compositionstart', {bubbles: true, composed: true}));
    input.value += composedText;
    input.dispatchEvent(new InputEvent('input', {
      inputType: 'insertCompositionText',
      data: composedText,
      isComposing: true,
    }));
  }

  // Commits the composition of `composedText`, like an IME.
  function commitComposition(composedText: string) {
    searchbox.$.input.inputElement.dispatchEvent(new CompositionEvent(
        'compositionend', {data: composedText, bubbles: true, composed: true}));
  }

  // Types `text` into the focused, empty input as one edit.
  async function typeIntoEmptyInput(text: string) {
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: '',
      isFocused: true,
    }));
    await microtasksFinished();
    const input = searchbox.$.input.inputElement;
    input.value = text;
    input.dispatchEvent(new InputEvent('input', {inputType: 'insertText'}));
    await microtasksFinished();
  }

  test('RecordsCommittedCompositionAsOneEdit', async () => {
    await typeIntoEmptyInput('abc');
    compose('にほん');
    await microtasksFinished();
    commitComposition('にほん');
    await microtasksFinished();

    // Text typed after it is a separate edit.
    const input = searchbox.$.input.inputElement;
    input.value = 'abcにほんx';
    input.dispatchEvent(
        new InputEvent('input', {inputType: 'insertText', data: 'x'}));
    await microtasksFinished();

    undo();
    await microtasksFinished();
    assertEquals('abcにほん', input.value);
    undo();
    await microtasksFinished();
    assertEquals('abc', input.value);
  });

  test('RecordsCompositionEndedByLosingFocus', async () => {
    await typeIntoEmptyInput('abc');
    compose('にほん');
    await microtasksFinished();
    testProxy.handler.reset();

    // E.g. deactivating the window blurs the input, then ends the composition.
    const input = searchbox.$.input.inputElement;
    input.dispatchEvent(new FocusEvent('blur'));
    commitComposition('にほん');
    await microtasksFinished();

    // The user is no longer typing, so the committed text isn't queried, but
    // it's still undone as one edit.
    assertEquals(0, testProxy.handler.getCallCount('queryAutocomplete'));
    undo();
    await microtasksFinished();
    assertEquals('abc', input.value);
  });

  test('RecordsCompositionAfterStateUpdateWhileComposing', async () => {
    await typeIntoEmptyInput('abc');
    compose('にほん');
    await microtasksFinished();

    // E.g. the browser sends the state of the same tab mid-composition.
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: 'abcにほん',
      selection: {start: 6, end: 6},
      userInputInProgress: true,
      isFocused: true,
    }));
    await microtasksFinished();
    commitComposition('にほん');
    await microtasksFinished();

    // Undo still goes back to the text from before the composition.
    undo();
    await microtasksFinished();
    assertEquals('abc', searchbox.$.input.inputElement.value);
  });

  test('ExpectsUrlsUnlessTheBrowserPrefersSearchQueries', async () => {
    callbackRouter.setInputState(
        createDefaultOmniboxInputState({prefersUrlInput: true}));
    await microtasksFinished();
    const input = searchbox.$.input.inputElement;
    assertEquals('url', input.inputMode);

    // E.g. on Windows for CJK input languages.
    callbackRouter.setInputState(
        createDefaultOmniboxInputState({prefersUrlInput: false}));
    await microtasksFinished();
    assertEquals('search', input.inputMode);
  });

  test('FollowsInputLanguageChangesWithoutChangingText', async () => {
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: 'abc',
      selection: {start: 3, end: 3},
      userInputInProgress: true,
      isFocused: true,
      prefersUrlInput: true,
    }));
    await microtasksFinished();
    const input = searchbox.$.input.inputElement;
    assertEquals('url', input.inputMode);

    // E.g. the user switches to a CJK input language on Windows.
    callbackRouter.setPrefersUrlInput(false);
    await microtasksFinished();
    assertEquals('search', input.inputMode);
    assertEquals('abc', input.value);

    callbackRouter.setPrefersUrlInput(true);
    await microtasksFinished();
    assertEquals('url', input.inputMode);
  });

  test('SendsCaretToOldTabOnTabSwitch', async () => {
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      tabId: 1,
      text: 'abc',
      selection: {start: 3, end: 3},
      userInputInProgress: true,
      isFocused: true,
    }));
    await microtasksFinished();
    compose('def');
    await microtasksFinished();
    testProxy.handler.reset();

    // Switching to tab 2 ends the composition, whose text is already in tab 1's
    // draft, so only the caret after it needs to be sent.
    const tab2State = createDefaultOmniboxInputState({
      sequenceNumber: 2,
      tabId: 2,
      text: 'tab 2 draft',
      userInputInProgress: true,
      isFocused: true,
      isTabSwitch: true,
    });
    callbackRouter.setInputState(tab2State);
    await microtasksFinished();
    assertEquals(1, testProxy.handler.getCallCount('queryAutocomplete'));
    const [, tabId, queryText, , cursorPosition] =
        testProxy.handler.getArgs('queryAutocomplete')[0];
    assertEquals(1, tabId);
    assertEquals('abcdef', queryText);
    assertEquals(6, cursorPosition);

    // After the popup is cleared, the tab it showed is stale, so nothing is
    // sent to it.
    callbackRouter.clearPopup();
    await microtasksFinished();
    compose('ghi');
    await microtasksFinished();
    testProxy.handler.reset();
    callbackRouter.setInputState({...tab2State, sequenceNumber: 3, tabId: 3});
    await microtasksFinished();
    assertEquals(0, testProxy.handler.getCallCount('queryAutocomplete'));
  });

  test('DoubleClickingShowsFullUrl', async () => {
    // Focus the input.
    const input = searchbox.$.input.inputElement;
    const full_url = 'http://test.com';
    input.focus();
    await microtasksFinished();

    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: 'test.com',
      selection: {start: 0, end: 4},
      fullUrl: full_url,
      isFocused: true,
    }));
    await microtasksFinished();
    handler.reset();

    // Verify the full URL is displayed.
    assertEquals(full_url, input.value);
  });

  test('HandlesSetInputStateFocus', async () => {
    // Set isFocused = true.
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: 'test text',
      isFocused: true,
    }));
    await microtasksFinished();

    // Verify input element is focused.
    assertEquals(searchbox.$.input, searchbox.shadowRoot.activeElement);

    // Set isFocused = false.
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      sequenceNumber: 2,
      text: 'test text',
      isFocused: false,
    }));
    await microtasksFinished();

    // Verify input element is blurred.
    assertFalse(searchbox.$.input === searchbox.shadowRoot.activeElement);
  });

  // Returns whether #inputWrapper paints the collapsed focus ring, whose outer
  // half is a 1px box-shadow outside of it.
  function hasCollapsedFocusRing(): boolean {
    return /0px 0px 0px 1px(,|$)/.test(
        getComputedStyle(searchbox.$.inputWrapper).boxShadow);
  }

  // Focusing the omnibox with a zero-prefix query, e.g. clicking the location
  // bar, doesn't flash the collapsed focus ring before the dropdown opens.
  test('NoCollapsedFocusRingWhileZeroSuggestIsPending', async () => {
    // Nor does it show the unfocused location bar's border meanwhile.
    searchbox.style.setProperty(
        '--color-location-bar-border-on-mismatch', 'rgb(255, 0, 0)');
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: 'https://example.com',
      fullUrl: 'https://example.com',
      isFocused: true,
      matchesUpdate: MatchesUpdate.kQueryZps,
    }));
    await microtasksFinished();
    assertEquals(1, testProxy.handler.getCallCount('queryAutocomplete'));
    assertFalse(searchbox.dropdownIsVisible);
    assertEquals('none', getComputedStyle(searchbox.$.inputWrapper).boxShadow);

    testProxy.page.autocompleteResultChanged(createAutocompleteResult({
      queryId: searchbox.activeQueryId,
      input: 'https://example.com',
      matches: [createSearchMatch()],
    }));
    await microtasksFinished();
    assertTrue(searchbox.dropdownIsVisible);
    assertFalse(hasCollapsedFocusRing());
  });

  // Without zero-prefix suggestions, the dropdown stays closed, so the
  // collapsed focus ring shows once the results arrive.
  test('CollapsedFocusRingShowsWithoutZeroSuggestMatches', async () => {
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: 'https://example.com',
      fullUrl: 'https://example.com',
      isFocused: true,
      matchesUpdate: MatchesUpdate.kQueryZps,
    }));
    await microtasksFinished();
    assertFalse(hasCollapsedFocusRing());

    testProxy.page.autocompleteResultChanged(createAutocompleteResult({
      queryId: searchbox.activeQueryId,
      input: 'https://example.com',
      matches: [],
    }));
    await microtasksFinished();
    assertFalse(searchbox.dropdownIsVisible);
    assertTrue(hasCollapsedFocusRing());
  });

  // A modifier key press while the zero-prefix suggestions are pending doesn't
  // freeze the results by resetting `activeQueryId` to -1 (see
  // `SearchboxMixin.updateStateForKeydown()`), so the collapsed focus ring
  // stays hidden until the dropdown opens.
  test(
      'NoCollapsedFocusRingAfterModifierKeyWhileZeroSuggestIsPending',
      async () => {
        callbackRouter.setInputState(createDefaultOmniboxInputState({
          text: 'https://example.com',
          fullUrl: 'https://example.com',
          isFocused: true,
          matchesUpdate: MatchesUpdate.kQueryZps,
        }));
        await microtasksFinished();
        assertFalse(hasCollapsedFocusRing());

        searchbox.$.input.inputElement.dispatchEvent(new KeyboardEvent(
            'keydown', {bubbles: true, composed: true, key: 'Shift'}));
        await microtasksFinished();
        assertFalse(searchbox.dropdownIsVisible);
        assertFalse(hasCollapsedFocusRing());

        testProxy.page.autocompleteResultChanged(createAutocompleteResult({
          queryId: searchbox.activeQueryId,
          input: 'https://example.com',
          matches: [createSearchMatch()],
        }));
        await microtasksFinished();
        assertTrue(searchbox.dropdownIsVisible);
        assertFalse(hasCollapsedFocusRing());
      });

  // Querying zero-prefix suggestions while already focused with the dropdown
  // closed (e.g. after Escape) keeps the collapsed focus ring rather than
  // hiding it until the results arrive.
  test('KeepsCollapsedFocusRingForZeroSuggestWhileFocused', async () => {
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: 'https://example.com',
      fullUrl: 'https://example.com',
      isFocused: true,
    }));
    await microtasksFinished();
    assertTrue(hasCollapsedFocusRing());

    callbackRouter.setFocus(
        /*isFocused=*/ true, /*queryZps=*/ true, /*selectAll=*/ false,
        /*showFullUrl=*/ false);
    await microtasksFinished();
    assertEquals(1, testProxy.handler.getCallCount('queryAutocomplete'));
    assertTrue(hasCollapsedFocusRing());
  });

  // Focusing the omnibox again (e.g. after the popup was blurred while kept
  // open) with a zero-prefix query doesn't flash the collapsed focus ring.
  test('NoCollapsedFocusRingWhileRefocusZeroSuggestIsPending', async () => {
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: 'https://example.com',
      fullUrl: 'https://example.com',
    }));
    await microtasksFinished();
    assertFalse(hasCollapsedFocusRing());

    callbackRouter.setFocus(
        /*isFocused=*/ true, /*queryZps=*/ true, /*selectAll=*/ true,
        /*showFullUrl=*/ false);
    await microtasksFinished();
    assertEquals(1, testProxy.handler.getCallCount('queryAutocomplete'));
    assertFalse(hasCollapsedFocusRing());

    // Blurring stops waiting for the results.
    callbackRouter.setFocus(
        /*isFocused=*/ false, /*queryZps=*/ false, /*selectAll=*/ false,
        /*showFullUrl=*/ false);
    await microtasksFinished();
    assertFalse(searchbox.hasAttribute('zps-pending_'));
  });

  // A popup hidden while the omnibox was still focused (e.g. after opening a
  // match) neither shows the collapsed focus ring when shown again, nor while
  // the zero-prefix suggestions that focusing it queried are pending.
  test('NoCollapsedFocusRingOnReopenAfterHidingWhileFocused', async () => {
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: 'https://example.com',
      fullUrl: 'https://example.com',
      isFocused: true,
    }));
    await microtasksFinished();
    assertTrue(hasCollapsedFocusRing());

    callbackRouter.clearPopup();
    await microtasksFinished();
    assertFalse(hasCollapsedFocusRing());

    callbackRouter.setInputState(createDefaultOmniboxInputState({
      sequenceNumber: 2,
      text: 'https://example.com',
      fullUrl: 'https://example.com',
      isFocused: true,
      matchesUpdate: MatchesUpdate.kQueryZps,
    }));
    await microtasksFinished();
    assertFalse(searchbox.dropdownIsVisible);
    assertFalse(hasCollapsedFocusRing());
  });

  // If the zero-prefix suggestions are slow to arrive, the collapsed focus ring
  // shows after `ZPS_PENDING_MAX_FOCUS_RING_DELAY_MS` instead of waiting for
  // them.
  test('CollapsedFocusRingShowsWhenZeroSuggestIsSlow', async () => {
    // `MockTimer` replaces `setTimeout()`, which `microtasksFinished()` uses.
    const realSetTimeout = window.setTimeout.bind(window);
    const flushTasks = () =>
        new Promise<void>(resolve => realSetTimeout(resolve, 0));
    const mockTimer = new MockTimer();
    mockTimer.install();
    try {
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        text: 'https://example.com',
        fullUrl: 'https://example.com',
        isFocused: true,
        matchesUpdate: MatchesUpdate.kQueryZps,
      }));
      await flushTasks();
      assertFalse(hasCollapsedFocusRing());

      mockTimer.tick(ZPS_PENDING_MAX_FOCUS_RING_DELAY_MS - 1);
      await flushTasks();
      assertFalse(hasCollapsedFocusRing());

      mockTimer.tick(1);
      await flushTasks();
      assertFalse(searchbox.dropdownIsVisible);
      assertTrue(hasCollapsedFocusRing());

      // The suggestions still open the dropdown once they arrive.
      testProxy.page.autocompleteResultChanged(createAutocompleteResult({
        queryId: searchbox.activeQueryId,
        input: 'https://example.com',
        matches: [createSearchMatch()],
      }));
      await flushTasks();
      assertTrue(searchbox.dropdownIsVisible);
      assertFalse(hasCollapsedFocusRing());
    } finally {
      mockTimer.uninstall();
    }
  });


  test('SubsequentSelectionChangesNotIgnoredAfterFocus', async () => {
    // Set the input state via Mojo with isFocused = true.
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: 'hello world',
      isFocused: true,
    }));
    await microtasksFinished();
    await microtasksFinished();

    // The input should be focused.
    const input = searchbox.$.input.inputElement;
    assertEquals(searchbox.$.input, searchbox.shadowRoot.activeElement);
    await new Promise(resolve => requestAnimationFrame(resolve));

    // Reset handler call count.
    handler.reset();

    // Simulate the user changing selection (e.g. by dragging/clicking)
    // inside the already focused input.
    input.setSelectionRange(1, 4);
    await microtasksFinished();

    // Check if the handler was notified.
    assertEquals(1, handler.getCallCount('onSelectionChanged'));
  });

  test('MousedownZeroLengthSelectionGuards', async () => {
    const input = searchbox.$.input.inputElement;
    input.value = '';
    await microtasksFinished();

    const mousedownEvent = new MouseEvent('mousedown', {
      bubbles: true,
      cancelable: true,
    });
    input.dispatchEvent(mousedownEvent);
    await microtasksFinished();

    assertEquals(0, input.selectionStart);
    assertEquals(0, input.selectionEnd);
    assertEquals('', input.value);
  });

  function dispatchMouseEvent(
      target: EventTarget, type: string, init: MouseEventInit = {}) {
    target.dispatchEvent(new MouseEvent(type, {
      button: 0,
      clientX: 20,
      clientY: 20,
      detail: 1,
      bubbles: true,
      cancelable: true,
      composed: true,
      ...init,
    }));
  }

  test('ClickTriggersZeroSuggestOnMouseUp', async () => {
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      sequenceNumber: 2,
      text: 'https://example.com',
      fullUrl: 'https://example.com',
      permanentDisplayText: 'example.com',
      isFocused: false,
    }));
    await microtasksFinished();
    testProxy.handler.reset();

    const input = searchbox.$.input.inputElement;
    dispatchMouseEvent(input, 'mousedown', {buttons: 1});
    // Simulate Blink focusing the input on mouse press.
    input.focus();
    await microtasksFinished();

    // Zero-prefix suggestions are deferred to mouse release, so that a drag
    // does not query them.
    assertEquals(0, testProxy.handler.getCallCount('queryAutocomplete'));

    dispatchMouseEvent(document, 'mouseup', {buttons: 0});
    await microtasksFinished();

    assertEquals(1, testProxy.handler.getCallCount('queryAutocomplete'));
    const args = testProxy.handler.getArgs('queryAutocomplete')[0];
    assertEquals('https://example.com', args[2]);
    assertTrue(args[6]);  // isOnFocus
  });

  // Like the native omnibox, a click on an empty input (e.g. on the New Tab
  // Page) queries zero-prefix suggestions even if the input is focused.
  test('FocusedClickOnEmptyInputTriggersZeroSuggest', async () => {
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: '',
      isFocused: true,
    }));
    await microtasksFinished();
    testProxy.handler.reset();

    const input = searchbox.$.input.inputElement;
    dispatchMouseEvent(input, 'mousedown', {buttons: 1});
    dispatchMouseEvent(document, 'mouseup', {buttons: 0});
    await microtasksFinished();

    assertEquals(1, testProxy.handler.getCallCount('queryAutocomplete'));
    const args = testProxy.handler.getArgs('queryAutocomplete')[0];
    assertTrue(args[6]);  // isOnFocus
  });

  // Like the native omnibox, a click in the already focused input (e.g. after
  // a drag that selected all of the elided URL was handed off from the location
  // bar) only shows the full URL and places the caret, without querying
  // zero-prefix suggestions.
  test('FocusedClickDoesNotTriggerZeroSuggest', async () => {
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: 'example.com',
      fullUrl: 'https://example.com',
      permanentDisplayText: 'example.com',
      selection: {start: 0, end: 11},
      isFocused: true,
    }));
    await microtasksFinished();
    testProxy.handler.reset();

    const input = searchbox.$.input.inputElement;
    assertEquals(searchbox.$.input, searchbox.shadowRoot.activeElement);
    dispatchMouseEvent(input, 'mousedown', {buttons: 1});
    // The press leaves the elided URL selected, and the release places the
    // caret and shows the full URL.
    assertEquals('example.com', input.value);
    dispatchMouseEvent(document, 'mouseup', {buttons: 0});
    await microtasksFinished();

    assertEquals(0, testProxy.handler.getCallCount('queryAutocomplete'));
    assertFalse(searchbox.dropdownIsVisible);
    assertEquals('https://example.com', input.value);
    assertEquals(input.selectionStart, input.selectionEnd);
  });

  test('ClickWithPartialSelectionDoesNotTriggerZeroSuggest', async () => {
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: 'https://example.com',
      fullUrl: 'https://example.com',
      isFocused: false,
    }));
    await microtasksFinished();
    testProxy.handler.reset();

    const input = searchbox.$.input.inputElement;
    dispatchMouseEvent(input, 'mousedown', {buttons: 1});
    // Simulate Blink focusing the input on mouse press.
    input.focus();
    // Simulate Blink highlighting part of the text with a drag that stays
    // within the drag threshold.
    input.setSelectionRange(8, 19);
    dispatchMouseEvent(document, 'mouseup', {buttons: 0});
    await microtasksFinished();

    // The partial selection is kept rather than replaced by select-all.
    assertEquals(0, testProxy.handler.getCallCount('queryAutocomplete'));
    assertEquals(8, input.selectionStart);
    assertEquals(19, input.selectionEnd);
  });

  // A double-click in the focused input, while the dropdown is already open
  // (e.g. from the earlier click that focused the omnibox), leaves the dropdown
  // and its matches as they are, without querying or stopping anything.
  test('DoubleClickPreservesVisibleDropdown', async () => {
    const testText = 'https://example.com';
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: testText,
      fullUrl: testText,
      isFocused: true,
      matchesUpdate: MatchesUpdate.kQueryZps,
    }));
    await microtasksFinished();
    testProxy.page.autocompleteResultChanged(createAutocompleteResult({
      queryId: searchbox.activeQueryId,
      sequenceId: 1,
      input: testText,
      matches: [createSearchMatch()],
    }));
    await microtasksFinished();
    assertTrue(searchbox.dropdownIsVisible);
    testProxy.handler.reset();

    const input = searchbox.$.input.inputElement;
    dispatchMouseEvent(input, 'mousedown', {buttons: 1});
    dispatchMouseEvent(document, 'mouseup', {buttons: 0});
    dispatchMouseEvent(input, 'mousedown', {buttons: 1, detail: 2});
    dispatchMouseEvent(document, 'mouseup', {buttons: 0, detail: 2});
    await microtasksFinished();

    assertEquals(0, testProxy.handler.getCallCount('queryAutocomplete'));
    assertEquals(0, testProxy.handler.getCallCount('stopAutocomplete'));
    assertTrue(searchbox.dropdownIsVisible);
  });

  // The second press of a double-click whose first click was handled natively
  // (e.g. it opened the dropdown from the location bar) keeps the dropdown and
  // its matches, and lets Blink select the word.
  test('NativeFirstClickDoubleClickPreservesMatches', async () => {
    const testText = 'https://example.com';
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: testText,
      fullUrl: testText,
      isFocused: true,
      matchesUpdate: MatchesUpdate.kQueryZps,
    }));
    await microtasksFinished();
    testProxy.page.autocompleteResultChanged(createAutocompleteResult({
      queryId: searchbox.activeQueryId,
      sequenceId: 1,
      input: testText,
      matches: [createSearchMatch()],
    }));
    await microtasksFinished();
    assertTrue(searchbox.dropdownIsVisible);
    testProxy.handler.reset();

    const input = searchbox.$.input.inputElement;
    dispatchMouseEvent(input, 'mousedown', {buttons: 1, detail: 2});
    input.setSelectionRange(8, 15);
    dispatchMouseEvent(document, 'mouseup', {buttons: 0, detail: 2});
    await microtasksFinished();

    assertEquals(0, testProxy.handler.getCallCount('queryAutocomplete'));
    assertEquals(0, testProxy.handler.getCallCount('stopAutocomplete'));
    assertTrue(searchbox.dropdownIsVisible);
    assertEquals(8, input.selectionStart);
    assertEquals(15, input.selectionEnd);
  });

  // A selection sync with `MatchesUpdate.kPreserveMatches` (e.g. for the second
  // click of a double-click from the location bar) keeps the visible matches,
  // stops any in-flight query, and does not issue a new one.
  test('SetInputStatePreserveMatchesKeepsDropdown', async () => {
    const testText = 'https://example.com';
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: testText,
      fullUrl: testText,
      isFocused: true,
      matchesUpdate: MatchesUpdate.kQueryZps,
    }));
    await microtasksFinished();
    const queryId = searchbox.activeQueryId;
    testProxy.page.autocompleteResultChanged(createAutocompleteResult({
      queryId,
      sequenceId: 1,
      input: testText,
      matches: [createSearchMatch()],
    }));
    await microtasksFinished();
    assertTrue(searchbox.dropdownIsVisible);
    testProxy.handler.reset();

    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: testText,
      fullUrl: testText,
      isFocused: true,
      selection: {start: 8, end: 15},
      matchesUpdate: MatchesUpdate.kPreserveMatches,
    }));
    await microtasksFinished();

    assertEquals(0, testProxy.handler.getCallCount('queryAutocomplete'));
    assertEquals(1, testProxy.handler.getCallCount('stopAutocomplete'));
    assertFalse(testProxy.handler.getArgs('stopAutocomplete')[0]);
    assertEquals(queryId, searchbox.activeQueryId);
    assertTrue(searchbox.dropdownIsVisible);
  });

  // A drag inside the WebUI omnibox, whether or not its input has DOM focus,
  // never queries zero-prefix suggestions.
  [true, false].forEach(isFocused => {
    const prefix = isFocused ? 'Focused' : 'Unfocused';

    test(`${prefix}DragDoesNotTriggerZeroSuggest`, async () => {
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        text: 'https://example.com',
        fullUrl: 'https://example.com',
        isFocused,
      }));
      await microtasksFinished();
      testProxy.handler.reset();

      const input = searchbox.$.input.inputElement;
      dispatchMouseEvent(input, 'mousedown', {buttons: 1});
      input.focus();
      // Simulate Blink setting a partial drag selection.
      input.setSelectionRange(8, 19);
      // Mousemove beyond the drag threshold.
      dispatchMouseEvent(document, 'mousemove', {buttons: 1, clientX: 80});
      dispatchMouseEvent(document, 'mouseup', {buttons: 0, clientX: 80});
      await microtasksFinished();

      assertEquals(0, testProxy.handler.getCallCount('queryAutocomplete'));
      assertEquals(8, input.selectionStart);
      assertEquals(19, input.selectionEnd);
    });
  });

  // A double-click in the already focused input never queries zero-prefix
  // suggestions, as neither of its clicks focuses the input.
  test('FocusedDoubleClickDoesNotTriggerZeroSuggest', async () => {
    const testText = 'https://example.com';
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: testText,
      fullUrl: testText,
      isFocused: true,
    }));
    await microtasksFinished();
    testProxy.handler.reset();

    const input = searchbox.$.input.inputElement;
    dispatchMouseEvent(input, 'mousedown', {buttons: 1});
    dispatchMouseEvent(document, 'mouseup', {buttons: 0});
    dispatchMouseEvent(input, 'mousedown', {buttons: 1, detail: 2});
    input.setSelectionRange(8, 15);
    dispatchMouseEvent(document, 'mouseup', {buttons: 0, detail: 2});
    await microtasksFinished();

    assertEquals(0, testProxy.handler.getCallCount('queryAutocomplete'));
    assertFalse(searchbox.dropdownIsVisible);
    assertEquals(8, input.selectionStart);
    assertEquals(15, input.selectionEnd);
  });

  // A double-click that focuses the input never queries zero-prefix
  // suggestions either, even though its first click does.
  test('UnfocusedDoubleClickDoesNotTriggerZeroSuggest', async () => {
    const testText = 'https://example.com';
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: testText,
      fullUrl: testText,
      isFocused: false,
    }));
    await microtasksFinished();
    testProxy.handler.reset();

    const input = searchbox.$.input.inputElement;

    // The first click looks like a single click, so it queries zero-prefix
    // suggestions on mouse release.
    dispatchMouseEvent(input, 'mousedown', {buttons: 1});
    input.focus();
    dispatchMouseEvent(document, 'mouseup', {buttons: 0});
    await microtasksFinished();
    assertEquals(1, testProxy.handler.getCallCount('queryAutocomplete'));
    const firstClickQueryId = searchbox.activeQueryId;

    // The second click turns it into a double-click, which stops that
    // query without clearing any matches.
    dispatchMouseEvent(input, 'mousedown', {buttons: 1, detail: 2});
    input.setSelectionRange(8, 15);
    dispatchMouseEvent(document, 'mouseup', {buttons: 0, detail: 2});
    await microtasksFinished();
    assertEquals(1, testProxy.handler.getCallCount('queryAutocomplete'));
    assertEquals(1, testProxy.handler.getCallCount('stopAutocomplete'));
    assertFalse(testProxy.handler.getArgs('stopAutocomplete')[0]);

    // Late results for the stopped query don't open the dropdown.
    testProxy.page.autocompleteResultChanged(createAutocompleteResult({
      queryId: firstClickQueryId,
      sequenceId: 1,
      input: testText,
      matches: [createSearchMatch()],
    }));
    await microtasksFinished();
    assertFalse(searchbox.dropdownIsVisible);

    // The word selection is preserved.
    assertEquals(8, input.selectionStart);
    assertEquals(15, input.selectionEnd);
  });

  // If the first click's results arrive before the second press, the
  // double-click keeps them rather than closing the dropdown (which would
  // make it flash), but stops the query so it doesn't update them further.
  test('UnfocusedDoubleClickKeepsAlreadyShownZeroSuggest', async () => {
    const testText = 'https://example.com';
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: testText,
      fullUrl: testText,
      isFocused: false,
    }));
    await microtasksFinished();
    testProxy.handler.reset();

    const input = searchbox.$.input.inputElement;
    dispatchMouseEvent(input, 'mousedown', {buttons: 1});
    input.focus();
    dispatchMouseEvent(document, 'mouseup', {buttons: 0});
    await microtasksFinished();
    assertEquals(1, testProxy.handler.getCallCount('queryAutocomplete'));
    const firstClickQueryId = searchbox.activeQueryId;
    testProxy.page.autocompleteResultChanged(createAutocompleteResult({
      queryId: firstClickQueryId,
      sequenceId: 1,
      input: testText,
      matches: [createSearchMatch()],
    }));
    await microtasksFinished();
    assertTrue(searchbox.dropdownIsVisible);

    dispatchMouseEvent(input, 'mousedown', {buttons: 1, detail: 2});
    input.setSelectionRange(8, 15);
    dispatchMouseEvent(document, 'mouseup', {buttons: 0, detail: 2});
    await microtasksFinished();
    assertEquals(1, testProxy.handler.getCallCount('queryAutocomplete'));
    assertEquals(1, testProxy.handler.getCallCount('stopAutocomplete'));
    assertFalse(testProxy.handler.getArgs('stopAutocomplete')[0]);
    assertTrue(searchbox.dropdownIsVisible);

    // Further updates for the stopped query are ignored.
    testProxy.page.autocompleteResultChanged(createAutocompleteResult({
      queryId: firstClickQueryId,
      sequenceId: 2,
      input: testText,
      matches: [],
    }));
    await microtasksFinished();
    assertTrue(searchbox.dropdownIsVisible);

    assertEquals(8, input.selectionStart);
    assertEquals(15, input.selectionEnd);
  });
});

suite('OmniboxPopupSearchboxEditingAndPlaceholderTest', function() {
  registerSearchboxSuiteHooks();

  test('ClearsInputTextAndNotifiesHandler', async () => {
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      sequenceNumber: 5,
      text: 'hello',
      selection: {start: 0, end: 5},
      isFocused: true,
    }));
    await microtasksFinished();
    handler.reset();

    searchbox.$.input.dispatchEvent(new CustomEvent(
        'searchbox-input-text-updated',
        {detail: {value: '   ', previousText: 'hello', isComposing: false}}));
    await microtasksFinished();

    assertEquals(1, handler.getCallCount('onInputCleared'));
    assertEquals(5, handler.getArgs('onInputCleared')[0]);
  });

  test('ClearingPermanentTextKeepsDropdownOpenWithZeroSuggest', async () => {
    // Focus the omnibox on a search results page. The permanent URL is shown
    // and selected, and zero-prefix suggestions are shown. No navigation
    // happens: the URL is only used as the input state pushed to the WebUI.
    const url = 'https://www.google.com/search?q=cats';
    const zeroSuggestMatches = [
      createSearchMatch({fillIntoEdit: 'dogs'}),
      createSearchMatch({fillIntoEdit: 'birds'}),
    ];
    const getMatchTexts = () =>
        searchbox.result?.matches.map(match => match.fillIntoEdit);
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      sequenceNumber: 5,
      text: url,
      selection: {start: 0, end: url.length},
      fullUrl: url,
      permanentDisplayText: url,
      isFocused: true,
      matchesUpdate: MatchesUpdate.kQueryZps,
    }));
    await microtasksFinished();
    const zeroSuggestQueryId = searchbox.activeQueryId;
    testProxy.page.autocompleteResultChanged(createAutocompleteResult({
      queryId: zeroSuggestQueryId,
      input: url,
      matches: zeroSuggestMatches,
    }));
    await microtasksFinished();
    assertTrue(searchbox.dropdownIsVisible);
    assertDeepEquals(['dogs', 'birds'], getMatchTexts());
    handler.reset();
    testProxy.handler.reset();

    // Delete all of the permanent text (e.g. press Backspace).
    const input = searchbox.$.input.inputElement;
    input.value = '';
    input.dispatchEvent(new InputEvent(
        'input',
        {inputType: 'deleteContentBackward', bubbles: true, composed: true}));
    await microtasksFinished();

    // Like the Views omnibox, the dropdown stays open with the same matches,
    // without stopping or querying autocomplete again.
    assertTrue(searchbox.dropdownIsVisible);
    assertDeepEquals(['dogs', 'birds'], getMatchTexts());
    assertEquals(1, handler.getCallCount('onInputCleared'));
    // The sequence number of the input state.
    assertEquals(5, handler.getArgs('onInputCleared')[0]);
    assertEquals(0, testProxy.handler.getCallCount('stopAutocomplete'));
    assertEquals(0, testProxy.handler.getCallCount('queryAutocomplete'));
    assertEquals(zeroSuggestQueryId, searchbox.activeQueryId);

    // Further updates of the zero-prefix query are still shown, but a default
    // match doesn't restore the deleted text.
    testProxy.page.autocompleteResultChanged(createAutocompleteResult({
      queryId: zeroSuggestQueryId,
      input: url,
      matches: [
        createSearchMatch({allowedToBeDefaultMatch: true, fillIntoEdit: url}),
        ...zeroSuggestMatches,
      ],
    }));
    await microtasksFinished();
    assertTrue(searchbox.dropdownIsVisible);
    assertDeepEquals([url, 'dogs', 'birds'], getMatchTexts());
    assertEquals('', input.value);
  });

  test('ClearingPermanentTextKeepsPendingZeroSuggest', async () => {
    // Focus the omnibox on a search results page, but delete all of the
    // permanent text before the zero-prefix suggestions arrive.
    const url = 'https://www.google.com/search?q=cats';
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      sequenceNumber: 5,
      text: url,
      selection: {start: 0, end: url.length},
      fullUrl: url,
      permanentDisplayText: url,
      isFocused: true,
      matchesUpdate: MatchesUpdate.kQueryZps,
    }));
    await microtasksFinished();
    const zeroSuggestQueryId = searchbox.activeQueryId;
    assertFalse(searchbox.dropdownIsVisible);
    testProxy.handler.reset();

    const input = searchbox.$.input.inputElement;
    input.value = '';
    input.dispatchEvent(new InputEvent(
        'input',
        {inputType: 'deleteContentBackward', bubbles: true, composed: true}));
    await microtasksFinished();

    // Like the Views omnibox, the pending zero-prefix query isn't stopped or
    // issued again.
    assertEquals(0, testProxy.handler.getCallCount('stopAutocomplete'));
    assertEquals(0, testProxy.handler.getCallCount('queryAutocomplete'));
    assertEquals(zeroSuggestQueryId, searchbox.activeQueryId);

    // Its suggestions are shown once they arrive.
    testProxy.page.autocompleteResultChanged(createAutocompleteResult({
      queryId: zeroSuggestQueryId,
      input: url,
      matches: [createSearchMatch({fillIntoEdit: 'dogs'})],
    }));
    await microtasksFinished();
    assertTrue(searchbox.dropdownIsVisible);
    assertEquals('', input.value);
  });

  test('ClearingPermanentTextWithDropdownClosedQueriesZps', async () => {
    // Focus the omnibox on a web page whose zero-prefix query has finished
    // without showing any suggestions, so the dropdown is closed.
    const url = 'https://example.com/page';
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      sequenceNumber: 5,
      text: url,
      selection: {start: 0, end: url.length},
      fullUrl: url,
      permanentDisplayText: url,
      isFocused: true,
    }));
    await microtasksFinished();
    assertFalse(searchbox.dropdownIsVisible);
    handler.reset();
    testProxy.handler.reset();

    // Delete all of the permanent text (e.g. press Backspace).
    const input = searchbox.$.input.inputElement;
    input.value = '';
    input.dispatchEvent(new InputEvent(
        'input',
        {inputType: 'deleteContentBackward', bubbles: true, composed: true}));
    await microtasksFinished();

    // Like `OmniboxEditModel::StartZeroSuggestRequest()` for the Views
    // omnibox, this queries on-clobber zero-prefix suggestions for the page.
    assertEquals(1, testProxy.handler.getCallCount('queryAutocomplete'));
    const [, , queryText, , , , isOnFocus] =
        testProxy.handler.getArgs('queryAutocomplete')[0];
    assertEquals('', queryText);
    assertTrue(isOnFocus);
    // The backend is told that the input was cleared, with the sequence number
    // of the input state set above.
    assertEquals(1, handler.getCallCount('onInputCleared'));
    assertEquals(5, handler.getArgs('onInputCleared')[0]);

    // Its suggestions are shown once they arrive, with the input still empty.
    testProxy.page.autocompleteResultChanged(createAutocompleteResult({
      queryId: searchbox.activeQueryId,
      input: '',
      matches: [createSearchMatch({fillIntoEdit: 'related to this page'})],
    }));
    await microtasksFinished();
    assertTrue(searchbox.dropdownIsVisible);
    assertEquals('', input.value);
  });

  test('ClearingUserTextQueriesAutocomplete', async () => {
    // Focus the omnibox on the New Tab Page and type some text.
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      sequenceNumber: 5,
      isFocused: true,
    }));
    await microtasksFinished();
    const input = searchbox.$.input.inputElement;
    input.value = 'hello world';
    input.setSelectionRange(11, 11);
    input.dispatchEvent(new InputEvent(
        'input', {inputType: 'insertText', bubbles: true, composed: true}));
    await microtasksFinished();
    testProxy.page.autocompleteResultChanged(createAutocompleteResult({
      queryId: searchbox.activeQueryId,
      input: 'hello world',
      matches: [createSearchMatch()],
    }));
    await microtasksFinished();
    assertTrue(searchbox.dropdownIsVisible);
    handler.reset();
    testProxy.handler.reset();

    // Select all of the typed text and delete it.
    input.value = '';
    input.setSelectionRange(0, 0);
    input.dispatchEvent(new InputEvent(
        'input',
        {inputType: 'deleteContentBackward', bubbles: true, composed: true}));
    await microtasksFinished();

    // Like the Views omnibox, autocomplete runs for the empty input. It isn't
    // a zero-prefix query, and the result isn't cleared.
    assertEquals(1, handler.getCallCount('onInputCleared'));
    assertEquals(0, testProxy.handler.getCallCount('stopAutocomplete'));
    assertEquals(1, testProxy.handler.getCallCount('queryAutocomplete'));
    const [, , queriedInput, , , , isOnFocus] =
        testProxy.handler.getArgs('queryAutocomplete')[0];
    assertEquals('', queriedInput);
    assertFalse(isOnFocus);

    // A result without matches closes the dropdown if it doesn't allow showing
    // the "+" button (e.g. the "Show AI Mode button" setting is off).
    testProxy.page.autocompleteResultChanged(createAutocompleteResult({
      queryId: searchbox.activeQueryId,
      input: '',
      matches: [],
      showPopupWithoutMatches: false,
    }));
    await microtasksFinished();
    assertFalse(searchbox.dropdownIsVisible);
  });

  test('CuttingAllTextQueriesAutocomplete', async () => {
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      sequenceNumber: 8,
      text: 'hello',
      selection: {start: 0, end: 5},
      isFocused: true,
    }));
    await microtasksFinished();
    testProxy.handler.reset();

    searchbox.$.input.dispatchEvent(new ClipboardEvent(
        'cut', {bubbles: true, cancelable: true, composed: true}));
    await microtasksFinished();

    // Like deleting all of the text, cutting it queries autocomplete for the
    // empty input, so that the dropdown can still show the "+" button.
    assertEquals('', searchbox.$.input.inputElement.value);
    assertEquals(0, testProxy.handler.getCallCount('stopAutocomplete'));
    assertEquals(1, testProxy.handler.getCallCount('queryAutocomplete'));
    const [, , queriedInput, , , , isOnFocus] =
        testProxy.handler.getArgs('queryAutocomplete')[0];
    assertEquals('', queriedInput);
    assertFalse(isOnFocus);
  });

  test('ClearingUserTextBeforeInputStateClearsMatches', async () => {
    // Type some text and delete it before the initial input state arrives.
    const input = searchbox.$.input.inputElement;
    input.value = 'a';
    input.dispatchEvent(new InputEvent(
        'input', {inputType: 'insertText', bubbles: true, composed: true}));
    await microtasksFinished();
    input.value = '';
    input.dispatchEvent(new InputEvent(
        'input',
        {inputType: 'deleteContentBackward', bubbles: true, composed: true}));
    await microtasksFinished();

    // Like typed text, the empty input isn't queried yet.
    assertEquals(0, testProxy.handler.getCallCount('queryAutocomplete'));
    assertEquals(1, testProxy.handler.getCallCount('stopAutocomplete'));
  });

  test('SetInputState_ExecutesDeferredFocusOnVisibilityChange', async () => {
    Object.defineProperty(
        document, 'visibilityState', {value: 'hidden', configurable: true});

    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: 'test',
      selection: {start: 0, end: 4},
      isFocused: true,
    }));
    await microtasksFinished();

    const input = searchbox.$.input.inputElement;
    input.blur();
    assertFalse(searchbox.shadowRoot.activeElement === searchbox.$.input);

    Object.defineProperty(
        document, 'visibilityState', {value: 'visible', configurable: true});
    document.dispatchEvent(new Event('visibilitychange'));
    await microtasksFinished();

    assertEquals(searchbox.$.input, searchbox.shadowRoot.activeElement);
  });

  // Verifies that when `setFocus(true)` IPC is received while
  // `document.visibilityState` is hidden, focus is deferred
  // until `visibilitychange` occurs.
  test('SetFocus_ExecutesDeferredFocusOnVisibilityChange', async () => {
    Object.defineProperty(
        document, 'visibilityState', {value: 'hidden', configurable: true});

    // Trigger dedicated `setFocus` IPC while document is hidden.
    callbackRouter.setFocus(true, false, false, /*showFullUrl=*/ false);
    await microtasksFinished();

    assertFalse(searchbox.shadowRoot.activeElement === searchbox.$.input);

    // Make visible and dispatch `visibilitychange` event.
    Object.defineProperty(
        document, 'visibilityState', {value: 'visible', configurable: true});
    document.dispatchEvent(new Event('visibilitychange'));
    await microtasksFinished();

    // Verify focus occurred.
    assertEquals(searchbox.$.input, searchbox.shadowRoot.activeElement);
  });

  test('SetFocus_PreservesSelectionRange', async () => {
    const testUrl = 'https://example.com';
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: testUrl,
      selection: {start: 8, end: 15},
      userInputInProgress: false,
      isFocused: true,
      matchesUpdate: MatchesUpdate.kDefault,
    }));
    await microtasksFinished();

    const input = searchbox.getInputElement().inputElement;
    assertEquals(8, input.selectionStart);
    assertEquals(15, input.selectionEnd);

    // Trigger dedicated `setFocus` IPC (e.g. refocusing or clicking top
    // chrome).
    callbackRouter.setFocus(
        true, /*queryZps=*/ false, /*selectAll=*/ false,
        /*showFullUrl=*/ false);
    await microtasksFinished();

    // Verify existing sub-selection range is preserved and not clobbered to
    // select-all.
    assertEquals(searchbox.$.input, searchbox.shadowRoot.activeElement);
    assertEquals(8, input.selectionStart);
    assertEquals(15, input.selectionEnd);
  });

  test('SetFocus_SelectAllWhenRequested', async () => {
    const testUrl = 'https://example.com';
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: testUrl,
      selection: {start: 8, end: 15},
      userInputInProgress: false,
      isFocused: true,
      matchesUpdate: MatchesUpdate.kDefault,
    }));
    await microtasksFinished();

    const input = searchbox.getInputElement().inputElement;
    assertEquals(8, input.selectionStart);
    assertEquals(15, input.selectionEnd);

    // Trigger dedicated `setFocus` IPC with selectAll = true.
    callbackRouter.setFocus(
        true, /*queryZps=*/ false, /*selectAll=*/ true, /*showFullUrl=*/ false);
    await microtasksFinished();

    // Verify all text is selected.
    assertEquals(searchbox.$.input, searchbox.shadowRoot.activeElement);
    assertEquals(0, input.selectionStart);
    assertEquals(testUrl.length, input.selectionEnd);
  });

  test('SetFocus_ShowFullUrlUnelidesThenSelectsAll', async () => {
    const displayUrl = 'example.com';
    const fullUrl = 'https://www.example.com/';
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: displayUrl,
      fullUrl: fullUrl,
      permanentDisplayText: displayUrl,
      selection: {start: 0, end: displayUrl.length},
      userInputInProgress: false,
      isFocused: true,
      matchesUpdate: MatchesUpdate.kDefault,
    }));
    await microtasksFinished();

    const input = searchbox.getInputElement().inputElement;
    assertEquals(displayUrl, input.value);

    // Trigger dedicated `setFocus` IPC with showFullUrl = true (Ctrl+L /
    // Cmd+L from outside the WebUI): the URL unelides, then all of it is
    // selected.
    callbackRouter.setFocus(
        true, /*queryZps=*/ false, /*selectAll=*/ true,
        /*showFullUrl=*/ true);
    await microtasksFinished();

    assertEquals(searchbox.$.input, searchbox.shadowRoot.activeElement);
    assertEquals(fullUrl, input.value);
    assertEquals(0, input.selectionStart);
    assertEquals(fullUrl.length, input.selectionEnd);
  });

  test('SetFocus_RequeriesZpsWhenSteadyStateAndDropdownClosed', async () => {
    const testUrl = 'https://example.com';
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: testUrl,
      selection: {start: 0, end: testUrl.length},
      userInputInProgress: false,
      isFocused: true,
      matchesUpdate: MatchesUpdate.kDefault,
    }));
    await microtasksFinished();

    searchbox.clearAutocompleteMatches();
    assertFalse(searchbox.dropdownIsVisible);
    testProxy.handler.resetResolver('queryAutocomplete');

    callbackRouter.setFocus(
        true, /*queryZps=*/ true, /*selectAll=*/ false, /*showFullUrl=*/ false);
    await microtasksFinished();

    const input = searchbox.getInputElement().inputElement;
    assertEquals(searchbox.$.input, searchbox.shadowRoot.activeElement);
    assertEquals(0, input.selectionStart);
    assertEquals(testUrl.length, input.selectionEnd);
    assertEquals(1, testProxy.handler.getCallCount('queryAutocomplete'));
    const [, , queryText, , , , isOnFocus] =
        testProxy.handler.getArgs('queryAutocomplete')[0];
    assertEquals(testUrl, queryText);
    assertTrue(isOnFocus);
  });

  test('SetFocus_DoesNotRequeryZpsWhenUserInputInProgress', async () => {
    const draftQuery = 'chrome';
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: draftQuery,
      selection: {start: 0, end: draftQuery.length},
      userInputInProgress: true,
      isFocused: true,
      matchesUpdate: MatchesUpdate.kDefault,
    }));
    await microtasksFinished();

    searchbox.dropdownIsVisible = true;
    testProxy.handler.resetResolver('queryAutocomplete');

    callbackRouter.setFocus(
        true, /*queryZps=*/ true, /*selectAll=*/ false, /*showFullUrl=*/ false);
    await microtasksFinished();

    const input = searchbox.getInputElement().inputElement;
    assertEquals(searchbox.$.input, searchbox.shadowRoot.activeElement);
    assertEquals(0, input.selectionStart);
    assertEquals(draftQuery.length, input.selectionEnd);
    assertEquals(0, testProxy.handler.getCallCount('queryAutocomplete'));
  });

  test('SetFocus_DoesNotRequeryZpsWhenDropdownAlreadyOpen', async () => {
    const testUrl = 'https://example.com';
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: testUrl,
      selection: {start: 0, end: testUrl.length},
      userInputInProgress: false,
      isFocused: true,
      matchesUpdate: MatchesUpdate.kDefault,
    }));
    await microtasksFinished();

    searchbox.dropdownIsVisible = true;
    testProxy.handler.resetResolver('queryAutocomplete');

    callbackRouter.setFocus(
        true, /*queryZps=*/ true, /*selectAll=*/ false, /*showFullUrl=*/ false);
    await microtasksFinished();

    const input = searchbox.getInputElement().inputElement;
    assertEquals(searchbox.$.input, searchbox.shadowRoot.activeElement);
    assertEquals(0, input.selectionStart);
    assertEquals(testUrl.length, input.selectionEnd);
    assertEquals(0, testProxy.handler.getCallCount('queryAutocomplete'));
  });

  test('SetFocus_DoesNotQueryZpsWhenQueryZpsIsFalse', async () => {
    const testUrl = 'https://example.com';
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text: testUrl,
      selection: {start: 0, end: testUrl.length},
      userInputInProgress: false,
      isFocused: true,
      matchesUpdate: MatchesUpdate.kDefault,
    }));
    await microtasksFinished();

    searchbox.clearAutocompleteMatches();
    assertFalse(searchbox.dropdownIsVisible);
    testProxy.handler.resetResolver('queryAutocomplete');

    callbackRouter.setFocus(
        true, /*queryZps=*/ false, /*selectAll=*/ false,
        /*showFullUrl=*/ false);
    await microtasksFinished();

    const input = searchbox.getInputElement().inputElement;
    assertEquals(searchbox.$.input, searchbox.shadowRoot.activeElement);
    assertEquals(0, input.selectionStart);
    assertEquals(testUrl.length, input.selectionEnd);
    assertEquals(0, testProxy.handler.getCallCount('queryAutocomplete'));
  });

  test('RequestsAndAppliesInitialInputStateOnConnected', async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    const testText = 'chrome://version';

    // Mock `handler.requestInputState()` to simulate C++ responding with
    // initial state.
    handler.requestInputState = () => {
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        text: testText,
        selection: {start: 0, end: testText.length},
        isFocused: true,
        permanentDisplayText: testText,
      }));
    };

    // Attach searchbox to DOM.
    const newSearchbox = document.createElement('omnibox-popup-searchbox');
    document.body.appendChild(newSearchbox);
    await microtasksFinished();

    // Verify `requestInputState()` was called once and DOM input was populated.
    assertEquals(1, handler.getCallCount('requestInputState'));
    const input = newSearchbox.$.input.inputElement;
    assertEquals(testText, input.value);
    assertEquals(0, input.selectionStart);
    assertEquals(testText.length, input.selectionEnd);
  });

  test('HandlesPastePlainText', async () => {
    const dataTransfer = new DataTransfer();
    dataTransfer.setData('text/plain', 'javascript:alert(1)\nhello world');
    const pasteEvent = new ClipboardEvent('paste', {
      clipboardData: dataTransfer,
      cancelable: true,
    });

    searchbox.$.input.dispatchEvent(pasteEvent);
    await microtasksFinished();

    assertTrue(pasteEvent.defaultPrevented);
    assertEquals('alert(1) hello world', searchbox.$.input.inputElement.value);
  });

  test('HandlesPasteBookmarkFormat', async () => {
    const dataTransfer = new DataTransfer();
    dataTransfer.setData(
        'text/x-moz-url', 'https://example.com\nExample Title');
    const pasteEvent = new ClipboardEvent('paste', {
      clipboardData: dataTransfer,
      cancelable: true,
    });

    searchbox.$.input.dispatchEvent(pasteEvent);
    await microtasksFinished();

    assertTrue(pasteEvent.defaultPrevented);
    assertEquals('https://example.com', searchbox.$.input.inputElement.value);
  });

  test('HandlesPasteAtEndScrollsToEnd', async () => {
    const longText = 'a'.repeat(200);
    const dataTransfer = new DataTransfer();
    dataTransfer.setData('text/plain', longText);
    const pasteEvent = new ClipboardEvent('paste', {
      clipboardData: dataTransfer,
      cancelable: true,
    });

    const inputElement = searchbox.$.input.inputElement;
    searchbox.$.input.dispatchEvent(pasteEvent);
    await microtasksFinished();

    assertTrue(pasteEvent.defaultPrevented);
    assertEquals(longText, inputElement.value);
    assertEquals(longText.length, inputElement.selectionStart);
    assertEquals(longText.length, inputElement.selectionEnd);
    // Verify scroll position was adjusted to show cursor at the end.
    // The browser clamps scrollLeft to max (scrollWidth - clientWidth).
    // scrollLeft can be fractional while scrollWidth and clientWidth are
    // rounded.
    assertTrue(
        Math.abs(
            inputElement.scrollLeft -
            (inputElement.scrollWidth - inputElement.clientWidth)) <= 1);
  });

  test('SetInputStateScrollsBackToTextStart', async () => {
    const text = 'abcdefghij'.repeat(40);
    const input = searchbox.$.input.inputElement;
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text,
      selection: {start: text.length, end: text.length},
      isFocused: true,
    }));
    await microtasksFinished();
    assertTrue(input.scrollLeft > 0);

    // A drag in the unfocused native omnibox over the start of its text, which
    // it showed unscrolled.
    const end = 20;
    assertTrue(
        getTextOffsetFromStart(input, end) + 1 < getVisibleTextWidth(input));
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      sequenceNumber: 2,
      text,
      selection: {start: 5, end},
      isFocused: true,
    }));
    await microtasksFinished();

    assertEquals(5, input.selectionStart);
    assertEquals(end, input.selectionEnd);
    assertEquals(0, input.scrollLeft);
  });

  test('SetInputStateKeepsCaretInViewOnFirstFocus', async () => {
    // The first handoff from native Views focuses the input and applies the
    // range in the same update. The range is a drag to the end of the text,
    // which the native omnibox scrolled to follow.
    const text = 'abcdefghij'.repeat(80);
    const input = searchbox.$.input.inputElement;
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text,
      selection: {start: 5, end: text.length},
      isFocused: true,
    }));
    await microtasksFinished();

    assertEquals(5, input.selectionStart);
    assertEquals(text.length, input.selectionEnd);
    assertTrue(input.scrollLeft > 0);
    assertTextOffsetVisible(input, text.length);
  });

  test('SetInputStateScrollsToSelection', async () => {
    const text = 'abcdefghij'.repeat(40);
    const input = searchbox.$.input.inputElement;
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text,
      selection: {start: 0, end: 0},
      isFocused: true,
    }));
    await microtasksFinished();
    assertTrue(input.scrollWidth > input.clientWidth);
    assertEquals(0, input.scrollLeft);

    // A range that starts past the first screenful of text, with the caret
    // (`end`) after the anchor (`start`) as after a left-to-right drag.
    const start = text.length - 20;
    const end = text.length - 10;
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      sequenceNumber: 2,
      text,
      selection: {start, end},
      isFocused: true,
    }));
    await microtasksFinished();

    assertEquals(start, input.selectionStart);
    assertEquals(end, input.selectionEnd);
    assertTextOffsetVisible(input, start);
    assertTextOffsetVisible(input, end);
    // Scroll only as far as the selection needs.
    assertTrue(input.scrollLeft < input.scrollWidth - input.clientWidth);
    // That is, just far enough to show the caret (and its 1px) at the end of
    // the visible text, which the AIM button padding doesn't count towards.
    assertFalse(isVisible(searchbox.$.composeButton));
    const caretRight =
        getTextOffsetFromStart(input, end) + 1 - input.scrollLeft;
    assertTrue(
        Math.abs(getVisibleTextWidth(input) - caretRight) <= 1,
        `caret at ${caretRight}px, visible width ${
            getVisibleTextWidth(input)}px`);
  });

  test('SetInputStateKeepsCaretOfWideSelectionInView', async () => {
    const text = 'abcdefghij'.repeat(80);
    const input = searchbox.$.input.inputElement;
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text,
      selection: {start: 0, end: 0},
      isFocused: true,
    }));
    await microtasksFinished();
    assertEquals(0, input.scrollLeft);

    // A left-to-right drag across more text than fits in the input, as the
    // native omnibox allows by scrolling to follow the drag.
    const start = 100;
    const end = text.length - 10;
    assertTrue(
        getTextOffsetFromStart(input, end) -
            getTextOffsetFromStart(input, start) >
        getVisibleTextWidth(input));
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      sequenceNumber: 2,
      text,
      selection: {start, end},
      isFocused: true,
    }));
    await microtasksFinished();

    assertEquals(start, input.selectionStart);
    assertEquals(end, input.selectionEnd);
    // The caret stays in view, as in the native omnibox, so the selection
    // start can't be.
    assertTextOffsetVisible(input, end);
    assertTrue(getTextOffsetFromStart(input, start) < input.scrollLeft - 1);
  });

  test('SetInputStateKeepsBackwardSelection', async () => {
    const text = 'abcdefghij'.repeat(40);
    const input = searchbox.$.input.inputElement;
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text,
      selection: {start: text.length, end: text.length},
      isFocused: true,
    }));
    await microtasksFinished();
    assertTrue(input.scrollLeft > 0);

    // A right-to-left range near the start. The caret (`end`) comes before the
    // anchor (`start`), as in a native `gfx::Range`.
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      sequenceNumber: 2,
      text,
      selection: {start: 15, end: 5},
      isFocused: true,
    }));
    await microtasksFinished();

    assertEquals(5, input.selectionStart);
    assertEquals(15, input.selectionEnd);
    assertEquals('backward', input.selectionDirection);
    assertEquals(0, input.scrollLeft);
  });

  test('SetInputStateScrollsFocusedSelectAllToTextStart', async () => {
    const text = 'abcdefghij'.repeat(80);
    const input = searchbox.$.input.inputElement;
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text,
      selection: {start: text.length, end: text.length},
      isFocused: true,
    }));
    await microtasksFinished();
    assertTrue(input.scrollLeft > 0);

    // A native select-all, which is right-to-left so the start stays in view.
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      sequenceNumber: 2,
      text,
      selection: {start: text.length, end: 0},
      isFocused: true,
    }));
    await microtasksFinished();

    assertEquals(0, input.selectionStart);
    assertEquals(text.length, input.selectionEnd);
    assertEquals(0, input.scrollLeft);
  });

  test('SetInputStateDoesNotScrollVisibleSelection', async () => {
    const text = 'abcdefghij'.repeat(40);
    const input = searchbox.$.input.inputElement;
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      text,
      selection: {start: 0, end: 0},
      isFocused: true,
    }));
    await microtasksFinished();
    assertEquals(0, input.scrollLeft);

    callbackRouter.setInputState(createDefaultOmniboxInputState({
      sequenceNumber: 2,
      text,
      selection: {start: 2, end: 8},
      isFocused: true,
    }));
    await microtasksFinished();

    assertEquals(2, input.selectionStart);
    assertEquals(8, input.selectionEnd);
    assertEquals(0, input.scrollLeft);
  });

  test('HandlesCopy', async () => {
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      sequenceNumber: 7,
      text: 'hello world',
      selection: {start: 0, end: 11},
      isFocused: true,
    }));
    await microtasksFinished();
    handler.reset();

    const copyEvent = new ClipboardEvent('copy', {
      bubbles: true,
      cancelable: true,
      composed: true,
    });

    searchbox.$.input.dispatchEvent(copyEvent);
    await microtasksFinished();

    assertTrue(copyEvent.defaultPrevented);
    assertEquals(1, handler.getCallCount('onCutOrCopy'));
    const [sequenceNumber, isCut, fullText, selection] =
        handler.getArgs('onCutOrCopy')[0];
    assertEquals(7, sequenceNumber);
    assertFalse(isCut);
    assertEquals('hello world', fullText);
    assertEquals(0, selection.start);
    assertEquals(11, selection.end);
  });

  test('HandlesCut', async () => {
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      sequenceNumber: 8,
      text: 'hello world',
      selection: {start: 0, end: 5},
      isFocused: true,
    }));
    await microtasksFinished();
    handler.reset();

    const cutEvent = new ClipboardEvent('cut', {
      bubbles: true,
      cancelable: true,
      composed: true,
    });

    searchbox.$.input.dispatchEvent(cutEvent);
    await microtasksFinished();

    assertTrue(cutEvent.defaultPrevented);
    assertEquals(1, handler.getCallCount('onCutOrCopy'));
    const [sequenceNumber, isCut, fullText, selection] =
        handler.getArgs('onCutOrCopy')[0];
    assertEquals(8, sequenceNumber);
    assertTrue(isCut);
    assertEquals('hello world', fullText);
    assertEquals(0, selection.start);
    assertEquals(5, selection.end);

    // Verify local input element was updated to remaining text (" world")
    // and caret moved to start of cut position (0, 0).
    const input = searchbox.$.input.inputElement;
    assertEquals(' world', input.value);
    assertEquals(0, input.selectionStart);
    assertEquals(0, input.selectionEnd);

    // Verify Undo restores the cut text and re-selects it.
    input.dispatchEvent(new InputEvent('beforeinput', {
      inputType: 'historyUndo',
      bubbles: true,
      cancelable: true,
      composed: true,
    }));
    await microtasksFinished();
    assertEquals('hello world', input.value);
    assertEquals(0, input.selectionStart);
    assertEquals(5, input.selectionEnd);

    // Verify Redo re-cuts the text.
    input.dispatchEvent(new InputEvent('beforeinput', {
      inputType: 'historyRedo',
      bubbles: true,
      cancelable: true,
      composed: true,
    }));
    await microtasksFinished();
    assertEquals(' world', input.value);
    assertEquals(0, input.selectionStart);
    assertEquals(0, input.selectionEnd);
  });

  test('CutUndoRedoAfterPaste', async () => {
    // Start with empty input.
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      sequenceNumber: 9,
      text: '',
      selection: {start: 0, end: 0},
      isFocused: true,
    }));
    await microtasksFinished();
    handler.reset();

    const input = searchbox.$.input.inputElement;

    // Paste "hello world".
    const dataTransfer = new DataTransfer();
    dataTransfer.setData('text/plain', 'hello world');
    const pasteEvent = new ClipboardEvent('paste', {
      clipboardData: dataTransfer,
      cancelable: true,
      bubbles: true,
      composed: true,
    });
    searchbox.$.input.dispatchEvent(pasteEvent);
    await microtasksFinished();
    assertEquals('hello world', input.value);

    // Select "world" (indices 6 to 11).
    input.setSelectionRange(6, 11);

    // Cut "world".
    const cutEvent = new ClipboardEvent('cut', {
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    searchbox.$.input.dispatchEvent(cutEvent);
    await microtasksFinished();
    assertEquals('hello ', input.value);
    assertEquals(6, input.selectionStart);
    assertEquals(6, input.selectionEnd);

    // Undo should restore the cut text ("world") instead of undoing paste
    // (which would have cleared the input).
    input.dispatchEvent(new InputEvent('beforeinput', {
      inputType: 'historyUndo',
      bubbles: true,
      cancelable: true,
      composed: true,
    }));
    await microtasksFinished();
    assertEquals('hello world', input.value);
    assertEquals(6, input.selectionStart);
    assertEquals(11, input.selectionEnd);

    // Undoing again should undo the paste, returning to empty string.
    input.dispatchEvent(new InputEvent('beforeinput', {
      inputType: 'historyUndo',
      bubbles: true,
      cancelable: true,
      composed: true,
    }));
    await microtasksFinished();
    assertEquals('', input.value);

    // Redo should restore pasted text "hello world".
    input.dispatchEvent(new InputEvent('beforeinput', {
      inputType: 'historyRedo',
      bubbles: true,
      cancelable: true,
      composed: true,
    }));
    await microtasksFinished();
    assertEquals('hello world', input.value);

    // Redoing again should re-apply the cut ("hello ").
    input.dispatchEvent(new InputEvent('beforeinput', {
      inputType: 'historyRedo',
      bubbles: true,
      cancelable: true,
      composed: true,
    }));
    await microtasksFinished();
    assertEquals('hello ', input.value);
    assertEquals(6, input.selectionStart);
    assertEquals(6, input.selectionEnd);
  });

  // Focuses the empty input (as on the NTP), shows zero-prefix suggestions and
  // arrows down to preview the first one, `fillIntoEdit`, in the input.
  async function previewFirstZeroSuggestMatch(fillIntoEdit: string) {
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      isFocused: true,
      matchesUpdate: MatchesUpdate.kQueryZps,
    }));
    await microtasksFinished();
    testProxy.page.autocompleteResultChanged(createAutocompleteResult({
      queryId: searchbox.activeQueryId,
      input: '',
      matches: [
        createSearchMatch({fillIntoEdit}),
        createSearchMatch({fillIntoEdit: 'news'}),
      ],
    }));
    await microtasksFinished();
    assertTrue(searchbox.dropdownIsVisible);

    searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
      bubbles: true,
      cancelable: true,
      key: 'ArrowDown',
    }));
    await microtasksFinished();
    assertEquals(fillIntoEdit, searchbox.$.input.inputElement.value);
  }

  test('CutPartOfPreviewedMatch', async () => {
    await previewFirstZeroSuggestMatch('weather today');
    handler.reset();

    // Select "today" and cut it.
    const input = searchbox.$.input.inputElement;
    input.setSelectionRange(8, 13);
    const cutEvent = new ClipboardEvent('cut', {
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    searchbox.$.input.dispatchEvent(cutEvent);
    await microtasksFinished();

    assertTrue(cutEvent.defaultPrevented);
    assertEquals(1, handler.getCallCount('onCutOrCopy'));
    const [, isCut, fullText, selection] = handler.getArgs('onCutOrCopy')[0];
    assertTrue(isCut);
    assertEquals('weather today', fullText);
    assertEquals(8, selection.start);
    assertEquals(13, selection.end);

    // Only the selected text is cut, rather than the whole input.
    assertEquals('weather ', input.value);
    assertEquals(8, input.selectionStart);
    assertEquals(8, input.selectionEnd);

    // Undo restores the cut text and re-selects it.
    input.dispatchEvent(new InputEvent('beforeinput', {
      inputType: 'historyUndo',
      bubbles: true,
      cancelable: true,
      composed: true,
    }));
    await microtasksFinished();
    assertEquals('weather today', input.value);
    assertEquals(8, input.selectionStart);
    assertEquals(13, input.selectionEnd);
  });

  test('PasteOverPartOfPreviewedMatch', async () => {
    await previewFirstZeroSuggestMatch('weather today');

    // Select "today" and paste over it.
    const input = searchbox.$.input.inputElement;
    input.setSelectionRange(8, 13);
    const dataTransfer = new DataTransfer();
    dataTransfer.setData('text/plain', 'tomorrow');
    const pasteEvent = new ClipboardEvent('paste', {
      clipboardData: dataTransfer,
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    searchbox.$.input.dispatchEvent(pasteEvent);
    await microtasksFinished();

    assertTrue(pasteEvent.defaultPrevented);
    assertEquals('weather tomorrow', input.value);
    assertEquals(16, input.selectionStart);
    assertEquals(16, input.selectionEnd);

    // Undo restores the replaced text and re-selects it.
    input.dispatchEvent(new InputEvent('beforeinput', {
      inputType: 'historyUndo',
      bubbles: true,
      cancelable: true,
      composed: true,
    }));
    await microtasksFinished();
    assertEquals('weather today', input.value);
    assertEquals(8, input.selectionStart);
    assertEquals(13, input.selectionEnd);
  });

  test('UndoAfterCutOfPreviewedMatchStepsBackThroughTyping', async () => {
    const input = searchbox.$.input.inputElement;
    input.focus();
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      isFocused: true,
    }));
    await microtasksFinished();

    // Type "hello", one character at a time.
    for (let i = 1; i <= 'hello'.length; i++) {
      input.value = 'hello'.substring(0, i);
      input.setSelectionRange(i, i);
      input.dispatchEvent(
          new InputEvent('input', {bubbles: true, composed: true}));
      await microtasksFinished();
    }

    // Arrow down to preview the non-default match "hello world".
    testProxy.page.autocompleteResultChanged(createAutocompleteResult({
      queryId: searchbox.activeQueryId,
      input: 'hello',
      matches: [
        createSearchMatch(
            {allowedToBeDefaultMatch: true, fillIntoEdit: 'hello'}),
        createSearchMatch({fillIntoEdit: 'hello world'}),
      ],
    }));
    await microtasksFinished();
    searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
      bubbles: true,
      cancelable: true,
      key: 'ArrowDown',
    }));
    await microtasksFinished();
    assertEquals('hello world', input.value);

    // Select "hello " and cut it.
    input.setSelectionRange(0, 6);
    searchbox.$.input.dispatchEvent(new ClipboardEvent(
        'cut', {bubbles: true, cancelable: true, composed: true}));
    await microtasksFinished();
    assertEquals('world', input.value);

    // Each undo steps back one edit: the cut, then the previewed match, then
    // the typing, back to the initial empty text.
    const undo = async () => {
      input.dispatchEvent(new InputEvent('beforeinput', {
        inputType: 'historyUndo',
        bubbles: true,
        cancelable: true,
        composed: true,
      }));
      await microtasksFinished();
    };
    await undo();
    assertEquals('hello world', input.value);
    assertEquals(0, input.selectionStart);
    assertEquals(6, input.selectionEnd);
    await undo();
    assertEquals('hello', input.value);
    await undo();
    assertEquals('', input.value);
    await undo();
    assertEquals('', input.value);
  });

  test('WordDeletionUndoRedo', async () => {
    searchbox.$.input.focus();
    const inputEl = searchbox.$.input.inputElement;

    // Baseline text: "hello world" with caret at index 11.
    inputEl.value = 'hello world';
    inputEl.setSelectionRange(11, 11);
    searchbox.$.input.fire(
        'searchbox-input-text-updated',
        {value: 'hello world', previousText: '', isComposing: false});
    await microtasksFinished();

    // User performs word deletion (Alt/Ctrl + Backspace): text becomes "hello
    // ", cursor moves to 6.
    inputEl.value = 'hello ';
    inputEl.selectionStart = 6;
    inputEl.selectionEnd = 6;
    searchbox.$.input.fire('searchbox-input-text-updated', {
      value: 'hello ',
      previousText: 'hello world',
      isComposing: false,
    });
    await microtasksFinished();
    assertEquals('hello ', inputEl.value);

    // Trigger Undo. The deleted word "world" should be restored AND selected
    // (6..11).
    inputEl.dispatchEvent(new InputEvent('beforeinput', {
      inputType: 'historyUndo',
      bubbles: true,
      composed: true,
      cancelable: true,
    }));
    await microtasksFinished();
    assertEquals('hello world', inputEl.value);
    assertEquals(6, inputEl.selectionStart);
    assertEquals(11, inputEl.selectionEnd);
  });

  test('StripSchemasUnsafeForPaste', () => {
    const testCases: Array<{input: string, expected: string}> = [
      // Safe query.
      {input: ' \x01 ', expected: ' \x01 '},
      // Safe URL.
      {
        input: 'http://www.google.com?q=javascript:alert(0)',
        expected: 'http://www.google.com?q=javascript:alert(0)',
      },
      // Safe query.
      {input: 'JavaScript', expected: 'JavaScript'},
      // Unsafe JS URL.
      {input: 'javaScript:', expected: ''},
      // Unsafe JS URL.
      {input: ' javaScript: ', expected: ''},
      // Unsafe JS URL.
      {
        input: 'javAscript:Javascript:javascript',
        expected: 'javascript',
      },
      // Unsafe JS URL.
      {input: 'javAscript:alert(1)', expected: 'alert(1)'},
      // Single strip unsafe.
      {
        input: 'javAscript:javascript:alert(2)',
        expected: 'alert(2)',
      },
      // Single strip unsafe.
      {
        input: 'jaVascript:\njavaScript:\x01 alert(3) \x01',
        expected: 'alert(3) \x01',
      },
      // Leading control chars unsafe.
      {
        input:
            '\x01\x02\x03\x04\x05\x06\x07\x08\x09\x10\x11\x12\x13\x14\x15\x16\x17\x18\x19\u2009JavaScript:alert(4)',
        expected: 'alert(4)',
      },
      // Embedded control characters unsafe.
      {
        input: '\x01\x02javascript:\x03\x04JavaScript:alert(5)',
        expected: 'alert(5)',
      },
    ];

    for (const testCase of testCases) {
      assertEquals(testCase.expected, stripJavascriptSchemas(testCase.input));
    }
  });

  test('SanitizeTextForPaste', () => {
    const testCases: Array<{input: string, expected: string}> = [
      // No whitespace: leave unchanged.
      {input: '', expected: ''},
      {input: 'a', expected: 'a'},
      {input: 'abc', expected: 'abc'},

      // Leading/trailing whitespace: remove.
      {input: ' abc', expected: 'abc'},
      {input: '  \n  abc', expected: 'abc'},
      {input: 'abc ', expected: 'abc'},
      {input: 'abc\t \t', expected: 'abc'},
      {input: '\nabc\n', expected: 'abc'},

      // All whitespace: Convert to single space.
      {input: ' ', expected: ' '},
      {input: '\n', expected: ' '},
      {input: '   ', expected: ' '},
      {input: '\n\n\n', expected: ' '},
      {input: ' \n\t', expected: ' '},

      // Broken URL has newlines stripped.
      {
        input: 'http://www.chromium.org/developers/testing/chromium-\n' +
            'build-infrastructure/tour-of-the-chromium-buildbot',
        expected: 'http://www.chromium.org/developers/testing/' +
            'chromium-build-infrastructure/tour-of-the-chromium-buildbot',
      },

      // Multi-line address is converted to a single-line address.
      {
        input: '1600 Amphitheatre Parkway\nMountain View, CA',
        expected: '1600 Amphitheatre Parkway Mountain View, CA',
      },

      // Line-breaking the JavaScript scheme with no other whitespace results in
      // a dangerous URL that is sanitized by dropping the scheme.
      {input: 'java\r\nscript:alert(0)', expected: 'alert(0)'},

      // Line-breaking the JavaScript scheme with whitespace elsewhere in the
      // string results in a safe string with a space replacing the line break.
      {input: 'java\r\nscript: alert(0)', expected: 'java script: alert(0)'},

      // Unusual URL with multiple internal spaces is preserved as-is.
      {input: 'http://foo.com/a.  b', expected: 'http://foo.com/a.  b'},

      // URL with unicode whitespace is also preserved as-is.
      {input: 'http://foo.com/a\u3000b', expected: 'http://foo.com/a\u3000b'},
    ];

    for (const testCase of testCases) {
      assertEquals(testCase.expected, sanitizeTextForPaste(testCase.input));
    }
  });

  test('SetsPopupSelectionOnSelectionChange', async () => {
    // Initial state: nothing selected.
    assertEquals(-1, searchbox.selection.line);

    // Populate autocomplete result so match index 2 is valid and not out of
    // bounds.
    searchbox.activeQueryId = 0;
    searchbox.lastQueriedInput = '';
    testProxy.page.autocompleteResultChanged(createAutocompleteResult({
      queryId: 0,
      input: '',
      matches: [
        createSearchMatch(),
        createSearchMatch(),
        createSearchMatch(),
      ],
    }));
    await microtasksFinished();

    testProxy.handler.reset();

    // Change selection to a valid match index.
    searchbox.setSelection(
        {line: 2, state: SelectionLineState.kNormal, actionIndex: 0});
    await microtasksFinished();

    // Verify handler was notified with correct selection.
    assertEquals(1, testProxy.handler.getCallCount('setPopupSelection'));
    let args = testProxy.handler.getArgs('setPopupSelection');
    let selection = args[args.length - 1];
    assertEquals(2, selection.line);
    assertEquals(SelectionLineState.kNormal, selection.state);
    assertEquals(0, selection.actionIndex);

    // Reset selection to kDefaultSelection.
    searchbox.setSelection(kDefaultSelection);
    await microtasksFinished();

    // Verify handler was notified with kDefaultSelection (line -1).
    assertEquals(2, testProxy.handler.getCallCount('setPopupSelection'));
    args = testProxy.handler.getArgs('setPopupSelection');
    selection = args[args.length - 1];
    assertEquals(-1, selection.line);
    assertEquals(SelectionLineState.kNormal, selection.state);
    assertEquals(0, selection.actionIndex);
  });

  test('InputWrapperFocusout', async () => {
    // Set input value to match results.
    searchbox.getInputElement().inputElement.value = 'hello';
    searchbox.lastQueriedInput = 'hello';
    searchbox.activeQueryId = 0;

    // Populate results to make dropdown visible.
    testProxy.page.autocompleteResultChanged(createAutocompleteResult({
      input: 'hello',
      matches: [
        createSearchMatch({
          allowedToBeDefaultMatch: true,
          fillIntoEdit: 'hello world',
        }),
      ],
    }));
    await microtasksFinished();
    assertTrue(searchbox.dropdownIsVisible);

    // Focus stays inside wrapper.
    searchbox.$.inputWrapper.dispatchEvent(new FocusEvent('focusout', {
      relatedTarget: searchbox.$.matches,
      bubbles: true,
      composed: true,
    }));
    await microtasksFinished();

    // Verify matches are not cleared and dropdown remains visible.
    assertTrue(searchbox.dropdownIsVisible);
    assertEquals(0, handler.getCallCount('revert'));

    // Focus goes outside wrapper.
    searchbox.$.inputWrapper.dispatchEvent(new FocusEvent('focusout', {
      relatedTarget: document.body,
      bubbles: true,
      composed: true,
    }));
    await microtasksFinished();

    // Verify matches are cleared, dropdown is hidden, and selection is reset to
    // (0, 0).
    assertFalse(searchbox.dropdownIsVisible);
    assertEquals(0, handler.getCallCount('revert'));
    assertEquals(0, searchbox.getInputElement().inputElement.selectionStart);
    assertEquals(0, searchbox.getInputElement().inputElement.selectionEnd);
  });

  test('ComputePlaceholderText_OnTabSwitchAndStateReset', async () => {
    callbackRouter.setDefaultSearchProvider(
        '//resources/cr_components/searchbox/icons/google_g_gradient.svg',
        PlaceholderType.kAskOrTypeUrl, 'Google');

    // Initial NTP tab state (empty input, empty `permanentDisplayText`,
    // unfocused).
    callbackRouter.setInputState(createDefaultOmniboxInputState());
    await microtasksFinished();
    await searchbox.$.input.updateComplete;

    // Placeholder must be empty while the AIM button doesn't have focus, even
    // with a DSE placeholder, to avoid flickering on tab switch.
    assertEquals('', searchbox.$.input.inputElement.placeholder);

    // Switch to regular URL tab (permanentDisplayText set, focused).
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      sequenceNumber: 2,
      text: 'chrome://version',
      selection: {start: 16, end: 16},
      fullUrl: 'chrome://version',
      isFocused: true,
      permanentDisplayText: 'chrome://version',
    }));
    await microtasksFinished();
    await searchbox.$.input.updateComplete;

    // Placeholder must be empty while the AIM button doesn't have focus.
    assertEquals('', searchbox.$.input.inputElement.placeholder);
  });

  // Tabbing from the empty input to the AIM button shows the DSE placeholder in
  // the blurred input, like the Views omnibox does when the AIM button takes
  // focus. Shift+Tab back to the input clears it again.
  test('TabKeyToAimButtonShowsDsePlaceholder', async () => {
    const dsePlaceholder = 'Ask Google or type a URL';
    callbackRouter.setDefaultSearchProvider(
        '//resources/cr_components/searchbox/icons/google_g_gradient.svg',
        PlaceholderType.kAskOrTypeUrl, 'Google');
    searchbox.dropdownIsVisible = false;
    searchbox.focusInput();
    testProxy.page.setAimButtonVisible(true);
    await microtasksFinished();
    await searchbox.$.input.updateComplete;

    const input = searchbox.$.input.inputElement;
    assertEquals(searchbox.$.input, searchbox.shadowRoot.activeElement);
    assertEquals('', input.placeholder);

    await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
      key: 'Tab',
      cancelable: true,
      bubbles: true,
    }));
    await microtasksFinished();
    await searchbox.$.input.updateComplete;

    assertEquals(searchbox.$.composeButton, searchbox.shadowRoot.activeElement);
    assertEquals(dsePlaceholder, input.placeholder);
    assertTrue(input.matches(':placeholder-shown'));
    assertEquals(
        'visible', getComputedStyle(input, '::placeholder').visibility);

    await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
      key: 'Tab',
      shiftKey: true,
      cancelable: true,
      bubbles: true,
    }));
    await microtasksFinished();
    await searchbox.$.input.updateComplete;

    assertEquals(searchbox.$.input, searchbox.shadowRoot.activeElement);
    assertEquals('', input.placeholder);
  });

  // A tab switch moves focus away from the AIM button, which must clear the
  // placeholder so it doesn't show on the new tab.
  test('AimButtonBlurClearsDsePlaceholder', async () => {
    const dsePlaceholder = 'Ask Google or type a URL';
    callbackRouter.setDefaultSearchProvider(
        '//resources/cr_components/searchbox/icons/google_g_gradient.svg',
        PlaceholderType.kAskOrTypeUrl, 'Google');
    searchbox.dropdownIsVisible = false;
    testProxy.page.setAimButtonVisible(true);
    await microtasksFinished();

    searchbox.$.composeButton.focus();
    await microtasksFinished();
    await searchbox.$.input.updateComplete;
    assertEquals(dsePlaceholder, searchbox.$.input.inputElement.placeholder);

    searchbox.$.composeButton.blur();
    callbackRouter.setInputState(createDefaultOmniboxInputState({
      sequenceNumber: 2,
      tabId: 2,
      isTabSwitch: true,
    }));
    await microtasksFinished();
    await searchbox.$.input.updateComplete;
    assertEquals('', searchbox.$.input.inputElement.placeholder);
  });

  // The placeholder must also clear when the popup loses focus, is hidden, or
  // hides the AIM button while the AIM button has focus.
  [{
    name: 'SetFocusFalse',
    action: () => {
      callbackRouter.setFocus(
          /*isFocused=*/ false, /*queryZps=*/ false, /*selectAll=*/ false,
          /*showFullUrl=*/ false);
    },
  },
   {
     name: 'ClearPopup',
     action: () => callbackRouter.clearPopup(),
   },
   {
     name: 'SetAimButtonVisibleFalse',
     action: () => testProxy.page.setAimButtonVisible(false),
   },
  ].forEach(({name, action}) => {
    test(`DsePlaceholderClearsOn${name}`, async () => {
      const dsePlaceholder = 'Ask Google or type a URL';
      callbackRouter.setDefaultSearchProvider(
          '//resources/cr_components/searchbox/icons/google_g_gradient.svg',
          PlaceholderType.kAskOrTypeUrl, 'Google');
      searchbox.dropdownIsVisible = false;
      testProxy.page.setAimButtonVisible(true);
      await microtasksFinished();

      searchbox.$.composeButton.focus();
      await microtasksFinished();
      await searchbox.$.input.updateComplete;
      assertEquals(dsePlaceholder, searchbox.$.input.inputElement.placeholder);

      action();
      await microtasksFinished();
      await searchbox.$.input.updateComplete;
      assertEquals('', searchbox.$.input.inputElement.placeholder);
    });
  });
});

suite('OmniboxPopupSearchboxAimHintAndNavigationTest', function() {
  registerSearchboxSuiteHooks();

  const kAimHint = '\u21E5 Press tab then enter to ask AI Mode';

  // Focuses the empty input and shows the AIM button.
  async function focusEmptyInputWithAimButton(sequenceNumber: number = 1) {
    callbackRouter.setInputState(
        createDefaultOmniboxInputState({sequenceNumber, isFocused: true}));
    testProxy.page.setAimButtonVisible(true);
    await microtasksFinished();
    await searchbox.$.input.updateComplete;
  }

 // Replaces the text of the focused input, like typing or deleting does.
 async function setInputText(text: string) {
   const input = searchbox.$.input.inputElement;
   input.value = text;
   input.dispatchEvent(new InputEvent(
       'input', {inputType: text ? 'insertText' : 'deleteContentBackward'}));
   await microtasksFinished();
   await searchbox.$.input.updateComplete;
 }

 test('AimHintShownInFocusedEmptyInput', async () => {
   handler.setPromiseResolveFor<'requestAimHint'>(
       'requestAimHint', {hint: kAimHint});
   await focusEmptyInputWithAimButton();

   const input = searchbox.$.input.inputElement;
   assertEquals(searchbox.$.input, searchbox.shadowRoot.activeElement);
   assertEquals(kAimHint, input.placeholder);
   assertTrue(input.matches(':placeholder-shown'));
   // Unlike the DSE placeholder, the hint is visible in the focused input.
   assertTrue(input.matches(':focus'));
   assertEquals('visible', getComputedStyle(input, '::placeholder').visibility);
   assertTrue(searchbox.$.input.hasAttribute('aim-hint'));

   // Typing hides the hint. Clearing the input shows it without a new request.
   await setInputText('a');
   assertFalse(input.matches(':placeholder-shown'));
   await setInputText('');
   assertEquals(kAimHint, input.placeholder);
   assertTrue(input.matches(':placeholder-shown'));
   assertEquals(1, handler.getCallCount('requestAimHint'));
 });

 // Like in Views, the AIM hint and a keyword's placeholder are dim, unlike the
 // default search engine placeholder.
 test('AimHintAndKeywordPlaceholderAreDim', async () => {
   searchbox.style.setProperty('--color-omnibox-text', 'rgb(1, 2, 3)');
   searchbox.style.setProperty(
       '--color-omnibox-foreground-disabled', 'rgb(4, 5, 6)');
   const input = searchbox.$.input.inputElement;
   const placeholderColor = () =>
       getComputedStyle(input, '::placeholder').color;

   callbackRouter.setDefaultSearchProvider(
       '//resources/cr_components/searchbox/icons/google_g_gradient.svg',
       PlaceholderType.kAskOrTypeUrl, 'Google');
   searchbox.dropdownIsVisible = false;
   testProxy.page.setAimButtonVisible(true);
   await microtasksFinished();
   searchbox.$.composeButton.focus();
   await microtasksFinished();
   await searchbox.$.input.updateComplete;
   assertEquals('Ask Google or type a URL', input.placeholder);
   assertEquals('rgb(1, 2, 3)', placeholderColor());

   handler.setPromiseResolveFor<'requestAimHint'>(
       'requestAimHint', {hint: kAimHint});
   await focusEmptyInputWithAimButton();
   assertEquals(kAimHint, input.placeholder);
   assertEquals('rgb(4, 5, 6)', placeholderColor());

   callbackRouter.setInputState(createDefaultOmniboxInputState({
     sequenceNumber: 2,
     userInputInProgress: true,
     isFocused: true,
     keywordModel: {
       type: KeywordType.kInKeyword,
       keyword: '@history',
       displayText: 'Search History',
       iconPath: '',
       placeholder: 'Enter a word or two',
     },
   }));
   await microtasksFinished();
   await searchbox.$.input.updateComplete;
   assertEquals('Enter a word or two', input.placeholder);
   assertEquals('rgb(4, 5, 6)', placeholderColor());
 });

 test('AimHintOnlyRequestedForFocusedEmptyInput', async () => {
   // An unfocused input.
   callbackRouter.setInputState(createDefaultOmniboxInputState());
   testProxy.page.setAimButtonVisible(true);
   await microtasksFinished();
   assertEquals(0, handler.getCallCount('requestAimHint'));

   // A focused input with text.
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     sequenceNumber: 2,
     text: 'chrome://version',
     fullUrl: 'chrome://version',
     isFocused: true,
     permanentDisplayText: 'chrome://version',
   }));
   await microtasksFinished();
   assertEquals(0, handler.getCallCount('requestAimHint'));

   // A focused, empty input without the AIM button.
   testProxy.page.setAimButtonVisible(false);
   callbackRouter.setInputState(
       createDefaultOmniboxInputState({sequenceNumber: 3, isFocused: true}));
   await microtasksFinished();
   assertEquals(0, handler.getCallCount('requestAimHint'));

   testProxy.page.setAimButtonVisible(true);
   await microtasksFinished();
   assertEquals(1, handler.getCallCount('requestAimHint'));
 });

 // Whitespace hides the placeholder, so the hint isn't requested for it.
 test('AimHintRequestedOnceWhitespaceIsDeleted', async () => {
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     text: 'chrome://version',
     fullUrl: 'chrome://version',
     isFocused: true,
     permanentDisplayText: 'chrome://version',
   }));
   testProxy.page.setAimButtonVisible(true);
   await microtasksFinished();
   await setInputText(' ');
   assertEquals(0, handler.getCallCount('requestAimHint'));

   await setInputText('');
   assertEquals(1, handler.getCallCount('requestAimHint'));
 });

 // A keyword's placeholder takes precedence over the hint.
 test('AimHintNotRequestedInKeywordMode', async () => {
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     userInputInProgress: true,
     isFocused: true,
     keywordModel: {
       type: KeywordType.kInKeyword,
       keyword: 'youtube.com',
       displayText: 'Search YouTube',
       iconPath: '',
       placeholder: '',
     },
   }));
   testProxy.page.setAimButtonVisible(true);
   await microtasksFinished();
   assertTrue(searchbox.inKeywordMode);
   assertEquals(0, handler.getCallCount('requestAimHint'));
 });

 // Focus that changes no reactive property still requests the hint.
 test('AimHintRequestedOnInputFocusin', async () => {
   callbackRouter.setInputState(createDefaultOmniboxInputState());
   testProxy.page.setAimButtonVisible(true);
   await microtasksFinished();
   assertEquals(0, handler.getCallCount('requestAimHint'));

   searchbox.focusInput();
   await microtasksFinished();
   assertEquals(1, handler.getCallCount('requestAimHint'));
 });

 // The browser returns no hint if e.g. its impression limits were reached.
 test('AimHintNotShownIfBrowserReturnsNone', async () => {
   await focusEmptyInputWithAimButton();

   const input = searchbox.$.input.inputElement;
   assertEquals(1, handler.getCallCount('requestAimHint'));
   assertEquals('', input.placeholder);
   assertFalse(searchbox.$.input.hasAttribute('aim-hint'));

   // The browser isn't asked again in the same focus session.
   await setInputText('a');
   await setInputText('');
   assertEquals('', input.placeholder);
   assertEquals(1, handler.getCallCount('requestAimHint'));
 });

 // While the AIM button has focus, the input shows the DSE placeholder.
 test('AimHintHiddenWhileAimButtonFocused', async () => {
   handler.setPromiseResolveFor<'requestAimHint'>(
       'requestAimHint', {hint: kAimHint});
   const dsePlaceholder = 'Ask Google or type a URL';
   callbackRouter.setDefaultSearchProvider(
       '//resources/cr_components/searchbox/icons/google_g_gradient.svg',
       PlaceholderType.kAskOrTypeUrl, 'Google');
   searchbox.dropdownIsVisible = false;
   await focusEmptyInputWithAimButton();

   const input = searchbox.$.input.inputElement;
   assertEquals(kAimHint, input.placeholder);

   await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
     key: 'Tab',
     cancelable: true,
     bubbles: true,
   }));
   await microtasksFinished();
   await searchbox.$.input.updateComplete;
   assertEquals(searchbox.$.composeButton, searchbox.shadowRoot.activeElement);
   assertEquals(dsePlaceholder, input.placeholder);
   assertFalse(searchbox.$.input.hasAttribute('aim-hint'));

   await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
     key: 'Tab',
     shiftKey: true,
     cancelable: true,
     bubbles: true,
   }));
   await microtasksFinished();
   await searchbox.$.input.updateComplete;
   assertEquals(searchbox.$.input, searchbox.shadowRoot.activeElement);
   assertEquals(kAimHint, input.placeholder);

   // Virtual focus on the AIM button hides the hint too.
   searchbox.setSelection({
     line: -1,
     state: SelectionLineState.kFocusedButtonAim,
     actionIndex: 0,
   });
   await microtasksFinished();
   await searchbox.$.input.updateComplete;
   assertEquals('', input.placeholder);

   searchbox.setSelection(kDefaultSelection);
   await microtasksFinished();
   await searchbox.$.input.updateComplete;
   assertEquals(kAimHint, input.placeholder);
   assertEquals(1, handler.getCallCount('requestAimHint'));
 });

 // Hiding the AIM button hides the hint. Showing it again in the same focus
 // session shows the hint without a new request.
 test('AimHintHiddenWhileAimButtonHidden', async () => {
   handler.setPromiseResolveFor<'requestAimHint'>(
       'requestAimHint', {hint: kAimHint});
   await focusEmptyInputWithAimButton();
   const input = searchbox.$.input.inputElement;
   assertEquals(kAimHint, input.placeholder);

   testProxy.page.setAimButtonVisible(false);
   await microtasksFinished();
   await searchbox.$.input.updateComplete;
   assertEquals('', input.placeholder);
   assertFalse(searchbox.$.input.hasAttribute('aim-hint'));

   testProxy.page.setAimButtonVisible(true);
   await microtasksFinished();
   await searchbox.$.input.updateComplete;
   assertEquals(kAimHint, input.placeholder);
   assertEquals(1, handler.getCallCount('requestAimHint'));
 });

 // The hint clears when the omnibox loses focus or the popup is hidden, and
 // the next focus session requests it again.
 [{
   name: 'SetFocusFalse',
   action: () => {
     callbackRouter.setFocus(
         /*isFocused=*/ false, /*queryZps=*/ false, /*selectAll=*/ false,
         /*showFullUrl=*/ false);
   },
 },
  {
    name: 'ClearPopup',
    action: () => callbackRouter.clearPopup(),
  },
  {
    name: 'UnfocusedInputState',
    action: () => {
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        sequenceNumber: 2,
        tabId: 2,
        isTabSwitch: true,
      }));
    },
  },
 ].forEach(({name, action}) => {
   test(`AimHintRequestedAgainAfter${name}`, async () => {
     handler.setPromiseResolveFor<'requestAimHint'>(
         'requestAimHint', {hint: kAimHint});
     await focusEmptyInputWithAimButton();
     const input = searchbox.$.input.inputElement;
     assertEquals(kAimHint, input.placeholder);
     assertEquals(1, handler.getCallCount('requestAimHint'));

     action();
     await microtasksFinished();
     await searchbox.$.input.updateComplete;
     assertEquals('', input.placeholder);
     assertEquals(1, handler.getCallCount('requestAimHint'));

     await focusEmptyInputWithAimButton(/*sequenceNumber=*/ 3);
     assertEquals(kAimHint, input.placeholder);
     assertEquals(2, handler.getCallCount('requestAimHint'));
   });
 });

 // Like in Views, another tab's omnibox is another focus session, even if the
 // omnibox stays focused across the tab switch.
 test('AimHintRequestedAgainForAnotherFocusedTab', async () => {
   handler.setPromiseResolveFor<'requestAimHint'>(
       'requestAimHint', {hint: kAimHint});
   await focusEmptyInputWithAimButton();
   assertEquals(1, handler.getCallCount('requestAimHint'));

   callbackRouter.setInputState(createDefaultOmniboxInputState({
     sequenceNumber: 2,
     tabId: 1,
     isTabSwitch: true,
     isFocused: true,
   }));
   await microtasksFinished();
   await searchbox.$.input.updateComplete;
   assertEquals(2, handler.getCallCount('requestAimHint'));
   assertEquals(kAimHint, searchbox.$.input.inputElement.placeholder);
 });

 // A reply that arrives after its focus session ended must not show the hint.
 test('AimHintDroppedIfFocusLostBeforeBrowserReplies', async () => {
   const reply = new PromiseResolver<{hint: string}>();
   handler.setResultFor('requestAimHint', reply.promise);
   await focusEmptyInputWithAimButton();
   assertEquals(1, handler.getCallCount('requestAimHint'));

   callbackRouter.setFocus(
       /*isFocused=*/ false, /*queryZps=*/ false, /*selectAll=*/ false,
       /*showFullUrl=*/ false);
   await microtasksFinished();
   // The browser returns no hint in the next focus session.
   handler.setPromiseResolveFor<'requestAimHint'>('requestAimHint', {hint: ''});
   await focusEmptyInputWithAimButton(/*sequenceNumber=*/ 2);
   assertEquals(2, handler.getCallCount('requestAimHint'));

   reply.resolve({hint: kAimHint});
   await microtasksFinished();
   await searchbox.$.input.updateComplete;
   assertEquals('', searchbox.$.input.inputElement.placeholder);
 });

 test('TabSwitchInputStateIsolationAndReset', async () => {
   // Simulate Tab 1 (NTP) state with active user draft.
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     sequenceNumber: 10,
     text: 'user search query',
     selection: {start: 17, end: 17},
     userInputInProgress: true,
     isFocused: true,
   }));
   await microtasksFinished();

   assertEquals('user search query', searchbox.$.input.inputElement.value);
   assertEquals('user search query', searchbox.lastQueriedInput);
   assertEquals(17, searchbox.$.input.inputElement.selectionStart);
   assertEquals(17, searchbox.$.input.inputElement.selectionEnd);

   // Tab switch to Tab 2 (non-NTP) with permanent URL.
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     sequenceNumber: 11,
     text: 'https://chromium.org',
     selection: {start: 20, end: 20},
     fullUrl: 'https://chromium.org',
     isFocused: true,
     permanentDisplayText: 'https://chromium.org',
   }));
   await microtasksFinished();

   assertEquals('https://chromium.org', searchbox.$.input.inputElement.value);
   assertEquals('https://chromium.org', searchbox.lastQueriedInput);
   assertEquals(20, searchbox.$.input.inputElement.selectionStart);
   assertEquals(20, searchbox.$.input.inputElement.selectionEnd);
 });

 test('KeepsDropdownOpenOnBackgroundTabNavigation', async () => {
   // Set some input text to query autocomplete.
   const mockInput = searchbox.$.input;
   mockInput.inputElement.value = 'test';
   mockInput.inputElement.dispatchEvent(new Event('test', {bubbles: true}));

   // Simulate autocomplete results.
   searchbox.lastQueriedInput = 'test';
   searchbox.onAutocompleteResultChanged(createAutocompleteResult({
     queryId: searchbox.activeQueryId,
     input: 'test',
     matches: [
       createSearchMatch({
         allowedToBeDefaultMatch: true,
         inlineAutocompletion: 'ing',
         fillIntoEdit: 'testing',
       }),
       createSearchMatch(),
     ],
   }));
   await microtasksFinished();
   assertTrue(searchbox.dropdownIsVisible);
   assertEquals('testing', searchbox.getInputElement().getInputValue());
   assertEquals('test', searchbox.getInputElement().lastInput().text);
   assertEquals('ing', searchbox.getInputElement().lastInput().inline);

   // Simulate `Enter` with Alt + Shift keys (background tab).
   searchbox.navigateToMatch(
       0,
       new KeyboardEvent(
           'keydown', {key: 'Enter', altKey: true, shiftKey: true}));
   await microtasksFinished();
   assertTrue(searchbox.dropdownIsVisible);
   assertEquals('testing', searchbox.getInputElement().getInputValue());
   assertEquals('test', searchbox.getInputElement().lastInput().text);
   assertEquals('ing', searchbox.getInputElement().lastInput().inline);

   // Simulate `Enter` with Meta key and without Shift key (background tab).
   searchbox.navigateToMatch(
       0,
       new KeyboardEvent(
           'keydown', {key: 'Enter', metaKey: true, shiftKey: false}));
   await microtasksFinished();
   assertTrue(searchbox.dropdownIsVisible);
   assertEquals('testing', searchbox.getInputElement().getInputValue());
   assertEquals('test', searchbox.getInputElement().lastInput().text);
   assertEquals('ing', searchbox.getInputElement().lastInput().inline);

   // Simulate a normal Enter key (foreground tab).
   searchbox.navigateToMatch(0, new KeyboardEvent('keydown', {key: 'Enter'}));
   await microtasksFinished();

   // Dropdown should now be closed.
   assertFalse(searchbox.dropdownIsVisible);
 });

 test('IgnoreOutOfBoundsSelectionChange', async () => {
   assertEquals(-1, searchbox.selection.line);

   searchbox.activeQueryId = 0;
   searchbox.lastQueriedInput = '';
   testProxy.page.autocompleteResultChanged(createAutocompleteResult({
     queryId: 0,
     input: '',
     matches: [
       createSearchMatch(),
     ],
   }));
   await microtasksFinished();

   testProxy.handler.reset();

   // Set an out-of-bounds index.
   searchbox.setSelection(
       {line: 5, state: SelectionLineState.kNormal, actionIndex: 0});
   await microtasksFinished();

   // Verify handler was not notified because index is out of bounds.
   assertEquals(0, testProxy.handler.getCallCount('setPopupSelection'));
 });

 test('InputWrapperFocusout_NullRelatedTarget', async () => {
   searchbox.activeQueryId = 0;
   searchbox.lastQueriedInput = 'hello';
   testProxy.page.autocompleteResultChanged(createAutocompleteResult({
     queryId: 0,
     input: 'hello',
     matches: [createSearchMatch()],
   }));
   await microtasksFinished();
   assertTrue(searchbox.dropdownIsVisible);

   // DOM focusout with `relatedTarget: null` is ignored because window-level
   // focus loss is managed via Mojo IPC (SetFocus).
   searchbox.$.inputWrapper.dispatchEvent(new FocusEvent('focusout', {
     relatedTarget: null,
     bubbles: true,
     composed: true,
   }));
   await microtasksFinished();
   assertTrue(searchbox.dropdownIsVisible);

   // Receiving `setFocus(false)` via Mojo IPC triggers focus-loss cleanup.
   callbackRouter.setFocus(
       false, /*queryZps=*/ false, /*selectAll=*/ false,
       /*showFullUrl=*/ false);
   await microtasksFinished();
   assertFalse(searchbox.dropdownIsVisible);
 });

 test('EscapeStagedUnwinding', async () => {
   handler.reset();
   testProxy.handler.reset();

   // Stage 1 (`kRevertTemporaryText`):
   searchbox.getInputElement().inputElement.value = 'a';
   searchbox.lastQueriedInput = 'a';
   searchbox.activeQueryId = 0;
   testProxy.page.autocompleteResultChanged(createAutocompleteResult({
     input: 'a',
     matches: [
       createSearchMatch({
         allowedToBeDefaultMatch: true,
         fillIntoEdit: 'a',
         inlineAutocompletion: '',
       }),
       createSearchMatch({
         allowedToBeDefaultMatch: false,
         fillIntoEdit: 'suggestion-1',
       }),
     ],
   }));
   await microtasksFinished();
   assertTrue(searchbox.dropdownIsVisible);

   searchbox.setSelection(
       {line: 1, state: SelectionLineState.kNormal, actionIndex: 0});
   searchbox.getInputElement().inputElement.value = 'suggestion-1';
   await microtasksFinished();

   await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
     key: 'Escape',
     cancelable: true,
   }));
   await microtasksFinished();

   assertEquals('a', searchbox.getInputElement().inputElement.value);
   assertEquals(0, searchbox.selection.line);
   assertEquals(SelectionLineState.kNormal, searchbox.selection.state);
   assertEquals(0, searchbox.selection.actionIndex);
   assertTrue(searchbox.dropdownIsVisible);
   assertEquals(1, handler.getCallCount('logEscapeAction'));
   assertEquals(
       OmniboxEscapeAction.kRevertTemporaryText,
       handler.getArgs('logEscapeAction')[0]);

   handler.reset();
   testProxy.handler.reset();

   // Stage 2 (`kClosePopup`):
   await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
     key: 'Escape',
     cancelable: true,
   }));
   await microtasksFinished();

   assertFalse(searchbox.dropdownIsVisible);
   assertEquals(1, testProxy.handler.getCallCount('stopAutocomplete'));
   assertTrue(testProxy.handler.getArgs('stopAutocomplete')[0]);
   assertEquals(1, handler.getCallCount('logEscapeAction'));
   assertEquals(
       OmniboxEscapeAction.kClosePopup, handler.getArgs('logEscapeAction')[0]);

   handler.reset();
   testProxy.handler.reset();

   // Stage 3 (`kClearUserInput` - elided URL where showFullUrl is false):
   const permanentDisplayText = 'example.com';
   const fullUrl = 'https://example.com/';
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     sequenceNumber: 5,
     text: 'dirty input',
     selection: {start: 1, end: 1},
     userInputInProgress: true,
     fullUrl: fullUrl,
     isFocused: true,
     permanentDisplayText: permanentDisplayText,
   }));
   await microtasksFinished();

   await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
     key: 'Escape',
     cancelable: true,
   }));
   await microtasksFinished();

   assertEquals(
       permanentDisplayText, searchbox.getInputElement().inputElement.value);
   assertEquals(0, searchbox.getInputElement().inputElement.selectionStart);
   assertEquals(
       permanentDisplayText.length,
       searchbox.getInputElement().inputElement.selectionEnd);
   assertEquals(1, handler.getCallCount('revert'));
   assertEquals(5, handler.getArgs('revert')[0]);
   assertEquals(1, handler.getCallCount('logEscapeAction'));
   assertEquals(
       OmniboxEscapeAction.kClearUserInput,
       handler.getArgs('logEscapeAction')[0]);

   handler.reset();
   testProxy.handler.reset();

   // Stage 3 (`kClearUserInput` - unelided URL where showFullUrl is true):
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     sequenceNumber: 6,
     text: 'dirty input',
     selection: {start: 1, end: 1},
     userInputInProgress: true,
     fullUrl: fullUrl,
     isFocused: true,
     permanentDisplayText: permanentDisplayText,
     showFullUrl: true,
   }));
   await microtasksFinished();

   await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
     key: 'Escape',
     cancelable: true,
   }));
   await microtasksFinished();

   assertEquals('example.com', searchbox.getInputElement().inputElement.value);
   assertEquals(0, searchbox.getInputElement().inputElement.selectionStart);
   assertEquals(
       permanentDisplayText.length,
       searchbox.getInputElement().inputElement.selectionEnd);
   assertEquals(1, handler.getCallCount('revert'));
   assertEquals(6, handler.getArgs('revert')[0]);
   assertEquals(1, handler.getCallCount('logEscapeAction'));
   assertEquals(
       OmniboxEscapeAction.kClearUserInput,
       handler.getArgs('logEscapeAction')[0]);

   handler.reset();
   testProxy.handler.reset();

   // Stage 4 (`kBlur`):
   await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
     key: 'Escape',
     cancelable: true,
   }));
   await microtasksFinished();

   assertEquals(1, handler.getCallCount('revert'));
   assertEquals(6, handler.getArgs('revert')[0]);
   assertEquals(1, handler.getCallCount('closeUI'));
   assertEquals(1, handler.getCallCount('logEscapeAction'));
   assertEquals(
       OmniboxEscapeAction.kBlur, handler.getArgs('logEscapeAction')[0]);
 });

 test('EscapeStagedUnwinding_ClearsSelectionA11yLabel', async () => {
   const permanentDisplayText = 'example.com';
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     sequenceNumber: 20,
     text: 'hello',
     selection: {start: 5, end: 5},
     userInputInProgress: true,
     fullUrl: 'https://example.com/',
     isFocused: true,
     permanentDisplayText: permanentDisplayText,
   }));
   await microtasksFinished();

   searchbox.activeQueryId = 0;
   searchbox.lastQueriedInput = 'hello';
   searchbox.onAutocompleteResultChanged(createAutocompleteResult({
     queryId: 0,
     input: 'hello',
     matches: [
       createSearchMatch({
         allowedToBeDefaultMatch: true,
         fillIntoEdit: 'hello',
         a11yLabel: 'hello search, 1 of 2',
       }),
       createSearchMatch({
         fillIntoEdit: 'hello world',
         destinationUrl: 'https://example.com/hello',
         a11yLabel: 'hello world search suggestion, 2 of 2',
       }),
     ],
   }));
   await microtasksFinished();

   const inputEl = searchbox.getInputElement();
   const inputElement = inputEl.inputElement;
   const listbox = inputEl.$.selectionListbox;

   // ArrowDown selects match 1 and points aria-activedescendant at an
   // offscreen option labeled with it.
   await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
     key: 'ArrowDown',
     cancelable: true,
   }));
   await microtasksFinished();
   assertEquals('hello world', inputElement.value);
   assertTrue(!!inputElement.ariaActiveDescendantElement);
   assertEquals(
       listbox, inputElement.ariaActiveDescendantElement.parentElement);
   assertFalse(listbox.hidden);

   // ESC #1 (Stage 1: kRevertTemporaryText) reverts to match 0 and keeps the
   // active descendant on an option labeled with it.
   await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
     key: 'Escape',
     cancelable: true,
   }));
   await microtasksFinished();
   assertEquals('hello', inputElement.value);
   const option = inputElement.ariaActiveDescendantElement;
   assertTrue(!!option);
   assertEquals(listbox, option.parentElement);
   assertEquals('hello search, 1 of 2', option.textContent);
   assertFalse(listbox.hidden);

   // ESC #2 (Stage 2: kClosePopup) closes the dropdown without returning focus
   // to the combobox yet (so screen readers don't announce the combobox on
   // collapse, matching Views).
   await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
     key: 'Escape',
     cancelable: true,
   }));
   await microtasksFinished();
   assertFalse(searchbox.dropdownIsVisible);
   assertEquals(option, inputElement.ariaActiveDescendantElement);
   assertFalse(listbox.hidden);

   // ESC #3 (Stage 3: kClearUserInput) clears the active descendant so screen
   // readers return to the input and narrate the restored and selected URL.
   await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
     key: 'Escape',
     cancelable: true,
   }));
   await microtasksFinished();
   assertEquals(permanentDisplayText, inputElement.value);
   assertEquals(0, inputElement.selectionStart);
   assertEquals(permanentDisplayText.length, inputElement.selectionEnd);
   assertEquals(null, inputElement.ariaActiveDescendantElement);
   assertTrue(listbox.hidden);
 });

 test('EscapeStagedUnwinding_WithoutArrowDownRestoresUrl', async () => {
   const permanentDisplayText = 'example.com';
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     sequenceNumber: 21,
     text: 'hello',
     selection: {start: 5, end: 5},
     userInputInProgress: true,
     fullUrl: 'https://example.com/',
     isFocused: true,
     permanentDisplayText: permanentDisplayText,
   }));
   await microtasksFinished();

   searchbox.activeQueryId = 0;
   searchbox.lastQueriedInput = 'hello';
   searchbox.onAutocompleteResultChanged(createAutocompleteResult({
     queryId: 0,
     input: 'hello',
     matches: [
       createSearchMatch({
         allowedToBeDefaultMatch: true,
         fillIntoEdit: 'hello',
         a11yLabel: 'hello search, 1 of 2',
       }),
     ],
   }));
   await microtasksFinished();

   const inputEl = searchbox.getInputElement();
   const inputElement = inputEl.inputElement;
   const listbox = inputEl.$.selectionListbox;

   // Without ArrowDown, no active descendant is set.
   assertEquals(null, inputElement.ariaActiveDescendantElement);
   assertTrue(listbox.hidden);

   // ESC #1 (Stage 2: kClosePopup) closes the dropdown.
   await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
     key: 'Escape',
     cancelable: true,
   }));
   await microtasksFinished();
   assertFalse(searchbox.dropdownIsVisible);
   assertEquals(null, inputElement.ariaActiveDescendantElement);
   assertTrue(listbox.hidden);

   // ESC #2 (Stage 3: kClearUserInput) restores and selects the page URL while
   // keeping focus on the input.
   await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
     key: 'Escape',
     cancelable: true,
   }));
   await microtasksFinished();
   assertEquals(permanentDisplayText, inputElement.value);
   assertEquals(0, inputElement.selectionStart);
   assertEquals(permanentDisplayText.length, inputElement.selectionEnd);
   assertEquals(null, inputElement.ariaActiveDescendantElement);
   assertTrue(listbox.hidden);
 });

 test('EscapeStagedUnwinding_ElidedUrlSelectionRevertedOnClose', async () => {
   // Clicking the omnibox selects the elided URL (`showFullUrl: false`,
   // `userInputInProgress: false`) and opens the zero-prefix suggestions
   // dropdown. Pressing Escape twice (1st closes dropdown, 2nd blurs and closes
   // popup) must revert/clear the selection.
   const permanentDisplayText = 'example.com';
   const fullUrl = 'https://example.com/';
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     sequenceNumber: 12,
     text: permanentDisplayText,
     selection: {start: 0, end: permanentDisplayText.length},
     userInputInProgress: false,
     fullUrl: fullUrl,
     isFocused: true,
     permanentDisplayText: permanentDisplayText,
     showFullUrl: false,
   }));
   await microtasksFinished();

   searchbox.activeQueryId = 0;
   searchbox.lastQueriedInput = '';
   searchbox.onAutocompleteResultChanged(createAutocompleteResult({
     queryId: 0,
     input: '',
     matches: [createSearchMatch()],
   }));
   await microtasksFinished();

   assertTrue(searchbox.dropdownIsVisible);
   assertEquals(0, searchbox.getInputElement().inputElement.selectionStart);
   assertEquals(
       permanentDisplayText.length,
       searchbox.getInputElement().inputElement.selectionEnd);

   // 1st Escape (Stage 2: `kClosePopup`) closes dropdown; selection remains.
   await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
     key: 'Escape',
     cancelable: true,
   }));
   await microtasksFinished();

   assertFalse(searchbox.dropdownIsVisible);
   assertEquals(0, handler.getCallCount('revert'));
   assertEquals(0, handler.getCallCount('closeUI'));
   assertEquals(1, handler.getCallCount('logEscapeAction'));
   assertEquals(
       OmniboxEscapeAction.kClosePopup, handler.getArgs('logEscapeAction')[0]);

   handler.reset();
   testProxy.handler.reset();

   // 2nd Escape (Stage 4: `kBlur`) reverts selection and closes UI.
   await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
     key: 'Escape',
     cancelable: true,
   }));
   await microtasksFinished();

   assertEquals(1, handler.getCallCount('revert'));
   assertEquals(12, handler.getArgs('revert')[0]);
   assertEquals(1, handler.getCallCount('closeUI'));
   assertEquals(1, handler.getCallCount('logEscapeAction'));
   assertEquals(
       OmniboxEscapeAction.kBlur, handler.getArgs('logEscapeAction')[0]);
 });

 test('EscapeStagedUnwinding_UnelidedUrlClosesDirectly', async () => {
   // When the URL is unelided without user edits (`userInputInProgress: false`,
   // `showFullUrl: true`) and the dropdown is closed, pressing Escape should
   // skip Stage 3 (`kClearUserInput`) and directly execute Stage 4 (`kBlur`).
   const permanentDisplayText = 'example.com';
   const fullUrl = 'https://example.com/';
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     sequenceNumber: 9,
     text: permanentDisplayText,
     selection: {start: 0, end: permanentDisplayText.length},
     userInputInProgress: false,
     fullUrl: fullUrl,
     isFocused: true,
     permanentDisplayText: permanentDisplayText,
     showFullUrl: true,
   }));
   await microtasksFinished();

   assertEquals(fullUrl, searchbox.getInputElement().inputElement.value);

   await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
     key: 'Escape',
     cancelable: true,
   }));
   await microtasksFinished();

   assertEquals(1, handler.getCallCount('revert'));
   assertEquals(9, handler.getArgs('revert')[0]);
   assertEquals(1, handler.getCallCount('closeUI'));
   assertEquals(1, handler.getCallCount('logEscapeAction'));
   assertEquals(
       OmniboxEscapeAction.kBlur, handler.getArgs('logEscapeAction')[0]);
 });

 test('EscapeStagedUnwinding_ClearedInputNonEmptyUrl', async () => {
   // Input was manually cleared ('') on a page with a non-empty permanent URL.
   // ESC should restore the permanent URL ('example.com') without closing UI.
   const permanentDisplayText = 'example.com';
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     sequenceNumber: 8,
     userInputInProgress: true,
     fullUrl: 'https://example.com/',
     isFocused: true,
     permanentDisplayText: permanentDisplayText,
   }));
   await microtasksFinished();

   await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
     key: 'Escape',
     cancelable: true,
   }));
   await microtasksFinished();

   assertEquals(
       permanentDisplayText, searchbox.getInputElement().inputElement.value);
   assertEquals(0, handler.getCallCount('closeUI'));
   assertEquals(1, handler.getCallCount('revert'));
   assertEquals(1, handler.getCallCount('logEscapeAction'));
   assertEquals(
       OmniboxEscapeAction.kClearUserInput,
       handler.getArgs('logEscapeAction')[0]);
 });

 test('EscapeStagedUnwinding_EmptyPermanentUrl', async () => {
   // Scenario 1: Typed text on NTP ('dirty NTP input').
   // 1st ESC reverts text to empty string without closing UI.
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     sequenceNumber: 6,
     text: 'dirty NTP input',
     selection: {start: 1, end: 1},
     userInputInProgress: true,
     isFocused: true,
   }));
   await microtasksFinished();

   await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
     key: 'Escape',
     cancelable: true,
   }));
   await microtasksFinished();

   assertEquals('', searchbox.getInputElement().inputElement.value);
   assertEquals(1, handler.getCallCount('revert'));
   assertEquals(6, handler.getArgs('revert')[0]);
   assertEquals(0, handler.getCallCount('closeUI'));
   assertEquals(1, handler.getCallCount('logEscapeAction'));
   assertEquals(
       OmniboxEscapeAction.kClearUserInput,
       handler.getArgs('logEscapeAction')[0]);

   handler.reset();
   testProxy.handler.reset();

   // Scenario 2: Input was already empty ('') on NTP after clearing.
   // 1st ESC clears user input AND closes UI immediately (avoiding empty ->
   // empty no-op).
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     sequenceNumber: 7,
     userInputInProgress: true,
     isFocused: true,
   }));
   await microtasksFinished();

   await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
     key: 'Escape',
     cancelable: true,
   }));
   await microtasksFinished();

   assertEquals('', searchbox.getInputElement().inputElement.value);
   assertEquals(1, handler.getCallCount('revert'));
   assertEquals(7, handler.getArgs('revert')[0]);
   assertEquals(1, handler.getCallCount('closeUI'));
   assertEquals(1, handler.getCallCount('logEscapeAction'));
   assertEquals(
       OmniboxEscapeAction.kClearUserInput,
       handler.getArgs('logEscapeAction')[0]);
 });

 test('EscapeStagedUnwinding_KeywordMode', async () => {
   // Scenario: User is in keyword mode with a typed query on a webpage.
   // 1st ESC closes dropdown; keyword mode remains active.
   // 2nd ESC clears user input, exits keyword mode, and restores permanent URL.
   // 3rd ESC blurs and closes omnibox.
   const permanentDisplayText = 'example.com';
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     sequenceNumber: 10,
     text: 'search query',
     selection: {start: 12, end: 12},
     userInputInProgress: true,
     fullUrl: 'https://example.com/',
     isFocused: true,
     permanentDisplayText: permanentDisplayText,
     keywordModel: {
       type: KeywordType.kInKeyword,
       keyword: 'youtube.com',
       displayText: 'Search YouTube',
       iconPath: '',
       placeholder: '',
     },
   }));
   await microtasksFinished();

   searchbox.activeQueryId = 0;
   searchbox.lastQueriedInput = 'search query';
   searchbox.getInputElement().inputElement.value = 'search query';
   searchbox.onAutocompleteResultChanged(createAutocompleteResult({
     queryId: 0,
     input: 'search query',
     matches: [
       createSearchMatch({
         allowedToBeDefaultMatch: true,
         fillIntoEdit: 'search query',
         keywordModel: createMatchKeywordModel({
           type: KeywordType.kInKeyword,
           keyword: 'youtube.com',
         }),
       }),
     ],
   }));
   await microtasksFinished();

   assertTrue(searchbox.dropdownIsVisible);
   assertTrue(searchbox.keywordModeManager.isInKeywordMode);
   assertEquals('youtube.com', searchbox.inputKeywordModel?.keyword);

   // 1st Escape (Stage 2: kClosePopup)
   await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
     key: 'Escape',
     cancelable: true,
   }));
   await microtasksFinished();

   assertFalse(searchbox.dropdownIsVisible);
   assertTrue(searchbox.keywordModeManager.isInKeywordMode);
   assertEquals('youtube.com', searchbox.inputKeywordModel?.keyword);
   assertEquals(1, handler.getCallCount('logEscapeAction'));
   assertEquals(
       OmniboxEscapeAction.kClosePopup, handler.getArgs('logEscapeAction')[0]);

   handler.reset();
   testProxy.handler.reset();

   // 2nd Escape (Stage 3: kClearUserInput) - exits keyword mode & restores URL.
   await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
     key: 'Escape',
     cancelable: true,
   }));
   await microtasksFinished();

   assertFalse(searchbox.keywordModeManager.isInKeywordMode);
   assertEquals(null, searchbox.inputKeywordModel);
   assertEquals(
       permanentDisplayText, searchbox.getInputElement().inputElement.value);
   assertEquals(0, searchbox.getInputElement().inputElement.selectionStart);
   assertEquals(
       permanentDisplayText.length,
       searchbox.getInputElement().inputElement.selectionEnd);
   assertEquals(1, handler.getCallCount('revert'));
   assertEquals(10, handler.getArgs('revert')[0]);
   assertEquals(0, handler.getCallCount('closeUI'));
   assertEquals(1, handler.getCallCount('logEscapeAction'));
   assertEquals(
       OmniboxEscapeAction.kClearUserInput,
       handler.getArgs('logEscapeAction')[0]);

   handler.reset();
   testProxy.handler.reset();

   // 3rd Escape (Stage 4: kBlur) - reverts selection and closes UI.
   await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
     key: 'Escape',
     cancelable: true,
   }));
   await microtasksFinished();

   assertEquals(1, handler.getCallCount('revert'));
   assertEquals(10, handler.getArgs('revert')[0]);
   assertEquals(1, handler.getCallCount('closeUI'));
   assertEquals(1, handler.getCallCount('logEscapeAction'));
   assertEquals(
       OmniboxEscapeAction.kBlur, handler.getArgs('logEscapeAction')[0]);
 });

 test('EscapeStagedUnwinding_KeywordMode_EmptyPermanentUrl', async () => {
   // Scenario: User enters keyword mode on NTP (permanentDisplayText is empty)
   // with no query typed, and keyword suggestions dropdown is open.
   // 1st ESC closes dropdown; keyword mode remains active.
   // 2nd ESC clears keyword mode and keeps focus in Omnibox.
   // 3rd ESC blurs and closes omnibox.
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     sequenceNumber: 11,
     text: '',
     userInputInProgress: true,
     isFocused: true,
     permanentDisplayText: '',
     keywordModel: {
       type: KeywordType.kInKeyword,
       keyword: 'youtube.com',
       displayText: 'Search YouTube',
       iconPath: '',
       placeholder: '',
     },
   }));
   await microtasksFinished();

   searchbox.activeQueryId = 0;
   searchbox.lastQueriedInput = '';
   searchbox.getInputElement().inputElement.value = '';
   searchbox.onAutocompleteResultChanged(createAutocompleteResult({
     queryId: 0,
     input: '',
     matches: [
       createSearchMatch({
         allowedToBeDefaultMatch: true,
         fillIntoEdit: 'youtube.com',
         keywordModel: createMatchKeywordModel({
           type: KeywordType.kInKeyword,
           keyword: 'youtube.com',
         }),
       }),
     ],
   }));
   await microtasksFinished();

   assertTrue(searchbox.dropdownIsVisible);
   assertTrue(searchbox.keywordModeManager.isInKeywordMode);
   assertEquals('youtube.com', searchbox.inputKeywordModel?.keyword);

   // 1st Escape (Stage 2: kClosePopup) - closes dropdown, preserves keyword
   // mode.
   await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
     key: 'Escape',
     cancelable: true,
   }));
   await microtasksFinished();

   assertFalse(searchbox.dropdownIsVisible);
   assertTrue(searchbox.keywordModeManager.isInKeywordMode);
   assertEquals('youtube.com', searchbox.inputKeywordModel?.keyword);
   assertEquals(1, handler.getCallCount('logEscapeAction'));
   assertEquals(
       OmniboxEscapeAction.kClosePopup, handler.getArgs('logEscapeAction')[0]);

   handler.reset();
   testProxy.handler.reset();

   // 2nd Escape (Stage 3: kClearUserInput) - exits keyword mode, stays open.
   await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
     key: 'Escape',
     cancelable: true,
   }));
   await microtasksFinished();

   assertFalse(searchbox.keywordModeManager.isInKeywordMode);
   assertEquals(null, searchbox.inputKeywordModel);
   assertEquals('', searchbox.getInputElement().inputElement.value);
   assertEquals(1, handler.getCallCount('revert'));
   assertEquals(11, handler.getArgs('revert')[0]);
   assertEquals(0, handler.getCallCount('closeUI'));
   assertEquals(1, handler.getCallCount('logEscapeAction'));
   assertEquals(
       OmniboxEscapeAction.kClearUserInput,
       handler.getArgs('logEscapeAction')[0]);

   handler.reset();
   testProxy.handler.reset();

   // 3rd Escape (Stage 4: kBlur) - reverts selection and closes UI.
   await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
     key: 'Escape',
     cancelable: true,
   }));
   await microtasksFinished();

   assertEquals(1, handler.getCallCount('revert'));
   assertEquals(11, handler.getArgs('revert')[0]);
   assertEquals(1, handler.getCallCount('closeUI'));
   assertEquals(1, handler.getCallCount('logEscapeAction'));
   assertEquals(
       OmniboxEscapeAction.kBlur, handler.getArgs('logEscapeAction')[0]);
 });

 test('EscapeIgnoredDuringIMEComposition', async () => {
   searchbox.lastQueriedInput = 'a';
   searchbox.activeQueryId = 0;
   testProxy.page.autocompleteResultChanged(createAutocompleteResult({
     input: 'a',
     matches: [
       createSearchMatch({
         allowedToBeDefaultMatch: true,
         fillIntoEdit: 'autocomplete.com',
         inlineAutocompletion: 'utocomplete.com',
       }),
     ],
   }));
   await microtasksFinished();
   assertTrue(searchbox.dropdownIsVisible);

   // Press Escape while IME composition is active (isComposing: true).
   await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
     key: 'Escape',
     isComposing: true,
     cancelable: true,
   }));
   await microtasksFinished();

   // Escape should be ignored so the OS IME engine can handle it.
   // Popup should remain open and logEscapeAction should not be called.
   assertTrue(searchbox.dropdownIsVisible);
   assertEquals(0, handler.getCallCount('logEscapeAction'));
 });

 test('SecondarySideShows', async () => {
   // Ensure `canShowSecondarySide` is set to true.
   searchbox.canShowSecondarySide = true;
   await microtasksFinished();

   const matches = [
     createSearchMatch({suggestionGroupId: 1}),
     createSearchMatch({suggestionGroupId: 100}),
   ];
   const suggestionGroupsMap = {
     1: {
       header: 'Primary',
       renderType: RenderType.kDefaultVertical,
       sideType: SideType.kDefaultPrimary,
     },
     100: {
       header: 'Secondary',
       renderType: RenderType.kDefaultVertical,
       sideType: SideType.kSecondary,
     },
   };

   searchbox.onAutocompleteResultChanged(createAutocompleteResult({
     queryId: searchbox.activeQueryId,
     sequenceId: 1001,
     input: 'test',
     matches: matches,
     suggestionGroupsMap: suggestionGroupsMap,
   }));
   await microtasksFinished();

   assertTrue(searchbox.hasSecondarySide);

   // Verify `secondary-side` element is rendered and visible.
   assertTrue(isVisible($$(searchbox.$.matches, '.secondary-side')));

   // Verify secondary side is hidden when `canShowSecondarySide` is false.
   searchbox.canShowSecondarySide = false;
   await microtasksFinished();
   assertFalse(isVisible($$(searchbox.$.matches, '.secondary-side')));
 });

 test('OpensAimPopupWhenComposeButtonClicked', async () => {
   searchbox.onAutocompleteResultChanged(createAutocompleteResult({
     queryId: searchbox.activeQueryId,
     sequenceId: 456,
     input: 'test',
     matches: [createSearchMatch()],
   }));
   await microtasksFinished();
   assertTrue(searchbox.dropdownIsVisible);

   const composeButton = searchbox.$.composeButton;
   assertTrue(!!composeButton);
   composeButton.$.composeButton.dispatchEvent(new MouseEvent('click', {
     bubbles: true,
     composed: true,
     detail: 1,
   }));
   await microtasksFinished();

   assertFalse(searchbox.dropdownIsVisible);
   const viaKeyboard = await handler.whenCalled('openAimPopup');
   assertFalse(viaKeyboard);
 });

 test('OpensAimPopupWhenComposeButtonKeyboardActivated', async () => {
   searchbox.onAutocompleteResultChanged(createAutocompleteResult({
     queryId: searchbox.activeQueryId,
     sequenceId: 789,
     input: 'test',
     matches: [createSearchMatch()],
   }));
   await microtasksFinished();
   assertTrue(searchbox.dropdownIsVisible);

   const composeButton = searchbox.$.composeButton;
   assertTrue(!!composeButton);
   composeButton.$.composeButton.dispatchEvent(new MouseEvent('click', {
     bubbles: true,
     composed: true,
     detail: 0,
   }));
   await microtasksFinished();

   assertFalse(searchbox.dropdownIsVisible);
   const viaKeyboard = await handler.whenCalled('openAimPopup');
   assertTrue(viaKeyboard);
 });

 test('OnPaste', async () => {
   const input = searchbox.getInputElement().inputElement;
   input.focus();

   const dataTransfer = new DataTransfer();
   dataTransfer.setData('text/plain', 'https://example.com');
   const pasteEvent = new ClipboardEvent('paste', {
     clipboardData: dataTransfer,
     bubbles: true,
     cancelable: true,
     composed: true,
   });

   input.dispatchEvent(pasteEvent);
   await microtasksFinished();

   assertEquals('https://example.com', input.value);
   assertEquals(1, handler.getCallCount('onPaste'));
   const [pastedText, selection, sequenceNum] = handler.getArgs('onPaste')[0];
   assertEquals('https://example.com', pastedText);
   assertEquals(19, selection.start);
   assertEquals(19, selection.end);
   assertEquals(0, sequenceNum);

   assertEquals(1, testProxy.handler.getCallCount('queryAutocomplete'));
   const [
     _queryId,
     _tabId,
     queryText,
     preventInline,
     _cursorPos,
     _inventory,
     isOnFocus,
   ] = testProxy.handler.getArgs('queryAutocomplete')[0];
   assertEquals('https://example.com', queryText);
   assertTrue(preventInline);
   assertFalse(isOnFocus);
 });

 test('UndoRedoInsertions', async () => {
   const inputEl = searchbox.getInputElement().inputElement;
   inputEl.focus();
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     text: '',
     isFocused: true,
   }));
   await microtasksFinished();

   // Type 't', 'e', 's', 't' sequentially as individual character input events.
   let currentText = '';
   for (const char of 'test') {
     currentText += char;
     inputEl.value = currentText;
     const cursorPos = currentText.length;
     inputEl.setSelectionRange(cursorPos, cursorPos);
     inputEl.dispatchEvent(
         new InputEvent('input', {bubbles: true, composed: true}));
     await microtasksFinished();
   }

   assertEquals('test', inputEl.value);

   // Trigger Undo shortcut (Ctrl+Z / Cmd+Z)
   inputEl.dispatchEvent(new KeyboardEvent('keydown', {
     key: 'z',
     ctrlKey: !isMac,
     metaKey: isMac,
     bubbles: true,
     composed: true,
   }));
   await microtasksFinished();

   // A single Undo should revert all merged typed characters back to ""
   assertEquals('', inputEl.value);

   // Trigger Redo shortcut (Ctrl+Shift+Z / Cmd+Shift+Z)
   inputEl.dispatchEvent(new KeyboardEvent('keydown', {
     key: 'z',
     shiftKey: true,
     ctrlKey: !isMac,
     metaKey: isMac,
     bubbles: true,
     composed: true,
   }));
   await microtasksFinished();

   // A single Redo should restore "test"
   assertEquals('test', inputEl.value);
 });

 const focusLocationShortcuts:
     Array<{name: string, eventInit: KeyboardEventInit}> = [
       {
         name: 'CmdCtrlL',
         eventInit: {key: 'l', ctrlKey: !isMac, metaKey: isMac},
       },
       ...(!isMac ? [{
         name: 'AltD',
         eventInit: {key: 'd', code: 'KeyD', altKey: true},
       }] :
                    []),
     ];

 focusLocationShortcuts.forEach(({name, eventInit}) => {
   test(`${name}_SelectsTextWhenUserInputInProgress`, async () => {
     const draftQuery = 'chrome query';
     callbackRouter.setInputState(createDefaultOmniboxInputState({
       text: draftQuery,
       userInputInProgress: true,
       isFocused: true,
       matchesUpdate: MatchesUpdate.kDefault,
     }));
     await microtasksFinished();

     const inputEl = searchbox.getInputElement().inputElement;
     inputEl.setSelectionRange(2, 2);
     testProxy.handler.resetResolver('queryAutocomplete');

     inputEl.dispatchEvent(new KeyboardEvent('keydown', {
       ...eventInit,
       bubbles: true,
       composed: true,
     }));
     await microtasksFinished();

     assertEquals(0, inputEl.selectionStart);
     assertEquals(draftQuery.length, inputEl.selectionEnd);
     assertEquals(0, testProxy.handler.getCallCount('queryAutocomplete'));
   });

   test(
       `${name}_SelectsTextAndQueriesZpsWhenUserInputNotInProgress`,
       async () => {
         const testUrl = 'https://example.com';
         callbackRouter.setInputState(createDefaultOmniboxInputState({
           text: testUrl,
           userInputInProgress: false,
           isFocused: true,
           matchesUpdate: MatchesUpdate.kDefault,
         }));
         await microtasksFinished();

         searchbox.clearAutocompleteMatches();
         assertFalse(searchbox.dropdownIsVisible);
         testProxy.handler.resetResolver('queryAutocomplete');

         const inputEl = searchbox.getInputElement().inputElement;
         inputEl.setSelectionRange(3, 3);

         inputEl.dispatchEvent(new KeyboardEvent('keydown', {
           ...eventInit,
           bubbles: true,
           composed: true,
         }));
         await microtasksFinished();

         assertEquals(0, inputEl.selectionStart);
         assertEquals(testUrl.length, inputEl.selectionEnd);
         assertEquals(1, testProxy.handler.getCallCount('queryAutocomplete'));
         const [, , queryText, , , , isOnFocus] =
             testProxy.handler.getArgs('queryAutocomplete')[0];
         assertEquals(testUrl, queryText);
         assertTrue(isOnFocus);
       });

   test(`${name}_DiscardsPendingResults`, async () => {
     callbackRouter.setInputState(createDefaultOmniboxInputState({
       text: '',
       isFocused: true,
     }));
     await microtasksFinished();

     // Type 'youtub' and press the shortcut before its results arrive.
     const inputEl = searchbox.getInputElement().inputElement;
     inputEl.value = 'youtub';
     inputEl.setSelectionRange(6, 6);
     inputEl.dispatchEvent(
         new InputEvent('input', {bubbles: true, composed: true}));
     await microtasksFinished();
     const queryId = searchbox.activeQueryId;
     inputEl.dispatchEvent(new KeyboardEvent('keydown', {
       ...eventInit,
       bubbles: true,
       composed: true,
     }));
     await microtasksFinished();
     assertEquals(0, inputEl.selectionStart);
     assertEquals(6, inputEl.selectionEnd);

     // The pending results are discarded, so their inline autocompletion
     // doesn't replace the selection and they don't open the dropdown.
     searchbox.onAutocompleteResultChanged(createAutocompleteResult({
       queryId,
       input: 'youtub',
       matches: [createSearchMatch({
         allowedToBeDefaultMatch: true,
         inlineAutocompletion: 'e.com',
       })],
     }));
     await microtasksFinished();
     assertEquals('youtub', inputEl.value);
     assertEquals(0, inputEl.selectionStart);
     assertEquals(6, inputEl.selectionEnd);
     assertFalse(searchbox.dropdownIsVisible);
   });

   test(`${name}_DoesNotRequeryZpsWhenDropdownAlreadyOpen`, async () => {
     const testUrl = 'https://example.com';
     callbackRouter.setInputState(createDefaultOmniboxInputState({
       text: testUrl,
       userInputInProgress: false,
       isFocused: true,
       matchesUpdate: MatchesUpdate.kDefault,
     }));
     await microtasksFinished();

     searchbox.dropdownIsVisible = true;
     testProxy.handler.resetResolver('queryAutocomplete');

     const inputEl = searchbox.getInputElement().inputElement;
     inputEl.setSelectionRange(3, 3);

     inputEl.dispatchEvent(new KeyboardEvent('keydown', {
       ...eventInit,
       bubbles: true,
       composed: true,
     }));
     await microtasksFinished();

     assertEquals(0, inputEl.selectionStart);
     assertEquals(testUrl.length, inputEl.selectionEnd);
     assertEquals(0, testProxy.handler.getCallCount('queryAutocomplete'));
   });

   test(`${name}_ClearsKeywordModeAndSelectsRestoredText`, async () => {
     callbackRouter.setInputState(createDefaultOmniboxInputState({
       text: '',
       userInputInProgress: true,
       isFocused: true,
       matchesUpdate: MatchesUpdate.kDefault,
     }));
     await microtasksFinished();

     // Enter keyword mode with some text.
     searchbox.keywordModeManager.enter(
         'google.com', 'Search Google', KeywordModeEntryMethod.TAB,
         'Search Google');
     searchbox.getInputElement().setInputText('flowers');
     assertTrue(searchbox.keywordModeManager.isInKeywordMode);

     testProxy.handler.resetResolver('queryAutocomplete');
     const inputEl = searchbox.getInputElement().inputElement;

     // Dispatch focus location shortcut (Cmd/Ctrl + L or Alt + D).
     inputEl.dispatchEvent(new KeyboardEvent('keydown', {
       ...eventInit,
       bubbles: true,
       composed: true,
     }));
     await microtasksFinished();

     // Keyword mode should be cleared, text restored with keyword prefix, and
     // all text selected.
     assertFalse(searchbox.keywordModeManager.isInKeywordMode);
     assertEquals('google.com flowers', inputEl.value);
     assertEquals(0, inputEl.selectionStart);
     assertEquals('google.com flowers'.length, inputEl.selectionEnd);
     assertEquals(1, testProxy.handler.getCallCount('queryAutocomplete'));
     assertEquals('google.com flowers', getLastQueriedText());
   });

   test(
       `${name}_UnelidesSelectsFullUrlAndUpdatesUrlEmphasisWhenFocused`,
       async () => {
         const displayUrl = 'example.com';
         const fullUrl = 'https://example.com/';
         const elidedEmphasis: UrlEmphasis = {
           deemphasisMode: UrlDeemphasisMode.kAllButHost,
           textIsUrl: true,
           schemeRange: {start: 0, end: 0},
           hostRange: {start: 0, end: 11},
           schemeStrikeThrough: false,
           schemeDangerous: false,
         };
         const unelidedEmphasis: UrlEmphasis = {
           deemphasisMode: UrlDeemphasisMode.kAllButHost,
           textIsUrl: true,
           schemeRange: {start: 0, end: 5},
           hostRange: {start: 8, end: 19},
           schemeStrikeThrough: false,
           schemeDangerous: false,
         };
         callbackRouter.setInputState(createDefaultOmniboxInputState({
           text: displayUrl,
           fullUrl: fullUrl,
           permanentDisplayText: displayUrl,
           urlEmphasis: elidedEmphasis,
           unelidedUrlEmphasis: unelidedEmphasis,
           selection: {start: 0, end: displayUrl.length},
           userInputInProgress: false,
           isFocused: true,
           matchesUpdate: MatchesUpdate.kQueryZps,
         }));
         await microtasksFinished();

         const inputEl = searchbox.getInputElement().inputElement;
         assertEquals(displayUrl, inputEl.value);

         inputEl.dispatchEvent(new KeyboardEvent('keydown', {
           ...eventInit,
           bubbles: true,
           composed: true,
         }));
         await microtasksFinished();

         assertEquals(fullUrl, inputEl.value);
         assertDeepEquals(unelidedEmphasis, searchbox.$.input.urlEmphasis);
         assertEquals(0, inputEl.selectionStart);
         assertEquals(fullUrl.length, inputEl.selectionEnd);
       });
 });

 // Cmd+L on Mac doesn't involve Ctrl.
 if (!isMac) {
   test('CtrlL_ConsumesCtrl', async () => {
     callbackRouter.setInputState(createDefaultOmniboxInputState({
       text: '',
       isFocused: true,
     }));
     await microtasksFinished();
     const inputEl = searchbox.getInputElement().inputElement;
     inputEl.value = 'zxqv';
     inputEl.dispatchEvent(
         new InputEvent('input', {bubbles: true, composed: true}));
     await microtasksFinished();
     searchbox.onAutocompleteResultChanged(createAutocompleteResult({
       queryId: searchbox.activeQueryId,
       input: 'zxqv',
       matches: [createSearchMatch({allowedToBeDefaultMatch: true})],
     }));
     await microtasksFinished();

     // Hold Ctrl through Ctrl+L and Enter.
     for (const key of ['Control', 'l', 'Enter']) {
       inputEl.dispatchEvent(new KeyboardEvent('keydown', {
         key,
         ctrlKey: true,
         bubbles: true,
         cancelable: true,
         composed: true,
       }));
       await microtasksFinished();
     }

     // Like the native omnibox, Ctrl+L consumed Ctrl, so Enter opens the
     // default match instead of the input with 'www.' and '.com' added.
     assertEquals(0, testProxy.handler.getCallCount('openPopupSelection'));
     const [, line] =
         await testProxy.handler.whenCalled('openAutocompleteMatch');
     assertEquals(0, line);
   });
 }

 test('FocusSearch_ClearsPermanentUrlWhenUserInputNotInProgress', async () => {
   testProxy.page.setAvailableKeywordModels(
       [{
         type: KeywordType.kChip,
         keyword: 'google.com',
         displayText: 'Search Google',
         iconPath: '',
         placeholder: 'Search Google',
       }],
       'google.com');
   await microtasksFinished();

   const testUrl = 'https://example.com';
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     text: testUrl,
     userInputInProgress: false,
     isFocused: true,
     matchesUpdate: MatchesUpdate.kDefault,
   }));
   await microtasksFinished();

   testProxy.handler.resetResolver('queryAutocomplete');

   callbackRouter.focusSearchWithDefaultSearchEngineKeywordMode();
   await microtasksFinished();

   const inputEl = searchbox.getInputElement().inputElement;
   assertEquals('', inputEl.value);
   assertEquals('google.com', searchbox.inputKeywordModel?.keyword);
   assertEquals('Search Google', searchbox.inputKeywordModel?.displayText);
   assertEquals(1, testProxy.handler.getCallCount('queryAutocomplete'));
   const [, , queryText, , , , isOnFocus, keyword] =
       testProxy.handler.getArgs('queryAutocomplete')[0];
   assertEquals('', queryText);
   assertFalse(isOnFocus);
   assertEquals('google.com', keyword);
 });

 test('FocusSearch_UndoRevertsToEmptyNotFullUrl', async () => {
   testProxy.page.setAvailableKeywordModels(
       [{
         type: KeywordType.kChip,
         keyword: 'google.com',
         displayText: 'Search Google',
         iconPath: '',
         placeholder: 'Search Google',
       }],
       'google.com');
   await microtasksFinished();

   const permanentText = 'example.com';
   const fullUrl = 'https://www.example.com/';
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     text: permanentText,
     fullUrl: fullUrl,
     permanentDisplayText: permanentText,
     selection: {start: 0, end: fullUrl.length},
     userInputInProgress: false,
     isFocused: true,
     showFullUrl: true,
     matchesUpdate: MatchesUpdate.kQueryZps,
   }));
   await microtasksFinished();

   callbackRouter.focusSearchWithDefaultSearchEngineKeywordMode();
   await microtasksFinished();

   const inputEl = searchbox.getInputElement().inputElement;
   assertEquals('', inputEl.value);
   assertTrue(searchbox.keywordModeManager.isInKeywordMode);

   // Type 'hello' in keyword mode.
   inputEl.value = 'hello';
   inputEl.setSelectionRange(5, 5);
   inputEl.dispatchEvent(
       new InputEvent('input', {bubbles: true, composed: true}));
   await microtasksFinished();
   assertEquals('hello', inputEl.value);

   // Undo should revert to empty input (''), not the full URL.
   inputEl.dispatchEvent(new KeyboardEvent('keydown', {
     key: 'z',
     ctrlKey: !isMac,
     metaKey: isMac,
     bubbles: true,
     composed: true,
   }));
   await microtasksFinished();

   assertEquals('', inputEl.value);
   assertTrue(searchbox.keywordModeManager.isInKeywordMode);

   // Further undo should be a no-op and keep empty input ('').
   inputEl.dispatchEvent(new KeyboardEvent('keydown', {
     key: 'z',
     ctrlKey: !isMac,
     metaKey: isMac,
     bubbles: true,
     composed: true,
   }));
   await microtasksFinished();

   assertEquals('', inputEl.value);
   assertTrue(searchbox.keywordModeManager.isInKeywordMode);
 });

 test('FocusSearch_SelectsDraftTextWhenUserInputInProgress', async () => {
   testProxy.page.setAvailableKeywordModels(
       [{
         type: KeywordType.kChip,
         keyword: 'google.com',
         displayText: 'Search Google',
         iconPath: '',
         placeholder: 'Search Google',
       }],
       'google.com');
   await microtasksFinished();

   const draftQuery = 'chrome query';
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     text: draftQuery,
     userInputInProgress: true,
     isFocused: true,
     matchesUpdate: MatchesUpdate.kDefault,
   }));
   await microtasksFinished();

   const inputEl = searchbox.getInputElement().inputElement;
   inputEl.setSelectionRange(2, 2);
   testProxy.handler.resetResolver('queryAutocomplete');

   inputEl.dispatchEvent(new KeyboardEvent('keydown', {
     key: isMac ? 'f' : 'k',
     code: isMac ? 'KeyF' : 'KeyK',
     ctrlKey: !isMac,
     metaKey: isMac,
     altKey: isMac,
     bubbles: true,
     composed: true,
   }));
   await microtasksFinished();

   assertEquals(draftQuery, inputEl.value);
   assertEquals(0, inputEl.selectionStart);
   assertEquals(draftQuery.length, inputEl.selectionEnd);
   assertEquals('google.com', searchbox.inputKeywordModel?.keyword);
   assertEquals('Search Google', searchbox.inputKeywordModel?.displayText);
   assertEquals(1, testProxy.handler.getCallCount('queryAutocomplete'));
   const [, , queryText, , , , isOnFocus, keyword] =
       testProxy.handler.getArgs('queryAutocomplete')[0];
   assertEquals(draftQuery, queryText);
   assertFalse(isOnFocus);
   assertEquals('google.com', keyword);
 });

 test('BackspaceToEmptyInKeywordModeKeepsDropdownOpen', async () => {
   // Register the default search engine's keyword so Ctrl+K can resolve it.
   testProxy.page.setAvailableKeywordModels(
       [{
         type: KeywordType.kChip,
         keyword: 'google.com',
         displayText: 'Search Google',
         iconPath: '',
         placeholder: 'Search Google',
       }],
       'google.com');
   await microtasksFinished();

   // Start on a page with its URL shown and no user input.
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     text: 'https://example.com',
     userInputInProgress: false,
     isFocused: true,
   }));
   await microtasksFinished();

   // Ctrl+K enters keyword mode for the default search engine.
   callbackRouter.focusSearchWithDefaultSearchEngineKeywordMode();
   await microtasksFinished();
   assertTrue(searchbox.keywordModeManager.isInKeywordMode);

   // Type a character and deliver results so the dropdown is open.
   const inputEl = searchbox.getInputElement().inputElement;
   inputEl.value = 'a';
   inputEl.setSelectionRange(1, 1);
   inputEl.dispatchEvent(
       new InputEvent('input', {bubbles: true, composed: true}));
   await microtasksFinished();

   testProxy.page.autocompleteResultChanged(createAutocompleteResult({
     queryId: searchbox.activeQueryId,
     input: 'a',
     matches: [
       createSearchMatch({
         allowedToBeDefaultMatch: true,
         fillIntoEdit: 'a',
         keywordModel: createMatchKeywordModel({
           type: KeywordType.kInKeyword,
           keyword: 'google.com',
         }),
       }),
     ],
   }));
   await microtasksFinished();
   assertTrue(searchbox.dropdownIsVisible);

   handler.reset();
   testProxy.handler.reset();

   // Backspace until the input is empty.
   inputEl.value = '';
   inputEl.setSelectionRange(0, 0);
   inputEl.dispatchEvent(new InputEvent(
       'input',
       {inputType: 'deleteContentBackward', bubbles: true, composed: true}));
   await microtasksFinished();

   // Keyword mode is preserved and the dropdown stays open. The empty input
   // is not treated as cleared; a keyword-scoped query is issued instead.
   assertTrue(searchbox.keywordModeManager.isInKeywordMode);
   assertTrue(searchbox.dropdownIsVisible);
   assertEquals(0, testProxy.handler.getCallCount('stopAutocomplete'));
   assertEquals(0, handler.getCallCount('onInputCleared'));
   assertEquals(1, testProxy.handler.getCallCount('queryAutocomplete'));
   const [, , queryText, , , , , queryKeyword] =
       testProxy.handler.getArgs('queryAutocomplete')[0];
   assertEquals('', queryText);
   assertEquals('google.com', queryKeyword);
 });

 test('CutAndUndoToEmptyInKeywordModeKeepsDropdownOpen', async () => {
   // Same invariant as `BackspaceToEmptyInKeywordModeKeepsDropdownOpen`, but
   // for the cut and undo/redo edit paths, which have their own "is the input
   // now empty?" checks.
   testProxy.page.setAvailableKeywordModels(
       [{
         type: KeywordType.kChip,
         keyword: 'google.com',
         displayText: 'Search Google',
         iconPath: '',
         placeholder: 'Search Google',
       }],
       'google.com');
   await microtasksFinished();

   callbackRouter.setInputState(createDefaultOmniboxInputState({
     text: '',
     userInputInProgress: false,
     isFocused: true,
   }));
   await microtasksFinished();

   callbackRouter.focusSearchWithDefaultSearchEngineKeywordMode();
   await microtasksFinished();
   assertTrue(searchbox.keywordModeManager.isInKeywordMode);

   // Type a query and deliver results so the dropdown is open.
   const inputEl = searchbox.getInputElement().inputElement;
   inputEl.value = 'cats';
   inputEl.setSelectionRange(4, 4);
   inputEl.dispatchEvent(
       new InputEvent('input', {bubbles: true, composed: true}));
   await microtasksFinished();

   testProxy.page.autocompleteResultChanged(createAutocompleteResult({
     queryId: searchbox.activeQueryId,
     input: 'cats',
     matches: [
       createSearchMatch({
         allowedToBeDefaultMatch: true,
         fillIntoEdit: 'cats',
         keywordModel: createMatchKeywordModel({
           type: KeywordType.kInKeyword,
           keyword: 'google.com',
         }),
       }),
     ],
   }));
   await microtasksFinished();
   assertTrue(searchbox.dropdownIsVisible);

   // Cut all text (Ctrl+A, Ctrl+X).
   handler.reset();
   testProxy.handler.reset();
   inputEl.setSelectionRange(0, 4);
   inputEl.dispatchEvent(new ClipboardEvent('cut', {
     clipboardData: new DataTransfer(),
     bubbles: true,
     composed: true,
     cancelable: true,
   }));
   await microtasksFinished();

   assertEquals('', inputEl.value);
   assertTrue(searchbox.keywordModeManager.isInKeywordMode);
   assertTrue(searchbox.dropdownIsVisible);
   assertEquals(0, testProxy.handler.getCallCount('stopAutocomplete'));
   assertEquals(1, testProxy.handler.getCallCount('queryAutocomplete'));
   const [, , cutQueryText, , , , , cutQueryKeyword] =
       testProxy.handler.getArgs('queryAutocomplete')[0];
   assertEquals('', cutQueryText);
   assertEquals('google.com', cutQueryKeyword);

   // Undo restores the text; redo empties it again. Redo-to-empty must also
   // keep the dropdown open.
   handler.reset();
   testProxy.handler.reset();
   inputEl.dispatchEvent(new KeyboardEvent('keydown', {
     key: 'z',
     ctrlKey: !isMac,
     metaKey: isMac,
     bubbles: true,
     composed: true,
   }));
   await microtasksFinished();
   assertEquals('cats', inputEl.value);
   assertTrue(searchbox.keywordModeManager.isInKeywordMode);

   handler.reset();
   testProxy.handler.reset();
   inputEl.dispatchEvent(new KeyboardEvent('keydown', {
     key: 'z',
     shiftKey: true,
     ctrlKey: !isMac,
     metaKey: isMac,
     bubbles: true,
     composed: true,
   }));
   await microtasksFinished();

   assertEquals('', inputEl.value);
   assertTrue(searchbox.keywordModeManager.isInKeywordMode);
   assertTrue(searchbox.dropdownIsVisible);
   assertEquals(0, testProxy.handler.getCallCount('stopAutocomplete'));
   assertEquals(0, handler.getCallCount('onInputCleared'));
   assertEquals(1, testProxy.handler.getCallCount('queryAutocomplete'));
   const [, , redoQueryText, , , , , redoQueryKeyword] =
       testProxy.handler.getArgs('queryAutocomplete')[0];
   assertEquals('', redoQueryText);
   assertEquals('google.com', redoQueryKeyword);
 });

 test('UndoRedoBeforeInput', async () => {
   const inputEl = searchbox.getInputElement().inputElement;
   inputEl.focus();
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     text: '',
     isFocused: true,
   }));
   await microtasksFinished();

   // Type 'hello'
   inputEl.value = 'hello';
   inputEl.setSelectionRange(5, 5);
   inputEl.dispatchEvent(
       new InputEvent('input', {bubbles: true, composed: true}));
   await microtasksFinished();
   assertEquals('hello', inputEl.value);

   // Dispatch beforeinput with inputType 'historyUndo' (simulates Context Menu
   // / Edit Menu Undo)
   inputEl.dispatchEvent(new InputEvent('beforeinput', {
     inputType: 'historyUndo',
     bubbles: true,
     composed: true,
     cancelable: true,
   }));
   await microtasksFinished();
   assertEquals('', inputEl.value);

   // Dispatch beforeinput with inputType 'historyRedo' (simulates Context Menu
   // / Edit Menu Redo)
   inputEl.dispatchEvent(new InputEvent('beforeinput', {
     inputType: 'historyRedo',
     bubbles: true,
     composed: true,
     cancelable: true,
   }));
   await microtasksFinished();
   assertEquals('hello', inputEl.value);
 });

 test('BlockInsertionNonMergeable', async () => {
   const inputEl = searchbox.getInputElement().inputElement;
   inputEl.focus();
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     text: '',
     isFocused: true,
   }));
   await microtasksFinished();

   // Insert a multi-character block 'hello' (length > 1 -> non-mergeable).
   inputEl.value = 'hello';
   inputEl.setSelectionRange(5, 5);
   inputEl.dispatchEvent(
       new InputEvent('input', {bubbles: true, composed: true}));
   await microtasksFinished();
   assertEquals('hello', inputEl.value);

   // Type a single character '!' (length 1 -> mergeable).
   inputEl.value = 'hello!';
   inputEl.setSelectionRange(6, 6);
   searchbox.$.input.fire('searchbox-input-text-updated', {
     value: 'hello!',
     previousText: 'hello',
     isComposing: false,
   });
   await microtasksFinished();
   assertEquals('hello!', inputEl.value);

   // First Undo reverts '!' back to 'hello' (because 'hello' was
   // non-mergeable).
   inputEl.dispatchEvent(new InputEvent('beforeinput', {
     inputType: 'historyUndo',
     bubbles: true,
     composed: true,
     cancelable: true,
   }));
   await microtasksFinished();
   assertEquals('hello', inputEl.value);

   // Second Undo reverts 'hello' back to ''.
   inputEl.dispatchEvent(new InputEvent('beforeinput', {
     inputType: 'historyUndo',
     bubbles: true,
     composed: true,
     cancelable: true,
   }));
   await microtasksFinished();
   assertEquals('', inputEl.value);
 });

 test('SelectionReplacementUndoRedo', async () => {
   searchbox.$.input.focus();
   const inputEl = searchbox.$.input.inputElement;

   // Step 1: User types 'world'.
   inputEl.value = 'world';
   inputEl.setSelectionRange(5, 5);
   searchbox.$.input.fire(
       'searchbox-input-text-updated',
       {value: 'world', previousText: '', isComposing: false});
   await microtasksFinished();

   // Step 2: User selects all text 'world' (0..5).
   inputEl.setSelectionRange(0, 5);
   document.dispatchEvent(new Event('selectionchange'));
   await microtasksFinished();

   // Step 3: User replaces selected 'world' with 'universe'.
   inputEl.value = 'universe';
   inputEl.setSelectionRange(8, 8);
   searchbox.$.input.fire('searchbox-input-text-updated', {
     value: 'universe',
     previousText: 'world',
     isComposing: false,
   });
   await microtasksFinished();
   assertEquals('universe', inputEl.value);

   inputEl.dispatchEvent(new InputEvent('beforeinput', {
     inputType: 'historyUndo',
     bubbles: true,
     composed: true,
     cancelable: true,
   }));
   await microtasksFinished();
   assertEquals('world', inputEl.value);
   assertEquals(0, inputEl.selectionStart);
   assertEquals(5, inputEl.selectionEnd);

   inputEl.dispatchEvent(new InputEvent('beforeinput', {
     inputType: 'historyRedo',
     bubbles: true,
     composed: true,
     cancelable: true,
   }));
   await microtasksFinished();
   assertEquals('universe', inputEl.value);
 });

 test(
     'arrow up to default URL match restores typed text without https scheme',
     async () => {
       // Setup initial input state.
       searchbox.getInputElement().inputElement.value = 'hello';
       searchbox.lastQueriedInput = 'hello';
       searchbox.activeQueryId = 0;

       // Simulate autocomplete results.
       const matches = [
         createSearchMatch({
           allowedToBeDefaultMatch: true,
           isSearchType: false,
           fillIntoEdit: 'https://helloworld.com',
           inlineAutocompletion: 'world.com',
         }),
         createSearchMatch({
           fillIntoEdit: 'hello second',
         }),
       ];
       testProxy.page.autocompleteResultChanged(createAutocompleteResult({
         queryId: searchbox.activeQueryId,
         input: 'hello',
         matches: matches,
       }));
       await microtasksFinished();

       assertTrue(searchbox.dropdownIsVisible);
       assertEquals(
           'helloworld.com', searchbox.getInputElement().inputElement.value);

       // Arrow down to second match.
       searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
         bubbles: true,
         cancelable: true,
         key: 'ArrowDown',
       }));
       await microtasksFinished();

       assertEquals(1, searchbox.selection.line);
       assertEquals(
           'hello second', searchbox.getInputElement().inputElement.value);

       // Arrow up back to default match.
       searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
         bubbles: true,
         cancelable: true,
         key: 'ArrowUp',
       }));
       await microtasksFinished();

       assertEquals(0, searchbox.selection.line);
       assertEquals(
           'helloworld.com', searchbox.getInputElement().inputElement.value);

       // Check that internal state matches original query, meaning slicing
       // worked properly and https:// wasn't prepended.
       assertEquals('hello', searchbox.getInputElement().lastInput().text);
       assertEquals(
           'world.com', searchbox.getInputElement().lastInput().inline);
     });
});

suite('OmniboxPopupSearchboxAdditionalTextAndEntrypointTest', function() {
  registerSearchboxSuiteHooks();

 // Like the native omnibox, when the default match inline autocompletes the
 // title of a page, the input row shows the page's URL after the title, until
 // the dropdown closes.
 test('ShowsDefaultMatchAdditionalTextInInputRow', async () => {
   const additionalText = ' - en.wikipedia.org/wiki/King_Arthur';
   const mirror =
       searchbox.$.input.shadowRoot.querySelector<HTMLElement>('#mirror');
   assertTrue(!!mirror);
   function getShownAdditionalText(): string|null {
     return mirror!.querySelector('#additionalText')?.textContent ?? null;
   }

   handler.reset();

   searchbox.getInputElement().inputElement.value = 'king';
   searchbox.lastQueriedInput = 'king';
   searchbox.activeQueryId = 0;
   testProxy.page.autocompleteResultChanged(createAutocompleteResult({
     queryId: 0,
     input: 'king',
     matches: [
       createSearchMatch({
         allowedToBeDefaultMatch: true,
         isSearchType: false,
         destinationUrl: 'https://en.wikipedia.org/wiki/King_Arthur',
         fillIntoEdit: 'en.wikipedia.org/wiki/King_Arthur',
         inlineAutocompletion: ' Arthur - Wikipedia',
         additionalText: additionalText,
       }),
       createSearchMatch({
         fillIntoEdit: 'king',
       }),
     ],
   }));
   await microtasksFinished();

   assertTrue(searchbox.dropdownIsVisible);
   const input = searchbox.getInputElement();
   assertEquals('king Arthur - Wikipedia', input.inputElement.value);
   assertEquals(additionalText, getShownAdditionalText());
   assertEquals('king Arthur - Wikipedia' + additionalText, mirror.textContent);
   // The text is laid out next to the additional text (see
   // searchbox_input.css), but must stay where the input's own text is.
   const textOffset =
       getOffsetInMirror(mirror, mirror.querySelector('#mirrorText span')!);

   // Selecting another match shows its text without the additional text.
   await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
     bubbles: true,
     cancelable: true,
     key: 'ArrowDown',
   }));
   await microtasksFinished();
   assertEquals('king', input.inputElement.value);
   assertEquals(null, getShownAdditionalText());

   // Selecting the default match again shows it again.
   await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
     bubbles: true,
     cancelable: true,
     key: 'ArrowUp',
   }));
   await microtasksFinished();
   assertEquals('king Arthur - Wikipedia', input.inputElement.value);
   assertEquals(additionalText, getShownAdditionalText());

   // Reverting the temporary text of another match with Escape restores
   // the default match, along with its additional text.
   await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
     bubbles: true,
     cancelable: true,
     key: 'ArrowDown',
   }));
   await microtasksFinished();
   assertEquals(null, getShownAdditionalText());
   await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
     key: 'Escape',
     cancelable: true,
   }));
   await microtasksFinished();
   assertEquals(
       OmniboxEscapeAction.kRevertTemporaryText,
       handler.getArgs('logEscapeAction')[0]);
   assertEquals('king Arthur - Wikipedia', input.inputElement.value);
   assertEquals(additionalText, getShownAdditionalText());

   // Closing the dropdown, e.g. when the omnibox loses focus, clears it,
   // since that can change the default match.
   callbackRouter.setFocus(
       false, /*queryZps=*/ false, /*selectAll=*/ false,
       /*showFullUrl=*/ false);
   await microtasksFinished();
   assertFalse(searchbox.dropdownIsVisible);
   assertEquals('king Arthur - Wikipedia', input.inputElement.value);
   assertEquals(null, getShownAdditionalText());
   assertEquals('king Arthur - Wikipedia', mirror.textContent);
   const clearedTextOffset =
       getOffsetInMirror(mirror, mirror.querySelector('span')!);
   assertTrue(Math.abs(textOffset.x - clearedTextOffset.x) < 0.5);
   assertTrue(Math.abs(textOffset.y - clearedTextOffset.y) < 0.5);
 });

 // Like the native omnibox's additional text label, the additional text is
 // elided with an ellipsis if it doesn't fit in the input row.
 test('ElidesDefaultMatchAdditionalTextThatDoesNotFit', async () => {
   const additionalText = ' - en.wikipedia.org/wiki/King_Arthur' +
       '/a/very/long/path'.repeat(20);
   searchbox.getInputElement().inputElement.value = 'king';
   searchbox.lastQueriedInput = 'king';
   searchbox.activeQueryId = 0;
   testProxy.page.autocompleteResultChanged(createAutocompleteResult({
     queryId: 0,
     input: 'king',
     matches: [
       createSearchMatch({
         allowedToBeDefaultMatch: true,
         isSearchType: false,
         destinationUrl: 'https://en.wikipedia.org/wiki/King_Arthur',
         fillIntoEdit: 'en.wikipedia.org/wiki/King_Arthur',
         inlineAutocompletion: ' Arthur - Wikipedia',
         additionalText: additionalText,
       }),
     ],
   }));
   await microtasksFinished();

   const input = searchbox.$.input.inputElement;
   assertEquals('king Arthur - Wikipedia', input.value);
   const mirror = $$<HTMLElement>(searchbox.$.input, '#mirror');
   assertTrue(!!mirror);
   const additionalTextEl =
       $$<HTMLElement>(searchbox.$.input, '#additionalText');
   assertTrue(!!additionalTextEl);
   assertTrue(isVisible(additionalTextEl));
   assertEquals(additionalText, additionalTextEl.textContent);

   // The text is shown in full, and the additional text is elided to end
   // where the input's text area ends.
   const mirrorText = $$<HTMLElement>(searchbox.$.input, '#mirrorText');
   assertTrue(!!mirrorText);
   assertTrue(mirrorText.scrollWidth <= mirrorText.clientWidth);
   assertEquals('ellipsis', getComputedStyle(additionalTextEl).textOverflow);
   assertTrue(
       additionalTextEl.scrollWidth > additionalTextEl.clientWidth,
       'additional text should be truncated');
   const inputStyle = getComputedStyle(input);
   const textAreaRight = input.getBoundingClientRect().right -
       parseFloat(inputStyle.paddingRight) -
       parseFloat(inputStyle.borderRightWidth);
   assertTrue(
       Math.abs(
           additionalTextEl.getBoundingClientRect().right - textAreaRight) < 1,
       `additional text ends at ${
           additionalTextEl.getBoundingClientRect().right}px, not at the ` +
           `end of the input's text area at ${textAreaRight}px`);
 });

 // When the default match is rich autocompleted, ensure the input row shows its
 // URL as additional text.
 const kAdditionalTextUrl = 'abc.com/123';
 async function showResultsWithAdditionalText({
   inlineAutocompletion = '',
   additionalText = ' - ' + kAdditionalTextUrl,
   fillIntoEdit = kAdditionalTextUrl,
   urlEmphasis = null as UrlEmphasis | null,
 } = {}): Promise<HTMLInputElement|HTMLTextAreaElement> {
   const inputEl = searchbox.getInputElement().inputElement;
   inputEl.value = '123';
   searchbox.lastQueriedInput = '123';
   searchbox.activeQueryId = 0;
   testProxy.page.autocompleteResultChanged(createAutocompleteResult({
     queryId: 0,
     input: '123',
     matches: [
       createSearchMatch({
         allowedToBeDefaultMatch: true,
         isSearchType: false,
         destinationUrl: 'https://' + kAdditionalTextUrl,
         fillIntoEdit,
         inlineAutocompletion,
         additionalText,
         urlEmphasis,
       }),
       createSearchMatch({fillIntoEdit: '123'}),
     ],
   }));
   await microtasksFinished();
   assertTrue(searchbox.dropdownIsVisible);
   testProxy.handler.reset();
   return inputEl;
 }

 // ArrowRight and End accept the URL shown as additional text as user input, so
 // that the user can edit it.
 test('ArrowRightAndEndAcceptAdditionalText', async () => {
   for (const key of ['ArrowRight', 'End']) {
     const inputEl = await showResultsWithAdditionalText();
     const result = searchbox.result;
     assertEquals(0, searchbox.matchIndex);
     inputEl.setSelectionRange(3, 3);
     handler.reset();

     const e = dispatchKeydown({key});
     await microtasksFinished();
     assertTrue(e.defaultPrevented);
     assertEquals(kAdditionalTextUrl, inputEl.value);
     assertEquals(kAdditionalTextUrl.length, inputEl.selectionStart);
     assertEquals(kAdditionalTextUrl.length, inputEl.selectionEnd);
     const lastInput = searchbox.getInputElement().lastInput();
     assertEquals(kAdditionalTextUrl, lastInput.text);
     assertEquals('', lastInput.inline);
     assertEquals(null, $$(searchbox.$.input, '#additionalText'));

     // The browser is told, so that it updates its text, e.g. for tab switches.
     assertEquals(1, handler.getCallCount('onAcceptAdditionalText'));
     assertEquals(
         kAdditionalTextUrl, handler.getArgs('onAcceptAdditionalText')[0][0]);

     // Like accepting inline autocompletion, it doesn't rerun autocomplete:
     // the dropdown keeps its matches, with the default match selected.
     assertEquals(0, testProxy.handler.getCallCount('queryAutocomplete'));
     assertTrue(searchbox.dropdownIsVisible);
     assertEquals(result, searchbox.result);
     assertEquals(0, searchbox.matchIndex);

     // It's a single edit, which undo reverts to the typed text.
     dispatchKeydown({key: 'z', ctrlKey: !isMac, metaKey: isMac});
     await microtasksFinished();
     assertEquals('123', inputEl.value);
   }
 });

 test('DoesNotAcceptAdditionalTextUnlessKeyWouldDoNothing', async () => {
   async function assertNotAccepted(
       key: string, init: KeyboardEventInit = {},
       selection: [number, number] = [3, 3]) {
     const inputEl = await showResultsWithAdditionalText();
     inputEl.setSelectionRange(...selection);
     handler.reset();
     const e = dispatchKeydown({key, ...init});
     await microtasksFinished();
     assertFalse(e.defaultPrevented, key);
     assertEquals('123', inputEl.value, key);
     assertEquals(0, testProxy.handler.getCallCount('queryAutocomplete'), key);
     assertEquals(0, handler.getCallCount('onAcceptAdditionalText'), key);
     assertTrue(!!$$(searchbox.$.input, '#additionalText'), key);
   }

   for (const key of ['ArrowRight', 'End']) {
     // The caret isn't at the end.
     await assertNotAccepted(key, {}, [2, 2]);
     // Text is selected.
     await assertNotAccepted(key, {}, [1, 3]);
     // With modifiers, e.g. Shift to select text.
     for (const modifier
              of [{shiftKey: true}, {ctrlKey: true}, {altKey: true},
                  {metaKey: true}]) {
       await assertNotAccepted(key, modifier);
     }
     // While composing text with an IME.
     await assertNotAccepted(key, {isComposing: true});
   }
 });

 test('DoesNotAcceptAdditionalTextUnlessShownAlone', async () => {
   for (const key of ['ArrowRight', 'End']) {
     // With inline autocompletion, which the key accepts instead.
     let inputEl =
         await showResultsWithAdditionalText({inlineAutocompletion: ' title'});
     assertEquals('123 title', inputEl.value);
     inputEl.setSelectionRange(9, 9);
     let e = dispatchKeydown({key});
     await microtasksFinished();
     assertFalse(e.defaultPrevented);
     assertEquals('123 title', inputEl.value);
     assertEquals(0, testProxy.handler.getCallCount('queryAutocomplete'));

     // Without additional text.
     inputEl = await showResultsWithAdditionalText({additionalText: ''});
     inputEl.setSelectionRange(3, 3);
     e = dispatchKeydown({key});
     await microtasksFinished();
     assertFalse(e.defaultPrevented);
     assertEquals('123', inputEl.value);
     assertEquals(0, testProxy.handler.getCallCount('queryAutocomplete'));

     // Without a `fillIntoEdit` to accept.
     inputEl = await showResultsWithAdditionalText({fillIntoEdit: ''});
     inputEl.setSelectionRange(3, 3);
     e = dispatchKeydown({key});
     await microtasksFinished();
     assertFalse(e.defaultPrevented);
     assertEquals('123', inputEl.value);
     assertEquals(0, testProxy.handler.getCallCount('queryAutocomplete'));
   }
 });

 // Keys pressed on other controls in the input row, e.g. the AIM button, are
 // for those controls, even though the input's caret is at the end of its text.
 test('DoesNotAcceptAdditionalTextFromOtherControls', async () => {
   testProxy.page.setAimButtonVisible(true);
   await microtasksFinished();
   for (const key of ['ArrowRight', 'End']) {
     const inputEl = await showResultsWithAdditionalText();
     inputEl.setSelectionRange(3, 3);
     const composeButton = searchbox.$.composeButton;
     composeButton.focus();
     assertEquals(composeButton, searchbox.shadowRoot.activeElement);

     const e = new KeyboardEvent(
         'keydown', {key, bubbles: true, cancelable: true, composed: true});
     composeButton.dispatchEvent(e);
     await microtasksFinished();
     assertFalse(e.defaultPrevented, key);
     assertEquals('123', inputEl.value, key);
     assertTrue(!!$$(searchbox.$.input, '#additionalText'), key);
   }
 });

 // Undo restores the caret the user accepted the additional text from, even if
 // the edit history last recorded a different selection.
 test('UndoAfterAcceptingAdditionalTextRestoresCaret', async () => {
   const inputEl = searchbox.$.input.inputElement;
   async function paste(text: string) {
     const dataTransfer = new DataTransfer();
     dataTransfer.setData('text/plain', text);
     searchbox.$.input.dispatchEvent(new ClipboardEvent(
         'paste', {clipboardData: dataTransfer, cancelable: true}));
     await microtasksFinished();
   }
   // Type '123' such that the edit history's last selection is the caret
   // after '12', rather than at the end.
   await paste('3');
   inputEl.setSelectionRange(0, 0);
   await paste('12');
   assertEquals('123', inputEl.value);
   assertEquals(2, inputEl.selectionStart);

   await showResultsWithAdditionalText();
   inputEl.setSelectionRange(3, 3);
   assertTrue(dispatchKeydown({key: 'ArrowRight'}).defaultPrevented);
   await microtasksFinished();
   assertEquals(kAdditionalTextUrl, inputEl.value);

   dispatchKeydown({key: 'z', ctrlKey: !isMac, metaKey: isMac});
   await microtasksFinished();
   assertEquals('123', inputEl.value);
   assertEquals(3, inputEl.selectionStart);
   assertEquals(3, inputEl.selectionEnd);
 });

 // Accepting inline autocompletion, e.g. with ArrowRight, doesn't change the
 // default match, so its additional text stays, and a second ArrowRight
 // accepts the URL it shows.
 test('AcceptingInlineAutocompletionKeepsAdditionalText', async () => {
   searchbox.$.input.focus();
   const inputEl =
       await showResultsWithAdditionalText({inlineAutocompletion: ' title'});
   assertEquals('123 title', inputEl.value);

   // Collapse the selection to the end, like ArrowRight's default action.
   await acceptInlineAutocompletion(inputEl);
   assertEquals('123 title', inputEl.value);
   const lastInput = searchbox.getInputElement().lastInput();
   assertEquals('123 title', lastInput.text);
   assertEquals('', lastInput.inline);
   const additionalText = $$(searchbox.$.input, '#additionalText');
   assertTrue(!!additionalText);
   assertEquals(' - ' + kAdditionalTextUrl, additionalText.textContent);

   const e = dispatchKeydown({key: 'ArrowRight'});
   await microtasksFinished();
   assertTrue(e.defaultPrevented);
   assertEquals(kAdditionalTextUrl, inputEl.value);
   assertEquals(null, $$(searchbox.$.input, '#additionalText'));
   assertEquals(0, testProxy.handler.getCallCount('queryAutocomplete'));
   assertTrue(searchbox.dropdownIsVisible);
 });

 // The default match stays selected after accepting the URL it shows as
 // additional text, so Enter opens it.
 test('EnterAfterAcceptingAdditionalTextOpensDefaultMatch', async () => {
   const inputEl = await showResultsWithAdditionalText();
   inputEl.setSelectionRange(3, 3);
   assertTrue(dispatchKeydown({key: 'End'}).defaultPrevented);
   await microtasksFinished();
   assertEquals(kAdditionalTextUrl, inputEl.value);

   const enter = dispatchKeydown({key: 'Enter'});
   const [, line, url] =
       await testProxy.handler.whenCalled('openAutocompleteMatch');
   assertTrue(enter.defaultPrevented);
   assertEquals(0, line);
   assertEquals('https://' + kAdditionalTextUrl, url);
   assertEquals(kAdditionalTextUrl, inputEl.value);
 });

 // After accepting additional text, returning to match 0 (ArrowDown then
 // ArrowUp, or Escape) or pressing Enter keeps the accepted URL and does not
 // reapply the default match's old inline autocompletion, additional text, or
 // query-based emphasis.
 test(
     'ReturningToMatch0AfterAcceptingAdditionalTextKeepsAcceptedText',
     async () => {
       searchbox.$.input.focus();
       const inputEl = await showResultsWithAdditionalText({
         inlineAutocompletion: ' title',
         urlEmphasis: {
           deemphasisMode: UrlDeemphasisMode.kAllButHost,
           textIsUrl: true,
           schemeRange: {start: 0, end: 0},
           hostRange: {start: 0, end: 9},
           schemeStrikeThrough: false,
           schemeDangerous: false,
         },
       });
       assertEquals('123 title', inputEl.value);

       // Accept inline autocompletion first (like ArrowRight's default action),
       // leaving `defaultMatch.inlineAutocompletion` stale on the cached match.
       inputEl.setSelectionRange(9, 9);
       document.dispatchEvent(new Event('selectionchange'));
       await microtasksFinished();
       assertEquals('123 title', inputEl.value);

       // Second ArrowRight accepts the additional text URL.
       assertTrue(dispatchKeydown({key: 'ArrowRight'}).defaultPrevented);
       await microtasksFinished();
       assertEquals(kAdditionalTextUrl, inputEl.value);
       assertEquals(kAdditionalTextUrl, searchbox.lastQueriedInput);
       assertEquals(null, searchbox.$.input.urlEmphasis);
       assertTrue(!!searchbox.result);
       assertTrue(!!searchbox.result.matches[0]);
       assertEquals(' title', searchbox.result.matches[0].inlineAutocompletion);

       // ArrowDown to match 1, then ArrowUp back to match 0.
       dispatchKeydown({key: 'ArrowDown'});
       await microtasksFinished();
       assertEquals(1, searchbox.matchIndex);
       assertEquals('123', inputEl.value);

       dispatchKeydown({key: 'ArrowUp'});
       await microtasksFinished();
       assertEquals(0, searchbox.matchIndex);
       assertEquals(kAdditionalTextUrl, inputEl.value);
       assertEquals('', searchbox.getInputElement().lastInput().inline);
       assertEquals(null, $$(searchbox.$.input, '#additionalText'));
       assertEquals(null, searchbox.$.input.urlEmphasis);

       // ArrowDown to match 1, then Escape reverts temporary text to the
       // accepted URL rather than the old typed query.
       dispatchKeydown({key: 'ArrowDown'});
       await microtasksFinished();
       assertEquals(1, searchbox.matchIndex);
       assertEquals('123', inputEl.value);

       dispatchKeydown({key: 'Escape'});
       await microtasksFinished();
       assertEquals(0, searchbox.matchIndex);
       assertEquals(kAdditionalTextUrl, inputEl.value);
       assertEquals('', searchbox.getInputElement().lastInput().inline);
       assertEquals(null, $$(searchbox.$.input, '#additionalText'));
       assertEquals(null, searchbox.$.input.urlEmphasis);

       // Pressing Enter keeps the accepted URL without reapplying stale inline
       // autocompletion.
       const enter = dispatchKeydown({key: 'Enter'});
       const [, line, url] =
           await testProxy.handler.whenCalled('openAutocompleteMatch');
       assertTrue(enter.defaultPrevented);
       assertEquals(0, line);
       assertEquals('https://' + kAdditionalTextUrl, url);
       assertEquals(kAdditionalTextUrl, inputEl.value);
     });

 // A new query after accepting additional text lets its results apply their
 // default match's inline autocompletion and additional text again.
 test(
     'NewQueryAfterAcceptingAdditionalTextRestoresAutocompletion', async () => {
       const inputEl = searchbox.getInputElement().inputElement;
       inputEl.focus();
       callbackRouter.setInputState(createDefaultOmniboxInputState({
         text: '',
         isFocused: true,
       }));
       await microtasksFinished();
       await showResultsWithAdditionalText({inlineAutocompletion: ' title'});
       inputEl.setSelectionRange(9, 9);
       document.dispatchEvent(new Event('selectionchange'));
       await microtasksFinished();
       assertTrue(dispatchKeydown({key: 'ArrowRight'}).defaultPrevented);
       await microtasksFinished();
       assertEquals(kAdditionalTextUrl, inputEl.value);

       // Retyping '123' starts a new query.
       inputEl.value = '123';
       inputEl.setSelectionRange(3, 3);
       inputEl.dispatchEvent(
           new InputEvent('input', {bubbles: true, composed: true}));
       await microtasksFinished();
       assertEquals(1, testProxy.handler.getCallCount('queryAutocomplete'));

       // Its default match shows its inline autocompletion and additional
       // text, including after arrowing down and back up to it.
       await showResultsWithAdditionalText({inlineAutocompletion: ' title'});
       assertEquals('123 title', inputEl.value);
       dispatchKeydown({key: 'ArrowDown'});
       await microtasksFinished();
       assertEquals(1, searchbox.matchIndex);
       dispatchKeydown({key: 'ArrowUp'});
       await microtasksFinished();
       assertEquals(0, searchbox.matchIndex);
       assertEquals('123 title', inputEl.value);
       assertEquals(' title', searchbox.getInputElement().lastInput().inline);
       const additionalText = $$(searchbox.$.input, '#additionalText');
       assertTrue(!!additionalText);
       assertEquals(' - ' + kAdditionalTextUrl, additionalText.textContent);
     });

 // Types `typed` and shows results whose default match inline autocompletes
 // `inlineAutocompletion`, e.g. the rest of a page title, and goes to
 // `destinationUrl`, and fills `fillIntoEdit`, or `destinationUrl` by default.
 // Its second match is `otherMatch`.
 async function showJavascriptResults({
   typed = 'jav',
   inlineAutocompletion = '',
   destinationUrl = 'https://example.com/',
   fillIntoEdit = '',
   otherMatch = createSearchMatch({fillIntoEdit: 'other'}),
 } = {}): Promise<HTMLInputElement|HTMLTextAreaElement> {
   // Edits only query autocomplete after the initial input state.
   callbackRouter.setInputState(
       createDefaultOmniboxInputState({text: '', isFocused: true}));
   await microtasksFinished();
   searchbox.$.input.focus();
   await typeIntoInput(typed);
   testProxy.page.autocompleteResultChanged(createAutocompleteResult({
     queryId: searchbox.activeQueryId,
     input: typed,
     matches: [
       createSearchMatch({
         allowedToBeDefaultMatch: true,
         isSearchType: false,
         destinationUrl,
         fillIntoEdit: fillIntoEdit || destinationUrl,
         inlineAutocompletion,
       }),
       otherMatch,
     ],
   }));
   await microtasksFinished();
   assertTrue(searchbox.dropdownIsVisible);
   testProxy.handler.reset();
   return searchbox.getInputElement().inputElement;
 }

 // Accepting an inline autocompletion, e.g. of a page title, that adds a
 // "javascript:" scheme doesn't change it, but editing it strips the scheme,
 // so that it doesn't run as a URL in the current page.
 test('EditingAcceptedJavascriptInlineAutocompletionStripsScheme', async () => {
   const inputEl =
       await showJavascriptResults({inlineAutocompletion: 'ascript:alert(1)'});
   assertEquals('javascript:alert(1)', inputEl.value);

   await acceptInlineAutocompletion(inputEl);
   assertEquals('javascript:alert(1)', inputEl.value);
   assertEquals(0, testProxy.handler.getCallCount('queryAutocomplete'));

   await typeIntoInput(';', {append: true});
   assertEquals('alert(1);', inputEl.value);
   assertEquals('alert(1);'.length, inputEl.selectionStart);
   assertEquals('alert(1);', getLastQueriedText());
 });

 // Stripping keeps the caret where the user edits, e.g. in the middle of the
 // text.
 test(
     'EditingMiddleOfAcceptedJavascriptInlineAutocompletionKeepsCaret',
     async () => {
       const inputEl = await showJavascriptResults(
           {inlineAutocompletion: 'ascript:alert(1)'});
       await acceptInlineAutocompletion(inputEl);

       // Type '2' between '(' and '1'.
       inputEl.value = 'javascript:alert(21)';
       inputEl.setSelectionRange(18, 18);
       inputEl.dispatchEvent(
           new InputEvent('input', {bubbles: true, composed: true}));
       await microtasksFinished();
       assertEquals('alert(21)', inputEl.value);
       assertEquals('alert(2'.length, inputEl.selectionStart);
       assertEquals('alert(2'.length, inputEl.selectionEnd);
     });

 // Stripping keeps the edit history consistent: later edits apply where the
 // user makes them, and undo goes back to the text before accepting the inline
 // autocompletion rather than to the "javascript:" text.
 test('StrippingJavascriptSchemeKeepsEditHistory', async () => {
   const inputEl =
       await showJavascriptResults({inlineAutocompletion: 'ascript:alert(1)'});
   await acceptInlineAutocompletion(inputEl);

   await typeIntoInput(';', {append: true});
   assertEquals('alert(1);', inputEl.value);
   await typeIntoInput('2', {append: true});
   assertEquals('alert(1);2', inputEl.value);

   async function undo() {
     inputEl.dispatchEvent(new InputEvent('beforeinput', {
       inputType: 'historyUndo',
       bubbles: true,
       composed: true,
       cancelable: true,
     }));
     await microtasksFinished();
   }
   await undo();
   assertEquals('alert(1);', inputEl.value);
   await undo();
   assertEquals('jav', inputEl.value);
 });

 // ...but stripped if only the match's text is "javascript:", not its URL,
 // e.g. a search query's.
 test(
     'EditingAcceptedJavascriptQueryInlineAutocompletionStripsScheme',
     async () => {
       const inputEl = await showJavascriptResults({
         inlineAutocompletion: 'ascript:alert(1)',
         destinationUrl: 'https://example.com/search?q=javascript',
         fillIntoEdit: 'javascript:alert(1)',
       });
       await acceptInlineAutocompletion(inputEl);
       await typeIntoInput(';', {append: true});
       assertEquals('alert(1);', inputEl.value);
     });

 // Deleting when stripping still counts as deleting, so the deleted text isn't
 // inline autocompleted right back.
 test(
     'DeletingAcceptedJavascriptInlineAutocompletionPreventsInlining',
     async () => {
       const inputEl = await showJavascriptResults(
           {inlineAutocompletion: 'ascript:example.com'});
       await acceptInlineAutocompletion(inputEl);

       // Backspace the last character.
       inputEl.value = 'javascript:example.co';
       inputEl.setSelectionRange(inputEl.value.length, inputEl.value.length);
       inputEl.dispatchEvent(new InputEvent('input', {
         bubbles: true,
         composed: true,
         inputType: 'deleteContentBackward',
       }));
       await microtasksFinished();
       assertEquals('example.co', inputEl.value);
       const calls = testProxy.handler.getArgs('queryAutocomplete');
       const [, , queryText, preventInlineAutocomplete] =
           calls[calls.length - 1];
       assertEquals('example.co', queryText);
       assertTrue(preventInlineAutocomplete);
     });

 // A "javascript:" scheme is kept if the text is the match's own javascript:
 // URL, e.g. a bookmarklet's.
 test('EditingAcceptedBookmarkletInlineAutocompletionKeepsScheme', async () => {
   const inputEl = await showJavascriptResults({
     inlineAutocompletion: 'ascript:alert(1)',
     destinationUrl: 'javascript:alert(1)',
   });
   await acceptInlineAutocompletion(inputEl);
   await typeIntoInput(';', {append: true});
   assertEquals('javascript:alert(1);', inputEl.value);
   assertEquals('javascript:alert(1);', getLastQueriedText());
 });

 // A "javascript:" scheme the user typed is kept.
 test(
     'EditingAcceptedInlineAutocompletionKeepsTypedJavascriptScheme',
     async () => {
       const inputEl = await showJavascriptResults(
           {typed: 'javascript: xyz', inlineAutocompletion: ' abc'});
       await acceptInlineAutocompletion(inputEl);
       await typeIntoInput(';', {append: true});
       assertEquals('javascript: xyz abc;', inputEl.value);
       assertEquals('javascript: xyz abc;', getLastQueriedText());
     });

 // Typing a "javascript:" URL keeps it.
 test('TypingJavascriptUrlKeepsScheme', async () => {
   const inputEl = await showJavascriptResults({typed: 'javascript'});
   await typeIntoInput(':', {append: true});
   assertEquals('javascript:', inputEl.value);
   assertEquals('javascript:', getLastQueriedText());
 });

 // Editing the text of a match selected with the arrow keys strips a
 // "javascript:" scheme that isn't part of the match's URL, e.g. of a search
 // suggestion.
 test('EditingSelectedJavascriptSuggestionStripsScheme', async () => {
   const inputEl = await showJavascriptResults({
     otherMatch: createSearchMatch({
       destinationUrl: 'https://example.com/search?q=javascript',
       fillIntoEdit: 'javascript:alert(1)',
     }),
   });
   await searchbox.handleKeyNavigation(new KeyboardEvent(
       'keydown', {bubbles: true, cancelable: true, key: 'ArrowDown'}));
   await microtasksFinished();
   assertEquals('javascript:alert(1)', inputEl.value);

   await typeIntoInput(';', {append: true});
   assertEquals('alert(1);', inputEl.value);
   assertEquals('alert(1);', getLastQueriedText());
 });

 // Editing the text of a match whose URL is that "javascript:" text, e.g. a
 // bookmarklet, keeps the scheme.
 test('EditingSelectedBookmarkletKeepsScheme', async () => {
   const inputEl = await showJavascriptResults({
     otherMatch: createSearchMatch({
       isSearchType: false,
       destinationUrl: 'javascript:alert(1)',
       fillIntoEdit: 'javascript:alert(1)',
     }),
   });
   await searchbox.handleKeyNavigation(new KeyboardEvent(
       'keydown', {bubbles: true, cancelable: true, key: 'ArrowDown'}));
   await microtasksFinished();
   assertEquals('javascript:alert(1)', inputEl.value);

   await typeIntoInput(';', {append: true});
   assertEquals('javascript:alert(1);', inputEl.value);
   assertEquals('javascript:alert(1);', getLastQueriedText());
 });

 // Closes the dropdown with Escape, which clears the matches and what the user
 // typed, but keeps the text.
 async function closeDropdownWithEscape(
     inputEl: HTMLInputElement|HTMLTextAreaElement) {
   const text = inputEl.value;
   dispatchKeydown({key: 'Escape'});
   await microtasksFinished();
   assertFalse(searchbox.dropdownIsVisible);
   assertEquals(null, searchbox.lastQueriedInput);
   assertEquals(text, inputEl.value);
 }

 // After the matches are cleared, e.g. by Escape or blur, editing still strips
 // a "javascript:" scheme the user didn't type...
 test(
     'EditingJavascriptInlineAutocompletionAfterEscapeStripsScheme',
     async () => {
       const inputEl = await showJavascriptResults(
           {inlineAutocompletion: 'ascript:alert(1)'});
       await acceptInlineAutocompletion(inputEl);
       await closeDropdownWithEscape(inputEl);
       await typeIntoInput(';', {append: true});
       assertEquals('alert(1);', inputEl.value);
     });

 // ...but keeps a bookmarklet's.
 test('EditingBookmarkletAfterEscapeKeepsScheme', async () => {
   const inputEl = await showJavascriptResults({
     inlineAutocompletion: 'ascript:alert(1)',
     destinationUrl: 'javascript:alert(1)',
   });
   await acceptInlineAutocompletion(inputEl);
   await closeDropdownWithEscape(inputEl);
   await typeIntoInput(';', {append: true});
   assertEquals('javascript:alert(1);', inputEl.value);
 });

 // Blurs and refocuses the searchbox via Mojo IPC, which clears the matches
 // and what the user typed, while keeping the displayed text.
 async function blurAndRefocus(inputEl: HTMLInputElement|HTMLTextAreaElement) {
   const text = inputEl.value;
   callbackRouter.setFocus(
       false, /*queryZps=*/ false, /*selectAll=*/ false,
       /*showFullUrl=*/ false);
   await microtasksFinished();
   assertFalse(searchbox.dropdownIsVisible);
   assertEquals(null, searchbox.lastQueriedInput);
   assertEquals(text, inputEl.value);

   callbackRouter.setFocus(
       true, /*queryZps=*/ false, /*selectAll=*/ false,
       /*showFullUrl=*/ false);
   await microtasksFinished();
 }

 // Blurring with unaccepted inline autocompletion folds the inline text before
 // blurring, so refocusing and prepending whitespace still strips
 // 'javascript:'.
 test(
     'EditingUnacceptedJavascriptInlineAutocompletionAfterBlurStripsScheme',
     async () => {
       const inputEl = await showJavascriptResults(
           {inlineAutocompletion: 'ascript:alert(1)'});
       await blurAndRefocus(inputEl);
       inputEl.value = ' ' + inputEl.value;
       inputEl.setSelectionRange(1, 1);
       inputEl.dispatchEvent(
           new InputEvent('input', {bubbles: true, composed: true}));
       await microtasksFinished();
       assertEquals('alert(1)', inputEl.value);
     });

 // ...but keeps a bookmarklet's after blur.
 test('EditingBookmarkletAfterBlurKeepsScheme', async () => {
   const inputEl = await showJavascriptResults({
     inlineAutocompletion: 'ascript:alert(1)',
     destinationUrl: 'javascript:alert(1)',
   });
   await blurAndRefocus(inputEl);
   await typeIntoInput(';', {append: true});
   assertEquals('javascript:alert(1);', inputEl.value);
 });


 suite('ContextEntrypoint', () => {
   test('CurrentTabChipShown', async () => {
     loadTimeData.overrideValues({
       composeboxShowCurrentTabChip: true,
       composeboxShowChip: true,
     });

     document.body.innerHTML = window.trustedTypes!.emptyHTML;
     searchbox = document.createElement('omnibox-popup-searchbox');
     document.body.appendChild(searchbox);
     searchbox.dropdownIsVisible = true;
     testProxy.initVisibilityPrefs();
     await microtasksFinished();

     const mockTab: TabInfo = {
       tabId: 1,
       title: 'Tab 1',
       url: 'https://tab1.com/',
       showInCurrentTabChip: true,
       showInPreviousTabChip: false,
       isLoading: false,
       recentTab: false,
       lastActive: {internalValue: 1n},
     };

     testProxy.handler.setPromiseResolveFor('getRecentTabs', {tabs: [mockTab]});
     testProxy.page.updateLensSearchEligibility(true);
     testProxy.page.updateContentSharingPolicy(true);

     const result = createAutocompleteResult({
       input: '',
       matches: [],
     });
     testProxy.page.autocompleteResultChanged(result);
     await microtasksFinished();

     callbackRouter.onShow();
     await testProxy.handler.whenCalled('getRecentTabs');
     await microtasksFinished();

     const popupEntrypoint =
         $$(searchbox, 'omnibox-popup-contextual-entrypoint');
     assertTrue(!!popupEntrypoint);
     const chip = $$(popupEntrypoint, 'composebox-current-tab-chip');
     assertTrue(!!chip);
     assertTrue(isVisible(chip));
   });

   test('LensIconShown', async () => {
     loadTimeData.overrideValues({
       composeboxShowLensIcon: true,
       composeboxShowChip: false,
     });

     document.body.innerHTML = window.trustedTypes!.emptyHTML;
     searchbox = document.createElement('omnibox-popup-searchbox');
     document.body.appendChild(searchbox);
     searchbox.dropdownIsVisible = true;
     testProxy.initVisibilityPrefs();
     await microtasksFinished();

     testProxy.page.updateLensSearchEligibility(true);

     const result = createAutocompleteResult({
       input: '',
       matches: [],
     });
     testProxy.page.autocompleteResultChanged(result);
     await microtasksFinished();

     callbackRouter.onShow();
     await microtasksFinished();

     const popupEntrypoint =
         $$(searchbox, 'omnibox-popup-contextual-entrypoint');
     assertTrue(!!popupEntrypoint);
     assertTrue(isVisible($$(popupEntrypoint, '#lensSearchIcon')));
   });

   suite('TallSearchbox', () => {
     let localSearchbox: OmniboxPopupSearchboxElement;

     setup(async () => {
       document.body.innerHTML = window.trustedTypes!.emptyHTML;
       loadTimeData.overrideValues({
         omniboxAimPopupEnabled: true,
         hideClassicContextButton: false,
         searchboxLayoutMode: 'TallBottomContext',
         composeboxShowChip: true,
       });

       localSearchbox = document.createElement('omnibox-popup-searchbox');
       localSearchbox.dropdownIsVisible = true;
       document.body.appendChild(localSearchbox);
       await microtasksFinished();
       testProxy.initVisibilityPrefs();
       await microtasksFinished();
     });

     test('ContextMenuEntrypointHiddenWhenDisabled', async () => {
       testProxy.page.updateAimPopupEligibility(false);
       await microtasksFinished();
       assertFalse(!!getContextualEntrypointButton(localSearchbox));
     });

     test('ShowContextButtonText', async () => {
       const contextualEntrypoint =
           getContextualEntrypointButton(localSearchbox);
       assertTrue(!!contextualEntrypoint);
       if (contextualEntrypoint) {
         const innerEntrypoint =
             $$(contextualEntrypoint,
                'cr-composebox-contextual-entrypoint-button');
         assertTrue(!!innerEntrypoint);
         assertFalse(!!$$(innerEntrypoint, '#description'));
       }

       document.body.innerHTML = window.trustedTypes!.emptyHTML;
       loadTimeData.overrideValues({
         omniboxAimPopupEnabled: true,
         hideClassicContextButton: false,
         composeboxShowContextMenuDescription: true,
         searchboxLayoutMode: 'TallBottomContext',
       });
       localSearchbox = document.createElement('omnibox-popup-searchbox');
       localSearchbox.dropdownIsVisible = true;
       document.body.appendChild(localSearchbox);
       await microtasksFinished();

       testProxy.initVisibilityPrefs();
       testProxy.page.updateAimPopupEligibility(true);
       await microtasksFinished();

       const contextualEntrypoint2 =
           getContextualEntrypointButton(localSearchbox);
       assertTrue(!!contextualEntrypoint2);
       if (contextualEntrypoint2) {
         const newInnerEntrypoint =
             $$(contextualEntrypoint2,
                'cr-composebox-contextual-entrypoint-button');
         assertTrue(!!newInnerEntrypoint);
         const description = $$(newInnerEntrypoint, '#description');
         assertTrue(!!description);
         assertEquals('Add tabs and more', description.textContent.trim());
       }
     });

     test('HideClassicContextButton', async () => {
       const contextualEntrypoint =
           getContextualEntrypointButton(localSearchbox);
       assertTrue(!!contextualEntrypoint);
       assertTrue(isVisible(contextualEntrypoint));

       document.body.innerHTML = window.trustedTypes!.emptyHTML;
       loadTimeData.overrideValues({
         hideClassicContextButton: true,
       });
       localSearchbox = document.createElement('omnibox-popup-searchbox');
       localSearchbox.dropdownIsVisible = true;
       document.body.appendChild(localSearchbox);
       await microtasksFinished();

       testProxy.initVisibilityPrefs();
       testProxy.page.updateAimPopupEligibility(true);
       await microtasksFinished();

       assertFalse(!!getContextualEntrypointButton(localSearchbox));
     });

     test(
         'DropdownVisibleWhenHasContextualChipsEvenWithoutMatches',
         async () => {
           localSearchbox.dropdownIsVisible = false;
           testProxy.page.updateAimPopupEligibility(true);
           testProxy.page.updateLensSearchEligibility(true);
           await microtasksFinished();

           assertTrue(localSearchbox.dropdownIsVisible);
           const contextualEntrypoint =
               getContextualEntrypointButton(localSearchbox);
           assertTrue(!!contextualEntrypoint);
           assertTrue(isVisible(contextualEntrypoint));
         });

     test('DropdownHiddenWhenNotLensEligibleAndNoMatches', async () => {
       localSearchbox.dropdownIsVisible = false;
       testProxy.page.updateAimPopupEligibility(true);
       testProxy.page.updateLensSearchEligibility(false);
       await microtasksFinished();

       assertFalse(localSearchbox.dropdownIsVisible);
       const contextualEntrypoint =
           getContextualEntrypointButton(localSearchbox);
       assertFalse(!!contextualEntrypoint);
     });

     // E.g. in Incognito, where there are no zero-prefix suggestions.
     async function showResultWithoutMatches(showPopupWithoutMatches: boolean) {
       localSearchbox.activeQueryId = 0;
       testProxy.page.autocompleteResultChanged(createAutocompleteResult({
         queryId: 0,
         input: '',
         matches: [],
         showPopupWithoutMatches,
       }));
       await microtasksFinished();
     }

     test('DropdownVisibleForContextEntrypointWithoutMatches', async () => {
       localSearchbox.dropdownIsVisible = false;
       testProxy.page.updateAimPopupEligibility(true);
       await microtasksFinished();
       assertFalse(localSearchbox.dropdownIsVisible);

       await showResultWithoutMatches(/*showPopupWithoutMatches=*/ true);

       assertTrue(localSearchbox.dropdownIsVisible);
       const contextualEntrypoint =
           getContextualEntrypointButton(localSearchbox);
       assertTrue(!!contextualEntrypoint);
       assertTrue(isVisible(contextualEntrypoint));
     });

     test('EscapeHidesContextEntrypointDropdownWithoutMatches', async () => {
       testProxy.page.updateAimPopupEligibility(true);
       await showResultWithoutMatches(/*showPopupWithoutMatches=*/ true);
       assertTrue(localSearchbox.dropdownIsVisible);

       await localSearchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
         key: 'Escape',
         cancelable: true,
       }));
       await microtasksFinished();

       assertFalse(localSearchbox.dropdownIsVisible);
       assertFalse(!!getContextualEntrypointButton(localSearchbox));
       assertEquals(
           OmniboxEscapeAction.kClosePopup,
           handler.getArgs('logEscapeAction')[0]);
     });

     test('DropdownHiddenWithoutMatchesWhenResultCleared', async () => {
       testProxy.page.updateAimPopupEligibility(true);
       await showResultWithoutMatches(/*showPopupWithoutMatches=*/ true);
       assertTrue(localSearchbox.dropdownIsVisible);

       // The browser clears the result, e.g. on blur or when the window moves.
       await showResultWithoutMatches(/*showPopupWithoutMatches=*/ false);

       assertFalse(localSearchbox.dropdownIsVisible);
       assertFalse(!!getContextualEntrypointButton(localSearchbox));
     });

     test('TabMovesBetweenButtonsWithoutMatches', async () => {
       testProxy.page.updateAimPopupEligibility(true);
       testProxy.page.setAimButtonVisible(true);
       localSearchbox.focusInput();
       await showResultWithoutMatches(/*showPopupWithoutMatches=*/ true);
       assertTrue(localSearchbox.dropdownIsVisible);

       async function pressTab(): Promise<KeyboardEvent> {
         const tabEvent = new KeyboardEvent('keydown', {
           key: 'Tab',
           cancelable: true,
           bubbles: true,
         });
         await localSearchbox.handleKeyNavigation(tabEvent);
         await microtasksFinished();
         return tabEvent;
       }

       // Like with matches, Tab moves from the input to the AI Mode button and
       // then to the "+" button.
       assertTrue((await pressTab()).defaultPrevented);
       assertTrue(localSearchbox.isAiModeVirtualFocused());
       assertTrue((await pressTab()).defaultPrevented);
       assertTrue(localSearchbox.isContextEntrypointVirtualFocused());

       // The next Tab cycles back to the input.
       assertTrue((await pressTab()).defaultPrevented);
       assertDeepEquals(kDefaultSelection, localSearchbox.selection);
     });

     test('ClearingUserTextKeepsContextEntrypoint', async () => {
       testProxy.page.updateAimPopupEligibility(true);
       callbackRouter.setInputState(createDefaultOmniboxInputState({
         sequenceNumber: 5,
         isFocused: true,
       }));
       await microtasksFinished();

       // Type some text, then delete it.
       const input = localSearchbox.$.input.inputElement;
       input.value = 'a';
       input.dispatchEvent(new InputEvent(
           'input', {inputType: 'insertText', bubbles: true, composed: true}));
       await microtasksFinished();
       testProxy.handler.reset();
       input.value = '';
       input.dispatchEvent(new InputEvent('input', {
         inputType: 'deleteContentBackward',
         bubbles: true,
         composed: true,
       }));
       await microtasksFinished();

       // Autocomplete runs for the empty input instead of being stopped.
       assertEquals(0, testProxy.handler.getCallCount('stopAutocomplete'));
       assertEquals(1, testProxy.handler.getCallCount('queryAutocomplete'));
       const [, , queriedInput, , , , isOnFocus] =
           testProxy.handler.getArgs('queryAutocomplete')[0];
       assertEquals('', queriedInput);
       assertFalse(isOnFocus);
       assertNotEquals(-1, localSearchbox.activeQueryId);

       // The result for the empty input has no matches, but the dropdown shows
       // the "+" button, like the classic popup.
       testProxy.page.autocompleteResultChanged(createAutocompleteResult({
         queryId: localSearchbox.activeQueryId,
         input: '',
         matches: [],
         showPopupWithoutMatches: true,
       }));
       await microtasksFinished();
       assertTrue(localSearchbox.dropdownIsVisible);
       assertTrue(!!getContextualEntrypointButton(localSearchbox));
     });

     test('DropdownHiddenWhenAskGShowChipDisabledAndNoMatches', async () => {
       document.body.innerHTML = window.trustedTypes!.emptyHTML;
       loadTimeData.overrideValues({composeboxShowChip: false});
       localSearchbox = document.createElement('omnibox-popup-searchbox');
       localSearchbox.dropdownIsVisible = false;
       document.body.appendChild(localSearchbox);
       await microtasksFinished();

       testProxy.page.updateAimPopupEligibility(true);
       testProxy.page.updateLensSearchEligibility(true);
       await microtasksFinished();

       assertFalse(localSearchbox.dropdownIsVisible);
       const contextualEntrypoint =
           getContextualEntrypointButton(localSearchbox);
       assertFalse(!!contextualEntrypoint);
     });

     test('DropdownSuppressedWhenMultilineInputGrows', async () => {
       localSearchbox.multiLineEnabled = true;
       const inputElement = localSearchbox.getInputElement();
       inputElement.multiLineEnabled = true;
       await microtasksFinished();
       localSearchbox.result = createAutocompleteResult({
         input: 'hello world',
         matches: [],
       });
       Object.defineProperty(
           inputElement.shadowRoot.querySelector<HTMLElement>('#input')!,
           'scrollHeight', {value: 60, configurable: true});
       testProxy.page.updateAimPopupEligibility(true);
       testProxy.page.updateLensSearchEligibility(true);
       await microtasksFinished();

       assertFalse(localSearchbox.dropdownIsVisible);
       const contextualEntrypoint =
           getContextualEntrypointButton(localSearchbox);
       assertFalse(!!contextualEntrypoint);
     });
   });

   suite('AimEligibility', () => {
     let localSearchbox: OmniboxPopupSearchboxElement;

     setup(async () => {
       document.body.innerHTML = window.trustedTypes!.emptyHTML;
       loadTimeData.overrideValues({
         hideClassicContextButton: false,
         searchboxLayoutMode: 'TallBottomContext',
       });
       localSearchbox = document.createElement('omnibox-popup-searchbox');
       localSearchbox.dropdownIsVisible = true;
       document.body.appendChild(localSearchbox);
       await microtasksFinished();

       testProxy.initVisibilityPrefs();
       await microtasksFinished();
     });

     test('AimEligibility', async () => {
       testProxy.page.updateAimPopupEligibility(false);
       await microtasksFinished();
       let contextualEntrypoint = getContextualEntrypointButton(localSearchbox);
       assertFalse(!!contextualEntrypoint);

       testProxy.page.updateAimPopupEligibility(true);
       await microtasksFinished();
       contextualEntrypoint = getContextualEntrypointButton(localSearchbox);
       assertTrue(!!contextualEntrypoint);
       assertTrue(isVisible(contextualEntrypoint));

       testProxy.page.updateAimPopupEligibility(false);
       await microtasksFinished();
       contextualEntrypoint = getContextualEntrypointButton(localSearchbox);
       assertFalse(!!contextualEntrypoint);
     });

     test('DisallowedInputsHidesEntrypoint', async () => {
       document.body.innerHTML = window.trustedTypes!.emptyHTML;
       loadTimeData.overrideValues({
         hideClassicContextButton: false,
         searchboxLayoutMode: 'TallBottomContext',
       });
       localSearchbox = document.createElement('omnibox-popup-searchbox');
       document.body.appendChild(localSearchbox);
       localSearchbox.dropdownIsVisible = true;

       testProxy.initVisibilityPrefs();
       testProxy.page.updateAimPopupEligibility(true);
       await microtasksFinished();

       testProxy.page.onInputStateChanged({
         ...createDefaultInputState(),
         allowedModels: [],
         allowedTools: [],
         allowedInputTypes: [],
       });
       await microtasksFinished();

       const popupEntrypoint =
           $$(localSearchbox, 'omnibox-popup-contextual-entrypoint');
       assertTrue(!!popupEntrypoint);
       const contextualEntrypoint =
           $$(popupEntrypoint, 'omnibox-popup-contextual-entrypoint-button');
       assertFalse(!!contextualEntrypoint);
     });
   });
 });

 test('HandlesClearPopup', async () => {
   // Populate autocomplete result to show dropdown.
   searchbox.onAutocompleteResultChanged(createAutocompleteResult({
     queryId: searchbox.activeQueryId,
     sequenceId: 123,
     input: 'test',
     matches: [createSearchMatch()],
   }));
   await microtasksFinished();
   assertTrue(searchbox.dropdownIsVisible);

   // Trigger clearPopup callback from Mojo.
   callbackRouter.clearPopup();
   await microtasksFinished();

   // Ensure result is null, dropdown is closed, and input text is cleared.
   assertFalse(searchbox.dropdownIsVisible);
   assertFalse(!!searchbox.result);
   assertEquals('', searchbox.$.input.lastInput().text);
 });

 test('ClearsAutocompleteMatchesOnSetInputState', async () => {
   // Populate autocomplete result to show dropdown.
   searchbox.onAutocompleteResultChanged(createAutocompleteResult({
     queryId: searchbox.activeQueryId,
     sequenceId: 123,
     input: 'test',
     matches: [createSearchMatch()],
   }));
   await microtasksFinished();
   assertTrue(searchbox.dropdownIsVisible);

   // Update input state via Mojo (simulating tab switch / state reset).
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     text: 'new tab input',
     isFocused: true,
     isTabSwitch: true,
   }));
   await microtasksFinished();

   // Ensure matches and dropdown are cleared for the new input state.
   assertFalse(searchbox.dropdownIsVisible);
   assertFalse(!!searchbox.result);

   // Populate autocomplete result again on Tab 2.
   searchbox.onAutocompleteResultChanged(createAutocompleteResult({
     queryId: searchbox.activeQueryId,
     sequenceId: 124,
     input: 'test2',
     matches: [createSearchMatch()],
   }));
   await microtasksFinished();
   assertTrue(searchbox.dropdownIsVisible);

   // Update input state to enter keyword mode.
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     tabId: 2,
     text: 'test2',
     isFocused: true,
     keywordModel: {
       type: KeywordType.kInKeyword,
       keyword: 'google.com',
       displayText: 'Search Google',
       iconPath: '',
       placeholder: '',
     },
   }));
   await microtasksFinished();

   // Ensure matches are cleared on keyword change.
   assertFalse(searchbox.dropdownIsVisible);
   assertFalse(!!searchbox.result);
 });
});

suite('OmniboxPopupSearchboxIconAndTabNavigationTest', function() {
  registerSearchboxSuiteHooks();

 suite('InputIconState', () => {
   test('InputMatchUpdatesWithSelectedMatch', async () => {
     const navMatch = createSearchMatch({
       suggestTemplate: createSuggestTemplateInfo({primaryText: 'example.com'}),
       destinationUrl: 'https://example.com/',
       isSearchType: false,
       type: 'history-url',
     });
     const searchMatch = createSearchMatch({
       suggestTemplate:
           createSuggestTemplateInfo({primaryText: 'example query'}),
       destinationUrl: 'https://www.google.com/search?q=example',
       isSearchType: true,
       type: 'search-what-you-typed',
     });

     searchbox.activeQueryId = 0;
     const result = createAutocompleteResult({
       input: 'example',
       matches: [navMatch, searchMatch],
       queryId: 0,
     });
     testProxy.page.autocompleteResultChanged(result);
     await microtasksFinished();

     // With no match selected while typing, input's selectedMatch should be
     // null.
     assertEquals(-1, searchbox.selection.line);
     assertEquals(null, searchbox.$.input.selectedMatch);

     // When navigating to match 1, input's selectedMatch should be match 1.
     searchbox.setSelection(
         {line: 1, state: SelectionLineState.kNormal, actionIndex: 0});
     await microtasksFinished();
     assertEquals(
         searchbox.result!.matches[1], searchbox.$.input.selectedMatch);
     assertEquals(
         'example query',
         searchbox.$.input.selectedMatch?.suggestTemplate.primaryText.text);

     // When navigating to match 0, input's selectedMatch should be match 0.
     searchbox.setSelection(
         {line: 0, state: SelectionLineState.kNormal, actionIndex: 0});
     await microtasksFinished();
     assertEquals(
         searchbox.result!.matches[0], searchbox.$.input.selectedMatch);
     assertEquals(
         'example.com',
         searchbox.$.input.selectedMatch?.suggestTemplate.primaryText.text);

     // When navigating back to unselected, input's selectedMatch should return
     // to null.
     searchbox.setSelection(kDefaultSelection);
     await microtasksFinished();
     assertEquals(null, searchbox.$.input.selectedMatch);
   });

   test('InputMatchClearsWhenCutEmptiesInput', async () => {
     const navMatch = createSearchMatch({
       suggestTemplate: createSuggestTemplateInfo({primaryText: 'example.com'}),
       destinationUrl: 'https://example.com/',
       isSearchType: false,
       type: 'history-url',
     });
     const searchMatch = createSearchMatch({
       suggestTemplate:
           createSuggestTemplateInfo({primaryText: 'example query'}),
       destinationUrl: 'https://www.google.com/search?q=example',
       isSearchType: true,
       type: 'search-what-you-typed',
     });

     searchbox.activeQueryId = 0;
     const result = createAutocompleteResult({
       input: 'example',
       matches: [navMatch, searchMatch],
       queryId: 0,
     });
     testProxy.page.autocompleteResultChanged(result);
     await microtasksFinished();

     // With no match selected while typing, input's selectedMatch should be
     // null.
     assertEquals(-1, searchbox.selection.line);
     assertEquals(null, searchbox.$.input.selectedMatch);

     // When navigating to match 0, input's selectedMatch should be match 0.
     searchbox.setSelection(
         {line: 0, state: SelectionLineState.kNormal, actionIndex: 0});
     await microtasksFinished();
     assertEquals(
         searchbox.result!.matches[0], searchbox.$.input.selectedMatch);
     assertEquals(
         'example.com',
         searchbox.$.input.selectedMatch?.suggestTemplate.primaryText.text);

     searchbox.clearAutocompleteMatches();  // Closes the popup, as Esc does.
     await microtasksFinished();

     const input = searchbox.$.input.inputElement;
     input.setSelectionRange(0, input.value.length);
     searchbox.$.input.dispatchEvent(new ClipboardEvent(
         'cut', {bubbles: true, cancelable: true, composed: true}));
     await microtasksFinished();
     assertEquals(null, searchbox.$.input.selectedMatch, 'after cut');

     // Typing again before results arrive shouldn't bring the old match back.
     input.value = 'g';
     input.setSelectionRange(1, 1);
     input.dispatchEvent(
         new InputEvent('input', {bubbles: true, composed: true}));
     await microtasksFinished();
     assertEquals(null, searchbox.$.input.selectedMatch, 'after retyping');
   });

   test(
       'SelectedMatchPreservedForInputOnBlurWhenUserInputInProgress',
       async () => {
         callbackRouter.setInputState(createDefaultOmniboxInputState({
           isFocused: true,
           userInputInProgress: true,
           text: 'example',
           permanentDisplayText: 'https://example.com/',
           fullUrl: 'https://example.com/',
         }));
         await microtasksFinished();

         const navMatch = createSearchMatch({
           suggestTemplate:
               createSuggestTemplateInfo({primaryText: 'example.com'}),
           destinationUrl: 'https://example.com/',
           allowedToBeDefaultMatch: true,
           isSearchType: false,
         });
         searchbox.activeQueryId = 0;
         const result = createAutocompleteResult({
           input: 'example',
           matches: [navMatch],
           queryId: 0,
         });
         testProxy.page.autocompleteResultChanged(result);
         await microtasksFinished();

         searchbox.setSelection(
             {line: 0, state: SelectionLineState.kNormal, actionIndex: 0});
         await microtasksFinished();
         assertEquals(
             'example.com',
             searchbox.$.input.selectedMatch?.suggestTemplate.primaryText.text);

         // Defocus / blur the omnibox (handleFocusLost_ clears autocomplete
         // matches).
         callbackRouter.setFocus(
             false, /*queryZps=*/ false, /*selectAll=*/ false,
             /*showFullUrl=*/ false);
         await microtasksFinished();

         // Verify autocomplete result was cleared on the searchbox component.
         assertEquals(null, searchbox.result);
         assertEquals(null, searchbox.selectedMatch);

         // But input's selectedMatch should be preserved for the icon because
         // user input is still in progress.
         assertEquals(
             'example.com',
             searchbox.$.input.selectedMatch?.suggestTemplate.primaryText.text);

         // When reverting (user input is no longer in progress), selectedMatch
         // for input is cleared.
         callbackRouter.setInputState(createDefaultOmniboxInputState({
           isFocused: false,
           userInputInProgress: false,
           text: 'https://example.com/',
         }));
         await microtasksFinished();
         callbackRouter.setInputState(createDefaultOmniboxInputState(
             {isFocused: true, userInputInProgress: true, text: 'e'}));
         await microtasksFinished();
         assertEquals(null, searchbox.$.input.selectedMatch);
       });

   test(
       'SelectedMatchRestoredForInputOnTabSwitchWithCurrentMatch', async () => {
         const navMatch = createSearchMatch({
           suggestTemplate:
               createSuggestTemplateInfo({primaryText: 'espn.com'}),
           destinationUrl: 'https://espn.com/',
           allowedToBeDefaultMatch: true,
           isSearchType: false,
         });

         // Simulate restoring state from a tab switch where user input was in
         // progress and currentMatch is provided by C++ OmniboxInputState.
         callbackRouter.setInputState(createDefaultOmniboxInputState({
           isFocused: true,
           userInputInProgress: true,
           isTabSwitch: true,
           text: 'espn.com',
           permanentDisplayText: 'https://google.com/',
           fullUrl: 'https://google.com/',
           currentMatch: navMatch,
         }));
         await microtasksFinished();

         // Autocomplete result should be cleared on tab switch.
         assertEquals(null, searchbox.result);
         assertEquals(null, searchbox.selectedMatch);

         // But input's selectedMatch should be restored from currentMatch for
         // the icon since user input is in progress.
         assertEquals(
             'espn.com',
             searchbox.$.input.selectedMatch?.suggestTemplate.primaryText.text);

         // When reverting, selectedMatch for input is cleared.
         callbackRouter.setInputState(createDefaultOmniboxInputState({
           isFocused: false,
           userInputInProgress: false,
           text: 'https://google.com/',
         }));
         await microtasksFinished();
         callbackRouter.setInputState(createDefaultOmniboxInputState(
             {isFocused: true, userInputInProgress: true, text: 'e'}));
         await microtasksFinished();
         assertEquals(null, searchbox.$.input.selectedMatch);
       });

   test('UneditedPageUrlProvidesPageUrl', async () => {
     // When input is unedited on a regular webpage URL (e.g. badssl or initial
     // page focus):
     callbackRouter.setInputState(createDefaultOmniboxInputState({
       userInputInProgress: false,
       permanentDisplayText: 'https://expired.badssl.com/',
       fullUrl: 'https://expired.badssl.com/',
     }));
     await microtasksFinished();

     // pageUrl should be passed to input element while selectedMatch is null.
     assertEquals('https://expired.badssl.com/', searchbox.$.input.pageUrl);
     assertEquals(null, searchbox.$.input.selectedMatch);

     // On NTP, pageUrl should be empty (to show Super G default icon).
     callbackRouter.setInputState(createDefaultOmniboxInputState({
       userInputInProgress: false,
       permanentDisplayText: 'chrome://newtab',
       fullUrl: 'chrome://newtab/',
     }));
     await microtasksFinished();
     assertEquals('', searchbox.$.input.pageUrl);
     assertEquals(null, searchbox.$.input.selectedMatch);

     // On about:blank, pageUrl should be preserved to show generic globe icon
     // instead of Super G default icon.
     callbackRouter.setInputState(createDefaultOmniboxInputState({
       userInputInProgress: false,
       permanentDisplayText: 'about:blank',
       fullUrl: 'about:blank',
     }));
     await microtasksFinished();
     assertEquals('about:blank', searchbox.$.input.pageUrl);
     assertEquals(null, searchbox.$.input.selectedMatch);

     // When the user starts typing (userInputInProgress becomes true), pageUrl
     // becomes empty.
     callbackRouter.setInputState(createDefaultOmniboxInputState({
       userInputInProgress: true,
       text: 'search query',
     }));
     await microtasksFinished();
     assertEquals('', searchbox.$.input.pageUrl);
     assertEquals(null, searchbox.$.input.selectedMatch);
   });

   test('HandlesSetDefaultSearchProvider', async () => {
     const customIcon =
         'chrome://favicon2/?iconUrl=https%3A%2F%2Fexample.com%2Ffavicon.ico';
     callbackRouter.setDefaultSearchProvider(
         customIcon, PlaceholderType.kSearchOrTypeUrl, 'Example');
     await microtasksFinished();
     await searchbox.$.input.updateComplete;
     assertEquals(customIcon, searchbox.$.input.searchboxIcon);
     // The DSE placeholder is only used while the AIM button has focus.
     assertEquals('', searchbox.$.input.placeholderText);
     testProxy.page.setAimButtonVisible(true);
     await microtasksFinished();
     searchbox.$.composeButton.focus();
     await microtasksFinished();
     await searchbox.$.input.updateComplete;
     // The WebUI localizes the placeholder from its type.
     assertEquals(
         'Search Example or type a URL', searchbox.$.input.placeholderText);

     callbackRouter.setDefaultSearchProvider(
         customIcon, PlaceholderType.kAskOrTypeUrl, 'Google');
     await microtasksFinished();
     await searchbox.$.input.updateComplete;
     assertEquals(
         'Ask Google or type a URL', searchbox.$.input.placeholderText);

     callbackRouter.setDefaultSearchProvider(
         customIcon, PlaceholderType.kNone, '');
     await microtasksFinished();
     await searchbox.$.input.updateComplete;
     assertEquals('', searchbox.$.input.placeholderText);
   });
 });

 test('FocusLostHidesAimButton', async () => {
   // Explicitly set focus and enable AIM button visibility.
   callbackRouter.setFocus(
       true, /*queryZps=*/ false, /*selectAll=*/ false, /*showFullUrl=*/ false);
   testProxy.page.setAimButtonVisible(true);
   await microtasksFinished();

   const composeButton = searchbox.$.composeButton;
   assertTrue(!!composeButton);
   assertTrue(isVisible(composeButton));

   // When focus is lost, AIM button should be hidden.
   callbackRouter.setFocus(
       false, /*queryZps=*/ false, /*selectAll=*/ false,
       /*showFullUrl=*/ false);
   await microtasksFinished();

   assertFalse(isVisible(composeButton));

   // Refocus, then type text into the Omnibox.
   callbackRouter.setFocus(
       true, /*queryZps=*/ true, /*selectAll=*/ false, /*showFullUrl=*/ false);
   searchbox.getInputElement().setInputText('temporary text');
   testProxy.page.setAimButtonVisible(true);
   await microtasksFinished();

   assertTrue(isVisible(composeButton));

   // If focus is lost with temporary text in the Omnibox, then AIM button
   // should be hidden.
   callbackRouter.setFocus(
       false, /*queryZps=*/ false, /*selectAll=*/ false,
       /*showFullUrl=*/ false);
   await microtasksFinished();

   assertFalse(isVisible(composeButton));
   assertEquals(
       'temporary text', searchbox.getInputElement().inputElement.value);
 });

 test('TabKeyWithVirtualFocusNavigatesToKeywordChip', async () => {
   const match = createSearchMatch({
     allowedToBeDefaultMatch: true,
     fillIntoEdit: 'youtube.com',
     keywordModel: createMatchKeywordModel({
       type: KeywordType.kChip,
       keyword: 'youtube.com',
       chipHint: 'Search YouTube',
     }),
   });
   searchbox.activeQueryId = 0;
   searchbox.onAutocompleteResultChanged(createAutocompleteResult({
     queryId: 0,
     input: 'youtube.com',
     matches: [match],
   }));
   await microtasksFinished();

   searchbox.focusInput();
   const tabEvent = new KeyboardEvent('keydown', {
     key: 'Tab',
     cancelable: true,
     bubbles: true,
   });
   await searchbox.handleKeyNavigation(tabEvent);
   await microtasksFinished();

   assertEquals(0, searchbox.selection.line);
   assertEquals(SelectionLineState.kKeywordMode, searchbox.selection.state);
   assertTrue(searchbox.keywordModeManager.isInKeywordMode);
   assertEquals('youtube.com', searchbox.inputKeywordModel?.keyword);
   assertEquals('', searchbox.getInputElement().inputElement.value);
 });

 async function setUpForFastTab(aimButtonVisible: boolean) {
   callbackRouter.setInputState(
       createDefaultOmniboxInputState({text: '', isFocused: true}));
   await microtasksFinished();
   testProxy.page.setAimButtonVisible(aimButtonVisible);
   await microtasksFinished();
 }

 // Presses Tab on the input, like a user does, and returns the event.
 async function pressTabOnInput(shiftKey = false) {
   const tabEvent = new KeyboardEvent('keydown', {
     key: 'Tab',
     shiftKey,
     bubbles: true,
     cancelable: true,
     composed: true,
   });
   searchbox.getInputElement().inputElement.dispatchEvent(tabEvent);
   await microtasksFinished();
   return tabEvent;
 }

 function createKeywordChipMatch(keyword: string) {
   return createSearchMatch({
     allowedToBeDefaultMatch: true,
     fillIntoEdit: keyword,
     keywordModel: createMatchKeywordModel({
       type: KeywordType.kChip,
       keyword,
       chipHint: `Search ${keyword}`,
     }),
   });
 }

 test('TabWaitsForResultsOfTypedInput', async () => {
   await setUpForFastTab(/*aimButtonVisible=*/ true);
   await typeIntoInput('cc');
   searchbox.onAutocompleteResultChanged(createAutocompleteResult({
     queryId: searchbox.activeQueryId,
     input: 'cc',
     matches: [createSearchMatch({allowedToBeDefaultMatch: true})],
   }));
   await microtasksFinished();
   assertTrue(searchbox.dropdownIsVisible);

   // Type 's' and press Tab before the 'ccs' results arrive. Tab waits instead
   // of focusing the AI Mode button based on the 'cc' results.
   await typeIntoInput('ccs');
   const queryId = searchbox.activeQueryId;
   const tabEvent = await pressTabOnInput();
   assertTrue(tabEvent.defaultPrevented);
   assertFalse(searchbox.isAiModeVirtualFocused());
   assertFalse(searchbox.keywordModeManager.isInKeywordMode);

   // The 'ccs' results have a keyword chip, so Tab enters keyword mode.
   searchbox.onAutocompleteResultChanged(createAutocompleteResult({
     queryId,
     input: 'ccs',
     matches: [createKeywordChipMatch('ccs')],
   }));
   await microtasksFinished();
   assertEquals(0, searchbox.selection.line);
   assertEquals(SelectionLineState.kKeywordMode, searchbox.selection.state);
   assertTrue(searchbox.keywordModeManager.isInKeywordMode);
   assertFalse(searchbox.isAiModeVirtualFocused());
 });

 test('TabWaitsForResultsOfTypedInputWhenDropdownClosed', async () => {
   await setUpForFastTab(/*aimButtonVisible=*/ true);
   searchbox.focusInput();
   await microtasksFinished();

   // Type and press Tab before any results arrive. Tab waits instead of
   // focusing the AI Mode button.
   await typeIntoInput('ccs');
   const queryId = searchbox.activeQueryId;
   assertFalse(searchbox.dropdownIsVisible);
   const tabEvent = await pressTabOnInput();
   assertTrue(tabEvent.defaultPrevented);
   assertEquals(searchbox.$.input, searchbox.shadowRoot.activeElement);

   searchbox.onAutocompleteResultChanged(createAutocompleteResult({
     queryId,
     input: 'ccs',
     matches: [createKeywordChipMatch('ccs')],
   }));
   await microtasksFinished();
   assertEquals(SelectionLineState.kKeywordMode, searchbox.selection.state);
   assertTrue(searchbox.keywordModeManager.isInKeywordMode);
   assertFalse(searchbox.isAiModeVirtualFocused());
 });

 test('EnterWhileTabWaitsForResultsIsDropped', async () => {
   await setUpForFastTab(/*aimButtonVisible=*/ true);
   searchbox.focusInput();
   await microtasksFinished();

   // Type and press Tab before any results arrive, so Tab waits.
   await typeIntoInput('ccs');
   const queryId = searchbox.activeQueryId;
   assertFalse(searchbox.dropdownIsVisible);
   const tabEvent = await pressTabOnInput();
   assertTrue(tabEvent.defaultPrevented);

   // Press Enter while Tab waits. It's dropped instead of submitting 'ccs'
   // before Tab enters keyword mode.
   testProxy.handler.resetResolver('openAutocompleteMatch');
   const enterEvent = new KeyboardEvent('keydown', {
     key: 'Enter',
     bubbles: true,
     cancelable: true,
     composed: true,
   });
   searchbox.getInputElement().inputElement.dispatchEvent(enterEvent);
   await microtasksFinished();
   assertTrue(enterEvent.defaultPrevented);
   assertEquals(0, testProxy.handler.getCallCount('openAutocompleteMatch'));

   // When the results arrive, Tab enters keyword mode and Enter isn't
   // replayed.
   searchbox.onAutocompleteResultChanged(createAutocompleteResult({
     queryId,
     input: 'ccs',
     matches: [createKeywordChipMatch('ccs')],
   }));
   await microtasksFinished();
   assertEquals(SelectionLineState.kKeywordMode, searchbox.selection.state);
   assertTrue(searchbox.keywordModeManager.isInKeywordMode);
   assertEquals(0, testProxy.handler.getCallCount('openAutocompleteMatch'));
 });

 test('TypingDropsTabWaitingForResults', async () => {
   await setUpForFastTab(/*aimButtonVisible=*/ true);

   // Type, press Tab, and keep typing before the results arrive.
   await typeIntoInput('ccs');
   const tabEvent = await pressTabOnInput();
   assertTrue(tabEvent.defaultPrevented);
   searchbox.getInputElement().inputElement.dispatchEvent(new KeyboardEvent(
       'keydown', {key: 'q', bubbles: true, cancelable: true, composed: true}));
   await typeIntoInput('ccsq');

   // Tab doesn't act on the results for the newer input.
   searchbox.onAutocompleteResultChanged(createAutocompleteResult({
     queryId: searchbox.activeQueryId,
     input: 'ccsq',
     matches: [createKeywordChipMatch('ccsq')],
   }));
   await microtasksFinished();
   assertEquals(0, searchbox.selection.line);
   assertEquals(SelectionLineState.kNormal, searchbox.selection.state);
   assertFalse(searchbox.keywordModeManager.isInKeywordMode);
 });

 test('ShiftTabWaitsForResultsOfTypedInput', async () => {
   await setUpForFastTab(/*aimButtonVisible=*/ false);
   searchbox.focusInput();
   await microtasksFinished();
   handler.reset();

   // Type and press Shift+Tab before the results arrive. Shift+Tab waits
   // instead of moving focus out of the omnibox while the dropdown is closed.
   await typeIntoInput('abc');
   const queryId = searchbox.activeQueryId;
   assertFalse(searchbox.dropdownIsVisible);
   const tabEvent = await pressTabOnInput(/*shiftKey=*/ true);
   assertTrue(tabEvent.defaultPrevented);
   assertEquals(0, handler.getCallCount('advanceFocus'));

   // When the results arrive, Shift+Tab wraps around to the last match.
   searchbox.onAutocompleteResultChanged(createAutocompleteResult({
     queryId,
     input: 'abc',
     matches: [
       createSearchMatch({allowedToBeDefaultMatch: true}),
       createSearchMatch(),
     ],
   }));
   await microtasksFinished();
   assertEquals(1, searchbox.selection.line);
   assertEquals(SelectionLineState.kNormal, searchbox.selection.state);
   assertEquals(0, handler.getCallCount('advanceFocus'));
 });

 test('TabDoesNotWaitForZeroSuggestResults', async () => {
   await setUpForFastTab(/*aimButtonVisible=*/ true);
   searchbox.focusInput();
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     text: 'https://example.com',
     isFocused: true,
     matchesUpdate: MatchesUpdate.kQueryZps,
   }));
   await microtasksFinished();
   const queryArgs = testProxy.handler.getArgs('queryAutocomplete');
   const [, , , , , , isOnFocus] = queryArgs[queryArgs.length - 1];
   assertTrue(isOnFocus);
   assertFalse(searchbox.dropdownIsVisible);

   // The zero-prefix results haven't arrived, but Tab is handled right away
   // and focuses the AI Mode button.
   const tabEvent = await pressTabOnInput();
   assertTrue(tabEvent.defaultPrevented);
   assertEquals(searchbox.$.composeButton, searchbox.shadowRoot.activeElement);
 });

 test('TabFromNestedControlDoesNotWaitForResults', async () => {
   await setUpForFastTab(/*aimButtonVisible=*/ true);
   await typeIntoInput('cc');
   searchbox.onAutocompleteResultChanged(createAutocompleteResult({
     queryId: searchbox.activeQueryId,
     input: 'cc',
     matches: [createSearchMatch({allowedToBeDefaultMatch: true})],
   }));
   await microtasksFinished();
   assertTrue(searchbox.dropdownIsVisible);

   // Type 's', then press Tab on a control nested in the input wrapper before
   // the 'ccs' results arrive. Tab doesn't wait, so it doesn't prevent native
   // focus navigation.
   await typeIntoInput('ccs');
   const queryId = searchbox.activeQueryId;
   const entrypoint = searchbox.shadowRoot.querySelector(
       'omnibox-popup-contextual-entrypoint');
   assertTrue(!!entrypoint);
   const tabEvent = new KeyboardEvent('keydown', {
     key: 'Tab',
     bubbles: true,
     cancelable: true,
     composed: true,
   });
   entrypoint.dispatchEvent(tabEvent);
   await microtasksFinished();
   assertFalse(tabEvent.defaultPrevented);

   // Tab isn't replayed when the 'ccs' results arrive.
   searchbox.onAutocompleteResultChanged(createAutocompleteResult({
     queryId,
     input: 'ccs',
     matches: [createKeywordChipMatch('ccs')],
   }));
   await microtasksFinished();
   assertEquals(SelectionLineState.kNormal, searchbox.selection.state);
   assertFalse(searchbox.keywordModeManager.isInKeywordMode);
 });

 test('AimButtonUserInputState', async () => {
   const composeButton = searchbox.$.composeButton;
   assertTrue(!!composeButton);

   // A prefilled URL without user input in progress should not set
   // has-user-input.
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     text: 'https://example.com',
     userInputInProgress: false,
   }));
   await microtasksFinished();
   assertFalse(composeButton.hasAttribute('has-user-input'));

   // When input is actively entered by the user, has-user-input should be set.
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     text: 'https://example.com/search',
     userInputInProgress: true,
   }));
   await microtasksFinished();
   assertTrue(composeButton.hasAttribute('has-user-input'));
 });

 test('EnterKeyWithVirtualFocusOnRemoveSuggestionDeletesMatch', async () => {
   const match = createSearchMatch({
     destinationUrl: 'https://example.com/delete',
     supportsDeletion: true,
   });
   searchbox.activeQueryId = 0;
   searchbox.onAutocompleteResultChanged(createAutocompleteResult({
     queryId: 0,
     input: 'delete query',
     matches: [match],
   }));
   await microtasksFinished();

   searchbox.setSelection({
     line: 0,
     state: SelectionLineState.kFocusedButtonRemoveSuggestion,
     actionIndex: 0,
   });
   await microtasksFinished();

   const enterEvent =
       new KeyboardEvent('keydown', {key: 'Enter', cancelable: true});
   await searchbox.handleKeyNavigation(enterEvent);
   await microtasksFinished();

   assertTrue(enterEvent.defaultPrevented);
   assertEquals(1, testProxy.handler.getCallCount('deleteAutocompleteMatch'));
   const [line, url] =
       await testProxy.handler.whenCalled('deleteAutocompleteMatch');
   assertEquals(0, line);
   assertEquals('https://example.com/delete', url);
   assertEquals(0, testProxy.handler.getCallCount('openAutocompleteMatch'));
 });

 test('SelectionStaysOnDeletedLineAfterMatchDeletion', async () => {
   const matches = [0, 1, 2, 3].map(i => {
     return createSearchMatch({
       allowedToBeDefaultMatch: i === 0,
       fillIntoEdit: `query ${i}`,
       destinationUrl: `https://example.com/${i}`,
       supportsDeletion: true,
     });
   });
   searchbox.activeQueryId = 0;
   searchbox.onAutocompleteResultChanged(createAutocompleteResult({
     queryId: 0,
     input: 'query',
     matches,
   }));
   await microtasksFinished();

   searchbox.setSelection({
     line: 2,
     state: SelectionLineState.kFocusedButtonRemoveSuggestion,
     actionIndex: 0,
   });
   await microtasksFinished();
   await searchbox.handleKeyNavigation(
       new KeyboardEvent('keydown', {key: 'Enter', cancelable: true}));
   const [line, url] =
       await testProxy.handler.whenCalled('deleteAutocompleteMatch');
   assertEquals(2, line);
   assertEquals('https://example.com/2', url);

   // Like the native omnibox, the selection stays on the deleted line rather
   // than moving to the default match.
   searchbox.onAutocompleteResultChanged(createAutocompleteResult({
     queryId: searchbox.activeQueryId,
     input: 'query',
     matches: matches.filter((_, i) => i !== 2),
   }));
   await microtasksFinished();

   assertDeepEquals(
       {line: 2, state: SelectionLineState.kNormal, actionIndex: 0},
       searchbox.selection);
   assertEquals('query 3', searchbox.$.input.inputElement.value);
 });

 test(
     'EnterOrSpaceKeyWithVirtualFocusOnContextualEntrypointOpensContextMenu',
     async () => {
       searchbox.dropdownIsVisible = true;
       testProxy.initVisibilityPrefs();
       testProxy.page.updateAimPopupEligibility(true);
       searchbox.setSelection({
         line: -1,
         state: SelectionLineState.kFocusedButtonContextEntrypoint,
         actionIndex: 0,
       });
       await microtasksFinished();

       for (const key of ['Enter', ' ']) {
         handler.resetResolver('showContextMenu');
         await searchbox.handleKeyNavigation(
             new KeyboardEvent('keydown', {key, cancelable: true}));
         await microtasksFinished();

         assertEquals(1, handler.getCallCount('showContextMenu'));
         const point = await handler.whenCalled('showContextMenu');
         const entrypointButton = searchbox.getContextualEntrypointButton();
         assertTrue(!!entrypointButton);
         assertTrue('getAnchorPoint' in entrypointButton);
         assertDeepEquals(entrypointButton.getAnchorPoint(), point);
         assertEquals(
             0, testProxy.handler.getCallCount('openAutocompleteMatch'));
       }
     });

 test('WebUIMenuOpenedFromKeyboardReturnsFocusToInput', async () => {
   const originalValues = {
     webuiContextMenuEnabled:
         loadTimeData.getBoolean('webuiContextMenuEnabled'),
     omniboxFullWebUIShadowEnabled:
         loadTimeData.getBoolean('omniboxFullWebUIShadowEnabled'),
   };
   loadTimeData.overrideValues({
     webuiContextMenuEnabled: true,
     omniboxFullWebUIShadowEnabled: true,
   });
   try {
     document.body.innerHTML = window.trustedTypes!.emptyHTML;
     const localSearchbox = document.createElement('omnibox-popup-searchbox');
     localSearchbox.dropdownIsVisible = true;
     document.body.appendChild(localSearchbox);
     testProxy.initVisibilityPrefs();
     testProxy.page.updateAimPopupEligibility(true);
     await microtasksFinished();

     const entrypoint =
         $$(localSearchbox, 'omnibox-popup-contextual-entrypoint');
     assertTrue(!!entrypoint);
     const menu = $$<ContextualEntrypointAndMenuElement>(
         entrypoint, 'cr-composebox-contextual-entrypoint-and-menu');
     assertTrue(!!menu);
     menu.menuOpenDelayMs = 0;

     // The entrypoint only has virtual focus; DOM focus stays in the input.
     localSearchbox.$.input.focus();
     const entrypointSelection = {
       line: -1,
       state: SelectionLineState.kFocusedButtonContextEntrypoint,
       actionIndex: 0,
     };
     localSearchbox.setSelection(entrypointSelection);
     await microtasksFinished();
     assertTrue(menu.hasVirtualFocus);

     const opened = eventToPromise('context-menu-opened', menu);
     await localSearchbox.handleKeyNavigation(
         new KeyboardEvent('keydown', {key: 'Enter', cancelable: true}));
     await opened;
     assertTrue(menu.$.menu.open);
     assertEquals(0, handler.getCallCount('showContextMenu'));

     const closed = eventToPromise('context-menu-closed', menu);
     menu.closeMenu();
     await closed;
     await microtasksFinished();

     assertEquals(
         localSearchbox.$.input, localSearchbox.shadowRoot.activeElement);
     assertDeepEquals(entrypointSelection, localSearchbox.selection);

     // Hiding the popup closes the menu without focusing the hidden input.
     const reopened = eventToPromise('context-menu-opened', menu);
     await localSearchbox.handleKeyNavigation(
         new KeyboardEvent('keydown', {key: 'Enter', cancelable: true}));
     await reopened;
     Object.defineProperty(
         document, 'visibilityState', {value: 'hidden', configurable: true});
     const closedWhileHidden = eventToPromise('context-menu-closed', menu);
     document.dispatchEvent(new Event('visibilitychange'));
     await closedWhileHidden;
     await microtasksFinished();
     assertNotEquals(
         localSearchbox.$.input, localSearchbox.shadowRoot.activeElement);
   } finally {
     // Restore the real `document.visibilityState`.
     delete (document as {visibilityState?: string}).visibilityState;
     loadTimeData.overrideValues(originalValues);
   }
 });

 test('EnterKeyWithVirtualFocusOnLensSearchIconOpensLensSearch', async () => {
   document.body.innerHTML = window.trustedTypes!.emptyHTML;
   loadTimeData.overrideValues({
     hideClassicContextButton: false,
     searchboxLayoutMode: 'TallBottomContext',
     composeboxShowChip: false,
     composeboxShowLensIcon: true,
   });
   const localSearchbox = document.createElement('omnibox-popup-searchbox');
   localSearchbox.dropdownIsVisible = true;
   document.body.appendChild(localSearchbox);
   await microtasksFinished();

   testProxy.initVisibilityPrefs();
   testProxy.page.updateAimPopupEligibility(true);
   testProxy.page.updateLensSearchEligibility(true);
   await microtasksFinished();

   assertTrue(localSearchbox.showLensSearchIcon);
   localSearchbox.setSelection({
     line: -1,
     state: SelectionLineState.kFocusedButtonLensSearch,
     actionIndex: 0,
   });
   await microtasksFinished();

   await localSearchbox.handleKeyNavigation(
       new KeyboardEvent('keydown', {key: 'Enter', cancelable: true}));
   await microtasksFinished();

   assertEquals(1, testProxy.handler.getCallCount('openLensSearch'));
   assertEquals(0, testProxy.handler.getCallCount('openAutocompleteMatch'));
 });

 test('EnterKeyWithVirtualFocusOnLensSearchChipOpensLensSearch', async () => {
   document.body.innerHTML = window.trustedTypes!.emptyHTML;
   loadTimeData.overrideValues({
     hideClassicContextButton: false,
     searchboxLayoutMode: 'TallBottomContext',
     composeboxShowChip: true,
     composeboxShowLensIcon: false,
   });
   const localSearchbox = document.createElement('omnibox-popup-searchbox');
   localSearchbox.dropdownIsVisible = true;
   document.body.appendChild(localSearchbox);
   await microtasksFinished();

   testProxy.initVisibilityPrefs();
   testProxy.page.updateAimPopupEligibility(true);
   testProxy.page.updateLensSearchEligibility(true);
   await microtasksFinished();

   assertTrue(localSearchbox.showContextualChip);
   localSearchbox.setSelection({
     line: -1,
     state: SelectionLineState.kFocusedButtonContextualChip,
     actionIndex: 0,
   });
   await microtasksFinished();

   await localSearchbox.handleKeyNavigation(
       new KeyboardEvent('keydown', {key: 'Enter', cancelable: true}));
   await microtasksFinished();

   assertEquals(1, testProxy.handler.getCallCount('openLensSearch'));
   assertEquals(0, testProxy.handler.getCallCount('openAutocompleteMatch'));
 });

 test('EnterKeyWithVirtualFocusOnCurrentTabChipAddsTabContext', async () => {
   document.body.innerHTML = window.trustedTypes!.emptyHTML;
   loadTimeData.overrideValues({
     hideClassicContextButton: false,
     searchboxLayoutMode: 'TallBottomContext',
     composeboxShowChip: true,
     composeboxShowCurrentTabChip: true,
     composeboxShowLensIcon: false,
   });
   testProxy.handler.setPromiseResolveFor<'getRecentTabs'>('getRecentTabs', {
     tabs: [{
       tabId: 42,
       title: 'Test Tab',
       url: 'https://example.com',
       showInCurrentTabChip: true,
       showInPreviousTabChip: false,
       lastActive: {internalValue: 100n},
     }],
   });

   const localSearchbox = document.createElement('omnibox-popup-searchbox');
   localSearchbox.dropdownIsVisible = true;
   document.body.appendChild(localSearchbox);
   await microtasksFinished();

   testProxy.initVisibilityPrefs();
   testProxy.page.updateAimPopupEligibility(true);
   testProxy.page.updateLensSearchEligibility(true);
   callbackRouter.onShow();
   await testProxy.handler.whenCalled('getRecentTabs');
   await microtasksFinished();

   assertTrue(localSearchbox.showContextualChip);
   assertTrue(!!getCurrentTabChip(localSearchbox));
   localSearchbox.setSelection({
     line: -1,
     state: SelectionLineState.kFocusedButtonContextualChip,
     actionIndex: 0,
   });
   await microtasksFinished();

   await localSearchbox.handleKeyNavigation(
       new KeyboardEvent('keydown', {key: 'Enter', cancelable: true}));
   await microtasksFinished();

   assertEquals(1, testProxy.handler.getCallCount('addTabContext'));
   const [tabId, delayUpload] =
       await testProxy.handler.whenCalled('addTabContext');
   assertEquals(42, tabId);
   assertFalse(delayUpload);
   assertEquals(0, testProxy.handler.getCallCount('openAutocompleteMatch'));
 });

 test('stepCyclesSelection always returns false', () => {
   const selection = {
     line: 0,
     state: SelectionLineState.kNormal,
     actionIndex: 0,
   };
   assertFalse(searchbox.stepCyclesSelection(
       null, selection, SelectionDirection.kForward, SelectionStep.kWholeLine));
   assertFalse(searchbox.stepCyclesSelection(
       null, selection, SelectionDirection.kBackward,
       SelectionStep.kWholeLine));

   const contextSelection = {
     line: -1,
     state: SelectionLineState.kFocusedButtonContextEntrypoint,
     actionIndex: 0,
   };
   assertFalse(searchbox.stepCyclesSelection(
       null, contextSelection, SelectionDirection.kForward,
       SelectionStep.kWholeLine));
   assertFalse(searchbox.stepCyclesSelection(
       null, contextSelection, SelectionDirection.kBackward,
       SelectionStep.kWholeLine));
 });

 test(
     'ShiftTabWithVirtualFocusCyclesBackwardsThroughMatchesAndContextualEntrypoint',
     async () => {
       document.body.innerHTML = window.trustedTypes!.emptyHTML;
       loadTimeData.overrideValues({
         hideClassicContextButton: false,
         searchboxLayoutMode: 'TallBottomContext',
       });
       const localSearchbox = document.createElement('omnibox-popup-searchbox');
       localSearchbox.dropdownIsVisible = true;
       document.body.appendChild(localSearchbox);
       await microtasksFinished();

       testProxy.initVisibilityPrefs();
       testProxy.page.updateAimPopupEligibility(true);
       await microtasksFinished();

       const match1 = createSearchMatch({
         allowedToBeDefaultMatch: true,
         suggestTemplate: createSuggestTemplateInfo({primaryText: 'match 1'}),
       });
       const match2 = createSearchMatch({
         allowedToBeDefaultMatch: false,
         suggestTemplate: createSuggestTemplateInfo({primaryText: 'match 2'}),
       });
       localSearchbox.activeQueryId = 0;
       localSearchbox.onAutocompleteResultChanged(createAutocompleteResult({
         queryId: 0,
         input: 'test',
         matches: [match1, match2],
       }));
       await microtasksFinished();

       assertTrue(localSearchbox.showContextEntrypoint);
       const entrypointButton = getContextualEntrypointButton(localSearchbox);
       assertTrue(!!entrypointButton);
       assertFalse(entrypointButton.hasVirtualFocus);

       // Start at match 0 (the default match).
       localSearchbox.setSelection({
         line: 0,
         state: SelectionLineState.kNormal,
         actionIndex: 0,
       });
       await microtasksFinished();

       // 1st Shift-Tab: cycles backward from match 0 to contextual entrypoint.
       const shiftTab1 = new KeyboardEvent('keydown', {
         key: 'Tab',
         shiftKey: true,
         cancelable: true,
         bubbles: true,
       });
       await localSearchbox.handleKeyNavigation(shiftTab1);
       await microtasksFinished();

       assertTrue(shiftTab1.defaultPrevented);
       assertEquals(-1, localSearchbox.selection.line);
       assertEquals(
           SelectionLineState.kFocusedButtonContextEntrypoint,
           localSearchbox.selection.state);
       assertTrue(localSearchbox.isContextEntrypointVirtualFocused());
       assertTrue(entrypointButton.hasVirtualFocus);

       // 2nd Shift-Tab: moves backward from contextual entrypoint to match 1.
       const shiftTab2 = new KeyboardEvent('keydown', {
         key: 'Tab',
         shiftKey: true,
         cancelable: true,
         bubbles: true,
       });
       await localSearchbox.handleKeyNavigation(shiftTab2);
       await microtasksFinished();

       assertTrue(shiftTab2.defaultPrevented);
       assertEquals(1, localSearchbox.selection.line);
       assertEquals(SelectionLineState.kNormal, localSearchbox.selection.state);
       assertFalse(localSearchbox.isContextEntrypointVirtualFocused());
       assertFalse(entrypointButton.hasVirtualFocus);

       // 3rd Shift-Tab: moves backward from match 1 to match 0.
       const shiftTab3 = new KeyboardEvent('keydown', {
         key: 'Tab',
         shiftKey: true,
         cancelable: true,
         bubbles: true,
       });
       await localSearchbox.handleKeyNavigation(shiftTab3);
       await microtasksFinished();

       assertTrue(shiftTab3.defaultPrevented);
       assertEquals(0, localSearchbox.selection.line);
       assertEquals(SelectionLineState.kNormal, localSearchbox.selection.state);

       // Forward Tab: moves forward from match 0 to match 1.
       const tab1 = new KeyboardEvent('keydown', {
         key: 'Tab',
         shiftKey: false,
         cancelable: true,
         bubbles: true,
       });
       await localSearchbox.handleKeyNavigation(tab1);
       await microtasksFinished();

       assertTrue(tab1.defaultPrevented);
       assertEquals(1, localSearchbox.selection.line);

       // 2nd Forward Tab: moves forward from match 1 to contextual entrypoint.
       const tab2 = new KeyboardEvent('keydown', {
         key: 'Tab',
         shiftKey: false,
         cancelable: true,
         bubbles: true,
       });
       await localSearchbox.handleKeyNavigation(tab2);
       await microtasksFinished();

       assertTrue(tab2.defaultPrevented);
       assertEquals(-1, localSearchbox.selection.line);
       assertEquals(
           SelectionLineState.kFocusedButtonContextEntrypoint,
           localSearchbox.selection.state);
       assertTrue(localSearchbox.isContextEntrypointVirtualFocused());
       assertTrue(entrypointButton.hasVirtualFocus);

       // 3rd Forward Tab: wraps forward from contextual entrypoint to match 0.
       const tab3 = new KeyboardEvent('keydown', {
         key: 'Tab',
         shiftKey: false,
         cancelable: true,
         bubbles: true,
       });
       await localSearchbox.handleKeyNavigation(tab3);
       await microtasksFinished();

       assertTrue(tab3.defaultPrevented);
       assertEquals(0, localSearchbox.selection.line);
       assertEquals(SelectionLineState.kNormal, localSearchbox.selection.state);
       assertFalse(localSearchbox.isContextEntrypointVirtualFocused());
       assertFalse(entrypointButton.hasVirtualFocus);
     });

 test('ShiftTabAndTabWithVirtualFocusCyclesThroughLensSearchIcon', async () => {
   document.body.innerHTML = window.trustedTypes!.emptyHTML;
   loadTimeData.overrideValues({
     hideClassicContextButton: false,
     searchboxLayoutMode: 'TallBottomContext',
     composeboxShowChip: false,
     composeboxShowLensIcon: true,
   });
   const localSearchbox = document.createElement('omnibox-popup-searchbox');
   localSearchbox.dropdownIsVisible = true;
   document.body.appendChild(localSearchbox);
   await microtasksFinished();

   testProxy.initVisibilityPrefs();
   testProxy.page.updateAimPopupEligibility(true);
   testProxy.page.updateLensSearchEligibility(true);
   await microtasksFinished();

   localSearchbox.activeQueryId = 0;
   localSearchbox.onAutocompleteResultChanged(createAutocompleteResult({
     queryId: 0,
     input: 'test',
     matches: [createSearchMatch({
       allowedToBeDefaultMatch: true,
       suggestTemplate: createSuggestTemplateInfo({primaryText: 'match 1'}),
     })],
   }));
   await microtasksFinished();

   assertTrue(localSearchbox.showContextEntrypoint);
   assertTrue(localSearchbox.showLensSearchIcon);
   const entrypointButton = getContextualEntrypointButton(localSearchbox);
   const lensSearchIcon = getLensSearchIcon(localSearchbox);
   assertTrue(!!entrypointButton);
   assertTrue(!!lensSearchIcon);

   localSearchbox.setSelection({
     line: 0,
     state: SelectionLineState.kNormal,
     actionIndex: 0,
   });
   await microtasksFinished();

   const pressTab = async (shiftKey: boolean) => {
     await localSearchbox.handleKeyNavigation(new KeyboardEvent(
         'keydown', {key: 'Tab', shiftKey, cancelable: true, bubbles: true}));
     await microtasksFinished();
   };

   // 1st Shift-Tab: cycles backward from match 0 to lens search icon.
   await pressTab(/*shiftKey=*/ true);
   assertEquals(
       SelectionLineState.kFocusedButtonLensSearch,
       localSearchbox.selection.state);
   assertTrue(lensSearchIcon.hasVirtualFocus);
   assertFalse(entrypointButton.hasVirtualFocus);

   // 2nd Shift-Tab: moves backward from lens search icon to contextual entrypoint.
   await pressTab(/*shiftKey=*/ true);
   assertEquals(
       SelectionLineState.kFocusedButtonContextEntrypoint,
       localSearchbox.selection.state);
   assertFalse(lensSearchIcon.hasVirtualFocus);
   assertTrue(entrypointButton.hasVirtualFocus);

   // Forward Tab: moves forward from contextual entrypoint to lens search icon.
   await pressTab(/*shiftKey=*/ false);
   assertEquals(
       SelectionLineState.kFocusedButtonLensSearch,
       localSearchbox.selection.state);
   assertTrue(lensSearchIcon.hasVirtualFocus);
   assertFalse(entrypointButton.hasVirtualFocus);

   // 2nd Forward Tab: wraps forward from lens search icon to match 0.
   await pressTab(/*shiftKey=*/ false);
   assertEquals(0, localSearchbox.selection.line);
   assertEquals(SelectionLineState.kNormal, localSearchbox.selection.state);
   assertFalse(lensSearchIcon.hasVirtualFocus);
 });

 test('ShiftTabAndTabWithVirtualFocusCyclesThroughLensSearchChip', async () => {
   document.body.innerHTML = window.trustedTypes!.emptyHTML;
   loadTimeData.overrideValues({
     hideClassicContextButton: false,
     searchboxLayoutMode: 'TallBottomContext',
     composeboxShowChip: true,
     composeboxShowLensIcon: false,
   });
   const localSearchbox = document.createElement('omnibox-popup-searchbox');
   localSearchbox.dropdownIsVisible = true;
   document.body.appendChild(localSearchbox);
   await microtasksFinished();

   testProxy.initVisibilityPrefs();
   testProxy.page.updateAimPopupEligibility(true);
   testProxy.page.updateLensSearchEligibility(true);
   await microtasksFinished();

   localSearchbox.activeQueryId = 0;
   localSearchbox.onAutocompleteResultChanged(createAutocompleteResult({
     queryId: 0,
     input: 'test',
     matches: [createSearchMatch({
       allowedToBeDefaultMatch: true,
       suggestTemplate: createSuggestTemplateInfo({primaryText: 'match 1'}),
     })],
   }));
   await microtasksFinished();

   assertTrue(localSearchbox.showContextEntrypoint);
   assertTrue(localSearchbox.showContextualChip);
   assertFalse(localSearchbox.showLensSearchIcon);
   const entrypointButton = getContextualEntrypointButton(localSearchbox);
   const lensSearchChip = getLensSearchChip(localSearchbox);
   assertTrue(!!entrypointButton);
   assertTrue(!!lensSearchChip);

   localSearchbox.setSelection({
     line: 0,
     state: SelectionLineState.kNormal,
     actionIndex: 0,
   });
   await microtasksFinished();

   const pressTab = async (shiftKey: boolean) => {
     await localSearchbox.handleKeyNavigation(new KeyboardEvent(
         'keydown', {key: 'Tab', shiftKey, cancelable: true, bubbles: true}));
     await microtasksFinished();
   };

   // 1st Shift-Tab: cycles backward from match 0 to lens search chip.
   await pressTab(/*shiftKey=*/ true);
   assertEquals(
       SelectionLineState.kFocusedButtonContextualChip,
       localSearchbox.selection.state);
   assertTrue(lensSearchChip.hasVirtualFocus);
   assertFalse(entrypointButton.hasVirtualFocus);

   // 2nd Shift-Tab: moves backward from lens search chip to contextual entrypoint.
   await pressTab(/*shiftKey=*/ true);
   assertEquals(
       SelectionLineState.kFocusedButtonContextEntrypoint,
       localSearchbox.selection.state);
   assertFalse(lensSearchChip.hasVirtualFocus);
   assertTrue(entrypointButton.hasVirtualFocus);

   // Forward Tab: moves forward from contextual entrypoint to lens search chip.
   await pressTab(/*shiftKey=*/ false);
   assertEquals(
       SelectionLineState.kFocusedButtonContextualChip,
       localSearchbox.selection.state);
   assertTrue(lensSearchChip.hasVirtualFocus);
   assertFalse(entrypointButton.hasVirtualFocus);

   // 2nd Forward Tab: wraps forward from lens search chip to match 0.
   await pressTab(/*shiftKey=*/ false);
   assertEquals(0, localSearchbox.selection.line);
   assertEquals(SelectionLineState.kNormal, localSearchbox.selection.state);
   assertFalse(lensSearchChip.hasVirtualFocus);
 });

 test(
     'ShiftTabAndTabWithVirtualFocusCyclesThroughCurrentTabChipAndLensIcon',
     async () => {
       document.body.innerHTML = window.trustedTypes!.emptyHTML;
       loadTimeData.overrideValues({
         hideClassicContextButton: false,
         searchboxLayoutMode: 'TallBottomContext',
         composeboxShowChip: true,
         composeboxShowCurrentTabChip: true,
         composeboxShowLensIcon: true,
       });
       testProxy.handler.setPromiseResolveFor<'getRecentTabs'>('getRecentTabs', {
         tabs: [{
           tabId: 1,
           title: 'Current Tab',
           url: 'https://example.com',
           showInCurrentTabChip: true,
           showInPreviousTabChip: false,
           lastActive: {internalValue: 100n},
         }],
       });

       const localSearchbox = document.createElement('omnibox-popup-searchbox');
       localSearchbox.dropdownIsVisible = true;
       document.body.appendChild(localSearchbox);
       await microtasksFinished();

       testProxy.initVisibilityPrefs();
       testProxy.page.updateAimPopupEligibility(true);
       testProxy.page.updateLensSearchEligibility(true);
       callbackRouter.onShow();
       await testProxy.handler.whenCalled('getRecentTabs');
       await microtasksFinished();

       localSearchbox.activeQueryId = 0;
       localSearchbox.onAutocompleteResultChanged(createAutocompleteResult({
         queryId: 0,
         input: 'test',
         matches: [createSearchMatch({
           allowedToBeDefaultMatch: true,
           suggestTemplate: createSuggestTemplateInfo({primaryText: 'match 1'}),
         })],
       }));
       await microtasksFinished();

       assertTrue(localSearchbox.showContextEntrypoint);
       assertTrue(localSearchbox.showContextualChip);
       assertTrue(localSearchbox.showLensSearchIcon);
       const entrypointButton = getContextualEntrypointButton(localSearchbox);
       const currentTabChip = getCurrentTabChip(localSearchbox);
       const lensSearchIcon = getLensSearchIcon(localSearchbox);
       assertTrue(!!entrypointButton);
       assertTrue(!!currentTabChip);
       assertTrue(!!lensSearchIcon);

       localSearchbox.setSelection({
         line: 0,
         state: SelectionLineState.kNormal,
         actionIndex: 0,
       });
       await microtasksFinished();

       const pressTab = async (shiftKey: boolean) => {
         await localSearchbox.handleKeyNavigation(new KeyboardEvent(
             'keydown', {key: 'Tab', shiftKey, cancelable: true, bubbles: true}));
         await microtasksFinished();
       };

       // 1st Shift-Tab: match 0 -> lens search icon.
       await pressTab(/*shiftKey=*/ true);
       assertEquals(
           SelectionLineState.kFocusedButtonLensSearch,
           localSearchbox.selection.state);
       assertTrue(lensSearchIcon.hasVirtualFocus);
       assertFalse(currentTabChip.hasVirtualFocus);
       assertFalse(entrypointButton.hasVirtualFocus);

       // 2nd Shift-Tab: lens search icon -> current tab chip.
       await pressTab(/*shiftKey=*/ true);
       assertEquals(
           SelectionLineState.kFocusedButtonContextualChip,
           localSearchbox.selection.state);
       assertFalse(lensSearchIcon.hasVirtualFocus);
       assertTrue(currentTabChip.hasVirtualFocus);
       assertFalse(entrypointButton.hasVirtualFocus);

       // 3rd Shift-Tab: current tab chip -> contextual entrypoint.
       await pressTab(/*shiftKey=*/ true);
       assertEquals(
           SelectionLineState.kFocusedButtonContextEntrypoint,
           localSearchbox.selection.state);
       assertFalse(lensSearchIcon.hasVirtualFocus);
       assertFalse(currentTabChip.hasVirtualFocus);
       assertTrue(entrypointButton.hasVirtualFocus);

       // Forward Tab: contextual entrypoint -> current tab chip -> lens search icon -> match 0.
       await pressTab(/*shiftKey=*/ false);
       assertEquals(
           SelectionLineState.kFocusedButtonContextualChip,
           localSearchbox.selection.state);
       assertTrue(currentTabChip.hasVirtualFocus);

       await pressTab(/*shiftKey=*/ false);
       assertEquals(
           SelectionLineState.kFocusedButtonLensSearch,
           localSearchbox.selection.state);
       assertFalse(currentTabChip.hasVirtualFocus);
       assertTrue(lensSearchIcon.hasVirtualFocus);

       await pressTab(/*shiftKey=*/ false);
       assertEquals(0, localSearchbox.selection.line);
       assertEquals(SelectionLineState.kNormal, localSearchbox.selection.state);
       assertFalse(lensSearchIcon.hasVirtualFocus);
     });

 test('TabKeyFromInputFocusesAimButtonWhenVisible', async () => {
   searchbox.dropdownIsVisible = false;
   searchbox.focusInput();
   testProxy.page.setAimButtonVisible(true);
   await microtasksFinished();

   assertEquals(searchbox.$.input, searchbox.shadowRoot.activeElement);
   handler.reset();

   const tabEvent = new KeyboardEvent('keydown', {
     key: 'Tab',
     cancelable: true,
     bubbles: true,
   });
   await searchbox.handleKeyNavigation(tabEvent);
   await microtasksFinished();

   assertTrue(tabEvent.defaultPrevented);
   assertFalse(searchbox.isAiModeVirtualFocused());
   assertEquals(-1, searchbox.selection.line);
   assertEquals(SelectionLineState.kNormal, searchbox.selection.state);
   assertEquals(searchbox.$.composeButton, searchbox.shadowRoot.activeElement);
   assertEquals(0, handler.getCallCount('advanceFocus'));
 });

 test('TabKeyFromInputAdvancesFocusForwardWhenAimButtonHidden', async () => {
   searchbox.dropdownIsVisible = false;
   searchbox.focusInput();
   testProxy.page.setAimButtonVisible(false);
   await microtasksFinished();

   assertEquals(searchbox.$.input, searchbox.shadowRoot.activeElement);
   handler.reset();

   const tabEvent = new KeyboardEvent('keydown', {
     key: 'Tab',
     cancelable: true,
     bubbles: true,
   });
   await searchbox.handleKeyNavigation(tabEvent);
   await microtasksFinished();

   assertTrue(tabEvent.defaultPrevented);
   assertEquals(1, handler.getCallCount('advanceFocus'));
   assertFalse(handler.getArgs('advanceFocus')[0]);
 });

 test('ShiftTabKeyFromInputAdvancesFocusBackward', async () => {
   searchbox.dropdownIsVisible = false;
   searchbox.focusInput();
   await microtasksFinished();

   assertEquals(searchbox.$.input, searchbox.shadowRoot.activeElement);
   handler.reset();

   const shiftTabEvent = new KeyboardEvent('keydown', {
     key: 'Tab',
     shiftKey: true,
     cancelable: true,
     bubbles: true,
   });
   await searchbox.handleKeyNavigation(shiftTabEvent);
   await microtasksFinished();

   assertTrue(shiftTabEvent.defaultPrevented);
   assertEquals(1, handler.getCallCount('advanceFocus'));
   assertTrue(handler.getArgs('advanceFocus')[0]);
 });

 test('TabKeyFromAimButtonAdvancesFocusForward', async () => {
   searchbox.dropdownIsVisible = false;
   testProxy.page.setAimButtonVisible(true);
   await microtasksFinished();

   searchbox.$.composeButton.focus();
   await microtasksFinished();

   assertEquals(searchbox.$.composeButton, searchbox.shadowRoot.activeElement);
   assertFalse(searchbox.isAiModeVirtualFocused());
   handler.reset();

   const tabEvent = new KeyboardEvent('keydown', {
     key: 'Tab',
     cancelable: true,
     bubbles: true,
   });
   await searchbox.handleKeyNavigation(tabEvent);
   await microtasksFinished();

   assertTrue(tabEvent.defaultPrevented);
   assertEquals(-1, searchbox.selection.line);
   assertEquals(SelectionLineState.kNormal, searchbox.selection.state);
   assertFalse(searchbox.isAiModeVirtualFocused());
   assertEquals(1, handler.getCallCount('advanceFocus'));
   assertFalse(handler.getArgs('advanceFocus')[0]);
 });

 test('ShiftTabKeyFromAimButtonReturnsFocusToInput', async () => {
   searchbox.dropdownIsVisible = false;
   testProxy.page.setAimButtonVisible(true);
   await microtasksFinished();

   searchbox.$.composeButton.focus();
   await microtasksFinished();

   assertEquals(searchbox.$.composeButton, searchbox.shadowRoot.activeElement);
   assertFalse(searchbox.isAiModeVirtualFocused());
   handler.reset();

   const shiftTabEvent = new KeyboardEvent('keydown', {
     key: 'Tab',
     shiftKey: true,
     cancelable: true,
     bubbles: true,
   });
   await searchbox.handleKeyNavigation(shiftTabEvent);
   await microtasksFinished();

   assertTrue(shiftTabEvent.defaultPrevented);
   assertEquals(-1, searchbox.selection.line);
   assertEquals(SelectionLineState.kNormal, searchbox.selection.state);
   assertFalse(searchbox.isAiModeVirtualFocused());
   assertEquals(searchbox.$.input, searchbox.shadowRoot.activeElement);
   assertEquals(0, handler.getCallCount('advanceFocus'));
 });

 test(
     'TabKeyWithDropdownVisibleDelegatesToSuperWhenVirtualFocusEnabled',
     async () => {
       searchbox.dropdownIsVisible = true;

       const match = createSearchMatch({
         allowedToBeDefaultMatch: true,
         suggestTemplate:
             createSuggestTemplateInfo({primaryText: 'first match'}),
       });
       searchbox.activeQueryId = 0;
       searchbox.onAutocompleteResultChanged(createAutocompleteResult({
         queryId: 0,
         input: 'first',
         matches: [match],
       }));
       await microtasksFinished();

       searchbox.focusInput();
       handler.reset();

       const tabEvent = new KeyboardEvent('keydown', {
         key: 'Tab',
         cancelable: true,
         bubbles: true,
       });
       await searchbox.handleKeyNavigation(tabEvent);
       await microtasksFinished();

       // Verify focus did not advance out of the omnibox popup.
       assertEquals(0, handler.getCallCount('advanceFocus'));
     });

 test(
     'TabKeyIgnoredWhenNeitherInputNorAimButtonFocusedAndDropdownClosed',
     async () => {
       searchbox.dropdownIsVisible = false;
       searchbox.blur();
       searchbox.setSelection(kDefaultSelection);
       searchbox.$.input.inputElement.blur();
       await microtasksFinished();

       handler.reset();

       const tabEvent = new KeyboardEvent('keydown', {
         key: 'Tab',
         cancelable: true,
         bubbles: true,
       });
       await searchbox.handleKeyNavigation(tabEvent);
       await microtasksFinished();

       assertFalse(tabEvent.defaultPrevented);
       assertEquals(0, handler.getCallCount('advanceFocus'));
     });

 test('CtrlTabAndOptionCmdTabIgnoredToAllowBrowserTabSwitching', async () => {
   searchbox.dropdownIsVisible = false;
   searchbox.focusInput();
   testProxy.page.setAimButtonVisible(true);
   await microtasksFinished();

   assertEquals(searchbox.$.input, searchbox.shadowRoot.activeElement);
   handler.reset();

   // 1. Ctrl+Tab does not advance focus to AIM button or out of omnibox.
   const ctrlTabEvent = new KeyboardEvent('keydown', {
     key: 'Tab',
     ctrlKey: true,
     cancelable: true,
     bubbles: true,
   });
   await searchbox.handleKeyNavigation(ctrlTabEvent);
   await microtasksFinished();

   assertFalse(ctrlTabEvent.defaultPrevented);
   assertEquals(searchbox.$.input, searchbox.shadowRoot.activeElement);
   assertEquals(0, handler.getCallCount('advanceFocus'));

   // 2. Ctrl+Shift+Tab does not advance focus backwards out of omnibox.
   const ctrlShiftTabEvent = new KeyboardEvent('keydown', {
     key: 'Tab',
     ctrlKey: true,
     shiftKey: true,
     cancelable: true,
     bubbles: true,
   });
   await searchbox.handleKeyNavigation(ctrlShiftTabEvent);
   await microtasksFinished();

   assertFalse(ctrlShiftTabEvent.defaultPrevented);
   assertEquals(searchbox.$.input, searchbox.shadowRoot.activeElement);
   assertEquals(0, handler.getCallCount('advanceFocus'));

   // 3. Option+Cmd+Tab (altKey && metaKey on macOS) does not advance focus.
   const altMetaTabEvent = new KeyboardEvent('keydown', {
     key: 'Tab',
     altKey: true,
     metaKey: true,
     cancelable: true,
     bubbles: true,
   });
   await searchbox.handleKeyNavigation(altMetaTabEvent);
   await microtasksFinished();

   assertFalse(altMetaTabEvent.defaultPrevented);
   assertEquals(searchbox.$.input, searchbox.shadowRoot.activeElement);
   assertEquals(0, handler.getCallCount('advanceFocus'));
 });

 test('CtrlTabIgnoredWithDropdownVisible', async () => {
   searchbox.dropdownIsVisible = true;
   searchbox.focusInput();

   const match = createSearchMatch({
     allowedToBeDefaultMatch: true,
     suggestTemplate: createSuggestTemplateInfo({primaryText: 'first match'}),
     inlineAutocompletion: ' match',
   });
   searchbox.activeQueryId = 0;
   searchbox.onAutocompleteResultChanged(createAutocompleteResult({
     queryId: 0,
     input: 'first',
     matches: [match],
   }));
   await microtasksFinished();

   const initialSelection = searchbox.selection;

   const ctrlTabEvent = new KeyboardEvent('keydown', {
     key: 'Tab',
     ctrlKey: true,
     cancelable: true,
     bubbles: true,
   });
   await searchbox.handleKeyNavigation(ctrlTabEvent);
   await microtasksFinished();

   assertFalse(ctrlTabEvent.defaultPrevented);
   assertEquals(initialSelection.line, searchbox.selection.line);
   assertEquals(initialSelection.state, searchbox.selection.state);
 });

 test('UnfocusedSingleClick_SelectsAllOnMouseUp', async () => {
   const testText = 'https://example.com/test';
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     text: testText,
     isFocused: false,
     selection: {start: 0, end: 0},
   }));
   await microtasksFinished();

   const input = searchbox.getInputElement().inputElement;
   assertEquals(0, input.selectionStart);
   assertEquals(0, input.selectionEnd);

   // Mousedown on unfocused input.
   searchbox.getInputElement().dispatchEvent(new MouseEvent('mousedown', {
     button: 0,
     buttons: 1,
     clientX: 20,
     clientY: 20,
     detail: 1,
     bubbles: true,
     composed: true,
   }));
   input.focus();
   await microtasksFinished();

   // Mouseup on document without movement.
   document.dispatchEvent(new MouseEvent('mouseup', {
     button: 0,
     buttons: 0,
     clientX: 20,
     clientY: 20,
     detail: 1,
     bubbles: true,
     composed: true,
   }));
   await microtasksFinished();

   // Verify all text is selected on mouse release.
   assertEquals(0, input.selectionStart);
   assertEquals(testText.length, input.selectionEnd);
 });

 test('UnfocusedDragSelection_PreservesPartialSelection', async () => {
   const testText = 'https://example.com/test';
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     text: testText,
     isFocused: false,
     selection: {start: 0, end: 0},
   }));
   await microtasksFinished();

   const input = searchbox.getInputElement().inputElement;

   // Mousedown on unfocused input.
   searchbox.getInputElement().dispatchEvent(new MouseEvent('mousedown', {
     button: 0,
     buttons: 1,
     clientX: 20,
     clientY: 20,
     detail: 1,
     bubbles: true,
     composed: true,
   }));
   input.focus();

   // Simulate Blink setting partial drag selection.
   input.setSelectionRange(8, 19);

   // Mousemove beyond 3px threshold.
   document.dispatchEvent(new MouseEvent('mousemove', {
     buttons: 1,
     clientX: 80,
     clientY: 20,
     bubbles: true,
     composed: true,
   }));

   // Mouseup on document.
   document.dispatchEvent(new MouseEvent('mouseup', {
     button: 0,
     buttons: 0,
     clientX: 80,
     clientY: 20,
     detail: 1,
     bubbles: true,
     composed: true,
   }));
   await microtasksFinished();

   // Verify partial drag selection was preserved and NOT overwritten by
   // select-all.
   assertEquals(8, input.selectionStart);
   assertEquals(19, input.selectionEnd);
   assertEquals('example.com', input.value.substring(8, 19));
 });

 test('DoubleClick_PreservesWordSelection', async () => {
   const testText = 'hello world';
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     text: testText,
     isFocused: false,
     selection: {start: 0, end: 0},
   }));
   await microtasksFinished();

   const input = searchbox.getInputElement().inputElement;

   // Simulate click 1 (select all on mouseup).
   input.dispatchEvent(new MouseEvent('mousedown', {
     button: 0,
     buttons: 1,
     clientX: 10,
     clientY: 10,
     detail: 1,
     bubbles: true,
     composed: true,
   }));
   input.focus();
   document.dispatchEvent(new MouseEvent('mouseup', {
     button: 0,
     buttons: 0,
     clientX: 10,
     clientY: 10,
     detail: 1,
     bubbles: true,
     composed: true,
   }));
   await microtasksFinished();
   assertEquals(0, input.selectionStart);
   assertEquals(testText.length, input.selectionEnd);

   // Simulate click 2 (double-click word selection of 'hello').
   input.dispatchEvent(new MouseEvent('mousedown', {
     button: 0,
     buttons: 1,
     clientX: 10,
     clientY: 10,
     detail: 2,
     bubbles: true,
     composed: true,
   }));
   // Mousedown should have collapsed the range selection so Blink can perform
   // native word selection.
   assertEquals(0, input.selectionStart);
   assertEquals(0, input.selectionEnd);

   input.setSelectionRange(0, 5);
   document.dispatchEvent(new MouseEvent('mouseup', {
     button: 0,
     buttons: 0,
     clientX: 10,
     clientY: 10,
     detail: 2,
     bubbles: true,
     composed: true,
   }));
   await microtasksFinished();

   assertEquals(0, input.selectionStart);
   assertEquals(5, input.selectionEnd);
 });

 test('AlreadyFocusedClick_PlacesCaretWithoutSelectAll', async () => {
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     text: 'hello world',
     isFocused: true,
     selection: {start: 0, end: 11},
   }));
   await microtasksFinished();

   const input = searchbox.getInputElement().inputElement;
   input.focus();
   input.setSelectionRange(5, 5);

   // Click inside already-focused input.
   searchbox.getInputElement().dispatchEvent(new MouseEvent('mousedown', {
     button: 0,
     buttons: 1,
     clientX: 50,
     clientY: 20,
     detail: 1,
     bubbles: true,
     composed: true,
   }));
   document.dispatchEvent(new MouseEvent('mouseup', {
     button: 0,
     buttons: 0,
     clientX: 50,
     clientY: 20,
     detail: 1,
     bubbles: true,
     composed: true,
   }));
   await microtasksFinished();

   assertEquals(5, input.selectionStart);
   assertEquals(5, input.selectionEnd);
 });

 test(
     'RightClickOnAllSelectedText_DoesNotUnelideOrModifySelection',
     async () => {
       const elidedText = 'example.com';
       const fullUrl = 'https://example.com/';
       callbackRouter.setInputState(createDefaultOmniboxInputState({
         text: elidedText,
         fullUrl: fullUrl,
         isFocused: true,
         selection: {start: 0, end: elidedText.length},
       }));
       await microtasksFinished();

       const input = searchbox.getInputElement().inputElement;
       assertEquals(elidedText, input.value);
       assertEquals(0, input.selectionStart);
       assertEquals(elidedText.length, input.selectionEnd);

       // Right-click mousedown on already-focused input with all text selected.
       searchbox.getInputElement().dispatchEvent(new MouseEvent('mousedown', {
         button: 2,
         buttons: 2,
         clientX: 20,
         clientY: 20,
         detail: 1,
         bubbles: true,
         composed: true,
       }));
       await microtasksFinished();

       // Verify text did not unelide and selection was not modified/collapsed.
       assertEquals(elidedText, input.value);
       assertEquals(0, input.selectionStart);
       assertEquals(elidedText.length, input.selectionEnd);
     });

 test('RightClickWhenBlurred_FocusesAndSelectsAll', async () => {
   const text = 'hello world';
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     text: text,
     isFocused: true,
     selection: {start: text.length, end: text.length},
   }));
   await microtasksFinished();

   const input = searchbox.getInputElement().inputElement;
   assertEquals(text, input.value);
   assertEquals(searchbox.$.input, searchbox.shadowRoot.activeElement);

   // Blur the searchbox while keeping the popup open (e.g. draft text).
   callbackRouter.setFocus(false, false, false, /*showFullUrl=*/ false);
   await microtasksFinished();
   assertEquals(null, searchbox.shadowRoot.activeElement);

   // Right-click mousedown on the blurred input.
   const event = new MouseEvent('mousedown', {
     button: 2,
     buttons: 2,
     clientX: 20,
     clientY: 20,
     detail: 1,
     bubbles: true,
     cancelable: true,
     composed: true,
   });
   searchbox.getInputElement().dispatchEvent(event);
   await microtasksFinished();

   // Verify the input is focused, all text is selected, and default mousedown
   // was prevented.
   assertTrue(event.defaultPrevented);
   assertEquals(searchbox.$.input, searchbox.shadowRoot.activeElement);
   assertEquals(0, input.selectionStart);
   assertEquals(text.length, input.selectionEnd);
 });
});

suite('OmniboxPopupSearchboxMouseAndDragTest', function() {
  registerSearchboxSuiteHooks();

 // Returns points at the vertical center of the input, across the 18px at the
 // end of the input row that are left empty while the AIM button is hidden.
 function getTrailingGapPoints(): Array<{x: number, y: number}> {
   const row = $$<HTMLElement>(searchbox.$.input, '#inputInnerContainer');
   assertTrue(!!row);
   const rowRect = row.getBoundingClientRect();
   const inputRect = searchbox.$.input.inputElement.getBoundingClientRect();
   const y = inputRect.top + inputRect.height / 2;
   const isRtl = getComputedStyle(row).direction === 'rtl';
   const points = [];
   for (let i = 0; i < 18; i++) {
     points.push(
         {x: isRtl ? rowRect.left + i + 0.5 : rowRect.right - i - 0.5, y});
   }
   return points;
 }

 suite('SecondClickOnAllSelectedElidedUrl', () => {
   const elidedText = 'example.com/path';
   const fullUrl = 'https://www.example.com/path';
   const prefixLength = 'https://www.'.length;

   let input: HTMLInputElement|HTMLTextAreaElement;

   setup(async () => {
     callbackRouter.setInputState(createDefaultOmniboxInputState({
       text: elidedText,
       fullUrl: fullUrl,
       isFocused: true,
       selection: {start: 0, end: elidedText.length},
     }));
     await microtasksFinished();
     input = searchbox.getInputElement().inputElement;
     input.focus();
     assertEquals(elidedText, input.value);
     assertEquals(0, input.selectionStart);
     assertEquals(elidedText.length, input.selectionEnd);
   });

   function dispatchMouseEvent(
       target: EventTarget, type: string, clientX: number, detail = 1) {
     const rect = input.getBoundingClientRect();
     target.dispatchEvent(new MouseEvent(type, {
       button: 0,
       buttons: type === 'mousedown' ? 1 : 0,
       clientX,
       clientY: rect.top + rect.height / 2,
       detail,
       bubbles: true,
       composed: true,
     }));
   }

   // Returns what a click on the icon lands on, and the click's client X. The
   // icon has `pointer-events: none`, so a click on it lands on the row behind
   // it. The row isn't focusable, so `OmniboxFullAppElement` prevents the
   // press's default action, and neither the caret nor the focus moves.
   function getRowBehindIcon(): {target: Element, x: number} {
     const iconRect = searchbox.$.input.$.icon.getBoundingClientRect();
     const x = iconRect.left + iconRect.width / 2;
     const target = searchbox.$.input.shadowRoot.elementFromPoint(
         x, iconRect.top + iconRect.height / 2);
     assertTrue(!!target);
     assertTrue(searchbox.$.input.shadowRoot.contains(target));
     assertFalse(target === input);
     return {target, x};
   }

   // Returns a client X coordinate over the input at which a click places the
   // caret at `offset` of the current input text.
   function clientXForOffset(offset: number): number {
     const rect = input.getBoundingClientRect();
     const y = rect.top + rect.height / 2;
     for (let x = Math.ceil(rect.left); x < rect.right; x++) {
       const position = document.caretPositionFromPoint(
           x, y, {shadowRoots: [input.getRootNode() as ShadowRoot]});
       if (position?.offsetNode === input && position.offset === offset) {
         return x;
       }
     }
     assertNotReached(`No client X found for offset ${offset}`);
   }

   test('UnelidesOnMouseUpPlacingCaretOnClickedCharacter', async () => {
     // Click between 'exam' and 'ple' of the elided URL.
     const clientX = clientXForOffset(4);
     dispatchMouseEvent(input, 'mousedown', clientX);
     // Like Views, the press neither unelides nor changes the selection, so
     // that it can still start a drag-and-drop of the selected URL.
     assertEquals(elidedText, input.value);
     assertEquals(0, input.selectionStart);
     assertEquals(elidedText.length, input.selectionEnd);

     dispatchMouseEvent(document, 'mouseup', clientX);
     await microtasksFinished();

     // On release, the caret is placed at the clicked character and the URL is
     // unelided, keeping the caret on the same characters.
     assertEquals(fullUrl, input.value);
     assertEquals(prefixLength + 4, input.selectionStart);
     assertEquals(prefixLength + 4, input.selectionEnd);
     assertEquals(
         'https://www.exam', input.value.substring(0, prefixLength + 4));
   });

   test('UnelidesOnMouseUpOutsideInputPlacingCaretAtEnd', async () => {
     dispatchMouseEvent(input, 'mousedown', clientXForOffset(4));
     // Release to the right of the input, which is clamped to the input, past
     // the end of the elided URL.
     dispatchMouseEvent(
         document, 'mouseup', input.getBoundingClientRect().right + 50);
     await microtasksFinished();

     assertEquals(fullUrl, input.value);
     assertEquals(prefixLength + elidedText.length, input.selectionStart);
     assertEquals(prefixLength + elidedText.length, input.selectionEnd);
   });

   test('UnelidesOnMouseUpShiftingChangedSelection', async () => {
     dispatchMouseEvent(input, 'mousedown', clientXForOffset(4));
     // Simulate the selection having changed to 'example.com' by release.
     input.setSelectionRange(0, 'example.com'.length);
     dispatchMouseEvent(document, 'mouseup', clientXForOffset(4));
     await microtasksFinished();

     // The selection stays on the same characters of the unelided URL, without
     // being extended over the elided prefix.
     assertEquals(fullUrl, input.value);
     assertEquals(prefixLength, input.selectionStart);
     assertEquals(prefixLength + 'example.com'.length, input.selectionEnd);
   });

   test('DoesNotUnelideWhenDraggingSelectedUrl', async () => {
     const clientX = clientXForOffset(4);
     dispatchMouseEvent(input, 'mousedown', clientX);
     // Dragging from inside the selection starts a drag-and-drop of the whole
     // selected URL, rather than a new drag selection.
     input.dispatchEvent(
         new DragEvent('dragstart', {bubbles: true, composed: true}));
     // No `mouseup` follows a real drag (Blink only dispatches `dragend`).
     // Simulate a later, unrelated `mouseup` (e.g. from clicking a suggestion)
     // to verify that the drag cancelled the pending unelision.
     dispatchMouseEvent(document, 'mouseup', clientX);
     await microtasksFinished();

     // Like Views, the URL stays elided and fully selected.
     assertEquals(elidedText, input.value);
     assertEquals(0, input.selectionStart);
     assertEquals(elidedText.length, input.selectionEnd);
   });

   test('UnelidesIntranetUrlWithTrailingSlashElided', async () => {
     // "https://foobar" is elided to "foobar/", which is not a substring of
     // the full URL.
     const intranetElidedText = 'foobar/';
     const intranetFullUrl = 'https://foobar';
     callbackRouter.setInputState(createDefaultOmniboxInputState({
       text: intranetElidedText,
       fullUrl: intranetFullUrl,
       isFocused: true,
       selection: {start: 0, end: intranetElidedText.length},
     }));
     await microtasksFinished();
     input.focus();
     assertEquals(intranetElidedText, input.value);

     // Click between 'foo' and 'bar'.
     const clientX = clientXForOffset(3);
     dispatchMouseEvent(input, 'mousedown', clientX);
     dispatchMouseEvent(document, 'mouseup', clientX);
     await microtasksFinished();

     // The caret stays between 'foo' and 'bar' of the unelided URL.
     assertEquals(intranetFullUrl, input.value);
     assertEquals('https://foo'.length, input.selectionStart);
     assertEquals('https://foo'.length, input.selectionEnd);
   });

   test('UnelidesOnClickInTrailingGapPlacingCaretAtEnd', async () => {
     // The AIM button is hidden by default, leaving a gap at the end of the
     // row. Like in Views, a click in it lands on the input.
     assertFalse(isVisible(searchbox.$.composeButton));
     const {x, y} = getTrailingGapPoints()[9]!;
     const target = searchbox.$.input.shadowRoot.elementFromPoint(x, y);
     assertEquals(input, target);

     dispatchMouseEvent(input, 'mousedown', x);
     dispatchMouseEvent(document, 'mouseup', x);
     await microtasksFinished();

     // The gap is past the end of the text, so the caret ends up at the end of
     // the unelided URL.
     assertEquals(fullUrl, input.value);
     assertEquals(fullUrl.length, input.selectionStart);
     assertEquals(fullUrl.length, input.selectionEnd);
   });

   test('ClickInTrailingGapKeepsCaretInViewForLongUrl', async () => {
     const longElidedText = 'example.com/' +
         'foo/bar/baz/eggs/spam/'.repeat(20);
     const longFullUrl = 'https://www.' + longElidedText;
     callbackRouter.setInputState(createDefaultOmniboxInputState({
       text: longElidedText,
       fullUrl: longFullUrl,
       isFocused: true,
       selection: {start: 0, end: longElidedText.length},
     }));
     await microtasksFinished();
     input.focus();
     assertEquals(longElidedText, input.value);
     assertTrue(input.scrollWidth > input.clientWidth);
     // Like after any select-all, the start of the URL is shown.
     assertEquals(0, input.scrollLeft);

     const {x} = getTrailingGapPoints()[9]!;
     dispatchMouseEvent(input, 'mousedown', x);
     dispatchMouseEvent(document, 'mouseup', x);
     await microtasksFinished();

     // The caret is placed at the last visible character, before the gap, which
     // uneliding shifts by the elided prefix. Like in Views, the input scrolls
     // to keep the caret in view.
     assertEquals(longFullUrl, input.value);
     const caret = input.selectionStart!;
     assertEquals(caret, input.selectionEnd);
     assertTrue(caret > prefixLength, `caret at ${caret}`);
     assertTrue(caret < longFullUrl.length, `caret at ${caret}`);
     assertTextOffsetVisible(input, caret);
     // Scrolled only as far as needed, so the caret sits at the end of the
     // visible text.
     const caretRight =
         getTextOffsetFromStart(input, caret) + 1 - input.scrollLeft;
     assertTrue(
         Math.abs(getVisibleTextWidth(input) - caretRight) <= 1,
         `caret at ${caretRight}px, visible width ${
             getVisibleTextWidth(input)}px`);
   });

   test('ClickBesideInputDoesNotCorruptTextOnNextKeystroke', async () => {
     const {target, x} = getRowBehindIcon();
     dispatchMouseEvent(target, 'mousedown', x);
     dispatchMouseEvent(document, 'mouseup', x);
     await microtasksFinished();

     // The elided URL stays all selected, so that typing replaces all of it,
     // rather than all but the last `prefixLength` characters of the unelided
     // URL.
     assertEquals(elidedText, input.value);
     assertEquals(0, input.selectionStart);
     assertEquals(elidedText.length, input.selectionEnd);
     assertTrue(document.execCommand('insertText', false, 'h'));
     await microtasksFinished();
     assertEquals('h', input.value);
   });

   test('DoubleClickBesideInputKeepsElidedUrlSelected', async () => {
     const {target, x} = getRowBehindIcon();
     dispatchMouseEvent(target, 'mousedown', x);
     dispatchMouseEvent(document, 'mouseup', x);
     dispatchMouseEvent(target, 'mousedown', x, /*detail=*/ 2);
     dispatchMouseEvent(document, 'mouseup', x, /*detail=*/ 2);
     await microtasksFinished();

     // Blink doesn't select a word for a press beside the input, so the
     // selection isn't collapsed for it either. Typing then still replaces all
     // of the elided URL, rather than going in front of it.
     assertEquals(elidedText, input.value);
     assertEquals(0, input.selectionStart);
     assertEquals(elidedText.length, input.selectionEnd);
   });
 });

 // Dragging the selected text, like in the native omnibox: dragging it out
 // closes the dropdown, and dropping it back into the input moves or copies it
 // there.
 suite('DragSelectedText', () => {
   let input: HTMLInputElement|HTMLTextAreaElement;

   setup(async () => {
     callbackRouter.setInputState(createDefaultOmniboxInputState({
       text: 'helloworld',
       isFocused: true,
       selection: {start: 0, end: 5},
     }));
     await microtasksFinished();
     input = searchbox.getInputElement().inputElement;
     input.focus();
     assertEquals('helloworld', input.value);
     assertEquals(0, input.selectionStart);
     assertEquals(5, input.selectionEnd);
     testProxy.handler.reset();
   });

   function dispatchDragEvent(
       type: string, init: DragEventInit = {}): DragEvent {
     const rect = input.getBoundingClientRect();
     const event = new DragEvent(type, {
       clientX: rect.left + rect.width / 2,
       clientY: rect.top + rect.height / 2,
       bubbles: true,
       cancelable: true,
       composed: true,
       dataTransfer: new DataTransfer(),
       ...init,
     });
     input.dispatchEvent(event);
     return event;
   }

   // Returns a client X coordinate over the input at which a drop lands at
   // `offset` of the current input text.
   function clientXForOffset(offset: number): number {
     const rect = input.getBoundingClientRect();
     const y = rect.top + rect.height / 2;
     for (let x = Math.ceil(rect.left); x < rect.right; x++) {
       const position = document.caretPositionFromPoint(
           x, y, {shadowRoots: [input.getRootNode() as ShadowRoot]});
       if (position?.offsetNode === input && position.offset === offset) {
         return x;
       }
     }
     assertNotReached(`No client X found for offset ${offset}`);
   }

   // Drops the dragged text past the end of the text, where any small layout
   // shift still lands, unlike a character boundary.
   function dropPastEnd(init: DragEventInit = {}): DragEvent {
     const endX = clientXForOffset(input.value.length);
     const rect = input.getBoundingClientRect();
     return dispatchDragEvent(
         'drop', {clientX: Math.round((endX + rect.right) / 2), ...init});
   }

   // Drops `data`, which maps the types of a drag from outside the input to
   // their data, on the input.
   function dropFromOutside(data: Record<string, string>): DragEvent {
     const dataTransfer = new DataTransfer();
     for (const [type, value] of Object.entries(data)) {
       dataTransfer.setData(type, value);
     }
     return dispatchDragEvent('drop', {dataTransfer});
   }

   async function undo() {
     input.dispatchEvent(new InputEvent('beforeinput', {
       inputType: 'historyUndo',
       bubbles: true,
       cancelable: true,
       composed: true,
     }));
     await microtasksFinished();
   }

   async function redo() {
     input.dispatchEvent(new InputEvent('beforeinput', {
       inputType: 'historyRedo',
       bubbles: true,
       cancelable: true,
       composed: true,
     }));
     await microtasksFinished();
   }

   test('DragStartClosesDropdown', async () => {
     callbackRouter.setInputState(createDefaultOmniboxInputState({
       text: 'helloworld',
       isFocused: true,
       selection: {start: 0, end: 5},
       matchesUpdate: MatchesUpdate.kQueryZps,
     }));
     await microtasksFinished();
     testProxy.page.autocompleteResultChanged(createAutocompleteResult({
       queryId: searchbox.activeQueryId,
       sequenceId: 1,
       input: 'helloworld',
       matches: [createSearchMatch()],
     }));
     await microtasksFinished();
     assertTrue(searchbox.dropdownIsVisible);
     testProxy.handler.reset();

     dispatchDragEvent('dragstart');
     await microtasksFinished();

     // Like the native omnibox, the dropdown closes so that it doesn't cover
     // drop targets.
     assertFalse(searchbox.dropdownIsVisible);
     assertEquals(1, testProxy.handler.getCallCount('stopAutocomplete'));
     assertTrue(testProxy.handler.getArgs('stopAutocomplete')[0]);
     // The text and the selection are unchanged.
     assertEquals('helloworld', input.value);
     assertEquals(0, input.selectionStart);
     assertEquals(5, input.selectionEnd);
   });

   // Like the native omnibox, dragging all of the page's URL drags the URL
   // itself rather than the text shown for it, here for an HTTP page: neither
   // the elided text nor the unelided "full" URL has the URL's scheme.
   test('DragStartOfAllOfUrlDragsPageUrl', async () => {
     callbackRouter.setInputState(createDefaultOmniboxInputState({
       text: 'example.com/path',
       permanentDisplayText: 'example.com/path',
       fullUrl: 'www.example.com/path',
       dragUrl: 'http://www.example.com/path',
       isFocused: true,
       selection: {start: 0, end: 16},
     }));
     await microtasksFinished();
     assertEquals('example.com/path', input.value);
     assertEquals(0, input.selectionStart);
     assertEquals(16, input.selectionEnd);

     // The elided URL.
     let dataTransfer = dispatchDragEvent('dragstart').dataTransfer!;
     assertEquals(
         'http://www.example.com/path', dataTransfer.getData('text/plain'));
     assertEquals(
         'http://www.example.com/path', dataTransfer.getData('text/uri-list'));
     dispatchDragEvent('dragend');

     // The unelided URL.
     callbackRouter.setFocus(
         true, /*queryZps=*/ false, /*selectAll=*/ true,
         /*showFullUrl=*/ true);
     await microtasksFinished();
     assertEquals('www.example.com/path', input.value);
     assertEquals(0, input.selectionStart);
     assertEquals(20, input.selectionEnd);
     dataTransfer = dispatchDragEvent('dragstart').dataTransfer!;
     assertEquals(
         'http://www.example.com/path', dataTransfer.getData('text/plain'));
     assertEquals(
         'http://www.example.com/path', dataTransfer.getData('text/uri-list'));
   });

   // Sets an input state for a page at "https://example.com/path", whose URL
   // the input shows elided and selected, with `state` applied on top. If
   // `selection` is given, then selects that range of the input's text, like
   // the user with the keyboard: unlike a partial selection from the browser,
   // which unelides the URL, that leaves the URL elided. Finally starts a drag
   // of the selected text and returns the data that the page writes to it.
   async function dragFromExamplePage(
       state: Partial<OmniboxInputState>,
       selection?: {start: number, end: number}): Promise<DataTransfer> {
     callbackRouter.setInputState(createDefaultOmniboxInputState({
       text: 'example.com/path',
       permanentDisplayText: 'example.com/path',
       fullUrl: 'https://example.com/path',
       dragUrl: 'https://example.com/path',
       isFocused: true,
       selection: {start: 0, end: 16},
       ...state,
     }));
     await microtasksFinished();
     if (selection) {
       input.setSelectionRange(selection.start, selection.end);
     }
     const dataTransfer = dispatchDragEvent('dragstart').dataTransfer!;
     dispatchDragEvent('dragend');
     return dataTransfer;
   }

   // Like the native omnibox, dragging other text that starts at the start of
   // the input and stands for a URL on the host of the page drags that URL,
   // which has the scheme of the page if the text has none.
   test('DragStartOfUrlOnPageHostDragsUrl', async () => {
     async function assertDragsUrl(
         url: string, state: Partial<OmniboxInputState>,
         selection?: {start: number, end: number}) {
       const dataTransfer = await dragFromExamplePage(state, selection);
       assertEquals(url, dataTransfer.getData('text/plain'));
       assertEquals(url, dataTransfer.getData('text/uri-list'));
     }

     // Part of the elided URL: its host, and part of its path too.
     await assertDragsUrl('https://example.com/', {}, {start: 0, end: 11});
     assertEquals('example.com/path', input.value);
     await assertDragsUrl('https://example.com/pa', {}, {start: 0, end: 14});
     // Part of the unelided URL, which has the scheme.
     await assertDragsUrl(
         'https://example.com/', {selection: {start: 0, end: 19}});
     assertEquals('https://example.com/path', input.value);
     // The user's own text, even if it's the same as the URL's, also with
     // whitespace around it.
     await assertDragsUrl(
         'https://example.com/path', {userInputInProgress: true});
     await assertDragsUrl('https://example.com/path', {
       text: ' example.com/path ',
       userInputInProgress: true,
       selection: {start: 0, end: 18},
     });
     // Other text, e.g. of a match.
     await assertDragsUrl('https://example.com/other', {
       text: 'example.com/other',
       selection: {start: 0, end: 17},
     });
     // Text with a scheme other than the page's, and a port. The URL is
     // canonical, like one that the browser writes.
     await assertDragsUrl('http://example.com:8080/A%20b', {
       text: 'HTTP://Example.com:8080/A b',
       userInputInProgress: true,
       selection: {start: 0, end: 27},
     });
     // A host that isn't ASCII, for an HTTP page, whose unelided URL has no
     // scheme either.
     await assertDragsUrl('http://www.xn--bcher-kva.example/', {
       text: 'bücher.example/buch',
       permanentDisplayText: 'bücher.example/buch',
       fullUrl: 'www.bücher.example/buch',
       dragUrl: 'http://www.xn--bcher-kva.example/buch',
       selection: {start: 0, end: 18},
     });
     assertEquals('www.bücher.example/buch', input.value);
   });

   // Dragging any other text drags the selected text, which Blink writes to
   // the drag.
   test('DragStartOfOtherTextDragsText', async () => {
     async function assertDragsText(
         state: Partial<OmniboxInputState>,
         selection?: {start: number, end: number}) {
       const dataTransfer = await dragFromExamplePage(state, selection);
       assertEquals('', dataTransfer.getData('text/plain'));
       assertEquals('', dataTransfer.getData('text/uri-list'));
     }

     // Text that doesn't start at the start of the input.
     await assertDragsText({}, {start: 4, end: 16});
     // Only part of the host.
     await assertDragsText({}, {start: 0, end: 10});
     // A URL on another host, e.g. of a match, or on a subdomain.
     await assertDragsText({text: 'example.org/path'});
     await assertDragsText({
       text: 'www.example.com/path',
       userInputInProgress: true,
       selection: {start: 0, end: 20},
     });
     // A search query.
     await assertDragsText({
       text: 'example.com reviews',
       userInputInProgress: true,
       selection: {start: 0, end: 19},
     });
     // Text that a username or a password makes a URL on the host.
     await assertDragsText(
         {text: 'user@example.com', userInputInProgress: true});
     await assertDragsText({
       text: 'mailto:user@example.com',
       userInputInProgress: true,
       selection: {start: 0, end: 23},
     });
     // Part of the URL of a page that isn't an HTTP(S) page.
     await assertDragsText(
         {
           text: 'chrome://settings/help',
           permanentDisplayText: 'chrome://settings/help',
           fullUrl: 'chrome://settings/help',
           dragUrl: 'chrome://settings/help',
           selection: {start: 0, end: 22},
         },
         {start: 0, end: 17});
     // No URL of the page to drag, or to compare the text with.
     await assertDragsText({dragUrl: ''});
     await assertDragsText({dragUrl: ''}, {start: 0, end: 11});
   });

   test('DropOnSelfMovesText', async () => {
     dispatchDragEvent('dragstart');
     const drop = dropPastEnd();
     dispatchDragEvent('dragend');
     await microtasksFinished();

     // Like the native omnibox, the text moves to where it's dropped, with the
     // caret after it rather than the dropped text selected.
     assertTrue(drop.defaultPrevented);
     assertEquals('worldhello', input.value);
     assertEquals(10, input.selectionStart);
     assertEquals(10, input.selectionEnd);
     // The moved text is user input. Like the native omnibox, inline
     // autocompletion is allowed, since the caret is at the end.
     assertEquals(1, testProxy.handler.getCallCount('queryAutocomplete'));
     const [, , queryText, preventInlineAutocomplete, cursorPosition] =
         testProxy.handler.getArgs('queryAutocomplete')[0];
     assertEquals('worldhello', queryText);
     assertFalse(preventInlineAutocomplete);
     assertEquals(10, cursorPosition);

     // The move is a single edit.
     await undo();
     assertEquals('helloworld', input.value);
     assertEquals(0, input.selectionStart);
     assertEquals(5, input.selectionEnd);
     await redo();
     assertEquals('worldhello', input.value);
     assertEquals(10, input.selectionStart);
     assertEquals(10, input.selectionEnd);
   });

   test('DropOnSelfBeforeDraggedTextMovesText', async () => {
     input.setSelectionRange(5, 10);
     dispatchDragEvent('dragstart');
     const drop = dispatchDragEvent('drop', {clientX: clientXForOffset(0)});
     dispatchDragEvent('dragend');
     await microtasksFinished();

     assertTrue(drop.defaultPrevented);
     assertEquals('worldhello', input.value);
     assertEquals(5, input.selectionStart);
     assertEquals(5, input.selectionEnd);
     // Inline autocompletion is prevented, since the caret isn't at the end.
     assertEquals(1, testProxy.handler.getCallCount('queryAutocomplete'));
     const [, , queryText, preventInlineAutocomplete, cursorPosition] =
         testProxy.handler.getArgs('queryAutocomplete')[0];
     assertEquals('worldhello', queryText);
     assertTrue(preventInlineAutocomplete);
     assertEquals(5, cursorPosition);
   });

   test('DropOnSelfWithCopyModifierCopiesText', async () => {
     dispatchDragEvent('dragstart');
     const drop = dropPastEnd(isMac ? {altKey: true} : {ctrlKey: true});
     dispatchDragEvent('dragend');
     await microtasksFinished();

     assertTrue(drop.defaultPrevented);
     assertEquals('helloworldhello', input.value);
     assertEquals(15, input.selectionStart);
     assertEquals(15, input.selectionEnd);

     await undo();
     assertEquals('helloworld', input.value);
   });

   test('DropOnSelfAtDraggedTextLeavesIt', async () => {
     dispatchDragEvent('dragstart');
     const drop = dispatchDragEvent('drop', {clientX: clientXForOffset(5)});
     dispatchDragEvent('dragend');
     await microtasksFinished();

     // Like Views, the text stays where it is, with the caret after it.
     assertTrue(drop.defaultPrevented);
     assertEquals('helloworld', input.value);
     assertEquals(5, input.selectionStart);
     assertEquals(5, input.selectionEnd);
     assertEquals(0, testProxy.handler.getCallCount('queryAutocomplete'));
   });

   // Like the native omnibox, a drop of a link dragged from outside the input
   // replaces all of the text with the link's URL, rather than inserting it at
   // the drop point, and selects it.
   test('DropOfUrlFromOutsideReplacesText', async () => {
     const drop = dropFromOutside({
       'text/uri-list': 'https://example.com/a',
       'text/plain': 'A link',
     });
     await microtasksFinished();

     assertTrue(drop.defaultPrevented);
     assertEquals('https://example.com/a', input.value);
     assertEquals(0, input.selectionStart);
     assertEquals(21, input.selectionEnd);
     // The URL is user input. Inline autocompletion is prevented, since it
     // would replace the selection.
     assertEquals(1, testProxy.handler.getCallCount('queryAutocomplete'));
     const [, , queryText, preventInlineAutocomplete] =
         testProxy.handler.getArgs('queryAutocomplete')[0];
     assertEquals('https://example.com/a', queryText);
     assertTrue(preventInlineAutocomplete);

     // The drop is a single edit.
     await undo();
     assertEquals('helloworld', input.value);
     assertEquals(0, input.selectionStart);
     assertEquals(5, input.selectionEnd);
     await redo();
     assertEquals('https://example.com/a', input.value);
   });

   test('DropOfUrlsFromOutsideDropsFirstUrl', async () => {
     const drop = dropFromOutside({
       'text/uri-list': '# A comment\r\nhttps://a.test/\r\nhttps://b.test/',
     });
     await microtasksFinished();

     assertTrue(drop.defaultPrevented);
     assertEquals('https://a.test/', input.value);
   });

   // Like the native omnibox, dropped text has its whitespace collapsed, and
   // then any "javascript:" scheme stripped, like pasted text.
   test('DropOfTextFromOutsideIsSanitized', async () => {
     const testCases: Array<{text: string, expected: string}> = [
       {text: 'foo bar', expected: 'foo bar'},
       // Leading and trailing whitespace is removed. Other whitespace is
       // removed if it has a line break, and reduced to a space otherwise.
       {text: ' \t foo \u3000 bar \n', expected: 'foo bar'},
       {text: 'foo \r\n bar', expected: 'foobar'},
       {text: 'javascript:alert(1)', expected: 'alert(1)'},
       {text: ' JavaScript: javascript:alert(2)', expected: 'alert(2)'},
       // A scheme that only forms once a line break is removed.
       {text: 'java\r\nscript:alert(3)', expected: 'alert(3)'},
       // U+0085 is whitespace too, although `\s` doesn't match it.
       {text: '\u0085javascript:alert(4)', expected: 'alert(4)'},
       // Not a scheme.
       {text: 'java script:alert(5)', expected: 'java script:alert(5)'},
     ];

     for (const {text, expected} of testCases) {
       const drop = dropFromOutside({'text/plain': text});
       await microtasksFinished();

       assertTrue(drop.defaultPrevented, text);
       assertEquals(expected, input.value, text);
       assertEquals(0, input.selectionStart, text);
       assertEquals(expected.length, input.selectionEnd, text);
     }
   });

   // The browser passes a placeholder for a dragged URL that this page may not
   // request, e.g. a "javascript:" URL. The text of the drag, which for a link
   // is its URL, is dropped instead.
   test('DropOfBlockedUrlFromOutsideDropsText', async () => {
     const drop = dropFromOutside({
       'text/uri-list': 'about:blank#blocked',
       'text/plain': 'javascript:alert(1)',
     });
     await microtasksFinished();

     assertTrue(drop.defaultPrevented);
     assertEquals('alert(1)', input.value);
   });

   // Like `OmniboxEditModel::SetUserText()` for a drop on the native omnibox.
   test('DropFromOutsideLeavesKeywordMode', async () => {
     callbackRouter.setInputState(createDefaultOmniboxInputState({
       text: 'query',
       isFocused: true,
       userInputInProgress: true,
       selection: {start: 5, end: 5},
       keywordModel: {
         type: KeywordType.kInKeyword,
         keyword: 'youtube.com',
         displayText: 'Search YouTube',
         iconPath: '',
         placeholder: '',
       },
     }));
     await microtasksFinished();
     assertTrue(searchbox.keywordModeManager.isInKeywordMode);
     testProxy.handler.reset();

     dropFromOutside({'text/plain': 'dropped'});
     await microtasksFinished();

     assertFalse(searchbox.keywordModeManager.isInKeywordMode);
     assertEquals('dropped', input.value);
     assertEquals(1, testProxy.handler.getCallCount('queryAutocomplete'));
     const queryArgs = testProxy.handler.getArgs('queryAutocomplete')[0];
     assertEquals('dropped', queryArgs[2]);
     // No keyword.
     assertEquals('', queryArgs[7]);
   });

   test('DropFromOutsideThatLeavesNoTextClearsInput', async () => {
     const drop = dropFromOutside({'text/plain': ' javascript: '});
     await microtasksFinished();

     assertTrue(drop.defaultPrevented);
     assertEquals('', input.value);
     // Like other edits that clear the input, autocomplete runs for the empty
     // input, so that the dropdown can still show the "+" button.
     assertEquals(1, testProxy.handler.getCallCount('queryAutocomplete'));
     assertEquals('', testProxy.handler.getArgs('queryAutocomplete')[0][2]);
     assertEquals(1, handler.getCallCount('onInputCleared'));

     await undo();
     assertEquals('helloworld', input.value);
   });

   // Like the native omnibox, a drop focuses the omnibox, e.g. when text is
   // dragged from the page while the input shows an unfocused draft.
   test('DropFromOutsideFocusesInput', async () => {
     input.blur();
     await microtasksFinished();
     assertEquals(null, searchbox.shadowRoot.activeElement);

     dropFromOutside({'text/plain': 'dropped'});
     await microtasksFinished();

     assertEquals(searchbox.$.input, searchbox.shadowRoot.activeElement);
     assertEquals('dropped', input.value);
     assertEquals(0, input.selectionStart);
     assertEquals(7, input.selectionEnd);
   });

   // Once the drag of the input's own text has ended, a drop is one from
   // outside again, which replaces the text rather than moving it.
   test('DropAfterOwnDragEndedIsFromOutside', async () => {
     dispatchDragEvent('dragstart');
     dispatchDragEvent('dragend');
     const drop = dropFromOutside({'text/plain': 'dropped'});
     await microtasksFinished();

     assertTrue(drop.defaultPrevented);
     assertEquals('dropped', input.value);
   });

   // A drop that has neither a URL nor text, e.g. of files, is left to Blink,
   // which inserts no text for it.
   test('LeavesDropWithoutUrlOrTextToBlink', async () => {
     const dataTransfer = new DataTransfer();
     dataTransfer.items.add(new File(['content'], 'file.txt'));
     const drop = dispatchDragEvent('drop', {dataTransfer});
     await microtasksFinished();

     assertFalse(drop.defaultPrevented);
     assertEquals('helloworld', input.value);
     assertEquals(0, testProxy.handler.getCallCount('queryAutocomplete'));
   });

   // Blink selects the drop point before it inserts dropped text, but only
   // dispatches `selectionchange` later. The insertion is still recorded where
   // it happens.
   test('BlinkHandledDropKeepsEditHistory', async () => {
     input.setSelectionRange(10, 10);
     document.dispatchEvent(new Event('selectionchange'));
     await microtasksFinished();

     input.setSelectionRange(5, 5);
     input.dispatchEvent(new InputEvent('beforeinput', {
       inputType: 'insertFromDrop',
       bubbles: true,
       cancelable: true,
       composed: true,
     }));
     input.value = 'hellofooworld';
     input.setSelectionRange(5, 8);
     input.dispatchEvent(new InputEvent('input', {
       inputType: 'insertFromDrop',
       bubbles: true,
       composed: true,
     }));
     await microtasksFinished();

     await undo();
     assertEquals('helloworld', input.value);
     await redo();
     assertEquals('hellofooworld', input.value);
     assertEquals(8, input.selectionStart);
     assertEquals(8, input.selectionEnd);
   });
 });

 test('KeydownDuringMouseDown_CancelsSelectAll', async () => {
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     text: 'https://example.com',
     isFocused: false,
     selection: {start: 0, end: 0},
   }));
   await microtasksFinished();

   const input = searchbox.getInputElement().inputElement;

   // Mousedown arms tracker.
   searchbox.getInputElement().dispatchEvent(new MouseEvent('mousedown', {
     button: 0,
     buttons: 1,
     clientX: 20,
     clientY: 20,
     detail: 1,
     bubbles: true,
     composed: true,
   }));
   input.focus();

   // Keydown during mousedown.
   searchbox.$.inputWrapper.dispatchEvent(new KeyboardEvent('keydown', {
     key: 'ArrowLeft',
     bubbles: true,
     composed: true,
   }));

   // Mouseup after keydown.
   document.dispatchEvent(new MouseEvent('mouseup', {
     button: 0,
     buttons: 0,
     clientX: 20,
     clientY: 20,
     detail: 1,
     bubbles: true,
     composed: true,
   }));
   await microtasksFinished();

   // Ensure select-all was canceled.
   assertFalse(
       input.selectionStart === 0 &&
       input.selectionEnd === 'https://example.com'.length);
 });

 test('DropdownVisible_LocksOutSelectAllOnMouseDown', async () => {
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     text: 'test',
     isFocused: false,
     selection: {start: 0, end: 0},
   }));
   testProxy.page.autocompleteResultChanged(createAutocompleteResult({
     queryId: searchbox.activeQueryId,
     sequenceId: 1,
     input: 'test',
     matches: [createSearchMatch()],
   }));
   await microtasksFinished();
   assertTrue(searchbox.dropdownIsVisible);

   const input = searchbox.getInputElement().inputElement;

   searchbox.getInputElement().dispatchEvent(new MouseEvent('mousedown', {
     button: 0,
     buttons: 1,
     clientX: 20,
     clientY: 20,
     detail: 1,
     bubbles: true,
     composed: true,
   }));
   input.focus();
   document.dispatchEvent(new MouseEvent('mouseup', {
     button: 0,
     buttons: 0,
     clientX: 20,
     clientY: 20,
     detail: 1,
     bubbles: true,
     composed: true,
   }));
   await microtasksFinished();

   // When dropdown is already visible, mousedown should not force select all.
   assertFalse(
       input.selectionStart === 0 && input.selectionEnd === 'test'.length);
 });

 test('SetsUrlEmphasisFromInputState', async () => {
   const emphasis: UrlEmphasis = {
     deemphasisMode: UrlDeemphasisMode.kAllButHost,
     textIsUrl: true,
     schemeRange: {start: 0, end: 5},
     hostRange: {start: 8, end: 19},
     schemeStrikeThrough: false,
     schemeDangerous: false,
   };
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     text: 'https://example.com/foo',
     urlEmphasis: emphasis,
   }));
   await microtasksFinished();

   assertDeepEquals(emphasis, searchbox.$.input.urlEmphasis);
 });

 // The #mirror (which renders unselected text with URL emphasis) sits beneath
 // the input (which renders the caret and selected text). Both layers must
 // share the same horizontal box and scroll offset, or else long text that
 // overflows the input ends up drawn twice, misaligned. In RTL UIs, URLs are
 // still laid out LTR (the input and #mirror get dir="ltr"), so these tests
 // also check that the input stays flush with the icon on the leading side.

 // Sets a URL long enough to overflow the input, with the caret at its end
 // (which scrolls the input to its max scroll offset), or with all of it
 // selected (which shows its start).
 async function setLongUrlWithCaretAtEnd(selectAll = false) {
   const text = 'https://example.com/' +
       'foo/bar/baz/eggs/spam/'.repeat(20);
   const selection = selectAll ? {start: 0, end: text.length} :
                                 {start: text.length, end: text.length};
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     text,
     urlEmphasis: {
       deemphasisMode: UrlDeemphasisMode.kAllButHost,
       textIsUrl: true,
       schemeRange: {start: 0, end: 5},
       hostRange: {start: 8, end: 19},
       schemeStrikeThrough: false,
       schemeDangerous: false,
     },
     selection,
     isFocused: true,
   }));
   await microtasksFinished();
 }

 // `textDir` is the direction of the text: LTR or RTL.
 function assertMirrorAlignedWithInput(
     uiDir: string, step: string, textDir = 'ltr') {
   const input = searchbox.$.input.inputElement;
   const mirror = $$<HTMLElement>(searchbox.$.input, '#mirror');
   assertTrue(!!mirror, step);
   assertTrue(isVisible(mirror), step);
   // The UI direction applies to the container, while the text itself is laid
   // out in its own direction.
   assertEquals(uiDir, getComputedStyle(mirror.parentElement!).direction, step);
   assertEquals(textDir, getComputedStyle(input).direction, step);
   assertEquals(textDir, getComputedStyle(mirror).direction, step);
   // An RTL input scrolls towards the end of its text with negative offsets.
   assertTrue(
       textDir === 'rtl' ? input.scrollLeft < 0 : input.scrollLeft > 0,
       `${step}: input should be scrolled`);

   const iconRect = searchbox.$.input.$.icon.getBoundingClientRect();
   const inputRect = input.getBoundingClientRect();
   const mirrorRect = mirror.getBoundingClientRect();
   assertEquals(
       uiDir === 'ltr' ? iconRect.right : iconRect.left,
       uiDir === 'ltr' ? inputRect.left : inputRect.right,
       `${step}: leading edge`);
   assertEquals(inputRect.left, mirrorRect.left, `${step}: left edge`);
   assertEquals(inputRect.right, mirrorRect.right, `${step}: right edge`);
   // The text areas (inside the padding) and the max scroll offsets must match
   // too. Unlike for #mirror, the input's clientWidth excludes its padding, so
   // compare the max scroll offsets rather than the client widths.
   const inputStyle = getComputedStyle(input);
   const mirrorStyle = getComputedStyle(mirror);
   assertEquals(
       inputStyle.paddingLeft, mirrorStyle.paddingLeft, `${step}: paddingLeft`);
   assertEquals(
       inputStyle.paddingRight, mirrorStyle.paddingRight,
       `${step}: paddingRight`);
   assertEquals(
       input.scrollWidth - input.clientWidth,
       mirror.scrollWidth - mirror.clientWidth, `${step}: max scrollLeft`);
   assertEquals(input.scrollLeft, mirror.scrollLeft, `${step}: scrollLeft`);
 }

 [false, true].forEach(aimButtonVisible => {
   ['ltr', 'rtl'].forEach(uiDir => {
     test(
         `MirrorAlignsWithScrolledInput_AimButton${
             aimButtonVisible ? 'Visible' : 'Hidden'}_${uiDir.toUpperCase()}`,
         async () => {
           // `searchbox` is recreated for every test, so this doesn't leak.
           searchbox.dir = uiDir;
           testProxy.page.setAimButtonVisible(aimButtonVisible);
           await microtasksFinished();

           await setLongUrlWithCaretAtEnd();
           assertEquals(aimButtonVisible, isVisible(searchbox.$.composeButton));

           // The caret is at the end of the overflowing text, so the input is
           // scrolled to (about) its max scroll offset. scrollLeft can be
           // fractional while scrollWidth and clientWidth are rounded.
           const input = searchbox.$.input.inputElement;
           assertTrue(
               input.scrollLeft >= input.scrollWidth - input.clientWidth - 1);
           assertMirrorAlignedWithInput(uiDir, 'caret at end');
         });
   });
 });

 // The AIM button can be shown/hidden while a URL is already displayed (e.g.
 // by toggling "Always show AI Mode" in the omnibox context menu), which
 // resizes the input (and thus may re-clamp its scroll offset) in place.
 ['ltr', 'rtl'].forEach(uiDir => {
   test(
       `MirrorAlignsWithScrolledInputWhenAimButtonToggled_${
           uiDir.toUpperCase()}`,
       async () => {
         searchbox.dir = uiDir;
         testProxy.page.setAimButtonVisible(true);
         await microtasksFinished();
         await setLongUrlWithCaretAtEnd();
         assertTrue(isVisible(searchbox.$.composeButton));
         assertMirrorAlignedWithInput(uiDir, 'initially visible');

         testProxy.page.setAimButtonVisible(false);
         await microtasksFinished();
         assertFalse(isVisible(searchbox.$.composeButton));
         assertMirrorAlignedWithInput(uiDir, 'after hiding');

         testProxy.page.setAimButtonVisible(true);
         await microtasksFinished();
         assertTrue(isVisible(searchbox.$.composeButton));
         assertMirrorAlignedWithInput(uiDir, 'after showing again');
       });
 });

 // An <input> clips its text, and so its selection highlight, to its content
 // box, so the #mirror must clip its (overflowing) text there too: no more and
 // no less. Uses an IntersectionObserver (which applies the clips of the
 // #mirror and its ancestors, but ignores the input painted above it) to
 // measure the #mirror's text that isn't clipped away and, in the same frame,
 // the input, since the layout can still change asynchronously (e.g. the AIM
 // button collapses to its icon-only variant once a later update notices that
 // the text overflows). Allows 1px for rounding.
 async function assertMirrorTextClippedLikeInput(step: string) {
   const input = searchbox.$.input.inputElement;
   const mirror = $$<HTMLElement>(searchbox.$.input, '#mirror');
   assertTrue(!!mirror);
   const spans = Array.from(mirror.children);
   assertTrue(spans.length > 0);
   const targets = [input, ...spans];
   const rects: DOMRectReadOnly[] = [];
   let contentLeft = 0;
   let contentRight = 0;
   await new Promise<void>(resolve => {
     let pending = targets.length;
     const observer = new IntersectionObserver(entries => {
       for (const entry of entries) {
         if (entry.target === input) {
           const style = getComputedStyle(input);
           contentLeft = entry.boundingClientRect.left +
               parseFloat(style.borderLeftWidth) +
               parseFloat(style.paddingLeft);
           contentRight = entry.boundingClientRect.right -
               parseFloat(style.borderRightWidth) -
               parseFloat(style.paddingRight);
         } else if (entry.intersectionRect.width > 0) {
           rects.push(entry.intersectionRect);
         }
       }
       pending -= entries.length;
       if (pending <= 0) {
         observer.disconnect();
         resolve();
       }
     });
     targets.forEach(target => observer.observe(target));
   });
   assertTrue(rects.length > 0, `${step}: some #mirror text should be visible`);
   const left = Math.min(...rects.map(rect => rect.left));
   const right = Math.max(...rects.map(rect => rect.right));
   assertTrue(
       Math.abs(left - contentLeft) <= 1,
       `${step}: #mirror text starts at ${left}px, input text at ${
           contentLeft}px`);
   assertTrue(
       Math.abs(right - contentRight) <= 1,
       `${step}: #mirror text ends at ${right}px, input text at ${
           contentRight}px`);
 }

 // While the AIM button is hidden, the input's padding leaves a gap at the end
 // of the row, in which the input paints neither text nor selection. E.g. with
 // all of a long URL selected (as after focusing the omnibox), the #mirror
 // must not paint the URL's overflowing end into the gap, past the end of the
 // selection highlight. In RTL UIs, the gap is on the left, next to the
 // overflowing start of a scrolled (LTR) URL.
 [false, true].forEach(aimButtonVisible => {
   ['ltr', 'rtl'].forEach(uiDir => {
     test(
         `MirrorTextIsClippedLikeInput_AimButton${
             aimButtonVisible ? 'Visible' : 'Hidden'}_${uiDir.toUpperCase()}`,
         async () => {
           searchbox.dir = uiDir;
           testProxy.page.setAimButtonVisible(aimButtonVisible);
           await microtasksFinished();

           await setLongUrlWithCaretAtEnd(/*selectAll=*/ true);
           assertEquals(aimButtonVisible, isVisible(searchbox.$.composeButton));
           const input = searchbox.$.input.inputElement;
           assertEquals(0, input.selectionStart);
           assertEquals(input.value.length, input.selectionEnd);
           assertEquals(0, input.scrollLeft);
           await assertMirrorTextClippedLikeInput('all selected');
           assertEquals(aimButtonVisible, isVisible(searchbox.$.composeButton));

           await setLongUrlWithCaretAtEnd();
           assertTrue(input.scrollLeft > 0, 'input should be scrolled');
           await assertMirrorTextClippedLikeInput('caret at end');
           assertEquals(aimButtonVisible, isVisible(searchbox.$.composeButton));
         });
   });
 });

 // Clicking into the omnibox selects all of the URL and shows its start.
 // ArrowRight and End then collapse the selection to the end of the URL
 // (unelided, if it was elided), which must scroll into view so that the
 // caret is visible. The #mirror must follow.
 ['ArrowRight', 'End'].forEach(key => {
   [true, false].forEach(elided => {
     ['ltr', 'rtl'].forEach(uiDir => {
       test(
           `${key}OnSelectedLongUrlScrollsCaretAtEndIntoView_${
               elided ? 'Elided' : 'Unelided'}_${uiDir.toUpperCase()}`,
           async () => {
             searchbox.dir = uiDir;
             const prefix = 'https://www.';
             const fullUrl = prefix + 'example.com/' +
                 'foo/bar/baz/eggs/spam/'.repeat(20);
             const text = elided ? fullUrl.substring(prefix.length) : fullUrl;
             // Emphasizes the host, "www.example.com" or "example.com".
             const urlEmphasis = (url: string) => {
               const hostStart = url.startsWith(prefix) ? 'https://'.length : 0;
               return {
                 deemphasisMode: UrlDeemphasisMode.kAllButHost,
                 textIsUrl: true,
                 schemeRange: {start: 0, end: hostStart ? 'https'.length : 0},
                 hostRange:
                     {start: hostStart, end: url.indexOf('/', hostStart)},
                 schemeStrikeThrough: false,
                 schemeDangerous: false,
               };
             };
             callbackRouter.setInputState(createDefaultOmniboxInputState({
               text,
               fullUrl,
               urlEmphasis: urlEmphasis(text),
               unelidedUrlEmphasis: urlEmphasis(fullUrl),
               selection: {start: 0, end: text.length},
               isFocused: true,
             }));
             await microtasksFinished();
             const input = searchbox.$.input.inputElement;
             input.focus();
             assertEquals(text, input.value);
             assertTrue(input.scrollWidth > input.clientWidth);
             assertEquals(0, input.scrollLeft);

             dispatchKeydown({key});
             // Let the input's scroll event sync the #mirror.
             await microtasksFinished();
             await new Promise(resolve => requestAnimationFrame(resolve));

             assertEquals(fullUrl, input.value);
             assertEquals(fullUrl.length, input.selectionStart);
             assertEquals(fullUrl.length, input.selectionEnd);
             assertTextOffsetVisible(input, fullUrl.length);
             assertMirrorAlignedWithInput(uiDir, `after ${key}`);
           });
     });
   });
 });

 // An RTL query (e.g. in Arabic) gets an RTL input (via dir="auto"), whatever
 // the UI direction, which shows the end of its text, on the left, at its most
 // negative scroll offset.
 ['ArrowRight', 'End'].forEach(key => {
   ['ltr', 'rtl'].forEach(uiDir => {
     test(
         `${key}OnSelectedLongRtlQueryScrollsCaretAtEndIntoView_${
             uiDir.toUpperCase()}`,
         async () => {
           searchbox.dir = uiDir;
           // "Open new tab", repeated so that it overflows the input.
           const text = 'افتح علامة تبويب جديدة '.repeat(15).trim();
           callbackRouter.setInputState(createDefaultOmniboxInputState({
             text,
             userInputInProgress: true,
             selection: {start: 0, end: text.length},
             isFocused: true,
           }));
           await microtasksFinished();
           const input = searchbox.$.input.inputElement;
           input.focus();
           assertEquals(text, input.value);
           assertEquals('rtl', getComputedStyle(input).direction);
           assertTrue(input.scrollWidth > input.clientWidth);
           assertEquals(0, input.scrollLeft);

           dispatchKeydown({key});
           // Let the input's scroll event sync the #mirror.
           await microtasksFinished();
           await new Promise(resolve => requestAnimationFrame(resolve));

           assertEquals(text.length, input.selectionStart);
           assertEquals(text.length, input.selectionEnd);
           assertTextOffsetVisible(input, text.length);
           assertMirrorAlignedWithInput(
               uiDir, `after ${key}`, /*textDir=*/ 'rtl');
         });
   });
 });

 // Pasting long RTL text into the focused input (whether empty or replacing a
 // selected URL) flips direction to RTL and must scroll the input to its most
 // negative offset so the caret at the end is visible, with #mirror following.
 ['ltr', 'rtl'].forEach(uiDir => {
   test(
       `HandlesPasteLongRtlScrollsCaretAtEndIntoView_${uiDir.toUpperCase()}`,
       async () => {
         searchbox.dir = uiDir;
         const longRtl = 'مرحبا بالعالم '.repeat(25) + 'مرحبا chrome world 123';
         const input = searchbox.$.input.inputElement;
         input.focus();

         const dataTransfer = new DataTransfer();
         dataTransfer.setData('text/plain', longRtl);
         const pasteEvent = new ClipboardEvent('paste', {
           clipboardData: dataTransfer,
           cancelable: true,
         });
         searchbox.$.input.dispatchEvent(pasteEvent);
         await microtasksFinished();
         await new Promise(resolve => requestAnimationFrame(resolve));

         assertTrue(pasteEvent.defaultPrevented);
         assertEquals(longRtl, input.value);
         assertEquals(longRtl.length, input.selectionStart);
         assertEquals(longRtl.length, input.selectionEnd);
         assertEquals('rtl', getComputedStyle(input).direction);
         assertTrue(input.scrollWidth > input.clientWidth);
         assertTrue(
             Math.abs(
                 input.scrollLeft - -(input.scrollWidth - input.clientWidth)) <=
                 1,
             `scrollLeft ${input.scrollLeft} should be near ${
                 - (input.scrollWidth - input.clientWidth)}`);
         assertMirrorAlignedWithInput(
             uiDir, 'after RTL paste', /*textDir=*/ 'rtl');
       });

   test(
       `HandlesPasteLongRtlOverSelectedUrlScrollsCaretAtEndIntoView_${
           uiDir.toUpperCase()}`,
       async () => {
         searchbox.dir = uiDir;
         const url = 'https://example.com';
         callbackRouter.setInputState(createDefaultOmniboxInputState({
           text: url,
           fullUrl: url,
           urlEmphasis: {
             deemphasisMode: UrlDeemphasisMode.kAllButHost,
             textIsUrl: true,
             schemeRange: {start: 0, end: 5},
             hostRange: {start: 8, end: 19},
             schemeStrikeThrough: false,
             schemeDangerous: false,
           },
           selection: {start: 0, end: url.length},
           isFocused: true,
         }));
         await microtasksFinished();
         const input = searchbox.$.input.inputElement;
         input.focus();
         assertEquals('ltr', getComputedStyle(input).direction);

         const longRtl = 'مرحبا بالعالم '.repeat(25) + 'مرحبا chrome world 123';
         const dataTransfer = new DataTransfer();
         dataTransfer.setData('text/plain', longRtl);
         searchbox.$.input.dispatchEvent(new ClipboardEvent('paste', {
           clipboardData: dataTransfer,
           cancelable: true,
         }));
         await microtasksFinished();
         await new Promise(resolve => requestAnimationFrame(resolve));

         assertEquals(longRtl, input.value);
         assertEquals(longRtl.length, input.selectionStart);
         assertEquals(longRtl.length, input.selectionEnd);
         assertEquals('rtl', getComputedStyle(input).direction);
         assertTrue(
             Math.abs(
                 input.scrollLeft - -(input.scrollWidth - input.clientWidth)) <=
             1);
         assertMirrorAlignedWithInput(
             uiDir, 'after RTL paste over URL', /*textDir=*/ 'rtl');
       });

   test(
       `SetInputStateLongRtlCaretAtEndScrollsToEnd_${uiDir.toUpperCase()}`,
       async () => {
         searchbox.dir = uiDir;
         const longRtl = 'مرحبا بالعالم '.repeat(25) + 'مرحبا chrome world 123';
         callbackRouter.setInputState(createDefaultOmniboxInputState({
           text: longRtl,
           userInputInProgress: true,
           selection: {start: longRtl.length, end: longRtl.length},
           isFocused: true,
         }));
         await microtasksFinished();
         await new Promise(resolve => requestAnimationFrame(resolve));

         const input = searchbox.$.input.inputElement;
         assertEquals(longRtl.length, input.selectionStart);
         assertEquals(longRtl.length, input.selectionEnd);
         assertEquals('rtl', getComputedStyle(input).direction);
         assertTrue(input.scrollWidth > input.clientWidth);
         assertTrue(
             Math.abs(
                 input.scrollLeft - -(input.scrollWidth - input.clientWidth)) <=
             1);
         assertMirrorAlignedWithInput(
             uiDir, 'after setInputState RTL', /*textDir=*/ 'rtl');
       });
 });

 test('MirrorElidesUnfocusedLongRtlDraftAfterTabSwitch', async () => {
   const longRtl = 'مرحبا بالعالم '.repeat(25) + 'مرحبا chrome world 123';
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     text: longRtl,
     selection: {start: longRtl.length, end: longRtl.length},
     userInputInProgress: true,
     isFocused: false,
     isTabSwitch: true,
   }));
   await microtasksFinished();
   await new Promise(resolve => requestAnimationFrame(resolve));

   const input = searchbox.$.input.inputElement;
   const mirror = $$<HTMLElement>(searchbox.$.input, '#mirror');
   assertTrue(!!mirror);
   assertEquals('rtl', getComputedStyle(input).direction);
   assertTrue(input.scrollWidth > input.clientWidth);
   assertEquals('ellipsis', getComputedStyle(mirror).textOverflow);
   assertEquals(0, input.scrollLeft);
   assertEquals(0, mirror.scrollLeft);
 });

 test('HandlesPasteLongRtlInMiddleScrollsCaretIntoView', async () => {
   const prefix = 'مرحبا ';
   const suffix = 'نهاية';
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     text: prefix + suffix,
     userInputInProgress: true,
     selection: {start: prefix.length, end: prefix.length},
     isFocused: true,
   }));
   await microtasksFinished();
   const input = searchbox.$.input.inputElement;
   input.focus();

   const pasted = 'مرحبا بالعالم '.repeat(25).trim();
   const dataTransfer = new DataTransfer();
   dataTransfer.setData('text/plain', pasted);
   searchbox.$.input.dispatchEvent(new ClipboardEvent('paste', {
     clipboardData: dataTransfer,
     cancelable: true,
   }));
   await microtasksFinished();
   await new Promise(resolve => requestAnimationFrame(resolve));

   const expectedCaret = prefix.length + pasted.length;
   assertEquals(expectedCaret, input.selectionStart);
   assertEquals(expectedCaret, input.selectionEnd);
   assertEquals('rtl', getComputedStyle(input).direction);
   assertTextOffsetVisible(input, expectedCaret);
   assertMirrorAlignedWithInput(
       'ltr', 'after mid-string RTL paste', /*textDir=*/ 'rtl');
 });

 // RTL text lays out runs like an English word or a number LTR, so the width
 // of the text before an offset isn't its distance from the start edge there.
 // A range handed off from the native omnibox inside such a run must not be
 // scrolled out of view.
 test('SetInputStateKeepsRangeInLtrRunOfRtlQueryInView', async () => {
   const ltrRun = 'chrome world 123';
   // "Open new tab", repeated so that it overflows the input.
   const text = 'افتح علامة تبويب جديدة '.repeat(15) + ltrRun;
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     text,
     userInputInProgress: true,
     selection: {start: text.length, end: text.length},
     isFocused: true,
   }));
   await microtasksFinished();
   const input = searchbox.$.input.inputElement;
   assertEquals('rtl', getComputedStyle(input).direction);
   assertTrue(input.scrollWidth > input.clientWidth);

   // A drag over "rom" in "chrome".
   const start = text.length - ltrRun.length + 'ch'.length;
   const end = start + 'rom'.length;
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     sequenceNumber: 2,
     text,
     userInputInProgress: true,
     selection: {start, end},
     isFocused: true,
   }));
   await microtasksFinished();
   // Let the input's scroll event sync the #mirror.
   await new Promise(resolve => requestAnimationFrame(resolve));

   assertEquals(start, input.selectionStart);
   assertEquals(end, input.selectionEnd);
   assertMirrorAlignedWithInput('ltr', 'after handoff', /*textDir=*/ 'rtl');
   // The #mirror paints the same text at the same place, so measure where the
   // range is painted there.
   const mirror = $$<HTMLElement>(searchbox.$.input, '#mirror');
   assertTrue(!!mirror);
   const textNode = mirror.querySelector('span')!.firstChild!;
   const range = document.createRange();
   range.setStart(textNode, start);
   range.setEnd(textNode, end);
   const rangeRect = range.getBoundingClientRect();
   const inputRect = input.getBoundingClientRect();
   const style = getComputedStyle(input);
   const visibleLeft = inputRect.left + parseFloat(style.borderLeftWidth) +
       parseFloat(style.paddingLeft);
   const visibleRight = inputRect.right - parseFloat(style.borderRightWidth) -
       parseFloat(style.paddingRight);
   assertTrue(
       rangeRect.left >= visibleLeft - 1 && rangeRect.right <= visibleRight + 1,
       `range at ${rangeRect.left}px to ${rangeRect.right}px is outside the ` +
           `visible ${visibleLeft}px to ${visibleRight}px`);
 });

 test('RedoPasteLongRtlScrollsCaretAtEndIntoView', async () => {
   const longRtl = 'مرحبا بالعالم '.repeat(25) + 'مرحبا chrome world 123';
   const input = searchbox.$.input.inputElement;
   input.focus();

   const dataTransfer = new DataTransfer();
   dataTransfer.setData('text/plain', longRtl);
   searchbox.$.input.dispatchEvent(new ClipboardEvent('paste', {
     clipboardData: dataTransfer,
     cancelable: true,
   }));
   await microtasksFinished();
   assertEquals(longRtl, input.value);

   // Undo clears back to empty.
   dispatchKeydown({key: 'z', ctrlKey: !isMac, metaKey: isMac});
   await microtasksFinished();
   assertEquals('', input.value);
   assertEquals(0, input.scrollLeft);

   // Redo restores the long RTL text and scrolls the caret at the end into
   // view.
   dispatchKeydown({key: 'z', shiftKey: true, ctrlKey: !isMac, metaKey: isMac});
   await microtasksFinished();
   await new Promise(resolve => requestAnimationFrame(resolve));

   assertEquals(longRtl, input.value);
   assertEquals(longRtl.length, input.selectionStart);
   assertEquals(longRtl.length, input.selectionEnd);
   assertEquals('rtl', getComputedStyle(input).direction);
   assertTrue(
       Math.abs(input.scrollLeft - -(input.scrollWidth - input.clientWidth)) <=
       1);
   assertMirrorAlignedWithInput(
       'ltr', 'after redo RTL paste', /*textDir=*/ 'rtl');
 });

 // Like in the native omnibox (`OmniboxViewViews`), ArrowLeft collapses a
 // select-all of an elided URL to the start of the elided URL within the
 // unelided one, i.e. after the elided prefix, while Home collapses it to the
 // very start.
 [{key: 'ArrowLeft', caret: 'https://www.'.length},
  {key: 'Home', caret: 0},
 ].forEach(({key, caret}) => {
   test(`${key}OnSelectedElidedUrlUnelidesWithCaretAt${caret}`, async () => {
     const elidedText = 'example.com/' +
         'foo/bar/baz/eggs/spam/'.repeat(20);
     const fullUrl = 'https://www.' + elidedText;
     callbackRouter.setInputState(createDefaultOmniboxInputState({
       text: elidedText,
       fullUrl,
       selection: {start: 0, end: elidedText.length},
       isFocused: true,
     }));
     await microtasksFinished();
     const input = searchbox.$.input.inputElement;
     input.focus();
     assertEquals(elidedText, input.value);
     assertTrue(input.scrollWidth > input.clientWidth);
     assertEquals(0, input.scrollLeft);

     const keydown = dispatchKeydown({key});
     await microtasksFinished();

     assertEquals(fullUrl, input.value);
     assertEquals(caret, input.selectionStart);
     assertEquals(caret, input.selectionEnd);
     // ArrowLeft's default action would move the caret one more character to
     // the left, before the last "." of "https://www.", while Home's has
     // nowhere to move it.
     assertEquals(key === 'ArrowLeft', keydown.defaultPrevented);
     assertEquals(0, input.scrollLeft);
     assertTextOffsetVisible(input, caret);
   });
 });

 // An intranet URL's elided form isn't always a substring of it, e.g.
 // "https://foobar" is elided to "foobar/".
 test('ArrowLeftOnSelectedElidedIntranetUrlPutsCaretAfterPrefix', async () => {
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     text: 'foobar/',
     fullUrl: 'https://foobar',
     selection: {start: 0, end: 'foobar/'.length},
     isFocused: true,
   }));
   await microtasksFinished();
   const input = searchbox.$.input.inputElement;
   input.focus();

   const keydown = dispatchKeydown({key: 'ArrowLeft'});
   await microtasksFinished();

   assertEquals('https://foobar', input.value);
   assertEquals('https://'.length, input.selectionStart);
   assertEquals('https://'.length, input.selectionEnd);
   assertTrue(keydown.defaultPrevented);
 });

 // Keys with modifiers (e.g. Alt+Left, which goes back) still collapse the
 // selection to the very start, and keep their default action.
 test('AltArrowLeftOnSelectedElidedUrlKeepsDefaultAction', async () => {
   const elidedText = 'example.com/foo';
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     text: elidedText,
     fullUrl: 'https://www.' + elidedText,
     selection: {start: 0, end: elidedText.length},
     isFocused: true,
   }));
   await microtasksFinished();
   const input = searchbox.$.input.inputElement;
   input.focus();

   const keydown = dispatchKeydown({key: 'ArrowLeft', altKey: true});
   await microtasksFinished();

   assertEquals(0, input.selectionStart);
   assertEquals(0, input.selectionEnd);
   assertFalse(keydown.defaultPrevented);
 });

 // Likewise, ArrowLeft and Home collapse a select-all to the start of the
 // text, which must scroll into view, e.g. after Ctrl/Cmd+L selected all of
 // the text without scrolling while the caret was at its end.
 ['ArrowLeft', 'Home'].forEach(key => {
   test(`${key}OnSelectedLongUrlScrollsCaretAtStartIntoView`, async () => {
     await setLongUrlWithCaretAtEnd();
     const input = searchbox.$.input.inputElement;
     input.focus();
     assertTrue(input.scrollLeft > 0);
     // Select all of the text with Ctrl+L (Cmd+L on Mac), the shortcut to
     // focus the location bar.
     dispatchKeydown({key: 'l', ctrlKey: !isMac, metaKey: isMac});
     await microtasksFinished();
     await new Promise(resolve => requestAnimationFrame(resolve));
     assertEquals(0, input.selectionStart);
     assertEquals(input.value.length, input.selectionEnd);
     assertTrue(input.scrollLeft > 0);

     dispatchKeydown({key});
     // Let the input's scroll event sync the #mirror.
     await microtasksFinished();
     await new Promise(resolve => requestAnimationFrame(resolve));

     assertEquals(0, input.selectionStart);
     assertEquals(0, input.selectionEnd);
     assertEquals(0, input.scrollLeft);
     const mirror = $$<HTMLElement>(searchbox.$.input, '#mirror');
     assertTrue(!!mirror);
     assertEquals(0, mirror.scrollLeft);
   });
 });

 // The popup stays open, but unfocused, when the user edits the text and then
 // clicks into the page. Like the input (whose own text is transparent), the
 // #mirror must then elide its overflowing end with an ellipsis, at the same
 // scroll offset and within the same box as the input.
 test('MirrorElidesOverflowingTextWhenUnfocused', async () => {
   const text = 'https://example.com/' +
       'foo/bar/baz/eggs/spam/'.repeat(20);
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     text,
     urlEmphasis: {
       deemphasisMode: UrlDeemphasisMode.kAllButHost,
       textIsUrl: true,
       schemeRange: {start: 0, end: 5},
       hostRange: {start: 8, end: 19},
       schemeStrikeThrough: false,
       schemeDangerous: false,
     },
     selection: {start: text.length, end: text.length},
     userInputInProgress: true,
     isFocused: true,
   }));
   await microtasksFinished();

   const input = searchbox.$.input.inputElement;
   const mirror = $$<HTMLElement>(searchbox.$.input, '#mirror');
   assertTrue(!!mirror);
   assertTrue(isVisible(mirror));
   assertTrue(input.scrollWidth > input.clientWidth, 'text should overflow');

   // While focused, the text scrolls with the caret, so it must not be elided.
   assertTrue(mirror.parentElement!.matches(':focus-within'));
   assertTrue(input.scrollLeft > 0, 'focused input should be scrolled');
   assertEquals('clip', getComputedStyle(mirror).textOverflow);

   callbackRouter.setFocus(
       false, /*queryZps=*/ false, /*selectAll=*/ false,
       /*showFullUrl=*/ false);
   await microtasksFinished();
   // The input is scrolled back to its start once unfocused (whether or not
   // the page has system focus, without which blur() fires no blur event), and
   // the #mirror follows on the input's scroll event, which fires before the
   // next animation frame callbacks.
   await new Promise(resolve => requestAnimationFrame(resolve));
   assertFalse(mirror.parentElement!.matches(':focus-within'));
   assertFalse(isVisible(searchbox.$.composeButton));
   assertEquals(text, input.value);
   assertEquals(0, input.scrollLeft);
   assertEquals(0, mirror.scrollLeft);
   assertEquals('ellipsis', getComputedStyle(mirror).textOverflow);
   // The ellipsis is styled like the trailing (de-emphasized) path.
   const lastSpan = mirror.lastElementChild!;
   assertTrue(lastSpan.classList.contains('dimmed'));
   assertEquals(
       getComputedStyle(lastSpan).color, getComputedStyle(mirror).color);
   const inputRect = input.getBoundingClientRect();
   const mirrorRect = mirror.getBoundingClientRect();
   assertEquals(inputRect.left, mirrorRect.left);
   assertEquals(inputRect.right, mirrorRect.right);

   // Refocusing stops eliding the text again.
   callbackRouter.setFocus(
       true, /*queryZps=*/ false, /*selectAll=*/ false, /*showFullUrl=*/ false);
   await microtasksFinished();
   assertTrue(mirror.parentElement!.matches(':focus-within'));
   assertEquals('clip', getComputedStyle(mirror).textOverflow);
 });

 // Switching to a tab whose omnibox has an unfocused draft restores it with
 // the caret at its end. The input isn't focused, so it must show the start of
 // the text, with the #mirror eliding the end (rather than scrolling the
 // ellipsis out of view).
 test('MirrorElidesUnfocusedDraftAfterTabSwitch', async () => {
   callbackRouter.setInputState(
       createDefaultOmniboxInputState({text: 'https://example.org/'}));
   await microtasksFinished();
   const input = searchbox.$.input.inputElement;
   const mirror = $$<HTMLElement>(searchbox.$.input, '#mirror');
   assertTrue(!!mirror);
   assertEquals(0, input.scrollLeft);

   // `OnTabChanged()` restores an unfocused draft with the caret at its end.
   const text = 'https://example.com/' +
       'foo/bar/baz/eggs/spam/'.repeat(20);
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     text,
     selection: {start: text.length, end: text.length},
     userInputInProgress: true,
     isTabSwitch: true,
   }));
   await microtasksFinished();
   // The #mirror follows on the input's (asynchronous) scroll event.
   await new Promise(resolve => requestAnimationFrame(resolve));
   assertTrue(input.scrollWidth > input.clientWidth, 'text should overflow');
   assertEquals('ellipsis', getComputedStyle(mirror).textOverflow);
   assertEquals(0, input.scrollLeft);
   assertEquals(0, mirror.scrollLeft);
 });

 // While the AIM button is hidden, the gap it leaves at the end of the row is
 // part of the input (with #mirror padded alike), so that a click in it places
 // the caret, like in the Views omnibox. The gap must stay at the end of the
 // field in RTL UIs, even though URLs are laid out LTR.
 ['ltr', 'rtl'].forEach(uiDir => {
   test(
       `TrailingGapIsPartOfInputWhenAimButtonHidden_${uiDir.toUpperCase()}`,
       async () => {
         searchbox.dir = uiDir;
         testProxy.page.setAimButtonVisible(false);
         await microtasksFinished();
         await setLongUrlWithCaretAtEnd();
         assertFalse(isVisible(searchbox.$.composeButton));
         assertMirrorAlignedWithInput(uiDir, 'caret at end');

         const input = searchbox.$.input.inputElement;
         for (const {x, y} of getTrailingGapPoints()) {
           assertEquals(
               input, searchbox.$.input.shadowRoot.elementFromPoint(x, y),
               `hit-test at (${x}, ${y})`);
         }

         // The text still stops short of the gap.
         const mirror = $$<HTMLElement>(searchbox.$.input, '#mirror');
         assertTrue(!!mirror);
         for (const element of [input, mirror]) {
           const style = getComputedStyle(element);
           assertEquals(
               uiDir === 'ltr' ? '0px' : '18px', style.paddingLeft, element.id);
           assertEquals(
               uiDir === 'ltr' ? '18px' : '0px', style.paddingRight,
               element.id);
         }
       });
 });

 test('UpdatesUrlEmphasisFromAutocompleteMatchOnTextInput', async () => {
   const matchEmphasis: UrlEmphasis = {
     deemphasisMode: UrlDeemphasisMode.kAllButHost,
     textIsUrl: true,
     schemeRange: {start: 0, end: 5},
     hostRange: {start: 8, end: 19},
     schemeStrikeThrough: false,
     schemeDangerous: false,
   };

   callbackRouter.setInputState(createDefaultOmniboxInputState({
     text: '',
     isFocused: true,
   }));
   await microtasksFinished();

   // Simulate input typing; urlEmphasis is null until autocomplete results
   // arrive.
   searchbox.$.input.setInputText('https://example.com/test');
   searchbox.$.input.fire('searchbox-input-text-updated', {
     value: 'https://example.com/test',
     previousText: '',
     isComposing: false,
   });
   await microtasksFinished();
   assertEquals(null, searchbox.$.input.urlEmphasis);

   // Push autocomplete results with precomputed urlEmphasis on default match.
   testProxy.page.autocompleteResultChanged(createAutocompleteResult({
     queryId: searchbox.activeQueryId,
     input: 'https://example.com/test',
     matches: [
       createSearchMatch({
         allowedToBeDefaultMatch: true,
         isSearchType: false,
         fillIntoEdit: 'https://example.com/test',
         inlineAutocompletion: '',
         urlEmphasis: matchEmphasis,
       }),
     ],
   }));
   await microtasksFinished();

   assertDeepEquals(matchEmphasis, searchbox.$.input.urlEmphasis);
 });

 test('UpdatesUrlEmphasisOnUnelide', async () => {
   const elidedEmphasis: UrlEmphasis = {
     deemphasisMode: UrlDeemphasisMode.kAllButHost,
     textIsUrl: true,
     schemeRange: {start: 0, end: 0},
     hostRange: {start: 0, end: 11},
     schemeStrikeThrough: false,
     schemeDangerous: false,
   };
   const unelidedEmphasis: UrlEmphasis = {
     deemphasisMode: UrlDeemphasisMode.kAllButHost,
     textIsUrl: true,
     schemeRange: {start: 0, end: 5},
     hostRange: {start: 8, end: 19},
     schemeStrikeThrough: false,
     schemeDangerous: false,
   };

   callbackRouter.setInputState(createDefaultOmniboxInputState({
     text: 'example.com',
     fullUrl: 'https://example.com/',
     urlEmphasis: elidedEmphasis,
     unelidedUrlEmphasis: unelidedEmphasis,
     showFullUrl: false,
   }));
   await microtasksFinished();

   assertDeepEquals(elidedEmphasis, searchbox.$.input.urlEmphasis);

   // Unelide URL by selecting a subrange via input state.
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     text: 'example.com',
     fullUrl: 'https://example.com/',
     urlEmphasis: elidedEmphasis,
     unelidedUrlEmphasis: unelidedEmphasis,
     selection: {start: 0, end: 5},
     showFullUrl: false,
   }));
   await microtasksFinished();

   assertEquals(
       'https://example.com/', searchbox.getInputElement().inputElement.value);
   assertDeepEquals(unelidedEmphasis, searchbox.$.input.urlEmphasis);
 });

 test('SetsSecuritySchemeEmphasisFromInputState', async () => {
   const emphasis: UrlEmphasis = {
     deemphasisMode: UrlDeemphasisMode.kAllButHost,
     textIsUrl: true,
     schemeRange: {start: 0, end: 5},
     hostRange: {start: 8, end: 26},
     schemeStrikeThrough: true,
     schemeDangerous: true,
   };
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     text: 'https://expired.badssl.com/',
     urlEmphasis: emphasis,
   }));
   await microtasksFinished();

   assertDeepEquals(emphasis, searchbox.$.input.urlEmphasis);
 });

 test(
     'UpdatesUrlEmphasisOnKeyboardArrowNavigationAndEscapeRevert', async () => {
       const steadyStateEmphasis: UrlEmphasis = {
         deemphasisMode: UrlDeemphasisMode.kAllButHost,
         textIsUrl: true,
         schemeRange: {start: 0, end: 0},
         hostRange: {start: 0, end: 11},
         schemeStrikeThrough: false,
         schemeDangerous: false,
       };
       const match0Emphasis: UrlEmphasis = {
         deemphasisMode: UrlDeemphasisMode.kAllButHost,
         textIsUrl: true,
         schemeRange: {start: 0, end: 0},
         hostRange: {start: 0, end: 10},
         schemeStrikeThrough: false,
         schemeDangerous: false,
       };
       const match1Emphasis: UrlEmphasis = {
         deemphasisMode: UrlDeemphasisMode.kAllButHost,
         textIsUrl: true,
         schemeRange: {start: 0, end: 5},
         hostRange: {start: 8, end: 18},
         schemeStrikeThrough: false,
         schemeDangerous: false,
       };

       // Start on a webpage with a steady-state URL.
       callbackRouter.setInputState(createDefaultOmniboxInputState({
         text: 'example.com/page',
         permanentDisplayText: 'example.com/page',
         fullUrl: 'https://example.com/page',
         urlEmphasis: steadyStateEmphasis,
         isFocused: true,
       }));
       await microtasksFinished();
       assertDeepEquals(steadyStateEmphasis, searchbox.$.input.urlEmphasis);

       // User types 'red'.
       searchbox.$.input.setInputText('red');
       searchbox.$.input.fire('searchbox-input-text-updated', {
         value: 'red',
         previousText: 'example.com/page',
         isComposing: false,
       });
       await microtasksFinished();

       // Provide autocomplete results with precomputed urlEmphasis.
       const matches = [
         createSearchMatch({
           allowedToBeDefaultMatch: true,
           isSearchType: false,
           fillIntoEdit: 'redhat.com',
           inlineAutocompletion: 'hat.com',
           urlEmphasis: match0Emphasis,
         }),
         createSearchMatch({
           allowedToBeDefaultMatch: false,
           isSearchType: false,
           fillIntoEdit: 'https://redhat.com',
           destinationUrl: 'https://redhat.com',
           urlEmphasis: match1Emphasis,
         }),
       ];
       testProxy.page.autocompleteResultChanged(createAutocompleteResult({
         queryId: searchbox.activeQueryId,
         input: 'red',
         matches: matches,
       }));
       await microtasksFinished();

       assertTrue(searchbox.dropdownIsVisible);
       assertDeepEquals(match0Emphasis, searchbox.$.input.urlEmphasis);

       // Arrow down to second match.
       await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
         bubbles: true,
         cancelable: true,
         key: 'ArrowDown',
       }));
       await microtasksFinished();

       assertEquals(1, searchbox.selection.line);
       assertEquals(
           'https://redhat.com',
           searchbox.getInputElement().inputElement.value);
       assertDeepEquals(match1Emphasis, searchbox.$.input.urlEmphasis);

       // Escape Stage 1 (kRevertTemporaryText): reverts to default match 0.
       await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
         bubbles: true,
         cancelable: true,
         key: 'Escape',
       }));
       await microtasksFinished();
       assertEquals(0, searchbox.selection.line);
       assertEquals(
           'redhat.com', searchbox.getInputElement().inputElement.value);
       assertDeepEquals(match0Emphasis, searchbox.$.input.urlEmphasis);

       // Escape Stage 2 (kClosePopup): closes dropdown.
       await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
         bubbles: true,
         cancelable: true,
         key: 'Escape',
       }));
       await microtasksFinished();
       assertFalse(searchbox.dropdownIsVisible);

       // Escape Stage 3 (kClearUserInput): reverts to permanentDisplayText and
       // restores steadyStateEmphasis.
       await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
         bubbles: true,
         cancelable: true,
         key: 'Escape',
       }));
       await microtasksFinished();
       assertEquals(
           'example.com/page', searchbox.getInputElement().inputElement.value);
       assertDeepEquals(steadyStateEmphasis, searchbox.$.input.urlEmphasis);
     });

 test('ClearsUrlEmphasisWhenInputEmptied', async () => {
   const emphasis: UrlEmphasis = {
     deemphasisMode: UrlDeemphasisMode.kAllButHost,
     textIsUrl: true,
     schemeRange: {start: 0, end: 5},
     hostRange: {start: 8, end: 18},
     schemeStrikeThrough: false,
     schemeDangerous: false,
   };
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     text: 'https://redhat.com',
     urlEmphasis: emphasis,
   }));
   await microtasksFinished();
   assertDeepEquals(emphasis, searchbox.$.input.urlEmphasis);

   searchbox.getInputElement().setInput({text: '', inline: ''});
   await microtasksFinished();

   assertEquals(null, searchbox.$.input.urlEmphasis);
 });

 test('RestoresSteadyStateUrlEmphasisForElidedAndUnelidedUrls', async () => {
   const elidedEmphasis: UrlEmphasis = {
     deemphasisMode: UrlDeemphasisMode.kAllButHost,
     textIsUrl: true,
     schemeRange: {start: 0, end: 0},
     hostRange: {start: 0, end: 11},
     schemeStrikeThrough: false,
     schemeDangerous: false,
   };
   const unelidedEmphasis: UrlEmphasis = {
     deemphasisMode: UrlDeemphasisMode.kAllButHost,
     textIsUrl: true,
     schemeRange: {start: 0, end: 5},
     hostRange: {start: 8, end: 19},
     schemeStrikeThrough: false,
     schemeDangerous: false,
   };
   const match0Emphasis: UrlEmphasis = {
     deemphasisMode: UrlDeemphasisMode.kAllButHost,
     textIsUrl: true,
     schemeRange: {start: 0, end: 5},
     hostRange: {start: 8, end: 18},
     schemeStrikeThrough: false,
     schemeDangerous: false,
   };
   const match1Emphasis: UrlEmphasis = {
     deemphasisMode: UrlDeemphasisMode.kAllButHost,
     textIsUrl: true,
     schemeRange: {start: 0, end: 5},
     hostRange: {start: 8, end: 20},
     schemeStrikeThrough: false,
     schemeDangerous: false,
   };

   const zpsMatches = [
     createSearchMatch({
       allowedToBeDefaultMatch: false,
       isSearchType: false,
       fillIntoEdit: 'https://redhat.com',
       destinationUrl: 'https://redhat.com',
       urlEmphasis: match0Emphasis,
     }),
     createSearchMatch({
       allowedToBeDefaultMatch: false,
       isSearchType: false,
       fillIntoEdit: 'https://chromium.org',
       destinationUrl: 'https://chromium.org',
       urlEmphasis: match1Emphasis,
     }),
   ];

   // 1. Elided steady-state URL (`fullUrlShown_ === false`): returns
   // `urlEmphasis_`.
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     text: 'example.com/page',
     permanentDisplayText: 'example.com/page',
     fullUrl: 'https://example.com/page',
     urlEmphasis: elidedEmphasis,
     unelidedUrlEmphasis: unelidedEmphasis,
     userInputInProgress: false,
     showFullUrl: false,
     isFocused: true,
     isTabSwitch: true,
     matchesUpdate: MatchesUpdate.kQueryZps,
   }));
   await microtasksFinished();

   testProxy.page.autocompleteResultChanged(createAutocompleteResult({
     queryId: searchbox.activeQueryId,
     input: 'example.com/page',
     matches: zpsMatches,
   }));
   await microtasksFinished();
   assertEquals(-1, searchbox.matchIndex);
   assertDeepEquals(elidedEmphasis, searchbox.$.input.urlEmphasis);

   // Arrow down to match 0 and then match 1; emphasis updates to the
   // selected match's emphasis.
   await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
     bubbles: true,
     cancelable: true,
     key: 'ArrowDown',
   }));
   await microtasksFinished();
   assertDeepEquals(match0Emphasis, searchbox.$.input.urlEmphasis);

   await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
     bubbles: true,
     cancelable: true,
     key: 'ArrowDown',
   }));
   await microtasksFinished();
   assertDeepEquals(match1Emphasis, searchbox.$.input.urlEmphasis);

   // Escape Stage 1 (`kRevertTemporaryText` when default match is not
   // allowed to be default) restores elided steady-state URL emphasis.
   await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
     bubbles: true,
     cancelable: true,
     key: 'Escape',
   }));
   await microtasksFinished();
   assertDeepEquals(elidedEmphasis, searchbox.$.input.urlEmphasis);

   // 2. Unelided steady-state URL (`fullUrlShown_ === true`): returns
   // `unelidedUrlEmphasis_`.
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     text: 'example.com/page',
     permanentDisplayText: 'example.com/page',
     fullUrl: 'https://example.com/page',
     urlEmphasis: elidedEmphasis,
     unelidedUrlEmphasis: unelidedEmphasis,
     userInputInProgress: false,
     showFullUrl: true,
     isFocused: true,
     isTabSwitch: true,
     matchesUpdate: MatchesUpdate.kQueryZps,
   }));
   await microtasksFinished();

   testProxy.page.autocompleteResultChanged(createAutocompleteResult({
     queryId: searchbox.activeQueryId,
     input: 'example.com/page',
     matches: zpsMatches,
   }));
   await microtasksFinished();
   assertEquals(-1, searchbox.matchIndex);
   assertDeepEquals(unelidedEmphasis, searchbox.$.input.urlEmphasis);

   // Select match 0 and match 1 (overwriting the unelided URL with
   // temporary match text), then revert via Escape Stage 1; since the
   // input text reverts to the elided `lastQueriedInput`, emphasis returns
   // to `elidedEmphasis`.
   await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
     bubbles: true,
     cancelable: true,
     key: 'ArrowDown',
   }));
   await microtasksFinished();
   assertDeepEquals(match0Emphasis, searchbox.$.input.urlEmphasis);

   await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
     bubbles: true,
     cancelable: true,
     key: 'ArrowDown',
   }));
   await microtasksFinished();
   assertDeepEquals(match1Emphasis, searchbox.$.input.urlEmphasis);

   await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
     bubbles: true,
     cancelable: true,
     key: 'Escape',
   }));
   await microtasksFinished();
   assertEquals(
       'example.com/page', searchbox.getInputElement().inputElement.value);
   assertDeepEquals(elidedEmphasis, searchbox.$.input.urlEmphasis);

   searchbox.setSelection(kDefaultSelection);
   await microtasksFinished();
   await searchbox.handleKeyNavigation(new KeyboardEvent('keydown', {
     bubbles: true,
     cancelable: true,
     key: 'ArrowDown',
   }));
   await microtasksFinished();
   assertDeepEquals(match0Emphasis, searchbox.$.input.urlEmphasis);

   searchbox.setSelection(kDefaultSelection);
   await microtasksFinished();
   searchbox.updateInputForSelection(kDefaultSelection, 'Tab');
   assertEquals(
       'example.com/page', searchbox.getInputElement().inputElement.value);
   assertDeepEquals(elidedEmphasis, searchbox.$.input.urlEmphasis);

   // 3. Unelided steady-state URL when `unelidedUrlEmphasis_` is null:
   // falls back to `urlEmphasis_`.
   callbackRouter.setInputState(createDefaultOmniboxInputState({
     text: 'example.com/page',
     permanentDisplayText: 'example.com/page',
     fullUrl: 'https://example.com/page',
     urlEmphasis: elidedEmphasis,
     unelidedUrlEmphasis: null,
     userInputInProgress: false,
     showFullUrl: true,
     isFocused: true,
     isTabSwitch: true,
     matchesUpdate: MatchesUpdate.kQueryZps,
   }));
   await microtasksFinished();

   testProxy.page.autocompleteResultChanged(createAutocompleteResult({
     queryId: searchbox.activeQueryId,
     input: 'example.com/page',
     matches: zpsMatches,
   }));
   await microtasksFinished();
   assertDeepEquals(elidedEmphasis, searchbox.$.input.urlEmphasis);
 });

 test('UpdatesLayoutConstantsFromLoadTimeData', async () => {
   const originalConstants = {
     alignmentInsetTop: loadTimeData.getInteger('alignmentInsetTop'),
     alignmentInsetHorizontal:
         loadTimeData.getInteger('alignmentInsetHorizontal'),
     alignmentInsetBottom: loadTimeData.getInteger('alignmentInsetBottom'),
   };

   // Verify searchbox in `setup()` initialized its inline styles with the
   // C++ alignment insets provided by `OmniboxPopupUI`.
   assertEquals(
       `${originalConstants.alignmentInsetTop}px`,
       searchbox.style.getPropertyValue('--alignment-inset-top'));

   // Override `loadTimeData` with custom alignment insets and verify a newly
   // connected searchbox applies them as inline style custom properties.
   loadTimeData.overrideValues({
     alignmentInsetTop: 10,
     alignmentInsetHorizontal: 12,
     alignmentInsetBottom: 8,
   });

   const testSearchbox = document.createElement('omnibox-popup-searchbox');
   document.body.appendChild(testSearchbox);
   await microtasksFinished();

   assertEquals(
       '10px', testSearchbox.style.getPropertyValue('--alignment-inset-top'));
   assertEquals(
       '12px',
       testSearchbox.style.getPropertyValue('--alignment-inset-horizontal'));
   assertEquals(
       '8px', testSearchbox.style.getPropertyValue('--alignment-inset-bottom'));

   testSearchbox.remove();
   // Restore original values so `loadTimeData` does not leak into other tests.
   loadTimeData.overrideValues(originalConstants);
 });

  test('ComposeButtonDoesNotShiftWhenDropdownOpens', async () => {
    // Match `omnibox_popup_document_style.css` (`body { margin: 0; }`) so
    // `:host(:not([dropdown-is-visible]))`'s top margin does not collapse with
    // the default 8px user-agent body margin.
    const originalMargin = document.body.style.margin;
    document.body.style.margin = '0';
    searchbox.dropdownIsVisible = false;
    testProxy.page.setAimButtonVisible(true);
    await microtasksFinished();

    const composeButton = searchbox.$.composeButton;
    assertTrue(isVisible(composeButton));
    const glowContainer =
        composeButton.shadowRoot.querySelector<HTMLElement>('.glow-container');
    assertTrue(!!glowContainer);

    const closedGlowRect = glowContainer.getBoundingClientRect();

    // Open the dropdown by populating autocomplete matches.
    searchbox.activeQueryId = 0;
    searchbox.onAutocompleteResultChanged(createAutocompleteResult({
      queryId: 0,
      input: 'test',
      matches: [createSearchMatch({allowedToBeDefaultMatch: true})],
    }));
    await microtasksFinished();
    assertTrue(searchbox.dropdownIsVisible);

    const openGlowRect = glowContainer.getBoundingClientRect();
    assertEquals(closedGlowRect.top, openGlowRect.top);
    assertEquals(closedGlowRect.bottom, openGlowRect.bottom);
    assertEquals(closedGlowRect.left, openGlowRect.left);
    assertEquals(closedGlowRect.right, openGlowRect.right);

    document.body.style.margin = originalMargin;
  });
});

suite('OmniboxPopupSearchboxUnboundedAndJourneysTest', function() {
  registerSearchboxSuiteHooks();

  suite('Unbounded', () => {
    type UnboundedPrototype = HTMLElement&{
      showUnboundedElement?: () => Promise<void>,
      hideUnboundedElement?: () => Promise<void>,
    };
    const proto = HTMLElement.prototype as UnboundedPrototype;
    let originalShow: (() => Promise<void>)|undefined;
    let originalHide: (() => Promise<void>)|undefined;
    let calls: string[];
    let unbounded: boolean;
    let wrapper: HTMLElement;

    setup(async () => {
      calls = [];
      unbounded = false;
      originalShow = proto.showUnboundedElement;
      originalHide = proto.hideUnboundedElement;
      proto.showUnboundedElement = function() {
        calls.push('show');
        unbounded = true;
        return Promise.resolve();
      };
      proto.hideUnboundedElement = function() {
        calls.push('hide');
        unbounded = false;
        return Promise.resolve();
      };
      loadTimeData.overrideValues({useUnbounded: true});
      await createSearchbox();
    });

    async function createSearchbox() {
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      searchbox = document.createElement('omnibox-popup-searchbox');
      document.body.appendChild(searchbox);
      await microtasksFinished();
      wrapper = searchbox.$.inputWrapper;
      // `:unbounded` may not parse without the Blink feature, so answer it
      // from the stubs.
      const originalMatches = wrapper.matches.bind(wrapper);
      Object.defineProperty(wrapper, 'matches', {
        value: (selector: string) =>
            selector === ':unbounded' ? unbounded : originalMatches(selector),
      });
    }

    async function assertDropdownStaysBounded() {
      assertFalse(wrapper.hasAttribute('unbounded'));
      assertFalse(searchbox.$.input.hasAttribute('clip-selection-listbox'));
      assertEquals(
          '-10000px',
          getComputedStyle(searchbox.$.input.$.selectionListbox).left);

      searchbox.dropdownIsVisible = true;
      await microtasksFinished();
      searchbox.dropdownIsVisible = false;
      await microtasksFinished();
      assertDeepEquals([], calls);
    }

    teardown(() => {
      searchbox.remove();
      if (originalShow) {
        proto.showUnboundedElement = originalShow;
        proto.hideUnboundedElement = originalHide;
      } else {
        delete proto.showUnboundedElement;
        delete proto.hideUnboundedElement;
      }
      loadTimeData.overrideValues({useUnbounded: false});
    });

    test('TogglingDropdownShowsAndHidesUnboundedElement', async () => {
      assertTrue(wrapper.hasAttribute('unbounded'));

      searchbox.dropdownIsVisible = true;
      await microtasksFinished();
      assertDeepEquals(['show'], calls);

      searchbox.dropdownIsVisible = false;
      await microtasksFinished();
      assertDeepEquals(['show', 'hide'], calls);
    });

    test('LightDismissClosesDropdown', async () => {
      searchbox.activeQueryId = 0;
      searchbox.onAutocompleteResultChanged(createAutocompleteResult({
        queryId: 0,
        input: 'test',
        matches: [createSearchMatch({allowedToBeDefaultMatch: true})],
      }));
      await microtasksFinished();
      assertTrue(searchbox.dropdownIsVisible);
      assertTrue(!!searchbox.result);
      assertEquals(0, searchbox.selection.line);
      assertTrue(unbounded);
      testProxy.handler.reset();

      wrapper.dispatchEvent(new ToggleEvent(
          'beforetoggle', {oldState: 'open', newState: 'closed'}));
      await microtasksFinished();
      assertFalse(searchbox.dropdownIsVisible);
      assertEquals(null, searchbox.result);
      assertEquals(-1, searchbox.selection.line);
      assertEquals(1, testProxy.handler.getCallCount('stopAutocomplete'));
      assertTrue(testProxy.handler.getArgs('stopAutocomplete')[0]);
    });

    test('PressOutsideInputWrapperClosesDropdown', async () => {
      searchbox.activeQueryId = 0;
      searchbox.onAutocompleteResultChanged(createAutocompleteResult({
        queryId: 0,
        input: 'test',
        matches: [createSearchMatch({allowedToBeDefaultMatch: true})],
      }));
      await microtasksFinished();
      searchbox.$.input.focus();
      assertTrue(searchbox.dropdownIsVisible);
      assertTrue(unbounded);
      testProxy.handler.reset();

      // A press inside #inputWrapper keeps the dropdown open.
      const insidePress = new PointerEvent(
          'pointerdown', {bubbles: true, cancelable: true, composed: true});
      searchbox.$.matches.dispatchEvent(insidePress);
      await microtasksFinished();
      assertFalse(insidePress.defaultPrevented);
      assertTrue(searchbox.dropdownIsVisible);

      // A press in the shadow of the unbounded window targets the document.
      const shadowPress =
          new PointerEvent('pointerdown', {bubbles: true, cancelable: true});
      document.documentElement.dispatchEvent(shadowPress);
      await microtasksFinished();
      assertTrue(shadowPress.defaultPrevented);
      assertFalse(searchbox.dropdownIsVisible);
      assertEquals(null, searchbox.result);
      assertEquals(1, testProxy.handler.getCallCount('stopAutocomplete'));
      assertTrue(testProxy.handler.getArgs('stopAutocomplete')[0]);
      assertFalse(unbounded);
      assertEquals(searchbox.$.input, searchbox.shadowRoot.activeElement);

      // Once the dropdown is closed, presses outside are left alone.
      const laterPress =
          new PointerEvent('pointerdown', {bubbles: true, cancelable: true});
      document.documentElement.dispatchEvent(laterPress);
      assertFalse(laterPress.defaultPrevented);
    });

    test('TouchPressOutsideInputWrapperClosesDropdown', async () => {
      searchbox.activeQueryId = 0;
      searchbox.onAutocompleteResultChanged(createAutocompleteResult({
        queryId: 0,
        input: 'test',
        matches: [createSearchMatch({allowedToBeDefaultMatch: true})],
      }));
      await microtasksFinished();
      searchbox.$.input.focus();
      assertTrue(searchbox.dropdownIsVisible);
      assertTrue(unbounded);

      // A touch press in the shadow closes the dropdown on press, since a
      // touch drag never produces a `mousedown`.
      const touchPress = new PointerEvent(
          'pointerdown',
          {bubbles: true, cancelable: true, pointerType: 'touch'});
      document.documentElement.dispatchEvent(touchPress);
      await microtasksFinished();
      assertTrue(touchPress.defaultPrevented);
      assertFalse(searchbox.dropdownIsVisible);
      assertFalse(unbounded);
      assertEquals(searchbox.$.input, searchbox.shadowRoot.activeElement);
    });

    test('VisibilityChangeReappliesUnboundedElement', async () => {
      let visibilityState = 'hidden';
      Object.defineProperty(document, 'visibilityState', {
        configurable: true,
        get: () => visibilityState,
      });
      try {
        searchbox.dropdownIsVisible = true;
        await microtasksFinished();
        assertDeepEquals([], calls);
        assertFalse(unbounded);

        visibilityState = 'visible';
        document.dispatchEvent(new Event('visibilitychange'));
        await microtasksFinished();
        assertDeepEquals(['show'], calls);
        assertTrue(unbounded);
      } finally {
        Reflect.deleteProperty(document, 'visibilityState');
      }
    });

    test('CloseWhileOpeningHidesUnboundedElement', async () => {
      // `showUnboundedElement()` flips `:unbounded` synchronously while the
      // surface opens asynchronously; closing before it settles rejects with
      // `AbortError` and hides the element immediately.
      let rejectShow: (reason?: unknown) => void;
      proto.showUnboundedElement = function() {
        calls.push('show');
        unbounded = true;
        return new Promise((_resolve, reject) => {
          rejectShow = reject;
        });
      };
      searchbox.dropdownIsVisible = true;
      await microtasksFinished();
      assertDeepEquals(['show'], calls);
      assertTrue(unbounded);

      searchbox.dropdownIsVisible = false;
      rejectShow!(new DOMException('Aborted', 'AbortError'));
      await microtasksFinished();
      assertDeepEquals(['show', 'hide'], calls);
      assertFalse(unbounded);
    });

    test('InteractiveDismissalIsCanceled', async () => {
      searchbox.dropdownIsVisible = true;
      await microtasksFinished();

      const event = new ToggleEvent(
          'beforetoggle',
          {oldState: 'open', newState: 'closed', cancelable: true});
      wrapper.dispatchEvent(event);
      await microtasksFinished();
      assertTrue(event.defaultPrevented);
      assertTrue(searchbox.dropdownIsVisible);
      assertTrue(unbounded);
    });

    test('EscapeKeydownIsConsumedAndClosesDropdown', async () => {
      searchbox.dropdownIsVisible = true;
      await microtasksFinished();
      assertTrue(unbounded);
      handler.reset();

      // The browser forwards the Escape keydown to the page, and dismisses the
      // unbounded window only if the page doesn't consume it.
      const keydown = new KeyboardEvent('keydown', {
        key: 'Escape',
        code: 'Escape',
        bubbles: true,
        cancelable: true,
        composed: true,
      });
      searchbox.$.input.inputElement.dispatchEvent(keydown);
      await microtasksFinished();

      assertTrue(keydown.defaultPrevented);
      // The staged Escape handling closes the dropdown when there's no
      // temporary text to revert, which hides the unbounded window.
      assertFalse(searchbox.dropdownIsVisible);
      assertFalse(unbounded);
      assertEquals(1, handler.getCallCount('logEscapeAction'));
      assertEquals(
          OmniboxEscapeAction.kClosePopup,
          handler.getArgs('logEscapeAction')[0]);
    });

    test('EscapeKeyupDoesNotReplayKeydown', async () => {
      searchbox.dropdownIsVisible = true;
      await microtasksFinished();
      const keydowns: KeyboardEvent[] = [];
      wrapper.addEventListener('keydown', e => keydowns.push(e));

      // A canceled interactive dismissal followed by an Escape keyup doesn't
      // synthesize an Escape keydown.
      wrapper.dispatchEvent(new ToggleEvent(
          'beforetoggle',
          {oldState: 'open', newState: 'closed', cancelable: true}));
      searchbox.$.input.inputElement.dispatchEvent(new KeyboardEvent(
          'keyup', {key: 'Escape', bubbles: true, composed: true}));
      await microtasksFinished();

      assertEquals(0, keydowns.length);
      assertTrue(searchbox.dropdownIsVisible);
      assertTrue(unbounded);
    });

    test('ClipsSelectionListboxWhenUnboundedSupported', () => {
      assertTrue(searchbox.$.input.hasAttribute('clip-selection-listbox'));
      assertNotEquals(
          '-10000px',
          getComputedStyle(searchbox.$.input.$.selectionListbox).left);
    });

    test('ParamOffLeavesDropdownBounded', async () => {
      searchbox.remove();
      loadTimeData.overrideValues({useUnbounded: false});
      await createSearchbox();

      await assertDropdownStaysBounded();
    });

    test('MissingApiLeavesDropdownBounded', async () => {
      searchbox.remove();
      delete proto.showUnboundedElement;
      delete proto.hideUnboundedElement;
      await createSearchbox();

      await assertDropdownStaysBounded();
    });

    test('FocusRingIsInsetWhenUnboundedSupported', async () => {
      const splitShadows = (boxShadow: string) =>
          boxShadow.split(/,(?![^(]*\))/);

      searchbox.style.setProperty('--cr-focus-outline-color', 'rgb(0, 0, 255)');
      searchbox.dropdownIsVisible = false;
      searchbox.$.input.inputElement.focus();
      await microtasksFinished();

      const unboundedShadow = getComputedStyle(wrapper).boxShadow;
      const unboundedShadows = splitShadows(unboundedShadow);
      assertEquals(1, unboundedShadows.length, unboundedShadow);
      assertTrue(unboundedShadows[0]!.includes('inset'), unboundedShadow);
      assertTrue(unboundedShadows[0]!.includes('2px'), unboundedShadow);

      // Logical focus without DOM focus also uses the 2px inset ring.
      searchbox.$.input.inputElement.blur();
      searchbox.isLogicallyFocused_ = true;
      await microtasksFinished();
      const logicalShadow = getComputedStyle(wrapper).boxShadow;
      const logicalShadows = splitShadows(logicalShadow);
      assertEquals(1, logicalShadows.length, logicalShadow);
      assertTrue(logicalShadows[0]!.includes('inset'), logicalShadow);
      assertTrue(logicalShadows[0]!.includes('2px'), logicalShadow);
      searchbox.isLogicallyFocused_ = false;
      searchbox.$.input.inputElement.focus();
      await microtasksFinished();

      // Compose button focus must still clear the focus ring box-shadow.
      searchbox.$.composeButton.setAttribute('has-virtual-focus', '');
      await microtasksFinished();
      assertEquals('none', getComputedStyle(wrapper).boxShadow);
      searchbox.$.composeButton.removeAttribute('has-virtual-focus');
      await microtasksFinished();

      // Without unbounded support, the focus ring keeps its outset component.
      searchbox.remove();
      loadTimeData.overrideValues({useUnbounded: false});
      await createSearchbox();
      searchbox.style.setProperty('--cr-focus-outline-color', 'rgb(0, 0, 255)');
      searchbox.dropdownIsVisible = false;
      searchbox.$.input.inputElement.focus();
      await microtasksFinished();

      const boundedShadow = getComputedStyle(wrapper).boxShadow;
      const boundedShadows = splitShadows(boundedShadow);
      assertEquals(2, boundedShadows.length, boundedShadow);
      assertTrue(
          boundedShadows.some(s => !s.includes('inset')),
          `Expected outset shadow in: ${boundedShadow}`);
      assertTrue(
          boundedShadows.some(s => s.includes('inset')),
          `Expected inset shadow in: ${boundedShadow}`);
    });

    // The inset focus ring is hidden too while the zero-prefix suggestions
    // that focusing queried are pending.
    test('NoInsetFocusRingWhileZeroSuggestIsPending', async () => {
      searchbox.dropdownIsVisible = false;
      searchbox.isLogicallyFocused_ = true;
      searchbox.zpsPending_ = true;
      await microtasksFinished();
      const pendingShadow = getComputedStyle(wrapper).boxShadow;
      assertFalse(pendingShadow.includes('inset'), pendingShadow);

      searchbox.zpsPending_ = false;
      await microtasksFinished();
      const shadow = getComputedStyle(wrapper).boxShadow;
      assertTrue(shadow.includes('inset'), shadow);
    });
  });

  // Tests that the page records the latency journeys that end on the frames
  // showing the browser's state changes. These are the Full WebUI omnibox's
  // latency metrics.
  suite('LatencyJourneys', () => {
    const url = 'https://example.com/';
    const histogram = 'Omnibox.Latency.Test';
    // The trace mark of a journey dropped because the input stopped being
    // ready before its frame.
    const notReadyMark =
        'LatencyJourneyRecorder::reportWhenPresented_:NotReady';
    let originalRequestPresentationTime: typeof chrome.requestPresentationTime;
    // Fake `chrome.requestPresentationTime()`: counts the calls, and settles
    // their promises on `resolvePresentationTime()`, unless `noFramePending`
    // is set, in which case it resolves null right away.
    let presentationTimeRequests: number;
    let presentationTimeResolvers: Array<(time: bigint|null) => void>;
    let noFramePending: boolean;
    // Fake `document.hasFocus()`, which is only true while the page is active
    // too. The browser gives the popup's document focus in a later task than
    // the state, and can change whether the page is active without an event.
    let documentHasFocus: boolean;
    // Fake `chrome.timeTicks.nowInMicroseconds()`.
    let nowInMicroseconds: bigint;
    let originalNowInMicroseconds: typeof chrome.timeTicks.nowInMicroseconds;
    // Fake `chrome.histograms.recordEnumerationValue()`: keeps the samples.
    let enumerationSamples: Array<[string, number]>;
    let originalRecordEnumerationValue:
        typeof chrome.histograms.recordEnumerationValue;

    // Records the spans that the page reports.
    class TestMetricsReporter extends MockedMetricsReporter {
      spans: Array<[string, bigint, bigint]> = [];

      override umaReportLongTimeSpan(name: string, start: bigint, end: bigint) {
        this.spans.push([name, start, end]);
      }
    }
    let metricsReporter: TestMetricsReporter;
    let originalMetricsReporter: MetricsReporter;

    function createLatencyJourney(startTime: bigint) {
      return {histogramName: histogram, startTime: {internalValue: startTime}};
    }

    function resolvePresentationTime(time: bigint|null) {
      const resolvers = presentationTimeResolvers;
      presentationTimeResolvers = [];
      resolvers.forEach(resolve => resolve(time));
    }

    function resolveNextPresentationTime(time: bigint|null) {
      const resolve = presentationTimeResolvers.shift();
      assertTrue(resolve !== undefined);
      resolve(time);
    }

    function setVisibilityState(state: DocumentVisibilityState) {
      Object.defineProperty(
          document, 'visibilityState', {value: state, configurable: true});
      document.dispatchEvent(new Event('visibilitychange'));
    }

    // Gives the popup's document focus, as the browser does: activates the
    // page and fires `focus`.
    function focusDocument() {
      documentHasFocus = true;
      window.dispatchEvent(new Event('focus'));
    }

    // Takes the popup's document focus away, as when another window is
    // activated.
    function blurDocument() {
      documentHasFocus = false;
      window.dispatchEvent(new Event('blur'));
    }

    // Activates or deactivates the popup's page while its document keeps
    // focus, as when the browser's activation reaches the page apart from its
    // focus. Blink fires no event for it, but `document.hasFocus()` changes.
    function setPageActive(active: boolean) {
      documentHasFocus = active;
    }

    // Returns the latencies of the spans reported for `histogram`.
    function getRecordedLatencies(): bigint[] {
      return metricsReporter.spans
          .filter(span => span[0] !== `${histogram}.WaitForReady`)
          .map(span => {
            assertEquals(histogram, span[0]);
            return span[2] - span[1];
          });
    }

    // Returns how long the journeys waited for the document to be visible and
    // have focus, in microseconds.
    function getRecordedWaits(): bigint[] {
      return metricsReporter.spans
          .filter(span => span[0] === `${histogram}.WaitForReady`)
          .map(span => span[2] - span[1]);
    }

    // Returns how the journeys ended.
    function getRecordedOutcomes(): number[] {
      return enumerationSamples
          .filter(([name]) => name === `${histogram}.Outcome`)
          .map(([, sample]) => sample);
    }

    // Returns how many journeys the page dropped because the input stopped
    // being ready before their frame.
    function countNotReadyDrops(): number {
      return performance.getEntriesByName(notReadyMark).length;
    }

    setup(() => {
      presentationTimeRequests = 0;
      presentationTimeResolvers = [];
      noFramePending = false;
      Object.defineProperty(
          document, 'hasFocus',
          {value: () => documentHasFocus, configurable: true});
      // The searchbox was created before this fake. Give its document focus,
      // so that each test starts with a document that is visible and has
      // focus.
      focusDocument();
      nowInMicroseconds = 0n;
      originalNowInMicroseconds = chrome.timeTicks.nowInMicroseconds;
      Object.assign(
          chrome.timeTicks, {nowInMicroseconds: () => nowInMicroseconds});
      enumerationSamples = [];
      originalRecordEnumerationValue = chrome.histograms.recordEnumerationValue;
      Object.assign(chrome.histograms, {
        recordEnumerationValue: (name: string, sample: number) => {
          enumerationSamples.push([name, sample]);
        },
      });
      originalRequestPresentationTime = chrome.requestPresentationTime;
      Object.assign(chrome, {
        requestPresentationTime: () => {
          presentationTimeRequests++;
          if (noFramePending) {
            return Promise.resolve(null);
          }
          return new Promise<bigint|null>(
              resolve => presentationTimeResolvers.push(resolve));
        },
      });
      // `MetricsReporterImpl` comes from omnibox_popup_full.js, since with
      // `optimize_webui` the page bundles its own copy of it.
      originalMetricsReporter = MetricsReporterImpl.getInstance();
      metricsReporter = new TestMetricsReporter();
      MetricsReporterImpl.setInstanceForTest(metricsReporter);
      performance.clearMarks(notReadyMark);
      handler.reset();
    });

    teardown(() => {
      Object.assign(
          chrome, {requestPresentationTime: originalRequestPresentationTime});
      Object.defineProperty(
          document, 'visibilityState', {value: 'visible', configurable: true});
      Reflect.deleteProperty(document, 'hasFocus');
      Object.assign(
          chrome.timeTicks, {nowInMicroseconds: originalNowInMicroseconds});
      Object.assign(
          chrome.histograms,
          {recordEnumerationValue: originalRecordEnumerationValue});
      MetricsReporterImpl.setInstanceForTest(originalMetricsReporter);
    });

    test('RecordsLatencyWhenFramePresented', async () => {
      // Arrange: nothing beyond `setup()`.

      // Act: focus the input with all its text selected, then present the
      // frame.
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        text: url,
        selection: {start: 0, end: url.length},
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();
      resolvePresentationTime(1234n);
      await microtasksFinished();

      // Assert.
      assertEquals(searchbox.$.input, searchbox.shadowRoot.activeElement);
      assertEquals(1, presentationTimeRequests);
      assertDeepEquals([234n], getRecordedLatencies());
      assertDeepEquals([LatencyJourneyOutcome.RECORDED], getRecordedOutcomes());
      assertDeepEquals([0n], getRecordedWaits());
    });

    test('DoesNotRecordStateWithoutJourney', async () => {
      // Arrange: nothing beyond `setup()`.

      // Act.
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        text: url,
        selection: {start: 0, end: url.length},
        isFocused: true,
      }));
      await microtasksFinished();
      resolvePresentationTime(1234n);
      await microtasksFinished();

      // Assert: the state focuses the input while the document is visible and
      // has focus, so the page only asks for the ready frame, which no journey
      // ends with.
      assertEquals(1, presentationTimeRequests);
      assertDeepEquals([], getRecordedLatencies());
    });

    test('DoesNotRecordWhenFrameNotPresented', async () => {
      // Arrange: nothing beyond `setup()`.

      // Act: the compositor doesn't present the frame.
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        text: url,
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();
      resolvePresentationTime(null);
      await microtasksFinished();

      // Assert.
      assertDeepEquals([], getRecordedLatencies());
      assertDeepEquals(
          [LatencyJourneyOutcome.FRAME_NOT_PRESENTED], getRecordedOutcomes());
    });

    test('CountsStateThatRequestedNoFrame', async () => {
      // Arrange: no main frame is pending when the state's task ends.
      noFramePending = true;

      // Act: the state arrives with a journey, and `requestPresentationTime()`
      // resolves null right away.
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        text: url,
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();

      // Assert.
      assertEquals(1, presentationTimeRequests);
      assertDeepEquals([], getRecordedLatencies());
      assertDeepEquals(
          [LatencyJourneyOutcome.NO_FRAME_REQUESTED], getRecordedOutcomes());
    });

    test('CountsFrameNotPresentedWhenReadyFrameRequestedNoFrame', async () => {
      // Arrange: the ready frame's task requested no frame, then a later state
      // requests a frame.
      noFramePending = true;
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: url,
        isFocused: true,
      }));
      await microtasksFinished();
      noFramePending = false;

      // Act: a state of the same tab arrives with a journey, and the compositor
      // doesn't present its frame.
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: 'https://other.example/',
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();
      resolvePresentationTime(null);
      await microtasksFinished();

      // Assert: the journey's own frame wasn't presented, so that outcome wins
      // over the ready frame's no-frame result.
      assertDeepEquals([], getRecordedLatencies());
      assertDeepEquals(
          [LatencyJourneyOutcome.FRAME_NOT_PRESENTED], getRecordedOutcomes());
    });

    test('DoesNotRecordFrameFromBeforeStart', async () => {
      // Arrange: nothing beyond `setup()`.

      // Act: the frame's presentation time comes before the journey's start,
      // which only happens if the processes' clocks disagree.
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        text: url,
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();
      resolvePresentationTime(999n);
      await microtasksFinished();

      // Assert: counted, rather than dropped silently by `MetricsReporter`.
      assertDeepEquals([], getRecordedLatencies());
      assertDeepEquals(
          [LatencyJourneyOutcome.ENDED_BEFORE_START], getRecordedOutcomes());
    });

    test('DefersJourneyUntilVisible', async () => {
      // Arrange: the popup's document is still hidden, e.g. because the state
      // arrived before the visibility change.
      setVisibilityState('hidden');

      // Act: the state arrives while hidden.
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        text: '',
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();

      // Assert: nothing is observed while hidden, since a hidden document's
      // frames aren't presented.
      assertEquals(0, presentationTimeRequests);
      assertDeepEquals([], getRecordedLatencies());

      // Act: the document becomes visible, which focuses the input.
      setVisibilityState('visible');
      await microtasksFinished();
      resolvePresentationTime(8000n);
      await microtasksFinished();

      // Assert: the journey ends with the first frame of the show.
      assertEquals(searchbox.$.input, searchbox.shadowRoot.activeElement);
      assertEquals(1, presentationTimeRequests);
      assertDeepEquals([7000n], getRecordedLatencies());
    });

    test('WaitsForDocumentFocus', async () => {
      // Arrange: the popup's document is visible but doesn't have focus yet.
      blurDocument();

      // Act: the state arrives before the document has focus.
      nowInMicroseconds = 10000n;
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        text: url,
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();

      // Assert: nothing is observed yet, since Blink only paints the caret
      // once the document has focus.
      assertEquals(0, presentationTimeRequests);

      // Act: the document gets focus 25 ms later.
      nowInMicroseconds = 35000n;
      focusDocument();
      await microtasksFinished();
      resolvePresentationTime(4000n);
      await microtasksFinished();

      // Assert: the journey ends with the first frame after the focus, and its
      // wait for the focus is recorded.
      assertEquals(1, presentationTimeRequests);
      assertDeepEquals([3000n], getRecordedLatencies());
      assertDeepEquals([25000n], getRecordedWaits());
      assertDeepEquals([LatencyJourneyOutcome.RECORDED], getRecordedOutcomes());
    });

    test('WaitsForDocumentFocusAfterShow', async () => {
      // Arrange: a journey waits while the popup's document is hidden and
      // doesn't have focus.
      setVisibilityState('hidden');
      blurDocument();
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        text: '',
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();

      // Act: the document becomes visible, which focuses the input, before it
      // has focus.
      setVisibilityState('visible');
      await microtasksFinished();

      // Assert: the journey still waits.
      assertEquals(searchbox.$.input, searchbox.shadowRoot.activeElement);
      assertEquals(0, presentationTimeRequests);

      // Act: the document gets focus.
      focusDocument();
      await microtasksFinished();
      resolvePresentationTime(6000n);
      await microtasksFinished();

      // Assert: the journey ends with the first frame after the focus.
      assertEquals(1, presentationTimeRequests);
      assertDeepEquals([5000n], getRecordedLatencies());
    });

    test('DoesNotWaitForPageActivation', async () => {
      // Arrange: the document has focus, but the page isn't active, as when the
      // browser's activation reaches the page apart from its focus around a
      // quick blur and refocus.
      setPageActive(false);

      // Act: the state arrives with a journey, then the page becomes active
      // without a `focus` event, and the frame is presented.
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: url,
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();
      setPageActive(true);
      await microtasksFinished();
      resolvePresentationTime(4000n);
      await microtasksFinished();

      // Assert: the journey ends with its state's frame, rather than waiting
      // for a `focus` event that never comes.
      assertEquals(1, presentationTimeRequests);
      assertDeepEquals([3000n], getRecordedLatencies());
      assertDeepEquals([LatencyJourneyOutcome.RECORDED], getRecordedOutcomes());
      assertDeepEquals([0n], getRecordedWaits());
    });

    test('DoesNotWaitForPageActivationAfterShow', async () => {
      // Arrange: a journey waits while the document is hidden. The document
      // has focus, but the page isn't active.
      setVisibilityState('hidden');
      setPageActive(false);
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: url,
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();

      // Act: the document becomes visible, which focuses the input, then the
      // page becomes active without a `focus` event.
      setVisibilityState('visible');
      setPageActive(true);
      await microtasksFinished();
      resolvePresentationTime(8000n);
      await microtasksFinished();

      // Assert: the journey ends with the first frame of the show.
      assertEquals(1, presentationTimeRequests);
      assertDeepEquals([7000n], getRecordedLatencies());
      assertDeepEquals([LatencyJourneyOutcome.RECORDED], getRecordedOutcomes());
      assertDeepEquals([0n], getRecordedWaits());
    });

    test('EndsJourneyOnFocusFrameWhenSameStateArrivesAfterShow', async () => {
      // Arrange: the browser sends the focused state before it opens the
      // popup, as when the page first requests its state, and the popup is
      // shown before its document has focus.
      setVisibilityState('hidden');
      blurDocument();
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: url,
        isFocused: true,
      }));
      await microtasksFinished();
      setVisibilityState('visible');
      await microtasksFinished();

      // Act: opening the popup sends the same state with a journey, which
      // changes nothing visible, then the document gets focus.
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: url,
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();
      const requestsBeforeFocus = presentationTimeRequests;
      focusDocument();
      await microtasksFinished();
      resolvePresentationTime(7000n);
      await microtasksFinished();

      // Assert: the journey ends with the frame after the focus, which paints
      // the caret, rather than with a frame of the unchanged state.
      assertEquals(0, requestsBeforeFocus);
      assertEquals(1, presentationTimeRequests);
      assertDeepEquals([6000n], getRecordedLatencies());
    });

    test('DropsWaitingJourneyWhenBlurredBeforeFocus', async () => {
      // Arrange: a journey waits for the popup's document to get focus.
      blurDocument();
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        text: url,
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();

      // Act: the browser blurs the input before the document gets focus, as
      // when the window is deactivated.
      callbackRouter.setFocus(
          false, /*queryZps=*/ false, /*selectAll=*/ false,
          /*showFullUrl=*/ false);
      await microtasksFinished();
      focusDocument();
      await microtasksFinished();

      // Assert: the journey doesn't end with the frame after the focus, which
      // doesn't show the input focused.
      assertEquals(0, presentationTimeRequests);
      assertDeepEquals([], getRecordedLatencies());
      assertDeepEquals(
          [LatencyJourneyOutcome.FOCUS_WITHDRAWN], getRecordedOutcomes());
      assertDeepEquals([], getRecordedWaits());
    });

    test('KeepsWaitingJourneyWhenHiddenWithoutFocus', async () => {
      // Arrange: a journey waits while the popup's document is visible but
      // doesn't have focus.
      blurDocument();
      nowInMicroseconds = 10000n;
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: url,
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();

      // Act: a transient hide arrives over another channel before the document
      // gets focus (as on macOS while the popup widget is shown), then the
      // document becomes visible and focused, and the next frame is presented.
      setVisibilityState('hidden');
      await microtasksFinished();
      nowInMicroseconds = 25000n;
      setVisibilityState('visible');
      focusDocument();
      await microtasksFinished();
      resolvePresentationTime(9000n);
      await microtasksFinished();

      // Assert: the transient hide didn't drop the waiting journey, so it ends
      // with the first frame after the document is visible and has focus.
      assertEquals(1, presentationTimeRequests);
      assertDeepEquals([8000n], getRecordedLatencies());
      assertDeepEquals([LatencyJourneyOutcome.RECORDED], getRecordedOutcomes());
      assertDeepEquals([15000n], getRecordedWaits());
    });

    test('EndsJourneyOnReadyFrameWhenFocusComesBeforeSameState', async () => {
      // Arrange: the browser sends the focused state before it opens the
      // popup. Then the popup's document becomes visible and gets focus before
      // the same state arrives with the journey, since focus comes over
      // another channel. The frame after the focus paints the caret.
      setVisibilityState('hidden');
      blurDocument();
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: url,
        isFocused: true,
      }));
      await microtasksFinished();
      setVisibilityState('visible');
      focusDocument();
      await microtasksFinished();
      resolvePresentationTime(6000n);
      await microtasksFinished();

      // Act: the same state arrives with the journey, and draws no frame.
      noFramePending = true;
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: url,
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();

      // Assert: the journey ends with the frame that painted the caret.
      assertDeepEquals([5000n], getRecordedLatencies());
      assertDeepEquals(
          [LatencyJourneyOutcome.RECORDED_WITH_READY_FRAME],
          getRecordedOutcomes());
      assertDeepEquals([0n], getRecordedWaits());
    });

    test('EndsJourneyOnReadyFrameWhenFocusComesBeforeFirstState', async () => {
      // Arrange: the popup's document gets focus before the first focused
      // state arrives, since focus comes over another channel. That state has
      // no journey, and its frame paints the caret.
      focusDocument();
      await microtasksFinished();
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: url,
        isFocused: true,
      }));
      await microtasksFinished();
      resolvePresentationTime(6000n);
      await microtasksFinished();

      // Act: the same state arrives with the journey, and draws no frame.
      noFramePending = true;
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: url,
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();

      // Assert: the journey ends with the frame of the first state, which
      // painted the caret.
      assertDeepEquals([5000n], getRecordedLatencies());
      assertDeepEquals(
          [LatencyJourneyOutcome.RECORDED_WITH_READY_FRAME],
          getRecordedOutcomes());
      assertDeepEquals([0n], getRecordedWaits());
    });

    test('DoesNotReuseReadyFrameOfAnotherTab', async () => {
      // Arrange: the document gets focus while it shows tab 1's focused input.
      blurDocument();
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: url,
        isFocused: true,
      }));
      await microtasksFinished();
      focusDocument();
      await microtasksFinished();
      resolvePresentationTime(6000n);
      await microtasksFinished();

      // Act: tab 2's state arrives with a journey, and its frame isn't
      // presented.
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 2,
        text: 'https://other.example/',
        isFocused: true,
        isTabSwitch: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();
      resolvePresentationTime(null);
      await microtasksFinished();

      // Assert: the journey doesn't end with the frame that showed tab 1.
      assertDeepEquals([], getRecordedLatencies());
      assertDeepEquals(
          [LatencyJourneyOutcome.FRAME_NOT_PRESENTED], getRecordedOutcomes());
    });

    test('DoesNotReuseReadyFrameAfterBlur', async () => {
      // Arrange: the document gets focus while it shows the focused input,
      // then loses it and gets it back.
      blurDocument();
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: url,
        isFocused: true,
      }));
      await microtasksFinished();
      focusDocument();
      await microtasksFinished();
      resolvePresentationTime(6000n);
      await microtasksFinished();
      blurDocument();
      focusDocument();
      await microtasksFinished();
      resolvePresentationTime(8000n);
      await microtasksFinished();

      // Act: the same state arrives with a journey, and draws no frame.
      noFramePending = true;
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: url,
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();

      // Assert: the journey ends with the frame after the focus came back,
      // not with the one before the blur.
      assertDeepEquals([7000n], getRecordedLatencies());
      assertDeepEquals(
          [LatencyJourneyOutcome.RECORDED_WITH_READY_FRAME],
          getRecordedOutcomes());
    });

    test('DoesNotReuseReadyFrameAfterHide', async () => {
      // Arrange: the document gets focus while it shows the focused input,
      // then is hidden and shown again.
      blurDocument();
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: url,
        isFocused: true,
      }));
      await microtasksFinished();
      focusDocument();
      await microtasksFinished();
      resolvePresentationTime(6000n);
      await microtasksFinished();
      setVisibilityState('hidden');
      setVisibilityState('visible');
      await microtasksFinished();
      resolvePresentationTime(8000n);
      await microtasksFinished();

      // Act: the same state arrives with a journey, and draws no frame.
      noFramePending = true;
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: url,
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();

      // Assert: the journey ends with the frame after the show, not with the
      // one before the hide.
      assertDeepEquals([7000n], getRecordedLatencies());
      assertDeepEquals(
          [LatencyJourneyOutcome.RECORDED_WITH_READY_FRAME],
          getRecordedOutcomes());
    });

    test('EndsJourneyOnNextShowWhenHiddenBeforeItsFrame', async () => {
      // Arrange: the document gets focus while it shows tab 1's focused input,
      // and the frame after the focus paints the caret.
      blurDocument();
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: url,
        isFocused: true,
      }));
      await microtasksFinished();
      focusDocument();
      await microtasksFinished();
      resolvePresentationTime(6000n);
      await microtasksFinished();

      // Act: a changed state of the same tab arrives with a journey, then the
      // popup is hidden before that state's frame, and shown again. A hidden
      // page's request stays queued, so the show observes a new frame.
      nowInMicroseconds = 10000n;
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: 'https://other.example/',
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();
      setVisibilityState('hidden');
      await microtasksFinished();
      const requestsBeforeShow = presentationTimeRequests;
      nowInMicroseconds = 25000n;
      setVisibilityState('visible');
      await microtasksFinished();
      resolveNextPresentationTime(5000n);
      await microtasksFinished();
      resolveNextPresentationTime(9000n);
      await microtasksFinished();

      // Assert: the hide didn't drop the journey. Its stale queued frame is
      // ignored, and it ends with the first frame of the show.
      assertEquals(0, countNotReadyDrops());
      assertEquals(requestsBeforeShow + 1, presentationTimeRequests);
      assertDeepEquals([8000n], getRecordedLatencies());
      assertDeepEquals([LatencyJourneyOutcome.RECORDED], getRecordedOutcomes());
      assertDeepEquals([15000n], getRecordedWaits());
    });

    test('EndsJourneyAfterRefocusWhenBlurredBeforeItsFrame', async () => {
      // Arrange: the document gets focus while it shows tab 1's focused input,
      // and the frame after the focus paints the caret.
      blurDocument();
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: url,
        isFocused: true,
      }));
      await microtasksFinished();
      focusDocument();
      await microtasksFinished();
      resolvePresentationTime(6000n);
      await microtasksFinished();

      // Act: a changed state of the same tab arrives with a journey, then the
      // document loses focus before that state's frame. A frame presented while
      // blurred has no caret and must be ignored. Then the document gets focus
      // back and presents a frame.
      nowInMicroseconds = 10000n;
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: 'https://other.example/',
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();
      blurDocument();
      await microtasksFinished();
      resolvePresentationTime(5000n);
      await microtasksFinished();
      assertDeepEquals([], getRecordedLatencies());
      assertDeepEquals([], getRecordedOutcomes());
      assertDeepEquals([], getRecordedWaits());
      nowInMicroseconds = 30000n;
      focusDocument();
      await microtasksFinished();
      resolvePresentationTime(9000n);
      await microtasksFinished();

      // Assert: the blur didn't drop the journey. It went back to waiting, and
      // ends with the first frame after the focus came back.
      assertEquals(0, countNotReadyDrops());
      assertDeepEquals([8000n], getRecordedLatencies());
      assertDeepEquals([LatencyJourneyOutcome.RECORDED], getRecordedOutcomes());
      assertDeepEquals([20000n], getRecordedWaits());
    });

    test('DropsJourneyWhenInputBlurredBeforeItsFrame', async () => {
      // Arrange: nothing beyond `setup()`.

      // Act: the first focused state arrives with a journey, then the browser
      // blurs the input before that state's frame.
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: url,
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();
      callbackRouter.setFocus(
          false, /*queryZps=*/ false, /*selectAll=*/ false,
          /*showFullUrl=*/ false);
      await microtasksFinished();
      resolvePresentationTime(6000n);
      await microtasksFinished();

      // Assert: the frame no longer shows the input focused.
      assertEquals(1, countNotReadyDrops());
      assertDeepEquals([], getRecordedLatencies());
      assertDeepEquals(
          [LatencyJourneyOutcome.FOCUS_WITHDRAWN], getRecordedOutcomes());
    });

    test('DropsJourneyWhenAnotherTabsStateArrivesBeforeItsFrame', async () => {
      // Arrange: nothing beyond `setup()`.

      // Act: tab 1's focused state arrives with a journey, then tab 2's focused
      // state, e.g. for a new NTP, arrives before the first state's frame.
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: url,
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 2,
        text: 'https://other.example/',
        isFocused: true,
      }));
      await microtasksFinished();
      resolvePresentationTime(6000n);
      await microtasksFinished();

      // Assert: the frame shows tab 2.
      assertEquals(1, countNotReadyDrops());
      assertDeepEquals([], getRecordedLatencies());
      assertDeepEquals(
          [LatencyJourneyOutcome.ANOTHER_TAB], getRecordedOutcomes());
    });

    test('KeepsJourneyWhenSameTabStateChangesBeforeItsFrame', async () => {
      // Arrange: nothing beyond `setup()`.

      // Act: tab 1's focused state arrives with a journey, then a state of the
      // same tab with another selection arrives before the first state's
      // frame.
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: url,
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: url,
        selection: {start: 0, end: url.length},
        isFocused: true,
      }));
      await microtasksFinished();
      resolvePresentationTime(6000n);
      await microtasksFinished();

      // Assert: the input is still ready, so the frame ends the journey.
      assertDeepEquals([5000n], getRecordedLatencies());
      assertDeepEquals([LatencyJourneyOutcome.RECORDED], getRecordedOutcomes());
    });

    test('EndsLaterJourneyOnEarlierJourneysFrame', async () => {
      // Arrange: the first focused state arrives with a journey, and its frame
      // paints the caret. Then the same state arrives without a journey.
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: url,
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();
      resolvePresentationTime(6000n);
      await microtasksFinished();
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: url,
        isFocused: true,
      }));
      await microtasksFinished();
      const requestsBeforeSecondJourney = presentationTimeRequests;

      // Act: the same state arrives with another journey, and draws no frame.
      noFramePending = true;
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: url,
        isFocused: true,
        latencyJourney: createLatencyJourney(2000n),
      }));
      await microtasksFinished();

      // Assert: the first journey's frame became the ready frame, so the state
      // without a journey didn't observe another frame, and the second journey
      // ends with it.
      assertEquals(0, countNotReadyDrops());
      assertEquals(1, requestsBeforeSecondJourney);
      assertDeepEquals([5000n, 4000n], getRecordedLatencies());
      assertDeepEquals(
          [
            LatencyJourneyOutcome.RECORDED,
            LatencyJourneyOutcome.RECORDED_WITH_READY_FRAME,
          ],
          getRecordedOutcomes());
    });

    test('DoesNotReuseReadyFrameAcrossTabSwitchWithUnknownTab', async () => {
      // Arrange: the document gets focus while it shows the focused input of a
      // tab that the browser doesn't know (ID 0). Then a tab switch shows
      // another unknown tab, with the same ID, and its frame paints the caret.
      blurDocument();
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 0,
        text: url,
        isFocused: true,
      }));
      await microtasksFinished();
      focusDocument();
      await microtasksFinished();
      resolvePresentationTime(6000n);
      await microtasksFinished();
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 0,
        text: 'https://other.example/',
        isFocused: true,
        isTabSwitch: true,
      }));
      await microtasksFinished();
      resolvePresentationTime(8000n);
      await microtasksFinished();

      // Act: the same state arrives with a journey, and draws no frame.
      noFramePending = true;
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 0,
        text: 'https://other.example/',
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();

      // Assert: the journey ends with the frame after the tab switch, not with
      // the one that showed the other tab.
      assertDeepEquals([7000n], getRecordedLatencies());
      assertDeepEquals(
          [LatencyJourneyOutcome.RECORDED_WITH_READY_FRAME],
          getRecordedOutcomes());
    });

    test('EndsWaitingJourneyOnNextShowWhenHiddenBeforeItsFrame', async () => {
      // Arrange: a focused state arrives with a journey before the document
      // has focus, as at startup, so the journey waits.
      blurDocument();
      nowInMicroseconds = 10000n;
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: url,
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();

      // Act: the document gets focus, which reports the journey with the next
      // frame, then the popup is hidden before that frame, and shown again.
      nowInMicroseconds = 15000n;
      focusDocument();
      await microtasksFinished();
      nowInMicroseconds = 20000n;
      setVisibilityState('hidden');
      await microtasksFinished();
      nowInMicroseconds = 35000n;
      setVisibilityState('visible');
      await microtasksFinished();
      resolveNextPresentationTime(5000n);
      await microtasksFinished();
      resolveNextPresentationTime(9000n);
      await microtasksFinished();

      // Assert: the hide didn't drop the journey. The show observed a new
      // ready frame, the stale queued frame is ignored, and the journey ends
      // with the new frame and a single wait sample.
      assertEquals(0, countNotReadyDrops());
      assertEquals(2, presentationTimeRequests);
      assertDeepEquals([8000n], getRecordedLatencies());
      assertDeepEquals([LatencyJourneyOutcome.RECORDED], getRecordedOutcomes());
      assertDeepEquals([25000n], getRecordedWaits());
    });

    test('DropsJourneyWhenInputBlurredWhileHiddenBeforeItsFrame', async () => {
      // Arrange: the first focused state arrives with a journey, and the popup
      // is hidden before that state's frame, so the journey waits again.
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: url,
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();
      setVisibilityState('hidden');
      await microtasksFinished();

      // Act: the browser blurs the input while the popup is hidden, as when it
      // closes the popup. Then the popup is shown again and presents a frame.
      callbackRouter.setFocus(
          false, /*queryZps=*/ false, /*selectAll=*/ false,
          /*showFullUrl=*/ false);
      await microtasksFinished();
      setVisibilityState('visible');
      await microtasksFinished();
      resolvePresentationTime(9000n);
      await microtasksFinished();

      // Assert: the journey doesn't end with a frame of the next show, and
      // dropping while hidden doesn't mark it as dropped while observing.
      assertEquals(0, countNotReadyDrops());
      assertDeepEquals([], getRecordedLatencies());
      assertDeepEquals(
          [LatencyJourneyOutcome.FOCUS_WITHDRAWN], getRecordedOutcomes());
      assertDeepEquals([], getRecordedWaits());
    });

    test('DropsJourneyWhenUserInputStartsBeforeItsFrame', async () => {
      // Arrange: a focused state arrives with a journey while visible and
      // focused.
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: url,
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();

      // Act: the user starts typing on the same tab before the frame is
      // presented.
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: 'a',
        selection: {start: 1, end: 1},
        userInputInProgress: true,
        isFocused: true,
      }));
      await microtasksFinished();
      resolvePresentationTime(6000n);
      await microtasksFinished();

      // Assert: the frame shows the edit, so the journey is dropped.
      assertEquals(1, countNotReadyDrops());
      assertDeepEquals([], getRecordedLatencies());
      assertDeepEquals(
          [LatencyJourneyOutcome.USER_INPUT_STARTED], getRecordedOutcomes());
      assertDeepEquals([], getRecordedWaits());
    });

    test('RecordsOnlyNewerJourneyWhenReplacedBeforeItsFrame', async () => {
      // Arrange: a focused state arrives with a journey while visible and
      // focused.
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: url,
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();

      // Act: a newer journey arrives for the same tab before the first frame is
      // presented.
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: 'https://other.example/',
        isFocused: true,
        latencyJourney: createLatencyJourney(2000n),
      }));
      await microtasksFinished();
      resolvePresentationTime(6000n);
      await microtasksFinished();

      // Assert: the first journey is dropped and only the newer one records.
      assertEquals(1, countNotReadyDrops());
      assertDeepEquals([4000n], getRecordedLatencies());
      assertDeepEquals(
          [
            LatencyJourneyOutcome.REPLACED_BY_NEWER_JOURNEY,
            LatencyJourneyOutcome.RECORDED,
          ],
          getRecordedOutcomes());
      assertDeepEquals([0n], getRecordedWaits());
    });

    test(
        'EndsJourneyWhenHiddenAndShownSynchronouslyBeforeItsFrame',
        async () => {
          // Arrange: a focused state arrives with a journey while visible and
          // focused.
          nowInMicroseconds = 10000n;
          callbackRouter.setInputState(createDefaultOmniboxInputState({
            tabId: 1,
            text: url,
            isFocused: true,
            latencyJourney: createLatencyJourney(1000n),
          }));
          await microtasksFinished();

          // Act: the popup is hidden and shown again in the same task before
          // its first frame resolves, then the stale and new frames settle.
          nowInMicroseconds = 15000n;
          setVisibilityState('hidden');
          setVisibilityState('visible');
          await microtasksFinished();
          resolveNextPresentationTime(5000n);
          await microtasksFinished();
          resolveNextPresentationTime(9000n);
          await microtasksFinished();

          // Assert: the journey waits across the synchronous hide/show and ends
          // with the new frame.
          assertEquals(0, countNotReadyDrops());
          assertEquals(2, presentationTimeRequests);
          assertDeepEquals([8000n], getRecordedLatencies());
          assertDeepEquals(
              [LatencyJourneyOutcome.RECORDED], getRecordedOutcomes());
          assertDeepEquals([5000n], getRecordedWaits());
        });

    test('DropsJourneyWhenRefinedTabChangesBeforeItsFrame', async () => {
      // Arrange: a focused state with an unknown tab ID (0) arrives with a
      // journey while visible and focused.
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 0,
        text: url,
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();

      // Act: a state refines the unknown tab ID to 1, then another tab's state
      // (without `isTabSwitch`) arrives before the frame is presented.
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: url,
        isFocused: true,
        isTabSwitch: false,
      }));
      await microtasksFinished();
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 2,
        text: 'https://other.example/',
        isFocused: true,
        isTabSwitch: false,
      }));
      await microtasksFinished();
      resolvePresentationTime(6000n);
      await microtasksFinished();

      // Assert: the refined tab ID (1) is enforced, so tab 2 drops the journey.
      assertEquals(1, countNotReadyDrops());
      assertDeepEquals([], getRecordedLatencies());
      assertDeepEquals(
          [LatencyJourneyOutcome.ANOTHER_TAB], getRecordedOutcomes());
      assertDeepEquals([], getRecordedWaits());
    });

    test('KeepsJourneyWhenUnknownTabRefinedBeforeItsFrame', async () => {
      // Arrange: a focused state with an unknown tab ID (0) arrives with a
      // journey while visible and focused.
      nowInMicroseconds = 10000n;
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 0,
        text: url,
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();

      // Act: a state refines the unknown tab ID to 1 without switching tabs or
      // requesting a new frame, then the original frame is presented.
      nowInMicroseconds = 15000n;
      noFramePending = true;
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: url,
        isFocused: true,
        isTabSwitch: false,
      }));
      await microtasksFinished();
      resolveNextPresentationTime(6000n);
      await microtasksFinished();

      // Assert: refining the tab ID in place keeps the in-flight caret frame
      // and records 0 wait.
      assertEquals(1, presentationTimeRequests);
      assertEquals(0, countNotReadyDrops());
      assertDeepEquals([5000n], getRecordedLatencies());
      assertDeepEquals([LatencyJourneyOutcome.RECORDED], getRecordedOutcomes());
      assertDeepEquals([0n], getRecordedWaits());
    });

    test('DoesNotReRecordFinishedJourneyAfterHideAndShow', async () => {
      // Arrange: a focused state arrives with a journey, and its frame is
      // presented.
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: url,
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();
      resolvePresentationTime(6000n);
      await microtasksFinished();

      // Act: the popup is later hidden and shown again, and a new frame is
      // presented.
      setVisibilityState('hidden');
      await microtasksFinished();
      setVisibilityState('visible');
      await microtasksFinished();
      resolvePresentationTime(9000n);
      await microtasksFinished();

      // Assert: the finished journey was cleared and isn't recorded again.
      assertEquals(0, countNotReadyDrops());
      assertDeepEquals([5000n], getRecordedLatencies());
      assertDeepEquals([LatencyJourneyOutcome.RECORDED], getRecordedOutcomes());
      assertDeepEquals([0n], getRecordedWaits());
    });

    test('RecordsSingleWaitForReadyAcrossHideAndBlur', async () => {
      // Arrange: a journey arrives while hidden and blurred, mirroring macOS
      // startup before the popup becomes visible and focused.
      setVisibilityState('hidden');
      blurDocument();
      nowInMicroseconds = 10000n;
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: url,
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();

      // Act: the popup becomes visible and focused, briefly hides and shows,
      // then blurs and refocuses before the final frame is presented.
      nowInMicroseconds = 17000n;
      setVisibilityState('visible');
      focusDocument();
      await microtasksFinished();
      nowInMicroseconds = 24000n;
      setVisibilityState('hidden');
      await microtasksFinished();
      nowInMicroseconds = 25000n;
      setVisibilityState('visible');
      await microtasksFinished();
      nowInMicroseconds = 180000n;
      blurDocument();
      await microtasksFinished();
      nowInMicroseconds = 210000n;
      focusDocument();
      await microtasksFinished();
      resolveNextPresentationTime(50000n);
      await microtasksFinished();
      resolveNextPresentationTime(100000n);
      await microtasksFinished();
      resolveNextPresentationTime(330000n);
      await microtasksFinished();

      // Assert: WaitForReady is recorded once, covering the bounces until the
      // final ready state.
      assertEquals(0, countNotReadyDrops());
      assertEquals(3, presentationTimeRequests);
      assertDeepEquals([329000n], getRecordedLatencies());
      assertDeepEquals([LatencyJourneyOutcome.RECORDED], getRecordedOutcomes());
      assertDeepEquals([200000n], getRecordedWaits());
    });

    test('DropsJourneyWhenKeywordModeEnteredBeforeItsFrame', async () => {
      // Arrange: the default search engine has a keyword.
      testProxy.page.setAvailableKeywordModels(
          [{
            type: KeywordType.kChip,
            keyword: 'google.com',
            displayText: 'Search Google',
            iconPath: '',
            placeholder: 'Search Google',
          }],
          'google.com');
      await microtasksFinished();

      // Act: the first focused state arrives with a journey, then the keyword
      // mode shortcut is used before that state's frame.
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        text: '',
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();
      callbackRouter.focusSearchWithDefaultSearchEngineKeywordMode();
      await microtasksFinished();
      resolvePresentationTime(6000n);
      await microtasksFinished();

      // Assert: the frame shows keyword mode, so the journey is dropped.
      assertEquals('google.com', searchbox.inputKeywordModel?.keyword);
      assertDeepEquals([], getRecordedLatencies());
      assertDeepEquals(
          [LatencyJourneyOutcome.KEYWORD_MODE_ENTERED], getRecordedOutcomes());
    });

    test('DropsJourneyWhenPopupClearedBeforeItsFrame', async () => {
      // Arrange: nothing beyond `setup()`.

      // Act: the first focused state arrives with a journey, then the popup is
      // cleared before that state's frame.
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: url,
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();
      await callbackRouter.clearPopup();
      resolvePresentationTime(6000n);
      await microtasksFinished();

      // Assert.
      assertDeepEquals([], getRecordedLatencies());
      assertDeepEquals(
          [LatencyJourneyOutcome.POPUP_CLEARED], getRecordedOutcomes());
    });

    test('DoesNotObserveFrameForUnfocusedJourney', async () => {
      // Act: a state whose input isn't focused arrives with a journey while the
      // document is visible and has focus, followed by a focused state of the
      // same tab without a journey.
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: url,
        isFocused: false,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();
      assertEquals(0, presentationTimeRequests);
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: url,
        isFocused: true,
      }));
      await microtasksFinished();
      resolvePresentationTime(6000n);
      await microtasksFinished();

      // Assert: an unfocused journey is dropped as FOCUS_WITHDRAWN rather than
      // observed or stored for a later focused state.
      assertEquals(1, presentationTimeRequests);
      assertEquals(0, countNotReadyDrops());
      assertDeepEquals([], getRecordedLatencies());
      assertDeepEquals(
          [LatencyJourneyOutcome.FOCUS_WITHDRAWN], getRecordedOutcomes());
      assertDeepEquals([], getRecordedWaits());
    });

    test(
        'DropsJourneyAsFocusWithdrawnWhenUnfocusedStateHasJourney',
        async () => {
          // Arrange: a focused state starts a pending journey while hidden.
          setVisibilityState('hidden');
          callbackRouter.setInputState(createDefaultOmniboxInputState({
            tabId: 1,
            text: url,
            isFocused: true,
            latencyJourney: createLatencyJourney(1000n),
          }));
          await microtasksFinished();

          // Act: an unfocused state carrying a journey arrives.
          callbackRouter.setInputState(createDefaultOmniboxInputState({
            tabId: 1,
            text: url,
            isFocused: false,
            latencyJourney: createLatencyJourney(2000n),
          }));
          await microtasksFinished();

          // Assert: the pending journey is dropped as FOCUS_WITHDRAWN (not
          // REPLACED_BY_NEWER_JOURNEY), and the incoming unfocused journey is
          // dropped as FOCUS_WITHDRAWN too.
          assertEquals(0, presentationTimeRequests);
          assertDeepEquals([], getRecordedLatencies());
          assertDeepEquals(
              [
                LatencyJourneyOutcome.FOCUS_WITHDRAWN,
                LatencyJourneyOutcome.FOCUS_WITHDRAWN,
              ],
              getRecordedOutcomes());
          assertDeepEquals([], getRecordedWaits());
        });

    test('IgnoresStaleReadyFrameFallbackAfterHideAndShow', async () => {
      // Arrange: the document gets focus while it shows tab 1's focused input,
      // and the ready frame hasn't been presented yet.
      blurDocument();
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: url,
        isFocused: true,
      }));
      await microtasksFinished();
      focusDocument();
      await microtasksFinished();

      // Act: the same state arrives with a journey and draws no frame, so the
      // journey falls back to waiting on the still-pending ready frame. Before
      // that frame resolves, the popup is hidden and shown again.
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: url,
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();
      assertEquals(2, presentationTimeResolvers.length);
      const stateResolver = presentationTimeResolvers.pop();
      assertTrue(stateResolver !== undefined);
      stateResolver(null);
      await microtasksFinished();
      setVisibilityState('hidden');
      setVisibilityState('visible');
      await microtasksFinished();
      resolveNextPresentationTime(5000n);
      await microtasksFinished();
      resolveNextPresentationTime(9000n);
      await microtasksFinished();

      // Assert: the stale ready-frame fallback is ignored and the journey ends
      // with the new show's frame.
      assertEquals(0, countNotReadyDrops());
      assertEquals(3, presentationTimeRequests);
      assertDeepEquals([8000n], getRecordedLatencies());
      assertDeepEquals([LatencyJourneyOutcome.RECORDED], getRecordedOutcomes());
      assertDeepEquals([0n], getRecordedWaits());
    });

    test(
        'DoesNotUseEarlierReadyFrameWhenStateRefinedBeforeItsFrame',
        async () => {
          // Arrange: the document gets focus while it shows tab 1's focused
          // input, and that ready frame is already presented.
          blurDocument();
          callbackRouter.setInputState(createDefaultOmniboxInputState({
            tabId: 1,
            text: url,
            isFocused: true,
          }));
          await microtasksFinished();
          focusDocument();
          await microtasksFinished();
          resolvePresentationTime(6000n);
          await microtasksFinished();

          // Act: a changed state of tab 1 arrives with a journey, requesting a
          // new frame. Before that frame is presented, another state of tab 1
          // refines its selection without a journey.
          callbackRouter.setInputState(createDefaultOmniboxInputState({
            tabId: 1,
            text: 'https://other.example/',
            isFocused: true,
            latencyJourney: createLatencyJourney(1000n),
          }));
          await microtasksFinished();
          callbackRouter.setInputState(createDefaultOmniboxInputState({
            tabId: 1,
            text: 'https://other.example/',
            selection: {start: 0, end: 5},
            isFocused: true,
          }));
          await microtasksFinished();
          resolvePresentationTime(9000n);
          await microtasksFinished();

          // Assert: the refinement doesn't re-observe the earlier ready frame,
          // so the journey ends with the changed state's frame.
          assertEquals(2, presentationTimeRequests);
          assertEquals(0, countNotReadyDrops());
          assertDeepEquals([8000n], getRecordedLatencies());
          assertDeepEquals(
              [LatencyJourneyOutcome.RECORDED], getRecordedOutcomes());
          assertDeepEquals([0n], getRecordedWaits());
        });

    test('RecordsOnlyNewerJourneyWhenStateReplacedWhileHidden', async () => {
      // Arrange: a journey is deferred while the document is hidden.
      setVisibilityState('hidden');
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: url,
        isFocused: true,
        isTabSwitch: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();

      // Act: a second state with a journey of its own arrives before the
      // document becomes visible, so the show doesn't show the first state.
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 2,
        text: 'https://other.example/',
        isFocused: true,
        isTabSwitch: true,
        latencyJourney: createLatencyJourney(2000n),
      }));
      await microtasksFinished();
      setVisibilityState('visible');
      await microtasksFinished();
      resolvePresentationTime(5000n);
      await microtasksFinished();

      // Assert.
      assertEquals(1, presentationTimeRequests);
      assertDeepEquals([3000n], getRecordedLatencies());
      assertDeepEquals(
          [
            LatencyJourneyOutcome.REPLACED_BY_NEWER_JOURNEY,
            LatencyJourneyOutcome.RECORDED,
          ],
          getRecordedOutcomes());
    });

    test('DropsDeferredJourneyWhenBlurredWhileHidden', async () => {
      // Arrange: a journey is deferred while the document is hidden.
      setVisibilityState('hidden');
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        text: url,
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();

      // Act: the browser blurs the input before the document becomes visible.
      callbackRouter.setFocus(
          false, /*queryZps=*/ false, /*selectAll=*/ false,
          /*showFullUrl=*/ false);
      await microtasksFinished();
      setVisibilityState('visible');
      await microtasksFinished();

      // Assert: the journey doesn't end with the first frame of the show, which
      // doesn't show the input focused, and dropping while hidden doesn't mark
      // it as dropped while observing.
      assertEquals(0, countNotReadyDrops());
      assertEquals(0, presentationTimeRequests);
      assertDeepEquals([], getRecordedLatencies());
      assertDeepEquals(
          [LatencyJourneyOutcome.FOCUS_WITHDRAWN], getRecordedOutcomes());
      assertDeepEquals([], getRecordedWaits());
    });

    test('DropsDeferredJourneyWhenUnfocusedStateArrives', async () => {
      // Arrange: a journey is deferred while the document is hidden.
      setVisibilityState('hidden');
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        text: url,
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();

      // Act: a state without a journey of its own, but with the input blurred,
      // arrives before the document becomes visible.
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        text: url,
        isFocused: false,
      }));
      await microtasksFinished();
      setVisibilityState('visible');
      await microtasksFinished();

      // Assert.
      assertEquals(0, presentationTimeRequests);
      assertDeepEquals([], getRecordedLatencies());
      assertDeepEquals(
          [LatencyJourneyOutcome.FOCUS_WITHDRAWN], getRecordedOutcomes());
    });

    test('ClearPopupDropsDeferredJourney', async () => {
      // Arrange: a journey is deferred while the document is hidden.
      setVisibilityState('hidden');
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        text: url,
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();

      // Act: the popup is cleared before it's shown, then shown again later.
      await callbackRouter.clearPopup();
      setVisibilityState('visible');
      await microtasksFinished();

      // Assert: the later show doesn't end the journey with a frame that
      // doesn't show its state.
      assertEquals(0, presentationTimeRequests);
      assertDeepEquals([], getRecordedLatencies());
      assertDeepEquals(
          [LatencyJourneyOutcome.POPUP_CLEARED], getRecordedOutcomes());
    });

    test('KeepsDeferredJourneyWhenFocusRefinedWhileHidden', async () => {
      // Arrange: a new NTP tab's state arrives while the document is hidden.
      setVisibilityState('hidden');
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        text: '',
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();

      // Act: the focus restored on the window's activation, without a journey
      // of its own, arrives before the document becomes visible.
      callbackRouter.setFocus(
          true, /*queryZps=*/ false, /*selectAll=*/ true,
          /*showFullUrl=*/ false);
      await microtasksFinished();
      setVisibilityState('visible');
      await microtasksFinished();
      resolvePresentationTime(9000n);
      await microtasksFinished();

      // Assert: the show still shows the new tab's focused input.
      assertEquals(searchbox.$.input, searchbox.shadowRoot.activeElement);
      assertDeepEquals([8000n], getRecordedLatencies());
    });

    test('KeepsDeferredJourneyWhenStateRefinedWhileHidden', async () => {
      // Arrange: a journey is deferred while the document is hidden. Its tab
      // is known, as it always is in a browser window.
      setVisibilityState('hidden');
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: url,
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();

      // Act: a state of the same tab, without a journey of its own, updates the
      // journey's state before the document becomes visible.
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: '',
        isFocused: true,
      }));
      await microtasksFinished();
      setVisibilityState('visible');
      await microtasksFinished();
      resolvePresentationTime(10000n);
      await microtasksFinished();

      // Assert.
      assertEquals('', searchbox.$.input.inputElement.value);
      assertDeepEquals([9000n], getRecordedLatencies());
    });

    test('DropsDeferredJourneyOnTabSwitchWhileHidden', async () => {
      // Arrange: a journey is deferred while the document is hidden. The tabs'
      // IDs are unknown (0), so only `isTabSwitch` tells that the tab changes.
      setVisibilityState('hidden');
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        text: url,
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();

      // Act: a tab switch's state, focused but without a journey of its own,
      // arrives before the document becomes visible.
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        text: '',
        isFocused: true,
        isTabSwitch: true,
      }));
      await microtasksFinished();
      setVisibilityState('visible');
      await microtasksFinished();
      resolvePresentationTime(9000n);
      await microtasksFinished();

      // Assert: the show shows another tab, so the journey is dropped. The
      // show only asks for the ready frame, which no journey ends with.
      assertEquals(1, presentationTimeRequests);
      assertDeepEquals([], getRecordedLatencies());
      assertDeepEquals(
          [LatencyJourneyOutcome.ANOTHER_TAB], getRecordedOutcomes());
    });

    test('DropsDeferredJourneyOnAnotherTabsStateWhileHidden', async () => {
      // Arrange: a journey is deferred while the document is hidden.
      setVisibilityState('hidden');
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 1,
        text: '',
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();

      // Act: the first state of another tab that takes focus, e.g. a new NTP,
      // arrives before the document becomes visible. The browser doesn't mark
      // such a state as a tab switch.
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        tabId: 2,
        text: '',
        isFocused: true,
        isTabSwitch: false,
      }));
      await microtasksFinished();
      setVisibilityState('visible');
      await microtasksFinished();
      resolvePresentationTime(9000n);
      await microtasksFinished();

      // Assert: the show shows the other tab, so the journey is dropped. The
      // show only asks for the ready frame, which no journey ends with.
      assertEquals(1, presentationTimeRequests);
      assertDeepEquals([], getRecordedLatencies());
      assertDeepEquals(
          [LatencyJourneyOutcome.ANOTHER_TAB], getRecordedOutcomes());
    });

    test('DropsDeferredJourneyWhenUserInputStartsWhileHidden', async () => {
      // Arrange: a journey is deferred while the document is hidden.
      setVisibilityState('hidden');
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        text: '',
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();

      // Act: the state of an edit, without a journey of its own, arrives before
      // the document becomes visible.
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        text: 'a',
        selection: {start: 1, end: 1},
        userInputInProgress: true,
        isFocused: true,
      }));
      await microtasksFinished();
      setVisibilityState('visible');
      await microtasksFinished();
      resolvePresentationTime(9000n);
      await microtasksFinished();

      // Assert: the show shows the edit, so the journey is dropped. The
      // show only asks for the ready frame, which no journey ends with.
      assertEquals(1, presentationTimeRequests);
      assertDeepEquals([], getRecordedLatencies());
      assertDeepEquals(
          [LatencyJourneyOutcome.USER_INPUT_STARTED], getRecordedOutcomes());
    });

    test('KeywordModeShortcutDropsDeferredJourney', async () => {
      // Arrange: the default search engine has a keyword, and a journey is
      // deferred while the document is hidden.
      testProxy.page.setAvailableKeywordModels(
          [{
            type: KeywordType.kChip,
            keyword: 'google.com',
            displayText: 'Search Google',
            iconPath: '',
            placeholder: 'Search Google',
          }],
          'google.com');
      await microtasksFinished();
      setVisibilityState('hidden');
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        text: '',
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();

      // Act: the keyword mode shortcut is used before the document becomes
      // visible.
      callbackRouter.focusSearchWithDefaultSearchEngineKeywordMode();
      await microtasksFinished();
      setVisibilityState('visible');
      await microtasksFinished();

      // Assert: the show shows keyword mode, so the journey is dropped.
      assertEquals('google.com', searchbox.inputKeywordModel?.keyword);
      assertEquals(0, presentationTimeRequests);
      assertDeepEquals([], getRecordedLatencies());
      assertDeepEquals(
          [LatencyJourneyOutcome.KEYWORD_MODE_ENTERED], getRecordedOutcomes());
    });

    test('RequestsPresentationTimeAfterLitRender', async () => {
      // Arrange: record whether the searchbox's Lit render was still pending
      // when the page asked for the presentation time, since
      // `chrome.requestPresentationTime()` only observes a frame that the DOM
      // changes made so far have requested.
      const renderPendingAtRequest: boolean[] = [];
      const fakeRequestPresentationTime = chrome.requestPresentationTime;
      Object.assign(chrome, {
        requestPresentationTime: () => {
          renderPendingAtRequest.push(searchbox.isUpdatePending);
          return fakeRequestPresentationTime();
        },
      });

      // Act: a state that changes the searchbox's Lit properties, e.g. its
      // logical focus, arrives with a journey.
      callbackRouter.setInputState(createDefaultOmniboxInputState({
        text: url,
        isFocused: true,
        latencyJourney: createLatencyJourney(1000n),
      }));
      await microtasksFinished();
      resolvePresentationTime(1500n);
      await microtasksFinished();

      // Assert: the page asked once, after the render.
      assertDeepEquals([false], renderPendingAtRequest);
      assertDeepEquals([500n], getRecordedLatencies());
    });
  });

  suite('MousedownPrevention', () => {
    let prevLoadTimeData: Record<string, boolean|string>;

    setup(() => {
      prevLoadTimeData = {
        omniboxPopupDebugEnabled:
            loadTimeData.getBoolean('omniboxPopupDebugEnabled'),
        omniboxDogfoodFeedbackEnabled:
            loadTimeData.getBoolean('omniboxDogfoodFeedbackEnabled'),
        hideClassicContextButton:
            loadTimeData.getBoolean('hideClassicContextButton'),
        searchboxLayoutMode: loadTimeData.getString('searchboxLayoutMode'),
        composeboxShowChip: loadTimeData.getBoolean('composeboxShowChip'),
        composeboxShowCurrentTabChip:
            loadTimeData.getBoolean('composeboxShowCurrentTabChip'),
        composeboxShowLensIcon:
            loadTimeData.getBoolean('composeboxShowLensIcon'),
      };
    });

    teardown(() => {
      loadTimeData.overrideValues(prevLoadTimeData);
    });

    function isMousedownPrevented(target: HTMLElement): boolean {
      const event = new MouseEvent(
          'mousedown', {bubbles: true, cancelable: true, composed: true});
      target.dispatchEvent(event);
      return event.defaultPrevented;
    }

    test('TopRowButtons', async () => {
      loadTimeData.overrideValues({
        omniboxPopupDebugEnabled: true,
        omniboxDogfoodFeedbackEnabled: true,
      });
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      const localSearchbox = document.createElement('omnibox-popup-searchbox');
      document.body.appendChild(localSearchbox);
      testProxy.page.setAimButtonVisible(true);
      await microtasksFinished();

      const debugButton = $$(localSearchbox, '#debugButton');
      assertTrue(!!debugButton);
      const dogfoodButton = $$(localSearchbox, '#dogfoodFeedbackButton');
      assertTrue(!!dogfoodButton);
      const composeButton = localSearchbox.$.composeButton.$.composeButton;

      assertTrue(isMousedownPrevented(debugButton));
      assertTrue(isMousedownPrevented(dogfoodButton));
      assertTrue(isMousedownPrevented(composeButton));

      debugButton.click();
      assertEquals(1, handler.getCallCount('openDevTools'));
      dogfoodButton.click();
      assertEquals(1, handler.getCallCount('openDogfoodFeedback'));
      composeButton.dispatchEvent(new MouseEvent(
          'click',
          {bubbles: true, cancelable: true, composed: true, detail: 1}));
      assertEquals(1, handler.getCallCount('openAimPopup'));
      assertEquals(false, handler.getArgs('openAimPopup')[0]);
    });

    test('ContextualEntrypointControls', async () => {
      loadTimeData.overrideValues({
        hideClassicContextButton: false,
        searchboxLayoutMode: 'TallBottomContext',
        composeboxShowChip: true,
        composeboxShowCurrentTabChip: true,
        composeboxShowLensIcon: true,
      });
      testProxy.handler.setPromiseResolveFor<'getRecentTabs'>('getRecentTabs', {
        tabs: [{
          tabId: 1,
          title: 'Current Tab',
          url: 'https://example.com',
          showInCurrentTabChip: true,
          showInPreviousTabChip: false,
          lastActive: {internalValue: 100n},
        }],
      });

      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      const localSearchbox = document.createElement('omnibox-popup-searchbox');
      localSearchbox.dropdownIsVisible = true;
      document.body.appendChild(localSearchbox);
      await microtasksFinished();

      testProxy.initVisibilityPrefs();
      testProxy.page.updateLensSearchEligibility(true);
      callbackRouter.onShow();
      await testProxy.handler.whenCalled('getRecentTabs');
      await microtasksFinished();

      const entrypointHost = getContextualEntrypointButton(localSearchbox);
      assertTrue(!!entrypointHost);
      const innerEntrypoint =
          $$(entrypointHost, 'cr-composebox-contextual-entrypoint-button');
      assertTrue(!!innerEntrypoint);
      const contextButton = $$(innerEntrypoint, '#entrypoint');
      assertTrue(!!contextButton);

      const currentTabChip = getCurrentTabChip(localSearchbox);
      assertTrue(!!currentTabChip);
      const currentTabButton = $$(currentTabChip, '#currentTabButton');
      assertTrue(!!currentTabButton);

      const lensSearchIcon = getLensSearchIcon(localSearchbox);
      assertTrue(!!lensSearchIcon);
      const lensIconButton = $$(lensSearchIcon, '#lensIcon');
      assertTrue(!!lensIconButton);

      assertTrue(isMousedownPrevented(contextButton));
      assertTrue(isMousedownPrevented(currentTabButton));
      assertTrue(isMousedownPrevented(lensIconButton));

      contextButton.click();
      assertEquals(1, handler.getCallCount('showContextMenu'));
      currentTabButton.click();
      assertEquals(1, testProxy.handler.getCallCount('addTabContext'));
      lensIconButton.click();
      assertEquals(1, testProxy.handler.getCallCount('openLensSearch'));

      // Also cover the Lens chip variant when the current-tab chip is absent.
      testProxy.handler.resetResolver('getRecentTabs');
      testProxy.handler.setPromiseResolveFor<'getRecentTabs'>(
          'getRecentTabs', {tabs: []});
      callbackRouter.onShow();
      await testProxy.handler.whenCalled('getRecentTabs');
      await microtasksFinished();

      const lensSearchChip = getLensSearchChip(localSearchbox);
      assertTrue(!!lensSearchChip);
      const lensPillButton = $$(lensSearchChip, '#lensSearchPill');
      assertTrue(!!lensPillButton);
      assertTrue(isMousedownPrevented(lensPillButton));
      lensPillButton.click();
      assertEquals(2, testProxy.handler.getCallCount('openLensSearch'));
    });
  });
});
