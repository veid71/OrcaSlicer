#ifndef slic3r_Format_ResourcePathUtils_hpp_
#define slic3r_Format_ResourcePathUtils_hpp_

#include <algorithm>
#include <boost/filesystem/path.hpp>
#include <boost/filesystem/operations.hpp>
#include <boost/filesystem/directory.hpp>
#include <boost/nowide/fstream.hpp>
#include <boost/system/error_code.hpp>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <ios>
#include <string>
#include <vector>

#include <boost/filesystem.hpp>
#include <boost/log/trivial.hpp>

namespace Slic3r {
namespace resource_path {

inline std::string ascii_lower_copy(const std::string& value)
{
    std::string lowered;
    lowered.reserve(value.size());
    for (unsigned char ch : value)
        lowered.push_back(static_cast<char>(std::tolower(ch)));
    return lowered;
}

inline boost::filesystem::path portable_path_copy(const boost::filesystem::path& value)
{
    std::string portable = value.string();
    std::replace(portable.begin(), portable.end(), '\\', '/');
    return boost::filesystem::path(portable);
}

inline int hex_digit_value(char ch)
{
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

// Byte-level percent decoding. Per RFC 3986 the %XX byte stream is expected to be
// UTF-8 when produced from URIs / Assimp aiString; this function performs no
// transcoding, so callers must treat both input and output as raw UTF-8 bytes.
inline std::string percent_decode_copy(const std::string& value)
{
    std::string decoded;
    decoded.reserve(value.size());
    for (std::size_t i = 0; i < value.size(); ++i) {
        if (value[i] == '%' && i + 2 < value.size()) {
            const int hi = hex_digit_value(value[i + 1]);
            const int lo = hex_digit_value(value[i + 2]);
            if (hi >= 0 && lo >= 0) {
                decoded.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
        }
        decoded.push_back(value[i]);
    }
    return decoded;
}

inline std::string strip_file_uri_prefix_copy(const std::string& value)
{
    const std::string lower = ascii_lower_copy(value);
    if (lower.rfind("file://", 0) != 0)
        return value;

    std::string path = value.substr(7);
    if (ascii_lower_copy(path).rfind("localhost/", 0) == 0)
        path.erase(0, std::string("localhost").size());
    else if (!path.empty() && path.front() != '/')
        path = "//" + path;

    // file:///C:/... should become C:/..., while file:///tmp/... keeps /tmp/...
    if (path.size() >= 3 && path[0] == '/' && std::isalpha(static_cast<unsigned char>(path[1])) && path[2] == ':')
        path.erase(path.begin());
    return path;
}

inline bool file_uri_has_remote_authority(const std::string& value)
{
    const std::string lower = ascii_lower_copy(value);
    if (lower.rfind("file://", 0) != 0)
        return false;

    const std::string path = value.substr(7);
    if (path.empty() || path.front() == '/')
        return false;

    const std::size_t slash = path.find('/');
    const std::string authority = path.substr(0, slash);
    return ascii_lower_copy(authority) != "localhost";
}

inline bool looks_like_windows_absolute_path(const boost::filesystem::path& path)
{
    const std::string portable = portable_path_copy(path).string();
    return portable.size() >= 3
        && std::isalpha(static_cast<unsigned char>(portable[0]))
        && portable[1] == ':'
        && portable[2] == '/';
}

inline boost::filesystem::path filename_from_portable_path(const boost::filesystem::path& value)
{
    const boost::filesystem::path portable = portable_path_copy(value);
    return portable.filename();
}

inline boost::filesystem::path find_child_case_insensitive(
    const boost::filesystem::path& directory,
    const boost::filesystem::path& requested_name,
    const char* context)
{
    if (!boost::filesystem::exists(directory) || !boost::filesystem::is_directory(directory))
        return {};

    const std::string requested_lower = ascii_lower_copy(requested_name.filename().string());
    std::vector<boost::filesystem::path> matches;

    boost::system::error_code ec;
    for (boost::filesystem::directory_iterator it(directory, ec), end; !ec && it != end; it.increment(ec)) {
        if (ascii_lower_copy(it->path().filename().string()) == requested_lower)
            matches.push_back(it->path());
    }

    if (matches.size() == 1)
        return matches.front();

    if (matches.size() > 1) {
        BOOST_LOG_TRIVIAL(warning) << context << ": ambiguous case-insensitive resource match for "
                                   << requested_name << " in " << directory;
    }

    return {};
}

inline boost::filesystem::path resolve_existing_path_case_insensitive(
    const boost::filesystem::path& requested_path,
    const char* context = "resource_path")
{
    const boost::filesystem::path normalized_path = portable_path_copy(requested_path);

    if (normalized_path.empty())
        return {};

    if (boost::filesystem::exists(normalized_path))
        return normalized_path;

    boost::filesystem::path current;
    bool initialized = false;

    for (const boost::filesystem::path& part : normalized_path) {
        if (part == normalized_path.root_name() || part == normalized_path.root_directory()) {
            current /= part;
            initialized = true;
            continue;
        }

        if (!initialized) {
            current = boost::filesystem::current_path();
            initialized = true;
        }

        boost::filesystem::path exact = current / part;
        if (boost::filesystem::exists(exact)) {
            current = exact;
            continue;
        }

        boost::filesystem::path matched = find_child_case_insensitive(current, part, context);
        if (matched.empty())
            return {};

        BOOST_LOG_TRIVIAL(info) << context << ": resolved resource path case-insensitively from "
                                << exact << " to " << matched;
        current = matched;
    }

    return boost::filesystem::exists(current) ? current : boost::filesystem::path();
}

inline boost::filesystem::path resolve_existing_relative_path_case_insensitive(
    const boost::filesystem::path& base_dir,
    const boost::filesystem::path& resource_path,
    const char* context = "resource_path")
{
    const boost::filesystem::path requested = resource_path.is_absolute() ? resource_path : base_dir / resource_path;
    return resolve_existing_path_case_insensitive(requested, context);
}

// Model files name their resources (an OBJ's material library, textures) themselves, so a crafted
// file could point anywhere. A network path (\\host\share, //host/share) makes Windows connect to
// that host and send it the user's NTLM credentials as soon as anything touches the path, and any
// other path outside the model's folder lets the file read the user's files. Resources are
// therefore only looked up inside the folder of the model file, and every reference is checked
// lexically before the filesystem sees it.

// The largest resource file read into memory.
constexpr std::uintmax_t MAX_RESOURCE_FILE_SIZE = std::uintmax_t(256) << 20;

// True for a path to a network location: \\host\share, //host/share, and \\?\ or \\.\ device paths.
inline bool is_network_path(const std::string& value)
{
    auto is_separator = [](char c) { return c == '/' || c == '\\'; };
    return value.size() >= 2 && is_separator(value[0]) && is_separator(value[1]);
}

// True for a relative reference spelled with '/' that cannot leave the directory it is joined to:
// no root, no drive, no ".." component and no embedded NUL.
inline bool is_contained_relative_reference(const std::string& relative)
{
    if (relative.empty() || relative == "." || relative.front() == '/' || relative.find('\0') != std::string::npos ||
        (relative.size() > 1 && relative[1] == ':'))
        return false;
    for (std::size_t start = 0; start <= relative.size();) {
        std::size_t end = relative.find('/', start);
        if (end == std::string::npos)
            end = relative.size();
        if (relative.compare(start, end - start, "..") == 0)
            return false;
        start = end + 1;
    }
    return true;
}

// The part of an absolute path below base_dir, spelled with '/', if the path is spelled with
// base_dir as its prefix; empty otherwise. Touches no file.
inline std::string relative_reference_inside(const boost::filesystem::path& base_dir, const boost::filesystem::path& path)
{
    auto split = [](const boost::filesystem::path& value) {
        std::vector<std::string> parts;
        for (const boost::filesystem::path& part : portable_path_copy(value).lexically_normal())
            if (std::string name = part.generic_string(); !name.empty() && name != ".")
                parts.push_back(std::move(name));
        return parts;
    };
    const std::vector<std::string> base  = split(base_dir);
    const std::vector<std::string> parts = split(path);
    if (parts.size() <= base.size())
        return {};
    for (std::size_t i = 0; i < base.size(); ++i) {
#ifdef _WIN32
        if (ascii_lower_copy(parts[i]) != ascii_lower_copy(base[i]))
#else
        if (parts[i] != base[i])
#endif
            return {};
    }
    std::string relative;
    for (std::size_t i = base.size(); i < parts.size(); ++i)
        relative += (relative.empty() ? "" : "/") + parts[i];
    return relative;
}

// True if path, once symbolic links are followed, is strictly inside base_dir.
inline bool resolves_inside_directory(const boost::filesystem::path& base_dir, const boost::filesystem::path& path)
{
    boost::system::error_code ec;
    const boost::filesystem::path base = boost::filesystem::weakly_canonical(base_dir, ec);
    if (ec)
        return false;
    const boost::filesystem::path resolved = boost::filesystem::weakly_canonical(path, ec);
    if (ec)
        return false;
    const boost::filesystem::path relative = resolved.lexically_relative(base);
    return !relative.empty() && relative != "." && *relative.begin() != "..";
}

// Finds a reference that is_contained_relative_reference() accepted inside base_dir, matching
// names case-insensitively if needed.
inline boost::filesystem::path find_contained_resource(
    const boost::filesystem::path& base_dir,
    const std::string& relative,
    const char* context)
{
    const boost::filesystem::path resolved = resolve_existing_relative_path_case_insensitive(base_dir, relative, context);
    if (resolved.empty())
        return {};
    if (!resolves_inside_directory(base_dir, resolved)) {
        BOOST_LOG_TRIVIAL(warning) << context << ": ignoring resource " << resolved << " that links outside " << base_dir;
        return {};
    }
    return resolved;
}

// Resolves a resource a model file refers to (a path, after any URI decoding) to an existing file
// inside base_dir, the model's folder. An absolute reference is accepted if it is spelled with
// base_dir as its prefix. A reference that does not resolve there falls back to a file of the same
// name directly in base_dir. Network paths are refused outright. Returns an empty path if nothing
// is found.
inline boost::filesystem::path resolve_resource_in_directory(
    const boost::filesystem::path& base_dir,
    const std::string& reference,
    const char* context = "resource_path",
    bool allow_basename_fallback = true)
{
    if (reference.empty())
        return {};
    std::string portable = reference;
    std::replace(portable.begin(), portable.end(), '\\', '/');
    if (is_network_path(portable)) {
        BOOST_LOG_TRIVIAL(warning) << context << ": ignoring resource on a network path: " << reference;
        return {};
    }

    const boost::filesystem::path base = boost::filesystem::absolute(base_dir.empty() ? boost::filesystem::path(".") : base_dir);
    const boost::filesystem::path requested(portable);
    const bool is_absolute = requested.has_root_directory() || requested.has_root_name() || looks_like_windows_absolute_path(requested);
    const std::string relative = is_absolute ? relative_reference_inside(base, requested) : portable;

    boost::filesystem::path resolved;
    if (is_contained_relative_reference(relative))
        resolved = find_contained_resource(base, relative, context);
    if (!resolved.empty() || !allow_basename_fallback)
        return resolved;

    const std::string basename = requested.filename().generic_string();
    if (basename == relative || !is_contained_relative_reference(basename))
        return {};
    resolved = find_contained_resource(base, basename, context);
    if (!resolved.empty())
        BOOST_LOG_TRIVIAL(info) << context << ": resolved resource by basename from " << reference << " to " << resolved;
    return resolved;
}

// Reads a resource file found by the functions here, refusing one larger than MAX_RESOURCE_FILE_SIZE.
inline bool read_resource_file(const boost::filesystem::path& path, std::vector<unsigned char>& out, const char* context)
{
    out.clear();
    boost::system::error_code ec;
    const std::uintmax_t size = boost::filesystem::file_size(path, ec);
    if (ec || size == 0)
        return false;
    if (size > MAX_RESOURCE_FILE_SIZE) {
        BOOST_LOG_TRIVIAL(warning) << context << ": ignoring resource " << path << " of " << size << " bytes, more than the limit";
        return false;
    }
    boost::nowide::ifstream file(path.string(), std::ios::binary);
    if (!file.is_open())
        return false;
    out.resize(static_cast<std::size_t>(size));
    file.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(size));
    if (static_cast<std::uintmax_t>(file.gcount()) != size) {
        out.clear();
        return false;
    }
    return true;
}

// Resolve a resource path that originated outside our own code (e.g. a glTF/FBX
// material texture reference or a file:// URI inside a 3MF descriptor), as
// resolve_resource_in_directory() does. A file:// URI naming a remote host is refused.
//
// `raw_path` is expected to be UTF-8 regardless of host platform: file URIs are
// UTF-8 by spec, and Assimp aiString uses UTF-8 internally. Cross-platform
// correctness on Windows additionally relies on the process having called
// boost::nowide::nowide_filesystem() during startup (see src/BambuStudio.cpp),
// which imbues boost::filesystem::path with a UTF-8 codecvt so that
// `path(std::string)` constructs from UTF-8 byte sequences. Callers that bypass
// the main entry point (standalone CLI tools, unit tests) must reproduce that
// setup themselves before invoking this helper.
inline boost::filesystem::path resolve_external_resource_path(
    const boost::filesystem::path& base_dir,
    const std::string& raw_path,
    const char* context = "resource_path",
    bool allow_basename_fallback = true)
{
    if (raw_path.empty())
        return {};
    if (file_uri_has_remote_authority(raw_path)) {
        BOOST_LOG_TRIVIAL(warning) << context << ": ignoring file URI on a remote host: " << raw_path;
        return {};
    }
    return resolve_resource_in_directory(base_dir, percent_decode_copy(strip_file_uri_prefix_copy(raw_path)), context,
                                         allow_basename_fallback);
}

} // namespace resource_path
} // namespace Slic3r

#endif /* slic3r_Format_ResourcePathUtils_hpp_ */
