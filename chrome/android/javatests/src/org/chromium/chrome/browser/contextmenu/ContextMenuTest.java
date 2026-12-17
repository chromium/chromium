// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.contextmenu;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.action.ViewActions.click;
import static androidx.test.espresso.matcher.RootMatchers.isDialog;
import static androidx.test.espresso.matcher.ViewMatchers.assertThat;
import static androidx.test.espresso.matcher.ViewMatchers.withId;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyString;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.ui.listmenu.ListMenuItemProperties.MENU_ITEM_ID;
import static org.chromium.ui.listmenu.ListMenuItemProperties.TITLE;

import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.graphics.Point;
import android.graphics.Rect;
import android.os.Build.VERSION;
import android.os.Build.VERSION_CODES;
import android.text.TextUtils;
import android.util.Base64;
import android.view.KeyEvent;
import android.view.View;
import android.view.WindowInsets;

import androidx.core.graphics.Insets;
import androidx.core.view.WindowInsetsCompat;
import androidx.test.filters.LargeTest;
import androidx.test.filters.MediumTest;
import androidx.test.filters.SmallTest;
import androidx.test.platform.app.InstrumentationRegistry;

import org.hamcrest.Matchers;
import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.RuleChain;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.stubbing.Answer;

import org.chromium.base.Callback;
import org.chromium.base.DeviceInfo;
import org.chromium.base.ServiceLoaderUtil;
import org.chromium.base.ThreadUtils;
import org.chromium.base.TriState;
import org.chromium.base.supplier.SupplierUtils;
import org.chromium.base.test.transit.Triggers;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.CloseableOnMainThread;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.Manual;
import org.chromium.base.test.util.RequiresRestart;
import org.chromium.base.test.util.Restriction;
import org.chromium.blink_public.common.ContextMenuDataMediaFlags;
import org.chromium.blink_public.common.ContextMenuDataMediaType;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.compositor.layouts.LayoutManagerImpl;
import org.chromium.chrome.browser.download.DownloadTestRule;
import org.chromium.chrome.browser.download.DownloadUtils;
import org.chromium.chrome.browser.enterprise.util.DataProtectionBridge;
import org.chromium.chrome.browser.ephemeraltab.EphemeralTabCoordinator;
import org.chromium.chrome.browser.firstrun.FirstRunStatus;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.gsa.GSAUtils;
import org.chromium.chrome.browser.media.PictureInPicture;
import org.chromium.chrome.browser.printing.PrintingDelegate;
import org.chromium.chrome.browser.share.ChromeShareExtras;
import org.chromium.chrome.browser.share.ShareDelegate;
import org.chromium.chrome.browser.share.ShareDelegate.ShareOrigin;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabContextMenuItemDelegate;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabUtils;
import org.chromium.chrome.browser.tabmodel.SupportedProfileType;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorTabModelObserver;
import org.chromium.chrome.browser.ui.android.split_view.SplitViewEnabledFn;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.util.ChromeTabUtils;
import org.chromium.chrome.test.util.browser.contextmenu.ContextMenuUtils;
import org.chromium.components.browser_ui.modaldialog.ModalDialogView;
import org.chromium.components.browser_ui.share.ShareParams;
import org.chromium.components.browser_ui.widget.ContextMenuDialog;
import org.chromium.components.embedder_support.contextmenu.ContextMenuParams;
import org.chromium.components.embedder_support.contextmenu.ContextMenuPopulatorFactory;
import org.chromium.components.policy.test.annotations.Policies;
import org.chromium.content_public.browser.ContentFeatureList;
import org.chromium.content_public.browser.ContentFeatureMap;
import org.chromium.content_public.browser.test.util.DOMUtils;
import org.chromium.content_public.browser.test.util.TestTouchUtils;
import org.chromium.content_public.common.ContentFeatures;
import org.chromium.net.test.EmbeddedTestServer;
import org.chromium.ui.base.Clipboard;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.DeviceInput;
import org.chromium.ui.base.UiAndroidFeatures;
import org.chromium.ui.hierarchicalmenu.FlyoutController;
import org.chromium.ui.listmenu.MenuModelBridge;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modelutil.MVCListAdapter;
import org.chromium.ui.mojom.MenuSourceType;
import org.chromium.url.GURL;

import java.io.IOException;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.concurrent.TimeoutException;
import java.util.concurrent.atomic.AtomicReference;

/** Instrumentation tests for the context menu. */
@RunWith(ChromeJUnit4ClassRunner.class)
@CommandLineFlags.Add({ChromeSwitches.GOOGLE_BASE_URL + "=http://example.com/"})
@DisableFeatures({
    ContentFeatures.ANDROID_DESKTOP_ZOOM_SCALING,
    // Keep the exhaustive menu-structure assertions deterministic. The "Ask Gemini"
    // entry is covered by ChromeContextMenuPopulatorTest and
    // testContextMenuAddsAskGeminiForLink below.
    ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU,
})
@Batch(Batch.PER_CLASS)
@DisableIf.Device(DeviceFormFactor.DESKTOP_FREEFORM) // crbug.com/511288174
public class ContextMenuTest {

    @Mock private TabContextMenuItemDelegate mItemDelegate;
    @Mock private ShareDelegate mShareDelegate;
    @Mock private PrintingDelegate mPrintingDelegate;
    @Mock private DataProtectionBridge.Natives mDataProtectionBridgeMock;
    @Mock private MenuModelBridge mMenuModelBridge;

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    public final AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.fastAutoResetCtaActivityRule();
    public final DownloadTestRule mDownloadTestRule = new DownloadTestRule();

    @Rule
    public final RuleChain mRuleChain =
            RuleChain.outerRule(mActivityTestRule).around(mDownloadTestRule);

    private static final String TEST_PATH =
            "/chrome/test/data/android/contextmenu/context_menu_test.html";
    // LINT.IfChange(PageScaleFactor)
    // The initial-scale defined in the test html file meta. The setUp function
    // will check that the page scale factor has been updated to this value.
    // This ensures the long press/ right click is simulated at the correct
    // coordinates of the specified element. See crbug.com/432281754.
    private static final float PAGE_SCALE_FACTOR = 1.0f;
    // LINT.ThenChange(//chrome/test/data/android/contextmenu/context_menu_test.html:PageScaleFactor)

    private EmbeddedTestServer mTestServer;
    private String mTestUrl;

    private ContextMenuCoordinator mMenuCoordinator;
    private TabModelSelectorTabModelObserver mTabModelSelectorObserver;

    private static final String FILENAME_GIF = "download.gif";
    private static final String FILENAME_PNG = "test_image.png";
    private static final String FILENAME_WEBM = "test.webm";
    private static final String TEST_GIF_IMAGE_FILE_EXTENSION = ".gif";
    private static final String TEST_JPG_IMAGE_FILE_EXTENSION = ".jpg";

    private static final String[] TEST_FILES =
            new String[] {FILENAME_GIF, FILENAME_PNG, FILENAME_WEBM};
    // Minimal 1x1 transparent GIF89a image so Android's clipboard preview can decode it.
    private static final byte[] TEST_GIF_IMAGE_BYTES =
            Base64.decode(
                    "R0lGODlhAQABAIAAAAAAAP///yH5BAEAAAAALAAAAAABAAEAAAIBRAA7", Base64.DEFAULT);

    private static final Answer<Object> sCopyIsAllowedByPolicy =
            (invocation) -> {
                Callback<Boolean> callback = invocation.getArgument(2);
                callback.onResult(true);
                return null;
            };
    private static final Answer<Object> sCopyIsNotAllowedByPolicy =
            (invocation) -> {
                Callback<Boolean> callback = invocation.getArgument(2);
                callback.onResult(false);
                return null;
            };

    @Before
    public void setUp() {
        ThreadUtils.runOnUiThreadBlocking(() -> FirstRunStatus.setFirstRunFlowComplete(true));
        // Tabs get their PrintingDelegate when they are created, so install the mock first.
        ServiceLoaderUtil.setInstanceForTesting(PrintingDelegate.class, mPrintingDelegate);

        mActivityTestRule.startOnBlankPage();
        mDownloadTestRule.attach(mActivityTestRule.getActivity());
        ModalDialogView.disableButtonTapProtectionForTesting();

        mTestServer = mActivityTestRule.getTestServer();
        mTestUrl = mTestServer.getURL(TEST_PATH);
        deleteTestFiles();
        mActivityTestRule.loadUrl(mTestUrl);
        Tab tab = mActivityTestRule.getActivityTab();
        CriteriaHelper.pollUiThread(() -> tab.isUserInteractable() && !tab.isLoading());
        mActivityTestRule.assertWaitForPageScaleFactorMatch(PAGE_SCALE_FACTOR);

        DownloadUtils.setIsDownloadRestrictedByPolicyForTesting(TriState.FALSE);
        DataProtectionBridge.setInstanceForTesting(mDataProtectionBridgeMock);
        when(mMenuModelBridge.populateModelList()).thenReturn(new MVCListAdapter.ModelList());
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThreadBlocking(() -> FirstRunStatus.setFirstRunFlowComplete(false));
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    if (mActivityTestRule.getActivity() != null) {
                        mActivityTestRule
                                .getActivity()
                                .getModalDialogManager()
                                .dismissAllDialogs(DialogDismissalCause.UNKNOWN);
                    }
                    if (mMenuCoordinator != null) {
                        mMenuCoordinator.dismiss();
                        mMenuCoordinator = null;
                    }
                    if (mTabModelSelectorObserver != null) {
                        mTabModelSelectorObserver.destroy();
                        mTabModelSelectorObserver = null;
                    }
                });
        DownloadUtils.setIsDownloadRestrictedByPolicyForTesting(TriState.NOT_SET);
    }

    @Test
    @MediumTest
    public void testCopyLinkURL() throws Throwable {
        doAnswer(sCopyIsAllowedByPolicy)
                .when(mDataProtectionBridgeMock)
                .verifyCopyUrlIsAllowedByPolicy(anyString(), any(), any());

        // Clear the clipboard.
        Clipboard.getInstance().setText("");

        Tab tab = mActivityTestRule.getActivityTab();
        // Allow DiskWrites temporarily in main thread to avoid
        // violation during copying under emulator environment.
        try (CloseableOnMainThread ignored = CloseableOnMainThread.StrictMode.allowDiskWrites()) {
            ContextMenuUtils.selectContextMenuItem(
                    InstrumentationRegistry.getInstrumentation(),
                    mActivityTestRule.getActivity(),
                    tab,
                    "testLink",
                    R.id.contextmenu_copy_link_address);
        }

        assertStringContains("test_link.html", getClipboardText());
    }

    @Test
    @MediumTest
    @Manual(message = "crbug.com/414443097")
    public void testCopyLinkURL_notAllowedByPolicy() throws Throwable {
        doAnswer(sCopyIsNotAllowedByPolicy)
                .when(mDataProtectionBridgeMock)
                .verifyCopyUrlIsAllowedByPolicy(anyString(), any(), any());

        // Clear the clipboard.
        Clipboard.getInstance().setText("");

        Tab tab = mActivityTestRule.getActivityTab();
        // Allow DiskWrites temporarily in main thread to avoid
        // violation during copying under emulator environment.
        try (CloseableOnMainThread ignored = CloseableOnMainThread.StrictMode.allowDiskWrites()) {
            ContextMenuUtils.selectContextMenuItem(
                    InstrumentationRegistry.getInstrumentation(),
                    mActivityTestRule.getActivity(),
                    tab,
                    "testLink",
                    R.id.contextmenu_copy_link_address);
        }

        assertStringDoesNotContain("test_link.html", getClipboardText());
    }

    @Test
    @MediumTest
    @Feature({"Browser"})
    public void testCopyImageLinkCopiesLinkURL() throws Throwable {
        doAnswer(sCopyIsAllowedByPolicy)
                .when(mDataProtectionBridgeMock)
                .verifyCopyUrlIsAllowedByPolicy(anyString(), any(), any());

        // Clear the clipboard so the assertion below cannot be satisfied by a
        // previous test (e.g. testCopyLinkURL) that already copied the link.
        Clipboard.getInstance().setText("");

        Tab tab = mActivityTestRule.getActivityTab();
        // Allow DiskWrites temporarily in main thread to avoid
        // violation during copying under emulator environment.
        try (CloseableOnMainThread ignored = CloseableOnMainThread.StrictMode.allowDiskWrites()) {
            ContextMenuUtils.selectContextMenuItem(
                    InstrumentationRegistry.getInstrumentation(),
                    mActivityTestRule.getActivity(),
                    tab,
                    "testImageLink",
                    R.id.contextmenu_copy_link_address);
        }

        assertStringContains("test_link.html", getClipboardText());
    }

    @Test
    @MediumTest
    @Feature({"Browser", "ContextMenu"})
    public void testInterestForLinkHasCorrectContextMenu() throws TimeoutException {
        Tab tab = mActivityTestRule.getActivityTab();
        mMenuCoordinator = ContextMenuUtils.openContextMenu(tab, "interestForLink");
        Assert.assertTrue(mMenuCoordinator.getParams().getOpenedFromInterestFor());
    }

    @Test
    @MediumTest
    @Feature({"Browser"})
    public void testLongPressOnImage() throws TimeoutException {
        doAnswer(sCopyIsAllowedByPolicy)
                .when(mDataProtectionBridgeMock)
                .verifyGenericCopyImageActionIsAllowedByPolicy(anyString(), any(), any());
        checkOpenImageInNewTab("testImage", "/chrome/test/data/android/contextmenu/test_image.png");
    }

    @Test
    @MediumTest
    @Feature({"Browser"})
    public void testLongPressOnImage_notAllowedByPolicy() throws TimeoutException {
        doAnswer(sCopyIsNotAllowedByPolicy)
                .when(mDataProtectionBridgeMock)
                .verifyGenericCopyImageActionIsAllowedByPolicy(anyString(), any(), any());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabModelSelectorObserver =
                            new TabModelSelectorTabModelObserver(
                                    mActivityTestRule.getActivity().getTabModelSelector()) {
                                @Override
                                public void didAddTab(
                                        Tab tab,
                                        @TabLaunchType int type,
                                        @TabCreationState int creationState,
                                        boolean markedForSelection) {
                                    Assert.fail();
                                }
                            };
                });

        ContextMenuUtils.selectContextMenuItem(
                InstrumentationRegistry.getInstrumentation(),
                mActivityTestRule.getActivity(),
                mActivityTestRule.getActivityTab(),
                "testImage",
                R.id.contextmenu_open_image_in_new_tab);

        verify(mDataProtectionBridgeMock)
                .verifyGenericCopyImageActionIsAllowedByPolicy(anyString(), any(), any());
    }

    @Test
    @MediumTest
    @Feature({"Browser"})
    public void testOpenInEphemeralTab_notAllowedByPolicy() throws TimeoutException {
        doAnswer(sCopyIsNotAllowedByPolicy)
                .when(mDataProtectionBridgeMock)
                .verifyGenericCopyImageActionIsAllowedByPolicy(anyString(), any(), any());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabModelSelectorObserver =
                            new TabModelSelectorTabModelObserver(
                                    mActivityTestRule.getActivity().getTabModelSelector()) {
                                @Override
                                public void didAddTab(
                                        Tab tab,
                                        @TabLaunchType int type,
                                        @TabCreationState int creationState,
                                        boolean markedForSelection) {
                                    Assert.fail();
                                }
                            };
                });

        ContextMenuUtils.selectContextMenuItem(
                InstrumentationRegistry.getInstrumentation(),
                mActivityTestRule.getActivity(),
                mActivityTestRule.getActivityTab(),
                "testImage",
                R.id.contextmenu_open_image_in_ephemeral_tab);

        verify(mDataProtectionBridgeMock)
                .verifyGenericCopyImageActionIsAllowedByPolicy(anyString(), any(), any());
        verify(mItemDelegate, Mockito.never()).onOpenInEphemeralTab(any(), anyString(), any());
    }

    @Test
    @MediumTest
    @Feature({"Browser"})
    public void testLongPressOnImageLink() throws TimeoutException {
        doAnswer(sCopyIsAllowedByPolicy)
                .when(mDataProtectionBridgeMock)
                .verifyGenericCopyImageActionIsAllowedByPolicy(anyString(), any(), any());
        checkOpenImageInNewTab(
                "testImageLink", "/chrome/test/data/android/contextmenu/test_image.png");
    }

    private void checkOpenImageInNewTab(String domId, final String expectedPath)
            throws TimeoutException {
        final Tab activityTab = mActivityTestRule.getActivityTab();

        final CallbackHelper newTabCallback = new CallbackHelper();
        final AtomicReference<Tab> newTab = new AtomicReference<>();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabModelSelectorObserver =
                            new TabModelSelectorTabModelObserver(
                                    mActivityTestRule.getActivity().getTabModelSelector()) {
                                @Override
                                public void didAddTab(
                                        Tab tab,
                                        @TabLaunchType int type,
                                        @TabCreationState int creationState,
                                        boolean markedForSelection) {
                                    if (tab.getParentId() != activityTab.getId()) {
                                        return;
                                    }
                                    newTab.set(tab);
                                    newTabCallback.notifyCalled();

                                    destroy();
                                }
                            };
                });

        int callbackCount = newTabCallback.getCallCount();

        ContextMenuUtils.selectContextMenuItem(
                InstrumentationRegistry.getInstrumentation(),
                mActivityTestRule.getActivity(),
                activityTab,
                domId,
                R.id.contextmenu_open_image_in_new_tab);

        try {
            newTabCallback.waitForCallback(callbackCount);
        } catch (TimeoutException ex) {
            throw new AssertionError("New tab never created from context menu press", ex);
        }

        // Only check for the URL matching as the tab will not be fully created in svelte mode.
        final String expectedUrl = mTestServer.getURL(expectedPath);
        CriteriaHelper.pollUiThread(
                () ->
                        Criteria.checkThat(
                                ChromeTabUtils.getUrlStringOnUiThread(newTab.get()),
                                Matchers.is(expectedUrl)));
    }

    @Test
    @MediumTest
    public void testDismissContextMenuOnBack() throws TimeoutException {
        Tab tab = mActivityTestRule.getActivityTab();
        mMenuCoordinator = ContextMenuUtils.openContextMenu(tab, "testImage");
        Assert.assertNotNull("Context menu was not properly created", mMenuCoordinator);
        CriteriaHelper.pollUiThread(
                () -> {
                    return !mActivityTestRule.getActivity().hasWindowFocus();
                },
                "Context menu did not have window focus");

        InstrumentationRegistry.getInstrumentation().sendKeyDownUpSync(KeyEvent.KEYCODE_BACK);
        CriteriaHelper.pollUiThread(
                () -> {
                    return mActivityTestRule.getActivity().hasWindowFocus();
                },
                "Activity did not regain focus.");
    }

    @Test
    @MediumTest
    public void testDismissContextMenuOnClick() throws TimeoutException {
        Tab tab = mActivityTestRule.getActivityTab();
        mMenuCoordinator = ContextMenuUtils.openContextMenu(tab, "testImage");
        Assert.assertNotNull("Context menu was not properly created", mMenuCoordinator);
        CriteriaHelper.pollUiThread(
                () -> {
                    return !mActivityTestRule.getActivity().hasWindowFocus();
                },
                "Context menu did not have window focus");

        View tabView = tab.getView();
        Assert.assertNotNull("Tab view is null", tabView);
        Point clickPoint =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            int[] tabLoc = new int[2];
                            tabView.getLocationOnScreen(tabLoc);
                            Rect safeRect =
                                    new Rect(
                                            tabLoc[0],
                                            tabLoc[1],
                                            tabLoc[0] + tabView.getWidth(),
                                            tabLoc[1] + tabView.getHeight());
                            View decorView =
                                    mActivityTestRule.getActivity().getWindow().getDecorView();
                            WindowInsets rootInsets = decorView.getRootWindowInsets();
                            if (rootInsets != null) {
                                int[] decorLoc = new int[2];
                                decorView.getLocationOnScreen(decorLoc);
                                Insets systemInsets =
                                        WindowInsetsCompat.toWindowInsetsCompat(
                                                        rootInsets, decorView)
                                                .getInsets(
                                                        WindowInsetsCompat.Type.systemBars()
                                                                | WindowInsetsCompat.Type
                                                                        .displayCutout());
                                if (!safeRect.intersect(
                                        decorLoc[0] + systemInsets.left,
                                        decorLoc[1] + systemInsets.top,
                                        decorLoc[0] + decorView.getWidth() - systemInsets.right,
                                        decorLoc[1]
                                                + decorView.getHeight()
                                                - systemInsets.bottom)) {
                                    safeRect.setEmpty();
                                }
                            }
                            Assert.assertTrue(
                                    "Safe touch area is too small: " + safeRect,
                                    safeRect.width() > 10 && safeRect.height() > 10);
                            return new Point(safeRect.right - 5, safeRect.bottom - 5);
                        });
        TestTouchUtils.singleClick(
                InstrumentationRegistry.getInstrumentation(), clickPoint.x, clickPoint.y);

        CriteriaHelper.pollUiThread(
                () -> {
                    return mActivityTestRule.getActivity().hasWindowFocus();
                },
                "Activity did not regain focus.");
    }

    @Test
    @MediumTest
    // TODO(crbug.com/555275379): Re-enable once the test is fixed on other form factors.
    @Restriction(DeviceFormFactor.ONLY_TABLET)
    public void testCopyEmailAddress() throws Throwable {
        doAnswer(sCopyIsAllowedByPolicy)
                .when(mDataProtectionBridgeMock)
                .verifyCopyTextIsAllowedByPolicy(anyString(), any(), any());
        Tab tab = mActivityTestRule.getActivityTab();
        // Allow all thread policies temporarily in main thread to avoid
        // DiskWrite and UnBufferedIo violations during copying under
        // emulator environment.
        try (CloseableOnMainThread ignored =
                CloseableOnMainThread.StrictMode.allowAllThreadPolicies()) {
            ContextMenuUtils.selectContextMenuItem(
                    InstrumentationRegistry.getInstrumentation(),
                    mActivityTestRule.getActivity(),
                    tab,
                    "testEmail",
                    R.id.contextmenu_copy);
        }

        Assert.assertEquals(
                "Copied email address is not correct",
                "someone1@example.com,someone2@example.com",
                getClipboardText());
    }

    @Test
    @MediumTest
    @DisableIf.Device(DeviceFormFactor.PHONE) // https://crbug.com/562626022
    public void testCopyTelNumber() throws Throwable {
        doAnswer(sCopyIsAllowedByPolicy)
                .when(mDataProtectionBridgeMock)
                .verifyCopyTextIsAllowedByPolicy(anyString(), any(), any());
        Tab tab = mActivityTestRule.getActivityTab();
        // Allow DiskWrites temporarily in main thread to avoid
        // violation during copying under emulator environment.
        try (CloseableOnMainThread ignored = CloseableOnMainThread.StrictMode.allowDiskWrites()) {
            ContextMenuCoordinator menu = ContextMenuUtils.openContextMenu(tab, "testTel");
            Assert.assertNotNull("Context menu failed to open for testTel", menu);
            Assert.assertEquals(
                    "Touch target missed testTel element (url was "
                            + menu.getParams().getLinkUrl().getSpec()
                            + ")",
                    "tel:10000000000",
                    menu.getParams().getLinkUrl().getSpec());
            Assert.assertNotNull(
                    "Copy menu item (R.id.contextmenu_copy) not generated for tel: link",
                    menu.findItem(R.id.contextmenu_copy));
            ContextMenuUtils.selectOpenContextMenuItem(
                    InstrumentationRegistry.getInstrumentation(),
                    mActivityTestRule.getActivity(),
                    menu,
                    R.id.contextmenu_copy);
        }

        Assert.assertEquals("Copied tel number is not correct", "10000000000", getClipboardText());
    }

    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @DisabledTest(message = "https://crbug.com/553228809")
    @DisableFeatures({UiAndroidFeatures.ANDROID_WINDOW_OCCLUSION})
    public void testSavePageLongPress() throws TimeoutException {
        DeviceInput.setSupportsPrecisionPointerForTesting(true);
        Tab tab = mActivityTestRule.getActivityTab();
        switchToDesktopUserAgent(tab);
        int callCount = mDownloadTestRule.getChromeDownloadCallCount();
        boolean isSaveAsEnabled =
                ChromeFeatureList.isEnabled(ChromeFeatureList.ENABLE_DOWNLOAD_SAVE_AS_CONTEXT_MENU)
                        || DeviceInfo.isDesktop();
        ContextMenuUtils.selectContextMenuItem(
                InstrumentationRegistry.getInstrumentation(),
                isSaveAsEnabled ? null : mActivityTestRule.getActivity(),
                tab,
                "testEmptySpace",
                R.id.contextmenu_save_page);

        if (isSaveAsEnabled) {
            CriteriaHelper.pollUiThread(
                    () -> mActivityTestRule.getActivity().getModalDialogManager().isShowing());
            onView(withId(R.id.positive_button)).inRoot(isDialog()).perform(click());
        }

        // Wait for the download to complete and see if we got the right file
        Assert.assertTrue(mDownloadTestRule.waitForChromeDownloadToFinish(callCount));
        Assert.assertTrue(mDownloadTestRule.hasDownloadedRegex(".*context_menu_test.*"));
    }

    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.DESKTOP)
    @DisabledTest(message = "https://crbug.com/445993228")
    @DisableFeatures({UiAndroidFeatures.ANDROID_WINDOW_OCCLUSION})
    public void testSavePageRightClick() throws TimeoutException {
        DeviceInput.setSupportsPrecisionPointerForTesting(true);
        Tab tab = mActivityTestRule.getActivityTab();
        int callCount = mDownloadTestRule.getChromeDownloadCallCount();
        boolean isSaveAsEnabled =
                ChromeFeatureList.isEnabled(ChromeFeatureList.ENABLE_DOWNLOAD_SAVE_AS_CONTEXT_MENU)
                        || DeviceInfo.isDesktop();
        ContextMenuUtils.selectContextMenuItemFromRightClick(
                InstrumentationRegistry.getInstrumentation(),
                isSaveAsEnabled ? null : mActivityTestRule.getActivity(),
                tab,
                "testEmptySpace",
                R.id.contextmenu_save_page);

        if (isSaveAsEnabled) {
            CriteriaHelper.pollUiThread(
                    () -> mActivityTestRule.getActivity().getModalDialogManager().isShowing());
            onView(withId(R.id.positive_button)).inRoot(isDialog()).perform(click());
        }

        // Wait for the download to complete and see if we got the right file
        Assert.assertTrue(mDownloadTestRule.waitForChromeDownloadToFinish(callCount));
        Assert.assertTrue(mDownloadTestRule.hasDownloadedRegex(".*context_menu_test.*"));
    }

    @Test
    @LargeTest
    // TODO(crbug.com/553228809): Re-enable once the test is fixed on other form factors.
    @Restriction(DeviceFormFactor.ONLY_TABLET)
    public void testSaveDataUrl() throws TimeoutException, SecurityException, IOException {
        saveMediaFromContextMenu("dataUrlIcon", R.id.contextmenu_save_image, FILENAME_GIF);
    }

    @Test
    @LargeTest
    // TODO(crbug.com/553228809): Re-enable once the test is fixed on other form factors.
    @Restriction(DeviceFormFactor.ONLY_TABLET)
    public void testSaveImage() throws TimeoutException, SecurityException, IOException {
        saveMediaFromContextMenu("testImage", R.id.contextmenu_save_image, FILENAME_PNG);
    }

    @Test
    @LargeTest
    // TODO(crbug.com/553228809): Re-enable once the test is fixed on other form factors.
    @Restriction(DeviceFormFactor.ONLY_TABLET)
    public void testSaveVideo() throws TimeoutException, SecurityException, IOException {
        saveMediaFromContextMenu("videoDOMElement", R.id.contextmenu_save_video, FILENAME_WEBM);
    }

    @Test
    @MediumTest
    public void testSaveImageBlockedByPolicy()
            throws TimeoutException, SecurityException, IOException {
        DownloadUtils.setIsDownloadRestrictedByPolicyForTesting(TriState.TRUE);
        int downloadCount = mDownloadTestRule.getAllDownloads().size();
        Tab tab = mActivityTestRule.getActivityTab();
        mMenuCoordinator = ContextMenuUtils.openContextMenu(tab, "testImage");

        // Click should not trigger any download
        InstrumentationRegistry.getInstrumentation()
                .runOnMainSync(
                        () ->
                                mMenuCoordinator.clickListItemForTesting(
                                        R.id.contextmenu_save_image));
        int newCount = mDownloadTestRule.getAllDownloads().size();
        Assert.assertEquals(downloadCount, newCount);

        // The context menu should still show.
        FlyoutController<ContextMenuDialog> controller =
                mMenuCoordinator.getHierarchicalMenuControllerForTest().getFlyoutController();
        Assert.assertTrue(controller.getMainPopup().isShowing());
    }

    /**
     * Opens a link and image in new tabs and verifies the order of the tabs. Also verifies that the
     * parent page remains in front after opening links in new tabs.
     *
     * <p>This test only applies in tabbed mode. In document mode, Android handles the ordering of
     * the tabs.
     */
    @Test
    @LargeTest
    // TODO(crbug.com/553228809): Re-enable once the test is fixed.
    @DisabledTest(message = "crbug.com/553228809")
    public void testOpenLinksInNewTabsAndVerifyTabIndexOrdering() throws TimeoutException {
        TabModel tabModel = mActivityTestRule.getActivity().getCurrentTabModel();
        int numOpenedTabs = ThreadUtils.runOnUiThreadBlocking(() -> tabModel.getCount());
        Tab tab = mActivityTestRule.getActivityTab();
        ContextMenuUtils.selectContextMenuItem(
                InstrumentationRegistry.getInstrumentation(),
                mActivityTestRule.getActivity(),
                tab,
                "testLink",
                R.id.contextmenu_open_in_new_tab);
        int indexOfLinkPage = numOpenedTabs;
        final int expectedNumOpenedTabs = indexOfLinkPage + 1;
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            "Number of open tabs does not match",
                            tabModel.getCount(),
                            Matchers.is(expectedNumOpenedTabs));
                });
        numOpenedTabs = expectedNumOpenedTabs;

        // Wait for any new tab animation to finish if we're being driven by the compositor.
        final LayoutManagerImpl layoutDriver =
                mActivityTestRule
                        .getActivity()
                        .getCompositorViewHolderForTesting()
                        .getLayoutManager();
        CriteriaHelper.pollUiThread(
                () -> {
                    return layoutDriver.getActiveLayout().shouldDisplayContentOverlay();
                },
                "Background tab animation not finished.");

        ContextMenuUtils.selectContextMenuItem(
                InstrumentationRegistry.getInstrumentation(),
                mActivityTestRule.getActivity(),
                tab,
                "testLink2",
                R.id.contextmenu_open_in_new_tab);
        int indexOfLinkPage2 = numOpenedTabs;
        final int expectedNumOpenedTabs2 = indexOfLinkPage2 + 1;
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            "Number of open tabs does not match",
                            tabModel.getCount(),
                            Matchers.is(expectedNumOpenedTabs2));
                });
        numOpenedTabs = expectedNumOpenedTabs2;

        // Verify the Url is still the same of Parent page.
        Assert.assertEquals(
                mTestUrl,
                ChromeTabUtils.getUrlStringOnUiThread(mActivityTestRule.getActivityTab()));

        // Verify that the background tabs were opened in the expected order.
        String newTabUrl =
                mTestServer.getURL("/chrome/test/data/android/contextmenu/test_link.html");
        Tab tab1 = ThreadUtils.runOnUiThreadBlocking(() -> tabModel.getTabAt(indexOfLinkPage));
        Assert.assertEquals(newTabUrl, ChromeTabUtils.getUrlStringOnUiThread(tab1));

        String imageUrl =
                mTestServer.getURL("/chrome/test/data/android/contextmenu/test_link2.html");
        Tab tab2 = ThreadUtils.runOnUiThreadBlocking(() -> tabModel.getTabAt(indexOfLinkPage2));
        Assert.assertEquals(imageUrl, ChromeTabUtils.getUrlStringOnUiThread(tab2));
    }

    @Test
    @SmallTest
    @Feature({"Browser", "ContextMenu"})
    @DisableIf.Device(DeviceFormFactor.PHONE) // https://crbug.com/562626022
    public void testContextMenuRetrievesLinkOptions() throws TimeoutException {
        Tab tab = mActivityTestRule.getActivityTab();
        mMenuCoordinator = ContextMenuUtils.openContextMenu(tab, "testLink");
        Integer[] expectedItems = {
            R.id.contextmenu_open_in_new_tab_in_group,
            R.id.contextmenu_open_in_new_tab,
            mActivityTestRule.getActivity().getSupportedProfileType()
                            == SupportedProfileType.REGULAR
                    ? R.id.contextmenu_open_in_incognito_window
                    : R.id.contextmenu_open_in_incognito_tab,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_copy_link_text,
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_share_link,
            R.id.contextmenu_read_later
        };
        expectedItems =
                addItemsIf(
                        VERSION.SDK_INT >= VERSION_CODES.S && !DeviceInfo.isAutomotive(),
                        expectedItems,
                        new Integer[] {R.id.contextmenu_open_in_new_window});
        expectedItems =
                addItemsIf(
                        SplitViewEnabledFn.isEnabled(),
                        expectedItems,
                        new Integer[] {R.id.contextmenu_open_in_split_view});
        expectedItems =
                addItemsIf(
                        EphemeralTabCoordinator.isSupported(),
                        expectedItems,
                        new Integer[] {R.id.contextmenu_open_in_ephemeral_tab});
        expectedItems = maybeAddInspectElementItem(expectedItems);
        assertMenuItemsAreEqual(mMenuCoordinator, expectedItems);
    }

    @Test
    @SmallTest
    @Feature({"Browser", "ContextMenu"})
    @EnableFeatures({
        ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU,
        ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL
    })
    public void testContextMenuAddsAskGeminiForLink() throws TimeoutException {
        // With ClankGlicContextMenu enabled and Glic available via the side panel, the link
        // context menu should include the "Ask Gemini" entry.
        GlicEnabling.setEnabledForTesting(true);
        Tab tab = mActivityTestRule.getActivityTab();
        mMenuCoordinator = ContextMenuUtils.openContextMenu(tab, "testLink");

        if (!DeviceInfo.isAutomotive()) {
            Assert.assertNotNull(
                    "Ask Gemini item should be present in the link context menu.",
                    getMenuTitleFromItem(mMenuCoordinator, R.id.contextmenu_ask_gemini));
        }
    }

    @Test
    @SmallTest
    @Feature({"Browser", "ContextMenu"})
    @RequiresRestart
    public void testContextMenuRetrievesImageOptions() throws TimeoutException {
        GSAUtils.setFakePassableGsaEnvironmentForTesting(true);

        Tab tab = mActivityTestRule.getActivityTab();
        mMenuCoordinator = ContextMenuUtils.openContextMenu(tab, "testImage");

        Integer[] expectedItems = {
            R.id.contextmenu_save_image,
            R.id.contextmenu_open_image_in_new_tab,
            R.id.contextmenu_search_image_with_google_lens,
            R.id.contextmenu_share_image,
            R.id.contextmenu_copy_image
        };
        Integer[] featureItems = {R.id.contextmenu_open_image_in_ephemeral_tab};
        expectedItems =
                addItemsIf(EphemeralTabCoordinator.isSupported(), expectedItems, featureItems);
        expectedItems = maybeAddInspectElementItem(expectedItems);
        assertMenuItemsAreEqual(mMenuCoordinator, expectedItems);
    }

    @Test
    @SmallTest
    @Feature({"Browser", "ContextMenu"})
    @Policies.Add({@Policies.Item(key = "DefaultSearchProviderEnabled", string = "false")})
    @DisableIf.Device(DeviceFormFactor.PHONE) // https://crbug.com/562626022
    public void testContextMenuRetrievesImageOptions_NoDefaultSearchEngine()
            throws TimeoutException {
        Tab tab = mActivityTestRule.getActivityTab();
        mMenuCoordinator = ContextMenuUtils.openContextMenu(tab, "testImage");

        Integer[] expectedItems = {
            R.id.contextmenu_save_image,
            R.id.contextmenu_open_image_in_new_tab,
            R.id.contextmenu_share_image,
            R.id.contextmenu_copy_image
        };
        Integer[] featureItems = {R.id.contextmenu_open_image_in_ephemeral_tab};
        expectedItems =
                addItemsIf(EphemeralTabCoordinator.isSupported(), expectedItems, featureItems);
        expectedItems = maybeAddInspectElementItem(expectedItems);
        assertMenuItemsAreEqual(mMenuCoordinator, expectedItems);
    }

    @Test
    @SmallTest
    @Feature({"Browser", "ContextMenu"})
    @Policies.Add({@Policies.Item(key = "DefaultSearchProviderEnabled", string = "false")})
    public void testContextMenuRetrievesImageOptions_NoDefaultSearchEngineLensEnabled()
            throws TimeoutException {
        GSAUtils.setFakePassableGsaEnvironmentForTesting(true);

        Tab tab = mActivityTestRule.getActivityTab();
        mMenuCoordinator = ContextMenuUtils.openContextMenu(tab, "testImage");

        // Search with Google Lens is only supported when Google is the default search provider.
        Integer[] expectedItems = {
            R.id.contextmenu_save_image,
            R.id.contextmenu_open_image_in_new_tab,
            R.id.contextmenu_share_image,
            R.id.contextmenu_copy_image
        };
        Integer[] featureItems = {R.id.contextmenu_open_image_in_ephemeral_tab};
        expectedItems =
                addItemsIf(EphemeralTabCoordinator.isSupported(), expectedItems, featureItems);
        expectedItems = maybeAddInspectElementItem(expectedItems);
        assertMenuItemsAreEqual(mMenuCoordinator, expectedItems);
    }

    @Test
    @SmallTest
    @Feature({"Browser", "ContextMenu"})
    public void testContextMenuRetrievesImageLinkOptions() throws TimeoutException {
        GSAUtils.setFakePassableGsaEnvironmentForTesting(true);

        Tab tab = mActivityTestRule.getActivityTab();
        mMenuCoordinator = ContextMenuUtils.openContextMenu(tab, "testImageLink");

        Integer[] expectedItems = {
            R.id.contextmenu_open_in_new_tab_in_group,
            R.id.contextmenu_open_in_new_tab,
            mActivityTestRule.getActivity().getSupportedProfileType()
                            == SupportedProfileType.REGULAR
                    ? R.id.contextmenu_open_in_incognito_window
                    : R.id.contextmenu_open_in_incognito_tab,
            R.id.contextmenu_copy_link_address,
            R.id.contextmenu_save_link_as,
            R.id.contextmenu_save_image,
            R.id.contextmenu_open_image_in_new_tab,
            R.id.contextmenu_search_image_with_google_lens,
            R.id.contextmenu_share_image,
            R.id.contextmenu_share_link,
            R.id.contextmenu_copy_image
        };
        Integer[] featureItems = {
            R.id.contextmenu_open_in_ephemeral_tab, R.id.contextmenu_open_image_in_ephemeral_tab
        };
        expectedItems =
                addItemsIf(
                        VERSION.SDK_INT >= VERSION_CODES.S && !DeviceInfo.isAutomotive(),
                        expectedItems,
                        new Integer[] {R.id.contextmenu_open_in_new_window});
        expectedItems =
                addItemsIf(
                        SplitViewEnabledFn.isEnabled(),
                        expectedItems,
                        new Integer[] {R.id.contextmenu_open_in_split_view});
        expectedItems =
                addItemsIf(EphemeralTabCoordinator.isSupported(), expectedItems, featureItems);
        expectedItems = maybeAddInspectElementItem(expectedItems);
        assertMenuItemsAreEqual(mMenuCoordinator, expectedItems);
    }

    @Test
    @SmallTest
    @Feature({"Browser", "ContextMenu"})
    @EnableFeatures({
        ChromeFeatureList.CONTEXT_MENU_COPY_VIDEO_FRAME_ANDROID,
        ChromeFeatureList.CONTEXT_MENU_DOWNLOAD_VIDEO_FRAME_ANDROID,
        ChromeFeatureList.CONTEXT_MENU_PICTURE_IN_PICTURE_ANDROID
    })
    public void testContextMenuRetrievesVideoOptions() throws TimeoutException {
        Tab tab = mActivityTestRule.getActivityTab();
        DOMUtils.clickNode(mActivityTestRule.getWebContents(), "videoDOMElement");
        mMenuCoordinator = ContextMenuUtils.openContextMenu(tab, "videoDOMElement");

        Integer[] expectedItems = {R.id.contextmenu_save_video};
        expectedItems = maybeAddCopyVideoFrameItem(expectedItems);
        expectedItems = maybeAddDownloadVideoFrameItem(expectedItems);
        expectedItems = maybeAddPictureInPictureItem(expectedItems);
        expectedItems = maybeAddInspectElementItem(expectedItems);
        assertMenuItemsAreEqual(mMenuCoordinator, expectedItems);
    }

    @Test
    @SmallTest
    @Feature({"Browser", "ContextMenu"})
    public void testSearchImageWithGoogleLensMenuItemName() throws Throwable {
        Tab tab = mActivityTestRule.getActivityTab();

        GSAUtils.setFakePassableGsaEnvironmentForTesting(true);
        hardcodeTestImageForSharing(TEST_JPG_IMAGE_FILE_EXTENSION);

        mMenuCoordinator = ContextMenuUtils.openContextMenu(tab, "testImage");
        Integer[] expectedItems = {
            R.id.contextmenu_save_image,
            R.id.contextmenu_open_image_in_new_tab,
            R.id.contextmenu_share_image,
            R.id.contextmenu_copy_image,
            R.id.contextmenu_search_image_with_google_lens
        };
        expectedItems =
                addItemsIf(
                        EphemeralTabCoordinator.isSupported(),
                        expectedItems,
                        new Integer[] {R.id.contextmenu_open_image_in_ephemeral_tab});
        expectedItems = maybeAddInspectElementItem(expectedItems);
        String title =
                getMenuTitleFromItem(
                        mMenuCoordinator, R.id.contextmenu_search_image_with_google_lens);
        Assert.assertTrue(
                "Context menu item name should be \'Search image with Google Lens\'.",
                title.startsWith("Search image with Google Lens"));
        assertMenuItemsAreEqual(mMenuCoordinator, expectedItems);
    }

    @Test
    @SmallTest
    @Feature({"Browser", "ContextMenu"})
    @DisableIf.Device(DeviceFormFactor.DESKTOP) // https://crbug.com/481444053
    public void testCopyImage() throws Throwable {
        doAnswer(sCopyIsAllowedByPolicy)
                .when(mDataProtectionBridgeMock)
                .verifyCopyImageIsAllowedByPolicy(anyString(), any(), any());

        // Clear the clipboard.
        Clipboard.getInstance().setText("");

        hardcodeTestImageForSharing(TEST_GIF_IMAGE_FILE_EXTENSION);
        Tab tab = mActivityTestRule.getActivityTab();
        DOMUtils.waitForNonZeroNodeBounds(tab.getWebContents(), "dataUrlIcon");
        // Allow all thread policies temporarily in main thread to avoid
        // DiskWrite and UnBufferedIo violations during copying under
        // emulator environment.
        try (CloseableOnMainThread ignored =
                CloseableOnMainThread.StrictMode.allowAllThreadPolicies()) {
            mMenuCoordinator = ContextMenuUtils.openContextMenu(tab, "dataUrlIcon");
            Assert.assertNotNull("Context menu failed to open for dataUrlIcon", mMenuCoordinator);
            ContextMenuUtils.selectOpenContextMenuItem(
                    InstrumentationRegistry.getInstrumentation(),
                    null,
                    mMenuCoordinator,
                    R.id.contextmenu_copy_image);
        }

        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            Clipboard.getInstance().getImageUri(), Matchers.notNullValue());
                },
                CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL_LONG,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);

        String imageUriString = Clipboard.getInstance().getImageUri().toString();

        Assert.assertTrue(
                "Image content prefix is not correct",
                imageUriString.startsWith(
                        "content://org.chromium.chrome.tests.FileProvider/images/screenshot/"));
        Assert.assertTrue(
                "Image extension is not correct",
                imageUriString.endsWith(TEST_GIF_IMAGE_FILE_EXTENSION));

        // Clean up the clipboard.
        Clipboard.getInstance().setText("");
    }

    @Test
    @SmallTest
    @Feature({"Browser", "ContextMenu"})
    @DisableIf.Device(DeviceFormFactor.PHONE) // https://crbug.com/562626022
    public void testCopyImage_notAllowedByPolicy() throws Throwable {
        doAnswer(sCopyIsNotAllowedByPolicy)
                .when(mDataProtectionBridgeMock)
                .verifyCopyImageIsAllowedByPolicy(anyString(), any(), any());

        // Clear the clipboard.
        Clipboard.getInstance().setText("");

        hardcodeTestImageForSharing(TEST_GIF_IMAGE_FILE_EXTENSION);
        Tab tab = mActivityTestRule.getActivityTab();
        // Allow all thread policies temporarily in main thread to avoid
        // DiskWrite and UnBufferedIo violations during copying under
        // emulator environment.
        try (CloseableOnMainThread ignored =
                CloseableOnMainThread.StrictMode.allowAllThreadPolicies()) {
            ContextMenuUtils.selectContextMenuItem(
                    InstrumentationRegistry.getInstrumentation(),
                    mActivityTestRule.getActivity(),
                    tab,
                    "dataUrlIcon",
                    R.id.contextmenu_copy_image);
        }

        verify(mDataProtectionBridgeMock, times(1))
                .verifyCopyImageIsAllowedByPolicy(anyString(), any(), any());
        Assert.assertNull(Clipboard.getInstance().getImageUri());
    }

    @Test
    @SmallTest
    @Feature({"Browser", "ContextMenu"})
    @DisableIf.Device(DeviceFormFactor.DESKTOP) // https://crbug.com/481444053
    public void testContextMenuOpenedFromHighlight() throws Exception {
        DeviceInput.setSupportsPrecisionPointerForTesting(false);
        Tab tab = mActivityTestRule.getActivityTab();

        when(mItemDelegate.isIncognito()).thenReturn(false);
        when(mItemDelegate.getPageTitle()).thenReturn("");
        when(mItemDelegate.getWebContents()).thenReturn(tab.getWebContents());
        ContextMenuHelper contextMenuHelper =
                ContextMenuHelper.createForTesting(tab.getWebContents());
        ContextMenuParams params =
                new ContextMenuParams(
                        null,
                        mMenuModelBridge,
                        ContextMenuDataMediaType.NONE,
                        ContextMenuDataMediaFlags.MEDIA_NONE,
                        new GURL("http://example.com/"),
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
                        /* openedFromHighlight= */ true,
                        /* openedFromInterestFor= */ false,
                        /* additionalNavigationParams= */ null);
        ContextMenuPopulatorFactory populatorFactory =
                new ChromeContextMenuPopulatorFactory(
                        mItemDelegate,
                        SupplierUtils.of(mShareDelegate),
                        ChromeContextMenuPopulator.ContextMenuMode.NORMAL,
                        /* customContentActions= */ List.of());
        Integer[] commonItems = {
            R.id.contextmenu_share_highlight,
            R.id.contextmenu_remove_highlight,
            R.id.contextmenu_learn_more
        };
        Integer[] expectedItems = maybeAddInspectElementItem(commonItems);
        var shownHistogramWatcher = HistogramWatcher.newSingleRecordWatcher("ContextMenu.Shown", 1);
        var sharedHistogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "ContextMenu.Shown.SharedHighlightingInteraction", 1);

        final CallbackHelper menuShownHelper = new CallbackHelper();
        final AtomicReference<ContextMenuCoordinator> coordinatorRef = new AtomicReference<>();
        ContextMenuHelper.setMenuShownCallbackForTests(
                (coordinator) -> {
                    coordinatorRef.set(coordinator);
                    menuShownHelper.notifyCalled();
                });

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    contextMenuHelper.showContextMenuForTesting(
                            populatorFactory,
                            params,
                            tab.getWebContents().getMainFrame(),
                            tab.getView(),
                            0);
                });

        menuShownHelper.waitForCallback(0);

        ContextMenuCoordinator coordinator = coordinatorRef.get();
        Assert.assertNotNull("Context menu coordinator is null", coordinator);
        assertMenuItemsAreEqual(coordinator, expectedItems);
        shownHistogramWatcher.assertExpected();
        sharedHistogramWatcher.assertExpected();
    }

    @Test
    @SmallTest
    @RequiresRestart
    public void testShareImage() throws Exception {
        hardcodeTestImageForSharing(TEST_JPG_IMAGE_FILE_EXTENSION);

        Tab tab = mActivityTestRule.getActivityTab();
        // Set share delegate before triggering context menu, so the mocked share delegate is used.
        Mockito.doReturn(true).when(mShareDelegate).isSharingHubEnabled();
        ChromeContextMenuPopulatorFactory.setShareDelegateForTesting(mShareDelegate);

        // Allow all thread policies temporarily in main thread to avoid
        // DiskWrite and UnBufferedIo violations during copying under
        // emulator environment.
        try (CloseableOnMainThread ignored =
                CloseableOnMainThread.StrictMode.allowAllThreadPolicies()) {
            ContextMenuUtils.selectContextMenuItem(
                    InstrumentationRegistry.getInstrumentation(),
                    mActivityTestRule.getActivity(),
                    tab,
                    "testImage",
                    R.id.contextmenu_share_image);
        }

        ArgumentCaptor<ShareParams> shareParamsCaptor = ArgumentCaptor.forClass(ShareParams.class);
        ArgumentCaptor<ChromeShareExtras> chromeExtrasCaptor =
                ArgumentCaptor.forClass(ChromeShareExtras.class);
        verify(mShareDelegate)
                .share(
                        shareParamsCaptor.capture(),
                        chromeExtrasCaptor.capture(),
                        eq(ShareOrigin.CONTEXT_MENU));

        Assert.assertTrue(
                "Content being shared is expected to be image.",
                shareParamsCaptor.getValue().getFileContentType().startsWith("image"));
        Assert.assertTrue(
                "Share with share sheet expect to record the last used.",
                chromeExtrasCaptor.getValue().saveLastUsed());
    }

    @Test
    @SmallTest
    public void testShareLink() throws Exception {
        Tab tab = mActivityTestRule.getActivityTab();

        // Set share delegate before triggering context menu, so the mocked share delegate is used.
        ChromeContextMenuPopulatorFactory.setShareDelegateForTesting(mShareDelegate);

        ContextMenuUtils.selectContextMenuItem(
                InstrumentationRegistry.getInstrumentation(),
                mActivityTestRule.getActivity(),
                tab,
                "testLink",
                R.id.contextmenu_share_link);

        verify(mShareDelegate).share(any(), any(), eq(ShareOrigin.CONTEXT_MENU));

        ArgumentCaptor<ShareParams> shareParamsCaptor = ArgumentCaptor.forClass(ShareParams.class);
        ArgumentCaptor<ChromeShareExtras> chromeExtrasCaptor =
                ArgumentCaptor.forClass(ChromeShareExtras.class);
        verify(mShareDelegate)
                .share(
                        shareParamsCaptor.capture(),
                        chromeExtrasCaptor.capture(),
                        eq(ShareOrigin.CONTEXT_MENU));

        Assert.assertFalse(
                "Link being shared is empty.",
                TextUtils.isEmpty(shareParamsCaptor.getValue().getUrl()));
        Assert.assertTrue(
                "Share with share sheet expect to record the last used.",
                chromeExtrasCaptor.getValue().saveLastUsed());
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @DisabledTest(message = "https://crbug.com/553228809")
    @DisableFeatures({UiAndroidFeatures.ANDROID_WINDOW_OCCLUSION})
    public void testSharePageLongPress() throws Exception {
        DeviceInput.setSupportsPrecisionPointerForTesting(true);
        Tab tab = mActivityTestRule.getActivityTab();

        // Set share delegate before triggering context menu, so the mocked share delegate is used.
        ChromeContextMenuPopulatorFactory.setShareDelegateForTesting(mShareDelegate);
        switchToDesktopUserAgent(tab);

        ContextMenuUtils.selectContextMenuItem(
                InstrumentationRegistry.getInstrumentation(),
                mActivityTestRule.getActivity(),
                tab,
                "testEmptySpace",
                R.id.contextmenu_share_page);

        ArgumentCaptor<ShareParams> shareParamsCaptor = ArgumentCaptor.forClass(ShareParams.class);
        ArgumentCaptor<ChromeShareExtras> chromeExtrasCaptor =
                ArgumentCaptor.forClass(ChromeShareExtras.class);
        verify(mShareDelegate)
                .share(
                        shareParamsCaptor.capture(),
                        chromeExtrasCaptor.capture(),
                        eq(ShareOrigin.CONTEXT_MENU));

        Assert.assertFalse(
                "Link being shared is empty.",
                TextUtils.isEmpty(shareParamsCaptor.getValue().getUrl()));
        Assert.assertEquals(
                "Link being shared is not the test page url.",
                mTestUrl,
                shareParamsCaptor.getValue().getUrl());
        Assert.assertTrue(
                "Share with share sheet expect to record the last used.",
                chromeExtrasCaptor.getValue().saveLastUsed());
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.DESKTOP)
    @DisabledTest(message = "https://crbug.com/553228809")
    @DisableFeatures({UiAndroidFeatures.ANDROID_WINDOW_OCCLUSION})
    public void testSharePageRightClick() throws Exception {
        DeviceInput.setSupportsPrecisionPointerForTesting(true);
        Tab tab = mActivityTestRule.getActivityTab();

        // Set share delegate before triggering context menu, so the mocked share delegate is used.
        ChromeContextMenuPopulatorFactory.setShareDelegateForTesting(mShareDelegate);

        ContextMenuUtils.selectContextMenuItemFromRightClick(
                InstrumentationRegistry.getInstrumentation(),
                mActivityTestRule.getActivity(),
                tab,
                "testEmptySpace",
                R.id.contextmenu_share_page);

        ArgumentCaptor<ShareParams> shareParamsCaptor = ArgumentCaptor.forClass(ShareParams.class);
        ArgumentCaptor<ChromeShareExtras> chromeExtrasCaptor =
                ArgumentCaptor.forClass(ChromeShareExtras.class);
        verify(mShareDelegate)
                .share(
                        shareParamsCaptor.capture(),
                        chromeExtrasCaptor.capture(),
                        eq(ShareOrigin.CONTEXT_MENU));

        Assert.assertFalse(
                "Link being shared is empty.",
                TextUtils.isEmpty(shareParamsCaptor.getValue().getUrl()));
        Assert.assertEquals(
                "Link being shared is not the test page url.",
                mTestUrl,
                shareParamsCaptor.getValue().getUrl());
        Assert.assertTrue(
                "Share with share sheet expect to record the last used.",
                chromeExtrasCaptor.getValue().saveLastUsed());
    }

    @Test
    @MediumTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @DisabledTest(message = "https://crbug.com/553228809")
    @DisableFeatures({UiAndroidFeatures.ANDROID_WINDOW_OCCLUSION})
    public void testPrintPageLongPress() throws Exception {
        DeviceInput.setSupportsPrecisionPointerForTesting(true);
        Tab tab = mActivityTestRule.getActivityTab();
        switchToDesktopUserAgent(tab);
        when(mPrintingDelegate.isPrintingEnabled(any())).thenReturn(true);

        ContextMenuUtils.selectContextMenuItem(
                InstrumentationRegistry.getInstrumentation(),
                mActivityTestRule.getActivity(),
                tab,
                "testEmptySpace",
                R.id.contextmenu_print_page);

        verify(mPrintingDelegate).print(tab);
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.LENS_OVERLAY_ANDROID)
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    public void testContextMenuRetrievesPageOptions_LensOverlay() throws TimeoutException {
        GSAUtils.setFakePassableGsaEnvironmentForTesting(true);
        Tab tab = mActivityTestRule.getActivityTab();
        switchToDesktopUserAgent(tab);
        mMenuCoordinator = ContextMenuUtils.openContextMenu(tab, "testEmptySpace");

        Assert.assertNotNull(
                "Lens Overlay item should be present in the context menu",
                getMenuTitleFromItem(
                        mMenuCoordinator, R.id.contextmenu_search_tab_with_google_lens));
    }

    @Test
    @MediumTest
    @Restriction(DeviceFormFactor.DESKTOP)
    @DisabledTest(message = "https://crbug.com/445993228")
    @DisableFeatures({UiAndroidFeatures.ANDROID_WINDOW_OCCLUSION})
    public void testPrintPageRightClick() throws Exception {
        DeviceInput.setSupportsPrecisionPointerForTesting(true);
        Tab tab = mActivityTestRule.getActivityTab();
        when(mPrintingDelegate.isPrintingEnabled(any())).thenReturn(true);

        ContextMenuUtils.selectContextMenuItemFromRightClick(
                InstrumentationRegistry.getInstrumentation(),
                mActivityTestRule.getActivity(),
                tab,
                "testEmptySpace",
                R.id.contextmenu_print_page);

        verify(mPrintingDelegate).print(tab);
    }

    private void switchToDesktopUserAgent(Tab tab) {
        boolean needsSwitch =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> !TabUtils.isUsingDesktopUserAgent(tab.getWebContents()));

        if (!needsSwitch) return;

        // Switching the user agent reloads the same URL.
        Triggers.runOnUiThreadTo(() -> TabUtils.switchUserAgent(tab, /* switchToDesktop= */ true))
                .reach(WebPageStation.at(mTestUrl).loadedIn(tab));
        mActivityTestRule.assertWaitForPageScaleFactorMatch(PAGE_SCALE_FACTOR);
    }

    // TODO(benwgold): Add more test coverage for histogram recording of other context menu types.

    /**
     * Takes all the visible items on the menu and compares them to a the list of expected items.
     *
     * @param menu A context menu that is displaying visible items.
     * @param expectedItems A list of items that is expected to appear within a context menu. The
     *     list does not need to be ordered.
     */
    private void assertMenuItemsAreEqual(ContextMenuCoordinator menu, Integer... expectedItems) {
        List<Integer> actualItems = new ArrayList<>();
        for (int i = 0; i < menu.getCount(); i++) {
            if (menu.getItem(i).model.containsKey(MENU_ITEM_ID)) {
                actualItems.add(menu.getItem(i).model.get(MENU_ITEM_ID));
            }
        }

        assertThat(
                "Populated menu items were:" + getMenuTitles(menu),
                actualItems,
                Matchers.containsInAnyOrder(expectedItems));
    }

    private String getMenuTitles(ContextMenuCoordinator menu) {
        StringBuilder items = new StringBuilder();
        for (int i = 0; i < menu.getCount(); i++) {
            if (menu.getItem(i).model.containsKey(TITLE)) {
                items.append("\n").append(menu.getItem(i).model.get(TITLE));
            }
        }
        return items.toString();
    }

    private String getMenuTitleFromItem(ContextMenuCoordinator menu, int itemId) {
        StringBuilder itemName = new StringBuilder();
        for (int i = 0; i < menu.getCount(); i++) {
            if (menu.getItem(i).model.containsKey(MENU_ITEM_ID)) {
                if (menu.getItem(i).model.get(MENU_ITEM_ID) == itemId) {
                    itemName.append(menu.getItem(i).model.get(TITLE));
                    return itemName.toString();
                }
            }
        }
        return null;
    }

    /**
     * Adds items to the baseItems if the given condition is true.
     *
     * @param condition The condition to check for whether to add items or not.
     * @param baseItems The base list of items to add to.
     * @param additionalItems The additional items to add.
     * @return An array of items that has the additional items added if the condition is true.
     */
    private Integer[] addItemsIf(
            boolean condition, Integer[] baseItems, Integer[] additionalItems) {
        List<Integer> variableItems = new ArrayList<>();
        variableItems.addAll(Arrays.asList(baseItems));
        if (condition) {
            for (int i = 0; i < additionalItems.length; i++) variableItems.add(additionalItems[i]);
        }
        return variableItems.toArray(baseItems);
    }

    private Integer[] maybeAddPictureInPictureItem(Integer[] baseItems) {
        // The item is only shown when web Picture-in-Picture is enabled, which also requires
        // Android R. See ActivityTabWebContentsDelegateAndroid#isPictureInPictureEnabled.
        // TODO(crbug.com/568761242): Remove the SDK check once the minimum SDK is Android R+.
        return addItemsIf(
                VERSION.SDK_INT >= VERSION_CODES.R
                        && ThreadUtils.runOnUiThreadBlocking(
                                () -> PictureInPicture.isEnabled(mActivityTestRule.getActivity())),
                baseItems,
                new Integer[] {R.id.contextmenu_picture_in_picture});
    }

    private Integer[] maybeAddInspectElementItem(Integer[] baseItems) {
        return addItemsIf(
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                ContentFeatureMap.isEnabled(
                                                ContentFeatureList.ANDROID_DEV_TOOLS_FRONTEND)
                                        && DeviceFormFactor.isNonMultiDisplayContextOnTablet(
                                                mActivityTestRule.getActivity())),
                baseItems,
                new Integer[] {R.id.contextmenu_inspect_element});
    }

    private Integer[] maybeAddCopyVideoFrameItem(Integer[] baseItems) {
        return addItemsIf(
                ChromeFeatureList.sContextMenuCopyVideoFrame.isEnabled(),
                baseItems,
                new Integer[] {R.id.contextmenu_copy_video_frame});
    }

    private Integer[] maybeAddDownloadVideoFrameItem(Integer[] baseItems) {
        return addItemsIf(
                ChromeFeatureList.sContextMenuDownloadVideoFrame.isEnabled(),
                baseItems,
                new Integer[] {R.id.contextmenu_download_video_frame});
    }

    private void saveMediaFromContextMenu(
            String mediaDOMElement, int saveMenuID, String expectedFilename)
            throws TimeoutException, SecurityException, IOException {
        // Select "save [image/video]" in that menu.
        Tab tab = mActivityTestRule.getActivityTab();
        int callCount = mDownloadTestRule.getChromeDownloadCallCount();
        boolean isSaveAsEnabled =
                ChromeFeatureList.isEnabled(ChromeFeatureList.ENABLE_DOWNLOAD_SAVE_AS_CONTEXT_MENU)
                        || DeviceInfo.isDesktop();
        ContextMenuUtils.selectContextMenuItem(
                InstrumentationRegistry.getInstrumentation(),
                isSaveAsEnabled ? null : mActivityTestRule.getActivity(),
                tab,
                mediaDOMElement,
                saveMenuID);

        if (isSaveAsEnabled) {
            CriteriaHelper.pollUiThread(
                    () -> mActivityTestRule.getActivity().getModalDialogManager().isShowing());
            onView(withId(R.id.positive_button)).inRoot(isDialog()).perform(click());
        }

        // Wait for the download to complete and see if we got the right file
        Assert.assertTrue(mDownloadTestRule.waitForChromeDownloadToFinish(callCount));
        Assert.assertTrue(mDownloadTestRule.hasDownloaded(expectedFilename, null));
    }

    private String getClipboardText() throws Throwable {
        final AtomicReference<String> clipboardTextRef = new AtomicReference<>();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ClipboardManager clipMgr =
                            (ClipboardManager)
                                    mActivityTestRule
                                            .getActivity()
                                            .getSystemService(Context.CLIPBOARD_SERVICE);
                    ClipData clipData = clipMgr.getPrimaryClip();
                    Assert.assertNotNull("Primary clip is null", clipData);
                    Assert.assertTrue(
                            "Primary clip contains no items.", clipData.getItemCount() > 0);
                    clipboardTextRef.set(clipData.getItemAt(0).getText().toString());
                });
        return clipboardTextRef.get();
    }

    /**
     * Hardcode image bytes to non-null arbitrary data.
     *
     * @param extension Image file extension.
     */
    private void hardcodeTestImageForSharing(String extension) {
        // Use valid GIF bytes when copying to clipboard so Android's clipboard preview loader
        // can decode the image without failing.
        byte[] mockImageByteArray =
                TEST_GIF_IMAGE_FILE_EXTENSION.equals(extension)
                        ? TEST_GIF_IMAGE_BYTES
                        : "randomdata".getBytes();
        // See function javadoc for more context.
        ContextMenuNativeDelegateImpl.setHardcodedImageBytesForTesting(
                mockImageByteArray, extension);
    }

    private void assertStringContains(String subString, String superString) {
        Assert.assertTrue(
                "String '" + superString + "' does not contain '" + subString + "'",
                superString.contains(subString));
    }

    private void assertStringDoesNotContain(String subString, String superString) {
        Assert.assertFalse(
                "String '" + superString + "' contains '" + subString + "'",
                superString.contains(subString));
    }

    /**
     * Makes sure there are no files with names identical to the ones this test uses in the
     * downloads directory
     */
    private void deleteTestFiles() {
        mDownloadTestRule.deleteFilesInDownloadDirectory(TEST_FILES);
    }
}
