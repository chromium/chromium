// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "extensions/renderer/shared_l10n_map.h"

#include "base/containers/flat_map.h"
#include "extensions/common/mojom/renderer_host.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace extensions {
namespace {

class MessageBundleHost : public mojom::RendererHost {
 public:
  explicit MessageBundleHost(bool first_ipc_succeeds)
      : first_ipc_succeeds_(first_ipc_succeeds) {}

  bool GetMessageBundle(
      const ExtensionId&,
      const std::optional<GURL>& resource,
      base::flat_map<std::string, std::string>* messages) override {
    last_resource = resource;
    if (++requests == 1) {
      return first_ipc_succeeds_;
    }
    messages->emplace("message", "localized");
    return true;
  }

  void GetMessageBundle(const ExtensionId&,
                        const std::optional<GURL>&,
                        GetMessageBundleCallback) override {
    ADD_FAILURE() << "Expected a synchronous message-bundle request";
  }
  void AddAPIActionToActivityLog(const std::optional<ExtensionId>&,
                                 const std::string&,
                                 base::ListValue,
                                 const std::string&) override {}
  void AddEventToActivityLog(const std::optional<ExtensionId>&,
                             const std::string&,
                             base::ListValue,
                             const std::string&) override {}
  void AddDOMActionToActivityLog(const ExtensionId&,
                                 const std::string&,
                                 base::ListValue,
                                 const GURL&,
                                 const std::u16string&,
                                 int32_t) override {}

  int requests = 0;
  std::optional<GURL> last_resource;

 private:
  const bool first_ipc_succeeds_;
};

class SharedL10nMapTest : public testing::TestWithParam<bool> {};

TEST_P(SharedL10nMapTest, RetriesDeniedOrFailedRequest) {
  const ExtensionId id(32, 'a');
  const GURL resource("chrome-extension://" + id + "/style.css");
  auto& map = SharedL10nMap::GetInstance();
  map.EraseMessagesMap(id);
  MessageBundleHost host(GetParam());
  std::string text = "__MSG_message__";
  EXPECT_FALSE(map.ReplaceMessages(id, &text, &host, resource));
  EXPECT_EQ("__MSG_message__", text);
  EXPECT_TRUE(map.ReplaceMessages(id, &text, &host, resource));
  EXPECT_EQ("localized", text);
  EXPECT_EQ(resource, host.last_resource);
  EXPECT_EQ(2, host.requests);
  EXPECT_EQ("localized", map.GetMessage(id, "message", &host));
  EXPECT_EQ(2, host.requests);
  map.EraseMessagesMap(id);
}

INSTANTIATE_TEST_SUITE_P(All, SharedL10nMapTest, testing::Bool());

}  // namespace
}  // namespace extensions
