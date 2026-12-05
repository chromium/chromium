// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <array>
#include <cstdint>
#include <optional>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chrome/browser/chromeos/extensions/smart_card_provider_private/smart_card_provider_private_api.h"
#include "chrome/browser/extensions/extension_apitest.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chromeos/ash/experiences/extensions/common/api/smart_card_provider_private.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/browser/background_script_executor.h"
#include "extensions/browser/event_router.h"
#include "extensions/browser/event_router_factory.h"
#include "extensions/browser/script_executor.h"
#include "extensions/common/switches.h"
#include "extensions/test/result_catcher.h"
#include "extensions/test/test_extension_dir.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features_generated.h"

namespace scard_api = extensions::api::smart_card_provider_private;

using device::mojom::SmartCardDisposition;
using device::mojom::SmartCardError;
using device::mojom::SmartCardResult;
using device::mojom::SmartCardResultPtr;
using device::mojom::SmartCardSuccess;
using testing::ElementsAre;

MATCHER_P(IsError, expected_error, "") {
  if (!arg->is_error()) {
    *result_listener << "is not an error";
    return false;
  }
  if (arg->get_error() != expected_error) {
    *result_listener << "expected " << expected_error << ", got "
                     << arg->get_error();
    return false;
  }
  return true;
}

namespace extensions {

namespace {
enum ConnectorPublicKey { kStable, kBeta };
constexpr std::string_view kStablePublicKey =
    "MIIBIjANBgkqhkiG9w0BAQEFAAOCAQ8AMIIBCgKCAQEA2nI64+TVbJNYUfte1hEwrWpjgiH3uc"
    "fKZ12NC6IT/Pm2pQdjR/3alrdW+rCkYbs0KmfUymb0GOE7fwZ0Gs+EqfxoKmwJaaZiv86GXEkP"
    "JctDvjqrJRUrKvM6aXZEkTQeaFLQVY9NDk3grSZzvC365l3c4zRN3A2i8KMWzB9HRQzKnN49zj"
    "gcTTu5DERYTzbJZBd0m9Ln1b3x3UVkVgoTUq7DexGMcOq1KYz0VHrFRo/LN1yJvECFmBb2pdl4"
    "0g4UHq3UqrWDDInZZJ3sr01EePxYYwimMFsGnvH6sz8wHC09rXZ+w1YFYjsQ3P/3Bih1q/NdZ0"
    "aop3MEOCbHb4gipQIDAQAB";
constexpr std::string_view kBetaPublicKey =
    "MIIBIjANBgkqhkiG9w0BAQEFAAOCAQ8AMIIBCgKCAQEA3AwkxTaPQ9WR6TpEaJJjgR5xehAwjk"
    "Bfva4t60yGDKJKJWhUM6Jj9GwrhGdFF7mjPZCWVFVgQqRSSuQFQTE6cJzTdALG7cJi7WxmxLxr"
    "saljVURyiFdL7VS5CEMDSGv3N8NASsh03r/G59qwfjeliEJdSz6a1NMqB8BJ96OXFX+irv5nsW"
    "uEitRk4EhXv9zCjXIv8L5smZHyMJk0q6PQfFni22HODAUHpcu701F3CP3pCO7+gp0iPDqlH7G7"
    "7xnEiIckOOKvfSoDcycDWY7dgNgVHH5E+JVXs9XPQsvfqDqG6ZGrHhjcXeTmZ0FUgts/ed6GHM"
    "tzD0rPlFvYZvPKJwIDAQAB";

class TestReleaseObserver
    : public device::mojom::SmartCardContextReleaseObserver {
 public:
  mojo::PendingRemote<device::mojom::SmartCardContextReleaseObserver>
  BindNewPipeAndPassRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  void DidRelease(SmartCardResultPtr result) override {
    result_future_.SetValue(std::move(result));
  }

  bool IsReady() const { return result_future_.IsReady(); }

  SmartCardResultPtr Take() { return result_future_.Take(); }

 private:
  mojo::Receiver<device::mojom::SmartCardContextReleaseObserver> receiver_{
      this};
  base::test::TestFuture<SmartCardResultPtr> result_future_;
};
}  // namespace

class SmartCardProviderPrivateApiTest : public ExtensionApiTest {
 public:
  static constexpr char kEstablishContextJs[] =
      R"(
      chrome.smartCardProviderPrivate.onEstablishContextRequested.addListener(
          establishContext);

      function establishContext(requestId) {
        chrome.smartCardProviderPrivate.reportEstablishContextResult(
            requestId, 123, "SUCCESS");
      }
    )";

  static constexpr char kConnectJs[] =
      R"(
      let validHandle = 0;

      chrome.smartCardProviderPrivate.onConnectRequested.addListener(
          connect);

      function connect(requestId, scardContext, reader,
          shareMode, preferredProtocols) {
        if (scardContext != 123
            || validHandle !== 0) {
          chrome.smartCardProviderPrivate.reportGetStatusChangeResult(requestId,
              readerStates, "INVALID_PARAMETER");
          return;
        }
        validHandle = 987;
        chrome.smartCardProviderPrivate.reportConnectResult(requestId,
            validHandle, "T1", "SUCCESS");
      }
    )";

  static constexpr char kTransactionJs[] =
      R"(
      let transactionActive = false;

      chrome.smartCardProviderPrivate.onBeginTransactionRequested.addListener(
          beginTransaction);

      function beginTransaction(requestId, scardHandle) {
        if (scardHandle !== validHandle) {
          chrome.smartCardProviderPrivate.reportPlainResult(requestId,
            "INVALID_PARAMETER");
          return;
        }

        if (transactionActive === true) {
          chrome.smartCardProviderPrivate.reportPlainResult(requestId,
            "SHARING_VIOLATION");
          return;
        }

        transactionActive = true;

        chrome.smartCardProviderPrivate.reportPlainResult(requestId,
          "SUCCESS");
      }

      chrome.smartCardProviderPrivate.onEndTransactionRequested.addListener(
          endTransaction);

      function endTransaction(requestId, scardHandle, disposition) {
        if (scardHandle !== validHandle) {
          chrome.smartCardProviderPrivate.reportPlainResult(requestId,
            "INVALID_PARAMETER");
          chrome.test.notifyFail(`Got EndTransaction on a dead connection.`);
          return;
        }

        if (transactionActive === false) {
          chrome.smartCardProviderPrivate.reportPlainResult(requestId,
            "NOT_TRANSACTED");
          chrome.test.notifyFail(
            `Got EndTransaction without an active transaction.`);
          return;
        }

        transactionActive = false;

        chrome.smartCardProviderPrivate.reportPlainResult(requestId,
          "SUCCESS");

        if (afterEndTransaction) {
          afterEndTransaction(disposition);
        }
      }
    )";

  static constexpr char kArrayEqualsJs[] =
      R"(
      const arrayEquals = (a, b) =>
        a.length === b.length &&
        a.every((v, i) => v === b[i]);
    )";

  template <ConnectorPublicKey PublicKey = ConnectorPublicKey::kStable>
  void LoadFakeProviderExtension(const std::string& background_js) {
    TestExtensionDir test_dir;
    const auto kManifest = base::StringPrintf(
        R"({
             "key": "%s",
             "name": "Fake Smart Card Provider",
             "version": "0.1",
             "manifest_version": 2,
             "background": { "scripts": ["background.js"] },
             "permissions": [ "smartCardProviderPrivate" ]
           })",
        PublicKey == ConnectorPublicKey::kStable ? kStablePublicKey
                                                 : kBetaPublicKey);
    test_dir.WriteManifest(kManifest);
    test_dir.WriteFile(FILE_PATH_LITERAL("background.js"), background_js);
    extension_ = LoadExtension(test_dir.UnpackedPath());
    ASSERT_TRUE(extension_);
  }

  void LoadFakeProviderExtension(
      std::initializer_list<std::string> js_snippets) {
    std::string background_js;
    for (auto& js_snippet : js_snippets) {
      background_js.append(js_snippet);
    }
    LoadFakeProviderExtension(background_js);
  }

  device::mojom::SmartCardCreateContextResultPtr CreateContext() {
    base::test::TestFuture<device::mojom::SmartCardCreateContextResultPtr>
        result_future;

    ProviderAPI().CreateContext(result_future.GetCallback());

    return result_future.Take();
  }

  // Create a context and call GetStatusChange() on it with valid
  // parameters.
  device::mojom::SmartCardStatusChangeResultPtr GetStatusChange() {
    auto context_result = CreateContext();
    EXPECT_TRUE(context_result->is_context());
    mojo::Remote<device::mojom::SmartCardContext> context(
        std::move(context_result->get_context()));

    base::test::TestFuture<device::mojom::SmartCardStatusChangeResultPtr>
        result_future;

    {
      std::vector<device::mojom::SmartCardReaderStateInPtr> states_in;
      {
        auto state_in = device::mojom::SmartCardReaderStateIn::New();
        state_in->reader = "foo";
        state_in->current_state =
            device::mojom::SmartCardReaderStateFlags::New();
        state_in->current_state->unaware = true;
        state_in->current_state->ignore = false;
        states_in.push_back(std::move(state_in));
      }

      context->GetStatusChange(base::Seconds(1), std::move(states_in),
                               result_future.GetCallback());
    }

    return result_future.Take();
  }

  const Extension* extension() const { return extension_; }

  mojo::Remote<device::mojom::SmartCardConnection> CreateConnection(
      device::mojom::SmartCardContext& context) {
    base::test::TestFuture<device::mojom::SmartCardConnectResultPtr>
        result_future;

    auto preferred_protocols = device::mojom::SmartCardProtocols::New();
    preferred_protocols->t1 = true;

    context.Connect("foo-reader", device::mojom::SmartCardShareMode::kShared,
                    std::move(preferred_protocols),
                    result_future.GetCallback());

    device::mojom::SmartCardConnectResultPtr result = result_future.Take();
    if (result->is_error()) {
      ADD_FAILURE() << "Connect failed: " << result->get_error();
      return mojo::Remote<device::mojom::SmartCardConnection>();
    }

    device::mojom::SmartCardConnectSuccessPtr success =
        std::move(result->get_success());

    mojo::Remote<device::mojom::SmartCardConnection> connection(
        std::move(success->connection));
    EXPECT_TRUE(connection.is_connected());
    return connection;
  }

  SmartCardProviderPrivateAPI& ProviderAPI() {
    return SmartCardProviderPrivateAPI::Get(*profile());
  }

  using ContextAndConnection =
      std::tuple<mojo::Remote<device::mojom::SmartCardContext>,
                 mojo::Remote<device::mojom::SmartCardConnection>>;

  ContextAndConnection CreateContextAndConnection() {
    ContextAndConnection result;
    auto context_result = CreateContext();
    if (!context_result->is_context()) {
      ADD_FAILURE() << "Failed to create a smart card context.";
      return ContextAndConnection();
    }
    mojo::Remote<device::mojom::SmartCardContext> context(
        std::move(context_result->get_context()));

    mojo::Remote<device::mojom::SmartCardConnection> connection =
        CreateConnection(*context.get());
    if (!connection.is_bound()) {
      ADD_FAILURE() << "Failed to create a smart card connection,";
      return ContextAndConnection();
    }

    return ContextAndConnection(std::move(context), std::move(connection));
  }

 protected:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitchASCII(switches::kAllowlistedExtensionID,
                                    "jofgjdphhceggjecimellaapdjjadibj");
    ExtensionApiTest::SetUpCommandLine(command_line);
  }

 private:
  raw_ptr<const Extension, DanglingUntriaged> extension_;
  base::test::ScopedFeatureList feature_list_{blink::features::kSmartCard};
};

class EventObserver : public EventRouter::TestObserver {
 public:
  size_t GetEventCount(const std::string& name) const {
    return event_count_.contains(name) ? event_count_.at(name) : 0;
  }
  void WaitForEventCount(const std::string& name, size_t count) {
    if (GetEventCount(name) >= count) {
      return;
    }
    expected_event_name_ = name;
    expected_event_count_ = count;
    run_loop_.Run();
  }

 private:
  void OnWillDispatchEvent(const Event& event) override {
    event_count_[event.event_name]++;
    if (expected_event_name_ == event.event_name &&
        GetEventCount(expected_event_name_) >= expected_event_count_) {
      run_loop_.Quit();
    }
  }
  void OnDidDispatchEventToProcess(const Event& event,
                                   int process_id) override {}

  std::map<std::string, size_t> event_count_;
  std::string expected_event_name_;
  size_t expected_event_count_;
  base::RunLoop run_loop_;
};

class DisconnectObserver {
 public:
  base::RepeatingClosure GetClosure() { return run_loop_.QuitClosure(); }
  void Wait() { run_loop_.Run(); }

 private:
  base::RunLoop run_loop_;
};

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest,
                       EstablishContextNoProvider) {
  EXPECT_THAT(CreateContext(), IsError(SmartCardError::kNoService));
}

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest,
                       EstablishContextManyProviders) {
  const std::string kExtensionCode = R"(
      chrome.smartCardProviderPrivate.onEstablishContextRequested.addListener(
          (requestId) => {
        // The error returned here doesn't matter as long as it's different than
        // NO_SERVICE, as this should never be called
        chrome.smartCardProviderPrivate.reportEstablishContextResult(
            requestId, 0, "INTERNAL_ERROR");
      });
    )";
  // Explicitly load two extension versions with two different keys...
  LoadFakeProviderExtension<ConnectorPublicKey::kStable>(kExtensionCode);
  LoadFakeProviderExtension<ConnectorPublicKey::kBeta>(kExtensionCode);

  // ...and verify that both listeners were registered.
  ASSERT_EQ(EventRouterFactory::GetForBrowserContext(profile())
                ->listeners()
                .GetEventListenersByName(
                    extensions::api::smart_card_provider_private::
                        OnEstablishContextRequested::kEventName)
                .size(),
            2ul);

  // This should return no service despite there being too many services, as
  // this is not a valid state and hence no service here is valid.
  EXPECT_THAT(CreateContext(), IsError(SmartCardError::kNoService));
}

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest,
                       EstablishContextResponseTimeout) {
  ProviderAPI().SetResponseTimeLimitForTesting(base::Seconds(1));

  LoadFakeProviderExtension(R"(
      chrome.smartCardProviderPrivate.onEstablishContextRequested.addListener(
          function(requestId){});
    )");

  EXPECT_THAT(CreateContext(), IsError(SmartCardError::kNoService));
}

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest,
                       EstablishContextResponseTimeoutTwice) {
  ProviderAPI().SetResponseTimeLimitForTesting(base::Seconds(1));

  LoadFakeProviderExtension(R"(
      chrome.smartCardProviderPrivate.onEstablishContextRequested.addListener(
          function(requestId){});
    )");

  EXPECT_THAT(CreateContext(), IsError(SmartCardError::kNoService));
  EXPECT_THAT(CreateContext(), IsError(SmartCardError::kNoService));
}

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest, CreateContext) {
  LoadFakeProviderExtension(kEstablishContextJs);
  auto context_result = CreateContext();
  EXPECT_TRUE(context_result->is_context());
}

namespace {
struct ErrorTestParams {
  const char* result_string;
  device::mojom::SmartCardError expected_error;
};
}  // namespace

class SmartCardProviderPrivateApiErrorTest
    : public SmartCardProviderPrivateApiTest,
      public ::testing::WithParamInterface<ErrorTestParams> {};

// It is not probable that establishContext could return all of those errors.
// However conversion logic is generic and this is the easiest/fastest way to
// test it.
IN_PROC_BROWSER_TEST_P(SmartCardProviderPrivateApiErrorTest,
                       CreateContextFails) {
  const auto& [result_string, expected_error] = GetParam();

  LoadFakeProviderExtension(base::StringPrintf(R"(
      chrome.smartCardProviderPrivate.onEstablishContextRequested.addListener(
          (requestId) => {
        chrome.smartCardProviderPrivate.reportEstablishContextResult(
            requestId, 0, "%s");
      });
    )",
                                               result_string));

  EXPECT_THAT(CreateContext(), IsError(expected_error));
}

INSTANTIATE_TEST_SUITE_P(
    All,
    SmartCardProviderPrivateApiErrorTest,
    ::testing::Values(
        ErrorTestParams{"REMOVED_CARD",
                        device::mojom::SmartCardError::kRemovedCard},
        ErrorTestParams{"RESET_CARD",
                        device::mojom::SmartCardError::kResetCard},
        ErrorTestParams{"UNPOWERED_CARD",
                        device::mojom::SmartCardError::kUnpoweredCard},
        ErrorTestParams{"UNRESPONSIVE_CARD",
                        device::mojom::SmartCardError::kUnresponsiveCard},
        ErrorTestParams{"UNSUPPORTED_CARD",
                        device::mojom::SmartCardError::kUnsupportedCard},
        ErrorTestParams{"READER_UNAVAILABLE",
                        device::mojom::SmartCardError::kReaderUnavailable},
        ErrorTestParams{"SHARING_VIOLATION",
                        device::mojom::SmartCardError::kSharingViolation},
        ErrorTestParams{"NOT_TRANSACTED",
                        device::mojom::SmartCardError::kNotTransacted},
        ErrorTestParams{"NO_SMARTCARD",
                        device::mojom::SmartCardError::kNoSmartcard},
        ErrorTestParams{"PROTO_MISMATCH",
                        device::mojom::SmartCardError::kProtoMismatch},
        ErrorTestParams{"SYSTEM_CANCELLED",
                        device::mojom::SmartCardError::kSystemCancelled},
        ErrorTestParams{"NOT_READY", device::mojom::SmartCardError::kNotReady},
        ErrorTestParams{"CANCELLED", device::mojom::SmartCardError::kCancelled},
        ErrorTestParams{"INSUFFICIENT_BUFFER",
                        device::mojom::SmartCardError::kInsufficientBuffer},
        ErrorTestParams{"INVALID_HANDLE",
                        device::mojom::SmartCardError::kInvalidHandle},
        ErrorTestParams{"INVALID_PARAMETER",
                        device::mojom::SmartCardError::kInvalidParameter},
        ErrorTestParams{"INVALID_VALUE",
                        device::mojom::SmartCardError::kInvalidValue},
        ErrorTestParams{"NO_MEMORY", device::mojom::SmartCardError::kNoMemory},
        ErrorTestParams{"TIMEOUT", device::mojom::SmartCardError::kTimeout},
        ErrorTestParams{"UNKNOWN_READER",
                        device::mojom::SmartCardError::kUnknownReader},
        ErrorTestParams{"UNSUPPORTED_FEATURE",
                        device::mojom::SmartCardError::kUnsupportedFeature},
        ErrorTestParams{"NO_READERS_AVAILABLE",
                        device::mojom::SmartCardError::kNoReadersAvailable},
        ErrorTestParams{"SERVICE_STOPPED",
                        device::mojom::SmartCardError::kServiceStopped},
        ErrorTestParams{"NO_SERVICE",
                        device::mojom::SmartCardError::kNoService},
        ErrorTestParams{"COMM_ERROR",
                        device::mojom::SmartCardError::kCommError},
        ErrorTestParams{"INTERNAL_ERROR",
                        device::mojom::SmartCardError::kInternalError},
        ErrorTestParams{"UNKNOWN_CARD",
                        device::mojom::SmartCardError::kUnknownCard},
        ErrorTestParams{"SERVER_TOO_BUSY",
                        device::mojom::SmartCardError::kServerTooBusy},
        ErrorTestParams{"UNEXPECTED",
                        device::mojom::SmartCardError::kUnexpected},
        ErrorTestParams{"SHUTDOWN", device::mojom::SmartCardError::kShutdown},
        ErrorTestParams{"UNKNOWN", device::mojom::SmartCardError::kUnknown}));

// Tests that smartCardProviderPrivate.onReleaseContextRequested is emitted
// when a device::mojom::SmartCardContext is disconnected from its remote
// endpoint.
IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest,
                       ContextMojoDisconnection) {
  LoadFakeProviderExtension(R"(
      let establishedContext = 0;
      let establishContextCalled = false;

      chrome.smartCardProviderPrivate.onEstablishContextRequested.addListener(
          establishContext);

      function establishContext(requestId) {
        if (establishContextCalled) {
          chrome.test.fail("EstablishContext called more than once");
          chrome.smartCardProviderPrivate.reportEstablishContextResult(
              requestId, establishedContext, "INTERNAL_ERROR");
          return;
        }

        establishContextCalled = true;
        establishedContext = 123;
        chrome.smartCardProviderPrivate.reportEstablishContextResult(
            requestId, establishedContext, "SUCCESS");
      }

      chrome.smartCardProviderPrivate.onReleaseContextRequested.addListener(
          releaseContext);

      function releaseContext(requestId, scardContext) {
        if (scardContext != establishedContext || scardContext === 0) {
          chrome.smartCardProviderPrivate.reportReleaseContextResult(requestId,
              "INVALID_PARAMETER");
          return;
        }

        establishedContext = 0;

        chrome.smartCardProviderPrivate.reportReleaseContextResult(
            requestId, "SUCCESS");

        chrome.test.notifyPass();
      }
    )");

  ResultCatcher result_catcher;
  {
    auto context_result = CreateContext();
    ASSERT_TRUE(context_result->is_context());
    mojo::Remote<device::mojom::SmartCardContext> context(
        std::move(context_result->get_context()));
  }
  ASSERT_TRUE(result_catcher.GetNextResult()) << result_catcher.message();
}

// A context whose pipe closes while no provider listens for its release is
// forgotten, so the provider can hand out the same scard_context again.
IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest,
                       ContextMojoDisconnectionNoProvider) {
  LoadFakeProviderExtension(kEstablishContextJs);

  DisconnectObserver disconnect_observer;
  ProviderAPI().SetDisconnectObserverForTesting(
      disconnect_observer.GetClosure());

  {
    auto context_result = CreateContext();
    ASSERT_TRUE(context_result->is_context());
    mojo::Remote<device::mojom::SmartCardContext> context(
        std::move(context_result->get_context()));
  }
  disconnect_observer.Wait();

  EXPECT_TRUE(CreateContext()->is_context());

  ProviderAPI().SetDisconnectObserverForTesting(base::RepeatingClosure());
}

// A context whose pipe closes is released without first ending its transactions
// or disconnecting its connections in the provider.
IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest,
                       ContextMojoDisconnectionWithActiveTransaction) {
  LoadFakeProviderExtension({kEstablishContextJs, kConnectJs, kTransactionJs,
                             R"(
      function afterEndTransaction(disposition) {}

      chrome.smartCardProviderPrivate.onDisconnectRequested.addListener(
          function(requestId, scardHandle, disposition) {
        chrome.smartCardProviderPrivate.reportPlainResult(
            requestId, "SUCCESS");
      });

      chrome.smartCardProviderPrivate.onReleaseContextRequested.addListener(
          function(requestId, scardContext) {
        chrome.smartCardProviderPrivate.reportReleaseContextResult(
            requestId, "SUCCESS");
        chrome.test.notifyPass();
      });
    )"});

  EventObserver event_observer;
  EventRouter* event_router =
      EventRouterFactory::GetForBrowserContext(profile());
  event_router->AddObserverForTesting(&event_observer);

  auto [context, connection] = CreateContextAndConnection();
  ASSERT_TRUE(connection.is_bound());

  base::test::TestFuture<device::mojom::SmartCardTransactionResultPtr>
      begin_future;
  connection->BeginTransaction(begin_future.GetCallback());
  auto begin_result = begin_future.Take();
  ASSERT_TRUE(begin_result->is_transaction());
  mojo::AssociatedRemote<device::mojom::SmartCardTransaction> transaction(
      std::move(begin_result->get_transaction()));

  ResultCatcher result_catcher;
  context.reset();
  ASSERT_TRUE(result_catcher.GetNextResult()) << result_catcher.message();

  connection.FlushForTesting();
  EXPECT_FALSE(connection.is_connected());
  EXPECT_FALSE(transaction.is_connected());

  EXPECT_EQ(event_observer.GetEventCount(
                scard_api::OnReleaseContextRequested::kEventName),
            1u);
  EXPECT_EQ(event_observer.GetEventCount(
                scard_api::OnEndTransactionRequested::kEventName),
            0u);
  EXPECT_EQ(event_observer.GetEventCount(
                scard_api::OnDisconnectRequested::kEventName),
            0u);

  event_router->RemoveObserverForTesting(&event_observer);
}

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest, Release) {
  LoadFakeProviderExtension({kEstablishContextJs, R"(
      let letReleaseProceed;
      let releaseCanProceed = new Promise(function(resolve) {
        letReleaseProceed = resolve;
      });

      chrome.smartCardProviderPrivate.onReleaseContextRequested.addListener(
          async function(requestId, scardContext) {
        if (scardContext !== 123) {
          chrome.smartCardProviderPrivate.reportReleaseContextResult(
              requestId, "INVALID_PARAMETER");
          return;
        }
        await releaseCanProceed;
        chrome.smartCardProviderPrivate.reportReleaseContextResult(
            requestId, "SUCCESS");
      });
    )"});

  EventObserver event_observer;
  EventRouter* event_router =
      EventRouterFactory::GetForBrowserContext(profile());
  event_router->AddObserverForTesting(&event_observer);

  auto context_result = CreateContext();
  ASSERT_TRUE(context_result->is_context());
  mojo::Remote<device::mojom::SmartCardContext> context(
      std::move(context_result->get_context()));

  TestReleaseObserver release_observer;
  context->Release(release_observer.BindNewPipeAndPassRemote());

  event_observer.WaitForEventCount(
      scard_api::OnReleaseContextRequested::kEventName, 1u);
  EXPECT_FALSE(release_observer.IsReady());
  // The provider closes the context's pipe immediately on Release(), without
  // dispatching a second onReleaseContextRequested event.
  EXPECT_TRUE(base::test::RunUntil([&]() { return !context.is_connected(); }));

  base::Value script_result = BackgroundScriptExecutor::ExecuteScript(
      profile(), extension()->id(),
      "letReleaseProceed(); chrome.test.sendScriptResult('ok');",
      BackgroundScriptExecutor::ResultCapture::kSendScriptResult);
  ASSERT_EQ(script_result, "ok");

  SmartCardResultPtr result = release_observer.Take();
  EXPECT_TRUE(result->is_success());

  EXPECT_EQ(event_observer.GetEventCount(
                scard_api::OnReleaseContextRequested::kEventName),
            1u);

  event_router->RemoveObserverForTesting(&event_observer);
}

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest, ReleaseError) {
  LoadFakeProviderExtension({kEstablishContextJs, R"(
      chrome.smartCardProviderPrivate.onReleaseContextRequested.addListener(
          function(requestId, scardContext) {
        chrome.smartCardProviderPrivate.reportReleaseContextResult(
            requestId, "INTERNAL_ERROR");
      });
    )"});

  EventObserver event_observer;
  EventRouter* event_router =
      EventRouterFactory::GetForBrowserContext(profile());
  event_router->AddObserverForTesting(&event_observer);

  auto context_result = CreateContext();
  ASSERT_TRUE(context_result->is_context());
  mojo::Remote<device::mojom::SmartCardContext> context(
      std::move(context_result->get_context()));

  TestReleaseObserver release_observer;
  context->Release(release_observer.BindNewPipeAndPassRemote());

  EXPECT_THAT(release_observer.Take(), IsError(SmartCardError::kInternalError));

  // The provider closes the context's pipe even though releasing failed.
  EXPECT_TRUE(base::test::RunUntil([&]() { return !context.is_connected(); }));
  EXPECT_EQ(event_observer.GetEventCount(
                scard_api::OnReleaseContextRequested::kEventName),
            1u);

  event_router->RemoveObserverForTesting(&event_observer);
}

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest, ReleaseNoProvider) {
  LoadFakeProviderExtension(kEstablishContextJs);

  auto context_result = CreateContext();
  ASSERT_TRUE(context_result->is_context());
  mojo::Remote<device::mojom::SmartCardContext> context(
      std::move(context_result->get_context()));

  TestReleaseObserver release_observer;
  context->Release(release_observer.BindNewPipeAndPassRemote());

  EXPECT_THAT(release_observer.Take(), IsError(SmartCardError::kNoService));

  // The context is forgotten, so the provider can hand out the same
  // scard_context again.
  EXPECT_TRUE(CreateContext()->is_context());
}

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest,
                       ReleaseResponseTimeout) {
  ProviderAPI().SetResponseTimeLimitForTesting(base::Seconds(1));

  LoadFakeProviderExtension({kEstablishContextJs, R"(
      chrome.smartCardProviderPrivate.onReleaseContextRequested.addListener(
          function(requestId, scardContext) {});
    )"});

  auto context_result = CreateContext();
  ASSERT_TRUE(context_result->is_context());
  mojo::Remote<device::mojom::SmartCardContext> context(
      std::move(context_result->get_context()));

  TestReleaseObserver release_observer;
  context->Release(release_observer.BindNewPipeAndPassRemote());

  EXPECT_THAT(release_observer.Take(), IsError(SmartCardError::kNoService));
}

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest,
                       ReleaseObserverDroppedInFlight) {
  LoadFakeProviderExtension({kEstablishContextJs, R"(
      let letReleaseProceed;
      let releaseCanProceed = new Promise(function(resolve) {
        letReleaseProceed = resolve;
      });

      chrome.smartCardProviderPrivate.onReleaseContextRequested.addListener(
          async function(requestId, scardContext) {
        await releaseCanProceed;
        chrome.smartCardProviderPrivate.reportReleaseContextResult(
            requestId, "SUCCESS");
        chrome.test.notifyPass();
      });
    )"});

  EventObserver event_observer;
  EventRouter* event_router =
      EventRouterFactory::GetForBrowserContext(profile());
  event_router->AddObserverForTesting(&event_observer);

  auto context_result = CreateContext();
  ASSERT_TRUE(context_result->is_context());
  mojo::Remote<device::mojom::SmartCardContext> context(
      std::move(context_result->get_context()));

  std::optional<TestReleaseObserver> release_observer;
  release_observer.emplace();
  context->Release(release_observer->BindNewPipeAndPassRemote());

  event_observer.WaitForEventCount(
      scard_api::OnReleaseContextRequested::kEventName, 1u);
  EXPECT_TRUE(base::test::RunUntil([&]() { return !context.is_connected(); }));

  // Drop the observer pipe while onReleaseContextRequested is still in flight.
  release_observer.reset();

  ResultCatcher result_catcher;
  BackgroundScriptExecutor::ExecuteScriptAsync(profile(), extension()->id(),
                                               "letReleaseProceed();");
  ASSERT_TRUE(result_catcher.GetNextResult()) << result_catcher.message();

  EXPECT_EQ(event_observer.GetEventCount(
                scard_api::OnReleaseContextRequested::kEventName),
            1u);
  // The context is forgotten, so the provider can hand out the same
  // scard_context again.
  EXPECT_TRUE(CreateContext()->is_context());

  event_router->RemoveObserverForTesting(&event_observer);
}

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest,
                       ReleaseClosesConnectionsAndTransactions) {
  LoadFakeProviderExtension({kEstablishContextJs, kConnectJs, kTransactionJs,
                             R"js(
      function afterEndTransaction(disposition) {}

      chrome.smartCardProviderPrivate.onDisconnectRequested.addListener(
          function(requestId, scardHandle, disposition) {
        chrome.smartCardProviderPrivate.reportPlainResult(
            requestId, "SUCCESS");
      });

      chrome.smartCardProviderPrivate.onReleaseContextRequested.addListener(
          function(requestId, scardContext) {
        if (scardContext !== 123) {
          chrome.smartCardProviderPrivate.reportReleaseContextResult(
              requestId, "INVALID_PARAMETER");
          return;
        }
        chrome.smartCardProviderPrivate.reportReleaseContextResult(
            requestId, "SUCCESS");
      });
    )js"});

  EventObserver event_observer;
  EventRouter* event_router =
      EventRouterFactory::GetForBrowserContext(profile());
  event_router->AddObserverForTesting(&event_observer);

  auto [context, connection] = CreateContextAndConnection();
  ASSERT_TRUE(connection.is_bound());

  base::test::TestFuture<device::mojom::SmartCardTransactionResultPtr>
      begin_future;
  connection->BeginTransaction(begin_future.GetCallback());
  auto begin_result = begin_future.Take();
  ASSERT_TRUE(begin_result->is_transaction());
  mojo::AssociatedRemote<device::mojom::SmartCardTransaction> transaction(
      std::move(begin_result->get_transaction()));
  EXPECT_TRUE(transaction.is_connected());

  TestReleaseObserver release_observer;
  context->Release(release_observer.BindNewPipeAndPassRemote());
  ASSERT_TRUE(release_observer.Take()->is_success());

  EXPECT_TRUE(
      base::test::RunUntil([&]() { return !connection.is_connected(); }));
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return !transaction.is_connected(); }));

  EXPECT_EQ(event_observer.GetEventCount(
                scard_api::OnDisconnectRequested::kEventName),
            0u);
  EXPECT_EQ(event_observer.GetEventCount(
                scard_api::OnEndTransactionRequested::kEventName),
            0u);

  event_router->RemoveObserverForTesting(&event_observer);
}

// Release() also closes a connection established by a Connect() request that
// was in flight when Release() was called.
IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest,
                       ReleaseClosesConnectionOfEarlierConnect) {
  LoadFakeProviderExtension({kEstablishContextJs, R"(
      let letConnectProceed;
      let connectCanProceed = new Promise(function(resolve) {
        letConnectProceed = resolve;
      });

      chrome.smartCardProviderPrivate.onConnectRequested.addListener(
          async function(requestId, scardContext, reader, shareMode,
              preferredProtocols) {
        await connectCanProceed;
        chrome.smartCardProviderPrivate.reportConnectResult(
            requestId, 987, "T1", "SUCCESS");
      });

      chrome.smartCardProviderPrivate.onDisconnectRequested.addListener(
          function(requestId, scardHandle, disposition) {
        chrome.smartCardProviderPrivate.reportPlainResult(
            requestId, "SUCCESS");
      });

      chrome.smartCardProviderPrivate.onReleaseContextRequested.addListener(
          function(requestId, scardContext) {
        chrome.smartCardProviderPrivate.reportReleaseContextResult(
            requestId, "SUCCESS");
      });
    )"});

  EventObserver event_observer;
  EventRouter* event_router =
      EventRouterFactory::GetForBrowserContext(profile());
  event_router->AddObserverForTesting(&event_observer);

  auto context_result = CreateContext();
  ASSERT_TRUE(context_result->is_context());
  mojo::Remote<device::mojom::SmartCardContext> context(
      std::move(context_result->get_context()));

  auto preferred_protocols = device::mojom::SmartCardProtocols::New();
  preferred_protocols->t1 = true;
  context->Connect("foo-reader", device::mojom::SmartCardShareMode::kShared,
                   std::move(preferred_protocols), base::DoNothing());
  event_observer.WaitForEventCount(scard_api::OnConnectRequested::kEventName,
                                   1u);

  // Release() closes the context pipe immediately, while waiting for the
  // in-flight Connect() request to finish before releasing the context.
  TestReleaseObserver release_observer;
  context->Release(release_observer.BindNewPipeAndPassRemote());
  EXPECT_TRUE(base::test::RunUntil([&]() { return !context.is_connected(); }));
  EXPECT_EQ(event_observer.GetEventCount(
                scard_api::OnReleaseContextRequested::kEventName),
            0u);

  // The Connect() reply, and the connection remote in it, is dropped because
  // the context pipe is closed. The release removes the connection's receiver,
  // so the provider API never sees that remote's disconnect.
  bool connection_disconnected = false;
  ProviderAPI().SetDisconnectObserverForTesting(base::BindLambdaForTesting(
      [&connection_disconnected] { connection_disconnected = true; }));

  base::Value script_result = BackgroundScriptExecutor::ExecuteScript(
      profile(), extension()->id(),
      "letConnectProceed(); chrome.test.sendScriptResult('ok');",
      BackgroundScriptExecutor::ResultCapture::kSendScriptResult);
  ASSERT_EQ(script_result, "ok");

  EXPECT_TRUE(release_observer.Take()->is_success());
  // A connection receiver that the release left in place is removed only when
  // its disconnect is handled, which also posts the disconnect observer.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return ProviderAPI().GetConnectionReceiverCountForTesting() == 0u;
  }));
  // Runs tasks posted before this one, including the disconnect observer.
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
  EXPECT_FALSE(connection_disconnected);
  ProviderAPI().SetDisconnectObserverForTesting(base::RepeatingClosure());

  EXPECT_EQ(event_observer.GetEventCount(
                scard_api::OnReleaseContextRequested::kEventName),
            1u);
  EXPECT_EQ(event_observer.GetEventCount(
                scard_api::OnDisconnectRequested::kEventName),
            0u);
  EXPECT_TRUE(CreateContext()->is_context());

  event_router->RemoveObserverForTesting(&event_observer);
}

// Release() closes the context pipe immediately, so any pipelined calls
// afterwards are dropped while the release carries on.
IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest, CallAfterRelease) {
  LoadFakeProviderExtension({kEstablishContextJs, R"(
      let letReleaseProceed;
      let releaseCanProceed = new Promise(function(resolve) {
        letReleaseProceed = resolve;
      });

      chrome.smartCardProviderPrivate.onListReadersRequested.addListener(
          function(requestId, scardContext) {
        chrome.smartCardProviderPrivate.reportListReadersResult(
            requestId, [], "SUCCESS");
      });

      chrome.smartCardProviderPrivate.onReleaseContextRequested.addListener(
          async function(requestId, scardContext) {
        await releaseCanProceed;
        chrome.smartCardProviderPrivate.reportReleaseContextResult(
            requestId, "SUCCESS");
        chrome.test.notifyPass();
      });
    )"});

  EventObserver event_observer;
  EventRouter* event_router =
      EventRouterFactory::GetForBrowserContext(profile());
  event_router->AddObserverForTesting(&event_observer);

  auto context_result = CreateContext();
  ASSERT_TRUE(context_result->is_context());
  mojo::Remote<device::mojom::SmartCardContext> context(
      std::move(context_result->get_context()));

  TestReleaseObserver release_observer;
  context->Release(release_observer.BindNewPipeAndPassRemote());
  context->ListReaders(base::DoNothing());
  EXPECT_TRUE(base::test::RunUntil([&]() { return !context.is_connected(); }));
  EXPECT_EQ(event_observer.GetEventCount(
                scard_api::OnListReadersRequested::kEventName),
            0u);

  ResultCatcher result_catcher;
  BackgroundScriptExecutor::ExecuteScriptAsync(profile(), extension()->id(),
                                               "letReleaseProceed();");
  ASSERT_TRUE(result_catcher.GetNextResult()) << result_catcher.message();
  EXPECT_TRUE(release_observer.Take()->is_success());

  // The context is forgotten, so the provider can hand out the same
  // scard_context again.
  EXPECT_TRUE(CreateContext()->is_context());

  event_router->RemoveObserverForTesting(&event_observer);
}

// If a queued request fails with kNoService because the provider unloaded
// while an earlier request was in flight, the queue continues draining so a
// queued Release() is not stranded.
IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest,
                       QueuedReleaseCompletesWhenProviderUnloads) {
  LoadFakeProviderExtension({kEstablishContextJs, R"(
      let pendingListReadersRequestId = null;

      function listReaders(requestId, scardContext) {
        pendingListReadersRequestId = requestId;
        chrome.test.notifyPass();
      }

      function releaseContext(requestId, scardContext) {
        chrome.smartCardProviderPrivate.reportReleaseContextResult(
            requestId, "SUCCESS");
      }

      chrome.smartCardProviderPrivate.onListReadersRequested.addListener(
          listReaders);
      chrome.smartCardProviderPrivate.onReleaseContextRequested.addListener(
          releaseContext);

      function removeListeners() {
        chrome.smartCardProviderPrivate.onListReadersRequested.removeListener(
            listReaders);
        chrome.smartCardProviderPrivate.onReleaseContextRequested
            .removeListener(releaseContext);
      }

      function finishFirstListReaders() {
        chrome.smartCardProviderPrivate.reportListReadersResult(
            pendingListReadersRequestId, ["foo"], "SUCCESS");
      }
    )"});

  auto context_result = CreateContext();
  ASSERT_TRUE(context_result->is_context());
  mojo::Remote<device::mojom::SmartCardContext> context(
      std::move(context_result->get_context()));

  {
    ResultCatcher result_catcher;
    context->ListReaders(base::DoNothing());
    ASSERT_TRUE(result_catcher.GetNextResult()) << result_catcher.message();
  }

  // Queue a second ListReaders() and a Release() behind the in-flight request.
  context->ListReaders(base::DoNothing());

  TestReleaseObserver release_observer;
  context->Release(release_observer.BindNewPipeAndPassRemote());
  EXPECT_TRUE(base::test::RunUntil([&]() { return !context.is_connected(); }));

  // Remove the provider listeners before completing the first request.
  BackgroundScriptExecutor::ExecuteScriptAsync(profile(), extension()->id(),
                                               "removeListeners();");
  EventRouter* event_router =
      EventRouterFactory::GetForBrowserContext(profile());
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return event_router->listeners()
               .GetEventListenersByName(
                   scard_api::OnListReadersRequested::kEventName)
               .empty() &&
           event_router->listeners()
               .GetEventListenersByName(
                   scard_api::OnReleaseContextRequested::kEventName)
               .empty();
  }));

  BackgroundScriptExecutor::ExecuteScriptAsync(profile(), extension()->id(),
                                               "finishFirstListReaders();");

  EXPECT_THAT(release_observer.Take(), IsError(SmartCardError::kNoService));

  // The context is forgotten, so the provider can hand out the same
  // scard_context again.
  EXPECT_TRUE(CreateContext()->is_context());
}

// If queued requests fail with kNoService because no listener handles that
// event, their callbacks receive kNoService and subsequent queued requests on
// the same context still run.
IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest,
                       QueuedRequestAfterNoServiceStillRuns) {
  LoadFakeProviderExtension({kEstablishContextJs, kConnectJs, R"(
      let pendingListReadersRequestId = null;

      chrome.smartCardProviderPrivate.onListReadersRequested.addListener(
          function(requestId, scardContext) {
            if (pendingListReadersRequestId === null) {
              pendingListReadersRequestId = requestId;
              chrome.test.notifyPass();
              return;
            }
            chrome.smartCardProviderPrivate.reportListReadersResult(
                requestId, ["bar"], "SUCCESS");
          });

      function finishFirstListReaders() {
        chrome.smartCardProviderPrivate.reportListReadersResult(
            pendingListReadersRequestId, ["foo"], "SUCCESS");
      }
    )"});

  auto [context, connection] = CreateContextAndConnection();
  ASSERT_TRUE(connection.is_bound());

  base::test::TestFuture<device::mojom::SmartCardListReadersResultPtr>
      first_list_future;
  {
    ResultCatcher result_catcher;
    context->ListReaders(first_list_future.GetCallback());
    ASSERT_TRUE(result_catcher.GetNextResult()) << result_catcher.message();
  }

  // Queue several Status() calls (which have no provider listener) followed by
  // a second ListReaders() behind the in-flight request.
  std::array<base::test::TestFuture<device::mojom::SmartCardStatusResultPtr>, 3>
      status_futures;
  for (auto& status_future : status_futures) {
    connection->Status(status_future.GetCallback());
  }
  connection.FlushForTesting();

  base::test::TestFuture<device::mojom::SmartCardListReadersResultPtr>
      second_list_future;
  context->ListReaders(second_list_future.GetCallback());
  context.FlushForTesting();

  BackgroundScriptExecutor::ExecuteScriptAsync(profile(), extension()->id(),
                                               "finishFirstListReaders();");

  auto first_result = first_list_future.Take();
  ASSERT_TRUE(first_result->is_readers());
  EXPECT_THAT(first_result->get_readers(), ElementsAre("foo"));
  for (auto& status_future : status_futures) {
    EXPECT_THAT(status_future.Take(), IsError(SmartCardError::kNoService));
  }
  auto second_result = second_list_future.Take();
  ASSERT_TRUE(second_result->is_readers());
  EXPECT_THAT(second_result->get_readers(), ElementsAre("bar"));
}

// If we receive an scard_context from an unknown request, we should release it
// automatically to avoid "leaking" it in the provider side.
IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest,
                       EstablishContextUnknown) {
  LoadFakeProviderExtension(R"(
      // An scard context that SmartCardProviderPrivateAPI did not ask for.
      let unwantedScardContext = 333;

      chrome.smartCardProviderPrivate.onReleaseContextRequested.addListener(
          releaseContext);

      function releaseContext(requestId, scardContext) {
        if (scardContext !== unwantedScardContext) {
          chrome.smartCardProviderPrivate.reportReleaseContextResult(requestId,
              "INVALID_PARAMETER");
          return;
        }
        chrome.smartCardProviderPrivate.reportReleaseContextResult(requestId,
            "SUCCESS");
        chrome.test.notifyPass();
      }

        function reportUnknownEstablishContext() {
          // Some arbitrary request id that SmartCardProviderPrivateAPI did
          // not generate.
          let unknownRequestId = 222;
          chrome.smartCardProviderPrivate.reportEstablishContextResult(
            unknownRequestId, unwantedScardContext, "SUCCESS");
        };
    )");
  ResultCatcher result_catcher;
  BackgroundScriptExecutor::ExecuteScriptAsync(
      profile(), extension()->id(), "reportUnknownEstablishContext();");
  ASSERT_TRUE(result_catcher.GetNextResult()) << result_catcher.message();
}

// In case the provider reports a successful EstablishContext request
// but gives an invalid scard_context value for it, the browser should
// consider the request as failed, ignoring this scard_context.
IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest,
                       EstablishContextInvalid) {
  LoadFakeProviderExtension(R"(
      chrome.smartCardProviderPrivate.onEstablishContextRequested.addListener(
          establishContext);

      function establishContext(requestId) {
        let invalidScardContext = 0;
        chrome.smartCardProviderPrivate.reportEstablishContextResult(
            requestId, invalidScardContext, "SUCCESS");
      }
    )");

  EXPECT_THAT(CreateContext(), IsError(SmartCardError::kInternalError));
}

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest, ListReaders) {
  LoadFakeProviderExtension({kEstablishContextJs,
                             R"(
      chrome.smartCardProviderPrivate.onListReadersRequested.addListener(
          listReaders);

      function listReaders(requestId, scardContext) {
        if (scardContext != 123) {
          chrome.smartCardProviderPrivate.reportListReadersResult(requestId,
              readerStates, "INVALID_PARAMETER");
          return;
        }

        let readers = ["foo", "bar"];

        chrome.smartCardProviderPrivate.reportListReadersResult(requestId,
            readers, "SUCCESS");
      }
    )"});

  auto context_result = CreateContext();
  ASSERT_TRUE(context_result->is_context());
  mojo::Remote<device::mojom::SmartCardContext> context(
      std::move(context_result->get_context()));

  base::test::TestFuture<device::mojom::SmartCardListReadersResultPtr>
      result_future;

  context->ListReaders(result_future.GetCallback());

  device::mojom::SmartCardListReadersResultPtr result = result_future.Take();
  ASSERT_TRUE(result->is_readers());

  std::vector<std::string>& readers = result->get_readers();

  EXPECT_THAT(readers, ElementsAre("foo", "bar"));
}

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest, ListReadersNoProvider) {
  LoadFakeProviderExtension(kEstablishContextJs);

  auto context_result = CreateContext();
  ASSERT_TRUE(context_result->is_context());
  mojo::Remote<device::mojom::SmartCardContext> context(
      std::move(context_result->get_context()));

  base::test::TestFuture<device::mojom::SmartCardListReadersResultPtr>
      result_future;

  context->ListReaders(result_future.GetCallback());

  EXPECT_THAT(result_future.Take(), IsError(SmartCardError::kNoService));
}

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest,
                       ListReadersResponseTimeout) {
  ProviderAPI().SetResponseTimeLimitForTesting(base::Seconds(1));

  LoadFakeProviderExtension({kEstablishContextJs,
                             R"(
      chrome.smartCardProviderPrivate.onListReadersRequested.addListener(
          function(requestId, scardContext){});
    )"});

  auto context_result = CreateContext();
  ASSERT_TRUE(context_result->is_context());
  mojo::Remote<device::mojom::SmartCardContext> context(
      std::move(context_result->get_context()));

  base::test::TestFuture<device::mojom::SmartCardListReadersResultPtr>
      result_future;

  context->ListReaders(result_future.GetCallback());

  EXPECT_THAT(result_future.Take(), IsError(SmartCardError::kNoService));
}

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest, GetStatusChange) {
  LoadFakeProviderExtension({kEstablishContextJs,
                             R"(
      chrome.smartCardProviderPrivate.onGetStatusChangeRequested.addListener(
          getStatusChange);

      function getStatusChange(requestId, scardContext, timeout,
                               readerStatesIn) {
        let readerStates = [];

        if (scardContext != 123 || timeout.milliseconds !== 1000) {
          chrome.smartCardProviderPrivate.reportGetStatusChangeResult(requestId,
              readerStates, "INVALID_PARAMETER");
          return;
        }

        for (const stateIn of readerStatesIn) {
          let state = {};
          state.reader = stateIn.reader;
          state.eventState = {"present": true};
          // Just so that the test code can also check that
          // currentCount was correctly sent.
          state.eventCount = stateIn.currentCount + 1;
          state.atr = new Uint8Array([1,2,3,4,5]);
          readerStates.push(state);
        }

        chrome.smartCardProviderPrivate.reportGetStatusChangeResult(requestId,
            readerStates, "SUCCESS");
      }
    )"});

  auto context_result = CreateContext();
  ASSERT_TRUE(context_result->is_context());
  mojo::Remote<device::mojom::SmartCardContext> context(
      std::move(context_result->get_context()));

  base::test::TestFuture<device::mojom::SmartCardStatusChangeResultPtr>
      result_future;

  {
    std::vector<device::mojom::SmartCardReaderStateInPtr> states_in;
    {
      auto state_in = device::mojom::SmartCardReaderStateIn::New();
      state_in->reader = "foo";
      state_in->current_state = device::mojom::SmartCardReaderStateFlags::New();
      state_in->current_state->unaware = true;
      state_in->current_state->ignore = false;
      state_in->current_count = 9u;
      states_in.push_back(std::move(state_in));
    }

    context->GetStatusChange(base::Seconds(1), std::move(states_in),
                             result_future.GetCallback());
  }

  device::mojom::SmartCardStatusChangeResultPtr result = result_future.Take();
  ASSERT_TRUE(result->is_reader_states());

  std::vector<device::mojom::SmartCardReaderStateOutPtr>& states_out =
      result->get_reader_states();

  ASSERT_EQ(states_out.size(), size_t(1));
  auto& state_out = states_out.at(0);
  EXPECT_EQ(state_out->reader, "foo");
  EXPECT_FALSE(state_out->event_state->unaware);
  EXPECT_TRUE(state_out->event_state->present);
  EXPECT_EQ(state_out->event_count, 10u);
  EXPECT_EQ(state_out->answer_to_reset, std::vector<uint8_t>({1, 2, 3, 4, 5}));
}

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest,
                       GetStatusChangeNoProvider) {
  LoadFakeProviderExtension(kEstablishContextJs);

  EXPECT_THAT(GetStatusChange(), IsError(SmartCardError::kNoService));
}

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest,
                       GetStatusChangeResponseTimeout) {
  ProviderAPI().SetResponseTimeLimitForTesting(base::Seconds(1));

  LoadFakeProviderExtension({kEstablishContextJs,
                             R"(
    chrome.smartCardProviderPrivate.onGetStatusChangeRequested.addListener(
        function (requestId, scardContext, timeout, readerStatesIn) {});
  )"});

  EXPECT_THAT(GetStatusChange(), IsError(SmartCardError::kNoService));
}

namespace {
struct ConnectionParams {
  std::string share_mode;
  device::mojom::SmartCardShareMode share_mode_enum;
  std::string protocol;
  device::mojom::SmartCardProtocol protocol_enum;
  bool preferred_protocols_t0;
  bool preferred_protocols_t1;
  bool preferred_protocols_raw;
};
}  // namespace

class SmartCardProviderPrivateApiConnectionTest
    : public SmartCardProviderPrivateApiTest,
      public ::testing::WithParamInterface<ConnectionParams> {};

IN_PROC_BROWSER_TEST_P(SmartCardProviderPrivateApiConnectionTest, Connect) {
  const auto& [share_mode, share_mode_enum, protocol, protocol_enum,
               preferred_protocols_t0, preferred_protocols_t1,
               preferred_protocols_raw] = GetParam();
  LoadFakeProviderExtension(
      {kEstablishContextJs,
       base::StringPrintf(R"(
      chrome.smartCardProviderPrivate.onConnectRequested.addListener(
          connect);

      function connect(requestId, scardContext, reader,
          shareMode, preferredProtocols) {
        if (scardContext != 123
            || reader !== "foo-reader"
            || shareMode !== "%s"
            || preferredProtocols.t0 !== %v
            || preferredProtocols.t1 !== %v
            || preferredProtocols.raw !== %v) {
          chrome.smartCardProviderPrivate.reportGetStatusChangeResult(requestId,
              readerStates, "INVALID_PARAMETER");
          return;
        }

        chrome.smartCardProviderPrivate.reportConnectResult(requestId, 987,
            "%s", "SUCCESS");
      }
    )",
                          share_mode, preferred_protocols_t0,
                          preferred_protocols_t1, preferred_protocols_raw,
                          protocol)});

  auto context_result = CreateContext();
  ASSERT_TRUE(context_result->is_context());
  mojo::Remote<device::mojom::SmartCardContext> context(
      std::move(context_result->get_context()));

  base::test::TestFuture<device::mojom::SmartCardConnectResultPtr>
      result_future;

  auto preferred_protocols = device::mojom::SmartCardProtocols::New();
  preferred_protocols->t0 = preferred_protocols_t0;
  preferred_protocols->t1 = preferred_protocols_t1;
  preferred_protocols->raw = preferred_protocols_raw;

  context->Connect("foo-reader", share_mode_enum,
                   std::move(preferred_protocols), result_future.GetCallback());

  device::mojom::SmartCardConnectResultPtr result = result_future.Take();
  ASSERT_TRUE(result->is_success());

  device::mojom::SmartCardConnectSuccessPtr success =
      std::move(result->get_success());
  EXPECT_EQ(success->active_protocol, protocol_enum);

  mojo::Remote<device::mojom::SmartCardConnection> connection(
      std::move(success->connection));
  EXPECT_TRUE(connection.is_connected());
}

INSTANTIATE_TEST_SUITE_P(
    All,
    SmartCardProviderPrivateApiConnectionTest,
    ::testing::Values(
        ConnectionParams{"SHARED", device::mojom::SmartCardShareMode::kShared,
                         "T0", device::mojom::SmartCardProtocol::kT0,
                         /*preferred_protocols_t0=*/true,
                         /*preferred_protocols_t1=*/false,
                         /*preferred_protocols_raw=*/false},
        ConnectionParams{"SHARED", device::mojom::SmartCardShareMode::kShared,
                         "T1", device::mojom::SmartCardProtocol::kT1,
                         /*preferred_protocols_t0=*/false,
                         /*preferred_protocols_t1=*/true,
                         /*preferred_protocols_raw=*/false},
        ConnectionParams{"SHARED", device::mojom::SmartCardShareMode::kShared,
                         "RAW", device::mojom::SmartCardProtocol::kRaw,
                         /*preferred_protocols_t0=*/false,
                         /*preferred_protocols_t1=*/false,
                         /*preferred_protocols_raw=*/true},
        ConnectionParams{"EXCLUSIVE",
                         device::mojom::SmartCardShareMode::kExclusive, "T1",
                         device::mojom::SmartCardProtocol::kT1,
                         /*preferred_protocols_t0=*/false,
                         /*preferred_protocols_t1=*/true,
                         /*preferred_protocols_raw=*/false},
        ConnectionParams{"DIRECT", device::mojom::SmartCardShareMode::kDirect,
                         "UNDEFINED",
                         device::mojom::SmartCardProtocol::kUndefined,
                         /*preferred_protocols_t0=*/false,
                         /*preferred_protocols_t1=*/false,
                         /*preferred_protocols_raw=*/false},
        ConnectionParams{"SHARED", device::mojom::SmartCardShareMode::kShared,
                         "T1", device::mojom::SmartCardProtocol::kT1,
                         /*preferred_protocols_t0=*/true,
                         /*preferred_protocols_t1=*/true,
                         /*preferred_protocols_raw=*/false}));

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest, ConnectNoProvider) {
  LoadFakeProviderExtension(kEstablishContextJs);

  auto context_result = CreateContext();
  ASSERT_TRUE(context_result->is_context());
  mojo::Remote<device::mojom::SmartCardContext> context(
      std::move(context_result->get_context()));

  base::test::TestFuture<device::mojom::SmartCardConnectResultPtr>
      result_future;

  auto preferred_protocols = device::mojom::SmartCardProtocols::New();
  preferred_protocols->t1 = true;

  context->Connect("foo-reader", device::mojom::SmartCardShareMode::kShared,
                   std::move(preferred_protocols), result_future.GetCallback());

  EXPECT_THAT(result_future.Take(), IsError(SmartCardError::kNoService));
}

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest,
                       ConnectResponseTimeout) {
  ProviderAPI().SetResponseTimeLimitForTesting(base::Seconds(1));

  LoadFakeProviderExtension({kEstablishContextJs,
                             R"(
      chrome.smartCardProviderPrivate.onConnectRequested.addListener(
          function (requestId, scardContext, reader, shareMode,
              preferredProtocols) {});
    )"});

  auto context_result = CreateContext();
  ASSERT_TRUE(context_result->is_context());
  mojo::Remote<device::mojom::SmartCardContext> context(
      std::move(context_result->get_context()));

  base::test::TestFuture<device::mojom::SmartCardConnectResultPtr>
      result_future;

  auto preferred_protocols = device::mojom::SmartCardProtocols::New();
  preferred_protocols->t1 = true;

  context->Connect("foo-reader", device::mojom::SmartCardShareMode::kShared,
                   std::move(preferred_protocols), result_future.GetCallback());

  EXPECT_THAT(result_future.Take(), IsError(SmartCardError::kNoService));
}

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest, ConnectInvalidHandle) {
  LoadFakeProviderExtension({kEstablishContextJs, R"(
      chrome.smartCardProviderPrivate.onConnectRequested.addListener(
          connect);

      function connect(requestId, scardContext, reader,
          shareMode, preferredProtocols) {
        if (scardContext != 123
            || reader !== "foo-reader") {
          chrome.smartCardProviderPrivate.reportConnectResult(requestId,
              0, "T1", "INVALID_PARAMETER");
          return;
        }

        // Report a null handle
        chrome.smartCardProviderPrivate.reportConnectResult(requestId, 0,
            "T1", "SUCCESS");
      }
    )"});

  auto context_result = CreateContext();
  ASSERT_TRUE(context_result->is_context());
  mojo::Remote<device::mojom::SmartCardContext> context(
      std::move(context_result->get_context()));

  base::test::TestFuture<device::mojom::SmartCardConnectResultPtr>
      result_future;

  auto preferred_protocols = device::mojom::SmartCardProtocols::New();
  preferred_protocols->t1 = true;

  context->Connect("foo-reader", device::mojom::SmartCardShareMode::kShared,
                   std::move(preferred_protocols), result_future.GetCallback());

  EXPECT_THAT(result_future.Take(), IsError(SmartCardError::kInternalError));
}

// If we receive an scard_handle from an unknown request, we should disconnect
// it automatically to avoid "leaking" it in the provider side.
IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest, ConnectUnknown) {
  LoadFakeProviderExtension(R"(
      let unwantedScardHandle = 333;

      chrome.smartCardProviderPrivate.onDisconnectRequested.addListener(
          disconnect);

      function disconnect(requestId, scardHandle, disposition) {
        if (scardHandle !== unwantedScardHandle) {
          chrome.smartCardProviderPrivate.reportPlainResult(requestId,
            "INVALID_PARAMETER");
          return;
        }
        chrome.test.notifyPass();
      }

      function reportUnknownConnect() {
        // Some arbitrary request id that SmartCardProviderPrivateAPI did
        // not generate.
        let unknownRequestId = 222;
        chrome.smartCardProviderPrivate.reportConnectResult(
          unknownRequestId, unwantedScardHandle, "T1", "SUCCESS");
      };
    )");
  ResultCatcher result_catcher;
  BackgroundScriptExecutor::ExecuteScriptAsync(profile(), extension()->id(),
                                               "reportUnknownConnect();");
  ASSERT_TRUE(result_catcher.GetNextResult()) << result_catcher.message();
}

namespace {
struct DisconnectTestParams {
  std::string disposition_string;
  device::mojom::SmartCardDisposition disposition_enum;
};
}  // namespace

class SmartCardProviderPrivateApiDisconnectTest
    : public SmartCardProviderPrivateApiTest,
      public ::testing::WithParamInterface<DisconnectTestParams> {};

IN_PROC_BROWSER_TEST_P(SmartCardProviderPrivateApiDisconnectTest, Disconnect) {
  const auto& [disposition_string, disposition_enum] = GetParam();
  LoadFakeProviderExtension({kEstablishContextJs, kConnectJs,
                             base::StringPrintf(R"(
      chrome.smartCardProviderPrivate.onDisconnectRequested.addListener(
          disconnect);

      function disconnect(requestId, scardHandle, disposition) {
        if (scardHandle !== validHandle || disposition != "%s") {
          chrome.smartCardProviderPrivate.reportPlainResult(requestId,
            "INVALID_PARAMETER");
          return;
        }
        validHandle = 0;
        chrome.smartCardProviderPrivate.reportPlainResult(requestId,
          "SUCCESS");
      }
    )",
                                                disposition_string)});

  auto [context, connection] = CreateContextAndConnection();
  ASSERT_TRUE(connection.is_bound());

  base::test::TestFuture<SmartCardResultPtr> result_future;

  connection->Disconnect(disposition_enum, result_future.GetCallback());

  SmartCardResultPtr result = result_future.Take();
  EXPECT_TRUE(result->is_success());
}

INSTANTIATE_TEST_SUITE_P(
    All,
    SmartCardProviderPrivateApiDisconnectTest,
    ::testing::Values(
        DisconnectTestParams{"LEAVE_CARD",
                             device::mojom::SmartCardDisposition::kLeave},
        DisconnectTestParams{"RESET_CARD",
                             device::mojom::SmartCardDisposition::kReset},
        DisconnectTestParams{"UNPOWER_CARD",
                             device::mojom::SmartCardDisposition::kUnpower},
        DisconnectTestParams{"EJECT_CARD",
                             device::mojom::SmartCardDisposition::kEject}));

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest, DisconnectNoProvider) {
  LoadFakeProviderExtension({kEstablishContextJs, kConnectJs});

  auto [context, connection] = CreateContextAndConnection();
  ASSERT_TRUE(connection.is_bound());

  base::test::TestFuture<void> connection_disconnected;
  connection.set_disconnect_handler(connection_disconnected.GetCallback());
  base::test::TestFuture<SmartCardResultPtr> result_future;

  connection->Disconnect(device::mojom::SmartCardDisposition::kUnpower,
                         result_future.GetCallback());

  EXPECT_THAT(result_future.Take(), IsError(SmartCardError::kNoService));
  EXPECT_TRUE(connection_disconnected.Wait());
  EXPECT_FALSE(connection.is_connected());
  EXPECT_EQ(ProviderAPI().GetConnectionReceiverCountForTesting(), 0u);
}

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest,
                       DisconnectErrorClosesConnectionPipe) {
  LoadFakeProviderExtension({kEstablishContextJs, kConnectJs, R"(
      chrome.smartCardProviderPrivate.onDisconnectRequested.addListener(
          function(requestId, scardHandle, disposition) {
            chrome.smartCardProviderPrivate.reportPlainResult(
                requestId, "REMOVED_CARD");
          });
      )"});

  auto [context, connection] = CreateContextAndConnection();
  ASSERT_TRUE(connection.is_bound());
  EXPECT_EQ(ProviderAPI().GetConnectionReceiverCountForTesting(), 1u);

  base::test::TestFuture<void> connection_disconnected;
  connection.set_disconnect_handler(connection_disconnected.GetCallback());
  base::test::TestFuture<SmartCardResultPtr> result_future;

  connection->Disconnect(device::mojom::SmartCardDisposition::kLeave,
                         result_future.GetCallback());

  EXPECT_THAT(result_future.Take(), IsError(SmartCardError::kRemovedCard));
  EXPECT_TRUE(connection_disconnected.Wait());
  EXPECT_FALSE(connection.is_connected());
  EXPECT_EQ(ProviderAPI().GetConnectionReceiverCountForTesting(), 0u);
}

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest, DisconnectTimeout) {
  ProviderAPI().SetResponseTimeLimitForTesting(base::Seconds(1));

  LoadFakeProviderExtension({kEstablishContextJs, kConnectJs,
                             R"(
    chrome.smartCardProviderPrivate.onDisconnectRequested.addListener(
        function (requestId, scardHandle, disposition) {
          // Do nothing
        });
    )"});

  auto [context, connection] = CreateContextAndConnection();
  ASSERT_TRUE(connection.is_bound());

  base::test::TestFuture<void> connection_disconnected;
  connection.set_disconnect_handler(connection_disconnected.GetCallback());
  base::test::TestFuture<SmartCardResultPtr> result_future;

  connection->Disconnect(device::mojom::SmartCardDisposition::kUnpower,
                         result_future.GetCallback());

  EXPECT_THAT(result_future.Take(), IsError(SmartCardError::kNoService));
  EXPECT_TRUE(connection_disconnected.Wait());
  EXPECT_FALSE(connection.is_connected());
  EXPECT_EQ(ProviderAPI().GetConnectionReceiverCountForTesting(), 0u);
}

// Tests that smartCardProviderPrivate.onDisconnectRequested is emitted
// when a device::mojom::SmartCardConnection is disconnected from its remote
// endpoint.
IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest,
                       ConnectionMojoDisconnection) {
  LoadFakeProviderExtension({kEstablishContextJs, kConnectJs,
                             R"(
      chrome.smartCardProviderPrivate.onDisconnectRequested.addListener(
          disconnect);

      function disconnect(requestId, scardHandle, disposition) {
        if (scardHandle !== validHandle) {
          chrome.smartCardProviderPrivate.reportPlainResult(requestId,
            "INVALID_HANDLE");
          return;
        }
        validHandle = 0;
        chrome.smartCardProviderPrivate.reportPlainResult(requestId,
          "SUCCESS");
        chrome.test.notifyPass();
      }
      )"});

  auto context_result = CreateContext();
  ASSERT_TRUE(context_result->is_context());
  mojo::Remote<device::mojom::SmartCardContext> context(
      std::move(context_result->get_context()));

  ResultCatcher result_catcher;
  {
    mojo::Remote<device::mojom::SmartCardConnection> connection =
        CreateConnection(*context.get());
    ASSERT_TRUE(connection.is_bound());
  }
  ASSERT_TRUE(result_catcher.GetNextResult()) << result_catcher.message();
}

// If SmartCardConnection::Disconnect() was previously successfully called,
// do nothing once that SmartCardConnection is disconnected from its remote
// endpoint.
// Reasoning being that the PC/SC handle represented by this SmartCardConnection
// is no longer valid. There's nothing to cleanup at that point.
IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest,
                       ConnectionApiDisconnectAndMojoDisconnection) {
  LoadFakeProviderExtension({kEstablishContextJs, kConnectJs,
                             R"(
      chrome.smartCardProviderPrivate.onDisconnectRequested.addListener(
          disconnect);

      function disconnect(requestId, scardHandle, disposition) {
        if (scardHandle !== validHandle) {
          chrome.smartCardProviderPrivate.reportPlainResult(requestId,
            "INVALID_HANDLE");
          return;
        }
        validHandle = 0;
        chrome.smartCardProviderPrivate.reportPlainResult(requestId,
          "SUCCESS");
      }
      )"});

  auto context_result = CreateContext();
  ASSERT_TRUE(context_result->is_context());
  mojo::Remote<device::mojom::SmartCardContext> context(
      std::move(context_result->get_context()));

  mojo::Remote<device::mojom::SmartCardConnection> connection =
      CreateConnection(*context.get());
  ASSERT_TRUE(connection.is_bound());

  EventObserver event_observer;
  EventRouter* event_router =
      EventRouterFactory::GetForBrowserContext(profile());
  event_router->AddObserverForTesting(&event_observer);

  base::test::TestFuture<void> connection_disconnected;
  connection.set_disconnect_handler(connection_disconnected.GetCallback());
  base::test::TestFuture<SmartCardResultPtr> disconnect_result_future;
  connection->Disconnect(SmartCardDisposition::kLeave,
                         disconnect_result_future.GetCallback());

  event_observer.WaitForEventCount(scard_api::OnDisconnectRequested::kEventName,
                                   1u);
  ASSERT_TRUE(disconnect_result_future.Take()->is_success());

  // The provider closes the connection receiver after delivering the result, so
  // dropping the remote does not dispatch a second onDisconnectRequested event.
  EXPECT_TRUE(connection_disconnected.Wait());
  EXPECT_FALSE(connection.is_connected());
  EXPECT_EQ(ProviderAPI().GetConnectionReceiverCountForTesting(), 0u);
  connection.reset();
  EXPECT_EQ(event_observer.GetEventCount(
                scard_api::OnDisconnectRequested::kEventName),
            1u);

  event_router->RemoveObserverForTesting(&event_observer);
}

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest, Cancel) {
  LoadFakeProviderExtension({kEstablishContextJs,
                             R"(
      chrome.smartCardProviderPrivate.onCancelRequested.addListener(
          cancel);

      function cancel(requestId, scardContext) {
        if (scardContext != 123) {
          chrome.smartCardProviderPrivate.reportPlainResult(requestId,
              readerStates, "INVALID_PARAMETER");
          return;
        }

        chrome.smartCardProviderPrivate.reportPlainResult(requestId,
            "SUCCESS");
      }
      )"});

  auto context_result = CreateContext();
  ASSERT_TRUE(context_result->is_context());
  mojo::Remote<device::mojom::SmartCardContext> context(
      std::move(context_result->get_context()));

  base::test::TestFuture<device::mojom::SmartCardResultPtr> result_future;

  context->Cancel(result_future.GetCallback());

  SmartCardResultPtr result = result_future.Take();
  ASSERT_TRUE(result->is_success());
}

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest, CancelNoProvider) {
  LoadFakeProviderExtension(kEstablishContextJs);

  auto context_result = CreateContext();
  ASSERT_TRUE(context_result->is_context());
  mojo::Remote<device::mojom::SmartCardContext> context(
      std::move(context_result->get_context()));

  base::test::TestFuture<device::mojom::SmartCardResultPtr> result_future;

  context->Cancel(result_future.GetCallback());

  EXPECT_THAT(result_future.Take(), IsError(SmartCardError::kNoService));
}

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest, CancelResponseTimeout) {
  ProviderAPI().SetResponseTimeLimitForTesting(base::Seconds(1));

  LoadFakeProviderExtension({kEstablishContextJs, R"(
      chrome.smartCardProviderPrivate.onCancelRequested.addListener(
          function(requestId, scardContext){});
    )"});

  auto context_result = CreateContext();
  ASSERT_TRUE(context_result->is_context());
  mojo::Remote<device::mojom::SmartCardContext> context(
      std::move(context_result->get_context()));

  base::test::TestFuture<device::mojom::SmartCardResultPtr> result_future;

  context->Cancel(result_future.GetCallback());

  EXPECT_THAT(result_future.Take(), IsError(SmartCardError::kNoService));
}

// A mojo::SmartCardContext receives a call while there's still another call
// waiting for an answer from the provider.
// The implementation should wait until the provider answers that pending
// request before it forwards him the next one.
//
// In this case, it's a ListReaders() followed by a Connect().
IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest, ContextBusy) {
  LoadFakeProviderExtension(R"(
      let establishedContext = 0;

      let letListReadersProceed;
      let listReadersCanProceed = new Promise(function(resolve) {
        letListReadersProceed = resolve;
      });


      chrome.smartCardProviderPrivate.onEstablishContextRequested.addListener(
          function (requestId) {
        // Ensure we only give one context.
        if (establishedContext !== 0) {
          chrome.smartCardProviderPrivate.reportEstablishContextResult(
              requestId, establishedContext, "NO_MEMORY");
          return;
        }
        establishedContext = 123;
        chrome.smartCardProviderPrivate.reportEstablishContextResult(
            requestId, establishedContext, "SUCCESS");
      });

      chrome.smartCardProviderPrivate.onListReadersRequested.addListener(
          async function(requestId, scardContext){
        // Verify that the context is valid.
        if (establishedContext === 0 || scardContext !== establishedContext) {
          chrome.smartCardProviderPrivate.reportListReadersResult(requestId,
              readerStates, "INVALID_PARAMETER");
          return;
        }

        await listReadersCanProceed;

        let readers = ["foo", "bar"];

        chrome.smartCardProviderPrivate.reportListReadersResult(requestId,
            readers, "SUCCESS");
      });

      chrome.smartCardProviderPrivate.onConnectRequested.addListener(
          function (requestId, scardContext, reader, shareMode,
            preferredProtocols) {

        // Verify that the context is valid
        if (establishedContext === 0 || scardContext !== establishedContext) {
          chrome.smartCardProviderPrivate.reportConnectResult(requestId, 0,
              "", "INVALID_PARAMETER");
          return;
        }

        chrome.smartCardProviderPrivate.reportConnectResult(requestId, 987,
            "T1", "SUCCESS");
      });
    )");

  auto context_result = CreateContext();
  ASSERT_TRUE(context_result->is_context());
  mojo::Remote<device::mojom::SmartCardContext> context(
      std::move(context_result->get_context()));

  EventObserver event_observer;

  EventRouter* event_router =
      EventRouterFactory::GetForBrowserContext(profile());
  event_router->AddObserverForTesting(&event_observer);

  base::test::TestFuture<device::mojom::SmartCardListReadersResultPtr>
      list_readers_future;

  base::test::TestFuture<device::mojom::SmartCardConnectResultPtr>
      connect_future;

  EXPECT_EQ(event_observer.GetEventCount(
                scard_api::OnListReadersRequested::kEventName),
            0u);
  context->ListReaders(list_readers_future.GetCallback());
  context.FlushForTesting();
  // The ListReaders request should go straight away since the context is free.
  EXPECT_EQ(event_observer.GetEventCount(
                scard_api::OnListReadersRequested::kEventName),
            1u);

  context->Connect("foo", device::mojom::SmartCardShareMode::kShared,
                   device::mojom::SmartCardProtocols::New(),
                   connect_future.GetCallback());
  context.FlushForTesting();
  // The Connect request should not have been sent since the context is still
  // busy with the ListReaders that hasn't been answered yet.
  EXPECT_EQ(
      event_observer.GetEventCount(scard_api::OnConnectRequested::kEventName),
      0u);

  // Let the ListReaders call finish.
  {
    static constexpr char kScript[] =
        R"(
           letListReadersProceed();
           chrome.test.sendScriptResult('ok');
         )";
    base::Value result = BackgroundScriptExecutor::ExecuteScript(
        profile(), extension()->id(), kScript,
        BackgroundScriptExecutor::ResultCapture::kSendScriptResult);
    ASSERT_TRUE(result.is_string());
    EXPECT_EQ("ok", result.GetString());
  }

  {
    device::mojom::SmartCardListReadersResultPtr result =
        list_readers_future.Take();
    EXPECT_TRUE(result->is_readers());
  }

  // Now that the ListReaders call has finished the queued Connect request
  // should finally go through.
  event_observer.WaitForEventCount(scard_api::OnConnectRequested::kEventName,
                                   1u);

  {
    device::mojom::SmartCardConnectResultPtr result = connect_future.Take();
    EXPECT_TRUE(result->is_success());
  }

  event_router->RemoveObserverForTesting(&event_observer);
}

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest,
                       ConnectionSharesContextFate) {
  LoadFakeProviderExtension({kEstablishContextJs, kConnectJs,
                             R"(
      let letListReadersProceed;
      let listReadersCanProceed = new Promise(function(resolve) {
        letListReadersProceed = resolve;
      });

      chrome.smartCardProviderPrivate.onListReadersRequested.addListener(
          async function(requestId, scardContext){
        if (scardContext !== 123) {
          chrome.smartCardProviderPrivate.reportListReadersResult(requestId,
              readerStates, "INVALID_PARAMETER");
          return;
        }

        console.log('listreaders will wait...');
        await listReadersCanProceed;
        console.log('proceeding with listreaders');
        let readers = ["foo-reader"];

        chrome.smartCardProviderPrivate.reportListReadersResult(requestId,
            readers, "SUCCESS");
      });

      chrome.smartCardProviderPrivate.onReleaseContextRequested.addListener(
          function(requestId, scardContext) {
        if (scardContext != 123) {
          chrome.smartCardProviderPrivate.reportReleaseContextResult(requestId,
              "INVALID_PARAMETER");
          return;
        }
        chrome.smartCardProviderPrivate.reportReleaseContextResult(
            requestId, "SUCCESS");
      });
      )"});

  DisconnectObserver disconnect_observer;

  ProviderAPI().SetDisconnectObserverForTesting(
      disconnect_observer.GetClosure());

  EventObserver event_observer;
  EventRouter* event_router =
      EventRouterFactory::GetForBrowserContext(profile());
  event_router->AddObserverForTesting(&event_observer);

  auto [context, connection] = CreateContextAndConnection();
  ASSERT_TRUE(connection.is_bound());

  // ListReaders() won't be answered until told so.
  // Thus its request will remain pending.
  base::test::TestFuture<device::mojom::SmartCardListReadersResultPtr>
      list_readers_future;
  context->ListReaders(list_readers_future.GetCallback());
  context.FlushForTesting();
  EXPECT_EQ(event_observer.GetEventCount(
                scard_api::OnListReadersRequested::kEventName),
            1u);

  EXPECT_TRUE(connection.is_connected());

  // Queues a ReleaseContext() to the provider due to the pending ListReaders()
  // response.
  context.reset();
  disconnect_observer.Wait();
  EXPECT_EQ(event_observer.GetEventCount(
                scard_api::OnReleaseContextRequested::kEventName),
            0u);

  // Lost of the SmartCardContext also causes the SmartCardConnection it created
  // to get disconnected, so it won't be able to send any requests.
  connection.FlushForTesting();
  EXPECT_FALSE(connection.is_connected());

  // Let the ListReaders call finish.
  {
    static constexpr char kScript[] =
        R"(
           letListReadersProceed();
           chrome.test.sendScriptResult('ok');
         )";
    base::Value result = BackgroundScriptExecutor::ExecuteScript(
        profile(), extension()->id(), kScript,
        BackgroundScriptExecutor::ResultCapture::kSendScriptResult);
    ASSERT_TRUE(result.is_string());
    EXPECT_EQ("ok", result.GetString());
  }

  // After ListReaders is done, ReleaseContext should go through.
  event_observer.WaitForEventCount(
      scard_api::OnReleaseContextRequested::kEventName, 1u);

  // The ListReaders callback never had the chance to get called since the
  // mojom::SmartCardContext was reset before that request finished.
  EXPECT_FALSE(list_readers_future.IsReady());

  ProviderAPI().SetDisconnectObserverForTesting(base::RepeatingClosure());
  event_router->RemoveObserverForTesting(&event_observer);
}

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest, Transmit) {
  LoadFakeProviderExtension({kEstablishContextJs, kConnectJs, kArrayEqualsJs,
                             R"(
      chrome.smartCardProviderPrivate.onTransmitRequested.addListener(
          transmit);

      function transmit(requestId, scardHandle, protocol, data) {

        const inputArray = new Uint8Array(data);
        const expectedInputArray = new Uint8Array([3, 2, 1]);

        if (scardHandle !== validHandle || protocol != "T1"
            || !arrayEquals(inputArray, expectedInputArray)) {
          chrome.smartCardProviderPrivate.reportDataResult(requestId,
            new Uint8Array().buffer,
            "INVALID_PARAMETER");
          return;
        }

        let responseData = new Uint8Array([1, 100, 255]);

        chrome.smartCardProviderPrivate.reportDataResult(requestId,
          responseData.buffer, "SUCCESS");
      }
      )"});

  auto [context, connection] = CreateContextAndConnection();
  ASSERT_TRUE(connection.is_bound());

  base::test::TestFuture<device::mojom::SmartCardDataResultPtr> result_future;

  connection->Transmit(device::mojom::SmartCardProtocol::kT1, {3u, 2u, 1u},
                       result_future.GetCallback());

  auto result = result_future.Take();
  ASSERT_TRUE(result->is_data());

  EXPECT_EQ(result->get_data(), std::vector<uint8_t>({1u, 100u, 255u}));
}

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest, TransmitTimeout) {
  ProviderAPI().SetResponseTimeLimitForTesting(base::Seconds(1));

  LoadFakeProviderExtension({kEstablishContextJs, kConnectJs,
                             R"(
      chrome.smartCardProviderPrivate.onTransmitRequested.addListener(
          function (requestId, scardHandle, protocol, data) {
            // Do nothing.
          });
      )"});

  auto [context, connection] = CreateContextAndConnection();
  ASSERT_TRUE(connection.is_bound());

  base::test::TestFuture<device::mojom::SmartCardDataResultPtr> result_future;

  connection->Transmit(device::mojom::SmartCardProtocol::kT1,
                       std::vector<uint8_t>({3u, 2u, 1u}),
                       result_future.GetCallback());

  EXPECT_THAT(result_future.Take(), IsError(SmartCardError::kNoService));
}

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest, Control) {
  LoadFakeProviderExtension({kEstablishContextJs, kConnectJs, kArrayEqualsJs,
                             R"(
      chrome.smartCardProviderPrivate.onControlRequested.addListener(
          control);

      function control(requestId, scardHandle, controlCode, data) {

        const inputArray = new Uint8Array(data);
        const expectedInputArray = new Uint8Array([3, 2, 1]);

        if (scardHandle !== validHandle || controlCode !== 111
            || !arrayEquals(inputArray, expectedInputArray)) {
          chrome.smartCardProviderPrivate.reportDataResult(requestId,
            new Uint8Array().buffer,
            "INVALID_PARAMETER");
          return;
        }

        let responseData = new Uint8Array([1, 100, 255]);

        chrome.smartCardProviderPrivate.reportDataResult(requestId,
          responseData.buffer, "SUCCESS");
      }
      )"});

  auto [context, connection] = CreateContextAndConnection();
  ASSERT_TRUE(connection.is_bound());

  base::test::TestFuture<device::mojom::SmartCardDataResultPtr> result_future;

  connection->Control(111u, {3u, 2u, 1u}, result_future.GetCallback());

  device::mojom::SmartCardDataResultPtr result = result_future.Take();
  ASSERT_TRUE(result->is_data());

  EXPECT_EQ(result->get_data(), std::vector<uint8_t>({1u, 100u, 255u}));
}

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest, ControlTimeout) {
  ProviderAPI().SetResponseTimeLimitForTesting(base::Seconds(1));

  LoadFakeProviderExtension({kEstablishContextJs, kConnectJs, R"(
      chrome.smartCardProviderPrivate.onControlRequested.addListener(
          function (requestId, scardHandle, controlCode, data) {
            // Do nothing.
          });
      )"});

  auto [context, connection] = CreateContextAndConnection();
  ASSERT_TRUE(connection.is_bound());

  base::test::TestFuture<device::mojom::SmartCardDataResultPtr> result_future;

  connection->Control(111u, std::vector<uint8_t>({3u, 2u, 1u}),
                      result_future.GetCallback());

  EXPECT_THAT(result_future.Take(), IsError(SmartCardError::kNoService));
}

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest, GetAttrib) {
  LoadFakeProviderExtension({kEstablishContextJs, kConnectJs, R"(
      chrome.smartCardProviderPrivate.onGetAttribRequested.addListener(
          getAttrib);

      function getAttrib(requestId, scardHandle, attribId) {
        if (scardHandle !== validHandle || attribId !== 111) {
          chrome.smartCardProviderPrivate.reportDataResult(requestId,
            new Uint8Array().buffer,
            "INVALID_PARAMETER");
          return;
        }

        let responseData = new Uint8Array([1, 100, 255]);

        chrome.smartCardProviderPrivate.reportDataResult(requestId,
          responseData.buffer, "SUCCESS");
      }
      )"});

  auto [context, connection] = CreateContextAndConnection();
  ASSERT_TRUE(connection.is_bound());

  base::test::TestFuture<device::mojom::SmartCardDataResultPtr> result_future;

  connection->GetAttrib(111u, result_future.GetCallback());

  device::mojom::SmartCardDataResultPtr result = result_future.Take();
  ASSERT_TRUE(result->is_data());

  EXPECT_EQ(result->get_data(), std::vector<uint8_t>({1u, 100u, 255u}));
}

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest, GetAttribTimeout) {
  ProviderAPI().SetResponseTimeLimitForTesting(base::Seconds(1));

  LoadFakeProviderExtension({kEstablishContextJs, kConnectJs, R"(
      chrome.smartCardProviderPrivate.onGetAttribRequested.addListener(
          function (requestId, scardHandle, attribId) {
            // Do nothing.
          });
      )"});

  auto [context, connection] = CreateContextAndConnection();
  ASSERT_TRUE(connection.is_bound());

  base::test::TestFuture<device::mojom::SmartCardDataResultPtr> result_future;

  connection->GetAttrib(111u, result_future.GetCallback());

  device::mojom::SmartCardDataResultPtr result = result_future.Take();
  ASSERT_TRUE(result->is_error());
  EXPECT_EQ(result->get_error(), SmartCardError::kNoService);
}

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest, SetAttrib) {
  LoadFakeProviderExtension({kEstablishContextJs, kConnectJs, kArrayEqualsJs,
                             R"(
      chrome.smartCardProviderPrivate.onSetAttribRequested.addListener(
          setAttrib);

      function setAttrib(requestId, scardHandle, attribId, data) {

        const inputArray = new Uint8Array(data);
        const expectedInputArray = new Uint8Array([3, 2, 1]);

        if (scardHandle !== validHandle || attribId != 111
            || !arrayEquals(inputArray, expectedInputArray)) {
          chrome.smartCardProviderPrivate.reportPlainResult(requestId,
            "INVALID_PARAMETER");
          return;
        }

        chrome.smartCardProviderPrivate.reportPlainResult(requestId,
          "SUCCESS");
      }
      )"});

  auto [context, connection] = CreateContextAndConnection();
  ASSERT_TRUE(connection.is_bound());

  base::test::TestFuture<device::mojom::SmartCardResultPtr> result_future;

  connection->SetAttrib(111u, std::vector<uint8_t>({3u, 2u, 1u}),
                        result_future.GetCallback());

  device::mojom::SmartCardResultPtr result = result_future.Take();
  EXPECT_TRUE(result->is_success());
}

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest, SetAttribTimeout) {
  ProviderAPI().SetResponseTimeLimitForTesting(base::Seconds(1));

  LoadFakeProviderExtension({kEstablishContextJs, kConnectJs, R"(
      chrome.smartCardProviderPrivate.onSetAttribRequested.addListener(
          function (requestId, scardHandle, attribId, data) {
            // Do nothing.
          });
      )"});

  auto [context, connection] = CreateContextAndConnection();
  ASSERT_TRUE(connection.is_bound());

  base::test::TestFuture<device::mojom::SmartCardResultPtr> result_future;

  connection->SetAttrib(111u, std::vector<uint8_t>({3u, 2u, 1u}),
                        result_future.GetCallback());

  device::mojom::SmartCardResultPtr result = result_future.Take();
  ASSERT_TRUE(result->is_error());
  EXPECT_EQ(result->get_error(), SmartCardError::kNoService);
}

namespace {
struct StatusTestParams {
  std::string state_string;
  device::mojom::SmartCardConnectionState state_enum;
  std::string protocol_string;
  device::mojom::SmartCardProtocol protocol_enum;
};
}  // namespace

class SmartCardProviderPrivateApiStatusTest
    : public SmartCardProviderPrivateApiTest,
      public ::testing::WithParamInterface<StatusTestParams> {};

IN_PROC_BROWSER_TEST_P(SmartCardProviderPrivateApiStatusTest, Status) {
  const auto& [state_string, state_enum, protocol_string, protocol_enum] =
      GetParam();
  LoadFakeProviderExtension(
      {kEstablishContextJs, kConnectJs,
       base::StringPrintf(R"(
      chrome.smartCardProviderPrivate.onStatusRequested.addListener(
          status);

      function status(requestId, scardHandle) {
        if (scardHandle !== validHandle) {
          chrome.smartCardProviderPrivate.reportPlainResult(requestId,
            "INVALID_PARAMETER");
          return;
        }

        chrome.smartCardProviderPrivate.reportStatusResult(requestId,
          "FooReader", "%s", "%s", new Uint8Array([3, 2, 1]),
          "SUCCESS");
      }
      )",
                          state_string, protocol_string)});

  auto [context, connection] = CreateContextAndConnection();
  ASSERT_TRUE(connection.is_bound());

  base::test::TestFuture<device::mojom::SmartCardStatusResultPtr> result_future;

  connection->Status(result_future.GetCallback());

  auto result = result_future.Take();
  ASSERT_TRUE(result->is_status());

  device::mojom::SmartCardStatusPtr& status = result->get_status();
  EXPECT_EQ(status->reader_name, "FooReader");
  EXPECT_EQ(status->state, state_enum);
  EXPECT_EQ(status->protocol, protocol_enum);
  EXPECT_EQ(status->answer_to_reset, std::vector<uint8_t>({3u, 2u, 1u}));
}

INSTANTIATE_TEST_SUITE_P(
    All,
    SmartCardProviderPrivateApiStatusTest,
    ::testing::Values(
        StatusTestParams{"ABSENT",
                         device::mojom::SmartCardConnectionState::kAbsent, "T0",
                         device::mojom::SmartCardProtocol::kT0},
        StatusTestParams{"PRESENT",
                         device::mojom::SmartCardConnectionState::kPresent,
                         "T1", device::mojom::SmartCardProtocol::kT1},
        StatusTestParams{"SWALLOWED",
                         device::mojom::SmartCardConnectionState::kSwallowed,
                         "RAW", device::mojom::SmartCardProtocol::kRaw},
        StatusTestParams{
            "POWERED", device::mojom::SmartCardConnectionState::kPowered,
            "UNDEFINED", device::mojom::SmartCardProtocol::kUndefined},
        StatusTestParams{"NEGOTIABLE",
                         device::mojom::SmartCardConnectionState::kNegotiable,
                         "T1", device::mojom::SmartCardProtocol::kT1},
        StatusTestParams{"SPECIFIC",
                         device::mojom::SmartCardConnectionState::kSpecific,
                         "T1", device::mojom::SmartCardProtocol::kT1}));

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest,
                       BeginTransactionAndDropMojoRemote) {
  LoadFakeProviderExtension({kEstablishContextJs, kConnectJs, kTransactionJs,
                             R"(
      function afterEndTransaction(disposition) {
        if (disposition !== "LEAVE_CARD") {
          chrome.test.notifyFail(`Wrong disposition: ${disposition}`);
        }
        chrome.test.notifyPass();
      }
      )"});

  auto [context, connection] = CreateContextAndConnection();
  ASSERT_TRUE(connection.is_bound());

  base::test::TestFuture<device::mojom::SmartCardTransactionResultPtr>
      result_future;

  connection->BeginTransaction(result_future.GetCallback());

  auto result = result_future.Take();
  ASSERT_TRUE(result->is_transaction());

  // mojo disconnection of the SmartCardTransaction should trigger a
  // onEndTransactionRequested event to the provider.
  ResultCatcher result_catcher;
  {
    mojo::AssociatedRemote<device::mojom::SmartCardTransaction> transaction(
        std::move(result->get_transaction()));

    EXPECT_TRUE(transaction.is_connected());
  }
  ASSERT_TRUE(result_catcher.GetNextResult()) << result_catcher.message();
}

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest,
                       BeginAndEndTransaction) {
  LoadFakeProviderExtension({kEstablishContextJs, kConnectJs, kTransactionJs,
                             R"(
      function afterEndTransaction(disposition) {
        if (disposition !== "UNPOWER_CARD") {
          chrome.test.notifyFail(`Wrong disposition: ${disposition}`);
        }
        chrome.test.notifyPass();
      }
      )"});

  auto [context, connection] = CreateContextAndConnection();
  ASSERT_TRUE(connection.is_bound());

  base::test::TestFuture<device::mojom::SmartCardTransactionResultPtr>
      result_future;

  connection->BeginTransaction(result_future.GetCallback());

  auto result = result_future.Take();
  ASSERT_TRUE(result->is_transaction());

  mojo::AssociatedRemote<device::mojom::SmartCardTransaction> transaction(
      std::move(result->get_transaction()));
  EXPECT_TRUE(transaction.is_connected());

  ResultCatcher result_catcher;
  base::test::TestFuture<device::mojom::SmartCardResultPtr> end_result_future;
  transaction->EndTransaction(SmartCardDisposition::kUnpower,
                              end_result_future.GetCallback());
  EXPECT_TRUE(end_result_future.Take()->is_success());
  EXPECT_TRUE(result_catcher.GetNextResult()) << result_catcher.message();
}

// If a SmartCardConnection remote is dropped, its SmartCardTransaction mojo
// connection (if any) will be dropped as well.
// The interface implementations are expected to clean up appropriately by
// calling first EndTransaction() and then Disconnect().
IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest,
                       TransactionSharesConnectionFate) {
  LoadFakeProviderExtension({kEstablishContextJs, kConnectJs, kTransactionJs,
                             R"(
      function afterEndTransaction(disposition) {
        if (disposition !== "LEAVE_CARD") {
          chrome.test.notifyFail(`Wrong disposition: ${disposition}`);
        }
        chrome.test.notifyPass();
      }

      chrome.smartCardProviderPrivate.onDisconnectRequested.addListener(
          disconnect);

      function disconnect(requestId, scardHandle, disposition) {
        if (scardHandle !== validHandle || disposition != "LEAVE_CARD") {
          chrome.smartCardProviderPrivate.reportPlainResult(requestId,
            "INVALID_PARAMETER");
          return;
        }
        validHandle = 0;
        chrome.smartCardProviderPrivate.reportPlainResult(requestId,
          "SUCCESS");

        if (transactionActive === true) {
          chrome.test.notifyFail(`Disconnected with an active transaction.`);
        }
      }
      )"});

  auto [context, connection] = CreateContextAndConnection();
  ASSERT_TRUE(connection.is_bound());

  base::test::TestFuture<device::mojom::SmartCardTransactionResultPtr>
      result_future;

  connection->BeginTransaction(result_future.GetCallback());

  auto result = result_future.Take();
  ASSERT_TRUE(result->is_transaction());

  mojo::AssociatedRemote<device::mojom::SmartCardTransaction> transaction(
      std::move(result->get_transaction()));
  EXPECT_TRUE(transaction.is_connected());

  ResultCatcher result_catcher;

  // Losing an SmartCardConnection mojo connection should also trigger
  // mojo disconnection of the SmartCardTransaction
  connection.reset();
  transaction.FlushForTesting();
  EXPECT_FALSE(transaction.is_connected());

  EXPECT_TRUE(result_catcher.GetNextResult()) << result_catcher.message();
}

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest,
                       ConsecutiveTransactionsWithDelayedRemoteDisconnect) {
  LoadFakeProviderExtension({kEstablishContextJs, kConnectJs, kTransactionJs,
                             R"(
      function afterEndTransaction(disposition) {
        if (disposition !== "LEAVE_CARD") {
          chrome.test.notifyFail(`Wrong disposition: ${disposition}`);
        }
        chrome.test.notifyPass();
      }
      )"});

  auto [context, connection] = CreateContextAndConnection();
  ASSERT_TRUE(connection.is_bound());

  // 1. Begin Transaction 1.
  base::test::TestFuture<device::mojom::SmartCardTransactionResultPtr>
      result_future1;
  connection->BeginTransaction(result_future1.GetCallback());
  auto result1 = result_future1.Take();
  ASSERT_TRUE(result1->is_transaction());

  mojo::AssociatedRemote<device::mojom::SmartCardTransaction> transaction1(
      std::move(result1->get_transaction()));
  EXPECT_TRUE(transaction1.is_connected());

  // 2. End Transaction 1.
  {
    ResultCatcher result_catcher;
    base::test::TestFuture<device::mojom::SmartCardResultPtr> end_result_future;
    transaction1->EndTransaction(SmartCardDisposition::kLeave,
                                 end_result_future.GetCallback());
    EXPECT_TRUE(end_result_future.Take()->is_success());
    ASSERT_TRUE(result_catcher.GetNextResult()) << result_catcher.message();
  }
  // Note: transaction1 is kept alive here (simulating delayed GC in Blink).

  // 3. Begin Transaction 2 on the same connection.
  base::test::TestFuture<device::mojom::SmartCardTransactionResultPtr>
      result_future2;
  connection->BeginTransaction(result_future2.GetCallback());
  auto result2 = result_future2.Take();
  ASSERT_TRUE(result2->is_transaction());

  mojo::AssociatedRemote<device::mojom::SmartCardTransaction> transaction2(
      std::move(result2->get_transaction()));
  EXPECT_TRUE(transaction2.is_connected());

  // 4. Now drop transaction1's remote (simulating GC sweeping the old
  // transaction while Transaction 2 is in progress).
  transaction1.reset();
  transaction2.FlushForTesting();

  // 5. End Transaction 2.
  {
    ResultCatcher result_catcher;
    base::test::TestFuture<device::mojom::SmartCardResultPtr> end_result_future;
    transaction2->EndTransaction(SmartCardDisposition::kLeave,
                                 end_result_future.GetCallback());
    EXPECT_TRUE(end_result_future.Take()->is_success());
    ASSERT_TRUE(result_catcher.GetNextResult()) << result_catcher.message();
  }
}

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest,
                       EndTransactionNotTransacted) {
  LoadFakeProviderExtension({kEstablishContextJs, kConnectJs, kTransactionJs,
                             R"(
      function afterEndTransaction(disposition) {
        chrome.test.notifyPass();
      }
      )"});

  auto [context, connection] = CreateContextAndConnection();
  ASSERT_TRUE(connection.is_bound());

  base::test::TestFuture<device::mojom::SmartCardTransactionResultPtr>
      begin_result_future;
  connection->BeginTransaction(begin_result_future.GetCallback());
  auto begin_result = begin_result_future.Take();
  ASSERT_TRUE(begin_result->is_transaction());

  mojo::AssociatedRemote<device::mojom::SmartCardTransaction> transaction(
      std::move(begin_result->get_transaction()));
  EXPECT_TRUE(transaction.is_connected());

  ResultCatcher result_catcher;
  base::test::TestFuture<device::mojom::SmartCardResultPtr> end_result_future1;
  base::test::TestFuture<device::mojom::SmartCardResultPtr> end_result_future2;

  // The first call ends the transaction. The second concurrent call on the
  // same transaction remote should fail with kNotTransacted.
  transaction->EndTransaction(SmartCardDisposition::kLeave,
                              end_result_future1.GetCallback());
  transaction->EndTransaction(SmartCardDisposition::kLeave,
                              end_result_future2.GetCallback());

  auto result1 = end_result_future1.Take();
  auto result2 = end_result_future2.Take();

  EXPECT_TRUE(result1->is_success());
  ASSERT_TRUE(result2->is_error());
  EXPECT_EQ(result2->get_error(),
            device::mojom::SmartCardError::kNotTransacted);

  EXPECT_TRUE(result_catcher.GetNextResult()) << result_catcher.message();
}

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest,
                       EndTransactionInvalidHandle) {
  LoadFakeProviderExtension({kEstablishContextJs, kConnectJs, kTransactionJs,
                             R"(
      let pendingDisconnectRequestId = null;

      chrome.smartCardProviderPrivate.onDisconnectRequested.addListener(
          disconnect);

      function disconnect(requestId, scardHandle, disposition) {
        pendingDisconnectRequestId = requestId;
        chrome.test.notifyPass();
      }

      function finishDisconnect() {
        chrome.smartCardProviderPrivate.reportPlainResult(
            pendingDisconnectRequestId, "SUCCESS");
      }
      )"});

  auto [context, connection] = CreateContextAndConnection();
  ASSERT_TRUE(connection.is_bound());

  base::test::TestFuture<device::mojom::SmartCardTransactionResultPtr>
      begin_result_future;
  connection->BeginTransaction(begin_result_future.GetCallback());
  auto begin_result = begin_result_future.Take();
  ASSERT_TRUE(begin_result->is_transaction());

  mojo::AssociatedRemote<device::mojom::SmartCardTransaction> transaction(
      std::move(begin_result->get_transaction()));
  EXPECT_TRUE(transaction.is_connected());

  // Start disconnecting the connection while the transaction remote is held.
  // The handle is invalidated immediately while Disconnect() is in flight.
  base::test::TestFuture<device::mojom::SmartCardResultPtr>
      disconnect_result_future;
  {
    ResultCatcher result_catcher;
    connection->Disconnect(SmartCardDisposition::kLeave,
                           disconnect_result_future.GetCallback());
    ASSERT_TRUE(result_catcher.GetNextResult()) << result_catcher.message();
  }

  // Calling EndTransaction on the invalidated handle should return
  // kInvalidHandle.
  base::test::TestFuture<device::mojom::SmartCardResultPtr> end_result_future;
  transaction->EndTransaction(SmartCardDisposition::kLeave,
                              end_result_future.GetCallback());
  auto end_result = end_result_future.Take();
  ASSERT_TRUE(end_result->is_error());
  EXPECT_EQ(end_result->get_error(),
            device::mojom::SmartCardError::kInvalidHandle);

  base::test::TestFuture<void> connection_disconnected;
  connection.set_disconnect_handler(connection_disconnected.GetCallback());
  base::test::TestFuture<void> transaction_disconnected;
  transaction.set_disconnect_handler(transaction_disconnected.GetCallback());
  BackgroundScriptExecutor::ExecuteScriptAsync(profile(), extension()->id(),
                                               "finishDisconnect();");
  EXPECT_TRUE(disconnect_result_future.Take()->is_success());
  EXPECT_TRUE(connection_disconnected.Wait());
  EXPECT_TRUE(transaction_disconnected.Wait());
}

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest,
                       ConnectionMojoDisconnectionAllowsHandleReuse) {
  LoadFakeProviderExtension({kEstablishContextJs, kConnectJs,
                             R"(
      chrome.smartCardProviderPrivate.onDisconnectRequested.addListener(
          disconnect);

      function disconnect(requestId, scardHandle, disposition) {
        if (scardHandle !== validHandle) {
          chrome.smartCardProviderPrivate.reportPlainResult(requestId,
            "INVALID_HANDLE");
          return;
        }
        validHandle = 0;
        chrome.smartCardProviderPrivate.reportPlainResult(requestId,
          "SUCCESS");
        chrome.test.notifyPass();
      }
      )"});

  auto context_result = CreateContext();
  ASSERT_TRUE(context_result->is_context());
  mojo::Remote<device::mojom::SmartCardContext> context(
      std::move(context_result->get_context()));

  ResultCatcher result_catcher;
  {
    mojo::Remote<device::mojom::SmartCardConnection> connection =
        CreateConnection(*context.get());
    ASSERT_TRUE(connection.is_bound());
  }
  ASSERT_TRUE(result_catcher.GetNextResult()) << result_catcher.message();

  // Reconnecting on the same context reuses handle 987 from kConnectJs.
  mojo::Remote<device::mojom::SmartCardConnection> second_connection =
      CreateConnection(*context.get());
  EXPECT_TRUE(second_connection.is_bound());
  EXPECT_TRUE(second_connection.is_connected());
}

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest,
                       BeginTransactionCompletesAfterConnectionPipeClosed) {
  LoadFakeProviderExtension({kEstablishContextJs, kConnectJs,
                             R"(
      let pendingBeginTxRequestId = null;

      chrome.smartCardProviderPrivate.onBeginTransactionRequested.addListener(
          function(requestId, scardHandle) {
            if (scardHandle !== validHandle) {
              chrome.smartCardProviderPrivate.reportPlainResult(
                  requestId, "INVALID_HANDLE");
              return;
            }
            pendingBeginTxRequestId = requestId;
            chrome.test.notifyPass();
          });

      function finishBeginTransaction() {
        chrome.smartCardProviderPrivate.reportPlainResult(
            pendingBeginTxRequestId, "SUCCESS");
      }

      chrome.smartCardProviderPrivate.onDisconnectRequested.addListener(
          function(requestId, scardHandle, disposition) {
            if (scardHandle !== validHandle) {
              chrome.smartCardProviderPrivate.reportPlainResult(
                  requestId, "INVALID_HANDLE");
              return;
            }
            validHandle = 0;
            chrome.smartCardProviderPrivate.reportPlainResult(
                requestId, "SUCCESS");
            chrome.test.notifyPass();
          });
      )"});

  auto [context, connection] = CreateContextAndConnection();
  ASSERT_TRUE(connection.is_bound());

  {
    ResultCatcher result_catcher;
    connection->BeginTransaction(base::DoNothing());
    ASSERT_TRUE(result_catcher.GetNextResult()) << result_catcher.message();
  }

  DisconnectObserver disconnect_observer;
  ProviderAPI().SetDisconnectObserverForTesting(
      disconnect_observer.GetClosure());
  connection.reset();
  disconnect_observer.Wait();
  ProviderAPI().SetDisconnectObserverForTesting(base::RepeatingClosure());

  ResultCatcher result_catcher;
  BackgroundScriptExecutor::ExecuteScriptAsync(profile(), extension()->id(),
                                               "finishBeginTransaction();");
  ASSERT_TRUE(result_catcher.GetNextResult()) << result_catcher.message();
}

IN_PROC_BROWSER_TEST_F(SmartCardProviderPrivateApiTest,
                       BeginTransactionCompletesAfterDisconnect) {
  LoadFakeProviderExtension({kEstablishContextJs, kConnectJs,
                             R"(
      let pendingBeginTxRequestId = null;

      chrome.smartCardProviderPrivate.onBeginTransactionRequested.addListener(
          function(requestId, scardHandle) {
            if (scardHandle !== validHandle) {
              chrome.smartCardProviderPrivate.reportPlainResult(
                  requestId, "INVALID_HANDLE");
              return;
            }
            pendingBeginTxRequestId = requestId;
            chrome.test.notifyPass();
          });

      function finishBeginTransaction() {
        chrome.smartCardProviderPrivate.reportPlainResult(
            pendingBeginTxRequestId, "SUCCESS");
      }

      chrome.smartCardProviderPrivate.onDisconnectRequested.addListener(
          function(requestId, scardHandle, disposition) {
            if (scardHandle !== validHandle) {
              chrome.smartCardProviderPrivate.reportPlainResult(
                  requestId, "INVALID_HANDLE");
              return;
            }
            validHandle = 0;
            chrome.smartCardProviderPrivate.reportPlainResult(
                requestId, "SUCCESS");
          });
      )"});

  auto [context, connection] = CreateContextAndConnection();
  ASSERT_TRUE(connection.is_bound());

  ResultCatcher result_catcher;
  base::test::TestFuture<device::mojom::SmartCardTransactionResultPtr>
      begin_result_future;
  connection->BeginTransaction(begin_result_future.GetCallback());
  ASSERT_TRUE(result_catcher.GetNextResult()) << result_catcher.message();

  base::test::TestFuture<SmartCardResultPtr> disconnect_result_future;
  connection->Disconnect(SmartCardDisposition::kLeave,
                         disconnect_result_future.GetCallback());
  connection.FlushForTesting();

  BackgroundScriptExecutor::ExecuteScriptAsync(profile(), extension()->id(),
                                               "finishBeginTransaction();");

  EXPECT_THAT(begin_result_future.Take(),
              IsError(SmartCardError::kInvalidHandle));
  EXPECT_TRUE(disconnect_result_future.Take()->is_success());
}

}  // namespace extensions
