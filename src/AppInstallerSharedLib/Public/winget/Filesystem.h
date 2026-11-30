// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
#pragma once
#include <AppInstallerStrings.h>
#include <filesystem>
#include <map>
#include <optional>
#include <string_view>
#include <type_traits>
#include <vector>
#include <shtypes.h>

using namespace std::chrono_literals;

namespace AppInstaller::Filesystem
{
    // Holds a UTF16 path with preferred directory separators; string() returns UTF8, wstring() returns UTF16.
    struct NormalizedPath
    {
        NormalizedPath() = default;

        NormalizedPath(const char* value) : NormalizedPath(std::string_view{ value }) {}
        NormalizedPath(std::string_view value) { *this = value; }

        NormalizedPath& operator=(const char* value) { return *this = std::string_view{ value }; }

        NormalizedPath& operator=(std::string_view value)
        {
            m_path = AppInstaller::Utility::ConvertToUTF16(AppInstaller::Utility::NormalizedString{ value });
            m_path.make_preferred();
            return *this;
        }

        std::string string() const { return m_path.u8string(); }
        std::wstring wstring() const { return m_path.wstring(); }
        const std::filesystem::path& get() const { return m_path; }

    private:
        std::filesystem::path m_path;
    };

    // Checks if the file system at path supports named streams/ADS
    bool SupportsNamedStreams(const std::filesystem::path& path);

    // Checks if the file system at path supports hard links
    bool SupportsHardLinks(const std::filesystem::path& path);

    // Checks if the file system at path support reparse points
    bool SupportsReparsePoints(const std::filesystem::path& path);

    // Checks whether a relative path escapes its base directory.
    bool PathEscapesBaseDirectory(const std::filesystem::path& relativePath);

    // Checks a UTF-8 relative path.
    bool PathEscapesBaseDirectory(std::string_view relativePath);

    // Ensures string inputs use the UTF-8 overload.
    template <typename T, std::enable_if_t<std::is_convertible_v<const T&, std::string_view>, int> = 0>
    bool PathEscapesBaseDirectory(const T& relativePath)
    {
        return PathEscapesBaseDirectory(std::string_view{ relativePath });
    }

    // Checks if any part of the path, other than "." and "..", is changed or rejected by Utility::MakeSuitablePathPart.
    bool PathHasUnsuitableParts(const std::filesystem::path& relativePath);

    // Renames the file to a new path.
    void RenameFile(const std::filesystem::path& from, const std::filesystem::path& to);

    // Creates a hardlink at linkPath pointing to targetPath.
    // Returns true if successful, false if hardlinks are not supported or creation failed.
    bool CreateHardlink(const std::filesystem::path& target, const std::filesystem::path& link);

    // Creates a symlink that points to the target path.
    bool CreateSymlink(const std::filesystem::path& target, const std::filesystem::path& link);

    // Verifies that a symlink points to the target path.
    bool VerifySymlink(const std::filesystem::path& symlink, const std::filesystem::path& target);

    // Appends the .exe extension to the path if not present.
    void AppendExtension(std::filesystem::path& value, const std::string& extension);

    // Checks if the path is a symlink and exists.
    bool SymlinkExists(const std::filesystem::path& symlinkPath);
    bool CreateSymlink(const std::filesystem::path& path, const std::filesystem::path& target);

    // Get expanded file system path.
    std::filesystem::path GetExpandedPath(const std::string& path);

    // If `source` begins with all of `prefix`, replace that with `replacement`.
    // Returns true if replacement happened, false otherwise.
    bool ReplaceCommonPathPrefix(std::filesystem::path& source, const std::filesystem::path& prefix, std::string_view replacement);

    // Gets the path of a known folder.
    std::filesystem::path GetKnownFolderPath(const KNOWNFOLDERID& id);

    // Verifies that the paths are on the same volume.
    bool IsSameVolume(const std::filesystem::path& path1, const std::filesystem::path& path2);

    // Verifies if 'path' has parent equal to 'parentPath'
    bool IsParentPath(const std::filesystem::path& path, const std::filesystem::path& parentPath);

    // The principal that an ACE applies to.
    enum class ACEPrincipal : uint32_t
    {
        CurrentUser,
        Admins,
        System,
    };

    // The permissions granted to a specific ACE.
    enum class ACEPermissions : uint32_t
    {
        // This is not "Deny All", but rather, "Not mentioned"
        None = 0x0,
        Read = 0x1,
        Write = 0x2,
        Execute = 0x4,
        ReadWrite = Read | Write,
        ReadExecute = Read | Execute,
        ReadWriteExecute = Read | Write | Execute,
        // All means that full control will be granted
        All = 0xFFFFFFFF
    };

    DEFINE_ENUM_FLAG_OPERATORS(ACEPermissions);

    // Information about a path that we use and how to set it up.
    struct PathDetails
    {
        std::filesystem::path Path;
        // Default to creating the directory with inherited ownership and permissions
        bool Create = true;
        std::optional<ACEPrincipal> Owner;
        std::map<ACEPrincipal, ACEPermissions> ACL;

        // Shorthand for setting Owner and giving them ACEPermissions::All
        void SetOwner(ACEPrincipal owner);

        // Determines if the ACL needs to be applied.
        bool ShouldApplyACL() const;

        // Applies the ACL unconditionally.
        void ApplyACL() const;
    };

    // Initializes from the given details and returns the path to it.
    // The path is moved out of the details.
    std::filesystem::path InitializeAndGetPathTo(PathDetails&& details);

    // Gets the path to the requested location.
    template <class PathEnum>
    std::filesystem::path GetPathTo(PathEnum path, bool forDisplay = false)
    {
        return InitializeAndGetPathTo(GetPathDetailsFor(path, forDisplay));
    }

    // A shared path.
    enum class PathName
    {
        // Local state root that is specifically unpackaged (even if used from a packaged process).
        UnpackagedLocalStateRoot,
        // Local settings root that is specifically unpackaged (even if used from a packaged process).
        UnpackagedSettingsRoot,
    };

    // Gets the PathDetails used for the given path.
    // This is exposed primarily to allow for testing, GetPathTo should be preferred.
    PathDetails GetPathDetailsFor(PathName path, bool forDisplay = false);

    // Gets the path to the executable for the given process.
    std::filesystem::path GetExecutablePathForProcess(HANDLE process);

    // Information about a specific file.
    struct FileInfo
    {
        std::filesystem::path Path;
        std::filesystem::file_time_type LastWriteTime{};
        uintmax_t Size = 0;
    };

    // Gets the FileInfo for each regular file directly under the given directory.
    std::vector<FileInfo> GetFileInfoFor(const std::filesystem::path& directory);

    // Limitations on a set of files.
    // Any value that is 0 is treated as no limit.
    struct FileLimits
    {
        std::chrono::hours Age = 0h;
        uint32_t TotalSizeInMB = 0;
        size_t Count = 0;
    };

    // Modifies the given files to only include those that exceed the limits that are provided.
    void FilterToFilesExceedingLimits(std::vector<FileInfo>& files, const FileLimits& limits);

    // Writes the given string to the file handle, handling partial writes.
    void WriteStringToFile(HANDLE fileHandle, std::string_view content);
}
