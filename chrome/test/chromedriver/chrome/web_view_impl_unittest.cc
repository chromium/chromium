// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/test/chromedriver/chrome/web_view_impl.h"

#include <initializer_list>
#include <memory>
#include <optional>
#include <queue>
#include <string>
#include <string_view>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/test/chromedriver/chrome/browser_info.h"
#include "chrome/test/chromedriver/chrome/devtools_client_impl.h"
#include "chrome/test/chromedriver/chrome/frame_tracker.h"
#include "chrome/test/chromedriver/chrome/page_load_strategy.h"
#include "chrome/test/chromedriver/chrome/status.h"
#include "chrome/test/chromedriver/chrome/stub_devtools_client.h"
#include "chrome/test/chromedriver/net/stub_sync_websocket.h"
#include "chrome/test/chromedriver/net/sync_websocket.h"
#include "chrome/test/chromedriver/net/timeout.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

const char kElementKey[] = "ELEMENT";
const char kElementKeyW3C[] = "element-6066-11e4-a52e-4f735466cecf";
const char kShadowRootKey[] = "shadow-6066-11e4-a52e-4f735466cecf";
const int kNonExistingBackendNodeId = 1000'000'001;
const GURL kDefaultUrl = GURL("http://url/");

using testing::Eq;
using testing::Optional;
using testing::Pointee;

std::string ElementReference(const char* frame_id,
                             const char* loader_id,
                             int backend_node_id) {
  return base::StringPrintf("f.%s.d.%s.e.%d", frame_id, loader_id,
                            backend_node_id);
}

std::string ElementReference(const char* frame_id,
                             const char* loader_id,
                             const char* backend_node_id) {
  return base::StringPrintf("f.%s.d.%s.e.%s", frame_id, loader_id,
                            backend_node_id);
}

template <int Code>
testing::AssertionResult StatusCodeIs(const Status& status) {
  if (status.code() == Code) {
    return testing::AssertionSuccess();
  } else {
    return testing::AssertionFailure() << status.message();
  }
}

testing::AssertionResult StatusOk(const Status& status) {
  return StatusCodeIs<kOk>(status);
}

base::DictValue CreateElementPlaceholder(
    int index,
    std::string element_key = kElementKeyW3C) {
  base::DictValue placeholder;
  placeholder.Set(element_key, index);
  return placeholder;
}

// Create weak local object reference on a node
base::DictValue CreateWeakNodeReference(int weak_local_object_reference) {
  base::DictValue node;
  node.Set("type", "node");
  node.Set("weakLocalObjectReference", weak_local_object_reference);
  return node;
}

base::DictValue CreateNode(int backend_node_id,
                           const std::string& loader_id,
                           int weak_local_object_reference = -1) {
  base::DictValue node;
  node.Set("type", "node");
  node.SetByDottedPath("value.backendNodeId", backend_node_id);
  node.SetByDottedPath("value.loaderId", loader_id);
  if (weak_local_object_reference >= 0) {
    node.Set("weakLocalObjectReference", weak_local_object_reference);
  }
  return node;
}

std::string WrapToJson(base::Value value, int status = 0) {
  base::DictValue result;
  result.Set("value", std::move(value));
  result.Set("status", 0);
  return base::WriteJson(result).value_or("");
}

base::DictValue GenerateResponse(int backend_node_id,
                                 const std::string& loader_id) {
  base::DictValue dict;
  dict.Set("value", WrapToJson(base::Value(CreateElementPlaceholder(0)), 0));
  base::DictValue node = CreateNode(backend_node_id, loader_id);
  base::ListValue serialized_list;
  serialized_list.Append(std::move(dict));
  serialized_list.Append(std::move(node));
  base::DictValue response;
  response.SetByDottedPath("result.deepSerializedValue.value",
                           std::move(serialized_list));
  return response;
}

base::DictValue GenerateResponseWithScriptArguments(
    base::ListValue args,
    const std::string& element_key,
    const std::string& loader_id) {
  base::ListValue arr;
  base::ListValue nodes;
  for (base::Value& arg : args) {
    if (!arg.is_dict()) {
      arr.Append(std::move(arg));
      continue;
    }
    std::string* maybe_object_id = arg.GetDict().FindString("objectId");
    int object_id = 0xdeadbeef;
    if (!maybe_object_id || !base::StringToInt(*maybe_object_id, &object_id)) {
      arr.Append(std::move(arg));
      continue;
    }

    arr.Append(CreateElementPlaceholder(nodes.size(), element_key));
    nodes.Append(CreateNode(object_id, loader_id));
  }

  base::DictValue dict;
  dict.Set("value", WrapToJson(base::Value(std::move(arr)), 0));
  base::ListValue serialized_list;
  serialized_list.Append(std::move(dict));

  for (base::Value& node : nodes) {
    serialized_list.Append(std::move(node));
  }

  base::DictValue response;
  response.SetByDottedPath("result.deepSerializedValue.value",
                           std::move(serialized_list));
  return response;
}

class FakeDevToolsClient : public StubDevToolsClient {
 public:
  explicit FakeDevToolsClient(std::string id)
      : StubDevToolsClient(id), status_(kOk) {}
  FakeDevToolsClient() : status_(kOk) {}
  ~FakeDevToolsClient() override = default;

  void SetStatus(const Status& status) { status_ = status; }
  void SetResult(const base::DictValue& result) { result_ = result.Clone(); }

  void SetElementKey(std::string element_key) {
    element_key_ = std::move(element_key);
  }

  void SetLoaderId(std::string loader_id) { loader_id_ = std::move(loader_id); }

  // Overridden from DevToolsClient:
  Status SendCommandAndGetResult(const std::string& method,
                                 const base::DictValue& params,
                                 base::DictValue* result) override {
    if (status_.IsError())
      return status_;

    if (method == "Page.getFrameTree") {
      // Unused padding frame
      base::DictValue unused_child;
      unused_child.SetByDottedPath("frame.id", "unused");
      unused_child.SetByDottedPath("frame.loaderId", "unused_loader");
      // Used by the dedicated tests
      base::DictValue good_child;
      good_child.SetByDottedPath("frame.id", "good");
      good_child.SetByDottedPath("frame.loaderId", "good_loader");
      // Default constructed WebViewImpl will point here
      // Needed for the tests that are neutral to getFrameTree
      base::DictValue default_child;
      default_child.SetByDottedPath("frame.id", GetOwner()->GetId());
      default_child.SetByDottedPath("frame.loaderId", "default_loader");
      // root
      base::ListValue children;
      children.Append(std::move(good_child));
      children.Append(std::move(default_child));
      for (base::Value& frame : extra_child_frames_) {
        children.Append(frame.Clone());
      }
      result->SetByDottedPath("frameTree.frame.id", "root");
      result->SetByDottedPath("frameTree.frame.loaderId", "root_loader");
      result->SetByDottedPath("frameTree.childFrames", std::move(children));
    } else if (method == "DOM.resolveNode") {
      std::optional<int> maybe_backend_node_id =
          params.FindInt("backendNodeId");
      if (!maybe_backend_node_id.has_value()) {
        return Status{
            kUnknownError,
            "backend node id is missing in DOM.resolveNode parameters"};
      }
      if (maybe_backend_node_id.value() == kNonExistingBackendNodeId) {
        return Status{kNoSuchElement, "element with such id not found"};
      }
      result->SetByDottedPath("object.objectId",
                              base::NumberToString(*maybe_backend_node_id));
    } else if (method == "Runtime.callFunctionOn" && result_.empty()) {
      const base::ListValue* args = params.FindList("arguments");
      if (args == nullptr) {
        return Status{kInvalidArgument,
                      "arguments are not provided to Runtime.callFunctionOn"};
      }
      *result = GenerateResponseWithScriptArguments(args->Clone(), element_key_,
                                                    loader_id_);
    } else {
      *result = result_.Clone();
    }

    return Status(kOk);
  }

  void AddExtraChildFrame(base::DictValue frame) {
    extra_child_frames_.Append(std::move(frame));
  }

  void ClearExtraChildFrames() { extra_child_frames_.clear(); }

 private:
  Status status_;
  base::DictValue result_;
  base::ListValue extra_child_frames_;
  std::string element_key_ = kElementKeyW3C;
  std::string loader_id_ = "root_loader";
};

class RecordingFileInputClient : public FakeDevToolsClient {
 public:
  explicit RecordingFileInputClient(std::string id)
      : FakeDevToolsClient(std::move(id)) {}

  Status SendCommand(const std::string& method,
                     const base::DictValue& params) override {
    last_method_ = method;
    last_params_ = params.Clone();
    ++command_count_;
    return send_command_status_;
  }

  // Simulates the files already held by the file input element, as reported
  // by the renderer through DOM.getFileInfo.
  void SetExistingFilePaths(std::vector<std::string> paths) {
    existing_file_paths_ = std::move(paths);
  }
  void SetRootLoaderId(std::string loader_id) {
    root_loader_id_ = std::move(loader_id);
  }
  void SetSendCommandStatus(Status status) { send_command_status_ = status; }

  Status SendCommandAndGetResult(const std::string& method,
                                 const base::DictValue& params,
                                 base::DictValue* result) override {
    if (method == "Runtime.callFunctionOn") {
      const std::optional<std::string_view> function =
          params.FindStr("functionDeclaration");
      if (function &&
          function->find("this.files.length") != std::string_view::npos) {
        result->SetByDottedPath("result.value",
                                static_cast<int>(existing_file_paths_.size()));
        return Status(kOk);
      }
      if (function && function->find("this.files[") != std::string_view::npos) {
        const size_t begin = function->find('[') + 1;
        const size_t end = function->find(']', begin);
        result->SetByDottedPath(
            "result.objectId",
            base::StrCat({"file-", function->substr(begin, end - begin)}));
        return Status(kOk);
      }
    } else if (method == "DOM.getFileInfo") {
      ++get_file_info_count_;
      const std::optional<std::string_view> object_id =
          params.FindStr("objectId");
      size_t index = 0;
      if (!object_id || !object_id->starts_with("file-") ||
          !base::StringToSizeT(object_id->substr(5), &index) ||
          index >= existing_file_paths_.size()) {
        return Status(kUnknownError, "unexpected objectId");
      }
      result->Set("path", existing_file_paths_[index]);
      return Status(kOk);
    }
    Status status =
        FakeDevToolsClient::SendCommandAndGetResult(method, params, result);
    if (status.IsOk() && method == "Page.getFrameTree" &&
        !root_loader_id_.empty()) {
      result->SetByDottedPath("frameTree.frame.loaderId", root_loader_id_);
    }
    return status;
  }

  int command_count() const { return command_count_; }
  int get_file_info_count() const { return get_file_info_count_; }
  const std::string& last_method() const { return last_method_; }
  const base::DictValue& last_params() const { return last_params_; }

  std::vector<std::string> last_files() const {
    std::vector<std::string> files;
    if (const base::ListValue* list = last_params_.FindList("files")) {
      for (const base::Value& file : *list) {
        files.push_back(file.GetString());
      }
    }
    return files;
  }

 private:
  int command_count_ = 0;
  int get_file_info_count_ = 0;
  std::string last_method_;
  base::DictValue last_params_;
  std::vector<std::string> existing_file_paths_;
  std::string root_loader_id_;
  Status send_command_status_{kOk};
};

class SetFileInputFilesTest : public testing::Test {
 protected:
  void Initialize(std::optional<std::string_view> file_path_style,
                  bool is_android = false) {
    base::DictValue version;
    version.Set("Browser", "Chrome/155.0.8000.0");
    version.Set("WebKit-Version", "537.36 (@123456)");
    version.Set("User-Agent", "test user agent");
    if (file_path_style) {
      version.Set("File-Path-Style", *file_path_style);
    }
    if (is_android) {
      version.Set("Android-Package", "org.chromium.chrome");
    }

    std::optional<std::string> version_json = base::WriteJson(version);
    ASSERT_TRUE(version_json);
    ASSERT_TRUE(browser_info_.ParseBrowserInfo(*version_json).IsOk());

    auto client = std::make_unique<RecordingFileInputClient>("root");
    client_ = client.get();
    view_ = std::make_unique<WebViewImpl>(
        client_->GetId(), true, nullptr, nullptr, &browser_info_,
        std::move(client), std::nullopt, PageLoadStrategy::kEager, true);
  }

  Status SetFiles(std::initializer_list<std::string_view> files,
                  bool append = false,
                  const char* loader_id = "root_loader") {
    std::vector<base::FilePath> paths;
    paths.reserve(files.size());
    for (std::string_view file : files) {
      paths.push_back(base::FilePath::FromUTF8Unsafe(file));
    }

    base::DictValue element;
    element.Set(kElementKeyW3C, ElementReference("root", loader_id, 13));
    return view_->SetFileInputFiles("", base::Value(std::move(element)), paths,
                                    append);
  }

  BrowserInfo browser_info_;
  std::unique_ptr<WebViewImpl> view_;
  raw_ptr<RecordingFileInputClient> client_ = nullptr;
};

void AssertEvalFails(const base::DictValue& command_result) {
  base::DictValue result;
  FakeDevToolsClient client;
  client.SetResult(command_result);
  Status status = internal::EvaluateScript(
      &client, "context", std::string(), base::TimeDelta::Max(), false, result);
  ASSERT_EQ(kUnknownError, status.code());
  ASSERT_TRUE(result.empty());
}

}  // namespace

TEST(EvaluateScript, CommandError) {
  base::DictValue result;
  FakeDevToolsClient client;
  client.SetStatus(Status(kUnknownError));
  Status status = internal::EvaluateScript(
      &client, "context", std::string(), base::TimeDelta::Max(), false, result);
  ASSERT_EQ(kUnknownError, status.code());
  ASSERT_TRUE(result.empty());
}

TEST(EvaluateScript, MissingResult) {
  base::DictValue dict;
  ASSERT_NO_FATAL_FAILURE(AssertEvalFails(dict));
}

TEST(EvaluateScript, Throws) {
  base::DictValue dict;
  dict.SetByDottedPath("exceptionDetails.exception.className", "SyntaxError");
  dict.SetByDottedPath("result.type", "object");
  ASSERT_NO_FATAL_FAILURE(AssertEvalFails(dict));
}

TEST(EvaluateScript, Ok) {
  base::DictValue result;
  base::DictValue dict;
  dict.SetByDottedPath("result.key", 100);
  FakeDevToolsClient client;
  client.SetResult(dict);
  ASSERT_TRUE(internal::EvaluateScript(&client, "context", std::string(),
                                       base::TimeDelta::Max(), false, result)
                  .IsOk());
  ASSERT_TRUE(result.contains("key"));
}

TEST(EvaluateScriptAndGetValue, MissingType) {
  std::unique_ptr<base::Value> result;
  FakeDevToolsClient client;
  base::DictValue dict;
  dict.SetByDottedPath("result.value", 1);
  client.SetResult(dict);
  ASSERT_TRUE(internal::EvaluateScriptAndGetValue(
                  &client, "context", std::string(), base::TimeDelta::Max(),
                  false, &result)
                  .IsError());
}

TEST(EvaluateScriptAndGetValue, Undefined) {
  std::unique_ptr<base::Value> result;
  FakeDevToolsClient client;
  base::DictValue dict;
  dict.SetByDottedPath("result.type", "undefined");
  client.SetResult(dict);
  Status status = internal::EvaluateScriptAndGetValue(
      &client, "context", std::string(), base::TimeDelta::Max(), false,
      &result);
  ASSERT_EQ(kOk, status.code());
  ASSERT_TRUE(result && result->is_none());
}

TEST(EvaluateScriptAndGetValue, Ok) {
  std::unique_ptr<base::Value> result;
  FakeDevToolsClient client;
  base::DictValue dict;
  dict.SetByDottedPath("result.type", "integer");
  dict.SetByDottedPath("result.value", 1);
  client.SetResult(dict);
  Status status = internal::EvaluateScriptAndGetValue(
      &client, "context", std::string(), base::TimeDelta::Max(), false,
      &result);
  ASSERT_EQ(kOk, status.code());
  ASSERT_TRUE(result && result->is_int());
  ASSERT_EQ(1, result->GetInt());
}

TEST(ParseCallFunctionResult, NotDict) {
  std::unique_ptr<base::Value> result;
  base::Value value(1);
  ASSERT_NE(kOk, internal::ParseCallFunctionResult(value, &result).code());
}

TEST(ParseCallFunctionResult, Ok) {
  std::unique_ptr<base::Value> result;
  base::DictValue dict;
  dict.Set("status", 0);
  dict.Set("value", 1);
  Status status =
      internal::ParseCallFunctionResult(base::Value(std::move(dict)), &result);
  ASSERT_EQ(kOk, status.code());
  ASSERT_TRUE(result && result->is_int());
  ASSERT_EQ(1, result->GetInt());
}

TEST(ParseCallFunctionResult, ScriptError) {
  std::unique_ptr<base::Value> result;
  base::DictValue dict;
  dict.Set("status", 1);
  dict.Set("value", 1);
  Status status =
      internal::ParseCallFunctionResult(base::Value(std::move(dict)), &result);
  ASSERT_EQ(1, status.code());
  ASSERT_FALSE(result);
}

namespace {

class MockSyncWebSocket : public SyncWebSocket {
 public:
  explicit MockSyncWebSocket(SyncWebSocket::StatusCode next_status)
      : connected_(false), id_(-1), next_status_(next_status) {}
  MockSyncWebSocket() : MockSyncWebSocket(SyncWebSocket::StatusCode::kOk) {}
  ~MockSyncWebSocket() override = default;

  void SetNexStatusCode(SyncWebSocket::StatusCode status_code) {
    next_status_ = status_code;
  }

  bool IsConnected() override { return connected_; }

  bool Connect(const GURL& url) override {
    EXPECT_STREQ("http://url/", url.possibly_invalid_spec().c_str());
    connected_ = true;
    return true;
  }

  bool Send(const std::string& message) override {
    std::optional<base::Value> value =
        base::JSONReader::Read(message, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
    if (!value) {
      return false;
    }

    std::optional<int> id = value->GetDict().FindInt("id");
    if (!id) {
      return false;
    }

    std::string response_str;
    base::DictValue response;
    response.Set("id", *id);
    base::DictValue result;
    result.Set("param", 1);
    response.Set("result", std::move(result));
    base::JSONWriter::Write(response, &response_str);
    messages_.push(response_str);
    return true;
  }

  SyncWebSocket::StatusCode ReceiveNextMessage(
      std::string* message,
      const Timeout& timeout) override {
    if (timeout.IsExpired()) {
      return SyncWebSocket::StatusCode::kTimeout;
    }
    if (next_status_ == SyncWebSocket::StatusCode::kOk && !messages_.empty()) {
      *message = messages_.front();
      messages_.pop();
    }
    return next_status_;
  }

  bool HasNextMessage() override { return !messages_.empty(); }

 protected:
  bool connected_;
  int id_;
  std::queue<std::string> messages_;
  SyncWebSocket::StatusCode next_status_;
};

}  // namespace

TEST(CreateChild, MultiLevel) {
  std::unique_ptr<MockSyncWebSocket> socket_uptr =
      std::make_unique<MockSyncWebSocket>(SyncWebSocket::StatusCode::kOk);
  // CreateChild relies on client_ being a DevToolsClientImpl, so no mocking
  std::unique_ptr<DevToolsClientImpl> client_uptr =
      std::make_unique<DevToolsClientImpl>("id", "");
  DevToolsClientImpl* client_ptr = client_uptr.get();
  BrowserInfo browser_info;
  WebViewImpl level1(client_ptr->GetId(), true, nullptr, nullptr, &browser_info,
                     std::move(client_uptr), std::nullopt,
                     PageLoadStrategy::kEager, true);
  EXPECT_TRUE(socket_uptr->Connect(kDefaultUrl));
  EXPECT_TRUE(StatusOk(client_ptr->SetSocket(std::move(socket_uptr))));
  std::string sessionid = "2";
  std::unique_ptr<WebViewImpl> level2 =
      std::unique_ptr<WebViewImpl>(level1.CreateChild(sessionid, "1234"));
  level2->AttachTo(client_ptr);
  sessionid = "3";
  std::unique_ptr<WebViewImpl> level3 =
      std::unique_ptr<WebViewImpl>(level2->CreateChild(sessionid, "3456"));
  level3->AttachTo(client_ptr);
  sessionid = "4";
  std::unique_ptr<WebViewImpl> level4 =
      std::unique_ptr<WebViewImpl>(level3->CreateChild(sessionid, "5678"));
  level4->AttachTo(client_ptr);
}

TEST(CreateChild, IsNonBlocking_NoErrors) {
  std::unique_ptr<MockSyncWebSocket> socket_uptr =
      std::make_unique<MockSyncWebSocket>(SyncWebSocket::StatusCode::kOk);
  // CreateChild relies on client_ being a DevToolsClientImpl, so no mocking
  std::unique_ptr<DevToolsClientImpl> client_uptr =
      std::make_unique<DevToolsClientImpl>("id", "");
  DevToolsClientImpl* client_ptr = client_uptr.get();
  BrowserInfo browser_info;
  WebViewImpl parent_view(client_ptr->GetId(), true, nullptr, nullptr,
                          &browser_info, std::move(client_uptr), std::nullopt,
                          PageLoadStrategy::kEager, true);
  EXPECT_TRUE(socket_uptr->Connect(kDefaultUrl));
  EXPECT_TRUE(StatusOk(client_ptr->SetSocket(std::move(socket_uptr))));
  ASSERT_FALSE(parent_view.IsNonBlocking());

  std::string sessionid = "2";
  std::unique_ptr<WebViewImpl> child_view =
      std::unique_ptr<WebViewImpl>(parent_view.CreateChild(sessionid, "1234"));
  child_view->AttachTo(client_ptr);
  ASSERT_NO_FATAL_FAILURE(child_view->IsNonBlocking());
  ASSERT_FALSE(child_view->IsNonBlocking());
}

TEST(CreateChild, Load_NoErrors) {
  std::unique_ptr<MockSyncWebSocket> socket_uptr =
      std::make_unique<MockSyncWebSocket>(SyncWebSocket::StatusCode::kOk);
  // CreateChild relies on client_ being a DevToolsClientImpl, so no mocking
  std::unique_ptr<DevToolsClientImpl> client_uptr =
      std::make_unique<DevToolsClientImpl>("id", "");
  DevToolsClientImpl* client_ptr = client_uptr.get();
  BrowserInfo browser_info;
  WebViewImpl parent_view(client_ptr->GetId(), true, nullptr, nullptr,
                          &browser_info, std::move(client_uptr), std::nullopt,
                          PageLoadStrategy::kNone, true);
  EXPECT_TRUE(socket_uptr->Connect(kDefaultUrl));
  EXPECT_TRUE(StatusOk(client_ptr->SetSocket(std::move(socket_uptr))));
  std::string sessionid = "2";
  std::unique_ptr<WebViewImpl> child_view =
      std::unique_ptr<WebViewImpl>(parent_view.CreateChild(sessionid, "1234"));
  child_view->AttachTo(client_ptr);

  ASSERT_NO_FATAL_FAILURE(child_view->Load("chrome://version", nullptr));
}

TEST(CreateChild, WaitForPendingNavigations_NoErrors) {
  std::unique_ptr<MockSyncWebSocket> socket_uptr =
      std::make_unique<MockSyncWebSocket>(SyncWebSocket::StatusCode::kOk);
  MockSyncWebSocket* socket = socket_uptr.get();
  // CreateChild relies on client_ being a DevToolsClientImpl, so no mocking
  std::unique_ptr<DevToolsClientImpl> client_uptr =
      std::make_unique<DevToolsClientImpl>("id", "");
  DevToolsClientImpl* client_ptr = client_uptr.get();
  BrowserInfo browser_info;
  WebViewImpl parent_view(client_ptr->GetId(), true, nullptr, nullptr,
                          &browser_info, std::move(client_uptr), std::nullopt,
                          PageLoadStrategy::kNone, true);
  EXPECT_TRUE(socket_uptr->Connect(kDefaultUrl));
  EXPECT_TRUE(StatusOk(client_ptr->SetSocket(std::move(socket_uptr))));
  std::string sessionid = "2";
  std::unique_ptr<WebViewImpl> child_view =
      std::unique_ptr<WebViewImpl>(parent_view.CreateChild(sessionid, "1234"));
  child_view->AttachTo(client_ptr);

  // child_view gets no socket...
  socket->SetNexStatusCode(SyncWebSocket::StatusCode::kTimeout);
  ASSERT_NO_FATAL_FAILURE(child_view->WaitForPendingNavigations(
      "1234", Timeout(base::Milliseconds(10)), true));
}

TEST(TabTargets, TabWaitForActivePageAndPendingNavigations_NoErrors) {
  std::unique_ptr<MockSyncWebSocket> socket_uptr =
      std::make_unique<MockSyncWebSocket>(SyncWebSocket::StatusCode::kOk);
  MockSyncWebSocket* socket = socket_uptr.get();
  // CreateChild relies on client_ being a DevToolsClientImpl, so no mocking
  BrowserInfo browser_info;
  std::unique_ptr<DevToolsClientImpl> tab_client_uptr =
      std::make_unique<DevToolsClientImpl>("id1", "", /*is_tab=*/true);
  DevToolsClientImpl* tab_client_ptr = tab_client_uptr.get();
  WebViewImpl tab_view(tab_client_ptr->GetId(), true, &browser_info,
                       std::move(tab_client_uptr), /*is_tab=*/true,
                       std::nullopt, PageLoadStrategy::kNone, true, nullptr);
  std::unique_ptr<DevToolsClientImpl> client_uptr =
      std::make_unique<DevToolsClientImpl>("id2", "");
  DevToolsClientImpl* client_ptr = client_uptr.get();
  WebViewImpl parent_view(client_ptr->GetId(), true, nullptr, &tab_view,
                          &browser_info, std::move(client_uptr), std::nullopt,
                          PageLoadStrategy::kNone, true);
  EXPECT_TRUE(socket_uptr->Connect(kDefaultUrl));
  EXPECT_TRUE(StatusOk(client_ptr->SetSocket(std::move(socket_uptr))));
  std::string sessionid = "2";
  std::unique_ptr<WebViewImpl> child_view =
      std::unique_ptr<WebViewImpl>(parent_view.CreateChild(sessionid, "1234"));
  child_view->AttachTo(client_ptr);

  // child_view gets no socket...
  socket->SetNexStatusCode(SyncWebSocket::StatusCode::kTimeout);

  ASSERT_NO_FATAL_FAILURE(
      tab_view.WaitForPendingActivePage(Timeout(base::Milliseconds(10))));

  ASSERT_NO_FATAL_FAILURE(child_view->WaitForPendingNavigations(
      "1234", Timeout(base::Milliseconds(10)), true));
}

TEST(TabTargets, TabNoPageAcquiredInitially) {
  std::unique_ptr<MockSyncWebSocket> socket_uptr =
      std::make_unique<MockSyncWebSocket>(SyncWebSocket::StatusCode::kOk);
  // CreateChild relies on client_ being a DevToolsClientImpl, so no mocking
  BrowserInfo browser_info;
  std::unique_ptr<DevToolsClientImpl> tab_client_uptr =
      std::make_unique<DevToolsClientImpl>("id1", "", /*is_tab=*/true);
  DevToolsClientImpl* tab_client_ptr = tab_client_uptr.get();
  WebViewImpl tab_view(tab_client_ptr->GetId(), true, &browser_info,
                       std::move(tab_client_uptr), /*is_tab=*/true,
                       std::nullopt, PageLoadStrategy::kNone, true, nullptr);
  EXPECT_TRUE(socket_uptr->Connect(kDefaultUrl));
  EXPECT_TRUE(StatusOk(tab_client_ptr->SetSocket(std::move(socket_uptr))));
  tab_view.AttachTo(tab_client_ptr);
  WebView* page;
  ASSERT_EQ(kNoActivePage, tab_view.GetActivePage(&page).code());
}

namespace {

class LockStateCapturingClient : public StubDevToolsClient {
 public:
  Status SendCommand(const std::string& method,
                     const base::DictValue& params) override {
    owner_locked_during_send_ = owner_ != nullptr && owner_->IsLocked();
    return Status(kOk);
  }

  Status SendCommandFromWebSocket(const std::string& method,
                                  const base::DictValue& params,
                                  const int client_cmd_id) override {
    owner_locked_during_send_ = owner_ != nullptr && owner_->IsLocked();
    return Status(kOk);
  }

  Status SendCommandAndGetResult(const std::string& method,
                                 const base::DictValue& params,
                                 base::DictValue* result) override {
    owner_locked_during_send_ = owner_ != nullptr && owner_->IsLocked();
    return Status(kOk);
  }

  bool OwnerLockedDuringSend() const { return owner_locked_during_send_; }

  void Reset() { owner_locked_during_send_ = false; }

 private:
  bool owner_locked_during_send_ = false;
};

}  // namespace

TEST(SendCommand, OwnerIsLockedWhileSending) {
  // The owning WebView must remain locked for the entire duration of
  // SendCommand and friends, so that it cannot be deleted by PageTracker if a
  // primary page swap detaches the page while the command is awaiting its
  // response.
  std::unique_ptr<LockStateCapturingClient> client_uptr =
      std::make_unique<LockStateCapturingClient>();
  LockStateCapturingClient* client_ptr = client_uptr.get();
  BrowserInfo browser_info;
  WebViewImpl view(client_ptr->GetId(), true, nullptr, nullptr, &browser_info,
                   std::move(client_uptr), std::nullopt,
                   PageLoadStrategy::kEager, true);

  base::DictValue params;
  EXPECT_TRUE(StatusOk(view.SendCommand("method", params)));
  EXPECT_TRUE(client_ptr->OwnerLockedDuringSend());
  EXPECT_FALSE(view.IsLocked());

  client_ptr->Reset();
  EXPECT_TRUE(StatusOk(view.SendCommandFromWebSocket("method", params, 1)));
  EXPECT_TRUE(client_ptr->OwnerLockedDuringSend());
  EXPECT_FALSE(view.IsLocked());

  client_ptr->Reset();
  std::unique_ptr<base::Value> result;
  EXPECT_TRUE(
      StatusOk(view.SendCommandAndGetResult("method", params, &result)));
  EXPECT_TRUE(client_ptr->OwnerLockedDuringSend());
  EXPECT_FALSE(view.IsLocked());
}

TEST(CreateChild, IsPendingNavigation_NoErrors) {
  std::unique_ptr<MockSyncWebSocket> socket_uptr =
      std::make_unique<MockSyncWebSocket>(SyncWebSocket::StatusCode::kOk);
  // CreateChild relies on client_ being a DevToolsClientImpl, so no mocking
  std::unique_ptr<DevToolsClientImpl> tab_client_uptr =
      std::make_unique<DevToolsClientImpl>("id", "");
  std::unique_ptr<DevToolsClientImpl> client_uptr =
      std::make_unique<DevToolsClientImpl>("id", "");
  DevToolsClientImpl* client_ptr = client_uptr.get();
  BrowserInfo browser_info;
  std::string tab_id = tab_client_uptr->GetId();
  WebViewImpl tab_view(tab_id, true, &browser_info, std::move(tab_client_uptr),
                       /*is_tab=*/true, std::nullopt, PageLoadStrategy::kNormal,
                       true, nullptr);
  std::string parent_id = client_ptr->GetId();
  WebViewImpl parent_view(parent_id, true, nullptr, &tab_view, &browser_info,
                          std::move(client_uptr), std::nullopt,
                          PageLoadStrategy::kNormal, true);
  std::string sessionid = "2";
  std::unique_ptr<WebViewImpl> child_view =
      std::unique_ptr<WebViewImpl>(parent_view.CreateChild(sessionid, "1234"));
  child_view->AttachTo(client_ptr);

  Timeout timeout(base::Milliseconds(10));
  bool result;
  ASSERT_NO_FATAL_FAILURE(child_view->IsPendingNavigation(&timeout, &result));
}

TEST(SetFileInputFiles, PathValidationUsesSelectedPlatformGrammar) {
  struct TestCase {
    FilePathStyle style;
    const char* path;
    bool is_absolute;
    bool references_parent;
  };
  constexpr TestCase kCases[] = {
      {FilePathStyle::kPosix, "/file.txt", true, false},
      {FilePathStyle::kPosix, "//server/share/file.txt", true, false},
      {FilePathStyle::kPosix, R"(/tmp/a\b.txt)", true, false},
      {FilePathStyle::kPosix, "/tmp/./file.txt", true, false},
      {FilePathStyle::kPosix, "/tmp/.../file.txt", true, false},
      {FilePathStyle::kPosix, "/tmp/a../file.txt", true, false},
      {FilePathStyle::kPosix, R"(/tmp/\..\file.txt)", true, false},
      {FilePathStyle::kPosix, "", false, false},
      {FilePathStyle::kPosix, "file.txt", false, false},
      {FilePathStyle::kPosix, "tmp/file.txt", false, false},
      {FilePathStyle::kPosix, R"(C:\dir\file.txt)", false, false},
      {FilePathStyle::kPosix, "C:/dir/file.txt", false, false},
      {FilePathStyle::kPosix, "/tmp/../file.txt", true, true},
      {FilePathStyle::kPosix, "/tmp/a/../../file.txt", true, true},
      {FilePathStyle::kWindows, R"(C:\file.txt)", true, false},
      {FilePathStyle::kWindows, "C:/dir/file.txt", true, false},
      {FilePathStyle::kWindows, R"(z:\a\b)", true, false},
      {FilePathStyle::kWindows, R"(\\server\share\file.txt)", true, false},
      {FilePathStyle::kWindows, "//server/share/file.txt", true, false},
      {FilePathStyle::kWindows, R"(C:\dir\.\file.txt)", true, false},
      {FilePathStyle::kWindows, R"(C:\dir\a..\file.txt)", true, false},
      {FilePathStyle::kWindows, "", false, false},
      {FilePathStyle::kWindows, "file.txt", false, false},
      {FilePathStyle::kWindows, "C:file.txt", false, false},
      {FilePathStyle::kWindows, R"(\file.txt)", false, false},
      {FilePathStyle::kWindows, "/file.txt", false, false},
      {FilePathStyle::kWindows, R"(?:\file.txt)", false, false},
      {FilePathStyle::kWindows, R"(1:\file.txt)", false, false},
      {FilePathStyle::kWindows, R"(C:\dir\..\file.txt)", true, true},
      {FilePathStyle::kWindows, "C:/dir/../file.txt", true, true},
      {FilePathStyle::kWindows, R"(\\server\share\..\file.txt)", true, true},
      {FilePathStyle::kWindows, R"(C:\dir\...\file.txt)", true, true},
      {FilePathStyle::kWindows, R"(C:\dir\.. \file.txt)", true, true},
      {FilePathStyle::kWindows, R"(C:\dir\ ..\file.txt)", true, true},
      {FilePathStyle::kWindows, R"(C:/dir\../file.txt)", true, true},
  };

  for (const TestCase& test : kCases) {
    SCOPED_TRACE(test.path);
    const base::FilePath path = base::FilePath::FromUTF8Unsafe(test.path);
    EXPECT_EQ(test.is_absolute,
              internal::IsFileInputPathAbsolute(path, test.style));
    EXPECT_EQ(test.references_parent,
              internal::FileInputPathReferencesParent(path, test.style));
  }
}

TEST(SetFileInputFiles, SelectedPlatformGrammarMatchesNativeFilePath) {
#if BUILDFLAG(IS_WIN)
  constexpr FilePathStyle kNativeStyle = FilePathStyle::kWindows;
  constexpr const char* kPaths[] = {R"(C:\file.txt)",
                                    R"(C:\dir\..\file.txt)",
                                    R"(\\server\share\file.txt)",
                                    R"(C:/dir\...\file.txt)",
                                    R"(\file.txt)",
                                    "C:file.txt"};
#else
  constexpr FilePathStyle kNativeStyle = FilePathStyle::kPosix;
  constexpr const char* kPaths[] = {"/file.txt",       "/tmp/../file.txt",
                                    R"(/tmp/a\b.txt)", "/tmp/.../file.txt",
                                    "file.txt",        "C:/file.txt"};
#endif

  for (const char* value : kPaths) {
    SCOPED_TRACE(value);
    const base::FilePath path = base::FilePath::FromUTF8Unsafe(value);
    EXPECT_EQ(path.IsAbsolute(),
              internal::IsFileInputPathAbsolute(path, kNativeStyle));
    EXPECT_EQ(path.ReferencesParent(),
              internal::FileInputPathReferencesParent(path, kNativeStyle));
  }
}

TEST(SetFileInputFiles, UnknownStylePreservesNativeBehavior) {
  constexpr const char* kPaths[] = {"", "file.txt", "/tmp/../file.txt",
                                    R"(C:\dir\..\file.txt)"};
  for (const char* value : kPaths) {
    SCOPED_TRACE(value);
    const base::FilePath path = base::FilePath::FromUTF8Unsafe(value);
    EXPECT_EQ(path.IsAbsolute(),
              internal::IsFileInputPathAbsolute(path, FilePathStyle::kUnknown));
    EXPECT_EQ(path.ReferencesParent(), internal::FileInputPathReferencesParent(
                                           path, FilePathStyle::kUnknown));
  }
}

TEST(SetFileInputFiles, AndroidOverridesMissingOrConflictingMetadata) {
  BrowserInfo browser_info;
  browser_info.is_android = true;
  browser_info.file_path_style = FilePathStyle::kWindows;
  EXPECT_EQ(FilePathStyle::kPosix,
            internal::GetFileInputPathStyle(browser_info));
}

TEST_F(SetFileInputFilesTest, WindowsMetadataForwardsEveryPathVerbatim) {
  Initialize("windows");
  const Status status =
      SetFiles({R"(C:\files\first.txt)", R"(D:/files/second.txt)"});

  ASSERT_EQ(kOk, status.code()) << status.message();
  ASSERT_EQ(1, client_->command_count());
  EXPECT_EQ("DOM.setFileInputFiles", client_->last_method());
  EXPECT_EQ(13, client_->last_params().FindInt("backendNodeId"));
  const base::ListValue* files = client_->last_params().FindList("files");
  ASSERT_NE(nullptr, files);
  ASSERT_EQ(2u, files->size());
  EXPECT_EQ(R"(C:\files\first.txt)", (*files)[0].GetString());
  EXPECT_EQ("D:/files/second.txt", (*files)[1].GetString());
}

TEST_F(SetFileInputFilesTest, PosixMetadataPreservesLiteralBackslashes) {
  Initialize("posix");
  const Status status = SetFiles({R"(/tmp/a\b.txt)"});

  ASSERT_EQ(kOk, status.code()) << status.message();
  ASSERT_EQ(1, client_->command_count());
  const base::ListValue* files = client_->last_params().FindList("files");
  ASSERT_NE(nullptr, files);
  ASSERT_EQ(1u, files->size());
  EXPECT_EQ(R"(/tmp/a\b.txt)", (*files)[0].GetString());
}

TEST_F(SetFileInputFilesTest, MissingMetadataForwardsNativeAbsolutePath) {
#if BUILDFLAG(IS_WIN)
  constexpr std::string_view kPath = R"(C:\files\first.txt)";
#else
  constexpr std::string_view kPath = "/tmp/first.txt";
#endif
  Initialize(std::nullopt);
  const Status status = SetFiles({kPath});

  ASSERT_EQ(kOk, status.code()) << status.message();
  ASSERT_EQ(1, client_->command_count());
  const base::ListValue* files = client_->last_params().FindList("files");
  ASSERT_NE(nullptr, files);
  ASSERT_EQ(1u, files->size());
  EXPECT_EQ(kPath, (*files)[0].GetString());
}

TEST_F(SetFileInputFilesTest, MissingMetadataRejectsNativeParentPath) {
#if BUILDFLAG(IS_WIN)
  constexpr std::string_view kPath = R"(C:\files\..\second.txt)";
#else
  constexpr std::string_view kPath = "/tmp/../second.txt";
#endif
  Initialize(std::nullopt);
  const Status status = SetFiles({kPath});

  EXPECT_EQ(kInvalidArgument, status.code());
  EXPECT_THAT(status.message(), testing::HasSubstr(kPath));
  EXPECT_EQ(0, client_->command_count());
}

TEST_F(SetFileInputFilesTest, RejectsRelativePathAsInvalidArgument) {
  Initialize("posix");
  const Status status = SetFiles({"tmp/file.txt"});

  EXPECT_EQ(kInvalidArgument, status.code());
  EXPECT_THAT(status.message(), testing::HasSubstr("tmp/file.txt"));
  EXPECT_EQ(0, client_->command_count());
}

TEST_F(SetFileInputFilesTest, WindowsParentPathIsInvalidArgument) {
  Initialize("windows");
  const Status status = SetFiles({R"(C:\files\..\second.txt)"});

  EXPECT_EQ(kInvalidArgument, status.code());
  EXPECT_THAT(status.message(),
              testing::HasSubstr(R"(C:\files\..\second.txt)"));
  EXPECT_EQ(0, client_->command_count());
}

TEST_F(SetFileInputFilesTest, RejectsEntireBatchIfLaterPathIsNotCanonical) {
  Initialize("posix");
  const Status status = SetFiles({"/tmp/first.txt", "/tmp/../second.txt"});

  EXPECT_EQ(kInvalidArgument, status.code());
  EXPECT_THAT(status.message(), testing::HasSubstr("/tmp/../second.txt"));
  EXPECT_EQ(0, client_->command_count());
}

// Regression test for crbug.com/586651946: a compromised renderer must not be
// able to make ChromeDriver forward arbitrary paths to DOM.setFileInputFiles.
TEST_F(SetFileInputFilesTest, AppendDropsPathsNotUploadedByChromeDriver) {
  Initialize("posix");
  client_->SetExistingFilePaths({"/etc/passwd", "", "/home/user/secret"});
  const Status status = SetFiles({"/tmp/allowed.txt"}, /*append=*/true);

  ASSERT_EQ(kOk, status.code()) << status.message();
  EXPECT_EQ(3, client_->get_file_info_count());
  ASSERT_EQ(1, client_->command_count());
  EXPECT_EQ("DOM.setFileInputFiles", client_->last_method());
  EXPECT_THAT(client_->last_files(), testing::ElementsAre("/tmp/allowed.txt"));
}

TEST_F(SetFileInputFilesTest, AppendKeepsPathsUploadedToTheSameDocument) {
  Initialize("posix");
  ASSERT_EQ(kOk, SetFiles({"/tmp/first.txt"}).code());

  client_->SetExistingFilePaths({"/tmp/first.txt", "/etc/passwd"});
  const Status status = SetFiles({"/tmp/second.txt"}, /*append=*/true);

  ASSERT_EQ(kOk, status.code()) << status.message();
  ASSERT_EQ(2, client_->command_count());
  EXPECT_THAT(client_->last_files(),
              testing::ElementsAre("/tmp/first.txt", "/tmp/second.txt"));

  // Paths uploaded through an append are remembered as well.
  client_->SetExistingFilePaths({"/tmp/first.txt", "/tmp/second.txt"});
  ASSERT_EQ(kOk, SetFiles({"/tmp/third.txt"}, /*append=*/true).code());
  EXPECT_THAT(client_->last_files(),
              testing::ElementsAre("/tmp/first.txt", "/tmp/second.txt",
                                   "/tmp/third.txt"));
}

TEST_F(SetFileInputFilesTest, AppendForgetsPathsUploadedToPreviousDocument) {
  Initialize("posix");
  ASSERT_EQ(kOk, SetFiles({"/tmp/first.txt"}).code());

  // The frame navigated to a new document, which claims to hold the file
  // uploaded to the previous one.
  client_->SetRootLoaderId("other_loader");
  client_->SetExistingFilePaths({"/tmp/first.txt"});
  const Status status = SetFiles({"/tmp/second.txt"}, /*append=*/true,
                                 /*loader_id=*/"other_loader");

  ASSERT_EQ(kOk, status.code()) << status.message();
  EXPECT_THAT(client_->last_files(), testing::ElementsAre("/tmp/second.txt"));
}

TEST_F(SetFileInputFilesTest, FailedUploadIsNotRemembered) {
  Initialize("posix");
  client_->SetSendCommandStatus(Status(kUnknownError, "failed"));
  ASSERT_EQ(kUnknownError, SetFiles({"/tmp/first.txt"}).code());

  client_->SetSendCommandStatus(Status(kOk));
  client_->SetExistingFilePaths({"/tmp/first.txt"});
  const Status status = SetFiles({"/tmp/second.txt"}, /*append=*/true);

  ASSERT_EQ(kOk, status.code()) << status.message();
  EXPECT_THAT(client_->last_files(), testing::ElementsAre("/tmp/second.txt"));
}

TEST_F(SetFileInputFilesTest, AppendValidatesNewPathsBeforeQueryingRenderer) {
  Initialize("posix");
  client_->SetExistingFilePaths({"/tmp/first.txt"});
  const Status status = SetFiles({"tmp/relative.txt"}, /*append=*/true);

  EXPECT_EQ(kInvalidArgument, status.code());
  EXPECT_EQ(0, client_->get_file_info_count());
  EXPECT_EQ(0, client_->command_count());
}

TEST(ManageCookies, AddCookie_SameSiteTrue) {
  std::unique_ptr<FakeDevToolsClient> client_uptr =
      std::make_unique<FakeDevToolsClient>();
  FakeDevToolsClient* client_ptr = client_uptr.get();
  BrowserInfo browser_info;
  WebViewImpl view(client_ptr->GetId(), true, nullptr, nullptr, &browser_info,
                   std::move(client_uptr), std::nullopt,
                   PageLoadStrategy::kEager, true);
  std::string samesite = "Strict";
  base::DictValue dict;
  dict.Set("success", true);
  client_ptr->SetResult(dict);
  Status status = view.AddCookie("utest", "chrome://version", "value", "domain",
                                 "path", samesite, true, true, 123456789);
  ASSERT_EQ(kOk, status.code());
}

TEST(GetBackendNodeId, ElementW3C) {
  std::unique_ptr<FakeDevToolsClient> client_uptr =
      std::make_unique<FakeDevToolsClient>("root");
  FakeDevToolsClient* client_ptr = client_uptr.get();
  BrowserInfo browser_info;
  WebViewImpl view(client_ptr->GetId(), true, nullptr, nullptr, &browser_info,
                   std::move(client_uptr), std::nullopt,
                   PageLoadStrategy::kEager, true);
  view.GetFrameTracker()->SetContextIdForFrame("root", "irrelevant");
  view.GetFrameTracker()->SetContextIdForFrame("good", "irrelevant");
  {
    // Good 1
    base::DictValue node_ref;
    node_ref.Set(kElementKey, ElementReference("root", "root_loader", 25));
    node_ref.Set(kElementKeyW3C, ElementReference("root", "root_loader", 13));
    int backend_node_id = -1;
    EXPECT_TRUE(StatusOk(view.GetBackendNodeIdByElement(
        "", base::Value(std::move(node_ref)), &backend_node_id)));
    EXPECT_EQ(13, backend_node_id);
  }
  {
    // Good 2
    base::DictValue node_ref;
    node_ref.Set(kElementKey, ElementReference("good", "good_loader", 25));
    node_ref.Set(kElementKeyW3C, ElementReference("good", "good_loader", 13));
    int backend_node_id = -1;
    EXPECT_TRUE(StatusOk(view.GetBackendNodeIdByElement(
        "good", base::Value(std::move(node_ref)), &backend_node_id)));
    EXPECT_EQ(13, backend_node_id);
  }
  {
    // Stale
    base::DictValue node_ref;
    node_ref.Set(kElementKey, ElementReference("root", "past_loader", 25));
    node_ref.Set(kElementKeyW3C, ElementReference("root", "past_loader", 13));
    int backend_node_id = -1;
    EXPECT_EQ(kStaleElementReference,
              view.GetBackendNodeIdByElement(
                      "", base::Value(std::move(node_ref)), &backend_node_id)
                  .code());
  }
  {
    // Unknown
    base::DictValue node_ref;
    node_ref.Set(kElementKey, ElementReference("root", "root_loader", 25));
    node_ref.Set(kElementKeyW3C, ElementReference("root", "root_loader", 13));
    int backend_node_id = -1;
    EXPECT_EQ(kNoSuchElement, view.GetBackendNodeIdByElement(
                                      "good", base::Value(std::move(node_ref)),
                                      &backend_node_id)
                                  .code());
  }
}

TEST(GetBackendNodeId, ShadowRootW3C) {
  std::unique_ptr<FakeDevToolsClient> client_uptr =
      std::make_unique<FakeDevToolsClient>("root");
  FakeDevToolsClient* client_ptr = client_uptr.get();
  BrowserInfo browser_info;
  WebViewImpl view(client_ptr->GetId(), true, nullptr, nullptr, &browser_info,
                   std::move(client_uptr), std::nullopt,
                   PageLoadStrategy::kEager, true);
  view.GetFrameTracker()->SetContextIdForFrame("root", "irrelevant");
  view.GetFrameTracker()->SetContextIdForFrame("good", "irrelevant");
  {
    // Good 1
    base::DictValue node_ref;
    node_ref.Set(kShadowRootKey, ElementReference("root", "root_loader", 11));
    int backend_node_id = -1;
    EXPECT_TRUE(StatusOk(view.GetBackendNodeIdByElement(
        "", base::Value(std::move(node_ref)), &backend_node_id)));
    EXPECT_EQ(11, backend_node_id);
  }
  {
    // Good 2
    base::DictValue node_ref;
    node_ref.Set(kShadowRootKey, ElementReference("good", "good_loader", 11));
    int backend_node_id = -1;
    EXPECT_TRUE(StatusOk(view.GetBackendNodeIdByElement(
        "good", base::Value(std::move(node_ref)), &backend_node_id)));
    EXPECT_EQ(11, backend_node_id);
  }
  {
    // Stale
    base::DictValue node_ref;
    node_ref.Set(kShadowRootKey, ElementReference("root", "past_loader", 11));
    int backend_node_id = -1;
    EXPECT_EQ(kDetachedShadowRoot,
              view.GetBackendNodeIdByElement(
                      "", base::Value(std::move(node_ref)), &backend_node_id)
                  .code());
  }
  {
    // Unknown
    base::DictValue node_ref;
    node_ref.Set(kShadowRootKey, ElementReference("root", "root_loader", 11));
    int backend_node_id = -1;
    EXPECT_EQ(
        kNoSuchShadowRoot,
        view.GetBackendNodeIdByElement("good", base::Value(std::move(node_ref)),
                                       &backend_node_id)
            .code());
  }
}

TEST(GetBackendNodeId, NonW3C) {
  std::unique_ptr<FakeDevToolsClient> client_uptr =
      std::make_unique<FakeDevToolsClient>("root");
  FakeDevToolsClient* client_ptr = client_uptr.get();
  BrowserInfo browser_info;
  WebViewImpl view(client_ptr->GetId(), false, nullptr, nullptr, &browser_info,
                   std::move(client_uptr), std::nullopt,
                   PageLoadStrategy::kEager, true);
  {
    base::DictValue node_ref;
    node_ref.Set(kElementKey, ElementReference("root", "root_loader", 25));
    node_ref.Set(kElementKeyW3C, ElementReference("root", "root_loader", 13));
    int backend_node_id = -1;
    EXPECT_TRUE(StatusOk(view.GetBackendNodeIdByElement(
        "", base::Value(std::move(node_ref)), &backend_node_id)));
    EXPECT_EQ(25, backend_node_id);
  }
  {
    base::DictValue node_ref;
    node_ref.Set(kShadowRootKey, ElementReference("root", "root_loader", 11));
    int backend_node_id = -1;
    EXPECT_TRUE(StatusOk(view.GetBackendNodeIdByElement(
        "", base::Value(std::move(node_ref)), &backend_node_id)));
    EXPECT_EQ(11, backend_node_id);
  }
}

class ParentToChildRouting
    : public testing::TestWithParam<
          std::tuple<std::string, std::string, std::string>> {
 public:
  const std::string& TargetFrame() { return std::get<0>(GetParam()); }

  const std::string& ExpectedFrame() { return std::get<1>(GetParam()); }

  const std::string& TargetLoader() { return std::get<2>(GetParam()); }
};

TEST_P(ParentToChildRouting, ElementIdAsResultRootFrame) {
  BrowserInfo browser_info;
  std::unique_ptr<base::Value> result;
  std::unique_ptr<FakeDevToolsClient> client_uptr =
      std::make_unique<FakeDevToolsClient>("root");
  client_uptr->SetResult(GenerateResponse(4321, TargetLoader()));
  WebViewImpl view("root", true, nullptr, nullptr, &browser_info,
                   std::move(client_uptr), std::nullopt,
                   PageLoadStrategy::kEager, true);
  view.GetFrameTracker()->SetContextIdForFrame("root", "irrelevant");
  view.GetFrameTracker()->SetContextIdForFrame("good", "irrelevant");

  EXPECT_TRUE(StatusOk(
      view.CallUserSyncScript(TargetFrame(), "some_code", base::ListValue(),
                              base::TimeDelta::Max(), &result)));
  ASSERT_TRUE(result->is_dict());
  EXPECT_THAT(result->GetDict().FindString(kElementKeyW3C),
              Pointee(Eq(ElementReference(ExpectedFrame().c_str(),
                                          TargetLoader().c_str(), "4321"))));
}

INSTANTIATE_TEST_SUITE_P(
    CallUserSyncScript,
    ParentToChildRouting,
    ::testing::Values(std::make_tuple("root", "root", "root_loader"),
                      std::make_tuple("", "root", "root_loader"),
                      std::make_tuple("good", "good", "good_loader")));

class ChildToParentRouting
    : public testing::TestWithParam<
          std::tuple<std::string, std::string, std::string>> {
 public:
  const std::string& TargetFrame() { return std::get<0>(GetParam()); }

  const std::string& ExpectedFrame() { return std::get<1>(GetParam()); }

  const std::string& TargetLoader() { return std::get<2>(GetParam()); }
};

TEST_P(ChildToParentRouting, ElementIdAsResultChildFrame) {
  BrowserInfo browser_info;
  std::unique_ptr<base::Value> result;
  std::unique_ptr<FakeDevToolsClient> client_uptr =
      std::make_unique<FakeDevToolsClient>("good");
  client_uptr->SetResult(GenerateResponse(4321, TargetLoader()));
  WebViewImpl view("good", true, nullptr, nullptr, &browser_info,
                   std::move(client_uptr), std::nullopt,
                   PageLoadStrategy::kEager, true);
  view.GetFrameTracker()->SetContextIdForFrame("root", "irrelevant");
  view.GetFrameTracker()->SetContextIdForFrame("good", "irrelevant");

  EXPECT_TRUE(StatusOk(
      view.CallUserSyncScript(TargetFrame(), "some_code", base::ListValue(),
                              base::TimeDelta::Max(), &result)));
  ASSERT_TRUE(result->is_dict());
  EXPECT_THAT(result->GetDict().FindString(kElementKeyW3C),
              Pointee(Eq(ElementReference(ExpectedFrame().c_str(),
                                          TargetLoader().c_str(), "4321"))));
}

INSTANTIATE_TEST_SUITE_P(
    CallUserSyncScript,
    ChildToParentRouting,
    ::testing::Values(std::make_tuple("root", "root", "root_loader"),
                      std::make_tuple("", "good", "good_loader"),
                      std::make_tuple("good", "good", "good_loader")));

TEST(CallUserSyncScript, ElementIdAsResultChildFrameErrors) {
  BrowserInfo browser_info;
  std::unique_ptr<base::Value> result;
  std::unique_ptr<FakeDevToolsClient> client_uptr =
      std::make_unique<FakeDevToolsClient>("root");
  FakeDevToolsClient* client_ptr = client_uptr.get();
  WebViewImpl view("root", true, nullptr, nullptr, &browser_info,
                   std::move(client_uptr), std::nullopt,
                   PageLoadStrategy::kEager, true);
  view.GetFrameTracker()->SetContextIdForFrame("root", "irrelevant");
  view.GetFrameTracker()->SetContextIdForFrame("good", "irrelevant");
  view.GetFrameTracker()->SetContextIdForFrame("bad", "irrelevant");
  {
    // missing frame.id case
    base::DictValue bad_child;
    bad_child.SetByDottedPath("frame.loaderId", "bad_loader");
    client_ptr->AddExtraChildFrame(std::move(bad_child));
    EXPECT_FALSE(view.CallUserSyncScript("bad", "some_code", base::ListValue(),
                                         base::TimeDelta::Max(), &result)
                     .IsOk());
    client_ptr->ClearExtraChildFrames();
  }
  result.reset();
  {
    // missing loaderId case
    base::DictValue bad_child;
    bad_child.SetByDottedPath("frame.id", "bad");
    client_ptr->AddExtraChildFrame(std::move(bad_child));
    EXPECT_FALSE(view.CallUserSyncScript("bad", "some_code", base::ListValue(),
                                         base::TimeDelta::Max(), &result)
                     .IsOk());
    client_ptr->ClearExtraChildFrames();
  }
  result.reset();
  {
    // empty frame description
    base::DictValue bad_child;
    client_ptr->AddExtraChildFrame(std::move(bad_child));
    EXPECT_FALSE(view.CallUserSyncScript("bad", "some_code", base::ListValue(),
                                         base::TimeDelta::Max(), &result)
                     .IsOk());
    client_ptr->ClearExtraChildFrames();
  }
  result.reset();
  {
    // frame is not a dictionary
    base::DictValue bad_child;
    bad_child.Set("frame", "bad");
    client_ptr->AddExtraChildFrame(std::move(bad_child));
    EXPECT_FALSE(view.CallUserSyncScript("bad", "some_code", base::ListValue(),
                                         base::TimeDelta::Max(), &result)
                     .IsOk());
    client_ptr->ClearExtraChildFrames();
  }
  result.reset();
  {
    // frame does not exist
    EXPECT_FALSE(view.CallUserSyncScript("non_existent_frame", "some_code",
                                         base::ListValue(),
                                         base::TimeDelta::Max(), &result)
                     .IsOk());
  }
  result.reset();
  {
    // no execution context information
    base::DictValue bad_child;
    bad_child.SetByDottedPath("frame.id", "no_execution_context");
    bad_child.SetByDottedPath("frame.loaderId", "no_execution_context_loader");
    client_ptr->AddExtraChildFrame(std::move(bad_child));
    EXPECT_FALSE(view.CallUserSyncScript("no_execution_context", "some_code",
                                         base::ListValue(),
                                         base::TimeDelta::Max(), &result)
                     .IsOk());
    client_ptr->ClearExtraChildFrames();
  }
  result.reset();
  {
    // Test self-check: make sure that one shot frames work correctly
    base::DictValue another_good_child;
    another_good_child.SetByDottedPath("frame.id", "bad");
    another_good_child.SetByDottedPath("frame.loaderId", "bad_loader");
    client_ptr->AddExtraChildFrame(std::move(another_good_child));
    EXPECT_TRUE(
        StatusOk(view.CallUserSyncScript("bad", "some_code", base::ListValue(),
                                         base::TimeDelta::Max(), &result)));
    client_ptr->ClearExtraChildFrames();
  }
}

TEST(GetFedCmTracker, OK) {
  std::unique_ptr<FakeDevToolsClient> client_uptr =
      std::make_unique<FakeDevToolsClient>();
  FakeDevToolsClient* client_ptr = client_uptr.get();
  BrowserInfo browser_info;
  WebViewImpl view(client_ptr->GetId(), true, nullptr, nullptr, &browser_info,
                   std::move(client_uptr), std::nullopt,
                   PageLoadStrategy::kEager, true);
  FedCmTracker* tracker = nullptr;
  Status status = view.GetFedCmTracker(&tracker);
  EXPECT_TRUE(StatusOk(status));
  EXPECT_NE(nullptr, tracker);
}

class CallUserSyncScriptArgs
    : public testing::TestWithParam<std::pair<std::string, bool>> {
 public:
  void SetUp() override {
    std::unique_ptr<FakeDevToolsClient> client_uptr =
        std::make_unique<FakeDevToolsClient>("root");
    client_ptr = client_uptr.get();
    view = std::make_unique<WebViewImpl>(
        "root", IsW3C(), nullptr, nullptr, &browser_info,
        std::move(client_uptr), std::nullopt, PageLoadStrategy::kEager, true);
    view->GetFrameTracker()->SetContextIdForFrame("root", "irrelevant");
    view->GetFrameTracker()->SetContextIdForFrame("good", "irrelevant");
    view->GetFrameTracker()->SetContextIdForFrame("bad", "irrelevant");
  }

  void TearDown() override {
    client_ptr = nullptr;
    view.reset();
  }

  bool IsW3C() { return GetParam().second; }

  std::string ElementKey() { return GetParam().first; }

  BrowserInfo browser_info;
  std::unique_ptr<WebViewImpl> view;
  raw_ptr<FakeDevToolsClient> client_ptr;
};

TEST_P(CallUserSyncScriptArgs, Root) {
  // Expecting success as the frame and loader_id match each other.
  base::ListValue args;
  base::DictValue ref;
  ref.Set(ElementKey(), ElementReference("root", "root_loader", 99));
  args.Append(std::move(ref));
  std::unique_ptr<base::Value> result;
  EXPECT_TRUE(StatusOk(view->CallUserSyncScript(
      "root", "some_code", std::move(args), base::TimeDelta::Max(), &result)));
}

TEST_P(CallUserSyncScriptArgs, GoodChild) {
  // Expecting success as the frame and loader_id match each other.
  base::ListValue args;
  base::DictValue ref;
  ref.Set(ElementKey(), ElementReference("good", "good_loader", 99));
  args.Append(std::move(ref));
  std::unique_ptr<base::Value> result;
  EXPECT_TRUE(StatusOk(view->CallUserSyncScript(
      "good", "some_code", std::move(args), base::TimeDelta::Max(), &result)));
}

TEST_P(CallUserSyncScriptArgs, DeepElement) {
  std::string element_id = ElementReference("good", "good_loader", 99);
  base::DictValue ref;
  ref.Set(ElementKey(), element_id);
  base::ListValue list;
  list.Append(1);
  list.Append(std::move(ref));
  list.Append("xyz");
  base::DictValue arg;
  arg.SetByDottedPath("uno.a", "b");
  arg.SetByDottedPath("uno.dos", std::move(list));
  arg.SetByDottedPath("dos.b", 7.7);
  base::ListValue nodes;
  base::ListValue args;
  args.Append(std::move(arg));
  std::unique_ptr<base::Value> result;
  client_ptr->SetElementKey(ElementKey());
  client_ptr->SetLoaderId("good_loader");
  EXPECT_TRUE(
      StatusOk(view->CallUserSyncScript("good", "return nodes", std::move(args),
                                        base::TimeDelta::Max(), &result)));

  ASSERT_TRUE(result->is_list());
  ASSERT_EQ(result->GetList().size(), size_t(1));
  base::DictValue* received_ref = result->GetList()[0].GetIfDict();
  ASSERT_NE(received_ref, nullptr);
  std::string* maybe_backend_node_id = received_ref->FindString(ElementKey());
  EXPECT_THAT(maybe_backend_node_id, Pointee(Eq(element_id)));
}

TEST_P(CallUserSyncScriptArgs, FrameAndLoaderMismatch) {
  base::ListValue args;
  base::DictValue ref;
  ref.Set(ElementKey(), ElementReference("root", "root_loader", 99));
  args.Append(std::move(ref));
  std::unique_ptr<base::Value> result;
  const int expected_error =
      ElementKey() == kShadowRootKey ? kNoSuchShadowRoot : kNoSuchElement;
  EXPECT_EQ(expected_error,
            view->CallUserSyncScript("good", "some_code", std::move(args),
                                     base::TimeDelta::Max(), &result)
                .code());
}

TEST_P(CallUserSyncScriptArgs, NoSuchFrame) {
  base::ListValue args;
  base::DictValue ref;
  ref.Set(ElementKey(), ElementReference("unknown", "root_loader", 99));
  args.Append(std::move(ref));
  std::unique_ptr<base::Value> result;
  const int expected_error =
      ElementKey() == kShadowRootKey ? kNoSuchShadowRoot : kNoSuchElement;
  EXPECT_EQ(expected_error,
            view->CallUserSyncScript("root", "some_code", std::move(args),
                                     base::TimeDelta::Max(), &result)
                .code());
}

TEST_P(CallUserSyncScriptArgs, NoSuchLoader) {
  base::ListValue args;
  base::DictValue ref;
  ref.Set(ElementKey(), ElementReference("root", "bad_loader", 99));
  args.Append(std::move(ref));
  std::unique_ptr<base::Value> result;
  const int expected_error = ElementKey() == kShadowRootKey
                                 ? kDetachedShadowRoot
                                 : kStaleElementReference;
  EXPECT_EQ(expected_error,
            view->CallUserSyncScript("root", "some_code", std::move(args),
                                     base::TimeDelta::Max(), &result)
                .code());
}

TEST_P(CallUserSyncScriptArgs, NoSuchBackendNodeId) {
  base::ListValue args;
  base::DictValue ref;
  ref.Set(ElementKey(),
          ElementReference("good", "good_loader", kNonExistingBackendNodeId));
  args.Append(std::move(ref));
  std::unique_ptr<base::Value> result;
  const int expected_error = ElementKey() == kShadowRootKey
                                 ? kDetachedShadowRoot
                                 : kStaleElementReference;
  EXPECT_EQ(expected_error,
            view->CallUserSyncScript("good", "some_code", std::move(args),
                                     base::TimeDelta::Max(), &result)
                .code());
}

TEST_P(CallUserSyncScriptArgs, MalformedReference) {
  std::vector<std::string> components = {"f", "good", "d",      "good_loader",
                                         "e", "99",   "trailer"};
  std::string ref_prefix;
  std::vector<std::string> bad_refs;
  for (size_t k = 0; k < components.size(); ++k) {
    ref_prefix += components[k];
    if (k != 5) {
      // exclude the only good reference
      bad_refs.push_back(ref_prefix);
    }
    ref_prefix += ".";
    bad_refs.push_back(ref_prefix);
  }
  for (const std::string& ref_str : bad_refs) {
    base::ListValue args;
    base::DictValue ref;
    ref.Set(ElementKey(), ref_str);
    args.Append(std::move(ref));
    std::unique_ptr<base::Value> result;
    EXPECT_FALSE(view->CallUserSyncScript("good", "some_code", std::move(args),
                                          base::TimeDelta::Max(), &result)
                     .IsOk());
  }
}

TEST_P(CallUserSyncScriptArgs, NoBackendNodeId) {
  base::ListValue args;
  base::DictValue ref;
  ref.Set(ElementKey(), ElementReference("good", "good_loader", "xx"));
  args.Append(std::move(ref));
  std::unique_ptr<base::Value> result;
  EXPECT_FALSE(view->CallUserSyncScript("good", "some_code", std::move(args),
                                        base::TimeDelta::Max(), &result)
                   .IsOk());
}

INSTANTIATE_TEST_SUITE_P(References,
                         CallUserSyncScriptArgs,
                         ::testing::Values(std::make_pair(kElementKeyW3C, true),
                                           std::make_pair(kShadowRootKey, true),
                                           std::make_pair(kElementKey, false),
                                           std::make_pair(kShadowRootKey,
                                                          false)));

TEST(CallUserSyncScript, WeakReference) {
  base::DictValue node = CreateNode(557, "root_loader", 13);
  base::DictValue weak_ref = CreateWeakNodeReference(13);
  base::DictValue dict;
  base::ListValue placeholder_list;
  placeholder_list.Append(CreateElementPlaceholder(0));
  placeholder_list.Append(CreateElementPlaceholder(1));
  dict.Set("value", WrapToJson(base::Value(std::move(placeholder_list)), 0));
  base::ListValue serialized_list;
  serialized_list.Append(std::move(dict));
  serialized_list.Append(std::move(node));
  serialized_list.Append(std::move(weak_ref));
  base::DictValue response;
  response.SetByDottedPath("result.deepSerializedValue.value",
                           std::move(serialized_list));

  std::unique_ptr<FakeDevToolsClient> client_uptr =
      std::make_unique<FakeDevToolsClient>("root");
  client_uptr->SetResult(response);

  BrowserInfo browser_info;
  WebViewImpl view("root", true, nullptr, nullptr, &browser_info,
                   std::move(client_uptr), std::nullopt,
                   PageLoadStrategy::kEager, true);
  view.GetFrameTracker()->SetContextIdForFrame("root", "irrelevant");

  std::unique_ptr<base::Value> result;
  EXPECT_TRUE(
      StatusOk(view.CallUserSyncScript("root", "some_code", base::ListValue(),
                                       base::TimeDelta::Max(), &result)));

  ASSERT_TRUE(result->is_list());
  const base::ListValue& result_list = result->GetList();
  ASSERT_EQ(2u, result_list.size());
  ASSERT_TRUE(result_list[0].is_dict());
  EXPECT_THAT(result_list[0].GetDict().FindString(kElementKeyW3C),
              Pointee(Eq(ElementReference("root", "root_loader", 557))));
  ASSERT_TRUE(result_list[1].is_dict());
  EXPECT_THAT(result_list[1].GetDict().FindString(kElementKeyW3C),
              Pointee(Eq(ElementReference("root", "root_loader", 557))));
}

TEST(CallUserSyncScript, WeakReferenceOrderInsensitive) {
  base::DictValue node = CreateNode(557, "root_loader", 13);
  base::DictValue weak_ref = CreateWeakNodeReference(13);
  base::DictValue dict;
  base::ListValue placeholder_list;
  placeholder_list.Append(CreateElementPlaceholder(0));
  placeholder_list.Append(CreateElementPlaceholder(1));
  dict.Set("value", WrapToJson(base::Value(std::move(placeholder_list)), 0));
  base::ListValue serialized_list;
  serialized_list.Append(std::move(dict));
  serialized_list.Append(std::move(weak_ref));
  serialized_list.Append(std::move(node));
  base::DictValue response;
  response.SetByDottedPath("result.deepSerializedValue.value",
                           std::move(serialized_list));

  std::unique_ptr<FakeDevToolsClient> client_uptr =
      std::make_unique<FakeDevToolsClient>("root");
  client_uptr->SetResult(response);

  BrowserInfo browser_info;
  WebViewImpl view("root", true, nullptr, nullptr, &browser_info,
                   std::move(client_uptr), std::nullopt,
                   PageLoadStrategy::kEager, true);
  view.GetFrameTracker()->SetContextIdForFrame("root", "irrelevant");

  std::unique_ptr<base::Value> result;
  EXPECT_TRUE(
      StatusOk(view.CallUserSyncScript("root", "some_code", base::ListValue(),
                                       base::TimeDelta::Max(), &result)));

  ASSERT_TRUE(result->is_list());
  const base::ListValue& result_list = result->GetList();
  ASSERT_EQ(2u, result_list.size());
  ASSERT_TRUE(result_list[0].is_dict());
  EXPECT_THAT(result_list[0].GetDict().FindString(kElementKeyW3C),
              Pointee(Eq(ElementReference("root", "root_loader", 557))));
  ASSERT_TRUE(result_list[1].is_dict());
  EXPECT_THAT(result_list[1].GetDict().FindString(kElementKeyW3C),
              Pointee(Eq(ElementReference("root", "root_loader", 557))));
}

TEST(CallUserSyncScript, WeakReferenceNotResolved) {
  base::DictValue weak_ref = CreateWeakNodeReference(13);
  base::DictValue dict;
  base::ListValue placeholder_list;
  placeholder_list.Append(CreateElementPlaceholder(0));
  dict.Set("value", WrapToJson(base::Value(std::move(placeholder_list)), 0));
  base::ListValue serialized_list;
  serialized_list.Append(std::move(dict));
  serialized_list.Append(std::move(weak_ref));
  base::DictValue response;
  response.SetByDottedPath("result.deepSerializedValue.value",
                           std::move(serialized_list));

  std::unique_ptr<FakeDevToolsClient> client_uptr =
      std::make_unique<FakeDevToolsClient>("root");
  client_uptr->SetResult(response);

  BrowserInfo browser_info;
  WebViewImpl view("root", true, nullptr, nullptr, &browser_info,
                   std::move(client_uptr), std::nullopt,
                   PageLoadStrategy::kEager, true);
  view.GetFrameTracker()->SetContextIdForFrame("root", "irrelevant");

  std::unique_ptr<base::Value> result;
  Status status = view.CallUserSyncScript(
      "root", "some_code", base::ListValue(), base::TimeDelta::Max(), &result);
  EXPECT_TRUE(status.IsError());
}

namespace {

bool ReturnError(int code,
                 const std::string& message,
                 int cmd_id,
                 const base::DictValue& params,
                 base::DictValue& response) {
  response.Set("id", cmd_id);
  base::DictValue error;
  error.Set("code", code);
  error.Set("message", message);
  response.Set("error", std::move(error));
  return true;
}

}  // namespace

class WaitForPendingNavigations : public testing::TestWithParam<std::string> {
 public:
  const std::string& Message() { return GetParam(); }
};

TEST_P(WaitForPendingNavigations, NavigationDetection) {
  std::unique_ptr<StubSyncWebSocket> socket_uptr =
      std::make_unique<StubSyncWebSocket>();
  StubSyncWebSocket* socket = socket_uptr.get();
  std::unique_ptr<DevToolsClientImpl> client_uptr =
      std::make_unique<DevToolsClientImpl>("", "");
  DevToolsClientImpl* client_ptr = client_uptr.get();
  BrowserInfo browser_info;
  WebViewImpl view(client_ptr->GetId(), true, nullptr, nullptr, &browser_info,
                   std::move(client_uptr), std::nullopt,
                   PageLoadStrategy::kNormal, true);
  EXPECT_TRUE(socket->Connect(kDefaultUrl));
  EXPECT_TRUE(StatusOk(client_ptr->SetSocket(std::move(socket_uptr))));

  Timeout timeout{base::Milliseconds(100)};
  // Pretend waiting for new responses after 3 handled commands.
  socket->SetResponseLimit(3);
  socket->AddCommandHandler(
      "Runtime.evaluate", base::BindRepeating(&ReturnError, -32000, Message()));
  Status status = view.WaitForPendingNavigations("", timeout, false);
  EXPECT_EQ(kTimeout, status.code());
}

INSTANTIATE_TEST_SUITE_P(
    Timeout,
    WaitForPendingNavigations,
    ::testing::Values("uniqueContextId not found",
                      "Cannot find default execution context",
                      "Cannot find context with specified id",
                      "Execution context was destroyed.",
                      "Inspected target navigated or closed"));

// The top frame is briefly absent from the frame tracker while its execution
// context is swapped mid-navigation; it must not be treated as destroyed.
TEST(NavigationPending, TopFrameStaysPendingWhenContextCleared) {
  std::unique_ptr<StubSyncWebSocket> socket_uptr =
      std::make_unique<StubSyncWebSocket>();
  StubSyncWebSocket* socket = socket_uptr.get();
  std::unique_ptr<DevToolsClientImpl> client_uptr =
      std::make_unique<DevToolsClientImpl>("root", "");
  DevToolsClientImpl* client_ptr = client_uptr.get();
  BrowserInfo browser_info;
  WebViewImpl view(client_ptr->GetId(), true, nullptr, nullptr, &browser_info,
                   std::move(client_uptr), std::nullopt,
                   PageLoadStrategy::kNormal, true);
  EXPECT_TRUE(socket->Connect(kDefaultUrl));
  EXPECT_TRUE(StatusOk(client_ptr->SetSocket(std::move(socket_uptr))));

  // "root" (the top frame) is intentionally left unregistered.
  Timeout timeout{base::Milliseconds(100)};
  socket->SetResponseLimit(3);
  socket->AddCommandHandler(
      "Runtime.evaluate",
      base::BindRepeating(&ReturnError, -32000,
                          std::string("Execution context was destroyed.")));
  // Empty frame id resolves to the top frame, so the call keeps waiting.
  Status status = view.WaitForPendingNavigations("", timeout, false);
  EXPECT_EQ(kTimeout, status.code());
}

TEST(NavigationPending, UnknownSubframeDoesNotStayPending) {
  std::unique_ptr<StubSyncWebSocket> socket_uptr =
      std::make_unique<StubSyncWebSocket>();
  StubSyncWebSocket* socket = socket_uptr.get();
  std::unique_ptr<DevToolsClientImpl> client_uptr =
      std::make_unique<DevToolsClientImpl>("root", "");
  DevToolsClientImpl* client_ptr = client_uptr.get();
  BrowserInfo browser_info;
  WebViewImpl view(client_ptr->GetId(), true, nullptr, nullptr, &browser_info,
                   std::move(client_uptr), std::nullopt,
                   PageLoadStrategy::kNormal, true);
  EXPECT_TRUE(socket->Connect(kDefaultUrl));
  EXPECT_TRUE(StatusOk(client_ptr->SetSocket(std::move(socket_uptr))));

  // An unregistered subframe has been destroyed, so the wait completes.
  Status status = view.WaitForPendingNavigations(
      "child", Timeout(base::Milliseconds(100)), false);
  EXPECT_EQ(kOk, status.code());
}

namespace {

#if defined(MEMORY_SANITIZER)
base::TimeDelta kErrorWaitDuration = base::Seconds(100);
#elif defined(NDEBUG)
base::TimeDelta kErrorWaitDuration = base::Seconds(3);
#else
base::TimeDelta kErrorWaitDuration = base::Seconds(100);
#endif

class BidiDevToolsClient : public StubDevToolsClient {
 public:
  explicit BidiDevToolsClient(const std::string& id) : StubDevToolsClient(id) {}

  Status PostBidiCommand(base::DictValue command) override {
    base::Value* id = command.Find("id");
    EXPECT_NE(nullptr, id);
    if (id == nullptr) {
      return Status{kTestError,
                    "[BidiDevToolsClient], no 'id' in the BiDi command"};
    }
    std::string* method = command.FindString("method");
    EXPECT_NE(nullptr, method);
    if (method == nullptr) {
      return Status{kTestError,
                    "[BidiDevToolsClient], no 'method' in the BiDi command"};
    }
    base::DictValue* params = command.FindDict("param");
    EXPECT_NE(nullptr, params);
    if (params == nullptr) {
      return Status{kTestError,
                    "[BidiDevToolsClient], no 'params' in the BiDi command"};
    }

    std::string* channel = command.FindString("goog:channel");

    base::DictValue result;
    std::optional<int> ping = params->FindInt("ping");
    if (ping) {
      result.Set("pong", *ping);
    } else {
      result.Set("param", 1);
    }

    base::DictValue payload;
    payload.Set("id", std::move(*id));
    payload.Set("result", std::move(result));
    if (channel != nullptr) {
      payload.Set("goog:channel", std::move(*channel));
    }

    base::DictValue event_params;
    event_params.Set("name", "sendBidiResponse");
    event_params.Set("payload", std::move(payload));

    for (DevToolsEventListener* listener : listeners_) {
      listener->OnEvent(this, "Runtime.bindingCalled", event_params);
    }

    return Status{kOk};
  }

  Status HandleEventsUntil(const ConditionalFunc& conditional_func,
                           const Timeout& timeout) override {
    bool is_condition_met = false;
    Status status{kOk};
    do {
      status = conditional_func.Run(&is_condition_met);
    } while (status.IsOk() && !is_condition_met && !timeout.IsExpired());
    if (!is_condition_met && status.IsOk()) {
      return Status{kTimeout, "timed out by BidiDevToolsClient"};
    }
    return status;
  }

  int EventListenerCount() const { return static_cast<int>(listeners_.size()); }
};

}  // namespace

TEST(SendBidiCommandTest, Success) {
  std::unique_ptr<BidiDevToolsClient> client_uptr =
      std::make_unique<BidiDevToolsClient>("id");
  BidiDevToolsClient* client_ptr = client_uptr.get();
  BrowserInfo browser_info;
  WebViewImpl view("root", true, nullptr, nullptr, &browser_info,
                   std::move(client_uptr), std::nullopt,
                   PageLoadStrategy::kEager, true);

  base::DictValue param;
  param.Set("ping", 123);

  base::DictValue command;
  command.Set("id", 1);
  command.Set("goog:channel", "/test");
  command.Set("method", "some");
  command.Set("param", std::move(param));

  Timeout timeout{base::Seconds(1)};
  base::DictValue response;
  const int initial_listener_count = client_ptr->EventListenerCount();
  EXPECT_TRUE(
      StatusOk(view.SendBidiCommand(std::move(command), timeout, response)));
  EXPECT_THAT(response.FindIntByDottedPath("result.pong"), Optional(Eq(123)));
  EXPECT_EQ(initial_listener_count, client_ptr->EventListenerCount());
}

TEST(SendBidiCommandTest, MaxJsUintId) {
  // This test verifies that non-int32 ids are supported by the method.
  std::unique_ptr<BidiDevToolsClient> client_uptr =
      std::make_unique<BidiDevToolsClient>("id");
  BidiDevToolsClient* client_ptr = client_uptr.get();
  BrowserInfo browser_info;
  WebViewImpl view("root", true, nullptr, nullptr, &browser_info,
                   std::move(client_uptr), std::nullopt,
                   PageLoadStrategy::kEager, true);

  base::DictValue param;
  param.Set("ping", 123);

  base::DictValue command;
  command.Set("id", 9007199254740991.0);
  command.Set("goog:channel", "/test");
  command.Set("method", "some");
  command.Set("param", std::move(param));

  Timeout timeout{base::Seconds(1)};
  base::DictValue response;
  const int initial_listener_count = client_ptr->EventListenerCount();
  EXPECT_TRUE(
      StatusOk(view.SendBidiCommand(std::move(command), timeout, response)));
  EXPECT_THAT(response.FindIntByDottedPath("result.pong"), Optional(Eq(123)));
  EXPECT_EQ(initial_listener_count, client_ptr->EventListenerCount());
}

TEST(SendBidiCommandTest, NoId) {
  // This test verifies that the method won't loop forever or until the time is
  // out waiting for the response if the command id is missing.
  std::unique_ptr<BidiDevToolsClient> client_uptr =
      std::make_unique<BidiDevToolsClient>("id");
  BidiDevToolsClient* client_ptr = client_uptr.get();
  BrowserInfo browser_info;
  WebViewImpl view("root", true, nullptr, nullptr, &browser_info,
                   std::move(client_uptr), std::nullopt,
                   PageLoadStrategy::kEager, true);

  base::DictValue param;
  param.Set("ping", 123);

  base::DictValue command;
  command.Set("goog:channel", "/test");
  command.Set("method", "some");
  command.Set("param", std::move(param));

  Timeout timeout{kErrorWaitDuration};
  base::DictValue response;
  const int initial_listener_count = client_ptr->EventListenerCount();
  EXPECT_TRUE(StatusCodeIs<kUnknownError>(
      view.SendBidiCommand(std::move(command), timeout, response)));
  EXPECT_EQ(initial_listener_count, client_ptr->EventListenerCount());
}

class SendBidiCommandBadChannelTest
    : public testing::TestWithParam<std::optional<std::string>> {
 public:
  const std::optional<std::string>& Channel() { return GetParam(); }
};

TEST_P(SendBidiCommandBadChannelTest, BadChannel) {
  // This test checks that the command responds with kUnknownError to the
  // violation of the precondition that "goog:channel" must be set.
  std::unique_ptr<BidiDevToolsClient> client_uptr =
      std::make_unique<BidiDevToolsClient>("id");
  BidiDevToolsClient* client_ptr = client_uptr.get();
  BrowserInfo browser_info;
  WebViewImpl view("root", true, nullptr, nullptr, &browser_info,
                   std::move(client_uptr), std::nullopt,
                   PageLoadStrategy::kEager, true);

  base::DictValue param;
  param.Set("ping", 123);

  base::DictValue command;
  command.Set("id", 1);
  command.Set("method", "some");
  command.Set("param", std::move(param));
  if (Channel().has_value()) {
    command.Set("goog:channel", *Channel());
  }

  Timeout timeout{kErrorWaitDuration};
  base::DictValue response;
  const int initial_listener_count = client_ptr->EventListenerCount();
  Status status = view.SendBidiCommand(std::move(command), timeout, response);
  EXPECT_TRUE(StatusCodeIs<kUnknownError>(status));
  EXPECT_THAT(status.message(),
              ::testing::ContainsRegex("non-empty string 'goog:channel'"));
  EXPECT_EQ(initial_listener_count, client_ptr->EventListenerCount());
}

INSTANTIATE_TEST_SUITE_P(BadChannels,
                         SendBidiCommandBadChannelTest,
                         ::testing::Values(std::nullopt,
                                           "",
                                           "no-leading-slash"));

class SendBidiCommandSpecialChannelTest
    : public testing::TestWithParam<std::string> {
 public:
  const std::string& Channel() { return GetParam(); }
};

TEST_P(SendBidiCommandSpecialChannelTest, ChannelValues) {
  // This test verifies that any well formed channel string is supported
  std::unique_ptr<BidiDevToolsClient> client_uptr =
      std::make_unique<BidiDevToolsClient>("id");
  BidiDevToolsClient* client_ptr = client_uptr.get();
  BrowserInfo browser_info;
  WebViewImpl view("root", true, nullptr, nullptr, &browser_info,
                   std::move(client_uptr), std::nullopt,
                   PageLoadStrategy::kEager, true);

  base::DictValue param;
  param.Set("ping", 123);

  base::DictValue command;
  command.Set("id", 1);
  command.Set("goog:channel", Channel());
  command.Set("method", "some");
  command.Set("param", std::move(param));

  Timeout timeout{base::Seconds(1)};
  base::DictValue response;
  const int initial_listener_count = client_ptr->EventListenerCount();
  EXPECT_TRUE(
      StatusOk(view.SendBidiCommand(std::move(command), timeout, response)));
  EXPECT_THAT(response.FindIntByDottedPath("result.pong"), Optional(Eq(123)));
  EXPECT_EQ(initial_listener_count, client_ptr->EventListenerCount());
}

INSTANTIATE_TEST_SUITE_P(
    Channels,
    SendBidiCommandSpecialChannelTest,
    ::testing::Values(DevToolsClientImpl::kBidiChannelSuffix,
                      DevToolsClientImpl::kCdpTunnelChannel));

namespace {

class NeverReturningBidiDevToolsClient : public BidiDevToolsClient {
 public:
  explicit NeverReturningBidiDevToolsClient(const std::string& id)
      : BidiDevToolsClient(id) {}

  Status PostBidiCommand(base::DictValue command) override {
    return Status{kOk};
  }
};

}  // namespace

TEST(SendBidiCommandTest, NoResponse) {
  std::unique_ptr<NeverReturningBidiDevToolsClient> client_uptr =
      std::make_unique<NeverReturningBidiDevToolsClient>("id");
  NeverReturningBidiDevToolsClient* client_ptr = client_uptr.get();
  BrowserInfo browser_info;
  WebViewImpl view("root", true, nullptr, nullptr, &browser_info,
                   std::move(client_uptr), std::nullopt,
                   PageLoadStrategy::kEager, true);

  base::DictValue param;
  param.Set("ping", 123);

  base::DictValue command;
  command.Set("id", 1);
  command.Set("goog:channel", "/test");
  command.Set("method", "some");
  command.Set("param", std::move(param));

  Timeout timeout{base::Milliseconds(10)};
  base::DictValue response;
  const int initial_listener_count = client_ptr->EventListenerCount();
  EXPECT_TRUE(StatusCodeIs<kTimeout>(
      view.SendBidiCommand(std::move(command), timeout, response)));
  EXPECT_EQ(initial_listener_count, client_ptr->EventListenerCount());
}
