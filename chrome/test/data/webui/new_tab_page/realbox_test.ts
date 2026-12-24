// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://new-tab-page/new_tab_page.js';

import type {NtpSearchboxElement} from 'chrome://new-tab-page/new_tab_page.js';
import {BrowserProxyImpl, MetricsReporterImpl, SearchboxBrowserProxy} from 'chrome://new-tab-page/new_tab_page.js';
import {ContextType} from 'chrome://resources/cr_components/composebox/common.js';
import type {ComposeboxState, DriveUpload, FileUpload, TabUpload} from 'chrome://resources/cr_components/composebox/common.js';
import type {ContextualEntrypointAndMenuElement} from 'chrome://resources/cr_components/composebox/contextual_entrypoint_and_menu.js';
import type {SearchAnimatedGlowElement} from 'chrome://resources/cr_components/search/animated_glow.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {PageMetricsCallbackRouter} from 'chrome://resources/js/metrics_reporter.mojom-webui.js';
import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
import {DriveDisclaimerStatus} from 'chrome://resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import {InputType, ModelMode, ToolMode} from 'chrome://resources/mojo/components/omnibox/composebox/composebox_query.mojom-webui.js';
import type {InputState} from 'chrome://resources/mojo/components/omnibox/composebox/composebox_query.mojom-webui.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {assertStyle, createAutocompleteResult, createSearchMatch, MockInputState} from 'chrome://webui-test/cr_components/searchbox/searchbox_test_utils.js';
import {TestSearchboxBrowserProxy} from 'chrome://webui-test/cr_components/searchbox/test_searchbox_browser_proxy.js';
import type {MetricsTracker} from 'chrome://webui-test/metrics_test_support.js';
import {fakeMetricsPrivate} from 'chrome://webui-test/metrics_test_support.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';
import {eventToPromise, microtasksFinished} from 'chrome://webui-test/test_util.js';

const SAMPLE_INPUT_STATE = new MockInputState({
  allowedTools: [ToolMode.kDeepSearch, ToolMode.kImageGen],
  toolConfigs: [
    {
      tool: ToolMode.kDeepSearch,
      menuLabel: 'Deep Search',
      disableActiveModelSelection: false,
      chipLabel: '',
      chipA11yLabel: '',
      hintText: '',
      aimUrlParams: [],
      menuTooltip: '',
      icon: 0,
    },
    {
      tool: ToolMode.kImageGen,
      menuLabel: 'Generate Image',
      disableActiveModelSelection: false,
      chipLabel: '',
      chipA11yLabel: '',
      hintText: '',
      aimUrlParams: [],
      menuTooltip: '',
      icon: 0,
    },
  ],
  toolsSectionConfig: {header: ''},
  allowedModels: [ModelMode.kGeminiRegular, ModelMode.kGeminiPro],
  modelConfigs: [
    {
      model: ModelMode.kGeminiRegular,
      menuLabel: 'Gemini Regular',
      hintText: '',
      aimUrlParams: [],
      menuTooltip: '',
      icon: 0,
    },
    {
      model: ModelMode.kGeminiPro,
      menuLabel: 'Gemini Pro',
      hintText: '',
      aimUrlParams: [],
      menuTooltip: '',
      icon: 0,
    },
  ],
  modelSectionConfig: {header: ''},
  allowedInputTypes:
      [InputType.kLensImage, InputType.kLensFile, InputType.kBrowserTab],
  maxTotalInputs: 10,
});

function createAndAppendRealbox(properties: Partial<NtpSearchboxElement> = {}):
    NtpSearchboxElement {
  document.body.innerHTML = window.trustedTypes!.emptyHTML;
  const realbox = document.createElement('ntp-searchbox');
  Object.assign(realbox, properties);
  document.body.appendChild(realbox);
  return realbox;
}

// With `reportMetrics` set, the searchbox reports timing through
// MetricsReporter, which must be mocked so it doesn't call PageMetricsHost.
function installMetricsReporterMock() {
  const proxy = TestMock.fromClass(BrowserProxyImpl);
  proxy.setResultFor('getCallbackRouter', new PageMetricsCallbackRouter());
  proxy.setResultFor('getMark', Promise.resolve(null));
  BrowserProxyImpl.setInstance(proxy);
  MetricsReporterImpl.setInstanceForTest(new MetricsReporterImpl());
}

suite('NewTabPageRealboxTabsTest', () => {
  let realbox: NtpSearchboxElement;
  let testProxy: TestSearchboxBrowserProxy;

  suiteSetup(() => {
    loadTimeData.overrideValues({
      isLensSearchbox: false,
      reportMetrics: true,
      searchboxCyclingPlaceholders: false,
      searchboxDefaultIcon: 'search.svg',
      searchboxSeparator: ' - ',
      searchboxVoiceSearch: true,
    });
  });

  setup(async () => {
    testProxy = new TestSearchboxBrowserProxy();
    SearchboxBrowserProxy.setInstance(testProxy);
    installMetricsReporterMock();

    realbox = createAndAppendRealbox(
        {ntpRealboxNextEnabled: true, searchboxLayoutMode: 'Compact'});
    await microtasksFinished();
    testProxy.handler.reset();
  });

  test('on tab strip change does not trigger getRecentTabs call', async () => {
    testProxy.callbackRouterRemote.onTabStripChanged();
    await microtasksFinished();

    // Tab strip change does not trigger getRecentTabs call automatically.
    assertEquals(testProxy.handler.getCallCount('getRecentTabs'), 0);
  });

  test('getRecentTabs only fires when context menu is open', async () => {
    const contextElement = realbox.shadowRoot.querySelector(
        'cr-composebox-contextual-entrypoint-and-menu');
    assertTrue(!!contextElement);
    contextElement.dispatchEvent(new CustomEvent('context-menu-opened'));
    await microtasksFinished();

    // A forced getRecentTabs call is made when the context menu is opened.
    assertEquals(testProxy.handler.getCallCount('getRecentTabs'), 1);
    testProxy.handler.reset();

    const sampleTabs = [
      {
        tabId: 1,
        title: 'Sample Tab 1',
        url: 'https://example.com/1',
        lastActive: {internalValue: BigInt(1)},
      },
      {
        tabId: 2,
        title: 'Sample Tab 2',
        url: 'https://example.com/2',
        lastActive: {internalValue: BigInt(2)},
      },
    ];
    testProxy.handler.setResultFor(
        'getRecentTabs', Promise.resolve({tabs: sampleTabs}));

    testProxy.callbackRouterRemote.onTabStripChanged();
    await microtasksFinished();

    assertEquals(testProxy.handler.getCallCount('getRecentTabs'), 1);

    // Once the context menu is closed again, getRecentTabs should not be called
    // on tab strip changes.
    contextElement.dispatchEvent(new CustomEvent('context-menu-closed'));
    await microtasksFinished();
    testProxy.handler.reset();

    testProxy.callbackRouterRemote.onTabStripChanged();
    await microtasksFinished();
    assertEquals(testProxy.handler.getCallCount('getRecentTabs'), 0);
  });

  test('NtpRealboxMountDisableAutoReposition', async () => {
    const entrypointAndMenu =
        realbox.shadowRoot.querySelector<ContextualEntrypointAndMenuElement>(
            'cr-composebox-contextual-entrypoint-and-menu');
    assertTrue(!!entrypointAndMenu);
    await entrypointAndMenu.updateComplete;
    assertTrue(entrypointAndMenu.disableAutoReposition);

    const contextualActionMenu = entrypointAndMenu.$.menu;
    await contextualActionMenu.updateComplete;
    const crActionMenu = contextualActionMenu.$.menu;
    assertFalse(crActionMenu.autoReposition);
    assertFalse(crActionMenu.hasAttribute('auto-reposition'));
  });
});

suite('NewTabPageRealboxNextTest', () => {
  let realbox: NtpSearchboxElement;
  let testProxy: TestSearchboxBrowserProxy;
  let metrics: MetricsTracker;

  suiteSetup(() => {
    loadTimeData.overrideValues({
      isLensSearchbox: false,
      reportMetrics: true,
      searchboxCyclingPlaceholders: false,
      searchboxDefaultIcon: 'search.svg',
      searchboxLensSearch: true,
      searchboxSeparator: ' - ',
      searchboxVoiceSearch: true,
      energyEffectAnimationEnabled: false,
      dynamicAimFulfillmentEnabled: false,
    });
  });

  setup(async () => {
    // Set up Realbox's browser proxy.
    testProxy = new TestSearchboxBrowserProxy();
    testProxy.handler.setResultFor(
        'getInputState', Promise.resolve({state: SAMPLE_INPUT_STATE}));
    SearchboxBrowserProxy.setInstance(testProxy);

    installMetricsReporterMock();
    metrics = fakeMetricsPrivate();
    window.open = () => null;
    realbox = createAndAppendRealbox({
      composeButtonEnabled: true,
      composeboxEnabled: true,
      ntpRealboxNextEnabled: true,
      searchboxLayoutMode: 'Compact',
    });
    await microtasksFinished();
  });

  test('pins light ptm-tool icon custom properties', () => {
    assertStyle(realbox, '--cr-composebox-ptm-tool-light-display', 'inline');
    assertStyle(realbox, '--cr-composebox-ptm-tool-dark-display', 'none');
  });

  test('adding context files opens composebox', async () => {
    const contextElement = realbox.shadowRoot.querySelector(
        'cr-composebox-contextual-entrypoint-and-menu');
    assertTrue(!!contextElement);

    // Act & Assert.
    const whenOpenComposeBox = eventToPromise<CustomEvent<ComposeboxState>>(
        'open-composebox', realbox);
    contextElement.fire('add-tab-context', {id: 1, title: 'title'});
    const event = await whenOpenComposeBox;
    assertEquals(event.detail.files.length, 1);
    const tabUpload = event.detail.files[0] as TabUpload;
    assertEquals(tabUpload.tabId, 1);
    assertEquals(tabUpload.title, 'title');
  });

  test('selecting drive upload opens composebox', async () => {
    testProxy.handler.setResultFor('getDriveDisclaimerStatus', Promise.resolve({
      status: DriveDisclaimerStatus.kAccepted,
    }));
    const sampleToken = {high: BigInt(123), low: BigInt(456)};
    testProxy.handler.setResultFor('onDriveUploadClicked', Promise.resolve({
      response: {
        files: [{
          token: sampleToken,
          mimeType: 'application/pdf',
          fileName: 'sample.pdf',
          iconUrl: null,
        }],
        error: null,
      },
    }));

    const contextElement = realbox.shadowRoot.querySelector(
        'cr-composebox-contextual-entrypoint-and-menu');
    assertTrue(!!contextElement);

    // Act & Assert.
    const whenOpenComposeBox = eventToPromise<CustomEvent<ComposeboxState>>(
        'open-composebox', realbox);
    contextElement.fire('open-drive-upload');
    const event = await whenOpenComposeBox;
    assertEquals(event.detail.files.length, 1);
    const driveUpload = event.detail.files[0] as DriveUpload;
    assertDeepEquals(sampleToken, driveUpload.token);
    assertEquals('application/pdf', driveUpload.mimeType);
    assertEquals('sample.pdf', driveUpload.fileName);
  });

  test('selecting drive upload opens composebox with error', async () => {
    testProxy.handler.setResultFor('getDriveDisclaimerStatus', Promise.resolve({
      status: DriveDisclaimerStatus.kAccepted,
    }));
    testProxy.handler.setResultFor(
        'onDriveUploadClicked', Promise.resolve({
          response: {
            files: [],
            error: 1,
          },
        }));

    const contextElement = realbox.shadowRoot.querySelector(
        'cr-composebox-contextual-entrypoint-and-menu');
    assertTrue(!!contextElement);

    // Act & Assert.
    const whenOpenComposeBox = eventToPromise<CustomEvent<ComposeboxState>>(
        'open-composebox', realbox);
    contextElement.fire('open-drive-upload');
    const event = await whenOpenComposeBox;
    assertEquals(event.detail.files.length, 0);
    assertEquals(1, event.detail.error);
  });

  test('clicking deep search button opens composebox', async () => {
    const entrypointAndMenu = realbox.shadowRoot.querySelector(
        'cr-composebox-contextual-entrypoint-and-menu');
    assertTrue(!!entrypointAndMenu, 'contextual-entrypoint-and-menu');
    const contextMenuEntrypoint = entrypointAndMenu.shadowRoot.querySelector(
        'cr-composebox-contextual-entrypoint-button');
    assertTrue(!!contextMenuEntrypoint, 'contextual entrypoint button');

    // Act.
    const whenOpenComposeBox = eventToPromise<CustomEvent<ComposeboxState>>(
        'open-composebox', realbox);

    const entrypointButton =
        contextMenuEntrypoint.shadowRoot.querySelector<HTMLElement>(
            '#entrypoint');
    assertTrue(!!entrypointButton, 'Entrypoint button');
    entrypointButton.click();
    await microtasksFinished();

    const actionMenu = entrypointAndMenu.shadowRoot.querySelector(
        'cr-composebox-contextual-action-menu');
    assertTrue(!!actionMenu, 'Action menu');
    const deepSearchButton = actionMenu.shadowRoot.querySelector<HTMLElement>(
        `button[data-mode="${ToolMode.kDeepSearch}"]`);
    assertTrue(!!deepSearchButton, 'Deep search button');
    deepSearchButton.click();
    await microtasksFinished();

    // Assert.
    const event = await whenOpenComposeBox;
    assertEquals(ToolMode.kDeepSearch, event.detail.mode);
    assertFalse(!!event.detail.enterAimMode);
    // Calling deep search should not be logged as context being added.
    assertEquals(
        0,
        metrics.count(
            'ContextualSearch.ContextAdded.ContextAddedMethod.NewTabPage'));
  });

  test('clicking create image button opens composebox', async () => {
    const entrypointAndMenu = realbox.shadowRoot.querySelector(
        'cr-composebox-contextual-entrypoint-and-menu');
    assertTrue(!!entrypointAndMenu, 'contextual-entrypoint-and-menu');
    const contextMenuEntrypoint = entrypointAndMenu.shadowRoot.querySelector(
        'cr-composebox-contextual-entrypoint-button');
    assertTrue(!!contextMenuEntrypoint, 'contextual-entrypoint-button');

    // Act.
    const whenOpenComposeBox = eventToPromise<CustomEvent<ComposeboxState>>(
        'open-composebox', realbox);

    const entrypointButton =
        contextMenuEntrypoint.shadowRoot.querySelector<HTMLElement>(
            '#entrypoint');
    assertTrue(!!entrypointButton, 'Entrypoint button');
    entrypointButton.click();
    await microtasksFinished();

    const actionMenu = entrypointAndMenu.shadowRoot.querySelector(
        'cr-composebox-contextual-action-menu');
    assertTrue(!!actionMenu, 'Action menu');
    const createImageButton = actionMenu.shadowRoot.querySelector<HTMLElement>(
        `button[data-mode="${ToolMode.kImageGen}"]`);
    assertTrue(!!createImageButton, 'Create images button');
    createImageButton.click();
    await microtasksFinished();

    // Assert.
    const event = await whenOpenComposeBox;
    assertEquals(ToolMode.kImageGen, event.detail.mode);
  });

  test('hides the "+" entrypoint when PEC allows no inputs', async () => {
    const entrypointAndMenu =
        realbox.shadowRoot.querySelector<ContextualEntrypointAndMenuElement>(
            '#context');
    assertTrue(!!entrypointAndMenu);
    assertTrue(!!entrypointAndMenu.shadowRoot.querySelector(
        'cr-composebox-contextual-entrypoint-button'));

    testProxy.callbackRouterRemote.onInputStateChanged(new MockInputState());
    await testProxy.callbackRouterRemote.$.flushForTesting();
    await microtasksFinished();

    assertFalse(!!entrypointAndMenu.shadowRoot.querySelector(
        'cr-composebox-contextual-entrypoint-button'));
  });

  test('reports the "+" element as it is added and removed', async () => {
    const whenRemoved = eventToPromise<CustomEvent<HTMLElement|null>>(
        'contextual-entrypoint-changed', realbox);
    testProxy.callbackRouterRemote.onInputStateChanged(new MockInputState());
    await testProxy.callbackRouterRemote.$.flushForTesting();
    assertEquals(null, (await whenRemoved).detail);

    const whenAdded = eventToPromise<CustomEvent<HTMLElement|null>>(
        'contextual-entrypoint-changed', realbox);
    testProxy.callbackRouterRemote.onInputStateChanged(SAMPLE_INPUT_STATE);
    await testProxy.callbackRouterRemote.$.flushForTesting();
    const entrypoint = (await whenAdded).detail;
    assertTrue(!!entrypoint);
    assertEquals('entrypoint', entrypoint.id);
  });

  test('pasting files opens composebox', async () => {
    loadTimeData.overrideValues({composeboxFileMaxCount: 2});
    realbox = await createAndAppendRealbox({ntpRealboxNextEnabled: true});

    const pngFile = new File([''], 'pasted.png', {type: 'image/png'});
    const pdfFile = new File([''], 'pasted.pdf', {type: 'application/pdf'});

    const dataTransfer = new DataTransfer();
    dataTransfer.items.add(pngFile);
    dataTransfer.items.add(pdfFile);
    const pasteEvent = new ClipboardEvent('paste', {
      clipboardData: dataTransfer,
      bubbles: true,
      cancelable: true,
      composed: true,
    });

    const whenOpenComposeBox = eventToPromise<CustomEvent<ComposeboxState>>(
        'open-composebox', realbox);
    realbox.$.input.inputElement.dispatchEvent(pasteEvent);
    await microtasksFinished();
    const event = await whenOpenComposeBox;

    assertTrue(!!event);
    assertEquals(event.detail.files.length, 2);
    const file1 = event.detail.files[0] as FileUpload;
    assertEquals('pasted.png', file1.file.name);
    assertEquals('image/png', file1.file.type);
    const file2 = event.detail.files[1] as FileUpload;
    assertEquals('pasted.pdf', file2.file.name);
    assertEquals('application/pdf', file2.file.type);
  });

  test('pasting text affects preventInlineAutocomplete', async () => {
    // Re-create realbox to pick up new loadTimeData.
    realbox = await createAndAppendRealbox({ntpRealboxNextEnabled: true});

    let openComposeboxCalled = false;
    realbox.addEventListener('open-composebox', () => {
      openComposeboxCalled = true;
    });

    const dataTransfer = new DataTransfer();
    dataTransfer.setData('text/plain', 'hello');
    const pasteEvent = new ClipboardEvent('paste', {
      clipboardData: dataTransfer,
      bubbles: true,
      cancelable: true,
      composed: true,
    });

    realbox.$.input.inputElement.dispatchEvent(pasteEvent);
    await microtasksFinished();

    assertFalse(pasteEvent.defaultPrevented);
    assertFalse(openComposeboxCalled);
    assertTrue(realbox.$.input.preventInlineAutocomplete(''));
    assertEquals(1, metrics.count('NewTabPage.Realbox.Paste', 1));
    assertEquals(1, metrics.count('NewTabPage.Realbox.Paste', 0));
  });

  test('pasting into realbox records NewTabPage.Realbox.Paste', async () => {
    realbox = await createAndAppendRealbox();
    assertEquals(0, metrics.count('NewTabPage.Realbox.Paste'));

    const pasteEvent = new ClipboardEvent('paste', {
      clipboardData: new DataTransfer(),
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    realbox.$.input.inputElement.dispatchEvent(pasteEvent);
    await microtasksFinished();

    assertEquals(1, metrics.count('NewTabPage.Realbox.Paste', 1));
    assertEquals(1, metrics.count('NewTabPage.Realbox.Paste', 0));
  });

  test('useWebKitSearchboxIcons with compose button enabled', async () => {
    realbox = createAndAppendRealbox({
      composeButtonEnabled: true,
      searchboxChromeRefreshTheming: false,
      colorSourceIsBaseline: false,
    });
    await microtasksFinished();
    const expectedVoiceIcon =
        document.documentElement.hasAttribute('webui-rounded-icons') ?
        'mic.svg' :
        'mic_old.svg';

    const buttonsToTest = [
      {
        selector: '#voiceSearchButton',
        iconUrl: `url("chrome://resources/cr_components/searchbox/icons/${
            expectedVoiceIcon}")`,
      },
      {
        selector: '#lensSearchButton',
        iconUrl: 'url("chrome://resources/cr_components/searchbox/icons/' +
            'camera.svg")',
      },
    ];
    for (const {selector, iconUrl} of buttonsToTest) {
      const button = realbox.shadowRoot.querySelector<HTMLElement>(selector);
      assertTrue(!!button);
      assertStyle(button, '-webkit-mask-image', iconUrl);
      assertStyle(button, 'background-image', 'none');
    }
  });

  test('clicking composebox button emits an event.', async () => {
    const whenOpenComposeBox = eventToPromise<CustomEvent<ComposeboxState>>(
        'open-composebox', realbox);

    const composeButton =
        realbox.shadowRoot.querySelector<HTMLElement>('#composeButton');
    assertTrue(!!composeButton);

    composeButton.dispatchEvent(new CustomEvent('compose-click', {
      detail: {
        button: 0,
        ctrlKey: false,
        metaKey: false,
        shiftKey: false,
      },
      bubbles: true,
      composed: true,
    }));

    const event = await whenOpenComposeBox;
    // Only set with dynamic AIM fulfillment.
    assertFalse(!!event.detail.enterAimMode);

    const metricName = 'ContextualSearch.AiModeButtonClick.NtpRealbox';
    assertEquals(2, metrics.count(metricName));
    assertEquals(1, metrics.count(metricName, true));
  });

  test(
      'clicking composebox button enters AI Mode with dynamic AIM fulfillment',
      async () => {
        loadTimeData.overrideValues({dynamicAimFulfillmentEnabled: true});
        realbox = createAndAppendRealbox({
          composeButtonEnabled: true,
          composeboxEnabled: true,
          ntpRealboxNextEnabled: true,
        });
        await microtasksFinished();
        const whenOpenComposeBox = eventToPromise<CustomEvent<ComposeboxState>>(
            'open-composebox', realbox);

        const composeButton =
            realbox.shadowRoot.querySelector<HTMLElement>('#composeButton');
        assertTrue(!!composeButton);
        composeButton.dispatchEvent(new CustomEvent('compose-click', {
          detail: {button: 0, ctrlKey: false, metaKey: false, shiftKey: false},
          bubbles: true,
          composed: true,
        }));

        const event = await whenOpenComposeBox;
        assertTrue(!!event.detail.enterAimMode);
        loadTimeData.overrideValues({dynamicAimFulfillmentEnabled: false});
      });

  test('clicking composebox button with text records user action', () => {
    const inputEl = realbox.$.input;
    inputEl.shadowRoot.querySelector<HTMLInputElement>('#input')!.value =
        'hello';
    inputEl.shadowRoot.querySelector('#input')!.dispatchEvent(
        new InputEvent('input'));

    const composeButton =
        realbox.shadowRoot.querySelector<HTMLElement>('#composeButton');
    assertTrue(!!composeButton);

    composeButton.dispatchEvent(new CustomEvent('compose-click', {
      detail: {
        button: 0,
        ctrlKey: false,
        metaKey: false,
        shiftKey: false,
      },
      bubbles: true,
      composed: true,
    }));

    const submitUserActionName =
        'ContextualSearch.UserAction.SubmitQueryV2.WithoutContext.NewTabPage';
    assertEquals(1, metrics.count(submitUserActionName));

    const submitHistogramName =
        'ContextualSearch.UserAction.SubmitQueryV2.NewTabPage';
    assertEquals(1, metrics.count(submitHistogramName, /*WithoutContext*/ 0));

    const buttonMetricName = 'ContextualSearch.AiModeButtonClick.NtpRealbox';
    assertEquals(2, metrics.count(buttonMetricName));
    assertEquals(1, metrics.count(buttonMetricName, true));

    assertEquals(1, testProxy.handler.getCallCount('notifySessionStarted'));
    assertEquals(1, testProxy.handler.getCallCount('submitQuery'));
    const args = testProxy.handler.getArgs('submitQuery')[0];
    assertEquals('hello', args.queryText);  // query
  });

  test('hovering on composebox button plays the animation.', async () => {
    const composeButton =
        realbox.shadowRoot.querySelector('cr-searchbox-compose-button');
    assertTrue(!!composeButton);

    await composeButton.updateComplete;

    const glowAnimationWrapper = composeButton.$.glowAnimationWrapper;

    glowAnimationWrapper.classList.remove('play');
    assertFalse(glowAnimationWrapper.classList.contains('play'));

    glowAnimationWrapper.dispatchEvent(new MouseEvent('mouseenter'));
    await microtasksFinished();

    const gradient = glowAnimationWrapper.querySelector('.gradient');
    const mask = glowAnimationWrapper.querySelector('.mask');

    const gradientBeforeStyle = getComputedStyle(gradient!, '::before');
    const maskBeforeStyle = getComputedStyle(mask!, '::before');

    assertEquals('running', gradientBeforeStyle.animationPlayState);
    assertEquals('running', maskBeforeStyle.animationPlayState);
  });

  test('composeanimation does not play on page load.', async () => {
    loadTimeData.overrideValues({searchboxShowComposeAnimation: true});

    realbox = createAndAppendRealbox({
      composeButtonEnabled: true,
      composeboxEnabled: true,
      ntpRealboxNextEnabled: true,
      searchboxLayoutMode: 'Compact',
    });
    await microtasksFinished();

    const composeButton =
        realbox.shadowRoot.querySelector('cr-searchbox-compose-button');
    assertTrue(!!composeButton);
    await composeButton.updateComplete;

    const glowAnimationWrapper = composeButton.$.glowAnimationWrapper;
    assertFalse(glowAnimationWrapper.classList.contains('play'));
  });

  test('compose animation does not play on page load.', async () => {
    loadTimeData.overrideValues({searchboxShowComposeAnimation: false});

    realbox = createAndAppendRealbox({
      composeButtonEnabled: true,
      composeboxEnabled: true,
      ntpRealboxNextEnabled: true,
      searchboxLayoutMode: 'Compact',
    });
    await microtasksFinished();

    const composeButton =
        realbox.shadowRoot.querySelector('cr-searchbox-compose-button');
    assertTrue(!!composeButton);
    await composeButton.updateComplete;

    const glowAnimationWrapper = composeButton.$.glowAnimationWrapper;
    assertFalse(glowAnimationWrapper.classList.contains('play'));
  });

  test('tabbing with inline autocompletion', async () => {
    realbox.$.input.focus();
    assertEquals(realbox.$.input, realbox.shadowRoot.activeElement);

    realbox.$.input.inputElement.value = 'goo';
    realbox.$.input.inputElement.dispatchEvent(new InputEvent('input'));
    await microtasksFinished();

    const matches = [createSearchMatch({
      allowedToBeDefaultMatch: true,
      inlineAutocompletion: 'gle',
    })];

    testProxy.callbackRouterRemote.autocompleteResultChanged(
        createAutocompleteResult({
          queryId: realbox.activeQueryId,
          input: realbox.$.input.inputElement.value.trimStart(),
          matches: matches,
        }));
    await microtasksFinished();
    assertEquals('google', realbox.$.input.inputElement.value, 'input value');

    let start = realbox.$.input.inputElement.selectionStart!;
    let end = realbox.$.input.inputElement.selectionEnd!;
    assertEquals(
        'gle', realbox.$.input.inputElement.value.substring(start, end));

    // Tab key accepts the inline autocompletion, moves the cursor to the end,
    // and re-queries the autocomplete with the full text.
    const tabEvent = new KeyboardEvent('keydown', {
      bubbles: true,
      cancelable: true,
      composed: true,
      key: 'Tab',
    });
    realbox.$.inputWrapper.dispatchEvent(tabEvent);
    assertTrue(tabEvent.defaultPrevented, 'default prevented');

    assertEquals('google', realbox.$.input.inputElement.value);
    start = realbox.$.input.inputElement.selectionStart!;
    end = realbox.$.input.inputElement.selectionEnd!;
    assertEquals(start, end);
    assertEquals(realbox.$.input.inputElement.value.length, start);

    // Shift+Tab clears inline autocompletion without triggering a new query.
    realbox.$.input.inputElement.value = 'goo';
    realbox.$.input.inputElement.dispatchEvent(new InputEvent('input'));
    await microtasksFinished();

    testProxy.callbackRouterRemote.autocompleteResultChanged(
        createAutocompleteResult({
          queryId: realbox.activeQueryId,
          input: realbox.$.input.inputElement.value.trimStart(),
          matches: matches,
        }));
    await microtasksFinished();
    assertEquals('google', realbox.$.input.inputElement.value, 'input value');

    const shiftTabEvent = new KeyboardEvent('keydown', {
      bubbles: true,
      cancelable: true,
      composed: true,
      key: 'Tab',
      shiftKey: true,
    });
    realbox.$.inputWrapper.dispatchEvent(shiftTabEvent);

    assertEquals('goo', realbox.$.input.inputElement.value);
    assertFalse(shiftTabEvent.defaultPrevented);

    start = realbox.$.input.inputElement.selectionStart!;
    end = realbox.$.input.inputElement.selectionEnd!;
    assertEquals(start, end);
    assertEquals('goo'.length, start);
  });

  test('metrics are recorded for ToolMode clicks', async () => {
    loadTimeData.overrideValues({
      composeboxSource: 'TestSource',
    });
    realbox = createAndAppendRealbox({
      composeButtonEnabled: true,
      composeboxEnabled: true,
      ntpRealboxNextEnabled: true,
    });
    await microtasksFinished();

    const entrypointAndMenu = realbox.shadowRoot.querySelector(
        'cr-composebox-contextual-entrypoint-and-menu');
    assertTrue(!!entrypointAndMenu);

    entrypointAndMenu.dispatchEvent(new CustomEvent('tool-click', {
      detail: {toolMode: ToolMode.kDeepSearch},
    }));

    const metricName =
        'TestSource.AimEntrypoint.ClassicPopup.ContextualElement.Clicked';
    assertEquals(1, metrics.count(metricName, ContextType.DEEP_RESEARCH));

    entrypointAndMenu.dispatchEvent(new CustomEvent('tool-click', {
      detail: {toolMode: ToolMode.kImageGen},
    }));
    assertEquals(1, metrics.count(metricName, ContextType.IMAGE_GEN));

    entrypointAndMenu.dispatchEvent(new CustomEvent('tool-click', {
      detail: {toolMode: ToolMode.kCanvas},
    }));
    assertEquals(1, metrics.count(metricName, ContextType.CANVAS));
  });

  test('metrics are recorded for ModelMode clicks', async () => {
    loadTimeData.overrideValues({
      composeboxSource: 'TestSource',
    });
    realbox = createAndAppendRealbox({
      composeButtonEnabled: true,
      composeboxEnabled: true,
      ntpRealboxNextEnabled: true,
    });
    await microtasksFinished();

    const entrypointAndMenu = realbox.shadowRoot.querySelector(
        'cr-composebox-contextual-entrypoint-and-menu');
    assertTrue(!!entrypointAndMenu);

    const metricName =
        'TestSource.AimEntrypoint.ClassicPopup.ContextualElement.Clicked';

    entrypointAndMenu.dispatchEvent(new CustomEvent('model-click', {
      detail: {model: ModelMode.kGeminiProAutoroute},
    }));
    assertEquals(1, metrics.count(metricName, ContextType.AUTO_MODEL));

    entrypointAndMenu.dispatchEvent(new CustomEvent('model-click', {
      detail: {model: ModelMode.kGeminiPro},
    }));
    assertEquals(1, metrics.count(metricName, ContextType.THINKING_MODEL));

    entrypointAndMenu.dispatchEvent(new CustomEvent('model-click', {
      detail: {model: ModelMode.kGeminiRegular},
    }));
    assertEquals(1, metrics.count(metricName, ContextType.REGULAR_MODEL));

    entrypointAndMenu.dispatchEvent(new CustomEvent('model-click', {
      detail: {model: ModelMode.kGeminiProNoGenUi},
    }));
    assertEquals(1, metrics.count(metricName, ContextType.PRO_NO_GEN_UI_MODEL));
  });

  test('metrics are recorded for drive uploads', async () => {
    loadTimeData.overrideValues({
      composeboxSource: 'TestSource',
    });
    realbox = createAndAppendRealbox({
      composeButtonEnabled: true,
      composeboxEnabled: true,
      ntpRealboxNextEnabled: true,
    });
    await microtasksFinished();

    const entrypointAndMenu = realbox.shadowRoot.querySelector(
        'cr-composebox-contextual-entrypoint-and-menu');
    assertTrue(!!entrypointAndMenu);

    const metricName =
        'TestSource.AimEntrypoint.ClassicPopup.ContextualElement.Clicked';

    testProxy.handler.setResultFor('getDriveDisclaimerStatus', Promise.resolve({
      status: DriveDisclaimerStatus.kAccepted,
    }));

    entrypointAndMenu.fire('open-drive-upload');
    await testProxy.handler.whenCalled('onDriveUploadClicked');
    await microtasksFinished();
    assertEquals(1, metrics.count(metricName, ContextType.DRIVE));
  });

  test('metrics are recorded for file uploads', async () => {
    loadTimeData.overrideValues({
      composeboxSource: 'TestSource',
    });
    realbox = createAndAppendRealbox({
      composeButtonEnabled: true,
      composeboxEnabled: true,
      ntpRealboxNextEnabled: true,
    });
    await microtasksFinished();

    const fileInputs =
        realbox.shadowRoot.querySelector('cr-composebox-file-inputs');
    assertTrue(!!fileInputs);

    const metricName =
        'TestSource.AimEntrypoint.ClassicPopup.ContextualElement.Clicked';

    const dataTransferImage = new DataTransfer();
    dataTransferImage.items.add(
        new File([''], 'test.png', {type: 'image/png'}));

    fileInputs.dispatchEvent(new CustomEvent('file-change', {
      detail: {files: dataTransferImage.files},
    }));
    assertEquals(1, metrics.count(metricName, ContextType.IMAGE));

    const dataTransferFile = new DataTransfer();
    dataTransferFile.items.add(
        new File([''], 'test.pdf', {type: 'application/pdf'}));

    fileInputs.dispatchEvent(new CustomEvent('file-change', {
      detail: {files: dataTransferFile.files},
    }));
    assertEquals(1, metrics.count(metricName, ContextType.FILE));
  });

  test('metrics are recorded for tab additions', async () => {
    loadTimeData.overrideValues({
      composeboxSource: 'TestSource',
    });
    realbox = createAndAppendRealbox({
      composeButtonEnabled: true,
      composeboxEnabled: true,
      ntpRealboxNextEnabled: true,
    });
    await microtasksFinished();

    const entrypointAndMenu = realbox.shadowRoot.querySelector(
        'cr-composebox-contextual-entrypoint-and-menu');
    assertTrue(!!entrypointAndMenu);

    const metricName =
        'TestSource.AimEntrypoint.ClassicPopup.ContextualElement.Clicked';

    entrypointAndMenu.dispatchEvent(new CustomEvent('add-tab-context', {
      detail: {
        id: 1,
        title: 'Title',
        url: {url: 'http://test.com'},
        delayUpload: false,
        origin: 0,
      },
    }));
    assertEquals(1, metrics.count(metricName, ContextType.TAB));
  });

  test('metrics are recorded for shown context menu items', async () => {
    loadTimeData.overrideValues({
      composeboxSource: 'TestSource',
    });
    realbox = createAndAppendRealbox({
      composeButtonEnabled: true,
      composeboxEnabled: true,
      ntpRealboxNextEnabled: true,
    });
    await microtasksFinished();

    const metricName =
        'TestSource.AimEntrypoint.ClassicPopup.ContextualElement.Shown';

    // Verify no metrics are recorded initially.
    assertEquals(0, metrics.count(metricName));

    // Setup tab suggestions.
    const sampleTabs = [
      {
        tabId: 1,
        title: 'Sample Tab 1',
        url: 'https://example.com/1',
        lastActive: {internalValue: BigInt(1)},
      },
      {
        tabId: 2,
        title: 'Sample Tab 2',
        url: 'https://example.com/2',
        lastActive: {internalValue: BigInt(2)},
      },
    ];
    testProxy.handler.setResultFor(
        'getRecentTabs', Promise.resolve({tabs: sampleTabs}));
    testProxy.handler.reset();

    // Open context menu to trigger shown metrics.
    const entrypointAndMenu = realbox.shadowRoot.querySelector(
        'cr-composebox-contextual-entrypoint-and-menu');
    assertTrue(!!entrypointAndMenu);
    entrypointAndMenu.dispatchEvent(new CustomEvent('context-menu-opened'));
    await microtasksFinished();

    assertEquals(testProxy.handler.getCallCount('getRecentTabs'), 1);

    // Verify shown metrics for input types based on SAMPLE_INPUT_STATE
    assertEquals(1, metrics.count(metricName, ContextType.IMAGE));
    assertEquals(1, metrics.count(metricName, ContextType.FILE));
    assertEquals(1, metrics.count(metricName, ContextType.TAB));

    // Verify shown metrics for tools based on SAMPLE_INPUT_STATE
    assertEquals(1, metrics.count(metricName, ContextType.DEEP_RESEARCH));
    assertEquals(1, metrics.count(metricName, ContextType.IMAGE_GEN));
    assertEquals(0, metrics.count(metricName, ContextType.CANVAS));

    // Verify shown metrics for models based on SAMPLE_INPUT_STATE
    assertEquals(1, metrics.count(metricName, ContextType.REGULAR_MODEL));
    assertEquals(1, metrics.count(metricName, ContextType.THINKING_MODEL));
    assertEquals(0, metrics.count(metricName, ContextType.AUTO_MODEL));
  });

  test(
      'clicking composebox button with a URL clears text and opens composebox',
      async () => {
        const inputEl = realbox.$.input;
        inputEl.shadowRoot.querySelector<HTMLInputElement>('#input')!.value =
            'https://example.com';
        inputEl.shadowRoot.querySelector('#input')!.dispatchEvent(
            new InputEvent('input'));

        const matches = [createSearchMatch({
          allowedToBeDefaultMatch: true,
          isSearchType: false,
        })];

        testProxy.callbackRouterRemote.autocompleteResultChanged(
            createAutocompleteResult({
              input: 'https://example.com',
              matches: matches,
            }));
        await microtasksFinished();

        const composeButton =
            realbox.shadowRoot.querySelector<HTMLElement>('#composeButton');
        assertTrue(!!composeButton);

        const whenOpenComposeBox = eventToPromise<CustomEvent<ComposeboxState>>(
            'open-composebox', realbox);

        composeButton.dispatchEvent(new CustomEvent('compose-click', {
          detail: {
            button: 0,
            ctrlKey: false,
            metaKey: false,
            shiftKey: false,
          },
          bubbles: true,
          composed: true,
        }));

        const event = await whenOpenComposeBox;
        assertEquals('', event.detail.text);
        assertEquals('', realbox.$.input.inputElement.value);
      });

  test(
      'composebox button with URL and composebox disabled sends empty query',
      async () => {
        realbox.composeboxEnabled = false;

        const inputEl = realbox.$.input;
        inputEl.shadowRoot.querySelector<HTMLInputElement>('#input')!.value =
            'https://example.com';
        inputEl.shadowRoot.querySelector('#input')!.dispatchEvent(
            new InputEvent('input'));

        const matches = [createSearchMatch({
          allowedToBeDefaultMatch: true,
          isSearchType: false,
        })];

        testProxy.callbackRouterRemote.autocompleteResultChanged(
            createAutocompleteResult({
              input: 'https://example.com',
              matches: matches,
            }));
        await microtasksFinished();

        const composeButton =
            realbox.shadowRoot.querySelector<HTMLElement>('#composeButton');
        assertTrue(!!composeButton);

        composeButton.dispatchEvent(new CustomEvent('compose-click', {
          detail: {
            button: 0,
            ctrlKey: false,
            metaKey: false,
            shiftKey: false,
          },
          bubbles: true,
          composed: true,
        }));

        assertEquals(1, testProxy.handler.getCallCount('submitQuery'));
        const args = testProxy.handler.getArgs('submitQuery')[0];
        assertEquals('', args.queryText);
      });

  test('sets darkThemeColorsEnabled as false on search-animated-glow', () => {
    const animatedGlow =
        realbox.shadowRoot.querySelector<SearchAnimatedGlowElement>(
            'search-animated-glow');
    assertTrue(!!animatedGlow);
    assertFalse(animatedGlow.darkThemeColorsEnabled);
  });

  test(
      'compose button hides for URL suggestions when ' +
          'ntpRealboxDynamicAiModeButton is enabled',
      async () => {
        loadTimeData.overrideValues({ntpRealboxDynamicAiModeButton: true});

        // Re-create realbox to pick up new loadTimeData.
        realbox = createAndAppendRealbox({
          composeButtonEnabled: true,
        });
        await microtasksFinished();

        // Initially, with no results, compose button should be visible.
        let composeButton =
            realbox.shadowRoot.querySelector('cr-searchbox-compose-button');
        assertTrue(!!composeButton);

        // Simulate autocomplete result with a URL suggestion as default match.
        const urlMatch = createSearchMatch({
          isSearchType: false,
          allowedToBeDefaultMatch: true,
        });
        realbox.result = createAutocompleteResult({
          matches: [urlMatch],
        });
        await microtasksFinished();

        // Compose button should be hidden.
        composeButton =
            realbox.shadowRoot.querySelector('cr-searchbox-compose-button');
        assertFalse(!!composeButton);

        // Simulate autocomplete result with a Search suggestion as default match.
        const searchMatch = createSearchMatch({
          isSearchType: true,
          allowedToBeDefaultMatch: true,
        });
        realbox.result = createAutocompleteResult({
          matches: [searchMatch],
        });
        await microtasksFinished();

        // Compose button should be visible again.
        composeButton =
            realbox.shadowRoot.querySelector('cr-searchbox-compose-button');
        assertTrue(!!composeButton);
      });

  test(
      'compose button does not hide for URL suggestions in ZPS (not default match) when ' +
          'ntpRealboxDynamicAiModeButton is enabled',
      async () => {
        loadTimeData.overrideValues({ntpRealboxDynamicAiModeButton: true});

        realbox = createAndAppendRealbox({
          composeButtonEnabled: true,
        });
        await microtasksFinished();

        // Simulate ZPS result: first match is a URL but not allowed to be default.
        const urlMatch = createSearchMatch({
          isSearchType: false,
          allowedToBeDefaultMatch: false,
        });
        realbox.result = createAutocompleteResult({
          matches: [urlMatch],
        });
        await microtasksFinished();

        // Compose button should be visible.
        const composeButton =
            realbox.shadowRoot.querySelector('cr-searchbox-compose-button');
        assertTrue(!!composeButton);
      });

   test('has-user-input attribute is set when typing', async () => {
      loadTimeData.overrideValues({ntpRealboxDynamicAiModeButton: true});
      realbox = createAndAppendRealbox({
        composeButtonEnabled: true,
        composeboxEnabled: true,
        ntpRealboxNextEnabled: true,
      });
      await microtasksFinished();
      const composeButton =
          realbox.shadowRoot.querySelector('cr-searchbox-compose-button');
      assertTrue(!!composeButton);

      assertFalse(composeButton.hasAttribute('has-user-input'));

      // Simulate typing
      realbox.$.input.dispatchEvent(new CustomEvent('searchbox-input-text-updated', {
        detail: {value: 'hello', isComposing: false},
      }));
      await microtasksFinished();
      assertTrue(composeButton.hasAttribute('has-user-input'));

      // Simulate clearing input
      realbox.$.input.dispatchEvent(new CustomEvent('searchbox-input-text-updated', {
        detail: {value: '', isComposing: false},
      }));
      await microtasksFinished();
      assertFalse(composeButton.hasAttribute('has-user-input'));
    });

    test('onInputStateChanged updates inputState_', async () => {
      const newInputState = new MockInputState({
        allowedTools: [ToolMode.kDeepSearch],
        allowedModels: [ModelMode.kGeminiPro],
      });
      testProxy.callbackRouterRemote.onInputStateChanged(newInputState);
      await testProxy.callbackRouterRemote.$.flushForTesting();
      await microtasksFinished();
      const contextualEntrypoint =
          realbox.shadowRoot.querySelector<ContextualEntrypointAndMenuElement>(
              '#context')!;
      assertTrue(!!contextualEntrypoint);
      const inputState = contextualEntrypoint.inputState;
      assertTrue(!!inputState);
      assertEquals(ToolMode.kDeepSearch, inputState.allowedTools[0]);
      assertEquals(ModelMode.kUnspecified, inputState.activeModel);
    });

    test(
        'late getInputState does not overwrite pushed onInputStateChanged',
        async () => {
          const resolver = new PromiseResolver<{state: InputState}>();
          testProxy.handler.resetResolver('getInputState');
          testProxy.handler.setResultFor('getInputState', resolver.promise);

          const freshRealbox = createAndAppendRealbox({
            composeButtonEnabled: true,
            composeboxEnabled: true,
            ntpRealboxNextEnabled: true,
          });
          await testProxy.handler.whenCalled('getInputState');

          const pushedState = new MockInputState({
            allowedTools: [ToolMode.kDeepSearch],
            allowedModels: [ModelMode.kGeminiPro],
            activeModel: ModelMode.kGeminiPro,
          });
          testProxy.callbackRouterRemote.onInputStateChanged(pushedState);
          await testProxy.callbackRouterRemote.$.flushForTesting();
          await microtasksFinished();

          const contextualEntrypoint =
              freshRealbox.shadowRoot
                  .querySelector<ContextualEntrypointAndMenuElement>(
                      '#context')!;
          assertTrue(!!contextualEntrypoint);
          assertDeepEquals(
              [ToolMode.kDeepSearch],
              contextualEntrypoint.inputState?.allowedTools);

          // Resolve initial pull with a stale snapshot.
          resolver.resolve({
            state: new MockInputState({
              allowedTools: [ToolMode.kImageGen],
            }),
          });
          await microtasksFinished();

          const inputState = contextualEntrypoint.inputState;
          assertTrue(!!inputState);
          assertDeepEquals([ToolMode.kDeepSearch], inputState.allowedTools);
          assertEquals(ModelMode.kUnspecified, inputState.activeModel);
        });

    test(
        'disconnected while awaiting getInputState skips ' +
            'getSmartTabSharingActive',
        async () => {
          const resolver = new PromiseResolver<{state: InputState}>();
          testProxy.handler.resetResolver('getInputState');
          testProxy.handler.setResultFor('getInputState', resolver.promise);
          // <if expr="not is_android">
          testProxy.handler.resetResolver('getSmartTabSharingActive');
          testProxy.handler.setResultFor(
              'getSmartTabSharingActive', Promise.resolve({active: true}));
          // </if>

          const freshRealbox = createAndAppendRealbox({
            composeButtonEnabled: true,
            composeboxEnabled: true,
            ntpRealboxNextEnabled: true,
          });
          await testProxy.handler.whenCalled('getInputState');

          freshRealbox.remove();
          resolver.resolve({
            state: new MockInputState({allowedTools: [ToolMode.kImageGen]}),
          });
          await microtasksFinished();

          const contextualEntrypoint =
              freshRealbox.shadowRoot
                  .querySelector<ContextualEntrypointAndMenuElement>(
                      '#context')!;
          assertTrue(!!contextualEntrypoint);
          assertEquals(null, contextualEntrypoint.inputState);
          // <if expr="not is_android">
          assertEquals(
              0, testProxy.handler.getCallCount('getSmartTabSharingActive'));
          // </if>
        });

    test(
        'stale getInputState from prior connection is ignored after reconnect',
        async () => {
          const firstResolver = new PromiseResolver<{state: InputState}>();
          const secondResolver = new PromiseResolver<{state: InputState}>();
          testProxy.handler.resetResolver('getInputState');
          testProxy.handler.setResultFor(
              'getInputState', firstResolver.promise);
          // <if expr="not is_android">
          testProxy.handler.resetResolver('getSmartTabSharingActive');
          testProxy.handler.setResultFor(
              'getSmartTabSharingActive', Promise.resolve({active: false}));
          // </if>

          const freshRealbox = createAndAppendRealbox({
            composeButtonEnabled: true,
            composeboxEnabled: true,
            ntpRealboxNextEnabled: true,
          });
          await testProxy.handler.whenCalled('getInputState');

          freshRealbox.remove();
          testProxy.handler.resetResolver('getInputState');
          testProxy.handler.setResultFor(
              'getInputState', secondResolver.promise);
          document.body.appendChild(freshRealbox);
          await testProxy.handler.whenCalled('getInputState');

          firstResolver.resolve({
            state: new MockInputState({allowedTools: [ToolMode.kImageGen]}),
          });
          await microtasksFinished();

          const contextualEntrypoint =
              freshRealbox.shadowRoot
                  .querySelector<ContextualEntrypointAndMenuElement>(
                      '#context')!;
          assertTrue(!!contextualEntrypoint);
          assertEquals(null, contextualEntrypoint.inputState);
          // <if expr="not is_android">
          assertEquals(
              0, testProxy.handler.getCallCount('getSmartTabSharingActive'));
          // </if>

          secondResolver.resolve({
            state: new MockInputState({
              allowedTools: [ToolMode.kDeepSearch],
              activeModel: ModelMode.kGeminiPro,
            }),
          });
          await microtasksFinished();
          assertDeepEquals(
              [ToolMode.kDeepSearch],
              contextualEntrypoint.inputState?.allowedTools);
          assertEquals(
              ModelMode.kUnspecified,
              contextualEntrypoint.inputState?.activeModel);
          // <if expr="not is_android">
          assertEquals(
              1, testProxy.handler.getCallCount('getSmartTabSharingActive'));
          // </if>
        });

    suite('DynamicAiModeButton', () => {
      test('dynamic attribute is set correctly', async () => {
        loadTimeData.overrideValues({ntpRealboxDynamicAiModeButton: true});
        realbox = createAndAppendRealbox({
          composeButtonEnabled: true,
          composeboxEnabled: true,
          ntpRealboxNextEnabled: true,
        });
        await microtasksFinished();
        const composeButton =
            realbox.shadowRoot.querySelector('cr-searchbox-compose-button');
        assertTrue(!!composeButton);
        assertTrue(composeButton.hasAttribute('dynamic'));
      });

      test('inherit-visibility attribute follows loadTimeData', async () => {
        loadTimeData.overrideValues({
          ntpRealboxDynamicAiModeButton: true,
          ntpRealboxDynamicAiModeButtonPreventEarlyPaint: true,
        });
        realbox = createAndAppendRealbox({
          composeButtonEnabled: true,
          composeboxEnabled: true,
          ntpRealboxNextEnabled: true,
        });
        await microtasksFinished();
        const composeButton =
            realbox.shadowRoot.querySelector('cr-searchbox-compose-button');
        assertTrue(!!composeButton);
        assertTrue(composeButton.hasAttribute('inherit-visibility'));
      });

      test(
          'inherit-visibility attribute is not set when disabled', async () => {
            loadTimeData.overrideValues({
              ntpRealboxDynamicAiModeButton: true,
              ntpRealboxDynamicAiModeButtonPreventEarlyPaint: false,
            });
            realbox = createAndAppendRealbox({
              composeButtonEnabled: true,
              composeboxEnabled: true,
              ntpRealboxNextEnabled: true,
            });
            await microtasksFinished();
            const composeButton =
                realbox.shadowRoot.querySelector('cr-searchbox-compose-button');
            assertTrue(!!composeButton);
            assertFalse(composeButton.hasAttribute('inherit-visibility'));
          });

      test('dynamic attribute is not set when disabled', async () => {
        loadTimeData.overrideValues({ntpRealboxDynamicAiModeButton: false});
        realbox = createAndAppendRealbox({
          composeButtonEnabled: true,
          composeboxEnabled: true,
          ntpRealboxNextEnabled: true,
        });
        await microtasksFinished();
        const composeButton =
            realbox.shadowRoot.querySelector('cr-searchbox-compose-button');
        assertTrue(!!composeButton);
        assertFalse(composeButton.hasAttribute('dynamic'));
      });

      test('has-user-input attribute is set when text is set', async () => {
        loadTimeData.overrideValues({ntpRealboxDynamicAiModeButton: true});
        realbox = createAndAppendRealbox({
          composeButtonEnabled: true,
          composeboxEnabled: true,
          ntpRealboxNextEnabled: true,
        });
        await microtasksFinished();
        const composeButton =
            realbox.shadowRoot.querySelector('cr-searchbox-compose-button');
        assertTrue(!!composeButton);
        assertFalse(composeButton.hasAttribute('has-user-input'));

        // Simulate the voice search transcript being placed in the input after
        // the stop button is clicked. This does not fire
        // `searchbox-input-text-updated`.
        realbox.setInputText('hello world');
        await microtasksFinished();
        assertTrue(composeButton.hasAttribute('has-user-input'));

        // Whitespace-only text does not count as user input.
        realbox.setInputText('   ');
        await microtasksFinished();
        assertFalse(composeButton.hasAttribute('has-user-input'));

        realbox.setInputText('hello world');
        await microtasksFinished();
        assertTrue(composeButton.hasAttribute('has-user-input'));

        realbox.setInputText('');
        await microtasksFinished();
        assertFalse(composeButton.hasAttribute('has-user-input'));
      });

      test('flips arrow icon in RTL', async () => {
        loadTimeData.overrideValues({ntpRealboxDynamicAiModeButton: true});
        realbox = createAndAppendRealbox({
          composeButtonEnabled: true,
          composeboxEnabled: true,
          ntpRealboxNextEnabled: true,
        });
        await microtasksFinished();
        const composeButton =
            realbox.shadowRoot.querySelector('cr-searchbox-compose-button');
        assertTrue(!!composeButton);
        const arrowIcon =
            composeButton.shadowRoot.querySelector<HTMLElement>('#arrowIcon');
        assertTrue(!!arrowIcon);
        assertEquals('none', window.getComputedStyle(arrowIcon).scale);

        try {
          document.documentElement.dir = 'rtl';
          assertEquals('-1 1', window.getComputedStyle(arrowIcon).scale);
        } finally {
          document.documentElement.dir = 'ltr';
        }
      });
    });
});

// TODO(crbug.com/570702014): Smart Tab Sharing is desktop-only.
// <if expr="not is_android">
suite('NewTabPageRealboxSmartTabSharingTest', () => {
  let realbox: NtpSearchboxElement;
  let testProxy: TestSearchboxBrowserProxy;

  setup(async () => {
    loadTimeData.overrideValues({
      composeboxSmartTabSharingVisible: true,
    });
    testProxy = new TestSearchboxBrowserProxy();
    testProxy.handler.setResultFor(
        'getSmartTabSharingActive', Promise.resolve({active: true}));
    SearchboxBrowserProxy.setInstance(testProxy);

    realbox = createAndAppendRealbox({
      ntpRealboxNextEnabled: true,
    });
    await microtasksFinished();
  });

  test('forwards smart tab sharing properties to context menu', async () => {
    const contextElement = realbox.shadowRoot.querySelector(
        'cr-composebox-contextual-entrypoint-and-menu');
    assertTrue(!!contextElement);
    await microtasksFinished();

    assertTrue(contextElement.smartTabSharingVisible);
    assertTrue(contextElement.smartTabSharingActive);

    // Test that changing it in the context menu propagates back.
    contextElement.fire('smart-tab-sharing-active-changed', {active: false});
    await microtasksFinished();

    assertFalse(realbox.smartTabSharingActive);
    assertEquals(1, testProxy.handler.getCallCount('setSmartTabSharingActive'));
    assertFalse(testProxy.handler.getArgs('setSmartTabSharingActive')[0]);
  });

  test('enabling STS opens composebox', async () => {
    const openComposeboxPromise = eventToPromise('open-composebox', realbox);
    const contextElement = realbox.shadowRoot.querySelector(
        'cr-composebox-contextual-entrypoint-and-menu');
    assertTrue(!!contextElement);
    contextElement.fire('smart-tab-sharing-active-changed', {active: true});
    await openComposeboxPromise;
  });

  test('resetSmartTabSharing clears local state without calling backend by default', () => {
    realbox.smartTabSharingActive = true;
    realbox.resetSmartTabSharing();
    assertFalse(realbox.smartTabSharingActive);
    assertEquals(0, testProxy.handler.getCallCount('resetSmartTabSharing'));
  });

  test('resetSmartTabSharing resets via proxy when resetBackend is true', async () => {
    realbox.smartTabSharingActive = true;
    testProxy.handler.setResultFor(
        'resetSmartTabSharing', Promise.resolve({active: false}));

    realbox.resetSmartTabSharing(/*resetBackend=*/ true);
    // Synchronously cleared to prevent UI flash when composebox closes.
    assertFalse(realbox.smartTabSharingActive);

    await testProxy.handler.whenCalled('resetSmartTabSharing');
    await microtasksFinished();

    assertFalse(realbox.smartTabSharingActive);
  });

  test('resetSmartTabSharing ignores stale responses with generation counter', async () => {
    realbox.smartTabSharingActive = true;
    let resolveReset: (value: {active: boolean}) => void;
    testProxy.handler.setResultFor(
        'resetSmartTabSharing', new Promise(resolve => {
          resolveReset = resolve;
        }));

    realbox.resetSmartTabSharing(/*resetBackend=*/ true);
    assertFalse(realbox.smartTabSharingActive);

    // User re-enables STS while backend call is in flight.
    const contextElement = realbox.shadowRoot.querySelector(
        'cr-composebox-contextual-entrypoint-and-menu');
    assertTrue(!!contextElement);
    contextElement.fire('smart-tab-sharing-active-changed', {active: true});
    assertTrue(realbox.smartTabSharingActive);

    // Stale reset response arrives.
    resolveReset!({active: false});
    await microtasksFinished();

    // Must remain true because newer user action incremented the generation.
    assertTrue(realbox.smartTabSharingActive);
  });
});
// </if>
