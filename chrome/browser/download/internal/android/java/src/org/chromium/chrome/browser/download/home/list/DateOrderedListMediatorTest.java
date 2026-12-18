// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download.home.list;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.Intent;
import android.graphics.Bitmap;
import android.net.Uri;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.Callback;
import org.chromium.base.DiscardableReferencePool;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.download.home.DownloadManagerUiConfig;
import org.chromium.chrome.browser.download.home.FaviconProvider;
import org.chromium.chrome.browser.download.home.filter.Filters.FilterType;
import org.chromium.chrome.browser.download.home.list.DateOrderedListCoordinator.DeleteController;
import org.chromium.chrome.browser.download.home.list.DateOrderedListMediator.RenameCallback;
import org.chromium.chrome.browser.download.home.list.DateOrderedListMediator.RenameController;
import org.chromium.chrome.browser.download.home.list.DateOrderedListMediator.ShareController;
import org.chromium.chrome.browser.download.home.list.ListItem.OfflineItemListItem;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler.BackPressResult;
import org.chromium.components.browser_ui.widget.selectable_list.SelectionDelegate;
import org.chromium.components.download.DownloadDangerType;
import org.chromium.components.offline_items_collection.ContentId;
import org.chromium.components.offline_items_collection.LaunchLocation;
import org.chromium.components.offline_items_collection.OfflineContentProvider;
import org.chromium.components.offline_items_collection.OfflineItem;
import org.chromium.components.offline_items_collection.OfflineItemFilter;
import org.chromium.components.offline_items_collection.OfflineItemShareInfo;
import org.chromium.components.offline_items_collection.OfflineItemState;
import org.chromium.components.offline_items_collection.OfflineItemVisuals;
import org.chromium.components.offline_items_collection.OpenParams;
import org.chromium.components.offline_items_collection.ShareCallback;
import org.chromium.components.offline_items_collection.VisualsCallback;

import java.util.ArrayList;
import java.util.List;
import java.util.Set;

/** Unit tests for {@link DateOrderedListMediator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class DateOrderedListMediatorTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private Profile mProfile;
    @Mock private OfflineContentProvider mProvider;
    @Mock private FaviconProvider mFaviconProvider;
    @Mock private ShareController mShareController;
    @Mock private DeleteController mDeleteController;
    @Mock private RenameController mRenameController;
    @Mock private Callback<OfflineItem> mOpenWithHandler;
    @Mock private DateOrderedListMediator.WarningBypassDialogController mWarningBypassController;
    @Mock private DateOrderedListCoordinator.DateOrderedListObserver mListObserver;
    @Mock private Callback<Bitmap> mFaviconCallback;
    @Mock private VisualsCallback mVisualsCallback;
    @Captor private ArgumentCaptor<Callback<Bitmap>> mFaviconCaptor;

    private SelectionDelegate<ListItem> mSelectionDelegate;
    private ListItemModel mModel;
    private DateOrderedListMediator mMediator;
    private OfflineContentProvider.Observer mProviderObserver;
    private boolean mDestroyed;

    @Before
    @SuppressWarnings("unchecked")
    public void setUp() {
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        mSelectionDelegate = new SelectionDelegate<>();
        mModel = new ListItemModel();
        DownloadManagerUiConfig config = new DownloadManagerUiConfig.Builder().build();

        mMediator =
                new DateOrderedListMediator(
                        mProfile,
                        mProvider,
                        mFaviconProvider,
                        mShareController,
                        mDeleteController,
                        mRenameController,
                        mOpenWithHandler,
                        mWarningBypassController,
                        mSelectionDelegate,
                        config,
                        mListObserver,
                        mModel,
                        new DiscardableReferencePool());

        ArgumentCaptor<OfflineContentProvider.Observer> observerCaptor =
                ArgumentCaptor.forClass(OfflineContentProvider.Observer.class);
        verify(mProvider).addObserver(observerCaptor.capture());
        mProviderObserver = observerCaptor.getValue();

        ArgumentCaptor<Callback<ArrayList<OfflineItem>>> getAllCaptor =
                ArgumentCaptor.forClass(Callback.class);
        verify(mProvider).getAllItems(getAllCaptor.capture());
        getAllCaptor.getValue().onResult(new ArrayList<>());
        ShadowLooper.idleMainLooper();
    }

    @After
    public void tearDown() {
        if (!mDestroyed) mMediator.destroy();
    }

    @Test
    public void testSelectionAndBackPress() {
        OfflineItem item = createItem("1", "alpha.mp4", OfflineItemFilter.VIDEO);
        mProviderObserver.onItemsAdded(List.of(item));
        OfflineItemListItem listItem = findListItem(item);

        assertFalse(mMediator.getHandleBackPressChangedSupplier().get());
        assertFalse(mModel.getProperties().get(ListProperties.SELECTION_MODE_ACTIVE));
        assertFalse(mMediator.onBackPressed());

        mModel.getProperties().get(ListProperties.CALLBACK_SELECTION).onResult(listItem);
        assertTrue(listItem.selected);
        assertTrue(listItem.showSelectedAnimation);
        assertTrue(mModel.getProperties().get(ListProperties.SELECTION_MODE_ACTIVE));
        assertTrue(mMediator.getHandleBackPressChangedSupplier().get());

        assertEquals(BackPressResult.SUCCESS, mMediator.handleBackPress());
        assertFalse(listItem.selected);
        assertFalse(mModel.getProperties().get(ListProperties.SELECTION_MODE_ACTIVE));
        assertFalse(mMediator.getHandleBackPressChangedSupplier().get());
    }

    @Test
    public void testOpenPauseResumeCancelAndOpenWithCallbacks() {
        OfflineItem item = createItem("1", "doc.pdf", OfflineItemFilter.DOCUMENT);

        mModel.getProperties().get(ListProperties.CALLBACK_OPEN).onResult(item);
        ArgumentCaptor<OpenParams> openParamsCaptor = ArgumentCaptor.forClass(OpenParams.class);
        verify(mProvider).openItem(openParamsCaptor.capture(), eq(item.id));
        assertEquals(LaunchLocation.DOWNLOAD_HOME, openParamsCaptor.getValue().location);
        assertFalse(openParamsCaptor.getValue().openInIncognito);

        mModel.getProperties().get(ListProperties.CALLBACK_PAUSE).onResult(item);
        verify(mProvider).pauseDownload(item.id);

        mModel.getProperties().get(ListProperties.CALLBACK_RESUME).onResult(item);
        verify(mProvider).resumeDownload(item.id);

        mModel.getProperties().get(ListProperties.CALLBACK_CANCEL).onResult(item);
        verify(mProvider).cancelDownload(item.id);

        mModel.getProperties().get(ListProperties.CALLBACK_OPEN_WITH).onResult(item);
        verify(mOpenWithHandler).onResult(item);
    }

    @Test
    @SuppressWarnings("unchecked")
    public void testWarningBypassDialogAndDangerousOpen() {
        OfflineItem safeItem = createItem("1", "safe.bin", OfflineItemFilter.OTHER);
        mModel.getProperties()
                .get(ListProperties.CALLBACK_SHOW_WARNING_BYPASS_DIALOG)
                .onResult(safeItem);
        verify(mWarningBypassController, never()).showWarningBypassDialog(any(), any());

        OfflineItem dangerous = createItem("2", "bad.apk", OfflineItemFilter.OTHER);
        dangerous.dangerType = DownloadDangerType.DANGEROUS_CONTENT;
        mModel.getProperties().get(ListProperties.CALLBACK_OPEN).onResult(dangerous);
        verify(mProvider, never()).openItem(any(), eq(dangerous.id));

        ArgumentCaptor<Callback<Boolean>> bypassCaptor = ArgumentCaptor.forClass(Callback.class);
        verify(mWarningBypassController)
                .showWarningBypassDialog(eq("bad.apk"), bypassCaptor.capture());

        bypassCaptor.getValue().onResult(false);
        verify(mProvider, never()).validateDangerousDownload(dangerous.id);

        bypassCaptor.getValue().onResult(true);
        verify(mProvider).validateDangerousDownload(dangerous.id);
    }

    @Test
    public void testRenameCallback() {
        OfflineItem item = createItem("1", "old.txt", OfflineItemFilter.DOCUMENT);
        mModel.getProperties().get(ListProperties.CALLBACK_RENAME).onResult(item);

        ArgumentCaptor<RenameCallback> captor = ArgumentCaptor.forClass(RenameCallback.class);
        verify(mRenameController).rename(eq("old.txt"), captor.capture());

        Callback<Integer> resultCallback = result -> {};
        captor.getValue().tryToRename("new.txt", resultCallback);
        verify(mProvider).renameItem(item.id, "new.txt", resultCallback);
    }

    @Test
    @SuppressWarnings("unchecked")
    public void testDeleteSingleUndoAndDeleteSelected() {
        OfflineItem item = createItem("1", "file.pdf", OfflineItemFilter.DOCUMENT);
        mProviderObserver.onItemsAdded(List.of(item));

        mModel.getProperties().get(ListProperties.CALLBACK_REMOVE).onResult(item);
        assertTrue(mMediator.getEmptySource().getItems().isEmpty());

        ArgumentCaptor<Callback<Boolean>> canDeleteCaptor = ArgumentCaptor.forClass(Callback.class);
        verify(mDeleteController).canDelete(eq(List.of(item)), canDeleteCaptor.capture());
        canDeleteCaptor.getValue().onResult(false);
        verify(mProvider, never()).removeItem(item.id);
        assertEquals(1, mMediator.getEmptySource().getItems().size());

        OfflineItem item2 = createItem("2", "notes.pdf", OfflineItemFilter.DOCUMENT);
        mProviderObserver.onItemsAdded(List.of(item2));
        mSelectionDelegate.toggleSelectionForItem(findListItem(item));
        mSelectionDelegate.toggleSelectionForItem(findListItem(item2));
        assertEquals(2, mMediator.deleteSelectedItems());
        assertFalse(mSelectionDelegate.isSelectionEnabled());

        ArgumentCaptor<List<OfflineItem>> deleteItemsCaptor = ArgumentCaptor.forClass(List.class);
        verify(mDeleteController, times(2))
                .canDelete(deleteItemsCaptor.capture(), canDeleteCaptor.capture());
        assertEquals(2, deleteItemsCaptor.getValue().size());
        assertEquals(Set.of(item, item2), Set.copyOf(deleteItemsCaptor.getValue()));
        canDeleteCaptor.getValue().onResult(true);
        verify(mProvider).removeItem(item.id);
        verify(mProvider).removeItem(item2.id);
    }

    @Test
    public void testShareSingleAndShareSelected() {
        OfflineItem item = createItem("1", "pic.png", OfflineItemFilter.IMAGE);
        item.mimeType = "image/png";
        mProviderObserver.onItemsAdded(List.of(item));

        mModel.getProperties().get(ListProperties.CALLBACK_SHARE).onResult(item);
        ArgumentCaptor<ShareCallback> shareCaptor = ArgumentCaptor.forClass(ShareCallback.class);
        verify(mProvider).getShareInfoForItem(eq(item.id), shareCaptor.capture());

        OfflineItemShareInfo info = new OfflineItemShareInfo();
        info.uri = Uri.parse("content://downloads/1");
        shareCaptor.getValue().onShareInfoAvailable(item.id, info);
        verify(mShareController).share(any(Intent.class));

        OfflineItem item2 = createItem("2", "pic2.png", OfflineItemFilter.IMAGE);
        item2.mimeType = "image/png";
        mProviderObserver.onItemsAdded(List.of(item2));

        mSelectionDelegate.toggleSelectionForItem(findListItem(item));
        mSelectionDelegate.toggleSelectionForItem(findListItem(item2));
        assertEquals(2, mMediator.shareSelectedItems());
        assertFalse(mSelectionDelegate.isSelectionEnabled());

        ArgumentCaptor<ShareCallback> shareCaptor2 = ArgumentCaptor.forClass(ShareCallback.class);
        verify(mProvider, times(2)).getShareInfoForItem(eq(item.id), shareCaptor.capture());
        verify(mProvider).getShareInfoForItem(eq(item2.id), shareCaptor2.capture());

        shareCaptor.getValue().onShareInfoAvailable(item.id, info);
        verify(mShareController, times(1)).share(any(Intent.class));

        OfflineItemShareInfo info2 = new OfflineItemShareInfo();
        info2.uri = Uri.parse("content://downloads/2");
        shareCaptor2.getValue().onShareInfoAvailable(item2.id, info2);
        verify(mShareController, times(2)).share(any(Intent.class));
    }

    @Test
    public void testFiltersEmptyStateAndAnimations() {
        verify(mListObserver).onEmptyStateChanged(true);

        OfflineItem video = createItem("1", "alpha.mp4", OfflineItemFilter.VIDEO);
        OfflineItem doc = createItem("2", "beta.pdf", OfflineItemFilter.DOCUMENT);
        mProviderObserver.onItemsAdded(List.of(video, doc));
        verify(mListObserver).onEmptyStateChanged(false);

        mMediator.onFilterTypeSelected(FilterType.VIDEOS);
        assertFalse(mModel.getProperties().get(ListProperties.ENABLE_ITEM_ANIMATIONS));
        assertEquals(1, mMediator.getEmptySource().getItems().size());
        assertTrue(mMediator.getEmptySource().getItems().contains(video));
        ShadowLooper.idleMainLooper();
        assertTrue(mModel.getProperties().get(ListProperties.ENABLE_ITEM_ANIMATIONS));

        mMediator.onFilterTypeSelected(FilterType.NONE);
        ShadowLooper.idleMainLooper();
        assertTrue(mModel.getProperties().get(ListProperties.ENABLE_ITEM_ANIMATIONS));
        mSelectionDelegate.toggleSelectionForItem(findListItem(video));
        mMediator.onFilterStringChanged("beta");
        assertFalse(mSelectionDelegate.isSelectionEnabled());
        assertFalse(mModel.getProperties().get(ListProperties.ENABLE_ITEM_ANIMATIONS));
        assertEquals(1, mMediator.getFilterSource().getItems().size());
        assertTrue(mMediator.getFilterSource().getItems().contains(doc));
        ShadowLooper.idleMainLooper();
        assertTrue(mModel.getProperties().get(ListProperties.ENABLE_ITEM_ANIMATIONS));
    }

    @Test
    public void testFaviconVisualsAndDestroy() {
        Bitmap bitmap = Bitmap.createBitmap(4, 4, Bitmap.Config.ARGB_8888);
        mModel.getProperties()
                .get(ListProperties.PROVIDER_FAVICON)
                .getFavicon("https://example.com", 16, mFaviconCallback);
        verify(mFaviconProvider)
                .getFavicon(eq("https://example.com"), eq(16), mFaviconCaptor.capture());
        mFaviconCaptor.getValue().onResult(bitmap);
        verify(mFaviconCallback).onResult(bitmap);

        OfflineItem item = createItem("1", "doc.pdf", OfflineItemFilter.DOCUMENT);
        Runnable cancel =
                mModel.getProperties()
                        .get(ListProperties.PROVIDER_VISUALS)
                        .getVisuals(item, 0, 0, mVisualsCallback);
        assertNotNull(cancel);
        ShadowLooper.idleMainLooper();
        verify(mVisualsCallback).onVisualsAvailable(item.id, null);

        OfflineItem imageItem = createItem("2", "pic.png", OfflineItemFilter.IMAGE);
        mModel.getProperties()
                .get(ListProperties.PROVIDER_VISUALS)
                .getVisuals(imageItem, 16, 16, mVisualsCallback);
        ShadowLooper.idleMainLooper();
        ArgumentCaptor<VisualsCallback> visualsCaptor =
                ArgumentCaptor.forClass(VisualsCallback.class);
        verify(mProvider).getVisualsForItem(eq(imageItem.id), visualsCaptor.capture());

        OfflineItemVisuals visuals = new OfflineItemVisuals();
        visuals.icon = bitmap;
        visualsCaptor.getValue().onVisualsAvailable(imageItem.id, visuals);
        ArgumentCaptor<OfflineItemVisuals> receivedVisualsCaptor =
                ArgumentCaptor.forClass(OfflineItemVisuals.class);
        verify(mVisualsCallback)
                .onVisualsAvailable(eq(imageItem.id), receivedVisualsCaptor.capture());
        assertEquals(bitmap, receivedVisualsCaptor.getValue().icon);

        OfflineItem cancelledImage = createItem("3", "pic2.png", OfflineItemFilter.IMAGE);
        Runnable cancelImage =
                mModel.getProperties()
                        .get(ListProperties.PROVIDER_VISUALS)
                        .getVisuals(cancelledImage, 16, 16, mVisualsCallback);
        cancelImage.run();
        ShadowLooper.idleMainLooper();
        verify(mProvider, never()).getVisualsForItem(eq(cancelledImage.id), any());

        mMediator.destroy();
        mDestroyed = true;
        verify(mProvider).removeObserver(mProviderObserver);
        verify(mFaviconProvider).destroy();
    }

    private OfflineItemListItem findListItem(OfflineItem target) {
        for (int i = 0; i < mModel.size(); i++) {
            ListItem item = mModel.get(i);
            if (item instanceof OfflineItemListItem listItem && listItem.item.equals(target)) {
                return listItem;
            }
        }
        throw new AssertionError("OfflineItem not found in model: " + target.id);
    }

    private static OfflineItem createItem(String id, String title, @OfflineItemFilter int filter) {
        OfflineItem item = new OfflineItem();
        item.id = new ContentId("ns", id);
        item.title = title;
        item.filter = filter;
        item.state = OfflineItemState.COMPLETE;
        item.creationTimeMs = 1_000_000L;
        return item;
    }
}
