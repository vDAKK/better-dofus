#pragma once
#include <windows.h>
#include <filesystem>
#include <string>
#include <vector>

inline constexpr char ExpectedGameHash[] = "d10488734773c09658157211f51f7b1acb0acb8f52998e2dbb47e26c62150c82";
inline constexpr char ExpectedMetadataHash[] = "15ef6e495847a652e3039e754df3b140a6890b8186d5cd779ec536e27c9ed556";
std::string FileHash(const std::filesystem::path& path);
std::filesystem::path ModulePath(HMODULE module);
bool SupportedClient(const std::filesystem::path& exe);
std::filesystem::path StartupStatusPath(const std::filesystem::path& folder, DWORD pid);
void WriteStartupStatus(const std::filesystem::path& folder, DWORD pid, const std::string& status);
std::string ReadStartupStatus(const std::filesystem::path& folder, DWORD pid);
struct Handle {
    HANDLE value = nullptr;
    explicit Handle(HANDLE h = nullptr) : value(h) {}
    ~Handle() { if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    explicit operator bool() const { return value && value != INVALID_HANDLE_VALUE; }
};
