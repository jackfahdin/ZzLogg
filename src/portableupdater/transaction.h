#pragma once
#include <filesystem>
#include <functional>
#include <string>
#include <stdexcept>
#include <vector>
namespace zzlogg::portable {
namespace fs = std::filesystem;
struct File { std::string path; std::uintmax_t size; std::string sha256; };
// Validation could not stop a process that still uses installed files.
// Preserve backups instead of attempting unsafe replacement underneath it.
class RollbackBlocked : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};
using Hasher = std::function<std::string(const fs::path&)>;
struct VolumeSpace { std::uintmax_t available; std::string volume; };
using SpaceQuery = std::function<VolumeSpace(const fs::path&)>;
void checkUpdateSpace(const fs::path& root, const fs::path& stage,
                      const std::vector<std::string>& oldFiles,
                      const std::vector<File>& newFiles, std::uintmax_t extraStageBytes = 0,
                      const SpaceQuery& query = {});
// Recovery is independent of the application's executable/DLLs. It verifies
// the durable journal and all backups before changing any installed file.
bool recoveryCompleted(const fs::path& root, const fs::path& backup, const Hasher& hash);
bool recoverFiles(const fs::path& root, const fs::path& backup, const Hasher& hash);
using FaultPoint = std::function<void(const char*)>;
bool safePath(const std::string& path);
void validateTreePath(const fs::path& root, const std::string& relative);
void validateTransaction(const fs::path& root, const fs::path& payload,
                         const std::vector<std::string>& oldFiles,
                         const std::vector<File>& newFiles, const Hasher& hash);
// All source bytes are verified before any installed byte is changed. On failure
// validateInstalled runs before commit and may throw to roll back. On failure
// the original owned files are restored; unknown files are never removed.
void replaceFiles(const fs::path& root, const fs::path& payload, const fs::path& backup,
                  const std::vector<std::string>& oldFiles,
                  const std::vector<File>& newFiles, const Hasher& hash,
                  const std::function<void()>& validateInstalled = {},
                  const FaultPoint& faultPoint = {});
}
