// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/web_applications/web_app_database_serialization.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/test/metrics/histogram_tester.h"
#include "base/types/expected.h"
#include "chrome/browser/web_applications/model/display_override.h"
#include "chrome/browser/web_applications/model/isolation_data.h"
#include "chrome/browser/web_applications/proto/web_app.pb.h"
#include "chrome/browser/web_applications/proto/web_app_url_pattern.pb.h"
#include "chrome/browser/web_applications/test/web_app_test.h"
#include "chrome/browser/web_applications/test/web_app_test_utils.h"
#include "chrome/browser/web_applications/web_app.h"
#include "chrome/browser/web_applications/web_app_constants.h"
#include "chrome/browser/web_applications/web_app_helpers.h"
#include "chrome/browser/web_applications/web_app_proto_utils.h"
#include "chrome/browser/web_applications/web_app_utils.h"
#include "components/sync/base/time.h"
#include "components/webapps/browser/installable/installable_metrics.h"
#include "components/webapps/common/web_app_id.h"
#include "components/webapps/isolated_web_apps/types/storage_location.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/safe_url_pattern.h"
#include "third_party/liburlpattern/part.h"

namespace web_app {
namespace {

using ::testing::ElementsAre;
using ::testing::IsNull;
using ::testing::NotNull;

// Creates a protobuf web app that passes the parsing checks.
std::tuple<proto::WebApp, webapps::AppId> CreateWebAppProtoForTesting(
    const std::string& name,
    const GURL& start_url) {
  proto::WebApp web_app;
  CHECK(start_url.is_valid());
  web_app.set_name(name);
  web_app.mutable_sync_data()->set_name(name);
  web_app.mutable_sync_data()->set_start_url(start_url.spec());
  webapps::ManifestId manifest_id =
      GenerateManifestIdFromStartUrlOnly(start_url);
  web_app.mutable_sync_data()->set_relative_manifest_id(
      RelativeManifestIdPath(manifest_id));
  web_app.mutable_sync_data()->set_user_display_mode_default(
      sync_pb::WebAppSpecifics_UserDisplayMode::
          WebAppSpecifics_UserDisplayMode_STANDALONE);
#if BUILDFLAG(IS_CHROMEOS)
  web_app.mutable_sync_data()->set_user_display_mode_cros(
      sync_pb::WebAppSpecifics_UserDisplayMode::
          WebAppSpecifics_UserDisplayMode_STANDALONE);
#endif
  web_app.set_scope(start_url.GetWithoutFilename().spec());
  web_app.mutable_management_data()->mutable_user_installed();
#if BUILDFLAG(IS_CHROMEOS)
  web_app.mutable_chromeos_data();
#endif
  web_app.set_install_state(
      proto::InstallState::INSTALLED_WITHOUT_OS_INTEGRATION);
  webapps::AppId app_id = GenerateAppIdFromManifestId(manifest_id);
  return {web_app, app_id};
}

using WebAppDatabaseSerializationTest = WebAppTest;

TEST_F(WebAppDatabaseSerializationTest, RandomWebApps) {
  // This tests attempts to ensure that the WebApp serialization code and
  // deserialization code is consistent when serialized back and forth from the
  // proto representation. The random web app generation should ensure that all
  // fields in all relevant combinations are tested.
  for (int i = 0; i < 1000; ++i) {
    test::CreateRandomWebAppParams params;
    params.seed = i;
    params.non_zero = i != 0;
    std::unique_ptr<WebApp> app = test::CreateRandomWebApp(params);
    std::unique_ptr<proto::WebApp> proto = WebAppToProto(*app);

    webapps::AppId app_id = GenerateAppIdFromManifestId(app->manifest_id());
    std::unique_ptr<WebApp> parsed_app = ParseWebAppProto(*proto, app_id);
    ASSERT_THAT(parsed_app, NotNull());
    ASSERT_EQ(*app, *parsed_app);
    std::unique_ptr<proto::WebApp> round_trip_proto =
        WebAppToProto(*parsed_app);
    ASSERT_THAT(round_trip_proto, NotNull());
    ASSERT_EQ(proto->SerializeAsString(),
              round_trip_proto->SerializeAsString());
  }
}

TEST_F(WebAppDatabaseSerializationTest, ParseWebAppProto_MissingSyncData) {
  base::HistogramTester tester;
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  proto.clear_sync_data();
  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
  EXPECT_THAT(tester.GetAllSamples("WebAppProto.Parse.Result"),
              base::BucketsAre(base::Bucket(ProtoParseResult::kNoSyncData, 1)));
}

TEST_F(WebAppDatabaseSerializationTest, ParseWebAppProto_MissingStartUrl) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  proto.mutable_sync_data()->clear_start_url();
  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest, ParseWebAppProto_InvalidStartUrl) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  proto.mutable_sync_data()->set_start_url("invalid-url");
  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_MissingRelativeManifestId) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  // Clear the field that should be populated by migration.
  proto.mutable_sync_data()->clear_relative_manifest_id();
  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest, ParseWebAppProto_MissingScope) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  proto.clear_scope();
  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest, ParseWebAppProto_InvalidScope) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  proto.set_scope("invalid-scope");
  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest, ParseWebAppProto_ScopeWithQuery) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  // Set a scope with a query, which should have been removed by migration.
  proto.set_scope("https://example.com/path?query=1");
  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest, ParseWebAppProto_ScopeWithRef) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  // Set a scope with a ref, which should have been removed by migration.
  proto.set_scope("https://example.com/path#ref");
  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_MissingUserDisplayMode) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  proto.mutable_sync_data()->clear_user_display_mode_default();
#if BUILDFLAG(IS_CHROMEOS)
  proto.mutable_sync_data()->clear_user_display_mode_cros();
#endif
  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_MissingCurrentPlatformUserDisplayMode) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
#if BUILDFLAG(IS_CHROMEOS)
  proto.mutable_sync_data()->clear_user_display_mode_cros();
  proto.mutable_sync_data()->set_user_display_mode_default(
      sync_pb::WebAppSpecifics_UserDisplayMode_STANDALONE);
#else
  proto.mutable_sync_data()->clear_user_display_mode_default();
  proto.mutable_sync_data()->set_user_display_mode_cros(
      sync_pb::WebAppSpecifics_UserDisplayMode_STANDALONE);
#endif
  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_MissingManagementData) {
  base::HistogramTester tester;
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  proto.clear_management_data();
  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
  EXPECT_THAT(
      tester.GetAllSamples("WebAppProto.Parse.Result"),
      base::BucketsAre(base::Bucket(ProtoParseResult::kNoManagementData, 1)));
}

TEST_F(WebAppDatabaseSerializationTest, ParseWebAppProto_EmptyManagementData) {
  base::HistogramTester tester;
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  proto.mutable_management_data()->Clear();
  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
  EXPECT_THAT(
      tester.GetAllSamples("WebAppProto.Parse.Result"),
      base::BucketsAre(base::Bucket(
          ProtoParseResult::kNoSourcesInManagementDataAndNotUninstalling, 1)));

  // Uninstalling apps with zero sources in management_data should parse
  // successfully and round-trip through WebAppToProto() cleanly.
  proto.set_is_uninstalling(true);
  std::unique_ptr<WebApp> uninstalling_app = ParseWebAppProto(proto, app_id);
  ASSERT_THAT(uninstalling_app, NotNull());
  EXPECT_TRUE(uninstalling_app->GetSources().empty());
  EXPECT_TRUE(uninstalling_app->is_uninstalling());

  std::unique_ptr<proto::WebApp> round_trip_proto =
      WebAppToProto(*uninstalling_app);
  ASSERT_THAT(round_trip_proto, NotNull());
  EXPECT_TRUE(round_trip_proto->has_management_data());
  std::unique_ptr<WebApp> reparsed_app =
      ParseWebAppProto(*round_trip_proto, app_id);
  ASSERT_THAT(reparsed_app, NotNull());
  EXPECT_EQ(*uninstalling_app, *reparsed_app);
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_DeprecatedSourcesOrExternalConfigPresent) {
  base::HistogramTester tester;
  proto::WebApp proto_sources;
  webapps::AppId app_id1;
  std::tie(proto_sources, app_id1) =
      CreateWebAppProtoForTesting("Test App 1", GURL("https://example.com/"));
  proto_sources.mutable_sources()->set_user_installed(true);
  EXPECT_THAT(ParseWebAppProto(proto_sources, app_id1), IsNull());

  proto::WebApp proto_external_config;
  webapps::AppId app_id2;
  std::tie(proto_external_config, app_id2) =
      CreateWebAppProtoForTesting("Test App 2", GURL("https://example2.com/"));
  proto_external_config.add_management_to_external_config_info()
      ->set_management(proto::WEB_APP_MANAGEMENT_TYPE_POLICY);
  EXPECT_THAT(ParseWebAppProto(proto_external_config, app_id2), IsNull());

  EXPECT_THAT(
      tester.GetAllSamples("WebAppProto.Parse.Result"),
      base::BucketsAre(base::Bucket(
          ProtoParseResult::kDeprecatedSourcesOrExternalConfigPresent, 2)));
}

TEST_F(WebAppDatabaseSerializationTest, ParseWebAppProto_MissingName) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  proto.clear_name();
  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest, ParseWebAppProto_MissingInstallState) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  proto.clear_install_state();
  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_InconsistentOsIntegrationStateOk) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  proto.set_install_state(proto::InstallState::INSTALLED_WITH_OS_INTEGRATION);
  proto.clear_current_os_integration_states();  // Remove OS state
  EXPECT_THAT(ParseWebAppProto(proto, app_id), NotNull());

  proto::WebApp proto2;
  webapps::AppId app_id2;
  std::tie(proto2, app_id2) =
      CreateWebAppProtoForTesting("Test App 2", GURL("https://example2.com/"));
  proto2.set_install_state(proto::InstallState::INSTALLED_WITH_OS_INTEGRATION);
  proto2.mutable_current_os_integration_states()
      ->clear_shortcut();  // Remove shortcut state specifically
  EXPECT_THAT(ParseWebAppProto(proto2, app_id2), NotNull());
}

#if BUILDFLAG(IS_CHROMEOS)
TEST_F(WebAppDatabaseSerializationTest, ParseWebAppProto_MissingCrOSData) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  proto.clear_chromeos_data();
  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}
#else
TEST_F(WebAppDatabaseSerializationTest, ParseWebAppProto_HasCrOSData) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  proto.mutable_chromeos_data();  // Add CrOS data on non-CrOS
  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}
#endif  // BUILDFLAG(IS_CHROMEOS)

TEST_F(WebAppDatabaseSerializationTest, ParseWebAppProto_InvalidFileHandler) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  auto* handler = proto.add_file_handlers();
  // Missing action
  handler->set_launch_type(proto::WebAppFileHandler::LAUNCH_TYPE_SINGLE_CLIENT);
  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());

  proto::WebApp proto2;
  webapps::AppId app_id2;
  std::tie(proto2, app_id2) =
      CreateWebAppProtoForTesting("Test App 2", GURL("https://example2.com/"));
  auto* handler2 = proto2.add_file_handlers();
  handler2->set_action("https://example.com/handle");
  // Missing launch type
  EXPECT_THAT(ParseWebAppProto(proto2, app_id2), IsNull());

  proto::WebApp proto3;
  webapps::AppId app_id3;
  std::tie(proto3, app_id3) =
      CreateWebAppProtoForTesting("Test App 3", GURL("https://example3.com/"));
  auto* handler3 = proto3.add_file_handlers();
  handler3->set_action("invalid-action");  // Invalid action URL
  handler3->set_launch_type(
      proto::WebAppFileHandler::LAUNCH_TYPE_SINGLE_CLIENT);
  EXPECT_THAT(ParseWebAppProto(proto3, app_id3), IsNull());

  proto::WebApp proto4;
  webapps::AppId app_id4;
  std::tie(proto4, app_id4) =
      CreateWebAppProtoForTesting("Test App 4", GURL("https://example4.com/"));
  auto* handler4 = proto4.add_file_handlers();
  handler4->set_action("https://example.com/handle");
  handler4->set_launch_type(
      proto::WebAppFileHandler::LAUNCH_TYPE_SINGLE_CLIENT);
  auto* accept = handler4->add_accept();
  // Missing mimetype
  accept->add_file_extensions(".txt");
  EXPECT_THAT(ParseWebAppProto(proto4, app_id4), IsNull());

  // Invalid/pseudo-MIME types in accept entries are filtered out when loading
  // from disk while retaining valid accept entries.
  proto::WebApp proto5;
  webapps::AppId app_id5;
  std::tie(proto5, app_id5) =
      CreateWebAppProtoForTesting("Test App 5", GURL("https://example5.com/"));
  auto* handler5 = proto5.add_file_handlers();
  handler5->set_action("https://example5.com/handle");
  handler5->set_launch_type(
      proto::WebAppFileHandler::LAUNCH_TYPE_SINGLE_CLIENT);
  for (const char* invalid_mime :
       {"x-scheme-handler/mailto", "x-content/image-dcf", "x-directory/normal",
        "x-special/socket", "x-custom/foo"}) {
    auto* invalid_accept = handler5->add_accept();
    invalid_accept->set_mimetype(invalid_mime);
    invalid_accept->add_file_extensions(".bad");
  }
  auto* valid_accept = handler5->add_accept();
  valid_accept->set_mimetype("application/foo");
  valid_accept->add_file_extensions(".foo");

  // A file handler whose accept entries are all invalid is omitted entirely.
  auto* handler5_invalid_only = proto5.add_file_handlers();
  handler5_invalid_only->set_action("https://example5.com/handle_invalid");
  handler5_invalid_only->set_launch_type(
      proto::WebAppFileHandler::LAUNCH_TYPE_SINGLE_CLIENT);
  auto* invalid_only_accept = handler5_invalid_only->add_accept();
  invalid_only_accept->set_mimetype("x-scheme-handler/mailto");
  invalid_only_accept->add_file_extensions(".bad");

  // An extension-only file handler with an empty mimetype (used by ChromeOS
  // System Web Apps like the Files app) is preserved.
  auto* handler5_extension_only = proto5.add_file_handlers();
  handler5_extension_only->set_action("https://example5.com/mount_archive");
  handler5_extension_only->set_launch_type(
      proto::WebAppFileHandler::LAUNCH_TYPE_SINGLE_CLIENT);
  auto* extension_only_accept = handler5_extension_only->add_accept();
  extension_only_accept->set_mimetype("");
  extension_only_accept->add_file_extensions(".zip");

  std::unique_ptr<WebApp> parsed_app5 = ParseWebAppProto(proto5, app_id5);
  ASSERT_NE(parsed_app5, nullptr);
  ASSERT_EQ(parsed_app5->file_handlers().size(), 2u);
  ASSERT_EQ(parsed_app5->file_handlers()[0].accept.size(), 1u);
  EXPECT_EQ(parsed_app5->file_handlers()[0].accept[0].mime_type,
            "application/foo");
  ASSERT_EQ(parsed_app5->file_handlers()[1].accept.size(), 1u);
  EXPECT_EQ(parsed_app5->file_handlers()[1].accept[0].mime_type, "");
  EXPECT_THAT(parsed_app5->file_handlers()[1].accept[0].file_extensions,
              testing::ElementsAre(".zip"));
}

TEST_F(WebAppDatabaseSerializationTest, ParseWebAppProto_InvalidShareTarget) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  auto* target = proto.mutable_share_target();
  // Missing action
  target->set_method(proto::ShareTarget::METHOD_GET);
  target->set_enctype(proto::ShareTarget::ENCTYPE_FORM_URL_ENCODED);
  target->mutable_params();
  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());

  proto::WebApp proto2;
  webapps::AppId app_id2;
  std::tie(proto2, app_id2) =
      CreateWebAppProtoForTesting("Test App 2", GURL("https://example2.com/"));
  auto* target2 = proto2.mutable_share_target();
  target2->set_action("invalid-action");  // Invalid action URL
  target2->set_method(proto::ShareTarget::METHOD_GET);
  target2->set_enctype(proto::ShareTarget::ENCTYPE_FORM_URL_ENCODED);
  target2->mutable_params();
  EXPECT_THAT(ParseWebAppProto(proto2, app_id2), IsNull());

  proto::WebApp proto3;
  webapps::AppId app_id3;
  std::tie(proto3, app_id3) =
      CreateWebAppProtoForTesting("Test App 3", GURL("https://example3.com/"));
  auto* target3 = proto3.mutable_share_target();
  target3->set_action("https://example.com/share");
  target3->set_method(proto::ShareTarget::METHOD_POST);
  target3->set_enctype(proto::ShareTarget::ENCTYPE_MULTIPART_FORM_DATA);
  auto* params3 = target3->mutable_params();
  auto* file = params3->add_files();
  // Missing file name
  file->add_accept(".jpg");
  EXPECT_THAT(ParseWebAppProto(proto3, app_id3), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest, ParseWebAppProto_InvalidShortcut) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  auto* shortcut = proto.add_shortcuts_menu_item_infos();
  // Missing name
  shortcut->set_url("https://example.com/shortcut");
  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());

  proto::WebApp proto2;
  webapps::AppId app_id2;
  std::tie(proto2, app_id2) =
      CreateWebAppProtoForTesting("Test App 2", GURL("https://example2.com/"));
  auto* shortcut2 = proto2.add_shortcuts_menu_item_infos();
  shortcut2->set_name("Shortcut Name");
  // Missing URL
  EXPECT_THAT(ParseWebAppProto(proto2, app_id2), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_MismatchedShortcutSizes) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  auto* shortcut = proto.add_shortcuts_menu_item_infos();
  shortcut->set_name("Shortcut Name");
  shortcut->set_url("https://example.com/shortcut");
  // Add one shortcut info but two downloaded size entries
  proto.add_downloaded_shortcuts_menu_icons_sizes();
  proto.add_downloaded_shortcuts_menu_icons_sizes();
  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_InvalidProtocolHandler) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  auto* handler = proto.add_protocol_handlers();
  // Missing protocol
  handler->set_url("https://example.com/handle?q=%s");
  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());

  proto::WebApp proto2;
  webapps::AppId app_id2;
  std::tie(proto2, app_id2) =
      CreateWebAppProtoForTesting("Test App 2", GURL("https://example2.com/"));
  auto* handler2 = proto2.add_protocol_handlers();
  handler2->set_protocol("web+test");
  // Missing URL
  EXPECT_THAT(ParseWebAppProto(proto2, app_id2), IsNull());

  proto::WebApp proto3;
  webapps::AppId app_id3;
  std::tie(proto3, app_id3) =
      CreateWebAppProtoForTesting("Test App 3", GURL("https://example3.com/"));
  auto* handler3 = proto3.add_protocol_handlers();
  handler3->set_protocol("web+test");
  handler3->set_url("invalid-url");  // Invalid URL
  EXPECT_THAT(ParseWebAppProto(proto3, app_id3), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_InvalidScopeExtension) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  auto* ext = proto.add_scope_extensions();
  // Missing origin
  ext->set_has_origin_wildcard(false);
  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());

  proto::WebApp proto2;
  webapps::AppId app_id2;
  std::tie(proto2, app_id2) =
      CreateWebAppProtoForTesting("Test App 2", GURL("https://example2.com/"));
  auto* ext2 = proto2.add_scope_extensions();
  ext2->set_origin("https://test.com");
  // Missing has_origin_wildcard
  EXPECT_THAT(ParseWebAppProto(proto2, app_id2), IsNull());

  proto::WebApp proto3;
  webapps::AppId app_id3;
  std::tie(proto3, app_id3) =
      CreateWebAppProtoForTesting("Test App 3", GURL("https://example3.com/"));
  auto* ext3 = proto3.add_scope_extensions();
  ext3->set_origin("invalid-origin");  // Invalid origin
  ext3->set_has_origin_wildcard(false);
  EXPECT_THAT(ParseWebAppProto(proto3, app_id3), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_InvalidValidatedScopeExtension) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  auto* ext = proto.add_scope_extensions_validated();
  ext->set_origin("https://test.com");
  ext->set_scope("https://different.com");  // Different origin scope
  ext->set_has_origin_wildcard(false);
  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest, ParseWebAppProto_InvalidManifestUrl) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  proto.set_manifest_url("invalid-url");
  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_InvalidManagementData) {
  base::HistogramTester tester;
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  auto* policy_config = proto.mutable_management_data()->mutable_policy();
  policy_config->set_is_placeholder(false);
  policy_config->add_install_urls("invalid-url");  // Invalid install URL
  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());

  proto::WebApp proto2;
  webapps::AppId app_id2;
  std::tie(proto2, app_id2) =
      CreateWebAppProtoForTesting("Test App 2", GURL("https://example2.com/"));
  auto* store_config =
      proto2.mutable_management_data()->mutable_web_app_store();
  store_config->add_additional_policy_ids("");  // Empty policy ID
  EXPECT_THAT(ParseWebAppProto(proto2, app_id2), IsNull());

  EXPECT_THAT(
      tester.GetAllSamples("WebAppProto.Parse.Result"),
      base::BucketsAre(base::Bucket(ProtoParseResult::kInvalidInstallUrl, 1),
                       base::Bucket(ProtoParseResult::kEmptyPolicyId, 1)));
}

// --- Tests for IsolationData ---

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_InvalidIsolationData_Version) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  auto* isolation_data = proto.mutable_isolation_data();
  isolation_data->set_version("invalid-version");  // Invalid version format
  // Set a valid location to isolate the version check
  isolation_data->mutable_proxy()->set_proxy_url("https://proxy.com");
  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_InvalidIsolationData_Location) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  auto* isolation_data = proto.mutable_isolation_data();
  isolation_data->set_version("1.0.0");
  // Set an invalid location (e.g., empty proxy URL)
  isolation_data->mutable_proxy()->set_proxy_url("");
  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());

  proto::WebApp proto2;
  webapps::AppId app_id2;
  std::tie(proto2, app_id2) =
      CreateWebAppProtoForTesting("Test App 2", GURL("https://example2.com/"));
  auto* isolation_data2 = proto2.mutable_isolation_data();
  isolation_data2->set_version("1.0.0");
  // Set an invalid location (non-ASCII owned bundle name)
  isolation_data2->mutable_owned_bundle()->set_dir_name_ascii("日本");
  EXPECT_THAT(ParseWebAppProto(proto2, app_id2), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_InvalidIsolationData_PendingLocation) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  auto* isolation_data = proto.mutable_isolation_data();
  isolation_data->set_version("1.0.0");
  isolation_data->mutable_proxy()->set_proxy_url(
      "https://proxy.com");  // Valid current location

  auto* pending_info = isolation_data->mutable_pending_update_info();
  pending_info->set_version("2.0.0");
  // Set an invalid pending location
  pending_info->mutable_proxy()->set_proxy_url("invalid-url");
  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_InvalidIsolationData_MismatchedDevMode) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  auto* isolation_data = proto.mutable_isolation_data();
  isolation_data->set_version("1.0.0");
  // Current location: Owned bundle, dev_mode = false
  isolation_data->mutable_owned_bundle()->set_dir_name_ascii("bundle");
  isolation_data->mutable_owned_bundle()->set_dev_mode(false);

  auto* pending_info = isolation_data->mutable_pending_update_info();
  pending_info->set_version("2.0.0");
  // Pending location: Owned bundle, dev_mode = true (mismatch)
  pending_info->mutable_owned_bundle()->set_dir_name_ascii("bundle_v2");
  pending_info->mutable_owned_bundle()->set_dev_mode(true);

  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_InvalidIsolationData_PendingVersion) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  auto* isolation_data = proto.mutable_isolation_data();
  isolation_data->set_version("1.0.0");
  isolation_data->mutable_proxy()->set_proxy_url(
      "https://proxy.com");  // Valid current location

  auto* pending_info = isolation_data->mutable_pending_update_info();
  pending_info->set_version("invalid-version");  // Invalid pending version
  // Set a valid pending location
  pending_info->mutable_proxy()->set_proxy_url("https://proxy-v2.com");

  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

// Note: Testing invalid integrity block data requires more setup/mocking.

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_InvalidIsolationData_UpdateManifestUrl) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  auto* isolation_data = proto.mutable_isolation_data();
  isolation_data->set_version("1.0.0");
  isolation_data->mutable_proxy()->set_proxy_url("https://proxy.com");
  isolation_data->set_update_manifest_url("invalid-url");  // Invalid URL
  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_InvalidIsolationData_UpdateChannel) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  auto* isolation_data = proto.mutable_isolation_data();
  isolation_data->set_version("1.0.0");
  isolation_data->mutable_proxy()->set_proxy_url("https://proxy.com");
  isolation_data->set_update_channel("");  // Invalid channel
  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_IsolationData_NonDevModeUpdateChannel) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("isolated-app://random_name"));
  auto* isolation_data = proto.mutable_isolation_data();
  isolation_data->set_version("1.0.0");
  isolation_data->mutable_owned_bundle()->set_dir_name_ascii("bundle");
  isolation_data->mutable_owned_bundle()->set_dev_mode(false);
  isolation_data->set_update_channel("beta");

  std::unique_ptr<WebApp> web_app = ParseWebAppProto(proto, app_id);
  ASSERT_THAT(web_app, NotNull());
  ASSERT_TRUE(web_app->isolation_data().has_value());
  EXPECT_FALSE(web_app->isolation_data()->location().dev_mode());
  EXPECT_EQ(*UpdateChannel::Create("beta"),
            web_app->isolation_data()->update_channel());
}

// --- Tests for GeneratedIconFix ---

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_InvalidGeneratedIconFix_MissingSource) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  auto* fix = proto.mutable_generated_icon_fix();
  // Missing source
  fix->set_window_start_time(syncer::TimeToProtoTime(base::Time::Now()));
  fix->set_attempt_count(1);
  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_InvalidGeneratedIconFix_MissingWindowStart) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  auto* fix = proto.mutable_generated_icon_fix();
  fix->set_source(
      proto::GeneratedIconFixSource::GENERATED_ICON_FIX_SOURCE_SYNC_INSTALL);
  // Missing window_start_time
  fix->set_attempt_count(1);
  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_InvalidGeneratedIconFix_MissingAttemptCount) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  auto* fix = proto.mutable_generated_icon_fix();
  fix->set_source(
      proto::GeneratedIconFixSource::GENERATED_ICON_FIX_SOURCE_SYNC_INSTALL);
  fix->set_window_start_time(syncer::TimeToProtoTime(base::Time::Now()));
  // Missing attempt_count
  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

// --- Tests for PendingUpdateInfo ---
TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_InvalidPendingUpdateInfo) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  auto* fix = proto.mutable_pending_update_info();
  fix->Clear();

  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_HasPendingUpdateInfo_NewName) {
  base::HistogramTester tester;
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  auto* fix = proto.mutable_pending_update_info();
  fix->set_name("Pending Update Name");
  fix->set_was_ignored(false);
  EXPECT_THAT(ParseWebAppProto(proto, app_id), NotNull());
  EXPECT_THAT(tester.GetAllSamples("WebAppProto.Parse.Result"),
              base::BucketsAre(base::Bucket(ProtoParseResult::kSuccess, 1)));
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_HasPendingUpdateInfo_NoIgnore) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  auto* fix = proto.mutable_pending_update_info();
  fix->set_name("Pending Update Name");

  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_HasPendingUpdateInfo_NewManifestAndTrustedIcon) {
  GURL start_url("https://example.com/");
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) = CreateWebAppProtoForTesting("Test App", start_url);
  auto* fix = proto.mutable_pending_update_info();
  fix->set_was_ignored(true);

  sync_pb::WebAppIconInfo* icon1 = fix->add_manifest_icons();
  icon1->set_url(start_url.Resolve(std::string("/icon") + "1000").spec());
  icon1->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  icon1->set_size_in_px(256);

  sync_pb::WebAppIconInfo* icon2 = fix->add_trusted_icons();
  icon2->set_url(start_url.Resolve(std::string("/icon") + "1000").spec());
  icon2->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  icon2->set_size_in_px(256);

  proto::DownloadedIconSizeInfo* trusted_icon_info =
      fix->add_downloaded_trusted_icons();
  trusted_icon_info->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  trusted_icon_info->add_icon_sizes(256);

  // Missing sizes are still considered valid for the downloaded_<X>_icons
  // fields, as long as the purpose is correctly set.
  proto::DownloadedIconSizeInfo* manifest_icon_info =
      fix->add_downloaded_manifest_icons();
  manifest_icon_info->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);

  EXPECT_THAT(ParseWebAppProto(proto, app_id), NotNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_InvalidPendingInfo_MissingTrustedIconSizeInfo) {
  GURL start_url("https://example.com/");
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) = CreateWebAppProtoForTesting("Test App", start_url);
  auto* fix = proto.mutable_pending_update_info();
  fix->set_was_ignored(false);

  sync_pb::WebAppIconInfo* icon1 = fix->add_manifest_icons();
  icon1->set_url(start_url.Resolve(std::string("/icon") + "1000").spec());
  icon1->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  icon1->set_size_in_px(256);

  sync_pb::WebAppIconInfo* icon2 = fix->add_trusted_icons();
  icon2->set_url(start_url.Resolve(std::string("/icon") + "1000").spec());
  icon2->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  icon2->set_size_in_px(256);

  proto::DownloadedIconSizeInfo* manifest_icon_info =
      fix->add_downloaded_manifest_icons();
  manifest_icon_info->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  manifest_icon_info->add_icon_sizes(256);

  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_InvalidPendingInfo_MissingTrustedIconSizeInfoPurpose) {
  GURL start_url("https://example.com/");
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) = CreateWebAppProtoForTesting("Test App", start_url);
  auto* fix = proto.mutable_pending_update_info();
  fix->set_was_ignored(true);

  sync_pb::WebAppIconInfo* icon1 = fix->add_manifest_icons();
  icon1->set_url(start_url.Resolve(std::string("/icon") + "1000").spec());
  icon1->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  icon1->set_size_in_px(256);

  sync_pb::WebAppIconInfo* icon2 = fix->add_trusted_icons();
  icon2->set_url(start_url.Resolve(std::string("/icon") + "1000").spec());
  icon2->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  icon2->set_size_in_px(256);

  proto::DownloadedIconSizeInfo* trusted_icon_info =
      fix->add_downloaded_trusted_icons();
  trusted_icon_info->add_icon_sizes(256);

  proto::DownloadedIconSizeInfo* manifest_icon_info =
      fix->add_downloaded_manifest_icons();
  manifest_icon_info->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  manifest_icon_info->add_icon_sizes(256);

  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_InvalidPendingInfo_MissingTrustedIconSizeInfoSizes) {
  GURL start_url("https://example.com/");
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) = CreateWebAppProtoForTesting("Test App", start_url);
  auto* fix = proto.mutable_pending_update_info();
  fix->set_was_ignored(false);

  sync_pb::WebAppIconInfo* icon1 = fix->add_manifest_icons();
  icon1->set_url(start_url.Resolve(std::string("/icon") + "1000").spec());
  icon1->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  icon1->set_size_in_px(256);

  sync_pb::WebAppIconInfo* icon2 = fix->add_trusted_icons();
  icon2->set_url(start_url.Resolve(std::string("/icon") + "1000").spec());
  icon2->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  icon2->set_size_in_px(256);

  // Missing sizes are still considered valid for the downloaded_<X>_icons
  // fields, as long as the purpose is correctly set.
  proto::DownloadedIconSizeInfo* trusted_icon_info =
      fix->add_downloaded_trusted_icons();
  trusted_icon_info->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);

  proto::DownloadedIconSizeInfo* manifest_icon_info =
      fix->add_downloaded_manifest_icons();
  manifest_icon_info->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  manifest_icon_info->add_icon_sizes(256);

  EXPECT_THAT(ParseWebAppProto(proto, app_id), NotNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_InvalidPendingInfo_MissingManifestIconSizeInfo) {
  GURL start_url("https://example.com/");
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) = CreateWebAppProtoForTesting("Test App", start_url);
  auto* fix = proto.mutable_pending_update_info();
  fix->set_was_ignored(false);

  sync_pb::WebAppIconInfo* icon1 = fix->add_manifest_icons();
  icon1->set_url(start_url.Resolve(std::string("/icon") + "1000").spec());
  icon1->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  icon1->set_size_in_px(256);

  sync_pb::WebAppIconInfo* icon2 = fix->add_trusted_icons();
  icon2->set_url(start_url.Resolve(std::string("/icon") + "1000").spec());
  icon2->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  icon2->set_size_in_px(256);

  proto::DownloadedIconSizeInfo* trusted_icon_info =
      fix->add_downloaded_trusted_icons();
  trusted_icon_info->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  trusted_icon_info->add_icon_sizes(256);

  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_InvalidPendingInfo_MissingManifestIconSizeInfoPurpose) {
  GURL start_url("https://example.com/");
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) = CreateWebAppProtoForTesting("Test App", start_url);
  auto* fix = proto.mutable_pending_update_info();
  fix->set_was_ignored(true);

  sync_pb::WebAppIconInfo* icon1 = fix->add_manifest_icons();
  icon1->set_url(start_url.Resolve(std::string("/icon") + "1000").spec());
  icon1->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  icon1->set_size_in_px(256);

  sync_pb::WebAppIconInfo* icon2 = fix->add_trusted_icons();
  icon2->set_url(start_url.Resolve(std::string("/icon") + "1000").spec());
  icon2->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  icon2->set_size_in_px(256);

  proto::DownloadedIconSizeInfo* manifest_icon_info =
      fix->add_downloaded_manifest_icons();
  manifest_icon_info->add_icon_sizes(256);

  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_InvalidPendingInfo_MissingManifestIconSizeInfoSizes) {
  GURL start_url("https://example.com/");
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) = CreateWebAppProtoForTesting("Test App", start_url);
  auto* fix = proto.mutable_pending_update_info();
  fix->set_was_ignored(false);

  sync_pb::WebAppIconInfo* icon1 = fix->add_manifest_icons();
  icon1->set_url(start_url.Resolve(std::string("/icon") + "1000").spec());
  icon1->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  icon1->set_size_in_px(256);

  sync_pb::WebAppIconInfo* icon2 = fix->add_trusted_icons();
  icon2->set_url(start_url.Resolve(std::string("/icon") + "1000").spec());
  icon2->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  icon2->set_size_in_px(256);

  proto::DownloadedIconSizeInfo* manifest_icon_info =
      fix->add_downloaded_manifest_icons();
  manifest_icon_info->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);

  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_InvalidPendingUpdateInfo_MissingTrustedIcon) {
  GURL start_url("https://example.com/");
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) = CreateWebAppProtoForTesting("Test App", start_url);
  auto* fix = proto.mutable_pending_update_info();
  fix->set_was_ignored(true);

  sync_pb::WebAppIconInfo* icon1 = fix->add_manifest_icons();
  icon1->set_url(start_url.Resolve(std::string("/icon") + "1000").spec());
  icon1->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  icon1->set_size_in_px(256);

  proto::DownloadedIconSizeInfo* manifest_icon_info =
      fix->add_downloaded_manifest_icons();
  manifest_icon_info->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  manifest_icon_info->add_icon_sizes(256);

  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_InvalidPendingUpdateInfo_MissingManifestIcon) {
  GURL start_url("https://example.com/");
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) = CreateWebAppProtoForTesting("Test App", start_url);
  auto* fix = proto.mutable_pending_update_info();
  fix->set_was_ignored(false);

  sync_pb::WebAppIconInfo* icon1 = fix->add_trusted_icons();
  icon1->set_url(start_url.Resolve(std::string("/icon") + "1000").spec());
  icon1->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  icon1->set_size_in_px(256);

  proto::DownloadedIconSizeInfo* trusted_icon_info =
      fix->add_downloaded_trusted_icons();
  trusted_icon_info->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  trusted_icon_info->add_icon_sizes(256);

  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_InvalidPendingUpdateInfo_MissingManifestIconUrl) {
  GURL start_url("https://example.com/");
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) = CreateWebAppProtoForTesting("Test App", start_url);
  auto* fix = proto.mutable_pending_update_info();
  fix->set_was_ignored(true);

  sync_pb::WebAppIconInfo* icon1 = fix->add_manifest_icons();
  icon1->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  icon1->set_size_in_px(256);

  sync_pb::WebAppIconInfo* icon2 = fix->add_trusted_icons();
  icon2->set_url(start_url.Resolve(std::string("/icon") + "1000").spec());
  icon2->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  icon2->set_size_in_px(256);

  proto::DownloadedIconSizeInfo* trusted_icon_info =
      fix->add_downloaded_trusted_icons();
  trusted_icon_info->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  trusted_icon_info->add_icon_sizes(256);

  proto::DownloadedIconSizeInfo* manifest_icon_info =
      fix->add_downloaded_manifest_icons();
  manifest_icon_info->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  manifest_icon_info->add_icon_sizes(256);

  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_InvalidPendingUpdateInfo_MissingManifestIconPurpose) {
  GURL start_url("https://example.com/");
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) = CreateWebAppProtoForTesting("Test App", start_url);
  auto* fix = proto.mutable_pending_update_info();
  fix->set_was_ignored(false);

  sync_pb::WebAppIconInfo* icon1 = fix->add_manifest_icons();
  icon1->set_url(start_url.Resolve(std::string("/icon") + "1000").spec());
  icon1->set_size_in_px(256);

  sync_pb::WebAppIconInfo* icon2 = fix->add_trusted_icons();
  icon2->set_url(start_url.Resolve(std::string("/icon") + "1000").spec());
  icon2->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  icon2->set_size_in_px(256);

  proto::DownloadedIconSizeInfo* trusted_icon_info =
      fix->add_downloaded_trusted_icons();
  trusted_icon_info->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  trusted_icon_info->add_icon_sizes(256);

  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_ValidPendingUpdateInfo_MissingManifestIconSizeInPx) {
  GURL start_url("https://example.com/");
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) = CreateWebAppProtoForTesting("Test App", start_url);
  auto* fix = proto.mutable_pending_update_info();
  fix->set_was_ignored(true);

  sync_pb::WebAppIconInfo* icon1 = fix->add_manifest_icons();
  icon1->set_url(start_url.Resolve(std::string("/icon") + "1000").spec());
  icon1->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);

  sync_pb::WebAppIconInfo* icon2 = fix->add_trusted_icons();
  icon2->set_url(start_url.Resolve(std::string("/icon") + "1000").spec());
  icon2->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  icon2->set_size_in_px(256);

  proto::DownloadedIconSizeInfo* manifest_icon_info =
      fix->add_downloaded_manifest_icons();
  manifest_icon_info->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  manifest_icon_info->add_icon_sizes(256);

  proto::DownloadedIconSizeInfo* trusted_icon_info =
      fix->add_downloaded_trusted_icons();
  trusted_icon_info->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  trusted_icon_info->add_icon_sizes(256);

  EXPECT_THAT(ParseWebAppProto(proto, app_id), NotNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_InvalidPendingUpdateInfo_MissingTrustedIconUrl) {
  GURL start_url("https://example.com/");
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) = CreateWebAppProtoForTesting("Test App", start_url);
  auto* fix = proto.mutable_pending_update_info();
  fix->set_was_ignored(false);

  sync_pb::WebAppIconInfo* icon1 = fix->add_trusted_icons();
  icon1->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  icon1->set_size_in_px(256);

  sync_pb::WebAppIconInfo* icon2 = fix->add_manifest_icons();
  icon2->set_url(start_url.Resolve(std::string("/icon") + "1000").spec());
  icon2->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  icon2->set_size_in_px(256);

  proto::DownloadedIconSizeInfo* trusted_icon_info =
      fix->add_downloaded_trusted_icons();
  trusted_icon_info->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  trusted_icon_info->add_icon_sizes(256);

  proto::DownloadedIconSizeInfo* manifest_icon_info =
      fix->add_downloaded_manifest_icons();
  manifest_icon_info->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  manifest_icon_info->add_icon_sizes(256);

  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_InvalidPendingUpdateInfo_MissingTrustedIconPurpose) {
  GURL start_url("https://example.com/");
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) = CreateWebAppProtoForTesting("Test App", start_url);
  auto* fix = proto.mutable_pending_update_info();
  fix->set_was_ignored(true);

  sync_pb::WebAppIconInfo* icon1 = fix->add_trusted_icons();
  icon1->set_url(start_url.Resolve(std::string("/icon") + "1000").spec());
  icon1->set_size_in_px(256);

  sync_pb::WebAppIconInfo* icon2 = fix->add_manifest_icons();
  icon2->set_url(start_url.Resolve(std::string("/icon") + "1000").spec());
  icon2->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  icon2->set_size_in_px(256);

  proto::DownloadedIconSizeInfo* manifest_icon_info =
      fix->add_downloaded_manifest_icons();
  manifest_icon_info->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  manifest_icon_info->add_icon_sizes(256);

  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_ValidPendingUpdateInfo_MissingTrustedIconSizeInPx) {
  GURL start_url("https://example.com/");
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) = CreateWebAppProtoForTesting("Test App", start_url);
  auto* fix = proto.mutable_pending_update_info();
  fix->set_was_ignored(true);

  sync_pb::WebAppIconInfo* icon1 = fix->add_trusted_icons();
  icon1->set_url(start_url.Resolve(std::string("/icon") + "1000").spec());
  icon1->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);

  sync_pb::WebAppIconInfo* icon2 = fix->add_manifest_icons();
  icon2->set_url(start_url.Resolve(std::string("/icon") + "1000").spec());
  icon2->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  icon2->set_size_in_px(256);

  proto::DownloadedIconSizeInfo* manifest_icon_info =
      fix->add_downloaded_manifest_icons();
  manifest_icon_info->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  manifest_icon_info->add_icon_sizes(256);

  proto::DownloadedIconSizeInfo* trusted_icon_info =
      fix->add_downloaded_trusted_icons();
  trusted_icon_info->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  trusted_icon_info->add_icon_sizes(256);

  EXPECT_THAT(ParseWebAppProto(proto, app_id), NotNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_HasTrustedIcons_Valid) {
  GURL start_url("https://example.com/");
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) = CreateWebAppProtoForTesting("Test App", start_url);

  sync_pb::WebAppIconInfo* icon1 = proto.add_trusted_icons();
  icon1->set_url(start_url.Resolve(std::string("/icon") + "1").spec());
  icon1->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  icon1->set_size_in_px(32);

  EXPECT_THAT(ParseWebAppProto(proto, app_id), NotNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_HasTrustedIcons_InvalidMissingUrl) {
  GURL start_url("https://example.com/");
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) = CreateWebAppProtoForTesting("Test App", start_url);

  sync_pb::WebAppIconInfo* icon1 = proto.add_trusted_icons();
  icon1->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);
  icon1->set_size_in_px(32);

  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_HasTrustedIcons_MissingPurposeANY) {
  GURL start_url("https://example.com/");
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) = CreateWebAppProtoForTesting("Test App", start_url);

  sync_pb::WebAppIconInfo* icon1 = proto.add_trusted_icons();
  icon1->set_url(start_url.Resolve(std::string("/icon") + "1").spec());
  icon1->set_size_in_px(32);
  auto web_app = ParseWebAppProto(proto, app_id);

  ASSERT_THAT(web_app, NotNull());
  ASSERT_EQ(1u, web_app->trusted_icons().size());
  EXPECT_EQ(apps::IconInfo::Purpose::kAny, web_app->trusted_icons()[0].purpose);
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_HasTrustedIcons_MissingSizeValid) {
  GURL start_url("https://example.com/");
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) = CreateWebAppProtoForTesting("Test App", start_url);

  sync_pb::WebAppIconInfo* icon1 = proto.add_trusted_icons();
  icon1->set_url(start_url.Resolve(std::string("/icon") + "1").spec());
  icon1->set_purpose(
      sync_pb::WebAppIconInfo_Purpose::WebAppIconInfo_Purpose_ANY);

  EXPECT_THAT(ParseWebAppProto(proto, app_id), NotNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_InstalledByFieldValid) {
  GURL start_url("https://example.com/");
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) = CreateWebAppProtoForTesting("Test App", start_url);

  proto::InstalledBy* installed_by = proto.add_installed_by();
  installed_by->set_install_api_call_time(
      syncer::TimeToProtoTime(base::Time::Now()));
  installed_by->set_requesting_url("https://example2.com/");

  EXPECT_THAT(ParseWebAppProto(proto, app_id), NotNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_InstalledByFieldInvalid) {
  GURL start_url("https://example.com/");
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) = CreateWebAppProtoForTesting("Test App", start_url);

  // Test case 1: Missing timestamp
  proto::InstalledBy* installed_by1 = proto.add_installed_by();
  installed_by1->set_requesting_url("https://example.com/page1");
  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());

  // Test case 2: Missing URL
  proto.clear_installed_by();
  proto::InstalledBy* installed_by2 = proto.add_installed_by();
  installed_by2->set_install_api_call_time(
      syncer::TimeToProtoTime(base::Time::Now()));
  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());

  // Test case 3: Invalid URL
  proto.clear_installed_by();
  proto::InstalledBy* installed_by3 = proto.add_installed_by();
  installed_by3->set_install_api_call_time(
      syncer::TimeToProtoTime(base::Time::Now()));
  installed_by3->set_requesting_url("not a valid url");
  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest, ParseWebAppProto_StartUrlNotInScope) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/app/"));
  proto.set_scope("https://example.com/another_app/");
  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_MigrationSource_Valid) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));

  auto* source = proto.add_unvalidated_migration_sources();
  source->set_manifest_id("https://example.com/app");
  source->set_behavior(proto::WEB_APP_MIGRATION_BEHAVIOR_SUGGEST);

  auto* validated_source = proto.add_validated_migration_sources();
  validated_source->set_manifest_id("https://example.com/app");
  validated_source->set_behavior(proto::WEB_APP_MIGRATION_BEHAVIOR_SUGGEST);
  validated_source->set_install_url("https://example.com/install");

  EXPECT_THAT(ParseWebAppProto(proto, app_id), NotNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_MigrationSource_MissingManifestId) {
  {
    proto::WebApp proto;
    webapps::AppId app_id;
    std::tie(proto, app_id) =
        CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
    auto* source = proto.add_unvalidated_migration_sources();
    // source->set_manifest_id("https://example.com/app");
    source->set_behavior(proto::WEB_APP_MIGRATION_BEHAVIOR_SUGGEST);

    EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
  }
  {
    proto::WebApp proto;
    webapps::AppId app_id;
    std::tie(proto, app_id) =
        CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
    auto* source = proto.add_validated_migration_sources();
    // source->set_manifest_id("https://example.com/app");
    source->set_behavior(proto::WEB_APP_MIGRATION_BEHAVIOR_SUGGEST);

    EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
  }
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_MigrationSource_MissingBehavior) {
  {
    proto::WebApp proto;
    webapps::AppId app_id;
    std::tie(proto, app_id) =
        CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
    auto* source = proto.add_unvalidated_migration_sources();
    source->set_manifest_id("https://example.com/app");
    // source->set_behavior(proto::WEB_APP_MIGRATION_BEHAVIOR_SUGGEST);

    EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
  }
  {
    proto::WebApp proto;
    webapps::AppId app_id;
    std::tie(proto, app_id) =
        CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
    auto* source = proto.add_validated_migration_sources();
    source->set_manifest_id("https://example.com/app");
    // source->set_behavior(proto::WEB_APP_MIGRATION_BEHAVIOR_SUGGEST);

    EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
  }
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_MigrationSource_InvalidManifestId) {
  {
    proto::WebApp proto;
    webapps::AppId app_id;
    std::tie(proto, app_id) =
        CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
    auto* source = proto.add_unvalidated_migration_sources();
    source->set_manifest_id("invalid-url");
    source->set_behavior(proto::WEB_APP_MIGRATION_BEHAVIOR_SUGGEST);

    EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
  }
  {
    proto::WebApp proto;
    webapps::AppId app_id;
    std::tie(proto, app_id) =
        CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
    auto* source = proto.add_validated_migration_sources();
    source->set_manifest_id("invalid-url");
    source->set_behavior(proto::WEB_APP_MIGRATION_BEHAVIOR_SUGGEST);

    EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
  }
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_MigrationSource_OpaqueManifestIdOrigin) {
  {
    proto::WebApp proto;
    webapps::AppId app_id;
    std::tie(proto, app_id) =
        CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
    auto* source = proto.add_unvalidated_migration_sources();
    source->set_manifest_id("data:text/html,Hello");
    source->set_behavior(proto::WEB_APP_MIGRATION_BEHAVIOR_SUGGEST);

    EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
  }
  {
    proto::WebApp proto;
    webapps::AppId app_id;
    std::tie(proto, app_id) =
        CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
    auto* source = proto.add_validated_migration_sources();
    source->set_manifest_id("data:text/html,Hello");
    source->set_behavior(proto::WEB_APP_MIGRATION_BEHAVIOR_SUGGEST);

    EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
  }
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_MigrationSource_InvalidInstallUrl) {
  {
    proto::WebApp proto;
    webapps::AppId app_id;
    std::tie(proto, app_id) =
        CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
    auto* source = proto.add_unvalidated_migration_sources();
    source->set_manifest_id("https://example.com/app");
    source->set_behavior(proto::WEB_APP_MIGRATION_BEHAVIOR_SUGGEST);
    source->set_install_url("invalid-url");

    EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
  }
  {
    proto::WebApp proto;
    webapps::AppId app_id;
    std::tie(proto, app_id) =
        CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
    auto* source = proto.add_validated_migration_sources();
    source->set_manifest_id("https://example.com/app");
    source->set_behavior(proto::WEB_APP_MIGRATION_BEHAVIOR_SUGGEST);
    source->set_install_url("invalid-url");

    EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
  }
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_MigrationSource_InstallUrlOriginMismatch) {
  {
    proto::WebApp proto;
    webapps::AppId app_id;
    std::tie(proto, app_id) =
        CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
    auto* source = proto.add_unvalidated_migration_sources();
    source->set_manifest_id("https://example.com/app");
    source->set_behavior(proto::WEB_APP_MIGRATION_BEHAVIOR_SUGGEST);
    source->set_install_url("https://other.com/install");

    EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
  }
  {
    proto::WebApp proto;
    webapps::AppId app_id;
    std::tie(proto, app_id) =
        CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
    auto* source = proto.add_validated_migration_sources();
    source->set_manifest_id("https://example.com/app");
    source->set_behavior(proto::WEB_APP_MIGRATION_BEHAVIOR_SUGGEST);
    source->set_install_url("https://other.com/install");

    EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
  }
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_PendingMigrationInfo_Valid) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  auto* info = proto.mutable_pending_migration_info();
  info->set_manifest_id("https://example.com/app");
  info->set_behavior(proto::WEB_APP_MIGRATION_BEHAVIOR_SUGGEST);

  EXPECT_THAT(ParseWebAppProto(proto, app_id), NotNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_PendingMigrationInfo_MissingManifestId) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  auto* info = proto.mutable_pending_migration_info();
  // info->set_manifest_id("https://example.com/app");
  info->set_behavior(proto::WEB_APP_MIGRATION_BEHAVIOR_SUGGEST);

  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_PendingMigrationInfo_MissingBehavior) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  auto* info = proto.mutable_pending_migration_info();
  info->set_manifest_id("https://example.com/app");
  // info->set_behavior(proto::WEB_APP_MIGRATION_BEHAVIOR_SUGGEST);

  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_PendingMigrationInfo_InvalidManifestId) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  auto* info = proto.mutable_pending_migration_info();
  info->set_manifest_id("invalid-url");
  info->set_behavior(proto::WEB_APP_MIGRATION_BEHAVIOR_SUGGEST);

  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_PendingMigrationInfo_OpaqueManifestIdOrigin) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  auto* info = proto.mutable_pending_migration_info();
  info->set_manifest_id("data:text/html,Hello");
  info->set_behavior(proto::WEB_APP_MIGRATION_BEHAVIOR_SUGGEST);

  EXPECT_THAT(ParseWebAppProto(proto, app_id), IsNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_DeprecatedDisplayModeOverridePresent) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));

  // Set the deprecated `display_mode_override` field. The new field is empty.
  proto.add_display_mode_override_deprecated(
      proto::WebApp::DISPLAY_MODE_MINIMAL_UI);
  proto.add_display_mode_override_deprecated(
      proto::WebApp::DISPLAY_MODE_STANDALONE);
  ASSERT_EQ(0, proto.display_overrides_size());

  // Parse should fail as migration should have cleared the deprecated field.
  std::unique_ptr<WebApp> web_app = ParseWebAppProto(proto, app_id);
  ASSERT_THAT(web_app, IsNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_DisplayOverridesAndDeprecatedFieldPresent) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));

  auto* override_item = proto.add_display_overrides();
  override_item->set_display_mode(proto::WebApp::DISPLAY_MODE_UNFRAMED);

  proto.add_display_mode_override_deprecated(
      proto::WebApp::DISPLAY_MODE_MINIMAL_UI);

  // Parse should fail as migration should have cleared the deprecated field.
  std::unique_ptr<WebApp> web_app = ParseWebAppProto(proto, app_id);
  EXPECT_THAT(web_app, IsNull());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_InvalidUrlPatternsInDisplayOverride) {
  base::HistogramTester tester;
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));

  auto* override_item = proto.add_display_overrides();
  override_item->set_display_mode(proto::WebApp::DISPLAY_MODE_UNFRAMED);
  auto* pattern = override_item->add_url_patterns();
  auto* part = pattern->add_pathname();
  // `PART_TYPE_UNSPECIFIED` causes `ToUrlPattern` to fail.
  part->set_part_type(proto::UrlPatternPart::PART_TYPE_UNSPECIFIED);
  part->set_value("*");
  part->set_modifier(proto::UrlPatternPart::MODIFIER_NONE);

  std::unique_ptr<WebApp> web_app = ParseWebAppProto(proto, app_id);
  ASSERT_THAT(web_app, NotNull());
  EXPECT_EQ(0u, web_app->display_mode_override().size());

  EXPECT_THAT(
      tester.GetAllSamples("WebAppProto.Parse.Result"),
      base::BucketsAre(
          base::Bucket(ProtoParseResult::kInvalidDisplayOverrideUrlPatterns, 1),
          base::Bucket(ProtoParseResult::kSuccess, 1)));
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_DisplayOverridesWithUrlPatterns) {
  proto::WebApp proto;
  webapps::AppId app_id;
  std::tie(proto, app_id) =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));

  auto* override_item = proto.add_display_overrides();
  override_item->set_display_mode(proto::WebApp::DISPLAY_MODE_UNFRAMED);
  auto* pattern_proto = override_item->add_url_patterns();
  auto* part = pattern_proto->add_pathname();
  part->set_part_type(proto::UrlPatternPart::PART_TYPE_FULL_WILDCARD);
  part->set_value("*");
  part->set_modifier(proto::UrlPatternPart::MODIFIER_NONE);

  std::unique_ptr<WebApp> web_app = ParseWebAppProto(proto, app_id);
  ASSERT_THAT(web_app, NotNull());

  const std::vector<DisplayOverride>& overrides =
      web_app->display_mode_override();
  ASSERT_EQ(1u, overrides.size());
  EXPECT_EQ(DisplayMode::kUnframed, overrides[0].display_mode());

  liburlpattern::Part expected_part;
  expected_part.type = liburlpattern::PartType::kFullWildcard;
  expected_part.value = "*";
  expected_part.modifier = liburlpattern::Modifier::kNone;
  blink::SafeUrlPattern expected_pattern;
  expected_pattern.pathname = {expected_part};
  ASSERT_THAT(overrides[0].url_patterns(), ElementsAre(expected_pattern));
  EXPECT_EQ(overrides[0].url_patterns()[0].pathname[0].type,
            liburlpattern::PartType::kFullWildcard);

  std::unique_ptr<proto::WebApp> round_trip_proto = WebAppToProto(*web_app);
  ASSERT_THAT(round_trip_proto, NotNull());
  ASSERT_EQ(1, round_trip_proto->display_overrides_size());
  EXPECT_EQ(proto::WebApp::DISPLAY_MODE_UNFRAMED,
            round_trip_proto->display_overrides(0).display_mode());
  ASSERT_EQ(1, round_trip_proto->display_overrides(0).url_patterns_size());
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_MalformedUrlPatternPartsInDisplayOverride) {
  base::HistogramTester tester;
  auto [proto, app_id] =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));

  // Missing required field (`modifier`) causes `ToUrlPattern` to fail rather
  // than dropping the part.
  {
    auto* override_item = proto.add_display_overrides();
    override_item->set_display_mode(proto::WebApp::DISPLAY_MODE_UNFRAMED);
    auto* part = override_item->add_url_patterns()->add_pathname();
    part->set_part_type(proto::UrlPatternPart::PART_TYPE_FIXED);
    part->set_value("/main.html");
  }

  // Invalid part in a non-`pathname` component (`search`) also fails.
  {
    auto* override_item = proto.add_display_overrides();
    override_item->set_display_mode(proto::WebApp::DISPLAY_MODE_UNFRAMED);
    auto* part = override_item->add_url_patterns()->add_search();
    part->set_part_type(proto::UrlPatternPart::PART_TYPE_FIXED);
    part->set_value("unframed=true");
    part->set_modifier(proto::UrlPatternPart::MODIFIER_UNSPECIFIED);
  }

  std::unique_ptr<WebApp> web_app = ParseWebAppProto(proto, app_id);
  ASSERT_THAT(web_app, NotNull());
  EXPECT_EQ(0u, web_app->display_mode_override().size());

  EXPECT_THAT(
      tester.GetAllSamples("WebAppProto.Parse.Result"),
      base::BucketsAre(
          base::Bucket(ProtoParseResult::kInvalidDisplayOverrideUrlPatterns, 2),
          base::Bucket(ProtoParseResult::kSuccess, 1)));
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_DisplayOverridesWithAllUrlPatternFields) {
  auto fixed_part = [](std::string_view value) {
    return liburlpattern::Part(liburlpattern::PartType::kFixed,
                               std::string(value),
                               liburlpattern::Modifier::kNone);
  };

  blink::SafeUrlPattern expected_pattern;
  expected_pattern.protocol = {fixed_part("isolated-app")};
  expected_pattern.username = {fixed_part("user")};
  expected_pattern.password = {fixed_part("pass")};
  expected_pattern.hostname = {fixed_part("example.com")};
  expected_pattern.port = {fixed_part("8080")};
  expected_pattern.pathname = {fixed_part("/main.html")};
  expected_pattern.search = {fixed_part("unframed=true")};
  expected_pattern.hash = {fixed_part("section")};
  expected_pattern.options.ignore_case = true;

  DisplayOverride expected_override =
      DisplayOverride::CreateUnframed({expected_pattern});

  auto [proto, app_id] =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));
  *proto.add_display_overrides() = expected_override.ToProto();

  std::unique_ptr<WebApp> web_app = ParseWebAppProto(proto, app_id);
  ASSERT_THAT(web_app, NotNull());
  EXPECT_THAT(web_app->display_mode_override(), ElementsAre(expected_override));

  std::unique_ptr<proto::WebApp> round_trip_proto = WebAppToProto(*web_app);
  ASSERT_THAT(round_trip_proto, NotNull());
  ASSERT_EQ(1, round_trip_proto->display_overrides_size());
  EXPECT_EQ(proto.display_overrides(0).SerializeAsString(),
            round_trip_proto->display_overrides(0).SerializeAsString());
}

TEST_F(WebAppDatabaseSerializationTest, ParseWebAppProto_InvalidDisplayMode) {
  base::HistogramTester tester;
  {
    auto [proto, app_id] =
        CreateWebAppProtoForTesting("Test App 1", GURL("https://example.com/"));
    proto.set_display_mode(proto::WebApp::DISPLAY_MODE_PICTURE_IN_PICTURE);

    std::unique_ptr<WebApp> web_app = ParseWebAppProto(proto, app_id);
    ASSERT_THAT(web_app, NotNull());
    EXPECT_EQ(web_app->display_mode(), DisplayMode::kUndefined);
    std::unique_ptr<proto::WebApp> round_trip = WebAppToProto(*web_app);
    ASSERT_THAT(round_trip, NotNull());
    EXPECT_FALSE(round_trip->has_display_mode());
  }
  {
    auto [proto, app_id] = CreateWebAppProtoForTesting(
        "Test App 2", GURL("https://example2.com/"));
    proto.set_display_mode(proto::WebApp::DISPLAY_MODE_UNSPECIFIED);

    std::unique_ptr<WebApp> web_app = ParseWebAppProto(proto, app_id);
    ASSERT_THAT(web_app, NotNull());
    EXPECT_EQ(web_app->display_mode(), DisplayMode::kUndefined);
    std::unique_ptr<proto::WebApp> round_trip = WebAppToProto(*web_app);
    ASSERT_THAT(round_trip, NotNull());
    EXPECT_FALSE(round_trip->has_display_mode());
  }

  EXPECT_THAT(
      tester.GetAllSamples("WebAppProto.Parse.Result"),
      base::BucketsAre(base::Bucket(ProtoParseResult::kInvalidDisplayMode, 2),
                       base::Bucket(ProtoParseResult::kSuccess, 2)));
}

TEST_F(WebAppDatabaseSerializationTest,
       ParseWebAppProto_InvalidDisplayModesInDisplayOverride) {
  base::HistogramTester tester;
  auto [proto, app_id] =
      CreateWebAppProtoForTesting("Test App", GURL("https://example.com/"));

  // `DISPLAY_MODE_PICTURE_IN_PICTURE` and `DISPLAY_MODE_UNSPECIFIED` are not
  // valid display_override modes and must be rejected without crashing.
  proto.add_display_overrides()->set_display_mode(
      proto::WebApp::DISPLAY_MODE_PICTURE_IN_PICTURE);
  proto.add_display_overrides()->set_display_mode(
      proto::WebApp::DISPLAY_MODE_UNSPECIFIED);
  proto.add_display_overrides()->set_display_mode(
      proto::WebApp::DISPLAY_MODE_MINIMAL_UI);

  std::unique_ptr<WebApp> web_app = ParseWebAppProto(proto, app_id);
  ASSERT_THAT(web_app, NotNull());
  EXPECT_THAT(web_app->display_mode_override(),
              ElementsAre(DisplayOverride::Create(DisplayMode::kMinimalUi)));

  EXPECT_THAT(
      tester.GetAllSamples("WebAppProto.Parse.Result"),
      base::BucketsAre(
          base::Bucket(ProtoParseResult::kInvalidDisplayOverrideDisplayMode, 2),
          base::Bucket(ProtoParseResult::kSuccess, 1)));

  proto::WebApp::DisplayOverrideItem unset_item;
  EXPECT_EQ(DisplayOverride::Parse(unset_item),
            base::unexpected(DisplayOverride::ParseError::kInvalidDisplayMode));

  proto::WebApp::DisplayOverrideItem pip_item;
  pip_item.set_display_mode(proto::WebApp::DISPLAY_MODE_PICTURE_IN_PICTURE);
  EXPECT_EQ(DisplayOverride::Parse(pip_item),
            base::unexpected(DisplayOverride::ParseError::kInvalidDisplayMode));

  proto::WebApp::DisplayOverrideItem unspecified_item;
  unspecified_item.set_display_mode(proto::WebApp::DISPLAY_MODE_UNSPECIFIED);
  EXPECT_EQ(DisplayOverride::Parse(unspecified_item),
            base::unexpected(DisplayOverride::ParseError::kInvalidDisplayMode));

  proto::WebApp::DisplayOverrideItem bad_patterns_item;
  bad_patterns_item.set_display_mode(proto::WebApp::DISPLAY_MODE_STANDALONE);
  auto* part = bad_patterns_item.add_url_patterns()->add_pathname();
  part->set_part_type(proto::UrlPatternPart::PART_TYPE_FIXED);
  part->set_value("/foo");
  part->set_modifier(proto::UrlPatternPart::MODIFIER_NONE);
  EXPECT_EQ(DisplayOverride::Parse(bad_patterns_item),
            base::unexpected(DisplayOverride::ParseError::kInvalidUrlPatterns));
}

}  // namespace
}  // namespace web_app
