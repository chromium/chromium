// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.content_public.browser.test.util;

import static org.junit.Assert.assertEquals;

import android.content.Context;
import android.content.pm.ActivityInfo;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageManager;
import android.content.pm.ResolveInfo;
import android.graphics.drawable.Drawable;
import android.text.TextUtils;
import android.view.MenuItem;

import org.junit.Assert;

import org.chromium.base.SelectionActionMenuClientWrapper;
import org.chromium.base.SelectionActionMenuClientWrapper.DefaultItem;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.content.R;
import org.chromium.content.browser.selection.PendingSelectionMenu;
import org.chromium.content.browser.selection.SelectActionMenuHelper;
import org.chromium.content.browser.selection.SelectActionMenuHelper.TextSelectionCapabilitiesDelegate;
import org.chromium.content_public.browser.selection.SelectionActionMenuDelegate;
import org.chromium.content_public.browser.selection.SelectionMenuItem;
import org.chromium.ui.modelutil.MVCListAdapter;

import java.util.List;
import java.util.Locale;
import java.util.Objects;
import java.util.Set;

/**
 * A collection of util methods/classes which are useful when writing tests for the selection menu
 * code. This is available both to tests in the content/ layer and to embedders who may want to test
 * their own specific menu customization code.
 */
@NullMarked
public class SelectionTestUtils {

    /** Helper method for asserting IDs with more useful error messages. */
    public static void assertIdsAreEqual(int expectedId, int actualId) {
        assertEquals(
                String.format(
                        Locale.ENGLISH,
                        "Expected id to be %s but was actually %s",
                        getReadableId(expectedId),
                        getReadableId(actualId)),
                expectedId,
                actualId);
    }

    private static String getReadableId(int id) {
        // Check these at method call time in case the resources are rewritten. Can't use a switch
        // as cases must be constant expressions.
        if (id == R.id.select_action_menu_cut) return "select_action_menu_cut";
        if (id == R.id.select_action_menu_copy) return "select_action_menu_copy";
        if (id == android.R.id.paste) return "paste";
        if (id == android.R.id.pasteAsPlainText) return "pasteAsPlainText";
        if (id == R.id.select_action_menu_share) return "select_action_menu_share";
        if (id == R.id.select_action_menu_select_all) return "select_action_menu_select_all";
        if (id == R.id.select_action_menu_web_search) return "select_action_menu_web_search";
        return String.valueOf(id);
    }

    /**
     * Creates a {@link TextSelectionCapabilitiesDelegate} where the capabilities match the provided
     * set of default items.
     */
    private static TextSelectionCapabilitiesDelegate createCapabilitiesDelegate(
            Set<@DefaultItem Integer> capabilities) {
        return new TextSelectionCapabilitiesDelegate() {
            @Override
            public boolean canCut() {
                return capabilities.contains(DefaultItem.CUT);
            }

            @Override
            public boolean canCopy() {
                return capabilities.contains(DefaultItem.COPY);
            }

            @Override
            public boolean canPaste() {
                return capabilities.contains(DefaultItem.PASTE);
            }

            @Override
            public boolean canShare(int menuType) {
                return capabilities.contains(DefaultItem.SHARE);
            }

            @Override
            public boolean canSelectAll(int menuType) {
                return capabilities.contains(DefaultItem.SELECT_ALL);
            }

            @Override
            public boolean canWebSearch(int menuType) {
                return capabilities.contains(DefaultItem.WEB_SEARCH);
            }

            @Override
            public boolean canPasteAsPlainText() {
                return capabilities.contains(DefaultItem.PASTE_AS_PLAIN_TEXT);
            }
        };
    }

    /**
     * Creates a ResolveInfo with the specified activity name and exported state. To have the
     * resolve info provide a specific icon, pass a value for drawable. If drawable is null, the
     * default icon will be used when loadIcon is called.
     */
    public static ResolveInfo createResolveInfoWithActivityInfo(
            String activityName, boolean exported, @Nullable Drawable drawable) {
        String packageName = "org.chromium.content_public.browser.test.util.SelectionTestUtils";

        ActivityInfo activityInfo = new ActivityInfo();
        activityInfo.packageName = packageName;
        activityInfo.name = activityName;
        activityInfo.exported = exported;
        activityInfo.applicationInfo = new ApplicationInfo();
        activityInfo.applicationInfo.flags = ApplicationInfo.FLAG_SYSTEM;

        ResolveInfo resolveInfo =
                new ResolveInfo() {
                    @Override
                    public CharSequence loadLabel(PackageManager pm) {
                        return "testTextProcessingItem";
                    }

                    @Override
                    public Drawable loadIcon(PackageManager pm) {
                        return drawable != null ? drawable : super.loadIcon(pm);
                    }
                };
        resolveInfo.activityInfo = activityInfo;
        return resolveInfo;
    }

    /**
     * Create a menu and run it through SelectActionMenuHelper's population logic to add relevant
     * menu items. This method currently doesn't provide a text classification result and assumes
     * that text processing menu items are allowed.
     *
     * @param context the context that should be used to construct the menu.
     * @param menuType whether the menu should be floating or dropdown.
     * @param isSelectionPassword {@code true} if the selected text is a password.
     * @param isSelectionReadOnly {@code true} if the selected text is read only.
     * @param selectedText a string representing the currently selected text (might be empty).
     * @param delegate the relevant delegate for customizing the menu.
     * @param capabilities interface describing which default actions can be taken on the text.
     * @return a list of {@link SelectionMenuItem} objects that represent the menu items in order.
     */
    public static List<SelectionMenuItem> createAndPopulateMenu(
            Context context,
            @SelectionActionMenuClientWrapper.MenuType int menuType,
            boolean isSelectionPassword,
            boolean isSelectionReadOnly,
            String selectedText,
            SelectionActionMenuDelegate delegate,
            Set<@DefaultItem Integer> capabilities) {
        PendingSelectionMenu menu =
                new PendingSelectionMenu(
                        context,
                        menuType,
                        isSelectionPassword,
                        isSelectionReadOnly,
                        selectedText,
                        delegate);
        SelectActionMenuHelper.populateMenuItems(
                createCapabilitiesDelegate(capabilities), menu, context, null, true);
        return menu.getMenuItemsForTesting();
    }

    /**
     * An interface used to check some property of a SelectionMenuItem. To add a new matcher, create
     * a helper method below that returns an implementation. A call to verifyMenu will check all the
     * matchers for a given menu.
     */
    public interface ItemMatcher {
        /**
         * Check whether the given item matches the criteria specified by this ItemMatcher.
         *
         * @param context the context used to look up resources if necessary.
         * @param item the item to check for the criteria. A null item means it is a divider.
         * @return {@code null} if the check passes or an error message otherwise.
         */
        @Nullable String check(Context context, @Nullable SelectionMenuItem item);
    }

    public static ItemMatcher hasTitle(CharSequence title) {
        return (context, item) -> {
            if (item == null) {
                return String.format(
                        Locale.ENGLISH, "Expected title to be %s but was a divider.", title);
            }
            return TextUtils.equals(item.getTitle(context), title)
                    ? null
                    : String.format(
                            Locale.ENGLISH,
                            "Expected title to be %s but was %s.",
                            title,
                            item.getTitle(context));
        };
    }

    public static ItemMatcher hasId(int id) {
        return (context, item) -> {
            if (item == null) {
                return String.format(
                        Locale.ENGLISH, "Expected item to have id %s but was a divider.", id);
            }
            return item.id == id
                    ? null
                    : String.format(
                            Locale.ENGLISH,
                            "Expected item to have id %s but was %s.",
                            getReadableId(id),
                            getReadableId(item.id));
        };
    }

    public static ItemMatcher isDivider() {
        return (context, item) ->
                Objects.isNull(item) ? null : "Expected null item for divider but was not null.";
    }

    public static void verifyMenu(
            Context context,
            MVCListAdapter.ModelList actual,
            List<ItemMatcher> expected,
            TestSelectionDropdownMenuDelegate delegate) {
        Assert.assertEquals(
                "Menu items and matchers differed in size.", expected.size(), actual.size());
        for (int i = 0; i < expected.size(); i++) {
            SelectionMenuItem menuItem = delegate.getMinimalMenuItem(actual.get(i).model);
            String result =
                    expected.get(i)
                            .check(
                                    context,
                                    actual.get(i).type
                                                    == TestSelectionDropdownMenuDelegate
                                                            .ListMenuItemType.DIVIDER
                                            ? null
                                            : menuItem);
            Assert.assertNull(
                    String.format(
                            Locale.ENGLISH,
                            "Menu item at position %d failed its matcher: %s",
                            i,
                            result),
                    result);
        }
    }

    public static void verifyMenu(
            Context context, List<MenuItem> menuItems, List<ItemMatcher> expected) {
        Assert.assertEquals(
                "Menu items and matchers differed in size.", expected.size(), menuItems.size());
        for (int i = 0; i < expected.size(); i++) {
            SelectionMenuItem menuItem =
                    new SelectionMenuItem.Builder(menuItems.get(i).getTitle())
                            .setId(menuItems.get(i).getItemId())
                            .build();
            String result = expected.get(i).check(context, menuItem);
            Assert.assertNull(
                    String.format(
                            Locale.ENGLISH,
                            "Menu item at position %d failed its matcher: %s",
                            i,
                            result),
                    result);
        }
    }

    // Do not instantiate.
    private SelectionTestUtils() {}
}
