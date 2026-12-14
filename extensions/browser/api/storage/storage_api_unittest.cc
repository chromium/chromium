// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "extensions/browser/api/storage/storage_api.h"

#include <stdint.h>

#include <limits>
#include <memory>
#include <optional>
#include <set>
#include <string_view>
#include <tuple>

#include "base/check.h"
#include "base/check_op.h"
#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/logging.h"
#include "base/memory/ref_counted.h"
#include "base/strings/string_view_util.h"
#include "base/strings/stringprintf.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "components/crx_file/id_util.h"
#include "components/value_store/leveldb_value_store.h"
#include "components/value_store/testing_value_store.h"
#include "components/value_store/value_store.h"
#include "components/value_store/value_store_factory_impl.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_utils.h"
#include "extensions/browser/api/extensions_api_client.h"
#include "extensions/browser/api/storage/settings_test_util.h"
#include "extensions/browser/api/storage/storage_frontend.h"
#include "extensions/browser/api/storage/storage_utils.h"
#include "extensions/browser/api/storage/value_store_cache.h"
#include "extensions/browser/api/storage/weak_unlimited_settings_storage.h"
#include "extensions/browser/api_test_utils.h"
#include "extensions/browser/api_unittest.h"
#include "extensions/browser/event_router.h"
#include "extensions/browser/event_router_factory.h"
#include "extensions/browser/extension_function.h"
#include "extensions/browser/extension_function_dispatcher.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/test_event_router_observer.h"
#include "extensions/browser/test_extensions_browser_client.h"
#include "extensions/common/api/storage.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/manifest.h"
#include "extensions/common/mojom/extra_response_data.mojom.h"
#include "extensions/common/mojom/response_wrapper.mojom.h"
#include "mojo/public/cpp/base/big_buffer.h"
#include "third_party/leveldatabase/src/include/leveldb/db.h"
#include "third_party/leveldatabase/src/include/leveldb/write_batch.h"

namespace extensions {

namespace {

// Caller owns the returned object.
std::unique_ptr<KeyedService> CreateStorageFrontendForTesting(
    content::BrowserContext* context) {
  scoped_refptr<value_store::ValueStoreFactory> factory =
      new value_store::ValueStoreFactoryImpl(context->GetPath());
  return StorageFrontend::CreateForTesting(factory, context);
}

std::unique_ptr<KeyedService> BuildEventRouter(
    content::BrowserContext* context) {
  return std::make_unique<extensions::EventRouter>(context, nullptr);
}

// A fake ValueStore that can be used to mock a ValueStore for testing.
class FakeValueStore : public value_store::ValueStore {
 public:
  FakeValueStore() = default;
  // Constructor for GetBytesInUseIntOverflow test.
  explicit FakeValueStore(size_t bytes_in_use) : bytes_in_use_(bytes_in_use) {}
  // Constructor for GetOperationExceedsSizeLimit test.
  explicit FakeValueStore(base::DictValue large_value)
      : large_value_(std::move(large_value)) {}
  // Constructor for GetReadError test.
  FakeValueStore(StatusCode status_code, std::string status_message)
      : status_code_(status_code), status_message_(std::move(status_message)) {}

  // value_store::ValueStore:
  size_t GetBytesInUse(const std::string& key) override {
    return bytes_in_use_;
  }
  size_t GetBytesInUse(const std::vector<std::string>& keys) override {
    return bytes_in_use_;
  }
  size_t GetBytesInUse() override { return bytes_in_use_; }
  ReadResult Get(const std::vector<std::string>& keys) override {
    return ReadResult(large_value_.Clone(),
                      Status(status_code_, status_message_));
  }

  // The following methods are not used in tests and are not implemented.
  ReadResult GetKeys() override { NOTREACHED(); }
  ReadResult Get(const std::string& key) override { NOTREACHED(); }
  ReadResult Get() override { NOTREACHED(); }
  WriteResult Set(WriteOptions options,
                  const std::string& key,
                  const base::Value& value) override {
    NOTREACHED();
  }
  WriteResult Set(WriteOptions options,
                  const base::DictValue& values) override {
    NOTREACHED();
  }
  WriteResult Remove(const std::string& key) override { NOTREACHED(); }
  WriteResult Remove(const std::vector<std::string>& keys) override {
    NOTREACHED();
  }
  WriteResult Clear() override { NOTREACHED(); }

 private:
  size_t bytes_in_use_ = 0;
  base::DictValue large_value_;
  StatusCode status_code_ = OK;
  std::string status_message_;
};

// A fake ValueStoreCache that we can assign to a storage area in the
// StorageFrontend. This allows us to call StorageFrontend using an extension
// API and access our mock ValueStore.
class FakeValueStoreCache : public ValueStoreCache {
 public:
  explicit FakeValueStoreCache(FakeValueStore&& store)
      : store_(std::move(store)) {}

  // ValueStoreCache:
  void ShutdownOnUI() override {}
  void RunWithValueStoreForExtension(
      StorageCallback callback,
      scoped_refptr<const Extension> extension) override {
    std::move(callback).Run(&store_);
  }
  void DeleteStorageSoon(const ExtensionId& extension_id) override {}

 private:
  FakeValueStore store_;
};

}  // namespace

class StorageApiUnittest : public ApiUnitTest {
 public:
  StorageApiUnittest() = default;
  ~StorageApiUnittest() override = default;

 protected:
  void SetUp() override {
    ApiUnitTest::SetUp();

    EventRouterFactory::GetInstance()->SetTestingFactory(
        browser_context(), base::BindRepeating(&BuildEventRouter));

    // Ensure a StorageFrontend can be created on demand. The StorageFrontend
    // will be owned by the KeyedService system.
    StorageFrontend::GetFactoryInstance()->SetTestingFactory(
        browser_context(),
        base::BindRepeating(&CreateStorageFrontendForTesting));

    render_process_host_ =
        std::make_unique<content::MockRenderProcessHost>(browser_context());
  }

  void TearDown() override {
    render_process_host_.reset();
    ApiUnitTest::TearDown();
  }

  content::RenderProcessHost* render_process_host() const {
    return render_process_host_.get();
  }

  // Runs the storage.set() API function with local storage.
  void RunSetFunction(const std::string& key, const std::string& value) {
    scoped_refptr<StorageStorageAreaSetFunction> function =
        base::MakeRefCounted<StorageStorageAreaSetFunction>();
    function->set_source_context_type(mojom::ContextType::kPrivilegedExtension);
    RunFunction(function, base::StringPrintf("[\"local\", {\"%s\": \"%s\"}]",
                                             key.c_str(), value.c_str()));
  }

  testing::AssertionResult RunSetFunctionWithContextAndExpectSuccess(
      const std::string& storage_area_name,
      const std::string& key,
      const std::string& value,
      mojom::ContextType context_type) {
    scoped_refptr<StorageStorageAreaSetFunction> function =
        base::MakeRefCounted<StorageStorageAreaSetFunction>();
    function->set_source_context_type(context_type);
    function->set_extension(extension());
    std::string args = base::StringPrintf("[\"%s\", {\"%s\": \"%s\"}]",
                                          storage_area_name.c_str(),
                                          key.c_str(), value.c_str());

    api_test_utils::RunFunction(function, args, browser_context());
    std::string error = function->GetError();

    if (error.empty()) {
      return testing::AssertionSuccess();
    }
    return testing::AssertionFailure()
           << "Function failed unexpectedly for " << storage_area_name
           << " with context " << static_cast<int>(context_type)
           << ". Error: " << error;
  }

  testing::AssertionResult RunSetFunctionWithContextAndExpectError(
      const std::string& storage_area_name,
      const std::string& key,
      const std::string& value,
      mojom::ContextType context_type,
      const std::string& expected_error_substring) {
    scoped_refptr<StorageStorageAreaSetFunction> function =
        base::MakeRefCounted<StorageStorageAreaSetFunction>();
    function->set_source_context_type(context_type);
    function->set_extension(extension());
    std::string args = base::StringPrintf("[\"%s\", {\"%s\": \"%s\"}]",
                                          storage_area_name.c_str(),
                                          key.c_str(), value.c_str());

    std::string error = RunFunctionAndReturnError(function, args);
    if (error.empty()) {
      return testing::AssertionFailure()
             << "Expected error containing '" << expected_error_substring
             << "' but function succeeded for " << storage_area_name
             << " with context " << static_cast<int>(context_type);
    }
    if (error.find(expected_error_substring) != std::string::npos) {
      return testing::AssertionSuccess();
    }
    return testing::AssertionFailure()
           << "Expected error containing '" << expected_error_substring
           << "' for " << storage_area_name << " with context "
           << static_cast<int>(context_type) << " but got error: '" << error
           << "'.";
  }

  // Runs the storage.get() API function with the local storage, and populates
  // |out_value| with the string result.
  testing::AssertionResult RunGetFunction(const std::string& key,
                                          std::string* out_value) {
    scoped_refptr<StorageStorageAreaGetFunction> function =
        base::MakeRefCounted<StorageStorageAreaGetFunction>();
    function->set_source_context_type(mojom::ContextType::kPrivilegedExtension);
    std::optional<base::Value> result = RunFunctionAndReturnValue(
        function, base::StringPrintf("[\"local\", \"%s\"]", key.c_str()));
    if (!result) {
      return testing::AssertionFailure() << "No result";
    }

    const base::DictValue* dict = result->GetIfDict();
    if (!dict) {
      return testing::AssertionFailure() << *result << " was not a dictionary.";
    }

    const std::string* dict_value = dict->FindString(key);
    if (!dict_value) {
      return testing::AssertionFailure() << " could not retrieve a string from"
          << dict << " at " << key;
    }
    *out_value = *dict_value;

    return testing::AssertionSuccess();
  }

  ExtensionsAPIClient extensions_api_client_;
  std::unique_ptr<content::RenderProcessHost> render_process_host_;
};

TEST_F(StorageApiUnittest,
       StorageAreaAccessControlByContextTypeAndAccessLevel) {
  const std::string kAccessErrorMsg =
      "Access to storage is not allowed from this context.";

  const struct {
    const char* area_name;
    StorageAreaNamespace area_namespace;
  } areas_to_test[] = {
      // `local` and `sync` have similar access control logic and both have
      // untrusted access level by default. Since sync isn't available in this
      // instance of Chrome, we won't test it here.
      {"local", StorageAreaNamespace::kLocal},
      {"session", StorageAreaNamespace::kSession},
  };

  for (const auto& area_info : areas_to_test) {
    // Test Case 1: AccessLevel = TRUSTED_CONTEXTS
    storage_utils::SetAccessLevelForArea(
        extension()->id(), *browser_context(), area_info.area_namespace,
        api::storage::AccessLevel::kTrustedContexts);

    // Privileged context should succeed.
    EXPECT_TRUE(RunSetFunctionWithContextAndExpectSuccess(
        area_info.area_name, "key_priv_ok", "value",
        mojom::ContextType::kPrivilegedExtension));

    // Unprivileged context should fail and get the expected access control
    // error.
    EXPECT_TRUE(RunSetFunctionWithContextAndExpectError(
        area_info.area_name, "key_unpriv_fail", "value",
        mojom::ContextType::kUnprivilegedExtension, kAccessErrorMsg));

    // Test Case 2: AccessLevel = TRUSTED_AND_UNTRUSTED_CONTEXTS
    storage_utils::SetAccessLevelForArea(
        extension()->id(), *browser_context(), area_info.area_namespace,
        api::storage::AccessLevel::kTrustedAndUntrustedContexts);

    // Privileged context should succeed.
    EXPECT_TRUE(RunSetFunctionWithContextAndExpectSuccess(
        area_info.area_name, "key_priv_ok_all_access", "value",
        mojom::ContextType::kPrivilegedExtension));

    // Unprivileged context should also succeed.
    EXPECT_TRUE(RunSetFunctionWithContextAndExpectSuccess(
        area_info.area_name, "key_unpriv_ok_all_access", "value",
        mojom::ContextType::kUnprivilegedExtension));
  }
}

TEST_F(StorageApiUnittest, RestoreCorruptedStorage) {
  const char kKey[] = "key";
  const char kValue[] = "value";
  std::string result;

  // Do a simple set/get combo to make sure the API works.
  RunSetFunction(kKey, kValue);
  EXPECT_TRUE(RunGetFunction(kKey, &result));
  EXPECT_EQ(kValue, result);

  // Corrupt the store. This is not as pretty as ideal, because we use knowledge
  // of the underlying structure, but there's no real good way to corrupt a
  // store other than directly modifying the files.
  value_store::ValueStore* store =
      settings_test_util::GetStorage(extension_ref(), settings_namespace::LOCAL,
                                     StorageFrontend::Get(browser_context()));
  ASSERT_TRUE(store);
  // TODO(cmumford): Modify test as this requires that the factory always
  //                 creates instances of LeveldbValueStore.
  value_store::LeveldbValueStore* leveldb_store =
      static_cast<value_store::LeveldbValueStore*>(store);
  leveldb::WriteBatch batch;
  batch.Put(kKey, "[{(.*+\"\'\\");
  EXPECT_TRUE(leveldb_store->WriteToDbForTest(&batch));
  EXPECT_TRUE(leveldb_store->Get(kKey).status().IsCorrupted());

  // Running another set should end up working (even though it will restore the
  // store behind the scenes).
  RunSetFunction(kKey, kValue);
  EXPECT_TRUE(RunGetFunction(kKey, &result));
  EXPECT_EQ(kValue, result);
}

TEST_F(StorageApiUnittest, StorageAreaOnChanged) {
  TestEventRouterObserver event_observer(EventRouter::Get(browser_context()));

  EventRouter* event_router = EventRouter::Get(browser_context());
  event_router->AddEventListener(api::storage::OnChanged::kEventName,
                                 render_process_host(), extension()->id());
  event_router->AddEventListener("storage.local.onChanged",
                                 render_process_host(), extension()->id());

  RunSetFunction("key", "value");
  EXPECT_EQ(2u, event_observer.events().size());

  EXPECT_TRUE(
      event_observer.events().contains(api::storage::OnChanged::kEventName));
  EXPECT_TRUE(event_observer.events().contains("storage.local.onChanged"));
}

// Test that no event is dispatched if no listener is added.
TEST_F(StorageApiUnittest, StorageAreaOnChangedNoListener) {
  TestEventRouterObserver event_observer(EventRouter::Get(browser_context()));

  RunSetFunction("key", "value");
  EXPECT_EQ(0u, event_observer.events().size());
}

// Test that no event is dispatched if a listener for a different extension is
// added.
TEST_F(StorageApiUnittest, StorageAreaOnChangedOtherListener) {
  TestEventRouterObserver event_observer(EventRouter::Get(browser_context()));

  EventRouter* event_router = EventRouter::Get(browser_context());
  std::string other_listener_id =
      crx_file::id_util::GenerateId("other-listener");
  event_router->AddEventListener(api::storage::OnChanged::kEventName,
                                 render_process_host(), other_listener_id);
  event_router->AddEventListener("storage.local.onChanged",
                                 render_process_host(), other_listener_id);

  RunSetFunction("key", "value");
  EXPECT_EQ(0u, event_observer.events().size());
}

TEST_F(StorageApiUnittest, StorageAreaOnChangedOnlyOneListener) {
  TestEventRouterObserver event_observer(EventRouter::Get(browser_context()));

  EventRouter* event_router = EventRouter::Get(browser_context());
  event_router->AddEventListener(api::storage::OnChanged::kEventName,
                                 render_process_host(), extension()->id());

  RunSetFunction("key", "value");
  EXPECT_EQ(1u, event_observer.events().size());

  EXPECT_TRUE(
      event_observer.events().contains(api::storage::OnChanged::kEventName));
}

// This is a regression test for crbug.com/1483828.
TEST_F(StorageApiUnittest, GetBytesInUseIntOverflow) {
  static constexpr struct TestCase {
    size_t bytes_in_use;
    double result;
  } test_cases[] = {
      {1, 1.0},
      {std::numeric_limits<int>::max(), std::numeric_limits<int>::max()},
      // Test the overflow case from the bug. It's enough to have a value
      // that exceeds the max value that an int can represent.
      {static_cast<size_t>(std::numeric_limits<int>::max()) + 1,
       static_cast<size_t>(std::numeric_limits<int>::max()) + 1}};

  StorageFrontend* frontend = StorageFrontend::Get(browser_context());

  for (const auto& test_case : test_cases) {
    FakeValueStore value_store(test_case.bytes_in_use);
    frontend->SetCacheForTesting(
        settings_namespace::Namespace::LOCAL,
        std::make_unique<FakeValueStoreCache>(std::move(value_store)));

    auto function =
        base::MakeRefCounted<StorageStorageAreaGetBytesInUseFunction>();

    function->set_extension(extension());
    function->set_source_context_type(mojom::ContextType::kPrivilegedExtension);

    std::optional<base::Value> result =
        api_test_utils::RunFunctionAndReturnSingleResult(
            function, base::ListValue().Append("local").Append(base::Value()),
            browser_context());
    ASSERT_TRUE(result);
    ASSERT_TRUE(result->is_double());
    EXPECT_EQ(test_case.result, result->GetDouble());
    frontend->DisableStorageForTesting(settings_namespace::Namespace::LOCAL);
  }
}

// Runs a test with `kExtensionStorageGetOffThread` disabled and enabled.
class StorageApiOffThreadTest : public StorageApiUnittest,
                                public testing::WithParamInterface<bool> {
 public:
  StorageApiOffThreadTest() {
    feature_list_.InitWithFeatureState(
        extensions_features::kExtensionStorageGetOffThread, GetParam());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         StorageApiOffThreadTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "OffThread" : "UIThread";
                         });

TEST_P(StorageApiOffThreadTest, GetOperationExceedsSizeLimit) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitFromCommandLine("EnforceStorageGetSizeLimit", "");

  constexpr size_t kMaxSingleGetSizeBytes = 512 * 1024 * 1024;
  base::DictValue dict;
  dict.Set("kKeyWithLargeValue", std::string(kMaxSingleGetSizeBytes, 'a'));

  StorageFrontend* frontend = StorageFrontend::Get(browser_context());
  frontend->SetCacheForTesting(
      settings_namespace::Namespace::LOCAL,
      std::make_unique<FakeValueStoreCache>(FakeValueStore(std::move(dict))));

  auto function = base::MakeRefCounted<StorageStorageAreaGetFunction>();
  function->set_extension(extension());
  function->set_source_context_type(mojom::ContextType::kPrivilegedExtension);

  std::string error = api_test_utils::RunFunctionAndReturnError(
      function, "[\"local\", \"kKeyWithLargeValue\"]", browser_context());

  const std::string expected_error_substring = "exceeds the maximum limit";
  EXPECT_TRUE(error.contains(expected_error_substring));

  frontend->DisableStorageForTesting(settings_namespace::Namespace::LOCAL);
}

// Verifies that a `storage.get()` read error results in an error response
// with the store's message, and in a UMA sample with the store's status.
TEST_P(StorageApiOffThreadTest, GetReadError) {
  constexpr char kErrorMessage[] = "Read failed";
  base::HistogramTester histogram_tester;

  StorageFrontend* frontend = StorageFrontend::Get(browser_context());
  frontend->SetCacheForTesting(
      settings_namespace::Namespace::LOCAL,
      std::make_unique<FakeValueStoreCache>(
          FakeValueStore(value_store::ValueStore::OTHER_ERROR, kErrorMessage)));

  auto function = base::MakeRefCounted<StorageStorageAreaGetFunction>();
  function->set_extension(extension());
  function->set_source_context_type(mojom::ContextType::kPrivilegedExtension);
  EXPECT_EQ(kErrorMessage,
            api_test_utils::RunFunctionAndReturnError(
                function, "[\"local\", \"key\"]", browser_context()));
  histogram_tester.ExpectUniqueSample(
      "Extensions.Database.Local.StatusCodeByOperation.get",
      value_store::ValueStore::OTHER_ERROR, 1);

  frontend->DisableStorageForTesting(settings_namespace::Namespace::LOCAL);
}

namespace {

using ResponseTupleFuture =
    base::test::TestFuture<ExtensionFunction::ResponseType,
                           mojom::ResponseWrapperPtr,
                           const std::string&,
                           mojom::ExtraResponseDataPtr>;

void StartStorageFunction(scoped_refptr<SettingsFunction> function,
                          scoped_refptr<const Extension> extension,
                          ExtensionFunctionDispatcher& dispatcher,
                          base::ListValue args,
                          ResponseTupleFuture& response_future) {
  function->set_extension(std::move(extension));
  function->SetDispatcher(dispatcher.AsWeakPtr());
  function->set_source_context_type(mojom::ContextType::kPrivilegedExtension);
  function->set_has_callback(true);
  function->SetArgs(std::move(args));
  function->set_response_callback(response_future.GetCallback());
  function->RunWithValidation().Execute();
}

// Returns the dictionary carried by `response_wrapper`, the response to a
// `storage.get()` call, whether it is a JSON object or a one-element list.
base::DictValue UnpackSingleDictResponse(
    const mojom::ResponseWrapperPtr& response_wrapper) {
  if (response_wrapper->is_json()) {
    std::optional<base::Value> parsed = base::JSONReader::Read(
        base::as_string_view(base::span(response_wrapper->get_json())),
        base::JSON_PARSE_RFC);
    CHECK(parsed.has_value());
    return std::move(*parsed).TakeDict();
  }
  CHECK(response_wrapper->is_list());
  CHECK_EQ(1u, response_wrapper->get_list().size());
  return response_wrapper->get_list()[0].Clone().TakeDict();
}

}  // namespace

// Verifies the content and form of `storage.get()` responses.
TEST_P(StorageApiOffThreadTest, GetResponse) {
  const bool off_thread = GetParam();
  ExtensionFunctionDispatcher dispatcher(browser_context());
  scoped_refptr<const Extension> unlimited_extension =
      ExtensionBuilder("UnlimitedStorageExt")
          .AddAPIPermission("storage")
          .AddAPIPermission("unlimitedStorage")
          .Build();
  ExtensionRegistry::Get(browser_context())->AddEnabled(unlimited_extension);

  // Longer than `BigBuffer::kMaxInlineBytes`, so that a JSON response which
  // contains it is backed by shared memory.
  const std::string large_value(mojo_base::BigBuffer::kMaxInlineBytes + 1024,
                                'x');

  // Store `large_value` and a dictionary in local storage.
  {
    ResponseTupleFuture set_future;
    base::DictValue to_store;
    to_store.Set("stored_key", large_value);
    to_store.Set("nested_key",
                 base::DictValue().Set("count", 42).Set("flag", true));
    StartStorageFunction(
        base::MakeRefCounted<StorageStorageAreaSetFunction>(),
        unlimited_extension, dispatcher,
        base::ListValue().Append("local").Append(std::move(to_store)),
        set_future);
    auto [type, wrapper, error, extra] = set_future.Take();
    ASSERT_EQ(ExtensionFunction::ResponseType::kSucceeded, type) << error;
  }

  // 1. Large `get(defaults)` uses shared-memory JSON when `off_thread` is
  // enabled and `ListValue` when disabled, merging stored values over
  // defaults (and a stored dictionary into a default dictionary, like
  // `base::DictValue::Merge()`) and emitting LevelDB status UMA.
  {
    base::HistogramTester histogram_tester;
    ResponseTupleFuture get_future;
    base::DictValue defaults;
    defaults.Set("stored_key", base::DictValue().Set("default", "overwritten"));
    defaults.Set("missing_key", "default_kept");
    defaults.Set("nested_key",
                 base::DictValue().Set("count", 0).Set("default", "kept"));
    StartStorageFunction(
        base::MakeRefCounted<StorageStorageAreaGetFunction>(),
        unlimited_extension, dispatcher,
        base::ListValue().Append("local").Append(std::move(defaults)),
        get_future);
    auto [type, wrapper, error, extra] = get_future.Take();
    ASSERT_EQ(ExtensionFunction::ResponseType::kSucceeded, type) << error;
    ASSERT_EQ(off_thread, wrapper->is_json());
    base::DictValue dict = UnpackSingleDictResponse(wrapper);
    if (off_thread) {
      EXPECT_EQ(mojo_base::BigBuffer::StorageType::kSharedMemory,
                wrapper->get_json().storage_type());
      // The JSON is the same as if `dict` had been serialized.
      EXPECT_EQ(base::WriteJson(dict).value(),
                base::as_string_view(base::span(wrapper->get_json())));
    }
    EXPECT_EQ(3u, dict.size());
    EXPECT_EQ(large_value, dict.FindStr("stored_key"));
    EXPECT_EQ("default_kept", dict.FindStr("missing_key"));
    EXPECT_EQ(base::DictValue()
                  .Set("count", 42)
                  .Set("default", "kept")
                  .Set("flag", true),
              *dict.FindDict("nested_key"));
    histogram_tester.ExpectUniqueSample(
        "Extensions.Database.Local.StatusCodeByOperation.get",
        value_store::ValueStore::StatusCode::OK, 1);
    if (off_thread) {
      histogram_tester.ExpectUniqueSample(
          "Extensions.Storage.GetHasBinaryDefault", false, 1);
    } else {
      histogram_tester.ExpectTotalCount(
          "Extensions.Storage.GetHasBinaryDefault", 0);
    }
  }

  // 2. A binary value in `defaults`, which JSON can't represent, results in a
  // `ListValue` response, whether or not a stored value replaces it.
  {
    base::HistogramTester histogram_tester;
    const base::Value::BlobStorage kBlob = {1, 2, 3, 4};
    ResponseTupleFuture binary_kept_future;
    base::DictValue defaults_with_missing_binary;
    defaults_with_missing_binary.Set("stored_key",
                                     base::Value(base::Value::BlobStorage()));
    defaults_with_missing_binary.Set("missing_binary", base::Value(kBlob));
    StartStorageFunction(base::MakeRefCounted<StorageStorageAreaGetFunction>(),
                         unlimited_extension, dispatcher,
                         base::ListValue().Append("local").Append(
                             std::move(defaults_with_missing_binary)),
                         binary_kept_future);
    auto [type, wrapper, error, extra] = binary_kept_future.Take();
    ASSERT_EQ(ExtensionFunction::ResponseType::kSucceeded, type) << error;
    ASSERT_TRUE(wrapper->is_list());
    const base::DictValue& dict = wrapper->get_list()[0].GetDict();
    EXPECT_EQ(large_value, dict.FindStr("stored_key"));
    ASSERT_TRUE(dict.FindBlob("missing_binary"));
    EXPECT_EQ(kBlob, *dict.FindBlob("missing_binary"));

    ResponseTupleFuture binary_overwritten_future;
    base::DictValue defaults_overwritten;
    defaults_overwritten.Set(
        "stored_key", base::ListValue().Append(
                          base::DictValue().Set("blob", base::Value(kBlob))));
    StartStorageFunction(base::MakeRefCounted<StorageStorageAreaGetFunction>(),
                         unlimited_extension, dispatcher,
                         base::ListValue().Append("local").Append(
                             std::move(defaults_overwritten)),
                         binary_overwritten_future);
    auto [type2, wrapper2, error2, extra2] = binary_overwritten_future.Take();
    ASSERT_EQ(ExtensionFunction::ResponseType::kSucceeded, type2) << error2;
    ASSERT_TRUE(wrapper2->is_list());
    EXPECT_EQ(base::DictValue().Set("stored_key", large_value),
              wrapper2->get_list()[0].GetDict());
    if (off_thread) {
      histogram_tester.ExpectUniqueSample(
          "Extensions.Storage.GetHasBinaryDefault", true, 2);
    } else {
      histogram_tester.ExpectTotalCount(
          "Extensions.Storage.GetHasBinaryDefault", 0);
    }
  }

  // 3. `storage.session` stays on the UI-thread `ListValue` path.
  {
    ResponseTupleFuture session_set_future;
    StartStorageFunction(base::MakeRefCounted<StorageStorageAreaSetFunction>(),
                         unlimited_extension, dispatcher,
                         base::ListValue().Append("session").Append(
                             base::DictValue().Set("s_key", "s_val")),
                         session_set_future);
    ASSERT_EQ(ExtensionFunction::ResponseType::kSucceeded,
              std::get<0>(session_set_future.Take()));

    ResponseTupleFuture session_get_future;
    StartStorageFunction(base::MakeRefCounted<StorageStorageAreaGetFunction>(),
                         unlimited_extension, dispatcher,
                         base::ListValue().Append("session").Append("s_key"),
                         session_get_future);
    auto [type, wrapper, error, extra] = session_get_future.Take();
    ASSERT_EQ(ExtensionFunction::ResponseType::kSucceeded, type) << error;
    ASSERT_TRUE(wrapper->is_list());
    EXPECT_EQ(base::DictValue().Set("s_key", "s_val"),
              wrapper->get_list()[0].GetDict());
  }

  // 4. Pipelined `set` -> `get` -> `set` -> `get` -> `remove` -> `get`
  // preserves strict FIFO ordering.
  {
    ResponseTupleFuture set1_future;
    ResponseTupleFuture get1_future;
    ResponseTupleFuture set2_future;
    ResponseTupleFuture get2_future;
    ResponseTupleFuture remove_future;
    ResponseTupleFuture get3_future;

    StartStorageFunction(base::MakeRefCounted<StorageStorageAreaSetFunction>(),
                         unlimited_extension, dispatcher,
                         base::ListValue().Append("local").Append(
                             base::DictValue().Set("fifo_key", "first")),
                         set1_future);
    StartStorageFunction(base::MakeRefCounted<StorageStorageAreaGetFunction>(),
                         unlimited_extension, dispatcher,
                         base::ListValue().Append("local").Append("fifo_key"),
                         get1_future);
    StartStorageFunction(base::MakeRefCounted<StorageStorageAreaSetFunction>(),
                         unlimited_extension, dispatcher,
                         base::ListValue().Append("local").Append(
                             base::DictValue().Set("fifo_key", "second")),
                         set2_future);
    StartStorageFunction(base::MakeRefCounted<StorageStorageAreaGetFunction>(),
                         unlimited_extension, dispatcher,
                         base::ListValue().Append("local").Append("fifo_key"),
                         get2_future);
    StartStorageFunction(
        base::MakeRefCounted<StorageStorageAreaRemoveFunction>(),
        unlimited_extension, dispatcher,
        base::ListValue().Append("local").Append("fifo_key"), remove_future);
    StartStorageFunction(base::MakeRefCounted<StorageStorageAreaGetFunction>(),
                         unlimited_extension, dispatcher,
                         base::ListValue().Append("local").Append(
                             base::DictValue().Set("fifo_key", "absent")),
                         get3_future);

    ASSERT_EQ(ExtensionFunction::ResponseType::kSucceeded,
              std::get<0>(set1_future.Take()));
    ASSERT_EQ(ExtensionFunction::ResponseType::kSucceeded,
              std::get<0>(set2_future.Take()));
    ASSERT_EQ(ExtensionFunction::ResponseType::kSucceeded,
              std::get<0>(remove_future.Take()));

    auto expect_get_result = [&](ResponseTupleFuture& future,
                                 std::string_view expected_value) {
      auto [type, wrapper, error, extra] = future.Take();
      ASSERT_EQ(ExtensionFunction::ResponseType::kSucceeded, type) << error;
      ASSERT_EQ(off_thread, wrapper->is_json());
      if (off_thread) {
        EXPECT_EQ(mojo_base::BigBuffer::StorageType::kBytes,
                  wrapper->get_json().storage_type());
      }
      EXPECT_EQ(expected_value,
                UnpackSingleDictResponse(wrapper).FindStr("fifo_key"));
    };
    expect_get_result(get1_future, "first");
    expect_get_result(get2_future, "second");
    expect_get_result(get3_future, "absent");
  }
}

// Verifies that destroying a `StorageFrontend` before the backend read
// replies cancels the `GetValuesAsJson()` callback.
TEST_F(StorageApiUnittest, GetValuesAsJsonCancelledWhenFrontendDestroyed) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  auto standalone_frontend = StorageFrontend::CreateForTesting(
      base::MakeRefCounted<value_store::ValueStoreFactoryImpl>(
          temp_dir.GetPath()),
      browser_context());
  bool callback_ran = false;
  standalone_frontend->GetValuesAsJson(
      extension(), StorageAreaNamespace::kLocal, /*keys=*/std::nullopt,
      /*defaults=*/std::nullopt,
      base::BindLambdaForTesting(
          [&](StorageFrontend::GetAsJsonResult) { callback_ran = true; }));
  standalone_frontend.reset();
  content::RunAllTasksUntilIdle();
  EXPECT_FALSE(callback_ran);
}

TEST_F(StorageApiUnittest, UnlimitedStorageBypassesQuotaAndUpdatesUsage) {
  value_store::TestingValueStore store;
  store.SetQuotaLimits({10, 10, 1});
  WeakUnlimitedSettingsStorage unlimited_storage(&store);

  base::Value byte_value_1(1);
  base::Value byte_value_16("sixteen bytes.");
  EXPECT_TRUE(
      unlimited_storage
          .Set(value_store::ValueStore::DEFAULTS, "u_key", byte_value_16)
          .status()
          .ok());
  EXPECT_EQ(21u, store.GetBytesInUse("u_key"));

  base::DictValue dict;
  dict.Set("uk1", byte_value_16.Clone());
  dict.Set("uk2", byte_value_1.Clone());
  EXPECT_TRUE(unlimited_storage.Set(value_store::ValueStore::DEFAULTS, dict)
                  .status()
                  .ok());
  EXPECT_EQ(44u, store.GetBytesInUse());
}

}  // namespace extensions
