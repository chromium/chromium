// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_components/searchbox/searchbox_match.js';
import 'chrome://webui-test/strings.m.js';

import {createAutocompleteMatch, createFormattedString} from 'chrome://resources/cr_components/search/autocomplete_match_utils.js';
import {SearchboxBrowserProxy} from 'chrome://resources/cr_components/searchbox/searchbox_browser_proxy.js';
import type {MatchExecuteActionEvent, SearchboxMatchElement} from 'chrome://resources/cr_components/searchbox/searchbox_match.js';
import {NavigationPredictor} from 'chrome://resources/mojo/components/omnibox/browser/omnibox.mojom-webui.js';
import {KeywordActivationMethod, KeywordType, SelectionLineState} from 'chrome://resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import {ActionIconType, ColorType} from 'chrome://resources/mojo/components/omnibox/browser/suggest_template_info.mojom-webui.js';
import {assertArrayEquals, assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {eventToPromise, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {createFormattedStringFragment, createMatchKeywordModel, createSuggestTemplateInfo} from './searchbox_test_utils.js';
import {TestSearchboxBrowserProxy} from './test_searchbox_browser_proxy.js';

suite('CrComponentsRealboxMatchTest', () => {
  let matchEl: SearchboxMatchElement;
  let testProxy: TestSearchboxBrowserProxy;

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    testProxy = new TestSearchboxBrowserProxy();
    SearchboxBrowserProxy.setInstance(testProxy);

    matchEl = document.createElement('cr-searchbox-match');
    matchEl.match = createAutocompleteMatch();
    matchEl.matchIndex = 0;
    document.body.appendChild(matchEl);
  });

  test('MousedownEventsAreSentToHandler', async () => {
    const matchIndex = 2;
    const destinationUrl = 'http://google.com';
    matchEl.matchIndex = matchIndex;
    matchEl.match.destinationUrl = destinationUrl;

    matchEl.dispatchEvent(new MouseEvent('mousedown'));
    const args = await testProxy.handler.whenCalled('onNavigationLikely');
    assertEquals(matchIndex, args.line);
    assertEquals(destinationUrl, args.url);
    assertEquals(NavigationPredictor.kMouseDown, args.navigationPredictor);
  });

  test('ClickNavigates', async () => {
    const matchIndex = 1;
    const destinationUrl = 'http://google.com';
    matchEl.matchIndex = matchIndex;
    matchEl.match.destinationUrl = destinationUrl;

    const clickEvent = new MouseEvent('click', {
      button: 0,
      cancelable: true,
      altKey: true,
      ctrlKey: false,
      metaKey: true,
      shiftKey: false,
    });
    matchEl.dispatchEvent(clickEvent);
    assertTrue(clickEvent.defaultPrevented);
    const clickArgs =
        await testProxy.handler.whenCalled('openAutocompleteMatch');
    assertDeepEquals(
        [
          matchIndex,
          destinationUrl,
          true,
          clickEvent.button,
          clickEvent.altKey,
          clickEvent.ctrlKey,
          clickEvent.metaKey,
          clickEvent.shiftKey,
        ],
        [
          clickArgs.line,
          clickArgs.url,
          clickArgs.areMatchesShowing,
          clickArgs.mouseButton,
          clickArgs.modifiers.altKey,
          clickArgs.modifiers.ctrlKey,
          clickArgs.modifiers.metaKey,
          clickArgs.modifiers.shiftKey,
        ]);
    testProxy.handler.reset();

    // Right clicks are ignored.
    const rightClickEvent =
        new MouseEvent('click', {button: 2, cancelable: true});
    matchEl.dispatchEvent(rightClickEvent);
    assertFalse(rightClickEvent.defaultPrevented);
    assertEquals(0, testProxy.handler.getCallCount('openAutocompleteMatch'));

    // Middle clicks are accepted.
    const middleClickEvent =
        new MouseEvent('auxclick', {button: 1, cancelable: true});
    matchEl.dispatchEvent(middleClickEvent);
    assertTrue(middleClickEvent.defaultPrevented);
    const middleClickArgs =
        await testProxy.handler.whenCalled('openAutocompleteMatch');
    assertEquals(matchIndex, middleClickArgs.line);
    assertDeepEquals(destinationUrl, middleClickArgs.url);
    assertEquals(1, middleClickArgs.mouseButton);
  });

  test('ClickFiresEvent', async () => {
    const clickPromise = eventToPromise('match-click', matchEl);

    const clickEvent = new MouseEvent('click', {
      button: 0,
      cancelable: true,
      altKey: true,
      ctrlKey: false,
      metaKey: true,
      shiftKey: false,
    });
    matchEl.dispatchEvent(clickEvent);

    await clickPromise;
  });

  test('DeleteButtonRemovesMatch', async () => {
    const matchIndex = 1;
    const destinationUrl = 'http://google.com';
    matchEl.matchIndex = matchIndex;
    matchEl.match.destinationUrl = destinationUrl;

    // By pressing 'Enter' on the button.
    const keydownEvent = (new KeyboardEvent('keydown', {
      bubbles: true,
      cancelable: true,
      composed: true,
      key: 'Enter',
    }));
    matchEl.$.remove.dispatchEvent(keydownEvent);
    assertTrue(keydownEvent.defaultPrevented);
    const keydownArgs =
        await testProxy.handler.whenCalled('deleteAutocompleteMatch');
    assertEquals(matchIndex, keydownArgs.line);
    assertEquals(destinationUrl, keydownArgs.url);
    assertEquals(1, testProxy.handler.getCallCount('deleteAutocompleteMatch'));
    // Pressing 'Enter' the button doesn't accidentally trigger navigation.
    assertEquals(0, testProxy.handler.getCallCount('openAutocompleteMatch'));
    testProxy.handler.reset();

    matchEl.$.remove.click();
    const clickArgs =
        await testProxy.handler.whenCalled('deleteAutocompleteMatch');
    assertEquals(matchIndex, clickArgs.line);
    assertEquals(destinationUrl, clickArgs.url);
    assertEquals(1, testProxy.handler.getCallCount('deleteAutocompleteMatch'));
    // Clicking the button doesn't accidentally trigger navigation.
    assertEquals(0, testProxy.handler.getCallCount('openAutocompleteMatch'));
  });

  test('RemoveButtonTakesPrecedenceOverDot', async () => {
    matchEl.match = createAutocompleteMatch({supportsDeletion: true});
    await microtasksFinished();
    assertFalse(!!matchEl.shadowRoot.querySelector('#actionIcon'));

    matchEl.match = createAutocompleteMatch({
      supportsDeletion: true,
      suggestTemplate:
          createSuggestTemplateInfo({actionIcon: ActionIconType.kDot}),
    });
    await microtasksFinished();
    const dot =
        matchEl.shadowRoot.querySelector<HTMLElement>('#actionIcon.dot');
    assertTrue(!!dot);
    assertFalse(matchEl.$.remove.hidden);
    assertEquals('block', getComputedStyle(dot).display);

    // When the remove button is selected, it replaces the dot.
    matchEl.selection = {
      line: 0,
      state: SelectionLineState.kFocusedButtonRemoveSuggestion,
      actionIndex: 0,
    };
    await microtasksFinished();
    assertTrue(!!matchEl.shadowRoot.querySelector('#remove.selected'));
    assertEquals('none', getComputedStyle(dot).display);
  });

  test('UpdateSelectionUpdatesClasses', async () => {
    // Add keyword chip and 2 actions.
    const match = createAutocompleteMatch();
    match.keywordModel = createMatchKeywordModel({chipHint: 'keyword'});
    match.actions.push({
      hint: 'hint',
      suggestionContents: 'suggestionContents',
      iconPath: 'iconPath',
      a11yLabel: 'a11yLabel',
    });
    match.actions.push({...match.actions[0]!});
    matchEl.match = match;
    await microtasksFinished();

    // When a match is selected.
    matchEl.selection = {
      line: 0,
      state: SelectionLineState.kNormal,
      actionIndex: 0,
    };
    await microtasksFinished();
    assertFalse(
        !!matchEl.shadowRoot.querySelector('#focusIndicator.selected-within'));
    assertFalse(!!matchEl.shadowRoot.querySelector('#keyword.selected'));
    assertArrayEquals([false, false], [
      ...matchEl.shadowRoot.querySelectorAll(
          '#actions-container cr-searchbox-action'),
    ].map(action => action.classList.contains('selected')));
    assertFalse(!!matchEl.shadowRoot.querySelector('#remove.selected'));

    // When a match is unselected.
    matchEl.selection = {
      line: 1,
      state: SelectionLineState.kNormal,
      actionIndex: 0,
    };
    await microtasksFinished();
    assertFalse(
        !!matchEl.shadowRoot.querySelector('#focusIndicator.selected-within'));
    assertFalse(!!matchEl.shadowRoot.querySelector('#keyword.selected'));
    assertArrayEquals([false, false], [
      ...matchEl.shadowRoot.querySelectorAll(
          '#actions-container cr-searchbox-action'),
    ].map(action => action.classList.contains('selected')));
    assertFalse(matchEl.$.remove.classList.contains('selected'));

    // When the keyword chip is selected.
    matchEl.selection = {
      line: 0,
      state: SelectionLineState.kKeywordMode,
      actionIndex: 0,
    };
    await microtasksFinished();
    assertTrue(
        !!matchEl.shadowRoot.querySelector('#focusIndicator.selected-within'));
    assertTrue(!!matchEl.shadowRoot.querySelector('#keyword.selected'));
    assertArrayEquals([false, false], [
      ...matchEl.shadowRoot.querySelectorAll(
          '#actions-container cr-searchbox-action'),
    ].map(action => action.classList.contains('selected')));
    assertFalse(!!matchEl.shadowRoot.querySelector('#remove.selected'));

    // When the 1st action chip is selected.
    matchEl.selection = {
      line: 0,
      state: SelectionLineState.kFocusedButtonAction,
      actionIndex: 0,
    };
    await microtasksFinished();
    assertTrue(
        !!matchEl.shadowRoot.querySelector('#focusIndicator.selected-within'));
    assertFalse(!!matchEl.shadowRoot.querySelector('#keyword.selected'));
    assertArrayEquals([true, false], [
      ...matchEl.shadowRoot.querySelectorAll(
          '#actions-container cr-searchbox-action'),
    ].map(action => action.classList.contains('selected')));
    assertFalse(!!matchEl.shadowRoot.querySelector('#remove.selected'));

    // When the 2nd action chip is selected.
    matchEl.selection = {
      line: 0,
      state: SelectionLineState.kFocusedButtonAction,
      actionIndex: 1,
    };
    await microtasksFinished();
    assertTrue(
        !!matchEl.shadowRoot.querySelector('#focusIndicator.selected-within'));
    assertFalse(!!matchEl.shadowRoot.querySelector('#keyword.selected'));
    assertArrayEquals([false, true], [
      ...matchEl.shadowRoot.querySelectorAll(
          '#actions-container cr-searchbox-action'),
    ].map(action => action.classList.contains('selected')));
    assertFalse(!!matchEl.shadowRoot.querySelector('#remove.selected'));

    // When the remove button is selected.
    matchEl.selection = {
      line: 0,
      state: SelectionLineState.kFocusedButtonRemoveSuggestion,
      actionIndex: 0,
    };
    await microtasksFinished();
    assertTrue(
        !!matchEl.shadowRoot.querySelector('#focusIndicator.selected-within'));
    assertFalse(!!matchEl.shadowRoot.querySelector('#keyword.selected'));
    assertArrayEquals([false, false], [
      ...matchEl.shadowRoot.querySelectorAll(
          '#actions-container cr-searchbox-action'),
    ].map(action => action.classList.contains('selected')));
    assertTrue(!!matchEl.shadowRoot.querySelector('#remove.selected'));
  });

  test('PrimaryAndSecondaryTextWithFragments', async () => {
    const match = createAutocompleteMatch();
    match.suggestTemplate.primaryText = createFormattedString('test content', [
      createFormattedStringFragment({startIndex: 0}),
      createFormattedStringFragment({startIndex: 5, isBolded: true}),
    ]);
    match.suggestTemplate.secondaryText =
        createFormattedString('test description', [
          createFormattedStringFragment({startIndex: 0}),
          createFormattedStringFragment({startIndex: 5, isBolded: true}),
        ]);
    matchEl.match = match;
    await microtasksFinished();

    const primaryTextEl = matchEl.$.primaryText;
    // 'test ' is rendered unstyled. 'content' is rendered bolded.
    assertEquals(
        '<span>test </span><span class="bolded">content</span>',
        primaryTextEl.innerHTML);
    const secondaryTextEl = matchEl.$.secondaryText;
    // 'test ' is rendered unstyled. 'description' is rendered bolded.
    assertEquals(
        '<span>test </span><span class="bolded">description</span>',
        secondaryTextEl.innerHTML);
  });

  test('FragmentsNotStartingAtZeroIndex', async () => {
    const match = createAutocompleteMatch();
    match.suggestTemplate.primaryText = createFormattedString(
        'prefix content',
        [createFormattedStringFragment({startIndex: 7, isBolded: true})]);
    matchEl.match = match;
    await microtasksFinished();

    const primaryTextEl = matchEl.$.primaryText;
    // 'prefix' is rendered unstyled.
    assertEquals(
        '<span>prefix </span><span class="bolded">content</span>',
        primaryTextEl.innerHTML);
  });

  test('FragmentColorsMapToCssClasses', async () => {
    const match = createAutocompleteMatch();
    match.suggestTemplate.primaryText = createFormattedString('abcdef', [
      createFormattedStringFragment(
          {startIndex: 0, color: ColorType.kSuggestQueryText}),
      createFormattedStringFragment(
          {startIndex: 1, color: ColorType.kSuggestHintText}),
      createFormattedStringFragment({
        startIndex: 2,
        color: ColorType.kSuggestHintText,
        isBolded: true,
      }),
      createFormattedStringFragment({
        startIndex: 3,
        color: ColorType.kSuggestActionHigh,
        isBolded: true,
      }),
      createFormattedStringFragment({startIndex: 4, color: ColorType.kUnknown}),
      // Other colors get no class and keep the default color.
      createFormattedStringFragment({startIndex: 5, color: ColorType.kPrimary}),
    ]);
    matchEl.match = match;
    await microtasksFinished();

    const primaryTextEl = matchEl.$.primaryText;
    assertEquals(
        '<span class="suggest-query-text">a</span>' +
            '<span class="suggest-hint-text">b</span>' +
            '<span class="suggest-hint-text bolded">c</span>' +
            '<span class="suggest-action-high bolded">d</span>' +
            '<span>e</span><span>f</span>',
        primaryTextEl.innerHTML);
  });

  test('EscapesPrimaryAndSecondaryText', async () => {
    const match = createAutocompleteMatch();
    match.suggestTemplate.primaryText = createFormattedString(
        '<script>alert("xss")</script>Safe Content',
        [createFormattedStringFragment()]);
    match.suggestTemplate.secondaryText = createFormattedString(
        '<img src=x onerror=alert(1)>Safe Description',
        [createFormattedStringFragment()]);
    matchEl.match = match;
    await microtasksFinished();

    const primaryTextEl = matchEl.$.primaryText;
    // `<script>` HTML tag is escaped. Primary text is rendered unstyled.
    assertEquals(
        '<span>&lt;script&gt;alert("xss")&lt;/script&gt;Safe Content</span>',
        primaryTextEl.innerHTML);
    assertEquals(0, primaryTextEl.querySelectorAll('script').length);

    const secondaryTextEl = matchEl.$.secondaryText;
    // `<img>` HTML tag is escaped. Secondary text is rendered unstyled.
    assertEquals(
        '<span>&lt;img src=x onerror=alert(1)&gt;Safe Description</span>',
        secondaryTextEl.innerHTML);
    assertEquals(0, secondaryTextEl.querySelectorAll('img').length);
  });

  test('AriaLabelDoesNotFollowVirtualFocusSelection', async () => {
    // Virtual focus selection changes, including onto this match's keyword
    // chip, action and remove button, are narrated by the hosting searchbox.
    // The match's own label stays put so nothing else narrates them.
    matchEl.virtualFocusEnabled = true;
    const match = createAutocompleteMatch();
    match.a11yLabel = 'Search Google';
    match.suggestTemplate.secondaryText = createFormattedString('Google');
    match.keywordModel =
        createMatchKeywordModel({chipA11y: 'Search Google in Keyword Mode'});
    match.actions = [
      {
        hint: 'action hint',
        suggestionContents: 'suggestionContents',
        iconPath: 'iconPath',
        a11yLabel: 'First Action A11y Label',
      },
    ];
    match.supportsDeletion = true;
    match.removeButtonA11yLabel = 'Remove Suggestion';
    matchEl.match = match;
    matchEl.matchIndex = 0;
    await microtasksFinished();
    assertEquals('Search Google', matchEl.ariaLabel);

    for (const state
             of [SelectionLineState.kNormal, SelectionLineState.kKeywordMode,
                 SelectionLineState.kFocusedButtonAction,
                 SelectionLineState.kFocusedButtonRemoveSuggestion]) {
      matchEl.selection = {line: 0, state, actionIndex: 0};
      await microtasksFinished();
      assertEquals('Search Google', matchEl.ariaLabel);
    }

    // Nor when another line is selected.
    matchEl.selection = {
      line: 1,
      state: SelectionLineState.kNormal,
      actionIndex: 0,
    };
    await microtasksFinished();
    assertEquals('Search Google', matchEl.ariaLabel);
  });

  test('VirtualFocusSelectionDoesNotAnnounce', async () => {
    // The hosting searchbox's input narrates virtual focus selection changes,
    // so matches must not compete with it.
    matchEl.virtualFocusEnabled = true;
    const match = createAutocompleteMatch();
    match.a11yLabel = 'Search Google';
    matchEl.match = match;
    matchEl.matchIndex = 0;
    await microtasksFinished();

    let notified = false;
    matchEl.ariaNotify = () => {
      notified = true;
    };

    matchEl.selection = {
      line: 0,
      state: SelectionLineState.kNormal,
      actionIndex: 0,
    };
    await microtasksFinished();
    assertEquals('Search Google', matchEl.ariaLabel);
    assertFalse(notified);
  });

  test('InstantKeywordMatchClickFiresKeywordClickAndRefocuses', async () => {
    matchEl.match = createAutocompleteMatch({
      destinationUrl: 'http://bookmarks',
      keywordModel: createMatchKeywordModel({
        type: KeywordType.kInstant,
        keyword: '@bookmarks',
        chipHint: 'Bookmarks',
      }),
    });
    matchEl.matchIndex = 1;
    await microtasksFinished();

    // Mousedown on instant keyword match prevents default (avoiding focus
    // loss).
    const mousedownEvent = new MouseEvent('mousedown', {
      button: 0,
      cancelable: true,
    });
    matchEl.dispatchEvent(mousedownEvent);
    assertTrue(mousedownEvent.defaultPrevented);

    const keywordClickPromise = eventToPromise('keyword-click', matchEl);
    const clickEvent = new MouseEvent('click', {
      button: 0,
      cancelable: true,
    });
    matchEl.dispatchEvent(clickEvent);

    const event = await keywordClickPromise as CustomEvent;
    assertEquals(matchEl.match, event.detail.match);
    assertEquals(1, event.detail.matchIndex);

    assertEquals(1, testProxy.handler.getCallCount('activateKeyword'));
    const activateKeywordArgs = testProxy.handler.getArgs('activateKeyword')[0];
    assertEquals(1, activateKeywordArgs.line);
    assertEquals(
        KeywordActivationMethod.kClick, activateKeywordArgs.activationMethod);
    assertEquals(0, testProxy.handler.getCallCount('openAutocompleteMatch'));
  });

  test('SecondaryTextWithFragments', async () => {
    matchEl.match = createAutocompleteMatch({
      suggestTemplate: createSuggestTemplateInfo({
        secondaryText: createFormattedString(
            'MIA Basketball',
            [
              createFormattedStringFragment({
                startIndex: 0,
                color: ColorType.kSuggestHintText,
                isBolded: true,
              }),
              createFormattedStringFragment(
                  {startIndex: 4, color: ColorType.kSuggestHintText}),
            ]),
      }),
    });
    await microtasksFinished();

    const spans = matchEl.$.secondaryText.querySelectorAll('span');
    assertEquals(2, spans.length);
    assertEquals('MIA ', spans[0]!.textContent);
    assertTrue(spans[0]!.classList.contains('bolded'));
    assertTrue(spans[0]!.classList.contains('suggest-hint-text'));
    assertEquals('Basketball', spans[1]!.textContent);
    assertFalse(spans[1]!.classList.contains('bolded'));
    assertTrue(spans[1]!.classList.contains('suggest-hint-text'));
  });

  test('DescriptionIcon', async () => {
    const iconStyle = () =>
        getComputedStyle(matchEl.$.secondaryText, '::before');
    assertEquals('none', iconStyle().content);

    matchEl.match = createAutocompleteMatch({
      suggestTemplate:
          createSuggestTemplateInfo({secondaryText: 'Opens in side panel'}),
      descriptionIconPath: 'dock_to_right.svg',
    });
    await microtasksFinished();
    assertEquals('""', iconStyle().content);
    assertTrue(iconStyle()
                   .getPropertyValue('-webkit-mask-image')
                   .includes('dock_to_right.svg'));

    // The icon is not mirrored in RTL. The browser picks the icon for the
    // physical side the side panel opens on.
    const originalDir = document.documentElement.dir;
    document.documentElement.dir = 'rtl';
    try {
      await microtasksFinished();
      assertEquals('none', iconStyle().transform);
    } finally {
      document.documentElement.dir = originalDir;
    }
  });

  test('HideDescription', async () => {
    matchEl.match = createAutocompleteMatch({
      suggestTemplate:
          createSuggestTemplateInfo({secondaryText: 'description'}),
    });
    await microtasksFinished();
    assertEquals(
        'visible', getComputedStyle(matchEl.$.secondaryText).visibility);

    matchEl.style.setProperty(
        '--cr-searchbox-match-description-visibility', 'hidden');
    assertEquals(
        'hidden', getComputedStyle(matchEl.$.secondaryText).visibility);
    assertEquals('hidden', getComputedStyle(matchEl.$.separator).visibility);
  });

  test('RendersNullSecondaryTextAsEmpty', async () => {
    const match = createAutocompleteMatch();
    match.suggestTemplate.primaryText = createFormattedString('Content');
    match.suggestTemplate.secondaryText = null;
    matchEl.match = match;
    await microtasksFinished();

    assertEquals('', matchEl.$.secondaryText.textContent);
  });

  test('SecondaryTextIsUrlSetsUrlLayout', async () => {
    matchEl.style.setProperty(
        '--cr-searchbox-url-primary-text-max-width', '65%');
    matchEl.match = createAutocompleteMatch({secondaryTextIsUrl: true});
    await microtasksFinished();
    assertTrue(matchEl.hasAttribute('secondary-text-is-url_'));
    assertEquals('65%', getComputedStyle(matchEl.$.primaryText).maxWidth);

    // ACTION_HIGH text without the bit doesn't get the URL layout.
    matchEl.match = createAutocompleteMatch({
      suggestTemplate: createSuggestTemplateInfo({
        secondaryText: createFormattedString(
            'description',
            [createFormattedStringFragment(
                {startIndex: 0, color: ColorType.kSuggestActionHigh})]),
      }),
    });
    await microtasksFinished();
    assertFalse(matchEl.hasAttribute('secondary-text-is-url_'));
    assertEquals('none', getComputedStyle(matchEl.$.primaryText).maxWidth);
  });

  test('SecondaryTextTakesColorOfLastSpanForEllipsis', async () => {
    matchEl.style.setProperty(
        '--color-searchbox-results-foreground-dimmed', 'rgb(0, 128, 0)');
    matchEl.style.setProperty(
        '--color-searchbox-results-url', 'rgb(0, 0, 255)');
    const createMatch = (firstColor: ColorType, lastColor: ColorType) =>
        createAutocompleteMatch({
          suggestTemplate: createSuggestTemplateInfo({
            secondaryText: createFormattedString(
                'first last',
                [
                  createFormattedStringFragment(
                      {startIndex: 0, color: firstColor}),
                  createFormattedStringFragment(
                      {startIndex: 6, color: lastColor}),
                ]),
          }),
        });

    matchEl.match =
        createMatch(ColorType.kSuggestHintText, ColorType.kSuggestActionHigh);
    await microtasksFinished();
    assertEquals(
        'rgb(0, 0, 255)', getComputedStyle(matchEl.$.secondaryText).color);

    matchEl.match =
        createMatch(ColorType.kSuggestActionHigh, ColorType.kSuggestHintText);
    await microtasksFinished();
    assertEquals(
        'rgb(0, 128, 0)', getComputedStyle(matchEl.$.secondaryText).color);
  });

  test('TypedPrefixColorOnlyReplacesDefaultTextColor', async () => {
    matchEl.style.setProperty(
        '--color-searchbox-results-foreground', 'rgb(1, 2, 3)');
    matchEl.style.setProperty(
        '--color-searchbox-results-url', 'rgb(0, 0, 255)');
    // Plain text followed by non-bold text with a color, like the path of a
    // URL row without a title.
    const match = createAutocompleteMatch();
    match.suggestTemplate.primaryText = createFormattedString('plain colored', [
      createFormattedStringFragment(
          {startIndex: 0, color: ColorType.kSuggestQueryText}),
      createFormattedStringFragment(
          {startIndex: 6, color: ColorType.kSuggestActionHigh}),
    ]);
    matchEl.match = match;
    await microtasksFinished();

    const spans = matchEl.$.primaryText.querySelectorAll('span');
    assertEquals(2, spans.length);
    // Without a typed prefix color, each fragment keeps its own color.
    assertEquals('rgb(1, 2, 3)', getComputedStyle(spans[0]!).color);
    assertEquals('rgb(0, 0, 255)', getComputedStyle(spans[1]!).color);

    // A typed prefix color only replaces the default text color.
    matchEl.style.setProperty(
        '--color-searchbox-results-typed-prefix', 'rgb(0, 128, 0)');
    assertEquals('rgb(0, 128, 0)', getComputedStyle(spans[0]!).color);
    assertEquals('rgb(0, 0, 255)', getComputedStyle(spans[1]!).color);

    // Zero prefix matches keep the colors too.
    matchEl.style.removeProperty('--color-searchbox-results-typed-prefix');
    matchEl.setAttribute('has-empty-input', '');
    assertEquals('rgb(1, 2, 3)', getComputedStyle(spans[0]!).color);
    assertEquals('rgb(0, 0, 255)', getComputedStyle(spans[1]!).color);
  });

  test('ExecuteActionFallsBackOnlyWhenNotPrevented', async () => {
    const match = createAutocompleteMatch();
    match.actions = [{
      hint: 'Switch to this tab',
      suggestionContents: '',
      iconPath: 'icon.png',
      a11yLabel: 'Switch to this tab',
    }];
    matchEl.matchIndex = 2;
    matchEl.match = match;
    await microtasksFinished();

    const actionEl = matchEl.shadowRoot.querySelector('cr-searchbox-action');
    assertTrue(!!actionEl);

    // Without preventDefault(), SearchboxMatchElement falls back to calling
    // pageHandler.executeAction directly (e.g. OmniboxPopupAppElement).
    let capturedDetail: MatchExecuteActionEvent['detail']|null = null;
    const listener = (e: Event) => {
      capturedDetail = (e as MatchExecuteActionEvent).detail;
    };
    matchEl.addEventListener('match-execute-action', listener);
    actionEl.click();
    await microtasksFinished();
    assertTrue(!!capturedDetail);
    const detail = capturedDetail as MatchExecuteActionEvent['detail'];
    assertEquals(2, detail.matchIndex);
    assertEquals(0, detail.actionIndex);
    assertEquals(match.destinationUrl, detail.destinationUrl);
    assertEquals(1, testProxy.handler.getCallCount('executeAction'));
    const executeActionArgs = testProxy.handler.getArgs('executeAction')[0];
    assertEquals(2, executeActionArgs.line);
    assertEquals(0, executeActionArgs.actionIndex);
    assertEquals(match.destinationUrl, executeActionArgs.url);
    assertEquals(0, executeActionArgs.mouseButton);
    assertFalse(executeActionArgs.altKey);
    assertFalse(executeActionArgs.ctrlKey);
    assertFalse(executeActionArgs.metaKey);
    assertFalse(executeActionArgs.shiftKey);
    matchEl.removeEventListener('match-execute-action', listener);

    // When a host (e.g. SearchboxMixin) calls preventDefault(), no fallback
    // call is made.
    const preventListener = (e: Event) => {
      e.preventDefault();
    };
    matchEl.addEventListener('match-execute-action', preventListener);
    actionEl.click();
    await microtasksFinished();
    assertEquals(1, testProxy.handler.getCallCount('executeAction'));
    matchEl.removeEventListener('match-execute-action', preventListener);
  });
});
