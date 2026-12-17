#pragma once
#include <windows.h>
#include <filesystem>
#include <system_error>

namespace model {
// Reserve a sibling file so publication is a same-volume rename. A failed
// write or a locked existing output leaves the previous complete file intact.
class PendingOutput {
    std::filesystem::path finalPath, tempPath;
public:
    explicit PendingOutput(const std::filesystem::path& target) : finalPath(target) {
        if (target.has_parent_path()) std::filesystem::create_directories(target.parent_path());
        for (unsigned attempt = 0;; ++attempt) {
            tempPath = target;
            tempPath += L"." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(attempt) + L".tmp";
            HANDLE file = CreateFileW(tempPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file != INVALID_HANDLE_VALUE) {
                CloseHandle(file);
                break;
            }
            const DWORD error = GetLastError();
            if (error != ERROR_FILE_EXISTS && error != ERROR_ALREADY_EXISTS)
                throw std::system_error(error, std::system_category(), "Cannot create output");
        }
    }
    PendingOutput(const PendingOutput&) = delete;
    PendingOutput& operator=(const PendingOutput&) = delete;
    ~PendingOutput() { if (!tempPath.empty()) { std::error_code ignored; std::filesystem::remove(tempPath, ignored); } }
    const std::filesystem::path& path() const { return tempPath; }
    void publish() {
        if (!MoveFileExW(tempPath.c_str(), finalPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            throw std::system_error(GetLastError(), std::system_category(), "Cannot replace " + finalPath.string());
        tempPath.clear();
    }
};
}
