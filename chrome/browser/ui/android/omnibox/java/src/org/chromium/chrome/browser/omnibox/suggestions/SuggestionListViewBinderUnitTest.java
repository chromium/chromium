// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.suggestions;

import static androidx.test.espresso.matcher.ViewMatchers.assertThat;

import static org.hamcrest.Matchers.instanceOf;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.graphics.Color;
import android.graphics.drawable.ColorDrawable;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;

import androidx.core.content.ContextCompat;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.omnibox.R;
import org.chromium.chrome.browser.omnibox.fusebox.Fusebox.FuseboxLayoutMode;
import org.chromium.chrome.browser.omnibox.styles.OmniboxResourceProvider;
import org.chromium.chrome.browser.omnibox.suggestions.SelectionController.TraversalMode;
import org.chromium.chrome.browser.omnibox.suggestions.SuggestionListViewBinder.SuggestionListViewHolder;
import org.chromium.chrome.browser.ui.theme.BrandedColorScheme;
import org.chromium.chrome.browser.ui.vertical_tabs.VerticalTabUtils;
import org.chromium.ui.base.ViewUtils;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;

import java.util.ArrayList;
import java.util.List;

/** Tests for {@link SuggestionListViewBinder}. */
@RunWith(BaseRobolectricTestRunner.class)
public class SuggestionListViewBinderUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private DropdownItemViewInfo mDropdownItem;

    private PropertyModel mListModel;
    private OmniboxSuggestionsContainer mContainer;
    private OmniboxSuggestionsDropdown mDropdown;
    private ModelList mSuggestionModels;
    private OmniboxResourceProvider mResourceProvider;
    private final Activity mActivity = Robolectric.buildActivity(Activity.class).setup().get();

    @Before
    public void setUp() {
        mSuggestionModels = new ModelList();
        mResourceProvider = new OmniboxResourceProvider(mActivity, BrandedColorScheme.APP_DEFAULT);
        mListModel =
                new PropertyModel.Builder(SuggestionListProperties.ALL_KEYS)
                        .with(SuggestionListProperties.SUGGESTION_MODELS, mSuggestionModels)
                        .with(SuggestionListProperties.RESOURCE_PROVIDER, mResourceProvider)
                        .build();

        mContainer =
                (OmniboxSuggestionsContainer)
                        LayoutInflater.from(mActivity)
                                .inflate(R.layout.suggestions_result_container, /* root= */ null);
        mDropdown = mContainer.findViewById(R.id.omnibox_suggestions_dropdown);

        PropertyModelChangeProcessor.create(
                mListModel,
                new SuggestionListViewHolder(mContainer, mDropdown),
                new SuggestionListViewBinder());
    }

    @Test
    public void suggestionsContainerVisible_zeroListItems() {
        assertEquals(0, mSuggestionModels.size());
        assertEquals(View.GONE, mContainer.getVisibility());
        assertEquals(View.GONE, mDropdown.getVisibility());

        mListModel.set(SuggestionListProperties.OMNIBOX_SESSION_ACTIVE, true);
        mListModel.set(SuggestionListProperties.CONTAINER_ALWAYS_VISIBLE, true);
        mListModel.set(SuggestionListProperties.ACTIVITY_WINDOW_FOCUSED, true);
        assertEquals(View.VISIBLE, mContainer.getVisibility());
        assertEquals(View.GONE, mDropdown.getVisibility());

        mListModel.set(SuggestionListProperties.OMNIBOX_SESSION_ACTIVE, false);
        assertEquals(View.GONE, mContainer.getVisibility());
        assertEquals(View.GONE, mDropdown.getVisibility());
    }

    @Test
    public void suggestionsContainerVisible_nonZeroListItems() {
        List<ListItem> suggestionsList = new ArrayList<>();
        suggestionsList.add(mDropdownItem);
        mSuggestionModels.set(suggestionsList);

        assertEquals(suggestionsList.size(), mSuggestionModels.size());
        assertEquals(View.GONE, mContainer.getVisibility());
        assertEquals(View.GONE, mDropdown.getVisibility());

        mListModel.set(SuggestionListProperties.OMNIBOX_SESSION_ACTIVE, true);
        mListModel.set(SuggestionListProperties.CONTAINER_ALWAYS_VISIBLE, false);
        mListModel.set(SuggestionListProperties.ACTIVITY_WINDOW_FOCUSED, true);
        assertEquals(View.VISIBLE, mContainer.getVisibility());
        assertEquals(View.VISIBLE, mDropdown.getVisibility());

        mListModel.set(SuggestionListProperties.OMNIBOX_SESSION_ACTIVE, false);
        assertEquals(View.GONE, mContainer.getVisibility());
        assertEquals(View.GONE, mDropdown.getVisibility());
    }

    @Test
    public void containerAlwaysVisible_containerPersistsAcrossWindowFocusChanges() {
        mListModel.set(SuggestionListProperties.CONTAINER_ALWAYS_VISIBLE, true);
        mListModel.set(SuggestionListProperties.OMNIBOX_SESSION_ACTIVE, true);

        // Empty list: the container stays visible regardless of focus, the dropdown stays hidden.
        mListModel.set(SuggestionListProperties.ACTIVITY_WINDOW_FOCUSED, true);
        assertVisibility(View.VISIBLE, View.GONE);
        mListModel.set(SuggestionListProperties.ACTIVITY_WINDOW_FOCUSED, false);
        assertVisibility(View.VISIBLE, View.GONE);

        // Populated list: only the dropdown follows window focus.
        populateSuggestionModels();
        assertVisibility(View.VISIBLE, View.GONE);
        mListModel.set(SuggestionListProperties.ACTIVITY_WINDOW_FOCUSED, true);
        assertVisibility(View.VISIBLE, View.VISIBLE);
        mListModel.set(SuggestionListProperties.ACTIVITY_WINDOW_FOCUSED, false);
        assertVisibility(View.VISIBLE, View.GONE);
    }

    @Test
    public void containerAlwaysVisible_hiddenWhenOmniboxSessionEnds() {
        populateSuggestionModels();
        mListModel.set(SuggestionListProperties.CONTAINER_ALWAYS_VISIBLE, true);
        mListModel.set(SuggestionListProperties.ACTIVITY_WINDOW_FOCUSED, true);
        mListModel.set(SuggestionListProperties.OMNIBOX_SESSION_ACTIVE, true);
        assertVisibility(View.VISIBLE, View.VISIBLE);

        mListModel.set(SuggestionListProperties.OMNIBOX_SESSION_ACTIVE, false);
        assertVisibility(View.GONE, View.GONE);
    }

    @Test
    public void suggestionsDropdownVisible_onTopResumedPosition() {
        assertEquals(0, mSuggestionModels.size());
        assertEquals(View.GONE, mContainer.getVisibility());
        assertEquals(View.GONE, mDropdown.getVisibility());

        mListModel.set(SuggestionListProperties.OMNIBOX_SESSION_ACTIVE, true);
        mListModel.set(SuggestionListProperties.CONTAINER_ALWAYS_VISIBLE, true);
        mListModel.set(SuggestionListProperties.ACTIVITY_WINDOW_FOCUSED, true);
        assertEquals(View.VISIBLE, mContainer.getVisibility());
        assertEquals(View.GONE, mDropdown.getVisibility());
    }

    @Test
    public void suggestionsDropdownVisible_activityWindowFocused() {
        List<ListItem> suggestionsList = new ArrayList<>();
        suggestionsList.add(mDropdownItem);
        mSuggestionModels.set(suggestionsList);

        mListModel.set(SuggestionListProperties.OMNIBOX_SESSION_ACTIVE, true);
        mListModel.set(SuggestionListProperties.ACTIVITY_WINDOW_FOCUSED, true);
        assertEquals(View.VISIBLE, mContainer.getVisibility());
        assertEquals(View.VISIBLE, mDropdown.getVisibility());

        mListModel.set(SuggestionListProperties.ACTIVITY_WINDOW_FOCUSED, false);
        assertEquals(View.VISIBLE, mContainer.getVisibility());
        assertEquals(View.GONE, mDropdown.getVisibility());
    }

    @Test
    public void suggestionsContainerNotVisible_colorScheme() {
        mListModel.set(SuggestionListProperties.IS_LARGE_SCREEN, true);
        mResourceProvider.setBrandedColorScheme(BrandedColorScheme.APP_DEFAULT);
        mListModel.set(SuggestionListProperties.COLOR_SCHEME, BrandedColorScheme.APP_DEFAULT);
        mListModel.set(SuggestionListProperties.CONTAINER_ALWAYS_VISIBLE, false);
        assertEquals(0, ((ColorDrawable) mContainer.getBackground()).getAlpha());
        // On large screens the dropdown owns the opaque background instead.
        assertEquals(
                ContextCompat.getColor(mActivity, R.color.omnibox_suggestion_dropdown_bg),
                ((ColorDrawable) mDropdown.getBackground()).getColor());
    }

    @Test
    public void suggestionsContainerVisible_incognitoColorScheme() {
        mResourceProvider.setBrandedColorScheme(BrandedColorScheme.INCOGNITO);
        mListModel.set(SuggestionListProperties.COLOR_SCHEME, BrandedColorScheme.INCOGNITO);
        mListModel.set(SuggestionListProperties.CONTAINER_ALWAYS_VISIBLE, true);

        assertThat(mContainer.getBackground(), instanceOf(ColorDrawable.class));
        ColorDrawable background = (ColorDrawable) mContainer.getBackground();
        assertEquals(
                mActivity.getColor(R.color.omnibox_dropdown_bg_incognito), background.getColor());
        assertEquals(Color.TRANSPARENT, ((ColorDrawable) mDropdown.getBackground()).getColor());
    }

    @Test
    public void suggestionsContainerVisible_nonIncognitoColorScheme() {
        mResourceProvider.setBrandedColorScheme(BrandedColorScheme.APP_DEFAULT);
        mListModel.set(SuggestionListProperties.COLOR_SCHEME, BrandedColorScheme.APP_DEFAULT);
        mListModel.set(SuggestionListProperties.CONTAINER_ALWAYS_VISIBLE, true);

        assertThat(mContainer.getBackground(), instanceOf(ColorDrawable.class));
        ColorDrawable background = (ColorDrawable) mContainer.getBackground();
        assertEquals(
                ContextCompat.getColor(mActivity, R.color.omnibox_suggestion_dropdown_bg),
                background.getColor());
        // The container is sized to the viewport on phones, so the dropdown stays transparent to
        // avoid painting the same color twice.
        assertEquals(Color.TRANSPARENT, ((ColorDrawable) mDropdown.getBackground()).getColor());
    }

    @Test
    public void suggestionsContainerVisible_popoverLayoutMode() {
        mListModel.set(
                SuggestionListProperties.FUSEBOX_LAYOUT_MODE,
                FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        mResourceProvider.setBrandedColorScheme(BrandedColorScheme.INCOGNITO);
        mListModel.set(SuggestionListProperties.COLOR_SCHEME, BrandedColorScheme.INCOGNITO);
        mListModel.set(SuggestionListProperties.CONTAINER_ALWAYS_VISIBLE, true);

        assertThat(mContainer.getBackground(), instanceOf(ColorDrawable.class));
        ColorDrawable background = (ColorDrawable) mContainer.getBackground();
        assertEquals(
                mResourceProvider.getSuggestionBackgroundColor(
                        FuseboxLayoutMode.SUGGESTIONS_POPOVER, /* isDropdownContainer= */ true),
                background.getColor());
        assertEquals(Color.TRANSPARENT, ((ColorDrawable) mDropdown.getBackground()).getColor());
    }

    @Test
    public void suggestionsContainerVisible_popoverLayoutMode_largeScreen() {
        // Popover mode wins over the large-screen rule: the container (hosting the reparented
        // LocationBar) owns the background and the dropdown stays transparent.
        mListModel.set(SuggestionListProperties.IS_LARGE_SCREEN, true);
        mListModel.set(
                SuggestionListProperties.FUSEBOX_LAYOUT_MODE,
                FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        mListModel.set(SuggestionListProperties.COLOR_SCHEME, BrandedColorScheme.APP_DEFAULT);
        mListModel.set(SuggestionListProperties.CONTAINER_ALWAYS_VISIBLE, true);

        assertEquals(
                mResourceProvider.getSuggestionBackgroundColor(
                        FuseboxLayoutMode.SUGGESTIONS_POPOVER, /* isDropdownContainer= */ true),
                ((ColorDrawable) mContainer.getBackground()).getColor());
        assertEquals(Color.TRANSPARENT, ((ColorDrawable) mDropdown.getBackground()).getColor());
    }

    @Test
    public void suggestionList_resetSelectionWhenItemsInserted() {
        var controller =
                (RecyclerViewSelectionController) mDropdown.getSelectionControllerForTesting();
        controller.addVirtualView(0, isSelected -> {});
        assertTrue(mDropdown.selectFirstItem());
        assertEquals(Integer.valueOf(0), mDropdown.getSelectedIndex());

        List<ListItem> suggestionsList = new ArrayList<>();
        suggestionsList.add(mDropdownItem);
        mSuggestionModels.set(suggestionsList);
        assertNull(mDropdown.getSelectedIndex());
    }

    @Test
    public void selectionMode() {
        mListModel.set(SuggestionListProperties.SELECTION_MODE, TraversalMode.WRAPPING);
        assertEquals(
                TraversalMode.WRAPPING, mDropdown.getSelectionControllerForTesting().mMode);

        mListModel.set(
                SuggestionListProperties.SELECTION_MODE, TraversalMode.WRAPPING_WITH_SENTINEL);
        assertEquals(
                TraversalMode.WRAPPING_WITH_SENTINEL,
                mDropdown.getSelectionControllerForTesting().mMode);
    }

    @Test
    public void applyMarginForLeftSideBarProperty_updatesContainerMargin() {
        int widthPx = ViewUtils.dpToPx(mActivity, VerticalTabUtils.SIDE_UI_CONTAINER_WIDTH_DP);
        int collapsedWidthPx =
                ViewUtils.dpToPx(mActivity, VerticalTabUtils.SIDE_UI_CONTAINER_COLLAPSED_WIDTH_DP);

        mListModel.set(SuggestionListProperties.APPLY_MARGIN_FOR_LEFT_SIDE_BAR, true);
        mListModel.set(SuggestionListProperties.LEFT_SIDE_BAR_MARGIN_PX, widthPx);
        ViewGroup.MarginLayoutParams layoutParams =
                (ViewGroup.MarginLayoutParams) mContainer.getLayoutParams();
        assertNotNull(layoutParams);
        assertEquals(widthPx, layoutParams.leftMargin);

        mListModel.set(SuggestionListProperties.LEFT_SIDE_BAR_MARGIN_PX, collapsedWidthPx);
        layoutParams = (ViewGroup.MarginLayoutParams) mContainer.getLayoutParams();
        assertNotNull(layoutParams);
        assertEquals(collapsedWidthPx, layoutParams.leftMargin);
    }

    @Test
    public void applyVerticalPadding() {
        mListModel.set(SuggestionListProperties.APPLY_VERTICAL_PADDING, false);
        assertEquals(0, mDropdown.getPaddingTop());
        assertEquals(0, mDropdown.getPaddingBottom());

        mListModel.set(SuggestionListProperties.APPLY_VERTICAL_PADDING, true);
        assertEquals(mResourceProvider.getDropdownTopPadding(), mDropdown.getPaddingTop());
        assertEquals(mResourceProvider.getDropdownBottomPadding(), mDropdown.getPaddingBottom());
    }

    private void populateSuggestionModels() {
        List<ListItem> suggestionsList = new ArrayList<>();
        suggestionsList.add(mDropdownItem);
        mSuggestionModels.set(suggestionsList);
    }

    private void assertVisibility(int containerVisibility, int dropdownVisibility) {
        assertEquals(containerVisibility, mContainer.getVisibility());
        assertEquals(dropdownVisibility, mDropdown.getVisibility());
    }
}
