// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {ACCOUNT_HEADING_NODE_ID, BookmarkManagerApiProxyAndroid, BookmarksApiProxyImpl, BrowserProxyImpl, DragInfo, OpenAllBookmarksContext, PermanentFolderType, ROOT_NODE_ID} from 'chrome://bookmarks/bookmarks.js';
import {WindowOpenDisposition} from 'chrome://resources/mojo/ui/base/mojom/window_open_disposition.mojom-webui.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';

import {TestBookmarksApiProxy} from './test_bookmarks_api_proxy.js';
import {TestBookmarksBrowserProxy} from './test_browser_proxy.js';
import {TestStore} from './test_store.js';
import {createFolder, createItem, testTree} from './test_util.js';

suite('BookmarkManagerApiProxyAndroid', function() {
  let proxy: BookmarkManagerApiProxyAndroid;
  let browserProxy: TestBookmarksBrowserProxy;
  let bookmarksApi: TestBookmarksApiProxy;
  let store: TestStore;

  setup(function() {
    browserProxy = new TestBookmarksBrowserProxy();
    BrowserProxyImpl.setInstance(browserProxy);
    bookmarksApi = new TestBookmarksApiProxy();
    BookmarksApiProxyImpl.setInstance(bookmarksApi);

    const nodes = testTree(
        createFolder(
            'bar-uuid',
            [
              createItem('a-uuid', {
                title: 'A',
                url: 'https://a.example/',
                legacy: {id: BigInt(10)},
              }),
              createItem('b-uuid', {
                title: 'B',
                url: 'https://b.example/',
                legacy: {id: BigInt(11)},
              }),
              createItem('c-uuid', {
                title: 'C',
                url: 'https://c.example/',
                legacy: {id: BigInt(12)},
              }),
              createItem('d-uuid', {
                title: 'D',
                url: 'https://d.example/',
                legacy: {id: BigInt(13)},
              }),
              createItem('e-uuid', {
                title: 'E',
                url: 'https://e.example/',
                legacy: {id: BigInt(14)},
              }),
            ],
            {
              permanentFolderType: PermanentFolderType.kBookmarkBar,
              legacy: {id: BigInt(1)},
            }),
        createFolder(
            'other-uuid',
            [
              createItem('x-uuid', {
                title: 'X',
                url: 'https://x.example/',
                legacy: {id: BigInt(20)},
              }),
              createItem('y-uuid', {
                title: 'Y',
                url: 'https://y.example/',
                legacy: {id: BigInt(21)},
              }),
              createFolder(
                  'folder-uuid',
                  [
                    createFolder(
                        'subfolder-uuid', [],
                        {title: 'Subfolder', legacy: {id: BigInt(23)}}),
                  ],
                  {title: 'Folder', legacy: {id: BigInt(22)}}),
            ],
            {
              permanentFolderType: PermanentFolderType.kOther,
              legacy: {id: BigInt(2)},
            }),
        createFolder(
            'managed-uuid',
            [
              createItem('managed-child-uuid', {
                title: 'Managed',
                url: 'https://managed.example/',
                legacy: {id: BigInt(30)},
              }),
            ],
            {
              permanentFolderType: PermanentFolderType.kManaged,
              legacy: {id: BigInt(3)},
            }));
    store = new TestStore({nodes});
    store.replaceSingleton();

    proxy = new BookmarkManagerApiProxyAndroid();
  });

  teardown(async function() {
    // Ensure any document drag-cleanup listeners attached by `startDrag()` are
    // detached between tests.
    await proxy.drop('');
  });

  test('openInNewWindow maps regular and incognito dispositions', async () => {
    proxy.openInNewWindow(['1', '2'], false);
    assertDeepEquals(
        [
          ['1', '2'],
          WindowOpenDisposition.kNewWindow,
          OpenAllBookmarksContext.NONE,
        ],
        await browserProxy.whenCalled('openBookmarks'));

    browserProxy.resetResolver('openBookmarks');
    proxy.openInNewWindow(['3'], true);
    assertDeepEquals(
        [
          ['3'],
          WindowOpenDisposition.kOffTheRecord,
          OpenAllBookmarksContext.NONE,
        ],
        await browserProxy.whenCalled('openBookmarks'));
  });

  test('openInNewTab maps active, background, and split params', async () => {
    proxy.openInNewTab('1', {active: true});
    assertDeepEquals(
        [
          ['1'],
          WindowOpenDisposition.kNewForegroundTab,
          OpenAllBookmarksContext.NONE,
        ],
        await browserProxy.whenCalled('openBookmarks'));

    browserProxy.resetResolver('openBookmarks');
    proxy.openInNewTab('2', {active: false});
    assertDeepEquals(
        [
          ['2'],
          WindowOpenDisposition.kNewBackgroundTab,
          OpenAllBookmarksContext.NONE,
        ],
        await browserProxy.whenCalled('openBookmarks'));

    browserProxy.resetResolver('openBookmarks');
    proxy.openInNewTab('3');
    assertDeepEquals(
        [
          ['3'],
          WindowOpenDisposition.kNewBackgroundTab,
          OpenAllBookmarksContext.NONE,
        ],
        await browserProxy.whenCalled('openBookmarks'));

    browserProxy.reset();
    proxy.openInNewTab('4', {active: true, split: true});
    assertEquals(0, browserProxy.getCallCount('openBookmarks'));
  });

  test('openInNewTabGroup maps to IN_GROUP context', async () => {
    proxy.openInNewTabGroup(['1', '2']);
    assertDeepEquals(
        [
          ['1', '2'],
          WindowOpenDisposition.kNewBackgroundTab,
          OpenAllBookmarksContext.IN_GROUP,
        ],
        await browserProxy.whenCalled('openBookmarks'));
  });

  test('unsupported extension stubs return false', async () => {
    assertFalse(await proxy.canPaste('1'));
    assertFalse(await proxy.isActiveTabInSplit());
  });

  test('startDrag resolves legacy IDs and notifies onDragEnter', async () => {
    const received: chrome.bookmarkManagerPrivate.DragData[] = [];
    const listener = (data: chrome.bookmarkManagerPrivate.DragData) => {
      received.push(data);
    };
    proxy.onDragEnter.addListener(listener);

    // Duplicates (by legacy ID or store UUID), unknown IDs, and empty strings
    // are deduplicated / ignored. Temporarily include a node with `legacyId: 0`
    // so `''` genuinely exercises the empty-ID guard rather than matching
    // `Number('') === 0`.
    store.data.nodes['zero-legacy-uuid'] = {
      id: 'zero-legacy-uuid',
      parentId: 'bar-uuid',
      title: 'Zero',
      url: 'https://zero.example/',
      legacyId: 0,
    };
    try {
      proxy.startDrag(['10', '999', '', '10', 'a-uuid', '12'], 0, true, 10, 20);
    } finally {
      delete store.data.nodes['zero-legacy-uuid'];
    }
    assertEquals(1, received.length);
    assertTrue(received[0]!.sameProfile);
    assertDeepEquals(
        [
          {id: '10', parentId: '1', title: 'A', url: 'https://a.example/'},
          {id: '12', parentId: '1', title: 'C', url: 'https://c.example/'},
        ],
        received[0]!.elements);

    // Verify `DragInfo.setNativeDragData()` translates the legacy IDs back to
    // store UUIDs cleanly.
    const dragInfo = new DragInfo();
    dragInfo.setNativeDragData(received[0]!);
    assertTrue(dragInfo.isDraggingBookmark('a-uuid'));
    assertTrue(dragInfo.isDraggingBookmark('c-uuid'));
    assertTrue(dragInfo.isDraggingChildBookmark('bar-uuid'));
    assertFalse(dragInfo.isDraggingFolders());

    // Folder drag preserves undefined `url` and populates `DragInfo` folder
    // helpers cleanly.
    proxy.startDrag(['22'], 0, false, 0, 0);
    assertEquals(2, received.length);
    assertDeepEquals(
        [{id: '22', parentId: '2', title: 'Folder', url: undefined}],
        received[1]!.elements);
    dragInfo.setNativeDragData(received[1]!);
    assertTrue(dragInfo.isDraggingFolders());
    assertTrue(dragInfo.isDraggingFolderToDescendant(
        'subfolder-uuid', store.data.nodes));

    // Unresolved IDs do not fire `onDragEnter` and clear prior active drag so a
    // subsequent `drop()` is a no-op.
    proxy.startDrag(['999'], 0, false, 0, 0);
    assertEquals(2, received.length);
    await proxy.drop('1', 0);
    assertEquals(0, bookmarksApi.getCallCount('move'));

    // UUID-only nodes without `legacyId` fall back to store IDs cleanly.
    store.data.nodes['no-legacy-uuid'] = {
      id: 'no-legacy-uuid',
      parentId: 'bar-uuid',
      title: 'NoLegacy',
      url: 'https://nolegacy.example/',
    };
    proxy.startDrag(['no-legacy-uuid'], 0, false, 0, 0);
    assertEquals(3, received.length);
    assertEquals('no-legacy-uuid', received[2]!.elements![0]!.id);

    // `BookmarkEventForwarder` snapshots listeners during `forward()`, so a
    // listener removing itself does not skip subsequent listeners.
    let secondListenerCalled = false;
    const selfRemovingListener = () => {
      proxy.onDragEnter.removeListener(selfRemovingListener);
    };
    const secondListener = () => {
      secondListenerCalled = true;
    };
    proxy.onDragEnter.addListener(selfRemovingListener);
    proxy.onDragEnter.addListener(secondListener);
    proxy.startDrag(['10'], 0, false, 0, 0);
    assertTrue(secondListenerCalled);

    // Removed listeners are no longer notified.
    proxy.onDragEnter.removeListener(listener);
    proxy.onDragEnter.removeListener(secondListener);
    proxy.startDrag(['10'], 0, false, 0, 0);
    assertEquals(4, received.length);
  });

  test(
      'cancelled drags clear active state and notify onDragLeave', async () => {
        let dragLeaveCount = 0;
        const onLeave = () => {
          dragLeaveCount++;
        };
        proxy.onDragLeave.addListener(onLeave);

        // Mouse drag cancelled via `dragend` clears state and fires
        // `onDragLeave`.
        proxy.startDrag(['20'], 0, /*isFromTouch=*/ false, 0, 0);
        document.dispatchEvent(new DragEvent('dragend', {bubbles: true}));
        assertEquals(1, dragLeaveCount);
        await proxy.drop('1', 0);
        assertEquals(0, bookmarksApi.getCallCount('move'));

        // Mouse drag cancelled via `mouseup` (e.g. if `dragstart` was
        // prevented) also clears state and fires `onDragLeave`.
        proxy.startDrag(['20'], 0, /*isFromTouch=*/ false, 0, 0);
        document.dispatchEvent(new MouseEvent('mouseup', {bubbles: true}));
        assertEquals(2, dragLeaveCount);
        await proxy.drop('1', 0);
        assertEquals(0, bookmarksApi.getCallCount('move'));

        // Mouse drag cancelled via `window` `blur` clears state and fires
        // `onDragLeave`.
        proxy.startDrag(['20'], 0, /*isFromTouch=*/ false, 0, 0);
        window.dispatchEvent(new FocusEvent('blur'));
        assertEquals(3, dragLeaveCount);
        await proxy.drop('1', 0);
        assertEquals(0, bookmarksApi.getCallCount('move'));

        // Touch drag ignores stray native `dragend` and `window` `blur`, and
        // clears on `touchcancel`.
        proxy.startDrag(['20'], 0, /*isFromTouch=*/ true, 0, 0);
        document.dispatchEvent(new DragEvent('dragend', {bubbles: true}));
        window.dispatchEvent(new FocusEvent('blur'));
        assertEquals(3, dragLeaveCount);
        document.dispatchEvent(new TouchEvent('touchcancel', {bubbles: true}));
        assertEquals(4, dragLeaveCount);
        await proxy.drop('1', 0);
        assertEquals(0, bookmarksApi.getCallCount('move'));

        // Touch drag clears on `touchend` when no touches remain.
        proxy.startDrag(['20'], 0, /*isFromTouch=*/ true, 0, 0);
        document.dispatchEvent(
            new TouchEvent('touchend', {bubbles: true, touches: []}));
        assertEquals(5, dragLeaveCount);
        await proxy.drop('1', 0);
        assertEquals(0, bookmarksApi.getCallCount('move'));

        // Backgrounding (`visibilitychange` -> `hidden`) cancels an active drag
        // while `visible` does not.
        const origVisibilityDescriptor =
            Object.getOwnPropertyDescriptor(document, 'visibilityState');
        try {
          proxy.startDrag(['20'], 0, /*isFromTouch=*/ true, 0, 0);
          Object.defineProperty(
              document, 'visibilityState',
              {configurable: true, get: () => 'visible'});
          document.dispatchEvent(new Event('visibilitychange'));
          assertEquals(5, dragLeaveCount);

          Object.defineProperty(
              document, 'visibilityState',
              {configurable: true, get: () => 'hidden'});
          document.dispatchEvent(new Event('visibilitychange'));
          assertEquals(6, dragLeaveCount);
          await proxy.drop('1', 0);
          assertEquals(0, bookmarksApi.getCallCount('move'));
        } finally {
          if (origVisibilityDescriptor) {
            Object.defineProperty(
                document, 'visibilityState', origVisibilityDescriptor);
          } else {
            delete (
                document as unknown as
                Record<string, unknown>)['visibilityState'];
          }
        }

        // Because cleanup listeners are registered on `window`, a `document`
        // `touchend` drop handler registered *after* `startDrag()` still runs
        // first and completes the drop without firing `onDragLeave`.
        proxy.startDrag(['20'], 0, /*isFromTouch=*/ true, 0, 0);
        let dropPromise: Promise<void>|null = null;
        const lateDocDropListener = () => {
          dropPromise = proxy.drop('1', 0);
        };
        document.addEventListener('touchend', lateDocDropListener);
        try {
          document.dispatchEvent(
              new TouchEvent('touchend', {bubbles: true, touches: []}));
          assertTrue(!!dropPromise);
          await dropPromise;
          assertEquals(1, bookmarksApi.getCallCount('move'));
          assertEquals(6, dragLeaveCount);
        } finally {
          document.removeEventListener('touchend', lateDocDropListener);
        }

        // Completing `drop()` detaches listeners so subsequent `dragend` does
        // not fire `onDragLeave`.
        bookmarksApi.reset();
        proxy.startDrag(['20'], 0, /*isFromTouch=*/ false, 0, 0);
        await proxy.drop('1', 0);
        assertEquals(1, bookmarksApi.getCallCount('move'));
        document.dispatchEvent(new DragEvent('dragend', {bubbles: true}));
        assertEquals(6, dragLeaveCount);

        proxy.onDragLeave.removeListener(onLeave);
      });

  test('drop moves single and multiple items across parents', async () => {
    // Single item with explicit index.
    proxy.startDrag(['20'], 0, true, 0, 0);
    await proxy.drop('1', 2);
    assertDeepEquals([['x-uuid', 'bar-uuid', 2]], bookmarksApi.getArgs('move'));

    // Single item with undefined index appends (`null`).
    bookmarksApi.reset();
    proxy.startDrag(['21'], 0, true, 0, 0);
    await proxy.drop('1');
    assertDeepEquals(
        [['y-uuid', 'bar-uuid', null]], bookmarksApi.getArgs('move'));

    // Multi-item drop with undefined index appends every item (`null`),
    // pinning `if (targetIndex === null) { continue; }`.
    bookmarksApi.reset();
    proxy.startDrag(['20', '21'], 0, true, 0, 0);
    await proxy.drop('1');
    assertDeepEquals(
        [
          ['x-uuid', 'bar-uuid', null],
          ['y-uuid', 'bar-uuid', null],
        ],
        bookmarksApi.getArgs('move'));

    // Multi-item cross-parent drop advances index for each item.
    bookmarksApi.reset();
    proxy.startDrag(['20', '21'], 0, true, 0, 0);
    await proxy.drop('1', 1);
    assertDeepEquals(
        [
          ['x-uuid', 'bar-uuid', 1],
          ['y-uuid', 'bar-uuid', 2],
        ],
        bookmarksApi.getArgs('move'));

    // Mixed-parent drop where cross-parent insertion shifts item 2 (`c-uuid`)
    // across `targetIndex` before item 3 (`d-uuid`), directly exercising the
    // cross-parent `simulatedChildren.splice()` mutation.
    bookmarksApi.reset();
    proxy.startDrag(['20', '12', '13'], 0, false, 0, 0);
    await proxy.drop('1', 2);
    // Initial bar: [A(0), B(1), C(2), D(3), E(4)].
    // 1. Move X from other -> index 2: [A(0), B(1), X(2), C(3), D(4), E(5)],
    //    targetIndex becomes 3.
    // 2. Move C (oldIndex=3 === targetIndex=3): no-op, targetIndex becomes 4.
    // 3. Move D -> targetIndex=4.
    assertDeepEquals(
        [
          ['x-uuid', 'bar-uuid', 2],
          ['c-uuid', 'bar-uuid', 3],
          ['d-uuid', 'bar-uuid', 4],
        ],
        bookmarksApi.getArgs('move'));
  });

  test('drop adjusts indices for same-parent multi-item moves', async () => {
    // Moving downward: A (index 0) and C (index 2) before E (index 4).
    // Moving A to 4 places A at 3 (shifting C to 1), so C also targets 4.
    proxy.startDrag(['10', '12'], 0, false, 0, 0);
    await proxy.drop('1', 4);
    assertDeepEquals(
        [
          ['a-uuid', 'bar-uuid', 4],
          ['c-uuid', 'bar-uuid', 4],
        ],
        bookmarksApi.getArgs('move'));

    // Moving upward: C (index 2) and E (index 4) before B (index 1).
    // Moving C to 1 places C at 1, so E targets 2.
    bookmarksApi.reset();
    proxy.startDrag(['12', '14'], 0, false, 0, 0);
    await proxy.drop('1', 1);
    assertDeepEquals(
        [
          ['c-uuid', 'bar-uuid', 1],
          ['e-uuid', 'bar-uuid', 2],
        ],
        bookmarksApi.getArgs('move'));

    // Straddling target: A (index 0) and D (index 3) before C (index 2).
    // Moving A to 2 places A at 1, so D still targets 2.
    bookmarksApi.reset();
    proxy.startDrag(['10', '13'], 0, false, 0, 0);
    await proxy.drop('1', 2);
    assertDeepEquals(
        [
          ['a-uuid', 'bar-uuid', 2],
          ['d-uuid', 'bar-uuid', 2],
        ],
        bookmarksApi.getArgs('move'));

    // No-op boundary (`targetIndex === oldIndex + 1`): A (index 0) and D
    // (index 3) at index 1. A stays at 0, so next target stays 1.
    bookmarksApi.reset();
    proxy.startDrag(['10', '13'], 0, false, 0, 0);
    await proxy.drop('1', 1);
    assertDeepEquals(
        [
          ['a-uuid', 'bar-uuid', 1],
          ['d-uuid', 'bar-uuid', 1],
        ],
        bookmarksApi.getArgs('move'));

    // No-op boundary (`targetIndex === oldIndex`): B (index 1) and D (index 3)
    // at index 1. B stays at 1, so next target advances to 2.
    bookmarksApi.reset();
    proxy.startDrag(['11', '13'], 0, false, 0, 0);
    await proxy.drop('1', 1);
    assertDeepEquals(
        [
          ['b-uuid', 'bar-uuid', 1],
          ['d-uuid', 'bar-uuid', 2],
        ],
        bookmarksApi.getArgs('move'));

    // 3-item upward same-parent move where item 1 (`c-uuid`) shifts item 2
    // (`a-uuid`) from index 0 to index 1, exercising the re-insert splice in
    // `simulatedChildren`.
    bookmarksApi.reset();
    proxy.startDrag(['12', '10', '14'], 0, false, 0, 0);
    await proxy.drop('1', 0);
    assertDeepEquals(
        [
          ['c-uuid', 'bar-uuid', 0],
          ['a-uuid', 'bar-uuid', 1],
          ['e-uuid', 'bar-uuid', 2],
        ],
        bookmarksApi.getArgs('move'));

    // 3-item downward same-parent move where item 1 (`a-uuid`) shifts item 2
    // (`b-uuid`) from index 1 to index 0, exercising the removal splice in
    // `simulatedChildren`.
    bookmarksApi.reset();
    proxy.startDrag(['10', '11', '14'], 0, false, 0, 0);
    await proxy.drop('1', 2);
    assertDeepEquals(
        [
          ['a-uuid', 'bar-uuid', 2],
          ['b-uuid', 'bar-uuid', 2],
          ['e-uuid', 'bar-uuid', 2],
        ],
        bookmarksApi.getArgs('move'));
  });

  test('drop guards invalid targets and clears dragged state', async () => {
    // No active drag is a no-op.
    await proxy.drop('1', 0);
    assertEquals(0, bookmarksApi.getCallCount('move'));

    // Unknown parent clears active drag without calling `move()`.
    proxy.startDrag(['10'], 0, false, 0, 0);
    await proxy.drop('999', 0);
    assertEquals(0, bookmarksApi.getCallCount('move'));
    await proxy.drop('1', 0);
    assertEquals(0, bookmarksApi.getCallCount('move'));

    // Non-folder parent (URL node) is rejected without calling `move()`.
    proxy.startDrag(['20'], 0, false, 0, 0);
    await proxy.drop('10', 0);
    assertEquals(0, bookmarksApi.getCallCount('move'));

    // Dropping a folder onto itself or a descendant is rejected.
    proxy.startDrag(['22'], 0, false, 0, 0);
    await proxy.drop('22', 0);
    assertEquals(0, bookmarksApi.getCallCount('move'));
    proxy.startDrag(['22'], 0, false, 0, 0);
    await proxy.drop('23', 0);
    assertEquals(0, bookmarksApi.getCallCount('move'));

    // Dropping onto root, synthetic heading, or managed folder is rejected.
    proxy.startDrag(['20'], 0, false, 0, 0);
    await proxy.drop(ROOT_NODE_ID, 0);
    assertEquals(0, bookmarksApi.getCallCount('move'));

    store.data.nodes[ACCOUNT_HEADING_NODE_ID] = {
      id: ACCOUNT_HEADING_NODE_ID,
      parentId: ROOT_NODE_ID,
      title: 'Account',
      children: [],
    };
    proxy.startDrag(['20'], 0, false, 0, 0);
    await proxy.drop(ACCOUNT_HEADING_NODE_ID, 0);
    assertEquals(0, bookmarksApi.getCallCount('move'));

    proxy.startDrag(['20'], 0, false, 0, 0);
    await proxy.drop('3', 0);
    assertEquals(0, bookmarksApi.getCallCount('move'));

    // Dropping when editing is disabled by policy is rejected.
    store.data.prefs.canEdit = false;
    proxy.startDrag(['20'], 0, false, 0, 0);
    await proxy.drop('1', 0);
    assertEquals(0, bookmarksApi.getCallCount('move'));
    store.data.prefs.canEdit = true;

    // Existing uneditable nodes (permanent folder and managed-folder child)
    // are filtered out by `canEditNode()` while editable nodes still move.
    proxy.startDrag(['2', '30', '20'], 0, false, 0, 0);
    await proxy.drop('1', 0);
    assertDeepEquals([['x-uuid', 'bar-uuid', 0]], bookmarksApi.getArgs('move'));
    bookmarksApi.reset();

    // Concurrently deleted dragged node is skipped without aborting other
    // valid nodes in the same drop.
    proxy.startDrag(['20', '21'], 0, false, 0, 0);
    delete store.data.nodes['x-uuid'];
    await proxy.drop('1', 0);
    assertDeepEquals([['y-uuid', 'bar-uuid', 0]], bookmarksApi.getArgs('move'));
    bookmarksApi.reset();

    // Rejected `move()` still clears active drag so later drops do not replay.
    bookmarksApi.move = () => Promise.reject(new Error('move failed'));
    proxy.startDrag(['21'], 0, false, 0, 0);
    let rejected = false;
    try {
      await proxy.drop('1', 0);
    } catch {
      rejected = true;
    }
    assertTrue(rejected);

    const freshBookmarksApi = new TestBookmarksApiProxy();
    BookmarksApiProxyImpl.setInstance(freshBookmarksApi);
    await proxy.drop('1', 0);
    assertEquals(0, freshBookmarksApi.getCallCount('move'));
  });
});
