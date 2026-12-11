// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.suggestions.tile;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.Context;
import android.os.Build;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.widget.FrameLayout;

import androidx.annotation.Nullable;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.native_page.ContextMenuManager;
import org.chromium.chrome.browser.native_page.ContextMenuManager.ContextMenuItemId;
import org.chromium.chrome.browser.offlinepages.OfflinePageBridge;
import org.chromium.chrome.browser.preloading.AndroidPrerenderManager;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.TestProfile;
import org.chromium.chrome.browser.suggestions.SiteSuggestion;
import org.chromium.chrome.browser.suggestions.SuggestionsUiDelegate;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.base.MotionEventTestUtils;
import org.chromium.ui.mojom.WindowOpenDisposition;
import org.chromium.url.GURL;

/** Tests for {@link TileInteractionDelegateTest}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TileInteractionDelegateTest {
    private final TestProfile mRegularProfile = TestProfile.createRegular();

    private static class TileGroupForTest extends TileGroup {
        private Tile mTile;

        public TileGroupForTest(
                Profile profile,
                TileRenderer tileRenderer,
                SuggestionsUiDelegate uiDelegate,
                ContextMenuManager contextMenuManager,
                Delegate tileGroupDelegate,
                TileDragDelegate tileDragDelegate,
                Observer observer,
                OfflinePageBridge offlinePageBridge) {
            super(
                    profile,
                    tileRenderer,
                    uiDelegate,
                    contextMenuManager,
                    tileGroupDelegate,
                    tileDragDelegate,
                    observer,
                    offlinePageBridge);
        }

        public void setTileForTesting(Tile tile) {
            mTile = tile;
        }

        @Override
        protected @Nullable Tile findTile(SiteSuggestion suggestion) {
            return mTile;
        }
    }

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock private Tile mTile;
    @Mock private SiteSuggestion mData;
    @Mock private SuggestionsUiDelegate mSuggestionsUiDelegate;
    @Mock private ContextMenuManager mContextMenuManager;
    @Mock private TileGroup.Delegate mTileGroupDelegate;
    @Mock private TileDragDelegate mTileDragDelegate;
    @Mock private OfflinePageBridge mOfflinePageBridge;
    @Mock private TileGroup.Observer mTileGroupObserver;
    @Mock private TileRenderer mTileRenderer;
    @Mock private AndroidPrerenderManager mAndroidPrerenderManager;
    @Mock private TileGroup.CustomTileModificationDelegate mCustomTileModificationDelegate;

    private SuggestionsTileView mTileView;
    private TileInteractionDelegateImpl mDelegate;

    @Before
    public void setUp() {
        UserPrefs.setPrefServiceForTesting(mRegularProfile, PrefService.createForTesting());
        Context context = ContextUtils.getApplicationContext();
        mTileView = new SuggestionsTileView(context, null);
        // View.performLongClick() falls back to showContextMenu(), which needs a parent.
        new FrameLayout(context).addView(mTileView);
        when(mTile.getUrl()).thenReturn(new GURL("https://example.com"));
        when(mTile.getData()).thenReturn(mData);
    }

    private void setupForCustomTileTests() {
        when(mTile.getSource()).thenReturn(TileSource.CUSTOM_LINKS);
        when(mTile.isCustomLink()).thenReturn(true);
        when(mTile.getSectionType()).thenReturn(TileSectionType.PERSONALIZED);
        mDelegate =
                new TileInteractionDelegateImpl(
                        mock(ContextMenuManager.class),
                        mTileGroupDelegate,
                        mTileDragDelegate,
                        mCustomTileModificationDelegate,
                        mTile,
                        mTileView);
    }

    private void setupForAiModeTileTests() {
        when(mTile.getSource()).thenReturn(TileSource.AI_MODE);
        when(mTile.isAiMode()).thenReturn(true);
        when(mTile.isCustomLink()).thenReturn(false);
        when(mTile.getSectionType()).thenReturn(TileSectionType.PERSONALIZED);
        mDelegate =
                new TileInteractionDelegateImpl(
                        mock(ContextMenuManager.class),
                        mTileGroupDelegate,
                        mTileDragDelegate,
                        mCustomTileModificationDelegate,
                        mTile,
                        mTileView);
    }

    private void setupDelegate() {
        mDelegate =
                new TileInteractionDelegateImpl(
                        mContextMenuManager,
                        mTileGroupDelegate,
                        mTileDragDelegate,
                        mCustomTileModificationDelegate,
                        mTile,
                        mTileView);
    }

    @Test
    public void testOnClick_NoModifiers() {
        setupDelegate();
        MotionEvent event = MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, 0, 0, 0);
        mDelegate.onTouch(mTileView, event);
        mDelegate.onClick(mTileView);
        verify(mTileGroupDelegate).openMostVisitedItem(WindowOpenDisposition.CURRENT_TAB, mTile);
    }

    @Test
    public void testOnClick_Ctrl() {
        setupDelegate();
        MotionEvent event =
                MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, 0, 0, KeyEvent.META_CTRL_ON);
        mDelegate.onTouch(mTileView, event);
        mDelegate.onClick(mTileView);
        verify(mTileGroupDelegate)
                .openMostVisitedItem(WindowOpenDisposition.NEW_BACKGROUND_TAB, mTile);
    }

    @Test
    public void testOnClick_CtrlShift() {
        setupDelegate();
        int metaState = KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON;
        MotionEvent event = MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, 0, 0, metaState);
        mDelegate.onTouch(mTileView, event);
        mDelegate.onClick(mTileView);
        verify(mTileGroupDelegate)
                .openMostVisitedItem(WindowOpenDisposition.NEW_FOREGROUND_TAB, mTile);
    }

    @Test
    public void testOnClick_Shift() {
        setupDelegate();
        MotionEvent event =
                MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, 0, 0, KeyEvent.META_SHIFT_ON);
        mDelegate.onTouch(mTileView, event);
        mDelegate.onClick(mTileView);
        verify(mTileGroupDelegate).openMostVisitedItem(WindowOpenDisposition.NEW_WINDOW, mTile);
    }

    @Test
    public void testOnTouch_ActionDown_StartsDragSession() {
        setupDelegate();
        MotionEvent event = MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, 0, 0, 0);
        mDelegate.onTouch(mTileView, event);
        verify(mTileDragDelegate).onTileTouchDown(mTileView, event, mDelegate);
    }

    @Test
    public void testOnTouch_ActionUp_WhenHasTileDragSession_CallsOnSessionTileTouch() {
        setupDelegate();
        when(mTileDragDelegate.hasTileDragSession()).thenReturn(true);
        MotionEvent event = MotionEvent.obtain(0, 0, MotionEvent.ACTION_UP, 0, 0, 0);
        mDelegate.onTouch(mTileView, event);
        verify(mTileDragDelegate).onSessionTileTouch(mTileView, event);
    }

    @Test
    public void testOnTouch_ActionUp_WhenNoTileDragSession_DoesNotCallOnSessionTileTouch() {
        setupDelegate();
        when(mTileDragDelegate.hasTileDragSession()).thenReturn(false);
        MotionEvent event = MotionEvent.obtain(0, 0, MotionEvent.ACTION_UP, 0, 0, 0);
        mDelegate.onTouch(mTileView, event);
        verify(mTileDragDelegate, never()).onSessionTileTouch(any(), any());
    }

    @Test
    public void testTileInteractionDelegateTaken() {
        HistogramWatcher.Builder histogramWatcherBuilder = HistogramWatcher.newBuilder();
        HistogramWatcher histogramWatcher = histogramWatcherBuilder.build();

        TileGroup tileGroup =
                new TileGroup(
                        mRegularProfile,
                        mTileRenderer,
                        mSuggestionsUiDelegate,
                        mContextMenuManager,
                        mTileGroupDelegate,
                        mTileDragDelegate,
                        mTileGroupObserver,
                        mOfflinePageBridge);
        tileGroup.onIconMadeAvailable(new GURL("https://example.com"));
        TileGroup.TileSetupDelegate tileSetupCallback = tileGroup.getTileSetupDelegate();
        TileGroup.TileInteractionDelegate tileInteractionDelegate =
                tileSetupCallback.createInteractionDelegate(mTile, mTileView);

        MotionEvent event = MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, 0, 0, 0);
        View.OnTouchListener onTouchListener = Shadows.shadowOf(mTileView).getOnTouchListener();
        onTouchListener.onTouch(mTileView, event);
        tileInteractionDelegate.onClick(mTileView);

        histogramWatcher.assertExpected();
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    public void testTileInteractionDelegate_longClick() {
        TileGroup tileGroup =
                new TileGroup(
                        mRegularProfile,
                        mTileRenderer,
                        mSuggestionsUiDelegate,
                        mContextMenuManager,
                        mTileGroupDelegate,
                        mTileDragDelegate,
                        mTileGroupObserver,
                        mOfflinePageBridge);
        tileGroup.onIconMadeAvailable(new GURL("https://example.com"));
        TileGroup.TileSetupDelegate tileSetupCallback = tileGroup.getTileSetupDelegate();
        TileGroup.TileInteractionDelegate tileInteractionDelegate =
                tileSetupCallback.createInteractionDelegate(mTile, mTileView);
        // Verify long click event shows menu.
        tileInteractionDelegate.onLongClick(mTileView);
        verify(mContextMenuManager).showListContextMenu(eq(mTileView), any());

        // Verify secondary click event is handled as long click, showing the menu again.
        MotionEvent secondaryClickEvent = MotionEventTestUtils.getTrackRightClickEvent();
        tileInteractionDelegate.onGenericMotion(mTileView, secondaryClickEvent);
        verify(mContextMenuManager, times(2)).showListContextMenu(eq(mTileView), any());
    }

    @Test
    public void testTileInteractionDelegateNotTaken() {
        HistogramWatcher.Builder histogramWatcherBuilder = HistogramWatcher.newBuilder();
        HistogramWatcher histogramWatcher = histogramWatcherBuilder.build();

        TileGroup tileGroup =
                new TileGroup(
                        mRegularProfile,
                        mTileRenderer,
                        mSuggestionsUiDelegate,
                        mContextMenuManager,
                        mTileGroupDelegate,
                        mTileDragDelegate,
                        mTileGroupObserver,
                        mOfflinePageBridge);
        tileGroup.onIconMadeAvailable(new GURL("https://example.com"));
        TileGroup.TileSetupDelegate tileSetupCallback = tileGroup.getTileSetupDelegate();
        tileSetupCallback.createInteractionDelegate(mTile, mTileView);
        MotionEvent event = MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, 0, 0, 0);
        MotionEvent cancelEvent = MotionEvent.obtain(0, 0, MotionEvent.ACTION_CANCEL, 0, 0, 0);
        View.OnTouchListener onTouchListener = Shadows.shadowOf(mTileView).getOnTouchListener();
        onTouchListener.onTouch(mTileView, event);
        onTouchListener.onTouch(mTileView, cancelEvent);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testTileInteractionTriggerPrerendering() {
        AndroidPrerenderManager.setAndroidPrerenderManagerForTesting(mAndroidPrerenderManager);
        TileGroupForTest tileGroup =
                new TileGroupForTest(
                        mRegularProfile,
                        mTileRenderer,
                        mSuggestionsUiDelegate,
                        mContextMenuManager,
                        mTileGroupDelegate,
                        mTileDragDelegate,
                        mTileGroupObserver,
                        mOfflinePageBridge);
        tileGroup.setTileForTesting(mTile);
        tileGroup.onIconMadeAvailable(new GURL("https://example.com"));
        TileGroup.TileSetupDelegate tileSetupCallback = tileGroup.getTileSetupDelegate();
        tileSetupCallback.createInteractionDelegate(mTile, mTileView);

        MotionEvent event = MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, 0, 0, 0);
        MotionEvent cancelEvent = MotionEvent.obtain(0, 0, MotionEvent.ACTION_CANCEL, 0, 0, 0);
        View.OnTouchListener onTouchListener = Shadows.shadowOf(mTileView).getOnTouchListener();
        onTouchListener.onTouch(mTileView, event);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        Mockito.verify(mAndroidPrerenderManager, Mockito.timeout(1000)).startPrerendering(any());
        // The second onTouch with the same tile should be considered to be duplicate and should be
        // skipped by maybePrerender, and this should not cause any error.
        onTouchListener.onTouch(mTileView, event);

        onTouchListener.onTouch(mTileView, cancelEvent);
        // mPrerenderStarted in TileInteractionDelegateImpl is true, stopPrerendering should be
        // called.
        Mockito.verify(mAndroidPrerenderManager).stopPrerendering();
        AndroidPrerenderManager.clearAndroidPrerenderManagerForTesting();
    }

    @Test
    public void testIsItemSupported_MoveUp_FirstTile() {
        setupForCustomTileTests();
        when(mTileDragDelegate.isFirstDraggableTile(mTileView)).thenReturn(true);
        assertFalse(mDelegate.isItemSupported(ContextMenuItemId.MOVE_UP));
    }

    @Test
    public void testIsItemSupported_MoveUp_NotFirstTile() {
        setupForCustomTileTests();
        when(mTileDragDelegate.isFirstDraggableTile(mTileView)).thenReturn(false);
        assertTrue(mDelegate.isItemSupported(ContextMenuItemId.MOVE_UP));
    }

    @Test
    public void testIsItemSupported_MoveDown_LastTile() {
        setupForCustomTileTests();
        when(mTileDragDelegate.isLastDraggableTile(mTileView)).thenReturn(true);
        assertFalse(mDelegate.isItemSupported(ContextMenuItemId.MOVE_DOWN));
    }

    @Test
    public void testIsItemSupported_MoveDown_NotLastTile() {
        setupForCustomTileTests();
        when(mTileDragDelegate.isLastDraggableTile(mTileView)).thenReturn(false);
        assertTrue(mDelegate.isItemSupported(ContextMenuItemId.MOVE_DOWN));
    }

    @Test
    public void testMoveItemUp() {
        setupForCustomTileTests();
        mDelegate.moveItemUp();
        verify(mTileDragDelegate).swapTiles(mTileView, -1, mDelegate);
    }

    @Test
    public void testMoveItemDown() {
        setupForCustomTileTests();
        mDelegate.moveItemDown();
        verify(mTileDragDelegate).swapTiles(mTileView, 1, mDelegate);
    }

    @Test
    public void testIsItemSupported_AiMode() {
        setupForAiModeTileTests();

        assertTrue(mDelegate.isItemSupported(ContextMenuItemId.OPEN_IN_NEW_TAB));
        assertTrue(mDelegate.isItemSupported(ContextMenuItemId.OPEN_IN_NEW_TAB_IN_GROUP));
        assertTrue(mDelegate.isItemSupported(ContextMenuItemId.OPEN_IN_NEW_WINDOW));
        assertTrue(mDelegate.isItemSupported(ContextMenuItemId.OPEN_IN_OTHER_WINDOW));
        assertTrue(mDelegate.isItemSupported(ContextMenuItemId.REMOVE));

        assertFalse(mDelegate.isItemSupported(ContextMenuItemId.SAVE_FOR_OFFLINE));
        assertFalse(mDelegate.isItemSupported(ContextMenuItemId.PIN_THIS_SHORTCUT));
        assertFalse(mDelegate.isItemSupported(ContextMenuItemId.EDIT_SHORTCUT));
        assertFalse(mDelegate.isItemSupported(ContextMenuItemId.UNPIN));

        when(mTileDragDelegate.isFirstDraggableTile(mTileView)).thenReturn(true);
        assertFalse(mDelegate.isItemSupported(ContextMenuItemId.MOVE_UP));
        when(mTileDragDelegate.isFirstDraggableTile(mTileView)).thenReturn(false);
        assertTrue(mDelegate.isItemSupported(ContextMenuItemId.MOVE_UP));

        when(mTileDragDelegate.isLastDraggableTile(mTileView)).thenReturn(true);
        assertFalse(mDelegate.isItemSupported(ContextMenuItemId.MOVE_DOWN));
        when(mTileDragDelegate.isLastDraggableTile(mTileView)).thenReturn(false);
        assertTrue(mDelegate.isItemSupported(ContextMenuItemId.MOVE_DOWN));
    }

    @Test
    public void testRemoveItem_AiMode() {
        setupForAiModeTileTests();
        Runnable onRemoveRunnable = mock(Runnable.class);
        mDelegate.setOnRemoveRunnable(onRemoveRunnable);

        mDelegate.removeItem();

        verify(onRemoveRunnable, never()).run();
        verify(mCustomTileModificationDelegate).remove(mData);
        verify(mTileGroupDelegate, never()).removeMostVisitedItem(any());
    }
}
