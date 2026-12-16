// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.listmenu;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;

import android.content.res.Resources;
import android.widget.ListAdapter;
import android.widget.ListView;
import android.widget.TextView;

import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.concurrent.atomic.AtomicInteger;

/** Unit tests for {@link BasicListMenu}. */
@RunWith(BaseRobolectricTestRunner.class)
public class BasicListMenuUnitTest {
    // A type of item beyond the ListItemTypes, as a menu's user might add.
    private static final int EXTRA_ITEM_TYPE = ListItemType.SUBMENU_HEADER + 1;

    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    private TestActivity mActivity;

    @Before
    public void setUp() {
        mActivityScenarioRule.getScenario().onActivity(activity -> mActivity = activity);
    }

    @Test
    public void testRegisterItemType() {
        ModelList items = new ModelList();
        items.add(
                new ListItem(
                        EXTRA_ITEM_TYPE,
                        new PropertyModel.Builder(ListMenuItemProperties.ALL_KEYS)
                                .with(ListMenuItemProperties.TITLE, "Switch")
                                .build()));
        int defaultTypeCount =
                new BasicListMenu(mActivity, new ModelList(), null, Resources.ID_NULL, 0, null)
                        .getContentAdapter()
                        .getViewTypeCount();

        AtomicInteger registrations = new AtomicInteger();
        BasicListMenu menu =
                new BasicListMenu(
                        mActivity,
                        items,
                        /* delegate= */ null,
                        Resources.ID_NULL,
                        /* backgroundTintColor= */ 0,
                        /* bottomHairlineColor= */ null,
                        adapter -> {
                            registrations.incrementAndGet();
                            adapter.registerType(
                                    EXTRA_ITEM_TYPE,
                                    parent -> new TextView(parent.getContext()),
                                    (model, view, key) -> {
                                        if (key == ListMenuItemProperties.TITLE) {
                                            view.setText(model.get(ListMenuItemProperties.TITLE));
                                        }
                                    });
                        });

        assertEquals(1, registrations.get());
        // The new type is usable before the menu is shown, e.g. to measure it.
        assertTrue(menu.getMaxItemWidth() > 0);

        ListView listView = menu.getListView();
        ListAdapter adapter = listView.getAdapter();
        assertSame(menu.getContentAdapter(), adapter);
        assertEquals(defaultTypeCount + 1, adapter.getViewTypeCount());
        TextView view = (TextView) adapter.getView(0, null, listView);
        assertEquals("Switch", view.getText().toString());
    }
}
