// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.contextmenu;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.junit.Assert.fail;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyString;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doCallRealMethod;
import static org.mockito.Mockito.doNothing;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.ui.listmenu.ListItemType.MENU_ITEM;
import static org.chromium.ui.listmenu.ListMenuItemProperties.ENABLED;
import static org.chromium.ui.listmenu.ListMenuItemProperties.MENU_ITEM_ID;
import static org.chromium.ui.listmenu.ListMenuItemProperties.TITLE;

import android.app.Activity;
import android.app.PendingIntent;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.os.Build;
import android.os.Build.VERSION;
import android.os.Build.VERSION_CODES;
import android.view.ContextThemeWrapper;

import androidx.browser.customtabs.CustomContentAction;
import androidx.browser.customtabs.CustomTabsIntent;
import androidx.test.annotation.UiThreadTest;
import androidx.test.filters.SmallTest;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.Callback;
import org.chromium.base.CollectionUtil;
import org.chromium.base.ContextUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.FeatureList;
import org.chromium.base.ThreadUtils;
import org.chromium.base.TriState;
import org.chromium.base.UserDataHost;
import org.chromium.base.supplier.SupplierUtils;
import org.chromium.base.test.params.ParameterAnnotations.UseMethodParameter;
import org.chromium.base.test.params.ParameterAnnotations.UseRunnerDelegate;
import org.chromium.base.test.params.ParameterProvider;
import org.chromium.base.test.params.ParameterSet;
import org.chromium.base.test.params.ParameterizedRunner;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.Restriction;
import org.chromium.blink_public.common.BlinkFeatures;
import org.chromium.blink_public.common.ContextMenuDataMediaFlags;
import org.chromium.blink_public.common.ContextMenuDataMediaType;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeCommandIds;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.KeyboardShortcuts;
import org.chromium.chrome.browser.KeyboardShortcutsJni;
import org.chromium.chrome.browser.contextmenu.ChromeContextMenuPopulator.ContextMenuMode;
import org.chromium.chrome.browser.contextmenu.ContextMenuCoordinator.ContextMenuItemType;
import org.chromium.chrome.browser.download.DownloadUtils;
import org.chromium.chrome.browser.enterprise.util.DataProtectionBridge;
import org.chromium.chrome.browser.ephemeraltab.EphemeralTabCoordinator;
import org.chromium.chrome.browser.firstrun.FirstRunStatus;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.glic.GlicKeyedService;
import org.chromium.chrome.browser.glic.GlicKeyedService.GlicInvocationSource;
import org.chromium.chrome.browser.glic.GlicKeyedServiceFactory;
import org.chromium.chrome.browser.glic.GlicMetrics;
import org.chromium.chrome.browser.glic.GlicMetricsJni;
import org.chromium.chrome.browser.gsa.GSAUtils;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.lens.LensEntryPoint;
import org.chromium.chrome.browser.lens.LensIntentParams;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileJni;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactory;
import org.chromium.chrome.browser.selection.ChromeSelectionDropdownMenuDelegate;
import org.chromium.chrome.browser.share.ChromeShareExtras;
import org.chromium.chrome.browser.share.ShareDelegate;
import org.chromium.chrome.browser.share.ShareDelegate.ShareOrigin;
import org.chromium.chrome.browser.share.link_to_text.LinkToTextHelper;
import org.chromium.chrome.browser.share.send_tab_to_self.SendTabToSelfAndroidBridge;
import org.chromium.chrome.browser.share.send_tab_to_self.SendTabToSelfAndroidBridgeJni;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabContextMenuItemDelegate;
import org.chromium.chrome.browser.translate.TranslateBridge;
import org.chromium.chrome.browser.translate.TranslateBridgeJni;
import org.chromium.chrome.browser.ui.signin.ForcedSigninStatusProvider;
import org.chromium.chrome.test.ChromeJUnit4RunnerDelegate;
import org.chromium.chrome.test.OverrideContextWrapperTestRule;
import org.chromium.components.browser_ui.share.ShareParams;
import org.chromium.components.embedder_support.contextmenu.ContextMenuImageFormat;
import org.chromium.components.embedder_support.contextmenu.ContextMenuNativeDelegate;
import org.chromium.components.embedder_support.contextmenu.ContextMenuParams;
import org.chromium.components.embedder_support.util.EmbedderSupportFeatures;
import org.chromium.components.externalauth.ExternalAuthUtils;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.search_engines.TemplateUrlService;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.signin.test.util.TestAccounts;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.content_public.browser.RenderFrameHost;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.test.NativeLibraryTestUtils;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.DeviceInput;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.listmenu.ListItemType;
import org.chromium.ui.listmenu.ListMenuItemProperties;
import org.chromium.ui.listmenu.MenuModelBridge;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.ModelListAdapter;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.mojom.MenuSourceType;
import org.chromium.url.GURL;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

/** Unit tests for the context menu logic of Chrome. */
@RunWith(ParameterizedRunner.class)
@UseRunnerDelegate(ChromeJUnit4RunnerDelegate.class)
@Batch(Batch.UNIT_TESTS)
@DisableFeatures({
    ChromeFeatureList.LENS_OVERLAY_ANDROID,
    ChromeFeatureList.ENABLE_DOWNLOAD_SAVE_AS_CONTEXT_MENU,
    ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU,
})
public class ChromeContextMenuPopulatorTest {
    private static final String DATA_URL = "data:encodedstringblahblah";
    private static final String PAGE_URL = "http://www.blah.com/page_url";
    private static final String LINK_URL = "http://www.blah.com/other_blah";
    private static final String LINK_TEXT = "BLAH!";
    private static final String IMAGE_SRC_URL = "http://www.blah.com/image.jpg";
    private static final String IMAGE_TITLE_TEXT = "IMAGE!";
    private static final String RETRIEVED_IMAGE_URL = "http://www.blah.com/retrieved_image.jpg";
    private static final Uri RETRIEVED_IMAGE_URI =
            Uri.parse("content://com.my.app.testing/mock/image.png");

    public static class ContextMenuPopulatorTestParams implements ParameterProvider {
        private static final List<ParameterSet> sMethodParams =
                Arrays.asList(
                        new ParameterSet().value(false).name("FirstRunExperience"),
                        new ParameterSet().value(true).name("ForcedSigninScreen"));

        @Override
        public List<ParameterSet> getParameters() {
            return sMethodParams;
        }
    }

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public OverrideContextWrapperTestRule mAutomotiveRule = new OverrideContextWrapperTestRule();

    @Mock private TabContextMenuItemDelegate mItemDelegate;
    @Mock private Tab mTab;
    @Mock private TemplateUrlService mTemplateUrlService;
    @Mock private ShareDelegate mShareDelegate;
    @Mock private ExternalAuthUtils mExternalAuthUtils;
    @Mock private IdentityServicesProvider mIdentityServicesProvider;
    @Mock private IdentityManager mIdentityManager;
    @Mock private DataProtectionBridge.Natives mDataProtectionBridgeMock;
    @Mock private SendTabToSelfAndroidBridge.Natives mSendTabToSelfAndroidBridgeNatives;
    @Mock private ContextMenuNativeDelegate mNativeDelegate;
    @Mock private WebContents mWebContents;
    @Mock private RenderFrameHost mRenderFrameHost;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private Profile mProfile;
    @Mock private Profile.Natives mProfileNatives;
    @Mock private MenuModelBridge mMenuModelBridge;
    @Mock private ChromeContextMenuPopulator.PendingIntentSender mMockPendingIntentSender;
    @Mock private ForcedSigninStatusProvider mMockForcedSigninStatusProvider;
    @Mock private TranslateBridge.Natives mTranslateBridgeMock;
    @Mock private KeyboardShortcuts.Natives mKeyboardShortcutsJniMock;
    @Mock private GlicKeyedService mGlicKeyedService;
    @Mock private GlicMetrics.Natives mGlicMetricsJni;
    @Captor private ArgumentCaptor<Callback<Uri>> mImageSavedCallbackCaptor;
    @Captor private ArgumentCaptor<Callback<Boolean>> mPolicyCallbackCaptor;

    private Activity mActivity;
    private UserDataHost mUserDataHost;
    private ChromeContextMenuPopulator mPopulator;

    @Before
    public void setUp() {
        FeatureList.setDisableNativeForTesting(true);
        DeviceInfo.setIsDesktopForTesting(false);
        ChromeContextMenuPopulator.setIsDefaultBrowserForTesting(false);
        mAutomotiveRule.setIsAutomotive(false);
        DownloadUtils.setIsDownloadRestrictedByPolicyForTesting(TriState.FALSE);
        NativeLibraryTestUtils.loadNativeLibraryNoBrowserProcess();
        UserPrefs.setPrefServiceForTesting(mProfile, PrefService.createForTesting());
        GlicEnabling.setEnabledForTesting(false);
        ExternalAuthUtils.setInstanceForTesting(mExternalAuthUtils);
        SendTabToSelfAndroidBridgeJni.setInstanceForTesting(mSendTabToSelfAndroidBridgeNatives);
        when(mSendTabToSelfAndroidBridgeNatives.getEntryPointDisplayReason(any(), anyString()))
                .thenReturn(1);
        when(mMenuModelBridge.populateModelList()).thenReturn(new ModelList());
        TranslateBridgeJni.setInstanceForTesting(mTranslateBridgeMock);
        when(mTranslateBridgeMock.getTargetLanguage(any())).thenReturn("en");
        KeyboardShortcutsJni.setInstanceForTesting(mKeyboardShortcutsJniMock);
        when(mKeyboardShortcutsJniMock.getShortcutTextForCommandId(anyInt())).thenReturn("");

        GURL pageUrl = new GURL(PAGE_URL);
        when(mItemDelegate.getPageUrl()).thenReturn(pageUrl);
        when(mItemDelegate.isIncognitoSupported()).thenReturn(true);
        when(mItemDelegate.supportsCall()).thenReturn(true);
        when(mItemDelegate.supportsSendEmailMessage()).thenReturn(true);
        when(mItemDelegate.supportsSendTextMessage()).thenReturn(true);
        when(mItemDelegate.supportsAddToContacts()).thenReturn(true);
        when(mItemDelegate.supportsOpenImageInNewTab()).thenReturn(true);
        when(mItemDelegate.supportsOpenInEphemeralTab()).thenReturn(true);
        when(mItemDelegate.supportsSaveImage()).thenReturn(true);
        when(mItemDelegate.supportsSearchByImage()).thenReturn(true);
        when(mItemDelegate.supportsInspectElement()).thenReturn(true);
        when(mItemDelegate.getWebContents()).thenReturn(mWebContents);
        when(mItemDelegate.getTab()).thenReturn(mTab);
        when(mTab.getUrl()).thenReturn(pageUrl);
        when(mTab.getWebContents()).thenReturn(mWebContents);
        when(mTab.getProfile()).thenReturn(mProfile);
        when(mTab.isIncognito()).thenReturn(false);
        when(mTab.getUserDataHost())
                .thenAnswer(
                        (invocation) -> {
                            if (mUserDataHost == null) {
                                mUserDataHost = new UserDataHost();
                            }
                            return mUserDataHost;
                        });
        when(mWebContents.getMainFrame()).thenReturn(mRenderFrameHost);
        when(mNativeDelegate.getRenderFrameHost()).thenReturn(mRenderFrameHost);
        when(mRenderFrameHost.isOutermostMainFrame()).thenReturn(true);
        when(mWebContents.getTopLevelNativeWindow()).thenReturn(mWindowAndroid);
        when(mItemDelegate.canCurrentTabGoBack()).thenReturn(true);
        when(mItemDelegate.canCurrentTabGoForward()).thenReturn(true);

        TemplateUrlServiceFactory.setInstanceForTesting(mTemplateUrlService);
        when(mTemplateUrlService.isDefaultSearchEngineGoogle()).thenReturn(true);
        ProfileJni.setInstanceForTesting(mProfileNatives);
        when(mProfileNatives.fromWebContents(eq(mWebContents))).thenReturn(mProfile);
        GlicMetricsJni.setInstanceForTesting(mGlicMetricsJni);
        when(mGlicMetricsJni.getMetricsInfix(any())).thenReturn("Consumer");
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);

        IdentityServicesProvider.setInstanceForTests(mIdentityServicesProvider);
        when(mIdentityServicesProvider.getIdentityManager(any())).thenReturn(mIdentityManager);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mActivity = new Activity();
                    ApplicationStatus.onStateChangeForTesting(mActivity, ActivityState.CREATED);
                });
        ForcedSigninStatusProvider.setInstanceForTesting(mMockForcedSigninStatusProvider);
        DataProtectionBridge.setInstanceForTesting(mDataProtectionBridgeMock);
        doAnswer(
                        (invocation) -> {
                            Callback<Boolean> callback = invocation.getArgument(2);
                            callback.onResult(true);
                            return null;
                        })
                .when(mDataProtectionBridgeMock)
                .verifyGenericCopyImageActionIsAllowedByPolicy(anyString(), any(), any());
    }

    @After
    public void tearDown() {
        IdentityServicesProvider.setInstanceForTests(null);
        DataProtectionBridge.setInstanceForTesting(null);
        GlicKeyedServiceFactory.setForTesting(null);
        DownloadUtils.setIsDownloadRestrictedByPolicyForTesting(TriState.NOT_SET);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ApplicationStatus.resetActivitiesForInstrumentationTests();
                    mActivity = null;
                });
    }

    private void initializePopulator(@ContextMenuMode int mode, ContextMenuParams params) {
        initializePopulator(mode, params, false, false, true);
    }

    private void initializePopulator(
            @ContextMenuMode int mode,
            ContextMenuParams params,
            boolean shouldShowDeveloperMenu,
            boolean shouldShowViewPageSourceMenu,
            boolean supportPrint) {
        initializePopulator(
                mode,
                params,
                List.of(),
                shouldShowDeveloperMenu,
                shouldShowViewPageSourceMenu,
                supportPrint);
    }

    private void initializePopulator(
            @ContextMenuMode int mode,
            ContextMenuParams params,
            List<CustomContentAction> actions) {
        initializePopulator(mode, params, actions, false, false, true);
    }

    private void initializePopulator(
            @ContextMenuMode int mode,
            ContextMenuParams params,
            List<CustomContentAction> actions,
            boolean shouldShowDeveloperMenu,
            boolean shouldShowViewPageSourceMenu,
            boolean supportPrint) {
        when(mItemDelegate.supportsOpenImageInNewTab())
                .thenReturn(
                        mode == ChromeContextMenuPopulator.ContextMenuMode.NORMAL
                                || mode
                                        == ChromeContextMenuPopulator.ContextMenuMode
                                                .THIN_WEB_VIEW);
        when(mItemDelegate.supportsOpenInEphemeralTab())
                .thenReturn(
                        mode == ChromeContextMenuPopulator.ContextMenuMode.NORMAL
                                || mode == ChromeContextMenuPopulator.ContextMenuMode.CUSTOM_TAB
                                || mode
                                        == ChromeContextMenuPopulator.ContextMenuMode
                                                .THIN_WEB_VIEW);
        when(mItemDelegate.supportsSearchByImage())
                .thenReturn(
                        mode == ChromeContextMenuPopulator.ContextMenuMode.NORMAL
                                || mode == ChromeContextMenuPopulator.ContextMenuMode.CUSTOM_TAB
                                || mode
                                        == ChromeContextMenuPopulator.ContextMenuMode
                                                .THIN_WEB_VIEW);

        Context themedContext =
                new ContextThemeWrapper(
                        ContextUtils.getApplicationContext(), R.style.Theme_Chromium_Activity);

        mPopulator =
                Mockito.spy(
                        new ChromeContextMenuPopulator(
                                mItemDelegate,
                                SupplierUtils.of(mShareDelegate),
                                actions,
                                mode,
                                themedContext,
                                params,
                                mNativeDelegate));
        GSAUtils.setFakePassableGsaEnvironmentForTesting(true);
        doReturn(mTemplateUrlService).when(mPopulator).getTemplateUrlService();
        doReturn(true).when(mPopulator).shouldShowEmptySpaceContextMenu();
        doReturn(false).when(mPopulator).shouldEnableTranslateItem();
        doReturn(true).when(mExternalAuthUtils).isGoogleSigned(IntentHandler.PACKAGE_GSA);
        doReturn(shouldShowDeveloperMenu).when(mPopulator).shouldShowDeveloperMenu();
        doReturn(shouldShowViewPageSourceMenu).when(mPopulator).shouldShowViewPageSourceMenu();
        doReturn(supportPrint).when(mItemDelegate).isPrintSupported();
        doNothing().when(mPopulator).maybeRecordBooleanUkm(anyString(), anyString());
    }

    private void checkMenuOptions(List<Integer> disabled, int[]... groups) {
        List<ModelList> contextMenuState = mPopulator.buildContextMenu();

        assertEquals(
                "Number of groups doesn't match",
                groups[0] == null ? 0 : groups.length,
                contextMenuState.size());

        for (int i = 0; i < contextMenuState.size(); i++) {
            int[] availableInTab = new int[contextMenuState.get(i).size()];
            for (int j = 0; j < contextMenuState.get(i).size(); j++) {
                PropertyModel model = contextMenuState.get(i).get(j).model;
                assertEquals(
                        "'" + model.get(TITLE) + "' has different enablement setting than expected",
                        !disabled.contains(model.get(MENU_ITEM_ID)),
                        model.get(ENABLED));
                availableInTab[j] = model.get(MENU_ITEM_ID);
            }

            int[] expectedItemsInGroup = groups[i];

            // Strip ephemeral tab options if they're not supported.
            if (!EphemeralTabCoordinator.isSupported()) {
                ArrayList<Integer> updatedList = new ArrayList<>();
                for (int initialListIndex = 0;
                        initialListIndex < expectedItemsInGroup.length;
                        initialListIndex++) {
                    if (expectedItemsInGroup[initialListIndex]
                                    != R.id.contextmenu_open_in_ephemeral_tab
                            && expectedItemsInGroup[initialListIndex]
                                    != R.id.contextmenu_open_image_in_ephemeral_tab) {
                        updatedList.add(expectedItemsInGroup[initialListIndex]);
                    }
                }
                expectedItemsInGroup = CollectionUtil.integerCollectionToIntArray(updatedList);
            }

            if (!Arrays.equals(expectedItemsInGroup, availableInTab)) {
                StringBuilder generatedInfo = new StringBuilder();
                for (int j = 0; j < contextMenuState.get(i).size(); j++) {
                    generatedInfo.append("'");
                    generatedInfo.append(contextMenuState.get(i).get(j).model.get(MENU_ITEM_ID));
                    generatedInfo.append("' ");
                }
                StringBuilder expectedInfo = new StringBuilder();
                for (int j = 0; j < expectedItemsInGroup.length; j++) {
                    expectedInfo.append("'");
                    expectedInfo.append(expectedItemsInGroup[j]);
                    expectedInfo.append("' ");
                }
                fail(
                        "Items in group "
                                + i
                                + " don't match, expecting: "
                                + expectedInfo.toString()
                                + ", generated: "
                                + generatedInfo.toString());
            }
        }
    }

    private void checkMenuOptions(int[]... groups) {
        checkMenuOptions(/* disabled= */ new ArrayList<>(), groups);
    }

    private ContextMenuParams getPageParams() {
        return new ContextMenuParams(
                null,
                mMenuModelBridge,
                ContextMenuDataMediaType.NONE,
                ContextMenuDataMediaFlags.MEDIA_NONE,
                new GURL(PAGE_URL),
                GURL.emptyGURL(),
                "",
                GURL.emptyGURL(),
                GURL.emptyGURL(),
                "",
                null,
                false,
                0,
                0,
                MenuSourceType.TOUCH,
                false,
                false,
                /* additionalNavigationParams= */ null);
    }

    private ContextMenuParams getLinkParamsWithUrl(String linkUrl) {
        return new ContextMenuParams(
                null,
                mMenuModelBridge,
                ContextMenuDataMediaType.NONE,
                ContextMenuDataMediaFlags.MEDIA_NONE,
                new GURL(PAGE_URL),
                new GURL(linkUrl),
                LINK_TEXT,
                GURL.emptyGURL(),
                GURL.emptyGURL(),
                "",
                null,
                false,
                0,
                0,
                MenuSourceType.TOUCH,
                false,
                /* openedFromInterestFor= */ false,
                /* additionalNavigationParams= */ null);
    }

    private ContextMenuParams getImageLinkParams() {
        return new ContextMenuParams(
                null,
                mMenuModelBridge,
                ContextMenuDataMediaType.IMAGE,
                ContextMenuDataMediaFlags.MEDIA_NONE,
                new GURL(PAGE_URL),
                new GURL(LINK_URL),
                "",
                GURL.emptyGURL(),
                new GURL(IMAGE_SRC_URL),
                IMAGE_TITLE_TEXT,
                null,
                true,
                0,
                0,
                MenuSourceType.TOUCH,
                false,
                /* openedFromInterestFor= */ false,
                /* additionalNavigationParams= */ null);
    }

    private ContextMenuParams getHttpLinkParams() {
        return getLinkParamsWithUrl(LINK_URL);
    }

    private ContextMenuParams getInterestForLinkParams() {
        return new ContextMenuParams(
                null,
                mMenuModelBridge,
                ContextMenuDataMediaType.NONE,
                ContextMenuDataMediaFlags.MEDIA_NONE,
                new GURL(PAGE_URL),
                new GURL(LINK_URL),
                LINK_TEXT,
                GURL.emptyGURL(),
                GURL.emptyGURL(),
                "",
                null,
                false,
                0,
                0,
                MenuSourceType.TOUCH,
                false,
                /* openedFromInterestFor= */ true,
                /* additionalNavigationParams= */ null);
    }

    private ContextMenuParams createVideoParams(@ContextMenuDataMediaFlags int mediaFlags) {
        GURL sourceUrl = new GURL("http://www.blah.com/");
        GURL url = new GURL(sourceUrl.getSpec() + "I_love_mouse_video.avi");
        return new ContextMenuParams(
                null,
                mMenuModelBridge,
                ContextMenuDataMediaType.VIDEO,
                mediaFlags,
                new GURL(PAGE_URL),
                url,
                "VIDEO!",
                GURL.emptyGURL(),
                sourceUrl,
                "",
                null,
                true,
                0,
                0,
                MenuSourceType.TOUCH,
                false,
                /* openedFromInterestFor= */ false,
                /* additionalNavigationParams= */ null);
    }

    @Test
    @SmallTest
    @UiThreadTest
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    @UseMethodParameter(ContextMenuPopulatorTestParams.class)
    public void testHttpLink(boolean isForcedSigninShowing) {
        setMandatoryFlowCompleted(isForcedSigninShowing, /* isCompleted= */ false);
        ContextMenuParams params = getHttpLinkParams();

        int[] expected = {R.id.contextmenu_copy_link_address, R.id.contextmenu_copy_link_text};

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        checkMenuOptions(expected);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.CUSTOM_TAB, params);
        checkMenuOptions(expected);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.WEB_APP, params);
        checkMenuOptions(expected);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NETWORK_BOUND_TAB, params);
        checkMenuOptions(expected);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.THIN_WEB_VIEW, params);
        checkMenuOptions(expected);

        setMandatoryFlowCompleted(isForcedSigninShowing, /* isCompleted= */ true);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        int[] expected2 = {
            R.id.contextmenu_open_in_new_tab,
            R.id.contextmenu_open_in_new_tab_in_group,
            R.id.contextmenu_open_in_incognito_tab,
            R.id.contextmenu_open_in_ephemeral_tab,
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_read_later,
            R.id.contextmenu_share_link
        };
        expected2 =
                addItemIf(
                        VERSION.SDK_INT >= VERSION_CODES.S && !DeviceInfo.isAutomotive(),
                        expected2,
                        R.id.contextmenu_open_in_new_window,
                        3);
        checkMenuOptions(expected2);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.CUSTOM_TAB, params);
        int[] expected3 = {
            R.id.contextmenu_open_in_browser_id,
            R.id.contextmenu_open_in_ephemeral_tab,
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_read_later,
            R.id.contextmenu_share_link
        };
        checkMenuOptions(expected3);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.WEB_APP, params);
        int[] expected4 = {
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_read_later,
            R.id.contextmenu_share_link,
            R.id.contextmenu_open_in_chrome
        };
        checkMenuOptions(expected4);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NETWORK_BOUND_TAB, params);
        int[] expected5 = {
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_read_later,
            R.id.contextmenu_share_link
        };
        checkMenuOptions(expected5);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.THIN_WEB_VIEW, params);
        int[] expected6 = {
            R.id.contextmenu_open_in_ephemeral_tab,
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_share_link
        };
        checkMenuOptions(expected6);

        initializePopulator(
                ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params, true, false, true);
        int[] expected7Tab1 = {
            R.id.contextmenu_open_in_new_tab,
            R.id.contextmenu_open_in_new_tab_in_group,
            R.id.contextmenu_open_in_incognito_tab,
            R.id.contextmenu_open_in_ephemeral_tab,
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_read_later,
            R.id.contextmenu_share_link,
        };
        expected7Tab1 =
                addItemIf(
                        VERSION.SDK_INT >= VERSION_CODES.S && !DeviceInfo.isAutomotive(),
                        expected7Tab1,
                        R.id.contextmenu_open_in_new_window,
                        3);
        int[] expected7Tab2 = {
            R.id.contextmenu_inspect_element,
        };
        checkMenuOptions(expected7Tab1, expected7Tab2);
    }

    @Test
    @SmallTest
    @UiThreadTest
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testShowInterestInElement() {
        setAllMandatoryFlowsComplete();
        ContextMenuParams params = getInterestForLinkParams();

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        int[] expected = {
            R.id.contextmenu_open_in_new_tab,
            R.id.contextmenu_open_in_new_tab_in_group,
            R.id.contextmenu_open_in_incognito_tab,
            R.id.contextmenu_show_interest_in_element,
            R.id.contextmenu_open_in_ephemeral_tab,
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_read_later,
            R.id.contextmenu_share_link
        };
        expected =
                addItemIf(
                        VERSION.SDK_INT >= VERSION_CODES.S && !DeviceInfo.isAutomotive(),
                        expected,
                        R.id.contextmenu_open_in_new_window,
                        3);
        checkMenuOptions(expected);

        doNothing().when(mPopulator).recordContextMenuSelection(anyInt());
        assertTrue(
                "Clicking on show interest in element should be handled.",
                mPopulator.onItemSelected(R.id.contextmenu_show_interest_in_element));
        verify(mNativeDelegate).showInterestInElement();
    }

    @Test
    @SmallTest
    @UiThreadTest
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testHttpLinkWithDownloadBlockedByPolicy() {
        setAllMandatoryFlowsComplete();
        DownloadUtils.setIsDownloadRestrictedByPolicyForTesting(TriState.TRUE);
        ContextMenuParams params =
                new ContextMenuParams(
                        null,
                        mMenuModelBridge,
                        ContextMenuDataMediaType.NONE,
                        ContextMenuDataMediaFlags.MEDIA_NONE,
                        new GURL(PAGE_URL),
                        new GURL(LINK_URL),
                        LINK_TEXT,
                        GURL.emptyGURL(),
                        GURL.emptyGURL(),
                        "",
                        null,
                        false,
                        0,
                        0,
                        MenuSourceType.TOUCH,
                        false,
                        /* openedFromInterestFor= */ false,
                        /* additionalNavigationParams= */ null);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        int[] expected2 = {
            R.id.contextmenu_open_in_new_tab,
            R.id.contextmenu_open_in_new_tab_in_group,
            R.id.contextmenu_open_in_incognito_tab,
            R.id.contextmenu_open_in_ephemeral_tab,
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_read_later,
            R.id.contextmenu_share_link
        };
        expected2 =
                addItemIf(
                        VERSION.SDK_INT >= VERSION_CODES.S && !DeviceInfo.isAutomotive(),
                        expected2,
                        R.id.contextmenu_open_in_new_window,
                        3);
        checkMenuOptions(Arrays.asList(R.id.contextmenu_save_link_as), expected2);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.CUSTOM_TAB, params);
        int[] expected3 = {
            R.id.contextmenu_open_in_browser_id,
            R.id.contextmenu_open_in_ephemeral_tab,
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_read_later,
            R.id.contextmenu_share_link
        };
        checkMenuOptions(Arrays.asList(R.id.contextmenu_save_link_as), expected3);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.WEB_APP, params);
        int[] expected4 = {
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_read_later,
            R.id.contextmenu_share_link,
            R.id.contextmenu_open_in_chrome
        };
        checkMenuOptions(Arrays.asList(R.id.contextmenu_save_link_as), expected4);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NETWORK_BOUND_TAB, params);
        int[] expected5 = {
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_read_later,
            R.id.contextmenu_share_link
        };
        checkMenuOptions(Arrays.asList(R.id.contextmenu_save_link_as), expected5);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.THIN_WEB_VIEW, params);
        int[] expected6 = {
            R.id.contextmenu_open_in_ephemeral_tab,
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_share_link
        };
        checkMenuOptions(expected6);
    }

    @Test
    @SmallTest
    @UiThreadTest
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testHttpLinkWithPreviewTabEnabled() {
        ContextMenuParams params =
                new ContextMenuParams(
                        null,
                        mMenuModelBridge,
                        ContextMenuDataMediaType.NONE,
                        ContextMenuDataMediaFlags.MEDIA_NONE,
                        new GURL(PAGE_URL),
                        new GURL(LINK_URL),
                        LINK_TEXT,
                        GURL.emptyGURL(),
                        GURL.emptyGURL(),
                        "",
                        null,
                        false,
                        0,
                        0,
                        MenuSourceType.TOUCH,
                        false,
                        /* openedFromInterestFor= */ false,
                        /* additionalNavigationParams= */ null);

        setAllMandatoryFlowsComplete();

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        int[] expected1 = {
            R.id.contextmenu_open_in_new_tab,
            R.id.contextmenu_open_in_new_tab_in_group,
            R.id.contextmenu_open_in_incognito_tab,
            R.id.contextmenu_open_in_ephemeral_tab,
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_read_later,
            R.id.contextmenu_share_link
        };
        expected1 =
                addItemIf(
                        VERSION.SDK_INT >= VERSION_CODES.S && !DeviceInfo.isAutomotive(),
                        expected1,
                        R.id.contextmenu_open_in_new_window,
                        3);
        checkMenuOptions(expected1);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.CUSTOM_TAB, params);
        int[] expected2 = {
            R.id.contextmenu_open_in_browser_id,
            R.id.contextmenu_open_in_ephemeral_tab,
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_read_later,
            R.id.contextmenu_share_link
        };
        checkMenuOptions(expected2);

        // Webapp doesn't show preview tab.
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.WEB_APP, params);
        int[] expected3 = {
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_read_later,
            R.id.contextmenu_share_link,
            R.id.contextmenu_open_in_chrome
        };
        checkMenuOptions(expected3);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NETWORK_BOUND_TAB, params);
        int[] expected4 = {
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_read_later,
            R.id.contextmenu_share_link
        };
        checkMenuOptions(expected4);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.THIN_WEB_VIEW, params);
        int[] expected5 = {
            R.id.contextmenu_open_in_ephemeral_tab,
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_share_link
        };
        checkMenuOptions(expected5);
    }

    @Test
    @SmallTest
    @UiThreadTest
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testDataUrlDisablesPreviewTab() {
        ContextMenuParams params =
                new ContextMenuParams(
                        null,
                        mMenuModelBridge,
                        ContextMenuDataMediaType.NONE,
                        ContextMenuDataMediaFlags.MEDIA_NONE,
                        new GURL(PAGE_URL),
                        new GURL(DATA_URL),
                        LINK_TEXT,
                        GURL.emptyGURL(),
                        GURL.emptyGURL(),
                        "",
                        null,
                        false,
                        0,
                        0,
                        MenuSourceType.TOUCH,
                        false,
                        /* openedFromInterestFor= */ false,
                        /* additionalNavigationParams= */ null);

        setAllMandatoryFlowsComplete();

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        int[] expected1 = {
            R.id.contextmenu_open_in_new_tab,
            R.id.contextmenu_open_in_new_tab_in_group,
            R.id.contextmenu_open_in_incognito_tab,
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_share_link
        };
        expected1 =
                addItemIf(
                        VERSION.SDK_INT >= VERSION_CODES.S && !DeviceInfo.isAutomotive(),
                        expected1,
                        R.id.contextmenu_open_in_new_window,
                        3);
        checkMenuOptions(expected1);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.CUSTOM_TAB, params);
        int[] expected2 = {
            R.id.contextmenu_open_in_browser_id,
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_share_link
        };
        checkMenuOptions(expected2);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.WEB_APP, params);
        int[] expected3 = {
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_share_link,
            R.id.contextmenu_open_in_chrome
        };
        checkMenuOptions(expected3);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NETWORK_BOUND_TAB, params);
        int[] expected4 = {
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_share_link
        };
        checkMenuOptions(expected4);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.THIN_WEB_VIEW, params);
        int[] expected5 = {
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_share_link
        };
        checkMenuOptions(expected5);
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testDataSrcUrlDisablesImagePreviewTab() {
        ContextMenuParams params =
                new ContextMenuParams(
                        null,
                        mMenuModelBridge,
                        ContextMenuDataMediaType.IMAGE,
                        ContextMenuDataMediaFlags.MEDIA_NONE,
                        new GURL(PAGE_URL),
                        GURL.emptyGURL(),
                        "",
                        GURL.emptyGURL(),
                        new GURL(DATA_URL),
                        IMAGE_TITLE_TEXT,
                        null,
                        true,
                        0,
                        0,
                        MenuSourceType.TOUCH,
                        false,
                        /* openedFromInterestFor= */ false,
                        /* additionalNavigationParams= */ null);

        setAllMandatoryFlowsComplete();

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        int[] expected1 = {
            R.id.contextmenu_open_image_in_new_tab,
            R.id.contextmenu_copy_image,
            R.id.contextmenu_save_image,
            R.id.contextmenu_share_image
        };
        checkMenuOptions(expected1);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.CUSTOM_TAB, params);
        int[] expected2 = {
            R.id.contextmenu_open_in_browser_id,
            R.id.contextmenu_open_image,
            R.id.contextmenu_copy_image,
            R.id.contextmenu_save_image,
            R.id.contextmenu_share_image
        };
        checkMenuOptions(expected2);
    }

    @Test
    @SmallTest
    @UiThreadTest
    @UseMethodParameter(ContextMenuPopulatorTestParams.class)
    public void testMailLink(boolean isForcedSigninShowing) {
        setMandatoryFlowCompleted(isForcedSigninShowing, /* isCompleted= */ false);
        GURL mailto = new GURL("mailto:fake@email.com");
        ContextMenuParams params =
                new ContextMenuParams(
                        null,
                        mMenuModelBridge,
                        ContextMenuDataMediaType.NONE,
                        ContextMenuDataMediaFlags.MEDIA_NONE,
                        new GURL(PAGE_URL),
                        mailto,
                        "MAIL!",
                        GURL.emptyGURL(),
                        new GURL(PAGE_URL),
                        "",
                        null,
                        false,
                        0,
                        0,
                        MenuSourceType.TOUCH,
                        false,
                        /* openedFromInterestFor= */ false,
                        /* additionalNavigationParams= */ null);

        int[] expected = {R.id.contextmenu_copy};

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        checkMenuOptions(expected);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.CUSTOM_TAB, params);
        checkMenuOptions(expected);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.WEB_APP, params);
        checkMenuOptions(expected);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NETWORK_BOUND_TAB, params);
        checkMenuOptions(expected);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.THIN_WEB_VIEW, params);
        checkMenuOptions(expected);

        setMandatoryFlowCompleted(isForcedSigninShowing, /* isCompleted= */ true);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        int[] expected2 = {
            R.id.contextmenu_share_link,
            R.id.contextmenu_send_message,
            R.id.contextmenu_add_to_contacts,
            R.id.contextmenu_copy
        };
        checkMenuOptions(expected2);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.CUSTOM_TAB, params);
        int[] expected3 = {
            R.id.contextmenu_share_link,
            R.id.contextmenu_send_message,
            R.id.contextmenu_add_to_contacts,
            R.id.contextmenu_copy
        };
        checkMenuOptions(expected3);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.WEB_APP, params);
        int[] expected4 = {
            R.id.contextmenu_share_link,
            R.id.contextmenu_send_message,
            R.id.contextmenu_add_to_contacts,
            R.id.contextmenu_copy
        };
        checkMenuOptions(expected4);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NETWORK_BOUND_TAB, params);
        int[] expected5 = {
            R.id.contextmenu_share_link,
            R.id.contextmenu_send_message,
            R.id.contextmenu_add_to_contacts,
            R.id.contextmenu_copy
        };
        checkMenuOptions(expected5);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.THIN_WEB_VIEW, params);
        int[] expected6 = {
            R.id.contextmenu_share_link,
            R.id.contextmenu_send_message,
            R.id.contextmenu_add_to_contacts,
            R.id.contextmenu_copy
        };
        checkMenuOptions(expected6);
    }

    @Test
    @SmallTest
    @UiThreadTest
    @UseMethodParameter(ContextMenuPopulatorTestParams.class)
    public void testTelLink(boolean isForcedSigninShowing) {
        setMandatoryFlowCompleted(isForcedSigninShowing, /* isCompleted= */ false);
        GURL tel = new GURL("tel:0048221234567");
        ContextMenuParams params =
                new ContextMenuParams(
                        null,
                        mMenuModelBridge,
                        ContextMenuDataMediaType.NONE,
                        ContextMenuDataMediaFlags.MEDIA_NONE,
                        new GURL(PAGE_URL),
                        tel,
                        "PHONE!",
                        GURL.emptyGURL(),
                        new GURL(PAGE_URL),
                        "",
                        null,
                        false,
                        0,
                        0,
                        MenuSourceType.TOUCH,
                        false,
                        /* openedFromInterestFor= */ false,
                        /* additionalNavigationParams= */ null);

        int[] expected = {R.id.contextmenu_copy};

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        checkMenuOptions(expected);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.CUSTOM_TAB, params);
        checkMenuOptions(expected);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.WEB_APP, params);
        checkMenuOptions(expected);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NETWORK_BOUND_TAB, params);
        checkMenuOptions(expected);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.THIN_WEB_VIEW, params);
        checkMenuOptions(expected);

        setMandatoryFlowCompleted(isForcedSigninShowing, /* isCompleted= */ true);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        int[] expected2 = {
            R.id.contextmenu_share_link,
            R.id.contextmenu_call,
            R.id.contextmenu_send_message,
            R.id.contextmenu_add_to_contacts,
            R.id.contextmenu_copy
        };
        checkMenuOptions(expected2);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.CUSTOM_TAB, params);
        int[] expected3 = {
            R.id.contextmenu_share_link,
            R.id.contextmenu_call,
            R.id.contextmenu_send_message,
            R.id.contextmenu_add_to_contacts,
            R.id.contextmenu_copy
        };
        checkMenuOptions(expected3);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.WEB_APP, params);
        int[] expected4 = {
            R.id.contextmenu_share_link,
            R.id.contextmenu_call,
            R.id.contextmenu_send_message,
            R.id.contextmenu_add_to_contacts,
            R.id.contextmenu_copy
        };
        checkMenuOptions(expected4);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NETWORK_BOUND_TAB, params);
        int[] expected5 = {
            R.id.contextmenu_share_link,
            R.id.contextmenu_call,
            R.id.contextmenu_send_message,
            R.id.contextmenu_add_to_contacts,
            R.id.contextmenu_copy
        };
        checkMenuOptions(expected5);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.THIN_WEB_VIEW, params);
        int[] expected6 = {
            R.id.contextmenu_share_link,
            R.id.contextmenu_call,
            R.id.contextmenu_send_message,
            R.id.contextmenu_add_to_contacts,
            R.id.contextmenu_copy
        };
        checkMenuOptions(expected6);
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures(ChromeFeatureList.CONTEXT_MENU_COPY_VIDEO_FRAME_ANDROID)
    @DisableFeatures({
        ChromeFeatureList.CONTEXT_MENU_PICTURE_IN_PICTURE_ANDROID,
        ChromeFeatureList.CONTEXT_MENU_DOWNLOAD_VIDEO_FRAME_ANDROID
    })
    public void testVideoCopyFrame() {
        setAllMandatoryFlowsComplete();
        ContextMenuParams params =
                createVideoParams(ContextMenuDataMediaFlags.MEDIA_HAS_READABLE_VIDEO_FRAME);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        // Mock this method because it goes into native code to record a histogram.
        doNothing().when(mPopulator).recordContextMenuSelection(anyInt());
        List<ModelList> menuState = mPopulator.buildContextMenu();
        ListItem copyFrameItem =
                findItemWithTitle(
                        menuState,
                        ContextUtils.getApplicationContext()
                                .getString(R.string.contextmenu_copy_video_frame));
        assertNotNull("Should have 'Copy video frame' menu item.", copyFrameItem);

        assertTrue(
                "Clicking on copy video frame should be handled.",
                mPopulator.onItemSelected(R.id.contextmenu_copy_video_frame));
        verify(mNativeDelegate).copyVideoFrame();
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures(ChromeFeatureList.CONTEXT_MENU_COPY_VIDEO_FRAME_ANDROID)
    @DisableFeatures({
        ChromeFeatureList.CONTEXT_MENU_PICTURE_IN_PICTURE_ANDROID,
        ChromeFeatureList.CONTEXT_MENU_DOWNLOAD_VIDEO_FRAME_ANDROID
    })
    public void testVideoCopyFrame_notAllowedByPolicy() {
        doAnswer(
                        (invocation) -> {
                            Callback<Boolean> callback = invocation.getArgument(2);
                            callback.onResult(false);
                            return null;
                        })
                .when(mDataProtectionBridgeMock)
                .verifyGenericCopyImageActionIsAllowedByPolicy(anyString(), any(), any());

        setAllMandatoryFlowsComplete();
        ContextMenuParams params =
                createVideoParams(ContextMenuDataMediaFlags.MEDIA_HAS_READABLE_VIDEO_FRAME);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        // Mock this method because it goes into native code to record a histogram.
        doNothing().when(mPopulator).recordContextMenuSelection(anyInt());

        assertTrue(
                "Clicking on copy video frame should be handled.",
                mPopulator.onItemSelected(R.id.contextmenu_copy_video_frame));
        verify(mNativeDelegate, never()).copyVideoFrame();
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testCopyImage() {
        setAllMandatoryFlowsComplete();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, getImageParams());
        // Mock this method because it goes into native code to record a histogram.
        doNothing().when(mPopulator).recordContextMenuSelection(anyInt());

        assertTrue(
                "Clicking on copy image should be handled.",
                mPopulator.onItemSelected(R.id.contextmenu_copy_image));
        verify(mNativeDelegate)
                .retrieveImageForShare(
                        eq(ContextMenuImageFormat.ORIGINAL), mImageSavedCallbackCaptor.capture());
        mImageSavedCallbackCaptor.getValue().onResult(RETRIEVED_IMAGE_URI);

        verify(mDataProtectionBridgeMock)
                .verifyCopyImageIsAllowedByPolicy(
                        eq(RETRIEVED_IMAGE_URI.getPath()),
                        eq(mRenderFrameHost),
                        mPolicyCallbackCaptor.capture());
        mPolicyCallbackCaptor.getValue().onResult(true);
        verify(mItemDelegate).onSaveImageToClipboard(RETRIEVED_IMAGE_URI);
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testCopyImage_tabClosedWhileImageSaves() {
        setAllMandatoryFlowsComplete();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, getImageParams());
        // Mock this method because it goes into native code to record a histogram.
        doNothing().when(mPopulator).recordContextMenuSelection(anyInt());

        assertTrue(
                "Clicking on copy image should be handled.",
                mPopulator.onItemSelected(R.id.contextmenu_copy_image));
        verify(mNativeDelegate)
                .retrieveImageForShare(
                        eq(ContextMenuImageFormat.ORIGINAL), mImageSavedCallbackCaptor.capture());
        // Closing the tab destroys its WebContents before the image finishes saving.
        when(mItemDelegate.getWebContents()).thenReturn(null);
        mImageSavedCallbackCaptor.getValue().onResult(RETRIEVED_IMAGE_URI);

        verify(mDataProtectionBridgeMock, never())
                .verifyCopyImageIsAllowedByPolicy(anyString(), any(), any());
        verify(mItemDelegate, never()).onSaveImageToClipboard(any());
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testCopyImage_webContentsDestroyedWhileImageSaves() {
        setAllMandatoryFlowsComplete();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, getImageParams());
        // Mock this method because it goes into native code to record a histogram.
        doNothing().when(mPopulator).recordContextMenuSelection(anyInt());

        assertTrue(
                "Clicking on copy image should be handled.",
                mPopulator.onItemSelected(R.id.contextmenu_copy_image));
        verify(mNativeDelegate)
                .retrieveImageForShare(
                        eq(ContextMenuImageFormat.ORIGINAL), mImageSavedCallbackCaptor.capture());
        // Closing a Preview Tab destroys its WebContents, but its item delegate still returns it.
        when(mWebContents.isDestroyed()).thenReturn(true);
        mImageSavedCallbackCaptor.getValue().onResult(RETRIEVED_IMAGE_URI);

        verify(mDataProtectionBridgeMock, never())
                .verifyCopyImageIsAllowedByPolicy(anyString(), any(), any());
        verify(mItemDelegate, never()).onSaveImageToClipboard(any());
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures(ChromeFeatureList.CONTEXT_MENU_DOWNLOAD_VIDEO_FRAME_ANDROID)
    @DisableFeatures({
        ChromeFeatureList.CONTEXT_MENU_PICTURE_IN_PICTURE_ANDROID,
        ChromeFeatureList.CONTEXT_MENU_COPY_VIDEO_FRAME_ANDROID
    })
    public void testVideoDownloadVideoFrame() {
        setAllMandatoryFlowsComplete();
        ContextMenuParams params =
                createVideoParams(ContextMenuDataMediaFlags.MEDIA_HAS_READABLE_VIDEO_FRAME);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        // Mock this method because it goes into native code to record a histogram.
        doNothing().when(mPopulator).recordContextMenuSelection(anyInt());
        List<ModelList> menuState = mPopulator.buildContextMenu();

        ListItem downloadVideoFrameItem =
                findItemWithTitle(
                        menuState,
                        ContextUtils.getApplicationContext()
                                .getString(R.string.contextmenu_download_video_frame));
        assertNotNull("Should have 'Download video frame' menu item.", downloadVideoFrameItem);

        assertTrue(
                "Clicking on download video frame should be handled.",
                mPopulator.onItemSelected(R.id.contextmenu_download_video_frame));
        verify(mNativeDelegate).downloadVideoFrame();
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures({
        ChromeFeatureList.CONTEXT_MENU_DOWNLOAD_VIDEO_FRAME_ANDROID,
        ChromeFeatureList.CONTEXT_MENU_COPY_VIDEO_FRAME_ANDROID
    })
    @DisableFeatures(ChromeFeatureList.CONTEXT_MENU_PICTURE_IN_PICTURE_ANDROID)
    public void testVideoEncrypted() {
        FirstRunStatus.setFirstRunFlowComplete(true);
        ContextMenuParams params =
                createVideoParams(
                        ContextMenuDataMediaFlags.MEDIA_ENCRYPTED
                                | ContextMenuDataMediaFlags.MEDIA_HAS_READABLE_VIDEO_FRAME);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        List<ModelList> menuState = mPopulator.buildContextMenu();

        ListItem downloadVideoFrameItem =
                findItemWithTitle(
                        menuState,
                        ContextUtils.getApplicationContext()
                                .getString(R.string.contextmenu_download_video_frame));
        assertNull("Should NOT have 'Download video frame' menu item.", downloadVideoFrameItem);

        ListItem copyVideoFrameItem =
                findItemWithTitle(
                        menuState,
                        ContextUtils.getApplicationContext()
                                .getString(R.string.contextmenu_copy_video_frame));
        assertNull("Should NOT have 'Copy video frame' menu item.", copyVideoFrameItem);
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures({
        ChromeFeatureList.CONTEXT_MENU_DOWNLOAD_VIDEO_FRAME_ANDROID,
        ChromeFeatureList.CONTEXT_MENU_COPY_VIDEO_FRAME_ANDROID
    })
    @DisableFeatures(ChromeFeatureList.CONTEXT_MENU_PICTURE_IN_PICTURE_ANDROID)
    public void testVideoWithoutReadableFrame() {
        setAllMandatoryFlowsComplete();
        ContextMenuParams params = createVideoParams(ContextMenuDataMediaFlags.MEDIA_NONE);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        List<ModelList> menuState = mPopulator.buildContextMenu();

        ListItem downloadVideoFrameItem =
                findItemWithTitle(
                        menuState,
                        ContextUtils.getApplicationContext()
                                .getString(R.string.contextmenu_download_video_frame));
        assertNull("Should NOT have 'Download video frame' menu item.", downloadVideoFrameItem);

        ListItem copyVideoFrameItem =
                findItemWithTitle(
                        menuState,
                        ContextUtils.getApplicationContext()
                                .getString(R.string.contextmenu_copy_video_frame));
        assertNull("Should NOT have 'Copy video frame' menu item.", copyVideoFrameItem);
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures(ChromeFeatureList.CONTEXT_MENU_DOWNLOAD_VIDEO_FRAME_ANDROID)
    @DisableFeatures({
        ChromeFeatureList.CONTEXT_MENU_PICTURE_IN_PICTURE_ANDROID,
        ChromeFeatureList.CONTEXT_MENU_COPY_VIDEO_FRAME_ANDROID
    })
    public void testVideoDownloadVideoFrame_cannotSaveMedia() {
        setAllMandatoryFlowsComplete();
        // Set canSaveMedia to false (e.g., MediaSource video like YouTube).
        ContextMenuParams params =
                new ContextMenuParams(
                        null,
                        mMenuModelBridge,
                        ContextMenuDataMediaType.VIDEO,
                        ContextMenuDataMediaFlags.MEDIA_HAS_READABLE_VIDEO_FRAME,
                        new GURL(PAGE_URL),
                        new GURL(IMAGE_SRC_URL),
                        "VIDEO!",
                        GURL.emptyGURL(),
                        new GURL(IMAGE_SRC_URL),
                        "",
                        null,
                        false,
                        0,
                        0,
                        MenuSourceType.TOUCH,
                        false,
                        /* openedFromInterestFor= */ false,
                        /* additionalNavigationParams= */ null);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        List<ModelList> menuState = mPopulator.buildContextMenu();

        assertNull(
                "Should NOT have 'Save video' menu item when canSaveMedia is false.",
                findItemWithId(menuState, R.id.contextmenu_save_video));
        ListItem downloadVideoFrameItem =
                findItemWithTitle(
                        menuState,
                        ContextUtils.getApplicationContext()
                                .getString(R.string.contextmenu_download_video_frame));
        assertNotNull(
                "Should have 'Download video frame' menu item when frame is readable.",
                downloadVideoFrameItem);
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures(ChromeFeatureList.CONTEXT_MENU_DOWNLOAD_VIDEO_FRAME_ANDROID)
    @DisableFeatures({
        ChromeFeatureList.CONTEXT_MENU_PICTURE_IN_PICTURE_ANDROID,
        ChromeFeatureList.CONTEXT_MENU_COPY_VIDEO_FRAME_ANDROID,
        EmbedderSupportFeatures.ANDROID_CHROME_SCHEME_NAVIGATION_KILL_SWITCH_NAME
    })
    public void testVideoDownloadVideoFrame_notDownloadableScheme() {
        setAllMandatoryFlowsComplete();
        // Use a non-downloadable scheme like "chrome://".
        GURL internalUrl = new GURL("chrome://history");
        ContextMenuParams params =
                new ContextMenuParams(
                        null,
                        mMenuModelBridge,
                        ContextMenuDataMediaType.VIDEO,
                        ContextMenuDataMediaFlags.MEDIA_HAS_READABLE_VIDEO_FRAME,
                        new GURL(PAGE_URL),
                        internalUrl,
                        "VIDEO!",
                        GURL.emptyGURL(),
                        internalUrl,
                        "",
                        null,
                        true,
                        0,
                        0,
                        MenuSourceType.TOUCH,
                        false,
                        /* openedFromInterestFor= */ false,
                        /* additionalNavigationParams= */ null);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        List<ModelList> menuState = mPopulator.buildContextMenu();

        assertNull(
                "Should NOT have 'Save video' menu item for chrome: URL.",
                findItemWithId(menuState, R.id.contextmenu_save_video));
        ListItem downloadVideoFrameItem =
                findItemWithTitle(
                        menuState,
                        ContextUtils.getApplicationContext()
                                .getString(R.string.contextmenu_download_video_frame));
        assertNotNull(
                "Should have 'Download video frame' menu item when frame is readable.",
                downloadVideoFrameItem);
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures(ChromeFeatureList.CONTEXT_MENU_DOWNLOAD_VIDEO_FRAME_ANDROID)
    @DisableFeatures({
        ChromeFeatureList.CONTEXT_MENU_PICTURE_IN_PICTURE_ANDROID,
        ChromeFeatureList.CONTEXT_MENU_COPY_VIDEO_FRAME_ANDROID
    })
    public void testVideoDownloadVideoFrame_restrictedByPolicy() {
        setAllMandatoryFlowsComplete();
        DownloadUtils.setIsDownloadRestrictedByPolicyForTesting(TriState.TRUE);
        ContextMenuParams params =
                createVideoParams(ContextMenuDataMediaFlags.MEDIA_HAS_READABLE_VIDEO_FRAME);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        doNothing().when(mPopulator).recordContextMenuSelection(anyInt());
        doNothing().when(mPopulator).showDownloadRestrictedToast();

        List<ModelList> menuState = mPopulator.buildContextMenu();

        ListItem downloadVideoFrameItem =
                findItemWithTitle(
                        menuState,
                        ContextUtils.getApplicationContext()
                                .getString(R.string.contextmenu_download_video_frame));
        assertNotNull("Should have 'Download video frame' menu item.", downloadVideoFrameItem);
        assertFalse(
                "Menu item should be disabled by policy.",
                downloadVideoFrameItem.model.get(ENABLED));

        assertTrue(
                "Clicking on download video frame should be handled even if restricted.",
                mPopulator.onItemSelected(R.id.contextmenu_download_video_frame));
        verify(mPopulator).showDownloadRestrictedToast();
        verify(mNativeDelegate, never()).downloadVideoFrame();
    }

    @Test
    @SmallTest
    @UiThreadTest
    @DisableFeatures({
        ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW,
        ChromeFeatureList.CONTEXT_MENU_PICTURE_IN_PICTURE_ANDROID,
        ChromeFeatureList.CONTEXT_MENU_DOWNLOAD_VIDEO_FRAME_ANDROID
    })
    @EnableFeatures({ChromeFeatureList.CONTEXT_MENU_COPY_VIDEO_FRAME_ANDROID})
    @UseMethodParameter(ContextMenuPopulatorTestParams.class)
    public void testVideoLink(boolean isForcedSigninShowing) {
        setMandatoryFlowCompleted(isForcedSigninShowing, /* isCompleted= */ false);
        GURL sourceUrl = new GURL("http://www.blah.com/");
        GURL url = new GURL(sourceUrl.getSpec() + "I_love_mouse_video.avi");
        ContextMenuParams params =
                new ContextMenuParams(
                        null,
                        mMenuModelBridge,
                        ContextMenuDataMediaType.VIDEO,
                        ContextMenuDataMediaFlags.MEDIA_HAS_READABLE_VIDEO_FRAME,
                        new GURL(PAGE_URL),
                        url,
                        "VIDEO!",
                        GURL.emptyGURL(),
                        sourceUrl,
                        "",
                        null,
                        true,
                        0,
                        0,
                        MenuSourceType.TOUCH,
                        false,
                        /* openedFromInterestFor= */ false,
                        /* additionalNavigationParams= */ null);

        int[] expectedTab1 = {R.id.contextmenu_copy_link_address, R.id.contextmenu_copy_link_text};

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        checkMenuOptions(expectedTab1);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.CUSTOM_TAB, params);
        checkMenuOptions(expectedTab1);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.WEB_APP, params);
        checkMenuOptions(expectedTab1);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NETWORK_BOUND_TAB, params);
        checkMenuOptions(expectedTab1);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.THIN_WEB_VIEW, params);
        checkMenuOptions(expectedTab1);

        setMandatoryFlowCompleted(isForcedSigninShowing, /* isCompleted= */ true);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        int[] expected2Tab1 = {
            R.id.contextmenu_open_in_new_tab,
            R.id.contextmenu_open_in_new_tab_in_group,
            R.id.contextmenu_open_in_incognito_tab,
            R.id.contextmenu_open_in_ephemeral_tab,
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_read_later,
            R.id.contextmenu_share_link
        };
        expected2Tab1 =
                addItemIf(
                        VERSION.SDK_INT >= VERSION_CODES.S && !DeviceInfo.isAutomotive(),
                        expected2Tab1,
                        R.id.contextmenu_open_in_new_window,
                        3);
        int[] expected2Tab2 = {R.id.contextmenu_save_video, R.id.contextmenu_copy_video_frame};
        checkMenuOptions(expected2Tab1, expected2Tab2);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.CUSTOM_TAB, params);
        int[] expected3Tab1 = {
            R.id.contextmenu_open_in_browser_id,
            R.id.contextmenu_open_in_ephemeral_tab,
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_read_later,
            R.id.contextmenu_share_link
        };
        checkMenuOptions(expected3Tab1, expected2Tab2);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.WEB_APP, params);
        int[] expected4Tab1 = {
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_read_later,
            R.id.contextmenu_share_link
        };
        int[] expected4Tab2 = {
            R.id.contextmenu_save_video,
            R.id.contextmenu_copy_video_frame,
            R.id.contextmenu_open_in_chrome
        };
        checkMenuOptions(expected4Tab1, expected4Tab2);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NETWORK_BOUND_TAB, params);
        int[] expected5Tab1 = {
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_read_later,
            R.id.contextmenu_share_link
        };
        checkMenuOptions(expected5Tab1, expected2Tab2);

        initializePopulator(
                ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params, true, false, true);
        int[] expected6Tab1 = {
            R.id.contextmenu_open_in_new_tab,
            R.id.contextmenu_open_in_new_tab_in_group,
            R.id.contextmenu_open_in_incognito_tab,
            R.id.contextmenu_open_in_ephemeral_tab,
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_read_later,
            R.id.contextmenu_share_link
        };
        expected6Tab1 =
                addItemIf(
                        VERSION.SDK_INT >= VERSION_CODES.S && !DeviceInfo.isAutomotive(),
                        expected6Tab1,
                        R.id.contextmenu_open_in_new_window,
                        3);
        int[] expected6Tab2 = {R.id.contextmenu_save_video, R.id.contextmenu_copy_video_frame};
        int[] expected6Tab3 = {R.id.contextmenu_inspect_element};
        checkMenuOptions(expected6Tab1, expected6Tab2, expected6Tab3);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.THIN_WEB_VIEW, params);
        int[] expected7Tab1 = {
            R.id.contextmenu_open_in_ephemeral_tab,
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_share_link
        };
        int[] expected7Tab2 = {R.id.contextmenu_copy_video_frame};
        checkMenuOptions(expected7Tab1, expected7Tab2);
    }

    @Test
    @SmallTest
    @UiThreadTest
    @DisableFeatures({
        ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW,
        ChromeFeatureList.CONTEXT_MENU_PICTURE_IN_PICTURE_ANDROID,
    })
    @EnableFeatures({
        ChromeFeatureList.CONTEXT_MENU_COPY_VIDEO_FRAME_ANDROID,
        ChromeFeatureList.CONTEXT_MENU_DOWNLOAD_VIDEO_FRAME_ANDROID
    })
    public void testVideoLinkWithDownloadBlockedByPolicy() {
        setAllMandatoryFlowsComplete();
        DownloadUtils.setIsDownloadRestrictedByPolicyForTesting(TriState.TRUE);
        GURL sourceUrl = new GURL("http://www.blah.com/");
        GURL url = new GURL(sourceUrl.getSpec() + "I_love_mouse_video.avi");
        ContextMenuParams params =
                new ContextMenuParams(
                        null,
                        mMenuModelBridge,
                        ContextMenuDataMediaType.VIDEO,
                        ContextMenuDataMediaFlags.MEDIA_HAS_READABLE_VIDEO_FRAME,
                        new GURL(PAGE_URL),
                        url,
                        "VIDEO!",
                        GURL.emptyGURL(),
                        sourceUrl,
                        "",
                        null,
                        true,
                        0,
                        0,
                        MenuSourceType.TOUCH,
                        false,
                        /* openedFromInterestFor= */ false,
                        /* additionalNavigationParams= */ null);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        int[] expected2Tab1 = {
            R.id.contextmenu_open_in_new_tab,
            R.id.contextmenu_open_in_new_tab_in_group,
            R.id.contextmenu_open_in_incognito_tab,
            R.id.contextmenu_open_in_ephemeral_tab,
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_read_later,
            R.id.contextmenu_share_link
        };
        expected2Tab1 =
                addItemIf(
                        VERSION.SDK_INT >= VERSION_CODES.S && !DeviceInfo.isAutomotive(),
                        expected2Tab1,
                        R.id.contextmenu_open_in_new_window,
                        3);
        int[] expected2Tab2 = {
            R.id.contextmenu_save_video,
            R.id.contextmenu_copy_video_frame,
            R.id.contextmenu_download_video_frame
        };
        checkMenuOptions(
                Arrays.asList(
                        R.id.contextmenu_save_link_as,
                        R.id.contextmenu_save_video,
                        R.id.contextmenu_download_video_frame),
                expected2Tab1,
                expected2Tab2);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.CUSTOM_TAB, params);
        int[] expected3Tab1 = {
            R.id.contextmenu_open_in_browser_id,
            R.id.contextmenu_open_in_ephemeral_tab,
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_read_later,
            R.id.contextmenu_share_link
        };
        checkMenuOptions(
                Arrays.asList(
                        R.id.contextmenu_save_link_as,
                        R.id.contextmenu_save_video,
                        R.id.contextmenu_download_video_frame),
                expected3Tab1,
                expected2Tab2);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.WEB_APP, params);
        int[] expected4Tab1 = {
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_read_later,
            R.id.contextmenu_share_link
        };
        int[] expected4Tab2 = {
            R.id.contextmenu_save_video,
            R.id.contextmenu_copy_video_frame,
            R.id.contextmenu_download_video_frame,
            R.id.contextmenu_open_in_chrome
        };
        checkMenuOptions(
                Arrays.asList(
                        R.id.contextmenu_save_link_as,
                        R.id.contextmenu_save_video,
                        R.id.contextmenu_download_video_frame),
                expected4Tab1,
                expected4Tab2);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NETWORK_BOUND_TAB, params);
        int[] expected5Tab1 = {
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_read_later,
            R.id.contextmenu_share_link
        };
        checkMenuOptions(
                Arrays.asList(
                        R.id.contextmenu_save_link_as,
                        R.id.contextmenu_save_video,
                        R.id.contextmenu_download_video_frame),
                expected5Tab1,
                expected2Tab2);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.THIN_WEB_VIEW, params);
        int[] expected7Tab1 = {
            R.id.contextmenu_open_in_ephemeral_tab,
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_share_link
        };
        int[] expected7Tab2 = {R.id.contextmenu_copy_video_frame};
        checkMenuOptions(expected7Tab1, expected7Tab2);
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures(ChromeFeatureList.CONTEXT_MENU_PICTURE_IN_PICTURE_ANDROID)
    @DisableFeatures({
        ChromeFeatureList.CONTEXT_MENU_COPY_VIDEO_FRAME_ANDROID,
        ChromeFeatureList.CONTEXT_MENU_DOWNLOAD_VIDEO_FRAME_ANDROID
    })
    public void testVideoPictureInPicture_Enter() {
        setAllMandatoryFlowsComplete();
        final String enterPip =
                ContextUtils.getApplicationContext()
                        .getString(R.string.contextmenu_picture_in_picture);
        final String exitPip =
                ContextUtils.getApplicationContext()
                        .getString(R.string.contextmenu_exit_picture_in_picture);

        ContextMenuParams canPipParams =
                createVideoParams(ContextMenuDataMediaFlags.MEDIA_CAN_PICTURE_IN_PICTURE);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, canPipParams);
        // Mock this method because it goes into native code to record a histogram.
        doNothing().when(mPopulator).recordContextMenuSelection(anyInt());
        List<ModelList> menuState = mPopulator.buildContextMenu();
        ListItem pipItem = findItemWithTitle(menuState, enterPip);
        assertNotNull("Should have 'Picture in Picture' menu item.", pipItem);
        assertNull(
                "Should not have 'Exit Picture in Picture' menu item.",
                findItemWithTitle(menuState, exitPip));

        assertTrue(
                "Clicking on enter pip should be handled.",
                mPopulator.onItemSelected(R.id.contextmenu_picture_in_picture));
        verify(mNativeDelegate).setPictureInPicture(true);
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures(ChromeFeatureList.CONTEXT_MENU_PICTURE_IN_PICTURE_ANDROID)
    @DisableFeatures({
        ChromeFeatureList.CONTEXT_MENU_COPY_VIDEO_FRAME_ANDROID,
        ChromeFeatureList.CONTEXT_MENU_DOWNLOAD_VIDEO_FRAME_ANDROID
    })
    public void testVideoPictureInPicture_Exit() {
        setAllMandatoryFlowsComplete();
        final String enterPip =
                ContextUtils.getApplicationContext()
                        .getString(R.string.contextmenu_picture_in_picture);
        final String exitPip =
                ContextUtils.getApplicationContext()
                        .getString(R.string.contextmenu_exit_picture_in_picture);

        ContextMenuParams inPipParams =
                createVideoParams(
                        ContextMenuDataMediaFlags.MEDIA_CAN_PICTURE_IN_PICTURE
                                | ContextMenuDataMediaFlags.MEDIA_PICTURE_IN_PICTURE);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, inPipParams);
        // Mock this method because it goes into native code to record a histogram.
        doNothing().when(mPopulator).recordContextMenuSelection(anyInt());
        List<ModelList> menuState = mPopulator.buildContextMenu();
        ListItem pipItem = findItemWithTitle(menuState, exitPip);
        assertNotNull("Should have 'Exit Picture in Picture' menu item.", pipItem);
        assertNull(
                "Should not have 'Picture in Picture' menu item.",
                findItemWithTitle(menuState, enterPip));

        assertTrue(
                "Clicking on exit pip should be handled.",
                mPopulator.onItemSelected(R.id.contextmenu_picture_in_picture));
        verify(mNativeDelegate).setPictureInPicture(false);
    }

    @Test
    @SmallTest
    @UiThreadTest
    @UseMethodParameter(ContextMenuPopulatorTestParams.class)
    public void testImageHiFi(boolean isForcedSigninShowing) {
        setMandatoryFlowCompleted(isForcedSigninShowing, /* isCompleted= */ false);
        ContextMenuParams params =
                new ContextMenuParams(
                        null,
                        mMenuModelBridge,
                        ContextMenuDataMediaType.IMAGE,
                        ContextMenuDataMediaFlags.MEDIA_NONE,
                        new GURL(PAGE_URL),
                        GURL.emptyGURL(),
                        "",
                        GURL.emptyGURL(),
                        new GURL(IMAGE_SRC_URL),
                        IMAGE_TITLE_TEXT,
                        null,
                        true,
                        0,
                        0,
                        MenuSourceType.TOUCH,
                        false,
                        /* openedFromInterestFor= */ false,
                        /* additionalNavigationParams= */ null);

        int[] expected = null;
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.CUSTOM_TAB, params);
        checkMenuOptions(expected);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.WEB_APP, params);
        checkMenuOptions(expected);

        setMandatoryFlowCompleted(isForcedSigninShowing, /* isCompleted= */ true);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        int[] expected2 = {
            R.id.contextmenu_open_image_in_new_tab,
            R.id.contextmenu_open_image_in_ephemeral_tab,
            R.id.contextmenu_copy_image,
            R.id.contextmenu_save_image,
            R.id.contextmenu_share_image
        };
        checkMenuOptions(expected2);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.CUSTOM_TAB, params);
        int[] expected3 = {
            R.id.contextmenu_open_in_browser_id,
            R.id.contextmenu_open_image,
            R.id.contextmenu_open_image_in_ephemeral_tab,
            R.id.contextmenu_copy_image,
            R.id.contextmenu_save_image,
            R.id.contextmenu_share_image
        };
        checkMenuOptions(expected3);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.WEB_APP, params);
        int[] expected4 = {
            R.id.contextmenu_copy_image,
            R.id.contextmenu_save_image,
            R.id.contextmenu_share_image,
            R.id.contextmenu_open_in_chrome
        };
        checkMenuOptions(expected4);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NETWORK_BOUND_TAB, params);
        int[] expected5 = {
            R.id.contextmenu_open_image,
            R.id.contextmenu_copy_image,
            R.id.contextmenu_save_image,
            R.id.contextmenu_share_image
        };
        checkMenuOptions(expected5);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.THIN_WEB_VIEW, params);
        int[] expected6 = {
            R.id.contextmenu_open_image_in_new_tab,
            R.id.contextmenu_open_image_in_ephemeral_tab,
            R.id.contextmenu_copy_image,
            R.id.contextmenu_save_image,
            R.id.contextmenu_share_image
        };
        checkMenuOptions(expected6);

        initializePopulator(
                ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params, true, false, true);
        int[] expected2Tab1 = {
            R.id.contextmenu_open_image_in_new_tab,
            R.id.contextmenu_open_image_in_ephemeral_tab,
            R.id.contextmenu_copy_image,
            R.id.contextmenu_save_image,
            R.id.contextmenu_share_image
        };
        int[] expected2Tab2 = {
            R.id.contextmenu_inspect_element,
        };
        checkMenuOptions(expected2Tab1, expected2Tab2);
    }

    @Test
    @SmallTest
    @UiThreadTest
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    @UseMethodParameter(ContextMenuPopulatorTestParams.class)
    public void testHttpLinkWithImageHiFi(boolean isForcedSigninShowing) {
        setMandatoryFlowCompleted(isForcedSigninShowing, /* isCompleted= */ false);
        ContextMenuParams params =
                new ContextMenuParams(
                        null,
                        mMenuModelBridge,
                        ContextMenuDataMediaType.IMAGE,
                        ContextMenuDataMediaFlags.MEDIA_NONE,
                        new GURL(PAGE_URL),
                        new GURL(LINK_URL),
                        LINK_TEXT,
                        GURL.emptyGURL(),
                        new GURL(IMAGE_SRC_URL),
                        IMAGE_TITLE_TEXT,
                        null,
                        true,
                        0,
                        0,
                        MenuSourceType.TOUCH,
                        false,
                        /* openedFromInterestFor= */ false,
                        /* additionalNavigationParams= */ null);

        int[] expected = {R.id.contextmenu_copy_link_address};

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        checkMenuOptions(expected);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.CUSTOM_TAB, params);
        checkMenuOptions(expected);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.WEB_APP, params);
        checkMenuOptions(expected);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NETWORK_BOUND_TAB, params);
        checkMenuOptions(expected);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.THIN_WEB_VIEW, params);
        checkMenuOptions(expected);

        setMandatoryFlowCompleted(isForcedSigninShowing, /* isCompleted= */ true);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        int[] expected2Tab1 = {
            R.id.contextmenu_open_in_new_tab,
            R.id.contextmenu_open_in_new_tab_in_group,
            R.id.contextmenu_open_in_incognito_tab,
            R.id.contextmenu_open_in_ephemeral_tab,
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_share_link
        };
        expected2Tab1 =
                addItemIf(
                        VERSION.SDK_INT >= VERSION_CODES.S && !DeviceInfo.isAutomotive(),
                        expected2Tab1,
                        R.id.contextmenu_open_in_new_window,
                        3);
        int[] expected2Tab2 = {
            R.id.contextmenu_open_image_in_new_tab,
            R.id.contextmenu_open_image_in_ephemeral_tab,
            R.id.contextmenu_copy_image,
            R.id.contextmenu_save_image,
            R.id.contextmenu_share_image
        };
        checkMenuOptions(expected2Tab1, expected2Tab2);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.CUSTOM_TAB, params);
        int[] expected3Tab1 = {
            R.id.contextmenu_open_in_browser_id,
            R.id.contextmenu_open_in_ephemeral_tab,
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_share_link
        };
        int[] expected3Tab2 = {
            R.id.contextmenu_open_image,
            R.id.contextmenu_open_image_in_ephemeral_tab,
            R.id.contextmenu_copy_image,
            R.id.contextmenu_save_image,
            R.id.contextmenu_share_image
        };
        checkMenuOptions(expected3Tab1, expected3Tab2);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.WEB_APP, params);
        int[] expected4Tab1 = {
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_share_link
        };
        int[] expected4Tab2 = {
            R.id.contextmenu_copy_image,
            R.id.contextmenu_save_image,
            R.id.contextmenu_share_image,
            R.id.contextmenu_open_in_chrome
        };
        checkMenuOptions(expected4Tab1, expected4Tab2);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NETWORK_BOUND_TAB, params);
        int[] expected5Tab1 = {
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_share_link
        };
        int[] expected5Tab2 = {
            R.id.contextmenu_open_image,
            R.id.contextmenu_copy_image,
            R.id.contextmenu_save_image,
            R.id.contextmenu_share_image
        };
        checkMenuOptions(expected5Tab1, expected5Tab2);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.THIN_WEB_VIEW, params);
        int[] expected6Tab1 = {
            R.id.contextmenu_open_in_ephemeral_tab,
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_share_link
        };
        int[] expected6Tab2 = {
            R.id.contextmenu_open_image_in_new_tab,
            R.id.contextmenu_open_image_in_ephemeral_tab,
            R.id.contextmenu_copy_image,
            R.id.contextmenu_save_image,
            R.id.contextmenu_share_image
        };
        checkMenuOptions(expected6Tab1, expected6Tab2);
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testImageWithDownloadBlockedByPolicy() {
        setAllMandatoryFlowsComplete();
        DownloadUtils.setIsDownloadRestrictedByPolicyForTesting(TriState.TRUE);
        ContextMenuParams params =
                new ContextMenuParams(
                        null,
                        mMenuModelBridge,
                        ContextMenuDataMediaType.IMAGE,
                        ContextMenuDataMediaFlags.MEDIA_NONE,
                        new GURL(PAGE_URL),
                        GURL.emptyGURL(),
                        "",
                        GURL.emptyGURL(),
                        new GURL(IMAGE_SRC_URL),
                        IMAGE_TITLE_TEXT,
                        null,
                        true,
                        0,
                        0,
                        MenuSourceType.TOUCH,
                        false,
                        /* openedFromInterestFor= */ false,
                        /* additionalNavigationParams= */ null);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        int[] expected2 = {
            R.id.contextmenu_open_image_in_new_tab,
            R.id.contextmenu_open_image_in_ephemeral_tab,
            R.id.contextmenu_copy_image,
            R.id.contextmenu_save_image,
            R.id.contextmenu_share_image
        };
        checkMenuOptions(Arrays.asList(R.id.contextmenu_save_image), expected2);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.CUSTOM_TAB, params);
        int[] expected3 = {
            R.id.contextmenu_open_in_browser_id,
            R.id.contextmenu_open_image,
            R.id.contextmenu_open_image_in_ephemeral_tab,
            R.id.contextmenu_copy_image,
            R.id.contextmenu_save_image,
            R.id.contextmenu_share_image
        };
        checkMenuOptions(Arrays.asList(R.id.contextmenu_save_image), expected3);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.WEB_APP, params);
        int[] expected4 = {
            R.id.contextmenu_copy_image,
            R.id.contextmenu_save_image,
            R.id.contextmenu_share_image,
            R.id.contextmenu_open_in_chrome
        };
        checkMenuOptions(Arrays.asList(R.id.contextmenu_save_image), expected4);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NETWORK_BOUND_TAB, params);
        int[] expected5 = {
            R.id.contextmenu_open_image,
            R.id.contextmenu_copy_image,
            R.id.contextmenu_save_image,
            R.id.contextmenu_share_image
        };
        checkMenuOptions(Arrays.asList(R.id.contextmenu_save_image), expected5);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.THIN_WEB_VIEW, params);
        int[] expected6 = {
            R.id.contextmenu_open_image_in_new_tab,
            R.id.contextmenu_open_image_in_ephemeral_tab,
            R.id.contextmenu_copy_image,
            R.id.contextmenu_save_image,
            R.id.contextmenu_share_image
        };
        checkMenuOptions(Arrays.asList(R.id.contextmenu_save_image), expected6);
    }

    @Test
    @SmallTest
    @UiThreadTest
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testReadLater() {
        setAllMandatoryFlowsComplete();

        ContextMenuParams params =
                new ContextMenuParams(
                        null,
                        mMenuModelBridge,
                        ContextMenuDataMediaType.NONE,
                        ContextMenuDataMediaFlags.MEDIA_NONE,
                        new GURL(PAGE_URL),
                        new GURL(LINK_URL),
                        LINK_TEXT,
                        GURL.emptyGURL(),
                        GURL.emptyGURL(),
                        "",
                        null,
                        false,
                        0,
                        0,
                        MenuSourceType.TOUCH,
                        false,
                        /* openedFromInterestFor= */ false,
                        /* additionalNavigationParams= */ null);

        // HTTP scheme should include read later context menu item.
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        int[] expected = {
            R.id.contextmenu_open_in_new_tab,
            R.id.contextmenu_open_in_new_tab_in_group,
            R.id.contextmenu_open_in_incognito_tab,
            R.id.contextmenu_open_in_ephemeral_tab,
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_read_later,
            R.id.contextmenu_share_link
        };
        expected =
                addItemIf(
                        VERSION.SDK_INT >= VERSION_CODES.S && !DeviceInfo.isAutomotive(),
                        expected,
                        R.id.contextmenu_open_in_new_window,
                        3);
        checkMenuOptions(expected);

        // Custom tab should include read later.
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.CUSTOM_TAB, params);
        int[] expected2 = {
            R.id.contextmenu_open_in_browser_id,
            R.id.contextmenu_open_in_ephemeral_tab,
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_read_later,
            R.id.contextmenu_share_link
        };
        checkMenuOptions(expected2);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.WEB_APP, params);
        int[] expected3 = {
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_read_later,
            R.id.contextmenu_share_link,
            R.id.contextmenu_open_in_chrome
        };
        checkMenuOptions(expected3);

        // Network bound tab should include read later.
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NETWORK_BOUND_TAB, params);
        int[] expected4 = {
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_read_later,
            R.id.contextmenu_share_link
        };
        checkMenuOptions(expected4);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.THIN_WEB_VIEW, params);
        int[] expected6 = {
            R.id.contextmenu_open_in_ephemeral_tab,
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_share_link
        };
        checkMenuOptions(expected6);

        // Non-http scheme should not include read later context menu item.
        params =
                new ContextMenuParams(
                        null,
                        mMenuModelBridge,
                        ContextMenuDataMediaType.NONE,
                        ContextMenuDataMediaFlags.MEDIA_NONE,
                        new GURL(PAGE_URL),
                        new GURL("about://blank"), // have an accepted scheme but not HTTP
                        LINK_TEXT,
                        GURL.emptyGURL(),
                        GURL.emptyGURL(),
                        "",
                        null,
                        false,
                        0,
                        0,
                        MenuSourceType.TOUCH,
                        false,
                        /* openedFromInterestFor= */ false,
                        /* additionalNavigationParams= */ null);
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        int[] expected5 = {
            R.id.contextmenu_open_in_new_tab,
            R.id.contextmenu_open_in_new_tab_in_group,
            R.id.contextmenu_open_in_incognito_tab,
            R.id.contextmenu_open_in_ephemeral_tab,
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_share_link
        };
        expected5 =
                addItemIf(
                        VERSION.SDK_INT >= VERSION_CODES.S && !DeviceInfo.isAutomotive(),
                        expected5,
                        R.id.contextmenu_open_in_new_window,
                        3);
        checkMenuOptions(expected5);
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testIncognito() {
        setAllMandatoryFlowsComplete();

        ContextMenuParams params =
                new ContextMenuParams(
                        null,
                        mMenuModelBridge,
                        ContextMenuDataMediaType.NONE,
                        ContextMenuDataMediaFlags.MEDIA_NONE,
                        new GURL(PAGE_URL),
                        new GURL(LINK_URL),
                        LINK_TEXT,
                        GURL.emptyGURL(),
                        GURL.emptyGURL(),
                        "",
                        null,
                        false,
                        0,
                        0,
                        MenuSourceType.TOUCH,
                        false,
                        /* openedFromInterestFor= */ false,
                        /* additionalNavigationParams= */ null);

        when(mItemDelegate.isIncognito()).thenReturn(true);
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        int[] expectedIncognito = {
            R.id.contextmenu_open_in_new_tab,
            R.id.contextmenu_open_in_new_tab_in_group,
            R.id.contextmenu_open_in_ephemeral_tab,
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_read_later,
            R.id.contextmenu_share_link
        };
        expectedIncognito =
                addItemIf(
                        VERSION.SDK_INT >= VERSION_CODES.S && !DeviceInfo.isAutomotive(),
                        expectedIncognito,
                        R.id.contextmenu_open_in_new_window,
                        2);
        checkMenuOptions(expectedIncognito);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NETWORK_BOUND_TAB, params);
        int[] expected2Incognito = {
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_read_later,
            R.id.contextmenu_share_link
        };
        checkMenuOptions(expected2Incognito);
    }

    @Test
    @SmallTest
    @UiThreadTest
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testOpenInOtherWindow() {
        setAllMandatoryFlowsComplete();

        ContextMenuParams params =
                new ContextMenuParams(
                        null,
                        mMenuModelBridge,
                        ContextMenuDataMediaType.NONE,
                        ContextMenuDataMediaFlags.MEDIA_NONE,
                        new GURL(PAGE_URL),
                        new GURL(LINK_URL),
                        LINK_TEXT,
                        GURL.emptyGURL(),
                        GURL.emptyGURL(),
                        "",
                        null,
                        false,
                        0,
                        0,
                        MenuSourceType.TOUCH,
                        false,
                        /* openedFromInterestFor= */ false,
                        /* additionalNavigationParams= */ null);

        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(false);
        when(mItemDelegate.isOpenInOtherWindowSupported()).thenReturn(true);
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        int[] expectedMultiWindow = {
            R.id.contextmenu_open_in_new_tab,
            R.id.contextmenu_open_in_new_tab_in_group,
            R.id.contextmenu_open_in_incognito_tab,
            R.id.contextmenu_open_in_other_window,
            R.id.contextmenu_open_in_ephemeral_tab,
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_read_later,
            R.id.contextmenu_share_link
        };
        checkMenuOptions(expectedMultiWindow);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NETWORK_BOUND_TAB, params);
        int[] expected2MultiWindow = {
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_read_later,
            R.id.contextmenu_share_link
        };
        checkMenuOptions(expected2MultiWindow);
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @UiThreadTest
    public void testOpenInIncognitoWindow() {
        setAllMandatoryFlowsComplete();
        ContextMenuParams params = getHttpLinkParams();

        when(mItemDelegate.isIncognito()).thenReturn(false);
        when(mItemDelegate.isIncognitoSupported()).thenReturn(true);
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);

        List<Integer> expectedItems = new ArrayList<>();
        expectedItems.add(R.id.contextmenu_open_in_new_tab);
        expectedItems.add(R.id.contextmenu_open_in_new_tab_in_group);

        if (!IncognitoUtils.shouldOpenIncognitoAsWindow()) {
            expectedItems.add(R.id.contextmenu_open_in_incognito_tab);
        }
        if (VERSION.SDK_INT >= VERSION_CODES.S && !DeviceInfo.isAutomotive()) {
            expectedItems.add(R.id.contextmenu_open_in_new_window);
        }
        if (IncognitoUtils.shouldOpenIncognitoAsWindow()) {
            expectedItems.add(R.id.contextmenu_open_in_incognito_window);
        }

        expectedItems.add(R.id.contextmenu_open_in_ephemeral_tab);
        expectedItems.add(R.id.contextmenu_copy_link_address);
        expectedItems.add(R.id.contextmenu_copy_link_text);
        expectedItems.add(R.id.contextmenu_save_link_as);
        expectedItems.add(R.id.contextmenu_read_later);
        expectedItems.add(R.id.contextmenu_share_link);

        int[] expectedItemsArray = expectedItems.stream().mapToInt(Integer::intValue).toArray();
        checkMenuOptions(expectedItemsArray);
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testGetLensIntentParams() {
        when(mIdentityManager.getPrimaryAccountInfo()).thenReturn(TestAccounts.ACCOUNT1);
        ContextMenuParams params =
                new ContextMenuParams(
                        null,
                        mMenuModelBridge,
                        ContextMenuDataMediaType.NONE,
                        ContextMenuDataMediaFlags.MEDIA_NONE,
                        new GURL(PAGE_URL),
                        new GURL(LINK_URL),
                        LINK_TEXT,
                        GURL.emptyGURL(),
                        new GURL(IMAGE_SRC_URL),
                        IMAGE_TITLE_TEXT,
                        null,
                        false,
                        0,
                        0,
                        MenuSourceType.TOUCH,
                        false,
                        /* openedFromInterestFor= */ false,
                        /* additionalNavigationParams= */ null);

        // Test Non-Incognito.
        when(mItemDelegate.isIncognito()).thenReturn(false);
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);

        LensIntentParams lensIntentParams =
                mPopulator.getLensIntentParams(
                        LensEntryPoint.CONTEXT_MENU_SEARCH_MENU_ITEM,
                        Uri.parse(RETRIEVED_IMAGE_URL));
        assertEquals(
                "Lens intent parameters has incorrect image URI.",
                RETRIEVED_IMAGE_URL,
                lensIntentParams.getImageUri().toString());
        assertFalse(
                "Lens intent parameters has incorrect incognito value.",
                lensIntentParams.getIsIncognito());
        assertEquals(
                "Lens intent parameters has incorrect src URL.",
                IMAGE_SRC_URL,
                lensIntentParams.getSrcUrl());
        assertEquals(
                "Lens intent parameters has incorrect title or alt text.",
                IMAGE_TITLE_TEXT,
                lensIntentParams.getImageTitleOrAltText());
        assertEquals(
                "Lens intent parameters has incorrect page URL.",
                PAGE_URL,
                lensIntentParams.getPageUrl());
        assertEquals(
                "Lens intent parameters has incorrect account name.",
                TestAccounts.ACCOUNT1.getEmail(),
                lensIntentParams.getAccountName());
        assertTrue(
                "Lens intent parameters should have forceUnlockOrientation true.",
                lensIntentParams.getForceUnlockOrientation());

        // Test Incognito.
        when(mItemDelegate.isIncognito()).thenReturn(true);
        when(mProfile.isOffTheRecord()).thenReturn(true);
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        lensIntentParams =
                mPopulator.getLensIntentParams(
                        LensEntryPoint.CONTEXT_MENU_SEARCH_MENU_ITEM,
                        Uri.parse(RETRIEVED_IMAGE_URL));
        assertTrue(
                "Lens intent parameters has incorrect incognito value.",
                lensIntentParams.getIsIncognito());
        assertNull(
                "Lens intent parameters should have null account name in incognito.",
                lensIntentParams.getAccountName());
        assertTrue(
                "Lens intent parameters should have forceUnlockOrientation true.",
                lensIntentParams.getForceUnlockOrientation());
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testOpenFromHighlight() {
        setAllMandatoryFlowsComplete();

        // The setup requires only the openedFromHighlight param.
        ContextMenuParams params =
                new ContextMenuParams(
                        /* nativePtr= */ null,
                        /* menuModelBridge= */ mMenuModelBridge,
                        ContextMenuDataMediaType.NONE,
                        ContextMenuDataMediaFlags.MEDIA_NONE,
                        /* pageUrl= */ GURL.emptyGURL(),
                        /* linkUrl= */ GURL.emptyGURL(),
                        /* linkText= */ "",
                        /* unfilteredLinkUrl= */ GURL.emptyGURL(),
                        /* srcUrl= */ GURL.emptyGURL(),
                        /* titleText= */ "",
                        /* referrer= */ null,
                        /* canSaveMedia= */ false,
                        /* triggeringTouchXDp= */ 0,
                        /* triggeringTouchYDp= */ 0,
                        MenuSourceType.TOUCH,
                        /* openedFromHighlight= */ true,
                        /* openedFromInterestFor= */ false,
                        /* additionalNavigationParams= */ null);

        // In normal mode, there should be three options: share, remove and learn more.
        int[] normalExpected = {
            R.id.contextmenu_share_highlight,
            R.id.contextmenu_remove_highlight,
            R.id.contextmenu_learn_more
        };
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        checkMenuOptions(normalExpected);

        // In custom tab, network bound tab or web app mode, only the remove option should be
        // present.
        int[] otherExpected = {R.id.contextmenu_remove_highlight};
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.CUSTOM_TAB, params);
        checkMenuOptions(otherExpected);
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.WEB_APP, params);
        checkMenuOptions(otherExpected);
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NETWORK_BOUND_TAB, params);
        checkMenuOptions(otherExpected);
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.THIN_WEB_VIEW, params);
        checkMenuOptions(otherExpected);

        // Subframes, fenced frames, and blocklisted URLs should omit SHARE_HIGHLIGHT.
        int[] withoutShareExpected = {
            R.id.contextmenu_remove_highlight, R.id.contextmenu_learn_more
        };
        RenderFrameHost subframeRfh = Mockito.mock(RenderFrameHost.class);
        when(subframeRfh.isOutermostMainFrame()).thenReturn(false);
        when(mNativeDelegate.getRenderFrameHost()).thenReturn(subframeRfh);
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        checkMenuOptions(withoutShareExpected);

        when(mNativeDelegate.getRenderFrameHost()).thenReturn(mRenderFrameHost);
        when(mRenderFrameHost.isOutermostMainFrame()).thenReturn(false);
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        checkMenuOptions(withoutShareExpected);
        when(mRenderFrameHost.isOutermostMainFrame()).thenReturn(true);

        ContextMenuParams blocklistedParams =
                new ContextMenuParams(
                        /* nativePtr= */ null,
                        /* menuModelBridge= */ mMenuModelBridge,
                        ContextMenuDataMediaType.NONE,
                        ContextMenuDataMediaFlags.MEDIA_NONE,
                        /* pageUrl= */ new GURL("https://mail.google.com/mail/u/0/"),
                        /* linkUrl= */ GURL.emptyGURL(),
                        /* linkText= */ "",
                        /* unfilteredLinkUrl= */ GURL.emptyGURL(),
                        /* srcUrl= */ GURL.emptyGURL(),
                        /* titleText= */ "",
                        /* referrer= */ null,
                        /* canSaveMedia= */ false,
                        /* triggeringTouchXDp= */ 0,
                        /* triggeringTouchYDp= */ 0,
                        MenuSourceType.TOUCH,
                        /* openedFromHighlight= */ true,
                        /* openedFromInterestFor= */ false,
                        /* additionalNavigationParams= */ null);
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, blocklistedParams);
        checkMenuOptions(withoutShareExpected);
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testOnItemSelected_shareHighlightUsesPageUrl() {
        setAllMandatoryFlowsComplete();

        GURL pageUrl = new GURL(PAGE_URL);
        ContextMenuParams params =
                new ContextMenuParams(
                        /* nativePtr= */ null,
                        /* menuModelBridge= */ mMenuModelBridge,
                        ContextMenuDataMediaType.NONE,
                        ContextMenuDataMediaFlags.MEDIA_NONE,
                        /* pageUrl= */ pageUrl,
                        /* linkUrl= */ new GURL(LINK_URL),
                        /* linkText= */ LINK_TEXT,
                        /* unfilteredLinkUrl= */ new GURL(LINK_URL),
                        /* srcUrl= */ GURL.emptyGURL(),
                        /* titleText= */ "",
                        /* referrer= */ null,
                        /* canSaveMedia= */ false,
                        /* triggeringTouchXDp= */ 0,
                        /* triggeringTouchYDp= */ 0,
                        MenuSourceType.TOUCH,
                        /* openedFromHighlight= */ true,
                        /* openedFromInterestFor= */ false,
                        /* additionalNavigationParams= */ null);
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        mPopulator.onItemSelected(R.id.contextmenu_share_highlight);

        ArgumentCaptor<ShareParams> shareParamsCaptor = ArgumentCaptor.forClass(ShareParams.class);
        verify(mShareDelegate)
                .share(shareParamsCaptor.capture(), any(), eq(ShareOrigin.MOBILE_ACTION_MODE));
        assertEquals(pageUrl.getSpec(), shareParamsCaptor.getValue().getUrl());
        assertNull(shareParamsCaptor.getValue().getText());
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testSharingLinkWithCctAutomotive() {
        mAutomotiveRule.setIsAutomotive(true);
        setAllMandatoryFlowsComplete();

        ContextMenuParams linkParams =
                new ContextMenuParams(
                        null,
                        mMenuModelBridge,
                        ContextMenuDataMediaType.NONE,
                        ContextMenuDataMediaFlags.MEDIA_NONE,
                        new GURL(PAGE_URL),
                        new GURL(LINK_URL),
                        LINK_TEXT,
                        GURL.emptyGURL(),
                        GURL.emptyGURL(),
                        "",
                        null,
                        false,
                        0,
                        0,
                        MenuSourceType.TOUCH,
                        false,
                        /* openedFromInterestFor= */ false,
                        /* additionalNavigationParams= */ null);
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.CUSTOM_TAB, linkParams);
        int[] linkExpected = {
            R.id.contextmenu_open_in_browser_id,
            R.id.contextmenu_open_in_ephemeral_tab,
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_read_later
        };
        checkMenuOptions(linkExpected);

        initializePopulator(
                ChromeContextMenuPopulator.ContextMenuMode.NETWORK_BOUND_TAB, linkParams);
        int[] link2Expected = {
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_read_later
        };
        checkMenuOptions(link2Expected);

        ContextMenuParams imageParams =
                new ContextMenuParams(
                        null,
                        mMenuModelBridge,
                        ContextMenuDataMediaType.IMAGE,
                        ContextMenuDataMediaFlags.MEDIA_NONE,
                        new GURL(PAGE_URL),
                        GURL.emptyGURL(),
                        "",
                        GURL.emptyGURL(),
                        new GURL(IMAGE_SRC_URL),
                        IMAGE_TITLE_TEXT,
                        null,
                        true,
                        0,
                        0,
                        MenuSourceType.TOUCH,
                        false,
                        /* openedFromInterestFor= */ false,
                        /* additionalNavigationParams= */ null);
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.CUSTOM_TAB, imageParams);
        int[] imageExpected = {
            R.id.contextmenu_open_in_browser_id,
            R.id.contextmenu_open_image,
            R.id.contextmenu_open_image_in_ephemeral_tab,
            R.id.contextmenu_copy_image,
            R.id.contextmenu_save_image
        };
        checkMenuOptions(imageExpected);

        initializePopulator(
                ChromeContextMenuPopulator.ContextMenuMode.NETWORK_BOUND_TAB, imageParams);
        int[] image2Expected = {
            R.id.contextmenu_open_image, R.id.contextmenu_copy_image, R.id.contextmenu_save_image
        };
        checkMenuOptions(image2Expected);
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures(ChromeFeatureList.LENS_OVERLAY_ANDROID)
    public void testPage_LensOverlay() {
        setAllMandatoryFlowsComplete();
        ContextMenuParams params = getPageParams();

        int[][] expected = {
            {
                R.id.contextmenu_back, R.id.contextmenu_forward, R.id.contextmenu_reload,
            },
            {
                R.id.contextmenu_save_page,
                R.id.contextmenu_print_page,
                R.id.contextmenu_share_page,
                R.id.contextmenu_search_tab_with_google_lens,
                R.id.contextmenu_open_in_reading_mode,
            },
            {R.id.contextmenu_send_tab_to_self, R.id.contextmenu_create_qr_code},
            {R.id.contextmenu_translate},
        };
        List<Integer> expectedDisabled = Arrays.asList(R.id.contextmenu_translate);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        checkMenuOptions(expectedDisabled, expected);
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures(ChromeFeatureList.LENS_OVERLAY_ANDROID)
    public void testPage_LensOverlay_Incognito() {
        setAllMandatoryFlowsComplete();
        when(mItemDelegate.isIncognito()).thenReturn(true);
        when(mTab.isIncognito()).thenReturn(true);
        when(mSendTabToSelfAndroidBridgeNatives.getEntryPointDisplayReason(any(), anyString()))
                .thenReturn(null);
        ContextMenuParams params = getPageParams();

        int[][] expected = {
            {
                R.id.contextmenu_back, R.id.contextmenu_forward, R.id.contextmenu_reload,
            },
            {
                R.id.contextmenu_save_page,
                R.id.contextmenu_print_page,
                R.id.contextmenu_share_page,
                R.id.contextmenu_open_in_reading_mode,
            },
            {R.id.contextmenu_send_tab_to_self, R.id.contextmenu_create_qr_code},
            {R.id.contextmenu_translate},
        };
        List<Integer> expectedDisabled =
                Arrays.asList(R.id.contextmenu_send_tab_to_self, R.id.contextmenu_translate);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        checkMenuOptions(expectedDisabled, expected);
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures(ChromeFeatureList.LENS_OVERLAY_ANDROID)
    public void testPage_LensOverlay_GsaNotSupported() {
        setAllMandatoryFlowsComplete();
        ContextMenuParams params = getPageParams();

        int[][] expected = {
            {
                R.id.contextmenu_back, R.id.contextmenu_forward, R.id.contextmenu_reload,
            },
            {
                R.id.contextmenu_save_page,
                R.id.contextmenu_print_page,
                R.id.contextmenu_share_page,
                R.id.contextmenu_open_in_reading_mode,
            },
            {R.id.contextmenu_send_tab_to_self, R.id.contextmenu_create_qr_code},
            {R.id.contextmenu_translate},
        };
        List<Integer> expectedDisabled = Arrays.asList(R.id.contextmenu_translate);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        // Override the default test environment to simulate AGSA not being installed/supported.
        GSAUtils.setFakePassableGsaEnvironmentForTesting(false);
        GSAUtils.setAgsaPackageInfoForTesting(null);
        when(mExternalAuthUtils.isGoogleSigned(anyString())).thenReturn(false);
        checkMenuOptions(expectedDisabled, expected);
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testPage_Translate() {
        setAllMandatoryFlowsComplete();
        ContextMenuParams params = getPageParams();

        int[][] expected = {
            {
                R.id.contextmenu_back, R.id.contextmenu_forward, R.id.contextmenu_reload,
            },
            {
                R.id.contextmenu_save_page,
                R.id.contextmenu_print_page,
                R.id.contextmenu_share_page,
                R.id.contextmenu_open_in_reading_mode,
            },
            {R.id.contextmenu_send_tab_to_self, R.id.contextmenu_create_qr_code},
            {R.id.contextmenu_translate},
        };

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        doCallRealMethod().when(mPopulator).shouldEnableTranslateItem();
        when(mTranslateBridgeMock.canManuallyTranslate(eq(mWebContents), anyBoolean()))
                .thenReturn(true);
        when(mTranslateBridgeMock.getTargetLanguage(any())).thenReturn("en");
        when(mTranslateBridgeMock.getCurrentLanguage(eq(mWebContents))).thenReturn("fr");
        checkMenuOptions(expected);
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testPage() {
        setAllMandatoryFlowsComplete();
        ContextMenuParams params = getPageParams();

        int[][] expected = {
            {
                R.id.contextmenu_back, R.id.contextmenu_forward, R.id.contextmenu_reload,
            },
            {
                R.id.contextmenu_save_page,
                R.id.contextmenu_print_page,
                R.id.contextmenu_share_page,
                R.id.contextmenu_open_in_reading_mode,
            },
            {R.id.contextmenu_send_tab_to_self, R.id.contextmenu_create_qr_code},
            {R.id.contextmenu_translate},
        };
        List<Integer> expectedDisabled = Arrays.asList(R.id.contextmenu_translate);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        checkMenuOptions(expectedDisabled, expected);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.CUSTOM_TAB, params);
        checkMenuOptions(expectedDisabled, expected);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.WEB_APP, params);
        checkMenuOptions(expectedDisabled, expected);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NETWORK_BOUND_TAB, params);
        checkMenuOptions(expectedDisabled, expected);

        int[][] expectedThinWebView = {{R.id.contextmenu_reload, R.id.contextmenu_print_page}};
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.THIN_WEB_VIEW, params);
        checkMenuOptions(expectedThinWebView);
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testPageNavigation() {
        FirstRunStatus.setFirstRunFlowComplete(true);
        ContextMenuParams params = getPageParams();

        int[][] expected = {
            {
                R.id.contextmenu_back, R.id.contextmenu_forward, R.id.contextmenu_reload,
            },
            {
                R.id.contextmenu_save_page,
                R.id.contextmenu_print_page,
                R.id.contextmenu_share_page,
                R.id.contextmenu_open_in_reading_mode,
            },
            {R.id.contextmenu_send_tab_to_self, R.id.contextmenu_create_qr_code},
            {R.id.contextmenu_translate},
        };

        // All items are present and enabled.
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        checkMenuOptions(Arrays.asList(R.id.contextmenu_translate), expected);

        // Only back is disabled.
        when(mItemDelegate.canCurrentTabGoBack()).thenReturn(false);
        List<Integer> expectedDisabled =
                Arrays.asList(R.id.contextmenu_back, R.id.contextmenu_translate);
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        checkMenuOptions(expectedDisabled, expected);

        // Both back and forward are disabled.
        when(mItemDelegate.canCurrentTabGoForward()).thenReturn(false);
        expectedDisabled =
                Arrays.asList(
                        R.id.contextmenu_back,
                        R.id.contextmenu_forward,
                        R.id.contextmenu_translate);
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        checkMenuOptions(expectedDisabled, expected);

        // Only forward is disabled.
        when(mItemDelegate.canCurrentTabGoBack()).thenReturn(true);
        expectedDisabled = Arrays.asList(R.id.contextmenu_forward, R.id.contextmenu_translate);
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        checkMenuOptions(expectedDisabled, expected);
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testPageWithDevMenu() {
        setAllMandatoryFlowsComplete();
        ContextMenuParams params = getPageParams();

        int[][] expected = {
            {
                R.id.contextmenu_back, R.id.contextmenu_forward, R.id.contextmenu_reload,
            },
            {
                R.id.contextmenu_save_page,
                R.id.contextmenu_print_page,
                R.id.contextmenu_share_page,
                R.id.contextmenu_open_in_reading_mode,
            },
            {R.id.contextmenu_send_tab_to_self, R.id.contextmenu_create_qr_code},
            {R.id.contextmenu_translate},
            {R.id.contextmenu_view_page_source, R.id.contextmenu_inspect_element},
        };
        List<Integer> expectedDisabled = Arrays.asList(R.id.contextmenu_translate);

        initializePopulator(
                ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params, true, true, true);
        checkMenuOptions(expectedDisabled, expected);

        initializePopulator(
                ChromeContextMenuPopulator.ContextMenuMode.CUSTOM_TAB, params, true, true, true);
        checkMenuOptions(expectedDisabled, expected);

        initializePopulator(
                ChromeContextMenuPopulator.ContextMenuMode.WEB_APP, params, true, true, true);
        checkMenuOptions(expectedDisabled, expected);

        initializePopulator(
                ChromeContextMenuPopulator.ContextMenuMode.NETWORK_BOUND_TAB,
                params,
                true,
                true,
                true);
        checkMenuOptions(expectedDisabled, expected);

        int[][] expectedThinWebView = {
            {R.id.contextmenu_reload, R.id.contextmenu_print_page},
            {R.id.contextmenu_inspect_element}
        };

        initializePopulator(
                ChromeContextMenuPopulator.ContextMenuMode.THIN_WEB_VIEW, params, true, true, true);
        checkMenuOptions(expectedThinWebView);
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testPageDownloadRestricted() {
        setAllMandatoryFlowsComplete();
        ContextMenuParams params = getPageParams();
        DownloadUtils.setIsDownloadRestrictedByPolicyForTesting(TriState.TRUE);

        int[][] expectedPage = {
            {
                R.id.contextmenu_back, R.id.contextmenu_forward, R.id.contextmenu_reload,
            },
            {
                R.id.contextmenu_save_page,
                R.id.contextmenu_print_page,
                R.id.contextmenu_share_page,
                R.id.contextmenu_open_in_reading_mode,
            },
            {R.id.contextmenu_send_tab_to_self, R.id.contextmenu_create_qr_code},
            {R.id.contextmenu_translate},
        };
        List<Integer> expectedDisabled =
                Arrays.asList(R.id.contextmenu_save_page, R.id.contextmenu_translate);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        checkMenuOptions(expectedDisabled, expectedPage);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.CUSTOM_TAB, params);
        checkMenuOptions(expectedDisabled, expectedPage);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.WEB_APP, params);
        checkMenuOptions(expectedDisabled, expectedPage);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NETWORK_BOUND_TAB, params);
        checkMenuOptions(expectedDisabled, expectedPage);

        int[][] expectedPageThinWebView = {{R.id.contextmenu_reload, R.id.contextmenu_print_page}};
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.THIN_WEB_VIEW, params);
        checkMenuOptions(expectedPageThinWebView);
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testPagePrintNotSupported() {
        setAllMandatoryFlowsComplete();
        ContextMenuParams params = getPageParams();

        int[][] expected = {
            {
                R.id.contextmenu_back, R.id.contextmenu_forward, R.id.contextmenu_reload,
            },
            {
                R.id.contextmenu_save_page,
                R.id.contextmenu_print_page,
                R.id.contextmenu_share_page,
                R.id.contextmenu_open_in_reading_mode,
            },
            {R.id.contextmenu_send_tab_to_self, R.id.contextmenu_create_qr_code},
            {R.id.contextmenu_translate},
        };
        List<Integer> expectedDisabled =
                Arrays.asList(R.id.contextmenu_print_page, R.id.contextmenu_translate);

        initializePopulator(
                ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params, false, false, false);
        checkMenuOptions(expectedDisabled, expected);

        initializePopulator(
                ChromeContextMenuPopulator.ContextMenuMode.CUSTOM_TAB, params, false, false, false);
        checkMenuOptions(expectedDisabled, expected);

        initializePopulator(
                ChromeContextMenuPopulator.ContextMenuMode.WEB_APP, params, false, false, false);
        checkMenuOptions(expectedDisabled, expected);

        initializePopulator(
                ChromeContextMenuPopulator.ContextMenuMode.NETWORK_BOUND_TAB,
                params,
                false,
                false,
                false);
        checkMenuOptions(expectedDisabled, expected);

        int[][] expectedThinWebView = {
            {R.id.contextmenu_reload},
        };
        initializePopulator(
                ChromeContextMenuPopulator.ContextMenuMode.THIN_WEB_VIEW,
                params,
                false,
                false,
                false);
        checkMenuOptions(expectedThinWebView);
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testIncludeMenuModelBridgeItems() {
        ModelList modelListFromBridge = new ModelList();
        modelListFromBridge.add(
                new ListItem(
                        MENU_ITEM,
                        new PropertyModel.Builder(ListMenuItemProperties.ALL_KEYS)
                                .with(TITLE, "Test title")
                                .build()));
        when(mMenuModelBridge.populateModelList()).thenReturn(modelListFromBridge);
        ContextMenuParams params = getHttpLinkParams();
        initializePopulator(
                ChromeContextMenuPopulator.ContextMenuMode.NORMAL,
                params,
                /* shouldShowDeveloperMenu= */ true,
                /* shouldShowViewPageSourceMenu= */ false,
                /* supportPrint= */ true);
        List<ModelList> result = mPopulator.buildContextMenu();
        assertEquals(3, result.size());
        assertEquals(
                "Expected the group of extension-injected items to come before developer group",
                modelListFromBridge,
                result.get(result.size() - 2));
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testExcludeMenuModelBridgeItemsForThinWebView() {
        ModelList modelListFromBridge = new ModelList();
        modelListFromBridge.add(
                new ListItem(
                        MENU_ITEM,
                        new PropertyModel.Builder(ListMenuItemProperties.ALL_KEYS)
                                .with(TITLE, "Test title")
                                .build()));
        when(mMenuModelBridge.populateModelList()).thenReturn(modelListFromBridge);
        ContextMenuParams params = getHttpLinkParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.THIN_WEB_VIEW, params);
        List<ModelList> result = mPopulator.buildContextMenu();

        for (ModelList group : result) {
            assertNotEquals(
                    "Expected extension-injected items to be excluded in THIN_WEB_VIEW mode",
                    modelListFromBridge,
                    group);
        }
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testAddMenuItemWithSubmenu() {
        ContextMenuParams params = getHttpLinkParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);

        ModelList modelList = new ModelList();
        List<ListItem> submenuItems = new ArrayList<>();
        submenuItems.add(
                new ListItem(
                        ListItemType.MENU_ITEM,
                        new PropertyModel.Builder(ListMenuItemProperties.ALL_KEYS)
                                .with(TITLE, "Sample submenu item")
                                .build()));
        String menuItemWithSubmenuTitle = "Sample item with Submenu";
        modelList.add(mPopulator.createListItemWithSubmenu(menuItemWithSubmenuTitle, submenuItems));

        when(mMenuModelBridge.populateModelList()).thenReturn(modelList);

        ModelListAdapter adapter = new ModelListAdapter(modelList);
        assertEquals(1, adapter.getCount());
        ListItem menuItemWithSubmenu = (ListItem) adapter.getItem(0);
        assertNotNull("Should find the menu item with submenu", menuItemWithSubmenu);
        assertEquals(
                "Title of the found submenu item should match",
                menuItemWithSubmenuTitle,
                menuItemWithSubmenu.model.get(TITLE));
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testCustomContentActions_Link() throws PendingIntent.CanceledException {
        var linkHistogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                ChromeContextMenuPopulator
                                        .getContextualCustomActionTypeSelectedHistogramForTesting(),
                                ChromeContextMenuPopulator.ContextualCustomActionType.LINK)
                        .expectIntRecord(
                                ChromeContextMenuPopulator
                                        .getCustomActionTypeDisplayedHistogramForTesting(),
                                ChromeContextMenuPopulator.ContextualCustomActionType.LINK)
                        .build();

        setAllMandatoryFlowsComplete();
        final int linkActionId = 101;
        final String linkDescription = "Custom Link Action";
        PendingIntent mockPendingIntent =
                PendingIntent.getBroadcast(
                        ContextUtils.getApplicationContext(),
                        0,
                        new Intent(),
                        PendingIntent.FLAG_IMMUTABLE);
        CustomContentAction linkAction =
                new CustomContentAction.Builder(
                                linkActionId,
                                linkDescription,
                                mockPendingIntent,
                                CustomTabsIntent.CONTENT_TARGET_TYPE_LINK)
                        .build();

        List<CustomContentAction> customActions = List.of(linkAction);

        initializePopulator(
                ChromeContextMenuPopulator.ContextMenuMode.CUSTOM_TAB,
                getHttpLinkParams(),
                customActions);

        mPopulator.setPendingIntentSenderForTesting(mMockPendingIntentSender);

        List<ModelList> menuState = mPopulator.buildContextMenu();
        assertFalse("Menu should contain at least one group", menuState.isEmpty());

        ListItem customItem = findItemWithTitle(menuState, linkDescription);
        assertNotNull(
                "Custom link item with title '" + linkDescription + "' was not found.", customItem);

        int customItemId = customItem.model.get(MENU_ITEM_ID);
        assertTrue(
                "Custom item ID should be == the starting ID",
                customItemId == ChromeContextMenuPopulator.getCustomMenuItemIdStartForTesting());

        assertTrue(
                "Clicking custom link item should be handled.",
                mPopulator.onItemSelected(
                        ChromeContextMenuPopulator.getCustomMenuItemIdStartForTesting()));
        linkHistogramWatcher.assertExpected();

        ArgumentCaptor<Intent> intentCaptor = ArgumentCaptor.forClass(Intent.class);
        verify(mMockPendingIntentSender)
                .send(eq(mockPendingIntent), any(Context.class), eq(0), intentCaptor.capture());

        Intent capturedIntent = intentCaptor.getValue();
        assertEquals(
                "The intent extra for the triggered action id should be the same as the link action"
                        + " id ("
                        + linkActionId
                        + ").",
                linkActionId,
                capturedIntent.getIntExtra(
                        CustomTabsIntent.EXTRA_TRIGGERED_CUSTOM_CONTENT_ACTION_ID, -1));
        assertEquals(
                "The intent extra for the clicked content target type should be LINK.",
                CustomTabsIntent.CONTENT_TARGET_TYPE_LINK,
                capturedIntent.getIntExtra(CustomTabsIntent.EXTRA_CLICKED_CONTENT_TARGET_TYPE, -1));
        assertEquals(
                "The intent extra for the context link URL should match the link's URL.",
                LINK_URL,
                capturedIntent.getStringExtra(CustomTabsIntent.EXTRA_CONTEXT_LINK_URL));
        assertEquals(
                "The intent extra for the context link text should match the link's text.",
                LINK_TEXT,
                capturedIntent.getStringExtra(CustomTabsIntent.EXTRA_CONTEXT_LINK_TEXT));
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testCustomContentActions_Image() throws PendingIntent.CanceledException {
        var imageHistogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                ChromeContextMenuPopulator
                                        .getContextualCustomActionTypeSelectedHistogramForTesting(),
                                ChromeContextMenuPopulator.ContextualCustomActionType.IMAGE)
                        .expectIntRecord(
                                ChromeContextMenuPopulator
                                        .getCustomActionTypeDisplayedHistogramForTesting(),
                                ChromeContextMenuPopulator.ContextualCustomActionType.IMAGE)
                        .build();

        setAllMandatoryFlowsComplete();
        final int imageActionId = 202;
        final String imageDescription = "Custom Image Action";
        PendingIntent mockPendingIntent =
                PendingIntent.getBroadcast(
                        ContextUtils.getApplicationContext(),
                        1,
                        new Intent(),
                        PendingIntent.FLAG_IMMUTABLE);
        CustomContentAction imageAction =
                new CustomContentAction.Builder(
                                imageActionId,
                                imageDescription,
                                mockPendingIntent,
                                CustomTabsIntent.CONTENT_TARGET_TYPE_IMAGE)
                        .build();

        List<CustomContentAction> customActions = List.of(imageAction);

        ContextMenuParams imageParams =
                new ContextMenuParams(
                        null,
                        mMenuModelBridge,
                        ContextMenuDataMediaType.IMAGE,
                        ContextMenuDataMediaFlags.MEDIA_NONE,
                        new GURL(PAGE_URL),
                        GURL.emptyGURL(),
                        "",
                        GURL.emptyGURL(),
                        new GURL(IMAGE_SRC_URL),
                        IMAGE_TITLE_TEXT,
                        null,
                        true,
                        0,
                        0,
                        MenuSourceType.TOUCH,
                        false,
                        false,
                        null);

        initializePopulator(
                ChromeContextMenuPopulator.ContextMenuMode.CUSTOM_TAB, imageParams, customActions);

        mPopulator.setPendingIntentSenderForTesting(mMockPendingIntentSender);

        doAnswer(
                        (invocation) -> {
                            Callback<Uri> callback = invocation.getArgument(1);
                            callback.onResult(RETRIEVED_IMAGE_URI);
                            return null;
                        })
                .when(mNativeDelegate)
                .retrieveImageForShare(eq(ContextMenuImageFormat.ORIGINAL), any());

        List<ModelList> menuState = mPopulator.buildContextMenu();
        assertFalse("Menu should contain at least one group", menuState.isEmpty());

        ListItem customItem = findItemWithTitle(menuState, imageDescription);
        assertNotNull(
                "Custom image item with title '" + imageDescription + "' was not found.",
                customItem);

        int customItemId = customItem.model.get(MENU_ITEM_ID);
        assertTrue(
                "Custom item ID should be == the starting ID",
                customItemId == ChromeContextMenuPopulator.getCustomMenuItemIdStartForTesting());

        assertTrue(
                "Clicking custom image item should be handled.",
                mPopulator.onItemSelected(
                        ChromeContextMenuPopulator.getCustomMenuItemIdStartForTesting()));
        imageHistogramWatcher.assertExpected();

        ArgumentCaptor<Intent> intentCaptor = ArgumentCaptor.forClass(Intent.class);
        verify(mMockPendingIntentSender)
                .send(eq(mockPendingIntent), any(Context.class), eq(0), intentCaptor.capture());

        Intent capturedIntent = intentCaptor.getValue();
        assertEquals(
                "The intent extra for the triggered action id should be the same as the image"
                        + " action id ("
                        + imageActionId
                        + ").",
                imageActionId,
                capturedIntent.getIntExtra(
                        CustomTabsIntent.EXTRA_TRIGGERED_CUSTOM_CONTENT_ACTION_ID, -1));
        assertEquals(
                "The intent extra for the clicked content target type should be IMAGE.",
                CustomTabsIntent.CONTENT_TARGET_TYPE_IMAGE,
                capturedIntent.getIntExtra(CustomTabsIntent.EXTRA_CLICKED_CONTENT_TARGET_TYPE, -1));
        assertEquals(
                "The intent extra for the context image URL should match the source URL.",
                IMAGE_SRC_URL,
                capturedIntent.getStringExtra(CustomTabsIntent.EXTRA_CONTEXT_IMAGE_URL));
        assertEquals(
                "The intent extra for the context image alt text should match the title text.",
                IMAGE_TITLE_TEXT,
                capturedIntent.getStringExtra(CustomTabsIntent.EXTRA_CONTEXT_IMAGE_ALT_TEXT));
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            assertEquals(
                    "The intent extra for the context image data URI should match the retrieved"
                            + " URI.",
                    RETRIEVED_IMAGE_URI,
                    capturedIntent.getParcelableExtra(
                            CustomTabsIntent.EXTRA_CONTEXT_IMAGE_DATA_URI, Uri.class));
        }
        assertEquals(
                "The intent's data URI should match the page URL.",
                PAGE_URL,
                capturedIntent.getData().toString());
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testCustomContentActions_ImageLink_DoesNotSetPageUri()
            throws PendingIntent.CanceledException {
        var imageHistogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                ChromeContextMenuPopulator
                                        .getContextualCustomActionTypeSelectedHistogramForTesting(),
                                ChromeContextMenuPopulator.ContextualCustomActionType.IMAGE)
                        .expectIntRecord(
                                ChromeContextMenuPopulator
                                        .getCustomActionTypeDisplayedHistogramForTesting(),
                                ChromeContextMenuPopulator.ContextualCustomActionType.IMAGE)
                        .build();

        setAllMandatoryFlowsComplete();
        final int imageActionId = 202;
        final String imageDescription = "Custom Image Action";
        PendingIntent mockPendingIntent =
                PendingIntent.getBroadcast(
                        ContextUtils.getApplicationContext(),
                        1,
                        new Intent(),
                        PendingIntent.FLAG_IMMUTABLE);
        CustomContentAction imageAction =
                new CustomContentAction.Builder(
                                imageActionId,
                                imageDescription,
                                mockPendingIntent,
                                CustomTabsIntent.CONTENT_TARGET_TYPE_IMAGE)
                        .build();

        List<CustomContentAction> customActions = List.of(imageAction);

        ContextMenuParams imageParams =
                new ContextMenuParams(
                        null,
                        mMenuModelBridge,
                        ContextMenuDataMediaType.IMAGE,
                        ContextMenuDataMediaFlags.MEDIA_NONE,
                        new GURL(PAGE_URL),
                        new GURL(LINK_URL),
                        "",
                        GURL.emptyGURL(),
                        new GURL(IMAGE_SRC_URL),
                        IMAGE_TITLE_TEXT,
                        null,
                        true,
                        0,
                        0,
                        MenuSourceType.TOUCH,
                        false,
                        false,
                        null);

        initializePopulator(
                ChromeContextMenuPopulator.ContextMenuMode.CUSTOM_TAB, imageParams, customActions);

        mPopulator.setPendingIntentSenderForTesting(mMockPendingIntentSender);

        doAnswer(
                        (invocation) -> {
                            Callback<Uri> callback = invocation.getArgument(1);
                            callback.onResult(RETRIEVED_IMAGE_URI);
                            return null;
                        })
                .when(mNativeDelegate)
                .retrieveImageForShare(eq(ContextMenuImageFormat.ORIGINAL), any());

        List<ModelList> menuState = mPopulator.buildContextMenu();
        assertFalse("Menu should contain at least one group", menuState.isEmpty());

        ListItem customItem = findItemWithTitle(menuState, imageDescription);
        assertNotNull(
                "Custom image item with title '" + imageDescription + "' was not found.",
                customItem);

        int customItemId = customItem.model.get(MENU_ITEM_ID);
        assertTrue(
                "Custom item ID should be == the starting ID",
                customItemId == ChromeContextMenuPopulator.getCustomMenuItemIdStartForTesting());

        assertTrue(
                "Clicking custom image item should be handled.",
                mPopulator.onItemSelected(
                        ChromeContextMenuPopulator.getCustomMenuItemIdStartForTesting()));
        imageHistogramWatcher.assertExpected();

        ArgumentCaptor<Intent> intentCaptor = ArgumentCaptor.forClass(Intent.class);
        verify(mMockPendingIntentSender)
                .send(eq(mockPendingIntent), any(Context.class), eq(0), intentCaptor.capture());

        Intent capturedIntent = intentCaptor.getValue();
        assertEquals(
                "The page uri should be set for image-link items.",
                PAGE_URL,
                capturedIntent.getData().toString());
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testCustomContentActions_enforcesLimitWithMixedActionTypes() {
        setAllMandatoryFlowsComplete();

        List<CustomContentAction> oversizedActionList = new ArrayList<>();
        // Action 0 (Link) - Expected to be included
        oversizedActionList.add(
                new CustomContentAction.Builder(
                                100,
                                "Link Action 0",
                                PendingIntent.getBroadcast(
                                        ContextUtils.getApplicationContext(),
                                        0,
                                        new Intent(),
                                        PendingIntent.FLAG_IMMUTABLE),
                                CustomTabsIntent.CONTENT_TARGET_TYPE_LINK)
                        .build());
        // Action 1 (Image) - Expected to be included
        oversizedActionList.add(
                new CustomContentAction.Builder(
                                101,
                                "Image Action 1",
                                PendingIntent.getBroadcast(
                                        ContextUtils.getApplicationContext(),
                                        1,
                                        new Intent(),
                                        PendingIntent.FLAG_IMMUTABLE),
                                CustomTabsIntent.CONTENT_TARGET_TYPE_IMAGE)
                        .build());
        // Action 2 (Link) - Expected to be included
        oversizedActionList.add(
                new CustomContentAction.Builder(
                                102,
                                "Link Action 2",
                                PendingIntent.getBroadcast(
                                        ContextUtils.getApplicationContext(),
                                        2,
                                        new Intent(),
                                        PendingIntent.FLAG_IMMUTABLE),
                                CustomTabsIntent.CONTENT_TARGET_TYPE_LINK)
                        .build());
        // Action 3 (Image) - Expected to be included
        oversizedActionList.add(
                new CustomContentAction.Builder(
                                103,
                                "Image Action 3",
                                PendingIntent.getBroadcast(
                                        ContextUtils.getApplicationContext(),
                                        3,
                                        new Intent(),
                                        PendingIntent.FLAG_IMMUTABLE),
                                CustomTabsIntent.CONTENT_TARGET_TYPE_IMAGE)
                        .build());
        // Action 4 (Link) - Expected to be EXCLUDED
        oversizedActionList.add(
                new CustomContentAction.Builder(
                                104,
                                "Link Action 4",
                                PendingIntent.getBroadcast(
                                        ContextUtils.getApplicationContext(),
                                        4,
                                        new Intent(),
                                        PendingIntent.FLAG_IMMUTABLE),
                                CustomTabsIntent.CONTENT_TARGET_TYPE_LINK)
                        .build());
        // Action 5 (Image) - Expected to be EXCLUDED
        oversizedActionList.add(
                new CustomContentAction.Builder(
                                105,
                                "Image Action 5",
                                PendingIntent.getBroadcast(
                                        ContextUtils.getApplicationContext(),
                                        5,
                                        new Intent(),
                                        PendingIntent.FLAG_IMMUTABLE),
                                CustomTabsIntent.CONTENT_TARGET_TYPE_IMAGE)
                        .build());

        ContextMenuParams mixedParams =
                new ContextMenuParams(
                        null,
                        mMenuModelBridge,
                        ContextMenuDataMediaType.IMAGE,
                        ContextMenuDataMediaFlags.MEDIA_NONE,
                        new GURL(PAGE_URL),
                        new GURL(LINK_URL),
                        LINK_TEXT,
                        GURL.emptyGURL(),
                        new GURL(IMAGE_SRC_URL),
                        IMAGE_TITLE_TEXT,
                        null,
                        true,
                        0,
                        0,
                        MenuSourceType.TOUCH,
                        false,
                        false,
                        null);

        initializePopulator(
                ChromeContextMenuPopulator.ContextMenuMode.CUSTOM_TAB,
                mixedParams,
                oversizedActionList);

        List<ModelList> menuState = mPopulator.buildContextMenu();

        assertNotNull(
                "Expected 'Link Action 0' to be present.",
                findItemWithTitle(menuState, "Link Action 0"));
        assertNotNull(
                "Expected 'Image Action 1' to be present.",
                findItemWithTitle(menuState, "Image Action 1"));
        assertNotNull(
                "Expected 'Link Action 2' to be present.",
                findItemWithTitle(menuState, "Link Action 2"));
        assertNotNull(
                "Expected 'Image Action 3' to be present.",
                findItemWithTitle(menuState, "Image Action 3"));

        assertNull(
                "'Link Action 4' should have been excluded.",
                findItemWithTitle(menuState, "Link Action 4"));
        assertNull(
                "'Image Action 5' should have been excluded.",
                findItemWithTitle(menuState, "Image Action 5"));
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testHasCustomContextItems_DoesHave() {
        setAllMandatoryFlowsComplete();
        List<CustomContentAction> customActions =
                List.of(
                        createSimpleContentAction(
                                /** actionId= */
                                101));

        initializePopulator(
                ChromeContextMenuPopulator.ContextMenuMode.CUSTOM_TAB,
                getHttpLinkParams(),
                customActions);

        assertTrue("Custom context menu items should be present.", mPopulator.hasCustomItems());
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testHasCustomContextItems_HasNone() {
        setAllMandatoryFlowsComplete();
        initializePopulator(
                ChromeContextMenuPopulator.ContextMenuMode.CUSTOM_TAB,
                getHttpLinkParams(),
                /** actions= */
                List.of());

        assertFalse(
                "Custom context menu items should not be present.", mPopulator.hasCustomItems());
    }

    @Test
    @SmallTest
    public void testOnItemSelected_openInNewTab() {
        ContextMenuParams params = getHttpLinkParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        mPopulator.onItemSelected(R.id.contextmenu_open_in_new_tab);
        verify(mItemDelegate)
                .onOpenInNewTab(
                        params.getUrl(),
                        params.getReferrer(),
                        /* navigateToTab= */ false,
                        params.takeAdditionalNavigationParams());
    }

    @Test
    @SmallTest
    public void testOnItemSelected_openInNewTabInGroup() {
        ContextMenuParams params = getHttpLinkParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        mPopulator.onItemSelected(R.id.contextmenu_open_in_new_tab_in_group);
        verify(mItemDelegate)
                .onOpenInNewTabInGroup(
                        params.getUrl(),
                        params.getReferrer(),
                        params.takeAdditionalNavigationParams());
    }

    @Test
    @SmallTest
    public void testOnItemSelected_openInIncognitoTab() {
        ContextMenuParams params = getHttpLinkParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        mPopulator.onItemSelected(R.id.contextmenu_open_in_incognito_tab);
        verify(mItemDelegate).onOpenInNewIncognitoTab(params.getUrl());
    }

    @Test
    @SmallTest
    public void testOnItemSelected_openInIncognitoWindow() {
        ContextMenuParams params = getHttpLinkParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        mPopulator.onItemSelected(R.id.contextmenu_open_in_incognito_window);
        verify(mItemDelegate).openInIncognitoWindow(params.getUrl());
    }

    @Test
    @SmallTest
    public void testOnItemSelected_openInOtherWindow() {
        when(mItemDelegate.isIncognito()).thenReturn(false);
        ContextMenuParams params = getHttpLinkParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        mPopulator.onItemSelected(R.id.contextmenu_open_in_other_window);
        verify(mItemDelegate)
                .openInOtherWindow(
                        params.getUrl(),
                        params.getReferrer(),
                        /* isIncognito= */ false,
                        /* preferNew= */ false,
                        params.takeAdditionalNavigationParams());
    }

    @Test
    @SmallTest
    public void testOnItemSelected_openInNewWindow() {
        when(mItemDelegate.isIncognito()).thenReturn(false);
        ContextMenuParams params = getHttpLinkParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        mPopulator.onItemSelected(R.id.contextmenu_open_in_new_window);
        verify(mItemDelegate)
                .openInOtherWindow(
                        params.getUrl(),
                        params.getReferrer(),
                        /* isIncognito= */ false,
                        /* preferNew= */ true,
                        params.takeAdditionalNavigationParams());
    }

    @Test
    @SmallTest
    public void testOnItemSelected_openInSplitView() {
        ContextMenuParams params = getHttpLinkParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        mPopulator.onItemSelected(R.id.contextmenu_open_in_split_view);
        verify(mItemDelegate)
                .onOpenInSplitView(
                        params.getUrl(),
                        params.getReferrer(),
                        params.takeAdditionalNavigationParams());
    }

    @Test
    @SmallTest
    public void testOnItemSelected_openInEphemeralTab() {
        ContextMenuParams params = getHttpLinkParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        mPopulator.onItemSelected(R.id.contextmenu_open_in_ephemeral_tab);
        verify(mItemDelegate)
                .onOpenInEphemeralTab(
                        params.getUrl(),
                        params.getLinkText(),
                        params.takeAdditionalNavigationParams());
    }

    @Test
    @SmallTest
    public void testOnItemSelected_openImageInEphemeralTab() {
        ContextMenuParams params = getImageParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        mPopulator.onItemSelected(R.id.contextmenu_open_image_in_ephemeral_tab);
        verify(mItemDelegate)
                .onOpenInEphemeralTab(
                        params.getSrcUrl(),
                        params.getTitleText(),
                        params.takeAdditionalNavigationParams());
    }

    @Test
    @SmallTest
    public void testOnItemSelected_openImageInNewTab() {
        ContextMenuParams params = getImageParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        mPopulator.onItemSelected(R.id.contextmenu_open_image_in_new_tab);
        verify(mItemDelegate)
                .onOpenImageInNewTab(
                        params.getSrcUrl(),
                        params.getReferrer(),
                        params.takeAdditionalNavigationParams());
    }

    @Test
    @SmallTest
    public void testOnItemSelected_openImage() {
        ContextMenuParams params = getImageParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        mPopulator.onItemSelected(R.id.contextmenu_open_image);
        verify(mItemDelegate)
                .onOpenImageUrl(
                        params.getSrcUrl(),
                        params.getReferrer(),
                        params.takeAdditionalNavigationParams());
    }

    @Test
    @SmallTest
    public void testOnItemSelected_call_ThinWebView() {
        ContextMenuParams params = getLinkParams("tel:1234567890");
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.THIN_WEB_VIEW, params);
        mPopulator.onItemSelected(R.id.contextmenu_call);
        verify(mItemDelegate).onCall(params.getLinkUrl());
    }

    @Test
    @SmallTest
    public void testOnItemSelected_sendMessage_email_ThinWebView() {
        ContextMenuParams params = getLinkParams("mailto:fake@email.com");
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.THIN_WEB_VIEW, params);
        mPopulator.onItemSelected(R.id.contextmenu_send_message);
        verify(mItemDelegate).onSendEmailMessage(params.getLinkUrl());
    }

    @Test
    @SmallTest
    public void testOnItemSelected_sendMessage_text_ThinWebView() {
        ContextMenuParams params = getLinkParams("tel:1234567890");
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.THIN_WEB_VIEW, params);
        mPopulator.onItemSelected(R.id.contextmenu_send_message);
        verify(mItemDelegate).onSendTextMessage(params.getLinkUrl());
    }

    @Test
    @SmallTest
    public void testOnItemSelected_addToContacts_ThinWebView() {
        ContextMenuParams params = getLinkParams("tel:1234567890");
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.THIN_WEB_VIEW, params);
        mPopulator.onItemSelected(R.id.contextmenu_add_to_contacts);
        verify(mItemDelegate).onAddToContacts(params.getLinkUrl());
    }

    @Test
    @SmallTest
    public void testOnItemSelected_saveImage_ThinWebView() {
        ContextMenuParams params = getImageParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.THIN_WEB_VIEW, params);
        mPopulator.onItemSelected(R.id.contextmenu_save_image);
        verify(mItemDelegate).startDownload(params.getSrcUrl(), false);
    }

    @Test
    @SmallTest
    public void testOnItemSelected_call() {
        ContextMenuParams params = getHttpLinkParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        mPopulator.onItemSelected(R.id.contextmenu_call);
        verify(mItemDelegate).onCall(params.getLinkUrl());
    }

    @Test
    @SmallTest
    public void testOnItemSelected_addToContacts() {
        ContextMenuParams params = getHttpLinkParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        mPopulator.onItemSelected(R.id.contextmenu_add_to_contacts);
        verify(mItemDelegate).onAddToContacts(params.getLinkUrl());
    }

    @Test
    @SmallTest
    public void testOnItemSelected_printPage() {
        ContextMenuParams params = getHttpLinkParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        mPopulator.onItemSelected(R.id.contextmenu_print_page);
        verify(mItemDelegate).startPrint();
    }

    @Test
    @SmallTest
    public void testOnItemSelected_openInChrome() {
        ContextMenuParams params = getHttpLinkParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        mPopulator.onItemSelected(R.id.contextmenu_open_in_chrome);
        verify(mItemDelegate).onOpenInChrome(params.getUrl(), params.getPageUrl());
    }

    @Test
    @SmallTest
    public void testOnItemSelected_openInNewChromeTab() {
        ContextMenuParams params = getHttpLinkParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        mPopulator.onItemSelected(R.id.contextmenu_open_in_new_chrome_tab);
        verify(mItemDelegate)
                .onOpenInNewChromeTabFromCct(params.getUrl(), /* isIncognito= */ false);
    }

    @Test
    @SmallTest
    public void testOnItemSelected_openInChromeIncognitoTab() {
        ContextMenuParams params = getHttpLinkParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        mPopulator.onItemSelected(R.id.contextmenu_open_in_chrome_incognito_tab);
        verify(mItemDelegate).onOpenInNewChromeTabFromCct(params.getUrl(), /* isIncognito= */ true);
    }

    @Test
    @SmallTest
    public void testOnItemSelected_openInBrowser() {
        ContextMenuParams params = getHttpLinkParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        mPopulator.onItemSelected(R.id.contextmenu_open_in_browser_id);
        verify(mItemDelegate).onOpenInDefaultBrowser(params.getUrl());
    }

    @Test
    @SmallTest
    public void testOnItemSelected_learnMore() {
        ContextMenuParams params = getHttpLinkParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        mPopulator.onItemSelected(R.id.contextmenu_learn_more);
        verify(mItemDelegate)
                .onOpenInNewTab(
                        new GURL(LinkToTextHelper.SHARED_HIGHLIGHTING_SUPPORT_URL),
                        params.getReferrer(),
                        /* navigateToTab= */ true,
                        /* additionalNavigationParams= */ null);
    }

    @Test
    @SmallTest
    public void testOnItemSelected_sendTabToSelf() {
        ContextMenuParams params = getPageParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        mPopulator.onItemSelected(R.id.contextmenu_send_tab_to_self);
        verify(mShareDelegate).sendTabToSelf(mTab);
    }

    @Test
    @SmallTest
    public void testOnItemSelected_translate() {
        ContextMenuParams params = getPageParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        mPopulator.onItemSelected(R.id.contextmenu_translate);
        verify(mTranslateBridgeMock).manualTranslateWhenReady(eq(mWebContents));
    }

    @Test
    @SmallTest
    public void testDirectShareLink() {
        ContextMenuParams params = getHttpLinkParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        mPopulator.onItemSelected(R.id.contextmenu_direct_share_link);
        ArgumentCaptor<ShareParams> shareParamsCaptor = ArgumentCaptor.forClass(ShareParams.class);
        ArgumentCaptor<ChromeShareExtras> chromeShareExtrasCaptor =
                ArgumentCaptor.forClass(ChromeShareExtras.class);
        verify(mShareDelegate)
                .share(
                        shareParamsCaptor.capture(),
                        chromeShareExtrasCaptor.capture(),
                        eq(ShareOrigin.CONTEXT_MENU));
        assertEquals(LINK_URL, shareParamsCaptor.getValue().getUrl());
        assertTrue(chromeShareExtrasCaptor.getValue().shareDirectly());
    }

    @Test
    @SmallTest
    public void testDirectSharePage() {
        ContextMenuParams params = getPageParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        mPopulator.onItemSelected(R.id.contextmenu_direct_share_link);
        ArgumentCaptor<ShareParams> shareParamsCaptor = ArgumentCaptor.forClass(ShareParams.class);
        ArgumentCaptor<ChromeShareExtras> chromeShareExtrasCaptor =
                ArgumentCaptor.forClass(ChromeShareExtras.class);
        verify(mShareDelegate)
                .share(
                        shareParamsCaptor.capture(),
                        chromeShareExtrasCaptor.capture(),
                        eq(ShareOrigin.CONTEXT_MENU));
        assertEquals(PAGE_URL, shareParamsCaptor.getValue().getUrl());
        assertTrue(chromeShareExtrasCaptor.getValue().shareDirectly());
    }

    private void setMandatoryFlowCompleted(boolean isForcedSigninShowing, boolean isCompleted) {
        if (isForcedSigninShowing) {
            when(mMockForcedSigninStatusProvider.isForcedSigninShowing()).thenReturn(!isCompleted);
            FirstRunStatus.setFirstRunFlowComplete(true);
        } else {
            FirstRunStatus.setFirstRunFlowComplete(isCompleted);
            when(mMockForcedSigninStatusProvider.isForcedSigninShowing()).thenReturn(false);
        }
    }

    private void setAllMandatoryFlowsComplete() {
        FirstRunStatus.setFirstRunFlowComplete(true);
        when(mMockForcedSigninStatusProvider.isForcedSigninShowing()).thenReturn(false);
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testThinWebViewExcludesAllDownloadItems() {
        setAllMandatoryFlowsComplete();

        // 1. Test Http Link (excludes SAVE_LINK_AS)
        ContextMenuParams linkParams = getHttpLinkParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.THIN_WEB_VIEW, linkParams);
        List<ModelList> linkMenu = mPopulator.buildContextMenu();
        assertNull(
                "ThinWebView context menu must not contain 'Save Link As'",
                findItemWithId(linkMenu, R.id.contextmenu_save_link_as));

        // 3. Test Video (excludes SAVE_VIDEO, DOWNLOAD_VIDEO_FRAME)
        ContextMenuParams videoParams =
                new ContextMenuParams(
                        null,
                        mMenuModelBridge,
                        ContextMenuDataMediaType.VIDEO,
                        ContextMenuDataMediaFlags.MEDIA_HAS_READABLE_VIDEO_FRAME,
                        new GURL(PAGE_URL),
                        new GURL("http://www.blah.com/video.mp4"),
                        "VIDEO!",
                        GURL.emptyGURL(),
                        new GURL("http://www.blah.com/"),
                        "",
                        null,
                        true,
                        0,
                        0,
                        MenuSourceType.TOUCH,
                        false,
                        /* openedFromInterestFor= */ false,
                        /* additionalNavigationParams= */ null);
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.THIN_WEB_VIEW, videoParams);
        List<ModelList> videoMenu = mPopulator.buildContextMenu();
        assertNull(
                "ThinWebView context menu must not contain 'Save Video'",
                findItemWithId(videoMenu, R.id.contextmenu_save_video));
        assertNull(
                "ThinWebView context menu must not contain 'Download Video Frame'",
                findItemWithId(videoMenu, R.id.contextmenu_download_video_frame));
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testThinWebViewLinkItems() {
        setAllMandatoryFlowsComplete();

        when(mItemDelegate.supportsOpenInNewTab()).thenReturn(true);
        when(mItemDelegate.supportsOpenInNewTabInGroup()).thenReturn(true);
        when(mItemDelegate.supportsOpenInNewIncognitoTab()).thenReturn(true);
        when(mItemDelegate.supportsOpenInNewWindow()).thenReturn(true);
        when(mItemDelegate.supportsOpenInIncognitoWindow()).thenReturn(true);
        when(mItemDelegate.supportsSaveLinkAs()).thenReturn(true);

        ContextMenuParams linkParams = getHttpLinkParams();

        // 1. Test when shouldOpenIncognitoAsWindow().
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(false);
        when(mItemDelegate.isIncognitoSupported()).thenReturn(true);
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.THIN_WEB_VIEW, linkParams);
        List<ModelList> linkMenuPhone = mPopulator.buildContextMenu();

        assertNotNull(
                "ThinWebView context menu must contain 'Open in new tab'",
                findItemWithId(linkMenuPhone, R.id.contextmenu_open_in_new_tab));
        assertNotNull(
                "ThinWebView context menu must contain 'Open in new tab in group'",
                findItemWithId(linkMenuPhone, R.id.contextmenu_open_in_new_tab_in_group));
        assertNotNull(
                "ThinWebView context menu must contain 'Open in incognito tab'",
                findItemWithId(linkMenuPhone, R.id.contextmenu_open_in_incognito_tab));
        assertNull(
                "ThinWebView context menu must not contain 'Open in incognito window'",
                findItemWithId(linkMenuPhone, R.id.contextmenu_open_in_incognito_window));
        assertNotNull(
                "ThinWebView context menu must contain 'Save link as'",
                findItemWithId(linkMenuPhone, R.id.contextmenu_save_link_as));

        // 2. Test when shouldOpenIncognitoAsWindow() is true.
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.THIN_WEB_VIEW, linkParams);
        List<ModelList> linkMenuTablet = mPopulator.buildContextMenu();

        if (org.chromium.chrome.browser.multiwindow.MultiWindowUtils
                .isLinkNavigationToIncognitoWindowSupported()) {
            assertNotNull(
                    "ThinWebView context menu must contain 'Open in incognito window'",
                    findItemWithId(linkMenuTablet, R.id.contextmenu_open_in_incognito_window));
        } else {
            assertNull(
                    "ThinWebView context menu must not contain 'Open in incognito window'",
                    findItemWithId(linkMenuTablet, R.id.contextmenu_open_in_incognito_window));
        }
        assertNull(
                "ThinWebView context menu must not contain 'Open in incognito tab'",
                findItemWithId(linkMenuTablet, R.id.contextmenu_open_in_incognito_tab));
    }

    /**
     * Searches through all generated menu groups to find a menu item with a specific ID.
     *
     * @param menuState The list of ModelLists generated by the populator.
     * @param itemId The ID of the menu item to find.
     * @return The {@link ListItem} if found, otherwise {@code null}.
     */
    private ListItem findItemWithId(List<ModelList> menuState, int itemId) {
        for (ModelList group : menuState) {
            int index = findItemIndex(group, itemId);
            if (index != -1) {
                return group.get(index);
            }
        }
        return null;
    }

    private int findItemIndex(ModelList group, int itemId) {
        for (int i = 0; i < group.size(); i++) {
            ListItem item = group.get(i);
            if (item.type == MENU_ITEM
                    || item.type == ContextMenuItemType.CONTEXT_MENU_ITEM_WITH_ICON_BUTTON) {
                if (item.model.get(MENU_ITEM_ID) == itemId) {
                    return i;
                }
            }
        }
        return -1;
    }

    private CustomContentAction createSimpleContentAction(int actionId) {
        PendingIntent mockPendingIntent =
                PendingIntent.getBroadcast(
                        ContextUtils.getApplicationContext(),
                        0,
                        new Intent(),
                        PendingIntent.FLAG_IMMUTABLE);
        CustomContentAction action =
                new CustomContentAction.Builder(
                                actionId,
                                "Custom Link Action",
                                mockPendingIntent,
                                CustomTabsIntent.CONTENT_TARGET_TYPE_LINK)
                        .build();

        return action;
    }

    /**
     * Searches through all generated menu groups to find a menu item with a specific title.
     *
     * @param menuState The list of ModelLists generated by the populator.
     * @param title The title of the menu item to find.
     * @return The {@link ListItem} if found, otherwise {@code null}.
     */
    private ListItem findItemWithTitle(List<ModelList> menuState, String title) {
        for (ModelList group : menuState) {
            for (ListItem item : group) {
                if (item.type == MENU_ITEM) {
                    if (title.equals(item.model.get(TITLE))) {
                        return item;
                    }
                }
            }
        }
        return null;
    }

    /**
     * Adds an item to the baseItems if the given condition is true.
     *
     * @param condition The condition to check for whether to add the item or not.
     * @param baseItems The base list of items to add to.
     * @param additionalItem The additional item to add.
     * @param index The index to add the additional item at.
     * @return An array of items that has the additional item added if the condition is true.
     */
    private int[] addItemIf(boolean condition, int[] baseItems, int additionalItem, int index) {
        if (!condition) return baseItems;
        int[] items = new int[baseItems.length + 1];
        System.arraycopy(baseItems, 0, items, 0, index);
        items[index] = additionalItem;
        System.arraycopy(baseItems, index, items, index + 1, baseItems.length - index);
        return items;
    }

    private ContextMenuParams getLinkParams(String url) {
        return new ContextMenuParams(
                null,
                mMenuModelBridge,
                ContextMenuDataMediaType.NONE,
                ContextMenuDataMediaFlags.MEDIA_NONE,
                new GURL(PAGE_URL),
                new GURL(url),
                LINK_TEXT,
                GURL.emptyGURL(),
                GURL.emptyGURL(),
                "",
                null,
                false,
                0,
                0,
                MenuSourceType.TOUCH,
                false,
                /* openedFromInterestFor= */ false,
                /* additionalNavigationParams= */ null);
    }

    private ContextMenuParams getImageParams() {
        return new ContextMenuParams(
                null,
                mMenuModelBridge,
                ContextMenuDataMediaType.IMAGE,
                ContextMenuDataMediaFlags.MEDIA_NONE,
                new GURL(PAGE_URL),
                GURL.emptyGURL(),
                "",
                GURL.emptyGURL(),
                new GURL("http://www.blah.com/image.jpg"),
                "IMAGE!",
                null,
                true,
                0,
                0,
                MenuSourceType.TOUCH,
                false,
                /* openedFromInterestFor= */ false,
                /* additionalNavigationParams= */ null);
    }

    private ContextMenuParams getKeyboardPageParams() {
        return new ContextMenuParams(
                null,
                mMenuModelBridge,
                ContextMenuDataMediaType.NONE,
                ContextMenuDataMediaFlags.MEDIA_NONE,
                new GURL(PAGE_URL),
                GURL.emptyGURL(),
                "",
                GURL.emptyGURL(),
                GURL.emptyGURL(),
                "",
                null,
                false,
                0,
                0,
                MenuSourceType.KEYBOARD,
                false,
                false,
                /* additionalNavigationParams= */ null);
    }

    @Test
    @SmallTest
    @EnableFeatures(ChromeFeatureList.ENABLE_DOWNLOAD_SAVE_AS_CONTEXT_MENU)
    public void testSaveAsContextMenuStrings() {
        DeviceInfo.setIsDesktopForTesting(true);
        Context context = ContextUtils.getApplicationContext();

        // Verify that getTitle() returns the "Save... as..." strings
        assertEquals(
                context.getString(R.string.contextmenu_save_image_as),
                ChromeContextMenuItem.getTitle(
                                context, mProfile, ChromeContextMenuItem.Item.SAVE_IMAGE, false)
                        .toString());
        assertEquals(
                context.getString(R.string.contextmenu_save_page_as),
                ChromeContextMenuItem.getTitle(
                                context, mProfile, ChromeContextMenuItem.Item.SAVE_PAGE, false)
                        .toString());
        assertEquals(
                context.getString(R.string.contextmenu_save_link_as),
                ChromeContextMenuItem.getTitle(
                                context, mProfile, ChromeContextMenuItem.Item.SAVE_LINK_AS, false)
                        .toString());
        assertEquals(
                context.getString(R.string.contextmenu_save_video_as),
                ChromeContextMenuItem.getTitle(
                                context, mProfile, ChromeContextMenuItem.Item.SAVE_VIDEO, false)
                        .toString());
        assertEquals(
                context.getString(R.string.contextmenu_save_video_frame_as),
                ChromeContextMenuItem.getTitle(
                                context,
                                mProfile,
                                ChromeContextMenuItem.Item.DOWNLOAD_VIDEO_FRAME,
                                false)
                        .toString());
    }

    @Test
    @SmallTest
    @DisableFeatures(ChromeFeatureList.ENABLE_DOWNLOAD_SAVE_AS_CONTEXT_MENU)
    public void testSaveAsContextMenuStrings_Disabled() {
        Context context = ContextUtils.getApplicationContext();

        assertEquals(
                context.getString(R.string.contextmenu_save_image),
                ChromeContextMenuItem.getTitle(
                                context, mProfile, ChromeContextMenuItem.Item.SAVE_IMAGE, false)
                        .toString());
        assertEquals(
                context.getString(R.string.contextmenu_save_page),
                ChromeContextMenuItem.getTitle(
                                context, mProfile, ChromeContextMenuItem.Item.SAVE_PAGE, false)
                        .toString());
        assertEquals(
                context.getString(R.string.contextmenu_save_link),
                ChromeContextMenuItem.getTitle(
                                context, mProfile, ChromeContextMenuItem.Item.SAVE_LINK_AS, false)
                        .toString());
        assertEquals(
                context.getString(R.string.contextmenu_save_video),
                ChromeContextMenuItem.getTitle(
                                context, mProfile, ChromeContextMenuItem.Item.SAVE_VIDEO, false)
                        .toString());
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures(BlinkFeatures.ANDROID_KEYBOARD_CONTEXT_MENU)
    public void testShouldShowEmptySpaceContextMenu_KeyboardEnabled() {
        initializePopulator(
                ChromeContextMenuPopulator.ContextMenuMode.NORMAL, getKeyboardPageParams());
        doCallRealMethod().when(mPopulator).shouldShowEmptySpaceContextMenu();
        assertTrue(mPopulator.shouldShowEmptySpaceContextMenu());
    }

    @Test
    @SmallTest
    @UiThreadTest
    @DisableFeatures(BlinkFeatures.ANDROID_KEYBOARD_CONTEXT_MENU)
    public void testShouldShowEmptySpaceContextMenu_KeyboardDisabled() {
        initializePopulator(
                ChromeContextMenuPopulator.ContextMenuMode.NORMAL, getKeyboardPageParams());
        doCallRealMethod().when(mPopulator).shouldShowEmptySpaceContextMenu();
        assertFalse(mPopulator.shouldShowEmptySpaceContextMenu());
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures({ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU, ChromeFeatureList.TAB_BOTTOM_SHEET})
    @DisableFeatures(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL)
    public void testAskGeminiForLinkEligibleWhenFlagEnabled() {
        // Bottom sheet (mobile) presentation: side panel disabled.
        GlicEnabling.setEnabledForTesting(true);
        ContextMenuParams params = getHttpLinkParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        if (!DeviceInfo.isAutomotive()) {
            assertTrue(mPopulator.shouldShowAskGeminiForLink());
        }
    }

    @Test
    @SmallTest
    @UiThreadTest
    @DisableFeatures(ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU)
    public void testAskGeminiForLinkIneligibleWhenFlagDisabled() {
        GlicEnabling.setEnabledForTesting(true);
        ContextMenuParams params = getHttpLinkParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        assertFalse(mPopulator.shouldShowAskGeminiForLink());
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures(ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU)
    @DisableFeatures({
        ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL,
        ChromeFeatureList.TAB_BOTTOM_SHEET
    })
    public void testAskGeminiForLinkIneligibleWhenBottomSheetDisabled() {
        // Neither side panel (desktop Android) nor bottom sheet (mobile) available.
        GlicEnabling.setEnabledForTesting(true);
        ContextMenuParams params = getHttpLinkParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        assertFalse(mPopulator.shouldShowAskGeminiForLink());
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures({
        ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU,
        ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL
    })
    public void testAskGeminiForLinkEligibleOnDesktopSidePanel() {
        // Side panel (desktop Android) presentation.
        DeviceInfo.setIsDesktopForTesting(true);
        GlicEnabling.setEnabledForTesting(true);
        ContextMenuParams params = getHttpLinkParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        if (!DeviceInfo.isAutomotive()) {
            assertTrue(mPopulator.shouldShowAskGeminiForLink());
        }
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures(ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU)
    @DisableFeatures(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL)
    public void testAskGeminiForLinkIneligibleForNonHttpOrHttpsSchemes() {
        GlicEnabling.setEnabledForTesting(true);
        String[] nonHttpUrls = {
            "chrome://settings",
            "file:///sdcard/Download",
            "mailto:test@example.com",
            "tel:1234567890",
            "javascript:alert(1)"
        };
        for (String url : nonHttpUrls) {
            initializePopulator(
                    ChromeContextMenuPopulator.ContextMenuMode.NORMAL, getLinkParamsWithUrl(url));
            assertFalse(
                    "Should not show Ask Gemini for non-HTTP/HTTPS scheme: " + url,
                    mPopulator.shouldShowAskGeminiForLink());
        }
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures({ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU, ChromeFeatureList.TAB_BOTTOM_SHEET})
    public void testBuildContextMenu_askGeminiLink_defaultPosition() {
        setAllMandatoryFlowsComplete();
        GlicEnabling.setEnabledForTesting(true);
        ContextMenuParams params = getHttpLinkParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        ModelList linkGroup = mPopulator.buildContextMenu().get(0);
        int askGeminiIndex = findItemIndex(linkGroup, R.id.contextmenu_ask_gemini);
        int copyLinkAddressIndex = findItemIndex(linkGroup, R.id.contextmenu_copy_link_address);
        assertTrue(askGeminiIndex > 0);
        assertEquals(copyLinkAddressIndex - 1, askGeminiIndex);
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures({
        ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU + ":link_menu_position/after_copy",
        ChromeFeatureList.TAB_BOTTOM_SHEET
    })
    public void testBuildContextMenu_askGeminiLink_afterCopyPosition() {
        setAllMandatoryFlowsComplete();
        GlicEnabling.setEnabledForTesting(true);
        ContextMenuParams params = getHttpLinkParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        ModelList linkGroup = mPopulator.buildContextMenu().get(0);
        int askGeminiIndex = findItemIndex(linkGroup, R.id.contextmenu_ask_gemini);
        int copyLinkTextIndex = findItemIndex(linkGroup, R.id.contextmenu_copy_link_text);
        int saveLinkIndex = findItemIndex(linkGroup, R.id.contextmenu_save_link_as);
        assertEquals(copyLinkTextIndex + 1, askGeminiIndex);
        assertEquals(saveLinkIndex - 1, askGeminiIndex);
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures({
        ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU + ":link_menu_position/bottom",
        ChromeFeatureList.TAB_BOTTOM_SHEET
    })
    public void testBuildContextMenu_askGeminiLink_bottomPosition() {
        setAllMandatoryFlowsComplete();
        GlicEnabling.setEnabledForTesting(true);
        ContextMenuParams params = getHttpLinkParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        ModelList linkGroup = mPopulator.buildContextMenu().get(0);
        int askGeminiIndex = findItemIndex(linkGroup, R.id.contextmenu_ask_gemini);
        int shareLinkIndex = findItemIndex(linkGroup, R.id.contextmenu_share_link);
        assertEquals(linkGroup.size() - 1, askGeminiIndex);
        assertEquals(shareLinkIndex + 1, askGeminiIndex);
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures({
        ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU + ":show_on_page/true",
        ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL
    })
    public void testAskGeminiForPageEligibleOnDesktopSidePanel() {
        // Side panel (desktop Android) presentation with the page param on.
        DeviceInfo.setIsDesktopForTesting(true);
        GlicEnabling.setEnabledForTesting(true);
        ContextMenuParams params = getPageParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        if (!DeviceInfo.isAutomotive()) {
            assertTrue(mPopulator.shouldShowAskGeminiForPage());
        }
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures(ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU + ":show_on_page/true")
    @DisableFeatures(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL)
    public void testAskGeminiForPageIneligibleOnMobile() {
        // Page entry is desktop-Android (side panel) only.
        GlicEnabling.setEnabledForTesting(true);
        ContextMenuParams params = getPageParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        assertFalse(mPopulator.shouldShowAskGeminiForPage());
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures({
        ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU,
        ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL
    })
    public void testAskGeminiForPageIneligibleWhenPageParamDisabled() {
        // Feature on but show_on_page defaults to false.
        GlicEnabling.setEnabledForTesting(true);
        ContextMenuParams params = getPageParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        assertFalse(mPopulator.shouldShowAskGeminiForPage());
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures({
        ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU + ":show_on_image_mobile/true",
        ChromeFeatureList.TAB_BOTTOM_SHEET
    })
    public void testAskGeminiForImageEligibleWhenFlagAndParamEnabled() {
        GlicEnabling.setEnabledForTesting(true);
        ContextMenuParams params = getImageParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        if (!DeviceInfo.isAutomotive()) {
            assertTrue(mPopulator.shouldShowAskGeminiForImage());
        }
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures({
        ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU + ":show_on_image_mobile/true",
        ChromeFeatureList.TAB_BOTTOM_SHEET
    })
    public void testAskGeminiForImageIneligibleWhenShareImageDisabled() {
        GlicEnabling.setEnabledForTesting(true);
        GlicEnabling.setShareImageEnabledForTesting(false);
        ContextMenuParams params = getImageParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        assertFalse(mPopulator.shouldShowAskGeminiForImage());
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures({
        ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU,
        ChromeFeatureList.TAB_BOTTOM_SHEET
    })
    public void testAskGeminiForImageIneligibleWhenParamDisabled() {
        // Feature on but show_on_image_mobile defaults to false.
        GlicEnabling.setEnabledForTesting(true);
        ContextMenuParams params = getImageParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        assertFalse(mPopulator.shouldShowAskGeminiForImage());
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures({
        ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU + ":show_on_image_mobile/true",
        ChromeFeatureList.TAB_BOTTOM_SHEET
    })
    public void testAskGeminiForImageIneligibleWhenIncognito() {
        GlicEnabling.setEnabledForTesting(true);
        when(mItemDelegate.isIncognito()).thenReturn(true);
        when(mProfile.isOffTheRecord()).thenReturn(true);
        ContextMenuParams params = getImageParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        assertFalse(mPopulator.shouldShowAskGeminiForImage());
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures({
        ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU + ":show_on_image_mobile/true",
        ChromeFeatureList.TAB_BOTTOM_SHEET
    })
    public void testAskGeminiForImageIneligibleOnAutomotive() {
        mAutomotiveRule.setIsAutomotive(true);
        GlicEnabling.setEnabledForTesting(true);
        ContextMenuParams params = getImageParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        assertFalse(mPopulator.shouldShowAskGeminiForImage());
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures({
        ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU + ":show_on_image_mobile/true",
        ChromeFeatureList.TAB_BOTTOM_SHEET
    })
    public void testBuildContextMenu_askGeminiImageIncludedWhenEnabled() {
        setAllMandatoryFlowsComplete();
        GlicEnabling.setEnabledForTesting(true);
        ContextMenuParams params = getImageParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        List<ModelList> menuState = mPopulator.buildContextMenu();
        if (!DeviceInfo.isAutomotive()) {
            assertNotNull(findItemWithId(menuState, R.id.contextmenu_ask_gemini_image));
        }
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures({
        ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU + ":show_on_image_mobile/true",
        ChromeFeatureList.TAB_BOTTOM_SHEET
    })
    public void testBuildContextMenu_askGeminiImageOmittedWhenDisabled() {
        setAllMandatoryFlowsComplete();
        GlicEnabling.setEnabledForTesting(true);
        GlicEnabling.setShareImageEnabledForTesting(false);
        ContextMenuParams params = getImageParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        List<ModelList> menuState = mPopulator.buildContextMenu();
        assertNull(findItemWithId(menuState, R.id.contextmenu_ask_gemini_image));
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures({
        ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU + ":show_on_image_mobile/true",
        ChromeFeatureList.TAB_BOTTOM_SHEET
    })
    public void testOnItemSelected_askGemini_image() {
        GlicKeyedServiceFactory.setForTesting(mGlicKeyedService);
        GlicEnabling.setEnabledForTesting(true);
        ContextMenuParams params = getImageParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        when(mNativeDelegate.getRenderFrameHost()).thenReturn(mRenderFrameHost);

        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "ContextMenu.SelectedOptionAndroid.Image",
                                ChromeContextMenuPopulator.ContextMenuUma.Action.ASK_GEMINI_IMAGE)
                        .expectIntRecord(
                                "Glic.EntryPoint.Click.Other", GlicInvocationSource.SHARED_IMAGE)
                        .expectIntRecord(
                                "Glic.Consumer.EntryPoint.Click.Other",
                                GlicInvocationSource.SHARED_IMAGE)
                        .expectNoRecords("Glic.Enterprise.EntryPoint.Click.Other")
                        .build();

        mPopulator.onItemSelected(R.id.contextmenu_ask_gemini_image);

        verify(mGlicKeyedService)
                .shareContextImage(eq(mTab), eq(mRenderFrameHost), eq(params.getSrcUrl()));
        watcher.assertExpected();
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures({ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU, ChromeFeatureList.TAB_BOTTOM_SHEET})
    public void testOnItemSelected_askGemini_link() {
        GlicKeyedServiceFactory.setForTesting(mGlicKeyedService);
        GlicEnabling.setEnabledForTesting(true);
        ContextMenuParams params = getHttpLinkParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);

        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Glic.EntryPoint.Click.Other",
                                GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_LINK)
                        .expectIntRecord(
                                "Glic.Consumer.EntryPoint.Click.Other",
                                GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_LINK)
                        .expectNoRecords("Glic.Enterprise.EntryPoint.Click.Other")
                        .build();

        mPopulator.onItemSelected(R.id.contextmenu_ask_gemini);

        verify(mGlicKeyedService)
                .invoke(eq(mTab), eq(GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_LINK));
        watcher.assertExpected();
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures({
        ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU + ":show_on_page/true",
        ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL
    })
    public void testOnItemSelected_askGemini_page() {
        GlicKeyedServiceFactory.setForTesting(mGlicKeyedService);
        GlicEnabling.setEnabledForTesting(true);
        ContextMenuParams params = getPageParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);

        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Glic.EntryPoint.Click.Other",
                                GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_PAGE)
                        .expectIntRecord(
                                "Glic.Consumer.EntryPoint.Click.Other",
                                GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_PAGE)
                        .expectNoRecords("Glic.Enterprise.EntryPoint.Click.Other")
                        .build();

        mPopulator.onItemSelected(R.id.contextmenu_ask_gemini);

        verify(mGlicKeyedService)
                .invoke(eq(mTab), eq(GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_PAGE));
        watcher.assertExpected();
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures({ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU, ChromeFeatureList.TAB_BOTTOM_SHEET})
    public void testOnMenuClosed_askGeminiLinkIgnored_recordsShownAndIgnored() {
        setAllMandatoryFlowsComplete();
        GlicKeyedServiceFactory.setForTesting(mGlicKeyedService);
        GlicEnabling.setEnabledForTesting(true);
        ContextMenuParams params = getHttpLinkParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        mPopulator.buildContextMenu();

        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Glic.WebContentsContextMenu.Link", 0)
                        .expectNoRecords("Glic.WebContentsContextMenu.Page")
                        .expectNoRecords("Glic.WebContentsContextMenu.Image")
                        .build();

        mPopulator.onMenuClosed();

        watcher.assertExpected();
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures({
        ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU + ":show_on_page/true",
        ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL
    })
    public void testOnMenuClosed_askGeminiPageClicked_recordsExecuted() {
        setAllMandatoryFlowsComplete();
        GlicKeyedServiceFactory.setForTesting(mGlicKeyedService);
        DeviceInfo.setIsDesktopForTesting(true);
        GlicEnabling.setEnabledForTesting(true);
        ContextMenuParams params = getPageParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        mPopulator.buildContextMenu();

        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Glic.WebContentsContextMenu.Page", 1)
                        .expectNoRecords("Glic.WebContentsContextMenu.Link")
                        .expectNoRecords("Glic.WebContentsContextMenu.Image")
                        .build();

        mPopulator.onItemSelected(R.id.contextmenu_ask_gemini);
        mPopulator.onMenuClosed();

        watcher.assertExpected();
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures({
        ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU + ":show_on_image_mobile/true",
        ChromeFeatureList.TAB_BOTTOM_SHEET
    })
    public void testOnMenuClosed_imageLinkImageClicked_recordsLinkIgnoredAndImageExecuted() {
        setAllMandatoryFlowsComplete();
        GlicKeyedServiceFactory.setForTesting(mGlicKeyedService);
        GlicEnabling.setEnabledForTesting(true);
        ContextMenuParams params = getImageLinkParams();
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        when(mNativeDelegate.getRenderFrameHost()).thenReturn(mRenderFrameHost);
        mPopulator.buildContextMenu();

        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Glic.WebContentsContextMenu.Image", 1)
                        .expectIntRecord("Glic.WebContentsContextMenu.Link", 0)
                        .expectNoRecords("Glic.WebContentsContextMenu.Page")
                        .build();

        mPopulator.onItemSelected(R.id.contextmenu_ask_gemini_image);
        mPopulator.onMenuClosed();

        watcher.assertExpected();
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @UiThreadTest
    @EnableFeatures(ChromeFeatureList.ANDROID_KEYBOARD_SHORTCUT_HINTS)
    public void testPage_ShortcutTextPopulatedWhenEnabled() {
        DeviceInput.setSupportsAlphabeticKeyboardForTesting(true);
        setAllMandatoryFlowsComplete();
        when(mKeyboardShortcutsJniMock.getShortcutTextForCommandId(ChromeCommandIds.BACK))
                .thenReturn("Alt+LeftArrow");
        when(mKeyboardShortcutsJniMock.getShortcutTextForCommandId(ChromeCommandIds.RELOAD))
                .thenReturn("Ctrl+R");
        ContextMenuParams params = getPageParams();

        initializePopulator(
                ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params, true, true, true);
        List<ModelList> menuState = mPopulator.buildContextMenu();

        assertEquals(
                "Alt+LeftArrow",
                findItemWithId(menuState, R.id.contextmenu_back)
                        .model
                        .get(ListMenuItemProperties.SHORTCUT_TEXT));
        assertEquals(
                "Ctrl+R",
                findItemWithId(menuState, R.id.contextmenu_reload)
                        .model
                        .get(ListMenuItemProperties.SHORTCUT_TEXT));
        assertNull(
                findItemWithId(menuState, R.id.contextmenu_inspect_element)
                        .model
                        .get(ListMenuItemProperties.SHORTCUT_TEXT));
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @UiThreadTest
    @EnableFeatures(ChromeFeatureList.ANDROID_KEYBOARD_SHORTCUT_HINTS)
    public void testSelectionDropdown_ShortcutTextPopulatedWhenEnabled() {
        DeviceInput.setSupportsAlphabeticKeyboardForTesting(true);
        when(mKeyboardShortcutsJniMock.getShortcutTextForCommandId(ChromeCommandIds.COPY))
                .thenReturn("Ctrl+C");
        when(mKeyboardShortcutsJniMock.getShortcutTextForCommandId(
                        ChromeCommandIds.CONTENT_CONTEXT_PASTE_AND_MATCH_STYLE))
                .thenReturn("Ctrl+Shift+V");
        ChromeSelectionDropdownMenuDelegate delegate =
                new ChromeSelectionDropdownMenuDelegate(ContextUtils.getApplicationContext());

        assertEquals(
                "Ctrl+C", getSelectionItemShortcutText(delegate, R.id.select_action_menu_copy));
        assertEquals(
                "Ctrl+Shift+V",
                getSelectionItemShortcutText(delegate, android.R.id.pasteAsPlainText));
        assertNull(getSelectionItemShortcutText(delegate, R.id.select_action_menu_share));
    }

    private static CharSequence getSelectionItemShortcutText(
            ChromeSelectionDropdownMenuDelegate delegate, int id) {
        return delegate.getMenuItem("", null, 0, id, null, true, false, true, null, 0)
                .model
                .get(ListMenuItemProperties.SHORTCUT_TEXT);
    }

    private ContextMenuParams createCanvasParams(
            int sourceType, String linkUrl, boolean hasImageContents) {
        return new ContextMenuParams(
                null,
                mMenuModelBridge,
                ContextMenuDataMediaType.CANVAS,
                ContextMenuDataMediaFlags.MEDIA_NONE,
                new GURL(PAGE_URL),
                linkUrl.isEmpty() ? GURL.emptyGURL() : new GURL(linkUrl),
                linkUrl.isEmpty() ? "" : LINK_TEXT,
                linkUrl.isEmpty() ? GURL.emptyGURL() : new GURL(linkUrl),
                GURL.emptyGURL(),
                "",
                null,
                /* canSaveMedia= */ false,
                0,
                0,
                sourceType,
                /* openedFromHighlight= */ false,
                /* openedFromInterestFor= */ false,
                /* additionalNavigationParams= */ null,
                hasImageContents);
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures(BlinkFeatures.ANDROID_KEYBOARD_CONTEXT_MENU)
    public void testCanvas_MouseRightClick() {
        setAllMandatoryFlowsComplete();
        ContextMenuParams mouseParams =
                createCanvasParams(MenuSourceType.MOUSE, "", /* hasImageContents= */ true);

        int[][] expectedCanvas = {
            {
                R.id.contextmenu_copy_image,
                R.id.contextmenu_save_image,
                R.id.contextmenu_share_image,
            }
        };

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, mouseParams);
        checkMenuOptions(expectedCanvas);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.CUSTOM_TAB, mouseParams);
        checkMenuOptions(expectedCanvas);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.WEB_APP, mouseParams);
        checkMenuOptions(expectedCanvas);

        initializePopulator(
                ChromeContextMenuPopulator.ContextMenuMode.NETWORK_BOUND_TAB, mouseParams);
        checkMenuOptions(expectedCanvas);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.THIN_WEB_VIEW, mouseParams);
        checkMenuOptions(expectedCanvas);

        when(mItemDelegate.supportsSaveImage()).thenReturn(false);
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.THIN_WEB_VIEW, mouseParams);
        checkMenuOptions(new int[][] {{R.id.contextmenu_copy_image, R.id.contextmenu_share_image}});
        when(mItemDelegate.supportsSaveImage()).thenReturn(true);

        // Developer menu appends Inspect Element in a second group.
        int[][] expectedCanvasWithDevMenu = {
            {
                R.id.contextmenu_copy_image,
                R.id.contextmenu_save_image,
                R.id.contextmenu_share_image,
            },
            {R.id.contextmenu_inspect_element}
        };
        initializePopulator(
                ChromeContextMenuPopulator.ContextMenuMode.NORMAL,
                mouseParams,
                /* shouldShowDeveloperMenu= */ true,
                /* shouldShowViewPageSourceMenu= */ true,
                /* supportPrint= */ true);
        checkMenuOptions(expectedCanvasWithDevMenu);

        // Keyboard context menu on <canvas> matches mouse right-click when flag is enabled.
        ContextMenuParams keyboardParams =
                createCanvasParams(MenuSourceType.KEYBOARD, "", /* hasImageContents= */ true);
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, keyboardParams);
        checkMenuOptions(expectedCanvas);

        // Linked <canvas> shows Link group first (excluding copy link text & reading list), then
        // Canvas group.
        ContextMenuParams linkedCanvasParams =
                createCanvasParams(MenuSourceType.MOUSE, LINK_URL, /* hasImageContents= */ true);
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, linkedCanvasParams);
        List<ModelList> linkedMenu = mPopulator.buildContextMenu();
        assertEquals(2, linkedMenu.size());
        assertNotNull(
                findItemWithId(List.of(linkedMenu.get(0)), R.id.contextmenu_copy_link_address));
        assertNull(findItemWithId(List.of(linkedMenu.get(0)), R.id.contextmenu_copy_link_text));
        assertNull(findItemWithId(List.of(linkedMenu.get(0)), R.id.contextmenu_read_later));
        assertEquals(3, linkedMenu.get(1).size());
        assertEquals(R.id.contextmenu_copy_image, linkedMenu.get(1).get(0).model.get(MENU_ITEM_ID));
        assertEquals(R.id.contextmenu_save_image, linkedMenu.get(1).get(1).model.get(MENU_ITEM_ID));
        assertEquals(
                R.id.contextmenu_share_image, linkedMenu.get(1).get(2).model.get(MENU_ITEM_ID));
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testCanvas_TaintedCanvasDisablesImageItems() {
        setAllMandatoryFlowsComplete();
        ContextMenuParams taintedParams =
                createCanvasParams(MenuSourceType.MOUSE, "", /* hasImageContents= */ false);

        int[][] expectedCanvas = {
            {
                R.id.contextmenu_copy_image,
                R.id.contextmenu_save_image,
                R.id.contextmenu_share_image,
            }
        };
        List<Integer> expectedDisabled =
                Arrays.asList(
                        R.id.contextmenu_copy_image,
                        R.id.contextmenu_save_image,
                        R.id.contextmenu_share_image);

        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, taintedParams);
        checkMenuOptions(expectedDisabled, expectedCanvas);

        List<ModelList> menuState = mPopulator.buildContextMenu();
        ListItem shareItem = findItemWithId(menuState, R.id.contextmenu_share_image);
        assertNotNull(shareItem);
        assertFalse(shareItem.model.get(ENABLED));
        assertNull(shareItem.model.get(ContextMenuItemWithIconButtonProperties.END_BUTTON_IMAGE));
        assertNull(
                shareItem.model.get(
                        ContextMenuItemWithIconButtonProperties.END_BUTTON_CONTENT_DESC));
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testCanvas_TouchLongPress_SuppressesCanvasMenu() {
        setAllMandatoryFlowsComplete();

        // Bare <canvas> on LONG_PRESS and TOUCH suppresses the menu even with developer menu on.
        ContextMenuParams longPressBare =
                createCanvasParams(MenuSourceType.LONG_PRESS, "", /* hasImageContents= */ true);
        initializePopulator(
                ChromeContextMenuPopulator.ContextMenuMode.NORMAL,
                longPressBare,
                /* shouldShowDeveloperMenu= */ true,
                /* shouldShowViewPageSourceMenu= */ true,
                /* supportPrint= */ true);
        assertTrue(mPopulator.buildContextMenu().isEmpty());

        ContextMenuParams touchBare =
                createCanvasParams(MenuSourceType.TOUCH, "", /* hasImageContents= */ true);
        initializePopulator(
                ChromeContextMenuPopulator.ContextMenuMode.NORMAL,
                touchBare,
                /* shouldShowDeveloperMenu= */ true,
                /* shouldShowViewPageSourceMenu= */ true,
                /* supportPrint= */ true);
        assertTrue(mPopulator.buildContextMenu().isEmpty());

        // Linked <canvas> on LONG_PRESS shows only Link group (plus developer group if enabled).
        ContextMenuParams longPressLinked =
                createCanvasParams(
                        MenuSourceType.LONG_PRESS, LINK_URL, /* hasImageContents= */ true);
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, longPressLinked);
        List<ModelList> linkedMenuNoDev = mPopulator.buildContextMenu();
        assertEquals(1, linkedMenuNoDev.size());
        assertNotNull(findItemWithId(linkedMenuNoDev, R.id.contextmenu_copy_link_address));
        assertNull(findItemWithId(linkedMenuNoDev, R.id.contextmenu_copy_image));

        initializePopulator(
                ChromeContextMenuPopulator.ContextMenuMode.NORMAL,
                longPressLinked,
                /* shouldShowDeveloperMenu= */ true,
                /* shouldShowViewPageSourceMenu= */ true,
                /* supportPrint= */ true);
        List<ModelList> linkedMenuWithDev = mPopulator.buildContextMenu();
        assertEquals(2, linkedMenuWithDev.size());
        assertNull(findItemWithId(linkedMenuWithDev, R.id.contextmenu_copy_image));
        assertEquals(1, linkedMenuWithDev.get(1).size());
        assertEquals(
                R.id.contextmenu_inspect_element,
                linkedMenuWithDev.get(1).get(0).model.get(MENU_ITEM_ID));
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testCanvas_ActionsUsePngAndStartDownload() {
        ContextMenuParams params =
                createCanvasParams(MenuSourceType.MOUSE, "", /* hasImageContents= */ true);
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        when(mItemDelegate.startDownload(eq(GURL.emptyGURL()), eq(false))).thenReturn(true);

        mPopulator.onItemSelected(R.id.contextmenu_copy_image);
        verify(mNativeDelegate, Mockito.times(1))
                .retrieveImageForShare(eq(ContextMenuImageFormat.PNG), any());

        mPopulator.onItemSelected(R.id.contextmenu_share_image);
        verify(mNativeDelegate, Mockito.times(2))
                .retrieveImageForShare(eq(ContextMenuImageFormat.PNG), any());

        mPopulator.onItemSelected(R.id.contextmenu_direct_share_image);
        verify(mNativeDelegate, Mockito.times(3))
                .retrieveImageForShare(eq(ContextMenuImageFormat.PNG), any());
        verify(mNativeDelegate, never())
                .retrieveImageForShare(eq(ContextMenuImageFormat.ORIGINAL), any());

        mPopulator.onItemSelected(R.id.contextmenu_save_image);
        verify(mItemDelegate).startDownload(eq(GURL.emptyGURL()), eq(false));
        verify(mNativeDelegate).startDownload(eq(GURL.emptyGURL()), eq(true));
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testMailtoWithoutRecipientOmitsCopy() {
        setAllMandatoryFlowsComplete();
        when(mItemDelegate.supportsSendEmailMessage()).thenReturn(true);
        when(mItemDelegate.supportsAddToContacts()).thenReturn(true);
        when(mItemDelegate.getWebContents()).thenReturn(mWebContents);
        when(mWebContents.getMainFrame()).thenReturn(mRenderFrameHost);

        ContextMenuParams emptyMailtoParams = getLinkParams("mailto:?subject=Hello");
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, emptyMailtoParams);
        doNothing().when(mPopulator).recordContextMenuSelection(anyInt());
        List<ModelList> mailtoMenu = mPopulator.buildContextMenu();
        assertNotNull(findItemWithId(mailtoMenu, R.id.contextmenu_send_message));
        assertNull(findItemWithId(mailtoMenu, R.id.contextmenu_add_to_contacts));
        assertNull(findItemWithId(mailtoMenu, R.id.contextmenu_copy));

        mPopulator.onItemSelected(R.id.contextmenu_copy);
        verify(mDataProtectionBridgeMock, never())
                .verifyCopyTextIsAllowedByPolicy(any(), any(), any());
        verify(mItemDelegate, never()).onSaveToClipboard(any(), anyInt());
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testOpenInSplitView_shownOnlyWhenSupported() {
        setAllMandatoryFlowsComplete();
        ContextMenuParams params = getHttpLinkParams();
        when(mItemDelegate.supportsOpenInSplitView()).thenReturn(false);
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        assertNull(
                findItemWithId(mPopulator.buildContextMenu(), R.id.contextmenu_open_in_split_view));

        when(mItemDelegate.supportsOpenInSplitView()).thenReturn(true);
        initializePopulator(ChromeContextMenuPopulator.ContextMenuMode.NORMAL, params);
        assertNotNull(
                findItemWithId(mPopulator.buildContextMenu(), R.id.contextmenu_open_in_split_view));
    }
}
