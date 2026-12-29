// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/android/java/gin_java_method_invocation_helper.h"

#include <stddef.h>

#include <memory>
#include <utility>

#include "base/test/task_environment.h"
#include "base/values.h"
#include "content/browser/android/java/gin_java_script_to_java_types_coercion.h"
#include "content/common/android/gin_java_bridge_value.h"
#include "mojo/public/cpp/test_support/fake_message_dispatch_context.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/jni_zero/jni_zero.h"

namespace content {

namespace {

class NullObjectDelegate
    : public GinJavaMethodInvocationHelper::ObjectDelegate {
 public:
  NullObjectDelegate() = default;

  NullObjectDelegate(const NullObjectDelegate&) = delete;
  NullObjectDelegate& operator=(const NullObjectDelegate&) = delete;

  ~NullObjectDelegate() override = default;

  jni_zero::ScopedJavaLocalRef<jobject> GetLocalRef(JNIEnv* env) override {
    return jni_zero::ScopedJavaLocalRef<jobject>();
  }

  jni_zero::ScopedJavaLocalRef<jclass> GetLocalClassRef(JNIEnv* env) override {
    return jni_zero::ScopedJavaLocalRef<jclass>();
  }

  const JavaMethod* FindMethod(const std::string& method_name,
                               size_t num_parameters) override {
    return nullptr;
  }

  bool IsObjectGetClassMethod(const JavaMethod* method) override {
    return false;
  }

  const jni_zero::JavaRef<jclass>& GetSafeAnnotationClass() override {
    return safe_annotation_class_;
  }

 private:
  jni_zero::ScopedJavaGlobalRef<jclass> safe_annotation_class_;
};

class NullDispatcherDelegate
    : public GinJavaMethodInvocationHelper::DispatcherDelegate {
 public:
  NullDispatcherDelegate() = default;

  NullDispatcherDelegate(const NullDispatcherDelegate&) = delete;
  NullDispatcherDelegate& operator=(const NullDispatcherDelegate&) = delete;

  ~NullDispatcherDelegate() override = default;

  jni_zero::ScopedJavaGlobalWeakRef<jobject> GetObjectWeakRef(
      GinJavaBoundObject::ObjectID object_id) override {
    return jni_zero::ScopedJavaGlobalWeakRef<jobject>();
  }
};

}  // namespace

class GinJavaMethodInvocationHelperTest : public testing::Test {
 private:
  base::test::SingleThreadTaskEnvironment task_environment_;
};

namespace {

class CountingDispatcherDelegate
    : public GinJavaMethodInvocationHelper::DispatcherDelegate {
 public:
  CountingDispatcherDelegate() = default;

  CountingDispatcherDelegate(const CountingDispatcherDelegate&) = delete;
  CountingDispatcherDelegate& operator=(const CountingDispatcherDelegate&) =
      delete;

  ~CountingDispatcherDelegate() override = default;

  jni_zero::ScopedJavaGlobalWeakRef<jobject> GetObjectWeakRef(
      GinJavaBoundObject::ObjectID object_id) override {
    counters_[object_id]++;
    return jni_zero::ScopedJavaGlobalWeakRef<jobject>();
  }

  void AssertInvocationsCount(GinJavaBoundObject::ObjectID begin_object_id,
                              GinJavaBoundObject::ObjectID end_object_id) {
    EXPECT_EQ(end_object_id - begin_object_id,
              static_cast<int>(counters_.size()));
    for (GinJavaBoundObject::ObjectID i = begin_object_id;
         i < end_object_id; ++i) {
      EXPECT_LT(0, counters_[i]) << "ObjectID: " << i;
    }
  }

 private:
  typedef std::map<GinJavaBoundObject::ObjectID, int> Counters;
  Counters counters_;
};

}  // namespace

TEST_F(GinJavaMethodInvocationHelperTest, RetrievalOfObjectsNoObjects) {
  base::ListValue no_objects;
  for (int i = 0; i < 10; ++i) {
    no_objects.Append(i);
  }

  auto helper = base::MakeRefCounted<GinJavaMethodInvocationHelper>(
      std::make_unique<NullObjectDelegate>(), "foo", no_objects);
  CountingDispatcherDelegate counter;
  helper->Init(&counter);
  counter.AssertInvocationsCount(0, 0);
}

TEST_F(GinJavaMethodInvocationHelperTest, RetrievalOfObjectsHaveObjects) {
  base::ListValue objects;
  objects.Append(100);
  objects.Append(base::Value::FromUniquePtrValue(
      GinJavaBridgeValue::CreateObjectIDValue(1)));
  base::ListValue sub_list;
  sub_list.Append(200);
  sub_list.Append(base::Value::FromUniquePtrValue(
      GinJavaBridgeValue::CreateObjectIDValue(2)));
  objects.Append(std::move(sub_list));
  base::DictValue sub_dict;
  sub_dict.Set("1", 300);
  sub_dict.Set("2", base::Value::FromUniquePtrValue(
                        GinJavaBridgeValue::CreateObjectIDValue(3)));
  objects.Append(std::move(sub_dict));
  base::ListValue sub_list_with_dict;
  base::DictValue sub_sub_dict;
  sub_sub_dict.Set("1", base::Value::FromUniquePtrValue(
                            GinJavaBridgeValue::CreateObjectIDValue(4)));
  sub_list_with_dict.Append(std::move(sub_sub_dict));
  objects.Append(std::move(sub_list_with_dict));
  base::DictValue sub_dict_with_list;
  base::ListValue sub_sub_list;
  sub_sub_list.Append(base::Value::FromUniquePtrValue(
      GinJavaBridgeValue::CreateObjectIDValue(5)));
  sub_dict_with_list.Set("1", std::move(sub_sub_list));
  objects.Append(std::move(sub_dict_with_list));

  auto helper = base::MakeRefCounted<GinJavaMethodInvocationHelper>(
      std::make_unique<NullObjectDelegate>(), "foo", objects);
  CountingDispatcherDelegate counter;
  helper->Init(&counter);
  counter.AssertInvocationsCount(1, 6);
}

namespace {

class ObjectIsGoneObjectDelegate : public NullObjectDelegate {
 public:
  ObjectIsGoneObjectDelegate() :
      get_local_ref_called_(false) {
    // We need a Java Method object to create a valid JavaMethod instance.
    JNIEnv* env = jni_zero::AttachCurrentThread();
    jni_zero::ScopedJavaLocalRef<jclass> clazz(
        jni_zero::GetClass(env, "java/lang/Object"));
    jmethodID method_id =
        jni_zero::MethodID::Get<jni_zero::MethodID::TYPE_INSTANCE>(
            env, clazz.obj(), "hashCode", "()I");
    EXPECT_TRUE(method_id);
    jni_zero::ScopedJavaLocalRef<JMethod> method_obj = jni_zero::AdoptRef(
        env, env->ToReflectedMethod(clazz.obj(), method_id, false));
    EXPECT_TRUE(method_obj.obj());
    method_ = std::make_unique<JavaMethod>(method_obj);
  }

  ObjectIsGoneObjectDelegate(const ObjectIsGoneObjectDelegate&) = delete;
  ObjectIsGoneObjectDelegate& operator=(const ObjectIsGoneObjectDelegate&) =
      delete;

  ~ObjectIsGoneObjectDelegate() override = default;

  jni_zero::ScopedJavaLocalRef<jobject> GetLocalRef(JNIEnv* env) override {
    get_local_ref_called_ = true;
    return NullObjectDelegate::GetLocalRef(env);
  }

  const JavaMethod* FindMethod(const std::string& method_name,
                               size_t num_parameters) override {
    return method_.get();
  }

  bool get_local_ref_called() { return get_local_ref_called_; }

  const std::string& get_method_name() { return method_->name(); }

 protected:
  std::unique_ptr<JavaMethod> method_;
  bool get_local_ref_called_;
};

}  // namespace

TEST_F(GinJavaMethodInvocationHelperTest, HandleObjectIsGone) {
  base::ListValue no_objects;
  auto object_delegate_unique = std::make_unique<ObjectIsGoneObjectDelegate>();
  ObjectIsGoneObjectDelegate* object_delegate = object_delegate_unique.get();
  auto helper = base::MakeRefCounted<GinJavaMethodInvocationHelper>(
      std::move(object_delegate_unique), object_delegate->get_method_name(),
      no_objects);
  NullDispatcherDelegate dispatcher;
  helper->Init(&dispatcher);
  EXPECT_FALSE(object_delegate->get_local_ref_called());
  EXPECT_EQ(mojom::GinJavaBridgeError::kGinJavaBridgeNoError,
            helper->GetInvocationError());
  helper->Invoke();
  EXPECT_TRUE(object_delegate->get_local_ref_called());
  EXPECT_TRUE(helper->HoldsPrimitiveResult());
  EXPECT_TRUE(helper->GetPrimitiveResult().empty());
  EXPECT_EQ(mojom::GinJavaBridgeError::kGinJavaBridgeObjectIsGone,
            helper->GetInvocationError());
}

namespace {

class MethodNotFoundObjectDelegate : public NullObjectDelegate {
 public:
  MethodNotFoundObjectDelegate() : find_method_called_(false) {}

  MethodNotFoundObjectDelegate(const MethodNotFoundObjectDelegate&) = delete;
  MethodNotFoundObjectDelegate& operator=(const MethodNotFoundObjectDelegate&) =
      delete;

  ~MethodNotFoundObjectDelegate() override = default;

  jni_zero::ScopedJavaLocalRef<jobject> GetLocalRef(JNIEnv* env) override {
    return jni_zero::AdoptRef(
        env, static_cast<jobject>(env->FindClass("java/lang/String")));
  }

  const JavaMethod* FindMethod(const std::string& method_name,
                               size_t num_parameters) override {
    find_method_called_ = true;
    return nullptr;
  }

  bool find_method_called() const { return find_method_called_; }

 protected:
  bool find_method_called_;
};

}  // namespace

TEST_F(GinJavaMethodInvocationHelperTest, HandleMethodNotFound) {
  base::ListValue no_objects;
  auto object_delegate_unique =
      std::make_unique<MethodNotFoundObjectDelegate>();
  MethodNotFoundObjectDelegate* object_delegate = object_delegate_unique.get();
  auto helper = base::MakeRefCounted<GinJavaMethodInvocationHelper>(
      std::move(object_delegate_unique), "foo", no_objects);
  NullDispatcherDelegate dispatcher;
  helper->Init(&dispatcher);
  EXPECT_FALSE(object_delegate->find_method_called());
  EXPECT_EQ(mojom::GinJavaBridgeError::kGinJavaBridgeNoError,
            helper->GetInvocationError());
  helper->Invoke();
  EXPECT_TRUE(object_delegate->find_method_called());
  EXPECT_TRUE(helper->HoldsPrimitiveResult());
  EXPECT_TRUE(helper->GetPrimitiveResult().empty());
  EXPECT_EQ(mojom::GinJavaBridgeError::kGinJavaBridgeMethodNotFound,
            helper->GetInvocationError());
}

namespace {

class GetClassObjectDelegate : public MethodNotFoundObjectDelegate {
 public:
  GetClassObjectDelegate() : get_class_called_(false) {}

  GetClassObjectDelegate(const GetClassObjectDelegate&) = delete;
  GetClassObjectDelegate& operator=(const GetClassObjectDelegate&) = delete;

  ~GetClassObjectDelegate() override = default;

  const JavaMethod* FindMethod(const std::string& method_name,
                               size_t num_parameters) override {
    find_method_called_ = true;
    return kFakeGetClass;
  }

  bool IsObjectGetClassMethod(const JavaMethod* method) override {
    get_class_called_ = true;
    return kFakeGetClass == method;
  }

  bool get_class_called() const { return get_class_called_; }

 private:
  static const JavaMethod* kFakeGetClass;
  bool get_class_called_;
};

// We don't expect GinJavaMethodInvocationHelper to actually invoke the
// method, since the point of the test is to verify whether calls to
// 'getClass' get blocked.
const JavaMethod* GetClassObjectDelegate::kFakeGetClass =
    (JavaMethod*)0xdeadbeef;

}  // namespace

TEST_F(GinJavaMethodInvocationHelperTest, HandleGetClassInvocation) {
  base::ListValue no_objects;
  auto object_delegate_unique = std::make_unique<GetClassObjectDelegate>();
  GetClassObjectDelegate* object_delegate = object_delegate_unique.get();
  auto helper = base::MakeRefCounted<GinJavaMethodInvocationHelper>(
      std::move(object_delegate_unique), "foo", no_objects);
  NullDispatcherDelegate dispatcher;
  helper->Init(&dispatcher);
  EXPECT_FALSE(object_delegate->find_method_called());
  EXPECT_FALSE(object_delegate->get_class_called());
  EXPECT_EQ(mojom::GinJavaBridgeError::kGinJavaBridgeNoError,
            helper->GetInvocationError());
  helper->Invoke();
  EXPECT_TRUE(object_delegate->find_method_called());
  EXPECT_TRUE(object_delegate->get_class_called());
  EXPECT_TRUE(helper->HoldsPrimitiveResult());
  EXPECT_TRUE(helper->GetPrimitiveResult().empty());
  EXPECT_EQ(
      mojom::GinJavaBridgeError::kGinJavaBridgeAccessToObjectGetClassIsBlocked,
      helper->GetInvocationError());
}

TEST_F(GinJavaMethodInvocationHelperTest, MalformedBinaryValueKillsRenderer) {
  // Create a malformed BinaryValue (only 4 bytes, header requires 12).
  std::vector<uint8_t> bad_data(4, 0);
  base::Value bad_value(bad_data);

  JNIEnv* env = jni_zero::AttachCurrentThread();
  JavaType target_type = JavaType::CreateFromBinaryName("java.lang.Object");
  ObjectRefs object_refs;
  mojom::GinJavaBridgeError error =
      mojom::GinJavaBridgeError::kGinJavaBridgeNoError;

  mojo::FakeMessageDispatchContext fake_dispatch_context;
  mojo::test::BadMessageObserver bad_message_observer;

  CoerceJavaScriptValueToJavaValue(env, bad_value, target_type, true,
                                   object_refs, &error);

  EXPECT_EQ("Malformed GinJavaBridgeValue",
            bad_message_observer.WaitForBadMessage());
}

}  // namespace content
