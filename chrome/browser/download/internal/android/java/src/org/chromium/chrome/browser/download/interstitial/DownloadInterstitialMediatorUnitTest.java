// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download.interstitial;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.isA;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doNothing;
import static org.mockito.Mockito.doThrow;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.verify;

import static org.chromium.chrome.browser.download.interstitial.DownloadInterstitialProperties.DOWNLOAD_ITEM;
import static org.chromium.chrome.browser.download.interstitial.DownloadInterstitialProperties.STATE;

import android.content.ActivityNotFoundException;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.view.ContextThemeWrapper;
import android.view.View;
import android.widget.EditText;
import android.widget.FrameLayout;

import androidx.activity.ComponentDialog;
import androidx.test.core.app.ApplicationProvider;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.shadows.ShadowLog;
import org.robolectric.util.ReflectionHelpers;

import org.chromium.base.Callback;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.download.home.StubbedOfflineContentProvider;
import org.chromium.chrome.browser.download.home.list.ListItem;
import org.chromium.chrome.browser.download.home.list.ListProperties;
import org.chromium.chrome.browser.download.home.list.holder.GenericViewHolder;
import org.chromium.chrome.browser.download.home.rename.RenameUtils;
import org.chromium.chrome.browser.download.internal.R;
import org.chromium.chrome.browser.ui.messages.snackbar.Snackbar;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.components.offline_items_collection.ContentId;
import org.chromium.components.offline_items_collection.OfflineItem;
import org.chromium.components.offline_items_collection.OfflineItemProgressUnit;
import org.chromium.components.offline_items_collection.OfflineItemShareInfo;
import org.chromium.components.offline_items_collection.OfflineItemState;
import org.chromium.components.offline_items_collection.OpenParams;
import org.chromium.components.offline_items_collection.RenameResult;
import org.chromium.components.offline_items_collection.ShareCallback;
import org.chromium.ui.base.MimeTypeUtils;
import org.chromium.ui.listmenu.BasicListMenu;
import org.chromium.ui.listmenu.ListMenuItemProperties;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManager.DialogName;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogType;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modelutil.MVCListAdapter;
import org.chromium.ui.modelutil.ModelListAdapter;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.test.util.modaldialog.FakeModalDialogManager;
import org.chromium.url.JUnitTestGURLs;

/**
 * Unit tests for the {@link DownloadInterstitialMediator}. Modifies the page state through the
 * {@link PropertyModel} and observes changes to the mediator/model.
 */
@RunWith(BaseRobolectricTestRunner.class)
public class DownloadInterstitialMediatorUnitTest {
    private static final String DOWNLOAD_BUTTON_TEXT = "Download";
    private static final String CANCEL_BUTTON_TEXT = "Cancel";
    private static final String RESUME_BUTTON_TEXT = "Resume";
    private static final String OPEN_BUTTON_TEXT = "Open";
    private static final String DELETE_BUTTON_TEXT = "Delete";

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock private SnackbarManager mSnackbarManager;

    private final TestOfflineContentProvider mProvider = new TestOfflineContentProvider();
    private FakeModalDialogManager mModalDialogManager;
    private DownloadInterstitialMediator mMediator;
    private PropertyModel mModel;
    private OfflineItem mItem0;

    private boolean mSnackbarShown;

    @Before
    public void before() {
        mSnackbarShown = false;
        doAnswer((invocation) -> mSnackbarShown = true)
                .when(mSnackbarManager)
                .showSnackbar(isA(Snackbar.class));
        mModalDialogManager = new FakeModalDialogManager(ModalDialogType.APP);
        mItem0 = createOfflineItem("item0");
        mModel = new PropertyModel.Builder(DownloadInterstitialProperties.ALL_KEYS).build();
        // Set the initial button texts. This is usually done in DownloadInterstitialView.
        mModel.set(DownloadInterstitialProperties.PRIMARY_BUTTON_TEXT, "");
        mModel.set(DownloadInterstitialProperties.SECONDARY_BUTTON_TEXT, CANCEL_BUTTON_TEXT);
        mModel.set(DownloadInterstitialProperties.RELOAD_TAB, this::reloadTab);
        mProvider.addItem(mItem0);
        mMediator =
                new DownloadInterstitialMediator(
                        ApplicationProvider::getApplicationContext,
                        mModel,
                        mItem0.originalUrl.getSpec(),
                        mProvider,
                        mSnackbarManager,
                        mModalDialogManager);
        // Increment progress to trigger onItemUpdated method for OfflineContentProvider observers.
        // This attaches the OfflineItem to the mediator.
        mProvider.incrementProgress(mItem0.id);
    }

    @Test
    public void testItemIsAttached() {
        assertEquals(mItem0, mModel.get(DOWNLOAD_ITEM));
    }

    @Test
    public void testSecondDownloadNotAttached() {
        OfflineItem item1 = createOfflineItem("item1");
        item1.originalUrl = JUnitTestGURLs.URL_1;
        mProvider.addItem(item1);
        mProvider.incrementProgress(item1.id);
        assertEquals(mItem0, mModel.get(DOWNLOAD_ITEM));
    }

    @Test
    public void testInProgressDownloadNotAttached() {
        OfflineItem item1 = createOfflineItem("item1");
        item1.originalUrl = JUnitTestGURLs.URL_1;
        // Remove observer so that the mediator can attach its own observer.
        mProvider.setObserver(null);
        mModel.set(DOWNLOAD_ITEM, null);
        mMediator =
                new DownloadInterstitialMediator(
                        ApplicationProvider::getApplicationContext,
                        mModel,
                        item1.originalUrl.getSpec(),
                        mProvider,
                        mSnackbarManager,
                        mModalDialogManager);
        mProvider.incrementProgress(mItem0.id);
        mProvider.addItem(item1);
        mProvider.incrementProgress(item1.id);
        assertEquals(item1.id.id, mModel.get(DOWNLOAD_ITEM).id.id);
    }

    @Test
    public void testInProgressItemIsCancelled() {
        assertEquals(OfflineItemState.IN_PROGRESS, mModel.get(DOWNLOAD_ITEM).state);
        clickButtonWithText(CANCEL_BUTTON_TEXT);

        assertEquals(DownloadInterstitialProperties.State.CANCELLED, mModel.get(STATE));
        assertNotEquals(OfflineItemState.IN_PROGRESS, mModel.get(DOWNLOAD_ITEM).state);
    }

    @Test
    public void testInProgressReDownload() {
        assertEquals(OfflineItemState.IN_PROGRESS, mModel.get(DOWNLOAD_ITEM).state);
        clickButtonWithText(CANCEL_BUTTON_TEXT);
        clickButtonWithText(DOWNLOAD_BUTTON_TEXT);

        assertEquals(DownloadInterstitialProperties.State.PENDING, mModel.get(STATE));
        // Increment the reloaded item to move to in progress state.
        mProvider.incrementProgress(new ContentId("test", "reloaded-item"));

        assertEquals(DownloadInterstitialProperties.State.IN_PROGRESS, mModel.get(STATE));
        assertEquals(OfflineItemState.IN_PROGRESS, mModel.get(DOWNLOAD_ITEM).state);
    }

    @Test
    public void testInProgressPauseDownload() {
        assertEquals(OfflineItemState.IN_PROGRESS, mModel.get(DOWNLOAD_ITEM).state);
        mModel.get(ListProperties.CALLBACK_PAUSE).onResult(mModel.get(DOWNLOAD_ITEM));

        assertEquals(DownloadInterstitialProperties.State.PAUSED, mModel.get(STATE));
        assertEquals(OfflineItemState.PAUSED, mModel.get(DOWNLOAD_ITEM).state);
    }

    @Test
    public void testInProgressResumeDownload() {
        assertEquals(OfflineItemState.IN_PROGRESS, mModel.get(DOWNLOAD_ITEM).state);
        mModel.get(ListProperties.CALLBACK_PAUSE).onResult(mModel.get(DOWNLOAD_ITEM));
        clickButtonWithText(RESUME_BUTTON_TEXT);

        assertEquals(DownloadInterstitialProperties.State.IN_PROGRESS, mModel.get(STATE));
        assertEquals(OfflineItemState.IN_PROGRESS, mModel.get(DOWNLOAD_ITEM).state);
    }

    @Test
    public void testCancelledDownloadIsDeletedImmediately() {
        assertEquals(OfflineItemState.IN_PROGRESS, mModel.get(DOWNLOAD_ITEM).state);
        clickButtonWithText(CANCEL_BUTTON_TEXT);

        assertFalse(mProvider.getItems().contains(mModel.get(DOWNLOAD_ITEM)));
    }

    @Test
    public void testOpenDownload() {
        mProvider.completeDownload(mModel.get(DOWNLOAD_ITEM).id);
        assertEquals(OfflineItemState.COMPLETE, mModel.get(DOWNLOAD_ITEM).state);
        clickButtonWithText(OPEN_BUTTON_TEXT);

        assertEquals(mModel.get(DOWNLOAD_ITEM).id, mProvider.mLastOpenedDownload);
    }

    @Test
    public void testDeleteDownload() {
        mProvider.completeDownload(mModel.get(DOWNLOAD_ITEM).id);
        assertEquals(OfflineItemState.COMPLETE, mModel.get(DOWNLOAD_ITEM).state);
        clickButtonWithText(DELETE_BUTTON_TEXT);
        mModalDialogManager.clickPositiveButton();

        assertTrue(mSnackbarShown);
        assertEquals(DownloadInterstitialProperties.State.CANCELLED, mModel.get(STATE));
    }

    @Test
    public void testCancelDeleteDialogKeepsDownload() {
        mProvider.completeDownload(mModel.get(DOWNLOAD_ITEM).id);
        assertEquals(OfflineItemState.COMPLETE, mModel.get(DOWNLOAD_ITEM).state);
        clickButtonWithText(DELETE_BUTTON_TEXT);
        mModalDialogManager.clickNegativeButton();

        assertEquals(DownloadInterstitialProperties.State.SUCCESSFUL, mModel.get(STATE));
    }

    @Test
    public void testReDownloadDeletedDownload() {
        mProvider.completeDownload(mModel.get(DOWNLOAD_ITEM).id);
        assertEquals(OfflineItemState.COMPLETE, mModel.get(DOWNLOAD_ITEM).state);
        clickButtonWithText(DELETE_BUTTON_TEXT);
        mModalDialogManager.clickPositiveButton();
        clickButtonWithText(DOWNLOAD_BUTTON_TEXT);

        assertEquals(DownloadInterstitialProperties.State.PENDING, mModel.get(STATE));
        // Increment the reloaded item to move to in progress state.
        mProvider.incrementProgress(new ContentId("test", "reloaded-item"));
        assertEquals(DownloadInterstitialProperties.State.IN_PROGRESS, mModel.get(STATE));

        assertEquals(1, mProvider.getItems().size());
        assertTrue(mProvider.getItems().contains(mModel.get(DOWNLOAD_ITEM)));
    }

    @Test
    public void testDeletedDownloadIsRemovedImmediately() {
        mProvider.completeDownload(mModel.get(DOWNLOAD_ITEM).id);
        assertEquals(OfflineItemState.COMPLETE, mModel.get(DOWNLOAD_ITEM).state);
        clickButtonWithText(DELETE_BUTTON_TEXT);
        mModalDialogManager.clickPositiveButton();

        assertFalse(mProvider.getItems().contains(mModel.get(DOWNLOAD_ITEM)));
    }

    @Test
    public void testCompletedPdfMenuDoesNotContainOpenWith() {
        mItem0.mimeType = MimeTypeUtils.PDF_MIME_TYPE;
        mProvider.completeDownload(mItem0.id);

        Context context =
                new ContextThemeWrapper(
                        ApplicationProvider.getApplicationContext(),
                        R.style.Theme_BrowserUI_DayNight);
        GenericViewHolder holder = GenericViewHolder.create(new FrameLayout(context));
        holder.bind(mModel, new ListItem.OfflineItemListItem(mModel.get(DOWNLOAD_ITEM)));

        BasicListMenu menu = (BasicListMenu) holder.getListMenu();
        ModelListAdapter adapter = menu.getContentAdapter();
        for (int i = 0; i < adapter.getCount(); i++) {
            MVCListAdapter.ListItem menuItem = (MVCListAdapter.ListItem) adapter.getItem(i);
            assertNotEquals(
                    R.string.menu_open_with, menuItem.model.get(ListMenuItemProperties.TITLE_ID));
        }
    }

    @Test
    public void testOnItemUpdated_ignoresNullOriginalUrlBeforeAttach() {
        mMediator.destroy();
        mModel.set(DOWNLOAD_ITEM, null);
        mMediator =
                createMediator(
                        ApplicationProvider.getApplicationContext(),
                        mSnackbarManager,
                        mModalDialogManager);

        OfflineItem itemWithoutUrl = createOfflineItem("no-url");
        itemWithoutUrl.originalUrl = null;
        mProvider.addItem(itemWithoutUrl);
        mProvider.updateState(itemWithoutUrl.id, OfflineItemState.IN_PROGRESS);

        assertNull(mModel.get(DOWNLOAD_ITEM));
    }

    @Test
    public void testOnItemUpdated_pendingStateMapsToInProgress() {
        mMediator.destroy();
        mModel.set(DOWNLOAD_ITEM, null);
        mModel.set(STATE, DownloadInterstitialProperties.State.PENDING);
        mModel.set(DownloadInterstitialProperties.PENDING_MESSAGE_IS_VISIBLE, true);
        mMediator =
                createMediator(
                        ApplicationProvider.getApplicationContext(),
                        mSnackbarManager,
                        mModalDialogManager);

        mProvider.updateState(mItem0.id, OfflineItemState.PENDING);

        assertEquals(DownloadInterstitialProperties.State.IN_PROGRESS, mModel.get(STATE));
        assertFalse(mModel.get(DownloadInterstitialProperties.PENDING_MESSAGE_IS_VISIBLE));
    }

    @Test
    public void testOnItemUpdated_errorAndCancelledStatesTransitionToCancelled() {
        int[] terminalStates = {
            OfflineItemState.FAILED, OfflineItemState.INTERRUPTED, OfflineItemState.CANCELLED
        };
        for (int itemState : terminalStates) {
            mProvider.updateState(mItem0.id, OfflineItemState.IN_PROGRESS);
            assertEquals(DownloadInterstitialProperties.State.IN_PROGRESS, mModel.get(STATE));

            mProvider.updateState(mItem0.id, itemState);

            assertEquals(DownloadInterstitialProperties.State.CANCELLED, mModel.get(STATE));
            assertEquals(
                    DOWNLOAD_BUTTON_TEXT,
                    mModel.get(DownloadInterstitialProperties.PRIMARY_BUTTON_TEXT));
            assertTrue(mModel.get(DownloadInterstitialProperties.PRIMARY_BUTTON_IS_VISIBLE));
            assertFalse(mModel.get(DownloadInterstitialProperties.SECONDARY_BUTTON_IS_VISIBLE));
        }
    }

    @Test
    public void testOnItemUpdated_completeIgnoredWhenAlreadyCancelled() {
        mProvider.updateState(mItem0.id, OfflineItemState.CANCELLED);
        assertEquals(DownloadInterstitialProperties.State.CANCELLED, mModel.get(STATE));

        mProvider.completeDownload(mItem0.id);

        assertEquals(DownloadInterstitialProperties.State.CANCELLED, mModel.get(STATE));
    }

    @Test
    public void testShareItem_startsChooserIntent() {
        Context context = spy(ApplicationProvider.getApplicationContext());
        doNothing().when(context).startActivity(any(Intent.class));
        mMediator.destroy();
        mMediator = createMediator(context, mSnackbarManager, mModalDialogManager);

        OfflineItemShareInfo shareInfo = new OfflineItemShareInfo();
        shareInfo.uri = Uri.parse("content://downloads/test");
        mProvider.mShareInfo = shareInfo;

        mModel.get(ListProperties.CALLBACK_SHARE).onResult(mItem0);

        ArgumentCaptor<Intent> intentCaptor = ArgumentCaptor.forClass(Intent.class);
        verify(context).startActivity(intentCaptor.capture());
        Intent chooserIntent = intentCaptor.getValue();
        assertEquals(Intent.ACTION_CHOOSER, chooserIntent.getAction());
        Intent targetIntent = chooserIntent.getParcelableExtra(Intent.EXTRA_INTENT);
        assertNotNull(targetIntent);
        assertEquals(Intent.ACTION_SEND, targetIntent.getAction());
        assertEquals(shareInfo.uri, targetIntent.getParcelableExtra(Intent.EXTRA_STREAM));
    }

    @Test
    public void testShareItem_nullIntentDoesNotStartActivity() {
        Context context = spy(ApplicationProvider.getApplicationContext());
        mMediator.destroy();
        mMediator = createMediator(context, mSnackbarManager, mModalDialogManager);
        mItem0.url = null;
        mProvider.mShareInfo = null;

        mModel.get(ListProperties.CALLBACK_SHARE).onResult(mItem0);

        verify(context, never()).startActivity(any(Intent.class));
    }

    @Test
    public void testShareItem_activityNotFoundExceptionHandled() {
        Context context = spy(ApplicationProvider.getApplicationContext());
        doThrow(new ActivityNotFoundException()).when(context).startActivity(any(Intent.class));
        mMediator.destroy();
        mMediator = createMediator(context, mSnackbarManager, mModalDialogManager);
        mItem0.url = JUnitTestGURLs.URL_2;
        ShadowLog.reset();

        mModel.get(ListProperties.CALLBACK_SHARE).onResult(mItem0);

        verify(context).startActivity(any(Intent.class));
        assertTrue(
                ShadowLog.getLogsForTag("cr_DownloadInterstitial").stream()
                        .anyMatch(log -> log.msg.contains("Cannot find activity for sharing")));
    }

    @Test
    public void testShareItem_genericExceptionHandled() {
        Context context = spy(ApplicationProvider.getApplicationContext());
        doThrow(new SecurityException("denied")).when(context).startActivity(any(Intent.class));
        mMediator.destroy();
        mMediator = createMediator(context, mSnackbarManager, mModalDialogManager);
        mItem0.url = JUnitTestGURLs.URL_2;
        ShadowLog.reset();

        mModel.get(ListProperties.CALLBACK_SHARE).onResult(mItem0);

        verify(context).startActivity(any(Intent.class));
        assertTrue(
                ShadowLog.getLogsForTag("cr_DownloadInterstitial").stream()
                        .anyMatch(log -> log.msg.contains("Cannot start activity for sharing")));
    }

    @Test
    public void testRenameItem_showsDialogAndRenamesInProvider() {
        RenameUtils.disableNativeForTesting();
        // Reset static flag so other tests in the same junit target still call RenameUtilsJni.
        ResettersForTesting.register(
                () ->
                        ReflectionHelpers.setStaticField(
                                RenameUtils.class, "sIsDisabledNativeForTesting", false));
        Context themedContext =
                new ContextThemeWrapper(
                        ApplicationProvider.getApplicationContext(),
                        R.style.Theme_BrowserUI_DayNight);
        ModalDialogManager modalDialogManager = createRealModalDialogManager();
        mMediator.destroy();
        mMediator = createMediator(themedContext, mSnackbarManager, modalDialogManager);

        mModel.get(ListProperties.CALLBACK_RENAME).onResult(mItem0);

        PropertyModel dialogModel = modalDialogManager.getCurrentDialogForTest();
        assertNotNull(dialogModel);
        View customView = dialogModel.get(ModalDialogProperties.CUSTOM_VIEW);
        EditText fileNameEditText = customView.findViewById(R.id.file_name);
        fileNameEditText.setText("Renamed Item");
        dialogModel
                .get(ModalDialogProperties.CONTROLLER)
                .onClick(dialogModel, ModalDialogProperties.ButtonType.POSITIVE);

        assertEquals(mItem0.id, mProvider.mLastRenamedId);
        assertEquals("Renamed Item", mProvider.mLastRenamedName);
        assertNull(modalDialogManager.getCurrentDialogForTest());
    }

    @Test
    public void testDeleteDownload_withNullSnackbarManager() {
        mMediator.destroy();
        mMediator =
                createMediator(
                        ApplicationProvider.getApplicationContext(),
                        /* snackbarManager= */ null,
                        mModalDialogManager);
        mProvider.completeDownload(mItem0.id);

        clickButtonWithText(DELETE_BUTTON_TEXT);
        mModalDialogManager.clickPositiveButton();

        assertEquals(DownloadInterstitialProperties.State.CANCELLED, mModel.get(STATE));
        assertFalse(mProvider.getItems().contains(mItem0));
    }

    @Test
    public void testSetModalDialogManager_usesUpdatedManager() {
        FakeModalDialogManager newModalDialogManager =
                new FakeModalDialogManager(ModalDialogType.APP);
        mMediator.setModalDialogManager(newModalDialogManager);
        mProvider.completeDownload(mItem0.id);

        clickButtonWithText(DELETE_BUTTON_TEXT);

        assertNull(mModalDialogManager.getShownDialogModel());
        assertNotNull(newModalDialogManager.getShownDialogModel());
        newModalDialogManager.clickPositiveButton();
        assertEquals(DownloadInterstitialProperties.State.CANCELLED, mModel.get(STATE));
    }

    @Test
    public void testOnDialogSuppressed_duplicateDownloadClicksPositive() {
        ModalDialogProperties.Controller controller = mock(ModalDialogProperties.Controller.class);
        PropertyModel dialogModel =
                new PropertyModel.Builder(ModalDialogProperties.ALL_KEYS)
                        .with(ModalDialogProperties.NAME, DialogName.DUPLICATE_DOWNLOAD_DIALOG)
                        .with(ModalDialogProperties.CONTROLLER, controller)
                        .build();
        mModalDialogManager.suspendType(ModalDialogType.APP);

        mModalDialogManager.showDialog(dialogModel, ModalDialogType.APP, /* showAsNext= */ false);

        verify(controller).onClick(dialogModel, ModalDialogProperties.ButtonType.POSITIVE);
    }

    @Test
    public void testOnDialogSuppressed_otherDialogIgnored() {
        ModalDialogProperties.Controller controller = mock(ModalDialogProperties.Controller.class);
        PropertyModel dialogModel =
                new PropertyModel.Builder(ModalDialogProperties.ALL_KEYS)
                        .with(ModalDialogProperties.NAME, DialogName.UNKNOWN)
                        .with(ModalDialogProperties.CONTROLLER, controller)
                        .build();
        mModalDialogManager.suspendType(ModalDialogType.APP);

        mModalDialogManager.showDialog(dialogModel, ModalDialogType.APP, /* showAsNext= */ false);

        verify(controller, never()).onClick(any(), anyInt());
    }

    @Test
    public void testDestroy_removesProviderObserver() {
        assertEquals(DownloadInterstitialProperties.State.IN_PROGRESS, mModel.get(STATE));

        mMediator.destroy();
        mProvider.completeDownload(mItem0.id);

        assertEquals(DownloadInterstitialProperties.State.IN_PROGRESS, mModel.get(STATE));
    }

    private DownloadInterstitialMediator createMediator(
            Context context,
            SnackbarManager snackbarManager,
            ModalDialogManager modalDialogManager) {
        return new DownloadInterstitialMediator(
                () -> context,
                mModel,
                mItem0.originalUrl.getSpec(),
                mProvider,
                snackbarManager,
                modalDialogManager);
    }

    private static ModalDialogManager createRealModalDialogManager() {
        return new ModalDialogManager(
                new ModalDialogManager.Presenter() {
                    @Override
                    protected void addDialogView(
                            PropertyModel model,
                            Callback<ComponentDialog> onDialogCreatedCallback,
                            Callback<View> onDialogShownCallback) {}

                    @Override
                    protected void removeDialogView(PropertyModel model) {}
                },
                ModalDialogType.APP);
    }

    private void clickButtonWithText(String text) {
        if (mModel.get(DownloadInterstitialProperties.PRIMARY_BUTTON_TEXT).equals(text)) {
            mModel.get(DownloadInterstitialProperties.PRIMARY_BUTTON_CALLBACK)
                    .onResult(mModel.get(DOWNLOAD_ITEM));
        } else if (mModel.get(DownloadInterstitialProperties.SECONDARY_BUTTON_TEXT).equals(text)) {
            mModel.get(DownloadInterstitialProperties.SECONDARY_BUTTON_CALLBACK)
                    .onResult(mModel.get(DOWNLOAD_ITEM));
        }
    }

    private void reloadTab() {
        OfflineItem item = createOfflineItem("reloaded-item");
        mProvider.addItem(item);
        mProvider.incrementProgress(item.id);
    }

    private static OfflineItem createOfflineItem(String id) {
        OfflineItem item = new OfflineItem();
        item.id = new ContentId("test", id);
        item.progress = new OfflineItem.Progress(0L, 10L, OfflineItemProgressUnit.BYTES);
        item.state = OfflineItemState.IN_PROGRESS;
        item.title = "Test Item";
        item.description = "Test Description";
        item.originalUrl = JUnitTestGURLs.URL_2;
        return item;
    }

    /**
     * Extends {@link StubbedOfflineContentProvider} to add some logic to some of the no-op methods
     * for testing.
     */
    private static class TestOfflineContentProvider extends StubbedOfflineContentProvider {
        private ContentId mLastOpenedDownload;
        private ContentId mLastRenamedId;
        private String mLastRenamedName;
        private OfflineItemShareInfo mShareInfo;

        /** Updates an item's state and notifies observers. */
        public void updateState(ContentId id, @OfflineItemState int state) {
            findItem(id).state = state;
            notifyObservers(id);
        }

        /** Called to increment the progress of an offline item and notify observers. */
        public void incrementProgress(ContentId id) {
            OfflineItem item = findItem(id);
            item.progress =
                    new OfflineItem.Progress(
                            item.progress.value + 1, item.progress.max, item.progress.unit);
            if (item.progress.value == item.progress.max) {
                item.state = OfflineItemState.COMPLETE;
            }
            notifyObservers(id);
        }

        /**
         * Called to complete the progress of an offline item, update its state and notify
         * observers.
         */
        public void completeDownload(ContentId id) {
            OfflineItem item = findItem(id);
            item.progress =
                    new OfflineItem.Progress(
                            item.progress.max, item.progress.max, item.progress.unit);
            item.state = OfflineItemState.COMPLETE;
            notifyObservers(id);
        }

        @Override
        public void openItem(OpenParams openParams, ContentId id) {
            mLastOpenedDownload = id;
        }

        @Override
        public void pauseDownload(ContentId id) {
            findItem(id).state = OfflineItemState.PAUSED;
            notifyObservers(id);
        }

        @Override
        public void resumeDownload(ContentId id) {
            if (findItem(id).state != OfflineItemState.COMPLETE) {
                findItem(id).state = OfflineItemState.IN_PROGRESS;
            }
            notifyObservers(id);
        }

        @Override
        public void cancelDownload(ContentId id) {
            findItem(id).state = OfflineItemState.CANCELLED;
            removeItem(id);
            notifyObserversOfRemoval(id);
        }

        @Override
        public void getShareInfoForItem(ContentId id, ShareCallback callback) {
            callback.onShareInfoAvailable(id, mShareInfo);
        }

        @Override
        public void renameItem(
                ContentId id, String name, Callback<Integer /*RenameResult*/> callback) {
            mLastRenamedId = id;
            mLastRenamedName = name;
            callback.onResult(RenameResult.SUCCESS);
        }
    }
}
