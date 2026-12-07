// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download.interstitial;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;

import android.content.Context;
import android.view.ContextThemeWrapper;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.TextView;

import androidx.test.core.app.ApplicationProvider;

import org.junit.After;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.chrome.browser.download.internal.R;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.components.browser_ui.widget.DualControlLayout;
import org.chromium.components.offline_items_collection.ContentId;
import org.chromium.components.offline_items_collection.OfflineItem;
import org.chromium.components.offline_items_collection.OfflineItemProgressUnit;
import org.chromium.components.offline_items_collection.OfflineItemState;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;

import java.util.ArrayList;
import java.util.List;

/**
 * Unit tests for {@link DownloadInterstitialView}. Drives the view through its {@link
 * PropertyModel} and {@link DownloadInterstitialViewBinder}, and checks what the user would see.
 */
@RunWith(BaseRobolectricTestRunner.class)
@DisableFeatures(ChromeFeatureList.SHOW_DOWNLOAD_SCANNING_STATE)
public class DownloadInterstitialViewUnitTest {
    private Context mContext;
    private DownloadInterstitialView mView;
    private PropertyModel mModel;
    private PropertyModelChangeProcessor<PropertyModel, DownloadInterstitialView, ?> mProcessor;

    private View mGenericItemView;
    private View mInProgressItemView;
    private TextView mLoadingMessage;
    private Button mPrimaryButton;
    private Button mSecondaryButton;

    private final List<OfflineItem> mRemovedItems = new ArrayList<>();

    @Before
    public void setUp() {
        mContext =
                new ContextThemeWrapper(
                        ApplicationProvider.getApplicationContext(),
                        R.style.Theme_BrowserUI_DayNight);
        mView = DownloadInterstitialView.create(mContext);
        mModel = new PropertyModel.Builder(DownloadInterstitialProperties.ALL_KEYS).build();
        mModel.set(
                DownloadInterstitialProperties.PROVIDER_VISUALS,
                (item, width, height, callback) -> () -> {});
        mModel.set(DownloadInterstitialProperties.CALLBACK_REMOVE, mRemovedItems::add);
        mProcessor =
                PropertyModelChangeProcessor.create(
                        mModel, mView, DownloadInterstitialViewBinder::bind);

        View root = mView.getView();
        ViewGroup fileInfo = root.findViewById(R.id.file_info);
        // The file info container holds the loading message followed by the two view holders.
        assertEquals(3, fileInfo.getChildCount());
        mLoadingMessage = root.findViewById(R.id.loading_message);
        assertSame(mLoadingMessage, fileInfo.getChildAt(0));
        mGenericItemView = fileInfo.getChildAt(1);
        mInProgressItemView = fileInfo.getChildAt(2);

        DualControlLayout buttonBar = root.findViewById(R.id.button_bar);
        mPrimaryButton = (Button) buttonBar.getChildAt(0);
        mSecondaryButton = (Button) buttonBar.getChildAt(1);
    }

    @After
    public void tearDown() {
        mProcessor.destroy();
    }

    @Test
    public void testInitialState() {
        assertEquals(View.GONE, mGenericItemView.getVisibility());
        assertEquals(View.INVISIBLE, mInProgressItemView.getVisibility());
        assertEquals(View.INVISIBLE, mPrimaryButton.getVisibility());
        assertEquals(View.INVISIBLE, mSecondaryButton.getVisibility());
        assertEquals("", mPrimaryButton.getText().toString());
        assertEquals(mContext.getString(R.string.cancel), mSecondaryButton.getText().toString());
    }

    @Test
    public void testTitleText() {
        mModel.set(DownloadInterstitialProperties.TITLE_TEXT, "Downloading file");
        TextView heading = mView.getView().findViewById(R.id.heading);
        assertEquals("Downloading file", heading.getText().toString());
    }

    @Test
    public void testInProgressItem_showsInProgressHolder() {
        OfflineItem item = createItem(OfflineItemState.IN_PROGRESS);
        item.progress = new OfflineItem.Progress(40, 100L, OfflineItemProgressUnit.PERCENTAGE);

        mModel.set(DownloadInterstitialProperties.DOWNLOAD_ITEM, item);

        assertEquals(View.GONE, mGenericItemView.getVisibility());
        assertEquals(View.VISIBLE, mInProgressItemView.getVisibility());
        assertEquals("report.pdf", textOf(mInProgressItemView, R.id.title));
        assertEquals(
                View.VISIBLE, mInProgressItemView.findViewById(R.id.cancel_button).getVisibility());
    }

    @Test
    public void testCompletedItem_switchesToGenericHolder() {
        OfflineItem item = createItem(OfflineItemState.IN_PROGRESS);
        mModel.set(DownloadInterstitialProperties.DOWNLOAD_ITEM, item);

        OfflineItem completed = createItem(OfflineItemState.COMPLETE);
        completed.totalSizeBytes = 0;
        mModel.set(DownloadInterstitialProperties.DOWNLOAD_ITEM, completed);

        assertEquals(View.VISIBLE, mGenericItemView.getVisibility());
        assertEquals(View.GONE, mInProgressItemView.getVisibility());
        assertEquals("report.pdf", textOf(mGenericItemView, R.id.title));
        assertEquals(0, mRemovedItems.size());
    }

    @Test
    public void testCompletedItemAfterCancel_isRemovedInsteadOfShown() {
        OfflineItem item = createItem(OfflineItemState.IN_PROGRESS);
        mModel.set(DownloadInterstitialProperties.DOWNLOAD_ITEM, item);
        mModel.set(
                DownloadInterstitialProperties.STATE,
                DownloadInterstitialProperties.State.CANCELLED);

        OfflineItem completed = createItem(OfflineItemState.COMPLETE);
        mModel.set(DownloadInterstitialProperties.DOWNLOAD_ITEM, completed);

        assertEquals(List.of(completed), mRemovedItems);
        assertEquals(View.GONE, mGenericItemView.getVisibility());
    }

    @Test
    public void testNullItem_isIgnored() {
        OfflineItem item = createItem(OfflineItemState.IN_PROGRESS);
        mModel.set(DownloadInterstitialProperties.DOWNLOAD_ITEM, item);

        mModel.set(DownloadInterstitialProperties.DOWNLOAD_ITEM, null);

        assertEquals(View.VISIBLE, mInProgressItemView.getVisibility());
        assertEquals(View.GONE, mGenericItemView.getVisibility());
    }

    @Test
    public void testCancelledState_showsCancelledInProgressHolder() {
        OfflineItem item = createItem(OfflineItemState.COMPLETE);
        mModel.set(DownloadInterstitialProperties.DOWNLOAD_ITEM, item);
        assertEquals(View.VISIBLE, mGenericItemView.getVisibility());

        mModel.set(
                DownloadInterstitialProperties.STATE,
                DownloadInterstitialProperties.State.CANCELLED);

        assertEquals(OfflineItemState.CANCELLED, item.state);
        assertEquals(View.GONE, mGenericItemView.getVisibility());
        assertEquals(View.VISIBLE, mInProgressItemView.getVisibility());
        // A cancelled download cannot be cancelled again.
        assertEquals(
                View.INVISIBLE,
                mInProgressItemView.findViewById(R.id.cancel_button).getVisibility());
        assertEquals(
                mContext.getString(
                        R.string.download_manager_in_progress_description,
                        "0%",
                        mContext.getString(R.string.download_manager_failed)),
                textOf(mInProgressItemView, R.id.caption));
    }

    @Test
    public void testPrimaryButton_visibilityTextAndClick() {
        OfflineItem item = createItem(OfflineItemState.COMPLETE);
        mModel.set(DownloadInterstitialProperties.DOWNLOAD_ITEM, item);
        List<OfflineItem> clicked = new ArrayList<>();

        mModel.set(DownloadInterstitialProperties.PRIMARY_BUTTON_TEXT, "Open");
        mModel.set(DownloadInterstitialProperties.PRIMARY_BUTTON_CALLBACK, clicked::add);
        mModel.set(DownloadInterstitialProperties.PRIMARY_BUTTON_IS_VISIBLE, true);

        assertEquals(View.VISIBLE, mPrimaryButton.getVisibility());
        assertEquals("Open", mPrimaryButton.getText().toString());
        mPrimaryButton.performClick();
        assertEquals(List.of(item), clicked);

        mModel.set(DownloadInterstitialProperties.PRIMARY_BUTTON_IS_VISIBLE, false);
        assertEquals(View.INVISIBLE, mPrimaryButton.getVisibility());
    }

    @Test
    public void testSecondaryButton_visibilityTextAndClick() {
        OfflineItem item = createItem(OfflineItemState.COMPLETE);
        mModel.set(DownloadInterstitialProperties.DOWNLOAD_ITEM, item);
        List<OfflineItem> clicked = new ArrayList<>();

        mModel.set(DownloadInterstitialProperties.SECONDARY_BUTTON_TEXT, "Delete");
        mModel.set(DownloadInterstitialProperties.SECONDARY_BUTTON_CALLBACK, clicked::add);
        mModel.set(DownloadInterstitialProperties.SECONDARY_BUTTON_IS_VISIBLE, true);

        assertEquals(View.VISIBLE, mSecondaryButton.getVisibility());
        assertEquals("Delete", mSecondaryButton.getText().toString());
        mSecondaryButton.performClick();
        assertEquals(List.of(item), clicked);

        mModel.set(DownloadInterstitialProperties.SECONDARY_BUTTON_IS_VISIBLE, false);
        assertEquals(View.INVISIBLE, mSecondaryButton.getVisibility());
    }

    @Test
    public void testPendingMessage_hidesItemAndButtons() {
        OfflineItem item = createItem(OfflineItemState.IN_PROGRESS);
        mModel.set(DownloadInterstitialProperties.DOWNLOAD_ITEM, item);
        mModel.set(DownloadInterstitialProperties.PRIMARY_BUTTON_IS_VISIBLE, true);
        mModel.set(DownloadInterstitialProperties.SECONDARY_BUTTON_IS_VISIBLE, true);

        mModel.set(DownloadInterstitialProperties.PENDING_MESSAGE_IS_VISIBLE, true);

        assertEquals(View.VISIBLE, mLoadingMessage.getVisibility());
        assertEquals(View.INVISIBLE, mGenericItemView.getVisibility());
        assertEquals(View.INVISIBLE, mInProgressItemView.getVisibility());
        assertEquals(View.GONE, mPrimaryButton.getVisibility());
        assertEquals(View.GONE, mSecondaryButton.getVisibility());

        mModel.set(DownloadInterstitialProperties.PENDING_MESSAGE_IS_VISIBLE, false);
        assertEquals(View.GONE, mLoadingMessage.getVisibility());
    }

    private static String textOf(View parent, int id) {
        return ((TextView) parent.findViewById(id)).getText().toString();
    }

    private static OfflineItem createItem(@OfflineItemState int state) {
        OfflineItem item = new OfflineItem();
        item.id = new ContentId("test", "item");
        item.title = "report.pdf";
        item.state = state;
        assertNull(item.url);
        return item;
    }
}
