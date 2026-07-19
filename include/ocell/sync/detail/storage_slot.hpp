#pragma once

/// @file storage_slot.hpp
/// Typed slot storage for placement-new rings (internal).

#include <memory>
#include <new>
#include <utility>

namespace ocell::sync::detail {

template <class T>
struct storage_slot {
  alignas(T) unsigned char raw[sizeof(T)];
};

template <class T, class... Args>
void construct(storage_slot<T>& slot, Args&&... args) {
  ::new (static_cast<void*>(&slot.raw)) T(std::forward<Args>(args)...);
}

template <class T>
[[nodiscard]] T* ptr(storage_slot<T>& slot) noexcept {
  return std::launder(reinterpret_cast<T*>(&slot.raw));
}

template <class T>
[[nodiscard]] const T* ptr(const storage_slot<T>& slot) noexcept {
  return std::launder(reinterpret_cast<const T*>(&slot.raw));
}

template <class T>
void destroy(storage_slot<T>& slot) noexcept {
  std::destroy_at(ptr(slot));
}

}  // namespace ocell::sync::detail
