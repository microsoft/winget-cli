// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
#include "pch.h"
#include "TestCommon.h"
#include "TestHooks.h"
#include <ISource.h>
#include <AppInstallerRuntime.h>
#include <AppInstallerStrings.h>
#include <Microsoft/PredefinedInstalledSourceFactory.h>
#include <Microsoft/ARPHelper.h>
#include <Microsoft/SQLiteIndexSource.h>

using namespace std::string_literals;
using namespace std::string_view_literals;
using namespace TestCommon;
using namespace AppInstaller;
using namespace AppInstaller::Manifest;
using namespace AppInstaller::Repository;
using namespace AppInstaller::Runtime;
using namespace AppInstaller::Utility;

using SQLiteIndex = AppInstaller::Repository::Microsoft::SQLiteIndex;
using SQLiteIndexSource = AppInstaller::Repository::Microsoft::SQLiteIndexSource;
using Factory = AppInstaller::Repository::Microsoft::PredefinedInstalledSourceFactory;
using ARPHelper = AppInstaller::Repository::Microsoft::ARPHelper;

constexpr std::string_view s_TestScope = "TestScope"sv;

struct ARPEntry
{
    ARPEntry(std::string entryName) : EntryName(std::move(entryName)) {}
    ARPEntry(std::string entryName, std::optional<std::string> displayName, std::optional<std::string> displayVersion, bool systemComponent = false) :
        EntryName(std::move(entryName)), DisplayName(std::move(displayName)), DisplayVersion(std::move(displayVersion)), SystemComponent(systemComponent) {}

    std::string EntryName;
    std::optional<std::string> DisplayName;
    std::optional<std::string> DisplayVersion;
    std::optional<std::string> Publisher;
    std::optional<std::string> InstallLocation;
    std::optional<std::string> UninstallString;
    std::optional<std::string> QuietUninstallString;
    std::optional<bool> WindowsInstaller;
    std::optional<bool> SystemComponent;
};

void AddARPValueToKey(HKEY key, const std::wstring& name, const std::optional<std::string>& value)
{
    if (value)
    {
        SetRegistryValue(key, name, ConvertToUTF16(value.value()));
    }
}

void AddARPValueToKey(HKEY key, const std::wstring& name, const std::optional<bool>& value)
{
    if (value)
    {
        SetRegistryValue(key, name, (value.value() ? 1 : 0));
    }
}

void AddARPEntryToKey(HKEY key, const ARPHelper& helper, const ARPEntry& entry)
{
    auto subkey = RegCreateVolatileSubKey(key, ConvertToUTF16(entry.EntryName));

#define ADD_ARP_VALUE(_name_) AddARPValueToKey(subkey.get(), helper._name_, entry._name_)
    ADD_ARP_VALUE(DisplayName);
    ADD_ARP_VALUE(DisplayVersion);
    ADD_ARP_VALUE(Publisher);
    ADD_ARP_VALUE(InstallLocation);
    ADD_ARP_VALUE(UninstallString);
    ADD_ARP_VALUE(QuietUninstallString);
    ADD_ARP_VALUE(WindowsInstaller);
    ADD_ARP_VALUE(SystemComponent);
#undef ADD_ARP_VALUE
}

void AddARPEntriesToKey(HKEY key, const ARPHelper& helper, const std::vector<ARPEntry>& entries)
{
    for (const auto& entry : entries)
    {
        AddARPEntryToKey(key, helper, entry);
    }
}

SQLiteIndex::MetadataResult::const_iterator Find(const SQLiteIndex::MetadataResult& metadata, PackageVersionMetadata value)
{
    return std::find_if(metadata.begin(), metadata.end(), [value](const auto& m) { return m.first == value; });
}

void VerifyInstalledType(const SQLiteIndex::MetadataResult& metadata, InstallerTypeEnum type)
{
    auto itr = Find(metadata, PackageVersionMetadata::InstalledType);
    REQUIRE(itr != metadata.end());
    REQUIRE(ConvertToInstallerTypeEnum(itr->second) == type);
}

void VerifyTestScope(const SQLiteIndex::MetadataResult& metadata)
{
    auto itr = Find(metadata, PackageVersionMetadata::InstalledScope);
    REQUIRE(itr != metadata.end());
    REQUIRE(itr->second == s_TestScope);
}

void VerifyMetadataString(const SQLiteIndex::MetadataResult& metadata, PackageVersionMetadata pvm, const std::optional<std::string>& value)
{
    auto itr = Find(metadata, pvm);
    if (value)
    {
        REQUIRE(itr != metadata.end());
        REQUIRE(itr->second == value.value());
    }
    else
    {
        REQUIRE(itr == metadata.end());
    }
}

void VerifyEntryAgainstIndex(const SQLiteIndex& index, SQLiteIndex::IdType manifestId, const ARPEntry& entry, std::optional<InstallerTypeEnum> installedType = {})
{
    REQUIRE(index.GetPropertyByPrimaryId(manifestId, PackageVersionProperty::Name) == entry.DisplayName);
    REQUIRE(index.GetPropertyByPrimaryId(manifestId, PackageVersionProperty::Version) == entry.DisplayVersion);

    REQUIRE(index.GetMultiPropertyByPrimaryId(manifestId, PackageVersionMultiProperty::PackageFamilyName).empty());
    auto productCodes = index.GetMultiPropertyByPrimaryId(manifestId, PackageVersionMultiProperty::ProductCode);
    REQUIRE(productCodes.size() == 1);
    REQUIRE(productCodes[0] == FoldCase(static_cast<std::string_view>(entry.EntryName)));

    auto metadata = index.GetMetadataByManifestId(manifestId);

    VerifyInstalledType(metadata, installedType.value_or(entry.WindowsInstaller.value_or(false) ? InstallerTypeEnum::Msi : InstallerTypeEnum::Exe));
    VerifyTestScope(metadata);
    VerifyMetadataString(metadata, PackageVersionMetadata::Publisher, entry.Publisher);
    VerifyMetadataString(metadata, PackageVersionMetadata::InstalledLocation, entry.InstallLocation);
    VerifyMetadataString(metadata, PackageVersionMetadata::StandardUninstallCommand, entry.UninstallString);
    VerifyMetadataString(metadata, PackageVersionMetadata::SilentUninstallCommand, entry.QuietUninstallString);
}

std::shared_ptr<ISource> CreatePredefinedInstalledSource(Factory::Filter filter = Factory::Filter::None)
{
    SourceDetails details;
    details.Type = Factory::Type();
    details.Arg = Factory::FilterToString(filter);

    TestProgress progress;

    auto factory = Factory::Create();
    return factory->Create(details)->Open(progress);
}

SQLiteIndex CreateMemoryIndex()
{
    return SQLiteIndex::CreateNew(SQLITE_MEMORY_DB_CONNECTION_TARGET, SQLite::Version::Latest(), SQLiteIndex::CreateOptions::SupportPathless);
}

TEST_CASE("ARPHelper_GetARPForArchitecture", "[arphelper][list]")
{
    auto systemArch = GetSystemArchitecture();

    ARPHelper helper;

    auto nativeMachineKey = helper.GetARPKey(ScopeEnum::Machine, systemArch);
    REQUIRE(nativeMachineKey);
}

TEST_CASE("ARPHelper_GetBoolValue_DoesNotExist", "[arphelper][list]")
{
    auto root = RegCreateVolatileTestRoot();
    Registry::Key key(root.get());
    std::wstring valueName = L"TestValueName";

    ARPHelper helper;

    REQUIRE_FALSE(helper.GetBoolValue(key, valueName));
}

TEST_CASE("ARPHelper_GetBoolValue_NotDword", "[arphelper][list]")
{
    auto root = RegCreateVolatileTestRoot();
    Registry::Key key(root.get());
    std::wstring valueName = L"TestValueName";

    SetRegistryValue(root.get(), valueName, L"True");

    ARPHelper helper;

    REQUIRE_FALSE(helper.GetBoolValue(key, valueName));
}

TEST_CASE("ARPHelper_GetBoolValue_Zero", "[arphelper][list]")
{
    auto root = RegCreateVolatileTestRoot();
    Registry::Key key(root.get());
    std::wstring valueName = L"TestValueName";

    SetRegistryValue(root.get(), valueName, 0);

    ARPHelper helper;

    REQUIRE_FALSE(helper.GetBoolValue(key, valueName));
}

TEST_CASE("ARPHelper_GetBoolValue_One", "[arphelper][list]")
{
    auto root = RegCreateVolatileTestRoot();
    Registry::Key key(root.get());
    std::wstring valueName = L"TestValueName";

    SetRegistryValue(root.get(), valueName, 1);

    ARPHelper helper;

    REQUIRE(helper.GetBoolValue(key, valueName));
}

TEST_CASE("ARPHelper_GetBoolValue_FortyTwo", "[arphelper][list]")
{
    auto root = RegCreateVolatileTestRoot();
    Registry::Key key(root.get());
    std::wstring valueName = L"TestValueName";

    SetRegistryValue(root.get(), valueName, 42);

    ARPHelper helper;

    REQUIRE(helper.GetBoolValue(key, valueName));
}

TEST_CASE("ARPHelper_DetermineVersion_DisplayVersion", "[arphelper][list]")
{
    auto root = RegCreateVolatileTestRoot();
    Registry::Key key(root.get());

    ARPHelper helper;

    SetRegistryValue(root.get(), helper.DisplayVersion, L"1.0");
    SetRegistryValue(root.get(), helper.Version, 0x0207002A);
    SetRegistryValue(root.get(), helper.VersionMajor, 3);
    SetRegistryValue(root.get(), helper.VersionMinor, 14);

    auto result = helper.DetermineVersion(key);
    REQUIRE(result == "1.0");
}

TEST_CASE("ARPHelper_DetermineVersion_Version", "[arphelper][list]")
{
    auto root = RegCreateVolatileTestRoot();
    Registry::Key key(root.get());

    ARPHelper helper;

    SetRegistryValue(root.get(), helper.Version, 0x0207002A);
    SetRegistryValue(root.get(), helper.VersionMajor, 3);
    SetRegistryValue(root.get(), helper.VersionMinor, 14);

    auto result = helper.DetermineVersion(key);
    REQUIRE(result == "3.14");
}

TEST_CASE("ARPHelper_DetermineVersion_VersionMajorMinor", "[arphelper][list]")
{
    auto root = RegCreateVolatileTestRoot();
    Registry::Key key(root.get());

    ARPHelper helper;

    SetRegistryValue(root.get(), helper.VersionMajor, 3);
    SetRegistryValue(root.get(), helper.VersionMinor, 14);

    auto result = helper.DetermineVersion(key);
    REQUIRE(result == "3.14");
}

TEST_CASE("ARPHelper_DetermineVersion_Unknown", "[arphelper][list]")
{
    auto root = RegCreateVolatileTestRoot();
    Registry::Key key(root.get());

    ARPHelper helper;

    auto result = helper.DetermineVersion(key);
    REQUIRE(result == Version::CreateUnknown().ToString());
}

TEST_CASE("ARPHelper_PopulateIndexFromARP_UpgradeCodes", "[arphelper][list]")
{
    ARPHelper helper;
    auto arpRoot = RegCreateVolatileTestRoot();
    ARPEntry entry("{FECAFEB5-8D0E-4AE4-8FA0-745BAA835C35}", "Test MSI", "1.0");
    entry.WindowsInstaller = true;
    AddARPEntryToKey(arpRoot.get(), helper, entry);
    TestHook::SetGetARPKey_Override arpOverride([&](ScopeEnum, Architecture architecture)
        {
            return architecture == GetApplicableArchitectures().front() ? Registry::Key(arpRoot.get()) : Registry::Key{};
        });

    auto upgradeCodesRoot = RegCreateVolatileTestRoot();
    auto upgradeCode = RegCreateVolatileSubKey(upgradeCodesRoot.get(), L"11111111222233334444555555555555");
    SetRegistryValue(upgradeCode.get(), L"5BEFACEFE0D84EA4F80A47B5AA38C553", L"");
    size_t readCount = 0;
    bool failFirstRead = false;
    Registry::Key retryUpgradeCodesKey;
    TestHook::SetGetUpgradeCodesKey_Override upgradeCodesOverride([&]()
        {
            ++readCount;
            if (failFirstRead && readCount == 1)
            {
                return Registry::Key{};
            }
            if (readCount > 1 && retryUpgradeCodesKey)
            {
                return retryUpgradeCodesKey;
            }
            return Registry::Key(upgradeCodesRoot.get());
        });

    SearchRequest request;
    request.Inclusions.emplace_back(PackageMatchField::UpgradeCode, MatchType::Exact, "{11111111-2222-3333-4444-555555555555}");
    auto index = CreateMemoryIndex();

    SECTION("Both scopes share one read per index")
    {
        helper.PopulateIndexFromARP(index, ScopeEnum::Unknown);
        REQUIRE(readCount == 1);
        REQUIRE(index.Search(request).Matches.size() == 2);

        auto rebuiltIndex = CreateMemoryIndex();
        helper.PopulateIndexFromARP(rebuiltIndex, ScopeEnum::Unknown);
        REQUIRE(readCount == 2);
        REQUIRE(rebuiltIndex.Search(request).Matches.size() == 2);
    }

    SECTION("The user scope retries if the machine scope could not read the key")
    {
        failFirstRead = true;
        helper.PopulateIndexFromARP(index, ScopeEnum::Unknown);
        REQUIRE(readCount == 2);
        REQUIRE(index.Search({}).Matches.size() == 2);
        auto result = index.Search(request);
        REQUIRE(result.Matches.size() == 1);
        VerifyMetadataString(index.GetMetadataByManifestId(result.Matches[0].first), PackageVersionMetadata::InstalledScope, "User");
    }

    SECTION("The user scope retries if a read fails partway through")
    {
        const std::string_view unreadableUpgradeCodeName = "66666666777788889999000000000000"sv;
        auto unreadableUpgradeCode = RegCreateVolatileSubKey(upgradeCodesRoot.get(), Utility::ConvertToUTF16(unreadableUpgradeCodeName));
        SetRegistryValue(unreadableUpgradeCode.get(), L"5BEFACEFE0D84EA4F80A47B5AA38C553", L"");
        TestHook::SetBeforeReadUpgradeCode_Override beforeReadUpgradeCodeOverride([&](std::string_view upgradeCodeName)
            {
                THROW_HR_IF(E_FAIL, upgradeCodeName == unreadableUpgradeCodeName);
            });

        auto emptyRetryUpgradeCodesRoot = RegCreateVolatileTestRoot();
        retryUpgradeCodesKey = Registry::Key(emptyRetryUpgradeCodesRoot.get());

        helper.PopulateIndexFromARP(index, ScopeEnum::Unknown);
        REQUIRE(readCount == 2);
        REQUIRE(index.Search({}).Matches.size() == 2);
        auto result = index.Search(request);
        REQUIRE(result.Matches.size() == 1);
        VerifyMetadataString(index.GetMetadataByManifestId(result.Matches[0].first), PackageVersionMetadata::InstalledScope, "Machine");
    }

    SECTION("A single scope reads the key once")
    {
        const auto scope = GENERATE(ScopeEnum::Machine, ScopeEnum::User);
        CAPTURE(scope);
        helper.PopulateIndexFromARP(index, scope);
        REQUIRE(readCount == 1);
        REQUIRE(index.Search({}).Matches.size() == 1);
        auto result = index.Search(request);
        REQUIRE(result.Matches.size() == 1);
        VerifyMetadataString(index.GetMetadataByManifestId(result.Matches[0].first), PackageVersionMetadata::InstalledScope, std::string{ ScopeToString(scope) });
    }
}

TEST_CASE("ARPHelper_PopulateIndexFromKey_Single", "[arphelper][list]")
{
    auto root = RegCreateVolatileTestRoot();
    Registry::Key key(root.get());

    ARPHelper helper;

    // Create a single ARP entry under the root
    ARPEntry entry(GENERATE(
        "{FECAFEB5-8D0E-4AE4-8FA0-745BAA835C35}",
        "{fecafeb5-8d0e-4ae4-8fa0-745baa835c35}",
        "{FeCaFeB5-8d0E-4aE4-8fA0-745bAa835c35}"));

    entry.DisplayName = "Test Name";
    entry.DisplayVersion = "1.2";
    entry.Publisher = "Test Publisher";
    entry.InstallLocation = "TestLocation";
    entry.UninstallString = "Test Uninstall";
    entry.QuietUninstallString = "Test Quiet Uninstall";
    entry.WindowsInstaller = GENERATE(false, true);

    AddARPEntryToKey(root.get(), helper, entry);

    auto index = CreateMemoryIndex();
    helper.PopulateIndexFromKey(index, key, s_TestScope, "TestArchitecture");

    auto result = index.Search({});

    REQUIRE(result.Matches.size() == 1);
    VerifyEntryAgainstIndex(index, result.Matches[0].first, entry);
}

TEST_CASE("ARPHelper_PopulateIndexFromKey_InvalidMsiProductCode", "[arphelper][list]")
{
    const auto productCode = GENERATE(
        "SingleEntry",
        "package.msi",
        "C:/Packages/package.msi",
        "//server/share/package.msi",
        "{BUILDING-8D0E-4AE4-8FA0-745BAA835C35}",
        "FECAFEB5-8D0E-4AE4-8FA0-745BAA835C35",
        "{FECAFEB58D0E4AE48FA0745BAA835C35}",
        "{FECAFEB5_8D0E-4AE4-8FA0-745BAA835C35}",
        "{FECAFEB5-8D0E-4AE4-8FA0-745BAA835C35",
        "{FECAFEB5-8D0E-4AE4-8FA0-745BAA835C35}.msi",
        "{FECAFEB5-8D0E-4AE4-8FA0-745BAA835C35} /quiet");
    const bool windowsInstaller = GENERATE(false, true);
    CAPTURE(productCode, windowsInstaller);

    auto root = RegCreateVolatileTestRoot();
    Registry::Key key(root.get());
    ARPHelper helper;

    ARPEntry entry(productCode, "Test Name", "1.2");
    entry.WindowsInstaller = windowsInstaller;
    entry.UninstallString = "Test Uninstall";
    entry.QuietUninstallString = "Test Quiet Uninstall";
    AddARPEntryToKey(root.get(), helper, entry);

    ARPEntry validEntry("{01234567-89AB-CDEF-0123-456789ABCDEF}", "Valid MSI", "1.0");
    validEntry.WindowsInstaller = true;
    AddARPEntryToKey(root.get(), helper, validEntry);

    auto index = CreateMemoryIndex();
    helper.PopulateIndexFromKey(index, key, s_TestScope, "TestArchitecture");

    REQUIRE(index.Search({}).Matches.size() == 2);

    SearchRequest request;
    request.Query = RequestMatch(MatchType::Exact, validEntry.EntryName);
    auto result = index.Search(request);
    REQUIRE(result.Matches.size() == 1);
    VerifyEntryAgainstIndex(index, result.Matches[0].first, validEntry);

    request.Query = RequestMatch(MatchType::Exact, entry.EntryName);
    result = index.Search(request);
    REQUIRE(result.Matches.size() == 1);
    VerifyEntryAgainstIndex(index, result.Matches[0].first, entry, InstallerTypeEnum::Exe);
}

TEST_CASE("ARPHelper_PopulateIndexFromKey_SingleValid", "[arphelper][list]")
{
    auto root = RegCreateVolatileTestRoot();
    Registry::Key key(root.get());

    ARPHelper helper;

    // Create a single ARP entry under the root
    ARPEntry entry("SingleEntry");

    entry.DisplayName = "Test Name";
    entry.DisplayVersion = "1.2";
    entry.Publisher = "Test Publisher";
    entry.InstallLocation = "TestLocation";
    entry.UninstallString = "Test Uninstall";
    entry.QuietUninstallString = "Test Quiet Uninstall";
    entry.WindowsInstaller = false;

    AddARPEntryToKey(root.get(), helper, entry);

    // Name and version must exist, as well as not being a system component.
    AddARPEntriesToKey(root.get(), helper, {
        { "ValidButIsSystemComponent", "A", "0.1", true },
        { "NoName", {}, "0.2" },
        { "Nothing" },
        });

    auto index = CreateMemoryIndex();
    helper.PopulateIndexFromKey(index, key, s_TestScope, "TestArchitecture");

    auto result = index.Search({});

    REQUIRE(result.Matches.size() == 1);
    VerifyEntryAgainstIndex(index, result.Matches[0].first, entry);
}

TEST_CASE("ARPHelper_PopulateIndexFromKey_Two", "[arphelper][list]")
{
    auto root = RegCreateVolatileTestRoot();
    Registry::Key key(root.get());

    ARPHelper helper;

    ARPEntry entry1("{FECAFEB5-8D0E-4AE4-8FA0-745BAA835C35}");
    entry1.DisplayName = "Test Name";
    entry1.DisplayVersion = "1.2";
    entry1.Publisher = "Test Publisher";
    entry1.InstallLocation = "TestLocation";
    entry1.UninstallString = "Test Uninstall";
    entry1.QuietUninstallString = "Test Quiet Uninstall";
    entry1.WindowsInstaller = true;

    ARPEntry entry2("SecondEntry");
    entry2.DisplayName = "Different Test Name";
    entry2.DisplayVersion = "31.4";
    entry2.Publisher = "Different Test Publisher";
    entry2.InstallLocation = "DifferentTestLocation";
    entry2.UninstallString = "Different Test Uninstall";
    entry2.QuietUninstallString = "Different Test Quiet Uninstall";

    AddARPEntryToKey(root.get(), helper, entry1);
    AddARPEntryToKey(root.get(), helper, entry2);

    auto index = CreateMemoryIndex();
    helper.PopulateIndexFromKey(index, key, s_TestScope, "TestArchitecture");

    REQUIRE(index.Search({}).Matches.size() == 2);

    SearchRequest request;
    request.Query = RequestMatch(MatchType::Exact, entry1.EntryName);
    auto result = index.Search(request);

    REQUIRE(result.Matches.size() == 1);
    VerifyEntryAgainstIndex(index, result.Matches[0].first, entry1);

    request.Query = RequestMatch(MatchType::Exact, entry2.EntryName);
    result = index.Search(request);

    REQUIRE(result.Matches.size() == 1);
    VerifyEntryAgainstIndex(index, result.Matches[0].first, entry2);
}

TEST_CASE("PredefinedInstalledSource_Create", "[installed][list]")
{
    auto source = CreatePredefinedInstalledSource();
}

TEST_CASE("PredefinedInstalledSource_Search", "[installed][list]")
{
    auto source = CreatePredefinedInstalledSource();

    SearchRequest request;

    auto results = source->Search(request);

    REQUIRE_FALSE(results.Matches.empty());
}

std::string GetDatabaseIdentifier(const std::shared_ptr<Repository::ISource>& source)
{
    return reinterpret_cast<SQLiteIndexSource*>(source->CastTo(ISourceType::SQLiteIndexSource))->GetIndex().GetDatabaseIdentifier();
}

void RequirePackagesHaveSameNames(std::shared_ptr<ISource>& source1, std::shared_ptr<ISource>& source2)
{
    auto result1 = source1->Search({});
    REQUIRE(!result1.Matches.empty());

    // Ensure that all packages have the same name values
    for (const auto& match : result1.Matches)
    {
        std::string packageId = match.Package->GetProperty(PackageProperty::Id).get();
        INFO(packageId);

        SearchRequest id2;
        id2.Inclusions.emplace_back(PackageMatchFilter{ PackageMatchField::Id, MatchType::CaseInsensitive, packageId });
        auto result2 = source2->Search(id2);
        REQUIRE(result2.Matches.size() == 1);
        REQUIRE(match.Package->GetProperty(PackageProperty::Name) == result2.Matches[0].Package->GetProperty(PackageProperty::Name));
    }
}

TEST_CASE("PredefinedInstalledSource_Create_Cached", "[installed][list][installed-cache]")
{
    auto source1 = CreatePredefinedInstalledSource();
    auto source2 = CreatePredefinedInstalledSource();

    // Ensure the same identifier (which should mean the cache was not updated)
    REQUIRE(
        GetDatabaseIdentifier(source1)
        ==
        GetDatabaseIdentifier(source2)
    );

    RequirePackagesHaveSameNames(source1, source2);
    RequirePackagesHaveSameNames(source2, source1);
}

TEST_CASE("PredefinedInstalledSource_Create_ForceCacheUpdate", "[installed][list][installed-cache]")
{
    auto source1 = CreatePredefinedInstalledSource();
    auto source2 = CreatePredefinedInstalledSource(Factory::Filter::NoneWithForcedCacheUpdate);

    // Ensure different identifier (which should mean the cache was updated)
    REQUIRE(
        GetDatabaseIdentifier(source1)
        !=
        GetDatabaseIdentifier(source2)
    );

    RequirePackagesHaveSameNames(source1, source2);
    RequirePackagesHaveSameNames(source2, source1);
}

TEST_CASE("PredefinedInstalledSource_Create_ForceCacheUpdate_StillCached", "[installed][list][installed-cache]")
{
    auto source1 = CreatePredefinedInstalledSource();
    auto source2 = CreatePredefinedInstalledSource(Factory::Filter::NoneWithForcedCacheUpdate);
    auto source3 = CreatePredefinedInstalledSource();

    CAPTURE(GetDatabaseIdentifier(source1), GetDatabaseIdentifier(source2), GetDatabaseIdentifier(source3));

    // Ensure different identifier (which should mean the cache was updated)
    REQUIRE(
        GetDatabaseIdentifier(source1)
        !=
        GetDatabaseIdentifier(source2)
    );

    // Ensure the same identifier (which should mean the cache was not updated)
    REQUIRE(
        GetDatabaseIdentifier(source2)
        ==
        GetDatabaseIdentifier(source3)
    );
}
