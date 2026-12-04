// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/send_tab_to_self/send_tab_to_self_entry.h"

#include <array>
#include <memory>
#include <vector>

#include "base/strings/string_number_conversions.h"
#include "base/strings/string_view_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/gtest_util.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/simple_test_tick_clock.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/common/signatures.h"
#include "components/send_tab_to_self/features.h"
#include "components/send_tab_to_self/page_context.h"
#include "components/send_tab_to_self/proto/send_tab_to_self.pb.h"
#include "components/send_tab_to_self/test_matchers.h"
#include "components/sessions/core/serialized_navigation_entry.h"
#include "components/sessions/core/serialized_navigation_entry_test_helper.h"
#include "components/sessions/core/session_constants.h"
#include "components/sync/base/features.h"
#include "components/sync/protocol/send_tab_to_self_specifics.pb.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace send_tab_to_self {

namespace {

using base::test::ScopedFeatureList;
using ::testing::_;
using ::testing::ElementsAre;
using ::testing::Eq;
using ::testing::Field;
using ::testing::IsEmpty;
using ::testing::Not;
using ::testing::Pointee;
using ::testing::Property;
using ::testing::UnorderedElementsAre;

MATCHER_P(MatchesPageContext, fields_matcher, "") {
  return testing::ExplainMatchResult(
      Field("fields", &PageContext::FormFieldInfo::fields, fields_matcher),
      arg.form_field_info, result_listener);
}

MATCHER_P7(MatchesEntry,
           guid,
           url,
           title,
           device_name,
           target_device_sync_cache_guid,
           page_context_matcher,
           navigation_history_matcher,
           "") {
  return testing::ExplainMatchResult(
             Property("GUID", &SendTabToSelfEntry::GetGUID, guid), arg,
             result_listener) &&
         testing::ExplainMatchResult(
             Property("URL", &SendTabToSelfEntry::GetURL, url), arg,
             result_listener) &&
         testing::ExplainMatchResult(
             Property("Title", &SendTabToSelfEntry::GetTitle, title), arg,
             result_listener) &&
         testing::ExplainMatchResult(
             Property("DeviceName", &SendTabToSelfEntry::GetDeviceName,
                      device_name),
             arg, result_listener) &&
         testing::ExplainMatchResult(
             Property("TargetDeviceSyncCacheGuid",
                      &SendTabToSelfEntry::GetTargetDeviceSyncCacheGuid,
                      target_device_sync_cache_guid),
             arg, result_listener) &&
         testing::ExplainMatchResult(
             Property("PageContext", &SendTabToSelfEntry::GetPageContext,
                      page_context_matcher),
             arg, result_listener) &&
         testing::ExplainMatchResult(
             Property("NavigationHistory",
                      &SendTabToSelfEntry::GetNavigationHistory,
                      navigation_history_matcher),
             arg, result_listener);
}

MATCHER_P(MatchesNavigation, url, "") {
  return arg.virtual_url() == url;
}

MATCHER_P2(MatchesNavigationHistory,
           navigations_matcher,
           current_index_matcher,
           "") {
  return testing::ExplainMatchResult(
             Field("navigations", &NavigationHistory::navigations,
                   navigations_matcher),
             arg, result_listener) &&
         testing::ExplainMatchResult(
             Field("current_navigation_index",
                   &NavigationHistory::current_navigation_index,
                   current_index_matcher),
             arg, result_listener);
}

PageContext::FormField MakeFormField(std::u16string id_attribute,
                                     std::u16string value) {
  PageContext::FormField field;
  field.id_attribute = std::move(id_attribute);
  field.form_control_type = autofill::FormControlType::kInputText;
  field.value = std::move(value);
  return field;
}

sessions::SerializedNavigationEntry CreateNavigation(const std::string& url) {
  sessions::SerializedNavigationEntry nav =
      sessions::SerializedNavigationEntryTestHelper::CreateNavigationForTest();
  nav.set_virtual_url(GURL(url));
  return nav;
}

TEST(SendTabToSelfEntry, SharedTime) {
  const SendTabToSelfEntry e("1", GURL("http://example.com"), "bar",
                             base::Time::FromTimeT(10), "device", "device2",
                             PageContext(), NavigationHistory());
  EXPECT_EQ("bar", e.GetTitle());
  // Getters return Base::Time values.
  EXPECT_EQ(e.GetSharedTime(), base::Time::FromTimeT(10));
}

// Tests that the send tab to self entry is correctly encoded to
// sync_pb::SendTabToSelfSpecifics.
TEST(SendTabToSelfEntry, AsProto) {
  const SendTabToSelfEntry entry("1", GURL("http://example.com"), "bar",
                                 base::Time::FromTimeT(10), "device", "device2",
                                 PageContext(), NavigationHistory());
  const SendTabToSelfLocal pb_entry = entry.AsLocalProto();
  const sync_pb::SendTabToSelfSpecifics& specifics = pb_entry.specifics();

  EXPECT_EQ(entry.GetGUID(), specifics.guid());
  EXPECT_EQ(entry.GetURL().spec(), specifics.url());
  EXPECT_EQ(entry.GetTitle(), specifics.title());
  EXPECT_EQ(entry.GetDeviceName(), specifics.device_name());
  EXPECT_EQ(entry.GetTargetDeviceSyncCacheGuid(),
            specifics.target_device_sync_cache_guid());
  EXPECT_EQ(entry.GetSharedTime().ToDeltaSinceWindowsEpoch().InMicroseconds(),
            specifics.shared_time_usec());
  EXPECT_FALSE(specifics.has_page_context());
  EXPECT_FALSE(specifics.has_opened_time_windows_epoch_micros());
  EXPECT_FALSE(specifics.has_activated_time_windows_epoch_micros());
}

// Tests that the send tab to self entry is correctly parsed from
// sync_pb::SendTabToSelfSpecifics.
TEST(SendTabToSelfEntry, FromProto) {
  sync_pb::SendTabToSelfSpecifics pb_entry;
  pb_entry.set_guid("1");
  pb_entry.set_url("http://example.com/");
  pb_entry.set_title("title");
  pb_entry.set_device_name("device");
  pb_entry.set_target_device_sync_cache_guid("device");
  pb_entry.set_shared_time_usec(1);

  std::unique_ptr<SendTabToSelfEntry> entry =
      SendTabToSelfEntry::FromProto(pb_entry, base::Time::FromTimeT(10));
  ASSERT_THAT(entry, testing::NotNull());
  EXPECT_THAT(*entry, MatchesEntry(pb_entry.guid(), GURL(pb_entry.url()),
                                   pb_entry.title(), pb_entry.device_name(),
                                   pb_entry.target_device_sync_cache_guid(),
                                   MatchesPageContext(IsEmpty()),
                                   MatchesNavigationHistory(
                                       IsEmpty(), testing::Eq(std::nullopt))));
  EXPECT_FALSE(entry->IsOpened());
  EXPECT_FALSE(entry->IsActivated());
}

// Tests that `FromProto` rejects entries with non-HTTP(S) or invalid URLs.
TEST(SendTabToSelfEntry, FromProto_InvalidUrl) {
  sync_pb::SendTabToSelfSpecifics pb_entry;
  pb_entry.set_guid("1");
  pb_entry.set_device_name("device");
  pb_entry.set_target_device_sync_cache_guid("device");
  pb_entry.set_shared_time_usec(1);

  // Invalid scheme.
  pb_entry.set_url("chrome://flags");
  EXPECT_EQ(nullptr,
            SendTabToSelfEntry::FromProto(pb_entry, base::Time::FromTimeT(10)));

  pb_entry.set_url("about:blank");
  EXPECT_EQ(nullptr,
            SendTabToSelfEntry::FromProto(pb_entry, base::Time::FromTimeT(10)));

  // Invalid URL.
  pb_entry.set_url("invalid_url");
  EXPECT_EQ(nullptr,
            SendTabToSelfEntry::FromProto(pb_entry, base::Time::FromTimeT(10)));
}

// Verifies the exact 10-day expiration boundary when
// `kSyncCrossDevice14DayExpiry` is disabled.
TEST(SendTabToSelfEntry, IsExpiredWithDefaultExpiry) {
  ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(syncer::kSyncCrossDevice14DayExpiry);
  const base::Time shared_time = base::Time::FromTimeT(10);
  const SendTabToSelfEntry entry("1", GURL("http://example.com"), "bar",
                                 shared_time, "device1", "device1",
                                 PageContext(), NavigationHistory());

  EXPECT_FALSE(entry.IsExpired(shared_time - base::Days(15)));
  EXPECT_FALSE(
      entry.IsExpired(shared_time + base::Days(10) - base::Microseconds(1)));
  EXPECT_TRUE(entry.IsExpired(shared_time + base::Days(10)));
}

// Verifies that entries expire at 14 days instead of 10 days when
// `kSyncCrossDevice14DayExpiry` is enabled.
TEST(SendTabToSelfEntry, IsExpiredWithUnifiedExpiry) {
  ScopedFeatureList feature_list{syncer::kSyncCrossDevice14DayExpiry};
  const base::Time shared_time = base::Time::FromTimeT(10);
  const SendTabToSelfEntry entry("1", GURL("http://example.com"), "bar",
                                 shared_time, "device1", "device1",
                                 PageContext(), NavigationHistory());

  EXPECT_FALSE(entry.IsExpired(shared_time - base::Days(15)));
  EXPECT_FALSE(entry.IsExpired(shared_time + base::Days(10)));
  EXPECT_FALSE(
      entry.IsExpired(shared_time + base::Days(14) - base::Microseconds(1)));
  EXPECT_TRUE(entry.IsExpired(shared_time + base::Days(14)));
}

// Tests that the send tab to self entry rejects strings that are not utf8.
TEST(SendTabToSelfEntry, InvalidStrings) {
  const std::array<char16_t, 1> term = {u'\uFDD1'};
  std::string invalid_utf8 = base::UTF16ToUTF8(base::as_string_view(term));

  const SendTabToSelfEntry invalid1(
      "1", GURL("http://example.com"), invalid_utf8, base::Time::FromTimeT(10),
      "device", "device", PageContext(), NavigationHistory());

  EXPECT_EQ("1", invalid1.GetGUID());

  const SendTabToSelfEntry invalid2(invalid_utf8, GURL("http://example.com"),
                                    "title", base::Time::FromTimeT(10),
                                    "device", "device", PageContext(),
                                    NavigationHistory());

  EXPECT_EQ(invalid_utf8, invalid2.GetGUID());

  const SendTabToSelfEntry invalid3(
      "1", GURL("http://example.com"), "title", base::Time::FromTimeT(10),
      invalid_utf8, "device", PageContext(), NavigationHistory());

  EXPECT_EQ("1", invalid3.GetGUID());

  const SendTabToSelfEntry invalid4(
      "1", GURL("http://example.com"), "title", base::Time::FromTimeT(10),
      "device", invalid_utf8, PageContext(), NavigationHistory());

  EXPECT_EQ("1", invalid4.GetGUID());

  sync_pb::SendTabToSelfSpecifics pb_entry;
  pb_entry.set_guid(invalid_utf8);
  pb_entry.set_url("http://example.com/");
  pb_entry.set_title(invalid_utf8);
  pb_entry.set_device_name(invalid_utf8);
  pb_entry.set_target_device_sync_cache_guid("device");
  pb_entry.set_shared_time_usec(1);

  EXPECT_THAT(
      SendTabToSelfEntry::FromProto(pb_entry, base::Time::FromTimeT(10)),
      Pointee(Property(&SendTabToSelfEntry::GetGUID, invalid_utf8)));
}

// Tests that the send tab to self entry is correctly encoded to
// sync_pb::SendTabToSelfSpecifics.
TEST(SendTabToSelfEntry, MarkAsOpened) {
  SendTabToSelfEntry entry("1", GURL("http://example.com"), "bar",
                           base::Time::FromTimeT(10), "device", "device2",
                           PageContext(), NavigationHistory());
  EXPECT_FALSE(entry.IsOpened());
  entry.MarkOpened(base::Time::FromTimeT(20));
  EXPECT_TRUE(entry.IsOpened());

  sync_pb::SendTabToSelfSpecifics pb_entry;
  pb_entry.set_guid("1");
  pb_entry.set_url("http://example.com/");
  pb_entry.set_title("title");
  pb_entry.set_device_name("device");
  pb_entry.set_target_device_sync_cache_guid("device");
  pb_entry.set_shared_time_usec(1);
  pb_entry.set_opened(true);

  EXPECT_THAT(
      SendTabToSelfEntry::FromProto(pb_entry, base::Time::FromTimeT(10)),
      Pointee(Property(&SendTabToSelfEntry::IsOpened, true)));
}

TEST(SendTabToSelfEntry, PageContextRoundTrip) {
  PageContext context;
  PageContext::FormField field = MakeFormField(u"id1", u"value1");
  field.autofill_signature.form_signature = autofill::FormSignature(12345u);
  field.autofill_signature.field_signature = autofill::FieldSignature(6789u);
  field.autofill_types = {sync_pb::FormField_AutofillFieldType_USERNAME,
                          sync_pb::FormField_AutofillFieldType_EMAIL_ADDRESS};

  context.form_field_info.fields.push_back(std::move(field));

  const SendTabToSelfEntry entry("1", GURL("http://example.com"), "title",
                                 base::Time::FromTimeT(10), "device", "device2",
                                 context, NavigationHistory());

  const SendTabToSelfLocal local_proto = entry.AsLocalProto();

  std::unique_ptr<SendTabToSelfEntry> restored = SendTabToSelfEntry::FromProto(
      local_proto.specifics(), base::Time::FromTimeT(10));

  EXPECT_THAT(
      restored,
      Pointee(MatchesEntry(
          _, _, _, _, _,
          MatchesPageContext(ElementsAre(MatchesFormField(
              Eq(u"id1"), _, _, Eq(u"value1"),
              MatchesAutofillSignature(autofill::FormSignature(12345u),
                                       autofill::FieldSignature(6789u)),
              UnorderedElementsAre(
                  sync_pb::FormField_AutofillFieldType_USERNAME,
                  sync_pb::FormField_AutofillFieldType_EMAIL_ADDRESS)))),
          MatchesNavigationHistory(IsEmpty(), testing::Eq(std::nullopt)))));
}

TEST(SendTabToSelfEntry, PageContextSizeLimit) {
  PageContext context;
  // Add a field with a very large value to exceed 6 KB.
  context.form_field_info.fields.push_back(
      MakeFormField(u"id1", std::u16string(kMaxPageContextSizeBytes, u'a')));

  const SendTabToSelfEntry entry("1", GURL("http://example.com"), "bar",
                                 base::Time::FromTimeT(10), "device", "device2",
                                 context, NavigationHistory());

  const SendTabToSelfLocal pb_entry = entry.AsLocalProto();
  // The page context should be cleared because it exceeds the limit.
  EXPECT_FALSE(pb_entry.specifics().has_page_context());
}

TEST(SendTabToSelfEntry, TextFragment) {
  TextFragmentData tf_data;
  tf_data.text_start = "start";
  tf_data.text_end = "end";
  tf_data.prefix = "prefix";
  tf_data.suffix = "suffix";

  PageContext context;
  context.scroll_position.text_fragment = tf_data;

  SendTabToSelfEntry entry("1", GURL("http://example.com"), "bar",
                           base::Time::FromTimeT(10), "device", "device2",
                           context, NavigationHistory());

  EXPECT_EQ(tf_data, entry.GetPageContext().scroll_position.text_fragment);

  SendTabToSelfLocal local_pb = entry.AsLocalProto();
  EXPECT_TRUE(local_pb.specifics().has_page_context());
  EXPECT_TRUE(local_pb.specifics().page_context().has_scroll_position());
  EXPECT_TRUE(local_pb.specifics()
                  .page_context()
                  .scroll_position()
                  .has_text_fragment());
  EXPECT_EQ("start", local_pb.specifics()
                         .page_context()
                         .scroll_position()
                         .text_fragment()
                         .text_start());

  std::unique_ptr<SendTabToSelfEntry> entry2 =
      SendTabToSelfEntry::FromProto(local_pb.specifics(), base::Time::Now());
  EXPECT_EQ(tf_data, entry2->GetPageContext().scroll_position.text_fragment);
}

TEST(SendTabToSelfEntry, HistoryRoundTrip) {
  base::test::ScopedFeatureList feature_list(
      kSendTabToSelfPropagateNavigationHistory);

  std::vector<sessions::SerializedNavigationEntry> navigations;
  navigations.push_back(
      sessions::SerializedNavigationEntryTestHelper::CreateNavigationForTest());
  navigations.back().set_index(0);
  navigations.back().set_virtual_url(GURL("https://example.com/1"));
  navigations.push_back(
      sessions::SerializedNavigationEntryTestHelper::CreateNavigationForTest());
  navigations.back().set_index(1);
  navigations.back().set_virtual_url(GURL("https://example.com/2"));

  const SendTabToSelfEntry entry("1", GURL("https://example.com"), "title",
                                 base::Time::FromTimeT(10), "device", "device2",
                                 PageContext(),
                                 NavigationHistory(std::move(navigations), 1));

  EXPECT_THAT(entry.GetNavigationHistory(),
              MatchesNavigationHistory(
                  ElementsAre(MatchesNavigation("https://example.com/1"),
                              MatchesNavigation("https://example.com/2")),
                  Eq(1)));

  const SendTabToSelfLocal local_proto = entry.AsLocalProto();
  EXPECT_EQ(2, local_proto.specifics().navigation_size());
  EXPECT_EQ(1, local_proto.specifics().current_navigation_index());

  std::unique_ptr<SendTabToSelfEntry> entry2 = SendTabToSelfEntry::FromProto(
      local_proto.specifics(), base::Time::FromTimeT(10));

  EXPECT_THAT(entry2->GetNavigationHistory(),
              MatchesNavigationHistory(
                  ElementsAre(MatchesNavigation("https://example.com/1"),
                              MatchesNavigation("https://example.com/2")),
                  Eq(1)));
}

TEST(SendTabToSelfEntry, HistoryNotSerializedIfFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kSendTabToSelfPropagateNavigationHistory);

  std::vector<sessions::SerializedNavigationEntry> navigations;
  navigations.push_back(CreateNavigation("https://example.com/1"));

  // Even if navigation history is provided during construction...
  const SendTabToSelfEntry entry("1", GURL("https://example.com"), "title",
                                 base::Time::FromTimeT(10), "device", "device2",
                                 PageContext(),
                                 NavigationHistory(std::move(navigations), 0));

  // ...it shouldn't be serialized to proto if the feature is disabled.
  const SendTabToSelfLocal local_proto = entry.AsLocalProto();
  EXPECT_EQ(0, local_proto.specifics().navigation_size());
}

TEST(SendTabToSelfEntry, HistoryTruncation_Both) {
  base::test::ScopedFeatureList feature_list(
      kSendTabToSelfPropagateNavigationHistory);
  const int kMaxCount = sessions::gMaxPersistNavigationCount;
  ASSERT_EQ(6, kMaxCount);

  std::vector<sessions::SerializedNavigationEntry> navigations;
  navigations.push_back(CreateNavigation("https://example.com/0"));
  navigations.push_back(CreateNavigation("https://example.com/1"));
  navigations.push_back(CreateNavigation("https://example.com/2"));
  navigations.push_back(CreateNavigation("https://example.com/3"));
  navigations.push_back(CreateNavigation("https://example.com/4"));
  navigations.push_back(CreateNavigation("https://example.com/5"));
  navigations.push_back(CreateNavigation("https://example.com/6"));
  navigations.push_back(CreateNavigation("https://example.com/7"));
  navigations.push_back(CreateNavigation("https://example.com/8"));
  navigations.push_back(CreateNavigation("https://example.com/9"));
  navigations.push_back(CreateNavigation("https://example.com/10"));
  navigations.push_back(CreateNavigation("https://example.com/11"));
  navigations.push_back(CreateNavigation("https://example.com/12"));
  navigations.push_back(CreateNavigation("https://example.com/13"));
  navigations.push_back(CreateNavigation("https://example.com/14"));

  // Current index in the middle.
  const int kCurrentIndex = 7;
  const SendTabToSelfEntry entry(
      "1", GURL("https://example.com"), "title", base::Time::FromTimeT(10),
      "device", "device2", PageContext(),
      NavigationHistory(std::move(navigations), kCurrentIndex));

  EXPECT_THAT(entry.GetNavigationHistory(),
              MatchesNavigationHistory(
                  ElementsAre(MatchesNavigation("https://example.com/1"),
                              MatchesNavigation("https://example.com/2"),
                              MatchesNavigation("https://example.com/3"),
                              MatchesNavigation("https://example.com/4"),
                              MatchesNavigation("https://example.com/5"),
                              MatchesNavigation("https://example.com/6"),
                              MatchesNavigation("https://example.com/7"),
                              MatchesNavigation("https://example.com/8"),
                              MatchesNavigation("https://example.com/9"),
                              MatchesNavigation("https://example.com/10"),
                              MatchesNavigation("https://example.com/11"),
                              MatchesNavigation("https://example.com/12"),
                              MatchesNavigation("https://example.com/13")),
                  Eq(kMaxCount)));
}

TEST(SendTabToSelfEntry, HistoryTruncation_TooManyBack) {
  base::test::ScopedFeatureList feature_list(
      kSendTabToSelfPropagateNavigationHistory);
  const int kMaxCount = sessions::gMaxPersistNavigationCount;
  ASSERT_EQ(6, kMaxCount);

  std::vector<sessions::SerializedNavigationEntry> navigations;
  navigations.push_back(CreateNavigation("https://example.com/0"));
  navigations.push_back(CreateNavigation("https://example.com/1"));
  navigations.push_back(CreateNavigation("https://example.com/2"));
  navigations.push_back(CreateNavigation("https://example.com/3"));
  navigations.push_back(CreateNavigation("https://example.com/4"));
  navigations.push_back(CreateNavigation("https://example.com/5"));
  navigations.push_back(CreateNavigation("https://example.com/6"));
  navigations.push_back(CreateNavigation("https://example.com/7"));

  // Current index is at the very end.
  const int kCurrentIndex = 7;
  const SendTabToSelfEntry entry(
      "1", GURL("https://example.com"), "title", base::Time::FromTimeT(10),
      "device", "device2", PageContext(),
      NavigationHistory(std::move(navigations), kCurrentIndex));

  EXPECT_THAT(entry.GetNavigationHistory(),
              MatchesNavigationHistory(
                  ElementsAre(MatchesNavigation("https://example.com/1"),
                              MatchesNavigation("https://example.com/2"),
                              MatchesNavigation("https://example.com/3"),
                              MatchesNavigation("https://example.com/4"),
                              MatchesNavigation("https://example.com/5"),
                              MatchesNavigation("https://example.com/6"),
                              MatchesNavigation("https://example.com/7")),
                  Eq(kMaxCount)));
}

TEST(SendTabToSelfEntry, HistoryTruncation_TooManyForward) {
  base::test::ScopedFeatureList feature_list(
      kSendTabToSelfPropagateNavigationHistory);
  const int kMaxCount = sessions::gMaxPersistNavigationCount;
  ASSERT_EQ(6, kMaxCount);

  std::vector<sessions::SerializedNavigationEntry> navigations;
  navigations.push_back(CreateNavigation("https://example.com/0"));
  navigations.push_back(CreateNavigation("https://example.com/1"));
  navigations.push_back(CreateNavigation("https://example.com/2"));
  navigations.push_back(CreateNavigation("https://example.com/3"));
  navigations.push_back(CreateNavigation("https://example.com/4"));
  navigations.push_back(CreateNavigation("https://example.com/5"));
  navigations.push_back(CreateNavigation("https://example.com/6"));
  navigations.push_back(CreateNavigation("https://example.com/7"));

  // Current index is at the very beginning.
  const int kCurrentIndex = 0;
  const SendTabToSelfEntry entry(
      "1", GURL("https://example.com"), "title", base::Time::FromTimeT(10),
      "device", "device2", PageContext(),
      NavigationHistory(std::move(navigations), kCurrentIndex));

  EXPECT_THAT(entry.GetNavigationHistory(),
              MatchesNavigationHistory(
                  ElementsAre(MatchesNavigation("https://example.com/0"),
                              MatchesNavigation("https://example.com/1"),
                              MatchesNavigation("https://example.com/2"),
                              MatchesNavigation("https://example.com/3"),
                              MatchesNavigation("https://example.com/4"),
                              MatchesNavigation("https://example.com/5"),
                              MatchesNavigation("https://example.com/6")),
                  Eq(0)));
}

TEST(SendTabToSelfEntry, TimestampFieldsRoundTrip) {
  SendTabToSelfEntry entry("1", GURL("http://example.com"), "bar",
                           base::Time::FromTimeT(10), "device", "device2",
                           PageContext(), NavigationHistory());
  EXPECT_FALSE(entry.IsReceived());
  EXPECT_FALSE(entry.IsOpened());

  entry.MarkReceived(base::Time::FromTimeT(20));
  entry.MarkOpened(base::Time::FromTimeT(30));
  entry.MarkActivated(base::Time::FromTimeT(40));

  SendTabToSelfLocal local_pb = entry.AsLocalProto();
  EXPECT_TRUE(local_pb.specifics().has_received_time_windows_epoch_micros());
  EXPECT_TRUE(local_pb.specifics().has_opened_time_windows_epoch_micros());
  EXPECT_TRUE(local_pb.specifics().has_activated_time_windows_epoch_micros());

  std::unique_ptr<SendTabToSelfEntry> restored = SendTabToSelfEntry::FromProto(
      local_pb.specifics(), base::Time::FromTimeT(100));
  EXPECT_TRUE(restored->IsReceived());
  EXPECT_EQ(base::Time::FromTimeT(20), restored->GetReceivedTime());
  EXPECT_TRUE(restored->IsOpened());
  EXPECT_EQ(base::Time::FromTimeT(30), restored->GetOpenedTime());
  EXPECT_TRUE(restored->IsActivated());
  EXPECT_EQ(base::Time::FromTimeT(40), restored->GetActivatedTime());
}

}  // namespace
}  // namespace send_tab_to_self
