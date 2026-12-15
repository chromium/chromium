// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {BookmarkElement, BookmarksAppElement, BookmarksFolderNodeElement, BookmarksItemElement, BookmarksListElement} from 'chrome://bookmarks/bookmarks.js';
import {BookmarkManagerApiProxyAndroid, BookmarkManagerApiProxyImpl, BookmarksApiProxyImpl, BrowserProxyImpl, DndManager, DragInfo, overrideFolderOpenerTimeoutDelay, PermanentFolderType, setDebouncerForTesting} from 'chrome://bookmarks/bookmarks.js';
import {assertDeepEquals, assertEquals, assertFalse, assertNotReached, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {middleOfNode, topLeftOfNode} from 'chrome://webui-test/mouse_mock_interactions.js';
import {eventToPromise, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestBookmarkManagerApiProxy} from './test_bookmark_manager_api_proxy.js';
import {TestBookmarksApiProxy} from './test_bookmarks_api_proxy.js';
import {TestBookmarksBrowserProxy} from './test_browser_proxy.js';
import {TestStore} from './test_store.js';
import {TestTimerProxy} from './test_timer_proxy.js';
import {createFolder, createItem, findFolderNode, getAllFoldersOpenState, normalizeIterable, replaceBody, testTree} from './test_util.js';

suite('drag and drop', function() {
  let app: BookmarksAppElement;
  let list: BookmarksListElement;
  let store: TestStore;
  let dndManager: DndManager;
  let bookmarkManagerApi: TestBookmarkManagerApiProxy;
  let timerProxy: TestTimerProxy;

  enum DragStyle {
    NONE = 0,
    ON = 1,
    ABOVE = 2,
    BELOW = 3,
  }

  function getFolderNode(id: string) {
    const topLevelNodes =
        app.shadowRoot.querySelectorAll<BookmarksFolderNodeElement>(
            'bookmarks-folder-node');
    for (const node of topLevelNodes) {
      const found = findFolderNode(node, id);
      if (found) {
        return found;
      }
    }
    assertNotReached();
  }

  function getListItem(id: string) {
    const items = list.shadowRoot.querySelectorAll('bookmarks-item');
    for (let i = 0; i < items.length; i++) {
      if (items[i]!.itemId === id) {
        return items[i] as BookmarksItemElement;
      }
    }
    assertNotReached();
  }

  function dispatchDragEvent(
      type: string, node: HTMLElement, xy?: {x: number, y: number},
      dataTransfer?: DataTransfer): DragEvent {
    xy = xy || middleOfNode(node);
    const props: DragEventInit = {
      bubbles: true,
      cancelable: true,
      composed: true,
      clientX: xy.x,
      clientY: xy.y,
      // Make this a primary input.
      buttons: 1,
      ...(dataTransfer ? {dataTransfer} : {}),
    };
    const e = new DragEvent(type, props);
    node.dispatchEvent(e);
    return e;
  }

  function bottomRightOfNode(target: HTMLElement) {
    const rect = target.getBoundingClientRect();
    return {y: rect.top + rect.height, x: rect.left + rect.width};
  }

  function assertDragStyle(bookmarkElement: BookmarkElement, style: DragStyle) {
    const dragStyles: {[key: string]: string} = {};
    dragStyles[DragStyle.ON] = 'drag-on';
    dragStyles[DragStyle.ABOVE] = 'drag-above';
    dragStyles[DragStyle.BELOW] = 'drag-below';

    const classList = bookmarkElement.getDropTarget()!.classList;
    Object.entries(dragStyles).forEach(([dragStyle, value]) => {
      assertEquals(
          dragStyle === style.toString(), classList.contains(value),
          value + (dragStyle === style.toString() ? ' missing' : ' found') +
              ' in classList ' + classList);
    });
  }

  function createDragData(ids: string[], sameProfile: boolean = true) {
    return {
      elements: ids.map(
          id => store.data.nodes[id] as chrome.bookmarks.BookmarkTreeNode),
      sameProfile: sameProfile,
    };
  }

  async function simulateDragStart(dragElement: HTMLElement) {
    dispatchDragEvent('dragstart', dragElement);
    const idList = await bookmarkManagerApi.whenCalled('startDrag');
    bookmarkManagerApi.resetResolver('startDrag');
    dndManager.getDragInfoForTesting()!.setNativeDragData(
        createDragData(idList));
    move(dragElement, topLeftOfNode(dragElement));
  }

  function move(target: HTMLElement, dest?: {x: number, y: number}) {
    dispatchDragEvent('dragover', target, dest || middleOfNode(target));
  }

  function getDragIds() {
    return dndManager.getDragInfoForTesting()!.dragData!.elements.map(
        (x) => x.id);
  }

  setup(function() {
    const nodes = testTree(
        createFolder(
            '1',
            [
              createFolder(
                  '11',
                  [
                    createFolder(
                        '111',
                        [
                          createItem('1111'),
                        ]),
                    createFolder('112', []),
                  ]),
              createItem('12'),
              createItem('13'),
              createFolder('14', []),
              createFolder('15', []),
            ],
            {permanentFolderType: PermanentFolderType.kBookmarkBar}),
        createFolder(
            '2', [], {permanentFolderType: PermanentFolderType.kOther}));
    store = new TestStore({
      nodes: nodes,
      folderOpenState: getAllFoldersOpenState(nodes),
      selectedFolder: '1',
    });
    store.replaceSingleton();

    bookmarkManagerApi = new TestBookmarkManagerApiProxy();
    BookmarkManagerApiProxyImpl.setInstance(bookmarkManagerApi);

    const testBrowserProxy = new TestBookmarksBrowserProxy();
    BrowserProxyImpl.setInstance(testBrowserProxy);
    app = document.createElement('bookmarks-app');
    replaceBody(app);
    list =
        app.shadowRoot.querySelector<BookmarksListElement>('bookmarks-list')!;
    dndManager = app.getDndManagerForTesting() as DndManager;
    timerProxy = new TestTimerProxy();
    dndManager!.setTimerProxyForTesting(timerProxy);

    // Wait for the API listener to call the browser proxy, since this
    // indicates initialization is done.
    return Promise
        .all([
          testBrowserProxy.whenCalled('getIncognitoAvailability'),
          eventToPromise('viewport-filled', list.$.list),
        ])
        .then(() => {
          return microtasksFinished();
        })
        .then(() => {
          // Wait two animation frames so the rendering lifecycle unlocks
          // cr-lazy-list's content-visibility: auto chunk before
          // document.elementFromPoint() hit-testing runs (see
          // history_list_test.ts).
          return new Promise<void>(
              resolve => requestAnimationFrame(
                  () => requestAnimationFrame(() => resolve())));
        });
  });

  test('dragInfo isDraggingFolderToDescendant', function() {
    const dragInfo = new DragInfo();
    const nodes = store.data.nodes;
    dragInfo.setNativeDragData(createDragData(['11']));
    assertTrue(dragInfo.isDraggingFolderToDescendant('111', nodes));
    assertFalse(dragInfo.isDraggingFolderToDescendant('1', nodes));
    assertFalse(dragInfo.isDraggingFolderToDescendant('2', nodes));

    dragInfo.setNativeDragData(createDragData(['1']));
    assertTrue(dragInfo.isDraggingFolderToDescendant('14', nodes));
    assertTrue(dragInfo.isDraggingFolderToDescendant('111', nodes));
    assertFalse(dragInfo.isDraggingFolderToDescendant('2', nodes));
  });

  test('dragInfo translates legacy ids in native drag data', function() {
    // The bookmarkManagerPrivate API identifies nodes by their legacy id,
    // which differs from the id used by the page.
    const nodes = testTree(createFolder(
        '1',
        [
          createFolder(
              'folder-uuid-11',
              [
                createFolder(
                    'folder-uuid-111', [], {legacy: {id: BigInt(111)}}),
              ],
              {legacy: {id: BigInt(11)}}),
          createItem('item-uuid-12', {legacy: {id: BigInt(12)}}),
        ],
        {permanentFolderType: PermanentFolderType.kBookmarkBar}));
    new TestStore({nodes: nodes}).replaceSingleton();

    function createNativeDragData(
        elements: Array<{id: string, parentId: string, url?: string}>,
        sameProfile: boolean = true) {
      return {
        elements: elements.map(
            e => ({...e, title: ''}) as chrome.bookmarks.BookmarkTreeNode),
        sameProfile: sameProfile,
      };
    }

    const dragInfo = new DragInfo();
    dragInfo.setNativeDragData(
        createNativeDragData([{id: '11', parentId: '1'}]));
    assertTrue(dragInfo.isDraggingBookmark('folder-uuid-11'));
    assertTrue(dragInfo.isDraggingChildBookmark('1'));
    assertTrue(dragInfo.isDraggingFolderToDescendant('folder-uuid-111', nodes));
    assertFalse(dragInfo.isDraggingFolderToDescendant('item-uuid-12', nodes));

    dragInfo.setNativeDragData(createNativeDragData(
        [{id: '12', parentId: '1', url: 'http://www.google.com/'}]));
    assertTrue(dragInfo.isDraggingBookmark('item-uuid-12'));
    assertFalse(dragInfo.isDraggingFolders());

    // Nodes from another profile are not translated.
    dragInfo.setNativeDragData(
        createNativeDragData([{id: '11', parentId: '1'}], false));
    assertDeepEquals(['11'], dragInfo.dragData!.elements.map(x => x.id));
  });

  test('drag in list', async function() {
    const dragElement = getListItem('13');
    let dragTarget = getListItem('12');

    await simulateDragStart(dragElement);

    assertDeepEquals(['13'], getDragIds());

    // Bookmark items cannot be dragged onto other items.
    move(dragTarget, topLeftOfNode(dragTarget));
    assertDragStyle(dragTarget, DragStyle.ABOVE);

    move(document.body);
    assertDragStyle(dragTarget, DragStyle.NONE);

    // Bookmark items can be dragged onto folders.
    dragTarget = getListItem('11');
    move(dragTarget, topLeftOfNode(dragTarget));
    assertDragStyle(dragTarget, DragStyle.ABOVE);

    move(dragTarget, middleOfNode(dragTarget));
    assertDragStyle(dragTarget, DragStyle.ON);

    move(dragTarget, bottomRightOfNode(dragTarget));
    assertDragStyle(dragTarget, DragStyle.BELOW);

    // There are no valid drop locations for dragging an item onto itself.
    move(dragElement);

    assertDragStyle(dragTarget, DragStyle.NONE);
    assertDragStyle(dragElement, DragStyle.NONE);
  });

  test('reorder folder nodes', async function() {
    const dragElement = getFolderNode('112');
    const dragTarget = getFolderNode('111');

    await simulateDragStart(dragElement);

    move(dragTarget, topLeftOfNode(dragTarget));
    assertDragStyle(dragTarget, DragStyle.ABOVE);

    move(dragTarget, bottomRightOfNode(dragTarget));
    assertDragStyle(dragTarget, DragStyle.ON);
  });

  test('drag an item into a sidebar folder', async function() {
    const dragElement = getListItem('13');
    let dragTarget = getFolderNode('2');
    await simulateDragStart(dragElement);

    // Items can only be dragged onto sidebar folders, not above or below.
    move(dragTarget, topLeftOfNode(dragTarget));
    assertDragStyle(dragTarget, DragStyle.ON);

    move(dragTarget, middleOfNode(dragTarget));
    assertDragStyle(dragTarget, DragStyle.ON);

    move(dragTarget, bottomRightOfNode(dragTarget));
    assertDragStyle(dragTarget, DragStyle.ON);

    // Items cannot be dragged onto their parent folders.
    dragTarget = getFolderNode('1');
    move(dragTarget);
    assertDragStyle(dragTarget, DragStyle.NONE);
  });

  test('drag a folder into a descendant', async function() {
    const dragElement = getFolderNode('11');
    const dragTarget = getFolderNode('112');

    // Folders cannot be dragged into their descendants.
    await simulateDragStart(dragElement);

    move(dragTarget);

    assertDragStyle(dragTarget, DragStyle.NONE);
  });

  test('drag item into sidebar folder with descendants', async function() {
    const dragElement = getFolderNode('15');
    const dragTarget = getFolderNode('11');

    await simulateDragStart(dragElement);

    // Drags below an open folder are not allowed.
    move(dragTarget, middleOfNode(dragTarget));
    assertDragStyle(dragTarget, DragStyle.ON);

    move(dragTarget, bottomRightOfNode(dragTarget));
    assertDragStyle(dragTarget, DragStyle.ON);

    move(dragTarget, topLeftOfNode(dragTarget));
    assertDragStyle(dragTarget, DragStyle.ABOVE);

    dispatchDragEvent('dragend', dragElement);
    assertDragStyle(dragTarget, DragStyle.NONE);

    store.data.folderOpenState.set('11', false);
    store.notifyObservers();

    await simulateDragStart(dragElement);

    // Drags below a closed folder are allowed.
    move(dragTarget, bottomRightOfNode(dragTarget));
    assertDragStyle(dragTarget, DragStyle.BELOW);
  });

  test('drag multiple list items', async function() {
    // Dragging multiple items.
    store.data.selection.items = new Set(['13', '15']);
    let dragElement = getListItem('13');
    await simulateDragStart(dragElement);
    assertDeepEquals(['13', '15'], getDragIds());

    // The dragged items should not be allowed to be dragged around any selected
    // item.
    let dragTarget = getListItem('13');
    move(dragTarget);
    assertDragStyle(dragTarget, DragStyle.NONE);

    dragTarget = getListItem('14');
    move(dragTarget);
    assertDragStyle(dragTarget, DragStyle.ON);

    dragTarget = getListItem('15');
    move(dragTarget);
    assertDragStyle(dragTarget, DragStyle.NONE);

    dispatchDragEvent('dragend', dragElement);

    // Dragging an unselected item should only drag the unselected item.
    dragElement = getListItem('14');
    await simulateDragStart(dragElement);
    assertDeepEquals(['14'], getDragIds());
    dispatchDragEvent('dragend', dragElement);

    // Dragging a folder node should only drag the node.
    dragElement = getListItem('11');
    await simulateDragStart(dragElement);
    assertDeepEquals(['11'], getDragIds());
  });

  test('drag multiple list items preserve displaying order', async function() {
    // Dragging multiple items with different selection order.
    store.data.selection.items = new Set(['15', '13']);
    const dragElement = getListItem('13');
    await simulateDragStart(dragElement);
    assertDeepEquals(['13', '15'], getDragIds());
  });

  test('bookmarks from different profiles', function() {
    bookmarkManagerApi.onDragEnter.callListeners(createDragData(['11'], false));

    // All positions should be allowed even with the same bookmark id if the
    // drag element is from a different profile.
    let dragTarget: BookmarkElement = getListItem('11');
    move(dragTarget, topLeftOfNode(dragTarget));
    assertDragStyle(dragTarget, DragStyle.ABOVE);

    move(dragTarget, middleOfNode(dragTarget));
    assertDragStyle(dragTarget, DragStyle.ON);

    move(dragTarget, bottomRightOfNode(dragTarget));
    assertDragStyle(dragTarget, DragStyle.BELOW);

    // Folders from other profiles should be able to be dragged into
    // descendants in this profile.
    dragTarget = getFolderNode('112');
    move(dragTarget, topLeftOfNode(dragTarget));
    assertDragStyle(dragTarget, DragStyle.ABOVE);

    move(dragTarget, middleOfNode(dragTarget));
    assertDragStyle(dragTarget, DragStyle.ON);

    move(dragTarget, bottomRightOfNode(dragTarget));
    assertDragStyle(dragTarget, DragStyle.BELOW);
  });

  test('drag from sidebar to list', async function() {
    let dragElement: BookmarkElement = getFolderNode('112');
    let dragTarget = getListItem('13');

    // Drag a folder onto the list.
    await simulateDragStart(dragElement);
    assertDeepEquals(['112'], getDragIds());

    move(dragTarget, topLeftOfNode(dragTarget));
    assertDragStyle(dragTarget, DragStyle.ABOVE);

    dispatchDragEvent('dragend', dragTarget);

    // Folders should not be able to dragged onto themselves in the list.
    bookmarkManagerApi.onDragEnter.callListeners(createDragData(['11']));
    dragElement = getListItem('11');
    move(dragElement);
    assertDragStyle(dragElement, DragStyle.NONE);

    // Ancestors should not be able to be dragged onto descendant
    // displayed lists.
    store.data.selectedFolder = '111';
    store.notifyObservers();
    await eventToPromise('viewport-filled', list.$.list);

    bookmarkManagerApi.onDragEnter.callListeners(createDragData(['11']));
    dragTarget = getListItem('1111');
    move(dragTarget);
    assertDragStyle(dragTarget, DragStyle.NONE);
  });

  test('drags with search', function() {
    store.data.search.term = 'Asgore';
    store.data.search.results = ['11', '13', '2'];
    store.data.selectedFolder = '';
    store.notifyObservers();

    // Search results should not be able to be dragged onto, but can be dragged
    // from.
    bookmarkManagerApi.onDragEnter.callListeners(createDragData(['2']));
    let dragTarget: BookmarkElement = getListItem('13');
    move(dragTarget);
    assertDragStyle(dragTarget, DragStyle.NONE);

    // Drags onto folders should work as per usual.
    dragTarget = getFolderNode('112');
    move(dragTarget, topLeftOfNode(dragTarget));
    assertDragStyle(dragTarget, DragStyle.ABOVE);

    move(dragTarget, middleOfNode(dragTarget));
    assertDragStyle(dragTarget, DragStyle.ON);

    move(dragTarget, bottomRightOfNode(dragTarget));
    assertDragStyle(dragTarget, DragStyle.BELOW);
  });

  // This is a regression test for https://crbug.com/41465126.
  test(
      'drag bookmark that is not in selected folder but in search result',
      async function() {
        store.data.search.term = 'Asgore';
        store.data.search.results = ['11', '13', '2'];
        store.data.selectedFolder = '';
        store.notifyObservers();

        await simulateDragStart(getListItem('13'));

        assertDeepEquals(['13'], getDragIds());
      });

  test('simple native drop end to end', async function() {
    const dragElement = getListItem('13');
    const dragTarget = getListItem('12');

    await simulateDragStart(dragElement);
    assertDeepEquals(['13'], getDragIds());

    dispatchDragEvent('dragover', dragTarget, topLeftOfNode(dragTarget));
    assertDragStyle(dragTarget, DragStyle.ABOVE);

    setDebouncerForTesting();
    dispatchDragEvent('drop', dragTarget);

    const [dropParentId, dropIndex] =
        await bookmarkManagerApi.whenCalled('drop');

    assertEquals('1', dropParentId);
    assertEquals(1, dropIndex);

    dispatchDragEvent('dragend', dragTarget);
    assertDragStyle(dragTarget, DragStyle.NONE);
  });

  test('auto expander', async function() {
    overrideFolderOpenerTimeoutDelay(0);
    store.setReducersEnabled(true);

    store.data.folderOpenState.set('11', false);
    store.data.folderOpenState.set('14', false);
    store.data.folderOpenState.set('15', false);
    store.notifyObservers();
    await microtasksFinished();

    const dragElement = getFolderNode('15');
    await simulateDragStart(dragElement);

    // Dragging onto folders without children doesn't open the folder.
    let dragTarget = getFolderNode('14');
    move(dragTarget);
    await microtasksFinished();
    assertFalse(dragTarget.isOpen);

    // Dragging onto itself doesn't open the folder.
    move(dragElement);
    await microtasksFinished();
    assertFalse(dragElement.isOpen);

    // Dragging onto an open folder doesn't affect the folder.
    dragTarget = getFolderNode('1');
    assertTrue(dragTarget.isOpen);
    move(dragTarget);
    await microtasksFinished();
    assertTrue(dragTarget.isOpen);

    dragTarget = getFolderNode('11');

    // Dragging off of a closed folder doesn't open it.
    move(dragTarget);
    move(list);
    await microtasksFinished();
    assertFalse(dragTarget.isOpen);

    // Dragging onto a folder with DragStyle.BELOW doesn't open it.
    move(dragTarget, bottomRightOfNode(dragTarget));
    assertDragStyle(dragTarget, DragStyle.BELOW);
    await microtasksFinished();
    assertFalse(dragTarget.isOpen);

    // Dragging onto a folder with DragStyle.ABOVE doesn't open it.
    move(dragTarget, topLeftOfNode(dragTarget));
    assertDragStyle(dragTarget, DragStyle.ABOVE);
    await microtasksFinished();
    assertFalse(dragTarget.isOpen);

    // Dragging onto a closed folder with children opens it.
    move(dragTarget);
    assertDragStyle(dragTarget, DragStyle.ON);
    await microtasksFinished();
    assertTrue(dragTarget.isOpen);
  });

  test('drag item selects/deselects items', async function() {
    store.setReducersEnabled(true);

    store.data.selection.items = new Set(['13', '15']);
    store.notifyObservers();

    // Dragging an item not in the selection selects the dragged item and
    // deselects the previous selection.
    let dragElement: BookmarkElement = getListItem('14');
    await simulateDragStart(dragElement);
    assertDeepEquals(['14'], normalizeIterable(store.data.selection.items));
    dispatchDragEvent('dragend', dragElement);

    // Dragging a folder node deselects any selected items in the bookmark list.
    dragElement = getFolderNode('15');
    await simulateDragStart(dragElement);
    assertDeepEquals([], normalizeIterable(store.data.selection.items));
    dispatchDragEvent('dragend', dragElement);
  });

  test('cannot drag items when editing is disabled', function() {
    store.data.prefs.canEdit = false;
    store.notifyObservers();

    const dragElement = getFolderNode('11');

    dispatchDragEvent('dragstart', dragElement);
    assertFalse(dndManager.getDragInfoForTesting()!.isDragValid());
  });

  test('cannot start dragging unmodifiable items', function() {
    store.data.nodes['2']!.permanentFolderType = PermanentFolderType.kManaged;
    store.notifyObservers();

    let dragElement = getFolderNode('1');
    dispatchDragEvent('dragstart', dragElement);
    assertFalse(dndManager.getDragInfoForTesting()!.isDragValid());

    dragElement = getFolderNode('2');
    dispatchDragEvent('dragstart', dragElement);
    assertFalse(dndManager.getDragInfoForTesting()!.isDragValid());
  });

  test('cannot drag onto managed folders', async function() {
    store.data.nodes['2']!.permanentFolderType = PermanentFolderType.kManaged;
    store.notifyObservers();

    const dragElement = getListItem('12');
    await simulateDragStart(dragElement);

    // Can't drag onto the unmodifiable node.
    const dragTarget = getFolderNode('2');
    move(dragTarget);
    assertDragStyle(dragTarget, DragStyle.NONE);
  });

  test(
      'ignores drop if parent became unmodifiable after dragover',
      async function() {
        const dragElement = getListItem('13');
        const dragTarget = getListItem('14');

        await simulateDragStart(dragElement);
        move(dragTarget);
        assertDragStyle(dragTarget, DragStyle.ON);

        // The drop destination is validated on dragover only.
        store.data.prefs.canEdit = false;
        store.notifyObservers();

        dispatchDragEvent('drop', dragTarget);
        await microtasksFinished();
        assertEquals(0, bookmarkManagerApi.getCallCount('drop'));
      });

  function dispatchTouchEvent(
      type: string, target: HTMLElement, points: Array<{x: number, y: number}>,
      changedPoints?: Array<{x: number, y: number}>,
      cancelable: boolean = true): TouchEvent {
    const makeTouches = (coords: Array<{x: number, y: number}>) =>
        coords.map((pt, i) => new Touch({
                     identifier: i + 1,
                     target: target,
                     clientX: pt.x,
                     clientY: pt.y,
                     pageX: pt.x,
                     pageY: pt.y,
                   }));
    const touches = makeTouches(points);
    const changedTouches = makeTouches(changedPoints || points);
    const event = new TouchEvent(type, {
      bubbles: true,
      cancelable: cancelable,
      composed: true,
      touches: touches,
      targetTouches: touches,
      changedTouches: changedTouches,
    });
    target.dispatchEvent(event);
    return event;
  }

  test('synthetic touch drag end to end', async function() {
    dndManager.setTouchDragEnabledForTesting(true);
    timerProxy.immediatelyResolveTimeouts = false;

    const dragElement = getListItem('13');
    const dragTarget = getListItem('12');
    const startPt = middleOfNode(dragElement);
    const targetRect = dragTarget.getBoundingClientRect();
    const aboveTargetPt = {x: targetRect.left + 5, y: targetRect.top + 2};

    dispatchTouchEvent('touchstart', dragElement, [startPt]);
    assertEquals(0, bookmarkManagerApi.getCallCount('startDrag'));
    assertTrue(timerProxy.hasTimeout(0));

    // Firing the long-press timer initiates drag, dims the dragged element,
    // and positions the touch pill using Desktop's (86, 36) anchor offset.
    timerProxy.runTimeoutFn(0);
    const idList = await bookmarkManagerApi.whenCalled('startDrag');
    assertDeepEquals(['13'], idList);
    assertEquals('0.5', dragElement.style.opacity);
    const pill = document.body.querySelector<HTMLElement>(
        '.bookmark-drag-pill-wrapper.touch');
    assertTrue(!!pill);
    assertEquals(null, pill.querySelector('.bookmark-drag-pill-count'));
    assertEquals(
        `translate3d(${Math.floor(startPt.x) - 86}px, ` +
            `${Math.floor(startPt.y) - 36}px, 0px)`,
        pill.style.transform);

    dndManager.getDragInfoForTesting()!.setNativeDragData(
        createDragData(idList));
    timerProxy.immediatelyResolveTimeouts = true;

    // Native `dragend` is ignored while synthetic touch drag is active.
    dispatchDragEvent('dragend', dragElement);
    assertTrue(dndManager.getDragInfoForTesting()!.isDragValid());

    // `touchmove` suppresses scrolling, moves the pill, and hit-tests across
    // shadow DOM.
    const moveEvent = dispatchTouchEvent('touchmove', document.body, [
      aboveTargetPt,
    ]);
    assertTrue(moveEvent.defaultPrevented);
    assertEquals(
        `translate3d(${aboveTargetPt.x - 86}px, ${aboveTargetPt.y - 36}px, ` +
            '0px)',
        pill.style.transform);
    assertDragStyle(dragTarget, DragStyle.ABOVE);

    // `touchend` suppresses click, dispatches `drop`, removes the pill, and
    // restores opacity.
    setDebouncerForTesting();
    const endEvent =
        dispatchTouchEvent('touchend', document.body, [], [aboveTargetPt]);
    assertTrue(endEvent.defaultPrevented);

    const [dropParentId, dropIndex] =
        await bookmarkManagerApi.whenCalled('drop');
    assertEquals('1', dropParentId);
    assertEquals(1, dropIndex);
    assertEquals('', dragElement.style.opacity);
    assertEquals(
        null, document.body.querySelector('.bookmark-drag-pill-wrapper'));
    assertDragStyle(dragTarget, DragStyle.NONE);
  });

  test(
      'touch drag pill renders folder icon, count badge, and RTL coords',
      async function() {
        dndManager.setTouchDragEnabledForTesting(true);
        const prevDir = document.documentElement.dir;
        document.documentElement.dir = 'rtl';
        try {
          // Multi-item drag starting on a folder shows folder icon + badge.
          store.data.selection.items = new Set(['14', '13']);
          const folderElement = getListItem('14');
          const startPt = middleOfNode(folderElement);
          dispatchTouchEvent('touchstart', folderElement, [startPt]);
          await bookmarkManagerApi.whenCalled('startDrag');

          const pill = document.body.querySelector<HTMLElement>(
              '.bookmark-drag-pill-wrapper.touch');
          assertTrue(!!pill);
          assertTrue(!!pill.querySelector('.bookmark-drag-pill-icon.folder'));
          assertEquals(
              '2',
              pill.querySelector('.bookmark-drag-pill-count')!.textContent);
          assertEquals(
              `translate3d(${Math.floor(startPt.x) - 86}px, ` +
                  `${Math.floor(startPt.y) - 36}px, 0px)`,
              pill.style.transform);

          dispatchTouchEvent('touchcancel', document.body, [], [startPt]);
          assertEquals(
              null, document.body.querySelector('.bookmark-drag-pill-wrapper'));
        } finally {
          document.documentElement.dir = prevDir;
        }
      });

  test('android mouse drag keeps HTML5 drag alive with pill', async function() {
    function createSpyDataTransfer() {
      const dt = new DataTransfer();
      let effectAllowed = '';
      let dropEffect = '';
      Object.defineProperty(dt, 'effectAllowed', {
        set(v: string) {
          effectAllowed = v;
        },
        get() {
          return effectAllowed;
        },
      });
      Object.defineProperty(dt, 'dropEffect', {
        set(v: string) {
          dropEffect = v;
        },
        get() {
          return dropEffect;
        },
      });
      return {
        dt,
        getEffectAllowed: () => effectAllowed,
        getDropEffect: () => dropEffect,
      };
    }

    // On Desktop (`useInPageDrag_ === false`), `dragstart` still prevents
    // default HTML5 drag and does not create a pill or call `setDragImage()`.
    const singleElement = getListItem('13');
    const desktopSpy = createSpyDataTransfer();
    let desktopDragImageCalled = false;
    desktopSpy.dt.setDragImage = () => {
      desktopDragImageCalled = true;
    };
    const desktopStart =
        dispatchDragEvent('dragstart', singleElement, undefined, desktopSpy.dt);
    assertTrue(desktopStart.defaultPrevented);
    assertFalse(desktopDragImageCalled);
    assertEquals(
        null, document.body.querySelector('.bookmark-drag-pill-wrapper'));
    dispatchDragEvent('dragend', singleElement);
    bookmarkManagerApi.resetResolver('startDrag');

    dndManager.setTouchDragEnabledForTesting(true);

    // Single URL bookmark sets both `text/plain` and `text/uri-list`, uses the
    // non-touch pill snapshot with `aria-hidden="true"`, and passes Desktop's
    // (86, 36) anchor offset.
    document.dispatchEvent(new MouseEvent('mousedown', {bubbles: true}));
    const singleSpy = createSpyDataTransfer();
    const dragImageCalls: Array<{img: Element, x: number, y: number}> = [];
    singleSpy.dt.setDragImage = (img: Element, x: number, y: number) => {
      assertTrue(img.isConnected);
      dragImageCalls.push({img, x, y});
    };
    const singleStart =
        dispatchDragEvent('dragstart', singleElement, undefined, singleSpy.dt);

    assertFalse(singleStart.defaultPrevented);
    assertEquals('all', singleSpy.getEffectAllowed());
    assertEquals(
        store.data.nodes['13']!.url, singleSpy.dt.getData('text/plain'));
    assertEquals(
        store.data.nodes['13']!.url, singleSpy.dt.getData('text/uri-list'));
    assertEquals(1, dragImageCalls.length);
    const singleCall = dragImageCalls[0]!;
    assertEquals(86, singleCall.x);
    assertEquals(36, singleCall.y);
    assertFalse((singleCall.img as HTMLElement).classList.contains('touch'));
    assertEquals('true', singleCall.img.getAttribute('aria-hidden'));
    assertEquals(
        null,
        (singleCall.img as HTMLElement)
            .querySelector('.bookmark-drag-pill-count'));
    const singleIdList = await bookmarkManagerApi.whenCalled('startDrag');
    dndManager.getDragInfoForTesting()!.setNativeDragData(
        createDragData(singleIdList));

    // Offscreen pill snapshot stays attached until the next animation frame
    // for Blink's `DataTransfer::CreateDragImage()`, then is cleaned up while
    // the active drag stays valid.
    assertEquals(
        singleCall.img,
        document.body.querySelector('.bookmark-drag-pill-wrapper'));
    await new Promise(resolve => requestAnimationFrame(resolve));
    assertEquals(
        null, document.body.querySelector('.bookmark-drag-pill-wrapper'));
    assertTrue(dndManager.getDragInfoForTesting()!.isDragValid());

    dispatchDragEvent('dragend', singleElement);
    bookmarkManagerApi.resetResolver('startDrag');

    // Single `javascript:` bookmarklet sets `text/plain` only and skips
    // `text/uri-list`, matching Desktop's `BookmarkNodeData::Write()`.
    const origUrl = store.data.nodes['13']!.url;
    store.data.nodes['13']!.url = 'javascript:alert(1)';
    try {
      document.dispatchEvent(new MouseEvent('mousedown', {bubbles: true}));
      const jsSpy = createSpyDataTransfer();
      jsSpy.dt.setDragImage = (img: Element) => {
        assertTrue(img.isConnected);
      };
      const jsStart =
          dispatchDragEvent('dragstart', singleElement, undefined, jsSpy.dt);
      assertFalse(jsStart.defaultPrevented);
      assertEquals('copyMove', jsSpy.getEffectAllowed());
      assertEquals('javascript:alert(1)', jsSpy.dt.getData('text/plain'));
      assertEquals('', jsSpy.dt.getData('text/uri-list'));
      dispatchDragEvent('dragend', singleElement);
      bookmarkManagerApi.resetResolver('startDrag');
    } finally {
      store.data.nodes['13']!.url = origUrl;
    }

    // Single folder mouse drag leaves `text/plain` and `text/uri-list` empty
    // (avoiding plain-text/URI exposure to inputs or external apps) and renders
    // `.bookmark-drag-pill-icon.folder`.
    store.data.nodes['14']!.title = 'Work Folder';
    const folderElement = getListItem('14');
    document.dispatchEvent(new MouseEvent('mousedown', {bubbles: true}));
    const folderSpy = createSpyDataTransfer();
    let folderImg: Element|null = null;
    folderSpy.dt.setDragImage = (img: Element) => {
      assertTrue(img.isConnected);
      folderImg = img;
    };
    const folderStart =
        dispatchDragEvent('dragstart', folderElement, undefined, folderSpy.dt);
    assertFalse(folderStart.defaultPrevented);
    assertEquals('move', folderSpy.getEffectAllowed());
    assertEquals('', folderSpy.dt.getData('text/plain'));
    assertEquals('', folderSpy.dt.getData('text/uri-list'));
    assertTrue(!!folderImg);
    assertEquals(
        folderImg, document.body.querySelector('.bookmark-drag-pill-wrapper'));
    assertTrue(!!(folderImg as HTMLElement)
                     .querySelector('.bookmark-drag-pill-icon.folder'));
    dispatchDragEvent('dragend', folderElement);
    assertEquals(
        null, document.body.querySelector('.bookmark-drag-pill-wrapper'));
    bookmarkManagerApi.resetResolver('startDrag');

    // Unmodifiable / policy-disabled Android mouse drag still calls
    // `preventDefault()` and creates no pill.
    store.data.prefs.canEdit = false;
    store.notifyObservers();
    document.dispatchEvent(new MouseEvent('mousedown', {bubbles: true}));
    const uneditableSpy = createSpyDataTransfer();
    const uneditableStart = dispatchDragEvent(
        'dragstart', singleElement, undefined, uneditableSpy.dt);
    assertTrue(uneditableStart.defaultPrevented);
    assertEquals(
        null, document.body.querySelector('.bookmark-drag-pill-wrapper'));
    store.data.prefs.canEdit = true;
    store.notifyObservers();

    // Multi-item mouse drag includes count badge and leaves `text/plain` and
    // `text/uri-list` empty.
    store.data.selection.items = new Set(['13', '15']);
    const dragElement = getListItem('13');
    const dragTarget = getListItem('12');
    document.dispatchEvent(new MouseEvent('mousedown', {bubbles: true}));
    const multiSpy = createSpyDataTransfer();
    let multiImg: Element|null = null;
    multiSpy.dt.setDragImage = (img: Element) => {
      assertTrue(img.isConnected);
      multiImg = img;
    };
    const multiStart =
        dispatchDragEvent('dragstart', dragElement, undefined, multiSpy.dt);

    assertFalse(multiStart.defaultPrevented);
    assertEquals('move', multiSpy.getEffectAllowed());
    assertEquals('', multiSpy.dt.getData('text/plain'));
    assertEquals('', multiSpy.dt.getData('text/uri-list'));
    assertTrue(!!multiImg);
    assertEquals(
        '2',
        (multiImg as HTMLElement)
            .querySelector('.bookmark-drag-pill-count')!.textContent);

    const idList = await bookmarkManagerApi.whenCalled('startDrag');
    dndManager.getDragInfoForTesting()!.setNativeDragData(
        createDragData(idList));

    // `dragover` sets `dropEffect` based on target validity.
    const overSpy = createSpyDataTransfer();
    const overTarget = topLeftOfNode(dragTarget);
    dispatchDragEvent('dragover', dragTarget, overTarget, overSpy.dt);
    assertEquals('move', overSpy.getDropEffect());

    const invalidSpy = createSpyDataTransfer();
    dispatchDragEvent('dragover', dragElement, undefined, invalidSpy.dt);
    assertEquals('none', invalidSpy.getDropEffect());

    assertEquals(
        multiImg, document.body.querySelector('.bookmark-drag-pill-wrapper'));
    dispatchDragEvent('dragend', dragElement);
    assertEquals(
        null, document.body.querySelector('.bookmark-drag-pill-wrapper'));

    // External HTML5 `dragover` after a touch gesture (when
    // `lastPointerWasTouch_` is true and `dragInfo_` is invalid) still sets
    // `dropEffect = 'none'`.
    dispatchTouchEvent('touchstart', dragElement, [middleOfNode(dragElement)]);
    dispatchTouchEvent(
        'touchcancel', document.body, [], [middleOfNode(dragElement)]);
    const externalSpy = createSpyDataTransfer();
    dispatchDragEvent('dragover', dragTarget, overTarget, externalSpy.dt);
    assertEquals('none', externalSpy.getDropEffect());
  });

  test('synthetic touch drag cancels on touch slop movement', function() {
    dndManager.setTouchDragEnabledForTesting(true);
    timerProxy.immediatelyResolveTimeouts = false;

    const dragElement = getListItem('13');
    const startPt = middleOfNode(dragElement);

    dispatchTouchEvent('touchstart', dragElement, [startPt]);
    assertTrue(timerProxy.hasTimeout(0));

    // Movement within 10px slop keeps the hold timer active.
    dispatchTouchEvent(
        'touchmove', document.body, [{x: startPt.x + 5, y: startPt.y + 5}]);
    assertTrue(timerProxy.hasTimeout(0));

    // Movement beyond 10px slop cancels the hold timer.
    dispatchTouchEvent(
        'touchmove', document.body, [{x: startPt.x + 15, y: startPt.y}]);
    assertFalse(timerProxy.hasTimeout(0));
    assertEquals(0, bookmarkManagerApi.getCallCount('startDrag'));
  });

  test(
      'synthetic touch drag cancels when touchmove becomes non-cancelable',
      function() {
        dndManager.setTouchDragEnabledForTesting(true);
        timerProxy.immediatelyResolveTimeouts = false;

        const dragElement = getListItem('13');
        const startPt = middleOfNode(dragElement);

        dispatchTouchEvent('touchstart', dragElement, [startPt]);
        assertTrue(timerProxy.hasTimeout(0));

        // Movement within 10px slop still cancels the hold timer once Blink
        // starts scrolling and dispatches non-cancelable `touchmove` events.
        dispatchTouchEvent(
            'touchmove', document.body, [{x: startPt.x + 4, y: startPt.y}],
            undefined, /*cancelable=*/ false);
        assertFalse(timerProxy.hasTimeout(0));
        assertEquals(0, bookmarkManagerApi.getCallCount('startDrag'));
      });

  test('synthetic touch drag cancels on multi-touch', function() {
    dndManager.setTouchDragEnabledForTesting(true);
    timerProxy.immediatelyResolveTimeouts = false;

    const dragElement = getListItem('13');
    const startPt = middleOfNode(dragElement);

    dispatchTouchEvent('touchstart', dragElement, [startPt]);
    assertTrue(timerProxy.hasTimeout(0));

    dispatchTouchEvent('touchstart', dragElement, [
      startPt,
      {x: startPt.x + 20, y: startPt.y + 20},
    ]);
    assertFalse(timerProxy.hasTimeout(0));
    assertEquals(0, bookmarkManagerApi.getCallCount('startDrag'));
  });

  test(
      'synthetic touch drag aborts active drag on multi-touch',
      async function() {
        dndManager.setTouchDragEnabledForTesting(true);
        timerProxy.immediatelyResolveTimeouts = false;

        const dragElement = getListItem('13');
        const dragTarget = getListItem('12');
        const startPt = middleOfNode(dragElement);
        const finger2Pt = middleOfNode(dragTarget);

        // Start a touch drag with finger 1.
        dispatchTouchEvent('touchstart', dragElement, [startPt]);
        timerProxy.runTimeoutFn(0);
        const idList = await bookmarkManagerApi.whenCalled('startDrag');
        dndManager.getDragInfoForTesting()!.setNativeDragData(
            createDragData(idList));
        assertEquals('0.5', dragElement.style.opacity);

        // Adding a second finger aborts the active drag instead of transferring
        // tracking/drop to finger 2.
        timerProxy.immediatelyResolveTimeouts = true;
        dispatchTouchEvent('touchstart', document.body, [startPt, finger2Pt]);
        assertEquals('', dragElement.style.opacity);
        assertFalse(dndManager.getDragInfoForTesting()!.isDragValid());

        // Lifting finger 1 and moving/lifting finger 2 does not drag or drop.
        dispatchTouchEvent('touchend', document.body, [finger2Pt], [startPt]);
        dispatchTouchEvent('touchmove', document.body, [finger2Pt]);
        assertDragStyle(dragTarget, DragStyle.NONE);
        dispatchTouchEvent('touchend', document.body, [], [finger2Pt]);
        assertEquals(0, bookmarkManagerApi.getCallCount('drop'));
      });

  test(
      'synthetic touch drag suppresses contextmenu on sidebar folders',
      async function() {
        dndManager.setTouchDragEnabledForTesting(true);
        timerProxy.immediatelyResolveTimeouts = false;

        const dragFolder = getFolderNode('11');
        const startPt = middleOfNode(dragFolder);
        let folderReceivedContextMenu = false;
        const listener = () => {
          folderReceivedContextMenu = true;
        };
        dragFolder.addEventListener('contextmenu', listener);

        try {
          dispatchTouchEvent('touchstart', dragFolder, [startPt]);
          timerProxy.runTimeoutFn(0);
          await bookmarkManagerApi.whenCalled('startDrag');

          // While synthetic touch drag is active, `contextmenu` is captured
          // and suppressed before reaching `<bookmarks-folder-node>`.
          const activeEvent = new MouseEvent('contextmenu', {
            bubbles: true,
            cancelable: true,
            composed: true,
            clientX: startPt.x,
            clientY: startPt.y,
          });
          dragFolder.dispatchEvent(activeEvent);
          assertTrue(activeEvent.defaultPrevented);
          assertFalse(folderReceivedContextMenu);

          // After the touch drag ends, `contextmenu` is no longer suppressed.
          timerProxy.immediatelyResolveTimeouts = true;
          dispatchTouchEvent('touchcancel', document.body, [], [startPt]);
          const idleEvent = new MouseEvent('contextmenu', {
            bubbles: true,
            cancelable: true,
            composed: true,
            clientX: startPt.x,
            clientY: startPt.y,
          });
          dragFolder.dispatchEvent(idleEvent);
          assertTrue(folderReceivedContextMenu);

          // If `contextmenu` fires before the 400ms hold timer elapses, it is
          // not suppressed and cancels the pending hold timer so no drag starts
          // behind the menu.
          folderReceivedContextMenu = false;
          const earlyTimerProxy = new TestTimerProxy();
          earlyTimerProxy.immediatelyResolveTimeouts = false;
          dndManager.setTimerProxyForTesting(earlyTimerProxy);
          dispatchTouchEvent('touchstart', dragFolder, [startPt]);
          assertTrue(earlyTimerProxy.hasTimeout(0));
          const earlyEvent = new MouseEvent('contextmenu', {
            bubbles: true,
            cancelable: true,
            composed: true,
            clientX: startPt.x,
            clientY: startPt.y,
          });
          dragFolder.dispatchEvent(earlyEvent);
          assertTrue(folderReceivedContextMenu);
          assertFalse(earlyTimerProxy.hasTimeout(0));
        } finally {
          dragFolder.removeEventListener('contextmenu', listener);
        }
      });

  test(
      'synthetic touch drag handles short taps, buttons, and native dragstart',
      async function() {
        dndManager.setTouchDragEnabledForTesting(true);
        timerProxy.immediatelyResolveTimeouts = false;

        const dragElement = getListItem('13');
        const startPt = middleOfNode(dragElement);

        // Short tap (`touchend` before 400ms) cancels the timer without
        // preventing default click behavior.
        dispatchTouchEvent('touchstart', dragElement, [startPt]);
        assertTrue(timerProxy.hasTimeout(0));
        const endEvent =
            dispatchTouchEvent('touchend', document.body, [], [startPt]);
        assertFalse(timerProxy.hasTimeout(0));
        assertFalse(endEvent.defaultPrevented);
        assertEquals(0, bookmarkManagerApi.getCallCount('startDrag'));

        // Touching `<cr-icon-button>` controls (`#menuButton` or folder
        // `#arrow`) does not arm a touch drag timer.
        const buttonTimerProxy = new TestTimerProxy();
        buttonTimerProxy.immediatelyResolveTimeouts = false;
        dndManager.setTimerProxyForTesting(buttonTimerProxy);
        const menuButton = dragElement.$.menuButton;
        dispatchTouchEvent(
            'touchstart', menuButton, [middleOfNode(menuButton)]);
        assertFalse(buttonTimerProxy.hasTimeout(0));

        const folderArrow =
            getFolderNode('11').shadowRoot.querySelector<HTMLElement>('#arrow')!
            ;
        dispatchTouchEvent(
            'touchstart', folderArrow, [middleOfNode(folderArrow)]);
        assertFalse(buttonTimerProxy.hasTimeout(0));

        // If native Blink `dragstart` fires before the 400ms timer elapses, the
        // pending timer is cleared and the element is dimmed.
        dispatchTouchEvent('touchstart', dragElement, [startPt]);
        assertTrue(buttonTimerProxy.hasTimeout(0));
        dispatchDragEvent('dragstart', dragElement);
        assertFalse(buttonTimerProxy.hasTimeout(0));
        await bookmarkManagerApi.whenCalled('startDrag');
        assertEquals('0.5', dragElement.style.opacity);

        buttonTimerProxy.immediatelyResolveTimeouts = true;
        dispatchTouchEvent('touchcancel', document.body, [], [startPt]);
        assertEquals('', dragElement.style.opacity);
      });

  test(
      'synthetic touch drag cleans up on mousedown, touchcancel, and destroy',
      async function() {
        dndManager.setTouchDragEnabledForTesting(true);
        timerProxy.immediatelyResolveTimeouts = false;

        const dragElement = getListItem('13');
        const dragTarget = getListItem('12');
        const startPt = middleOfNode(dragElement);
        const targetRect = dragTarget.getBoundingClientRect();
        const aboveTargetPt = {x: targetRect.left + 5, y: targetRect.top + 2};

        // `mousedown` cancels a pending hold timer.
        dispatchTouchEvent('touchstart', dragElement, [startPt]);
        assertTrue(timerProxy.hasTimeout(0));
        document.dispatchEvent(new MouseEvent('mousedown', {bubbles: true}));
        assertFalse(timerProxy.hasTimeout(0));

        // `mousedown` aborts an active touch drag, clearing opacity,
        // `dragInfo_`, and drop indicator.
        const mouseDownTimerProxy = new TestTimerProxy();
        mouseDownTimerProxy.immediatelyResolveTimeouts = false;
        dndManager.setTimerProxyForTesting(mouseDownTimerProxy);
        dispatchTouchEvent('touchstart', dragElement, [startPt]);
        mouseDownTimerProxy.runTimeoutFn(0);
        let idList = await bookmarkManagerApi.whenCalled('startDrag');
        bookmarkManagerApi.resetResolver('startDrag');
        dndManager.getDragInfoForTesting()!.setNativeDragData(
            createDragData(idList));
        dispatchTouchEvent('touchmove', document.body, [aboveTargetPt]);
        assertEquals('0.5', dragElement.style.opacity);
        assertDragStyle(dragTarget, DragStyle.ABOVE);

        mouseDownTimerProxy.immediatelyResolveTimeouts = true;
        document.dispatchEvent(new MouseEvent('mousedown', {bubbles: true}));
        assertEquals('', dragElement.style.opacity);
        assertEquals(
            null, document.body.querySelector('.bookmark-drag-pill-wrapper'));
        assertFalse(dndManager.getDragInfoForTesting()!.isDragValid());
        assertDragStyle(dragTarget, DragStyle.NONE);

        // `touchcancel` aborts an active touch drag.
        const cancelTimerProxy = new TestTimerProxy();
        cancelTimerProxy.immediatelyResolveTimeouts = false;
        dndManager.setTimerProxyForTesting(cancelTimerProxy);
        dispatchTouchEvent('touchstart', dragElement, [startPt]);
        cancelTimerProxy.runTimeoutFn(0);
        idList = await bookmarkManagerApi.whenCalled('startDrag');
        dndManager.getDragInfoForTesting()!.setNativeDragData(
            createDragData(idList));
        assertEquals('0.5', dragElement.style.opacity);

        cancelTimerProxy.immediatelyResolveTimeouts = true;
        dispatchTouchEvent('touchcancel', document.body, [], [startPt]);
        assertEquals('', dragElement.style.opacity);
        assertEquals(
            null, document.body.querySelector('.bookmark-drag-pill-wrapper'));
        assertFalse(dndManager.getDragInfoForTesting()!.isDragValid());

        // `destroy()` clears active drop indicators, pill, and opacity.
        const destroyTimerProxy = new TestTimerProxy();
        destroyTimerProxy.immediatelyResolveTimeouts = false;
        dndManager.setTimerProxyForTesting(destroyTimerProxy);
        dispatchTouchEvent('touchstart', dragElement, [startPt]);
        destroyTimerProxy.runTimeoutFn(0);
        dndManager.getDragInfoForTesting()!.setNativeDragData(
            createDragData(['13']));
        dispatchTouchEvent('touchmove', document.body, [aboveTargetPt]);
        assertDragStyle(dragTarget, DragStyle.ABOVE);
        assertTrue(
            !!document.body.querySelector('.bookmark-drag-pill-wrapper'));

        dndManager.destroy();
        assertEquals('', dragElement.style.opacity);
        assertEquals(
            null, document.body.querySelector('.bookmark-drag-pill-wrapper'));
        assertDragStyle(dragTarget, DragStyle.NONE);
      });

  test(
      'synthetic touch drag aborts on window blur and hidden visibilitychange',
      async function() {
        dndManager.setTouchDragEnabledForTesting(true);
        const dragElement = getListItem('13');
        const dragTarget = getListItem('12');
        const startPt = middleOfNode(dragElement);
        const targetRect = dragTarget.getBoundingClientRect();
        const aboveTargetPt = {x: targetRect.left + 5, y: targetRect.top + 2};

        // `window` `blur` aborts an active touch drag.
        const blurTimerProxy = new TestTimerProxy();
        blurTimerProxy.immediatelyResolveTimeouts = false;
        dndManager.setTimerProxyForTesting(blurTimerProxy);
        dispatchTouchEvent('touchstart', dragElement, [startPt]);
        blurTimerProxy.runTimeoutFn(0);
        let idList = await bookmarkManagerApi.whenCalled('startDrag');
        bookmarkManagerApi.resetResolver('startDrag');
        dndManager.getDragInfoForTesting()!.setNativeDragData(
            createDragData(idList));
        dispatchTouchEvent('touchmove', document.body, [aboveTargetPt]);
        assertEquals('0.5', dragElement.style.opacity);
        assertDragStyle(dragTarget, DragStyle.ABOVE);

        blurTimerProxy.immediatelyResolveTimeouts = true;
        window.dispatchEvent(new Event('blur'));
        assertEquals('', dragElement.style.opacity);
        assertFalse(dndManager.getDragInfoForTesting()!.isDragValid());
        assertDragStyle(dragTarget, DragStyle.NONE);

        // `document` `visibilitychange` ignores visible transitions and aborts
        // when `document.hidden` becomes true.
        const visTimerProxy = new TestTimerProxy();
        visTimerProxy.immediatelyResolveTimeouts = false;
        dndManager.setTimerProxyForTesting(visTimerProxy);
        dispatchTouchEvent('touchstart', dragElement, [startPt]);
        visTimerProxy.runTimeoutFn(0);
        idList = await bookmarkManagerApi.whenCalled('startDrag');
        dndManager.getDragInfoForTesting()!.setNativeDragData(
            createDragData(idList));
        dispatchTouchEvent('touchmove', document.body, [aboveTargetPt]);
        assertEquals('0.5', dragElement.style.opacity);

        const prevDescriptor =
            Object.getOwnPropertyDescriptor(document, 'hidden');
        try {
          Object.defineProperty(
              document, 'hidden', {configurable: true, value: false});
          document.dispatchEvent(new Event('visibilitychange'));
          assertEquals('0.5', dragElement.style.opacity);
          assertTrue(dndManager.getDragInfoForTesting()!.isDragValid());

          visTimerProxy.immediatelyResolveTimeouts = true;
          Object.defineProperty(
              document, 'hidden', {configurable: true, value: true});
          document.dispatchEvent(new Event('visibilitychange'));
          assertEquals('', dragElement.style.opacity);
          assertFalse(dndManager.getDragInfoForTesting()!.isDragValid());
          assertDragStyle(dragTarget, DragStyle.NONE);
        } finally {
          if (prevDescriptor) {
            Object.defineProperty(document, 'hidden', prevDescriptor);
          } else {
            delete (document as unknown as {hidden?: boolean}).hidden;
          }
        }
      });

  test('synthetic touch drag respects editability and enablement', function() {
    const dragElement = getListItem('13');
    const startPt = middleOfNode(dragElement);

    // Disabled by default on non-Android platforms (without calling
    // `setTouchDragEnabledForTesting()`).
    timerProxy.immediatelyResolveTimeouts = false;
    dispatchTouchEvent('touchstart', dragElement, [startPt]);
    assertFalse(timerProxy.hasTimeout(0));

    // Enabled, but editing disabled: does not start drag or dim element.
    dndManager.setTouchDragEnabledForTesting(true);
    store.data.prefs.canEdit = false;
    store.notifyObservers();
    timerProxy.immediatelyResolveTimeouts = true;

    dispatchTouchEvent('touchstart', dragElement, [startPt]);
    assertEquals(0, bookmarkManagerApi.getCallCount('startDrag'));
    assertEquals('', dragElement.style.opacity);
  });

  test(
      'auto-enables in-page drag with BookmarkManagerApiProxyAndroid',
      async function() {
        dndManager.destroy();
        const prevBookmarksApi = BookmarksApiProxyImpl.getInstance();
        const bookmarksApi = new TestBookmarksApiProxy();
        BookmarksApiProxyImpl.setInstance(bookmarksApi);
        const androidProxy = new BookmarkManagerApiProxyAndroid();
        BookmarkManagerApiProxyImpl.setInstance(androidProxy);

        const androidDnd = new DndManager();
        try {
          androidDnd.init();
          androidDnd.setTimerProxyForTesting(new TestTimerProxy());

          const dragElement = getListItem('13');
          const dragTarget = getListItem('12');
          const startPt = middleOfNode(dragElement);
          const targetRect = dragTarget.getBoundingClientRect();
          const aboveTargetPt = {x: targetRect.left + 5, y: targetRect.top + 2};

          // Do NOT call `setTouchDragEnabledForTesting()` — verify
          // `DndManager.init()` enabled it automatically from the proxy.
          dispatchTouchEvent('touchstart', dragElement, [startPt]);
          assertTrue(
              !!document.body.querySelector('.bookmark-drag-pill-wrapper'));
          assertEquals('0.5', dragElement.style.opacity);

          dispatchTouchEvent('touchmove', document.body, [aboveTargetPt]);
          assertDragStyle(dragTarget, DragStyle.ABOVE);

          setDebouncerForTesting();
          dispatchTouchEvent('touchend', document.body, [], [aboveTargetPt]);
          assertDeepEquals(
              ['13', '1', 1], await bookmarksApi.whenCalled('move'));
          assertEquals(
              null, document.body.querySelector('.bookmark-drag-pill-wrapper'));
          assertEquals('', dragElement.style.opacity);

          // End-to-end Android HTML5 mouse drag + drop against
          // `BookmarkManagerApiProxyAndroid`.
          bookmarksApi.reset();
          document.dispatchEvent(new MouseEvent('mousedown', {bubbles: true}));
          const dt = new DataTransfer();
          const mouseStart =
              dispatchDragEvent('dragstart', dragElement, undefined, dt);
          assertFalse(mouseStart.defaultPrevented);

          dispatchDragEvent('dragover', dragTarget, aboveTargetPt, dt);
          assertDragStyle(dragTarget, DragStyle.ABOVE);

          setDebouncerForTesting();
          dispatchDragEvent('drop', dragTarget, aboveTargetPt, dt);
          assertDeepEquals(
              ['13', '1', 1], await bookmarksApi.whenCalled('move'));
          dispatchDragEvent('dragend', dragElement);
          assertEquals(
              null, document.body.querySelector('.bookmark-drag-pill-wrapper'));
          assertDragStyle(dragTarget, DragStyle.NONE);

          // `destroy()` cancels pending timers and detaches
          // `onDragEnter`/`onDragLeave` listeners so later proxy drags do not
          // mutate the destroyed `DndManager`.
          const androidTimerProxy = new TestTimerProxy();
          androidTimerProxy.immediatelyResolveTimeouts = false;
          androidDnd.setTimerProxyForTesting(androidTimerProxy);
          dispatchTouchEvent('touchstart', dragElement, [startPt]);
          assertTrue(androidTimerProxy.hasTimeout(0));
          androidDnd.destroy();
          assertFalse(androidTimerProxy.hasTimeout(0));
          androidProxy.startDrag(['13'], 0, /*isFromTouch=*/ true, 0, 0);
          assertFalse(androidDnd.getDragInfoForTesting()!.isDragValid());
        } finally {
          androidDnd.destroy();
          await androidProxy.drop('');
          BookmarkManagerApiProxyImpl.setInstance(bookmarkManagerApi);
          BookmarksApiProxyImpl.setInstance(prevBookmarksApi);
        }
      });
});
