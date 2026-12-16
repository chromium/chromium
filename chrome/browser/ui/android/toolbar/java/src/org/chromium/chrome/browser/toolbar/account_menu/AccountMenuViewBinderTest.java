// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar.account_menu;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.doReturn;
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
import org.chromium.chrome.browser.subscription_eligibility.AiSubscriptionTierNames;
import org.chromium.chrome.browser.subscription_eligibility.AiSubscriptionTierNamesJni;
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
// The AI tier ring tests enable them.
@DisableFeatures({
    SigninFeatures.ENABLE_AI_SUBSCRIPTION_AVATAR_RING,
    SigninFeatures.AI_SUBSCRIPTION_AVATAR_RING_FOLLOWUP
})
public class AccountMenuViewBinderTest {
    private static final String FULL_NAME = "John Doe";
    private static final String EMAIL = "test@gmail.com";
    private static final String TIER_SHORT_NAME = "Tier";
    private static final String TIER_FULL_NAME = "Tier name";
    // Any tier: the tier is an opaque value from the server, and the tests mock its names for any
    // tier.
    private static final int AI_SUBSCRIPTION_TIER = 1;

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private OnClickListener mClickListener;
    @Mock private AiSubscriptionTierNames.Natives mTierNamesJni;

    private Activity mActivity;
    private Drawable mAvatar;
    private TextView mItemView;
    private PropertyModel mModel;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        mAvatar = new ColorDrawable(Color.BLUE);
        AiSubscriptionTierNamesJni.setInstanceForTesting(mTierNamesJni);
        doReturn(TIER_SHORT_NAME).when(mTierNamesJni).getShortName(anyInt());
        doReturn(TIER_FULL_NAME).when(mTierNamesJni).getFullName(anyInt());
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

    @Test
    public void testBindIdentityCard_withoutAiTierRing_noPillNorMembership() {
        View cardView = bindIdentityCard(FULL_NAME, EMAIL, /* hasDisplayableEmailAddress= */ true);

        assertEquals(
                View.GONE,
                cardView.findViewById(R.id.account_menu_identity_ai_tier_pill).getVisibility());
        assertNoMembershipDescription(cardView, /* nameIsHeading= */ false);
    }

    @Test
    @EnableFeatures({
        SigninFeatures.ENABLE_AI_SUBSCRIPTION_AVATAR_RING,
        SigninFeatures.AI_SUBSCRIPTION_AVATAR_RING_FOLLOWUP
    })
    public void testBindIdentityCard_aiTierRing_showsPillAndMembership() {
        View cardView =
                bindView(
                        R.layout.account_menu_identity_card,
                        createModel(FULL_NAME, /* hasAiTierRing= */ true));

        assertPill(cardView, TIER_SHORT_NAME);
        assertMembershipDescription(cardView, getDescriptionWithTier(FULL_NAME));
    }

    @Test
    @EnableFeatures({
        SigninFeatures.ENABLE_AI_SUBSCRIPTION_AVATAR_RING,
        SigninFeatures.AI_SUBSCRIPTION_AVATAR_RING_FOLLOWUP
    })
    public void testBindIdentityCard_aiTierRingLegacyLayout_showsPillAndMembership() {
        View cardView =
                bindView(
                        R.layout.account_menu_identity_card_legacy,
                        createModel(FULL_NAME, /* hasAiTierRing= */ true));

        assertPill(cardView, TIER_SHORT_NAME);
        assertMembershipDescription(cardView, getDescriptionWithTier(FULL_NAME));
    }

    @Test
    @EnableFeatures({
        SigninFeatures.ENABLE_AI_SUBSCRIPTION_AVATAR_RING,
        SigninFeatures.AI_SUBSCRIPTION_AVATAR_RING_FOLLOWUP
    })
    public void testBindIdentityCard_aiTierRingWithoutFullName_emailWithMembership() {
        View cardView =
                bindView(
                        R.layout.account_menu_identity_card,
                        createModel(/* fullName= */ null, /* hasAiTierRing= */ true));

        assertMembershipDescription(cardView, getDescriptionWithTier(EMAIL));
    }

    @Test
    @EnableFeatures({
        SigninFeatures.ENABLE_AI_SUBSCRIPTION_AVATAR_RING,
        SigninFeatures.AI_SUBSCRIPTION_AVATAR_RING_FOLLOWUP
    })
    public void
            testBindIdentityCard_aiTierRingWithoutFullNameNorEmail_fallbackNameWithMembership() {
        PropertyModel model =
                IdentityCardProperties.createModel(
                        createProfileData(
                                /* fullName= */ null,
                                /* hasDisplayableEmailAddress= */ false,
                                /* hasAiTierRing= */ true));
        View cardView = bindView(R.layout.account_menu_identity_card, model);

        String fallbackName =
                mActivity.getString(
                        org.chromium.chrome.browser.signin.services.R.string
                                .default_google_account_username);
        assertMembershipDescription(cardView, getDescriptionWithTier(fallbackName));
    }

    @Test
    @EnableFeatures({
        SigninFeatures.ENABLE_AI_SUBSCRIPTION_AVATAR_RING,
        SigninFeatures.AI_SUBSCRIPTION_AVATAR_RING_FOLLOWUP
    })
    public void testBindIdentityCard_aiTierRingWithoutTierName_genericMembership() {
        doReturn("").when(mTierNamesJni).getShortName(anyInt());
        View cardView =
                bindView(
                        R.layout.account_menu_identity_card,
                        createModel(FULL_NAME, /* hasAiTierRing= */ true));

        assertEquals(
                View.GONE,
                cardView.findViewById(R.id.account_menu_identity_ai_tier_pill).getVisibility());
        assertMembershipDescription(cardView, getDescriptionWithMembership(FULL_NAME));
    }

    @Test
    @EnableFeatures({
        SigninFeatures.ENABLE_AI_SUBSCRIPTION_AVATAR_RING,
        SigninFeatures.AI_SUBSCRIPTION_AVATAR_RING_FOLLOWUP
    })
    public void testBindIdentityCard_aiTierRingWithoutTierFullName_showsPillAndGenericMembership() {
        // E.g. the server overrides the full name with an empty name.
        doReturn("").when(mTierNamesJni).getFullName(anyInt());
        View cardView =
                bindView(
                        R.layout.account_menu_identity_card,
                        createModel(FULL_NAME, /* hasAiTierRing= */ true));

        assertPill(cardView, TIER_SHORT_NAME);
        assertMembershipDescription(cardView, getDescriptionWithMembership(FULL_NAME));
    }

    @Test
    @EnableFeatures({
        SigninFeatures.ENABLE_AI_SUBSCRIPTION_AVATAR_RING,
        SigninFeatures.AI_SUBSCRIPTION_AVATAR_RING_FOLLOWUP
    })
    public void testBindIdentityCard_aiTierRingHidden_noPillNorMembership() {
        // E.g. there is an identity error, or the account has no tier.
        View cardView =
                bindView(
                        R.layout.account_menu_identity_card,
                        createModel(FULL_NAME, /* hasAiTierRing= */ false));

        assertEquals(
                View.GONE,
                cardView.findViewById(R.id.account_menu_identity_ai_tier_pill).getVisibility());
        assertNoMembershipDescription(cardView, /* nameIsHeading= */ true);
    }

    @Test
    @EnableFeatures({
        SigninFeatures.ENABLE_AI_SUBSCRIPTION_AVATAR_RING,
        SigninFeatures.AI_SUBSCRIPTION_AVATAR_RING_FOLLOWUP
    })
    public void testBindIdentityCard_aiTierRingLost_removesPillAndMembership() {
        PropertyModel model = createModel(FULL_NAME, /* hasAiTierRing= */ true);
        View cardView = bindView(R.layout.account_menu_identity_card, model);

        model.set(
                IdentityCardProperties.PROFILE_DATA,
                createProfileData(
                        FULL_NAME,
                        /* hasDisplayableEmailAddress= */ true,
                        /* hasAiTierRing= */ false));

        assertEquals(
                View.GONE,
                cardView.findViewById(R.id.account_menu_identity_ai_tier_pill).getVisibility());
        assertNoMembershipDescription(cardView, /* nameIsHeading= */ true);

        model.set(
                IdentityCardProperties.PROFILE_DATA,
                createProfileData(
                        FULL_NAME,
                        /* hasDisplayableEmailAddress= */ true,
                        /* hasAiTierRing= */ true));

        assertPill(cardView, TIER_SHORT_NAME);
        assertMembershipDescription(cardView, getDescriptionWithTier(FULL_NAME));
    }

    private static void assertPill(View cardView, String tierShortName) {
        TextView pill = cardView.findViewById(R.id.account_menu_identity_ai_tier_pill);
        assertEquals(View.VISIBLE, pill.getVisibility());
        assertEquals(tierShortName, pill.getText().toString());
    }

    /** Checks that the name is a heading, and that screen readers hear the membership after it. */
    private static void assertMembershipDescription(View cardView, String description) {
        TextView nameView = cardView.findViewById(R.id.account_menu_identity_name);
        assertEquals(description, nameView.getContentDescription().toString());
        assertTrue(nameView.isAccessibilityHeading());
    }

    /** Checks that screen readers read the name's text, without the membership. */
    private static void assertNoMembershipDescription(View cardView, boolean nameIsHeading) {
        TextView nameView = cardView.findViewById(R.id.account_menu_identity_name);
        assertNull(nameView.getContentDescription());
        assertEquals(nameIsHeading, nameView.isAccessibilityHeading());
    }

    private String getDescriptionWithTier(String primaryText) {
        return mActivity.getString(
                R.string.account_settings_card_description_single_line_with_tier,
                primaryText,
                TIER_FULL_NAME);
    }

    private String getDescriptionWithMembership(String primaryText) {
        return mActivity.getString(
                R.string.account_settings_card_description_single_line_with_membership,
                primaryText);
    }

    private DisplayableProfileData createProfileData(
            @Nullable String fullName, boolean hasDisplayableEmailAddress, boolean hasAiTierRing) {
        return new DisplayableProfileData(
                new CoreAccountId(new GaiaId("account_id")),
                EMAIL,
                mAvatar,
                fullName,
                /* givenName= */ null,
                hasDisplayableEmailAddress,
                hasAiTierRing,
                AI_SUBSCRIPTION_TIER);
    }

    /** Returns the model of the identity card of an account with a displayable email. */
    private PropertyModel createModel(@Nullable String fullName, boolean hasAiTierRing) {
        return IdentityCardProperties.createModel(
                createProfileData(fullName, /* hasDisplayableEmailAddress= */ true, hasAiTierRing));
    }

    private View bindView(int layoutId, PropertyModel model) {
        View cardView = LayoutInflater.from(mActivity).inflate(layoutId, null);
        PropertyModelChangeProcessor.create(
                model, cardView, AccountMenuViewBinder::bindIdentityCard);
        return cardView;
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
                        "Profile 1",
                        /* avatar= */ null,
                        mClickListener,
                        /* isSectionTop= */ true,
                        /* isSectionBottom= */ true);
        PropertyModelChangeProcessor.create(model, rowView, AccountMenuViewBinder::bindProfileRow);

        assertEquals("Profile 1", rowView.getText().toString());
        assertNotNull(rowView.getCompoundDrawablesRelative()[0]);

        rowView.performClick();
        verify(mClickListener).onClick(rowView);
    }

    @Test
    public void testBindProfileRow_avatarTogglesTintList() {
        TextView rowView =
                (TextView)
                        LayoutInflater.from(mActivity)
                                .inflate(
                                        R.layout.account_menu_item,
                                        new FrameLayout(mActivity),
                                        false);
        PropertyModel model =
                ProfileRowProperties.createModel(
                        "Profile 1",
                        /* avatar= */ null,
                        mClickListener,
                        /* isSectionTop= */ true,
                        /* isSectionBottom= */ true);
        PropertyModelChangeProcessor.create(model, rowView, AccountMenuViewBinder::bindProfileRow);

        assertNotNull(rowView.getCompoundDrawablesRelative()[0]);
        assertNotNull(rowView.getCompoundDrawableTintList());

        model.set(ProfileRowProperties.AVATAR, mAvatar);
        assertEquals(mAvatar, rowView.getCompoundDrawablesRelative()[0]);
        assertNull(rowView.getCompoundDrawableTintList());

        model.set(ProfileRowProperties.AVATAR, null);
        assertNotNull(rowView.getCompoundDrawablesRelative()[0]);
        assertNotNull(rowView.getCompoundDrawableTintList());
    }
}
