// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://omnibox-popup.top-chrome/omnibox_popup_aim.js';

import {AimButtonMode, ComposeboxProxyImpl, SearchboxBrowserProxy} from 'chrome://omnibox-popup.top-chrome/omnibox_popup_aim.js';
import type {OmniboxComposeboxElement} from 'chrome://omnibox-popup.top-chrome/omnibox_popup_aim.js';
import {ComposeboxFile, SingleTabType} from 'chrome://resources/cr_components/composebox/common.js';
import {PageHandlerRemote} from 'chrome://resources/cr_components/composebox/composebox.mojom-webui.js';
import type {ComposeboxAimButtonElement} from 'chrome://resources/cr_components/composebox/composebox_aim_button.js';
import type {ComposeboxFaviconGroupElement} from 'chrome://resources/cr_components/composebox/composebox_favicon_group.js';
import {ContextUploadErrorType, ContextUploadStatus, InputType, ModelMode, ToolMode} from 'chrome://resources/cr_components/composebox/composebox_query.mojom-webui.js';
import type {ContextualEntrypointAndMenuElement} from 'chrome://resources/cr_components/composebox/contextual_entrypoint_and_menu.js';
import type {ComposeboxFileCarouselElement} from 'chrome://resources/cr_components/composebox/file_carousel.js';
import {WindowProxy} from 'chrome://resources/cr_components/composebox/window_proxy.js';
import {GlowAnimationState} from 'chrome://resources/cr_components/search/constants.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {SuggestInventory} from 'chrome://resources/mojo/components/omnibox/browser/fusebox_action.mojom-webui.js';
import type {AutocompleteResult, PageCallbackRouter as SearchboxPageCallbackRouter, PageHandlerRemote as SearchboxPageHandlerRemote, SearchContext, SelectedFileInfo, TabInfo} from 'chrome://resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import {RenderType, SideType, TabAttachmentSource} from 'chrome://resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import {assertDeepEquals, assertEquals, assertFalse, assertNear, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {createAutocompleteResult, createSearchMatch} from 'chrome://webui-test/cr_components/searchbox/searchbox_test_utils.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';
import {eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {createDefaultInputState, TestSearchboxBrowserProxy} from './test_searchbox_browser_proxy.js';

declare global {
  interface SpeechRecognition extends EventTarget {
    interimResults: boolean;
    lang: string;
    continuous: boolean;
    abort(): void;
    start(): void;
    stop(): void;
  }
}

suite('OmniboxComposeboxTest', () => {
  let omniboxComposebox: OmniboxComposeboxElement;
  let mockPageHandler: TestMock<PageHandlerRemote>&PageHandlerRemote;
  let testProxy: TestSearchboxBrowserProxy;
  let originalWindowProxy: WindowProxy;

  setup(async () => {
    if (!originalWindowProxy) {
      originalWindowProxy = WindowProxy.getInstance();
    }
    document.body.innerHTML = window.trustedTypes!.emptyHTML;

    loadTimeData.overrideValues({
      composeboxShowZps: true,
      // Read by the cr-omnibox-composebox constructor; pinned so the tests do
      // not depend on the page's flag defaults.
      searchboxLayoutMode: 'TallBottomContext',
      caretAnimationEnabled: true,
      energyEffectEnabled: true,
      contextManagementInComposeboxEnabled: false,
      composeboxSmartComposeEnabled: true,
      voiceSearchCoherenceComposeboxesEnabled: false,
      composeboxPersistentAimButton: false,
      composeboxPersistentAimButtonWithX: false,
      dynamicAimFulfillmentEnabled: false,
    });

    testProxy = new TestSearchboxBrowserProxy();
    testProxy.handler.setPromiseResolveFor('getInputState', {
      state: {
        ...createDefaultInputState(),
        allowedModels: [1],
      },
    });
    SearchboxBrowserProxy.setInstance(testProxy);

    mockPageHandler = TestMock.fromClass(PageHandlerRemote);
    mockPageHandler.setResultMapperFor(
        'getSmartTabSharingActive', () => Promise.resolve({active: false}));
    ComposeboxProxyImpl.setInstance(new ComposeboxProxyImpl(
        mockPageHandler,
        testProxy.handler as unknown as SearchboxPageHandlerRemote,
        testProxy.callbackRouter as unknown as SearchboxPageCallbackRouter));
    // The element shows voice search by default, and the voice search overlay
    // asks the handler for the page classification when connected.
    testProxy.handler.setPromiseResolveFor('getPageClassification', {
      metricSource: 'NTP_OMNIBOX_COMPOSEBOX',
    });

    omniboxComposebox = document.createElement('cr-omnibox-composebox');
    document.body.appendChild(omniboxComposebox);
    await microtasksFinished();
  });

  teardown(() => {
    if (originalWindowProxy) {
      WindowProxy.setInstance(originalWindowProxy);
    }
  });

  // The box grows and the dropdown fades, so an animation on either one means
  // the load-in animation ran.
  function loadInAnimationCount(): number {
    return omniboxComposebox.$.composebox.getAnimations().length +
        omniboxComposebox.$.matches.getAnimations().length;
  }

  test(
      'Shift+Enter allows inserting a newline when input is focused and not empty',
      async () => {
        omniboxComposebox.input = 'Some text';
        await microtasksFinished();

        const inputElement = omniboxComposebox.getInputElement();
        inputElement.inputElement.focus();


        let preventDefaultCalled = false;
        const event = new KeyboardEvent('keydown', {
          key: 'Enter',
          shiftKey: true,
          bubbles: true,
          cancelable: true,
        });

        // Override preventDefault so that it updates the test variable.
        Object.defineProperty(event, 'preventDefault', {
          value: () => {
            preventDefaultCalled = true;
          },
        });

        assertEquals(omniboxComposebox.getActiveElement(), inputElement);

        omniboxComposebox.$.composebox.dispatchEvent(event);

        // When input is focused shift + enter should create a new line
        // and not submit. It should also not call preventDefault
        // as that is called before submission.
        assertFalse(preventDefaultCalled);
      });

  test(
      'Enter prevents inserting a newline when focus is not in dropdown',
      () => {
        let preventDefaultCalled = false;
        const event = new KeyboardEvent('keydown', {
          key: 'Enter',
          shiftKey: false,
          bubbles: true,
          cancelable: true,
        });

        // Override preventDefault so that it updates the test variable.
        Object.defineProperty(event, 'preventDefault', {
          value: () => {
            preventDefaultCalled = true;
          },
        });

        assertNotEquals(
            omniboxComposebox.getDropdownElement(),
            omniboxComposebox.getActiveElement());

        omniboxComposebox.$.composebox.dispatchEvent(event);

        // Enter should try to submit (and call preventDefault) if focus is in
        // input.
        assertTrue(preventDefaultCalled);
      });

  test('Enter submits query when focus is in dropdown', () => {
    let preventDefaultCalled = false;
    const event = new KeyboardEvent('keydown', {
      key: 'Enter',
      bubbles: true,
      cancelable: true,
    });

    // Override preventDefault so that it updates the test variable.
    Object.defineProperty(event, 'preventDefault', {
      value: () => {
        preventDefaultCalled = true;
      },
    });

    const originalGetActiveElement = omniboxComposebox.getActiveElement;
    omniboxComposebox.getActiveElement = () =>
        omniboxComposebox.getDropdownElement();

    omniboxComposebox.$.composebox.dispatchEvent(event);

    // Enter in the dropdown should try to submit query (and call
    // preventDefault).
    assertTrue(preventDefaultCalled);

    omniboxComposebox.getActiveElement = originalGetActiveElement;
  });

  test('Dropdown is hidden when there are no results', async () => {
    // Initially hidden as there are no results.
    assertFalse(omniboxComposebox.showDropdown);
    assertTrue(omniboxComposebox.$.matches.hidden);

    // Set results with matches.
    const matches = [
      createSearchMatch({
        allowedToBeDefaultMatch: false,
      }),
    ];
    testProxy.page.autocompleteResultChanged(createAutocompleteResult({
      queryId: omniboxComposebox.activeQueryId,
      matches: matches,
    }));
    await testProxy.page.$.flushForTesting();
    await microtasksFinished();

    assertTrue(omniboxComposebox.showDropdown);
    assertFalse(omniboxComposebox.$.matches.hidden);

    // Set empty results.
    testProxy.page.autocompleteResultChanged(createAutocompleteResult({
      queryId: omniboxComposebox.activeQueryId,
      matches: [],
    }));
    await testProxy.page.$.flushForTesting();
    await microtasksFinished();

    assertFalse(omniboxComposebox.showDropdown);
    assertTrue(omniboxComposebox.$.matches.hidden);
  });

  test('Mojo callback router adds file context correctly', async () => {
    assertEquals(0, omniboxComposebox.attachedContext.size);
    const testToken = '12345678901234567890123456789012';
    const testFileInfo = {
      fileName: 'test_file.png',
      imageDataUrl: 'data:image/png;base64,sometestdata',
      mimeType: 'image/png',
      isDeletable: true,
      selectionTime: new Date(),
    };

    // Simulate Mojo Callback: Page interface callback router.
    testProxy.page.addFileContext(testToken, testFileInfo);
    await testProxy.page.$.flushForTesting();
    await microtasksFinished();

    // Verify it reached the map.
    assertEquals(1, omniboxComposebox.attachedContext.size);
    const addedFile = omniboxComposebox.attachedContext.get(testToken);
    assertTrue(!!addedFile);
    assertEquals('test_file.png', addedFile.name);
  });

  test('Tool chip renders when context menu is enabled', async () => {
    omniboxComposebox.contextMenuEnabled = true;
    omniboxComposebox.inToolMode = true;
    omniboxComposebox.setBaseSearchboxLayoutModeForTesting('');
    await microtasksFinished();

    const toolChip =
        omniboxComposebox.shadowRoot.querySelector('cr-composebox-tool-chip');

    assertTrue(!!toolChip);
  });

  test('Tool chip does not render when context menu is disabled', async () => {
    omniboxComposebox.contextMenuEnabled = false;
    omniboxComposebox.inToolMode = true;
    omniboxComposebox.setBaseSearchboxLayoutModeForTesting('');
    await microtasksFinished();

    const toolChip =
        omniboxComposebox.shadowRoot.querySelector('cr-composebox-tool-chip');

    assertFalse(!!toolChip);
  });

  test('Tool chip does not render when not in tool mode', async () => {
    omniboxComposebox.contextMenuEnabled = true;
    omniboxComposebox.inToolMode = false;
    omniboxComposebox.setBaseSearchboxLayoutModeForTesting('');
    await microtasksFinished();

    const toolChip =
        omniboxComposebox.shadowRoot.querySelector('cr-composebox-tool-chip');

    assertFalse(!!toolChip);
  });

  test('Tool chip does not render when in compact layout', async () => {
    omniboxComposebox.contextMenuEnabled = true;
    omniboxComposebox.inToolMode = true;
    omniboxComposebox.setBaseSearchboxLayoutModeForTesting('Compact');
    await microtasksFinished();

    const toolChip =
        omniboxComposebox.shadowRoot.querySelector('cr-composebox-tool-chip');

    assertFalse(!!toolChip);
  });

  test(
      'addSearchContext applies the tool and model of the context',
      async () => {
        omniboxComposebox.addSearchContext({
          input: '',
          attachments: [],
          toolMode: ToolMode.kDeepSearch,
          modelMode: ModelMode.kGeminiPro,
        });

        const recordedTool =
            await testProxy.handler.whenCalled('recordToolSelectionAction');
        assertEquals(ToolMode.kDeepSearch, recordedTool);
        const [activeTool, toolSetByAim] =
            await testProxy.handler.whenCalled('setActiveToolMode');
        assertEquals(ToolMode.kDeepSearch, activeTool);
        assertFalse(toolSetByAim);
        const recordedModel =
            await testProxy.handler.whenCalled('recordModelSelectionAction');
        assertEquals(ModelMode.kGeminiPro, recordedModel);
        const [activeModel, modelSetByAim] =
            await testProxy.handler.whenCalled('setActiveModelMode');
        assertEquals(ModelMode.kGeminiPro, activeModel);
        assertFalse(modelSetByAim);
      });

  test('addSearchContext leaves the tool and model unset by default', () => {
    omniboxComposebox.addSearchContext({
      input: 'query',
      attachments: [],
      toolMode: ToolMode.kUnspecified,
      modelMode: ModelMode.kUnspecified,
    });

    assertEquals(0, testProxy.handler.getCallCount('setActiveToolMode'));
    assertEquals(0, testProxy.handler.getCallCount('setActiveModelMode'));
  });

  test('Add File Attachment (Unimodal) via addSearchContext', async () => {
    const mockToken = 'mock-file-token';
    const context = {
      input: 'test unimodal',
      attachments: [{
        fileAttachment: {
          uuid: mockToken,
          name: 'test.pdf',
          mimeType: 'application/pdf',
          imageDataUrl: null,  // Non-image
          errorType: null,
          iconUrl: 'https://example.com/icon.png',
        },
      }],
      toolMode: 0,
      modelMode: 0,
    };
    // Mock queryAutocomplete on element to verify clearMatches=true.
    let clearMatchesPassed = false;
    omniboxComposebox.queryAutocomplete = (clearMatches?: boolean) => {
      assertEquals(true, clearMatches);
      clearMatchesPassed = true;
    };

    omniboxComposebox.addSearchContext(context);
    await microtasksFinished();

    assertEquals('test unimodal', omniboxComposebox.input);
    assertEquals(1, omniboxComposebox.attachedContext.size);
    const addedFile = omniboxComposebox.attachedContext.get(mockToken);
    assertTrue(!!addedFile);
    assertEquals('test.pdf', addedFile.name);
    assertEquals('application/pdf', addedFile.type);
    assertEquals(
        ContextUploadStatus.kNotUploaded,
        addedFile.status);  // Non-image starts as not uploaded.
    assertEquals('https://example.com/icon.png', addedFile.iconUrl);
    assertTrue(clearMatchesPassed);
  });

  test(
      'Add Drive image and video attachments omit visual sources', async () => {
        const photoToken = 'mock-drive-photo-token';
        const videoToken = 'mock-drive-video-token';
        const photoIconUrl =
            'https://drive-thirdparty.googleusercontent.com/16/type/image/jpeg';
        const videoIconUrl =
            'https://drive-thirdparty.googleusercontent.com/16/type/video/mp4';
        omniboxComposebox.addSearchContext({
          input: '',
          attachments: [
            {
              fileAttachment: {
                uuid: photoToken,
                name: 'photo.jpg',
                mimeType: 'image/jpeg',
                imageDataUrl: null,
                errorType: null,
                iconUrl: photoIconUrl,
              },
            },
            {
              fileAttachment: {
                uuid: videoToken,
                name: 'clip.mp4',
                mimeType: 'video/mp4',
                imageDataUrl: null,
                errorType: null,
                iconUrl: videoIconUrl,
              },
            },
          ],
          toolMode: 0,
          modelMode: 0,
        });
        await microtasksFinished();

        for (const [token, expectedIconUrl] of [
                 [photoToken, photoIconUrl],
                 [videoToken, videoIconUrl],
        ] as const) {
          const addedFile = omniboxComposebox.attachedContext.get(token);
          assertTrue(!!addedFile);
          assertEquals(null, addedFile.dataUrl);
          assertEquals(null, addedFile.objectUrl);
          assertEquals(expectedIconUrl, addedFile.iconUrl);
        }
      });

  test('Add Tab Attachment via addSearchContext', async () => {
    const mockToken = 'mock-tab-token';
    // Mock Mojo AddTabContext to resolve with mock token.
    testProxy.handler.setPromiseResolveFor('addTabContext', mockToken);
    const context = {
      input: '',
      attachments: [{
        tabAttachment: {
          tabId: 42,
          title: 'Google Search',
          url: 'https://google.com',
          source: TabAttachmentSource.kContextMenu,
        },
      }],
      toolMode: 0,
      modelMode: 0,
    };

    omniboxComposebox.addSearchContext(context as unknown as SearchContext);
    await microtasksFinished();
    await testProxy.handler.whenCalled('addTabContext');
    await microtasksFinished();

    const args = testProxy.handler.getArgs('addTabContext')[0];
    assertEquals(42, args[0]);
    assertFalse(args[1]);
    assertEquals(TabAttachmentSource.kContextMenu, args[2]);
    assertEquals(1, omniboxComposebox.attachedContext.size);
    const addedFile = omniboxComposebox.attachedContext.get(mockToken);
    assertTrue(!!addedFile);
    assertEquals('Google Search', addedFile.name);
    assertEquals('tab', addedFile.type);
    // The upload is still in flight at this point, so the tab reports
    // `kUploadStarted` rather than optimistically claiming success.
    assertEquals(ContextUploadStatus.kUploadStarted, addedFile.status);
    assertEquals(undefined, addedFile.singleTabType);
    // Verify tab ID mapping.
    assertTrue(omniboxComposebox.addedTabsIds.has(42));
    assertEquals(mockToken, omniboxComposebox.addedTabsIds.get(42));
  });

  test(
      'Add Tab Attachment via addSearchContext sets singleTabType when from ' +
          'single tab menu item',
      async () => {
        const currentTabToken = 'mock-current-tab-token';
        testProxy.handler.setPromiseResolveFor(
            'addTabContext', currentTabToken);
        omniboxComposebox.addSearchContext({
          input: '',
          attachments: [{
            tabAttachment: {
              tabId: 10,
              title: 'Current Tab',
              url: 'https://example.com/current',
              source: TabAttachmentSource.kContextMenu,
              fromSingleTabMenuItem: true,
              isActiveTab: true,
            },
          }],
          toolMode: 0,
          modelMode: 0,
        });
        await microtasksFinished();
        await testProxy.handler.whenCalled('addTabContext');
        await microtasksFinished();

        const currentTabFile =
            omniboxComposebox.attachedContext.get(currentTabToken);
        assertTrue(!!currentTabFile);
        assertEquals(SingleTabType.CURRENT_TAB, currentTabFile.singleTabType);

        testProxy.handler.resetResolver('addTabContext');
        const recentTabToken = 'mock-recent-tab-token';
        testProxy.handler.setPromiseResolveFor('addTabContext', recentTabToken);
        omniboxComposebox.addSearchContext({
          input: '',
          attachments: [{
            tabAttachment: {
              tabId: 20,
              title: 'Recent Tab',
              url: 'https://example.com/recent',
              source: TabAttachmentSource.kContextMenu,
              fromSingleTabMenuItem: true,
              isActiveTab: false,
            },
          }],
          toolMode: 0,
          modelMode: 0,
        });
        await microtasksFinished();
        await testProxy.handler.whenCalled('addTabContext');
        await microtasksFinished();

        const recentTabFile =
            omniboxComposebox.attachedContext.get(recentTabToken);
        assertTrue(!!recentTabFile);
        assertEquals(SingleTabType.RECENT_TAB, recentTabFile.singleTabType);
      });

  test('addSearchContext sets input and queries autocomplete', async () => {
    omniboxComposebox.searchboxNextEnabled = true;
    await microtasksFinished();

    const initialCallCount =
        testProxy.handler.getCallCount('queryAutocomplete');

    const context = {
      input: 'hello world',
      files: [],
      attachments: [],
      toolMode: 0,
      modelMode: 0,
    };
    omniboxComposebox.addSearchContext(context);
    await microtasksFinished();

    // Check that input and lastQueriedInput are set.
    assertEquals('hello world', omniboxComposebox.input);
    assertEquals('hello world', omniboxComposebox.lastQueriedInput);
    // Autocomplete should be queried.
    assertEquals(
        initialCallCount + 1,
        testProxy.handler.getCallCount('queryAutocomplete'));
  });

  test(
      'addSearchContext skips autocomplete query for an auto-added tab',
      async () => {
        const initialCallCount =
            testProxy.handler.getCallCount('queryAutocomplete');
        const context = {
          input: '',
          attachments: [{
            tabAttachment: {
              tabId: 42,
              title: 'Google',
              url: 'https://google.com',
              source: TabAttachmentSource.kAutoAdded,
            },
          }],
          toolMode: 0,
          modelMode: 0,
        };

        omniboxComposebox.addSearchContext(context as unknown as SearchContext);
        await microtasksFinished();

        // Verify query was SKIPPED
        assertEquals(
            initialCallCount,
            testProxy.handler.getCallCount('queryAutocomplete'));
      });

  test(
      'addSearchContext skips autocomplete query for a context menu tab',
      async () => {
        testProxy.handler.setPromiseResolveFor(
            'addTabContext', 'mock-tab-token');

        const initialCallCount =
            testProxy.handler.getCallCount('queryAutocomplete');
        const context = {
          input: '',
          attachments: [{
            tabAttachment: {
              tabId: 42,
              title: 'Google',
              url: 'https://google.com',
              source: TabAttachmentSource.kContextMenu,
            },
          }],
          toolMode: 0,
          modelMode: 0,
        };

        omniboxComposebox.addSearchContext(context as unknown as SearchContext);
        await microtasksFinished();

        // The tab's upload fetches the contextual suggestions itself, so
        // nothing is queried up front.
        assertEquals(
            initialCallCount,
            testProxy.handler.getCallCount('queryAutocomplete'));
      });

  test(
      'contextual suggestions animate in after a blocked zero state',
      async () => {
        const context = {
          input: '',
          attachments: [{
            tabAttachment: {
              tabId: 42,
              title: 'Google',
              url: 'https://google.com',
              source: TabAttachmentSource.kAutoAdded,
            },
          }],
          toolMode: 0,
          modelMode: 0,
        };
        omniboxComposebox.addSearchContext(context as unknown as SearchContext);
        await microtasksFinished();

        // The zero state query was skipped, so there is nothing to animate yet.
        assertFalse(omniboxComposebox.showDropdown);
        assertEquals(0, loadInAnimationCount());

        testProxy.page.autocompleteResultChanged(createAutocompleteResult({
          queryId: omniboxComposebox.activeQueryId,
          matches: [createSearchMatch({
            allowedToBeDefaultMatch: false,
          })],
        }));
        await testProxy.page.$.flushForTesting();
        await microtasksFinished();

        assertTrue(omniboxComposebox.showDropdown);
        assertNotEquals(0, loadInAnimationCount());
      });

  test(
      'contextual suggestions do not animate when the zero state query was' +
          ' not blocked',
      async () => {
        const initialCallCount =
            testProxy.handler.getCallCount('queryAutocomplete');
        const context = {
          input: '',
          attachments: [],
          toolMode: 0,
        };
        omniboxComposebox.addSearchContext(context as unknown as SearchContext);
        await microtasksFinished();

        // Without a tab the zero state query goes out right away.
        assertEquals(
            initialCallCount + 1,
            testProxy.handler.getCallCount('queryAutocomplete'));

        testProxy.page.autocompleteResultChanged(createAutocompleteResult({
          queryId: omniboxComposebox.activeQueryId,
          matches: [createSearchMatch({
            allowedToBeDefaultMatch: false,
          })],
        }));
        await testProxy.page.$.flushForTesting();
        await microtasksFinished();

        // Suggestions were never withheld, so the dropdown appearing is the
        // ordinary zero state and must not animate.
        assertTrue(omniboxComposebox.showDropdown);
        assertEquals(0, loadInAnimationCount());
      });

  test(
      'contextual suggestions do not animate when the context has input',
      async () => {
        const context = {
          input: 'query',
          attachments: [{
            tabAttachment: {
              tabId: 42,
              title: 'Google',
              url: 'https://google.com',
              source: TabAttachmentSource.kAutoAdded,
            },
          }],
          toolMode: 0,
          modelMode: 0,
        };
        omniboxComposebox.addSearchContext(context as unknown as SearchContext);
        await microtasksFinished();

        testProxy.page.autocompleteResultChanged(createAutocompleteResult({
          queryId: omniboxComposebox.activeQueryId,
          matches: [createSearchMatch({
            allowedToBeDefaultMatch: false,
          })],
        }));
        await testProxy.page.$.flushForTesting();
        await microtasksFinished();

        // The box opened with text in it, so it never was the empty zero state
        // that the animation expands from.
        assertTrue(omniboxComposebox.showDropdown);
        assertEquals(0, loadInAnimationCount());
      });

  test(
      'context menu tab queries once its upload is ready for suggest and' +
          ' animates the suggestions in',
      async () => {
        // Must be a well-formed token: it is sent over a real Mojo pipe below.
        const mockToken = '12345678901234567890123456789104';
        testProxy.handler.setPromiseResolveFor('addTabContext', mockToken);

        const initialCallCount =
            testProxy.handler.getCallCount('queryAutocomplete');
        const context = {
          input: '',
          attachments: [{
            tabAttachment: {
              tabId: 42,
              title: 'Google',
              url: 'https://google.com',
              source: TabAttachmentSource.kContextMenu,
            },
          }],
          toolMode: 0,
          modelMode: 0,
        };
        omniboxComposebox.addSearchContext(context as unknown as SearchContext);
        await testProxy.handler.whenCalled('addTabContext');
        await microtasksFinished();

        // Nothing is queried or shown while the upload is in flight.
        assertEquals(
            initialCallCount,
            testProxy.handler.getCallCount('queryAutocomplete'));
        assertFalse(omniboxComposebox.showDropdown);
        assertEquals(0, loadInAnimationCount());

        // The upload becoming ready for suggest triggers the one query.
        testProxy.page.onContextualInputStatusChanged(
            mockToken, ContextUploadStatus.kProcessingSuggestSignalsReady,
            null);
        await testProxy.page.$.flushForTesting();
        await microtasksFinished();
        assertEquals(
            initialCallCount + 1,
            testProxy.handler.getCallCount('queryAutocomplete'));

        testProxy.page.autocompleteResultChanged(createAutocompleteResult({
          queryId: omniboxComposebox.activeQueryId,
          matches: [createSearchMatch({
            allowedToBeDefaultMatch: false,
          })],
        }));
        await testProxy.page.$.flushForTesting();
        await microtasksFinished();

        assertTrue(omniboxComposebox.showDropdown);
        assertNotEquals(0, loadInAnimationCount());
      });

  test(
      'Carousel renders when files are present, hides when empty', async () => {
        assertFalse(omniboxComposebox.showFileCarousel);
        let carousel = omniboxComposebox.shadowRoot.querySelector(
            'cr-composebox-file-carousel');
        assertFalse(!!carousel);
        const mockToken = 'mock-file-token-2';
        const file = new ComposeboxFile(
            mockToken, 'test.png', 'image/png', InputType.kLensImage);
        omniboxComposebox.attachedContext.set(mockToken, file);

        omniboxComposebox.attachedContext =
            new Map(omniboxComposebox.attachedContext);  // Trigger Lit update
        await microtasksFinished();

        // Carousel should be visible.
        assertTrue(omniboxComposebox.showFileCarousel);
        carousel = omniboxComposebox.shadowRoot.querySelector(
            'cr-composebox-file-carousel');
        assertTrue(!!carousel);

        // Clear files.
        omniboxComposebox.attachedContext.clear();
        omniboxComposebox.attachedContext =
            new Map(omniboxComposebox.attachedContext);
        await microtasksFinished();

        // Carousel should be hidden.
        assertFalse(omniboxComposebox.showFileCarousel);
        carousel = omniboxComposebox.shadowRoot.querySelector(
            'cr-composebox-file-carousel');
        assertFalse(!!carousel);
      });

  test('Delete File Attachment', async () => {
    const mockToken = 'mock-delete-file-token';
    const file = new ComposeboxFile(
        mockToken, 'delete_me.pdf', 'pdf', InputType.kLensFile);
    omniboxComposebox.attachedContext.set(mockToken, file);
    omniboxComposebox.attachedContext =
        new Map(omniboxComposebox.attachedContext);
    await microtasksFinished();
    let queryAutocompleteCalled = false;
    let queryAutocompleteClearMatches = false;
    omniboxComposebox.queryAutocomplete = (clearMatches?: boolean) => {
      assertEquals(true, clearMatches);
      queryAutocompleteCalled = true;
      queryAutocompleteClearMatches = Boolean(clearMatches);
    };

    omniboxComposebox.deleteFile(mockToken, /*fromUserAction=*/ true);
    await microtasksFinished();

    assertFalse(omniboxComposebox.attachedContext.has(mockToken));
    const deleteArgs = testProxy.handler.getArgs('deleteContext')[0];
    assertEquals(mockToken, deleteArgs[0]);
    assertTrue(queryAutocompleteCalled);
    assertTrue(queryAutocompleteClearMatches);
  });

  test('Delete Tab Attachment clears index', async () => {
    const mockToken = 'mock-delete-tab-token';
    const file = new ComposeboxFile(
        mockToken, 'tab.html', 'tab', InputType.kBrowserTab, {tabId: 100});
    omniboxComposebox.attachedContext.set(mockToken, file);
    omniboxComposebox.addedTabsIds.set(100, mockToken);
    omniboxComposebox.attachedContext =
        new Map(omniboxComposebox.attachedContext);
    await microtasksFinished();

    omniboxComposebox.deleteFile(mockToken, /*fromUserAction=*/ true);
    await microtasksFinished();

    assertFalse(omniboxComposebox.attachedContext.has(mockToken));
    assertFalse(omniboxComposebox.addedTabsIds.has(100));
    const deleteArgs = testProxy.handler.getArgs('deleteContext')[0];
    assertEquals(mockToken, deleteArgs[0]);
  });

  test('Render Error Scrim on validation error', async () => {
    let scrim = omniboxComposebox.shadowRoot.querySelector('ntp-error-scrim');
    assertFalse(!!scrim);
    const composebox = omniboxComposebox.$.composebox;
    assertFalse(composebox.hasAttribute('inert'));

    omniboxComposebox.errorMessage = 'File size exceeds 100 MiB';
    await microtasksFinished();

    // Scrim should be visible.
    scrim = omniboxComposebox.shadowRoot.querySelector('ntp-error-scrim');
    assertTrue(!!scrim);
    assertEquals('File size exceeds 100 MiB', scrim.errorMessage);
    assertTrue(composebox.hasAttribute('inert'));

    // Dismiss error scrim.
    scrim.fire('dismiss-error-scrim');
    await microtasksFinished();

    // Error cleared.
    assertEquals('', omniboxComposebox.errorMessage);
    scrim = omniboxComposebox.shadowRoot.querySelector('ntp-error-scrim');
    assertFalse(!!scrim);
    assertFalse(composebox.hasAttribute('inert'));
  });

  test('Add Attachment with validation error fails', async () => {
    const mockToken = 'mock-validation-error-token';
    const context = {
      input: '',
      attachments: [{
        fileAttachment: {
          uuid: mockToken,
          name: 'huge.zip',
          mimeType: 'application/zip',
          imageDataUrl: null,
          errorType:
              ContextUploadErrorType
                  .kBrowserProcessingFileTooLargeError,  // Validation error.
          iconUrl: null,
        },
      }],
      toolMode: 0,
      modelMode: 0,
    };

    omniboxComposebox.addSearchContext(context);
    await microtasksFinished();

    assertFalse(omniboxComposebox.attachedContext.has(mockToken));
    // Verify errorMessage set (i18n lookup, will be blank in test if not
    // overridden but we verify the property is set to a string).
    assertTrue(omniboxComposebox.errorMessage.length > 0);
  });

  test(
      'Add Attachment with unsupported file type validation error fails',
      async () => {
        const mockToken = 'mock-unsupported-error-token';
        const context = {
          input: '',
          attachments: [{
            fileAttachment: {
              uuid: mockToken,
              name: 'test.txt',
              mimeType: 'text/plain',
              imageDataUrl: null,
              errorType: ContextUploadErrorType
                             .kBrowserProcessingUnsupportedFileTypeError,
              iconUrl: null,
            },
          }],
          toolMode: 0,
          modelMode: 0,
        };

        omniboxComposebox.i18n = (key: string) => {
          if (key === 'composeFileTypesAllowedError') {
            return 'Unsupported file type error';
          }
          return key;
        };

        omniboxComposebox.addSearchContext(context);
        await microtasksFinished();

        assertFalse(omniboxComposebox.attachedContext.has(mockToken));
        assertEquals(
            'Unsupported file type error', omniboxComposebox.errorMessage);
      });

  test('Carousel delete-file event triggers deletion', async () => {
    const mockToken = 'mock-delete-event-token';
    const file = new ComposeboxFile(
        mockToken, 'test.png', 'image/png', InputType.kLensImage);
    omniboxComposebox.attachedContext.set(mockToken, file);
    omniboxComposebox.attachedContext =
        new Map(omniboxComposebox.attachedContext);
    await microtasksFinished();
    const carousel = omniboxComposebox.shadowRoot.querySelector(
        'cr-composebox-file-carousel');
    assertTrue(!!carousel);
    let deleteFileCalled = false;
    const originalDeleteFile = omniboxComposebox.deleteFile;
    omniboxComposebox.deleteFile = (token, fromUserAction) => {
      assertEquals(mockToken, token);
      assertEquals(true, fromUserAction);
      deleteFileCalled = true;
      return null;
    };

    carousel.fire('delete-file', {uuid: mockToken, fromUserAction: true});

    assertTrue(deleteFileCalled);
    omniboxComposebox.deleteFile = originalDeleteFile;
  });

  test('addTabContextHandleCallback success adds tab to files', async () => {
    const testToken = 'mock-tab-token-101';
    testProxy.handler.setPromiseResolveFor('addTabContext', testToken);
    const tabUpload = {
      tabId: 101,
      title: 'Tab 101',
      url: 'https://tab101.com',
      delayUpload: false,
      origin: TabAttachmentSource.kOther,
    };

    await omniboxComposebox.addTabContextHandleCallback(tabUpload);
    await microtasksFinished();

    assertEquals(1, omniboxComposebox.attachedContext.size);
    const addedFile = omniboxComposebox.attachedContext.get(testToken);
    assertTrue(!!addedFile);
    assertEquals('Tab 101', addedFile.name);
    assertEquals(101, addedFile.tabId);
  });

  test(
      'addTabContextHandleCallback attaches tab that uploaded early',
      async () => {
        // Must be a well-formed token: it is sent over a real Mojo pipe below.
        const testToken = '12345678901234567890123456789102';
        testProxy.handler.setPromiseResolveFor('addTabContext', testToken);
        // The upload finishes before `addTabContext` resolves, so the status
        // arrives while the token is still unknown to the composebox.
        testProxy.page.onContextualInputStatusChanged(
            testToken, ContextUploadStatus.kUploadSuccessful, null);
        await testProxy.page.$.flushForTesting();

        await omniboxComposebox.addTabContextHandleCallback({
          tabId: 102,
          title: 'Tab 102',
          url: 'https://tab102.com',
          delayUpload: false,
          origin: TabAttachmentSource.kOther,
        });
        await omniboxComposebox.updateComplete;
        await microtasksFinished();

        const addedFile = omniboxComposebox.attachedContext.get(testToken);
        assertTrue(!!addedFile);
        assertEquals(ContextUploadStatus.kUploadSuccessful, addedFile.status);
        // The buffered status is consumed, so nothing is left pending.
        assertTrue(omniboxComposebox.fileUploadsComplete);
      });

  test(
      'addTabContextHandleCallback drops tab whose upload already failed',
      async () => {
        const testToken = '12345678901234567890123456789103';
        testProxy.handler.setPromiseResolveFor('addTabContext', testToken);
        // The upload fails before `addTabContext` resolves.
        testProxy.page.onContextualInputStatusChanged(
            testToken, ContextUploadStatus.kUploadFailed, null);
        await testProxy.page.$.flushForTesting();

        const attachment = await omniboxComposebox.addTabContextHandleCallback({
          tabId: 103,
          title: 'Tab 103',
          url: 'https://tab103.com',
          delayUpload: false,
          origin: TabAttachmentSource.kOther,
        });
        await omniboxComposebox.updateComplete;
        await microtasksFinished();

        // The failed upload must not be attached as if it had succeeded.
        assertEquals(null, attachment);
        assertEquals(0, omniboxComposebox.attachedContext.size);
        assertFalse(omniboxComposebox.addedTabsIds.has(103));
      });

  test(
      'statuses in flight for a tab the page deleted do not create a ghost',
      async () => {
        const testToken = '12345678901234567890123456789105';
        testProxy.handler.setPromiseResolveFor('addTabContext', testToken);

        await omniboxComposebox.addTabContextHandleCallback({
          tabId: 105,
          title: 'Tab 105',
          url: 'https://tab105.com',
          delayUpload: false,
          origin: TabAttachmentSource.kOther,
        });
        await omniboxComposebox.updateComplete;
        assertEquals(1, omniboxComposebox.attachedContext.size);

        // The page deletes the tab locally while the upload is still in flight
        // in the browser.
        omniboxComposebox.deleteFile(testToken, /*fromUserAction=*/ false);
        assertEquals(0, omniboxComposebox.attachedContext.size);

        // Statuses posted before `deleteContext` reaches the handler arrive on
        // the page pipe.
        for (const status
                 of [ContextUploadStatus.kProcessing,
                     ContextUploadStatus.kUploadStarted,
                     ContextUploadStatus.kUploadSuccessful]) {
          testProxy.page.onContextualInputStatusChanged(
              testToken, status, null);
        }
        await testProxy.page.$.flushForTesting();
        await omniboxComposebox.updateComplete;
        await microtasksFinished();

        assertEquals(0, omniboxComposebox.attachedContext.size);
        assertFalse(omniboxComposebox.showFileCarousel);
      });

  test(
      'statuses in flight after clearAllInputs do not create a ghost when ' +
          'switching to tool mode',
      async () => {
        const testToken = '12345678901234567890123456789106';
        testProxy.handler.setPromiseResolveFor('addTabContext', testToken);

        await omniboxComposebox.addTabContextHandleCallback({
          tabId: 106,
          title: 'Tab 106',
          url: 'https://tab106.com',
          delayUpload: false,
          origin: TabAttachmentSource.kAutoAdded,
        });
        await omniboxComposebox.updateComplete;
        assertEquals(1, omniboxComposebox.attachedContext.size);

        // Simulates AimAppElement.clearPopup_() -> resetSession() when the
        // popup closes/reopens to select Canvas or Create Images while the tab
        // upload is still in flight in ComposeboxQueryController.
        omniboxComposebox.clearAllInputs(
            /*querySubmitted=*/ false,
            /*shouldBlockAutoSuggestedTabs=*/ false);
        assertEquals(0, omniboxComposebox.attachedContext.size);

        // Switch to Canvas tool mode, which only allows images.
        testProxy.page.onInputStateChanged({
          ...createDefaultInputState(),
          activeTool: ToolMode.kCanvas,
          allowedInputTypes: [InputType.kLensImage],
        });
        await testProxy.page.$.flushForTesting();

        // Late statuses from the orphaned tab upload arrive on the page pipe.
        for (const status
                 of [ContextUploadStatus.kProcessingSuggestSignalsReady,
                     ContextUploadStatus.kUploadStarted,
                     ContextUploadStatus.kUploadSuccessful]) {
          testProxy.page.onContextualInputStatusChanged(
              testToken, status, null);
        }
        await testProxy.page.$.flushForTesting();
        await omniboxComposebox.updateComplete;
        await microtasksFinished();

        assertEquals(0, omniboxComposebox.attachedContext.size);
        assertFalse(omniboxComposebox.showFileCarousel);
      });

  test(
      'early upload status before addSearchContext hydrates file status',
      async () => {
        const testToken = '12345678901234567890123456789107';
        testProxy.page.onContextualInputStatusChanged(
            testToken, ContextUploadStatus.kProcessing, null);
        await testProxy.page.$.flushForTesting();
        await omniboxComposebox.updateComplete;

        // No placeholder chip is added before addSearchContext arrives.
        assertEquals(0, omniboxComposebox.attachedContext.size);

        omniboxComposebox.addSearchContext({
          input: '',
          attachments: [{
            fileAttachment: {
              uuid: testToken,
              name: 'photo.png',
              mimeType: 'image/png',
              imageDataUrl: 'data:image/png;base64,abc',
              errorType: null,
              iconUrl: null,
            },
          }],
          toolMode: 0,
          modelMode: 0,
        });
        await microtasksFinished();

        assertEquals(1, omniboxComposebox.attachedContext.size);
        assertEquals(
            ContextUploadStatus.kUploadStarted,
            omniboxComposebox.attachedContext.get(testToken)?.status);
      });

  test(
      'early upload failure before addSearchContext does not attach the file',
      async () => {
        omniboxComposebox.i18n = (key: string) => key;
        const testToken = '12345678901234567890123456789108';
        for (const status
                 of [ContextUploadStatus.kProcessing,
                     ContextUploadStatus.kUploadFailed]) {
          testProxy.page.onContextualInputStatusChanged(
              testToken, status, null);
        }
        await testProxy.page.$.flushForTesting();
        await omniboxComposebox.updateComplete;

        omniboxComposebox.addSearchContext({
          input: '',
          attachments: [{
            fileAttachment: {
              uuid: testToken,
              name: 'doc.pdf',
              mimeType: 'application/pdf',
              imageDataUrl: null,
              errorType: null,
              iconUrl: null,
            },
          }],
          toolMode: 0,
          modelMode: 0,
        });
        await microtasksFinished();

        assertEquals(0, omniboxComposebox.attachedContext.size);
        assertTrue(omniboxComposebox.fileUploadsComplete);
        assertEquals(
            'composeboxFileUploadFailed', omniboxComposebox.errorMessage);
        assertEquals(1, testProxy.handler.getCallCount('deleteContext'));
      });

  test('addTabContextHandleCallback failure sets errorMessage', async () => {
    testProxy.handler.setPromiseRejectFor(
        'addTabContext',
        ContextUploadErrorType.kBrowserProcessingFileTooLargeError);
    const tabUpload = {
      tabId: 101,
      title: 'Tab 101',
      url: 'https://tab101.com',
      delayUpload: false,
      origin: TabAttachmentSource.kOther,
    };
    // Mock i18n for the error key.
    omniboxComposebox.i18n = (key: string) => {
      if (key === 'composeboxFileUploadInvalidTooLarge') {
        return 'File too large error';
      }
      return key;
    };

    await omniboxComposebox.addTabContextHandleCallback(tabUpload);
    await microtasksFinished();

    assertEquals(0, omniboxComposebox.attachedContext.size);
    assertEquals('File too large error', omniboxComposebox.errorMessage);
  });

  test(
      'submit button is rendered in TallBottomContext with valid input',
      async () => {
        omniboxComposebox.searchboxNextEnabled = true;
        omniboxComposebox.setBaseSearchboxLayoutModeForTesting(
            'TallBottomContext');
        omniboxComposebox.input = 'test';
        await omniboxComposebox.updateComplete;
        await microtasksFinished();

        const composeboxSubmit =
            omniboxComposebox.shadowRoot.querySelector('cr-composebox-submit');

        assertTrue(!!composeboxSubmit);
      });

  test(
      'submit button is not rendered when searchboxNextEnabled is false',
      async () => {
        omniboxComposebox.searchboxNextEnabled = false;
        omniboxComposebox.setBaseSearchboxLayoutModeForTesting(
            'TallBottomContext');
        omniboxComposebox.input = 'test';
        await omniboxComposebox.updateComplete;
        await microtasksFinished();

        const composeboxSubmit =
            omniboxComposebox.shadowRoot.querySelector('cr-composebox-submit');

        assertFalse(!!composeboxSubmit);
      });

  test(
      'submit button is not rendered when layout is not TallBottomContext',
      async () => {
        omniboxComposebox.searchboxNextEnabled = true;
        omniboxComposebox.setBaseSearchboxLayoutModeForTesting('Compact');
        omniboxComposebox.input = 'test';
        await omniboxComposebox.updateComplete;
        await microtasksFinished();

        const composeboxSubmit =
            omniboxComposebox.shadowRoot.querySelector('cr-composebox-submit');

        assertFalse(!!composeboxSubmit);
      });

  test(
      'submit button is not rendered when there is no input text', async () => {
        omniboxComposebox.searchboxNextEnabled = true;
        omniboxComposebox.setBaseSearchboxLayoutModeForTesting(
            'TallBottomContext');
        omniboxComposebox.input = '';
        await omniboxComposebox.updateComplete;
        await microtasksFinished();

        const composeboxSubmit =
            omniboxComposebox.shadowRoot.querySelector('cr-composebox-submit');

        assertFalse(!!composeboxSubmit);
      });

  test('submit button click leads to handler called', async () => {
    omniboxComposebox.searchboxNextEnabled = true;
    omniboxComposebox.setBaseSearchboxLayoutModeForTesting('TallBottomContext');
    omniboxComposebox.input = 'test';
    omniboxComposebox.lastQueriedInput = 'test';
    await omniboxComposebox.updateComplete;
    await microtasksFinished();
    const matches = [createSearchMatch({allowedToBeDefaultMatch: true})];
    testProxy.page.autocompleteResultChanged(createAutocompleteResult({
      queryId: omniboxComposebox.activeQueryId,
      input: 'test',
      matches,
    }));
    await testProxy.page.$.flushForTesting();
    await microtasksFinished();

    // When the submit button is clicked.
    const composeboxSubmit =
        omniboxComposebox.shadowRoot.querySelector('cr-composebox-submit');
    const submitContainer = composeboxSubmit!.$.submitContainer;
    submitContainer.click();
    await microtasksFinished();

    // Then openAutocompleteMatch is called.
    assertEquals(1, testProxy.handler.getCallCount('openAutocompleteMatch'));
  });

  test(
      'submit button is disabled when file does not support unimodal and input is empty',
      async () => {
        // Given a file that does not support unimodal and empty input.
        omniboxComposebox.searchboxNextEnabled = true;
        omniboxComposebox.setBaseSearchboxLayoutModeForTesting(
            'TallBottomContext');
        const mockToken = 'mock-file-token';
        const file = new ComposeboxFile(
            mockToken, 'test.png', 'image/png', InputType.kLensImage,
            {supportsUnimodal: false});

        omniboxComposebox.attachedContext.set(mockToken, file);
        omniboxComposebox.attachedContext =
            new Map(omniboxComposebox.attachedContext);
        omniboxComposebox.input = '';
        await omniboxComposebox.updateComplete;
        await microtasksFinished();

        const composeboxSubmit =
            omniboxComposebox.shadowRoot.querySelector('cr-composebox-submit');
        assertTrue(composeboxSubmit!.hasAttribute('disabled'));
      });

  test(
      'submit button click leads to submitQuery called when no match selected',
      async () => {
        omniboxComposebox.searchboxNextEnabled = true;
        omniboxComposebox.setBaseSearchboxLayoutModeForTesting(
            'TallBottomContext');
        omniboxComposebox.input = 'test query';
        await omniboxComposebox.updateComplete;
        await microtasksFinished();
        omniboxComposebox.selectedMatchIndex = -1;
        await microtasksFinished();

        const composeboxSubmit =
            omniboxComposebox.shadowRoot.querySelector('cr-composebox-submit');
        const submitContainer = composeboxSubmit!.$.submitContainer;
        submitContainer.click();
        await microtasksFinished();

        assertEquals(1, testProxy.handler.getCallCount('submitQuery'));
        const args = testProxy.handler.getArgs('submitQuery')[0];
        assertEquals('test query', args[0]);
      });

  test('submit button is disabled during file upload', async () => {
    omniboxComposebox.searchboxNextEnabled = true;
    omniboxComposebox.setBaseSearchboxLayoutModeForTesting('TallBottomContext');
    omniboxComposebox.input = 'test';
    await omniboxComposebox.updateComplete;
    await microtasksFinished();
    const testToken = '12345678901234567890123456789012';
    const testFileInfo = {
      fileName: 'test_file.pdf',
      mimeType: 'application/pdf',
      imageDataUrl: null,
      isDeletable: true,
      selectionTime: new Date(),
    };

    testProxy.page.addFileContext(testToken, testFileInfo);
    await testProxy.page.$.flushForTesting();
    await microtasksFinished();

    const composeboxSubmit =
        omniboxComposebox.shadowRoot.querySelector('cr-composebox-submit');
    assertTrue(composeboxSubmit!.hasAttribute('disabled'));
  });

  test(
      'clicking submit button after file upload succeeds calls handler',
      async () => {
        omniboxComposebox.searchboxNextEnabled = true;
        omniboxComposebox.setBaseSearchboxLayoutModeForTesting(
            'TallBottomContext');
        omniboxComposebox.input = 'test';
        await omniboxComposebox.updateComplete;
        await microtasksFinished();
        const testToken = '12345678901234567890123456789012';
        const testFileInfo = {
          fileName: 'test_file.pdf',
          mimeType: 'application/pdf',
          imageDataUrl: null,
          isDeletable: true,
          selectionTime: new Date(),
        };

        testProxy.page.addFileContext(testToken, testFileInfo);
        await testProxy.page.$.flushForTesting();
        await microtasksFinished();
        testProxy.page.onContextualInputStatusChanged(
            testToken, ContextUploadStatus.kUploadSuccessful, null);
        await testProxy.page.$.flushForTesting();
        await omniboxComposebox.updateComplete;
        await microtasksFinished();

        // When the submit button is clicked.
        const composeboxSubmit =
            omniboxComposebox.shadowRoot.querySelector('cr-composebox-submit');
        assertFalse(composeboxSubmit!.hasAttribute('disabled'));
        const submitContainer = composeboxSubmit!.$.submitContainer;
        submitContainer.click();
        await microtasksFinished();

        // Then submitQuery is called.
        assertEquals(1, testProxy.handler.getCallCount('submitQuery'));
      });

  test(
      'submit disabled when tool is Deep Search (default entrypoint)',
      async () => {
        omniboxComposebox.searchboxNextEnabled = true;
        omniboxComposebox.setBaseSearchboxLayoutModeForTesting(
            'TallBottomContext');
        omniboxComposebox.entrypointName = 'Omnibox';
        await omniboxComposebox.updateComplete;
        await microtasksFinished();
        assertFalse(omniboxComposebox.submitEnabled);
        assertFalse(omniboxComposebox.canSubmitFilesAndInput);

        // Change tool to Deep Search.
        const inputState = {
          allowedModels: [],
          allowedTools: [ToolMode.kDeepSearch],
          allowedInputTypes: [],
          activeModel: 0,
          activeTool: ToolMode.kDeepSearch,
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
          willFulfillInAim: true,
        };
        testProxy.page.onInputStateChanged(inputState);
        await testProxy.page.$.flushForTesting();
        await omniboxComposebox.updateComplete;
        await microtasksFinished();

        // Submit should still be disabled because entrypoint is not
        // ContextualTasks, and input is empty.
        assertFalse(omniboxComposebox.submitEnabled);
        assertFalse(omniboxComposebox.canSubmitFilesAndInput);

        // Try to submit via Enter key.
        const enterEvent = new KeyboardEvent('keydown', {
          key: 'Enter',
          bubbles: true,
          cancelable: true,
          composed: true,
        });
        omniboxComposebox.$.composebox.dispatchEvent(enterEvent);
        await microtasksFinished();

        assertEquals(0, testProxy.handler.getCallCount('submitQuery'));
      });

  test('Cancel button closes composebox when there is no content', async () => {
    omniboxComposebox.input = '';
    omniboxComposebox.attachedContext.clear();
    omniboxComposebox.attachedContext =
        new Map(omniboxComposebox.attachedContext);
    await microtasksFinished();
    omniboxComposebox.suggestInventory = SuggestInventory.kTravel;
    assertEquals(SuggestInventory.kTravel, omniboxComposebox.suggestInventory);

    let closeEventFired = false;
    omniboxComposebox.addEventListener('close-composebox', () => {
      closeEventFired = true;
    });

    const cancelIcon =
        omniboxComposebox.getInputElement()
            .shadowRoot.querySelector<HTMLElement>('#cancelIcon')!;
    cancelIcon.click();
    await microtasksFinished();

    assertTrue(closeEventFired);
    assertEquals(1, testProxy.handler.getCallCount('clearFiles'));
    assertEquals(null, omniboxComposebox.suggestInventory);
  });

  test('Cancel button clears input text when there is text', async () => {
    omniboxComposebox.input = 'some text';
    await microtasksFinished();
    let closeEventFired = false;
    omniboxComposebox.addEventListener('close-composebox', () => {
      closeEventFired = true;
    });

    const cancelIcon =
        omniboxComposebox.getInputElement()
            .shadowRoot.querySelector<HTMLElement>('#cancelIcon')!;
    cancelIcon.click();
    await microtasksFinished();

    assertEquals('', omniboxComposebox.input);
    assertEquals(1, testProxy.handler.getCallCount('clearFiles'));
    assertFalse(closeEventFired);
  });

  test('Cancel button clears files when there are files', async () => {
    const mockToken = 'mock-file-token';
    const file = new ComposeboxFile(
        mockToken, 'test.png', 'image/png', InputType.kLensImage);
    omniboxComposebox.attachedContext.set(mockToken, file);
    omniboxComposebox.attachedContext =
        new Map(omniboxComposebox.attachedContext);
    await microtasksFinished();
    let closeEventFired = false;
    omniboxComposebox.addEventListener('close-composebox', () => {
      closeEventFired = true;
    });

    const cancelIcon =
        omniboxComposebox.getInputElement()
            .shadowRoot.querySelector<HTMLElement>('#cancelIcon')!;
    cancelIcon.click();
    await microtasksFinished();

    assertEquals(0, omniboxComposebox.attachedContext.size);
    assertEquals(1, testProxy.handler.getCallCount('clearFiles'));
    assertFalse(closeEventFired);
  });

  test('Cancel button resets active tool when in tool mode', async () => {
    const inputState = {
      allowedModels: [],
      allowedTools: [ToolMode.kDeepSearch],
      allowedInputTypes: [],
      activeModel: 0,
      activeTool: ToolMode.kDeepSearch,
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
      willFulfillInAim: true,
    };
    testProxy.page.onInputStateChanged(inputState);
    await testProxy.page.$.flushForTesting();
    await omniboxComposebox.updateComplete;
    await microtasksFinished();
    let closeEventFired = false;
    omniboxComposebox.addEventListener('close-composebox', () => {
      closeEventFired = true;
    });

    const cancelIcon =
        omniboxComposebox.getInputElement()
            .shadowRoot.querySelector<HTMLElement>('#cancelIcon')!;
    cancelIcon.click();
    await microtasksFinished();

    const [activeTool] =
        await testProxy.handler.whenCalled('setActiveToolMode');
    assertEquals(ToolMode.kUnspecified, activeTool);
    assertFalse(closeEventFired);
  });

  test(
      'Voice search components render when showVoiceSearch is true and supported',
      async () => {
        const windowProxy = TestMock.fromClass(WindowProxy);
        windowProxy.setResultFor('hasWebkitSpeechRecognition', true);
        windowProxy.setResultMapperFor('createSpeechRecognition', () => {
          const mock = new EventTarget();
          const speechMock = mock as unknown as SpeechRecognition;
          speechMock.abort = () => {};
          speechMock.start = () => {};
          speechMock.stop = () => {};
          return speechMock;
        });
        windowProxy.setResultMapperFor(
            'matchMedia', (query: string) => window.matchMedia(query));
        WindowProxy.setInstance(windowProxy);
        testProxy.handler.setPromiseResolveFor('getPageClassification', {
          metricSource: 'NTP_OMNIBOX_COMPOSEBOX',
        });

        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        omniboxComposebox = document.createElement('cr-omnibox-composebox');
        omniboxComposebox.showVoiceSearch = true;
        document.body.appendChild(omniboxComposebox);
        await omniboxComposebox.updateComplete;

        const voiceSearchOverlay = omniboxComposebox.shadowRoot.querySelector(
            'cr-composebox-voice-search');
        assertTrue(!!voiceSearchOverlay);
        const voiceSearchButton =
            omniboxComposebox.shadowRoot.querySelector('#voiceSearchButton');
        assertTrue(!!voiceSearchButton);
      });

  test(
      'Voice search components do not render when showVoiceSearch is false',
      async () => {
        const windowProxy = TestMock.fromClass(WindowProxy);
        windowProxy.setResultFor('hasWebkitSpeechRecognition', true);
        windowProxy.setResultMapperFor('createSpeechRecognition', () => {
          const mock = new EventTarget();
          const speechMock = mock as unknown as SpeechRecognition;
          speechMock.abort = () => {};
          speechMock.start = () => {};
          speechMock.stop = () => {};
          return speechMock;
        });
        windowProxy.setResultMapperFor(
            'matchMedia', (query: string) => window.matchMedia(query));
        WindowProxy.setInstance(windowProxy);
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        omniboxComposebox = document.createElement('cr-omnibox-composebox');
        omniboxComposebox.showVoiceSearch = false;

        document.body.appendChild(omniboxComposebox);
        await omniboxComposebox.updateComplete;

        const voiceSearchOverlay = omniboxComposebox.shadowRoot.querySelector(
            'cr-composebox-voice-search');
        assertFalse(!!voiceSearchOverlay);
        const voiceSearchButton =
            omniboxComposebox.shadowRoot.querySelector('#voiceSearchButton');
        assertFalse(!!voiceSearchButton);
      });

  test(
      'voice permission changed updates cr-composebox-voice-search class and hides bottomActions',
      async () => {
        const windowProxy = TestMock.fromClass(WindowProxy);
        windowProxy.setResultFor('hasWebkitSpeechRecognition', true);
        windowProxy.setResultMapperFor('createSpeechRecognition', () => {
          const mock = new EventTarget();
          const speechMock = mock as unknown as SpeechRecognition;
          speechMock.abort = () => {};
          speechMock.start = () => {};
          speechMock.stop = () => {};
          return speechMock;
        });
        windowProxy.setResultMapperFor(
            'matchMedia', (query: string) => window.matchMedia(query));
        WindowProxy.setInstance(windowProxy);
        testProxy.handler.setPromiseResolveFor('getPageClassification', {
          metricSource: 'NTP_OMNIBOX_COMPOSEBOX',
        });
        loadTimeData.overrideValues({
          voiceSearchCoherenceComposeboxesEnabled: true,
        });
        // Recreate omniboxComposebox so updated loadTimeData and WindowProxy
        // mock take effect.
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        omniboxComposebox = document.createElement('cr-omnibox-composebox');
        omniboxComposebox.showVoiceSearch = true;
        document.body.appendChild(omniboxComposebox);
        await omniboxComposebox.updateComplete;

        const voiceSearchOverlay = omniboxComposebox.shadowRoot.querySelector(
            'cr-composebox-voice-search');
        assertTrue(!!voiceSearchOverlay);
        // Inject style to disable transitions for instant opacity evaluation.
        const style = document.createElement('style');
        style.textContent =
            '* { transition: none !important; animation: none !important; }';
        voiceSearchOverlay.shadowRoot.appendChild(style);
        const bottomActions =
            voiceSearchOverlay.shadowRoot.querySelector('#bottomActions');
        assertTrue(!!bottomActions);
        // Verify that the bottom actions are initially visible (opacity 1).
        assertEquals('1', window.getComputedStyle(bottomActions).opacity);

        // Simulate voice permission prompt opening.
        omniboxComposebox.onVoicePermissionChanged(
            new CustomEvent('voice-permission-changed', {
              detail: {
                isOpened: true,
                height: 100,
                width: 200,
              },
            }));
        await voiceSearchOverlay.updateComplete;

        assertTrue(
            voiceSearchOverlay.classList.contains('permission-prompt-showing'));
        assertEquals('none', window.getComputedStyle(bottomActions).display);
      });

  test(
      'voice permission changed updates search-animated-glow class and hides audio-wave',
      async () => {
        const windowProxy = TestMock.fromClass(WindowProxy);
        windowProxy.setResultFor('hasWebkitSpeechRecognition', true);
        windowProxy.setResultMapperFor('createSpeechRecognition', () => {
          const mock = new EventTarget();
          const speechMock = mock as unknown as SpeechRecognition;
          speechMock.abort = () => {};
          speechMock.start = () => {};
          speechMock.stop = () => {};
          return speechMock;
        });
        windowProxy.setResultMapperFor(
            'matchMedia', (query: string) => window.matchMedia(query));
        WindowProxy.setInstance(windowProxy);
        testProxy.handler.setPromiseResolveFor('getPageClassification', {
          metricSource: 'NTP_OMNIBOX_COMPOSEBOX',
        });

        loadTimeData.overrideValues({
          voiceSearchCoherenceComposeboxesEnabled: false,
        });

        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        omniboxComposebox = document.createElement('cr-omnibox-composebox');
        omniboxComposebox.showVoiceSearch = true;
        // The element turns the voice animation off when voice coherence is
        // disabled; this test is about the legacy audio-wave animation.
        omniboxComposebox.disableVoiceSearchAnimation = false;
        document.body.appendChild(omniboxComposebox);
        await omniboxComposebox.updateComplete;

        const glow =
            omniboxComposebox.shadowRoot.querySelector('search-animated-glow');
        assertTrue(!!glow);

        // Inject style to disable transitions for instant opacity evaluation.
        const style = document.createElement('style');
        style.textContent =
            '* { transition: none !important; animation: none !important; }';
        glow.shadowRoot.appendChild(style);

        // Make sure it is listening so the audio element becomes visible
        // (opacity 1).
        omniboxComposebox.isListening = true;
        await omniboxComposebox.updateComplete;
        await glow.updateComplete;

        assertTrue(glow.isListening, 'glow.isListening should be true');
        assertTrue(
            glow.hasAttribute('is-listening'),
            'glow should have is-listening attribute');

        const audioWave = glow.shadowRoot.querySelector('audio-wave');
        assertTrue(!!audioWave);
        assertEquals('1', window.getComputedStyle(audioWave).opacity);

        // Simulate voice permission prompt opening.
        omniboxComposebox.onVoicePermissionChanged(
            new CustomEvent('voice-permission-changed', {
              detail: {
                isOpened: true,
                height: 100,
                width: 200,
              },
            }));
        await omniboxComposebox.updateComplete;

        // Verify the class was added and opacity turned to 0.
        assertTrue(glow.classList.contains('permission-prompt-showing'));
        assertEquals('0', window.getComputedStyle(audioWave).opacity);
      });

  test(
      'voice permission changed updates search-animated-glow class and hides recording-wave',
      async () => {
        const windowProxy = TestMock.fromClass(WindowProxy);
        windowProxy.setResultFor('hasWebkitSpeechRecognition', true);
        windowProxy.setResultMapperFor('createSpeechRecognition', () => {
          const mock = new EventTarget();
          const speechMock = mock as unknown as SpeechRecognition;
          speechMock.abort = () => {};
          speechMock.start = () => {};
          speechMock.stop = () => {};
          return speechMock;
        });
        windowProxy.setResultMapperFor(
            'matchMedia', (query: string) => window.matchMedia(query));
        WindowProxy.setInstance(windowProxy);
        testProxy.handler.setPromiseResolveFor('getPageClassification', {
          metricSource: 'NTP_OMNIBOX_COMPOSEBOX',
        });

        loadTimeData.overrideValues({
          voiceSearchCoherenceComposeboxesEnabled: true,
        });

        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        omniboxComposebox = document.createElement('cr-omnibox-composebox');
        omniboxComposebox.showVoiceSearch = true;
        document.body.appendChild(omniboxComposebox);
        await omniboxComposebox.updateComplete;

        const glow =
            omniboxComposebox.shadowRoot.querySelector('search-animated-glow');
        assertTrue(!!glow);

        // Inject style to disable transitions for instant opacity evaluation.
        const style = document.createElement('style');
        style.textContent =
            '* { transition: none !important; animation: none !important; }';
        glow.shadowRoot.appendChild(style);

        // Make sure it is listening so the audio element becomes visible
        // (opacity 1)
        omniboxComposebox.isListening = true;
        await omniboxComposebox.updateComplete;
        await glow.updateComplete;

        assertTrue(glow.isListening, 'glow.isListening should be true');
        assertTrue(
            glow.hasAttribute('is-listening'),
            'glow should have is-listening attribute');

        const recordingWave = glow.shadowRoot.querySelector('recording-wave');
        assertTrue(!!recordingWave);
        assertEquals('1', window.getComputedStyle(recordingWave).opacity);

        // Simulate voice permission prompt opening.
        omniboxComposebox.onVoicePermissionChanged(
            new CustomEvent('voice-permission-changed', {
              detail: {
                isOpened: true,
                height: 100,
                width: 200,
              },
            }));
        await omniboxComposebox.updateComplete;

        // Verify the class was added and opacity turned to 0.
        assertTrue(glow.classList.contains('permission-prompt-showing'));
        assertEquals('0', window.getComputedStyle(recordingWave).opacity);
      });

  test('suggestion activity link triggers navigation', async () => {
    // Mock results to show the link.
    const matches = [createSearchMatch()];
    testProxy.page.autocompleteResultChanged(createAutocompleteResult({
      queryId: omniboxComposebox.activeQueryId,
      matches: matches,
      showAimActivityLink: true,
    }));
    await testProxy.page.$.flushForTesting();
    await microtasksFinished();
    await omniboxComposebox.updateComplete;

    const suggestionActivity =
        omniboxComposebox.shadowRoot.querySelector('#suggestionActivity');
    assertTrue(!!suggestionActivity);
    const localizedLink = suggestionActivity.querySelector('localized-link');
    assertTrue(!!localizedLink);

    const testUrl = 'about:blank?activity';
    // Simulate the event fired by localized-link.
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

    const url = await mockPageHandler.whenCalled('navigateUrl');
    assertEquals(testUrl, url);
    assertTrue(preventDefaultCalled);
  });

  test(
      'suggestion activity link hidden when suggestions are non canned',
      async () => {
        const matches = [createSearchMatch()];
        testProxy.page.autocompleteResultChanged(createAutocompleteResult({
          queryId: omniboxComposebox.activeQueryId,
          matches: matches,
          showAimActivityLink: false,
        }));
        await testProxy.page.$.flushForTesting();
        await microtasksFinished();
        await omniboxComposebox.updateComplete;

        const suggestionActivity =
            omniboxComposebox.shadowRoot.querySelector('#suggestionActivity');
        assertFalse(!!suggestionActivity);
      });

  test('suggestion activity link hidden once the user types', async () => {
    testProxy.page.autocompleteResultChanged(createAutocompleteResult({
      queryId: omniboxComposebox.activeQueryId,
      matches: [createSearchMatch()],
      showAimActivityLink: true,
    }));
    await testProxy.page.$.flushForTesting();
    await microtasksFinished();
    await omniboxComposebox.updateComplete;
    assertTrue(
        !!omniboxComposebox.shadowRoot.querySelector('#suggestionActivity'));

    omniboxComposebox.input = 'test';
    await omniboxComposebox.updateComplete;
    assertFalse(
        !!omniboxComposebox.shadowRoot.querySelector('#suggestionActivity'));
  });

  function createDragEvent(type: string, files: File[]): DragEvent {
    const event = new DragEvent(type, {
      bubbles: true,
      cancelable: true,
      composed: true,
    });

    const mockDataTransfer = {
      files: files,
      types: ['Files', 'text/plain'],
      items: files.map(f => {
        return {
          kind: 'file',
          type: f.type,
          getAsFile: () => f,
        };
      }),
      effectAllowed: 'all',
      dropEffect: 'copy',
      getData: () => '',
    };

    Object.defineProperty(event, 'dataTransfer', {
      value: mockDataTransfer,
    });
    return event;
  }

  async function dispatchDragAndDropEvent(hostElement: Element, files: File[]) {
    const shadowRoot = hostElement.shadowRoot;
    assertTrue(!!shadowRoot);
    if (!shadowRoot) {
      return;
    }
    const dropZone = shadowRoot.querySelector('#composebox');

    if (!dropZone) {
      throw new Error(
          'dispatchDragAndDropEvent: #composebox drop zone not rendered.');
    }

    const enterEvent = createDragEvent('dragenter', files);
    dropZone.dispatchEvent(enterEvent);
    await microtasksFinished();

    const overEvent = createDragEvent('dragover', files);
    dropZone.dispatchEvent(overEvent);
    await microtasksFinished();

    const dropEvent = createDragEvent('drop', files);
    dropZone.dispatchEvent(dropEvent);
    await microtasksFinished();
  }

  suite('DragAndDrop', () => {
    setup(async () => {
      loadTimeData.overrideValues({
        'composeboxContextDragAndDropEnabled': true,
        'composeboxFileMaxCount': 4,
        'composeboxFileMaxSize': 10000000,
        'lensSendRawFileMediaTypesEnabled': false,
      });

      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      omniboxComposebox = document.createElement('cr-omnibox-composebox');
      document.body.appendChild(omniboxComposebox);
      await omniboxComposebox.updateComplete;
    });

    test('sets is-dragging-file attribute on dragenter', async () => {
      const dropZone = omniboxComposebox.$.composebox;

      assertFalse(omniboxComposebox.hasAttribute('is-dragging-file'));

      dropZone.dispatchEvent(new DragEvent('dragenter', {
        bubbles: true,
        composed: true,
      }));
      await microtasksFinished();

      assertTrue(omniboxComposebox.hasAttribute('is-dragging-file'));
      assertEquals(
          GlowAnimationState.DRAGGING, omniboxComposebox.animationState);
    });

    test('removes is-dragging-file attribute on dragleave', async () => {
      const dropZone = omniboxComposebox.$.composebox;

      omniboxComposebox.animationState = GlowAnimationState.DRAGGING;
      dropZone.dispatchEvent(new DragEvent('dragenter', {
        bubbles: true,
        composed: true,
      }));
      dropZone.dispatchEvent(new DragEvent('dragleave', {
        bubbles: true,
        composed: true,
      }));
      await microtasksFinished();

      assertFalse(omniboxComposebox.hasAttribute('is-dragging-file'));
      assertEquals(GlowAnimationState.NONE, omniboxComposebox.animationState);
    });

    test('accepts a dropped file and adds it to the carousel', async () => {
      const sharedToken = '12345678123412341234123456789ABC';
      testProxy.handler.setPromiseResolveFor('addFileContext', sharedToken);

      const file = new File(['content'], 'foo.pdf', {type: 'application/pdf'});
      await dispatchDragAndDropEvent(omniboxComposebox, [file]);

      await testProxy.handler.whenCalled('addFileContext');
      assertEquals(1, testProxy.handler.getCallCount('addFileContext'));
      assertFalse(omniboxComposebox.hasAttribute('is-dragging-file'));

      // Simulate backend callback to render file
      const testFileInfo = {
        fileName: 'foo.pdf',
        imageDataUrl: null,
        mimeType: 'application/pdf',
        isDeletable: true,
        selectionTime: new Date(),
      };
      testProxy.page.addFileContext(sharedToken, testFileInfo);
      await testProxy.page.$.flushForTesting();
      await microtasksFinished();
      await omniboxComposebox.updateComplete;

      const carousel: ComposeboxFileCarouselElement|null =
          omniboxComposebox.shadowRoot.querySelector(
              'cr-composebox-file-carousel');

      assertTrue(!!carousel, 'Carousel should render');

      const carouselFiles = carousel.files;
      assertEquals(1, carouselFiles.length);
      assertEquals('foo.pdf', carouselFiles[0]!.name);
    });

    test('does not accept a dropped file that is too large', async () => {
      const sampleFileMaxSize = 10;  // bytes
      loadTimeData.overrideValues({'composeboxFileMaxSize': sampleFileMaxSize});

      // Recreate to pick up new limit
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      omniboxComposebox = document.createElement('cr-omnibox-composebox');
      document.body.appendChild(omniboxComposebox);
      await omniboxComposebox.updateComplete;

      const blob = new Blob([new Uint8Array(sampleFileMaxSize + 1)]);
      const testFile =
          new File([blob], 'largefile.pdf', {type: 'application/pdf'});
      await dispatchDragAndDropEvent(omniboxComposebox, [testFile]);

      assertEquals(0, testProxy.handler.getCallCount('addFileContext'));
    });

    test('does not accept wrong file type', async () => {
      const testFile =
          new File(['foo'], 'malware.exe', {type: 'application/x-msdownload'});
      await dispatchDragAndDropEvent(omniboxComposebox, [testFile]);

      const expectedCallCount =
          loadTimeData.getBoolean('lensSendRawFileMediaTypesEnabled') ? 1 : 0;
      assertEquals(
          expectedCallCount, testProxy.handler.getCallCount('addFileContext'));
    });

    test('does not accept multiple files if only one allowed', async () => {
      loadTimeData.overrideValues({'composeboxFileMaxCount': 1});

      // Recreate to pick up new limit
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      omniboxComposebox = document.createElement('cr-omnibox-composebox');
      document.body.appendChild(omniboxComposebox);
      await omniboxComposebox.updateComplete;

      const sharedToken = '12345678123412341234123456789ABC';
      testProxy.handler.setPromiseResolveFor('addFileContext', sharedToken);

      const file1 = new File(['a'], 'a.pdf', {type: 'application/pdf'});
      const file2 = new File(['b'], 'b.pdf', {type: 'application/pdf'});

      await dispatchDragAndDropEvent(omniboxComposebox, [file1, file2]);

      await testProxy.handler.whenCalled('addFileContext');

      assertEquals(1, testProxy.handler.getCallCount('addFileContext'));

      // Simulate backend callback
      const testFileInfo = {
        fileName: 'a.pdf',
        imageDataUrl: null,
        mimeType: 'application/pdf',
        isDeletable: true,
        selectionTime: new Date(),
      };
      testProxy.page.addFileContext(sharedToken, testFileInfo);
      await testProxy.page.$.flushForTesting();
      await microtasksFinished();
      await omniboxComposebox.updateComplete;

      const carousel: ComposeboxFileCarouselElement|null =
          omniboxComposebox.shadowRoot.querySelector(
              'cr-composebox-file-carousel');

      assertTrue(!!carousel, 'Carousel should render');

      const carouselFiles = carousel.files;
      assertEquals(1, carouselFiles.length);
      assertEquals('a.pdf', carouselFiles[0]?.name);
    });

    test('Deep Search mode blocks all uploads', async () => {
      const inputState = createDefaultInputState();
      inputState.activeTool = ToolMode.kDeepSearch;
      testProxy.page.onInputStateChanged(inputState);
      await testProxy.page.$.flushForTesting();
      await microtasksFinished();

      const imageFile = new File([''], 'test.png', {type: 'image/png'});
      await dispatchDragAndDropEvent(omniboxComposebox, [imageFile]);

      assertEquals(0, testProxy.handler.getCallCount('addFileContext'));
    });

    test('Image Gen mode allows images but blocks PDFs', async () => {
      loadTimeData.overrideValues({
        'composeboxImageFileTypes': 'image/*',
        'composeboxAttachmentFileTypes': 'application/pdf',
      });

      const inputState = createDefaultInputState();
      inputState.activeTool = ToolMode.kImageGen;
      inputState.disabledInputTypes = [InputType.kLensFile];
      inputState.maxInputsByType =
          {[InputType.kLensImage]: 1, [InputType.kLensFile]: 1};
      inputState.maxTotalInputs = 2;
      testProxy.page.onInputStateChanged(inputState);
      await testProxy.page.$.flushForTesting();
      await microtasksFinished();

      // 1. Drop a PDF (should be blocked).
      const pdfFile = new File([''], 'test.pdf', {type: 'application/pdf'});
      await dispatchDragAndDropEvent(omniboxComposebox, [pdfFile]);
      assertEquals(0, testProxy.handler.getCallCount('addFileContext'));

      // 2. Drop an image (should be allowed).
      testProxy.handler.setPromiseResolveFor(
          'addFileContext', 'ABCDEF00000000000000000000000000');
      const imageFile = new File(['content'], 'test.png', {type: 'image/png'});
      await dispatchDragAndDropEvent(omniboxComposebox, [imageFile]);
      await testProxy.handler.whenCalled('addFileContext');
      assertEquals(1, testProxy.handler.getCallCount('addFileContext'));
    });

    test('Canvas mode allows both images and PDFs', async () => {
      loadTimeData.overrideValues({
        'composeboxImageFileTypes': 'image/*',
        'composeboxAttachmentFileTypes': 'application/pdf',
      });

      const inputState = createDefaultInputState();
      inputState.activeTool = ToolMode.kCanvas;
      inputState.maxInputsByType =
          {[InputType.kLensImage]: 1, [InputType.kLensFile]: 1};
      inputState.maxTotalInputs = 2;
      testProxy.page.onInputStateChanged(inputState);
      await testProxy.page.$.flushForTesting();
      await microtasksFinished();

      // 1. Drop an image.
      testProxy.handler.setPromiseResolveFor(
          'addFileContext', 'ABCDEF00000000000000000000000000');
      const imageFile = new File(['content'], 'test.png', {type: 'image/png'});
      await dispatchDragAndDropEvent(omniboxComposebox, [imageFile]);
      await testProxy.handler.whenCalled('addFileContext');
      assertEquals(1, testProxy.handler.getCallCount('addFileContext'));

      // 2. Drop a PDF.
      testProxy.handler.reset();
      testProxy.handler.setPromiseResolveFor(
          'addFileContext', 'ABCDEF11111111111111111111111111');
      const pdfFile =
          new File(['content'], 'test.pdf', {type: 'application/pdf'});
      await dispatchDragAndDropEvent(omniboxComposebox, [pdfFile]);
      await testProxy.handler.whenCalled('addFileContext');
      assertEquals(1, testProxy.handler.getCallCount('addFileContext'));
    });
  });

  async function waitForAddFileCallCount(count: number) {
    let iterations = 0;
    while (testProxy.handler.getCallCount('addFileContext') < count) {
      if (iterations > 100) {
        throw new Error(
            `Timeout waiting for addFileContext to be called ${count} times`);
      }
      await microtasksFinished();
      iterations++;
    }
  }

  suite('Paste', () => {
    setup(async () => {
      loadTimeData.overrideValues({
        'composeboxContextDragAndDropEnabled': true,
      });

      // Recreate to pick up drag and drop enabled binding
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      omniboxComposebox = document.createElement('cr-omnibox-composebox');
      document.body.appendChild(omniboxComposebox);
      await omniboxComposebox.updateComplete;
    });

    test('pasting valid files calls addFileContext', async () => {
      loadTimeData.overrideValues({'composeboxFileMaxCount': 5});
      testProxy.handler.setPromiseResolveFor(
          'addFileContext', 'TOKEN123456781234123412345678ABCD');

      const pngFile = new File(['foo'], 'foo.png', {type: 'image/png'});
      const pdfFile = new File(['foo'], 'foo.pdf', {type: 'application/pdf'});
      const dataTransfer = new DataTransfer();
      dataTransfer.items.add(pngFile);
      dataTransfer.items.add(pdfFile);
      const pasteEvent = new ClipboardEvent('paste', {
        clipboardData: dataTransfer,
        bubbles: true,
        cancelable: true,
        composed: true,
      });

      omniboxComposebox.getInputElement().inputElement.dispatchEvent(
          pasteEvent);
      await waitForAddFileCallCount(2);

      assertEquals(2, testProxy.handler.getCallCount('addFileContext'));
      const argsArray = testProxy.handler.getArgs('addFileContext');
      assertEquals('foo.png', argsArray[0][0].fileName);
      assertEquals('foo.pdf', argsArray[1][0].fileName);

      assertTrue(pasteEvent.defaultPrevented);
    });

    test('pasting too many files prevents paste', async () => {
      const inputState = createDefaultInputState();
      inputState.maxInputsByType =
          {[InputType.kLensImage]: 1, [InputType.kLensFile]: 1};
      inputState.maxTotalInputs = 2;
      testProxy.page.onInputStateChanged(inputState);
      await testProxy.page.$.flushForTesting();
      await microtasksFinished();

      testProxy.handler.setPromiseResolveFor(
          'addFileContext', 'TOKEN123456781234123412345678ABCD');

      const pngFile1 = new File(['foo'], 'foo1.png', {type: 'image/png'});
      const pngFile2 = new File(['foo'], 'foo2.png', {type: 'image/png'});
      const dataTransfer = new DataTransfer();
      dataTransfer.items.add(pngFile1);
      dataTransfer.items.add(pngFile2);
      const pasteEvent = new ClipboardEvent('paste', {
        clipboardData: dataTransfer,
        bubbles: true,
        cancelable: true,
        composed: true,
      });

      omniboxComposebox.getInputElement().inputElement.dispatchEvent(
          pasteEvent);
      await waitForAddFileCallCount(1);

      assertEquals(1, testProxy.handler.getCallCount('addFileContext'));
      assertTrue(pasteEvent.defaultPrevented);

      // Check whether the right error would show up.
      assertTrue(omniboxComposebox.errorMessage.length > 0);
    });

    test('pasting unsupported files fires validation error', async () => {
      const txtFile = new File(['foo'], 'foo.txt', {type: 'text/plain'});
      const dataTransfer = new DataTransfer();
      dataTransfer.items.add(txtFile);
      const pasteEvent = new ClipboardEvent('paste', {
        clipboardData: dataTransfer,
        bubbles: true,
        cancelable: true,
        composed: true,
      });

      omniboxComposebox.getInputElement().inputElement.dispatchEvent(
          pasteEvent);
      await microtasksFinished();

      assertTrue(omniboxComposebox.errorMessage.length > 0);
      assertEquals(0, testProxy.handler.getCallCount('addFileContext'));
      assertTrue(pasteEvent.defaultPrevented);
    });

    test(
        'pasting only text does not call addFiles or prevent default',
        async () => {
          const dataTransfer = new DataTransfer();
          dataTransfer.setData('text/plain', 'hello');
          const pasteEvent = new ClipboardEvent('paste', {
            clipboardData: dataTransfer,
            bubbles: true,
            cancelable: true,
            composed: true,
          });

          omniboxComposebox.getInputElement().inputElement.dispatchEvent(
              pasteEvent);
          await microtasksFinished();

          assertEquals(0, testProxy.handler.getCallCount('addFileContext'));
          assertFalse(pasteEvent.defaultPrevented);
        });

    test('pasting mixed files is processed correctly', async () => {
      const inputState = createDefaultInputState();
      inputState.maxInputsByType =
          {[InputType.kLensImage]: 2, [InputType.kLensFile]: 2};
      inputState.maxTotalInputs = 5;
      testProxy.page.onInputStateChanged(inputState);
      await testProxy.page.$.flushForTesting();
      await microtasksFinished();

      let i = 0;
      testProxy.handler.setResultMapperFor('addFileContext', () => {
        i += 1;
        return Promise.resolve(`MOCKTOKEN00000000000000000000000${i}`);
      });

      const pngFile = new File(['foo'], 'foo.png', {type: 'image/png'});
      const pdfFile = new File(['foo'], 'foo.pdf', {type: 'application/pdf'});

      const dataTransfer = new DataTransfer();
      dataTransfer.items.add(pngFile);
      dataTransfer.items.add(pdfFile);
      const pasteEvent = new ClipboardEvent('paste', {
        clipboardData: dataTransfer,
        bubbles: true,
        cancelable: true,
        composed: true,
      });

      omniboxComposebox.getInputElement().inputElement.dispatchEvent(
          pasteEvent);
      await waitForAddFileCallCount(2);
      await microtasksFinished();
      await omniboxComposebox.updateComplete;

      const carousel: ComposeboxFileCarouselElement|null =
          omniboxComposebox.shadowRoot.querySelector(
              'cr-composebox-file-carousel');
      assertTrue(!!carousel);
      const files = carousel.files;
      assertEquals(2, files.length);

      const imageFile =
          files.find((f: ComposeboxFile) => f.type.includes('image'));
      const pdfFileInCarousel =
          files.find((f: ComposeboxFile) => f.type.includes('pdf'));

      assertTrue(!!imageFile);
      assertTrue(!!pdfFileInCarousel);

      assertTrue(!!imageFile.objectUrl);
      assertEquals(null, pdfFileInCarousel.objectUrl);
    });
  });

  suite('SmartCompose', () => {
    setup(async () => {
      loadTimeData.overrideValues({composeboxSmartComposeEnabled: true});
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      omniboxComposebox = document.createElement('cr-omnibox-composebox');
      document.body.appendChild(omniboxComposebox);
      await omniboxComposebox.updateComplete;
    });

    test('Smart Compose hint is hidden during backspacing', async () => {
      const inputElement = omniboxComposebox.getInputElement();
      const input = inputElement.inputElement as HTMLTextAreaElement;

      // Provide an input and a hint.
      input.value = 'tes';
      input.dispatchEvent(new Event('input'));
      const hint = 't';

      omniboxComposebox.haveReceivedSynchronousAutocompleteResponse = true;
      testProxy.page.autocompleteResultChanged(createAutocompleteResult({
        queryId: omniboxComposebox.activeQueryId,
        input: 'tes',
        smartComposeInlineHint: hint,
      }));
      await testProxy.page.$.flushForTesting();
      await microtasksFinished();

      // Verify hint is visible.
      assertTrue(!!inputElement.shadowRoot.querySelector('#smartCompose'));

      // Simulate backspace.
      input.dispatchEvent(new KeyboardEvent('keydown', {key: 'Backspace'}));
      await microtasksFinished();

      // Verify hint is hidden.
      assertFalse(!!inputElement.shadowRoot.querySelector('#smartCompose'));

      // Simulate typing a character.
      input.dispatchEvent(new KeyboardEvent('keydown', {key: 'a'}));
      await microtasksFinished();

      // Verify hint is NOT visible again because it was cleared.
      assertFalse(!!inputElement.shadowRoot.querySelector('#smartCompose'));
    });

    test(
        'Smart Compose hint is hidden when it wraps in the middle of a word',
        async () => {
          const inputElement = omniboxComposebox.getInputElement();
          const input = inputElement.inputElement as HTMLTextAreaElement;

          // Mock Canvas measureText and clientWidth.
          const originalMeasureText =
              CanvasRenderingContext2D.prototype.measureText;
          try {
            CanvasRenderingContext2D.prototype.measureText = function(
                text: string) {
              if (text.includes('wrap')) {
                return {width: 150} as TextMetrics;
              }
              return {width: 50} as TextMetrics;
            };
            Object.defineProperty(
                input, 'clientWidth', {configurable: true, get: () => 100});

            // Provide an input ending with a non-space character and a hint.
            input.value = 'tes.';
            input.dispatchEvent(new Event('input'));
            const hint = 'wrap';  // This will trigger width = 150

            omniboxComposebox.haveReceivedSynchronousAutocompleteResponse =
                true;
            testProxy.page.autocompleteResultChanged(createAutocompleteResult({
              queryId: omniboxComposebox.activeQueryId,
              input: 'tes.',
              smartComposeInlineHint: hint,
            }));
            await testProxy.page.$.flushForTesting();
            await microtasksFinished();

            // Trigger re-evaluation by requesting update.
            inputElement.requestUpdate();
            await microtasksFinished();

            // Verify hint is hidden.
            assertFalse(
                !!inputElement.shadowRoot.querySelector('#smartCompose'));
          } finally {
            // Restore mock.
            CanvasRenderingContext2D.prototype.measureText =
                originalMeasureText;
          }
        });

    test(
        'Smart Compose hint is NOT hidden when only full hint wraps but first word fits',
        async () => {
          const inputElement = omniboxComposebox.getInputElement();
          const input = inputElement.inputElement as HTMLTextAreaElement;

          // Mock Canvas measureText and clientWidth.
          const originalMeasureText =
              CanvasRenderingContext2D.prototype.measureText;
          try {
            CanvasRenderingContext2D.prototype.measureText = function(
                text: string) {
              if (text.includes('wraps')) {
                return {width: 150} as TextMetrics;
              }
              return {width: 50} as TextMetrics;
            };
            Object.defineProperty(
                input, 'clientWidth', {configurable: true, get: () => 100});

            // Provide an input ending with a non-space character and a hint.
            input.value = 'tes.';
            input.dispatchEvent(new Event('input'));
            const hint = 'fits wraps';

            omniboxComposebox.haveReceivedSynchronousAutocompleteResponse =
                true;
            testProxy.page.autocompleteResultChanged(createAutocompleteResult({
              queryId: omniboxComposebox.activeQueryId,
              input: 'tes.',
              smartComposeInlineHint: hint,
            }));
            await testProxy.page.$.flushForTesting();
            await microtasksFinished();

            // Trigger re-evaluation by requesting update.
            inputElement.requestUpdate();
            await microtasksFinished();

            // Verify hint is visible.
            assertTrue(
                !!inputElement.shadowRoot.querySelector('#smartCompose'));
          } finally {
            // Restore mock.
            CanvasRenderingContext2D.prototype.measureText =
                originalMeasureText;
          }
        });

    test(
        'Smart Compose hint is hidden when cursor is not at the end',
        async () => {
          const inputElement = omniboxComposebox.getInputElement();
          const input = inputElement.inputElement as HTMLTextAreaElement;

          // Provide an input and a hint.
          input.value = 'test';
          input.dispatchEvent(new Event('input'));
          const hint = 'a';

          omniboxComposebox.haveReceivedSynchronousAutocompleteResponse = true;
          testProxy.page.autocompleteResultChanged(createAutocompleteResult({
            queryId: omniboxComposebox.activeQueryId,
            input: 'test',
            smartComposeInlineHint: hint,
          }));
          await testProxy.page.$.flushForTesting();
          await microtasksFinished();

          // Verify hint is visible initially.
          assertTrue(!!inputElement.shadowRoot.querySelector('#smartCompose'));

          // Move cursor to the middle.
          input.selectionStart = 2;
          input.selectionEnd = 2;

          // Trigger re-evaluation.
          inputElement.requestUpdate();
          await microtasksFinished();

          // Verify hint is hidden.
          assertFalse(!!inputElement.shadowRoot.querySelector('#smartCompose'));
        });

    test('Favicon group rendered in contextual entrypoint button', async () => {
      loadTimeData.overrideValues({
        contextManagementInOmniboxEnabled: true,
        tabFaviconChipsToCoinsEnabled: true,
      });
      // Recreate element to pick up loadTimeData.
      omniboxComposebox.remove();
      omniboxComposebox = document.createElement('cr-omnibox-composebox');
      omniboxComposebox.contextMenuEnabled = true;
      omniboxComposebox.contextManagementInComposeboxEnabled = true;
      document.body.appendChild(omniboxComposebox);
      await microtasksFinished();

      const mockToken = 'mock-tab-token-favicon';
      testProxy.handler.setPromiseResolveFor('addTabContext', mockToken);
      const context = {
        input: '',
        attachments: [{
          tabAttachment: {
            tabId: 42,
            title: 'Google Search',
            url: 'about:blank',  // Mojo converts obj to str.
            source: TabAttachmentSource.kContextMenu,
          },
        }],
        toolMode: 0,
        modelMode: 0,
      };

      omniboxComposebox.addSearchContext(context as unknown as SearchContext);
      await microtasksFinished();
      await testProxy.handler.whenCalled('addTabContext');
      await microtasksFinished();
      await omniboxComposebox.updateComplete;

      const entrypointButton = omniboxComposebox.shadowRoot.querySelector(
          'cr-composebox-contextual-entrypoint-button');
      assertTrue(!!entrypointButton);
      await entrypointButton.updateComplete;

      const faviconGroup = entrypointButton.shadowRoot
                               .querySelector<ComposeboxFaviconGroupElement>(
                                   'composebox-favicon-group');
      assertTrue(!!faviconGroup);
      assertEquals(1, faviconGroup.tabs.length);
    });
  });

  test('Entrypoint keeps its height when tab favicons are shown', async () => {
    loadTimeData.overrideValues({
      contextManagementInOmniboxEnabled: true,
      tabFaviconChipsToCoinsEnabled: true,
    });
    omniboxComposebox.remove();
    omniboxComposebox = document.createElement('cr-omnibox-composebox');
    omniboxComposebox.contextMenuEnabled = true;
    omniboxComposebox.contextManagementInComposeboxEnabled = true;
    document.body.appendChild(omniboxComposebox);
    await microtasksFinished();

    const entrypointButton = omniboxComposebox.shadowRoot.querySelector(
        'cr-composebox-contextual-entrypoint-button');
    assertTrue(!!entrypointButton);
    const iconButton =
        entrypointButton.shadowRoot.querySelector<HTMLElement>('#entrypoint');
    assertTrue(!!iconButton);
    assertFalse(iconButton.classList.contains('pill-button'));
    assertEquals(32, iconButton.getBoundingClientRect().height);

    testProxy.handler.setPromiseResolveFor(
        'addTabContext', 'mock-tab-token-height');
    const context = {
      input: '',
      attachments: [{
        tabAttachment: {
          tabId: 42,
          title: 'Google Search',
          url: 'about:blank',  // Mojo converts obj to str.
          source: TabAttachmentSource.kContextMenu,
        },
      }],
      toolMode: ToolMode.kUnspecified,
      modelMode: ModelMode.kUnspecified,
    };
    omniboxComposebox.addSearchContext(context as unknown as SearchContext);
    await testProxy.handler.whenCalled('addTabContext');
    await microtasksFinished();
    await omniboxComposebox.updateComplete;
    await entrypointButton.updateComplete;

    const pill =
        entrypointButton.shadowRoot.querySelector<HTMLElement>('#entrypoint');
    assertTrue(!!pill);
    assertTrue(pill.classList.contains('pill-button'));
    assertEquals(32, pill.getBoundingClientRect().height);
  });

  suite('voice search', () => {
    setup(async () => {
      const windowProxy = TestMock.fromClass(WindowProxy);
      windowProxy.setResultFor('hasWebkitSpeechRecognition', true);
      windowProxy.setResultMapperFor('createSpeechRecognition', () => {
        const mock = new EventTarget();
        const speechMock = mock as unknown as SpeechRecognition;
        speechMock.abort = () => {};
        speechMock.start = () => {};
        speechMock.stop = () => {};
        return speechMock;
      });
      windowProxy.setResultMapperFor(
          'matchMedia', (query: string) => window.matchMedia(query));
      WindowProxy.setInstance(windowProxy);

      testProxy.handler.setPromiseResolveFor('getPageClassification', {
        metricSource: 'NTP_OMNIBOX_COMPOSEBOX',
      });

      loadTimeData.overrideValues({
        voiceSearchCoherenceComposeboxesEnabled: true,
      });

      // Recreate omniboxComposebox so updated loadTimeData and WindowProxy
      // mock take effect.
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      omniboxComposebox = document.createElement('cr-omnibox-composebox');
      omniboxComposebox.showVoiceSearch = true;
      document.body.appendChild(omniboxComposebox);
      await microtasksFinished();
      await omniboxComposebox.updateComplete;
    });

    async function enterVoiceSearchMode() {
      const voiceSearchButton =
          omniboxComposebox.shadowRoot.querySelector<HTMLElement>(
              '#voiceSearchButton');
      assertTrue(!!voiceSearchButton);
      voiceSearchButton.click();
      await microtasksFinished();
      await omniboxComposebox.updateComplete;

      const animatedGlow =
          omniboxComposebox.shadowRoot.querySelector('search-animated-glow');
      if (animatedGlow) {
        await animatedGlow.updateComplete;
      }
      const voiceSearch = omniboxComposebox.shadowRoot.querySelector(
          'cr-composebox-voice-search');
      if (voiceSearch) {
        await voiceSearch.updateComplete;
      }
    }

    async function submitVoiceSearch() {
      const voiceSearch = omniboxComposebox.shadowRoot.querySelector(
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
      await omniboxComposebox.updateComplete;
      await testProxy.handler.whenCalled('submitQuery');
    }

    test(
        'voice error scrim is absolute when not hidden; display none otherwise',
        async () => {
          // When no error: errorScrim should be absent:
          let errorScrim =
              omniboxComposebox.shadowRoot.querySelector('#errorScrim');
          assertFalse(!!errorScrim);

          // When error: errorScrim is shown, must be position absolute:
          omniboxComposebox.inVoiceSearchMode = true;
          omniboxComposebox.errorMessage = 'Network error';
          await omniboxComposebox.updateComplete;

          errorScrim =
              omniboxComposebox.shadowRoot.querySelector('#errorScrim');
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
          await omniboxComposebox.updateComplete;

          errorScrim =
              omniboxComposebox.shadowRoot.querySelector('#errorScrim');
          // Equivalent to checking 'display none':
          assertFalse(!!errorScrim);
        });

    test('toolchip and image added, then removed in voice search', async () => {
      // Add tool chip
      omniboxComposebox.contextMenuEnabled = true;
      omniboxComposebox.inToolMode = true;
      omniboxComposebox.voiceSearchCoherenceEnabled = true;

      // Add image
      const thumbnailUrl = 'data:image/png;base64,sometestdata';
      const testToken = '12345678901234567890123456789012';
      testProxy.page.addFileContext(testToken, {
        fileName: 'test.png',
        mimeType: 'image/png',
        imageDataUrl: thumbnailUrl,
        isDeletable: true,
        selectionTime: new Date(),
      } as SelectedFileInfo);
      await testProxy.page.$.flushForTesting();
      await microtasksFinished();
      await omniboxComposebox.updateComplete;

      // Enter voice search mode:
      await enterVoiceSearchMode();

      // Ensure carousel and toolchip are visible in voice search:
      const animatedGlow =
          omniboxComposebox.shadowRoot.querySelector('search-animated-glow');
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
      await omniboxComposebox.updateComplete;
      assertEquals(0, omniboxComposebox.attachedContext.size);

      // Remove toolchip:
      omniboxComposebox.inToolMode = false;
      await omniboxComposebox.updateComplete;
      assertFalse(!!animatedGlow.querySelector('#voiceToolChipsContainer'));
    });

    test('remove image but submit toolchip in voice search mode', async () => {
      // Add tool chip and image
      omniboxComposebox.contextMenuEnabled = true;
      omniboxComposebox.inToolMode = true;
      omniboxComposebox.voiceSearchCoherenceEnabled = true;
      const thumbnailUrl = 'data:image/png;base64,sometestdata';
      const testToken = '12345678901234567890123456789012';
      testProxy.page.addFileContext(testToken, {
        fileName: 'test.png',
        mimeType: 'image/png',
        imageDataUrl: thumbnailUrl,
        isDeletable: true,
        selectionTime: new Date(),
      } as SelectedFileInfo);
      await testProxy.page.$.flushForTesting();
      await microtasksFinished();
      await omniboxComposebox.updateComplete;

      await enterVoiceSearchMode();

      const animatedGlow =
          omniboxComposebox.shadowRoot.querySelector('search-animated-glow');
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
      await omniboxComposebox.updateComplete;
      assertEquals(0, omniboxComposebox.attachedContext.size);

      // Submit:
      await submitVoiceSearch();

      assertTrue(omniboxComposebox.inToolMode);
      assertEquals(0, omniboxComposebox.attachedContext.size);
    });

    test('remove toolchip but submit image in voice search mode', async () => {
      // Add tool chip and image:
      omniboxComposebox.contextMenuEnabled = true;
      omniboxComposebox.inToolMode = true;
      omniboxComposebox.voiceSearchCoherenceEnabled = true;
      const thumbnailUrl = 'data:image/png;base64,sometestdata';
      const testToken = '12345678901234567890123456789012';
      testProxy.page.addFileContext(testToken, {
        fileName: 'test.png',
        mimeType: 'image/png',
        imageDataUrl: thumbnailUrl,
        isDeletable: true,
        selectionTime: new Date(),
      } as SelectedFileInfo);
      await testProxy.page.$.flushForTesting();
      await microtasksFinished();
      await omniboxComposebox.updateComplete;

      await enterVoiceSearchMode();

      const animatedGlow =
          omniboxComposebox.shadowRoot.querySelector('search-animated-glow');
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
      testProxy.page.onInputStateChanged({
        ...createDefaultInputState(),
        activeTool: ToolMode.kUnspecified,
        allowedInputTypes: [InputType.kLensImage],
      });
      await microtasksFinished();
      await omniboxComposebox.updateComplete;
      assertFalse(omniboxComposebox.inToolMode);
      // The image is still attached for the submission.
      assertEquals(1, omniboxComposebox.attachedContext.size);

      // Submit:
      await submitVoiceSearch();

      assertFalse(omniboxComposebox.inToolMode);
      // Deletable inputs are cleared once the query is submitted.
      assertEquals(0, omniboxComposebox.attachedContext.size);
    });

    test(
        'removing chips in voice carousel removes them from main carousel after' +
            ' stopping recording',
        async () => {
          // Add tool chip and image
          omniboxComposebox.contextMenuEnabled = true;
          omniboxComposebox.inToolMode = true;
          omniboxComposebox.voiceSearchCoherenceEnabled = true;
          const thumbnailUrl = 'data:image/png;base64,sometestdata';
          const testToken = '12345678901234567890123456789012';
          testProxy.page.addFileContext(testToken, {
            fileName: 'test.png',
            mimeType: 'image/png',
            imageDataUrl: thumbnailUrl,
            isDeletable: true,
            selectionTime: new Date(),
          } as SelectedFileInfo);
          await testProxy.page.$.flushForTesting();
          await microtasksFinished();
          await omniboxComposebox.updateComplete;

          // Enter voice search mode by clicking voice search button:
          await enterVoiceSearchMode();

          const animatedGlow = omniboxComposebox.shadowRoot.querySelector(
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
          await omniboxComposebox.updateComplete;
          assertEquals(0, omniboxComposebox.attachedContext.size);

          // Remove tool chip from voice tool chips container:
          const toolChip =
              voiceToolChip.querySelector('cr-composebox-tool-chip');
          assertTrue(!!toolChip);
          const toolEnabledButton =
              toolChip.shadowRoot.querySelector<HTMLElement>(
                  '#toolEnabledButton');
          assertTrue(!!toolEnabledButton);
          toolEnabledButton.click();
          testProxy.page.onInputStateChanged({
            ...createDefaultInputState(),
            activeTool: ToolMode.kUnspecified,
            allowedInputTypes: [InputType.kLensImage],
          });
          await microtasksFinished();
          await omniboxComposebox.updateComplete;
          assertFalse(omniboxComposebox.inToolMode);

          // Stop recording:
          const voiceSearch = omniboxComposebox.shadowRoot.querySelector(
              'cr-composebox-voice-search');
          assertTrue(!!voiceSearch);
          const stopButton =
              voiceSearch.shadowRoot.querySelector<HTMLElement>('#stopButton');
          assertTrue(!!stopButton);
          stopButton.click();
          await microtasksFinished();
          await omniboxComposebox.updateComplete;

          assertFalse(omniboxComposebox.inToolMode);
          assertEquals(0, omniboxComposebox.attachedContext.size);
        });

    test(
        'voice search and its container are absolute when not waiting and not in error',
        async () => {
          omniboxComposebox.showVoiceSearch = true;
          await omniboxComposebox.updateComplete;

          const voiceSearch = omniboxComposebox.shadowRoot.querySelector(
              'cr-composebox-voice-search');
          assertTrue(!!voiceSearch);

          // Not waiting and not in error:
          omniboxComposebox.inVoiceSearchMode = true;
          omniboxComposebox.isListening = true;
          await omniboxComposebox.updateComplete;
          voiceSearch.isPermissionPromptOpen = false;
          await voiceSearch.updateComplete;

          const voiceSearchContainer =
              voiceSearch.shadowRoot.querySelector('#container');
          assertTrue(!!voiceSearchContainer);

          assertEquals(
              'absolute', window.getComputedStyle(voiceSearch).position);
          assertEquals(
              'absolute',
              window.getComputedStyle(voiceSearchContainer).position);

          // Waiting (permission prompt open):
          voiceSearch.isPermissionPromptOpen = true;
          await voiceSearch.updateComplete;
          assertNotEquals(
              'absolute',
              window.getComputedStyle(voiceSearchContainer).position);

          // In error:
          voiceSearch.isPermissionPromptOpen = false;
          omniboxComposebox.isListening = false;
          (voiceSearch as unknown as {errorMessage_: string}).errorMessage_ =
              'Voice error';
          await omniboxComposebox.updateComplete;
          await voiceSearch.updateComplete;
          assertNotEquals(
              'absolute',
              window.getComputedStyle(voiceSearchContainer).position);
        });

    test(
        'maintains full container width in voice search and error states',
        async () => {
          document.body.style.width = '600px';
          omniboxComposebox.showVoiceSearch = true;
          await omniboxComposebox.updateComplete;

          assertEquals(
              'block', window.getComputedStyle(omniboxComposebox).display);
          assertEquals(600, omniboxComposebox.getBoundingClientRect().width);

          const voiceSearch = omniboxComposebox.shadowRoot.querySelector(
              'cr-composebox-voice-search');
          assertTrue(!!voiceSearch);

          // Enter voice search mode (#composebox becomes display: none).
          omniboxComposebox.inVoiceSearchMode = true;
          omniboxComposebox.isListening = true;
          await omniboxComposebox.updateComplete;
          await voiceSearch.updateComplete;
          assertEquals(600, omniboxComposebox.getBoundingClientRect().width);

          // Transition to voice search error state after permission prompt.
          omniboxComposebox.isListening = false;
          (voiceSearch as unknown as {errorMessage_: string}).errorMessage_ =
              'Voice error';
          await omniboxComposebox.updateComplete;
          await voiceSearch.updateComplete;
          assertEquals(600, omniboxComposebox.getBoundingClientRect().width);

          document.body.style.width = '';
        });
  });

  suite('AskGComposeboxLensChip', () => {
    setup(async () => {
      loadTimeData.overrideValues({
        askGComposeboxLensChipEnabled: true,
      });
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      omniboxComposebox = document.createElement('cr-omnibox-composebox');
      document.body.appendChild(omniboxComposebox);
      await microtasksFinished();
      testProxy.page.updateContentSharingPolicy(true);
      testProxy.page.updateLensSearchEligibility(true);
      await microtasksFinished();
    });

    const getChip = () =>
        omniboxComposebox.shadowRoot.querySelector('#lensSearchChip');

    test('visible by default when flag and eligibility are true', () => {
      assertTrue(!!getChip());
    });

    test('hidden when flag is disabled', async () => {
      loadTimeData.overrideValues({askGComposeboxLensChipEnabled: false});
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      omniboxComposebox = document.createElement('cr-omnibox-composebox');
      document.body.appendChild(omniboxComposebox);
      await microtasksFinished();
      assertFalse(!!getChip());
    });

    test('hidden when input is not empty', async () => {
      assertTrue(!!getChip());
      omniboxComposebox.input = 'test';
      await microtasksFinished();
      assertFalse(!!getChip());
    });

    test('hidden when files are present', async () => {
      assertTrue(!!getChip());
      const mockToken = 'mock-file-token';
      const file = new ComposeboxFile(
          mockToken, 'test.png', 'image/png', InputType.kLensImage);
      omniboxComposebox.attachedContext.set(mockToken, file);
      omniboxComposebox.attachedContext =
          new Map(omniboxComposebox.attachedContext);
      await microtasksFinished();
      assertFalse(!!getChip());
    });

    test('visible when only auto-added tab is present', async () => {
      assertTrue(!!getChip());
      const mockToken = 'mock-tab-token';
      testProxy.handler.setPromiseResolveFor('addTabContext', mockToken);
      const context = {
        input: '',
        attachments: [{
          tabAttachment: {
            tabId: 42,
            title: 'Google Search',
            url: 'https://google.com',
            source: TabAttachmentSource.kAutoAdded,
          },
        }],
        toolMode: 0,
        modelMode: 0,
      };

      omniboxComposebox.addSearchContext(context as unknown as SearchContext);
      await microtasksFinished();
      await testProxy.handler.whenCalled('addTabContext');
      await microtasksFinished();

      assertTrue(!!getChip());
    });

    test('hidden when manually added tab is present', async () => {
      assertTrue(!!getChip());
      const mockToken = 'mock-tab-token';
      testProxy.handler.setPromiseResolveFor('addTabContext', mockToken);
      const context = {
        input: '',
        attachments: [{
          tabAttachment: {
            tabId: 42,
            title: 'Google Search',
            url: 'https://google.com',
            source: TabAttachmentSource.kContextMenu,
          },
        }],
        toolMode: 0,
        modelMode: 0,
      };

      omniboxComposebox.addSearchContext(context as unknown as SearchContext);
      await microtasksFinished();
      await testProxy.handler.whenCalled('addTabContext');
      await microtasksFinished();

      assertFalse(!!getChip());
    });

    test('hidden when auto-added tab + text input is present', async () => {
      assertTrue(!!getChip());
      const mockToken = 'mock-tab-token';
      testProxy.handler.setPromiseResolveFor('addTabContext', mockToken);
      const context = {
        input: '',
        attachments: [{
          tabAttachment: {
            tabId: 42,
            title: 'Google Search',
            url: 'https://google.com',
            source: TabAttachmentSource.kAutoAdded,
          },
        }],
        toolMode: 0,
        modelMode: 0,
      };

      omniboxComposebox.addSearchContext(context as unknown as SearchContext);
      await microtasksFinished();
      await testProxy.handler.whenCalled('addTabContext');
      await microtasksFinished();

      assertTrue(!!getChip());

      omniboxComposebox.input = 'some query';
      await microtasksFinished();

      assertFalse(!!getChip());
    });

    test('shown when current tab chip added tab is present', async () => {
      assertTrue(!!getChip());
      const mockToken = 'mock-tab-token';
      testProxy.handler.setPromiseResolveFor('addTabContext', mockToken);
      const context = {
        input: '',
        attachments: [{
          tabAttachment: {
            tabId: 42,
            title: 'Google Search',
            url: 'https://google.com',
            source: TabAttachmentSource.kCurrentTabChip,
          },
        }],
        toolMode: 0,
        modelMode: 0,
      };

      omniboxComposebox.addSearchContext(context as unknown as SearchContext);
      await microtasksFinished();
      await testProxy.handler.whenCalled('addTabContext');
      await microtasksFinished();

      assertTrue(!!getChip());
    });

    test('hidden when in tool mode', async () => {
      assertTrue(!!getChip());
      omniboxComposebox.inToolMode = true;
      omniboxComposebox.inputState = {
        ...createDefaultInputState(),
        activeTool: ToolMode.kDeepSearch,
      };
      await microtasksFinished();
      assertFalse(!!getChip());
    });

    test('hidden when content sharing is disabled', async () => {
      assertTrue(!!getChip());
      testProxy.page.updateContentSharingPolicy(false);
      await microtasksFinished();
      assertFalse(!!getChip());
    });

    test('hidden when lens search is ineligible', async () => {
      assertTrue(!!getChip());
      testProxy.page.updateLensSearchEligibility(false);
      await microtasksFinished();
      assertFalse(!!getChip());
    });

    test('Clicking lens search chip triggers handler', async () => {
      const lensChip = getChip() as HTMLElement;
      assertTrue(!!lensChip);

      const innerButton = lensChip.shadowRoot!.querySelector<HTMLElement>(
          '#lensSearchPill, #lensIcon');
      assertTrue(!!innerButton);
      innerButton.click();
      await microtasksFinished();

      assertEquals(1, testProxy.handler.getCallCount('openLensSearch'));
    });

    test('visibilitychange to hidden resets eligibility', async () => {
      assertTrue(!!getChip());

      const originalVisibilityState = document.visibilityState;
      Object.defineProperty(document, 'visibilityState', {
        get() {
          return 'hidden';
        },
        configurable: true,
      });

      document.dispatchEvent(new Event('visibilitychange'));
      await microtasksFinished();

      assertFalse(!!getChip());

      Object.defineProperty(document, 'visibilityState', {
        get() {
          return originalVisibilityState;
        },
        configurable: true,
      });
    });
  });

  suite('AskGComposeboxPlaceholder', () => {
    setup(async () => {
      loadTimeData.overrideValues({
        askGComposeboxPlaceholderEnabled: true,
        askAboutTab: 'Ask about this page',
        searchboxComposePlaceholder: 'Ask AI Mode',
        composeDeepSearchPlaceholder: 'Ask Deep Search',
      });
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      omniboxComposebox = document.createElement('cr-omnibox-composebox');
      document.body.appendChild(omniboxComposebox);
      await microtasksFinished();
    });

    const addTabWithSource = async (source: TabAttachmentSource) => {
      const mockToken = 'mock-tab-token';
      testProxy.handler.setPromiseResolveFor('addTabContext', mockToken);
      const context = {
        input: '',
        attachments: [{
          tabAttachment: {
            tabId: 42,
            title: 'Google Search',
            url: 'https://google.com',
            source,
          },
        }],
        toolMode: 0,
        modelMode: 0,
      };
      omniboxComposebox.addSearchContext(context as unknown as SearchContext);
      await microtasksFinished();
      await testProxy.handler.whenCalled('addTabContext');
      await microtasksFinished();
      return mockToken;
    };

    const addAutoAddedTab = () =>
        addTabWithSource(TabAttachmentSource.kAutoAdded);

    test('placeholder is default when flag enabled but no tab attached', () => {
      assertEquals('Ask AI Mode', omniboxComposebox.inputPlaceholder);
    });

    test('placeholder is default when tab is manually added', async () => {
      await addTabWithSource(TabAttachmentSource.kContextMenu);
      assertEquals('Ask AI Mode', omniboxComposebox.inputPlaceholder);
    });

    test(
        'placeholder becomes "Ask about this page" when auto-added tab is' +
            ' present',
        async () => {
          await addAutoAddedTab();
          assertEquals(
              'Ask about this page', omniboxComposebox.inputPlaceholder);
        });

    test(
        'placeholder stays "Ask about this page" after inputState update' +
            ' with auto-added tab',
        async () => {
          await addAutoAddedTab();

          const inputState = createDefaultInputState();
          inputState.hintText = 'Ask anything';
          omniboxComposebox.inputState = inputState;
          await microtasksFinished();

          assertEquals(
              'Ask about this page', omniboxComposebox.inputPlaceholder);
        });

    test(
        'placeholder resets to default when auto-added tab is deleted',
        async () => {
          const token = await addAutoAddedTab();
          assertEquals(
              'Ask about this page', omniboxComposebox.inputPlaceholder);

          omniboxComposebox.deleteFile(token);
          await microtasksFinished();

          assertEquals('Ask AI Mode', omniboxComposebox.inputPlaceholder);
        });

    test(
        'tool mode overrides the placeholder when active even with' +
            ' auto-added tab',
        async () => {
          await addAutoAddedTab();

          const inputState = createDefaultInputState();
          inputState.activeTool = ToolMode.kDeepSearch;
          inputState.toolConfigs = [{
            tool: ToolMode.kDeepSearch,
            hintText: 'Ask Deep Search',
            menuLabel: 'Deep Search',
            chipLabel: '',
            chipA11yLabel: '',
            disableActiveModelSelection: false,
            aimUrlParams: [],
            menuTooltip: '',
            icon: 0,
          }];
          omniboxComposebox.inputState = inputState;
          await microtasksFinished();

          assertEquals('Ask Deep Search', omniboxComposebox.inputPlaceholder);
        });

    test(
        'uses default placeholder when flag is disabled even with' +
            ' auto-added tab',
        async () => {
          loadTimeData.overrideValues({
            askGComposeboxPlaceholderEnabled: false,
          });
          document.body.innerHTML = window.trustedTypes!.emptyHTML;
          omniboxComposebox = document.createElement('cr-omnibox-composebox');
          document.body.appendChild(omniboxComposebox);
          await microtasksFinished();

          await addAutoAddedTab();

          assertEquals('Ask AI Mode', omniboxComposebox.inputPlaceholder);
        });

    test(
        'uses Ask Google placeholder when willFulfillInAim is false',
        async () => {
          loadTimeData.overrideValues({
            dynamicAimFulfillmentEnabled: true,
          });
          try {
            testProxy.handler.setPromiseResolveFor('getInputState', {
              state: {
                ...createDefaultInputState(),
                hintText: 'Ask anything',
                willFulfillInAim: false,
              },
            });
            document.body.innerHTML = window.trustedTypes!.emptyHTML;
            omniboxComposebox = document.createElement('cr-omnibox-composebox');
            document.body.appendChild(omniboxComposebox);
            await microtasksFinished();

            const srpHint =
                loadTimeData.getString('searchboxSrpComposePlaceholder');
            assertTrue(srpHint.length > 0);
            assertNotEquals(srpHint, 'Ask anything');

            assertEquals(srpHint, omniboxComposebox.inputPlaceholder);

            const aimInputState = createDefaultInputState();
            aimInputState.hintText = 'Ask anything';
            aimInputState.willFulfillInAim = true;
            omniboxComposebox.inputState = aimInputState;
            await microtasksFinished();

            assertEquals('Ask anything', omniboxComposebox.inputPlaceholder);

            const srpInputState = createDefaultInputState();
            srpInputState.hintText = 'Ask anything';
            srpInputState.willFulfillInAim = false;
            omniboxComposebox.inputState = srpInputState;
            await microtasksFinished();

            assertEquals(srpHint, omniboxComposebox.inputPlaceholder);
          } finally {
            loadTimeData.overrideValues({
              dynamicAimFulfillmentEnabled: false,
            });
          }
        });

    test(
        'updates input icon based on willFulfillInAim and branding',
        async () => {
          const originalIsGoogleChromeBranded =
              loadTimeData.getBoolean('isGoogleChromeBranded');
          try {
            loadTimeData.overrideValues({
              dynamicAimFulfillmentEnabled: true,
              isGoogleChromeBranded: true,
            });
            testProxy.handler.setPromiseResolveFor('getInputState', {
              state: {
                ...createDefaultInputState(),
                willFulfillInAim: false,
              },
            });
            document.body.innerHTML = window.trustedTypes!.emptyHTML;
            omniboxComposebox = document.createElement('cr-omnibox-composebox');
            document.body.appendChild(omniboxComposebox);
            await microtasksFinished();

            let aimIcon =
                omniboxComposebox.getInputElement()
                    .shadowRoot.querySelector<HTMLElement>('#aimIcon')!;
            assertFalse(omniboxComposebox.hasAttribute('will-fulfill-in-aim'));
            const brandedSrpStyle = window.getComputedStyle(aimIcon);
            assertTrue(
                brandedSrpStyle.getPropertyValue('background-image')
                    .includes('google_g') ||
                brandedSrpStyle.getPropertyValue('-webkit-mask-image')
                    .includes('google_g'));

            const aimInputState = createDefaultInputState();
            aimInputState.willFulfillInAim = true;
            omniboxComposebox.inputState = aimInputState;
            await microtasksFinished();

            assertTrue(omniboxComposebox.hasAttribute('will-fulfill-in-aim'));
            assertTrue(window.getComputedStyle(aimIcon)
                           .getPropertyValue('-webkit-mask-image')
                           .includes('search_spark'));

            // Unbranded builds show the search loupe icon instead of Google G.
            loadTimeData.overrideValues({
              isGoogleChromeBranded: false,
            });
            document.body.innerHTML = window.trustedTypes!.emptyHTML;
            omniboxComposebox = document.createElement('cr-omnibox-composebox');
            document.body.appendChild(omniboxComposebox);
            await microtasksFinished();

            aimIcon = omniboxComposebox.getInputElement()
                          .shadowRoot.querySelector<HTMLElement>('#aimIcon')!;
            assertFalse(omniboxComposebox.hasAttribute('will-fulfill-in-aim'));
            const unbrandedSrpStyle = window.getComputedStyle(aimIcon);
            assertEquals(
                'none', unbrandedSrpStyle.getPropertyValue('background-image'));
            assertTrue(unbrandedSrpStyle.getPropertyValue('-webkit-mask-image')
                           .includes('search_cr23'));
          } finally {
            loadTimeData.overrideValues({
              dynamicAimFulfillmentEnabled: false,
              isGoogleChromeBranded: originalIsGoogleChromeBranded,
            });
          }
        });

    test('passes richImageSuggestionsEnabled to matches dropdown', async () => {
      loadTimeData.overrideValues({
        composeboxRichImageSuggestionsEnabled: true,
      });
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      omniboxComposebox = document.createElement('cr-omnibox-composebox');
      document.body.appendChild(omniboxComposebox);
      await microtasksFinished();

      assertTrue(omniboxComposebox.$.matches.richImageSuggestionsEnabled);
    });
  });


  suite('RichImageSuggestions', () => {
    function createGridAutocompleteResult() {
      return createAutocompleteResult({
        queryId: omniboxComposebox.activeQueryId,
        matches: [
          createSearchMatch({
            allowedToBeDefaultMatch: false,
            suggestionGroupId: 100,
          }),
        ],
        suggestionGroupsMap: {
          100: {
            header: 'Images',
            renderType: RenderType.kGrid,
            sideType: SideType.kDefaultPrimary,
          },
        },
      });
    }

    setup(async () => {
      testProxy.handler.setPromiseResolveFor('getPageClassification', {
        metricSource: 'NTP_OMNIBOX_COMPOSEBOX',
      });

      loadTimeData.overrideValues({
        composeboxRichImageSuggestionsEnabled: true,
      });

      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      omniboxComposebox = document.createElement('cr-omnibox-composebox');
      document.body.appendChild(omniboxComposebox);
      await microtasksFinished();
    });

    teardown(() => {
      loadTimeData.overrideValues({
        composeboxRichImageSuggestionsEnabled: false,
      });
    });

    test('context element has flex column styling', () => {
      const context =
          omniboxComposebox.shadowRoot.querySelector<HTMLElement>('#context');
      assertTrue(!!context);
      assertEquals('flex', window.getComputedStyle(context).display);
      assertEquals('column', window.getComputedStyle(context).flexDirection);
    });

    test('divider-and-dropdown wraps dropdown', () => {
      const container =
          omniboxComposebox.shadowRoot.querySelector('.divider-and-dropdown');
      assertTrue(!!container);
      const dropdown = container.querySelector('#matches');
      assertTrue(!!dropdown);
    });

    test('updates has-grid attribute accordingly', async () => {
      assertFalse(omniboxComposebox.hasAttribute('has-grid'));

      testProxy.page.autocompleteResultChanged(createGridAutocompleteResult());
      await testProxy.page.$.flushForTesting();
      await microtasksFinished();

      assertTrue(omniboxComposebox.hasAttribute('has-grid'));

      testProxy.page.autocompleteResultChanged(createAutocompleteResult({
        queryId: omniboxComposebox.activeQueryId,
        matches: [],
      }));
      await testProxy.page.$.flushForTesting();
      await microtasksFinished();

      assertFalse(omniboxComposebox.hasAttribute('has-grid'));
    });

    test('does not set has-grid attribute when flag is disabled', async () => {
      loadTimeData.overrideValues({
        composeboxRichImageSuggestionsEnabled: false,
      });
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      omniboxComposebox = document.createElement('cr-omnibox-composebox');
      document.body.appendChild(omniboxComposebox);
      await microtasksFinished();

      testProxy.page.autocompleteResultChanged(createGridAutocompleteResult());
      await testProxy.page.$.flushForTesting();
      await microtasksFinished();

      assertFalse(omniboxComposebox.hasAttribute('has-grid'));
    });

    test(
        'does not set has-grid attribute for non-grid suggestions',
        async () => {
          testProxy.page.autocompleteResultChanged(createAutocompleteResult({
            queryId: omniboxComposebox.activeQueryId,
            matches: [
              createSearchMatch({
                allowedToBeDefaultMatch: false,
                suggestionGroupId: 100,
              }),
            ],
            suggestionGroupsMap: {
              100: {
                header: 'Default',
                renderType: RenderType.kDefaultVertical,
                sideType: SideType.kDefaultPrimary,
              },
            },
          }));
          await testProxy.page.$.flushForTesting();
          await microtasksFinished();

          assertFalse(omniboxComposebox.hasAttribute('has-grid'));
        });

    test('divider-and-dropdown has order 1 when has-grid is set', async () => {
      const container = omniboxComposebox.shadowRoot.querySelector<HTMLElement>(
          '.divider-and-dropdown');
      assertTrue(!!container);
      assertEquals('0', window.getComputedStyle(container).order);

      testProxy.page.autocompleteResultChanged(createGridAutocompleteResult());
      await testProxy.page.$.flushForTesting();
      await microtasksFinished();

      assertTrue(omniboxComposebox.hasAttribute('has-grid'));
      assertEquals('1', window.getComputedStyle(container).order);
    });
  });
});

suite('OmniboxComposeboxPersistentAimButtonTest', () => {
  let omniboxComposebox: OmniboxComposeboxElement;
  let mockPageHandler: TestMock<PageHandlerRemote>&PageHandlerRemote;
  let testProxy: TestSearchboxBrowserProxy;
  let originalWindowProxy: WindowProxy;

  // Same wiring as OmniboxComposeboxTest, minus the element: the flags are
  // read when the element is created, so each test creates its own.
  setup(() => {
    if (!originalWindowProxy) {
      originalWindowProxy = WindowProxy.getInstance();
    }
    document.body.innerHTML = window.trustedTypes!.emptyHTML;

    loadTimeData.overrideValues({
      composeboxShowZps: true,
      searchboxLayoutMode: 'TallBottomContext',
      caretAnimationEnabled: true,
      energyEffectEnabled: true,
      contextManagementInComposeboxEnabled: false,
      composeboxSmartComposeEnabled: true,
      voiceSearchCoherenceComposeboxesEnabled: false,
    });

    testProxy = new TestSearchboxBrowserProxy();
    testProxy.handler.setPromiseResolveFor('getInputState', {
      state: {
        ...createDefaultInputState(),
        allowedModels: [1],
      },
    });
    SearchboxBrowserProxy.setInstance(testProxy);

    mockPageHandler = TestMock.fromClass(PageHandlerRemote);
    mockPageHandler.setResultMapperFor(
        'getSmartTabSharingActive', () => Promise.resolve({active: false}));
    ComposeboxProxyImpl.setInstance(new ComposeboxProxyImpl(
        mockPageHandler,
        testProxy.handler as unknown as SearchboxPageHandlerRemote,
        testProxy.callbackRouter as unknown as SearchboxPageCallbackRouter));
    testProxy.handler.setPromiseResolveFor('getPageClassification', {
      metricSource: 'NTP_OMNIBOX_COMPOSEBOX',
    });
  });

  teardown(() => {
    if (originalWindowProxy) {
      WindowProxy.setInstance(originalWindowProxy);
    }
    loadTimeData.overrideValues({
      composeboxPersistentAimButton: false,
      composeboxPersistentAimButtonWithX: false,
    });
  });

  async function createComposebox(
      enabled: boolean, withX: boolean, layoutMode: string) {
    loadTimeData.overrideValues({
      composeboxPersistentAimButton: enabled,
      composeboxPersistentAimButtonWithX: withX,
      searchboxComposeButtonText: 'AI Mode',
      searchboxComposeButtonTitle: 'Enter AI Mode',
      composeboxAimButtonExitTitle: 'Exit AI Mode',
      composeboxAimButtonSendTitle: 'Send',
    });
    omniboxComposebox = document.createElement('cr-omnibox-composebox');
    document.body.appendChild(omniboxComposebox);
    omniboxComposebox.setBaseSearchboxLayoutModeForTesting(layoutMode);
    await microtasksFinished();
  }

  async function setInput(text: string) {
    omniboxComposebox.input = text;
    await omniboxComposebox.updateComplete;
    await microtasksFinished();
  }

  function queryAimButton(): ComposeboxAimButtonElement|null {
    return omniboxComposebox.shadowRoot
        .querySelector<ComposeboxAimButtonElement>('cr-composebox-aim-button');
  }

  function getAimButton(): ComposeboxAimButtonElement {
    const aimButton = queryAimButton();
    assertTrue(!!aimButton);
    return aimButton;
  }

  function hasSubmitButton(): boolean {
    return !!omniboxComposebox.shadowRoot.querySelector('cr-composebox-submit');
  }

  for (const enabled of [false, true]) {
    for (const withX of [false, true]) {
      test(
          `mounts in TallBottomContext per flags: enabled=${enabled}, ` +
              `withX=${withX}`,
          async () => {
            await createComposebox(enabled, withX, 'TallBottomContext');
            await setInput('test');

            const aimButton = queryAimButton();
            assertEquals(enabled, !!aimButton);
            // The AIM button replaces the clear (X) and submit buttons.
            assertEquals(
                enabled, omniboxComposebox.getInputElement().hideCancel);
            assertEquals(!enabled, hasSubmitButton());
            if (aimButton) {
              assertEquals(withX, aimButton.showExitIcon);
              assertEquals('AI Mode', aimButton.label);
              assertEquals('Enter AI Mode', aimButton.enterTitle);
              assertEquals('Exit AI Mode', aimButton.exitTitle);
              assertEquals('Send', aimButton.sendTitle);
              assertTrue(aimButton.isActive);
            }
          });
    }
  }

  test('is not mounted in the Compact layout', async () => {
    await createComposebox(true, false, 'Compact');
    await setInput('test');

    assertFalse(!!queryAimButton());
    assertFalse(omniboxComposebox.getInputElement().hideCancel);
    // Compact never renders the submit button, flag or not.
    assertFalse(hasSubmitButton());
  });

  test('is not mounted when Tall falls back to Compact', async () => {
    // No allowed (+) inputs collapses the empty bottom row into Compact.
    testProxy.handler.setPromiseResolveFor(
        'getInputState', {state: createDefaultInputState()});
    await createComposebox(true, false, 'TallBottomContext');
    await setInput('test');

    assertEquals('Compact', omniboxComposebox.searchboxLayoutMode);
    assertFalse(!!queryAimButton());
    assertFalse(omniboxComposebox.getInputElement().hideCancel);
    assertFalse(hasSubmitButton());
  });

  test('mode follows the input', async () => {
    await createComposebox(true, false, 'TallBottomContext');
    const aimButton = getAimButton();
    assertEquals(AimButtonMode.EXIT, aimButton.mode);

    await setInput('test');
    assertEquals(AimButtonMode.SEND, aimButton.mode);

    await setInput('');
    assertEquals(AimButtonMode.EXIT, aimButton.mode);
  });

  test('EXIT click closes the composebox without submitting', async () => {
    await createComposebox(true, false, 'TallBottomContext');
    let closeEventFired = false;
    omniboxComposebox.addEventListener('close-composebox', () => {
      closeEventFired = true;
    });

    getAimButton().$.button.click();
    await microtasksFinished();

    assertTrue(closeEventFired);
    assertEquals(0, testProxy.handler.getCallCount('submitQuery'));
  });

  test('SEND click submits and keeps SEND', async () => {
    await createComposebox(true, false, 'TallBottomContext');
    await setInput('test');
    const aimButton = getAimButton();

    aimButton.$.button.click();
    await microtasksFinished();

    assertEquals(1, testProxy.handler.getCallCount('submitQuery'));
    // onComposeboxSubmit_() clears the input, but SEND is held while the
    // navigation is pending and the button is not dimmed.
    assertEquals('', omniboxComposebox.input);
    assertTrue(omniboxComposebox.submitting);
    assertEquals(AimButtonMode.SEND, aimButton.mode);
    assertFalse(aimButton.disabled);
  });

  test('focusin in SEND selects the first match', async () => {
    await createComposebox(true, false, 'TallBottomContext');
    await setInput('test');
    testProxy.page.autocompleteResultChanged(createAutocompleteResult({
      queryId: omniboxComposebox.activeQueryId,
      input: 'test',
      matches: [createSearchMatch({fillIntoEdit: 'test'})],
    }));
    await testProxy.page.$.flushForTesting();
    await microtasksFinished();
    assertEquals(-1, omniboxComposebox.selectedMatchIndex);

    getAimButton().dispatchEvent(
        new FocusEvent('focusin', {bubbles: true, composed: true}));
    await microtasksFinished();
    assertEquals(0, omniboxComposebox.selectedMatchIndex);
  });

  test('Omnibox sizes keep the width and slide the label 16px', async () => {
    await createComposebox(true, false, 'TallBottomContext');
    const aimButton = getAimButton();
    // Finish transitions instantly so the geometry is final.
    aimButton.style.setProperty('--aim-motion-duration-short', '0ms');
    aimButton.style.setProperty('--aim-motion-duration-long', '0ms');
    const button = aimButton.$.button;
    const label = aimButton.shadowRoot.querySelector<HTMLElement>('#label');
    assertTrue(!!label);
    const leadingIcon =
        aimButton.shadowRoot.querySelector<HTMLElement>('#leadingIcon');
    assertTrue(!!leadingIcon);
    const trailingIcon =
        aimButton.shadowRoot.querySelector<HTMLElement>('#trailingIcon');
    assertTrue(!!trailingIcon);

    // EXIT: leading icon 6px from the start edge.
    const exitButton = button.getBoundingClientRect();
    const exitLabel = label.getBoundingClientRect();
    assertNear(exitLabel.width + 36, exitButton.width, 0.5);
    assertNear(
        exitButton.left + 6, leadingIcon.getBoundingClientRect().left, 0.5);

    // SEND: same width, trailing icon 6px from the end edge.
    await setInput('test');
    await aimButton.updateComplete;
    assertEquals(AimButtonMode.SEND, aimButton.mode);
    const sendButton = button.getBoundingClientRect();
    const sendLabel = label.getBoundingClientRect();
    assertNear(exitButton.width, sendButton.width, 0.5);
    assertNear(
        sendButton.right - 6, trailingIcon.getBoundingClientRect().right, 0.5);
    assertNear(
        exitLabel.left - exitButton.left - 16, sendLabel.left - sendButton.left,
        0.5);
  });

  function mockVoiceSearch() {
    const windowProxy = TestMock.fromClass(WindowProxy);
    windowProxy.setResultFor('hasWebkitSpeechRecognition', true);
    windowProxy.setResultMapperFor('createSpeechRecognition', () => {
      const speechMock = new EventTarget() as unknown as SpeechRecognition;
      speechMock.abort = () => {};
      speechMock.start = () => {};
      speechMock.stop = () => {};
      return speechMock;
    });
    windowProxy.setResultMapperFor(
        'matchMedia', (query: string) => window.matchMedia(query));
    WindowProxy.setInstance(windowProxy);
  }

  async function sendResult(result: AutocompleteResult) {
    testProxy.page.autocompleteResultChanged(result);
    await testProxy.page.$.flushForTesting();
    await microtasksFinished();
  }

  function getMic(): HTMLElement {
    const mic = omniboxComposebox.shadowRoot.querySelector<HTMLElement>(
        '#voiceSearchButton');
    assertTrue(!!mic);
    return mic;
  }

  for (const energyEnabled of [true, false]) {
    test(
        `mic sits ${energyEnabled ? 10 : 11}px from the bottom with the ` +
            `dropdown: energy=${energyEnabled}`,
        async () => {
          loadTimeData.overrideValues({energyEffectEnabled: energyEnabled});
          mockVoiceSearch();
          await createComposebox(true, false, 'TallBottomContext');
          await setInput('test');
          await sendResult(createAutocompleteResult({
            queryId: omniboxComposebox.activeQueryId,
            input: 'test',
            matches: [createSearchMatch({fillIntoEdit: 'test'})],
          }));

          assertTrue(omniboxComposebox.hasAttribute('submit-enabled'));
          assertTrue(omniboxComposebox.hasAttribute('show-dropdown'));
          const micBottom = getComputedStyle(getMic()).bottom;
          assertEquals(energyEnabled ? '10px' : '11px', micBottom);
        });
  }

  test('mic returns to its static position with the image grid', async () => {
    loadTimeData.overrideValues({composeboxRichImageSuggestionsEnabled: true});
    try {
      mockVoiceSearch();
      await createComposebox(true, false, 'TallBottomContext');
      await setInput('test');
      await sendResult(createAutocompleteResult({
        queryId: omniboxComposebox.activeQueryId,
        matches: [createSearchMatch({
          allowedToBeDefaultMatch: false,
          suggestionGroupId: 100,
        })],
        suggestionGroupsMap: {
          100: {
            header: 'Images',
            renderType: RenderType.kGrid,
            sideType: SideType.kDefaultPrimary,
          },
        },
      }));

      assertTrue(omniboxComposebox.hasAttribute('has-grid'));
      assertTrue(omniboxComposebox.hasAttribute('show-dropdown'));
      // Both block insets compute to auto, i.e. the static position.
      const style = getMic().computedStyleMap();
      assertEquals('auto', style.get('top')!.toString());
      assertEquals('auto', style.get('bottom')!.toString());
    } finally {
      loadTimeData.overrideValues(
          {composeboxRichImageSuggestionsEnabled: false});
    }
  });
});
suite('OmniboxComposeboxDynamicAimFulfillmentTest', () => {
  let omniboxComposebox: OmniboxComposeboxElement;
  let testProxy: TestSearchboxBrowserProxy;

  // Same wiring as OmniboxComposeboxTest, with dynamic AIM fulfillment enabled:
  // the composebox starts in SRP mode.
  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;

    loadTimeData.overrideValues({
      composeboxShowZps: true,
      searchboxLayoutMode: 'TallBottomContext',
      caretAnimationEnabled: true,
      energyEffectEnabled: true,
      contextManagementInComposeboxEnabled: false,
      composeboxSmartComposeEnabled: true,
      voiceSearchCoherenceComposeboxesEnabled: false,
      composeboxPersistentAimButton: false,
      composeboxPersistentAimButtonWithX: false,
      dynamicAimFulfillmentEnabled: true,
    });

    testProxy = new TestSearchboxBrowserProxy();
    testProxy.handler.setPromiseResolveFor('getInputState', {
      state: {
        ...createDefaultInputState(),
        willFulfillInAim: false,
      },
    });
    SearchboxBrowserProxy.setInstance(testProxy);

    const mockPageHandler = TestMock.fromClass(PageHandlerRemote);
    mockPageHandler.setResultMapperFor(
        'getSmartTabSharingActive', () => Promise.resolve({active: false}));
    ComposeboxProxyImpl.setInstance(new ComposeboxProxyImpl(
        mockPageHandler,
        testProxy.handler as unknown as SearchboxPageHandlerRemote,
        testProxy.callbackRouter as unknown as SearchboxPageCallbackRouter));
    testProxy.handler.setPromiseResolveFor('getPageClassification', {
      metricSource: 'NTP_OMNIBOX_COMPOSEBOX',
    });

    omniboxComposebox = document.createElement('cr-omnibox-composebox');
    document.body.appendChild(omniboxComposebox);
    await microtasksFinished();
  });

  teardown(() => {
    loadTimeData.overrideValues({
      dynamicAimFulfillmentEnabled: false,
    });
  });

  test(
      'SRP state renders unpressed ENTER/SEND and click activates AI Mode',
      async () => {
        loadTimeData.overrideValues({
          composeboxPersistentAimButton: true,
          composeboxPersistentAimButtonWithX: true,
          searchboxComposeButtonText: 'AI Mode',
          searchboxComposeButtonTitle: 'Enter AI Mode',
          composeboxAimButtonExitTitle: 'Exit AI Mode',
          composeboxAimButtonSendTitle: 'Send',
        });
        try {
          testProxy.handler.setPromiseResolveFor('getInputState', {
            state: {
              ...createDefaultInputState(),
              allowedModels: [ModelMode.kGeminiPro],
              activeModel: ModelMode.kUnspecified,
              willFulfillInAim: false,
            },
          });
          document.body.innerHTML = window.trustedTypes!.emptyHTML;
          omniboxComposebox = document.createElement('cr-omnibox-composebox');
          document.body.appendChild(omniboxComposebox);
          omniboxComposebox.setBaseSearchboxLayoutModeForTesting(
              'TallBottomContext');
          await microtasksFinished();

          omniboxComposebox.style.setProperty(
              '--color-omnibox-composebox-context-entrypoint-background',
              'rgb(40, 42, 46)');
          omniboxComposebox.style.setProperty(
              '--color-omnibox-context-entrypoint-text', 'rgb(227, 227, 227)');
          omniboxComposebox.style.setProperty(
              '--color-sys-state-hover-dim-blend-protection',
              'rgba(1, 2, 3, 0.5)');

          const aimButton = omniboxComposebox.shadowRoot
                                .querySelector<ComposeboxAimButtonElement>(
                                    'cr-composebox-aim-button');
          assertTrue(!!aimButton);
          assertFalse(aimButton.isActive);
          assertEquals(AimButtonMode.ENTER, aimButton.mode);
          assertEquals('Enter AI Mode', aimButton.$.button.title);
          const buttonStyle = getComputedStyle(aimButton.$.button);
          assertEquals('rgb(40, 42, 46)', buttonStyle.backgroundColor);
          assertEquals('rgb(227, 227, 227)', buttonStyle.color);
          assertEquals(
              'rgba(1, 2, 3, 0.5)',
              buttonStyle.getPropertyValue('--cr-hover-background-color')
                  .trim());

          omniboxComposebox.input = 'test';
          await microtasksFinished();
          assertFalse(aimButton.isActive);
          assertEquals(AimButtonMode.SEND, aimButton.mode);
          assertEquals('Enter AI Mode', aimButton.$.button.title);

          const callOrder: string[] = [];
          testProxy.handler.resetResolver('setActiveModelMode');
          testProxy.handler.setResultMapperFor('setActiveModelMode', () => {
            callOrder.push('setActiveModelMode');
            testProxy.page.onInputStateChanged({
              ...createDefaultInputState(),
              allowedModels: [ModelMode.kGeminiPro],
              activeModel: ModelMode.kGeminiPro,
              willFulfillInAim: true,
            });
          });
          testProxy.handler.setResultMapperFor('submitQuery', () => {
            callOrder.push('submitQuery');
          });

          aimButton.$.button.click();
          await testProxy.page.$.flushForTesting();
          await microtasksFinished();

          assertDeepEquals(['setActiveModelMode', 'submitQuery'], callOrder);
          assertDeepEquals(
              [ModelMode.kGeminiPro, false],
              testProxy.handler.getArgs('setActiveModelMode')[0]);
          assertTrue(omniboxComposebox.submitting);
          assertFalse(aimButton.isActive);
          assertEquals(AimButtonMode.SEND, aimButton.mode);

          omniboxComposebox.submitting = false;
          await microtasksFinished();
          assertTrue(aimButton.isActive);
          assertEquals(AimButtonMode.EXIT, aimButton.mode);
        } finally {
          loadTimeData.overrideValues({
            composeboxPersistentAimButton: false,
            composeboxPersistentAimButtonWithX: false,
          });
        }
      });

  async function setWillFulfillInAim(willFulfillInAim: boolean) {
    omniboxComposebox.inputState = {
      ...createDefaultInputState(),
      willFulfillInAim,
    };
    await microtasksFinished();
  }

  async function nextFrame() {
    await new Promise<void>(resolve => requestAnimationFrame(() => resolve()));
    await microtasksFinished();
  }

  function isInnerGlowSpinning(): boolean {
    const glow = omniboxComposebox.shadowRoot.querySelector<HTMLElement>(
        '#animatedSearchElement');
    assertTrue(!!glow);
    return glow.shadowRoot!.getAnimations().some(animation => {
      return animation instanceof CSSAnimation &&
          animation.animationName === 'gradient-spin-expand' &&
          animation.playState === 'running';
    });
  }

  test('switching to AI Mode plays the inner glow', async () => {
    // The popup opened in SRP mode, so the glow that was armed for the
    // opening had nothing to animate.
    assertFalse(omniboxComposebox.willFulfillInAim);
    assertFalse(isInnerGlowSpinning());

    await setWillFulfillInAim(true);
    await nextFrame();

    assertEquals(
        GlowAnimationState.EXPANDING, omniboxComposebox.animationState);
    assertTrue(isInnerGlowSpinning());
  });

  // TODO(crbug.com/586906351): Flaky due to requestAnimationFrame racing with
  // microtasksFinished() setTimeout(0) before the NONE assertion.
  test.skip('switching to AI Mode replays an idle glow', async () => {
    // Showing the popup with a submittable composebox leaves the glow idle.
    omniboxComposebox.input = 'query';
    await microtasksFinished();
    omniboxComposebox.playGlowAnimation();
    await nextFrame();
    assertEquals(GlowAnimationState.NONE, omniboxComposebox.animationState);

    await setWillFulfillInAim(true);
    assertEquals(GlowAnimationState.NONE, omniboxComposebox.animationState);
    await nextFrame();

    assertEquals(
        GlowAnimationState.EXPANDING, omniboxComposebox.animationState);
    assertTrue(isInnerGlowSpinning());
  });

  // TODO(crbug.com/586906351): Flaky due to requestAnimationFrame racing with
  // microtasksFinished() setTimeout(0) before the NONE assertion.
  test.skip('switching to AI Mode again replays the glow', async () => {
    await setWillFulfillInAim(true);
    await nextFrame();
    await setWillFulfillInAim(false);
    assertFalse(isInnerGlowSpinning());

    await setWillFulfillInAim(true);
    assertEquals(GlowAnimationState.NONE, omniboxComposebox.animationState);
    await nextFrame();

    assertEquals(
        GlowAnimationState.EXPANDING, omniboxComposebox.animationState);
    assertTrue(isInnerGlowSpinning());
  });

  test('staying in AI Mode does not replay the glow', async () => {
    await setWillFulfillInAim(true);
    await nextFrame();
    omniboxComposebox.animationState = GlowAnimationState.NONE;
    await microtasksFinished();

    await setWillFulfillInAim(true);
    await nextFrame();

    assertEquals(GlowAnimationState.NONE, omniboxComposebox.animationState);
  });

  test('switching to AI Mode keeps the dragging glow', async () => {
    omniboxComposebox.animationState = GlowAnimationState.DRAGGING;
    await microtasksFinished();

    await setWillFulfillInAim(true);
    await nextFrame();

    assertEquals(GlowAnimationState.DRAGGING, omniboxComposebox.animationState);
  });

  test('switching to AI Mode while submitting does not replay', async () => {
    omniboxComposebox.animationState = GlowAnimationState.NONE;
    omniboxComposebox.submitting = true;
    // Entering AI Mode while submitting must not trigger the replay glow.
    omniboxComposebox.willFulfillInAim = true;
    await microtasksFinished();
    await nextFrame();

    assertEquals(GlowAnimationState.NONE, omniboxComposebox.animationState);
  });
});

// Creates an InputState with allowed inputs so the context menu entrypoint
// renders.
function createInputStateWithInputs() {
  return {
    ...createDefaultInputState(),
    allowedInputTypes: [InputType.kLensImage, InputType.kLensFile],
  };
}

suite('OmniboxComposeboxWebUIContextMenuTest', () => {
  let omniboxComposebox: OmniboxComposeboxElement;
  let mockPageHandler: TestMock<PageHandlerRemote>&PageHandlerRemote;
  let testProxy: TestSearchboxBrowserProxy;

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      composeboxShowZps: true,
      searchboxLayoutMode: 'TallBottomContext',
      contextualMenuUsePecApi: true,
      contextManagementInComposeboxEnabled: false,
      voiceSearchCoherenceComposeboxesEnabled: false,
      composeboxPersistentAimButton: false,
      composeboxPersistentAimButtonWithX: false,
      webuiContextMenuEnabled: true,
      composeboxShowContextMenu: true,
    });

    testProxy = new TestSearchboxBrowserProxy();
    testProxy.handler.setPromiseResolveFor('getInputState', {
      state: createInputStateWithInputs(),
    });
    testProxy.handler.setPromiseResolveFor('getPageClassification', {
      metricSource: 'NTP_OMNIBOX_COMPOSEBOX',
    });
    testProxy.handler.setPromiseResolveFor<'getRecentTabs'>(
        'getRecentTabs', {tabs: []});
    SearchboxBrowserProxy.setInstance(testProxy);

    mockPageHandler = TestMock.fromClass(PageHandlerRemote);
    mockPageHandler.setResultMapperFor(
        'getSmartTabSharingActive', () => Promise.resolve({active: false}));
    ComposeboxProxyImpl.setInstance(new ComposeboxProxyImpl(
        mockPageHandler,
        testProxy.handler as unknown as SearchboxPageHandlerRemote,
        testProxy.callbackRouter as unknown as SearchboxPageCallbackRouter));

    omniboxComposebox = document.createElement('cr-omnibox-composebox');
    omniboxComposebox.webuiShadowEnabled = true;
    omniboxComposebox.inputState = createInputStateWithInputs();
    document.body.appendChild(omniboxComposebox);
    await microtasksFinished();
  });

  teardown(() => {
    loadTimeData.overrideValues({webuiContextMenuEnabled: false});
    // Restore the real `document.visibilityState`, which a test may override.
    delete (document as {visibilityState?: string}).visibilityState;
  });

  function getMenu(): ContextualEntrypointAndMenuElement {
    const menu = omniboxComposebox.shadowRoot
                     .querySelector<ContextualEntrypointAndMenuElement>(
                         'cr-composebox-contextual-entrypoint-and-menu');
    assertTrue(!!menu);
    return menu;
  }

  async function openMenu(): Promise<ContextualEntrypointAndMenuElement> {
    const menu = getMenu();
    menu.menuOpenDelayMs = 0;
    const opened = eventToPromise('context-menu-opened', menu);
    menu.openMenu();
    await opened;
    assertTrue(menu.$.menu.open);
    assertTrue(!!document.body.style.minHeight);
    return menu;
  }

  test('RendersMenuInsteadOfNativeMenuButton', () => {
    assertTrue(isVisible(getMenu()));
    assertEquals(getMenu(), omniboxComposebox.getContextEntrypointElement());
    assertFalse(isVisible(omniboxComposebox.shadowRoot.querySelector(
        'cr-composebox-contextual-entrypoint-button#contextEntrypoint')));
  });

  test('UsesNativeMenuWithoutWebUIShadow', async () => {
    omniboxComposebox.webuiShadowEnabled = false;
    await microtasksFinished();
    assertFalse(isVisible(omniboxComposebox.shadowRoot.querySelector(
        'cr-composebox-contextual-entrypoint-and-menu')));
    assertTrue(isVisible(omniboxComposebox.shadowRoot.querySelector(
        'cr-composebox-contextual-entrypoint-button#contextEntrypoint')));
  });

  test('HidesBothEntrypointsWithoutAllowedInputs', async () => {
    omniboxComposebox.inputState = createDefaultInputState();
    await microtasksFinished();
    assertFalse(isVisible(omniboxComposebox.shadowRoot.querySelector(
        'cr-composebox-contextual-entrypoint-and-menu')));
    assertFalse(isVisible(omniboxComposebox.shadowRoot.querySelector(
        'cr-composebox-contextual-entrypoint-button#contextEntrypoint')));
  });

  test('FileAndDriveUploadsFireContextMenuAction', async () => {
    const actions: InputType[] = [];
    omniboxComposebox.addEventListener('execute-context-menu-action', e => {
      actions.push((e as CustomEvent<{inputType: InputType}>).detail.inputType);
    });
    const bubbled: string[] = [];
    for (const type of
             ['open-image-upload', 'open-file-upload', 'open-drive-upload']) {
      omniboxComposebox.addEventListener(type, () => bubbled.push(type));
    }
    const menu = getMenu();
    menu.fire('open-image-upload');
    menu.fire('open-file-upload');
    menu.fire('open-drive-upload');
    await microtasksFinished();

    assertDeepEquals(
        [InputType.kLensImage, InputType.kLensFile, InputType.kDrive], actions);
    assertDeepEquals([], bubbled);
    assertEquals(0, testProxy.handler.getCallCount('onDriveUploadClicked'));
  });

  test('WaitForTabLoadForwardsToSearchboxHandler', async () => {
    const dataUrl = 'data:image/png;base64,iVBORw0KGgo=';
    testProxy.handler.setPromiseResolveFor(
        'waitForTabFaviconLoad', {faviconDataUrl: dataUrl});
    let receivedUrl: string|undefined;
    getMenu().fire('wait-for-tab-load', {
      tabId: 7,
      onTabLoaded: (url?: string) => {
        receivedUrl = url;
      },
    });

    const tabId = await testProxy.handler.whenCalled('waitForTabFaviconLoad');
    await microtasksFinished();
    assertEquals(7, tabId);
    assertEquals(dataUrl, receivedUrl);
  });

  test('MenuOpenNotifiesPageHandler', async () => {
    getMenu().dispatchEvent(new CustomEvent('context-menu-opened'));
    await mockPageHandler.whenCalled('onContextMenuOpened');
    assertEquals(1, mockPageHandler.getCallCount('onContextMenuOpened'));
  });

  test('MenuCloseShrinksPopupAndResetsState', async () => {
    const menu = getMenu();
    menu.menuOpenDelayMs = 0;
    const opened = eventToPromise('context-menu-opened', menu);
    menu.openMenu();
    await opened;
    assertTrue(menu.$.menu.open);
    assertTrue(!!document.body.style.minHeight);

    omniboxComposebox.shareTabsFlyoutOpen = true;
    const closed = eventToPromise('context-menu-closed', menu);
    menu.closeMenu();
    await closed;
    await microtasksFinished();

    assertFalse(menu.$.menu.open);
    assertEquals('', document.body.style.minHeight);
    assertFalse(omniboxComposebox.shareTabsFlyoutOpen);
  });

  test('DisablingWebUIShadowClosesOpenMenu', async () => {
    const menu = getMenu();
    menu.menuOpenDelayMs = 0;
    const opened = eventToPromise('context-menu-opened', menu);
    menu.openMenu();
    await opened;
    assertTrue(menu.$.menu.open);
    assertTrue(!!document.body.style.minHeight);

    omniboxComposebox.webuiShadowEnabled = false;
    await microtasksFinished();

    assertFalse(menu.$.menu.open);
    assertEquals('', document.body.style.minHeight);
  });

  test('DisablingContextMenuClosesOpenMenu', async () => {
    const menu = await openMenu();

    omniboxComposebox.contextMenuEnabled = false;
    await microtasksFinished();

    assertFalse(isVisible(menu));
    assertFalse(menu.isConnected);
    assertFalse(menu.$.menu.open);
    assertEquals('', document.body.style.minHeight);
  });

  test('ClearingAllowedInputsClosesOpenMenu', async () => {
    const menu = await openMenu();

    omniboxComposebox.inputState = createDefaultInputState();
    await microtasksFinished();

    assertFalse(isVisible(menu));
    assertFalse(menu.isConnected);
    assertFalse(menu.$.menu.open);
    assertEquals('', document.body.style.minHeight);
  });

  test('EntrypointClickDoesNotReachApp', () => {
    let reached = false;
    omniboxComposebox.addEventListener(
        'context-menu-entrypoint-click', () => reached = true);
    getMenu().fire('context-menu-entrypoint-click');
    assertFalse(reached);
  });

  test('HidingPageShrinksPopupBack', async () => {
    const menu = getMenu();
    menu.menuOpenDelayMs = 0;
    const opened = eventToPromise('context-menu-opened', menu);
    menu.openMenu();
    await opened;
    assertTrue(menu.$.menu.open);
    assertTrue(!!document.body.style.minHeight);

    Object.defineProperty(
        document, 'visibilityState', {value: 'hidden', configurable: true});
    document.dispatchEvent(new Event('visibilitychange'));
    await microtasksFinished();
    assertFalse(menu.$.menu.open);
    assertEquals('', document.body.style.minHeight);
  });

  test('HidingPageCancelsPendingOpen', async () => {
    let resolveTabs: (value: {tabs: TabInfo[]}) => void = () => {};
    testProxy.handler.setResultMapperFor(
        'getRecentTabs',
        () => new Promise<{tabs: TabInfo[]}>(resolve => resolveTabs = resolve));
    const menu = getMenu();
    // The menu waits for tab suggestions before opening.
    menu.menuOpenDelayMs = 100000;
    let opened = false;
    menu.addEventListener('context-menu-opened', () => opened = true);
    menu.openMenu();
    await microtasksFinished();
    assertFalse(opened);
    assertEquals(1, testProxy.handler.getCallCount('getRecentTabs'));

    Object.defineProperty(
        document, 'visibilityState', {value: 'hidden', configurable: true});
    document.dispatchEvent(new Event('visibilitychange'));
    resolveTabs({tabs: []});
    await microtasksFinished();

    assertFalse(opened);
    assertFalse(menu.$.menu.open);
    assertEquals('', document.body.style.minHeight);
    assertEquals(0, mockPageHandler.getCallCount('onContextMenuOpened'));
  });

  test('MenuOpenedWhileHiddenIsClosed', async () => {
    const menu = getMenu();
    menu.menuOpenDelayMs = 0;
    // The popup was hidden before the menu finished opening.
    Object.defineProperty(
        document, 'visibilityState', {value: 'hidden', configurable: true});
    const closed = eventToPromise('context-menu-closed', menu);
    menu.openMenu();
    await closed;
    await microtasksFinished();

    assertFalse(menu.$.menu.open);
    assertEquals('', document.body.style.minHeight);
    assertEquals(0, mockPageHandler.getCallCount('onContextMenuOpened'));
  });
});

suite('OmniboxComposeboxWebUIContextMenuDisabledTest', () => {
  test('MenuNotRenderedWithoutFeature', async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues(
        {webuiContextMenuEnabled: false, composeboxShowContextMenu: true});
    const testProxy = new TestSearchboxBrowserProxy();
    testProxy.handler.setPromiseResolveFor('getInputState', {
      state: createInputStateWithInputs(),
    });
    testProxy.handler.setPromiseResolveFor('getPageClassification', {
      metricSource: 'NTP_OMNIBOX_COMPOSEBOX',
    });
    SearchboxBrowserProxy.setInstance(testProxy);
    const mockPageHandler = TestMock.fromClass(PageHandlerRemote);
    mockPageHandler.setResultMapperFor(
        'getSmartTabSharingActive', () => Promise.resolve({active: false}));
    ComposeboxProxyImpl.setInstance(new ComposeboxProxyImpl(
        mockPageHandler,
        testProxy.handler as unknown as SearchboxPageHandlerRemote,
        testProxy.callbackRouter as unknown as SearchboxPageCallbackRouter));
    const composebox = document.createElement('cr-omnibox-composebox');
    composebox.webuiShadowEnabled = true;
    composebox.inputState = createInputStateWithInputs();
    document.body.appendChild(composebox);
    await microtasksFinished();

    assertFalse(isVisible(composebox.shadowRoot.querySelector(
        'cr-composebox-contextual-entrypoint-and-menu')));
    assertTrue(isVisible(composebox.shadowRoot.querySelector(
        'cr-composebox-contextual-entrypoint-button#contextEntrypoint')));
  });
});
