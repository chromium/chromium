// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.language.settings;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.view.MotionEvent;
import android.view.View;
import android.view.View.MeasureSpec;
import android.widget.ImageView;

import androidx.annotation.StringRes;
import androidx.recyclerview.widget.LinearLayoutManager;
import androidx.recyclerview.widget.RecyclerView;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.Shadows;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.language.LanguageTestUtils;
import org.chromium.chrome.browser.language.R;
import org.chromium.chrome.browser.language.settings.ContentLanguagesPreference.LanguageListAdapter;
import org.chromium.chrome.browser.language.settings.LanguageListBaseAdapter.LanguageRowViewHolder;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.translate.FakeTranslateBridgeJni;
import org.chromium.chrome.browser.translate.TranslateBridgeJni;
import org.chromium.components.prefs.PrefService;
import org.chromium.ui.listmenu.ListMenuItemProperties;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;

import java.util.ArrayList;
import java.util.Arrays;

/** Robolectric unit tests for {@link ContentLanguagesPreference.LanguageListAdapter}. */
@RunWith(BaseRobolectricTestRunner.class)
@CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE})
public class ContentLanguagesPreferenceTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private Profile mProfile;
    @Mock private PrefService mPrefService;

    private Activity mActivity;
    private RecyclerView mRecyclerView;
    private FakeTranslateBridgeJni mFakeTranslateBridge;
    private LanguagesManager mLanguagesManager;
    private LanguageListAdapter mAdapter;

    @Before
    public void setUp() {
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        ProfileManager.setLastUsedProfileForTesting(mProfile);
        LanguageTestUtils.initializeResourceBundleForTesting();

        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);

        mFakeTranslateBridge =
                new FakeTranslateBridgeJni(
                        FakeTranslateBridgeJni.getSimpleLanguageItemList(),
                        Arrays.asList("sw", "af"),
                        Arrays.asList("en"),
                        new ArrayList<>(),
                        "en");
        TranslateBridgeJni.setInstanceForTesting(mFakeTranslateBridge);
        mLanguagesManager = LanguagesManager.getForProfile(mProfile);

        mAdapter = new LanguageListAdapter(mActivity, mProfile, mPrefService, mLanguagesManager);
        mRecyclerView = new RecyclerView(mActivity);
        mRecyclerView.setLayoutManager(new LinearLayoutManager(mActivity));
        mRecyclerView.setAdapter(mAdapter);
        mActivity.setContentView(mRecyclerView);
    }

    @After
    public void tearDown() {
        LanguagesManager.recycle();
    }

    private void layoutRecyclerView() {
        int spec = MeasureSpec.makeMeasureSpec(1000, MeasureSpec.EXACTLY);
        mRecyclerView.measure(spec, spec);
        mRecyclerView.layout(0, 0, 1000, 1000);
    }

    private static ListItem findMenuItem(ModelList modelList, @StringRes int titleResId) {
        for (ListItem item : modelList) {
            if (item.model.get(ListMenuItemProperties.TITLE_ID) == titleResId) {
                return item;
            }
        }
        return null;
    }

    @Test
    public void testForcedRowsLockDragHideHandleAndBatchJni() {
        mFakeTranslateBridge.setForcedLanguages(Arrays.asList("en", "en-US"));
        mFakeTranslateBridge.resetGetForcedLanguagesCallCount();

        mAdapter.onDataUpdated();
        layoutRecyclerView();

        assertEquals(4, mAdapter.getItemCount());
        assertEquals(2, mAdapter.getForcedItemCount());
        assertEquals(2, mAdapter.getUnforcedItemCount());

        for (int i = 0; i < 2; i++) {
            LanguageRowViewHolder forcedHolder =
                    (LanguageRowViewHolder) mRecyclerView.findViewHolderForAdapterPosition(i);
            assertNotNull(forcedHolder);
            ImageView icon = forcedHolder.itemView.findViewById(R.id.icon_view);
            assertEquals(View.GONE, icon.getVisibility());
            assertNull(Shadows.shadowOf(icon).getOnTouchListener());
            assertFalse(mAdapter.isActivelyDraggable(forcedHolder));
            assertFalse(mAdapter.isPassivelyDraggable(forcedHolder));
        }

        for (int i = 2; i < 4; i++) {
            LanguageRowViewHolder unforcedHolder =
                    (LanguageRowViewHolder) mRecyclerView.findViewHolderForAdapterPosition(i);
            assertNotNull(unforcedHolder);
            ImageView icon = unforcedHolder.itemView.findViewById(R.id.icon_view);
            assertEquals(View.VISIBLE, icon.getVisibility());
            assertNotNull(Shadows.shadowOf(icon).getOnTouchListener());
            assertTrue(mAdapter.isActivelyDraggable(unforcedHolder));
            assertTrue(mAdapter.isPassivelyDraggable(unforcedHolder));
        }

        // Only 1 batch JNI call across onDataUpdated() + binding + draggability checks.
        assertEquals(1, mFakeTranslateBridge.getGetForcedLanguagesCallCount());

        // Rebinding a recycled ViewHolder from an unforced row to a forced row must clear the
        // stale touch listener on mStartIcon.
        LanguageRowViewHolder recycledHolder =
                (LanguageRowViewHolder) mRecyclerView.findViewHolderForAdapterPosition(2);
        assertNotNull(recycledHolder);
        ImageView recycledIcon = recycledHolder.itemView.findViewById(R.id.icon_view);
        assertNotNull(Shadows.shadowOf(recycledIcon).getOnTouchListener());

        mAdapter.onBindViewHolder(recycledHolder, 0);
        assertEquals(View.GONE, recycledIcon.getVisibility());
        assertNull(Shadows.shadowOf(recycledIcon).getOnTouchListener());
        assertFalse(
                recycledIcon.dispatchTouchEvent(
                        MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, 0, 0, 0)));
    }

    @Test
    public void testSingleUnforcedRowCannotBeActivelyDragged() {
        mFakeTranslateBridge =
                new FakeTranslateBridgeJni(
                        FakeTranslateBridgeJni.getSimpleLanguageItemList(),
                        Arrays.asList("sw"),
                        Arrays.asList("en"),
                        new ArrayList<>(),
                        "en");
        mFakeTranslateBridge.setForcedLanguages(Arrays.asList("en"));
        TranslateBridgeJni.setInstanceForTesting(mFakeTranslateBridge);
        LanguagesManager.recycle();
        mLanguagesManager = LanguagesManager.getForProfile(mProfile);
        mAdapter = new LanguageListAdapter(mActivity, mProfile, mPrefService, mLanguagesManager);
        mRecyclerView.setAdapter(mAdapter);

        mAdapter.onDataUpdated();
        layoutRecyclerView();

        assertEquals(2, mAdapter.getItemCount());
        assertEquals(1, mAdapter.getForcedItemCount());
        assertEquals(1, mAdapter.getUnforcedItemCount());

        LanguageRowViewHolder forcedHolder =
                (LanguageRowViewHolder) mRecyclerView.findViewHolderForAdapterPosition(0);
        LanguageRowViewHolder unforcedHolder =
                (LanguageRowViewHolder) mRecyclerView.findViewHolderForAdapterPosition(1);
        assertNotNull(forcedHolder);
        assertNotNull(unforcedHolder);

        assertEquals(View.GONE, forcedHolder.itemView.findViewById(R.id.icon_view).getVisibility());
        assertEquals(
                View.GONE, unforcedHolder.itemView.findViewById(R.id.icon_view).getVisibility());
        assertFalse(mAdapter.isActivelyDraggable(forcedHolder));
        assertFalse(mAdapter.isPassivelyDraggable(forcedHolder));
        assertFalse(mAdapter.isActivelyDraggable(unforcedHolder));
        assertTrue(mAdapter.isPassivelyDraggable(unforcedHolder));
    }

    @Test
    public void testOnDataUpdatedDetachedRecyclerViewDoesNotCrash() {
        LanguageListAdapter detachedAdapter =
                new LanguageListAdapter(mActivity, mProfile, mPrefService, mLanguagesManager);
        mFakeTranslateBridge.setForcedLanguages(Arrays.asList("en"));

        detachedAdapter.onDataUpdated();
        assertEquals(3, detachedAdapter.getItemCount());
        assertEquals(1, detachedAdapter.getForcedItemCount());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.DETAILED_LANGUAGE_SETTINGS)
    public void testBuildMenuItems_BasicMode() {
        when(mPrefService.getBoolean(Pref.OFFER_TRANSLATE_ENABLED)).thenReturn(true);
        mFakeTranslateBridge =
                new FakeTranslateBridgeJni(
                        FakeTranslateBridgeJni.getSimpleLanguageItemList(),
                        Arrays.asList("sw", "af", "fil"),
                        Arrays.asList("en"),
                        new ArrayList<>(),
                        "en");
        mFakeTranslateBridge.setForcedLanguages(Arrays.asList("en"));
        TranslateBridgeJni.setInstanceForTesting(mFakeTranslateBridge);
        LanguagesManager.recycle();
        mLanguagesManager = LanguagesManager.getForProfile(mProfile);
        mAdapter = new LanguageListAdapter(mActivity, mProfile, mPrefService, mLanguagesManager);
        mRecyclerView.setAdapter(mAdapter);
        mAdapter.onDataUpdated();

        // Position 0: forced ("en").
        ModelList forcedMenu = mAdapter.buildMenuItems(mAdapter.getItemByPosition(0), 0);
        assertNotNull(findMenuItem(forcedMenu, R.string.languages_item_option_offer_to_translate));
        ListItem forcedRemove = findMenuItem(forcedMenu, R.string.remove);
        assertNotNull(forcedRemove);
        assertFalse(forcedRemove.model.get(ListMenuItemProperties.ENABLED));
        assertNull(findMenuItem(forcedMenu, R.string.menu_item_move_to_top));
        assertNull(findMenuItem(forcedMenu, R.string.menu_item_move_up));
        assertNull(findMenuItem(forcedMenu, R.string.menu_item_move_down));

        // Position 1: first unforced ("sw", position == forcedCount).
        ModelList firstUnforcedMenu = mAdapter.buildMenuItems(mAdapter.getItemByPosition(1), 1);
        assertNotNull(
                findMenuItem(firstUnforcedMenu, R.string.languages_item_option_offer_to_translate));
        ListItem firstRemove = findMenuItem(firstUnforcedMenu, R.string.remove);
        assertNotNull(firstRemove);
        assertTrue(firstRemove.model.get(ListMenuItemProperties.ENABLED));
        assertNull(findMenuItem(firstUnforcedMenu, R.string.menu_item_move_to_top));
        assertNull(findMenuItem(firstUnforcedMenu, R.string.menu_item_move_up));
        assertNotNull(findMenuItem(firstUnforcedMenu, R.string.menu_item_move_down));

        // Position 2: middle unforced ("af").
        ModelList middleUnforcedMenu = mAdapter.buildMenuItems(mAdapter.getItemByPosition(2), 2);
        assertNotNull(findMenuItem(middleUnforcedMenu, R.string.menu_item_move_to_top));
        assertNotNull(findMenuItem(middleUnforcedMenu, R.string.menu_item_move_up));
        assertNotNull(findMenuItem(middleUnforcedMenu, R.string.menu_item_move_down));

        // Position 3: last unforced ("fil").
        ModelList lastUnforcedMenu = mAdapter.buildMenuItems(mAdapter.getItemByPosition(3), 3);
        assertNotNull(findMenuItem(lastUnforcedMenu, R.string.menu_item_move_to_top));
        assertNotNull(findMenuItem(lastUnforcedMenu, R.string.menu_item_move_up));
        assertNull(findMenuItem(lastUnforcedMenu, R.string.menu_item_move_down));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.DETAILED_LANGUAGE_SETTINGS)
    public void testBuildMenuItems_DetailedMode() {
        when(mPrefService.getBoolean(Pref.OFFER_TRANSLATE_ENABLED)).thenReturn(true);
        mFakeTranslateBridge.setForcedLanguages(Arrays.asList("en"));
        mAdapter.onDataUpdated();

        // Position 0: forced ("en"), no "Offer to translate", "Remove" disabled, no Move items.
        ModelList forcedMenu = mAdapter.buildMenuItems(mAdapter.getItemByPosition(0), 0);
        assertNull(findMenuItem(forcedMenu, R.string.languages_item_option_offer_to_translate));
        ListItem forcedRemove = findMenuItem(forcedMenu, R.string.remove);
        assertNotNull(forcedRemove);
        assertFalse(forcedRemove.model.get(ListMenuItemProperties.ENABLED));
        assertNull(findMenuItem(forcedMenu, R.string.menu_item_move_to_top));
        assertNull(findMenuItem(forcedMenu, R.string.menu_item_move_up));
        assertNull(findMenuItem(forcedMenu, R.string.menu_item_move_down));

        // Position 1: first unforced ("sw"), no Move-to-top/up, has Move-down.
        ModelList firstUnforcedMenu = mAdapter.buildMenuItems(mAdapter.getItemByPosition(1), 1);
        assertNull(
                findMenuItem(firstUnforcedMenu, R.string.languages_item_option_offer_to_translate));
        assertNull(findMenuItem(firstUnforcedMenu, R.string.menu_item_move_to_top));
        assertNull(findMenuItem(firstUnforcedMenu, R.string.menu_item_move_up));
        assertNotNull(findMenuItem(firstUnforcedMenu, R.string.menu_item_move_down));
    }
}
