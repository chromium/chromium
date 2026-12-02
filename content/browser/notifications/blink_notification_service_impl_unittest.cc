// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/notifications/blink_notification_service_impl.h"

#include <stdint.h>

#include <memory>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/test_simple_task_runner.h"
#include "base/time/time.h"
#include "content/browser/notifications/notification_event_dispatcher_impl.h"
#include "content/browser/notifications/platform_notification_context_impl.h"
#include "content/browser/service_worker/embedded_worker_test_helper.h"
#include "content/browser/service_worker/fake_service_worker.h"
#include "content/browser/service_worker/service_worker_context_core.h"
#include "content/browser/service_worker/service_worker_context_wrapper.h"
#include "content/browser/storage_partition_impl.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/notification_database_data.h"
#include "content/public/browser/weak_document_ptr.h"
#include "content/public/common/content_client.h"
#include "content/public/common/content_features.h"
#include "content/public/common/persistent_notification_status.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/mock_permission_manager.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/web_contents_tester.h"
#include "content/test/mock_platform_notification_service.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/system/functions.h"
#include "net/base/schemeful_site.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/notifications/notification_constants.h"
#include "third_party/blink/public/common/notifications/notification_resources.h"
#include "third_party/blink/public/common/notifications/platform_notification_data.h"
#include "third_party/blink/public/common/permissions/permission_utils.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/mojom/notifications/notification.mojom.h"
#include "third_party/blink/public/mojom/notifications/notification_service.mojom.h"
#include "third_party/blink/public/mojom/permissions/permission_status.mojom.h"
#include "third_party/blink/public/mojom/service_worker/service_worker_registration_options.mojom.h"
#include "third_party/blink/public/mojom/storage_key/ancestor_chain_bit.mojom.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/gfx/image/image_unittest_util.h"

using ::testing::_;
using ::testing::Return;

MATCHER_P(PermissionTypeMatcher, id, "") {
  return ::testing::Matches(::testing::Eq(id))(
      blink::PermissionDescriptorToPermissionType(arg));
}

namespace content {

namespace {

const char kTestOrigin[] = "https://example.com";
const char kOtherTestOrigin[] = "https://other.test";
const char kBadMessageInvalidNotificationTriggerTimestamp[] =
    "Received an invalid notification trigger timestamp.";
const char kBadMessageEmptyNotificationId[] =
    "Received an empty notification ID.";
const char kBadMessageNonPersistentNotificationWithActions[] =
    "Received a non-persistent notification with actions.";

// Counts the notification events that reach the service worker.
class NotificationEventCountingServiceWorker : public FakeServiceWorker {
 public:
  explicit NotificationEventCountingServiceWorker(
      EmbeddedWorkerTestHelper* helper)
      : FakeServiceWorker(helper) {}
  ~NotificationEventCountingServiceWorker() override = default;

  int click_count() const { return click_count_; }
  int close_count() const { return close_count_; }

  // FakeServiceWorker:
  void DispatchNotificationClickEvent(
      const std::string& notification_id,
      const blink::PlatformNotificationData& notification_data,
      int action_index,
      const std::optional<std::u16string>& reply,
      DispatchNotificationClickEventCallback callback) override {
    ++click_count_;
    FakeServiceWorker::DispatchNotificationClickEvent(
        notification_id, notification_data, action_index, reply,
        std::move(callback));
  }
  void DispatchNotificationCloseEvent(
      const std::string& notification_id,
      const blink::PlatformNotificationData& notification_data,
      DispatchNotificationCloseEventCallback callback) override {
    ++close_count_;
    FakeServiceWorker::DispatchNotificationCloseEvent(
        notification_id, notification_data, std::move(callback));
  }

 private:
  int click_count_ = 0;
  int close_count_ = 0;
};

// Returns the storage key of `kTestOrigin` embedded in `kOtherTestOrigin`.
blink::StorageKey CreateThirdPartyTestStorageKey() {
  return blink::StorageKey::Create(url::Origin::Create(GURL(kTestOrigin)),
                                   net::SchemefulSite(GURL(kOtherTestOrigin)),
                                   blink::mojom::AncestorChainBit::kCrossSite,
                                   /*third_party_partitioning_allowed=*/true);
}

class MockNonPersistentNotificationListener
    : public blink::mojom::NonPersistentNotificationListener {
 public:
  MockNonPersistentNotificationListener() = default;
  ~MockNonPersistentNotificationListener() override = default;

  mojo::PendingRemote<blink::mojom::NonPersistentNotificationListener>
  GetRemote() {
    mojo::PendingRemote<blink::mojom::NonPersistentNotificationListener> remote;
    receiver_.Bind(remote.InitWithNewPipeAndPassReceiver());
    return remote;
  }

  // NonPersistentNotificationListener interface.
  void OnShow() override {}
  void OnClick(OnClickCallback completed_closure) override {
    std::move(completed_closure).Run();
  }
  void OnClose(OnCloseCallback completed_closure) override {
    std::move(completed_closure).Run();
  }

 private:
  mojo::Receiver<blink::mojom::NonPersistentNotificationListener> receiver_{
      this};
};

// Returns notification data with one inline reply (TEXT) action.
blink::PlatformNotificationData CreateNotificationDataWithTextAction() {
  blink::PlatformNotificationData notification_data;
  auto action = blink::mojom::NotificationAction::New();
  action->type = blink::mojom::NotificationActionType::TEXT;
  action->action = "reply_action";
  action->title = u"Reply";
  action->placeholder = u"Placeholder";
  notification_data.actions.push_back(std::move(action));
  return notification_data;
}

}  // anonymous namespace

class BlinkNotificationServiceImplTest : public ::testing::Test {
 public:
  // Using REAL_IO_THREAD would give better coverage for thread safety, but
  // at time of writing EmbeddedWorkerTestHelper didn't seem to support that.
  BlinkNotificationServiceImplTest()
      : task_environment_(BrowserTaskEnvironment::IO_MAINLOOP),
        embedded_worker_helper_(
            std::make_unique<EmbeddedWorkerTestHelper>(base::FilePath())),
        render_process_host_(&browser_context_) {
    browser_context_.SetPlatformNotificationService(
        std::make_unique<MockPlatformNotificationService>(&browser_context_));
  }

  BlinkNotificationServiceImplTest(const BlinkNotificationServiceImplTest&) =
      delete;
  BlinkNotificationServiceImplTest& operator=(
      const BlinkNotificationServiceImplTest&) = delete;

  ~BlinkNotificationServiceImplTest() override = default;

  // ::testing::Test overrides.
  void SetUp() override {
    notification_context_ = new PlatformNotificationContextImpl(
        base::FilePath(), &browser_context_,
        embedded_worker_helper_->context_wrapper());
    notification_context_->Initialize();

    // Wait for notification context to be initialized to avoid TSAN detecting
    // a memory race in tests - in production the PlatformNotificationContext
    // will be initialized long before it is read from so this is fine.
    RunAllTasksUntilIdle();

    contents_ = CreateTestWebContents();

    storage_key_ = blink::StorageKey::CreateFirstParty(
        url::Origin::Create(GURL(kTestOrigin)));

    notification_service_ = std::make_unique<BlinkNotificationServiceImpl>(
        notification_context_.get(), &browser_context_,
        embedded_worker_helper_->context_wrapper(), &render_process_host_,
        storage_key_,
        /*document_url=*/GURL(),
        contents_.get()->GetPrimaryMainFrame()->GetWeakDocumentPtr(),
        RenderProcessHost::NotificationServiceCreatorType::kDocument,
        notification_service_remote_.BindNewPipeAndPassReceiver());

    // Provide a mock permission manager to the |browser_context_|.
    browser_context_.SetPermissionControllerDelegate(
        std::make_unique<testing::NiceMock<MockPermissionManager>>());

    mojo::SetDefaultProcessErrorHandler(
        base::BindRepeating(&BlinkNotificationServiceImplTest::OnMojoError,
                            base::Unretained(this)));
  }

  void TearDown() override {
    mojo::SetDefaultProcessErrorHandler(base::NullCallback());

    embedded_worker_helper_.reset();

    // Give pending shutdown operations a chance to finish.
    base::RunLoop().RunUntilIdle();
  }

  void RegisterServiceWorker(
      scoped_refptr<ServiceWorkerRegistration>* service_worker_registration) {
    RegisterServiceWorkerForKey(GURL(kTestOrigin), storage_key_,
                                service_worker_registration);
  }

  void RegisterServiceWorkerForKey(
      const GURL& scope,
      const blink::StorageKey& storage_key,
      scoped_refptr<ServiceWorkerRegistration>* service_worker_registration) {
    int64_t service_worker_registration_id =
        blink::mojom::kInvalidServiceWorkerRegistrationId;

    blink::mojom::ServiceWorkerRegistrationOptions options;
    options.scope = scope;

    {
      auto fetch_client_settings_object =
          blink::mojom::FetchClientSettingsObject::New();
      fetch_client_settings_object->policy_container_policies =
          blink::mojom::PolicyContainerPolicies::New();
      base::RunLoop run_loop;
      embedded_worker_helper_->context()->RegisterServiceWorker(
          scope.Resolve("sw.js"), storage_key, options,
          std::move(fetch_client_settings_object),
          base::BindOnce(
              &BlinkNotificationServiceImplTest::DidRegisterServiceWorker,
              base::Unretained(this), &service_worker_registration_id,
              run_loop.QuitClosure()),
          /*requesting_frame_id=*/GlobalRenderFrameHostId(),
          PolicyContainerPolicies());
      run_loop.Run();
    }

    if (service_worker_registration_id ==
        blink::mojom::kInvalidServiceWorkerRegistrationId) {
      ADD_FAILURE() << "Could not obtain a valid Service Worker registration";
    }

    {
      base::RunLoop run_loop;
      embedded_worker_helper_->context()->registry().FindRegistrationForId(
          service_worker_registration_id, storage_key,
          base::BindOnce(&BlinkNotificationServiceImplTest::
                             DidFindServiceWorkerRegistration,
                         base::Unretained(this), service_worker_registration,
                         run_loop.QuitClosure()));

      run_loop.Run();
    }

    // Wait for the worker to be activated.
    base::RunLoop().RunUntilIdle();

    if (!*service_worker_registration) {
      ADD_FAILURE() << "Could not find the new Service Worker registration.";
    }
  }

  void DidRegisterServiceWorker(int64_t* out_service_worker_registration_id,
                                base::OnceClosure quit_closure,
                                blink::ServiceWorkerStatusCode status,
                                const std::string& status_message,
                                int64_t service_worker_registration_id) {
    DCHECK(out_service_worker_registration_id);
    EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk, status)
        << blink::ServiceWorkerStatusToString(status);

    *out_service_worker_registration_id = service_worker_registration_id;

    std::move(quit_closure).Run();
  }

  void DidFindServiceWorkerRegistration(
      scoped_refptr<ServiceWorkerRegistration>* out_service_worker_registration,
      base::OnceClosure quit_closure,
      blink::ServiceWorkerStatusCode status,
      scoped_refptr<ServiceWorkerRegistration> service_worker_registration) {
    DCHECK(out_service_worker_registration);
    EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk, status)
        << blink::ServiceWorkerStatusToString(status);

    *out_service_worker_registration = service_worker_registration;

    std::move(quit_closure).Run();
  }

  void DidGetPermissionStatus(
      base::OnceClosure quit_closure,
      blink::mojom::PermissionStatus permission_status) {
    permission_callback_result_ = permission_status;
    std::move(quit_closure).Run();
  }

  blink::mojom::PermissionStatus GetPermissionCallbackResult() {
    return permission_callback_result_;
  }

  void DidDisplayPersistentNotification(
      base::OnceClosure quit_closure,
      blink::mojom::PersistentNotificationError error) {
    display_persistent_callback_result_ = error;
    std::move(quit_closure).Run();
  }

  void DidGetNotifications(
      base::OnceClosure quit_closure,
      const std::vector<std::string>& notification_ids,
      const std::vector<blink::PlatformNotificationData>& notification_datas) {
    get_notifications_callback_result_ = notification_ids;
    std::move(quit_closure).Run();
  }

  void DidGetNotificationDataFromContext(
      base::OnceClosure quit_closure,
      bool success,
      const std::vector<NotificationDatabaseData>& notification_datas) {
    get_notifications_data_ = notification_datas;
    std::move(quit_closure).Run();
  }

  void DidGetNotificationResourcesFromContext(
      base::OnceClosure quit_closure,
      bool success,
      const blink::NotificationResources& notification_resources) {
    if (success) {
      get_notification_resources_ = notification_resources;
    } else {
      get_notification_resources_ = std::nullopt;
    }
    std::move(quit_closure).Run();
  }

  void DidGetDisplayedNotifications(base::OnceClosure quit_closure,
                                    std::set<std::string> notification_ids,
                                    bool supports_synchronization) {
    get_displayed_callback_result_ = std::move(notification_ids);
    std::move(quit_closure).Run();
  }

  void DidReadNotificationData(base::OnceClosure quit_closure,
                               bool success,
                               const NotificationDatabaseData& data) {
    read_notification_data_callback_result_ = success;
    std::move(quit_closure).Run();
  }

  void DisplayNonPersistentNotification(
      const std::string& token,
      const blink::PlatformNotificationData& platform_notification_data,
      const blink::NotificationResources& notification_resources,
      mojo::PendingRemote<blink::mojom::NonPersistentNotificationListener>
          event_listener_remote) {
    notification_service_remote_->DisplayNonPersistentNotification(
        token, platform_notification_data, notification_resources,
        std::move(event_listener_remote));
    // TODO(crbug.com/40551046): Pass a callback to
    // DisplayNonPersistentNotification instead of waiting for all tasks to run
    // here; a callback parameter will be needed anyway to enable
    // non-persistent notification event acknowledgements - see bug.
    RunAllTasksUntilIdle();
  }

  void DisplayPersistentNotificationSync(
      int64_t service_worker_registration_id,
      const blink::PlatformNotificationData& platform_notification_data,
      const blink::NotificationResources& notification_resources) {
    base::RunLoop run_loop;
    notification_service_remote_.set_disconnect_handler(run_loop.QuitClosure());
    notification_service_remote_->DisplayPersistentNotification(
        service_worker_registration_id, platform_notification_data,
        notification_resources,
        base::BindOnce(
            &BlinkNotificationServiceImplTest::DidDisplayPersistentNotification,
            base::Unretained(this), run_loop.QuitClosure()));
    run_loop.Run();
  }

  std::vector<std::string> GetNotificationsSync(
      int64_t service_worker_registration_id,
      const std::string& filter_tag,
      bool include_triggered) {
    base::RunLoop run_loop;
    notification_service_->GetNotifications(
        service_worker_registration_id, filter_tag, include_triggered,
        base::BindOnce(&BlinkNotificationServiceImplTest::DidGetNotifications,
                       base::Unretained(this), run_loop.QuitClosure()));
    run_loop.Run();
    return get_notifications_callback_result_;
  }

  size_t CountDisplayedNotificationsSync(int64_t service_worker_registration_id,
                                         const std::string& filter_tag) {
    return GetNotificationsSync(service_worker_registration_id, filter_tag,
                                /* include_triggered= */ false)
        .size();
  }

  size_t CountScheduledNotificationsSync(int64_t service_worker_registration_id,
                                         const std::string& filter_tag) {
    return GetNotificationsSync(service_worker_registration_id, filter_tag,
                                /* include_triggered= */ true)
        .size();
  }

  std::vector<NotificationDatabaseData> GetNotificationDataFromContextSync(
      int64_t service_worker_registration_id,
      const std::string& filter_tag,
      bool include_triggered) {
    base::RunLoop run_loop;
    notification_context_->ReadAllNotificationDataForServiceWorkerRegistration(
        GURL(kTestOrigin), service_worker_registration_id,
        base::BindOnce(&BlinkNotificationServiceImplTest::
                           DidGetNotificationDataFromContext,
                       base::Unretained(this), run_loop.QuitClosure()));
    run_loop.Run();
    return get_notifications_data_;
  }

  std::optional<blink::NotificationResources>
  GetNotificationResourcesFromContextSync(const std::string& notification_id) {
    base::RunLoop run_loop;
    notification_context_->ReadNotificationResources(
        notification_id, GURL(kTestOrigin),
        base::BindOnce(&BlinkNotificationServiceImplTest::
                           DidGetNotificationResourcesFromContext,
                       base::Unretained(this), run_loop.QuitClosure()));
    run_loop.Run();
    return get_notification_resources_;
  }

  // Synchronous wrapper of
  // PlatformNotificationService::GetDisplayedNotifications
  std::set<std::string> GetDisplayedNotifications() {
    base::RunLoop run_loop;
    browser_context_.GetPlatformNotificationService()
        ->GetDisplayedNotifications(base::BindOnce(
            &BlinkNotificationServiceImplTest::DidGetDisplayedNotifications,
            base::Unretained(this), run_loop.QuitClosure()));
    run_loop.Run();
    return get_displayed_callback_result_;
  }

  // Synchronous wrapper of
  // PlatformNotificationContext::ReadNotificationData
  bool ReadNotificationData(const std::string& notification_id) {
    base::RunLoop run_loop;
    notification_context_->ReadNotificationDataAndRecordInteraction(
        notification_id, GURL(kTestOrigin),
        PlatformNotificationContext::Interaction::NONE,
        base::BindOnce(
            &BlinkNotificationServiceImplTest::DidReadNotificationData,
            base::Unretained(this), run_loop.QuitClosure()));
    run_loop.Run();
    return read_notification_data_callback_result_;
  }

  // Updates the permission status for the |kTestOrigin| to the given
  // |permission_status| through the PermissionManager.
  void SetPermissionStatus(blink::mojom::PermissionStatus permission_status) {
    MockPermissionManager* mock_permission_manager =
        static_cast<MockPermissionManager*>(
            browser_context_.GetPermissionControllerDelegate());

    ON_CALL(
        *mock_permission_manager,
        GetPermissionResultForCurrentDocument(
            PermissionTypeMatcher(blink::PermissionType::NOTIFICATIONS), _, _))
        .WillByDefault(Return(PermissionResult(permission_status)));
    ON_CALL(
        *mock_permission_manager,
        GetPermissionResultForWorker(
            PermissionTypeMatcher(blink::PermissionType::NOTIFICATIONS), _, _))
        .WillByDefault(Return(PermissionResult(permission_status)));
  }

  // Makes the default storage partition of `browser_context_` use the test
  // service worker and notification contexts. `NotificationEventDispatcherImpl`
  // reads both contexts from the storage partition.
  void UseTestContextsInStoragePartition() {
    auto* partition = static_cast<StoragePartitionImpl*>(
        browser_context_.GetDefaultStoragePartition());
    partition->service_worker_context_->Shutdown();
    partition->platform_notification_context_->Shutdown();
    RunAllTasksUntilIdle();

    partition->service_worker_context_ =
        embedded_worker_helper_->context_wrapper();
    partition->platform_notification_context_ = notification_context_;
  }

 protected:
  void OnMojoError(const std::string& error) { bad_messages_.push_back(error); }

  BrowserTaskEnvironment task_environment_;  // Must be first member.

  blink::StorageKey storage_key_;

  std::unique_ptr<EmbeddedWorkerTestHelper> embedded_worker_helper_;

  std::unique_ptr<BlinkNotificationServiceImpl> notification_service_;

  mojo::Remote<blink::mojom::NotificationService> notification_service_remote_;

  TestBrowserContext browser_context_;

  MockRenderProcessHost render_process_host_;

  scoped_refptr<PlatformNotificationContextImpl> notification_context_;

  MockNonPersistentNotificationListener non_persistent_notification_listener_;

  blink::mojom::PersistentNotificationError display_persistent_callback_result_;

  std::vector<std::string> bad_messages_;

 private:
  std::unique_ptr<content::WebContents> CreateTestWebContents() {
    auto site_instance = content::SiteInstance::Create(&browser_context_);
    return content::WebContentsTester::CreateTestWebContents(
        &browser_context_, std::move(site_instance));
  }

  blink::mojom::PermissionStatus permission_callback_result_ =
      blink::mojom::PermissionStatus::ASK;

  std::set<std::string> get_displayed_callback_result_;

  std::vector<std::string> get_notifications_callback_result_;

  std::vector<NotificationDatabaseData> get_notifications_data_;

  std::optional<blink::NotificationResources> get_notification_resources_;

  bool read_notification_data_callback_result_ = false;

  RenderViewHostTestEnabler rvh_enabler_;

 protected:
  std::unique_ptr<WebContents> contents_;
};

TEST_F(BlinkNotificationServiceImplTest, GetPermissionStatus) {
  SetPermissionStatus(blink::mojom::PermissionStatus::GRANTED);

  {
    base::RunLoop run_loop;
    notification_service_->GetPermissionStatus(base::BindOnce(
        &BlinkNotificationServiceImplTest::DidGetPermissionStatus,
        base::Unretained(this), run_loop.QuitClosure()));
    run_loop.Run();
  }

  EXPECT_EQ(blink::mojom::PermissionStatus::GRANTED,
            GetPermissionCallbackResult());

  SetPermissionStatus(blink::mojom::PermissionStatus::DENIED);

  {
    base::RunLoop run_loop;
    notification_service_->GetPermissionStatus(base::BindOnce(
        &BlinkNotificationServiceImplTest::DidGetPermissionStatus,
        base::Unretained(this), run_loop.QuitClosure()));
    run_loop.Run();
  }

  EXPECT_EQ(blink::mojom::PermissionStatus::DENIED,
            GetPermissionCallbackResult());

  SetPermissionStatus(blink::mojom::PermissionStatus::ASK);

  {
    base::RunLoop run_loop;
    notification_service_->GetPermissionStatus(base::BindOnce(
        &BlinkNotificationServiceImplTest::DidGetPermissionStatus,
        base::Unretained(this), run_loop.QuitClosure()));
    run_loop.Run();
  }

  EXPECT_EQ(blink::mojom::PermissionStatus::ASK, GetPermissionCallbackResult());
}

TEST_F(BlinkNotificationServiceImplTest, OpaqueOriginDeniedNotifications) {
  SetPermissionStatus(blink::mojom::PermissionStatus::GRANTED);

  // Create a service with an opaque origin storage key.
  blink::StorageKey opaque_storage_key =
      blink::StorageKey::CreateFirstParty(url::Origin());
  mojo::Remote<blink::mojom::NotificationService>
      opaque_notification_service_remote;

  notification_context_->CreateService(
      &render_process_host_, opaque_storage_key,
      /*document_url=*/GURL(),
      contents_.get()->GetPrimaryMainFrame()->GetWeakDocumentPtr(),
      RenderProcessHost::NotificationServiceCreatorType::kDocument,
      opaque_notification_service_remote.BindNewPipeAndPassReceiver());

  {
    base::RunLoop run_loop;
    opaque_notification_service_remote->GetPermissionStatus(base::BindOnce(
        &BlinkNotificationServiceImplTest::DidGetPermissionStatus,
        base::Unretained(this), run_loop.QuitClosure()));
    run_loop.Run();
  }

  EXPECT_EQ(blink::mojom::PermissionStatus::DENIED,
            GetPermissionCallbackResult());
}

TEST_F(BlinkNotificationServiceImplTest,
       DisplayNonPersistentNotificationWithPermission) {
  SetPermissionStatus(blink::mojom::PermissionStatus::GRANTED);

  DisplayNonPersistentNotification(
      "token", blink::PlatformNotificationData(),
      blink::NotificationResources(),
      non_persistent_notification_listener_.GetRemote());

  EXPECT_EQ(1u, GetDisplayedNotifications().size());
}

TEST_F(BlinkNotificationServiceImplTest,
       DisplayNonPersistentNotificationWithoutPermission) {
  SetPermissionStatus(blink::mojom::PermissionStatus::DENIED);

  DisplayNonPersistentNotification(
      "token", blink::PlatformNotificationData(),
      blink::NotificationResources(),
      non_persistent_notification_listener_.GetRemote());

  EXPECT_EQ(0u, GetDisplayedNotifications().size());
}

TEST_F(BlinkNotificationServiceImplTest,
       DisplayNonPersistentNotificationWithContentImageSwitchOn) {
  SetPermissionStatus(blink::mojom::PermissionStatus::GRANTED);

  blink::NotificationResources resources;
  resources.image = gfx::test::CreateBitmap(200, 100, SK_ColorMAGENTA);
  DisplayNonPersistentNotification(
      "token", blink::PlatformNotificationData(), resources,
      non_persistent_notification_listener_.GetRemote());

  EXPECT_EQ(1u, GetDisplayedNotifications().size());
}

TEST_F(BlinkNotificationServiceImplTest,
       DisplayPersistentNotificationWithContentImageSwitchOn) {
  SetPermissionStatus(blink::mojom::PermissionStatus::GRANTED);

  scoped_refptr<ServiceWorkerRegistration> registration;
  RegisterServiceWorker(&registration);

  blink::NotificationResources resources;
  resources.image = gfx::test::CreateBitmap(200, 100, SK_ColorMAGENTA);
  DisplayPersistentNotificationSync(
      registration->id(), blink::PlatformNotificationData(), resources);

  EXPECT_EQ(blink::mojom::PersistentNotificationError::NONE,
            display_persistent_callback_result_);

  // Wait for service to receive the Display call.
  RunAllTasksUntilIdle();

  EXPECT_EQ(1u, GetDisplayedNotifications().size());
}

TEST_F(BlinkNotificationServiceImplTest,
       DisplayPersistentNotificationWithPermission) {
  SetPermissionStatus(blink::mojom::PermissionStatus::GRANTED);

  scoped_refptr<ServiceWorkerRegistration> registration;
  RegisterServiceWorker(&registration);

  DisplayPersistentNotificationSync(registration->id(),
                                    blink::PlatformNotificationData(),
                                    blink::NotificationResources());

  EXPECT_EQ(blink::mojom::PersistentNotificationError::NONE,
            display_persistent_callback_result_);

  // Wait for service to receive the Display call.
  RunAllTasksUntilIdle();

  EXPECT_EQ(1u, GetDisplayedNotifications().size());
}

TEST_F(BlinkNotificationServiceImplTest, CloseDisplayedPersistentNotification) {
  SetPermissionStatus(blink::mojom::PermissionStatus::GRANTED);

  scoped_refptr<ServiceWorkerRegistration> registration;
  RegisterServiceWorker(&registration);

  DisplayPersistentNotificationSync(registration->id(),
                                    blink::PlatformNotificationData(),
                                    blink::NotificationResources());

  ASSERT_EQ(blink::mojom::PersistentNotificationError::NONE,
            display_persistent_callback_result_);

  // Wait for service to receive the Display call.
  RunAllTasksUntilIdle();

  std::set<std::string> notification_ids = GetDisplayedNotifications();
  ASSERT_EQ(1u, notification_ids.size());

  notification_service_->ClosePersistentNotification(*notification_ids.begin());

  // Wait for service to receive the Close call.
  RunAllTasksUntilIdle();

  EXPECT_EQ(0u, GetDisplayedNotifications().size());
}

TEST_F(BlinkNotificationServiceImplTest,
       ClosePersistentNotificationDeletesFromDatabase) {
  SetPermissionStatus(blink::mojom::PermissionStatus::GRANTED);

  scoped_refptr<ServiceWorkerRegistration> registration;
  RegisterServiceWorker(&registration);

  DisplayPersistentNotificationSync(registration->id(),
                                    blink::PlatformNotificationData(),
                                    blink::NotificationResources());

  ASSERT_EQ(blink::mojom::PersistentNotificationError::NONE,
            display_persistent_callback_result_);

  // Wait for service to receive the Display call.
  RunAllTasksUntilIdle();

  std::set<std::string> notification_ids = GetDisplayedNotifications();
  ASSERT_EQ(1u, notification_ids.size());

  std::string notification_id = *notification_ids.begin();

  // Check data was indeed written.
  ASSERT_EQ(true /* success */, ReadNotificationData(notification_id));

  notification_service_->ClosePersistentNotification(notification_id);

  // Wait for service to receive the Close call.
  RunAllTasksUntilIdle();

  // Data should now be deleted.
  EXPECT_EQ(false /* success */, ReadNotificationData(notification_id));
}

TEST_F(BlinkNotificationServiceImplTest,
       DisplayPersistentNotificationWithoutPermission) {
  SetPermissionStatus(blink::mojom::PermissionStatus::DENIED);

  scoped_refptr<ServiceWorkerRegistration> registration;
  RegisterServiceWorker(&registration);

  DisplayPersistentNotificationSync(registration->id(),
                                    blink::PlatformNotificationData(),
                                    blink::NotificationResources());

  EXPECT_EQ(blink::mojom::PersistentNotificationError::PERMISSION_DENIED,
            display_persistent_callback_result_);

  // Give Service a chance to receive any unexpected Display calls.
  RunAllTasksUntilIdle();

  EXPECT_EQ(0u, GetDisplayedNotifications().size());
}

TEST_F(BlinkNotificationServiceImplTest,
       DisplayMultiplePersistentNotifications) {
  SetPermissionStatus(blink::mojom::PermissionStatus::GRANTED);

  scoped_refptr<ServiceWorkerRegistration> registration;
  RegisterServiceWorker(&registration);

  DisplayPersistentNotificationSync(registration->id(),
                                    blink::PlatformNotificationData(),
                                    blink::NotificationResources());

  DisplayPersistentNotificationSync(registration->id(),
                                    blink::PlatformNotificationData(),
                                    blink::NotificationResources());

  // Wait for service to receive all the Display calls.
  RunAllTasksUntilIdle();

  EXPECT_EQ(2u, GetDisplayedNotifications().size());
}

TEST_F(BlinkNotificationServiceImplTest, GetNotifications) {
  SetPermissionStatus(blink::mojom::PermissionStatus::GRANTED);

  scoped_refptr<ServiceWorkerRegistration> registration;
  RegisterServiceWorker(&registration);

  EXPECT_EQ(0u, CountDisplayedNotificationsSync(registration->id(),
                                                /* filter_tag= */ ""));

  DisplayPersistentNotificationSync(registration->id(),
                                    blink::PlatformNotificationData(),
                                    blink::NotificationResources());

  // Wait for service to receive all the Display calls.
  RunAllTasksUntilIdle();

  EXPECT_EQ(1u, CountDisplayedNotificationsSync(registration->id(),
                                                /* filter_tag= */ ""));
}

TEST_F(BlinkNotificationServiceImplTest, GetNotificationsWithoutPermission) {
  SetPermissionStatus(blink::mojom::PermissionStatus::GRANTED);

  scoped_refptr<ServiceWorkerRegistration> registration;
  RegisterServiceWorker(&registration);

  DisplayPersistentNotificationSync(registration->id(),
                                    blink::PlatformNotificationData(),
                                    blink::NotificationResources());

  // Wait for service to receive all the Display calls.
  RunAllTasksUntilIdle();

  SetPermissionStatus(blink::mojom::PermissionStatus::DENIED);

  EXPECT_EQ(0u, CountDisplayedNotificationsSync(registration->id(),
                                                /* filter_tag= */ ""));
}

TEST_F(BlinkNotificationServiceImplTest, GetNotificationsWithFilter) {
  SetPermissionStatus(blink::mojom::PermissionStatus::GRANTED);

  scoped_refptr<ServiceWorkerRegistration> registration;
  RegisterServiceWorker(&registration);

  blink::PlatformNotificationData platform_notification_data;
  platform_notification_data.tag = "tagA";

  blink::PlatformNotificationData other_platform_notification_data;
  other_platform_notification_data.tag = "tagB";

  DisplayPersistentNotificationSync(registration->id(),
                                    platform_notification_data,
                                    blink::NotificationResources());

  DisplayPersistentNotificationSync(registration->id(),
                                    other_platform_notification_data,
                                    blink::NotificationResources());

  // Wait for service to receive all the Display calls.
  RunAllTasksUntilIdle();

  EXPECT_EQ(2u, CountDisplayedNotificationsSync(registration->id(), ""));
  EXPECT_EQ(1u, CountDisplayedNotificationsSync(registration->id(), "tagA"));
  EXPECT_EQ(1u, CountDisplayedNotificationsSync(registration->id(), "tagB"));
  EXPECT_EQ(0u, CountDisplayedNotificationsSync(registration->id(), "tagC"));
  EXPECT_EQ(0u, CountDisplayedNotificationsSync(registration->id(), "tag"));
}

TEST_F(BlinkNotificationServiceImplTest, GetTriggeredNotificationsWithFilter) {
  SetPermissionStatus(blink::mojom::PermissionStatus::GRANTED);

  scoped_refptr<ServiceWorkerRegistration> registration;
  RegisterServiceWorker(&registration);

  base::Time timestamp = base::Time::Now() + base::Seconds(10);
  blink::PlatformNotificationData platform_notification_data;
  platform_notification_data.tag = "tagA";
  platform_notification_data.show_trigger_timestamp = timestamp;

  blink::PlatformNotificationData other_platform_notification_data;
  other_platform_notification_data.tag = "tagB";
  other_platform_notification_data.show_trigger_timestamp = timestamp;

  blink::PlatformNotificationData displayed_notification_data;
  displayed_notification_data.tag = "tagC";

  DisplayPersistentNotificationSync(registration->id(),
                                    platform_notification_data,
                                    blink::NotificationResources());

  DisplayPersistentNotificationSync(registration->id(),
                                    other_platform_notification_data,
                                    blink::NotificationResources());

  // Wait for service to receive all the Display calls.
  RunAllTasksUntilIdle();

  EXPECT_EQ(0u, CountDisplayedNotificationsSync(registration->id(), ""));
  EXPECT_EQ(2u, CountScheduledNotificationsSync(registration->id(), ""));
  EXPECT_EQ(1u, CountScheduledNotificationsSync(registration->id(), "tagA"));
  EXPECT_EQ(1u, CountScheduledNotificationsSync(registration->id(), "tagB"));
  EXPECT_EQ(0u, CountScheduledNotificationsSync(registration->id(), "tagC"));
  EXPECT_EQ(0u, CountScheduledNotificationsSync(registration->id(), "tag"));
}

TEST_F(BlinkNotificationServiceImplTest, ResourcesStoredForTriggered) {
  SetPermissionStatus(blink::mojom::PermissionStatus::GRANTED);

  scoped_refptr<ServiceWorkerRegistration> registration;
  RegisterServiceWorker(&registration);

  base::Time timestamp = base::Time::Now() + base::Seconds(10);
  blink::PlatformNotificationData scheduled_notification_data;
  scheduled_notification_data.tag = "tagA";
  scheduled_notification_data.show_trigger_timestamp = timestamp;

  blink::NotificationResources resources;
  resources.notification_icon =
      gfx::test::CreateBitmap(/*size=*/10, SK_ColorMAGENTA);

  blink::PlatformNotificationData displayed_notification_data;
  displayed_notification_data.tag = "tagB";

  DisplayPersistentNotificationSync(registration->id(),
                                    scheduled_notification_data, resources);

  DisplayPersistentNotificationSync(registration->id(),
                                    displayed_notification_data, resources);

  // Wait for service to receive all the Display calls.
  RunAllTasksUntilIdle();

  auto notification_data =
      GetNotificationDataFromContextSync(registration->id(), "", true);

  EXPECT_EQ(2u, notification_data.size());

  auto notification_a = notification_data[0].notification_data.tag == "tagA"
                            ? notification_data[0]
                            : notification_data[1];
  auto notification_b = notification_data[0].notification_data.tag == "tagB"
                            ? notification_data[0]
                            : notification_data[1];
  auto stored_resources_a =
      GetNotificationResourcesFromContextSync(notification_a.notification_id);
  auto stored_resources_b =
      GetNotificationResourcesFromContextSync(notification_b.notification_id);

  EXPECT_TRUE(stored_resources_a.has_value());
  EXPECT_EQ(10, stored_resources_a.value().notification_icon.width());

  EXPECT_FALSE(stored_resources_b.has_value());
}

TEST_F(BlinkNotificationServiceImplTest, NotCallingDisplayForTriggered) {
  SetPermissionStatus(blink::mojom::PermissionStatus::GRANTED);

  scoped_refptr<ServiceWorkerRegistration> registration;
  RegisterServiceWorker(&registration);

  base::Time timestamp = base::Time::Now() + base::Seconds(10);
  blink::PlatformNotificationData scheduled_notification_data;
  scheduled_notification_data.show_trigger_timestamp = timestamp;
  blink::NotificationResources resources;

  DisplayPersistentNotificationSync(registration->id(),
                                    scheduled_notification_data, resources);

  // Wait for service to receive all the Display calls.
  RunAllTasksUntilIdle();

  EXPECT_EQ(0u, GetDisplayedNotifications().size());
}

TEST_F(BlinkNotificationServiceImplTest, RejectsTriggerTimestampOverAYear) {
  ASSERT_TRUE(bad_messages_.empty());

  SetPermissionStatus(blink::mojom::PermissionStatus::GRANTED);

  scoped_refptr<ServiceWorkerRegistration> registration;
  RegisterServiceWorker(&registration);

  base::Time timestamp = base::Time::Now() +
                         blink::kMaxNotificationShowTriggerDelay +
                         base::Days(1);

  blink::PlatformNotificationData scheduled_notification_data;
  scheduled_notification_data.show_trigger_timestamp = timestamp;
  blink::NotificationResources resources;

  DisplayPersistentNotificationSync(registration->id(),
                                    scheduled_notification_data, resources);

  EXPECT_EQ(1u, bad_messages_.size());
  EXPECT_EQ(kBadMessageInvalidNotificationTriggerTimestamp, bad_messages_[0]);
}

TEST_F(BlinkNotificationServiceImplTest,
       ClosePersistentNotificationRejectsEmptyId) {
  ASSERT_TRUE(bad_messages_.empty());

  SetPermissionStatus(blink::mojom::PermissionStatus::GRANTED);

  base::RunLoop run_loop;
  notification_service_remote_.set_disconnect_handler(run_loop.QuitClosure());
  notification_service_remote_->ClosePersistentNotification("");
  run_loop.Run();

  EXPECT_EQ(1u, bad_messages_.size());
  EXPECT_EQ(kBadMessageEmptyNotificationId, bad_messages_[0]);
}

TEST_F(BlinkNotificationServiceImplTest,
       DisplayPersistentNotificationRejectsOtherOriginRegistration) {
  SetPermissionStatus(blink::mojom::PermissionStatus::GRANTED);

  scoped_refptr<ServiceWorkerRegistration> registration;
  RegisterServiceWorker(&registration);

  scoped_refptr<ServiceWorkerRegistration> other_registration;
  RegisterServiceWorkerForKey(GURL(kOtherTestOrigin),
                              blink::StorageKey::CreateFirstParty(
                                  url::Origin::Create(GURL(kOtherTestOrigin))),
                              &other_registration);

  blink::PlatformNotificationData notification_data;
  notification_data.title = u"Initial title";
  notification_data.tag = "tag";
  DisplayPersistentNotificationSync(registration->id(), notification_data,
                                    blink::NotificationResources());
  ASSERT_EQ(blink::mojom::PersistentNotificationError::NONE,
            display_persistent_callback_result_);
  RunAllTasksUntilIdle();

  // Use the registration of another origin with the same tag.
  notification_data.title = u"Other title";
  DisplayPersistentNotificationSync(other_registration->id(), notification_data,
                                    blink::NotificationResources());
  EXPECT_EQ(blink::mojom::PersistentNotificationError::DATABASE_ERROR,
            display_persistent_callback_result_);
  RunAllTasksUntilIdle();
  EXPECT_TRUE(bad_messages_.empty());

  // The own notification is not replaced.
  std::vector<NotificationDatabaseData> notification_datas =
      GetNotificationDataFromContextSync(registration->id(), "",
                                         /*include_triggered=*/false);
  ASSERT_EQ(1u, notification_datas.size());
  EXPECT_EQ(u"Initial title", notification_datas[0].notification_data.title);
  EXPECT_EQ(registration->id(),
            notification_datas[0].service_worker_registration_id);
  EXPECT_TRUE(GetNotificationDataFromContextSync(other_registration->id(), "",
                                                 /*include_triggered=*/false)
                  .empty());
  EXPECT_EQ(1u, GetDisplayedNotifications().size());
}

TEST_F(BlinkNotificationServiceImplTest,
       DisplayPersistentNotificationRejectsPartitionedRegistration) {
  SetPermissionStatus(blink::mojom::PermissionStatus::GRANTED);

  // A registration of the same origin, but with a third-party storage key.
  scoped_refptr<ServiceWorkerRegistration> partitioned_registration;
  RegisterServiceWorkerForKey(GURL(kTestOrigin),
                              CreateThirdPartyTestStorageKey(),
                              &partitioned_registration);

  DisplayPersistentNotificationSync(partitioned_registration->id(),
                                    blink::PlatformNotificationData(),
                                    blink::NotificationResources());
  EXPECT_EQ(blink::mojom::PersistentNotificationError::DATABASE_ERROR,
            display_persistent_callback_result_);
  RunAllTasksUntilIdle();
  EXPECT_TRUE(bad_messages_.empty());

  EXPECT_TRUE(GetNotificationDataFromContextSync(partitioned_registration->id(),
                                                 "",
                                                 /*include_triggered=*/false)
                  .empty());
  EXPECT_EQ(0u, GetDisplayedNotifications().size());
}

// A third-party context can show a notification with a registration that has
// the same third-party storage key.
TEST_F(BlinkNotificationServiceImplTest,
       DisplayPersistentNotificationFromThirdPartyContext) {
  SetPermissionStatus(blink::mojom::PermissionStatus::GRANTED);

  const blink::StorageKey third_party_storage_key =
      CreateThirdPartyTestStorageKey();
  mojo::Remote<blink::mojom::NotificationService>
      third_party_notification_service_remote;
  notification_context_->CreateService(
      &render_process_host_, third_party_storage_key,
      /*document_url=*/GURL(), WeakDocumentPtr(),
      RenderProcessHost::NotificationServiceCreatorType::kServiceWorker,
      third_party_notification_service_remote.BindNewPipeAndPassReceiver());

  scoped_refptr<ServiceWorkerRegistration> partitioned_registration;
  RegisterServiceWorkerForKey(GURL(kTestOrigin), third_party_storage_key,
                              &partitioned_registration);

  base::test::TestFuture<blink::mojom::PersistentNotificationError>
      display_future;
  third_party_notification_service_remote->DisplayPersistentNotification(
      partitioned_registration->id(), blink::PlatformNotificationData(),
      blink::NotificationResources(), display_future.GetCallback());
  EXPECT_EQ(blink::mojom::PersistentNotificationError::NONE,
            display_future.Get());
  RunAllTasksUntilIdle();
  EXPECT_TRUE(bad_messages_.empty());

  EXPECT_EQ(
      1u, GetNotificationDataFromContextSync(partitioned_registration->id(), "",
                                             /*include_triggered=*/false)
              .size());
  EXPECT_EQ(1u, GetDisplayedNotifications().size());
}

TEST_F(BlinkNotificationServiceImplTest,
       DisplayPersistentNotificationRejectsUnknownRegistration) {
  SetPermissionStatus(blink::mojom::PermissionStatus::GRANTED);

  scoped_refptr<ServiceWorkerRegistration> registration;
  RegisterServiceWorker(&registration);

  blink::PlatformNotificationData notification_data;
  notification_data.title = u"Initial title";
  notification_data.tag = "tag";
  DisplayPersistentNotificationSync(registration->id(), notification_data,
                                    blink::NotificationResources());
  ASSERT_EQ(blink::mojom::PersistentNotificationError::NONE,
            display_persistent_callback_result_);
  RunAllTasksUntilIdle();

  // Use a registration ID that does not exist with the same tag.
  constexpr int64_t kUnknownRegistrationId = 9999;
  notification_data.title = u"Other title";
  DisplayPersistentNotificationSync(kUnknownRegistrationId, notification_data,
                                    blink::NotificationResources());
  EXPECT_EQ(blink::mojom::PersistentNotificationError::DATABASE_ERROR,
            display_persistent_callback_result_);
  RunAllTasksUntilIdle();
  EXPECT_TRUE(bad_messages_.empty());

  // The own notification is not deleted by the tag replacement.
  std::vector<NotificationDatabaseData> notification_datas =
      GetNotificationDataFromContextSync(registration->id(), "",
                                         /*include_triggered=*/false);
  ASSERT_EQ(1u, notification_datas.size());
  EXPECT_EQ(u"Initial title", notification_datas[0].notification_data.title);
  EXPECT_EQ(1u, GetDisplayedNotifications().size());
}

// `NotificationEventDispatcherImpl` must not dispatch events to a registration
// of another origin, even if a database row stores the ID of that registration
// (for example a row written before `BlinkNotificationServiceImpl` checked the
// registration). This test is in this file because this fixture already has
// the service worker and notification contexts that the dispatcher needs.
TEST_F(BlinkNotificationServiceImplTest,
       DispatchEventsSkipRegistrationOfOtherOrigin) {
  SetPermissionStatus(blink::mojom::PermissionStatus::GRANTED);
  UseTestContextsInStoragePartition();

  auto* own_worker =
      embedded_worker_helper_
          ->AddNewPendingServiceWorker<NotificationEventCountingServiceWorker>(
              embedded_worker_helper_.get());
  scoped_refptr<ServiceWorkerRegistration> registration;
  RegisterServiceWorker(&registration);

  auto* other_worker =
      embedded_worker_helper_
          ->AddNewPendingServiceWorker<NotificationEventCountingServiceWorker>(
              embedded_worker_helper_.get());
  scoped_refptr<ServiceWorkerRegistration> other_registration;
  RegisterServiceWorkerForKey(GURL(kOtherTestOrigin),
                              blink::StorageKey::CreateFirstParty(
                                  url::Origin::Create(GURL(kOtherTestOrigin))),
                              &other_registration);

  blink::PlatformNotificationData notification_data;
  notification_data.tag = "tag";
  DisplayPersistentNotificationSync(registration->id(), notification_data,
                                    blink::NotificationResources());
  ASSERT_EQ(blink::mojom::PersistentNotificationError::NONE,
            display_persistent_callback_result_);
  RunAllTasksUntilIdle();

  std::set<std::string> notification_ids = GetDisplayedNotifications();
  ASSERT_EQ(1u, notification_ids.size());
  const std::string notification_id = *notification_ids.begin();

  // A click on the own notification reaches the own service worker.
  {
    base::test::TestFuture<PersistentNotificationStatus> click_future;
    NotificationEventDispatcherImpl::GetInstance()
        ->DispatchNotificationClickEvent(
            &browser_context_, notification_id, GURL(kTestOrigin),
            /*action_index=*/std::nullopt, /*reply=*/std::nullopt,
            click_future.GetCallback());
    EXPECT_EQ(PersistentNotificationStatus::kSuccess, click_future.Get());
    EXPECT_EQ(1, own_worker->click_count());
  }

  // Write a row with the same origin and tag that stores the registration of
  // the other origin. The display fails, but the row replaces the old one and
  // the displayed notification keeps the same ID. This uses on purpose that
  // `WriteNotificationData()` does not roll back the row when the display
  // fails. If a rollback is added, this test must write the row in another
  // way.
  constexpr int64_t kPersistentNotificationId = 2;
  NotificationDatabaseData database_data;
  database_data.origin = GURL(kTestOrigin);
  database_data.service_worker_registration_id = other_registration->id();
  database_data.notification_data = notification_data;
  base::test::TestFuture<bool, std::string> write_future;
  notification_context_->WriteNotificationData(
      kPersistentNotificationId, other_registration->id(), GURL(kTestOrigin),
      database_data, write_future.GetCallback<bool, const std::string&>());
  EXPECT_FALSE(write_future.Get<0>());
  RunAllTasksUntilIdle();
  ASSERT_EQ(1u, GetNotificationDataFromContextSync(other_registration->id(), "",
                                                   /*include_triggered=*/false)
                    .size());
  ASSERT_EQ(1u, GetDisplayedNotifications().count(notification_id));

  base::test::TestFuture<PersistentNotificationStatus> click_future;
  NotificationEventDispatcherImpl::GetInstance()
      ->DispatchNotificationClickEvent(
          &browser_context_, notification_id, GURL(kTestOrigin),
          /*action_index=*/std::nullopt, /*reply=*/std::nullopt,
          click_future.GetCallback());
  EXPECT_EQ(PersistentNotificationStatus::kServiceWorkerMissing,
            click_future.Get());

  base::test::TestFuture<PersistentNotificationStatus> close_future;
  NotificationEventDispatcherImpl::GetInstance()
      ->DispatchNotificationCloseEvent(
          &browser_context_, notification_id, GURL(kTestOrigin),
          /*by_user=*/true, close_future.GetCallback());
  EXPECT_EQ(PersistentNotificationStatus::kServiceWorkerMissing,
            close_future.Get());

  RunAllTasksUntilIdle();
  EXPECT_EQ(1, own_worker->click_count());
  EXPECT_EQ(0, own_worker->close_count());
  EXPECT_EQ(0, other_worker->click_count());
  EXPECT_EQ(0, other_worker->close_count());
}

TEST_F(BlinkNotificationServiceImplTest,
       DisplayPersistentNotificationAllowsActions) {
  SetPermissionStatus(blink::mojom::PermissionStatus::GRANTED);

  scoped_refptr<ServiceWorkerRegistration> registration;
  RegisterServiceWorker(&registration);

  blink::NotificationResources notification_resources;
  notification_resources.action_icons.emplace_back();

  DisplayPersistentNotificationSync(registration->id(),
                                    CreateNotificationDataWithTextAction(),
                                    notification_resources);
  EXPECT_EQ(blink::mojom::PersistentNotificationError::NONE,
            display_persistent_callback_result_);
  RunAllTasksUntilIdle();
  EXPECT_TRUE(bad_messages_.empty());
  EXPECT_EQ(1u, GetDisplayedNotifications().size());
}

TEST_F(BlinkNotificationServiceImplTest,
       DisplayNonPersistentNotificationRejectsActions) {
  ASSERT_TRUE(bad_messages_.empty());
  SetPermissionStatus(blink::mojom::PermissionStatus::GRANTED);

  blink::NotificationResources notification_resources;
  notification_resources.action_icons.emplace_back();

  // Use a context-owned service, so that `OnConnectionError()` deletes it.
  mojo::Remote<blink::mojom::NotificationService> service_remote;
  notification_context_->CreateService(
      &render_process_host_, storage_key_,
      /*document_url=*/GURL(),
      contents_->GetPrimaryMainFrame()->GetWeakDocumentPtr(),
      RenderProcessHost::NotificationServiceCreatorType::kDocument,
      service_remote.BindNewPipeAndPassReceiver());

  base::RunLoop run_loop;
  service_remote.set_disconnect_handler(run_loop.QuitClosure());
  service_remote->DisplayNonPersistentNotification(
      "token", CreateNotificationDataWithTextAction(), notification_resources,
      non_persistent_notification_listener_.GetRemote());
  run_loop.Run();

  ASSERT_EQ(1u, bad_messages_.size());
  EXPECT_EQ(kBadMessageNonPersistentNotificationWithActions, bad_messages_[0]);
  EXPECT_TRUE(GetDisplayedNotifications().empty());
}

}  // namespace content
