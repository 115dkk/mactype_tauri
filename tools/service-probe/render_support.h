#pragma once

#include <windows.h>
#include <bcrypt.h>
#include <dwrite.h>

#include <array>
#include <iomanip>
#include <memory>
#include <sstream>
#include <string>
#include <type_traits>
#include <vector>

namespace mactype::service_probe::internal {

struct GdiObjectDeleter {
  void operator()(HGDIOBJ object) const noexcept {
    if (object != nullptr) {
      DeleteObject(object);
    }
  }
};

struct DcDeleter {
  void operator()(HDC dc) const noexcept {
    if (dc != nullptr) {
      DeleteDC(dc);
    }
  }
};

using UniqueGdiObject =
    std::unique_ptr<std::remove_pointer_t<HGDIOBJ>, GdiObjectDeleter>;
using UniqueDc = std::unique_ptr<std::remove_pointer_t<HDC>, DcDeleter>;

class ScopedFontTable final {
 public:
  ScopedFontTable(IDWriteFontFace* face, void* context,
                  const bool acquired) noexcept
      : face_(face), context_(context), acquired_(acquired) {}

  ~ScopedFontTable() noexcept {
    if (face_ != nullptr && acquired_) {
      face_->ReleaseFontTable(context_);
    }
  }

  ScopedFontTable(const ScopedFontTable&) = delete;
  ScopedFontTable& operator=(const ScopedFontTable&) = delete;

 private:
  IDWriteFontFace* face_;
  void* context_;
  bool acquired_;
};

class Sha256 final {
 public:
  Sha256() {
    if (BCryptOpenAlgorithmProvider(&algorithm_, BCRYPT_SHA256_ALGORITHM,
                                    nullptr, 0) < 0) {
      algorithm_ = nullptr;
      return;
    }
    DWORD object_size = 0;
    DWORD returned = 0;
    if (BCryptGetProperty(algorithm_, BCRYPT_OBJECT_LENGTH,
                          reinterpret_cast<PUCHAR>(&object_size),
                          sizeof(object_size), &returned, 0) < 0) {
      return;
    }
    object_.resize(object_size);
    if (BCryptCreateHash(algorithm_, &hash_, object_.data(), object_size,
                         nullptr, 0, 0) < 0) {
      hash_ = nullptr;
      return;
    }
    ok_ = true;
  }

  ~Sha256() {
    if (hash_ != nullptr) {
      BCryptDestroyHash(hash_);
    }
    if (algorithm_ != nullptr) {
      BCryptCloseAlgorithmProvider(algorithm_, 0);
    }
  }

  Sha256(const Sha256&) = delete;
  Sha256& operator=(const Sha256&) = delete;

  void Update(const void* data, std::size_t size) {
    const auto* bytes = static_cast<const UCHAR*>(data);
    while (ok_ && size != 0) {
      const ULONG chunk = static_cast<ULONG>(
          size > 0x40000000U ? 0x40000000U : size);
      if (BCryptHashData(hash_, const_cast<PUCHAR>(bytes), chunk, 0) < 0) {
        ok_ = false;
        return;
      }
      bytes += chunk;
      size -= chunk;
    }
  }

  std::string Finish() {
    if (!ok_) {
      return {};
    }
    std::array<UCHAR, 32> digest{};
    if (BCryptFinishHash(hash_, digest.data(),
                         static_cast<ULONG>(digest.size()), 0) < 0) {
      ok_ = false;
      return {};
    }
    ok_ = false;
    std::ostringstream output;
    output << "sha256:" << std::hex << std::setfill('0');
    for (const UCHAR value : digest) {
      output << std::setw(2) << static_cast<unsigned int>(value);
    }
    return output.str();
  }

 private:
  BCRYPT_ALG_HANDLE algorithm_ = nullptr;
  BCRYPT_HASH_HANDLE hash_ = nullptr;
  std::vector<UCHAR> object_;
  bool ok_ = false;
};

inline std::string HashBytes(const void* data, const std::size_t size) {
  Sha256 hash;
  hash.Update(data, size);
  return hash.Finish();
}

}  // namespace mactype::service_probe::internal
