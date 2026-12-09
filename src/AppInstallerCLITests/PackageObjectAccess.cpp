// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
#include "pch.h"
#include "TestCommon.h"
#include "TestHooks.h"
#include "TestSource.h"
#include "CatalogPackage.h"
#include "PackageVersionInfo.h"
#include "PackageCatalog.h"
#include "PackageCatalogReference.h"
#include <ContextOrchestrator.h>
#include <AppInstallerErrors.h>
#pragma warning(push)
#pragma warning(disable : 4467)
#include "PackageManager.h"
#include "FindPackagesOptions.h"
#include "CreateCompositePackageCatalogOptions.h"
#include "InstallOptions.h"
#pragma warning(pop)

namespace Deployment = winrt::Microsoft::Management::Deployment;
namespace Implementation = Deployment::implementation;
namespace Collections = winrt::Windows::Foundation::Collections;

namespace
{
    struct ForeignPackageVersionInfo : winrt::implements<ForeignPackageVersionInfo, Deployment::IPackageVersionInfo>
    {
        winrt::hstring GetMetadata(Deployment::PackageVersionMetadataField) { return {}; }
        winrt::hstring Id() { return {}; }
        winrt::hstring DisplayName() { return {}; }
        winrt::hstring Version() { return {}; }
        winrt::hstring Channel() { return {}; }
        Collections::IVectorView<winrt::hstring> PackageFamilyNames() { return nullptr; }
        Collections::IVectorView<winrt::hstring> ProductCodes() { return nullptr; }
        Deployment::PackageCatalog PackageCatalog() { return nullptr; }
    };

    struct ForeignCatalogPackage : winrt::implements<ForeignCatalogPackage, Deployment::ICatalogPackage>
    {
        ForeignCatalogPackage(Deployment::PackageVersionInfo version) : m_version(std::move(version)) {}

        winrt::hstring Id() { return {}; }
        winrt::hstring Name() { return {}; }
        Deployment::PackageVersionInfo InstalledVersion() { return m_version; }
        Collections::IVectorView<Deployment::PackageVersionId> AvailableVersions() { return nullptr; }
        Deployment::PackageVersionInfo DefaultInstallVersion() { return m_version; }
        Deployment::PackageVersionInfo GetPackageVersionInfo(Deployment::PackageVersionId const&) { return m_version; }
        bool IsUpdateAvailable() { return false; }

    private:
        Deployment::PackageVersionInfo m_version;
    };

    struct UpgradeCatalogPackage : winrt::implements<UpgradeCatalogPackage, Deployment::ICatalogPackage>
    {
        UpgradeCatalogPackage(Deployment::PackageVersionInfo available, Deployment::PackageVersionInfo installed) :
            m_available(std::move(available)), m_installed(std::move(installed)) {}

        winrt::hstring Id() { return L"Test.Package"; }
        winrt::hstring Name() { return {}; }
        Deployment::PackageVersionInfo InstalledVersion() { return m_installed; }
        Collections::IVectorView<Deployment::PackageVersionId> AvailableVersions() { return nullptr; }
        Deployment::PackageVersionInfo DefaultInstallVersion() { return m_available; }
        Deployment::PackageVersionInfo GetPackageVersionInfo(Deployment::PackageVersionId const&) { return m_available; }
        bool IsUpdateAvailable() { return true; }

    private:
        Deployment::PackageVersionInfo m_available;
        Deployment::PackageVersionInfo m_installed;
    };
}

TEST_CASE("PackageObjectAccess_RejectsForeignVersions", "[COM]")
{
    auto foreignVersion = winrt::make<ForeignPackageVersionInfo>().as<Deployment::PackageVersionInfo>();

    REQUIRE_THROWS_HR(Implementation::PackageVersionInfo::GetRepositoryPackageVersion(foreignVersion), E_INVALIDARG);
    REQUIRE_THROWS_HR(Implementation::PackageVersionInfo::GetRepositoryPackageVersion(Deployment::PackageVersionInfo{ nullptr }), E_INVALIDARG);
}

TEST_CASE("PackageObjectAccess_RetainsLocalVersion", "[COM]")
{
    auto repositoryVersion = TestCommon::TestPackageVersion::Make(AppInstaller::Manifest::Manifest{});
    auto localVersion = winrt::make_self<Implementation::PackageVersionInfo>();
    localVersion->Initialize(repositoryVersion);

    auto version = localVersion.as<Deployment::PackageVersionInfo>();
    auto result = Implementation::PackageVersionInfo::GetRepositoryPackageVersion(version);
    REQUIRE(result == repositoryVersion);

    std::weak_ptr<AppInstaller::Repository::IPackageVersion> weakVersion = repositoryVersion;
    repositoryVersion.reset();
    localVersion = nullptr;
    version = nullptr;
    REQUIRE_FALSE(weakVersion.expired());
    result.reset();
    REQUIRE(weakVersion.expired());
}

TEST_CASE("PackageObjectAccess_RejectsForeignPackagesWithLocalVersions", "[COM]")
{
    auto repositoryVersion = TestCommon::TestPackageVersion::Make(AppInstaller::Manifest::Manifest{});
    auto localVersion = winrt::make_self<Implementation::PackageVersionInfo>();
    localVersion->Initialize(repositoryVersion);

    auto foreignPackage = winrt::make<ForeignCatalogPackage>(localVersion.as<Deployment::PackageVersionInfo>()).as<Deployment::CatalogPackage>();
    REQUIRE(Implementation::PackageVersionInfo::GetRepositoryPackageVersion(foreignPackage.InstalledVersion()) == repositoryVersion);
    REQUIRE_THROWS_HR(Implementation::CatalogPackage::GetRepositoryPackage(foreignPackage), E_INVALIDARG);
    REQUIRE_THROWS_HR(Implementation::CatalogPackage::GetRepositoryPackage(Deployment::CatalogPackage{ nullptr }), E_INVALIDARG);
}

TEST_CASE("PackageObjectAccess_RetainsLocalPackage", "[COM]")
{
    auto repositoryPackage = TestCommon::TestCompositePackage::Make(std::vector<AppInstaller::Manifest::Manifest>{});
    auto localPackage = winrt::make_self<Implementation::CatalogPackage>();
    localPackage->Initialize({}, repositoryPackage);

    auto package = localPackage.as<Deployment::CatalogPackage>();
    auto result = Implementation::CatalogPackage::GetRepositoryPackage(package);
    REQUIRE(result == repositoryPackage);

    std::weak_ptr<AppInstaller::Repository::ICompositePackage> weakPackage = repositoryPackage;
    repositoryPackage.reset();
    localPackage = nullptr;
    package = nullptr;
    REQUIRE_FALSE(weakPackage.expired());
    result.reset();
    REQUIRE(weakPackage.expired());
}

TEST_CASE("PackageObjectAccess_RejectsNullSearchInputs", "[COM]")
{
    auto catalog = winrt::make_self<Implementation::PackageCatalog>();

    auto verifyInvalid = [](const Deployment::FindPackagesResult& result)
    {
        REQUIRE(result.Status() == Deployment::FindPackagesResultStatus::InvalidOptions);
        REQUIRE(result.ExtendedErrorCode() == E_INVALIDARG);
    };

    auto options = winrt::make<Implementation::FindPackagesOptions>().as<Deployment::FindPackagesOptions>();
    SECTION("null options")
    {
        options = nullptr;
    }
    SECTION("null filter")
    {
        options.Filters().Append(nullptr);
    }
    SECTION("null selector")
    {
        options.Selectors().Append(nullptr);
    }

    verifyInvalid(catalog->FindPackages(options));
    verifyInvalid(catalog->FindPackagesAsync(options).get());
}

TEST_CASE("PackageObjectAccess_RejectsNullCompositeCatalog", "[COM]")
{
    auto manager = winrt::make_self<Implementation::PackageManager>();
    auto options = winrt::make<Implementation::CreateCompositePackageCatalogOptions>().as<Deployment::CreateCompositePackageCatalogOptions>();
    options.Catalogs().Append(nullptr);
    try
    {
        manager->CreateCompositePackageCatalog(options);
        FAIL("Expected an invalid argument error");
    }
    catch (winrt::hresult_error const& error)
    {
        REQUIRE(error.code() == E_INVALIDARG);
    }

    options.Catalogs().Clear();
    auto reference = winrt::make<Implementation::PackageCatalogReference>().as<Deployment::PackageCatalogReference>();
    options.Catalogs().Append(reference);
    auto composite = manager->CreateCompositePackageCatalog(options);
    REQUIRE(composite);
    REQUIRE(composite.IsComposite());
}

TEST_CASE("PackageObjectAccess_UnknownVersionUpgradeOptions", "[COM]")
{
    using namespace AppInstaller::CLI::Execution;
    auto source = std::make_shared<TestCommon::TestSource>();
    AppInstaller::Manifest::Manifest installedManifest;
    installedManifest.Id = "Test.Package";
    installedManifest.Version = "1.0";
    installedManifest.Channel = "stable";
    auto upgradeManifest = installedManifest;
    upgradeManifest.Version = "Unknown";
    upgradeManifest.Channel = "STABLE";

    auto installed = winrt::make_self<Implementation::PackageVersionInfo>();
    installed->Initialize(TestCommon::TestPackageVersion::Make(installedManifest, source));
    auto upgrade = winrt::make_self<Implementation::PackageVersionInfo>();
    upgrade->Initialize(TestCommon::TestPackageVersion::Make(upgradeManifest, source));
    auto package = winrt::make<UpgradeCatalogPackage>(
        upgrade.as<Deployment::PackageVersionInfo>(),
        installed.as<Deployment::PackageVersionInfo>()).as<Deployment::CatalogPackage>();

    auto options = winrt::make<Implementation::InstallOptions>().as<Deployment::InstallOptions>();
    auto createQueueItem = [&]()
    {
        auto context = std::make_unique<COMContext>();
        auto previousGlobals = context->SetForCurrentThread();
        return Implementation::CreateQueueItemForInstall(std::move(context), package, options, true);
    };
    SECTION("null options reject unknown version")
    {
        options = nullptr;
        REQUIRE_THROWS_HR(createQueueItem(), APPINSTALLER_CLI_ERROR_UPGRADE_VERSION_UNKNOWN);
    }
    SECTION("default options reject unknown version")
    {
        REQUIRE_THROWS_HR(createQueueItem(), APPINSTALLER_CLI_ERROR_UPGRADE_VERSION_UNKNOWN);
    }
    SECTION("opt-in permits matching channels")
    {
        options.AllowUpgradeToUnknownVersion(true);
        auto item = createQueueItem();
        REQUIRE(item);
        REQUIRE(item->GetPackageOperationType() == PackageOperationType::Upgrade);
    }
    SECTION("opt-in rejects different channels")
    {
        installedManifest.Channel = "preview";
        installed->Initialize(TestCommon::TestPackageVersion::Make(installedManifest, source));
        options.AllowUpgradeToUnknownVersion(true);
        REQUIRE_THROWS_HR(createQueueItem(), APPINSTALLER_CLI_ERROR_UPGRADE_VERSION_UNKNOWN);
    }
}

TEST_CASE("PackageObjectAccess_RejectsNullVersionKey", "[COM]")
{
    auto repositoryPackage = TestCommon::TestCompositePackage::Make(std::vector<AppInstaller::Manifest::Manifest>{});
    auto localPackage = winrt::make_self<Implementation::CatalogPackage>();
    localPackage->Initialize({}, repositoryPackage);

    REQUIRE_THROWS_HR(
        localPackage->GetPackageVersionInfo(Deployment::PackageVersionId{ nullptr }),
        E_INVALIDARG);
}

TEST_CASE("PackageObjectAccess_RejectsNullInstallOptions", "[COM]")
{
    auto repositoryVersion = TestCommon::TestPackageVersion::Make(AppInstaller::Manifest::Manifest{});
    auto localVersion = winrt::make_self<Implementation::PackageVersionInfo>();
    localVersion->Initialize(repositoryVersion);

    REQUIRE_THROWS_HR(localVersion->HasApplicableInstaller(Deployment::InstallOptions{ nullptr }), E_INVALIDARG);
    REQUIRE_THROWS_HR(localVersion->GetApplicableInstaller(Deployment::InstallOptions{ nullptr }), E_INVALIDARG);
}
