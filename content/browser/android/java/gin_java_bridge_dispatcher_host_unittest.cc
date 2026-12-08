// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/android/java/gin_java_bridge_dispatcher_host.h"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/android/jni_android.h"
#include "base/android/jni_string.h"
#include "base/android/scoped_java_ref.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "components/origin_matcher/origin_matcher.h"
#include "content/browser/android/java/java_bridge_thread.h"
#include "content/browser/renderer_host/navigation_request.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/common/gin_java_bridge.mojom.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/navigation_simulator.h"
#include "content/test/test_render_frame_host.h"
#include "content/test/test_render_view_host.h"
#include "content/test/test_web_contents.h"
#include "mojo/public/cpp/bindings/associated_receiver_set.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/pending_associated_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/bindings/scoped_interface_endpoint_handle.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "url/gurl.h"

namespace content {
namespace {

class FakeGinJavaBridge : public mojom::GinJavaBridge {
 public:
  FakeGinJavaBridge() = default;
  ~FakeGinJavaBridge() override = default;

  void BindReceiver(mojo::ScopedInterfaceEndpointHandle handle) {
    receivers_.Add(this, mojo::PendingAssociatedReceiver<mojom::GinJavaBridge>(
                             std::move(handle)));
  }

  // mojom::GinJavaBridge:
  void AddNamedObject(const std::string& name,
                      int32_t object_id,
                      const origin_matcher::OriginMatcher& matcher) override {
    named_objects_[name] = object_id;
  }

  void RemoveNamedObject(const std::string& name) override {
    named_objects_.erase(name);
  }

  void SetHost(const blink::DocumentToken& document_token,
               mojo::PendingRemote<mojom::GinJavaBridgeHost> host) override {
    ++set_host_call_count_;
    hosts_[document_token] = std::move(host);
  }

  void Flush() {
    EXPECT_TRUE(base::test::RunUntil([this]() { return !receivers_.empty(); }));
    receivers_.FlushForTesting();
    FlushJavaBridgeThread();
  }

  void FlushIfConnected(RenderFrameHost* rfh) {
    // Request a barrier interface on the same AssociatedInterfaceProvider pipe
    // so any earlier GetInterface(GinJavaBridge) call is guaranteed to have
    // bound before checking `receivers_`.
    static constexpr char kBarrierInterface[] = "GinJavaBridgeTestBarrier";
    base::RunLoop run_loop;
    rfh->GetRemoteAssociatedInterfaces()->OverrideBinderForTesting(
        kBarrierInterface,
        base::IgnoreArgs<mojo::ScopedInterfaceEndpointHandle>(
            run_loop.QuitClosure()));
    mojo::AssociatedRemote<mojom::GinJavaBridge> barrier_remote;
    rfh->GetRemoteAssociatedInterfaces()->GetInterface(
        kBarrierInterface,
        barrier_remote.BindNewEndpointAndPassReceiver().PassHandle());
    run_loop.Run();
    rfh->GetRemoteAssociatedInterfaces()->OverrideBinderForTesting(
        kBarrierInterface, base::NullCallback());

    if (!receivers_.empty()) {
      receivers_.FlushForTesting();
    }
    FlushJavaBridgeThread();
  }

  static void FlushJavaBridgeThread() {
    base::RunLoop run_loop;
    JavaBridgeThread::GetTaskRunner()->PostTaskAndReply(
        FROM_HERE, base::DoNothing(), run_loop.QuitClosure());
    run_loop.Run();
  }

  std::optional<int32_t> GetObjectId(const std::string& name) const {
    auto it = named_objects_.find(name);
    if (it == named_objects_.end()) {
      return std::nullopt;
    }
    return it->second;
  }

  bool HasHost(const blink::DocumentToken& document_token) const {
    return hosts_.contains(document_token);
  }

  bool HasAnyHost() const { return !hosts_.empty(); }

  int set_host_call_count() const { return set_host_call_count_; }

  mojo::Remote<mojom::GinJavaBridgeHost> TakeHost(
      const blink::DocumentToken& document_token) {
    auto it = hosts_.find(document_token);
    if (it == hosts_.end()) {
      return {};
    }
    mojo::Remote<mojom::GinJavaBridgeHost> remote(std::move(it->second));
    hosts_.erase(it);
    return remote;
  }

 private:
  mojo::AssociatedReceiverSet<mojom::GinJavaBridge> receivers_;
  std::map<std::string, int32_t> named_objects_;
  std::map<blink::DocumentToken, mojo::PendingRemote<mojom::GinJavaBridgeHost>>
      hosts_;
  int set_host_call_count_ = 0;
};

class RenderFrameBridgeInstaller : public WebContentsObserver {
 public:
  using CreateBridgeCallback =
      base::RepeatingCallback<FakeGinJavaBridge*(RenderFrameHost*)>;

  RenderFrameBridgeInstaller(WebContents* web_contents,
                             CreateBridgeCallback create_bridge)
      : WebContentsObserver(web_contents),
        create_bridge_(std::move(create_bridge)) {}

  void RenderFrameCreated(RenderFrameHost* render_frame_host) override {
    last_created_rfh_id_ = render_frame_host->GetGlobalId();
    bridges_[render_frame_host->GetGlobalId()] =
        create_bridge_.Run(render_frame_host);
  }

  RenderFrameHost* last_created_rfh() const {
    return RenderFrameHost::FromID(last_created_rfh_id_);
  }

  FakeGinJavaBridge* GetBridge(RenderFrameHost* rfh) const {
    auto it = bridges_.find(rfh->GetGlobalId());
    return it == bridges_.end() ? nullptr : it->second;
  }

 private:
  CreateBridgeCallback create_bridge_;
  GlobalRenderFrameHostId last_created_rfh_id_;
  std::map<GlobalRenderFrameHostId, raw_ptr<FakeGinJavaBridge>> bridges_;
};

origin_matcher::OriginMatcher CreateMatcher(
    const std::vector<std::string>& rules) {
  origin_matcher::OriginMatcher matcher;
  for (const std::string& rule : rules) {
    CHECK(matcher.AddRuleFromString(rule));
  }
  return matcher;
}

base::android::ScopedJavaLocalRef<jobject> CreateJavaHashSet(JNIEnv* env) {
  base::android::ScopedJavaLocalRef<jclass> clazz =
      base::android::GetClass(env, "java/util/HashSet");
  jmethodID ctor =
      base::android::MethodID::Get<base::android::MethodID::TYPE_INSTANCE>(
          env, clazz.obj(), "<init>", "()V");
  return jni_zero::AdoptRef(env, env->NewObject(clazz.obj(), ctor));
}

}  // namespace

class GinJavaBridgeDispatcherHostTest : public RenderViewHostImplTestHarness {
 public:
  FakeGinJavaBridge* CreateBridgeForFrame(RenderFrameHost* rfh) {
    auto bridge = std::make_unique<FakeGinJavaBridge>();
    FakeGinJavaBridge* raw_bridge = bridge.get();
    rfh->GetRemoteAssociatedInterfaces()->OverrideBinderForTesting(
        mojom::GinJavaBridge::Name_,
        base::BindRepeating(&FakeGinJavaBridge::BindReceiver,
                            base::Unretained(raw_bridge)));
    bridges_.push_back(std::move(bridge));
    return raw_bridge;
  }

 protected:
  void TearDown() override {
    DeleteContents();
    FakeGinJavaBridge::FlushJavaBridgeThread();
    host_.reset();
    bridges_.clear();
    RenderViewHostImplTestHarness::TearDown();
  }

  GinJavaBridgeDispatcherHost* CreateDispatcherHost() {
    JNIEnv* env = base::android::AttachCurrentThread();
    retained_set_.Reset(CreateJavaHashSet(env));
    host_ = base::MakeRefCounted<GinJavaBridgeDispatcherHost>(contents(),
                                                              retained_set_);
    return host_.get();
  }

 private:
  base::android::ScopedJavaGlobalRef<jobject> retained_set_;
  scoped_refptr<GinJavaBridgeDispatcherHost> host_;
  std::vector<std::unique_ptr<FakeGinJavaBridge>> bridges_;
};

TEST_F(GinJavaBridgeDispatcherHostTest,
       AllowedOriginCanGetObjectAndInvokeMethod) {
  NavigateAndCommit(GURL("https://trusted.example/index.html"));

  FakeGinJavaBridge* bridge = CreateBridgeForFrame(main_rfh());

  GinJavaBridgeDispatcherHost* host = CreateDispatcherHost();
  JNIEnv* env = base::android::AttachCurrentThread();
  auto java_string = base::android::ConvertUTF8ToJavaString(env, "secret");
  host->AddNamedObject("AuthBridge", java_string,
                       base::android::ScopedJavaLocalRef<jclass>(),
                       CreateMatcher({"https://trusted.example"}));
  bridge->Flush();

  std::optional<int32_t> object_id = bridge->GetObjectId("AuthBridge");
  ASSERT_TRUE(object_id.has_value());

  mojo::Remote<mojom::GinJavaBridgeHost> host_remote =
      bridge->TakeHost(main_rfh()->GetDocumentToken());
  ASSERT_TRUE(host_remote.is_bound());
  ASSERT_TRUE(host_remote.is_connected());

  mojo::Remote<mojom::GinJavaBridgeRemoteObject> remote_object;
  host_remote->GetObject(*object_id,
                         remote_object.BindNewPipeAndPassReceiver());

  base::test::TestFuture<bool> has_method_future;
  remote_object->HasMethod("toString", has_method_future.GetCallback());
  EXPECT_TRUE(has_method_future.Get());

  base::test::TestFuture<mojom::GinJavaBridgeError, base::ListValue>
      invoke_future;
  remote_object->InvokeMethod("toString", base::ListValue(),
                              invoke_future.GetCallback());
  EXPECT_EQ(mojom::GinJavaBridgeError::kGinJavaBridgeNoError,
            invoke_future.Get<0>());
  ASSERT_EQ(1u, invoke_future.Get<1>().size());
  EXPECT_EQ("secret", invoke_future.Get<1>()[0].GetString());
}

TEST_F(GinJavaBridgeDispatcherHostTest, NoHostSentWhenNoNamedObjects) {
  main_test_rfh()->InitializeRenderFrameIfNeeded();
  FakeGinJavaBridge* bridge = CreateBridgeForFrame(main_rfh());
  CreateDispatcherHost();

  NavigateAndCommit(GURL("https://trusted.example/index.html"));
  bridge->FlushIfConnected(main_rfh());

  EXPECT_FALSE(bridge->HasHost(main_rfh()->GetDocumentToken()));
}

TEST_F(GinJavaBridgeDispatcherHostTest,
       NavigationPushesNewHostForNewDocumentToken) {
  main_test_rfh()->InitializeRenderFrameIfNeeded();
  TestRenderFrameHost* initial_rfh = main_test_rfh();
  FakeGinJavaBridge* bridge = CreateBridgeForFrame(initial_rfh);

  GinJavaBridgeDispatcherHost* host = CreateDispatcherHost();
  JNIEnv* env = base::android::AttachCurrentThread();
  auto java_string = base::android::ConvertUTF8ToJavaString(env, "secret");
  host->AddNamedObject("AuthBridge", java_string,
                       base::android::ScopedJavaLocalRef<jclass>(),
                       CreateMatcher({"*"}));
  bridge->Flush();

  const blink::DocumentToken initial_token = initial_rfh->GetDocumentToken();
  mojo::Remote<mojom::GinJavaBridgeHost> initial_host =
      bridge->TakeHost(initial_token);
  ASSERT_TRUE(initial_host.is_bound());
  ASSERT_TRUE(initial_host.is_connected());

  NavigateAndCommit(GURL("https://trusted.example/index.html"));
  ASSERT_EQ(initial_rfh, main_test_rfh());
  bridge->Flush();

  const blink::DocumentToken committed_token = main_rfh()->GetDocumentToken();
  EXPECT_NE(initial_token, committed_token);

  mojo::Remote<mojom::GinJavaBridgeHost> committed_host =
      bridge->TakeHost(committed_token);
  ASSERT_TRUE(committed_host.is_bound());
  ASSERT_TRUE(committed_host.is_connected());

  mojo::Remote<mojom::GinJavaBridgeRemoteObject> remote_object;
  committed_host->GetObject(*bridge->GetObjectId("AuthBridge"),
                            remote_object.BindNewPipeAndPassReceiver());
  base::test::TestFuture<mojom::GinJavaBridgeError, base::ListValue>
      invoke_future;
  remote_object->InvokeMethod("toString", base::ListValue(),
                              invoke_future.GetCallback());
  EXPECT_EQ(mojom::GinJavaBridgeError::kGinJavaBridgeNoError,
            invoke_future.Get<0>());
  ASSERT_EQ(1u, invoke_future.Get<1>().size());
  EXPECT_EQ("secret", invoke_future.Get<1>()[0].GetString());
}

TEST_F(GinJavaBridgeDispatcherHostTest,
       ReplacingSoleNamedObjectDoesNotPushDuplicateHost) {
  NavigateAndCommit(GURL("https://trusted.example/index.html"));
  FakeGinJavaBridge* bridge = CreateBridgeForFrame(main_rfh());
  GinJavaBridgeDispatcherHost* host = CreateDispatcherHost();

  JNIEnv* env = base::android::AttachCurrentThread();
  auto first_object = base::android::ConvertUTF8ToJavaString(env, "first");
  host->AddNamedObject("AuthBridge", first_object,
                       base::android::ScopedJavaLocalRef<jclass>(),
                       CreateMatcher({"https://trusted.example"}));
  bridge->Flush();

  const blink::DocumentToken token = main_rfh()->GetDocumentToken();
  EXPECT_EQ(1, bridge->set_host_call_count());
  mojo::Remote<mojom::GinJavaBridgeHost> initial_host = bridge->TakeHost(token);
  ASSERT_TRUE(initial_host.is_bound());

  auto second_object = base::android::ConvertUTF8ToJavaString(env, "second");
  host->AddNamedObject("AuthBridge", second_object,
                       base::android::ScopedJavaLocalRef<jclass>(),
                       CreateMatcher({"https://trusted.example"}));
  bridge->Flush();

  EXPECT_FALSE(bridge->HasAnyHost());
  EXPECT_EQ(1, bridge->set_host_call_count());
}

TEST_F(GinJavaBridgeDispatcherHostTest, SameDocumentNavigationDoesNotPushHost) {
  NavigateAndCommit(GURL("https://trusted.example/page"));
  FakeGinJavaBridge* bridge = CreateBridgeForFrame(main_rfh());
  GinJavaBridgeDispatcherHost* host = CreateDispatcherHost();

  JNIEnv* env = base::android::AttachCurrentThread();
  auto java_string = base::android::ConvertUTF8ToJavaString(env, "secret");
  host->AddNamedObject("AuthBridge", java_string,
                       base::android::ScopedJavaLocalRef<jclass>(),
                       CreateMatcher({"*"}));
  bridge->Flush();

  const blink::DocumentToken token = main_rfh()->GetDocumentToken();
  ASSERT_TRUE(bridge->TakeHost(token).is_bound());
  const int host_count_before = bridge->set_host_call_count();

  auto same_doc = NavigationSimulator::CreateRendererInitiated(
      GURL("https://trusted.example/page#frag"), main_rfh());
  same_doc->CommitSameDocument();
  bridge->Flush();

  EXPECT_EQ(token, main_rfh()->GetDocumentToken());
  EXPECT_FALSE(bridge->HasAnyHost());
  EXPECT_EQ(host_count_before, bridge->set_host_call_count());
}

TEST_F(GinJavaBridgeDispatcherHostTest,
       SpeculativeRenderFrameHostReceivesHostOnReadyToCommit) {
  NavigateAndCommit(GURL("https://initial.example/index.html"));
  RenderFrameHost* initial_rfh = main_rfh();
  FakeGinJavaBridge* initial_bridge = CreateBridgeForFrame(initial_rfh);

  RenderFrameBridgeInstaller bridge_installer(
      contents(), base::BindRepeating(
                      &GinJavaBridgeDispatcherHostTest::CreateBridgeForFrame,
                      base::Unretained(this)));
  GinJavaBridgeDispatcherHost* host = CreateDispatcherHost();

  JNIEnv* env = base::android::AttachCurrentThread();
  auto java_string = base::android::ConvertUTF8ToJavaString(env, "secret");
  host->AddNamedObject("AuthBridge", java_string,
                       base::android::ScopedJavaLocalRef<jclass>(),
                       CreateMatcher({"*"}));
  initial_bridge->Flush();

  auto navigation = NavigationSimulator::CreateBrowserInitiated(
      GURL("https://trusted.example/index.html"), contents());
  navigation->Start();

  RenderFrameHost* speculative_rfh = bridge_installer.last_created_rfh();
  ASSERT_NE(nullptr, speculative_rfh);
  ASSERT_NE(initial_rfh, speculative_rfh);
  EXPECT_EQ(
      RenderFrameHostImpl::LifecycleStateImpl::kSpeculative,
      static_cast<RenderFrameHostImpl*>(speculative_rfh)->lifecycle_state());

  FakeGinJavaBridge* speculative_bridge =
      bridge_installer.GetBridge(speculative_rfh);
  ASSERT_NE(nullptr, speculative_bridge);
  speculative_bridge->Flush();
  EXPECT_TRUE(speculative_bridge->GetObjectId("AuthBridge").has_value());
  EXPECT_FALSE(speculative_bridge->HasAnyHost());

  navigation->ReadyToCommit();
  auto* navigation_request =
      NavigationRequest::From(navigation->GetNavigationHandle());
  ASSERT_EQ(speculative_rfh, navigation_request->GetRenderFrameHost());
  const blink::DocumentToken pending_token =
      navigation_request->GetDocumentToken();
  speculative_bridge->Flush();
  EXPECT_TRUE(speculative_bridge->HasHost(pending_token));

  navigation->Commit();
  ASSERT_EQ(speculative_rfh, main_rfh());
  ASSERT_EQ(pending_token, main_rfh()->GetDocumentToken());

  mojo::Remote<mojom::GinJavaBridgeHost> committed_host =
      speculative_bridge->TakeHost(pending_token);
  ASSERT_TRUE(committed_host.is_bound());
  ASSERT_TRUE(committed_host.is_connected());

  mojo::Remote<mojom::GinJavaBridgeRemoteObject> remote_object;
  committed_host->GetObject(*speculative_bridge->GetObjectId("AuthBridge"),
                            remote_object.BindNewPipeAndPassReceiver());
  base::test::TestFuture<mojom::GinJavaBridgeError, base::ListValue>
      invoke_future;
  remote_object->InvokeMethod("toString", base::ListValue(),
                              invoke_future.GetCallback());
  EXPECT_EQ(mojom::GinJavaBridgeError::kGinJavaBridgeNoError,
            invoke_future.Get<0>());
  ASSERT_EQ(1u, invoke_future.Get<1>().size());
  EXPECT_EQ("secret", invoke_future.Get<1>()[0].GetString());
}

}  // namespace content
