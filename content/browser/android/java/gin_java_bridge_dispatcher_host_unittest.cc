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
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "components/origin_matcher/origin_matcher.h"
#include "content/browser/android/java/java_bridge_thread.h"
#include "content/browser/renderer_host/navigation_request.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/common/android/gin_java_bridge_value.h"
#include "content/common/gin_java_bridge.mojom.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/common/content_features.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/test/test_render_frame_host.h"
#include "content/test/test_render_view_host.h"
#include "content/test/test_web_contents.h"
#include "mojo/public/cpp/bindings/associated_receiver_set.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/pending_associated_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/bindings/scoped_interface_endpoint_handle.h"
#include "mojo/public/cpp/system/functions.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/common/web_preferences/web_preferences.h"
#include "url/gurl.h"
#include "url/origin.h"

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
    ++host_counts_[document_token];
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

  int host_count_for(const blink::DocumentToken& document_token) const {
    auto it = host_counts_.find(document_token);
    return it == host_counts_.end() ? 0 : it->second;
  }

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
  std::map<blink::DocumentToken, int> host_counts_;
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

// mojo::test::BadMessageObserver is not safe when ReportBadMessage() runs on a
// background thread (JavaBridgeThread).
class ThreadSafeBadMessageObserver {
 public:
  ThreadSafeBadMessageObserver()
      : error_handler_(
            future_.GetSequenceBoundRepeatingCallback<const std::string&>()) {}
  ThreadSafeBadMessageObserver(const ThreadSafeBadMessageObserver&) = delete;
  ThreadSafeBadMessageObserver& operator=(const ThreadSafeBadMessageObserver&) =
      delete;
  ~ThreadSafeBadMessageObserver() {
    if (error_handler_.has_value()) {
      FakeGinJavaBridge::FlushJavaBridgeThread();
    }
  }

  std::string WaitForBadMessage() {
    std::string error = future_.Take();
    FakeGinJavaBridge::FlushJavaBridgeThread();
    error_handler_.reset();
    return error;
  }

  bool IsReady() const { return future_.IsReady(); }

 private:
  base::test::TestFuture<std::string> future_;
  std::optional<mojo::ScopedDefaultProcessErrorHandlerForTesting>
      error_handler_;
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

base::android::ScopedJavaLocalRef<jobject> CreateJavaArrayListWithString(
    JNIEnv* env,
    const std::string& content) {
  base::android::ScopedJavaLocalRef<jclass> list_clazz =
      base::android::GetClass(env, "java/util/ArrayList");
  jmethodID list_ctor =
      base::android::MethodID::Get<base::android::MethodID::TYPE_INSTANCE>(
          env, list_clazz.obj(), "<init>", "()V");
  base::android::ScopedJavaLocalRef<jobject> list =
      jni_zero::AdoptRef(env, env->NewObject(list_clazz.obj(), list_ctor));

  auto java_str = base::android::ConvertUTF8ToJavaString(env, content);
  jmethodID add_method =
      base::android::MethodID::Get<base::android::MethodID::TYPE_INSTANCE>(
          env, list_clazz.obj(), "add", "(Ljava/lang/Object;)Z");
  env->CallBooleanMethod(list.obj(), add_method, java_str.obj());
  return list;
}

// Helper function for tests that ensure that the Java bridge is torn down
// correctly in embedders that don't swap RenderFrameHost on navigation.
[[nodiscard]] base::test::ScopedFeatureList DisableRenderFrameHostSwapping() {
  return base::test::ScopedFeatureList(
      /*enabled_features=*/{},
      /*disabled_features=*/{features::kRenderDocument,
                             features::kOriginKeyedProcessesByDefault});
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

TEST_F(GinJavaBridgeDispatcherHostTest, DisallowedOriginDoesNotReceiveHost) {
  NavigateAndCommit(GURL("https://attacker.example/index.html"));

  FakeGinJavaBridge* bridge = CreateBridgeForFrame(main_rfh());

  GinJavaBridgeDispatcherHost* host = CreateDispatcherHost();
  JNIEnv* env = base::android::AttachCurrentThread();
  auto java_string = base::android::ConvertUTF8ToJavaString(env, "secret");
  host->AddNamedObject("AuthBridge", java_string,
                       base::android::ScopedJavaLocalRef<jclass>(),
                       CreateMatcher({"https://trusted.example"}));
  bridge->Flush();

  EXPECT_FALSE(bridge->HasHost(main_rfh()->GetDocumentToken()));
}

TEST_F(GinJavaBridgeDispatcherHostTest,
       DisallowedOriginWithPublicObjectCannotGetRestrictedObject) {
  NavigateAndCommit(GURL("https://attacker.example/index.html"));

  FakeGinJavaBridge* bridge = CreateBridgeForFrame(main_rfh());

  GinJavaBridgeDispatcherHost* host = CreateDispatcherHost();
  JNIEnv* env = base::android::AttachCurrentThread();
  auto restricted_str = base::android::ConvertUTF8ToJavaString(env, "secret");
  auto public_str = base::android::ConvertUTF8ToJavaString(env, "public");
  host->AddNamedObject("Restricted", restricted_str,
                       base::android::ScopedJavaLocalRef<jclass>(),
                       CreateMatcher({"https://trusted.example"}));
  host->AddNamedObject("Public", public_str,
                       base::android::ScopedJavaLocalRef<jclass>(),
                       CreateMatcher({"*"}));
  bridge->Flush();

  int32_t restricted_id = *bridge->GetObjectId("Restricted");

  // Pushing GinJavaBridgeHost succeeds because "Public" allows "*".
  mojo::Remote<mojom::GinJavaBridgeHost> host_remote =
      bridge->TakeHost(main_rfh()->GetDocumentToken());
  ASSERT_TRUE(host_remote.is_bound());
  ASSERT_TRUE(host_remote.is_connected());

  // Requesting "Restricted" over that host must still be rejected.
  ThreadSafeBadMessageObserver bad_message_observer;
  mojo::Remote<mojom::GinJavaBridgeRemoteObject> restricted_remote;
  host_remote->GetObject(restricted_id,
                         restricted_remote.BindNewPipeAndPassReceiver());
  EXPECT_EQ("GinJavaBridge: origin is not allowed to access object",
            bad_message_observer.WaitForBadMessage());
  restricted_remote.FlushForTesting();
  EXPECT_FALSE(restricted_remote.is_connected());
}

TEST_F(GinJavaBridgeDispatcherHostTest,
       CrossOriginSameRfhNavigationDisconnectsExistingPipesAndSkipsNewHost) {
  base::test::ScopedFeatureList feature_list = DisableRenderFrameHostSwapping();
  NavigateAndCommit(GURL("https://trusted.example.test/index.html"));
  TestRenderFrameHost* initial_rfh = main_test_rfh();
  CreateBridgeForFrame(initial_rfh);

  GinJavaBridgeDispatcherHost* host = CreateDispatcherHost();
  JNIEnv* env = base::android::AttachCurrentThread();
  auto java_string = base::android::ConvertUTF8ToJavaString(env, "secret");

  TestRenderFrameHost* child_rfh = initial_rfh->AppendChild("subframe");
  FakeGinJavaBridge* child_bridge = CreateBridgeForFrame(child_rfh);
  // Trigger bridge creation on child_rfh while it inherits
  // trusted.example.test.
  host->AddNamedObject("AuthBridge", java_string,
                       base::android::ScopedJavaLocalRef<jclass>(),
                       CreateMatcher({"https://trusted.example.test"}));
  child_bridge->Flush();
  std::optional<int32_t> object_id = child_bridge->GetObjectId("AuthBridge");
  ASSERT_TRUE(object_id.has_value());

  mojo::Remote<mojom::GinJavaBridgeHost> child_host =
      child_bridge->TakeHost(child_rfh->GetDocumentToken());
  ASSERT_TRUE(child_host.is_bound());
  ASSERT_TRUE(child_host.is_connected());

  mojo::Remote<mojom::GinJavaBridgeRemoteObject> child_remote_object;
  child_host->GetObject(*object_id,
                        child_remote_object.BindNewPipeAndPassReceiver());
  child_remote_object.FlushForTesting();
  ASSERT_TRUE(child_remote_object.is_connected());

  // Navigate child_rfh cross-origin in-place (same RenderFrameHost).
  auto nav = NavigationSimulator::CreateRendererInitiated(
      GURL("https://attacker.example.test/sub.html"), child_rfh);
  nav->Commit();
  ASSERT_EQ(child_rfh, nav->GetFinalRenderFrameHost());

  child_bridge->Flush();
  child_host.FlushForTesting();
  child_remote_object.FlushForTesting();
  EXPECT_FALSE(child_host.is_connected());
  EXPECT_FALSE(child_remote_object.is_connected());

  // No GinJavaBridgeHost should be pushed for the new disallowed document.
  EXPECT_FALSE(child_bridge->HasHost(child_rfh->GetDocumentToken()));
}

TEST_F(
    GinJavaBridgeDispatcherHostTest,
    SameOriginInitialEmptyDocumentNavigationPreservesPipesUntilNextNavigation) {
  base::test::ScopedFeatureList feature_list = DisableRenderFrameHostSwapping();
  NavigateAndCommit(GURL("https://trusted.example.test/index.html"));
  CreateBridgeForFrame(main_test_rfh());

  GinJavaBridgeDispatcherHost* host = CreateDispatcherHost();
  JNIEnv* env = base::android::AttachCurrentThread();
  auto java_string = base::android::ConvertUTF8ToJavaString(env, "secret");

  TestRenderFrameHost* child_rfh = main_test_rfh()->AppendChild("subframe");
  FakeGinJavaBridge* child_bridge = CreateBridgeForFrame(child_rfh);
  host->AddNamedObject("AuthBridge", java_string,
                       base::android::ScopedJavaLocalRef<jclass>(),
                       CreateMatcher({"https://trusted.example.test"}));
  child_bridge->Flush();
  int32_t object_id = *child_bridge->GetObjectId("AuthBridge");

  // Bind GinJavaBridgeHost, the named object, and a transient returned object
  // while child_rfh is still on its initial empty document.
  mojo::Remote<mojom::GinJavaBridgeHost> child_host =
      child_bridge->TakeHost(child_rfh->GetDocumentToken());
  ASSERT_TRUE(child_host.is_bound());
  mojo::Remote<mojom::GinJavaBridgeRemoteObject> child_remote_object;
  child_host->GetObject(object_id,
                        child_remote_object.BindNewPipeAndPassReceiver());

  base::ListValue args;
  args.Append(0);
  args.Append(3);
  base::test::TestFuture<mojom::GinJavaBridgeError, base::ListValue>
      subseq_future;
  child_remote_object->InvokeMethod("subSequence", std::move(args),
                                    subseq_future.GetCallback());
  ASSERT_EQ(mojom::GinJavaBridgeError::kGinJavaBridgeNoError,
            subseq_future.Get<0>());
  int32_t transient_id = 0;
  ASSERT_TRUE(GinJavaBridgeValue::FromValue(&subseq_future.Get<1>()[0])
                  ->GetAsObjectID(&transient_id));
  mojo::Remote<mojom::GinJavaBridgeRemoteObject> transient_remote;
  child_host->GetObject(transient_id,
                        transient_remote.BindNewPipeAndPassReceiver());
  transient_remote.FlushForTesting();
  ASSERT_TRUE(transient_remote.is_connected());

  // First real load is same-origin with the initial empty document, so Blink
  // reuses the DOMWindow and existing bound pipes must remain usable alongside
  // the newly pushed host for the committed document.
  auto first_nav = NavigationSimulator::CreateRendererInitiated(
      GURL("https://trusted.example.test/child1.html"), child_rfh);
  first_nav->Commit();
  ASSERT_EQ(child_rfh, first_nav->GetFinalRenderFrameHost());

  child_bridge->Flush();
  mojo::Remote<mojom::GinJavaBridgeHost> first_nav_host =
      child_bridge->TakeHost(child_rfh->GetDocumentToken());
  ASSERT_TRUE(first_nav_host.is_bound());
  EXPECT_TRUE(first_nav_host.is_connected());

  child_host.FlushForTesting();
  child_remote_object.FlushForTesting();
  transient_remote.FlushForTesting();
  EXPECT_TRUE(child_host.is_connected());
  EXPECT_TRUE(child_remote_object.is_connected());
  EXPECT_TRUE(transient_remote.is_connected());

  base::test::TestFuture<mojom::GinJavaBridgeError, base::ListValue>
      to_string_future;
  transient_remote->InvokeMethod("toString", base::ListValue(),
                                 to_string_future.GetCallback());
  EXPECT_EQ(mojom::GinJavaBridgeError::kGinJavaBridgeNoError,
            to_string_future.Get<0>());
  EXPECT_EQ("sec", to_string_future.Get<1>()[0].GetString());

  // Subsequent navigation is no longer from an initial empty document, so
  // all bound pipes (both preserved initial-empty-document pipes and the
  // committed document's pipe) must be torn down even when same-origin.
  auto second_nav = NavigationSimulator::CreateRendererInitiated(
      GURL("https://trusted.example.test/child2.html"), child_rfh);
  second_nav->Commit();
  ASSERT_EQ(child_rfh, second_nav->GetFinalRenderFrameHost());

  FakeGinJavaBridge::FlushJavaBridgeThread();
  child_host.FlushForTesting();
  first_nav_host.FlushForTesting();
  child_remote_object.FlushForTesting();
  transient_remote.FlushForTesting();
  EXPECT_FALSE(child_host.is_connected());
  EXPECT_FALSE(first_nav_host.is_connected());
  EXPECT_FALSE(child_remote_object.is_connected());
  EXPECT_FALSE(transient_remote.is_connected());
}

TEST_F(GinJavaBridgeDispatcherHostTest,
       ReuseGlobalForUnownedMainFramePreservesPipesAcrossInitialNavigation) {
  blink::web_pref::WebPreferences prefs =
      web_contents()->GetOrCreateWebPreferences();
  prefs.reuse_global_for_unowned_main_frame = true;
  web_contents()->SetWebPreferences(prefs);

  main_test_rfh()->InitializeRenderFrameIfNeeded();
  FakeGinJavaBridge* main_bridge = CreateBridgeForFrame(main_rfh());

  GinJavaBridgeDispatcherHost* host = CreateDispatcherHost();
  JNIEnv* env = base::android::AttachCurrentThread();
  auto public_str = base::android::ConvertUTF8ToJavaString(env, "public_val");
  auto restricted_str = base::android::ConvertUTF8ToJavaString(env, "secret");
  host->AddNamedObject("Public", public_str,
                       base::android::ScopedJavaLocalRef<jclass>(),
                       CreateMatcher({"*"}));
  host->AddNamedObject("Restricted", restricted_str,
                       base::android::ScopedJavaLocalRef<jclass>(),
                       CreateMatcher({"https://trusted.example.test"}));
  main_bridge->Flush();
  int32_t public_id = *main_bridge->GetObjectId("Public");
  int32_t restricted_id = *main_bridge->GetObjectId("Restricted");

  // Bind "Public" and a transient returned object on the unowned initial empty
  // main frame (opaque origin).
  TestRenderFrameHost* initial_rfh = main_test_rfh();
  mojo::Remote<mojom::GinJavaBridgeHost> main_host =
      main_bridge->TakeHost(initial_rfh->GetDocumentToken());
  ASSERT_TRUE(main_host.is_bound());
  mojo::Remote<mojom::GinJavaBridgeRemoteObject> public_remote;
  main_host->GetObject(public_id, public_remote.BindNewPipeAndPassReceiver());

  base::ListValue args;
  args.Append(0);
  args.Append(6);
  base::test::TestFuture<mojom::GinJavaBridgeError, base::ListValue>
      subseq_future;
  public_remote->InvokeMethod("subSequence", std::move(args),
                              subseq_future.GetCallback());
  ASSERT_EQ(mojom::GinJavaBridgeError::kGinJavaBridgeNoError,
            subseq_future.Get<0>());
  int32_t transient_id = 0;
  ASSERT_TRUE(GinJavaBridgeValue::FromValue(&subseq_future.Get<1>()[0])
                  ->GetAsObjectID(&transient_id));
  mojo::Remote<mojom::GinJavaBridgeRemoteObject> transient_remote;
  main_host->GetObject(transient_id,
                       transient_remote.BindNewPipeAndPassReceiver());
  transient_remote.FlushForTesting();
  ASSERT_TRUE(transient_remote.is_connected());

  // Navigate the unowned initial empty main frame to a data: URL (new opaque
  // origin). Because reuse_global_for_unowned_main_frame is enabled, existing
  // wildcard pipes must stay connected, while Restricted remains disallowed.
  NavigateAndCommit(GURL("data:text/html,<html>first</html>"));
  ASSERT_EQ(initial_rfh, main_test_rfh());

  FakeGinJavaBridge::FlushJavaBridgeThread();
  main_host.FlushForTesting();
  public_remote.FlushForTesting();
  transient_remote.FlushForTesting();
  EXPECT_TRUE(main_host.is_connected());
  EXPECT_TRUE(public_remote.is_connected());
  EXPECT_TRUE(transient_remote.is_connected());

  base::test::TestFuture<mojom::GinJavaBridgeError, base::ListValue>
      to_string_future;
  transient_remote->InvokeMethod("toString", base::ListValue(),
                                 to_string_future.GetCallback());
  EXPECT_EQ(mojom::GinJavaBridgeError::kGinJavaBridgeNoError,
            to_string_future.Get<0>());
  EXPECT_EQ("public", to_string_future.Get<1>()[0].GetString());

  // Re-binding and passing the pre-navigation transient object as an argument
  // must also continue to work after the document origin migrates.
  mojo::Remote<mojom::GinJavaBridgeRemoteObject> rebound_transient_remote;
  main_host->GetObject(transient_id,
                       rebound_transient_remote.BindNewPipeAndPassReceiver());
  base::ListValue equals_args;
  equals_args.Append(base::Value::FromUniquePtrValue(
      GinJavaBridgeValue::CreateObjectIDValue(transient_id)));
  base::test::TestFuture<mojom::GinJavaBridgeError, base::ListValue>
      equals_future;
  rebound_transient_remote->InvokeMethod("equals", std::move(equals_args),
                                         equals_future.GetCallback());
  EXPECT_EQ(mojom::GinJavaBridgeError::kGinJavaBridgeNoError,
            equals_future.Get<0>());
  EXPECT_TRUE(equals_future.Get<1>()[0].GetBool());

  ThreadSafeBadMessageObserver bad_message_observer;
  mojo::Remote<mojom::GinJavaBridgeRemoteObject> restricted_remote;
  main_host->GetObject(restricted_id,
                       restricted_remote.BindNewPipeAndPassReceiver());
  EXPECT_EQ("GinJavaBridge: origin is not allowed to access object",
            bad_message_observer.WaitForBadMessage());
}

TEST_F(GinJavaBridgeDispatcherHostTest,
       TransientReturnedObjectInheritsOriginRestriction) {
  NavigateAndCommit(GURL("https://trusted.example/index.html"));
  TestRenderFrameHost* child_rfh = main_test_rfh()->AppendChild("subframe");
  auto child_nav = NavigationSimulator::CreateRendererInitiated(
      GURL("https://attacker.example/sub.html"), child_rfh);
  child_nav->Commit();
  child_rfh =
      static_cast<TestRenderFrameHost*>(child_nav->GetFinalRenderFrameHost());

  FakeGinJavaBridge* main_bridge = CreateBridgeForFrame(main_rfh());
  FakeGinJavaBridge* child_bridge = CreateBridgeForFrame(child_rfh);

  GinJavaBridgeDispatcherHost* host = CreateDispatcherHost();
  JNIEnv* env = base::android::AttachCurrentThread();
  auto java_string = base::android::ConvertUTF8ToJavaString(env, "secret");
  auto public_str = base::android::ConvertUTF8ToJavaString(env, "public");
  host->AddNamedObject("AuthBridge", java_string,
                       base::android::ScopedJavaLocalRef<jclass>(),
                       CreateMatcher({"https://trusted.example"}));
  host->AddNamedObject("Public", public_str,
                       base::android::ScopedJavaLocalRef<jclass>(),
                       CreateMatcher({"*"}));
  main_bridge->Flush();
  child_bridge->Flush();

  std::optional<int32_t> object_id = main_bridge->GetObjectId("AuthBridge");
  ASSERT_TRUE(object_id.has_value());

  mojo::Remote<mojom::GinJavaBridgeHost> main_host =
      main_bridge->TakeHost(main_rfh()->GetDocumentToken());
  ASSERT_TRUE(main_host.is_bound());
  mojo::Remote<mojom::GinJavaBridgeRemoteObject> main_remote_object;
  main_host->GetObject(*object_id,
                       main_remote_object.BindNewPipeAndPassReceiver());

  // java.lang.String.subSequence(int, int) returns java.lang.CharSequence
  // (JavaType::TypeObject), which creates a transient GinJavaBoundObject.
  base::ListValue args;
  args.Append(0);
  args.Append(3);
  base::test::TestFuture<mojom::GinJavaBridgeError, base::ListValue>
      subseq_future;
  main_remote_object->InvokeMethod("subSequence", std::move(args),
                                   subseq_future.GetCallback());
  ASSERT_EQ(mojom::GinJavaBridgeError::kGinJavaBridgeNoError,
            subseq_future.Get<0>());
  ASSERT_EQ(1u, subseq_future.Get<1>().size());
  std::unique_ptr<const GinJavaBridgeValue> gin_val =
      GinJavaBridgeValue::FromValue(&subseq_future.Get<1>()[0]);
  ASSERT_TRUE(gin_val);
  ASSERT_TRUE(gin_val->IsType(GinJavaBridgeValue::TYPE_OBJECT_ID));
  int32_t transient_id = 0;
  ASSERT_TRUE(gin_val->GetAsObjectID(&transient_id));

  // Allowed origin can bind and invoke methods on the transient object.
  mojo::Remote<mojom::GinJavaBridgeRemoteObject> transient_remote;
  main_host->GetObject(transient_id,
                       transient_remote.BindNewPipeAndPassReceiver());
  base::test::TestFuture<mojom::GinJavaBridgeError, base::ListValue>
      to_string_future;
  transient_remote->InvokeMethod("toString", base::ListValue(),
                                 to_string_future.GetCallback());
  EXPECT_EQ(mojom::GinJavaBridgeError::kGinJavaBridgeNoError,
            to_string_future.Get<0>());
  ASSERT_EQ(1u, to_string_future.Get<1>().size());
  EXPECT_EQ("sec", to_string_future.Get<1>()[0].GetString());

  // Disallowed cross-origin frame (which receives GinJavaBridgeHost via
  // "Public") cannot bind the transient object by ID.
  mojo::Remote<mojom::GinJavaBridgeHost> child_host =
      child_bridge->TakeHost(child_rfh->GetDocumentToken());
  ASSERT_TRUE(child_host.is_bound());
  ASSERT_TRUE(child_host.is_connected());

  ThreadSafeBadMessageObserver bad_message_observer;
  mojo::Remote<mojom::GinJavaBridgeRemoteObject> attacker_transient_remote;
  child_host->GetObject(transient_id,
                        attacker_transient_remote.BindNewPipeAndPassReceiver());
  EXPECT_EQ("GinJavaBridge: origin is not allowed to access object",
            bad_message_observer.WaitForBadMessage());
}

TEST_F(GinJavaBridgeDispatcherHostTest,
       TransientReturnedObjectScopedToInvokingOrigin) {
  NavigateAndCommit(GURL("https://trusted.example/index.html"));
  TestRenderFrameHost* child_rfh = main_test_rfh()->AppendChild("subframe");
  auto child_nav = NavigationSimulator::CreateRendererInitiated(
      GURL("https://other.example/sub.html"), child_rfh);
  child_nav->Commit();
  child_rfh =
      static_cast<TestRenderFrameHost*>(child_nav->GetFinalRenderFrameHost());

  FakeGinJavaBridge* main_bridge = CreateBridgeForFrame(main_rfh());
  FakeGinJavaBridge* child_bridge = CreateBridgeForFrame(child_rfh);

  GinJavaBridgeDispatcherHost* host = CreateDispatcherHost();
  JNIEnv* env = base::android::AttachCurrentThread();
  auto shared_str = base::android::ConvertUTF8ToJavaString(env, "secret");
  host->AddNamedObject(
      "SharedBridge", shared_str, base::android::ScopedJavaLocalRef<jclass>(),
      CreateMatcher({"https://trusted.example", "https://other.example"}));
  main_bridge->Flush();
  child_bridge->Flush();

  int32_t shared_id = *main_bridge->GetObjectId("SharedBridge");

  mojo::Remote<mojom::GinJavaBridgeHost> main_host =
      main_bridge->TakeHost(main_rfh()->GetDocumentToken());
  ASSERT_TRUE(main_host.is_bound());
  mojo::Remote<mojom::GinJavaBridgeRemoteObject> main_shared_remote;
  main_host->GetObject(shared_id,
                       main_shared_remote.BindNewPipeAndPassReceiver());

  // Invoke subSequence from trusted.example to obtain a transient object.
  base::ListValue args;
  args.Append(0);
  args.Append(3);
  base::test::TestFuture<mojom::GinJavaBridgeError, base::ListValue>
      subseq_future;
  main_shared_remote->InvokeMethod("subSequence", std::move(args),
                                   subseq_future.GetCallback());
  ASSERT_EQ(mojom::GinJavaBridgeError::kGinJavaBridgeNoError,
            subseq_future.Get<0>());
  int32_t transient_id = 0;
  ASSERT_TRUE(GinJavaBridgeValue::FromValue(&subseq_future.Get<1>()[0])
                  ->GetAsObjectID(&transient_id));

  // trusted.example can bind and invoke methods on the transient object.
  mojo::Remote<mojom::GinJavaBridgeRemoteObject> transient_remote;
  main_host->GetObject(transient_id,
                       transient_remote.BindNewPipeAndPassReceiver());
  base::test::TestFuture<mojom::GinJavaBridgeError, base::ListValue>
      to_string_future;
  transient_remote->InvokeMethod("toString", base::ListValue(),
                                 to_string_future.GetCallback());
  EXPECT_EQ(mojom::GinJavaBridgeError::kGinJavaBridgeNoError,
            to_string_future.Get<0>());
  EXPECT_EQ("sec", to_string_future.Get<1>()[0].GetString());

  // Even though other.example is also allowed to access SharedBridge, it was
  // not returned this transient object and must neither pass it as an argument
  // nor bind it via GetObject.
  mojo::Remote<mojom::GinJavaBridgeHost> child_host =
      child_bridge->TakeHost(child_rfh->GetDocumentToken());
  ASSERT_TRUE(child_host.is_bound());
  mojo::Remote<mojom::GinJavaBridgeRemoteObject> child_shared_remote;
  child_host->GetObject(shared_id,
                        child_shared_remote.BindNewPipeAndPassReceiver());
  {
    base::ListValue equals_args;
    equals_args.Append(base::Value::FromUniquePtrValue(
        GinJavaBridgeValue::CreateObjectIDValue(transient_id)));
    ThreadSafeBadMessageObserver bad_message_observer;
    child_shared_remote->InvokeMethod(
        "equals", std::move(equals_args),
        base::BindOnce([](mojom::GinJavaBridgeError, base::ListValue) {
          FAIL() << "InvokeMethod with unauthorized transient arg should fail";
        }));
    EXPECT_EQ("GinJavaBridge: origin is not allowed to pass object",
              bad_message_observer.WaitForBadMessage());
    child_shared_remote.FlushForTesting();
    EXPECT_FALSE(child_shared_remote.is_connected());
  }
  {
    ThreadSafeBadMessageObserver bad_message_observer;
    mojo::Remote<mojom::GinJavaBridgeRemoteObject> other_transient_remote;
    child_host->GetObject(transient_id,
                          other_transient_remote.BindNewPipeAndPassReceiver());
    EXPECT_EQ("GinJavaBridge: origin is not allowed to access object",
              bad_message_observer.WaitForBadMessage());
    other_transient_remote.FlushForTesting();
    EXPECT_FALSE(other_transient_remote.is_connected());
  }
}

TEST_F(GinJavaBridgeDispatcherHostTest,
       SameTransientObjectReturnedToMultipleOriginsAccumulatesAccess) {
  NavigateAndCommit(GURL("https://trusted.example/index.html"));
  TestRenderFrameHost* other_rfh = main_test_rfh()->AppendChild("other");
  auto other_nav = NavigationSimulator::CreateRendererInitiated(
      GURL("https://other.example/sub.html"), other_rfh);
  other_nav->Commit();
  other_rfh =
      static_cast<TestRenderFrameHost*>(other_nav->GetFinalRenderFrameHost());

  TestRenderFrameHost* attacker_rfh = main_test_rfh()->AppendChild("attacker");
  auto attacker_nav = NavigationSimulator::CreateRendererInitiated(
      GURL("https://attacker.example/sub.html"), attacker_rfh);
  attacker_nav->Commit();
  attacker_rfh = static_cast<TestRenderFrameHost*>(
      attacker_nav->GetFinalRenderFrameHost());

  FakeGinJavaBridge* main_bridge = CreateBridgeForFrame(main_rfh());
  FakeGinJavaBridge* other_bridge = CreateBridgeForFrame(other_rfh);
  FakeGinJavaBridge* attacker_bridge = CreateBridgeForFrame(attacker_rfh);

  GinJavaBridgeDispatcherHost* host = CreateDispatcherHost();
  JNIEnv* env = base::android::AttachCurrentThread();
  auto shared_list = CreateJavaArrayListWithString(env, "shared");
  auto public_str = base::android::ConvertUTF8ToJavaString(env, "public");
  host->AddNamedObject(
      "SharedList", shared_list, base::android::ScopedJavaLocalRef<jclass>(),
      CreateMatcher({"https://trusted.example", "https://other.example"}));
  host->AddNamedObject("Public", public_str,
                       base::android::ScopedJavaLocalRef<jclass>(),
                       CreateMatcher({"*"}));
  main_bridge->Flush();
  other_bridge->Flush();
  attacker_bridge->Flush();

  int32_t list_id = *main_bridge->GetObjectId("SharedList");

  // trusted.example retrieves the transient String from SharedList.
  mojo::Remote<mojom::GinJavaBridgeHost> main_host =
      main_bridge->TakeHost(main_rfh()->GetDocumentToken());
  ASSERT_TRUE(main_host.is_bound());
  mojo::Remote<mojom::GinJavaBridgeRemoteObject> main_list_remote;
  main_host->GetObject(list_id, main_list_remote.BindNewPipeAndPassReceiver());
  base::ListValue main_get_args;
  main_get_args.Append(0);
  base::test::TestFuture<mojom::GinJavaBridgeError, base::ListValue>
      main_get_future;
  main_list_remote->InvokeMethod("get", std::move(main_get_args),
                                 main_get_future.GetCallback());
  ASSERT_EQ(mojom::GinJavaBridgeError::kGinJavaBridgeNoError,
            main_get_future.Get<0>());
  int32_t transient_id = 0;
  ASSERT_TRUE(GinJavaBridgeValue::FromValue(&main_get_future.Get<1>()[0])
                  ->GetAsObjectID(&transient_id));

  // other.example also retrieves the same Java instance, accumulating access.
  mojo::Remote<mojom::GinJavaBridgeHost> other_host =
      other_bridge->TakeHost(other_rfh->GetDocumentToken());
  ASSERT_TRUE(other_host.is_bound());
  mojo::Remote<mojom::GinJavaBridgeRemoteObject> other_list_remote;
  other_host->GetObject(list_id,
                        other_list_remote.BindNewPipeAndPassReceiver());
  base::ListValue other_get_args;
  other_get_args.Append(0);
  base::test::TestFuture<mojom::GinJavaBridgeError, base::ListValue>
      other_get_future;
  other_list_remote->InvokeMethod("get", std::move(other_get_args),
                                  other_get_future.GetCallback());
  ASSERT_EQ(mojom::GinJavaBridgeError::kGinJavaBridgeNoError,
            other_get_future.Get<0>());
  int32_t other_transient_id = 0;
  ASSERT_TRUE(GinJavaBridgeValue::FromValue(&other_get_future.Get<1>()[0])
                  ->GetAsObjectID(&other_transient_id));
  EXPECT_EQ(transient_id, other_transient_id);

  // Both trusted.example and other.example can bind and use the shared
  // transient object (including passing it as an argument).
  mojo::Remote<mojom::GinJavaBridgeRemoteObject> main_transient_remote;
  main_host->GetObject(transient_id,
                       main_transient_remote.BindNewPipeAndPassReceiver());
  base::test::TestFuture<mojom::GinJavaBridgeError, base::ListValue>
      main_to_str_future;
  main_transient_remote->InvokeMethod("toString", base::ListValue(),
                                      main_to_str_future.GetCallback());
  EXPECT_EQ(mojom::GinJavaBridgeError::kGinJavaBridgeNoError,
            main_to_str_future.Get<0>());
  EXPECT_EQ("shared", main_to_str_future.Get<1>()[0].GetString());

  mojo::Remote<mojom::GinJavaBridgeRemoteObject> other_transient_remote;
  other_host->GetObject(transient_id,
                        other_transient_remote.BindNewPipeAndPassReceiver());
  base::test::TestFuture<mojom::GinJavaBridgeError, base::ListValue>
      other_to_str_future;
  other_transient_remote->InvokeMethod("toString", base::ListValue(),
                                       other_to_str_future.GetCallback());
  EXPECT_EQ(mojom::GinJavaBridgeError::kGinJavaBridgeNoError,
            other_to_str_future.Get<0>());
  EXPECT_EQ("shared", other_to_str_future.Get<1>()[0].GetString());

  base::ListValue contains_args;
  contains_args.Append(base::Value::FromUniquePtrValue(
      GinJavaBridgeValue::CreateObjectIDValue(transient_id)));
  base::test::TestFuture<mojom::GinJavaBridgeError, base::ListValue>
      contains_future;
  other_list_remote->InvokeMethod("contains", std::move(contains_args),
                                  contains_future.GetCallback());
  EXPECT_EQ(mojom::GinJavaBridgeError::kGinJavaBridgeNoError,
            contains_future.Get<0>());
  EXPECT_TRUE(contains_future.Get<1>()[0].GetBool());

  // An unrelated origin with a wildcard bridge still cannot access it.
  mojo::Remote<mojom::GinJavaBridgeHost> attacker_host =
      attacker_bridge->TakeHost(attacker_rfh->GetDocumentToken());
  ASSERT_TRUE(attacker_host.is_bound());
  ThreadSafeBadMessageObserver bad_message_observer;
  mojo::Remote<mojom::GinJavaBridgeRemoteObject> attacker_transient_remote;
  attacker_host->GetObject(
      transient_id, attacker_transient_remote.BindNewPipeAndPassReceiver());
  EXPECT_EQ("GinJavaBridge: origin is not allowed to access object",
            bad_message_observer.WaitForBadMessage());
}

TEST_F(GinJavaBridgeDispatcherHostTest,
       RestrictedObjectIdAsArgumentBlockedForDisallowedOrigin) {
  NavigateAndCommit(GURL("https://trusted.example/index.html"));
  TestRenderFrameHost* child_rfh = main_test_rfh()->AppendChild("subframe");
  auto child_nav = NavigationSimulator::CreateRendererInitiated(
      GURL("https://attacker.example/sub.html"), child_rfh);
  child_nav->Commit();
  child_rfh =
      static_cast<TestRenderFrameHost*>(child_nav->GetFinalRenderFrameHost());

  FakeGinJavaBridge* main_bridge = CreateBridgeForFrame(main_rfh());
  FakeGinJavaBridge* child_bridge = CreateBridgeForFrame(child_rfh);

  GinJavaBridgeDispatcherHost* host = CreateDispatcherHost();
  JNIEnv* env = base::android::AttachCurrentThread();
  auto restricted_str = base::android::ConvertUTF8ToJavaString(env, "secret");
  auto public_str = base::android::ConvertUTF8ToJavaString(env, "secret");
  host->AddNamedObject("Restricted", restricted_str,
                       base::android::ScopedJavaLocalRef<jclass>(),
                       CreateMatcher({"https://trusted.example"}));
  host->AddNamedObject("Public", public_str,
                       base::android::ScopedJavaLocalRef<jclass>(),
                       CreateMatcher({"*"}));
  main_bridge->Flush();
  child_bridge->Flush();

  int32_t restricted_id = *main_bridge->GetObjectId("Restricted");
  int32_t public_id = *main_bridge->GetObjectId("Public");

  // From trusted.example, passing Restricted's object_id to Public.equals()
  // resolves Restricted ("secret".equals("secret") == true).
  mojo::Remote<mojom::GinJavaBridgeHost> main_host =
      main_bridge->TakeHost(main_rfh()->GetDocumentToken());
  ASSERT_TRUE(main_host.is_bound());
  mojo::Remote<mojom::GinJavaBridgeRemoteObject> main_public_remote;
  main_host->GetObject(public_id,
                       main_public_remote.BindNewPipeAndPassReceiver());
  base::ListValue main_args;
  main_args.Append(base::Value::FromUniquePtrValue(
      GinJavaBridgeValue::CreateObjectIDValue(restricted_id)));
  base::test::TestFuture<mojom::GinJavaBridgeError, base::ListValue>
      main_equals_future;
  main_public_remote->InvokeMethod("equals", std::move(main_args),
                                   main_equals_future.GetCallback());
  ASSERT_EQ(mojom::GinJavaBridgeError::kGinJavaBridgeNoError,
            main_equals_future.Get<0>());
  EXPECT_TRUE(main_equals_future.Get<1>()[0].GetBool());

  // From attacker.example, passing Restricted's object_id to Public.equals()
  // must be rejected as a bad message without invoking the Java method.
  mojo::Remote<mojom::GinJavaBridgeHost> child_host =
      child_bridge->TakeHost(child_rfh->GetDocumentToken());
  ASSERT_TRUE(child_host.is_bound());
  mojo::Remote<mojom::GinJavaBridgeRemoteObject> child_public_remote;
  child_host->GetObject(public_id,
                        child_public_remote.BindNewPipeAndPassReceiver());
  base::ListValue child_args;
  child_args.Append(base::Value::FromUniquePtrValue(
      GinJavaBridgeValue::CreateObjectIDValue(restricted_id)));
  ThreadSafeBadMessageObserver bad_message_observer;
  child_public_remote->InvokeMethod(
      "equals", std::move(child_args),
      base::BindOnce([](mojom::GinJavaBridgeError, base::ListValue) {
        FAIL() << "InvokeMethod with unauthorized object arg should fail";
      }));
  EXPECT_EQ("GinJavaBridge: origin is not allowed to pass object",
            bad_message_observer.WaitForBadMessage());
  child_public_remote.FlushForTesting();
  EXPECT_FALSE(child_public_remote.is_connected());
}

TEST_F(GinJavaBridgeDispatcherHostTest,
       RemoveNamedObjectPreservesExistingBindingAndDropsInFlightGetObject) {
  NavigateAndCommit(GURL("https://trusted.example/index.html"));
  TestRenderFrameHost* child_rfh = main_test_rfh()->AppendChild("subframe");
  auto child_nav = NavigationSimulator::CreateRendererInitiated(
      GURL("https://attacker.example/sub.html"), child_rfh);
  child_nav->Commit();
  child_rfh =
      static_cast<TestRenderFrameHost*>(child_nav->GetFinalRenderFrameHost());

  FakeGinJavaBridge* main_bridge = CreateBridgeForFrame(main_rfh());
  FakeGinJavaBridge* child_bridge = CreateBridgeForFrame(child_rfh);

  GinJavaBridgeDispatcherHost* host = CreateDispatcherHost();
  JNIEnv* env = base::android::AttachCurrentThread();
  auto java_string = base::android::ConvertUTF8ToJavaString(env, "secret");
  auto late_string = base::android::ConvertUTF8ToJavaString(env, "late_secret");
  auto public_string = base::android::ConvertUTF8ToJavaString(env, "public");
  host->AddNamedObject("AuthBridge", java_string,
                       base::android::ScopedJavaLocalRef<jclass>(),
                       CreateMatcher({"https://trusted.example"}));
  host->AddNamedObject("LateBridge", late_string,
                       base::android::ScopedJavaLocalRef<jclass>(),
                       CreateMatcher({"https://trusted.example"}));
  host->AddNamedObject("Public", public_string,
                       base::android::ScopedJavaLocalRef<jclass>(),
                       CreateMatcher({"*"}));
  main_bridge->Flush();
  child_bridge->Flush();

  int32_t object_id = *main_bridge->GetObjectId("AuthBridge");
  int32_t late_object_id = *main_bridge->GetObjectId("LateBridge");

  mojo::Remote<mojom::GinJavaBridgeHost> main_host =
      main_bridge->TakeHost(main_rfh()->GetDocumentToken());
  ASSERT_TRUE(main_host.is_bound());
  mojo::Remote<mojom::GinJavaBridgeRemoteObject> main_remote_object;
  main_host->GetObject(object_id,
                       main_remote_object.BindNewPipeAndPassReceiver());
  main_remote_object.FlushForTesting();
  ASSERT_TRUE(main_remote_object.is_connected());

  mojo::Remote<mojom::GinJavaBridgeHost> attacker_host =
      child_bridge->TakeHost(child_rfh->GetDocumentToken());
  ASSERT_TRUE(attacker_host.is_bound());

  host->RemoveNamedObject("AuthBridge");
  host->RemoveNamedObject("LateBridge");

  // Already-bound wrapper on the allowed origin remains usable until reload.
  base::test::TestFuture<mojom::GinJavaBridgeError, base::ListValue>
      invoke_future;
  main_remote_object->InvokeMethod("toString", base::ListValue(),
                                   invoke_future.GetCallback());
  EXPECT_EQ(mojom::GinJavaBridgeError::kGinJavaBridgeNoError,
            invoke_future.Get<0>());
  EXPECT_EQ("secret", invoke_future.Get<1>()[0].GetString());

  // An in-flight GetObject from the previously allowed origin (before any
  // holder was added) is dropped without reporting a bad message.
  {
    ThreadSafeBadMessageObserver bad_message_observer;
    mojo::Remote<mojom::GinJavaBridgeRemoteObject> late_main_object;
    main_host->GetObject(late_object_id,
                         late_main_object.BindNewPipeAndPassReceiver());
    late_main_object.FlushForTesting();
    EXPECT_FALSE(late_main_object.is_connected());
    EXPECT_FALSE(bad_message_observer.IsReady());
  }

  // Disallowed origin attempting GetObject after removal is still rejected as
  // a bad message.
  ThreadSafeBadMessageObserver bad_message_observer;
  mojo::Remote<mojom::GinJavaBridgeRemoteObject> attacker_object;
  attacker_host->GetObject(late_object_id,
                           attacker_object.BindNewPipeAndPassReceiver());
  EXPECT_EQ("GinJavaBridge: origin is not allowed to access object",
            bad_message_observer.WaitForBadMessage());
  attacker_object.FlushForTesting();
  EXPECT_FALSE(attacker_object.is_connected());
}

TEST_F(
    GinJavaBridgeDispatcherHostTest,
    PreservedInitialEmptyDocumentStateDoesNotBlockNewHostForCommittedDocument) {
  base::test::ScopedFeatureList feature_list = DisableRenderFrameHostSwapping();
  NavigateAndCommit(GURL("https://trusted.example.test/index.html"));
  CreateBridgeForFrame(main_test_rfh());

  GinJavaBridgeDispatcherHost* host = CreateDispatcherHost();
  JNIEnv* env = base::android::AttachCurrentThread();
  auto first_str = base::android::ConvertUTF8ToJavaString(env, "first");

  TestRenderFrameHost* child_rfh = main_test_rfh()->AppendChild("subframe");
  FakeGinJavaBridge* child_bridge = CreateBridgeForFrame(child_rfh);
  const blink::DocumentToken token0 = child_rfh->GetDocumentToken();

  host->AddNamedObject("First", first_str,
                       base::android::ScopedJavaLocalRef<jclass>(),
                       CreateMatcher({"https://trusted.example.test"}));
  child_bridge->Flush();
  int32_t first_id = *child_bridge->GetObjectId("First");

  mojo::Remote<mojom::GinJavaBridgeHost> host0 = child_bridge->TakeHost(token0);
  ASSERT_TRUE(host0.is_bound());
  mojo::Remote<mojom::GinJavaBridgeRemoteObject> obj0;
  host0->GetObject(first_id, obj0.BindNewPipeAndPassReceiver());
  obj0.FlushForTesting();
  ASSERT_TRUE(obj0.is_connected());

  host->RemoveNamedObject("First");

  auto nav1 = NavigationSimulator::CreateRendererInitiated(
      GURL("https://trusted.example.test/child1.html"), child_rfh);
  nav1->Commit();
  ASSERT_EQ(child_rfh, nav1->GetFinalRenderFrameHost());
  const blink::DocumentToken token1 = child_rfh->GetDocumentToken();
  ASSERT_NE(token0, token1);

  child_bridge->Flush();
  host0.FlushForTesting();
  obj0.FlushForTesting();
  EXPECT_TRUE(host0.is_connected());
  EXPECT_TRUE(obj0.is_connected());
  EXPECT_FALSE(child_bridge->HasHost(token1));

  auto second_str = base::android::ConvertUTF8ToJavaString(env, "second");
  host->AddNamedObject("Second", second_str,
                       base::android::ScopedJavaLocalRef<jclass>(),
                       CreateMatcher({"https://trusted.example.test"}));
  child_bridge->Flush();

  EXPECT_TRUE(child_bridge->HasHost(token1));
  EXPECT_EQ(1, child_bridge->host_count_for(token0));

  mojo::Remote<mojom::GinJavaBridgeHost> host1 = child_bridge->TakeHost(token1);
  ASSERT_TRUE(host1.is_bound());
  ASSERT_TRUE(host1.is_connected());

  mojo::Remote<mojom::GinJavaBridgeRemoteObject> obj1;
  host1->GetObject(*child_bridge->GetObjectId("Second"),
                   obj1.BindNewPipeAndPassReceiver());
  base::test::TestFuture<mojom::GinJavaBridgeError, base::ListValue>
      invoke_future;
  obj1->InvokeMethod("toString", base::ListValue(),
                     invoke_future.GetCallback());
  EXPECT_EQ(mojom::GinJavaBridgeError::kGinJavaBridgeNoError,
            invoke_future.Get<0>());
  ASSERT_EQ(1u, invoke_future.Get<1>().size());
  EXPECT_EQ("second", invoke_future.Get<1>()[0].GetString());

  auto nav2 = NavigationSimulator::CreateRendererInitiated(
      GURL("https://trusted.example.test/child2.html"), child_rfh);
  nav2->Commit();
  ASSERT_EQ(child_rfh, nav2->GetFinalRenderFrameHost());

  FakeGinJavaBridge::FlushJavaBridgeThread();
  host0.FlushForTesting();
  obj0.FlushForTesting();
  host1.FlushForTesting();
  obj1.FlushForTesting();
  EXPECT_FALSE(host0.is_connected());
  EXPECT_FALSE(obj0.is_connected());
  EXPECT_FALSE(host1.is_connected());
  EXPECT_FALSE(obj1.is_connected());
}

TEST_F(GinJavaBridgeDispatcherHostTest,
       RendererCrashTearsDownDocumentHostAndTransientObjects) {
  NavigateAndCommit(GURL("https://trusted.example/index.html"));
  FakeGinJavaBridge* bridge = CreateBridgeForFrame(main_rfh());
  GinJavaBridgeDispatcherHost* host = CreateDispatcherHost();

  JNIEnv* env = base::android::AttachCurrentThread();
  auto java_string = base::android::ConvertUTF8ToJavaString(env, "secret");
  host->AddNamedObject("AuthBridge", java_string,
                       base::android::ScopedJavaLocalRef<jclass>(),
                       CreateMatcher({"https://trusted.example"}));
  bridge->Flush();

  mojo::Remote<mojom::GinJavaBridgeHost> host_remote =
      bridge->TakeHost(main_rfh()->GetDocumentToken());
  ASSERT_TRUE(host_remote.is_bound());
  mojo::Remote<mojom::GinJavaBridgeRemoteObject> remote_object;
  host_remote->GetObject(*bridge->GetObjectId("AuthBridge"),
                         remote_object.BindNewPipeAndPassReceiver());

  // Invoke subSequence to create a transient object without calling GetObject()
  // for it, so only InvokeMethod's document holder keeps it alive.
  base::ListValue args;
  args.Append(0);
  args.Append(3);
  base::test::TestFuture<mojom::GinJavaBridgeError, base::ListValue>
      subseq_future;
  remote_object->InvokeMethod("subSequence", std::move(args),
                              subseq_future.GetCallback());
  ASSERT_EQ(mojom::GinJavaBridgeError::kGinJavaBridgeNoError,
            subseq_future.Get<0>());
  int32_t transient_id = 0;
  ASSERT_TRUE(GinJavaBridgeValue::FromValue(&subseq_future.Get<1>()[0])
                  ->GetAsObjectID(&transient_id));
  ASSERT_FALSE(host->GetObjectWeakRef(transient_id).get(env).is_null());

  process()->SimulateCrash();
  FakeGinJavaBridge::FlushJavaBridgeThread();
  host_remote.FlushForTesting();
  remote_object.FlushForTesting();

  EXPECT_NE(nullptr, main_rfh());
  EXPECT_FALSE(host_remote.is_connected());
  EXPECT_FALSE(remote_object.is_connected());
  EXPECT_TRUE(host->GetObjectWeakRef(transient_id).get(env).is_null());
}

TEST_F(
    GinJavaBridgeDispatcherHostTest,
    SynchronousAboutBlankOpaqueOriginUpdatePreservesSameOriginInitialNavigation) {
  base::test::ScopedFeatureList feature_list = DisableRenderFrameHostSwapping();
  NavigateAndCommit(GURL("data:text/html,<html></html>"));
  CreateBridgeForFrame(main_test_rfh());

  GinJavaBridgeDispatcherHost* host = CreateDispatcherHost();
  JNIEnv* env = base::android::AttachCurrentThread();
  auto java_string = base::android::ConvertUTF8ToJavaString(env, "public");

  TestRenderFrameHost* child_rfh = main_test_rfh()->AppendChild("subframe");
  FakeGinJavaBridge* child_bridge = CreateBridgeForFrame(child_rfh);
  const url::Origin initial_origin = child_rfh->GetLastCommittedOrigin();
  const blink::DocumentToken initial_token = child_rfh->GetDocumentToken();

  host->AddNamedObject("Public", java_string,
                       base::android::ScopedJavaLocalRef<jclass>(),
                       CreateMatcher({"*"}));
  child_bridge->Flush();

  mojo::Remote<mojom::GinJavaBridgeHost> child_host =
      child_bridge->TakeHost(initial_token);
  ASSERT_TRUE(child_host.is_bound());
  mojo::Remote<mojom::GinJavaBridgeRemoteObject> child_remote_object;
  child_host->GetObject(*child_bridge->GetObjectId("Public"),
                        child_remote_object.BindNewPipeAndPassReceiver());
  child_remote_object.FlushForTesting();
  ASSERT_TRUE(child_remote_object.is_connected());

  // Simulate a synchronous about:blank renderer commit updating the opaque
  // origin nonce while child_rfh is still on the initial empty document.
  const url::Origin updated_opaque_origin;
  ASSERT_NE(initial_origin, updated_opaque_origin);
  child_rfh->SetLastCommittedOriginForTesting(updated_opaque_origin);

  auto nav = NavigationSimulator::CreateRendererInitiated(GURL("about:blank"),
                                                          child_rfh);
  nav->Commit();
  ASSERT_EQ(child_rfh, nav->GetFinalRenderFrameHost());
  ASSERT_NE(initial_token, child_rfh->GetDocumentToken());
  ASSERT_EQ(updated_opaque_origin, child_rfh->GetLastCommittedOrigin());

  FakeGinJavaBridge::FlushJavaBridgeThread();
  child_host.FlushForTesting();
  child_remote_object.FlushForTesting();
  EXPECT_TRUE(child_host.is_connected());
  EXPECT_TRUE(child_remote_object.is_connected());
}

TEST_F(GinJavaBridgeDispatcherHostTest,
       AbortedNavigationAfterReadyToCommitDisconnectsPendingHost) {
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
  navigation->ReadyToCommit();

  auto* navigation_request =
      NavigationRequest::From(navigation->GetNavigationHandle());
  RenderFrameHost* pending_rfh = navigation_request->GetRenderFrameHost();
  ASSERT_NE(initial_rfh, pending_rfh);
  const blink::DocumentToken pending_token =
      navigation_request->GetDocumentToken();

  FakeGinJavaBridge* pending_bridge = bridge_installer.GetBridge(pending_rfh);
  ASSERT_NE(nullptr, pending_bridge);
  pending_bridge->Flush();

  mojo::Remote<mojom::GinJavaBridgeHost> pending_host =
      pending_bridge->TakeHost(pending_token);
  ASSERT_TRUE(pending_host.is_bound());
  ASSERT_TRUE(pending_host.is_connected());

  navigation->AbortCommit();
  FakeGinJavaBridge::FlushJavaBridgeThread();
  pending_host.FlushForTesting();
  EXPECT_FALSE(pending_host.is_connected());
}

TEST_F(GinJavaBridgeDispatcherHostTest,
       TransientObjectReleasedWhenOnlyHoldingDocumentNavigatesAway) {
  base::test::ScopedFeatureList feature_list = DisableRenderFrameHostSwapping();
  NavigateAndCommit(GURL("https://trusted.example.test/index.html"));
  CreateBridgeForFrame(main_test_rfh());

  GinJavaBridgeDispatcherHost* host = CreateDispatcherHost();
  JNIEnv* env = base::android::AttachCurrentThread();
  auto java_string = base::android::ConvertUTF8ToJavaString(env, "secret");

  TestRenderFrameHost* child_rfh = main_test_rfh()->AppendChild("subframe");
  FakeGinJavaBridge* child_bridge = CreateBridgeForFrame(child_rfh);
  host->AddNamedObject("AuthBridge", java_string,
                       base::android::ScopedJavaLocalRef<jclass>(),
                       CreateMatcher({"https://trusted.example.test"}));
  child_bridge->Flush();

  mojo::Remote<mojom::GinJavaBridgeHost> child_host =
      child_bridge->TakeHost(child_rfh->GetDocumentToken());
  ASSERT_TRUE(child_host.is_bound());
  mojo::Remote<mojom::GinJavaBridgeRemoteObject> child_remote_object;
  child_host->GetObject(*child_bridge->GetObjectId("AuthBridge"),
                        child_remote_object.BindNewPipeAndPassReceiver());

  base::ListValue args;
  args.Append(0);
  args.Append(3);
  base::test::TestFuture<mojom::GinJavaBridgeError, base::ListValue>
      subseq_future;
  child_remote_object->InvokeMethod("subSequence", std::move(args),
                                    subseq_future.GetCallback());
  ASSERT_EQ(mojom::GinJavaBridgeError::kGinJavaBridgeNoError,
            subseq_future.Get<0>());
  int32_t transient_id = 0;
  ASSERT_TRUE(GinJavaBridgeValue::FromValue(&subseq_future.Get<1>()[0])
                  ->GetAsObjectID(&transient_id));
  ASSERT_FALSE(host->GetObjectWeakRef(transient_id).get(env).is_null());

  auto nav = NavigationSimulator::CreateRendererInitiated(
      GURL("https://attacker.example.test/sub.html"), child_rfh);
  nav->Commit();
  ASSERT_EQ(child_rfh, nav->GetFinalRenderFrameHost());

  FakeGinJavaBridge::FlushJavaBridgeThread();
  EXPECT_TRUE(host->GetObjectWeakRef(transient_id).get(env).is_null());
}

TEST_F(GinJavaBridgeDispatcherHostTest,
       DetachingChildFrameDisconnectsPipesAndReleasesTransientObjects) {
  NavigateAndCommit(GURL("https://trusted.example/index.html"));
  CreateBridgeForFrame(main_test_rfh());

  GinJavaBridgeDispatcherHost* host = CreateDispatcherHost();
  JNIEnv* env = base::android::AttachCurrentThread();
  auto java_string = base::android::ConvertUTF8ToJavaString(env, "secret");

  TestRenderFrameHost* child_rfh = main_test_rfh()->AppendChild("subframe");
  FakeGinJavaBridge* child_bridge = CreateBridgeForFrame(child_rfh);
  host->AddNamedObject("AuthBridge", java_string,
                       base::android::ScopedJavaLocalRef<jclass>(),
                       CreateMatcher({"https://trusted.example"}));
  child_bridge->Flush();

  mojo::Remote<mojom::GinJavaBridgeHost> child_host =
      child_bridge->TakeHost(child_rfh->GetDocumentToken());
  ASSERT_TRUE(child_host.is_bound());
  mojo::Remote<mojom::GinJavaBridgeRemoteObject> child_remote_object;
  child_host->GetObject(*child_bridge->GetObjectId("AuthBridge"),
                        child_remote_object.BindNewPipeAndPassReceiver());

  base::ListValue args;
  args.Append(0);
  args.Append(3);
  base::test::TestFuture<mojom::GinJavaBridgeError, base::ListValue>
      subseq_future;
  child_remote_object->InvokeMethod("subSequence", std::move(args),
                                    subseq_future.GetCallback());
  ASSERT_EQ(mojom::GinJavaBridgeError::kGinJavaBridgeNoError,
            subseq_future.Get<0>());
  int32_t transient_id = 0;
  ASSERT_TRUE(GinJavaBridgeValue::FromValue(&subseq_future.Get<1>()[0])
                  ->GetAsObjectID(&transient_id));
  mojo::Remote<mojom::GinJavaBridgeRemoteObject> transient_remote;
  child_host->GetObject(transient_id,
                        transient_remote.BindNewPipeAndPassReceiver());
  transient_remote.FlushForTesting();
  ASSERT_TRUE(transient_remote.is_connected());
  ASSERT_FALSE(host->GetObjectWeakRef(transient_id).get(env).is_null());

  RenderFrameHostTester::For(child_rfh)->Detach();

  FakeGinJavaBridge::FlushJavaBridgeThread();
  child_host.FlushForTesting();
  child_remote_object.FlushForTesting();
  transient_remote.FlushForTesting();
  EXPECT_FALSE(child_host.is_connected());
  EXPECT_FALSE(child_remote_object.is_connected());
  EXPECT_FALSE(transient_remote.is_connected());
  EXPECT_TRUE(host->GetObjectWeakRef(transient_id).get(env).is_null());
}

}  // namespace content
