// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar.account_menu;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.verify;

import android.app.Activity;
import android.graphics.Color;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.RippleDrawable;
import android.view.LayoutInflater;
import android.view.View;
import android.view.View.OnClickListener;
import android.view.ViewGroup.MarginLayoutParams;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.TextView;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.signin.services.DisplayableProfileData;
import org.chromium.chrome.browser.toolbar.R;
import org.chromium.chrome.browser.toolbar.account_menu.AccountMenuProperties.IdentityCardProperties;
import org.chromium.chrome.browser.toolbar.account_menu.AccountMenuProperties.MenuItemProperties;
import org.chromium.chrome.browser.toolbar.account_menu.AccountMenuProperties.ProfileRowProperties;
import org.chromium.chrome.browser.toolbar.account_menu.AccountMenuProperties.PromoCardProperties;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.google_apis.gaia.CoreAccountId;
import org.chromium.google_apis.gaia.GaiaId;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;

/** Unit tests for {@link AccountMenuViewBinder}. */
@RunWith(BaseRobolectricTestRunner.class)
public class AccountMenuViewBinderTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private OnClickListener mClickListener;

    private Activity mActivity;
    private Drawable mAvatar;
    private TextView mItemView;
    private PropertyModel mModel;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        mAvatar = new ColorDrawable(Color.BLUE);
        mItemView =
                (TextView)
                        LayoutInflater.from(mActivity)
                                .inflate(
                                        R.layout.account_menu_item,
                                        new FrameLayout(mActivity),
                                        false);
        mModel = new PropertyModel(MenuItemProperties.ALL_KEYS);
        PropertyModelChangeProcessor.create(mModel, mItemView, AccountMenuViewBinder::bindMenuItem);
    }

    @Test
    public void testBindTitle() {
        mModel.set(MenuItemProperties.TITLE_ID, R.string.menu_passwords_and_autofill);
        assertEquals(
                mActivity.getString(R.string.menu_passwords_and_autofill),
                mItemView.getText().toString());
    }

    @Test
    public void testBindStartIcon() {
        mModel.set(MenuItemProperties.START_ICON_ID, R.drawable.ic_password_manager_24dp);
        assertNotNull(mItemView.getCompoundDrawablesRelative()[0]);
    }

    @Test
    public void testBindStartIcon_showIconBadge_togglesTintList() {
        mModel.set(MenuItemProperties.START_ICON_ID, R.drawable.ic_password_manager_24dp);
        assertNotNull(mItemView.getCompoundDrawableTintList());

        mModel.set(MenuItemProperties.SHOW_ICON_BADGE, true);
        assertNull(mItemView.getCompoundDrawableTintList());

        mModel.set(MenuItemProperties.SHOW_ICON_BADGE, false);
        assertNotNull(mItemView.getCompoundDrawableTintList());
    }

    @Test
    public void testBindClickListener() {
        mModel.set(MenuItemProperties.CLICK_LISTENER, mClickListener);
        mItemView.performClick();
        verify(mClickListener).onClick(mItemView);
    }

    @Test
    public void testBindManageGoogleAccount() {
        mModel.set(MenuItemProperties.TITLE_ID, R.string.manage_your_google_account);
        mModel.set(MenuItemProperties.START_ICON_ID, R.drawable.ic_google_services_24dp);
        assertEquals(
                mActivity.getString(R.string.manage_your_google_account),
                mItemView.getText().toString());
        assertNotNull(mItemView.getCompoundDrawablesRelative()[0]);
    }

    // TODO(crbug.com/565733817): Add a render test for menu item section boundaries.
    @Test
    @EnableFeatures(SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_REFINEMENTS)
    public void testBindMenuItem_sectionBoundaries() {
        mModel.set(MenuItemProperties.IS_SECTION_TOP, true);
        assertTrue(mItemView.getBackground() instanceof RippleDrawable);

        int expectedHorizontalMargin =
                mActivity.getResources().getDimensionPixelSize(R.dimen.settings_item_margin);
        int expectedVerticalMargin =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.settings_item_container_vertical_margin);
        MarginLayoutParams layoutParams = (MarginLayoutParams) mItemView.getLayoutParams();
        assertEquals(expectedHorizontalMargin, layoutParams.leftMargin);
        assertEquals(expectedHorizontalMargin, layoutParams.rightMargin);
        assertEquals(expectedVerticalMargin, layoutParams.topMargin);
        assertEquals(expectedVerticalMargin, layoutParams.bottomMargin);

        mModel.set(MenuItemProperties.IS_SECTION_BOTTOM, true);
        int expectedSectionBottomMargin =
                expectedVerticalMargin
                        + mActivity
                                .getResources()
                                .getDimensionPixelSize(R.dimen.settings_section_bottom_margin);
        assertEquals(expectedSectionBottomMargin, layoutParams.bottomMargin);
    }

    @Test
    @DisableFeatures(SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_REFINEMENTS)
    public void testBindMenuItem_legacyPadding() {
        mModel.set(MenuItemProperties.IS_SECTION_TOP, false);
        int expectedLegacyPadding =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.account_menu_horizontal_padding_legacy);
        assertEquals(expectedLegacyPadding, mItemView.getPaddingStart());
        assertEquals(expectedLegacyPadding, mItemView.getPaddingEnd());
    }

    @Test
    public void testBindPromoCard_onSigninClickListener() {
        View promoView =
                LayoutInflater.from(mActivity).inflate(R.layout.account_menu_promo_card, null);
        View signinButton = promoView.findViewById(R.id.account_menu_signin_button);

        PropertyModel model =
                new PropertyModel.Builder(PromoCardProperties.ALL_KEYS)
                        .with(PromoCardProperties.ON_SIGNIN_CLICK_LISTENER, mClickListener)
                        .build();
        PropertyModelChangeProcessor.create(model, promoView, AccountMenuViewBinder::bindPromoCard);

        signinButton.performClick();
        verify(mClickListener).onClick(signinButton);
    }

    @Test
    public void testBindIdentityCard() {
        View cardView =
                bindIdentityCard(
                        "John Doe", "test@gmail.com", /* hasDisplayableEmailAddress= */ true);
        ImageView avatarView = cardView.findViewById(R.id.account_menu_identity_avatar);
        TextView nameView = cardView.findViewById(R.id.account_menu_identity_name);
        TextView emailView = cardView.findViewById(R.id.account_menu_identity_email);

        assertEquals(mAvatar, avatarView.getDrawable());
        assertEquals("John Doe", nameView.getText().toString());
        assertEquals("test@gmail.com", emailView.getText().toString());
        assertEquals(View.VISIBLE, emailView.getVisibility());
        assertEquals(
                View.GONE, cardView.findViewById(R.id.account_menu_managed_header).getVisibility());
    }

    @Test
    public void testBindIdentityCard_emptyFullName_fallsBackToEmail() {
        View cardView =
                bindIdentityCard(
                        /* fullName= */ null,
                        "test@gmail.com",
                        /* hasDisplayableEmailAddress= */ true);
        TextView nameView = cardView.findViewById(R.id.account_menu_identity_name);
        TextView emailView = cardView.findViewById(R.id.account_menu_identity_email);

        assertEquals("test@gmail.com", nameView.getText().toString());
        assertEquals(View.GONE, emailView.getVisibility());
    }

    @Test
    public void testBindIdentityCard_nonDisplayableEmail() {
        View cardView =
                bindIdentityCard(
                        "Child User", "test@gmail.com", /* hasDisplayableEmailAddress= */ false);
        TextView nameView = cardView.findViewById(R.id.account_menu_identity_name);
        TextView emailView = cardView.findViewById(R.id.account_menu_identity_email);

        assertEquals("Child User", nameView.getText().toString());
        assertEquals(View.GONE, emailView.getVisibility());
    }

    @Test
    public void testBindIdentityCard_nonDisplayableEmailAndEmptyFullName() {
        View cardView =
                bindIdentityCard(
                        /* fullName= */ null,
                        "test@gmail.com",
                        /* hasDisplayableEmailAddress= */ false);
        TextView nameView = cardView.findViewById(R.id.account_menu_identity_name);
        TextView emailView = cardView.findViewById(R.id.account_menu_identity_email);

        assertEquals(
                mActivity.getString(
                        org.chromium.chrome.browser.signin.services.R.string
                                .default_google_account_username),
                nameView.getText().toString());
        assertEquals(View.GONE, emailView.getVisibility());
    }

    @Test
    public void testBindIdentityCard_managed() {
        View cardView =
                bindIdentityCard(
                        "Test User",
                        "test@gmail.com",
                        /* hasDisplayableEmailAddress= */ true,
                        /* shouldDisplayManagedHeader= */ true,
                        mClickListener);
        View managedHeader = cardView.findViewById(R.id.account_menu_managed_header);
        assertEquals(View.VISIBLE, managedHeader.getVisibility());
        assertTrue(managedHeader.getBackground() instanceof RippleDrawable);
        TextView managedTextView = cardView.findViewById(R.id.account_menu_managed_text);
        assertEquals(
                mActivity.getString(R.string.account_menu_managed_header),
                managedTextView.getText().toString());

        managedHeader.performClick();
        verify(mClickListener).onClick(managedHeader);
    }

    private View bindIdentityCard(
            @Nullable String fullName, String email, boolean hasDisplayableEmailAddress) {
        return bindIdentityCard(
                fullName,
                email,
                hasDisplayableEmailAddress,
                /* shouldDisplayManagedHeader= */ false,
                /* onManagedHeaderClickListener= */ null);
    }

    private View bindIdentityCard(
            @Nullable String fullName,
            String email,
            boolean hasDisplayableEmailAddress,
            boolean shouldDisplayManagedHeader,
            @Nullable OnClickListener onManagedHeaderClickListener) {
        DisplayableProfileData profileData =
                new DisplayableProfileData(
                        new CoreAccountId(new GaiaId("account_id")),
                        email,
                        mAvatar,
                        fullName,
                        /* givenName= */ null,
                        hasDisplayableEmailAddress,
                        /* hasAiTierRing= */ false,
                        /* aiSubscriptionTier= */ 0);
        View cardView =
                LayoutInflater.from(mActivity).inflate(R.layout.account_menu_identity_card, null);
        PropertyModel model =
                IdentityCardProperties.createModel(
                        profileData, shouldDisplayManagedHeader, onManagedHeaderClickListener);
        PropertyModelChangeProcessor.create(
                model, cardView, AccountMenuViewBinder::bindIdentityCard);
        return cardView;
    }

    @Test
    public void testBindProfileRow() {
        TextView rowView =
                (TextView)
                        LayoutInflater.from(mActivity)
                                .inflate(
                                        R.layout.account_menu_item,
                                        new FrameLayout(mActivity),
                                        false);
        PropertyModel model =
                ProfileRowProperties.createModel(
                        "Profile 1", /* isSectionTop= */ true, /* isSectionBottom= */ true);
        PropertyModelChangeProcessor.create(model, rowView, AccountMenuViewBinder::bindProfileRow);

        assertEquals("Profile 1", rowView.getText().toString());
        assertNotNull(rowView.getCompoundDrawablesRelative()[0]);
    }
}
