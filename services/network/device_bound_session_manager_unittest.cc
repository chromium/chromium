// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/network/device_bound_session_manager.h"

#include "base/functional/callback_helpers.h"
#include "base/test/bind.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "components/unexportable_keys/background_task_origin.h"
#include "components/unexportable_keys/unexportable_key_service_impl.h"
#include "components/unexportable_keys/unexportable_key_task_manager.h"
#include "crypto/scoped_fake_unexportable_key_provider.h"
#include "crypto/sign.h"
#include "net/base/schemeful_site.h"
#include "net/cookies/canonical_cookie.h"
#include "net/cookies/cookie_options.h"
#include "net/device_bound_sessions/registration_fetcher.h"
#include "net/device_bound_sessions/session_service_impl.h"
#include "net/device_bound_sessions/test_support.h"
#include "net/extras/sqlite/sqlite_persistent_cookie_store.h"
#include "net/ssl/ssl_cert_request_info.h"
#include "net/url_request/url_request_context.h"
#include "net/url_request/url_request_context_builder.h"
#include "net/url_request/url_request_test_util.h"
#include "services/network/cookie_manager.h"
#include "services/network/public/mojom/clear_data_filter.mojom.h"
#include "services/network/session_cleanup_cookie_store.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace network {

namespace {

using ::net::device_bound_sessions::RegistrationFetcher;
using ::net::device_bound_sessions::RegistrationFetcherParam;
using ::net::device_bound_sessions::ScopedTestRegistrationFetcher;
using ::net::device_bound_sessions::Session;
using ::net::device_bound_sessions::SessionAccess;
using ::net::device_bound_sessions::SessionEvent;
using ::net::device_bound_sessions::SessionKey;
using ::net::device_bound_sessions::SessionParams;
using ::net::device_bound_sessions::SessionServiceImpl;
using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::Field;
using ::testing::IsEmpty;
using ::testing::Not;
using ::testing::UnorderedElementsAre;

class FakeDeviceBoundSessionAccessObserver
    : public mojom::DeviceBoundSessionAccessObserver {
 public:
  const std::vector<SessionAccess>& notifications() const {
    return notifications_;
  }

  mojo::PendingRemote<mojom::DeviceBoundSessionAccessObserver>
  GetPendingRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  void WaitForNotification() {
    base::RunLoop run_loop;
    on_access_callback_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  // public mojom::DeviceBoundSessionAccessObserver
  void OnDeviceBoundSessionAccessed(const SessionAccess& access) override {
    notifications_.push_back(access);

    if (on_access_callback_) {
      std::move(on_access_callback_).Run();
    }
  }

  void Clone(
      mojo::PendingReceiver<network::mojom::DeviceBoundSessionAccessObserver>
          observer) override {
    NOTREACHED();
  }

 private:
  mojo::Receiver<mojom::DeviceBoundSessionAccessObserver> receiver_{this};
  std::vector<SessionAccess> notifications_;
  base::OnceClosure on_access_callback_;
};

class FakeDeviceBoundSessionEventObserver
    : public mojom::DeviceBoundSessionEventObserver {
 public:
  const std::vector<SessionEvent>& events() const { return events_; }

  const std::vector<net::device_bound_sessions::SessionDisplay>&
  session_displays() const {
    return session_displays_;
  }

  mojo::PendingRemote<mojom::DeviceBoundSessionEventObserver>
  GetPendingRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  void WaitForEvent() {
    base::RunLoop run_loop;
    on_event_callback_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  void WaitForDisplayUpdate() {
    base::RunLoop run_loop;
    on_display_update_callback_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  // public mojom::DeviceBoundSessionEventObserver
  void OnDeviceBoundSessionEventReceived(const SessionEvent& event) override {
    events_.push_back(event);

    if (on_event_callback_) {
      std::move(on_event_callback_).Run();
    }
  }
  void AddDeviceBoundSessionDisplays(
      const std::vector<net::device_bound_sessions::SessionDisplay>&
          session_displays) override {
    session_displays_ = session_displays;
    if (on_display_update_callback_) {
      std::move(on_display_update_callback_).Run();
    }
  }

 private:
  mojo::Receiver<mojom::DeviceBoundSessionEventObserver> receiver_{this};
  std::vector<SessionEvent> events_;
  std::vector<net::device_bound_sessions::SessionDisplay> session_displays_;
  base::OnceClosure on_event_callback_;
  base::OnceClosure on_display_update_callback_;
};

class DeviceBoundSessionManagerTest : public ::testing::Test {
 public:
  DeviceBoundSessionManagerTest()
      : context_(net::CreateTestURLRequestContextBuilder()->Build()),
        service_(std::make_unique<SessionServiceImpl>(
            unexportable_key_service_,
            context_.get(),
            /*store=*/nullptr,
            /*restricted_sites=*/std::vector<net::SchemefulSite>(),
            /*has_cookie_access_cb=*/base::NullCallback(),
            /*client_cert_handler=*/base::DoNothing())),
        cookie_manager_(std::make_unique<CookieManager>(
            context_.get(),
            base::MakeRefCounted<SessionCleanupCookieStore>(
                base::MakeRefCounted<net::SQLitePersistentCookieStore>(
                    base::FilePath(),
                    base::SingleThreadTaskRunner::GetCurrentDefault(),
                    base::SingleThreadTaskRunner::GetCurrentDefault(),
                    false,
                    nullptr,
                    false)),
            nullptr)),
        manager_(DeviceBoundSessionManager::Create(service_.get(),
                                                   cookie_manager_.get())) {}

  DeviceBoundSessionManager& manager() { return *manager_; }
  CookieManager& cookie_manager() { return *cookie_manager_; }
  SessionServiceImpl& service() { return *service_; }

  std::vector<uint8_t> GetWrappedKey() {
    base::test::TestFuture<unexportable_keys::ServiceErrorOr<
        unexportable_keys::UnexportableSigningKeyId>>
        generate_key_future;
    auto supported_algorithm = {crypto::sign::ECDSA_SHA256};
    unexportable_key_service_.GenerateSigningKeySlowlyAsync(
        supported_algorithm,
        unexportable_keys::BackgroundTaskPriority::kBestEffort,
        generate_key_future.GetCallback());
    return *unexportable_key_service_.GetWrappedKey(*generate_key_future.Get());
  }

 protected:
  base::test::TaskEnvironment task_environment_;
  crypto::ScopedFakeUnexportableKeyProvider scoped_fake_key_provider_;
  std::unique_ptr<net::URLRequestContext> context_;
  unexportable_keys::UnexportableKeyTaskManager task_manager_;
  unexportable_keys::UnexportableKeyServiceImpl unexportable_key_service_{
      task_manager_,
      unexportable_keys::BackgroundTaskOrigin::kDeviceBoundSessionCredentials,
      crypto::UnexportableKeyProvider::Config()};
  std::unique_ptr<SessionServiceImpl> service_;
  std::unique_ptr<CookieManager> cookie_manager_;
  std::unique_ptr<DeviceBoundSessionManager> manager_;
};

MATCHER(IsInclude, "") {
  return arg.IsInclude();
}

TEST_F(DeviceBoundSessionManagerTest, ObserverNotifiesChangeOnlyOnSite) {
  ScopedTestRegistrationFetcher scoped_fetcher =
      ScopedTestRegistrationFetcher::CreateWithSuccess(
          "SessionId", "https://example.com/refresh", "https://example.com");

  GURL url("https://example.com");
  net::SchemefulSite site(url);

  FakeDeviceBoundSessionAccessObserver observer, off_site_observer;
  manager().AddObserver(url, observer.GetPendingRemote());
  manager().AddObserver(GURL("https://not-example.com"),
                        off_site_observer.GetPendingRemote());

  auto fetch_param = RegistrationFetcherParam::CreateInstanceForTesting(
      url, {crypto::sign::ECDSA_SHA256}, "challenge",
      /*authorization=*/std::nullopt);
  service().RegisterBoundSession(
      base::NullCallback(), std::move(fetch_param),
      net::IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
      net::SiteForCookies(), net::NetLogWithSource(),
      /*original_request_initiator=*/std::nullopt);

  observer.WaitForNotification();

  EXPECT_THAT(
      observer.notifications(),
      ElementsAre(SessionAccess{SessionAccess::AccessType::kCreation,
                                SessionKey(site, Session::Id("SessionId"))}));

  EXPECT_THAT(off_site_observer.notifications(), IsEmpty());
}

TEST_F(DeviceBoundSessionManagerTest, CreateBoundSessions) {
  GURL url("https://example.com/path");
  std::string session_id = "session123";

  net::CookieInclusionStatus status;
  auto cookie = net::CanonicalCookie::Create(
      url, "test_cookie=value", base::Time::Now(), std::nullopt,
      std::nullopt /* cookie_partition_key */, net::CookieSourceType::kHTTP,
      &status);
  ASSERT_TRUE(cookie);

  net::CookieOptions cookie_options;
  cookie_options.set_include_httponly();
  // Permit it to set a SameSite cookie if it wants to.
  cookie_options.set_same_site_cookie_context(
      net::CookieOptions::SameSiteCookieContext::MakeInclusive());

  FakeDeviceBoundSessionAccessObserver observer;
  manager().AddObserver(url, observer.GetPendingRemote());

  base::test::TestFuture<
      const std::vector<net::device_bound_sessions::SessionError::ErrorType>&,
      std::vector<net::CookieInclusionStatus>>
      create_future;
  manager().CreateBoundSessions(
      {{
          .session_id = session_id,
          .fetcher_url = url,
          .refresh_url = "https://example.com/refresh",
          .scope =
              {
                  .include_site = true,
                  .specifications = {{
                      .type =
                          SessionParams::Scope::Specification::Type::kInclude,
                      .domain = "sub.example.com",
                      .path = "/path",
                  }},
                  .origin = url::Origin::Create(url).Serialize(),
              },
          .credentials = {{
              .name = "test_cookie",
              .attributes = "SameSite=Strict",
          }},
          .allowed_refresh_initiators = {"example.com"},
      }},
      GetWrappedKey(), {*cookie}, cookie_options, create_future.GetCallback());

  observer.WaitForNotification();
  EXPECT_THAT(observer.notifications(),
              ElementsAre(AllOf(
                  Field(&SessionAccess::access_type,
                        SessionAccess::AccessType::kCreation),
                  Field(&SessionAccess::session_key,
                        Field(&SessionKey::id, Session::Id(session_id))))));

  EXPECT_THAT(
      create_future.Get<0>(),
      ElementsAre(
          net::device_bound_sessions::SessionError::ErrorType::kSuccess));
  EXPECT_THAT(create_future.Get<1>(), ElementsAre(IsInclude()));

  base::test::TestFuture<const std::vector<SessionKey>&> sessions_future;
  service().GetAllSessionsAsync(sessions_future.GetCallback());
  const std::vector<SessionKey>& sessions = sessions_future.Get();
  ASSERT_EQ(sessions.size(), 1u);
  EXPECT_EQ(sessions[0].site, net::SchemefulSite(url));
  EXPECT_EQ(sessions[0].id.value(), session_id);

  base::test::TestFuture<const net::CookieAccessResultList&,
                         const net::CookieAccessResultList&>
      cookies_future;
  cookie_manager().GetCookieList(url, net::CookieOptions::MakeAllInclusive(),
                                 net::CookiePartitionKeyCollection(),
                                 cookies_future.GetCallback());
  const auto& cookies = cookies_future.Get<0>();
  ASSERT_EQ(cookies.size(), 1u);
  EXPECT_EQ(cookies[0].cookie.Name(), "test_cookie");
  EXPECT_EQ(cookies[0].cookie.Value(), "value");
}

TEST_F(DeviceBoundSessionManagerTest,
       CreateBoundSessions_InvalidSessionParams) {
  // `include_site` on a subdomain is forbidden
  GURL url("https://subdomain.example.com/path");
  std::string session_id = "session123";

  net::CookieInclusionStatus status;
  auto cookie = net::CanonicalCookie::Create(
      url, "test_cookie=value", base::Time::Now(), std::nullopt,
      std::nullopt /* cookie_partition_key */, net::CookieSourceType::kHTTP,
      &status);
  ASSERT_TRUE(cookie);

  net::CookieOptions cookie_options;
  cookie_options.set_include_httponly();
  // Permit it to set a SameSite cookie if it wants to.
  cookie_options.set_same_site_cookie_context(
      net::CookieOptions::SameSiteCookieContext::MakeInclusive());

  base::test::TestFuture<
      const std::vector<net::device_bound_sessions::SessionError::ErrorType>&,
      std::vector<net::CookieInclusionStatus>>
      create_future;
  manager().CreateBoundSessions(
      {{
          .session_id = session_id,
          .fetcher_url = url,
          .refresh_url = "https://example.com/refresh",
          .scope =
              {
                  .include_site = true,
                  .specifications = {{
                      .type =
                          SessionParams::Scope::Specification::Type::kInclude,
                      .domain = "sub.example.com",
                      .path = "/path",
                  }},
                  .origin = url::Origin::Create(url).Serialize(),
              },
          .credentials = {{
              .name = "test_cookie",
              .attributes = "SameSite=Strict",
          }},
          .allowed_refresh_initiators = {"example.com"},
      }},
      GetWrappedKey(), {*cookie}, cookie_options, create_future.GetCallback());

  EXPECT_THAT(create_future.Get<0>(),
              ElementsAre(net::device_bound_sessions::SessionError::ErrorType::
                              kInvalidScopeIncludeSite));
  EXPECT_THAT(create_future.Get<1>(), ElementsAre(IsInclude()));

  base::test::TestFuture<const net::CookieAccessResultList&,
                         const net::CookieAccessResultList&>
      cookies_future;
  cookie_manager().GetCookieList(url, net::CookieOptions::MakeAllInclusive(),
                                 net::CookiePartitionKeyCollection(),
                                 cookies_future.GetCallback());
  const auto& cookies = cookies_future.Get<0>();
  ASSERT_EQ(cookies.size(), 1u);
  EXPECT_EQ(cookies[0].cookie.Name(), "test_cookie");
  EXPECT_EQ(cookies[0].cookie.Value(), "value");
}

TEST_F(DeviceBoundSessionManagerTest, CreateBoundSessions_InvalidCookie) {
  GURL url("https://example.com/path");
  std::string session_id = "session123";

  // This cookie is HttpOnly and our CookieOptions will forbid setting that.
  net::CookieInclusionStatus status;
  auto cookie = net::CanonicalCookie::CreateForTesting(
      url, "test_cookie=value; HttpOnly", /*creation_time=*/base::Time::Now(),
      net::CookieSourceType::kHTTP, /*server_time=*/std::nullopt,
      /*cookie_partition_key=*/std::nullopt, &status);
  ASSERT_TRUE(cookie);

  net::CookieOptions cookie_options;
  cookie_options.set_exclude_httponly();
  // Permit it to set a SameSite cookie if it wants to.
  cookie_options.set_same_site_cookie_context(
      net::CookieOptions::SameSiteCookieContext::MakeInclusive());

  FakeDeviceBoundSessionAccessObserver observer;
  manager().AddObserver(url, observer.GetPendingRemote());

  base::test::TestFuture<
      const std::vector<net::device_bound_sessions::SessionError::ErrorType>&,
      std::vector<net::CookieInclusionStatus>>
      create_future;
  manager().CreateBoundSessions(
      {{
          .session_id = session_id,
          .fetcher_url = url,
          .refresh_url = "https://example.com/refresh",
          .scope =
              {
                  .include_site = true,
                  .specifications = {{
                      .type =
                          SessionParams::Scope::Specification::Type::kInclude,
                      .domain = "sub.example.com",
                      .path = "/path",
                  }},
                  .origin = url::Origin::Create(url).Serialize(),
              },
          .credentials = {{
              .name = "test_cookie",
              .attributes = "SameSite=Strict",
          }},
          .allowed_refresh_initiators = {"example.com"},
      }},
      GetWrappedKey(), {*cookie}, cookie_options, create_future.GetCallback());

  observer.WaitForNotification();
  EXPECT_THAT(observer.notifications(),
              ElementsAre(AllOf(
                  Field(&SessionAccess::access_type,
                        SessionAccess::AccessType::kCreation),
                  Field(&SessionAccess::session_key,
                        Field(&SessionKey::id, Session::Id(session_id))))));

  EXPECT_THAT(
      create_future.Get<0>(),
      ElementsAre(
          net::device_bound_sessions::SessionError::ErrorType::kSuccess));
  EXPECT_THAT(create_future.Get<1>(), ElementsAre(Not(IsInclude())));
}

TEST_F(DeviceBoundSessionManagerTest, CreateBoundSessions_MultipleSessions) {
  GURL url("https://example.com/path");
  const std::string session_id_1 = "session123";
  const std::string session_id_2 = "session456";

  net::CookieOptions cookie_options;
  cookie_options.set_include_httponly();
  // Permit it to set a SameSite cookie if it wants to.
  cookie_options.set_same_site_cookie_context(
      net::CookieOptions::SameSiteCookieContext::MakeInclusive());

  FakeDeviceBoundSessionAccessObserver observer;
  manager().AddObserver(url, observer.GetPendingRemote());

  base::test::TestFuture<
      const std::vector<net::device_bound_sessions::SessionError::ErrorType>&,
      std::vector<net::CookieInclusionStatus>>
      create_future;
  manager().CreateBoundSessions(
      {{
           .session_id = session_id_1,
           .fetcher_url = url,
           .refresh_url = "https://example.com/refresh",
           .scope =
               {
                   .include_site = true,
                   .specifications = {{
                       .type =
                           SessionParams::Scope::Specification::Type::kInclude,
                       .domain = "sub.example.com",
                       .path = "/path",
                   }},
                   .origin = url::Origin::Create(url).Serialize(),
               },
           .credentials = {{
               .name = "test_cookie",
               .attributes = "SameSite=Strict",
           }},
           .allowed_refresh_initiators = {"example.com"},
       },
       {
           .session_id = session_id_2,
           .fetcher_url = url,
           .refresh_url = "https://example.com/refresh",
           .scope =
               {
                   .include_site = true,
                   .origin = url::Origin::Create(url).Serialize(),
               },
           .credentials = {{
               .name = "test_cookie",
               .attributes = "SameSite=Strict",
           }},
           .allowed_refresh_initiators = {"example.com"},
       }},
      GetWrappedKey(), {}, cookie_options, create_future.GetCallback());

  // We expect two notifications, one for each session.
  observer.WaitForNotification();
  observer.WaitForNotification();
  EXPECT_THAT(
      observer.notifications(),
      UnorderedElementsAre(
          AllOf(Field(&SessionAccess::access_type,
                      SessionAccess::AccessType::kCreation),
                Field(&SessionAccess::session_key,
                      Field(&SessionKey::id, Session::Id(session_id_1)))),
          AllOf(Field(&SessionAccess::access_type,
                      SessionAccess::AccessType::kCreation),
                Field(&SessionAccess::session_key,
                      Field(&SessionKey::id, Session::Id(session_id_2))))));

  EXPECT_THAT(
      create_future.Get<0>(),
      ElementsAre(
          net::device_bound_sessions::SessionError::ErrorType::kSuccess,
          net::device_bound_sessions::SessionError::ErrorType::kSuccess));
  EXPECT_THAT(create_future.Get<1>(), IsEmpty());

  base::test::TestFuture<const std::vector<SessionKey>&> sessions_future;
  service().GetAllSessionsAsync(sessions_future.GetCallback());
  EXPECT_THAT(
      sessions_future.Get(),
      ElementsAre(
          SessionKey(net::SchemefulSite(url), Session::Id(session_id_1)),
          SessionKey(net::SchemefulSite(url), Session::Id(session_id_2))));
}

TEST_F(DeviceBoundSessionManagerTest,
       CreateBoundSessions_MultipleSessions_OneInvalidSessionParams) {
  GURL url("https://example.com/path");
  const std::string session_id_1 = "session123";
  const std::string session_id_2 = "session456";

  net::CookieOptions cookie_options;
  cookie_options.set_include_httponly();
  // Permit it to set a SameSite cookie if it wants to.
  cookie_options.set_same_site_cookie_context(
      net::CookieOptions::SameSiteCookieContext::MakeInclusive());

  FakeDeviceBoundSessionAccessObserver observer;
  manager().AddObserver(url, observer.GetPendingRemote());

  base::test::TestFuture<
      const std::vector<net::device_bound_sessions::SessionError::ErrorType>&,
      std::vector<net::CookieInclusionStatus>>
      create_future;
  manager().CreateBoundSessions(
      {{
           .session_id = session_id_1,
           .fetcher_url = url,
           .refresh_url = "https://example.com/refresh",
           .scope =
               {
                   .include_site = true,
                   .specifications = {{
                       .type =
                           SessionParams::Scope::Specification::Type::kInclude,
                       .domain = "sub.example.com",
                       .path = "/path",
                   }},
                   .origin = url::Origin::Create(url).Serialize(),
               },
           .credentials = {{
               .name = "test_cookie",
               .attributes = "SameSite=Strict",
           }},
           .allowed_refresh_initiators = {"example.com"},
       },
       {
           .session_id = session_id_2,
           .fetcher_url = url,
           .refresh_url = "https://example.com/refresh",
           .scope =
               {
                   .include_site = true,
                   .origin = url::Origin::Create(url).Serialize(),
               },
           .credentials = {{
               .name = "test_cookie",
               .attributes = "SameSite=Strict",
           }},
           .allowed_refresh_initiators = {""},
       }},
      GetWrappedKey(), {}, cookie_options, create_future.GetCallback());

  observer.WaitForNotification();
  EXPECT_THAT(observer.notifications(),
              ElementsAre(AllOf(
                  Field(&SessionAccess::access_type,
                        SessionAccess::AccessType::kCreation),
                  Field(&SessionAccess::session_key,
                        Field(&SessionKey::id, Session::Id(session_id_1))))));

  EXPECT_THAT(
      create_future.Get<0>(),
      ElementsAre(net::device_bound_sessions::SessionError::ErrorType::kSuccess,
                  net::device_bound_sessions::SessionError::ErrorType::
                      kRefreshInitiatorInvalidHostPattern));
  EXPECT_THAT(create_future.Get<1>(), IsEmpty());

  base::test::TestFuture<const std::vector<SessionKey>&> sessions_future;
  service().GetAllSessionsAsync(sessions_future.GetCallback());
  EXPECT_THAT(sessions_future.Get(),
              ElementsAre(SessionKey(net::SchemefulSite(url),
                                     Session::Id(session_id_1))));
}

TEST_F(DeviceBoundSessionManagerTest, OnSessionCreatedEvent) {
  GURL url("https://example.com");
  const std::string session_id = "new_session";

  FakeDeviceBoundSessionEventObserver event_observer;
  manager().AddEventObserver(event_observer.GetPendingRemote());

  base::test::TestFuture<
      const std::vector<net::device_bound_sessions::SessionError::ErrorType>&,
      std::vector<net::CookieInclusionStatus>>
      create_future;
  manager().CreateBoundSessions(
      {{
          .session_id = session_id,
          .fetcher_url = url,
          .refresh_url = "https://example.com/refresh",
      }},
      GetWrappedKey(), {}, net::CookieOptions(), create_future.GetCallback());

  event_observer.WaitForEvent();

  EXPECT_THAT(
      event_observer.events(),
      ElementsAre(AllOf(
          Field(&SessionEvent::event_type_details,
                testing::VariantWith<
                    net::device_bound_sessions::CreationEventDetails>(
                    testing::_)),
          Field(&SessionEvent::site, net::SchemefulSite(url)),
          Field(&SessionEvent::session_id, testing::Optional(session_id)))));
}

TEST_F(DeviceBoundSessionManagerTest, AddEventObserverAndInitialDisplays) {
  GURL url("https://example.com/path");
  const std::string session_id_1 = "session123";
  const std::string session_id_2 = "session456";

  base::test::TestFuture<
      const std::vector<net::device_bound_sessions::SessionError::ErrorType>&,
      std::vector<net::CookieInclusionStatus>>
      create_future;
  manager().CreateBoundSessions(
      {{
           .session_id = session_id_1,
           .fetcher_url = url,
           .refresh_url = "https://example.com/refresh1",
       },
       {
           .session_id = session_id_2,
           .fetcher_url = url,
           .refresh_url = "https://example.com/refresh2",
       }},
      GetWrappedKey(), {}, net::CookieOptions(), create_future.GetCallback());
  ASSERT_TRUE(create_future.Wait());

  FakeDeviceBoundSessionEventObserver event_observer;
  manager().AddEventObserver(event_observer.GetPendingRemote());
  event_observer.WaitForDisplayUpdate();

  EXPECT_THAT(
      event_observer.session_displays(),
      UnorderedElementsAre(
          AllOf(Field(&net::device_bound_sessions::SessionDisplay::key,
                      AllOf(Field(&net::device_bound_sessions::SessionKey::site,
                                  net::SchemefulSite(url)),
                            Field(&net::device_bound_sessions::SessionKey::id,
                                  Session::Id(session_id_1))))),
          AllOf(Field(&net::device_bound_sessions::SessionDisplay::key,
                      AllOf(Field(&net::device_bound_sessions::SessionKey::site,
                                  net::SchemefulSite(url)),
                            Field(&net::device_bound_sessions::SessionKey::id,
                                  Session::Id(session_id_2)))))));
}

TEST_F(DeviceBoundSessionManagerTest,
       PrewarmSessionsForUrl_NoMatchingSessions) {
  base::test::TestFuture<
      const std::vector<net::device_bound_sessions::RefreshResult>&,
      std::optional<base::Time>>
      future;
  manager().PrewarmSessionsForUrl(GURL("https://example.com/test"),
                                  future.GetCallback());
  EXPECT_TRUE(future.Wait());
  EXPECT_TRUE(future.Get<0>().empty());
  EXPECT_FALSE(future.Get<1>().has_value());
}

TEST_F(DeviceBoundSessionManagerTest,
       PrewarmSessionsForUrl_WithMatchingSession) {
  GURL url("https://example.com/path");
  base::test::TestFuture<
      const std::vector<net::device_bound_sessions::SessionError::ErrorType>&,
      std::vector<net::CookieInclusionStatus>>
      create_future;
  manager().CreateBoundSessions(
      {{
          .session_id = "session123",
          .fetcher_url = url,
          .refresh_url = "https://example.com/refresh",
          .scope =
              {
                  .include_site = true,
                  .origin = url::Origin::Create(url).Serialize(),
              },
          .credentials = {{.name = "test_cookie", .attributes = "secure"}},
          .allowed_refresh_initiators = {"example.com"},
      }},
      GetWrappedKey(), {}, net::CookieOptions(), create_future.GetCallback());
  ASSERT_TRUE(create_future.Wait());
  EXPECT_THAT(
      create_future.Get<0>(),
      ElementsAre(
          net::device_bound_sessions::SessionError::ErrorType::kSuccess));

  auto scoped_test_fetcher = ScopedTestRegistrationFetcher::CreateWithSuccess(
      "session123", "https://example.com/refresh", "https://example.com");

  base::test::TestFuture<
      const std::vector<net::device_bound_sessions::RefreshResult>&,
      std::optional<base::Time>>
      prewarm_future;
  manager().PrewarmSessionsForUrl(url, prewarm_future.GetCallback());
  EXPECT_TRUE(prewarm_future.Wait());
  EXPECT_THAT(
      prewarm_future.Get<0>(),
      ElementsAre(net::device_bound_sessions::RefreshResult::kRefreshed));
  EXPECT_FALSE(prewarm_future.Get<1>().has_value());
}

TEST_F(DeviceBoundSessionManagerTest, PrewarmSessionsForUrl_FreshCookies) {
  GURL url("https://example.com/path");
  net::CookieInclusionStatus status;
  auto cookie = net::CanonicalCookie::Create(
      url, "test_cookie=v; Secure; Max-Age=500", base::Time::Now(),
      std::nullopt, std::nullopt, net::CookieSourceType::kHTTP, &status);
  ASSERT_TRUE(cookie);

  net::CookieOptions cookie_options;
  cookie_options.set_include_httponly();
  cookie_options.set_same_site_cookie_context(
      net::CookieOptions::SameSiteCookieContext::MakeInclusive());

  base::test::TestFuture<
      const std::vector<net::device_bound_sessions::SessionError::ErrorType>&,
      std::vector<net::CookieInclusionStatus>>
      create_future;
  manager().CreateBoundSessions(
      {{
          .session_id = "session123",
          .fetcher_url = url,
          .refresh_url = "https://example.com/refresh",
          .scope =
              {
                  .include_site = true,
                  .origin = url::Origin::Create(url).Serialize(),
              },
          .credentials = {{.name = "test_cookie", .attributes = "secure"}},
          .allowed_refresh_initiators = {"example.com"},
      }},
      GetWrappedKey(), {*cookie}, cookie_options, create_future.GetCallback());
  ASSERT_TRUE(create_future.Wait());
  EXPECT_THAT(
      create_future.Get<0>(),
      ElementsAre(
          net::device_bound_sessions::SessionError::ErrorType::kSuccess));

  auto scoped_test_fetcher = ScopedTestRegistrationFetcher::CreateWithSuccess(
      "session123", "https://example.com/refresh", "https://example.com");

  base::test::TestFuture<
      const std::vector<net::device_bound_sessions::RefreshResult>&,
      std::optional<base::Time>>
      prewarm_future;
  manager().PrewarmSessionsForUrl(url, prewarm_future.GetCallback());
  EXPECT_TRUE(prewarm_future.Wait());
  EXPECT_THAT(prewarm_future.Get<0>(),
              ElementsAre(net::device_bound_sessions::RefreshResult::
                              kInScopeRefreshNotYetNeeded));
  ASSERT_TRUE(prewarm_future.Get<1>().has_value());
  EXPECT_NEAR((*prewarm_future.Get<1>() - base::Time::Now()).InSecondsF(),
              380.0, 2.0);
}

// `ClearDataFilter::domains` may hold hosts that have no registrable domain,
// such as localhost and IP literals. They must match sessions on that host, as
// they do for cookies.
TEST_F(DeviceBoundSessionManagerTest, DeleteAllSessionsMatchesHostsByDomain) {
  const std::vector<uint8_t> wrapped_key = GetWrappedKey();
  net::CookieOptions cookie_options;
  cookie_options.set_include_httponly();
  cookie_options.set_same_site_cookie_context(
      net::CookieOptions::SameSiteCookieContext::MakeInclusive());

  // Registers a session named `session_id` for the origin of `url_string`.
  auto create_session = [&](std::string_view url_string,
                            std::string_view session_id) {
    const GURL url(url_string);
    net::CookieInclusionStatus status;
    auto cookie = net::CanonicalCookie::Create(
        url, "test_cookie=value", base::Time::Now(), std::nullopt,
        /*cookie_partition_key=*/std::nullopt, net::CookieSourceType::kHTTP,
        &status);
    ASSERT_TRUE(cookie);
    base::test::TestFuture<
        const std::vector<net::device_bound_sessions::SessionError::ErrorType>&,
        std::vector<net::CookieInclusionStatus>>
        create_future;
    manager().CreateBoundSessions(
        {{
            .session_id = std::string(session_id),
            .fetcher_url = url,
            .refresh_url = "/refresh",
            .scope = {.include_site = false,
                      .origin = url::Origin::Create(url).Serialize()},
            .credentials = {{.name = "test_cookie",
                             .attributes = "SameSite=Strict"}},
        }},
        wrapped_key, {*cookie}, cookie_options, create_future.GetCallback());
    ASSERT_THAT(
        create_future.Get<0>(),
        ElementsAre(
            net::device_bound_sessions::SessionError::ErrorType::kSuccess))
        << url_string;
  };
  create_session("https://localhost:8443", "localhost");
  create_session("https://127.0.0.1", "ipv4");
  create_session("https://[::1]", "ipv6");
  create_session("https://www.example.com", "example");
  create_session("https://other.test", "other");

  auto delete_all_sessions = [&](mojom::ClearDataFilter::Type type,
                                 std::vector<std::string> domains,
                                 std::vector<url::Origin> origins) {
    auto filter = mojom::ClearDataFilter::New();
    filter->type = type;
    filter->domains = std::move(domains);
    filter->origins = std::move(origins);
    base::test::TestFuture<void> future;
    manager().DeleteAllSessions(
        net::device_bound_sessions::DeletionReason::kStoragePartitionCleared,
        /*created_after_time=*/std::nullopt,
        /*created_before_time=*/std::nullopt, std::move(filter),
        future.GetCallback());
    EXPECT_TRUE(future.Wait());
  };
  auto session_ids = [&] {
    base::test::TestFuture<const std::vector<SessionKey>&> future;
    manager().GetAllSessions(future.GetCallback());
    std::vector<std::string> ids;
    for (const SessionKey& key : future.Get()) {
      ids.push_back(key.id.value());
    }
    return ids;
  };
  ASSERT_THAT(session_ids(), UnorderedElementsAre("localhost", "ipv4", "ipv6",
                                                  "example", "other"));

  // Keeping the hosts without a registrable domain deletes only "other".
  delete_all_sessions(mojom::ClearDataFilter::Type::KEEP_MATCHES,
                      {"localhost", "127.0.0.1", "[::1]", "example.com"}, {});
  EXPECT_THAT(session_ids(),
              UnorderedElementsAre("localhost", "ipv4", "ipv6", "example"));

  // Deleting by domain and by origin leaves only "example".
  delete_all_sessions(mojom::ClearDataFilter::Type::DELETE_MATCHES,
                      {"localhost", "[::1]"},
                      {url::Origin::Create(GURL("https://127.0.0.1"))});
  EXPECT_THAT(session_ids(), UnorderedElementsAre("example"));
}

}  // namespace

}  // namespace network
