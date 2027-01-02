#pragma once
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace fr {
namespace fs = std::filesystem;

inline constexpr int kDefaultMaxBackups = 3;
inline constexpr int kMinAutosaveSlots = 1;
inline constexpr int kMaxAutosaveSlots = 10;

struct SlotReadResult {
  bool found = false;
  bool recovered = false;
  bool corrupted = false;
  std::string data;
  std::string error;
};

struct SlotInfo {
  bool validKey = false;
  bool exists = false;
  uint64_t size = 0;
  int backups = 0;
  bool corrupted = false;
  bool recovered = false;
};

enum class EnvelopeStatus {
  Legacy,
  Valid,
  Corrupt,
};

bool isValidSlotKey(std::string_view key);
fs::path slotFilePath(const fs::path &storage, std::string_view key);
fs::path backupFilePath(const fs::path &target, int index);

uint64_t fnv1a64(std::string_view data);
std::string encodeSlotEnvelope(std::string_view payload);
EnvelopeStatus decodeSlotEnvelope(std::string_view raw,
                                  std::string *payload = nullptr,
                                  uint64_t *payloadSize = nullptr);

bool writeFileAtomic(
    const fs::path &target, std::string_view data,
    int maxBackups = kDefaultMaxBackups, std::string *error = nullptr,
    const std::function<bool(std::string_view)> &existingValidator = {});

bool readFileWithBackup(
    const fs::path &target, int maxBackups = kDefaultMaxBackups,
    std::string *out = nullptr, bool *recovered = nullptr,
    const std::function<bool(std::string_view)> &validator = {},
    bool *corrupted = nullptr);

bool writeSlot(const fs::path &storage, std::string_view key,
               std::string_view data, int maxBackups = kDefaultMaxBackups,
               std::string *error = nullptr);

bool readSlot(const fs::path &storage, std::string_view key,
              int maxBackups = kDefaultMaxBackups,
              SlotReadResult *result = nullptr);

bool deleteSlot(const fs::path &storage, std::string_view key,
                int maxBackups = kDefaultMaxBackups);

std::vector<std::string> listSlots(const fs::path &storage);

SlotInfo slotInfo(const fs::path &storage, std::string_view key,
                  int maxBackups = kDefaultMaxBackups);

} // namespace fr
