// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.listmenu;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import android.view.View;
import android.view.View.MeasureSpec;
import android.widget.ListView;

import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.ui.R;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.ModelListAdapter;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.ArrayList;
import java.util.List;
import java.util.Set;
import java.util.concurrent.atomic.AtomicInteger;

/** Unit tests for {@link ListMenuItemAdapter}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ListMenuItemAdapterUnitTest {
    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    private TestActivity mActivity;
    private ListView mParent;

    @Before
    public void setup() {
        mActivityScenarioRule.getScenario().onActivity(activity -> mActivity = activity);
        mParent = new ListView(mActivity);
    }

    @Test
    public void testSubmenuAndHeaderItems_preserveClickListenerOnViewReuse() {
        AtomicInteger submenuClicks = new AtomicInteger();
        AtomicInteger headerClicks = new AtomicInteger();
        AtomicInteger delegateClicks = new AtomicInteger();

        ModelList modelList = new ModelList();
        modelList.add(
                new ListItem(
                        ListItemType.MENU_ITEM_WITH_SUBMENU,
                        new PropertyModel.Builder(ListMenuSubmenuItemProperties.ALL_KEYS)
                                .with(ListMenuItemProperties.TITLE, "Submenu")
                                .with(ListMenuItemProperties.ENABLED, true)
                                .with(
                                        ListMenuSubmenuItemProperties.SUBMENU_PROVIDER,
                                        () -> List.of())
                                .with(
                                        ListMenuItemProperties.CLICK_LISTENER,
                                        v -> submenuClicks.incrementAndGet())
                                .build()));
        modelList.add(
                new ListItem(
                        ListItemType.SUBMENU_HEADER,
                        new PropertyModel.Builder(ListMenuSubmenuItemProperties.ALL_KEYS)
                                .with(ListMenuItemProperties.TITLE, "Header")
                                .with(ListMenuItemProperties.ENABLED, true)
                                .with(
                                        ListMenuItemProperties.CLICK_LISTENER,
                                        v -> headerClicks.incrementAndGet())
                                .build()));

        ListMenuItemAdapter adapter =
                ListMenuUtils.createAdapter(
                        modelList, Set.of(), (model, view) -> delegateClicks.incrementAndGet());

        View submenuRow = adapter.getView(0, /* convertView= */ null, mParent);
        submenuRow = adapter.getView(0, submenuRow, mParent);
        assertTrue(submenuRow.performClick());
        assertEquals(1, submenuClicks.get());

        View headerRow = adapter.getView(1, /* convertView= */ null, mParent);
        headerRow = adapter.getView(1, headerRow, mParent);
        assertTrue(headerRow.performClick());
        assertEquals(1, headerClicks.get());

        assertEquals(0, delegateClicks.get());
    }

    @Test
    public void testCheckboxAndRadioItems_preserveClickListenerOnViewReuse() {
        AtomicInteger checkboxClicks = new AtomicInteger();
        AtomicInteger radioClicks = new AtomicInteger();
        AtomicInteger delegateClicks = new AtomicInteger();

        ModelList modelList = new ModelList();
        modelList.add(
                new ListItem(
                        ListItemType.MENU_ITEM_WITH_CHECKBOX,
                        new PropertyModel.Builder(ListMenuCheckItemProperties.ALL_KEYS)
                                .with(ListMenuItemProperties.TITLE, "Checkbox")
                                .with(ListMenuItemProperties.ENABLED, true)
                                .with(
                                        ListMenuItemProperties.CLICK_LISTENER,
                                        v -> checkboxClicks.incrementAndGet())
                                .build()));
        modelList.add(
                new ListItem(
                        ListItemType.MENU_ITEM_WITH_RADIO_BUTTON,
                        new PropertyModel.Builder(ListMenuRadioItemProperties.ALL_KEYS)
                                .with(ListMenuItemProperties.TITLE, "Radio")
                                .with(ListMenuItemProperties.ENABLED, true)
                                .with(
                                        ListMenuItemProperties.CLICK_LISTENER,
                                        v -> radioClicks.incrementAndGet())
                                .build()));

        ListMenuItemAdapter adapter =
                ListMenuUtils.createAdapter(
                        modelList, Set.of(), (model, view) -> delegateClicks.incrementAndGet());

        View checkboxRow = adapter.getView(0, /* convertView= */ null, mParent);
        checkboxRow = adapter.getView(0, checkboxRow, mParent);
        assertTrue(checkboxRow.performClick());
        assertEquals(1, checkboxClicks.get());

        View radioRow = adapter.getView(1, /* convertView= */ null, mParent);
        radioRow = adapter.getView(1, radioRow, mParent);
        assertTrue(radioRow.performClick());
        assertEquals(1, radioClicks.get());

        assertEquals(0, delegateClicks.get());
    }

    @Test
    public void testCheckboxAndRadioItems_fallBackToDelegateWhenClickListenerUnsetOrNull() {
        AtomicInteger checkboxListenerClicks = new AtomicInteger();
        AtomicInteger radioListenerClicks = new AtomicInteger();
        List<PropertyModel> delegatedModels = new ArrayList<>();

        PropertyModel checkboxUnsetModel =
                new PropertyModel.Builder(ListMenuCheckItemProperties.ALL_KEYS)
                        .with(ListMenuItemProperties.TITLE, "Checkbox Unset")
                        .with(ListMenuItemProperties.ENABLED, true)
                        .build();
        PropertyModel checkboxNullModel =
                new PropertyModel.Builder(ListMenuCheckItemProperties.ALL_KEYS)
                        .with(ListMenuItemProperties.TITLE, "Checkbox Null")
                        .with(ListMenuItemProperties.ENABLED, true)
                        .with(ListMenuItemProperties.CLICK_LISTENER, null)
                        .build();
        PropertyModel radioUnsetModel =
                new PropertyModel.Builder(ListMenuRadioItemProperties.ALL_KEYS)
                        .with(ListMenuItemProperties.TITLE, "Radio Unset")
                        .with(ListMenuItemProperties.ENABLED, true)
                        .build();
        PropertyModel radioNullModel =
                new PropertyModel.Builder(ListMenuRadioItemProperties.ALL_KEYS)
                        .with(ListMenuItemProperties.TITLE, "Radio Null")
                        .with(ListMenuItemProperties.ENABLED, true)
                        .with(ListMenuItemProperties.CLICK_LISTENER, null)
                        .build();

        ModelList modelList = new ModelList();
        modelList.add(
                new ListItem(
                        ListItemType.MENU_ITEM_WITH_CHECKBOX,
                        new PropertyModel.Builder(ListMenuCheckItemProperties.ALL_KEYS)
                                .with(ListMenuItemProperties.TITLE, "Checkbox With Listener")
                                .with(ListMenuItemProperties.ENABLED, true)
                                .with(
                                        ListMenuItemProperties.CLICK_LISTENER,
                                        v -> checkboxListenerClicks.incrementAndGet())
                                .build()));
        modelList.add(new ListItem(ListItemType.MENU_ITEM_WITH_CHECKBOX, checkboxUnsetModel));
        modelList.add(new ListItem(ListItemType.MENU_ITEM_WITH_CHECKBOX, checkboxNullModel));
        modelList.add(
                new ListItem(
                        ListItemType.MENU_ITEM_WITH_RADIO_BUTTON,
                        new PropertyModel.Builder(ListMenuRadioItemProperties.ALL_KEYS)
                                .with(ListMenuItemProperties.TITLE, "Radio With Listener")
                                .with(ListMenuItemProperties.ENABLED, true)
                                .with(
                                        ListMenuItemProperties.CLICK_LISTENER,
                                        v -> radioListenerClicks.incrementAndGet())
                                .build()));
        modelList.add(new ListItem(ListItemType.MENU_ITEM_WITH_RADIO_BUTTON, radioUnsetModel));
        modelList.add(new ListItem(ListItemType.MENU_ITEM_WITH_RADIO_BUTTON, radioNullModel));

        ListMenuItemAdapter adapter =
                ListMenuUtils.createAdapter(
                        modelList, Set.of(), (model, view) -> delegatedModels.add(model));

        View checkboxRow = adapter.getView(0, /* convertView= */ null, mParent);
        checkboxRow = adapter.getView(1, checkboxRow, mParent);
        assertTrue(checkboxRow.performClick());
        checkboxRow = adapter.getView(2, checkboxRow, mParent);
        assertTrue(checkboxRow.performClick());

        View radioRow = adapter.getView(3, /* convertView= */ null, mParent);
        radioRow = adapter.getView(4, radioRow, mParent);
        assertTrue(radioRow.performClick());
        radioRow = adapter.getView(5, radioRow, mParent);
        assertTrue(radioRow.performClick());

        assertEquals(0, checkboxListenerClicks.get());
        assertEquals(0, radioListenerClicks.get());
        assertEquals(
                List.of(checkboxUnsetModel, checkboxNullModel, radioUnsetModel, radioNullModel),
                delegatedModels);
    }

    @Test
    public void testMenuItem_rebindsDelegateWithNewItemOnViewReuse() {
        List<PropertyModel> delegatedModels = new ArrayList<>();
        PropertyModel firstModel =
                new PropertyModel.Builder(ListMenuItemProperties.ALL_KEYS)
                        .with(ListMenuItemProperties.TITLE, "First Item")
                        .with(ListMenuItemProperties.ENABLED, true)
                        .build();
        PropertyModel secondModel =
                new PropertyModel.Builder(ListMenuItemProperties.ALL_KEYS)
                        .with(ListMenuItemProperties.TITLE, "Second Item")
                        .with(ListMenuItemProperties.ENABLED, true)
                        .build();

        ModelList modelList = new ModelList();
        modelList.add(new ListItem(ListItemType.MENU_ITEM, firstModel));
        modelList.add(new ListItem(ListItemType.MENU_ITEM, secondModel));

        ListMenuItemAdapter adapter =
                ListMenuUtils.createAdapter(
                        modelList, Set.of(), (model, view) -> delegatedModels.add(model));

        View row = adapter.getView(0, /* convertView= */ null, mParent);
        assertTrue(row.performClick());

        row = adapter.getView(1, row, mParent);
        assertTrue(row.performClick());

        assertEquals(List.of(firstModel, secondModel), delegatedModels);
    }

    private View measureItem(ModelListAdapter adapter, int position) {
        View view = adapter.getView(position, null, mParent);
        int spec = MeasureSpec.makeMeasureSpec(0, MeasureSpec.UNSPECIFIED);
        view.measure(spec, spec);
        return view;
    }

    @Test
    public void testComputeMenuContentDimensions() {
        // Put the shortcut row first so the next MENU_ITEM exercises recycled VISIBLE -> GONE.
        ModelList items = new ModelList();
        items.add(
                new ListItem(
                        ListItemType.MENU_ITEM,
                        new PropertyModel.Builder(ListMenuItemProperties.ALL_KEYS)
                                .with(ListMenuItemProperties.TITLE, "Duplicate")
                                .with(ListMenuItemProperties.SHORTCUT_TEXT, "Alt+Shift+D")
                                .build()));
        items.add(
                new ListItem(
                        ListItemType.MENU_ITEM,
                        new PropertyModel.Builder(ListMenuItemProperties.ALL_KEYS)
                                .with(ListMenuItemProperties.TITLE, "A".repeat(40))
                                .with(
                                        ListMenuItemProperties.END_ICON_ID,
                                        R.drawable.ic_delete_fill_24dp)
                                .with(ListMenuItemProperties.END_ICON_MARGIN_START, 12)
                                .build()));
        ModelListAdapter adapter = ListMenuUtils.createAdapter(items);

        int shortcutWidth =
                measureItem(adapter, 0).findViewById(R.id.menu_item_shortcut).getMeasuredWidth();
        View endIconRow = measureItem(adapter, 1);
        int endIconWidth = endIconRow.findViewById(R.id.menu_item_end_icon).getMeasuredWidth() + 12;
        assertEquals(
                endIconRow.getMeasuredWidth() - endIconWidth + shortcutWidth,
                ListMenuUtils.computeMenuContentDimensions(adapter, mParent, Set.of())[0]);

        items.add(
                new ListItem(
                        ListItemType.MENU_ITEM_WITH_SUBMENU,
                        new PropertyModel.Builder(ListMenuSubmenuItemProperties.ALL_KEYS)
                                .with(ListMenuItemProperties.TITLE, "A".repeat(60))
                                .with(ListMenuSubmenuItemProperties.SUBMENU_PROVIDER, List::of)
                                .build()));
        View submenuRow = measureItem(adapter, 2);
        int submenuLabelArea =
                submenuRow.getMeasuredWidth()
                        - submenuRow.findViewById(R.id.submenu_arrow).getMeasuredWidth();
        assertEquals(
                submenuLabelArea + shortcutWidth,
                ListMenuUtils.computeMenuContentDimensions(adapter, mParent, Set.of())[0]);

        items.get(0).model.set(ListMenuItemProperties.SHORTCUT_TEXT, null);
        assertEquals(
                submenuRow.getMeasuredWidth(),
                ListMenuUtils.computeMenuContentDimensions(adapter, mParent, Set.of())[0]);
    }

    @Test
    public void testClearShortcutHints() {
        PropertyModel model =
                new PropertyModel.Builder(ListMenuItemProperties.ALL_KEYS)
                        .with(ListMenuItemProperties.SHORTCUT_TEXT, "Ctrl+T")
                        .build();
        PropertyModel emptyModel =
                new PropertyModel.Builder(ListMenuItemProperties.ALL_KEYS)
                        .with(ListMenuItemProperties.SHORTCUT_TEXT, "")
                        .build();
        ModelList items = new ModelList();
        items.add(new ListItem(ListItemType.MENU_ITEM, model));
        items.add(new ListItem(ListItemType.MENU_ITEM, emptyModel));
        items.add(BasicListMenu.buildMenuDivider(/* isIncognito= */ false));
        ModelListAdapter adapter = ListMenuUtils.createAdapter(items);

        assertTrue(ListMenuUtils.clearShortcutHints(adapter));
        assertNull(model.get(ListMenuItemProperties.SHORTCUT_TEXT));
        assertEquals("", emptyModel.get(ListMenuItemProperties.SHORTCUT_TEXT));
        assertFalse(ListMenuUtils.clearShortcutHints(adapter));

        model.set(ListMenuItemProperties.SHORTCUT_TEXT, "Ctrl+C");
        assertTrue(ListMenuUtils.clearShortcutHints(items));
        assertNull(model.get(ListMenuItemProperties.SHORTCUT_TEXT));
        assertFalse(ListMenuUtils.clearShortcutHints(items));
    }
}
