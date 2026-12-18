// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/test/app/sync_test_util.h"

#import <memory>
#import <set>
#import <string>
#import <utility>

#import "base/base64.h"
#import "base/check.h"
#import "base/files/file_path.h"
#import "base/functional/bind.h"
#import "base/memory/ptr_util.h"
#import "base/no_destructor.h"
#import "base/path_service.h"
#import "base/scoped_observation.h"
#import "base/strings/string_number_conversions.h"
#import "base/strings/sys_string_conversions.h"
#import "base/strings/utf_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "base/threading/thread_restrictions.h"
#import "base/time/time.h"
#import "base/uuid.h"
#import "components/autofill/core/browser/data_manager/addresses/address_data_manager.h"
#import "components/autofill/core/browser/data_manager/personal_data_manager.h"
#import "components/data_sharing/public/group_data.h"
#import "components/gcm_driver/fake_gcm_server.h"
#import "components/history/core/browser/history_service.h"
#import "components/metrics/demographics/demographic_metrics_test_utils.h"
#import "components/saved_tab_groups/internal/saved_tab_group_sync_bridge.h"
#import "components/saved_tab_groups/internal/shared_tab_group_data_sync_bridge.h"
#import "components/saved_tab_groups/public/saved_tab_group.h"
#import "components/saved_tab_groups/public/saved_tab_group_tab.h"
#import "components/send_tab_to_self/page_context.h"
#import "components/send_tab_to_self/proto_conversions.h"
#import "components/send_tab_to_self/test_send_tab_to_self_entity_builder.h"
#import "components/shared_highlighting/core/common/text_fragment.h"
#import "components/sync/base/data_type.h"
#import "components/sync/base/pref_names.h"
#import "components/sync/base/time.h"
#import "components/sync/engine/loopback_server/loopback_server_entity.h"
#import "components/sync/nigori/cryptographer_impl.h"
#import "components/sync/protocol/device_info_specifics.pb.h"
#import "components/sync/protocol/send_tab_to_self_specifics.pb.h"
#import "components/sync/protocol/session_specifics.pb.h"
#import "components/sync/protocol/sync_entity.pb.h"
#import "components/sync/protocol/sync_enums.pb.h"
#import "components/sync/service/sync_service.h"
#import "components/sync/service/sync_service_impl.h"
#import "components/sync/test/entity_builder_factory.h"
#import "components/sync/test/fake_gcm_server_sync_invalidation_sender.h"
#import "components/sync/test/fake_server.h"
#import "components/sync/test/fake_server_network_resources.h"
#import "components/sync/test/fake_server_nigori_helper.h"
#import "components/sync/test/fake_server_verifier.h"
#import "components/sync/test/nigori_test_utils.h"
#import "components/sync/test/sessions_hierarchy.h"
#import "components/sync_device_info/device_info.h"
#import "components/sync_device_info/device_info_sync_service.h"
#import "components/sync_device_info/device_info_util.h"
#import "components/sync_device_info/local_device_info_provider.h"
#import "components/sync_sessions/session_store.h"
#import "components/sync_sessions/session_sync_test_helper.h"
#import "ios/chrome/browser/autofill/model/personal_data_manager_factory.h"
#import "ios/chrome/browser/history/model/history_service_factory.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/paths/paths.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/profile_manager_ios.h"
#import "ios/chrome/browser/shared/model/profile/profile_manager_observer_ios.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/sync/model/device_info_sync_service_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/synced_sessions/model/distant_session.h"
#import "ios/chrome/browser/synced_sessions/model/distant_tab.h"
#import "ios/chrome/test/app/chrome_test_util.h"
#import "net/test/embedded_test_server/embedded_test_server.h"
#import "testing/gtest/include/gtest/gtest.h"

namespace {

// Overrides the network callback of `profile`'s SyncServiceImpl with
// `create_http_post_provider_factory_cb`.
void OverrideSyncNetwork(ProfileIOS* profile,
                         const syncer::CreateHttpPostProviderFactory&
                             create_http_post_provider_factory_cb) {
  CHECK(profile);
  if (syncer::SyncServiceImpl* service =
          SyncServiceFactory::GetForProfileAsSyncServiceImplForTesting(
              profile)) {
    service->OverrideNetworkForTest(create_http_post_provider_factory_cb);
  }
}

// Owns the process-wide `EmbeddedTestServer` and `gcm::FakeGCMServer`.
// Lives for the entire app process (`base::NoDestructor`) because
// `GCMDriverDesktop` / `GServicesSettings` caches the `--gcm-mcs-endpoint`
// switch read when `ProfileIOS` loads and stays connected to the same ports
// across per-test `TearDownFakeSyncServer()` / `SetUpFakeSyncServer()` cycles.
class FakeGCMServerContext {
 public:
  static FakeGCMServerContext& GetInstance() {
    static base::NoDestructor<FakeGCMServerContext> instance;
    return *instance;
  }

  FakeGCMServerContext(const FakeGCMServerContext&) = delete;
  FakeGCMServerContext& operator=(const FakeGCMServerContext&) = delete;

  // Binds listening sockets and appends `--gcm-*` switches to `command_line`
  // before browser threads are created. Must not create threads or post tasks.
  void InitializeAndAppendSwitches(base::CommandLine* command_line) {
    CHECK(command_line);
    CHECK(!initialized_);
    initialized_ = true;
    CHECK(embedded_test_server_.InitializeAndListen());
    CHECK(fake_gcm_server_.InitializeAndListen());
    fake_gcm_server_.RegisterRequestHandler(embedded_test_server_);
    fake_gcm_server_.AppendCommandLineSwitches(command_line,
                                               embedded_test_server_);
  }

  // Starts the background server IO threads once thread creation is allowed.
  void Start() {
    CHECK(initialized_);
    CHECK(!started_);
    started_ = true;
    base::FilePath user_data_dir;
    CHECK(base::PathService::Get(ios::DIR_USER_DATA, &user_data_dir));
    base::ScopedAllowBaseSyncPrimitivesForTesting allow_sync_primitives;
    fake_gcm_server_.Start(user_data_dir.AppendASCII("FakeGCMServer"));
    embedded_test_server_.StartAcceptingConnections();
  }

  gcm::FakeGCMServer& server() {
    CHECK(started_);
    return fake_gcm_server_;
  }

 private:
  friend class base::NoDestructor<FakeGCMServerContext>;

  FakeGCMServerContext() = default;
  ~FakeGCMServerContext() = default;

  bool initialized_ = false;
  bool started_ = false;
  net::test_server::EmbeddedTestServer embedded_test_server_;
  gcm::FakeGCMServer fake_gcm_server_;
};

// Encapsulates the fake sync server and its test invalidation infrastructure.
class FakeSyncServerContext : public ProfileManagerObserverIOS {
 public:
  explicit FakeSyncServerContext(const base::FilePath& base_path)
      : server_(std::make_unique<fake_server::FakeServer>(base_path)),
        invalidation_sender_(&FakeGCMServerContext::GetInstance().server()) {
    invalidation_sender_.Start(server_.get(), /*storage_dir=*/base::FilePath(),
                               /*reflection_blocking_enabled=*/false);
    // Ensure the active scene's initial profile has finished loading before
    // attaching the observer and overriding sync network.
    CHECK(chrome_test_util::GetOriginalProfile());
    profile_manager_observation_.Observe(
        GetApplicationContext()->GetProfileManager());
  }

  ~FakeSyncServerContext() override {
    ProfileManagerIOS* manager = profile_manager_observation_.GetSource();
    if (!manager) {
      return;
    }
    profile_manager_observation_.Reset();
    for (ProfileIOS* profile : manager->GetLoadedProfiles()) {
      OverrideSyncNetwork(profile, syncer::CreateHttpPostProviderFactory());
    }
  }

  FakeSyncServerContext(const FakeSyncServerContext&) = delete;
  FakeSyncServerContext& operator=(const FakeSyncServerContext&) = delete;

  fake_server::FakeServer* server() const { return server_.get(); }

  // ProfileManagerObserverIOS implementation.
  void OnProfileManagerWillBeDestroyed(ProfileManagerIOS* manager) override {}

  void OnProfileManagerDestroyed(ProfileManagerIOS* manager) override {
    profile_manager_observation_.Reset();
  }

  void OnProfileCreated(ProfileManagerIOS* manager,
                        ProfileIOS* profile) override {}

  void OnProfileLoaded(ProfileManagerIOS* manager,
                       ProfileIOS* profile) override {
    OverrideSyncNetwork(profile,
                        fake_server::CreateFakeServerHttpPostProviderFactory(
                            server_->AsWeakPtr()));
  }

  void OnProfileUnloaded(ProfileManagerIOS* manager,
                         ProfileIOS* profile) override {}

  void OnProfileMarkedForPermanentDeletion(ProfileManagerIOS* manager,
                                           ProfileIOS* profile) override {}

 private:
  std::unique_ptr<fake_server::FakeServer> server_;
  fake_server::FakeGCMServerSyncInvalidationSender invalidation_sender_;
  base::ScopedObservation<ProfileManagerIOS, ProfileManagerObserverIOS>
      profile_manager_observation_{this};
};

std::unique_ptr<FakeSyncServerContext> gSyncServerContext;

// Returns the active fake sync server, or nullptr if none is set up.
fake_server::FakeServer* GetFakeServer() {
  return gSyncServerContext ? gSyncServerContext->server() : nullptr;
}

}  // namespace

namespace chrome_test_util {

fake_server::FakeServer* GetFakeSyncServer() {
  return GetFakeServer();
}

void InjectFakeSyncServerEntity(
    std::unique_ptr<syncer::LoopbackServerEntity> entity) {
  CHECK(GetFakeServer());
  GetFakeServer()->InjectEntity(std::move(entity));
}

}  // namespace chrome_test_util

namespace {

NSString* const kSyncTestErrorDomain = @"SyncTestDomain";

// Returns a bookmark server entity based on `title` and `url`.
std::unique_ptr<syncer::LoopbackServerEntity> CreateBookmarkServerEntity(
    const std::string& title,
    const GURL& url) {
  fake_server::EntityBuilderFactory entity_builder_factory;
  fake_server::BookmarkEntityBuilder bookmark_builder =
      entity_builder_factory.NewBookmarkEntityBuilder(title);
  return bookmark_builder.BuildBookmark(url);
}

// Returns CollaborationGroupSpecifics for the given `group_id`
sync_pb::CollaborationGroupSpecifics MakeCollaborationGroupSpecifics(
    const data_sharing::GroupId& group_id,
    base::Time changed_at = base::Time::Now()) {
  sync_pb::CollaborationGroupSpecifics result;
  result.set_collaboration_id(group_id.value());
  result.set_changed_at_timestamp_millis_since_unix_epoch(
      changed_at.InMillisecondsSinceUnixEpoch());
  return result;
}

// Adds a sync passphrase and returns its key_params.
syncer::KeyParamsForTesting AddSyncPassphraseInternal(
    const std::string& sync_passphrase) {
  syncer::KeyParamsForTesting key_params =
      syncer::Pbkdf2PassphraseKeyParamsForTesting(sync_passphrase);
  fake_server::SetNigoriInFakeServer(
      syncer::BuildCustomPassphraseNigoriSpecifics(key_params),
      GetFakeServer());
  return key_params;
}

// Adds SavedTabGroup `specifics` to the fake server.
void AddSavedTabGroupDataToFakeServer(
    const sync_pb::SavedTabGroupSpecifics& specifics) {
  sync_pb::EntitySpecifics group_entity_specifics;
  sync_pb::SavedTabGroupSpecifics* group_specifics =
      group_entity_specifics.mutable_saved_tab_group();
  group_specifics->CopyFrom(specifics);

  std::string client_tag = group_specifics->guid();
  int64_t creation_time = group_specifics->creation_time_windows_epoch_micros();
  int64_t update_time = group_specifics->update_time_windows_epoch_micros();

  GetFakeServer()->InjectEntity(
      syncer::PersistentUniqueClientEntity::CreateFromSpecificsForTesting(
          "non_unique_name", client_tag, group_entity_specifics,
          /*creation_time=*/creation_time,
          /*last_modified_time=*/update_time));
}

// Adds SharedTabGroupData `specifics` to the fake server.
void AddSharedTabGroupDataToFakeServer(
    const sync_pb::SharedTabGroupDataSpecifics& specifics,
    int64_t creation_time,
    const syncer::CollaborationId& collaboration_id) {
  sync_pb::EntitySpecifics group_entity_specifics;
  sync_pb::SharedTabGroupDataSpecifics* group_specifics =
      group_entity_specifics.mutable_shared_tab_group_data();
  group_specifics->CopyFrom(specifics);

  // `client_tag` should be the same value as
  // `SharedTabGroupDataSyncBridge::GetClientTag()`.
  std::string client_tag = specifics.guid() + "|" + collaboration_id.value();
  int64_t update_time = group_specifics->update_time_windows_epoch_micros();

  sync_pb::SyncEntity::CollaborationMetadata metadata;
  metadata.set_collaboration_id(collaboration_id.value());

  std::string gaia_id = [FakeSystemIdentity fakeIdentity3].gaiaId.ToString();
  metadata.mutable_creation_attribution()->set_obfuscated_gaia_id(gaia_id);
  metadata.mutable_last_update_attribution()->set_obfuscated_gaia_id(gaia_id);

  GetFakeServer()->InjectEntity(
      syncer::PersistentUniqueClientEntity::CreateFromSharedSpecificsForTesting(
          "non_unique_name", client_tag, group_entity_specifics,
          /*creation_time=*/creation_time,
          /*last_modified_time=*/update_time, metadata));
}

// Retrieves the local device cache GUID from the active profile. Returns an
// empty string if not available.
std::string GetLocalDeviceCacheGuid() {
  ProfileIOS* profile = chrome_test_util::GetOriginalProfile();
  syncer::DeviceInfoSyncService* device_info_service =
      DeviceInfoSyncServiceFactory::GetForProfile(profile);
  if (!device_info_service) {
    return "";
  }
  const syncer::LocalDeviceInfoProvider* provider =
      device_info_service->GetLocalDeviceInfoProvider();
  if (!provider) {
    return "";
  }
  const syncer::DeviceInfo* info = provider->GetLocalDeviceInfo();
  if (!info) {
    return "";
  }
  return info->guid();
}

}  // namespace

namespace chrome_test_util {

void InitializeFakeGCMServer(base::CommandLine* command_line) {
  FakeGCMServerContext::GetInstance().InitializeAndAppendSwitches(command_line);
}

void StartFakeGCMServer() {
  FakeGCMServerContext::GetInstance().Start();
}

bool IsFakeSyncServerSetUp() {
  return GetFakeServer() != nullptr;
}

void SetUpFakeSyncServer() {
  DCHECK(!gSyncServerContext);
  base::FilePath user_data_dir;
  base::PathService::Get(ios::DIR_USER_DATA, &user_data_dir);
  gSyncServerContext = std::make_unique<FakeSyncServerContext>(
      user_data_dir.AppendASCII("FakeServer"));
}

void TearDownFakeSyncServer() {
  DCHECK(gSyncServerContext);
  gSyncServerContext.reset();
}

// TODO(crbug.com/556562996): Consider checking if the fake server is available
// similar to FlushFakeSyncServerToDisk.
void ClearFakeSyncServerData() {
  // Allow the caller to preventively clear server data.
  if (fake_server::FakeServer* server = GetFakeServer()) {
    server->ClearServerData();
  }
}

void FlushFakeSyncServerToDisk() {
  DCHECK(GetFakeServer());
  GetFakeServer()->FlushToDisk();
}

int GetNumberOfSyncEntities(syncer::DataType type) {
  base::DictValue entities = GetFakeServer()->GetEntitiesAsDictForTesting();

  base::ListValue* entity_list = entities.FindList(DataTypeToDebugString(type));
  DCHECK(entity_list);
  return static_cast<int>(entity_list->size());
}

BOOL VerifyNumberOfSyncEntitiesWithName(syncer::DataType type,
                                        std::string name,
                                        size_t count,
                                        NSError** error) {
  DCHECK(GetFakeServer());
  fake_server::FakeServerVerifier verifier(GetFakeServer());
  testing::AssertionResult result =
      verifier.VerifyEntityCountByTypeAndName(count, type, name);
  if (result != testing::AssertionSuccess() && error != nil) {
    NSDictionary* errorInfo = @{
      NSLocalizedDescriptionKey : base::SysUTF8ToNSString(result.message())
    };
    *error = [NSError errorWithDomain:kSyncTestErrorDomain
                                 code:0
                             userInfo:errorInfo];
    return NO;
  }
  return result == testing::AssertionSuccess();
}

void AddBookmarkToFakeSyncServer(std::string url, std::string title) {
  fake_server::EntityBuilderFactory entity_builder_factory;
  fake_server::BookmarkEntityBuilder bookmark_builder =
      entity_builder_factory.NewBookmarkEntityBuilder(title);
  GetFakeServer()->InjectEntity(bookmark_builder.BuildBookmark(GURL(url)));
}

void AddLegacyBookmarkToFakeSyncServer(std::string url,
                                       std::string title,
                                       std::string originator_client_item_id) {
  DCHECK(
      !base::Uuid::ParseCaseInsensitive(originator_client_item_id).is_valid());
  fake_server::EntityBuilderFactory entity_builder_factory;
  fake_server::BookmarkEntityBuilder bookmark_builder =
      entity_builder_factory.NewBookmarkEntityBuilder(title)
          .SetOriginatorClientItemId(std::move(originator_client_item_id));
  GetFakeServer()->InjectEntity(
      bookmark_builder
          .SetGeneration(fake_server::BookmarkEntityBuilder::
                             BookmarkGeneration::kWithoutTitleInSpecifics)
          .BuildBookmark(GURL(url)));
}

void AddSessionToFakeSyncServer(
    const synced_sessions::DistantSession& session) {
  std::vector<sync_pb::SessionSpecifics> specifics_list;
  SessionID window_id = SessionID::NewUnique();
  // Tab specifics.
  std::vector<SessionID> tab_list;
  sync_sessions::SessionSyncTestHelper helper;
  for (const std::unique_ptr<synced_sessions::DistantTab>& distant_tab :
       session.tabs) {
    sync_pb::SessionSpecifics tab = helper.BuildTabSpecifics(
        session.tag, base::UTF16ToUTF8(distant_tab->title),
        distant_tab->virtual_url.spec(), window_id, distant_tab->tab_id);
    tab.mutable_tab()->set_last_active_time_unix_epoch_millis(
        (distant_tab->last_active_time - base::Time::UnixEpoch())
            .InMilliseconds());
    specifics_list.push_back(tab);
    tab_list.push_back(distant_tab->tab_id);
  }
  // Header specifics.
  sync_pb::SessionSpecifics header =
      sync_sessions::SessionSyncTestHelper::BuildHeaderSpecificsWithoutWindows(
          session.tag, session.name, session.form_factor);
  sync_sessions::SessionSyncTestHelper::AddWindowSpecifics(window_id, tab_list,
                                                           &header);
  specifics_list.push_back(header);
  // Add entities to fake server.
  for (const sync_pb::SessionSpecifics& specifics : specifics_list) {
    sync_pb::EntitySpecifics entity;
    *entity.mutable_session() = specifics;
    GetFakeServer()->InjectEntity(
        syncer::PersistentUniqueClientEntity::CreateFromSpecificsForTesting(
            /*non_unique_name=*/"",
            sync_sessions::SessionStore::GetClientTag(entity.session()), entity,
            /*creation_time=*/syncer::TimeToProtoTime(session.modified_time),
            /*last_modified_time=*/
            syncer::TimeToProtoTime(session.modified_time)));
  }
}

bool IsSyncEngineInitialized() {
  ProfileIOS* profile = chrome_test_util::GetOriginalProfile();
  DCHECK(profile);
  syncer::SyncService* syncService = SyncServiceFactory::GetForProfile(profile);
  return syncService->IsEngineInitialized();
}

std::string GetSyncCacheGuid() {
  DCHECK(IsSyncEngineInitialized());
  ProfileIOS* profile = chrome_test_util::GetOriginalProfile();
  syncer::DeviceInfoSyncService* service =
      DeviceInfoSyncServiceFactory::GetForProfile(profile);
  const syncer::LocalDeviceInfoProvider* info_provider =
      service->GetLocalDeviceInfoProvider();
  return info_provider->GetLocalDeviceInfo()->guid();
}

bool VerifySyncInvalidationFieldsPopulated() {
  DCHECK(IsFakeSyncServerSetUp());
  const std::string cache_guid = GetSyncCacheGuid();
  std::vector<sync_pb::SyncEntity> entities =
      GetFakeServer()->GetSyncEntitiesByDataType(syncer::DEVICE_INFO);
  for (const sync_pb::SyncEntity& entity : entities) {
    if (entity.specifics().device_info().cache_guid() == cache_guid) {
      const sync_pb::InvalidationSpecificFields& invalidation_fields =
          entity.specifics().device_info().invalidation_fields();
      // TODO(crbug.com/40754340): check if `instance_id_token` is present once
      // fixed.
      return !invalidation_fields.interested_data_type_ids().empty();
    }
  }
  // The local DeviceInfo hasn't been committed yet.
  return false;
}

void AddUserDemographicsToSyncServer(
    int birth_year,
    metrics::UserDemographicsProto::Gender gender) {
  metrics::test::AddUserBirthYearAndGenderToSyncServer(
      GetFakeServer()->AsWeakPtr(), birth_year, gender);
}

void AddAutofillProfileToFakeSyncServer(std::string guid,
                                        std::string full_name) {
  DCHECK(IsFakeSyncServerSetUp());

  sync_pb::EntitySpecifics entity_specifics;
  sync_pb::AutofillProfileSpecifics* autofill_profile =
      entity_specifics.mutable_autofill_profile();
  autofill_profile->add_name_full(full_name);
  autofill_profile->set_guid(guid);

  std::unique_ptr<syncer::LoopbackServerEntity> entity =
      syncer::PersistentUniqueClientEntity::CreateFromSpecificsForTesting(
          /*non_unique_name=*/guid, /*client_tag=*/guid, entity_specifics,
          12345, 12345);
  GetFakeServer()->InjectEntity(std::move(entity));
}

void DeleteAutofillProfileFromFakeSyncServer(std::string guid) {
  DCHECK(IsFakeSyncServerSetUp());

  std::vector<sync_pb::SyncEntity> autofill_profiles =
      GetFakeServer()->GetSyncEntitiesByDataType(syncer::AUTOFILL_PROFILE);
  for (const sync_pb::SyncEntity& autofill_profile : autofill_profiles) {
    if (autofill_profile.specifics().autofill_profile().guid() == guid) {
      GetFakeServer()->InjectEntity(
          syncer::PersistentTombstoneEntity::CreateFromEntity(
              autofill_profile));
      break;
    }
  }
}

bool IsAutofillProfilePresent(std::string guid, std::string full_name) {
  ProfileIOS* profile = chrome_test_util::GetOriginalProfile();
  autofill::PersonalDataManager* personal_data_manager =
      autofill::PersonalDataManagerFactory::GetForProfile(profile);
  const autofill::AutofillProfile* autofill_profile =
      personal_data_manager->address_data_manager().GetProfileByGUID(guid);

  if (autofill_profile) {
    std::string actual_full_name =
        base::UTF16ToUTF8(autofill_profile->GetRawInfo(autofill::NAME_FULL));
    return actual_full_name == full_name;
  }
  return false;
}

void ClearAutofillProfile(std::string guid) {
  ProfileIOS* profile = chrome_test_util::GetOriginalProfile();
  autofill::PersonalDataManager* personal_data_manager =
      autofill::PersonalDataManagerFactory::GetForProfile(profile);
  personal_data_manager->address_data_manager().RemoveProfile(guid);
}

BOOL VerifySessionsOnSyncServer(const std::multiset<std::string>& expected_urls,
                                NSError** error) {
  DCHECK(GetFakeServer());
  fake_server::SessionsHierarchy expected_sessions;
  expected_sessions.AddWindow(expected_urls);
  fake_server::FakeServerVerifier verifier(GetFakeServer());
  testing::AssertionResult result = verifier.VerifySessions(expected_sessions);
  if (result != testing::AssertionSuccess() && error != nil) {
    NSDictionary* errorInfo = @{
      NSLocalizedDescriptionKey : base::SysUTF8ToNSString(result.message())
    };
    *error = [NSError errorWithDomain:kSyncTestErrorDomain
                                 code:0
                             userInfo:errorInfo];
    return NO;
  }
  return result == testing::AssertionSuccess();
}

BOOL VerifyHistoryOnSyncServer(const std::multiset<GURL>& expected_urls,
                               NSError** error) {
  DCHECK(GetFakeServer());
  fake_server::FakeServerVerifier verifier(GetFakeServer());
  testing::AssertionResult result = verifier.VerifyHistory(expected_urls);
  if (result != testing::AssertionSuccess() && error != nil) {
    NSDictionary* errorInfo = @{
      NSLocalizedDescriptionKey : base::SysUTF8ToNSString(result.message())
    };
    *error = [NSError errorWithDomain:kSyncTestErrorDomain
                                 code:0
                             userInfo:errorInfo];
    return NO;
  }
  return result == testing::AssertionSuccess();
}

void AddTypedURLToClient(const GURL& url, base::Time visitTimestamp) {
  ProfileIOS* profile = chrome_test_util::GetOriginalProfile();
  history::HistoryService* historyService =
      ios::HistoryServiceFactory::GetForProfile(profile);

  historyService->AddPage(url, visitTimestamp, 0, 1, GURL(),
                          history::RedirectList(), ui::PAGE_TRANSITION_TYPED,
                          history::SOURCE_BROWSED,
                          history::VisitResponseCodeCategory::kNot404, false);
}

void SetPageTitle(const GURL& url, const std::u16string& title) {
  ProfileIOS* profile = chrome_test_util::GetOriginalProfile();
  history::HistoryService* historyService =
      ios::HistoryServiceFactory::GetForProfile(profile);
  historyService->SetPageTitle(url, title);
}

void AddHistoryVisitToFakeSyncServer(const GURL& url) {
  sync_pb::EntitySpecifics entitySpecifics;
  sync_pb::HistorySpecifics* history = entitySpecifics.mutable_history();
  history->set_visit_time_windows_epoch_micros(
      base::Time::Now().ToDeltaSinceWindowsEpoch().InMicroseconds());
  history->set_originator_cache_guid("originator_cache_guid");
  history->mutable_page_transition()->set_core_transition(
      sync_pb::SyncEnums_PageTransition_LINK);
  auto* redirect_entry = history->add_redirect_entries();
  redirect_entry->set_url(url.spec());
  std::unique_ptr<syncer::LoopbackServerEntity> entity =
      syncer::PersistentUniqueClientEntity::CreateFromSpecificsForTesting(
          /*non_unique_name=*/std::string(), /*client_tag=*/
          base::NumberToString(history->visit_time_windows_epoch_micros()),
          entitySpecifics, /*creation_time=*/12345,
          /*last_modified_time=*/12345);
  GetFakeServer()->InjectEntity(std::move(entity));
}

void AddDeviceInfoToFakeSyncServer(const std::string& device_name,
                                   base::Time last_updated_timestamp) {
  sync_pb::EntitySpecifics specifics;
  sync_pb::DeviceInfoSpecifics& device_info = *specifics.mutable_device_info();
  device_info.set_cache_guid("cache_guid_" + device_name);
  device_info.set_client_name(device_name);
  device_info.set_device_type(sync_pb::SyncEnums_DeviceType_TYPE_PHONE);
  device_info.set_sync_user_agent("UserAgent");
  device_info.set_chrome_version("1.0");
  device_info.set_signin_scoped_device_id("Id");
  int64_t mtime = syncer::TimeToProtoTime(last_updated_timestamp);
  device_info.set_last_updated_timestamp(mtime);
  device_info.mutable_feature_fields()->set_send_tab_to_self_receiving_type(
      sync_pb::
          SyncEnums_SendTabReceivingType_SEND_TAB_RECEIVING_TYPE_CHROME_OR_UNSPECIFIED);

  GetFakeServer()->InjectEntity(
      syncer::PersistentUniqueClientEntity::CreateFromSpecificsForTesting(
          "non_unique_name",
          syncer::DeviceInfoUtil::SpecificsToTag(device_info), specifics,
          /*creation_time=*/mtime, mtime));
}

std::string AddSendTabToSelfEntryToFakeSyncServer(
    const GURL& url,
    const std::string& title,
    const std::string& device_name,
    const std::string& target_device_cache_guid,
    const std::map<std::string, std::string>& form_fields,
    const std::string& text_fragment) {
  CHECK(IsFakeSyncServerSetUp());

  send_tab_to_self::TestSendTabToSelfEntityBuilder builder(url, title);
  builder.SetDeviceName(device_name);

  std::string target_guid = target_device_cache_guid;
  if (target_guid.empty()) {
    target_guid = GetLocalDeviceCacheGuid();
  }
  builder.SetTargetDeviceCacheGuid(std::move(target_guid));

  for (const auto& [name, value] : form_fields) {
    builder.AddFormField(name, value, name);
  }
  if (!text_fragment.empty()) {
    builder.SetTextFragment(text_fragment);
  }

  std::string guid = builder.guid();
  GetFakeServer()->InjectEntity(builder.Build(*GetFakeServer()));
  return guid;
}

BOOL IsUrlPresentOnClient(const GURL& url,
                          BOOL expect_present,
                          NSError** error) {
  // Call the history service.
  ProfileIOS* profile = chrome_test_util::GetOriginalProfile();
  history::HistoryService* history_service =
      ios::HistoryServiceFactory::GetForProfile(profile);

  const GURL block_safe_url(url);
  std::set<GURL> origins;
  origins.insert(block_safe_url);

  __block bool history_service_callback_called = false;
  __block int count = 0;
  history_service->GetCountsAndLastVisitForOriginsForTesting(
      origins, base::BindOnce(^(history::OriginCountAndLastVisitMap result) {
        auto iter = result.find(block_safe_url);
        if (iter != result.end()) {
          count = iter->second.first;
        }
        history_service_callback_called = true;
      }));

  NSDate* deadline = [NSDate dateWithTimeIntervalSinceNow:4.0];
  while (!history_service_callback_called &&
         [[NSDate date] compare:deadline] != NSOrderedDescending) {
    base::test::ios::SpinRunLoopWithMaxDelay(base::Seconds(0.1));
  }

  NSString* error_message = nil;
  if (!history_service_callback_called) {
    error_message = @"History::GetCountsAndLastVisitForOrigins callback never "
                     "called, app will probably crash later.";
  } else if (count == 0 && expect_present) {
    error_message = @"URL isn't found in HistoryService.";
  } else if (count > 0 && !expect_present) {
    error_message = @"URL isn't supposed to be in HistoryService.";
  }

  if (error_message != nil && error != nil) {
    NSDictionary* error_info = @{NSLocalizedDescriptionKey : error_message};
    *error = [NSError errorWithDomain:kSyncTestErrorDomain
                                 code:0
                             userInfo:error_info];
    return NO;
  }
  return error_message == nil;
}

void DeleteTypedUrlFromClient(const GURL& url) {
  ProfileIOS* profile = chrome_test_util::GetOriginalProfile();
  history::HistoryService* history_service =
      ios::HistoryServiceFactory::GetForProfile(profile);

  history_service->DeleteURLs({url});
}

void AddSyncPassphrase(const std::string& sync_passphrase) {
  AddSyncPassphraseInternal(sync_passphrase);
}

void AddCollaboration(const syncer::CollaborationId& collaboration_id) {
  GetFakeServer()->AddCollaboration(collaboration_id);
}

void AddBookmarkWithSyncPassphrase(const std::string& sync_passphrase) {
  syncer::KeyParamsForTesting key_params =
      AddSyncPassphraseInternal(sync_passphrase);
  std::unique_ptr<syncer::LoopbackServerEntity> server_entity =
      CreateBookmarkServerEntity("PBKDF2-encrypted bookmark",
                                 GURL("http://example.com/doesnt-matter"));
  server_entity->SetSpecifics(GetEncryptedBookmarkEntitySpecifics(
      server_entity->GetSpecifics().bookmark(), key_params));
  GetFakeServer()->InjectEntity(std::move(server_entity));
}

void AddGroupToFakeServer(const tab_groups::SavedTabGroup& group) {
  AddSavedTabGroupDataToFakeServer(
      tab_groups::SavedTabGroupSyncBridge::SavedTabGroupToSpecificsForTest(
          group));
}

void AddTabToFakeServer(const tab_groups::SavedTabGroupTab& tab) {
  AddSavedTabGroupDataToFakeServer(
      tab_groups::SavedTabGroupSyncBridge::SavedTabGroupTabToSpecificsForTest(
          tab));
}

void AddSharedTabToFakeServer(const tab_groups::SavedTabGroupTab& tab,
                              const syncer::CollaborationId& collaboration_id) {
  // `unique_position` is currently not used in tests.
  sync_pb::SharedTabGroupDataSpecifics specifics;
  specifics.set_guid(tab.saved_tab_guid().AsLowercaseString());
  specifics.mutable_tab()->set_url(tab.url().spec());
  specifics.mutable_tab()->set_title(base::UTF16ToUTF8(tab.title()));
  specifics.mutable_tab()->set_shared_tab_group_guid(
      tab.saved_group_guid().AsLowercaseString());
  specifics.set_update_time_windows_epoch_micros(
      tab.update_time().ToDeltaSinceWindowsEpoch().InMicroseconds());

  AddSharedTabGroupDataToFakeServer(
      specifics,
      tab.creation_time().ToDeltaSinceWindowsEpoch().InMicroseconds(),
      collaboration_id);
}

void DeleteTabOrGroupFromFakeServer(const base::Uuid& uuid) {
  std::vector<sync_pb::SyncEntity> server_tabs_and_groups =
      GetFakeServer()->GetSyncEntitiesByDataType(syncer::SAVED_TAB_GROUP);

  // Remove the entity with a matching `uuid`.
  for (const sync_pb::SyncEntity& tab_or_group : server_tabs_and_groups) {
    const sync_pb::SavedTabGroupSpecifics actual_specifics =
        tab_or_group.specifics().saved_tab_group();
    if (base::Uuid::ParseCaseInsensitive(actual_specifics.guid()) == uuid) {
      // Replace it with a tombstone to remove it from sync.
      GetFakeServer()->InjectEntity(
          syncer::PersistentTombstoneEntity::CreateFromEntity(tab_or_group));
      return;
    }
  }
}

void AddCollaborationGroupToFakeServer(
    const syncer::CollaborationId& collaboration_id) {
  const data_sharing::GroupId group_id =
      data_sharing::GroupId(collaboration_id.value());
  const sync_pb::CollaborationGroupSpecifics collab_specifics =
      MakeCollaborationGroupSpecifics(group_id, base::Time::Now());

  sync_pb::EntitySpecifics entity_specifics;
  *entity_specifics.mutable_collaboration_group() = collab_specifics;

  sync_pb::SyncEntity::CollaborationMetadata metadata;
  metadata.set_collaboration_id(collaboration_id.value());

  std::string client_tag = collab_specifics.collaboration_id();
  int64_t creation_time =
      collab_specifics.changed_at_timestamp_millis_since_unix_epoch();
  int64_t update_time = creation_time;

  GetFakeServer()->InjectEntity(
      syncer::PersistentUniqueClientEntity::CreateFromSharedSpecificsForTesting(
          "non_unique_name", client_tag, entity_specifics, creation_time,
          update_time, metadata));
}

void DeleteSharedGroupFromFakeServer(const base::Uuid& uuid) {
  std::vector<sync_pb::SyncEntity> shared_groups =
      GetFakeServer()->GetSyncEntitiesByDataType(syncer::SHARED_TAB_GROUP_DATA);

  // Remove the entity with a matching `uuid`.
  for (const sync_pb::SyncEntity& group : shared_groups) {
    const sync_pb::SharedTabGroupDataSpecifics actual_specifics =
        group.specifics().shared_tab_group_data();
    if (actual_specifics.guid() == uuid.AsLowercaseString()) {
      // Replace it with a tombstone to remove it from sync.
      GetFakeServer()->InjectEntity(
          syncer::PersistentTombstoneEntity::CreateFromEntity(group));
      return;
    }
  }
}

void DeleteAllEntitiesForDataType(syncer::DataType data_type) {
  GetFakeServer()->DeleteAllEntitiesForDataType(data_type);
}

}  // namespace chrome_test_util
