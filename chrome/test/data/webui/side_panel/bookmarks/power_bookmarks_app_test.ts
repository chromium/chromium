// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome/browser/resources/side_panel/bookmarks/power_bookmarks_app.js';
import 'chrome/browser/resources/side_panel/bookmarks/power_bookmarks_list.js';

import {BookmarksApiProxyImpl} from 'chrome/browser/resources/side_panel/bookmarks/bookmarks_api_proxy.js';
import type {PowerBookmarkRowElement} from 'chrome/browser/resources/side_panel/bookmarks/power_bookmark_row.js';
import {BOOKMARK_ROW_LOAD_EVENT} from 'chrome/browser/resources/side_panel/bookmarks/power_bookmark_row.js';
import type {PowerBookmarksAddFolderButtonElement} from 'chrome/browser/resources/side_panel/bookmarks/power_bookmarks_add_folder_button.js';
import type {PowerBookmarksAppElement} from 'chrome/browser/resources/side_panel/bookmarks/power_bookmarks_app.js';
import {SortOrder, ViewType} from 'chrome/browser/ui/webui/side_panel/bookmarks/bookmarks.mojom-webui.js';
import {assertArrayEquals, assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome/test/data/webui/chai_assert.js';
import type {MetricsTracker} from 'chrome/test/data/webui/metrics_test_support.js';
import {fakeMetricsPrivate} from 'chrome/test/data/webui/metrics_test_support.js';
import {createTestBookmarks, getBookmarks, getBookmarksInList, getBookmarkWithId, getPowerBookmarksRowElement, getPowerBookmarksRowItemElement} from 'chrome/test/data/webui/side_panel/bookmarks/power_bookmarks_app_test_util.js';
import {TestBookmarksApiProxy} from 'chrome/test/data/webui/side_panel/bookmarks/test_bookmarks_api_proxy.js';
import {TestMock} from 'chrome/test/data/webui/test_mock.js';
import {TestPluralStringProxy} from 'chrome/test/data/webui/test_plural_string_proxy.js';
import {eventToPromise, microtasksFinished} from 'chrome/test/data/webui/test_util.js';
import type {PageRemote} from 'ui/webui/resources/cr_components/commerce/price_tracking.mojom-webui.js';
import {browserProxyFactory as priceTrackingBrowserProxyFactory, PriceTrackingHandlerRemote} from 'ui/webui/resources/cr_components/commerce/price_tracking.mojom-webui.js';
import type {BookmarkProductInfo} from 'ui/webui/resources/cr_components/commerce/shared.mojom-webui.js';
import {PageImageServiceBrowserProxy} from 'ui/webui/resources/cr_components/page_image_service/browser_proxy.js';
import {PageImageServiceHandlerRemote} from 'ui/webui/resources/cr_components/page_image_service/page_image_service.mojom-webui.js';
import type {CrButtonElement} from 'ui/webui/resources/cr_elements/cr_button/cr_button.js';
import type {CrCheckboxElement} from 'ui/webui/resources/cr_elements/cr_checkbox/cr_checkbox.js';
import type {CrInputElement} from 'ui/webui/resources/cr_elements/cr_input/cr_input.js';
import type {CrUrlListItemElement} from 'ui/webui/resources/cr_elements/cr_url_list_item/cr_url_list_item.js';
import {loadTimeData} from 'ui/webui/resources/js/load_time_data.js';
import {PluralStringProxyImpl} from 'ui/webui/resources/js/plural_string_proxy.js';

suite('General', () => {
  const FOLDERS = createTestBookmarks();
  let powerBookmarksApp: PowerBookmarksAppElement;
  let bookmarksApi: TestBookmarksApiProxy;
  let pluralStringProxy: TestPluralStringProxy;
  const priceTrackingHandler = TestMock.fromClass(PriceTrackingHandlerRemote);
  let callbackRouterRemote: PageRemote;
  let imageServiceHandler: TestMock<PageImageServiceHandlerRemote>&
      PageImageServiceHandlerRemote;
  let metrics: MetricsTracker;

  function getAddTabButton(): CrButtonElement {
    return powerBookmarksApp.shadowRoot.querySelector<CrButtonElement>(
        '#addCurrentTabButton')!;
  }

  function getAddNewFolderButton() {
    return powerBookmarksApp.$.bookmarksList.shadowRoot
        .querySelector<PowerBookmarksAddFolderButtonElement>(
            'power-bookmarks-add-folder-button')!;
  }

  function getCrUrlListItemElementWithId(id: string): CrUrlListItemElement|
      null {
    const powerBookmarkRowItemElement =
        getPowerBookmarksRowItemElement(powerBookmarksApp, id);
    if (!powerBookmarkRowItemElement) {
      return null;
    }
    return powerBookmarkRowItemElement.$.crUrlListItem;
  }

  function createTrackedProduct(
      bookmarkId: bigint, clusterId: bigint = BigInt(12345),
      overrides: Partial<BookmarkProductInfo['info']> = {}):
      BookmarkProductInfo {
    return {
      bookmarkId,
      info: {
        title: 'Product',
        clusterTitle: 'Product Cluster',
        domain: 'example.com',
        imageUrl: 'https://example.com/image',
        productUrl: 'http://child/bookmark/1/',
        currentPrice: '$56',
        previousPrice: '',
        clusterId,
        categoryLabels: [],
        priceSummary: '',
        ...overrides,
      },
    };
  }

  function getPriceTrackingBadge(id: string): HTMLElement|null {
    const rowItem = getPowerBookmarksRowItemElement(powerBookmarksApp, id);
    assertTrue(!!rowItem);
    return rowItem.shadowRoot.querySelector('sp-list-item-badge');
  }

  // Checks if the element is hidden. Unlike `element.matches('[hidden] *')`,
  // this recursively traverses up the tree and crosses Shadow DOM boundaries
  // via host elements to detect if any shadow boundary ancestor has the hidden
  // attribute.
  function isHidden(element: HTMLElement|null): boolean {
    if (!element) {
      return true;
    }
    if (element.hasAttribute('hidden')) {
      return true;
    }
    const parent = element.parentElement;
    if (parent) {
      return isHidden(parent);
    }
    const root = element.getRootNode();
    if (root instanceof ShadowRoot) {
      return isHidden(root.host as HTMLElement);
    }
    return false;
  }

  async function performSearch(query: string) {
    const searchField =
        powerBookmarksApp.shadowRoot.querySelector('cr-toolbar-search-field')!;
    const searchChanged = eventToPromise('search-changed', searchField);
    const metricsLogged = eventToPromise(
        'bookmark-count-recorded', powerBookmarksApp.$.bookmarksList);
    searchField.$.searchInput.value = query;
    searchField.onSearchTermInput();
    searchField.onSearchTermSearch();

    await searchChanged;
    await metricsLogged;
  }

  async function openBookmark(id: string) {
    const metricsLogged = eventToPromise(
        'bookmark-count-recorded', powerBookmarksApp.$.bookmarksList);

    const bookmark = getBookmarkWithId(powerBookmarksApp, id);
    assertTrue(!!bookmark);
    powerBookmarksApp.$.bookmarksList.clickBookmarkRowForTests(bookmark);
    await metricsLogged;
  }

  async function selectBookmark(id: string) {
    const checkboxClicked = eventToPromise(
        'checkbox-change',
        getPowerBookmarksRowElement(powerBookmarksApp, id)!,
    );
    const bookmarkListItem = getCrUrlListItemElementWithId(id);
    assertTrue(!!bookmarkListItem);
    await microtasksFinished();
    bookmarkListItem.click();
    await checkboxClicked;
  }

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;

    metrics = fakeMetricsPrivate();

    bookmarksApi = new TestBookmarksApiProxy();
    bookmarksApi.setAllBookmarks(structuredClone(FOLDERS));
    BookmarksApiProxyImpl.setInstance(bookmarksApi);

    pluralStringProxy = new TestPluralStringProxy();
    PluralStringProxyImpl.setInstance(pluralStringProxy);

    priceTrackingHandler.reset();
    priceTrackingHandler.setResultFor(
        'getAllPriceTrackedBookmarkProductInfo',
        Promise.resolve({productInfos: []}));
    priceTrackingHandler.setResultFor(
        'getAllShoppingBookmarkProductInfo',
        Promise.resolve({productInfos: []}));
    priceTrackingHandler.setResultFor(
        'getShoppingCollectionBookmarkFolderId',
        Promise.resolve({collectionId: BigInt(-1)}));
    const {instance, remote} =
        priceTrackingBrowserProxyFactory.createForTest(priceTrackingHandler);
    priceTrackingBrowserProxyFactory.setInstance(instance);
    callbackRouterRemote = remote;

    imageServiceHandler = TestMock.fromClass(PageImageServiceHandlerRemote);
    PageImageServiceBrowserProxy.setInstance(
        new PageImageServiceBrowserProxy(imageServiceHandler));
    imageServiceHandler.setResultFor('getPageImageUrl', Promise.resolve({
      result: {imageUrl: 'https://example.com/image.png'},
    }));

    loadTimeData.overrideValues({
      sortOrder: SortOrder.kNewest,
      viewType: ViewType.kCompact,
      emptyTitle: 'empty title base',
      emptyTitleSearch: 'empty title search',
      emptyTitleFolder: 'folder is empty',
      emptyBodyFolder: 'folder body',
      emptyTitleGuest: 'guest title',
      emptyBodyGuest: 'guest body',
    });

    const app = document.createElement('power-bookmarks-app');
    const recordedPromise = eventToPromise('bookmark-count-recorded', app);

    const parentElement = document.createElement('div');
    parentElement.style.height = '500px';
    parentElement.appendChild(app);
    document.body.appendChild(parentElement);

    await bookmarksApi.whenCalled('getAllBookmarks');

    powerBookmarksApp = app;
    await recordedPromise;
    await microtasksFinished();
    powerBookmarksApp.$.bookmarksList
        .flushNavigationElementsDebouncerForTesting();
  });

  suite('Part1', function() {
    test('GetsAndShowsTopLevelBookmarks', () => {
      assertEquals(1, bookmarksApi.getCallCount('getAllBookmarks'));
      assertEquals(
          FOLDERS[1]!.children!.length + 1,
          getBookmarks(powerBookmarksApp).length);
    });

    test('InactiveListPurgesDomRowsWhenIdle', async () => {
      const bookmarksList = powerBookmarksApp.$.bookmarksList;
      const listA = bookmarksList.$.listA;
      const listB = bookmarksList.$.listB;

      // Add 30 bookmarks to root and 30 bookmarks to folder '5' so both folders
      // have enough rows to exceed the 500px viewport height (30 * 36px =
      // 1080px).
      const NUM_EXTRA_BOOKMARKS = 30;
      const initialRootCount = listA.items.length;
      const expectedRootCount = initialRootCount + NUM_EXTRA_BOOKMARKS;
      const initialFolder5ChildCount = 1;
      const expectedFolder5Count =
          initialFolder5ChildCount + NUM_EXTRA_BOOKMARKS;

      for (let i = 0; i < NUM_EXTRA_BOOKMARKS; i++) {
        bookmarksApi.callbackRouterRemote.onBookmarkNodeAdded({
          id: `root_extra_${i}`,
          title: `Root bookmark ${i}`,
          index: 0,
          parentId: FOLDERS[1]!.id,
          url: `http://example.com/${i}`,
          children: null,
          dateAdded: null,
          dateLastUsed: null,
          unmodifiable: false,
        });
      }
      for (let i = 0; i < NUM_EXTRA_BOOKMARKS; i++) {
        bookmarksApi.callbackRouterRemote.onBookmarkNodeAdded({
          id: `folder5_extra_${i}`,
          title: `Folder 5 bookmark ${i}`,
          index: 0,
          parentId: '5',
          url: `http://example.com/sub/${i}`,
          children: null,
          dateAdded: null,
          dateLastUsed: null,
          unmodifiable: false,
        });
      }
      await microtasksFinished();

      // On root folder: listA has all items in its model, but virtualizes and
      // only renders a subset of rows in the DOM (exceeds viewport). listB has
      // 0 items.
      assertEquals(expectedRootCount, listA.items.length);
      assertEquals(0, listB.items.length);
      const renderedRowsA = listA.querySelectorAll('power-bookmark-row').length;
      assertTrue(renderedRowsA > 0);
      assertTrue(renderedRowsA < listA.items.length);
      assertEquals(0, listB.querySelectorAll('power-bookmark-row').length);

      // Navigate into folder '5' which also has enough items to exceed the
      // viewport.
      await openBookmark('5');
      bookmarksList.$.listWrapperB.dispatchEvent(
          new AnimationEvent('animationend'));
      await microtasksFinished();

      // After transition completes: listB is active with rendered rows
      // (virtualized), and inactive listA has been completely purged to 0 items
      // and 0 DOM rows.
      assertEquals(expectedFolder5Count, listB.items.length);
      assertEquals(0, listA.items.length);
      const renderedRowsB = listB.querySelectorAll('power-bookmark-row').length;
      assertTrue(renderedRowsB > 0);
      assertTrue(renderedRowsB < listB.items.length);
      assertEquals(0, listA.querySelectorAll('power-bookmark-row').length);
    });

    test('SearchFilterClearsItemSizeToPreventClipping', async () => {
      const listA = powerBookmarksApp.$.bookmarksList.$.listA;
      assertEquals(36, listA.itemSize);

      await performSearch('bookmark');
      await microtasksFinished();

      // In search mode, itemSize must be undefined so cr-lazy-list measures
      // actual rendered heights to accommodate filter headings without
      // clipping.
      assertEquals(undefined, listA.itemSize);

      // Clearing search restores itemSize to the default for the current view
      // type.
      await performSearch('');
      await microtasksFinished();
      assertEquals(36, listA.itemSize);
    });

    test('RebuildsKeyboardNavigationOnBookmarkNodeAdded', async () => {
      assertArrayEquals(
          [
            'bookmark-SIDE_PANEL_BOOKMARK_BAR_ID',
            'bookmark-5',
            'bookmark-4',
            'bookmark-3',
          ],
          powerBookmarksApp.$.bookmarksList
              .getKeyboardNavigationServiceforTesting()
              .getElementsForTesting()
              .map((el: HTMLElement) => el.id));

      const navigationElementsRebuilt = eventToPromise(
          'rebuild-navigation-elements', powerBookmarksApp.$.bookmarksList);
      bookmarksApi.callbackRouterRemote.onBookmarkNodeAdded({
        id: '999',
        title: 'New bookmark of current url',
        index: 0,
        parentId: FOLDERS[1]!.id,
        url: powerBookmarksApp.getCurrentUrlForTesting()!,
        children: null,
        dateAdded: null,
        dateLastUsed: null,
        unmodifiable: false,
      });
      await navigationElementsRebuilt;

      assertArrayEquals(
          [
            'bookmark-SIDE_PANEL_BOOKMARK_BAR_ID',
            'bookmark-5',
            'bookmark-999',
            'bookmark-4',
            'bookmark-3',
          ],
          powerBookmarksApp.$.bookmarksList
              .getKeyboardNavigationServiceforTesting()
              .getElementsForTesting()
              .map((el: HTMLElement) => el.id));
    });

    test('RebuildsKeyboardNavigationOnRemoved', async () => {
      assertArrayEquals(
          [
            'bookmark-SIDE_PANEL_BOOKMARK_BAR_ID',
            'bookmark-5',
            'bookmark-4',
            'bookmark-3',
          ],
          powerBookmarksApp.$.bookmarksList
              .getKeyboardNavigationServiceforTesting()
              .getElementsForTesting()
              .map((el: HTMLElement) => el.id));

      const navigationElementsRebuilt = eventToPromise(
          'rebuild-navigation-elements', powerBookmarksApp.$.bookmarksList);
      bookmarksApi.callbackRouterRemote.onBookmarkNodesRemoved(['4']);
      await navigationElementsRebuilt;

      assertArrayEquals(
          [
            'bookmark-SIDE_PANEL_BOOKMARK_BAR_ID',
            'bookmark-5',
            'bookmark-3',
          ],
          powerBookmarksApp.$.bookmarksList
              .getKeyboardNavigationServiceforTesting()
              .getElementsForTesting()
              .map((el: HTMLElement) => el.id));
    });

    test('RebuildsKeyboardNavigationFiltered', async () => {
      assertArrayEquals(
          [
            'bookmark-SIDE_PANEL_BOOKMARK_BAR_ID',
            'bookmark-5',
            'bookmark-4',
            'bookmark-3',
          ],
          powerBookmarksApp.$.bookmarksList
              .getKeyboardNavigationServiceforTesting()
              .getElementsForTesting()
              .map((el: HTMLElement) => el.id));

      const navigationElementsRebuilt = eventToPromise(
          'rebuild-navigation-elements', powerBookmarksApp.$.bookmarksList);
      await performSearch('child');
      await navigationElementsRebuilt;

      assertArrayEquals(
          [
            'bookmark-5',
            'bookmark-4',
            'bookmark-3',
          ],
          powerBookmarksApp.$.bookmarksList
              .getKeyboardNavigationServiceforTesting()
              .getElementsForTesting()
              .map((el: HTMLElement) => el.id));
    });

    test('RebuildsKeyboardNavigationMoved', async () => {
      assertArrayEquals(
          [
            'bookmark-SIDE_PANEL_BOOKMARK_BAR_ID',
            'bookmark-5',
            'bookmark-4',
            'bookmark-3',
          ],
          powerBookmarksApp.$.bookmarksList
              .getKeyboardNavigationServiceforTesting()
              .getElementsForTesting()
              .map((el: HTMLElement) => el.id));

      const rowLoaded = eventToPromise(
          BOOKMARK_ROW_LOAD_EVENT, powerBookmarksApp.$.bookmarksList);
      const movedBookmark = FOLDERS[1]!.children![2]!.children![0]!;
      assertTrue(!!movedBookmark);
      bookmarksApi.callbackRouterRemote.onBookmarkNodeMoved(
          /*oldParentId=*/ FOLDERS[1]!.children![2]!
              .id,  // Moving from child folder.
          /*oldIndex=*/ 0,
          /*parentId=*/ FOLDERS[1]!.id,  // Moving to other bookmarks.
          /*index=*/ 0,
      );
      await rowLoaded;
      powerBookmarksApp.$.bookmarksList
          .flushNavigationElementsDebouncerForTesting();

      assertArrayEquals(
          [
            'bookmark-SIDE_PANEL_BOOKMARK_BAR_ID',
            'bookmark-5',
            'bookmark-6',
            'bookmark-4',
            'bookmark-3',
          ],
          powerBookmarksApp.$.bookmarksList
              .getKeyboardNavigationServiceforTesting()
              .getElementsForTesting()
              .map((el: HTMLElement) => el.id));
    });

    test('DefaultsToSortByNewest', () => {
      const bookmarks = getBookmarks(powerBookmarksApp);
      assertEquals(4, bookmarks.length);
      // All folders should come first
      assertEquals('SIDE_PANEL_BOOKMARK_BAR_ID', bookmarks[0]!.id);
      assertEquals('5', bookmarks[1]!.id);
      // Newest URL should come next
      assertEquals('4', bookmarks[2]!.id);
      // Older URL should be last
      assertEquals('3', bookmarks[3]!.id);
    });

    test('FiltersBookmarks', async () => {
      await openBookmark('5');
      await performSearch('bookmark');

      // One bookmark matches the query and is in the active folder.
      assertEquals(1, getBookmarksInList(powerBookmarksApp, 0).length);
      // Three bookmarks match the query but are not in the active folder.
      assertEquals(3, getBookmarksInList(powerBookmarksApp, 1).length);
      assertEquals(
          1,
          metrics.count(
              'PowerBookmarks.SidePanel.SearchOrFilter.BookmarksShown', 4));

      await performSearch('nested');

      assertEquals(1, getBookmarksInList(powerBookmarksApp, 0).length);
      assertEquals(0, getBookmarksInList(powerBookmarksApp, 1).length);
      assertEquals(
          1,
          metrics.count(
              'PowerBookmarks.SidePanel.SearchOrFilter.BookmarksShown', 1));

      await performSearch('child');

      assertEquals(0, getBookmarksInList(powerBookmarksApp, 0).length);
      assertEquals(2, getBookmarksInList(powerBookmarksApp, 1).length);
      assertEquals(
          1,
          metrics.count(
              'PowerBookmarks.SidePanel.SearchOrFilter.BookmarksShown', 2));
      // Bookmark list is shown when there are no filter results in the active
      // folder.
      assertTrue(isHidden(powerBookmarksApp.$.topLevelEmptyState));
      assertFalse(isHidden(powerBookmarksApp.$.bookmarksList.$.bookmarks));
    });

    test('UpdatesChangedBookmarks', async () => {
      const changedBookmark = FOLDERS[1]!.children![0]!;
      bookmarksApi.callbackRouterRemote.onBookmarkNodeChanged(
          changedBookmark.id, 'New title', 'http://new/url');
      await microtasksFinished();

      const bookmark = getBookmarkWithId(powerBookmarksApp, '3');
      assertTrue(!!bookmark);

      assertEquals('New title', bookmark.title);
      assertEquals('http://new/url', bookmark.url);

      const crUrlListItemElement = getCrUrlListItemElementWithId('3');
      assertTrue(!!crUrlListItemElement);
      await microtasksFinished();

      assertEquals('New title', crUrlListItemElement.title);
    });

    test('UpdatesChangedBookmarksWithFilter', async () => {
      await performSearch('abc');

      assertEquals(0, getBookmarks(powerBookmarksApp).length);

      const changedBookmark = FOLDERS[1]!.children![0]!;
      bookmarksApi.callbackRouterRemote.onBookmarkNodeChanged(
          changedBookmark.id, 'abcdef', 'http://new/url');
      await microtasksFinished();

      // Bookmark matches search term and should display.
      assertEquals(1, getBookmarks(powerBookmarksApp).length);

      bookmarksApi.callbackRouterRemote.onBookmarkNodeChanged(
          changedBookmark.id, 'New title', 'http://new/url');
      await microtasksFinished();

      // Bookmark no longer matches search term and should not display.
      assertEquals(0, getBookmarks(powerBookmarksApp).length);
    });

    test('DefaultsAddTabButtonEnabled', () => {
      const btn = getAddTabButton();
      // The AddTabButton is enabled because the current url is not bookmarked.
      assertFalse(btn.disabled);
    });

    test('UpdatesAddTabButton', async () => {
      bookmarksApi.callbackRouterRemote.onBookmarkNodeAdded({
        id: '999',
        title: 'New bookmark of current url',
        index: 0,
        parentId: FOLDERS[1]!.id,
        url: powerBookmarksApp.getCurrentUrlForTesting()!,
        children: null,
        dateAdded: null,
        dateLastUsed: null,
        unmodifiable: false,
      });
      await microtasksFinished();

      let btn = getAddTabButton();
      assertTrue(btn.disabled);

      bookmarksApi.callbackRouterRemote.onBookmarkNodesRemoved(['999']);
      await microtasksFinished();

      btn = getAddTabButton();
      assertFalse(btn.disabled);
    });

    test('AddNewFolderClicked', async () => {
      const addNewFolderButton = getAddNewFolderButton();
      assertTrue(!!addNewFolderButton);
      assertFalse(addNewFolderButton.disabled);

      addNewFolderButton.click();
      await bookmarksApi.whenCalled('createFolder');
    });

    test('AddsCreatedBookmark', async () => {
      bookmarksApi.callbackRouterRemote.onBookmarkNodeAdded({
        id: '999',
        title: 'New bookmark',
        index: 0,
        parentId: FOLDERS[1]!.id,
        url: 'http://new/bookmark',
        children: null,
        dateAdded: null,
        dateLastUsed: null,
        unmodifiable: false,
      });
      await microtasksFinished();

      const bookmarks = getBookmarks(powerBookmarksApp);
      assertEquals(5, bookmarks.length);
    });

    test('AddsCreatedBookmarkForNewFolder', async () => {
      // Create a new folder without a children array.
      bookmarksApi.callbackRouterRemote.onBookmarkNodeAdded({
        id: '1000',
        title: 'New folder',
        index: 0,
        parentId: FOLDERS[1]!.id,
        url: null,
        children: null,
        dateAdded: null,
        dateLastUsed: null,
        unmodifiable: false,
      });
      await microtasksFinished();

      // Create a new bookmark within that folder.
      bookmarksApi.callbackRouterRemote.onBookmarkNodeAdded({
        id: '1001',
        title: 'New bookmark in new folder',
        index: 0,
        parentId: '1000',
        url: 'http://google.com',
        children: null,
        dateAdded: null,
        dateLastUsed: null,
        unmodifiable: false,
      });
      await microtasksFinished();

      const bookmarks = getBookmarks(powerBookmarksApp);
      assertEquals(5, bookmarks.length);

      const newFolder = getBookmarkWithId(powerBookmarksApp, '1000');
      assertTrue(!!newFolder);

      assertEquals(1, newFolder.children!.length);
    });

    test('AddsCreatedBookmarkWithFilter', async () => {
      await openBookmark('5');
      await performSearch('bookmark');

      assertEquals(1, getBookmarksInList(powerBookmarksApp, 0).length);
      assertEquals(3, getBookmarksInList(powerBookmarksApp, 1).length);

      bookmarksApi.callbackRouterRemote.onBookmarkNodeAdded({
        id: '123',
        title: 'New bookmark',
        index: 0,
        parentId: '5',
        url: 'http://new/bookmark',
        children: null,
        dateAdded: null,
        dateLastUsed: null,
        unmodifiable: false,
      });
      await microtasksFinished();

      // New bookmark matches search term and is under active folder, gets
      // displayed in primary list
      assertTrue(!!getBookmarkWithId(powerBookmarksApp, '123'));
      assertEquals(2, getBookmarksInList(powerBookmarksApp, 0).length);
      assertEquals(3, getBookmarksInList(powerBookmarksApp, 1).length);

      bookmarksApi.callbackRouterRemote.onBookmarkNodeAdded({
        id: '456',
        title: 'foo',
        index: 0,
        parentId: FOLDERS[1]!.id,
        url: 'http://foo',
        children: null,
        dateAdded: null,
        dateLastUsed: null,
        unmodifiable: false,
      });
      await microtasksFinished();

      // New bookmark does not match search term, doesn't get displayed
      assertFalse(!!getBookmarkWithId(powerBookmarksApp, '456'));
      assertEquals(2, getBookmarksInList(powerBookmarksApp, 0).length);
      assertEquals(3, getBookmarksInList(powerBookmarksApp, 1).length);

      bookmarksApi.callbackRouterRemote.onBookmarkNodeAdded({
        id: '789',
        title: 'Bookmark',
        index: 0,
        parentId: FOLDERS[1]!.id,
        url: 'http://bookmark',
        children: null,
        dateAdded: null,
        dateLastUsed: null,
        unmodifiable: false,
      });
      await microtasksFinished();

      // New bookmark matches search term and is not under active folder, gets
      // displayed in secondary list
      assertTrue(!!getBookmarkWithId(powerBookmarksApp, '789'));
      assertEquals(2, getBookmarksInList(powerBookmarksApp, 0).length);
      assertEquals(4, getBookmarksInList(powerBookmarksApp, 1).length);
    });

    test('AddRemoveAddRemove', async () => {
      const addTabButton = getAddTabButton();
      assertFalse(addTabButton.disabled);

      const newBookmark = {
        id: '999',
        title: 'New bookmark of current url',
        index: 0,
        parentId: FOLDERS[1]!.id,
        url: powerBookmarksApp.getCurrentUrlForTesting()!,
        children: null,
        dateAdded: null,
        dateLastUsed: null,
        unmodifiable: false,
      };

      // Add a bookmark for the current URL.
      bookmarksApi.callbackRouterRemote.onBookmarkNodeAdded(newBookmark);
      await microtasksFinished();
      assertTrue(addTabButton.disabled);

      // Remove the bookmark.
      bookmarksApi.callbackRouterRemote.onBookmarkNodesRemoved(['999']);
      await microtasksFinished();
      assertFalse(addTabButton.disabled);

      // Undo the removal.
      bookmarksApi.callbackRouterRemote.onBookmarkNodeAdded(newBookmark);
      await microtasksFinished();
      assertTrue(addTabButton.disabled);

      // Remove the bookmark again.
      bookmarksApi.callbackRouterRemote.onBookmarkNodesRemoved(['999']);
      await microtasksFinished();
      assertFalse(addTabButton.disabled);
    });
  });

  suite('Part2', function() {
    test('MovesBookmarks', async () => {
      const movedBookmark = FOLDERS[1]!.children![2]!.children![0]!;
      assertTrue(!!movedBookmark);
      bookmarksApi.callbackRouterRemote.onBookmarkNodeMoved(
          FOLDERS[1]!.children![2]!.id,
          0,
          FOLDERS[1]!.id,
          0,
      );
      await microtasksFinished();

      const bookmarks = getBookmarks(powerBookmarksApp);
      assertEquals(5, bookmarks.length);

      const childFolder = getBookmarkWithId(powerBookmarksApp, '5');
      assertTrue(!!childFolder);
      assertEquals(0, childFolder.children!.length);
    });

    test('MovesBookmarksIntoNewFolder', async () => {
      bookmarksApi.callbackRouterRemote.onBookmarkNodeAdded({
        id: '1000',
        title: 'New folder',
        index: 0,
        parentId: FOLDERS[1]!.id,
        url: null,
        children: null,
        dateAdded: null,
        dateLastUsed: null,
        unmodifiable: false,
      });
      await microtasksFinished();

      const movedBookmark = FOLDERS[1]!.children![2]!.children![0]!;
      assertTrue(!!movedBookmark);
      bookmarksApi.callbackRouterRemote.onBookmarkNodeMoved(
          FOLDERS[1]!.children![2]!.id,
          0,
          '1000',
          0,
      );
      await microtasksFinished();
    });

    test('ClearsSelectionOnMove', async () => {
      const editButton =
          powerBookmarksApp.$.bookmarksList.$.heading.$.editButton;
      editButton.click();
      await microtasksFinished();

      await selectBookmark('3');
      assertTrue(
          getPowerBookmarksRowItemElement(powerBookmarksApp, '3')!.shadowRoot
              .querySelector<CrCheckboxElement>('#checkbox')!.checked);
      assertTrue(powerBookmarksApp.shadowRoot
                     .querySelector('cr-toolbar-selection-overlay')!
                     .hasAttribute('show'));

      bookmarksApi.callbackRouterRemote.onBookmarkNodeMoved(
          FOLDERS[1]!.id,
          /*oldIndex=*/ 0,
          FOLDERS[0]!.id,
          /*newIndex=*/ 0,
      );
      await microtasksFinished();

      assertFalse(
          getPowerBookmarksRowItemElement(powerBookmarksApp, '3')
              ?.shadowRoot?.querySelector<CrCheckboxElement>('#checkbox')
              ?.checked ??
          false);
      assertTrue(powerBookmarksApp.shadowRoot
                     .querySelector('cr-toolbar-selection-overlay')!
                     .hasAttribute('show'));
    });

    test('ClearsSelectionOnChanged', async () => {
      const editButton =
          powerBookmarksApp.$.bookmarksList.$.heading.$.editButton;
      editButton.click();
      await microtasksFinished();

      await selectBookmark('3');
      assertTrue(
          getPowerBookmarksRowItemElement(powerBookmarksApp, '3')!.shadowRoot
              .querySelector<CrCheckboxElement>('#checkbox')!.checked);
      assertTrue(powerBookmarksApp.shadowRoot
                     .querySelector('cr-toolbar-selection-overlay')!
                     .hasAttribute('show'));

      bookmarksApi.callbackRouterRemote.onBookmarkNodeChanged(
          '3',
          'New Title',
          'https://www.google.com/',
      );
      await microtasksFinished();

      assertFalse(
          getPowerBookmarksRowItemElement(powerBookmarksApp, '3')!.shadowRoot
              .querySelector<CrCheckboxElement>('#checkbox')!.checked);
      assertTrue(powerBookmarksApp.shadowRoot
                     .querySelector('cr-toolbar-selection-overlay')!
                     .hasAttribute('show'));
    });

    test('MovesBookmarkWithFilter', async () => {
      await openBookmark('5');
      await performSearch('bookmark');

      assertEquals(1, getBookmarksInList(powerBookmarksApp, 0).length);
      assertEquals(3, getBookmarksInList(powerBookmarksApp, 1).length);

      const movedBookmark = getBookmarkWithId(powerBookmarksApp, '6');
      assertTrue(!!movedBookmark);
      bookmarksApi.callbackRouterRemote.onBookmarkNodeMoved(
          /*oldParentId=*/ FOLDERS[1]!.children![2]!
              .id,  // Moving from child folder.
          /*oldIndex=*/ 0,
          /*parentId=*/ FOLDERS[1]!.id,  // Moving to other bookmarks.
          /*index=*/ 0,
      );
      await microtasksFinished();

      // Moved bookmark is no longer in active folder, should move from primary
      // to secondary list.
      assertEquals(0, getBookmarksInList(powerBookmarksApp, 0).length);
      assertEquals(4, getBookmarksInList(powerBookmarksApp, 1).length);

      bookmarksApi.callbackRouterRemote.onBookmarkNodeMoved(
          /*oldParentId=*/ FOLDERS[1]!.id,  // Moving from other bookmarks.
          /*oldIndex=*/ 0,
          /*parentId=*/ FOLDERS[1]!.children![2]!.id,  // Moving to child
                                                       // folder.
          /*index=*/ 0,
      );
      await microtasksFinished();

      // Moved bookmark is now in active folder, should move from secondary
      // to primary list.
      assertEquals(1, getBookmarksInList(powerBookmarksApp, 0).length);
      assertEquals(3, getBookmarksInList(powerBookmarksApp, 1).length);
    });

    test('RemovesBookmark', async () => {
      const originalShownBookmarkCount = getBookmarks(powerBookmarksApp).length;

      bookmarksApi.callbackRouterRemote.onBookmarkNodesRemoved(['3']);
      await microtasksFinished();

      const removedBookmark = getBookmarkWithId(powerBookmarksApp, '3');
      assertTrue(!removedBookmark);

      assertEquals(
          originalShownBookmarkCount - 1,
          getBookmarks(powerBookmarksApp).length);
    });

    test('ContextMenuClosesOnBookmarkDeletion', async () => {
      const bookmark = getBookmarkWithId(powerBookmarksApp, '3')!;
      const contextMenu = powerBookmarksApp.$.contextMenu;

      // Open the context menu for bookmark '3'.
      contextMenu.showAtPosition(
          new MouseEvent('click'), [bookmark], false, false, false, 1);

      await microtasksFinished();
      assertTrue(contextMenu.isOpen());

      // Delete bookmark '4'.
      bookmarksApi.callbackRouterRemote.onBookmarkNodesRemoved(['4']);
      await microtasksFinished();

      // Context menu should still be open.
      assertTrue(contextMenu.isOpen());

      // Delete bookmark '3'.
      bookmarksApi.callbackRouterRemote.onBookmarkNodesRemoved(['3']);
      await microtasksFinished();

      // Context menu should be closed.
      assertFalse(contextMenu.isOpen());
    });

    test('SetsCompactDescription', () => {
      const folder = getBookmarkWithId(powerBookmarksApp, '5');
      assertTrue(!!folder);

      assertEquals(
          '(1)',
          getPowerBookmarksRowElement(powerBookmarksApp, '5')
              ?.getBookmarkDescriptionForTests(folder));
    });

    test('SetsExpandedDescription', async () => {
      const viewButton =
          powerBookmarksApp.$.bookmarksList.$.heading.$.viewButton;
      viewButton.click();
      await microtasksFinished();

      const folder = getBookmarkWithId(powerBookmarksApp, '4');
      assertTrue(!!folder);

      assertEquals(
          'child',
          getPowerBookmarksRowElement(powerBookmarksApp, '4')
              ?.getBookmarkDescriptionForTests(folder));
    });

    test('SetsExpandedSearchResultDescription', async () => {
      const viewButton =
          powerBookmarksApp.$.bookmarksList.$.heading.$.viewButton;
      viewButton.click();

      await performSearch('child bookmark');

      const folder = getBookmarkWithId(powerBookmarksApp, '4');
      assertTrue(!!folder);

      assertEquals(
          'child - All Bookmarks',
          getPowerBookmarksRowElement(powerBookmarksApp, '4')
              ?.getBookmarkDescriptionForTests(folder));
    });

    test('RenamesBookmark', async () => {
      const renamedBookmarkId = '4';
      powerBookmarksApp.$.contextMenu.fire(
          'rename-clicked', {id: renamedBookmarkId});

      await microtasksFinished();

      const rowItemElement =
          getPowerBookmarksRowItemElement(powerBookmarksApp, renamedBookmarkId);
      assertTrue(!!rowItemElement);
      let input =
          rowItemElement.shadowRoot.querySelector<CrInputElement>('cr-input');
      assertTrue(!!input);

      const inputChange = eventToPromise('input-change', rowItemElement);

      const newName = 'foo';
      input.value = newName;
      input.inputElement.dispatchEvent(new Event('change'));

      await inputChange;
      await microtasksFinished();

      // Committing a new input value should rename the bookmark and remove the
      // input.
      assertEquals(1, bookmarksApi.getCallCount('renameBookmark'));
      assertEquals(
          renamedBookmarkId, bookmarksApi.getArgs('renameBookmark')[0][0]);
      assertEquals(newName, bookmarksApi.getArgs('renameBookmark')[0][1]);
      input =
          rowItemElement.shadowRoot.querySelector<CrInputElement>('cr-input');
      assertFalse(!!input);
    });

    test('BlursRenameInput', async () => {
      const renamedBookmarkId = '4';
      powerBookmarksApp.$.contextMenu.fire(
          'rename-clicked', {id: renamedBookmarkId});

      await microtasksFinished();

      const rowElement = powerBookmarksApp.$.bookmarksList.shadowRoot
                             .querySelector<PowerBookmarkRowElement>(
                                 `#bookmark-${renamedBookmarkId}`);
      assertTrue(!!rowElement);
      const rowItemElement =
          rowElement.shadowRoot.querySelector('power-bookmark-row-item');
      assertTrue(!!rowItemElement);
      let input =
          rowItemElement.shadowRoot.querySelector<CrInputElement>('cr-input');
      const inputBlurred = eventToPromise(
          'input-change',
          getPowerBookmarksRowItemElement(
              powerBookmarksApp, renamedBookmarkId)!);
      assertTrue(!!input);
      input.inputElement.blur();
      await inputBlurred;

      await microtasksFinished();

      // Blurring the input should remove it.
      input =
          rowItemElement.shadowRoot.querySelector<CrInputElement>('cr-input');
      assertFalse(!!input);
    });

    test('ShowsFolderImages', () => {
      const viewButton =
          powerBookmarksApp.$.bookmarksList.$.heading.$.viewButton;
      viewButton.click();



      const bookmarksBarFolderElement =
          getCrUrlListItemElementWithId('SIDE_PANEL_BOOKMARK_BAR_ID');
      assertTrue(!!bookmarksBarFolderElement);
      assertEquals(0, bookmarksBarFolderElement.imageUrls.length);

      const childFolderElement = getCrUrlListItemElementWithId('5');
      assertTrue(!!childFolderElement);
      assertNotEquals(0, childFolderElement.imageUrls.length);
    });

    test('DeletesSelectedBookmarks', async () => {
      const editButton =
          powerBookmarksApp.$.bookmarksList.$.heading.$.editButton;
      editButton.click();



      await selectBookmark('3');
      await selectBookmark('5');



      const deleteButton: HTMLButtonElement =
          powerBookmarksApp.shadowRoot.querySelector('#deleteButton')!;
      assertFalse(deleteButton.disabled);
      deleteButton.click();



      assertEquals(1, bookmarksApi.getCallCount('deleteBookmarks'));
      assertEquals('3', bookmarksApi.getArgs('deleteBookmarks')[0][0]);
      assertEquals('5', bookmarksApi.getArgs('deleteBookmarks')[0][1]);
    });

    test('DeletedBookmarksCount', async () => {
      // Add a folder with 2 urls and 1 empty folder.
      bookmarksApi.callbackRouterRemote.onBookmarkNodeAdded({
        id: '100',
        parentId: FOLDERS[1]!.id,
        url: null,
        index: 0,
        title: 'Parent folder',
        dateAdded: null,
        dateLastUsed: null,
        unmodifiable: false,
        children: [
          {
            id: '101',
            parentId: '100',
            index: 0,
            title: 'Nested bookmark',
            url: 'http://nested/bookmark/',
            dateAdded: null,
            dateLastUsed: null,
            unmodifiable: false,
            children: null,
          },
          {
            id: '102',
            parentId: '100',
            index: 1,
            title: 'Second Nested bookmark',
            url: 'http://nested/bookmark/2',
            dateAdded: null,
            dateLastUsed: null,
            unmodifiable: false,
            children: null,
          },
          {
            id: '103',
            parentId: '100',
            index: 2,
            title: 'Empty nested folder',
            url: null,
            dateAdded: null,
            dateLastUsed: null,
            unmodifiable: false,
            children: null,
          },
        ],
      });

      await microtasksFinished();

      const editButton =
          powerBookmarksApp.$.bookmarksList.$.heading.$.editButton;
      editButton.click();



      await selectBookmark('100');



      const deleteButton: HTMLButtonElement =
          powerBookmarksApp.shadowRoot.querySelector('#deleteButton')!;
      assertFalse(deleteButton.disabled);
      deleteButton.click();



      assertEquals(1, bookmarksApi.getCallCount('deleteBookmarks'));
      assertEquals('100', bookmarksApi.getArgs('deleteBookmarks')[0][0]);

      const args = await pluralStringProxy.whenCalled('getPluralString');
      assertEquals('bookmarkDeletionCount', args.messageName);

      // Total count should be 2 because the empty folder is not counted.
      assertEquals(2, args.itemCount);
    });


    test('EditBookmarks', async () => {
      const bookmarkId = '3';
      const bookmark = getBookmarkWithId(powerBookmarksApp, bookmarkId)!;
      const contextMenu = powerBookmarksApp.$.contextMenu;
      const editClicked = eventToPromise('edit-clicked', contextMenu);

      // Open the context menu.
      contextMenu.showAtPosition(
          new MouseEvent('click'), [bookmark], false, false, false, 1);
      await microtasksFinished();

      // Get the edit option in the menu.
      const menuItems =
          contextMenu.shadowRoot.querySelectorAll('.dropdown-item');
      assertTrue(
          menuItems[4]!.textContent.includes(
              loadTimeData.getString('menuEdit')));
      const editItem = contextMenu.shadowRoot.querySelectorAll<HTMLElement>(
          '.dropdown-item')[4]!;

      // Click on edit and wait for the call to propagate.
      editItem.click();
      await editClicked;
      await microtasksFinished();

      // The native edit dialog is opened.
      assertEquals(1, bookmarksApi.getCallCount('contextMenuEdit'));
      assertEquals(bookmarkId, bookmarksApi.getArgs('contextMenuEdit')[0][0]);
    });

    test('MoveBookmarks', async () => {
      const bookmarkId = '3';
      const bookmarks = [
        getBookmarkWithId(powerBookmarksApp, bookmarkId)!,
        getBookmarkWithId(powerBookmarksApp, '5')!,
      ];
      const contextMenu = powerBookmarksApp.$.contextMenu;
      const editClicked = eventToPromise('edit-clicked', contextMenu);

      // Open the context menu.
      contextMenu.showAtPosition(
          new MouseEvent('click'), bookmarks, false, false, false, 1);
      await microtasksFinished();

      // Get the move option in the menu.
      const menuItems =
          contextMenu.shadowRoot.querySelectorAll('.dropdown-item');
      assertTrue(
          menuItems[4]!.textContent.includes(
              loadTimeData.getString('tooltipMove')));
      const moveItem = contextMenu.shadowRoot.querySelectorAll<HTMLElement>(
          '.dropdown-item')[4]!;

      // Click on move and wait for the call to propagate.
      moveItem.click();
      await editClicked;
      await microtasksFinished();

      // The native move dialog is opened.
      assertEquals(1, bookmarksApi.getCallCount('contextMenuMove'));
      assertEquals(bookmarkId, bookmarksApi.getArgs('contextMenuMove')[0][0]);
    });

    test('LogsBookmarkCountMetric', async () => {
      // Initially should have 4 bookmarks shown.
      assertEquals(
          1, metrics.count('PowerBookmarks.SidePanel.BookmarksShown', 4));

      await openBookmark('5');

      // Folder with id 5 only has 1 bookmark shown.
      assertEquals(
          1, metrics.count('PowerBookmarks.SidePanel.BookmarksShown', 1));
    });

    test('NavigatesBackToParentFolder', async () => {
      const heading = powerBookmarksApp.$.bookmarksList.$.heading;
      const rootHeader = heading.shadowRoot.querySelector('#root-header');
      assertTrue(!!rootHeader);
      const folderHeader = heading.shadowRoot.querySelector('#folder-header');
      assertTrue(!!folderHeader);

      // Initially at root: root-header is active, folder-header is inactive.
      assertTrue(rootHeader.classList.contains('active'));
      assertFalse(folderHeader.classList.contains('active'));

      // Navigate forward to folder '5' (contains 1 child).
      await openBookmark('5');
      assertEquals(
          1, metrics.count('PowerBookmarks.SidePanel.BookmarksShown', 1));

      // In folder 5: folder-header is active, root-header is inactive.
      assertFalse(rootHeader.classList.contains('active'));
      assertTrue(folderHeader.classList.contains('active'));

      // The active title span shows 'Folder 5'.
      const activeTitle =
          heading.shadowRoot.querySelector('#folder-header .title-span.active');
      assertTrue(!!activeTitle);
      assertEquals('Child folder', activeTitle.textContent.trim());

      // Click the back button on the list heading.
      const backButton =
          folderHeader.shadowRoot!.querySelector<HTMLElement>('#backButton');
      assertTrue(!!backButton);

      // Wait for back navigation metrics logging to complete.
      const metricsLogged = eventToPromise(
          'bookmark-count-recorded', powerBookmarksApp.$.bookmarksList);
      backButton.click();
      await metricsLogged;

      // Navigated back to root: root-header is active again, folder-header
      // is inactive.
      assertTrue(rootHeader.classList.contains('active'));
      assertFalse(folderHeader.classList.contains('active'));
      assertEquals(
          2, metrics.count('PowerBookmarks.SidePanel.BookmarksShown', 4));
    });

    test('TogglesSectionVisibilityAndEmptyStates', async () => {
      const search = powerBookmarksApp.$.searchField;
      const labels = powerBookmarksApp.$.labels;
      const heading = powerBookmarksApp.$.bookmarksList.$.heading;
      const bookmarksList = powerBookmarksApp.$.bookmarksList.$.bookmarks;
      const topLevelEmptyState = powerBookmarksApp.$.topLevelEmptyState;
      const footer = powerBookmarksApp.$.footer;
      assertEquals(
          loadTimeData.getString('emptyTitle'), topLevelEmptyState.heading);
      assertEquals(
          loadTimeData.getString('emptyBody'), topLevelEmptyState.body);

      // Has bookmarks.
      assertFalse(isHidden(search));
      assertTrue(isHidden(labels));
      assertFalse(isHidden(heading));
      assertTrue(
          isHidden(powerBookmarksApp.$.bookmarksList.$.folderEmptyStateA));
      assertFalse(isHidden(bookmarksList));
      assertTrue(isHidden(topLevelEmptyState));
      assertFalse(isHidden(footer));

      // Opening an empty folder moves the UI from list A to list B.
      await openBookmark('SIDE_PANEL_BOOKMARK_BAR_ID');

      assertFalse(isHidden(search));
      assertTrue(isHidden(labels));
      assertFalse(isHidden(heading));
      assertFalse(
          isHidden(powerBookmarksApp.$.bookmarksList.$.folderEmptyStateB));
      assertFalse(isHidden(bookmarksList));
      assertTrue(isHidden(topLevelEmptyState));
      assertFalse(isHidden(footer));

      // A search with no results.
      await performSearch('abcdef');
      assertEquals(
          loadTimeData.getString('emptyTitleSearch'),
          topLevelEmptyState.heading);

      assertFalse(isHidden(search));
      assertTrue(isHidden(labels));
      assertTrue(isHidden(heading));
      assertTrue(
          isHidden(powerBookmarksApp.$.bookmarksList.$.folderEmptyStateB));
      assertTrue(isHidden(bookmarksList));
      assertFalse(isHidden(topLevelEmptyState));
      assertTrue(isHidden(footer));

      // Adding a tracked product shows filter chips.
      const newProduct = {
        bookmarkId: BigInt(3),
        info: {
          title: 'Product Baz',
          clusterTitle: 'Product Cluster Baz',
          domain: 'baz.com',
          imageUrl: 'https://baz.com/image',
          productUrl: 'https://baz.com/product',
          currentPrice: '$56',
          previousPrice: '$78',
          clusterId: BigInt(12345),
          categoryLabels: [],
          priceSummary: '',
        },
      };

      callbackRouterRemote.priceTrackedForBookmark(newProduct);
      await microtasksFinished();
      assertFalse(isHidden(labels));
    });

    test('PriceTrackingChipRemainsVisibleAfterSearch', async () => {
      const newProduct = {
        bookmarkId: BigInt(3),
        info: {
          title: 'Product Baz',
          clusterTitle: 'Product Cluster Baz',
          domain: 'baz.com',
          imageUrl: 'https://baz.com/image',
          productUrl: 'https://baz.com/product',
          currentPrice: '$56',
          previousPrice: '$78',
          clusterId: BigInt(12345),
          categoryLabels: [],
          priceSummary: '',
        },
      };

      callbackRouterRemote.priceTrackedForBookmark(newProduct);
      await microtasksFinished();

      const rowItem = getPowerBookmarksRowItemElement(powerBookmarksApp, '3');
      assertTrue(!!rowItem);
      await rowItem.updateComplete;
      const badge = rowItem.shadowRoot.querySelector('sp-list-item-badge');
      assertTrue(!!badge);
      assertFalse(isHidden(badge));

      await performSearch('first');

      const searchedRowItem =
          getPowerBookmarksRowItemElement(powerBookmarksApp, '3');
      assertTrue(!!searchedRowItem);
      await searchedRowItem.updateComplete;
      const searchedBadge =
          searchedRowItem.shadowRoot.querySelector('sp-list-item-badge');
      assertTrue(!!searchedBadge);
      assertFalse(isHidden(searchedBadge));
    });

    test('PriceTrackingChipHiddenOnUrlChange', async () => {
      callbackRouterRemote.priceTrackedForBookmark(
          createTrackedProduct(BigInt(3), BigInt(12345), {
            previousPrice: '$78',
          }));
      await microtasksFinished();

      const labels = powerBookmarksApp.$.labels;
      assertFalse(isHidden(labels));
      assertTrue(!!getPriceTrackingBadge('3'));

      const shoppingDataCallsBeforeChange = priceTrackingHandler.getCallCount(
          'getAllShoppingBookmarkProductInfo');

      // Changing only the title preserves price tracking state and skips
      // refreshing shopping data.
      bookmarksApi.callbackRouterRemote.onBookmarkNodeChanged(
          '3', 'Renamed product', 'http://child/bookmark/1/');
      await microtasksFinished();

      assertFalse(isHidden(labels));
      assertTrue(!!getPriceTrackingBadge('3'));
      assertEquals(
          shoppingDataCallsBeforeChange,
          priceTrackingHandler.getCallCount(
              'getAllShoppingBookmarkProductInfo'));

      // Changing the URL clears price tracking state, hides the chips, and
      // refreshes shopping data.
      bookmarksApi.callbackRouterRemote.onBookmarkNodeChanged(
          '3', 'Renamed product', 'https://example.com/');
      await microtasksFinished();

      assertTrue(isHidden(labels));
      assertFalse(!!getPriceTrackingBadge('3'));
      assertEquals(
          shoppingDataCallsBeforeChange + 1,
          priceTrackingHandler.getCallCount(
              'getAllShoppingBookmarkProductInfo'));
    });

    test('PriceTrackingFilterUpdatesOnUrlChange', async () => {
      callbackRouterRemote.priceTrackedForBookmark(
          createTrackedProduct(BigInt(3), BigInt(12345)));
      callbackRouterRemote.priceTrackedForBookmark(
          createTrackedProduct(BigInt(4), BigInt(12345), {
            productUrl: 'http://child/bookmark/2/',
          }));
      await microtasksFinished();

      const labels = powerBookmarksApp.$.labels;
      const chip = labels.shadowRoot.querySelector<HTMLElement>('cr-chip');
      assertTrue(!!chip);
      chip.click();
      await microtasksFinished();

      assertEquals(2, getBookmarks(powerBookmarksApp).length);

      // Changing one bookmark's URL removes it from the tracked filter list
      // while keeping the other tracked bookmark.
      bookmarksApi.callbackRouterRemote.onBookmarkNodeChanged(
          '3', 'First child bookmark', 'https://example.com/other');
      await microtasksFinished();

      assertFalse(isHidden(labels));
      assertArrayEquals(['4'], getBookmarks(powerBookmarksApp).map(b => b.id));

      // Changing the last tracked bookmark's URL clears the filter chip and
      // restores the unfiltered list without price tracking badges.
      bookmarksApi.callbackRouterRemote.onBookmarkNodeChanged(
          '4', 'Second child bookmark', 'https://example.com/other2');
      await microtasksFinished();

      assertTrue(isHidden(labels));
      assertEquals(4, getBookmarks(powerBookmarksApp).length);
      assertFalse(!!getPriceTrackingBadge('3'));
      assertFalse(!!getPriceTrackingBadge('4'));
    });

    test('PreventsClickDuringDrag', async () => {
      // Top level folder has 4 bookmarks.
      assertEquals(4, getBookmarksInList(powerBookmarksApp, 0).length);

      // Simulate a drag occurring and then click the folder.
      getPowerBookmarksRowElement(powerBookmarksApp, '5')!.hasActiveDrag = true;
      await microtasksFinished();

      getCrUrlListItemElementWithId('5')!.click();
      await microtasksFinished();

      // Folder should still have 4 bookmarks because the click was ignored.
      assertEquals(4, getBookmarksInList(powerBookmarksApp, 0).length);
    });

    test('ContextMenuClosesOnFocusout', async () => {
      const bookmarks = getBookmarks(powerBookmarksApp);
      assertTrue(bookmarks.length > 0);
      const bookmark = bookmarks[0]!;

      // Open context menu.
      powerBookmarksApp.$.contextMenu.showAt(
          document.body, [bookmark], false, false, false, 0);
      await microtasksFinished();
      assertTrue(powerBookmarksApp.$.contextMenu.isOpen());

      // Simulate blur by dispatching focusout event with relatedTarget outside
      // the menu.
      const event = new FocusEvent('focusout', {
        relatedTarget: document.body,
      });
      powerBookmarksApp.$.contextMenu.$.menu.dispatchEvent(event);

      await microtasksFinished();

      assertFalse(powerBookmarksApp.$.contextMenu.isOpen());
    });

    test('DynamicManagedFolderLifecycleAndPolicyGuard', async () => {
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      const customApi = new TestBookmarksApiProxy();
      customApi.setAllBookmarks([
        ...structuredClone(FOLDERS),
        {
          id: 'SIDE_PANEL_MANAGED_BOOKMARKS_ID',
          parentId: 'SIDE_PANEL_ROOT_BOOKMARK_ID',
          index: 2,
          title: 'Managed bookmarks',
          url: null,
          dateAdded: null,
          dateLastUsed: null,
          unmodifiable: true,
          children: [],
        },
      ]);
      BookmarksApiProxyImpl.setInstance(customApi);

      const app = document.createElement('power-bookmarks-app');
      const recordedPromise = eventToPromise('bookmark-count-recorded', app);
      const parentElement = document.createElement('div');
      parentElement.style.height = '500px';
      parentElement.appendChild(app);
      document.body.appendChild(parentElement);

      await customApi.whenCalled('getAllBookmarks');
      await recordedPromise;
      await microtasksFinished();
      powerBookmarksApp = app;

      // Empty managed folder is hidden at top level.
      assertEquals(
          undefined, getBookmarkWithId(app, 'SIDE_PANEL_MANAGED_BOOKMARKS_ID'));

      // Changing managed folder title while empty does not crash or reveal it.
      customApi.callbackRouterRemote.onBookmarkNodeChanged(
          'SIDE_PANEL_MANAGED_BOOKMARKS_ID', 'Managed by corp', '');
      await microtasksFinished();
      assertEquals(
          undefined, getBookmarkWithId(app, 'SIDE_PANEL_MANAGED_BOOKMARKS_ID'));

      // Adding a managed child exposes the managed folder.
      customApi.callbackRouterRemote.onBookmarkNodeAdded({
        id: 'managed_1',
        title: 'Corp Link',
        index: 0,
        parentId: 'SIDE_PANEL_MANAGED_BOOKMARKS_ID',
        url: 'https://corp.example.com/',
        children: null,
        dateAdded: 10,
        dateLastUsed: null,
        unmodifiable: true,
      });
      await microtasksFinished();
      assertTrue(!!getBookmarkWithId(app, 'SIDE_PANEL_MANAGED_BOOKMARKS_ID'));

      // Opening the dynamically populated managed folder, updating its title,
      // and receiving live additions must keep activeFolderPath and UI in sync,
      // while policy guards block New Folder and Add Current Tab.
      await openBookmark('SIDE_PANEL_MANAGED_BOOKMARKS_ID');
      await microtasksFinished();
      customApi.callbackRouterRemote.onBookmarkNodeChanged(
          'SIDE_PANEL_MANAGED_BOOKMARKS_ID', 'Managed Renamed', '');
      await microtasksFinished();
      const activeTitle =
          app.$.bookmarksList.$.heading.shadowRoot.querySelector(
              '#folder-header .title-span.active');
      assertTrue(!!activeTitle);
      assertEquals('Managed Renamed', activeTitle.textContent.trim());

      customApi.callbackRouterRemote.onBookmarkNodeAdded({
        id: 'managed_2',
        title: 'Corp Link 2',
        index: 1,
        parentId: 'SIDE_PANEL_MANAGED_BOOKMARKS_ID',
        url: 'https://corp2.example.com/',
        children: null,
        dateAdded: 11,
        dateLastUsed: null,
        unmodifiable: true,
      });
      await microtasksFinished();
      assertTrue(!!getBookmarkWithId(app, 'managed_2'));

      getAddNewFolderButton().click();
      await microtasksFinished();
      assertTrue(app.$.disabledFeatureDialog.open);
      assertEquals(0, customApi.getCallCount('createFolder'));

      app.$.disabledFeatureDialog.close();
      app.shadowRoot.querySelector<HTMLElement>(
                        '#addCurrentTabButton')!.click();
      await microtasksFinished();
      assertTrue(app.$.disabledFeatureDialog.open);
      assertEquals(0, customApi.getCallCount('bookmarkCurrentTabInFolder'));

      // Navigate back and remove the managed children; the folder hides again.
      const folderHeader =
          app.$.bookmarksList.$.heading.shadowRoot.querySelector(
              '#folder-header');
      assertTrue(!!folderHeader);
      const backButton =
          folderHeader.shadowRoot!.querySelector<HTMLElement>('#backButton');
      assertTrue(!!backButton);
      const backRecorded =
          eventToPromise('bookmark-count-recorded', app.$.bookmarksList);
      backButton.click();
      await backRecorded;
      await microtasksFinished();

      customApi.callbackRouterRemote.onBookmarkNodesRemoved(
          ['managed_1', 'managed_2']);
      await microtasksFinished();
      assertEquals(
          undefined, getBookmarkWithId(app, 'SIDE_PANEL_MANAGED_BOOKMARKS_ID'));
    });

    test('ShowUiOnlyCalledOnce', async () => {
      // connectedCallback was already called once during setup.
      assertEquals(1, bookmarksApi.getArgs('showUi').length);

      // Detach and re-attach the element to simulate switching away and back.
      const parent = powerBookmarksApp.parentElement;
      assertTrue(!!parent);
      powerBookmarksApp.remove();
      parent.appendChild(powerBookmarksApp);

      await microtasksFinished();

      // Verify showUi was NOT called a second time.
      assertEquals(1, bookmarksApi.getArgs('showUi').length);
    });
  });
});
