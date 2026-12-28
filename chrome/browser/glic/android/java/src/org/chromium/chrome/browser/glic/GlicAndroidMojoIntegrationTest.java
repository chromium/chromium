// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.glic;

import static org.junit.Assert.assertEquals;

import android.app.Activity;
import android.app.Instrumentation;
import android.content.Intent;
import android.view.View;

import androidx.test.filters.LargeTest;
import androidx.test.platform.app.InstrumentationRegistry;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisableLeakChecks;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicKeyedService.GlicInvocationSource;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tabbed_mode.TabbedRootUiCoordinator;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorSupplier;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetControllerProvider;
import org.chromium.components.browser_ui.util.ChromeItemPickerExtras;
import org.chromium.components.browser_ui.util.ChromeItemPickerUtils;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.test.util.JavaScriptUtils;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.ArrayList;
import java.util.List;

/** Java Integration tests for Glic Android native bottom sheet and JNI boundary. */
@DoNotBatch(reason = "Runs full C++ environment.")
@RunWith(ChromeJUnit4ClassRunner.class)
@CommandLineFlags.Add({
    // Glic guest page runs in an isolated storage partition which blocks cleartext
    // HTTP traffic by default on Android (ERR_CLEARTEXT_NOT_PERMITTED). The test
    // environment runs an HTTPS server instead; ignore cert errors for this local
    // test server.
    "ignore-certificate-errors"
})
@EnableFeatures({ChromeFeatureList.GLIC, ChromeFeatureList.TAB_BOTTOM_SHEET})
@DisableFeatures(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL)
// Pre-existing Activity leak in StartupSigninStateCheckController, hit by every
// test here because setUp() signs in.
// TODO(crbug.com/561654982): Remove once the signin leak is fixed.
@DisableLeakChecks("crbug.com/561654982")
public class GlicAndroidMojoIntegrationTest {
    // Increase polling timeout to reduce flakiness hopefully.
    private static final long MOJO_BINDING_TIMEOUT_MS = 10000L;
    private static final long MOJO_BINDING_POLLING_INTERVAL_MS = 100L;

    @Rule
    public FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    private GlicTestEnvironmentAndroid mTestEnv;
    private Tab mTab;

    @Before
    public void setUp() throws Exception {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    GlicEnabling.setEnabledForTesting(true, /* forwardToNative= */ true);
                    mTestEnv = new GlicTestEnvironmentAndroid();
                });

        mTab = mActivityTestRule.startOnBlankPage().getTab();
    }

    @After
    public void tearDown() {
        if (mTestEnv != null) {
            ThreadUtils.runOnUiThreadBlocking(() -> mTestEnv.destroy());
        }
    }

    /** Must be called on the UI thread. */
    private GlicKeyedService getService() {
        return GlicKeyedServiceFactory.getForProfile(mTab.getProfile());
    }

    private void waitForWebClientConnected() {
        CriteriaHelper.pollUiThread(
                () -> mTestEnv.isWebClientConnected() && mTestEnv.getGuestWebContents() != null,
                MOJO_BINDING_TIMEOUT_MS,
                MOJO_BINDING_POLLING_INTERVAL_MS);
    }

    private void toggleGlic(boolean open) {
        TabbedRootUiCoordinator coordinator =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                (TabbedRootUiCoordinator)
                                        mActivityTestRule
                                                .getActivity()
                                                .getRootUiCoordinatorForTesting());
        ThreadUtils.runOnUiThreadBlocking(
                () -> coordinator.toggleGlic(open, GlicInvocationSource.UNSUPPORTED));
        CriteriaHelper.pollUiThread(
                () -> coordinator.getTabBottomSheetManagerForTesting().isSheetShowing() == open,
                MOJO_BINDING_TIMEOUT_MS,
                MOJO_BINDING_POLLING_INTERVAL_MS);
    }

    /** Must be called on the UI thread. */
    private ModalDialogManager getModalDialogManager() {
        WindowAndroid windowAndroid = mActivityTestRule.getActivity().getWindowAndroid();
        return windowAndroid == null ? null : windowAndroid.getModalDialogManager();
    }

    /** Must be called on the UI thread. */
    private BottomSheetController getBottomSheetController() {
        WindowAndroid windowAndroid = mActivityTestRule.getActivity().getWindowAndroid();
        return windowAndroid == null ? null : BottomSheetControllerProvider.from(windowAndroid);
    }

    private String getLastPrompt() throws Exception {
        WebContents guestWebContents =
                ThreadUtils.runOnUiThreadBlocking(() -> mTestEnv.getGuestWebContents());
        Assert.assertNotNull(guestWebContents);
        String result =
                JavaScriptUtils.runJavascriptWithAsyncResult(
                        guestWebContents,
                        "(async () => {"
                                + "  const res = await window.glicTestClient.waitForPrompt();"
                                + "  window.domAutomationController.send(res);"
                                + "})();");
        if (result.startsWith("\"") && result.endsWith("\"") && result.length() >= 2) {
            result = result.substring(1, result.length() - 1);
        }
        return result;
    }

    @Test
    @LargeTest
    public void testMojoBindingAndInvoke() throws Throwable {
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        getService()
                                .invokeWithPrompt(
                                        mTab,
                                        mTab.getWebContents().getMainFrame(),
                                        "Hello from Java integration test!",
                                        GlicInvocationSource.UNSUPPORTED));

        // Wait until WebClient mojo connection has completed
        waitForWebClientConnected();

        // Assert that the Mojo WebClient received the prompt
        assertEquals("Hello from Java integration test!", getLastPrompt());
    }

    @Test
    @LargeTest
    public void testLatestChatInstanceRecovery() throws Throwable {
        // 1. Open Glic, type/invoke a prompt
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        getService()
                                .invokeWithPrompt(
                                        mTab,
                                        mTab.getWebContents().getMainFrame(),
                                        "State preservation test",
                                        GlicInvocationSource.UNSUPPORTED));
        waitForWebClientConnected();
        assertEquals("State preservation test", getLastPrompt());

        // 2. Close bottom sheet (releasing the view container)
        toggleGlic(false);

        // 3. Re-open Glic
        toggleGlic(true);
        waitForWebClientConnected();

        // 4. Assert that the guest instance state has been preserved (the prompt still exists)
        assertEquals("State preservation test", getLastPrompt());
    }

    @Test
    @LargeTest
    public void testShowExperimentalOptInDialogAndDismissViaCloseButton() throws Throwable {
        ThreadUtils.runOnUiThreadBlocking(
                () -> getService().showExperimentalOptInDialogForTesting(mTab));

        CriteriaHelper.pollUiThread(
                () -> {
                    ModalDialogManager modalDialogManager = getModalDialogManager();
                    BottomSheetController bottomSheetController = getBottomSheetController();
                    return (modalDialogManager != null && modalDialogManager.isShowing())
                            || (bottomSheetController != null
                                    && bottomSheetController.getCurrentSheetContent() != null);
                });

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    View customView = null;
                    ModalDialogManager modalDialogManager = getModalDialogManager();
                    if (modalDialogManager != null && modalDialogManager.isShowing()) {
                        PropertyModel model = modalDialogManager.getCurrentDialogForTest();
                        Assert.assertNotNull(model);
                        customView = model.get(ModalDialogProperties.CUSTOM_VIEW);
                    } else {
                        BottomSheetController bottomSheetController = getBottomSheetController();
                        Assert.assertNotNull(bottomSheetController);
                        Assert.assertNotNull(bottomSheetController.getCurrentSheetContent());
                        customView =
                                bottomSheetController.getCurrentSheetContent().getContentView();
                    }
                    Assert.assertNotNull(customView);
                    View closeButton = customView.findViewById(R.id.glic_modal_close_button);
                    Assert.assertNotNull(closeButton);
                    closeButton.performClick();
                });

        CriteriaHelper.pollUiThread(
                () -> {
                    ModalDialogManager modalDialogManager = getModalDialogManager();
                    BottomSheetController bottomSheetController = getBottomSheetController();
                    boolean modalShowing =
                            modalDialogManager != null && modalDialogManager.isShowing();
                    boolean sheetShowing =
                            bottomSheetController != null
                                    && bottomSheetController.getCurrentSheetContent() != null;
                    return !modalShowing && !sheetShowing;
                });
    }

    @Test
    @LargeTest
    public void testShareAndUnshareTabsAndRecentlyActiveInstances() throws Throwable {
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        getService()
                                .invokeWithConversation(
                                        mTab, "test-conv-1", GlicInvocationSource.UNSUPPORTED));
        waitForWebClientConnected();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    GlicKeyedService service = getService();
                    List<ConversationInfo> recent = service.getRecentlyActiveInstances(10);
                    assertEquals(1, recent.size());
                    String instanceId = recent.get(0).instanceId;
                    Assert.assertFalse(instanceId.isEmpty());

                    List<Tab> tabs = List.of(mTab);
                    service.unshareTabs(tabs);
                    Assert.assertFalse(service.isTabPinnedToAnyInstance(tabs));

                    service.shareTabs(
                            tabs,
                            instanceId,
                            /* newConversation= */ false,
                            GlicInvocationSource.UNSUPPORTED);
                    Assert.assertTrue(service.isTabPinnedToAnyInstance(tabs));

                    service.unshareTabs(tabs);
                    Assert.assertFalse(service.isTabPinnedToAnyInstance(tabs));
                });
    }

    @Test
    @LargeTest
    public void testInvokeWithConversation_NullTab_DoesNotOpenGlic() {
        // Glic is a bottom sheet on a tab, so a tab-less call opens nothing.
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        getService()
                                .invokeWithConversation(
                                        /* tab= */ null,
                                        "test-conv-null-tab",
                                        GlicInvocationSource.UNSUPPORTED));
        // Instances are created synchronously, so a tab-less call that opened Glic shows one here.
        ThreadUtils.runOnUiThreadBlocking(
                () -> assertEquals(0, getService().getRecentlyActiveInstances(10).size()));

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        getService()
                                .invokeWithConversation(
                                        mTab, "test-conv-1", GlicInvocationSource.UNSUPPORTED));
        waitForWebClientConnected();

        ThreadUtils.runOnUiThreadBlocking(
                () -> assertEquals(1, getService().getRecentlyActiveInstances(10).size()));
        CriteriaHelper.pollUiThread(
                this::isGlicSheetShowing,
                MOJO_BINDING_TIMEOUT_MS,
                MOJO_BINDING_POLLING_INTERVAL_MS);
    }

    /** Must be called on the UI thread. */
    private boolean isGlicSheetShowing() {
        TabbedRootUiCoordinator coordinator =
                (TabbedRootUiCoordinator)
                        mActivityTestRule.getActivity().getRootUiCoordinatorForTesting();
        return coordinator.getTabBottomSheetManagerForTesting().isSheetShowing();
    }

    /**
     * Stubs the Chrome item picker activity: records its launch intent and returns {@code result}
     * without starting it.
     */
    private static class ItemPickerMonitor extends Instrumentation.ActivityMonitor {
        private final Instrumentation.ActivityResult mResult;
        private volatile Intent mLaunchIntent;

        ItemPickerMonitor(Instrumentation.ActivityResult result) {
            mResult = result;
        }

        @Override
        public Instrumentation.ActivityResult onStartActivity(Intent intent) {
            if (intent.getComponent() == null
                    || !ChromeItemPickerUtils.ACTIVITY_CLASS_NAME.equals(
                            intent.getComponent().getClassName())) {
                return null;
            }
            mLaunchIntent = intent;
            return mResult;
        }
    }

    private static Instrumentation.ActivityResult pickerResult(List<Tab> selectedTabs) {
        ArrayList<Integer> ids = new ArrayList<>();
        for (Tab tab : selectedTabs) {
            ids.add(tab.getId());
        }
        Intent data = new Intent();
        data.putIntegerArrayListExtra(ChromeItemPickerExtras.EXTRA_ATTACHMENT_TAB_IDS, ids);
        return new Instrumentation.ActivityResult(Activity.RESULT_OK, data);
    }

    /**
     * Opens a second tab, reselects {@link #mTab}, opens Glic on it and pins only {@link #mTab}.
     *
     * @return The second tab, which is unpinned.
     */
    private Tab setUpTabPicker() {
        Tab secondTab = mActivityTestRule.loadUrlInNewTab("about:blank");
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        TabModelUtils.selectTabById(
                                mActivityTestRule.getActivity().getTabModelSelector(),
                                mTab.getId(),
                                TabSelectionType.FROM_USER));
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        getService()
                                .invokeWithConversation(
                                        mTab, "test-conv-1", GlicInvocationSource.UNSUPPORTED));
        waitForWebClientConnected();
        CriteriaHelper.pollUiThread(
                () ->
                        isGlicSheetShowing()
                                && mTestEnv.getGuestWebContents() != null
                                && mTestEnv.getGuestWebContents().getTopLevelNativeWindow() != null,
                MOJO_BINDING_TIMEOUT_MS,
                MOJO_BINDING_POLLING_INTERVAL_MS);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    GlicKeyedService service = getService();
                    // The picker resolves tab ids against the window of the Glic web client,
                    // which is the ThinWebView's own window; it must expose the host activity's
                    // tab model selector.
                    Assert.assertSame(
                            mActivityTestRule.getActivity().getTabModelSelector(),
                            TabModelSelectorSupplier.getValueOrNullFrom(
                                    mTestEnv.getGuestWebContents().getTopLevelNativeWindow()));

                    List<ConversationInfo> recent = service.getRecentlyActiveInstances(10);
                    assertEquals(1, recent.size());
                    String instanceId = recent.get(0).instanceId;
                    service.unshareTabs(List.of(mTab, secondTab));
                    service.shareTabs(
                            List.of(mTab),
                            instanceId,
                            /* newConversation= */ false,
                            GlicInvocationSource.UNSUPPORTED);
                    Assert.assertTrue(service.isTabPinnedToAnyInstance(List.of(mTab)));
                    Assert.assertFalse(service.isTabPinnedToAnyInstance(List.of(secondTab)));
                });
        return secondTab;
    }

    /** Calls openPinnedTabPicker() from the web client and waits for it to resolve. */
    private void openPinnedTabPicker(ItemPickerMonitor monitor) throws Exception {
        Instrumentation instrumentation = InstrumentationRegistry.getInstrumentation();
        instrumentation.addMonitor(monitor);
        try {
            WebContents guestWebContents =
                    ThreadUtils.runOnUiThreadBlocking(() -> mTestEnv.getGuestWebContents());
            String result =
                    JavaScriptUtils.runJavascriptWithAsyncResult(
                            guestWebContents,
                            "(async () => {"
                                    + "  try {"
                                    + "    await"
                                    + " window.glicTestClient.browserHost.openPinnedTabPicker();"
                                    + "    window.domAutomationController.send('done');"
                                    + "  } catch (e) {"
                                    + "    window.domAutomationController.send(String(e));"
                                    + "  }"
                                    + "})();");
            assertEquals("\"done\"", result);
        } finally {
            instrumentation.removeMonitor(monitor);
        }
        assertEquals(1, monitor.getHits());
    }

    private boolean isPinned(Tab tab) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> getService().isTabPinnedToAnyInstance(List.of(tab)));
    }

    @Test
    @LargeTest
    // OpenPinnedTabPicker is a no-op on desktop Android.
    @Restriction(DeviceFormFactor.PHONE_OR_TABLET)
    public void testOpenPinnedTabPicker_ConfirmSelection_UpdatesPinnedTabs() throws Exception {
        Tab secondTab = setUpTabPicker();
        ItemPickerMonitor monitor = new ItemPickerMonitor(pickerResult(List.of(secondTab)));

        openPinnedTabPicker(monitor);

        assertEquals(
                List.of(mTab.getId()),
                monitor.mLaunchIntent.getIntegerArrayListExtra(
                        ChromeItemPickerExtras.EXTRA_PRESELECTED_TAB_IDS));
        Assert.assertFalse(isPinned(mTab));
        Assert.assertTrue(isPinned(secondTab));
    }

    @Test
    @LargeTest
    // OpenPinnedTabPicker is a no-op on desktop Android.
    @Restriction(DeviceFormFactor.PHONE_OR_TABLET)
    public void testOpenPinnedTabPicker_Cancel_KeepsPinnedTabs() throws Exception {
        Tab secondTab = setUpTabPicker();
        ItemPickerMonitor monitor =
                new ItemPickerMonitor(
                        new Instrumentation.ActivityResult(Activity.RESULT_CANCELED, null));

        openPinnedTabPicker(monitor);

        Assert.assertTrue(isPinned(mTab));
        Assert.assertFalse(isPinned(secondTab));
    }

    @Test
    @LargeTest
    // OpenPinnedTabPicker is a no-op on desktop Android.
    @Restriction(DeviceFormFactor.PHONE_OR_TABLET)
    public void testOpenPinnedTabPicker_DeselectAll_UnpinsTabs() throws Exception {
        Tab secondTab = setUpTabPicker();
        ItemPickerMonitor monitor = new ItemPickerMonitor(pickerResult(List.of()));

        openPinnedTabPicker(monitor);

        Assert.assertFalse(isPinned(mTab));
        Assert.assertFalse(isPinned(secondTab));
    }
}
