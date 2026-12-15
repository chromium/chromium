// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar.account_menu;

import android.graphics.drawable.Drawable;
import android.view.View.OnClickListener;

import androidx.annotation.DrawableRes;
import androidx.annotation.IntDef;
import androidx.annotation.StringRes;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.signin.services.DisplayableProfileData;
import org.chromium.chrome.browser.signin.services.ProfileDataCache;
import org.chromium.components.signin.base.AccountInfo;
import org.chromium.components.sync.UserActionableError;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModel.WritableBooleanPropertyKey;
import org.chromium.ui.modelutil.PropertyModel.WritableIntPropertyKey;
import org.chromium.ui.modelutil.PropertyModel.WritableObjectPropertyKey;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;

/** Properties for the Account Menu popup. */
@NullMarked
public class AccountMenuProperties {
    private AccountMenuProperties() {}

    /** Item types supported by the Account Menu RecyclerView. */
    @IntDef({
        ItemType.MENU_ITEM,
        ItemType.DIVIDER,
        ItemType.PROMO_CARD,
        ItemType.IDENTITY_CARD,
        ItemType.ERROR_CARD,
        ItemType.PROFILE_ROW,
        ItemType.SECTION_HEADER
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface ItemType {
        int MENU_ITEM = 0;
        int DIVIDER = 1;
        int PROMO_CARD = 2;
        int IDENTITY_CARD = 3;
        int ERROR_CARD = 4;
        int PROFILE_ROW = 5;
        int SECTION_HEADER = 6;
    }

    /** Properties for menu items in the Account Menu. */
    public static class MenuItemProperties {
        /** String resource id for the item title. */
        public static final WritableIntPropertyKey TITLE_ID = new WritableIntPropertyKey();

        /** Drawable resource id for the item start icon. */
        public static final WritableIntPropertyKey START_ICON_ID = new WritableIntPropertyKey();

        /**
         * Whether a badge should be shown for the icon.
         *
         * <p>TODO(crbug.com/555648510): Remove this property after error cards are implemented.
         */
        public static final WritableBooleanPropertyKey SHOW_ICON_BADGE =
                new WritableBooleanPropertyKey();

        /** Click listener for the item. */
        public static final WritableObjectPropertyKey<OnClickListener> CLICK_LISTENER =
                new WritableObjectPropertyKey<>();

        /**
         * Whether this item is at the top of a containment section. An item with both {@code
         * IS_SECTION_TOP} and {@code IS_SECTION_BOTTOM} set to true is a standalone single-item
         * section; an item with both set to false is a middle item.
         */
        public static final WritableBooleanPropertyKey IS_SECTION_TOP =
                new WritableBooleanPropertyKey();

        /** Whether this item is at the bottom of a containment section. */
        public static final WritableBooleanPropertyKey IS_SECTION_BOTTOM =
                new WritableBooleanPropertyKey();

        public static final PropertyKey[] ALL_KEYS = {
            TITLE_ID,
            START_ICON_ID,
            CLICK_LISTENER,
            SHOW_ICON_BADGE,
            IS_SECTION_TOP,
            IS_SECTION_BOTTOM
        };

        private MenuItemProperties() {}

        /** Factory helper to create a MenuItem PropertyModel. */
        public static PropertyModel createModel(
                @StringRes int titleId,
                @DrawableRes int iconId,
                OnClickListener clickListener,
                boolean isSectionTop,
                boolean isSectionBottom) {
            return createModel(
                    titleId,
                    iconId,
                    clickListener,
                    /* showIconBadge= */ false,
                    isSectionTop,
                    isSectionBottom);
        }

        /** TODO(crbug.com/555648510): Remove this method error cards are implemented. */
        public static PropertyModel createModel(
                @StringRes int titleId,
                @DrawableRes int iconId,
                OnClickListener clickListener,
                boolean showIconBadge,
                boolean isSectionTop,
                boolean isSectionBottom) {
            return new PropertyModel.Builder(ALL_KEYS)
                    .with(TITLE_ID, titleId)
                    .with(START_ICON_ID, iconId)
                    .with(CLICK_LISTENER, clickListener)
                    .with(SHOW_ICON_BADGE, showIconBadge)
                    .with(IS_SECTION_TOP, isSectionTop)
                    .with(IS_SECTION_BOTTOM, isSectionBottom)
                    .build();
        }
    }

    /** Properties for the promo card item in the Account Menu. */
    public static class PromoCardProperties {
        /** Click listener for the sign-in button. */
        public static final WritableObjectPropertyKey<OnClickListener> ON_SIGNIN_CLICK_LISTENER =
                new WritableObjectPropertyKey<>();

        public static final PropertyKey[] ALL_KEYS = {ON_SIGNIN_CLICK_LISTENER};

        private PromoCardProperties() {}

        /** Factory helper to create a PromoCard PropertyModel. */
        public static PropertyModel createModel(OnClickListener onSigninClickListener) {
            return new PropertyModel.Builder(ALL_KEYS)
                    .with(ON_SIGNIN_CLICK_LISTENER, onSigninClickListener)
                    .build();
        }
    }

    /** Properties for the signed-in identity card item in the Account Menu. */
    public static class IdentityCardProperties {
        /** Profile data for the signed-in user. */
        public static final WritableObjectPropertyKey<DisplayableProfileData> PROFILE_DATA =
                new WritableObjectPropertyKey<>();

        /** Whether the managed header should be displayed on the card. */
        public static final WritableBooleanPropertyKey SHOULD_DISPLAY_MANAGED_HEADER =
                new WritableBooleanPropertyKey();

        /** Click listener for the managed header button. */
        public static final WritableObjectPropertyKey<OnClickListener>
                MANAGED_HEADER_CLICK_LISTENER = new WritableObjectPropertyKey<>();

        /**
         * The space, in pixels, that the avatar image leaves around the avatar for the AI tier
         * ring, see {@link ProfileDataCache#getAiTierRingPadding()}. Only set when the avatar can
         * have the AI tier ring: the card then makes room for the ring.
         *
         * <p>TODO(crbug.com/576944682): Remove the non-ring path after flag cleanup.
         */
        public static final WritableIntPropertyKey AI_TIER_RING_PADDING =
                new WritableIntPropertyKey();

        public static final PropertyKey[] ALL_KEYS = {
            PROFILE_DATA,
            SHOULD_DISPLAY_MANAGED_HEADER,
            MANAGED_HEADER_CLICK_LISTENER,
            AI_TIER_RING_PADDING
        };

        private IdentityCardProperties() {}

        /** Factory helper to create an IdentityCard PropertyModel. */
        public static PropertyModel createModel(DisplayableProfileData profileData) {
            return new PropertyModel.Builder(ALL_KEYS).with(PROFILE_DATA, profileData).build();
        }

        /**
         * Factory helper to create an IdentityCard PropertyModel with managed header display state
         * and click listener.
         */
        public static PropertyModel createModel(
                DisplayableProfileData profileData,
                boolean shouldDisplayManagedHeader,
                @Nullable OnClickListener onManagedHeaderClickListener) {
            return new PropertyModel.Builder(ALL_KEYS)
                    .with(PROFILE_DATA, profileData)
                    .with(SHOULD_DISPLAY_MANAGED_HEADER, shouldDisplayManagedHeader)
                    .with(MANAGED_HEADER_CLICK_LISTENER, onManagedHeaderClickListener)
                    .build();
        }
    }

    /** Properties for the sync error card item in the Account Menu. */
    public static class ErrorCardProperties {
        /** Holds the sync {@link UserActionableError} type. */
        public static final WritableIntPropertyKey TYPE = new WritableIntPropertyKey();

        /** Holds the primary account the error applies to. */
        public static final WritableObjectPropertyKey<AccountInfo> ACCOUNT_INFO =
                new WritableObjectPropertyKey<>();

        public static final WritableObjectPropertyKey<Runnable> BUTTON_CLICK_ACTION =
                new WritableObjectPropertyKey<>();

        public static final PropertyKey[] ALL_KEYS = {TYPE, ACCOUNT_INFO, BUTTON_CLICK_ACTION};

        private ErrorCardProperties() {}

        public static PropertyModel createModel(
                @UserActionableError int type, AccountInfo accountInfo, Runnable onButtonClick) {
            return new PropertyModel.Builder(ALL_KEYS)
                    .with(TYPE, type)
                    .with(ACCOUNT_INFO, accountInfo)
                    .with(BUTTON_CLICK_ACTION, onButtonClick)
                    .build();
        }
    }

    /** Properties for a profile row in the Account Menu. */
    public static class ProfileRowProperties {
        /** Display name of the profile. */
        public static final WritableObjectPropertyKey<String> NAME =
                new WritableObjectPropertyKey<>();

        /** Circular avatar drawable for the profile, or null to show the default account icon. */
        public static final WritableObjectPropertyKey<@Nullable Drawable> AVATAR =
                new WritableObjectPropertyKey<>();

        /** Click listener for the row. */
        public static final WritableObjectPropertyKey<OnClickListener> CLICK_LISTENER =
                new WritableObjectPropertyKey<>();

        /** Whether this row is at the top of a containment section. */
        public static final WritableBooleanPropertyKey IS_SECTION_TOP =
                new WritableBooleanPropertyKey();

        /** Whether this row is at the bottom of a containment section. */
        public static final WritableBooleanPropertyKey IS_SECTION_BOTTOM =
                new WritableBooleanPropertyKey();

        public static final PropertyKey[] ALL_KEYS = {
            NAME, AVATAR, CLICK_LISTENER, IS_SECTION_TOP, IS_SECTION_BOTTOM
        };

        private ProfileRowProperties() {}

        /** Factory helper to create a PropertyModel. */
        public static PropertyModel createModel(
                String name,
                @Nullable Drawable avatar,
                OnClickListener clickListener,
                boolean isSectionTop,
                boolean isSectionBottom) {
            return new PropertyModel.Builder(ALL_KEYS)
                    .with(NAME, name)
                    .with(AVATAR, avatar)
                    .with(CLICK_LISTENER, clickListener)
                    .with(IS_SECTION_TOP, isSectionTop)
                    .with(IS_SECTION_BOTTOM, isSectionBottom)
                    .build();
        }
    }

    /** Properties for a section header in the Account Menu. */
    public static class SectionHeaderProperties {
        /** Title text of the header. */
        public static final WritableObjectPropertyKey<String> TITLE =
                new WritableObjectPropertyKey<>();

        public static final PropertyKey[] ALL_KEYS = {TITLE};

        private SectionHeaderProperties() {}

        /** Factory helper to create a PropertyModel. */
        public static PropertyModel createModel(String title) {
            return new PropertyModel.Builder(ALL_KEYS).with(TITLE, title).build();
        }
    }
}
