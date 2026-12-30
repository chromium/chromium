// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.messages;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.drawable.BitmapDrawable;
import android.graphics.drawable.Drawable;
import android.view.View;

import androidx.annotation.DrawableRes;
import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniRawPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.NativeMethods;

import org.chromium.build.annotations.MonotonicNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.listmenu.ListMenu;
import org.chromium.ui.listmenu.ListMenuItemProperties;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.function.Supplier;

/** Java side of native MessageWrapper class that represents a message for native features. */
@JNINamespace("messages")
@NullMarked
public final class MessageWrapper implements ListMenu.Delegate {
    @JniType("::messages::MessageWrapper")
    interface NativeMessageWrapper extends JniTypeToken {}

    private @Nullable JniRawPtr<NativeMessageWrapper> mNativeMessageWrapper;
    private final PropertyModel mMessageProperties;
    private @MonotonicNonNull MessageSecondaryMenuItems mMessageSecondaryMenuItems;

    /**
     * Creates an instance of MessageWrapper and links it with native MessageWrapper object.
     *
     * @param nativeMessageWrapper Pointer to native MessageWrapper.
     * @param messageIdentifier Message identifier of the new message.
     * @return reference to created MessageWrapper.
     */
    @CalledByNative
    @VisibleForTesting
    static MessageWrapper create(
            JniRawPtr<NativeMessageWrapper> nativeMessageWrapper, int messageIdentifier) {
        return new MessageWrapper(nativeMessageWrapper, messageIdentifier);
    }

    public static MessageWrapper createForTesting(int messageIdentifier) {
        return new MessageWrapper(null, messageIdentifier);
    }

    private MessageWrapper(
            @Nullable JniRawPtr<NativeMessageWrapper> nativeMessageWrapper, int messageIdentifier) {
        mNativeMessageWrapper = nativeMessageWrapper;
        mMessageProperties =
                new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                        .with(MessageBannerProperties.MESSAGE_IDENTIFIER, messageIdentifier)
                        .with(MessageBannerProperties.ON_PRIMARY_ACTION, this::handleActionClick)
                        .with(
                                MessageBannerProperties.ON_SECONDARY_ACTION,
                                this::handleSecondaryActionClick)
                        .with(MessageBannerProperties.ON_DISMISSED, this::handleMessageDismissed)
                        .build();
    }

    /**
     * Get the {@link PropertyModel} wrapped inside.
     * Note that actions for this property model are linked from the native side creator, so making
     * updates for actions are not advised.
     */
    public PropertyModel getMessageProperties() {
        return mMessageProperties;
    }

    @CalledByNative
    @JniType("std::u16string")
    @Nullable String getTitle() {
        return mMessageProperties.get(MessageBannerProperties.TITLE);
    }

    @CalledByNative
    void setTitle(@JniType("std::u16string") String title) {
        mMessageProperties.set(MessageBannerProperties.TITLE, title);
    }

    @CalledByNative
    @JniType("std::u16string")
    @Nullable String getDescription() {
        CharSequence description = mMessageProperties.get(MessageBannerProperties.DESCRIPTION);
        return description == null ? null : description.toString();
    }

    @CalledByNative
    void setDescription(@JniType("std::u16string") String description) {
        mMessageProperties.set(MessageBannerProperties.DESCRIPTION, description);
    }

    @CalledByNative
    int getDescriptionMaxLines() {
        return mMessageProperties.get(MessageBannerProperties.DESCRIPTION_MAX_LINES);
    }

    @CalledByNative
    void setDescriptionMaxLines(int maxLines) {
        mMessageProperties.set(MessageBannerProperties.DESCRIPTION_MAX_LINES, maxLines);
    }

    @CalledByNative
    @JniType("std::u16string")
    @Nullable String getPrimaryButtonText() {
        return mMessageProperties.get(MessageBannerProperties.PRIMARY_BUTTON_TEXT);
    }

    @CalledByNative
    void setPrimaryButtonText(@JniType("std::u16string") String primaryButtonText) {
        mMessageProperties.set(MessageBannerProperties.PRIMARY_BUTTON_TEXT, primaryButtonText);
    }

    @CalledByNative
    int getPrimaryButtonTextMaxLines() {
        return mMessageProperties.get(MessageBannerProperties.PRIMARY_BUTTON_TEXT_MAX_LINES);
    }

    @CalledByNative
    void setPrimaryButtonTextMaxLines(int maxLines) {
        mMessageProperties.set(MessageBannerProperties.PRIMARY_BUTTON_TEXT_MAX_LINES, maxLines);
    }

    @CalledByNative
    @PrimaryWidgetAppearance
    int getPrimaryWidgetAppearance() {
        return mMessageProperties.get(MessageBannerProperties.PRIMARY_WIDGET_APPEARANCE);
    }

    @CalledByNative
    void setPrimaryWidgetAppearance(@PrimaryWidgetAppearance int appearance) {
        mMessageProperties.set(MessageBannerProperties.PRIMARY_WIDGET_APPEARANCE, appearance);
    }

    @CalledByNative
    @JniType("std::u16string")
    @Nullable String getSecondaryButtonMenuText() {
        return mMessageProperties.get(MessageBannerProperties.SECONDARY_BUTTON_MENU_TEXT);
    }

    @CalledByNative
    void setSecondaryButtonMenuText(@JniType("std::u16string") String secondaryButtonMenuText) {
        mMessageProperties.set(
                MessageBannerProperties.SECONDARY_BUTTON_MENU_TEXT, secondaryButtonMenuText);
    }

    @CalledByNative
    @JniType("std::u16string")
    @Nullable String getSecondaryIconContentDescription() {
        return mMessageProperties.get(MessageBannerProperties.SECONDARY_ICON_CONTENT_DESCRIPTION);
    }

    @CalledByNative
    void setSecondaryIconContentDescription(
            @JniType("std::u16string") String secondaryIconContentDescription) {
        mMessageProperties.set(
                MessageBannerProperties.SECONDARY_ICON_CONTENT_DESCRIPTION,
                secondaryIconContentDescription);
    }

    @CalledByNative
    void initializeSecondaryMenu(WindowAndroid windowAndroid, @SecondaryMenuMaxSize int maxSize) {
        Context context = windowAndroid.getActivity().get();
        assert context != null;
        if (mMessageSecondaryMenuItems != null) {
            mMessageProperties.set(MessageBannerProperties.SECONDARY_MENU_MAX_SIZE, maxSize);
            mMessageProperties.set(
                    MessageBannerProperties.SECONDARY_MENU_BUTTON_DELEGATE,
                    () -> mMessageSecondaryMenuItems.createListMenu(context, this));
        }
    }

    @CalledByNative
    PropertyModel addSecondaryMenuItem(
            int itemId, int resourceId, @JniType("std::u16string") String itemText) {
        return addSecondaryMenuItem(itemId, resourceId, itemText, itemText);
    }

    @CalledByNative
    PropertyModel addSecondaryMenuItem(
            int itemId,
            int resourceId,
            @JniType("std::u16string") String itemText,
            @JniType("std::u16string") String itemDescription) {
        if (mMessageSecondaryMenuItems == null) {
            mMessageSecondaryMenuItems = new MessageSecondaryMenuItems();
        }
        return mMessageSecondaryMenuItems.addMenuItem(
                itemId, resourceId, itemText, itemDescription);
    }

    @Nullable MessageSecondaryMenuItems getMessageSecondaryMenuItemsForTesting() {
        return mMessageSecondaryMenuItems;
    }

    @CalledByNative
    void clearSecondaryMenuItems() {
        if (mMessageSecondaryMenuItems == null) return;
        mMessageSecondaryMenuItems.clearMenuItems();
    }

    @CalledByNative
    void addSecondaryMenuItemDivider() {
        if (mMessageSecondaryMenuItems == null) return;
        mMessageSecondaryMenuItems.addMenuDivider();
    }

    @CalledByNative
    @DrawableRes
    int getIconResourceId() {
        return mMessageProperties.get(MessageBannerProperties.ICON_RESOURCE_ID);
    }

    @CalledByNative
    void setIconResourceId(@DrawableRes int resourceId) {
        mMessageProperties.set(MessageBannerProperties.ICON_RESOURCE_ID, resourceId);
    }

    @CalledByNative
    boolean isValidIcon() {
        return mMessageProperties.get(MessageBannerProperties.ICON) != null;
    }

    @CalledByNative
    void setIcon(Bitmap iconBitmap) {
        mMessageProperties.set(MessageBannerProperties.ICON, new BitmapDrawable(iconBitmap));
    }

    @CalledByNative
    void setLargeIcon(boolean enabled) {
        mMessageProperties.set(MessageBannerProperties.LARGE_ICON, enabled);
    }

    @CalledByNative
    void setIconRoundedCornerRadius(int radius) {
        mMessageProperties.set(MessageBannerProperties.ICON_ROUNDED_CORNER_RADIUS_PX, radius);
    }

    @CalledByNative
    void disableIconTint() {
        mMessageProperties.set(
                MessageBannerProperties.ICON_TINT_COLOR, MessageBannerProperties.TINT_NONE);
    }

    @CalledByNative
    @DrawableRes
    int getSecondaryIconResourceId() {
        return mMessageProperties.get(MessageBannerProperties.SECONDARY_ICON_RESOURCE_ID);
    }

    @CalledByNative
    void setSecondaryIconResourceId(@DrawableRes int resourceId) {
        mMessageProperties.set(MessageBannerProperties.SECONDARY_ICON_RESOURCE_ID, resourceId);
    }

    @CalledByNative
    void setDuration(long customDuration) {
        mMessageProperties.set(MessageBannerProperties.DISMISSAL_DURATION, customDuration);
    }

    @CalledByNative
    void clearNativePtr() {
        if (mNativeMessageWrapper != null) {
            mNativeMessageWrapper.release();
            mNativeMessageWrapper = null;
        }
    }

    @Nullable JniPtr<NativeMessageWrapper> getNativePtrForTesting() {
        return mNativeMessageWrapper;
    }

    @CalledByNative
    Bitmap getIconBitmap() {
        Drawable drawable = mMessageProperties.get(MessageBannerProperties.ICON);
        assert drawable instanceof BitmapDrawable;
        return ((BitmapDrawable) drawable).getBitmap();
    }

    private @PrimaryActionClickBehavior int handleActionClick() {
        if (mNativeMessageWrapper != null) {
            MessageWrapperJni.get().handleActionClick(mNativeMessageWrapper);
        }
        return PrimaryActionClickBehavior.DISMISS_IMMEDIATELY;
    }

    private void handleSecondaryActionClick() {
        if (mNativeMessageWrapper == null) return;
        MessageWrapperJni.get().handleSecondaryActionClick(mNativeMessageWrapper);
    }

    private void handleMessageDismissed(@DismissReason int dismissReason) {
        // mNativeMessageWrapper can be null if the message was dismissed from native API.
        // In this case dismiss callback should have already been called.
        if (mNativeMessageWrapper == null) return;
        MessageWrapperJni.get().handleDismissCallback(mNativeMessageWrapper, dismissReason);
    }

    @Override
    public void onItemSelected(PropertyModel item, @Nullable View view) {
        assert item.getAllSetProperties().contains(ListMenuItemProperties.MENU_ITEM_ID);
        if (mNativeMessageWrapper == null) return;
        // The secondary menu popup is outside the banner's view tree, so it isn't covered by
        // MessageBannerView's tap-protection checks.
        Supplier<Boolean> isWithinTapProtectionPeriod =
                mMessageProperties.get(
                        MessageBannerProperties.IS_WITHIN_TAP_PROTECTION_PERIOD_SUPPLIER);
        if (isWithinTapProtectionPeriod != null
                && Boolean.TRUE.equals(isWithinTapProtectionPeriod.get())) {
            return;
        }
        int itemId = item.get(ListMenuItemProperties.MENU_ITEM_ID);
        MessageWrapperJni.get().handleSecondaryMenuItemSelected(mNativeMessageWrapper, itemId);
    }

    @NativeMethods
    interface Natives {
        void handleActionClick(JniPtr<NativeMessageWrapper> self);

        void handleSecondaryActionClick(JniPtr<NativeMessageWrapper> self);

        void handleSecondaryMenuItemSelected(JniPtr<NativeMessageWrapper> self, int itemId);

        void handleDismissCallback(
                JniPtr<NativeMessageWrapper> self, @DismissReason int dismissReason);
    }
}
