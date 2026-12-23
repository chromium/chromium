// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome/browser/resources/side_panel/bookmarks/power_bookmarks_list.js';

import {BookmarksApiProxyImpl} from 'chrome/browser/resources/side_panel/bookmarks/bookmarks_api_proxy.js';
import {editingDisabledByPolicy, PowerBookmarksService} from 'chrome/browser/resources/side_panel/bookmarks/power_bookmarks_service.js';
import type {BookmarksTreeNode} from 'chrome/browser/ui/webui/side_panel/bookmarks/bookmarks.mojom-webui.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome/test/data/webui/chai_assert.js';
import {TestBookmarksApiProxy} from 'chrome/test/data/webui/side_panel/bookmarks/test_bookmarks_api_proxy.js';
import {TestPowerBookmarksDelegate} from 'chrome/test/data/webui/side_panel/bookmarks/test_power_bookmarks_delegate.js';
import {TestMock} from 'chrome/test/data/webui/test_mock.js';
import {TestPluralStringProxy} from 'chrome/test/data/webui/test_plural_string_proxy.js';
import {microtasksFinished} from 'chrome/test/data/webui/test_util.js';
import type {BookmarkProductInfo} from 'ui/webui/resources/cr_components/commerce/shared.mojom-webui.js';
import {PageImageServiceBrowserProxy} from 'ui/webui/resources/cr_components/page_image_service/browser_proxy.js';
import {PageImageServiceHandlerRemote} from 'ui/webui/resources/cr_components/page_image_service/page_image_service.mojom-webui.js';
import {PluralStringProxyImpl} from 'ui/webui/resources/js/plural_string_proxy.js';

class ServiceTestPowerBookmarksDelegate extends TestPowerBookmarksDelegate {
  productImageUrls = new Map<string, string>();

  override onBookmarkChanged(id: string, urlChanged: boolean) {
    super.onBookmarkChanged(id, urlChanged);
    if (urlChanged) {
      this.productImageUrls.clear();
    }
  }

  override getProductImageUrl(bookmark: BookmarksTreeNode): string {
    super.getProductImageUrl(bookmark);
    return this.productImageUrls.get(bookmark.id) ?? '';
  }

  override getTrackedProductInfos() {
    const productInfo = {
      title: 'Sample Product',
      clusterTitle: 'Sample Cluster',
      domain: 'sampledomain.com',
      imageUrl: 'http://example.com/sample.jpg',
      productUrl: 'http://example.com/sample-product',
      currentPrice: '29.99',
      previousPrice: '39.99',
      clusterId: BigInt(1),
      categoryLabels: ['electronics', 'gadgets'],
      price: '29.99',
      rating: '4.5',
      description: 'This is a sample product description.',
      priceSummary: '',
    };

    const bookmarkProductInfo: BookmarkProductInfo = {
      bookmarkId: BigInt(3),
      info: productInfo,
    };
    this.methodCalled('getTrackedProductInfos');

    const trackedProductInfos = {'3': bookmarkProductInfo};
    return trackedProductInfos;
  }
}

suite('SidePanelPowerBookmarksServiceTest', () => {
  let delegate: ServiceTestPowerBookmarksDelegate;
  let service: PowerBookmarksService;
  let bookmarksApi: TestBookmarksApiProxy;
  let imageServiceHandler: TestMock<PageImageServiceHandlerRemote>&
      PageImageServiceHandlerRemote;

  const folders: BookmarksTreeNode[] = [
    {
      id: 'SIDE_PANEL_OTHER_BOOKMARKS_ID',
      parentId: 'SIDE_PANEL_ROOT_BOOKMARK_ID',
      index: 0,
      title: 'Other Bookmarks',
      url: null,
      dateAdded: null,
      dateLastUsed: null,
      unmodifiable: false,
      children: [
        {
          id: '3',
          parentId: 'SIDE_PANEL_OTHER_BOOKMARKS_ID',
          index: 0,
          title: 'First child bookmark',
          url: 'http://child/bookmark/1/',
          dateAdded: 1,
          dateLastUsed: 4,
          children: null,
          unmodifiable: false,
        },
        {
          id: '4',
          parentId: 'SIDE_PANEL_OTHER_BOOKMARKS_ID',
          index: 1,
          title: 'Second child bookmark',
          url: 'http://child/bookmark/2/',
          dateAdded: 3,
          dateLastUsed: 3,
          children: null,
          unmodifiable: false,
        },
        {
          id: '5',
          parentId: 'SIDE_PANEL_OTHER_BOOKMARKS_ID',
          index: 2,
          title: 'Child folder',
          url: null,
          dateAdded: 2,
          dateLastUsed: null,
          unmodifiable: false,
          children: [
            {
              id: '6',
              parentId: '5',
              index: 0,
              title: 'Nested bookmark',
              url: 'http://nested/bookmark/',
              dateAdded: 4,
              dateLastUsed: null,
              children: null,
              unmodifiable: false,
            },
          ],
        },
      ],
    },
  ];

  // More complex folder structure, including a more extensive hierarchy and
  // inverted dateAdded between parents/children. Not used by default in tests.
  const complexAllBookmarks: BookmarksTreeNode[] = [
    {
      id: 'SIDE_PANEL_OTHER_BOOKMARKS_ID',
      parentId: 'SIDE_PANEL_ROOT_BOOKMARK_ID',
      index: 0,
      title: 'Other Bookmarks',
      url: null,
      dateAdded: null,
      dateLastUsed: null,
      unmodifiable: false,
      children: [
        {
          id: '3',
          parentId: 'SIDE_PANEL_OTHER_BOOKMARKS_ID',
          index: 0,
          title: 'Child folder',
          url: null,
          dateAdded: 4,
          dateLastUsed: null,
          unmodifiable: false,
          children: [
            {
              id: '7',
              parentId: '3',
              index: 0,
              title: 'Nested bookmark',
              url: 'http://nested/bookmark/',
              dateAdded: 1,
              dateLastUsed: 10,
              unmodifiable: false,
              children: null,
            },
          ],
        },
        {
          id: '4',
          parentId: 'SIDE_PANEL_OTHER_BOOKMARKS_ID',
          index: 1,
          title: 'Child folder',
          url: null,
          dateAdded: 2,
          dateLastUsed: null,
          unmodifiable: false,
          children: [
            {
              id: '8',
              parentId: '4',
              index: 0,
              title: 'Nested bookmark',
              url: 'http://nested/bookmark/',
              dateAdded: 5,
              dateLastUsed: 6,
              unmodifiable: false,
              children: null,
            },
          ],
        },
        {
          id: '5',
          parentId: 'SIDE_PANEL_OTHER_BOOKMARKS_ID',
          index: 2,
          title: 'Child folder',
          url: null,
          dateAdded: 6,
          dateLastUsed: null,
          unmodifiable: false,
          children: [
            {
              id: '10',
              parentId: '5',
              index: 0,
              title: 'Child folder',
              url: null,
              dateAdded: 8,
              dateLastUsed: null,
              unmodifiable: false,
              children: [
                {
                  id: '13',
                  parentId: '10',
                  index: 0,
                  title: 'Nested folder',
                  url: null,
                  dateAdded: 0,
                  dateLastUsed: null,
                  unmodifiable: false,
                  children: [],
                },
              ],
            },
          ],
        },
        {
          id: '6',
          parentId: 'SIDE_PANEL_OTHER_BOOKMARKS_ID',
          index: 3,
          title: 'Child folder',
          url: null,
          dateAdded: 3,
          dateLastUsed: null,
          unmodifiable: false,
          children: [
            {
              id: '12',
              parentId: '6',
              index: 0,
              title: 'Child folder',
              url: null,
              dateAdded: 3,
              dateLastUsed: null,
              unmodifiable: false,
              children: [
                {
                  id: '14',
                  parentId: '12',
                  index: 0,
                  title: 'Nested bookmark',
                  url: 'http://nested/bookmark/',
                  dateAdded: 9,
                  dateLastUsed: 1,
                  unmodifiable: false,
                  children: null,
                },
              ],
            },
          ],
        },
      ],
    },
  ];

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;

    bookmarksApi = new TestBookmarksApiProxy();
    bookmarksApi.setAllBookmarks(structuredClone(folders));
    BookmarksApiProxyImpl.setInstance(bookmarksApi);

    const pluralString = new TestPluralStringProxy();
    PluralStringProxyImpl.setInstance(pluralString);

    imageServiceHandler = TestMock.fromClass(PageImageServiceHandlerRemote);
    PageImageServiceBrowserProxy.setInstance(
        new PageImageServiceBrowserProxy(imageServiceHandler));
    imageServiceHandler.setResultFor('getPageImageUrl', Promise.resolve({
      result: {imageUrl: 'https://example.com/image.png'},
    }));

    delegate = new ServiceTestPowerBookmarksDelegate();
    service = new PowerBookmarksService(delegate);
    service.startListening();

    await delegate.whenCalled('onBookmarksLoaded');
  });

  test('FiltersTopLevelBookmarks', () => {
    const defaultBookmarks =
        service.filterBookmarks(undefined, 0, undefined, []);
    assertEquals(folders[0]!.children!.length, defaultBookmarks.length);
  });

  test('FiltersByFolder', () => {
    const folder = service.findBookmarkWithId('5');
    const folderBookmarks = service.filterBookmarks(folder, 0, undefined, []);
    assertEquals(
        folders[0]!.children![2]!.children!.length, folderBookmarks.length);
  });

  test('FiltersBySearchQuery', () => {
    const searchBookmarks = service.filterBookmarks(undefined, 0, 'http', []);
    assertEquals(searchBookmarks.length, 3);
  });

  test('FiltersByFolderAndSearchQuery', () => {
    const folder = service.findBookmarkWithId('5');
    const primaryList = service.filterBookmarks(folder, 0, 'http', []);
    const secondaryList =
        service.filterBookmarks(undefined, 0, 'http', [], folder);
    assertEquals(primaryList.length, 1);
    assertEquals(secondaryList.length, 2);
  });

  test('FiltersByPriceTracking', () => {
    const searchBookmarks = service.filterBookmarks(
        undefined, 0, undefined,
        [{label: 'Price Tracking', icon: '', active: true}]);
    assertEquals(searchBookmarks.length, 1);
    assertEquals(searchBookmarks[0]!.id, '3');
  });

  test('SortsByNewest', () => {
    const sortedBookmarks =
        service.filterBookmarks(undefined, 0, undefined, []);
    assertEquals(sortedBookmarks[0]!.id, '5');
    assertEquals(sortedBookmarks[1]!.id, '4');
    assertEquals(sortedBookmarks[2]!.id, '3');
  });

  test('SortsByNewestWithComplexDescendants', async () => {
    bookmarksApi.setAllBookmarks(complexAllBookmarks);
    service.startListening();

    await delegate.whenCalled('onBookmarksLoaded');

    const sortedBookmarks =
        service.filterBookmarks(undefined, 0, undefined, []);
    assertEquals(sortedBookmarks[0]!.id, '6');
    assertEquals(sortedBookmarks[1]!.id, '5');
    assertEquals(sortedBookmarks[2]!.id, '4');
    assertEquals(sortedBookmarks[3]!.id, '3');
  });

  test('SortsByOldest', () => {
    const sortedBookmarks =
        service.filterBookmarks(undefined, 1, undefined, []);
    assertEquals(sortedBookmarks[0]!.id, '5');
    assertEquals(sortedBookmarks[1]!.id, '3');
    assertEquals(sortedBookmarks[2]!.id, '4');
  });

  test('SortsByOldestWithComplexDescendants', async () => {
    bookmarksApi.setAllBookmarks(complexAllBookmarks);
    service.startListening();

    await delegate.whenCalled('onBookmarksLoaded');

    const sortedBookmarks =
        service.filterBookmarks(undefined, 1, undefined, []);
    assertEquals(sortedBookmarks[0]!.id, '5');
    assertEquals(sortedBookmarks[1]!.id, '3');
    assertEquals(sortedBookmarks[2]!.id, '4');
    assertEquals(sortedBookmarks[3]!.id, '6');
  });

  test('SortsByLastOpened', () => {
    const sortedBookmarks =
        service.filterBookmarks(undefined, 2, undefined, []);
    assertEquals(sortedBookmarks[0]!.id, '5');
    assertEquals(sortedBookmarks[1]!.id, '3');
    assertEquals(sortedBookmarks[2]!.id, '4');
  });

  test('SortsByLastOpenedWithComplexDescendants', async () => {
    bookmarksApi.setAllBookmarks(complexAllBookmarks);
    service.startListening();

    await delegate.whenCalled('onBookmarksLoaded');

    const sortedBookmarks =
        service.filterBookmarks(undefined, 2, undefined, []);
    assertEquals(sortedBookmarks[0]!.id, '3');
    assertEquals(sortedBookmarks[1]!.id, '5');
    assertEquals(sortedBookmarks[2]!.id, '4');
    assertEquals(sortedBookmarks[3]!.id, '6');
  });

  test('SortsByAToZ', () => {
    const sortedBookmarks =
        service.filterBookmarks(undefined, 3, undefined, []);
    assertEquals(sortedBookmarks[0]!.id, '5');
    assertEquals(sortedBookmarks[1]!.id, '3');
    assertEquals(sortedBookmarks[2]!.id, '4');
  });

  test('SortsByZToA', () => {
    const sortedBookmarks =
        service.filterBookmarks(undefined, 4, undefined, []);
    assertEquals(sortedBookmarks[0]!.id, '5');
    assertEquals(sortedBookmarks[1]!.id, '4');
    assertEquals(sortedBookmarks[2]!.id, '3');
  });

  test('CallsOnBookmarkChanged', async () => {
    const folder = folders[0]!.children![2]!;
    bookmarksApi.callbackRouterRemote.onBookmarkNodeChanged(
        folder.id, 'Renamed folder', '');
    await microtasksFinished();

    assertEquals(1, delegate.getCallCount('onBookmarkChanged'));
    assertDeepEquals(
        [folder.id, false], delegate.getArgs('onBookmarkChanged')[0]);
    assertEquals(0, imageServiceHandler.getCallCount('getPageImageUrl'));
    assertEquals(0, delegate.getCallCount('setImageUrl'));

    const changedBookmark = folders[0]!.children![0]!;
    service.refreshDataForBookmarks(
        [service.findBookmarkWithId(changedBookmark.id)!]);
    await microtasksFinished();
    assertEquals(1, imageServiceHandler.getCallCount('getPageImageUrl'));
    const imageUrlCallsBeforeChange = delegate.getCallCount('setImageUrl');

    bookmarksApi.callbackRouterRemote.onBookmarkNodeChanged(
        changedBookmark.id, 'New title', changedBookmark.url!);
    await microtasksFinished();

    assertEquals(2, delegate.getCallCount('onBookmarkChanged'));
    assertDeepEquals(
        [changedBookmark.id, false], delegate.getArgs('onBookmarkChanged')[1]);
    assertEquals(1, imageServiceHandler.getCallCount('getPageImageUrl'));
    assertEquals(
        imageUrlCallsBeforeChange, delegate.getCallCount('setImageUrl'));

    bookmarksApi.callbackRouterRemote.onBookmarkNodeChanged(
        changedBookmark.id, 'New title', 'http://new/url');
    await microtasksFinished();

    assertEquals(3, delegate.getCallCount('onBookmarkChanged'));
    assertDeepEquals(
        [changedBookmark.id, true], delegate.getArgs('onBookmarkChanged')[2]);
    assertEquals(2, imageServiceHandler.getCallCount('getPageImageUrl'));
    assertEquals(
        'http://new/url', imageServiceHandler.getArgs('getPageImageUrl')[1][1]);
    assertEquals(
        '', delegate.getArgs('setImageUrl')[imageUrlCallsBeforeChange][1]);
  });

  test('ClearsStaleProductImageBeforeRefetchOnUrlChange', async () => {
    const changedBookmark = folders[0]!.children![0]!;
    delegate.productImageUrls.set(
        changedBookmark.id, 'https://example.com/product.jpg');

    // Title-only edits on an uncached shopping bookmark must not wipe its
    // product image or trigger PageImageService.
    bookmarksApi.callbackRouterRemote.onBookmarkNodeChanged(
        changedBookmark.id, 'Renamed product', changedBookmark.url!);
    await microtasksFinished();

    assertEquals(0, imageServiceHandler.getCallCount('getPageImageUrl'));
    assertEquals(0, delegate.getCallCount('setImageUrl'));

    // Changing the URL must clear stale product info via onBookmarkChanged
    // before image refresh runs so the new URL is fetched from
    // PageImageService instead of reusing the stale product image.
    bookmarksApi.callbackRouterRemote.onBookmarkNodeChanged(
        changedBookmark.id, 'Renamed product', 'http://new/url');
    await microtasksFinished();

    assertEquals(1, imageServiceHandler.getCallCount('getPageImageUrl'));
    assertEquals(
        'http://new/url', imageServiceHandler.getArgs('getPageImageUrl')[0][1]);
    assertEquals('', delegate.getArgs('setImageUrl')[0][1]);
    assertEquals(
        'https://example.com/image.png', delegate.getArgs('setImageUrl')[1][1]);
  });

  test('CallsOnBookmarkAdded', async () => {
    bookmarksApi.callbackRouterRemote.onBookmarkNodeAdded({
      id: '999',
      title: 'New bookmark',
      index: 0,
      parentId: folders[0]!.id,
      url: 'http://new/bookmark',
      children: null,
      dateAdded: null,
      dateLastUsed: null,
      unmodifiable: false,
    });
    await microtasksFinished();

    assertEquals(delegate.getCallCount('onBookmarkAdded'), 1);
  });

  test('CallsOnBookmarkMoved', async () => {
    const movedBookmark = folders[0]!.children![2]!.children![0]!;
    assertTrue(!!movedBookmark);
    bookmarksApi.callbackRouterRemote.onBookmarkNodeMoved(
        /*oldParentId=*/ folders[0]!.children![2]!
            .id,  // Moving from child folder.
        /*oldIndex=*/ 0,
        /*parentId=*/ folders[0]!.id,  // Moving to other bookmarks.
        /*index=*/ 0,
    );
    await microtasksFinished();

    assertEquals(delegate.getCallCount('onBookmarkMoved'), 1);
  });

  test('CallsOnBookmarkNodesRemoved', async () => {
    bookmarksApi.callbackRouterRemote.onBookmarkNodesRemoved(['3', '4']);
    await microtasksFinished();

    assertEquals(delegate.getCallCount('onBookmarkRemoved'), 2);
  });

  test('FindsBookmarkWithId', () => {
    const bookmarkWithValidId = service.findBookmarkWithId('6');
    assertEquals(bookmarkWithValidId!.id, '6');

    const bookmarkWithInvalidId = service.findBookmarkWithId('100');
    assertEquals(bookmarkWithInvalidId, undefined);
  });

  test('CanAddUrl', () => {
    const folder = service.findBookmarkWithId('SIDE_PANEL_OTHER_BOOKMARKS_ID');
    assertTrue(service.canAddUrl('http://new/url/', folder));
    assertFalse(service.canAddUrl('http://child/bookmark/1/', folder));
    assertTrue(service.canAddUrl('http://nested/bookmark/', folder));
  });

  test('RequestsImages', async () => {
    assertEquals(imageServiceHandler.getCallCount('getPageImageUrl'), 0);

    service.setMaxImageServiceRequestsForTesting(2);
    service.refreshDataForBookmarks([
      service.findBookmarkWithId('3')!,
      service.findBookmarkWithId('4')!,
      service.findBookmarkWithId('6')!,
    ]);

    assertEquals(imageServiceHandler.getCallCount('getPageImageUrl'), 2);
    await microtasksFinished();
    assertEquals(imageServiceHandler.getCallCount('getPageImageUrl'), 3);
  });

  test('OnBookmarkParentFolderChildrenReordered', async () => {
    const folder = service.findBookmarkWithId('SIDE_PANEL_OTHER_BOOKMARKS_ID')!;
    const b3 = service.findBookmarkWithId('3')!;
    const b4 = service.findBookmarkWithId('4')!;
    const b5 = service.findBookmarkWithId('5')!;

    assertDeepEquals(folder.children!, [b3, b4, b5]);

    bookmarksApi.callbackRouterRemote.onBookmarkParentFolderChildrenReordered(
        'SIDE_PANEL_OTHER_BOOKMARKS_ID', ['4', '5', '3']);
    await microtasksFinished();

    assertDeepEquals(folder.children!, [b4, b5, b3]);
  });

  test('HidesEmptyManagedFolderUntilPopulated', async () => {
    const emptyManagedFolder: BookmarksTreeNode = {
      id: 'SIDE_PANEL_MANAGED_BOOKMARKS_ID',
      parentId: 'SIDE_PANEL_ROOT_BOOKMARK_ID',
      index: 1,
      title: 'Managed bookmarks',
      url: null,
      dateAdded: null,
      dateLastUsed: null,
      unmodifiable: true,
      children: [],
    };
    bookmarksApi.setAllBookmarks(
        [...structuredClone(folders), emptyManagedFolder]);
    service.startListening();
    await delegate.whenCalled('onBookmarksLoaded');

    // Empty managed folder should not be shown at top level.
    let topLevel = service.filterBookmarks(undefined, 0, undefined, []);
    assertFalse(
        topLevel.some(node => node.id === 'SIDE_PANEL_MANAGED_BOOKMARKS_ID'));

    // Updating the managed folder's title while empty should update the stored
    // folder without crashing or exposing it.
    bookmarksApi.callbackRouterRemote.onBookmarkNodeChanged(
        'SIDE_PANEL_MANAGED_BOOKMARKS_ID', 'Managed by corp', '');
    await microtasksFinished();
    assertEquals(
        'Managed by corp',
        service.findBookmarkWithId('SIDE_PANEL_MANAGED_BOOKMARKS_ID')!.title);
    topLevel = service.filterBookmarks(undefined, 0, undefined, []);
    assertFalse(
        topLevel.some(node => node.id === 'SIDE_PANEL_MANAGED_BOOKMARKS_ID'));

    // Adding a managed bookmark dynamically should expose the managed folder
    // without crashing.
    bookmarksApi.callbackRouterRemote.onBookmarkNodeAdded({
      id: 'managed_1',
      title: 'Managed link',
      index: 0,
      parentId: 'SIDE_PANEL_MANAGED_BOOKMARKS_ID',
      url: 'https://managed.example.com/',
      children: null,
      dateAdded: 10,
      dateLastUsed: null,
      unmodifiable: true,
    });
    await microtasksFinished();

    topLevel = service.filterBookmarks(undefined, 0, undefined, []);
    const managedFolder =
        topLevel.find(node => node.id === 'SIDE_PANEL_MANAGED_BOOKMARKS_ID');
    assertTrue(!!managedFolder);

    // Editing dynamically loaded managed nodes must be disabled by policy.
    assertTrue(editingDisabledByPolicy([managedFolder]));
    assertTrue(
        editingDisabledByPolicy([service.findBookmarkWithId('managed_1')!]));
  });
});
