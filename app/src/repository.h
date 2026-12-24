#pragma once
#include <atomic>
#include <filesystem>
#include <string>
#include <vector>
#include <map>

namespace github {
struct Release {
 std::wstring version,digest,download,tag,asset;
 unsigned long long size=0;
};
struct LocalizedText {
 std::wstring zh,en;
 const std::wstring& current() const;
};
enum class Channel { Dev, Beta, Stable };
struct RepositoryInfo {
 Channel channel=Channel::Beta;
 LocalizedText name,description;
 std::wstring problem;
 std::string icon;
 Release release;
 bool loaded=false;
};
struct Control {
 std::atomic<bool> paused=false,cancel=false,waiting=false,stopRequested=false;
 std::atomic<int> progress=0;
};
std::wstring repositoryId(std::wstring url);
RepositoryInfo repositoryInfo(const std::wstring& id,bool details);
std::filesystem::path location(const std::wstring& id);
std::vector<std::wstring> installedRepositories();
std::wstring installed(const std::filesystem::path& exe);
bool newer(const std::wstring& latest,const std::wstring& local);
bool install(const std::filesystem::path& exe,const Release& release,Control& control,bool closeRunning);
using Running=std::map<std::filesystem::path,bool>;
void scan(Running& tools);
bool stop(const std::filesystem::path& exe);
bool running(const std::filesystem::path& exe);
void launch(HWND owner,const std::filesystem::path& exe);
}
