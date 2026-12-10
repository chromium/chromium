// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.android.webid;

import static androidx.browser.customtabs.CustomTabsIntent.COLOR_SCHEME_DARK;
import static androidx.browser.customtabs.CustomTabsIntent.COLOR_SCHEME_LIGHT;

import static org.chromium.build.NullUtil.assertNonNull;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.pm.ResolveInfo;
import android.net.Uri;
import android.provider.Browser;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewStub;
import android.widget.TextView;

import androidx.annotation.Px;
import androidx.annotation.VisibleForTesting;
import androidx.browser.customtabs.CustomTabsIntent;
import androidx.recyclerview.widget.LinearLayoutManager;
import androidx.recyclerview.widget.RecyclerView;

import org.chromium.base.Callback;
import org.chromium.base.IntentUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.blink.mojom.RpContext;
import org.chromium.blink.mojom.RpMode;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.LaunchIntentDispatcher;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider.IncognitoCctCallerId;
import org.chromium.chrome.browser.customtabs.BaseCustomTabActivity;
import org.chromium.chrome.browser.customtabs.IncognitoCustomTabIntentDataProvider;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.android.webid.data.Account;
import org.chromium.chrome.browser.ui.android.webid.data.IdentityCredentialTokenError;
import org.chromium.chrome.browser.ui.android.webid.data.IdentityProviderData;
import org.chromium.chrome.browser.ui.android.webid.data.IdentityProviderMetadata;
import org.chromium.chrome.browser.ui.android.webid.data.NativeAppRequestOptions;
import org.chromium.chrome.browser.ui.android.webid.data.RelyingPartyData;
import org.chromium.chrome.browser.ui.signin.account_picker.AccountPickerItemDecoration;
import org.chromium.chrome.browser.webid.DigitalAssetLinksVerifier;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.embedder_support.util.Origin;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.content.webid.IdentityRequestDialogDismissReason;
import org.chromium.content.webid.IdentityRequestDialogLinkType;
import org.chromium.content_public.browser.ContentFeatureMap;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.common.ContentFeatures;
import org.chromium.ui.base.PageTransition;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.base.WindowAndroid.ActivityStateObserver;
import org.chromium.ui.modelutil.LayoutViewBuilder;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;
import org.chromium.ui.modelutil.SimpleRecyclerViewAdapter;
import org.chromium.ui.util.ColorUtils;
import org.chromium.url.GURL;

import java.lang.ref.WeakReference;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/**
 * Creates the AccountSelection component. AccountSelection uses a bottom sheet to let the user
 * select an account.
 */
@NullMarked
public class AccountSelectionCoordinator
        implements AccountSelectionComponent, ActivityStateObserver {
    private static final String TAG = "AccountSelection";

    // Intent protocol shared with native identity provider applications. These
    // strings are a public cross-application contract: they are read by code
    // outside Chrome, so their values must never change once shipped, and they
    // are namespaced to avoid colliding with extras from other components.
    public static final String ACTION_ACTIVE_MODE_VIEW = "org.w3.fedcm.ACTION_ACTIVE_MODE_VIEW";

    // Request parameters, sent to the application. The IdP config URL is not
    // among them; it is the Intent's data URI.
    public static final String EXTRA_RP_ORIGIN = "org.w3.fedcm.RP_ORIGIN";
    // URL-encoded id_assertion_endpoint request parameters (client_id, nonce,
    // mode, fields, params, type, ...). This is byte-for-byte what Chrome would
    // have POSTed to the IdP's id_assertion_endpoint, so the native and HTTP
    // paths cannot drift as new request parameters are added.
    public static final String EXTRA_ASSERTION_PARAMS = "org.w3.fedcm.ASSERTION_PARAMS";
    public static final String EXTRA_LOGIN_HINT = "org.w3.fedcm.LOGIN_HINT";
    public static final String EXTRA_DOMAIN_HINT = "org.w3.fedcm.DOMAIN_HINT";

    // Response parameters, returned by the application. Exactly one of
    // EXTRA_TOKEN or EXTRA_ERROR_CODE is expected; anything else is treated as
    // a dismissal.
    public static final String EXTRA_TOKEN = "org.w3.fedcm.TOKEN";
    public static final String EXTRA_ERROR_CODE = "org.w3.fedcm.ERROR_CODE";
    public static final String EXTRA_ERROR_URL = "org.w3.fedcm.ERROR_URL";

    private static final Map<Integer, WeakReference<AccountSelectionComponent.Delegate>>
            sFedCMDelegateMap = new HashMap<>();

    // A counter used to generate a unique ID every time a new showModalDialog()
    // call occurs.
    private static int sCurrentFedcmId;

    private final Tab mTab;
    private final WindowAndroid mWindowAndroid;
    private final BottomSheetController mBottomSheetController;
    private final AccountSelectionComponent.Delegate mDelegate;
    // The sheet and the mediator that shows the FedCM UI in it. The active mode sheet replaces the
    // passive mode one when a passive mode request asks for permission through it, see
    // `switchToActiveSheetForPermission()`. A new passive mode sheet then replaces the active mode
    // one if the failure dialog is shown, see `showFailureDialog()`.
    private AccountSelectionBottomSheetContent mBottomSheetContent;
    private AccountSelectionMediator mMediator;
    private @Nullable WeakReference<AccountSelectionComponent> mPopupComponent;
    private @Nullable WeakReference<AccountSelectionComponent.Delegate> mOpenerDelegate;
    // The FedCM ID of the latest custom tab opened by `showModalDialog()`, or -1 if none.
    private int mLatestModalDialogFedCmId = -1;
    // Whether this observes the activity state of `mWindowAndroid`, which it does while a custom
    // tab that it opened may be shown.
    private boolean mIsObservingActivityState;

    public AccountSelectionCoordinator(
            Tab tab,
            WindowAndroid windowAndroid,
            BottomSheetController sheetController,
            @RpMode.EnumType int rpMode,
            boolean canShowUi,
            AccountSelectionComponent.Delegate delegate) {
        mTab = tab;
        mBottomSheetController = sheetController;
        mWindowAndroid = windowAndroid;
        mDelegate = delegate;
        createSheet(rpMode, canShowUi);

        // If this object is corresponding to the custom tab opened by showModalDialog, this
        // is the first chance to associate it with the opener, so do so now.
        int fedcmId = getFedCmId();
        if (fedcmId == -1) return;
        mOpenerDelegate = sFedCMDelegateMap.remove(fedcmId);
        AccountSelectionComponent.Delegate openerDelegate =
                mOpenerDelegate != null ? mOpenerDelegate.get() : null;
        if (openerDelegate == null) {
            return;
        }
        openerDelegate.setPopupComponent(this);
        // This lets the opener tie this custom tab to the request that opened it.
        openerDelegate.onModalDialogAssociated(assertNonNull(mTab.getWebContents()));
    }

    /**
     * Creates the sheet for {@code rpMode} and the mediator that shows the FedCM UI in it, and sets
     * {@link #mBottomSheetContent} and {@link #mMediator} to them.
     */
    private void createSheet(@RpMode.EnumType int rpMode, boolean canShowUi) {
        Context context = assertNonNull(mWindowAndroid.getContext().get());

        PropertyModel model =
                new PropertyModel.Builder(AccountSelectionProperties.ItemProperties.ALL_KEYS)
                        .build();
        // Construct view and its related adaptor to be displayed in the bottom sheet.
        ModelList sheetItems = new ModelList();
        View contentView = setupContentView(context, model, sheetItems, rpMode);
        RecyclerView sheetItemListView = contentView.findViewById(R.id.sheet_item_list);

        // Setup the bottom sheet content view.
        mBottomSheetContent =
                new AccountSelectionBottomSheetContent(
                        contentView,
                        mBottomSheetController,
                        sheetItemListView::computeVerticalScrollOffset,
                        rpMode);

        @Px
        int avatarSize =
                context.getResources()
                        .getDimensionPixelSize(
                                rpMode == RpMode.ACTIVE
                                        ? R.dimen.account_selection_active_mode_sheet_avatar_size
                                        : R.dimen.account_selection_account_avatar_size);
        mMediator =
                new AccountSelectionMediator(
                        mTab,
                        mDelegate,
                        model,
                        sheetItems,
                        mBottomSheetController,
                        mBottomSheetContent,
                        avatarSize,
                        rpMode,
                        context,
                        assertNonNull(mWindowAndroid.getModalDialogManager()),
                        canShowUi,
                        // Only the passive mode sheet can switch to the active mode one.
                        rpMode == RpMode.PASSIVE ? this::switchToActiveSheetForPermission : null);
    }

    /**
     * Replaces the current sheet with a new one for {@code rpMode}, without notifying the delegate.
     */
    private void replaceSheet(@RpMode.EnumType int rpMode) {
        boolean canShowUi = mMediator.canShowUi();
        // Hide the current sheet first, so that the bottom sheet can show the new one right away.
        mMediator.closeWithoutAnimation();
        createSheet(rpMode, canShowUi);
    }

    /**
     * Replaces the passive mode sheet with the active mode sheet's request permission dialog for
     * {@code account}, which also shows the identity provider's links, like desktop replaces the
     * bubble with the modal dialog. The rest of the flow continues in the active mode sheet, except
     * for the failure dialog, see {@link #showFailureDialog}.
     */
    private void switchToActiveSheetForPermission(
            RelyingPartyData rpData,
            List<Account> accounts,
            List<IdentityProviderData> idpDataList,
            Account account) {
        replaceSheet(RpMode.ACTIVE);
        mMediator.showRequestPermissionFromPassiveSheet(rpData, accounts, idpDataList, account);
    }

    static View setupContentView(
            Context context,
            PropertyModel model,
            ModelList sheetItems,
            @RpMode.EnumType int rpMode) {
        int accountSelectionSheetLayout =
                rpMode == RpMode.ACTIVE
                        ? R.layout.account_selection_active_mode_sheet
                        : R.layout.account_selection_sheet;
        View contentView = LayoutInflater.from(context).inflate(accountSelectionSheetLayout, null);
        if (rpMode == RpMode.ACTIVE) {
            ViewStub consentStub = contentView.findViewById(R.id.user_data_sharing_consent_stub);
            // With `FedCmPermissionUiWithContainer` enabled, the data sharing consent text is
            // shown next to an icon in a container. The identity provider's links are shown in the
            // container too, so `FedCmIdpLinks` also enables it.
            consentStub.setLayoutResource(
                    ChromeFeatureList.sFedCmPermissionUiWithContainer.isEnabled()
                                    || ChromeFeatureList.sFedCmIdpLinks.isEnabled()
                            ? R.layout.account_selection_active_mode_data_sharing_consent_container
                            : R.layout.account_selection_active_mode_data_sharing_consent_item);
            consentStub.inflate();
        }

        PropertyModelChangeProcessor.create(
                model, contentView, AccountSelectionViewBinder::bindContentView);

        RecyclerView sheetItemListView = contentView.findViewById(R.id.sheet_item_list);
        sheetItemListView.setLayoutManager(
                new LinearLayoutManager(
                        sheetItemListView.getContext(), LinearLayoutManager.VERTICAL, false));
        sheetItemListView.setItemAnimator(null);
        if (rpMode == RpMode.ACTIVE) {
            // AccountPickerItemDecoration updates the background and rounds the edges of the
            // account list items.
            sheetItemListView.addItemDecoration(new AccountPickerItemDecoration());
        }

        // Setup the recycler view to be updated as we update the sheet items.
        SimpleRecyclerViewAdapter adapter = new SimpleRecyclerViewAdapter(sheetItems);
        adapter.registerType(
                AccountSelectionProperties.ITEM_TYPE_ACCOUNT,
                new LayoutViewBuilder<>(
                        rpMode == RpMode.ACTIVE
                                ? R.layout.account_selection_active_mode_account_item
                                : R.layout.account_selection_account_item),
                AccountSelectionViewBinder::bindAccountView);
        adapter.registerType(
                AccountSelectionProperties.ITEM_TYPE_LOGIN,
                new LayoutViewBuilder<>(
                        rpMode == RpMode.ACTIVE
                                ? R.layout.account_selection_active_mode_add_account_row_item
                                : R.layout.account_selection_add_account_row_item),
                AccountSelectionViewBinder::bindLoginButtonView);
        adapter.registerType(
                AccountSelectionProperties.ITEM_TYPE_SEPARATOR,
                new LayoutViewBuilder<>(R.layout.account_selection_login_buttons_start_separator),
                (_, _, _) -> {});
        adapter.registerType(
                AccountSelectionProperties.ITEM_TYPE_IDP,
                new LayoutViewBuilder<>(R.layout.account_selection_active_mode_idp_item),
                AccountSelectionViewBinder::bindIdpView);
        adapter.registerType(
                AccountSelectionProperties.ITEM_TYPE_SHOW_IDP_PICKER,
                new LayoutViewBuilder<>(
                        R.layout.account_selection_active_mode_add_account_row_item),
                AccountSelectionViewBinder::bindShowIdpPickerView);
        sheetItemListView.setAdapter(adapter);

        return contentView;
    }

    static int generatedFedCmId() {
        // Get a non-negative number so that we can use -1 as an error.
        return ++sCurrentFedcmId;
    }

    @Override
    public boolean showAccounts(
            RelyingPartyData rpData,
            List<Account> accounts,
            List<IdentityProviderData> idpDataList,
            List<Account> newAccounts) {
        return mMediator.showAccounts(rpData, accounts, idpDataList, newAccounts);
    }

    @Override
    public boolean showFailureDialog(
            RelyingPartyData rpData,
            String idpForDisplay,
            IdentityProviderMetadata idpMetadata,
            @RpContext.EnumType int rpContext) {
        // Only passive mode shows the failure dialog, so if the active mode sheet replaced the
        // passive mode one, show it in a new passive mode sheet, like desktop shows it in a new
        // bubble.
        if (!mMediator.wasDismissed() && mMediator.wasSwitchedFromPassiveSheet()) {
            replaceSheet(RpMode.PASSIVE);
        }
        return mMediator.showFailureDialog(rpData, idpForDisplay, idpMetadata, rpContext);
    }

    @Override
    public boolean showErrorDialog(
            RelyingPartyData rpData,
            String idpForDisplay,
            IdentityProviderMetadata idpMetadata,
            @RpContext.EnumType int rpContext,
            IdentityCredentialTokenError error) {
        return mMediator.showErrorDialog(rpData, idpForDisplay, idpMetadata, rpContext, error);
    }

    @Override
    public boolean showLoadingDialog(
            RelyingPartyData rpData, String idpForDisplay, @RpContext.EnumType int rpContext) {
        return mMediator.showLoadingDialog(rpData, idpForDisplay, rpContext);
    }

    @Override
    public boolean showVerifyingDialog(
            RelyingPartyData rpData, Account account, boolean isAutoReauthn) {
        return mMediator.showVerifyingDialog(rpData, account, isAutoReauthn);
    }

    @Override
    public void close() {
        mMediator.close();
        // If this is the opener (not the popup), its request has ended, so a custom tab that it
        // opened can no longer be associated with it, and it no longer needs the activity state.
        if (mOpenerDelegate == null) {
            sFedCMDelegateMap.remove(mLatestModalDialogFedCmId);
            mLatestModalDialogFedCmId = -1;
            stopObservingActivityState();
            return;
        }
        // This is the popup, so we also need to finish the CCT activity.
        Activity activity = mWindowAndroid.getActivity().get();
        if (activity != null) {
            activity.finish();
        }
    }

    @Override
    public void setCanShowUi(boolean canShowUi) {
        mMediator.setCanShowUi(canShowUi);
    }

    @Override
    public String getTitle() {
        TextView title = mBottomSheetContent.getContentView().findViewById(R.id.header_title);
        return String.valueOf(title.getText());
    }

    @Override
    public @Nullable String getSubtitle() {
        TextView subtitle = mBottomSheetContent.getContentView().findViewById(R.id.header_subtitle);
        if (subtitle == null || subtitle.getText().length() == 0) return null;
        return String.valueOf(subtitle.getText());
    }

    @Override
    public void showUrl(@IdentityRequestDialogLinkType int linkType, GURL url) {
        Context context = assertNonNull(mWindowAndroid.getContext().get());
        mMediator.showUrl(context, linkType, url);
    }

    @Override
    public @Nullable WebContents showModalDialog(GURL url) {
        // Content only passes valid HTTP(S) URLs, so this check is preventative, as in desktop's
        // `FedCmModalDialogView::ShowPopupWindow()`.
        if (GURL.isEmptyOrInvalid(url) || !UrlUtilities.isHttpOrHttps(url)) {
            return null;
        }
        // The native counterpart only keeps the callback of the latest call to tie a custom tab to
        // the request, so a custom tab opened by an earlier call can no longer be associated with
        // this object.
        sFedCMDelegateMap.remove(mLatestModalDialogFedCmId);
        mLatestModalDialogFedCmId = -1;
        if (ContentFeatureMap.isEnabled(ContentFeatures.FED_CM_NATIVE_ID_PS)) {
            Intent intent = new Intent(Intent.ACTION_VIEW);
            intent.addCategory(Intent.CATEGORY_BROWSABLE);
            intent.setDataAndType(Uri.parse(url.getSpec()), "application/web-identity+json");
            findVerifiedApp(
                    intent,
                    url,
                    appPackage -> {
                        if (appPackage == null) {
                            launchCct(url);
                            return;
                        }
                        launchNativeApp(appPackage, url);
                    });
            return null;
        }

        launchCct(url);
        // CCT is opened asynchronously, and we do not have the WebContents for it yet.
        return null;
    }

    private void launchCct(GURL url) {
        Profile profile = mTab.getProfile();
        if (profile.isOffTheRecord() && !profile.isPrimaryOtrProfile()) {
            // Non-primary OTR profiles (e.g. Ephemeral Custom Tabs) cannot share their profile
            // with a newly launched Custom Tab. Dismiss so the FedCM request does not hang.
            mMediator.onDismissed(IdentityRequestDialogDismissReason.OTHER);
            return;
        }

        Context context = mWindowAndroid.getContext().get();
        if (context == null) {
            return;
        }

        CustomTabsIntent customTabIntent =
                new CustomTabsIntent.Builder()
                        .setShowTitle(true)
                        .setColorScheme(
                                ColorUtils.inNightMode(context)
                                        ? COLOR_SCHEME_DARK
                                        : COLOR_SCHEME_LIGHT)
                        .build();
        customTabIntent.intent.setData(Uri.parse(url.getSpec()));

        Intent intent =
                LaunchIntentDispatcher.createCustomTabActivityIntent(
                        context, customTabIntent.intent);
        intent.setPackage(context.getPackageName());
        intent.putExtra(Browser.EXTRA_APPLICATION_ID, context.getPackageName());
        // Keep `PageTransition.LINK`, the core type Custom Tabs use, but drop the `FROM_API` they
        // add by default, assuming that another app chose the URL. Here, the identity provider did.
        intent.putExtra(BrowserIntentUtils.EXTRA_PAGE_TRANSITION_TYPE, PageTransition.LINK);
        assert context instanceof Activity;
        // Set a new FedCM ID, and store it.
        mLatestModalDialogFedCmId = generatedFedCmId();
        sFedCMDelegateMap.put(
                mLatestModalDialogFedCmId,
                new WeakReference<AccountSelectionComponent.Delegate>(mDelegate));
        intent.putExtra(IntentHandler.EXTRA_FEDCM_ID, mLatestModalDialogFedCmId);
        if (profile.isOffTheRecord()) {
            IncognitoCustomTabIntentDataProvider.addIncognitoExtrasForChromeFeatures(
                    intent, IncognitoCctCallerId.FEDCM);
        }
        IntentUtils.addTrustedIntentExtras(intent);

        startObservingActivityState();
        context.startActivity(intent);
        mMediator.onModalDialogOpened();
    }

    @Override
    public void closeModalDialog() {
        if (mPopupComponent == null || mPopupComponent.get() == null) {
            return;
        }
        mPopupComponent.get().close();
        mDelegate.onModalDialogClosed();
    }

    @Override
    public void onModalDialogClosed() {
        // When the opener is notified that the CCT is about to be closed, we call
        // removeActivityStateObserver() so that we do not invoke onModalDialogClosedByUser() once
        // the activity is resumed.
        stopObservingActivityState();
        mMediator.onModalDialogClosed();
    }

    @Override
    public @Nullable WebContents getWebContents() {
        return mTab.getWebContents();
    }

    @Override
    public @Nullable WebContents getRpWebContents() {
        if (mOpenerDelegate == null || mOpenerDelegate.get() == null) {
            return null;
        }
        return mOpenerDelegate.get().getWebContents();
    }

    @Override
    public void setPopupComponent(AccountSelectionComponent component) {
        mPopupComponent = new WeakReference<>(component);
    }

    // ActivityStateObserver
    @Override
    public void onActivityPaused() {}

    @Override
    public void onActivityResumed() {
        // This method would only be invoked after showModalDialog() is invoked and a
        // CCT is opened (which register this as an observer), and then the CCT is
        // closed such that this is resumed. This method would then be invoked on the CCT opener's
        // object.
        stopObservingActivityState();
        mMediator.onModalDialogClosedByUser();
    }

    @Override
    public void onActivityDestroyed() {
        // The observer is only registered while the popup is being
        // shown, so we can just unconditionally record this histogram.
        RecordHistogram.recordBooleanHistogram(
                "Blink.FedCm.Android.ActivityDestroyedWhileCctShown", true);
    }

    private void startObservingActivityState() {
        // `addActivityStateObserver()` asserts that this isn't an observer yet.
        if (mIsObservingActivityState) return;
        mIsObservingActivityState = true;
        mWindowAndroid.addActivityStateObserver(this);
    }

    private void stopObservingActivityState() {
        // `removeActivityStateObserver()` asserts that this is an observer.
        if (!mIsObservingActivityState) return;
        mIsObservingActivityState = false;
        mWindowAndroid.removeActivityStateObserver(this);
    }

    @VisibleForTesting
    AccountSelectionMediator getMediator() {
        return mMediator;
    }

    /**
     * Finds an installed app package that handles {@code queryIntent} and is verified via Digital
     * Asset Links for {@code url}'s origin.
     */
    private void findVerifiedApp(
            Intent queryIntent, GURL url, Callback<@Nullable String> callback) {
        List<String> packages = getNativeAppPackages(queryIntent);
        if (packages.isEmpty()) {
            callback.onResult(null);
            return;
        }
        Origin origin = Origin.create(url.getSpec());
        if (origin == null) {
            callback.onResult(null);
            return;
        }
        findVerifiedPackage(packages, origin, callback);
    }

    /**
     * Returns, via {@code callback}, the first of {@code packages} that is verified via Digital
     * Asset Links for {@code origin}, or null if none is. Note that the callback may run
     * synchronously, e.g. when the relationship is allowlisted or no request could be sent.
     */
    private static void findVerifiedPackage(
            List<String> packages, Origin origin, Callback<@Nullable String> callback) {
        DigitalAssetLinksVerifier.checkPackages(
                packages,
                origin,
                index -> callback.onResult(index != -1 ? packages.get(index) : null));
    }

    private List<String> getNativeAppPackages(Intent intent) {
        Context context = mWindowAndroid.getContext().get();
        if (context == null) {
            return Collections.emptyList();
        }

        PackageManager pm = context.getPackageManager();
        List<ResolveInfo> resolveInfos = pm.queryIntentActivities(intent, 0);
        if (resolveInfos == null || resolveInfos.isEmpty()) {
            return Collections.emptyList();
        }

        List<String> targetPackages = new ArrayList<>();
        for (ResolveInfo info : resolveInfos) {
            targetPackages.add(info.activityInfo.packageName);
        }

        return targetPackages;
    }

    private void launchNativeApp(String packageName, GURL url) {
        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.addCategory(Intent.CATEGORY_BROWSABLE);
        intent.setDataAndType(Uri.parse(url.getSpec()), "application/web-identity+json");
        intent.setPackage(packageName);
        boolean launched = mWindowAndroid.showIntent(intent, new NativeAppIntentCallback(), null);
        if (launched) {
            mMediator.onModalDialogOpened();
        } else {
            launchCct(url);
        }
    }

    private class NativeAppIntentCallback implements WindowAndroid.IntentCallback {
        public NativeAppIntentCallback() {}

        @Override
        public void onIntentCompleted(int resultCode, @Nullable Intent data) {
            String token = null;
            if (data != null) {
                token = IntentUtils.safeGetStringExtra(data, EXTRA_TOKEN);
            }
            if (resultCode == Activity.RESULT_OK) {
                if (token != null) {
                    mDelegate.onNativeAppResult(token);
                } else {
                    mDelegate.onNativeAppLoginFinished();
                }
                mMediator.onModalDialogClosed();
            } else {
                mMediator.onModalDialogClosedByUser();
            }
        }
    }

    @Override
    public boolean showNativeAppUi(NativeAppRequestOptions requestOptions) {
        if (!ContentFeatureMap.isEnabled(ContentFeatures.FED_CM_NATIVE_ID_PS)) {
            return false;
        }
        // Launching a native application is a UI surface just like the bottom
        // sheet, so it is subject to the same suppression. In particular it must
        // not happen while an AI agent is driving the tab, since the user is not
        // necessarily present to interact with the application.
        if (!mMediator.canShowUi()) {
            return false;
        }
        GURL idpConfigUrl = requestOptions.getConfigUrl();
        Intent intent = new Intent(ACTION_ACTIVE_MODE_VIEW);
        intent.addCategory(Intent.CATEGORY_DEFAULT);
        intent.setData(Uri.parse(idpConfigUrl.getSpec()));

        // The return value is a contract with the native caller: true means the
        // UI is showing and the request is still alive. Dismissing reaches
        // native code that destroys the request (and its dialog controller),
        // so this method must never dismiss before it returns. When there is
        // nothing to hand off to, say so through the return value instead.
        List<String> packages = getNativeAppPackages(intent);
        Origin origin = Origin.create(idpConfigUrl.getSpec());
        if (packages.isEmpty() || origin == null) {
            return false;
        }

        // Digital Asset Links verification is usually asynchronous but can
        // complete synchronously (e.g. allowlisted or overridden relationships,
        // or when no request could be sent). Always defer the outcome, which
        // may dismiss, until after this method has returned.
        findVerifiedPackage(
                packages,
                origin,
                appPackage ->
                        PostTask.postTask(
                                TaskTraits.UI_DEFAULT,
                                () -> onNativeAppUiPackageVerified(appPackage, requestOptions)));
        return true;
    }

    private void onNativeAppUiPackageVerified(
            @Nullable String appPackage, NativeAppRequestOptions requestOptions) {
        // The request may have been dismissed or torn down while verification
        // was in flight. Launching an application at that point would put UI in
        // front of the user for a request that no longer exists, and nothing
        // would consume its result.
        if (mMediator.wasDismissed()) {
            return;
        }
        if (appPackage == null) {
            mMediator.onDismissed(IdentityRequestDialogDismissReason.OTHER);
            return;
        }
        launchNativeAppUi(appPackage, requestOptions);
    }

    private void launchNativeAppUi(String packageName, NativeAppRequestOptions requestOptions) {
        GURL idpConfigUrl = requestOptions.getConfigUrl();
        Intent intent = new Intent(ACTION_ACTIVE_MODE_VIEW);
        intent.addCategory(Intent.CATEGORY_DEFAULT);
        intent.setData(Uri.parse(idpConfigUrl.getSpec()));
        intent.setPackage(packageName);
        intent.putExtra(EXTRA_RP_ORIGIN, requestOptions.getRpOrigin());
        intent.putExtra(EXTRA_ASSERTION_PARAMS, requestOptions.getAssertionParams());

        String loginHint = requestOptions.getLoginHint();
        if (!loginHint.isEmpty()) {
            intent.putExtra(EXTRA_LOGIN_HINT, loginHint);
        }
        String domainHint = requestOptions.getDomainHint();
        if (!domainHint.isEmpty()) {
            intent.putExtra(EXTRA_DOMAIN_HINT, domainHint);
        }

        boolean launched = mWindowAndroid.showIntent(intent, new NativeAppUiIntentCallback(), null);
        if (!launched) {
            mMediator.onDismissed(IdentityRequestDialogDismissReason.OTHER);
        }
    }

    private class NativeAppUiIntentCallback implements WindowAndroid.IntentCallback {
        public NativeAppUiIntentCallback() {}

        @Override
        public void onIntentCompleted(int resultCode, @Nullable Intent data) {
            if (resultCode == Activity.RESULT_OK && data != null) {
                String token = IntentUtils.safeGetStringExtra(data, EXTRA_TOKEN);
                if (token != null) {
                    mDelegate.onNativeAppResult(token);
                    return;
                }
                String errorCode = IntentUtils.safeGetStringExtra(data, EXTRA_ERROR_CODE);
                String errorUrl = IntentUtils.safeGetStringExtra(data, EXTRA_ERROR_URL);
                if (errorCode != null) {
                    GURL url = errorUrl != null ? new GURL(errorUrl) : GURL.emptyGURL();
                    mDelegate.onNativeAppError(new IdentityCredentialTokenError(errorCode, url));
                    return;
                }
            }
            mMediator.onDismissed(IdentityRequestDialogDismissReason.OTHER);
        }
    }

    private int getFedCmId() {
        // This should be called on the object corresponding to the CCT.
        Activity activity = mWindowAndroid.getActivity().get();
        if (!(activity instanceof BaseCustomTabActivity customTabActivity)) {
            return -1;
        }
        var intentDataProvider = customTabActivity.getIntentDataProvider();
        Integer fedCmId = intentDataProvider != null ? intentDataProvider.getFedCmId() : null;
        return fedCmId != null ? fedCmId : -1;
    }
}
