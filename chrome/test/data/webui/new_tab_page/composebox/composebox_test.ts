// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {NtpComposeboxElement} from 'chrome://new-tab-page/lazy_load.js';
import {AimButtonMode, SubmitButtonIconType} from 'chrome://new-tab-page/lazy_load.js';
import {$$, InputSource, QueryActionOverride, SearchboxTutorial, VoiceAction} from 'chrome://new-tab-page/new_tab_page.js';
import {GlifAnimationState} from 'chrome://resources/cr_components/composebox/common.js';
import type {ComposeboxAimButtonElement} from 'chrome://resources/cr_components/composebox/composebox_aim_button.js';
import {InputType, ModelMode, ToolMode} from 'chrome://resources/cr_components/composebox/composebox_query.mojom-webui.js';
import type {ComposeboxToolChipElement} from 'chrome://resources/cr_components/composebox/composebox_tool_chip.js';
import type {ContextualEntrypointAndMenuElement} from 'chrome://resources/cr_components/composebox/contextual_entrypoint_and_menu.js';
import type {ComposeboxFileCarouselElement} from 'chrome://resources/cr_components/composebox/file_carousel.js';
import {WindowProxy as CrWindowProxy} from 'chrome://resources/cr_components/composebox/window_proxy.js';
import type {SearchAnimatedGlowElement} from 'chrome://resources/cr_components/search/animated_glow.js';
import {GlowMode} from 'chrome://resources/cr_components/search/constants.js';
import type {CrIconElement} from 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {SuggestInventory} from 'chrome://resources/mojo/components/omnibox/browser/fusebox_action.mojom-webui.js';
import type {SelectedFileInfo} from 'chrome://resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import {assertDeepEquals, assertEquals, assertFalse, assertNear, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {createAutocompleteResult, createSearchMatch, MockInputState} from 'chrome://webui-test/cr_components/searchbox/searchbox_test_utils.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';
import {eventToPromise, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {assertCenterAligned, createFuseboxAction, getCenter, getTextCenter, LAYOUT_TOLERANCE_PX} from '../test_support.js';

import {ADD_FILE_CONTEXT_FN, createComposeboxElement, createComposeboxFile, getSubmitContainer, getSubmitIcon, setupComposeboxTest} from './test_support.js';

suite('NewTabPageComposeboxTest', () => {
  const testProxy = setupComposeboxTest();

  test(
      'sets darkThemeColorsEnabled as false on search-animated-glow',
      async () => {
        createComposeboxElement(testProxy);
        await microtasksFinished();

        const animatedGlow = testProxy.element.shadowRoot
                                 .querySelector<SearchAnimatedGlowElement>(
                                     'search-animated-glow');
        assertTrue(!!animatedGlow);
        assertFalse(animatedGlow.darkThemeColorsEnabled);
      });

  test(
      'updates search-animated-glow glowMode and caret animation based on willFulfillInAim',
      async () => {
        createComposeboxElement(testProxy);
        await microtasksFinished();

        const animatedGlow = testProxy.element.shadowRoot
                                 .querySelector<SearchAnimatedGlowElement>(
                                     'search-animated-glow');
        const composeboxInput = testProxy.element.getInputElement();
        assertTrue(!!animatedGlow);
        assertTrue(testProxy.element.willFulfillInAim);
        assertTrue(testProxy.element.hasAttribute('will-fulfill-in-aim'));
        assertEquals(GlowMode.OUTER_GLOW, animatedGlow.glowMode);
        assertFalse(composeboxInput.disableCaretColorAnimation);

        testProxy.element.willFulfillInAim = false;
        await microtasksFinished();

        assertFalse(testProxy.element.hasAttribute('will-fulfill-in-aim'));
        assertEquals(GlowMode.NONE, animatedGlow.glowMode);
        assertTrue(composeboxInput.disableCaretColorAnimation);
      });

  test(
      'updates input placeholder to Ask Google when willFulfillInAim is false',
      async () => {
        loadTimeData.overrideValues({dynamicAimFulfillmentEnabled: true});
        try {
          testProxy.searchboxHandler.setPromiseResolveFor('getInputState', {
            state: new MockInputState({
              toolConfigs: [],
              toolsSectionConfig: {header: ''},
              modelSectionConfig: {header: ''},
              hintText: 'Ask anything',
              willFulfillInAim: false,
            }),
          });
          createComposeboxElement(testProxy);
          await microtasksFinished();

          const srpHint =
              loadTimeData.getString('searchboxSrpComposePlaceholder');
          assertTrue(srpHint.length > 0);
          assertNotEquals(srpHint, 'Ask anything');

          const input =
              testProxy.element.getInputElement()
                  .shadowRoot.querySelector<HTMLTextAreaElement>('#input')!;
          assertEquals(srpHint, input.placeholder);

          testProxy.element.willFulfillInAim = true;
          await microtasksFinished();
          assertEquals('Ask anything', input.placeholder);

          testProxy.element.willFulfillInAim = false;
          await microtasksFinished();
          assertEquals(srpHint, input.placeholder);
        } finally {
          loadTimeData.overrideValues({dynamicAimFulfillmentEnabled: false});
        }
      });

  test(
      'updates input icon based on willFulfillInAim when plus button is not ' +
          'in the input row',
      async () => {
        const originalDynamicAim =
            loadTimeData.getBoolean('dynamicAimFulfillmentEnabled');
        try {
          loadTimeData.overrideValues({
            dynamicAimFulfillmentEnabled: true,
          });
          testProxy.searchboxHandler.setPromiseResolveFor('getInputState', {
            state: new MockInputState({
              toolConfigs: [],
              toolsSectionConfig: {header: ''},
              modelSectionConfig: {header: ''},
              willFulfillInAim: false,
            }),
          });
          createComposeboxElement(testProxy, {
            searchboxNextEnabled: true,
            tabFaviconChipsToCoinsEnabled: true,
          });
          testProxy.element.searchboxLayoutMode = 'Compact';
          await microtasksFinished();

          const getIconContainer = () => {
            return testProxy.element.getInputElement()
                .shadowRoot.querySelector<HTMLElement>('#iconContainer')!;
          };
          const getAimIcon = () => {
            return testProxy.element.getInputElement()
                .shadowRoot.querySelector<HTMLElement>('#aimIcon')!;
          };

          // Without attached tabs the `+` button sits in the input row, so the
          // leading icon container stays hidden.
          assertEquals(
              'none', window.getComputedStyle(getIconContainer()).display);

          // Attaching a tab moves the `+` button out of the input row and shows
          // the leading icon container with the search loupe in SRP mode.
          testProxy.element.addFileContextForTesting(createComposeboxFile(1, {
            type: 'tab',
            inputType: InputType.kBrowserTab,
            tabId: 1,
            url: 'https://example.com',
          }));
          await microtasksFinished();

          assertEquals(
              'flex', window.getComputedStyle(getIconContainer()).display);
          assertFalse(testProxy.element.hasAttribute('will-fulfill-in-aim'));
          const compactSrpStyle = window.getComputedStyle(getAimIcon());
          assertEquals(
              'none', compactSrpStyle.getPropertyValue('background-image'));
          assertTrue(compactSrpStyle.getPropertyValue('-webkit-mask-image')
                         .includes('search_cr23'));

          // Switching to AI Mode restores the search spark icon.
          testProxy.element.willFulfillInAim = true;
          await microtasksFinished();
          assertTrue(testProxy.element.hasAttribute('will-fulfill-in-aim'));
          assertTrue(window.getComputedStyle(getAimIcon())
                         .getPropertyValue('-webkit-mask-image')
                         .includes('search_spark'));

          // In tall layout mode the `+` button sits outside the input row, so
          // the leading icon container is shown immediately with the search
          // loupe in SRP mode.
          testProxy.element.searchboxLayoutMode = 'TallBottomContext';
          testProxy.element.willFulfillInAim = false;
          await microtasksFinished();
          assertEquals(
              'flex', window.getComputedStyle(getIconContainer()).display);
          assertFalse(testProxy.element.hasAttribute('will-fulfill-in-aim'));
          assertTrue(window.getComputedStyle(getAimIcon())
                         .getPropertyValue('-webkit-mask-image')
                         .includes('search_cr23'));

          testProxy.element.willFulfillInAim = true;
          await microtasksFinished();
          assertTrue(window.getComputedStyle(getAimIcon())
                         .getPropertyValue('-webkit-mask-image')
                         .includes('search_spark'));
        } finally {
          loadTimeData.overrideValues({
            dynamicAimFulfillmentEnabled: originalDynamicAim,
          });
        }
      });

  test('ntp composebox uses configured forward submit icon', async () => {
    createComposeboxElement(testProxy, {
      searchboxNextEnabled: true,
      submitButtonIconType: SubmitButtonIconType.FORWARD,
    });
    testProxy.element.searchboxLayoutMode = 'Compact';
    await microtasksFinished();

    const input = testProxy.element.getInputElement()
                      .shadowRoot.querySelector<HTMLTextAreaElement>('#input')!;
    input.value = 'test';
    input.dispatchEvent(new Event('input'));
    await microtasksFinished();

    const submitIcon = getSubmitIcon(testProxy);
    assertTrue(submitIcon.classList.contains('icon-arrow-forward'));
    assertFalse(submitIcon.classList.contains('icon-arrow-upward'));
  });

  test('composebox defaults to forward submit icon', async () => {
    createComposeboxElement(testProxy, {
      searchboxNextEnabled: true,
    });
    testProxy.element.searchboxLayoutMode = 'Compact';
    await microtasksFinished();

    const input = testProxy.element.getInputElement()
                      .shadowRoot.querySelector<HTMLTextAreaElement>('#input')!;
    input.value = 'test';
    input.dispatchEvent(new Event('input'));
    await microtasksFinished();

    const submitIcon = getSubmitIcon(testProxy);
    assertTrue(submitIcon.classList.contains('icon-arrow-upward'));
  });


  test(
      'submit disabled when tool is Deep Search (default entrypoint)',
      async () => {
        createComposeboxElement(testProxy, {
          searchboxNextEnabled: true,
        });
        await microtasksFinished();

        // In modern layout, empty input submit button is omitted from DOM.
        assertFalse(!!testProxy.element.shadowRoot.querySelector(
            'cr-composebox-submit'));

        // Change tool to Deep Search
        const inputState = new MockInputState({
          activeTool: ToolMode.kDeepSearch,
        });
        testProxy.searchboxCallbackRouterRemote.onInputStateChanged(inputState);
        await testProxy.searchboxCallbackRouterRemote.$.flushForTesting();
        await microtasksFinished();

        // Assert button is still not in DOM.
        assertFalse(!!testProxy.element.shadowRoot.querySelector(
            'cr-composebox-submit'));
      });

  test(
      'clear functionality', async () => {
        createComposeboxElement(testProxy, {
          searchboxNextEnabled: true,
        });
        testProxy.searchboxHandler.setPromiseResolveFor(
            ADD_FILE_CONTEXT_FN, {low: BigInt(1), high: BigInt(2)});
        await microtasksFinished();

        // Assert submit button is omitted from DOM.
        assertFalse(!!testProxy.element.shadowRoot.querySelector(
            'cr-composebox-submit'));

        // Add input and files.
        const input =
            testProxy.element.getInputElement()
                .shadowRoot.querySelector<HTMLTextAreaElement>('#input')!;
        input.value = 'test';
        input.dispatchEvent(new Event('input'));
        const dataTransfer = new DataTransfer();
        dataTransfer.items.add(
            new File(['foo1'], 'foo1.pdf', {type: 'application/pdf'}));
        const fileInput = testProxy.element.$.fileInputs.shadowRoot
                              .querySelector<HTMLInputElement>('#fileInput')!;
        fileInput.files = dataTransfer.files;
        fileInput.dispatchEvent(new Event('change'));

        await testProxy.searchboxHandler.whenCalled(ADD_FILE_CONTEXT_FN);
        await microtasksFinished();

        assertEquals(
            testProxy.element.shadowRoot
                .querySelector<ComposeboxFileCarouselElement>(
                    '#carousel')!.files.length,
            1);

        // Clear input.
        $$<HTMLElement>(
            testProxy.element.getInputElement(), '#cancelIcon')!.click();
        await microtasksFinished();
        assertEquals(testProxy.searchboxHandler.getCallCount('clearFiles'), 1);

        // Assert button is omitted from DOM after clear.
        assertFalse(!!testProxy.element.shadowRoot.querySelector(
            'cr-composebox-submit'));
        assertFalse(!!$$<HTMLElement>(testProxy.element, '#carousel'));
      });

  test(
      'clear functionality preserves restored tabs when context management ' +
          'enabled',
      async () => {
        loadTimeData.overrideValues({
          'clearAllInputsWhenSubmittingQuery': true,
          'contextManagementInComposeboxEnabled': true,
        });
        createComposeboxElement(testProxy, {
          searchboxNextEnabled: true,
        });
        await microtasksFinished();

        testProxy.searchboxCallbackRouterRemote.setAimThreadRestoredTabs([{
          tabId: 10,
          title: 'Restored Tab',
          url: 'https://example.com/restored',
          showInCurrentTabChip: false,
          showInPreviousTabChip: false,
          lastActive: {internalValue: 0n},
          isLoading: false,
          recentTab: false,
        }]);
        await testProxy.searchboxCallbackRouterRemote.$.flushForTesting();
        await microtasksFinished();
        assertEquals(testProxy.element.aimThreadRestoredTabs.length, 1);

        const input =
            testProxy.element.getInputElement()
                .shadowRoot.querySelector<HTMLTextAreaElement>('#input')!;
        input.value = 'draft query';
        input.dispatchEvent(new Event('input'));
        await microtasksFinished();

        $$<HTMLElement>(
            testProxy.element.getInputElement(), '#cancelIcon')!.click();
        await microtasksFinished();

        assertEquals(testProxy.searchboxHandler.getCallCount('clearFiles'), 1);
        assertEquals(testProxy.searchboxHandler.getArgs('clearFiles')[0], true);
        assertEquals(testProxy.element.aimThreadRestoredTabs.length, 1);
        assertEquals(testProxy.element.aimThreadRestoredTabs[0]!.tabId, 10);
      });

  test(
      'clear functionality resets restored tabs when context management ' +
          'disabled or source is Omnibox',
      async () => {
        loadTimeData.overrideValues({
          'clearAllInputsWhenSubmittingQuery': false,
          'contextManagementInComposeboxEnabled': false,
        });
        createComposeboxElement(testProxy, {
          searchboxNextEnabled: true,
        });
        await microtasksFinished();

        const restoredTab = {
          tabId: 10,
          title: 'Restored Tab',
          url: 'https://example.com/restored',
          showInCurrentTabChip: false,
          showInPreviousTabChip: false,
          lastActive: {internalValue: 0n},
          isLoading: false,
          recentTab: false,
        };
        testProxy.searchboxCallbackRouterRemote.setAimThreadRestoredTabs(
            [restoredTab]);
        await testProxy.searchboxCallbackRouterRemote.$.flushForTesting();
        await microtasksFinished();
        assertEquals(testProxy.element.aimThreadRestoredTabs.length, 1);

        const input =
            testProxy.element.getInputElement()
                .shadowRoot.querySelector<HTMLTextAreaElement>('#input')!;
        input.value = 'draft query';
        input.dispatchEvent(new Event('input'));
        await microtasksFinished();

        $$<HTMLElement>(
            testProxy.element.getInputElement(), '#cancelIcon')!.click();
        await microtasksFinished();
        assertEquals(testProxy.element.aimThreadRestoredTabs.length, 0);

        // Even with context management enabled, Omnibox source resets restored
        // tabs on cancel.
        testProxy.element.contextManagementInComposeboxEnabled = true;
        testProxy.element.composeboxSource = 'Omnibox';
        testProxy.searchboxCallbackRouterRemote.setAimThreadRestoredTabs(
            [restoredTab]);
        await testProxy.searchboxCallbackRouterRemote.$.flushForTesting();
        await microtasksFinished();
        assertEquals(testProxy.element.aimThreadRestoredTabs.length, 1);

        input.value = 'draft query 2';
        input.dispatchEvent(new Event('input'));
        await microtasksFinished();

        $$<HTMLElement>(
            testProxy.element.getInputElement(), '#cancelIcon')!.click();
        await microtasksFinished();
        assertEquals(testProxy.element.aimThreadRestoredTabs.length, 0);
      });

  test(
      'suggestion activity link triggers navigation', async () => {
        createComposeboxElement(testProxy);
        await microtasksFinished();

        const matches = [createSearchMatch()];
        testProxy.searchboxCallbackRouterRemote.autocompleteResultChanged(
            createAutocompleteResult({
              queryId: testProxy.element.activeQueryId,
              matches,
              showAimActivityLink: true,
            }));
        await testProxy.searchboxCallbackRouterRemote.$.flushForTesting();
        await microtasksFinished();
        await testProxy.element.updateComplete;

        const suggestionActivity =
            testProxy.element.shadowRoot.querySelector('#suggestionActivity');
        assertTrue(!!suggestionActivity);
        assertEquals(
            suggestionActivity,
            testProxy.element.$.composebox.lastElementChild);
        const localizedLink =
            suggestionActivity.querySelector('localized-link');
        assertTrue(!!localizedLink);
        const enterEvent = new KeyboardEvent('keydown', {
          key: 'Enter',
          bubbles: true,
          cancelable: true,
          composed: true,
        });
        localizedLink.dispatchEvent(enterEvent);
        assertFalse(enterEvent.defaultPrevented);

        const testUrl = 'about:blank?activity';
        const anchor = document.createElement('a');
        anchor.href = testUrl;

        let preventDefaultCalled = false;
        const linkClickedEvent = new CustomEvent('link-clicked', {
          detail: {
            event: {
              preventDefault: () => {
                preventDefaultCalled = true;
              },
              currentTarget: anchor,
            },
          },
        });
        localizedLink.dispatchEvent(linkClickedEvent);

        const url = await testProxy.handler.whenCalled('navigateUrl');
        assertEquals(testUrl, url);
        assertTrue(preventDefaultCalled);
      });

  test(
      'suggestion activity link hidden when suggestions are non canned',
      async () => {
        createComposeboxElement(testProxy);
        await microtasksFinished();

        const matches = [createSearchMatch()];
        testProxy.searchboxCallbackRouterRemote.autocompleteResultChanged(
            createAutocompleteResult({
              queryId: testProxy.element.activeQueryId,
              matches,
              showAimActivityLink: false,
            }));
        await testProxy.searchboxCallbackRouterRemote.$.flushForTesting();
        await microtasksFinished();
        await testProxy.element.updateComplete;

        const suggestionActivity =
            testProxy.element.shadowRoot.querySelector('#suggestionActivity');
        assertFalse(!!suggestionActivity);
      });


  test(
      'cr-composebox-submit is not rendered when searchboxNextEnabled is true',
      async () => {
        createComposeboxElement(testProxy, {
          searchboxNextEnabled: true,
        });
        await microtasksFinished();

        const composeboxSubmit =
            testProxy.element.shadowRoot.querySelector('cr-composebox-submit');

        assertFalse(!!composeboxSubmit);
      });

  test(
      'cr-composebox-submit is rendered when searchboxLayoutMode is Compact',
      async () => {
        createComposeboxElement(testProxy, {
          searchboxNextEnabled: true,
        });
        testProxy.element.searchboxLayoutMode = 'Compact';
        const input =
            testProxy.element.getInputElement()
                .shadowRoot.querySelector<HTMLTextAreaElement>('#input')!;
        input.value = 'test';
        input.dispatchEvent(new Event('input'));
        await microtasksFinished();

        const composeboxSubmit =
            testProxy.element.shadowRoot.querySelector('cr-composebox-submit');

        assertTrue(!!composeboxSubmit);
      });

  test(
      'cr-composebox-submit is not rendered when there is no input text',
      async () => {
        createComposeboxElement(testProxy, {
          searchboxNextEnabled: true,
        });
        testProxy.element.searchboxLayoutMode = 'Compact';
        const input =
            testProxy.element.getInputElement()
                .shadowRoot.querySelector<HTMLTextAreaElement>('#input')!;
        input.value = '';
        input.dispatchEvent(new Event('input'));
        await microtasksFinished();

        const composeboxSubmit =
            testProxy.element.shadowRoot.querySelector('cr-composebox-submit');

        assertFalse(!!composeboxSubmit);
      });

  test('submit button click leads to handler called', async () => {
    createComposeboxElement(testProxy, {
      searchboxNextEnabled: true,
    });
    testProxy.element.searchboxLayoutMode = 'Compact';
    await microtasksFinished();
    // Assert.
    assertEquals(
        testProxy.searchboxHandler.getCallCount('openAutocompleteMatch'), 0);

    // Arrange.
    const input = testProxy.element.getInputElement()
                      .shadowRoot.querySelector<HTMLTextAreaElement>('#input')!;
    input.value = 'test';
    input.dispatchEvent(new Event('input'));
    const matches = [createSearchMatch({allowedToBeDefaultMatch: true})];
    testProxy.searchboxCallbackRouterRemote.autocompleteResultChanged(
        createAutocompleteResult({
          queryId: testProxy.element.activeQueryId,
          input: 'test',
          matches,
        }));
    await testProxy.searchboxCallbackRouterRemote.$.flushForTesting();
    await microtasksFinished();
    getSubmitContainer(testProxy).click();
    await microtasksFinished();

    // Assert call occurs.
    assertEquals(
        testProxy.searchboxHandler.getCallCount('openAutocompleteMatch'), 1);
  });

  test('keydown submit only works for enter', async () => {
    createComposeboxElement(testProxy, {
      searchboxNextEnabled: true,
    });
    testProxy.element.searchboxLayoutMode = 'Compact';
    await microtasksFinished();
    // Assert.
    assertEquals(
        testProxy.searchboxHandler.getCallCount('openAutocompleteMatch'), 0);

    // Arrange.
    const input = testProxy.element.getInputElement()
                      .shadowRoot.querySelector<HTMLTextAreaElement>('#input')!;
    input.value = 'test';
    input.dispatchEvent(new Event('input'));
    const matches = [createSearchMatch({allowedToBeDefaultMatch: true})];
    testProxy.searchboxCallbackRouterRemote.autocompleteResultChanged(
        createAutocompleteResult({
          queryId: testProxy.element.activeQueryId,
          input: 'test',
          matches: matches,
        }));
    await testProxy.searchboxCallbackRouterRemote.$.flushForTesting();
    await microtasksFinished();
    const shiftEnterEvent = new KeyboardEvent('keydown', {
      key: 'Enter',
      shiftKey: true,
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    input.dispatchEvent(shiftEnterEvent);
    await microtasksFinished();

    // Assert.
    assertEquals(
        testProxy.searchboxHandler.getCallCount('openAutocompleteMatch'), 0);

    const enterEvent = new KeyboardEvent('keydown', {
      key: 'Enter',
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    input.dispatchEvent(enterEvent);
    await microtasksFinished();

    // Assert call occurs.
    assertEquals(
        testProxy.searchboxHandler.getCallCount('openAutocompleteMatch'), 1);
  });

  test('Realbox keepMenuOpenOnTabSelect reads from loadTimeData', () => {
    loadTimeData.overrideValues({
      keepMenuOpenOnTabSelectForRealbox: false,
    });
    createComposeboxElement(testProxy);
    assertFalse(testProxy.element.keepMenuOpenOnTabSelect);

    loadTimeData.overrideValues({
      keepMenuOpenOnTabSelectForRealbox: true,
    });
    assertTrue(testProxy.element.keepMenuOpenOnTabSelect);
  });

  test('Realbox keepMenuOpenForMultiSelection gating behavior', async () => {
    createComposeboxElement(testProxy);

    let openMenuCalled = false;
    testProxy.element.getContextEntrypointElement = () => {
      return {
        openMenuForMultiSelection: () => {
          openMenuCalled = true;
        },
      } as ContextualEntrypointAndMenuElement;
    };

    // Case 1: `contextManagementEnabled`= true,
    // `keepMenuOpenOnTabSelectForRealbox` = false -> returns early
    // and does not keep menu open.
    testProxy.element.contextManagementInComposeboxEnabled = true;
    loadTimeData.overrideValues({
      keepMenuOpenOnTabSelectForRealbox: false,
    });
    openMenuCalled = false;
    await testProxy.element.keepMenuOpenForMultiSelection();
    assertFalse(openMenuCalled);

    // Case 2: `contextManagementEnabled = true`,
    // `keepMenuOpenOnTabSelectForRealbox = true` -> keeps menu open
    loadTimeData.overrideValues({
      keepMenuOpenOnTabSelectForRealbox: true,
    });
    openMenuCalled = false;
    await testProxy.element.keepMenuOpenForMultiSelection();
    assertTrue(openMenuCalled);

    // Case 3: `contextManagementEnabled = false` (!`contextMenu`) ->
    // keeps menu open regardless of `keepOpen` flag
    testProxy.element.contextManagementInComposeboxEnabled = false;
    loadTimeData.overrideValues({
      keepMenuOpenOnTabSelectForRealbox: false,
    });
    openMenuCalled = false;
    await testProxy.element.keepMenuOpenForMultiSelection();
    assertTrue(openMenuCalled);
  });

  test(
      'tool chip uses Clank layout for ImageGen and Canvas on Android',
      async () => {
        createComposeboxElement(testProxy, {
          searchboxNextEnabled: true,
        });
        testProxy.element.searchboxLayoutMode = 'Compact';
        testProxy.element.inToolMode = true;

        try {
          // Guard off: ImageGen renders the legacy layout.
          loadTimeData.overrideValues({
            isAndroid: false,
            useSearchboxConfigIconIds: false,
          });
          testProxy.searchboxCallbackRouterRemote.onInputStateChanged(
              new MockInputState({activeTool: ToolMode.kImageGen}));
          await testProxy.searchboxCallbackRouterRemote.$.flushForTesting();
          await microtasksFinished();

          let chip = testProxy.element.shadowRoot
                         .querySelector<ComposeboxToolChipElement>(
                             '#contextMenuContainer cr-composebox-tool-chip');
          assertTrue(
              !!chip!.shadowRoot.querySelector('#leftCloseIcon'),
              'ImageGen should render the legacy layout when isAndroid is' +
                  ' false');
          assertEquals(
              'composebox:nanoBanana-custom',
              chip!.shadowRoot.querySelector<CrIconElement>('.tool-icon')!.icon,
              'ImageGen should keep the legacy banana icon when isAndroid is' +
                  ' false');

          // Guard on: ImageGen and Canvas render the Clank layout.
          loadTimeData.overrideValues({isAndroid: true});
          testProxy.searchboxCallbackRouterRemote.onInputStateChanged(
              new MockInputState({activeTool: ToolMode.kImageGen}));
          await testProxy.searchboxCallbackRouterRemote.$.flushForTesting();
          await microtasksFinished();

          chip = testProxy.element.shadowRoot
                     .querySelector<ComposeboxToolChipElement>(
                         '#contextMenuContainer cr-composebox-tool-chip');
          assertTrue(
              !!chip!.shadowRoot.querySelector('.chip-close-icon'),
              'ImageGen should render the Clank close icon when isAndroid is' +
                  ' true');
          assertEquals(
              'composebox:nanoBanana-clank',
              chip!.shadowRoot
                  .querySelector<CrIconElement>('.chip-leading-icon')!.icon,
              'ImageGen should use the Clank banana icon when isAndroid is' +
                  ' true');

          testProxy.searchboxCallbackRouterRemote.onInputStateChanged(
              new MockInputState({activeTool: ToolMode.kCanvas}));
          await testProxy.searchboxCallbackRouterRemote.$.flushForTesting();
          await microtasksFinished();

          chip = testProxy.element.shadowRoot
                     .querySelector<ComposeboxToolChipElement>(
                         '#contextMenuContainer cr-composebox-tool-chip');
          assertTrue(
              !!chip!.shadowRoot.querySelector('.chip-close-icon'),
              'Canvas should render the Clank close icon when isAndroid is' +
                  ' true');
        } finally {
          loadTimeData.overrideValues({
            isAndroid: false,
            useSearchboxConfigIconIds: true,
          });
        }
      });

  // Required to test how the voice chips are integrated into NTP html
  // (event listeners, id's, classes, etc.):
  suite('voice search', () => {
    setup(async () => {
      const crWindowProxy = TestMock.fromClass(CrWindowProxy);
      crWindowProxy.setResultFor('hasWebkitSpeechRecognition', true);
      crWindowProxy.setResultMapperFor('createSpeechRecognition', () => {
        const mock = new EventTarget() as unknown as
            ReturnType<typeof CrWindowProxy.prototype.createSpeechRecognition>;
        mock.abort = () => {};
        mock.start = () => {};
        mock.stop = () => {};
        return mock;
      });
      crWindowProxy.setResultMapperFor(
          'matchMedia', (query: string) => window.matchMedia(query));
      CrWindowProxy.setInstance(crWindowProxy);

      testProxy.searchboxHandler.setPromiseResolveFor('getPageClassification', {
        metricSource: 'NTP_COMPOSEBOX',
      });

      createComposeboxElement(testProxy);
      testProxy.element.showVoiceSearch = true;
      await testProxy.element.updateComplete;
    });

    test('fires voice-search-action ACTIVATE once on voice start', async () => {
      const voiceActions: VoiceAction[] = [];
      testProxy.element.addEventListener('voice-search-action', (e: Event) => {
        voiceActions.push(
            (e as CustomEvent<{value: VoiceAction}>).detail.value);
      });

      await enterVoiceSearchMode();
      // Clicking again while already in voice search mode should not re-fire.
      testProxy.element.onVoiceSearchButtonClick();
      await microtasksFinished();

      assertDeepEquals([VoiceAction.ACTIVATE], voiceActions);
    });

    test(
        'background is opaque when energy effect is enabled during voice search',
        async () => {
          // Enter voice search mode with static energy effect enabled.
          testProxy.element.energyEffectEnabled = true;
          testProxy.element.energyEffectAnimationEnabled = false;
          testProxy.element.isListening = true;
          testProxy.element.inVoiceSearchMode = true;
          await testProxy.element.updateComplete;

          const animatedGlow = testProxy.element.shadowRoot
                                   .querySelector<SearchAnimatedGlowElement>(
                                       'search-animated-glow');
          assertTrue(!!animatedGlow);
          await animatedGlow.updateComplete;

          // Verify that search-animated-glow preserves 'display: contents' and
          // isn't forced to 'display: block' / 'position: absolute'
          const computedStyle = window.getComputedStyle(animatedGlow);
          assertEquals(
              'contents', computedStyle.display,
              'search-animated-glow should be display: contents during voice search to preserve layout');
          assertNotEquals(
              'absolute', computedStyle.position,
              'search-animated-glow should not be absolute during voice search');
        });

    test(
        'voice search button tab order precedes cancel button' +
            ' and context entrypoint',
        () => {
          const composeboxInput =
              testProxy.element.shadowRoot.querySelector('cr-composebox-input');
          assertTrue(!!composeboxInput);

          const voiceSearchButton =
              testProxy.element.shadowRoot.querySelector('#voiceSearchButton');
          assertTrue(!!voiceSearchButton);
          assertEquals(
              'action-buttons', voiceSearchButton.getAttribute('slot'));

          const input = composeboxInput.shadowRoot.querySelector('#input');
          assertTrue(!!input);

          const actionButtonsSlot = composeboxInput.shadowRoot.querySelector(
              'slot[name="action-buttons"]');
          assertTrue(!!actionButtonsSlot);

          const cancelContainer =
              composeboxInput.shadowRoot.querySelector('#cancelContainer');
          assertTrue(!!cancelContainer);

          const contextEntrypoint =
              testProxy.element.shadowRoot.querySelector('#contextEntrypoint');
          assertTrue(!!contextEntrypoint);

          // Assert accessibility tabbing order:
          // Verify #input comes BEFORE actionButtonsSlot (Voice Search)
          assertTrue(
              (input.compareDocumentPosition(actionButtonsSlot) &
               Node.DOCUMENT_POSITION_FOLLOWING) !== 0);

          // Verify actionButtonsSlot (Voice Search) comes
          // BEFORE cancelContainer (Clear "X")
          assertTrue(
              (actionButtonsSlot.compareDocumentPosition(cancelContainer) &
               Node.DOCUMENT_POSITION_FOLLOWING) !== 0);

          // Verify composeboxInput (Voice Search + Clear)
          // comes BEFORE contextEntrypoint (+)
          assertTrue(
              (composeboxInput.compareDocumentPosition(contextEntrypoint) &
               Node.DOCUMENT_POSITION_FOLLOWING) !== 0);
        });


    async function enterVoiceSearchMode() {
      const voiceSearchButton =
          testProxy.element.shadowRoot.querySelector<HTMLElement>(
              '#voiceSearchButton');
      assertTrue(!!voiceSearchButton);
      voiceSearchButton.click();
      await microtasksFinished();
      await testProxy.element.updateComplete;
    }

    async function submitVoiceSearch() {
      const voiceSearch = testProxy.element.shadowRoot.querySelector(
          'cr-composebox-voice-search');
      assertTrue(!!voiceSearch);

      const mockVoiceSearch = voiceSearch as unknown as {
        finalResult_: string,
        transcript_: string,
      };
      mockVoiceSearch.finalResult_ = 'test query';
      mockVoiceSearch.transcript_ = 'test query';
      voiceSearch.requestUpdate();
      await voiceSearch.updateComplete;

      const submitButton =
          voiceSearch.shadowRoot.querySelector('cr-composebox-submit');
      assertTrue(!!submitButton);
      await submitButton.updateComplete;

      const submitContainer = submitButton.$.submitContainer;
      submitContainer.click();

      await microtasksFinished();
      await testProxy.element.updateComplete;
      await testProxy.searchboxHandler.whenCalled('submitQuery');
    }

    test(
        'voice error scrim is absolute when not hidden; display none otherwise',
        async () => {
          // When no error: errorScrim should be absent:
          let errorScrim =
              testProxy.element.shadowRoot.querySelector('#errorScrim');
          assertFalse(!!errorScrim);

          // When error: errorScrim is shown, must be position absolute:
          testProxy.element.inVoiceSearchMode = true;
          testProxy.element.errorMessage = 'Network error';
          await testProxy.element.updateComplete;

          errorScrim =
              testProxy.element.shadowRoot.querySelector('#errorScrim');
          assertTrue(!!errorScrim);
          assertEquals(
              'absolute', window.getComputedStyle(errorScrim).position);

          // When dismissed (hidden again):
          const shadowRoot = errorScrim.shadowRoot;
          assertTrue(!!shadowRoot);
          if (!shadowRoot) {
            return;
          }
          const dismissErrorButton =
              shadowRoot.querySelector<HTMLElement>('#dismissErrorButton');
          assertTrue(!!dismissErrorButton);
          dismissErrorButton.click();
          await microtasksFinished();
          await testProxy.element.updateComplete;

          errorScrim =
              testProxy.element.shadowRoot.querySelector('#errorScrim');
          // Equivalent to checking 'display none':
          assertFalse(!!errorScrim);
        });

    test('toolchip and image added, then removed in voice search', async () => {
      // Add tool chip:
      testProxy.element.contextMenuEnabled = true;
      testProxy.element.inToolMode = true;
      testProxy.element.voiceSearchCoherenceEnabled = true;

      // Add image:
      const thumbnailUrl = 'data:image/png;base64,sometestdata';
      const testToken = '12345678901234567890123456789012';
      testProxy.searchboxCallbackRouterRemote.addFileContext(testToken, {
        fileName: 'test.png',
        mimeType: 'image/png',
        imageDataUrl: thumbnailUrl,
        isDeletable: true,
        selectionTime: new Date(),
      } as SelectedFileInfo);
      await testProxy.searchboxCallbackRouterRemote.$.flushForTesting();
      await microtasksFinished();
      await testProxy.element.updateComplete;

      // Enter voice search mode:
      await enterVoiceSearchMode();

      // Ensure carousel and toolchip are visible in voice search:
      const animatedGlow =
          testProxy.element.shadowRoot.querySelector('search-animated-glow');
      assertTrue(!!animatedGlow);
      const voiceCarouselContainer =
          animatedGlow.querySelector('#voiceCarouselContainer');
      assertTrue(!!voiceCarouselContainer);
      const voiceCarousel =
          voiceCarouselContainer.querySelector('#voiceSearchCarousel');
      assertTrue(!!voiceCarousel);
      const voiceToolChip =
          animatedGlow.querySelector('#voiceToolChipsContainer');
      assertTrue(!!voiceToolChip);

      // Verify CSS order
      assertFalse(voiceCarousel.classList.contains('top'));
      assertEquals('2', window.getComputedStyle(voiceCarouselContainer).order);
      assertEquals('3', window.getComputedStyle(voiceToolChip).order);
      const recordingWave =
          animatedGlow.shadowRoot.querySelector('#recordingWave');
      assertTrue(!!recordingWave);
      assertEquals('1', window.getComputedStyle(recordingWave).order);

      // Remove image:
      const shadowRoot = voiceCarousel.shadowRoot;
      assertTrue(!!shadowRoot);
      if (!shadowRoot) {
        return;
      }
      const fileThumbnail =
          shadowRoot.querySelector('cr-composebox-file-thumbnail');
      assertTrue(!!fileThumbnail);
      const removeImgButton =
          fileThumbnail.shadowRoot.querySelector<HTMLElement>(
              '#removeImgButton');
      removeImgButton!.click();
      await microtasksFinished();
      await testProxy.element.updateComplete;
      assertEquals(0, testProxy.element.attachedContext.size);

      // Remove toolchip:
      testProxy.element.inToolMode = false;
      await testProxy.element.updateComplete;
      assertFalse(!!animatedGlow.querySelector('#voiceToolChipsContainer'));
    });

    test('remove image but submit toolchip in voice search mode', async () => {
      // Add tool chip and image
      testProxy.element.contextMenuEnabled = true;
      testProxy.element.inToolMode = true;
      testProxy.element.voiceSearchCoherenceEnabled = true;
      const thumbnailUrl = 'data:image/png;base64,sometestdata';
      const testToken = '12345678901234567890123456789012';
      testProxy.searchboxCallbackRouterRemote.addFileContext(testToken, {
        fileName: 'test.png',
        mimeType: 'image/png',
        imageDataUrl: thumbnailUrl,
        isDeletable: true,
        selectionTime: new Date(),
      } as SelectedFileInfo);
      await testProxy.searchboxCallbackRouterRemote.$.flushForTesting();
      await microtasksFinished();
      await testProxy.element.updateComplete;

      await enterVoiceSearchMode();

      const animatedGlow =
          testProxy.element.shadowRoot.querySelector('search-animated-glow');
      assertTrue(!!animatedGlow);
      const voiceCarouselContainer =
          animatedGlow.querySelector('#voiceCarouselContainer');
      assertTrue(!!voiceCarouselContainer);
      const voiceCarousel =
          voiceCarouselContainer.querySelector('#voiceSearchCarousel');
      assertTrue(!!voiceCarousel);

      // Remove image from voice carousel:
      const shadowRoot = voiceCarousel.shadowRoot;
      assertTrue(!!shadowRoot);
      if (!shadowRoot) {
        return;
      }
      const fileThumbnail =
          shadowRoot.querySelector('cr-composebox-file-thumbnail');
      assertTrue(!!fileThumbnail);
      const removeImgButton =
          fileThumbnail.shadowRoot.querySelector<HTMLElement>(
              '#removeImgButton');
      removeImgButton!.click();
      await microtasksFinished();
      await testProxy.element.updateComplete;
      assertEquals(0, testProxy.element.attachedContext.size);

      // Submit:
      await submitVoiceSearch();

      assertTrue(testProxy.element.inToolMode);
      assertEquals(0, testProxy.element.attachedContext.size);
    });

    test('remove toolchip but submit image in voice search mode', async () => {
      // Add tool chip and image:
      testProxy.element.contextMenuEnabled = true;
      testProxy.element.inToolMode = true;
      testProxy.element.voiceSearchCoherenceEnabled = true;
      const thumbnailUrl = 'data:image/png;base64,sometestdata';
      const testToken = '12345678901234567890123456789012';
      testProxy.searchboxCallbackRouterRemote.addFileContext(testToken, {
        fileName: 'test.png',
        mimeType: 'image/png',
        imageDataUrl: thumbnailUrl,
        isDeletable: true,
        selectionTime: new Date(),
      } as SelectedFileInfo);
      await testProxy.searchboxCallbackRouterRemote.$.flushForTesting();
      await microtasksFinished();
      await testProxy.element.updateComplete;

      await enterVoiceSearchMode();

      const animatedGlow =
          testProxy.element.shadowRoot.querySelector('search-animated-glow');
      assertTrue(!!animatedGlow);
      const voiceToolChip =
          animatedGlow.querySelector('#voiceToolChipsContainer');
      assertTrue(!!voiceToolChip);

      // Remove tool chip from voice tool chips container:
      const toolChip = voiceToolChip.querySelector('cr-composebox-tool-chip');
      assertTrue(!!toolChip);
      const toolEnabledButton =
          toolChip.shadowRoot.querySelector<HTMLElement>('#toolEnabledButton');
      assertTrue(!!toolEnabledButton);
      toolEnabledButton.click();
      // Prevent the image file from being cleared on component
      // updates (follows `inputState`):
      testProxy.searchboxCallbackRouterRemote.onInputStateChanged(
          new MockInputState({
            activeTool: ToolMode.kUnspecified,
            allowedInputTypes: [InputType.kLensImage],
          }));
      await microtasksFinished();
      await testProxy.element.updateComplete;
      assertFalse(testProxy.element.inToolMode);

      // Submit:
      await submitVoiceSearch();

      assertFalse(testProxy.element.inToolMode);
      assertEquals(1, testProxy.element.attachedContext.size);
    });

    test(
        'removing chips in voice carousel removes them from main carousel after' +
            ' stopping recording',
        async () => {
          // Add tool chip and image
          testProxy.element.contextMenuEnabled = true;
          testProxy.element.inToolMode = true;
          testProxy.element.voiceSearchCoherenceEnabled = true;
          const thumbnailUrl = 'data:image/png;base64,sometestdata';
          const testToken = '12345678901234567890123456789012';
          testProxy.searchboxCallbackRouterRemote.addFileContext(testToken, {
            fileName: 'test.png',
            mimeType: 'image/png',
            imageDataUrl: thumbnailUrl,
            isDeletable: true,
            selectionTime: new Date(),
          } as SelectedFileInfo);
          await testProxy.searchboxCallbackRouterRemote.$.flushForTesting();
          await microtasksFinished();
          await testProxy.element.updateComplete;

          // Enter voice search mode by clicking voice search button:
          await enterVoiceSearchMode();

          const animatedGlow = testProxy.element.shadowRoot.querySelector(
              'search-animated-glow');
          assertTrue(!!animatedGlow);
          const voiceCarouselContainer =
              animatedGlow.querySelector('#voiceCarouselContainer');
          assertTrue(!!voiceCarouselContainer);
          const voiceCarousel =
              voiceCarouselContainer.querySelector('#voiceSearchCarousel');
          assertTrue(!!voiceCarousel);
          const voiceToolChip =
              animatedGlow.querySelector('#voiceToolChipsContainer');
          assertTrue(!!voiceToolChip);

          // Remove image from voice carousel:
          const shadowRoot = voiceCarousel.shadowRoot;
          assertTrue(!!shadowRoot);
          if (!shadowRoot) {
            return;
          }
          const fileThumbnail =
              shadowRoot.querySelector('cr-composebox-file-thumbnail');
          assertTrue(!!fileThumbnail);
          const removeImgButton =
              fileThumbnail.shadowRoot.querySelector<HTMLElement>(
                  '#removeImgButton');
          removeImgButton!.click();
          await microtasksFinished();
          await testProxy.element.updateComplete;
          assertEquals(0, testProxy.element.attachedContext.size);

          // Remove tool chip from voice tool chips container:
          const toolChip =
              voiceToolChip.querySelector('cr-composebox-tool-chip');
          assertTrue(!!toolChip);
          const toolEnabledButton =
              toolChip.shadowRoot.querySelector<HTMLElement>(
                  '#toolEnabledButton');
          assertTrue(!!toolEnabledButton);
          toolEnabledButton.click();
          testProxy.searchboxCallbackRouterRemote.onInputStateChanged(
              new MockInputState({
                activeTool: ToolMode.kUnspecified,
                allowedInputTypes: [InputType.kLensImage],
              }));
          await microtasksFinished();
          await testProxy.element.updateComplete;
          assertFalse(testProxy.element.inToolMode);

          // Stop recording:
          const voiceSearch = testProxy.element.shadowRoot.querySelector(
              'cr-composebox-voice-search');
          assertTrue(!!voiceSearch);
          const stopButton =
              voiceSearch.shadowRoot.querySelector<HTMLElement>('#stopButton');
          assertTrue(!!stopButton);
          stopButton.click();
          await microtasksFinished();
          await testProxy.element.updateComplete;

          assertFalse(testProxy.element.inToolMode);
          assertEquals(0, testProxy.element.attachedContext.size);
        });

    test(
        'voice search and its container are absolute when not waiting and not in error',
        async () => {
          testProxy.element.showVoiceSearch = true;
          await testProxy.element.updateComplete;

          const voiceSearch = testProxy.element.shadowRoot.querySelector(
              'cr-composebox-voice-search');
          assertTrue(!!voiceSearch);

          // Not waiting and not in error:
          testProxy.element.inVoiceSearchMode = true;
          testProxy.element.isListening = true;
          await testProxy.element.updateComplete;
          voiceSearch.liveTranscriptEnabled = true;
          voiceSearch.isPermissionPromptOpen = false;
          await voiceSearch.updateComplete;

          const voiceSearchContainer =
              voiceSearch.shadowRoot.querySelector('#container');
          assertTrue(!!voiceSearchContainer);

          assertEquals(
              'absolute', window.getComputedStyle(voiceSearch).position);
          assertEquals(
              'relative',
              window.getComputedStyle(voiceSearchContainer).position);

          // Without live transcript:
          voiceSearch.liveTranscriptEnabled = false;
          await voiceSearch.updateComplete;
          assertEquals(
              'absolute',
              window.getComputedStyle(voiceSearchContainer).position);

          // Toggle back to true:
          voiceSearch.liveTranscriptEnabled = true;
          await voiceSearch.updateComplete;

          // Waiting (permission prompt open):
          voiceSearch.isPermissionPromptOpen = true;
          await voiceSearch.updateComplete;
          assertNotEquals(
              'absolute',
              window.getComputedStyle(voiceSearchContainer).position);

          // In error:
          voiceSearch.isPermissionPromptOpen = false;
          (voiceSearch as unknown as {errorMessage_: string}).errorMessage_ =
              'Voice error';
          await voiceSearch.updateComplete;
          assertNotEquals(
              'absolute',
              window.getComputedStyle(voiceSearchContainer).position);
        });
  });

  test('handleFuseboxAction applies and resets action state', async () => {
    const composebox = document.createElement('ntp-composebox');
    assertTrue(composebox.shouldHandleSuggestionFuseboxActions());
    const inputStateRequested =
        testProxy.searchboxHandler.whenCalled('getInputState');
    document.body.appendChild(composebox);
    await inputStateRequested;
    await microtasksFinished();

    await composebox.handleFuseboxAction({
      suggestion: 'paste suggestion',
      files: [],
      fuseboxAction: createFuseboxAction({
        preselectedTool: ToolMode.kDeepSearch,
        preferredInventory: SuggestInventory.kBrainstorm,
        preselectedModel: ModelMode.kGeminiPro,
        queryActionOverride: QueryActionOverride.kPaste,
      }),
    });
    await microtasksFinished();
    await composebox.updateComplete;

    assertEquals('paste suggestion', composebox.input);
    assertEquals(SuggestInventory.kBrainstorm, composebox.suggestInventory);
    assertEquals(
        1, testProxy.searchboxHandler.getCallCount('setActiveToolMode'));
    assertEquals(
        ToolMode.kDeepSearch,
        testProxy.searchboxHandler.getArgs('setActiveToolMode')[0][0]);
    assertEquals(
        1, testProxy.searchboxHandler.getCallCount('setActiveModelMode'));
    assertEquals(
        ModelMode.kGeminiPro,
        testProxy.searchboxHandler.getArgs('setActiveModelMode')[0][0]);

    await composebox.handleFuseboxAction({
      suggestion: 'second suggestion',
      files: [],
      fuseboxAction: createFuseboxAction({
        queryActionOverride: QueryActionOverride.kPaste,
      }),
    });
    await microtasksFinished();
    await composebox.updateComplete;

    assertEquals('second suggestion', composebox.input);
    assertEquals(null, composebox.suggestInventory);
    assertEquals(
        1, testProxy.searchboxHandler.getCallCount('setActiveToolMode'));
    assertEquals(
        2, testProxy.searchboxHandler.getCallCount('setActiveModelMode'));
    assertEquals(
        ModelMode.kUnspecified,
        testProxy.searchboxHandler.getArgs('setActiveModelMode')[1][0]);
  });

  test(
      'handleFuseboxAction triggers imageInput click for kInputSourceGallery',
      async () => {
        const composebox = document.createElement('ntp-composebox');
        document.body.appendChild(composebox);
        await microtasksFinished();

        let imageInputClicked = false;
        const imageInput =
            composebox.$.fileInputs.shadowRoot.querySelector<HTMLInputElement>(
                '#imageInput')!;
        imageInput.addEventListener('click', (e: Event) => {
          e.preventDefault();
          imageInputClicked = true;
        });

        await composebox.handleFuseboxAction({
          suggestion: '',
          files: [],
          fuseboxAction: createFuseboxAction({
            preselectedInputSource: InputSource.kInputSourceGallery,
          }),
        });
        await microtasksFinished();

        assertTrue(imageInputClicked);
      });

  test(
      'handleFuseboxAction triggers fileInput click for kInputSourceFilePicker',
      async () => {
        const composebox = document.createElement('ntp-composebox');
        document.body.appendChild(composebox);
        await microtasksFinished();

        let fileInputClicked = false;
        const fileInput =
            composebox.$.fileInputs.shadowRoot.querySelector<HTMLInputElement>(
                '#fileInput')!;
        fileInput.addEventListener('click', (e: Event) => {
          e.preventDefault();
          fileInputClicked = true;
        });

        await composebox.handleFuseboxAction({
          suggestion: '',
          files: [],
          fuseboxAction: createFuseboxAction({
            preselectedInputSource: InputSource.kInputSourceFilePicker,
          }),
        });
        await microtasksFinished();

        assertTrue(fileInputClicked);
      });

  test(
      'getFileInputsElement returns element or null when disabled',
      async () => {
        const composebox = document.createElement('ntp-composebox');
        composebox.contextMenuEnabled = true;
        document.body.appendChild(composebox);
        await microtasksFinished();

        assertEquals(
            composebox.$.fileInputs, composebox.getFileInputsElement());
        composebox.contextMenuEnabled = false;
        assertEquals(null, composebox.getFileInputsElement());
      });

  test(
      'handleFuseboxAction opens tab picker for kInputSourceTabPicker',
      async () => {
        const composebox = document.createElement('ntp-composebox');
        composebox.contextMenuEnabled = true;
        document.body.appendChild(composebox);
        await microtasksFinished();

        await composebox.handleFuseboxAction({
          suggestion: '',
          files: [],
          fuseboxAction: createFuseboxAction({
            preselectedInputSource: InputSource.kInputSourceTabPicker,
          }),
        });
        await microtasksFinished();

        assertTrue(composebox.shareTabsFlyoutOpen);
      });

  test(
      'handleFuseboxAction triggers voice search for kInputSourceVoice',
      async () => {
        const composebox = document.createElement('ntp-composebox');
        document.body.appendChild(composebox);
        await microtasksFinished();

        let voiceSearchClicked = false;
        composebox.onVoiceSearchButtonClick = () => {
          voiceSearchClicked = true;
        };

        await composebox.handleFuseboxAction({
          suggestion: '',
          files: [],
          fuseboxAction: createFuseboxAction({
            preselectedInputSource: InputSource.kInputSourceVoice,
          }),
        });
        await microtasksFinished();

        assertTrue(voiceSearchClicked);
      });

  test(
      'hint action sets the placeholder and survives input state updates',
      async () => {
        const composebox = document.createElement('ntp-composebox');
        document.body.appendChild(composebox);
        await microtasksFinished();
        await composebox.updateComplete;
        await composebox.getInputElement().updateComplete;
        const input =
            composebox.getInputElement().shadowRoot.querySelector<HTMLElement>(
                '#input')!;

        await composebox.handleFuseboxAction({
          suggestion: 'chip hint',
          files: [],
          fuseboxAction: createFuseboxAction({
            queryActionOverride: QueryActionOverride.kHint,
          }),
        });
        await composebox.updateComplete;
        await composebox.getInputElement().updateComplete;
        assertEquals('chip hint', input.getAttribute('placeholder'));

        // An asynchronous input state update carrying its own hint must not
        // clobber the active chip hint.
        testProxy.searchboxCallbackRouterRemote.onInputStateChanged(
            new MockInputState({hintText: 'server hint'}));
        await testProxy.searchboxCallbackRouterRemote.$.flushForTesting();
        await microtasksFinished();
        await composebox.updateComplete;
        await composebox.getInputElement().updateComplete;
        assertEquals('chip hint', input.getAttribute('placeholder'));
      });

  // Verify that actions trigger the contextual entrypoint energy effect
  // animation only when energyEffectAnimationEnabled is true and
  // searchboxTutorial requests kGlowPlusButton.
  [null, SearchboxTutorial.kUnspecified, SearchboxTutorial.kGlowPlusButton]
      .forEach(searchboxTutorial => {
        [false, true].forEach(energyEffectAnimationEnabled => {
          test(
              `handleFuseboxAction animation with tutorial=${
                  searchboxTutorial}, energyEnabled=${
                  energyEffectAnimationEnabled}`,
              async () => {
                const composebox = document.createElement('ntp-composebox');
                composebox.energyEffectAnimationEnabled =
                    energyEffectAnimationEnabled;
                document.body.appendChild(composebox);
                await microtasksFinished();

                const action = createFuseboxAction({
                  preselectedTool: ToolMode.kUnspecified,
                  searchboxTutorial,
                });

                const expectedState =
                    searchboxTutorial === SearchboxTutorial.kGlowPlusButton &&
                        energyEffectAnimationEnabled ?
                    GlifAnimationState.STARTED :
                    GlifAnimationState.INELIGIBLE;
                await composebox.handleFuseboxAction({
                  suggestion: '',
                  files: [],
                  fuseboxAction: action,
                });
                await new Promise(resolve => requestAnimationFrame(resolve));
                assertEquals(expectedState, composebox.glifAnimationState);
              });
        });
      });

  suite('outside click', () => {
    const FLAG = 'composeboxRealboxOutsideClick';
    let originalFlag: boolean;

    suiteSetup(() => {
      originalFlag = loadTimeData.valueExists(FLAG) ?
          loadTimeData.getBoolean(FLAG) :
          false;
      loadTimeData.overrideValues({[FLAG]: true});
    });

    suiteTeardown(() => {
      loadTimeData.overrideValues({[FLAG]: originalFlag});
    });

    async function createComposebox(): Promise<NtpComposeboxElement> {
      const composebox = document.createElement('ntp-composebox');
      document.body.appendChild(composebox);
      await testProxy.searchboxHandler.whenCalled('getInputState');
      await microtasksFinished();
      await composebox.updateComplete;
      return composebox;
    }

    async function sendTwoMatches(queryId: number, sequenceId: number = 0) {
      testProxy.searchboxCallbackRouterRemote.autocompleteResultChanged(
          createAutocompleteResult({
            queryId,
            sequenceId,
            matches: [
              createSearchMatch(),
              createSearchMatch(),
            ],
          }));
      await testProxy.searchboxCallbackRouterRemote.$.flushForTesting();
      await microtasksFinished();
    }

    test(
        'clears suggestions on blur and requeries when focus returns',
        async () => {
          const composebox = await createComposebox();
          const queryId = composebox.activeQueryId;
          assertTrue(queryId >= 0);
          assertTrue(composebox.hasAttribute('should-remain-folded_'));
          composebox.focused = false;
          composebox.input = 'a\nb';
          await composebox.updateComplete;
          assertFalse(composebox.hasAttribute('should-remain-folded_'));
          composebox.focused = true;
          composebox.input = '';
          await composebox.updateComplete;

          await sendTwoMatches(composebox.activeQueryId);
          assertTrue(composebox.showDropdown);
          assertFalse(composebox.hasAttribute('should-remain-folded_'));
          const stopCount =
              testProxy.searchboxHandler.getCallCount('stopAutocomplete');
          const queryCount =
              testProxy.searchboxHandler.getCallCount('queryAutocomplete');
          const activeQueryIdBeforeBlur = composebox.activeQueryId;

          composebox.focused = false;
          await composebox.updateComplete;

          assertFalse(composebox.showDropdown);
          assertTrue(composebox.hasAttribute('should-remain-folded_'));
          assertEquals(-1, composebox.activeQueryId);
          assertEquals(null, composebox.result);
          assertEquals(
              stopCount + 1,
              testProxy.searchboxHandler.getCallCount('stopAutocomplete'));

          // Stale results arriving for the previous query are ignored.
          await sendTwoMatches(activeQueryIdBeforeBlur, /*sequenceId=*/ 7);
          assertFalse(composebox.showDropdown);
          assertEquals(null, composebox.result);

          composebox.input = 'draft';
          await composebox.updateComplete;
          assertFalse(composebox.showDropdown);
          assertFalse(composebox.hasAttribute('should-remain-folded_'));

          composebox.focused = true;
          await composebox.updateComplete;
          // Dropdown stays hidden until fresh suggestions arrive.
          assertFalse(composebox.showDropdown);
          assertFalse(composebox.hasAttribute('should-remain-folded_'));
          assertEquals('draft', composebox.lastQueriedInput);
          assertEquals(
              queryCount + 1,
              testProxy.searchboxHandler.getCallCount('queryAutocomplete'));

          await sendTwoMatches(composebox.activeQueryId);
          assertTrue(composebox.showDropdown);
        });

    test('folds without matches when the flag is off', async () => {
      loadTimeData.overrideValues({[FLAG]: false});
      try {
        const composebox = await createComposebox();
        composebox.focused = false;
        composebox.input = 'a\nb';
        await composebox.updateComplete;
        assertTrue(composebox.hasAttribute('should-remain-folded_'));
        await sendTwoMatches(composebox.activeQueryId);
        assertTrue(composebox.showDropdown);
      } finally {
        loadTimeData.overrideValues({[FLAG]: true});
      }
    });
  });

  suite('persistent AIM button', () => {
    // Both flags are read when the element is constructed, so they must be
    // overridden before createComposeboxElement().
    async function createWithAimButton(
        enabled: boolean, withX: boolean,
        properties: Partial<NtpComposeboxElement> = {}) {
      loadTimeData.overrideValues({
        'composeboxPersistentAimButton': enabled,
        'composeboxPersistentAimButtonWithX': withX,
      });
      createComposeboxElement(
          testProxy, {searchboxNextEnabled: true, ...properties});
      testProxy.element.searchboxLayoutMode = 'Compact';
      await microtasksFinished();
    }

    function queryAimButton(): ComposeboxAimButtonElement|null {
      return testProxy.element.shadowRoot
          .querySelector<ComposeboxAimButtonElement>(
              'cr-composebox-aim-button');
    }

    function getAimButton(): ComposeboxAimButtonElement {
      const aimButton = queryAimButton();
      assertTrue(!!aimButton);
      return aimButton;
    }

    async function typeInput(text: string) {
      const input =
          testProxy.element.getInputElement()
              .shadowRoot.querySelector<HTMLTextAreaElement>('#input')!;
      input.value = text;
      input.dispatchEvent(new Event('input'));
      await microtasksFinished();
    }

    async function showMatch(allowedToBeDefaultMatch: boolean) {
      testProxy.searchboxCallbackRouterRemote.autocompleteResultChanged(
          createAutocompleteResult({
            queryId: testProxy.element.activeQueryId,
            input: 'test',
            matches: [createSearchMatch(
                {fillIntoEdit: 'test', allowedToBeDefaultMatch})],
          }));
      await testProxy.searchboxCallbackRouterRemote.$.flushForTesting();
      await microtasksFinished();
    }

    function queryDivider(): Element|null {
      return testProxy.element.shadowRoot.querySelector('.carousel-divider');
    }

    async function showSuggestions() {
      testProxy.element.queryAutocomplete(/*clearMatches=*/ false);
      testProxy.searchboxCallbackRouterRemote.autocompleteResultChanged(
          createAutocompleteResult({
            queryId: testProxy.element.activeQueryId,
            input: testProxy.element.lastQueriedInput,
            matches: [
              createSearchMatch(),
              createSearchMatch(),
            ],
          }));
      await testProxy.searchboxCallbackRouterRemote.$.flushForTesting();
      await microtasksFinished();
    }

    function getDropdownTop(): number {
      return testProxy.element.$.matches.getBoundingClientRect().top -
          testProxy.element.$.composebox.getBoundingClientRect().top;
    }

    [false, true].forEach(enabled => {
      [false, true].forEach(withX => {
        test(
            `mounts per flags: enabled=${enabled}, withX=${withX}`,
            async () => {
              await createWithAimButton(enabled, withX);
              await typeInput('test');

              const aimButton = queryAimButton();
              assertEquals(enabled, !!aimButton);
              // The AIM button replaces the clear (X) and submit buttons.
              assertEquals(
                  enabled, testProxy.element.getInputElement().hideCancel);
              assertEquals(
                  !enabled,
                  !!testProxy.element.shadowRoot.querySelector(
                      'cr-composebox-submit'));
              assertEquals(
                  enabled,
                  testProxy.element.getInputElement().skipEmptyHeightLock);
              if (aimButton) {
                assertEquals(withX, aimButton.showExitIcon);
              }
            });
      });
    });

    test('binds label and titles', async () => {
      await createWithAimButton(true, false);
      const aimButton = getAimButton();
      assertEquals('AI Mode', aimButton.label);
      assertEquals('Enter AI Mode', aimButton.enterTitle);
      assertEquals('Exit AI Mode', aimButton.exitTitle);
      assertEquals('Send', aimButton.sendTitle);
      assertTrue(aimButton.isActive);
    });

    test(
        'SRP empty state shows unpressed ENTER mode and click enters AI Mode',
        async () => {
          testProxy.searchboxHandler.setPromiseResolveFor('getInputState', {
            state: new MockInputState({
              allowedModels: [ModelMode.kGeminiPro],
              activeModel: ModelMode.kUnspecified,
              willFulfillInAim: false,
            }),
          });
          await createWithAimButton(
              true, /*withX=*/ true, {dynamicAimFulfillmentEnabled: true});
          const aimButton = getAimButton();
          assertEquals(AimButtonMode.ENTER, aimButton.mode);
          assertFalse(aimButton.isActive);
          assertEquals('Enter AI Mode', aimButton.$.button.title);

          aimButton.focus();
          assertEquals(aimButton, testProxy.element.getActiveElement());

          testProxy.searchboxHandler.resetResolver('setActiveModelMode');
          testProxy.searchboxHandler.setResultMapperFor(
              'setActiveModelMode', () => {
                testProxy.searchboxCallbackRouterRemote.onInputStateChanged(
                    new MockInputState({
                      allowedModels: [ModelMode.kGeminiPro],
                      activeModel: ModelMode.kGeminiPro,
                      willFulfillInAim: true,
                    }));
              });
          aimButton.$.button.click();
          await testProxy.searchboxCallbackRouterRemote.$.flushForTesting();
          await microtasksFinished();

          assertEquals(AimButtonMode.EXIT, aimButton.mode);
          assertTrue(aimButton.isActive);
          assertEquals(
              1, testProxy.searchboxHandler.getCallCount('setActiveModelMode'));
          assertDeepEquals(
              [ModelMode.kGeminiPro, false],
              testProxy.searchboxHandler.getArgs('setActiveModelMode')[0]);
          assertEquals(
              0, testProxy.searchboxHandler.getCallCount('submitQuery'));
          assertEquals(
              testProxy.element.getInputElement(),
              testProxy.element.getActiveElement());
        });

    test(
        'SRP empty state falls back to kGeminiRegular when allowedModels is empty',
        async () => {
          testProxy.searchboxHandler.setPromiseResolveFor('getInputState', {
            state: new MockInputState({
              allowedModels: [],
              activeModel: ModelMode.kUnspecified,
              willFulfillInAim: false,
            }),
          });
          await createWithAimButton(
              true, false, {dynamicAimFulfillmentEnabled: true});
          testProxy.searchboxHandler.resetResolver('setActiveModelMode');
          testProxy.searchboxHandler.setResultMapperFor(
              'setActiveModelMode', () => {
                testProxy.searchboxCallbackRouterRemote.onInputStateChanged(
                    new MockInputState({
                      allowedModels: [],
                      activeModel: ModelMode.kUnspecified,
                      willFulfillInAim: true,
                    }));
              });

          getAimButton().$.button.click();
          await testProxy.searchboxCallbackRouterRemote.$.flushForTesting();
          await microtasksFinished();

          assertEquals(
              1, testProxy.searchboxHandler.getCallCount('setActiveModelMode'));
          assertDeepEquals(
              [ModelMode.kGeminiRegular, false],
              testProxy.searchboxHandler.getArgs('setActiveModelMode')[0]);
          assertTrue(getAimButton().isActive);
        });

    test(
        'SRP typed state enters AI Mode before opening default match or submitting',
        async () => {
          testProxy.searchboxHandler.setPromiseResolveFor('getInputState', {
            state: new MockInputState({
              allowedModels: [ModelMode.kGeminiPro],
              activeModel: ModelMode.kUnspecified,
              willFulfillInAim: false,
            }),
          });
          await createWithAimButton(
              true, false, {dynamicAimFulfillmentEnabled: true});
          await typeInput('test');
          await showMatch(/*allowedToBeDefaultMatch=*/ true);

          const aimButton = getAimButton();
          assertEquals(AimButtonMode.SEND, aimButton.mode);
          assertFalse(aimButton.isActive);
          assertEquals('Enter AI Mode', aimButton.$.button.title);
          assertEquals(0, testProxy.element.selectedMatchIndex);

          const callOrder: string[] = [];
          testProxy.searchboxHandler.resetResolver('setActiveModelMode');
          testProxy.searchboxHandler.setResultMapperFor(
              'setActiveModelMode', () => {
                callOrder.push('setActiveModelMode');
              });
          testProxy.searchboxHandler.setResultMapperFor(
              'openAutocompleteMatch', () => {
                callOrder.push('openAutocompleteMatch');
              });

          aimButton.$.button.click();
          await microtasksFinished();

          assertDeepEquals(
              ['setActiveModelMode', 'openAutocompleteMatch'], callOrder);
          assertDeepEquals(
              [ModelMode.kGeminiPro, false],
              testProxy.searchboxHandler.getArgs('setActiveModelMode')[0]);
          assertEquals(
              1,
              testProxy.searchboxHandler.getCallCount('openAutocompleteMatch'));
        });

    test(
        'SRP file-only state enters AI Mode before calling submitQuery',
        async () => {
          testProxy.searchboxHandler.setPromiseResolveFor('getInputState', {
            state: new MockInputState({
              allowedModels: [ModelMode.kGeminiPro],
              activeModel: ModelMode.kUnspecified,
              willFulfillInAim: false,
            }),
          });
          await createWithAimButton(
              true, false, {dynamicAimFulfillmentEnabled: true});
          testProxy.element.addFileContextForTesting(createComposeboxFile(1));
          await microtasksFinished();

          const aimButton = getAimButton();
          assertEquals(AimButtonMode.SEND, aimButton.mode);
          assertFalse(aimButton.isActive);

          const callOrder: string[] = [];
          testProxy.searchboxHandler.resetResolver('setActiveModelMode');
          testProxy.searchboxHandler.setResultMapperFor(
              'setActiveModelMode', () => {
                callOrder.push('setActiveModelMode');
              });
          testProxy.searchboxHandler.setResultMapperFor('submitQuery', () => {
            callOrder.push('submitQuery');
          });

          aimButton.$.button.click();
          await microtasksFinished();

          assertDeepEquals(['setActiveModelMode', 'submitQuery'], callOrder);
          assertDeepEquals(
              [ModelMode.kGeminiPro, false],
              testProxy.searchboxHandler.getArgs('setActiveModelMode')[0]);
          assertEquals(
              1, testProxy.searchboxHandler.getCallCount('submitQuery'));
        });

    test('mode follows the input and is held after submit', async () => {
      await createWithAimButton(
          true, false, {clearAllInputsWhenSubmittingQuery: true});
      const aimButton = getAimButton();
      assertEquals(AimButtonMode.EXIT, aimButton.mode);

      await typeInput('test');
      assertEquals(AimButtonMode.SEND, aimButton.mode);

      // Submitting clears the input, but SEND is held while the navigation
      // is pending and the button is not dimmed.
      aimButton.$.button.click();
      await microtasksFinished();
      assertEquals(1, testProxy.searchboxHandler.getCallCount('submitQuery'));
      assertEquals('', testProxy.element.input);
      assertTrue(testProxy.element.submitting);
      assertEquals(AimButtonMode.SEND, aimButton.mode);
      assertFalse(aimButton.disabled);
    });

    test('EXIT click closes the composebox', async () => {
      await createWithAimButton(true, false);
      const closed = eventToPromise('close-composebox', testProxy.element);
      getAimButton().$.button.click();
      await closed;
      assertEquals(0, testProxy.searchboxHandler.getCallCount('submitQuery'));
    });

    test('SEND keyboard activation opens the match via keyboard', async () => {
      await createWithAimButton(true, false);
      await typeInput('test');
      await showMatch(/*allowedToBeDefaultMatch=*/ true);
      assertEquals(0, testProxy.element.selectedMatchIndex);

      // cr-button turns Enter keydown into click(); the AIM button forwards
      // the keyboard event so the modifiers and `viaKeyboard` survive.
      getAimButton().$.button.dispatchEvent(new KeyboardEvent('keydown', {
        key: 'Enter',
        altKey: true,
        bubbles: true,
        cancelable: true,
        composed: true,
      }));
      await microtasksFinished();

      assertEquals(
          1, testProxy.searchboxHandler.getCallCount('openAutocompleteMatch'));
      const args =
          testProxy.searchboxHandler.getArgs('openAutocompleteMatch')[0];
      assertDeepEquals(
          {altKey: true, ctrlKey: false, metaKey: false, shiftKey: false},
          args[5]);
      assertTrue(args[6]);
    });

    test('focusin in SEND selects the first match', async () => {
      await createWithAimButton(true, false);
      await typeInput('test');
      await showMatch(/*allowedToBeDefaultMatch=*/ false);
      assertEquals(-1, testProxy.element.selectedMatchIndex);

      getAimButton().dispatchEvent(
          new FocusEvent('focusin', {bubbles: true, composed: true}));
      await microtasksFinished();
      assertEquals(0, testProxy.element.selectedMatchIndex);
    });

    test('typed and zero-prefix suggestions start at the same y', async () => {
      await createWithAimButton(true, false);

      await showSuggestions();
      assertTrue(testProxy.element.showDropdown);
      assertFalse(testProxy.element.hasAttribute('has-context-row_'));
      assertFalse(!!queryDivider());
      const zpsDropdownTop = getDropdownTop();

      await typeInput('test');
      await showSuggestions();
      assertTrue(testProxy.element.showDropdown);
      assertTrue(testProxy.element.submitEnabled);
      assertFalse(testProxy.element.hasAttribute('has-context-row_'));
      assertFalse(!!queryDivider());
      assertNear(zpsDropdownTop, getDropdownTop(), LAYOUT_TOLERANCE_PX);
    });

    test('attached file adds the context row and divider', async () => {
      await createWithAimButton(true, false);
      testProxy.element.addFileContextForTesting(createComposeboxFile(1));
      await microtasksFinished();
      assertTrue(testProxy.element.hasAttribute('has-context-row_'));
      assertFalse(!!queryDivider());

      await showSuggestions();
      assertTrue(testProxy.element.showDropdown);
      assertTrue(!!queryDivider());
    });

    test('tool mode or tab context adds the context row', async () => {
      await createWithAimButton(
          true, false, {tabFaviconChipsToCoinsEnabled: true});
      assertFalse(testProxy.element.hasAttribute('has-context-row_'));

      testProxy.element.inToolMode = true;
      await microtasksFinished();
      assertTrue(testProxy.element.hasAttribute('has-context-row_'));

      testProxy.element.inToolMode = false;
      await microtasksFinished();
      assertFalse(testProxy.element.hasAttribute('has-context-row_'));

      testProxy.element.addFileContextForTesting(createComposeboxFile(1, {
        type: 'tab',
        inputType: InputType.kBrowserTab,
        tabId: 1,
        url: 'https://example.com',
      }));
      await microtasksFinished();
      assertTrue(testProxy.element.hasTabs());
      assertTrue(testProxy.element.hasAttribute('has-context-row_'));
    });

    test(
        'single line without suggestions keeps the searchbox height',
        async () => {
          await createWithAimButton(true, false, {showVoiceSearch: true});
          testProxy.element.style.setProperty('--cr-searchbox-height', '56px');
          await typeInput('test');
          testProxy.element.queryAutocomplete(/*clearMatches=*/ false);
          testProxy.searchboxCallbackRouterRemote.autocompleteResultChanged(
              createAutocompleteResult({
                queryId: testProxy.element.activeQueryId,
                matches: [createSearchMatch(
                    {allowedToBeDefaultMatch: true, fillIntoEdit: 'test'})],
              }));
          await testProxy.searchboxCallbackRouterRemote.$.flushForTesting();
          await microtasksFinished();

          assertFalse(testProxy.element.hasAttribute('should-remain-folded_'));
          assertFalse(testProxy.element.showDropdown);
          assertFalse(testProxy.element.hasAttribute('has-context-row_'));
          const composebox = testProxy.element.$.composebox;
          assertNear(56, composebox.getBoundingClientRect().height, 1);

          const input =
              testProxy.element.getInputElement()
                  .shadowRoot.querySelector<HTMLTextAreaElement>('#input')!;
          const voiceButton =
              testProxy.element.shadowRoot.querySelector('#voiceSearchButton');
          assertTrue(!!voiceButton);
          assertCenterAligned(
              testProxy.element, {
                composebox: getCenter(composebox),
                text: getTextCenter(input),
                aimButton: getAimButton(),
                voiceButton,
              },
              'y', 0.5);
        });

    test('divider stays above suggestions without the AIM button', async () => {
      await createWithAimButton(false, false);
      await typeInput('test');
      await showSuggestions();
      assertTrue(testProxy.element.showDropdown);
      assertTrue(!!queryDivider());
    });
  });
});
