// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://webui-test/strings.m.js';
import './test_composebox_mixin.js';

import {ComposeboxFile, ComposeboxInputModel, ContextType, ContextualSearchInputStateDeletionType, isValidTabId, ProcessFilesError} from 'chrome://resources/cr_components/composebox/common.js';
import type {ComposeboxFuseboxActionRequest} from 'chrome://resources/cr_components/composebox/common.js';
import {PageHandlerRemote} from 'chrome://resources/cr_components/composebox/composebox.mojom-webui.js';
import {AimButtonMode} from 'chrome://resources/cr_components/composebox/composebox_aim_button.js';
import type {ComposeboxEmbedderMixinInterface} from 'chrome://resources/cr_components/composebox/composebox_mixin.js';
import {ComposeboxProxyImpl} from 'chrome://resources/cr_components/composebox/composebox_proxy.js';
import type {ComposeboxVoiceSearchElement, VoicePermissionPromptState} from 'chrome://resources/cr_components/composebox/composebox_voice_search.js';
import type {ContextualEntrypointAndMenuElement} from 'chrome://resources/cr_components/composebox/contextual_entrypoint_and_menu.js';
import type {ContextualEntrypointButtonElement} from 'chrome://resources/cr_components/composebox/contextual_entrypoint_button.js';
import type {ComposeboxFileCarouselElement} from 'chrome://resources/cr_components/composebox/file_carousel.js';
import {createAutocompleteMatch} from 'chrome://resources/cr_components/search/autocomplete_match_utils.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
import {InputSource, QueryActionOverride, SearchboxOverride, SuggestInventory} from 'chrome://resources/mojo/components/omnibox/browser/fusebox_action.mojom-webui.js';
import type {FuseboxAction} from 'chrome://resources/mojo/components/omnibox/browser/fusebox_action.mojom-webui.js';
import {DriveDisclaimerStatus, DriveUploadError, PageCallbackRouter as SearchboxPageCallbackRouter, PageHandlerRemote as SearchboxPageHandlerRemote, TabAttachmentSource} from 'chrome://resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import type {AutocompleteMatch, AutocompleteResult, PageRemote as SearchboxPageRemote, SelectedFileInfo} from 'chrome://resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import {SuggestStyle} from 'chrome://resources/mojo/components/omnibox/browser/suggest_template_info.mojom-webui.js';
import {ContextUploadErrorType, ContextUploadStatus, InputType, ModelMode, ToolMode} from 'chrome://resources/mojo/components/omnibox/composebox/composebox_query.mojom-webui.js';
import type {InputState} from 'chrome://resources/mojo/components/omnibox/composebox/composebox_query.mojom-webui.js';
import type {UnguessableToken} from 'chrome://resources/mojo/mojo/public/mojom/base/unguessable_token.mojom-webui.js';
import type {Url} from 'chrome://resources/mojo/url/mojom/url.mojom-webui.js';
import {assertDeepEquals, assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {createAutocompleteResult, createSuggestTemplateInfo} from 'chrome://webui-test/cr_components/searchbox/searchbox_test_utils.js';
import {fakeMetricsPrivate} from 'chrome://webui-test/metrics_test_support.js';
import type {MetricsTracker} from 'chrome://webui-test/metrics_test_support.js';
import type {TestMock} from 'chrome://webui-test/test_mock.js';
import {eventToPromise, microtasksFinished} from 'chrome://webui-test/test_util.js';
// <if expr="not is_android">
import {getTrustedHtml} from 'chrome://webui-test/trusted_html.js';

// </if>
import {installMock, MockInputState, simulateUserTextInput} from './composebox_test_utils.js';
import type {TestComposeboxMixinElement} from './test_composebox_mixin.js';

async function pollUntil(
    predicate: () => boolean, timeoutMs = 10000): Promise<void> {
  const start = Date.now();
  while (!predicate()) {
    if (Date.now() - start > timeoutMs) {
      throw new Error('pollUntil timed out');
    }
    await new Promise<void>(resolve => requestAnimationFrame(() => resolve()));
  }
}

function createFuseboxActionRequest(
    overrides: Partial<FuseboxAction> = {}, suggestion = '') {
  const fuseboxAction: FuseboxAction = {
    queryActionOverride: QueryActionOverride.kPaste,
    preferredInventory: null,
    preselectedInputSource: null,
    preselectedModel: null,
    preselectedTool: null,
    searchboxOverride: null,
    searchboxTutorial: null,
    ...overrides,
  };
  return {suggestion, files: [], fuseboxAction};
}

function createInputSourceRequest(inputSource: InputSource) {
  return createFuseboxActionRequest({preselectedInputSource: inputSource});
}

suite('ComposeboxMixinTest', () => {
  let element: TestComposeboxMixinElement;
  let handler: PageHandlerRemote&TestMock<PageHandlerRemote>;
  let searchboxHandler: SearchboxPageHandlerRemote&
      TestMock<SearchboxPageHandlerRemote>;
  let searchboxCallbackRouterRemote: SearchboxPageRemote;
  let metrics: MetricsTracker;

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;

    metrics = fakeMetricsPrivate();
    const callbackRouter = new SearchboxPageCallbackRouter();
    searchboxCallbackRouterRemote = callbackRouter.$.bindNewPipeAndPassRemote();

    handler = installMock(PageHandlerRemote, mock => {
      ComposeboxProxyImpl.setInstance(new ComposeboxProxyImpl(
          mock, new SearchboxPageHandlerRemote(), callbackRouter));
    });
    searchboxHandler = installMock(
        SearchboxPageHandlerRemote,
        mock => ComposeboxProxyImpl.getInstance().searchboxHandler = mock);
    // <if expr="not is_android">
    searchboxHandler.setResultMapperFor(
        'getSmartTabSharingActive', () => Promise.resolve({active: false}));
    searchboxHandler.setResultMapperFor(
        'resetSmartTabSharing', () => Promise.resolve({active: false}));
    // </if>
    searchboxHandler.setPromiseResolveFor('getInputState', {
      state: new MockInputState(),
    });

    element = document.createElement('test-composebox-mixin');
    // The mixin queries ZPS on mount by default, which advances the
    // autocomplete query id; opt out so per-test assertions start clean.
    element.queryZpsOnLoad = false;
    document.body.appendChild(element);
    await microtasksFinished();
  });

  // Sets up matches mirroring the production structure: index 0 is the
  // hidden verbatim match (no action), and index 1 is the Fusebox action match.
  async function showFuseboxMatches(
      fuseboxAction: FuseboxAction, originalInput: string = 'typed input',
      fillIntoEdit: string = 'action suggestion',
      suggestStyle: SuggestStyle = SuggestStyle.kDefault) {
    await microtasksFinished();
    element.input = originalInput;
    element.lastQueriedInput = originalInput;
    element.result = createAutocompleteResult({
      input: originalInput,
      matches: [
        createAutocompleteMatch({
          allowedToBeDefaultMatch: true,
          fillIntoEdit: originalInput,
        }),
        createAutocompleteMatch({
          fillIntoEdit,
          suggestTemplate:
              createSuggestTemplateInfo({fuseboxAction, style: suggestStyle}),
        }),
      ],
    });
    await element.updateComplete;
    await microtasksFinished();
  }

  test(
      'refreshTabSuggestions() dedupes restored tabs with same tabId',
      async () => {
        loadTimeData.overrideValues({
          contextManagementInComposeboxEnabled: true,
          contextManagementInOmniboxEnabled: true,
          tabDeselectionEnabled: false,
        });
        element.tabDeselectionEnabled = false;
        const tab1 = {
          tabId: 0,
          title: 'Tab 1',
          url: 'about:blank?1',
          showInCurrentTabChip: false,
          showInPreviousTabChip: false,
          isLoading: false,
          recentTab: false,
          lastActive: {internalValue: 0n},
        };
        const tab2Restored = {
          tabId: 2,  // Same ID as recent tab
          title: 'Tab 2',
          url: 'about:blank?2',
          showInCurrentTabChip: false,
          showInPreviousTabChip: false,
          isLoading: false,
          recentTab: false,
          lastActive: {internalValue: 0n},
        };
        const tab2Recent = {
          tabId: 2,
          title: 'Tab 2',
          url: 'about:blank?2',
          showInCurrentTabChip: false,
          showInPreviousTabChip: false,
          isLoading: false,
          recentTab: false,
          lastActive: {internalValue: 0n},
        };
        const tab3 = {
          tabId: 3,
          title: 'Tab 3',
          url: 'about:blank?3',
          showInCurrentTabChip: false,
          showInPreviousTabChip: false,
          isLoading: false,
          recentTab: false,
          lastActive: {internalValue: 0n},
        };

        // Mock searchboxHandler.getRecentTabs to return tab2Recent and tab3.
        searchboxHandler.setResultFor(
            'getRecentTabs', Promise.resolve({tabs: [tab2Recent, tab3]}));

        element.contextManagementInComposeboxEnabled = true;
        // Set aimThreadRestoredTabs to contain tab1 and tab2Restored.
        element.aimThreadRestoredTabs = [tab1, tab2Restored];

        await element.refreshTabSuggestions();

        // Expected tabSuggestions: [tab1, tab2Restored, tab3]
        // (tab2Recent from recent tabs should be filtered out because its tabId
        // matches tab2Restored)
        assertEquals(3, element.tabSuggestions.length);
        assertEquals(0, element.tabSuggestions[0]!.tabId);
        assertEquals('about:blank?1', element.tabSuggestions[0]!.url);
        assertEquals(2, element.tabSuggestions[1]!.tabId);
        assertEquals('about:blank?2', element.tabSuggestions[1]!.url);
        assertEquals(3, element.tabSuggestions[2]!.tabId);
        assertEquals('about:blank?3', element.tabSuggestions[2]!.url);
      });

  test(
      'refreshTabSuggestions() keeps tabs with diff tabId and same URL',
      async () => {
        loadTimeData.overrideValues({
          contextManagementInComposeboxEnabled: true,
          contextManagementInOmniboxEnabled: true,
          tabDeselectionEnabled: false,
        });
        element.tabDeselectionEnabled = false;
        const tab1 = {
          tabId: 0,
          title: 'Tab 1',
          url: 'about:blank?1',
          showInCurrentTabChip: false,
          showInPreviousTabChip: false,
          isLoading: false,
          recentTab: false,
          lastActive: {internalValue: 0n},
        };
        const tab2Restored = {
          tabId: 1,  // Different ID than recent tab, e.g. it was closed (or 0)
          title: 'Tab 2',
          url: 'about:blank?2',
          showInCurrentTabChip: false,
          showInPreviousTabChip: false,
          isLoading: false,
          recentTab: false,
          lastActive: {internalValue: 0n},
        };
        const tab2Recent = {
          tabId: 2,
          title: 'Tab 2',
          url: 'about:blank?2',
          showInCurrentTabChip: false,
          showInPreviousTabChip: false,
          isLoading: false,
          recentTab: false,
          lastActive: {internalValue: 0n},
        };
        const tab3 = {
          tabId: 3,
          title: 'Tab 3',
          url: 'about:blank?3',
          showInCurrentTabChip: false,
          showInPreviousTabChip: false,
          isLoading: false,
          recentTab: false,
          lastActive: {internalValue: 0n},
        };

        // Mock searchboxHandler.getRecentTabs to return tab2Recent and tab3.
        searchboxHandler.setResultFor(
            'getRecentTabs', Promise.resolve({tabs: [tab2Recent, tab3]}));

        // Set aimThreadRestoredTabs to contain tab1 and tab2Restored.
        element.aimThreadRestoredTabs = [tab1, tab2Restored];

        await element.refreshTabSuggestions();

        // Expected tabSuggestions: [tab1, tab2Restored, tab2Recent, tab3]
        // (tab2Recent from recent tabs should NOT be filtered out because its
        // tabId differs from tab2Restored, even though they share the same URL)
        assertEquals(4, element.tabSuggestions.length);
        assertEquals(0, element.tabSuggestions[0]!.tabId);
        assertEquals('about:blank?1', element.tabSuggestions[0]!.url);
        assertEquals(1, element.tabSuggestions[1]!.tabId);
        assertEquals('about:blank?2', element.tabSuggestions[1]!.url);
        assertEquals(2, element.tabSuggestions[2]!.tabId);
        assertEquals('about:blank?2', element.tabSuggestions[2]!.url);
        assertEquals(3, element.tabSuggestions[3]!.tabId);
        assertEquals('about:blank?3', element.tabSuggestions[3]!.url);
      });

  test(
      'refreshTabSuggestions() sets recentTabId from recentTab signal',
      async () => {
        const tab1 = {
          tabId: 10,
          title: 'Tab 1',
          url: 'about:blank?1',
          showInCurrentTabChip: false,
          showInPreviousTabChip: false,
          isLoading: false,
          recentTab: false,
          lastActive: {internalValue: 0n},
        };
        const tab2 = {
          tabId: 20,
          title: 'Tab 2',
          url: 'about:blank?2',
          showInCurrentTabChip: false,
          showInPreviousTabChip: false,
          isLoading: false,
          recentTab: true,
          lastActive: {internalValue: 0n},
        };
        searchboxHandler.setResultFor(
            'getRecentTabs', Promise.resolve({tabs: [tab1, tab2]}));

        await element.refreshTabSuggestions();

        assertEquals(20, element.recentTabId);
      });

  test(
      'Suggestions are sorted by most recently selected shown first.',
      async () => {
        loadTimeData.overrideValues({
          contextManagementInComposeboxEnabled: true,
          contextManagementInOmniboxEnabled: true,
        });

        // Disable tab deselection so restored tabs cannot be deselected.
        element.tabDeselectionEnabled = false;

        // Setup tabs:
        // 1. Restored (tab1, tab2)
        // 2. Recent & Selected (tab3)
        // 3. Recent & Unselected (tab4)
        const tab1 = {
          tabId: 1,
          title: 'Tab 1',
          url: 'about:blank?1',
          showInCurrentTabChip: false,
          showInPreviousTabChip: false,
          isLoading: false,
          recentTab: false,
          lastActive: {internalValue: 0n},
        };
        const tab2 = {
          tabId: 2,
          title: 'Tab 2',
          url: 'about:blank?2',
          showInCurrentTabChip: false,
          showInPreviousTabChip: false,
          isLoading: false,
          recentTab: false,
          lastActive: {internalValue: 0n},
        };
        const tab3 = {
          tabId: 3,
          title: 'Tab 3',
          url: 'about:blank?3',
          showInCurrentTabChip: false,
          showInPreviousTabChip: false,
          isLoading: false,
          recentTab: false,
          lastActive: {internalValue: 0n},
        };
        const tab4 = {
          tabId: 4,
          title: 'Tab 4',
          url: 'about:blank?4',
          showInCurrentTabChip: false,
          showInPreviousTabChip: false,
          isLoading: false,
          recentTab: false,
          lastActive: {internalValue: 0n},
        };

        // Mock open tabs in browser to return tab3 and tab4.
        searchboxHandler.setResultFor(
            'getRecentTabs', Promise.resolve({tabs: [tab3, tab4]}));

        element.contextManagementInComposeboxEnabled = true;
        element.aimThreadRestoredTabs = [tab1, tab2];
        element.addedTabsIds = new Map([
          [3, 'token3' as unknown as UnguessableToken],
        ]);

        await element.refreshTabSuggestions();

        // After `refreshTabSuggestions()`, tabs should be sorted as:
        // `[selectedRecent, restored, unselectedRecent]`.
        assertEquals(4, element.tabSuggestions.length);
        assertEquals(3, element.tabSuggestions[0]!.tabId);
        assertEquals(1, element.tabSuggestions[1]!.tabId);
        assertEquals(2, element.tabSuggestions[2]!.tabId);
        assertEquals(4, element.tabSuggestions[3]!.tabId);

        // Modify selection of recent tabs (deselect tab3, select tab4).
        element.addedTabsIds = new Map([
          [4, 'token4' as unknown as UnguessableToken],
        ]);

        element.onContextMenuOpened();

        // Tabs should be re-sorted based on updated states.
        assertEquals(4, element.tabSuggestions.length);
        assertEquals(4, element.tabSuggestions[0]!.tabId);
        assertEquals(1, element.tabSuggestions[1]!.tabId);
        assertEquals(2, element.tabSuggestions[2]!.tabId);
        assertEquals(3, element.tabSuggestions[3]!.tabId);
      });

  test(
      'refreshTabSuggestions() filters out closed restored tabs when tabDeselectionEnabled is true',
      async () => {
        const tab1 = {
          tabId: 10,
          title: 'Tab 1',
          url: 'about:blank?1',
          showInCurrentTabChip: false,
          showInPreviousTabChip: false,
          isLoading: false,
          recentTab: false,
          lastActive: {internalValue: 0n},
        };
        const tab2Closed = {
          tabId: 20,
          title: 'Tab 2',
          url: 'about:blank?2',
          showInCurrentTabChip: false,
          showInPreviousTabChip: false,
          isLoading: false,
          recentTab: false,
          lastActive: {internalValue: 0n},
        };

        // Mock open tabs in browser to return only tab1 (tab2 is closed/deleted
        // from tab strip).
        searchboxHandler.setResultFor(
            'getRecentTabs', Promise.resolve({tabs: [tab1]}));

        element.tabDeselectionEnabled = true;
        element.aimThreadRestoredTabs = [tab1, tab2Closed];

        await element.refreshTabSuggestions();

        // Verify: deleteTabContext is called for the closed restored tab
        // (tabId: 20).
        const deleteTabContextCalls =
            searchboxHandler.getCallCount('deleteTabContext');
        assertEquals(1, deleteTabContextCalls);
        assertEquals(20, searchboxHandler.getArgs('deleteTabContext')[0]);

        // Verify: closed restored tab is filtered out from
        // aimThreadRestoredTabs list.
        assertEquals(1, element.aimThreadRestoredTabs.length);
        assertEquals(10, element.aimThreadRestoredTabs[0]!.tabId);
      });

  test(
      'refreshTabSuggestions() does not call deleteTabContext for historical tabs with non-positive tabId',
      async () => {
        const openTab = {
          tabId: 10,
          title: 'Open Tab',
          url: 'about:blank?1',
          showInCurrentTabChip: false,
          showInPreviousTabChip: false,
          isLoading: false,
          recentTab: false,
          lastActive: {internalValue: 0n},
        };
        const historicalTab1 = {
          tabId: 0,
          title: 'Historical Tab 1',
          url: 'https://example.com/hist1',
          showInCurrentTabChip: false,
          showInPreviousTabChip: false,
          isLoading: false,
          recentTab: false,
          lastActive: {internalValue: 0n},
        };
        const historicalTab2 = {
          tabId: -1,
          title: 'Historical Tab 2',
          url: 'https://example.com/hist2',
          showInCurrentTabChip: false,
          showInPreviousTabChip: false,
          isLoading: false,
          recentTab: false,
          lastActive: {internalValue: 0n},
        };

        searchboxHandler.setResultFor(
            'getRecentTabs', Promise.resolve({tabs: [openTab]}));

        element.tabDeselectionEnabled = true;
        element.aimThreadRestoredTabs =
            [openTab, historicalTab1, historicalTab2];

        await element.refreshTabSuggestions();

        // Verify: deleteTabContext is NOT called for historical tabs with tabId
        // <= 0.
        const deleteTabContextCalls =
            searchboxHandler.getCallCount('deleteTabContext');
        assertEquals(0, deleteTabContextCalls);
      });

  test('isValidTabId() validates tab IDs correctly', () => {
    assertTrue(isValidTabId(1));
    assertTrue(isValidTabId(42));
    assertFalse(isValidTabId(0));
    assertFalse(isValidTabId(-1));
    assertFalse(isValidTabId(-100));
    assertFalse(isValidTabId(undefined));
    assertFalse(isValidTabId(null));
  });

  test(
      'onDeleteTabContext() does not call deleteTabContext if tab is not in ' +
          'tabSuggestions',
      () => {
        element.tabSuggestions = [];
        element.aimThreadRestoredTabs = [{
          tabId: 20,
          title: 'Historical Tab',
          url: 'about:blank?hist',
          showInCurrentTabChip: false,
          showInPreviousTabChip: false,
          isLoading: false,
          recentTab: false,
          lastActive: {internalValue: 0n},
        }];

        element.onDeleteTabContext(
            new CustomEvent('delete-tab-context', {detail: {tabId: 20}}));

        assertEquals(0, searchboxHandler.getCallCount('deleteTabContext'));
        assertEquals(0, element.aimThreadRestoredTabs.length);
      });

  test(
      'refreshTabSuggestions() filters navigated tabs when tabDeselectionEnabled true',
      async () => {
        const tab1 = {
          tabId: 10,
          title: 'Tab 1',
          url: 'about:blank?1',
          showInCurrentTabChip: false,
          showInPreviousTabChip: false,
          isLoading: false,
          recentTab: false,
          lastActive: {internalValue: 0n},
        };
        const tab1Navigated = {
          tabId: 10,
          title: 'Tab 1',
          url: 'about:blank?1_new',
          showInCurrentTabChip: false,
          showInPreviousTabChip: false,
          isLoading: false,
          recentTab: false,
          lastActive: {internalValue: 0n},
        };

        // Mock open tabs to return tab1 with new URL
        searchboxHandler.setResultFor(
            'getRecentTabs', Promise.resolve({tabs: [tab1Navigated]}));

        element.tabDeselectionEnabled = true;
        element.aimThreadRestoredTabs = [tab1];

        await element.refreshTabSuggestions();

        // Verify: deleteTabContext is called for the navigated tab.
        const deleteTabContextCalls =
            searchboxHandler.getCallCount('deleteTabContext');
        assertEquals(1, deleteTabContextCalls);
        assertEquals(10, searchboxHandler.getArgs('deleteTabContext')[0]);

        // Verify: navigated restored tab is filtered out from active list.
        assertEquals(0, element.aimThreadRestoredTabs.length);
      });


  test(
      'refreshTabSuggestions() removes tab context if it was navigated',
      async () => {
        const tokenTab = 'test-token-tab' as unknown as UnguessableToken;
        const selectedTabId = 100;
        const mockTabFile = new ComposeboxFile(
            tokenTab, 'Selected Tab', 'tab', InputType.kBrowserTab, {
              isDeletable: true,
              tabId: selectedTabId,
              url: 'about:blank?original',
            });

        element.attachedContext = new Map([[tokenTab, mockTabFile]]);
        element.addedTabsIds = new Map([[selectedTabId, tokenTab]]);

        const freshTab = {
          tabId: selectedTabId,
          title: 'Selected Tab',
          url: 'about:blank?navigated',
          showInCurrentTabChip: false,
          showInPreviousTabChip: false,
          isLoading: false,
          recentTab: false,
          lastActive: {internalValue: 0n},
        };
        searchboxHandler.setResultFor(
            'getRecentTabs', Promise.resolve({tabs: [freshTab]}));

        await element.refreshTabSuggestions();

        assertFalse(element.attachedContext.has(tokenTab));
        assertFalse(element.addedTabsIds.has(selectedTabId));
        assertEquals(1, searchboxHandler.getCallCount('deleteContext'));
      });

  test('submitCleanup() clears active tab selections', async () => {
    const tokenTab = 'test-token-tab' as unknown as UnguessableToken;
    const selectedTabId = 100;
    const mockTabFile = new ComposeboxFile(
        tokenTab, 'Selected Tab', 'tab', InputType.kBrowserTab, {
          isDeletable: true,
          tabId: selectedTabId,
          url: 'about:blank',
        });

    // Add the selected tab to the active files and added tabs maps.
    element.attachedContext = new Map([[tokenTab, mockTabFile]]);
    element.addedTabsIds = new Map([[selectedTabId, tokenTab]]);

    await microtasksFinished();

    element.submitCleanup();

    // Verify: The selected Tab 100 must be completely removed from the
    // current active selection.
    assertFalse(element.addedTabsIds.has(selectedTabId));
    assertFalse(element.attachedContext.has(tokenTab));
  });

  test(
      'cacheSubmittedTabs appends submitted tabs in chronological order',
      () => {
        const token1 = 'token1' as unknown as UnguessableToken;
        const tab1 =
            new ComposeboxFile(token1, 'Tab 1', 'tab', InputType.kBrowserTab, {
              isDeletable: true,
              tabId: 1,
              url: 'about:blank?1',
            });
        const token2 = 'token2' as unknown as UnguessableToken;
        const tab2 =
            new ComposeboxFile(token2, 'Tab 2', 'tab', InputType.kBrowserTab, {
              isDeletable: true,
              tabId: 2,
              url: 'about:blank?2',
            });

        element.attachedContext = new Map([[token1, tab1], [token2, tab2]]);
        element.addedTabsIds = new Map([[1, token1], [2, token2]]);
        element.aimThreadRestoredTabs = [
          {
            tabId: 3,
            title: 'Tab 3',
            url: 'about:blank?3',
            showInCurrentTabChip: false,
            showInPreviousTabChip: false,
            isLoading: false,
            recentTab: false,
            lastActive: {internalValue: 0n},
          },
        ];

        element.contextManagementInComposeboxEnabled = true;
        element.cacheSubmittedTabs();

        assertEquals(3, element.aimThreadRestoredTabs.length);
        // Newly submitted tabs (tab1, tab2) should be appended chronologically:
        // [tab3, tab1, tab2]
        assertEquals(3, element.aimThreadRestoredTabs[0]!.tabId);
        assertEquals(1, element.aimThreadRestoredTabs[1]!.tabId);
        assertEquals(2, element.aimThreadRestoredTabs[2]!.tabId);
      });

  test(
      'setAimThreadRestoredTabs force-refreshes suggestions when restored tabs are set or cleared',
      async () => {
        searchboxHandler.resetResolver('getRecentTabs');
        searchboxHandler.setPromiseResolveFor('getRecentTabs', {tabs: []});

        const tab1 = {
          tabId: 1,
          title: 'Tab 1',
          url: 'about:blank?1',
          showInCurrentTabChip: false,
          showInPreviousTabChip: false,
          isLoading: false,
          recentTab: false,
          lastActive: {internalValue: 0n},
        };

        // Emit setAimThreadRestoredTabs callback with non-empty list.
        searchboxCallbackRouterRemote.setAimThreadRestoredTabs([tab1]);
        await microtasksFinished();

        // Verify: refreshTabSuggestions(true) was triggered, so getRecentTabs
        // is called.
        assertEquals(1, searchboxHandler.getCallCount('getRecentTabs'));

        // Reset call count and test with empty list.
        searchboxHandler.resetResolver('getRecentTabs');
        searchboxHandler.setPromiseResolveFor('getRecentTabs', {tabs: []});
        searchboxCallbackRouterRemote.setAimThreadRestoredTabs([]);
        await microtasksFinished();

        // Verify: refreshTabSuggestions is called even when list is empty to
        // clear or update suggestions.
        assertEquals(1, searchboxHandler.getCallCount('getRecentTabs'));
      });

  test(
      'Shift+Enter allows inserting a newline when input is focused and not empty',
      async () => {
        element.input = 'Some text';
        await microtasksFinished();

        const inputElement = element.getInputElement();
        inputElement.inputElement.focus();

        const event = new KeyboardEvent('keydown', {
          key: 'Enter',
          shiftKey: true,
          bubbles: true,
          cancelable: true,
        });

        element.setActiveElement(inputElement.inputElement);

        element.getWrapperElement().dispatchEvent(event);
        await microtasksFinished();

        assertFalse(event.defaultPrevented);
      });

  test(
      'Enter prevents inserting a newline and attempts to submit query when focus is not in dropdown',
      async () => {
        const event = new KeyboardEvent('keydown', {
          key: 'Enter',
          shiftKey: false,
          bubbles: true,
          cancelable: true,
        });

        element.setActiveElement(element.getInputElement().inputElement);

        element.getWrapperElement().dispatchEvent(event);
        await microtasksFinished();

        assertTrue(event.defaultPrevented);
      });

  test('routes suggestion actions on click and keyboard submit', async () => {
    const makeAction = (overrides: Partial<FuseboxAction> = {}) =>
        createFuseboxActionRequest(overrides).fuseboxAction;
    const originalHandler = element.handleFuseboxAction;
    const requests: ComposeboxFuseboxActionRequest[] = [];
    element.handleFuseboxAction = async request => {
      requests.push(request);
      await originalHandler.call(element, request);
    };

    // Track handler side-effects and event dispatches in invocation order
    // to assert their relative sequence and call counts at each step.
    const effects: string[] = [];
    searchboxHandler.setResultMapperFor(
        'setSmartComposeStats', () => effects.push('stats'));
    searchboxHandler.setResultMapperFor(
        'openAutocompleteMatch', () => effects.push('open'));
    element.showZps = false;
    let closeCount = 0;
    element.addEventListener('close-composebox', () => ++closeCount);
    let matchClickCount = 0;
    element.addEventListener('match-click', () => ++matchClickCount);
    const dropdown = element.getDropdownElement();

    // Clicks the visible action match at index 1 (index 0 is the hidden
    // verbatim match, which cannot be clicked by users).
    function clickActionMatch() {
      const matchEls =
          dropdown.shadowRoot.querySelectorAll('cr-composebox-match');
      assertEquals(2, matchEls.length);
      const matchEl = matchEls[1]! as HTMLElement;
      assertFalse(matchEl.hidden);
      matchEl.dispatchEvent(new MouseEvent(
          'click',
          {button: 0, bubbles: true, cancelable: true, composed: true}));
    }

    // Selects the match at `index` via the keyboard. In production, selecting
    // a match focuses it, which makes the dropdown the active element from the
    // composebox's perspective (the match itself lives in the dropdown's
    // shadow root).
    function selectMatch(index: number) {
      dropdown.selectIndex(index);
      dropdown.focusSelected();
      element.setActiveElement(dropdown);
    }

    // Simulates pressing Enter while a match is selected. The event is
    // dispatched on the wrapper so it routes through onKeydown() and
    // handleEnter_(), which is where suggestion fusebox actions are
    // intercepted before the query is submitted.
    function pressEnter() {
      element.getWrapperElement().dispatchEvent(new KeyboardEvent('keydown', {
        key: 'Enter',
        shiftKey: false,
        bubbles: true,
        cancelable: true,
      }));
    }

    try {
      // 1. When suggestion fusebox actions are disabled (default), clicking an
      // action match falls back to standard match opening instead of calling
      // handleFuseboxAction.
      await showFuseboxMatches(makeAction({
        queryActionOverride: QueryActionOverride.kPaste,
      }));
      clickActionMatch();
      await microtasksFinished();

      assertEquals(0, requests.length);
      assertDeepEquals(['open'], effects);
      assertEquals(1, matchClickCount);
      assertTrue(element.submitting);

      // 2. When suggestion fusebox actions are enabled, selecting an action
      // match via keyboard and pressing Enter routes the action to
      // handleFuseboxAction instead of submitting the query.
      element.submitting = false;
      element.suggestionFuseboxActionsEnabled = true;
      await showFuseboxMatches(makeAction({
        queryActionOverride: QueryActionOverride.kPaste,
      }));
      selectMatch(1);
      await microtasksFinished();
      pressEnter();
      await microtasksFinished();

      assertEquals(1, requests.length);
      assertEquals('action suggestion', requests[0]!.suggestion);
      // The action is intercepted before the query is submitted, so neither
      // setSmartComposeStats() nor openAutocompleteMatch() is called.
      assertDeepEquals(['open'], effects);
      assertEquals(1, matchClickCount);
      assertFalse(element.submitting);
      assertEquals(null, element.result);

      // 3. Clicking a fusebox action match routes the action to
      // handleFuseboxAction with the action payload, preserves existing files,
      // and does not submit.
      element.submitting = false;
      const action = makeAction({
        preferredInventory: SuggestInventory.kTravel,
        preselectedInputSource: InputSource.kInputSourceUnspecified,
        preselectedModel: ModelMode.kGeminiRegular,
        preselectedTool: ToolMode.kDeepSearch,
        searchboxOverride: SearchboxOverride.kComposebox,
      });
      await showFuseboxMatches(action);
      const file = ComposeboxFile.createFromFile(
          'existing-file', {name: 'existing.pdf', type: 'application/pdf'});
      element.files.set(file.uuid, file);
      clickActionMatch();
      await microtasksFinished();
      await element.updateComplete;

      assertEquals(2, requests.length);
      assertEquals('action suggestion', requests[1]!.suggestion);
      assertEquals(0, requests[1]!.files.length);
      assertEquals(action, requests[1]!.fuseboxAction);
      assertDeepEquals(['open'], effects);
      assertTrue(element.files.has(file.uuid));
      assertFalse(element.submitting);
      assertEquals(1, matchClickCount);
      assertEquals(0, closeCount);
      assertEquals(null, element.result);

      // 4. For kHint actions, selecting the match keeps the typed input, and
      // clicking it executes handleFuseboxAction without re-querying
      // autocomplete.
      element.files.clear();
      const originalInput = 'original typed input';
      await showFuseboxMatches(
          makeAction({
            preselectedTool: ToolMode.kDeepSearch,
            queryActionOverride: QueryActionOverride.kHint,
          }),
          originalInput, 'hint suggestion');
      dropdown.selectIndex(1);
      await microtasksFinished();
      assertEquals(originalInput, element.input);
      const initialQueryCount =
          searchboxHandler.getCallCount('queryAutocomplete');
      clickActionMatch();
      await microtasksFinished();

      assertEquals(3, requests.length);
      assertDeepEquals(['open'], effects);
      assertEquals(originalInput, element.input);
      assertEquals(
          initialQueryCount,
          searchboxHandler.getCallCount('queryAutocomplete'));
      assertFalse(element.submitting);
      assertEquals(-1, element.activeQueryId);

      // Verify that late async autocomplete responses do not overwrite the
      // typed input since activeQueryId is -1.
      searchboxCallbackRouterRemote.autocompleteResultChanged(
          createAutocompleteResult({
            input: originalInput,
            matches: [createAutocompleteMatch({
              allowedToBeDefaultMatch: true,
              fillIntoEdit: 'async replacement',
            })],
            queryId: 1,
          }));
      await searchboxCallbackRouterRemote.$.flushForTesting();
      await microtasksFinished();

      assertEquals(originalInput, element.input);
      assertEquals(null, element.result);

      // Autocomplete is queried once when tool mode update takes effect from
      // the browser.
      searchboxCallbackRouterRemote.onInputStateChanged(
          new MockInputState({activeTool: ToolMode.kDeepSearch}));
      await searchboxCallbackRouterRemote.$.flushForTesting();
      await microtasksFinished();

      assertEquals(
          initialQueryCount + 1,
          searchboxHandler.getCallCount('queryAutocomplete'));
      assertEquals(
          originalInput,
          searchboxHandler.getArgs('queryAutocomplete').at(-1)![2]);

      // 5. Actions with kDefault queryActionOverride are submitted normally
      // rather than intercepted by handleFuseboxAction.
      await showFuseboxMatches(makeAction({
        queryActionOverride: QueryActionOverride.kDefault,
      }));
      clickActionMatch();
      await microtasksFinished();

      assertEquals(3, requests.length);
      assertDeepEquals(['open', 'open'], effects);
      assertEquals(2, matchClickCount);
      assertTrue(element.submitting);

      // 6. Pressing Enter on a kDefault action match is not intercepted
      // either; the query is submitted and the selected match is opened.
      element.submitting = false;
      await showFuseboxMatches(makeAction({
        queryActionOverride: QueryActionOverride.kDefault,
      }));
      selectMatch(1);
      await microtasksFinished();
      pressEnter();
      await microtasksFinished();

      assertEquals(3, requests.length);
      assertDeepEquals(['open', 'open', 'stats', 'open'], effects);
      assertEquals(2, matchClickCount);
      assertTrue(element.submitting);
      element.composeboxSource = 'TestEmbedder';
      assertEquals(
          0,
          metrics.count(
              'ContextualSearch.RichImageSuggest.Clicked.TestEmbedder'));

      // 7. Selecting a kRichImage action match when richImageSuggestionsEnabled
      // is true records ContextualSearch.RichImageSuggest.Clicked.{Source} on
      // both mouse click and keyboard Enter.
      element.submitting = false;
      element.richImageSuggestionsEnabled = true;
      await showFuseboxMatches(
          makeAction({queryActionOverride: QueryActionOverride.kPaste}),
          'typed input', 'rich image suggestion', SuggestStyle.kRichImage);
      clickActionMatch();
      await microtasksFinished();
      assertEquals(
          1,
          metrics.count(
              'ContextualSearch.RichImageSuggest.Clicked.TestEmbedder', 1));

      await showFuseboxMatches(
          makeAction({queryActionOverride: QueryActionOverride.kPaste}),
          'typed input', 'rich image suggestion', SuggestStyle.kRichImage);
      selectMatch(1);
      await microtasksFinished();
      pressEnter();
      await microtasksFinished();
      assertEquals(
          2,
          metrics.count(
              'ContextualSearch.RichImageSuggest.Clicked.TestEmbedder', 1));
    } finally {
      element.handleFuseboxAction = originalHandler;
    }
  });

  test(
      'kPaste suggestion skips setActiveModelMode when no model is ' +
          'preselected under dynamic AIM fulfillment',
      async () => {
        element.suggestionFuseboxActionsEnabled = true;
        element.dynamicAimFulfillmentEnabled = true;
        element.onInputStateChanged(new MockInputState({
          allowedModels: [ModelMode.kGeminiRegular, ModelMode.kGeminiPro],
          activeModel: ModelMode.kGeminiPro,
          willFulfillInAim: true,
        }));
        await element.updateComplete;
        searchboxHandler.resetResolver('setActiveModelMode');

        await showFuseboxMatches(
            createFuseboxActionRequest({
              queryActionOverride: QueryActionOverride.kPaste,
              preselectedModel: ModelMode.kUnspecified,
            }).fuseboxAction,
            '', 'canned aim prompt');
        const matches =
            element.getDropdownElement().shadowRoot.querySelectorAll(
                'cr-composebox-match');
        matches[1]!.click();
        await microtasksFinished();
        await element.updateComplete;

        assertEquals('canned aim prompt', element.input);
        assertEquals(0, searchboxHandler.getCallCount('setActiveModelMode'));
      });

  test(
      'kHint suggestion skips setActiveModelMode when no model is ' +
          'preselected under dynamic AIM fulfillment',
      async () => {
        element.suggestionFuseboxActionsEnabled = true;
        element.dynamicAimFulfillmentEnabled = true;
        element.onInputStateChanged(new MockInputState({
          allowedModels: [],
          activeModel: ModelMode.kUnspecified,
          willFulfillInAim: true,
        }));
        await element.updateComplete;
        searchboxHandler.resetResolver('setActiveModelMode');

        await showFuseboxMatches(
            createFuseboxActionRequest({
              queryActionOverride: QueryActionOverride.kHint,
              preselectedModel: ModelMode.kUnspecified,
            }).fuseboxAction,
            '', 'hint prompt');
        element.getDropdownElement().selectIndex(1);
        await microtasksFinished();
        element.getInputElement().dispatchEvent(new KeyboardEvent('keydown', {
          key: 'Enter',
          bubbles: true,
          composed: true,
        }));
        await microtasksFinished();
        await element.updateComplete;

        assertEquals(0, searchboxHandler.getCallCount('setActiveModelMode'));
      });

  test(
      'suggestion fusebox action applies explicit preselectedModel under ' +
          'dynamic AIM fulfillment',
      async () => {
        element.suggestionFuseboxActionsEnabled = true;
        element.dynamicAimFulfillmentEnabled = true;
        element.onInputStateChanged(new MockInputState({
          allowedModels: [ModelMode.kGeminiRegular, ModelMode.kGeminiPro],
          activeModel: ModelMode.kGeminiRegular,
          willFulfillInAim: true,
        }));
        await element.updateComplete;
        searchboxHandler.resetResolver('setActiveModelMode');

        await showFuseboxMatches(
            createFuseboxActionRequest({
              queryActionOverride: QueryActionOverride.kPaste,
              preselectedModel: ModelMode.kGeminiPro,
            }).fuseboxAction,
            '', 'pro prompt');
        const matches =
            element.getDropdownElement().shadowRoot.querySelectorAll(
                'cr-composebox-match');
        matches[1]!.click();
        await microtasksFinished();
        await element.updateComplete;

        assertEquals(1, searchboxHandler.getCallCount('setActiveModelMode'));
        assertEquals(
            ModelMode.kGeminiPro,
            searchboxHandler.getArgs('setActiveModelMode')[0][0]);
      });

  test(
      'suggestion fusebox action keeps default-model behavior when dynamic ' +
          'AIM fulfillment is disabled',
      async () => {
        element.suggestionFuseboxActionsEnabled = true;
        element.dynamicAimFulfillmentEnabled = false;
        element.onInputStateChanged(new MockInputState({
          allowedModels: [ModelMode.kGeminiRegular, ModelMode.kGeminiPro],
          activeModel: ModelMode.kGeminiPro,
          willFulfillInAim: true,
        }));
        await element.updateComplete;
        searchboxHandler.resetResolver('setActiveModelMode');

        await showFuseboxMatches(
            createFuseboxActionRequest({
              queryActionOverride: QueryActionOverride.kPaste,
              preselectedModel: ModelMode.kUnspecified,
            }).fuseboxAction,
            '', 'non dynamic prompt');
        const matches =
            element.getDropdownElement().shadowRoot.querySelectorAll(
                'cr-composebox-match');
        matches[1]!.click();
        await microtasksFinished();
        await element.updateComplete;

        assertEquals('non dynamic prompt', element.input);
        assertEquals(1, searchboxHandler.getCallCount('setActiveModelMode'));
        assertEquals(
            ModelMode.kGeminiRegular,
            searchboxHandler.getArgs('setActiveModelMode')[0][0]);
      });

  test(
      'overwriting or clearing state before update does not preserve model ' +
          'from handleFuseboxAction',
      async () => {
        element.dynamicAimFulfillmentEnabled = true;
        element.onInputStateChanged(new MockInputState({
          allowedModels: [ModelMode.kGeminiRegular, ModelMode.kGeminiPro],
          activeModel: ModelMode.kGeminiPro,
          willFulfillInAim: true,
        }));
        await element.updateComplete;
        searchboxHandler.resetResolver('setActiveModelMode');

        void element.handleFuseboxAction(createFuseboxActionRequest({
          queryActionOverride: QueryActionOverride.kPaste,
          preselectedModel: ModelMode.kUnspecified,
        }));
        element.state = null;
        await element.updateComplete;
        assertEquals(0, searchboxHandler.getCallCount('setActiveModelMode'));

        // A subsequent external state assignment still resets the model.
        element.state = {
          text: '',
          files: [],
          mode: ToolMode.kUnspecified,
          model: ModelMode.kUnspecified,
          // <if expr="not is_android">
          smartTabSharingActive: false,
          // </if>
        };
        await microtasksFinished();
        await element.updateComplete;

        assertEquals(1, searchboxHandler.getCallCount('setActiveModelMode'));
        assertEquals(
            ModelMode.kUnspecified,
            searchboxHandler.getArgs('setActiveModelMode')[0][0]);
      });

  test('kHint matches keep the typed input with zero suggest', async () => {
    element.showZps = true;
    const typedInput = 'typed input';
    const hintAction = createFuseboxActionRequest({
                         queryActionOverride: QueryActionOverride.kHint,
                       }).fuseboxAction;
    const dropdown = element.getDropdownElement();

    // Embedders that do not handle suggestion fusebox actions treat kHint
    // matches as regular suggestions, so selecting one previews its text.
    await showFuseboxMatches(hintAction, typedInput, 'hint suggestion');
    dropdown.selectIndex(1);
    await microtasksFinished();
    assertEquals('hint suggestion', element.input);

    element.suggestionFuseboxActionsEnabled = true;
    await showFuseboxMatches(hintAction, typedInput, 'hint suggestion');
    dropdown.selectIndex(1);
    await microtasksFinished();
    assertEquals(typedInput, element.input);

    // Accepting the hint re-queries zero suggest for the current tool. The
    // query and the input must both use the typed text, not the hint.
    const queryCount = searchboxHandler.getCallCount('queryAutocomplete');
    const matchEl =
        dropdown.shadowRoot.querySelectorAll('cr-composebox-match')[1]!;
    matchEl.dispatchEvent(new MouseEvent(
        'click', {button: 0, bubbles: true, cancelable: true, composed: true}));
    await microtasksFinished();
    await element.updateComplete;

    assertEquals(
        queryCount + 1, searchboxHandler.getCallCount('queryAutocomplete'));
    assertEquals(
        typedInput, searchboxHandler.getArgs('queryAutocomplete').at(-1)![2]);
    assertEquals(typedInput, element.input);
    assertEquals(typedInput, element.lastQueriedInput);
    assertEquals('hint suggestion', element.inputPlaceholder);
  });

  test(
      'clicking an action match drops the preview of another selected match',
      async () => {
        element.showZps = true;
        element.suggestionFuseboxActionsEnabled = true;
        const typedInput = 'typed input';
        element.input = typedInput;
        element.lastQueriedInput = typedInput;
        element.result = {
          input: typedInput,
          matches: [
            createAutocompleteMatch(
                {allowedToBeDefaultMatch: true, fillIntoEdit: typedInput}),
            createAutocompleteMatch({fillIntoEdit: 'other suggestion'}),
            createAutocompleteMatch({
              fillIntoEdit: 'hint suggestion',
              suggestTemplate: createSuggestTemplateInfo({
                fuseboxAction: createFuseboxActionRequest({
                                 queryActionOverride: QueryActionOverride.kHint,
                               }).fuseboxAction,
              }),
            }),
          ],
        } as AutocompleteResult;
        await microtasksFinished();

        // Keyboard-select a regular match so its text is previewed, then click
        // the kHint match with the mouse, which does not change the selection.
        const dropdown = element.getDropdownElement();
        dropdown.selectIndex(1);
        await microtasksFinished();
        assertEquals('other suggestion', element.input);

        const queryCount = searchboxHandler.getCallCount('queryAutocomplete');
        const matchEl =
            dropdown.shadowRoot.querySelectorAll('cr-composebox-match')[2]!;
        matchEl.dispatchEvent(new MouseEvent('click', {
          button: 0,
          bubbles: true,
          cancelable: true,
          composed: true,
        }));
        await microtasksFinished();
        await element.updateComplete;

        assertEquals(
            queryCount + 1, searchboxHandler.getCallCount('queryAutocomplete'));
        assertEquals(
            typedInput,
            searchboxHandler.getArgs('queryAutocomplete').at(-1)![2]);
        assertEquals(typedInput, element.input);
        assertEquals('hint suggestion', element.inputPlaceholder);
      });

  test('clearAutocompleteMatches preserves typed draft input', async () => {
    element.input = 'Draft text';
    element.lastQueriedInput = 'Draft text';
    element.activeQueryId = 1;
    await microtasksFinished();

    const inputComponent = element.getInputElement();
    const dropdown = element.getDropdownElement();
    const originalResetHeight = inputComponent.resetHeight;
    let resetCount = 0;
    inputComponent.resetHeight = () => {
      resetCount++;
      originalResetHeight.call(inputComponent);
    };

    try {
      // 1. Same-text suggestion preview and draft restoration should preserve
      // the height lock without calling resetHeight.
      element.result = {
        input: 'Draft text',
        matches: [
          createAutocompleteMatch(
              {fillIntoEdit: 'Draft text', supportsDeletion: false}),
        ],
      } as AutocompleteResult;
      await microtasksFinished();

      dropdown.selectIndex(0);
      await microtasksFinished();
      assertEquals(0, element.selectedMatchIndex);
      assertEquals('Draft text', element.input);
      assertEquals(0, resetCount);

      element.clearAutocompleteMatches();
      await microtasksFinished();
      assertEquals('Draft text', element.input);
      assertEquals(-1, element.selectedMatchIndex);
      assertEquals(null, element.result);
      assertEquals(-1, element.activeQueryId);
      assertEquals(0, resetCount);

      // 2. Different-text suggestion preview and draft restoration resets
      // height.
      element.result = {
        input: 'Draft text',
        matches: [
          createAutocompleteMatch(
              {fillIntoEdit: 'Draft text suggestion', supportsDeletion: false}),
        ],
      } as AutocompleteResult;
      await microtasksFinished();

      dropdown.selectIndex(0);
      await microtasksFinished();
      assertEquals(0, element.selectedMatchIndex);
      assertEquals('Draft text suggestion', element.input);
      assertEquals(1, resetCount);

      element.clearAutocompleteMatches();
      await microtasksFinished();
      assertEquals('Draft text', element.input);
      assertEquals(-1, element.selectedMatchIndex);
      assertEquals(null, element.result);
      assertEquals(-1, element.activeQueryId);
      assertEquals(2, resetCount);

      // 3. Zero-state preview (no typed draft query): clearing after preview
      // clears the input and releases the height lock.
      element.input = '';
      element.lastQueriedInput = '';
      await microtasksFinished();
      resetCount = 0;

      element.result = {
        input: '',
        matches: [
          createAutocompleteMatch(
              {fillIntoEdit: 'Preview suggestion', supportsDeletion: false}),
        ],
      } as AutocompleteResult;
      await microtasksFinished();

      dropdown.selectIndex(0);
      await microtasksFinished();
      assertEquals(0, element.selectedMatchIndex);
      assertEquals('Preview suggestion', element.input);
      assertEquals(1, resetCount);

      element.clearAutocompleteMatches();
      await microtasksFinished();
      assertEquals('', element.input);
      assertEquals(-1, element.selectedMatchIndex);
      assertEquals(null, element.result);
      assertEquals(-1, element.activeQueryId);
      assertEquals(2, resetCount);
    } finally {
      inputComponent.resetHeight = originalResetHeight;
    }
  });

  test(
      'filters tabs from carousel when tab chips to coins flag is enabled',
      async () => {
        loadTimeData.overrideValues({
          tabFaviconChipsToCoinsEnabled: true,
        });

        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        const freshComposebox = document.createElement('test-composebox-mixin');
        document.body.appendChild(freshComposebox);

        const regularFile = ({
                              name: 'image.png',
                              type: 'image/png',
                              status: ContextUploadStatus.kUploadSuccessful,
                            } as Partial<ComposeboxFile>) as ComposeboxFile;
        const tabFile = ({
                          name: 'Google',
                          url: 'http://google.com',
                          status: ContextUploadStatus.kUploadSuccessful,
                        } as Partial<ComposeboxFile>) as ComposeboxFile;
        freshComposebox.attachedContext = new Map([
          ['uuid-1' as unknown as UnguessableToken, regularFile],
          ['uuid-2' as unknown as UnguessableToken, tabFile],
        ]);

        freshComposebox.requestUpdate();
        await microtasksFinished();

        const filteredFiles = freshComposebox.getFilteredCarouselFiles();
        assertEquals(1, filteredFiles.length);
        assertEquals('image.png', filteredFiles[0]!.name);
      });

  test('does not filter tabs from carousel when flag is disabled', async () => {
    loadTimeData.overrideValues({
      tabFaviconChipsToCoinsEnabled: false,
    });

    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    const freshComposebox = document.createElement('test-composebox-mixin');
    document.body.appendChild(freshComposebox);

    const regularFile = ({
                          name: 'image.png',
                          type: 'image/png',
                          status: ContextUploadStatus.kUploadSuccessful,
                        } as Partial<ComposeboxFile>) as ComposeboxFile;
    const tabFile = ({
                      name: 'Google',
                      url: 'http://google.com',
                      status: ContextUploadStatus.kUploadSuccessful,
                    } as Partial<ComposeboxFile>) as ComposeboxFile;
    freshComposebox.attachedContext = new Map([
      ['uuid-1' as unknown as UnguessableToken, regularFile],
      ['uuid-2' as unknown as UnguessableToken, tabFile],
    ]);

    freshComposebox.requestUpdate();
    await microtasksFinished();

    const filteredFiles = freshComposebox.getFilteredCarouselFiles();
    assertEquals(2, filteredFiles.length);
  });

  test(
      'onOpenDriveUpload suppresses upload if disclaimer restricted',
      async () => {
        searchboxHandler.setResultFor(
            'getDriveDisclaimerStatus',
            Promise.resolve({status: DriveDisclaimerStatus.kRestricted}));

        await element.onOpenDriveUpload();

        assertEquals(
            1, searchboxHandler.getCallCount('getDriveDisclaimerStatus'));
        assertEquals(0, searchboxHandler.getCallCount('onDriveUploadClicked'));
      });

  test(
      'onOpenDriveUpload triggers upload if disclaimer not accepted',
      async () => {
        searchboxHandler.setResultFor(
            'getDriveDisclaimerStatus',
            Promise.resolve({status: DriveDisclaimerStatus.kNotAccepted}));
        searchboxHandler.setResultFor(
            'onDriveUploadClicked',
            Promise.resolve({response: {files: [], error: null}}));

        await element.onOpenDriveUpload();

        assertEquals(
            1, searchboxHandler.getCallCount('getDriveDisclaimerStatus'));
        assertEquals(1, searchboxHandler.getCallCount('onDriveUploadClicked'));
      });

  test('onOpenDriveUpload triggers upload if disclaimer accepted', async () => {
    searchboxHandler.setResultFor(
        'getDriveDisclaimerStatus',
        Promise.resolve({status: DriveDisclaimerStatus.kAccepted}));
    searchboxHandler.setResultFor(
        'onDriveUploadClicked',
        Promise.resolve({response: {files: [], error: null}}));

    await element.onOpenDriveUpload();

    assertEquals(1, searchboxHandler.getCallCount('getDriveDisclaimerStatus'));
    assertEquals(1, searchboxHandler.getCallCount('onDriveUploadClicked'));
  });

  test('addDriveUploads adds files to composebox', async () => {
    const photoToken = {high: 1n, low: 1n} as unknown as UnguessableToken;
    const videoToken = {high: 1n, low: 2n} as unknown as UnguessableToken;
    const photoIconUrl =
        'https://drive-thirdparty.googleusercontent.com/16/type/image/png';
    const videoIconUrl =
        'https://drive-thirdparty.googleusercontent.com/16/type/video/mp4';
    element.addDriveUploads([
      {
        token: photoToken,
        mimeType: 'image/png',
        fileName: 'file.png',
        iconUrl: photoIconUrl,
      },
      {
        token: videoToken,
        mimeType: 'video/mp4',
        fileName: 'clip.mp4',
        iconUrl: videoIconUrl,
      },
    ]);

    await microtasksFinished();
    assertTrue(element.attachedContext.has(photoToken));
    assertTrue(element.attachedContext.has(videoToken));
    const photo = element.attachedContext.get(photoToken)!;
    assertEquals('file.png', photo.name);
    assertEquals('image/png', photo.type);
    assertEquals(null, photo.dataUrl);
    assertEquals(null, photo.objectUrl);
    assertEquals(photoIconUrl, photo.iconUrl);
    const video = element.attachedContext.get(videoToken)!;
    assertEquals('clip.mp4', video.name);
    assertEquals('video/mp4', video.type);
    assertEquals(null, video.dataUrl);
    assertEquals(null, video.objectUrl);
    assertEquals(videoIconUrl, video.iconUrl);
    assertFalse(element.showDropdown);
  });

  test('addDriveUploads handles max files exceeded error', async () => {
    element.addDriveUploads([], DriveUploadError.kMaxFilesExceeded);
    await microtasksFinished();
    assertEquals(element.i18n('maxFilesReachedError'), element.errorMessage);
  });

  test('addDriveUploads handles size limit exceeded error', async () => {
    element.addDriveUploads([], DriveUploadError.kSizeLimitExceeded);
    await microtasksFinished();
    assertEquals(
        element.i18n(
            'composeboxFileUploadInvalidTooLarge',
            Math.floor(element.maxFileSize / (1024 * 1024))),
        element.errorMessage);
  });

  test('updateState calls addDriveUploads for drive uploads', async () => {
    const token = {high: 2n, low: 2n} as unknown as UnguessableToken;
    element.state = {
      text: 'hello',
      files: [{
        token,
        mimeType: 'image/png',
        fileName: 'file.png',
        iconUrl: 'icon',
      }],
      mode: 0,
      model: 0,
      // <if expr="not is_android">
      smartTabSharingActive: false,
      // </if>
    };
    await microtasksFinished();
    assertTrue(element.attachedContext.has(token));
    assertEquals('hello', element.input);
  });

  test('onInputStateChanged updates inputState property', async () => {
    const inputState = {
      allowedModels: [],
      allowedTools: [],
      allowedInputTypes: [],
      activeModel: ModelMode.kGeminiRegular,
      activeTool: ToolMode.kUnspecified,
      disabledModels: [],
      disabledTools: [],
      disabledInputTypes: [],
      inputTypeConfigs: [],
      toolConfigs: [],
      modelConfigs: [],
      toolsSectionConfig: null,
      modelSectionConfig: null,
      hintText: 'Hint',
      maxInputsByType: {},
      maxTotalInputs: 5,
      willFulfillInAim: true,
    } as unknown as InputState;
    element.onInputStateChanged(inputState);
    await microtasksFinished();
    assertDeepEquals(element.inputState, inputState);
    assertTrue(element.willFulfillInAim);
    assertTrue(element.hasAttribute('will-fulfill-in-aim'));

    element.onInputStateChanged({...inputState, willFulfillInAim: false});
    await microtasksFinished();
    assertFalse(element.willFulfillInAim);
    assertFalse(element.hasAttribute('will-fulfill-in-aim'));
  });

  test('NotifySessionStarted called on connectedCallback', () => {
    assertEquals(1, searchboxHandler.getCallCount('notifySessionStarted'));
  });

  test('clear button title changes with input text', async () => {
    const cancelIcon =
        element.getInputElement().shadowRoot.querySelector<HTMLElement>(
            '#cancelIcon')!;
    assertEquals(
        loadTimeData.getString('composeboxCancelButtonTitle'),
        cancelIcon.getAttribute('title'));

    await simulateUserTextInput(element.getInputElement(), 'Test');
    assertEquals(
        loadTimeData.getString('composeboxCancelButtonTitleInput'),
        cancelIcon.getAttribute('title'));
  });

  test(
      'updates state from state property with regular files and modes',
      async () => {
        assertEquals(0, searchboxHandler.getCallCount('setActiveToolMode'));
        assertEquals(0, searchboxHandler.getCallCount('setActiveModelMode'));

        const mockFile =
            new File(['test'], 'test.pdf', {type: 'application/pdf'});
        element.state = {
          text: 'hello world',
          files: [{file: mockFile}],
          mode: ToolMode.kDeepSearch,
          model: ModelMode.kGeminiRegular,
          // <if expr="not is_android">
          smartTabSharingActive: false,
          // </if>
        };
        await searchboxHandler.whenCalled('addFileContext');
        await element.updateComplete;

        assertEquals('hello world', element.input);
        assertEquals(1, element.attachedContext.size);
        assertEquals(1, searchboxHandler.getCallCount('setActiveToolMode'));
        assertEquals(
            ToolMode.kDeepSearch,
            searchboxHandler.getArgs('setActiveToolMode')[0][0]);
        assertEquals(1, searchboxHandler.getCallCount('setActiveModelMode'));
        assertEquals(
            ModelMode.kGeminiRegular,
            searchboxHandler.getArgs('setActiveModelMode')[0][0]);
        assertFalse(searchboxHandler.getArgs('setActiveModelMode')[0][1]);
      });

  test(
      'processFiles infers HEIC MIME type when file type is empty',
      async () => {
        // Some platforms report an empty type for uppercase `.HEIC` files.
        const dataTransfer = new DataTransfer();
        dataTransfer.items.add(new File(['test'], 'IMG_1234.HEIC', {type: ''}));

        element.processFiles(dataTransfer.files);
        await searchboxHandler.whenCalled('addFileContext');
        await element.updateComplete;

        assertEquals(
            'image/heic',
            searchboxHandler.getArgs('addFileContext')[0][0].mimeType);
        assertEquals(1, element.attachedContext.size);
        const attachment = [...element.attachedContext.values()][0]!;
        assertEquals('image/heic', attachment.type);
        assertEquals(InputType.kLensImage, attachment.inputType);
      });

  test(
      'updates state does not toggle off tool mode when already in that mode',
      async () => {
        const inputState = new MockInputState({activeTool: ToolMode.kImageGen});
        searchboxHandler.setPromiseResolveFor('getInputState', {
          state: inputState,
        });
        element.onInputStateChanged(inputState);
        await microtasksFinished();

        element.state = {
          text: 'make an image',
          files: [],
          mode: ToolMode.kImageGen,
          model: ModelMode.kUnspecified,
          // <if expr="not is_android">
          smartTabSharingActive: false,
          // </if>
        };
        await microtasksFinished();

        assertEquals(1, searchboxHandler.getCallCount('setActiveToolMode'));
        assertEquals(
            ToolMode.kImageGen,
            searchboxHandler.getArgs('setActiveToolMode')[0][0]);
      });

  test(
      'updates state from state property with browser file upload',
      async () => {
        const token = '00000000000000010000000000000002';
        const fileInfo: SelectedFileInfo = {
          fileName: 'test.png',
          mimeType: 'image/png',
          imageDataUrl: 'data:image/png;base64,AAAA',
          isDeletable: true,
          selectionTime: new Date(),
        };
        element.state = {
          text: '',
          files: [{token, fileInfo}],
          mode: ToolMode.kUnspecified,
          model: ModelMode.kUnspecified,
          // <if expr="not is_android">
          smartTabSharingActive: false,
          // </if>
        };
        await element.updateComplete;
        await microtasksFinished();

        assertEquals(1, element.files.size);
        const attachment = element.files.values().next().value;
        assertTrue(!!attachment);
        assertEquals('test.png', attachment.name);
        assertEquals('image/png', attachment.type);
        assertEquals(ContextUploadStatus.kUploadSuccessful, attachment.status);
      });

  test('navigating matches preserves or shrinks height lock', async () => {
    const originalBodyWidth = document.body.style.width;
    const originalBodyHeight = document.body.style.height;
    const originalElementWidth = element.style.width;
    const inputComponent = element.getInputElement();
    const originalResetHeight = inputComponent.resetHeight;

    try {
      document.body.style.width = '800px';
      document.body.style.height = '600px';
      element.style.width = '100%';

      const input = inputComponent.inputElement as HTMLTextAreaElement;
      const matchesElement = element.getDropdownElement();
      const wrapper = inputComponent.$.inputWrapper;

      // 1. Establish height lock with multiline text.
      const initialHeight = wrapper.clientHeight;
      input.value = 'line 1\nline 2\nline 3\nline 4\nline 5';
      input.dispatchEvent(new Event('input', {bubbles: true}));
      await microtasksFinished();
      await pollUntil(() => {
        return wrapper.clientHeight > initialHeight &&
            parseFloat(wrapper.style.minHeight) === wrapper.clientHeight;
      });
      const initialMinHeight = wrapper.style.minHeight;
      const tallHeight = wrapper.clientHeight;

      // 2. Shorten/delete text; the height lock is preserved.
      input.value = 'test';
      input.dispatchEvent(new Event('input', {bubbles: true}));
      await microtasksFinished();
      await new Promise<void>(resolve => {
        requestAnimationFrame(() => requestAnimationFrame(() => resolve()));
      });
      assertEquals(initialMinHeight, wrapper.style.minHeight);
      assertEquals(tallHeight, wrapper.clientHeight);

      let resetCount = 0;
      inputComponent.resetHeight = () => {
        resetCount++;
        originalResetHeight.call(inputComponent);
      };

      const matches = [
        createAutocompleteMatch({fillIntoEdit: 'test'}),
        createAutocompleteMatch({fillIntoEdit: 'test2'}),
        createAutocompleteMatch({fillIntoEdit: 'test3'}),
      ];
      element.result = {input: 'test', matches} as AutocompleteResult;
      await microtasksFinished();

      // 3. ArrowDown to suggestion with same text ('test') -> lock is NOT
      // reset.
      input.dispatchEvent(new KeyboardEvent(
          'keydown', {key: 'ArrowDown', bubbles: true, composed: true}));
      await microtasksFinished();
      assertEquals(0, matchesElement.selectedMatchIndex);
      assertEquals('test', element.input);
      assertEquals(0, resetCount);
      assertEquals(initialMinHeight, wrapper.style.minHeight);
      assertEquals(tallHeight, wrapper.clientHeight);

      // 4. ArrowDown to suggestion with different text ('test2') -> height lock
      // shrinks and does not bounce back.
      input.dispatchEvent(new KeyboardEvent(
          'keydown', {key: 'ArrowDown', bubbles: true, composed: true}));
      await microtasksFinished();
      assertEquals(1, matchesElement.selectedMatchIndex);
      assertEquals('test2', element.input);
      assertEquals(1, resetCount);

      await pollUntil(() => {
        return wrapper.style.minHeight !== '' &&
            parseFloat(wrapper.style.minHeight) <
            parseFloat(initialMinHeight) &&
            wrapper.clientHeight < tallHeight;
      });

      await new Promise<void>(resolve => {
        requestAnimationFrame(() => requestAnimationFrame(() => resolve()));
      });
      assertTrue(
          parseFloat(wrapper.style.minHeight) < parseFloat(initialMinHeight));
      assertTrue(wrapper.clientHeight < tallHeight);
    } finally {
      inputComponent.resetHeight = originalResetHeight;
      element.style.width = originalElementWidth;
      document.body.style.width = originalBodyWidth;
      document.body.style.height = originalBodyHeight;
    }
  });

  test('sets and deletes visual selection thumbnail', async () => {
    assertFalse(element.showFileCarousel);

    const thumbnailUrl = 'data:image/png;base64,sometestdata';
    const testToken =
        '12345678901234567890123456789012' as unknown as UnguessableToken;
    searchboxCallbackRouterRemote.addFileContext(testToken, {
      fileName: 'Visual Selection',
      mimeType: 'image/png',
      imageDataUrl: thumbnailUrl,
      isDeletable: true,
      selectionTime: new Date(),
    } as SelectedFileInfo);
    await searchboxCallbackRouterRemote.$.flushForTesting();
    await microtasksFinished();
    await element.updateComplete;

    assertTrue(element.showFileCarousel);
    const fileCarousel =
        element.shadowRoot.querySelector<ComposeboxFileCarouselElement>(
            '#carousel')!;
    assertTrue(!!fileCarousel);
    await fileCarousel.updateComplete;

    assertEquals(1, fileCarousel.files.length);
    assertEquals(testToken, fileCarousel.files[0]!.uuid);
    assertEquals(thumbnailUrl, fileCarousel.files[0]!.dataUrl);
    assertTrue(fileCarousel.files[0]!.isDeletable);

    const fileThumbnail =
        fileCarousel.shadowRoot.querySelector('cr-composebox-file-thumbnail');
    assertTrue(!!fileThumbnail);
    const removeImgButton =
        fileThumbnail.shadowRoot.querySelector<HTMLElement>('#removeImgButton');
    assertTrue(!!removeImgButton);
    removeImgButton.click();
    await element.updateComplete;

    assertEquals(1, searchboxHandler.getCallCount('deleteContext'));
    const [idArg, fromChip] = searchboxHandler.getArgs('deleteContext')[0]!;
    assertEquals(testToken, idArg);
    assertFalse(fromChip);
    assertFalse(element.showFileCarousel);
    assertFalse(!!element.shadowRoot.querySelector('#carousel'));
  });

  test('setVisualSelectionThumbnail not deletable', async () => {
    const thumbnailUrl = 'data:image/png;base64,sometestdata';
    const testToken =
        '12345678901234567890123456789013' as unknown as UnguessableToken;
    searchboxCallbackRouterRemote.addFileContext(testToken, {
      fileName: 'Visual Selection',
      mimeType: 'image/png',
      imageDataUrl: thumbnailUrl,
      isDeletable: false,
      selectionTime: new Date(),
    } as SelectedFileInfo);
    await searchboxCallbackRouterRemote.$.flushForTesting();
    await microtasksFinished();
    await element.updateComplete;

    assertTrue(element.showFileCarousel);
    const fileCarousel =
        element.shadowRoot.querySelector<ComposeboxFileCarouselElement>(
            '#carousel')!;
    assertTrue(!!fileCarousel);
    await fileCarousel.updateComplete;

    assertEquals(1, fileCarousel.files.length);
    assertFalse(fileCarousel.files[0]!.isDeletable);

    const fileThumbnail =
        fileCarousel.shadowRoot.querySelector('cr-composebox-file-thumbnail');
    assertTrue(!!fileThumbnail);
    const removeButton =
        fileThumbnail.shadowRoot.querySelector<HTMLElement>('#removeImgButton');
    assertEquals(null, removeButton);
  });

  test(
      'clears suggestInventory when properties change and has content',
      async () => {
        element.suggestInventory = SuggestInventory.kTravel;
        assertEquals(SuggestInventory.kTravel, element.suggestInventory);

        const emptyInputState =
            new MockInputState({activeTool: ToolMode.kUnspecified});
        element.onInputStateChanged(emptyInputState);
        await element.updateComplete;
        assertEquals(SuggestInventory.kTravel, element.suggestInventory);

        const toolInputState =
            new MockInputState({activeTool: ToolMode.kDeepSearch});
        element.onInputStateChanged(toolInputState);
        await element.updateComplete;
        assertEquals(null, element.suggestInventory);
      });

  test('delete tool chip', async () => {
    element.composeboxSource = 'TestEmbedder';
    const inputState = new MockInputState({activeTool: ToolMode.kDeepSearch});
    element.onInputStateChanged(inputState);
    await element.updateComplete;

    element.handleToolClick(ToolMode.kDeepSearch);
    await element.updateComplete;

    assertEquals(1, searchboxHandler.getCallCount('setActiveToolMode'));
    assertEquals(
        ToolMode.kUnspecified,
        searchboxHandler.getArgs('setActiveToolMode')[0][0]);

    const metricName =
        'ContextualSearch.UserAction.InputStateDeletion.TestEmbedder';
    assertEquals(
        1,
        metrics.count(metricName, ContextualSearchInputStateDeletionType.TOOL));
  });

  test(
      'handleToolClick does not toggle off when allowToggleOff is false',
      async () => {
        element.composeboxSource = 'TestEmbedder';
        const inputState =
            new MockInputState({activeTool: ToolMode.kDeepSearch});
        element.onInputStateChanged(inputState);
        await microtasksFinished();

        element.handleToolClick(
            ToolMode.kDeepSearch, /*allowToggleOff=*/ false);
        await microtasksFinished();

        assertEquals(1, searchboxHandler.getCallCount('setActiveToolMode'));
        assertEquals(
            ToolMode.kDeepSearch,
            searchboxHandler.getArgs('setActiveToolMode')[0][0]);

        const metricName =
            'ContextualSearch.UserAction.InputStateDeletion.TestEmbedder';
        assertEquals(
            0,
            metrics.count(
                metricName, ContextualSearchInputStateDeletionType.TOOL));
      });

  test('setDefaultModel uses activeModel from backend', async () => {
    const inputState = new MockInputState({
      allowedModels: [ModelMode.kGeminiRegular, ModelMode.kGeminiPro],
      activeModel: ModelMode.kGeminiPro,
      modelConfigs: [
        {
          model: ModelMode.kGeminiRegular,
          aimUrlParams: [],
          menuLabel: 'Regular',
          hintText: 'Hint Regular',
          menuTooltip: '',
          icon: 0,
        },
        {
          model: ModelMode.kGeminiPro,
          aimUrlParams: [{paramKey: 'xyz', paramValue: '1'}],
          menuLabel: 'Pro',
          hintText: 'Hint Pro',
          menuTooltip: '',
          icon: 0,
        },
      ],
      modelSectionConfig: null,
    });
    element.onInputStateChanged(inputState);
    await element.updateComplete;

    element.setDefaultModel();

    assertEquals(1, searchboxHandler.getCallCount('setActiveModelMode'));
    assertEquals(
        ModelMode.kGeminiPro,
        searchboxHandler.getArgs('setActiveModelMode')[0][0]);
    assertFalse(searchboxHandler.getArgs('setActiveModelMode')[0][1]);
  });

  test(
      'setDefaultModel skips the default model with dynamic AIM fulfillment',
      async () => {
        const inputState = new MockInputState({
          allowedModels: [ModelMode.kGeminiRegular, ModelMode.kGeminiPro],
          activeModel: ModelMode.kUnspecified,
        });
        element.onInputStateChanged(inputState);
        await element.updateComplete;

        element.dynamicAimFulfillmentEnabled = false;
        element.setDefaultModel();

        assertEquals(1, searchboxHandler.getCallCount('setActiveModelMode'));
        assertEquals(
            ModelMode.kGeminiRegular,
            searchboxHandler.getArgs('setActiveModelMode')[0][0]);
        assertFalse(searchboxHandler.getArgs('setActiveModelMode')[0][1]);

        searchboxHandler.resetResolver('setActiveModelMode');
        element.dynamicAimFulfillmentEnabled = true;
        element.setDefaultModel();

        assertEquals(0, searchboxHandler.getCallCount('setActiveModelMode'));
      });

  test(
      'updateState skips the default model with dynamic AIM fulfillment',
      async () => {
        const inputState = new MockInputState({
          allowedModels: [ModelMode.kGeminiRegular, ModelMode.kGeminiPro],
          activeModel: ModelMode.kUnspecified,
        });
        element.onInputStateChanged(inputState);
        await element.updateComplete;

        element.dynamicAimFulfillmentEnabled = true;
        element.state = {
          text: 'query',
          files: [],
          mode: ToolMode.kUnspecified,
          model: ModelMode.kUnspecified,
          // <if expr="not is_android">
          smartTabSharingActive: false,
          // </if>
        };
        await element.updateComplete;
        await microtasksFinished();

        assertEquals(1, searchboxHandler.getCallCount('setActiveModelMode'));
        assertEquals(
            ModelMode.kUnspecified,
            searchboxHandler.getArgs('setActiveModelMode')[0][0]);
        assertFalse(searchboxHandler.getArgs('setActiveModelMode')[0][1]);
      });

  test('updateState selects the default model to enter AI Mode', async () => {
    element.onInputStateChanged(new MockInputState({
      allowedModels: [ModelMode.kGeminiRegular, ModelMode.kGeminiPro],
      activeModel: ModelMode.kUnspecified,
    }));
    await element.updateComplete;
    element.dynamicAimFulfillmentEnabled = true;

    await element.updateState({
      text: '',
      files: [],
      mode: ToolMode.kUnspecified,
      model: ModelMode.kUnspecified,
      enterAimMode: true,
      // <if expr="not is_android">
      smartTabSharingActive: false,
      // </if>
    });
    assertEquals(
        ModelMode.kGeminiRegular,
        searchboxHandler.getArgs('setActiveModelMode')[0][0]);

    // When `allowedModels` is empty, `enterAimMode` falls back to
    // `kGeminiRegular` under dynamic AIM fulfillment, but stays `kUnspecified`
    // when dynamic AIM fulfillment is disabled.
    element.onInputStateChanged(new MockInputState({
      allowedModels: [],
      activeModel: ModelMode.kUnspecified,
    }));
    await element.updateComplete;
    searchboxHandler.resetResolver('setActiveModelMode');

    await element.updateState({
      text: '',
      files: [],
      mode: ToolMode.kUnspecified,
      model: ModelMode.kUnspecified,
      enterAimMode: true,
      // <if expr="not is_android">
      smartTabSharingActive: false,
      // </if>
    });
    assertEquals(
        ModelMode.kGeminiRegular,
        searchboxHandler.getArgs('setActiveModelMode')[0][0]);

    element.dynamicAimFulfillmentEnabled = false;
    searchboxHandler.resetResolver('setActiveModelMode');
    await element.updateState({
      text: '',
      files: [],
      mode: ToolMode.kUnspecified,
      model: ModelMode.kUnspecified,
      enterAimMode: true,
      // <if expr="not is_android">
      smartTabSharingActive: false,
      // </if>
    });
    assertEquals(
        ModelMode.kUnspecified,
        searchboxHandler.getArgs('setActiveModelMode')[0][0]);
  });

  test(
      'updateState applies model and AI Mode before querying autocomplete',
      async () => {
        element.showZps = true;
        element.dynamicAimFulfillmentEnabled = true;
        element.onInputStateChanged(new MockInputState({
          allowedModels: [ModelMode.kGeminiRegular, ModelMode.kGeminiPro],
          activeModel: ModelMode.kUnspecified,
          willFulfillInAim: false,
        }));
        await element.updateComplete;

        const callOrder: string[] = [];
        searchboxHandler.setResultMapperFor(
            'setActiveModelMode', (model: number) => {
              callOrder.push(`setActiveModelMode:${model}`);
            });
        searchboxHandler.setResultMapperFor('queryAutocomplete', () => {
          callOrder.push('queryAutocomplete');
        });

        await element.updateState({
          text: '',
          files: [],
          mode: ToolMode.kUnspecified,
          model: ModelMode.kUnspecified,
          enterAimMode: true,
          // <if expr="not is_android">
          smartTabSharingActive: false,
          // </if>
        });
        assertDeepEquals(
            [
              `setActiveModelMode:${ModelMode.kGeminiRegular}`,
              'queryAutocomplete',
            ],
            callOrder);

        // Also applies an explicit model before querying autocomplete when
        // dynamic AIM fulfillment is off.
        callOrder.length = 0;
        element.dynamicAimFulfillmentEnabled = false;
        await element.updateState({
          text: '',
          files: [],
          mode: ToolMode.kUnspecified,
          model: ModelMode.kGeminiPro,
          // <if expr="not is_android">
          smartTabSharingActive: false,
          // </if>
        });
        assertDeepEquals(
            [
              `setActiveModelMode:${ModelMode.kGeminiPro}`,
              'queryAutocomplete',
            ],
            callOrder);
      });

  test(
      'onAimButtonClick ENTER refreshes ZPS after entering AI Mode when ' +
          'showZps is enabled',
      async () => {
        element.showZps = true;
        element.dynamicAimFulfillmentEnabled = true;
        element.onInputStateChanged(new MockInputState({
          allowedModels: [ModelMode.kGeminiRegular, ModelMode.kGeminiPro],
          activeModel: ModelMode.kUnspecified,
          willFulfillInAim: false,
        }));
        await element.updateComplete;

        const callOrder: string[] = [];
        searchboxHandler.setResultMapperFor(
            'setActiveModelMode', (model: number) => {
              callOrder.push(`setActiveModelMode:${model}`);
            });
        searchboxHandler.setResultMapperFor(
            'stopAutocomplete', (clearResult: boolean) => {
              callOrder.push(`stopAutocomplete:${clearResult}`);
            });
        searchboxHandler.setResultMapperFor('queryAutocomplete', () => {
          callOrder.push('queryAutocomplete');
        });

        element.onAimButtonClick(new CustomEvent('aim-button-click', {
          detail: new MouseEvent('click'),
        }));
        assertDeepEquals(
            [
              `setActiveModelMode:${ModelMode.kGeminiRegular}`,
              'stopAutocomplete:true',
              'queryAutocomplete',
            ],
            callOrder);

        // When showZps is disabled, ENTER still enters AI Mode without
        // querying autocomplete.
        callOrder.length = 0;
        element.showZps = false;
        element.onAimButtonClick(new CustomEvent('aim-button-click', {
          detail: new MouseEvent('click'),
        }));
        assertDeepEquals(
            [`setActiveModelMode:${ModelMode.kGeminiRegular}`], callOrder);
      });

  test(
      'onModelClick refreshes autocomplete only when entering AI Mode from ' +
          'SRP and suggestions are applicable',
      async () => {
        element.showZps = true;
        element.dynamicAimFulfillmentEnabled = true;
        element.onInputStateChanged(new MockInputState({
          allowedModels: [ModelMode.kGeminiRegular, ModelMode.kGeminiPro],
          activeModel: ModelMode.kUnspecified,
          willFulfillInAim: false,
        }));
        await element.updateComplete;

        const callOrder: string[] = [];
        searchboxHandler.setResultMapperFor(
            'setActiveModelMode', (model: number) => {
              callOrder.push(`setActiveModelMode:${model}`);
            });
        searchboxHandler.setResultMapperFor(
            'stopAutocomplete', (clearResult: boolean) => {
              callOrder.push(`stopAutocomplete:${clearResult}`);
            });
        searchboxHandler.setResultMapperFor('queryAutocomplete', () => {
          callOrder.push('queryAutocomplete');
        });

        // Picking a model while in SRP mode enters AI Mode, then clears and
        // re-queries ZPS.
        element.onModelClick(new CustomEvent('model-click', {
          detail: {model: ModelMode.kGeminiRegular},
        }));
        assertDeepEquals(
            [
              `setActiveModelMode:${ModelMode.kGeminiRegular}`,
              'stopAutocomplete:true',
              'queryAutocomplete',
            ],
            callOrder);

        // Switching models while already in AI Mode (including when dynamic
        // AIM fulfillment is disabled) does not re-query autocomplete.
        element.onInputStateChanged(new MockInputState({
          allowedModels: [ModelMode.kGeminiRegular, ModelMode.kGeminiPro],
          activeModel: ModelMode.kGeminiRegular,
          willFulfillInAim: true,
        }));
        await element.updateComplete;
        callOrder.length = 0;
        element.onModelClick(new CustomEvent('model-click', {
          detail: {model: ModelMode.kGeminiPro},
        }));
        assertDeepEquals(
            [`setActiveModelMode:${ModelMode.kGeminiPro}`], callOrder);

        // Back in SRP mode with showZps disabled and empty input, entering AI
        // Mode does not query autocomplete.
        element.onInputStateChanged(new MockInputState({
          allowedModels: [ModelMode.kGeminiRegular, ModelMode.kGeminiPro],
          activeModel: ModelMode.kUnspecified,
          willFulfillInAim: false,
        }));
        await element.updateComplete;
        callOrder.length = 0;
        element.showZps = false;
        element.input = '';
        element.onModelClick(new CustomEvent('model-click', {
          detail: {model: ModelMode.kGeminiRegular},
        }));
        assertDeepEquals(
            [`setActiveModelMode:${ModelMode.kGeminiRegular}`], callOrder);

        // In SRP mode with showZps disabled and non-empty input, entering AI
        // Mode refreshes typed autocomplete.
        callOrder.length = 0;
        element.input = 'hello';
        element.onModelClick(new CustomEvent('model-click', {
          detail: {model: ModelMode.kGeminiRegular},
        }));
        assertDeepEquals(
            [
              `setActiveModelMode:${ModelMode.kGeminiRegular}`,
              'stopAutocomplete:true',
              'queryAutocomplete',
            ],
            callOrder);

        // While submitting, entering AI Mode does not query autocomplete.
        callOrder.length = 0;
        element.showZps = true;
        element.submitting = true;
        element.onModelClick(new CustomEvent('model-click', {
          detail: {model: ModelMode.kGeminiRegular},
        }));
        assertDeepEquals(
            [`setActiveModelMode:${ModelMode.kGeminiRegular}`], callOrder);
      });

  test('empty input computes canSubmitFilesAndInput as false', async () => {
    await simulateUserTextInput(element.getInputElement(), '');
    assertFalse(element.canSubmitFilesAndInput);
  });

  test(
      'whitespace input computes canSubmitFilesAndInput as false', async () => {
        await simulateUserTextInput(element.getInputElement(), ' ');
        assertFalse(element.canSubmitFilesAndInput);
      });

  test(
      'submitQuery is a no-op when canSubmitFilesAndInput is false',
      async () => {
        assertEquals(0, searchboxHandler.getCallCount('submitQuery'));
        assertEquals(0, searchboxHandler.getCallCount('openAutocompleteMatch'));

        await simulateUserTextInput(element.getInputElement(), '');
        assertFalse(element.canSubmitFilesAndInput);

        element.submitQuery();
        assertEquals(0, searchboxHandler.getCallCount('submitQuery'));
        assertEquals(0, searchboxHandler.getCallCount('openAutocompleteMatch'));
      });

  test('metrics are recorded for ToolMode clicks', () => {
    element.composeboxSource = 'TestEmbedder';

    const metricName =
        'TestEmbedder.AimEntrypoint.AimPopup.ContextualElement.Clicked';
    element.onToolClick(new CustomEvent('tool-click', {
      detail: {toolMode: ToolMode.kDeepSearch},
    }));
    assertEquals(1, metrics.count(metricName, ContextType.DEEP_RESEARCH));
    assertEquals(1, metrics.count(`${metricName}.DeepResearch`, 0));

    element.onToolClick(new CustomEvent('tool-click', {
      detail: {toolMode: ToolMode.kCanvas},
    }));
    assertEquals(1, metrics.count(metricName, ContextType.CANVAS));
    assertEquals(1, metrics.count(`${metricName}.Canvas`, 0));

    element.onToolClick(new CustomEvent('tool-click', {
      detail: {toolMode: ToolMode.kImageGen},
    }));
    assertEquals(1, metrics.count(metricName, ContextType.IMAGE_GEN));
    assertEquals(1, metrics.count(`${metricName}.ImageGen`, 0));
  });

  test('metrics are recorded for ModelMode clicks', () => {
    element.composeboxSource = 'TestEmbedder';

    const metricName =
        'TestEmbedder.AimEntrypoint.AimPopup.ContextualElement.Clicked';
    element.onModelClick(new CustomEvent('model-click', {
      detail: {model: ModelMode.kGeminiProAutoroute},
    }));
    assertEquals(1, metrics.count(metricName, ContextType.AUTO_MODEL));
    assertEquals(1, metrics.count(`${metricName}.AutoModel`, 0));

    element.onModelClick(new CustomEvent('model-click', {
      detail: {model: ModelMode.kGeminiPro},
    }));
    assertEquals(1, metrics.count(metricName, ContextType.THINKING_MODEL));
    assertEquals(1, metrics.count(`${metricName}.ThinkingModel`, 0));

    element.onModelClick(new CustomEvent('model-click', {
      detail: {model: ModelMode.kGeminiRegular},
    }));
    assertEquals(1, metrics.count(metricName, ContextType.REGULAR_MODEL));
    assertEquals(1, metrics.count(`${metricName}.RegularModel`, 0));

    element.onModelClick(new CustomEvent('model-click', {
      detail: {model: ModelMode.kGeminiProNoGenUi},
    }));
    assertEquals(1, metrics.count(metricName, ContextType.PRO_NO_GEN_UI_MODEL));
    assertEquals(1, metrics.count(`${metricName}.ProNoGenUiModel`, 0));
  });

  test(
      'metrics are recorded for tools and models outside the Mojom enums',
      () => {
        element.composeboxSource = 'TestEmbedder';

        const metricName =
            'TestEmbedder.AimEntrypoint.AimPopup.ContextualElement.Clicked';
        const unknownKey = 999;
        element.onToolClick(new CustomEvent('tool-click', {
          detail: {toolMode: unknownKey},
        }));
        element.onModelClick(new CustomEvent('model-click', {
          detail: {model: unknownKey},
        }));
        assertEquals(2, metrics.count(metricName, ContextType.UNKNOWN));
        assertEquals(2, metrics.count(`${metricName}.Unknown`, 0));
      });

  test('metrics are recorded for file uploads', () => {
    element.composeboxSource = 'TestEmbedder';

    const metricName =
        'TestEmbedder.AimEntrypoint.AimPopup.ContextualElement.Clicked';

    element.onOpenImageUpload();
    assertEquals(1, metrics.count(metricName, ContextType.IMAGE));
    assertEquals(1, metrics.count(`${metricName}.Image`, 0));

    element.onOpenFileUpload();
    assertEquals(1, metrics.count(metricName, ContextType.FILE));
    assertEquals(1, metrics.count(`${metricName}.File`, 0));
  });

  test('metrics are recorded for tab additions', () => {
    element.composeboxSource = 'TestEmbedder';

    const metricName =
        'TestEmbedder.AimEntrypoint.AimPopup.ContextualElement.Clicked';

    element.onAddTabContext(new CustomEvent('add-tab-context', {
      detail: {
        id: 1,
        title: 'Title',
        url: 'http://test.com',
        delayUpload: false,
        origin: TabAttachmentSource.kOther,
      },
    }));
    assertEquals(1, metrics.count(metricName, ContextType.TAB));
    assertEquals(1, metrics.count(`${metricName}.Tab`, 0));
  });

  test('session abandoned on cancel button click', async () => {
    element.suggestInventory = SuggestInventory.kTravel;
    await element.updateComplete;

    const whenCloseComposebox =
        eventToPromise<CustomEvent<{composeboxText: string}>>(
            'close-composebox', element);
    const cancelIcon =
        element.getInputElement().shadowRoot.querySelector<HTMLElement>(
            '#cancelIcon')!;
    cancelIcon.click();
    const event = await whenCloseComposebox;
    assertEquals('', event.detail.composeboxText);
    assertEquals(1, searchboxHandler.getCallCount('clearFiles'));
    assertEquals(null, element.suggestInventory);
  });

  test('session abandoned on esc click', async () => {
    element.closeOnEscape = true;
    await simulateUserTextInput(element.getInputElement(), 'test');
    element.suggestInventory = SuggestInventory.kTravel;
    await element.updateComplete;

    const whenCloseComposebox =
        eventToPromise<CustomEvent<{composeboxText: string}>>(
            'close-composebox', element);
    element.getWrapperElement().dispatchEvent(
        new KeyboardEvent('keydown', {key: 'Escape'}));
    await element.updateComplete;

    const event = await whenCloseComposebox;
    assertEquals('test', event.detail.composeboxText);
    assertEquals(1, searchboxHandler.getCallCount('clearFiles'));
    assertEquals(null, element.suggestInventory);
  });

  test('close-composebox marks closes that follow a submit', async () => {
    type CloseEvent =
        CustomEvent<{composeboxText: string, afterSubmit: boolean}>;

    // A modifier submit closes the composebox right after submitting.
    await simulateUserTextInput(element.getInputElement(), 'test');
    let whenCloseComposebox =
        eventToPromise<CloseEvent>('close-composebox', element);
    element.submitQuery(
        new KeyboardEvent('keydown', {key: 'Enter', ctrlKey: true}));
    assertEquals(1, searchboxHandler.getCallCount('submitQuery'));
    assertTrue((await whenCloseComposebox).detail.afterSubmit);

    // So does a modifier click on a match.
    whenCloseComposebox =
        eventToPromise<CloseEvent>('close-composebox', element);
    element.onMatchClick(new CustomEvent(
        'match-click',
        {detail: {ctrlKey: true, metaKey: false, shiftKey: false}}));
    assertTrue((await whenCloseComposebox).detail.afterSubmit);

    // Any other close is a dismissal.
    whenCloseComposebox =
        eventToPromise<CloseEvent>('close-composebox', element);
    element.closeComposebox();
    assertFalse((await whenCloseComposebox).detail.afterSubmit);
  });

  // <if expr="not is_android">
  test('STS reset on dismiss', async () => {
    // Enable STS.
    element.smartTabSharingVisible = true;
    element.smartTabSharingActive = true;
    await element.updateComplete;

    // Dismissing without submit should reset.
    searchboxHandler.resetResolver('resetSmartTabSharing');
    searchboxHandler.setResultFor(
        'resetSmartTabSharing', Promise.resolve({active: false}));
    element.closeComposebox(/*afterSubmit=*/ false);
    // Cleared synchronously to prevent flashing.
    assertFalse(element.smartTabSharingActive);

    await searchboxHandler.whenCalled('resetSmartTabSharing');
    await microtasksFinished();
    assertFalse(element.smartTabSharingActive);

    // Set it active again.
    element.smartTabSharingActive = true;
    await element.updateComplete;

    // Submitting should NOT reset.
    searchboxHandler.resetResolver('resetSmartTabSharing');
    element.closeComposebox(/*afterSubmit=*/ true);
    await microtasksFinished();
    assertEquals(0, searchboxHandler.getCallCount('resetSmartTabSharing'));
    assertTrue(element.smartTabSharingActive);
  });
  // </if>

  test(
      'esc clears input instead of closing when closeOnEscape is false and has content',
      async () => {
        element.closeOnEscape = false;
        await simulateUserTextInput(element.getInputElement(), 'test');
        await element.updateComplete;

        const closePromise = eventToPromise('close-composebox', element);
        let closed = false;
        closePromise.then(() => closed = true);

        element.getWrapperElement().dispatchEvent(
            new KeyboardEvent('keydown', {key: 'Escape'}));
        await element.updateComplete;

        assertFalse(closed);
        assertEquals('', element.getInputElement().input);
        assertEquals(1, searchboxHandler.getCallCount('clearFiles'));
      });

  test(
      'clearAllInputs clears restored tabs if querySubmitted is false',
      async () => {
        element.contextManagementInComposeboxEnabled = false;
        element.aimThreadRestoredTabs = [{
          tabId: 1,
          title: 'Stale Tab',
          url: 'about:blank?1',
          showInCurrentTabChip: false,
          showInPreviousTabChip: false,
          isLoading: false,
          recentTab: false,
          lastActive: {internalValue: 0n},
        }];
        element.hasCachedSubmittedTabsThisTurn = true;

        // Call `clearAllInputs` with `querySubmitted = true`.
        element.clearAllInputs(
            /* querySubmitted= */ true,
            /* shouldBlockAutoSuggestedTabs= */ false);
        await microtasksFinished();

        // Verify: `aimThreadRestoredTabs` is NOT cleared.
        assertEquals(1, element.aimThreadRestoredTabs.length);
        assertTrue(element.hasCachedSubmittedTabsThisTurn);

        // Call `clearAllInputs` with `querySubmitted = false`.
        element.clearAllInputs(
            /* querySubmitted= */ false,
            /* shouldBlockAutoSuggestedTabs= */ false);
        await microtasksFinished();

        // Verify: `aimThreadRestoredTabs` is cleared.
        assertEquals(0, element.aimThreadRestoredTabs.length);
        assertFalse(element.hasCachedSubmittedTabsThisTurn);
      });

  // With dynamic AIM fulfillment, clearing the model leaves AI Mode, so
  // clearing the inputs must keep the model and closing must clear it.
  test('clearing keeps the model and closing clears it', async () => {
    element.onInputStateChanged(new MockInputState({
      allowedModels: [ModelMode.kGeminiRegular],
      activeModel: ModelMode.kGeminiRegular,
    }));
    await element.updateComplete;

    element.clearAllInputs(
        /* querySubmitted= */ false,
        /* shouldBlockAutoSuggestedTabs= */ false);
    await microtasksFinished();
    assertEquals(0, searchboxHandler.getCallCount('setActiveModelMode'));

    element.closeComposebox();
    await microtasksFinished();
    assertEquals(1, searchboxHandler.getCallCount('setActiveModelMode'));
    assertEquals(
        ModelMode.kUnspecified,
        searchboxHandler.getArgs('setActiveModelMode')[0][0]);
  });

  test('Omnibox keepMenuOpenOnTabSelect returns false by default', () => {
    assertFalse(element.keepMenuOpenOnTabSelect);
  });

  test(
      'keepMenuOpenForMultiSelection is gated by keepMenuOpenOnTabSelect',
      async () => {
        element.contextManagementInComposeboxEnabled = true;
        let openMenuCalled = false;
        element.getContextEntrypointElement = () => {
          return {
            openMenuForMultiSelection: () => {
              openMenuCalled = true;
            },
          } as ContextualEntrypointAndMenuElement;
        };

        // Gating flag off: returns early
        Object.defineProperty(element, 'keepMenuOpenOnTabSelect', {
          get: () => false,
          configurable: true,
        });
        await element.keepMenuOpenForMultiSelection();
        assertFalse(openMenuCalled);

        // Gating flag on: calls openMenuForMultiSelection
        Object.defineProperty(element, 'keepMenuOpenOnTabSelect', {
          get: () => true,
          configurable: true,
        });
        await element.keepMenuOpenForMultiSelection();
        assertTrue(openMenuCalled);

        // Context management disabled: always keeps menu open regardless of
        // gating flag
        element.contextManagementInComposeboxEnabled = false;
        Object.defineProperty(element, 'keepMenuOpenOnTabSelect', {
          get: () => false,
          configurable: true,
        });
        openMenuCalled = false;
        await element.keepMenuOpenForMultiSelection();
        assertTrue(openMenuCalled);
      });

  test(
      'keepMenuOpenForMultiSelection called on add/delete tab context',
      async () => {
        element.contextManagementInComposeboxEnabled = true;
        let keepMenuOpenCalled = false;
        element.keepMenuOpenForMultiSelection = () => {
          keepMenuOpenCalled = true;
          return Promise.resolve();
        };

        await element.onAddTabContext(new CustomEvent('add-tab-context', {
          detail: {
            id: 1,
            title: 'Test',
            url: 'about:blank',  // Mojo converts obj to str.
            delayUpload: false,
            origin: TabAttachmentSource.kContextMenu,
          },
        }));
        assertTrue(keepMenuOpenCalled);

        keepMenuOpenCalled = false;
        await element.onDeleteTabContext(new CustomEvent('delete-tab-context', {
          detail: {
            tabId: 1,
          },
        }));
        assertTrue(keepMenuOpenCalled);
      });

  test('onContextMenuClosed sets shareTabsFlyoutOpen to false', async () => {
    element.shareTabsFlyoutOpen = true;
    await element.onContextMenuClosed();
    assertFalse(element.shareTabsFlyoutOpen);
  });

  // Restored tabs are tabs that the server has said it has received. These are
  // used as tabs that persist across queries.
  test(
      'clearAllInputs respects contextManagementInComposeboxEnabled' +
          ' flag for resetRestoredTabs',
      async () => {
        element.aimThreadRestoredTabs = [{
          tabId: 1,
          title: 'Restored Tab',
          url: 'about:blank?1',
          showInCurrentTabChip: false,
          showInPreviousTabChip: false,
          isLoading: false,
          recentTab: false,
          lastActive: {internalValue: 0n},
        }];

        // Query submitted (querySubmitted = true): restored tabs are NOT
        // reset regardless of flag.
        element.clearAllInputs(
            /* querySubmitted= */ true,
            /* shouldBlockAutoSuggestedTabs= */ false);
        await microtasksFinished();
        assertEquals(1, element.aimThreadRestoredTabs.length);

        // Flag OFF: "clearAllInputs(querySubmitted = false)" resets restored
        // tabs (clear all button pressed).
        element.contextManagementInComposeboxEnabled = false;
        element.clearAllInputs(
            /* querySubmitted= */ false,
            /* shouldBlockAutoSuggestedTabs= */ false);
        await microtasksFinished();
        assertEquals(0, element.aimThreadRestoredTabs.length);

        // Reset restored tabs.
        element.aimThreadRestoredTabs = [{
          tabId: 1,
          title: 'Restored Tab',
          url: 'about:blank?1',
          showInCurrentTabChip: false,
          showInPreviousTabChip: false,
          isLoading: false,
          recentTab: false,
          lastActive: {internalValue: 0n},
        }];

        // Explicit new thread / resetRestoredTabs clears restored tabs
        // regardless of flag.
        element.resetRestoredTabs();
        await microtasksFinished();
        assertEquals(0, element.aimThreadRestoredTabs.length);

        // Reset restored tabs.
        element.aimThreadRestoredTabs = [{
          tabId: 1,
          title: 'Restored Tab',
          url: 'about:blank?1',
          showInCurrentTabChip: false,
          showInPreviousTabChip: false,
          isLoading: false,
          recentTab: false,
          lastActive: {internalValue: 0n},
        }];

        // Flag ON: "clearAllInputs(querySubmitted = false)" (clear all button
        // pressed) preserves restored tabs.
        element.contextManagementInComposeboxEnabled = true;
        element.clearAllInputs(
            /* querySubmitted= */ false,
            /* shouldBlockAutoSuggestedTabs= */ false);
        await microtasksFinished();
        assertEquals(1, element.aimThreadRestoredTabs.length);

        // Query submitted "(querySubmitted = true)": restored tabs are NOT
        // reset regardless of flag.
        element.clearAllInputs(
            /* querySubmitted= */ true,
            /* shouldBlockAutoSuggestedTabs= */ false);
        await microtasksFinished();
        assertEquals(1, element.aimThreadRestoredTabs.length);

        // Explicit new thread / resetRestoredTabs clears restored tabs
        // regardless of flag.
        element.resetRestoredTabs();
        await microtasksFinished();
        assertEquals(0, element.aimThreadRestoredTabs.length);

        // Reset restored tabs.
        element.aimThreadRestoredTabs = [{
          tabId: 1,
          title: 'Restored Tab',
          url: 'about:blank?1',
          showInCurrentTabChip: false,
          showInPreviousTabChip: false,
          isLoading: false,
          recentTab: false,
          lastActive: {internalValue: 0n},
        }];

        // Flag ON, but source is Omnibox: "clearAllInputs(querySubmitted =
        // false)" (clear all button pressed) resets restored tabs.
        element.contextManagementInComposeboxEnabled = true;
        element.composeboxSource = 'Omnibox';
        element.clearAllInputs(
            /* querySubmitted= */ false,
            /* shouldBlockAutoSuggestedTabs= */ false);
        await microtasksFinished();
        assertEquals(0, element.aimThreadRestoredTabs.length);
      });

  test(
      'undeletableFiles preserves non-deletable files but' +
          ' after, submitCleanup clears tabs',
      async () => {
        const dummyToken1 = {
          high: 1n,
          low: 1n,
        } as unknown as UnguessableToken;
        const dummyToken2 = {
          high: 2n,
          low: 2n,
        } as unknown as UnguessableToken;

        const undeletableFile = ComposeboxFile.createFromFile(
            dummyToken1, {name: 'file.pdf', type: 'application/pdf'},
            ContextUploadStatus.kUploadSuccessful, {isDeletable: false});

        const tabFile = ComposeboxFile.createFromTab(
            dummyToken2, 123, 'Tab Title',
            {url: 'about:blank'} as unknown as Url, {isDeletable: false});

        element.attachedContext = new Map([
          [dummyToken1, undeletableFile],
          [dummyToken2, tabFile],
        ]);
        element.addedTabsIds = new Map([[123, dummyToken2]]);

        // Submit cleanup deletes active turn tabs regardless of `isDeletable`.
        element.submitCleanup();
        await microtasksFinished();

        // Verify: tab is deleted, but non-deletable file remains.
        assertFalse(element.attachedContext.has(dummyToken2));
        assertTrue(element.attachedContext.has(dummyToken1));
      });

  test(
      'onVoicePermissionChanged updates isListening and dispatches event',
      async () => {
        element.inVoiceSearchMode = true;
        element.hasVoiceSearchError = false;
        element.isListening = true;
        await element.updateComplete;

        let eventPromise =
            eventToPromise<CustomEvent<VoicePermissionPromptState>>(
                'voice-permission-prompt-changed', element);

        element.onVoicePermissionChanged(
            new CustomEvent('voice-permission-changed', {
              detail: {
                isOpened: true,
                height: 100,
                width: 100,
              },
            }));
        const event = await eventPromise;
        await element.updateComplete;

        assertEquals(100, event.detail.height);
        assertEquals(100, event.detail.width);
        assertTrue(event.detail.isOpened);
        assertFalse(element.isListening);

        // Reset tracker and test closing event:
        eventPromise = eventToPromise<CustomEvent<VoicePermissionPromptState>>(
            'voice-permission-prompt-changed', element);

        element.onVoicePermissionChanged(
            new CustomEvent('voice-permission-changed', {
              detail: {
                isOpened: false,
                height: 0,
                width: 0,
              },
            }));
        const closeEvent = await eventPromise;
        await element.updateComplete;

        assertFalse(closeEvent.detail.isOpened);
        assertTrue(element.isListening);
      });

  test('voice permission opened event not fired if size is 0', async () => {
    element.inVoiceSearchMode = true;
    element.hasVoiceSearchError = false;
    element.isListening = true;
    await element.updateComplete;

    let eventFired = false;
    element.addEventListener('voice-permission-prompt-changed', () => {
      eventFired = true;
    });

    // Directly call mixin event handler with height 0 width 0.
    element.onVoicePermissionChanged(
        new CustomEvent('voice-permission-changed', {
          detail: {
            isOpened: true,
            height: 0,
            width: 0,
          },
        }));
    await element.updateComplete;

    assertFalse(eventFired);
    assertFalse(element.isListening);
  });

  test(
      'isVoicePermissionPromptOpen reactively updates isListening',
      async () => {
        element.inVoiceSearchMode = true;
        element.hasVoiceSearchError = false;
        await element.updateComplete;
        assertTrue(element.isListening);

        element.isVoicePermissionPromptOpen = true;
        await element.updateComplete;
        assertFalse(element.isListening);

        element.isVoicePermissionPromptOpen = false;
        await element.updateComplete;
        assertTrue(element.isListening);
      });

  test(
      'voiceSearchEndCleanup clears stuck permission prompt state',
      async () => {
        searchboxHandler.setPromiseResolveFor(
            'getPageClassification', {metricSource: ''});
        element.showVoiceSearch = true;
        element.inVoiceSearchMode = true;
        element.hasVoiceSearchError = false;
        await element.updateComplete;

        const voiceSearch =
            element.shadowRoot.querySelector<ComposeboxVoiceSearchElement>(
                '#voiceSearch');
        assertTrue(!!voiceSearch);
        voiceSearch.isPermissionPromptOpen = true;

        element.onVoicePermissionChanged(
            new CustomEvent('voice-permission-changed', {
              detail: {
                isOpened: true,
                height: 200,
                width: 300,
              },
            }));
        await element.updateComplete;

        assertTrue(voiceSearch.classList.contains('permission-prompt-showing'));
        assertTrue(element.$.animatedSearchElement.classList.contains(
            'permission-prompt-showing'));
        assertEquals(
            '200px',
            voiceSearch.style.getPropertyValue(
                '--cr_composebox_minimum_height'));
        assertEquals(
            '300px',
            voiceSearch.style.getPropertyValue(
                '--cr_composebox_minimum_width'));

        const closeEventPromise =
            eventToPromise<CustomEvent<VoicePermissionPromptState>>(
                'voice-permission-prompt-changed', element);

        element.voiceSearchEndCleanup();
        const closeEvent = await closeEventPromise;
        await element.updateComplete;

        assertFalse(
            voiceSearch.classList.contains('permission-prompt-showing'));
        assertFalse(element.$.animatedSearchElement.classList.contains(
            'permission-prompt-showing'));
        assertEquals(
            '',
            voiceSearch.style.getPropertyValue(
                '--cr_composebox_minimum_height'));
        assertEquals(
            '',
            voiceSearch.style.getPropertyValue(
                '--cr_composebox_minimum_width'));
        assertFalse(voiceSearch.isPermissionPromptOpen);
        assertFalse(closeEvent.detail.isOpened);
      });

  test('resetSession clears stuck permission prompt state', async () => {
    searchboxHandler.setPromiseResolveFor(
        'getPageClassification', {metricSource: ''});
    element.showVoiceSearch = true;
    element.inVoiceSearchMode = true;
    element.hasVoiceSearchError = false;
    await element.updateComplete;

    const voiceSearch =
        element.shadowRoot.querySelector<ComposeboxVoiceSearchElement>(
            '#voiceSearch');
    assertTrue(!!voiceSearch);
    voiceSearch.isPermissionPromptOpen = true;

    element.onVoicePermissionChanged(
        new CustomEvent('voice-permission-changed', {
          detail: {
            isOpened: true,
            height: 220,
            width: 320,
          },
        }));
    await element.updateComplete;

    const closeEventPromise =
        eventToPromise<CustomEvent<VoicePermissionPromptState>>(
            'voice-permission-prompt-changed', element);

    element.resetSession();
    const closeEvent = await closeEventPromise;
    await element.updateComplete;

    assertFalse(voiceSearch.classList.contains('permission-prompt-showing'));
    assertFalse(element.$.animatedSearchElement.classList.contains(
        'permission-prompt-showing'));
    assertEquals(
        '',
        voiceSearch.style.getPropertyValue('--cr_composebox_minimum_height'));
    assertEquals(
        '',
        voiceSearch.style.getPropertyValue('--cr_composebox_minimum_width'));
    assertFalse(voiceSearch.isPermissionPromptOpen);
    assertFalse(closeEvent.detail.isOpened);
  });

  test('handleFuseboxAction maps state and preserves hint', async () => {
    const request = createFuseboxActionRequest(
        {
          preferredInventory: SuggestInventory.kTravel,
          preselectedModel: ModelMode.kGeminiRegular,
          preselectedTool: ToolMode.kDeepSearch,
        },
        'query');
    await element.handleFuseboxAction(request);
    const state = element.state!;
    assertDeepEquals(request.files, state.files);
    assertEquals(ModelMode.kGeminiRegular, state.model);
    assertEquals(ToolMode.kDeepSearch, state.mode);
    assertEquals(SuggestInventory.kTravel, state.suggestInventory);
    assertEquals(request.suggestion, state.text);

    await element.handleFuseboxAction(
        {suggestion: 'without action', files: []});
    assertEquals(ModelMode.kUnspecified, element.state!.model);
    assertEquals(ToolMode.kUnspecified, element.state!.mode);

    element.input = 'existing input';
    await element.handleFuseboxAction(createFuseboxActionRequest(
        {queryActionOverride: QueryActionOverride.kHint}, 'action hint'));
    await microtasksFinished();
    await element.updateComplete;
    assertEquals('existing input', element.input);
    assertEquals('action hint', element.inputPlaceholder);

    element.onInputStateChanged(new MockInputState({hintText: 'server hint'}));
    await microtasksFinished();
    await element.updateComplete;
    assertEquals('action hint', element.inputPlaceholder);
  });

  test(
      'handleFuseboxAction shows a non-empty hint as placeholder', async () => {
        element.onInputStateChanged(
            new MockInputState({hintText: 'Ask anything'}));
        await microtasksFinished();
        await element.updateComplete;
        assertEquals('Ask anything', element.inputPlaceholder);

        await element.handleFuseboxAction(createFuseboxActionRequest(
            {queryActionOverride: QueryActionOverride.kHint},
            'Describe your task'));
        await microtasksFinished();
        await element.updateComplete;
        assertEquals('', element.state!.text);
        assertEquals('', element.input);
        assertEquals('Describe your task', element.inputPlaceholder);
      });

  test(
      'handleFuseboxAction keeps default placeholder for empty hint',
      async () => {
        element.onInputStateChanged(
            new MockInputState({hintText: 'Ask anything'}));
        await microtasksFinished();
        await element.updateComplete;
        assertEquals('Ask anything', element.inputPlaceholder);

        await element.handleFuseboxAction(createFuseboxActionRequest(
            {queryActionOverride: QueryActionOverride.kHint}, ''));
        await microtasksFinished();
        await element.updateComplete;
        assertEquals('', element.input);
        assertEquals('Ask anything', element.inputPlaceholder);
      });

  test('handleFuseboxAction keeps the tool hint for tool chips', async () => {
    element.onInputStateChanged(new MockInputState({hintText: 'Ask anything'}));
    await microtasksFinished();
    await element.updateComplete;

    await element.handleFuseboxAction(createFuseboxActionRequest(
        {
          queryActionOverride: QueryActionOverride.kPaste,
          preselectedTool: ToolMode.kImageGen,
        },
        ''));
    element.onInputStateChanged(new MockInputState(
        {hintText: 'Ask anything', activeTool: ToolMode.kImageGen}));
    await microtasksFinished();
    await element.updateComplete;
    assertEquals('Describe your image', element.inputPlaceholder);
  });

  test('handleFuseboxAction focuses the input for paste actions', async () => {
    const inputComponent = element.getInputElement();
    const isInputFocused = () =>
        inputComponent.shadowRoot.activeElement === inputComponent.inputElement;

    // Hint actions only update the placeholder, so they leave focus alone.
    inputComponent.inputElement.blur();
    await element.handleFuseboxAction(createFuseboxActionRequest(
        {queryActionOverride: QueryActionOverride.kHint}, 'action hint'));
    await microtasksFinished();
    assertFalse(isInputFocused());

    // Paste actions prefill the input, so it is focused with the caret at the
    // end rather than highlighting the text.
    await element.handleFuseboxAction(createFuseboxActionRequest(
        {queryActionOverride: QueryActionOverride.kPaste}, 'pasted text'));
    await microtasksFinished();
    assertTrue(isInputFocused());
    assertEquals('pasted text', element.state!.text);
    const inputElement = inputComponent.inputElement as HTMLTextAreaElement;
    assertEquals('pasted text', inputElement.value);
    assertEquals('pasted text'.length, inputElement.selectionStart);
    assertEquals('pasted text'.length, inputElement.selectionEnd);
  });

  test('handleFuseboxAction dispatches input sources', async () => {
    element.contextMenuEnabled = true;
    const fileInputs = element.$.fileInputs;
    const originalFilePicker = fileInputs.openFilePicker;
    const originalImagePicker = fileInputs.openImagePicker;
    const originalVoiceHandler = element.onVoiceSearchButtonClick;
    const effects: string[] = [];
    const run = (inputSource: InputSource) =>
        element.handleFuseboxAction(createInputSourceRequest(inputSource));
    fileInputs.openFilePicker = () => effects.push('file');
    fileInputs.openImagePicker = () => effects.push('gallery');
    element.onVoiceSearchButtonClick = () => effects.push('voice');

    try {
      await Promise.all([
        InputSource.kInputSourceFilePicker,
        InputSource.kInputSourceGallery,
        InputSource.kInputSourceVoice,
      ].map(run));
      assertDeepEquals(['file', 'gallery', 'voice'], effects);

      const originalGetter = element.getFileInputsElement;
      try {
        element.getFileInputsElement = () => null;
        await Promise.all([
          InputSource.kInputSourceFilePicker,
          InputSource.kInputSourceGallery,
        ].map(run));
      } finally {
        element.getFileInputsElement = originalGetter;
      }

      await Promise.all([
        InputSource.kInputSourceCamera,
        InputSource.kInputSourceUnspecified,
      ].map(run));
      assertDeepEquals(['file', 'gallery', 'voice'], effects);
    } finally {
      fileInputs.openFilePicker = originalFilePicker;
      fileInputs.openImagePicker = originalImagePicker;
      element.onVoiceSearchButtonClick = originalVoiceHandler;
    }
  });

  test('handleFuseboxAction guards and opens tab picker', async () => {
    await element.updateComplete;
    const mixinView: ComposeboxEmbedderMixinInterface = element;
    const originalGetter = mixinView.getContextEntrypointElement;
    const inputStateCalls = searchboxHandler.getCallCount('getInputState');
    const recentTabsCalls = searchboxHandler.getCallCount('getRecentTabs');

    try {
      mixinView.getContextEntrypointElement = () =>
          document.createElement('cr-composebox-contextual-entrypoint-button');
      element.inputState = null;

      const blocked = element.handleFuseboxAction(
          createInputSourceRequest(InputSource.kInputSourceTabPicker));
      assertEquals(
          inputStateCalls, searchboxHandler.getCallCount('getInputState'));
      await blocked;
      assertEquals(
          recentTabsCalls, searchboxHandler.getCallCount('getRecentTabs'));
      assertFalse(element.shareTabsFlyoutOpen);
    } finally {
      mixinView.getContextEntrypointElement = originalGetter;
    }

    element.inputState =
        new MockInputState({allowedInputTypes: [InputType.kLensImage]});
    await element.updateComplete;
    const menu = element.$.contextEntrypoint;
    await menu.updateComplete;
    const button =
        menu.shadowRoot.querySelector<ContextualEntrypointButtonElement>(
            '#entrypointButton')!;
    await button.updateComplete;
    const entrypoint =
        button.shadowRoot.querySelector<HTMLElement>('#entrypoint')!;
    let clicked = false;
    entrypoint.addEventListener('click', () => clicked = true);
    searchboxHandler.resetResolver('getRecentTabs');
    searchboxHandler.setPromiseResolveFor('getRecentTabs', {tabs: []});

    await element.handleFuseboxAction(
        createInputSourceRequest(InputSource.kInputSourceTabPicker));
    assertEquals(1, searchboxHandler.getCallCount('getRecentTabs'));
    assertTrue(element.shareTabsFlyoutOpen);
    assertTrue(clicked);
  });

  // <if expr="not is_android">
  test(
      'connectedCallback calls getSmartTabSharingActive when' +
          ' smartTabSharingVisible pre-set to true',
      async () => {
        searchboxHandler.setResultMapperFor(
            'getSmartTabSharingActive', () => Promise.resolve({active: true}));

        const newElement = document.createElement('test-composebox-mixin');
        newElement.smartTabSharingVisible = true;
        document.body.appendChild(newElement);
        await searchboxHandler.whenCalled('getSmartTabSharingActive');
        await microtasksFinished();
        await newElement.updateComplete;

        assertEquals(
            1, searchboxHandler.getCallCount('getSmartTabSharingActive'));
        assertTrue(newElement.smartTabSharingActive);
        document.body.removeChild(newElement);
      });

  test(
      'connectedCallback does NOT call getSmartTabSharingActive when' +
          ' smartTabSharingVisible is false',
      async () => {
        const newElement = document.createElement('test-composebox-mixin');
        newElement.smartTabSharingVisible = false;
        document.body.appendChild(newElement);
        await newElement.updateComplete;

        assertEquals(
            0, searchboxHandler.getCallCount('getSmartTabSharingActive'));
        assertFalse(newElement.smartTabSharingActive);
        document.body.removeChild(newElement);
      });

  test(
      'host template .prop binding triggers getSmartTabSharingActive' +
          ' at child mount',
      async () => {
        searchboxHandler.setResultMapperFor(
            'getSmartTabSharingActive', () => Promise.resolve({active: true}));

        const host = document.createElement('div');
        host.innerHTML = getTrustedHtml(`
          <test-composebox-mixin smart-tab-sharing-visible></test-composebox-mixin>
        `);
        document.body.appendChild(host);

        const newElement = host.querySelector<TestComposeboxMixinElement>(
            'test-composebox-mixin');
        assertTrue(!!newElement);

        await searchboxHandler.whenCalled('getSmartTabSharingActive');
        await microtasksFinished();
        await newElement.updateComplete;

        assertEquals(
            1, searchboxHandler.getCallCount('getSmartTabSharingActive'));
        assertTrue(newElement.smartTabSharingActive);
        document.body.removeChild(host);
      });

  test(
      'observeSmartTabSharingActive clears files, addedTabsIds and resets' +
          ' restored tabs when smartTabSharingVisible is true and active' +
          ' becomes false',
      async () => {
        const dummyToken = {
          high: 1n,
          low: 1n,
        } as unknown as UnguessableToken;
        const tab = {
          tabId: 10,
          title: 'Restored Tab',
          url: 'about:blank?10',
          showInCurrentTabChip: false,
          showInPreviousTabChip: false,
          isLoading: false,
          recentTab: false,
          lastActive: {internalValue: 0n},
        };
        const tabFile = ComposeboxFile.createFromTab(
            dummyToken, 10, 'Restored Tab', 'about:blank?10');

        element.contextManagementInComposeboxEnabled = false;
        element.smartTabSharingVisible = true;
        element.smartTabSharingActive = true;
        element.files = new Map([[dummyToken, tabFile]]);
        element.addedTabsIds = new Map([[10, dummyToken]]);
        element.aimThreadRestoredTabs = [tab];

        searchboxCallbackRouterRemote.updateSmartTabSharingActive(false);
        await searchboxCallbackRouterRemote.$.flushForTesting();
        await microtasksFinished();

        assertFalse(element.smartTabSharingActive);
        assertEquals(0, element.files.size);
        assertEquals(0, element.addedTabsIds.size);
        assertEquals(0, element.aimThreadRestoredTabs.length);
      });

  test(
      'observeSmartTabSharingActive clears files, addedTabsIds and preserves' +
          ' restored tabs when smartTabSharingVisible is true and active' +
          ' becomes true',
      async () => {
        const dummyToken = {
          high: 1n,
          low: 1n,
        } as unknown as UnguessableToken;
        const tab = {
          tabId: 10,
          title: 'Restored Tab',
          url: 'about:blank?10',
          showInCurrentTabChip: false,
          showInPreviousTabChip: false,
          isLoading: false,
          recentTab: false,
          lastActive: {internalValue: 0n},
        };
        const tabFile = ComposeboxFile.createFromTab(
            dummyToken, 10, 'Restored Tab', 'about:blank?10');

        element.smartTabSharingVisible = true;
        element.smartTabSharingActive = false;
        element.files = new Map([[dummyToken, tabFile]]);
        element.addedTabsIds = new Map([[10, dummyToken]]);
        element.aimThreadRestoredTabs = [tab];

        searchboxCallbackRouterRemote.updateSmartTabSharingActive(true);
        await searchboxCallbackRouterRemote.$.flushForTesting();
        await microtasksFinished();

        assertTrue(element.smartTabSharingActive);
        assertEquals(0, element.files.size);
        assertEquals(0, element.addedTabsIds.size);
        assertEquals(1, element.aimThreadRestoredTabs.length);
      });

  test(
      'observeSmartTabSharingActive preserves addedTabsIds and restored tabs' +
          ' when smartTabSharingVisible is false and active becomes false',
      async () => {
        const dummyToken = {
          high: 1n,
          low: 1n,
        } as unknown as UnguessableToken;
        const tab = {
          tabId: 10,
          title: 'Restored Tab',
          url: 'about:blank?10',
          showInCurrentTabChip: false,
          showInPreviousTabChip: false,
          isLoading: false,
          recentTab: false,
          lastActive: {internalValue: 0n},
        };

        element.smartTabSharingVisible = false;
        element.smartTabSharingActive = true;
        element.addedTabsIds = new Map([[10, dummyToken]]);
        element.aimThreadRestoredTabs = [tab];

        searchboxCallbackRouterRemote.updateSmartTabSharingActive(false);
        await searchboxCallbackRouterRemote.$.flushForTesting();
        await microtasksFinished();

        assertFalse(element.smartTabSharingActive);
        assertEquals(1, element.addedTabsIds.size);
        assertTrue(element.addedTabsIds.has(10));
        assertEquals(1, element.aimThreadRestoredTabs.length);
      });

  test(
      'observeSmartTabSharingActive clears addedTabsIds when' +
          ' smartTabSharingVisible is true and active becomes false',
      async () => {
        const dummyToken = {
          high: 1n,
          low: 1n,
        } as unknown as UnguessableToken;

        element.smartTabSharingVisible = true;
        element.addedTabsIds = new Map([[10, dummyToken]]);

        searchboxCallbackRouterRemote.updateSmartTabSharingActive(false);
        await searchboxCallbackRouterRemote.$.flushForTesting();
        await microtasksFinished();

        assertFalse(element.smartTabSharingActive);
        assertEquals(0, element.addedTabsIds.size);
      });

  test(
      'clearManualTabs deletes tabs except excludedUuid and keeps non-tab' +
          ' files',
      () => {
        const manualTab = ComposeboxFile.createFromTab(
            'manual-tab-uuid', 1, 'Manual Tab', 'https://example.com/1');
        const excludedTab = ComposeboxFile.createFromTab(
            'excluded-tab-uuid', 2, 'Excluded Tab', 'https://example.com/2');
        const uploadedFile = ComposeboxFile.createFromFile(
            'file-uuid', {name: 'doc.pdf', type: 'application/pdf'},
            ContextUploadStatus.kUploadSuccessful);

        element.attachedContext = new Map([
          [manualTab.uuid, manualTab],
          [excludedTab.uuid, excludedTab],
          [uploadedFile.uuid, uploadedFile],
        ]);
        element.addedTabsIds = new Map([
          [1, manualTab.uuid],
          [2, excludedTab.uuid],
        ]);
        searchboxHandler.resetResolver('deleteContext');

        element.clearManualTabs(excludedTab.uuid);

        assertFalse(element.attachedContext.has(manualTab.uuid));
        assertTrue(element.attachedContext.has(excludedTab.uuid));
        assertTrue(element.attachedContext.has(uploadedFile.uuid));
        assertFalse(element.addedTabsIds.has(1));
        assertTrue(element.addedTabsIds.has(2));
        assertEquals(1, searchboxHandler.getCallCount('deleteContext'));
        assertDeepEquals(
            [manualTab.uuid, false],
            searchboxHandler.getArgs('deleteContext')[0]);

        element.clearManualTabs();

        assertFalse(element.attachedContext.has(excludedTab.uuid));
        assertTrue(element.attachedContext.has(uploadedFile.uuid));
        assertEquals(0, element.addedTabsIds.size);
        assertEquals(2, searchboxHandler.getCallCount('deleteContext'));
      });

  test(
      'observeSmartTabSharingActive preserves restored tabs when' +
          ' contextManagementInComposeboxEnabled is true and composeboxSource' +
          ' is not Omnibox',
      async () => {
        const dummyToken: UnguessableToken = 'dummy-token';
        const tab = {
          tabId: 10,
          title: 'Restored Tab',
          url: 'about:blank?10',
          showInCurrentTabChip: false,
          showInPreviousTabChip: false,
          isLoading: false,
          recentTab: false,
          lastActive: {internalValue: 0n},
        };

        element.contextManagementInComposeboxEnabled = true;
        element.composeboxSource = 'ContextualTasks';
        element.smartTabSharingVisible = true;
        element.smartTabSharingActive = true;
        element.addedTabsIds = new Map([[10, dummyToken]]);
        element.aimThreadRestoredTabs = [tab];

        searchboxCallbackRouterRemote.updateSmartTabSharingActive(false);
        await searchboxCallbackRouterRemote.$.flushForTesting();
        await microtasksFinished();

        assertFalse(element.smartTabSharingActive);
        assertEquals(0, element.addedTabsIds.size);
        assertEquals(1, element.aimThreadRestoredTabs.length);
      });

  test('resetSession resets submitting, input, tool, and models', async () => {
    element.submitting = true;
    element.input = 'previous query';
    const inputState = new MockInputState();
    inputState.activeTool = ToolMode.kDeepSearch;
    inputState.activeModel = ModelMode.kGeminiPro;
    element.inputState = inputState;

    element.resetSession();
    await microtasksFinished();

    assertFalse(element.submitting);
    assertEquals('', element.input);
    assertTrue(searchboxHandler.getCallCount('setActiveToolMode') >= 1);
    assertDeepEquals(
        [ToolMode.kUnspecified, /*isSetByServer=*/ false],
        searchboxHandler.getArgs('setActiveToolMode').at(-1));
    assertEquals(1, searchboxHandler.getCallCount('setActiveModelMode'));
    assertDeepEquals(
        [ModelMode.kUnspecified, /*isSetByServer=*/ false],
        searchboxHandler.getArgs('setActiveModelMode')[0]);
  });

  // <if expr="not is_android">
  test(
      'resetSession resets smart tab sharing and adopts the browser value',
      async () => {
        element.smartTabSharingVisible = true;
        element.smartTabSharingActive = true;
        await microtasksFinished();
        searchboxHandler.setResultMapperFor(
            'resetSmartTabSharing', () => Promise.resolve({active: false}));

        element.resetSession();
        await searchboxHandler.whenCalled('resetSmartTabSharing');
        await microtasksFinished();

        assertEquals(1, searchboxHandler.getCallCount('resetSmartTabSharing'));
        assertFalse(element.smartTabSharingActive);
        // Not a user toggle.
        assertEquals(
            0, searchboxHandler.getCallCount('setSmartTabSharingActive'));
      });

  test(
      'resetSession adopts the default-on value from the browser', async () => {
        element.smartTabSharingVisible = true;
        element.smartTabSharingActive = false;
        await microtasksFinished();
        searchboxHandler.setResultMapperFor(
            'resetSmartTabSharing', () => Promise.resolve({active: true}));

        element.resetSession();
        await searchboxHandler.whenCalled('resetSmartTabSharing');
        await microtasksFinished();

        assertTrue(element.smartTabSharingActive);
      });

  test(
      'resetSession does not reset smart tab sharing when not visible',
      async () => {
        element.smartTabSharingVisible = false;
        await microtasksFinished();

        element.resetSession();
        await microtasksFinished();

        assertEquals(0, searchboxHandler.getCallCount('resetSmartTabSharing'));
      });

  test('resetSession skips resetSmartTabSharing when submitting', async () => {
    element.smartTabSharingVisible = true;
    element.smartTabSharingActive = true;
    element.submitting = true;
    await microtasksFinished();

    element.resetSession();
    await microtasksFinished();

    assertEquals(0, searchboxHandler.getCallCount('resetSmartTabSharing'));
    assertFalse(element.submitting);
  });

  test(
      'resetSession does not overwrite smart tab sharing updated before ' +
          'reset resolves',
      async () => {
        element.smartTabSharingVisible = true;
        element.smartTabSharingActive = true;
        await microtasksFinished();

        let resolveReset: (value: {active: boolean}) => void;
        const resetPromise = new Promise<{active: boolean}>(resolve => {
          resolveReset = resolve;
        });
        searchboxHandler.setResultMapperFor(
            'resetSmartTabSharing', () => resetPromise);

        element.resetSession();
        await searchboxHandler.whenCalled('resetSmartTabSharing');

        // An intervening update arrives before the reset resolves.
        searchboxCallbackRouterRemote.updateSmartTabSharingActive(true);
        await microtasksFinished();
        assertTrue(element.smartTabSharingActive);

        // Reset resolves with default-off.
        resolveReset!({active: false});
        await microtasksFinished();

        // The stale reset reply is ignored.
        assertTrue(element.smartTabSharingActive);
      });
  // </if>

  test(
      'hasTabs returns true when tab files are present and tabFaviconChipsToCoinsEnabled is true',
      () => {
        element.tabFaviconChipsToCoinsEnabled = true;
        const tabFile = ComposeboxFile.createFromTab(
            'tab-uuid', 1, 'Example Tab', 'https://example.com');
        element.attachedContext = new Map([[tabFile.uuid, tabFile]]);
        assertTrue(element.hasTabs());
      });

  test(
      'hasTabs returns false when tab files are present but tabFaviconChipsToCoinsEnabled is false',
      () => {
        element.tabFaviconChipsToCoinsEnabled = false;
        const tabFile = ComposeboxFile.createFromTab(
            'tab-uuid', 1, 'Example Tab', 'https://example.com');
        element.attachedContext = new Map([[tabFile.uuid, tabFile]]);
        assertFalse(element.hasTabs());
      });

  test(
      'hasTabs returns true when smartTabSharingActive is true regardless of files',
      () => {
        element.attachedContext = new Map();
        element.smartTabSharingActive = true;
        assertTrue(element.hasTabs());
      });

  test(
      'hasTabs returns false when no tab files and smartTabSharingActive is false',
      () => {
        element.attachedContext = new Map();
        element.smartTabSharingActive = false;
        assertFalse(element.hasTabs());
      });
  // </if>

  test(
      'ComposeboxInputModel correctly computes tabs, files, and query state',
      () => {
        const tabFile = ComposeboxFile.createFromTab(
            'tab-uuid', 1, 'Tab 1', 'https://example.com');
        const imageFile = ComposeboxFile.createFromFile(
            'img-uuid', {name: 'image.png', type: 'image/png'});
        const unimodalFile = ComposeboxFile.createFromFile(
            'uni-uuid', {name: 'unimodal.png', type: 'image/png'},
            ContextUploadStatus.kUploadSuccessful, {supportsUnimodal: true});

        const emptyModel = new ComposeboxInputModel();
        assertFalse(emptyModel.hasTabs());
        assertFalse(emptyModel.hasNonTabFiles());
        assertFalse(emptyModel.hasFiles());
        assertFalse(emptyModel.hasMultipleFiles());
        assertEquals(0, emptyModel.getNonTabFileNum());
        assertEquals(0, emptyModel.getSharedTabs().length);
        assertFalse(emptyModel.hasValidQuery());
        assertFalse(emptyModel.hasContent());
        assertFalse(emptyModel.canSubmit());

        const tabModel = new ComposeboxInputModel({
          attachedContext: new Map([[tabFile.uuid, tabFile]]),
          tabFaviconChipsToCoinsEnabled: true,
        });
        assertTrue(tabModel.hasTabs());
        assertFalse(tabModel.hasNonTabFiles());
        assertTrue(tabModel.hasFiles());
        assertFalse(tabModel.hasMultipleFiles());
        assertEquals(0, tabModel.getNonTabFileNum());
        assertEquals(1, tabModel.getSharedTabs().length);
        assertEquals('Tab 1', tabModel.getSharedTabs()[0]!.title);
        assertTrue(tabModel.canSubmit());

        const mixedModel = new ComposeboxInputModel({
          attachedContext:
              new Map([[tabFile.uuid, tabFile], [imageFile.uuid, imageFile]]),
          tabFaviconChipsToCoinsEnabled: true,
        });
        assertTrue(mixedModel.hasTabs());
        assertTrue(mixedModel.hasNonTabFiles());
        assertTrue(mixedModel.hasFiles());
        assertTrue(mixedModel.hasMultipleFiles());
        assertEquals(1, mixedModel.getNonTabFileNum());

        const stsModel = new ComposeboxInputModel({
          smartTabSharingActive: true,
        });
        assertTrue(stsModel.hasTabs());
        assertTrue(stsModel.hasMultipleFiles());

        const unimodalModel = new ComposeboxInputModel({
          attachedContext: new Map([[unimodalFile.uuid, unimodalFile]]),
        });
        assertTrue(unimodalModel.hasUnimodalFile());
        assertTrue(unimodalModel.hasValidQuery());

        const textModel = new ComposeboxInputModel({
          input: 'hello world',
        });
        assertTrue(textModel.hasValidQuery());
        assertTrue(textModel.hasContent());

        const toolModel = new ComposeboxInputModel({
          activeTool: ToolMode.kDeepSearch,
        });
        assertTrue(toolModel.hasContent());
      });

  test('ComposeboxInputModel derives isLoading from upload status', () => {
    const pending = ComposeboxFile.createFromTab(
        'pending-uuid', 1, 'Tab 1', 'https://a.com',
        {status: ContextUploadStatus.kUploadStarted});
    const done = ComposeboxFile.createFromTab(
        'done-uuid', 2, 'Tab 2', 'https://b.com',
        {status: ContextUploadStatus.kUploadSuccessful});
    const model = new ComposeboxInputModel({
      attachedContext: new Map([[pending.uuid, pending], [done.uuid, done]]),
      tabFaviconChipsToCoinsEnabled: true,
    });

    const tabs = model.getSharedTabs();
    assertTrue(tabs.find(t => t.tabId === 1)!.isLoading);
    assertFalse(tabs.find(t => t.tabId === 2)!.isLoading);
  });

  test(
      'shared tab stays loading until upload completes, in sync with submit',
      async () => {
        element.tabFaviconChipsToCoinsEnabled = true;
        await simulateUserTextInput(element.getInputElement(), 'query');

        const token = 'slow-tab-uuid';
        const tabFile = ComposeboxFile.createFromTab(
            token, 7, 'Slow Tab', 'https://slow.example.com',
            {status: ContextUploadStatus.kUploadStarted});
        element.attachedContext = new Map([[token, tabFile]]);
        // The tab strip already reports the page as loaded, which is the
        // scenario from b/568757957: the skeleton used to clear here even
        // though the upload (and therefore submit) was still pending.
        element.tabSuggestions = [{
          tabId: 7,
          title: 'Slow Tab',
          url: 'https://slow.example.com',
          showInCurrentTabChip: false,
          showInPreviousTabChip: false,
          isLoading: false,
          recentTab: false,
          lastActive: {internalValue: 0n},
        }];
        await microtasksFinished();

        assertTrue(element.getSharedTabs()[0]!.isLoading);
        assertFalse(element.canSubmitFilesAndInput);

        element.updateFileStatus(
            token, ContextUploadStatus.kUploadSuccessful, null);
        await microtasksFinished();

        assertFalse(element.getSharedTabs()[0]!.isLoading);
        assertTrue(element.canSubmitFilesAndInput);
      });

  test(
      'getSharedTabs marks a delayed tab loading until its snapshot is ready',
      () => {
        const pendingFile = ComposeboxFile.createFromTab(
            'tab-uuid', 1, 'Tab 1', 'https://example.com',
            {delayUpload: true, status: ContextUploadStatus.kUploadStarted});
        element.attachedContext = new Map([[pendingFile.uuid, pendingFile]]);
        assertTrue(element.getSharedTabs()[0]!.isLoading);

        const readyFile = ComposeboxFile.createFromTab(
            'tab-uuid', 1, 'Tab 1', 'https://example.com', {delayUpload: true});
        element.attachedContext = new Map([[readyFile.uuid, readyFile]]);
        assertFalse(element.getSharedTabs()[0]!.isLoading);
      });

  test(
      'element inputModel reflects element state and delegates getters', () => {
        element.tabFaviconChipsToCoinsEnabled = true;
        element.smartTabSharingActive = false;
        element.input = '';
        element.attachedContext = new Map();

        assertFalse(element.hasTabs());
        assertFalse(element.hasNonTabFiles());
        assertFalse(element.hasFiles());
        assertFalse(element.hasMultipleFiles());
        assertEquals(element.inputModel.hasTabs(), element.hasTabs());
        assertEquals(
            element.inputModel.hasNonTabFiles(), element.hasNonTabFiles());
        assertEquals(element.inputModel.hasFiles(), element.hasFiles());
        assertEquals(
            element.inputModel.hasMultipleFiles(), element.hasMultipleFiles());
        assertEquals(
            element.inputModel.canSubmit(), element.computeSubmitEnabled());

        // When Smart Tab Sharing is active with no attached context,
        // hasMultipleFiles is true even though hasFiles is false.
        element.smartTabSharingActive = true;
        assertFalse(element.hasFiles());
        assertTrue(element.hasMultipleFiles());
        assertEquals(
            element.inputModel.hasMultipleFiles(), element.hasMultipleFiles());
        assertEquals(
            element.inputModel.canSubmit(), element.computeSubmitEnabled());
        element.smartTabSharingActive = false;

        const tabFile = ComposeboxFile.createFromTab(
            'tab-uuid', 10, 'Tab Title', 'https://example.com/tab');
        const imgFile = ComposeboxFile.createFromFile(
            'img-uuid', {name: 'photo.jpg', type: 'image/jpeg'});
        element.attachedContext =
            new Map([[tabFile.uuid, tabFile], [imgFile.uuid, imgFile]]);

        assertTrue(element.hasTabs());
        assertTrue(element.hasNonTabFiles());
        assertTrue(element.hasFiles());
        assertTrue(element.hasMultipleFiles());
        assertTrue(element.computeSubmitEnabled());
        assertEquals(element.inputModel.hasTabs(), element.hasTabs());
        assertEquals(
            element.inputModel.hasNonTabFiles(), element.hasNonTabFiles());
        assertEquals(element.inputModel.hasFiles(), element.hasFiles());
        assertEquals(
            element.inputModel.hasMultipleFiles(), element.hasMultipleFiles());
        assertEquals(
            element.inputModel.canSubmit(), element.computeSubmitEnabled());
      });

  test('updateFileStatus does not return error for unattached token', () => {
    const unattachedToken = 'unattached-token-123';
    const result = element.updateFileStatus(
        unattachedToken, ContextUploadStatus.kUploadExpired, null);
    assertEquals(null, result.file);
    assertEquals(null, result.errorMessage);

    const validationResult = element.updateFileStatus(
        unattachedToken, ContextUploadStatus.kValidationFailed,
        ContextUploadErrorType.kBrowserProcessingFileTooLargeError);
    assertEquals(null, validationResult.file);
    assertEquals(null, validationResult.errorMessage);
  });

  test(
      'onContextualInputStatusChanged does not set errorMessage for ' +
          'unattached token',
      () => {
        const unattachedToken = 'unattached-token-123';
        element.errorMessage = '';
        element.onContextualInputStatusChanged(
            unattachedToken, ContextUploadStatus.kUploadExpired, null);
        assertEquals('', element.errorMessage);

        element.onContextualInputStatusChanged(
            unattachedToken, ContextUploadStatus.kValidationFailed,
            ContextUploadErrorType.kBrowserProcessingFileTooLargeError);
        assertEquals('', element.errorMessage);
      });

  test(
      'onContextualInputStatusChanged sets errorMessage for attached token ' +
          'on upload expired',
      () => {
        const attachedFile = ComposeboxFile.createFromFile(
            'attached-token-123', {name: 'image.png', type: 'image/png'});
        element.attachedContext = new Map([[attachedFile.uuid, attachedFile]]);

        element.onContextualInputStatusChanged(
            attachedFile.uuid, ContextUploadStatus.kUploadExpired, null);

        assertTrue(element.errorMessage.length > 0);
        assertFalse(element.attachedContext.has(attachedFile.uuid));
      });

  // ===========================================================================
  // AIM button EXIT/SEND adapters
  // ===========================================================================

  // Attaches a single non-tab file with `status` and waits for the derived
  // `fileUploadsComplete` / `canSubmitFilesAndInput` flags to settle.
  async function attachFileWithStatus(
      status: ContextUploadStatus, options?: Partial<ComposeboxFile>) {
    const file = ComposeboxFile.createFromFile(
        'aim-file-token', {name: 'file.pdf', type: 'application/pdf'}, status,
        options);
    element.attachedContext = new Map([[file.uuid, file]]);
    await microtasksFinished();
    return file;
  }

  // Shows a single match for `input` and selects it through the dropdown so
  // `selectedMatchIndex` / `selectedMatch` are populated like in production.
  async function showAndSelectMatch(
      input: string, match: Partial<AutocompleteMatch> = {}) {
    element.result = createAutocompleteResult({
      input,
      matches: [createAutocompleteMatch({fillIntoEdit: input, ...match})],
    });
    await microtasksFinished();
    element.getDropdownElement().selectIndex(0);
    await microtasksFinished();
    assertEquals(0, element.selectedMatchIndex);
  }

  function createClickEvent(detail: KeyboardEvent|MouseEvent):
      CustomEvent<KeyboardEvent|MouseEvent> {
    return new CustomEvent('aim-button-click', {detail});
  }

  test(
      'submitEnabled is true for a selected suggestion without text or files',
      async () => {
        // Empty state.
        assertFalse(element.submitEnabled);

        // Only a tool selected.
        element.onInputStateChanged(
            new MockInputState({activeTool: ToolMode.kDeepSearch}));
        await element.updateComplete;
        assertFalse(element.submitEnabled);
        element.onInputStateChanged(
            new MockInputState({activeTool: ToolMode.kUnspecified}));
        await element.updateComplete;

        // No text and no attachments, but a suggestion is selected.
        element.richImageSuggestionsEnabled = true;
        await showAndSelectMatch('', {
          fillIntoEdit: 'image prompt',
          suggestTemplate:
              createSuggestTemplateInfo({style: SuggestStyle.kRichImage}),
        });
        assertEquals('', element.input);
        assertFalse(element.hasFiles());
        assertTrue(element.submitEnabled);
      });

  test(
      'isAimButtonDisabled only gates SEND on submission validation',
      async () => {
        // EXIT mode is never disabled, even though nothing can be submitted.
        assertFalse(element.submitEnabled);
        assertFalse(element.canSubmitFilesAndInput);
        assertFalse(element.isAimButtonDisabled());

        // SEND mode with an attachment still uploading.
        await attachFileWithStatus(
            ContextUploadStatus.kNotUploaded, {supportsUnimodal: true});
        assertTrue(element.submitEnabled);
        assertFalse(element.fileUploadsComplete);
        assertTrue(element.isAimButtonDisabled());

        // The upload reaches a terminal status and the query is valid.
        await attachFileWithStatus(
            ContextUploadStatus.kUploadSuccessful, {supportsUnimodal: true});
        assertTrue(element.fileUploadsComplete);
        assertTrue(element.canSubmitFilesAndInput);
        assertFalse(element.isAimButtonDisabled());

        await attachFileWithStatus(ContextUploadStatus.kUploadSuccessful);
        assertTrue(element.submitEnabled);
        assertFalse(element.canSubmitFilesAndInput);
        assertTrue(element.isAimButtonDisabled());
      });

  test('onAimButtonClick closes the composebox in EXIT mode', async () => {
    let closeCount = 0;
    element.addEventListener('close-composebox', () => ++closeCount);

    // EXIT mode with only a tool active and no error: closes.
    element.onInputStateChanged(
        new MockInputState({activeTool: ToolMode.kDeepSearch}));
    await element.updateComplete;
    assertFalse(element.submitEnabled);
    element.onAimButtonClick(createClickEvent(new MouseEvent('click')));
    assertEquals(1, closeCount);
    assertEquals(0, searchboxHandler.getCallCount('submitQuery'));
    assertEquals(0, searchboxHandler.getCallCount('openAutocompleteMatch'));
    assertEquals(
        0, handler.getCallCount('notifyComposeboxQuerySubmittedWithContext'));
  });

  test(
      'AIM button holds an inert SEND while a submission navigates',
      async () => {
        let closeCount = 0;
        element.addEventListener('close-composebox', () => ++closeCount);
        element.clearAllInputsWhenSubmittingQuery = true;
        element.onInputStateChanged(
            new MockInputState({activeTool: ToolMode.kDeepSearch}));
        await element.updateComplete;
        await simulateUserTextInput(element.getInputElement(), 'hello');
        assertEquals(AimButtonMode.SEND, element.getAimButtonMode());

        element.onAimButtonClick(createClickEvent(new MouseEvent('click')));
        await microtasksFinished();
        assertEquals(1, searchboxHandler.getCallCount('submitQuery'));
        assertEquals(
            1,
            handler.getCallCount('notifyComposeboxQuerySubmittedWithContext'));
        // The input is cleared, but the button neither falls back to EXIT
        // nor gets disabled.
        assertEquals('', element.input);
        assertFalse(element.submitEnabled);
        assertTrue(element.submitting);
        assertEquals(AimButtonMode.SEND, element.getAimButtonMode());
        assertFalse(element.isAimButtonDisabled());

        // A second click neither closes the composebox nor resubmits.
        element.onAimButtonClick(createClickEvent(new MouseEvent('click')));
        assertEquals(0, closeCount);
        assertEquals(1, searchboxHandler.getCallCount('submitQuery'));
        assertEquals(
            1,
            handler.getCallCount('notifyComposeboxQuerySubmittedWithContext'));

        // Re-engaging the input ends the held state and restores EXIT.
        element.getInputElement().inputElement.dispatchEvent(
            new KeyboardEvent('keydown', {bubbles: true, composed: true}));
        await microtasksFinished();
        assertFalse(element.submitting);
        assertEquals(AimButtonMode.EXIT, element.getAimButtonMode());
      });

  test(
      'onAimButtonClick opens the selected match with activation details',
      async () => {
        await simulateUserTextInput(element.getInputElement(), 'hello');
        await showAndSelectMatch('hello');
        assertTrue(element.canSubmitFilesAndInput);

        element.onAimButtonClick(createClickEvent(new KeyboardEvent(
            'keydown', {key: 'Enter', altKey: true, metaKey: true})));

        assertEquals(1, searchboxHandler.getCallCount('openAutocompleteMatch'));
        const args = searchboxHandler.getArgs('openAutocompleteMatch')[0];
        assertEquals(0, args[1]);
        assertEquals(0, args[4]);
        assertDeepEquals(
            {altKey: true, ctrlKey: false, metaKey: true, shiftKey: false},
            args[5]);
        assertTrue(args[6]);
        // No files and no tool: the context notification is not sent.
        assertEquals(
            0,
            handler.getCallCount('notifyComposeboxQuerySubmittedWithContext'));
        assertEquals(0, searchboxHandler.getCallCount('submitQuery'));
      });

  test(
      'onAimButtonClick submits with context notification for files',
      async () => {
        await simulateUserTextInput(element.getInputElement(), 'hello');
        await attachFileWithStatus(ContextUploadStatus.kUploadSuccessful);
        assertTrue(element.canSubmitFilesAndInput);

        element.onAimButtonClick(createClickEvent(new MouseEvent(
            'click', {button: 1, ctrlKey: true, shiftKey: true})));

        assertEquals(
            1,
            handler.getCallCount('notifyComposeboxQuerySubmittedWithContext'));
        assertEquals(1, searchboxHandler.getCallCount('submitQuery'));
        assertDeepEquals(
            ['hello', 1, false, true, false, true, false],
            searchboxHandler.getArgs('submitQuery')[0]);
      });

  test('onAimButtonClick notifies context for an active tool', async () => {
    await simulateUserTextInput(element.getInputElement(), 'hello');
    element.onInputStateChanged(
        new MockInputState({activeTool: ToolMode.kDeepSearch}));
    await element.updateComplete;
    assertTrue(element.canSubmitFilesAndInput);

    element.onAimButtonClick(createClickEvent(new MouseEvent('click')));

    assertEquals(
        1, handler.getCallCount('notifyComposeboxQuerySubmittedWithContext'));
    assertEquals(1, searchboxHandler.getCallCount('submitQuery'));
  });

  test(
      'onAimButtonFocusin selects the first match only in SEND mode',
      async () => {
        // Matches are showing but only whitespace is typed: EXIT mode, no-op.
        await simulateUserTextInput(element.getInputElement(), ' ');
        element.result = {
          input: '',
          matches: [createAutocompleteMatch({fillIntoEdit: 'suggestion'})],
        } as AutocompleteResult;
        await microtasksFinished();
        assertFalse(element.submitEnabled);
        element.onAimButtonFocusin();
        await microtasksFinished();
        assertEquals(-1, element.selectedMatchIndex);

        // SEND mode with text and no selection: selects the first match.
        await simulateUserTextInput(element.getInputElement(), 'hello');
        assertTrue(element.submitEnabled);
        element.onAimButtonFocusin();
        await microtasksFinished();
        assertEquals(0, element.selectedMatchIndex);

        // A match is already selected: the selection is left alone.
        element.getDropdownElement().selectIndex(-1);
        await microtasksFinished();
        element.result = {
          input: 'hello',
          matches: [
            createAutocompleteMatch({fillIntoEdit: 'hello'}),
            createAutocompleteMatch({fillIntoEdit: 'hello world'}),
          ],
        } as AutocompleteResult;
        await microtasksFinished();
        element.getDropdownElement().selectIndex(1);
        await microtasksFinished();
        element.onAimButtonFocusin();
        await microtasksFinished();
        assertEquals(1, element.selectedMatchIndex);
      });

  test('enforces 20 MiB image limit while keeping 100 MiB for PDFs', () => {
    const miB = 1024 * 1024;
    element.maxFileSize = 100 * miB;
    element.maxImageFileSize = 20 * miB;
    element.limitAllImages = true;
    element.imageFileTypes = ['image/png', 'image/heic', 'image/heif'];
    element.attachmentFileTypes = ['application/pdf'];

    // 25 MiB HEIC and PNG exceed the 20 MiB image cap.
    assertEquals(
        ProcessFilesError.IMAGE_TOO_LARGE,
        element.getValidationError(
            InputType.kLensImage, 'image/heic', 25 * miB, 0, 0));
    assertEquals(
        ProcessFilesError.IMAGE_TOO_LARGE,
        element.getValidationError(
            InputType.kLensImage, 'image/png', 25 * miB, 0, 0));

    // 20 MiB HEIC and PNG are allowed.
    assertEquals(
        ProcessFilesError.NONE,
        element.getValidationError(
            InputType.kLensImage, 'image/heic', 20 * miB, 0, 0));
    assertEquals(
        ProcessFilesError.NONE,
        element.getValidationError(
            InputType.kLensImage, 'image/png', 20 * miB, 0, 0));

    // 25 MiB PDF is allowed (under 100 MiB attachment limit), while 105 MiB
    // PDF fails with FILE_TOO_LARGE.
    assertEquals(
        ProcessFilesError.NONE,
        element.getValidationError(
            InputType.kLensFile, 'application/pdf', 25 * miB, 0, 0));
    assertEquals(
        ProcessFilesError.FILE_TOO_LARGE,
        element.getValidationError(
            InputType.kLensFile, 'application/pdf', 105 * miB, 0, 0));

    // Unsupported image/* MIME types (e.g. image/gif mapped to kLensFile)
    // also map to IMAGE_TOO_LARGE so browser-side and frontend errors
    // match.
    assertEquals(
        ProcessFilesError.IMAGE_TOO_LARGE,
        element.getProcessFilesErrorForUploadError(
            ContextUploadErrorType.kBrowserProcessingFileTooLargeError,
            {name: 'anim.gif', type: 'image/gif'}));

    // Error message formatting shows 20 MB for IMAGE_TOO_LARGE and 100 MB
    // for FILE_TOO_LARGE.
    element.handleProcessFilesError(ProcessFilesError.IMAGE_TOO_LARGE);
    assertTrue(element.errorMessage.includes('20'));
    element.handleProcessFilesError(ProcessFilesError.FILE_TOO_LARGE);
    assertTrue(element.errorMessage.includes('100'));

    // Upload status validation errors (e.g. OmniboxEverywhereUI) also
    // populate the 20 MB / 100 MB limit placeholder.
    const imgToken = 'oversized-img' as unknown as UnguessableToken;
    element.attachedContext.set(
        imgToken,
        ComposeboxFile.createFromFile(
            imgToken, {name: 'photo.png', type: 'image/png'}));
    const imgStatusResult = element.updateFileStatus(
        imgToken, ContextUploadStatus.kValidationFailed,
        ContextUploadErrorType.kBrowserProcessingFileTooLargeError);
    assertTrue(!!imgStatusResult.errorMessage?.includes('20'));

    const pdfToken = 'oversized-pdf' as unknown as UnguessableToken;
    element.attachedContext.set(
        pdfToken,
        ComposeboxFile.createFromFile(
            pdfToken, {name: 'doc.pdf', type: 'application/pdf'}));
    const pdfStatusResult = element.updateFileStatus(
        pdfToken, ContextUploadStatus.kValidationFailed,
        ContextUploadErrorType.kBrowserProcessingFileTooLargeError);
    assertTrue(!!pdfStatusResult.errorMessage?.includes('100'));
  });

  test('limitAllImages=false fallback caps only HEIC/HEIF at 20 MiB', () => {
    const miB = 1024 * 1024;
    element.maxFileSize = 100 * miB;
    element.maxImageFileSize = 20 * miB;
    element.limitAllImages = false;
    element.imageFileTypes = ['image/png', 'image/heic', 'image/heif'];
    element.attachmentFileTypes = ['application/pdf'];

    // 25 MiB HEIC/HEIF fails with IMAGE_TOO_LARGE.
    assertEquals(
        ProcessFilesError.IMAGE_TOO_LARGE,
        element.getValidationError(
            InputType.kLensImage, 'image/heic', 25 * miB, 0, 0));
    assertEquals(
        ProcessFilesError.IMAGE_TOO_LARGE,
        element.getValidationError(
            InputType.kLensImage, 'image/heif', 25 * miB, 0, 0));

    // 25 MiB PNG is allowed when limitAllImages is false, and only fails
    // above 100 MiB with FILE_TOO_LARGE.
    assertEquals(
        ProcessFilesError.NONE,
        element.getValidationError(
            InputType.kLensImage, 'image/png', 25 * miB, 0, 0));
    assertEquals(
        ProcessFilesError.FILE_TOO_LARGE,
        element.getValidationError(
            InputType.kLensImage, 'image/png', 105 * miB, 0, 0));

    // When the feature flag is off (maxImageFileSize = 0), 25 MiB HEIC falls
    // back to the 100 MiB general attachment limit.
    element.maxImageFileSize = 0;
    assertEquals(
        ProcessFilesError.NONE,
        element.getValidationError(
            InputType.kLensImage, 'image/heic', 25 * miB, 0, 0));
  });

  test(
      'closeComposebox skips backend resets when afterSubmit is true',
      async () => {
        element.onInputStateChanged(new MockInputState({
          activeTool: ToolMode.kDeepSearch,
          activeModel: ModelMode.kGeminiPro,
        }));
        await element.updateComplete;

        const closeDetails:
            Array<{composeboxText: string, afterSubmit: boolean}> = [];
        element.addEventListener('close-composebox', e => {
          closeDetails.push(
              (e as CustomEvent<{composeboxText: string, afterSubmit: boolean}>)
                  .detail);
        });

        searchboxHandler.resetResolver('clearFiles');
        searchboxHandler.resetResolver('setActiveToolMode');
        searchboxHandler.resetResolver('setActiveModelMode');

        element.input = 'draft';
        element.closeComposebox(/*afterSubmit=*/ true);

        assertEquals(0, searchboxHandler.getCallCount('clearFiles'));
        assertEquals(0, searchboxHandler.getCallCount('setActiveToolMode'));
        assertEquals(0, searchboxHandler.getCallCount('setActiveModelMode'));
        assertDeepEquals(
            [{composeboxText: 'draft', afterSubmit: true}], closeDetails);

        const callOrder: string[] = [];
        searchboxHandler.setResultMapperFor('clearFiles', () => {
          callOrder.push('clearFiles');
        });
        searchboxHandler.setResultMapperFor('setActiveToolMode', () => {
          callOrder.push('setActiveToolMode');
        });
        searchboxHandler.setResultMapperFor('setActiveModelMode', () => {
          callOrder.push('setActiveModelMode');
        });

        element.closeComposebox(/*afterSubmit=*/ false);

        assertEquals(1, searchboxHandler.getCallCount('clearFiles'));
        assertEquals(false, searchboxHandler.getArgs('clearFiles')[0]);
        assertDeepEquals(
            [
              'setActiveToolMode',
              'clearFiles',
              'setActiveToolMode',
              'setActiveModelMode',
            ],
            callOrder);
        assertDeepEquals(
            [ModelMode.kUnspecified, false],
            searchboxHandler.getArgs('setActiveModelMode')[0]);
        assertEquals(2, closeDetails.length);
        assertFalse(closeDetails[1]!.afterSubmit);
      });

  test('onAimButtonClick enters AI Mode in ENTER and SRP SEND', async () => {
    const hadSrpPlaceholder =
        loadTimeData.valueExists('searchboxSrpComposePlaceholder');
    const originalSrpPlaceholder = hadSrpPlaceholder ?
        loadTimeData.getString('searchboxSrpComposePlaceholder') :
        '';
    const originalComposePlaceholder =
        loadTimeData.getString('searchboxComposePlaceholder');
    loadTimeData.overrideValues({
      searchboxSrpComposePlaceholder: 'Ask Google',
      searchboxComposePlaceholder: 'Ask anything',
    });

    try {
      element.dynamicAimFulfillmentEnabled = true;
      element.onInputStateChanged(new MockInputState({
        allowedModels: [],
        activeModel: ModelMode.kUnspecified,
        willFulfillInAim: false,
      }));
      await element.updateComplete;

      assertEquals(AimButtonMode.ENTER, element.getAimButtonMode());
      assertFalse(element.willFulfillInAim);
      assertEquals('Ask Google', element.inputPlaceholder);

      const inputEl = element.getInputElement().inputElement;
      inputEl.blur();
      let placeholderAtFocus: string|null = null;
      inputEl.addEventListener('focus', () => {
        placeholderAtFocus = inputEl.getAttribute('placeholder');
      }, {once: true});

      searchboxHandler.resetResolver('setActiveModelMode');
      element.onAimButtonClick(createClickEvent(new MouseEvent('click')));
      await microtasksFinished();

      // Waiting on `InputStateModel`: `willFulfillInAim` stays false and focus
      // does not move with the stale SRP placeholder until
      // `onInputStateChanged` arrives.
      assertEquals(1, searchboxHandler.getCallCount('setActiveModelMode'));
      assertDeepEquals(
          [ModelMode.kGeminiRegular, false],
          searchboxHandler.getArgs('setActiveModelMode')[0]);
      assertFalse(element.willFulfillInAim);
      assertEquals(AimButtonMode.ENTER, element.getAimButtonMode());
      assertEquals(null, placeholderAtFocus);
      assertNotEquals(element.getInputElement(), element.getActiveElement());

      searchboxCallbackRouterRemote.onInputStateChanged(new MockInputState({
        allowedModels: [],
        activeModel: ModelMode.kUnspecified,
        willFulfillInAim: true,
      }));
      await searchboxCallbackRouterRemote.$.flushForTesting();
      await microtasksFinished();

      assertTrue(element.willFulfillInAim);
      assertEquals(AimButtonMode.EXIT, element.getAimButtonMode());
      assertEquals('Ask anything', placeholderAtFocus);
      assertEquals(element.getInputElement(), element.getActiveElement());

      // Closing or resetting before `InputStateModel` confirms cancels the
      // deferred focus.
      searchboxCallbackRouterRemote.onInputStateChanged(new MockInputState({
        allowedModels: [],
        activeModel: ModelMode.kUnspecified,
        willFulfillInAim: false,
      }));
      await searchboxCallbackRouterRemote.$.flushForTesting();
      await microtasksFinished();
      inputEl.blur();
      element.onAimButtonClick(createClickEvent(new MouseEvent('click')));
      await microtasksFinished();
      element.closeComposebox(/*afterSubmit=*/ false);
      searchboxCallbackRouterRemote.onInputStateChanged(new MockInputState({
        allowedModels: [],
        activeModel: ModelMode.kUnspecified,
        willFulfillInAim: true,
      }));
      await searchboxCallbackRouterRemote.$.flushForTesting();
      await microtasksFinished();
      assertNotEquals(element.getInputElement(), element.getActiveElement());

      // Same cancellation via `resetSession()`, and a non-click AI Mode flip
      // does not move focus to the input either.
      searchboxCallbackRouterRemote.onInputStateChanged(new MockInputState({
        allowedModels: [],
        activeModel: ModelMode.kUnspecified,
        willFulfillInAim: false,
      }));
      await searchboxCallbackRouterRemote.$.flushForTesting();
      await microtasksFinished();
      inputEl.blur();
      element.onAimButtonClick(createClickEvent(new MouseEvent('click')));
      await microtasksFinished();
      element.resetSession();
      searchboxCallbackRouterRemote.onInputStateChanged(new MockInputState({
        allowedModels: [],
        activeModel: ModelMode.kUnspecified,
        willFulfillInAim: true,
      }));
      await searchboxCallbackRouterRemote.$.flushForTesting();
      await microtasksFinished();
      assertNotEquals(element.getInputElement(), element.getActiveElement());

      searchboxCallbackRouterRemote.onInputStateChanged(new MockInputState({
        allowedModels: [],
        activeModel: ModelMode.kUnspecified,
        willFulfillInAim: false,
      }));
      await searchboxCallbackRouterRemote.$.flushForTesting();
      await microtasksFinished();
      inputEl.blur();
      searchboxCallbackRouterRemote.onInputStateChanged(new MockInputState({
        allowedModels: [],
        activeModel: ModelMode.kUnspecified,
        willFulfillInAim: true,
      }));
      await searchboxCallbackRouterRemote.$.flushForTesting();
      await microtasksFinished();
      assertNotEquals(element.getInputElement(), element.getActiveElement());

      // SRP SEND: activates AI Mode before opening the default match, skips
      // backend resets on Ctrl+Click (`afterSubmit`), and holds
      // `willFulfillInAim` while `submitting` until `submitting` clears.
      element.onInputStateChanged(new MockInputState({
        allowedModels: [ModelMode.kGeminiPro],
        activeModel: ModelMode.kUnspecified,
        willFulfillInAim: false,
      }));
      await element.updateComplete;
      await simulateUserTextInput(element.getInputElement(), 'hello');
      await showAndSelectMatch('hello');
      assertEquals(AimButtonMode.SEND, element.getAimButtonMode());
      assertFalse(element.willFulfillInAim);

      const callOrder: string[] = [];
      searchboxHandler.resetResolver('setActiveModelMode');
      searchboxHandler.resetResolver('openAutocompleteMatch');
      searchboxHandler.resetResolver('clearFiles');
      searchboxHandler.setResultMapperFor('setActiveModelMode', () => {
        callOrder.push('setActiveModelMode');
        searchboxCallbackRouterRemote.onInputStateChanged(new MockInputState({
          allowedModels: [ModelMode.kGeminiPro],
          activeModel: ModelMode.kGeminiPro,
          willFulfillInAim: true,
        }));
      });
      searchboxHandler.setResultMapperFor('openAutocompleteMatch', () => {
        callOrder.push('openAutocompleteMatch');
      });
      searchboxHandler.setResultMapperFor('clearFiles', () => {
        callOrder.push('clearFiles');
      });

      element.onAimButtonClick(
          createClickEvent(new MouseEvent('click', {ctrlKey: true})));
      await searchboxCallbackRouterRemote.$.flushForTesting();
      await microtasksFinished();

      assertDeepEquals(
          ['setActiveModelMode', 'openAutocompleteMatch'], callOrder);
      assertDeepEquals(
          [ModelMode.kGeminiPro, false],
          searchboxHandler.getArgs('setActiveModelMode')[0]);
      assertEquals(0, searchboxHandler.getCallCount('clearFiles'));
      assertTrue(element.submitting);
      assertFalse(element.willFulfillInAim);
      assertEquals(AimButtonMode.SEND, element.getAimButtonMode());

      element.submitting = false;
      await element.updateComplete;
      assertTrue(element.willFulfillInAim);
    } finally {
      loadTimeData.overrideValues({
        searchboxComposePlaceholder: originalComposePlaceholder,
        ...(hadSrpPlaceholder ?
                {searchboxSrpComposePlaceholder: originalSrpPlaceholder} :
                {}),
      });
    }
  });

  test(
      'onAimButtonClick SEND guards model activation on SRP and submittable ' +
          'state',
      async () => {
        element.dynamicAimFulfillmentEnabled = true;

        // 1. Already in AI Mode (`willFulfillInAim === true`): preserves the
        // user's selected `kGeminiPro` instead of overwriting with default.
        element.onInputStateChanged(new MockInputState({
          allowedModels: [ModelMode.kGeminiRegular, ModelMode.kGeminiPro],
          activeModel: ModelMode.kGeminiPro,
          willFulfillInAim: true,
        }));
        await element.updateComplete;
        await simulateUserTextInput(element.getInputElement(), 'hello');
        searchboxHandler.resetResolver('setActiveModelMode');
        searchboxHandler.resetResolver('submitQuery');

        element.onAimButtonClick(createClickEvent(new MouseEvent('click')));
        await microtasksFinished();

        assertEquals(0, searchboxHandler.getCallCount('setActiveModelMode'));
        assertEquals(1, searchboxHandler.getCallCount('submitQuery'));
        element.submitting = false;
        await element.updateComplete;

        // 2. Pending delayed tab context in SRP mode: aborts before activating
        // AI Mode even while `canSubmitFilesAndInput` has not recomputed yet.
        element.onInputStateChanged(new MockInputState({
          allowedModels: [ModelMode.kGeminiRegular],
          activeModel: ModelMode.kUnspecified,
          willFulfillInAim: false,
        }));
        await element.updateComplete;
        await simulateUserTextInput(element.getInputElement(), 'hello');
        assertTrue(element.canSubmitFilesAndInput);
        element.shouldWaitForDelayedTabContext = () => true;
        const pendingTab = ComposeboxFile.createFromTab(
            'delayed-tab-uuid', 1, 'Tab 1', 'https://example.com',
            {delayUpload: true, status: ContextUploadStatus.kUploadStarted});
        element.attachedContext = new Map([[pendingTab.uuid, pendingTab]]);
        searchboxHandler.resetResolver('setActiveModelMode');
        searchboxHandler.resetResolver('submitQuery');

        element.onAimButtonClick(createClickEvent(new MouseEvent('click')));

        assertEquals(0, searchboxHandler.getCallCount('setActiveModelMode'));
        assertEquals(0, searchboxHandler.getCallCount('submitQuery'));
        assertFalse(element.willFulfillInAim);
        element.shouldWaitForDelayedTabContext = () => false;
        element.attachedContext = new Map();
        await microtasksFinished();

        // 3. In-flight file upload (`!canSubmitFilesAndInput`): aborts before
        // activating AI Mode.
        await simulateUserTextInput(element.getInputElement(), '');
        await attachFileWithStatus(
            ContextUploadStatus.kNotUploaded, {supportsUnimodal: true});
        assertTrue(element.submitEnabled);
        assertFalse(element.canSubmitFilesAndInput);
        searchboxHandler.resetResolver('setActiveModelMode');
        searchboxHandler.resetResolver('submitQuery');

        element.onAimButtonClick(createClickEvent(new MouseEvent('click')));
        await microtasksFinished();

        assertEquals(0, searchboxHandler.getCallCount('setActiveModelMode'));
        assertEquals(0, searchboxHandler.getCallCount('submitQuery'));
        assertFalse(element.willFulfillInAim);

        // 4. Uploaded non-unimodal file with empty input (`!hasValidQuery()`):
        // aborts before activating AI Mode even if clicked synchronously.
        const nonUnimodal = ComposeboxFile.createFromFile(
            'non-unimodal-token', {name: 'doc.pdf', type: 'application/pdf'},
            ContextUploadStatus.kUploadSuccessful);
        element.attachedContext = new Map([[nonUnimodal.uuid, nonUnimodal]]);
        assertFalse(element.hasValidQuery());
        searchboxHandler.resetResolver('setActiveModelMode');
        searchboxHandler.resetResolver('submitQuery');

        element.onAimButtonClick(createClickEvent(new MouseEvent('click')));
        await microtasksFinished();

        assertEquals(0, searchboxHandler.getCallCount('setActiveModelMode'));
        assertEquals(0, searchboxHandler.getCallCount('submitQuery'));
        assertFalse(element.willFulfillInAim);
      });

  test(
      'late getInputState does not overwrite pushed onInputStateChanged state',
      async () => {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        const resolver = new PromiseResolver<{state: InputState}>();
        searchboxHandler.resetResolver('getInputState');
        searchboxHandler.setResultFor('getInputState', resolver.promise);

        const fresh = document.createElement('test-composebox-mixin');
        fresh.queryZpsOnLoad = false;
        document.body.appendChild(fresh);
        await searchboxHandler.whenCalled('getInputState');

        const pushedState = new MockInputState({
          allowedTools: [ToolMode.kDeepSearch],
          maxTotalInputs: 3,
        });
        searchboxCallbackRouterRemote.onInputStateChanged(pushedState);
        await searchboxCallbackRouterRemote.$.flushForTesting();
        await microtasksFinished();
        assertEquals(3, fresh.inputState?.maxTotalInputs);
        assertDeepEquals(
            [ToolMode.kDeepSearch], fresh.inputState?.allowedTools);

        // Resolve the earlier pull with a stale snapshot.
        resolver.resolve({
          state: new MockInputState({
            allowedTools: [],
            maxTotalInputs: 10,
          }),
        });
        await microtasksFinished();

        assertEquals(3, fresh.inputState?.maxTotalInputs);
        assertDeepEquals(
            [ToolMode.kDeepSearch], fresh.inputState?.allowedTools);
        fresh.remove();
      });

  test(
      'stale getInputState from prior connection is ignored after reconnect',
      async () => {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        const firstResolver = new PromiseResolver<{state: InputState}>();
        const secondResolver = new PromiseResolver<{state: InputState}>();
        searchboxHandler.resetResolver('getInputState');
        searchboxHandler.setResultFor('getInputState', firstResolver.promise);

        const fresh = document.createElement('test-composebox-mixin');
        fresh.queryZpsOnLoad = false;
        document.body.appendChild(fresh);
        await searchboxHandler.whenCalled('getInputState');

        fresh.remove();
        searchboxHandler.resetResolver('getInputState');
        searchboxHandler.setResultFor('getInputState', secondResolver.promise);
        document.body.appendChild(fresh);
        await searchboxHandler.whenCalled('getInputState');

        // Resolve the first connection's pull after reconnecting.
        firstResolver.resolve({state: new MockInputState({maxTotalInputs: 1})});
        await microtasksFinished();
        assertEquals(null, fresh.inputState);

        secondResolver.resolve(
            {state: new MockInputState({maxTotalInputs: 7})});
        await microtasksFinished();
        assertEquals(7, fresh.inputState?.maxTotalInputs);
        fresh.remove();
      });

  test(
      'late updateState getInputState does not overwrite pushed state',
      async () => {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        const initResolver = new PromiseResolver<{state: InputState}>();
        const updateResolver = new PromiseResolver<{state: InputState}>();
        searchboxHandler.resetResolver('getInputState');
        searchboxHandler.setResultFor('getInputState', initResolver.promise);

        const fresh = document.createElement('test-composebox-mixin');
        fresh.queryZpsOnLoad = false;
        document.body.appendChild(fresh);
        await searchboxHandler.whenCalled('getInputState');

        searchboxHandler.resetResolver('getInputState');
        searchboxHandler.setResultFor('getInputState', updateResolver.promise);

        const nextState = {
          text: 'hello',
          files: [],
          mode: ToolMode.kUnspecified,
          model: ModelMode.kUnspecified,
          // <if expr="not is_android">
          smartTabSharingActive: false,
          // </if>
        };
        fresh.state = nextState;
        await searchboxHandler.whenCalled('getInputState');

        const pushedState = new MockInputState({
          allowedTools: [ToolMode.kImageGen],
          maxTotalInputs: 4,
        });
        searchboxCallbackRouterRemote.onInputStateChanged(pushedState);
        await searchboxCallbackRouterRemote.$.flushForTesting();
        await microtasksFinished();

        initResolver.resolve({state: new MockInputState({maxTotalInputs: 10})});
        updateResolver.resolve(
            {state: new MockInputState({maxTotalInputs: 9})});
        await microtasksFinished();

        assertEquals(4, fresh.inputState?.maxTotalInputs);
        assertDeepEquals([ToolMode.kImageGen], fresh.inputState?.allowedTools);
        assertEquals('hello', fresh.input);
        fresh.remove();
      });

  test('openTabPicker ignores late getInputState after push', async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    searchboxHandler.setPromiseResolveFor('getRecentTabs', {tabs: []});
    const initResolver = new PromiseResolver<{state: InputState}>();
    const pickerResolver = new PromiseResolver<{state: InputState}>();
    searchboxHandler.resetResolver('getInputState');
    searchboxHandler.setResultFor('getInputState', initResolver.promise);

    const fresh = document.createElement('test-composebox-mixin');
    fresh.queryZpsOnLoad = false;
    document.body.appendChild(fresh);
    await searchboxHandler.whenCalled('getInputState');
    await microtasksFinished();

    searchboxHandler.resetResolver('getInputState');
    searchboxHandler.setResultFor('getInputState', pickerResolver.promise);

    const actionPromise = fresh.handleFuseboxAction(
        createInputSourceRequest(InputSource.kInputSourceTabPicker));
    await searchboxHandler.whenCalled('getInputState');

    const pushedState = new MockInputState({
      allowedTools: [ToolMode.kDeepSearch],
      maxTotalInputs: 2,
    });
    searchboxCallbackRouterRemote.onInputStateChanged(pushedState);
    await searchboxCallbackRouterRemote.$.flushForTesting();
    await microtasksFinished();

    pickerResolver.resolve({state: new MockInputState({maxTotalInputs: 8})});
    initResolver.resolve({state: new MockInputState({maxTotalInputs: 9})});
    await actionPromise;
    await microtasksFinished();

    assertEquals(2, fresh.inputState?.maxTotalInputs);
    assertTrue(fresh.shareTabsFlyoutOpen);
    fresh.remove();
  });

  test(
      'openTabPicker aborts when disconnected or reconnected while awaiting ' +
          'getInputState',
      async () => {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        searchboxHandler.setPromiseResolveFor('getRecentTabs', {tabs: []});
        const initResolver = new PromiseResolver<{state: InputState}>();
        const pickerResolver = new PromiseResolver<{state: InputState}>();
        searchboxHandler.resetResolver('getInputState');
        searchboxHandler.setResultFor('getInputState', initResolver.promise);

        const detached = document.createElement('test-composebox-mixin');
        detached.queryZpsOnLoad = false;
        document.body.appendChild(detached);
        await searchboxHandler.whenCalled('getInputState');
        await microtasksFinished();

        searchboxHandler.resetResolver('getInputState');
        searchboxHandler.setResultFor('getInputState', pickerResolver.promise);
        const detachedAction = detached.handleFuseboxAction(
            createInputSourceRequest(InputSource.kInputSourceTabPicker));
        await searchboxHandler.whenCalled('getInputState');

        // Disconnect and immediately reconnect before the picker's pull
        // resolves; the stale openTabPicker call must still abort.
        const reconnectResolver = new PromiseResolver<{state: InputState}>();
        detached.remove();
        searchboxHandler.resetResolver('getInputState');
        searchboxHandler.setResultFor(
            'getInputState', reconnectResolver.promise);
        document.body.appendChild(detached);
        await searchboxHandler.whenCalled('getInputState');

        initResolver.resolve({state: new MockInputState({maxTotalInputs: 5})});
        pickerResolver.resolve(
            {state: new MockInputState({maxTotalInputs: 6})});
        await detachedAction;
        await microtasksFinished();

        assertEquals(null, detached.inputState);
        assertFalse(detached.shareTabsFlyoutOpen);
        detached.remove();
      });

  test(
      'updateState aborts when disconnected while awaiting getInputState',
      async () => {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        const initResolver = new PromiseResolver<{state: InputState}>();
        const updateResolver = new PromiseResolver<{state: InputState}>();
        searchboxHandler.resetResolver('getInputState');
        searchboxHandler.setResultFor('getInputState', initResolver.promise);

        const fresh = document.createElement('test-composebox-mixin');
        fresh.queryZpsOnLoad = false;
        document.body.appendChild(fresh);
        await searchboxHandler.whenCalled('getInputState');
        await microtasksFinished();

        searchboxHandler.resetResolver('getInputState');
        searchboxHandler.setResultFor('getInputState', updateResolver.promise);
        searchboxHandler.resetResolver('queryAutocomplete');
        searchboxHandler.resetResolver('setActiveModelMode');

        // Assign `state` so Lit drives `updateState(this.state)` and
        // `state === this.state` holds across the await.
        fresh.state = {
          text: 'hello',
          files: [],
          mode: ToolMode.kUnspecified,
          model: ModelMode.kGeminiPro,
          // <if expr="not is_android">
          smartTabSharingActive: false,
          // </if>
        };
        await searchboxHandler.whenCalled('getInputState');

        fresh.remove();
        initResolver.resolve({state: new MockInputState({maxTotalInputs: 10})});
        updateResolver.resolve({
          state: new MockInputState({allowedModels: [ModelMode.kGeminiPro]}),
        });
        await microtasksFinished();

        assertEquals(null, fresh.inputState);
        assertEquals('', fresh.input);
        assertEquals(0, searchboxHandler.getCallCount('queryAutocomplete'));
        assertEquals(0, searchboxHandler.getCallCount('setActiveModelMode'));
      });

  test(
      'unpopulated default getInputState keeps inputState null until real ' +
          'state arrives',
      async () => {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        searchboxHandler.setPromiseResolveFor('getRecentTabs', {tabs: []});
        const unpopulatedState = new MockInputState({
          toolConfigs: [],
          modelConfigs: [],
          inputTypeConfigs: [],
        });
        searchboxHandler.resetResolver('getInputState');
        searchboxHandler.setResultFor(
            'getInputState', Promise.resolve({state: unpopulatedState}));

        const fresh = document.createElement('test-composebox-mixin');
        fresh.queryZpsOnLoad = false;
        document.body.appendChild(fresh);
        await searchboxHandler.whenCalled('getInputState');
        await microtasksFinished();

        assertEquals(null, fresh.inputState);

        // First real push with an active tool must not trigger a tool-switch
        // autocomplete query.
        searchboxHandler.resetResolver('queryAutocomplete');
        searchboxCallbackRouterRemote.onInputStateChanged(new MockInputState({
          allowedTools: [ToolMode.kDeepSearch],
          activeTool: ToolMode.kDeepSearch,
        }));
        await searchboxCallbackRouterRemote.$.flushForTesting();
        await microtasksFinished();

        assertEquals(ToolMode.kDeepSearch, fresh.inputState?.activeTool);
        assertEquals(0, searchboxHandler.getCallCount('queryAutocomplete'));
        fresh.remove();

        // When no push has arrived after an unpopulated initial pull,
        // updateState re-fetches getInputState and applies the real state.
        searchboxHandler.resetResolver('getInputState');
        searchboxHandler.setResultFor(
            'getInputState', Promise.resolve({state: unpopulatedState}));
        const retryEl = document.createElement('test-composebox-mixin');
        retryEl.queryZpsOnLoad = false;
        document.body.appendChild(retryEl);
        await searchboxHandler.whenCalled('getInputState');
        await microtasksFinished();
        assertEquals(null, retryEl.inputState);

        searchboxHandler.resetResolver('getInputState');
        searchboxHandler.setResultFor('getInputState', Promise.resolve({
          state: new MockInputState({
            allowedInputTypes: [InputType.kBrowserTab],
            maxTotalInputs: 5,
          }),
        }));
        retryEl.state = {
          text: 'retry',
          files: [],
          mode: ToolMode.kUnspecified,
          model: ModelMode.kUnspecified,
          // <if expr="not is_android">
          smartTabSharingActive: false,
          // </if>
        };
        await searchboxHandler.whenCalled('getInputState');
        await microtasksFinished();
        assertEquals(1, searchboxHandler.getCallCount('getInputState'));
        assertEquals(5, retryEl.inputState?.maxTotalInputs);
        retryEl.remove();

        // Partial mock InputState objects (missing optional config fields) must
        // not throw and must remain treated as unpopulated.
        searchboxHandler.resetResolver('getInputState');
        searchboxHandler.setResultFor('getInputState', Promise.resolve({
          state: {
            allowedModels: [],
            allowedTools: [],
            allowedInputTypes: [],
            activeModel: ModelMode.kUnspecified,
            activeTool: ToolMode.kUnspecified,
            disabledModels: [],
            disabledTools: [],
            disabledInputTypes: [],
          } as unknown as InputState,
        }));
        const partialEl = document.createElement('test-composebox-mixin');
        partialEl.queryZpsOnLoad = false;
        document.body.appendChild(partialEl);
        await searchboxHandler.whenCalled('getInputState');
        await microtasksFinished();
        assertEquals(null, partialEl.inputState);
        partialEl.remove();

        // A state carrying section configs is considered populated so
        // subsequent activeTool changes still trigger autocomplete updates.
        searchboxHandler.resetResolver('getInputState');
        searchboxHandler.setResultFor('getInputState', Promise.resolve({
          state: new MockInputState({
            toolConfigs: [],
            toolsSectionConfig: {header: ''},
            modelSectionConfig: {header: ''},
          }),
        }));
        const sectionedEl = document.createElement('test-composebox-mixin');
        sectionedEl.queryZpsOnLoad = false;
        document.body.appendChild(sectionedEl);
        await searchboxHandler.whenCalled('getInputState');
        await microtasksFinished();
        assertNotEquals(null, sectionedEl.inputState);
        sectionedEl.remove();
      });

  test(
      'out-of-order concurrent getInputState pulls do not overwrite newer pull',
      async () => {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        const initResolver = new PromiseResolver<{state: InputState}>();
        const updateResolver = new PromiseResolver<{state: InputState}>();
        searchboxHandler.resetResolver('getInputState');
        searchboxHandler.setResultFor('getInputState', initResolver.promise);

        const fresh = document.createElement('test-composebox-mixin');
        fresh.queryZpsOnLoad = false;
        document.body.appendChild(fresh);
        await searchboxHandler.whenCalled('getInputState');

        searchboxHandler.resetResolver('getInputState');
        searchboxHandler.setResultFor('getInputState', updateResolver.promise);
        fresh.state = {
          text: 'hello',
          files: [],
          mode: ToolMode.kUnspecified,
          model: ModelMode.kUnspecified,
          // <if expr="not is_android">
          smartTabSharingActive: false,
          // </if>
        };
        await searchboxHandler.whenCalled('getInputState');

        // Newer pull resolves first, then older initial pull resolves late.
        updateResolver.resolve(
            {state: new MockInputState({maxTotalInputs: 9})});
        await microtasksFinished();
        assertEquals(9, fresh.inputState?.maxTotalInputs);

        initResolver.resolve({state: new MockInputState({maxTotalInputs: 2})});
        await microtasksFinished();
        assertEquals(9, fresh.inputState?.maxTotalInputs);
        fresh.remove();
      });
});
