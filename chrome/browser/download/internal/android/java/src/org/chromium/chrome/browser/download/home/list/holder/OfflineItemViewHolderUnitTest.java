// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download.home.list.holder;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.verify;

import android.content.Context;
import android.view.ContextThemeWrapper;
import android.widget.FrameLayout;

import androidx.test.core.app.ApplicationProvider;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Answers;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.Callback;
import org.chromium.base.CallbackUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.download.home.list.ListItem;
import org.chromium.chrome.browser.download.home.list.ListProperties;
import org.chromium.chrome.browser.download.internal.R;
import org.chromium.components.offline_items_collection.ContentId;
import org.chromium.components.offline_items_collection.OfflineItem;
import org.chromium.components.offline_items_collection.OfflineItemState;
import org.chromium.ui.base.MimeTypeUtils;
import org.chromium.ui.listmenu.BasicListMenu;
import org.chromium.ui.listmenu.ListMenuItemProperties;
import org.chromium.ui.modelutil.MVCListAdapter;
import org.chromium.ui.modelutil.ModelListAdapter;
import org.chromium.ui.modelutil.PropertyModel;

/** Unit tests for {@link OfflineItemViewHolder}. */
@RunWith(BaseRobolectricTestRunner.class)
public class OfflineItemViewHolderUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock(answer = Answers.CALLS_REAL_METHODS)
    private Callback<OfflineItem> mOpenWithCallback;

    @Test
    public void testOpenWithMenuItemForPdfAndNonPdfRebind() {
        Context context =
                new ContextThemeWrapper(
                        ApplicationProvider.getApplicationContext(),
                        R.style.Theme_BrowserUI_DayNight);
        OfflineItem item = new OfflineItem();
        item.id = new ContentId("test", "pdf-item");
        item.state = OfflineItemState.COMPLETE;
        item.title = "test.pdf";
        item.mimeType = MimeTypeUtils.PDF_MIME_TYPE;

        PropertyModel model =
                new PropertyModel.Builder(ListProperties.ALL_KEYS)
                        .with(ListProperties.CALLBACK_OPEN_WITH, mOpenWithCallback)
                        .with(
                                ListProperties.PROVIDER_VISUALS,
                                (i, w, h, c) -> CallbackUtils.emptyRunnable())
                        .with(ListProperties.SELECTION_MODE_ACTIVE, false)
                        .build();

        GenericViewHolder holder = GenericViewHolder.create(new FrameLayout(context));
        holder.bind(model, new ListItem.OfflineItemListItem(item));

        BasicListMenu menu = (BasicListMenu) holder.getListMenu();
        int openWithIndex = findOpenWithMenuIndex(menu);
        assertNotEquals(-1, openWithIndex);

        menu.clickItemForTesting(openWithIndex);
        verify(mOpenWithCallback).onResult(item);

        OfflineItem nonPdfItem = new OfflineItem();
        nonPdfItem.id = new ContentId("test", "image-item");
        nonPdfItem.state = OfflineItemState.COMPLETE;
        nonPdfItem.title = "test.png";
        nonPdfItem.mimeType = "image/png";
        holder.bind(model, new ListItem.OfflineItemListItem(nonPdfItem));

        BasicListMenu nonPdfMenu = (BasicListMenu) holder.getListMenu();
        assertTrue(nonPdfMenu.getContentAdapter().getCount() > 0);
        assertEquals(-1, findOpenWithMenuIndex(nonPdfMenu));
    }

    private static int findOpenWithMenuIndex(BasicListMenu menu) {
        ModelListAdapter adapter = menu.getContentAdapter();
        for (int i = 0; i < adapter.getCount(); i++) {
            MVCListAdapter.ListItem menuItem = (MVCListAdapter.ListItem) adapter.getItem(i);
            if (menuItem.model.get(ListMenuItemProperties.TITLE_ID) == R.string.menu_open_with) {
                return i;
            }
        }
        return -1;
    }
}
