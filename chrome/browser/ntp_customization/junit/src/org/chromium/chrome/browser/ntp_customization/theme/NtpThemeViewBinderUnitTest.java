// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ntp_customization.theme;

import static org.junit.Assert.assertEquals;
import static org.mockito.Mockito.verify;

import static org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils.NtpBackgroundType.DEFAULT;
import static org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils.NtpBackgroundType.THEME_COLLECTION;

import android.content.Context;
import android.graphics.drawable.Drawable;
import android.util.Pair;
import android.view.ContextThemeWrapper;
import android.view.LayoutInflater;
import android.view.View;
import android.widget.ImageView;

import androidx.test.core.app.ApplicationProvider;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.ntp_customization.R;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;

/** Tests for {@link NtpThemeViewBinder}. */
@RunWith(BaseRobolectricTestRunner.class)
public class NtpThemeViewBinderUnitTest {

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private View.OnClickListener mOnClickListener;

    private Context mContext;
    private PropertyModel mModel;
    private NtpThemeBottomSheetView mView;

    @Before
    public void setUp() {
        mContext =
                new ContextThemeWrapper(
                        ApplicationProvider.getApplicationContext(),
                        R.style.Theme_BrowserUI_DayNight);
        mView =
                (NtpThemeBottomSheetView)
                        LayoutInflater.from(mContext)
                                .inflate(
                                        R.layout.ntp_customization_theme_bottom_sheet_layout,
                                        null,
                                        false);
        mModel = new PropertyModel(NtpThemeProperty.THEME_KEYS);
    }

    @Test
    public void testLearnMoreButtonClickListener() {
        PropertyModelChangeProcessor.create(
                mModel, mView, NtpThemeViewBinder::bindThemeBottomSheet);

        mModel.set(NtpThemeProperty.LEARN_MORE_BUTTON_CLICK_LISTENER, mOnClickListener);
        ImageView learnMoreButton = mView.findViewById(R.id.learn_more_button);
        learnMoreButton.performClick();
        verify(mOnClickListener).onClick(learnMoreButton);
    }

    @Test
    public void testIsSectionSelected() {
        PropertyModelChangeProcessor.create(
                mModel, mView, NtpThemeViewBinder::bindThemeBottomSheet);

        View trailingIcon = mView.getItemBySectionType(DEFAULT).findViewById(R.id.trailing_icon);

        Pair<Integer, Boolean> pair = new Pair<>(DEFAULT, true);
        mModel.set(NtpThemeProperty.IS_SECTION_SELECTED, pair);
        assertEquals(View.VISIBLE, trailingIcon.getVisibility());

        pair = new Pair<>(DEFAULT, false);
        mModel.set(NtpThemeProperty.IS_SECTION_SELECTED, pair);
        assertEquals(View.INVISIBLE, trailingIcon.getVisibility());
    }

    @Test
    public void testSectionOnClickListener() {
        PropertyModelChangeProcessor.create(
                mModel, mView, NtpThemeViewBinder::bindThemeBottomSheet);

        final Pair<Integer, View.OnClickListener> pair = new Pair<>(DEFAULT, mOnClickListener);
        mModel.set(NtpThemeProperty.SECTION_ON_CLICK_LISTENER, pair);
        View defaultSection = mView.getItemBySectionType(DEFAULT);
        defaultSection.performClick();
        verify(mOnClickListener).onClick(defaultSection);
    }

    @Test
    public void testLeadingIconForThemeCollections() {
        PropertyModelChangeProcessor.create(
                mModel, mView, NtpThemeViewBinder::bindThemeBottomSheet);

        Drawable primaryDrawable =
                mContext.getDrawable(R.drawable.upload_an_image_icon_for_theme_bottom_sheet);
        Drawable secondaryDrawable =
                mContext.getDrawable(R.drawable.upload_an_image_icon_for_theme_bottom_sheet);
        final Pair<Drawable, Drawable> pair = new Pair<>(primaryDrawable, secondaryDrawable);
        mModel.set(NtpThemeProperty.LEADING_ICON_FOR_THEME_COLLECTIONS, pair);
        View leadingIcon =
                mView.getItemBySectionType(THEME_COLLECTION).findViewById(R.id.leading_icon);
        ImageView primaryImage = leadingIcon.findViewById(R.id.primary_image);
        ImageView secondaryImage = leadingIcon.findViewById(R.id.secondary_image);
        assertEquals(primaryDrawable, primaryImage.getDrawable());
        assertEquals(secondaryDrawable, secondaryImage.getDrawable());
    }
}
