// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/storage/cached_storage_area.h"

#include <tuple>

#include "base/memory/scoped_refptr.h"
#include "base/token.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/scheduler/test/renderer_scheduler_test_support.h"
#include "third_party/blink/renderer/core/frame/frame_test_helpers.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/modules/storage/storage_controller.h"
#include "third_party/blink/renderer/modules/storage/storage_namespace.h"
#include "third_party/blink/renderer/modules/storage/testing/fake_area_source.h"
#include "third_party/blink/renderer/modules/storage/testing/mock_storage_area.h"
#include "third_party/blink/renderer/platform/testing/scoped_mocked_url.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"

namespace blink {

using FormatOption = CachedStorageArea::FormatOption;
using ::testing::ElementsAre;
using ::testing::UnorderedElementsAre;

class CachedStorageAreaTest : public testing::Test {
 public:
  const String kKey = "key";
  const String kValue = "value";
  const String kValue2 = "another value";
  const std::string kRootString = "http://dom_storage/";
  const KURL kRootUrl = KURL(kRootString.c_str());
  const BlinkStorageKey kRootStorageKey =
      BlinkStorageKey::CreateFromStringForTesting(kRootString.c_str());
  const std::string kPageString = "http://dom_storage/page";
  const KURL kPageUrl = KURL(kPageString.c_str());
  const std::string kPageString2 = "http://dom_storage/other_page";
  const KURL kPageUrl2 = KURL(kPageString2.c_str());
  const base::Token kRemoteSourceId{1234, 0};

  void SetUp() override {
    const CachedStorageArea::AreaType area_type =
        IsSessionStorage() ? CachedStorageArea::AreaType::kSessionStorage
                           : CachedStorageArea::AreaType::kLocalStorage;
    test::ScopedMockedURLLoad scoped_mocked_url_load_root(
        kRootUrl, test::CoreTestDataPath("foo.html"));
    LocalDOMWindow* local_dom_window_root =
        To<LocalDOMWindow>(web_view_helper_root_.InitializeAndLoad(kRootString)
                               ->GetPage()
                               ->MainFrame()
                               ->DomWindow());
    cached_area_ = base::MakeRefCounted<CachedStorageArea>(
        area_type, kRootStorageKey, local_dom_window_root, nullptr,
        /*is_session_storage_for_prerendering=*/false);
    cached_area_->SetRemoteAreaForTesting(
        mock_storage_area_.GetInterfaceRemote());
    test::ScopedMockedURLLoad scoped_mocked_url_load(
        kPageUrl, test::CoreTestDataPath("foo.html"));
    LocalDOMWindow* local_dom_window =
        To<LocalDOMWindow>(web_view_helper_.InitializeAndLoad(kPageString)
                               ->GetPage()
                               ->MainFrame()
                               ->DomWindow());
    source_area_ =
        MakeGarbageCollected<FakeAreaSource>(kPageUrl, local_dom_window);
    source_area_id_ = cached_area_->RegisterSource(source_area_);
    test::ScopedMockedURLLoad scoped_mocked_url_load2(
        kPageUrl2, test::CoreTestDataPath("foo.html"));
    LocalDOMWindow* local_dom_window2 =
        To<LocalDOMWindow>(web_view_helper2_.InitializeAndLoad(kPageString2)
                               ->GetPage()
                               ->MainFrame()
                               ->DomWindow());
    source_area2_ =
        MakeGarbageCollected<FakeAreaSource>(kPageUrl2, local_dom_window2);
    source_area2_id_ = cached_area_->RegisterSource(source_area2_);
  }

  virtual bool IsSessionStorage() { return false; }

  static bool IsCacheLoaded(const CachedStorageArea& area) {
    return area.map_.get();
  }

  bool IsCacheLoaded() const { return IsCacheLoaded(*cached_area_); }

  static bool IsIgnoringKeyMutations(const CachedStorageArea& area,
                                     const String& key) {
    return area.pending_mutations_by_key_.Contains(key);
  }

  bool IsIgnoringKeyMutations(const String& key) const {
    return IsIgnoringKeyMutations(*cached_area_, key);
  }

  static bool HasPendingMutationsForSource(const CachedStorageArea& area,
                                           const base::Token& source_id) {
    return area.pending_mutations_by_source_.contains(source_id);
  }

  bool HasPendingMutationsForSource(const base::Token& source_id) const {
    return HasPendingMutationsForSource(*cached_area_, source_id);
  }

  static base::Token GetSourceId(const CachedStorageArea& area,
                                 CachedStorageArea::Source* source) {
    return area.areas_->at(source);
  }

  base::Token GetSourceId(CachedStorageArea::Source* source) const {
    return GetSourceId(*cached_area_, source);
  }

  bool ShouldSendOldValueOnMutations() const {
    return cached_area_->should_send_old_value_on_mutations_;
  }

  static bool IsObserverBound(const CachedStorageArea& area) {
    return area.receiver_.is_bound();
  }

  static Vector<uint8_t> StringToUint8Vector(const String& input,
                                             FormatOption format) {
    return CachedStorageArea::StringToUint8Vector(input, format);
  }

  static String Uint8VectorToString(const Vector<uint8_t>& input,
                                    FormatOption format) {
    return CachedStorageArea::Uint8VectorToString(input, format);
  }

  Vector<uint8_t> KeyToUint8Vector(const String& key) {
    return StringToUint8Vector(
        key, IsSessionStorage() ? FormatOption::kSessionStorageForceUTF8
                                : FormatOption::kLocalStorageDetectFormat);
  }

  Vector<uint8_t> ValueToUint8Vector(const String& value) {
    return StringToUint8Vector(
        value, IsSessionStorage() ? FormatOption::kSessionStorageForceUTF16
                                  : FormatOption::kLocalStorageDetectFormat);
  }

  String KeyFromUint8Vector(const Vector<uint8_t>& key) {
    return Uint8VectorToString(
        key, IsSessionStorage() ? FormatOption::kSessionStorageForceUTF8
                                : FormatOption::kLocalStorageDetectFormat);
  }

  String ValueFromUint8Vector(const Vector<uint8_t>& value) {
    return Uint8VectorToString(
        value, IsSessionStorage() ? FormatOption::kSessionStorageForceUTF16
                                  : FormatOption::kLocalStorageDetectFormat);
  }

  MockStorageArea::ObservedPut ObservedPut(
      const String& key,
      const String& value,
      mojom::blink::StorageAreaSourcePtr source) {
    return MockStorageArea::ObservedPut(
        KeyToUint8Vector(key), ValueToUint8Vector(value), std::move(source));
  }

  MockStorageArea::ObservedDelete ObservedDelete(
      const String& key,
      mojom::blink::StorageAreaSourcePtr source) {
    return MockStorageArea::ObservedDelete(KeyToUint8Vector(key),
                                           std::move(source));
  }

  FakeAreaSource::Event Event(const String& key,
                              const String& old_value,
                              const String& new_value) {
    return FakeAreaSource::Event{key, old_value, new_value, NullUrl()};
  }

  void InjectKeyValue(const String& key, const String& value) {
    mock_storage_area_.InjectKeyValue(KeyToUint8Vector(key),
                                      ValueToUint8Vector(value));
  }

  mojom::blink::StorageAreaSourcePtr MakeSource(const KURL& url,
                                                const base::Token& id) {
    return mojom::blink::StorageAreaSource::New(url, id);
  }

  mojom::blink::StorageAreaSourcePtr LocalSource() {
    return MakeSource(kPageUrl, source_area_id_);
  }

  mojom::blink::StorageAreaSourcePtr RemoteSource() {
    return MakeSource(kPageUrl2, kRemoteSourceId);
  }

 protected:
  test::TaskEnvironment task_environment_;
  MockStorageArea mock_storage_area_;
  Persistent<FakeAreaSource> source_area_;
  Persistent<FakeAreaSource> source_area2_;
  scoped_refptr<CachedStorageArea> cached_area_;
  base::Token source_area_id_;
  base::Token source_area2_id_;
  frame_test_helpers::WebViewHelper web_view_helper_root_;
  frame_test_helpers::WebViewHelper web_view_helper_;
  frame_test_helpers::WebViewHelper web_view_helper2_;
};

class CachedStorageAreaTestWithParam
    : public CachedStorageAreaTest,
      public testing::WithParamInterface<bool> {
 public:
  bool IsSessionStorage() override { return GetParam(); }
};

INSTANTIATE_TEST_SUITE_P(CachedStorageAreaTest,
                         CachedStorageAreaTestWithParam,
                         ::testing::Bool());

TEST_P(CachedStorageAreaTestWithParam, Basics) {
  EXPECT_FALSE(IsCacheLoaded());

  EXPECT_EQ(0u, cached_area_->GetLength());
  EXPECT_TRUE(cached_area_->SetItem(kKey, kValue, source_area_));
  EXPECT_EQ(1u, cached_area_->GetLength());
  EXPECT_EQ(kKey, cached_area_->GetKey(0));
  EXPECT_EQ(kValue, cached_area_->GetItem(kKey));
  cached_area_->RemoveItem(kKey, source_area_);
  EXPECT_EQ(0u, cached_area_->GetLength());

  mock_storage_area_.Flush();
  EXPECT_EQ(1u, mock_storage_area_.observer_count());
}

TEST_P(CachedStorageAreaTestWithParam, GetLength) {
  // Expect GetLength to load the cache.
  EXPECT_FALSE(IsCacheLoaded());
  EXPECT_EQ(0u, cached_area_->GetLength());
  EXPECT_TRUE(IsCacheLoaded());
  EXPECT_EQ(1, mock_storage_area_.observed_get_alls());
}

TEST_P(CachedStorageAreaTestWithParam, GetKey) {
  // Expect GetKey to load the cache.
  EXPECT_FALSE(IsCacheLoaded());
  EXPECT_TRUE(cached_area_->GetKey(2).IsNull());
  EXPECT_TRUE(IsCacheLoaded());
  EXPECT_EQ(1, mock_storage_area_.observed_get_alls());
}

TEST_P(CachedStorageAreaTestWithParam, GetItem) {
  // Expect GetItem to load the cache.
  EXPECT_FALSE(IsCacheLoaded());
  EXPECT_TRUE(cached_area_->GetItem(kKey).IsNull());
  EXPECT_TRUE(IsCacheLoaded());
  EXPECT_EQ(1, mock_storage_area_.observed_get_alls());
}

TEST_P(CachedStorageAreaTestWithParam, SetItem) {
  // Expect SetItem to load the cache and then generate a change event.
  EXPECT_FALSE(IsCacheLoaded());
  EXPECT_TRUE(cached_area_->SetItem(kKey, kValue, source_area_));
  EXPECT_TRUE(IsCacheLoaded());
  EXPECT_EQ(1, mock_storage_area_.observed_get_alls());

  mock_storage_area_.Flush();
  EXPECT_THAT(mock_storage_area_.observed_puts(),
              ElementsAre(ObservedPut(kKey, kValue, LocalSource())));

  EXPECT_TRUE(source_area_->events.empty());
  if (IsSessionStorage()) {
    ASSERT_EQ(1u, source_area2_->events.size());
    EXPECT_EQ(kKey, source_area2_->events[0].key);
    EXPECT_TRUE(source_area2_->events[0].old_value.IsNull());
    EXPECT_EQ(kValue, source_area2_->events[0].new_value);
    EXPECT_EQ(kPageUrl, source_area2_->events[0].url);
  } else {
    EXPECT_TRUE(source_area2_->events.empty());
  }
}

TEST_P(CachedStorageAreaTestWithParam, Clear_AlreadyEmpty) {
  // Clear, we expect just the one call to clear in the db since
  // there's no need to load the data prior to deleting it.
  // Except if we're testing session storage, in which case we also expect a
  // load call first, since it needs that for event dispatching.
  EXPECT_FALSE(IsCacheLoaded());
  cached_area_->Clear(source_area_);
  mock_storage_area_.Flush();
  EXPECT_TRUE(IsCacheLoaded());
  ASSERT_EQ(1u, mock_storage_area_.observed_delete_alls().size());
  EXPECT_EQ(LocalSource(), mock_storage_area_.observed_delete_alls()[0]);
  if (IsSessionStorage()) {
    EXPECT_EQ(1, mock_storage_area_.observed_get_alls());
  } else {
    EXPECT_EQ(0, mock_storage_area_.observed_get_alls());
  }

  // Neither should have events since area was already empty.
  EXPECT_TRUE(source_area_->events.empty());
  EXPECT_TRUE(source_area2_->events.empty());
}

TEST_P(CachedStorageAreaTestWithParam, Clear_WithData) {
  InjectKeyValue(kKey, kValue);

  EXPECT_FALSE(IsCacheLoaded());
  cached_area_->Clear(source_area_);
  mock_storage_area_.Flush();
  EXPECT_TRUE(IsCacheLoaded());
  ASSERT_EQ(1u, mock_storage_area_.observed_delete_alls().size());
  EXPECT_EQ(LocalSource(), mock_storage_area_.observed_delete_alls()[0]);
  if (IsSessionStorage()) {
    EXPECT_EQ(1, mock_storage_area_.observed_get_alls());
  } else {
    EXPECT_EQ(0, mock_storage_area_.observed_get_alls());
  }

  EXPECT_TRUE(source_area_->events.empty());
  if (IsSessionStorage()) {
    ASSERT_EQ(1u, source_area2_->events.size());
    EXPECT_TRUE(source_area2_->events[0].key.IsNull());
    EXPECT_TRUE(source_area2_->events[0].old_value.IsNull());
    EXPECT_TRUE(source_area2_->events[0].new_value.IsNull());
    EXPECT_EQ(kPageUrl, source_area2_->events[0].url);
  } else {
    EXPECT_TRUE(source_area2_->events.empty());
  }
}

TEST_P(CachedStorageAreaTestWithParam, RemoveItem_NothingToRemove) {
  // RemoveItem with nothing to remove, expect just one call to load.
  EXPECT_FALSE(IsCacheLoaded());
  cached_area_->RemoveItem(kKey, source_area_);
  mock_storage_area_.Flush();
  EXPECT_TRUE(IsCacheLoaded());
  EXPECT_EQ(1, mock_storage_area_.observed_get_alls());
  EXPECT_TRUE(mock_storage_area_.observed_deletes().empty());

  // Neither should have events since area was already empty.
  EXPECT_TRUE(source_area_->events.empty());
  EXPECT_TRUE(source_area2_->events.empty());
}

TEST_P(CachedStorageAreaTestWithParam, RemoveItem) {
  // RemoveItem with something to remove, expect a call to load followed
  // by a call to remove.
  InjectKeyValue(kKey, kValue);

  EXPECT_FALSE(IsCacheLoaded());
  cached_area_->RemoveItem(kKey, source_area_);
  mock_storage_area_.Flush();
  EXPECT_TRUE(IsCacheLoaded());
  EXPECT_EQ(1, mock_storage_area_.observed_get_alls());
  EXPECT_THAT(mock_storage_area_.observed_deletes(),
              ElementsAre(ObservedDelete(kKey, LocalSource())));

  EXPECT_TRUE(source_area_->events.empty());
  if (IsSessionStorage()) {
    ASSERT_EQ(1u, source_area2_->events.size());
    EXPECT_EQ(kKey, source_area2_->events[0].key);
    EXPECT_EQ(kValue, source_area2_->events[0].old_value);
    EXPECT_TRUE(source_area2_->events[0].new_value.IsNull());
    EXPECT_EQ(kPageUrl, source_area2_->events[0].url);
  } else {
    EXPECT_TRUE(source_area2_->events.empty());
  }
}

TEST_P(CachedStorageAreaTestWithParam, BrowserDisconnect) {
  InjectKeyValue(kKey, kValue);

  // GetLength to prime the cache.
  EXPECT_EQ(1u, cached_area_->GetLength());
  EXPECT_TRUE(IsCacheLoaded());
  mock_storage_area_.ResetObservations();

  // Now disconnect the pipe from the browser, simulating situations where the
  // browser might be forced to destroy the LevelDBWrapperImpl.
  mock_storage_area_.CloseAllBindings();

  // Getters should still function.
  EXPECT_EQ(1u, cached_area_->GetLength());
  EXPECT_EQ(kValue, cached_area_->GetItem(kKey));

  // And setters should also still function.
  cached_area_->RemoveItem(kKey, source_area_);
  EXPECT_EQ(0u, cached_area_->GetLength());
  EXPECT_TRUE(cached_area_->GetItem(kKey).IsNull());
}

TEST_P(CachedStorageAreaTestWithParam, ResetConnectionWithNoDelta) {
  const String kKey1 = "key1";
  const String kValue1 = "value1";
  const String kKey2 = "key2";
  const String kValue2 = "value2";
  InjectKeyValue(kKey1, kValue1);
  InjectKeyValue(kKey2, kValue2);

  // Prime the cache.
  EXPECT_EQ(2u, cached_area_->GetLength());
  EXPECT_TRUE(IsCacheLoaded());
  EXPECT_EQ(1, mock_storage_area_.observed_get_alls());

  // Simulate a connection reset, which should always re-initialize the local
  // cache.
  cached_area_->ResetConnection(mock_storage_area_.GetInterfaceRemote());
  EXPECT_TRUE(IsCacheLoaded());
  EXPECT_EQ(2, mock_storage_area_.observed_get_alls());
  EXPECT_EQ(2u, cached_area_->GetLength());

  // Cached values should be unchanged for both Session and Local Storage.
  EXPECT_EQ(kValue1, cached_area_->GetItem(kKey1));
  EXPECT_EQ(kValue2, cached_area_->GetItem(kKey2));

  // There should be no observed operations on the backend.
  mock_storage_area_.Flush();
  EXPECT_TRUE(mock_storage_area_.observed_puts().empty());
  EXPECT_TRUE(mock_storage_area_.observed_deletes().empty());

  // There should also be no generated storage events.
  EXPECT_TRUE(source_area_->events.empty());
}

TEST_P(CachedStorageAreaTestWithParam, ResetConnectionWithKeyDiff) {
  const String kKey1 = "key1";
  const String kValue1 = "value1";
  const String kKey2 = "key2";
  const String kCachedValue2 = "cached_value2";
  const String kPersistedValue2 = "persisted_value2";
  InjectKeyValue(kKey1, kValue1);
  InjectKeyValue(kKey2, kCachedValue2);

  // Prime the cache.
  EXPECT_EQ(2u, cached_area_->GetLength());
  EXPECT_TRUE(IsCacheLoaded());
  EXPECT_EQ(1, mock_storage_area_.observed_get_alls());

  // Now modify the backend so it's out of sync with the cache. Namely, the
  // value of |kKey2| is no different.
  mock_storage_area_.Clear();
  InjectKeyValue(kKey1, kValue1);
  InjectKeyValue(kKey2, kPersistedValue2);

  // Resetting the connection should re-initialize the local cache, with
  // different outcomes for Local and Session Storage.
  cached_area_->ResetConnection(mock_storage_area_.GetInterfaceRemote());
  EXPECT_TRUE(IsCacheLoaded());
  EXPECT_EQ(2, mock_storage_area_.observed_get_alls());
  EXPECT_EQ(2u, cached_area_->GetLength());
  EXPECT_EQ(kValue1, cached_area_->GetItem(kKey1));
  mock_storage_area_.Flush();

  if (IsSessionStorage()) {
    // For Session Storage, we expect the local cache to push changes to the
    // backend, as the local cache is the source of truth.
    EXPECT_EQ(kCachedValue2, cached_area_->GetItem(kKey2));
    EXPECT_THAT(mock_storage_area_.observed_puts(),
                ElementsAre(ObservedPut(kKey2, kCachedValue2, nullptr)));
    EXPECT_TRUE(mock_storage_area_.observed_deletes().empty());
    EXPECT_TRUE(source_area_->events.empty());
  } else {
    // For Local Storage, we expect no mutations to the backend but instead a
    // storage event to be broadcast for the diff.
    EXPECT_EQ(kPersistedValue2, cached_area_->GetItem(kKey2));
    EXPECT_TRUE(mock_storage_area_.observed_puts().empty());
    EXPECT_TRUE(mock_storage_area_.observed_deletes().empty());
    EXPECT_THAT(source_area_->events,
                ElementsAre(Event(kKey2, kCachedValue2, kPersistedValue2)));
  }
}

TEST_P(CachedStorageAreaTestWithParam, ResetConnectionWithMissingBackendKey) {
  const String kKey1 = "key1";
  const String kValue1 = "value1";
  const String kKey2 = "key2";
  const String kValue2 = "value2";
  InjectKeyValue(kKey1, kValue1);
  InjectKeyValue(kKey2, kValue2);

  // Prime the cache.
  EXPECT_EQ(2u, cached_area_->GetLength());
  EXPECT_TRUE(IsCacheLoaded());
  EXPECT_EQ(1, mock_storage_area_.observed_get_alls());

  // Now modify the backend so it's out of sync with the cache. Namely, |kKey2|
  // is no longer present in the backend.
  mock_storage_area_.Clear();
  InjectKeyValue(kKey1, kValue1);

  // Resetting the connection should re-initialize the local cache, with
  // different outcomes for Local and Session Storage.
  cached_area_->ResetConnection(mock_storage_area_.GetInterfaceRemote());
  EXPECT_TRUE(IsCacheLoaded());
  EXPECT_EQ(2, mock_storage_area_.observed_get_alls());
  EXPECT_EQ(kValue1, cached_area_->GetItem(kKey1));
  mock_storage_area_.Flush();

  if (IsSessionStorage()) {
    // For Session Storage, we expect the local cache to push changes to the
    // backend, as the local cache is the source of truth.
    EXPECT_EQ(2u, cached_area_->GetLength());
    EXPECT_EQ(kValue2, cached_area_->GetItem(kKey2));
    EXPECT_THAT(mock_storage_area_.observed_puts(),
                ElementsAre(ObservedPut(kKey2, kValue2, nullptr)));
    EXPECT_TRUE(mock_storage_area_.observed_deletes().empty());
    EXPECT_TRUE(source_area_->events.empty());
  } else {
    // For Local Storage, we expect no mutations to the backend but instead a
    // storage event to be broadcast for the diff.
    EXPECT_EQ(1u, cached_area_->GetLength());
    EXPECT_TRUE(cached_area_->GetItem(kKey2).IsNull());
    EXPECT_TRUE(mock_storage_area_.observed_puts().empty());
    EXPECT_TRUE(mock_storage_area_.observed_deletes().empty());
    EXPECT_THAT(source_area_->events,
                ElementsAre(Event(kKey2, kValue2, String())));
  }
}

TEST_P(CachedStorageAreaTestWithParam, ResetConnectionWithMissingLocalKey) {
  const String kKey1 = "key1";
  const String kValue1 = "value1";
  const String kKey2 = "key2";
  const String kValue2 = "value2";
  InjectKeyValue(kKey1, kValue1);

  // Prime the cache.
  EXPECT_EQ(1u, cached_area_->GetLength());
  EXPECT_TRUE(IsCacheLoaded());
  EXPECT_EQ(1, mock_storage_area_.observed_get_alls());

  // Now modify the backend so it's out of sync with the cache. Namely, |kKey2|
  // is present in the backend despite never being cached locally.
  InjectKeyValue(kKey2, kValue2);

  // Resetting the connection should re-initialize the local cache, with
  // different outcomes for Local and Session Storage.
  cached_area_->ResetConnection(mock_storage_area_.GetInterfaceRemote());
  EXPECT_TRUE(IsCacheLoaded());
  EXPECT_EQ(2, mock_storage_area_.observed_get_alls());
  EXPECT_EQ(kValue1, cached_area_->GetItem(kKey1));
  mock_storage_area_.Flush();

  if (IsSessionStorage()) {
    // For Session Storage, we expect the local cache to push changes to the
    // backend, as the local cache is the source of truth.
    EXPECT_EQ(1u, cached_area_->GetLength());
    EXPECT_TRUE(cached_area_->GetItem(kKey2).IsNull());
    EXPECT_THAT(mock_storage_area_.observed_deletes(),
                ElementsAre(ObservedDelete(kKey2, nullptr)));
    EXPECT_TRUE(mock_storage_area_.observed_puts().empty());
    EXPECT_TRUE(source_area_->events.empty());
  } else {
    // For Local Storage, we expect no mutations to the backend but instead a
    // storage event to be broadcast for the diff.
    EXPECT_EQ(2u, cached_area_->GetLength());
    EXPECT_EQ(kValue2, cached_area_->GetItem(kKey2));
    EXPECT_TRUE(mock_storage_area_.observed_puts().empty());
    EXPECT_TRUE(mock_storage_area_.observed_deletes().empty());
    EXPECT_THAT(source_area_->events,
                ElementsAre(Event(kKey2, String(), kValue2)));
  }
}

TEST_P(CachedStorageAreaTestWithParam, ResetConnectionWithComplexDiff) {
  const String kKey1 = "key1";
  const String kValue1 = "value1";
  const String kKey2 = "key2";
  const String kValue2 = "value2";
  const String kAltValue2 = "alt_value2";
  const String kKey3 = "key3";
  const String kValue3 = "value3";
  const String kKey4 = "key4";
  const String kValue4 = "value4";
  InjectKeyValue(kKey1, kValue1);
  InjectKeyValue(kKey2, kValue2);
  InjectKeyValue(kKey3, kValue3);

  // Prime the cache.
  EXPECT_EQ(3u, cached_area_->GetLength());
  EXPECT_TRUE(IsCacheLoaded());
  EXPECT_EQ(1, mock_storage_area_.observed_get_alls());

  // Now modify the backend so it's out of sync with the cache. Namely, the
  // value of |kKey2| differs, |kKey3| is no longer present in the backend, and
  // |kKey4| is now present where it wasn't before.
  mock_storage_area_.Clear();
  InjectKeyValue(kKey1, kValue1);
  InjectKeyValue(kKey2, kAltValue2);
  InjectKeyValue(kKey4, kValue4);

  // Resetting the connection should re-initialize the local cache, with
  // different outcomes for Local and Session Storage.
  cached_area_->ResetConnection(mock_storage_area_.GetInterfaceRemote());
  EXPECT_TRUE(IsCacheLoaded());
  EXPECT_EQ(2, mock_storage_area_.observed_get_alls());
  EXPECT_EQ(3u, cached_area_->GetLength());
  EXPECT_EQ(kValue1, cached_area_->GetItem(kKey1));
  mock_storage_area_.Flush();

  if (IsSessionStorage()) {
    // For Session Storage, we expect the local cache to push changes to the
    // backend, as the local cache is the source of truth.
    EXPECT_EQ(kValue2, cached_area_->GetItem(kKey2));
    EXPECT_EQ(kValue3, cached_area_->GetItem(kKey3));
    EXPECT_TRUE(cached_area_->GetItem(kKey4).IsNull());
    EXPECT_THAT(mock_storage_area_.observed_puts(),
                UnorderedElementsAre(ObservedPut(kKey2, kValue2, nullptr),
                                     ObservedPut(kKey3, kValue3, nullptr)));
    EXPECT_THAT(mock_storage_area_.observed_deletes(),
                ElementsAre(ObservedDelete(kKey4, nullptr)));
    EXPECT_TRUE(source_area_->events.empty());
  } else {
    // For Local Storage, we expect no mutations to the backend but instead a
    // storage event to be broadcast for the diff.
    EXPECT_EQ(kAltValue2, cached_area_->GetItem(kKey2));
    EXPECT_TRUE(cached_area_->GetItem(kKey3).IsNull());
    EXPECT_EQ(kValue4, cached_area_->GetItem(kKey4));
    EXPECT_TRUE(mock_storage_area_.observed_puts().empty());
    EXPECT_TRUE(mock_storage_area_.observed_deletes().empty());
    EXPECT_THAT(source_area_->events,
                UnorderedElementsAre(Event(kKey2, kValue2, kAltValue2),
                                     Event(kKey3, kValue3, String()),
                                     Event(kKey4, String(), kValue4)));
  }
}

TEST_F(CachedStorageAreaTest, KeyMutationsAreIgnoredUntilCompletion) {
  mojom::blink::StorageAreaObserver* observer = cached_area_.get();

  // SetItem
  EXPECT_TRUE(cached_area_->SetItem(kKey, kValue, source_area_));
  mock_storage_area_.Flush();
  EXPECT_TRUE(IsIgnoringKeyMutations(kKey));
  observer->KeyDeleted(KeyToUint8Vector(kKey), std::nullopt, RemoteSource());
  EXPECT_TRUE(IsIgnoringKeyMutations(kKey));
  EXPECT_EQ(kValue, cached_area_->GetItem(kKey));
  observer->KeyChanged(KeyToUint8Vector(kKey), ValueToUint8Vector(kValue),
                       std::nullopt, LocalSource());
  EXPECT_FALSE(IsIgnoringKeyMutations(kKey));

  // RemoveItem
  cached_area_->RemoveItem(kKey, source_area_);
  mock_storage_area_.Flush();
  EXPECT_TRUE(IsIgnoringKeyMutations(kKey));
  observer->KeyDeleted(KeyToUint8Vector(kKey), ValueToUint8Vector(kValue),
                       LocalSource());
  EXPECT_FALSE(IsIgnoringKeyMutations(kKey));

  // Multiple mutations to the same key.
  EXPECT_TRUE(cached_area_->SetItem(kKey, kValue, source_area_));
  cached_area_->RemoveItem(kKey, source_area_);
  EXPECT_TRUE(IsIgnoringKeyMutations(kKey));
  mock_storage_area_.Flush();
  observer->KeyChanged(KeyToUint8Vector(kKey), ValueToUint8Vector(kValue),
                       std::nullopt, LocalSource());
  observer->KeyDeleted(KeyToUint8Vector(kKey), ValueToUint8Vector(kValue),
                       LocalSource());
  EXPECT_FALSE(IsIgnoringKeyMutations(kKey));

  // A failed set item operation should reset the key's cached value.
  EXPECT_TRUE(cached_area_->SetItem(kKey, kValue, source_area_));
  mock_storage_area_.Flush();
  EXPECT_TRUE(IsIgnoringKeyMutations(kKey));
  observer->KeyChangeFailed(KeyToUint8Vector(kKey), LocalSource());
  EXPECT_TRUE(cached_area_->GetItem(kKey).IsNull());
}

TEST_F(CachedStorageAreaTest, ChangeEvents) {
  mojom::blink::StorageAreaObserver* observer = cached_area_.get();

  cached_area_->SetItem(kKey, kValue, source_area_);
  cached_area_->SetItem(kKey, kValue2, source_area_);
  cached_area_->RemoveItem(kKey, source_area_);
  observer->KeyChanged(KeyToUint8Vector(kKey), ValueToUint8Vector(kValue),
                       std::nullopt, LocalSource());
  observer->KeyChanged(KeyToUint8Vector(kKey), ValueToUint8Vector(kValue2),
                       ValueToUint8Vector(kValue), LocalSource());
  observer->KeyDeleted(KeyToUint8Vector(kKey), ValueToUint8Vector(kValue2),
                       LocalSource());

  observer->KeyChanged(KeyToUint8Vector(kKey), ValueToUint8Vector(kValue),
                       std::nullopt, RemoteSource());
  observer->AllDeleted(/*was_nonempty=*/true, RemoteSource());

  // Source area should have ignored all but the last two events.
  ASSERT_EQ(2u, source_area_->events.size());

  EXPECT_EQ(kKey, source_area_->events[0].key);
  EXPECT_TRUE(source_area_->events[0].old_value.IsNull());
  EXPECT_EQ(kValue, source_area_->events[0].new_value);
  EXPECT_EQ(kPageUrl2, source_area_->events[0].url);

  EXPECT_TRUE(source_area_->events[1].key.IsNull());
  EXPECT_TRUE(source_area_->events[1].old_value.IsNull());
  EXPECT_TRUE(source_area_->events[1].new_value.IsNull());
  EXPECT_EQ(kPageUrl2, source_area_->events[1].url);

  // Second area should not have ignored any of the events.
  ASSERT_EQ(5u, source_area2_->events.size());

  EXPECT_EQ(kKey, source_area2_->events[0].key);
  EXPECT_TRUE(source_area2_->events[0].old_value.IsNull());
  EXPECT_EQ(kValue, source_area2_->events[0].new_value);
  EXPECT_EQ(kPageUrl, source_area2_->events[0].url);

  EXPECT_EQ(kKey, source_area2_->events[1].key);
  EXPECT_EQ(kValue, source_area2_->events[1].old_value);
  EXPECT_EQ(kValue2, source_area2_->events[1].new_value);
  EXPECT_EQ(kPageUrl, source_area2_->events[1].url);

  EXPECT_EQ(kKey, source_area2_->events[2].key);
  EXPECT_EQ(kValue2, source_area2_->events[2].old_value);
  EXPECT_TRUE(source_area2_->events[2].new_value.IsNull());
  EXPECT_EQ(kPageUrl, source_area2_->events[2].url);

  EXPECT_EQ(kKey, source_area2_->events[3].key);
  EXPECT_TRUE(source_area2_->events[3].old_value.IsNull());
  EXPECT_EQ(kValue, source_area2_->events[3].new_value);
  EXPECT_EQ(kPageUrl2, source_area2_->events[3].url);

  EXPECT_TRUE(source_area2_->events[4].key.IsNull());
  EXPECT_TRUE(source_area2_->events[4].old_value.IsNull());
  EXPECT_TRUE(source_area2_->events[4].new_value.IsNull());
  EXPECT_EQ(kPageUrl2, source_area2_->events[4].url);
}

TEST_F(CachedStorageAreaTest, RevertOnChangeFailed) {
  // Verifies that when local key changes fail, the cache is restored to an
  // appropriate state.
  mojom::blink::StorageAreaObserver* observer = cached_area_.get();
  cached_area_->SetItem(kKey, kValue, source_area_);
  EXPECT_EQ(kValue, cached_area_->GetItem(kKey));
  observer->KeyChangeFailed(KeyToUint8Vector(kKey), LocalSource());
  EXPECT_TRUE(cached_area_->GetItem(kKey).IsNull());
}

TEST_F(CachedStorageAreaTest, RevertOnChangeFailedWithSubsequentChanges) {
  // Failure of an operation observed while another subsequent operation is
  // still queued. In this case, no revert should happen because the change that
  // would be reverted has already been overwritten.
  mojom::blink::StorageAreaObserver* observer = cached_area_.get();
  cached_area_->SetItem(kKey, kValue, source_area_);
  EXPECT_EQ(kValue, cached_area_->GetItem(kKey));
  cached_area_->SetItem(kKey, kValue2, source_area_);
  EXPECT_EQ(kValue2, cached_area_->GetItem(kKey));
  observer->KeyChangeFailed(KeyToUint8Vector(kKey), LocalSource());
  EXPECT_EQ(kValue2, cached_area_->GetItem(kKey));
  observer->KeyChanged(KeyToUint8Vector(kKey), ValueToUint8Vector(kValue2),
                       std::nullopt, LocalSource());
  EXPECT_EQ(kValue2, cached_area_->GetItem(kKey));
}

TEST_F(CachedStorageAreaTest, RevertOnConsecutiveChangeFailures) {
  mojom::blink::StorageAreaObserver* observer = cached_area_.get();
  // If two operations fail in a row, the cache should revert to the original
  // state before either |SetItem()|.
  cached_area_->SetItem(kKey, kValue, source_area_);
  cached_area_->SetItem(kKey, kValue2, source_area_);
  EXPECT_EQ(kValue2, cached_area_->GetItem(kKey));
  observer->KeyChangeFailed(KeyToUint8Vector(kKey), LocalSource());
  // Still caching |kValue2| because that operation is still pending.
  EXPECT_EQ(kValue2, cached_area_->GetItem(kKey));
  observer->KeyChangeFailed(KeyToUint8Vector(kKey), LocalSource());
  // Now that the second operation also failed, the cache should revert to the
  // value from before the first |SetItem()|, i.e. no value.
  EXPECT_TRUE(cached_area_->GetItem(kKey).IsNull());
}

TEST_F(CachedStorageAreaTest, RevertOnChangeFailedWithNonLocalChanges) {
  // If a non-local mutation is observed while a local mutation is pending
  // acknowledgement, and that local mutation ends up getting rejected, the
  // cache should revert to a state reflecting the non-local change that was
  // temporarily ignored.
  mojom::blink::StorageAreaObserver* observer = cached_area_.get();
  cached_area_->SetItem(kKey, kValue, source_area_);
  EXPECT_EQ(kValue, cached_area_->GetItem(kKey));
  // Should be ignored.
  observer->KeyChanged(KeyToUint8Vector(kKey), ValueToUint8Vector(kValue2),
                       std::nullopt, RemoteSource());
  EXPECT_EQ(kValue, cached_area_->GetItem(kKey));
  // Now that we fail the pending |SetItem()|, the above remote change should be
  // reflected.
  observer->KeyChangeFailed(KeyToUint8Vector(kKey), LocalSource());
  EXPECT_EQ(kValue2, cached_area_->GetItem(kKey));
}

TEST_F(CachedStorageAreaTest, RevertOnChangeFailedAfterNonLocalClear) {
  // If a non-local clear is observed while a local mutation is pending
  // acknowledgement and that local mutation ends up getting rejected, the cache
  // should revert the key to have no value, even if it had a value during the
  // corresponding |SetItem()| call.
  mojom::blink::StorageAreaObserver* observer = cached_area_.get();
  cached_area_->SetItem(kKey, kValue, source_area_);
  EXPECT_EQ(kValue, cached_area_->GetItem(kKey));
  cached_area_->SetItem(kKey, kValue2, source_area_);
  EXPECT_EQ(kValue2, cached_area_->GetItem(kKey));
  observer->KeyChanged(KeyToUint8Vector(kKey), ValueToUint8Vector(kValue),
                       std::nullopt, LocalSource());
  // We still have |kValue2| cached since its mutation is still pending.
  EXPECT_EQ(kValue2, cached_area_->GetItem(kKey));

  // Even after a non-local clear is observed, |kValue2| remains cached because
  // pending local mutations are replayed over a non-local clear.
  observer->AllDeleted(true, RemoteSource());
  EXPECT_EQ(kValue2, cached_area_->GetItem(kKey));

  // But if that pending mutation fails, we should "revert" to the cleared
  // value, as that's what the backend would have.
  observer->KeyChangeFailed(KeyToUint8Vector(kKey), LocalSource());
  EXPECT_TRUE(cached_area_->GetItem(kKey).IsNull());
}

namespace {

class StringEncoding : public CachedStorageAreaTest,
                       public testing::WithParamInterface<FormatOption> {};

INSTANTIATE_TEST_SUITE_P(
    CachedStorageAreaTest,
    StringEncoding,
    ::testing::Values(FormatOption::kLocalStorageDetectFormat,
                      FormatOption::kSessionStorageForceUTF16,
                      FormatOption::kSessionStorageForceUTF8));

TEST_P(StringEncoding, RoundTrip_ASCII) {
  String key("simplekey");
  EXPECT_EQ(
      Uint8VectorToString(StringToUint8Vector(key, GetParam()), GetParam()),
      key);
}

TEST_P(StringEncoding, RoundTrip_Latin1) {
  String key("Test\xf6\xb5");
  EXPECT_TRUE(key.Is8Bit());
  EXPECT_EQ(
      Uint8VectorToString(StringToUint8Vector(key, GetParam()), GetParam()),
      key);
}

TEST_P(StringEncoding, RoundTrip_UTF16) {
  StringBuilder key;
  key.Append("key");
  key.Append(UChar(0xd83d));
  key.Append(UChar(0xde00));
  EXPECT_EQ(Uint8VectorToString(StringToUint8Vector(key.ToString(), GetParam()),
                                GetParam()),
            key);
}

TEST_P(StringEncoding, RoundTrip_InvalidUTF16) {
  StringBuilder key;
  key.Append("foo");
  key.Append(UChar(0xd83d));
  key.Append(UChar(0xde00));
  key.Append(UChar(0xdf01));
  key.Append("bar");
  if (GetParam() != FormatOption::kSessionStorageForceUTF8) {
    EXPECT_EQ(Uint8VectorToString(
                  StringToUint8Vector(key.ToString(), GetParam()), GetParam()),
              key);
  } else {
    StringBuilder validKey;
    validKey.Append("foo");
    validKey.Append(UChar(0xd83d));
    validKey.Append(UChar(0xde00));
    validKey.Append(UChar(0xfffd));
    validKey.Append("bar");
    EXPECT_EQ(Uint8VectorToString(
                  StringToUint8Vector(key.ToString(), GetParam()), GetParam()),
              validKey.ToString());
  }
}

}  // namespace

TEST_F(CachedStorageAreaTest, StringEncoding_LocalStorage) {
  String ascii_key("simplekey");
  StringBuilder non_ascii_key;
  non_ascii_key.Append("key");
  non_ascii_key.Append(UChar(0xd83d));
  non_ascii_key.Append(UChar(0xde00));
  EXPECT_EQ(
      StringToUint8Vector(ascii_key, FormatOption::kLocalStorageDetectFormat)
          .size(),
      ascii_key.length() + 1);
  EXPECT_EQ(StringToUint8Vector(non_ascii_key.ToString(),
                                FormatOption::kLocalStorageDetectFormat)
                .size(),
            non_ascii_key.length() * 2 + 1);
}

TEST_F(CachedStorageAreaTest, StringEncoding_UTF8) {
  String ascii_key("simplekey");
  StringBuilder non_ascii_key;
  non_ascii_key.Append("key");
  non_ascii_key.Append(UChar(0xd83d));
  non_ascii_key.Append(UChar(0xde00));
  EXPECT_EQ(
      StringToUint8Vector(ascii_key, FormatOption::kSessionStorageForceUTF8)
          .size(),
      ascii_key.length());
  EXPECT_EQ(StringToUint8Vector(non_ascii_key.ToString(),
                                FormatOption::kSessionStorageForceUTF8)
                .size(),
            7u);
}

TEST_F(CachedStorageAreaTest, StringEncoding_UTF16) {
  String ascii_key("simplekey");
  StringBuilder non_ascii_key;
  non_ascii_key.Append("key");
  non_ascii_key.Append(UChar(0xd83d));
  non_ascii_key.Append(UChar(0xde00));
  EXPECT_EQ(
      StringToUint8Vector(ascii_key, FormatOption::kSessionStorageForceUTF16)
          .size(),
      ascii_key.length() * 2);
  EXPECT_EQ(StringToUint8Vector(non_ascii_key.ToString(),
                                FormatOption::kSessionStorageForceUTF16)
                .size(),
            non_ascii_key.length() * 2);
}

TEST_F(CachedStorageAreaTest, RecoveryWhenNoLocalDOMWindowPresent) {
  frame_test_helpers::WebViewHelper web_view_helper;
  test::ScopedMockedURLLoad scoped_mocked_url_load(
      CachedStorageAreaTest::kPageUrl, test::CoreTestDataPath("foo.html"));
  auto* local_dom_window = To<LocalDOMWindow>(
      web_view_helper.InitializeAndLoad(CachedStorageAreaTest::kPageString)
          ->GetPage()
          ->MainFrame()
          ->DomWindow());
  auto* source_area = MakeGarbageCollected<FakeAreaSource>(
      CachedStorageAreaTest::kPageUrl, local_dom_window);
  StorageController::DomStorageConnection connection;
  std::ignore = connection.dom_storage_remote.BindNewPipeAndPassReceiver();
  StorageController controller(std::move(connection), 100);
  auto* sessionStorage = MakeGarbageCollected<StorageNamespace>(
      *local_dom_window->GetFrame()->GetPage(), &controller, "foo");

  // When no local DOM window is present this shouldn't fatal, just not bind
  auto cached_area = base::MakeRefCounted<CachedStorageArea>(
      CachedStorageArea::AreaType::kSessionStorage,
      CachedStorageAreaTest::kRootStorageKey, nullptr, sessionStorage,
      /*is_session_storage_for_prerendering=*/false);

  // If we add an active source then re-bind it should work
  cached_area->RegisterSource(source_area);
  EXPECT_EQ(0u, cached_area->GetLength());
}

// Regression test for crbug.com/588924710:
// Verifies `ResetConnection()` while writes remain in-flight on a backend
// `StorageArea`.  `ResetConnection` must generate new source ID tokens to
// prevent delayed `StorageAreaObserver` notifications from processing.
TEST_F(CachedStorageAreaTest,
       ResetConnectionRefreshesSourceIdsForPendingMutations) {
  const base::Token pre_reset_source_id_1 = source_area_id_;
  const base::Token pre_reset_source_id_2 = source_area2_id_;

  const String kPreResetValue1 = "pre_reset_value_1";
  const String kPreResetValue2 = "pre_reset_value_2";

  // Bind `cached_area_` to `capturing_area` before loading so we can observe
  // both the pre-reset and post-reset `StorageAreaObserver` mojo pipes. Because
  // `map_` is not yet loaded, the initial source IDs remain unchanged.
  MockStorageArea capturing_area;
  cached_area_->ResetConnection(capturing_area.GetInterfaceRemote());
  capturing_area.Flush();

  ASSERT_EQ(pre_reset_source_id_1, GetSourceId(source_area_));
  ASSERT_EQ(pre_reset_source_id_2, GetSourceId(source_area2_));

  // Queue two pre-reset `SetItem()` mutations on `kKey` from `source_area2_`.
  // The first `SetItem()` primes the cache via `GetAll()`, binding an observer
  // that records both pending mutations using `pre_reset_source_id_2`.
  EXPECT_TRUE(cached_area_->SetItem(kKey, kPreResetValue1, source_area2_));
  EXPECT_TRUE(cached_area_->SetItem(kKey, kPreResetValue2, source_area2_));
  capturing_area.Flush();

  Vector<mojo::Remote<mojom::blink::StorageAreaObserver>*> connected_observers =
      capturing_area.GetConnectedObservers();
  ASSERT_EQ(1u, connected_observers.size());
  mojo::Remote<mojom::blink::StorageAreaObserver>& pre_reset_observer =
      *connected_observers[0];

  EXPECT_TRUE(IsIgnoringKeyMutations(kKey));
  EXPECT_TRUE(HasPendingMutationsForSource(pre_reset_source_id_2));
  EXPECT_THAT(
      capturing_area.observed_puts(),
      ElementsAre(ObservedPut(kKey, kPreResetValue1,
                              MakeSource(kPageUrl2, pre_reset_source_id_2)),
                  ObservedPut(kKey, kPreResetValue2,
                              MakeSource(kPageUrl2, pre_reset_source_id_2))));

  // Reset the connection, simulating a storage service reconnect while writes
  // from above remained queued on the back end area.  Verify that:
  capturing_area.ResetObservations();
  cached_area_->ResetConnection(capturing_area.GetInterfaceRemote());
  capturing_area.Flush();

  //  Resetting the connection must create exactly one new mojo observer pipe.
  connected_observers = capturing_area.GetConnectedObservers();
  ASSERT_EQ(1u, connected_observers.size());
  mojo::Remote<mojom::blink::StorageAreaObserver>& post_reset_observer =
      *connected_observers[0];
  EXPECT_TRUE(post_reset_observer.is_connected());

  // The `pre_reset_observer` pipe must close and ignore messages.
  EXPECT_FALSE(pre_reset_observer.is_connected());
  pre_reset_observer->KeyChanged(
      KeyToUint8Vector(kKey), ValueToUint8Vector(kPreResetValue1), std::nullopt,
      MakeSource(kPageUrl2, pre_reset_source_id_2));
  pre_reset_observer.FlushForTesting();

  // Resetting the connection must clear the pending mutation queues.
  EXPECT_FALSE(IsIgnoringKeyMutations(kKey));
  EXPECT_FALSE(HasPendingMutationsForSource(pre_reset_source_id_2));

  source_area_->events.clear();
  source_area2_->events.clear();

  // Resetting the connection must generate new source IDs.
  const base::Token post_reset_source_id_1 = GetSourceId(source_area_);
  const base::Token post_reset_source_id_2 = GetSourceId(source_area2_);
  EXPECT_NE(post_reset_source_id_1, post_reset_source_id_2);

  EXPECT_FALSE(post_reset_source_id_1.is_zero());
  EXPECT_FALSE(post_reset_source_id_2.is_zero());

  EXPECT_NE(pre_reset_source_id_1, post_reset_source_id_1);
  EXPECT_NE(pre_reset_source_id_2, post_reset_source_id_2);

  // Queue mutations on `kKey` from both sources on the new connection,
  // with `source_area_` first and `source_area2_` second. Now the front of
  // `pending_mutations_by_key_[kKey]` belongs to `source_area_`, while
  // the back of the queue contains `source_area2_`.
  EXPECT_TRUE(cached_area_->SetItem(kKey, kValue, source_area_));
  EXPECT_TRUE(cached_area_->SetItem(kKey, kValue2, source_area2_));
  capturing_area.Flush();

  EXPECT_THAT(
      capturing_area.observed_puts(),
      ElementsAre(ObservedPut(kKey, kValue,
                              MakeSource(kPageUrl, post_reset_source_id_1)),
                  ObservedPut(kKey, kValue2,
                              MakeSource(kPageUrl2, post_reset_source_id_2))));

  EXPECT_TRUE(IsIgnoringKeyMutations(kKey));
  EXPECT_TRUE(HasPendingMutationsForSource(post_reset_source_id_1));
  EXPECT_TRUE(HasPendingMutationsForSource(post_reset_source_id_2));
  EXPECT_EQ(kValue2, cached_area_->GetItem(kKey));

  // Deliver delayed pre-reset `KeyChanged() and `KeyChangeFailed()` callbacks
  // using `pre_reset_source_id_2` over the current mojo observer pipe. Because
  // `source_area2_` now uses `post_reset_source_id_2`, these callbacks:
  //   - must NOT pop either post-reset pending mutation,
  //   - must stash `kPreResetValue2` as the fallback `old_value` at the front
  //     of the mutations queue,
  //   - must dispatch `KeyChanged()` storage events to both sources (since
  //     `pre_reset_source_id_2` is now treated as a remote source), and
  //   - must ignore the remote `KeyChangeFailed()` without firing any event.
  post_reset_observer->KeyChanged(
      KeyToUint8Vector(kKey), ValueToUint8Vector(kPreResetValue1), std::nullopt,
      MakeSource(kPageUrl2, pre_reset_source_id_2));

  post_reset_observer->KeyChanged(KeyToUint8Vector(kKey),
                                  ValueToUint8Vector(kPreResetValue2),
                                  ValueToUint8Vector(kPreResetValue1),
                                  MakeSource(kPageUrl2, pre_reset_source_id_2));

  post_reset_observer->KeyChangeFailed(
      KeyToUint8Vector(kKey), MakeSource(kPageUrl2, pre_reset_source_id_2));
  post_reset_observer.FlushForTesting();

  EXPECT_TRUE(IsIgnoringKeyMutations(kKey));
  EXPECT_TRUE(HasPendingMutationsForSource(post_reset_source_id_1));
  EXPECT_TRUE(HasPendingMutationsForSource(post_reset_source_id_2));
  EXPECT_EQ(kValue2, cached_area_->GetItem(kKey));

  const auto expected_stale_events = ElementsAre(
      FakeAreaSource::Event{kKey, String(), kPreResetValue1, kPageUrl2},
      FakeAreaSource::Event{kKey, kPreResetValue1, kPreResetValue2, kPageUrl2});
  EXPECT_THAT(source_area_->events, expected_stale_events);
  EXPECT_THAT(source_area2_->events, expected_stale_events);
  source_area_->events.clear();
  source_area2_->events.clear();

  // Fail both post-reset mutations in FIFO order. Failing the first
  // (`post_reset_source_id_1`) keeps `kValue2` cached and forwards `old_value`
  // (`kPreResetValue2`) to the second mutation; failing the second
  // (`post_reset_source_id_2`) drains the queue and reverts the cached value to
  // `kPreResetValue2`.
  post_reset_observer->KeyChangeFailed(
      KeyToUint8Vector(kKey), MakeSource(kPageUrl, post_reset_source_id_1));
  post_reset_observer.FlushForTesting();

  EXPECT_TRUE(IsIgnoringKeyMutations(kKey));
  EXPECT_FALSE(HasPendingMutationsForSource(post_reset_source_id_1));
  EXPECT_TRUE(HasPendingMutationsForSource(post_reset_source_id_2));

  EXPECT_EQ(kValue2, cached_area_->GetItem(kKey));
  EXPECT_TRUE(source_area_->events.empty());
  EXPECT_TRUE(source_area2_->events.empty());

  post_reset_observer->KeyChangeFailed(
      KeyToUint8Vector(kKey), MakeSource(kPageUrl2, post_reset_source_id_2));
  post_reset_observer.FlushForTesting();

  EXPECT_FALSE(IsIgnoringKeyMutations(kKey));
  EXPECT_FALSE(HasPendingMutationsForSource(post_reset_source_id_2));

  EXPECT_EQ(kPreResetValue2, cached_area_->GetItem(kKey));
  EXPECT_THAT(source_area_->events,
              ElementsAre(FakeAreaSource::Event{kKey, kValue2, kPreResetValue2,
                                                kPageUrl2}));
  EXPECT_TRUE(source_area2_->events.empty());

  // Queue one more post-reset `SetItem()` from `source_area_` and verify
  // that delayed `KeyDeleted()` and `AllDeleted()` callbacks using
  // `pre_reset_source_id_1` do not consume the `SetItem().
  EXPECT_TRUE(cached_area_->SetItem(kKey, kValue, source_area_));
  EXPECT_TRUE(IsIgnoringKeyMutations(kKey));
  EXPECT_TRUE(HasPendingMutationsForSource(post_reset_source_id_1));

  post_reset_observer->KeyDeleted(KeyToUint8Vector(kKey),
                                  ValueToUint8Vector(kPreResetValue2),
                                  MakeSource(kPageUrl, pre_reset_source_id_1));

  post_reset_observer->AllDeleted(/*was_nonempty=*/true,
                                  MakeSource(kPageUrl, pre_reset_source_id_1));
  post_reset_observer.FlushForTesting();

  EXPECT_TRUE(IsIgnoringKeyMutations(kKey));
  EXPECT_TRUE(HasPendingMutationsForSource(post_reset_source_id_1));
  EXPECT_EQ(kValue, cached_area_->GetItem(kKey));
  source_area_->events.clear();
  source_area2_->events.clear();

  // Acknowledge the `SetItem()` as successful using `post_reset_source_id_1`.
  // Then confirm self-event suppression still suppresses `source_area_` while
  // notifying `source_area2_`.
  post_reset_observer->KeyChanged(KeyToUint8Vector(kKey),
                                  ValueToUint8Vector(kValue), std::nullopt,
                                  MakeSource(kPageUrl, post_reset_source_id_1));
  post_reset_observer.FlushForTesting();

  EXPECT_FALSE(IsIgnoringKeyMutations(kKey));
  EXPECT_FALSE(HasPendingMutationsForSource(post_reset_source_id_1));
  EXPECT_EQ(kValue, cached_area_->GetItem(kKey));

  EXPECT_TRUE(source_area_->events.empty());
  EXPECT_THAT(source_area2_->events, ElementsAre(FakeAreaSource::Event{
                                         kKey, String(), kValue, kPageUrl}));
}

// Regression test for crbug.com/588924710:
// Like the test above `ResetConnectionRefreshesSourceIdsForPendingMutations`,
// but for `DeleteAll()`.  `DeleteAll()` enqueues a null-key `PendingMutation`
// in `pending_mutations_by_source_` without adding an entry to
// `pending_mutations_by_key_`.  `DeleteAll()` also initializes an empty `map_`
// without calling `GetAll()` when invoked on an unloaded area, which skips
// loading from the database..
TEST_F(CachedStorageAreaTest,
       ResetConnectionRefreshesSourceIdsForPendingClear) {
  const base::Token pre_reset_source_id_1 = source_area_id_;
  const String kBackendValue = "backend_value";

  MockStorageArea capturing_area;
  cached_area_->ResetConnection(capturing_area.GetInterfaceRemote());
  capturing_area.Flush();
  ASSERT_FALSE(IsCacheLoaded());

  // Call `Clear()` on an unloaded area. This creates an empty `map_`.
  // It also rebinds the observer through `DeleteAll(), and queues a null-key
  // `PendingMutation` in `pending_mutations_by_source_[pre_reset_source_id_1]`.
  cached_area_->Clear(source_area_);
  capturing_area.Flush();

  EXPECT_TRUE(IsCacheLoaded());
  EXPECT_TRUE(HasPendingMutationsForSource(pre_reset_source_id_1));

  ASSERT_EQ(1u, capturing_area.observed_delete_alls().size());
  EXPECT_EQ(MakeSource(kPageUrl, pre_reset_source_id_1),
            capturing_area.observed_delete_alls()[0]);

  // Populate backend state in `capturing_area` and call `ResetConnection()`.
  capturing_area.InjectKeyValue(KeyToUint8Vector(kKey),
                                ValueToUint8Vector(kBackendValue));
  capturing_area.ResetObservations();
  cached_area_->ResetConnection(capturing_area.GetInterfaceRemote());
  capturing_area.Flush();

  // `ResetConnection()` must  generate new source IDs.
  const base::Token post_reset_source_id_1 = GetSourceId(source_area_);
  const base::Token post_reset_source_id_2 = GetSourceId(source_area2_);
  EXPECT_NE(pre_reset_source_id_1, post_reset_source_id_1);

  // `ResetConnection()` must reset the pending `Clear()` and reload
  // `kBackendValue` from the backend.
  EXPECT_FALSE(HasPendingMutationsForSource(pre_reset_source_id_1));
  EXPECT_EQ(kBackendValue, cached_area_->GetItem(kKey));

  // Using the new connection, queue a `Clear()` from `source_area_`
  // (null-key entry in `pending_mutations_by_source_[post_reset_source_id_1]`)
  // followed by a `SetItem()` from `source_area2_`.
  cached_area_->Clear(source_area_);
  EXPECT_TRUE(cached_area_->SetItem(kKey, kValue, source_area2_));
  capturing_area.Flush();

  EXPECT_TRUE(HasPendingMutationsForSource(post_reset_source_id_1));
  EXPECT_TRUE(HasPendingMutationsForSource(post_reset_source_id_2));
  EXPECT_TRUE(IsIgnoringKeyMutations(kKey));

  // Deliver delayed pre-reset `AllDeleted()` and `KeyChanged()` callbacks
  // using `pre_reset_source_id_1`. Without source ID rotation, `KeyChanged()`
  // with `pre_reset_source_id_1` would pop the post-reset null-key `Clear()`
  // mutation!  With token rotation, both callbacks are treated as non-local,
  // preserving both pending mutations and re-applying `kValue` in the local
  // cache.
  Vector<mojo::Remote<mojom::blink::StorageAreaObserver>*> connected_observers =
      capturing_area.GetConnectedObservers();
  ASSERT_EQ(1u, connected_observers.size());
  mojo::Remote<mojom::blink::StorageAreaObserver>& post_reset_observer =
      *connected_observers[0];

  post_reset_observer->AllDeleted(/*was_nonempty=*/true,
                                  MakeSource(kPageUrl, pre_reset_source_id_1));

  post_reset_observer->KeyChanged(
      KeyToUint8Vector(kKey), ValueToUint8Vector(kBackendValue), std::nullopt,
      MakeSource(kPageUrl, pre_reset_source_id_1));
  post_reset_observer.FlushForTesting();

  EXPECT_TRUE(HasPendingMutationsForSource(post_reset_source_id_1));
  EXPECT_TRUE(HasPendingMutationsForSource(post_reset_source_id_2));
  EXPECT_TRUE(IsIgnoringKeyMutations(kKey));

  EXPECT_EQ(kValue, cached_area_->GetItem(kKey));
  source_area_->events.clear();
  source_area2_->events.clear();

  // Acknowledge the post-reset `Clear()` and `SetItem()` as successful.
  post_reset_observer->AllDeleted(/*was_nonempty=*/true,
                                  MakeSource(kPageUrl, post_reset_source_id_1));

  post_reset_observer->KeyChanged(
      KeyToUint8Vector(kKey), ValueToUint8Vector(kValue), std::nullopt,
      MakeSource(kPageUrl2, post_reset_source_id_2));

  post_reset_observer.FlushForTesting();

  // Verify both pending queues drain.
  EXPECT_FALSE(HasPendingMutationsForSource(post_reset_source_id_1));
  EXPECT_FALSE(HasPendingMutationsForSource(post_reset_source_id_2));
  EXPECT_FALSE(IsIgnoringKeyMutations(kKey));
  EXPECT_EQ(kValue, cached_area_->GetItem(kKey));

  // Each event must be suppressed only for its originating source.
  EXPECT_THAT(source_area_->events, ElementsAre(FakeAreaSource::Event{
                                        kKey, String(), kValue, kPageUrl2}));
  EXPECT_THAT(source_area2_->events,
              ElementsAre(FakeAreaSource::Event{String(), String(), String(),
                                                kPageUrl}));
}

// Verifies connection-state management across `ResetConnection()` when the
// cache has not yet been loaded (`map_ == nullptr`) as well as cache eviction
// via `EvictCachedData()`.
TEST_F(CachedStorageAreaTest, ResetConnectionBeforeLoadResetsConnectionState) {
  mojom::blink::StorageAreaObserver* observer = cached_area_.get();
  ASSERT_FALSE(IsCacheLoaded());
  EXPECT_TRUE(ShouldSendOldValueOnMutations());

  // Simulate the prior backend connection configuring the client to omit old
  // values on mutations (`KEYS_AND_VALUES` cache mode).
  observer->ShouldSendOldValueOnMutations(false);
  EXPECT_FALSE(ShouldSendOldValueOnMutations());

  // `ResetConnection()` before `map_` is loaded must restore
  // `should_send_old_value_on_mutations_` to its default (`true`) and rebind
  // `receiver_` without eagerly loading `map_`. Because no mutations could have
  // been sent while `map_` was null, existing source IDs remain valid and
  // unchanged.
  cached_area_->ResetConnection(mock_storage_area_.GetInterfaceRemote());
  EXPECT_FALSE(IsCacheLoaded());
  EXPECT_TRUE(ShouldSendOldValueOnMutations());
  EXPECT_TRUE(IsObserverBound(*cached_area_));
  EXPECT_EQ(source_area_id_, GetSourceId(source_area_));
  EXPECT_EQ(source_area2_id_, GetSourceId(source_area2_));

  // Perform a `SetItem()` to load `map_` and queue a pending mutation using
  // `source_area_id_`.
  EXPECT_TRUE(cached_area_->SetItem(kKey, kValue, source_area_));
  mock_storage_area_.Flush();
  EXPECT_TRUE(IsCacheLoaded());
  EXPECT_TRUE(IsIgnoringKeyMutations(kKey));
  EXPECT_TRUE(HasPendingMutationsForSource(source_area_id_));
  EXPECT_THAT(mock_storage_area_.observed_puts(),
              ElementsAre(ObservedPut(kKey, kValue,
                                      MakeSource(kPageUrl, source_area_id_))));

  // `EvictCachedData()` invokes `ResetMap()`, which must drop `map_`,
  // clear both pending mutation maps, and regenerate all source IDs so the
  // in-flight mutations from above cannot match any post-eviction mutations.
  cached_area_->EvictCachedData();
  EXPECT_FALSE(IsCacheLoaded());
  EXPECT_FALSE(IsIgnoringKeyMutations(kKey));
  EXPECT_FALSE(HasPendingMutationsForSource(source_area_id_));
  EXPECT_NE(source_area_id_, GetSourceId(source_area_));
  EXPECT_NE(source_area2_id_, GetSourceId(source_area2_));
}

// Verifies `ResetConnection()` on a loaded `CachedStorageArea` with pending
// mutations where all of its registered frames detach.
TEST_F(CachedStorageAreaTest,
       ResetConnectionWithDetachedSourcesClearsMutationsAndRecovers) {
  StorageController::DomStorageConnection connection;
  std::ignore = connection.dom_storage_remote.BindNewPipeAndPassReceiver();
  StorageController controller(std::move(connection), 100);

  auto* local_storage_namespace =
      MakeGarbageCollected<StorageNamespace>(&controller);
  auto* initial_window = To<LocalDOMWindow>(
      web_view_helper_.GetWebView()->GetPage()->MainFrame()->DomWindow());

  MockStorageArea capturing_area;
  auto detached_area = base::MakeRefCounted<CachedStorageArea>(
      CachedStorageArea::AreaType::kLocalStorage, kRootStorageKey,
      initial_window, local_storage_namespace,
      /*is_session_storage_for_prerendering=*/false,
      capturing_area.GetInterfaceRemote());

  // Register a detachable source backed by `initial_window` and call
  // `SetItem()` so `detached_area` has a loaded `map_`, a bound observer pipe,
  // and an unacknowledged pending mutation under `initial_detached_id`.
  FakeAreaSource* detachable_source =
      MakeGarbageCollected<FakeAreaSource>(kPageUrl, initial_window);
  const base::Token initial_detached_id =
      detached_area->RegisterSource(detachable_source);
  ASSERT_TRUE(IsObserverBound(*detached_area));

  EXPECT_TRUE(detached_area->SetItem(kKey, kValue, detachable_source));
  capturing_area.Flush();

  Vector<mojo::Remote<mojom::blink::StorageAreaObserver>*> connected_observers =
      capturing_area.GetConnectedObservers();
  ASSERT_EQ(1u, connected_observers.size());
  mojo::Remote<mojom::blink::StorageAreaObserver>& pre_detach_observer =
      *connected_observers[0];

  EXPECT_TRUE(IsCacheLoaded(*detached_area));
  EXPECT_TRUE(IsIgnoringKeyMutations(*detached_area, kKey));
  EXPECT_TRUE(
      HasPendingMutationsForSource(*detached_area, initial_detached_id));

  // Detach the window so `GetBestCurrentDOMWindow()` returns nullptr, then call
  // `ResetConnection()`. `BindStorageArea()` cannot bind without a
  // `LocalDOMWindow` and calls `ResetMap()` instead
  detachable_source->DetachDOMWindow();
  detached_area->ResetConnection(capturing_area.GetInterfaceRemote());
  capturing_area.Flush();

  // The prior observer pipe must close.
  EXPECT_EQ(0u, capturing_area.GetConnectedObservers().size());
  EXPECT_FALSE(pre_detach_observer.is_connected());
  EXPECT_FALSE(IsObserverBound(*detached_area));

  // `map_` and pending mutations must clear.
  EXPECT_FALSE(IsCacheLoaded(*detached_area));
  EXPECT_FALSE(IsIgnoringKeyMutations(*detached_area, kKey));
  EXPECT_FALSE(
      HasPendingMutationsForSource(*detached_area, initial_detached_id));

  // The source ID must regenerate.
  EXPECT_NE(initial_detached_id,
            GetSourceId(*detached_area, detachable_source));

  // Attach a new source with an active `LocalDOMWindow`. Accessing
  // `GetLength()` triggers `EnsureLoaded()` -> `BindStorageArea()` via
  // `local_storage_namespace`, rebinding the observer and priming `map_`.
  auto* recovery_window = To<LocalDOMWindow>(
      web_view_helper2_.GetWebView()->GetPage()->MainFrame()->DomWindow());
  auto* live_source =
      MakeGarbageCollected<FakeAreaSource>(kPageUrl2, recovery_window);
  const base::Token live_source_id = detached_area->RegisterSource(live_source);
  EXPECT_EQ(0u, detached_area->GetLength());
  EXPECT_TRUE(IsObserverBound(*detached_area));
  EXPECT_TRUE(IsCacheLoaded(*detached_area));

  // Reconnect to `capturing_area` and  queue a post-recovery `SetItem()`.
  capturing_area.ResetObservations();
  detached_area->ResetConnection(capturing_area.GetInterfaceRemote());
  capturing_area.Flush();

  const base::Token refreshed_live_id =
      GetSourceId(*detached_area, live_source);
  EXPECT_NE(live_source_id, refreshed_live_id);

  EXPECT_TRUE(detached_area->SetItem(kKey, kValue2, live_source));
  capturing_area.Flush();

  // Verify that a late pre-detach `KeyChanged()` carrying `initial_detached_id`
  // does not pop the new pending mutation.
  connected_observers = capturing_area.GetConnectedObservers();
  ASSERT_EQ(1u, connected_observers.size());
  mojo::Remote<mojom::blink::StorageAreaObserver>& recovery_observer =
      *connected_observers[0];

  recovery_observer->KeyChanged(KeyToUint8Vector(kKey),
                                ValueToUint8Vector(kValue), std::nullopt,
                                MakeSource(kPageUrl, initial_detached_id));
  recovery_observer.FlushForTesting();

  EXPECT_TRUE(IsIgnoringKeyMutations(*detached_area, kKey));
  EXPECT_TRUE(HasPendingMutationsForSource(*detached_area, refreshed_live_id));
  EXPECT_EQ(kValue2, detached_area->GetItem(kKey));
}

}  // namespace blink
