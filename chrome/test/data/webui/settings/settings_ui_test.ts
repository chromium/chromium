// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// clang-format off
import {COLORS_CSS_SELECTOR} from 'chrome://resources/cr_components/color_change_listener/colors_css_updater.js';
import type {CrDrawerElement, CrToolbarElement, CrToolbarSearchFieldElement, SearchResult, SettingsSearchDropdownElement, SettingsUiElement} from 'chrome://settings/settings.js';
import {loadTimeData, MAX_QUERY_LENGTH, MAX_SEARCH_RESULTS, resetRouterForTesting, Router, routes, SettingId, settingsSearchBrowserProxyFactory, SettingsSearchManagerImpl} from 'chrome://settings/settings.js';
import {assertDeepEquals, assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {keyDownOn} from 'chrome://webui-test/keyboard_mock_interactions.js';
import {eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {createSearchResult, ignoreTrustedPointerEvents, TestSettingsSearchHandler} from './test_settings_search_handler.js';
// clang-format on

/** @fileoverview Suite of tests for the Settings layout. */
suite('SettingsUIToolbarAndDrawer', function() {
  let ui: SettingsUiElement;
  let toolbar: CrToolbarElement;
  let drawer: CrDrawerElement;

  setup(function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    ui = document.createElement('settings-ui');
    document.body.appendChild(ui);
    toolbar = ui.$.toolbar;
    drawer = ui.$.drawer;
  });

  test('showing menu in toolbar is dependent on narrow mode', async function() {
    assertTrue(!!toolbar);
    toolbar.narrow = true;
    await microtasksFinished();
    assertTrue(toolbar.showMenu);

    toolbar.narrow = false;
    await microtasksFinished();
    assertFalse(toolbar.showMenu);
  });

  test('app drawer', async () => {
    assertEquals(null, ui.shadowRoot.querySelector('cr-drawer settings-menu'));
    assertFalse(drawer.open);

    const drawerOpened = eventToPromise('cr-drawer-opened', drawer);
    drawer.openDrawer();
    await drawerOpened;

    // Validate that dialog is open and menu is shown so it will animate.
    assertTrue(drawer.open);
    assertTrue(!!ui.shadowRoot.querySelector('cr-drawer settings-menu'));

    const drawerClosed = eventToPromise('close', drawer);
    drawer.cancel();
    await drawerClosed;

    // Drawer is closed, but menu is still stamped so
    // its contents remain visible as the drawer slides
    // out.
    assertTrue(!!ui.shadowRoot.querySelector('cr-drawer settings-menu'));
  });

  test('app drawer closes when exiting narrow mode', async () => {
    // Mimic narrow mode and open the drawer.
    toolbar.narrow = true;
    await microtasksFinished();

    const drawerOpened = eventToPromise('cr-drawer-opened', drawer);
    drawer.openDrawer();
    await drawerOpened;

    const drawerClosed = eventToPromise('close', drawer);
    toolbar.narrow = false;
    await drawerClosed;
    assertFalse(drawer.open);
  });
});

suite('SettingsUISearch', function() {
  let ui: SettingsUiElement;
  let toolbar: CrToolbarElement;
  let searchField: CrToolbarSearchFieldElement;

  setup(function() {
    loadTimeData.overrideValues({enableSettingsSearch2026: false});
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    ui = document.createElement('settings-ui');
    document.body.appendChild(ui);
    toolbar = ui.$.toolbar;
    searchField = toolbar.getSearchField();
  });

  test('URL initiated search propagates to search box', function() {
    assertEquals('', searchField.getSearchInput().value);

    const query = 'foo';
    Router.getInstance().navigateTo(
        routes.BASIC, new URLSearchParams(`search=${query}`));
    assertEquals(query, searchField.getSearchInput().value);
  });

  test('search box initiated search propagates to URL', function() {
    Router.getInstance().navigateTo(
        routes.BASIC, /* dynamicParams */ undefined,
        /* removeSearch */ true);
    assertEquals('', searchField.getSearchInput().value);
    assertFalse(Router.getInstance().getQueryParameters().has('search'));

    let value = 'GOOG';
    searchField.setValue(value);
    assertEquals(
        value, Router.getInstance().getQueryParameters().get('search'));

    // Test that overly long queries are truncated.
    value = value.repeat(300);
    searchField.setValue(value);
    assertEquals(
        value.substring(0, MAX_QUERY_LENGTH),
        Router.getInstance().getQueryParameters().get('search'));

    // Test that search queries are properly URL encoded.
    value = '+++';
    searchField.setValue(value);
    assertEquals(
        value, Router.getInstance().getQueryParameters().get('search'));
  });

  test('whitespace only search query is ignored', function() {
    searchField.setValue('    ');
    let urlParams = Router.getInstance().getQueryParameters();
    assertFalse(urlParams.has('search'));

    searchField.setValue('   foo');
    urlParams = Router.getInstance().getQueryParameters();
    assertEquals('foo', urlParams.get('search'));

    searchField.setValue('   foo ');
    urlParams = Router.getInstance().getQueryParameters();
    assertEquals('foo ', urlParams.get('search'));

    searchField.setValue('   ');
    urlParams = Router.getInstance().getQueryParameters();
    assertFalse(urlParams.has('search'));
  });

  test('MaintainsFocusOnMenus', async () => {
    // Start in non-narrow mode with focus in the left menu.
    toolbar.narrow = false;
    await microtasksFinished();
    ui.$.leftMenu.focusFirstItem();
    assertEquals(ui.$.leftMenu, ui.shadowRoot.activeElement);

    // Switch to narrow mode and test that focus moves to menu button.
    toolbar.narrow = true;
    await eventToPromise('focusin', toolbar);
    assertTrue(toolbar.isMenuFocused());

    // Switch back to non-narrow mode and test that focus moves to left menu.
    toolbar.narrow = false;
    await microtasksFinished();
    assertEquals(ui.$.leftMenu, ui.shadowRoot.activeElement);
  });
});

suite('WebuiRefresh2026', () => {
  const WEBUI_REFRESH_ATTR = 'webui-refresh-2026';
  let ui: SettingsUiElement;

  function createSettingsUi() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    ui = document.createElement('settings-ui');
    document.body.appendChild(ui);
  }

  test('Enabled', () => {
    loadTimeData.overrideValues({webuiRefresh2026: WEBUI_REFRESH_ATTR});
    createSettingsUi();

    assertNotEquals(null, document.body.querySelector(COLORS_CSS_SELECTOR));
  });

  test('Disabled', () => {
    loadTimeData.overrideValues({webuiRefresh2026: ''});
    createSettingsUi();

    assertEquals(null, document.body.querySelector(COLORS_CSS_SELECTOR));
  });
});

suite('SettingsRefresh2026', () => {
  let ui: SettingsUiElement;

  function createSettingsUi() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    ui = document.createElement('settings-ui');
    document.body.appendChild(ui);
  }

  test('NavMenuCollapseEnabled', async () => {
    loadTimeData.overrideValues({settingsRefresh2026: 'settings-refresh-2026'});
    resetRouterForTesting();
    createSettingsUi();

    ui.$.toolbar.narrow = false;
    await microtasksFinished();

    // In non-narrow mode, the left nav menu is neither hidden nor collapsed.
    assertFalse(ui.$.left.hasAttribute('hidden'));
    assertFalse(ui.$.left.hasAttribute('collapsed'));
    assertTrue(isVisible(ui.$.left));
    assertFalse(ui.$.leftMenu.collapsed);
    assertFalse(ui.$.leftMenu.hasAttribute('collapsed'));
    assertTrue(isVisible(ui.$.leftMenu));
    assertFalse(ui.$.toolbar.showMenu);

    ui.$.toolbar.narrow = true;
    await microtasksFinished();

    // The left nav menu should be collapsed but not hidden when
    // settings refresh is enabled.
    assertFalse(ui.$.left.hasAttribute('hidden'));
    assertTrue(ui.$.left.hasAttribute('collapsed'));
    assertTrue(isVisible(ui.$.left));
    assertTrue(ui.$.leftMenu.collapsed);
    assertTrue(ui.$.leftMenu.hasAttribute('collapsed'));
    assertTrue(isVisible(ui.$.leftMenu));
    assertFalse(ui.$.toolbar.showMenu);
  });

  test('NavMenuCollapseDisabled', async () => {
    loadTimeData.overrideValues({settingsRefresh2026: ''});
    resetRouterForTesting();
    createSettingsUi();

    // When not in settings refresh and in narrow mode, the left nav
    // menu should be hidden but not collapsed.
    ui.$.toolbar.narrow = true;
    await microtasksFinished();
    assertTrue(ui.$.left.hasAttribute('hidden'));
    assertFalse(ui.$.left.hasAttribute('collapsed'));
    assertFalse(isVisible(ui.$.left));
    assertFalse(ui.$.leftMenu.collapsed);
    assertFalse(ui.$.leftMenu.hasAttribute('collapsed'));
    assertFalse(isVisible(ui.$.leftMenu));
    assertTrue(ui.$.toolbar.showMenu);
  });
});

suite('SettingsSearch2026', () => {
  let ui: SettingsUiElement;
  let searchField: CrToolbarSearchFieldElement;
  let handler: TestSettingsSearchHandler;

  async function createSettingsUi() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    ui = document.createElement('settings-ui');
    document.body.appendChild(ui);
    searchField = ui.$.toolbar.getSearchField();
    await microtasksFinished();
    // Ensure non-narrow mode regardless of window width (e.g. Wayland bots
    // with narrower default windows), so #searchInput is visible and focusable.
    ui.$.toolbar.narrow = false;
    await microtasksFinished();
    const dropdown = ui.shadowRoot.querySelector('settings-search-dropdown');
    if (dropdown) {
      ignoreTrustedPointerEvents(dropdown);
    }
  }

  function getDropdown(): SettingsSearchDropdownElement {
    const dropdown = ui.shadowRoot.querySelector('settings-search-dropdown');
    assertTrue(!!dropdown);
    return dropdown;
  }

  // Types `query` in the search field and waits for `results` to be shown.
  async function simulateSearchQuery(query: string, results: SearchResult[]) {
    handler.resetResolver('search');
    handler.setSearchResults(results);
    searchField.setValue(query);
    await handler.whenCalled('search');
    await microtasksFinished();
  }

  // Presses `key` in the search input.
  async function simulateSearchInputKeyDown(key: string) {
    const input = searchField.getSearchInput();
    input.focus();
    keyDownOn(input, 0, [], key);
    await microtasksFinished();
  }

  function getSelectedResultTitles(): string[] {
    return Array.from(
        getDropdown().$.dropdown.querySelectorAll<HTMLElement>(
            '.result[aria-selected="true"] .result-title'),
        el => el.textContent.trim());
  }

  setup(async () => {
    window.history.replaceState(undefined, '', routes.BASIC.path);
    loadTimeData.overrideValues({enableSettingsSearch2026: true});
    handler = new TestSettingsSearchHandler();
    settingsSearchBrowserProxyFactory.setInstance({handler});
    SettingsSearchManagerImpl.resetInstanceForTesting();

    await createSettingsUi();
  });

  test('ForwardsToolbarSearchToSearchHandler', async () => {
    searchField.setValue('theme');
    assertDeepEquals(
        ['theme', MAX_SEARCH_RESULTS], await handler.whenCalled('search'));
    assertEquals('', Router.getInstance().getQueryParameters().toString());
  });

  // TODO(b:578148222): Update once the URL `search` param is supported with
  // the search dropdown.
  test('IgnoresSearchUrlParam', async () => {
    Router.getInstance().navigateTo(
        routes.BASIC, new URLSearchParams('search=theme'));
    await microtasksFinished();
    assertEquals('', searchField.getValue());
    assertEquals(0, handler.getCallCount('search'));
  });

  test('PassesQueryToDropdown', async () => {
    const dropdown = getDropdown();
    searchField.setValue('theme');
    await microtasksFinished();
    assertEquals('theme', dropdown.query);
  });

  test('ClearsSearchOnNavigation', async () => {
    const dropdown = getDropdown();
    searchField.setValue('theme');
    await microtasksFinished();

    Router.getInstance().navigateTo(routes.APPEARANCE);
    await microtasksFinished();
    assertEquals('', searchField.getValue());
    assertEquals('', dropdown.query);
  });

  test('ClearsSearchOnBackNavigation', async () => {
    const dropdown = getDropdown();
    searchField.setValue('theme');
    await microtasksFinished();

    // Going Back to a previously clicked result's entry still leaves search.
    Router.getInstance().setCurrentRoute(
        routes.APPEARANCE,
        new URLSearchParams({settingId: String(SettingId.kThemes)}),
        /* isPopstate= */ true);
    await microtasksFinished();
    assertEquals('', searchField.getValue());
    assertEquals('', dropdown.query);
  });

  test('ClearsUnsubmittedSearchOnNavigation', async () => {
    // Text that hasn't fired 'search-changed' yet, e.g. while the search
    // field's debounce is pending.
    searchField.setValue('the', /* noEvent= */ true);

    Router.getInstance().navigateTo(routes.APPEARANCE);
    await microtasksFinished();
    assertEquals('', searchField.getValue());
  });

  test('KeepsSearchAfterResultClick', async () => {
    const dropdown = getDropdown();
    const result = createSearchResult({
      id: SettingId.kFontSize,
      route: routes.FONTS.path,
      title: 'Font size',
    });
    await simulateSearchQuery('font', [result]);

    const row = dropdown.$.dropdown.querySelector<HTMLElement>('.result');
    assertTrue(!!row);
    assertEquals(routes.BASIC, Router.getInstance().getCurrentRoute());
    row.click();
    await microtasksFinished();
    assertEquals(routes.FONTS, Router.getInstance().getCurrentRoute());
    assertEquals(
        `settingId=${SettingId.kFontSize}`,
        Router.getInstance().getQueryParameters().toString());
    assertEquals('font', searchField.getValue());
    assertFalse(isVisible(dropdown.$.dropdown));
  });

  test('KeepsSearchAfterResultClickOnCurrentPageAfterBack', async () => {
    // Back/Forward to the page first, then click a result on that same page,
    // which only updates the URL params.
    Router.getInstance().setCurrentRoute(
        routes.APPEARANCE, new URLSearchParams(), /* isPopstate= */ true);
    const dropdown = getDropdown();
    const result = createSearchResult({
      id: SettingId.kThemes,
      route: routes.APPEARANCE.path,
      title: 'Theme',
    });
    searchField.getSearchInput().focus();
    await simulateSearchQuery('theme', [result]);

    const row = dropdown.$.dropdown.querySelector<HTMLElement>('.result');
    assertTrue(!!row);
    row.click();
    await microtasksFinished();
    assertEquals(
        `settingId=${SettingId.kThemes}`,
        Router.getInstance().getQueryParameters().toString());
    assertEquals('theme', searchField.getValue());
  });

  test('ArrowKeysSelectSearchResults', async () => {
    await simulateSearchQuery('theme', [
      createSearchResult({title: 'Theme'}),
      createSearchResult({id: SettingId.kFontSize, title: 'Font size'}),
    ]);
    assertDeepEquals([], getSelectedResultTitles());

    await simulateSearchInputKeyDown('ArrowDown');
    assertDeepEquals(['Theme'], getSelectedResultTitles());

    await simulateSearchInputKeyDown('ArrowDown');
    assertDeepEquals(['Font size'], getSelectedResultTitles());

    await simulateSearchInputKeyDown('ArrowUp');
    assertDeepEquals(['Theme'], getSelectedResultTitles());
  });

  test('EnterNavigatesToSelectedSearchResult', async () => {
    const result = createSearchResult({
      id: SettingId.kFontSize,
      route: routes.FONTS.path,
      title: 'Font size',
    });
    await simulateSearchQuery('font', [result]);

    await simulateSearchInputKeyDown('Enter');
    assertEquals(routes.FONTS, Router.getInstance().getCurrentRoute());
    assertEquals(
        `settingId=${SettingId.kFontSize}`,
        Router.getInstance().getQueryParameters().toString());
    assertEquals('font', searchField.getValue());
    assertFalse(isVisible(getDropdown().$.dropdown));
  });

  test('PreventsDefaultOnlyForHandledSearchInputKeys', async () => {
    const input = searchField.getSearchInput();
    input.focus();

    function dispatchArrowDown(): KeyboardEvent {
      const e = new KeyboardEvent(
          'keydown',
          {key: 'ArrowDown', bubbles: true, composed: true, cancelable: true});
      input.dispatchEvent(e);
      return e;
    }

    // Without results, the key is left to the search input.
    assertFalse(dispatchArrowDown().defaultPrevented);

    await simulateSearchQuery('theme', [createSearchResult({title: 'Theme'})]);
    assertTrue(dispatchArrowDown().defaultPrevented);
  });

  test('IgnoresSearchInputKeysWithModifiers', async () => {
    await simulateSearchQuery('theme', [createSearchResult({title: 'Theme'})]);
    const input = searchField.getSearchInput();
    input.focus();

    keyDownOn(input, 0, ['shift'], 'ArrowDown');
    keyDownOn(input, 0, ['ctrl'], 'Enter');
    await microtasksFinished();
    assertDeepEquals([], getSelectedResultTitles());
    assertEquals(routes.BASIC, Router.getInstance().getCurrentRoute());
  });

  test('IgnoresSearchInputKeysWhileComposing', async () => {
    await simulateSearchQuery('theme', [createSearchResult({title: 'Theme'})]);
    const input = searchField.getSearchInput();
    input.focus();

    // Keys pressed during an IME composition belong to the IME.
    input.dispatchEvent(new KeyboardEvent(
        'keydown',
        {key: 'ArrowDown', isComposing: true, bubbles: true, composed: true}));
    input.dispatchEvent(new KeyboardEvent(
        'keydown',
        {key: 'Enter', isComposing: true, bubbles: true, composed: true}));
    await microtasksFinished();
    assertDeepEquals([], getSelectedResultTitles());
    assertEquals(routes.BASIC, Router.getInstance().getCurrentRoute());
  });

  test('ClosesSearchDropdownWhenFocusLeavesToolbar', async () => {
    await simulateSearchQuery('theme', [createSearchResult({title: 'Theme'})]);
    const dropdown = getDropdown();
    const input = searchField.getSearchInput();
    input.focus();
    await microtasksFinished();
    assertTrue(isVisible(dropdown.$.dropdown));

    input.blur();
    await microtasksFinished();
    assertFalse(isVisible(dropdown.$.dropdown));
    assertEquals('theme', searchField.getValue());

    input.focus();
    await microtasksFinished();
    assertTrue(isVisible(dropdown.$.dropdown));
  });

  test('ReopensSearchDropdownWhenFocusReturnsThroughClearButton', async () => {
    await simulateSearchQuery('theme', [createSearchResult({title: 'Theme'})]);
    const dropdown = getDropdown();
    const input = searchField.getSearchInput();
    input.focus();
    input.blur();
    await microtasksFinished();
    assertFalse(isVisible(dropdown.$.dropdown));

    // Shift+Tab from the page moves focus to the clear button first.
    const clearButton =
        searchField.shadowRoot.querySelector<HTMLElement>('#clearSearch');
    assertTrue(!!clearButton);
    clearButton.focus();
    await microtasksFinished();
    assertTrue(isVisible(dropdown.$.dropdown));

    input.focus();
    await microtasksFinished();
    assertTrue(isVisible(dropdown.$.dropdown));
  });

  test('KeepsSearchDropdownOpenWhenFocusMovesWithinSearchField', async () => {
    await simulateSearchQuery('theme', [createSearchResult({title: 'Theme'})]);
    const dropdown = getDropdown();
    searchField.getSearchInput().focus();

    const clearButton =
        searchField.shadowRoot.querySelector<HTMLElement>('#clearSearch');
    assertTrue(!!clearButton);
    clearButton.focus();
    await microtasksFinished();
    assertTrue(isVisible(dropdown.$.dropdown));
  });

  test('ReopensSearchDropdownAfterResultClick', async () => {
    // A result on a top-level page, since navigating to a subpage moves focus
    // to the subpage.
    const result = createSearchResult({
      id: SettingId.kThemes,
      route: routes.APPEARANCE.path,
      title: 'Theme',
    });
    await simulateSearchQuery('theme', [result]);
    const dropdown = getDropdown();
    const input = searchField.getSearchInput();
    input.focus();
    const row = dropdown.$.dropdown.querySelector<HTMLElement>('.result');
    assertTrue(!!row);
    row.click();
    await microtasksFinished();
    assertFalse(isVisible(dropdown.$.dropdown));
    assertTrue(searchField.isSearchFocused());

    // Clicking the search input, which still has focus, reopens the dropdown.
    input.click();
    await microtasksFinished();
    assertTrue(isVisible(dropdown.$.dropdown));
    assertEquals('theme', searchField.getValue());

    // So does ArrowDown, without selecting a result.
    row.click();
    await microtasksFinished();
    assertFalse(isVisible(dropdown.$.dropdown));
    await simulateSearchInputKeyDown('ArrowDown');
    assertTrue(isVisible(dropdown.$.dropdown));
    assertDeepEquals([], getSelectedResultTitles());

    // So does a new query while the search input still has focus.
    row.click();
    await microtasksFinished();
    assertFalse(isVisible(dropdown.$.dropdown));
    await simulateSearchQuery('themes', [result]);
    assertTrue(isVisible(dropdown.$.dropdown));
  });

  test('DoesNotReopenSearchDropdownOnSearchChangedAfterBlur', async () => {
    const dropdown = getDropdown();
    const input = searchField.getSearchInput();
    input.focus();
    await simulateSearchQuery('theme', [createSearchResult({title: 'Theme'})]);
    assertTrue(isVisible(dropdown.$.dropdown));

    // A debounced 'search-changed' arriving after blur shouldn't reopen the
    // dropdown while unfocused.
    input.blur();
    await microtasksFinished();
    assertFalse(isVisible(dropdown.$.dropdown));

    await simulateSearchQuery('themes', [createSearchResult({title: 'Theme'})]);
    assertFalse(isVisible(dropdown.$.dropdown));

    // Focusing the input shows the results that arrived while blurred.
    input.focus();
    await microtasksFinished();
    assertTrue(isVisible(dropdown.$.dropdown));
  });

  test('DoesNotReopenSearchDropdownOnClickOutsideInput', async () => {
    const dropdown = getDropdown();
    const input = searchField.getSearchInput();
    input.focus();
    await simulateSearchQuery('theme', [createSearchResult({title: 'Theme'})]);
    assertTrue(isVisible(dropdown.$.dropdown));

    // Clicking padding on <cr-toolbar-search-field> outside #searchInput blurs
    // the input before 'click' fires; the click shouldn't reopen the dropdown.
    input.blur();
    await microtasksFinished();
    assertFalse(isVisible(dropdown.$.dropdown));

    searchField.click();
    await microtasksFinished();
    assertFalse(isVisible(dropdown.$.dropdown));
  });

  test('DoesNotShowSearchDropdownWithoutQuery', async () => {
    const dropdown = getDropdown();
    const input = searchField.getSearchInput();
    input.focus();
    input.click();
    await simulateSearchInputKeyDown('ArrowDown');
    assertFalse(isVisible(dropdown.$.dropdown));
  });

  test('IgnoresKeysFromOtherToolbarControls', async () => {
    await simulateSearchQuery('theme', [createSearchResult({title: 'Theme'})]);

    // Keys on the clear button aren't handled by the dropdown.
    searchField.getSearchInput().focus();
    const clearButton =
        searchField.shadowRoot.querySelector<HTMLElement>('#clearSearch');
    assertTrue(!!clearButton);
    clearButton.focus();
    keyDownOn(clearButton, 0, [], 'ArrowDown');
    await microtasksFinished();
    assertDeepEquals([], getSelectedResultTitles());
  });

  test('DisabledFlagDoesNotUseSearchHandler', async () => {
    loadTimeData.overrideValues({enableSettingsSearch2026: false});
    await createSettingsUi();
    assertFalse(!!ui.shadowRoot.querySelector('settings-search-dropdown'));

    // Stub the legacy in-page search. Searching every lazy-loaded section
    // would otherwise keep running after the test ends and stall the suite
    // for tens of seconds on slow bots.
    let searchedQuery: string|null = null;
    ui.$.main.searchContents = (query: string) => {
      searchedQuery = query;
      return Promise.resolve();
    };

    searchField.setValue('theme');
    assertEquals('theme', searchedQuery);
    assertEquals(0, handler.getCallCount('search'));
    assertEquals(
        'search=theme', Router.getInstance().getQueryParameters().toString());
  });
});
