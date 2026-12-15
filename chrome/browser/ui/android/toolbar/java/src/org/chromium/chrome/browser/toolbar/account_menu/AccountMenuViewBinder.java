// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar.account_menu;

import android.content.Context;
import android.content.res.Resources;
import android.graphics.drawable.Drawable;
import android.text.TextUtils;
import android.util.Pair;
import android.view.View;
import android.view.ViewGroup.MarginLayoutParams;
import android.widget.ImageView;
import android.widget.TextView;

import androidx.annotation.Px;
import androidx.appcompat.content.res.AppCompatResources;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.signin.services.DisplayableProfileData;
import org.chromium.chrome.browser.sync.ui.IdentityErrorCardViewBinder;
import org.chromium.chrome.browser.toolbar.R;
import org.chromium.chrome.browser.toolbar.account_menu.AccountMenuProperties.ErrorCardProperties;
import org.chromium.chrome.browser.toolbar.account_menu.AccountMenuProperties.IdentityCardProperties;
import org.chromium.chrome.browser.toolbar.account_menu.AccountMenuProperties.MenuItemProperties;
import org.chromium.chrome.browser.toolbar.account_menu.AccountMenuProperties.ProfileRowProperties;
import org.chromium.chrome.browser.toolbar.account_menu.AccountMenuProperties.PromoCardProperties;
import org.chromium.chrome.browser.toolbar.account_menu.AccountMenuProperties.SectionHeaderProperties;
import org.chromium.chrome.browser.ui.signin.AiTierPillUtils;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.components.browser_ui.widget.containment.ContainerStyle;
import org.chromium.components.browser_ui.widget.containment.ContainmentItemController;
import org.chromium.components.browser_ui.widget.containment.ContainmentViewStyler;
import org.chromium.components.signin.SigninFeatureMap;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.ui.UiUtils;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;

/** View binder for the Account Menu popup items. */
@NullMarked
public class AccountMenuViewBinder {
    public static void bindMenuItem(PropertyModel model, View view, PropertyKey propertyKey) {
        TextView textView = (TextView) view;
        if (propertyKey == MenuItemProperties.TITLE_ID) {
            textView.setText(model.get(MenuItemProperties.TITLE_ID));
        } else if (propertyKey == MenuItemProperties.START_ICON_ID
                || propertyKey == MenuItemProperties.SHOW_ICON_BADGE) {
            boolean showIconBadge = model.get(MenuItemProperties.SHOW_ICON_BADGE);
            int iconId = model.get(MenuItemProperties.START_ICON_ID);
            if (showIconBadge) {
                Drawable icon = AppCompatResources.getDrawable(textView.getContext(), iconId);
                assert icon != null;
                Drawable badgedIcon =
                        UiUtils.drawIconWithBadge(
                                textView.getContext(),
                                icon,
                                R.color.default_icon_color_tint_list,
                                R.dimen.account_menu_icon_badge_size,
                                R.dimen.account_menu_icon_badge_border_size,
                                R.color.default_red);
                textView.setCompoundDrawableTintList(null);
                textView.setCompoundDrawablesRelativeWithIntrinsicBounds(
                        badgedIcon, null, null, null);
            } else {
                textView.setCompoundDrawableTintList(
                        AppCompatResources.getColorStateList(
                                textView.getContext(), R.color.default_icon_color_tint_list));
                textView.setCompoundDrawablesRelativeWithIntrinsicBounds(iconId, 0, 0, 0);
            }
        } else if (propertyKey == MenuItemProperties.CLICK_LISTENER) {
            textView.setOnClickListener(model.get(MenuItemProperties.CLICK_LISTENER));
        } else if (propertyKey == MenuItemProperties.IS_SECTION_TOP
                || propertyKey == MenuItemProperties.IS_SECTION_BOTTOM) {
            Context context = view.getContext();
            if (SigninFeatureMap.isEnabled(SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_REFINEMENTS)) {
                ContainerStyle style =
                        new ContainmentItemController(context)
                                .createStandardBuilder(
                                        model.get(MenuItemProperties.IS_SECTION_TOP),
                                        model.get(MenuItemProperties.IS_SECTION_BOTTOM),
                                        /* isSingleLine= */ true)
                                .build();
                ContainmentViewStyler.applyBackgroundStyle(view, style);
                ContainmentViewStyler.applyMargins(view, style);
            } else {
                // TODO(crbug.com/565733817): Remove when SigninButtonProfileMenuRefinements is
                // launched.
                int horizontalPadding =
                        context.getResources()
                                .getDimensionPixelSize(
                                        R.dimen.account_menu_horizontal_padding_legacy);
                view.setPaddingRelative(
                        horizontalPadding,
                        view.getPaddingTop(),
                        horizontalPadding,
                        view.getPaddingBottom());
            }
        } else {
            assert false : "Unhandled property key: " + propertyKey;
        }
    }

    public static void bindPromoCard(PropertyModel model, View view, PropertyKey propertyKey) {
        if (propertyKey == PromoCardProperties.ON_SIGNIN_CLICK_LISTENER) {
            View signinButton = view.findViewById(R.id.account_menu_signin_button);
            signinButton.setOnClickListener(
                    model.get(PromoCardProperties.ON_SIGNIN_CLICK_LISTENER));
        } else {
            assert false : "Unhandled property key: " + propertyKey;
        }
    }

    public static void bindIdentityCard(PropertyModel model, View view, PropertyKey propertyKey) {
        if (propertyKey == IdentityCardProperties.PROFILE_DATA) {
            DisplayableProfileData profileData = model.get(IdentityCardProperties.PROFILE_DATA);

            ImageView avatarView = view.findViewById(R.id.account_menu_identity_avatar);
            avatarView.setImageDrawable(profileData.getImage());

            Pair<String, String> primaryAndSecondaryText =
                    getPrimaryAndSecondaryText(view.getContext(), profileData);
            TextView nameView = view.findViewById(R.id.account_menu_identity_name);
            nameView.setText(primaryAndSecondaryText.first);
            TextView emailView = view.findViewById(R.id.account_menu_identity_email);
            if (!primaryAndSecondaryText.second.isEmpty()) {
                emailView.setText(primaryAndSecondaryText.second);
                emailView.setVisibility(View.VISIBLE);
            } else {
                emailView.setVisibility(View.GONE);
            }
            // Without the AI tier ring, e.g. with the flags disabled, there is no pill nor
            // membership.
            String pillName = profileData.getAiTierPillName();
            AiTierPillUtils.setTierName(
                    view.findViewById(R.id.account_menu_identity_ai_tier_pill), pillName);
            bindMembershipDescription(
                    nameView,
                    profileData,
                    primaryAndSecondaryText.first,
                    pillName.isEmpty() ? "" : profileData.getAiTierFullName());
        } else if (propertyKey == IdentityCardProperties.AI_TIER_RING_PADDING) {
            @Px int ringPadding = model.get(IdentityCardProperties.AI_TIER_RING_PADDING);
            if (ringPadding > 0) makeRoomForAiTierRing(view, ringPadding);
        } else if (propertyKey == IdentityCardProperties.SHOULD_DISPLAY_MANAGED_HEADER) {
            boolean shouldDisplayManagedHeader =
                    model.get(IdentityCardProperties.SHOULD_DISPLAY_MANAGED_HEADER);
            View managedHeader = view.findViewById(R.id.account_menu_managed_header);
            managedHeader.setVisibility(shouldDisplayManagedHeader ? View.VISIBLE : View.GONE);
            if (shouldDisplayManagedHeader) {
                Context context = view.getContext();
                ContainerStyle style =
                        new ContainmentItemController(context)
                                .createStandardBuilder(
                                        /* isTop= */ true,
                                        /* isBottom= */ true,
                                        /* isSingleLine= */ true)
                                .setBackgroundColor(SemanticColorUtils.getColorSurfaceDim(context))
                                .build();
                ContainmentViewStyler.applyBackgroundStyle(managedHeader, style);
            }
        } else if (propertyKey == IdentityCardProperties.MANAGED_HEADER_CLICK_LISTENER) {
            view.findViewById(R.id.account_menu_managed_header)
                    .setOnClickListener(
                            model.get(IdentityCardProperties.MANAGED_HEADER_CLICK_LISTENER));
        } else {
            assert false : "Unhandled property key: " + propertyKey;
        }
    }

    /**
     * Makes room for the AI tier ring around the avatar, keeping the avatar and the texts where
     * they are without the ring.
     *
     * <p>TODO(crbug.com/576944682): Move to the layouts after flag cleanup.
     */
    private static void makeRoomForAiTierRing(View view, @Px int ringPadding) {
        Resources resources = view.getResources();
        ImageView avatarView = view.findViewById(R.id.account_menu_identity_avatar);
        MarginLayoutParams avatarParams = (MarginLayoutParams) avatarView.getLayoutParams();
        avatarParams.width =
                resources.getDimensionPixelSize(R.dimen.account_menu_avatar_size) + 2 * ringPadding;
        avatarParams.height = avatarParams.width;
        avatarParams.bottomMargin = -ringPadding;
        avatarView.setLayoutParams(avatarParams);
        View content = view.findViewById(R.id.account_menu_identity_content);
        content.setPaddingRelative(
                content.getPaddingStart(),
                resources.getDimensionPixelSize(R.dimen.account_menu_card_padding) - ringPadding,
                content.getPaddingEnd(),
                content.getPaddingBottom());

        // The pill is below the ring rather than below the avatar's space.
        View pill = view.findViewById(R.id.account_menu_identity_ai_tier_pill);
        MarginLayoutParams pillParams = (MarginLayoutParams) pill.getLayoutParams();
        pillParams.topMargin =
                resources.getDimensionPixelSize(R.dimen.account_menu_ai_tier_pill_margin_top)
                        + ringPadding;
        pill.setLayoutParams(pillParams);
    }

    /**
     * Makes the name a heading and, while the account has the AI tier ring, appends the membership
     * to it for screen readers, following the profile menu's accessibility spec (greenlines).
     *
     * @param tierFullName The tier's full name, or empty if it isn't known, in which case the
     *     description only says "membership".
     */
    private static void bindMembershipDescription(
            TextView nameView,
            DisplayableProfileData profileData,
            String primaryText,
            String tierFullName) {
        // TODO(crbug.com/576944682): Make the name a heading in the layouts after flag cleanup.
        if (SigninFeatureMap.getInstance().isAiTierRingFollowupEnabled()) {
            nameView.setAccessibilityHeading(true);
        }
        // Without the ring, the name reads its text.
        nameView.setContentDescription(
                profileData.hasAiTierRing()
                        ? getDescriptionWithMembership(
                                nameView.getContext(), primaryText, tierFullName)
                        : null);
    }

    /**
     * Returns the texts shown on the identity card: the name and the email, or only the email or a
     * fallback name if the name or the email can't be shown. The second text is empty if there is
     * none.
     */
    private static Pair<String, String> getPrimaryAndSecondaryText(
            Context context, DisplayableProfileData profileData) {
        String fullName = profileData.getFullName();
        if (!TextUtils.isEmpty(fullName)) {
            return new Pair<>(
                    fullName,
                    profileData.hasDisplayableEmailAddress() ? profileData.getAccountEmail() : "");
        } else if (profileData.hasDisplayableEmailAddress()) {
            return new Pair<>(profileData.getAccountEmail(), "");
        }
        return new Pair<>(profileData.getFullNameOrFallbackName(context), "");
    }

    /**
     * Returns the name's description with the membership, see {@link #bindMembershipDescription}.
     */
    private static String getDescriptionWithMembership(
            Context context, String primaryText, String tierFullName) {
        return tierFullName.isEmpty()
                ? context.getString(
                        R.string.account_settings_card_description_single_line_with_membership,
                        primaryText)
                : context.getString(
                        R.string.account_settings_card_description_single_line_with_tier,
                        primaryText,
                        tierFullName);
    }

    public static void bindErrorCard(PropertyModel model, View view, PropertyKey propertyKey) {
        if (propertyKey == ErrorCardProperties.TYPE
                || propertyKey == ErrorCardProperties.ACCOUNT_INFO
                || propertyKey == ErrorCardProperties.BUTTON_CLICK_ACTION) {
            IdentityErrorCardViewBinder.bind(
                    view.getContext(),
                    view.findViewById(R.id.signin_settings_card),
                    model.get(ErrorCardProperties.TYPE),
                    model.get(ErrorCardProperties.ACCOUNT_INFO),
                    model.get(ErrorCardProperties.BUTTON_CLICK_ACTION));
        }
    }

    /** Binds a profile row in the Account Menu. */
    public static void bindProfileRow(PropertyModel model, View view, PropertyKey propertyKey) {
        TextView textView = (TextView) view;
        if (propertyKey == ProfileRowProperties.NAME) {
            textView.setText(model.get(ProfileRowProperties.NAME));
        } else if (propertyKey == ProfileRowProperties.AVATAR) {
            @Nullable Drawable avatar = model.get(ProfileRowProperties.AVATAR);
            if (avatar != null) {
                textView.setCompoundDrawableTintList(null);
                textView.setCompoundDrawablesRelativeWithIntrinsicBounds(avatar, null, null, null);
            } else {
                textView.setCompoundDrawableTintList(
                        AppCompatResources.getColorStateList(
                                textView.getContext(), R.color.default_icon_color_tint_list));
                textView.setCompoundDrawablesRelativeWithIntrinsicBounds(
                        R.drawable.ic_account_circle_24dp, 0, 0, 0);
            }
        } else if (propertyKey == ProfileRowProperties.CLICK_LISTENER) {
            textView.setOnClickListener(model.get(ProfileRowProperties.CLICK_LISTENER));
        } else if (propertyKey == ProfileRowProperties.IS_SECTION_TOP
                || propertyKey == ProfileRowProperties.IS_SECTION_BOTTOM) {
            // Profile rows are only shown with AndroidMultiprofile, which assumes
            // SigninButtonProfileMenuRefinements is enabled, so unlike bindMenuItem() there is no
            // legacy styling.
            ContainerStyle style =
                    new ContainmentItemController(view.getContext())
                            .createStandardBuilder(
                                    model.get(ProfileRowProperties.IS_SECTION_TOP),
                                    model.get(ProfileRowProperties.IS_SECTION_BOTTOM),
                                    /* isSingleLine= */ true)
                            .build();
            ContainmentViewStyler.applyBackgroundStyle(view, style);
            ContainmentViewStyler.applyMargins(view, style);
        } else {
            assert false : "Unhandled property key: " + propertyKey;
        }
    }

    /** Binds a section header in the Account Menu. */
    public static void bindSectionHeader(PropertyModel model, View view, PropertyKey propertyKey) {
        if (propertyKey == SectionHeaderProperties.TITLE) {
            ((TextView) view).setText(model.get(SectionHeaderProperties.TITLE));
        } else {
            assert false : "Unhandled property key: " + propertyKey;
        }
    }
}
