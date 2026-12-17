// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.language.settings;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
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
import org.mockito.ArgumentCaptor;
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
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogType;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;

/** Robolectric unit tests for {@link ContentLanguagesPreference.LanguageListAdapter}. */
@RunWith(BaseRobolectricTestRunner.class)
@CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE})
public class ContentLanguagesPreferenceTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private Profile mProfile;
    @Mock private PrefService mPrefService;
    @Mock private ModalDialogManager mModalDialogManager;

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

        mAdapter = createAdapter(ModalDialogType.APP);
        mRecyclerView = new RecyclerView(mActivity);
        mRecyclerView.setLayoutManager(new LinearLayoutManager(mActivity));
        mRecyclerView.setAdapter(mAdapter);
        mActivity.setContentView(mRecyclerView);
    }

    private LanguageListAdapter createAdapter(@ModalDialogType int dialogType) {
        return new LanguageListAdapter(
                mActivity,
                mProfile,
                mPrefService,
                mLanguagesManager,
                () -> mModalDialogManager,
                dialogType);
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
        mAdapter = createAdapter(ModalDialogType.APP);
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
        LanguageListAdapter detachedAdapter = createAdapter(ModalDialogType.APP);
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
        mAdapter = createAdapter(ModalDialogType.APP);
        mRecyclerView.setAdapter(mAdapter);
        mAdapter.onDataUpdated();

        // Position 0: forced ("en"), "Remove" remains enabled to trigger the managed dialog.
        ModelList forcedMenu = mAdapter.buildMenuItems(mAdapter.getItemByPosition(0), 0);
        assertNotNull(findMenuItem(forcedMenu, R.string.languages_item_option_offer_to_translate));
        ListItem forcedRemove = findMenuItem(forcedMenu, R.string.remove);
        assertNotNull(forcedRemove);
        assertTrue(forcedRemove.model.get(ListMenuItemProperties.ENABLED));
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

        // Position 0: forced ("en"), no "Offer to translate", "Remove" enabled, no Move items.
        ModelList forcedMenu = mAdapter.buildMenuItems(mAdapter.getItemByPosition(0), 0);
        assertNull(findMenuItem(forcedMenu, R.string.languages_item_option_offer_to_translate));
        ListItem forcedRemove = findMenuItem(forcedMenu, R.string.remove);
        assertNotNull(forcedRemove);
        assertTrue(forcedRemove.model.get(ListMenuItemProperties.ENABLED));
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

    @Test
    public void testRemoveDisabledWhenSingleForcedLanguage() {
        mFakeTranslateBridge =
                new FakeTranslateBridgeJni(
                        FakeTranslateBridgeJni.getSimpleLanguageItemList(),
                        Collections.emptyList(),
                        Collections.emptyList(),
                        new ArrayList<>(),
                        "en");
        mFakeTranslateBridge.setForcedLanguages(Arrays.asList("en"));
        TranslateBridgeJni.setInstanceForTesting(mFakeTranslateBridge);
        LanguagesManager.recycle();
        mLanguagesManager = LanguagesManager.getForProfile(mProfile);
        mAdapter = createAdapter(ModalDialogType.APP);
        mAdapter.onDataUpdated();

        assertEquals(1, mAdapter.getItemCount());
        ListItem forcedRemove =
                findMenuItem(
                        mAdapter.buildMenuItems(mAdapter.getItemByPosition(0), 0), R.string.remove);
        assertNotNull(forcedRemove);
        assertFalse(forcedRemove.model.get(ListMenuItemProperties.ENABLED));
    }

    @Test
    public void testRemoveForcedLanguageShowsManagedDialog() {
        mFakeTranslateBridge.setForcedLanguages(Arrays.asList("en"));
        mAdapter.onDataUpdated();

        ModelList forcedMenu = mAdapter.buildMenuItems(mAdapter.getItemByPosition(0), 0);
        ListItem forcedRemove = findMenuItem(forcedMenu, R.string.remove);
        assertNotNull(forcedRemove);

        mAdapter.onMenuItemSelected(forcedRemove.model, mAdapter.getItemByPosition(0), 0);
        // Repeated trigger while open does not queue a second dialog.
        mAdapter.onMenuItemSelected(forcedRemove.model, mAdapter.getItemByPosition(0), 0);

        ArgumentCaptor<PropertyModel> modelCaptor = ArgumentCaptor.forClass(PropertyModel.class);
        verify(mModalDialogManager, times(1))
                .showDialog(modelCaptor.capture(), eq(ModalDialogType.APP));
        PropertyModel dialogModel = modelCaptor.getValue();
        assertEquals(
                mActivity.getString(R.string.settings_languages_managed_dialog_title),
                dialogModel.get(ModalDialogProperties.TITLE));
        assertNotNull(dialogModel.get(ModalDialogProperties.TITLE_ICON));
        assertEquals(
                List.of(mActivity.getString(R.string.settings_languages_managed_dialog_body)),
                dialogModel.get(ModalDialogProperties.MESSAGE_PARAGRAPHS));
        assertEquals(
                mActivity.getString(R.string.ok),
                dialogModel.get(ModalDialogProperties.POSITIVE_BUTTON_TEXT));
        assertEquals(
                ModalDialogProperties.ButtonStyles.PRIMARY_FILLED_NO_NEGATIVE,
                dialogModel.get(ModalDialogProperties.BUTTON_STYLES));
        assertTrue(dialogModel.get(ModalDialogProperties.CANCEL_ON_TOUCH_OUTSIDE));

        dialogModel
                .get(ModalDialogProperties.CONTROLLER)
                .onClick(dialogModel, ModalDialogProperties.ButtonType.POSITIVE);
        verify(mModalDialogManager)
                .dismissDialog(dialogModel, DialogDismissalCause.POSITIVE_BUTTON_CLICKED);
        dialogModel
                .get(ModalDialogProperties.CONTROLLER)
                .onDismiss(dialogModel, DialogDismissalCause.POSITIVE_BUTTON_CLICKED);
        assertTrue(mFakeTranslateBridge.getUserAcceptLanguages(mProfile).contains("en"));

        // Removing an unforced language does not open the dialog and removes it normally.
        clearInvocations(mModalDialogManager);
        ModelList unforcedMenu = mAdapter.buildMenuItems(mAdapter.getItemByPosition(1), 1);
        ListItem unforcedRemove = findMenuItem(unforcedMenu, R.string.remove);
        assertNotNull(unforcedRemove);
        mAdapter.onMenuItemSelected(unforcedRemove.model, mAdapter.getItemByPosition(1), 1);
        verify(mModalDialogManager, never()).showDialog(any(), anyInt());
        assertFalse(mFakeTranslateBridge.getUserAcceptLanguages(mProfile).contains("sw"));
    }

    @Test
    public void testRemoveForcedLanguageWithTabDialogType() {
        mFakeTranslateBridge.setForcedLanguages(Arrays.asList("en"));
        LanguageListAdapter tabAdapter = createAdapter(ModalDialogType.TAB);
        tabAdapter.onDataUpdated();

        ListItem tabRemove =
                findMenuItem(
                        tabAdapter.buildMenuItems(tabAdapter.getItemByPosition(0), 0),
                        R.string.remove);
        assertNotNull(tabRemove);
        tabAdapter.onMenuItemSelected(tabRemove.model, tabAdapter.getItemByPosition(0), 0);
        verify(mModalDialogManager).showDialog(any(), eq(ModalDialogType.TAB));
        tabAdapter.destroy();
        verify(mModalDialogManager)
                .dismissDialog(any(), eq(DialogDismissalCause.ACTIVITY_DESTROYED));
    }
}
