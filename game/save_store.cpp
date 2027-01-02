#include "save_store.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <fstream>
#include <iomanip>
#include <limits>
#include <random>
#include <set>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace fr {
namespace {
constexpr std::string_view kEnvelopeMagic = "FRSV";
constexpr uint32_t kEnvelopeVersion = 1;
constexpr size_t kEnvelopeHeaderSize = 4 + 4 + 8 + 8; // magic + version + size + checksum

void appendLE32(std::string &out, uint32_t v) {
  for (int i = 0; i < 4; ++i)
    out.push_back(static_cast<char>((v >> (i * 8)) & 0xFFu));
}
void appendLE64(std::string &out, uint64_t v) {
  for (int i = 0; i < 8; ++i)
    out.push_back(static_cast<char>((v >> (i * 8)) & 0xFFu));
}
uint32_t readLE32(const char *p) {
  uint32_t v = 0;
  for (int i = 0; i < 4; ++i)
    v |= static_cast<uint32_t>(static_cast<unsigned char>(p[i])) << (i * 8);
  return v;
}
uint64_t readLE64(const char *p) {
  uint64_t v = 0;
  for (int i = 0; i < 8; ++i)
    v |= static_cast<uint64_t>(static_cast<unsigned char>(p[i])) << (i * 8);
  return v;
}

std::string uniqueToken() {
  static std::atomic<uint64_t> counter{0};
  const uint64_t seq = ++counter;
  const uint64_t now = static_cast<uint64_t>(
      std::chrono::steady_clock::now().time_since_epoch().count());
  std::random_device rd;
  const uint64_t r = (static_cast<uint64_t>(rd()) << 32) ^ rd();
  std::ostringstream oss;
  oss << std::hex << std::setfill('0') << std::setw(8)
      << static_cast<uint32_t>(now ^ r) << '-' << std::setw(8)
      << static_cast<uint32_t>((now >> 32) ^ (r >> 32)) << '-' << std::setw(8)
      << static_cast<uint32_t>(seq);
  return oss.str();
}

fs::path tempSiblingPath(const fs::path &target, std::string_view suffix = ".tmp-") {
  fs::path temp = target;
  temp += suffix;
  temp += uniqueToken();
  return temp;
}

void removeQuiet(const fs::path &p) {
  std::error_code ec;
  fs::remove(p, ec);
}

#ifdef _WIN32
struct HandleGuard {
  HANDLE h = INVALID_HANDLE_VALUE;
  ~HandleGuard() {
    if (h != INVALID_HANDLE_VALUE)
      CloseHandle(h);
  }
  explicit operator bool() const { return h != INVALID_HANDLE_VALUE; }
  void close() {
    if (h != INVALID_HANDLE_VALUE) {
      CloseHandle(h);
      h = INVALID_HANDLE_VALUE;
    }
  }
};

std::string winErrorText(DWORD code) {
  return "Win32 error " + std::to_string(code);
}

bool writeAllWindows(const fs::path &path, std::string_view data,
                     std::string *error) {
  HandleGuard file{CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
                               CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr)};
  if (!file) {
    if (error)
      *error = "CreateFileW failed: " + winErrorText(GetLastError());
    return false;
  }
  const char *ptr = data.data();
  size_t remaining = data.size();
  while (remaining > 0) {
    const DWORD chunk = static_cast<DWORD>(
        std::min<size_t>(remaining, std::numeric_limits<DWORD>::max() / 2));
    DWORD written = 0;
    if (!WriteFile(file.h, ptr, chunk, &written, nullptr) || written != chunk) {
      if (error)
        *error = "WriteFile failed: " + winErrorText(GetLastError());
      return false;
    }
    ptr += written;
    remaining -= written;
  }
  if (!FlushFileBuffers(file.h)) {
    if (error)
      *error = "FlushFileBuffers failed: " + winErrorText(GetLastError());
    return false;
  }
  file.close();
  return true;
}

bool replaceFileAtomic(const fs::path &from, const fs::path &to,
                       std::string *error) {
  if (!MoveFileExW(from.c_str(), to.c_str(),
                   MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    if (error)
      *error = "MoveFileExW failed: " + winErrorText(GetLastError());
    return false;
  }
  return true;
}

bool copyFileDurableWindows(const fs::path &src, const fs::path &dst,
                            std::string *error) {
  HandleGuard in{CreateFileW(src.c_str(), GENERIC_READ, FILE_SHARE_READ,
                             nullptr, OPEN_EXISTING,
                             FILE_FLAG_SEQUENTIAL_SCAN, nullptr)};
  if (!in) {
    if (error)
      *error = "CreateFileW(read) failed: " + winErrorText(GetLastError());
    return false;
  }
  HandleGuard out{CreateFileW(dst.c_str(), GENERIC_WRITE, 0, nullptr,
                              CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr)};
  if (!out) {
    if (error)
      *error = "CreateFileW(backup) failed: " + winErrorText(GetLastError());
    return false;
  }
  std::array<char, 65536> buf{};
  for (;;) {
    DWORD read = 0;
    if (!ReadFile(in.h, buf.data(), static_cast<DWORD>(buf.size()), &read,
                  nullptr)) {
      if (error)
        *error = "ReadFile failed: " + winErrorText(GetLastError());
      return false;
    }
    if (read == 0)
      break;
    DWORD writtenTotal = 0;
    while (writtenTotal < read) {
      DWORD written = 0;
      if (!WriteFile(out.h, buf.data() + writtenTotal, read - writtenTotal,
                     &written, nullptr) ||
          written == 0) {
        if (error)
          *error = "WriteFile(backup) failed: " + winErrorText(GetLastError());
        return false;
      }
      writtenTotal += written;
    }
  }
  if (!FlushFileBuffers(out.h)) {
    if (error)
      *error = "FlushFileBuffers(backup) failed: " + winErrorText(GetLastError());
    return false;
  }
  out.close();
  in.close();
  return true;
}
#else
bool writeAllPortable(const fs::path &path, std::string_view data,
                      std::string *error) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out) {
    if (error)
      *error = "Failed to open temporary file for write";
    return false;
  }
  if (!data.empty())
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
  out.flush();
  out.close();
  if (!out) {
    if (error)
      *error = "Failed to flush temporary file";
    return false;
  }
  return true;
}

bool replaceFileAtomic(const fs::path &from, const fs::path &to,
                       std::string *error) {
  std::error_code ec;
  fs::rename(from, to, ec);
  if (ec) {
    if (error)
      *error = "rename failed: " + ec.message();
    return false;
  }
  return true;
}

bool copyFileDurablePortable(const fs::path &src, const fs::path &dst,
                             std::string *error) {
  std::ifstream in(src, std::ios::binary);
  if (!in) {
    if (error)
      *error = "Failed to open existing target for backup";
    return false;
  }
  std::ofstream out(dst, std::ios::binary | std::ios::trunc);
  if (!out) {
    if (error)
      *error = "Failed to open temporary backup file";
    return false;
  }
  std::array<char, 65536> buf{};
  while (in) {
    in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
    const auto n = in.gcount();
    if (n > 0)
      out.write(buf.data(), n);
  }
  if (in.bad()) {
    if (error)
      *error = "Failed to read existing target for backup";
    return false;
  }
  out.flush();
  out.close();
  if (!out) {
    if (error)
      *error = "Failed to flush temporary backup file";
    return false;
  }
  return true;
}
#endif

bool readAllBytes(const fs::path &path, std::string &out) {
  std::ifstream in(path, std::ios::binary);
  if (!in)
    return false;
  std::error_code ec;
  const auto sz = fs::file_size(path, ec);
  if (!ec && sz > 0 && sz < (size_t(1) << 30)) {
    out.resize(static_cast<size_t>(sz));
    if (!in.read(out.data(), static_cast<std::streamsize>(sz)))
      return false;
    return true;
  }
  out.assign(std::istreambuf_iterator<char>(in), {});
  return !in.bad();
}

bool writeRawTempFile(const fs::path &temp, std::string_view data,
                      std::string *error) {
#ifdef _WIN32
  return writeAllWindows(temp, data, error);
#else
  return writeAllPortable(temp, data, error);
#endif
}

bool copyFileDurable(const fs::path &src, const fs::path &dst,
                     std::string *error) {
#ifdef _WIN32
  return copyFileDurableWindows(src, dst, error);
#else
  return copyFileDurablePortable(src, dst, error);
#endif
}

bool rotateBackupsBeforeReplace(
    const fs::path &target, int maxBackups,
    const std::function<bool(std::string_view)> &existingValidator,
    std::string *error) {
  if (maxBackups <= 0)
    return true;
  std::error_code ec;
  if (!fs::is_regular_file(target, ec) || ec)
    return true;
  const auto currentSize = fs::file_size(target, ec);
  if (ec || currentSize == 0)
    return true;

  if (existingValidator) {
    std::string currentBytes;
    if (!readAllBytes(target, currentBytes) || !existingValidator(currentBytes))
      return true;
  }

  // Stage a durable copy of the current target before shifting existing backups
  // so a failed copy never disturbs the existing backup ring.
  const fs::path bak1Tmp = tempSiblingPath(target, ".bak-tmp-");
  if (!copyFileDurable(target, bak1Tmp, error)) {
    removeQuiet(bak1Tmp);
    return false;
  }

  for (int i = maxBackups - 1; i >= 1; --i) {
    const fs::path src = backupFilePath(target, i);
    const fs::path dst = backupFilePath(target, i + 1);
    std::error_code srcEc;
    if (fs::is_regular_file(src, srcEc) && !srcEc) {
      if (!replaceFileAtomic(src, dst, error)) {
        removeQuiet(bak1Tmp);
        return false;
      }
    }
  }

  const fs::path bak1 = backupFilePath(target, 1);
  if (!replaceFileAtomic(bak1Tmp, bak1, error)) {
    removeQuiet(bak1Tmp);
    return false;
  }
  return true;
}

bool parseSlotFilename(std::string_view name, std::string &outKey) {
  constexpr std::string_view kPrefix = "slot-";
  constexpr std::string_view kExt = ".sav";
  if (!name.starts_with(kPrefix))
    return false;
  name.remove_prefix(kPrefix.size());

  const size_t extPos = name.find(kExt);
  if (extPos == std::string_view::npos)
    return false;

  const std::string_view key = name.substr(0, extPos);
  const std::string_view tail = name.substr(extPos + kExt.size());
  if (!isValidSlotKey(key))
    return false;

  if (tail.empty()) {
    outKey = std::string(key);
    return true;
  }
  if (tail.starts_with(".bak")) {
    const std::string_view digits = tail.substr(4);
    if (!digits.empty() &&
        digits.find_first_not_of("0123456789") == std::string_view::npos) {
      outKey = std::string(key);
      return true;
    }
  }
  return false;
}
} // namespace

bool isValidSlotKey(std::string_view key) {
  if (key.empty() || key.size() > 64)
    return false;
  for (unsigned char c : key) {
    const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                    (c >= '0' && c <= '9') || c == '_' || c == '-';
    if (!ok)
      return false;
  }
  return true;
}

fs::path slotFilePath(const fs::path &storage, std::string_view key) {
  return storage / ("slot-" + std::string(key) + ".sav");
}

fs::path backupFilePath(const fs::path &target, int index) {
  fs::path p = target;
  p += ".bak" + std::to_string(index);
  return p;
}

uint64_t fnv1a64(std::string_view data) {
  uint64_t hash = 14695981039346656037ULL;
  for (unsigned char b : data) {
    hash ^= static_cast<uint64_t>(b);
    hash *= 1099511628211ULL;
  }
  return hash;
}

std::string encodeSlotEnvelope(std::string_view payload) {
  std::string out;
  out.reserve(kEnvelopeHeaderSize + payload.size());
  out.append(kEnvelopeMagic);
  appendLE32(out, kEnvelopeVersion);
  appendLE64(out, static_cast<uint64_t>(payload.size()));
  appendLE64(out, fnv1a64(payload));
  out.append(payload);
  return out;
}

EnvelopeStatus decodeSlotEnvelope(std::string_view raw, std::string *payload,
                                  uint64_t *payloadSize) {
  if (raw.size() < kEnvelopeMagic.size() ||
      raw.substr(0, kEnvelopeMagic.size()) != kEnvelopeMagic) {
    if (payload)
      *payload = std::string(raw);
    if (payloadSize)
      *payloadSize = static_cast<uint64_t>(raw.size());
    return EnvelopeStatus::Legacy;
  }
  if (raw.size() < kEnvelopeHeaderSize)
    return EnvelopeStatus::Corrupt;

  const uint32_t version = readLE32(raw.data() + 4);
  const uint64_t expectedSize = readLE64(raw.data() + 8);
  const uint64_t expectedChecksum = readLE64(raw.data() + 16);
  if (version != kEnvelopeVersion)
    return EnvelopeStatus::Corrupt;
  if (static_cast<uint64_t>(raw.size() - kEnvelopeHeaderSize) != expectedSize)
    return EnvelopeStatus::Corrupt;

  const std::string_view body = raw.substr(kEnvelopeHeaderSize);
  if (fnv1a64(body) != expectedChecksum)
    return EnvelopeStatus::Corrupt;

  if (payload)
    *payload = std::string(body);
  if (payloadSize)
    *payloadSize = expectedSize;
  return EnvelopeStatus::Valid;
}

bool writeFileAtomic(
    const fs::path &target, std::string_view data, int maxBackups,
    std::string *error,
    const std::function<bool(std::string_view)> &existingValidator) {
  if (target.empty()) {
    if (error)
      *error = "Empty target path";
    return false;
  }
  try {
    std::error_code ec;
    const fs::path parent = target.parent_path();
    if (!parent.empty()) {
      fs::create_directories(parent, ec);
      if (ec) {
        if (error)
          *error = "create_directories failed: " + ec.message();
        return false;
      }
    }

    const fs::path temp = tempSiblingPath(target, ".tmp-");
    if (!writeRawTempFile(temp, data, error)) {
      removeQuiet(temp);
      return false;
    }

    if (!rotateBackupsBeforeReplace(target, maxBackups, existingValidator,
                                    error)) {
      removeQuiet(temp);
      return false;
    }

    if (!replaceFileAtomic(temp, target, error)) {
      removeQuiet(temp);
      return false;
    }
    return true;
  } catch (const std::exception &e) {
    if (error)
      *error = e.what();
    return false;
  }
}

bool readFileWithBackup(
    const fs::path &target, int maxBackups, std::string *out, bool *recovered,
    const std::function<bool(std::string_view)> &validator, bool *corrupted) {
  if (recovered)
    *recovered = false;
  if (corrupted)
    *corrupted = false;
  if (target.empty())
    return false;

  try {
    std::error_code ec;
    bool primaryExisted = fs::is_regular_file(target, ec) && !ec;
    bool primaryCorrupt = false;
    if (primaryExisted) {
      std::string bytes;
      if (readAllBytes(target, bytes) && (!validator || validator(bytes))) {
        if (out)
          *out = std::move(bytes);
        return true;
      }
      primaryCorrupt = true;
    }

    if (corrupted)
      *corrupted = primaryCorrupt;

    for (int i = 1; i <= maxBackups; ++i) {
      const fs::path bak = backupFilePath(target, i);
      std::error_code bEc;
      if (!fs::is_regular_file(bak, bEc) || bEc)
        continue;
      std::string bytes;
      if (readAllBytes(bak, bytes) && (!validator || validator(bytes))) {
        if (out)
          *out = std::move(bytes);
        if (recovered)
          *recovered = true;
        return true;
      }
    }
    return false;
  } catch (...) {
    return false;
  }
}

bool writeSlot(const fs::path &storage, std::string_view key,
               std::string_view data, int maxBackups, std::string *error) {
  if (storage.empty() || !isValidSlotKey(key)) {
    if (error)
      *error = "Invalid save slot or no project";
    return false;
  }
  const std::string envelope = encodeSlotEnvelope(data);
  auto isValidExisting = [](std::string_view buf) {
    return decodeSlotEnvelope(buf) != EnvelopeStatus::Corrupt;
  };
  return writeFileAtomic(slotFilePath(storage, key), envelope, maxBackups,
                         error, isValidExisting);
}

bool readSlot(const fs::path &storage, std::string_view key, int maxBackups,
              SlotReadResult *result) {
  if (result)
    *result = {};
  if (storage.empty() || !isValidSlotKey(key)) {
    if (result)
      result->error = "Invalid save slot or no project";
    return false;
  }
  const fs::path target = slotFilePath(storage, key);
  std::string raw;
  bool recovered = false;
  bool corrupted = false;
  auto validator = [](std::string_view buf) {
    return decodeSlotEnvelope(buf) != EnvelopeStatus::Corrupt;
  };
  if (!readFileWithBackup(target, maxBackups, &raw, &recovered, validator,
                          &corrupted)) {
    if (result) {
      result->corrupted = corrupted;
      result->error = corrupted ? "Save slot is corrupted" : "";
    }
    return false;
  }
  std::string payload;
  if (decodeSlotEnvelope(raw, &payload) == EnvelopeStatus::Corrupt) {
    if (result) {
      result->corrupted = true;
      result->error = "Save slot is corrupted";
    }
    return false;
  }
  if (result) {
    result->found = true;
    result->recovered = recovered;
    result->corrupted = corrupted;
    result->data = std::move(payload);
  }
  return true;
}

bool deleteSlot(const fs::path &storage, std::string_view key, int maxBackups) {
  if (storage.empty() || !isValidSlotKey(key))
    return false;
  const fs::path target = slotFilePath(storage, key);
  bool removedAny = false;
  bool hadError = false;
  auto tryRemove = [&](const fs::path &p) {
    std::error_code ec;
    if (fs::remove(p, ec))
      removedAny = true;
    else if (ec)
      hadError = true;
  };
  tryRemove(target);
  for (int i = 1; i <= maxBackups; ++i)
    tryRemove(backupFilePath(target, i));
  // Also remove any orphaned higher-numbered slot-<key>.sav.bak<digits> files
  // left over if maxBackups was lowered previously.
  try {
    std::error_code ec;
    if (fs::is_directory(storage, ec) && !ec) {
      for (const auto &entry : fs::directory_iterator(storage, ec)) {
        if (ec)
          break;
        std::error_code fEc;
        if (!entry.is_regular_file(fEc) || fEc)
          continue;
        auto u8 = entry.path().filename().u8string();
        std::string name(u8.begin(), u8.end());
        std::string parsedKey;
        if (parseSlotFilename(name, parsedKey) && parsedKey == key)
          tryRemove(entry.path());
      }
    }
  } catch (...) {
    hadError = true;
  }
  return removedAny && !hadError;
}

std::vector<std::string> listSlots(const fs::path &storage) {
  std::vector<std::string> result;
  if (storage.empty())
    return result;
  try {
    std::error_code ec;
    if (!fs::is_directory(storage, ec) || ec)
      return result;
    std::set<std::string> keys;
    for (const auto &entry : fs::directory_iterator(storage, ec)) {
      if (ec)
        break;
      std::error_code fEc;
      if (!entry.is_regular_file(fEc) || fEc)
        continue;
      auto u8 = entry.path().filename().u8string();
      std::string name(u8.begin(), u8.end());
      std::string key;
      if (parseSlotFilename(name, key))
        keys.insert(std::move(key));
    }
    result.assign(keys.begin(), keys.end());
  } catch (...) {
  }
  return result;
}

SlotInfo slotInfo(const fs::path &storage, std::string_view key,
                  int maxBackups) {
  SlotInfo info;
  if (storage.empty() || !isValidSlotKey(key))
    return info;
  info.validKey = true;
  try {
    const fs::path target = slotFilePath(storage, key);
    std::error_code ec;
    for (int i = 1; i <= maxBackups; ++i) {
      std::error_code bEc;
      if (fs::is_regular_file(backupFilePath(target, i), bEc) && !bEc)
        ++info.backups;
    }

    bool needBackupCheck = true;
    if (fs::is_regular_file(target, ec) && !ec) {
      info.exists = true;
      std::string raw;
      uint64_t payloadSize = 0;
      if (!readAllBytes(target, raw) ||
          decodeSlotEnvelope(raw, nullptr, &payloadSize) ==
              EnvelopeStatus::Corrupt) {
        info.corrupted = true;
        info.size = 0;
      } else {
        info.size = payloadSize;
        needBackupCheck = false;
      }
    }

    if (needBackupCheck) {
      for (int i = 1; i <= maxBackups; ++i) {
        const fs::path bak = backupFilePath(target, i);
        std::error_code bEc;
        if (!fs::is_regular_file(bak, bEc) || bEc)
          continue;
        std::string raw;
        if (readAllBytes(bak, raw) &&
            decodeSlotEnvelope(raw) != EnvelopeStatus::Corrupt) {
          info.recovered = true;
          break;
        }
      }
    }
  } catch (...) {
  }
  return info;
}

} // namespace fr
