// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <sys/prctl.h>

#include <array>
#include <iterator>
#include <string>
#include <type_traits>
#include <vector>

#include "base/android/jni_string.h"
#include "base/compiler_specific.h"
#include "base/threading/simple_thread.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/jni_zero/jni_zero.h"
#include "third_party/jni_zero/system_jni/Integer_shared_jni.h"

#define EXPECT_SAME_OBJECT(a, b) EXPECT_TRUE((a).IsSameObject(env, b))

namespace base {
namespace android {

namespace {

using jni_zero::AttachCurrentThread;
using jni_zero::GetClass;
using jni_zero::JavaRef;
using jni_zero::MethodID;
using jni_zero::ScopedJavaGlobalRef;
using jni_zero::ScopedJavaLocalRef;

int g_local_refs = 0;
int g_global_refs = 0;

const JNINativeInterface* g_previous_functions;

jobject NewGlobalRef(JNIEnv* env, jobject obj) {
  ++g_global_refs;
  return g_previous_functions->NewGlobalRef(env, obj);
}

void DeleteGlobalRef(JNIEnv* env, jobject obj) {
  --g_global_refs;
  return g_previous_functions->DeleteGlobalRef(env, obj);
}

jobject NewLocalRef(JNIEnv* env, jobject obj) {
  ++g_local_refs;
  return g_previous_functions->NewLocalRef(env, obj);
}

void DeleteLocalRef(JNIEnv* env, jobject obj) {
  --g_local_refs;
  return g_previous_functions->DeleteLocalRef(env, obj);
}

class ScopedJavaRefTest : public testing::Test {
 protected:
  void SetUp() override {
    g_local_refs = 0;
    g_global_refs = 0;
    JNIEnv* env = AttachCurrentThread();
    g_previous_functions = env->functions;
    hooked_functions = *g_previous_functions;
    env->functions = &hooked_functions;
    // We inject our own functions in JNINativeInterface so we can keep track
    // of the reference counting ourselves.
    hooked_functions.NewGlobalRef = &NewGlobalRef;
    hooked_functions.DeleteGlobalRef = &DeleteGlobalRef;
    hooked_functions.NewLocalRef = &NewLocalRef;
    hooked_functions.DeleteLocalRef = &DeleteLocalRef;
  }

  void TearDown() override {
    JNIEnv* env = AttachCurrentThread();
    env->functions = g_previous_functions;
  }
  // From JellyBean release, the instance of this struct provided in JNIEnv is
  // read-only, so we deep copy it to allow individual functions to be hooked.
  JNINativeInterface hooked_functions;
};

// The main purpose of this is testing the various conversions compile.
TEST_F(ScopedJavaRefTest, Conversions) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jstring> str = ConvertUTF8ToJavaString(env, "string");
  ScopedJavaGlobalRef<jstring> global(str);

  // Contextual conversions to bool should be allowed.
  EXPECT_TRUE(str);
  EXPECT_FALSE(JavaRef<jobject>());

  // All the types should convert from nullptr, even JavaRef.
  {
    JavaRef<jstring> null_ref(nullptr);
    EXPECT_FALSE(null_ref);
    ScopedJavaLocalRef<jobject> null_local(nullptr);
    EXPECT_FALSE(null_local);
    ScopedJavaGlobalRef<jarray> null_global(nullptr);
    EXPECT_FALSE(null_global);
  }

  // Local and global refs should {copy,move}-{construct,assign}.
  // Moves should leave the source as null.
  {
    ScopedJavaLocalRef<jstring> str2(str);
    EXPECT_SAME_OBJECT(str2, str);
    ScopedJavaLocalRef<jstring> str3(std::move(str2));
    EXPECT_SAME_OBJECT(str3, str);
    EXPECT_FALSE(str2);
    ScopedJavaLocalRef<jstring> str4;
    str4 = str;
    EXPECT_SAME_OBJECT(str4, str);
    ScopedJavaLocalRef<jstring> str5;
    str5 = std::move(str4);
    EXPECT_SAME_OBJECT(str5, str);
    EXPECT_FALSE(str4);
  }
  {
    ScopedJavaGlobalRef<jstring> str2(global);
    EXPECT_SAME_OBJECT(str2, str);
    ScopedJavaGlobalRef<jstring> str3(std::move(str2));
    EXPECT_SAME_OBJECT(str3, str);
    EXPECT_FALSE(str2);
    ScopedJavaGlobalRef<jstring> str4;
    str4 = global;
    EXPECT_SAME_OBJECT(str4, str);
    ScopedJavaGlobalRef<jstring> str5;
    str5 = std::move(str4);
    EXPECT_SAME_OBJECT(str5, str);
    EXPECT_FALSE(str4);
  }

  // As above but going from jstring to jobject.
  {
    ScopedJavaLocalRef<jobject> obj2(str);
    EXPECT_SAME_OBJECT(obj2, str);
    ScopedJavaLocalRef<jobject> obj3(std::move(obj2));
    EXPECT_SAME_OBJECT(obj3, str);
    EXPECT_FALSE(obj2);
    ScopedJavaLocalRef<jobject> obj4;
    obj4 = str;
    EXPECT_SAME_OBJECT(obj4, str);
    ScopedJavaLocalRef<jobject> obj5;
    obj5 = std::move(obj4);
    EXPECT_SAME_OBJECT(obj5, str);
    EXPECT_FALSE(obj4);
  }
  {
    ScopedJavaGlobalRef<jobject> obj2(global);
    EXPECT_SAME_OBJECT(obj2, str);
    ScopedJavaGlobalRef<jobject> obj3(std::move(obj2));
    EXPECT_SAME_OBJECT(obj3, str);
    EXPECT_FALSE(obj2);
    ScopedJavaGlobalRef<jobject> obj4;
    obj4 = global;
    EXPECT_SAME_OBJECT(obj4, str);
    ScopedJavaGlobalRef<jobject> obj5;
    obj5 = std::move(obj4);
    EXPECT_SAME_OBJECT(obj5, str);
    EXPECT_FALSE(obj4);
  }

  // Explicit copy construction or assignment between global<->local is allowed,
  // but not implicit conversions.
  {
    ScopedJavaLocalRef<jstring> new_local(global);
    EXPECT_SAME_OBJECT(new_local, str);
    new_local = global;
    EXPECT_SAME_OBJECT(new_local, str);
    ScopedJavaGlobalRef<jstring> new_global(str);
    EXPECT_SAME_OBJECT(new_global, str);
    new_global = str;
    EXPECT_SAME_OBJECT(new_local, str);
    static_assert(!std::is_convertible_v<ScopedJavaLocalRef<jobject>,
                                         ScopedJavaGlobalRef<jobject>>,
                  "");
    static_assert(!std::is_convertible_v<ScopedJavaGlobalRef<jobject>,
                                         ScopedJavaLocalRef<jobject>>,
                  "");
  }

  // Converting between local/global while also converting to jobject also works
  // because JavaRef<jobject> is the base class.
  {
    ScopedJavaGlobalRef<jobject> global_obj(str);
    ScopedJavaLocalRef<jobject> local_obj(global);
    const JavaRef<jobject>& obj_ref1(str);
    const JavaRef<jobject>& obj_ref2(global);
    EXPECT_SAME_OBJECT(obj_ref1, obj_ref2);
    EXPECT_SAME_OBJECT(global_obj, obj_ref2);
  }
  global.Reset(str);
  const JavaRef<jstring>& str_ref = str;
  EXPECT_EQ("string", ConvertJavaStringToUTF8(str_ref));
  str.Reset();
}

TEST_F(ScopedJavaRefTest, PassByValue) {
  static_assert(std::is_trivially_copyable_v<JavaRef<jobject>>);
  static_assert(std::is_trivially_copyable_v<JavaRef<jstring>>);
  static_assert(std::is_trivially_copyable_v<JavaRef<JArray<JInteger>>>);
  static_assert(std::is_trivially_copy_constructible_v<JavaRef<jobject>>);
  static_assert(std::is_trivially_copy_constructible_v<JavaRef<jstring>>);
  static_assert(
      std::is_trivially_copy_constructible_v<JavaRef<JArray<JInteger>>>);
  static_assert(sizeof(JavaRef<jobject>) == sizeof(jobject));
  static_assert(sizeof(JavaRef<jstring>) == sizeof(jstring));
  static_assert(sizeof(JavaRef<JArray<JInteger>>) == sizeof(jobjectArray));
  static_assert(!std::is_copy_assignable_v<JavaRef<jobject>>);
  static_assert(!std::is_move_assignable_v<JavaRef<jobject>>);
  static_assert(
      !std::is_convertible_v<ScopedJavaLocalRef<jobject>, JavaRef<jstring>>);

  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jstring> local_str = ConvertUTF8ToJavaString(env, "hello");
  ScopedJavaLocalRef<jobject> local_obj(local_str);
  ScopedJavaGlobalRef<jstring> global_str(local_str);
  jni_zero::LeakedJavaGlobalRef<jstring> leaked_str;
  leaked_str.Reset(env, local_str);

  auto take_obj = [](JavaRef<jobject> ref) { return ref.obj(); };
  auto take_str = [take_obj](JavaRef<jstring> ref) {
    // Forwarding JavaRef<jstring> by value to JavaRef<jobject>.
    return take_obj(ref);
  };

  int local_refs_before = g_local_refs;
  int global_refs_before = g_global_refs;

  EXPECT_EQ(local_str.obj(), take_str(local_str));
  EXPECT_EQ(global_str.obj(), take_str(global_str));
  EXPECT_EQ(leaked_str.obj(), take_str(leaked_str));
  EXPECT_EQ(nullptr, take_str(nullptr));
  EXPECT_EQ(nullptr, take_obj(nullptr));
  EXPECT_EQ(local_obj.obj(), take_str(local_obj.As<jstring>()));

  // Passing JavaRef by value should never create or delete JNI references.
  EXPECT_EQ(local_refs_before, g_local_refs);
  EXPECT_EQ(global_refs_before, g_global_refs);

  // Also verify temporary ScopedJavaLocalRef conversion by value (+1/-1 via
  // hooked NewLocalRef/DeleteLocalRef).
  auto is_same_str = [env, &local_str](JavaRef<jstring> ref) {
    return local_str.IsSameObject(env, ref);
  };
  EXPECT_TRUE(is_same_str(ScopedJavaLocalRef<jstring>(local_str)));
  EXPECT_EQ(local_refs_before, g_local_refs);

  // Overload resolution should prefer the derived JavaRef<jstring> over
  // JavaRef<jobject>.
  struct OverloadTester {
    static int Call(JavaRef<jobject>) { return 1; }
    static int Call(JavaRef<jstring>) { return 2; }
  };
  EXPECT_EQ(2, OverloadTester::Call(local_str));
  EXPECT_EQ(2, OverloadTester::Call(global_str));
  EXPECT_EQ(1, OverloadTester::Call(local_obj));

  // JArray specializations should convert by value to JavaRef<JArray<T>>,
  // JavaRef<jobjectArray>, JavaRef<jarray>, and JavaRef<jobject>.
  ScopedJavaLocalRef<JArray<jstring>> str_array = jni_zero::NewArray<jstring>(
      env, 1, GetClass(env, "java/lang/String").obj());
  auto take_str_array = [](JavaRef<JArray<jstring>> arr) { return arr.obj(); };
  auto take_obj_array = [](JavaRef<jobjectArray> arr) { return arr.obj(); };
  auto take_jarray = [](JavaRef<jarray> arr) { return arr.obj(); };
  EXPECT_EQ(str_array.obj(), take_str_array(str_array));
  EXPECT_EQ(str_array.obj(), take_obj_array(str_array));
  EXPECT_EQ(str_array.obj(), take_jarray(str_array));
  EXPECT_EQ(str_array.obj(), take_obj(str_array));
  EXPECT_EQ(nullptr, take_str_array(nullptr));

  // Constructing, assigning, resetting owning refs, and setting JArray elements
  // from a typed non-owning JavaRef<jstring> must work.
  JavaRef<jstring> str_ref = local_str;
  ScopedJavaLocalRef<jstring> local_from_ref(env, str_ref);
  ScopedJavaLocalRef<jstring> local_from_ref_explicit(str_ref);
  local_from_ref = str_ref;
  local_from_ref.Reset(str_ref);
  ScopedJavaGlobalRef<jstring> global_from_ref(env, str_ref);
  ScopedJavaGlobalRef<jstring> global_from_ref_explicit(str_ref);
  global_from_ref = str_ref;
  global_from_ref.Reset(str_ref);
  global_from_ref.Reset(env, str_ref);
  str_array.Set(env, 0, str_ref);
  JavaRef<JArray<jstring>> str_array_ref = str_array;
  str_array_ref.Set(env, 0, str_ref);
  leaked_str.Reset(env, str_ref);

  leaked_str.Reset();

  static_assert(sizeof(JavaRef<jobject>) ==
                sizeof(ScopedJavaLocalRef<jobject>));
  static_assert(sizeof(JavaRef<jstring>) ==
                sizeof(ScopedJavaGlobalRef<jstring>));
  static_assert(sizeof(JavaRef<JArray<jstring>>) ==
                sizeof(jni_zero::LeakedJavaGlobalRef<JArray<jstring>>));

  constexpr auto has_stack_allocated_marker = []<typename T>() {
    return requires { typename T::IsStackAllocatedTypeMarker; };
  };
  static_assert(
      has_stack_allocated_marker.template operator()<JavaRef<jobject>>());
  static_assert(
      has_stack_allocated_marker.template operator()<JavaRef<jstring>>());
  static_assert(has_stack_allocated_marker
                    .template operator()<JavaRef<JArray<jstring>>>());
  static_assert(!has_stack_allocated_marker
                     .template operator()<ScopedJavaLocalRef<jobject>>());
  static_assert(!has_stack_allocated_marker
                     .template operator()<ScopedJavaGlobalRef<jobject>>());
  static_assert(!has_stack_allocated_marker.template
                 operator()<jni_zero::LeakedJavaGlobalRef<jobject>>());
}

TEST_F(ScopedJavaRefTest, IsSameObject) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jstring> str1 = ConvertUTF8ToJavaString(env, "string1");
  ScopedJavaLocalRef<jstring> str2 = ConvertUTF8ToJavaString(env, "string2");
  ScopedJavaGlobalRef<jstring> global1(str1);
  ScopedJavaLocalRef<jstring> null_ref;

  EXPECT_TRUE(str1.IsSameObject(env, str1));
  EXPECT_TRUE(str1.IsSameObject(env, global1));
  EXPECT_FALSE(str1.IsSameObject(env, str2));
  EXPECT_FALSE(str1.IsSameObject(env, nullptr));
  EXPECT_FALSE(str1.IsSameObject(env, null_ref));
  EXPECT_TRUE(null_ref.IsSameObject(env, nullptr));
}

TEST_F(ScopedJavaRefTest, DuplicateRefs) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jstring> str;
  // The ConvertJavaStringToUTF8 below creates a new string that would normally
  // return a local ref. We simulate that by starting the g_local_refs count at
  // 1.
  g_local_refs = 1;
  str.Reset(ConvertUTF8ToJavaString(env, "string"));
  EXPECT_EQ(1, g_local_refs);
  EXPECT_EQ(0, g_global_refs);
  {
    ScopedJavaGlobalRef<jstring> global_str(str);
    ScopedJavaGlobalRef<jstring> global_str1(str);
    EXPECT_EQ(1, g_local_refs);

    // Each global ref should be counted separately.
    EXPECT_EQ(2, g_global_refs);
  }
}

TEST_F(ScopedJavaRefTest, RefCounts) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jstring> str;
  // The ConvertJavaStringToUTF8 below creates a new string that would normally
  // return a local ref. We simulate that by starting the g_local_refs count at
  // 1.
  g_local_refs = 1;
  str.Reset(ConvertUTF8ToJavaString(env, "string"));
  EXPECT_EQ(1, g_local_refs);
  EXPECT_EQ(0, g_global_refs);
  {
    ScopedJavaGlobalRef<jstring> global_str(str);
    ScopedJavaGlobalRef<jobject> global_obj(global_str);
    EXPECT_EQ(1, g_local_refs);
    EXPECT_EQ(2, g_global_refs);

    auto str2 = ScopedJavaLocalRef<jstring>::Adopt(env, str.Release());
    EXPECT_EQ(1, g_local_refs);
    {
      ScopedJavaLocalRef<jstring> str3(str2);
      EXPECT_EQ(2, g_local_refs);
    }
    EXPECT_EQ(1, g_local_refs);
    {
      ScopedJavaLocalRef<jstring> str4((ScopedJavaLocalRef<jstring>(str2)));
      EXPECT_EQ(2, g_local_refs);
    }
    EXPECT_EQ(1, g_local_refs);
    {
      ScopedJavaLocalRef<jstring> str5;
      str5 = ScopedJavaLocalRef<jstring>(str2);
      EXPECT_EQ(2, g_local_refs);
      // Move-reassigning over a live ref should immediately delete the old ref.
      str5 = ScopedJavaLocalRef<jstring>(env, str2);
      EXPECT_EQ(2, g_local_refs);
      str5.Reset(str2);
      EXPECT_EQ(2, g_local_refs);
      str5.Reset();
      EXPECT_EQ(1, g_local_refs);
      EXPECT_FALSE(str5);
    }
    EXPECT_EQ(1, g_local_refs);
    // Self-copy and self-move assignment should preserve the reference.
    str2 = *&str2;
    EXPECT_EQ(1, g_local_refs);
    EXPECT_TRUE(str2);
    str2 = std::move(*&str2);
    EXPECT_EQ(1, g_local_refs);
    EXPECT_TRUE(str2);
    str2.Reset();
    EXPECT_EQ(0, g_local_refs);
    global_str = std::move(*&global_str);
    EXPECT_EQ(2, g_global_refs);
    EXPECT_TRUE(global_str);
    global_str.Reset();
    EXPECT_EQ(1, g_global_refs);
    ScopedJavaGlobalRef<jobject> global_obj2(global_obj);
    EXPECT_EQ(2, g_global_refs);
    global_obj2 = ScopedJavaGlobalRef<jobject>(env, global_obj);
    EXPECT_EQ(2, g_global_refs);
  }

  EXPECT_EQ(0, g_local_refs);
  EXPECT_EQ(0, g_global_refs);
}

class JArrayViewTest : public testing::Test {
 protected:
  void SetUp() override {
    JNIEnv* env = AttachCurrentThread();
    int_class_ = GetClass(env, "java/lang/Integer");
    int_constructor_ = MethodID::Get<MethodID::TYPE_INSTANCE>(
        env, int_class_.obj(), "<init>", "(I)V");

    // Make array_len_ different Integer objects, keep a reference to each,
    // and add them to the array.
    for (int32_t i = 0; i < array_len_; ++i) {
      jobject member = env->NewObject(int_class_.obj(), int_constructor_, i);
      ASSERT_NE(member, nullptr);
      object_array_members_.push_back(
          ScopedJavaLocalRef<JInteger>::Adopt(env, member));
    }

    object_array_ =
        jni_zero::NewArray(env, object_array_members_, int_class_.obj());

    for (int32_t i = 0; i < array_len_; ++i) {
      primitive_array_members_.push_back(i);
    }

    primitive_array_ = jni_zero::NewArray(env, primitive_array_members_);
  }

  static constexpr int32_t array_len_ = 10;
  ScopedJavaLocalRef<jclass> int_class_;
  jmethodID int_constructor_;
  std::vector<ScopedJavaLocalRef<JInteger>> object_array_members_;
  ScopedJavaLocalRef<JArray<JInteger>> object_array_;
  std::vector<int32_t> primitive_array_members_;
  ScopedJavaLocalRef<JArray<int32_t>> primitive_array_;
};

TEST_F(JArrayViewTest, ZeroLengthArray) {
  JNIEnv* env = AttachCurrentThread();
  std::vector<ScopedJavaLocalRef<JInteger>> members;
  ScopedJavaLocalRef<JArray<JInteger>> array =
      jni_zero::NewArray(env, members, int_class_.obj());
  EXPECT_EQ(array.GetLength(env), 0);
  jni_zero::JArrayView<JInteger> array_view = array.CreateView(env);
  EXPECT_EQ(array_view.begin(), array_view.end());

  std::vector<int32_t> primitive_members;
  ScopedJavaLocalRef<JArray<int32_t>> primitive_array =
      jni_zero::NewArray(env, primitive_members);
  EXPECT_EQ(primitive_array.GetLength(env), 0);
  jni_zero::JArrayViewCritical<int32_t> primitive_view =
      primitive_array.CreateViewCritical(env);
  EXPECT_EQ(primitive_view.begin(), primitive_view.end());
}

TEST_F(JArrayViewTest, GetLengthAndSize) {
  JNIEnv* env = AttachCurrentThread();
  EXPECT_EQ(object_array_.GetLength(env), array_len_);
  EXPECT_EQ(object_array_.GetSize(env), static_cast<size_t>(array_len_));
  EXPECT_EQ(object_array_.CreateView(env).length(), array_len_);
  EXPECT_EQ(object_array_.CreateView(env).size(),
            static_cast<size_t>(array_len_));
  EXPECT_EQ(primitive_array_.GetLength(env), array_len_);
  EXPECT_EQ(primitive_array_.GetSize(env), static_cast<size_t>(array_len_));
  EXPECT_EQ(primitive_array_.CreateViewCritical(env).length(), array_len_);
  EXPECT_EQ(primitive_array_.CreateViewCritical(env).size(),
            static_cast<size_t>(array_len_));
}

TEST_F(JArrayViewTest, UnsignedAndSizeNewArray) {
  JNIEnv* env = AttachCurrentThread();
  std::vector<uint8_t> u8_vec = {255, 128, 0, 1};
  ScopedJavaLocalRef<JArray<uint8_t>> u8_arr = jni_zero::NewArray(env, u8_vec);
  EXPECT_EQ(u8_arr.GetSize(env), 4u);
  {
    jni_zero::JArrayViewCritical<uint8_t> u8_view =
        u8_arr.CreateViewCritical(env);
    EXPECT_EQ(u8_view[0], 255u);
    EXPECT_EQ(u8_view.as_span().size(), 4u);
    EXPECT_EQ(u8_view.as_span()[0], 255u);
  }

  ScopedJavaLocalRef<JArray<uint32_t>> u32_arr =
      jni_zero::NewArray<uint32_t>(env, 5u);
  EXPECT_EQ(u32_arr.GetSize(env), 5u);
  {
    jni_zero::JArrayViewCritical<uint32_t> u32_view =
        u32_arr.CreateViewCritical(env);
    EXPECT_EQ(u32_view.size(), 5u);
    EXPECT_EQ(u32_view.as_span().size(), 5u);
  }
}

TEST_F(JArrayViewTest, GetOneElement) {
  JNIEnv* env = AttachCurrentThread();
  int32_t i = 3;
  EXPECT_SAME_OBJECT(object_array_.Get(env, i), object_array_members_[i]);
  EXPECT_SAME_OBJECT(object_array_.CreateView(env).Get(i),
                     object_array_members_[i]);
  EXPECT_EQ(primitive_array_.CreateViewCritical(env).Get(i),
            primitive_array_members_[i]);
  EXPECT_EQ(primitive_array_.CreateViewCritical(env)[i],
            primitive_array_members_[i]);
}

TEST_F(JArrayViewTest, GetAllElements) {
  JNIEnv* env = AttachCurrentThread();

  std::vector<ScopedJavaLocalRef<JInteger>> object_vec;
  object_array_.CopyTo(env, &object_vec);
  EXPECT_EQ(object_vec.size(), array_len_);
  for (int32_t i = 0; i < array_len_; i++) {
    EXPECT_SAME_OBJECT(object_vec[i], object_array_members_[i]);
  }

  object_vec.clear();
  object_array_.CreateView(env).CopyTo(&object_vec);
  EXPECT_EQ(object_vec.size(), array_len_);
  for (int32_t i = 0; i < array_len_; i++) {
    EXPECT_SAME_OBJECT(object_vec[i], object_array_members_[i]);
  }
}

TEST_F(JArrayViewTest, PrimitiveCopyTo) {
  JNIEnv* env = AttachCurrentThread();
  std::vector<int32_t> i32_dest(array_len_);
  primitive_array_.CopyTo(env, i32_dest.data(), array_len_);
  for (int32_t i = 0; i < array_len_; i++) {
    EXPECT_EQ(i32_dest[i], primitive_array_members_[i]);
  }

  std::vector<uint32_t> u32_dest(array_len_);
  primitive_array_.CopyTo(env, u32_dest.data(), array_len_);
  for (int32_t i = 0; i < array_len_; i++) {
    EXPECT_EQ(u32_dest[i], static_cast<uint32_t>(primitive_array_members_[i]));
  }
}

// Verify that we satisfy the C++ "InputIterator" named requirements.
TEST_F(JArrayViewTest, InputIteratorRequirements) {
  typedef jni_zero::JArrayView<JInteger>::iterator It;

  JNIEnv* env = AttachCurrentThread();
  jni_zero::JArrayView<JInteger> array_view = object_array_.CreateView(env);
  It i = array_view.begin();

  EXPECT_TRUE(std::is_copy_constructible_v<It>);
  It copy = i;
  EXPECT_EQ(copy, i);
  EXPECT_EQ(It(i), i);

  EXPECT_TRUE(std::is_copy_assignable_v<It>);
  It assign = array_view.end();
  It& assign2 = (assign = i);
  EXPECT_EQ(assign, i);
  EXPECT_EQ(assign2, assign);

  EXPECT_TRUE(std::is_destructible_v<It>);

  // Swappable
  It left = array_view.begin(), right = array_view.end();
  std::swap(left, right);
  EXPECT_EQ(left, array_view.end());
  EXPECT_EQ(right, array_view.begin());

  // Basic check that iterator_traits works
  bool same_type = std::is_same_v<std::iterator_traits<It>::iterator_category,
                                  std::input_iterator_tag>;
  EXPECT_TRUE(same_type);

  // Comparisons
  EXPECT_EQ(array_view.begin(), array_view.begin());
  EXPECT_NE(array_view.begin(), array_view.end());

  // Dereferencing
  ScopedJavaLocalRef<JInteger> o = *(array_view.begin());
  EXPECT_SAME_OBJECT(o, object_array_members_[0]);
  EXPECT_TRUE(array_view.begin()->IsSameObject(env, o));

  // Incrementing
  It preinc = ++(array_view.begin());
  EXPECT_SAME_OBJECT(*preinc, object_array_members_[1]);
  It postinc = array_view.begin();
  EXPECT_SAME_OBJECT(*postinc++, object_array_members_[0]);
  EXPECT_SAME_OBJECT(*postinc, object_array_members_[1]);
}

// Check that range-based for and the convenience function work as expected.
TEST_F(JArrayViewTest, RangeBasedFor) {
  JNIEnv* env = AttachCurrentThread();

  int32_t i = 0;
  for (ScopedJavaLocalRef<JInteger> element : object_array_.CreateView(env)) {
    EXPECT_SAME_OBJECT(element, object_array_members_[i++]);
  }
  EXPECT_EQ(i, array_len_);

  i = 0;
  for (int32_t element : primitive_array_.CreateViewCritical(env)) {
    EXPECT_EQ(element, primitive_array_members_[i++]);
  }
  EXPECT_EQ(i, array_len_);
}

NOINLINE JNIEnv* CallAttachCurrentThreadOutOfLine() {
  return AttachCurrentThread();
}

// NOINLINE prevents [[gnu::const]] GetThreadEnvRaw() and AssumeThreadEnv() from
// being CSE'd across detach calls within WorkerThread::Run().
NOINLINE void VerifyThreadEnvOnAttachedThread() {
  ASSERT_NE(jni_zero::internal::GetThreadEnvRaw(), 0u);
  JNIEnv* env = jni_zero::internal::GetThreadEnv();
  EXPECT_EQ(env, CallAttachCurrentThreadOutOfLine());
  jni_zero::internal::AssumeThreadEnv(env);
  EXPECT_EQ(env, AttachCurrentThread());
  EXPECT_EQ("ok", ConvertJavaStringToUTF8(ConvertUTF8ToJavaString(env, "ok")));
}

std::string GetOsThreadName() {
  std::array<char, 16> name = {};
  EXPECT_EQ(0, prctl(PR_GET_NAME, name.data()));
  return name.data();
}

TEST(JniThreadEnvTest, AttachAndDetachReattachPreservesThreadName) {
  VerifyThreadEnvOnAttachedThread();

  class WorkerThread : public SimpleThread {
   public:
    WorkerThread() : SimpleThread("JniWorker") {}
    void Run() override {
      std::string initial_name = GetOsThreadName();
      EXPECT_EQ("JniWorker", initial_name);
      VerifyThreadEnvOnAttachedThread();
      EXPECT_EQ(initial_name, GetOsThreadName());
      jni_zero::DetachCurrentThread();
      VerifyThreadEnvOnAttachedThread();
      EXPECT_EQ(initial_name, GetOsThreadName());
      // Detaching directly via JavaVM leaves g_did_attach set; re-attaching
      // must still succeed.
      ASSERT_EQ(JNI_OK, jni_zero::GetVM()->DetachCurrentThread());
      VerifyThreadEnvOnAttachedThread();
      jni_zero::DetachCurrentThread();
    }
  };
  WorkerThread worker;
  worker.Start();
  worker.Join();
}

}  // namespace

}  // namespace android
}  // namespace base
