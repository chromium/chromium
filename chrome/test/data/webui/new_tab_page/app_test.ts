// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {ActionChipClickDetail, BrowseWidgetsElement, ComposeboxFuseboxActionRequest, ComposeboxVoiceSearchElement, CustomizeButtonsElement, FocusModeToggleElement, Module, OnboardingBannerElement} from 'chrome://new-tab-page/lazy_load.js';
import {ActionChipsRetrievalState, ComposeboxProxyImpl, ModuleRegistry, NtpComposeboxElement, WidgetPlatformProxy} from 'chrome://new-tab-page/lazy_load.js';
import {ActionChipsHandlerRemote, actionChipsProxyFactory, IconType, InputSource, QueryActionOverride, SearchboxOverride} from 'chrome://new-tab-page/new_tab_page.js';
import type {ActionChipsPageRemote, CustomizeButtonsDocumentRemote, FuseboxAction, TabInfo} from 'chrome://new-tab-page/new_tab_page.js';
import {$$, BackgroundManager, browserCommandProxyFactory, CONTEXTUAL_ENTRYPOINT_ELEMENT_ID, CUSTOMIZE_CHROME_BUTTON_ELEMENT_ID, CustomizeButtonsHandlerRemote, customizeButtonsProxyFactory, CustomizeChromeSection, CustomizeDialogPage, GlifAnimationState, newTabPageProxyFactory, NtpCustomizeChromeEntryPoint, NtpElement, SearchboxBrowserProxy, SidePanelOpenTrigger, VoiceAction, WIDGET_PRESETS_CHIP_ELEMENT_ID, WindowProxy} from 'chrome://new-tab-page/new_tab_page.js';
import type {AppElement, Doodle, NtpSearchboxElement, PageRemote, PresetDetails, WidgetPlatformPageRemote} from 'chrome://new-tab-page/new_tab_page.js';
import {BrowserPromoType, NtpBackgroundImageSource, ntpPromoProxyFactory, PageHandlerRemote, ShowNtpPromosResult, WidgetPlatformPageHandlerRemote, widgetPlatformProxyFactory} from 'chrome://new-tab-page/new_tab_page.js';
import {ComposeboxFile} from 'chrome://resources/cr_components/composebox/common.js';
import {PageHandlerRemote as ComposeboxPageHandlerRemote} from 'chrome://resources/cr_components/composebox/composebox.mojom-webui.js';
import type {ComposeboxFileInputsElement} from 'chrome://resources/cr_components/composebox/composebox_file_inputs.js';
import {ContextUploadStatus, InputType, ModelMode, ToolMode} from 'chrome://resources/cr_components/composebox/composebox_query.mojom-webui.js';
import {WindowProxy as ComposeboxWindowProxy} from 'chrome://resources/cr_components/composebox/window_proxy.js';
import {browserProxyFactory as mostVisitedProxyFactory, MostVisitedPageHandlerRemote} from 'chrome://resources/cr_components/most_visited/most_visited.mojom-webui.js';
import type {CrButtonElement} from 'chrome://resources/cr_elements/cr_button/cr_button.js';
import type {CrToastElement} from 'chrome://resources/cr_elements/cr_toast/cr_toast.js';
import {Command, CommandHandlerRemote} from 'chrome://resources/js/browser_command.mojom-webui.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {isMac} from 'chrome://resources/js/platform.js';
import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
import {getDeepActiveElement} from 'chrome://resources/js/util.js';
import {TileSource} from 'chrome://resources/mojo/components/ntp_tiles/tile_source.mojom-webui.js';
import {SuggestInventory} from 'chrome://resources/mojo/components/omnibox/browser/fusebox_action.mojom-webui.js';
import {PageCallbackRouter as SearchboxPageCallbackRouter, PageHandlerRemote as SearchboxPageHandlerRemote, TabAttachmentSource} from 'chrome://resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import {TextDirection} from 'chrome://resources/mojo/mojo/public/mojom/base/text_direction.mojom-webui.js';
import {assertDeepEquals, assertEquals, assertFalse, assertGT, assertLE, assertNear, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {createSuggestTemplateInfo, MockInputState} from 'chrome://webui-test/cr_components/searchbox/searchbox_test_utils.js';
import type {MetricsTracker} from 'chrome://webui-test/metrics_test_support.js';
import {fakeMetricsPrivate} from 'chrome://webui-test/metrics_test_support.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';
import {eventToPromise, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestNtpPromoHandler} from './ntp_promo/ntp_promo_test_common.js';
import {assertCenterAligned, assertEffectiveBorderRadiiCloseTo, assertNotStyle, assertStyle, createBackgroundImage, createFuseboxAction, createTheme, getCenter, getEffectiveBorderRadii, getTextCenter, installMock, LAYOUT_TOLERANCE_PX, queryShadowPath} from './test_support.js';

const VOICE_ACTIONS_METRIC = 'NewTabPage.VoiceActions';
const SHOW_RESULT_METRIC = 'UserEducation.NtpPromos.ShowResult';

suite('NewTabPageAppTest', () => {
  class MockSpeechRecognition {
    onend: (() => void)|null = null;
    start() {}
    stop() {}
    abort() {
      if (this.onend) {
        this.onend();
      }
    }
  }

  suiteSetup(() => {
    Object.assign(window, {webkitSpeechRecognition: MockSpeechRecognition});
    loadTimeData.overrideValues({
      composeboxPersistentAimButton: false,
      composeboxPersistentAimButtonWithX: false,
      composeboxRealboxOutsideClick: false,
    });
  });
  let app: AppElement;
  let customizeButtons: CustomizeButtonsElement;
  let windowProxy: TestMock<WindowProxy>;
  let handler: TestMock<PageHandlerRemote>;
  let callbackRouterRemote: PageRemote;
  let customizeButtonsHandler: TestMock<CustomizeButtonsHandlerRemote>;
  let customizeButtonsCallbackRouterRemote: CustomizeButtonsDocumentRemote;
  let metrics: MetricsTracker;
  let moduleRegistry: TestMock<ModuleRegistry>;
  let backgroundManager: TestMock<BackgroundManager>;
  let moduleResolver: PromiseResolver<Module[]>;
  let searchboxHandler: TestMock<SearchboxPageHandlerRemote>;
  let ntpPromoHandler: TestNtpPromoHandler;

  const url: URL = new URL(location.href);
  const backgroundImageLoadTime: number = 123;

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    // Match new_tab_page.html so <ntp-app> fills the layout viewport without
    // creating a root scrollbar.
    document.documentElement.style.height = '100%';
    document.body.style.height = '100%';
    document.body.style.margin = '0';

    windowProxy = installMock(WindowProxy);
    handler = installMock(PageHandlerRemote, mock => {
      const {instance, remote} = newTabPageProxyFactory.createForTest(mock);
      newTabPageProxyFactory.setInstance(instance);
      callbackRouterRemote = remote;
    });
    customizeButtonsHandler =
        installMock(CustomizeButtonsHandlerRemote, mock => {
          const {instance, remote} =
              customizeButtonsProxyFactory.createForTest(mock);
          customizeButtonsProxyFactory.setInstance(instance);
          customizeButtonsCallbackRouterRemote = remote;
        });
    handler.setPromiseResolveFor('getMostVisitedSettings', {
      customLinksEnabled: false,
      shortcutsVisible: false,
    });
    handler.setPromiseResolveFor('getDoodle', {
      doodle: null,
    });
    handler.setPromiseResolveFor('getModulesIdNames', {data: []});
    handler.setPromiseResolveFor('getModulesOrder', {data: []});
    handler.setPromiseResolveFor(
        'getModulesEligibleForRemoval', {moduleIds: []});
    handler.setPromiseResolveFor(
        'canShowRealboxContextMenuAnimation', {canShow: false});
    windowProxy.setResultMapperFor('matchMedia', (query: string) => {
      return {
        matches: false,
        media: query,
        addListener: () => {},
        addEventListener: () => {},
        removeListener: () => {},
        removeEventListener: () => {},
      };
    });
    windowProxy.setPromiseResolveFor('waitForLazyRender');
    windowProxy.setPromiseResolveFor('ensureLazyLoaded');
    windowProxy.setResultFor('createIframeSrc', '');
    windowProxy.setResultFor('url', url);
    backgroundManager = installMock(BackgroundManager);
    backgroundManager.setPromiseResolveFor(
        'getBackgroundImageLoadTime', backgroundImageLoadTime);
    moduleRegistry = installMock(ModuleRegistry);
    moduleResolver = new PromiseResolver();
    moduleRegistry.setResultFor('initializeModules', moduleResolver.promise);
    metrics = fakeMetricsPrivate();
    ntpPromoHandler = new TestNtpPromoHandler();
    ntpPromoProxyFactory.setInstance(
        ntpPromoProxyFactory.createForTest(ntpPromoHandler).instance);

    installMock(ComposeboxPageHandlerRemote, mock => {
      ComposeboxProxyImpl.setInstance(new ComposeboxProxyImpl(
          mock, new SearchboxPageHandlerRemote(),
          new SearchboxPageCallbackRouter()));
    });
    searchboxHandler = installMock(SearchboxPageHandlerRemote, mock => {
      ComposeboxProxyImpl.getInstance().searchboxHandler = mock;
      SearchboxBrowserProxy.getInstance().handler = mock;
    });
    searchboxHandler.setPromiseResolveFor('getRecentTabs', {tabs: []});
    searchboxHandler.setPromiseResolveFor('getInputState', {
      state: {
        allowedModels: [],
        allowedTools: [],
        allowedInputTypes: [],
        activeModel: 0,
        activeTool: 0,
        disabledModels: [],
        disabledTools: [],
        disabledInputTypes: [],
      },
    });
    searchboxHandler.setResultFor(
        'getPageClassification',
        Promise.resolve({metricSource: 'NTP_REALBOX'}));
    // TODO(crbug.com/570702014): Smart Tab Sharing is desktop-only.
    // <if expr="not is_android">
    searchboxHandler.setResultFor(
        'getSmartTabSharingActive', Promise.resolve({active: false}));
    searchboxHandler.setResultFor(
        'resetSmartTabSharing', Promise.resolve({active: false}));
    // </if>
    app = document.createElement('ntp-app');
    document.body.appendChild(app);
    await microtasksFinished();
    const buttons = app.shadowRoot.querySelector<CustomizeButtonsElement>(
        '#customizeButtons');
    assertTrue(!!buttons);
    customizeButtons = buttons;
  });

  teardown(() => {
    document.documentElement.style.height = '';
    document.body.style.height = '';
    document.body.style.margin = '';
  });

  async function recreateApp() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    app = document.createElement('ntp-app');
    document.body.appendChild(app);
    await microtasksFinished();
  }

  function getCustomizeButton(): CrButtonElement {
    return $$(customizeButtons, '#customizeButton')!;
  }

  function getWallpaperSearchButton(): CrButtonElement {
    return $$(customizeButtons, '#wallpaperSearchButton')!;
  }

  function getComposeButton(): HTMLElement|null {
    const searchboxContainer = app.shadowRoot.querySelector('ntp-searchbox');
    assertTrue(!!searchboxContainer);
    return searchboxContainer.shadowRoot.querySelector<HTMLElement>(
        '#composeButton');
  }

  function getScrim(): HTMLElement|null {
    return app.shadowRoot.querySelector<HTMLElement>('#scrim');
  }

  suite('BrowserPromos', () => {
    let browserPromoTypeResolver: PromiseResolver<{type: BrowserPromoType}>;

    async function createAppWithPromos(
        {enabled = true, modulesEnabled = false}:
            {enabled?: boolean, modulesEnabled?: boolean} = {}) {
      loadTimeData.overrideValues(
          {browserPromosEnabled: enabled, modulesEnabled});
      ntpPromoHandler.reset();
      browserPromoTypeResolver = new PromiseResolver();
      ntpPromoHandler.browserPromoTypeResponse =
          browserPromoTypeResolver.promise;
      metrics = fakeMetricsPrivate();
      await recreateApp();
    }

    async function respondWithPromoType(type: BrowserPromoType) {
      browserPromoTypeResolver.resolve({type});
      await microtasksFinished();
    }

    async function loadModules() {
      const modules = $$(app, 'ntp-modules');
      assertTrue(!!modules);
      modules.dispatchEvent(new CustomEvent('modules-loaded', {detail: 0}));
      await microtasksFinished();
    }

    function hasIndividualPromos(): boolean {
      return !!app.shadowRoot.querySelector('individual-promos');
    }

    test('shows promos once the handler returns simple', async () => {
      await createAppWithPromos();
      assertEquals(1, ntpPromoHandler.getCallCount('getBrowserPromoType'));
      assertFalse(hasIndividualPromos());
      assertEquals(0, metrics.count(SHOW_RESULT_METRIC));

      await respondWithPromoType(BrowserPromoType.kSimple);

      assertTrue(hasIndividualPromos());
      assertEquals(1, metrics.count(SHOW_RESULT_METRIC));
      assertEquals(
          1, metrics.count(SHOW_RESULT_METRIC, ShowNtpPromosResult.kShown));
    });

    test('records no promos when the handler returns empty', async () => {
      await createAppWithPromos();
      await respondWithPromoType(BrowserPromoType.kEmpty);

      assertFalse(hasIndividualPromos());
      assertEquals(1, metrics.count(SHOW_RESULT_METRIC));
      assertEquals(
          1,
          metrics.count(
              SHOW_RESULT_METRIC, ShowNtpPromosResult.kNotShownNoPromos));
    });

    test('records policy when the handler returns disabled', async () => {
      await createAppWithPromos();
      await respondWithPromoType(BrowserPromoType.kDisabled);

      assertFalse(hasIndividualPromos());
      assertEquals(1, metrics.count(SHOW_RESULT_METRIC));
      assertEquals(
          1,
          metrics.count(
              SHOW_RESULT_METRIC, ShowNtpPromosResult.kNotShownDueToPolicy));
    });

    test('does not ask the handler when promos are disabled', async () => {
      await createAppWithPromos({enabled: false});

      assertEquals(0, ntpPromoHandler.getCallCount('getBrowserPromoType'));
      assertFalse(hasIndividualPromos());
      assertEquals(1, metrics.count(SHOW_RESULT_METRIC));
      assertEquals(
          1,
          metrics.count(
              SHOW_RESULT_METRIC, ShowNtpPromosResult.kNotShownDueToPolicy));
    });

    test('waits for modules when the handler responds first', async () => {
      await createAppWithPromos({modulesEnabled: true});
      await respondWithPromoType(BrowserPromoType.kSimple);
      assertFalse(hasIndividualPromos());
      assertEquals(0, metrics.count(SHOW_RESULT_METRIC));

      await loadModules();

      assertTrue(hasIndividualPromos());
      assertEquals(1, metrics.count(SHOW_RESULT_METRIC));
      assertEquals(
          1, metrics.count(SHOW_RESULT_METRIC, ShowNtpPromosResult.kShown));
    });

    test('waits for the handler when modules load first', async () => {
      await createAppWithPromos({modulesEnabled: true});
      await loadModules();
      assertFalse(hasIndividualPromos());
      assertEquals(0, metrics.count(SHOW_RESULT_METRIC));

      await respondWithPromoType(BrowserPromoType.kSimple);

      assertTrue(hasIndividualPromos());
      assertEquals(1, metrics.count(SHOW_RESULT_METRIC));
      assertEquals(
          1, metrics.count(SHOW_RESULT_METRIC, ShowNtpPromosResult.kShown));
    });
  });

  suite('Misc', () => {
    suiteSetup(() => {
      loadTimeData.overrideValues({
        voiceSearchCoherenceAnySearchboxExperimentEnabled: false,
        voiceSearchCoherenceSearchboxWithLiveTranscriptionEnabled: false,
      });
    });

    test('logs height', () => {
      // Assert.
      assertEquals(1, metrics.count('NewTabPage.Height'));
      assertEquals(
          1,
          metrics.count('NewTabPage.Height', Math.floor(window.innerHeight)));
    });

    test('logs width', () => {
      // Assert.
      assertEquals(1, metrics.count('NewTabPage.Width'));
      assertEquals(
          1, metrics.count('NewTabPage.Width', Math.floor(window.innerWidth)));
    });

    test('open voice search event opens voice search overlay', async () => {
      // Act.
      $$(app, '#searchbox')!.dispatchEvent(new Event('open-voice-search'));
      await microtasksFinished();

      // Assert.
      assertTrue(!!app.shadowRoot.querySelector('ntp-voice-search-overlay'));
      assertEquals(1, metrics.count(VOICE_ACTIONS_METRIC));
      assertEquals(
          1, metrics.count(VOICE_ACTIONS_METRIC, VoiceAction.ACTIVATE));
    });

    test(
        'voice search overlay waits for the lazy loaded code to load',
        async () => {
          const lazyRenderResolver = new PromiseResolver<void>();
          windowProxy.setResultFor(
              'waitForLazyRender', lazyRenderResolver.promise);
          const lazyLoadResolver = new PromiseResolver<void>();
          windowProxy.resetResolver('ensureLazyLoaded');
          windowProxy.setResultFor(
              'ensureLazyLoaded', lazyLoadResolver.promise);
          await recreateApp();

          // Act.
          $$(app, '#searchbox')!.dispatchEvent(new Event('open-voice-search'));
          await microtasksFinished();

          // Assert.
          assertEquals(1, windowProxy.getCallCount('ensureLazyLoaded'));
          assertFalse(
              !!app.shadowRoot.querySelector('ntp-voice-search-overlay'));

          // Act.
          lazyLoadResolver.resolve();
          await microtasksFinished();

          // Assert.
          assertTrue(
              !!app.shadowRoot.querySelector('ntp-voice-search-overlay'));
        });

    test('voice search keyboard shortcut', async () => {
      // Test correct shortcut opens voice search.
      // Act.
      window.dispatchEvent(new KeyboardEvent('keydown', {
        ctrlKey: true,
        shiftKey: true,
        code: 'Period',
      }));
      await microtasksFinished();

      // Assert.
      assertTrue(!!app.shadowRoot.querySelector('ntp-voice-search-overlay'));
      assertEquals(1, metrics.count(VOICE_ACTIONS_METRIC));
      assertEquals(
          1,
          metrics.count(VOICE_ACTIONS_METRIC, VoiceAction.ACTIVATE_KEYBOARD));

      // Test other shortcut doesn't close voice search.
      // Act
      window.dispatchEvent(new KeyboardEvent('keydown', {
        ctrlKey: true,
        shiftKey: true,
        code: 'Enter',
      }));
      await microtasksFinished();

      // Assert.
      assertTrue(!!app.shadowRoot.querySelector('ntp-voice-search-overlay'));
    });

    if (isMac) {
      test('keyboard shortcut opens voice search overlay on mac', async () => {
        // Act.
        window.dispatchEvent(new KeyboardEvent('keydown', {
          metaKey: true,
          shiftKey: true,
          code: 'Period',
        }));
        await microtasksFinished();

        // Assert.
        assertTrue(!!app.shadowRoot.querySelector('ntp-voice-search-overlay'));
      });
    }

    test('help bubble can correctly find anchor elements', () => {
      assertTrue(app.canShowHelpBubble(CUSTOMIZE_CHROME_BUTTON_ELEMENT_ID));
    });

    test('Webstore toast works correctly', async () => {
      const webstoreToast = $$<CrToastElement>(app, '#webstoreToast')!;
      assertTrue(webstoreToast.hidden);

      // Try to show webstore toast without opening side panel.
      callbackRouterRemote.showWebstoreToast();
      await callbackRouterRemote.$.flushForTesting();

      // The webstore toast should still be hidden.
      assertTrue(webstoreToast.hidden);
      assertFalse(webstoreToast.open);

      // Open the side panel.
      customizeButtonsCallbackRouterRemote
          .setCustomizeChromeSidePanelVisibility(true);
      await customizeButtonsCallbackRouterRemote.$.flushForTesting();

      // Try to show webstore toast again.
      callbackRouterRemote.showWebstoreToast();
      await callbackRouterRemote.$.flushForTesting();

      // The webstore toast should be open.
      assertFalse(webstoreToast.hidden);
      assertTrue(webstoreToast.open);
      assertTrue(!!webstoreToast.firstChild!.textContent);
    });
  });

  // TODO(crbug.com/571327206): Disabled on Android, where the OneGoogleBar is
  // disabled.
  suite('OgbThemingRemoveScrim', () => {
    test('Ogb updates on ntp load', async () => {
      // Act.

      // Create a dark mode theme with a custom background.
      const theme = createTheme({isDark: true});
      theme.backgroundImage = createBackgroundImage('https://foo.com');
      callbackRouterRemote.setTheme(theme);
      await callbackRouterRemote.$.flushForTesting();

      // Notify the NTP that the ogb has loaded.
      window.dispatchEvent(new MessageEvent('message', {
        data: {
          frameType: 'one-google-bar',
          messageType: 'loaded',
        },
        source: window,
        origin: 'chrome-untrusted://new-tab-page',
      }));
      await microtasksFinished();

      // Assert.

      // Dark mode themes with background images and removeScrim set should
      // apply background protection to the ogb.
      assertEquals(1, windowProxy.getCallCount('postMessage'));
      const [_, {type, applyLightTheme}] =
          windowProxy.getArgs('postMessage')[0];
      assertEquals('updateAppearance', type);
      assertEquals(true, applyLightTheme);
      assertNotStyle($$(app, '#oneGoogleBarScrim')!, 'display', 'none');
    });
  });

  // TODO(crbug.com/571327206): Disabled on Android, where the OneGoogleBar is
  // disabled.
  suite('OgbScrim', () => {
    test('scroll bounce', async () => {
      // Arrange.

      // Set theme that triggers the scrim.
      const theme = createTheme({isDark: true});
      theme.backgroundImage = createBackgroundImage('https://foo.com');
      callbackRouterRemote.setTheme(theme);
      await callbackRouterRemote.$.flushForTesting();

      // Make sure #rhsContent, the scroll container, is scrollable.
      const rhsContent = $$<HTMLElement>(app, '#rhsContent')!;
      const spacer = document.createElement('div');
      spacer.style.width = '100%';
      spacer.style.height = '10000px';
      spacer.style.flexShrink = '0';
      rhsContent.append(spacer);

      // Simulates a vertical scroll.
      const scrollY = async (y: number) => {
        rhsContent.scrollTop = y;
        // Setting `scrollTop` dispatches the scroll event asynchronously.
        rhsContent.dispatchEvent(new Event('scroll'));
        await microtasksFinished();
      };

      // Act (no bounce).
      await scrollY(0);

      // Assert (no bounce).
      assertStyle($$(app, '#oneGoogleBarScrim')!, 'position', 'fixed');

      // Act (scroll).
      await scrollY(10);

      // Assert (scroll).
      assertStyle($$(app, '#oneGoogleBarScrim')!, 'position', 'absolute');
    });
  });

  suite('Theming', () => {
    test('setting theme updates ntp', async () => {
      // Arrange.
      app.style.setProperty(
          '--color-new-tab-page-background', 'rgb(255, 0, 0)');

      // Act.
      callbackRouterRemote.setTheme(createTheme());
      await callbackRouterRemote.$.flushForTesting();
      await microtasksFinished();

      // Assert.
      assertEquals(1, backgroundManager.getCallCount('setBackgroundColor'));
      assertEquals(
          0xffff0000 /* red */,
          (await backgroundManager.whenCalled('setBackgroundColor')).value);
      assertStyle(
          $$(app, '#rhsContent')!, 'background-color', 'rgb(255, 0, 0)');
      assertStyle(
          $$(app, '#backgroundImageContainer')!, 'visibility', 'hidden');
      assertStyle(
          $$(app, '#content')!, '--color-new-tab-page-attribution-foreground',
          'rgba(0, 0, 255, 1.00)');
      assertEquals(1, backgroundManager.getCallCount('setShowBackgroundImage'));
      assertFalse(await backgroundManager.whenCalled('setShowBackgroundImage'));
      assertStyle($$(app, '#backgroundImageAttribution')!, 'display', 'none');
      assertStyle($$(app, '#backgroundImageAttribution2')!, 'display', 'none');
      assertFalse(app.$.logo.singleColored);
      assertTrue(!!app.$.logo.theme);
      assertFalse(app.$.logo.theme?.isDark);
      assertEquals(0xffff0000, app.$.logo.theme?.backgroundColor?.value);
    });

    test('setting 3p theme shows attribution', async () => {
      // Arrange.
      const theme = createTheme();
      theme.backgroundImage = createBackgroundImage('https://foo.com');
      theme.backgroundImage.attributionUrl = 'chrome://theme/foo';

      // Act.
      callbackRouterRemote.setTheme(theme);
      await callbackRouterRemote.$.flushForTesting();
      await microtasksFinished();

      assertNotStyle($$(app, '#themeAttribution')!, 'display', 'none');
      assertEquals(
          'chrome://theme/foo',
          $$<HTMLImageElement>(app, '#themeAttribution img')!.src);
    });

    test('setting background image shows image', async () => {
      // Arrange.
      app.style.setProperty(
          '--color-new-tab-page-background', 'rgb(255, 0, 0)');
      const theme = createTheme();
      theme.backgroundImage = createBackgroundImage('https://img.png');

      // Act.
      backgroundManager.resetResolver('setShowBackgroundImage');
      callbackRouterRemote.setTheme(theme);
      await callbackRouterRemote.$.flushForTesting();
      await microtasksFinished();

      // Assert.
      assertEquals(1, backgroundManager.getCallCount('setShowBackgroundImage'));
      assertTrue(await backgroundManager.whenCalled('setShowBackgroundImage'));
      assertStyle(
          $$(app, '#rhsContent')!, 'background-color', 'rgba(0, 0, 0, 0)');
      assertStyle(
          $$(app, '#backgroundImageContainer')!, 'visibility', 'visible');

      // Scrim removal will remove text shadows as background protection is
      // applied to the background element instead.
      assertNotStyle(
          $$(app, '#backgroundImageAttribution')!, 'background-color',
          'rgba(0, 0, 0, 0)');
      assertStyle(
          $$(app, '#backgroundImageAttribution')!, 'text-shadow', 'none');

      assertEquals(1, backgroundManager.getCallCount('setBackgroundImage'));
      assertEquals(
          'https://img.png',
          (await backgroundManager.whenCalled('setBackgroundImage')).url);
      assertTrue(!!app.$.logo.theme?.backgroundColor);
    });

    test('setting attributions shows attributions', async function() {
      // Arrange.
      const theme = createTheme();
      theme.backgroundImageAttribution1 = 'foo';
      theme.backgroundImageAttribution2 = 'bar';
      theme.backgroundImageAttributionUrl = 'https://info.com';

      // Act.
      callbackRouterRemote.setTheme(theme);
      await callbackRouterRemote.$.flushForTesting();

      // Assert.
      assertNotStyle(
          $$(app, '#backgroundImageAttribution')!, 'display', 'none');
      assertNotStyle(
          $$(app, '#backgroundImageAttribution2')!, 'display', 'none');
      assertEquals(
          'https://info.com',
          $$(app, '#backgroundImageAttribution')!.getAttribute('href'));
      assertEquals(
          'foo', $$(app, '#backgroundImageAttribution1')!.textContent.trim());
      assertEquals(
          'bar', $$(app, '#backgroundImageAttribution2')!.textContent.trim());
    });

    test('setting logo color colors logo', async function() {
      // Arrange.
      const theme = createTheme();
      theme.logoColor = {value: 0xffff0000};

      // Act.
      callbackRouterRemote.setTheme(theme);
      await callbackRouterRemote.$.flushForTesting();

      // Assert.
      assertTrue(app.$.logo.singleColored);
      assertStyle(app.$.logo, '--ntp-logo-color', 'rgba(255, 0, 0, 1.00)');
    });

    test('theme updates add shortcut color', async () => {
      const theme = createTheme();
      theme.mostVisited.useWhiteTileIcon = true;
      callbackRouterRemote.setTheme(theme);
      const mostVisited = $$(app, '#mostVisited');
      assertTrue(!!mostVisited);
      assertFalse(mostVisited.hasAttribute('use-white-tile-icon_'));
      await callbackRouterRemote.$.flushForTesting();
      assertTrue(mostVisited.hasAttribute('use-white-tile-icon_'));
    });

    test('theme updates is dark', async () => {
      const theme = createTheme();
      theme.mostVisited.isDark = true;
      callbackRouterRemote.setTheme(theme);
      const mostVisited = $$(app, '#mostVisited');
      assertTrue(!!mostVisited);
      assertFalse(mostVisited.hasAttribute('is-dark_'));
      await callbackRouterRemote.$.flushForTesting();
      assertTrue(mostVisited.hasAttribute('is-dark_'));
    });

    // TODO(crbug.com/571327206): The OneGoogleBar is disabled on Android.
    // <if expr="not is_android">
    [true, false].forEach((isDark) => {
      test(
          `OGB light mode whenever background image
          (ignoring dark mode) isDark: ${isDark}`,
          async () => {
            // Act.

            // Create a theme with a custom background.
            const theme = createTheme({isDark: isDark});
            theme.backgroundImage = createBackgroundImage('https://foo.com');
            callbackRouterRemote.setTheme(theme);
            await callbackRouterRemote.$.flushForTesting();

            // Notify the NTP that the ogb has loaded.
            window.dispatchEvent(new MessageEvent('message', {
              data: {
                frameType: 'one-google-bar',
                messageType: 'loaded',
              },
              source: window,
              origin: 'chrome-untrusted://new-tab-page',
            }));
            await microtasksFinished();

            // Assert.
            assertEquals(1, windowProxy.getCallCount('postMessage'));
            const [_, {type, applyLightTheme}] =
                windowProxy.getArgs('postMessage')[0];
            assertEquals('updateAppearance', type);
            assertEquals(true, applyLightTheme);
          });
    });
    // </if>

    suite('theming metrics', () => {
      test('having no theme produces correct metrics', async () => {
        // Arrange.
        const theme = createTheme();
        theme.isCustomBackground = false;

        // Act.
        callbackRouterRemote.setTheme(theme);
        await callbackRouterRemote.$.flushForTesting();

        // Assert.
        assertEquals(1, metrics.count('NewTabPage.Collections.IdOnLoad'));
        assertEquals(1, metrics.count('NewTabPage.Collections.IdOnLoad', ''));
        assertEquals(1, metrics.count('NewTabPage.BackgroundImageSource'));
        assertEquals(
            1,
            metrics.count(
                'NewTabPage.BackgroundImageSource',
                NtpBackgroundImageSource.kNoImage));
      });

      test('having first party theme produces correct metrics', async () => {
        // Arrange.
        const theme = createTheme();
        theme.backgroundImage = createBackgroundImage('https://foo.com');
        theme.backgroundImage.imageSource =
            NtpBackgroundImageSource.kFirstPartyThemeWithoutDailyRefresh;
        theme.backgroundImageCollectionId = 'foo_collection';

        // Act.
        callbackRouterRemote.setTheme(theme);
        await callbackRouterRemote.$.flushForTesting();

        // Assert.
        assertEquals(1, metrics.count('NewTabPage.Collections.IdOnLoad'));
        assertEquals(
            1,
            metrics.count('NewTabPage.Collections.IdOnLoad', 'foo_collection'));
        assertEquals(1, metrics.count('NewTabPage.BackgroundImageSource'));
        assertEquals(
            1,
            metrics.count(
                'NewTabPage.BackgroundImageSource',
                NtpBackgroundImageSource.kFirstPartyThemeWithoutDailyRefresh));
      });

      test('having third party theme produces correct metrics', async () => {
        // Arrange.
        const theme = createTheme();
        theme.backgroundImage = createBackgroundImage('https://foo.com');
        theme.backgroundImage.imageSource =
            NtpBackgroundImageSource.kThirdPartyTheme;

        // Act.
        callbackRouterRemote.setTheme(theme);
        await callbackRouterRemote.$.flushForTesting();

        // Assert.
        assertEquals(1, metrics.count('NewTabPage.Collections.IdOnLoad'));
        assertEquals(1, metrics.count('NewTabPage.Collections.IdOnLoad', ''));
        assertEquals(1, metrics.count('NewTabPage.BackgroundImageSource'));
        assertEquals(
            1,
            metrics.count(
                'NewTabPage.BackgroundImageSource',
                NtpBackgroundImageSource.kThirdPartyTheme));
      });

      test(
          'having refresh daily enabled produces correct metrics', async () => {
            // Arrange.
            const theme = createTheme();
            theme.backgroundImage = createBackgroundImage('https://foo.com');
            theme.backgroundImage.imageSource =
                NtpBackgroundImageSource.kFirstPartyThemeWithDailyRefresh;
            theme.backgroundImageCollectionId = 'foo_collection';

            // Act.
            callbackRouterRemote.setTheme(theme);
            await callbackRouterRemote.$.flushForTesting();

            // Assert.
            assertEquals(1, metrics.count('NewTabPage.Collections.IdOnLoad'));
            assertEquals(
                1,
                metrics.count(
                    'NewTabPage.Collections.IdOnLoad', 'foo_collection'));
            assertEquals(1, metrics.count('NewTabPage.BackgroundImageSource'));
            assertEquals(
                1,
                metrics.count(
                    'NewTabPage.BackgroundImageSource',
                    NtpBackgroundImageSource.kFirstPartyThemeWithDailyRefresh));
          });

      test('setting uploaded background produces correct metrics', async () => {
        // Arrange.
        const theme = createTheme();
        theme.backgroundImage = createBackgroundImage('https://foo.com');
        theme.backgroundImage.imageSource =
            NtpBackgroundImageSource.kUploadedImage;

        // Act.
        callbackRouterRemote.setTheme(theme);
        await callbackRouterRemote.$.flushForTesting();

        // Assert.
        assertEquals(1, metrics.count('NewTabPage.Collections.IdOnLoad'));
        assertEquals(1, metrics.count('NewTabPage.Collections.IdOnLoad', ''));
        assertEquals(1, metrics.count('NewTabPage.BackgroundImageSource'));
        assertEquals(
            1,
            metrics.count(
                'NewTabPage.BackgroundImageSource',
                NtpBackgroundImageSource.kUploadedImage));
      });

      test(
          'setting wallpaper search background produces correct metrics',
          async () => {
            // Arrange.
            const theme = createTheme();
            theme.backgroundImage = createBackgroundImage('https://foo.com');
            theme.backgroundImage.imageSource =
                NtpBackgroundImageSource.kWallpaperSearch;

            // Act.
            callbackRouterRemote.setTheme(theme);
            await callbackRouterRemote.$.flushForTesting();

            // Assert.
            assertEquals(1, metrics.count('NewTabPage.Collections.IdOnLoad'));
            assertEquals(
                1, metrics.count('NewTabPage.Collections.IdOnLoad', ''));
            assertEquals(1, metrics.count('NewTabPage.BackgroundImageSource'));
            assertEquals(
                1,
                metrics.count(
                    'NewTabPage.BackgroundImageSource',
                    NtpBackgroundImageSource.kWallpaperSearch));
          });

      suite('background image load', () => {
        suiteSetup(() => {
          loadTimeData.overrideValues({backgroundImageUrl: 'https://foo.com'});
        });

        test('background image load time is logged', () => {
          // Assert.
          assertEquals(
              1, metrics.count('NewTabPage.Images.ShownTime.BackgroundImage'));
          assertEquals(
              1,
              metrics.count(
                  'NewTabPage.Images.ShownTime.BackgroundImage',
                  Math.floor(
                      backgroundImageLoadTime -
                      window.performance.timeOrigin)));
        });
      });
    });
  });

  suite('Promo', () => {
    test('can show promo with browser command', async () => {
      const promoBrowserCommandHandler = installMock(
          CommandHandlerRemote,
          mock => browserCommandProxyFactory.setInstance({handler: mock}));
      promoBrowserCommandHandler.setPromiseResolveFor(
          'canExecuteCommand', {canExecute: true});

      const commandId = 123;  // Unsupported command.
      window.dispatchEvent(new MessageEvent('message', {
        data: {
          frameType: 'one-google-bar',
          messageType: 'can-show-promo-with-browser-command',
          commandId,
        },
        source: window,
        origin: 'chrome-untrusted://new-tab-page',
      }));

      // Make sure the command is sent to the browser.
      const expectedCommandId =
          await promoBrowserCommandHandler.whenCalled('canExecuteCommand');
      // Unsupported commands get resolved to the default command before being
      // sent to the browser.
      assertEquals(Command.kUnknownCommand, expectedCommandId);

      // Make sure the promo frame gets notified whether the promo can be shown.
      const [target, data, targetOrigin] =
          await windowProxy.whenCalled('postMessage');
      assertEquals(window, target);
      assertEquals('chrome-untrusted://new-tab-page', targetOrigin);
      const response = data as {messageType: string, [key: number]: boolean};
      assertEquals('can-show-promo-with-browser-command', response.messageType);
      assertTrue(response[commandId]!);
    });

    test('executes promo browser command', async () => {
      const promoBrowserCommandHandler = installMock(
          CommandHandlerRemote,
          mock => browserCommandProxyFactory.setInstance({handler: mock}));
      promoBrowserCommandHandler.setPromiseResolveFor(
          'executeCommand', {commandExecuted: true});

      const commandId = 123;  // Unsupported command.
      const clickInfo = {middleButton: true};
      window.dispatchEvent(new MessageEvent('message', {
        data: {
          frameType: 'one-google-bar',
          messageType: 'execute-browser-command',
          data: {
            commandId,
            clickInfo,
          },
        },
        source: window,
        origin: 'chrome-untrusted://new-tab-page',
      }));

      // Make sure the command and click information are sent to the browser.
      const [expectedCommandId, expectedClickInfo] =
          await promoBrowserCommandHandler.whenCalled('executeCommand');
      // Unsupported commands get resolved to the default command before being
      // sent to the browser.
      assertEquals(Command.kUnknownCommand, expectedCommandId);
      assertEquals(clickInfo, expectedClickInfo);

      // Make sure the promo frame gets notified whether the command was
      // executed.
      const [target, commandExecuted, targetOrigin] =
          await windowProxy.whenCalled('postMessage');
      assertEquals(window, target);
      assertEquals('chrome-untrusted://new-tab-page', targetOrigin);
      assertTrue(commandExecuted as boolean);
    });
  });

  suite('Clicks', () => {
    suiteSetup(() => {
      loadTimeData.overrideValues({
        modulesEnabled: true,
      });
    });

    ([
      ['#rhsContent', NtpElement.BACKGROUND],
      ['ntp-logo', NtpElement.LOGO],
      ['ntp-searchbox', NtpElement.REALBOX],
      ['cr-most-visited', NtpElement.MOST_VISITED],
      ['#modules', NtpElement.MODULE],
    ] as Array<[string, NtpElement]>)
        .forEach(([selector, element]) => {
          test(`clicking '${selector}' records click`, () => {
            // Act.
            $$<HTMLElement>(app, selector)!.click();

            // Assert.
            assertEquals(1, metrics.count('NewTabPage.Click'));
            assertEquals(1, metrics.count('NewTabPage.Click', element));
          });
        });

    test('clicking #customizeButton records click', () => {
      // Act.
      getCustomizeButton().click();

      // Assert.
      assertEquals(1, metrics.count('NewTabPage.Click'));
      assertEquals(
          1, metrics.count('NewTabPage.Click', NtpElement.CUSTOMIZE_BUTTON));
    });

    test('clicking OGB records click', () => {
      // Act.
      window.dispatchEvent(new MessageEvent('message', {
        data: {
          frameType: 'one-google-bar',
          messageType: 'click',
        },
        origin: 'chrome-untrusted://new-tab-page',
      }));

      // Assert.
      assertEquals(1, metrics.count('NewTabPage.Click'));
      assertEquals(
          1, metrics.count('NewTabPage.Click', NtpElement.ONE_GOOGLE_BAR));
    });
  });

  function modulesCommonTests(modulesElementTag: string) {
    test('modules loaded', async () => {
      // Arrange.
      windowProxy.setResultFor('now', 123.0);
      const modules = $$(app, modulesElementTag)!;
      assertTrue(!!modules);

      // Assert.
      assertStyle(modules, 'display', 'none');

      // Act.
      modules.dispatchEvent(new CustomEvent('modules-loaded', {detail: 1}));
      await microtasksFinished();

      // Assert.
      assertNotStyle(modules, 'display', 'none');
      assertEquals(1, metrics.count('NewTabPage.Modules.ShownTime'));
      assertEquals(1, metrics.count('NewTabPage.Modules.ShownTime', 123));
    });
  }

  suite('V2Modules', () => {
    suiteSetup(() => {
      loadTimeData.overrideValues({
        modulesEnabled: true,
      });
    });

    test('container is hidden', () => {
      const modules = $$(app, 'ntp-modules')!;
      assertTrue(!!modules);
      assertStyle(modules, 'display', 'none');
    });

    test('clicking records click', () => {
      // Act.
      $$<HTMLElement>(app, 'ntp-modules')!.click();

      // Assert.
      assertEquals(1, metrics.count('NewTabPage.Click'));
      assertEquals(1, metrics.count('NewTabPage.Click', NtpElement.MODULE));
    });

    modulesCommonTests('ntp-modules');
  });

  suite('CustomizeChromeSidePanel', () => {
    test('clicking customize button opens side panel', () => {
      // Act.
      getCustomizeButton().click();

      // Assert.
      assertDeepEquals(
          [
            true,
            CustomizeChromeSection.kUnspecified,
            SidePanelOpenTrigger.kNewTabPage,
          ],
          customizeButtonsHandler.getArgs(
              'setCustomizeChromeSidePanelVisible')[0]);
      assertEquals(
          1,
          metrics.count(
              'NewTabPage.CustomizeChromeOpened',
              NtpCustomizeChromeEntryPoint.CUSTOMIZE_BUTTON));
      assertEquals(
          1,
          customizeButtonsHandler.getCallCount(
              'incrementCustomizeChromeButtonOpenCount'));
    });

    test('clicking customize button hides side panel', async () => {
      // Act.
      customizeButtonsCallbackRouterRemote
          .setCustomizeChromeSidePanelVisibility(true);
      assertEquals(
          0,
          metrics.count(
              'NewTabPage.CustomizeChromeOpened',
              NtpCustomizeChromeEntryPoint.CUSTOMIZE_BUTTON));
      await customizeButtonsCallbackRouterRemote.$.flushForTesting();
      getCustomizeButton().click();

      // Assert.
      assertDeepEquals(
          [
            false,
            CustomizeChromeSection.kUnspecified,
            SidePanelOpenTrigger.kNewTabPage,
          ],
          customizeButtonsHandler.getArgs(
              'setCustomizeChromeSidePanelVisible')[0]);
      assertEquals(
          0,
          metrics.count(
              'NewTabPage.CustomizeChromeOpened',
              NtpCustomizeChromeEntryPoint.CUSTOMIZE_BUTTON));
      assertEquals(
          0,
          customizeButtonsHandler.getCallCount(
              'incrementCustomizeChromeButtonOpenCount'));
    });

    test('clicking customize button is accessible', async () => {
      customizeButtonsCallbackRouterRemote
          .setCustomizeChromeSidePanelVisibility(true);
      await customizeButtonsCallbackRouterRemote.$.flushForTesting();
      assertEquals('true', getCustomizeButton().getAttribute('aria-pressed'));
      customizeButtonsCallbackRouterRemote
          .setCustomizeChromeSidePanelVisibility(false);
      await customizeButtonsCallbackRouterRemote.$.flushForTesting();
      assertEquals('false', getCustomizeButton().getAttribute('aria-pressed'));
    });

    suite('modules', () => {
      suiteSetup(() => {
        loadTimeData.overrideValues({
          modulesEnabled: true,
        });
      });

      test('modules can open side panel', () => {
        // Act.
        $$(app, '#modules')!.dispatchEvent(new Event('customize-module'));

        // Assert.
        assertDeepEquals(
            [
              true,
              CustomizeChromeSection.kModules,
              SidePanelOpenTrigger.kNewTabPage,
            ],
            customizeButtonsHandler.getArgs(
                'setCustomizeChromeSidePanelVisible')[0]);
        assertEquals(
            1,
            metrics.count(
                'NewTabPage.CustomizeChromeOpened',
                NtpCustomizeChromeEntryPoint.MODULE));
      });
    });

    suite('customize URL', () => {
      suiteSetup(() => {
        // We inject the URL param in this suite setup so that the URL is
        // updated before the app element gets created.
        url.searchParams.append('customize', CustomizeDialogPage.THEMES);
      });

      test('URL opens side panel', () => {
        // Assert.
        assertDeepEquals(
            [
              true,
              CustomizeChromeSection.kAppearance,
              SidePanelOpenTrigger.kNewTabPage,
            ],
            customizeButtonsHandler.getArgs(
                'setCustomizeChromeSidePanelVisible')[0]);
        assertEquals(
            1,
            metrics.count(
                'NewTabPage.CustomizeChromeOpened',
                NtpCustomizeChromeEntryPoint.URL));
      });
    });
  });

  suite('LensUploadDialog', () => {
    suiteSetup(() => {
      loadTimeData.overrideValues({
        searchboxLensSearch: true,
        ntpRealboxNextEnabled: true,
      });
    });

    test('lens upload dialog closed on start', () => {
      // Assert.
      assertFalse(!!app.shadowRoot.querySelector('ntp-lens-upload-dialog'));
    });

    test('realbox is not visible when Lens upload dialog is open', async () => {
      // Arrange.
      callbackRouterRemote.setTheme(createTheme());
      await callbackRouterRemote.$.flushForTesting();

      // Act.
      $$(app, '#searchbox')!.dispatchEvent(new Event('open-lens-search'));
      await microtasksFinished();

      // Assert.
      const dialog = app.shadowRoot.querySelector('ntp-lens-upload-dialog');
      assertTrue(!!dialog);
      assertStyle($$(app, '#searchbox')!, 'visibility', 'hidden');
      assertTrue($$(app, '#searchbox')!.hasAttribute('inert'));

      // Act.
      dialog.closeDialog();
      await microtasksFinished();

      // Assert.
      assertStyle($$(app, '#searchbox')!, 'visibility', 'visible');
      assertFalse($$(app, '#searchbox')!.hasAttribute('inert'));
    });

    test('scrim is visible when Lens upload dialog is open', async () => {
      // Arrange.
      callbackRouterRemote.setTheme(createTheme());
      await callbackRouterRemote.$.flushForTesting();

      // Act.
      $$(app, '#searchbox')!.dispatchEvent(new Event('open-lens-search'));
      await microtasksFinished();

      // Assert.
      const dialog = app.shadowRoot.querySelector('ntp-lens-upload-dialog');
      assertTrue(!!dialog);
      const scrim = getScrim();
      assertTrue(!!scrim);
      assertFalse(scrim.hidden);

      // Act.
      scrim.click();
      await microtasksFinished();

      // Assert.
      assertTrue(scrim.hidden);
      assertFalse(!!app.shadowRoot.querySelector('ntp-lens-upload-dialog'));
    });

    test('lens upload dialog waits for lazy loaded code to load', async () => {
      // Arrange.
      const ensureLazyLoadedResolver = new PromiseResolver<void>();
      windowProxy.resetResolver('ensureLazyLoaded');
      windowProxy.setResultFor(
          'ensureLazyLoaded', ensureLazyLoadedResolver.promise);
      callbackRouterRemote.setTheme(createTheme());
      await callbackRouterRemote.$.flushForTesting();

      // Act.
      $$(app, '#searchbox')!.dispatchEvent(new Event('open-lens-search'));
      await microtasksFinished();

      // Assert: dialog is not stamped until ensureLazyLoaded resolves.
      assertEquals(1, windowProxy.getCallCount('ensureLazyLoaded'));
      assertFalse(!!app.shadowRoot.querySelector('ntp-lens-upload-dialog'));

      // Act: resolve lazy load.
      ensureLazyLoadedResolver.resolve();
      await microtasksFinished();

      // Assert.
      assertTrue(!!app.shadowRoot.querySelector('ntp-lens-upload-dialog'));
    });
  });

  suite('ComposeEntryPoint', () => {
    const DEFAULT_COMPOSE_CLICK_EVENT_OPTIONS = {
      detail: {
        button: 0,
        ctrlKey: false,
        metaKey: false,
        shiftKey: false,
      },
      bubbles: true,
      composed: true,
    };
    suite('compose feature disabled', () => {
      suiteSetup(() => {
        loadTimeData.overrideValues({
          searchboxShowComposeEntrypoint: false,
          searchboxShowComposebox: false,
        });
      });

      test('compose entrypoint not shown', () => {
        // Assert entrypoint is not shown.
        assertFalse(!!getComposeButton());

        // Assert shown histogram not logged.
        assertEquals(0, metrics.count('NewTabPage.ComposeEntrypoint.Shown'));
        // Assert compose button shown count is not incremented.
        assertEquals(
            0, handler.getCallCount('incrementComposeButtonShownCount'));
      });
    });

    suite('compose features enabled', () => {
      suiteSetup(() => {
        loadTimeData.overrideValues({
          searchboxShowComposeEntrypoint: true,
          searchboxShowComposebox: true,
        });
        // Needed so `.click()` calls don't navigate.
        window.open = () => null;
      });

      test('compose entrypoint shows', () => {
        // Assert shown histogram logged.
        assertEquals(1, metrics.count('NewTabPage.ComposeEntrypoint.Shown'));
        // Assert entrypoint is shown.
        assertTrue(!!getComposeButton());
      });

      test('compose entrypoint emits histograms when clicked', () => {
        // Assert compose button is present.
        const composeButton = getComposeButton();
        assertTrue(!!composeButton);

        // Dispatch the 'compose-click' event directly, which ntp-searchbox
        // listens for. This simulates the `ntp-searchbox-compose-button`
        // child `cr-button` being clicked and its `onClick_` function being
        // called.
        composeButton.dispatchEvent(new CustomEvent(
            'compose-click', DEFAULT_COMPOSE_CLICK_EVENT_OPTIONS));

        // Metric should be recorded without user text present.
        assertEquals(
            1,
            metrics.count(
                'NewTabPage.ComposeEntrypoint.Click.UserTextPresent'));
        assertEquals(
            1,
            metrics.count(
                'NewTabPage.ComposeEntrypoint.Click.UserTextPresent', false));
      });
      test(
          'compose entrypoint emits histograms when clicked with text present',
          () => {
            // Assert compose button is present.
            const searchboxContainer =
                app.shadowRoot.querySelector('ntp-searchbox');
            const composeButton = getComposeButton();
            assertTrue(!!composeButton);

            searchboxContainer!.$.input.inputElement.value = 'hello';
            searchboxContainer!.$.input.inputElement.dispatchEvent(
                new InputEvent('input'));

            // Dispatch the 'compose-click' event directly, which ntp-searchbox
            // listens for. This simulates the `ntp-searchbox-compose-button`
            // child `cr-button` being clicked and its `onClick_` function being
            // called.
            composeButton.dispatchEvent(new CustomEvent(
                'compose-click', DEFAULT_COMPOSE_CLICK_EVENT_OPTIONS));

            // Metric should be recorded with user text present.
            assertEquals(
                1,
                metrics.count(
                    'NewTabPage.ComposeEntrypoint.Click.UserTextPresent'));
            assertEquals(
                1,
                metrics.count(
                    'NewTabPage.ComposeEntrypoint.Click.UserTextPresent',
                    true));
          });

      test('compose entrypoint calls submitQuery', () => {
        const searchboxContainer =
            app.shadowRoot.querySelector('ntp-searchbox');
        const composeButton = getComposeButton();
        assertTrue(!!composeButton);

        searchboxContainer!.$.input.inputElement.value = 'hello';

        // Act.
        composeButton.dispatchEvent(new CustomEvent(
            'compose-click', DEFAULT_COMPOSE_CLICK_EVENT_OPTIONS));

        // Assert.
        assertEquals(1, searchboxHandler.getCallCount('notifySessionStarted'));
        assertEquals(1, searchboxHandler.getCallCount('submitQuery'));
        const args = searchboxHandler.getArgs('submitQuery')[0];
        assertEquals('hello', args[0]);  // query
      });
    });

    suite('compose entrypoint enabled - composebox disabled', () => {
      suiteSetup(() => {
        loadTimeData.overrideValues({
          searchboxShowComposeEntrypoint: true,
          searchboxShowComposebox: false,
        });
        // Needed so `.click()` calls don't navigate.
        window.open = () => null;
      });

      test('compose entrypoint emits histograms when shown', () => {
        // Assert shown histogram logged.
        assertEquals(1, metrics.count('NewTabPage.ComposeEntrypoint.Shown'));

        // Assert button is present.
        assertTrue(!!getComposeButton());

        // Assert increment compose button shown count is called on load.
        assertEquals(
            1, handler.getCallCount('incrementComposeButtonShownCount'));
      });
      test('compose entrypoint emits histograms when clicked', () => {
        // Assert compose button is present.
        const composeButton = getComposeButton();
        assertTrue(!!composeButton);

        // Dispatch the 'compose-click' event directly, which ntp-searchbox
        // listens for. This simulates the `cr-searchbox-compose-button`
        // child `cr-button` being clicked and its `onClick_` function being
        // called.
        composeButton.dispatchEvent(new CustomEvent(
            'compose-click', DEFAULT_COMPOSE_CLICK_EVENT_OPTIONS));

        // Metric should be recorded without user text present.
        assertEquals(
            1,
            metrics.count(
                'NewTabPage.ComposeEntrypoint.Click.UserTextPresent'));
        assertEquals(
            1,
            metrics.count(
                'NewTabPage.ComposeEntrypoint.Click.UserTextPresent', false));
      });
      test(
          'compose entrypoint emits histograms when clicked with text present',
          () => {
            // Assert compose button is present.
            const searchboxContainer =
                app.shadowRoot.querySelector('ntp-searchbox');
            const composeButton = getComposeButton();
            assertTrue(!!composeButton);

            searchboxContainer!.$.input.inputElement.value = 'hello';
            searchboxContainer!.$.input.inputElement.dispatchEvent(
                new InputEvent('input'));

            // Dispatch the 'compose-click' event directly, which cr-searchbox
            // listens for. This simulates the `cr-searchbox-compose-button`
            // child `cr-button` being clicked and its `onClick_` function being
            // called.
            composeButton.dispatchEvent(new CustomEvent(
                'compose-click', DEFAULT_COMPOSE_CLICK_EVENT_OPTIONS));

            // Metric should be recorded with user text present.
            assertEquals(
                1,
                metrics.count(
                    'NewTabPage.ComposeEntrypoint.Click.UserTextPresent'));
            assertEquals(
                1,
                metrics.count(
                    'NewTabPage.ComposeEntrypoint.Click.UserTextPresent',
                    true));
          });
    });
  });

  suite('Composebox', () => {
    const DEFAULT_COMPOSE_CLICK_EVENT_OPTIONS = {
      detail: {
        button: 0,
        ctrlKey: false,
        metaKey: false,
        shiftKey: false,
      },
      bubbles: true,
      composed: true,
    };

    suiteSetup(() => {
      loadTimeData.overrideValues({
        searchboxShowComposeEntrypoint: true,
        searchboxShowComposebox: true,
        voiceSearchCoherenceAnySearchboxExperimentEnabled: false,
        voiceSearchCoherenceSearchboxWithLiveTranscriptionEnabled: false,
      });
      // Needed so `.click()` calls don't navigate.
      window.open = () => null;
    });

    test('toggle composebox visibility', async () => {
      // Arrange.
      callbackRouterRemote.setTheme(createTheme());
      await callbackRouterRemote.$.flushForTesting();

      // Act.
      ($$(app, '#searchbox')!.dispatchEvent(new CustomEvent('open-composebox', {
        detail: {text: '', files: []},
      })));
      await microtasksFinished();

      // Assert.
      const composebox =
          app.shadowRoot.querySelector<NtpComposeboxElement>('#composebox');
      assertTrue(!!composebox);
      const dialog = app.shadowRoot.querySelector('#composeboxDialog');
      assertTrue(!!dialog);
      assertStyle($$(app, '#searchbox')!, 'visibility', 'hidden');
      assertTrue($$(app, '#searchbox')!.hasAttribute('inert'));

      // Act: Request open again with a new state.
      ($$(app, '#searchbox')!.dispatchEvent(new CustomEvent('open-composebox', {
        detail: {text: 'latest', files: []},
      })));
      await microtasksFinished();

      // Assert: The same composebox stays open and the parent passed the latest
      // requested state to it.
      assertEquals(
          composebox,
          app.shadowRoot.querySelector<NtpComposeboxElement>('#composebox'));
      assertEquals(dialog, app.shadowRoot.querySelector('#composeboxDialog'));
      const state = composebox.state;
      assertTrue(!!state);
      assertEquals('latest', state.text);
    });

    test(
        're-rendering app does not overwrite internal composebox state changes',
        async () => {
          // Arrange: Open composebox with initial tool mode.
          $$(app, '#searchbox')!.dispatchEvent(
              new CustomEvent('open-composebox', {
                detail: {
                  text: '',
                  files: [],
                  mode: ToolMode.kImageGen,
                  model: ModelMode.kUnspecified,
                  smartTabSharingActive: false,
                },
              }));
          await microtasksFinished();

          const composebox =
              app.shadowRoot.querySelector<NtpComposeboxElement>('#composebox');
          assertTrue(!!composebox);
          assertEquals(ToolMode.kImageGen, composebox.state?.mode);

          // Simulate composebox updating its own state (e.g. via
          // handleFuseboxAction when selecting an image suggestion).
          const action = createFuseboxAction({
            queryActionOverride: QueryActionOverride.kPaste,
            preselectedTool: ToolMode.kImageGen,
            searchboxOverride: SearchboxOverride.kComposebox,
          });
          await composebox.handleFuseboxAction({
            suggestion: 'Create an image of a birthday party invitation',
            files: [],
            fuseboxAction: action,
          });
          await microtasksFinished();
          assertEquals(
              'Create an image of a birthday party invitation',
              composebox.state?.text);

          searchboxHandler.resetResolver('setActiveToolMode');

          // Act: Trigger an `<ntp-app>` re-render via searchboxContainer
          // focusout/focusin (such as when the tool chip is removed).
          const searchboxContainer = $$(app, '#searchboxContainer')!;
          searchboxContainer.dispatchEvent(new FocusEvent('focusout'));
          searchboxContainer.dispatchEvent(new FocusEvent('focusin'));
          await microtasksFinished();

          // Assert: `<ntp-app>` re-render does not overwrite `composebox.state`
          // with the initial state from `open-composebox` or re-apply tool
          // mode.
          assertEquals(
              'Create an image of a birthday party invitation',
              composebox.state?.text);
          assertEquals(0, searchboxHandler.getCallCount('setActiveToolMode'));
        });

    test('composebox waits for the lazy loaded code to load', async () => {
      // Arrange: Simulate lazy_load.js not having finished loading yet when
      // the user opens the composebox before waitForLazyRender resolves.
      const lazyRenderResolver = new PromiseResolver<void>();
      windowProxy.setResultFor('waitForLazyRender', lazyRenderResolver.promise);
      windowProxy.resetResolver('ensureLazyLoaded');
      const lazyLoadResolver = new PromiseResolver<void>();
      windowProxy.setResultFor('ensureLazyLoaded', lazyLoadResolver.promise);
      await recreateApp();

      // Act.
      const searchbox = $$(app, '#searchbox')!;
      searchbox.dispatchEvent(new CustomEvent('open-composebox', {
        detail: {text: '', files: []},
      }));
      await microtasksFinished();

      // Assert: Lazy loading is requested right away, but the composebox is
      // not shown and session start is not recorded until lazy_load.js
      // finishes loading.
      assertEquals(1, windowProxy.getCallCount('ensureLazyLoaded'));
      assertEquals(
          0, metrics.count('NewTabPage.Composebox.FromNTPLoadToSessionStart'));
      assertFalse(!!app.shadowRoot.querySelector('#composebox'));

      // Act.
      lazyLoadResolver.resolve();
      await microtasksFinished();

      // Assert.
      assertTrue(!!app.shadowRoot.querySelector('#composebox'));
      assertEquals(
          1, metrics.count('NewTabPage.Composebox.FromNTPLoadToSessionStart'));
    });

    test('composebox state toggles inert attribute on siblings', async () => {
      // Arrange: Verify blocked elements do NOT have inert initially.
      callbackRouterRemote.setTheme(createTheme());
      await callbackRouterRemote.$.flushForTesting();

      const blockedElements = app.shadowRoot.querySelectorAll<HTMLElement>(
          '#rhsContent > :not(#logo):not(#searchboxContainer)');
      assertTrue(blockedElements.length > 0);
      blockedElements.forEach(el => {
        assertFalse(el.hasAttribute('inert'));
      });
      assertFalse($$(app, '#searchbox')!.hasAttribute('inert'));

      // Act: Open composebox.
      ($$(app, '#searchbox')!.dispatchEvent(new CustomEvent('open-composebox', {
        detail: {text: '', files: []},
      })));
      await microtasksFinished();

      // Assert: Allowed elements do NOT have inert.
      const logo = $$(app, '#logo')!;
      const searchboxContainer = $$(app, '#searchboxContainer')!;
      assertFalse(logo.hasAttribute('inert'));
      assertFalse(searchboxContainer.hasAttribute('inert'));
      assertTrue($$(app, '#searchbox')!.hasAttribute('inert'));

      // Assert: Blocked elements DO have inert.
      blockedElements.forEach(el => {
        assertTrue(el.hasAttribute('inert'));
      });

      // Act: Close composebox.
      const composebox =
          app.shadowRoot.querySelector<NtpComposeboxElement>('#composebox')!;
      composebox.fire('close-composebox', {composeboxText: ''});
      await microtasksFinished();

      // Assert: Blocked elements do NOT have inert anymore.
      blockedElements.forEach(el => {
        assertFalse(el.hasAttribute('inert'));
      });
      assertFalse($$(app, '#searchbox')!.hasAttribute('inert'));
    });

    test(
        'composebox context-menu-opened closes searchbox context menu',
        async () => {
          callbackRouterRemote.setTheme(createTheme());
          await callbackRouterRemote.$.flushForTesting();

          const searchbox = $$(app, '#searchbox') as NtpSearchboxElement;
          assertTrue(!!searchbox);
          let searchboxContextMenuClosed = false;
          searchbox.closeContextMenu = () => {
            searchboxContextMenuClosed = true;
          };

          // Open composebox.
          searchbox.dispatchEvent(new CustomEvent('open-composebox', {
            detail: {text: '', files: []},
          }));
          await microtasksFinished();

          const composebox = app.shadowRoot.querySelector<NtpComposeboxElement>(
              '#composebox')!;
          assertTrue(!!composebox);

          // Context menu opens in composebox.
          composebox.fire('context-menu-opened');
          await microtasksFinished();

          assertTrue(searchboxContextMenuClosed);
        });

    test('Sequential ESC clears input then closes composebox', async () => {
      // Arrange: Create and open the Composebox UI.
      callbackRouterRemote.setTheme(createTheme());
      await callbackRouterRemote.$.flushForTesting();
      const searchbox = $$(app, '#searchbox');
      assertTrue(!!searchbox);
      searchbox.dispatchEvent(new CustomEvent('open-composebox', {
        detail: {text: '', files: []},
      }));
      await microtasksFinished();

      const composebox =
          app.shadowRoot.querySelector<NtpComposeboxElement>('#composebox');
      assertTrue(!!composebox);
      // 1. Setup: Simulate input content.
      const input =
          composebox.getInputElement().shadowRoot.querySelector<HTMLElement>(
              '#input')!;
      if ('value' in input) {
        (input as HTMLTextAreaElement).value = 'test input';
      }
      input.innerText = 'test input';
      input.dispatchEvent(new Event('input'));
      await microtasksFinished();

      assertEquals('test input', composebox.input);

      // First ESC: Clear Input (Content present)
      const closePromise1 = eventToPromise('close-composebox', composebox);
      let closedAfterFirstEsc = false;
      closePromise1.then(() => closedAfterFirstEsc = true);

      // Act: Press ESC 1.
      composebox.dispatchEvent(new KeyboardEvent(
          'keydown', {key: 'Escape', bubbles: true, composed: true}));
      await microtasksFinished();

      // Assert 1: Verify input cleared, component did NOT close.
      assertFalse(
          closedAfterFirstEsc,
          'First ESC should clear input, not close the box.');
      assertEquals(
          '', composebox.input, 'Input must be cleared after first ESC.');

      // Second ESC: Close Box (Content empty)
      // Act: Press ESC 2.
      const whenCloseComposebox =
          eventToPromise('close-composebox', composebox);

      composebox.dispatchEvent(new KeyboardEvent(
          'keydown', {key: 'Escape', bubbles: true, composed: true}));
      await whenCloseComposebox;  // Wait for the close event

      // Assert 2: Verify close occurred.
      assertTrue(true, 'Second ESC must trigger the close event.');
    });

    test('second close request while closing is a no-op', async () => {
      // Arrange: Open the composebox.
      const searchbox = $$(app, '#searchbox') as NtpSearchboxElement;
      assertTrue(!!searchbox);
      searchbox.dispatchEvent(new CustomEvent('open-composebox', {
        detail: {text: '', files: []},
      }));
      await microtasksFinished();
      const composebox =
          app.shadowRoot.querySelector<NtpComposeboxElement>('#composebox');
      assertTrue(!!composebox);

      // Override setInputText to verify how it is called.
      let setInputTextCallCount = 0;
      let setInputTextCalledWith = '';
      const originalSetInputText = searchbox.setInputText;
      searchbox.setInputText = (text: string) => {
        setInputTextCallCount++;
        setInputTextCalledWith = text;
        originalSetInputText.call(searchbox, text);
      };

      // Act: Dispatch two close requests back to back with different text.
      composebox.fire('close-composebox', {composeboxText: 'kept'});
      composebox.fire('close-composebox', {composeboxText: 'clobber'});
      await microtasksFinished();

      // Assert: The composebox is closed, not re-opened, and only the first
      // close request propagated its text to the searchbox.
      assertFalse(
          !!app.shadowRoot.querySelector<NtpComposeboxElement>('#composebox'));
      assertEquals(1, setInputTextCallCount);
      assertEquals('kept', setInputTextCalledWith);
    });

    test('closing composebox resets STS unless afterSubmit', async () => {
      const searchbox = $$(app, '#searchbox') as NtpSearchboxElement;
      assertTrue(!!searchbox);
      let resetStsCallCount = 0;
      searchbox.resetSmartTabSharing = () => {
        resetStsCallCount++;
      };

      searchbox.dispatchEvent(new CustomEvent('open-composebox', {
        detail: {text: '', files: []},
      }));
      await microtasksFinished();
      const composebox =
          app.shadowRoot.querySelector<NtpComposeboxElement>('#composebox');
      assertTrue(!!composebox);

      // Dismissing without submit should reset STS.
      composebox.fire('close-composebox', {composeboxText: '', afterSubmit: false});
      await microtasksFinished();
      assertEquals(1, resetStsCallCount);

      // Open again.
      searchbox.dispatchEvent(new CustomEvent('open-composebox', {
        detail: {text: '', files: []},
      }));
      await microtasksFinished();

      // Submitting should NOT reset STS here (handled elsewhere).
      composebox.fire('close-composebox', {composeboxText: '', afterSubmit: true});
      await microtasksFinished();
      assertEquals(1, resetStsCallCount);
    });

    test(
        'Clicking the searchbox composebox button notifies composebox handler',
        async () => {
          assertEquals(
              searchboxHandler.getCallCount('notifySessionStarted'), 0);
          assertEquals(
              0,
              metrics.count('NewTabPage.Composebox.FromNTPLoadToSessionStart'));

          const composeButton = getComposeButton();
          assertTrue(!!composeButton);

          // Simulate entrypoint click.
          composeButton.dispatchEvent(new CustomEvent(
              'compose-click', DEFAULT_COMPOSE_CLICK_EVENT_OPTIONS));
          await microtasksFinished();

          // Assert.
          const composebox =
              app.shadowRoot.querySelector<NtpComposeboxElement>('#composebox');
          assertTrue(!!composebox);
          assertEquals(
              searchboxHandler.getCallCount('notifySessionStarted'), 1);
          assertEquals(
              1,
              metrics.count('NewTabPage.Composebox.FromNTPLoadToSessionStart'));

          // A repeated open request does not record the metric again.
          const searchbox = $$(app, '#searchbox');
          assertTrue(!!searchbox);
          searchbox.dispatchEvent(new CustomEvent('open-composebox', {
            detail: {text: '', files: []},
          }));
          await microtasksFinished();
          assertEquals(
              1,
              metrics.count('NewTabPage.Composebox.FromNTPLoadToSessionStart'));

          // Two back to back close requests do not record it either.
          composebox.fire('close-composebox', {composeboxText: ''});
          composebox.fire('close-composebox', {composeboxText: ''});
          await microtasksFinished();
          assertEquals(
              1,
              metrics.count('NewTabPage.Composebox.FromNTPLoadToSessionStart'));

          // Re-opening after close does not record it again.
          searchbox.dispatchEvent(new CustomEvent('open-composebox', {
            detail: {text: '', files: []},
          }));
          await microtasksFinished();
          assertEquals(
              1,
              metrics.count('NewTabPage.Composebox.FromNTPLoadToSessionStart'));
        });
    test(
        'Clicking the searchbox composebox button displays the composebox',
        async () => {
          const composeButton = getComposeButton();
          assertTrue(!!composeButton);

          // Simulate entrypoint click.
          composeButton.dispatchEvent(new CustomEvent(
              'compose-click', DEFAULT_COMPOSE_CLICK_EVENT_OPTIONS));
          await microtasksFinished();

          // Assert.
          const composebox =
              app.shadowRoot.querySelector<NtpComposeboxElement>('#composebox');
          assertTrue(!!composebox);
          assertEquals(
              searchboxHandler.getCallCount('notifySessionStarted'), 1);
        });
    test(
        'Clicking the searchbox composebox button with text navigates',
        async () => {
          const searchboxContainer =
              app.shadowRoot.querySelector('ntp-searchbox');
          const composeButton = getComposeButton();
          assertTrue(!!composeButton);

          searchboxContainer!.$.input.inputElement.value = 'hello';
          searchboxContainer!.$.input.inputElement.dispatchEvent(
              new InputEvent('input'));

          // Simulate entrypoint click with text present.
          composeButton.dispatchEvent(new CustomEvent(
              'compose-click', DEFAULT_COMPOSE_CLICK_EVENT_OPTIONS));

          await microtasksFinished();
          assertEquals(
              1,
              metrics.count(
                  'NewTabPage.ComposeEntrypoint.Click.UserTextPresent', true));
        });
    test('Voice search action records metric', async () => {
      // Act.
      const searchbox = $$(app, '#searchbox');
      assertTrue(!!searchbox);
      searchbox.dispatchEvent(new CustomEvent('open-composebox', {
        detail: {text: '', files: []},
      }));
      await microtasksFinished();
      const composebox = $$(app, '#composebox');
      assertTrue(!!composebox);
      composebox.dispatchEvent(new CustomEvent(
          'voice-search-action', {detail: {value: VoiceAction.ACTIVATE}}));
      await microtasksFinished();

      // Assert.
      assertEquals(1, metrics.count(VOICE_ACTIONS_METRIC));
      assertEquals(
          1, metrics.count(VOICE_ACTIONS_METRIC, VoiceAction.ACTIVATE));
    });
    [false, true].forEach((ntpRealboxNextEnabled) => {
      test(
          `Propagate composebox text when closed when ntpRealboxNextEnabled is ${
              ntpRealboxNextEnabled}`,
          async () => {
            const searchbox = $$(app, '#searchbox');
            assertTrue(!!searchbox);
            searchbox.dispatchEvent(new CustomEvent('open-composebox', {
              detail: {text: '', files: []},
            }));
            await microtasksFinished();
            const composebox =
                app.shadowRoot.querySelector<NtpComposeboxElement>(
                    '#composebox');
            composebox!.input = 'hello';
            const composeboxScrim =
                app.shadowRoot.querySelector<HTMLElement>('#scrim');
            assertTrue(!!composeboxScrim);
            assertEquals(composebox!.input, 'hello');
            composeboxScrim.click();
            await microtasksFinished();

            const searchboxContainer =
                app.shadowRoot.querySelector('ntp-searchbox');

            assertEquals(
                'hello',
                searchboxContainer!.shadowRoot
                    .querySelector('cr-searchbox-input')!.shadowRoot
                    .querySelector<HTMLInputElement>('#input')!.value);
          });
    });

    test(
        'startup and on voice error updates showing error scrim' +
            'property properly',
        async () => {
          const realbox = $$(app, '#searchbox') as NtpSearchboxElement;
          assertTrue(!!realbox, 'realbox should exist');
          realbox.onVoiceSearchClick();
          await microtasksFinished();
          await app.updateComplete;

          assertTrue(
              realbox.inVoiceSearchMode,
              'Voice search should have started, regardless if voice' +
                  ' coherence is being utilized',
          );
          assertTrue(
              realbox.isListening,
              'Realbox voice search should be listening',
          );
          let overlay =
              app.shadowRoot.querySelector('ntp-voice-search-overlay');
          assertTrue(
              !!overlay,
              'Voice search overlay should have started, regardless if' +
                  ' voice coherence is being utilized',
          );
          assertFalse(
              realbox.hasVoiceSearchError,
              'Realbox voice error should hide when opening voice search',
          );

          app.onVoiceSearchError();
          await microtasksFinished();
          await app.updateComplete;

          assertTrue(
              realbox.inVoiceSearchMode,
              'Voice search mode should still be active after error',
          );
          assertTrue(
              realbox.hasVoiceSearchError,
              'Realbox voice error should be showing after error event fired',
          );
          assertFalse(
              realbox.isListening,
              'Realbox voice search should not be listening with error',
          );
          overlay = app.shadowRoot.querySelector('ntp-voice-search-overlay');
          assertTrue(
              !!overlay,
              'Voice search overlay should still show with error',
          );

          app.onVoiceSearchOverlayClose();
          await microtasksFinished();
          await app.updateComplete;

          assertFalse(
              realbox.inVoiceSearchMode,
              'Voice search mode should not be active' +
                  ' after closing after error',
          );
          assertFalse(
              realbox.hasVoiceSearchError,
              'Realbox voice error should not be showing after closing',
          );
          assertFalse(
              realbox.isListening,
              'Realbox voice search should still not be listneing',
          );
          overlay = app.shadowRoot.querySelector('ntp-voice-search-overlay');

          assertFalse(
              !!overlay,
              'Voice search overlay should not show after error closes overlay',
          );

          realbox.onVoiceSearchClick();
          await microtasksFinished();
          await app.updateComplete;

          assertTrue(
              realbox.inVoiceSearchMode,
              'Voice search start after voice button clicked again',
          );
          assertTrue(
              realbox.isListening,
              'Realbox voice search should be listening again',
          );
          overlay = app.shadowRoot.querySelector('ntp-voice-search-overlay');
          assertTrue(
              !!overlay,
              'Voice search overlay should show after voice mode starts again',
          );
          assertFalse(
              realbox.hasVoiceSearchError,
              'Realbox voice error should not show when starting' +
                  ' voice search again',
          );
        });
  });

  interface InvariantCheckTestCase {
    energyEffectEnabled: boolean;
    energyEffectVariant: string;
    name: string;
  }

  const invariant_test_cases: InvariantCheckTestCase[] = [
    {energyEffectEnabled: false, energyEffectVariant: '', name: 'Control'},
    {
      energyEffectEnabled: true,
      energyEffectVariant: 'energy-effect-original',
      name: 'energy-effect-original',
    },
    {
      energyEffectEnabled: true,
      energyEffectVariant: 'energy-effect-darker-shadow',
      name: 'energy-effect-darker-shadow',
    },
    {
      energyEffectEnabled: true,
      energyEffectVariant: 'pre-energy-effect-with-border',
      name: 'pre-energy-effect-with-border',
    },
    {
      energyEffectEnabled: true,
      energyEffectVariant: 'energy-effect-fusebox',
      name: 'energy-effect-fusebox',
    },
  ];

  [false, true].forEach(energyEffectAnimationEnabled => {
    invariant_test_cases.forEach(({
                                   energyEffectEnabled,
                                   energyEffectVariant,
                                   name,
                                 }) => {
      const animationSuffix = energyEffectAnimationEnabled ?
          'AnimationEnabled' :
          'AnimationDisabled';
      suite(`ComposeboxInvariantChecks_${name}_${animationSuffix}`, () => {
        suiteSetup(() => {
          // Set the border color variable, which is normally dynamically
          // injected into the document root style by the C++
          // ColorProvider pipeline in a running browser. This ensures the
          // 1px solid border resolves and participates in test computed
          // style checks.
          document.body.style.setProperty('--color-searchbox-border', 'black');
          loadTimeData.overrideValues({
            ntpRealboxNextEnabled: true,
            contextManagementInComposeboxEnabled: true,
            energyEffectEnabled,
            energyEffectVariant,
            energyEffectAnimationEnabled,
          });
        });

        // The "+" entrypoint renders only when the input state allows an input.
        setup(() => {
          searchboxHandler.setPromiseResolveFor('getInputState', {
            state: new MockInputState(
                {allowedInputTypes: [InputType.kBrowserTab]}),
          });
        });

        test(
            'initial dimensions (height and width) match searchbox before expanding',
            async () => {
              await recreateApp();
              await microtasksFinished();

              const searchbox = $$(app, '#searchbox');
              assertTrue(!!searchbox);

              // Arrange: dispatch open-composebox event.
              (searchbox.dispatchEvent(new CustomEvent('open-composebox', {
                detail: {text: '', files: []},
              })));
              await microtasksFinished();

              const composeboxElement =
                  app.shadowRoot.querySelector<NtpComposeboxElement>(
                      '#composebox');
              assertTrue(!!composeboxElement);

              // Force/ensure the composebox is in the folded state for
              // style measurement.
              composeboxElement.setAttribute('should-remain-folded_', '');
              await composeboxElement.updateComplete;

              const composeboxContainer = composeboxElement.$.composebox;

              const searchboxWrapper =
                  searchbox.shadowRoot!.querySelector('#inputWrapper')!;
              const searchboxWrapperRect =
                  searchboxWrapper.getBoundingClientRect();
              const composeboxRect =
                  composeboxContainer.getBoundingClientRect();
              assertEquals(
                  searchboxWrapperRect.height, composeboxRect.height,
                  'Initial composebox height should match searchbox height to prevent layout jump');
              assertEquals(
                  searchboxWrapperRect.width, composeboxRect.width,
                  'Initial composebox width should match searchbox width to prevent layout jump');
            });

        test(
            'effective border radii of expanded composebox and searchbox are the same',
            async () => {
              await recreateApp();
              await microtasksFinished();

              const searchboxWrapper =
                  queryShadowPath(app, '#searchbox', '#inputWrapper');
              assertTrue(!!searchboxWrapper, 'Searchbox wrapper should exist');
              const searchboxRadii = getEffectiveBorderRadii(searchboxWrapper);

              // Arrange: dispatch open-composebox event.
              const searchbox = $$(app, '#searchbox');
              assertTrue(!!searchbox, 'Searchbox should exist');
              searchbox.dispatchEvent(new CustomEvent('open-composebox', {
                detail: {text: '', files: []},
              }));
              await microtasksFinished();

              // Expand composebox by setting inToolMode = true.
              const composebox =
                  app.shadowRoot.querySelector<NtpComposeboxElement>(
                      '#composebox')!;
              assertTrue(!!composebox, 'Composebox should exist');
              composebox.inToolMode = true;
              composebox.requestUpdate();
              await composebox.updateComplete;
              await microtasksFinished();

              const composeboxContainer =
                  queryShadowPath(app, '#composebox', '#composebox');
              assertTrue(
                  !!composeboxContainer, 'Composebox container should exist');
              const composeboxRadii =
                  getEffectiveBorderRadii(composeboxContainer);

              // Assert that all 4 corner radii match within 0.01px tolerance to
              // prevent visual curvature jump.
              assertEffectiveBorderRadiiCloseTo(
                  searchboxRadii, composeboxRadii, 0.01,
                  'Effective border radii must match between searchbox and expanded composebox');
            });

        test('+ button alignment matches', async () => {
          await recreateApp();
          await microtasksFinished();

          const searchbox = $$(app, '#searchbox');
          assertTrue(!!searchbox, 'Searchbox should exist');

          // Get searchbox + button.
          const searchboxEntrypointMenu =
              searchbox.shadowRoot!.querySelector('#context');
          assertTrue(
              !!searchboxEntrypointMenu,
              'Searchbox entrypoint menu should exist');
          const searchboxEntrypointButton =
              searchboxEntrypointMenu.shadowRoot!.querySelector(
                  '#entrypointButton')!;
          const searchboxIcon =
              searchboxEntrypointButton.shadowRoot!.querySelector(
                  '#entrypoint')!;

          // Open composebox.
          searchbox.dispatchEvent(new CustomEvent('open-composebox', {
            detail: {text: '', files: []},
          }));
          await microtasksFinished();

          const composebox =
              app.shadowRoot.querySelector<NtpComposeboxElement>('#composebox');
          assertTrue(!!composebox, 'Composebox should exist');

          // Get composebox + button.
          const composeboxEntrypointMenu =
              composebox.shadowRoot.querySelector('#contextEntrypoint');
          assertTrue(
              !!composeboxEntrypointMenu,
              'Composebox entrypoint menu should exist');
          const composeboxEntrypointButton =
              composeboxEntrypointMenu.shadowRoot!.querySelector(
                  '#entrypointButton')!;
          const composeboxIcon =
              composeboxEntrypointButton.shadowRoot!.querySelector(
                  '#entrypoint')!;

          // Measure centers.
          const searchboxCenter = getCenter(searchboxIcon);
          const composeboxCenter = getCenter(composeboxIcon);

          // Assert centers match exactly.
          assertDeepEquals(
              searchboxCenter, composeboxCenter,
              'Center position mismatch. ' +
                  `Searchbox: (${searchboxCenter.x}, ${searchboxCenter.y}), ` +
                  `Composebox: (${composeboxCenter.x}, ${composeboxCenter.y})`);
        });

        test(
            'context menu button, text area, voice button, and cancel button are center-aligned',
            async () => {
              await recreateApp();
              await microtasksFinished();

              const searchbox = $$(app, '#searchbox');
              assertTrue(!!searchbox, 'Searchbox should exist');

              // Arrange: dispatch open-composebox event.
              searchbox.dispatchEvent(new CustomEvent('open-composebox', {
                detail: {text: '', files: []},
              }));
              await microtasksFinished();

              const composebox =
                  app.shadowRoot.querySelector<NtpComposeboxElement>(
                      '#composebox');
              assertTrue(!!composebox, 'Composebox should exist');

              // Assert that all 4 row elements share identical vertical center
              // coordinates, evaluating the visual text centerline for the text
              // area.
              assertCenterAligned(
                  composebox, {
                    'Context Menu Button': [
                      '#contextEntrypoint',
                      '#entrypointButton',
                      '#entrypoint',
                    ],
                    'Text Area': getTextCenter(queryShadowPath(
                        composebox, 'cr-composebox-input', '#input')),
                    'Voice Button': ['#voiceSearchButton'],
                    'Cancel Button': ['cr-composebox-input', '#cancelIcon'],
                  },
                  'y');
            });

        if (energyEffectEnabled) {
          test(
              'search-animated-glow background is aligned with inset 0',
              async () => {
                await recreateApp();
                await microtasksFinished();

                const searchbox = $$(app, '#searchbox');
                assertTrue(!!searchbox);
                searchbox.dispatchEvent(new CustomEvent('open-composebox', {
                  detail: {text: '', files: []},
                }));
                await microtasksFinished();

                const composebox =
                    app.shadowRoot.querySelector<NtpComposeboxElement>(
                        '#composebox');
                assertTrue(!!composebox);

                const animatedGlow = $$(composebox, 'search-animated-glow');
                assertTrue(!!animatedGlow);

                const background = $$(animatedGlow, '.background');
                assertTrue(!!background);

                const bgStyle = window.getComputedStyle(background);
                assertEquals('0px', bgStyle.top);
                assertEquals('0px', bgStyle.left);
                assertEquals('0px', bgStyle.right);
                assertEquals('0px', bgStyle.bottom);
              });
        }

        test(
            'spacing and bottom alignment when both attachments and tool chip ' +
                'are present without dropdown',
            async () => {
              await recreateApp();
              await microtasksFinished();

              const searchbox = $$(app, '#searchbox');
              assertTrue(!!searchbox);

              searchbox.dispatchEvent(new CustomEvent('open-composebox', {
                detail: {
                  text: 'test query',
                  files: [],
                },
              }));
              await microtasksFinished();

              const composebox = $$(app, '#composebox') as NtpComposeboxElement;
              assertTrue(!!composebox);
              const file = ComposeboxFile.createFromFile(
                  'test-uuid', {name: 'test.pdf', type: 'application/pdf'},
                  ContextUploadStatus.kUploadSuccessful);
              composebox.attachedContext = new Map([[file.uuid, file]]);
              composebox.inToolMode = true;
              composebox.contextMenuEnabled = false;
              composebox.requestUpdate();
              await composebox.updateComplete;

              const fileCarousel = $$(composebox, '#carousel');
              assertTrue(!!fileCarousel);
              const contextMenuContainer =
                  $$(composebox, '#contextMenuContainer');
              assertTrue(!!contextMenuContainer);
              const toolChip =
                  contextMenuContainer.querySelector('cr-composebox-tool-chip');
              assertTrue(!!toolChip);
              const toolChipButton = $$(toolChip, '#toolEnabledButton');
              assertTrue(!!toolChipButton);

              const carouselContainer = $$(composebox, '#carouselContainer');
              assertTrue(!!carouselContainer);
              const submitElement =
                  carouselContainer.querySelector('cr-composebox-submit')!;
              assertTrue(!!submitElement);
              const submitIcon = $$(submitElement, '#submitContainer');
              assertTrue(!!submitIcon);

              assertNear(
                  18,
                  toolChipButton.getBoundingClientRect().top -
                      fileCarousel.getBoundingClientRect().bottom,
                  LAYOUT_TOLERANCE_PX,
                  'Vertical distance between carousel and tool chip should be ' +
                      '18px');
              assertNear(
                  toolChipButton.getBoundingClientRect().bottom,
                  submitIcon.getBoundingClientRect().bottom,
                  LAYOUT_TOLERANCE_PX,
                  'Tool chip button and submit button should be bottom aligned');
            });

        test(
            'spacing and bottom alignment when only tool chip is present ' +
                'without dropdown',
            async () => {
              await recreateApp();
              await microtasksFinished();

              const searchbox = $$(app, '#searchbox');
              assertTrue(!!searchbox);

              searchbox.dispatchEvent(new CustomEvent('open-composebox', {
                detail: {
                  text: 'test query',
                  files: [],
                },
              }));
              await microtasksFinished();

              const composebox = $$(app, '#composebox') as NtpComposeboxElement;
              assertTrue(!!composebox);
              composebox.inToolMode = true;
              composebox.contextMenuEnabled = false;
              composebox.requestUpdate();
              await composebox.updateComplete;

              const contextMenuContainer =
                  $$(composebox, '#contextMenuContainer');
              assertTrue(!!contextMenuContainer);
              const toolChip =
                  contextMenuContainer.querySelector('cr-composebox-tool-chip');
              assertTrue(!!toolChip);
              const toolChipButton = $$(toolChip, '#toolEnabledButton');
              assertTrue(!!toolChipButton);

              const carouselContainer = $$(composebox, '#carouselContainer');
              assertTrue(!!carouselContainer);
              const submitElement =
                  carouselContainer.querySelector('cr-composebox-submit')!;
              assertTrue(!!submitElement);
              const submitIcon = $$(submitElement, '#submitContainer');
              assertTrue(!!submitIcon);

              assertNear(
                  toolChipButton.getBoundingClientRect().bottom,
                  submitIcon.getBoundingClientRect().bottom,
                  LAYOUT_TOLERANCE_PX,
                  'Tool chip button and submit button should be bottom aligned');
            });

        test(
            'spacing and bottom alignment when attachments and tab context ' +
                'are present without dropdown',
            async () => {
              loadTimeData.overrideValues({
                composeboxShowContextMenu: true,
                tabFaviconChipsToCoinsEnabled: true,
              });
              await recreateApp();
              await microtasksFinished();

              const searchbox = $$(app, '#searchbox');
              assertTrue(!!searchbox);

              searchbox.dispatchEvent(new CustomEvent('open-composebox', {
                detail: {
                  text: 'test query',
                  files: [],
                },
              }));
              await microtasksFinished();

              const composebox = $$(app, '#composebox') as NtpComposeboxElement;
              assertTrue(!!composebox);
              const file = ComposeboxFile.createFromFile(
                  'test-uuid', {name: 'test.pdf', type: 'application/pdf'},
                  ContextUploadStatus.kUploadSuccessful);
              const tabFile = ComposeboxFile.createFromTab(
                  'test-tab-uuid', 1, 'Example Tab', 'https://example.com');
              composebox.attachedContext =
                  new Map([[file.uuid, file], [tabFile.uuid, tabFile]]);
              composebox.contextMenuEnabled = true;
              composebox.smartTabSharingVisible = true;
              composebox.smartTabSharingActive = true;
              composebox.requestUpdate();
              await composebox.updateComplete;

              const fileCarousel = $$(composebox, '#carousel');
              assertTrue(!!fileCarousel);
              const entrypointMenu = $$(composebox, '#contextEntrypoint');
              assertTrue(!!entrypointMenu);
              const entrypointButton = $$(entrypointMenu, '#entrypointButton');
              assertTrue(!!entrypointButton);

              const carouselContainer = $$(composebox, '#carouselContainer');
              assertTrue(!!carouselContainer);
              const submitElement =
                  carouselContainer.querySelector('cr-composebox-submit')!;
              assertTrue(!!submitElement);
              const submitIcon = $$(submitElement, '#submitContainer');
              assertTrue(!!submitIcon);

              assertNear(
                  18,
                  entrypointButton.getBoundingClientRect().top -
                      fileCarousel.getBoundingClientRect().bottom,
                  LAYOUT_TOLERANCE_PX,
                  'Vertical distance between carousel and + button should be ' +
                      '18px');
              assertNear(
                  entrypointButton.getBoundingClientRect().bottom,
                  submitIcon.getBoundingClientRect().bottom,
                  LAYOUT_TOLERANCE_PX,
                  'Entrypoint button and submit button should be bottom ' +
                      'aligned');
            });

        test(
            'spacing and bottom alignment when only tab context is attached ' +
                'without dropdown',
            async () => {
              loadTimeData.overrideValues({
                composeboxShowContextMenu: true,
                tabFaviconChipsToCoinsEnabled: true,
              });
              await recreateApp();
              await microtasksFinished();

              const searchbox = $$(app, '#searchbox');
              assertTrue(!!searchbox);

              searchbox.dispatchEvent(new CustomEvent('open-composebox', {
                detail: {
                  text: 'test query',
                  files: [],
                },
              }));
              await microtasksFinished();

              const composebox = $$(app, '#composebox') as NtpComposeboxElement;
              assertTrue(!!composebox);
              const tabFile = ComposeboxFile.createFromTab(
                  'test-tab-uuid', 1, 'Example Tab', 'https://example.com');
              composebox.attachedContext = new Map([[tabFile.uuid, tabFile]]);
              composebox.contextMenuEnabled = true;
              composebox.smartTabSharingVisible = true;
              composebox.smartTabSharingActive = true;
              composebox.requestUpdate();
              await composebox.updateComplete;

              const entrypointMenu = $$(composebox, '#contextEntrypoint');
              assertTrue(!!entrypointMenu);
              const entrypointButton = $$(entrypointMenu, '#entrypointButton');
              assertTrue(!!entrypointButton);

              const carouselContainer = $$(composebox, '#carouselContainer');
              assertTrue(!!carouselContainer);
              const submitElement =
                  carouselContainer.querySelector('cr-composebox-submit')!;
              assertTrue(!!submitElement);
              const submitIcon = $$(submitElement, '#submitContainer');
              assertTrue(!!submitIcon);

              assertNear(
                  entrypointButton.getBoundingClientRect().bottom,
                  submitIcon.getBoundingClientRect().bottom,
                  LAYOUT_TOLERANCE_PX,
                  'Entrypoint button and submit button should be bottom ' +
                      'aligned');
            });

        test(
            'attachment chip is bottom aligned with submit button when only ' +
                'attachments are present',
            async () => {
              await recreateApp();
              await microtasksFinished();

              const searchbox = $$(app, '#searchbox');
              assertTrue(!!searchbox);

              searchbox.dispatchEvent(new CustomEvent('open-composebox', {
                detail: {
                  text: 'test query',
                  files: [],
                },
              }));
              await microtasksFinished();

              const composebox = $$(app, '#composebox') as NtpComposeboxElement;
              assertTrue(!!composebox);
              const file = ComposeboxFile.createFromFile(
                  'test-uuid', {name: 'test.pdf', type: 'application/pdf'},
                  ContextUploadStatus.kUploadSuccessful);
              composebox.attachedContext = new Map([[file.uuid, file]]);
              composebox.contextMenuEnabled = false;
              await microtasksFinished();

              const fileCarousel = $$(composebox, '#carousel');
              assertTrue(!!fileCarousel, 'File carousel should exist');
              const fileThumbnail =
                  $$(fileCarousel, 'cr-composebox-file-thumbnail');
              assertTrue(!!fileThumbnail, 'File thumbnail should exist');
              const chip = $$(fileThumbnail, '#documentChip');
              assertTrue(!!chip, 'Document chip should exist');

              const submitElement = $$(composebox, 'cr-composebox-submit');
              assertTrue(!!submitElement, 'Submit button should be rendered');
              const submitIcon = $$(submitElement, '#submitContainer');
              assertTrue(!!submitIcon, 'Submit icon should exist');

              assertNear(
                  chip.getBoundingClientRect().bottom,
                  submitIcon.getBoundingClientRect().bottom,
                  LAYOUT_TOLERANCE_PX,
                  'Attachment chip and submit button should be bottom aligned');
            });

        test(
            'tool chip does not shift vertically when submit button appears',
            async () => {
              await recreateApp();
              await microtasksFinished();

              const searchbox = $$(app, '#searchbox');
              assertTrue(!!searchbox);

              searchbox.dispatchEvent(new CustomEvent('open-composebox', {
                detail: {
                  text: '',
                  files: [],
                },
              }));
              await microtasksFinished();

              const composebox = $$(app, '#composebox') as NtpComposeboxElement;
              assertTrue(!!composebox);
              composebox.inToolMode = true;
              composebox.contextMenuEnabled = false;
              composebox.requestUpdate();
              await composebox.updateComplete;

              const contextMenuContainer =
                  $$(composebox, '#contextMenuContainer');
              assertTrue(!!contextMenuContainer);
              const toolChip =
                  contextMenuContainer.querySelector('cr-composebox-tool-chip');
              assertTrue(!!toolChip);
              const toolChipButton = $$(toolChip, '#toolEnabledButton');
              assertTrue(!!toolChipButton);

              const carouselContainer = $$(composebox, '#carouselContainer');
              assertTrue(!!carouselContainer);
              assertFalse(
                  !!carouselContainer.querySelector('cr-composebox-submit'));

              const initialTop = toolChipButton.getBoundingClientRect().top;
              const initialBottom =
                  toolChipButton.getBoundingClientRect().bottom;

              composebox.input = 'test query';
              composebox.requestUpdate();
              await composebox.updateComplete;

              const submitElement =
                  carouselContainer.querySelector('cr-composebox-submit');
              assertTrue(!!submitElement);
              const submitIcon = $$(submitElement, '#submitContainer');
              assertTrue(!!submitIcon);

              assertNear(
                  initialTop, toolChipButton.getBoundingClientRect().top,
                  LAYOUT_TOLERANCE_PX,
                  'Tool chip top should not shift when submit button appears');
              assertNear(
                  initialBottom, toolChipButton.getBoundingClientRect().bottom,
                  LAYOUT_TOLERANCE_PX,
                  'Tool chip bottom should not shift when submit button ' +
                      'appears');
              assertNear(
                  toolChipButton.getBoundingClientRect().bottom,
                  submitIcon.getBoundingClientRect().bottom,
                  LAYOUT_TOLERANCE_PX,
                  'Tool chip button and submit button should be bottom ' +
                      'aligned');
            });

        test(
            'tool chip is inline with + pill with 8px gap when tab context ' +
                'is attached',
            async () => {
              loadTimeData.overrideValues({
                composeboxShowContextMenu: true,
                tabFaviconChipsToCoinsEnabled: true,
              });
              await recreateApp();
              await microtasksFinished();

              const searchbox = $$(app, '#searchbox');
              assertTrue(!!searchbox);

              searchbox.dispatchEvent(new CustomEvent('open-composebox', {
                detail: {
                  text: 'test query',
                  files: [],
                },
              }));
              await microtasksFinished();

              const composebox = $$(app, '#composebox') as NtpComposeboxElement;
              assertTrue(!!composebox);
              const tabFile = ComposeboxFile.createFromTab(
                  'test-tab-uuid', 1, 'Example Tab', 'https://example.com');
              composebox.attachedContext = new Map([[tabFile.uuid, tabFile]]);
              composebox.inputState = new MockInputState({
                allowedInputTypes: [InputType.kBrowserTab],
                activeTool: ToolMode.kCanvas,
              });
              await microtasksFinished();

              const contextMenuContainer =
                  $$(composebox, '#contextMenuContainer');
              assertTrue(!!contextMenuContainer);
              const entrypoint = queryShadowPath(
                  composebox, '#contextEntrypoint', '#entrypointButton',
                  '#entrypoint');
              assertTrue(!!entrypoint);
              const toolChip =
                  contextMenuContainer.querySelector('cr-composebox-tool-chip');
              assertTrue(!!toolChip);
              const toolChipButton = $$(toolChip, '#toolEnabledButton');
              assertTrue(!!toolChipButton);
              const toolChipPill =
                  $$(toolChip, '.chip-content') ?? toolChipButton;

              const submitElement = $$(composebox, 'cr-composebox-submit');
              assertTrue(!!submitElement);
              const submitIcon = $$(submitElement, '#submitContainer');
              assertTrue(!!submitIcon);

              const entrypointRect = entrypoint.getBoundingClientRect();
              const toolChipRect = toolChipPill.getBoundingClientRect();
              assertNear(
                  entrypointRect.top, toolChipRect.top, LAYOUT_TOLERANCE_PX,
                  'Tool chip and + pill should be top aligned');
              assertNear(
                  entrypointRect.bottom, toolChipRect.bottom,
                  LAYOUT_TOLERANCE_PX,
                  'Tool chip and + pill should be bottom aligned');
              assertNear(
                  8, toolChipRect.left - entrypointRect.right,
                  LAYOUT_TOLERANCE_PX,
                  'Horizontal gap between + pill and tool chip should be 8px');
              assertNear(
                  toolChipButton.getBoundingClientRect().bottom,
                  submitIcon.getBoundingClientRect().bottom,
                  LAYOUT_TOLERANCE_PX,
                  'Tool chip and submit button should be bottom aligned');
            });
      });
    });

    suite('OutsideClickLegacy', () => {
      let originalOutsideClick: boolean;
      let originalRealboxNext: boolean;

      suiteSetup(() => {
        originalOutsideClick =
            loadTimeData.getBoolean('composeboxRealboxOutsideClick');
        originalRealboxNext = loadTimeData.getBoolean('ntpRealboxNextEnabled');
        loadTimeData.overrideValues({
          composeboxRealboxOutsideClick: true,
          ntpRealboxNextEnabled: false,
        });
      });

      suiteTeardown(() => {
        loadTimeData.overrideValues({
          composeboxRealboxOutsideClick: originalOutsideClick,
          ntpRealboxNextEnabled: originalRealboxNext,
        });
      });

      test('scrim click keeps the composebox and shows the page', async () => {
        $$(app, '#searchbox')!.dispatchEvent(new CustomEvent(
            'open-composebox', {detail: {text: 'draft', files: []}}));
        await microtasksFinished();
        const composebox =
            app.shadowRoot.querySelector<NtpComposeboxElement>('#composebox');
        assertTrue(!!composebox);
        assertTrue(app.hasAttribute('page-content-hidden_'));
        const mostVisited = $$<HTMLElement>(app, '#mostVisited')!;
        assertEquals('none', window.getComputedStyle(mostVisited).display);
        const blockedElements = app.shadowRoot.querySelectorAll<HTMLElement>(
            '#rhsContent > :not(#logo):not(#searchboxContainer)');
        assertTrue(blockedElements.length > 0);
        blockedElements.forEach(el => assertTrue(el.hasAttribute('inert')));

        getScrim()!.click();
        await microtasksFinished();

        assertEquals(composebox, app.shadowRoot.querySelector('#composebox'));
        assertEquals('draft', composebox.input);
        assertFalse(app.hasAttribute('page-content-hidden_'));
        assertNotEquals('none', window.getComputedStyle(mostVisited).display);
        assertFalse(!!getScrim());
        blockedElements.forEach(el => assertFalse(el.hasAttribute('inert')));

        app.shadowRoot.getElementById('searchboxContainer')!.dispatchEvent(
            new Event('focusin', {bubbles: true}));
        await microtasksFinished();

        assertTrue(app.hasAttribute('page-content-hidden_'));
        assertEquals('none', window.getComputedStyle(mostVisited).display);
        assertTrue(!!getScrim());
        blockedElements.forEach(el => assertTrue(el.hasAttribute('inert')));
      });

      test('page hiding uses showComposebox_ with the flag off', async () => {
        loadTimeData.overrideValues({composeboxRealboxOutsideClick: false});
        try {
          await recreateApp();
          const mostVisited = $$<HTMLElement>(app, '#mostVisited')!;
          assertFalse(app.hasAttribute('page-content-hidden_'));
          assertNotEquals('none', window.getComputedStyle(mostVisited).display);
          $$(app, '#searchbox')!.dispatchEvent(new CustomEvent(
              'open-composebox', {detail: {text: 'draft', files: []}}));
          await microtasksFinished();
          assertTrue(app.hasAttribute('page-content-hidden_'));
          assertEquals('none', window.getComputedStyle(mostVisited).display);

          const composebox = app.shadowRoot.querySelector<NtpComposeboxElement>(
              '#composebox')!;
          composebox.fire('close-composebox', {composeboxText: ''});
          await microtasksFinished();
          assertFalse(app.hasAttribute('page-content-hidden_'));
          assertNotEquals('none', window.getComputedStyle(mostVisited).display);
        } finally {
          loadTimeData.overrideValues({composeboxRealboxOutsideClick: true});
          await recreateApp();
        }
      });
    });
  });

  suite('WallpaperSearch', () => {
    setup(async () => {
      // Set a theme with no background image and a baseline color to avoid
      // potential conflicts with the ToT value for
      // `wallpaperSearchHideCondition`.
      callbackRouterRemote.setTheme(createTheme({isBaseline: true}));
      await callbackRouterRemote.$.flushForTesting();
      await microtasksFinished();
    });

    suite('ButtonDisabled', () => {
      suiteSetup(() => {
        loadTimeData.overrideValues({
          wallpaperSearchButtonEnabled: false,
        });
      });

      test('does not increment button shown count on startup'), () => {
        assertEquals(
            0,
            customizeButtonsHandler.getCallCount(
                'incrementWallpaperSearchButtonShownCount'));
      };

      test('wallpaper search button is not shown if it is disabled', () => {
        assertTrue(!!getCustomizeButton());
        assertFalse(!!getWallpaperSearchButton());
      });

      test(
          'setting background image styles customize chrome button',
          async () => {
            // Customize chrome button is expanded and its icon has a
            // non-white color.
            assertNotEquals(32, getCustomizeButton().offsetWidth);
            assertNotStyle(
                getCustomizeButton().querySelector('.customize-text')!,
                'display', 'none');
            assertNotStyle(
                getCustomizeButton().querySelector('.customize-icon')!, 'fill',
                'rgb(255, 255, 255)');

            const theme = createTheme({isDark: true});
            theme.backgroundImage = createBackgroundImage('https://foo.com');
            callbackRouterRemote.setTheme(theme);
            await callbackRouterRemote.$.flushForTesting();

            // Customize chrome button is collapsed and its icon is white.
            assertEquals(32, getCustomizeButton().offsetWidth);
            assertStyle(
                getCustomizeButton().querySelector('.customize-icon')!, 'fill',
                'rgb(255, 255, 255)');
            assertStyle(
                getCustomizeButton().querySelector('.customize-text')!,
                'display', 'none');
          });
    });

    function assertButtonAnimated() {
      assertNotStyle(getWallpaperSearchButton(), 'animation-name', 'none');
      assertNotStyle(
          getWallpaperSearchButton().querySelector('.customize-icon')!,
          'animation-name', 'none');
      assertStyle(
          getWallpaperSearchButton().querySelector('.customize-text')!,
          'animation-name', 'none');
    }

    function assertButtonNotAnimated() {
      assertStyle(getWallpaperSearchButton(), 'animation-name', 'none');
      assertStyle(
          getWallpaperSearchButton().querySelector('.customize-icon')!,
          'animation-name', 'none');
      assertStyle(
          getWallpaperSearchButton().querySelector('.customize-text')!,
          'animation-name', 'none');
    }

    suite('ButtonEnabled', () => {
      suiteSetup(() => {
        loadTimeData.overrideValues({
          wallpaperSearchButtonEnabled: true,
          wallpaperSearchButtonAnimationEnabled: true,
        });
      });

      test('increments button shown count on startup'), () => {
        assertEquals(
            1,
            customizeButtonsHandler.getCallCount(
                'incrementWallpaperSearchButtonShownCount'));
      };

      test('wallpaper search button shows if it is enabled', () => {
        assertTrue(!!getCustomizeButton());
        assertTrue(!!getWallpaperSearchButton());
      });

      test('button has animation', () => {
        assertButtonAnimated();
      });

      test('clicking #customizeButton records click', () => {
        getCustomizeButton().click();
        assertEquals(1, metrics.count('NewTabPage.Click'));
        assertEquals(
            1, metrics.count('NewTabPage.Click', NtpElement.CUSTOMIZE_BUTTON));
      });

      test('clicking #wallpaperSearchButton records click', () => {
        getWallpaperSearchButton().click();
        assertEquals(1, metrics.count('NewTabPage.Click'));
        assertEquals(
            1,
            metrics.count(
                'NewTabPage.Click', NtpElement.WALLPAPER_SEARCH_BUTTON));
      });

      test('clicking wallpaper search button opens side panel', () => {
        getWallpaperSearchButton().click();
        assertDeepEquals(
            [
              true,
              CustomizeChromeSection.kWallpaperSearch,
              SidePanelOpenTrigger.kNewTabPage,
            ],
            customizeButtonsHandler.getArgs(
                'setCustomizeChromeSidePanelVisible')[0]);
        assertEquals(
            1,
            metrics.count(
                'NewTabPage.CustomizeChromeOpened',
                NtpCustomizeChromeEntryPoint.WALLPAPER_SEARCH_BUTTON));
        assertEquals(
            1,
            customizeButtonsHandler.getCallCount(
                'incrementCustomizeChromeButtonOpenCount'));
      });

      test(
          'wallpaper search button can open wallpaper search ' +
              'and hide side panel',
          async () => {
            // Open side panel to non-wallpaper search page.
            customizeButtonsCallbackRouterRemote
                .setCustomizeChromeSidePanelVisibility(true);
            assertEquals(
                0,
                metrics.count(
                    'NewTabPage.CustomizeChromeOpened',
                    NtpCustomizeChromeEntryPoint.WALLPAPER_SEARCH_BUTTON));
            await customizeButtonsCallbackRouterRemote.$.flushForTesting();

            // Clicking the wallpaper search button should navigate the side
            // panel to the wallpaper search page.
            getWallpaperSearchButton().click();
            assertDeepEquals(
                [
                  true,
                  CustomizeChromeSection.kWallpaperSearch,
                  SidePanelOpenTrigger.kNewTabPage,
                ],
                customizeButtonsHandler.getArgs(
                    'setCustomizeChromeSidePanelVisible')[0]);

            // Clicking the wallpaper search button, when the wallpaper search
            // page is opened, should close the side panel.
            getWallpaperSearchButton().click();
            assertDeepEquals(
                [
                  false,
                  CustomizeChromeSection.kUnspecified,
                  SidePanelOpenTrigger.kNewTabPage,
                ],
                customizeButtonsHandler.getArgs(
                    'setCustomizeChromeSidePanelVisible')[1]);
          });

      test('wallpaper search button is accessible', async () => {
        // Open side panel to non-wallpaper search page.
        customizeButtonsCallbackRouterRemote
            .setCustomizeChromeSidePanelVisibility(true);
        await customizeButtonsCallbackRouterRemote.$.flushForTesting();

        // Only customize chrome button should be labeled as pressed.
        assertEquals(
            'false', getWallpaperSearchButton().getAttribute('aria-pressed'));
        assertEquals('true', getCustomizeButton().getAttribute('aria-pressed'));
        // Open wallpaper search page.
        getWallpaperSearchButton().click();
        await microtasksFinished();

        // Both buttons should be labeled as pressed.
        assertEquals(
            'true', getWallpaperSearchButton().getAttribute('aria-pressed'));
        assertEquals('true', getCustomizeButton().getAttribute('aria-pressed'));
        // Close the side panel.
        customizeButtonsCallbackRouterRemote
            .setCustomizeChromeSidePanelVisibility(false);
        await customizeButtonsCallbackRouterRemote.$.flushForTesting();

        // Both buttons should not be labeled as pressed.
        assertEquals(
            'false', getWallpaperSearchButton().getAttribute('aria-pressed'));
        assertEquals(
            'false', getCustomizeButton().getAttribute('aria-pressed'));
      });

      test(
          'clicking wallpaper search button collapses/expands it', async () => {
            assertNotEquals(32, getWallpaperSearchButton().offsetWidth);
            assertNotStyle(
                getWallpaperSearchButton().querySelector('.customize-text')!,
                'display', 'none');
            getWallpaperSearchButton().click();
            await microtasksFinished();

            assertEquals(32, getWallpaperSearchButton().offsetWidth);
            assertStyle(
                getWallpaperSearchButton().querySelector('.customize-text')!,
                'display', 'none');
          });

      test('button hides in accordance with callback router', async () => {
        // Both buttons shown.
        assertNotStyle(getCustomizeButton(), 'display', 'none');
        assertNotStyle(getWallpaperSearchButton(), 'display', 'none');
        callbackRouterRemote.setWallpaperSearchButtonVisibility(false);
        await callbackRouterRemote.$.flushForTesting();
        await microtasksFinished();

        // Wallpaper search button hides.
        assertNotStyle(getCustomizeButton(), 'display', 'none');
        assertEquals(null, getWallpaperSearchButton());
        callbackRouterRemote.setWallpaperSearchButtonVisibility(true);
        await callbackRouterRemote.$.flushForTesting();
        await microtasksFinished();

        // Wallpaper search button remains hidden.
        assertNotStyle(getCustomizeButton(), 'display', 'none');
        assertEquals(null, getWallpaperSearchButton());
      });
    });

    suite('AnimationDisabled', () => {
      suiteSetup(() => {
        loadTimeData.overrideValues({
          wallpaperSearchButtonEnabled: true,
          wallpaperSearchButtonAnimationEnabled: false,
        });
      });

      test('button has no animation if the flag is disabled', () => {
        assertButtonNotAnimated();
      });
    });

    suite('UnconditionalVisibility', () => {
      suiteSetup(() => {
        loadTimeData.overrideValues({
          wallpaperSearchButtonEnabled: true,
          wallpaperSearchButtonHideCondition: /*NONE*/ 0,
          wallpaperSearchButtonAnimationEnabled: true,
        });
      });

      test('hide condition 0 shows button unconditonally', async () => {
        assertTrue(!!getCustomizeButton());
        assertTrue(!!getWallpaperSearchButton());
        const theme = createTheme({isBaseline: false});
        theme.backgroundImage = createBackgroundImage('https://foo.com');
        await callbackRouterRemote.$.flushForTesting();
        assertTrue(!!getCustomizeButton());
        assertTrue(!!getWallpaperSearchButton());
      });

      test(
          'setting background styles both customize chrome buttons',
          async () => {
            // The fill color of wallpaperSearchButton's icon is explicitly
            // hardcoded to white (#fff) in the SVG <path>, which takes higher
            // percedence over any CSS fill color.
            assertStyle(
                getWallpaperSearchButton()
                    .querySelector(
                        '.customize-icon')!.shadowRoot!.querySelector('path')!,
                'fill', 'rgb(255, 255, 255)');
            // customizeButton's icon should have a non-white color.
            assertNotStyle(
                getCustomizeButton().querySelector('.customize-icon')!, 'fill',
                'rgb(255, 255, 255)');
            // Only customize chrome button should be collapsed.
            assertNotStyle(
                getWallpaperSearchButton().querySelector('.customize-text')!,
                'display', 'none');
            assertStyle(
                getCustomizeButton().querySelector('.customize-text')!,
                'display', 'none');
            assertNotEquals(32, getWallpaperSearchButton().offsetWidth);
            assertEquals(32, getCustomizeButton().offsetWidth);

            // Create and set theme.
            const theme = createTheme({isDark: true});
            theme.backgroundImage = createBackgroundImage('https://foo.com');
            callbackRouterRemote.setTheme(theme);
            await callbackRouterRemote.$.flushForTesting();

            // The fill color of wallpaperSearchButton's icon is explicitly
            // hardcoded to white (#fff) in the SVG <path>, which takes higher
            // percedence over any CSS fill color.
            assertStyle(
                getWallpaperSearchButton()
                    .querySelector(
                        '.customize-icon')!.shadowRoot!.querySelector('path')!,
                'fill', 'rgb(255, 255, 255)');
            // customizeButton's icon should have a non-white color.
            assertStyle(
                getCustomizeButton().querySelector('.customize-icon')!, 'fill',
                'rgb(255, 255, 255)');
            // Only customize chrome button should be collapsed.
            assertNotStyle(
                getWallpaperSearchButton().querySelector('.customize-text')!,
                'display', 'none');
            assertStyle(
                getCustomizeButton().querySelector('.customize-text')!,
                'display', 'none');
            assertNotEquals(32, getWallpaperSearchButton().offsetWidth);
            assertEquals(32, getCustomizeButton().offsetWidth);
          });

      [NtpBackgroundImageSource.kWallpaperSearch,
       NtpBackgroundImageSource.kWallpaperSearchInspiration]
          .forEach((imageSource) => {
            test(
                `having wallpaper search theme ${
                    imageSource} disables animation`,
                async () => {
                  // Arrange.
                  const theme = createTheme();
                  theme.backgroundImage =
                      createBackgroundImage('https://foo.com');
                  theme.backgroundImage.imageSource = imageSource;
                  assertButtonAnimated();

                  // Act.
                  callbackRouterRemote.setTheme(theme);
                  await callbackRouterRemote.$.flushForTesting();

                  // Assert.
                  assertButtonNotAnimated();
                });
          });
    });

    suite('ConditionalVisibility', () => {
      suiteSetup(() => {
        loadTimeData.overrideValues({
          wallpaperSearchButtonEnabled: true,
        });
      });

      test('hideCondition 1 hides button if background is set', async () => {
        loadTimeData.overrideValues({
          wallpaperSearchButtonHideCondition: /*BACKGROUND_IMAGE_SET*/ 1,
        });
        assertTrue(!!getCustomizeButton());
        assertTrue(!!getWallpaperSearchButton());
        // Set theme with a background image and baseline color.
        const theme = createTheme({isBaseline: true});
        theme.backgroundImage = createBackgroundImage('https://img.png');
        callbackRouterRemote.setTheme(theme);
        await backgroundManager.whenCalled('setShowBackgroundImage');
        await microtasksFinished();
        assertTrue(!!getCustomizeButton());
        assertFalse(!!getWallpaperSearchButton());
      });

      test(
          'hide condition 2 hides button if background or' +
              ' non-baseline color is set',
          async () => {
            loadTimeData.overrideValues({
              wallpaperSearchButtonHideCondition: /*THEME_SET*/ 2,
            });
            assertTrue(!!getCustomizeButton());
            assertTrue(!!getWallpaperSearchButton());
            // Set theme with a non-baseline color that has no background image.
            callbackRouterRemote.setTheme(createTheme({isBaseline: false}));
            await callbackRouterRemote.$.flushForTesting();
            await microtasksFinished();
            assertTrue(!!getCustomizeButton());
            assertFalse(!!getWallpaperSearchButton());
            // Resurface button by setting a theme with a baseline color (and no
            // background image).
            callbackRouterRemote.setTheme(createTheme({isBaseline: true}));
            await callbackRouterRemote.$.flushForTesting();
            await microtasksFinished();
            assertTrue(!!getCustomizeButton());
            assertTrue(!!getWallpaperSearchButton());
            // Set theme with a background image and baseline color.
            const theme = createTheme({isBaseline: true});
            theme.backgroundImage = createBackgroundImage('https://img.png');
            callbackRouterRemote.setTheme(theme);
            await backgroundManager.whenCalled('setShowBackgroundImage');
            await microtasksFinished();
            assertTrue(!!getCustomizeButton());
            assertFalse(!!getWallpaperSearchButton());
          });
    });
  });

  suite('MicrosoftAuth', () => {
    [true, false].forEach((microsoftModuleEnabled) => {
      suite(`microsoftModuleEnabled ${microsoftModuleEnabled}`, () => {
        suiteSetup(() => {
          loadTimeData.overrideValues({microsoftModuleEnabled});
        });

        test('Show iframe when appropriate', () => {
          const iframe = $$<HTMLIFrameElement>(app, 'iframe#microsoftAuth');

          if (!microsoftModuleEnabled) {
            assertFalse(!!iframe);
            return;
          }

          assertTrue(!!iframe);
          assertEquals('chrome-untrusted://ntp-microsoft-auth/', iframe.src);
        });
      });
    });
  });

  suite('AutoRemovalToast', () => {
    suiteSetup(() => {
      loadTimeData.overrideValues({
        modulesEnabled: true,
        shortcutsEnabled: true,
      });
    });

    function getUndoToast(): CrToastElement {
      const undoToast =
          app.shadowRoot.querySelector<CrToastElement>('#undoToast');
      assertTrue(!!undoToast);
      return undoToast;
    }

    function getUndoToastMessage(): HTMLElement {
      const undoToastMessage =
          app.shadowRoot.querySelector<HTMLElement>('#undoToastMessage');
      assertTrue(!!undoToastMessage);
      return undoToastMessage;
    }

    test('displays single toast', async () => {
      // Arrange.
      const modules = app.shadowRoot.querySelector('ntp-modules');
      assertTrue(!!modules);

      // Act.
      modules.fire(
          'modules-auto-removed', {message: 'Module removed', undo: () => {}});
      await microtasksFinished();

      // Assert.
      assertTrue(getUndoToast().open);
      assertEquals('Module removed', getUndoToastMessage().textContent.trim());
    });

    test('queues multiple toasts', async () => {
      // Arrange.
      const modules = app.shadowRoot.querySelector('ntp-modules');
      assertTrue(!!modules);
      const mostVisited = app.shadowRoot.querySelector('cr-most-visited');
      assertTrue(!!mostVisited);

      // Act - dispatch the first toast.
      modules.fire(
          'modules-auto-removed', {message: 'Modules hidden', undo: () => {}});
      await microtasksFinished();

      // Act - dispatch the second toast.
      mostVisited.fire(
          'most-visited-auto-removed',
          {message: 'Shortcuts hidden', undo: () => {}});
      await microtasksFinished();

      // Assert.
      assertTrue(getUndoToast().open);
      assertEquals('Modules hidden', getUndoToastMessage().textContent.trim());

      // Act - clicking undo on the first toast.
      let undoButton = app.shadowRoot.querySelector<HTMLElement>('#undoButton');
      assertTrue(!!undoButton);
      undoButton.click();
      await microtasksFinished();

      // Assert.
      assertTrue(getUndoToast().open);
      assertEquals(
          'Shortcuts hidden', getUndoToastMessage().textContent.trim());

      // Act - clicking undo on the second toast.
      undoButton = app.shadowRoot.querySelector<HTMLElement>('#undoButton');
      assertTrue(!!undoButton);
      undoButton.click();
      await microtasksFinished();

      // Assert.
      assertFalse(getUndoToast().open);
    });

    test('toast with null undo callback', async () => {
      // Arrange.
      const modules = app.shadowRoot.querySelector('ntp-modules');
      assertTrue(!!modules);
      const mostVisited = app.shadowRoot.querySelector('cr-most-visited');
      assertTrue(!!mostVisited);

      // Act - dispatch the first toast with null callback.
      modules.fire(
          'modules-auto-removed', {message: 'Module removed', undo: null});
      await microtasksFinished();

      // Act - dispatch the second toast with non-null callback.
      mostVisited.fire(
          'most-visited-auto-removed',
          {message: 'Shortcuts hidden', undo: () => {}});
      await microtasksFinished();

      // Assert.
      assertTrue(getUndoToast().open);
      assertEquals('Module removed', getUndoToastMessage().textContent.trim());

      // Act - clicking undo on the first toast does not crash.
      let undoButton = app.shadowRoot.querySelector<HTMLElement>('#undoButton');
      assertTrue(!!undoButton);
      undoButton.click();
      await microtasksFinished();

      // Assert.
      assertTrue(getUndoToast().open);
      assertEquals(
          'Shortcuts hidden', getUndoToastMessage().textContent.trim());

      // Act - clicking undo on the second toast.
      undoButton = app.shadowRoot.querySelector<HTMLElement>('#undoButton');
      assertTrue(!!undoButton);
      undoButton.click();
      await microtasksFinished();

      // Assert - no crash and toast closed.
      assertFalse(getUndoToast().open);
    });
  });

  suite('NewTabFooter', () => {
    test('hide/show customize chrome and attribution buttons', async () => {
      // Arrange.
      const theme = createTheme();
      theme.backgroundImageAttribution1 = 'foo';
      theme.backgroundImageAttribution2 = 'bar';
      theme.backgroundImageAttributionUrl = 'https://info.com';
      callbackRouterRemote.setTheme(theme);
      await callbackRouterRemote.$.flushForTesting();

      // Assert default state of the buttons.
      assertTrue(!!$$(app, '#customizeButtons'));
      assertTrue(!!$$(app, '#backgroundImageAttribution'));

      // Act.
      callbackRouterRemote.footerVisibilityUpdated(true);
      await callbackRouterRemote.$.flushForTesting();
      await microtasksFinished();

      // Assert.
      assertFalse(!!$$(app, '#customizeButtons'));
      assertFalse(!!$$(app, '#backgroundImageAttribution'));

      // Act.
      callbackRouterRemote.footerVisibilityUpdated(false);
      await callbackRouterRemote.$.flushForTesting();
      await microtasksFinished();

      // Assert.
      assertTrue(!!$$(app, '#customizeButtons'));
      assertTrue(!!$$(app, '#backgroundImageAttribution'));
    });

    function dispatchOgbHeightMessage(
        data: unknown, origin = 'chrome-untrusted://new-tab-page') {
      window.dispatchEvent(new MessageEvent('message', {
        data,
        source: window,
        origin,
      }));
    }

    test(
        'updates OGB height CSS property on heightUpdated message',
        async () => {
          assertEquals(
              '',
              app.style.getPropertyValue(
                  '--ntp-attribution-one-google-bar-height'));

          dispatchOgbHeightMessage({
            frameType: 'one-google-bar',
            messageType: 'heightUpdated',
            data: {height: 64},
          });
          await microtasksFinished();
          assertEquals(
              '64px',
              app.style.getPropertyValue(
                  '--ntp-attribution-one-google-bar-height'));

          dispatchOgbHeightMessage({
            frameType: 'one-google-bar',
            messageType: 'heightUpdated',
            data: {height: 48},
          });
          await microtasksFinished();
          assertEquals(
              '48px',
              app.style.getPropertyValue(
                  '--ntp-attribution-one-google-bar-height'));
        });

    test('ignores invalid heightUpdated messages', async () => {
      dispatchOgbHeightMessage({
        frameType: 'one-google-bar',
        messageType: 'heightUpdated',
        data: {height: 64},
      });
      await microtasksFinished();
      assertEquals(
          '64px',
          app.style.getPropertyValue(
              '--ntp-attribution-one-google-bar-height'));

      // Wrong origin.
      dispatchOgbHeightMessage(
          {
            frameType: 'one-google-bar',
            messageType: 'heightUpdated',
            data: {height: 80},
          },
          'https://evil.example');
      // Non-positive heights.
      dispatchOgbHeightMessage({
        frameType: 'one-google-bar',
        messageType: 'heightUpdated',
        data: {height: 0},
      });
      dispatchOgbHeightMessage({
        frameType: 'one-google-bar',
        messageType: 'heightUpdated',
        data: {height: -10},
      });
      // Non-finite height.
      dispatchOgbHeightMessage({
        frameType: 'one-google-bar',
        messageType: 'heightUpdated',
        data: {height: Number.NaN},
      });
      // String payload.
      dispatchOgbHeightMessage({
        frameType: 'one-google-bar',
        messageType: 'heightUpdated',
        data: {height: '64px; color: red'},
      });
      // Missing data.
      dispatchOgbHeightMessage({
        frameType: 'one-google-bar',
        messageType: 'heightUpdated',
      });
      await microtasksFinished();

      assertEquals(
          '64px',
          app.style.getPropertyValue(
              '--ntp-attribution-one-google-bar-height'));
    });
  });

  suite('RealboxNext', () => {
    suiteSetup(() => {
      loadTimeData.overrideValues({
        ntpRealboxNextEnabled: true,
      });
    });

    test(
        'A scrim is applied when the focus is on the composebox input',
        async () => {
          const scrim = getScrim();
          assertTrue(!!scrim);
          assertTrue(scrim?.hidden);
          const realbox = $$(app, '#searchbox');
          assertTrue(!!realbox);
          realbox.dispatchEvent(new CustomEvent('open-composebox', {
            detail: {text: '', files: []},
          }));
          await microtasksFinished();
          const composebox =
              app.shadowRoot.querySelector<NtpComposeboxElement>('#composebox');
          assertTrue(!!composebox);
          composebox.getInputElement()
              .shadowRoot.querySelector<HTMLElement>('#input')!.dispatchEvent(
                  new FocusEvent('focus'));
          await microtasksFinished();

          assertFalse(scrim.hidden);

          composebox.getInputElement()
              .shadowRoot.querySelector<HTMLElement>('#input')!.dispatchEvent(
                  new FocusEvent('focusout', {relatedTarget: scrim}));
          await microtasksFinished();
          scrim.click();
          await microtasksFinished();
          assertTrue(scrim?.hidden);
          // Composebox should have been closed.
          assertFalse(!!app.shadowRoot.querySelector<NtpComposeboxElement>(
              '#composebox'));
        });

    test('scrim remains shown when context menu is clicked', async () => {
      const scrim = getScrim();
      assertTrue(!!scrim);
      assertTrue(scrim.hidden);

      const searchboxContainer =
          app.shadowRoot.getElementById('searchboxContainer')!;
      const searchbox = $$(app, '#searchbox')!;

      // Click on the searchbox.
      searchboxContainer.dispatchEvent(new Event('focusin', {bubbles: true}));
      await microtasksFinished();

      // Assert scrim is shown.
      assertFalse(scrim.hidden);

      // Click on the context menu (the plus `+` button).
      // This fires open-composebox on the searchbox element.
      searchbox.dispatchEvent(new CustomEvent('open-composebox', {
        detail: {text: '', files: []},
      }));
      await microtasksFinished();
      assertFalse(scrim.hidden);
    });

    test('scrim is hidden after closing composebox', async () => {
      const scrim = getScrim()!;
      const searchbox = $$<NtpSearchboxElement>(app, '#searchbox')!;
      const searchboxContainer =
          app.shadowRoot.getElementById('searchboxContainer')!;

      // 1. Open NTP.
      // 2. Click on the searchbox.
      searchboxContainer.dispatchEvent(new Event('focusin', {bubbles: true}));
      await microtasksFinished();
      assertFalse(scrim.hidden);

      // 3 & 4. Open composebox (Deep Search tool).
      searchbox.dispatchEvent(new CustomEvent('open-composebox', {
        detail: {text: '', files: []},
      }));
      await microtasksFinished();
      let composeboxDialog = app.shadowRoot.querySelector('#composeboxDialog');
      assertTrue(!!composeboxDialog);
      assertFalse(scrim.hidden);

      // 5 & 6. Close composebox and clear modes (the 'x' button clicks).
      const composebox =
          app.shadowRoot.querySelector<NtpComposeboxElement>('#composebox')!;
      composebox.fire('close-composebox', {composeboxText: ''});
      await microtasksFinished();
      composeboxDialog = app.shadowRoot.querySelector('#composeboxDialog');
      assertFalse(!!composeboxDialog);

      // The scrim should now be hidden because focus was lost
      // when the dialog closed.
      assertTrue(scrim.hidden);
    });

    test('searchbox text carries over to composebox', async () => {
      // Arrange.
      callbackRouterRemote.setTheme(createTheme());
      await callbackRouterRemote.$.flushForTesting();

      // Act.
      ($$(app, '#searchbox')!.dispatchEvent(new CustomEvent('open-composebox', {
        detail: {text: 'text', files: []},
      })));
      await microtasksFinished();

      // Assert.
      const composebox =
          app.shadowRoot.querySelector<NtpComposeboxElement>('#composebox');
      assertTrue(!!composebox);

      assertEquals('text', composebox.input);
      assertStyle($$(app, '#searchbox')!, 'visibility', 'hidden');
    });

    test('Contextual entrypoint IPH waits for the "+"', async () => {
      // setup()'s input state allows no inputs, so the "+" isn't rendered.
      assertFalse(app.canShowHelpBubble(CONTEXTUAL_ENTRYPOINT_ELEMENT_ID));

      searchboxHandler.setPromiseResolveFor('getInputState', {
        state: new MockInputState({allowedTools: [ToolMode.kDeepSearch]}),
      });
      await recreateApp();

      assertTrue(app.canShowHelpBubble(CONTEXTUAL_ENTRYPOINT_ELEMENT_ID));
    });

    test(
        'closeComposebox owns backend resets and skips them after submit',
        async () => {
          const searchbox = $$<NtpSearchboxElement>(app, '#searchbox');
          assertTrue(!!searchbox);

          const resetMethods =
              ['clearFiles', 'setActiveToolMode', 'setActiveModelMode'] as
              const;
          const callOrder: string[] = [];
          const openWithActiveToolAndModel = async (text: string) => {
            searchbox.dispatchEvent(new CustomEvent(
                'open-composebox', {detail: {text, files: []}}));
            await microtasksFinished();
            const composebox =
                app.shadowRoot.querySelector<NtpComposeboxElement>(
                    '#composebox');
            assertTrue(!!composebox);
            composebox.onInputStateChanged(new MockInputState({
              activeTool: ToolMode.kDeepSearch,
              activeModel: ModelMode.kGeminiPro,
            }));
            await microtasksFinished();
            callOrder.length = 0;
            resetMethods.forEach(method => {
              searchboxHandler.resetResolver(method);
              searchboxHandler.setResultMapperFor(method, () => {
                callOrder.push(method);
              });
            });
            return composebox;
          };

          // Closing after a submit (e.g. a modifier-click that opens the
          // results in a new tab) must leave the backend state alone, since
          // the submitted query may still be using it.
          let composebox = await openWithActiveToolAndModel('');
          composebox.closeComposebox(/*afterSubmit=*/ true);
          await microtasksFinished();

          assertFalse(!!app.shadowRoot.querySelector('#composebox'));
          assertDeepEquals([], callOrder);

          // An explicit dismiss (Escape, cancel button, or the AI Mode exit
          // button) resets the backend state exactly once, from
          // closeComposebox() rather than again from the app's close handler.
          composebox = await openWithActiveToolAndModel('draft');
          composebox.closeComposebox(/*afterSubmit=*/ false);
          await microtasksFinished();

          assertFalse(!!app.shadowRoot.querySelector('#composebox'));
          assertEquals('draft', searchbox.$.input.inputElement.value);
          assertDeepEquals(
              [
                'setActiveToolMode',
                'clearFiles',
                'setActiveToolMode',
                'setActiveModelMode',
              ],
              callOrder);
          assertEquals(false, searchboxHandler.getArgs('clearFiles')[0]);
          assertDeepEquals(
              [
                [ToolMode.kUnspecified, false],
                [ToolMode.kUnspecified, false],
              ],
              searchboxHandler.getArgs('setActiveToolMode'));
          assertDeepEquals(
              [[ModelMode.kUnspecified, false]],
              searchboxHandler.getArgs('setActiveModelMode'));
        });

    suite('OutsideClick', () => {
      const BLOCKED_SELECTOR =
          '#rhsContent > :not(#logo):not(#searchboxContainer):not(#scrim)';
      let originalOutsideClick: boolean;
      let originalPersistentAimButton: boolean;

      suiteSetup(() => {
        originalOutsideClick =
            loadTimeData.getBoolean('composeboxRealboxOutsideClick');
        originalPersistentAimButton =
            loadTimeData.getBoolean('composeboxPersistentAimButton');
        loadTimeData.overrideValues({
          composeboxRealboxOutsideClick: true,
          composeboxPersistentAimButton: false,
        });
      });

      suiteTeardown(() => {
        loadTimeData.overrideValues({
          composeboxRealboxOutsideClick: originalOutsideClick,
          composeboxPersistentAimButton: originalPersistentAimButton,
        });
      });

      function getComposebox(): NtpComposeboxElement|null {
        return app.shadowRoot.querySelector<NtpComposeboxElement>(
            '#composebox');
      }

      async function openComposebox(text: string = ''):
          Promise<NtpComposeboxElement> {
        $$(app, '#searchbox')!.dispatchEvent(
            new CustomEvent('open-composebox', {detail: {text, files: []}}));
        await microtasksFinished();
        const composebox = getComposebox();
        assertTrue(!!composebox);
        await composebox.updateComplete;
        return composebox;
      }

      async function clickOutside() {
        getComposebox()!.getInputElement().inputElement.blur();
        getScrim()!.click();
        await microtasksFinished();
      }

      function assertPageBlocked(blocked: boolean) {
        assertEquals(!blocked, getScrim()!.hidden);
        const elements =
            app.shadowRoot.querySelectorAll<HTMLElement>(BLOCKED_SELECTOR);
        assertTrue(elements.length > 0);
        elements.forEach(el => assertEquals(blocked, el.hasAttribute('inert')));
      }

      test(
          'page click keeps the composebox and lifts page blocking',
          async () => {
            const composebox = await openComposebox('draft');
            assertPageBlocked(true);
            composebox.getInputElement().inputElement.blur();
            await microtasksFinished();
            assertPageBlocked(true);
            composebox.queryAutocomplete(/*clearMatches=*/ false);
            const queryId = composebox.activeQueryId;
            assertTrue(queryId >= 0);

            $$<HTMLElement>(app, '#logo')!.click();
            await microtasksFinished();
            assertPageBlocked(true);
            assertEquals(queryId, composebox.activeQueryId);

            await clickOutside();
            assertPageBlocked(false);
            assertEquals(composebox, getComposebox());
            assertEquals('draft', composebox.input);
            assertEquals(-1, composebox.activeQueryId);
            assertEquals(null, composebox.result);
          });

      test('focus returning to the searchbox restores blocking', async () => {
        const composebox = await openComposebox('draft');
        await clickOutside();
        assertPageBlocked(false);

        app.shadowRoot.getElementById('searchboxContainer')!.dispatchEvent(
            new Event('focusin', {bubbles: true}));
        await microtasksFinished();
        assertPageBlocked(true);
        assertEquals(composebox, getComposebox());
        assertEquals('draft', composebox.input);
      });

      test('Escape is ignored while the composebox is unfocused', async () => {
        await openComposebox();
        const consumed = new KeyboardEvent(
            'keydown', {key: 'Escape', bubbles: true, cancelable: true});
        window.dispatchEvent(consumed);
        await microtasksFinished();
        assertTrue(consumed.defaultPrevented);
        assertFalse(!!getComposebox());

        const composebox = await openComposebox('draft');
        await clickOutside();
        const ignored = new KeyboardEvent(
            'keydown', {key: 'Escape', bubbles: true, cancelable: true});
        window.dispatchEvent(ignored);
        await microtasksFinished();
        assertFalse(ignored.defaultPrevented);
        assertEquals(composebox, getComposebox());
        assertEquals('draft', composebox.input);

        const input = composebox.getInputElement().inputElement;
        input.blur();
        input.focus();
        app.shadowRoot.getElementById('searchboxContainer')!.dispatchEvent(
            new Event('focusin', {bubbles: true}));
        await microtasksFinished();
        assertPageBlocked(true);
        input.dispatchEvent(new KeyboardEvent('keydown', {
          key: 'Escape',
          bubbles: true,
          composed: true,
          cancelable: true,
        }));
        await microtasksFinished();
        assertEquals(composebox, getComposebox());
        assertEquals('', composebox.input);
      });

      test(
          'page blocking returns when the composebox is reopened', async () => {
            const composebox = await openComposebox('draft');
            await clickOutside();
            assertPageBlocked(false);

            composebox.fire('close-composebox', {composeboxText: ''});
            await microtasksFinished();
            assertFalse(!!getComposebox());
            assertPageBlocked(false);

            await openComposebox();
            assertPageBlocked(true);
          });

      suite('LeaveAimMode', () => {
        let originalDynamicAimFulfillment: boolean;

        suiteSetup(() => {
          originalDynamicAimFulfillment =
              loadTimeData.valueExists('dynamicAimFulfillmentEnabled') &&
              loadTimeData.getBoolean('dynamicAimFulfillmentEnabled');
          loadTimeData.overrideValues({dynamicAimFulfillmentEnabled: true});
        });

        suiteTeardown(() => {
          loadTimeData.overrideValues(
              {dynamicAimFulfillmentEnabled: originalDynamicAimFulfillment});
        });

        async function openInMode(
            text: string, willFulfillInAim: boolean,
            activeTool: ToolMode =
                ToolMode.kUnspecified): Promise<NtpComposeboxElement> {
          const composebox = await openComposebox(text);
          composebox.onInputStateChanged(new MockInputState({
            activeTool,
            activeModel: willFulfillInAim ? ModelMode.kGeminiPro :
                                            ModelMode.kUnspecified,
            willFulfillInAim,
          }));
          await microtasksFinished();
          searchboxHandler.resetResolver('setActiveModelMode');
          searchboxHandler.resetResolver('setActiveToolMode');
          searchboxHandler.resetResolver('clearFiles');
          return composebox;
        }

        test(
            'empty composebox in AI Mode stays open, keeps AI Mode, and ' +
                'clears suggestions',
            async () => {
              const composebox =
                  await openInMode('', /*willFulfillInAim=*/ true);
              composebox.queryAutocomplete(/*clearMatches=*/ false);
              assertTrue(composebox.activeQueryId >= 0);

              await clickOutside();

              assertPageBlocked(false);
              assertEquals(composebox, getComposebox());
              assertEquals(-1, composebox.activeQueryId);
              assertEquals(null, composebox.result);
              assertEquals(
                  0, searchboxHandler.getCallCount('setActiveModelMode'));
              assertEquals(
                  0, searchboxHandler.getCallCount('setActiveToolMode'));
              assertEquals(0, searchboxHandler.getCallCount('clearFiles'));
            });

        test(
            'composebox with input stays in AI Mode and clears suggestions',
            async () => {
              const composebox =
                  await openInMode('draft', /*willFulfillInAim=*/ true);
              composebox.queryAutocomplete(/*clearMatches=*/ false);
              assertTrue(composebox.activeQueryId >= 0);

              await clickOutside();

              assertEquals(composebox, getComposebox());
              assertEquals('draft', composebox.input);
              assertEquals(-1, composebox.activeQueryId);
              assertEquals(null, composebox.result);
              assertEquals(
                  0, searchboxHandler.getCallCount('setActiveModelMode'));
            });

        test('composebox with a tool stays in AI Mode', async () => {
          const composebox = await openInMode(
              '', /*willFulfillInAim=*/ true, ToolMode.kDeepSearch);

          await clickOutside();

          assertEquals(composebox, getComposebox());
          assertEquals(0, searchboxHandler.getCallCount('setActiveModelMode'));
          assertEquals(0, searchboxHandler.getCallCount('setActiveToolMode'));
        });

        test('composebox with an attachment stays in AI Mode', async () => {
          const composebox = await openInMode('', /*willFulfillInAim=*/ true);
          const file = ComposeboxFile.createFromFile(
              'test-uuid', {name: 'test.pdf', type: 'application/pdf'},
              ContextUploadStatus.kUploadSuccessful);
          composebox.attachedContext = new Map([[file.uuid, file]]);
          await microtasksFinished();

          await clickOutside();

          assertEquals(composebox, getComposebox());
          assertEquals(0, searchboxHandler.getCallCount('setActiveModelMode'));
          assertEquals(0, searchboxHandler.getCallCount('clearFiles'));
        });

        test('empty composebox in SRP mode closes composebox', async () => {
          await openInMode('', /*willFulfillInAim=*/ false);

          await clickOutside();

          assertPageBlocked(false);
          assertFalse(!!getComposebox());
        });

        test(
            'composebox in SRP mode with content stays open and clears ' +
                'suggestions',
            async () => {
              const composebox =
                  await openInMode('draft', /*willFulfillInAim=*/ false);
              composebox.queryAutocomplete(/*clearMatches=*/ false);
              assertTrue(composebox.activeQueryId >= 0);

              await clickOutside();

              assertPageBlocked(false);
              assertEquals(composebox, getComposebox());
              assertEquals('draft', composebox.input);
              assertEquals(-1, composebox.activeQueryId);
              assertEquals(null, composebox.result);
            });

        test('empty composebox stays in AI Mode while submitting', async () => {
          // Submitting empties the composebox, but the submitted query may
          // still need the model.
          const composebox = await openInMode('', /*willFulfillInAim=*/ true);
          composebox.submitting = true;

          await clickOutside();

          assertEquals(composebox, getComposebox());
          assertEquals(0, searchboxHandler.getCallCount('setActiveModelMode'));
          assertEquals(0, searchboxHandler.getCallCount('setActiveToolMode'));
        });

        test(
            'model is kept and suggestions cleared without dynamic AIM ' +
                'fulfillment',
            async () => {
              const composebox =
                  await openInMode('', /*willFulfillInAim=*/ true);
              composebox.dynamicAimFulfillmentEnabled = false;
              composebox.queryAutocomplete(/*clearMatches=*/ false);
              assertTrue(composebox.activeQueryId >= 0);

              await clickOutside();

              assertEquals(composebox, getComposebox());
              assertEquals(-1, composebox.activeQueryId);
              assertEquals(null, composebox.result);
              assertEquals(
                  0, searchboxHandler.getCallCount('setActiveModelMode'));
              assertEquals(
                  0, searchboxHandler.getCallCount('setActiveToolMode'));
            });
      });
    });
  });

  suite('ActionChips', () => {
    let actionChipsPageRemote: ActionChipsPageRemote;

    suiteSetup(() => {
      loadTimeData.overrideValues({
        ntpNextFeaturesEnabled: true,
        ntpRealboxNextEnabled: true,
        actionChipsEnabled: true,
        addTabUploadDelayOnActionChipClick: true,
        searchboxShowComposebox: true,
      });
      const actionChipshandler = installMock(ActionChipsHandlerRemote, mock => {
        const {instance, remote} = actionChipsProxyFactory.createForTest(mock);
        actionChipsProxyFactory.setInstance(instance);
        actionChipsPageRemote = remote;
      });
      const fakeTab: TabInfo = {
        tabId: 1,
        title: 'Test Title',
        url: 'https://example.com/test',
        lastActiveTime: {internalValue: BigInt(12345)},
      };
      actionChipshandler.setResultMapperFor('startActionChipsRetrieval', () => {
        actionChipsPageRemote.onActionChipsChanged([
          {
            suggestion: 'tab-suggestion',
            suggestTemplateInfo: createSuggestTemplateInfo({
              typeIcon: IconType.kFavicon,
              primaryText: 'TabContext',
              secondaryText: 'tab-subtitle',
              fuseboxAction: createFuseboxAction({
                preselectedTool: ToolMode.kUnspecified,
                preselectedModel: ModelMode.kUnspecified,
              }),
            }),
            tab: fakeTab,
          },
          {
            suggestion: 'image-suggestion',
            suggestTemplateInfo: createSuggestTemplateInfo({
              typeIcon: IconType.kBanana,
              primaryText: 'Nano Banana',
              secondaryText: 'image-subtitle',
              fuseboxAction: createFuseboxAction({
                preselectedTool: ToolMode.kImageGen,
                preselectedModel: ModelMode.kUnspecified,
              }),
            }),
            tab: null,
          },
          {
            suggestion: 'ds-suggestion',
            suggestTemplateInfo: createSuggestTemplateInfo({
              typeIcon: IconType.kGlobeWithSearchLoop,
              primaryText: 'DeepSearch',
              secondaryText: 'ds-subtitle',
              fuseboxAction: createFuseboxAction({
                preselectedTool: ToolMode.kDeepSearch,
                preselectedModel: ModelMode.kUnspecified,
              }),
            }),
            tab: null,
          },
        ]);
      });
    });

    setup(async () => {
      await actionChipsPageRemote.$.flushForTesting();
      await microtasksFinished();
    });

    suite('Visibility', () => {
      test('Show background when non-GM3 theme', async () => {
        // Arrange.
        const theme = createTheme({isGm3: false});
        callbackRouterRemote.setTheme(theme);
        await callbackRouterRemote.$.flushForTesting();

        // Assert.
        const chips = $$(app, 'ntp-action-chips')!;
        assertTrue(chips.showBackground);
      });

      test('Show background when background image', async () => {
        // Arrange.
        const theme = createTheme({isGm3: true});
        theme.backgroundImage = createBackgroundImage('https://img.png');
        callbackRouterRemote.setTheme(theme);
        await callbackRouterRemote.$.flushForTesting();

        // Assert.
        const chips = $$(app, 'ntp-action-chips')!;
        assertTrue(chips.showBackground);
      });

      test(
          'Do not show background when GM2 w/ no background image',
          async () => {
            // Arrange.
            const theme = createTheme({isGm3: true});
            callbackRouterRemote.setTheme(theme);
            await callbackRouterRemote.$.flushForTesting();

            // Assert.
            const chips = $$(app, 'ntp-action-chips')!;
            assertFalse(chips.showBackground);
          });

      // Testing Action Chips visibility on initial flag load values.
      [true, false].forEach((actionChipsEnabled) => {
        [true, false].forEach(
            (ntpNextFeaturesEnabled) => {
              suite(
                  'Action Chips settings rendered with actionChipsEnabled: ' +
                      actionChipsEnabled +
                      ' and ntpNextFeaturesEnabled: ' + ntpNextFeaturesEnabled,
                  () => {
                    suiteSetup(() => {
                      loadTimeData.overrideValues({
                        ntpNextFeaturesEnabled,
                        actionChipsEnabled,
                      });
                    });

                    suiteTeardown(() => {
                      loadTimeData.overrideValues({
                        ntpNextFeaturesEnabled: true,
                        actionChipsEnabled: true,
                      });
                    });

                    // Assert.
                    test('Show action chips when appropriate', () => {
                      const expectedVisibility =
                          ntpNextFeaturesEnabled && actionChipsEnabled;
                      const chips = $$<HTMLElement>(app, 'ntp-action-chips');
                      assertEquals(!!chips, expectedVisibility);
                    });
                  });
            });
      });
    });

    suite('Composebox', () => {
      test(
          'action chip click opens composebox and passes fuseboxAction',
          async () => {
            // Stub `openImagePicker()` so `kInputSourceGallery` does not launch
            // a native OS file chooser dialog.
            const fileInputsCtor =
                customElements.get('cr-composebox-file-inputs') as
                typeof ComposeboxFileInputsElement;
            assertTrue(!!fileInputsCtor);

            const handledRequests: ComposeboxFuseboxActionRequest[] = [];
            const originalHandleFuseboxAction =
                NtpComposeboxElement.prototype.handleFuseboxAction;
            let openImagePickerCallCount = 0;
            const originalOpenImagePicker =
                fileInputsCtor.prototype.openImagePicker;
            NtpComposeboxElement.prototype.handleFuseboxAction = function(
                request: ComposeboxFuseboxActionRequest) {
              handledRequests.push(request);
              return originalHandleFuseboxAction.call(this, request);
            };
            fileInputsCtor.prototype.openImagePicker = () => {
              openImagePickerCallCount++;
            };
            try {
              const searchbox = $$(app, '#searchbox') as NtpSearchboxElement;
              let setInputTextCallCount = 0;
              searchbox.setInputText = () => setInputTextCallCount++;

              const action: FuseboxAction = createFuseboxAction({
                preselectedTool: ToolMode.kDeepSearch,
                preferredInventory: SuggestInventory.kBrainstorm,
                preselectedModel: ModelMode.kGeminiPro,
                queryActionOverride: QueryActionOverride.kPaste,
                preselectedInputSource: InputSource.kInputSourceGallery,
                searchboxOverride: SearchboxOverride.kComposebox,
              });
              const firstRequest: ActionChipClickDetail = {
                suggestion: 'paste suggestion',
                files: [{
                  tabId: 1,
                  url: 'https://example.com/test',
                  title: 'Test Title',
                  delayUpload: true,
                  origin: TabAttachmentSource.kActionChip,
                }],
                fuseboxAction: action,
              };

              const actionChips = $$(app, 'ntp-action-chips')!;
              actionChips.dispatchEvent(new CustomEvent('action-chip-click', {
                detail: firstRequest,
              }));
              await microtasksFinished();

              const composebox =
                  app.shadowRoot.querySelector<NtpComposeboxElement>(
                      '#composebox');
              assertTrue(!!composebox);
              assertDeepEquals([firstRequest], handledRequests);
              assertEquals(1, openImagePickerCallCount);
              assertEquals('paste suggestion', composebox.input);
              const state = composebox.state;
              assertTrue(!!state);
              assertEquals(
                  SuggestInventory.kBrainstorm, state.suggestInventory);
              assertEquals(
                  1, searchboxHandler.getCallCount('setActiveToolMode'));
              assertEquals(
                  ToolMode.kDeepSearch,
                  searchboxHandler.getArgs('setActiveToolMode')[0][0]);
              assertEquals(
                  1, searchboxHandler.getCallCount('setActiveModelMode'));
              assertEquals(
                  ModelMode.kGeminiPro,
                  searchboxHandler.getArgs('setActiveModelMode')[0][0]);
              assertEquals(1, searchboxHandler.getCallCount('addTabContext'));
              const [tabId, delayUpload] =
                  searchboxHandler.getArgs('addTabContext')[0];
              assertEquals(1, tabId);
              assertEquals(true, delayUpload);
              assertEquals(
                  1, handler.getCallCount('onContextualSearchIPHEngaged'));
              assertEquals(0, searchboxHandler.getCallCount('submitQuery'));
              assertEquals(0, windowProxy.getCallCount('navigate'));
              assertEquals(0, setInputTextCallCount);

              const secondRequest: ActionChipClickDetail = {
                suggestion: 'second suggestion',
                files: [],
                fuseboxAction: createFuseboxAction({
                  queryActionOverride: QueryActionOverride.kPaste,
                  searchboxOverride: SearchboxOverride.kComposebox,
                }),
              };
              actionChips.dispatchEvent(new CustomEvent('action-chip-click', {
                detail: secondRequest,
              }));
              await microtasksFinished();

              assertEquals(
                  composebox,
                  app.shadowRoot.querySelector<NtpComposeboxElement>(
                      '#composebox'));
              assertEquals('second suggestion', composebox.input);
              assertDeepEquals([firstRequest, secondRequest], handledRequests);
            } finally {
              fileInputsCtor.prototype.openImagePicker =
                  originalOpenImagePicker;
              NtpComposeboxElement.prototype.handleFuseboxAction =
                  originalHandleFuseboxAction;
            }
          });

      test('Already-open hint action keeps user input', async () => {
        const actionChips = $$(app, 'ntp-action-chips')!;
        actionChips.dispatchEvent(new CustomEvent('action-chip-click', {
          detail: {
            suggestion: 'initial suggestion',
            files: [],
            fuseboxAction: createFuseboxAction({
              queryActionOverride: QueryActionOverride.kPaste,
              searchboxOverride: SearchboxOverride.kComposebox,
            }),
          },
        }));
        await microtasksFinished();

        const composebox =
            app.shadowRoot.querySelector<NtpComposeboxElement>('#composebox');
        assertTrue(!!composebox);
        composebox.input = 'user input';
        await composebox.updateComplete;
        assertEquals('user input', composebox.input);

        actionChips.dispatchEvent(new CustomEvent('action-chip-click', {
          detail: {
            suggestion: 'hint suggestion',
            files: [],
            fuseboxAction: createFuseboxAction({
              queryActionOverride: QueryActionOverride.kHint,
              searchboxOverride: SearchboxOverride.kComposebox,
            }),
          },
        }));
        await microtasksFinished();

        assertEquals(
            composebox,
            app.shadowRoot.querySelector<NtpComposeboxElement>('#composebox'));
        assertEquals('user input', composebox.input);
        assertEquals('hint suggestion', composebox.inputPlaceholder);
      });

      test(
          'Action hint does not replay state from a closed Realbox',
          async () => {
            const searchbox = $$(app, '#searchbox')!;
            searchbox.dispatchEvent(new CustomEvent('open-composebox', {
              detail: {
                text: 'realbox text',
                files: [],
                mode: ToolMode.kUnspecified,
                model: ModelMode.kUnspecified,
                smartTabSharingActive: false,
              },
            }));
            await microtasksFinished();

            const realboxComposebox =
                app.shadowRoot.querySelector<NtpComposeboxElement>(
                    '#composebox');
            assertTrue(!!realboxComposebox);
            assertEquals('realbox text', realboxComposebox.input);
            realboxComposebox.fire('close-composebox', {composeboxText: ''});
            await microtasksFinished();
            assertFalse(!!app.shadowRoot.querySelector<NtpComposeboxElement>(
                '#composebox'));

            const actionChips = $$(app, 'ntp-action-chips')!;
            actionChips.dispatchEvent(new CustomEvent('action-chip-click', {
              detail: {
                suggestion: 'hint suggestion',
                files: [],
                fuseboxAction: createFuseboxAction({
                  queryActionOverride: QueryActionOverride.kHint,
                  searchboxOverride: SearchboxOverride.kComposebox,
                }),
              },
            }));
            await microtasksFinished();

            const actionComposebox =
                app.shadowRoot.querySelector<NtpComposeboxElement>(
                    '#composebox');
            assertTrue(!!actionComposebox);
            await actionComposebox.updateComplete;
            await actionComposebox.getInputElement().updateComplete;
            assertEquals('', actionComposebox.input);
            assertEquals('hint suggestion', actionComposebox.inputPlaceholder);
          });

      test(
          'Add tab chip click calls searchbox.handleFuseboxAction',
          async () => {
            const actionChips = $$(app, 'ntp-action-chips')!;
            let handleFuseboxActionCalled = false;
            let passedAction: FuseboxAction|undefined;
            const searchbox = $$(app, '#searchbox') as NtpSearchboxElement;
            assertTrue(!!searchbox);
            searchbox.handleFuseboxAction = (action?: FuseboxAction) => {
              handleFuseboxActionCalled = true;
              passedAction = action;
              return Promise.resolve();
            };

            const fuseboxAction: FuseboxAction = createFuseboxAction({
              preselectedInputSource: InputSource.kInputSourceTabPicker,
              searchboxOverride: SearchboxOverride.kRealbox,
            });

            actionChips.dispatchEvent(new CustomEvent('action-chip-click', {
              detail: {
                suggestion: '',
                files: [],
                fuseboxAction: fuseboxAction,
              },
            }));
            await microtasksFinished();

            assertTrue(handleFuseboxActionCalled);
            assertDeepEquals(fuseboxAction, passedAction);
          });

      test(
          'Nano Banana chip click opens composebox create image mode',
          async () => {
            searchboxHandler.setPromiseResolveFor('getRecentTabs', {tabs: []});
            const actionChipsElement =
                app.shadowRoot.querySelector('ntp-action-chips');
            assertTrue(!!actionChipsElement);
            const nanoBananaChip =
                actionChipsElement.shadowRoot.querySelector<HTMLDivElement>(
                    '.icon-type-banana');
            assertTrue(!!nanoBananaChip);

            // Act.
            nanoBananaChip.click();
            await microtasksFinished();

            // Assert.
            const composebox = app.shadowRoot.getElementById('composebox');
            assertTrue(!!composebox);
            assertEquals(1, searchboxHandler.getCallCount('setActiveToolMode'));
            assertEquals(
                ToolMode.kImageGen,
                searchboxHandler.getArgs('setActiveToolMode')[0][0]);
          });

      test(
          'Deep search chip click opens composebox deep search mode',
          async () => {
            const actionChipsElement =
                app.shadowRoot.querySelector('ntp-action-chips');
            assertTrue(!!actionChipsElement);

            // Setup.
            const deepSearchChip =
                actionChipsElement.shadowRoot.querySelector<HTMLDivElement>(
                    '.icon-type-globe-with-search-loop');
            assertTrue(!!deepSearchChip);
            deepSearchChip.click();
            await microtasksFinished();

            // Assert.
            const composebox = app.shadowRoot.getElementById('composebox');
            assertTrue(!!composebox);
            assertEquals(1, searchboxHandler.getCallCount('setActiveToolMode'));
            assertEquals(
                ToolMode.kDeepSearch,
                searchboxHandler.getArgs('setActiveToolMode')[0][0]);
          });

      test('Recent tab chip click opens composebox with context', async () => {
        const actionChipsElement =
            app.shadowRoot.querySelector('ntp-action-chips');
        assertTrue(!!actionChipsElement);

        // Setup.
        const tabChip =
            actionChipsElement.shadowRoot.querySelector<HTMLDivElement>(
                '.icon-type-favicon');
        assertTrue(!!tabChip);
        tabChip.click();
        await microtasksFinished();

        // Assert.
        const composebox = app.shadowRoot.getElementById('composebox');
        assertTrue(!!composebox);
        assertEquals(1, searchboxHandler.getCallCount('addTabContext'));
        const [tabId, delayUpload] =
            searchboxHandler.getArgs('addTabContext')[0];
        assertEquals(1, tabId);
        assertEquals(true, delayUpload);
      });
    });

    suite('Overrides', () => {
      test(
          'Action chip click sets preselected model in composebox state',
          async () => {
            actionChipsPageRemote.onActionChipsChanged([{
              suggestion: 'test suggestion',
              suggestTemplateInfo: createSuggestTemplateInfo({
                typeIcon: IconType.kSubArrowRight,
                primaryText: 'Model test',
                secondaryText: 'subtitle',
                fuseboxAction: createFuseboxAction({
                  preselectedTool: ToolMode.kUnspecified,
                  preselectedModel: ModelMode.kGeminiPro,
                }),
              }),
              tab: null,
            }]);
            await microtasksFinished();
            const actionChipsElement =
                app.shadowRoot.querySelector('ntp-action-chips');
            assertTrue(!!actionChipsElement);
            const button =
                actionChipsElement.shadowRoot.querySelector<HTMLButtonElement>(
                    'button');
            assertTrue(!!button);

            button.click();
            await microtasksFinished();

            assertTrue(!!app.shadowRoot.querySelector('#composebox'));
            assertEquals(
                1, searchboxHandler.getCallCount('setActiveModelMode'));
            assertEquals(
                ModelMode.kGeminiPro,
                searchboxHandler.getArgs('setActiveModelMode')[0][0]);
          });

      test(
          'Explicit hint and composebox click passes the action and suggestion',
          async () => {
            let handleFuseboxActionCallCount = 0;
            let handleFuseboxActionRequest: ComposeboxFuseboxActionRequest|
                null = null;
            const originalHandleFuseboxAction =
                NtpComposeboxElement.prototype.handleFuseboxAction;
            NtpComposeboxElement.prototype.handleFuseboxAction = function(
                request: ComposeboxFuseboxActionRequest) {
              handleFuseboxActionCallCount++;
              handleFuseboxActionRequest = request;
              return originalHandleFuseboxAction.call(this, request);
            };
            try {
              const searchbox = $$(app, '#searchbox') as NtpSearchboxElement;
              let setInputTextCallCount = 0;
              searchbox.setInputText = () => setInputTextCallCount++;
              const action: FuseboxAction = createFuseboxAction({
                preselectedTool: ToolMode.kDeepSearch,
                preferredInventory: SuggestInventory.kBrainstorm,
                preselectedModel: ModelMode.kGeminiPro,
                queryActionOverride: QueryActionOverride.kHint,
                searchboxOverride: SearchboxOverride.kComposebox,
              });

              // Act.
              const actionChips = $$(app, 'ntp-action-chips')!;
              actionChips.dispatchEvent(new CustomEvent('action-chip-click', {
                detail: {
                  suggestion: 'hint suggestion',
                  files: [{
                    tabId: 1,
                    url: 'https://example.com/test',
                    title: 'Test Title',
                    delayUpload: true,
                    origin: TabAttachmentSource.kActionChip,
                  }],
                  fuseboxAction: action,
                },
              }));
              await microtasksFinished();

              // Assert: The composebox opened with an empty input and the child
              // received the full action and raw suggestion once, without
              // submitting or navigating.
              const composebox =
                  app.shadowRoot.querySelector<NtpComposeboxElement>(
                      '#composebox');
              assertTrue(!!composebox);
              assertEquals('', composebox.input);
              assertEquals(1, handleFuseboxActionCallCount);
              assertDeepEquals(
                  action, handleFuseboxActionRequest!.fuseboxAction);
              assertEquals(
                  'hint suggestion', handleFuseboxActionRequest!.suggestion);
              assertEquals(1, searchboxHandler.getCallCount('addTabContext'));
              assertEquals(
                  1, handler.getCallCount('onContextualSearchIPHEngaged'));
              assertEquals(0, searchboxHandler.getCallCount('submitQuery'));
              assertEquals(0, windowProxy.getCallCount('navigate'));
              assertEquals(0, setInputTextCallCount);
            } finally {
              NtpComposeboxElement.prototype.handleFuseboxAction =
                  originalHandleFuseboxAction;
            }
          });

      // Any click with a missing override field keeps the existing
      // open-Composebox behavior instead of being treated as an explicit zero
      // value or as an unsupported combination.
      const missingOverrideCases:
          Array<{caseName: string, fuseboxAction: FuseboxAction | undefined}> =
              [
                {caseName: 'action missing', fuseboxAction: undefined},
                {
                  caseName: 'query action override missing',
                  fuseboxAction: createFuseboxAction({
                    searchboxOverride: SearchboxOverride.kComposebox,
                  }),
                },
                {
                  caseName: 'searchbox override missing',
                  fuseboxAction: createFuseboxAction({
                    queryActionOverride: QueryActionOverride.kPaste,
                  }),
                },
              ];
      missingOverrideCases.forEach(({caseName, fuseboxAction}) => {
        test(
            'Click with ' + caseName + ' keeps composebox behavior',
            async () => {
              const searchbox = $$(app, '#searchbox') as NtpSearchboxElement;
              let setInputTextCallCount = 0;
              searchbox.setInputText = () => setInputTextCallCount++;
              let handleFuseboxActionCallCount = 0;
              let handleFuseboxActionRequest: ComposeboxFuseboxActionRequest|
                  null = null;
              const originalHandleFuseboxAction =
                  NtpComposeboxElement.prototype.handleFuseboxAction;
              NtpComposeboxElement.prototype.handleFuseboxAction = function(
                  request: ComposeboxFuseboxActionRequest) {
                handleFuseboxActionCallCount++;
                handleFuseboxActionRequest = request;
                return originalHandleFuseboxAction.call(this, request);
              };
              try {
                // Act.
                const actionChips = $$(app, 'ntp-action-chips')!;
                actionChips.dispatchEvent(new CustomEvent('action-chip-click', {
                  detail: {
                    suggestion: 'compat suggestion',
                    files: [],
                    fuseboxAction,
                  },
                }));
                await microtasksFinished();

                const composebox =
                    app.shadowRoot.querySelector<NtpComposeboxElement>(
                        '#composebox');
                assertTrue(!!composebox);
                assertEquals('compat suggestion', composebox.input);
                assertEquals(
                    1, handler.getCallCount('onContextualSearchIPHEngaged'));
                assertEquals(1, handleFuseboxActionCallCount);
                assertEquals(
                    fuseboxAction, handleFuseboxActionRequest!.fuseboxAction);
                assertEquals(0, searchboxHandler.getCallCount('submitQuery'));
                assertEquals(0, windowProxy.getCallCount('navigate'));
                assertEquals(0, setInputTextCallCount);
              } finally {
                NtpComposeboxElement.prototype.handleFuseboxAction =
                    originalHandleFuseboxAction;
              }
            });
      });

      test('Explicit unsupported override combination is a no-op', async () => {
        const searchbox = $$(app, '#searchbox') as NtpSearchboxElement;
        let setInputTextCallCount = 0;
        searchbox.setInputText = () => setInputTextCallCount++;
        let handleFuseboxActionCallCount = 0;
        const originalHandleFuseboxAction =
            NtpComposeboxElement.prototype.handleFuseboxAction;
        NtpComposeboxElement.prototype.handleFuseboxAction = function(
            request: ComposeboxFuseboxActionRequest) {
          handleFuseboxActionCallCount++;
          return originalHandleFuseboxAction.call(this, request);
        };
        try {
          const actionChips = $$(app, 'ntp-action-chips')!;

          // Act: The searchbox override is explicitly set to surfaces other
          // than the Composebox.
          actionChips.dispatchEvent(new CustomEvent('action-chip-click', {
            detail: {
              suggestion: 'unsupported suggestion',
              files: [],
              fuseboxAction: createFuseboxAction({
                queryActionOverride: QueryActionOverride.kPaste,
                searchboxOverride: SearchboxOverride.kUnspecified,
              }),
            },
          }));
          await microtasksFinished();

          // Assert: No surface opens and no side effects run.
          assertFalse(!!app.shadowRoot.querySelector('#composebox'));
          assertEquals(0, handler.getCallCount('onContextualSearchIPHEngaged'));
          assertEquals(0, handleFuseboxActionCallCount);
          assertEquals(0, searchboxHandler.getCallCount('submitQuery'));
          assertEquals(0, windowProxy.getCallCount('navigate'));
          assertEquals(0, setInputTextCallCount);
        } finally {
          NtpComposeboxElement.prototype.handleFuseboxAction =
              originalHandleFuseboxAction;
        }
      });

      test(
          'Action chip event while composebox is unavailable is a no-op',
          async () => {
            const actionChips = $$(app, 'ntp-action-chips');
            assertTrue(!!actionChips);
            const searchbox = $$(app, '#searchbox') as NtpSearchboxElement;
            let setInputTextCallCount = 0;
            searchbox.setInputText = () => setInputTextCallCount++;
            let handleFuseboxActionCallCount = 0;
            const originalHandleFuseboxAction =
                NtpComposeboxElement.prototype.handleFuseboxAction;
            NtpComposeboxElement.prototype.handleFuseboxAction = function(
                request: ComposeboxFuseboxActionRequest) {
              handleFuseboxActionCallCount++;
              return originalHandleFuseboxAction.call(this, request);
            };
            try {
              // Act: Availability flips after the chips were rendered, then a
              // stale click for the supported combination arrives.
              app.composeboxEnabled = false;
              await microtasksFinished();
              assertFalse(!!$$(app, 'ntp-action-chips'));
              actionChips.dispatchEvent(new CustomEvent('action-chip-click', {
                detail: {
                  suggestion: 'stale suggestion',
                  files: [],
                  fuseboxAction: createFuseboxAction({
                    queryActionOverride: QueryActionOverride.kPaste,
                    searchboxOverride: SearchboxOverride.kComposebox,
                  }),
                },
              }));
              await microtasksFinished();

              // Assert: No surface opens and no side effects run.
              assertFalse(!!app.shadowRoot.querySelector('#composebox'));
              assertEquals(
                  0, handler.getCallCount('onContextualSearchIPHEngaged'));
              assertEquals(0, handleFuseboxActionCallCount);
              assertEquals(0, searchboxHandler.getCallCount('submitQuery'));
              assertEquals(0, windowProxy.getCallCount('navigate'));
              assertEquals(0, setInputTextCallCount);
            } finally {
              NtpComposeboxElement.prototype.handleFuseboxAction =
                  originalHandleFuseboxAction;
            }
          });
    });
  });

  suite('LeftHandSide', () => {
    setup(() => {
      // So that LHS width changes apply immediately instead of transitioning.
      document.documentElement.style.setProperty(
          '--cr-animations-disabled', '1');
    });

    teardown(() => {
      document.documentElement.style.removeProperty('--cr-animations-disabled');
      document.documentElement.dir = '';
    });

    function appendSlottedBackgroundImage(): HTMLIFrameElement {
      const backgroundImage = document.createElement('iframe');
      backgroundImage.id = 'backgroundImage';
      backgroundImage.slot = 'backgroundImage';
      app.appendChild(backgroundImage);
      return backgroundImage;
    }

    // Returns the subpixel fixed-viewport rect. Avoids window.innerWidth/Height
    // (integer-rounded, exceeding LAYOUT_TOLERANCE_PX under fractional
    // devicePixelRatio on Android) and #content (layout viewport height, which
    // can differ from position: fixed when Android's browser controls do not
    // shrink Blink).
    function getViewportRect(): DOMRect {
      const probe = document.createElement('div');
      probe.style.cssText = 'position: fixed; inset: 0; pointer-events: none;';
      document.body.appendChild(probe);
      const rect = probe.getBoundingClientRect();
      probe.remove();
      return rect;
    }

    async function setThreadsRailEnabled(enabled: boolean) {
      // In hybrid mode, the browser only enables the rail with an
      // lhsRailConfig, which <cr-threads-rail> reads.
      loadTimeData.overrideValues(
          {enableThreadsRail: enabled, lhsRailConfig: {items: []}});
      await recreateApp();
    }

    // Pins the width of #rhsWrapper, then waits for the ResizeObserver to
    // report and for the resulting re-render.
    async function setRhsWrapperWidth(width: number) {
      const rhsWrapper = $$<HTMLElement>(app, '#rhsWrapper');
      assertTrue(!!rhsWrapper);
      rhsWrapper.style.flex = 'none';
      rhsWrapper.style.width = `${width}px`;
      for (let i = 0; i < 2; i++) {
        await new Promise(resolve => requestAnimationFrame(resolve));
      }
      await microtasksFinished();
    }

    function setLhsWidth(width: number) {
      const leftHandSide = $$<HTMLElement>(app, '#lhsWrapper');
      assertTrue(!!leftHandSide);
      leftHandSide.style.width = `${width}px`;
    }

    async function showBackgroundImageAttribution(attribution2 = '') {
      const theme = createTheme();
      theme.backgroundImageAttribution1 = 'foo';
      theme.backgroundImageAttribution2 = attribution2;
      callbackRouterRemote.setTheme(theme);
      await callbackRouterRemote.$.flushForTesting();
      await microtasksFinished();
    }

    test('LHS is not rendered when feature disabled', async () => {
      await setThreadsRailEnabled(false);

      assertFalse(!!$$(app, 'cr-left-hand-side'));
    });

    test('LHS is rendered when feature enabled', async () => {
      await setThreadsRailEnabled(true);

      const leftHandSide = $$(app, 'cr-left-hand-side');
      assertTrue(!!leftHandSide);
      assertEquals('lhsWrapper', leftHandSide.id);
    });

    test('LHS receives isDark from theme', async () => {
      await setThreadsRailEnabled(true);

      const leftHandSide = $$(app, 'cr-left-hand-side');
      assertTrue(!!leftHandSide);
      assertEquals(undefined, leftHandSide.isDark);

      callbackRouterRemote.setTheme(createTheme({isDark: true}));
      await callbackRouterRemote.$.flushForTesting();
      await microtasksFinished();
      assertEquals(true, leftHandSide.isDark);

      callbackRouterRemote.setTheme(createTheme({isDark: false}));
      await callbackRouterRemote.$.flushForTesting();
      await microtasksFinished();
      assertEquals(false, leftHandSide.isDark);
    });

    test('LHS receives doodle from logo', async () => {
      const doodle: Doodle = {
        image: null,
        description: 'Finding the Sheep',
        superGUrl: 'https://www.google.com/logos/light_super_g.png',
        darkSuperGUrl: 'https://www.google.com/logos/dark_super_g.png',
        smallDoodle: {
          imageUrl: 'https://www.google.com/logos/light_small.png',
          width: 120,
          height: 44,
        },
        darkSmallDoodle: {
          imageUrl: 'https://www.google.com/logos/dark_small.png',
          width: 240,
          height: 88,
        },
      };
      const doodleResolver = new PromiseResolver<{doodle: Doodle | null}>();
      handler.setResultFor('getDoodle', doodleResolver.promise);
      await setThreadsRailEnabled(true);

      const leftHandSide = $$(app, 'cr-left-hand-side');
      assertTrue(!!leftHandSide);
      assertEquals(undefined, leftHandSide.doodle);

      doodleResolver.resolve({doodle});
      await microtasksFinished();
      assertDeepEquals(doodle, leftHandSide.doodle);
    });

    test('RHS content fills the RHS height', async () => {
      await setThreadsRailEnabled(true);

      const rhsWrapper = $$<HTMLElement>(app, '#rhsWrapper');
      assertTrue(!!rhsWrapper);
      const rhsContent = $$<HTMLElement>(app, '#rhsContent');
      assertTrue(!!rhsContent);
      assertEquals(rhsWrapper.clientHeight, rhsContent.offsetHeight);
    });

    test(
        'content matches the layout viewport without root overflow',
        async () => {
          await setThreadsRailEnabled(true);

          const content = $$<HTMLElement>(app, '#content');
          assertTrue(!!content);
          assertGT(content.clientHeight, 0);
          assertNear(
              document.documentElement.getBoundingClientRect().height,
              content.getBoundingClientRect().height, LAYOUT_TOLERANCE_PX);
          assertNear(
              document.documentElement.clientHeight,
              content.getBoundingClientRect().height, 1);
          assertEquals(
              document.documentElement.clientHeight,
              document.documentElement.scrollHeight);
        });

    test('RHS scrolls horizontally when its content is wider', async () => {
      await setThreadsRailEnabled(true);
      await setRhsWrapperWidth(100);

      const rhsWrapper = $$<HTMLElement>(app, '#rhsWrapper');
      assertTrue(!!rhsWrapper);
      assertTrue(rhsWrapper.scrollWidth > rhsWrapper.clientWidth);
      // Only sticks if #rhsWrapper is a scroll container. Not necessarily 10:
      // scroll offsets snap to physical pixels, so with a fractional device
      // pixel ratio, e.g. on Android, it can be off by more than
      // LAYOUT_TOLERANCE_PX.
      rhsWrapper.scrollLeft = 10;
      assertGT(rhsWrapper.scrollLeft, 0);
    });

    test('shortcuts use the window width when feature disabled', async () => {
      await setThreadsRailEnabled(false);
      await setRhsWrapperWidth(700);

      const mostVisited = app.shadowRoot.querySelector('cr-most-visited');
      assertTrue(!!mostVisited);
      assertEquals(null, mostVisited.containerWidth);
    });

    test('shortcuts use the RHS width when feature enabled', async () => {
      await setThreadsRailEnabled(true);
      await setRhsWrapperWidth(700);

      const mostVisited = app.shadowRoot.querySelector('cr-most-visited');
      assertTrue(!!mostVisited);
      assertEquals(700, mostVisited.containerWidth);
    });

    test(
        'shortcuts reflowing to a narrower RHS do not cause a ResizeObserver ' +
            'loop',
        async () => {
          // <cr-most-visited> gets its browser proxy when the app is created.
          const mostVisitedHandler =
              TestMock.fromClass(MostVisitedPageHandlerRemote);
          mostVisitedHandler.setResultFor(
              'getMostVisitedExpandedState',
              Promise.resolve({isExpanded: false}));
          const {instance, remote: mostVisitedPage} =
              mostVisitedProxyFactory.createForTest(mostVisitedHandler);
          mostVisitedProxyFactory.setInstance(instance);
          await setThreadsRailEnabled(true);
          // Give #rhsWrapper's horizontal scrollbar layout space on every
          // platform, like the default non-overlay scrollbars on Windows.
          const scrollbarStyle = new CSSStyleSheet();
          scrollbarStyle.replaceSync(
              '#rhsWrapper::-webkit-scrollbar { height: 15px; }');
          app.shadowRoot.adoptedStyleSheets =
              [...app.shadowRoot.adoptedStyleSheets, scrollbarStyle];
          await setRhsWrapperWidth(700);
          const tiles = Array(10).fill(0).map((_x, i) => {
            return {
              title: `Tile ${i}`,
              titleDirection: TextDirection.LEFT_TO_RIGHT,
              url: `https://tile${i}.example/`,
              isQueryTile: false,
              allowUserEdit: true,
              allowUserDelete: true,
              source: TileSource.CUSTOM_LINKS,
              titleSource: 0,
            };
          });
          mostVisitedPage.setMostVisitedInfo({
            customLinksEnabled: true,
            enterpriseShortcutsEnabled: false,
            visible: true,
            tiles,
          });
          await mostVisitedPage.$.flushForTesting();
          await microtasksFinished();
          const mostVisited = app.shadowRoot.querySelector('cr-most-visited');
          assertTrue(!!mostVisited);
          // Laid out for 700px, the shortcuts overflow a 460px RHS until the
          // RHS ResizeObserver passes them the new width.
          assertGT(mostVisited.offsetWidth, 460);

          const errors: string[] = [];
          const onError = (e: ErrorEvent) => errors.push(e.message);
          window.addEventListener('error', onError);
          await setRhsWrapperWidth(460);
          window.removeEventListener('error', onError);

          assertDeepEquals([], errors);
          assertEquals(460, mostVisited.containerWidth);
          assertLE(mostVisited.offsetWidth, 460);
        });

    test('LHS open-composebox event opens and focuses composebox', async () => {
      await setThreadsRailEnabled(true);

      const leftHandSide = $$(app, 'cr-left-hand-side');
      assertTrue(!!leftHandSide);
      assertFalse(!!app.shadowRoot.querySelector('#composebox'));

      leftHandSide.dispatchEvent(new CustomEvent('open-composebox'));
      await microtasksFinished();

      const composebox =
          app.shadowRoot.querySelector<NtpComposeboxElement>('#composebox');
      assertTrue(!!composebox);
      assertTrue(!!composebox.state);
      assertEquals(true, composebox.state.enterAimMode);

      let focusCalled = false;
      composebox.focusInput = () => {
        focusCalled = true;
      };

      leftHandSide.dispatchEvent(new CustomEvent('open-composebox'));
      await microtasksFinished();

      assertTrue(focusCalled);
      assertEquals(true, composebox.state.enterAimMode);
    });

    test(
        'realbox secondary side uses the window width when feature disabled',
        async () => {
          await setThreadsRailEnabled(false);
          const windowIsWide = window.matchMedia('(min-width: 900px)').matches;

          // Make the RHS width disagree with the window width.
          await setRhsWrapperWidth(windowIsWide ? 899 : 900);

          assertEquals(windowIsWide, app.realboxCanShowSecondarySide);
        });

    test(
        'realbox secondary side uses the RHS width when feature enabled',
        async () => {
          await setThreadsRailEnabled(true);
          const searchbox = $$<NtpSearchboxElement>(app, '#searchbox');
          assertTrue(!!searchbox);
          const rhsContent = $$(app, '#rhsContent');
          assertTrue(!!rhsContent);

          await setRhsWrapperWidth(900);
          assertTrue(app.realboxCanShowSecondarySide);
          assertTrue(searchbox.canShowSecondarySide);
          assertStyle(rhsContent, '--ntp-search-box-width', '746px');

          await setRhsWrapperWidth(899);
          assertFalse(app.realboxCanShowSecondarySide);
          assertFalse(searchbox.canShowSecondarySide);
          assertStyle(rhsContent, '--ntp-search-box-width', '561px');
        });

    test(
        'attribution starts at the window edge when feature disabled',
        async () => {
          await setThreadsRailEnabled(false);
          await showBackgroundImageAttribution();

          const attribution = $$(app, '#backgroundImageAttribution');
          assertTrue(!!attribution);
          assertNear(
              16, parseFloat(getComputedStyle(attribution).left),
              LAYOUT_TOLERANCE_PX);
          assertStyle(attribution, 'bottom', '16px');
          assertStyle(attribution, 'translate', 'none');
        });

    test('attribution starts at the RHS when feature enabled', async () => {
      await setThreadsRailEnabled(true);
      await showBackgroundImageAttribution();

      setLhsWidth(200);

      const attribution = $$(app, '#backgroundImageAttribution');
      assertTrue(!!attribution);
      const attributionStyle = getComputedStyle(attribution);
      assertNear(220, parseFloat(attributionStyle.left), LAYOUT_TOLERANCE_PX);
      const rhsWrapper = $$<HTMLElement>(app, '#rhsWrapper');
      assertTrue(!!rhsWrapper);
      // Not offsetWidth, which is rounded to a whole px.
      assertNear(
          rhsWrapper.getBoundingClientRect().width / 2,
          parseFloat(attributionStyle.maxWidth), LAYOUT_TOLERANCE_PX);
    });

    test('customize buttons are inset 16px when feature disabled', async () => {
      document.documentElement.dir = 'ltr';
      await setThreadsRailEnabled(false);

      const buttons = $$(app, '#customizeButtons');
      assertTrue(!!buttons);
      assertStyle(buttons, 'bottom', '16px');
      assertStyle(buttons, 'right', '16px');
    });

    test('customize buttons are inset 20px when feature enabled', async () => {
      document.documentElement.dir = 'ltr';
      await setThreadsRailEnabled(true);

      const buttons = $$(app, '#customizeButtons');
      assertTrue(!!buttons);
      assertStyle(buttons, 'bottom', '20px');
      assertStyle(buttons, 'right', '20px');
    });

    test(
        'customize buttons are inset 20px in RTL when feature enabled',
        async () => {
          document.documentElement.dir = 'rtl';
          await setThreadsRailEnabled(true);

          const buttons = $$(app, '#customizeButtons');
          assertTrue(!!buttons);
          assertStyle(buttons, 'bottom', '20px');
          assertStyle(buttons, 'left', '20px');
        });

    test(
        'attribution is inset 20px from the bottom when feature enabled',
        async () => {
          await setThreadsRailEnabled(true);
          await showBackgroundImageAttribution();
          const attribution = $$(app, '#backgroundImageAttribution');
          assertTrue(!!attribution);
          const buttons = $$(app, '#customizeButtons');
          assertTrue(!!buttons);
          assertStyle(attribution, 'bottom', '20px');
          assertStyle(attribution, 'translate', 'none');
          assertNear(
              buttons.getBoundingClientRect().bottom,
              attribution.getBoundingClientRect().bottom, LAYOUT_TOLERANCE_PX);
          const singleLineHeight = attribution.getBoundingClientRect().height;

          await showBackgroundImageAttribution('bar');
          assertGT(
              attribution.getBoundingClientRect().height, singleLineHeight);
          assertStyle(attribution, 'bottom', '20px');
          assertStyle(attribution, 'translate', 'none');
          assertNear(
              buttons.getBoundingClientRect().bottom,
              attribution.getBoundingClientRect().bottom, LAYOUT_TOLERANCE_PX);
        });

    test(
        'background image fills the window when feature disabled', async () => {
          await setThreadsRailEnabled(false);
          const backgroundImage = appendSlottedBackgroundImage();
          const container = $$<HTMLElement>(app, '#backgroundImageContainer');
          assertTrue(!!container);

          assertEquals(
              $$(app, 'slot[name="backgroundImage"]'),
              backgroundImage.assignedSlot);
          const viewportRect = getViewportRect();
          const containerRect = container.getBoundingClientRect();
          assertNear(0, containerRect.left, LAYOUT_TOLERANCE_PX);
          assertNear(0, containerRect.top, LAYOUT_TOLERANCE_PX);
          assertNear(
              viewportRect.width, containerRect.width, LAYOUT_TOLERANCE_PX);
          assertNear(
              viewportRect.height, containerRect.height, LAYOUT_TOLERANCE_PX);

          const imageRect = backgroundImage.getBoundingClientRect();
          assertNear(0, imageRect.left, LAYOUT_TOLERANCE_PX);
          assertNear(0, imageRect.top, LAYOUT_TOLERANCE_PX);
          assertNear(viewportRect.width, imageRect.width, LAYOUT_TOLERANCE_PX);
          assertNear(
              viewportRect.height, imageRect.height, LAYOUT_TOLERANCE_PX);
        });

    test('background image fills the RHS when feature enabled', async () => {
      await setThreadsRailEnabled(true);
      const backgroundImage = appendSlottedBackgroundImage();
      const container = $$<HTMLElement>(app, '#backgroundImageContainer');
      assertTrue(!!container);
      const rhsWrapper = $$<HTMLElement>(app, '#rhsWrapper');
      assertTrue(!!rhsWrapper);
      assertStyle(container, 'overflow', 'hidden');

      const viewportRect = getViewportRect();
      setLhsWidth(200);
      let containerRect = container.getBoundingClientRect();
      let imageRect = backgroundImage.getBoundingClientRect();
      assertNear(200, containerRect.left, LAYOUT_TOLERANCE_PX);
      assertNear(
          rhsWrapper.getBoundingClientRect().width, containerRect.width,
          LAYOUT_TOLERANCE_PX);
      assertNear(
          viewportRect.height, containerRect.height, LAYOUT_TOLERANCE_PX);
      assertNear(viewportRect.width, imageRect.width, LAYOUT_TOLERANCE_PX);
      assertNear(100, imageRect.left, LAYOUT_TOLERANCE_PX);

      setLhsWidth(64);
      containerRect = container.getBoundingClientRect();
      imageRect = backgroundImage.getBoundingClientRect();
      assertNear(64, containerRect.left, LAYOUT_TOLERANCE_PX);
      assertNear(
          rhsWrapper.getBoundingClientRect().width, containerRect.width,
          LAYOUT_TOLERANCE_PX);
      assertNear(viewportRect.width, imageRect.width, LAYOUT_TOLERANCE_PX);
      assertNear(32, imageRect.left, LAYOUT_TOLERANCE_PX);
    });

    test(
        'background image fills the RHS in RTL when feature enabled',
        async () => {
          document.documentElement.dir = 'rtl';
          await setThreadsRailEnabled(true);
          const backgroundImage = appendSlottedBackgroundImage();
          const container = $$<HTMLElement>(app, '#backgroundImageContainer');
          assertTrue(!!container);
          const rhsWrapper = $$<HTMLElement>(app, '#rhsWrapper');
          assertTrue(!!rhsWrapper);

          const viewportRect = getViewportRect();
          setLhsWidth(200);
          const containerRect = container.getBoundingClientRect();
          const imageRect = backgroundImage.getBoundingClientRect();
          assertNear(0, containerRect.left, LAYOUT_TOLERANCE_PX);
          assertNear(
              rhsWrapper.getBoundingClientRect().width, containerRect.width,
              LAYOUT_TOLERANCE_PX);
          assertNear(
              viewportRect.width - 200, containerRect.right,
              LAYOUT_TOLERANCE_PX);
          assertNear(viewportRect.width, imageRect.width, LAYOUT_TOLERANCE_PX);
          assertNear(-100, imageRect.left, LAYOUT_TOLERANCE_PX);
        });

    test(
        'background image aligns to RHS edge for 3p theme positionX',
        async () => {
          await setThreadsRailEnabled(true);
          const backgroundImage = appendSlottedBackgroundImage();
          const viewportRect = getViewportRect();
          setLhsWidth(200);

          const theme = createTheme();
          theme.backgroundImage = createBackgroundImage('https://img.png');
          theme.backgroundImage.positionX = 'left';
          callbackRouterRemote.setTheme(theme);
          await callbackRouterRemote.$.flushForTesting();
          await microtasksFinished();

          let imageRect = backgroundImage.getBoundingClientRect();
          assertNear(200, imageRect.left, LAYOUT_TOLERANCE_PX);
          assertNear(viewportRect.width, imageRect.width, LAYOUT_TOLERANCE_PX);

          theme.backgroundImage.positionX = 'right';
          callbackRouterRemote.setTheme(theme);
          await callbackRouterRemote.$.flushForTesting();
          await microtasksFinished();

          imageRect = backgroundImage.getBoundingClientRect();
          assertNear(viewportRect.right, imageRect.right, LAYOUT_TOLERANCE_PX);
          assertNear(viewportRect.width, imageRect.width, LAYOUT_TOLERANCE_PX);
        });

    test(
        'background image stays fixed when RHS scrolls horizontally',
        async () => {
          await setThreadsRailEnabled(true);
          const backgroundImage = appendSlottedBackgroundImage();
          const container = $$<HTMLElement>(app, '#backgroundImageContainer');
          assertTrue(!!container);
          await setRhsWrapperWidth(100);

          const rhsWrapper = $$<HTMLElement>(app, '#rhsWrapper');
          assertTrue(!!rhsWrapper);
          const beforeContainerRect = container.getBoundingClientRect();
          const beforeImageRect = backgroundImage.getBoundingClientRect();

          rhsWrapper.scrollLeft = 10;
          assertGT(rhsWrapper.scrollLeft, 0);

          const afterContainerRect = container.getBoundingClientRect();
          const afterImageRect = backgroundImage.getBoundingClientRect();
          assertNear(
              beforeContainerRect.left, afterContainerRect.left,
              LAYOUT_TOLERANCE_PX);
          assertNear(
              beforeContainerRect.width, afterContainerRect.width,
              LAYOUT_TOLERANCE_PX);
          assertNear(
              beforeImageRect.left, afterImageRect.left, LAYOUT_TOLERANCE_PX);
          assertNear(
              beforeImageRect.width, afterImageRect.width, LAYOUT_TOLERANCE_PX);
        });

    test(
        'background image stays behind attribution when composebox opens',
        async () => {
          await setThreadsRailEnabled(true);
          await showBackgroundImageAttribution();

          const leftHandSide = $$(app, 'cr-left-hand-side');
          assertTrue(!!leftHandSide);
          leftHandSide.dispatchEvent(new CustomEvent('open-composebox'));
          await microtasksFinished();

          assertTrue(app.hasAttribute('show-composebox_'));
          const container = $$(app, '#backgroundImageContainer');
          const attribution = $$(app, '#backgroundImageAttribution');
          assertTrue(!!container);
          assertTrue(!!attribution);
          assertTrue(
              parseInt(getComputedStyle(container).zIndex, 10) <
              parseInt(getComputedStyle(attribution).zIndex, 10));
        });

    suite('Scrim', () => {
      let originalRealboxNext: boolean;

      suiteSetup(() => {
        // #rhsContent only contains the scrim with Realbox Next.
        originalRealboxNext = loadTimeData.getBoolean('ntpRealboxNextEnabled');
        loadTimeData.overrideValues({ntpRealboxNextEnabled: true});
      });

      suiteTeardown(() => {
        loadTimeData.overrideValues(
            {ntpRealboxNextEnabled: originalRealboxNext});
      });

      async function showScrim(): Promise<HTMLElement> {
        const searchbox = $$(app, '#searchbox');
        assertTrue(!!searchbox);
        searchbox.dispatchEvent(new CustomEvent(
            'open-composebox', {detail: {text: '', files: []}}));
        await microtasksFinished();
        const scrim = getScrim();
        assertTrue(!!scrim);
        assertFalse(scrim.hidden);
        return scrim;
      }

      // Makes the RHS content taller than the RHS, then scrolls it down by the
      // height of the RHS.
      function scrollRhsContent() {
        const rhsContent = $$<HTMLElement>(app, '#rhsContent');
        assertTrue(!!rhsContent);
        $$<HTMLElement>(app, '#contentBottomSpacer')!.style.height =
            `${2 * rhsContent.clientHeight}px`;
        rhsContent.scrollTop = rhsContent.clientHeight;
        assertGT(rhsContent.scrollTop, 0);
      }

      test(
          'scrim fills the window when scrolled and feature disabled',
          async () => {
            await setThreadsRailEnabled(false);
            const scrim = await showScrim();

            scrollRhsContent();

            const viewportRect = getViewportRect();
            const scrimRect = scrim.getBoundingClientRect();
            assertNear(0, scrimRect.left, LAYOUT_TOLERANCE_PX);
            assertNear(0, scrimRect.top, LAYOUT_TOLERANCE_PX);
            assertNear(
                viewportRect.width, scrimRect.width, LAYOUT_TOLERANCE_PX);
            assertNear(
                viewportRect.height, scrimRect.height, LAYOUT_TOLERANCE_PX);
          });

      test(
          'scrim fills the RHS when scrolled and feature enabled', async () => {
            await setThreadsRailEnabled(true);
            setLhsWidth(200);
            const scrim = await showScrim();

            scrollRhsContent();

            const viewportRect = getViewportRect();
            const scrimRect = scrim.getBoundingClientRect();
            assertNear(200, scrimRect.left, LAYOUT_TOLERANCE_PX);
            assertNear(0, scrimRect.top, LAYOUT_TOLERANCE_PX);
            assertNear(
                viewportRect.right, scrimRect.right, LAYOUT_TOLERANCE_PX);
            assertNear(
                viewportRect.height, scrimRect.height, LAYOUT_TOLERANCE_PX);
          });

      test(
          'scrim fills the RHS in RTL when scrolled and feature enabled',
          async () => {
            document.documentElement.dir = 'rtl';
            await setThreadsRailEnabled(true);
            setLhsWidth(200);
            const scrim = await showScrim();

            scrollRhsContent();

            const viewportRect = getViewportRect();
            const scrimRect = scrim.getBoundingClientRect();
            assertNear(0, scrimRect.left, LAYOUT_TOLERANCE_PX);
            assertNear(0, scrimRect.top, LAYOUT_TOLERANCE_PX);
            assertNear(
                viewportRect.width - 200, scrimRect.right, LAYOUT_TOLERANCE_PX);
            assertNear(
                viewportRect.height, scrimRect.height, LAYOUT_TOLERANCE_PX);
          });

      test('scrim follows the LHS width without transitioning', async () => {
        await setThreadsRailEnabled(true);
        setLhsWidth(200);
        const scrim = await showScrim();
        // Enable the scrim's transitions, but keep resizing the LHS instantly.
        document.documentElement.style.removeProperty(
            '--cr-animations-disabled');
        $$<HTMLElement>(app, '#lhsWrapper')!.style.transition = 'none';
        assertNear(
            200, scrim.getBoundingClientRect().left, LAYOUT_TOLERANCE_PX);

        setLhsWidth(64);

        assertNear(64, scrim.getBoundingClientRect().left, LAYOUT_TOLERANCE_PX);
      });

      // Without outside clicks, the composebox makes #scrim inert, so it can't
      // take clicks from anything it covers.
      suite('OutsideClick', () => {
        let originalOutsideClick: boolean;

        suiteSetup(() => {
          originalOutsideClick =
              loadTimeData.getBoolean('composeboxRealboxOutsideClick');
          loadTimeData.overrideValues({composeboxRealboxOutsideClick: true});
        });

        suiteTeardown(() => {
          loadTimeData.overrideValues(
              {composeboxRealboxOutsideClick: originalOutsideClick});
        });

        test('RHS scrollbar receives clicks when composebox open', async () => {
          await setThreadsRailEnabled(true);
          // Give #rhsContent a non-overlay vertical scrollbar on every
          // platform, like the default scrollbars on Windows and Linux.
          const scrollbarStyle = new CSSStyleSheet();
          scrollbarStyle.replaceSync(
              '#rhsContent::-webkit-scrollbar { width: 15px; }');
          app.shadowRoot.adoptedStyleSheets =
              [...app.shadowRoot.adoptedStyleSheets, scrollbarStyle];
          await showScrim();
          scrollRhsContent();

          const rhsContent = $$<HTMLElement>(app, '#rhsContent')!;
          const rect = rhsContent.getBoundingClientRect();
          const scrollbarWidth =
              rhsContent.offsetWidth - rhsContent.clientWidth;
          assertGT(scrollbarWidth, 0);
          // Hit-test the middle of the scrollbar, at the right edge in LTR.
          assertEquals(
              rhsContent,
              app.shadowRoot.elementFromPoint(
                  rect.right - scrollbarWidth / 2, rect.top + rect.height / 2));
        });
      });
    });

    suite('Modules', () => {
      suiteSetup(() => {
        loadTimeData.overrideValues({modulesEnabled: true});
      });

      test('modules use the window width when feature disabled', async () => {
        await setThreadsRailEnabled(false);
        await setRhsWrapperWidth(700);

        const modules = app.shadowRoot.querySelector('ntp-modules');
        assertTrue(!!modules);
        assertEquals(null, modules.containerWidth);
      });

      test('modules use the RHS width when feature enabled', async () => {
        await setThreadsRailEnabled(true);
        await setRhsWrapperWidth(700);

        const modules = app.shadowRoot.querySelector('ntp-modules');
        assertTrue(!!modules);
        assertEquals(700, modules.containerWidth);
      });
    });
  });

  suite('VoiceSearchCoherence', () => {
    class MockSpeechRecognition {
      onend: (() => void)|null = null;
      start() {}
      stop() {}
      abort() {
        if (this.onend) {
          this.onend();
        }
      }
    }

    suiteSetup(() => {
      Object.assign(window, {webkitSpeechRecognition: MockSpeechRecognition});
    });

    setup(() => {
      loadTimeData.overrideValues({
        googleBaseUrl: 'https://www.google.com/',
        googleSearchBaseUrl: 'https://www.google.com/',
        voiceSearchCoherenceAnySearchboxExperimentEnabled: false,
        voiceSearchCoherenceSearchboxWithLiveTranscriptionEnabled: false,
        voiceSearchCoherenceRealboxAutoEndpointEnabled: false,
        voiceSearchCoherenceRealboxHelperTextEnabled: false,
      });
    });

    function openVoiceSearch() {
      $$(app, '#searchbox')!.dispatchEvent(new Event('open-voice-search'));
    }

    suite('Dialog', () => {
      test(
          'renders legacy overlay when NTP searchbox (realbox) voice search ' +
              'coherence with live transcription is disabled',
          async () => {
            loadTimeData.overrideValues({
              voiceSearchCoherenceAnySearchboxExperimentEnabled: false,
              voiceSearchCoherenceSearchboxWithLiveTranscriptionEnabled: false,
            });
            await recreateApp();

            // Act.
            openVoiceSearch();
            await microtasksFinished();

            // Assert.
            assertTrue(
                !!app.shadowRoot.querySelector('ntp-voice-search-overlay'));
            assertFalse(!!app.shadowRoot.querySelector('#voiceSearchDialog'));
          });

      test(
          'focuses dialog container so initial tab focuses stop button ' +
              'first in voice search dialog',
          async () => {
            loadTimeData.overrideValues({
              googleBaseUrl: 'chrome://new-tab-page/',
              voiceSearchCoherenceAnySearchboxExperimentEnabled: true,
              voiceSearchCoherenceSearchboxWithLiveTranscriptionEnabled: true,
              voiceSearchCoherenceRealboxAutoEndpointEnabled: false,
            });
            await recreateApp();

            const realbox = $$(app, '#searchbox')!;
            realbox.dispatchEvent(new Event('open-voice-search'));
            await microtasksFinished();

            const dialog = app.shadowRoot.querySelector<HTMLDialogElement>(
                '#voiceSearchDialog');
            assertTrue(!!dialog);
            assertTrue(dialog.open);

            // The dialog container itself is focused rather than any inner
            // button, so pressing Tab starts sequential navigation at the first
            // child (#stopButton).
            assertEquals(dialog, getDeepActiveElement());

            const voiceSearch =
                app.shadowRoot.querySelector('cr-composebox-voice-search')!;
            assertTrue(!!voiceSearch);
            await voiceSearch.updateComplete;

            const stopButton =
                voiceSearch.shadowRoot.querySelector<HTMLElement>(
                    '#stopButton')!;
            assertTrue(!!stopButton);
            assertEquals(0, stopButton.tabIndex);
            assertEquals(
                stopButton.title, stopButton.getAttribute('aria-label'));

            const submitButton =
                voiceSearch.shadowRoot.querySelector<HTMLElement>(
                    '#submitButton')!;
            assertTrue(!!submitButton);

            // Verify stop button precedes submit button in DOM tab order.
            assertTrue(Boolean(
                stopButton.compareDocumentPosition(submitButton) &
                Node.DOCUMENT_POSITION_FOLLOWING));
          });

      test(
          'scrim is shown when voice search coherence dialog is open and ' +
              'closes dialog on click',
          async () => {
            loadTimeData.overrideValues({
              ntpRealboxNextEnabled: true,
              voiceSearchCoherenceAnySearchboxExperimentEnabled: true,
              voiceSearchCoherenceSearchboxWithLiveTranscriptionEnabled: true,
            });
            await recreateApp();

            // Open voice search dialog.
            openVoiceSearch();
            await microtasksFinished();

            const dialog = app.shadowRoot.querySelector<HTMLDialogElement>(
                '#voiceSearchDialog');
            assertTrue(!!dialog);
            assertTrue(dialog.open);

            const scrim = app.shadowRoot.querySelector<HTMLElement>('#scrim');
            assertTrue(!!scrim);
            assertFalse(scrim.hidden);

            // Click scrim to close voice search.
            const whenClosed = eventToPromise('close', dialog);
            scrim.click();
            await whenClosed;
            await microtasksFinished();

            assertFalse(!!app.shadowRoot.querySelector('#voiceSearchDialog'));
            assertTrue(scrim.hidden);
          });

      test('voice search dialog styling matches composebox specs', async () => {
        const FAINT_SHADOW = 'rgba(0, 0, 0, 0.1) 2px 10px 18px -5px';
        loadTimeData.overrideValues({
          voiceSearchCoherenceAnySearchboxExperimentEnabled: true,
        });
        await recreateApp();

        // Open voice search dialog.
        openVoiceSearch();
        await microtasksFinished();

        const dialog = app.shadowRoot.querySelector<HTMLDialogElement>(
            '#voiceSearchDialog');
        assertTrue(!!dialog);
        assertTrue(dialog.open);

        // Verify dialog height and box-shadow match Composebox specs.
        const dialogStyle = window.getComputedStyle(dialog);
        assertNear(128, parseFloat(dialogStyle.height), LAYOUT_TOLERANCE_PX);
        assertNotEquals(FAINT_SHADOW, dialogStyle.boxShadow);

        // Verify voice search element and bottom actions CSS variables.
        const voiceSearch = app.shadowRoot.querySelector<HTMLElement>(
            'cr-composebox-voice-search');
        assertTrue(!!voiceSearch);

        const voiceSearchStyle = window.getComputedStyle(voiceSearch);
        assertEquals(
            '12px',
            voiceSearchStyle.getPropertyValue('--voice-bottom-actions-bottom')
                .trim());
        assertEquals(
            '12px',
            voiceSearchStyle
                .getPropertyValue('--voice-bottom-actions-inset-inline-end')
                .trim());

        // Verify action buttons rendering and button dimensions.
        const stopButton = $$(voiceSearch, '#stopButton');
        assertTrue(!!stopButton);
        const submitButton = $$(voiceSearch, '#submitButton');
        assertTrue(!!submitButton);

        const stopButtonStyle = window.getComputedStyle(stopButton);
        assertEquals('relative', stopButtonStyle.position);
        assertNear(36, parseFloat(stopButtonStyle.height), LAYOUT_TOLERANCE_PX);
      });

      test(
          'voice search pop-up shadow matches in both realbox and composebox',
          async () => {
            const FAINT_SHADOW = 'rgba(0, 0, 0, 0.1) 2px 10px 18px -5px';
            loadTimeData.overrideValues({
              composeboxEnabled: true,
              voiceSearchCoherenceAnySearchboxExperimentEnabled: true,
              voiceSearchCoherenceComposeboxesEnabled: true,
            });
            await recreateApp();

            // Open new voice search in realbox and verify its shadow.
            openVoiceSearch();
            await microtasksFinished();

            const dialog = app.shadowRoot.querySelector<HTMLDialogElement>(
                '#voiceSearchDialog');
            assertTrue(!!dialog);
            assertTrue(dialog.open);

            const dialogStyle = window.getComputedStyle(dialog);
            const realboxShadow = dialogStyle.boxShadow;
            assertNotEquals(FAINT_SHADOW, realboxShadow);

            // Open NTP Composebox in voice search mode and verify its shadow.
            const searchbox = $$(app, '#searchbox')!;
            searchbox.dispatchEvent(new CustomEvent(
                'open-composebox', {detail: {text: '', files: []}}));
            await microtasksFinished();

            const composebox =
                app.shadowRoot.querySelector<HTMLElement>('ntp-composebox');
            assertTrue(!!composebox);
            composebox.toggleAttribute('in-voice-search-mode', true);
            await microtasksFinished();

            const composeboxStyle = window.getComputedStyle(composebox);
            const composeboxShadow = composeboxStyle.boxShadow;
            assertNotEquals(FAINT_SHADOW, composeboxShadow);

            // Ensure both voice search pop-up shadows match standard specs.
            assertEquals(realboxShadow, composeboxShadow);
          });
    });

    suite('Events', () => {
      test(
          'dialog handles cancel, error, and final result when NTP searchbox ' +
              '(realbox) voice search coherence with live transcription is enabled',
          async () => {
            loadTimeData.overrideValues({
              googleBaseUrl: 'chrome://new-tab-page/',
              googleSearchBaseUrl: 'chrome://new-tab-page/',
              voiceSearchCoherenceAnySearchboxExperimentEnabled: true,
              voiceSearchCoherenceSearchboxWithLiveTranscriptionEnabled: true,
            });
            await recreateApp();

            // Open voice search dialog.
            openVoiceSearch();
            await microtasksFinished();

            let dialog = app.shadowRoot.querySelector<HTMLDialogElement>(
                '#voiceSearchDialog');
            assertTrue(!!dialog);
            assertTrue(dialog.open);
            assertFalse(
                !!app.shadowRoot.querySelector('ntp-voice-search-overlay'));

            // Verify animation is NOT rendered.
            const glow = app.shadowRoot.querySelector('search-animated-glow');
            assertFalse(!!glow);

            // Verify voice search element properties.
            const voiceSearch =
                app.shadowRoot.querySelector('cr-composebox-voice-search');
            assertTrue(!!voiceSearch);
            assertTrue(voiceSearch.liveTranscriptEnabled);
            assertTrue(voiceSearch.submitStopButtonsEnabled);

            // Simulate error event.
            voiceSearch.dispatchEvent(new Event('voice-search-error'));
            await microtasksFinished();

            // Assert error state is set on app and searchbox.
            assertTrue(app.hasVoiceSearchError);
            const searchbox = app.shadowRoot.querySelector('ntp-searchbox');
            assertTrue(!!searchbox);
            assertTrue(searchbox.hasVoiceSearchError);

            // Simulate cancel event.
            voiceSearch.dispatchEvent(new Event('voice-search-cancel'));
            await microtasksFinished();

            // Assert dialog is closed (removed from DOM) and error state is
            // reset.
            assertFalse(!!app.shadowRoot.querySelector('#voiceSearchDialog'));
            assertFalse(app.hasVoiceSearchError);

            // Re-open dialog for final result testing.
            openVoiceSearch();
            await microtasksFinished();
            dialog = app.shadowRoot.querySelector<HTMLDialogElement>(
                '#voiceSearchDialog');
            assertTrue(!!dialog);
            assertTrue(dialog.open);

            // Simulate final result event.
            voiceSearch.dispatchEvent(
                new CustomEvent('voice-search-final-result', {
                  detail: 'hello world',
                }));
            await microtasksFinished();

            // Assert dialog is closed (removed from DOM).
            assertFalse(!!app.shadowRoot.querySelector('#voiceSearchDialog'));

            // Assert windowProxy.navigate was called with correct URL.
            assertEquals(1, windowProxy.getCallCount('navigate'));
            const navigatedUrl = windowProxy.getArgs('navigate')[0];
            assertEquals(
                'chrome://new-tab-page/search?q=hello+world&gs_ivs=1&sourceid=chrome',
                navigatedUrl);
          });

      test(
          'clicking try again link restarts voice search recognition and mic animations',
          async () => {
            loadTimeData.overrideValues({
              googleBaseUrl: 'chrome://new-tab-page/',
              voiceSearchCoherenceAnySearchboxExperimentEnabled: true,
              voiceSearchCoherenceSearchboxWithLiveTranscriptionEnabled: true,
            });
            await recreateApp();
            openVoiceSearch();
            await microtasksFinished();

            const voiceSearch =
                app.shadowRoot.querySelector('cr-composebox-voice-search');
            assertTrue(!!voiceSearch);

            // Simulate speech-received, transcript update, error.
            voiceSearch.dispatchEvent(new Event('speech-received'));
            voiceSearch.dispatchEvent(new CustomEvent('transcript-update', {
              detail: 'partial query',
            }));
            voiceSearch.dispatchEvent(new Event('voice-search-error'));
            await microtasksFinished();

            // Assert error and state are set.
            assertTrue(app.hasVoiceSearchError);

            const searchbox = app.shadowRoot.querySelector('ntp-searchbox');
            assertTrue(!!searchbox);
            assertFalse(searchbox.isListening);

            voiceSearch.hasErrorTimer = true;
            voiceSearch.detailedError = 5;  // VoiceSearchError.NO_MATCH
            await microtasksFinished();
            const tryAgainLink =
                voiceSearch.shadowRoot.querySelector<HTMLElement>(
                    '#tryAgainLink');
            assertTrue(!!tryAgainLink);
            tryAgainLink.click();
            await microtasksFinished();

            // Assert error is cleared and states are reset.
            assertFalse(app.hasVoiceSearchError);
            assertTrue(searchbox.isListening);
          });

      test(
          'navigates directly to regular search when voiceSearchCoherenceAnySearchboxExperimentEnabled is true',
          async () => {
            loadTimeData.overrideValues({
              googleBaseUrl: 'https://www.google.com/',
              googleSearchBaseUrl: 'https://alt.google.com/',
              voiceSearchCoherenceAnySearchboxExperimentEnabled: true,
            });
            await recreateApp();

            // Open voice search dialog.
            openVoiceSearch();
            await microtasksFinished();

            const voiceSearch =
                app.shadowRoot.querySelector('cr-composebox-voice-search');
            assertTrue(!!voiceSearch);

            // Simulate final result event.
            voiceSearch.dispatchEvent(
                new CustomEvent('voice-search-final-result', {
                  detail: 'hello world',
                }));
            await microtasksFinished();

            // Assert windowProxy.navigate was called with correct URL.
            assertEquals(1, windowProxy.getCallCount('navigate'));
            const navigatedUrl = windowProxy.getArgs('navigate')[0];
            assertEquals(
                'https://alt.google.com/search?q=hello+world&gs_ivs=1&sourceid=chrome',
                navigatedUrl);
          });

      test(
          'dialog handles recording stopped event by setting searchbox text',
          async () => {
            loadTimeData.overrideValues({
              googleBaseUrl: 'https://www.google.com/',
              voiceSearchCoherenceAnySearchboxExperimentEnabled: true,
              voiceSearchCoherenceSearchboxWithLiveTranscriptionEnabled: true,
            });
            await recreateApp();

            // Open voice search dialog.
            openVoiceSearch();
            await microtasksFinished();

            let dialog = app.shadowRoot.querySelector<HTMLDialogElement>(
                '#voiceSearchDialog');
            assertTrue(!!dialog);
            assertTrue(dialog.open);

            const voiceSearch =
                app.shadowRoot.querySelector('cr-composebox-voice-search');
            assertTrue(!!voiceSearch);

            // Simulate recording stopped event with empty query.
            voiceSearch.dispatchEvent(new CustomEvent('recording-stopped', {
              detail: '   ',
            }));
            await microtasksFinished();

            // Assert dialog is closed (removed from DOM) and query not
            // submitted.
            assertFalse(!!app.shadowRoot.querySelector('#voiceSearchDialog'));
            assertEquals(0, windowProxy.getCallCount('navigate'));

            // Re-open dialog for recording stopped with actual words spoken.
            openVoiceSearch();
            await microtasksFinished();
            dialog = app.shadowRoot.querySelector<HTMLDialogElement>(
                '#voiceSearchDialog');
            assertTrue(!!dialog);
            assertTrue(dialog.open);

            // Override setInputText to verify it is called.
            const searchboxEl = $$(app, '#searchbox') as NtpSearchboxElement;
            let setInputTextCalledWith = '';
            const originalSetInputText = searchboxEl.setInputText;
            searchboxEl.setInputText = (text: string) => {
              setInputTextCalledWith = text;
              originalSetInputText.call(searchboxEl, text);
            };

            // Simulate recording stopped event with valid query.
            voiceSearch.dispatchEvent(new CustomEvent('recording-stopped', {
              detail: 'hello world',
            }));
            await microtasksFinished();

            // Assert dialog is closed (removed from DOM).
            assertFalse(!!app.shadowRoot.querySelector('#voiceSearchDialog'));

            // Assert windowProxy.navigate was NOT called.
            assertEquals(0, windowProxy.getCallCount('navigate'));

            // Assert setInputText was called with correct query.
            assertEquals('hello world', setInputTextCalledWith);
          });

      test(
          'dialog handles recording stopped event by focusing searchbox and ' +
              'querying autocomplete',
          async () => {
            loadTimeData.overrideValues({
              googleBaseUrl: 'https://www.google.com/',
              voiceSearchCoherenceAnySearchboxExperimentEnabled: true,
              voiceSearchCoherenceSearchboxWithLiveTranscriptionEnabled: true,
            });
            await recreateApp();

            // Open voice search dialog.
            openVoiceSearch();
            await microtasksFinished();

            const voiceSearch =
                app.shadowRoot.querySelector('cr-composebox-voice-search');
            assertTrue(!!voiceSearch);

            const searchboxEl = $$(app, '#searchbox') as NtpSearchboxElement;
            let setInputTextCalledWith = '';
            const originalSetInputText = searchboxEl.setInputText;
            searchboxEl.setInputText = (text: string) => {
              setInputTextCalledWith = text;
              originalSetInputText.call(searchboxEl, text);
            };

            let focusInputCalled = false;
            const originalFocusInput = searchboxEl.focusInput;
            searchboxEl.focusInput = () => {
              focusInputCalled = true;
              originalFocusInput.call(searchboxEl);
            };

            let queryAutocompleteCalledWith = '';
            const originalQueryAutocomplete = searchboxEl.queryAutocomplete;
            searchboxEl.queryAutocomplete =
                (input: string, preventInlineAutocomplete: boolean,
                 isOnFocus: boolean) => {
                  queryAutocompleteCalledWith = input;
                  originalQueryAutocomplete.call(
                      searchboxEl, input, preventInlineAutocomplete, isOnFocus);
                };

            // Simulate recording stopped event with valid query.
            voiceSearch.dispatchEvent(new CustomEvent('recording-stopped', {
              detail: 'hello world',
            }));
            await microtasksFinished();

            // Assert dialog is closed (removed from DOM).
            assertFalse(!!app.shadowRoot.querySelector('#voiceSearchDialog'));

            // Assert windowProxy.navigate was NOT called.
            assertEquals(0, windowProxy.getCallCount('navigate'));

            // Assert setInputText, focusInput and queryAutocomplete were
            // called.
            assertEquals('hello world', setInputTextCalledWith);
            assertTrue(focusInputCalled);
            assertEquals('hello world', queryAutocompleteCalledWith);

            // Restore original methods.
            searchboxEl.setInputText = originalSetInputText;
            searchboxEl.focusInput = originalFocusInput;
            searchboxEl.queryAutocomplete = originalQueryAutocomplete;
          });
    });

    suite('Animation', () => {
      test(
          'renders TicTac animation and stop/submit buttons when NTP searchbox ' +
              '(realbox) voice search coherence with live transcription is disabled',
          async () => {
            loadTimeData.overrideValues({
              voiceSearchCoherenceAnySearchboxExperimentEnabled: true,
              voiceSearchCoherenceSearchboxWithLiveTranscriptionEnabled: false,
            });
            await recreateApp();

            // Act: Open voice search overlay.
            openVoiceSearch();
            await microtasksFinished();

            // Assert: Dialog is open.
            const dialog = app.shadowRoot.querySelector('dialog');
            assertTrue(!!dialog);
            assertTrue(dialog.open);

            // Verify TicTac animation (search-animated-glow) IS rendered.
            const glow = app.shadowRoot.querySelector('search-animated-glow');
            assertTrue(!!glow);
            assertTrue(glow.coloredTicTacVoiceAnimationEnabled);
            assertEquals('', glow.transcript);
            assertFalse(glow.receivedSpeech);

            // Verify voice search element has correct properties.
            const voiceSearch =
                app.shadowRoot.querySelector('cr-composebox-voice-search');
            assertTrue(!!voiceSearch);
            assertFalse(voiceSearch.liveTranscriptEnabled);
            assertTrue(voiceSearch.submitStopButtonsEnabled);

            // Simulate transcript update and speech received events.
            voiceSearch.dispatchEvent(new CustomEvent('transcript-update', {
              detail: 'listening...',
            }));
            voiceSearch.dispatchEvent(new Event('speech-received'));
            await microtasksFinished();

            assertEquals('listening...', glow.transcript);
            assertTrue(glow.receivedSpeech);

            // Simulate clicking Stop button and verify dialog closes.
            $$<HTMLElement>(voiceSearch, '#stopButton')!.click();
            await microtasksFinished();

            // Verify the dialog is closed.
            assertFalse(dialog.open);
          });

      test(
          'renders both TicTac animation and live transcription with helper ' +
              'text when NTP Realbox voice search coherence is enabled',
          async () => {
            loadTimeData.overrideValues({
              voiceSearchCoherenceAnySearchboxExperimentEnabled: true,
              voiceSearchCoherenceSearchboxWithLiveTranscriptionEnabled: true,
              voiceSearchCoherenceRealboxAutoEndpointEnabled: true,
              voiceSearchCoherenceRealboxHelperTextEnabled: true,
            });
            await recreateApp();

            // Act: Open voice search overlay.
            openVoiceSearch();
            await microtasksFinished();

            // Assert: Dialog is open.
            const dialog = app.shadowRoot.querySelector('dialog');
            assertTrue(!!dialog);
            assertTrue(dialog.open);

            // Verify TicTac animation (search-animated-glow) is rendered
            // directly.
            const glow = app.shadowRoot.querySelector('search-animated-glow');
            assertTrue(!!glow);
            assertTrue(glow.coloredTicTacVoiceAnimationEnabled);

            // Verify voice search element has live transcript, auto endpoint,
            // helper text, and buttons enabled.
            const voiceSearch =
                app.shadowRoot.querySelector('cr-composebox-voice-search');
            assertTrue(!!voiceSearch);
            assertTrue(voiceSearch.liveTranscriptEnabled);
            assertTrue(voiceSearch.helperTextEnabled);
            assertTrue(voiceSearch.autosubmitEnabled);
            assertTrue(voiceSearch.submitStopButtonsEnabled);
            assertTrue(voiceSearch.audioWaveEnabled);

            const transcriptText = $$(voiceSearch, '#transcript-text');
            assertTrue(!!transcriptText);
            assertEquals(
                loadTimeData.getString('voiceListening'),
                transcriptText.textContent.trim());

            // Simulate transcript update and speech received events.
            voiceSearch.dispatchEvent(new CustomEvent('transcript-update', {
              detail: 'hello world',
            }));
            voiceSearch.dispatchEvent(new Event('speech-received'));
            await microtasksFinished();

            // Glow animation reflects transcript.
            assertEquals('hello world', glow.transcript);
            assertTrue(glow.receivedSpeech);
            const waveOverlay = glow.shadowRoot.querySelector<HTMLElement>(
                '#fullContainerOverlay')!;
            assertEquals('49px', window.getComputedStyle(waveOverlay).top);

            // Disable transitions to test immediate computed layout.
            dialog.style.transition = 'none';
            waveOverlay.style.setProperty('transition', 'none', 'important');

            // Simulate multiline transcript (3 lines) where voiceSearch moves
            // wave to 102px and expands dialog height to 214px, keeping bottom
            // actions padding at 16px.
            voiceSearch.toggleAttribute('has-multiline-transcript', true);
            voiceSearch.setAttribute('transcript-lines', '3');
            assertEquals('102px', window.getComputedStyle(waveOverlay).top);
            assertNear(
                214, parseFloat(window.getComputedStyle(dialog).height),
                LAYOUT_TOLERANCE_PX);
            assertEquals(
                '16px',
                window.getComputedStyle(voiceSearch)
                    .getPropertyValue('--voice-bottom-actions-bottom')
                    .trim());

            // Verify 7 lines expands dialog to 310px and wave to 198px.
            voiceSearch.setAttribute('transcript-lines', '7');
            assertEquals('198px', window.getComputedStyle(waveOverlay).top);
            assertNear(
                310, parseFloat(window.getComputedStyle(dialog).height),
                LAYOUT_TOLERANCE_PX);

            // Verify 2 lines expands dialog to 190px and wave to 78px.
            voiceSearch.setAttribute('transcript-lines', '2');
            assertEquals('78px', window.getComputedStyle(waveOverlay).top);
            assertNear(
                190, parseFloat(window.getComputedStyle(dialog).height),
                LAYOUT_TOLERANCE_PX);

            // Reverting multiline restores single-line dimensions.
            voiceSearch.removeAttribute('transcript-lines');
            voiceSearch.toggleAttribute('has-multiline-transcript', false);
            assertEquals('49px', window.getComputedStyle(waveOverlay).top);
            assertNear(
                168, parseFloat(window.getComputedStyle(dialog).height),
                LAYOUT_TOLERANCE_PX);
            assertEquals(
                '16px',
                window.getComputedStyle(voiceSearch)
                    .getPropertyValue('--voice-bottom-actions-bottom')
                    .trim());

            // Simulate clicking Stop button and verify dialog closes.
            $$<HTMLElement>(voiceSearch, '#stopButton')!.click();
            await microtasksFinished();

            // Verify the dialog is closed.
            assertFalse(dialog.open);
          });

      test(
          'renders wave and helper text without live transcription in ' +
              'wave-only arm',
          async () => {
            loadTimeData.overrideValues({
              voiceSearchCoherenceAnySearchboxExperimentEnabled: true,
              voiceSearchCoherenceSearchboxWithLiveTranscriptionEnabled: false,
              voiceSearchCoherenceRealboxAutoEndpointEnabled: false,
              voiceSearchCoherenceRealboxHelperTextEnabled: true,
            });
            await recreateApp();

            openVoiceSearch();
            await microtasksFinished();

            const dialog = app.shadowRoot.querySelector('dialog');
            assertTrue(!!dialog);
            assertTrue(dialog.open);

            // Wave is rendered.
            const glow = app.shadowRoot.querySelector('search-animated-glow');
            assertTrue(!!glow);

            const voiceSearch =
                app.shadowRoot.querySelector('cr-composebox-voice-search');
            assertTrue(!!voiceSearch);
            assertFalse(voiceSearch.liveTranscriptEnabled);
            assertTrue(voiceSearch.helperTextEnabled);
            assertFalse(voiceSearch.autosubmitEnabled);
            assertTrue(voiceSearch.audioWaveEnabled);

            // Helper text is rendered.
            const transcriptText = $$(voiceSearch, '#transcript-text');
            assertTrue(!!transcriptText);
            assertEquals(
                loadTimeData.getString('voiceListening'),
                transcriptText.textContent.trim());
          });

      test(
          'hides TicTac animation and updates searchbox state when ' +
              'voice search error occurs',
          async () => {
            loadTimeData.overrideValues({
              voiceSearchCoherenceAnySearchboxExperimentEnabled: true,
              voiceSearchCoherenceSearchboxWithLiveTranscriptionEnabled: false,
            });
            await recreateApp();

            // Act: Open voice search overlay.
            openVoiceSearch();
            await microtasksFinished();

            // Assert: Dialog is open and glow animation IS rendered.
            const dialog = app.shadowRoot.querySelector('dialog');
            assertTrue(!!dialog);
            assertTrue(dialog.open);
            assertTrue(!!app.shadowRoot.querySelector('search-animated-glow'));

            const voiceSearch =
                app.shadowRoot.querySelector('cr-composebox-voice-search');
            assertTrue(!!voiceSearch);

            // Simulate voice-search-error event from child.
            voiceSearch.dispatchEvent(new Event('voice-search-error'));
            await microtasksFinished();

            // Assert: error state is set.
            assertTrue(app.hasVoiceSearchError);

            // Verify TicTac animation (search-animated-glow) is REMOVED.
            assertFalse(!!app.shadowRoot.querySelector('search-animated-glow'));

            // Verify searchbox has error state and is not listening.
            const searchbox = app.shadowRoot.querySelector('ntp-searchbox');
            assertTrue(!!searchbox);
            assertTrue(searchbox.hasVoiceSearchError);
            assertFalse(searchbox.isListening);

            // Verify voice search mode remains active and dialog stays open
            // to allow the user to see the error message.
            assertTrue(searchbox.inVoiceSearchMode);
            assertTrue(dialog.open);

            // Simulate user dismissing the error overlay.
            voiceSearch.dispatchEvent(new Event('voice-search-cancel'));
            await microtasksFinished();

            // Verify all error states are properly reset upon closure.
            assertFalse(app.hasVoiceSearchError);
            assertFalse(searchbox.hasVoiceSearchError);
            assertFalse(dialog.open);
          });

      test(
          'handles voice-permission-changed event when NTP searchbox (realbox) ' +
              'voice search coherence is enabled',
          async () => {
            loadTimeData.overrideValues({
              voiceSearchCoherenceAnySearchboxExperimentEnabled: true,
              voiceSearchCoherenceSearchboxWithLiveTranscriptionEnabled: false,
            });
            await recreateApp();

            // Act: Open voice search overlay.
            openVoiceSearch();
            await microtasksFinished();

            const voiceSearch =
                app.shadowRoot.querySelector('cr-composebox-voice-search');
            assertTrue(!!voiceSearch);
            const glow = app.shadowRoot.querySelector('search-animated-glow');
            assertTrue(!!glow);

            // Simulate permission prompt opened.
            voiceSearch.dispatchEvent(
                new CustomEvent('voice-permission-changed', {
                  detail: {
                    isOpened: true,
                    height: 100,
                    width: 100,
                  },
                }));
            await microtasksFinished();

            assertFalse(glow.isListening);
            assertTrue(
                voiceSearch.classList.contains('permission-prompt-showing'));
            assertTrue(glow.classList.contains('permission-prompt-showing'));

            // Simulate permission prompt closed.
            voiceSearch.dispatchEvent(
                new CustomEvent('voice-permission-changed', {
                  detail: {
                    isOpened: false,
                    height: 0,
                    width: 0,
                  },
                }));
            await microtasksFinished();

            assertTrue(glow.isListening);
            assertFalse(
                voiceSearch.classList.contains('permission-prompt-showing'));
            assertFalse(glow.classList.contains('permission-prompt-showing'));
          });
    });

    suite('LiveTranscript', () => {
      test(
          'renders live transcript textarea and action buttons when NTP searchbox ' +
              '(realbox) voice search coherence with live transcription is enabled',
          async () => {
            loadTimeData.overrideValues({
              voiceSearchCoherenceAnySearchboxExperimentEnabled: true,
              voiceSearchCoherenceSearchboxWithLiveTranscriptionEnabled: true,
            });
            await recreateApp();

            // Act: Open voice search overlay.
            openVoiceSearch();
            await microtasksFinished();

            // Assert: Dialog is open.
            const dialog = app.shadowRoot.querySelector('dialog');
            assertTrue(!!dialog);
            assertTrue(dialog.open);

            // Verify TicTac animation (search-animated-glow) is NOT rendered.
            const glow = app.shadowRoot.querySelector('search-animated-glow');
            assertFalse(!!glow);

            // Verify voice search element has correct properties.
            const voiceSearch =
                app.shadowRoot.querySelector('cr-composebox-voice-search');
            assertTrue(!!voiceSearch);
            assertTrue(voiceSearch.liveTranscriptEnabled);
            assertTrue(voiceSearch.submitStopButtonsEnabled);
            assertFalse(voiceSearch.audioWaveEnabled);

            // Verify transcript text shows the listening placeholder in live
            // transcription mode.
            const transcriptText = $$(voiceSearch, '#transcript-text');
            assertTrue(!!transcriptText);
            assertEquals(
                loadTimeData.getString('voiceListening'),
                transcriptText.textContent.trim());

            // Verify shadow DOM structure contains both live transcript
            // textarea and bottom action buttons simultaneously.
            const bottomActions = $$(voiceSearch, '#bottomActions');
            assertTrue(!!bottomActions);
            assertFalse(bottomActions.classList.contains('hidden'));

            const stopButton = $$(voiceSearch, '#stopButton');
            assertTrue(!!stopButton);

            const submitButton = $$(voiceSearch, '#submitButton');
            assertTrue(!!submitButton);

            const inputArea = $$(voiceSearch, '#input');
            assertTrue(!!inputArea);

            // Standalone close button should not be rendered when action
            // buttons are active.
            const closeButton = $$(voiceSearch, '#closeButton');
            assertFalse(!!closeButton);
          });

      test(
          'With Transcript: updates live transcript textarea and handles stop',
          async () => {
            loadTimeData.overrideValues({
              voiceSearchCoherenceAnySearchboxExperimentEnabled: true,
              voiceSearchCoherenceSearchboxWithLiveTranscriptionEnabled: true,
            });
            await recreateApp();

            // Act: Open voice search overlay.
            openVoiceSearch();
            await microtasksFinished();

            const dialog = app.shadowRoot.querySelector('dialog');
            assertTrue(!!dialog);
            assertTrue(dialog.open);

            const voiceSearch =
                app.shadowRoot.querySelector('cr-composebox-voice-search');
            assertTrue(!!voiceSearch);

            // Simulate transcript update event from speech recognition.
            (voiceSearch as unknown as {
              transcript_: string,
              finalResult_: string,
            }).transcript_ = 'hello live voice query';
            (voiceSearch as unknown as {
              transcript_: string,
              finalResult_: string,
            }).finalResult_ = 'hello live voice query';
            voiceSearch.dispatchEvent(new CustomEvent('transcript-update', {
              detail: 'hello live voice query',
            }));
            await microtasksFinished();

            // Verify that the live transcript textarea displays the spoken
            // text.
            const inputArea = $$<HTMLElement>(voiceSearch, '#input');
            assertTrue(!!inputArea);
            assertEquals(
                'hello live voice query', inputArea.textContent?.trim());

            // Simulate clicking Stop button and verify dialog closes.
            $$<HTMLElement>(voiceSearch, '#stopButton')!.click();
            await microtasksFinished();

            // Verify the dialog is closed.
            assertFalse(dialog.open);
          });
    });
  });

  suite('VoiceSearchAndSpeechRecognition', () => {
    interface SpeechRecognitionAlternative {
      transcript: string;
      confidence: number;
    }

    interface SpeechRecognitionResult {
      isFinal: boolean;
      0: SpeechRecognitionAlternative;
    }

    interface SpeechRecognitionEvent {
      results: SpeechRecognitionResult[];
      resultIndex: number;
    }

    interface MockSpeechRecognitionErrorEvent {
      error: string;
    }

    interface WindowWithSpeech {
      webkitSpeechRecognition: unknown;
    }

    let originalSpeechRecognition: unknown;
    let mockSpeechRecognition: MockSpeechRecognition;
    let composeboxWindowProxy: TestMock<ComposeboxWindowProxy>;

    class MockSpeechRecognition {
      voiceSearchInProgress: boolean = false;
      onresult:
          ((this: MockSpeechRecognition,
            ev: SpeechRecognitionEvent) => void)|null = null;
      onend: (() => void)|null = null;
      onaudiostart:
          ((this: MockSpeechRecognition, ev: Event) => void)|null = null;
      onspeechstart:
          ((this: MockSpeechRecognition, ev: Event) => void)|null = null;
      onnomatch:
          ((this: MockSpeechRecognition, ev: Event) => void)|null = null;
      onerror:
          ((this: MockSpeechRecognition,
            ev: MockSpeechRecognitionErrorEvent) => void)|null = null;
      interimResults = true;
      continuous = false;

      constructor() {
        mockSpeechRecognition = this;
      }

      start() {
        this.voiceSearchInProgress = true;
      }

      stop() {
        this.voiceSearchInProgress = false;
      }

      abort() {
        this.voiceSearchInProgress = false;
        if (this.onend) {
          setTimeout(() => this.onend!(), 0);
        }
      }
    }

    setup(() => {
      const win = window as unknown as WindowWithSpeech;
      originalSpeechRecognition = win.webkitSpeechRecognition;
      win.webkitSpeechRecognition = MockSpeechRecognition;

      composeboxWindowProxy = installMock(ComposeboxWindowProxy);
      composeboxWindowProxy.setResultFor('hasWebkitSpeechRecognition', true);
      composeboxWindowProxy.setResultMapperFor(
          'createSpeechRecognition',
          () => new MockSpeechRecognition() as unknown as SpeechRecognition);
      composeboxWindowProxy.setResultMapperFor(
          'matchMedia', (query: string) => {
            return {
              matches: false,
              media: query,
              onchange: null,
              addListener: () => {},
              removeListener: () => {},
              addEventListener: () => {},
              removeEventListener: () => {},
              dispatchEvent: () => false,
            };
          });

      interface VoiceSearchStatic {
        activeRecognition_: unknown;
        pendingStartInstance_: unknown;
      }
      const vsClass = customElements.get('cr-composebox-voice-search') as
          unknown as VoiceSearchStatic;
      if (vsClass) {
        vsClass.activeRecognition_ = null;
        vsClass.pendingStartInstance_ = null;
      }

      // Use desktop speech recognition unless a test opts into Android's.
      loadTimeData.overrideValues({
        androidSpeechRecognition: false,
        googleBaseUrl: 'https://www.google.com/',
        googleSearchBaseUrl: 'https://www.google.com/',
      });
    });

    teardown(() => {
      const win = window as unknown as WindowWithSpeech;
      win.webkitSpeechRecognition = originalSpeechRecognition;

      ComposeboxWindowProxy.setInstance(new ComposeboxWindowProxy());

      interface VoiceSearchStatic {
        activeRecognition_: unknown;
        pendingStartInstance_: unknown;
      }
      const vsClass = customElements.get('cr-composebox-voice-search') as
          unknown as VoiceSearchStatic;
      if (vsClass) {
        vsClass.activeRecognition_ = null;
        vsClass.pendingStartInstance_ = null;
      }
    });

    function createResults(
        transcript: string, isFinal: boolean): SpeechRecognitionEvent {
      return {
        results: [{
          isFinal: isFinal,
          0: {
            transcript: transcript,
            confidence: isFinal ? 1.0 : 0.4,
          },
        }],
        resultIndex: 0,
      };
    }

    test(
        'autosubmitEnabled = true automatically submits the query upon ' +
            'voice recognition end',
        async () => {
          loadTimeData.overrideValues({
            googleBaseUrl: 'chrome://new-tab-page/',
            googleSearchBaseUrl: 'chrome://new-tab-page/',
            voiceSearchCoherenceAnySearchboxExperimentEnabled: true,
            voiceSearchCoherenceRealboxAutoEndpointEnabled: true,
          });
          await recreateApp();

          // Open voice search dialog.
          const searchbox = $$(app, '#searchbox');
          assertTrue(!!searchbox);
          searchbox.dispatchEvent(new Event('open-voice-search'));
          await microtasksFinished();

          const voiceSearch =
              app.shadowRoot.querySelector('cr-composebox-voice-search');
          assertTrue(!!voiceSearch);

          // Verify that autosubmitEnabled is true.
          assertTrue(voiceSearch.autosubmitEnabled);

          // Simulate speech recognition result (user speaks).
          const results = createResults('test query', /*isFinal=*/ true);
          mockSpeechRecognition.onresult!(results);
          await microtasksFinished();

          // Simulate speech recognition natural finish.
          mockSpeechRecognition.onend!();
          await microtasksFinished();

          // Verify that the query is submitted via navigation.
          assertEquals(1, windowProxy.getCallCount('navigate'));
          const navigatedUrl = windowProxy.getArgs('navigate')[0];
          assertEquals(
              'chrome://new-tab-page/search?q=test+query&gs_ivs=1&sourceid=chrome',
              navigatedUrl);
        });

    test(
        'clicking submit before any speech closes voice search and returns ' +
            'to the realbox',
        async () => {
          loadTimeData.overrideValues({
            voiceSearchCoherenceAnySearchboxExperimentEnabled: true,
          });
          await recreateApp();
          metrics = fakeMetricsPrivate();

          // Open voice search dialog.
          const searchbox = $$(app, '#searchbox');
          assertTrue(!!searchbox);
          searchbox.dispatchEvent(new Event('open-voice-search'));
          await microtasksFinished();

          const dialog = app.shadowRoot.querySelector<HTMLDialogElement>(
              '#voiceSearchDialog');
          assertTrue(!!dialog);
          assertTrue(dialog.open);
          const voiceSearch =
              app.shadowRoot.querySelector('cr-composebox-voice-search');
          assertTrue(!!voiceSearch);
          assertTrue(mockSpeechRecognition.voiceSearchInProgress);

          // Click the submit button without saying anything.
          const submitButton =
              voiceSearch.shadowRoot.querySelector('cr-composebox-submit');
          assertTrue(!!submitButton);
          assertFalse(submitButton.disabled);
          $$<HTMLElement>(submitButton, '#submitContainer')!.click();
          await microtasksFinished();

          // Voice search is closed, nothing is searched and the realbox is
          // showing again.
          assertFalse(mockSpeechRecognition.voiceSearchInProgress);
          assertFalse(dialog.open);
          assertFalse(!!app.shadowRoot.querySelector('#voiceSearchDialog'));
          assertEquals(0, windowProxy.getCallCount('navigate'));
          assertEquals(
              1,
              metrics.count(
                  'VoiceSearch.Action.NTP_REALBOX', 11 /* CANCELED_BY_USER */));
        });

    test(
        'keeps listening when Android speech recognition ends after an ' +
            'utterance',
        async () => {
          loadTimeData.overrideValues({
            googleBaseUrl: 'chrome://new-tab-page/',
            googleSearchBaseUrl: 'chrome://new-tab-page/',
            voiceSearchCoherenceAnySearchboxExperimentEnabled: true,
            voiceSearchCoherenceRealboxAutoEndpointEnabled: false,
            androidSpeechRecognition: true,
          });
          await recreateApp();

          // Open voice search dialog.
          const searchbox = $$(app, '#searchbox');
          assertTrue(!!searchbox);
          searchbox.dispatchEvent(new Event('open-voice-search'));
          await microtasksFinished();

          const voiceSearch =
              app.shadowRoot.querySelector('cr-composebox-voice-search');
          assertTrue(!!voiceSearch);
          assertTrue(voiceSearch.androidContinuousRecognitionEnabled);

          // Simulate speech recognition result (user speaks).
          mockSpeechRecognition.onresult!
              (createResults('test query', /*isFinal=*/ true));
          await microtasksFinished();

          // Android's recognizer ends its session after every utterance.
          mockSpeechRecognition.voiceSearchInProgress = false;
          mockSpeechRecognition.onend!();
          await microtasksFinished();

          // Like on desktop, voice search keeps listening instead of
          // submitting right away.
          assertTrue(mockSpeechRecognition.voiceSearchInProgress);
          assertEquals(0, windowProxy.getCallCount('navigate'));
          assertTrue(!!app.shadowRoot.querySelector('#voiceSearchDialog'));

          // The user keeps speaking, then submits.
          mockSpeechRecognition.onresult!
              (createResults('tomorrow', /*isFinal=*/ true));
          await voiceSearch.updateComplete;
          const submitButton =
              voiceSearch.shadowRoot.querySelector('#submitButton');
          assertTrue(!!submitButton);
          submitButton.dispatchEvent(new CustomEvent('submit-click'));
          await microtasksFinished();

          // Both utterances are submitted.
          assertEquals(1, windowProxy.getCallCount('navigate'));
          assertEquals(
              'chrome://new-tab-page/search?q=test+query+tomorrow&gs_ivs=1&sourceid=chrome',
              windowProxy.getArgs('navigate')[0]);
        });

    test(
        'force-submits query when voice recognition text exceeds 120 ' +
            'character limit and NTP searchbox (realbox) voice search ' +
            'coherence experiment is enabled',
        async () => {
          loadTimeData.overrideValues({
            googleBaseUrl: 'chrome://new-tab-page/',
            googleSearchBaseUrl: 'chrome://new-tab-page/',
            voiceSearchCoherenceAnySearchboxExperimentEnabled: true,
            voiceSearchCoherenceRealboxAutoEndpointEnabled: true,
          });
          await recreateApp();

          // Open voice search dialog.
          const searchbox = $$(app, '#searchbox');
          assertTrue(!!searchbox);
          searchbox.dispatchEvent(new Event('open-voice-search'));
          await microtasksFinished();

          const voiceSearch =
              app.shadowRoot.querySelector('cr-composebox-voice-search');
          assertTrue(!!voiceSearch);
          assertEquals(120, voiceSearch.queryLengthLimit);

          // Send an interim result within the limit (120 chars) and verify no
          // submit.
          const exactLimitTranscript = 'a'.repeat(120);
          mockSpeechRecognition.onresult!
              (createResults(exactLimitTranscript, /*isFinal=*/ false));
          await microtasksFinished();

          assertEquals(0, windowProxy.getCallCount('navigate'));

          // Construct a long transcript exceeding the limit (121 chars).
          const longTranscript = 'a'.repeat(121);
          mockSpeechRecognition.onresult!
              (createResults(longTranscript, /*isFinal=*/ false));
          await microtasksFinished();

          // Verify that the query is force-submitted via navigation.
          assertEquals(1, windowProxy.getCallCount('navigate'));
          const navigatedUrl = windowProxy.getArgs('navigate')[0];
          assertEquals(
              `chrome://new-tab-page/search?q=${
                  longTranscript}&gs_ivs=1&sourceid=chrome`,
              navigatedUrl);
        });

    test(
        'autoEndpoint enabled configures continuous speech recognition and ' +
            'idle timers',
        async () => {
          loadTimeData.overrideValues({
            voiceSearchCoherenceAnySearchboxExperimentEnabled: true,
            voiceSearchCoherenceRealboxAutoEndpointEnabled: true,
          });
          await recreateApp();

          windowProxy.resetResolver('setTimeout');
          windowProxy.reset();

          // Open voice search dialog.
          const searchbox = $$(app, '#searchbox');
          assertTrue(!!searchbox);
          searchbox.dispatchEvent(new Event('open-voice-search'));
          await app.updateComplete;
          await microtasksFinished();

          // Speech recognition should be continuous so that the frontend
          // controls endpoint timing via idleTimeout rather than webkit cutting
          // off immediately.
          assertTrue(mockSpeechRecognition.continuous);

          const voiceSearch =
              app.shadowRoot.querySelector<ComposeboxVoiceSearchElement>(
                  'cr-composebox-voice-search');
          assertTrue(!!voiceSearch);
          await voiceSearch.updateComplete;
          assertFalse(voiceSearch.dynamicTimeoutEnabled);
          // Only enabled where voice search uses Android's speech recognizer.
          assertFalse(voiceSearch.androidContinuousRecognitionEnabled);
          assertTrue(voiceSearch.autosubmitEnabled);
          assertEquals(3000, voiceSearch.idleTimeout);
          assertEquals(10000, voiceSearch.manualSubmitIdleTimeout);
        });

    test(
        'NTP Realbox voice search handles NO_MATCH error auto-close after ' +
            '24s',
        async () => {
          loadTimeData.overrideValues({
            googleBaseUrl: 'chrome://new-tab-page/',
            voiceSearchCoherenceAnySearchboxExperimentEnabled: true,
          });
          await recreateApp();

          // Open voice search dialog.
          const searchbox = $$(app, '#searchbox');
          assertTrue(!!searchbox);
          searchbox.dispatchEvent(new Event('open-voice-search'));
          await microtasksFinished();

          const voiceSearch =
              app.shadowRoot.querySelector<ComposeboxVoiceSearchElement>(
                  'cr-composebox-voice-search');
          assertTrue(!!voiceSearch);
          await voiceSearch.updateComplete;
          assertTrue(voiceSearch.hasErrorTimer);

          // Intercept window.setTimeout. The test might run in a bundled environment
          // where ComposeboxWindowProxy is duplicated, making the test's mock ineffective.
          let capturedCallback: Function | null = null;
          let capturedDelay: number = 0;
          const originalSetTimeout = window.setTimeout;
          try {
            window.setTimeout = (handler: TimerHandler, timeout?: number) => {
              if (timeout === 24000) {
                capturedCallback = handler as Function;
                capturedDelay = timeout;
                return 1; // Dummy timer ID
              }
              return originalSetTimeout.call(window, handler, timeout);
            };

            // Trigger `NO_MATCH` error on the specific component's recognition instance.
            const recognition = (voiceSearch as unknown as {
                                  voiceRecognition_: MockSpeechRecognition,
                                }).voiceRecognition_;
            recognition.onnomatch!(new Event('nomatch'));
          } finally {
            // Restore original setTimeout immediately.
            window.setTimeout = originalSetTimeout;
          }

          // Verify a 24s timer is set.
          const proxyArgs = composeboxWindowProxy.getArgs('setTimeout');
          if (proxyArgs.length > 0) {
            for (const args of proxyArgs) {
              if (args[1] === 24000) {
                capturedCallback = args[0] as Function;
                capturedDelay = args[1];
                break;
              }
            }
          }
          assertEquals(24000, capturedDelay);
          assertTrue(!!capturedCallback);

          // Verify dialog is still open.
          const dialog = app.shadowRoot.querySelector<HTMLDialogElement>(
              '#voiceSearchDialog');
          assertTrue(!!dialog);

          // Fire the timer callback.
          capturedCallback?.();
          await app.updateComplete;

          // Verify dialog is closed (removed from DOM).
          assertFalse(!!app.shadowRoot.querySelector('#voiceSearchDialog'));
        });

    test(
        'NTP Realbox voice search handles other errors auto-close after 9s',
        async () => {
          loadTimeData.overrideValues({
            googleBaseUrl: 'chrome://new-tab-page/',
            voiceSearchCoherenceAnySearchboxExperimentEnabled: true,
          });
          await recreateApp();

          // Open voice search dialog.
          const searchbox = $$(app, '#searchbox');
          assertTrue(!!searchbox);
          searchbox.dispatchEvent(new Event('open-voice-search'));
          await microtasksFinished();

          const voiceSearch =
              app.shadowRoot.querySelector<ComposeboxVoiceSearchElement>(
                  'cr-composebox-voice-search');
          assertTrue(!!voiceSearch);
          await voiceSearch.updateComplete;
          assertTrue(voiceSearch.hasErrorTimer);

          // Intercept window.setTimeout.
          let capturedCallback: Function | null = null;
          let capturedDelay: number = 0;
          const originalSetTimeout = window.setTimeout;
          try {
            window.setTimeout = (handler: TimerHandler, timeout?: number) => {
              if (timeout === 9000) {
                capturedCallback = handler as Function;
                capturedDelay = timeout;
                return 1; // Dummy timer ID
              }
              return originalSetTimeout.call(window, handler, timeout);
            };

            // Trigger network error on the specific component's recognition instance.
            const recognition = (voiceSearch as unknown as {
                                  voiceRecognition_: MockSpeechRecognition,
                                }).voiceRecognition_;
            recognition.onerror!({error: 'network'});
          } finally {
            // Restore original setTimeout immediately.
            window.setTimeout = originalSetTimeout;
          }

          // Verify a 9s timer is set.
          const proxyArgs = composeboxWindowProxy.getArgs('setTimeout');
          if (proxyArgs.length > 0) {
            for (const args of proxyArgs) {
              if (args[1] === 9000) {
                capturedCallback = args[0] as Function;
                capturedDelay = args[1];
                break;
              }
            }
          }
          assertEquals(9000, capturedDelay);
          assertTrue(!!capturedCallback);

          // Verify dialog is still open.
          const dialog = app.shadowRoot.querySelector<HTMLDialogElement>(
              '#voiceSearchDialog');
          assertTrue(!!dialog);

          // Fire the timer callback.
          capturedCallback?.();
          await app.updateComplete;

          // Verify dialog is closed (removed from DOM).
          assertFalse(!!app.shadowRoot.querySelector('#voiceSearchDialog'));
        });

    test('Activation via mic click with experiment enabled', async () => {
      loadTimeData.overrideValues({
        voiceSearchCoherenceAnySearchboxExperimentEnabled: true,
      });
      await recreateApp();

      metrics = fakeMetricsPrivate();

      // Act: Open voice search dialog.
      $$(app, '#searchbox')!.dispatchEvent(new Event('open-voice-search'));
      await microtasksFinished();

      const voiceSearch =
          app.shadowRoot.querySelector<ComposeboxVoiceSearchElement>(
              'cr-composebox-voice-search');
      assertTrue(!!voiceSearch);
      await voiceSearch.updateComplete;
      assertEquals('NTP_REALBOX', voiceSearch.metricSource);

      // Assert dual-logging (both new unified metrics and legacy NTP
      // metrics).
      assertEquals(
          1, metrics.count('VoiceSearch.Action', 0 /* ACTIVATED_BY_ICON */));
      assertEquals(
          1,
          metrics.count(
              'VoiceSearch.Action.NTP_REALBOX', 0 /* ACTIVATED_BY_ICON */));
      assertEquals(1, metrics.count(VOICE_ACTIONS_METRIC));
      assertEquals(
          1, metrics.count(VOICE_ACTIONS_METRIC, VoiceAction.ACTIVATE));
    });

    test(
        'Activation via keyboard shortcut with experiment enabled',
        async () => {
          loadTimeData.overrideValues({
            voiceSearchCoherenceAnySearchboxExperimentEnabled: true,
          });
          await recreateApp();

          metrics = fakeMetricsPrivate();

          // Act: Press shortcut keys.
          window.dispatchEvent(new KeyboardEvent('keydown', {
            ctrlKey: true,
            shiftKey: true,
            code: 'Period',
          }));
          await microtasksFinished();

          const voiceSearch =
              app.shadowRoot.querySelector<ComposeboxVoiceSearchElement>(
                  'cr-composebox-voice-search');
          assertTrue(!!voiceSearch);
          await voiceSearch.updateComplete;
          assertEquals('NTP_REALBOX', voiceSearch.metricSource);

          // Assert dual-logging (both new unified metrics and legacy NTP
          // metrics).
          assertEquals(
              1,
              metrics.count(
                  'VoiceSearch.Action', 1 /* ACTIVATED_BY_KEYBOARD */));
          assertEquals(
              1,
              metrics.count(
                  'VoiceSearch.Action.NTP_REALBOX',
                  1 /* ACTIVATED_BY_KEYBOARD */));
          assertEquals(1, metrics.count(VOICE_ACTIONS_METRIC));
          assertEquals(
              1,
              metrics.count(
                  VOICE_ACTIONS_METRIC, VoiceAction.ACTIVATE_KEYBOARD));
        });

    // TODO(crbug.com/527969922): Re-enable this test
    test.skip('Activation via mic click with experiment disabled', async () => {
      loadTimeData.overrideValues({
        voiceSearchCoherenceAnySearchboxExperimentEnabled: false,
        voiceSearchCoherenceSearchboxWithLiveTranscriptionEnabled: false,
      });
      await recreateApp();

      metrics = fakeMetricsPrivate();

      // Act: Open voice search dialog.
      $$(app, '#searchbox')!.dispatchEvent(new Event('open-voice-search'));
      await microtasksFinished();

      // Assert: Logs original legacy metrics, does NOT log new metrics.
      assertEquals(1, metrics.count(VOICE_ACTIONS_METRIC));
      assertEquals(
          1, metrics.count(VOICE_ACTIONS_METRIC, VoiceAction.ACTIVATE));
      assertEquals(0, metrics.count('VoiceSearch.Action'));
      assertEquals(0, metrics.count('VoiceSearch.Action.NTP_REALBOX'));
    });

    // TODO(crbug.com/527969922): Re-enable this test
    test.skip(
        'Activation via keyboard shortcut with experiment disabled',
        async () => {
          loadTimeData.overrideValues({
            voiceSearchCoherenceAnySearchboxExperimentEnabled: false,
            voiceSearchCoherenceSearchboxWithLiveTranscriptionEnabled: false,
          });
          await recreateApp();

          metrics = fakeMetricsPrivate();

          // Act: Press shortcut keys.
          window.dispatchEvent(new KeyboardEvent('keydown', {
            ctrlKey: true,
            shiftKey: true,
            code: 'Period',
          }));
          await microtasksFinished();

          // Assert: Logs original legacy metrics, does NOT log new metrics.
          assertEquals(1, metrics.count(VOICE_ACTIONS_METRIC));
          assertEquals(
              1,
              metrics.count(
                  VOICE_ACTIONS_METRIC, VoiceAction.ACTIVATE_KEYBOARD));
          assertEquals(0, metrics.count('VoiceSearch.Action'));
          assertEquals(0, metrics.count('VoiceSearch.Action.NTP_REALBOX'));
        });

    test(
        'QUERY_SUBMITTED does not log legacy NewTabPage.VoiceActions when experiment enabled',
        async () => {
          loadTimeData.overrideValues({
            voiceSearchCoherenceAnySearchboxExperimentEnabled: true,
          });
          await recreateApp();

          metrics = fakeMetricsPrivate();

          const searchbox = $$(app, '#searchbox')!;
          searchbox.dispatchEvent(new CustomEvent('open-composebox', {
            detail: {text: '', files: []},
          }));
          await microtasksFinished();

          const composebox = app.shadowRoot.querySelector('ntp-composebox');
          assertTrue(!!composebox);
          composebox.dispatchEvent(new CustomEvent(
              'voice-search-action',
              {detail: {value: VoiceAction.QUERY_SUBMITTED}}));
          await microtasksFinished();

          // Assert: Legacy classic histogram NewTabPage.VoiceActions does NOT
          // log QUERY_SUBMITTED (enum value 1) due to early return.
          assertEquals(
              0,
              metrics.count(
                  VOICE_ACTIONS_METRIC, VoiceAction.QUERY_SUBMITTED));
        });

    // TODO(crbug.com/527969922): Re-enable this test
    test.skip(
        'QUERY_SUBMITTED logs legacy NewTabPage.VoiceActions when experiment disabled',
        async () => {
          loadTimeData.overrideValues({
            composeboxSource: 'NTP_REALBOX',
            voiceSearchCoherenceAnySearchboxExperimentEnabled: false,
            voiceSearchCoherenceSearchboxWithLiveTranscriptionEnabled: false,
            voiceSearchCoherenceComposeboxesEnabled: false,
          });
          await recreateApp();

          metrics = fakeMetricsPrivate();

          const searchbox = $$(app, '#searchbox')!;
          searchbox.dispatchEvent(new CustomEvent('open-composebox', {
            detail: {text: '', files: []},
          }));
          await microtasksFinished();

          const composebox = app.shadowRoot.querySelector('ntp-composebox');
          assertTrue(!!composebox);
          composebox.dispatchEvent(new CustomEvent(
              'voice-search-action',
              {detail: {value: VoiceAction.QUERY_SUBMITTED}}));
          await microtasksFinished();

          // Assert: Legacy classic histogram NewTabPage.VoiceActions logs
          // QUERY_SUBMITTED (enum value 1).
          assertEquals(1, metrics.count(VOICE_ACTIONS_METRIC));
          assertEquals(
              1,
              metrics.count(
                  VOICE_ACTIONS_METRIC, VoiceAction.QUERY_SUBMITTED));

          // Assert: New unified histograms are NOT logged when experiment is
          // disabled.
          assertEquals(0, metrics.count('VoiceSearch.Action'));
          assertEquals(0, metrics.count('VoiceSearch.Action.NTP_REALBOX'));
        });
  });

  suite('EnergyEffectVariant', () => {
    const cases: Array<{
      variant: string,
      expectedBorderColor: string,
      expectedShadow?: string,
    }> =
        [
          {
            variant: 'energy-effect-original',
            expectedBorderColor: 'rgb(218, 220, 224)',
            expectedShadow: 'rgba(60, 64, 67, 0.12) 0px 4px 18px -2px',
          },
          {
            variant: 'energy-effect-darker-shadow',
            expectedBorderColor: 'rgb(218, 220, 224)',
            expectedShadow: 'rgba(60, 64, 67, 0.2) 0px 4px 18px -2px',
          },
          {
            variant: 'pre-energy-effect-with-border',
            expectedBorderColor: 'rgb(204, 207, 217)',
          },
          {
            variant: 'energy-effect-fusebox',
            expectedBorderColor: 'rgb(218, 220, 224)',
            expectedShadow: 'rgba(60, 64, 67, 0.16) 0px 2px 6px 0px',
          },
        ];

    cases.forEach(({variant, expectedBorderColor, expectedShadow}) => {
      test(`reflects ${variant} and applies shared CSS values`, async () => {
        loadTimeData.overrideValues({
          ntpRealboxNextEnabled: true,
          energyEffectEnabled: true,
          energyEffectVariant: variant,
        });
        await recreateApp();
        app.style.setProperty(
            '--color-searchbox-shadow', 'rgba(32, 33, 36, 0.28)');
        assertEquals(variant, app.getAttribute('energy-effect-variant_'));

        const searchbox = $$(app, '#searchbox') as NtpSearchboxElement;
        assertTrue(!!searchbox);
        searchbox.dispatchEvent(new CustomEvent('open-composebox', {
          detail: {text: '', files: []},
        }));
        await microtasksFinished();

        const composebox = $$(app, '#composebox') as NtpComposeboxElement;
        assertTrue(!!composebox);

        assertEquals(
            expectedBorderColor,
            getComputedStyle(searchbox.$.inputWrapper, '::after').borderColor);
        assertEquals(
            expectedBorderColor,
            getComputedStyle(composebox, '::after').borderColor);
        if (expectedShadow) {
          assertStyle(searchbox.$.inputWrapper, 'box-shadow', expectedShadow);
          assertStyle(composebox.$.composebox, 'box-shadow', expectedShadow);
        } else {
          const defaultShadow =
              getComputedStyle(searchbox.$.inputWrapper).boxShadow;
          assertNotEquals('none', defaultShadow);
          assertStyle(composebox.$.composebox, 'box-shadow', defaultShadow);
        }
      });
    });
  });

  suite('WidgetPlatform', () => {
    let origFocusModeEnabled: boolean;
    let origModulesEnabled: boolean;
    let origBrowserPromosEnabled: boolean;
    let origShortcutsEnabled: boolean;
    let origNtpRealboxNextEnabled: boolean;
    let origNtpNextFeaturesEnabled: boolean;
    let origActionChipsEnabled: boolean;
    let origSearchboxShowComposebox: boolean;
    let origComposeboxRealboxOutsideClick: boolean;
    let widgetPlatformHandler: TestMock<WidgetPlatformPageHandlerRemote>;
    let widgetPlatformCallbackRouterRemote: WidgetPlatformPageRemote;

    suiteSetup(() => {
      origFocusModeEnabled = loadTimeData.valueExists('focusModeEnabled') ?
          loadTimeData.getBoolean('focusModeEnabled') :
          false;
      origModulesEnabled = loadTimeData.getBoolean('modulesEnabled');
      origBrowserPromosEnabled =
          loadTimeData.getBoolean('browserPromosEnabled');
      origShortcutsEnabled = loadTimeData.getBoolean('shortcutsEnabled');
      origNtpRealboxNextEnabled =
          loadTimeData.getBoolean('ntpRealboxNextEnabled');
      origNtpNextFeaturesEnabled =
          loadTimeData.getBoolean('ntpNextFeaturesEnabled');
      origActionChipsEnabled = loadTimeData.getBoolean('actionChipsEnabled');
      origSearchboxShowComposebox =
          loadTimeData.getBoolean('searchboxShowComposebox');
      origComposeboxRealboxOutsideClick =
          loadTimeData.getBoolean('composeboxRealboxOutsideClick');
    });

    function createPresetDetails(id: string, label: string): PresetDetails {
      return {
        id,
        label,
        description: `${label} description`,
        onboardingThumbnailUrl: `chrome://new-tab-page/${id}.png`,
        edited: false,
        sidePanelDescription: `${label} side panel description`,
      };
    }

    function createDefaultPresetDetails(): PresetDetails[] {
      return [
        createPresetDetails('classic', 'Classic preset'),
        createPresetDetails('productivity', 'Productivity preset'),
      ];
    }

    async function createOnboardingApp(
        overrides: Record<string, boolean> = {},
        presetDetails: PresetDetails[]|null = createDefaultPresetDetails()) {
      loadTimeData.overrideValues({
        widgetPlatformEnabled: true,
        modulesEnabled: true,
        ...overrides,
      });
      await recreateApp();
      if (presetDetails !== null) {
        widgetPlatformCallbackRouterRemote.setWidgetPresetDetails(
            presetDetails);
        await widgetPlatformCallbackRouterRemote.$.flushForTesting();
        await microtasksFinished();
      }
    }

    async function pushWidgetPlatformState(
        activePresetId: string|null, previewing: boolean) {
      widgetPlatformCallbackRouterRemote.setWidgetPlatformState({
        activePresetId,
        layout: [],
        previewing,
        browseWidgetsDismissed: false,
      });
      await widgetPlatformCallbackRouterRemote.$.flushForTesting();
      await microtasksFinished();
    }

    function getOnboardingBanner(): OnboardingBannerElement|null {
      return app.shadowRoot.querySelector<OnboardingBannerElement>(
          'ntp-onboarding-banner');
    }

    function isOnboardingBannerShown(): boolean {
      const banner = getOnboardingBanner();
      return !!banner && banner.hasAttribute('shown') &&
          !!banner.shadowRoot.querySelector('#container');
    }

    setup(() => {
      widgetPlatformHandler =
          installMock(WidgetPlatformPageHandlerRemote, mock => {
            const {instance, remote} =
                widgetPlatformProxyFactory.createForTest(mock);
            widgetPlatformProxyFactory.setInstance(instance);
            widgetPlatformCallbackRouterRemote = remote;
          });
      WidgetPlatformProxy.resetInstanceForTesting();
      moduleRegistry.setResultFor(
          'initializeWidgetPlatformModules', moduleResolver.promise);
    });
    teardown(() => {
      WidgetPlatformProxy.resetInstanceForTesting();
      loadTimeData.overrideValues({
        widgetPlatformEnabled: false,
        focusModeEnabled: origFocusModeEnabled,
        browseWidgetsDismissed: false,
        modulesEnabled: origModulesEnabled,
        browserPromosEnabled: origBrowserPromosEnabled,
        shortcutsEnabled: origShortcutsEnabled,
        ntpRealboxNextEnabled: origNtpRealboxNextEnabled,
        ntpNextFeaturesEnabled: origNtpNextFeaturesEnabled,
        actionChipsEnabled: origActionChipsEnabled,
        searchboxShowComposebox: origSearchboxShowComposebox,
        composeboxRealboxOutsideClick: origComposeboxRealboxOutsideClick,
      });
    });

    test(
        'preset chip is not rendered when widgetPlatformEnabled is false',
        async () => {
          loadTimeData.overrideValues({
            widgetPlatformEnabled: false,
          });
          await recreateApp();

          assertFalse(!!app.shadowRoot.querySelector('ntp-preset-chip'));
          assertEquals(
              0,
              widgetPlatformHandler.getCallCount('updateWidgetPlatformState'));
          assertEquals(
              0, widgetPlatformHandler.getCallCount('updatePresetDetails'));
        });

    test(
        'preset chip is rendered when widgetPlatformEnabled is true',
        async () => {
          loadTimeData.overrideValues({
            widgetPlatformEnabled: true,
          });
          await recreateApp();

          const presetChip = app.shadowRoot.querySelector('ntp-preset-chip');
          assertTrue(!!presetChip);
          assertFalse(presetChip.hasAttribute('show-background-image'));
          assertTrue(
              presetChip.shadowRoot.querySelector<HTMLElement>(
                  '#presetButton')!.hidden);
          assertEquals(
              1,
              widgetPlatformHandler.getCallCount('updateWidgetPlatformState'));
        });

    test(
        'preset chip receives show-background-image when theme has ' +
            'background image',
        async () => {
          loadTimeData.overrideValues({
            widgetPlatformEnabled: true,
          });
          await recreateApp();

          const theme = createTheme({isDark: true});
          theme.backgroundImage = createBackgroundImage('https://foo.com');
          callbackRouterRemote.setTheme(theme);
          await callbackRouterRemote.$.flushForTesting();
          await microtasksFinished();

          const presetChip = app.shadowRoot.querySelector('ntp-preset-chip');
          assertTrue(!!presetChip);
          assertTrue(presetChip.hasAttribute('show-background-image'));
        });

    test(
        'preset chip help bubble anchor unregisters when searchbox scrim ' +
            'toggles',
        async () => {
          loadTimeData.overrideValues({
            widgetPlatformEnabled: true,
            ntpRealboxNextEnabled: true,
          });
          await recreateApp();

          assertTrue(app.canShowHelpBubble(WIDGET_PRESETS_CHIP_ELEMENT_ID));

          const searchboxContainer =
              app.shadowRoot.querySelector('#searchboxContainer');
          assertTrue(!!searchboxContainer);
          searchboxContainer.dispatchEvent(new FocusEvent('focusin'));
          await microtasksFinished();
          assertFalse(app.canShowHelpBubble(WIDGET_PRESETS_CHIP_ELEMENT_ID));

          searchboxContainer.dispatchEvent(new FocusEvent('focusout'));
          await microtasksFinished();
          assertTrue(app.canShowHelpBubble(WIDGET_PRESETS_CHIP_ELEMENT_ID));
        });

    test(
        'preset chip and modules share a single updateWidgetPlatformState call',
        async () => {
          loadTimeData.overrideValues({
            widgetPlatformEnabled: true,
            modulesEnabled: true,
          });
          handler.setResultFor('getModulesIdNames', {data: []});
          moduleRegistry.setResultFor('initializeWidgetPlatformModules', []);
          await recreateApp();

          assertTrue(!!app.shadowRoot.querySelector('ntp-preset-chip'));
          assertTrue(!!app.shadowRoot.querySelector('ntp-modules'));
          assertEquals(
              1,
              widgetPlatformHandler.getCallCount('updateWidgetPlatformState'));
          assertEquals(
              1, widgetPlatformHandler.getCallCount('updatePresetDetails'));
        });

    test(
        'preset chip manage-presets-click opens Customize Chrome presets ' +
            'section',
        async () => {
          loadTimeData.overrideValues({
            widgetPlatformEnabled: true,
          });
          await recreateApp();

          const presetChip = app.shadowRoot.querySelector('ntp-preset-chip');
          assertTrue(!!presetChip);
          presetChip.dispatchEvent(new Event('manage-presets-click'));

          assertEquals(
              1,
              customizeButtonsHandler.getCallCount(
                  'setCustomizeChromeSidePanelVisible'));
          assertDeepEquals(
              [
                true,
                CustomizeChromeSection.kPresets,
                SidePanelOpenTrigger.kNewTabPage,
              ],
              customizeButtonsHandler.getArgs(
                  'setCustomizeChromeSidePanelVisible')[0]);
          assertEquals(0, metrics.count('NewTabPage.CustomizeChromeOpened'));
        });

    test(
        'focus mode toggle is not rendered when widgetPlatformEnabled is false',
        async () => {
          loadTimeData.overrideValues({
            widgetPlatformEnabled: false,
          });
          await recreateApp();

          assertFalse(!!app.shadowRoot.querySelector('ntp-focus-mode-toggle'));
        });

    test(
        'focus mode toggle is rendered when widgetPlatformEnabled is true',
        async () => {
          loadTimeData.overrideValues({
            widgetPlatformEnabled: true,
          });
          await recreateApp();

          const toggle = app.shadowRoot.querySelector<FocusModeToggleElement>(
              'ntp-focus-mode-toggle');
          assertTrue(!!toggle);
          assertFalse(toggle.focusMode);
          assertFalse(toggle.hasAttribute('focus-mode'));
          assertFalse(toggle.hasAttribute('show-background-image'));
        });

    test(
        'focus mode toggle receives show-background-image when theme has ' +
            'background image',
        async () => {
          loadTimeData.overrideValues({
            widgetPlatformEnabled: true,
          });
          await recreateApp();

          const theme = createTheme({isDark: true});
          theme.backgroundImage = createBackgroundImage('https://foo.com');
          callbackRouterRemote.setTheme(theme);
          await callbackRouterRemote.$.flushForTesting();
          await microtasksFinished();

          const toggle = app.shadowRoot.querySelector('ntp-focus-mode-toggle');
          assertTrue(!!toggle);
          assertTrue(toggle.hasAttribute('show-background-image'));
        });

    test(
        'switching to focus mode removes widgets and switching back ' +
            'restores widgets',
        async () => {
          loadTimeData.overrideValues({
            widgetPlatformEnabled: true,
            modulesEnabled: true,
          });
          await recreateApp();

          const modules = app.shadowRoot.querySelector<HTMLElement>('#modules');
          assertTrue(!!modules);
          modules.dispatchEvent(new CustomEvent('modules-loaded', {detail: 1}));
          await microtasksFinished();

          assertNotStyle(modules, 'display', 'none');

          const toggle = app.shadowRoot.querySelector<FocusModeToggleElement>(
              'ntp-focus-mode-toggle');
          assertTrue(!!toggle);
          toggle.shadowRoot.querySelector<HTMLButtonElement>(
                               '#focusButton')!.click();
          await microtasksFinished();

          assertTrue(toggle.focusMode);
          assertStyle(modules, 'display', 'none');

          toggle.shadowRoot.querySelector<HTMLButtonElement>(
                               '#startButton')!.click();
          await microtasksFinished();

          assertFalse(toggle.focusMode);
          assertNotStyle(modules, 'display', 'none');
        });

    test('focus mode suppresses individual promos', async () => {
      loadTimeData.overrideValues({
        widgetPlatformEnabled: true,
        modulesEnabled: true,
        browserPromosEnabled: true,
      });
      ntpPromoHandler.browserPromoTypeResponse =
          Promise.resolve({type: BrowserPromoType.kSimple});
      await recreateApp();
      await pushWidgetPlatformState('classic', /*previewing=*/ false);

      const modules = app.shadowRoot.querySelector('#modules');
      assertTrue(!!modules);
      modules.dispatchEvent(new CustomEvent('modules-loaded', {detail: 0}));
      await microtasksFinished();

      assertTrue(!!app.shadowRoot.querySelector('individual-promos'));

      const toggle = app.shadowRoot.querySelector<FocusModeToggleElement>(
          'ntp-focus-mode-toggle');
      assertTrue(!!toggle);
      toggle.shadowRoot.querySelector<HTMLButtonElement>(
                           '#focusButton')!.click();
      await microtasksFinished();

      assertTrue(toggle.focusMode);
      assertFalse(!!app.shadowRoot.querySelector('individual-promos'));

      toggle.shadowRoot.querySelector<HTMLButtonElement>(
                           '#startButton')!.click();
      await microtasksFinished();

      assertFalse(toggle.focusMode);
      assertTrue(!!app.shadowRoot.querySelector('individual-promos'));
    });

    test(
        'focus mode toggle stacks above steady-state searchbox and drops ' +
            'behind scrim',
        async () => {
          loadTimeData.overrideValues({
            widgetPlatformEnabled: true,
            ntpRealboxNextEnabled: true,
          });
          await recreateApp();

          const toggle = app.shadowRoot.querySelector('ntp-focus-mode-toggle');
          assertTrue(!!toggle);
          assertEquals('45', getComputedStyle(toggle).zIndex);

          const searchboxContainer =
              app.shadowRoot.querySelector('#searchboxContainer');
          assertTrue(!!searchboxContainer);
          searchboxContainer.dispatchEvent(new FocusEvent('focusin'));
          await microtasksFinished();

          assertTrue(app.hasAttribute('show-scrim_'));
          assertEquals('0', getComputedStyle(toggle).zIndex);

          searchboxContainer.dispatchEvent(new FocusEvent('focusout'));
          await microtasksFinished();

          assertFalse(app.hasAttribute('show-scrim_'));
          assertEquals('45', getComputedStyle(toggle).zIndex);
        });

    test(
        'focus mode toggle stays above unfocused composebox after scrim closes',
        async () => {
          loadTimeData.overrideValues({
            widgetPlatformEnabled: true,
            ntpRealboxNextEnabled: true,
            searchboxShowComposebox: true,
            composeboxRealboxOutsideClick: true,
          });
          await recreateApp();

          const toggle = app.shadowRoot.querySelector('ntp-focus-mode-toggle');
          assertTrue(!!toggle);
          assertEquals('45', getComputedStyle(toggle).zIndex);

          const searchbox = $$(app, '#searchbox');
          assertTrue(!!searchbox);
          searchbox.dispatchEvent(new CustomEvent(
              'open-composebox', {detail: {text: 'draft', files: []}}));
          await microtasksFinished();
          const composebox =
              app.shadowRoot.querySelector<NtpComposeboxElement>('#composebox');
          assertTrue(!!composebox);
          await composebox.updateComplete;

          assertTrue(app.hasAttribute('show-composebox_'));
          assertTrue(app.hasAttribute('show-scrim_'));
          assertEquals('0', getComputedStyle(toggle).zIndex);

          composebox.getInputElement().inputElement.blur();
          getScrim()!.click();
          await microtasksFinished();

          assertTrue(app.hasAttribute('show-composebox_'));
          assertFalse(app.hasAttribute('show-scrim_'));
          assertEquals('45', getComputedStyle(toggle).zIndex);

          app.shadowRoot.getElementById('searchboxContainer')!.dispatchEvent(
              new FocusEvent('focusin', {bubbles: true}));
          await microtasksFinished();

          assertTrue(app.hasAttribute('show-scrim_'));
          assertEquals('0', getComputedStyle(toggle).zIndex);
        });

    test(
        'focus mode shifts logo, searchbox, action chips, and shortcuts up ' +
            'by 12px',
        async () => {
          loadTimeData.overrideValues({
            widgetPlatformEnabled: true,
            shortcutsEnabled: true,
            ntpRealboxNextEnabled: true,
            ntpNextFeaturesEnabled: true,
            actionChipsEnabled: true,
            searchboxShowComposebox: true,
          });
          installMock(ActionChipsHandlerRemote, mock => {
            actionChipsProxyFactory.setInstance(
                actionChipsProxyFactory.createForTest(mock).instance);
          });
          document.documentElement.style.setProperty(
              '--cr-animations-disabled', '1');
          try {
            await recreateApp();

            const logo = app.$.logo;
            const searchboxContainer =
                app.shadowRoot.querySelector('#searchboxContainer')!;
            const actionChips =
                app.shadowRoot.querySelector('ntp-action-chips')!;
            const mostVisited = app.shadowRoot.querySelector('#mostVisited')!;
            assertTrue(!!searchboxContainer);
            assertTrue(!!actionChips);
            assertTrue(!!mostVisited);

            const shiftedElements =
                [logo, searchboxContainer, actionChips, mostVisited];
            for (const el of shiftedElements) {
              assertEquals('none', getComputedStyle(el).translate);
            }

            const toggle = app.shadowRoot.querySelector<FocusModeToggleElement>(
                'ntp-focus-mode-toggle');
            assertTrue(!!toggle);
            toggle.shadowRoot.querySelector<HTMLButtonElement>(
                                 '#focusButton')!.click();
            await microtasksFinished();

            assertTrue(app.hasAttribute('focus-mode-enabled_'));
            for (const el of shiftedElements) {
              assertEquals('0px -12px', getComputedStyle(el).translate);
            }

            toggle.shadowRoot.querySelector<HTMLButtonElement>(
                                 '#startButton')!.click();
            await microtasksFinished();

            assertFalse(app.hasAttribute('focus-mode-enabled_'));
            for (const el of shiftedElements) {
              assertEquals('none', getComputedStyle(el).translate);
            }
          } finally {
            document.documentElement.style.removeProperty(
                '--cr-animations-disabled');
          }
        });

    test('toggling focus mode notifies page handler', async () => {
      loadTimeData.overrideValues({
        widgetPlatformEnabled: true,
      });
      await recreateApp();

      const toggle = app.shadowRoot.querySelector<FocusModeToggleElement>(
          'ntp-focus-mode-toggle');
      assertTrue(!!toggle);

      toggle.shadowRoot.querySelector<HTMLButtonElement>(
                           '#focusButton')!.click();
      await microtasksFinished();
      assertEquals(
          true, await widgetPlatformHandler.whenCalled('setFocusModeEnabled'));

      toggle.shadowRoot.querySelector<HTMLButtonElement>(
                           '#startButton')!.click();
      await microtasksFinished();

      assertDeepEquals(
          [true, false], widgetPlatformHandler.getArgs('setFocusModeEnabled'));
    });

    test(
        'initializes in focus mode when widgetPlatformEnabled and ' +
            'focusModeEnabled are true',
        async () => {
          loadTimeData.overrideValues({
            widgetPlatformEnabled: true,
            focusModeEnabled: true,
            modulesEnabled: true,
            browserPromosEnabled: true,
          });
          ntpPromoHandler.browserPromoTypeResponse =
              Promise.resolve({type: BrowserPromoType.kSimple});
          document.documentElement.style.setProperty(
              '--cr-animations-disabled', '1');
          try {
            assertEquals(
                0,
                widgetPlatformHandler.getCallCount('updateFocusModeEnabled'));
            await recreateApp();

            const modules =
                app.shadowRoot.querySelector<HTMLElement>('#modules');
            assertTrue(!!modules);
            modules.dispatchEvent(
                new CustomEvent('modules-loaded', {detail: 1}));
            await microtasksFinished();

            const toggle = app.shadowRoot.querySelector<FocusModeToggleElement>(
                'ntp-focus-mode-toggle');
            assertTrue(!!toggle);
            assertTrue(toggle.focusMode);
            assertStyle(modules, 'display', 'none');
            assertFalse(!!app.shadowRoot.querySelector('individual-promos'));
            assertEquals('0px -12px', getComputedStyle(app.$.logo).translate);
            assertEquals(
                1,
                widgetPlatformHandler.getCallCount('updateFocusModeEnabled'));
          } finally {
            document.documentElement.style.removeProperty(
                '--cr-animations-disabled');
          }
        });

    test(
        'stays in start mode and ignores sync when widgetPlatformEnabled is ' +
            'false',
        async () => {
          loadTimeData.overrideValues({
            widgetPlatformEnabled: false,
            focusModeEnabled: true,
          });
          assertEquals(
              0, widgetPlatformHandler.getCallCount('updateFocusModeEnabled'));
          await recreateApp();

          assertFalse(app.hasAttribute('focus-mode-enabled_'));
          assertEquals(
              0, widgetPlatformHandler.getCallCount('updateFocusModeEnabled'));

          widgetPlatformCallbackRouterRemote.setFocusModeEnabled(true);
          await widgetPlatformCallbackRouterRemote.$.flushForTesting();
          await microtasksFinished();

          assertFalse(app.hasAttribute('focus-mode-enabled_'));
        });

    test(
        'updates focus mode when page callback router sends ' +
            'setFocusModeEnabled',
        async () => {
          loadTimeData.overrideValues({
            widgetPlatformEnabled: true,
            modulesEnabled: true,
          });
          await recreateApp();

          const modules = app.shadowRoot.querySelector<HTMLElement>('#modules');
          assertTrue(!!modules);
          modules.dispatchEvent(new CustomEvent('modules-loaded', {detail: 1}));
          await microtasksFinished();
          assertNotStyle(modules, 'display', 'none');

          const toggle = app.shadowRoot.querySelector<FocusModeToggleElement>(
              'ntp-focus-mode-toggle');
          assertTrue(!!toggle);
          assertFalse(toggle.focusMode);

          widgetPlatformCallbackRouterRemote.setFocusModeEnabled(true);
          await widgetPlatformCallbackRouterRemote.$.flushForTesting();
          await microtasksFinished();

          assertTrue(toggle.focusMode);
          assertStyle(modules, 'display', 'none');

          widgetPlatformCallbackRouterRemote.setFocusModeEnabled(false);
          await widgetPlatformCallbackRouterRemote.$.flushForTesting();
          await microtasksFinished();

          assertFalse(toggle.focusMode);
          assertNotStyle(modules, 'display', 'none');
        });

    function parseTranslateY(value: unknown): number {
      assertEquals('string', typeof value);
      const parts = (value as string).trim().split(/\s+/);
      return parseFloat(parts[1] ?? parts[0]!);
    }

    function getTranslateTransition(el: HTMLElement): CSSTransition|undefined {
      return el.getAnimations().find((anim): anim is CSSTransition => {
        return anim instanceof CSSTransition &&
            anim.transitionProperty === 'translate';
      });
    }

    async function setupScrolledWidgetPlatformApp() {
      loadTimeData.overrideValues({
        widgetPlatformEnabled: true,
        modulesEnabled: true,
        shortcutsEnabled: true,
      });
      await recreateApp();

      const modules = app.shadowRoot.querySelector<HTMLElement>('#modules');
      assertTrue(!!modules);
      modules.dispatchEvent(new CustomEvent('modules-loaded', {detail: 1}));
      await microtasksFinished();

      modules.style.minHeight = '2000px';
      app.$.rhsContent.scrollTop = 200;
      assertNear(200, app.$.rhsContent.scrollTop, 1);
    }

    test(
        'animates NTP contents when enabling focus mode while scrolled down',
        async () => {
          document.documentElement.style.setProperty(
              '--cr-animations-disabled', '0');
          try {
            await setupScrolledWidgetPlatformApp();

            const toggle = app.shadowRoot.querySelector<FocusModeToggleElement>(
                'ntp-focus-mode-toggle');
            assertTrue(!!toggle);
            toggle.shadowRoot.querySelector<HTMLButtonElement>(
                                 '#focusButton')!.click();
            await microtasksFinished();

            assertEquals(0, app.$.rhsContent.scrollTop);

            const searchboxContainer =
                app.shadowRoot.querySelector<HTMLElement>(
                    '#searchboxContainer');
            assertTrue(!!searchboxContainer);
            const animatedElements: HTMLElement[] =
                [app.$.logo, searchboxContainer];
            const mostVisited =
                app.shadowRoot.querySelector<HTMLElement>('#mostVisited');
            if (mostVisited && !mostVisited.hidden &&
                getComputedStyle(mostVisited).display !== 'none') {
              animatedElements.push(mostVisited);
            }

            for (const el of animatedElements) {
              assertEquals('', el.style.transition);
              assertEquals('', el.style.translate);
              const transition = getTranslateTransition(el);
              assertTrue(!!transition);
              const effect = transition.effect as KeyframeEffect;
              assertEquals(500, effect.getTiming().duration);
              const keyframes = effect.getKeyframes();
              assertNear(-200, parseTranslateY(keyframes[0]!['translate']), 1);
              assertEquals(
                  '0px -12px', keyframes[keyframes.length - 1]!['translate']);
            }
          } finally {
            document.documentElement.style.removeProperty(
                '--cr-animations-disabled');
          }
        });

    test(
        'skips scroll FLIP transition when reduced motion is enabled',
        async () => {
          document.documentElement.style.setProperty(
              '--cr-animations-disabled', '1');
          try {
            await setupScrolledWidgetPlatformApp();

            const toggle = app.shadowRoot.querySelector<FocusModeToggleElement>(
                'ntp-focus-mode-toggle');
            assertTrue(!!toggle);
            toggle.shadowRoot.querySelector<HTMLButtonElement>(
                                 '#focusButton')!.click();
            await microtasksFinished();

            assertEquals(0, app.$.rhsContent.scrollTop);
            assertFalse(!!getTranslateTransition(app.$.logo));
            assertEquals('0px -12px', getComputedStyle(app.$.logo).translate);
          } finally {
            document.documentElement.style.removeProperty(
                '--cr-animations-disabled');
          }
        });

    test(
        'skips scroll FLIP transition on external focus mode sync while ' +
            'scrolled down',
        async () => {
          document.documentElement.style.setProperty(
              '--cr-animations-disabled', '0');
          try {
            await setupScrolledWidgetPlatformApp();

            widgetPlatformCallbackRouterRemote.setFocusModeEnabled(true);
            await widgetPlatformCallbackRouterRemote.$.flushForTesting();
            await microtasksFinished();

            const transition = getTranslateTransition(app.$.logo);
            if (transition) {
              const keyframes =
                  (transition.effect as KeyframeEffect).getKeyframes();
              assertNotEquals(
                  -200,
                  Math.round(parseTranslateY(keyframes[0]!['translate'])));
            }
          } finally {
            document.documentElement.style.removeProperty(
                '--cr-animations-disabled');
          }
        });

    async function dispatchModulesLoaded(count: number = 0) {
      const modules = app.shadowRoot.querySelector('#modules');
      assertTrue(!!modules);
      modules.dispatchEvent(new CustomEvent('modules-loaded', {detail: count}));
      await microtasksFinished();
    }
    test(
        'browse widgets is not rendered when widgetPlatformEnabled is false',
        async () => {
          loadTimeData.overrideValues({
            widgetPlatformEnabled: false,
            modulesEnabled: true,
          });
          await recreateApp();
          await dispatchModulesLoaded();

          assertFalse(!!app.shadowRoot.querySelector('ntp-browse-widgets'));
        });

    test(
        'browse widgets is not rendered when modulesEnabled is false',
        async () => {
          loadTimeData.overrideValues({
            widgetPlatformEnabled: true,
            modulesEnabled: false,
          });
          await recreateApp();

          assertFalse(!!app.shadowRoot.querySelector('#modules'));
          assertFalse(!!app.shadowRoot.querySelector('ntp-browse-widgets'));
        });

    test(
        'browse widgets stays hidden until modules load and unhides #modules',
        async () => {
          loadTimeData.overrideValues({
            widgetPlatformEnabled: true,
            modulesEnabled: true,
          });
          await recreateApp();

          const modules = app.shadowRoot.querySelector<HTMLElement>('#modules');
          assertTrue(!!modules);
          assertFalse(!!modules.querySelector('ntp-browse-widgets'));
          assertStyle(modules, 'display', 'none');

          await dispatchModulesLoaded(0);

          let browseWidgets =
              modules.querySelector<BrowseWidgetsElement>('ntp-browse-widgets');
          assertTrue(!!browseWidgets);
          assertNotStyle(modules, 'display', 'none');

          browseWidgets.$.closeButton.click();
          await microtasksFinished();

          assertFalse(!!app.shadowRoot.querySelector('ntp-browse-widgets'));
          assertNotStyle(modules, 'display', 'none');

          app.shadowRoot.querySelector<HTMLElement>('#undoButton')!.click();
          await microtasksFinished();

          browseWidgets =
              modules.querySelector<BrowseWidgetsElement>('ntp-browse-widgets');
          assertTrue(!!browseWidgets);
          assertNotStyle(modules, 'display', 'none');
        });

    test('browse widgets stays rendered when modules are shown', async () => {
      loadTimeData.overrideValues({
        widgetPlatformEnabled: true,
        modulesEnabled: true,
      });
      await recreateApp();

      const modules = app.shadowRoot.querySelector<HTMLElement>('#modules');
      assertTrue(!!modules);
      assertFalse(!!modules.querySelector('ntp-browse-widgets'));
      assertStyle(modules, 'display', 'none');

      modules.dispatchEvent(new CustomEvent(
          'modules-shown-to-user-changed', {detail: {value: true}}));
      await dispatchModulesLoaded(1);

      assertTrue(!!modules.querySelector('ntp-browse-widgets'));
      assertNotStyle(modules, 'display', 'none');
    });

    test(
        'keeps #modules unhidden after modules load when no widget is shown ' +
            'and browse widgets is dismissed',
        async () => {
          loadTimeData.overrideValues({
            widgetPlatformEnabled: true,
            browseWidgetsDismissed: true,
            modulesEnabled: true,
          });
          await recreateApp();

          const modules = app.shadowRoot.querySelector<HTMLElement>('#modules');
          assertTrue(!!modules);
          assertStyle(modules, 'display', 'none');

          await dispatchModulesLoaded(0);

          assertFalse(!!modules.querySelector('ntp-browse-widgets'));
          assertNotStyle(modules, 'display', 'none');
          // The empty element must not take space in the page.
          assertEquals(0, modules.offsetHeight);

          modules.dispatchEvent(new CustomEvent(
              'modules-shown-to-user-changed', {detail: {value: true}}));
          await microtasksFinished();
          assertNotStyle(modules, 'display', 'none');

          // #modules must stay after its last widget goes away, so that the
          // undo toast inside it can show.
          modules.dispatchEvent(new CustomEvent(
              'modules-shown-to-user-changed', {detail: {value: false}}));
          await microtasksFinished();
          assertNotStyle(modules, 'display', 'none');

          const toggle = app.shadowRoot.querySelector<FocusModeToggleElement>(
              'ntp-focus-mode-toggle');
          assertTrue(!!toggle);
          toggle.shadowRoot.querySelector<HTMLButtonElement>(
                               '#focusButton')!.click();
          await microtasksFinished();
          assertStyle(modules, 'display', 'none');

          toggle.shadowRoot.querySelector<HTMLButtonElement>(
                               '#startButton')!.click();
          await microtasksFinished();
          assertNotStyle(modules, 'display', 'none');
        });

    test('focus mode hides browse widgets and restores it', async () => {
      loadTimeData.overrideValues({
        widgetPlatformEnabled: true,
        modulesEnabled: true,
      });
      await recreateApp();
      await dispatchModulesLoaded();

      assertTrue(!!app.shadowRoot.querySelector('ntp-browse-widgets'));

      const toggle = app.shadowRoot.querySelector<FocusModeToggleElement>(
          'ntp-focus-mode-toggle');
      assertTrue(!!toggle);
      toggle.shadowRoot.querySelector<HTMLButtonElement>(
                           '#focusButton')!.click();
      await microtasksFinished();

      assertFalse(!!app.shadowRoot.querySelector('ntp-browse-widgets'));

      toggle.shadowRoot.querySelector<HTMLButtonElement>(
                           '#startButton')!.click();
      await microtasksFinished();

      assertTrue(!!app.shadowRoot.querySelector('ntp-browse-widgets'));
    });

    test(
        'clicking browse widgets opens Customize Chrome modules section',
        async () => {
          loadTimeData.overrideValues({
            widgetPlatformEnabled: true,
            modulesEnabled: true,
          });
          await recreateApp();
          await dispatchModulesLoaded();

          const browseWidgets =
              app.shadowRoot.querySelector<BrowseWidgetsElement>(
                  'ntp-browse-widgets');
          assertTrue(!!browseWidgets);
          browseWidgets.$.container.click();
          await microtasksFinished();

          assertDeepEquals(
              [
                true,
                CustomizeChromeSection.kModules,
                SidePanelOpenTrigger.kNewTabPage,
              ],
              customizeButtonsHandler.getArgs(
                  'setCustomizeChromeSidePanelVisible')[0]);
        });

    test(
        'dismissing browse widgets shows undo toast and undo restores it',
        async () => {
          loadTimeData.overrideValues({
            widgetPlatformEnabled: true,
            modulesEnabled: true,
          });
          await recreateApp();
          await dispatchModulesLoaded();

          const browseWidgets =
              app.shadowRoot.querySelector<BrowseWidgetsElement>(
                  'ntp-browse-widgets');
          assertTrue(!!browseWidgets);
          browseWidgets.$.closeButton.click();
          await microtasksFinished();

          assertFalse(!!app.shadowRoot.querySelector('ntp-browse-widgets'));
          assertDeepEquals(
              [true],
              widgetPlatformHandler.getArgs('setBrowseWidgetsDismissed'));
          const undoToast =
              app.shadowRoot.querySelector<CrToastElement>('#undoToast');
          assertTrue(!!undoToast);
          assertTrue(undoToast.open);
          assertEquals(
              loadTimeData.getString('browseWidgetsDismissedToast'),
              app.shadowRoot.querySelector(
                                '#undoToastMessage')!.textContent.trim());

          app.shadowRoot.querySelector<HTMLElement>('#undoButton')!.click();
          await microtasksFinished();

          assertFalse(undoToast.open);
          assertTrue(!!app.shadowRoot.querySelector('ntp-browse-widgets'));
          assertDeepEquals(
              [true, false],
              widgetPlatformHandler.getArgs('setBrowseWidgetsDismissed'));
        });

    test(
        'browse widgets is not rendered when browseWidgetsDismissed ' +
            'loadTimeData is true',
        async () => {
          loadTimeData.overrideValues({
            widgetPlatformEnabled: true,
            browseWidgetsDismissed: true,
            modulesEnabled: true,
          });
          await recreateApp();
          await dispatchModulesLoaded();

          assertFalse(!!app.shadowRoot.querySelector('ntp-browse-widgets'));
        });

    test(
        'setWidgetPlatformState updates browse widgets dismissed state',
        async () => {
          loadTimeData.overrideValues({
            widgetPlatformEnabled: true,
            browseWidgetsDismissed: false,
            modulesEnabled: true,
          });
          handler.setResultFor('getModulesIdNames', {data: []});
          moduleRegistry.setResultFor('initializeWidgetPlatformModules', []);
          await recreateApp();
          await dispatchModulesLoaded();

          assertTrue(!!app.shadowRoot.querySelector('ntp-browse-widgets'));

          widgetPlatformCallbackRouterRemote.setWidgetPlatformState({
            activePresetId: null,
            layout: [],
            previewing: false,
            browseWidgetsDismissed: true,
          });
          await widgetPlatformCallbackRouterRemote.$.flushForTesting();
          await microtasksFinished();

          assertFalse(!!app.shadowRoot.querySelector('ntp-browse-widgets'));

          widgetPlatformCallbackRouterRemote.setWidgetPlatformState({
            activePresetId: null,
            layout: [],
            previewing: false,
            browseWidgetsDismissed: false,
          });
          await widgetPlatformCallbackRouterRemote.$.flushForTesting();
          await microtasksFinished();

          assertTrue(!!app.shadowRoot.querySelector('ntp-browse-widgets'));
        });

    test(
        'browse widgets receives show-background-image when theme has ' +
            'background image',
        async () => {
          loadTimeData.overrideValues({
            widgetPlatformEnabled: true,
            modulesEnabled: true,
          });
          await recreateApp();
          await dispatchModulesLoaded();

          const browseWidgets =
              app.shadowRoot.querySelector('ntp-browse-widgets');
          assertTrue(!!browseWidgets);
          assertFalse(browseWidgets.hasAttribute('show-background-image'));

          const theme = createTheme({isDark: true});
          theme.backgroundImage = createBackgroundImage('https://foo.com');
          callbackRouterRemote.setTheme(theme);
          await callbackRouterRemote.$.flushForTesting();
          await microtasksFinished();

          assertTrue(browseWidgets.hasAttribute('show-background-image'));
        });

    test(
        'browse widgets heading toggles with module loading and visibility ' +
            'when modulesEnabled is true',
        async () => {
          loadTimeData.overrideValues({
            widgetPlatformEnabled: true,
            modulesEnabled: true,
            browserPromosEnabled: false,
          });
          await recreateApp();
          await pushWidgetPlatformState('classic', /*previewing=*/ false);

          const modules = app.shadowRoot.querySelector('#modules');
          assertTrue(!!modules);
          assertFalse(!!modules.querySelector('ntp-browse-widgets'));

          await dispatchModulesLoaded(0);
          const browseWidgets =
              modules.querySelector<BrowseWidgetsElement>('ntp-browse-widgets');
          assertTrue(!!browseWidgets);
          assertTrue(!!browseWidgets.shadowRoot.querySelector('#heading'));

          modules.dispatchEvent(new CustomEvent(
              'modules-shown-to-user-changed', {detail: {value: true}}));
          await dispatchModulesLoaded(1);

          assertFalse(!!browseWidgets.shadowRoot.querySelector('#heading'));

          modules.dispatchEvent(new CustomEvent(
              'modules-shown-to-user-changed', {detail: {value: false}}));
          await microtasksFinished();

          assertTrue(!!browseWidgets.shadowRoot.querySelector('#heading'));
        });

    test(
        'browse widgets heading is shown when no modules or promo are shown',
        async () => {
          loadTimeData.overrideValues({
            widgetPlatformEnabled: true,
            modulesEnabled: true,
            browserPromosEnabled: false,
          });
          await recreateApp();
          await pushWidgetPlatformState('classic', /*previewing=*/ false);

          const modules = app.shadowRoot.querySelector('#modules');
          assertTrue(!!modules);
          modules.dispatchEvent(new CustomEvent('modules-loaded', {detail: 0}));
          await microtasksFinished();

          const browseWidgets =
              app.shadowRoot.querySelector<BrowseWidgetsElement>(
                  'ntp-browse-widgets');
          assertTrue(!!browseWidgets);
          assertTrue(!!browseWidgets.shadowRoot.querySelector('#heading'));
        });

    test(
        'browse widgets heading is hidden when individual promos are shown',
        async () => {
          loadTimeData.overrideValues({
            widgetPlatformEnabled: true,
            modulesEnabled: true,
            browserPromosEnabled: true,
          });
          ntpPromoHandler.browserPromoTypeResponse =
              Promise.resolve({type: BrowserPromoType.kSimple});
          await recreateApp();
          await pushWidgetPlatformState('classic', /*previewing=*/ false);

          const modules = app.shadowRoot.querySelector('#modules');
          assertTrue(!!modules);
          modules.dispatchEvent(new CustomEvent('modules-loaded', {detail: 0}));
          await microtasksFinished();

          assertTrue(!!app.shadowRoot.querySelector('individual-promos'));
          const browseWidgets =
              app.shadowRoot.querySelector<BrowseWidgetsElement>(
                  'ntp-browse-widgets');
          assertTrue(!!browseWidgets);
          assertFalse(!!browseWidgets.shadowRoot.querySelector('#heading'));
        });

    test(
        'browse widgets heading is hidden while onboarding banner is shown',
        async () => {
          await createOnboardingApp(
              {browserPromosEnabled: false}, /*presetDetails=*/ null);
          await dispatchModulesLoaded(0);

          const browseWidgets =
              app.shadowRoot.querySelector<BrowseWidgetsElement>(
                  'ntp-browse-widgets');
          assertTrue(!!browseWidgets);
          assertFalse(!!browseWidgets.shadowRoot.querySelector('#heading'));

          widgetPlatformCallbackRouterRemote.setWidgetPresetDetails(
              createDefaultPresetDetails());
          await widgetPlatformCallbackRouterRemote.$.flushForTesting();
          await pushWidgetPlatformState('classic', /*previewing=*/ true);
          assertTrue(isOnboardingBannerShown());
          assertFalse(!!browseWidgets.shadowRoot.querySelector('#heading'));

          await pushWidgetPlatformState('classic', /*previewing=*/ false);
          assertFalse(isOnboardingBannerShown());
          assertTrue(!!browseWidgets.shadowRoot.querySelector('#heading'));
        });

    test(
        'browse widgets width aligns with onboarding banner when no modules ' +
            'are shown',
        async () => {
          // Disable shortcuts so <cr-most-visited> (which sizes against
          // window.matchMedia while enableThreadsRail is off, e.g. Android's
          // default PopularSites tiles) does not keep #rhsContent wider than
          // the resized #rhsWrapper.
          await createOnboardingApp({
            browserPromosEnabled: false,
            shortcutsEnabled: false,
          });
          await pushWidgetPlatformState('classic', /*previewing=*/ true);
          await dispatchModulesLoaded(0);

          const banner = getOnboardingBanner();
          const modules = app.shadowRoot.querySelector<HTMLElement>('#modules');
          const browseWidgets =
              app.shadowRoot.querySelector<BrowseWidgetsElement>(
                  'ntp-browse-widgets');
          const rhsWrapper = $$<HTMLElement>(app, '#rhsWrapper');
          assertTrue(!!banner && !!modules && !!browseWidgets && !!rhsWrapper);
          assertTrue(isOnboardingBannerShown());

          async function setWidth(width: number) {
            rhsWrapper!.style.flex = 'none';
            rhsWrapper!.style.width = `${width}px`;
            for (let i = 0; i < 2; i++) {
              await new Promise(resolve => requestAnimationFrame(resolve));
            }
            await microtasksFinished();
          }

          await setWidth(1600);
          let bannerRect = banner.getBoundingClientRect();
          let browseRect = browseWidgets.getBoundingClientRect();
          assertNear(916, bannerRect.width, LAYOUT_TOLERANCE_PX);
          assertNear(bannerRect.width, browseRect.width, LAYOUT_TOLERANCE_PX);
          assertNear(bannerRect.left, browseRect.left, LAYOUT_TOLERANCE_PX);

          await setWidth(800);
          bannerRect = banner.getBoundingClientRect();
          browseRect = browseWidgets.getBoundingClientRect();
          assertNear(bannerRect.width, browseRect.width, LAYOUT_TOLERANCE_PX);
          assertNear(bannerRect.left, browseRect.left, LAYOUT_TOLERANCE_PX);
          assertLE(browseRect.width, 800 - 48 + LAYOUT_TOLERANCE_PX);

          await setWidth(1600);
          assertFalse(modules.hasAttribute('modules-shown-to-user'));
          modules.dispatchEvent(new CustomEvent(
              'modules-shown-to-user-changed', {detail: {value: true}}));
          await microtasksFinished();
          assertTrue(modules.hasAttribute('modules-shown-to-user'));
          assertNotStyle(modules, 'width', '916px');
        });

    test(
        'onboarding banner waits for lazy render before mounting', async () => {
          const lazyRenderResolver = new PromiseResolver<void>();
          windowProxy.setResultFor(
              'waitForLazyRender', lazyRenderResolver.promise);
          await createOnboardingApp({}, /*presetDetails=*/ null);

          assertFalse(!!getOnboardingBanner());

          lazyRenderResolver.resolve();
          await microtasksFinished();
          assertTrue(!!getOnboardingBanner());

          widgetPlatformCallbackRouterRemote.setWidgetPresetDetails(
              createDefaultPresetDetails());
          await widgetPlatformCallbackRouterRemote.$.flushForTesting();
          await pushWidgetPlatformState('classic', /*previewing=*/ true);

          assertTrue(isOnboardingBannerShown());
        });

    test(
        'onboarding banner is not mounted when modules are unavailable',
        async () => {
          await createOnboardingApp({modulesEnabled: false});
          await pushWidgetPlatformState('classic', /*previewing=*/ true);
          assertFalse(!!getOnboardingBanner());
        });

    test(
        'onboarding banner hides in focus mode and returns on exit',
        async () => {
          await createOnboardingApp();
          await pushWidgetPlatformState('classic', /*previewing=*/ true);
          const banner = getOnboardingBanner();
          assertTrue(isOnboardingBannerShown());

          const toggle = app.shadowRoot.querySelector<FocusModeToggleElement>(
              'ntp-focus-mode-toggle');
          assertTrue(!!toggle);
          toggle.shadowRoot.querySelector<HTMLButtonElement>(
                               '#focusButton')!.click();
          await microtasksFinished();
          assertFalse(isOnboardingBannerShown());
          assertEquals(banner, getOnboardingBanner());

          toggle.shadowRoot.querySelector<HTMLButtonElement>(
                               '#startButton')!.click();
          await microtasksFinished();
          assertTrue(isOnboardingBannerShown());
          assertEquals(banner, getOnboardingBanner());
        });

    test(
        'onboarding banner suppresses individual promos without flashing',
        async () => {
          ntpPromoHandler.browserPromoTypeResponse =
              Promise.resolve({type: BrowserPromoType.kSimple});
          metrics = fakeMetricsPrivate();
          await createOnboardingApp(
              {browserPromosEnabled: true}, /*presetDetails=*/ null);

          const modules = app.shadowRoot.querySelector('#modules')!;
          modules.dispatchEvent(new CustomEvent('modules-loaded', {detail: 0}));
          await microtasksFinished();
          assertFalse(!!app.shadowRoot.querySelector('individual-promos'));
          assertEquals(0, metrics.count(SHOW_RESULT_METRIC));

          await pushWidgetPlatformState('classic', /*previewing=*/ true);
          assertFalse(!!app.shadowRoot.querySelector('individual-promos'));
          assertEquals(0, metrics.count(SHOW_RESULT_METRIC));

          widgetPlatformCallbackRouterRemote.setWidgetPresetDetails(
              createDefaultPresetDetails());
          await widgetPlatformCallbackRouterRemote.$.flushForTesting();
          await microtasksFinished();

          assertTrue(isOnboardingBannerShown());
          assertFalse(!!app.shadowRoot.querySelector('individual-promos'));
          assertEquals(1, metrics.count(SHOW_RESULT_METRIC));
          assertEquals(
              1,
              metrics.count(
                  SHOW_RESULT_METRIC,
                  ShowNtpPromosResult.kNotShownDueToPolicy));
        });

    test(
        'unavailable modules do not delay or double-record promo metrics',
        async () => {
          ntpPromoHandler.browserPromoTypeResponse =
              Promise.resolve({type: BrowserPromoType.kSimple});
          metrics = fakeMetricsPrivate();
          await createOnboardingApp({
            modulesEnabled: false,
            browserPromosEnabled: true,
          });

          assertTrue(!!app.shadowRoot.querySelector('individual-promos'));
          assertEquals(
              1, metrics.count(SHOW_RESULT_METRIC, ShowNtpPromosResult.kShown));

          await pushWidgetPlatformState('classic', /*previewing=*/ true);
          assertEquals(
              1, metrics.count(SHOW_RESULT_METRIC, ShowNtpPromosResult.kShown));
          assertEquals(1, metrics.count(SHOW_RESULT_METRIC));
        });
  });
});

suite('NewTabPageAppReducedMotionTest', () => {
  suiteSetup(() => {
    loadTimeData.overrideValues({
      ntpRealboxNextEnabled: true,
      ntpNextFeaturesEnabled: true,
      searchboxShowComposebox: true,
      searchboxShowComposeEntrypoint: true,
      actionChipsEnabled: true,
      energyEffectAnimationEnabled: false,
    });
  });

  let app: AppElement;
  let windowProxy: TestMock<WindowProxy>;
  let handler: TestMock<PageHandlerRemote>;
  let backgroundManager: TestMock<BackgroundManager>;
  let searchboxHandler: TestMock<SearchboxPageHandlerRemote>;
  let moduleRegistry: TestMock<ModuleRegistry>;
  let moduleResolver: PromiseResolver<Module[]>;

  const url: URL = new URL(location.href);
  const backgroundImageLoadTime: number = 123;

  function createSetup() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    windowProxy =
        installMock(WindowProxy, (mock) => WindowProxy.setInstance(mock));
    windowProxy.setResultFor('waitForLazyRender', Promise.resolve());
    windowProxy.setResultFor('ensureLazyLoaded', Promise.resolve());
    windowProxy.setResultFor('createIframeSrc', '');
    windowProxy.setResultFor('now', 0);
    windowProxy.setResultFor('url', url);
    windowProxy.setResultFor('matchMedia', {
      matches: false,
      addEventListener: () => {},
      removeEventListener: () => {},
      addListener: () => {},
      removeListener: () => {},
    });
    handler = installMock(PageHandlerRemote, mock => {
      newTabPageProxyFactory.setInstance(
          newTabPageProxyFactory.createForTest(mock).instance);
    });
    handler.setResultFor('getMostVisitedSettings', Promise.resolve({
      customLinksEnabled: false,
      shortcutsVisible: false,
    }));
    handler.setResultFor('getDoodle', Promise.resolve({
      doodle: null,
    }));
    handler.setResultFor('getModulesIdNames', Promise.resolve({data: []}));
    handler.setResultFor('getModulesEligibleForRemoval', Promise.resolve({
      moduleIds: [],
    }));
    handler.setResultFor('getModulesOrder', Promise.resolve({moduleIds: []}));
    handler.setResultFor(
        'canShowRealboxContextMenuAnimation', Promise.resolve({canShow: true}));
    backgroundManager = installMock(
        BackgroundManager, (mock) => BackgroundManager.setInstance(mock));
    backgroundManager.setResultFor(
        'getBackgroundImageLoadTime', Promise.resolve(backgroundImageLoadTime));
    moduleRegistry =
        installMock(ModuleRegistry, (mock) => ModuleRegistry.setInstance(mock));
    moduleResolver = new PromiseResolver();
    moduleRegistry.setResultFor('initializeModules', moduleResolver.promise);
    installMock(ComposeboxPageHandlerRemote, mock => {
      ComposeboxProxyImpl.setInstance(new ComposeboxProxyImpl(
          mock, new SearchboxPageHandlerRemote(),
          new SearchboxPageCallbackRouter()));
    });
    searchboxHandler = installMock(SearchboxPageHandlerRemote, mock => {
      ComposeboxProxyImpl.getInstance().searchboxHandler = mock;
      SearchboxBrowserProxy.getInstance().handler = mock;
    });
    searchboxHandler.setResultFor('getRecentTabs', Promise.resolve({tabs: []}));
    searchboxHandler.setResultFor('getInputState', Promise.resolve({
      state: {
        allowedModels: [],
        allowedTools: [],
        allowedInputTypes: [],
        activeModel: 0,
        activeTool: 0,
        disabledModels: [],
        disabledTools: [],
        disabledInputTypes: [],
        toolConfigs: [],
        modelConfigs: [],
      },
    }));
    searchboxHandler.setResultFor(
        'getPageClassification',
        Promise.resolve({metricSource: 'NTP_REALBOX'}));
    // TODO(crbug.com/570702014): Smart Tab Sharing is desktop-only.
    // <if expr="not is_android">
    searchboxHandler.setResultFor(
        'getSmartTabSharingActive', Promise.resolve({active: false}));
    searchboxHandler.setResultFor(
        'resetSmartTabSharing', Promise.resolve({active: false}));
    // </if>
    installMock(ActionChipsHandlerRemote, mock => {
      actionChipsProxyFactory.setInstance(
          actionChipsProxyFactory.createForTest(mock).instance);
    });
  }

  async function createAndAppendApp() {
    app = document.createElement('ntp-app');
    document.body.appendChild(app);
    await microtasksFinished();
  }

  function setReducedMotionPreference(reducedMotionPreferred: boolean) {
    if (reducedMotionPreferred) {
      document.documentElement.style.setProperty(
          '--cr-animations-disabled', '1');
    } else {
      document.documentElement.style.setProperty(
          '--cr-animations-disabled', '0');
    }
  }

  suiteTeardown(() => {
    document.documentElement.style.removeProperty('--cr-animations-disabled');
  });

  suite('Initialization', () => {
    test(
        'initializes as SPINNER_ONLY when reduced motion is not preferred',
        async () => {
          createSetup();
          setReducedMotionPreference(false);
          await createAndAppendApp();
          app.dispatchEvent(new CustomEvent(
              'action-chips-retrieval-state-changed',
              {detail: {state: ActionChipsRetrievalState.REQUESTED}}));
          await microtasksFinished();

          assertEquals(
              GlifAnimationState.SPINNER_ONLY,
              app.$.searchbox.contextMenuGlifAnimationState);
        });
  });

  suite('ReducedMotionScrim', () => {
    setup(createSetup);

    test(
        'scrim transition is none when reduced motion is preferred',
        async () => {
          setReducedMotionPreference(true);
          await createAndAppendApp();
          app.$.searchbox.dispatchEvent(new CustomEvent('open-composebox', {
            detail: {text: '', files: []},
          }));
          await microtasksFinished();

          const scrim = app.shadowRoot.querySelector('#scrim')!;
          assertStyle(scrim, 'transition-property', 'none');
        });

    test(
        'scrim transition is not none when reduced motion is not preferred',
        async () => {
          setReducedMotionPreference(false);
          await createAndAppendApp();
          app.$.searchbox.dispatchEvent(new CustomEvent('open-composebox', {
            detail: {text: '', files: []},
          }));
          await microtasksFinished();

          const scrim = app.shadowRoot.querySelector('#scrim')!;
          assertNotStyle(scrim, 'transition-property', 'none');
        });
  });

  suite('ReducedMotionModules', () => {
    setup(() => {
      loadTimeData.overrideValues({
        modulesEnabled: true,
      });
      createSetup();
    });

    [false, true].forEach(preferred => {
      test(
          `modules animation is ${
              preferred ? '' : 'not '}none when reduced motion is ${
              preferred ? '' : 'not '}preferred`,
          async () => {
            setReducedMotionPreference(preferred);
            await createAndAppendApp();

            const modules = app.shadowRoot.querySelector('ntp-modules')!;
            modules.dispatchEvent(
                new CustomEvent('modules-loaded', {detail: 1}));
            await microtasksFinished();

            const assertion_fn = preferred ? assertStyle : assertNotStyle;
            assertion_fn(
                app.shadowRoot.querySelector('#modules')!, 'animation-name',
                'none');
          });
    });
  });

  suite('ReducedMotionFocusModeShift', () => {
    setup(createSetup);

    [false, true].forEach(preferred => {
      test(
          `focus mode shift transition is ${
              preferred ? '' : 'not '}none when reduced motion is ${
              preferred ? '' : 'not '}preferred`,
          async () => {
            setReducedMotionPreference(preferred);
            try {
              await createAndAppendApp();
              const assertionFn = preferred ? assertStyle : assertNotStyle;
              assertionFn(app.$.logo, 'transition-property', 'none');
              assertionFn(
                  app.shadowRoot.querySelector('#searchboxContainer')!,
                  'transition-property', 'none');
            } finally {
              setReducedMotionPreference(false);
            }
          });
    });
  });
});

suite('NewTabPageAppContextMenuAnimationTest', () => {
  let app: AppElement;
  let windowProxy: TestMock<WindowProxy>;
  let handler: TestMock<PageHandlerRemote>;

  function createSetup() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    windowProxy =
        installMock(WindowProxy, (mock) => WindowProxy.setInstance(mock));
    windowProxy.setResultFor('waitForLazyRender', Promise.resolve());
    windowProxy.setResultFor('ensureLazyLoaded', Promise.resolve());
    windowProxy.setResultFor('createIframeSrc', '');
    windowProxy.setResultFor('now', 0);
    windowProxy.setResultFor('url', new URL(location.href));
    windowProxy.setResultFor('matchMedia', {
      matches: false,
      addEventListener: () => {},
      removeEventListener: () => {},
      addListener: () => {},
      removeListener: () => {},
    });
    handler = installMock(PageHandlerRemote, mock => {
      newTabPageProxyFactory.setInstance(
          newTabPageProxyFactory.createForTest(mock).instance);
    });
    handler.setResultFor('getMostVisitedSettings', Promise.resolve({
      customLinksEnabled: false,
      shortcutsVisible: false,
    }));
    handler.setResultFor('getDoodle', Promise.resolve({
      doodle: null,
    }));
    handler.setResultFor('getModulesIdNames', Promise.resolve({data: []}));
    handler.setResultFor('getModulesEligibleForRemoval', Promise.resolve({
      moduleIds: [],
    }));
    handler.setResultFor('getModulesOrder', Promise.resolve({moduleIds: []}));
    handler.setResultFor(
        'canShowRealboxContextMenuAnimation', Promise.resolve({canShow: true}));
    installMock(
        BackgroundManager, (mock) => BackgroundManager.setInstance(mock));
    const moduleRegistry =
        installMock(ModuleRegistry, (mock) => ModuleRegistry.setInstance(mock));
    moduleRegistry.setResultFor(
        'initializeModules', new PromiseResolver().promise);
    installMock(ComposeboxPageHandlerRemote, mock => {
      ComposeboxProxyImpl.setInstance(new ComposeboxProxyImpl(
          mock, new SearchboxPageHandlerRemote(),
          new SearchboxPageCallbackRouter()));
    });
    const searchboxHandler = installMock(SearchboxPageHandlerRemote, mock => {
      ComposeboxProxyImpl.getInstance().searchboxHandler = mock;
      SearchboxBrowserProxy.getInstance().handler = mock;
    });
    searchboxHandler.setResultFor('getRecentTabs', Promise.resolve({tabs: []}));
    searchboxHandler.setResultFor('getInputState', Promise.resolve({
      state: {
        allowedModels: [],
        allowedTools: [],
        allowedInputTypes: [],
        activeModel: 0,
        activeTool: 0,
        disabledModels: [],
        disabledTools: [],
        disabledInputTypes: [],
        toolConfigs: [],
        modelConfigs: [],
      },
    }));
    searchboxHandler.setResultFor(
        'getPageClassification',
        Promise.resolve({metricSource: 'NTP_REALBOX'}));
    // TODO(crbug.com/570702014): Smart Tab Sharing is desktop-only.
    // <if expr="not is_android">
    searchboxHandler.setResultFor(
        'getSmartTabSharingActive', Promise.resolve({active: false}));
    searchboxHandler.setResultFor(
        'resetSmartTabSharing', Promise.resolve({active: false}));
    // </if>
    installMock(ActionChipsHandlerRemote, mock => {
      actionChipsProxyFactory.setInstance(
          actionChipsProxyFactory.createForTest(mock).instance);
    });
  }

  async function createAndAppendApp() {
    app = document.createElement('ntp-app');
    document.body.appendChild(app);
    await microtasksFinished();
  }

  suite('LimitingEnabled', () => {
    suiteSetup(() => {
      loadTimeData.overrideValues({
        ntpRealboxNextEnabled: true,
        ntpNextFeaturesEnabled: true,
        actionChipsEnabled: true,
        contextMenuAnimationLimitingEnabled: true,
      });
    });

    test('canShow is true and energy effect enabled', async () => {
      loadTimeData.overrideValues({
        energyEffectAnimationEnabled: true,
      });
      createSetup();
      handler.setResultFor(
          'canShowRealboxContextMenuAnimation',
          Promise.resolve({canShow: true}));
      await createAndAppendApp();

      assertEquals(
          GlifAnimationState.STARTED,
          app.$.searchbox.contextMenuGlifAnimationState);
      assertEquals(
          1,
          handler.getCallCount('recordRealboxContextMenuAnimationImpression'));
      const [shown] =
          handler.getArgs('recordRealboxContextMenuAnimationImpression');
      assertTrue(shown);
    });

    test('canShow is false and energy effect enabled', async () => {
      loadTimeData.overrideValues({
        energyEffectAnimationEnabled: true,
      });
      createSetup();
      handler.setResultFor(
          'canShowRealboxContextMenuAnimation',
          Promise.resolve({canShow: false}));
      await createAndAppendApp();

      assertEquals(
          GlifAnimationState.INELIGIBLE,
          app.$.searchbox.contextMenuGlifAnimationState);
      assertEquals(
          1,
          handler.getCallCount('recordRealboxContextMenuAnimationImpression'));
      const [shown] =
          handler.getArgs('recordRealboxContextMenuAnimationImpression');
      assertFalse(shown);
    });

    test('canShow is true and energy effect disabled', async () => {
      loadTimeData.overrideValues({
        energyEffectAnimationEnabled: false,
      });
      createSetup();
      handler.setResultFor(
          'canShowRealboxContextMenuAnimation',
          Promise.resolve({canShow: true}));
      await createAndAppendApp();

      assertEquals(
          GlifAnimationState.SPINNER_ONLY,
          app.$.searchbox.contextMenuGlifAnimationState);
      assertEquals(
          0,
          handler.getCallCount('recordRealboxContextMenuAnimationImpression'));

      const actionChips = app.shadowRoot.querySelector('ntp-action-chips');
      assertTrue(!!actionChips);
      actionChips.dispatchEvent(new CustomEvent(
          'action-chips-retrieval-state-changed',
          {detail: {state: ActionChipsRetrievalState.UPDATED}}));
      await microtasksFinished();
      assertEquals(
          GlifAnimationState.STARTED,
          app.$.searchbox.contextMenuGlifAnimationState);
      assertEquals(
          1,
          handler.getCallCount('recordRealboxContextMenuAnimationImpression'));
      const [shown] =
          handler.getArgs('recordRealboxContextMenuAnimationImpression');
      assertTrue(shown);
    });

    test('canShow is false and energy effect disabled', async () => {
      loadTimeData.overrideValues({
        energyEffectAnimationEnabled: false,
      });
      createSetup();
      handler.setResultFor(
          'canShowRealboxContextMenuAnimation',
          Promise.resolve({canShow: false}));
      await createAndAppendApp();

      assertEquals(
          GlifAnimationState.INELIGIBLE,
          app.$.searchbox.contextMenuGlifAnimationState);
      assertEquals(
          1,
          handler.getCallCount('recordRealboxContextMenuAnimationImpression'));
      const [shown] =
          handler.getArgs('recordRealboxContextMenuAnimationImpression');
      assertFalse(shown);
    });
  });

  suite('LimitingDisabled', () => {
    suiteSetup(() => {
      loadTimeData.overrideValues({
        ntpRealboxNextEnabled: true,
        ntpNextFeaturesEnabled: true,
        actionChipsEnabled: true,
        contextMenuAnimationLimitingEnabled: false,
      });
    });

    test('energy effect enabled', async () => {
      loadTimeData.overrideValues({
        energyEffectAnimationEnabled: true,
      });
      createSetup();
      await createAndAppendApp();

      assertEquals(
          GlifAnimationState.STARTED,
          app.$.searchbox.contextMenuGlifAnimationState);
      assertEquals(
          0, handler.getCallCount('canShowRealboxContextMenuAnimation'));
      assertEquals(
          1,
          handler.getCallCount('recordRealboxContextMenuAnimationImpression'));
      const [shown] =
          handler.getArgs('recordRealboxContextMenuAnimationImpression');
      assertTrue(shown);
    });

    test('energy effect disabled', async () => {
      loadTimeData.overrideValues({
        energyEffectAnimationEnabled: false,
      });
      createSetup();
      await createAndAppendApp();

      assertEquals(
          GlifAnimationState.SPINNER_ONLY,
          app.$.searchbox.contextMenuGlifAnimationState);
      assertEquals(
          0, handler.getCallCount('canShowRealboxContextMenuAnimation'));
      assertEquals(
          0,
          handler.getCallCount('recordRealboxContextMenuAnimationImpression'));

      const actionChips = app.shadowRoot.querySelector('ntp-action-chips');
      assertTrue(!!actionChips);
      actionChips.dispatchEvent(new CustomEvent(
          'action-chips-retrieval-state-changed',
          {detail: {state: ActionChipsRetrievalState.UPDATED}}));
      await microtasksFinished();
      assertEquals(
          GlifAnimationState.STARTED,
          app.$.searchbox.contextMenuGlifAnimationState);
      assertEquals(
          1,
          handler.getCallCount('recordRealboxContextMenuAnimationImpression'));
      const [shown] =
          handler.getArgs('recordRealboxContextMenuAnimationImpression');
      assertTrue(shown);
    });
  });
});
