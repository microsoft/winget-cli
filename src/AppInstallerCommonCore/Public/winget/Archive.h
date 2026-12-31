// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
#pragma once
#include <filesystem>

namespace AppInstaller
{
    struct IProgressCallback;
}

namespace AppInstaller::Archive
{
    enum class ExtractionMethod
    {
        // Default archive extraction method is ShellApi.
        ShellApi,
        Tar,
    };

    HRESULT TryExtractArchive(const std::filesystem::path& archivePath, const std::filesystem::path& destPath);

    // Validates the tar listing and extracts into a new directory beside the archive.
    // extractedPath is set on success; partial extraction is removed on failure.
    HRESULT TryExtractTarArchive(const std::filesystem::path& archivePath, std::filesystem::path& extractedPath, IProgressCallback* progress = nullptr);

    // Best-effort cleanup of a directory created by TryExtractTarArchive.
    void RemoveExtractionDirectory(const std::filesystem::path& path) noexcept;

    bool ScanZipFile(const std::filesystem::path& zipPath);
}
