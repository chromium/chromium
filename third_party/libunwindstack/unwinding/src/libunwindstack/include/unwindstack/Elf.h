/*
 * Copyright (C) 2016 The Android Open Source Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#pragma once

#include <elf.h>
#include <stddef.h>

#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

#include <unwindstack/Arch.h>
#include <unwindstack/ElfInterface.h>
#include <unwindstack/Memory.h>
#include <unwindstack/SharedString.h>

namespace unwindstack {

// Forward declaration.
class MapInfo;
class Regs;

class Elf {
 public:
  Elf(std::shared_ptr<Memory>& memory) : memory_(memory) {}
  virtual ~Elf() = default;

  Elf(const Elf&) = delete;
  Elf& operator=(const Elf&) = delete;
  Elf(Elf&&) = delete;
  Elf& operator=(Elf&&) = delete;

  bool Init();

  void InitGnuDebugdata();

  [[clang::reinitializes]] void Invalidate();

  [[nodiscard]] std::string GetSoname();

  bool GetFunctionName(uint64_t addr, SharedString* name, uint64_t* func_offset);

  [[nodiscard]] bool GetGlobalVariableOffset(const std::string& name,
                                             uint64_t* memory_offset) const;

  [[nodiscard]] uint64_t GetRelPc(uint64_t pc, MapInfo* map_info) const;

  [[nodiscard]] bool StepIfSignalHandler(uint64_t rel_pc, Regs* regs, Memory* process_memory);

  [[nodiscard]] bool Step(uint64_t rel_pc, Regs* regs, Memory* process_memory, bool* finished,
                          bool* is_signal_frame);

  [[nodiscard]] std::unique_ptr<ElfInterface> CreateInterfaceFromMemory(
      std::shared_ptr<Memory>& memory);

  [[nodiscard]] std::string GetBuildID() const;

  [[nodiscard]] std::string GetPrintableBuildID() const;

  [[nodiscard]] int64_t GetLoadBias() const { return load_bias_; }

  [[nodiscard]] bool IsValidPc(uint64_t pc) const;

  [[nodiscard]] bool GetTextRange(uint64_t* addr, uint64_t* size) const;

  void GetLastError(ErrorData* data) const;
  [[nodiscard]] ErrorCode GetLastErrorCode() const;
  [[nodiscard]] uint64_t GetLastErrorAddress() const;

  [[nodiscard]] bool valid() const { return valid_; }

  [[nodiscard]] uint32_t machine_type() const { return machine_type_; }

  [[nodiscard]] uint8_t class_type() const { return class_type_; }

  [[nodiscard]] ArchEnum arch() const { return arch_; }

  [[nodiscard]] std::shared_ptr<Memory> memory() const { return memory_; }

  const ElfInterface* interface() const [[clang::lifetimebound]] { return interface_.get(); }
  ElfInterface* interface() [[clang::lifetimebound]] { return interface_.get(); }

  const ElfInterface* gnu_debugdata_interface() const [[clang::lifetimebound]] {
    return gnu_debugdata_interface_.get();
  }
  ElfInterface* gnu_debugdata_interface() [[clang::lifetimebound]] {
    return gnu_debugdata_interface_.get();
  }

  [[nodiscard]] static bool IsValidElf(Memory* memory);

  [[nodiscard]] static bool GetInfo(Memory* memory, uint64_t* size);

  [[nodiscard]] static int64_t GetLoadBias(Memory* memory);

  [[nodiscard]] static std::string GetBuildID(Memory* memory);

  // Caching cannot be enabled/disabled while unwinding. It is assumed
  // that once enabled, it remains enabled while all unwinds are running.
  // If the state of the caching changes while unwinding is occurring,
  // it could cause crashes.
  static void SetCachingEnabled(bool enable);

  [[nodiscard]] static bool CachingEnabled() { return cache_enabled_; }

  static void CacheAdd(MapInfo& info);
  [[nodiscard]] static bool CacheGet(MapInfo& info);

  [[nodiscard]] static std::string GetPrintableBuildID(std::string_view build_id);

  class ScopedCacheLock {
   public:
    ScopedCacheLock() { cache_lock_.lock(); }
    ~ScopedCacheLock() { cache_lock_.unlock(); }
  };

 protected:
  bool valid_ = false;
  int64_t load_bias_ = 0;
  std::unique_ptr<ElfInterface> interface_;
  std::shared_ptr<Memory> memory_;
  uint32_t machine_type_ = 0;
  uint8_t class_type_ = 0;
  ArchEnum arch_ = ARCH_UNKNOWN;
  // Protect calls that can modify internal state of the interface object.
  std::mutex lock_;

  std::unique_ptr<ElfInterface> gnu_debugdata_interface_;

  static bool cache_enabled_;
  static std::mutex cache_lock_;
};

}  // namespace unwindstack
