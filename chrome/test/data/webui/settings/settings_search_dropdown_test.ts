// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// clang-format off
import type {CrIconElement} from 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
import type {Route, SearchResult, SettingsSearchDropdownElement} from 'chrome://settings/settings.js';
import {loadTimeData, resetPageVisibilityForTesting, resetRouterForTesting, Router, routes, SettingId, settingsSearchBrowserProxyFactory, SettingsSearchManagerImpl} from 'chrome://settings/settings.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {createSearchResult, ignoreTrustedPointerEvents, TestSettingsSearchHandler} from './test_settings_search_handler.js';
// clang-format on

function resetSettingsState() {
  // The dropdown is only shown with SettingsRefresh2026 enabled, see
  // IsSettingsSearch2026Enabled() in chrome/browser/ui/ui_features.cc.
  loadTimeData.overrideValues({settingsRefresh2026: 'settings-refresh-2026'});
  resetPageVisibilityForTesting();
  resetRouterForTesting();
}

function createDropdown(): SettingsSearchDropdownElement {
  const dropdown = document.createElement('settings-search-dropdown');
  document.body.appendChild(dropdown);
  ignoreTrustedPointerEvents(dropdown);
  return dropdown;
}

suite('SettingsSearchDropdown', () => {
  let dropdown: SettingsSearchDropdownElement;
  let handler: TestSettingsSearchHandler;

  function getRowTitles(): string[] {
    return Array.from(
        dropdown.$.dropdown.querySelectorAll<HTMLElement>('.result-title'),
        el => el.textContent.trim());
  }

  function getRowBreadcrumbs(): string[] {
    return Array.from(
        dropdown.$.dropdown.querySelectorAll<HTMLElement>('.result'), row => {
          const breadcrumbs =
              row.querySelector<HTMLElement>('.result-breadcrumbs');
          return breadcrumbs ? breadcrumbs.textContent.trim() : '';
        });
  }

  function getRowIcons(): string[] {
    return Array.from(
        dropdown.$.dropdown.querySelectorAll<CrIconElement>('.result-icon'),
        el => {
          // No <svg> is rendered if the iconset doesn't have an icon of that
          // name.
          assertTrue(!!el.shadowRoot.querySelector('svg'), el.icon);
          return el.icon;
        });
  }

  async function simulateSearchQuery(query: string) {
    dropdown.query = query;
    await microtasksFinished();
  }

  setup(() => {
    resetSettingsState();

    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    handler = new TestSettingsSearchHandler();
    settingsSearchBrowserProxyFactory.setInstance({handler});
    SettingsSearchManagerImpl.resetInstanceForTesting();
    dropdown = createDropdown();
  });

  test('DoesNotSearchOnInitialization', async () => {
    const queries: string[] = [];
    SettingsSearchManagerImpl.setInstance({
      search(query: string) {
        queries.push(query);
        return Promise.resolve({query, results: [], canceled: false});
      },
      clear() {},
    });
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    dropdown = createDropdown();
    await microtasksFinished();
    assertDeepEquals([], queries);
  });

  test('ShowsSearchResults', async () => {
    assertFalse(isVisible(dropdown.$.dropdown));
    assertDeepEquals([], getRowTitles());
    assertDeepEquals([], getRowBreadcrumbs());

    handler.setSearchResults([
      createSearchResult({
        id: SettingId.kAppearance,
        title: 'Appearance',
        breadcrumbs: [],
      }),
      createSearchResult({title: 'Theme', breadcrumbs: ['Appearance']}),
      createSearchResult({
        id: SettingId.kFontSize,
        title: 'Font size',
        breadcrumbs: ['Appearance', 'Customize fonts'],
      }),
    ]);
    await simulateSearchQuery('appearance');
    assertTrue(isVisible(dropdown.$.dropdown));
    assertDeepEquals(['Appearance', 'Theme', 'Font size'], getRowTitles());
    assertDeepEquals(
        ['', 'Appearance', 'Appearance > Customize fonts'],
        getRowBreadcrumbs());
  });

  test('ClearsResultsForShortQuery', async () => {
    handler.setSearchResults([createSearchResult({title: 'Theme'})]);
    await simulateSearchQuery('te');
    assertTrue(isVisible(dropdown.$.dropdown));
    assertDeepEquals(['Theme'], getRowTitles());

    await simulateSearchQuery('t');
    assertFalse(isVisible(dropdown.$.dropdown));
    assertDeepEquals([], getRowTitles());
  });

  test('ReplacesPreviousResults', async () => {
    handler.setSearchResults([createSearchResult({title: 'Theme'})]);
    await simulateSearchQuery('theme');
    assertDeepEquals(['Theme'], getRowTitles());

    handler.setSearchResults(
        [createSearchResult({id: SettingId.kFontSize, title: 'Font size'})]);
    await simulateSearchQuery('font');
    assertDeepEquals(['Font size'], getRowTitles());
  });

  test('KeepsResultsWhileNewerSearchIsPending', async () => {
    handler.setSearchResults([createSearchResult({title: 'Theme'})]);
    await simulateSearchQuery('theme');
    assertDeepEquals(['Theme'], getRowTitles());

    // Starting a newer search cancels the pending one right away, before the
    // newer results arrive.
    handler.setSearchResponsePromise(
        new PromiseResolver<{results: SearchResult[]}>().promise);
    await simulateSearchQuery('font');

    const newerResponse = new PromiseResolver<{results: SearchResult[]}>();
    handler.setSearchResponsePromise(newerResponse.promise);
    await simulateSearchQuery('font size');
    assertDeepEquals(['Theme'], getRowTitles());

    newerResponse.resolve({
      results:
          [createSearchResult({id: SettingId.kFontSize, title: 'Font size'})],
    });
    await microtasksFinished();
    assertDeepEquals(['Font size'], getRowTitles());
  });

  test('ShowsSideNavIconForSectionRoute', async () => {
    handler.setSearchResults(
        [createSearchResult({route: routes.APPEARANCE.path})]);
    await simulateSearchQuery('theme');
    assertDeepEquals(['settings:palette'], getRowIcons());
  });

  test('HidesResultsWithUnknownRoute', async () => {
    handler.setSearchResults([
      createSearchResult({title: 'Theme', route: routes.APPEARANCE.path}),
      createSearchResult({title: 'Gone', route: '/doesNotExist'}),
    ]);
    await simulateSearchQuery('theme');
    assertDeepEquals(['Theme'], getRowTitles());
  });

  test('ShowsSideNavIconForSubpageWithoutIcon', async () => {
    handler.setSearchResults([createSearchResult({route: routes.FONTS.path})]);
    await simulateSearchQuery('font');
    assertDeepEquals(['settings:accessibility'], getRowIcons());
  });

  test('ShowsSubpageIcon', async () => {
    // These are subpages of PRIVACY, even though their paths don't start with
    // its path.
    handler.setSearchResults([
      createSearchResult({route: routes.CLEAR_BROWSER_DATA.path}),
      createSearchResult({route: routes.COOKIES.path}),
      createSearchResult({route: routes.SECURITY.path}),
    ]);
    await simulateSearchQuery('privacy');
    assertDeepEquals(
        ['cr:delete', 'privacy:cookie', 'privacy:lock'], getRowIcons());
  });

  test('ShowsClosestSubpageIconForNestedSubpageRoute', async () => {
    // SITE_SETTINGS_ALL has no icon of its own, so it uses the icon of
    // SITE_SETTINGS.
    handler.setSearchResults([
      createSearchResult({route: routes.SITE_SETTINGS_ALL.path}),
      createSearchResult({route: routes.SITE_SETTINGS_CAMERA.path}),
    ]);
    await simulateSearchQuery('site');
    assertDeepEquals(['privacy:page-info', 'cr:videocam'], getRowIcons());
  });

  test('ShowsSideNavIconForHomeSubpageRoute', async () => {
    handler.setSearchResults([createSearchResult({route: routes.SYNC.path})]);
    await simulateSearchQuery('sync');
    assertDeepEquals(['settings20:home'], getRowIcons());
  });

  test('ShowsSideNavIconForMovedRoute', async () => {
    // SettingsRefresh2026 moves RESET_DIALOG from under RESET to under GENERAL.
    handler.setSearchResults(
        [createSearchResult({route: routes.RESET_DIALOG.path})]);
    await simulateSearchQuery('reset');
    assertDeepEquals(['cr:settings-filled'], getRowIcons());
  });

  test('ClosesOnNavigation', async () => {
    handler.setSearchResults([createSearchResult({title: 'Theme'})]);
    await simulateSearchQuery('theme');
    assertTrue(isVisible(dropdown.$.dropdown));

    Router.getInstance().navigateTo(routes.FONTS);
    await microtasksFinished();
    assertFalse(isVisible(dropdown.$.dropdown));

    // Changing the query alone doesn't reopen it (e.g. a debounced search
    // arriving after blur); calling show() does.
    await simulateSearchQuery('themes');
    assertFalse(isVisible(dropdown.$.dropdown));

    dropdown.show();
    await microtasksFinished();
    assertTrue(isVisible(dropdown.$.dropdown));
  });

  test('NavigatesToClickedResult', async () => {
    handler.setSearchResults([
      createSearchResult({title: 'Theme', route: routes.APPEARANCE.path}),
      createSearchResult({
        id: SettingId.kFontSize,
        title: 'Font size',
        route: routes.FONTS.path,
      }),
    ]);
    await simulateSearchQuery('font');
    assertEquals(routes.BASIC, Router.getInstance().getCurrentRoute());

    const rows = dropdown.$.dropdown.querySelectorAll<HTMLElement>('.result');
    assertEquals(2, rows.length);
    rows[1]!.click();
    await microtasksFinished();
    assertEquals(routes.FONTS, Router.getInstance().getCurrentRoute());
    assertEquals(
        `settingId=${SettingId.kFontSize}`,
        Router.getInstance().getQueryParameters().toString());
    assertFalse(isVisible(dropdown.$.dropdown));
  });

  test('FiresSearchResultSelectedBeforeNavigating', async () => {
    handler.setSearchResults([createSearchResult({
      id: SettingId.kFontSize,
      title: 'Font size',
      route: routes.FONTS.path,
    })]);
    await simulateSearchQuery('font');

    const routesWhenFired: Route[] = [];
    dropdown.addEventListener('search-result-selected', () => {
      routesWhenFired.push(Router.getInstance().getCurrentRoute());
    });
    const row = dropdown.$.dropdown.querySelector<HTMLElement>('.result');
    assertTrue(!!row);
    row.click();
    assertDeepEquals([routes.BASIC], routesWhenFired);
    assertEquals(routes.FONTS, Router.getInstance().getCurrentRoute());
  });

  test('ReplacesHistoryEntryForResultOnCurrentPage', async () => {
    Router.getInstance().navigateTo(routes.APPEARANCE);
    const historyLength = window.history.length;
    handler.setSearchResults([createSearchResult({
      id: SettingId.kThemes,
      title: 'Theme',
      route: routes.APPEARANCE.path,
    })]);
    await simulateSearchQuery('theme');

    const row = dropdown.$.dropdown.querySelector<HTMLElement>('.result');
    assertTrue(!!row);
    row.click();
    await microtasksFinished();
    assertEquals(routes.APPEARANCE, Router.getInstance().getCurrentRoute());
    assertEquals(
        `settingId=${SettingId.kThemes}`,
        Router.getInstance().getQueryParameters().toString());
    assertEquals(historyLength, window.history.length);
    assertFalse(isVisible(dropdown.$.dropdown));
  });
});

suite('SettingsSearchDropdownKeyboard', () => {
  let dropdown: SettingsSearchDropdownElement;
  let handler: TestSettingsSearchHandler;

  const appearance = createSearchResult({
    id: SettingId.kAppearance,
    title: 'Appearance',
    breadcrumbs: [],
  });
  const theme =
      createSearchResult({title: 'Theme', breadcrumbs: ['Appearance']});
  const fontSize = createSearchResult({
    id: SettingId.kFontSize,
    title: 'Font size',
    breadcrumbs: ['Appearance', 'Customize fonts'],
  });

  function getSelectedTitles(): string[] {
    return Array.from(
        dropdown.$.dropdown.querySelectorAll<HTMLElement>(
            '.result[aria-selected="true"] .result-title'),
        el => el.textContent.trim());
  }

  async function simulateSearchQuery(query: string) {
    dropdown.query = query;
    await microtasksFinished();
  }

  setup(async () => {
    resetSettingsState();

    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    handler = new TestSettingsSearchHandler();
    handler.setSearchResults([appearance, theme, fontSize]);
    settingsSearchBrowserProxyFactory.setInstance({handler});
    SettingsSearchManagerImpl.resetInstanceForTesting();

    dropdown = createDropdown();
    await microtasksFinished();
    await simulateSearchQuery('appearance');
  });

  test('SelectNextAndSelectPreviousSelectResults', async () => {
    assertDeepEquals([], getSelectedTitles());

    assertTrue(dropdown.selectNext());
    await microtasksFinished();
    assertDeepEquals(['Appearance'], getSelectedTitles());

    assertTrue(dropdown.selectNext());
    await microtasksFinished();
    assertDeepEquals(['Theme'], getSelectedTitles());

    assertTrue(dropdown.selectPrevious());
    await microtasksFinished();
    assertDeepEquals(['Appearance'], getSelectedTitles());
  });

  test('SelectNextWrapsToFirstResult', async () => {
    dropdown.selectNext();
    dropdown.selectNext();
    dropdown.selectNext();
    await microtasksFinished();
    assertDeepEquals(['Font size'], getSelectedTitles());

    dropdown.selectNext();
    await microtasksFinished();
    assertDeepEquals(['Appearance'], getSelectedTitles());
  });

  test('SelectPreviousWrapsToLastResult', async () => {
    dropdown.selectPrevious();
    await microtasksFinished();
    assertDeepEquals(['Font size'], getSelectedTitles());
  });

  test('NewResultsClearSelection', async () => {
    dropdown.selectNext();
    await microtasksFinished();
    assertDeepEquals(['Appearance'], getSelectedTitles());

    handler.setSearchResults([theme]);
    await simulateSearchQuery('theme');
    assertDeepEquals([], getSelectedTitles());
  });

  test('NavigateToSelectedNavigatesToSelectedResult', async () => {
    dropdown.selectNext();
    dropdown.selectNext();

    // Fired so that <settings-ui> keeps the query, as when clicking a result.
    const whenSelected = eventToPromise('search-result-selected', dropdown);
    assertTrue(dropdown.navigateToSelected());
    await whenSelected;
    await microtasksFinished();
    const router = Router.getInstance();
    assertEquals(theme.route, router.getCurrentRoute().path);
    assertEquals(
        `settingId=${theme.id}`, router.getQueryParameters().toString());
    assertFalse(isVisible(dropdown.$.dropdown));
  });

  test('NavigateToSelectedNavigatesToFirstResultWithoutSelection', () => {
    assertTrue(dropdown.navigateToSelected());
    const router = Router.getInstance();
    assertEquals(appearance.route, router.getCurrentRoute().path);
    assertEquals(
        `settingId=${appearance.id}`, router.getQueryParameters().toString());
  });

  test('DoesNothingWhenClosed', async () => {
    // Navigating closes the dropdown.
    Router.getInstance().navigateTo(routes.ABOUT);
    await microtasksFinished();
    assertFalse(isVisible(dropdown.$.dropdown));

    assertFalse(dropdown.selectPrevious());
    assertFalse(dropdown.navigateToSelected());
    await microtasksFinished();
    assertFalse(isVisible(dropdown.$.dropdown));
    assertEquals(routes.ABOUT, Router.getInstance().getCurrentRoute());
  });

  test('ShowAndHideResults', async () => {
    dropdown.hide();
    await microtasksFinished();
    assertFalse(isVisible(dropdown.$.dropdown));

    dropdown.show();
    await microtasksFinished();
    assertTrue(isVisible(dropdown.$.dropdown));
  });

  test('ShowDoesNotShowDropdownWithoutResults', async () => {
    handler.setSearchResults([]);
    await simulateSearchQuery('xyz');

    dropdown.hide();
    await microtasksFinished();
    dropdown.show();
    await microtasksFinished();
    assertFalse(isVisible(dropdown.$.dropdown));
  });

  test('SelectNextReopensWithoutSelecting', async () => {
    dropdown.hide();
    await microtasksFinished();

    assertTrue(dropdown.selectNext());
    await microtasksFinished();
    assertTrue(isVisible(dropdown.$.dropdown));
    assertDeepEquals([], getSelectedTitles());

    dropdown.selectNext();
    await microtasksFinished();
    assertDeepEquals(['Appearance'], getSelectedTitles());
  });

  test('PreventsDefaultOnResultPointerdown', () => {
    // Keeps focus in the search field, so that the dropdown isn't closed
    // before the click.
    const row = dropdown.$.dropdown.querySelector<HTMLElement>('.result');
    assertTrue(!!row);
    const e = new PointerEvent(
        'pointerdown', {bubbles: true, composed: true, cancelable: true});
    row.dispatchEvent(e);
    assertTrue(e.defaultPrevented);
  });

  test('DoesNothingWithoutResults', async () => {
    handler.setSearchResults([]);
    await simulateSearchQuery('xyz');
    assertFalse(isVisible(dropdown.$.dropdown));

    assertFalse(dropdown.selectNext());
    assertFalse(dropdown.selectPrevious());
    assertFalse(dropdown.navigateToSelected());
    assertEquals(routes.BASIC, Router.getInstance().getCurrentRoute());
  });

  test('ReopeningClearsSelection', async () => {
    dropdown.selectNext();
    dropdown.selectNext();
    await microtasksFinished();
    assertDeepEquals(['Theme'], getSelectedTitles());

    // Navigating closes the dropdown.
    Router.getInstance().navigateTo(routes.ABOUT);
    await microtasksFinished();
    assertFalse(isVisible(dropdown.$.dropdown));

    // Reopening the dropdown clears the previous selection.
    dropdown.show();
    await microtasksFinished();
    assertTrue(isVisible(dropdown.$.dropdown));
    assertDeepEquals([], getSelectedTitles());

    // Selection starts from the top after reopening.
    dropdown.selectNext();
    await microtasksFinished();
    assertDeepEquals(['Appearance'], getSelectedTitles());
  });

  test('PointerEnterSelectsResult', async () => {
    dropdown.selectNext();
    await microtasksFinished();
    assertDeepEquals(['Appearance'], getSelectedTitles());

    const rows = dropdown.$.dropdown.querySelectorAll<HTMLElement>('.result');
    const fontSizeRow = rows[2];
    assertTrue(!!fontSizeRow);
    fontSizeRow.dispatchEvent(new PointerEvent('pointerenter'));
    await microtasksFinished();
    assertDeepEquals(['Font size'], getSelectedTitles());

    assertTrue(dropdown.navigateToSelected());
    assertEquals(
        `settingId=${fontSize.id}`,
        Router.getInstance().getQueryParameters().toString());
  });

  test('PointerLeaveClearsSelection', async () => {
    const rows = dropdown.$.dropdown.querySelectorAll<HTMLElement>('.result');
    const fontSizeRow = rows[2];
    assertTrue(!!fontSizeRow);
    fontSizeRow.dispatchEvent(new PointerEvent('pointerenter'));
    await microtasksFinished();
    assertDeepEquals(['Font size'], getSelectedTitles());

    dropdown.$.dropdown.dispatchEvent(new PointerEvent('pointerleave'));
    await microtasksFinished();
    assertDeepEquals([], getSelectedTitles());

    // Without a selection, navigating opens the first result.
    assertTrue(dropdown.navigateToSelected());
    assertEquals(
        `settingId=${appearance.id}`,
        Router.getInstance().getQueryParameters().toString());
  });
});
