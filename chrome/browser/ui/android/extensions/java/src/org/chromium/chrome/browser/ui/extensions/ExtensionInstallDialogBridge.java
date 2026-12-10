// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.extensions;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.drawable.BitmapDrawable;
import android.graphics.drawable.Drawable;
import android.os.Bundle;
import android.text.Editable;
import android.view.LayoutInflater;
import android.view.View;
import android.view.accessibility.AccessibilityNodeInfo;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.RadioButton;
import android.widget.RadioGroup;
import android.widget.RatingBar;
import android.widget.TextView;

import androidx.annotation.VisibleForTesting;

import com.google.android.material.textfield.TextInputEditText;
import com.google.android.material.textfield.TextInputLayout;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.JniUniquePtr;
import org.jni_zero.NativeMethods;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.ui.UiUtils;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.text.EmptyTextWatcher;
import org.chromium.ui.widget.TextViewWithLeading;

/** A JNI bridge to interact with the extension install dialog. */
@JNINamespace("extensions")
@NullMarked
public class ExtensionInstallDialogBridge implements ModalDialogProperties.Controller {
    @JniType("::extensions::ExtensionInstallDialogViewAndroid")
    interface NativeExtensionInstallDialogViewAndroid extends JniTypeToken {}

    private @Nullable JniUniquePtr<NativeExtensionInstallDialogViewAndroid> mNative;
    private final ModalDialogManager mModalDialogManager;
    private final Context mContext;
    private final PropertyModel.Builder mPropertyModelBuilder;
    private @Nullable PropertyModel mDialogModel;
    private @Nullable View mContentView;
    private @Nullable TextInputEditText mJustificationInputText;
    private @Nullable RadioButton mOnClickRadioButton;

    @VisibleForTesting
    public ExtensionInstallDialogBridge(
            JniUniquePtr<NativeExtensionInstallDialogViewAndroid> nativeExtensionInstallDialogView,
            Context context,
            ModalDialogManager modalDialogManager) {
        this.mNative = nativeExtensionInstallDialogView;
        this.mModalDialogManager = modalDialogManager;
        this.mContext = context;
        this.mPropertyModelBuilder =
                new PropertyModel.Builder(ModalDialogProperties.ALL_KEYS)
                        .with(ModalDialogProperties.CONTROLLER, this)
                        .with(ModalDialogProperties.FILTER_TOUCH_FOR_SECURITY, true)
                        .with(
                                ModalDialogProperties.BUTTON_TAP_PROTECTION_PERIOD_MS,
                                UiUtils.PROMPT_INPUT_PROTECTION_SHORT_DELAY_MS);
    }

    /**
     * Create an instance of the {@link ExtensionInstallDialogBridge}
     *
     * @param nativeExtensionInstallDialogView The pointer to the native object.
     * @param windowAndroid The current {@link WindowAndroid} object.
     */
    @CalledByNative
    private static @Nullable ExtensionInstallDialogBridge create(
            JniUniquePtr<NativeExtensionInstallDialogViewAndroid> nativeExtensionInstallDialogView,
            @JniType("ui::WindowAndroid*") WindowAndroid windowAndroid) {
        Context context = windowAndroid.getActivity().get();
        ModalDialogManager modalDialogManager = windowAndroid.getModalDialogManager();
        if (context == null || modalDialogManager == null) {
            return null;
        }
        return new ExtensionInstallDialogBridge(
                nativeExtensionInstallDialogView, context, modalDialogManager);
    }

    /**
     * Finalizes the dialog construction.
     *
     * @param title Text for the title.
     * @param iconBitmap Icon for the title.
     * @param acceptButtonLabel Label for the positive button which acts as the accept button.
     * @param cancelButtonLabel Label for the negative button which acts as the cancel button.
     */
    @CalledByNative
    public void buildDialog(
            @JniType("std::u16string") final String title,
            @JniType("SkBitmap") final Bitmap iconBitmap,
            @JniType("std::u16string") final String acceptButtonLabel,
            @JniType("std::u16string") final String cancelButtonLabel) {
        Drawable iconDrawable = new BitmapDrawable(mContext.getResources(), iconBitmap);
        mPropertyModelBuilder
                .with(ModalDialogProperties.TITLE, title)
                .with(ModalDialogProperties.TITLE_ICON, iconDrawable)
                .with(ModalDialogProperties.POSITIVE_BUTTON_TEXT, acceptButtonLabel)
                .with(ModalDialogProperties.NEGATIVE_BUTTON_TEXT, cancelButtonLabel)
                .with(
                        ModalDialogProperties.BUTTON_STYLES,
                        ModalDialogProperties.ButtonStyles.PRIMARY_FILLED_NEGATIVE_OUTLINE);

        if (mContentView != null) {
            mPropertyModelBuilder
                    .with(ModalDialogProperties.CUSTOM_VIEW, mContentView)
                    .with(ModalDialogProperties.WRAP_CUSTOM_VIEW_IN_SCROLLABLE, true);
        }
    }

    /**
     * Populates the permissions section of the dialog.
     *
     * @param permissionsHeading The heading text for the permissions section.
     * @param permissionsText An array of strings describing the specific permissions requested.
     * @param permissionsDetails An array of strings providing optional details for each permission.
     */
    @CalledByNative
    public void withPermissions(
            @JniType("std::u16string") final String permissionsHeading,
            @JniType("std::vector<std::u16string>") final String[] permissionsText,
            @JniType("std::vector<std::u16string>") final String[] permissionsVisibleDetails,
            @JniType("std::vector<std::u16string>") final String[] permissionsDetails,
            @JniType("std::u16string") final String permissionsShowDetails,
            @JniType("std::u16string") final String permissionsHideDetails,
            final boolean showBulletPoints) {
        View contentView = getContentView();
        LinearLayout scrollViewContainer = contentView.findViewById(R.id.scroll_view_container);

        LinearLayout permissionsContainer =
                scrollViewContainer.findViewById(R.id.permissions_container);
        permissionsContainer.setVisibility(View.VISIBLE);

        // Add the permissions heading.
        TextView permissionsHeadingView =
                permissionsContainer.findViewById(R.id.permissions_heading);
        permissionsHeadingView.setText(permissionsHeading);

        // Add a row for each permission.
        LayoutInflater inflater = LayoutInflater.from(mContext);
        int bulletItemTopPaddingPx =
                mContext.getResources()
                        .getDimensionPixelSize(
                                R.dimen.extension_install_dialog_bullet_item_top_padding);
        for (int i = 0; i < permissionsText.length; i++) {
            // Inflate the custom layout for the permission row.
            View permissionRow =
                    inflater.inflate(
                            R.layout.extension_install_dialog_permission_item,
                            permissionsContainer,
                            false);

            // Add the permission's main text.
            TextViewWithLeading mainText = permissionRow.findViewById(R.id.permission_item_text);
            mainText.setText(permissionsText[i]);
            if (showBulletPoints) {
                TextViewWithLeading bullet =
                        permissionRow.findViewById(R.id.permission_item_bullet);
                bullet.setText("• ");
                bullet.setVisibility(View.VISIBLE);
                mainText.setTextAppearance(R.style.TextAppearance_TextMedium_Primary);
                // Keep the default AlertDialogContent top padding on the first bullet (to separate
                // it from the heading or site access section above) and after any bullet that has
                // nested details/toggle (so the inter-item gap stays larger than the internal 8dp
                // detail margin). Use tighter spacing between plain consecutive bullet items.
                boolean prevItemHasDetails =
                        i > 0
                                && (!permissionsVisibleDetails[i - 1].isEmpty()
                                        || !permissionsDetails[i - 1].isEmpty());
                if (i > 0 && !prevItemHasDetails) {
                    permissionRow.setPaddingRelative(
                            permissionRow.getPaddingStart(),
                            bulletItemTopPaddingPx,
                            permissionRow.getPaddingEnd(),
                            permissionRow.getPaddingBottom());
                }
            }

            // Add visible details, if existent.
            TextViewWithLeading visibleDetails =
                    permissionRow.findViewById(R.id.permission_item_visible_details);
            if (permissionsVisibleDetails[i].isEmpty()) {
                visibleDetails.setVisibility(View.GONE);
            } else {
                visibleDetails.setText(permissionsVisibleDetails[i]);
                visibleDetails.setVisibility(View.VISIBLE);
            }

            // Add toggle to open the permission's details, if existent.
            TextViewWithLeading toggle = permissionRow.findViewById(R.id.permission_item_toggle);
            TextViewWithLeading details = permissionRow.findViewById(R.id.permission_item_details);
            if (permissionsDetails[i].isEmpty()) {
                toggle.setVisibility(View.GONE);
                details.setVisibility(View.GONE);
            } else {
                toggle.setText(permissionsShowDetails);
                details.setText(permissionsDetails[i]);

                toggle.setVisibility(View.VISIBLE);
                details.setVisibility(View.GONE);

                toggle.setOnClickListener(
                        v -> {
                            if (details.getVisibility() == View.VISIBLE) {
                                details.setVisibility(View.GONE);
                                toggle.setText(permissionsShowDetails);
                            } else {
                                details.setVisibility(View.VISIBLE);
                                toggle.setText(permissionsHideDetails);
                            }
                        });
            }

            // Add the permission's row to the main container.
            permissionsContainer.addView(permissionRow);
        }
    }

    /**
     * Populates the justification request section of the dialog.
     *
     * @param justificationHeading The heading text for the justification section.
     * @param justificationPlaceholderText The hint text displayed inside the input field.
     */
    @CalledByNative
    public void withJustification(
            @JniType("std::u16string") final String justificationHeading,
            @JniType("std::u16string") final String justificationPlaceholderText) {
        View contentView = getContentView();
        LinearLayout scrollViewContainer = contentView.findViewById(R.id.scroll_view_container);

        LinearLayout justificationContainer =
                scrollViewContainer.findViewById(R.id.justification_container);
        justificationContainer.setVisibility(View.VISIBLE);

        TextView justificationHeadingView =
                justificationContainer.findViewById(R.id.justification_heading);
        justificationHeadingView.setText(justificationHeading);

        TextInputLayout justificationInputLayout =
                justificationContainer.findViewById(R.id.justification_input_layout);
        justificationInputLayout.setHint(justificationPlaceholderText);

        mJustificationInputText =
                justificationContainer.findViewById(R.id.justification_input_text);
        mJustificationInputText.addTextChangedListener(
                new EmptyTextWatcher() {
                    @Override
                    public void afterTextChanged(Editable s) {
                        int maxInputLength =
                                mContext.getResources()
                                        .getInteger(
                                                R.integer
                                                        .extension_install_dialog_justification_max_input);
                        boolean isTextTooLong = s.length() > maxInputLength;
                        setPositiveButtonDisabled(isTextTooLong);
                    }
                });
    }

    /**
     * Populates the site access options radio group inside the permissions section ("It can:") of
     * the dialog.
     */
    @CalledByNative
    public void withSiteAccessOptions(
            @JniType("std::u16string") final String permissionsHeading,
            @JniType("std::u16string") final String siteAccessHeader,
            @JniType("std::u16string") final String onClickTitle,
            @JniType("std::u16string") final String onClickSubtext,
            @JniType("std::u16string") final String alwaysOptionTitle,
            @JniType("std::u16string") final String alwaysOptionSubtext,
            @JniType("std::vector<std::u16string>") final String[] visibleHosts,
            @JniType("std::vector<std::u16string>") final String[] collapsedHosts,
            @JniType("std::u16string") final String showAllText,
            @JniType("std::u16string") final String showAllAccessibleText,
            @JniType("std::u16string") final String showLessText,
            @JniType("std::u16string") final String listedSitesAccessibleText) {
        View contentView = getContentView();
        LinearLayout scrollViewContainer = contentView.findViewById(R.id.scroll_view_container);

        LinearLayout permissionsContainer =
                scrollViewContainer.findViewById(R.id.permissions_container);
        permissionsContainer.setVisibility(View.VISIBLE);
        TextView permissionsHeadingView =
                permissionsContainer.findViewById(R.id.permissions_heading);
        permissionsHeadingView.setText(permissionsHeading);

        LayoutInflater inflater = LayoutInflater.from(mContext);
        LinearLayout siteAccessContainer =
                (LinearLayout)
                        inflater.inflate(
                                R.layout.extension_install_dialog_site_access,
                                permissionsContainer,
                                false);
        // Insert right below `permissions_heading` (index 0) and above non-host permission rows.
        permissionsContainer.addView(siteAccessContainer, 1);

        TextView siteAccessHeadingBulletView =
                siteAccessContainer.findViewById(R.id.site_access_heading_bullet);
        siteAccessHeadingBulletView.setText("• ");

        TextView siteAccessHeadingView = siteAccessContainer.findViewById(R.id.site_access_heading);
        siteAccessHeadingView.setText(siteAccessHeader);

        RadioGroup radioGroup = siteAccessContainer.findViewById(R.id.site_access_radio_group);
        radioGroup.setContentDescription(siteAccessHeader);

        mOnClickRadioButton = siteAccessContainer.findViewById(R.id.site_access_on_click);
        mOnClickRadioButton.setText(onClickTitle);
        mOnClickRadioButton.setChecked(true);
        mOnClickRadioButton.setContentDescription(onClickTitle + "\n" + onClickSubtext);

        TextView onClickSubtextView =
                siteAccessContainer.findViewById(R.id.site_access_on_click_subtext);
        onClickSubtextView.setText(onClickSubtext);

        RadioButton alwaysRadioButton = siteAccessContainer.findViewById(R.id.site_access_always);
        alwaysRadioButton.setText(alwaysOptionTitle);
        alwaysRadioButton.setChecked(false);

        TextView alwaysSubtextView =
                siteAccessContainer.findViewById(R.id.site_access_always_subtext);
        alwaysSubtextView.setText(alwaysOptionSubtext);

        LinearLayout hostsContainer =
                siteAccessContainer.findViewById(R.id.site_access_hosts_container);
        if (visibleHosts.length == 0) {
            hostsContainer.setVisibility(View.GONE);
            alwaysRadioButton.setContentDescription(alwaysOptionTitle + "\n" + alwaysOptionSubtext);
            return;
        }

        hostsContainer.setVisibility(View.VISIBLE);
        hostsContainer.setContentDescription(listedSitesAccessibleText);

        LinearLayout visibleHostsContainer =
                hostsContainer.findViewById(R.id.site_access_visible_hosts);
        populateSiteListColumn(
                inflater, visibleHostsContainer, visibleHosts, 0, visibleHosts.length);

        LinearLayout expandedHostsContainer =
                hostsContainer.findViewById(R.id.site_access_expanded_hosts);
        TextViewWithLeading toggleView = hostsContainer.findViewById(R.id.site_access_hosts_toggle);

        String visibleHostsText = String.join("\n", visibleHosts);
        alwaysRadioButton.setContentDescription(
                alwaysOptionTitle + "\n" + alwaysOptionSubtext + "\n" + visibleHostsText);

        if (collapsedHosts.length == 0) {
            expandedHostsContainer.setVisibility(View.GONE);
            toggleView.setVisibility(View.GONE);
            return;
        }

        LinearLayout expandedColumn1 =
                expandedHostsContainer.findViewById(R.id.site_access_hosts_column_1);
        LinearLayout expandedColumn2 =
                expandedHostsContainer.findViewById(R.id.site_access_hosts_column_2);
        String[] allHosts = new String[visibleHosts.length + collapsedHosts.length];
        System.arraycopy(visibleHosts, 0, allHosts, 0, visibleHosts.length);
        System.arraycopy(collapsedHosts, 0, allHosts, visibleHosts.length, collapsedHosts.length);
        String allHostsText = String.join("\n", allHosts);

        int col1Count = (allHosts.length + 1) / 2;
        populateSiteListColumn(inflater, expandedColumn1, allHosts, 0, col1Count);
        populateSiteListColumn(inflater, expandedColumn2, allHosts, col1Count, allHosts.length);
        expandedHostsContainer.setVisibility(View.GONE);

        toggleView.setText(showAllText);
        toggleView.setContentDescription(showAllAccessibleText);
        toggleView.setVisibility(View.VISIBLE);
        toggleView.setAccessibilityDelegate(
                new View.AccessibilityDelegate() {
                    @Override
                    public void onInitializeAccessibilityNodeInfo(
                            View host, AccessibilityNodeInfo info) {
                        super.onInitializeAccessibilityNodeInfo(host, info);
                        info.setClassName(Button.class.getName());
                        info.addAction(
                                expandedHostsContainer.getVisibility() == View.VISIBLE
                                        ? AccessibilityNodeInfo.AccessibilityAction.ACTION_COLLAPSE
                                        : AccessibilityNodeInfo.AccessibilityAction.ACTION_EXPAND);
                    }

                    @Override
                    public boolean performAccessibilityAction(
                            View host, int action, @Nullable Bundle args) {
                        boolean isExpanded = expandedHostsContainer.getVisibility() == View.VISIBLE;
                        if ((!isExpanded
                                        && action
                                                == AccessibilityNodeInfo.AccessibilityAction
                                                        .ACTION_EXPAND
                                                        .getId())
                                || (isExpanded
                                        && action
                                                == AccessibilityNodeInfo.AccessibilityAction
                                                        .ACTION_COLLAPSE
                                                        .getId())) {
                            host.performClick();
                            return true;
                        }
                        return super.performAccessibilityAction(host, action, args);
                    }
                });

        toggleView.setOnClickListener(
                v -> {
                    if (expandedHostsContainer.getVisibility() == View.VISIBLE) {
                        expandedHostsContainer.setVisibility(View.GONE);
                        visibleHostsContainer.setVisibility(View.VISIBLE);
                        toggleView.setText(showAllText);
                        toggleView.setContentDescription(showAllAccessibleText);
                        alwaysRadioButton.setContentDescription(
                                alwaysOptionTitle
                                        + "\n"
                                        + alwaysOptionSubtext
                                        + "\n"
                                        + visibleHostsText);
                    } else {
                        visibleHostsContainer.setVisibility(View.GONE);
                        expandedHostsContainer.setVisibility(View.VISIBLE);
                        toggleView.setText(showLessText);
                        toggleView.setContentDescription(showLessText);
                        alwaysRadioButton.setContentDescription(
                                alwaysOptionTitle
                                        + "\n"
                                        + alwaysOptionSubtext
                                        + "\n"
                                        + allHostsText);
                    }
                    v.requestFocus();
                });
    }

    private void populateSiteListColumn(
            LayoutInflater inflater,
            LinearLayout column,
            String[] hosts,
            int startIndex,
            int endIndex) {
        int itemVerticalMarginPx =
                Math.round(4 * mContext.getResources().getDisplayMetrics().density);
        for (int i = startIndex; i < endIndex; i++) {
            String siteText = hosts[i];
            if (siteText.isEmpty()) continue;

            View row =
                    inflater.inflate(
                            R.layout.extension_install_dialog_site_access_item, column, false);
            TextViewWithLeading bulletView = row.findViewById(R.id.site_access_item_bullet);
            bulletView.setText("• ");
            TextViewWithLeading domainView = row.findViewById(R.id.site_access_item_domain);
            domainView.setText(siteText);
            row.setContentDescription(siteText);

            if (column.getChildCount() > 0) {
                LinearLayout.LayoutParams params =
                        (LinearLayout.LayoutParams) row.getLayoutParams();
                params.topMargin = itemVerticalMarginPx;
            }
            column.addView(row);
        }
    }

    @CalledByNative
    public void withWebstoreData(
            @JniType("std::u16string") final String storeLinkText,
            @JniType("std::u16string") final String ratingText,
            @JniType("std::u16string") final String userCountText,
            double averageRating,
            @JniType("std::string") final String storeUrl) {
        View contentView = getContentView();
        LinearLayout webstoreInfoContainer = contentView.findViewById(R.id.webstore_info_container);
        webstoreInfoContainer.setVisibility(View.VISIBLE);

        if (!ratingText.isEmpty()) {
            TextView userCountView = contentView.findViewById(R.id.webstore_user_count);
            userCountView.setText(ratingText);
            userCountView.setVisibility(View.VISIBLE);
        }

        RatingBar ratingBar = contentView.findViewById(R.id.webstore_rating_bar);
        if (ratingBar != null) {
            ratingBar.setRating((float) averageRating);
            ratingBar.setVisibility(View.VISIBLE);
        }
        if (!userCountText.isEmpty()) {
            TextView realUserCountView = contentView.findViewById(R.id.webstore_real_user_count);
            realUserCountView.setText(userCountText);
            realUserCountView.setVisibility(View.VISIBLE);
        }
        if (!storeLinkText.isEmpty()) {
            TextView storeLink = contentView.findViewById(R.id.store_link);
            storeLink.setText(storeLinkText);
            storeLink.setVisibility(View.VISIBLE);
            storeLink.setOnClickListener(
                    v -> {
                        if (mNative == null) return;
                        ExtensionInstallDialogBridgeJni.get().onStoreLinkClicked(mNative, storeUrl);
                    });
        }
    }

    /** Shows the extension install dialog. */
    @CalledByNative
    public void showDialog() {
        mDialogModel = mPropertyModelBuilder.build();
        mModalDialogManager.showDialog(mDialogModel, ModalDialogManager.ModalDialogType.TAB);
    }

    @Override
    public void onClick(PropertyModel model, int buttonType) {
        ModalDialogManager modalDialogManager = assumeNonNull(mModalDialogManager);
        if (buttonType == ModalDialogProperties.ButtonType.POSITIVE) {
            modalDialogManager.dismissDialog(model, DialogDismissalCause.POSITIVE_BUTTON_CLICKED);
        } else {
            modalDialogManager.dismissDialog(model, DialogDismissalCause.NEGATIVE_BUTTON_CLICKED);
        }
    }

    @Override
    public void onDismiss(PropertyModel model, int dismissalCause) {
        if (mNative == null) return;
        switch (dismissalCause) {
            case DialogDismissalCause.POSITIVE_BUTTON_CLICKED:
                String justificationText = "";
                if (mJustificationInputText != null) {
                    Editable text = mJustificationInputText.getText();
                    if (text != null) {
                        justificationText = text.toString().trim();
                    }
                }
                boolean withWithheldPermissions =
                        mOnClickRadioButton != null && mOnClickRadioButton.isChecked();
                ExtensionInstallDialogBridgeJni.get()
                        .onDialogAccepted(mNative, justificationText, withWithheldPermissions);
                break;
            case DialogDismissalCause.NEGATIVE_BUTTON_CLICKED:
                ExtensionInstallDialogBridgeJni.get().onDialogCanceled(mNative);
                break;
            default:
                ExtensionInstallDialogBridgeJni.get().onDialogDismissed(mNative);
                break;
        }
        mNative.destroy();
        mNative = null;
    }

    /** Enables or disables the positive button in the dialog. */
    private void setPositiveButtonDisabled(boolean disabled) {
        // This method can only run AFTER the dialog model has been built.
        // If mDialogModel is null, we can't update the button state yet.
        if (mDialogModel == null) return;

        mDialogModel.set(ModalDialogProperties.POSITIVE_BUTTON_DISABLED, disabled);
    }

    /** Returns the content view for the dialog, inflating it if necessary. */
    private View getContentView() {
        if (mContentView == null) {
            mContentView =
                    LayoutInflater.from(mContext).inflate(R.layout.extension_install_dialog, null);
        }
        return mContentView;
    }

    public void setContentViewForTesting(View view) {
        mContentView = view;
    }

    @NativeMethods
    interface Natives {
        void onDialogAccepted(
                JniPtr<NativeExtensionInstallDialogViewAndroid> self,
                @JniType("std::string") String justificationText,
                boolean withWithheldPermissions);

        void onDialogCanceled(JniPtr<NativeExtensionInstallDialogViewAndroid> self);

        void onDialogDismissed(JniPtr<NativeExtensionInstallDialogViewAndroid> self);

        void onStoreLinkClicked(
                JniPtr<NativeExtensionInstallDialogViewAndroid> self,
                @JniType("std::string") String storeUrl);
    }
}
