// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://settings/settings.js';

import type {Route, SettingsMainElement} from 'chrome://settings/settings.js';
import {loadTimeData, pageVisibility, PrefService, PrefValues, resetPageVisibilityForTesting, resetRouterForTesting, Router, routes, setSearchManagerForTesting} from 'chrome://settings/settings.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestSearchManager} from './test_search_manager.js';

suite('SettingsMain', function() {
  const initialSettingsRefresh2026 =
      loadTimeData.getString('settingsRefresh2026');
  let searchManager: TestSearchManager;
  let settingsMain: SettingsMainElement;

  function createSettingsMain(
      overrides?: Record<string, unknown>, getInitialRoute?: () => Route) {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;

    loadTimeData.overrideValues(Object.assign(
        {
          isGuest: false,
          settingsRefresh2026: initialSettingsRefresh2026,
          showAiPage: false,
          showResetProfileBanner: false,
        },
        overrides || {}));
    resetPageVisibilityForTesting();
    resetRouterForTesting();

    searchManager = new TestSearchManager();
    setSearchManagerForTesting(searchManager);
    Router.getInstance().navigateTo(
        getInitialRoute ? getInitialRoute() : routes.BASIC);
    settingsMain = document.createElement('settings-main');
    settingsMain.toolbarSpinnerActive = false;
    document.body.appendChild(settingsMain);
  }

  setup(function() {
    createSettingsMain();
    return settingsMain.whenViewSwitchingDone();
  });

  teardown(function() {
    settingsMain.remove();
    loadTimeData.overrideValues(
        {settingsRefresh2026: initialSettingsRefresh2026});
    resetPageVisibilityForTesting();
    resetRouterForTesting();
  });

  test('UpdatesActiveViewWhenRouteChanges', async function() {
    function assertActive(pluginTag: string, path: string) {
      assertTrue(
          !!settingsMain.shadowRoot.querySelector(
              `.active[slot=view] > ${pluginTag}`),
          `Element '${pluginTag}' was not active for route '${path}'`);
      assertFalse(!!settingsMain.shadowRoot.querySelector(
          `.active[slot=view] > :not(${pluginTag}, dom-if)`));
    }

    const routesToVisit: Array<{route: Route, pluginTag: string}> = [
      {route: routes.PEOPLE, pluginTag: 'settings-people-page-index'},
      {route: routes.BASIC, pluginTag: 'settings-people-page-index'},
      {route: routes.PRIVACY, pluginTag: 'settings-privacy-page-index'},
      {
        route: routes.AUTOFILL,
        pluginTag: 'settings-autofill-page-index',
      },
      {route: routes.PERFORMANCE, pluginTag: 'settings-performance-page-index'},
      {route: routes.APPEARANCE, pluginTag: 'settings-appearance-page-index'},
      {route: routes.SEARCH, pluginTag: 'settings-search-page-index'},
      // <if expr="not is_chromeos">
      {
        route: routes.DEFAULT_BROWSER,
        pluginTag: 'settings-default-browser-page',
      },
      // </if>
      {route: routes.ON_STARTUP, pluginTag: 'settings-on-startup-page'},
      // <if expr="is_chromeos">
      {
        route: routes.LANGUAGES,
        pluginTag: 'settings-languages-page-index-cros',
      },
      // </if>
      // <if expr="not is_chromeos">
      {route: routes.LANGUAGES, pluginTag: 'settings-languages-page-index'},
      // </if>
      {route: routes.DOWNLOADS, pluginTag: 'settings-downloads-page'},
      {route: routes.ACCESSIBILITY, pluginTag: 'settings-a11y-page-index'},
      // <if expr="not is_chromeos">
      {route: routes.SYSTEM, pluginTag: 'settings-system-page'},
      // </if>
      {route: routes.RESET, pluginTag: 'settings-reset-page'},
      {route: routes.ABOUT, pluginTag: 'settings-about-page'},
    ];

    for (const {route, pluginTag} of routesToVisit) {
      Router.getInstance().navigateTo(route);
      await settingsMain.whenViewSwitchingDone();
      assertActive(pluginTag, route.path);
    }
  });

  test('ShowAllViewsWhenSearching', async function() {
    // Check initial state.
    assertFalse(settingsMain.$.switcher.hasAttribute('show-all'));

    // Issue a search query. Expecting the cr-view-manager to show all views.
    await settingsMain.searchContents('foo');
    assertTrue(settingsMain.$.switcher.hasAttribute('show-all'));

    // Navigate to a subpage while search results are displayed. Expecting the
    // cr-view-manager to only show the active view.
    Router.getInstance().navigateTo(routes.FONTS);
    await microtasksFinished();
    assertFalse(settingsMain.$.switcher.hasAttribute('show-all'));

    // Navigate back to the search results. Expecting the cr-view-manager to
    // show all views.
    Router.getInstance().navigateToPreviousRoute();
    await microtasksFinished();
    assertTrue(settingsMain.$.switcher.hasAttribute('show-all'));

    // Clear the search query. Expecting the cr-view-manager to only show the
    // active view.
    await settingsMain.searchContents('');
    assertFalse(settingsMain.$.switcher.hasAttribute('show-all'));
  });

  function queryView(id: string): HTMLElement|null {
    return settingsMain.$.switcher.querySelector<HTMLElement>(
        `#${id}[slot=view]`);
  }

  test('RespectsVisibility', function() {
    function assertVisibilityRespected() {
      const viewIds: string[] = [
        'a11y', 'about', 'appearance', 'downloads', 'languages', 'onStartup',
        'people', 'performance', 'reset', 'search',

        // <if expr='not is_chromeos'>
        'defaultBrowser', 'system',
        // </if>
      ];

      for (const id of viewIds) {
        if (id === 'about' || id === 'search') {
          assertTrue(!!queryView(id));
          continue;
        }

        const visibiilty: Record<string, unknown> =
            (pageVisibility as Record<string, unknown>) || {};
        assertEquals(
            visibiilty[id] !== false, !!queryView(id),
            `Visibility check failed for view with id: '${id}'`);
      }

      assertFalse(!!queryView('general'));
    }

    // Case1: Default (non-guest mode)
    createSettingsMain({isGuest: false, settingsRefresh2026: ''});
    assertEquals(undefined, pageVisibility);
    assertVisibilityRespected();

    // Case2: Guest mode
    createSettingsMain({isGuest: true, settingsRefresh2026: ''});
    assertVisibilityRespected();
  });

  test('RespectsVisibilityRefresh2026', function() {
    function assertVisibilityRespected() {
      const viewIds: string[] = [
        'a11y',
        'about',
        'appearance',
        'general',
        'home',
        'languages',
        'performance',
        'search',
      ];

      for (const id of viewIds) {
        if (id === 'about' || id === 'search') {
          assertTrue(!!queryView(id));
          continue;
        }

        const visibiilty: Record<string, unknown> =
            (pageVisibility as Record<string, unknown>) || {};
        assertEquals(
            visibiilty[id] !== false, !!queryView(id),
            `Visibility check failed for view with id: '${id}'`);
      }

      assertFalse(!!queryView('downloads'));
      assertFalse(!!queryView('onStartup'));
      assertFalse(!!queryView('people'));
      assertFalse(!!queryView('reset'));
      // <if expr="not is_chromeos">
      assertFalse(!!queryView('defaultBrowser'));
      assertFalse(!!queryView('system'));
      // </if>
    }

    // Case1: Default (non-guest mode)
    createSettingsMain({
      isGuest: false,
      settingsRefresh2026: 'settings-refresh-2026',
    });
    assertEquals(undefined, pageVisibility);
    assertVisibilityRespected();

    // Case2: Guest mode
    createSettingsMain({
      isGuest: true,
      settingsRefresh2026: 'settings-refresh-2026',
    });
    assertVisibilityRespected();
  });

  test('RespectsShowAiPage', function() {
    assertFalse(loadTimeData.getBoolean('showAiPage'));
    assertFalse(!!queryView('ai'));

    createSettingsMain({showAiPage: true});
    assertTrue(!!queryView('ai'));
  });

  // Test which section is displayed when chrome://settings/ is visited.
  test('TopLevelRoute', async function() {
    await microtasksFinished();
    // Case1: Default (non-guest mode)
    assertFalse(loadTimeData.getBoolean('isGuest'));
    let active = settingsMain.$.switcher.querySelector<HTMLElement>(
        '.active[slot=view]');
    assertTrue(!!active);
    assertEquals('people', active.id);

    // Case2: Guest mode.
    createSettingsMain({isGuest: true});
    await settingsMain.whenViewSwitchingDone();
    active = settingsMain.$.switcher.querySelector<HTMLElement>(
        '.active[slot=view]');
    assertTrue(!!active);
    // <if expr="not is_chromeos">
    assertEquals('search', active.id);
    // </if>
    // <if expr="is_chromeos">
    assertEquals('privacy', active.id);
    // </if>
  });

  test('SettingsRefresh2026Views', async function() {
    createSettingsMain({
      isGuest: false,
      settingsRefresh2026: 'settings-refresh-2026',
    });
    await settingsMain.whenViewSwitchingDone();

    let active = settingsMain.$.switcher.querySelector<HTMLElement>(
        '.active[slot=view]');
    assertTrue(!!active);
    assertEquals('home', active.id);
    assertTrue(!!active.querySelector('settings-home-page-index'));
    assertFalse(!!active.querySelector('settings-people-page-index'));

    Router.getInstance().navigateTo(routes.GENERAL);
    await settingsMain.whenViewSwitchingDone();
    active = settingsMain.$.switcher.querySelector<HTMLElement>(
        '.active[slot=view]');
    assertTrue(!!active);
    assertEquals('general', active.id);
    assertTrue(!!active.querySelector('settings-general-page-index'));

    Router.getInstance().navigateTo(routes.FONTS);
    await settingsMain.whenViewSwitchingDone();
    active = settingsMain.$.switcher.querySelector<HTMLElement>(
        '.active[slot=view]');
    assertTrue(!!active);
    assertEquals('a11y', active.id);
    assertTrue(!!active.querySelector('settings-a11y-page-index'));

    Router.getInstance().navigateTo(routes.BASIC);
    await settingsMain.whenViewSwitchingDone();
    active = settingsMain.$.switcher.querySelector<HTMLElement>(
        '.active[slot=view]');
    assertTrue(!!active);
    assertEquals('home', active.id);
    assertTrue(!!active.querySelector('settings-home-page-index'));
  });

  test('SettingsRefresh2026GuestViews', async function() {
    createSettingsMain({
      isGuest: true,
      settingsRefresh2026: 'settings-refresh-2026',
    });
    await settingsMain.whenViewSwitchingDone();
    assertFalse(!!queryView('home'));
    assertFalse(!!queryView('people'));
    assertFalse(!!queryView('general'));
  });

  test('DoesNotRenderHomeAcrossSections_SettingsRefresh2026', async function() {
    createSettingsMain(
        {isGuest: false, settingsRefresh2026: 'settings-refresh-2026'},
        () => routes.PRIVACY);
    await settingsMain.whenViewSwitchingDone();

    assertTrue(
        !!settingsMain.shadowRoot.querySelector('settings-privacy-page-index'));
    assertFalse(
        !!settingsMain.shadowRoot.querySelector('settings-home-page-index'));
  });

  test('ResetProfileBannerShown', function() {
    assertFalse(!!settingsMain.shadowRoot.querySelector(
        'settings-reset-profile-banner'));
    createSettingsMain({showResetProfileBanner: true});
    assertTrue(!!settingsMain.shadowRoot.querySelector(
        'settings-reset-profile-banner'));
  });

  test('ManagedFootnoteVisibility', async function() {
    createSettingsMain({settingsRefresh2026: ''});
    await microtasksFinished();
    assertTrue(!!settingsMain.shadowRoot.querySelector('managed-footnote'));

    createSettingsMain({settingsRefresh2026: 'settings-refresh-2026'});
    await microtasksFinished();
    assertFalse(!!settingsMain.shadowRoot.querySelector('managed-footnote'));
  });

  test('KeepsVisitedPluginsConnectedInDom', async function() {
    createSettingsMain({settingsRefresh2026: ''});
    await settingsMain.whenViewSwitchingDone();

    // Unvisited plugins should not be rendered initially.
    assertEquals(
        null,
        settingsMain.shadowRoot.querySelector('settings-on-startup-page'));
    assertEquals(
        null, settingsMain.shadowRoot.querySelector('settings-reset-page'));

    // Visit On Startup and select "Continue where you left off".
    Router.getInstance().navigateTo(routes.ON_STARTUP);
    await settingsMain.whenViewSwitchingDone();
    const onStartupPage =
        settingsMain.shadowRoot.querySelector('settings-on-startup-page');
    assertTrue(!!onStartupPage);

    const prefService = PrefService.getInstance();
    await prefService.whenInitialized();
    await prefService.setPrefValue(
        'session.restore_on_startup', PrefValues.CONTINUE);
    await microtasksFinished();
    const radioGroup =
        onStartupPage.shadowRoot.querySelector('settings-radio-group');
    assertTrue(!!radioGroup);
    assertEquals(String(PrefValues.CONTINUE), radioGroup.selected);

    // Navigate to Reset and verify On Startup stays connected and observes
    // preference resets while inactive.
    Router.getInstance().navigateTo(routes.RESET);
    await settingsMain.whenViewSwitchingDone();
    assertTrue(onStartupPage.isConnected);
    assertEquals(
        onStartupPage,
        settingsMain.shadowRoot.querySelector('settings-on-startup-page'));

    await prefService.setPrefValue(
        'session.restore_on_startup', PrefValues.OPEN_NEW_TAB);
    await microtasksFinished();

    Router.getInstance().navigateTo(routes.ON_STARTUP);
    await settingsMain.whenViewSwitchingDone();
    assertEquals(String(PrefValues.OPEN_NEW_TAB), radioGroup.selected);
  });
});
