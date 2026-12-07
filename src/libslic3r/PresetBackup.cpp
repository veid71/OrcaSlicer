#include "PresetBackup.hpp"

#include "Zipper.hpp"
#include "miniz_extension.hpp"

#include <boost/algorithm/string/predicate.hpp>
#include <boost/filesystem/operations.hpp>
#include <boost/log/trivial.hpp>
#include <boost/nowide/fstream.hpp>
#include <boost/system/error_code.hpp>

#include <miniz.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <exception>
#include <functional>
#include <iterator>
#include <map>
#include <stdexcept>
#include <utility>

namespace Slic3r {

namespace fs = boost::filesystem;

namespace {

constexpr const char* kPrefix = "OrcaSlicer-presets-";
constexpr const char* kSuffix = ".zip";
// The preset folders of an account folder: PRESET_PRINTER_NAME, PRESET_FILAMENT_NAME and PRESET_PRINT_NAME, spelled
// out so this file does not need Preset.hpp.
constexpr const char* kPresetFolders[] = {"machine", "filament", "process"};
constexpr const char* kBaseFolder      = "base";

bool all_digits(const std::string& s, size_t pos, size_t count)
{
    if (pos + count > s.size())
        return false;
    return std::all_of(s.begin() + pos, s.begin() + pos + count, [](unsigned char c) { return std::isdigit(c) != 0; });
}

std::vector<std::string> split_path(const std::string& path)
{
    std::vector<std::string> parts;
    size_t                   start = 0;
    while (true) {
        const size_t slash = path.find('/', start);
        parts.emplace_back(path.substr(start, slash - start));
        if (slash == std::string::npos)
            break;
        start = slash + 1;
    }
    return parts;
}

bool is_preset_folder(const std::string& name)
{
    return std::any_of(std::begin(kPresetFolders), std::end(kPresetFolders), [&name](const char* f) { return name == f; });
}

struct Entry
{
    std::string name;
    std::string data;
};

// Whether the backup at `zip_path` holds exactly `entries`: the same names, sizes and CRCs.
bool backup_holds(const fs::path& zip_path, const std::vector<Entry>& entries)
{
    mz_zip_archive arch;
    mz_zip_zero_struct(&arch);
    if (!open_zip_reader(&arch, zip_path.string()))
        return false;
    std::map<std::string, std::pair<mz_uint64, mz_uint32>> stored;
    const mz_uint count = mz_zip_reader_get_num_files(&arch);
    for (mz_uint i = 0; i < count; ++i) {
        mz_zip_archive_file_stat stat;
        if (mz_zip_reader_file_stat(&arch, i, &stat) && !stat.m_is_directory)
            stored.emplace(stat.m_filename, std::make_pair(stat.m_uncomp_size, stat.m_crc32));
    }
    close_zip_reader(&arch);
    if (stored.size() != entries.size())
        return false;
    for (const Entry& e : entries) {
        const auto it = stored.find(e.name);
        if (it == stored.end() || it->second.first != e.data.size() ||
            it->second.second != mz_uint32(mz_crc32(MZ_CRC32_INIT, reinterpret_cast<const unsigned char*>(e.data.data()), e.data.size())))
            return false;
    }
    return true;
}

// The bare names of the regular files in `folder`.
std::vector<std::string> file_names_in(const fs::path& folder)
{
    std::vector<std::string>  names;
    boost::system::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        boost::system::error_code status_ec;
        if (fs::is_regular_file(it->status(status_ec)))
            names.emplace_back(it->path().filename().string());
    }
    return names;
}

} // namespace

std::string preset_backup_file_name(const std::tm& t)
{
    char stamp[32];
    std::snprintf(stamp, sizeof(stamp), "%04d%02d%02d-%02d%02d%02d", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min,
                  t.tm_sec);
    return std::string(kPrefix) + stamp + kSuffix;
}

bool is_preset_backup_file_name(const std::string& name)
{
    const size_t prefix = std::strlen(kPrefix);
    // prefix, YYYYMMDD, '-', HHMMSS, suffix
    if (name.size() != prefix + 8 + 1 + 6 + std::strlen(kSuffix) || name.compare(0, prefix, kPrefix) != 0)
        return false;
    return all_digits(name, prefix, 8) && name[prefix + 8] == '-' && all_digits(name, prefix + 9, 6) &&
           name.compare(prefix + 15, std::string::npos, kSuffix) == 0;
}

std::vector<std::string> preset_backups_to_prune(std::vector<std::string> file_names, size_t keep)
{
    file_names.erase(std::remove_if(file_names.begin(), file_names.end(), [](const std::string& n) { return !is_preset_backup_file_name(n); }),
                     file_names.end());
    // The time stamp is fixed width, so the newest sort last.
    std::sort(file_names.begin(), file_names.end(), std::greater<>());
    file_names.erase(std::unique(file_names.begin(), file_names.end()), file_names.end());
    keep = std::max<size_t>(keep, 1);
    if (file_names.size() <= keep)
        return {};
    return std::vector<std::string>(file_names.begin() + keep, file_names.end());
}

bool is_backed_up_preset_file(const std::string& relative_path)
{
    const std::vector<std::string> parts = split_path(relative_path);
    if (parts.size() != 3 && parts.size() != 4)
        return false;
    const std::string& account = parts[0];
    const std::string& file    = parts.back();
    if (account.empty() || account.front() == '.' || !is_preset_folder(parts[1]))
        return false;
    if (parts.size() == 4 && parts[2] != kBaseFolder)
        return false;
    return file.size() > 5 && file.front() != '.' && boost::iends_with(file, ".json");
}

std::vector<PresetBackupFile> collect_preset_backup_files(const fs::path& user_dir)
{
    std::vector<PresetBackupFile> files;
    boost::system::error_code     ec;
    for (fs::directory_iterator account(user_dir, ec), end; !ec && account != end; account.increment(ec)) {
        boost::system::error_code status_ec;
        if (!fs::is_directory(account->status(status_ec)))
            continue;
        const std::string account_name = account->path().filename().string();
        for (const char* type : kPresetFolders) {
            for (const bool base : {false, true}) {
                const fs::path    dir = base ? account->path() / type / kBaseFolder : account->path() / type;
                const std::string rel = account_name + "/" + type + (base ? std::string("/") + kBaseFolder : std::string()) + "/";
                boost::system::error_code dir_ec;
                for (fs::directory_iterator it(dir, dir_ec); !dir_ec && it != end; it.increment(dir_ec)) {
                    boost::system::error_code file_ec;
                    if (!fs::is_regular_file(it->status(file_ec)))
                        continue;
                    std::string entry = rel + it->path().filename().string();
                    if (is_backed_up_preset_file(entry))
                        files.push_back({it->path(), std::move(entry)});
                }
            }
        }
    }
    std::sort(files.begin(), files.end(), [](const PresetBackupFile& a, const PresetBackupFile& b) { return a.entry_name < b.entry_name; });
    return files;
}

PresetBackupResult write_preset_backup(const fs::path& user_dir, const fs::path& folder, const std::tm& local_time, size_t keep, bool force)
{
    PresetBackupResult        result;
    boost::system::error_code ec;
    if (folder.empty() || !fs::is_directory(folder, ec)) {
        result.status = PresetBackupResult::Status::FolderMissing;
        result.error  = ec ? ec.message() : std::string("the folder does not exist");
        return result;
    }

    std::vector<Entry> entries;
    try {
        for (const PresetBackupFile& f : collect_preset_backup_files(user_dir)) {
            boost::nowide::ifstream in(f.path.string(), std::ios::binary);
            std::string             data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            if (!in.good() && !in.eof())
                throw std::runtime_error("can't read " + f.path.string());
            entries.push_back({f.entry_name, std::move(data)});
        }
    } catch (const std::exception& ex) {
        result.error = ex.what();
        return result;
    }

    if (entries.empty()) {
        result.status = PresetBackupResult::Status::NoPresets;
        return result;
    }

    std::vector<std::string> existing = file_names_in(folder);
    std::vector<std::string> backups;
    std::copy_if(existing.begin(), existing.end(), std::back_inserter(backups), is_preset_backup_file_name);
    const auto newest = std::max_element(backups.begin(), backups.end());
    std::string written;

    if (!force && newest != backups.end() && backup_holds(folder / *newest, entries)) {
        result.status = PresetBackupResult::Status::Unchanged;
        result.file   = (folder / *newest).string();
    } else {
        const std::string name  = preset_backup_file_name(local_time);
        written = name;
        const fs::path    final_path = folder / name;
        // Not a backup's name, so an interrupted write is never taken for one, nor pruned.
        const fs::path    temp_path  = folder / (name + ".tmp");
        try {
            {
                Zipper zipper(temp_path.string());
                for (const Entry& e : entries)
                    zipper.add_entry(e.name, e.data.data(), e.data.size());
                zipper.finalize();
            }
            // The zip's last bytes reach the disk only when it is closed, and a failure there is only logged: a
            // full disk or a dropped network share would otherwise leave a broken file counted as the newest backup.
            if (!backup_holds(temp_path, entries))
                throw std::runtime_error("the backup could not be read back after writing it");
            fs::rename(temp_path, final_path);
        } catch (const std::exception& ex) {
            result.error = ex.what();
            fs::remove(temp_path, ec);
            return result;
        }
        result.status = PresetBackupResult::Status::Written;
        result.file   = final_path.string();
        existing.push_back(name);
    }

    for (const std::string& old : preset_backups_to_prune(std::move(existing), keep)) {
        // Names are local time, which can step back (end of daylight saving time, a clock correction), so the
        // backup just written may sort as an old one.
        if (old == written)
            continue;
        fs::remove(folder / old, ec);
        if (ec)
            result.prune_errors.push_back(old + (ec ? ": " + ec.message() : std::string()));
    }
    return result;
}

std::tm preset_backup_local_time(std::time_t t)
{
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    return tm;
}

} // namespace Slic3r
