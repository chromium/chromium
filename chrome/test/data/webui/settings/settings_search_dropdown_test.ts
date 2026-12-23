// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// clang-format off
import type {CrIconElement} from 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
import type {CrA11yAnnouncerMessagesSentEvent, Route, SearchResult, SettingsSearchDropdownElement} from 'chrome://settings/settings.js';
import {getAnnouncerInstance, loadTimeData, resetPageVisibilityForTesting, resetRouterForTesting, Router, routes, SettingId, settingsSearchBrowserProxyFactory, SettingsSearchManagerImpl} from 'chrome://settings/settings.js';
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

const appearance = createSearchResult({
  id: SettingId.kAppearance,
  title: 'Appearance',
  breadcrumbs: [],
});
const theme = createSearchResult({title: 'Theme', breadcrumbs: ['Appearance']});
const fontSize = createSearchResult({
  id: SettingId.kFontSize,
  title: 'Font size',
  breadcrumbs: ['Appearance', 'Customize fonts'],
});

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

  function assertTitleMatches(
      title: HTMLElement, expectedTitle: string, expectedMatches: string[]) {
    assertEquals(expectedTitle, title.textContent);
    assertDeepEquals(
        expectedMatches,
        Array.from(title.querySelectorAll('.match'), el => el.textContent));
  }

  async function simulateSearchQuery(query: string) {
    dropdown.query = query;
    await microtasksFinished();
  }

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    resetSettingsState();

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

  test('ReflectsOpenAttributeWhenVisible', async () => {
    assertFalse(dropdown.open);
    assertFalse(dropdown.hasAttribute('open'));

    handler.setSearchResults([createSearchResult({title: 'Theme'})]);
    await simulateSearchQuery('theme');
    assertTrue(dropdown.open);
    assertTrue(dropdown.hasAttribute('open'));

    dropdown.hide();
    await microtasksFinished();
    assertFalse(dropdown.open);
    assertFalse(dropdown.hasAttribute('open'));

    dropdown.show();
    await microtasksFinished();
    assertTrue(dropdown.open);
    assertTrue(dropdown.hasAttribute('open'));

    handler.setSearchResults([]);
    await simulateSearchQuery('xyz');
    assertFalse(dropdown.open);
    assertFalse(dropdown.hasAttribute('open'));
  });

  test('RendersPlainTitleWithoutMatchRanges', async () => {
    handler.setSearchResults([createSearchResult({
      title: 'Gemini in Chrome',
      titleMatchRanges: [],
    })]);
    await simulateSearchQuery('ai');

    const title =
        dropdown.$.dropdown.querySelector<HTMLElement>('.result-title');
    assertTrue(!!title);
    assertTitleMatches(title, 'Gemini in Chrome', []);
  });

  test('BoldsTitleMatchRanges', async () => {
    handler.setSearchResults([
      createSearchResult({
        id: SettingId.kFontSize,
        title: 'Fonts',
        titleMatchRanges: [{start: 0, end: 4}],
      }),
      createSearchResult({
        id: SettingId.kThemes,
        title: 'Theme',
        titleMatchRanges: [{start: 0, end: 5}],
      }),
      createSearchResult({
        id: SettingId.kAppearance,
        title: 'Google Search AI Mode',
        titleMatchRanges: [{start: 14, end: 16}],
      }),
      createSearchResult({
        id: SettingId.kShowBookmarksBar,
        title: 'Show bookmarks bar',
        titleMatchRanges: [{start: 0, end: 4}, {start: 15, end: 18}],
      }),
    ]);
    // The dropdown renders titleMatchRanges verbatim regardless of the query.
    await simulateSearchQuery('ai');

    const titles =
        dropdown.$.dropdown.querySelectorAll<HTMLElement>('.result-title');
    assertEquals(4, titles.length);

    assertTitleMatches(titles[0]!, 'Fonts', ['Font']);
    assertTitleMatches(titles[1]!, 'Theme', ['Theme']);
    assertTitleMatches(titles[2]!, 'Google Search AI Mode', ['AI']);
    assertTitleMatches(titles[3]!, 'Show bookmarks bar', ['Show', 'bar']);
  });
});

suite('SettingsSearchDropdownKeyboard', () => {
  let dropdown: SettingsSearchDropdownElement;
  let handler: TestSettingsSearchHandler;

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
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    resetSettingsState();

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

suite('SettingsSearchDropdownAnnouncements', () => {
  let dropdown: SettingsSearchDropdownElement;
  let handler: TestSettingsSearchHandler;

  function whenAnnounced(): Promise<CrA11yAnnouncerMessagesSentEvent> {
    return eventToPromise('cr-a11y-announcer-messages-sent', document.body);
  }

  // Only for queries that run a new search, which is announced.
  async function simulateSearchQuery(query: string) {
    const announced = whenAnnounced();
    dropdown.query = query;
    await microtasksFinished();
    await announced;
  }

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    resetSettingsState();

    handler = new TestSettingsSearchHandler();
    handler.setSearchResults([appearance, theme, fontSize]);
    settingsSearchBrowserProxyFactory.setInstance({handler});
    SettingsSearchManagerImpl.resetInstanceForTesting();

    dropdown = createDropdown();
    await microtasksFinished();
  });

  test('AnnouncesResultCountPlural', async () => {
    const announced = whenAnnounced();
    dropdown.query = 'theme';
    assertDeepEquals(
        [loadTimeData.getStringF('searchResultsPlural', 3, 'theme')],
        (await announced).detail.messages);
  });

  test('AnnouncesSingleResult', async () => {
    handler.setSearchResults([theme]);
    const announced = whenAnnounced();
    dropdown.query = 'theme';
    assertDeepEquals(
        [loadTimeData.getStringF('searchResultsSingular', 'theme')],
        (await announced).detail.messages);
  });

  test('AnnouncesNoResults', async () => {
    handler.setSearchResults([]);
    const announced = whenAnnounced();
    dropdown.query = 'xyz';
    assertDeepEquals(
        [loadTimeData.getString('searchNoResults')],
        (await announced).detail.messages);
  });

  test('DoesNotAnnounceShortQuery', async () => {
    await simulateSearchQuery('appearance');

    // A short query cancels any pending search without announcing its late
    // response, and forgets the last announced query so retyping it announces
    // again.
    const announced = whenAnnounced();
    const pending = new PromiseResolver<{results: SearchResult[]}>();
    handler.setSearchResponsePromise(pending.promise);
    dropdown.query = 'font';
    await microtasksFinished();

    dropdown.query = 'a';
    await microtasksFinished();
    pending.resolve({results: [fontSize]});
    await microtasksFinished();
    assertFalse(isVisible(dropdown.$.dropdown));

    handler.setSearchResults([appearance, theme, fontSize]);
    dropdown.query = 'appearance';
    assertDeepEquals(
        [loadTimeData.getStringF('searchResultsPlural', 3, 'appearance')],
        (await announced).detail.messages);
  });

  test('DoesNotRepeatCountForSameQuery', async () => {
    await simulateSearchQuery('appearance');

    // A trailing space doesn't change the trimmed query that was searched.
    const announced = whenAnnounced();
    dropdown.query = 'appearance ';
    await microtasksFinished();
    dropdown.query = 'theme';
    assertDeepEquals(
        [loadTimeData.getStringF('searchResultsPlural', 3, 'theme')],
        (await announced).detail.messages);
  });

  test('DoesNotAnnounceCanceledSearch', async () => {
    const announced = whenAnnounced();
    handler.setSearchResponsePromise(
        new PromiseResolver<{results: SearchResult[]}>().promise);
    dropdown.query = 'font';
    await microtasksFinished();

    handler.setSearchResults([fontSize]);
    dropdown.query = 'font size';
    assertDeepEquals(
        [loadTimeData.getStringF('searchResultsSingular', 'font size')],
        (await announced).detail.messages);
  });

  test('DoesNotAnnounceWhenClosed', async () => {
    await simulateSearchQuery('theme');

    const announced = whenAnnounced();
    const response = new PromiseResolver<{results: SearchResult[]}>();
    handler.setSearchResponsePromise(response.promise);
    dropdown.query = 'font';
    await microtasksFinished();

    // The dropdown closes, e.g. on navigation, before the results arrive.
    Router.getInstance().navigateTo(routes.FONTS);
    await microtasksFinished();
    response.resolve({results: [fontSize]});
    await microtasksFinished();

    // Reopening the dropdown while starting a new search announces the new
    // query (including repeating the previously announced query) without
    // announcing the dismissed results.
    dropdown.show();
    handler.setSearchResults([appearance, theme, fontSize]);
    dropdown.query = 'theme';
    assertDeepEquals(
        [loadTimeData.getStringF('searchResultsPlural', 3, 'theme')],
        (await announced).detail.messages);
  });

  test('AnnouncesResultCountOnReopen', async () => {
    await simulateSearchQuery('appearance');

    dropdown.hide();
    await microtasksFinished();

    let announced = whenAnnounced();
    dropdown.selectNext();
    assertDeepEquals(
        [loadTimeData.getStringF('searchResultsPlural', 3, 'appearance')],
        (await announced).detail.messages);

    // Results that arrived while closed are announced once the dropdown
    // reopens.
    dropdown.hide();
    await microtasksFinished();
    handler.setSearchResults([fontSize]);
    dropdown.query = 'font';
    await microtasksFinished();

    announced = whenAnnounced();
    dropdown.show();
    assertDeepEquals(
        [loadTimeData.getStringF('searchResultsSingular', 'font')],
        (await announced).detail.messages);
  });

  test('AnnouncesSelectedResult', async () => {
    await simulateSearchQuery('appearance');

    let announced = whenAnnounced();
    dropdown.selectNext();
    assertDeepEquals(['Appearance'], (await announced).detail.messages);

    announced = whenAnnounced();
    dropdown.selectPrevious();
    assertDeepEquals(
        ['Font size', 'Appearance, Customize fonts'],
        (await announced).detail.messages);
  });

  test('AnnouncesOnlyFinalSelectionWhenMovingQuickly', async () => {
    await simulateSearchQuery('appearance');

    const announced = whenAnnounced();
    // Select in one task, so that the announcement delay can't expire in
    // between.
    dropdown.selectNext();
    dropdown.selectNext();
    dropdown.selectNext();
    assertDeepEquals(
        ['Font size', 'Appearance, Customize fonts'],
        (await announced).detail.messages);
  });

  test('CancelsSelectionAnnouncementOnHide', async () => {
    await simulateSearchQuery('appearance');

    const announced = whenAnnounced();
    dropdown.selectNext();
    dropdown.hide();
    await microtasksFinished();

    // Reopening schedules a default-timeout (150ms) count announcement without
    // clearing the selection timeout, so an uncanceled 100ms selection timer
    // would fire first.
    dropdown.show();
    assertDeepEquals(
        [loadTimeData.getStringF('searchResultsPlural', 3, 'appearance')],
        (await announced).detail.messages);
  });

  test('CancelsSelectionAnnouncementOnNewResults', async () => {
    await simulateSearchQuery('appearance');

    const announced = whenAnnounced();
    dropdown.selectNext();
    handler.setSearchResults([fontSize]);
    dropdown.query = 'font';
    assertDeepEquals(
        [loadTimeData.getStringF('searchResultsSingular', 'font')],
        (await announced).detail.messages);
  });

  test(
      'PointerEnterCancelsSelectionAnnouncementAndDoesNotAnnounce',
      async () => {
        await simulateSearchQuery('appearance');
        const rows =
            dropdown.$.dropdown.querySelectorAll<HTMLElement>('.result');
        assertEquals(3, rows.length);

        // Queue a default-timeout (150ms) sentinel announcement so any
        // uncanceled 100ms selection timer or hover announcement would fire
        // before or be batched with it.
        let announced = whenAnnounced();
        dropdown.selectNext();
        rows[1]!.dispatchEvent(new PointerEvent('pointerenter'));
        getAnnouncerInstance().announce('sentinel');
        assertDeepEquals(['sentinel'], (await announced).detail.messages);

        // Hovering without a prior keyboard selection also does not announce.
        announced = whenAnnounced();
        rows[2]!.dispatchEvent(new PointerEvent('pointerenter'));
        getAnnouncerInstance().announce('sentinel');
        assertDeepEquals(['sentinel'], (await announced).detail.messages);
      });

  test('PointerLeaveCancelsSelectionAnnouncement', async () => {
    await simulateSearchQuery('appearance');

    const announced = whenAnnounced();
    dropdown.selectNext();
    dropdown.$.dropdown.dispatchEvent(new PointerEvent('pointerleave'));
    getAnnouncerInstance().announce('sentinel');
    assertDeepEquals(['sentinel'], (await announced).detail.messages);
  });
});
