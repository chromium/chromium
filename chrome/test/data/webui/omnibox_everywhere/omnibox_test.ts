// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://omnibox-everywhere/omnibox_everywhere.js';

import {FreChinMode} from 'chrome://omnibox-everywhere/fre_chin.js';
import type {FreChinElement} from 'chrome://omnibox-everywhere/fre_chin.js';
import {browserProxyFactory as omniboxEverywhereProxyFactory, ComposeboxProxyImpl, OmniboxEverywherePageHandlerRemote, SearchboxBrowserProxy} from 'chrome://omnibox-everywhere/omnibox_everywhere.js';
import type {OmniboxEverywhereAppElement, OmniboxEverywhereComposeboxElement, OmniboxEverywhereOmniboxElement, OmniboxEverywherePageRemote, OmniboxEverywhereProfileIconElement, OtherEligibleProfileInfo} from 'chrome://omnibox-everywhere/omnibox_everywhere.js';
import {ComposeboxFile} from 'chrome://resources/cr_components/composebox/common.js';
import type {ComposeboxState} from 'chrome://resources/cr_components/composebox/common.js';
import {PageHandlerRemote} from 'chrome://resources/cr_components/composebox/composebox.mojom-webui.js';
import {ContextUploadErrorType, ContextUploadStatus, InputType, ModelMode, ToolMode} from 'chrome://resources/cr_components/composebox/composebox_query.mojom-webui.js';
import type {InputState} from 'chrome://resources/cr_components/composebox/composebox_query.mojom-webui.js';
import type {ComposeboxVoiceSearchElement} from 'chrome://resources/cr_components/composebox/composebox_voice_search.js';
import type {ContextualEntrypointAndMenuElement} from 'chrome://resources/cr_components/composebox/contextual_entrypoint_and_menu.js';
import type {ContextualEntrypointButtonElement} from 'chrome://resources/cr_components/composebox/contextual_entrypoint_button.js';
import {HelpBubbleArrowPosition} from 'chrome://resources/cr_components/help_bubble/help_bubble.mojom-webui.js';
import {browserProxyFactory, MostVisitedPageHandlerRemote} from 'chrome://resources/cr_components/most_visited/most_visited.mojom-webui.js';
import type {SearchAnimatedGlowElement} from 'chrome://resources/cr_components/search/animated_glow.js';
import {AudioProcessorService} from 'chrome://resources/cr_components/search/audio_processor.service.js';
import {GlowAnimationState} from 'chrome://resources/cr_components/search/constants.js';
import type {SearchboxIconElement} from 'chrome://resources/cr_components/searchbox/searchbox_icon.js';
import type {CrActionMenuElement} from 'chrome://resources/cr_elements/cr_action_menu/cr_action_menu.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
import {getDeepActiveElement} from 'chrome://resources/js/util.js';
import {DriveDisclaimerStatus, FreStage, KeywordType, SelectionDirection, SelectionLineState, SelectionStep} from 'chrome://resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import type {AutocompleteMatch, PageCallbackRouter as SearchboxPageCallbackRouter, PageHandlerRemote as SearchboxPageHandlerRemote, SelectedFileInfo} from 'chrome://resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import {TextDirection} from 'chrome://resources/mojo/mojo/public/mojom/base/text_direction.mojom-webui.js';
import type {UnguessableToken} from 'chrome://resources/mojo/mojo/public/mojom/base/unguessable_token.mojom-webui.js';
import {MenuSourceType} from 'chrome://resources/mojo/ui/base/mojom/menu_source_type.mojom-webui.js';
import {assertDeepEquals, assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {createAutocompleteResult, createMatchKeywordModel, createSearchMatch} from 'chrome://webui-test/cr_components/searchbox/searchbox_test_utils.js';
import {MockTimer} from 'chrome://webui-test/mock_timer.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';
import {eventToPromise, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {createDefaultInputState, TestSearchboxBrowserProxy} from './test_searchbox_browser_proxy.js';

function getInputValue(
    inputElement: HTMLInputElement|HTMLTextAreaElement|HTMLElement): string {
  if ('value' in inputElement) {
    return (inputElement as HTMLInputElement).value;
  }
  return inputElement.innerText;
}

// `HTMLElement.click()` dispatches a click event without running the
// browser's default focus handling, so tests that emulate a click landing on
// non-interactive background have to drop focus themselves.
function blurActiveElement() {
  const activeElement = getDeepActiveElement();
  if (activeElement instanceof HTMLElement) {
    activeElement.blur();
  }
}

function createTestInputState(overrides: Partial<InputState> = {}): InputState {
  return {
    allowedModels: [ModelMode.kGeminiRegular],
    allowedTools: [ToolMode.kDeepSearch],
    allowedInputTypes: [InputType.kBrowserTab],
    activeModel: ModelMode.kGeminiRegular,
    activeTool: ToolMode.kUnspecified,
    disabledModels: [],
    disabledTools: [],
    disabledInputTypes: [],
    toolConfigs: [],
    modelConfigs: [],
    inputTypeConfigs: [],
    toolsSectionConfig: null,
    modelSectionConfig: null,
    hintText: '',
    maxInputsByType: {},
    maxTotalInputs: 0,
    willFulfillInAim: false,
    ...overrides,
  };
}

suite('OmniboxEverywhereOmniboxTest', () => {
  let omnibox: OmniboxEverywhereOmniboxElement;
  let testProxy: TestSearchboxBrowserProxy;
  let testEverywhereHandler: TestMock<OmniboxEverywherePageHandlerRemote>&
      OmniboxEverywherePageHandlerRemote;

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      isFuseboxEnabled: true,
      searchboxVoiceSearch: true,
      searchboxLensSearch: true,
      searchboxShowComposeEntrypoint: true,
      composeboxContextDragAndDropEnabled: true,
      energyEffectAnimationEnabled: true,
      searchboxCr23Theming: true,
      searchboxCr23SteadyStateShadow: false,
      contextManagementInComposeboxEnabled: false,
      profileAvatarUrl: 'chrome://theme/IDR_PROFILE_AVATAR_26',
      profileName: 'Test Profile',
      profileEmail: 'test@example.com',
      profileTooltipHeader: 'Chrome profile',
      omniboxEverywhereProfilePickerEnabled: false,
      omniboxEverywhereUnboundedEnabled: false,
      isEnterpriseProfile: false,
      searchboxLayoutMode: 'TallBottomContext',
      searchboxMultiline: true,
      singleLineOnInlineAutocomplete: true,
    });
    testProxy = new TestSearchboxBrowserProxy();
    SearchboxBrowserProxy.setInstance(testProxy);
    testEverywhereHandler =
        TestMock.fromClass(OmniboxEverywherePageHandlerRemote);
    testEverywhereHandler.setResultFor(
        'getOtherEligibleProfilesForSwitch', Promise.resolve({profiles: []}));
    omniboxEverywhereProxyFactory.setInstance(
        omniboxEverywhereProxyFactory.createForTest(testEverywhereHandler)
            .instance);
    omnibox = document.createElement('omnibox-everywhere-omnibox');
    document.body.appendChild(omnibox);
    await microtasksFinished();
  });

  test('clicking entrypoint triggers showContextActionMenu', async () => {
    const entrypoint =
        omnibox.shadowRoot.querySelector<ContextualEntrypointButtonElement>(
            '#context')!;
    assertTrue(!!entrypoint);

    entrypoint.fire('context-menu-entrypoint-click', {
      anchorRect: {x: 10, y: 20, width: 30, height: 40},
    });

    const args =
        await testEverywhereHandler.whenCalled('showContextActionMenu');
    assertEquals(10, args.x);
    assertEquals(20, args.y);
    assertEquals(30, args.width);
    assertEquals(40, args.height);
  });

  test(
      'sets is-dragging-file attribute on dragenter and removes on dragleave',
      async () => {
        const inputWrapper = omnibox.$.inputWrapper;

        assertFalse(omnibox.hasAttribute('is-dragging-file'));

        inputWrapper?.dispatchEvent(new DragEvent('dragenter', {
          bubbles: true,
          composed: true,
        }));
        await microtasksFinished();

        assertTrue(omnibox.hasAttribute('is-dragging-file'));
        assertEquals(GlowAnimationState.DRAGGING, omnibox.animationState);

        const glow =
            omnibox.shadowRoot.querySelector<SearchAnimatedGlowElement>(
                'search-animated-glow')!;
        const dragDropPlaceholder =
            glow.shadowRoot.querySelector<HTMLElement>('#dragDropPlaceholder')!;
        assertEquals('10px', window.getComputedStyle(dragDropPlaceholder).top);

        omnibox.dropdownIsVisible = true;
        await microtasksFinished();
        assertEquals('18px', window.getComputedStyle(dragDropPlaceholder).top);
        omnibox.dropdownIsVisible = false;
        await microtasksFinished();

        inputWrapper?.dispatchEvent(new DragEvent('dragleave', {
          bubbles: true,
          composed: true,
        }));
        await microtasksFinished();

        assertFalse(omnibox.hasAttribute('is-dragging-file'));
        assertEquals(GlowAnimationState.NONE, omnibox.animationState);
      });

  test(
      'pasting files into searchbox opens composebox with pasted files', () => {
        let openComposeboxCalled = false;
        const detailHolder: {state?: ComposeboxState} = {};
        omnibox.addEventListener('open-composebox', (e: Event) => {
          openComposeboxCalled = true;
          detailHolder.state = (e as CustomEvent).detail as ComposeboxState;
        });

        const file = new File(['foo'], 'foo.png', {type: 'image/png'});
        const dataTransfer = new DataTransfer();
        dataTransfer.items.add(file);

        const input = omnibox.$.input;
        input.fire('searchbox-input-files-pasted', {files: dataTransfer.files});

        assertTrue(openComposeboxCalled);
        const files = detailHolder.state!.files;
        assertEquals(1, files.length);
        assertEquals(file, (files[0] as {file: File}).file);
      });

  test(
      'clicking voice search button dispatches open-voice-search event',
      async () => {
        let eventFired = false;
        omnibox.addEventListener('open-voice-search', () => {
          eventFired = true;
        });

        const voiceBtn = omnibox.shadowRoot.querySelector<HTMLElement>(
            '#voiceSearchButton')!;
        assertTrue(!!voiceBtn);
        voiceBtn.click();
        await microtasksFinished();

        assertTrue(eventFired);
      });

  test(
      'configures animated glow and compose button properties correctly',
      () => {
        const glow =
            omnibox.shadowRoot.querySelector<SearchAnimatedGlowElement>(
                'search-animated-glow');
        assertTrue(!!glow);
        assertEquals('outer-glow', glow.glowMode);
        assertTrue(glow.energyEffectAnimationEnabled);

        const composeButton =
            omnibox.shadowRoot.querySelector('#composeButton');
        assertTrue(!!composeButton);
        assertTrue(
            composeButton.hasAttribute('energy-effect-animation-enabled'));
      });

  test(
      'updates has-user-input on compose button when text changes',
      async () => {
        const composeButton =
            omnibox.shadowRoot.querySelector('#composeButton')!;
        assertTrue(!!composeButton);
        assertFalse(composeButton.hasAttribute('has-user-input'));

        const input = omnibox.$.input;
        input.fire(
            'searchbox-input-text-updated',
            {value: 'test query', isComposing: false});
        await microtasksFinished();

        assertTrue(composeButton.hasAttribute('has-user-input'));

        input.fire(
            'searchbox-input-text-updated', {value: '', isComposing: false});
        await microtasksFinished();

        assertFalse(composeButton.hasAttribute('has-user-input'));
      });

  test(
      'clicking compose button with empty input dispatches open-composebox ' +
          'event',
      async () => {
        const whenOpenComposebox = eventToPromise('open-composebox', omnibox);

        const composeButton =
            omnibox.shadowRoot.querySelector<HTMLElement>('#composeButton')!;
        assertTrue(!!composeButton);
        composeButton.dispatchEvent(new CustomEvent('compose-click', {
          bubbles: true,
          composed: true,
          detail: {
            button: 0,
            ctrlKey: false,
            metaKey: false,
            shiftKey: false,
          },
        }));

        await whenOpenComposebox;
        assertEquals(0, testProxy.handler.getCallCount('submitQuery'));
      });

  test(
      'clicking compose button with query text submits query and notifies ' +
          'session',
      async () => {
        let openComposeboxCalled = false;
        omnibox.addEventListener('open-composebox', () => {
          openComposeboxCalled = true;
        });

        omnibox.setInputText('test query');
        await microtasksFinished();

        const composeButton =
            omnibox.shadowRoot.querySelector<HTMLElement>('#composeButton')!;
        assertTrue(!!composeButton);
        assertTrue(composeButton.hasAttribute('has-user-input'));

        composeButton.dispatchEvent(new CustomEvent('compose-click', {
          bubbles: true,
          composed: true,
          detail: {
            button: 0,
            ctrlKey: false,
            metaKey: false,
            shiftKey: false,
          },
        }));

        await testProxy.handler.whenCalled('submitQuery');
        assertEquals(1, testProxy.handler.getCallCount('submitQuery'));
        assertEquals(1, testProxy.handler.getCallCount('notifySessionStarted'));
        assertEquals(
            1, testProxy.handler.getCallCount('activateMetricsFunnel'));
        const submitArgs = testProxy.handler.getArgs('submitQuery')[0];
        assertEquals('test query', submitArgs[0]);
        assertEquals(0, submitArgs[1]);      // button
        assertEquals(false, submitArgs[2]);  // altKey
        assertEquals(false, submitArgs[3]);  // ctrlKey
        assertEquals(false, submitArgs[4]);  // metaKey
        assertEquals(false, submitArgs[5]);  // shiftKey
        assertEquals(false, submitArgs[6]);  // isVoiceSearch
        assertFalse(openComposeboxCalled);
        assertEquals('', omnibox.$.input.inputElement.value);
        assertFalse(composeButton.hasAttribute('has-user-input'));
      });

  test('navigateToMatch clears input text on keyboard navigation', async () => {
    omnibox.setInputText('query');
    omnibox.activeQueryId = 0;
    omnibox.lastQueriedInput = 'query';
    testProxy.page.autocompleteResultChanged(createAutocompleteResult({
      queryId: 0,
      input: 'query',
      matches: [
        createSearchMatch({
          allowedToBeDefaultMatch: true,
          fillIntoEdit: 'query match',
        }),
      ],
    }));
    await microtasksFinished();

    const keyboardEvent = new KeyboardEvent('keydown', {
      key: 'Enter',
      cancelable: true,
    });
    omnibox.navigateToMatch(0, keyboardEvent);
    await microtasksFinished();

    assertEquals('', omnibox.$.input.inputElement.value);
  });

  test('openCtrlEnterMatch clears input text', async () => {
    omnibox.setInputText('query');
    omnibox.activeQueryId = 0;
    omnibox.lastQueriedInput = 'query';
    testProxy.page.autocompleteResultChanged(createAutocompleteResult({
      queryId: 0,
      input: 'query',
      matches: [
        createSearchMatch({
          allowedToBeDefaultMatch: true,
          fillIntoEdit: 'query match',
        }),
      ],
    }));
    await microtasksFinished();

    omnibox.openCtrlEnterMatch(
        0, new KeyboardEvent('keydown', {key: 'Enter', ctrlKey: true}));
    await microtasksFinished();

    assertEquals('', omnibox.$.input.inputElement.value);
  });

  test('onMatchClick clears input text', async () => {
    omnibox.setInputText('query');
    await microtasksFinished();
    assertEquals('query', omnibox.$.input.inputElement.value);

    omnibox.onMatchClick();
    await microtasksFinished();

    assertEquals('', omnibox.$.input.inputElement.value);
  });

  test('executeAction clears input text and autocomplete matches', async () => {
    omnibox.setInputText('query');
    omnibox.activeQueryId = 0;
    omnibox.lastQueriedInput = 'query';
    testProxy.page.autocompleteResultChanged(createAutocompleteResult({
      queryId: 0,
      input: 'query',
      matches: [
        createSearchMatch({
          allowedToBeDefaultMatch: true,
          fillIntoEdit: 'query match',
          actions: [{
            hint: 'Switch to this tab',
            suggestionContents: '',
            iconPath: 'icon.png',
            a11yLabel: 'Switch to this tab',
          }],
        }),
      ],
    }));
    await microtasksFinished();
    assertEquals('query', omnibox.$.input.inputElement.value);

    const matchEl =
        omnibox.$.matches.shadowRoot?.querySelector('cr-searchbox-match');
    assertTrue(!!matchEl);
    const actionEl = matchEl.shadowRoot?.querySelector('cr-searchbox-action');
    assertTrue(!!actionEl);

    actionEl.dispatchEvent(new MouseEvent('click', {
      bubbles: true,
      cancelable: true,
      composed: true,
    }));
    await microtasksFinished();

    await testProxy.handler.whenCalled('executeAction');
    assertEquals('', omnibox.$.input.inputElement.value);
    assertFalse(omnibox.dropdownIsVisible);
  });

  test(
      'keyboard Enter on focused action clears input text and matches',
      async () => {
        omnibox.setInputText('query');
        omnibox.activeQueryId = 0;
        omnibox.lastQueriedInput = 'query';
        testProxy.page.autocompleteResultChanged(createAutocompleteResult({
          queryId: 0,
          input: 'query',
          matches: [
            createSearchMatch({
              allowedToBeDefaultMatch: true,
              fillIntoEdit: 'query match',
              actions: [{
                hint: 'Switch to this tab',
                suggestionContents: '',
                iconPath: 'icon.png',
                a11yLabel: 'Switch to this tab',
              }],
            }),
          ],
        }));
        await microtasksFinished();

        omnibox.$.input.inputElement.dispatchEvent(
            new KeyboardEvent('keydown', {
              key: 'Tab',
              bubbles: true,
              cancelable: true,
              composed: true,
            }));
        await microtasksFinished();

        omnibox.$.input.inputElement.dispatchEvent(
            new KeyboardEvent('keydown', {
              key: 'Enter',
              bubbles: true,
              cancelable: true,
              composed: true,
            }));
        await microtasksFinished();

        await testProxy.handler.whenCalled('executeAction');
        assertEquals('', omnibox.$.input.inputElement.value);
        assertFalse(omnibox.dropdownIsVisible);
      });

  test('multiLineEnabled is initialized from loadTimeData', () => {
    assertTrue(omnibox.multiLineEnabled);
    assertTrue(omnibox.hasAttribute('multi-line-enabled'));
  });

  test(
      'updateDropdownVisibility suppresses dropdown when multiline input ' +
          'expands',
      () => {
        omnibox.result = createAutocompleteResult({
          input: 'multiline text',
          matches: [createSearchMatch()],
        });
        omnibox.dropdownIsVisible = true;

        Object.defineProperty(omnibox.$.input.inputElement, 'scrollHeight', {
          value: 64,
          configurable: true,
        });

        omnibox.updateDropdownVisibility();
        assertFalse(omnibox.dropdownIsVisible);
      });

  test('respects isFuseboxEnabled false', async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      isFuseboxEnabled: false,
      searchboxVoiceSearch: true,
      searchboxLensSearch: true,
    });
    const element = document.createElement('omnibox-everywhere-omnibox');
    document.body.appendChild(element);
    await microtasksFinished();

    assertFalse(!!element.shadowRoot.querySelector('#context'));
    assertFalse(!!element.shadowRoot.querySelector('#lensSearchButton'));
    assertTrue(!!element.shadowRoot.querySelector('#voiceSearchButton'));
  });

  test(
      'searchEngineInfo sets icon, placeholder, and mic visibility',
      async () => {
        testProxy.page.updateAimPopupEligibility(false);
        await microtasksFinished();

        // Neutral until the browser pushes the default search engine.
        assertEquals(
            '//resources/cr_components/searchbox/icons/search_cr23.svg',
            omnibox.$.input.searchboxIcon);
        assertEquals('', omnibox.$.input.placeholderText);
        assertTrue(!!omnibox.shadowRoot.querySelector('#voiceSearchButton'));

        // No default search engine hides the mic.
        omnibox.searchEngineInfo = null;
        await microtasksFinished();
        assertFalse(!!omnibox.shadowRoot.querySelector('#voiceSearchButton'));
        assertEquals('', omnibox.$.input.placeholderText);
        assertEquals(
            '//resources/cr_components/searchbox/icons/search_cr23.svg',
            omnibox.$.input.searchboxIcon);

        omnibox.searchEngineInfo = {
          placeholderText: 'Search Example or type a URL',
          iconPath: 'chrome://favicon2/?iconUrl=https%3A%2F%2Fexample.com',
          darkModeIconPath:
              'chrome://favicon2/?iconUrl=https%3A%2F%2Fexample.com',
        };
        await microtasksFinished();
        assertTrue(!!omnibox.shadowRoot.querySelector('#voiceSearchButton'));
        assertEquals(
            'Search Example or type a URL', omnibox.$.input.placeholderText);
        assertEquals(
            'chrome://favicon2/?iconUrl=https%3A%2F%2Fexample.com',
            omnibox.$.input.searchboxIcon);

        // With AI Mode available, its placeholder wins over the engine's.
        testProxy.page.updateAimPopupEligibility(true);
        await microtasksFinished();
        assertEquals(
            loadTimeData.getString('searchBoxHintAskOrType'),
            omnibox.$.input.placeholderText);
        assertEquals(
            'chrome://favicon2/?iconUrl=https%3A%2F%2Fexample.com',
            omnibox.$.input.searchboxIcon);
      });

  test(
      'updateAimPopupEligibility toggles compose button and plus button',
      async () => {
        assertTrue(!!omnibox.shadowRoot.querySelector('#composeButton'));
        assertTrue(!!omnibox.shadowRoot.querySelector('#context'));

        testProxy.page.updateAimPopupEligibility(false);
        await microtasksFinished();

        assertFalse(!!omnibox.shadowRoot.querySelector('#composeButton'));
        assertFalse(!!omnibox.shadowRoot.querySelector('#context'));
        assertTrue(!!omnibox.shadowRoot.querySelector('#voiceSearchButton'));

        testProxy.page.updateAimPopupEligibility(true);
        await microtasksFinished();

        assertTrue(!!omnibox.shadowRoot.querySelector('#composeButton'));
        assertTrue(!!omnibox.shadowRoot.querySelector('#context'));
      });

  test(
      'updateAimPopupEligibility updates dynamically when initially disabled',
      async () => {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        loadTimeData.overrideValues({
          isFuseboxEnabled: false,
          searchboxShowComposeEntrypoint: false,
          searchboxVoiceSearch: true,
          searchboxLensSearch: true,
        });
        const testOmnibox =
            document.createElement('omnibox-everywhere-omnibox');
        document.body.appendChild(testOmnibox);
        await microtasksFinished();

        assertFalse(!!testOmnibox.shadowRoot.querySelector('#composeButton'));
        assertFalse(!!testOmnibox.shadowRoot.querySelector('#context'));
        assertFalse(
            !!testOmnibox.shadowRoot.querySelector('#lensSearchButton'));

        testProxy.page.updateAimPopupEligibility(true);
        await microtasksFinished();

        assertTrue(!!testOmnibox.shadowRoot.querySelector('#composeButton'));
        assertTrue(!!testOmnibox.shadowRoot.querySelector('#context'));
        assertTrue(!!testOmnibox.shadowRoot.querySelector('#lensSearchButton'));

        testProxy.page.updateAimPopupEligibility(false);
        await microtasksFinished();

        assertFalse(!!testOmnibox.shadowRoot.querySelector('#composeButton'));
        assertFalse(!!testOmnibox.shadowRoot.querySelector('#context'));
        assertFalse(
            !!testOmnibox.shadowRoot.querySelector('#lensSearchButton'));
      });

  test(
      'pasted files do not open composebox when AI Mode is unavailable',
      async () => {
        testProxy.page.updateAimPopupEligibility(false);
        await microtasksFinished();

        let openComposeboxCalled = false;
        omnibox.addEventListener('open-composebox', () => {
          openComposeboxCalled = true;
        });

        const dataTransfer = new DataTransfer();
        dataTransfer.items.add(
            new File(['foo'], 'foo.png', {type: 'image/png'}));
        const input = omnibox.$.input;
        input.fire('searchbox-input-files-pasted', {files: dataTransfer.files});
        await microtasksFinished();

        assertFalse(openComposeboxCalled);
      });

  test(
      'dropped files do not open composebox when AI Mode is unavailable',
      async () => {
        testProxy.page.updateAimPopupEligibility(false);
        await microtasksFinished();

        let openComposeboxCalled = false;
        omnibox.addEventListener('open-composebox', () => {
          openComposeboxCalled = true;
        });

        const dataTransfer = new DataTransfer();
        dataTransfer.items.add(
            new File(['foo'], 'foo.png', {type: 'image/png'}));
        omnibox.addDroppedFiles(dataTransfer.files);
        await microtasksFinished();

        assertFalse(openComposeboxCalled);
      });

  test('allow-file-paste follows AI Mode eligibility', async () => {
    assertTrue(omnibox.$.input.allowFilePaste);

    testProxy.page.updateAimPopupEligibility(false);
    await microtasksFinished();
    assertFalse(omnibox.$.input.allowFilePaste);

    testProxy.page.updateAimPopupEligibility(true);
    await microtasksFinished();
    assertTrue(omnibox.$.input.allowFilePaste);
  });

  test(
      'allow-file-paste is off when AI Mode is unavailable at load',
      async () => {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        loadTimeData.overrideValues({isFuseboxEnabled: false});
        const testOmnibox =
            document.createElement('omnibox-everywhere-omnibox');
        document.body.appendChild(testOmnibox);
        await microtasksFinished();

        assertFalse(testOmnibox.$.input.allowFilePaste);
      });

  function dispatchFileDragEvent(target: HTMLElement, type: string): DragEvent {
    const dataTransfer = new DataTransfer();
    dataTransfer.items.add(new File(['foo'], 'foo.png', {type: 'image/png'}));
    // Blink's `new DataTransfer()` creates a copy-and-paste instance whose
    // native `dropEffect` setter is a no-op (`!IsForDragAndDrop()`), unlike the
    // drag-and-drop DataTransfer created by `DragController` during OS drags.
    // Define a writable own property so listeners can read and update it.
    Object.defineProperty(
        dataTransfer, 'dropEffect', {value: 'copy', writable: true});
    const event = new DragEvent(type, {
      bubbles: true,
      cancelable: true,
      composed: true,
      dataTransfer,
    });
    target.dispatchEvent(event);
    return event;
  }

  function getAnimatedGlow(element: OmniboxEverywhereOmniboxElement):
      SearchAnimatedGlowElement {
    const glow = element.shadowRoot.querySelector('search-animated-glow');
    assertTrue(!!glow);
    return glow;
  }

  test('drag glow is hidden when AI Mode is unavailable at load', async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({isFuseboxEnabled: false});
    const testOmnibox = document.createElement('omnibox-everywhere-omnibox');
    document.body.appendChild(testOmnibox);
    await microtasksFinished();

    const inputWrapper = testOmnibox.$.inputWrapper;
    const dragEnter = dispatchFileDragEvent(inputWrapper, 'dragenter');
    const dragOver = dispatchFileDragEvent(inputWrapper, 'dragover');
    await microtasksFinished();

    assertTrue(dragEnter.defaultPrevented);
    assertTrue(dragOver.defaultPrevented);
    assertEquals('none', dragOver.dataTransfer!.dropEffect);
    assertEquals(
        GlowAnimationState.NONE, getAnimatedGlow(testOmnibox).animationState);

    // The drop must still be handled so that it can't navigate the page.
    const drop = dispatchFileDragEvent(inputWrapper, 'drop');
    await microtasksFinished();

    assertTrue(drop.defaultPrevented);
    assertEquals(
        GlowAnimationState.NONE, getAnimatedGlow(testOmnibox).animationState);
  });

  test('glow keeps non-drag states when AI Mode is unavailable', async () => {
    testProxy.page.updateAimPopupEligibility(false);
    await microtasksFinished();

    const voiceBtn =
        omnibox.shadowRoot.querySelector<HTMLElement>('#voiceSearchButton');
    assertTrue(!!voiceBtn);
    const whenOpenVoiceSearch = eventToPromise('open-voice-search', omnibox);
    voiceBtn.click();
    await whenOpenVoiceSearch;
    await microtasksFinished();

    assertEquals(
        GlowAnimationState.LISTENING, getAnimatedGlow(omnibox).animationState);
  });

  test(
      'drag glow clears when AI Mode becomes unavailable mid-drag',
      async () => {
        const inputWrapper = omnibox.$.inputWrapper;
        const glow = getAnimatedGlow(omnibox);

        dispatchFileDragEvent(inputWrapper, 'dragenter');
        const dragOverWhileAvailable =
            dispatchFileDragEvent(inputWrapper, 'dragover');
        await microtasksFinished();
        assertEquals('copy', dragOverWhileAvailable.dataTransfer!.dropEffect);
        assertEquals(GlowAnimationState.DRAGGING, glow.animationState);

        testProxy.page.updateAimPopupEligibility(false);
        await microtasksFinished();
        assertEquals(GlowAnimationState.NONE, glow.animationState);

        const dragOverWhileUnavailable =
            dispatchFileDragEvent(inputWrapper, 'dragover');
        assertEquals('none', dragOverWhileUnavailable.dataTransfer!.dropEffect);

        const drop = dispatchFileDragEvent(inputWrapper, 'drop');
        await microtasksFinished();
        assertTrue(drop.defaultPrevented);
        assertEquals(GlowAnimationState.NONE, glow.animationState);
      });

  test('dropdownIsVisible preserves bottomControls', async () => {
    const bottomControls =
        omnibox.shadowRoot.querySelector<HTMLElement>('#bottomControls');
    assertTrue(!!bottomControls);
    assertFalse(omnibox.hasAttribute('dropdown-is-visible'));
    assertEquals('flex', window.getComputedStyle(bottomControls).display);
    assertTrue(!!omnibox.shadowRoot.querySelector('#voiceSearchButton'));
    assertTrue(!!omnibox.shadowRoot.querySelector('#lensSearchButton'));

    omnibox.dropdownIsVisible = true;
    await microtasksFinished();

    assertTrue(omnibox.hasAttribute('dropdown-is-visible'));
    assertEquals('flex', window.getComputedStyle(bottomControls).display);
    assertTrue(!!omnibox.shadowRoot.querySelector('#voiceSearchButton'));
    assertTrue(!!omnibox.shadowRoot.querySelector('#lensSearchButton'));

    omnibox.dropdownIsVisible = false;
    await microtasksFinished();

    assertFalse(omnibox.hasAttribute('dropdown-is-visible'));
    assertEquals('flex', window.getComputedStyle(bottomControls).display);
    assertTrue(!!omnibox.shadowRoot.querySelector('#voiceSearchButton'));
    assertTrue(!!omnibox.shadowRoot.querySelector('#lensSearchButton'));
  });

  test(
      'voice and lens search buttons remain visible with user input',
      async () => {
        assertTrue(!!omnibox.shadowRoot.querySelector('#voiceSearchButton'));
        assertTrue(!!omnibox.shadowRoot.querySelector('#lensSearchButton'));

        omnibox.setInputText('hello world');
        await microtasksFinished();

        assertTrue(!!omnibox.shadowRoot.querySelector('#voiceSearchButton'));
        assertTrue(!!omnibox.shadowRoot.querySelector('#lensSearchButton'));

        omnibox.dropdownIsVisible = true;
        await microtasksFinished();

        assertTrue(!!omnibox.shadowRoot.querySelector('#voiceSearchButton'));
        assertTrue(!!omnibox.shadowRoot.querySelector('#lensSearchButton'));

        omnibox.setInputText('');
        await microtasksFinished();

        assertTrue(!!omnibox.shadowRoot.querySelector('#voiceSearchButton'));
        assertTrue(!!omnibox.shadowRoot.querySelector('#lensSearchButton'));
      });

  test('balanced layout and element clearances', async () => {
    const inputWrapper = omnibox.$.inputWrapper;
    const bottomControls =
        omnibox.shadowRoot.querySelector<HTMLElement>('#bottomControls');
    assertTrue(!!bottomControls);
    const composeButton =
        omnibox.shadowRoot.querySelector<HTMLElement>('#composeButton');
    assertTrue(!!composeButton);
    const profileIcon = omnibox.$.profileIcon;

    // When dropdown is closed, omnibox renders as a 1-line pill with inline
    // voice/lens controls and no compose/plus buttons, with no initial-mount
    // animations running.
    assertEquals(0, omnibox.shadowRoot.getAnimations().length);
    assertEquals('none', window.getComputedStyle(bottomControls).animationName);

    const collapsedWrapperStyle = window.getComputedStyle(inputWrapper);
    const collapsedBeforeStyle =
        window.getComputedStyle(inputWrapper, '::before');
    const animatedGlow =
        omnibox.shadowRoot.querySelector<HTMLElement>('search-animated-glow')!;
    assertTrue(!!animatedGlow);
    const collapsedGlowStyle = window.getComputedStyle(animatedGlow);
    assertEquals('22px', collapsedBeforeStyle.borderRadius);
    assertEquals('22px', collapsedGlowStyle.borderRadius);
    assertEquals('0px', collapsedBeforeStyle.left);
    assertEquals('0px', collapsedGlowStyle.left);
    assertEquals('0px', collapsedBeforeStyle.top);
    assertEquals(
        '220ms',
        collapsedWrapperStyle.getPropertyValue('--loomnibox-animation-duration')
            .trim());
    assertEquals('44px', collapsedWrapperStyle.height);
    assertEquals('8px', collapsedWrapperStyle.marginTop);
    assertEquals('0px', collapsedWrapperStyle.paddingTop);
    assertEquals('none', window.getComputedStyle(composeButton).display);
    assertEquals('8px', window.getComputedStyle(bottomControls).top);
    assertEquals('8px', window.getComputedStyle(profileIcon).top);
    const collapsedProfileTop = profileIcon.getBoundingClientRect().top;

    // When dropdown is visible, bottomControls and composeButton are shown.
    omnibox.dropdownIsVisible = true;
    await microtasksFinished();

    assertTrue(omnibox.shadowRoot.getAnimations().length > 0);
    assertEquals(0, profileIcon.getAnimations().length);

    const bottomControlsStyle = window.getComputedStyle(bottomControls);
    assertEquals('none', bottomControlsStyle.animationName);
    assertEquals(0, bottomControls.getAnimations().length);
    assertEquals('block', window.getComputedStyle(omnibox.$.matches).display);
    assertEquals(
        'loomniboxDropdownExpand',
        window.getComputedStyle(omnibox.$.matches).animationName);
    assertEquals('none', window.getComputedStyle(composeButton).animationName);
    assertEquals(0, composeButton.getAnimations().length);
    assertEquals(
        '9px',
        window.getComputedStyle(inputWrapper)
            .getPropertyValue('--cr-searchbox-icon-left-position')
            .trim());
    assertEquals(
        '16px',
        window.getComputedStyle(inputWrapper)
            .getPropertyValue('--cr-searchbox-match-padding-inline-start')
            .trim());

    omnibox.shadowRoot.getAnimations().forEach(a => a.finish());
    const wrapperStyle = window.getComputedStyle(inputWrapper);
    const expandedBeforeStyle =
        window.getComputedStyle(inputWrapper, '::before');
    assertEquals('16px', expandedBeforeStyle.borderRadius);
    assertEquals('16px', window.getComputedStyle(animatedGlow).borderRadius);
    assertEquals('-7px', expandedBeforeStyle.left);
    assertEquals('-7px', window.getComputedStyle(animatedGlow).left);
    assertEquals('0px', expandedBeforeStyle.top);
    assertEquals(
        '340ms',
        wrapperStyle.getPropertyValue('--loomnibox-animation-duration').trim());
    assertEquals('0px', wrapperStyle.marginTop);
    assertEquals('6px', wrapperStyle.paddingTop);
    assertEquals('4px', bottomControlsStyle.paddingTop);
    assertEquals('12px', bottomControlsStyle.paddingBottom);
    assertEquals('5px', bottomControlsStyle.paddingInlineStart);
    assertEquals('16px', bottomControlsStyle.paddingInlineEnd);
    assertEquals(
        '36px', window.getComputedStyle(composeButton).marginInlineEnd);
    assertEquals('16px', window.getComputedStyle(profileIcon).top);
    assertEquals(collapsedProfileTop, profileIcon.getBoundingClientRect().top);

    // Collapsing back from expanded to 1-line pill transitions
    // #inputWrapper::before without animating #bottomControls while keeping
    // #profileIcon stationary.
    omnibox.dropdownIsVisible = false;
    await microtasksFinished();
    assertEquals('none', window.getComputedStyle(omnibox.$.matches).display);
    assertTrue(omnibox.shadowRoot.getAnimations().length > 0);
    assertEquals(0, profileIcon.getAnimations().length);
    assertEquals(0, bottomControls.getAnimations().length);
    assertEquals('none', window.getComputedStyle(bottomControls).animationName);
    omnibox.shadowRoot.getAnimations().forEach(a => a.finish());
    assertEquals(
        '22px', window.getComputedStyle(inputWrapper, '::before').borderRadius);
    assertEquals('8px', window.getComputedStyle(profileIcon).top);
    assertEquals(collapsedProfileTop, profileIcon.getBoundingClientRect().top);

    // When dropdown is hidden while user input is present (e.g. in multiline
    // mode), the expanded layout and plus menu remain visible.
    const contextualEntrypoint = omnibox.shadowRoot.querySelector<HTMLElement>(
        '.contextualEntrypointContainer');
    assertTrue(!!contextualEntrypoint);
    omnibox.setInputText('multiline query');
    omnibox.dropdownIsVisible = false;
    await microtasksFinished();
    omnibox.shadowRoot.getAnimations().forEach(a => a.finish());

    assertEquals(
        '16px', window.getComputedStyle(inputWrapper, '::before').borderRadius);
    assertNotEquals('none', window.getComputedStyle(composeButton).display);
    assertNotEquals(
        'none', window.getComputedStyle(contextualEntrypoint).display);
  });

  test('profile icon follows the action buttons in tab order', () => {
    // Tab order follows the DOM. In the 1-line pill, the voice, Lens, and
    // overflow buttons render before the trailing profile icon.
    const tabStops = [
      '#input',
      '#voiceSearchButton',
      '#lensSearchButton',
      '#overflowMenuButton',
      '#profileIcon',
    ].map(selector => omnibox.shadowRoot.querySelector(selector));
    for (let i = 1; i < tabStops.length; i++) {
      const previous = tabStops[i - 1];
      const next = tabStops[i];
      assertTrue(!!previous);
      assertTrue(!!next);
      assertTrue(
          (previous.compareDocumentPosition(next) &
           Node.DOCUMENT_POSITION_FOLLOWING) !== 0,
          `#${previous.id} should precede #${next.id}`);
    }
  });

  test(
      'clicking lens button calls showScreenshotMenu and sets ' +
          'isScreenshotMenuOpen',
      async () => {
        const lensButton =
            omnibox.shadowRoot.querySelector<HTMLElement>('#lensSearchButton');
        assertTrue(!!lensButton);
        assertFalse(omnibox.isScreenshotMenuOpen);

        lensButton.click();
        await microtasksFinished();

        assertTrue(omnibox.isScreenshotMenuOpen);
        const lensContainer = omnibox.shadowRoot.querySelector(
            '.searchbox-icon-button-container.lens');
        assertTrue(
            !!lensContainer && lensContainer.classList.contains('menu-open'));

        assertEquals(1, testProxy.handler.getCallCount('showScreenshotMenu'));
        const args = testProxy.handler.getArgs('showScreenshotMenu')[0];
        assertTrue(args !== undefined);

        testProxy.page.onScreenshotMenuClosed();
        await microtasksFinished();

        assertFalse(omnibox.isScreenshotMenuOpen);
        assertFalse(lensContainer.classList.contains('menu-open'));
      });

  async function clickingLensButtonOmniboxUnboundedMenuTest() {
    omnibox.omniboxEverywhereUnboundedEnabled = true;
    await microtasksFinished();

    const lensButton =
        omnibox.shadowRoot.querySelector<HTMLElement>('#lensSearchButton')!;
    assertTrue(!!lensButton);
    assertFalse(omnibox.isScreenshotMenuOpen);

    lensButton.click();
    await microtasksFinished();

    assertTrue(omnibox.isScreenshotMenuOpen);
    const menu = omnibox.shadowRoot.querySelector<CrActionMenuElement>(
        '#screenshotMenu')!;
    assertTrue(!!menu);
    assertTrue(menu.open);
    assertTrue(menu.getDialog().hasAttribute('unbounded'));
    // Opening the screenshot menu in the 1-line collapsed pill state must
    // keep the omnibox collapsed rather than expanding to 2-line mode.
    assertFalse(omnibox.hasAttribute('has-expanded'));
    const composeButton =
        omnibox.shadowRoot.querySelector<HTMLElement>('#composeButton')!;
    assertEquals('none', getComputedStyle(composeButton).display);
    const menuTitle = menu.querySelector<HTMLElement>('.menu-title')!;
    assertEquals('11px', getComputedStyle(menuTitle).fontSize);
    const menuItem = menu.querySelector<HTMLElement>('.dropdown-item')!;
    assertEquals('13px', getComputedStyle(menuItem).fontSize);
    assertEquals('32px', getComputedStyle(menuItem).height);
    // Verify #screenshotMenu resolves dark-mode-compatible color tokens.
    omnibox.style.setProperty(
        '--color-new-tab-page-background', 'rgb(60, 60, 60)');
    omnibox.style.setProperty('--color-sys-on-surface', 'rgb(227, 227, 227)');
    const menuStyle = getComputedStyle(menu);
    assertEquals(
        'rgb(60, 60, 60)',
        menuStyle.getPropertyValue('--cr-menu-background-color').trim());
    assertEquals(
        'rgb(227, 227, 227)',
        menuStyle.getPropertyValue('--cr-primary-text-color').trim());

    // Clicking lens button again toggles the unbounded menu closed.
    const toggleClosePromise = eventToPromise('close', menu);
    lensButton.click();
    await toggleClosePromise;
    await microtasksFinished();
    assertFalse(omnibox.isScreenshotMenuOpen);
    assertFalse(menu.open);

    // Pointerdown on lens button while open followed by unbounded menu
    // light-dismiss suppresses reopening on click.
    lensButton.click();
    await microtasksFinished();
    assertTrue(menu.open);
    lensButton.dispatchEvent(new PointerEvent('pointerdown', {
      bubbles: true,
      composed: true,
      button: 0,
    }));
    const closePromise = eventToPromise('close', menu);
    menu.close();
    await closePromise;
    await microtasksFinished();
    assertFalse(omnibox.isScreenshotMenuOpen);
    lensButton.click();
    await microtasksFinished();
    assertFalse(omnibox.isScreenshotMenuOpen);
    assertFalse(menu.open);

    // Reopen and verify Entire Screen, Window, and Region capture actions.
    lensButton.click();
    await microtasksFinished();
    const fullscreenBtn = omnibox.shadowRoot.querySelector<HTMLButtonElement>(
        '#screenshotFullscreen')!;
    assertTrue(!!fullscreenBtn);
    assertFalse(fullscreenBtn.disabled);
    fullscreenBtn.click();
    await microtasksFinished();
    assertEquals(1, testProxy.handler.getCallCount('startScreenshare'));
    assertEquals(true, testProxy.handler.getArgs('startScreenshare')[0]);
    assertFalse(omnibox.isScreenshotMenuOpen);

    lensButton.click();
    await microtasksFinished();
    const windowBtn = omnibox.shadowRoot.querySelector<HTMLButtonElement>(
        '#screenshotWindow')!;
    windowBtn.click();
    await microtasksFinished();
    assertEquals(2, testProxy.handler.getCallCount('startScreenshare'));
    assertEquals(false, testProxy.handler.getArgs('startScreenshare')[1]);

    lensButton.click();
    await microtasksFinished();
    const regionBtn = omnibox.shadowRoot.querySelector<HTMLButtonElement>(
        '#screenshotRegion')!;
    regionBtn.click();
    await microtasksFinished();
    assertEquals(1, testProxy.handler.getCallCount('captureRegionScreenshot'));

    // Verify items become disabled when InputType.kLensImage is disabled.
    testProxy.page.onInputStateChanged({
      ...createDefaultInputState(),
      disabledInputTypes: [InputType.kLensImage],
    });
    await testProxy.page.$.flushForTesting();
    await microtasksFinished();
    lensButton.click();
    await microtasksFinished();
    assertTrue(fullscreenBtn.disabled);
    assertTrue(windowBtn.disabled);
    assertTrue(regionBtn.disabled);

    // Verify visibilitychange (document.hidden) closes #screenshotMenu.
    const origHidden =
        Object.getOwnPropertyDescriptor(Document.prototype, 'hidden');
    Object.defineProperty(document, 'hidden', {
      configurable: true,
      get: () => true,
    });
    try {
      document.dispatchEvent(new Event('visibilitychange'));
      await microtasksFinished();
      assertFalse(omnibox.isScreenshotMenuOpen);
      assertFalse(menu.open);
    } finally {
      if (origHidden) {
        Object.defineProperty(document, 'hidden', origHidden);
      } else {
        delete (document as unknown as Record<string, unknown>)['hidden'];
      }
    }
  }

  // <if expr="is_macosx or is_win">
  // TODO(crbug.com/593090256): Flaky on Mac and Windows.
  test.skip(
      'clicking lens button opens unbounded screenshotMenu and invokes ' +
          'screenshare and region capture when unbounded menu enabled',
      clickingLensButtonOmniboxUnboundedMenuTest);
  // </if>
  // <if expr="not (is_macosx or is_win)">
  test(
      'clicking lens button opens unbounded screenshotMenu and invokes ' +
          'screenshare and region capture when unbounded menu enabled',
      clickingLensButtonOmniboxUnboundedMenuTest);
  // </if>

  test('clicking lens button hides lens IPH help bubble', async () => {
    let hideCalledWith = '';
    const originalHideHelpBubble = omnibox.hideHelpBubble.bind(omnibox);
    omnibox.hideHelpBubble = (nativeId: string) => {
      hideCalledWith = nativeId;
      return originalHideHelpBubble(nativeId);
    };

    const lensButton =
        omnibox.shadowRoot.querySelector<HTMLElement>('#lensSearchButton');
    assertTrue(!!lensButton);

    lensButton.click();
    await microtasksFinished();

    assertEquals('kOmniboxEverywhereLensButtonElementId', hideCalledWith);
  });

  test(
      'showing lens help bubble updates active state and suppresses focus ring',
      async () => {
        const lensContainer = omnibox.shadowRoot.querySelector(
            '.searchbox-icon-button-container.lens')!;
        assertTrue(!!lensContainer);
        assertFalse(lensContainer.classList.contains('help-bubble-open'));
        assertFalse(omnibox.isLensHelpBubbleShowing);

        omnibox.showHelpBubble({
          id: {
            nativeIdentifier: 'kOmniboxEverywhereLensButtonElementId',
            secondaryIdentifier: '0',
          },
          closeButtonAltText: 'Close',
          position: HelpBubbleArrowPosition.BOTTOM_CENTER,
          bodyText: 'Lens Help',
          bodyIconName: null,
          bodyIconAltText: '',
          buttons: [],
          focusOnShowHint: null,
          titleText: null,
          progress: null,
          timeout: null,
        });
        await microtasksFinished();

        assertTrue(omnibox.isLensHelpBubbleShowing);
        assertTrue(lensContainer.classList.contains('help-bubble-open'));

        // When virtually focused with help bubble open, the focus ring is
        // suppressed.
        lensContainer.setAttribute('has-virtual-focus', '');
        assertEquals('none', window.getComputedStyle(lensContainer).boxShadow);

        omnibox.hideHelpBubble('kOmniboxEverywhereLensButtonElementId');
        await microtasksFinished();

        assertFalse(omnibox.isLensHelpBubbleShowing);
        assertFalse(lensContainer.classList.contains('help-bubble-open'));
        // Once the help bubble is closed, virtual focus applies the focus ring.
        assertNotEquals(
            'none', window.getComputedStyle(lensContainer).boxShadow);
      });

  test(
      'lens help bubble unregisters when lens button hides and re-registers ' +
          'when restored',
      async () => {
        const bubbleParams = {
          id: {
            nativeIdentifier: 'kOmniboxEverywhereLensButtonElementId',
            secondaryIdentifier: '0',
          },
          closeButtonAltText: 'Close',
          position: HelpBubbleArrowPosition.BOTTOM_CENTER,
          bodyText: 'Lens Help',
          bodyIconName: null,
          bodyIconAltText: '',
          buttons: [],
          focusOnShowHint: null,
          titleText: null,
          progress: null,
          timeout: null,
        };

        assertTrue(
            omnibox.canShowHelpBubble('kOmniboxEverywhereLensButtonElementId'));
        omnibox.showHelpBubble(bubbleParams);
        await microtasksFinished();
        assertTrue(omnibox.isLensHelpBubbleShowing);

        // Switching to a non-Google DSE / disabling fusebox removes
        // `#lensSearchButton`. Hide any active bubble and unregister the
        // detached anchor so subsequent promo triggers don't attach into
        // detached DOM.
        testProxy.page.updateAimPopupEligibility(false);
        await microtasksFinished();

        assertEquals(
            null, omnibox.shadowRoot.querySelector('#lensSearchButton'));
        assertFalse(omnibox.isLensHelpBubbleShowing);
        assertFalse(
            omnibox.canShowHelpBubble('kOmniboxEverywhereLensButtonElementId'));

        // Restoring eligibility re-inserts `#lensSearchButton` and re-registers
        // the live button so showing the help bubble succeeds.
        testProxy.page.updateAimPopupEligibility(true);
        await microtasksFinished();

        const restoredLensButton =
            omnibox.shadowRoot.querySelector<HTMLElement>('#lensSearchButton');
        assertTrue(!!restoredLensButton);
        assertTrue(
            omnibox.canShowHelpBubble('kOmniboxEverywhereLensButtonElementId'));
        omnibox.showHelpBubble(bubbleParams);
        await microtasksFinished();
        assertTrue(omnibox.isLensHelpBubbleShowing);
        assertEquals(
            restoredLensButton,
            omnibox
                .getHelpBubbleForTesting(
                    'kOmniboxEverywhereLensButtonElementId')
                ?.getAnchorElement());

        omnibox.hideHelpBubble('kOmniboxEverywhereLensButtonElementId');
      });

  test(
      'clicking lens button again toggles it off without calling ' +
          'showScreenshotMenu again',
      async () => {
        const lensButton =
            omnibox.shadowRoot.querySelector<HTMLElement>('#lensSearchButton');
        assertTrue(!!lensButton);
        assertFalse(omnibox.isScreenshotMenuOpen);

        lensButton.click();
        await microtasksFinished();

        assertTrue(omnibox.isScreenshotMenuOpen);
        assertEquals(1, testProxy.handler.getCallCount('showScreenshotMenu'));

        lensButton.click();
        await microtasksFinished();

        assertFalse(omnibox.isScreenshotMenuOpen);
        assertEquals(1, testProxy.handler.getCallCount('showScreenshotMenu'));
      });

  test(
      'pointerdown on lens button while open suppresses reopening on click ' +
          'even after onScreenshotMenuClosed',
      async () => {
        const lensButton =
            omnibox.shadowRoot.querySelector<HTMLElement>('#lensSearchButton');
        assertTrue(!!lensButton);

        lensButton.click();
        await microtasksFinished();
        assertTrue(omnibox.isScreenshotMenuOpen);
        assertEquals(1, testProxy.handler.getCallCount('showScreenshotMenu'));

        lensButton.dispatchEvent(new PointerEvent('pointerdown', {
          bubbles: true,
          composed: true,
          button: 0,
        }));
        testProxy.page.onScreenshotMenuClosed();
        await microtasksFinished();
        assertFalse(omnibox.isScreenshotMenuOpen);

        lensButton.click();
        await microtasksFinished();

        assertFalse(omnibox.isScreenshotMenuOpen);
        assertEquals(1, testProxy.handler.getCallCount('showScreenshotMenu'));
      });

  test(
      'non-primary pointerdown on lens button does not suppress reopening',
      async () => {
        const lensButton =
            omnibox.shadowRoot.querySelector<HTMLElement>('#lensSearchButton');
        assertTrue(!!lensButton);

        lensButton.click();
        await microtasksFinished();
        assertTrue(omnibox.isScreenshotMenuOpen);
        assertEquals(1, testProxy.handler.getCallCount('showScreenshotMenu'));

        lensButton.dispatchEvent(new PointerEvent('pointerdown', {
          bubbles: true,
          composed: true,
          button: 2,
        }));
        testProxy.page.onScreenshotMenuClosed();
        await microtasksFinished();
        assertFalse(omnibox.isScreenshotMenuOpen);

        lensButton.click();
        await microtasksFinished();

        assertTrue(omnibox.isScreenshotMenuOpen);
        assertEquals(2, testProxy.handler.getCallCount('showScreenshotMenu'));
      });

  test('pointercancel on lens button resets suppression', async () => {
    const lensButton =
        omnibox.shadowRoot.querySelector<HTMLElement>('#lensSearchButton');
    assertTrue(!!lensButton);

    lensButton.click();
    await microtasksFinished();
    assertTrue(omnibox.isScreenshotMenuOpen);
    assertEquals(1, testProxy.handler.getCallCount('showScreenshotMenu'));

    lensButton.dispatchEvent(new PointerEvent('pointerdown', {
      bubbles: true,
      composed: true,
      button: 0,
    }));
    lensButton.dispatchEvent(new PointerEvent('pointercancel', {
      bubbles: true,
      composed: true,
    }));
    testProxy.page.onScreenshotMenuClosed();
    await microtasksFinished();
    assertFalse(omnibox.isScreenshotMenuOpen);

    lensButton.click();
    await microtasksFinished();

    assertTrue(omnibox.isScreenshotMenuOpen);
    assertEquals(2, testProxy.handler.getCallCount('showScreenshotMenu'));
  });

  test(
      'stepCyclesSelection returns false to cycle within popup like Omnibox',
      () => {
        const match = createSearchMatch();
        const result = createAutocompleteResult({matches: [match]});
        const selection = {
          line: 0,
          state: SelectionLineState.kNormal,
          actionIndex: 0,
        };

        assertFalse(omnibox.stepCyclesSelection(
            result, selection, SelectionDirection.kForward,
            SelectionStep.kStateOrLine));
        assertFalse(omnibox.stepCyclesSelection(
            result, selection, SelectionDirection.kBackward,
            SelectionStep.kStateOrLine));
      });

  test('showContextEntrypoint reflects isFuseboxEnabled', async () => {
    assertTrue(omnibox.showContextEntrypoint);

    testProxy.page.updateAimPopupEligibility(false);
    await microtasksFinished();

    assertFalse(omnibox.showContextEntrypoint);
  });

  // The label last passed to the input's `setSelectionA11yLabel()`, i.e. the
  // selection screen readers were last told about.
  let selectionA11yLabel: string = '';

  async function createOmniboxWithProfilePicker() {
    loadTimeData.overrideValues({omniboxEverywhereProfilePickerEnabled: true});
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    omnibox = document.createElement('omnibox-everywhere-omnibox');
    document.body.appendChild(omnibox);
    await microtasksFinished();
    selectionA11yLabel = '';
    const input = omnibox.$.input;
    const setSelectionA11yLabel = input.setSelectionA11yLabel.bind(input);
    input.setSelectionA11yLabel = (label: string) => {
      selectionA11yLabel = label;
      setSelectionA11yLabel(label);
    };
  }

  async function showDropdownWithVirtualFocus(matches: AutocompleteMatch[]) {
    omnibox.dropdownIsVisible = true;
    omnibox.activeQueryId = 0;
    testProxy.page.autocompleteResultChanged(createAutocompleteResult({
      queryId: 0,
      input: 'query',
      matches,
    }));
    await microtasksFinished();
  }

  function dispatchKeyOnInput(init: KeyboardEventInit): KeyboardEvent {
    const keyEvent = new KeyboardEvent('keydown', {
      ...init,
      bubbles: true,
      composed: true,
      cancelable: true,
    });
    omnibox.$.input.inputElement.dispatchEvent(keyEvent);
    return keyEvent;
  }

  async function dispatchTab(shiftKey: boolean = false) {
    const tabEvent = dispatchKeyOnInput({key: 'Tab', shiftKey});
    await microtasksFinished();
    assertTrue(tabEvent.defaultPrevented);
  }

  test(
      'Tab and Shift+Tab navigate across AIM, profile, contextual entrypoint ' +
          '(+), voice search, lens search, and back to input when dropdown ' +
          'is visible',
      async () => {
        await createOmniboxWithProfilePicker();
        const profileContainer = omnibox.$.profileIcon.$.profileContainer;
        assertEquals(0, profileContainer.tabIndex);
        await showDropdownWithVirtualFocus(
            [createSearchMatch({allowedToBeDefaultMatch: true})]);

        // Like the other input row buttons, the profile button leaves the
        // native Tab order while virtual focus handles Tab.
        assertEquals(-1, profileContainer.tabIndex);
        assertEquals(0, omnibox.selection.line);
        assertEquals(SelectionLineState.kNormal, omnibox.selection.state);

        const entrypoint =
            omnibox.shadowRoot.querySelector<ContextualEntrypointButtonElement>(
                '#context')!;
        const voiceContainer = omnibox.shadowRoot.querySelector<HTMLElement>(
            '.searchbox-icon-button-container.voice')!;
        const lensContainer = omnibox.shadowRoot.querySelector<HTMLElement>(
            '.searchbox-icon-button-container.lens')!;
        const profileIcon = omnibox.$.profileIcon;
        const profileRing = () =>
            window.getComputedStyle(profileIcon.$.profileContainer).boxShadow;

        // Tab 1 -> AIM button.
        await dispatchTab();
        assertEquals(
            SelectionLineState.kFocusedButtonAim, omnibox.selection.state);
        assertFalse(profileIcon.hasAttribute('has-virtual-focus'));

        // Tab 2 -> Profile button, which ends the input row.
        await dispatchTab();
        assertEquals(
            SelectionLineState.kFocusedButtonProfile, omnibox.selection.state);
        assertTrue(profileIcon.hasAttribute('has-virtual-focus'));
        assertNotEquals('none', profileRing());
        assertEquals(
            'Chrome profile Test Profile test@example.com', selectionA11yLabel);

        // Tab 3 -> Contextual entrypoint (+) button.
        await dispatchTab();
        assertEquals(
            SelectionLineState.kFocusedButtonContextEntrypoint,
            omnibox.selection.state);
        assertTrue(entrypoint.hasVirtualFocus);
        assertFalse(profileIcon.hasAttribute('has-virtual-focus'));
        assertEquals('none', profileRing());
        assertFalse(voiceContainer.hasAttribute('has-virtual-focus'));
        assertFalse(lensContainer.hasAttribute('has-virtual-focus'));

        // Tab 4 -> Voice search (Mic) button.
        await dispatchTab();
        assertEquals(
            SelectionLineState.kFocusedButtonVoiceSearch,
            omnibox.selection.state);
        assertFalse(entrypoint.hasVirtualFocus);
        assertTrue(voiceContainer.hasAttribute('has-virtual-focus'));
        assertFalse(lensContainer.hasAttribute('has-virtual-focus'));

        // Tab 5 -> Lens search button.
        await dispatchTab();
        assertEquals(
            SelectionLineState.kFocusedButtonLensSearch,
            omnibox.selection.state);
        assertFalse(entrypoint.hasVirtualFocus);
        assertFalse(voiceContainer.hasAttribute('has-virtual-focus'));
        assertTrue(lensContainer.hasAttribute('has-virtual-focus'));

        // Tab 6 -> Wraps back to default match / search input (line 0).
        await dispatchTab();
        assertEquals(0, omnibox.selection.line);
        assertEquals(SelectionLineState.kNormal, omnibox.selection.state);
        assertFalse(lensContainer.hasAttribute('has-virtual-focus'));

        // Shift+Tab 1 -> Back to Lens search button.
        await dispatchTab(/*shiftKey=*/ true);
        assertEquals(
            SelectionLineState.kFocusedButtonLensSearch,
            omnibox.selection.state);
        assertTrue(lensContainer.hasAttribute('has-virtual-focus'));

        // Shift+Tab 2 -> Back to Voice search (Mic) button.
        await dispatchTab(/*shiftKey=*/ true);
        assertEquals(
            SelectionLineState.kFocusedButtonVoiceSearch,
            omnibox.selection.state);
        assertTrue(voiceContainer.hasAttribute('has-virtual-focus'));

        // Shift+Tab 3 -> Back to Contextual entrypoint (+) button.
        await dispatchTab(/*shiftKey=*/ true);
        assertEquals(
            SelectionLineState.kFocusedButtonContextEntrypoint,
            omnibox.selection.state);
        assertTrue(entrypoint.hasVirtualFocus);

        // Shift+Tab 4 -> Back to Profile button.
        await dispatchTab(/*shiftKey=*/ true);
        assertEquals(
            SelectionLineState.kFocusedButtonProfile, omnibox.selection.state);
        assertTrue(profileIcon.hasAttribute('has-virtual-focus'));
        assertFalse(entrypoint.hasVirtualFocus);

        // Shift+Tab 5 -> Back to AIM button.
        await dispatchTab(/*shiftKey=*/ true);
        assertEquals(
            SelectionLineState.kFocusedButtonAim, omnibox.selection.state);
        assertFalse(profileIcon.hasAttribute('has-virtual-focus'));
      });

  test(
      'Enter on virtually focused contextual entrypoint triggers ' +
          'showContextActionMenu',
      async () => {
        await showDropdownWithVirtualFocus([createSearchMatch()]);

        omnibox.setSelection({
          line: -1,
          state: SelectionLineState.kFocusedButtonContextEntrypoint,
          actionIndex: 0,
        });
        await microtasksFinished();

        const enterEvent = dispatchKeyOnInput({key: 'Enter'});
        await microtasksFinished();

        assertTrue(enterEvent.defaultPrevented);
        const args =
            await testEverywhereHandler.whenCalled('showContextActionMenu');
        assertTrue(args !== undefined);
      });

  test(
      'singleLineOnInlineAutocomplete keeps input single line ' +
          'with inline autocompletion',
      async () => {
        omnibox.multiLineEnabled = true;
        await omnibox.updateComplete;
        await omnibox.$.input.updateComplete;

        assertTrue(omnibox.singleLineOnInlineAutocomplete);
        assertTrue(omnibox.$.input.singleLineOnInlineAutocomplete);

        omnibox.$.input.setInput({text: 'm', inline: 'essages.google.com'});
        await omnibox.$.input.updateComplete;

        assertTrue(omnibox.$.input.hasAttribute('force-single-line'));
        assertFalse(omnibox.$.input.isMultiline());

        omnibox.result = createAutocompleteResult({
          input: 'm',
          matches: [createSearchMatch({
            allowedToBeDefaultMatch: true,
            inlineAutocompletion: 'essages.google.com',
          })],
        });
        omnibox.dropdownIsVisible = true;

        omnibox.updateDropdownVisibility();
        assertTrue(omnibox.dropdownIsVisible);
      });

  test(
      'singleLineAutocomplete preserves single line and dropdown on arrow down',
      async () => {
        assertTrue(omnibox.singleLineOnInlineAutocomplete);
        assertTrue(omnibox.$.input.singleLineOnInlineAutocomplete);

        omnibox.activeQueryId = 0;
        omnibox.onAutocompleteResultChanged(createAutocompleteResult({
          queryId: 0,
          input: 'query',
          matches: [
            createSearchMatch({
              allowedToBeDefaultMatch: true,
              fillIntoEdit: 'query',
            }),
            createSearchMatch({
              allowedToBeDefaultMatch: false,
              fillIntoEdit: 'query with a very long second suggestion text',
            }),
          ],
        }));
        await microtasksFinished();

        omnibox.$.input.inputElement.focus();
        const arrowDownEvent = new KeyboardEvent('keydown', {
          key: 'ArrowDown',
          bubbles: true,
          cancelable: true,
          composed: true,
        });
        omnibox.$.input.inputElement.dispatchEvent(arrowDownEvent);
        await microtasksFinished();
        await omnibox.updateComplete;
        await omnibox.$.input.updateComplete;

        assertTrue(omnibox.$.input.hasAttribute('force-single-line'));
        assertFalse(omnibox.$.input.isMultiline());
        assertTrue(omnibox.dropdownIsVisible);
      });

  test(
      'Enter on virtually focused voice and lens buttons activates them',
      async () => {
        await showDropdownWithVirtualFocus([createSearchMatch()]);

        let voiceSearchDispatched = false;
        omnibox.addEventListener('open-voice-search', () => {
          voiceSearchDispatched = true;
        });

        omnibox.setSelection({
          line: -1,
          state: SelectionLineState.kFocusedButtonVoiceSearch,
          actionIndex: 0,
        });
        await microtasksFinished();

        const enterVoiceEvent = dispatchKeyOnInput({key: 'Enter'});
        await microtasksFinished();

        assertTrue(enterVoiceEvent.defaultPrevented);
        assertTrue(voiceSearchDispatched);

        omnibox.setSelection({
          line: -1,
          state: SelectionLineState.kFocusedButtonLensSearch,
          actionIndex: 0,
        });
        await microtasksFinished();

        const enterLensEvent = dispatchKeyOnInput({key: 'Enter'});
        await microtasksFinished();

        assertTrue(enterLensEvent.defaultPrevented);
        assertEquals(1, testProxy.handler.getCallCount('showScreenshotMenu'));
      });

  test('profile button virtual focus placement and picker gating', async () => {
    const defaultMatch = createSearchMatch({allowedToBeDefaultMatch: true});
    const match = createSearchMatch();
    const getStates = (matches: AutocompleteMatch[]) => {
      return omnibox.getAvailableSelections(createAutocompleteResult({matches}))
          .map(s => [s.line, s.state]);
    };

    // Omitted when the profile picker is disabled.
    assertFalse(getStates([defaultMatch]).some(([, state]) => {
      return state === SelectionLineState.kFocusedButtonProfile;
    }));

    await createOmniboxWithProfilePicker();
    const profile = [-1, SelectionLineState.kFocusedButtonProfile];
    const context = [-1, SelectionLineState.kFocusedButtonContextEntrypoint];
    const voice = [-1, SelectionLineState.kFocusedButtonVoiceSearch];
    const lens = [-1, SelectionLineState.kFocusedButtonLensSearch];

    // Ends the input row right after AI Mode, before dropdown suggestions.
    assertDeepEquals(
        [
          [0, SelectionLineState.kNormal],
          [0, SelectionLineState.kFocusedButtonAim],
          profile,
          [1, SelectionLineState.kNormal],
          context,
          voice,
          lens,
        ],
        getStates([defaultMatch, match]));

    // Moves after suggestions when AI Mode is not selectable (e.g.
    // keyword chip), so the first Tab from the input still enters keyword
    // mode.
    const keywordMatch = createSearchMatch({
      allowedToBeDefaultMatch: true,
      keywordModel: createMatchKeywordModel({type: KeywordType.kChip}),
    });
    assertDeepEquals(
        [
          [0, SelectionLineState.kNormal],
          [0, SelectionLineState.kKeywordMode],
          [1, SelectionLineState.kNormal],
          profile,
          context,
          voice,
          lens,
        ],
        getStates([keywordMatch, match]));

    // Falls back before mic when both AI Mode and `+` are absent.
    testProxy.page.updateAimPopupEligibility(false);
    await testProxy.page.$.flushForTesting();
    await microtasksFinished();
    assertDeepEquals(
        [
          [0, SelectionLineState.kNormal],
          [1, SelectionLineState.kNormal],
          profile,
          voice,
        ],
        getStates([defaultMatch, match]));

    // Re-enable AI Mode and verify the first Tab from the input still
    // enters keyword mode rather than focusing the profile button.
    testProxy.page.updateAimPopupEligibility(true);
    await testProxy.page.$.flushForTesting();
    await showDropdownWithVirtualFocus([keywordMatch, match]);
    await dispatchTab();
    assertEquals(SelectionLineState.kKeywordMode, omnibox.selection.state);
    assertEquals(1, testProxy.handler.getCallCount('activateKeyword'));
  });

  test(
      'Enter on virtually focused profile button opens menu and restores ' +
          'input focus on close',
      async () => {
        await createOmniboxWithProfilePicker();
        const profileIcon = omnibox.$.profileIcon;
        const closeMenu = async () => {
          const closed = eventToPromise('close', profileIcon);
          profileIcon.$.profileMenu.close();
          await closed;
        };

        // While collapsed, closing the menu leaves focus on the profile button.
        profileIcon.$.profileContainer.focus();
        profileIcon.$.profileContainer.click();
        await microtasksFinished();
        await closeMenu();
        assertEquals(profileIcon.$.profileContainer, getDeepActiveElement());

        // While expanded, closing a clicked menu returns focus to the input
        // without announcing the profile button.
        await showDropdownWithVirtualFocus(
            [createSearchMatch({allowedToBeDefaultMatch: true})]);
        profileIcon.$.profileContainer.focus();
        profileIcon.$.profileContainer.click();
        await microtasksFinished();
        await closeMenu();
        assertEquals(omnibox.$.input.inputElement, getDeepActiveElement());
        assertEquals('', selectionA11yLabel);

        // Enter on the virtually focused profile button opens the menu without
        // navigating, and closing it restores input focus and re-narrates.
        omnibox.setSelection({
          line: -1,
          state: SelectionLineState.kFocusedButtonProfile,
          actionIndex: 0,
        });
        await microtasksFinished();
        const enterEvent = dispatchKeyOnInput({key: 'Enter'});
        await microtasksFinished();
        assertTrue(enterEvent.defaultPrevented);
        assertTrue(profileIcon.$.profileMenu.open);
        assertEquals(
            0, testProxy.handler.getCallCount('openAutocompleteMatch'));

        await closeMenu();
        assertEquals(omnibox.$.input.inputElement, getDeepActiveElement());
        assertEquals(
            'Chrome profile Test Profile test@example.com', selectionA11yLabel);

        // Closing while inactive (persistent mode keeps the window visible)
        // leaves focus and narration untouched.
        selectionA11yLabel = '';
        dispatchKeyOnInput({key: 'Enter'});
        await microtasksFinished();
        assertTrue(profileIcon.$.profileMenu.open);
        omnibox.isActive = false;
        await closeMenu();
        assertEquals(profileIcon.$.profileContainer, getDeepActiveElement());
        assertEquals('', selectionA11yLabel);
        omnibox.isActive = true;
        await microtasksFinished();

        // Space also opens the menu. Closing via `visibilitychange` while
        // hidden leaves focus and narration untouched.
        const spaceEvent = dispatchKeyOnInput({key: ' '});
        await microtasksFinished();
        assertTrue(spaceEvent.defaultPrevented);
        assertTrue(profileIcon.$.profileMenu.open);
        const closed = eventToPromise('close', profileIcon);
        Object.defineProperty(
            document, 'hidden', {value: true, configurable: true});
        try {
          document.dispatchEvent(new Event('visibilitychange'));
          await closed;
          assertEquals(profileIcon.$.profileContainer, getDeepActiveElement());
          assertEquals('', selectionA11yLabel);
        } finally {
          Reflect.deleteProperty(document, 'hidden');
        }
      });

  test(
      'cycles through all four placeholder hints when focused and Fusebox is ' +
          'enabled',
      async () => {
        const inputEl = omnibox.$.input.inputElement;
        const advanceToNextPlaceholder = async () => {
          // Each transition runs HOLD -> FADE_OUT -> FADE_IN (which updates
          // inputEl.placeholder at the start of FADE_IN). `Animation.finish()`
          // queues the `finish` event for the next animation frame, so await
          // `finish` before advancing the next stage.
          const animTarget = omnibox.$.input.$.mirrorContainer;
          for (let i = 0; i < 3; i++) {
            const anim = animTarget.getAnimations()[0];
            assertTrue(!!anim);
            const finished = eventToPromise('finish', anim);
            anim.finish();
            await finished;
          }
        };

        const lensPlaceholder = omnibox.$.lensPlaceholder;

        assertEquals('Ask Google or type a URL', inputEl.placeholder);
        assertTrue(lensPlaceholder.hidden);
        const initialAnim =
            omnibox.$.input.$.mirrorContainer.getAnimations()[0];
        assertTrue(!!initialAnim);
        assertEquals(2000, initialAnim.effect?.getComputedTiming().duration);

        await advanceToNextPlaceholder();
        assertEquals(
            'Ask about your screen with Google Lens', inputEl.placeholder);
        assertFalse(lensPlaceholder.hidden);
        assertEquals(
            'Ask about your screen with Google Lens',
            lensPlaceholder.textContent.trim());
        const lensIcon = lensPlaceholder.querySelector<HTMLElement>('span');
        assertTrue(!!lensIcon);
        assertEquals('16px', window.getComputedStyle(lensIcon).width);
        assertEquals('16px', window.getComputedStyle(lensIcon).height);

        await advanceToNextPlaceholder();
        assertEquals('Ask about a file or image', inputEl.placeholder);
        assertTrue(lensPlaceholder.hidden);

        await advanceToNextPlaceholder();
        assertEquals('Drag and drop files here', inputEl.placeholder);
        assertTrue(lensPlaceholder.hidden);

        // Wraps back around to the first hint.
        await advanceToNextPlaceholder();
        assertEquals('Ask Google or type a URL', inputEl.placeholder);
        assertTrue(lensPlaceholder.hidden);
      });

  test(
      'stops placeholder cycling on document hidden and resets to default on ' +
          'show',
      async () => {
        const inputEl = omnibox.$.input.inputElement;
        const animTarget = omnibox.$.input.$.mirrorContainer;
        const lensPlaceholder = omnibox.$.lensPlaceholder;

        for (let i = 0; i < 3; i++) {
          const anim = animTarget.getAnimations()[0];
          assertTrue(!!anim);
          const finished = eventToPromise('finish', anim);
          anim.finish();
          await finished;
        }
        assertEquals(
            'Ask about your screen with Google Lens', inputEl.placeholder);
        assertFalse(lensPlaceholder.hidden);

        const originalHiddenDescriptor =
            Object.getOwnPropertyDescriptor(document, 'hidden');
        let hiddenValue = false;
        Object.defineProperty(document, 'hidden', {
          configurable: true,
          get: () => hiddenValue,
        });
        try {
          hiddenValue = true;
          document.dispatchEvent(new Event('visibilitychange'));
          await microtasksFinished();
          assertEquals('Ask Google or type a URL', inputEl.placeholder);
          assertTrue(lensPlaceholder.hidden);
          assertEquals(0, animTarget.getAnimations().length);

          hiddenValue = false;
          document.dispatchEvent(new Event('visibilitychange'));
          await microtasksFinished();
          assertEquals('Ask Google or type a URL', inputEl.placeholder);
          const restartedAnim = animTarget.getAnimations()[0];
          assertTrue(!!restartedAnim);
          assertEquals(
              2000, restartedAnim.effect?.getComputedTiming().duration);
        } finally {
          if (originalHiddenDescriptor) {
            Object.defineProperty(document, 'hidden', originalHiddenDescriptor);
          } else {
            delete (document as {hidden?: boolean}).hidden;
          }
        }
      });

  test(
      'pauses placeholder cycling when unfocused or typing and filters hints ' +
          'by capability',
      async () => {
        const inputEl = omnibox.$.input.inputElement;
        const lensPlaceholder = omnibox.$.lensPlaceholder;
        const getPlaceholderAnimations =
            (targetInput: HTMLElement = inputEl) => {
              return (targetInput.closest('#mirrorContainer') ?? targetInput)
                  .getAnimations();
            };
        const advanceToNextPlaceholder =
            async (targetInput: HTMLElement = inputEl) => {
          for (let i = 0; i < 3; i++) {
            const anim = getPlaceholderAnimations(targetInput)[0];
            assertTrue(!!anim);
            const finished = eventToPromise('finish', anim);
            anim.finish();
            await finished;
          }
        };

        // Advance to the second hint ("Ask about your screen with Google
        // Lens").
        await advanceToNextPlaceholder();
        assertEquals(
            'Ask about your screen with Google Lens', inputEl.placeholder);
        assertFalse(lensPlaceholder.hidden);

        // Unfocusing (persistent resting state) stops cycling and resets to the
        // initial placeholder.
        omnibox.isActive = false;
        await microtasksFinished();
        assertEquals(0, getPlaceholderAnimations().length);
        assertEquals('Ask Google or type a URL', inputEl.placeholder);
        assertTrue(lensPlaceholder.hidden);

        // Refocusing resumes cycling from the first hint.
        omnibox.isActive = true;
        await microtasksFinished();
        assertEquals(1, getPlaceholderAnimations().length);
        await advanceToNextPlaceholder();
        assertEquals(
            'Ask about your screen with Google Lens', inputEl.placeholder);
        assertFalse(lensPlaceholder.hidden);

        // Opening the suggestions dropdown (clicking into the onFocus state)
        // stops cycling, hides `#lensPlaceholder`, and shows the static
        // placeholder.
        omnibox.dropdownIsVisible = true;
        await microtasksFinished();
        assertEquals(0, getPlaceholderAnimations().length);
        assertEquals('Ask Google or type a URL', inputEl.placeholder);
        assertTrue(lensPlaceholder.hidden);

        // Closing the dropdown resumes cycling from the first hint.
        omnibox.dropdownIsVisible = false;
        await microtasksFinished();
        assertEquals(1, getPlaceholderAnimations().length);
        assertEquals('Ask Google or type a URL', inputEl.placeholder);
        assertTrue(lensPlaceholder.hidden);
        await advanceToNextPlaceholder();
        assertFalse(lensPlaceholder.hidden);

        // Typing a single space (' ') hides the Lens placeholder and stops
        // cycling even though trimmed `hasUserInput_` remains false.
        omnibox.$.input.setInput({text: ' ', inline: ''});
        omnibox.$.input.dispatchEvent(new CustomEvent(
            'searchbox-input-text-updated',
            {detail: {value: ' ', isComposing: false}}));
        await microtasksFinished();
        assertEquals(0, getPlaceholderAnimations().length);
        assertTrue(lensPlaceholder.hidden);

        omnibox.setInputText('');
        await microtasksFinished();
        assertEquals(1, getPlaceholderAnimations().length);
        await advanceToNextPlaceholder();
        assertFalse(lensPlaceholder.hidden);

        // Typing stops cycling; clearing restarts from the first hint.
        omnibox.setInputText('cats');
        await microtasksFinished();
        assertEquals(0, getPlaceholderAnimations().length);
        assertTrue(lensPlaceholder.hidden);

        omnibox.setInputText('');
        await microtasksFinished();
        assertEquals(1, getPlaceholderAnimations().length);
        assertEquals('Ask Google or type a URL', inputEl.placeholder);
        assertTrue(lensPlaceholder.hidden);

        // Selecting/previewing an autocomplete match stops cycling and hides
        // `#lensPlaceholder`.
        await advanceToNextPlaceholder();
        assertFalse(lensPlaceholder.hidden);
        omnibox.selectedMatch = createSearchMatch({
          fillIntoEdit: 'https://example.com',
        });
        await microtasksFinished();
        assertEquals(0, getPlaceholderAnimations().length);
        assertTrue(lensPlaceholder.hidden);
        omnibox.selectedMatch = null;
        await microtasksFinished();
        assertEquals(1, getPlaceholderAnimations().length);

        // Toggling multiLineEnabled rebinds the cycler to the newly rendered
        // textarea/input after `<cr-searchbox-input>` finishes updating.
        omnibox.multiLineEnabled = true;
        await microtasksFinished();
        await omnibox.$.input.updateComplete;
        await microtasksFinished();
        const multiLineInputEl = omnibox.$.input.inputElement;
        assertEquals(1, getPlaceholderAnimations(multiLineInputEl).length);
        await advanceToNextPlaceholder(multiLineInputEl);
        assertEquals(
            'Ask about your screen with Google Lens',
            multiLineInputEl.placeholder);
        assertFalse(lensPlaceholder.hidden);
        omnibox.multiLineEnabled = false;
        await microtasksFinished();
        await omnibox.$.input.updateComplete;
        await microtasksFinished();

        // Disabling Lens search and drag-and-drop omits their respective hints.
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        loadTimeData.overrideValues({
          isFuseboxEnabled: true,
          searchboxLensSearch: false,
          composeboxContextDragAndDropEnabled: false,
        });
        const filteredOmnibox =
            document.createElement('omnibox-everywhere-omnibox');
        document.body.appendChild(filteredOmnibox);
        await microtasksFinished();

        const filteredInput = filteredOmnibox.$.input.inputElement;
        assertEquals('Ask Google or type a URL', filteredInput.placeholder);
        await advanceToNextPlaceholder(filteredInput);
        assertEquals('Ask about a file or image', filteredInput.placeholder);
        await advanceToNextPlaceholder(filteredInput);
        assertEquals('Ask Google or type a URL', filteredInput.placeholder);

        // Disabling Fusebox shows the static default search engine placeholder
        // without cycling. It stays empty until the browser pushes one.
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        loadTimeData.overrideValues({
          isFuseboxEnabled: false,
        });
        const nonFuseboxOmnibox =
            document.createElement('omnibox-everywhere-omnibox');
        document.body.appendChild(nonFuseboxOmnibox);
        await microtasksFinished();

        const nonFuseboxInput = nonFuseboxOmnibox.$.input.inputElement;
        assertEquals(0, getPlaceholderAnimations(nonFuseboxInput).length);
        assertTrue(nonFuseboxOmnibox.$.lensPlaceholder.hidden);
        assertEquals('', nonFuseboxInput.placeholder);

        nonFuseboxOmnibox.searchEngineInfo = {
          placeholderText: 'Search Example or type a URL',
          iconPath: 'chrome://favicon2/?iconUrl=https%3A%2F%2Fexample.com',
          darkModeIconPath:
              'chrome://favicon2/?iconUrl=https%3A%2F%2Fexample.com',
        };
        await microtasksFinished();
        assertEquals(0, getPlaceholderAnimations(nonFuseboxInput).length);
        assertEquals(
            'Search Example or type a URL', nonFuseboxInput.placeholder);
      });

  test('switches searchboxIcon between light and dark mode', async () => {
    omnibox.searchEngineInfo = {
      placeholderText: 'Search Google or type a URL',
      iconPath:
          '//resources/cr_components/searchbox/icons/google_g_gradient.svg',
      darkModeIconPath:
          '//resources/cr_components/searchbox/icons/google_g_cr23.svg',
    };
    await microtasksFinished();

    assertEquals(
        '//resources/cr_components/searchbox/icons/google_g_gradient.svg',
        omnibox.$.input.searchboxIcon);

    omnibox.isDarkMode = true;
    await microtasksFinished();
    assertEquals(
        '//resources/cr_components/searchbox/icons/google_g_cr23.svg',
        omnibox.$.input.searchboxIcon);

    omnibox.isDarkMode = false;
    await microtasksFinished();
    assertEquals(
        '//resources/cr_components/searchbox/icons/google_g_gradient.svg',
        omnibox.$.input.searchboxIcon);
  });

  suite('OverflowMenu', () => {
    test('renders after Lens button with menu ARIA semantics', () => {
      const buttons = omnibox.shadowRoot.querySelectorAll<HTMLElement>(
          '#actionButtons .searchbox-icon-button');
      assertDeepEquals(
          ['voiceSearchButton', 'lensSearchButton', 'overflowMenuButton'],
          Array.from(buttons, button => button.id));
      assertEquals(
          'menu', omnibox.$.overflowMenuButton.getAttribute('aria-haspopup'));
      assertEquals(
          'false', omnibox.$.overflowMenuButton.getAttribute('aria-expanded'));
    });

    test('is hidden when expanded unless focused', async () => {
      const container = omnibox.$.overflowMenuButton.parentElement!;
      const display = () => window.getComputedStyle(container).display;
      assertEquals('flex', display());

      omnibox.dropdownIsVisible = true;
      await microtasksFinished();
      assertEquals('none', display());

      omnibox.dropdownIsVisible = false;
      omnibox.setInputText('query');
      await microtasksFinished();
      assertEquals('none', display());

      omnibox.setInputText('');
      await microtasksFinished();
      omnibox.$.overflowMenuButton.focus();
      omnibox.dropdownIsVisible = true;
      await microtasksFinished();
      assertEquals('flex', display());
    });

    test(
        'opens with rounded rect, preserves dropdown on focusout, and resets ' +
            'on close or dismissing click',
        async () => {
          const button = omnibox.$.overflowMenuButton;
          button.getBoundingClientRect = () =>
              ({left: 120.4, top: 35.6, width: 28.2, height: 28.2} as DOMRect);
          omnibox.dropdownIsVisible = true;
          button.click();

          const [rect, sourceType] =
              await testEverywhereHandler.whenCalled('showOverflowMenu');
          assertDeepEquals({x: 120, y: 36, width: 28, height: 28}, rect);
          // click() has `detail` 0, like a keyboard activation.
          assertEquals(MenuSourceType.kKeyboard, sourceType);

          await microtasksFinished();
          assertTrue(omnibox.isOverflowMenuOpen);
          assertEquals('true', button.getAttribute('aria-expanded'));
          assertTrue(button.parentElement!.classList.contains('menu-open'));

          // Focusout while overflow menu is open keeps dropdown visible.
          omnibox.$.inputWrapper.dispatchEvent(
              new FocusEvent('focusout', {bubbles: true, relatedTarget: null}));
          assertTrue(omnibox.dropdownIsVisible);

          // Primary pointerdown prevents focus transfer and suppresses reopen
          // unless cancelled by pointercancel.
          testEverywhereHandler.reset();
          const downEvent = new PointerEvent(
              'pointerdown', {bubbles: true, cancelable: true, button: 0});
          button.dispatchEvent(downEvent);
          assertTrue(downEvent.defaultPrevented);
          button.click();
          await microtasksFinished();
          assertEquals(
              0, testEverywhereHandler.getCallCount('showOverflowMenu'));
          assertFalse(omnibox.isOverflowMenuOpen);

          // pointercancel clears suppression so the next click opens the menu.
          omnibox.isOverflowMenuOpen = true;
          button.dispatchEvent(
              new PointerEvent('pointerdown', {bubbles: true, button: 0}));
          button.dispatchEvent(
              new PointerEvent('pointercancel', {bubbles: true}));
          omnibox.onOverflowMenuClosed();
          await microtasksFinished();
          assertFalse(omnibox.isOverflowMenuOpen);
          assertFalse(button.parentElement!.classList.contains('menu-open'));

          button.click();
          await testEverywhereHandler.whenCalled('showOverflowMenu');
          assertTrue(omnibox.isOverflowMenuOpen);
        });

    test('passes the pointer type as the menu source', async () => {
      const button = omnibox.$.overflowMenuButton;
      for (const [pointerType, expected] of [
               ['mouse', MenuSourceType.kMouse],
               ['touch', MenuSourceType.kTouch],
      ] as Array<[string, MenuSourceType]>) {
        testEverywhereHandler.reset();
        omnibox.isOverflowMenuOpen = false;
        button.dispatchEvent(new PointerEvent(
            'pointerdown', {bubbles: true, button: 0, pointerType}));
        button.dispatchEvent(
            new MouseEvent('click', {bubbles: true, detail: 1}));
        const [, sourceType] =
            await testEverywhereHandler.whenCalled('showOverflowMenu');
        assertEquals(expected, sourceType);
        omnibox.onOverflowMenuClosed();
      }
    });
  });

  test(
      'empty input is draggable and transitions to no-drag on text or keyword',
      async () => {
        const inputEl = omnibox.$.input.inputElement;
        assertEquals('', inputEl.value);
        assertEquals(
            'drag',
            getComputedStyle(inputEl).getPropertyValue('-webkit-app-region'));

        // Whitespace-only still hides :placeholder-shown and must stay no-drag.
        omnibox.setInputText('   ');
        await microtasksFinished();
        assertEquals(
            'no-drag',
            getComputedStyle(inputEl).getPropertyValue('-webkit-app-region'));

        // Regular text is non-draggable.
        omnibox.setInputText('hello');
        await microtasksFinished();
        assertEquals(
            'no-drag',
            getComputedStyle(inputEl).getPropertyValue('-webkit-app-region'));

        // Clearing returns to draggable.
        omnibox.setInputText('');
        await microtasksFinished();
        assertEquals(
            'drag',
            getComputedStyle(inputEl).getPropertyValue('-webkit-app-region'));

        // Keyword mode stays no-drag even if the input is empty or shows a
        // keyword hint placeholder.
        omnibox.$.input.inputKeywordModel = {
          type: KeywordType.kInKeyword,
          keyword: 'history',
          displayText: 'History',
          iconPath: '',
          placeholder: 'Search History',
        };
        await microtasksFinished();
        assertEquals(
            'no-drag',
            getComputedStyle(inputEl).getPropertyValue('-webkit-app-region'));
      });

  test('uses text cursor only on the editable input', () => {
    assertEquals('auto', getComputedStyle(omnibox.$.input).cursor);
    assertEquals('auto', getComputedStyle(omnibox.$.input.$.icon).cursor);
    assertEquals('text', getComputedStyle(omnibox.$.input.inputElement).cursor);
  });

  test('dropdown aligns flush with expanded card edges', async () => {
    omnibox.dropdownIsVisible = true;
    await microtasksFinished();

    const dropdown = omnibox.shadowRoot.querySelector('cr-searchbox-dropdown');
    assertTrue(!!dropdown);
    const style = getComputedStyle(dropdown);
    assertEquals('-7px', style.marginInlineStart);
    assertEquals('-7px', style.marginInlineEnd);
    assertEquals('hidden', style.overflow);
    assertEquals(
        '16px',
        style.getPropertyValue('--cr-searchbox-match-padding-inline-start'));
    assertEquals(
        '16px',
        style.getPropertyValue(
            '--cr-searchbox-dropdown-header-padding-inline-start'));
  });

  test(
      'pressing Enter on empty multiline input prevents newline insertion',
      async () => {
        omnibox.multiLineEnabled = true;
        await microtasksFinished();

        const inputEl = omnibox.$.input.inputElement;
        const enterEvent = new KeyboardEvent('keydown', {
          key: 'Enter',
          bubbles: true,
          composed: true,
          cancelable: true,
        });
        inputEl.dispatchEvent(enterEvent);
        assertTrue(enterEvent.defaultPrevented);

        const shiftEnterEmptyEvent = new KeyboardEvent('keydown', {
          key: 'Enter',
          shiftKey: true,
          bubbles: true,
          composed: true,
          cancelable: true,
        });
        inputEl.dispatchEvent(shiftEnterEmptyEvent);
        assertTrue(shiftEnterEmptyEvent.defaultPrevented);
        assertEquals('', omnibox.$.input.getInputValue());

        omnibox.$.input.setInput({text: 'hello', inline: ''});
        await microtasksFinished();
        const shiftEnterNonEmptyEvent = new KeyboardEvent('keydown', {
          key: 'Enter',
          shiftKey: true,
          bubbles: true,
          composed: true,
          cancelable: true,
        });
        inputEl.dispatchEvent(shiftEnterNonEmptyEvent);
        assertFalse(shiftEnterNonEmptyEvent.defaultPrevented);

        // Enter and Shift+Enter on a nested button inside #inputWrapper must
        // not be intercepted so native button activation works.
        const lensButton =
            omnibox.shadowRoot.querySelector<HTMLElement>('#lensSearchButton');
        assertTrue(!!lensButton);
        const buttonEnterEvent = new KeyboardEvent('keydown', {
          key: 'Enter',
          bubbles: true,
          composed: true,
          cancelable: true,
        });
        lensButton.dispatchEvent(buttonEnterEvent);
        assertFalse(buttonEnterEvent.defaultPrevented);

        const buttonShiftEnterEvent = new KeyboardEvent('keydown', {
          key: 'Enter',
          shiftKey: true,
          bubbles: true,
          composed: true,
          cancelable: true,
        });
        lensButton.dispatchEvent(buttonShiftEnterEvent);
        assertFalse(buttonShiftEnterEvent.defaultPrevented);

        // With matches populated in multiline mode, bare Enter must still
        // reach SearchboxMixin and open the selected match.
        omnibox.setInputText('hello');
        omnibox.activeQueryId = 0;
        omnibox.lastQueriedInput = 'hello';
        testProxy.page.autocompleteResultChanged(createAutocompleteResult({
          queryId: 0,
          input: 'hello',
          matches: [createSearchMatch({allowedToBeDefaultMatch: true})],
        }));
        await testProxy.page.$.flushForTesting();
        await microtasksFinished();
        testProxy.handler.resetResolver('openAutocompleteMatch');
        const submitEnterEvent = new KeyboardEvent('keydown', {
          key: 'Enter',
          bubbles: true,
          composed: true,
          cancelable: true,
        });
        inputEl.dispatchEvent(submitEnterEvent);
        await testProxy.handler.whenCalled('openAutocompleteMatch');
        assertTrue(submitEnterEvent.defaultPrevented);
        assertEquals(
            1, testProxy.handler.getCallCount('openAutocompleteMatch'));

        // Even with matches populated, Enter on nested controls inside
        // #inputWrapper must not trigger handleEnterNavigation_.
        const overflowEnterEvent = new KeyboardEvent('keydown', {
          key: 'Enter',
          bubbles: true,
          composed: true,
          cancelable: true,
        });
        omnibox.$.overflowMenuButton.dispatchEvent(overflowEnterEvent);
        assertFalse(overflowEnterEvent.defaultPrevented);

        const profileEnterEvent = new KeyboardEvent('keydown', {
          key: 'Enter',
          bubbles: true,
          composed: true,
          cancelable: true,
        });
        omnibox.$.profileIcon.dispatchEvent(profileEnterEvent);
        assertFalse(profileEnterEvent.defaultPrevented);
      });
});


suite('OmniboxEverywhereComposeboxTest', () => {
  let composebox: OmniboxEverywhereComposeboxElement;
  let testProxy: TestSearchboxBrowserProxy;
  let testEverywhereHandler: TestMock<OmniboxEverywherePageHandlerRemote>&
      OmniboxEverywherePageHandlerRemote;
  let mockPageHandler: TestMock<PageHandlerRemote>&PageHandlerRemote;

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      composeboxContextDragAndDropEnabled: true,
      energyEffectAnimationEnabled: false,
      composeboxEnergyEffectAnimationEnabled: true,
      profileAvatarUrl: 'chrome://theme/IDR_PROFILE_AVATAR_26',
      profileName: 'Test Profile',
      profileEmail: 'test@example.com',
      omniboxEverywhereProfilePickerEnabled: false,
      omniboxEverywhereUnboundedEnabled: false,
      searchboxLayoutMode: 'TallBottomContext',
      composeboxCancelButtonTitle: 'Close AI Mode',
      composeboxCancelButtonTitleInput: 'Clear text',
    });
    testProxy = new TestSearchboxBrowserProxy();
    SearchboxBrowserProxy.setInstance(testProxy);
    testEverywhereHandler =
        TestMock.fromClass(OmniboxEverywherePageHandlerRemote);
    testEverywhereHandler.setResultFor(
        'getOtherEligibleProfilesForSwitch', Promise.resolve({profiles: []}));
    omniboxEverywhereProxyFactory.setInstance(
        omniboxEverywhereProxyFactory.createForTest(testEverywhereHandler)
            .instance);
    mockPageHandler = TestMock.fromClass(PageHandlerRemote);
    ComposeboxProxyImpl.setInstance(new ComposeboxProxyImpl(
        mockPageHandler,
        testProxy.handler as unknown as SearchboxPageHandlerRemote,
        testProxy.callbackRouter as unknown as SearchboxPageCallbackRouter));

    composebox = document.createElement('omnibox-everywhere-composebox');
    document.body.appendChild(composebox);
    await microtasksFinished();
  });

  test('configures animated glow on composebox correctly', async () => {
    await new Promise(resolve => requestAnimationFrame(resolve));
    await microtasksFinished();
    const glow = composebox.shadowRoot.querySelector<SearchAnimatedGlowElement>(
        '#animatedSearchElement');
    assertTrue(!!glow);
    assertEquals('outer-glow', glow.glowMode);
    assertEquals('expanding', glow.animationState);
    assertTrue(glow.energyEffectAnimationEnabled);
  });

  test(
      'playGlowAnimation resets animation state to NONE after timeout',
      async () => {
        composebox.playGlowAnimation(/*timeoutMs=*/ 10);
        assertEquals(GlowAnimationState.NONE, composebox.animationState);

        await new Promise(resolve => requestAnimationFrame(resolve));
        await microtasksFinished();

        // After rAF callback runs, animationState is EXPANDING.
        assertEquals(GlowAnimationState.EXPANDING, composebox.animationState);

        // After timeoutMs elapses, animationState resets to NONE.
        await new Promise(r => setTimeout(r, 20));
        await microtasksFinished();

        assertEquals(GlowAnimationState.NONE, composebox.animationState);
      });

  test(
      'disconnectedCallback cancels pending glow animation rAF and timeout',
      async () => {
        const testElem =
            document.createElement('omnibox-everywhere-composebox');
        document.body.appendChild(testElem);
        await microtasksFinished();

        testElem.playGlowAnimation(/*timeoutMs=*/ 50);
        assertEquals(GlowAnimationState.NONE, testElem.animationState);

        // Disconnect immediately before the next animation frame executes.
        testElem.remove();

        await new Promise(r => setTimeout(r, 60));
        await microtasksFinished();

        // Animation should not have transitioned to EXPANDING.
        assertEquals(GlowAnimationState.NONE, testElem.animationState);
      });

  test(
      'setting animationState before rAF cancels pending playGlowAnimation',
      async () => {
        composebox.playGlowAnimation(/*timeoutMs=*/ 50);
        assertEquals(GlowAnimationState.NONE, composebox.animationState);

        composebox.animationState = GlowAnimationState.DRAGGING;
        await microtasksFinished();
        await new Promise(resolve => requestAnimationFrame(resolve));
        await microtasksFinished();

        assertEquals(GlowAnimationState.DRAGGING, composebox.animationState);

        // Returning to NONE afterwards must not trigger the cancelled rAF.
        composebox.animationState = GlowAnimationState.NONE;
        await microtasksFinished();
        await new Promise(resolve => requestAnimationFrame(resolve));
        await microtasksFinished();

        assertEquals(GlowAnimationState.NONE, composebox.animationState);

        // A synchronous same-turn toggle away from and back to NONE must also
        // cancel a pending playGlowAnimation() rAF.
        composebox.playGlowAnimation(/*timeoutMs=*/ 50);
        composebox.animationState = GlowAnimationState.DRAGGING;
        composebox.animationState = GlowAnimationState.NONE;
        await microtasksFinished();
        await new Promise(resolve => requestAnimationFrame(resolve));
        await microtasksFinished();

        assertEquals(GlowAnimationState.NONE, composebox.animationState);
      });

  test(
      'changing animationState from EXPANDING cancels pending timeout',
      async () => {
        composebox.playGlowAnimation(/*timeoutMs=*/ 40);
        await new Promise(resolve => requestAnimationFrame(resolve));
        await microtasksFinished();
        assertEquals(GlowAnimationState.EXPANDING, composebox.animationState);

        // Transitioning away from EXPANDING should cancel the 40ms reset timer
        // so it cannot prematurely clear a subsequent EXPANDING state.
        composebox.animationState = GlowAnimationState.DRAGGING;
        await microtasksFinished();
        composebox.animationState = GlowAnimationState.EXPANDING;
        await microtasksFinished();

        await new Promise(r => setTimeout(r, 60));
        await microtasksFinished();
        assertEquals(GlowAnimationState.EXPANDING, composebox.animationState);
      });

  test(
      'clicking contextEntrypoint triggers showContextActionMenu', async () => {
        composebox.inputState = {
          ...createDefaultInputState(),
          allowedInputTypes: [InputType.kLensImage],
        };
        await microtasksFinished();

        const entrypoint =
            composebox.shadowRoot
                .querySelector<ContextualEntrypointButtonElement>(
                    '#contextEntrypoint')!;
        assertTrue(!!entrypoint);

        entrypoint.fire('context-menu-entrypoint-click', {
          anchorRect: {x: 15, y: 25, width: 35, height: 45},
        });

        const args =
            await testEverywhereHandler.whenCalled('showContextActionMenu');
        assertEquals(15, args.x);
        assertEquals(25, args.y);
        assertEquals(35, args.width);
        assertEquals(45, args.height);
      });

  test(
      'clicking voice search button dispatches open-voice-search event',
      async () => {
        composebox.showVoiceSearch = true;
        await microtasksFinished();

        let eventFired = false;
        composebox.addEventListener('open-voice-search', () => {
          eventFired = true;
        });

        const voiceBtn = composebox.shadowRoot.querySelector<HTMLElement>(
            '#voiceSearchButton')!;
        assertTrue(!!voiceBtn);
        voiceBtn.click();
        await microtasksFinished();

        assertTrue(eventFired);
      });

  test('setInputText sets composebox input value', async () => {
    composebox.setInputText('test composebox query');
    await microtasksFinished();
    assertEquals('test composebox query', composebox.getInputElement().input);
  });

  test(
      'composebox input clears cancel icon and flips caret in RTL',
      async () => {
        const inputEl = composebox.getInputElement();
        const textarea = inputEl.shadowRoot.querySelector('textarea')!;
        const caret = inputEl.shadowRoot.querySelector<HTMLElement>('#caret')!;
        const cancelIcon = inputEl.shadowRoot.querySelector<HTMLElement>(
            '[part~="cancel-icon"]')!;
        assertTrue(!!textarea);
        assertTrue(!!caret);
        assertTrue(!!cancelIcon);

        textarea.focus();
        textarea.dispatchEvent(new FocusEvent('focus'));
        await microtasksFinished();

        const ltrCaretLeft = caret.getBoundingClientRect().left;

        textarea.dir = 'rtl';
        await microtasksFinished();
        const rtlCaretRect = caret.getBoundingClientRect();
        assertTrue(rtlCaretRect.left > ltrCaretLeft);
        assertTrue(
            rtlCaretRect.right <= cancelIcon.getBoundingClientRect().left);
        assertTrue(
            textarea.getBoundingClientRect().right <=
                cancelIcon.getBoundingClientRect().left,
            'Composebox input overlapped cancel icon in RTL');

        textarea.dir = 'ltr';
        await microtasksFinished();
        assertTrue(
            Math.abs(caret.getBoundingClientRect().left - ltrCaretLeft) < 2);
        assertTrue(
            textarea.getBoundingClientRect().right <=
                cancelIcon.getBoundingClientRect().left,
            'Composebox input overlapped cancel icon in LTR');
      });

  test('submitting query clears composebox input', async () => {
    composebox.setInputText('test composebox query');
    await microtasksFinished();
    assertEquals('test composebox query', composebox.getInputElement().input);

    composebox.submitQuery();
    await microtasksFinished();

    assertEquals('', composebox.input);
    assertEquals('', composebox.getInputElement().input);
  });

  test(
      'sets is-dragging-file attribute on dragenter and removes on dragleave',
      async () => {
        const dropZone = composebox.$.composebox;

        assertFalse(composebox.hasAttribute('is-dragging-file'));

        dropZone?.dispatchEvent(new DragEvent('dragenter', {
          bubbles: true,
          composed: true,
        }));
        await microtasksFinished();

        assertTrue(composebox.hasAttribute('is-dragging-file'));

        const glow =
            composebox.shadowRoot.querySelector<SearchAnimatedGlowElement>(
                'search-animated-glow')!;
        const dragDropPlaceholder =
            glow.shadowRoot.querySelector<HTMLElement>('#dragDropPlaceholder')!;
        assertEquals('18px', window.getComputedStyle(dragDropPlaceholder).top);

        dropZone?.dispatchEvent(new DragEvent('dragleave', {
          bubbles: true,
          composed: true,
        }));
        await microtasksFinished();

        assertFalse(composebox.hasAttribute('is-dragging-file'));
      });

  test('pasting files into composebox processes files', async () => {
    const mockToken = {high: 4567n, low: 8910n};
    testProxy.handler.setPromiseResolveFor('addFileContext', mockToken);

    const file = new File(['test content'], 'test.png', {type: 'image/png'});
    const dataTransfer = new DataTransfer();
    dataTransfer.items.add(file);

    const pasteEvent = new CustomEvent('paste', {
                         bubbles: true,
                         composed: true,
                       }) as unknown as ClipboardEvent;
    Object.defineProperty(pasteEvent, 'clipboardData', {
      value: dataTransfer,
    });

    const dropZone = composebox.$.composebox;
    dropZone.dispatchEvent(pasteEvent);

    await testProxy.handler.whenCalled('addFileContext');
    assertEquals(1, testProxy.handler.getCallCount('addFileContext'));
    await microtasksFinished();
    assertEquals(1, composebox.attachedContext.size);
  });

  test(
      'computeShowDropdown stays false when external menus are open without ' +
          'matches',
      () => {
        composebox.isContextMenuOpen = true;
        assertFalse(composebox.computeShowDropdown());

        composebox.isContextMenuOpen = false;
        composebox.isScreenshotMenuOpen = true;
        assertFalse(composebox.computeShowDropdown());

        composebox.isScreenshotMenuOpen = false;
      });

  test('cancel button title reflects input and file state', async () => {
    const cancelIcon =
        composebox.getInputElement().shadowRoot.querySelector<HTMLElement>(
            '#cancelIcon');
    assertTrue(!!cancelIcon);
    assertEquals('Close AI Mode', cancelIcon.getAttribute('title'));

    composebox.input = 'search query';
    await composebox.updateComplete;
    await microtasksFinished();
    assertEquals('Clear text', cancelIcon.getAttribute('title'));

    composebox.input = '';
    const mockToken = 'mock-token-uuid';
    const file = new ComposeboxFile(
        mockToken, 'test.png', 'image/png', InputType.kLensImage);
    composebox.attachedContext.set(mockToken, file);
    composebox.attachedContext = new Map(composebox.attachedContext);
    await composebox.updateComplete;
    await microtasksFinished();
    assertEquals('Clear text', cancelIcon.getAttribute('title'));
  });

  test('cancel button clears input text when there is text', async () => {
    composebox.input = 'some query';
    await composebox.updateComplete;
    await microtasksFinished();

    let closeEventFired = false;
    composebox.addEventListener('close-composebox', () => {
      closeEventFired = true;
    });

    const cancelIcon =
        composebox.getInputElement().shadowRoot.querySelector<HTMLElement>(
            '#cancelIcon')!;
    cancelIcon.click();
    await composebox.updateComplete;
    await microtasksFinished();

    assertEquals('', composebox.input);
    assertEquals(1, testProxy.handler.getCallCount('clearFiles'));
    assertFalse(closeEventFired);
  });

  test('cancel button clears files when there are files', async () => {
    const mockToken = 'mock-token-uuid';
    const file = new ComposeboxFile(
        mockToken, 'test.png', 'image/png', InputType.kLensImage);
    composebox.attachedContext.set(mockToken, file);
    composebox.attachedContext = new Map(composebox.attachedContext);
    await composebox.updateComplete;
    await microtasksFinished();

    let closeEventFired = false;
    composebox.addEventListener('close-composebox', () => {
      closeEventFired = true;
    });

    const cancelIcon =
        composebox.getInputElement().shadowRoot.querySelector<HTMLElement>(
            '#cancelIcon')!;
    cancelIcon.click();
    await composebox.updateComplete;
    await microtasksFinished();

    assertEquals(0, composebox.attachedContext.size);
    assertEquals(1, testProxy.handler.getCallCount('clearFiles'));
    assertFalse(closeEventFired);
  });

  test(
      'cancel button fires close-composebox when composebox is empty',
      async () => {
        let closeEventFired = false;
        composebox.addEventListener('close-composebox', () => {
          closeEventFired = true;
        });

        const cancelIcon =
            composebox.getInputElement().shadowRoot.querySelector<HTMLElement>(
                '#cancelIcon')!;
        cancelIcon.click();
        await composebox.updateComplete;
        await microtasksFinished();

        assertTrue(closeEventFired);
        assertEquals(1, testProxy.handler.getCallCount('clearFiles'));
      });

  test('getFileInputsElement returns element or null when disabled', () => {
    assertEquals(composebox.$.fileInputs, composebox.getFileInputsElement());
    composebox.contextMenuEnabled = false;
    assertEquals(null, composebox.getFileInputsElement());
  });

  test(
      'clicking lens button in composebox calls showScreenshotMenu and sets ' +
          'isScreenshotMenuOpen',
      async () => {
        const lensButton = composebox.shadowRoot.querySelector<HTMLElement>(
            '#lensSearchButton');
        assertTrue(!!lensButton);
        assertFalse(composebox.isScreenshotMenuOpen);

        lensButton.click();
        await microtasksFinished();

        assertTrue(composebox.isScreenshotMenuOpen);
        const lensContainer = composebox.shadowRoot.querySelector(
            '.searchbox-icon-button-container.lens');
        assertTrue(
            !!lensContainer && lensContainer.classList.contains('menu-open'));

        assertEquals(1, testProxy.handler.getCallCount('showScreenshotMenu'));
        const args = testProxy.handler.getArgs('showScreenshotMenu')[0];
        assertTrue(args !== undefined);

        testProxy.page.onScreenshotMenuClosed();
        await microtasksFinished();

        assertFalse(composebox.isScreenshotMenuOpen);
        assertFalse(lensContainer.classList.contains('menu-open'));
      });

  async function clickingLensButtonOpensUnboundedScreenshotMenuTest() {
    composebox.omniboxEverywhereUnboundedEnabled = true;
    await microtasksFinished();

    const lensButton =
        composebox.shadowRoot.querySelector<HTMLElement>('#lensSearchButton')!;
    assertTrue(!!lensButton);
    assertFalse(composebox.isScreenshotMenuOpen);

    lensButton.click();
    await microtasksFinished();

    assertTrue(composebox.isScreenshotMenuOpen);
    assertFalse(composebox.computeShowDropdown());
    const menu = composebox.shadowRoot.querySelector<CrActionMenuElement>(
        '#screenshotMenu')!;
    assertTrue(!!menu);
    assertTrue(menu.open);
    assertTrue(menu.getDialog().hasAttribute('unbounded'));

    // Clicking lens button again toggles the unbounded menu closed.
    const toggleClosePromise = eventToPromise('close', menu);
    lensButton.click();
    await toggleClosePromise;
    await microtasksFinished();
    assertFalse(composebox.isScreenshotMenuOpen);
    assertFalse(menu.open);

    // Pointerdown on lens button while open followed by unbounded menu
    // light-dismiss suppresses reopening on click.
    lensButton.click();
    await microtasksFinished();
    assertTrue(menu.open);
    lensButton.dispatchEvent(new PointerEvent('pointerdown', {
      bubbles: true,
      composed: true,
      button: 0,
    }));
    const closePromise = eventToPromise('close', menu);
    menu.close();
    await closePromise;
    await microtasksFinished();
    assertFalse(composebox.isScreenshotMenuOpen);
    lensButton.click();
    await microtasksFinished();
    assertFalse(composebox.isScreenshotMenuOpen);
    assertFalse(menu.open);

    // Reopen and verify Entire Screen, Window, and Region capture actions.
    lensButton.click();
    await microtasksFinished();
    const fullscreenBtn =
        composebox.shadowRoot.querySelector<HTMLButtonElement>(
            '#screenshotFullscreen')!;
    assertTrue(!!fullscreenBtn);
    assertFalse(fullscreenBtn.disabled);
    fullscreenBtn.click();
    await microtasksFinished();
    assertEquals(1, testProxy.handler.getCallCount('startScreenshare'));
    assertEquals(true, testProxy.handler.getArgs('startScreenshare')[0]);
    assertFalse(composebox.isScreenshotMenuOpen);

    lensButton.click();
    await microtasksFinished();
    const windowBtn = composebox.shadowRoot.querySelector<HTMLButtonElement>(
        '#screenshotWindow')!;
    windowBtn.click();
    await microtasksFinished();
    assertEquals(2, testProxy.handler.getCallCount('startScreenshare'));
    assertEquals(false, testProxy.handler.getArgs('startScreenshare')[1]);

    lensButton.click();
    await microtasksFinished();
    const regionBtn = composebox.shadowRoot.querySelector<HTMLButtonElement>(
        '#screenshotRegion')!;
    regionBtn.click();
    await microtasksFinished();
    assertEquals(1, testProxy.handler.getCallCount('captureRegionScreenshot'));
  }

  // <if expr="is_macosx or is_win">
  // TODO(crbug.com/593090256): Flaky on Mac and Windows.
  test.skip(
      'clicking lens button in composebox opens unbounded screenshotMenu and ' +
          'invokes screenshare and region capture when unbounded menu enabled',
      clickingLensButtonOpensUnboundedScreenshotMenuTest);
  // </if>
  // <if expr="not (is_macosx or is_win)">
  test(
      'clicking lens button in composebox opens unbounded screenshotMenu and ' +
          'invokes screenshare and region capture when unbounded menu enabled',
      clickingLensButtonOpensUnboundedScreenshotMenuTest);
  // </if>

  test(
      'clicking lens button in composebox hides lens IPH help bubble',
      async () => {
        let hideCalledWith = '';
        const originalHideHelpBubble =
            composebox.hideHelpBubble.bind(composebox);
        composebox.hideHelpBubble = (nativeId: string) => {
          hideCalledWith = nativeId;
          return originalHideHelpBubble(nativeId);
        };

        const lensButton = composebox.shadowRoot.querySelector<HTMLElement>(
            '#lensSearchButton');
        assertTrue(!!lensButton);

        lensButton.click();
        await microtasksFinished();

        assertEquals('kOmniboxEverywhereLensButtonElementId', hideCalledWith);
      });

  test(
      'showing lens help bubble in composebox updates active state and ' +
          'suppresses focus ring',
      async () => {
        const lensContainer = composebox.shadowRoot.querySelector(
            '.searchbox-icon-button-container.lens')!;
        assertTrue(!!lensContainer);
        assertFalse(lensContainer.classList.contains('help-bubble-open'));
        assertFalse(composebox.isLensHelpBubbleShowing);

        composebox.showHelpBubble({
          id: {
            nativeIdentifier: 'kOmniboxEverywhereLensButtonElementId',
            secondaryIdentifier: '0',
          },
          closeButtonAltText: 'Close',
          position: HelpBubbleArrowPosition.BOTTOM_CENTER,
          bodyText: 'Lens Help',
          bodyIconName: null,
          bodyIconAltText: '',
          buttons: [],
          focusOnShowHint: null,
          titleText: null,
          progress: null,
          timeout: null,
        });
        await microtasksFinished();

        assertTrue(composebox.isLensHelpBubbleShowing);
        assertTrue(lensContainer.classList.contains('help-bubble-open'));

        // When virtually focused with help bubble open, the focus ring is
        // suppressed.
        lensContainer.setAttribute('has-virtual-focus', '');
        assertEquals('none', window.getComputedStyle(lensContainer).boxShadow);

        composebox.hideHelpBubble('kOmniboxEverywhereLensButtonElementId');
        await microtasksFinished();

        assertFalse(composebox.isLensHelpBubbleShowing);
        assertFalse(lensContainer.classList.contains('help-bubble-open'));
        // Once the help bubble is closed, virtual focus applies the focus ring.
        assertNotEquals(
            'none', window.getComputedStyle(lensContainer).boxShadow);
      });

  test(
      'clicking lens button in composebox again toggles it off without ' +
          'calling showScreenshotMenu again',
      async () => {
        const lensButton = composebox.shadowRoot.querySelector<HTMLElement>(
            '#lensSearchButton');
        assertTrue(!!lensButton);
        assertFalse(composebox.isScreenshotMenuOpen);

        lensButton.click();
        await microtasksFinished();

        assertTrue(composebox.isScreenshotMenuOpen);
        assertEquals(1, testProxy.handler.getCallCount('showScreenshotMenu'));

        lensButton.click();
        await microtasksFinished();

        assertFalse(composebox.isScreenshotMenuOpen);
        assertEquals(1, testProxy.handler.getCallCount('showScreenshotMenu'));
      });

  test(
      'pointerdown on composebox lens button while open suppresses ' +
          'reopening on click even after onScreenshotMenuClosed',
      async () => {
        const lensButton = composebox.shadowRoot.querySelector<HTMLElement>(
            '#lensSearchButton');
        assertTrue(!!lensButton);

        lensButton.click();
        await microtasksFinished();
        assertTrue(composebox.isScreenshotMenuOpen);
        assertEquals(1, testProxy.handler.getCallCount('showScreenshotMenu'));

        lensButton.dispatchEvent(new PointerEvent('pointerdown', {
          bubbles: true,
          composed: true,
          button: 0,
        }));
        testProxy.page.onScreenshotMenuClosed();
        await microtasksFinished();
        assertFalse(composebox.isScreenshotMenuOpen);

        lensButton.click();
        await microtasksFinished();

        assertFalse(composebox.isScreenshotMenuOpen);
        assertEquals(1, testProxy.handler.getCallCount('showScreenshotMenu'));
      });

  test('deleting file context queries autocomplete', async () => {
    const token = 'test-token';
    const file = ComposeboxFile.createFromFile(
        token, {name: 'file.png', type: 'image/png'});
    composebox.onFileContextAdded(file);
    await microtasksFinished();

    testProxy.handler.resetResolver('queryAutocomplete');
    composebox.deleteFile(token, /*fromUserAction=*/ true);
    await microtasksFinished();

    assertEquals(1, testProxy.handler.getCallCount('queryAutocomplete'));
    const args = testProxy.handler.getArgs('queryAutocomplete')[0];
    assertEquals('', args[2]);
    assertFalse(args[3]);
    assertEquals(null, composebox.result);
  });

  test('context upload replaced queries autocomplete', async () => {
    const token = 'test-token';
    const file = ComposeboxFile.createFromFile(
        token, {name: 'file.png', type: 'image/png'});
    composebox.onFileContextAdded(file);
    await microtasksFinished();

    testProxy.handler.resetResolver('queryAutocomplete');
    composebox.onContextualInputStatusChanged(
        token, ContextUploadStatus.kUploadReplaced, null);
    await microtasksFinished();

    assertEquals(1, testProxy.handler.getCallCount('queryAutocomplete'));
    const args = testProxy.handler.getArgs('queryAutocomplete')[0];
    assertEquals('', args[2]);
    assertFalse(args[3]);
    assertEquals(null, composebox.result);
  });

  test('aligns plus button and submit button in bottomControls', async () => {
    composebox.inputState = {
      ...createDefaultInputState(),
      allowedInputTypes: [InputType.kLensImage],
    };
    await microtasksFinished();

    const bottomControls =
        composebox.shadowRoot.querySelector<HTMLElement>('#bottomControls');
    assertTrue(!!bottomControls);
    const entrypoint =
        composebox.shadowRoot.querySelector<HTMLElement>('#contextEntrypoint');
    assertTrue(!!entrypoint);

    assertEquals(
        '12px', window.getComputedStyle(bottomControls).paddingInlineStart);
    assertEquals(
        '16px', window.getComputedStyle(bottomControls).paddingInlineEnd);
    assertEquals('0px', window.getComputedStyle(entrypoint).marginInlineStart);
    assertEquals('0px', window.getComputedStyle(entrypoint).paddingInlineStart);

    composebox.searchboxNextEnabled = true;
    composebox.setInputText('test query');
    await microtasksFinished();

    assertTrue(!!composebox.shadowRoot.querySelector('cr-composebox-submit'));
    assertEquals(
        '12px', window.getComputedStyle(bottomControls).paddingInlineEnd);
  });

  test(
      'empty composebox input is draggable and becomes no-drag on text',
      async () => {
        const inputEl = composebox.$.composeboxInput.inputElement;
        assertEquals(
            'drag',
            getComputedStyle(inputEl).getPropertyValue('-webkit-app-region'));

        composebox.setInputText('prompt');
        await microtasksFinished();
        assertEquals(
            'no-drag',
            getComputedStyle(inputEl).getPropertyValue('-webkit-app-region'));
      });

  test('hides plus button container background in tool mode', async () => {
    composebox.style.setProperty(
        '--color-composebox-context-entrypoint-background', 'rgb(10, 20, 30)');
    const baseInputState = {
      allowedModels: [],
      allowedTools: [ToolMode.kImageGen],
      allowedInputTypes: [InputType.kLensImage],
      activeModel: ModelMode.kUnspecified,
      activeTool: ToolMode.kUnspecified,
      disabledModels: [],
      disabledTools: [],
      disabledInputTypes: [],
      inputTypeConfigs: [],
      toolConfigs: [],
      modelConfigs: [],
      toolsSectionConfig: null,
      modelSectionConfig: null,
      hintText: '',
      maxInputsByType: {},
      maxTotalInputs: 0,
      willFulfillInAim: false,
    };
    composebox.inputState = baseInputState;
    await microtasksFinished();

    const entrypointButton =
        composebox.shadowRoot.querySelector<HTMLElement>('#contextEntrypoint');
    assertTrue(!!entrypointButton);
    const innerButton =
        entrypointButton.shadowRoot?.querySelector<HTMLElement>('#entrypoint');
    assertTrue(!!innerButton);

    assertFalse(composebox.hasAttribute('in-tool-mode'));
    assertEquals(
        'rgb(10, 20, 30)', getComputedStyle(innerButton).backgroundColor);

    composebox.inputState = {
      ...baseInputState,
      activeTool: ToolMode.kImageGen,
    };
    await microtasksFinished();

    assertTrue(composebox.hasAttribute('in-tool-mode'));
    assertEquals(
        'rgba(0, 0, 0, 0)', getComputedStyle(innerButton).backgroundColor);

    composebox.inputState = {
      ...baseInputState,
      activeTool: ToolMode.kUnspecified,
    };
    await microtasksFinished();

    assertFalse(composebox.hasAttribute('in-tool-mode'));
    assertEquals(
        'rgb(10, 20, 30)', getComputedStyle(innerButton).backgroundColor);
  });

  test(
      'opening Views context menu does not expand composebox dropdown',
      async () => {
        composebox.inputState = {
          allowedModels: [],
          allowedTools: [],
          allowedInputTypes: [InputType.kLensImage],
          activeModel: ModelMode.kUnspecified,
          activeTool: ToolMode.kUnspecified,
          disabledModels: [],
          disabledTools: [],
          disabledInputTypes: [],
          inputTypeConfigs: [],
          toolConfigs: [],
          modelConfigs: [],
          toolsSectionConfig: null,
          modelSectionConfig: null,
          hintText: '',
          maxInputsByType: {},
          maxTotalInputs: 0,
          willFulfillInAim: false,
        };
        const file = ComposeboxFile.createFromFile(
            'test-token', {name: 'file.png', type: 'image/png'});
        composebox.onFileContextAdded(file);
        await microtasksFinished();
        assertFalse(composebox.showDropdown);

        const entrypoint = composebox.shadowRoot.querySelector<HTMLElement>(
            '#contextEntrypoint');
        assertTrue(!!entrypoint);
        entrypoint.dispatchEvent(
            new CustomEvent('context-menu-entrypoint-click', {
              detail: {anchorRect: {x: 10, y: 20, width: 32, height: 32}},
              bubbles: true,
              composed: true,
            }));
        await microtasksFinished();

        assertTrue(composebox.isContextMenuOpen);
        assertFalse(composebox.showDropdown);
      });
});

declare global {
  interface Window {
    webkitSpeechRecognition: unknown;
  }
}

class MockSpeechRecognition {
  start() {}
  stop() {}
  abort() {}
}

suite('OmniboxEverywhereAppTest', () => {
  let app: OmniboxEverywhereAppElement;
  let testProxy: TestSearchboxBrowserProxy;
  let testEverywhereHandler: TestMock<OmniboxEverywherePageHandlerRemote>&
      OmniboxEverywherePageHandlerRemote;
  let testEverywherePage: OmniboxEverywherePageRemote;
  let mockPageHandler: TestMock<PageHandlerRemote>&PageHandlerRemote;

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    window.webkitSpeechRecognition = MockSpeechRecognition;

    loadTimeData.overrideValues({
      isFuseboxEnabled: true,
      searchboxVoiceSearch: true,
      searchboxLensSearch: true,
      omniboxPopupDebugEnabled: false,
      searchboxLayoutMode: 'normal',
      caretAnimationEnabled: true,
      composeboxAnimationDisabled: false,
      contextButtonShapeIsOblong: false,
      contextManagementInComposeboxEnabled: false,
      searchboxCr23Theming: true,
      searchboxCr23SteadyStateShadow: false,
      searchboxShowComposeEntrypoint: false,
      profileAvatarUrl: 'chrome://theme/IDR_PROFILE_AVATAR_26',
      profileName: 'Test Profile',
      profileEmail: 'test@example.com',
      omniboxEverywhereProfilePickerEnabled: false,
      smallLoomnibox: true,
      dynamicSizing: false,
      dynamicSizingWidth: 680,
      smallFont: false,
      isPersistentMode: true,
      omniboxEverywhereMostVisitedHideTitle: true,
      initialFreStage: 0,
      hasDefaultSearchEngine: true,
      searchEnginePlaceholderText: 'Search Google or type a URL',
      searchEngineIconPath:
          '//resources/cr_components/searchbox/icons/google_g_gradient.svg',
      searchEngineDarkModeIconPath:
          '//resources/cr_components/searchbox/icons/google_g_cr23.svg',
      composeboxCancelButtonTitle: 'Close AI Mode',
      composeboxCancelButtonTitleInput: 'Clear text',
    });

    const mostVisitedHandler = TestMock.fromClass(MostVisitedPageHandlerRemote);
    const {instance: mostVisitedInstance} =
        browserProxyFactory.createForTest(mostVisitedHandler);
    browserProxyFactory.setInstance(mostVisitedInstance);
    mostVisitedHandler.setResultFor(
        'getMostVisitedExpandedState', Promise.resolve({isExpanded: false}));

    testProxy = new TestSearchboxBrowserProxy();
    SearchboxBrowserProxy.setInstance(testProxy);
    testEverywhereHandler =
        TestMock.fromClass(OmniboxEverywherePageHandlerRemote);
    testEverywhereHandler.setResultFor(
        'getOtherEligibleProfilesForSwitch', Promise.resolve({profiles: []}));
    const {instance, remote} =
        omniboxEverywhereProxyFactory.createForTest(testEverywhereHandler);
    omniboxEverywhereProxyFactory.setInstance(instance);
    testEverywherePage = remote;
    mockPageHandler = TestMock.fromClass(PageHandlerRemote);
    ComposeboxProxyImpl.setInstance(new ComposeboxProxyImpl(
        mockPageHandler,
        testProxy.handler as unknown as SearchboxPageHandlerRemote,
        testProxy.callbackRouter as unknown as SearchboxPageCallbackRouter));

    app = document.createElement('omnibox-everywhere-app');
    document.body.appendChild(app);
    await microtasksFinished();
  });

  test('mousedown on a drag region prevents its default action', async () => {
    function mousedown(target: Element|null, button = 0): boolean {
      assertTrue(!!target);
      const event = new MouseEvent(
          'mousedown',
          {bubbles: true, composed: true, cancelable: true, button});
      target.dispatchEvent(event);
      return event.defaultPrevented;
    }

    // Pressing the background around the input and the dropdown would
    // otherwise move focus out of the input (closing the dropdown) and start a
    // selection.
    const searchbox =
        app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
    assertTrue(mousedown(searchbox.$.inputWrapper));
    assertTrue(
        mousedown(searchbox.shadowRoot.querySelector('.dropdownContainer')));
    // Right-clicks and presses on interactive (no-drag) elements keep their
    // default action.
    assertFalse(mousedown(searchbox.$.inputWrapper, /*button=*/ 2));
    assertFalse(mousedown(searchbox.$.input.inputElement));
    assertFalse(
        mousedown(searchbox.shadowRoot.querySelector('cr-searchbox-dropdown')!
                      .shadowRoot.querySelector('[part~="dropdown-content"]')));

    // Same for the composebox.
    searchbox.fire('open-composebox', {text: '', files: [], mode: 0, model: 0});
    await microtasksFinished();
    const composebox =
        app.shadowRoot.querySelector('omnibox-everywhere-composebox')!;
    assertTrue(!!composebox);
    assertTrue(mousedown(composebox));
    assertFalse(mousedown(composebox.$.composeboxInput.inputElement));
  });

  test('search engine info initializes from loadTimeData', async () => {
    const iconPath = 'chrome://favicon2/?iconUrl=https%3A%2F%2Fexample.com';
    const darkModeIconPath =
        '//resources/cr_components/searchbox/icons/google_g_cr23.svg';
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      hasDefaultSearchEngine: true,
      searchEnginePlaceholderText: 'Search Example or type a URL',
      searchEngineIconPath: iconPath,
      searchEngineDarkModeIconPath: darkModeIconPath,
    });
    const seededApp = document.createElement('omnibox-everywhere-app');
    document.body.appendChild(seededApp);
    await microtasksFinished();
    const seededSearchbox =
        seededApp.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
    assertDeepEquals(
        {
          placeholderText: 'Search Example or type a URL',
          iconPath,
          darkModeIconPath,
        },
        seededSearchbox.searchEngineInfo);

    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({hasDefaultSearchEngine: false});
    const noDseApp = document.createElement('omnibox-everywhere-app');
    document.body.appendChild(noDseApp);
    await microtasksFinished();
    const noDseSearchbox =
        noDseApp.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
    assertEquals(null, noDseSearchbox.searchEngineInfo);
  });

  test('search engine info persists across mode switches', async () => {
    const iconPath = 'chrome://favicon2/?iconUrl=https%3A%2F%2Fexample.com';
    testProxy.page.setSearchEngineInfo({
      placeholderText: 'Search Example or type a URL',
      iconPath,
      darkModeIconPath: iconPath,
    });
    await testProxy.page.$.flushForTesting();
    await microtasksFinished();
    const searchbox =
        app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
    assertEquals(iconPath, searchbox.searchEngineInfo?.iconPath);

    // The omnibox is re-created after the composebox closes and must not fall
    // back to neutral branding.
    searchbox.fire('open-composebox', {text: '', files: [], mode: 0, model: 0});
    await microtasksFinished();
    app.shadowRoot.querySelector('omnibox-everywhere-composebox')!.fire(
        'close-composebox');
    await microtasksFinished();
    const recreated =
        app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
    assertNotEquals(searchbox, recreated);
    assertEquals(iconPath, recreated.$.input.searchboxIcon);
  });

  test('open-voice-search opens voice search dialog overlay', async () => {
    const searchbox =
        app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
    searchbox.fire('open-voice-search');
    await microtasksFinished();

    const dialog =
        app.shadowRoot.querySelector<HTMLDialogElement>('#voiceSearchDialog');
    assertTrue(!!dialog);
    const voiceIcon =
        app.shadowRoot.querySelector<SearchboxIconElement>('#voiceSearchIcon');
    assertTrue(!!voiceIcon);
    const voiceSearch =
        app.shadowRoot.querySelector<ComposeboxVoiceSearchElement>(
            '#voiceSearch');
    assertTrue(!!voiceSearch);
    assertTrue(voiceSearch.audioWaveEnabled);
    assertTrue(voiceSearch.helperTextEnabled);
    assertTrue(voiceSearch.liveTranscriptEnabled);
    assertEquals(160, dialog.offsetHeight);

    // Verify multiline expansion using a sample line count in the supported
    // 1..7 range: 160px base height + (4 - 1) * 24px line-height = 232px.
    dialog.style.transition = 'none';
    voiceSearch.transcriptLines = 4;
    await microtasksFinished();
    assertEquals('4', app.style.getPropertyValue('--transcript-lines'));
    assertEquals(232, dialog.offsetHeight);
  });

  test(
      'voice search overlay icon follows search engine info and dark mode',
      async () => {
        const originalMatchMedia = window.matchMedia;
        const mediaQuery = Object.assign(new EventTarget(), {
          matches: false,
          media: '(prefers-color-scheme: dark)',
          onchange: null,
          addListener: () => {},
          removeListener: () => {},
        }) as unknown as MediaQueryList &
            {matches: boolean};
        window.matchMedia = (query: string) => {
          return query === '(prefers-color-scheme: dark)' ?
              mediaQuery :
              originalMatchMedia.call(window, query);
        };
        try {
          document.body.innerHTML = window.trustedTypes!.emptyHTML;
          const themedApp = document.createElement('omnibox-everywhere-app');
          document.body.appendChild(themedApp);
          await microtasksFinished();

          const searchbox =
              themedApp.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
          searchbox.fire('open-voice-search');
          await microtasksFinished();

          const icon = themedApp.shadowRoot.querySelector<SearchboxIconElement>(
              '#voiceSearchIcon')!;
          assertTrue(!!icon);
          assertTrue(icon.inSearchbox);
          assertEquals(
              '//resources/cr_components/searchbox/icons/google_g_gradient.svg',
              icon.defaultIcon);
          assertEquals(
              '//resources/cr_components/searchbox/icons/google_g_gradient.svg',
              searchbox.$.input.searchboxIcon);

          mediaQuery.matches = true;
          mediaQuery.dispatchEvent(new Event('change'));
          await microtasksFinished();
          assertEquals(
              '//resources/cr_components/searchbox/icons/google_g_cr23.svg',
              icon.defaultIcon);
          assertEquals(
              '//resources/cr_components/searchbox/icons/google_g_cr23.svg',
              searchbox.$.input.searchboxIcon);

          mediaQuery.matches = false;
          mediaQuery.dispatchEvent(new Event('change'));
          await microtasksFinished();
          assertEquals(
              '//resources/cr_components/searchbox/icons/google_g_gradient.svg',
              icon.defaultIcon);
          assertEquals(
              '//resources/cr_components/searchbox/icons/google_g_gradient.svg',
              searchbox.$.input.searchboxIcon);

          const nonGoogleIcon =
              'chrome://favicon2/?iconUrl=https%3A%2F%2Fexample.com';
          testProxy.page.setSearchEngineInfo({
            placeholderText: 'Search Example or type a URL',
            iconPath: nonGoogleIcon,
            darkModeIconPath: nonGoogleIcon,
          });
          await testProxy.page.$.flushForTesting();
          await microtasksFinished();
          assertEquals(nonGoogleIcon, icon.defaultIcon);

          // Removing the DSE while dictating in searchbox mode closes the
          // overlay since spoken queries have no default search engine.
          const firstDialog =
              themedApp.shadowRoot.querySelector<HTMLDialogElement>(
                  '#voiceSearchDialog')!;
          testProxy.page.setSearchEngineInfo(null);
          await testProxy.page.$.flushForTesting();
          await microtasksFinished();
          assertFalse(
              !!themedApp.shadowRoot.querySelector('#voiceSearchDialog'));

          // In composebox mode, voice search submits to AI Mode, so clearing
          // the DSE keeps the overlay open and falls back to the search loupe.
          testProxy.page.setSearchEngineInfo({
            placeholderText: 'Search Example or type a URL',
            iconPath: nonGoogleIcon,
            darkModeIconPath: nonGoogleIcon,
          });
          await testProxy.page.$.flushForTesting();
          await microtasksFinished();
          searchbox.fire(
              'open-composebox', {text: '', files: [], mode: 0, model: 0});
          await microtasksFinished();
          themedApp.shadowRoot.querySelector('omnibox-everywhere-composebox')!
              .fire('open-voice-search');
          await microtasksFinished();
          // A stale queued `close` event from the previously detached dialog
          // must not close the newly opened overlay.
          firstDialog.dispatchEvent(new Event('close'));
          await microtasksFinished();
          const composeboxIcon =
              themedApp.shadowRoot.querySelector<SearchboxIconElement>(
                  '#voiceSearchIcon')!;
          assertTrue(!!composeboxIcon);
          assertEquals(nonGoogleIcon, composeboxIcon.defaultIcon);

          testProxy.page.setSearchEngineInfo(null);
          await testProxy.page.$.flushForTesting();
          await microtasksFinished();
          assertTrue(
              !!themedApp.shadowRoot.querySelector('#voiceSearchDialog'));
          assertEquals(
              '//resources/cr_components/searchbox/icons/search_cr23.svg',
              composeboxIcon.defaultIcon);

          // Closing composebox (e.g. when AI Mode becomes ineligible) also
          // closes the voice search overlay so an AI Mode dictation does not
          // carry over into searchbox mode.
          testProxy.page.updateAimPopupEligibility(false);
          await testProxy.page.$.flushForTesting();
          await microtasksFinished();
          assertFalse(
              !!themedApp.shadowRoot.querySelector('#voiceSearchDialog'));
        } finally {
          window.matchMedia = originalMatchMedia;
        }
      });

  test(
      'clicking voice search button opens voice search dialog overlay and handles permission prompt',
      async () => {
        const searchbox =
            app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
        const voiceBtn = searchbox.shadowRoot.querySelector<HTMLElement>(
            '#voiceSearchButton')!;
        assertTrue(!!voiceBtn);
        voiceBtn.click();
        await microtasksFinished();

        const dialog = app.shadowRoot.querySelector<HTMLDialogElement>(
            '#voiceSearchDialog');
        assertTrue(!!dialog);
        const voiceSearch = app.shadowRoot.querySelector('#voiceSearch')!;
        assertTrue(!!voiceSearch);
        const glow = app.shadowRoot.querySelector<SearchAnimatedGlowElement>(
            '#voiceSearchGlow');
        assertTrue(!!glow);

        // Verify permission prompt showing state is handled.
        voiceSearch.dispatchEvent(new CustomEvent('voice-permission-changed', {
          detail: {
            isOpened: true,
            width: 100,
            height: 200,
          },
          bubbles: true,
          composed: true,
        }));
        await microtasksFinished();
        assertTrue(voiceSearch.classList.contains('permission-prompt-showing'));
        assertTrue(glow.classList.contains('permission-prompt-showing'));
        assertTrue(app.classList.contains('has-permission-prompt'));
        assertFalse(glow.isListening);
        assertEquals(
            '200px',
            app.style.getPropertyValue('--voice-search-minimum-height'));
        assertEquals(
            '100px',
            app.style.getPropertyValue('--voice-search-minimum-width'));

        // Verify permission prompt closed state is handled.
        voiceSearch.dispatchEvent(new CustomEvent('voice-permission-changed', {
          detail: {
            isOpened: false,
            width: 0,
            height: 0,
          },
          bubbles: true,
          composed: true,
        }));
        await microtasksFinished();
        assertFalse(
            voiceSearch.classList.contains('permission-prompt-showing'));
        assertFalse(glow.classList.contains('permission-prompt-showing'));
        assertFalse(app.classList.contains('has-permission-prompt'));
        assertTrue(glow.isListening);
        assertEquals(
            '', app.style.getPropertyValue('--voice-search-minimum-height'));
        assertEquals(
            '', app.style.getPropertyValue('--voice-search-minimum-width'));
      });

  test(
      'clicking voice search button in composebox opens voice search dialog' +
          ' overlay and handles permission prompt',
      async () => {
        const searchbox =
            app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
        searchbox.fire('open-composebox', {
          text: '',
          files: [],
          mode: 0,
          model: 0,
        });
        await microtasksFinished();

        const composebox =
            app.shadowRoot.querySelector('omnibox-everywhere-composebox')!;
        assertTrue(!!composebox);
        const voiceBtn = composebox.shadowRoot.querySelector<HTMLElement>(
            '#voiceSearchButton')!;
        assertTrue(!!voiceBtn);
        voiceBtn.click();
        await microtasksFinished();

        const dialog = app.shadowRoot.querySelector<HTMLDialogElement>(
            '#voiceSearchDialog');
        assertTrue(!!dialog);
        const voiceSearch = app.shadowRoot.querySelector('#voiceSearch')!;
        assertTrue(!!voiceSearch);
        const glow = app.shadowRoot.querySelector<SearchAnimatedGlowElement>(
            '#voiceSearchGlow');
        assertTrue(!!glow);

        // Verify permission prompt showing state is handled in composebox mode.
        voiceSearch.dispatchEvent(new CustomEvent('voice-permission-changed', {
          detail: {
            isOpened: true,
            width: 100,
            height: 200,
          },
          bubbles: true,
          composed: true,
        }));
        await microtasksFinished();
        assertTrue(voiceSearch.classList.contains('permission-prompt-showing'));
        assertTrue(glow.classList.contains('permission-prompt-showing'));
        assertTrue(app.classList.contains('has-permission-prompt'));
        assertFalse(glow.isListening);
        assertEquals(
            '200px',
            app.style.getPropertyValue('--voice-search-minimum-height'));
        assertEquals(
            '100px',
            app.style.getPropertyValue('--voice-search-minimum-width'));

        // Verify permission prompt closed state is handled in composebox mode.
        voiceSearch.dispatchEvent(new CustomEvent('voice-permission-changed', {
          detail: {
            isOpened: false,
            width: 0,
            height: 0,
          },
          bubbles: true,
          composed: true,
        }));
        await microtasksFinished();
        assertFalse(
            voiceSearch.classList.contains('permission-prompt-showing'));
        assertFalse(glow.classList.contains('permission-prompt-showing'));
        assertFalse(app.classList.contains('has-permission-prompt'));
        assertTrue(glow.isListening);
        assertEquals(
            '', app.style.getPropertyValue('--voice-search-minimum-height'));
        assertEquals(
            '', app.style.getPropertyValue('--voice-search-minimum-width'));
      });

  test(
      'voice search final result submits query and closes dialog', async () => {
        const searchbox =
            app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
        searchbox.fire('open-voice-search');
        await microtasksFinished();

        const voiceSearch = app.shadowRoot.querySelector('#voiceSearch')!;
        assertTrue(!!voiceSearch);

        voiceSearch.dispatchEvent(new CustomEvent('voice-search-final-result', {
          detail: 'test query from speech',
          bubbles: true,
          composed: true,
        }));
        await microtasksFinished();

        const dialog = app.shadowRoot.querySelector('#voiceSearchDialog');
        assertFalse(!!dialog);

        assertTrue(!!searchbox);
        assertEquals('', searchbox.$.input.inputElement.value);

        await testProxy.handler.whenCalled('submitQuery');
        const args = testProxy.handler.getArgs('submitQuery')[0];
        assertEquals('test query from speech', args[0]);
        assertEquals(0, args[1]);  // mouse_button
        assertFalse(args[2]);      // alt_key
        assertFalse(args[3]);      // ctrl_key
        assertFalse(args[4]);      // meta_key
        assertFalse(args[5]);      // shift_key
        assertTrue(args[6]);       // is_voice_search
      });

  test('submitting composebox switches out of composebox mode', async () => {
    const searchbox =
        app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
    searchbox.setInputText('searchbox text');
    searchbox.fire(
        'open-composebox',
        {text: 'searchbox text', files: [], mode: 0, model: 0});
    await microtasksFinished();

    const composebox =
        app.shadowRoot.querySelector('omnibox-everywhere-composebox')!;
    assertTrue(!!composebox);

    composebox.fire('composebox-submit');
    await microtasksFinished();

    assertFalse(
        !!app.shadowRoot.querySelector('omnibox-everywhere-composebox'));
    const restoredSearchbox =
        app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
    assertTrue(!!restoredSearchbox);
    assertEquals('', restoredSearchbox.$.input.inputElement.value);
  });

  test(
      'disabling aim popup eligibility closes active composebox mode',
      async () => {
        const searchbox =
            app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
        searchbox.fire(
            'open-composebox',
            {text: 'draft text', files: [], mode: 0, model: 0});
        await microtasksFinished();

        const composebox =
            app.shadowRoot.querySelector('omnibox-everywhere-composebox')!;
        assertTrue(!!composebox);

        testProxy.page.updateAimPopupEligibility(false);
        await microtasksFinished();

        assertFalse(
            !!app.shadowRoot.querySelector('omnibox-everywhere-composebox'));
        const restoredSearchbox =
            app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
        assertTrue(!!restoredSearchbox);
      });

  test(
      'mode transitions call setIsComposebox on browser proxy handler',
      async () => {
        const searchbox =
            app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
        searchbox.fire(
            'open-composebox', {text: '', files: [], mode: 0, model: 0});
        await microtasksFinished();

        let isComposebox =
            await testEverywhereHandler.whenCalled('setIsComposebox');
        assertTrue(isComposebox);
        testEverywhereHandler.reset();

        const composebox =
            app.shadowRoot.querySelector('omnibox-everywhere-composebox')!;
        assertTrue(!!composebox);

        composebox.fire('close-composebox');
        await microtasksFinished();

        isComposebox =
            await testEverywhereHandler.whenCalled('setIsComposebox');
        assertFalse(isComposebox);
        testEverywhereHandler.reset();

        // Reopen composebox and verify query submission cleans up UI without
        // calling setIsComposebox across Mojo.
        searchbox.fire(
            'open-composebox', {text: 'query', files: [], mode: 0, model: 0});
        await microtasksFinished();
        isComposebox =
            await testEverywhereHandler.whenCalled('setIsComposebox');
        assertTrue(isComposebox);
        testEverywhereHandler.reset();

        const activeComposebox =
            app.shadowRoot.querySelector('omnibox-everywhere-composebox')!;
        assertTrue(!!activeComposebox);
        activeComposebox.fire('composebox-submit');
        await microtasksFinished();

        assertEquals(0, testEverywhereHandler.getCallCount('setIsComposebox'));
        const restoredSearchbox =
            app.shadowRoot.querySelector('omnibox-everywhere-omnibox');
        assertTrue(!!restoredSearchbox);
      });

  test(
      'voice search final result in composebox submits query and closes dialog',
      async () => {
        const searchbox =
            app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
        searchbox.fire(
            'open-composebox', {text: '', files: [], mode: 0, model: 0});
        await microtasksFinished();

        const composebox =
            app.shadowRoot.querySelector('omnibox-everywhere-composebox')!;
        assertTrue(!!composebox);

        composebox.fire('open-voice-search');
        await microtasksFinished();

        const voiceSearch = app.shadowRoot.querySelector('#voiceSearch')!;
        assertTrue(!!voiceSearch);

        voiceSearch.dispatchEvent(new CustomEvent('voice-search-final-result', {
          detail: 'composebox speech query',
          bubbles: true,
          composed: true,
        }));
        await microtasksFinished();

        const dialog = app.shadowRoot.querySelector('#voiceSearchDialog');
        assertFalse(!!dialog);

        await testProxy.handler.whenCalled('submitQuery');
        const args = testProxy.handler.getArgs('submitQuery')[0];
        assertEquals('composebox speech query', args[0]);
        assertTrue(args[6]);  // is_voice_search
      });

  test(
      'stopping voice search fills input plate without submitting',
      async () => {
        const searchbox =
            app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
        searchbox.fire('open-voice-search');
        await microtasksFinished();

        const voiceSearch = app.shadowRoot.querySelector('#voiceSearch')!;
        assertTrue(!!voiceSearch);

        voiceSearch.dispatchEvent(new CustomEvent('recording-stopped', {
          detail: 'stopped speech query',
          bubbles: true,
          composed: true,
        }));
        await microtasksFinished();

        const dialog = app.shadowRoot.querySelector('#voiceSearchDialog');
        assertFalse(!!dialog);

        assertEquals(
            'stopped speech query', searchbox.$.input.inputElement.value);
        assertEquals(0, testProxy.handler.getCallCount('submitQuery'));
      });

  test(
      'stopping voice search in composebox fills input plate without ' +
          'submitting',
      async () => {
        const searchbox =
            app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
        searchbox.fire(
            'open-composebox', {text: '', files: [], mode: 0, model: 0});
        await microtasksFinished();

        const composebox =
            app.shadowRoot.querySelector('omnibox-everywhere-composebox')!;
        assertTrue(!!composebox);

        composebox.fire('open-voice-search');
        await microtasksFinished();

        const voiceSearch = app.shadowRoot.querySelector('#voiceSearch')!;
        assertTrue(!!voiceSearch);

        voiceSearch.dispatchEvent(new CustomEvent('recording-stopped', {
          detail: 'composebox stopped speech query',
          bubbles: true,
          composed: true,
        }));
        await microtasksFinished();

        const dialog = app.shadowRoot.querySelector('#voiceSearchDialog');
        assertFalse(!!dialog);

        assertEquals(
            'composebox stopped speech query',
            getInputValue(composebox.$.composeboxInput.inputElement));
        assertEquals(0, testProxy.handler.getCallCount('submitQuery'));
      });

  test('voice search cancel closes dialog overlay', async () => {
    const searchbox =
        app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
    searchbox.fire('open-voice-search');
    await microtasksFinished();

    const voiceSearch = app.shadowRoot.querySelector('#voiceSearch')!;
    assertTrue(!!voiceSearch);

    voiceSearch.dispatchEvent(new CustomEvent('voice-search-cancel', {
      bubbles: true,
      composed: true,
    }));
    await microtasksFinished();

    const dialog = app.shadowRoot.querySelector('#voiceSearchDialog');
    assertFalse(!!dialog);
  });

  test(
      'voice permission changed updates CSS class and dimensions', async () => {
        const searchbox =
            app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
        searchbox.fire('open-voice-search');
        await microtasksFinished();

        const voiceSearch = app.shadowRoot.querySelector('#voiceSearch')!;
        assertTrue(!!voiceSearch);
        const glow = app.shadowRoot.querySelector<SearchAnimatedGlowElement>(
            '#voiceSearchGlow');
        assertTrue(!!glow);

        // Initial state: no prompt class or minimum dimensions set on host.
        assertFalse(app.classList.contains('has-permission-prompt'));
        assertEquals(
            '', app.style.getPropertyValue('--voice-search-minimum-height'));
        assertEquals(
            '', app.style.getPropertyValue('--voice-search-minimum-width'));

        voiceSearch.dispatchEvent(new CustomEvent('voice-permission-changed', {
          detail: {
            isOpened: true,
            height: 120,
            width: 250,
          },
          bubbles: true,
          composed: true,
        }));
        await microtasksFinished();

        assertTrue(voiceSearch.classList.contains('permission-prompt-showing'));
        assertTrue(glow.classList.contains('permission-prompt-showing'));
        assertTrue(app.classList.contains('has-permission-prompt'));
        assertFalse(glow.isListening);
        assertEquals(
            '120px',
            app.style.getPropertyValue('--voice-search-minimum-height'));
        assertEquals(
            '250px',
            app.style.getPropertyValue('--voice-search-minimum-width'));

        voiceSearch.dispatchEvent(new CustomEvent('voice-permission-changed', {
          detail: {
            isOpened: false,
            height: 0,
            width: 0,
          },
          bubbles: true,
          composed: true,
        }));
        await microtasksFinished();

        assertFalse(
            voiceSearch.classList.contains('permission-prompt-showing'));
        assertFalse(glow.classList.contains('permission-prompt-showing'));
        assertFalse(app.classList.contains('has-permission-prompt'));
        assertTrue(glow.isListening);
        assertEquals(
            '', app.style.getPropertyValue('--voice-search-minimum-height'));
        assertEquals(
            '', app.style.getPropertyValue('--voice-search-minimum-width'));
      });

  test(
      'open-voice-search reflects attribute on app and hides MV tiles and ' +
          'content',
      async () => {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        loadTimeData.overrideValues({
          omniboxEverywhereMostVisitedEnabled: true,
          initialFreStage: 0,
        });
        const mvHandler = TestMock.fromClass(MostVisitedPageHandlerRemote);
        const {instance: mvInstance, remote: mvRemote} =
            browserProxyFactory.createForTest(mvHandler);
        browserProxyFactory.setInstance(mvInstance);
        mvHandler.setResultFor(
            'getMostVisitedExpandedState',
            Promise.resolve({isExpanded: false}));

        const appWithMv = document.createElement('omnibox-everywhere-app');
        document.body.appendChild(appWithMv);
        await microtasksFinished();

        const testTiles = [{
          title: 'Google',
          titleDirection: TextDirection.LEFT_TO_RIGHT,
          url: 'https://www.google.com/',
          source: 0,
          titleSource: 0,
          isQueryTile: false,
          allowUserEdit: false,
          allowUserDelete: false,
        }];
        mvRemote.setMostVisitedInfo({
          customLinksEnabled: false,
          enterpriseShortcutsEnabled: false,
          tiles: testTiles,
          visible: true,
        });
        await mvRemote.$.flushForTesting();
        await microtasksFinished();

        const searchbox =
            appWithMv.shadowRoot.querySelector('omnibox-everywhere-omnibox');
        const mvContainer = appWithMv.shadowRoot.querySelector<HTMLElement>(
            '#mostVisitedContainer');
        const content = appWithMv.$.content;
        assertTrue(!!searchbox);
        assertTrue(!!mvContainer);
        assertFalse(appWithMv.hasAttribute('show-voice-search-overlay_'));
        assertEquals('flex', window.getComputedStyle(mvContainer).display);

        searchbox.fire('open-voice-search');
        await microtasksFinished();

        assertTrue(appWithMv.hasAttribute('show-voice-search-overlay_'));

        const dialog = appWithMv.shadowRoot.querySelector<HTMLDialogElement>(
            '#voiceSearchDialog');
        assertTrue(!!dialog);
        assertTrue(dialog.open);

        assertEquals('none', window.getComputedStyle(content).display);
        assertEquals(null, mvContainer.offsetParent);

        const voiceSearch = appWithMv.shadowRoot.querySelector('#voiceSearch');
        assertTrue(!!voiceSearch);
        voiceSearch.dispatchEvent(new CustomEvent('voice-search-cancel', {
          bubbles: true,
          composed: true,
        }));
        await microtasksFinished();

        assertFalse(appWithMv.hasAttribute('show-voice-search-overlay_'));
        assertFalse(!!appWithMv.shadowRoot.querySelector('#voiceSearchDialog'));
        assertEquals('block', window.getComputedStyle(content).display);
        assertEquals('flex', window.getComputedStyle(mvContainer).display);
      });

  test(
      'MVT container hides when context menu, screenshot menu, or user input is present',
      async () => {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        loadTimeData.overrideValues({
          omniboxEverywhereMostVisitedEnabled: true,
          initialFreStage: 0,
        });
        const mvHandler = TestMock.fromClass(MostVisitedPageHandlerRemote);
        const {instance: mvInstance, remote: mvRemote} =
            browserProxyFactory.createForTest(mvHandler);
        browserProxyFactory.setInstance(mvInstance);
        mvHandler.setResultFor(
            'getMostVisitedExpandedState',
            Promise.resolve({isExpanded: false}));

        const appWithMv = document.createElement('omnibox-everywhere-app');
        document.body.appendChild(appWithMv);
        await microtasksFinished();

        const testTiles = [{
          title: 'Google',
          titleDirection: TextDirection.LEFT_TO_RIGHT,
          url: 'https://www.google.com/',
          source: 0,
          titleSource: 0,
          isQueryTile: false,
          allowUserEdit: false,
          allowUserDelete: false,
        }];
        mvRemote.setMostVisitedInfo({
          customLinksEnabled: false,
          enterpriseShortcutsEnabled: false,
          tiles: testTiles,
          visible: true,
        });
        await mvRemote.$.flushForTesting();
        await microtasksFinished();

        const searchbox =
            appWithMv.shadowRoot.querySelector('omnibox-everywhere-omnibox');
        const mvContainer = appWithMv.shadowRoot.querySelector<HTMLElement>(
            '#mostVisitedContainer');
        assertTrue(!!searchbox);
        assertTrue(!!mvContainer);
        assertEquals('flex', window.getComputedStyle(mvContainer).display);

        // Opening context (plus) menu hides MVT container.
        searchbox.isContextMenuOpen = true;
        await microtasksFinished();
        assertEquals('none', window.getComputedStyle(mvContainer).display);

        // Closing context menu restores MVT container.
        searchbox.isContextMenuOpen = false;
        await microtasksFinished();
        assertEquals('flex', window.getComputedStyle(mvContainer).display);

        // Opening screenshot (lens) menu hides MVT container.
        searchbox.isScreenshotMenuOpen = true;
        await microtasksFinished();
        assertEquals('none', window.getComputedStyle(mvContainer).display);

        // Closing screenshot menu restores MVT container.
        searchbox.isScreenshotMenuOpen = false;
        await microtasksFinished();
        assertEquals('flex', window.getComputedStyle(mvContainer).display);

        // Opening overflow menu hides MVT container.
        searchbox.isOverflowMenuOpen = true;
        await microtasksFinished();
        assertEquals('none', window.getComputedStyle(mvContainer).display);

        // Closing overflow menu restores MVT container.
        searchbox.isOverflowMenuOpen = false;
        await microtasksFinished();
        assertEquals('flex', window.getComputedStyle(mvContainer).display);

        // Having user input hides MVT container even if dropdown is not
        // visible.
        searchbox.setInputText('query');
        await microtasksFinished();
        assertFalse(searchbox.dropdownIsVisible);
        assertEquals('none', window.getComputedStyle(mvContainer).display);

        // Clearing input text restores MVT container.
        searchbox.setInputText('');
        await microtasksFinished();
        assertEquals('flex', window.getComputedStyle(mvContainer).display);
      });

  test('dynamic MVT visibility updates container visibility', async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      omniboxEverywhereMostVisitedEnabled: true,
      initialFreStage: 0,
    });
    const mvHandler = TestMock.fromClass(MostVisitedPageHandlerRemote);
    const {instance: mvInstance, remote: mvRemote} =
        browserProxyFactory.createForTest(mvHandler);
    browserProxyFactory.setInstance(mvInstance);
    mvHandler.setResultFor(
        'getMostVisitedExpandedState', Promise.resolve({isExpanded: false}));

    const appWithMv = document.createElement('omnibox-everywhere-app');
    document.body.appendChild(appWithMv);
    await microtasksFinished();

    const mvContainer = appWithMv.shadowRoot.querySelector<HTMLElement>(
        '#mostVisitedContainer');
    const mostVisited = appWithMv.shadowRoot.querySelector('cr-most-visited');
    assertTrue(!!mvContainer);
    assertTrue(!!mostVisited);
    assertTrue(mvContainer.hidden);

    const testTiles = [{
      title: 'Google',
      titleDirection: TextDirection.LEFT_TO_RIGHT,
      url: 'https://www.google.com/',
      source: 0,
      titleSource: 0,
      isQueryTile: false,
      allowUserEdit: false,
      allowUserDelete: false,
    }];

    mvRemote.setMostVisitedInfo({
      customLinksEnabled: false,
      enterpriseShortcutsEnabled: false,
      tiles: testTiles,
      visible: true,
    });
    await mvRemote.$.flushForTesting();
    await microtasksFinished();

    assertFalse(mvContainer.hidden);

    mvRemote.setMostVisitedInfo({
      customLinksEnabled: false,
      enterpriseShortcutsEnabled: false,
      tiles: testTiles,
      visible: false,
    });
    await mvRemote.$.flushForTesting();
    await microtasksFinished();

    assertTrue(mvContainer.hidden);
  });

  test(
      'clicking MVT close button calls onDismissMostVisited and hides ' +
          'container',
      async () => {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        loadTimeData.overrideValues({
          omniboxEverywhereMostVisitedEnabled: true,
          initialFreStage: 0,
        });
        const mvHandler = TestMock.fromClass(MostVisitedPageHandlerRemote);
        const {instance: mvInstance, remote: mvRemote} =
            browserProxyFactory.createForTest(mvHandler);
        browserProxyFactory.setInstance(mvInstance);
        mvHandler.setResultFor(
            'getMostVisitedExpandedState',
            Promise.resolve({isExpanded: false}));

        const appWithMv = document.createElement('omnibox-everywhere-app');
        document.body.appendChild(appWithMv);
        await microtasksFinished();

        const mvContainer = appWithMv.shadowRoot.querySelector<HTMLElement>(
            '#mostVisitedContainer');
        const mostVisited =
            appWithMv.shadowRoot.querySelector<HTMLElement>('#mostVisited');
        const closeButton =
            appWithMv.shadowRoot.querySelector<HTMLButtonElement>(
                '#mostVisitedCloseButton');
        assertTrue(!!mvContainer);
        assertTrue(!!mostVisited);
        assertTrue(!!closeButton);
        // Close button is placed after <cr-most-visited> in DOM tab order.
        assertEquals(closeButton, mostVisited.nextElementSibling);

        const testTiles = [{
          title: 'Google',
          titleDirection: TextDirection.LEFT_TO_RIGHT,
          url: 'https://www.google.com/',
          source: 0,
          titleSource: 0,
          isQueryTile: false,
          allowUserEdit: false,
          allowUserDelete: false,
        }];

        mvRemote.setMostVisitedInfo({
          customLinksEnabled: false,
          enterpriseShortcutsEnabled: false,
          tiles: testTiles,
          visible: true,
        });
        await mvRemote.$.flushForTesting();
        await microtasksFinished();

        assertFalse(mvContainer.hidden);
        // Steady state has opacity 0 and pointer-events none.
        const closeButtonStyle = window.getComputedStyle(closeButton);
        assertEquals('0', closeButtonStyle.opacity);
        assertEquals('none', closeButtonStyle.pointerEvents);
        assertEquals(
            loadTimeData.getString('close'),
            closeButton.getAttribute('aria-label'));

        closeButton.click();
        await testEverywhereHandler.whenCalled('onDismissMostVisited');
        await microtasksFinished();

        assertEquals(
            1, testEverywhereHandler.getCallCount('onDismissMostVisited'));
        assertTrue(mvContainer.hidden);
      });

  test(
      'MVT remains mounted and hidden during FRE, unhiding when FRE dismissed',
      async () => {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        loadTimeData.overrideValues({
          omniboxEverywhereMostVisitedEnabled: true,
          initialFreStage: FreStage.kIntroModal,
        });
        const mvHandler = TestMock.fromClass(MostVisitedPageHandlerRemote);
        const {instance: mvInstance, remote: mvRemote} =
            browserProxyFactory.createForTest(mvHandler);
        browserProxyFactory.setInstance(mvInstance);
        mvHandler.setResultFor(
            'getMostVisitedExpandedState',
            Promise.resolve({isExpanded: false}));

        const appWithMv = document.createElement('omnibox-everywhere-app');
        document.body.appendChild(appWithMv);
        await microtasksFinished();

        const mvContainer = appWithMv.shadowRoot.querySelector<HTMLElement>(
            '#mostVisitedContainer');
        const mostVisited =
            appWithMv.shadowRoot.querySelector('cr-most-visited');
        assertTrue(!!mvContainer);
        assertTrue(!!mostVisited);
        assertTrue(mvContainer.hidden);

        const testTiles = [{
          title: 'Google',
          titleDirection: TextDirection.LEFT_TO_RIGHT,
          url: 'https://www.google.com/',
          source: 0,
          titleSource: 0,
          isQueryTile: false,
          allowUserEdit: false,
          allowUserDelete: false,
        }];

        mvRemote.setMostVisitedInfo({
          customLinksEnabled: false,
          enterpriseShortcutsEnabled: false,
          tiles: testTiles,
          visible: true,
        });
        await mvRemote.$.flushForTesting();
        await microtasksFinished();

        // Still hidden because FRE modal is active.
        assertTrue(mvContainer.hidden);

        // Transition FRE to kNone.
        testProxy.page.setFreState({
          stage: FreStage.kNone,
          currentHotkeyTokens: [],
          isGoogleDse: true,
        });
        await microtasksFinished();

        // Now unhidden.
        assertFalse(mvContainer.hidden);
      });

  test('Lens help bubble hides MVT container until dismissed', async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      omniboxEverywhereMostVisitedEnabled: true,
      initialFreStage: 0,
    });
    const mvHandler = TestMock.fromClass(MostVisitedPageHandlerRemote);
    const {instance: mvInstance, remote: mvRemote} =
        browserProxyFactory.createForTest(mvHandler);
    browserProxyFactory.setInstance(mvInstance);
    mvHandler.setResultFor(
        'getMostVisitedExpandedState', Promise.resolve({isExpanded: false}));

    const appWithMv = document.createElement('omnibox-everywhere-app');
    document.body.appendChild(appWithMv);
    await microtasksFinished();

    const mvContainer = appWithMv.shadowRoot.querySelector<HTMLElement>(
        '#mostVisitedContainer')!;
    const omnibox =
        appWithMv.shadowRoot.querySelector<OmniboxEverywhereOmniboxElement>(
            'omnibox-everywhere-omnibox')!;
    assertTrue(!!mvContainer);
    assertTrue(!!omnibox);

    mvRemote.setMostVisitedInfo({
      customLinksEnabled: false,
      enterpriseShortcutsEnabled: false,
      tiles: [{
        title: 'Google',
        titleDirection: TextDirection.LEFT_TO_RIGHT,
        url: 'https://www.google.com/',
        source: 0,
        titleSource: 0,
        isQueryTile: false,
        allowUserEdit: false,
        allowUserDelete: false,
      }],
      visible: true,
    });
    await mvRemote.$.flushForTesting();
    await microtasksFinished();

    assertNotEquals('none', getComputedStyle(mvContainer).display);

    omnibox.isLensHelpBubbleShowing = true;
    await microtasksFinished();
    assertTrue(omnibox.hasAttribute('is-lens-help-bubble-showing'));
    assertEquals('none', getComputedStyle(mvContainer).display);

    omnibox.isLensHelpBubbleShowing = false;
    await microtasksFinished();
    assertFalse(omnibox.hasAttribute('is-lens-help-bubble-showing'));
    assertNotEquals('none', getComputedStyle(mvContainer).display);
  });

  test('smallLoomnibox controls max-tiles and attribute', async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      omniboxEverywhereMostVisitedEnabled: true,
      smallLoomnibox: true,
      initialFreStage: 0,
    });
    const smallApp = document.createElement('omnibox-everywhere-app');
    document.body.appendChild(smallApp);
    await microtasksFinished();

    assertTrue(smallApp.hasAttribute('small-loomnibox'));
    const mv = smallApp.shadowRoot.querySelector('cr-most-visited')!;
    assertTrue(!!mv);
    assertEquals('3', mv.getAttribute('max-tiles'));

    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      omniboxEverywhereMostVisitedEnabled: true,
      smallLoomnibox: false,
      initialFreStage: 0,
    });
    const normalApp = document.createElement('omnibox-everywhere-app');
    document.body.appendChild(normalApp);
    await microtasksFinished();

    assertFalse(normalApp.hasAttribute('small-loomnibox'));
    const normalMv = normalApp.shadowRoot.querySelector('cr-most-visited')!;
    assertTrue(!!normalMv);
    assertEquals('5', normalMv.getAttribute('max-tiles'));
  });

  test(
      'dynamicSizing in persistent mode updates max-tiles based on state',
      async () => {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        loadTimeData.overrideValues({
          omniboxEverywhereMostVisitedEnabled: true,
          dynamicSizing: true,
          isPersistentMode: true,
          initialFreStage: 0,
        });
        const dynamicApp = document.createElement('omnibox-everywhere-app');
        document.body.appendChild(dynamicApp);
        await microtasksFinished();

        const mv = dynamicApp.shadowRoot.querySelector('cr-most-visited')!;
        assertTrue(!!mv);
        const searchbox =
            dynamicApp.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
        assertTrue(!!searchbox);

        // Persistent mode starts expanded on cold start, and demoting shrinks
        // to the 408px resting state (3 tiles).
        assertFalse(dynamicApp.hasAttribute('small-loomnibox'));
        assertEquals('5', mv.getAttribute('max-tiles'));

        // Demote window enters resting state in persistent mode.
        testEverywherePage.onDemoted();
        await testEverywherePage.$.flushForTesting();
        await microtasksFinished();
        assertTrue(dynamicApp.hasAttribute('small-loomnibox'));
        assertEquals('3', mv.getAttribute('max-tiles'));

        // Focus window (active state) keeps small-loomnibox until the text
        // input is focused, then expands searchbox and MVT to 5 tiles.
        window.dispatchEvent(new Event('focus'));
        await microtasksFinished();
        assertTrue(dynamicApp.hasAttribute('small-loomnibox'));
        assertEquals('3', mv.getAttribute('max-tiles'));
        assertTrue(window.getComputedStyle(dynamicApp)
                       .transitionProperty.includes('width'));
        assertEquals(
            '220ms',
            window.getComputedStyle(dynamicApp)
                .getPropertyValue('--loomnibox-animation-duration')
                .trim());

        searchbox.$.input.inputElement.dispatchEvent(
            new FocusEvent('focusin', {bubbles: true, composed: true}));
        await microtasksFinished();
        assertFalse(dynamicApp.hasAttribute('small-loomnibox'));
        assertEquals('5', mv.getAttribute('max-tiles'));
        assertEquals(
            '340ms',
            window.getComputedStyle(dynamicApp)
                .getPropertyValue('--loomnibox-animation-duration')
                .trim());

        // A transient window blur (e.g. a native menu) keeps it expanded; only
        // demotion shrinks it back.
        window.dispatchEvent(new Event('blur'));
        await microtasksFinished();
        assertFalse(dynamicApp.hasAttribute('small-loomnibox'));
        testEverywherePage.onDemoted();
        await testEverywherePage.$.flushForTesting();
        await microtasksFinished();
        assertTrue(dynamicApp.hasAttribute('small-loomnibox'));
        assertEquals('3', mv.getAttribute('max-tiles'));
      });

  test(
      'dynamicSizing jumps MVT between 3 and 5 tiles without hiding or ' +
          'animating',
      async () => {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        loadTimeData.overrideValues({
          omniboxEverywhereMostVisitedEnabled: true,
          dynamicSizing: true,
          isPersistentMode: true,
          initialFreStage: 0,
        });
        const mvHandler = TestMock.fromClass(MostVisitedPageHandlerRemote);
        const {instance: mvInstance, remote: mvRemote} =
            browserProxyFactory.createForTest(mvHandler);
        browserProxyFactory.setInstance(mvInstance);
        mvHandler.setResultFor(
            'getMostVisitedExpandedState',
            Promise.resolve({isExpanded: false}));

        const dynamicApp = document.createElement('omnibox-everywhere-app');
        document.body.appendChild(dynamicApp);
        await microtasksFinished();

        const testTiles = Array.from({length: 5}, (_, i) => {
          return {
            title: `Site ${i}`,
            titleDirection: TextDirection.LEFT_TO_RIGHT,
            url: `https://site${i}.example/`,
            source: 0,
            titleSource: 0,
            isQueryTile: false,
            allowUserEdit: false,
            allowUserDelete: false,
          };
        });
        mvRemote.setMostVisitedInfo({
          customLinksEnabled: false,
          enterpriseShortcutsEnabled: false,
          tiles: testTiles,
          visible: true,
        });
        await mvRemote.$.flushForTesting();
        await microtasksFinished();

        const mv = dynamicApp.shadowRoot.querySelector('cr-most-visited')!;
        const mvContainer = dynamicApp.shadowRoot.querySelector<HTMLElement>(
            '#mostVisitedContainer')!;
        const searchbox =
            dynamicApp.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
        assertTrue(!!mv && !!mvContainer && !!searchbox);
        mvContainer.getAnimations().forEach(a => a.finish());

        testEverywherePage.onDemoted();
        await testEverywherePage.$.flushForTesting();
        await mv.updateComplete;
        await microtasksFinished();
        assertEquals('3', mv.getAttribute('max-tiles'));
        assertEquals(3, mv.shadowRoot.querySelectorAll('.tile').length);
        assertEquals(0, mvContainer.getAnimations().length);

        // Expanding immediately updates to 5 tiles without hiding or animating.
        searchbox.$.input.inputElement.dispatchEvent(
            new FocusEvent('focusin', {bubbles: true, composed: true}));
        await microtasksFinished();
        await mv.updateComplete;
        assertEquals('5', mv.getAttribute('max-tiles'));
        assertEquals(5, mv.shadowRoot.querySelectorAll('.tile').length);
        assertEquals(0, mvContainer.getAnimations().length);

        // Shrinking immediately updates back to 3 tiles without hiding.
        testEverywherePage.onDemoted();
        await testEverywherePage.$.flushForTesting();
        await mv.updateComplete;
        await microtasksFinished();
        assertEquals('3', mv.getAttribute('max-tiles'));
        assertEquals(3, mv.shadowRoot.querySelectorAll('.tile').length);
        assertEquals(0, mvContainer.getAnimations().length);
      });

  test('dynamicSizing in ephemeral mode uses 5 max-tiles', async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      omniboxEverywhereMostVisitedEnabled: true,
      dynamicSizing: true,
      dynamicSizingWidth: 680,
      isPersistentMode: false,
      initialFreStage: 0,
    });
    const ephemeralApp = document.createElement('omnibox-everywhere-app');
    document.body.appendChild(ephemeralApp);
    await microtasksFinished();

    const mv = ephemeralApp.shadowRoot.querySelector('cr-most-visited')!;
    const mvContainer = ephemeralApp.shadowRoot.querySelector<HTMLElement>(
        '#mostVisitedContainer')!;
    const searchbox =
        ephemeralApp.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
    assertTrue(!!mv && !!mvContainer && !!searchbox);
    assertFalse(ephemeralApp.hasAttribute('small-loomnibox'));
    assertEquals('5', mv.getAttribute('max-tiles'));

    // Focus and demotion in ephemeral (non-persistent) mode do not trigger
    // persistent width-transition attributes or MVT animations.
    searchbox.$.input.inputElement.dispatchEvent(
        new FocusEvent('focusin', {bubbles: true, composed: true}));
    await microtasksFinished();
    testEverywherePage.onDemoted();
    await testEverywherePage.$.flushForTesting();
    await microtasksFinished();
    assertFalse(ephemeralApp.hasAttribute('small-loomnibox'));
    assertEquals('5', mv.getAttribute('max-tiles'));
    assertEquals(0, mvContainer.getAnimations().length);
    assertEquals(0, mv.getAnimations().length);
  });

  test(
      'dynamicSizing with 600px width updates max-tiles between 3 and 5',
      async () => {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        loadTimeData.overrideValues({
          omniboxEverywhereMostVisitedEnabled: true,
          dynamicSizing: true,
          dynamicSizingWidth: 600,
          isPersistentMode: true,
          initialFreStage: 0,
        });
        const dynamicApp600 = document.createElement('omnibox-everywhere-app');
        document.body.appendChild(dynamicApp600);
        await microtasksFinished();

        assertEquals('600', dynamicApp600.getAttribute('dynamic-sizing-width'));
        const mv = dynamicApp600.shadowRoot.querySelector('cr-most-visited')!;
        assertTrue(!!mv);
        const searchbox = dynamicApp600.shadowRoot.querySelector(
            'omnibox-everywhere-omnibox')!;
        assertTrue(!!searchbox);

        // Resting state caps max-tiles to 3.
        testEverywherePage.onDemoted();
        await testEverywherePage.$.flushForTesting();
        await microtasksFinished();
        assertTrue(dynamicApp600.hasAttribute('small-loomnibox'));
        assertEquals('3', mv.getAttribute('max-tiles'));

        // Active state in 600px variant expands to 5 tiles once the
        // text input is focused.
        window.dispatchEvent(new Event('focus'));
        await microtasksFinished();
        assertTrue(dynamicApp600.hasAttribute('small-loomnibox'));
        assertEquals('3', mv.getAttribute('max-tiles'));

        searchbox.$.input.inputElement.dispatchEvent(
            new FocusEvent('focusin', {bubbles: true, composed: true}));
        await microtasksFinished();
        assertFalse(dynamicApp600.hasAttribute('small-loomnibox'));
        assertEquals('5', mv.getAttribute('max-tiles'));
      });

  test(
      'dynamicSizing only expands when text input is focused and stays ' +
          'expanded until demotion',
      async () => {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        loadTimeData.overrideValues({
          omniboxEverywhereMostVisitedEnabled: true,
          dynamicSizing: true,
          isPersistentMode: true,
          isFuseboxEnabled: true,
          searchboxLensSearch: true,
          searchboxShowComposeEntrypoint: true,
          initialFreStage: 0,
        });
        const dynamicApp = document.createElement('omnibox-everywhere-app');
        document.body.appendChild(dynamicApp);
        await microtasksFinished();

        const searchbox =
            dynamicApp.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
        assertTrue(!!searchbox);
        const lensButton = searchbox.shadowRoot.querySelector<HTMLElement>(
            '#lensSearchButton')!;
        assertTrue(!!lensButton);
        const composeButton =
            searchbox.$.input.querySelector<HTMLElement>('#composeButton')!;
        assertTrue(!!composeButton);

        const inputElement = searchbox.$.input.inputElement;

        // 1. Demotion collapses to 480px and clears input focus, so that Blink
        // does not restore it (and expand mid-click) on click-activation.
        searchbox.$.input.focus();
        assertEquals(inputElement, getDeepActiveElement());
        testEverywherePage.onDemoted();
        await testEverywherePage.$.flushForTesting();
        await microtasksFinished();
        assertTrue(dynamicApp.hasAttribute('small-loomnibox'));
        assertEquals(document.body, getDeepActiveElement());

        // 2. Activating the demoted window (e.g. a click on the background, a
        // drag, or a button) stays at 480px and doesn't focus the input.
        window.dispatchEvent(new Event('focus'));
        await microtasksFinished();
        assertTrue(dynamicApp.hasAttribute('is-active'));
        assertTrue(dynamicApp.hasAttribute('small-loomnibox'));
        dynamicApp.click();
        await microtasksFinished();
        assertTrue(dynamicApp.hasAttribute('small-loomnibox'));
        assertEquals(document.body, getDeepActiveElement());

        // Focus on the AI Mode button slotted inside the input doesn't count.
        composeButton.dispatchEvent(
            new FocusEvent('focusin', {bubbles: true, composed: true}));
        await microtasksFinished();
        assertTrue(dynamicApp.hasAttribute('small-loomnibox'));

        // Opening and closing the Lens menu keeps it at 480px.
        lensButton.focus();
        lensButton.click();
        await microtasksFinished();
        assertTrue(searchbox.isScreenshotMenuOpen);
        assertTrue(dynamicApp.hasAttribute('small-loomnibox'));
        testProxy.page.onScreenshotMenuClosed();
        await testProxy.page.$.flushForTesting();
        searchbox.shadowRoot
            .querySelector<HTMLElement&{close(): void}>('#screenshotMenu')
            ?.close();
        await microtasksFinished();
        assertFalse(searchbox.isScreenshotMenuOpen);
        assertTrue(dynamicApp.hasAttribute('small-loomnibox'));

        // Closing the + context menu keeps it at 480px.
        testEverywherePage.onContextMenuClosed();
        await testEverywherePage.$.flushForTesting();
        await microtasksFinished();
        assertTrue(dynamicApp.hasAttribute('small-loomnibox'));

        // 3. Regression: focusing the input while a button inside the same
        // shadow tree (Lens) holds focus, and while the window is blurred
        // (e.g. by a native menu), still expands. Blink trims this `focusin`
        // at the omnibox host (target and relatedTarget retarget to the same
        // element), so the app never sees it; the searchbox reports it.
        // Re-focus `lensButton` because closing the unbounded `<dialog>`
        // menu above moves focus to `#wrapper`.
        lensButton.focus();
        window.dispatchEvent(new Event('blur'));
        await microtasksFinished();
        assertEquals(lensButton, getDeepActiveElement());
        let appSawFocusin = false;
        dynamicApp.addEventListener('focusin', () => {
          appSawFocusin = true;
        }, {once: true});
        searchbox.$.input.focus();
        await microtasksFinished();
        assertFalse(appSawFocusin);
        assertEquals(inputElement, getDeepActiveElement());
        assertFalse(dynamicApp.hasAttribute('small-loomnibox'));

        // 4. Moving focus from the input to a button doesn't shrink it.
        lensButton.focus();
        await microtasksFinished();
        assertEquals(lensButton, getDeepActiveElement());
        assertFalse(dynamicApp.hasAttribute('small-loomnibox'));

        // 5. A transient window blur (e.g. a native context menu) doesn't
        // shrink it, and refocusing the window restores input focus.
        window.dispatchEvent(new Event('blur'));
        await microtasksFinished();
        assertFalse(dynamicApp.hasAttribute('is-active'));
        assertFalse(dynamicApp.hasAttribute('small-loomnibox'));
        window.dispatchEvent(new Event('focus'));
        await microtasksFinished();
        assertTrue(dynamicApp.hasAttribute('is-active'));
        assertFalse(dynamicApp.hasAttribute('small-loomnibox'));
        assertEquals(inputElement, getDeepActiveElement());

        // 6. Demotion shrinks it, and becoming visible while demoted doesn't
        // expand it or focus the input.
        testEverywherePage.onDemoted();
        await testEverywherePage.$.flushForTesting();
        await microtasksFinished();
        assertTrue(dynamicApp.hasAttribute('small-loomnibox'));
        assertEquals(document.body, getDeepActiveElement());
        Object.defineProperty(
            document, 'visibilityState',
            {value: 'visible', configurable: true});
        try {
          document.dispatchEvent(new Event('visibilitychange'));
          await microtasksFinished();
          assertTrue(dynamicApp.hasAttribute('small-loomnibox'));
          assertEquals(document.body, getDeepActiveElement());
        } finally {
          delete (document as {visibilityState?: string}).visibilityState;
        }

        // 7. Hotkey/tray invocation: `ActivateAndFocus()` focuses the
        // WebContents before sending `FocusInput`, so the window 'focus'
        // arrives first (and stays at 480px); `focusInput` then expands and
        // focuses the input.
        window.dispatchEvent(new Event('focus'));
        await microtasksFinished();
        assertTrue(dynamicApp.hasAttribute('small-loomnibox'));
        assertEquals(document.body, getDeepActiveElement());
        testEverywherePage.focusInput();
        await testEverywherePage.$.flushForTesting();
        await microtasksFinished();
        assertFalse(dynamicApp.hasAttribute('small-loomnibox'));
        assertEquals(inputElement, getDeepActiveElement());

        // 8. Composebox mode: after demotion, closing the + menu stays at
        // 480px, and focusing the composebox input expands.
        searchbox.fire(
            'open-composebox', {text: '', files: [], mode: 0, model: 0});
        await microtasksFinished();
        const composebox = dynamicApp.shadowRoot.querySelector(
            'omnibox-everywhere-composebox')!;
        assertTrue(!!composebox);
        const composeboxInputElement =
            composebox.$.composeboxInput.inputElement;

        // While expanded, closing the + context menu restores input focus.
        assertFalse(dynamicApp.hasAttribute('small-loomnibox'));
        blurActiveElement();
        testEverywherePage.onContextMenuClosed();
        await testEverywherePage.$.flushForTesting();
        await microtasksFinished();
        assertEquals(composeboxInputElement, getDeepActiveElement());

        testEverywherePage.onDemoted();
        await testEverywherePage.$.flushForTesting();
        await microtasksFinished();
        assertTrue(dynamicApp.hasAttribute('small-loomnibox'));
        assertEquals(document.body, getDeepActiveElement());

        // Closing the + context menu (or the menu being canceled by demotion)
        // doesn't focus the composebox input, so it stays at 480px.
        testEverywherePage.onContextMenuClosed();
        await testEverywherePage.$.flushForTesting();
        await microtasksFinished();
        assertTrue(dynamicApp.hasAttribute('small-loomnibox'));
        assertEquals(document.body, getDeepActiveElement());

        composeboxInputElement.focus();
        await microtasksFinished();
        assertFalse(dynamicApp.hasAttribute('small-loomnibox'));

        // A + menu action that reopens the composebox (e.g. picking a model)
        // focuses the input, so it expands.
        testEverywherePage.onDemoted();
        await testEverywherePage.$.flushForTesting();
        await microtasksFinished();
        assertTrue(dynamicApp.hasAttribute('small-loomnibox'));
        testEverywherePage.openComposebox(null);
        await testEverywherePage.$.flushForTesting();
        await microtasksFinished();
        assertFalse(dynamicApp.hasAttribute('small-loomnibox'));
        assertEquals(composeboxInputElement, getDeepActiveElement());

        // 9. Leaving composebox mode in the background (e.g. the AI Mode pref
        // turning off) while demoted stays at 480px and doesn't focus the
        // input.
        testEverywherePage.onDemoted();
        await testEverywherePage.$.flushForTesting();
        await microtasksFinished();
        assertTrue(dynamicApp.hasAttribute('small-loomnibox'));
        testProxy.page.updateAimPopupEligibility(false);
        await testProxy.page.$.flushForTesting();
        await microtasksFinished();
        assertFalse(!!dynamicApp.shadowRoot.querySelector(
            'omnibox-everywhere-composebox'));
        assertTrue(dynamicApp.hasAttribute('small-loomnibox'));
        assertEquals(document.body, getDeepActiveElement());
      });

  test('dynamicSizing clicking the voice search button expands', async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      omniboxEverywhereMostVisitedEnabled: true,
      dynamicSizing: true,
      isPersistentMode: true,
      initialFreStage: 0,
    });
    const dynamicApp = document.createElement('omnibox-everywhere-app');
    document.body.appendChild(dynamicApp);
    await microtasksFinished();
    const searchbox =
        dynamicApp.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
    const voiceButton =
        searchbox.shadowRoot.querySelector<HTMLElement>('#voiceSearchButton')!;
    assertTrue(!!voiceButton);

    testEverywherePage.onDemoted();
    await testEverywherePage.$.flushForTesting();
    await microtasksFinished();
    assertTrue(dynamicApp.hasAttribute('small-loomnibox'));

    voiceButton.click();
    await microtasksFinished();
    assertTrue(!!dynamicApp.shadowRoot.querySelector('#voiceSearchDialog'));
    assertFalse(dynamicApp.hasAttribute('small-loomnibox'));
  });

  test(
      'dynamicSizing hotkey expands and focuses input while the FRE intro ' +
          'modal shows',
      async () => {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        testProxy.handler.resetResolver('recordFreImpression');
        loadTimeData.overrideValues({
          omniboxEverywhereMostVisitedEnabled: true,
          dynamicSizing: true,
          isPersistentMode: true,
          initialFreStage: FreStage.kIntroModal,
        });
        const dynamicApp = document.createElement('omnibox-everywhere-app');
        document.body.appendChild(dynamicApp);
        await microtasksFinished();
        const searchbox =
            dynamicApp.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
        const inputElement = searchbox.$.input.inputElement;
        assertEquals(inputElement, getDeepActiveElement());
        assertFalse(searchbox.dropdownIsVisible);

        testEverywherePage.onDemoted();
        await testEverywherePage.$.flushForTesting();
        await microtasksFinished();
        assertTrue(dynamicApp.hasAttribute('small-loomnibox'));
        assertFalse(!!dynamicApp.shadowRoot.querySelector('fre-modal'));
        assertEquals(document.body, getDeepActiveElement());
        assertEquals(1, testProxy.handler.getCallCount('recordFreImpression'));

        // Hotkey invocation expands Loomnibox, shows the FRE modal, and
        // focuses the searchbox input without opening suggestions over it.
        testEverywherePage.focusInput();
        await testEverywherePage.$.flushForTesting();
        await microtasksFinished();
        assertFalse(dynamicApp.hasAttribute('small-loomnibox'));
        assertTrue(dynamicApp.hasAttribute('is-active'));
        assertEquals(inputElement, getDeepActiveElement());
        assertFalse(searchbox.dropdownIsVisible);
        assertFalse(
            dynamicApp.shadowRoot.querySelector('fre-modal')!.hasAttribute(
                'small-loomnibox'));
        assertDeepEquals(
            [FreStage.kIntroModal],
            testProxy.handler.getArgs('recordFreImpression'));

        // Demoting shrinks back to resting width and hides FRE without counting
        // a new impression on re-expand.
        testEverywherePage.onDemoted();
        await testEverywherePage.$.flushForTesting();
        await microtasksFinished();
        assertTrue(dynamicApp.hasAttribute('small-loomnibox'));
        assertFalse(dynamicApp.hasAttribute('is-active'));
        assertEquals(document.body, getDeepActiveElement());
        assertFalse(!!dynamicApp.shadowRoot.querySelector('fre-modal'));

        testEverywherePage.focusInput();
        await testEverywherePage.$.flushForTesting();
        await microtasksFinished();
        assertFalse(dynamicApp.hasAttribute('small-loomnibox'));
        assertEquals(inputElement, getDeepActiveElement());
        assertFalse(searchbox.dropdownIsVisible);
        assertEquals(1, testProxy.handler.getCallCount('recordFreImpression'));
      });

  test(
      'most visited tiles hide-title reflects hideTitle_ property',
      async () => {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        loadTimeData.overrideValues({
          omniboxEverywhereMostVisitedEnabled: true,
          omniboxEverywhereShowShortcuts: true,
          omniboxEverywhereMostVisitedHideTitle: true,
          initialFreStage: 0,
        });
        const appWithHiddenTitles =
            document.createElement('omnibox-everywhere-app');
        document.body.appendChild(appWithHiddenTitles);
        await microtasksFinished();

        const mvHidden =
            appWithHiddenTitles.shadowRoot.querySelector('cr-most-visited')!;
        assertTrue(!!mvHidden);
        assertTrue(mvHidden.hasAttribute('hide-title'));

        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        loadTimeData.overrideValues({
          omniboxEverywhereMostVisitedEnabled: true,
          omniboxEverywhereShowShortcuts: true,
          omniboxEverywhereMostVisitedHideTitle: false,
          initialFreStage: 0,
        });
        const appWithVisibleTitles =
            document.createElement('omnibox-everywhere-app');
        document.body.appendChild(appWithVisibleTitles);
        await microtasksFinished();

        const mvShown =
            appWithVisibleTitles.shadowRoot.querySelector('cr-most-visited')!;
        assertTrue(!!mvShown);
        assertFalse(mvShown.hasAttribute('hide-title'));
      });

  test(
      'close-composebox event exits composebox mode and focuses searchbox',
      async () => {
        const searchbox =
            app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
        assertTrue(!!searchbox);

        searchbox.fire(
            'open-composebox', {text: '', files: [], mode: 0, model: 0});
        await microtasksFinished();

        const composebox =
            app.shadowRoot.querySelector('omnibox-everywhere-composebox')!;
        assertTrue(!!composebox);
        assertFalse(
            !!app.shadowRoot.querySelector('omnibox-everywhere-omnibox'));

        composebox.fire('close-composebox');
        await microtasksFinished();

        assertFalse(
            !!app.shadowRoot.querySelector('omnibox-everywhere-composebox'));
        const restoredSearchbox =
            app.shadowRoot.querySelector('omnibox-everywhere-omnibox');
        assertTrue(!!restoredSearchbox);
      });

  test(
      'clicking cancel button in empty composebox closes composebox mode',
      async () => {
        const searchbox =
            app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
        searchbox.fire(
            'open-composebox', {text: '', files: [], mode: 0, model: 0});
        await microtasksFinished();

        const composebox =
            app.shadowRoot.querySelector('omnibox-everywhere-composebox')!;
        assertTrue(!!composebox);

        const cancelIcon =
            composebox.getInputElement().shadowRoot.querySelector<HTMLElement>(
                '#cancelIcon');
        assertTrue(!!cancelIcon);
        cancelIcon.click();
        await microtasksFinished();

        assertFalse(
            !!app.shadowRoot.querySelector('omnibox-everywhere-composebox'));
        const restoredSearchbox =
            app.shadowRoot.querySelector('omnibox-everywhere-omnibox');
        assertTrue(!!restoredSearchbox);
      });

  test(
      'open-voice-search in composebox reflects attribute on app and ' +
          'hides content',
      async () => {
        const searchbox =
            app.shadowRoot.querySelector('omnibox-everywhere-omnibox');
        assertTrue(!!searchbox);
        searchbox.fire(
            'open-composebox', {text: '', files: [], mode: 0, model: 0});
        await microtasksFinished();

        const composebox =
            app.shadowRoot.querySelector('omnibox-everywhere-composebox');
        assertTrue(!!composebox);
        assertFalse(app.hasAttribute('show-voice-search-overlay_'));

        composebox.fire('open-voice-search');
        await microtasksFinished();

        assertTrue(app.hasAttribute('show-voice-search-overlay_'));

        const content = app.$.content;
        assertEquals('none', window.getComputedStyle(content).display);

        const voiceSearch = app.shadowRoot.querySelector('#voiceSearch');
        assertTrue(!!voiceSearch);
        voiceSearch.dispatchEvent(new CustomEvent('voice-search-cancel', {
          bubbles: true,
          composed: true,
        }));
        await microtasksFinished();

        assertFalse(app.hasAttribute('show-voice-search-overlay_'));
      });

  test(
      'window focus event focuses searchbox input in searchbox mode',
      async () => {
        const searchbox =
            app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
        assertTrue(!!searchbox);

        let focusCalled = false;
        searchbox.focusInput = () => {
          focusCalled = true;
        };

        window.dispatchEvent(new Event('focus'));
        await microtasksFinished();

        assertTrue(focusCalled);
      });

  test(
      'window focus event focuses composebox input in composebox mode',
      async () => {
        const searchbox =
            app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
        searchbox.fire(
            'open-composebox', {text: '', files: [], mode: 0, model: 0});
        await microtasksFinished();

        const composebox =
            app.shadowRoot.querySelector('omnibox-everywhere-composebox')!;
        assertTrue(!!composebox);

        let focusCalled = false;
        composebox.focusInput = () => {
          focusCalled = true;
        };

        window.dispatchEvent(new Event('focus'));
        await microtasksFinished();

        assertTrue(focusCalled);
      });

  test(
      'window focus event does not focus input when voice search dialog is ' +
          'open',
      async () => {
        const searchbox =
            app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
        searchbox.fire('open-voice-search');
        await microtasksFinished();

        let focusCalled = false;
        searchbox.focusInput = () => {
          focusCalled = true;
        };

        window.dispatchEvent(new Event('focus'));
        await microtasksFinished();

        assertFalse(focusCalled);
      });

  test(
      'window focus event focuses input when FRE intro modal is open',
      async () => {
        testProxy.page.setFreState({
          stage: FreStage.kIntroModal,
          currentHotkeyTokens: [],
          isGoogleDse: true,
        });
        await microtasksFinished();

        const searchbox =
            app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
        let focusCalled = false;
        searchbox.focusInput = () => {
          focusCalled = true;
        };

        window.dispatchEvent(new Event('focus'));
        await microtasksFinished();

        assertTrue(focusCalled);
        assertTrue(!!app.shadowRoot.querySelector('fre-modal'));
        assertFalse(searchbox.dropdownIsVisible);
      });

  test(
      'click upon window activation focuses searchbox input in searchbox mode',
      async () => {
        const searchbox =
            app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
        assertTrue(!!searchbox);

        window.dispatchEvent(new Event('focus'));
        await microtasksFinished();

        let focusCalled = false;
        searchbox.focusInput = () => {
          focusCalled = true;
        };

        blurActiveElement();
        app.click();
        await microtasksFinished();

        assertTrue(focusCalled);
      });

  test(
      'click upon window activation focuses composebox input in ' +
          'composebox mode',
      async () => {
        const searchbox =
            app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
        searchbox.fire(
            'open-composebox', {text: '', files: [], mode: 0, model: 0});
        await microtasksFinished();

        window.dispatchEvent(new Event('focus'));
        await microtasksFinished();

        const composebox =
            app.shadowRoot.querySelector('omnibox-everywhere-composebox')!;
        assertTrue(!!composebox);

        let focusCalled = false;
        composebox.focusInput = () => {
          focusCalled = true;
        };

        blurActiveElement();
        app.click();
        await microtasksFinished();

        assertTrue(focusCalled);
      });

  test(
      'click upon activation does not steal focus from a focused control',
      async () => {
        const searchbox =
            app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;

        window.dispatchEvent(new Event('focus'));
        await microtasksFinished();

        let focusCalled = false;
        searchbox.focusInput = () => {
          focusCalled = true;
        };

        // Emulate the activating click landing on an interactive control,
        // which takes focus before the click event is dispatched.
        const button = document.createElement('button');
        document.body.appendChild(button);
        button.focus();
        button.click();
        await microtasksFinished();
        button.remove();

        assertFalse(focusCalled);
      });

  test('click on the background outside the app refocuses input', async () => {
    const searchbox =
        app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;

    window.dispatchEvent(new Event('focus'));
    await microtasksFinished();

    let focusCalled = false;
    searchbox.focusInput = () => {
      focusCalled = true;
    };

    // The app element does not fill the window, so an activating click
    // can land on the body padding that accommodates the drop shadow.
    blurActiveElement();
    document.body.click();
    await microtasksFinished();

    assertTrue(focusCalled);
  });

  test('clicking while already active does not refocus input', async () => {
    window.dispatchEvent(new Event('focus'));
    await microtasksFinished();

    // Consume the initial activation click.
    app.click();
    await microtasksFinished();

    const searchbox =
        app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
    assertTrue(!!searchbox);

    let focusCalled = false;
    searchbox.focusInput = () => {
      focusCalled = true;
    };

    app.click();
    await microtasksFinished();

    assertFalse(focusCalled);
  });

  test(
      'click upon activation does not focus input when voice search ' +
          'dialog is open',
      async () => {
        const searchbox =
            app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
        searchbox.fire('open-voice-search');
        await microtasksFinished();

        window.dispatchEvent(new Event('focus'));
        await microtasksFinished();

        let focusCalled = false;
        searchbox.focusInput = () => {
          focusCalled = true;
        };

        app.click();
        await microtasksFinished();

        assertFalse(focusCalled);
      });

  test(
      'click after the activation window expires does not refocus input',
      async () => {
        const searchbox =
            app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;

        // Use a mock timer so the activation window can be elapsed without
        // waiting on a real timeout.
        const mockTimer = new MockTimer();
        mockTimer.install();
        window.dispatchEvent(new Event('focus'));
        mockTimer.tick(500);
        mockTimer.uninstall();
        await microtasksFinished();

        let focusCalled = false;
        searchbox.focusInput = () => {
          focusCalled = true;
        };

        app.click();
        await microtasksFinished();

        assertFalse(focusCalled);
      });

  test('click after window blur does not refocus input', async () => {
    const searchbox =
        app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;

    window.dispatchEvent(new Event('focus'));
    await microtasksFinished();

    // Blurring discards the pending activation, so a subsequent click is no
    // longer treated as part of an activation gesture.
    window.dispatchEvent(new Event('blur'));
    await microtasksFinished();

    let focusCalled = false;
    searchbox.focusInput = () => {
      focusCalled = true;
    };

    app.click();
    await microtasksFinished();

    assertFalse(focusCalled);
  });

  test('addFileContext Mojo event updates composebox thumbnail', async () => {
    const omniboxElement =
        app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
    const mockToken: UnguessableToken = '1234567890ABCDEF1234567890ABCDEF';

    omniboxElement.fire('open-composebox', {
      text: '',
      mode: 0,
      model: 0,
      smartTabSharingActive: false,
      files: [],
    });
    await microtasksFinished();

    const composeboxElement =
        app.shadowRoot.querySelector('omnibox-everywhere-composebox')!;
    assertTrue(!!composeboxElement);
    assertEquals(0, composeboxElement.attachedContext.size);

    const fileInfo = {
      fileName: 'Screenshot.png',
      mimeType: 'image/png',
      imageDataUrl: 'data:image/png;base64,image_data',
      isDeletable: true,
      selectionTime: new Date(),
    };
    testProxy.page.addFileContext(mockToken, fileInfo as SelectedFileInfo);
    await testProxy.page.$.flushForTesting();

    assertEquals(1, composeboxElement.attachedContext.size);
    const updatedFile =
        Array.from(composeboxElement.attachedContext.values())[0]!;
    assertEquals('data:image/png;base64,image_data', updatedFile.dataUrl);
  });

  test(
      'dismissing shortcut setup chin calls dismissFre; reminder chin ' +
          'renders tokens',
      async () => {
        testProxy.page.setFreState({
          stage: FreStage.kShortcutSetupChin,
          currentHotkeyTokens: ['Alt', 'Space'],
          isGoogleDse: true,
        });
        await microtasksFinished();

        const setupChin = app.shadowRoot?.querySelector<FreChinElement>(
            '#freShortcutSetupChin');
        assertTrue(!!setupChin);
        assertFalse(setupChin.classList.contains('dismissing'));

        const closeBtn =
            setupChin.shadowRoot?.querySelector<HTMLElement>('.close-button');
        assertTrue(!!closeBtn);
        closeBtn.click();
        await microtasksFinished();

        setupChin.dispatchEvent(new AnimationEvent('animationend', {
          animationName: 'fadeOutFre',
        }));
        await microtasksFinished();

        const dismissedStage = await testProxy.handler.whenCalled('dismissFre');
        assertEquals(FreStage.kShortcutSetupChin, dismissedStage);

        testProxy.page.setFreState({
          stage: FreStage.kShortcutReminderChin,
          currentHotkeyTokens: ['Alt', 'Space'],
          isGoogleDse: true,
        });
        await microtasksFinished();

        const reminderChin = app.shadowRoot?.querySelector<FreChinElement>(
            '#freShortcutReminderChin');
        assertTrue(!!reminderChin);
        assertFalse(reminderChin.classList.contains('dismissing'));
        assertEquals(FreChinMode.SHORTCUT_REMINDER, reminderChin.mode);
        assertEquals(2, reminderChin.hotkeyTokens.length);
        assertEquals('Alt', reminderChin.hotkeyTokens[0]);
        assertEquals('Space', reminderChin.hotkeyTokens[1]);
      });

  test(
      'visibilitychange on document focuses active input when visible',
      async () => {
        const searchbox =
            app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
        let focusCount = 0;
        searchbox.focusInput = () => {
          ++focusCount;
        };

        Object.defineProperty(
            document, 'visibilityState', {value: 'hidden', configurable: true});
        try {
          document.dispatchEvent(new Event('visibilitychange'));
          await microtasksFinished();
          assertEquals(0, focusCount);

          Object.defineProperty(document, 'visibilityState', {
            value: 'visible',
            configurable: true,
          });
          document.dispatchEvent(new Event('visibilitychange'));
          await microtasksFinished();
          assertEquals(1, focusCount);
        } finally {
          delete (document as {visibilityState?: string}).visibilityState;
        }
      });

  test(
      'rendering FRE stage calls recordFreImpression once per session',
      async () => {
        window.dispatchEvent(new Event('focus'));
        await microtasksFinished();
        testProxy.handler.resetResolver('recordFreImpression');

        testProxy.page.setFreState({
          stage: FreStage.kIntroModal,
          currentHotkeyTokens: [],
          isGoogleDse: true,
        });
        await microtasksFinished();

        assertTrue(!!app.shadowRoot.querySelector('fre-modal'));
        assertDeepEquals(
            [FreStage.kIntroModal],
            testProxy.handler.getArgs('recordFreImpression'));

        // Entering and exiting composebox mode within the same session remounts
        // fre-modal but must not record a duplicate impression.
        const searchbox =
            app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
        searchbox.fire(
            'open-composebox', {text: '', files: [], mode: 0, model: 0});
        await microtasksFinished();
        assertFalse(!!app.shadowRoot.querySelector('fre-modal'));

        window.dispatchEvent(new KeyboardEvent(
            'keydown', {key: 'Escape', bubbles: true, cancelable: true}));
        await microtasksFinished();
        assertTrue(!!app.shadowRoot.querySelector('fre-modal'));
        assertEquals(1, testProxy.handler.getCallCount('recordFreImpression'));

        // Transitioning to a new FRE stage records an impression for the new
        // stage.
        testProxy.page.setFreState({
          stage: FreStage.kShortcutSetupChin,
          currentHotkeyTokens: [],
          isGoogleDse: true,
        });
        await microtasksFinished();
        assertTrue(!!app.shadowRoot.querySelector('#freShortcutSetupChin'));
        assertDeepEquals(
            [FreStage.kIntroModal, FreStage.kShortcutSetupChin],
            testProxy.handler.getArgs('recordFreImpression'));

        // In persistent mode, a stage update pushed while blurred/demoted waits
        // until the window regains focus before recording an impression.
        window.dispatchEvent(new Event('blur'));
        await microtasksFinished();
        testProxy.page.setFreState({
          stage: FreStage.kShortcutReminderChin,
          currentHotkeyTokens: ['Alt', 'Space'],
          isGoogleDse: true,
        });
        await microtasksFinished();
        assertEquals(2, testProxy.handler.getCallCount('recordFreImpression'));

        window.dispatchEvent(new Event('focus'));
        await microtasksFinished();
        assertDeepEquals(
            [
              FreStage.kIntroModal,
              FreStage.kShortcutSetupChin,
              FreStage.kShortcutReminderChin,
            ],
            testProxy.handler.getArgs('recordFreImpression'));

        // Hiding and re-showing the document (new open-window session) resets
        // the session guard and records an impression for the new session.
        Object.defineProperty(
            document, 'visibilityState', {value: 'hidden', configurable: true});
        try {
          document.dispatchEvent(new Event('visibilitychange'));
          await microtasksFinished();
          assertEquals(
              3, testProxy.handler.getCallCount('recordFreImpression'));

          Object.defineProperty(document, 'visibilityState', {
            value: 'visible',
            configurable: true,
          });
          document.dispatchEvent(new Event('visibilitychange'));
          await microtasksFinished();
          assertDeepEquals(
              [
                FreStage.kIntroModal,
                FreStage.kShortcutSetupChin,
                FreStage.kShortcutReminderChin,
                FreStage.kShortcutReminderChin,
              ],
              testProxy.handler.getArgs('recordFreImpression'));
        } finally {
          delete (document as {visibilityState?: string}).visibilityState;
        }

        // Transitioning to FreStage.kNone does not record an impression.
        testProxy.page.setFreState({
          stage: FreStage.kNone,
          currentHotkeyTokens: [],
          isGoogleDse: true,
        });
        await microtasksFinished();
        assertEquals(4, testProxy.handler.getCallCount('recordFreImpression'));
      });

  test(
      'escape key with text in composebox clears text and stays in composebox',
      async () => {
        const searchbox =
            app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
        searchbox.fire(
            'open-composebox',
            {text: 'hello world', files: [], mode: 0, model: 0});
        await microtasksFinished();

        const composebox =
            app.shadowRoot.querySelector('omnibox-everywhere-composebox')!;
        assertTrue(!!composebox);
        assertEquals('hello world', composebox.input);

        window.dispatchEvent(new KeyboardEvent(
            'keydown', {key: 'Escape', bubbles: true, cancelable: true}));
        await microtasksFinished();

        assertTrue(
            !!app.shadowRoot.querySelector('omnibox-everywhere-composebox'));
        assertEquals('', composebox.input);
        assertEquals(0, testProxy.handler.getCallCount('onEscapePressed'));
      });

  test(
      'escape key with empty composebox exits composebox mode to searchbox',
      async () => {
        const searchbox =
            app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
        searchbox.fire(
            'open-composebox', {text: '', files: [], mode: 0, model: 0});
        await microtasksFinished();

        const composebox =
            app.shadowRoot.querySelector('omnibox-everywhere-composebox')!;
        assertTrue(!!composebox);
        assertEquals('', composebox.input);

        window.dispatchEvent(new KeyboardEvent(
            'keydown', {key: 'Escape', bubbles: true, cancelable: true}));
        await microtasksFinished();

        assertFalse(
            !!app.shadowRoot.querySelector('omnibox-everywhere-composebox'));
        const restoredSearchbox =
            app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
        assertTrue(!!restoredSearchbox);
        assertEquals(0, testProxy.handler.getCallCount('onEscapePressed'));
      });

  test('escape key with text in searchbox clears searchbox text', async () => {
    const searchbox =
        app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
    searchbox.setInputText('searchbox query');
    await microtasksFinished();
    assertEquals('searchbox query', searchbox.$.input.getInputValue());
    assertTrue(searchbox.hasAttribute('has-user-input'));

    window.dispatchEvent(new KeyboardEvent(
        'keydown', {key: 'Escape', bubbles: true, cancelable: true}));
    await microtasksFinished();

    assertEquals('', searchbox.$.input.getInputValue());
    assertFalse(searchbox.hasAttribute('has-user-input'));
    assertEquals(0, testProxy.handler.getCallCount('onEscapePressed'));

    // Also verify pressing Escape in the input when autocomplete matches are
    // visible (`SearchboxMixin.handleKeyNavigation` path) resets
    // `has-user-input` without dismissing the window.
    searchbox.setInputText('hello');
    searchbox.activeQueryId = 0;
    searchbox.lastQueriedInput = 'hello';
    testProxy.page.autocompleteResultChanged(createAutocompleteResult({
      queryId: 0,
      input: 'hello',
      matches: [
        createSearchMatch({
          allowedToBeDefaultMatch: true,
          fillIntoEdit: 'hello',
        }),
      ],
    }));
    await microtasksFinished();
    assertTrue(searchbox.hasAttribute('has-user-input'));
    assertTrue(searchbox.hasAttribute('dropdown-is-visible'));

    searchbox.$.input.inputElement.dispatchEvent(new KeyboardEvent(
        'keydown',
        {key: 'Escape', bubbles: true, composed: true, cancelable: true}));
    await microtasksFinished();

    assertEquals('', searchbox.$.input.getInputValue());
    assertFalse(searchbox.hasAttribute('dropdown-is-visible'));
    assertFalse(searchbox.hasAttribute('has-user-input'));
    assertEquals(0, testProxy.handler.getCallCount('onEscapePressed'));
  });

  test('escape key with empty searchbox calls onEscapePressed', async () => {
    const searchbox =
        app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
    assertEquals('', searchbox.$.input.getInputValue());

    window.dispatchEvent(new KeyboardEvent(
        'keydown', {key: 'Escape', bubbles: true, cancelable: true}));
    await microtasksFinished();

    assertEquals(1, testProxy.handler.getCallCount('onEscapePressed'));
  });

  test('onDemoted dismisses dropdown even without focusout', async () => {
    const searchbox =
        app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
    searchbox.activeQueryId = 0;
    searchbox.lastQueriedInput = 'hello';
    testProxy.page.autocompleteResultChanged(createAutocompleteResult({
      queryId: 0,
      input: 'hello',
      matches: [
        createSearchMatch({
          allowedToBeDefaultMatch: true,
          fillIntoEdit: 'hello',
        }),
      ],
    }));
    await testProxy.page.$.flushForTesting();
    await microtasksFinished();
    assertTrue(searchbox.dropdownIsVisible);

    testEverywherePage.onDemoted();
    await testEverywherePage.$.flushForTesting();
    await microtasksFinished();

    assertFalse(searchbox.dropdownIsVisible);
    assertFalse(searchbox.hasAttribute('dropdown-is-visible'));
    assertEquals(-1, searchbox.activeQueryId);
  });

  test(
      'escape key with empty searchbox when FRE modal is showing calls ' +
          'onEscapePressed',
      async () => {
        testProxy.page.setFreState({
          stage: FreStage.kIntroModal,
          currentHotkeyTokens: [],
          isGoogleDse: true,
        });
        await testProxy.page.$.flushForTesting();
        await microtasksFinished();

        assertTrue(!!app.shadowRoot.querySelector('fre-modal'));
        const searchbox =
            app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
        assertEquals('', searchbox.$.input.getInputValue());

        window.dispatchEvent(new KeyboardEvent(
            'keydown', {key: 'Escape', bubbles: true, cancelable: true}));
        await microtasksFinished();

        assertEquals(1, testProxy.handler.getCallCount('onEscapePressed'));
      });

  test(
      'hotkey dropdown open state prevents blur from removing is-active',
      async () => {
        window.dispatchEvent(new Event('focus'));
        await microtasksFinished();
        assertTrue(app.hasAttribute('is-active'));

        const nativeHasFocus = document.hasFocus;
        document.hasFocus = () => false;

        try {
          testProxy.page.setFreState({
            stage: FreStage.kShortcutSetupChin,
            currentHotkeyTokens: ['Alt', 'Space'],
            isGoogleDse: true,
          });
          await microtasksFinished();

          const setupChin = app.shadowRoot?.querySelector<FreChinElement>(
              '#freShortcutSetupChin');
          assertTrue(!!setupChin);

          const dropdownTrigger =
              setupChin.shadowRoot?.querySelector<HTMLElement>(
                  '.dropdown-trigger');
          assertTrue(!!dropdownTrigger);
          assertEquals('false', dropdownTrigger.getAttribute('aria-expanded'));

          let resolveDropdown: () => void;
          testProxy.handler.showHotkeyDropdown = () => {
            return new Promise<void>((resolve) => {
              resolveDropdown = resolve;
            });
          };

          dropdownTrigger.click();
          await microtasksFinished();

          assertEquals('true', dropdownTrigger.getAttribute('aria-expanded'));

          // Blur while dropdown is open does not remove is-active.
          window.dispatchEvent(new Event('blur'));
          await microtasksFinished();
          assertTrue(app.hasAttribute('is-active'));

          // Dropdown closes.
          resolveDropdown!();
          await microtasksFinished();

          // After settling, inactive state applies because document does not
          // have focus.
          await new Promise(resolve => setTimeout(resolve, 0));
          await app.updateComplete;
          assertFalse(app.hasAttribute('is-active'));
          assertEquals('false', dropdownTrigger.getAttribute('aria-expanded'));

          // Focus restores is-active.
          window.dispatchEvent(new Event('focus'));
          await microtasksFinished();
          assertTrue(app.hasAttribute('is-active'));
        } finally {
          document.hasFocus = nativeHasFocus;
        }
      });

  test('inactive state on blur is gated by isPersistentMode', async () => {
    // In persistent mode (default in setup), blur removes is-active.
    window.dispatchEvent(new Event('focus'));
    await microtasksFinished();
    assertTrue(app.hasAttribute('is-active'));

    window.dispatchEvent(new Event('blur'));
    await microtasksFinished();
    assertFalse(app.hasAttribute('is-active'));

    // In ephemeral mode, blur never removes is-active.
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({isPersistentMode: false});
    const ephemeralApp = document.createElement('omnibox-everywhere-app');
    document.body.appendChild(ephemeralApp);
    await microtasksFinished();
    assertTrue(ephemeralApp.hasAttribute('is-active'));

    window.dispatchEvent(new Event('blur'));
    await microtasksFinished();
    assertTrue(ephemeralApp.hasAttribute('is-active'));
  });

  test(
      'FRE hides when inactive or demoted in persistent mode without ' +
          'counting a new impression',
      async () => {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        testProxy.handler.resetResolver('recordFreImpression');
        loadTimeData.overrideValues({
          omniboxEverywhereMostVisitedEnabled: true,
          dynamicSizing: false,
          isPersistentMode: true,
          initialFreStage: FreStage.kIntroModal,
        });
        const mvHandler = TestMock.fromClass(MostVisitedPageHandlerRemote);
        const {instance: mvInstance, remote: mvRemote} =
            browserProxyFactory.createForTest(mvHandler);
        browserProxyFactory.setInstance(mvInstance);
        mvHandler.setResultFor(
            'getMostVisitedExpandedState',
            Promise.resolve({isExpanded: false}));

        const persistentApp = document.createElement('omnibox-everywhere-app');
        document.body.appendChild(persistentApp);
        await microtasksFinished();

        mvRemote.setMostVisitedInfo({
          customLinksEnabled: false,
          enterpriseShortcutsEnabled: false,
          tiles: [{
            title: 'Google',
            titleDirection: TextDirection.LEFT_TO_RIGHT,
            url: 'https://www.google.com/',
            source: 0,
            titleSource: 0,
            isQueryTile: false,
            allowUserEdit: false,
            allowUserDelete: false,
          }],
          visible: true,
        });
        await mvRemote.$.flushForTesting();
        await microtasksFinished();

        const mvContainer = persistentApp.shadowRoot.querySelector<HTMLElement>(
            '#mostVisitedContainer')!;
        assertTrue(!!mvContainer);

        // Stage 1: Intro modal is visible initially and records 1 impression.
        assertTrue(!!persistentApp.shadowRoot.querySelector('fre-modal'));
        assertTrue(mvContainer.hidden);
        assertDeepEquals(
            [FreStage.kIntroModal],
            testProxy.handler.getArgs('recordFreImpression'));

        // Blurring hides the intro modal while keeping MVT hidden.
        window.dispatchEvent(new Event('blur'));
        await microtasksFinished();
        assertFalse(persistentApp.hasAttribute('is-active'));
        assertFalse(!!persistentApp.shadowRoot.querySelector('fre-modal'));
        assertTrue(mvContainer.hidden);

        // Refocusing restores the intro modal without counting a new
        // impression.
        window.dispatchEvent(new Event('focus'));
        await microtasksFinished();
        assertTrue(persistentApp.hasAttribute('is-active'));
        assertTrue(!!persistentApp.shadowRoot.querySelector('fre-modal'));
        assertEquals(1, testProxy.handler.getCallCount('recordFreImpression'));

        // Demoting also hides the intro modal immediately; focusInput restores
        // it and focuses the searchbox input without counting another
        // impression.
        const persistentSearchbox = persistentApp.shadowRoot.querySelector(
            'omnibox-everywhere-omnibox')!;
        const persistentInputElement = persistentSearchbox.$.input.inputElement;
        testEverywherePage.onDemoted();
        await testEverywherePage.$.flushForTesting();
        await microtasksFinished();
        assertFalse(persistentApp.hasAttribute('is-active'));
        assertFalse(!!persistentApp.shadowRoot.querySelector('fre-modal'));
        assertEquals(document.body, getDeepActiveElement());
        assertTrue(mvContainer.hidden);

        testEverywherePage.focusInput();
        await testEverywherePage.$.flushForTesting();
        await microtasksFinished();
        assertTrue(persistentApp.hasAttribute('is-active'));
        assertTrue(!!persistentApp.shadowRoot.querySelector('fre-modal'));
        assertEquals(persistentInputElement, getDeepActiveElement());
        assertEquals(1, testProxy.handler.getCallCount('recordFreImpression'));

        // Stage 2: Shortcut setup chin hides on blur and restores on focus
        // without counting another impression.
        testProxy.page.setFreState({
          stage: FreStage.kShortcutSetupChin,
          currentHotkeyTokens: [],
          isGoogleDse: true,
        });
        await testProxy.page.$.flushForTesting();
        await microtasksFinished();
        assertTrue(
            !!persistentApp.shadowRoot.querySelector('#freShortcutSetupChin'));
        assertEquals(2, testProxy.handler.getCallCount('recordFreImpression'));

        window.dispatchEvent(new Event('blur'));
        await microtasksFinished();
        assertFalse(
            !!persistentApp.shadowRoot.querySelector('#freShortcutSetupChin'));
        assertTrue(mvContainer.hidden);

        window.dispatchEvent(new Event('focus'));
        await microtasksFinished();
        assertTrue(
            !!persistentApp.shadowRoot.querySelector('#freShortcutSetupChin'));
        assertEquals(2, testProxy.handler.getCallCount('recordFreImpression'));

        // Stage 3: Shortcut reminder chin hides on demote and restores on
        // focusInput without counting another impression.
        testProxy.page.setFreState({
          stage: FreStage.kShortcutReminderChin,
          currentHotkeyTokens: ['Alt', 'Space'],
          isGoogleDse: true,
        });
        await testProxy.page.$.flushForTesting();
        await microtasksFinished();
        assertTrue(!!persistentApp.shadowRoot.querySelector(
            '#freShortcutReminderChin'));
        assertEquals(3, testProxy.handler.getCallCount('recordFreImpression'));

        testEverywherePage.onDemoted();
        await testEverywherePage.$.flushForTesting();
        await microtasksFinished();
        assertFalse(!!persistentApp.shadowRoot.querySelector(
            '#freShortcutReminderChin'));
        assertTrue(mvContainer.hidden);

        testEverywherePage.focusInput();
        await testEverywherePage.$.flushForTesting();
        await microtasksFinished();
        assertTrue(!!persistentApp.shadowRoot.querySelector(
            '#freShortcutReminderChin'));
        assertEquals(3, testProxy.handler.getCallCount('recordFreImpression'));

        // In ephemeral mode, blur does not hide FRE.
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        loadTimeData.overrideValues({
          isPersistentMode: false,
          initialFreStage: FreStage.kIntroModal,
        });
        const ephemeralApp = document.createElement('omnibox-everywhere-app');
        document.body.appendChild(ephemeralApp);
        await microtasksFinished();
        assertTrue(!!ephemeralApp.shadowRoot.querySelector('fre-modal'));

        window.dispatchEvent(new Event('blur'));
        await microtasksFinished();
        assertTrue(!!ephemeralApp.shadowRoot.querySelector('fre-modal'));
      });

  test(
      'dynamicSizing keeps FRE hidden while resting at small width until ' +
          'expanded',
      async () => {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        testProxy.handler.resetResolver('recordFreImpression');
        loadTimeData.overrideValues({
          omniboxEverywhereMostVisitedEnabled: true,
          dynamicSizing: true,
          isPersistentMode: true,
          initialFreStage: FreStage.kIntroModal,
        });
        const dynamicApp = document.createElement('omnibox-everywhere-app');
        document.body.appendChild(dynamicApp);
        await microtasksFinished();
        testEverywherePage.onDemoted();
        await testEverywherePage.$.flushForTesting();
        await microtasksFinished();
        assertTrue(dynamicApp.hasAttribute('small-loomnibox'));
        assertFalse(!!dynamicApp.shadowRoot.querySelector('fre-modal'));
        assertEquals(1, testProxy.handler.getCallCount('recordFreImpression'));

        // Focusing the window alone (e.g. drag or non-input click) keeps the
        // compact resting width and keeps FRE hidden so it is never clipped.
        window.dispatchEvent(new Event('focus'));
        await microtasksFinished();
        assertTrue(dynamicApp.hasAttribute('is-active'));
        assertTrue(dynamicApp.hasAttribute('small-loomnibox'));
        assertFalse(!!dynamicApp.shadowRoot.querySelector('fre-modal'));
        assertEquals(1, testProxy.handler.getCallCount('recordFreImpression'));

        // Focusing the text input expands Loomnibox and shows FRE at full
        // width.
        const searchbox =
            dynamicApp.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
        searchbox.$.input.inputElement.dispatchEvent(
            new FocusEvent('focusin', {bubbles: true, composed: true}));
        await microtasksFinished();
        assertFalse(dynamicApp.hasAttribute('small-loomnibox'));
        const freModal = dynamicApp.shadowRoot.querySelector('fre-modal');
        assertTrue(!!freModal);
        assertFalse(freModal.hasAttribute('small-loomnibox'));
        assertEquals(1, testProxy.handler.getCallCount('recordFreImpression'));

        // Demoting shrinks to resting width and hides FRE; re-expanding
        // restores FRE without counting a new impression.
        testEverywherePage.onDemoted();
        await testEverywherePage.$.flushForTesting();
        await microtasksFinished();
        assertTrue(dynamicApp.hasAttribute('small-loomnibox'));
        assertFalse(!!dynamicApp.shadowRoot.querySelector('fre-modal'));

        window.dispatchEvent(new Event('focus'));
        searchbox.$.input.inputElement.dispatchEvent(
            new FocusEvent('focusin', {bubbles: true, composed: true}));
        await microtasksFinished();
        assertFalse(dynamicApp.hasAttribute('small-loomnibox'));
        assertTrue(!!dynamicApp.shadowRoot.querySelector('fre-modal'));
        assertEquals(1, testProxy.handler.getCallCount('recordFreImpression'));
      });

  test(
      'blurring mid-dismiss animation still completes FRE dismissal once',
      async () => {
        testProxy.handler.resetResolver('dismissFre');
        testProxy.page.setFreState({
          stage: FreStage.kIntroModal,
          currentHotkeyTokens: [],
          isGoogleDse: true,
        });
        await testProxy.page.$.flushForTesting();
        await microtasksFinished();

        const freModal = app.shadowRoot.querySelector('fre-modal');
        assertTrue(!!freModal);
        const closeBtn =
            freModal.shadowRoot?.querySelector<HTMLElement>('.close-button');
        assertTrue(!!closeBtn);
        closeBtn.click();
        await microtasksFinished();
        assertTrue(freModal.classList.contains('dismissing'));
        assertEquals(0, testProxy.handler.getCallCount('dismissFre'));

        // Blurring unmounts the FRE element before fadeOutFre completes;
        // dismissal must still be sent to the browser exactly once.
        window.dispatchEvent(new Event('blur'));
        await microtasksFinished();
        assertFalse(!!app.shadowRoot.querySelector('fre-modal'));
        assertDeepEquals(
            [FreStage.kIntroModal], testProxy.handler.getArgs('dismissFre'));
      });

  test(
      'updateAimPopupEligibility toggles FRE modal Lens row live', async () => {
        testProxy.page.setFreState({
          stage: FreStage.kIntroModal,
          currentHotkeyTokens: [],
          isGoogleDse: true,
        });
        await testProxy.page.$.flushForTesting();
        await microtasksFinished();

        const freModal = app.shadowRoot.querySelector('fre-modal');
        assertTrue(!!freModal);
        assertEquals(
            2, freModal.shadowRoot.querySelectorAll('.list-item').length);

        testProxy.page.updateAimPopupEligibility(false);
        await testProxy.page.$.flushForTesting();
        await microtasksFinished();
        assertEquals(
            1, freModal.shadowRoot.querySelectorAll('.list-item').length);

        testProxy.page.updateAimPopupEligibility(true);
        await testProxy.page.$.flushForTesting();
        await microtasksFinished();
        assertEquals(
            2, freModal.shadowRoot.querySelectorAll('.list-item').length);
      });

  test(
      'passes non-Google DSE FRE state and wires modal shortcut events',
      async () => {
        testProxy.handler.resetResolver('recordFreImpression');
        testProxy.page.setFreState({
          stage: FreStage.kIntroModal,
          currentHotkeyTokens: ['Alt', 'Space'],
          isGoogleDse: false,
        });
        await testProxy.page.$.flushForTesting();
        await microtasksFinished();
        assertEquals(1, testProxy.handler.getCallCount('recordFreImpression'));

        const freModal = app.shadowRoot.querySelector('fre-modal')!;
        assertTrue(!!freModal);
        assertFalse(freModal.isGoogleDse);
        assertDeepEquals(['Alt', 'Space'], freModal.hotkeyTokens);

        const dropdownTrigger =
            freModal.shadowRoot?.querySelector<HTMLButtonElement>(
                '.dropdown-trigger')!;
        assertTrue(!!dropdownTrigger);
        dropdownTrigger.click();
        await testProxy.handler.whenCalled('showHotkeyDropdown');

        const settingsLink =
            freModal.shadowRoot?.querySelector<HTMLAnchorElement>(
                '.settings-link')!;
        assertTrue(!!settingsLink);
        settingsLink.click();
        await testProxy.handler.whenCalled('openHotkeySettings');

        // Switching to Google DSE updates Stage 1 live and records a new
        // impression for the reset Google Stage 1.
        testProxy.page.setFreState({
          stage: FreStage.kIntroModal,
          currentHotkeyTokens: ['Alt', 'Space'],
          isGoogleDse: true,
        });
        await testProxy.page.$.flushForTesting();
        await microtasksFinished();
        assertTrue(freModal.isGoogleDse);
        assertEquals(
            null, freModal.shadowRoot?.querySelector('.dropdown-trigger'));
        assertEquals(2, testProxy.handler.getCallCount('recordFreImpression'));
      });

  test(
      'shares softened card shadow token across omnibox and composebox',
      async () => {
        const cardShadow =
            getComputedStyle(app)
                .getPropertyValue('--omnibox-everywhere-card-shadow')
                .trim();
        assertNotEquals('', cardShadow);

        const omniboxEl =
            app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
        const omniboxShadow =
            getComputedStyle(omniboxEl.$.inputWrapper, '::before').boxShadow;
        assertNotEquals('none', omniboxShadow);

        await app.openComposebox();
        await microtasksFinished();
        const composeboxEl =
            app.shadowRoot.querySelector('omnibox-everywhere-composebox')!;
        const shadowContainer =
            composeboxEl.shadowRoot.querySelector<HTMLElement>(
                '#shadow-container')!;
        assertEquals(
            omniboxShadow, getComputedStyle(shadowContainer).boxShadow);
      });
});

suite('OmniboxEverywhereProfileIconTest', () => {
  let profileIcon: OmniboxEverywhereProfileIconElement;
  let testProxy: TestSearchboxBrowserProxy;
  let testEverywhereHandler: TestMock<OmniboxEverywherePageHandlerRemote>&
      OmniboxEverywherePageHandlerRemote;
  let testEverywherePage: OmniboxEverywherePageRemote;
  let addedUnboundedStubs = false;

  setup(() => {
    if (!('showUnboundedElement' in HTMLElement.prototype)) {
      addedUnboundedStubs = true;
      Object.assign(HTMLElement.prototype, {
        showUnboundedElement() {},
        hideUnboundedElement() {},
      });
    }
  });

  teardown(() => {
    if (addedUnboundedStubs) {
      Reflect.deleteProperty(HTMLElement.prototype, 'showUnboundedElement');
      Reflect.deleteProperty(HTMLElement.prototype, 'hideUnboundedElement');
      addedUnboundedStubs = false;
    }
  });

  async function createProfileIcon(profilePickerEnabled: boolean, options: {
    isEnterpriseProfile?: boolean,
    otherProfiles?: OtherEligibleProfileInfo[],
  } = {}) {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      profileAvatarUrl: 'chrome://theme/IDR_PROFILE_AVATAR_26',
      profileName: 'Test Profile',
      profileEmail: 'test@example.com',
      profileTooltipHeader: 'Chrome profile',
      profileManagedLabel: 'This profile is managed',
      otherChromeProfilesLabel: 'Other Chrome profiles',
      omniboxEverywhereProfilePickerEnabled: profilePickerEnabled,
      isEnterpriseProfile: options.isEnterpriseProfile ?? false,
    });
    testProxy = new TestSearchboxBrowserProxy();
    SearchboxBrowserProxy.setInstance(testProxy);
    testEverywhereHandler =
        TestMock.fromClass(OmniboxEverywherePageHandlerRemote);
    testEverywhereHandler.setResultFor(
        'getOtherEligibleProfilesForSwitch',
        Promise.resolve({profiles: options.otherProfiles ?? []}));
    const {instance, remote} =
        omniboxEverywhereProxyFactory.createForTest(testEverywhereHandler);
    omniboxEverywhereProxyFactory.setInstance(instance);
    testEverywherePage = remote;
    profileIcon = document.createElement('omnibox-everywhere-profile-icon');
    document.body.appendChild(profileIcon);
    await microtasksFinished();
  }

  test(
      'profile icon is not clickable when profile picker is disabled',
      async () => {
        await createProfileIcon(false);
        const container = profileIcon.$.profileContainer;
        assertEquals('BUTTON', container.tagName);
        assertFalse(container.classList.contains('clickable'));
        assertEquals('true', container.getAttribute('aria-disabled'));
        assertEquals(
            'Chrome profile Test Profile test@example.com',
            container.getAttribute('aria-label'));
        assertEquals(
            'Chrome profile\nTest Profile\ntest@example.com',
            container.getAttribute('title'));

        container.click();
        await microtasksFinished();
        assertFalse(profileIcon.$.profileMenu.open);
        assertEquals(
            0,
            testEverywhereHandler.getCallCount(
                'getOtherEligibleProfilesForSwitch'));
      });

  test('profile icon is clickable when profile picker is enabled', async () => {
    await createProfileIcon(true);
    const container = profileIcon.$.profileContainer;
    assertTrue(container.classList.contains('clickable'));
    assertEquals('false', container.getAttribute('aria-disabled'));
    assertEquals(
        'Chrome profile\nTest Profile\ntest@example.com',
        container.getAttribute('title'));
  });

  test('profile icon image has correct size', async () => {
    await createProfileIcon(false);
    const img =
        profileIcon.shadowRoot.querySelector<HTMLElement>('#profileIcon');
    assertTrue(!!img);
    assertEquals('20px', window.getComputedStyle(img).width);
    assertEquals('20px', window.getComputedStyle(img).height);
  });

  test('renders enterprise badge when profile is enterprise', async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      profileAvatarUrl: 'chrome://theme/IDR_PROFILE_AVATAR_26',
      profileName: 'Test Profile',
      profileEmail: 'test@example.com',
      omniboxEverywhereProfilePickerEnabled: true,
      isEnterpriseProfile: true,
    });
    testProxy = new TestSearchboxBrowserProxy();
    SearchboxBrowserProxy.setInstance(testProxy);
    profileIcon = document.createElement('omnibox-everywhere-profile-icon');
    document.body.appendChild(profileIcon);
    await microtasksFinished();

    assertTrue(profileIcon.hasAttribute('is-enterprise-profile'));
    const enterpriseBadge =
        profileIcon.shadowRoot.querySelector<HTMLElement>('#enterpriseBadge');
    assertTrue(!!enterpriseBadge);
  });

  test(
      'opens profile menu in unbounded mode with only current profile card when no other profiles exist',
      async () => {
        await createProfileIcon(true);
        const container = profileIcon.$.profileContainer;

        container.click();
        await microtasksFinished();

        assertTrue(profileIcon.$.profileMenu.open);
        assertTrue(
            profileIcon.$.profileMenu.getDialog().hasAttribute('unbounded'));
        assertTrue(
            !!profileIcon.shadowRoot.querySelector('.profile-card-header'));
        assertFalse(
            !!profileIcon.shadowRoot.querySelector('.other-profiles-list'));
        assertFalse(!!profileIcon.shadowRoot.querySelector(
            '.profile-card-switch-button'));
      });

  test(
      'renders managed banner, flush anchor, and switches to other profile',
      async () => {
        const otherId = '00000000000000000000000000000001';
        await createProfileIcon(true, {
          isEnterpriseProfile: true,
          otherProfiles: [{
            id: otherId,
            name: 'Charlie',
            avatarUrl: 'chrome://theme/IDR_PROFILE_AVATAR_27',
          }],
        });

        let showAtNoOffset = false;
        const origShowAt =
            profileIcon.$.profileMenu.showAt.bind(profileIcon.$.profileMenu);
        profileIcon.$.profileMenu.showAt = (target, config) => {
          showAtNoOffset = !!config?.noOffset;
          origShowAt(target, config);
        };

        profileIcon.$.profileContainer.click();
        await microtasksFinished();

        assertTrue(showAtNoOffset);
        assertEquals(
            '0px',
            window.getComputedStyle(profileIcon.$.profileMenu.getDialog())
                .marginTop);

        const banner = profileIcon.shadowRoot.querySelector<HTMLElement>(
            '.profile-managed-banner');
        assertTrue(!!banner);
        assertTrue(banner.textContent.includes('This profile is managed'));
        const header = profileIcon.shadowRoot.querySelector<HTMLElement>(
            '.profile-card-header')!;
        const bannerStyle = window.getComputedStyle(banner);
        const headerStyle = window.getComputedStyle(header);
        assertEquals(headerStyle.backgroundColor, bannerStyle.backgroundColor);
        assertEquals('12px', bannerStyle.borderTopLeftRadius);
        assertEquals('0px', bannerStyle.borderBottomLeftRadius);
        assertEquals('0px', headerStyle.borderTopLeftRadius);
        assertEquals('12px', headerStyle.borderBottomLeftRadius);

        const otherHeader = profileIcon.shadowRoot.querySelector<HTMLElement>(
            '.other-profiles-header');
        assertTrue(!!otherHeader);
        assertTrue(otherHeader.textContent.includes('Other Chrome profiles'));

        const items =
            profileIcon.shadowRoot.querySelectorAll<HTMLButtonElement>(
                '.other-profile-item');
        assertEquals(1, items.length);
        assertEquals('menuitem', items[0]!.getAttribute('role'));
        assertEquals('Charlie', items[0]!.getAttribute('title'));
        assertTrue(items[0]!.textContent.includes('Charlie'));

        items[0]!.click();
        await microtasksFinished();

        assertFalse(profileIcon.$.profileMenu.open);
        assertDeepEquals(
            [otherId], testEverywhereHandler.getArgs('switchToProfile'));
      });

  test(
      'updateOtherEligibleProfilesForSwitch updates profile list live',
      async () => {
        await createProfileIcon(true);
        assertEquals(
            0,
            profileIcon.shadowRoot.querySelectorAll('.other-profile-item')
                .length);

        testEverywherePage.updateOtherEligibleProfilesForSwitch([{
          id: '00000000000000000000000000000002',
          name: 'Personal',
          avatarUrl: 'chrome://theme/IDR_PROFILE_AVATAR_28',
        }]);
        await microtasksFinished();

        const items =
            profileIcon.shadowRoot.querySelectorAll<HTMLButtonElement>(
                '.other-profile-item');
        assertEquals(1, items.length);
        assertTrue(items[0]!.textContent.includes('Personal'));
      });

  test(
      'focusing overflowing profile items scrolls list into view', async () => {
        await createProfileIcon(true);
        testEverywherePage.updateOtherEligibleProfilesForSwitch(
            Array.from({length: 10}, (_, i) => {
              return {
                id: `0000000000000000000000000000000${i}`,
                name: `Profile ${i + 1}`,
                avatarUrl: 'chrome://theme/IDR_PROFILE_AVATAR_28',
              };
            }));
        await microtasksFinished();

        profileIcon.$.profileContainer.click();
        await microtasksFinished();

        const list = profileIcon.shadowRoot.querySelector<HTMLElement>(
            '.other-profiles-list')!;
        const items =
            profileIcon.shadowRoot.querySelectorAll<HTMLButtonElement>(
                '.other-profile-item');
        assertTrue(list.scrollHeight > list.clientHeight);
        assertEquals(0, list.scrollTop);

        items[9]!.focus({preventScroll: true});
        assertTrue(list.scrollTop > 0);

        items[0]!.focus({preventScroll: true});
        assertEquals(0, list.scrollTop);
      });

  test('clicking profile icon again closes open profile menu', async () => {
    await createProfileIcon(true);
    const container = profileIcon.$.profileContainer;

    container.click();
    await microtasksFinished();
    assertTrue(profileIcon.$.profileMenu.open);

    container.click();
    await microtasksFinished();
    assertFalse(profileIcon.$.profileMenu.open);
  });

  test(
      'falls back to profile picker when setUnbounded returns false',
      async () => {
        await createProfileIcon(true);
        profileIcon.$.profileMenu.setUnbounded = () => Promise.resolve(false);

        profileIcon.$.profileContainer.click();
        await testProxy.handler.whenCalled('openProfilePicker');
        assertEquals(1, testProxy.handler.getCallCount('openProfilePicker'));
        assertFalse(profileIcon.$.profileMenu.open);
      });

  test('closes profile menu when document becomes hidden', async () => {
    await createProfileIcon(true);
    const container = profileIcon.$.profileContainer;

    container.click();
    await microtasksFinished();
    assertTrue(profileIcon.$.profileMenu.open);

    Object.defineProperty(
        document, 'hidden', {value: true, configurable: true});
    try {
      document.dispatchEvent(new Event('visibilitychange'));
      await microtasksFinished();
      assertFalse(profileIcon.$.profileMenu.open);
    } finally {
      Object.defineProperty(
          document, 'hidden', {value: false, configurable: true});
    }
  });

  test(
      'does not open profile menu if disconnected while awaiting setUnbounded',
      async () => {
        await createProfileIcon(true);
        const container = profileIcon.$.profileContainer;

        container.click();
        profileIcon.remove();
        await microtasksFinished();

        assertFalse(profileIcon.$.profileMenu.open);
      });

  test(
      'closes open profile menu on disconnect without hideUnbounded',
      async () => {
        await createProfileIcon(true);
        const menu = profileIcon.$.profileMenu;
        let closeArg: boolean|undefined;
        const origClose = menu.close.bind(menu);
        menu.close = (unboundedAlreadyDismissed?: boolean) => {
          closeArg = unboundedAlreadyDismissed;
          origClose(unboundedAlreadyDismissed);
        };

        profileIcon.$.profileContainer.click();
        await microtasksFinished();
        assertTrue(menu.open);
        assertTrue(profileIcon.isMenuOpen);

        profileIcon.remove();
        assertEquals(true, closeArg);
        assertFalse(menu.open);
        assertFalse(profileIcon.isMenuOpen);
      });

  test(
      'clicking profile icon keeps dropdown open and opens profile menu',
      async () => {
        loadTimeData.overrideValues(
            {omniboxEverywhereProfilePickerEnabled: true});
        const omnibox = document.createElement('omnibox-everywhere-omnibox');
        document.body.appendChild(omnibox);
        await microtasksFinished();

        omnibox.dropdownIsVisible = true;
        const embeddedIcon = omnibox.$.profileIcon;
        const container = embeddedIcon.$.profileContainer;

        container.click();
        await microtasksFinished();

        assertTrue(omnibox.dropdownIsVisible);
        assertTrue(embeddedIcon.$.profileMenu.open);

        embeddedIcon.$.profileMenu.close();
        omnibox.remove();
      });

  test(
      'updateProfileInfo updates icon and persists across re-mounts',
      async () => {
        await createProfileIcon(false);

        testProxy.page.updateProfileInfo(
            'chrome://theme/IDR_PROFILE_AVATAR_1', 'Updated Name',
            'updated@example.com');
        await microtasksFinished();

        const img = profileIcon.shadowRoot.querySelector<HTMLImageElement>(
            '#profileIcon');
        assertTrue(!!img);
        assertEquals('chrome://theme/IDR_PROFILE_AVATAR_1', img.src);

        // Re-mount a fresh <omnibox-everywhere-profile-icon> (simulating
        // switching from Composebox back to Omnibox) and verify it retains
        // the updated profile info from loadTimeData.
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        const remountedIcon =
            document.createElement('omnibox-everywhere-profile-icon');
        document.body.appendChild(remountedIcon);
        await microtasksFinished();

        const remountedImg =
            remountedIcon.shadowRoot.querySelector<HTMLImageElement>(
                '#profileIcon');
        assertTrue(!!remountedImg);
        assertEquals('chrome://theme/IDR_PROFILE_AVATAR_1', remountedImg.src);
        assertEquals(
            'Chrome profile\nUpdated Name\nupdated@example.com',
            remountedIcon.$.profileContainer.getAttribute('title'));
      });
});

suite('OmniboxEverywhereContextMenuTest', () => {
  let app: OmniboxEverywhereAppElement;
  let testProxy: TestSearchboxBrowserProxy;
  let testEverywhereHandler: TestMock<OmniboxEverywherePageHandlerRemote>&
      OmniboxEverywherePageHandlerRemote;
  let testEverywherePage: OmniboxEverywherePageRemote;

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      isFuseboxEnabled: true,
      searchboxVoiceSearch: true,
      searchboxLensSearch: true,
      searchboxShowComposeEntrypoint: true,
      composeboxContextDragAndDropEnabled: true,
      energyEffectAnimationEnabled: false,
      composeboxEnergyEffectAnimationEnabled: false,
      searchboxCr23Theming: true,
      searchboxCr23SteadyStateShadow: false,
      contextManagementInComposeboxEnabled: false,
      profileAvatarUrl: 'chrome://theme/IDR_PROFILE_AVATAR_26',
      profileName: 'Test Profile',
      profileEmail: 'test@example.com',
      omniboxEverywhereProfilePickerEnabled: false,
      omniboxEverywhereUnboundedEnabled: false,
      searchboxLayoutMode: 'TallBottomContext',
      dynamicSizing: false,
      dynamicSizingWidth: 680,
      smallFont: false,
      isPersistentMode: true,
    });
    const mostVisitedHandler = TestMock.fromClass(MostVisitedPageHandlerRemote);
    const {instance: mostVisitedInstance} =
        browserProxyFactory.createForTest(mostVisitedHandler);
    browserProxyFactory.setInstance(mostVisitedInstance);
    mostVisitedHandler.setResultFor(
        'getMostVisitedExpandedState', Promise.resolve({isExpanded: false}));
    testProxy = new TestSearchboxBrowserProxy();
    SearchboxBrowserProxy.setInstance(testProxy);
    testEverywhereHandler =
        TestMock.fromClass(OmniboxEverywherePageHandlerRemote);
    testEverywhereHandler.setResultFor(
        'getOtherEligibleProfilesForSwitch', Promise.resolve({profiles: []}));
    const {instance, remote} =
        omniboxEverywhereProxyFactory.createForTest(testEverywhereHandler);
    omniboxEverywhereProxyFactory.setInstance(instance);
    testEverywherePage = remote;
    const mockPageHandler = TestMock.fromClass(PageHandlerRemote);
    ComposeboxProxyImpl.setInstance(new ComposeboxProxyImpl(
        mockPageHandler,
        testProxy.handler as unknown as SearchboxPageHandlerRemote,
        testProxy.callbackRouter as unknown as SearchboxPageCallbackRouter));

    app = document.createElement('omnibox-everywhere-app');
    document.body.appendChild(app);
    await microtasksFinished();
  });

  test('clicking entrypoint triggers showContextActionMenu', async () => {
    const omnibox = app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
    const entrypoint =
        omnibox.shadowRoot.querySelector<ContextualEntrypointButtonElement>(
            '#context')!;
    assertTrue(!!entrypoint);

    entrypoint.fire('context-menu-entrypoint-click', {
      anchorRect: {x: 10, y: 20, width: 30, height: 40},
    });

    const args =
        await testEverywhereHandler.whenCalled('showContextActionMenu');
    assertEquals(10, args.x);
    assertEquals(20, args.y);
    assertEquals(30, args.width);
    assertEquals(40, args.height);
  });

  test(
      'openComposebox with tool Mojo listener switches app to composebox mode',
      async () => {
        assertFalse(app.hasAttribute('is-composebox-mode_'));
        testEverywherePage.openComposebox({
          tool: ToolMode.kDeepSearch,
          model: ModelMode.kUnspecified,
          tab: null,
          fileToken: null,
          fileInfo: null,
          isPendingContextUpload: false,
        });
        await microtasksFinished();

        const composebox =
            app.shadowRoot.querySelector('omnibox-everywhere-composebox');
        assertTrue(!!composebox);
        assertEquals(1, testProxy.handler.getCallCount('setActiveToolMode'));
        assertEquals(
            ToolMode.kDeepSearch,
            testProxy.handler.getArgs('setActiveToolMode')[0][0]);
      });

  test(
      'openComposebox with tab Mojo listener adds tab to composebox',
      async () => {
        assertFalse(app.hasAttribute('is-composebox-mode_'));
        testEverywherePage.openComposebox({
          tool: ToolMode.kUnspecified,
          model: ModelMode.kUnspecified,
          tab: {
            tabId: 123,
            title: 'Test Tab Title',
            url: 'https://example.com',
            showInCurrentTabChip: false,
            showInPreviousTabChip: false,
            isLoading: false,
            recentTab: false,
            lastActive: {internalValue: 0n},
          },
          fileToken: null,
          fileInfo: null,
          isPendingContextUpload: false,
        });
        await microtasksFinished();

        const composebox =
            app.shadowRoot.querySelector('omnibox-everywhere-composebox');
        assertTrue(!!composebox);
      });

  test(
      'openComposebox with file Mojo listener adds file to composebox',
      async () => {
        testEverywherePage.openComposebox({
          tool: ToolMode.kUnspecified,
          model: ModelMode.kUnspecified,
          tab: null,
          fileToken: '00000000000000010000000000000002',
          fileInfo: {
            fileName: 'test_image.png',
            mimeType: 'image/png',
            imageDataUrl: 'data:image/png;base64,AAAA',
            isDeletable: true,
            selectionTime: new Date(),
          },
          isPendingContextUpload: false,
        });
        await microtasksFinished();

        const composebox =
            app.shadowRoot.querySelector('omnibox-everywhere-composebox');
        assertTrue(!!composebox);
        assertEquals(1, composebox.files.size);
        const attachment = composebox.files.values().next().value;
        assertTrue(!!attachment);
        assertEquals('test_image.png', attachment.name);
        assertEquals('image/png', attachment.type);
      });

  test(
      'file upload validation error displays error scrim in composebox',
      async () => {
        const testToken = '00000000000000010000000000000002';
        testEverywherePage.openComposebox({
          tool: ToolMode.kUnspecified,
          model: ModelMode.kUnspecified,
          tab: null,
          fileToken: testToken,
          fileInfo: {
            fileName: 'large_image.png',
            mimeType: 'image/png',
            imageDataUrl: 'data:image/png;base64,AAAA',
            isDeletable: true,
            selectionTime: new Date(),
          },
          isPendingContextUpload: false,
        });
        await microtasksFinished();

        const composebox =
            app.shadowRoot.querySelector('omnibox-everywhere-composebox');
        assertTrue(!!composebox);

        testProxy.page.onContextualInputStatusChanged(
            testToken, ContextUploadStatus.kValidationFailed,
            ContextUploadErrorType.kBrowserProcessingFileTooLargeError);
        await microtasksFinished();

        const errorScrim =
            composebox.shadowRoot.querySelector('ntp-error-scrim');
        assertTrue(!!errorScrim);

        errorScrim.fire('dismiss-error-scrim');
        await microtasksFinished();

        assertFalse(!!composebox.shadowRoot.querySelector('ntp-error-scrim'));
      });

  test(
      'max images exceeded error displays error scrim and button dismisses',
      async () => {
        const testToken = '00000000000000010000000000000003';
        testEverywherePage.openComposebox({
          tool: ToolMode.kUnspecified,
          model: ModelMode.kUnspecified,
          tab: null,
          fileToken: testToken,
          fileInfo: {
            fileName: 'eleventh_image.png',
            mimeType: 'image/png',
            imageDataUrl: null,
            isDeletable: true,
            selectionTime: new Date(),
          },
          isPendingContextUpload: false,
        });
        await microtasksFinished();

        const composebox =
            app.shadowRoot.querySelector('omnibox-everywhere-composebox');
        assertTrue(!!composebox);

        testProxy.page.onContextualInputStatusChanged(
            testToken, ContextUploadStatus.kValidationFailed,
            ContextUploadErrorType.kBrowserProcessingMaxImagesExceededError);
        await microtasksFinished();

        const errorScrim =
            composebox.shadowRoot.querySelector('ntp-error-scrim');
        assertTrue(!!errorScrim);

        const dismissBtn = errorScrim.shadowRoot.querySelector<HTMLElement>(
            '#dismissErrorButton');
        assertTrue(!!dismissBtn);
        dismissBtn.click();
        await microtasksFinished();

        assertFalse(!!composebox.shadowRoot.querySelector('ntp-error-scrim'));
        assertEquals(0, composebox.files.size);
      });

  test(
      'openComposebox with isPendingContextUpload suppresses suggestions ' +
          'dropdown',
      async () => {
        testEverywherePage.openComposebox({
          tool: ToolMode.kUnspecified,
          model: ModelMode.kUnspecified,
          tab: null,
          fileToken: null,
          fileInfo: null,
          isPendingContextUpload: true,
        });
        await microtasksFinished();

        const composebox =
            app.shadowRoot.querySelector('omnibox-everywhere-composebox');
        assertTrue(!!composebox);
        assertTrue(composebox.isPendingContextUpload);
        assertFalse(composebox.computeShowDropdown());
        composebox.isContextMenuOpen = true;
        assertFalse(composebox.computeShowDropdown());
        composebox.isContextMenuOpen = false;

        // Window blur while context upload is pending (e.g. native file picker
        // sheet taking focus) does not clear active state in persistent mode.
        window.dispatchEvent(new Event('blur'));
        await microtasksFinished();
        assertTrue(app.hasAttribute('is-active'));

        // Delivering a file context resets isPendingContextUpload and plays
        // glow.
        let glowPlayed = false;
        composebox.playGlowAnimation = () => {
          glowPlayed = true;
        };

        composebox.addFileContextFromBrowser(
            '00000000000000010000000000000004', {
              fileName: 'screenshot.png',
              mimeType: 'image/png',
              imageDataUrl: 'data:image/png;base64,AAAA',
              isDeletable: true,
              selectionTime: new Date(),
            });
        await microtasksFinished();

        assertFalse(composebox.isPendingContextUpload);
        assertTrue(glowPlayed);

        // Once the pending upload is resolved, window blur clears active state.
        window.dispatchEvent(new Event('blur'));
        await microtasksFinished();
        assertFalse(app.hasAttribute('is-active'));
      });

  test(
      'onContextUploadCancelled reverts to searchbox if initiated from ' +
          'searchbox',
      async () => {
        // Initially in searchbox mode.
        assertTrue(
            !!app.shadowRoot.querySelector('omnibox-everywhere-omnibox'));
        assertFalse(
            !!app.shadowRoot.querySelector('omnibox-everywhere-composebox'));

        testEverywherePage.openComposebox({
          tool: ToolMode.kUnspecified,
          model: ModelMode.kUnspecified,
          tab: null,
          fileToken: null,
          fileInfo: null,
          isPendingContextUpload: true,
        });
        await microtasksFinished();

        // Should be in composebox mode with isPendingContextUpload = true.
        const composebox =
            app.shadowRoot.querySelector('omnibox-everywhere-composebox');
        assertTrue(!!composebox);
        assertTrue(composebox.isPendingContextUpload);

        // Reset the mock calls before cancelling.
        testEverywhereHandler.reset();

        // Cancel the context upload.
        testEverywherePage.onContextUploadCancelled();
        await microtasksFinished();

        // App should revert to searchbox mode.
        assertFalse(
            !!app.shadowRoot.querySelector('omnibox-everywhere-composebox'));
        assertTrue(
            !!app.shadowRoot.querySelector('omnibox-everywhere-omnibox'));
        const isComposeboxArg =
            await testEverywhereHandler.whenCalled('setIsComposebox');
        assertFalse(isComposeboxArg);
      });

  test(
      'onContextUploadCancelled preserves searchbox input text when ' +
          'reverting from searchbox',
      async () => {
        const initialSearchbox =
            app.shadowRoot.querySelector('omnibox-everywhere-omnibox');
        assertTrue(!!initialSearchbox);
        initialSearchbox.setInputText('example query');
        await microtasksFinished();

        testEverywherePage.openComposebox({
          tool: ToolMode.kUnspecified,
          model: ModelMode.kUnspecified,
          tab: null,
          fileToken: null,
          fileInfo: null,
          isPendingContextUpload: true,
        });
        await microtasksFinished();

        const composebox =
            app.shadowRoot.querySelector('omnibox-everywhere-composebox');
        assertTrue(!!composebox);
        assertEquals('example query', composebox.input);

        testEverywherePage.onContextUploadCancelled();
        await microtasksFinished();

        const restoredSearchbox =
            app.shadowRoot.querySelector('omnibox-everywhere-omnibox');
        assertTrue(!!restoredSearchbox);
        assertEquals('example query', restoredSearchbox.getInputText());
      });

  test(
      'onContextUploadCancelled remains in composebox if initiated from ' +
          'composebox',
      async () => {
        // First transition to composebox mode normally (e.g. from context
        // menu).
        testEverywherePage.openComposebox({
          tool: ToolMode.kUnspecified,
          model: ModelMode.kUnspecified,
          tab: null,
          fileToken: null,
          fileInfo: null,
          isPendingContextUpload: false,
        });
        await microtasksFinished();

        let composebox =
            app.shadowRoot.querySelector('omnibox-everywhere-composebox');
        assertTrue(!!composebox);
        assertFalse(composebox.isPendingContextUpload);
        composebox.input = 'existing multiline query';
        await microtasksFinished();

        // Initiate screenshot/file upload from within composebox mode.
        testEverywherePage.openComposebox({
          tool: ToolMode.kUnspecified,
          model: ModelMode.kUnspecified,
          tab: null,
          fileToken: null,
          fileInfo: null,
          isPendingContextUpload: true,
        });
        await microtasksFinished();

        composebox =
            app.shadowRoot.querySelector('omnibox-everywhere-composebox');
        assertTrue(!!composebox);
        assertTrue(composebox.isPendingContextUpload);
        assertEquals('existing multiline query', composebox.input);

        // Cancel the context upload.
        testEverywherePage.onContextUploadCancelled();
        await microtasksFinished();

        // Should remain in composebox mode with isPendingContextUpload reset to
        // false and typed query preserved.
        composebox =
            app.shadowRoot.querySelector('omnibox-everywhere-composebox');
        assertTrue(!!composebox);
        assertFalse(composebox.isPendingContextUpload);
        assertEquals('existing multiline query', composebox.input);
      });

  test('input does not overspill profile icon in RTL or LTR', async () => {
    const omnibox = app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
    omnibox.removeAttribute('compose-button-enabled');
    const profileIcon =
        omnibox.shadowRoot.querySelector('omnibox-everywhere-profile-icon')!;
    profileIcon.setAttribute('is-enterprise-profile', '');
    await microtasksFinished();

    const inputEl = omnibox.$.input.inputElement;
    assertTrue(!!inputEl);

    for (const inputWritingDirection of ['rtl', 'ltr']) {
      inputEl.dir = inputWritingDirection;
      await microtasksFinished();
      const inputRect = inputEl.getBoundingClientRect();
      const profileRect = profileIcon.getBoundingClientRect();
      assertTrue(
          inputRect.right <= profileRect.left,
          `Input right (${inputRect.right}) overspilled profile icon left (${
              profileRect.left}) for dir=${inputWritingDirection}`);
    }
  });

  test(
      'resolves dark mode tokens across omnibox, most visited, and composebox',
      async () => {
        const rootStyle = document.documentElement.style;
        const darkTokens: Array<[string, string]> = [
          ['--color-new-tab-page-background', 'rgb(60, 60, 60)'],
          [
            '--color-new-tab-page-most-visited-foreground',
            'rgb(227, 227, 227)',
          ],
          [
            '--color-new-tab-page-add-shortcut-foreground',
            'rgb(227, 227, 227)',
          ],
          ['--color-sys-on-surface', 'rgb(227, 227, 227)'],
          ['--color-sys-on-surface-subtle', 'rgb(196, 199, 197)'],
          ['--color-sys-state-disabled', 'rgba(227, 227, 227, 0.38)'],
          ['--color-sys-neutral-outline', 'rgb(68, 71, 70)'],
          ['--color-sys-omnibox-container', 'rgb(34, 36, 42)'],
          ['--color-sys-outline', 'rgb(142, 145, 143)'],
          ['--color-sys-surface-container-high', 'rgb(42, 42, 42)'],
          ['--color-sys-surface-container-highest', 'rgb(54, 56, 58)'],
          ['--color-sys-divider', 'rgb(68, 71, 70)'],
          ['--color-omnibox-action-icon-hover', 'rgb(70, 70, 70)'],
        ];
        darkTokens.forEach(([k, v]) => rootStyle.setProperty(k, v));

        try {
          const omnibox =
              app.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
          assertTrue(!!omnibox);
          // Disable CSS transitions on both :host and #inputWrapper (whose
          // collapsed rule overrides --loomnibox-animation-duration to 220ms)
          // so ::before/::after assertions evaluate immediately after
          // microtasksFinished().
          omnibox.style.setProperty('--loomnibox-animation-duration', '0ms');
          omnibox.$.inputWrapper.style.setProperty(
              '--loomnibox-animation-duration', '0ms');
          // Even when `[is-dark]` is set, searchbox tokens must not be
          // clobbered by hardcoded light-mode colors.
          omnibox.setAttribute('is-dark', '');
          await microtasksFinished();

          const pillBeforeStyle =
              window.getComputedStyle(omnibox.$.inputWrapper, '::before');
          const pillAfterStyle =
              window.getComputedStyle(omnibox.$.inputWrapper, '::after');
          const omniboxStyle = window.getComputedStyle(omnibox);
          const isDarkScheme =
              window.matchMedia('(prefers-color-scheme: dark)').matches;
          const collapsedBorderColor = pillAfterStyle.borderTopColor;
          let expandedBorderColor = '';
          if (isDarkScheme) {
            assertEquals('rgb(34, 36, 42)', pillBeforeStyle.backgroundColor);
            assertEquals('solid', pillAfterStyle.borderTopStyle);
            assertEquals('1px', pillAfterStyle.borderTopWidth);
            assertNotEquals('rgba(0, 0, 0, 0)', collapsedBorderColor);
            assertEquals('0px', pillAfterStyle.insetInlineStart);
            assertEquals('0px', pillAfterStyle.insetInlineEnd);
            assertEquals(
                'rgb(34, 36, 42)',
                omniboxStyle.getPropertyValue('--color-searchbox-background')
                    .trim());
            const mvtContainer = app.shadowRoot.querySelector<HTMLElement>(
                '#mostVisitedContainer');
            if (mvtContainer) {
              const mvtStyle = window.getComputedStyle(mvtContainer);
              assertEquals('solid', mvtStyle.outlineStyle);
              assertEquals('1px', mvtStyle.outlineWidth);
              assertEquals('-1px', mvtStyle.outlineOffset);
              assertNotEquals('rgba(0, 0, 0, 0)', mvtStyle.outlineColor);
            }
            const mvtCloseButton = app.shadowRoot.querySelector<HTMLElement>(
                '#mostVisitedCloseButton');
            if (mvtCloseButton) {
              assertEquals(
                  'rgb(34, 36, 42)',
                  window.getComputedStyle(mvtCloseButton).backgroundColor);
            }
            const mostVisited = app.shadowRoot.querySelector('cr-most-visited');
            if (mostVisited) {
              assertEquals(
                  'rgb(54, 56, 58)',
                  window.getComputedStyle(mostVisited)
                      .getPropertyValue('--tile-background-color')
                      .trim());
            }
            const profileIcon = omnibox.$.profileIcon;
            const profileContainer = profileIcon?.$.profileContainer;
            if (profileIcon && profileContainer) {
              profileIcon.setAttribute('is-enterprise-profile', '');
              await microtasksFinished();
              assertEquals(
                  'rgb(54, 56, 58)',
                  window.getComputedStyle(profileContainer).backgroundColor);
              omnibox.setAttribute('dropdown-is-visible', '');
              await microtasksFinished();
              assertEquals(
                  'rgb(42, 42, 42)',
                  window.getComputedStyle(profileContainer).backgroundColor);
              omnibox.removeAttribute('dropdown-is-visible');
              profileIcon.removeAttribute('is-enterprise-profile');
              await microtasksFinished();
            }
          }
          omnibox.setAttribute('dropdown-is-visible', '');
          await microtasksFinished();
          assertEquals(
              '-7px',
              window.getComputedStyle(omnibox.$.inputWrapper, '::after')
                  .insetInlineStart);
          assertEquals(
              '-7px',
              window.getComputedStyle(omnibox.$.inputWrapper, '::after')
                  .insetInlineEnd);

          assertEquals(
              'rgb(60, 60, 60)',
              window.getComputedStyle(omnibox.$.inputWrapper, '::before')
                  .backgroundColor);
          assertEquals(
              'rgb(60, 60, 60)',
              omniboxStyle.getPropertyValue('--color-searchbox-background')
                  .trim());
          if (isDarkScheme) {
            const expandedAfterStyle =
                window.getComputedStyle(omnibox.$.inputWrapper, '::after');
            expandedBorderColor = expandedAfterStyle.borderTopColor;
            assertEquals('solid', expandedAfterStyle.borderTopStyle);
            assertEquals('1px', expandedAfterStyle.borderTopWidth);
            assertNotEquals('rgba(0, 0, 0, 0)', expandedBorderColor);
            assertNotEquals(collapsedBorderColor, expandedBorderColor);
          }
          omnibox.removeAttribute('dropdown-is-visible');
          await microtasksFinished();
          assertEquals(
              'rgb(227, 227, 227)',
              window.getComputedStyle(omnibox.$.input.inputElement).color);
          assertEquals(
              'rgb(68, 71, 70)',
              omniboxStyle.getPropertyValue('--color-searchbox-border').trim());
          assertEquals(
              'rgba(227, 227, 227, 0.38)',
              omniboxStyle.getPropertyValue('--color-searchbox-placeholder')
                  .trim());
          const lensPlaceholder = omnibox.$.lensPlaceholder;
          if (lensPlaceholder) {
            assertEquals(
                'rgba(227, 227, 227, 0.38)',
                window.getComputedStyle(lensPlaceholder).color);
          }

          const profileIcon = omnibox.shadowRoot.querySelector<HTMLElement>(
              'omnibox-everywhere-profile-icon')!;
          assertTrue(!!profileIcon);
          assertEquals(
              'rgb(60, 60, 60)',
              window.getComputedStyle(profileIcon)
                  .getPropertyValue('--profile-icon-background')
                  .trim());

          const mvtContainer = app.shadowRoot.querySelector<HTMLElement>(
              '#mostVisitedContainer')!;
          assertTrue(!!mvtContainer);
          assertEquals(
              window.matchMedia('(prefers-color-scheme: dark)').matches ?
                  'rgb(34, 36, 42)' :
                  'rgb(60, 60, 60)',
              window.getComputedStyle(mvtContainer).backgroundColor);

          const mvt =
              app.shadowRoot.querySelector<HTMLElement>('cr-most-visited')!;
          assertTrue(!!mvt);
          const mvtStyle = window.getComputedStyle(mvt);
          assertEquals(
              'rgb(227, 227, 227)',
              mvtStyle.getPropertyValue('--most-visited-text-color').trim());
          assertEquals(
              'rgb(227, 227, 227)',
              mvtStyle.getPropertyValue('--add-shortcut-foreground-color')
                  .trim());

          // Drag-and-drop glow stays light-themed even in dark mode in both
          // omnibox and composebox. Verify `omnibox` before `openComposebox()`
          // detaches it from the DOM.
          const verifyDragGlowLightMode =
              async (host: typeof omnibox|typeof composebox) => {
            host.animationState = GlowAnimationState.DRAGGING;
            await microtasksFinished();
            const glow = host.shadowRoot.querySelector('search-animated-glow');
            assertTrue(!!glow);
            assertEquals('dragging', glow.getAttribute('animation-state'));
            const glowStyle = window.getComputedStyle(glow);
            assertEquals(
                'rgba(255,255,255,1)',
                glowStyle
                    .getPropertyValue('--color-search-animated-glow-background')
                    .replace(/\s+/g, ''));
            const dragDropPlaceholder =
                glow.shadowRoot.querySelector<HTMLElement>(
                    '#dragDropPlaceholder')!;
            assertEquals(
                'rgb(86, 89, 94)',
                window.getComputedStyle(dragDropPlaceholder).color);
            const glowBackground =
                glow.shadowRoot.querySelector<HTMLElement>('.background')!;
            assertEquals(
                'rgb(255, 255, 255)',
                window.getComputedStyle(glowBackground).backgroundColor);
            assertEquals(
                'rgb(240, 242, 245)',
                window.getComputedStyle(glowBackground, '::before')
                    .backgroundColor);
            host.animationState = GlowAnimationState.NONE;
            await microtasksFinished();
            assertEquals(
                'rgb(60, 60, 60)',
                window.getComputedStyle(glow)
                    .getPropertyValue('--cr-composebox-background-color')
                    .trim());
          };

          await verifyDragGlowLightMode(omnibox);

          app.setAttribute('energy-effect-enabled_', '');
          omnibox.setAttribute('is-fusebox-enabled', '');
          omnibox.isDraggingFile = true;
          omnibox.animationState = GlowAnimationState.DRAGGING;
          await microtasksFinished();
          assertTrue(omnibox.hasAttribute('is-dragging-file'));
          assertEquals(
              'rgba(0, 0, 0, 0)', window.getComputedStyle(omnibox).borderColor);
          assertEquals(
              'rgba(0, 0, 0, 0)',
              window.getComputedStyle(omnibox.$.inputWrapper, '::before')
                  .backgroundColor);
          assertEquals(
              'rgba(0, 0, 0, 0)',
              window.getComputedStyle(omnibox.$.inputWrapper, '::after')
                  .borderTopColor);
          omnibox.isDraggingFile = false;
          omnibox.animationState = GlowAnimationState.NONE;
          await microtasksFinished();
          assertEquals(
              'rgb(68, 71, 70)', window.getComputedStyle(omnibox).borderColor);
          assertEquals(
              window.matchMedia('(prefers-color-scheme: dark)').matches ?
                  'rgb(34, 36, 42)' :
                  'rgb(60, 60, 60)',
              window.getComputedStyle(omnibox.$.inputWrapper, '::before')
                  .backgroundColor);
          if (window.matchMedia('(prefers-color-scheme: dark)').matches) {
            assertNotEquals(
                'rgba(0, 0, 0, 0)',
                window.getComputedStyle(omnibox.$.inputWrapper, '::after')
                    .borderTopColor);
          }

          testEverywherePage.openComposebox({
            tool: ToolMode.kUnspecified,
            model: ModelMode.kUnspecified,
            tab: null,
            fileToken: null,
            fileInfo: null,
            isPendingContextUpload: false,
          });
          await microtasksFinished();

          const composebox =
              app.shadowRoot.querySelector('omnibox-everywhere-composebox')!;
          assertTrue(!!composebox);
          if (isDarkScheme) {
            const composeboxAfterStyle =
                window.getComputedStyle(composebox.$.composebox, '::after');
            assertEquals('solid', composeboxAfterStyle.borderTopStyle);
            assertEquals('1px', composeboxAfterStyle.borderTopWidth);
            assertEquals(
                expandedBorderColor, composeboxAfterStyle.borderTopColor);
          }
          const composeboxStyle = window.getComputedStyle(composebox);
          for (const prop
                   of ['--color-composebox-background',
                       '--cr-composebox-background-color',
                       '--color-search-animated-glow-background',
          ]) {
            assertEquals(
                'rgb(60, 60, 60)',
                composeboxStyle.getPropertyValue(prop).trim());
          }
          assertEquals(
              'rgb(68, 71, 70)',
              composeboxStyle.getPropertyValue('--color-composebox-border')
                  .trim());
          assertEquals(
              'rgb(227, 227, 227)',
              composeboxStyle.getPropertyValue('--color-composebox-font')
                  .trim());
          assertEquals(
              'rgba(227, 227, 227, 0.38)',
              composeboxStyle
                  .getPropertyValue('--cr-composebox-input-placeholder-color')
                  .trim());

          await verifyDragGlowLightMode(composebox);
        } finally {
          darkTokens.forEach(([k]) => rootStyle.removeProperty(k));
        }
      });

  test(
      'onOverflowMenuClosed Mojo listener resets searchbox overflow state',
      async () => {
        const omnibox =
            app.shadowRoot.querySelector('omnibox-everywhere-omnibox');
        assertTrue(!!omnibox);
        omnibox.isOverflowMenuOpen = true;
        await microtasksFinished();

        testEverywherePage.onOverflowMenuClosed();
        await microtasksFinished();

        assertFalse(omnibox.isOverflowMenuOpen);
      });

  test('onDemoted closes active voice search overlay', async () => {
    const omnibox = app.shadowRoot.querySelector('omnibox-everywhere-omnibox');
    assertTrue(!!omnibox);
    omnibox.fire('open-voice-search');
    await microtasksFinished();
    assertTrue(!!app.shadowRoot.querySelector('#voiceSearchDialog'));

    testEverywherePage.onDemoted();
    await testEverywherePage.$.flushForTesting();
    await microtasksFinished();

    assertEquals(null, app.shadowRoot.querySelector('#voiceSearchDialog'));
    assertFalse(app.hasAttribute('show-voice-search-overlay_'));
  });

  test(
      'visibilitychange to hidden closes active voice search overlay',
      async () => {
        const omnibox =
            app.shadowRoot.querySelector('omnibox-everywhere-omnibox');
        assertTrue(!!omnibox);
        omnibox.fire('open-voice-search');
        await microtasksFinished();
        assertTrue(!!app.shadowRoot.querySelector('#voiceSearchDialog'));

        const originalDescriptor = Object.getOwnPropertyDescriptor(
            Document.prototype, 'visibilityState');
        Object.defineProperty(
            document, 'visibilityState', {configurable: true, value: 'hidden'});
        try {
          document.dispatchEvent(new Event('visibilitychange'));
          await microtasksFinished();
          assertEquals(
              null, app.shadowRoot.querySelector('#voiceSearchDialog'));
          assertFalse(app.hasAttribute('show-voice-search-overlay_'));
        } finally {
          if (originalDescriptor) {
            Object.defineProperty(
                Document.prototype, 'visibilityState', originalDescriptor);
          } else {
            delete (document as {visibilityState?: string}).visibilityState;
          }
        }
      });

  test(
      'exiting inVoiceSearchMode resets LISTENING animationState', async () => {
        const omnibox =
            app.shadowRoot.querySelector('omnibox-everywhere-omnibox');
        assertTrue(!!omnibox);
        omnibox.inVoiceSearchMode = true;
        omnibox.animationState = GlowAnimationState.LISTENING;
        await microtasksFinished();

        omnibox.inVoiceSearchMode = false;
        await microtasksFinished();

        assertEquals(GlowAnimationState.NONE, omnibox.animationState);
      });

  test(
      'AudioProcessorService ignores concurrent startMonitoringLevels and ' +
          'stops stream cancelled while getUserMedia is pending',
      async () => {
        const originalGetUserMedia =
            navigator.mediaDevices.getUserMedia.bind(navigator.mediaDevices);
        let getUserMediaCalls = 0;
        let resolveStream: (stream: MediaStream) => void = () => {};
        const pendingStream = new Promise<MediaStream>((resolve) => {
          resolveStream = resolve;
        });

        navigator.mediaDevices.getUserMedia = () => {
          getUserMediaCalls++;
          return pendingStream;
        };

        let stoppedTracks = 0;
        const fakeStream = {
          getTracks: () => {
            return [{
              stop: () => {
                stoppedTracks++;
              },
            }];
          },
        } as unknown as MediaStream;

        try {
          const service = new AudioProcessorService();
          const firstStart = service.startMonitoringLevels();
          const secondStart = service.startMonitoringLevels();
          assertEquals(1, getUserMediaCalls);
          assertFalse(await secondStart);

          await service.stopListening();
          resolveStream(fakeStream);
          assertFalse(await firstStart);
          assertEquals(1, stoppedTracks);
        } finally {
          navigator.mediaDevices.getUserMedia = originalGetUserMedia;
        }
      });

  test(
      'AudioProcessorService resets listening on error and isolates stale ' +
          'session on rapid restart',
      async () => {
        const originalGetUserMedia =
            navigator.mediaDevices.getUserMedia.bind(navigator.mediaDevices);
        const OriginalAudioContext = window.AudioContext;
        let callIndex = 0;
        let resolveStaleStream: (stream: MediaStream) => void = () => {};
        const staleStreamPromise = new Promise<MediaStream>((resolve) => {
          resolveStaleStream = resolve;
        });

        let staleStopped = 0;
        const staleStream = {
          getTracks: () => {
            return [{
              stop: () => {
                staleStopped++;
              },
            }];
          },
        } as unknown as MediaStream;

        let activeStopped = 0;
        const activeStream = {
          getTracks: () => {
            return [{
              stop: () => {
                activeStopped++;
              },
            }];
          },
        } as unknown as MediaStream;

        window.AudioContext =
            (class {
              state = 'running';
              resume() {
                return Promise.resolve();
              }
              close() {
                return Promise.resolve();
              }
              createAnalyser() {
                return {
                  fftSize: 0,
                  smoothingTimeConstant: 0,
                  frequencyBinCount: 512,
                };
              }
              createMediaStreamSource() {
                return {connect: () => {}, disconnect: () => {}};
              }
            }) as unknown as typeof AudioContext;

        navigator.mediaDevices.getUserMedia = () => {
          callIndex++;
          if (callIndex === 1) {
            return Promise.reject(new Error('denied'));
          }
          if (callIndex === 2) {
            return staleStreamPromise;
          }
          return Promise.resolve(activeStream);
        };

        try {
          const service = new AudioProcessorService();
          // Error resets isListening so a subsequent call can start.
          assertFalse(await service.startMonitoringLevels());

          // Rapid restart: stale session resolves after new session starts.
          const staleStart = service.startMonitoringLevels();
          await service.stopListening();
          const activeStart = service.startMonitoringLevels();
          assertTrue(await activeStart);

          resolveStaleStream(staleStream);
          assertFalse(await staleStart);
          assertEquals(1, staleStopped);
          assertEquals(0, activeStopped);

          await service.stopListening();
          assertEquals(1, activeStopped);
        } finally {
          navigator.mediaDevices.getUserMedia = originalGetUserMedia;
          window.AudioContext = OriginalAudioContext;
        }
      });

  test(
      'unbounded WebUI context menu enabled renders entrypoint-and-menu in ' +
          'omnibox and composebox and transitions on action selection',
      async () => {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        loadTimeData.overrideValues({
          omniboxEverywhereUnboundedEnabled: true,
        });
        try {
          const unboundedApp = document.createElement('omnibox-everywhere-app');
          document.body.appendChild(unboundedApp);
          await microtasksFinished();

          const omnibox = unboundedApp.shadowRoot.querySelector(
              'omnibox-everywhere-omnibox')!;
          assertTrue(!!omnibox);
          assertTrue(omnibox.omniboxEverywhereUnboundedEnabled);

          const omniboxEntrypoint =
              omnibox.shadowRoot
                  .querySelector<ContextualEntrypointAndMenuElement>(
                      '#context')!;
          assertTrue(!!omniboxEntrypoint);
          assertEquals(
              'CR-COMPOSEBOX-CONTEXTUAL-ENTRYPOINT-AND-MENU',
              omniboxEntrypoint.tagName);
          assertTrue(omniboxEntrypoint.unboundedMenuEnabled);

          // Opening the context menu via keyboard/openContextMenu opens the
          // WebUI menu directly without calling showContextActionMenu on C++.
          omnibox.openContextMenu();
          await microtasksFinished();
          assertTrue(omnibox.isContextMenuOpen);
          assertEquals(
              0, testEverywhereHandler.getCallCount('showContextActionMenu'));

          // Selecting a tab from the WebUI menu transitions to Composebox mode.
          omniboxEntrypoint.fire('add-tab-context', {
            id: 42,
            title: 'Example Tab',
            url: 'https://example.com',
            delayUpload: false,
          });
          await microtasksFinished();

          const composebox = unboundedApp.shadowRoot.querySelector(
              'omnibox-everywhere-composebox')!;
          assertTrue(!!composebox);
          assertTrue(composebox.omniboxEverywhereUnboundedEnabled);

          composebox.inputState = createTestInputState();
          await microtasksFinished();

          const composeboxEntrypoint =
              composebox.shadowRoot
                  .querySelector<ContextualEntrypointAndMenuElement>(
                      '#contextEntrypoint')!;
          assertTrue(!!composeboxEntrypoint);
          assertEquals(
              'CR-COMPOSEBOX-CONTEXTUAL-ENTRYPOINT-AND-MENU',
              composeboxEntrypoint.tagName);
          assertTrue(composeboxEntrypoint.unboundedMenuEnabled);
        } finally {
          loadTimeData.overrideValues({
            omniboxEverywhereUnboundedEnabled: false,
          });
        }
      });

  test(
      'unbounded omnibox handlers load tab suggestions, previews, tools, ' +
          'models, and drive uploads',
      async () => {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        loadTimeData.overrideValues({
          omniboxEverywhereUnboundedEnabled: true,
        });
        try {
          const unboundedApp = document.createElement('omnibox-everywhere-app');
          document.body.appendChild(unboundedApp);
          await microtasksFinished();

          const omnibox = unboundedApp.shadowRoot.querySelector(
              'omnibox-everywhere-omnibox')!;
          const omniboxEntrypoint =
              omnibox.shadowRoot
                  .querySelector<ContextualEntrypointAndMenuElement>(
                      '#context')!;

          // Tab suggestions load on hover and preview fetches invoke callback.
          testProxy.handler.setResultFor('getRecentTabs', Promise.resolve({
            tabs: [{
              tabId: 7,
              title: 'Recent Tab',
              url: 'https://recent.example',
              showInCurrentTabChip: true,
              lastActive: {internalValue: 0n},
            }],
          }));
          testProxy.handler.setResultFor(
              'getTabPreview',
              Promise.resolve({previewDataUrl: 'data:image/png;base64,abc'}));
          omniboxEntrypoint.fire('context-menu-entrypoint-hover');
          await testProxy.handler.whenCalled('getRecentTabs');
          await microtasksFinished();
          assertEquals(1, omniboxEntrypoint.tabSuggestions.length);

          let fetchedPreview = '';
          omniboxEntrypoint.fire('get-tab-preview', {
            tabId: 7,
            onPreviewFetched: (url: string) => {
              fetchedPreview = url;
            },
          });
          await testProxy.handler.whenCalled('getTabPreview');
          assertEquals('data:image/png;base64,abc', fetchedPreview);

          // Restricted drive status does not call onDriveUploadClicked.
          testProxy.handler.setResultFor(
              'getDriveDisclaimerStatus',
              Promise.resolve({status: DriveDisclaimerStatus.kRestricted}));
          testProxy.handler.resetResolver('onDriveUploadClicked');
          omniboxEntrypoint.fire('open-drive-upload');
          await testProxy.handler.whenCalled('getDriveDisclaimerStatus');
          await microtasksFinished();
          assertEquals(
              0, testProxy.handler.getCallCount('onDriveUploadClicked'));

          // Non-restricted drive upload with files opens composebox.
          testProxy.handler.setResultFor(
              'getDriveDisclaimerStatus',
              Promise.resolve({status: DriveDisclaimerStatus.kAccepted}));
          testProxy.handler.setResultFor(
              'onDriveUploadClicked', Promise.resolve({
                response: {
                  files: [{
                    token: {high: 1n, low: 2n},
                    mimeType: 'application/pdf',
                    fileName: 'doc.pdf',
                    iconUrl: null,
                  }],
                  error: null,
                },
              }));
          omniboxEntrypoint.fire('open-drive-upload');
          await testProxy.handler.whenCalled('onDriveUploadClicked');
          await microtasksFinished();
          assertTrue(!!unboundedApp.shadowRoot.querySelector(
              'omnibox-everywhere-composebox'));

          // Drive upload error with enum value 0 (kSizeLimitExceeded) and empty
          // files still opens composebox so the error is surfaced.
          document.body.innerHTML = window.trustedTypes!.emptyHTML;
          const errorApp = document.createElement('omnibox-everywhere-app');
          document.body.appendChild(errorApp);
          await microtasksFinished();
          const errorOmnibox =
              errorApp.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
          const errorEntrypoint =
              errorOmnibox.shadowRoot
                  .querySelector<ContextualEntrypointAndMenuElement>(
                      '#context')!;
          testProxy.handler.setResultFor(
              'onDriveUploadClicked', Promise.resolve({
                response: {
                  files: [],
                  error: 0,  // DriveUploadError.kSizeLimitExceeded
                },
              }));
          errorEntrypoint.fire('open-drive-upload');
          await testProxy.handler.whenCalled('onDriveUploadClicked');
          await microtasksFinished();
          assertTrue(!!errorApp.shadowRoot.querySelector(
              'omnibox-everywhere-composebox'));

          // openContextMenu() from collapsed pill sets isContextMenuOpen
          // immediately and onTabStripChanged skips getRecentTabs() when
          // closed.
          document.body.innerHTML = window.trustedTypes!.emptyHTML;
          const collapsedApp = document.createElement('omnibox-everywhere-app');
          document.body.appendChild(collapsedApp);
          await microtasksFinished();
          const collapsedOmnibox = collapsedApp.shadowRoot.querySelector(
              'omnibox-everywhere-omnibox')!;
          testProxy.handler.resetResolver('getRecentTabs');
          testProxy.handler.setResultFor(
              'getRecentTabs', Promise.resolve({tabs: []}));
          testProxy.page.onTabStripChanged();
          await microtasksFinished();
          assertEquals(0, testProxy.handler.getCallCount('getRecentTabs'));
          collapsedOmnibox.openContextMenu();
          assertTrue(collapsedOmnibox.isContextMenuOpen);
          await testProxy.handler.whenCalled('getRecentTabs');
          await microtasksFinished();
          collapsedOmnibox.shadowRoot
              .querySelector<ContextualEntrypointAndMenuElement>(
                  '#context')!.closeMenu();
          await microtasksFinished();

          // Tool and model clicks from omnibox open composebox with mode/model.
          document.body.innerHTML = window.trustedTypes!.emptyHTML;
          const app2 = document.createElement('omnibox-everywhere-app');
          document.body.appendChild(app2);
          await microtasksFinished();
          const omnibox2 =
              app2.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
          const entrypoint2 =
              omnibox2.shadowRoot
                  .querySelector<ContextualEntrypointAndMenuElement>(
                      '#context')!;
          const openComposebox2 = eventToPromise('open-composebox', omnibox2);
          entrypoint2.fire('tool-click', {toolMode: ToolMode.kDeepSearch});
          await openComposebox2;
          await microtasksFinished();
          assertTrue(
              !!app2.shadowRoot.querySelector('omnibox-everywhere-composebox'));

          document.body.innerHTML = window.trustedTypes!.emptyHTML;
          const app3 = document.createElement('omnibox-everywhere-app');
          document.body.appendChild(app3);
          await microtasksFinished();
          const omnibox3 =
              app3.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
          const entrypoint3 =
              omnibox3.shadowRoot
                  .querySelector<ContextualEntrypointAndMenuElement>(
                      '#context')!;
          const openComposebox3 = eventToPromise('open-composebox', omnibox3);
          entrypoint3.fire('model-click', {model: ModelMode.kGeminiRegular});
          await openComposebox3;
          await microtasksFinished();
          assertTrue(
              !!app3.shadowRoot.querySelector('omnibox-everywhere-composebox'));
        } finally {
          loadTimeData.overrideValues({
            omniboxEverywhereUnboundedEnabled: false,
          });
        }
      });

  test(
      'unbounded composebox disables screenshot menu items when max inputs ' +
          'reached',
      async () => {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        loadTimeData.overrideValues({
          omniboxEverywhereUnboundedEnabled: true,
        });
        try {
          const unboundedApp = document.createElement('omnibox-everywhere-app');
          document.body.appendChild(unboundedApp);
          await microtasksFinished();

          await unboundedApp.openComposebox();
          await microtasksFinished();

          const composebox = unboundedApp.shadowRoot.querySelector(
              'omnibox-everywhere-composebox')!;
          assertTrue(!!composebox);

          composebox.inputState = createTestInputState({maxTotalInputs: 1});
          await microtasksFinished();

          const screenshotBtn =
              composebox.shadowRoot.querySelector<HTMLElement>(
                  '#lensSearchButton')!;
          assertTrue(!!screenshotBtn);
          screenshotBtn.click();
          await microtasksFinished();

          const fullscreenBtn =
              composebox.shadowRoot.querySelector<HTMLButtonElement>(
                  '#screenshotFullscreen')!;
          assertFalse(fullscreenBtn.disabled);

          composebox.addFileContextFromBrowser('token-1', {
            fileName: 'a.png',
            mimeType: 'image/png',
            imageDataUrl: null,
            isDeletable: true,
            selectionTime: new Date(0),
          });
          await microtasksFinished();
          assertTrue(fullscreenBtn.disabled);
        } finally {
          loadTimeData.overrideValues({
            omniboxEverywhereUnboundedEnabled: false,
          });
        }
      });

  test(
      'unbounded screenshot menu falls back to native when setUnbounded ' +
          'returns false and cleans up pointerup on pointercancel',
      async () => {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        loadTimeData.overrideValues({
          omniboxEverywhereUnboundedEnabled: true,
        });
        try {
          const unboundedApp = document.createElement('omnibox-everywhere-app');
          document.body.appendChild(unboundedApp);
          await microtasksFinished();

          const omnibox = unboundedApp.shadowRoot.querySelector(
              'omnibox-everywhere-omnibox')!;
          const menu = omnibox.shadowRoot.querySelector<CrActionMenuElement>(
              '#screenshotMenu')!;
          assertTrue(!!menu);
          const origSetUnbounded = menu.setUnbounded.bind(menu);
          menu.setUnbounded = () => Promise.resolve(false);

          testProxy.handler.resetResolver('showScreenshotMenu');
          const lensBtn = omnibox.shadowRoot.querySelector<HTMLElement>(
              '#lensSearchButton')!;
          lensBtn.click();
          await testProxy.handler.whenCalled('showScreenshotMenu');
          assertEquals(1, testProxy.handler.getCallCount('showScreenshotMenu'));

          // Simulate pointercancel before pointerup while menu is open:
          // listener should be cleaned up and not clobber a later click.
          menu.setUnbounded = origSetUnbounded;
          lensBtn.dispatchEvent(
              new PointerEvent('pointerdown', {button: 0, bubbles: true}));
          lensBtn.dispatchEvent(
              new PointerEvent('pointercancel', {bubbles: true}));
          omnibox.isScreenshotMenuOpen = false;
          await microtasksFinished();
          window.dispatchEvent(new PointerEvent('pointerup'));
          await new Promise(resolve => setTimeout(resolve, 0));
          lensBtn.click();
          await microtasksFinished();
          assertTrue(omnibox.isScreenshotMenuOpen);
        } finally {
          loadTimeData.overrideValues({
            omniboxEverywhereUnboundedEnabled: false,
          });
        }
      });

  test(
      'unbounded WebUI upload routes through openFileUploadDialog and closes menu',
      async () => {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        loadTimeData.overrideValues({
          omniboxEverywhereUnboundedEnabled: true,
        });
        try {
          const unboundedApp = document.createElement('omnibox-everywhere-app');
          document.body.appendChild(unboundedApp);
          await microtasksFinished();

          const omnibox = unboundedApp.shadowRoot.querySelector(
              'omnibox-everywhere-omnibox')!;
          assertTrue(!!omnibox);
          const omniboxEntrypoint =
              omnibox.shadowRoot
                  .querySelector<ContextualEntrypointAndMenuElement>(
                      '#context')!;
          assertTrue(!!omniboxEntrypoint);

          // Opening upload from omnibox closes menu, clears autocomplete
          // matches, and routes through `openFileUploadDialog`.
          let clearedAutocompleteMatches = false;
          const origClearAutocompleteMatches =
              omnibox.clearAutocompleteMatches.bind(omnibox);
          omnibox.clearAutocompleteMatches = () => {
            clearedAutocompleteMatches = true;
            origClearAutocompleteMatches();
          };
          omnibox.openContextMenu();
          await microtasksFinished();
          assertTrue(omnibox.isContextMenuOpen);
          testEverywhereHandler.resetResolver('openFileUploadDialog');
          omniboxEntrypoint.fire('open-image-upload');
          await microtasksFinished();
          assertFalse(omnibox.isContextMenuOpen);
          assertTrue(clearedAutocompleteMatches);
          assertEquals(
              true,
              await testEverywhereHandler.whenCalled('openFileUploadDialog'));

          // Transition to composebox and verify upload routing there too.
          omniboxEntrypoint.fire('add-tab-context', {
            id: 42,
            title: 'Example Tab',
            url: 'https://example.com',
            delayUpload: false,
          });
          await microtasksFinished();

          const composebox = unboundedApp.shadowRoot.querySelector(
              'omnibox-everywhere-composebox')!;
          assertTrue(!!composebox);
          composebox.inputState = createTestInputState({
            allowedInputTypes: [
              InputType.kBrowserTab,
              InputType.kLensImage,
              InputType.kLensFile,
            ],
          });
          await microtasksFinished();
          const composeboxEntrypoint =
              composebox.shadowRoot
                  .querySelector<ContextualEntrypointAndMenuElement>(
                      '#contextEntrypoint')!;
          assertTrue(!!composeboxEntrypoint);

          composeboxEntrypoint.fire('context-menu-entrypoint-click');
          await microtasksFinished();
          assertTrue(composebox.isContextMenuOpen);

          testEverywhereHandler.resetResolver('openFileUploadDialog');
          composeboxEntrypoint.fire('open-file-upload');
          await microtasksFinished();
          assertFalse(composebox.isContextMenuOpen);
          assertTrue(composebox.isPendingContextUpload);
          assertFalse(composebox.showDropdown);
          assertEquals(
              false,
              await testEverywhereHandler.whenCalled('openFileUploadDialog'));
        } finally {
          loadTimeData.overrideValues({
            omniboxEverywhereUnboundedEnabled: false,
          });
        }
      });

  test(
      'unbounded WebUI menus suppress post-menu hover and mutually exclude',
      async () => {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        loadTimeData.overrideValues({
          omniboxEverywhereUnboundedEnabled: true,
        });
        try {
          const unboundedApp = document.createElement('omnibox-everywhere-app');
          document.body.appendChild(unboundedApp);
          await microtasksFinished();

          const omnibox = unboundedApp.shadowRoot.querySelector(
              'omnibox-everywhere-omnibox')!;
          assertTrue(!!omnibox);
          const omniboxEntrypoint =
              omnibox.shadowRoot
                  .querySelector<ContextualEntrypointAndMenuElement>(
                      '#context')!;
          assertTrue(!!omniboxEntrypoint);

          // Closing menu activates hover suppression (keeping pointer-events
          // enabled for stationary clicks) until pointer moves >=3px,
          // pointerdown, wheel, or keydown.
          omniboxEntrypoint.fire('context-menu-entrypoint-click');
          await microtasksFinished();
          omniboxEntrypoint.fire('open-file-upload');
          await microtasksFinished();
          assertTrue(omnibox.hasAttribute('suppress-dropdown-hover'));
          assertEquals(
              'auto', window.getComputedStyle(omnibox.$.matches).pointerEvents);
          assertEquals(
              'transparent',
              window.getComputedStyle(omnibox.$.matches)
                  .getPropertyValue(
                      '--color-searchbox-results-background-hovered')
                  .trim());

          document.dispatchEvent(
              new PointerEvent('pointermove', {clientX: 40, clientY: 80}));
          document.dispatchEvent(
              new PointerEvent('pointermove', {clientX: 41, clientY: 81}));
          await microtasksFinished();
          assertTrue(omnibox.hasAttribute('suppress-dropdown-hover'));
          document.dispatchEvent(
              new PointerEvent('pointermove', {clientX: 50, clientY: 80}));
          await microtasksFinished();
          assertFalse(omnibox.hasAttribute('suppress-dropdown-hover'));

          // Keyboard, pointerdown, and wheel interactions also clear hover
          // suppression.
          omniboxEntrypoint.fire('context-menu-entrypoint-click');
          await microtasksFinished();
          omniboxEntrypoint.fire('open-file-upload');
          await microtasksFinished();
          assertTrue(omnibox.hasAttribute('suppress-dropdown-hover'));
          document.dispatchEvent(new KeyboardEvent('keydown', {key: 'Escape'}));
          await microtasksFinished();
          assertFalse(omnibox.hasAttribute('suppress-dropdown-hover'));

          omniboxEntrypoint.fire('context-menu-entrypoint-click');
          await microtasksFinished();
          omniboxEntrypoint.fire('open-file-upload');
          await microtasksFinished();
          assertTrue(omnibox.hasAttribute('suppress-dropdown-hover'));
          document.dispatchEvent(new PointerEvent('pointerdown', {button: 0}));
          await microtasksFinished();
          assertFalse(omnibox.hasAttribute('suppress-dropdown-hover'));

          omniboxEntrypoint.fire('context-menu-entrypoint-click');
          await microtasksFinished();
          omniboxEntrypoint.fire('context-menu-closed');
          await microtasksFinished();
          assertTrue(omnibox.hasAttribute('suppress-dropdown-hover'));
          document.dispatchEvent(new WheelEvent('wheel', {deltaY: 10}));
          await microtasksFinished();
          assertFalse(omnibox.hasAttribute('suppress-dropdown-hover'));

          // Opening screenshot menu closes context menu, and vice versa.
          omniboxEntrypoint.fire('context-menu-entrypoint-click');
          await microtasksFinished();
          assertTrue(omnibox.isContextMenuOpen);
          assertEquals(
              'none', window.getComputedStyle(omnibox.$.matches).pointerEvents);

          const lensButton = omnibox.shadowRoot.querySelector<HTMLElement>(
              '#lensSearchButton');
          assertTrue(!!lensButton);
          lensButton.click();
          await microtasksFinished();
          assertFalse(omnibox.isContextMenuOpen);
          assertTrue(omnibox.isScreenshotMenuOpen);
          assertEquals(
              'none', window.getComputedStyle(omnibox.$.matches).pointerEvents);

          omniboxEntrypoint.fire('context-menu-entrypoint-click');
          await microtasksFinished();
          assertFalse(omnibox.isScreenshotMenuOpen);
          assertTrue(omnibox.isContextMenuOpen);

          // Transition to composebox and verify mutual exclusion & hover
          // suppression there too.
          omniboxEntrypoint.fire('add-tab-context', {
            id: 42,
            title: 'Example Tab',
            url: 'https://example.com',
            delayUpload: false,
          });
          await microtasksFinished();

          const composebox = unboundedApp.shadowRoot.querySelector(
              'omnibox-everywhere-composebox')!;
          assertTrue(!!composebox);
          composebox.inputState = createTestInputState({
            allowedInputTypes: [
              InputType.kBrowserTab,
              InputType.kLensImage,
              InputType.kLensFile,
            ],
          });
          await microtasksFinished();
          const composeboxEntrypoint =
              composebox.shadowRoot
                  .querySelector<ContextualEntrypointAndMenuElement>(
                      '#contextEntrypoint')!;
          assertTrue(!!composeboxEntrypoint);

          composeboxEntrypoint.fire('context-menu-entrypoint-click');
          await microtasksFinished();
          assertTrue(composebox.isContextMenuOpen);
          assertFalse(composebox.showDropdown);

          const composeboxLensButton =
              composebox.shadowRoot.querySelector<HTMLElement>(
                  '#lensSearchButton');
          assertTrue(!!composeboxLensButton);
          composeboxLensButton.click();
          await microtasksFinished();
          assertFalse(composebox.isContextMenuOpen);
          assertTrue(composebox.isScreenshotMenuOpen);
          assertFalse(composebox.showDropdown);

          composeboxEntrypoint.fire('context-menu-entrypoint-click');
          await microtasksFinished();
          assertFalse(composebox.isScreenshotMenuOpen);
          assertTrue(composebox.isContextMenuOpen);

          // Clicking the '+' entrypoint button while open closes the menu.
          const entrypointButton =
              composeboxEntrypoint.shadowRoot?.querySelector<HTMLElement>(
                  '#entrypointButton');
          assertTrue(!!entrypointButton);
          entrypointButton.dispatchEvent(new PointerEvent(
              'pointerdown', {button: 0, bubbles: true, composed: true}));
          entrypointButton.dispatchEvent(
              new MouseEvent('click', {bubbles: true, composed: true}));
          await microtasksFinished();
          assertFalse(composebox.isContextMenuOpen);

          composeboxEntrypoint.fire('context-menu-entrypoint-click');
          await microtasksFinished();
          assertTrue(composebox.isContextMenuOpen);

          composeboxEntrypoint.fire('open-file-upload');
          await microtasksFinished();
          assertTrue(composebox.hasAttribute('suppress-dropdown-hover'));
          document.dispatchEvent(new KeyboardEvent('keydown', {key: 'Escape'}));
          await microtasksFinished();
          assertFalse(composebox.hasAttribute('suppress-dropdown-hover'));
        } finally {
          loadTimeData.overrideValues({
            omniboxEverywhereUnboundedEnabled: false,
          });
        }
      });

  test('open context menu darkens entrypoint button background', async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      omniboxEverywhereUnboundedEnabled: true,
    });
    try {
      const unboundedApp = document.createElement('omnibox-everywhere-app');
      document.body.appendChild(unboundedApp);
      await microtasksFinished();

      const omnibox =
          unboundedApp.shadowRoot.querySelector('omnibox-everywhere-omnibox')!;
      assertTrue(!!omnibox);
      testProxy.page.onInputStateChanged(createTestInputState({
        allowedInputTypes:
            [InputType.kBrowserTab, InputType.kLensImage, InputType.kLensFile],
      }));
      await testProxy.page.$.flushForTesting();
      await omnibox.updateComplete;
      omnibox.style.setProperty(
          '--color-searchbox-results-button-hover', 'rgb(200, 200, 200)');
      omnibox.style.setProperty('--color-sys-on-surface', 'rgb(0, 0, 0)');

      const entrypointMenu =
          omnibox.shadowRoot.querySelector<ContextualEntrypointAndMenuElement>(
              '#context')!;
      assertTrue(!!entrypointMenu);
      await entrypointMenu.updateComplete;
      const entrypointButtonHost = entrypointMenu.shadowRoot.querySelector(
          'cr-composebox-contextual-entrypoint-button')!;
      assertTrue(!!entrypointButtonHost);
      await entrypointButtonHost.updateComplete;
      const entrypointButton =
          entrypointButtonHost.shadowRoot.querySelector<HTMLElement>(
              '#entrypoint')!;
      assertTrue(!!entrypointButton);

      const restingBackground =
          window.getComputedStyle(entrypointButton).backgroundColor;
      assertFalse(omnibox.hasAttribute('is-context-menu-open'));

      omnibox.openContextMenu();
      await microtasksFinished();
      assertTrue(omnibox.hasAttribute('is-context-menu-open'));

      const openStyle = window.getComputedStyle(entrypointButton);
      assertNotEquals(restingBackground, openStyle.backgroundColor);
      assertEquals('none', openStyle.boxShadow);

      // Transition to composebox and verify `#contextEntrypoint` also darkens.
      entrypointMenu.fire('add-tab-context', {
        id: 42,
        title: 'Example Tab',
        url: 'https://example.com',
        delayUpload: false,
      });
      await microtasksFinished();

      const composebox = unboundedApp.shadowRoot.querySelector(
          'omnibox-everywhere-composebox')!;
      assertTrue(!!composebox);
      composebox.inputState = createTestInputState({
        allowedInputTypes:
            [InputType.kBrowserTab, InputType.kLensImage, InputType.kLensFile],
      });
      await composebox.updateComplete;
      composebox.style.setProperty(
          '--color-searchbox-results-button-hover', 'rgb(200, 200, 200)');
      composebox.style.setProperty('--color-sys-on-surface', 'rgb(0, 0, 0)');
      const composeboxEntrypoint =
          composebox.shadowRoot
              .querySelector<ContextualEntrypointAndMenuElement>(
                  '#contextEntrypoint')!;
      assertTrue(!!composeboxEntrypoint);
      await composeboxEntrypoint.updateComplete;
      const composeboxButtonHost =
          composeboxEntrypoint.shadowRoot.querySelector(
              'cr-composebox-contextual-entrypoint-button')!;
      assertTrue(!!composeboxButtonHost);
      await composeboxButtonHost.updateComplete;
      const composeboxButton =
          composeboxButtonHost.shadowRoot.querySelector<HTMLElement>(
              '#entrypoint')!;
      assertTrue(!!composeboxButton);

      composeboxEntrypoint.fire('context-menu-entrypoint-click');
      await microtasksFinished();
      assertTrue(composebox.hasAttribute('is-context-menu-open'));
      const composeboxOpenStyle = window.getComputedStyle(composeboxButton);
      assertNotEquals(restingBackground, composeboxOpenStyle.backgroundColor);
      assertEquals('none', composeboxOpenStyle.boxShadow);
    } finally {
      loadTimeData.overrideValues({
        omniboxEverywhereUnboundedEnabled: false,
      });
    }
  });

  test(
      'opening unbounded screenshot menu notifies onLensSearchClicked in ' +
          'omnibox and composebox',
      async () => {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        loadTimeData.overrideValues({
          omniboxEverywhereUnboundedEnabled: true,
        });
        try {
          const unboundedApp = document.createElement('omnibox-everywhere-app');
          document.body.appendChild(unboundedApp);
          await microtasksFinished();

          const omnibox = unboundedApp.shadowRoot.querySelector(
              'omnibox-everywhere-omnibox')!;
          assertTrue(!!omnibox);
          const omniboxLensBtn = omnibox.shadowRoot.querySelector<HTMLElement>(
              '#lensSearchButton')!;
          assertTrue(!!omniboxLensBtn);

          // Native fallback when `setUnbounded()` returns false does not call
          // `onLensSearchClicked` (the browser's `ShowScreenshotMenu()` does).
          const omniboxMenu =
              omnibox.shadowRoot.querySelector<CrActionMenuElement>(
                  '#screenshotMenu')!;
          const origOmniboxSetUnbounded =
              omniboxMenu.setUnbounded.bind(omniboxMenu);
          omniboxMenu.setUnbounded = () => Promise.resolve(false);
          testEverywhereHandler.resetResolver('onLensSearchClicked');
          omniboxLensBtn.click();
          await testProxy.handler.whenCalled('showScreenshotMenu');
          assertEquals(
              0, testEverywhereHandler.getCallCount('onLensSearchClicked'));

          // Reset menu state and test unbounded WebUI open in omnibox.
          omniboxMenu.setUnbounded = origOmniboxSetUnbounded;
          omnibox.isScreenshotMenuOpen = false;
          await microtasksFinished();
          testEverywhereHandler.resetResolver('onLensSearchClicked');
          omniboxLensBtn.click();
          await testEverywhereHandler.whenCalled('onLensSearchClicked');
          assertEquals(
              1, testEverywhereHandler.getCallCount('onLensSearchClicked'));
          omniboxMenu.close();
          await microtasksFinished();

          // Transition to composebox and verify unbounded WebUI open calls
          // `onLensSearchClicked`.
          await unboundedApp.openComposebox();
          await microtasksFinished();
          const composebox = unboundedApp.shadowRoot.querySelector(
              'omnibox-everywhere-composebox')!;
          assertTrue(!!composebox);
          const composeboxLensBtn =
              composebox.shadowRoot.querySelector<HTMLElement>(
                  '#lensSearchButton')!;
          assertTrue(!!composeboxLensBtn);
          testEverywhereHandler.resetResolver('onLensSearchClicked');
          composeboxLensBtn.click();
          await testEverywhereHandler.whenCalled('onLensSearchClicked');
          assertEquals(
              1, testEverywhereHandler.getCallCount('onLensSearchClicked'));
        } finally {
          loadTimeData.overrideValues({
            omniboxEverywhereUnboundedEnabled: false,
          });
        }
      });

  test(
      'composebox uses shared context menu for unbounded and Views fallback',
      async () => {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        loadTimeData.overrideValues({
          omniboxEverywhereUnboundedEnabled: true,
        });
        try {
          const composebox =
              document.createElement('omnibox-everywhere-composebox');
          document.body.appendChild(composebox);
          await composebox.updateComplete;
          await microtasksFinished();
          // Set inputState after connectedCallback's initial getInputState()
          // resolves so the mock default empty state does not overwrite it.
          composebox.inputState = createTestInputState();
          await composebox.updateComplete;
          await microtasksFinished();

          const unboundedEntrypoint = composebox.shadowRoot.querySelector<
              HTMLElement>(
              'cr-composebox-contextual-entrypoint-and-menu#contextEntrypoint');
          assertTrue(!!unboundedEntrypoint);
          assertTrue((unboundedEntrypoint as unknown as {
                       unboundedMenuEnabled: boolean,
                     }).unboundedMenuEnabled);

          composebox.omniboxEverywhereUnboundedEnabled = false;
          await composebox.updateComplete;
          await microtasksFinished();

          const fallbackEntrypoint = composebox.shadowRoot.querySelector<
              HTMLElement>(
              'cr-composebox-contextual-entrypoint-button#contextEntrypoint');
          assertTrue(!!fallbackEntrypoint);
          fallbackEntrypoint.dispatchEvent(
              new CustomEvent('context-menu-entrypoint-click', {
                bubbles: true,
                composed: true,
                detail: {anchorRect: {x: 10, y: 20, width: 30, height: 40}},
              }));
          const rect =
              await testEverywhereHandler.whenCalled('showContextActionMenu');
          assertEquals(10, rect.x);
          assertEquals(20, rect.y);
        } finally {
          loadTimeData.overrideValues({
            omniboxEverywhereUnboundedEnabled: false,
          });
        }
      });

  test(
      'late getInputState does not overwrite pushed onInputStateChanged state',
      async () => {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        const resolver = new PromiseResolver<{state: InputState}>();
        testProxy.handler.resetResolver('getInputState');
        testProxy.handler.setResultFor('getInputState', resolver.promise);

        const omnibox = document.createElement('omnibox-everywhere-omnibox');
        document.body.appendChild(omnibox);
        await testProxy.handler.whenCalled('getInputState');

        const pushedState = createTestInputState({
          allowedInputTypes: [InputType.kBrowserTab],
          allowedTools: [ToolMode.kDeepSearch],
        });
        testProxy.page.onInputStateChanged(pushedState);
        await testProxy.page.$.flushForTesting();
        await microtasksFinished();

        const entrypointMenu =
            omnibox.shadowRoot
                .querySelector<ContextualEntrypointAndMenuElement>('#context')!;
        assertTrue(!!entrypointMenu);
        assertDeepEquals(
            [ToolMode.kDeepSearch], entrypointMenu.inputState?.allowedTools);

        // Resolve initial pull with a stale snapshot.
        resolver.resolve({
          state: createTestInputState({
            allowedInputTypes: [],
            allowedTools: [ToolMode.kImageGen],
          }),
        });
        await microtasksFinished();

        assertDeepEquals(
            [ToolMode.kDeepSearch], entrypointMenu.inputState?.allowedTools);
        omnibox.remove();
      });

  test(
      'stale getInputState from prior connection is ignored after reconnect',
      async () => {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        const firstResolver = new PromiseResolver<{state: InputState}>();
        const secondResolver = new PromiseResolver<{state: InputState}>();
        testProxy.handler.resetResolver('getInputState');
        testProxy.handler.setResultFor('getInputState', firstResolver.promise);

        const omnibox = document.createElement('omnibox-everywhere-omnibox');
        document.body.appendChild(omnibox);
        await testProxy.handler.whenCalled('getInputState');

        omnibox.remove();
        testProxy.handler.resetResolver('getInputState');
        testProxy.handler.setResultFor('getInputState', secondResolver.promise);
        document.body.appendChild(omnibox);
        await testProxy.handler.whenCalled('getInputState');

        firstResolver.resolve({
          state: createTestInputState({allowedTools: [ToolMode.kImageGen]}),
        });
        await microtasksFinished();
        const entrypointMenu =
            omnibox.shadowRoot
                .querySelector<ContextualEntrypointAndMenuElement>('#context')!;
        assertTrue(!!entrypointMenu);
        assertEquals(null, entrypointMenu.inputState);

        secondResolver.resolve({
          state: createTestInputState({allowedTools: [ToolMode.kDeepSearch]}),
        });
        await microtasksFinished();
        assertDeepEquals(
            [ToolMode.kDeepSearch], entrypointMenu.inputState?.allowedTools);
        omnibox.remove();
      });
});
