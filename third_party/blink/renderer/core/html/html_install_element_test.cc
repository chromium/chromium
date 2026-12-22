// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/html/html_install_element.h"

#include "base/containers/span.h"
#include "base/functional/function_ref.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/mojom/web_install/web_install.mojom-blink.h"
#include "third_party/blink/public/strings/grit/permission_element_strings.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_install_result.h"
#include "third_party/blink/renderer/core/css/css_property_names.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/document_encoding_data.h"
#include "third_party/blink/renderer/core/dom/document_init.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/dom/events/native_event_listener.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/frame/frame_test_helpers.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/frame/web_local_frame_impl.h"
#include "third_party/blink/renderer/core/geometry/dom_rect.h"
#include "third_party/blink/renderer/core/html/html_permission_element_test_helper.h"
#include "third_party/blink/renderer/core/html/install_result_event.h"
#include "third_party/blink/renderer/core/html/shadow/shadow_element_names.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/intersection_observer/intersection_observer.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/core/testing/wait_for_event.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/testing_platform_support.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"

namespace blink {

using mojom::blink::PermissionDescriptor;
using mojom::blink::PermissionDescriptorPtr;
using mojom::blink::PermissionName;
using mojom::blink::PermissionObserver;
using mojom::blink::PermissionService;
using MojoPermissionStatus = mojom::blink::PermissionStatus;

namespace {

constexpr char kInstallString[] = "Install";
constexpr char kLaunchString[] = "Launch";
constexpr char kExampleSite[] = "https://site.example/app.manifest";
constexpr double kInitialFontSizePx = 16;
constexpr double kScaleFactor = 2;
constexpr double kGeometryTolerance = 0.01;

// Result strings for InstallResultEvent.
constexpr char kResultSuccess[] = "success";
constexpr char kResultAborted[] = "aborted";
constexpr char kResultInvalidData[] = "invalid-data";

String ResourceIdToString(int resource_id) {
  switch (resource_id) {
    case IDS_PERMISSION_REQUEST_INSTALL:
      return kInstallString;
    case IDS_PERMISSION_REQUEST_LAUNCH:
      return kLaunchString;
    default:
      return "";
  }
}

class LocalePlatformSupport : public TestingPlatformSupport {
 public:
  WebString QueryLocalizedString(int resource_id) override {
    if (ResourceIdToString(resource_id).empty()) {
      return TestingPlatformSupport::QueryLocalizedString(resource_id);
    }
    return ResourceIdToString(resource_id);
  }
};

class MockWebInstallService : public mojom::blink::WebInstallService {
 public:
  MockWebInstallService() = default;
  ~MockWebInstallService() override = default;

  void BindHandle(mojo::ScopedMessagePipeHandle handle) {
    receivers_.Add(this, mojo::PendingReceiver<mojom::blink::WebInstallService>(
                             std::move(handle)));
  }

  // mojom::blink::WebInstallService impl:
  void IsInstalled(mojom::blink::ManifestInstallOptionsPtr options,
                   IsInstalledCallback callback) override {
    std::move(callback).Run(false);
  }

  void InstallFromManifest(mojom::blink::ManifestInstallOptionsPtr options,
                           InstallFromManifestCallback callback) override {
    NOTIMPLEMENTED();
  }

  void ElementInstallFromManifest(
      mojom::blink::ManifestInstallOptionsPtr options,
      InstallFromManifestCallback callback) override {
    CHECK(!manifest_callback_) << "Keep the tests simple: one call at a time.";
    ++call_count_;
    manifest_options_ = std::move(options);
    manifest_callback_ = std::move(callback);
    called_.SetValue();
  }

  // Test helpers:
  void WaitForCall() { EXPECT_TRUE(called_.Wait()); }
  bool WasCalled() const { return !manifest_callback_.is_null(); }
  int CallCount() const { return call_count_; }

  void RespondManifestWithSuccess() {
    CHECK(manifest_callback_);
    std::move(manifest_callback_)
        .Run(mojom::blink::WebInstallServiceResult::kSuccess);
    called_.Clear();
  }

  void RespondManifestWithAbortError() {
    CHECK(manifest_callback_);
    std::move(manifest_callback_)
        .Run(mojom::blink::WebInstallServiceResult::kAbortError);
    called_.Clear();
  }

  void RespondManifestWithDataError() {
    CHECK(manifest_callback_);
    std::move(manifest_callback_)
        .Run(mojom::blink::WebInstallServiceResult::kDataError);
    called_.Clear();
  }

  void RespondManifestWithMissingActivationError() {
    ASSERT_TRUE(manifest_callback_);
    std::move(manifest_callback_)
        .Run(mojom::blink::WebInstallServiceResult::kMissingActivationError);
    called_.Clear();
  }

  void DisconnectReceivers() {
    receivers_.Clear();
    manifest_callback_.Reset();
    called_.Clear();
  }

  const mojom::blink::ManifestInstallOptionsPtr& manifest_options() const {
    return manifest_options_;
  }

 private:
  mojo::ReceiverSet<mojom::blink::WebInstallService> receivers_;
  mojom::blink::ManifestInstallOptionsPtr manifest_options_;
  InstallFromManifestCallback manifest_callback_;
  base::test::TestFuture<void> called_;
  int call_count_ = 0;
};

}  // namespace

class HTMLInstallElementTestBase : public PageTestBase {
 protected:
  explicit HTMLInstallElementTestBase()
      : PageTestBase(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void WaitForElementRegistration(HTMLInstallElement* element) {
    GetDocument().body()->AppendChild(element);
    GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
    GetDocument().View()->UpdateAllLifecyclePhasesForTest();
    WaitForPermissionElementRegistration(element);
  }

  InstallResultEvent* WaitForInstallResultEvent(HTMLInstallElement* element) {
    auto* wait = MakeGarbageCollected<WaitForEvent>(
        element, event_type_names::kInstallresult);
    return static_cast<InstallResultEvent*>(wait->GetLastEvent());
  }

  void CheckInnerText(HTMLInstallElement* element,
                      const String& expected_text) {
    GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
    GetDocument().View()->UpdateAllLifecyclePhasesForTest();
    base::RunLoop run_loop;
    // `UpdateText` is called via `PostTask`, so `innerText` is checked within a
    // `PostTask` to ensure it's updated.
    GetDocument()
        .GetTaskRunner(TaskType::kInternalDefault)
        ->PostTask(
            FROM_HERE,
            blink::BindOnce(
                [](HTMLInstallElement* element, const String& expected_text,
                   base::RepeatingClosure quit_closure) {
                  EXPECT_EQ(
                      expected_text,
                      element->permission_text_span_for_testing()->innerText());
                  quit_closure.Run();
                },
                WeakPersistent(element), expected_text,
                run_loop.QuitClosure()));
    run_loop.Run();
  }

  void SetUp() override {
    PageTestBase::SetUp();
    scoped_feature_list_.InitAndEnableFeature(blink::features::kInstallElement);
    GetFrame().GetBrowserInterfaceBroker().SetBinderForTesting(
        PermissionService::Name_,
        blink::BindRepeating(
            &PermissionElementTestPermissionService::BindHandle,
            base::Unretained(&permission_service_)));
    GetFrame().GetBrowserInterfaceBroker().SetBinderForTesting(
        mojom::blink::WebInstallService::Name_,
        blink::BindRepeating(&MockWebInstallService::BindHandle,
                             base::Unretained(&web_install_service_)));
  }

  // Appends `element`, updates layout, and drains immediate Mojo registration
  // messages.
  void AppendAndRegisterElement(HTMLInstallElement* element) {
    GetDocument().body()->AppendChild(element);
    GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
    GetDocument().View()->UpdateAllLifecyclePhasesForTest();
    ASSERT_TRUE(DrainImmediateTasksUntil([element]() {
      return element->is_registered_in_browser_process_for_testing();
    }));
  }

  // `base::test::RunUntil()` fast-forwards `MOCK_TIME` delayed timers before
  // firing `on_next_idle_callbacks`, causing timeouts under
  // `--gtest_repeat=20`.
  static bool DrainImmediateTasksUntil(base::FunctionRef<bool()> predicate) {
    constexpr int kMaxIterations = 100;
    for (int i = 0; i < kMaxIterations && !predicate(); ++i) {
      FlushMainThreadTasks();
    }
    return predicate();
  }

  void TearDown() override {
    GetFrame().GetBrowserInterfaceBroker().SetBinderForTesting(
        PermissionService::Name_, {});
    GetFrame().GetBrowserInterfaceBroker().SetBinderForTesting(
        mojom::blink::WebInstallService::Name_, {});
    PageTestBase::TearDown();
  }

 public:
  static bool IsClickingEnabledForTesting(HTMLInstallElement* element) {
    return element->IsClickingEnabled();
  }

  static bool HasBlockingPendingRequestForTesting(HTMLInstallElement* element) {
    return element->HasBlockingPendingRequest();
  }

  static void FlushMainThreadTasks() {
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

 protected:
  MockWebInstallService web_install_service_;

 private:
  PermissionElementTestPermissionService permission_service_;
  ScopedTestingPlatformSupport<LocalePlatformSupport> support_;
  base::test::ScopedFeatureList scoped_feature_list_;
  ScopedInstallElementForTest scoped_feature_{true};
  // We need this to test activation behavior in the unit testing framework
  // without doing a thrilling amount of setup.
  ScopedBypassPepcSecurityForTestingForTest bypass_pepc_security_for_testing_{
      true};
};

TEST_F(HTMLInstallElementTestBase, Type) {
  HTMLInstallElement* element =
      MakeGarbageCollected<HTMLInstallElement>(GetDocument());
  EXPECT_EQ(AtomicString("install"), element->GetType());
}

TEST_F(HTMLInstallElementTestBase, RenderedText) {
  HTMLInstallElement* element =
      MakeGarbageCollected<HTMLInstallElement>(GetDocument());

  WaitForElementRegistration(element);

  CheckInnerText(element, kInstallString);
}

TEST_F(HTMLInstallElementTestBase, InstallIconScalesWithFontSize) {
  // Configure the element with an initial font size.
  HTMLInstallElement* element =
      MakeGarbageCollected<HTMLInstallElement>(GetDocument());
  element->SetInlineStyleProperty(CSSPropertyID::kFontSize, kInitialFontSizePx,
                                  CSSPrimitiveValue::UnitType::kPixels);
  WaitForElementRegistration(element);

  // Grab the shadow root and permission icon elements.
  ShadowRoot* shadow_root = element->UserAgentShadowRoot();
  ASSERT_TRUE(shadow_root);
  Element* permission_icon =
      shadow_root->getElementById(shadow_element_names::kIdPermissionIcon);
  ASSERT_TRUE(permission_icon);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return permission_icon->firstElementChild(); }));
  Element* svg = permission_icon->firstElementChild();

  // Verify the initial dimensions.
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  DOMRect* initial_icon_rect = permission_icon->GetBoundingClientRect();
  DOMRect* initial_svg_rect = svg->GetBoundingClientRect();
  EXPECT_GT(initial_svg_rect->width(), 0);
  EXPECT_GT(initial_svg_rect->height(), 0);
  EXPECT_NEAR(initial_icon_rect->width(), initial_svg_rect->width(),
              kGeometryTolerance);
  EXPECT_NEAR(initial_icon_rect->height(), initial_svg_rect->height(),
              kGeometryTolerance);

  // Scale the font size and verify that the icon scales accordingly.
  element->SetInlineStyleProperty(CSSPropertyID::kFontSize,
                                  kInitialFontSizePx * kScaleFactor,
                                  CSSPrimitiveValue::UnitType::kPixels);
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  DOMRect* scaled_icon_rect = permission_icon->GetBoundingClientRect();
  DOMRect* scaled_svg_rect = svg->GetBoundingClientRect();
  EXPECT_NEAR(scaled_icon_rect->width(), scaled_svg_rect->width(),
              kGeometryTolerance);
  EXPECT_NEAR(scaled_icon_rect->height(), scaled_svg_rect->height(),
              kGeometryTolerance);
  EXPECT_NEAR(initial_svg_rect->width() * kScaleFactor,
              scaled_svg_rect->width(), kGeometryTolerance);
  EXPECT_NEAR(initial_svg_rect->height() * kScaleFactor,
              scaled_svg_rect->height(), kGeometryTolerance);
}

TEST_F(HTMLInstallElementTestBase, LaunchIconScalesWithFontSize) {
  // Configure the element with an initial font size.
  HTMLInstallElement* element =
      MakeGarbageCollected<HTMLInstallElement>(GetDocument());
  element->SetInlineStyleProperty(CSSPropertyID::kFontSize, kInitialFontSizePx,
                                  CSSPrimitiveValue::UnitType::kPixels);
  WaitForElementRegistration(element);

  // Grab the shadow root and permission icon elements.
  ShadowRoot* shadow_root = element->UserAgentShadowRoot();
  ASSERT_TRUE(shadow_root);
  Element* permission_icon =
      shadow_root->getElementById(shadow_element_names::kIdPermissionIcon);
  ASSERT_TRUE(permission_icon);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return permission_icon->firstElementChild(); }));
  Element* install_svg = permission_icon->firstElementChild();

  // Trigger the installed state and wait for the launch icon.
  element->OnIsInstalledResult(true);
  CheckInnerText(element, kLaunchString);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return permission_icon->firstElementChild() != install_svg; }));
  ASSERT_TRUE(element->show_as_launch());

  // Verify the initial dimensions of the launch icon.
  Element* launch_svg = permission_icon->firstElementChild();
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  DOMRect* initial_icon_rect = permission_icon->GetBoundingClientRect();
  DOMRect* initial_svg_rect = launch_svg->GetBoundingClientRect();
  EXPECT_GT(initial_svg_rect->width(), 0);
  EXPECT_GT(initial_svg_rect->height(), 0);
  EXPECT_NEAR(initial_icon_rect->width(), initial_svg_rect->width(),
              kGeometryTolerance);
  EXPECT_NEAR(initial_icon_rect->height(), initial_svg_rect->height(),
              kGeometryTolerance);

  // Scale the font size and verify that the launch icon scales accordingly.
  element->SetInlineStyleProperty(CSSPropertyID::kFontSize,
                                  kInitialFontSizePx * kScaleFactor,
                                  CSSPrimitiveValue::UnitType::kPixels);
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  DOMRect* scaled_icon_rect = permission_icon->GetBoundingClientRect();
  DOMRect* scaled_svg_rect = launch_svg->GetBoundingClientRect();
  EXPECT_NEAR(scaled_icon_rect->width(), scaled_svg_rect->width(),
              kGeometryTolerance);
  EXPECT_NEAR(scaled_icon_rect->height(), scaled_svg_rect->height(),
              kGeometryTolerance);
  EXPECT_NEAR(initial_svg_rect->width() * kScaleFactor,
              scaled_svg_rect->width(), kGeometryTolerance);
  EXPECT_NEAR(initial_svg_rect->height() * kScaleFactor,
              scaled_svg_rect->height(), kGeometryTolerance);
}

TEST_F(HTMLInstallElementTestBase, InstalledStateHiddenInCanvasSubtree) {
  ScopedCanvasDrawElementForTest canvas_draw_element_enabled(true);

  auto* canvas = GetDocument().CreateRawElement(html_names::kCanvasTag);
  canvas->setAttribute(html_names::kContentAttr, AtomicString("drawable"));
  HTMLInstallElement* element =
      MakeGarbageCollected<HTMLInstallElement>(GetDocument());
  ShadowRoot* shadow_root = element->UserAgentShadowRoot();
  ASSERT_TRUE(shadow_root);
  Element* permission_icon =
      shadow_root->getElementById(shadow_element_names::kIdPermissionIcon);
  ASSERT_TRUE(permission_icon);

  canvas->AppendChild(element);
  GetDocument().body()->AppendChild(canvas);

  // Simulate an installed-state appearance update running before style recalc
  // (when `HasInCanvasSubtreeStyle()` is still false).
  element->UpdateAppearanceTask(true);
  Element* launch_svg = permission_icon->firstElementChild();
  ASSERT_TRUE(launch_svg);
  ASSERT_EQ(kLaunchString,
            element->permission_text_span_for_testing()->textContent());
  ASSERT_TRUE(element->show_as_launch());

  // The lifecycle update must clear the installed text and icon synchronously
  // before paint (without waiting for a posted task), so they can never be
  // painted into the canvas.
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(element->HasInCanvasSubtreeStyle());
  EXPECT_FALSE(element->show_as_launch());
  EXPECT_EQ(kInstallString,
            element->permission_text_span_for_testing()->innerText());
  EXPECT_TRUE(permission_icon->firstElementChild());
  EXPECT_NE(launch_svg, permission_icon->firstElementChild());
  WaitForPermissionElementRegistration(element);
  CheckInnerText(element, kInstallString);

  element->OnIsInstalledResult(true);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return element->show_as_launch(); }));
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(kInstallString,
            element->permission_text_span_for_testing()->innerText());
  EXPECT_FALSE(element->show_as_launch());

  // A queued appearance task may have captured the installed state before the
  // element entered the canvas subtree.
  element->UpdateAppearanceTask(true);
  ASSERT_TRUE(element->show_as_launch());
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(kInstallString,
            element->permission_text_span_for_testing()->innerText());
  EXPECT_FALSE(element->show_as_launch());
}

TEST_F(HTMLInstallElementTestBase,
       InstalledStateClearedWhenMovedIntoCanvasSubtree) {
  ScopedCanvasDrawElementForTest canvas_draw_element_enabled(true);

  HTMLInstallElement* element =
      MakeGarbageCollected<HTMLInstallElement>(GetDocument());
  WaitForElementRegistration(element);
  ShadowRoot* shadow_root = element->UserAgentShadowRoot();
  ASSERT_TRUE(shadow_root);
  Element* permission_icon =
      shadow_root->getElementById(shadow_element_names::kIdPermissionIcon);
  ASSERT_TRUE(permission_icon);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return permission_icon->firstElementChild(); }));
  Element* install_svg = permission_icon->firstElementChild();

  element->OnIsInstalledResult(true);
  CheckInnerText(element, kLaunchString);
  Element* launch_svg = permission_icon->firstElementChild();
  ASSERT_TRUE(launch_svg);
  ASSERT_NE(install_svg, launch_svg);
  ASSERT_TRUE(element->show_as_launch());

  auto* canvas = GetDocument().CreateRawElement(html_names::kCanvasTag);
  canvas->setAttribute(html_names::kContentAttr, AtomicString("drawable"));
  GetDocument().body()->AppendChild(canvas);
  canvas->AppendChild(element);
  GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);

  ASSERT_TRUE(element->HasInCanvasSubtreeStyle());
  // Clearing is deferred from style recalc to pre-paint in the lifecycle.
  EXPECT_TRUE(element->show_as_launch());

  // The installed state must be cleared synchronously during the lifecycle
  // before paint, without waiting for a posted task.
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(element->show_as_launch());
  EXPECT_EQ(kInstallString,
            element->permission_text_span_for_testing()->innerText());
  EXPECT_TRUE(permission_icon->firstElementChild());
  EXPECT_NE(launch_svg, permission_icon->firstElementChild());
}

TEST_F(HTMLInstallElementTestBase, ActivationSuccess) {
  HTMLInstallElement* element =
      MakeGarbageCollected<HTMLInstallElement>(GetDocument());
  WaitForElementRegistration(element);

  element->DispatchSimulatedClick(nullptr);

  // The manifest install method should be called.
  web_install_service_.WaitForCall();

  // No install target was specified, so no options were sent to the service.
  EXPECT_TRUE(web_install_service_.manifest_options().is_null());

  // Success should trigger an `installresult` event with result "success".
  web_install_service_.RespondManifestWithSuccess();
  InstallResultEvent* event = WaitForInstallResultEvent(element);
  ASSERT_TRUE(event);
  EXPECT_EQ(kResultSuccess, event->result().AsString());
}

TEST_F(HTMLInstallElementTestBase, ActivationAborted) {
  HTMLInstallElement* element =
      MakeGarbageCollected<HTMLInstallElement>(GetDocument());
  WaitForElementRegistration(element);

  element->DispatchSimulatedClick(nullptr);

  // The manifest install method should be called.
  web_install_service_.WaitForCall();

  // No install target was specified, so no options were sent to the service.
  EXPECT_TRUE(web_install_service_.manifest_options().is_null());

  // AbortError should trigger an `installresult` event with result "aborted".
  web_install_service_.RespondManifestWithAbortError();
  InstallResultEvent* event = WaitForInstallResultEvent(element);
  ASSERT_TRUE(event);
  EXPECT_EQ(kResultAborted, event->result().AsString());
}

// installurl has been removed but still need to be handled gracefully.
TEST_F(HTMLInstallElementTestBase, InstallurlWithManifestReturnsInvalidData) {
  HTMLInstallElement* element =
      MakeGarbageCollected<HTMLInstallElement>(GetDocument());
  element->setAttribute(html_names::kInstallurlAttr,
                        AtomicString(kExampleSite));
  element->setAttribute(html_names::kManifestAttr, AtomicString(kExampleSite));
  element->setAttribute(html_names::kManifestidAttr,
                        AtomicString(kExampleSite));
  WaitForElementRegistration(element);

  element->DispatchSimulatedClick(nullptr);

  InstallResultEvent* event = WaitForInstallResultEvent(element);
  ASSERT_TRUE(event);
  EXPECT_EQ(kResultInvalidData, event->result().AsString());
  EXPECT_FALSE(web_install_service_.WasCalled());
}

// The `oninstallresult` content attribute should map to the `installresult`
// event.
TEST_F(HTMLInstallElementTestBase, OnInstallResultContentAttribute) {
  EXPECT_EQ(event_type_names::kInstallresult,
            HTMLElement::EventNameForAttributeName(
                html_names::kOninstallresultAttr, *GetDocument().body()));
}

// SimTest-based fixture that loads a real page so content-attribute event
// handlers compile and execute as JavaScript.
class HTMLInstallElementFiringSimTest : public SimTest {
 protected:
  void SetUp() override {
    SimTest::SetUp();
    MainFrame().GetFrame()->GetBrowserInterfaceBroker().SetBinderForTesting(
        PermissionService::Name_,
        blink::BindRepeating(
            &PermissionElementTestPermissionService::BindHandle,
            base::Unretained(&permission_service_)));
    MainFrame().GetFrame()->GetBrowserInterfaceBroker().SetBinderForTesting(
        mojom::blink::WebInstallService::Name_,
        blink::BindRepeating(&MockWebInstallService::BindHandle,
                             base::Unretained(&web_install_service_)));
  }

  void TearDown() override {
    MainFrame().GetFrame()->GetBrowserInterfaceBroker().SetBinderForTesting(
        PermissionService::Name_, {});
    MainFrame().GetFrame()->GetBrowserInterfaceBroker().SetBinderForTesting(
        mojom::blink::WebInstallService::Name_, {});
    SimTest::TearDown();
  }

  Vector<String>& ConsoleMessages() {
    return static_cast<frame_test_helpers::TestWebFrameClient*>(
               MainFrame().Client())
        ->ConsoleMessages();
  }

  MockWebInstallService web_install_service_;

 private:
  PermissionElementTestPermissionService permission_service_;
  base::test::ScopedFeatureList scoped_feature_list_{
      blink::features::kInstallElement};
  ScopedInstallElementForTest scoped_install_feature_{true};
  ScopedBypassPepcSecurityForTestingForTest bypass_pepc_security_for_testing_{
      true};
};

// The `oninstallresult` content-attribute handler should execute as JavaScript
// when the `installresult` event is dispatched.
TEST_F(HTMLInstallElementFiringSimTest, OnInstallResultContentAttributeFires) {
  SimRequest resource("https://example.test", "text/html");
  LoadURL("https://example.test");
  resource.Complete(R"HTML(
    <body>
      <install id='i'
        style='display:inline-block; width:100px; height:30px'
        oninstallresult="console.log('installresult: ' + event.result)">
      </install>
    </body>
  )HTML");

  Compositor().BeginFrame();
  auto* element = To<HTMLInstallElement>(
      GetDocument().QuerySelector(AtomicString("install")));
  ASSERT_TRUE(element);
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  WaitForPermissionElementRegistration(element);

  element->DispatchSimulatedClick(nullptr);
  web_install_service_.WaitForCall();
  web_install_service_.RespondManifestWithSuccess();

  EXPECT_TRUE(
      base::test::RunUntil([&]() { return !ConsoleMessages().empty(); }));
  EXPECT_TRUE(ConsoleMessages()[0].contains("installresult: success"));
}

TEST_F(HTMLInstallElementFiringSimTest, OnInstallResultAncestorHandlerFires) {
  SimRequest resource("https://example.test", "text/html");
  LoadURL("https://example.test");
  resource.Complete(R"HTML(
    <body>
      <div id="ancestor">
        <install id="i"
          manifestid="https://site.example/manifest.json"
          style="display:inline-block; width:100px; height:30px">
        </install>
      </div>
      <script>
        ancestor.oninstallresult = event => {
          console.log(event.currentTarget.id + ':' + event.target.id + ':' +
                      event.result);
        };
      </script>
    </body>
  )HTML");

  Compositor().BeginFrame();
  auto* element = To<HTMLInstallElement>(
      GetDocument().QuerySelector(AtomicString("install")));
  ASSERT_TRUE(element);
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  WaitForPermissionElementRegistration(element);

  element->DispatchSimulatedClick(nullptr);

  EXPECT_TRUE(
      base::test::RunUntil([&]() { return !ConsoleMessages().empty(); }));
  const String expected_message = String("ancestor:i:") + kResultInvalidData;
  EXPECT_TRUE(ConsoleMessages()[0].contains(expected_message));
  EXPECT_FALSE(web_install_service_.WasCalled());
}

TEST_F(HTMLInstallElementTestBase, ActivationWithManifestAttribute) {
  HTMLInstallElement* element =
      MakeGarbageCollected<HTMLInstallElement>(GetDocument());
  element->setAttribute(html_names::kManifestAttr, AtomicString(kExampleSite));
  WaitForElementRegistration(element);

  element->DispatchSimulatedClick(nullptr);

  web_install_service_.WaitForCall();

  // manifest attribute was specified, so ManifestInstallOptions were sent.
  EXPECT_FALSE(web_install_service_.manifest_options().is_null());
  EXPECT_EQ(web_install_service_.manifest_options()->manifest_url,
            KURL(kExampleSite));
  EXPECT_FALSE(
      web_install_service_.manifest_options()->manifest_id.has_value());

  // Success should trigger an `installresult` event with result "success".
  web_install_service_.RespondManifestWithSuccess();
  InstallResultEvent* event = WaitForInstallResultEvent(element);
  ASSERT_TRUE(event);
  EXPECT_EQ(kResultSuccess, event->result().AsString());
}

TEST_F(HTMLInstallElementTestBase, ActivationWithManifestAndManifestId) {
  HTMLInstallElement* element =
      MakeGarbageCollected<HTMLInstallElement>(GetDocument());
  element->setAttribute(html_names::kManifestAttr, AtomicString(kExampleSite));
  constexpr char kManifestId[] = "https://site.example/my-app-id";
  element->setAttribute(html_names::kManifestidAttr, AtomicString(kManifestId));
  WaitForElementRegistration(element);

  element->DispatchSimulatedClick(nullptr);

  web_install_service_.WaitForCall();

  EXPECT_FALSE(web_install_service_.manifest_options().is_null());
  EXPECT_EQ(web_install_service_.manifest_options()->manifest_url,
            KURL(kExampleSite));
  EXPECT_EQ(web_install_service_.manifest_options()->manifest_id,
            KURL(kManifestId));

  web_install_service_.RespondManifestWithSuccess();
  InstallResultEvent* event = WaitForInstallResultEvent(element);
  ASSERT_TRUE(event);
  EXPECT_EQ(kResultSuccess, event->result().AsString());
}

TEST_F(HTMLInstallElementTestBase, ActivationWithRelativeManifest) {
  GetDocument().SetURL(KURL("https://site.example/store/page.html"));
  GetDocument().SetBaseURLOverride(KURL("https://app.example/resources/"));
  HTMLInstallElement* element =
      MakeGarbageCollected<HTMLInstallElement>(GetDocument());
  element->setAttribute(html_names::kManifestAttr,
                        AtomicString("manifest.json"));
  WaitForElementRegistration(element);

  element->DispatchSimulatedClick(nullptr);

  web_install_service_.WaitForCall();

  ASSERT_FALSE(web_install_service_.manifest_options().is_null());
  EXPECT_EQ(web_install_service_.manifest_options()->manifest_url,
            KURL("https://app.example/resources/manifest.json"));
  EXPECT_FALSE(
      web_install_service_.manifest_options()->manifest_id.has_value());

  web_install_service_.RespondManifestWithSuccess();
  InstallResultEvent* event = WaitForInstallResultEvent(element);
  ASSERT_TRUE(event);
  EXPECT_EQ(kResultSuccess, event->result().AsString());
}

TEST_F(HTMLInstallElementTestBase,
       ActivationWithManifestAndRelativeManifestId) {
  GetDocument().SetURL(KURL("https://app.example/page/index.html"));
  GetDocument().SetBaseURLOverride(KURL("https://app.example/catalog/"));
  HTMLInstallElement* element =
      MakeGarbageCollected<HTMLInstallElement>(GetDocument());
  element->setAttribute(html_names::kManifestAttr,
                        AtomicString("https://app.example/manifests/app.json"));
  element->setAttribute(html_names::kManifestidAttr,
                        AtomicString(" \t\n app-id \r\f "));
  WaitForElementRegistration(element);

  element->DispatchSimulatedClick(nullptr);

  web_install_service_.WaitForCall();

  ASSERT_FALSE(web_install_service_.manifest_options().is_null());
  EXPECT_EQ(web_install_service_.manifest_options()->manifest_url,
            KURL("https://app.example/manifests/app.json"));
  EXPECT_EQ(web_install_service_.manifest_options()->manifest_id,
            KURL("https://app.example/catalog/app-id"));

  web_install_service_.RespondManifestWithSuccess();
  InstallResultEvent* event = WaitForInstallResultEvent(element);
  ASSERT_TRUE(event);
  EXPECT_EQ(kResultSuccess, event->result().AsString());
}

TEST_F(HTMLInstallElementTestBase,
       ActivationWithManifestIdUsesUtf8OnLegacyEncodedDocument) {
  DocumentEncodingData encoding_data;
  encoding_data.SetEncoding(TextEncoding("windows-1252"));
  GetDocument().SetEncodingData(encoding_data);
  HTMLInstallElement* element =
      MakeGarbageCollected<HTMLInstallElement>(GetDocument());
  element->setAttribute(html_names::kManifestAttr,
                        AtomicString("https://app.example/manifest.json"));
  element->setAttribute(
      html_names::kManifestidAttr,
      AtomicString(String(u"https://app.example/?id=\u00E9")));
  WaitForElementRegistration(element);

  element->DispatchSimulatedClick(nullptr);

  web_install_service_.WaitForCall();

  ASSERT_FALSE(web_install_service_.manifest_options().is_null());
  EXPECT_EQ(web_install_service_.manifest_options()->manifest_id,
            KURL("https://app.example/?id=%C3%A9"));

  web_install_service_.RespondManifestWithSuccess();
  InstallResultEvent* event = WaitForInstallResultEvent(element);
  ASSERT_TRUE(event);
  EXPECT_EQ(kResultSuccess, event->result().AsString());
}

TEST_F(HTMLInstallElementTestBase,
       ActivationWithManifestAttributeWithSurroundingWhitespace) {
  HTMLInstallElement* element =
      MakeGarbageCollected<HTMLInstallElement>(GetDocument());
  String manifest = String(" \t\n ") + kExampleSite + " \r\f ";
  element->setAttribute(html_names::kManifestAttr, AtomicString(manifest));
  WaitForElementRegistration(element);

  element->DispatchSimulatedClick(nullptr);

  web_install_service_.WaitForCall();

  ASSERT_FALSE(web_install_service_.manifest_options().is_null());
  EXPECT_EQ(web_install_service_.manifest_options()->manifest_url,
            KURL(kExampleSite));

  web_install_service_.RespondManifestWithSuccess();
  InstallResultEvent* event = WaitForInstallResultEvent(element);
  ASSERT_TRUE(event);
  EXPECT_EQ(kResultSuccess, event->result().AsString());
}

TEST_F(HTMLInstallElementTestBase, ActivationWithManifestAbortError) {
  HTMLInstallElement* element =
      MakeGarbageCollected<HTMLInstallElement>(GetDocument());
  element->setAttribute(html_names::kManifestAttr, AtomicString(kExampleSite));
  WaitForElementRegistration(element);

  element->DispatchSimulatedClick(nullptr);

  web_install_service_.WaitForCall();

  // AbortError should trigger an `installresult` event with result "aborted".
  web_install_service_.RespondManifestWithAbortError();
  InstallResultEvent* event = WaitForInstallResultEvent(element);
  ASSERT_TRUE(event);
  EXPECT_EQ(kResultAborted, event->result().AsString());
}

TEST_F(HTMLInstallElementTestBase, ActivationWithManifestDataError) {
  HTMLInstallElement* element =
      MakeGarbageCollected<HTMLInstallElement>(GetDocument());
  element->setAttribute(html_names::kManifestAttr, AtomicString(kExampleSite));
  WaitForElementRegistration(element);

  element->DispatchSimulatedClick(nullptr);

  web_install_service_.WaitForCall();

  // DataError should trigger an `installresult` event with result
  // "invalid-data".
  web_install_service_.RespondManifestWithDataError();
  InstallResultEvent* event = WaitForInstallResultEvent(element);
  ASSERT_TRUE(event);
  EXPECT_EQ(kResultInvalidData, event->result().AsString());
}

TEST_F(HTMLInstallElementTestBase, ManifestIdOnlyReturnsInvalidData) {
  // manifestid alone is not supported and should trigger an `installresult`
  // event with result "invalid-data" without calling the service.
  HTMLInstallElement* element =
      MakeGarbageCollected<HTMLInstallElement>(GetDocument());
  element->setAttribute(html_names::kManifestidAttr,
                        AtomicString("https://site.example/manifest.json"));
  WaitForElementRegistration(element);

  element->DispatchSimulatedClick(nullptr);

  InstallResultEvent* event = WaitForInstallResultEvent(element);
  ASSERT_TRUE(event);
  EXPECT_EQ(kResultInvalidData, event->result().AsString());

  // web_install_service_ should NOT have been called since manifestid alone is
  // not supported.
}

TEST_F(HTMLInstallElementTestBase, InvalidManifestUrlReturnsInvalidData) {
  HTMLInstallElement* element =
      MakeGarbageCollected<HTMLInstallElement>(GetDocument());
  element->setAttribute(html_names::kManifestAttr, AtomicString("https://["));
  WaitForElementRegistration(element);

  element->DispatchSimulatedClick(nullptr);

  InstallResultEvent* event = WaitForInstallResultEvent(element);
  ASSERT_TRUE(event);
  EXPECT_EQ(kResultInvalidData, event->result().AsString());
  EXPECT_FALSE(web_install_service_.WasCalled());
}

// Waiting for the element to register sometimes takes about 100s on linux asan
// which exceeds the 90s test launcher timeout.
#if BUILDFLAG(IS_LINUX) && defined(ADDRESS_SANITIZER)
#define MAYBE_ActivationWithDanglingMarkupManifestReturnsInvalidData \
  DISABLED_ActivationWithDanglingMarkupManifestReturnsInvalidData
#else
#define MAYBE_ActivationWithDanglingMarkupManifestReturnsInvalidData \
  ActivationWithDanglingMarkupManifestReturnsInvalidData
#endif
TEST_F(HTMLInstallElementTestBase,
       MAYBE_ActivationWithDanglingMarkupManifestReturnsInvalidData) {
  HTMLInstallElement* element =
      MakeGarbageCollected<HTMLInstallElement>(GetDocument());
  // A newline followed by `<` is what an unclosed `manifest="` attribute
  // captures from the markup after the injection point.
  element->setAttribute(
      html_names::kManifestAttr,
      AtomicString("https://attacker.example/manifest.json?capture=BEGIN\n"
                   "<meta name='private-data' content='SECRET'>END"));
  WaitForElementRegistration(element);

  element->DispatchSimulatedClick(nullptr);

  InstallResultEvent* event = WaitForInstallResultEvent(element);
  ASSERT_TRUE(event);
  EXPECT_EQ(kResultInvalidData, event->result().AsString());
  EXPECT_FALSE(web_install_service_.WasCalled());
}

TEST_F(HTMLInstallElementTestBase, PrefixedElementRegistration) {
  auto* element = To<HTMLInstallElement>(GetDocument().createElementNS(
      html_names::xhtmlNamespaceURI, AtomicString("x:install"),
      ASSERT_NO_EXCEPTION));
  WaitForElementRegistration(element);
  EXPECT_TRUE(element->isValid());
}

TEST_F(HTMLInstallElementTestBase, PrefixedElementActivationSuccess) {
  auto* element = To<HTMLInstallElement>(GetDocument().createElementNS(
      html_names::xhtmlNamespaceURI, AtomicString("x:install"),
      ASSERT_NO_EXCEPTION));
  WaitForElementRegistration(element);

  element->DispatchSimulatedClick(nullptr);
  web_install_service_.WaitForCall();
  web_install_service_.RespondManifestWithSuccess();

  InstallResultEvent* event = WaitForInstallResultEvent(element);
  EXPECT_NE(event, nullptr);
  if (event) {
    EXPECT_EQ(kResultSuccess, event->result().AsString());
  }
}

TEST_F(HTMLInstallElementTestBase,
       ActivationWithEmptyManifestReturnsInvalidData) {
  HTMLInstallElement* element =
      MakeGarbageCollected<HTMLInstallElement>(GetDocument());
  element->setAttribute(html_names::kManifestAttr, g_empty_atom);
  WaitForElementRegistration(element);

  element->DispatchSimulatedClick(nullptr);

  InstallResultEvent* event = WaitForInstallResultEvent(element);
  ASSERT_TRUE(event);
  EXPECT_EQ(kResultInvalidData, event->result().AsString());
  EXPECT_FALSE(web_install_service_.WasCalled());
}

TEST_F(HTMLInstallElementTestBase,
       ActivationWithWhitespaceOnlyManifestReturnsInvalidData) {
  HTMLInstallElement* element =
      MakeGarbageCollected<HTMLInstallElement>(GetDocument());
  element->setAttribute(html_names::kManifestAttr, AtomicString(" \t\n "));
  WaitForElementRegistration(element);

  element->DispatchSimulatedClick(nullptr);

  InstallResultEvent* event = WaitForInstallResultEvent(element);
  ASSERT_TRUE(event);
  EXPECT_EQ(kResultInvalidData, event->result().AsString());
  EXPECT_FALSE(web_install_service_.WasCalled());
}

TEST_F(HTMLInstallElementTestBase,
       ActivationWithEmptyManifestIdReturnsInvalidData) {
  HTMLInstallElement* element =
      MakeGarbageCollected<HTMLInstallElement>(GetDocument());
  element->setAttribute(html_names::kManifestAttr, AtomicString(kExampleSite));
  element->setAttribute(html_names::kManifestidAttr, g_empty_atom);
  WaitForElementRegistration(element);

  element->DispatchSimulatedClick(nullptr);

  InstallResultEvent* event = WaitForInstallResultEvent(element);
  ASSERT_TRUE(event);
  EXPECT_EQ(kResultInvalidData, event->result().AsString());
  EXPECT_FALSE(web_install_service_.WasCalled());
}

TEST_F(HTMLInstallElementTestBase,
       ActivationWithWhitespaceOnlyManifestIdReturnsInvalidData) {
  HTMLInstallElement* element =
      MakeGarbageCollected<HTMLInstallElement>(GetDocument());
  element->setAttribute(html_names::kManifestAttr, AtomicString(kExampleSite));
  element->setAttribute(html_names::kManifestidAttr,
                        AtomicString(" \t\n \r\f "));
  WaitForElementRegistration(element);

  element->DispatchSimulatedClick(nullptr);

  InstallResultEvent* event = WaitForInstallResultEvent(element);
  ASSERT_TRUE(event);
  EXPECT_EQ(kResultInvalidData, event->result().AsString());
  EXPECT_FALSE(web_install_service_.WasCalled());
}

TEST_F(HTMLInstallElementTestBase, DisplayModeIconOnlyNotSupported) {
  ScopedCapabilityElementIconOnlyModeForTest scoped_feature(true);
  auto* element = MakeGarbageCollected<HTMLInstallElement>(GetDocument());
  WaitForElementRegistration(element);
  EXPECT_FALSE(element->IsIconOnly());
  CheckInnerText(element, kInstallString);

  for (const QualifiedName& attr :
       {html_names::kDisplayhintAttr, html_names::kDisplaymodeAttr}) {
    element->setAttribute(attr, AtomicString("icon-only"));
    EXPECT_FALSE(element->IsIconOnly());
    CheckInnerText(element, kInstallString);
    element->removeAttribute(attr);
  }
}

TEST_F(HTMLInstallElementTestBase,
       ActivationWithMissingActivationErrorReturnsAborted) {
  auto* element = MakeGarbageCollected<HTMLInstallElement>(GetDocument());
  AppendAndRegisterElement(element);

  element->click();
  web_install_service_.WaitForCall();
  web_install_service_.RespondManifestWithMissingActivationError();

  InstallResultEvent* event = WaitForInstallResultEvent(element);
  ASSERT_TRUE(event);
  EXPECT_EQ(kResultAborted, event->result().AsString());
}

TEST_F(HTMLInstallElementTestBase,
       PendingRequestBlocksOverlappingActivationUntilResult) {
  auto* element = MakeGarbageCollected<HTMLInstallElement>(GetDocument());
  AppendAndRegisterElement(element);

  // First click puts the element into the pending-request state.
  element->click();
  web_install_service_.WaitForCall();
  EXPECT_EQ(web_install_service_.CallCount(), 1);
  EXPECT_TRUE(HasBlockingPendingRequestForTesting(element));

  // Even after the 500ms PEPC cooldown elapses, overlapping activations stay
  // blocked while the Mojo install request is in flight.
  task_environment().FastForwardBy(base::Seconds(2));
  element->click();
  FlushMainThreadTasks();
  EXPECT_EQ(web_install_service_.CallCount(), 1);
  EXPECT_TRUE(HasBlockingPendingRequestForTesting(element));

  // Completing the in-flight request clears the pending state before firing
  // `installresult`.
  web_install_service_.RespondManifestWithSuccess();
  InstallResultEvent* first_event = WaitForInstallResultEvent(element);
  ASSERT_TRUE(first_event);
  EXPECT_EQ(kResultSuccess, first_event->result().AsString());
  EXPECT_FALSE(HasBlockingPendingRequestForTesting(element));

  // Subsequent activation now proceeds cleanly.
  element->click();
  web_install_service_.WaitForCall();
  EXPECT_EQ(web_install_service_.CallCount(), 2);
  web_install_service_.RespondManifestWithSuccess();
  InstallResultEvent* second_event = WaitForInstallResultEvent(element);
  ASSERT_TRUE(second_event);
  EXPECT_EQ(kResultSuccess, second_event->result().AsString());
}

TEST_F(HTMLInstallElementTestBase,
       PrefixedElementPendingRequestBlocksOverlappingActivation) {
  auto* element = To<HTMLInstallElement>(GetDocument().createElementNS(
      html_names::xhtmlNamespaceURI, AtomicString("x:install"),
      ASSERT_NO_EXCEPTION));
  AppendAndRegisterElement(element);

  element->click();
  web_install_service_.WaitForCall();
  EXPECT_EQ(web_install_service_.CallCount(), 1);
  EXPECT_TRUE(HasBlockingPendingRequestForTesting(element));

  task_environment().FastForwardBy(base::Seconds(2));
  element->click();
  FlushMainThreadTasks();
  EXPECT_EQ(web_install_service_.CallCount(), 1);

  web_install_service_.RespondManifestWithSuccess();
  InstallResultEvent* event = WaitForInstallResultEvent(element);
  ASSERT_TRUE(event);
  EXPECT_EQ(kResultSuccess, event->result().AsString());
  EXPECT_FALSE(HasBlockingPendingRequestForTesting(element));
}

TEST_F(HTMLInstallElementTestBase, DisconnectClearsPendingRequestState) {
  auto* element = MakeGarbageCollected<HTMLInstallElement>(GetDocument());
  AppendAndRegisterElement(element);

  element->click();
  web_install_service_.WaitForCall();
  EXPECT_TRUE(HasBlockingPendingRequestForTesting(element));

  // Disconnecting the Mojo pipe clears `is_install_in_progress_` so the
  // element cannot remain permanently stuck.
  web_install_service_.DisconnectReceivers();
  ASSERT_TRUE(DrainImmediateTasksUntil(
      [element]() { return !HasBlockingPendingRequestForTesting(element); }));
  EXPECT_FALSE(HasBlockingPendingRequestForTesting(element));

  // Re-activating rebinds and invokes the service cleanly.
  element->click();
  web_install_service_.WaitForCall();
  web_install_service_.RespondManifestWithSuccess();
  InstallResultEvent* event = WaitForInstallResultEvent(element);
  ASSERT_TRUE(event);
  EXPECT_EQ(kResultSuccess, event->result().AsString());
}

class HTMLInstallElementClickProtectionTest : public SimTest {
 protected:
  void SetUp() override {
    SimTest::SetUp();
    GetDocument().GetSettings()->SetDefaultFontSize(12);
    scoped_feature_list_.InitAndEnableFeature(blink::features::kInstallElement);
    IntersectionObserver::SetThrottleDelayEnabledForTesting(false);
    WebView().MainFrameWidget()->Resize(gfx::Size(800, 600));
    MainFrame().GetFrame()->GetBrowserInterfaceBroker().SetBinderForTesting(
        PermissionService::Name_,
        blink::BindRepeating(
            &PermissionElementTestPermissionService::BindHandle,
            blink::Unretained(&permission_service_)));
    MainFrame().GetFrame()->GetBrowserInterfaceBroker().SetBinderForTesting(
        mojom::blink::WebInstallService::Name_,
        blink::BindRepeating(&MockWebInstallService::BindHandle,
                             blink::Unretained(&web_install_service_)));
  }

  void TearDown() override {
    MainFrame().GetFrame()->GetBrowserInterfaceBroker().SetBinderForTesting(
        PermissionService::Name_, {});
    MainFrame().GetFrame()->GetBrowserInterfaceBroker().SetBinderForTesting(
        mojom::blink::WebInstallService::Name_, {});
    IntersectionObserver::SetThrottleDelayEnabledForTesting(true);
    SimTest::TearDown();
  }

  bool WaitUntilClickingEnabled(HTMLInstallElement* element) {
    GetDocument().UpdateStyleAndLayout(DocumentUpdateReason::kTest);
    GetDocument().View()->UpdateAllLifecyclePhasesForTest();
    return base::test::RunUntil([&]() { return element->isValid(); });
  }

  MockWebInstallService web_install_service_;

 private:
  PermissionElementTestPermissionService permission_service_;
  ScopedTestingPlatformSupport<LocalePlatformSupport> support_;
  base::test::ScopedFeatureList scoped_feature_list_;
  ScopedInstallElementForTest scoped_install_feature_{true};
};

TEST_F(HTMLInstallElementClickProtectionTest,
       ClickHandlerLayoutAndVisibilityMutationBlocksActivation) {
  class ClickMutatingListener final : public NativeEventListener {
   public:
    ClickMutatingListener(HTMLInstallElement* element, bool should_hide_element)
        : element_(element), should_hide_element_(should_hide_element) {}

    bool WasInvoked() const { return was_invoked_; }

    // NativeEventListener:
    void Invoke(ExecutionContext*, Event*) override {
      was_invoked_ = true;
      element_->setAttribute(
          html_names::kStyleAttr,
          AtomicString(should_hide_element_
                           ? "display: none;"
                           : "position: relative; top: 150px; left: 150px;"));
    }

    void Trace(Visitor* visitor) const override {
      visitor->Trace(element_);
      NativeEventListener::Trace(visitor);
    }

   private:
    Member<HTMLInstallElement> element_;
    bool should_hide_element_;
    bool was_invoked_ = false;
  };

  SimRequest main_resource("https://example.test/", "text/html");
  LoadURL("https://example.test/");
  main_resource.Complete(R"HTML(
    <body>
      <install id="move" style="position: relative; top: 1px; left: 1px;"></install>
      <install id="hide" style="position: relative; top: 50px; left: 1px;"></install>
    </body>
  )HTML");

  Compositor().BeginFrame();

  auto* move_element = To<HTMLInstallElement>(GetElementById("move"));
  auto* hide_element = To<HTMLInstallElement>(GetElementById("hide"));
  ASSERT_TRUE(move_element);
  ASSERT_TRUE(hide_element);

  WaitForPermissionElementRegistration(move_element);
  WaitForPermissionElementRegistration(hide_element);
  ASSERT_TRUE(WaitUntilClickingEnabled(move_element));
  ASSERT_TRUE(WaitUntilClickingEnabled(hide_element));

  // Case 1: Earlier click listener moves the element before default handling.
  auto* move_listener = MakeGarbageCollected<ClickMutatingListener>(
      move_element, /*should_hide_element=*/false);
  move_element->addEventListener(event_type_names::kClick, move_listener);
  move_element->DispatchSimulatedClick(nullptr);
  HTMLInstallElementTestBase::FlushMainThreadTasks();
  EXPECT_TRUE(move_listener->WasInvoked());
  EXPECT_FALSE(web_install_service_.WasCalled());
  EXPECT_FALSE(
      HTMLInstallElementTestBase::IsClickingEnabledForTesting(move_element));

  // Case 2: Earlier click listener hides the element (`display: none`).
  auto* hide_listener = MakeGarbageCollected<ClickMutatingListener>(
      hide_element, /*should_hide_element=*/true);
  hide_element->addEventListener(event_type_names::kClick, hide_listener);
  hide_element->DispatchSimulatedClick(nullptr);
  HTMLInstallElementTestBase::FlushMainThreadTasks();
  EXPECT_TRUE(hide_listener->WasInvoked());
  EXPECT_FALSE(web_install_service_.WasCalled());
  EXPECT_FALSE(hide_element->IsRendered());
}

}  // namespace blink
