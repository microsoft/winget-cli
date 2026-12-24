// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
#include "pch.h"
#include "TestCommon.h"
#include "TestSource.h"
#include "TestHooks.h"
#include "TestRestRequestHandler.h"
#include <CompositeSource.h>
#include <Microsoft/SQLiteIndexSource.h>
#include <Microsoft/PinningIndex.h>
#include <PackageTrackingCatalogSourceFactory.h>
#include <Rest/RestSource.h>
#include <winget/Pin.h>
#include <winget/PinningData.h>
#include <winget/PackageVersionSelection.h>

using namespace std::string_literals;
using namespace std::string_view_literals;
using namespace TestCommon;
using namespace AppInstaller;
using namespace AppInstaller::Pinning;
using namespace AppInstaller::Repository;
using namespace AppInstaller::Repository::Microsoft;
using namespace AppInstaller::Utility;

constexpr std::string_view s_Everything_Query = "everything"sv;

// A test source that has two modes:
//  1. A request that IsForEverything returns the stored result. This models the
//      incoming search request to a CompositeSource.
//  2. A request that is not for everything invokes TestSource::SearchFunction to
//      enable verification of expectations.
struct ComponentTestSource : public TestSource
{
    ComponentTestSource() = default;

    ComponentTestSource(std::string_view identifier, SourceOrigin origin = SourceOrigin::Default)
    {
        Details.Identifier = identifier;
        Details.Origin = origin;
    }

    SearchResult Search(const SearchRequest& request) const override
    {
        if (request.Query && request.Query.value().Value == s_Everything_Query)
        {
            return Everything;
        }
        else
        {
            return TestSource::Search(request);
        }
    }

    SearchResult Everything;
};

// A helper to make matches.
struct Criteria : public PackageMatchFilter
{
    Criteria() : PackageMatchFilter(PackageMatchField::Id, MatchType::Wildcard, ""sv) {}
    Criteria(PackageMatchField field) : PackageMatchFilter(field, MatchType::Wildcard, ""sv) {}
};

Manifest::Manifest MakeDefaultManifest(std::string_view version = "1.0"sv)
{
    Manifest::Manifest result;

    result.Id = "Id";
    result.DefaultLocalization.Add<Manifest::Localization::PackageName>("Name");
    result.DefaultLocalization.Add<Manifest::Localization::Publisher>("Publisher");
    result.Version = version;
    result.Installers.push_back({});

    return result;
}

struct TestManifestHelper
{
    TestManifestHelper() : m_manifest(MakeDefaultManifest()) {}

    TestManifestHelper& WithId(const std::string& id)
    {
        m_manifest.Id = id;
        return *this;
    }

    TestManifestHelper& WithVersion(std::string_view version)
    {
        m_manifest.Version = version;
        return *this;
    }

    TestManifestHelper& WithChannel(const std::string& channel)
    {
        m_manifest.Channel = channel;
        return *this;
    }

    TestManifestHelper& WithDefaultName(std::string_view name)
    {
        m_manifest.DefaultLocalization.Add<Manifest::Localization::PackageName>(std::string{ name });
        return *this;
    }

    TestManifestHelper& WithPFN(const std::string& pfn)
    {
        m_manifest.Installers[0].PackageFamilyName = pfn;
        return *this;
    }

    TestManifestHelper& WithPC(const std::string& pc)
    {
        m_manifest.Installers[0].ProductCode = pc;
        return *this;
    }

    TestManifestHelper& WithType(Manifest::InstallerTypeEnum type)
    {
        m_manifest.Installers[0].BaseInstallerType = type;
        return *this;
    }

    TestManifestHelper& WithDisplayVersion(std::string_view version)
    {
        if (m_manifest.Installers[0].AppsAndFeaturesEntries.empty())
        {
            m_manifest.Installers[0].AppsAndFeaturesEntries.emplace_back();
        }
        m_manifest.Installers[0].AppsAndFeaturesEntries[0].DisplayVersion = version;
        return *this;
    }

    operator const Manifest::Manifest& () const
    {
        return m_manifest;
    }

private:
    Manifest::Manifest m_manifest;
};

struct TestPackageHelper
{
    TestPackageHelper(bool isInstalled, std::shared_ptr<ISource> source = {}) :
        m_isInstalled(isInstalled), m_source(source)
    {
        m_manifestHelpers.emplace_back();
    }

    TestPackageHelper& HideSRS(bool value = true)
    {
        m_hideSystemReferenceStrings = value;
        return *this;
    }

    std::shared_ptr<TestCompositePackage> ToPackage()
    {
        if (!m_package)
        {
            if (m_isInstalled)
            {
                m_package = TestCompositePackage::Make(this->operator const Manifest::Manifest&(), m_metadata, std::vector<Manifest::Manifest>(), m_source);
            }
            else
            {
                std::vector<Manifest::Manifest> manifests;

                for (const auto& helper : m_manifestHelpers)
                {
                    manifests.emplace_back(helper.operator const AppInstaller::Manifest::Manifest &());
                }

                m_package = TestCompositePackage::Make(manifests, m_source, m_hideSystemReferenceStrings);
            }
        }

        return m_package;
    }

    operator std::shared_ptr<ICompositePackage>()
    {
        return ToPackage();
    }

    TestPackageHelper& WithId(const std::string& id)
    {
        THROW_HR_IF(E_UNEXPECTED, m_manifestHelpers.size() != 1);
        m_manifestHelpers[0].WithId(id);
        return *this;
    }

    TestPackageHelper& WithVersion(std::string_view version)
    {
        THROW_HR_IF(E_UNEXPECTED, m_manifestHelpers.size() != 1);
        m_manifestHelpers[0].WithVersion(version);
        return *this;
    }

    TestPackageHelper& WithChannel(const std::string& channel)
    {
        THROW_HR_IF(E_UNEXPECTED, m_manifestHelpers.size() != 1);
        m_manifestHelpers[0].WithChannel(channel);
        return *this;
    }

    TestPackageHelper& WithDefaultName(std::string_view name)
    {
        THROW_HR_IF(E_UNEXPECTED, m_manifestHelpers.size() != 1);
        m_manifestHelpers[0].WithDefaultName(name);
        return *this;
    }

    TestPackageHelper& WithPFN(const std::string& pfn)
    {
        THROW_HR_IF(E_UNEXPECTED, m_manifestHelpers.size() != 1);
        m_manifestHelpers[0].WithPFN(pfn);
        return *this;
    }

    TestPackageHelper& WithPC(const std::string& pc)
    {
        THROW_HR_IF(E_UNEXPECTED, m_manifestHelpers.size() != 1);
        m_manifestHelpers[0].WithPC(pc);
        return *this;
    }

    TestPackageHelper& WithType(Manifest::InstallerTypeEnum type)
    {
        THROW_HR_IF(E_UNEXPECTED, m_manifestHelpers.size() != 1);
        m_manifestHelpers[0].WithType(type);
        return *this;
    }

    TestPackageHelper& WithDisplayVersion(std::string_view version)
    {
        THROW_HR_IF(E_UNEXPECTED, m_manifestHelpers.size() != 1);
        m_manifestHelpers[0].WithDisplayVersion(version);
        return *this;
    }

    TestPackageHelper& WithMetadata(PackageVersionMetadata metadata, const std::string& value)
    {
        THROW_HR_IF(E_UNEXPECTED, !m_isInstalled);
        m_metadata[metadata] = value;
        return *this;
    }

    operator const Manifest::Manifest& () const
    {
        THROW_HR_IF(E_UNEXPECTED, m_manifestHelpers.size() != 1);
        return m_manifestHelpers[0];
    }

    TestManifestHelper& MakeManifest()
    {
        THROW_HR_IF(E_UNEXPECTED, m_isInstalled);
        m_manifestHelpers.emplace_back();
        return m_manifestHelpers.back();
    }

private:
    bool m_isInstalled;
    std::vector<TestManifestHelper> m_manifestHelpers;
    std::shared_ptr<ISource> m_source;
    std::shared_ptr<TestCompositePackage> m_package;
    bool m_hideSystemReferenceStrings = false;
    TestCompositePackage::MetadataMap m_metadata;
};

// A helper to create the sources used by the majority of tests in this file.
struct CompositeTestSetup
{
    CompositeTestSetup(CompositeSearchBehavior behavior = CompositeSearchBehavior::Installed) : Composite("*Tests")
    {
        Installed = std::make_shared<ComponentTestSource>("InstalledTestSource1", SourceOrigin::Predefined);
        Available = std::make_shared<ComponentTestSource>("AvailableTestSource1");
        Composite.SetInstalledSource(Source{ Installed }, behavior);
        Composite.AddAvailableSource(Source{ Available });
    }

    SearchResult Search(bool disableDataChecks = false)
    {
        size_t initialCountOfCallsRequiringVersionData = Available->CountOfCallsRequiringVersionData;
        size_t initialCountOfCallsRequiringManifestData = Available->CountOfCallsRequiringManifestData;

        SearchRequest request;
        request.Query = RequestMatch(MatchType::Exact, s_Everything_Query);
        auto result = Composite.Search(request);

        // We want to prevent calls to these functions for Search as they can require network or I/O activity.
        size_t countOfCallsRequiringVersionData = Available->CountOfCallsRequiringVersionData - initialCountOfCallsRequiringVersionData;
        size_t countOfCallsRequiringManifestData = Available->CountOfCallsRequiringManifestData - initialCountOfCallsRequiringManifestData;
        if (!disableDataChecks && (countOfCallsRequiringVersionData || countOfCallsRequiringManifestData))
        {
            std::ostringstream stream;
            stream << "Version data calls [" << countOfCallsRequiringVersionData << "] : Manifest data calls [" << countOfCallsRequiringManifestData << "]";
            FAIL(stream.str());
        }

        return result;
    }

    TestPackageHelper MakeInstalled(std::shared_ptr<ISource> source)
    {
        return { /* isInstalled */ true, std::move(source)};
    }

    TestPackageHelper MakeInstalled()
    {
        return MakeInstalled(Installed);
    }

    TestPackageHelper MakeAvailable(std::shared_ptr<ISource> source)
    {
        return { /* isInstalled */ false, std::move(source) };
    }

    TestPackageHelper MakeAvailable()
    {
        return MakeAvailable(Available);
    }

    std::shared_ptr<ComponentTestSource> Installed;
    std::shared_ptr<ComponentTestSource> Available;
    CompositeSource Composite;
};

// A helper to create the sources used by the majority of tests in this file.
struct CompositeWithTrackingTestSetup : public CompositeTestSetup
{
    CompositeWithTrackingTestSetup() : TrackingFactory([&](const SourceDetails&) { return Tracking; })
    {
        Tracking = std::make_shared<SQLiteIndexSource>(SourceDetails{}, SQLiteIndex::CreateNew(SQLITE_MEMORY_DB_CONNECTION_TARGET));
        TestHook_SetSourceFactoryOverride(std::string{ PackageTrackingCatalogSourceFactory::Type() }, TrackingFactory);
    }

    ~CompositeWithTrackingTestSetup()
    {
        TestHook_ClearSourceFactoryOverrides();
    }

    TestSourceFactory TrackingFactory;
    std::shared_ptr<SQLiteIndexSource> Tracking;
};

bool SearchRequestIncludes(const std::vector<PackageMatchFilter>& filters, PackageMatchField field, MatchType type, std::optional<std::string> value = {})
{
    bool found = false;

    for (const PackageMatchFilter& filter : filters)
    {
        if (filter.Field == field && filter.Type == type &&
            (!value || filter.Value == value.value()))
        {
            found = true;
        }
    }

    return found;
}

void RequireSearchRequestIncludes(const std::vector<PackageMatchFilter>& filters, PackageMatchField field, MatchType type, std::optional<std::string> value = {})
{
    REQUIRE(SearchRequestIncludes(filters, field, type, value));
}

TEST_CASE("CompositeSource_PackageFamilyName_NotAvailable", "[CompositeSource]")
{
    // Pre-folded for easier ==
    std::string pfn = "sortof_apfn";

    CompositeTestSetup setup;
    setup.Installed->Everything.Matches.emplace_back(setup.MakeInstalled().WithPFN(pfn), Criteria());

    SearchResult result = setup.Search();

    REQUIRE(result.Matches.size() == 1);
    REQUIRE(GetInstalledVersion(result.Matches[0].Package));
    REQUIRE(result.Matches[0].Package->GetAvailable().empty());
}

TEST_CASE("CompositeSource_PackageFamilyName_Available", "[CompositeSource]")
{
    std::string pfn = "sortof_apfn";

    CompositeTestSetup setup;
    setup.Installed->Everything.Matches.emplace_back(setup.MakeInstalled().WithPFN(pfn), Criteria());
    setup.Available->SearchFunction = [&](const SearchRequest& request)
    {
        RequireSearchRequestIncludes(request.Inclusions, PackageMatchField::PackageFamilyName, MatchType::Exact, pfn);

        SearchResult result;
        result.Matches.emplace_back(setup.MakeAvailable().WithPFN(pfn), Criteria());
        return result;
    };

    SearchResult result = setup.Search();

    REQUIRE(result.Matches.size() == 1);
    REQUIRE(GetInstalledVersion(result.Matches[0].Package));
    REQUIRE(result.Matches[0].Package->GetAvailable().size() == 1);
    REQUIRE(result.Matches[0].Package->GetAvailable()[0]->GetVersionKeys().size() == 1);
}

TEST_CASE("CompositeSource_ProductCode_NotAvailable", "[CompositeSource]")
{
    std::string pc = "thiscouldbeapc";

    CompositeTestSetup setup;
    setup.Installed->Everything.Matches.emplace_back(setup.MakeInstalled().WithPC(pc), Criteria());

    SearchResult result = setup.Search();

    REQUIRE(result.Matches.size() == 1);
    REQUIRE(GetInstalledVersion(result.Matches[0].Package));
    REQUIRE(result.Matches[0].Package->GetAvailable().empty());
}

TEST_CASE("CompositeSource_ProductCode_Available", "[CompositeSource]")
{
    std::string pc = "thiscouldbeapc";

    CompositeTestSetup setup;
    setup.Installed->Everything.Matches.emplace_back(setup.MakeInstalled().WithPC(pc), Criteria());
    setup.Available->SearchFunction = [&](const SearchRequest& request)
    {
        RequireSearchRequestIncludes(request.Inclusions, PackageMatchField::ProductCode, MatchType::Exact, pc);

        SearchResult result;
        result.Matches.emplace_back(setup.MakeAvailable().WithPC(pc), Criteria());
        return result;
    };

    SearchResult result = setup.Search();

    REQUIRE(result.Matches.size() == 1);
    REQUIRE(GetInstalledVersion(result.Matches[0].Package));
    REQUIRE(result.Matches[0].Package->GetAvailable().size() == 1);
    REQUIRE(result.Matches[0].Package->GetAvailable()[0]->GetVersionKeys().size() == 1);
}

TEST_CASE("Package_MatrixProperty_NameAndPublisher", "[CompositeSource]")
{
    bool hasNames = GENERATE(false, true);
    bool hasPublishers = GENERATE(false, true);
    CAPTURE(hasNames, hasPublishers);
    Manifest::Manifest manifest;
    manifest.Version = "1.0";
    auto& localization = manifest.Localizations.emplace_back();
    if (hasNames)
    {
        manifest.DefaultLocalization.Add<Manifest::Localization::PackageName>("First Name");
        localization.Add<Manifest::Localization::PackageName>("Second Name");
    }
    if (hasPublishers)
    {
        manifest.DefaultLocalization.Add<Manifest::Localization::Publisher>("First Publisher");
        localization.Add<Manifest::Localization::Publisher>("Second Publisher");
    }
    auto package = TestPackage::Make(std::vector<Manifest::Manifest>{ manifest });
    std::vector<std::vector<std::string>> expected;
    if (hasNames && hasPublishers)
    {
        expected = {
            { "first name", "first publisher" },
            { "first name", "second publisher" },
            { "second name", "first publisher" },
            { "second name", "second publisher" },
        };
    }
    REQUIRE(package->GetMatrixProperty(PackageMatrixProperty::NormalizedNameAndPublisher) == expected);
    REQUIRE_THROWS_HR(package->GetMatrixProperty(static_cast<PackageMatrixProperty>(-1)), E_UNEXPECTED);
}

TEST_CASE("CompositeSource_NameAndPublisher_InvalidMatrixRow", "[CompositeSource]")
{
    struct TestMatrixPackage : TestPackage
    {
        using TestPackage::TestPackage;

        std::vector<std::vector<std::string>> GetMatrixProperty(PackageMatrixProperty) const override
        {
            return Rows;
        }

        std::vector<std::vector<std::string>> Rows;
    };

    size_t columnCount = GENERATE(size_t{ 0 }, size_t{ 1 }, size_t{ 3 });
    CAPTURE(columnCount);
    CompositeTestSetup setup{ CompositeSearchBehavior::AvailablePackages };
    auto package = std::make_shared<TestMatrixPackage>(std::vector<Manifest::Manifest>{ MakeDefaultManifest() }, setup.Available);
    package->Rows.emplace_back(columnCount, "value");
    auto available = setup.MakeAvailable().ToPackage();
    available->Available[0] = package;
    setup.Available->Everything.Matches.emplace_back(available, Criteria());
    REQUIRE_THROWS_HR(setup.Search(), E_UNEXPECTED);
}

TEST_CASE("CompositeSource_NameAndPublisher_Match", "[CompositeSource]")
{
    CompositeTestSetup setup;
    setup.Installed->Everything.Matches.emplace_back(setup.MakeInstalled(), Criteria());
    setup.Available->SearchFunction = [&](const SearchRequest& request)
    {
        RequireSearchRequestIncludes(request.Inclusions, PackageMatchField::NormalizedNameAndPublisher, MatchType::Exact);

        SearchResult result;
        result.Matches.emplace_back(setup.MakeAvailable(), Criteria());
        return result;
    };

    SearchResult result = setup.Search();

    REQUIRE(result.Matches.size() == 1);
    REQUIRE(GetInstalledVersion(result.Matches[0].Package));
    REQUIRE(result.Matches[0].Package->GetAvailable().size() == 1);
    REQUIRE(result.Matches[0].Package->GetAvailable()[0]->GetVersionKeys().size() == 1);
}

TEST_CASE("CompositeSource_MultiMatch_FindsStrongMatch", "[CompositeSource]")
{
    std::string name = "MatchingName";

    CompositeTestSetup setup;
    setup.Installed->Everything.Matches.emplace_back(setup.MakeInstalled().WithPFN("sortof_apfn"), Criteria());
    setup.Available->SearchFunction = [&](const SearchRequest&)
    {
        SearchResult result;
        result.Matches.emplace_back(setup.MakeAvailable().WithId("A different ID"), Criteria(PackageMatchField::NormalizedNameAndPublisher));
        result.Matches.emplace_back(setup.MakeAvailable().WithDefaultName(name), Criteria(PackageMatchField::PackageFamilyName));
        return result;
    };

    SearchResult result = setup.Search();

    REQUIRE(result.Matches.size() == 1);
    REQUIRE(GetInstalledVersion(result.Matches[0].Package));
    REQUIRE(result.Matches[0].Package->GetAvailable().size() == 1);
    REQUIRE(result.Matches[0].Package->GetAvailable()[0]->GetVersionKeys().size() == 1);
    auto version = result.Matches[0].Package->GetAvailable()[0]->GetLatestVersion();
    REQUIRE(version->GetProperty(PackageVersionProperty::Name).get() == name);
    REQUIRE(!Version(version->GetProperty(PackageVersionProperty::Version)).IsUnknown());
}

TEST_CASE("CompositeSource_MultiMatch_DoesNotFindStrongMatch", "[CompositeSource]")
{
    CompositeTestSetup setup;
    setup.Installed->Everything.Matches.emplace_back(setup.MakeInstalled().WithPFN("sortof_apfn"), Criteria());
    setup.Available->SearchFunction = [&](const SearchRequest&)
    {
        SearchResult result;
        result.Matches.emplace_back(setup.MakeAvailable().WithId("A different ID"), Criteria(PackageMatchField::NormalizedNameAndPublisher));
        result.Matches.emplace_back(setup.MakeAvailable().WithId("Another diff ID"), Criteria(PackageMatchField::NormalizedNameAndPublisher));
        return result;
    };

    SearchResult result = setup.Search();

    REQUIRE(result.Matches.size() == 1);
    REQUIRE(GetInstalledVersion(result.Matches[0].Package));
    REQUIRE(result.Matches[0].Package->GetAvailable().empty());
}

TEST_CASE("CompositeSource_FoundByBothRootSearches", "[CompositeSource]")
{
    std::string pfn = "sortof_apfn";

    CompositeTestSetup setup;
    auto installedPackage = setup.MakeInstalled().WithPFN(pfn);
    auto availablePackage = setup.MakeAvailable().WithPFN(pfn);

    setup.Installed->Everything.Matches.emplace_back(installedPackage, Criteria());
    setup.Installed->SearchFunction = [&](const SearchRequest& request)
    {
        RequireSearchRequestIncludes(request.Inclusions, PackageMatchField::PackageFamilyName, MatchType::Exact, pfn);

        SearchResult result;
        result.Matches.emplace_back(installedPackage, Criteria());
        return result;
    };

    setup.Available->Everything.Matches.emplace_back(availablePackage, Criteria());
    setup.Available->SearchFunction = [&](const SearchRequest& request)
    {
        RequireSearchRequestIncludes(request.Inclusions, PackageMatchField::PackageFamilyName, MatchType::Exact, pfn);

        SearchResult result;
        result.Matches.emplace_back(availablePackage, Criteria());
        return result;
    };

    SearchResult result = setup.Search();

    REQUIRE(result.Matches.size() == 1);
    REQUIRE(GetInstalledVersion(result.Matches[0].Package));
    REQUIRE(result.Matches[0].Package->GetAvailable().size() == 1);
    REQUIRE(result.Matches[0].Package->GetAvailable()[0]->GetVersionKeys().size() == 1);
}

TEST_CASE("CompositeSource_OnlyAvailableFoundByRootSearch", "[CompositeSource]")
{
    std::string pfn = "sortof_apfn";

    CompositeTestSetup setup;
    setup.Installed->SearchFunction = [&](const SearchRequest& request)
    {
        RequireSearchRequestIncludes(request.Inclusions, PackageMatchField::PackageFamilyName, MatchType::Exact, pfn);

        SearchResult result;
        result.Matches.emplace_back(setup.MakeInstalled().WithPFN(pfn), Criteria(PackageMatchField::PackageFamilyName));
        return result;
    };

    std::shared_ptr<TestCompositePackage> availablePackage = setup.MakeAvailable().WithPFN(pfn).ToPackage();
    setup.Available->Everything.Matches.emplace_back(availablePackage, Criteria());
    setup.Available->SearchFunction = [&](const SearchRequest& request)
    {
        RequireSearchRequestIncludes(request.Inclusions, PackageMatchField::PackageFamilyName, MatchType::Exact, pfn);

        SearchResult result;
        result.Matches.emplace_back(availablePackage, Criteria(PackageMatchField::PackageFamilyName));
        return result;
    };

    SearchResult result = setup.Search();

    REQUIRE(result.Matches.size() == 1);
    REQUIRE(GetInstalledVersion(result.Matches[0].Package));
    REQUIRE(result.Matches[0].Package->GetAvailable().size() == 1);
    REQUIRE(result.Matches[0].Package->GetAvailable()[0]->GetVersionKeys().size() == 1);
}

TEST_CASE("CompositeSource_FoundByAvailableRootSearch_NotInstalled", "[CompositeSource]")
{
    std::string pfn = "sortof_apfn";

    CompositeTestSetup setup;
    setup.Available->Everything.Matches.emplace_back(setup.MakeAvailable().WithPFN(pfn), Criteria());
    setup.Available->SearchFunction = [&](const SearchRequest& request)
    {
        RequireSearchRequestIncludes(request.Inclusions, PackageMatchField::PackageFamilyName, MatchType::Exact, pfn);

        SearchResult result;
        result.Matches.emplace_back(setup.MakeAvailable().WithPFN(pfn), Criteria());
        return result;
    };

    SearchResult result = setup.Search();

    REQUIRE(result.Matches.empty());
}

TEST_CASE("CompositeSource_UpdateWithBetterMatchCriteria", "[CompositeSource]")
{
    std::string pfn = "sortof_apfn";
    MatchType originalType = MatchType::Wildcard;
    MatchType type = MatchType::Exact;

    CompositeTestSetup setup;
    auto installedPackage = setup.MakeInstalled().WithPFN(pfn);
    auto availablePackage = setup.MakeAvailable().WithPFN(pfn);

    setup.Installed->Everything.Matches.emplace_back(installedPackage, Criteria());

    setup.Available->SearchFunction = [&](const SearchRequest& request)
    {
        RequireSearchRequestIncludes(request.Inclusions, PackageMatchField::PackageFamilyName, MatchType::Exact, pfn);

        SearchResult result;
        result.Matches.emplace_back(availablePackage, Criteria());
        return result;
    };

    SearchResult result = setup.Search();

    REQUIRE(result.Matches.size() == 1);
    REQUIRE(GetInstalledVersion(result.Matches[0].Package));
    REQUIRE(result.Matches[0].Package->GetAvailable().size() == 1);
    REQUIRE(result.Matches[0].Package->GetAvailable()[0]->GetVersionKeys().size() == 1);
    REQUIRE(result.Matches[0].MatchCriteria.Type == originalType);

    // Now make the source root search find it with a better criteria
    setup.Installed->SearchFunction = [&](const SearchRequest& request)
    {
        RequireSearchRequestIncludes(request.Inclusions, PackageMatchField::PackageFamilyName, MatchType::Exact, pfn);

        SearchResult result;
        result.Matches.emplace_back(installedPackage, Criteria());
        return result;
    };

    setup.Available->Everything.Matches.emplace_back(availablePackage, PackageMatchFilter(PackageMatchField::Id, type, ""sv));

    result = setup.Search();

    REQUIRE(result.Matches.size() == 1);
    REQUIRE(GetInstalledVersion(result.Matches[0].Package));
    REQUIRE(result.Matches[0].Package->GetAvailable().size() == 1);
    REQUIRE(result.Matches[0].Package->GetAvailable()[0]->GetVersionKeys().size() == 1);
    REQUIRE(result.Matches[0].MatchCriteria.Type == type);
}

TEST_CASE("CompositePackage_PropertyFromInstalled", "[CompositeSource]")
{
    std::string id = "Special test ID";

    CompositeTestSetup setup;
    setup.Installed->Everything.Matches.emplace_back(setup.MakeInstalled().WithId(id), Criteria());

    SearchResult result = setup.Search();

    REQUIRE(result.Matches.size() == 1);
    REQUIRE(result.Matches[0].Package->GetProperty(PackageProperty::Id) == id);
}

TEST_CASE("CompositePackage_PropertyFromAvailable", "[CompositeSource]")
{
    std::string id = "Special test ID";
    std::string pfn = "sortof_apfn";

    CompositeTestSetup setup;
    setup.Installed->Everything.Matches.emplace_back(setup.MakeInstalled().WithPFN(pfn), Criteria());
    setup.Available->SearchFunction = [&](const SearchRequest&)
    {
        SearchResult result;
        result.Matches.emplace_back(setup.MakeAvailable().WithId(id), Criteria());
        return result;
    };

    SearchResult result = setup.Search();

    REQUIRE(result.Matches.size() == 1);
    REQUIRE(result.Matches[0].Package->GetProperty(PackageProperty::Id) == id);
}

TEST_CASE("CompositePackage_AvailableVersions_ChannelFilteredOut", "[CompositeSource]")
{
    std::string pfn = "sortof_apfn";
    std::string channel = "Channel";

    CompositeTestSetup setup;
    setup.Installed->Everything.Matches.emplace_back(setup.MakeInstalled().WithPFN(pfn), Criteria());
    setup.Available->SearchFunction = [&](const SearchRequest&)
    {
        Manifest::Manifest noChannel = MakeDefaultManifest();
        noChannel.Version = "1.0";

        Manifest::Manifest hasChannel = MakeDefaultManifest();
        hasChannel.Channel = channel;
        hasChannel.Version = "2.0";

        SearchResult result;
        result.Matches.emplace_back(TestCompositePackage::Make(std::vector<Manifest::Manifest>{ noChannel, hasChannel }, setup.Available), Criteria());
        REQUIRE(result.Matches[0].Package->GetAvailable().size() == 1);
        REQUIRE(result.Matches[0].Package->GetAvailable()[0]->GetVersionKeys().size() == 2);
        return result;
    };

    // Disable data checks as we call one of the data methods as validation in the search
    SearchResult result = setup.Search(true);

    REQUIRE(result.Matches.size() == 1);
    REQUIRE(result.Matches[0].Package->GetAvailable().size() == 1);
    auto package = result.Matches[0].Package->GetAvailable()[0];

    auto versionKeys = package->GetVersionKeys();
    REQUIRE(versionKeys.size() == 2);

    auto availableVersions = GetAvailableVersionsForInstalledVersion(result.Matches[0].Package);
    auto availableVersionKeys = availableVersions->GetVersionKeys();
    REQUIRE(availableVersionKeys.size() == 1);
    REQUIRE(availableVersionKeys[0].Channel.empty());

    auto latestVersion = availableVersions->GetLatestVersion();
    REQUIRE(latestVersion);
    REQUIRE(latestVersion->GetProperty(PackageVersionProperty::Channel).get().empty());
}

TEST_CASE("CompositePackage_AvailableVersions_NoChannelFilteredOut", "[CompositeSource]")
{
    std::string pfn = "sortof_apfn";
    std::string channel = "Channel";

    CompositeTestSetup setup;
    setup.Installed->Everything.Matches.emplace_back(setup.MakeInstalled().WithPFN(pfn).WithChannel(channel), Criteria());
    setup.Available->SearchFunction = [&](const SearchRequest&)
    {
        Manifest::Manifest noChannel = MakeDefaultManifest();
        noChannel.Version = "1.0";

        Manifest::Manifest hasChannel = MakeDefaultManifest();
        hasChannel.Channel = channel;
        hasChannel.Version = "2.0";

        SearchResult result;
        result.Matches.emplace_back(TestCompositePackage::Make(std::vector<Manifest::Manifest>{ noChannel, hasChannel }, setup.Available), Criteria());
        REQUIRE(result.Matches[0].Package->GetAvailable().size() == 1);
        REQUIRE(result.Matches[0].Package->GetAvailable()[0]->GetVersionKeys().size() == 2);
        return result;
    };

    // Disable data checks as we call one of the data methods as validation in the search
    SearchResult result = setup.Search(true);

    REQUIRE(result.Matches.size() == 1);
    REQUIRE(result.Matches[0].Package->GetAvailable().size() == 1);
    auto package = result.Matches[0].Package->GetAvailable()[0];

    auto versionKeys = package->GetVersionKeys();
    REQUIRE(versionKeys.size() == 2);

    auto availableVersions = GetAvailableVersionsForInstalledVersion(result.Matches[0].Package);
    auto availableVersionKeys = availableVersions->GetVersionKeys();
    REQUIRE(availableVersionKeys.size() == 1);
    REQUIRE(availableVersionKeys[0].Channel == channel);

    auto latestVersion = availableVersions->GetLatestVersion();
    REQUIRE(latestVersion);
    REQUIRE(latestVersion->GetProperty(PackageVersionProperty::Channel).get() == channel);
}

TEST_CASE("CompositeSource_MultipleAvailableSources_MatchAll", "[CompositeSource]")
{
    TestCommon::TestUserSettings testSettings;

    std::string pfn = "sortof_apfn";
    std::string firstName = "Name1";
    std::string secondName = "Name2";

    CompositeTestSetup setup;
    std::shared_ptr<ComponentTestSource> secondAvailable = std::make_shared<ComponentTestSource>();
    setup.Composite.AddAvailableSource(Source{ secondAvailable });

    setup.Installed->Everything.Matches.emplace_back(setup.MakeInstalled().WithPFN(pfn), Criteria());

    setup.Available->SearchFunction = [&](const SearchRequest& request)
    {
        RequireSearchRequestIncludes(request.Inclusions, PackageMatchField::PackageFamilyName, MatchType::Exact, pfn);

        SearchResult result;
        result.Matches.emplace_back(setup.MakeAvailable().WithDefaultName(firstName), Criteria());
        return result;
    };

    secondAvailable->SearchFunction = [&](const SearchRequest& request)
    {
        RequireSearchRequestIncludes(request.Inclusions, PackageMatchField::PackageFamilyName, MatchType::Exact, pfn);

        SearchResult result;
        result.Matches.emplace_back(setup.MakeAvailable(secondAvailable).WithDefaultName(secondName), Criteria());
        return result;
    };

    SearchResult result = setup.Search();

    REQUIRE(result.Matches.size() == 1);
    REQUIRE(GetInstalledVersion(result.Matches[0].Package));
    REQUIRE(result.Matches[0].Package->GetAvailable().size() == 2);
    REQUIRE(result.Matches[0].Package->GetAvailable()[0]->GetProperty(PackageProperty::Name).get() == firstName);
    REQUIRE(result.Matches[0].Package->GetAvailable()[1]->GetProperty(PackageProperty::Name).get() == secondName);
}

TEST_CASE("CompositeSource_MultipleAvailableSources_MatchSecond", "[CompositeSource]")
{
    std::string pfn = "sortof_apfn";
    std::string firstName = "Name1";
    std::string secondName = "Name2";

    CompositeTestSetup setup;
    std::shared_ptr<ComponentTestSource> secondAvailable = std::make_shared<ComponentTestSource>();
    setup.Composite.AddAvailableSource(Source{ secondAvailable });

    setup.Installed->Everything.Matches.emplace_back(setup.MakeInstalled().WithPFN(pfn), Criteria());

    secondAvailable->SearchFunction = [&](const SearchRequest& request)
    {
        RequireSearchRequestIncludes(request.Inclusions, PackageMatchField::PackageFamilyName, MatchType::Exact, pfn);

        SearchResult result;
        result.Matches.emplace_back(setup.MakeAvailable().WithDefaultName(secondName), Criteria());
        return result;
    };

    SearchResult result = setup.Search();

    REQUIRE(result.Matches.size() == 1);
    REQUIRE(GetInstalledVersion(result.Matches[0].Package));
    REQUIRE(result.Matches[0].Package->GetAvailable().size() == 1);
    REQUIRE(result.Matches[0].Package->GetAvailable()[0]->GetProperty(PackageProperty::Name).get() == secondName);
}

TEST_CASE("CompositeSource_MultipleAvailableSources_ReverseMatchBoth", "[CompositeSource]")
{
    std::string pfn = "sortof_apfn";

    CompositeTestSetup setup;
    auto installedPackage = setup.MakeInstalled().WithPFN(pfn);

    std::shared_ptr<ComponentTestSource> secondAvailable = std::make_shared<ComponentTestSource>();
    setup.Composite.AddAvailableSource(Source{ secondAvailable });

    setup.Installed->SearchFunction = [&](const SearchRequest& request)
    {
        RequireSearchRequestIncludes(request.Inclusions, PackageMatchField::PackageFamilyName, MatchType::Exact, pfn);

        SearchResult result;
        result.Matches.emplace_back(installedPackage, Criteria(PackageMatchField::PackageFamilyName));
        return result;
    };

    setup.Available->Everything.Matches.emplace_back(setup.MakeAvailable().WithPFN(pfn), Criteria());
    secondAvailable->Everything.Matches.emplace_back(setup.MakeAvailable().WithPFN(pfn), Criteria());

    SearchResult result = setup.Search();

    REQUIRE(result.Matches.size() == 1);
    REQUIRE(GetInstalledVersion(result.Matches[0].Package));
    REQUIRE(result.Matches[0].Package->GetAvailable().size() == 2);
    REQUIRE(result.Matches[0].Package->GetAvailable()[0]->GetVersionKeys().size() == 1);
    REQUIRE(result.Matches[0].Package->GetAvailable()[1]->GetVersionKeys().size() == 1);
}

TEST_CASE("CompositeSource_IsSame", "[CompositeSource]")
{
    CompositeTestSetup setup;
    setup.Installed->Everything.Matches.emplace_back(setup.MakeInstalled().WithPFN("sortof_apfn"), Criteria());

    SearchResult result1 = setup.Search();
    REQUIRE(result1.Matches.size() == 1);

    SearchResult result2 = setup.Search();
    REQUIRE(result2.Matches.size() == 1);

    REQUIRE(result1.Matches[0].Package->GetInstalled());
    REQUIRE(result1.Matches[0].Package->GetInstalled()->IsSame(result1.Matches[0].Package->GetInstalled().get()));
}

TEST_CASE("CompositeSource_AvailableSearchFailure", "[CompositeSource]")
{
    HRESULT expectedHR = E_BLUETOOTH_ATT_ATTRIBUTE_NOT_FOUND;
    std::string pfn = "sortof_apfn";

    std::shared_ptr<ComponentTestSource> AvailableSucceeds = std::make_shared<ComponentTestSource>();
    AvailableSucceeds->SearchFunction = [&](const SearchRequest&)
    {
        SearchResult result;
        result.Matches.emplace_back(TestPackageHelper{ /* isInstalled */ false }.WithPFN(pfn), Criteria());
        return result;
    };

    std::shared_ptr<ComponentTestSource> AvailableFails = std::make_shared<ComponentTestSource>();
    AvailableFails->SearchFunction = [&](const SearchRequest&) -> SearchResult { THROW_HR(expectedHR); };
    AvailableFails->Details.Name = "The one that fails";

    CompositeSource Composite("*CompositeSource_AvailableSearchFailure");
    Composite.AddAvailableSource(Source{ AvailableSucceeds });
    Composite.AddAvailableSource(Source{ AvailableFails });

    SearchResult result = Composite.Search({});

    REQUIRE(result.Matches.size() == 1);
    REQUIRE(result.Matches[0].Package->GetAvailable().size() == 1);

    auto pfns = result.Matches[0].Package->GetAvailable()[0]->GetLatestVersion()->GetMultiProperty(PackageVersionMultiProperty::PackageFamilyName);
    REQUIRE(pfns.size() == 1);
    REQUIRE(pfns[0] == pfn);

    REQUIRE(result.Failures.size() == 1);
    REQUIRE(result.Failures[0].SourceName == AvailableFails->Details.Name);

    HRESULT searchFailure = S_OK;
    try
    {
        std::rethrow_exception(result.Failures[0].Exception);
    }
    catch (const wil::ResultException& re)
    {
        searchFailure = re.GetErrorCode();
    }
    catch (...) {}

    REQUIRE(searchFailure == expectedHR);
}

TEST_CASE("CompositeSource_InstalledToAvailableCorrelationSearchFailure", "[CompositeSource]")
{
    HRESULT expectedHR = E_BLUETOOTH_ATT_ATTRIBUTE_NOT_LONG;
    std::string pfn = "sortof_apfn";

    CompositeTestSetup setup;
    setup.Installed->Everything.Matches.emplace_back(setup.MakeInstalled().WithPFN(pfn), Criteria());
    setup.Available->Everything.Matches.emplace_back(setup.MakeAvailable().WithPFN(pfn), Criteria());

    std::shared_ptr<ComponentTestSource> AvailableFails = std::make_shared<ComponentTestSource>();
    AvailableFails->SearchFunction = [&](const SearchRequest&) -> SearchResult { THROW_HR(expectedHR); };
    AvailableFails->Details.Name = "The one that fails";

    setup.Composite.AddAvailableSource(Source{ AvailableFails });

    SearchResult result = setup.Search();

    REQUIRE(result.Matches.size() == 1);

    REQUIRE(result.Failures.size() == 1);
    REQUIRE(result.Failures[0].SourceName == AvailableFails->Details.Name);

    HRESULT searchFailure = S_OK;
    try
    {
        std::rethrow_exception(result.Failures[0].Exception);
    }
    catch (const wil::ResultException& re)
    {
        searchFailure = re.GetErrorCode();
    }
    catch (...) {}

    REQUIRE(searchFailure == expectedHR);
}

TEST_CASE("CompositeSource_InstalledAvailableSearchFailure", "[CompositeSource]")
{
    HRESULT expectedHR = E_BLUETOOTH_ATT_ATTRIBUTE_NOT_LONG;
    std::string pfn = "sortof_apfn";

    CompositeTestSetup setup;
    setup.Available->SearchFunction = [&](const SearchRequest&)
    {
        SearchResult result;
        result.Matches.emplace_back(setup.MakeAvailable().WithPFN(pfn), Criteria());
        return result;
    };

    std::shared_ptr<ComponentTestSource> AvailableFails = std::make_shared<ComponentTestSource>();
    AvailableFails->SearchFunction = [&](const SearchRequest&) -> SearchResult { THROW_HR(expectedHR); };
    AvailableFails->Details.Name = "The one that fails";

    setup.Composite.AddAvailableSource(Source{ AvailableFails });

    setup.Composite.SetInstalledSource(Source{ setup.Installed }, CompositeSearchBehavior::AvailablePackages);

    SearchRequest request;
    request.Query = RequestMatch{ MatchType::Exact, "whatever" };
    SearchResult result = setup.Composite.Search(request);

    REQUIRE(result.Matches.size() == 1);

    REQUIRE(result.Failures.size() == 1);
    REQUIRE(result.Failures[0].SourceName == AvailableFails->Details.Name);

    HRESULT searchFailure = S_OK;
    try
    {
        std::rethrow_exception(result.Failures[0].Exception);
    }
    catch (const wil::ResultException& re)
    {
        searchFailure = re.GetErrorCode();
    }
    catch (...) {}

    REQUIRE(searchFailure == expectedHR);
}

TEST_CASE("CompositeSource_TrackingPackageFound", "[CompositeSource]")
{
    std::string availableID = "Available.ID";
    std::string pfn = "sortof_apfn";

    CompositeWithTrackingTestSetup setup;
    auto installedPackage = setup.MakeInstalled().WithPFN(pfn);
    auto availablePackage = setup.MakeAvailable().WithPFN(pfn).WithId(availableID).WithDefaultName(s_Everything_Query);

    setup.Installed->Everything.Matches.emplace_back(installedPackage, Criteria());
    setup.Installed->SearchFunction = [&](const SearchRequest& request)
    {
        RequireSearchRequestIncludes(request.Inclusions, PackageMatchField::PackageFamilyName, MatchType::Exact, pfn);

        SearchResult result;
        result.Matches.emplace_back(installedPackage, Criteria());
        return result;
    };

    setup.Available->Everything.Matches.emplace_back(availablePackage, Criteria());
    setup.Available->SearchFunction = [&](const SearchRequest& request)
    {
        if (request.Filters.empty())
        {
            RequireSearchRequestIncludes(request.Inclusions, PackageMatchField::PackageFamilyName, MatchType::Exact, pfn);
        }
        else
        {
            REQUIRE(request.Filters.size() == 1);
            RequireSearchRequestIncludes(request.Filters, PackageMatchField::Id, MatchType::CaseInsensitive, availableID);
        }

        SearchResult result;
        result.Matches.emplace_back(availablePackage, Criteria());
        return result;
    };

    setup.Tracking->GetIndex().AddManifest(availablePackage);

    SearchResult result = setup.Search();

    REQUIRE(result.Matches.size() == 1);
    REQUIRE(result.Matches[0].Package);
    REQUIRE(GetInstalledVersion(result.Matches[0].Package));
    REQUIRE(result.Matches[0].Package->GetInstalled()->GetSource().GetIdentifier() == setup.Available->Details.Identifier);
    REQUIRE(GetInstalledVersion(result.Matches[0].Package)->GetSource().GetIdentifier() == setup.Available->Details.Identifier);
    REQUIRE(result.Matches[0].Package->GetAvailable().size() == 1);
    REQUIRE(result.Matches[0].Package->GetAvailable()[0]->GetLatestVersion());
}

TEST_CASE("CompositeSource_TrackingPackageFound_MetadataPopulatedFromTracking", "[CompositeSource]")
{
    std::string availableID = "Available.ID";
    std::string pfn = "sortof_apfn";

    CompositeWithTrackingTestSetup setup;
    auto installedPackage = setup.MakeInstalled().WithPFN(pfn);
    auto availablePackage = setup.MakeAvailable().WithPFN(pfn).WithId(availableID).WithDefaultName(s_Everything_Query);

    setup.Installed->Everything.Matches.emplace_back(installedPackage, Criteria());
    setup.Installed->SearchFunction = [&](const SearchRequest& request)
    {
        RequireSearchRequestIncludes(request.Inclusions, PackageMatchField::PackageFamilyName, MatchType::Exact, pfn);

        SearchResult result;
        result.Matches.emplace_back(installedPackage, Criteria());
        return result;
    };

    setup.Available->Everything.Matches.emplace_back(availablePackage, Criteria());
    setup.Available->SearchFunction = [&](const SearchRequest& request)
    {
        if (request.Filters.empty())
        {
            RequireSearchRequestIncludes(request.Inclusions, PackageMatchField::PackageFamilyName, MatchType::Exact, pfn);
        }
        else
        {
            REQUIRE(request.Filters.size() == 1);
            RequireSearchRequestIncludes(request.Filters, PackageMatchField::Id, MatchType::CaseInsensitive, availableID);
        }

        SearchResult result;
        result.Matches.emplace_back(availablePackage, Criteria());
        return result;
    };

    auto manifestId = setup.Tracking->GetIndex().AddManifest(availablePackage);

    // Add test PackageVersionMetadata to be populated to InstalledVersion metadata
    setup.Tracking->GetIndex().SetMetadataByManifestId(manifestId, Repository::PackageVersionMetadata::TrackingWriteTime, "100");
    setup.Tracking->GetIndex().SetMetadataByManifestId(manifestId, Repository::PackageVersionMetadata::UserIntentArchitecture, "X86");
    setup.Tracking->GetIndex().SetMetadataByManifestId(manifestId, Repository::PackageVersionMetadata::UserIntentLocale, "en-US");
    setup.Tracking->GetIndex().SetMetadataByManifestId(manifestId, Repository::PackageVersionMetadata::InstalledArchitecture, "X86");
    setup.Tracking->GetIndex().SetMetadataByManifestId(manifestId, Repository::PackageVersionMetadata::InstalledLocale, "en-US");
    setup.Tracking->GetIndex().SetMetadataByManifestId(manifestId, Repository::PackageVersionMetadata::PinnedState, "PinnedByManifest");

    SearchResult result = setup.Search();

    REQUIRE(result.Matches.size() == 1);
    REQUIRE(result.Matches[0].Package);
    REQUIRE(GetInstalledVersion(result.Matches[0].Package));

    auto metadata = GetInstalledVersion(result.Matches[0].Package)->GetMetadata();
    REQUIRE(metadata[Repository::PackageVersionMetadata::UserIntentArchitecture] == "X86");
    REQUIRE(metadata[Repository::PackageVersionMetadata::UserIntentLocale] == "en-US");
    REQUIRE(metadata[Repository::PackageVersionMetadata::InstalledArchitecture] == "X86");
    REQUIRE(metadata[Repository::PackageVersionMetadata::InstalledLocale] == "en-US");
    REQUIRE(metadata[Repository::PackageVersionMetadata::PinnedState] == "PinnedByManifest");
}

TEST_CASE("CompositeSource_TrackingPackageFound_UserInstallerArgsPopulatedFromTracking", "[CompositeSource]")
{
    std::string availableID = "Available.ID";
    std::string pfn = "sortof_apfn";

    CompositeWithTrackingTestSetup setup;
    auto installedPackage = setup.MakeInstalled().WithPFN(pfn);
    auto availablePackage = setup.MakeAvailable().WithPFN(pfn).WithId(availableID).WithDefaultName(s_Everything_Query);

    setup.Installed->Everything.Matches.emplace_back(installedPackage, Criteria());
    setup.Installed->SearchFunction = [&](const SearchRequest& request)
    {
        RequireSearchRequestIncludes(request.Inclusions, PackageMatchField::PackageFamilyName, MatchType::Exact, pfn);

        SearchResult result;
        result.Matches.emplace_back(installedPackage, Criteria());
        return result;
    };

    setup.Available->Everything.Matches.emplace_back(availablePackage, Criteria());
    setup.Available->SearchFunction = [&](const SearchRequest& request)
    {
        if (request.Filters.empty())
        {
            RequireSearchRequestIncludes(request.Inclusions, PackageMatchField::PackageFamilyName, MatchType::Exact, pfn);
        }
        else
        {
            REQUIRE(request.Filters.size() == 1);
            RequireSearchRequestIncludes(request.Filters, PackageMatchField::Id, MatchType::CaseInsensitive, availableID);
        }

        SearchResult result;
        result.Matches.emplace_back(availablePackage, Criteria());
        return result;
    };

    auto manifestId = setup.Tracking->GetIndex().AddManifest(availablePackage);

    // InitialOverrideArguments and InitialCustomSwitches are only stored in the tracking catalog,
    // so they must be merged from there into the composite installed version's metadata.
    setup.Tracking->GetIndex().SetMetadataByManifestId(manifestId, Repository::PackageVersionMetadata::InitialOverrideArguments, "/silent /norestart");
    setup.Tracking->GetIndex().SetMetadataByManifestId(manifestId, Repository::PackageVersionMetadata::InitialCustomSwitches, "--no-telemetry");

    SearchResult result = setup.Search();

    REQUIRE(result.Matches.size() == 1);
    REQUIRE(result.Matches[0].Package);
    REQUIRE(GetInstalledVersion(result.Matches[0].Package));

    auto metadata = GetInstalledVersion(result.Matches[0].Package)->GetMetadata();
    REQUIRE(metadata[Repository::PackageVersionMetadata::InitialOverrideArguments] == "/silent /norestart");
    REQUIRE(metadata[Repository::PackageVersionMetadata::InitialCustomSwitches] == "--no-telemetry");
}

TEST_CASE("CompositeSource_TrackingFound_AvailableNot", "[CompositeSource]")
{
    std::string availableID = "Available.ID";
    std::string pfn = "sortof_apfn";

    CompositeWithTrackingTestSetup setup;
    auto installedPackage = setup.MakeInstalled().WithPFN(pfn);
    auto availablePackage = setup.MakeAvailable().WithPFN(pfn).WithId(availableID).WithDefaultName(s_Everything_Query);

    setup.Installed->Everything.Matches.emplace_back(installedPackage, Criteria());
    setup.Installed->SearchFunction = [&](const SearchRequest& request)
    {
        RequireSearchRequestIncludes(request.Inclusions, PackageMatchField::PackageFamilyName, MatchType::Exact, pfn);

        SearchResult result;
        result.Matches.emplace_back(installedPackage, Criteria());
        return result;
    };

    setup.Tracking->GetIndex().AddManifest(availablePackage);

    SearchResult result = setup.Search();

    REQUIRE(result.Matches.size() == 1);
    REQUIRE(result.Matches[0].Package);
    REQUIRE(GetInstalledVersion(result.Matches[0].Package));
    REQUIRE(result.Matches[0].Package->GetInstalled()->GetSource().GetIdentifier() == setup.Available->Details.Identifier);
    REQUIRE(GetInstalledVersion(result.Matches[0].Package)->GetSource().GetIdentifier() == setup.Available->Details.Identifier);
    REQUIRE(result.Matches[0].Package->GetAvailable().empty());
}

TEST_CASE("CompositeSource_TrackingFound_AvailablePath", "[CompositeSource]")
{
    CompositeWithTrackingTestSetup setup;

    std::string availableID = "Available.ID";
    std::string pfn = "sortof_apfn";

    auto installedPackage = setup.MakeInstalled().WithPFN(pfn);
    auto availablePackage = setup.MakeAvailable().WithPFN(pfn).WithId(availableID).WithDefaultName(s_Everything_Query);

    setup.Installed->SearchFunction = [&](const SearchRequest& request)
    {
        RequireSearchRequestIncludes(request.Inclusions, PackageMatchField::PackageFamilyName, MatchType::Exact, pfn);

        SearchResult result;
        result.Matches.emplace_back(installedPackage, Criteria(PackageMatchField::PackageFamilyName));
        return result;
    };

    setup.Available->Everything.Matches.emplace_back(availablePackage, Criteria());
    setup.Available->SearchFunction = [&](const SearchRequest& request)
    {
        REQUIRE(request.Filters.size() == 1);
        RequireSearchRequestIncludes(request.Filters, PackageMatchField::Id, MatchType::CaseInsensitive, availableID);

        SearchResult result;
        result.Matches.emplace_back(availablePackage, Criteria());
        return result;
    };

    setup.Tracking->GetIndex().AddManifest(availablePackage);

    SearchResult result = setup.Search();

    REQUIRE(result.Matches.size() == 1);
    REQUIRE(result.Matches[0].Package);
    REQUIRE(GetInstalledVersion(result.Matches[0].Package));
    REQUIRE(result.Matches[0].Package->GetInstalled()->GetSource().GetIdentifier() == setup.Available->Details.Identifier);
    REQUIRE(GetInstalledVersion(result.Matches[0].Package)->GetSource().GetIdentifier() == setup.Available->Details.Identifier);
    REQUIRE(result.Matches[0].Package->GetAvailable().size() == 1);
    REQUIRE(result.Matches[0].Package->GetAvailable()[0]->GetLatestVersion());
}

TEST_CASE("CompositeSource_TrackingFound_NotInstalled", "[CompositeSource]")
{
    std::string availableID = "Available.ID";
    std::string pfn = "sortof_apfn";

    CompositeWithTrackingTestSetup setup;
    auto installedPackage = setup.MakeInstalled().WithPFN(pfn);
    auto availablePackage = setup.MakeAvailable().WithPFN(pfn).WithId(availableID).WithDefaultName(s_Everything_Query);

    setup.Available->Everything.Matches.emplace_back(availablePackage, Criteria());

    setup.Tracking->GetIndex().AddManifest(availablePackage);

    SearchResult result = setup.Search();

    REQUIRE(result.Matches.empty());
}

TEST_CASE("CompositeSource_NullInstalledVersion", "[CompositeSource]")
{
    CompositeTestSetup setup;
    setup.Installed->Everything.Matches.emplace_back(setup.MakeAvailable(), Criteria());

    // We are mostly testing to see if a null installed version causes an AV or not
    SearchResult result = setup.Search();
    REQUIRE(result.Matches.size() == 0);
}

TEST_CASE("CompositeSource_NullAvailableVersion", "[CompositeSource]")
{
    CompositeTestSetup setup{ CompositeSearchBehavior::AvailablePackages };
    setup.Available->Everything.Matches.emplace_back(setup.MakeInstalled(), Criteria());

    // We are mostly testing to see if a null available version causes an AV or not
    REQUIRE_THROWS_HR(setup.Search(), E_UNEXPECTED);
}

struct ExpectedResultForPinBehavior
{
    ExpectedResultForPinBehavior(bool isUpdateAvailable, std::optional<std::string> latestAvailableVersion)
        : IsUpdateAvailable(isUpdateAvailable), LatestAvailableVersion(latestAvailableVersion) {}
    ExpectedResultForPinBehavior() {}

    bool IsUpdateAvailable = false;
    std::optional<std::string> LatestAvailableVersion;
};

struct ExpectedPackageVersionKey : public PackageVersionKey
{
    ExpectedPackageVersionKey(Utility::NormalizedString sourceId, Utility::NormalizedString version, Utility::NormalizedString channel, PinType pinType) :
        PackageVersionKey(sourceId, version, channel), PinnedState(pinType) {}

    PinType PinnedState;
};

struct ExpectedResultsForPinning
{
    std::map<PinBehavior, ExpectedResultForPinBehavior> ResultsForPinBehavior;
    std::vector<ExpectedPackageVersionKey> AvailableVersions;
};

void RequireExpectedResultsWithPin(std::shared_ptr<ICompositePackage> package, const ExpectedResultsForPinning& expectedResult, std::shared_ptr<IPackageVersion> packageVersion = {})
{
    PinningData pinningData{ PinningData::Disposition::ReadOnly };
    auto availableVersions = GetAvailableVersionsForInstalledVersion(package);

    if (!packageVersion)
    {
        packageVersion = GetInstalledVersion(package);
    }

    for (const auto& entry : expectedResult.ResultsForPinBehavior)
    {
        auto pinBehavior = entry.first;
        const auto& result = entry.second;

        auto evaluator = pinningData.CreatePinStateEvaluator(pinBehavior, packageVersion);
        auto latestAvailable = evaluator.GetLatestAvailableVersionForPins(availableVersions);

        REQUIRE(evaluator.IsUpdate(latestAvailable) == result.IsUpdateAvailable);

        if (result.LatestAvailableVersion.has_value())
        {
            REQUIRE(latestAvailable);
            REQUIRE(latestAvailable->GetManifest().Version == result.LatestAvailableVersion.value());
        }
        else
        {
            REQUIRE(!latestAvailable);
        }
    }

    auto availableVersionKeys = availableVersions->GetVersionKeys();
    REQUIRE(availableVersionKeys.size() == expectedResult.AvailableVersions.size());
    for (size_t i = 0; i < availableVersionKeys.size(); ++i)
    {
        auto evaluator = pinningData.CreatePinStateEvaluator(PinBehavior::ConsiderPins, packageVersion);

        auto availableVersion = availableVersions->GetVersion(expectedResult.AvailableVersions[i]);
        REQUIRE(availableVersion);
        REQUIRE(availableVersionKeys[i].SourceId == expectedResult.AvailableVersions[i].SourceId);
        REQUIRE(availableVersionKeys[i].Version == expectedResult.AvailableVersions[i].Version);
        REQUIRE(evaluator.EvaluatePinType(availableVersion) == expectedResult.AvailableVersions[i].PinnedState);
    }
}

TEST_CASE("CompositeSource_Pinning_AvailableVersionPinned", "[CompositeSource][PinFlow]")
{
    // We use an installed package that has 3 available versions: v1.0.0, v1.0.1 and v1.1.0.
    // Installed is v1.0.1
    // We then test the 4 possible pin states (unpinned, Pinned, Blocked, Gated)
    // with the 3 possible pin search behaviors (ignore, consider, include pinned)
    TempFile indexFile("pinningIndex", ".db");
    TestHook::SetPinningIndex_Override pinningIndexOverride(indexFile.GetPath());

    TestUserSettings userSettings;
    CompositeTestSetup setup;

    auto installedPackage = setup.MakeInstalled().WithVersion("1.0.1"sv);
    setup.Installed->Everything.Matches.emplace_back(installedPackage, Criteria());

    setup.Available->SearchFunction = [&](const SearchRequest&)
    {
        auto manifest1 = MakeDefaultManifest("1.0.0"sv);
        auto manifest2 = MakeDefaultManifest("1.0.1"sv);
        auto manifest3 = MakeDefaultManifest("1.1.0"sv);
        auto package = TestCompositePackage::Make(
            std::vector<Manifest::Manifest>{ manifest3, manifest2, manifest1 },
            setup.Available);

        SearchResult result;
        result.Matches.emplace_back(package, Criteria());
        return result;
    };

    ExpectedResultsForPinning expectedResult;
    // The result when ignoring pins is always the same
    expectedResult.ResultsForPinBehavior[PinBehavior::IgnorePins] = { /* IsUpdateAvailable */ true, /* LatestAvailableVersion */ "1.1.0" };

    PinKey pinKey("Id", setup.Available->Details.Identifier);
    auto pinningIndex = PinningIndex::OpenOrCreateDefault();
    REQUIRE(pinningIndex);

    SECTION("Unpinned")
    {
        // If there are no pins, the result should not change if we consider them
        expectedResult.ResultsForPinBehavior[PinBehavior::ConsiderPins] = expectedResult.ResultsForPinBehavior[PinBehavior::IgnorePins];
        expectedResult.ResultsForPinBehavior[PinBehavior::IncludePinned] = expectedResult.ResultsForPinBehavior[PinBehavior::IgnorePins];
        expectedResult.AvailableVersions = {
            { "AvailableTestSource1", "1.1.0", "", Pinning::PinType::Unknown },
            { "AvailableTestSource1", "1.0.1", "", Pinning::PinType::Unknown },
            { "AvailableTestSource1", "1.0.0", "", Pinning::PinType::Unknown },
        };
    }
    SECTION("Pinned")
    {
        pinningIndex->AddPin(Pin::CreatePinningPin(PinKey{ pinKey }));

        // Pinning pins are ignored with --include-pinned
        expectedResult.ResultsForPinBehavior[PinBehavior::IncludePinned] = expectedResult.ResultsForPinBehavior[PinBehavior::IgnorePins];

        expectedResult.ResultsForPinBehavior[PinBehavior::ConsiderPins] = { /* IsUpdateAvailable */ false, /* LatestAvailableVersion */ {} };
        expectedResult.AvailableVersions = {
            { "AvailableTestSource1", "1.1.0", "", Pinning::PinType::Pinning },
            { "AvailableTestSource1", "1.0.1", "", Pinning::PinType::Pinning },
            { "AvailableTestSource1", "1.0.0", "", Pinning::PinType::Pinning },
        };
    }
    SECTION("Blocked")
    {
        pinningIndex->AddPin(Pin::CreateBlockingPin(PinKey{ pinKey }));
        expectedResult.ResultsForPinBehavior[PinBehavior::ConsiderPins] = { /* IsUpdateAvailable */ false, /* LatestAvailableVersion */ {} };

        // Blocking pins are not affected by --include-pinned
        expectedResult.ResultsForPinBehavior[PinBehavior::IncludePinned] = expectedResult.ResultsForPinBehavior[PinBehavior::ConsiderPins];

        expectedResult.AvailableVersions = {
            { "AvailableTestSource1", "1.1.0", "", Pinning::PinType::Blocking },
            { "AvailableTestSource1", "1.0.1", "", Pinning::PinType::Blocking },
            { "AvailableTestSource1", "1.0.0", "", Pinning::PinType::Blocking },
        };
    }
    SECTION("Gated to 1.*")
    {
        pinningIndex->AddPin(Pin::CreateGatingPin(PinKey{ pinKey }, GatedVersion{ "1.*"sv }));
        expectedResult.ResultsForPinBehavior[PinBehavior::ConsiderPins] = { /* IsUpdateAvailable */ true, /* LatestAvailableVersion */ "1.1.0" };

        // Gating pins are not affected by --include-pinned
        expectedResult.ResultsForPinBehavior[PinBehavior::IncludePinned] = expectedResult.ResultsForPinBehavior[PinBehavior::ConsiderPins];

        expectedResult.AvailableVersions = {
            { "AvailableTestSource1", "1.1.0", "", Pinning::PinType::Unknown },
            { "AvailableTestSource1", "1.0.1", "", Pinning::PinType::Unknown },
            { "AvailableTestSource1", "1.0.0", "", Pinning::PinType::Unknown },
        };
    }
    SECTION("Gated to 1.0.*")
    {
        pinningIndex->AddPin(Pin::CreateGatingPin(PinKey{ pinKey }, GatedVersion{ "1.0.*"sv }));
        expectedResult.ResultsForPinBehavior[PinBehavior::ConsiderPins] = { /* IsUpdateAvailable */ false, /* LatestAvailableVersion */ "1.0.1" };

        // Gating pins are not affected by --include-pinned
        expectedResult.ResultsForPinBehavior[PinBehavior::IncludePinned] = expectedResult.ResultsForPinBehavior[PinBehavior::ConsiderPins];

        expectedResult.AvailableVersions = {
            { "AvailableTestSource1", "1.1.0", "", Pinning::PinType::Gating },
            { "AvailableTestSource1", "1.0.1", "", Pinning::PinType::Unknown },
            { "AvailableTestSource1", "1.0.0", "", Pinning::PinType::Unknown },
        };
    }

    SearchResult result = setup.Search();
    REQUIRE(result.Matches.size() == 1);
    auto package = result.Matches[0].Package;
    REQUIRE(package);

    RequireExpectedResultsWithPin(package, expectedResult);
}

TEST_CASE("CompositeSource_Pinning_OneSourcePinned", "[CompositeSource][PinFlow]")
{
    // We use an installed package that has 2 available sources.
    // If one of them is pinned, we should still get the updates from the other one.
    TempFile indexFile("pinningIndex", ".db");
    TestHook::SetPinningIndex_Override pinningIndexOverride(indexFile.GetPath());

    TestUserSettings userSettings;
    CompositeTestSetup setup;

    auto installedPackage = setup.MakeInstalled().WithVersion("1.0"sv);
    setup.Installed->Everything.Matches.emplace_back(installedPackage, Criteria());

    setup.Available->SearchFunction = [&](const SearchRequest&)
    {
        auto package = TestCompositePackage::Make(std::vector<Manifest::Manifest>{ MakeDefaultManifest("2.0"sv) }, setup.Available);

        SearchResult result;
        result.Matches.emplace_back(package, Criteria());
        return result;
    };

    std::shared_ptr<ComponentTestSource> secondAvailable = std::make_shared<ComponentTestSource>("SecondTestSource");
    setup.Composite.AddAvailableSource(Source{ secondAvailable });
    secondAvailable->SearchFunction = [&](const SearchRequest&)
    {
        auto package = TestCompositePackage::Make(std::vector<Manifest::Manifest>{ MakeDefaultManifest("1.1"sv) }, secondAvailable);

        SearchResult result;
        result.Matches.emplace_back(package, Criteria());
        return result;
    };

    {
        PinKey pinKey("Id", setup.Available->Details.Identifier);
        auto pinningIndex = PinningIndex::OpenOrCreateDefault();
        REQUIRE(pinningIndex);
        pinningIndex->AddPin(Pin::CreatePinningPin(PinKey{ pinKey }));
    }

    ExpectedResultsForPinning expectedResult;
    expectedResult.ResultsForPinBehavior[PinBehavior::IgnorePins] = { /* IsUpdateAvailable */ true, /* LatestAvailableVersion */ "2.0" };
    expectedResult.ResultsForPinBehavior[PinBehavior::ConsiderPins] = { /* IsUpdateAvailable */ true, /* LatestAvailableVersion */ "1.1" };
    expectedResult.ResultsForPinBehavior[PinBehavior::IncludePinned] = { /* IsUpdateAvailable */ true, /* LatestAvailableVersion */ "2.0" };
    expectedResult.AvailableVersions = {
        { "AvailableTestSource1", "2.0", "", Pinning::PinType::Pinning },
        { "SecondTestSource", "1.1", "", Pinning::PinType::Unknown },
    };

    SearchResult result = setup.Search();
    REQUIRE(result.Matches.size() == 1);
    auto package = result.Matches[0].Package;
    REQUIRE(package);
    RequireExpectedResultsWithPin(package, expectedResult);
}

TEST_CASE("CompositeSource_Pinning_OneSourceGated", "[CompositeSource][PinFlow]")
{
    // We use an installed package that has 2 available sources.
    // If one of them has a gating pin, we should still get the updates from it
    TempFile indexFile("pinningIndex", ".db");
    TestHook::SetPinningIndex_Override pinningIndexOverride(indexFile.GetPath());

    TestUserSettings userSettings;
    CompositeTestSetup setup;

    auto installedPackage = setup.MakeInstalled().WithVersion("1.0.1"sv);
    setup.Installed->Everything.Matches.emplace_back(installedPackage, Criteria());

    setup.Available->SearchFunction = [&](const SearchRequest&)
    {
        auto package = TestCompositePackage::Make(
            std::vector<Manifest::Manifest>{
                MakeDefaultManifest("2.0"sv),
                MakeDefaultManifest("1.2"sv),
            },
            setup.Available);

        SearchResult result;
        result.Matches.emplace_back(package, Criteria());
        return result;
    };

    std::shared_ptr<ComponentTestSource> secondAvailable = std::make_shared<ComponentTestSource>("SecondTestSource");
    setup.Composite.AddAvailableSource(Source{ secondAvailable });
    secondAvailable->SearchFunction = [&](const SearchRequest&)
    {
        auto package = TestCompositePackage::Make(std::vector<Manifest::Manifest>{ MakeDefaultManifest("1.1"sv) }, secondAvailable);

        SearchResult result;
        result.Matches.emplace_back(package, Criteria());
        return result;
    };

    {
        PinKey pinKey("Id", setup.Available->Details.Identifier);
        auto pinningIndex = PinningIndex::OpenOrCreateDefault();
        REQUIRE(pinningIndex);
        pinningIndex->AddPin(Pin::CreateGatingPin(PinKey{ pinKey }, GatedVersion{ "1.*"sv }));
    }

    ExpectedResultsForPinning expectedResult;
    expectedResult.ResultsForPinBehavior[PinBehavior::IgnorePins] = { /* IsUpdateAvailable */ true, /* LatestAvailableVersion */ "2.0" };
    expectedResult.ResultsForPinBehavior[PinBehavior::ConsiderPins] = { /* IsUpdateAvailable */ true, /* LatestAvailableVersion */ "1.2" };
    expectedResult.ResultsForPinBehavior[PinBehavior::IncludePinned] = { /* IsUpdateAvailable */ true, /* LatestAvailableVersion */ "1.2" };
    expectedResult.AvailableVersions = {
        { "AvailableTestSource1", "2.0", "", Pinning::PinType::Gating },
        { "AvailableTestSource1", "1.2", "", Pinning::PinType::Unknown },
        { "SecondTestSource", "1.1", "", Pinning::PinType::Unknown },
    };

    SearchResult result = setup.Search();
    REQUIRE(result.Matches.size() == 1);
    auto package = result.Matches[0].Package;
    REQUIRE(package);
    RequireExpectedResultsWithPin(package, expectedResult);
}

TEST_CASE("CompositeSource_Pinning_MultipleInstalled", "[CompositeSource][PinFlow]")
{
    // Tests the case where multiple installed packages match to a single available package.
    // If one of the two installed packages is pinned, when searching we should get
    // two Composite packages, with only one of them pinned.
    TempFile indexFile("pinningIndex", ".db");
    TestHook::SetPinningIndex_Override pinningIndexOverride(indexFile.GetPath());

    TestUserSettings userSettings;
    
    std::string packageId = "packageId";
    std::string productCode1 = "product-code1";
    std::string productCode2 = "product-code2";

    CompositeTestSetup setup;

    // Installed packages differ in product code and version
    auto installedPackage1 = setup.MakeInstalled().WithId(productCode1).WithPC(productCode1).WithVersion("1.1"sv);
    auto installedPackage2 = setup.MakeInstalled().WithId(productCode2).WithPC(productCode2).WithVersion("1.2"sv);

    setup.Installed->SearchFunction = [&](const SearchRequest& request)
    {
        bool isSearchById = SearchRequestIncludes(request.Inclusions, PackageMatchField::Id, MatchType::Exact, packageId);

        SearchResult result;
        if (isSearchById || SearchRequestIncludes(request.Inclusions, PackageMatchField::ProductCode, MatchType::Exact, productCode1))
        {
            result.Matches.emplace_back(installedPackage1, Criteria(request.Inclusions[0].Field));
        }

        if (isSearchById || SearchRequestIncludes(request.Inclusions, PackageMatchField::ProductCode, MatchType::Exact, productCode2))
        {
            result.Matches.emplace_back(installedPackage2, Criteria(request.Inclusions[0].Field));
        }

        return result;
    };

    // Available package has the same ID, no product code, and different version from both the installed packages;
    setup.Available->SearchFunction = [&](const SearchRequest&)
    {
        SearchResult result;
        result.Matches.emplace_back(setup.MakeAvailable().WithId(packageId).WithVersion("2.0"sv), Criteria());
        return result;
    };

    // We will pin the first package only
    PinKey pinKey = PinKey::GetPinKeyForInstalled(productCode1);
    auto pinningIndex = PinningIndex::OpenOrCreateDefault();
    REQUIRE(pinningIndex);

    // We will check the pinning status for both installed packages
    ExpectedResultsForPinning expectedResult1;
    ExpectedResultsForPinning expectedResult2;

    expectedResult1.ResultsForPinBehavior[PinBehavior::IgnorePins]
        = { /* IsUpdateAvailable */ true, /* LatestAvailableVersion */ "2.0" };

    // The second package is never pinned, so its result is always the same
    expectedResult2.ResultsForPinBehavior[PinBehavior::IgnorePins]
        = expectedResult2.ResultsForPinBehavior[PinBehavior::ConsiderPins]
        = expectedResult2.ResultsForPinBehavior[PinBehavior::IncludePinned]
        = { /* IsUpdateAvailable */ true, /* LatestAvailableVersion */ "2.0" };
    expectedResult2.AvailableVersions = {
        { "AvailableTestSource1", "2.0", "", Pinning::PinType::Unknown },
    };

    SECTION("Unpinned")
    {
        // If there are no pins, the result should not change if we consider them
        expectedResult1.ResultsForPinBehavior[PinBehavior::ConsiderPins]
            = expectedResult1.ResultsForPinBehavior[PinBehavior::IncludePinned]
            = expectedResult1.ResultsForPinBehavior[PinBehavior::IgnorePins];
        expectedResult1.AvailableVersions = {
            { "AvailableTestSource1", "2.0", "", Pinning::PinType::Unknown },
        };
    }
    SECTION("Pinned")
    {
        pinningIndex->AddPin(Pin::CreatePinningPin(PinKey{ pinKey }));

        // Pinning pins are ignored with --include-pinned
        expectedResult1.ResultsForPinBehavior[PinBehavior::IncludePinned] = expectedResult1.ResultsForPinBehavior[PinBehavior::IgnorePins];

        expectedResult1.ResultsForPinBehavior[PinBehavior::ConsiderPins] = { /* IsUpdateAvailable */ false, /* LatestAvailableVersion */ {} };
        expectedResult1.AvailableVersions = {
            { "AvailableTestSource1", "2.0", "", Pinning::PinType::Pinning },
        };
    }
    SECTION("Blocked")
    {
        pinningIndex->AddPin(Pin::CreateBlockingPin(PinKey{ pinKey }));
        expectedResult1.ResultsForPinBehavior[PinBehavior::ConsiderPins] = { /* IsUpdateAvailable */ false, /* LatestAvailableVersion */ {} };

        // Blocking pins are not affected by --include-pinned
        expectedResult1.ResultsForPinBehavior[PinBehavior::IncludePinned] = expectedResult1.ResultsForPinBehavior[PinBehavior::ConsiderPins];

        expectedResult1.AvailableVersions = {
            { "AvailableTestSource1", "2.0", "", Pinning::PinType::Blocking },
        };
    }

    SearchRequest searchRequest;
    searchRequest.Inclusions.emplace_back(PackageMatchField::Id, MatchType::Exact, packageId);
    SearchResult result = setup.Composite.Search(searchRequest);

    REQUIRE(result.Matches.size() == 1);
    auto installedPackage = result.Matches[0].Package->GetInstalled();
    REQUIRE(installedPackage);
    auto installedVersions = installedPackage->GetVersionKeys();
    REQUIRE(installedVersions.size() == 2);

    // Here we assume that the order we return the packages in the installed source
    // search is preserved. We'll need to change it if that stops being the case.
    auto packageVersion1 = installedPackage->GetVersion(installedVersions[1]);
    REQUIRE(packageVersion1);

    auto packageVersion2 = installedPackage->GetVersion(installedVersions[0]);
    REQUIRE(packageVersion2);

    RequireExpectedResultsWithPin(result.Matches[0].Package, expectedResult1, packageVersion1);
    RequireExpectedResultsWithPin(result.Matches[0].Package, expectedResult2, packageVersion2);
}

TEST_CASE("CompositeSource_Pinning_UnpinnedLatest_DoesNotReadVersionData", "[CompositeSource][PinFlow]")
{
    TempFile indexFile("pinningIndex", ".db");
    TestHook::SetPinningIndex_Override pinningIndexOverride(indexFile.GetPath());

    TestUserSettings userSettings;
    CompositeTestSetup setup;

    auto installedPackage = setup.MakeInstalled().WithVersion("1.0"sv);
    setup.Installed->Everything.Matches.emplace_back(installedPackage, Criteria());

    setup.Available->SearchFunction = [&](const SearchRequest&)
    {
        auto latestManifest = MakeDefaultManifest("2.0"sv);
        auto olderManifest = MakeDefaultManifest("1.5"sv);
        auto package = TestCompositePackage::Make(std::vector<Manifest::Manifest>{ latestManifest, olderManifest }, setup.Available);

        SearchResult result;
        result.Matches.emplace_back(package, Criteria());
        return result;
    };

    auto pinningIndex = PinningIndex::OpenOrCreateDefault();
    REQUIRE(pinningIndex);

    PinKey pinKey("Id", setup.Available->Details.Identifier);
    PinBehavior pinBehavior = PinBehavior::ConsiderPins;
    std::string expectedLatestVersion = "2.0";
    bool expectVersionDataRead = false;

    SECTION("Empty pin database")
    {
    }
    SECTION("Pin on another package")
    {
        pinningIndex->AddPin(Pin::CreateBlockingPin(PinKey{ "Other.Id", setup.Available->Details.Identifier }));
    }
    SECTION("Gating pin allows the latest version")
    {
        pinningIndex->AddPin(Pin::CreateGatingPin(pinKey, GatedVersion{ "2.*"sv }));
    }
    SECTION("Pinning pin is ignored with --include-pinned")
    {
        pinningIndex->AddPin(Pin::CreatePinningPin(pinKey));
        pinBehavior = PinBehavior::IncludePinned;
    }
    SECTION("Gating pin blocks the latest version")
    {
        pinningIndex->AddPin(Pin::CreateGatingPin(pinKey, GatedVersion{ "1.*"sv }));
        expectedLatestVersion = "1.5";
        expectVersionDataRead = true;
    }

    SearchResult result = setup.Search();
    REQUIRE(result.Matches.size() == 1);
    auto package = result.Matches[0].Package;
    REQUIRE(package);

    PinningData pinningData{ PinningData::Disposition::ReadOnly };
    auto installedVersion = GetInstalledVersion(package);
    auto availableVersions = GetAvailableVersionsForInstalledVersion(package, installedVersion);
    auto evaluator = pinningData.CreatePinStateEvaluator(pinBehavior, installedVersion);

    size_t versionDataCallsBefore = setup.Available->CountOfCallsRequiringVersionData;
    auto latestAvailable = evaluator.GetLatestAvailableVersionForPins(availableVersions);
    size_t versionDataCalls = setup.Available->CountOfCallsRequiringVersionData - versionDataCallsBefore;

    REQUIRE(latestAvailable);
    REQUIRE(latestAvailable->GetProperty(PackageVersionProperty::Version).get() == expectedLatestVersion);
    REQUIRE((versionDataCalls > 0) == expectVersionDataRead);
}

TEST_CASE("CompositeSource_Pinning_UnpinnedLatestMultipleSources_DoesNotReadVersionData", "[CompositeSource][PinFlow]")
{
    TempFile indexFile("pinningIndex", ".db");
    TestHook::SetPinningIndex_Override pinningIndexOverride(indexFile.GetPath());

    TestUserSettings userSettings;
    CompositeTestSetup setup;

    auto installedPackage = setup.MakeInstalled().WithVersion("1.0"sv);
    setup.Installed->Everything.Matches.emplace_back(installedPackage, Criteria());

    setup.Available->SearchFunction = [&](const SearchRequest&)
    {
        auto package = TestCompositePackage::Make(std::vector<Manifest::Manifest>{ MakeDefaultManifest("1.5"sv) }, setup.Available);

        SearchResult result;
        result.Matches.emplace_back(package, Criteria());
        return result;
    };

    std::shared_ptr<ComponentTestSource> secondAvailable = std::make_shared<ComponentTestSource>("SecondTestSource");
    setup.Composite.AddAvailableSource(Source{ secondAvailable });
    secondAvailable->SearchFunction = [&](const SearchRequest&)
    {
        auto package = TestCompositePackage::Make(std::vector<Manifest::Manifest>{ MakeDefaultManifest("2.0"sv) }, secondAvailable);

        SearchResult result;
        result.Matches.emplace_back(package, Criteria());
        return result;
    };

    auto pinningIndex = PinningIndex::OpenOrCreateDefault();
    REQUIRE(pinningIndex);
    pinningIndex->AddPin(Pin::CreateBlockingPin(PinKey{ "Other.Id", setup.Available->Details.Identifier }));

    SearchResult result = setup.Search();
    REQUIRE(result.Matches.size() == 1);
    auto package = result.Matches[0].Package;
    REQUIRE(package);

    PinningData pinningData{ PinningData::Disposition::ReadOnly };
    auto installedVersion = GetInstalledVersion(package);
    auto availableVersions = GetAvailableVersionsForInstalledVersion(package, installedVersion);
    auto evaluator = pinningData.CreatePinStateEvaluator(PinBehavior::ConsiderPins, installedVersion);

    size_t firstSourceVersionDataCalls = setup.Available->CountOfCallsRequiringVersionData;
    size_t secondSourceVersionDataCalls = secondAvailable->CountOfCallsRequiringVersionData;

    auto latestAvailable = evaluator.GetLatestAvailableVersionForPins(availableVersions);

    REQUIRE(latestAvailable);
    REQUIRE(latestAvailable->GetProperty(PackageVersionProperty::Version).get() == "2.0");
    REQUIRE(latestAvailable->GetSource().GetIdentifier() == "SecondTestSource");
    REQUIRE(setup.Available->CountOfCallsRequiringVersionData == firstSourceVersionDataCalls);
    REQUIRE(secondAvailable->CountOfCallsRequiringVersionData == secondSourceVersionDataCalls);
}

TEST_CASE("CompositeSource_Pinning_LatestVersionFollowsInstalledChannelAcrossSources", "[CompositeSource][PinFlow]")
{
    TempFile indexFile("pinningIndex", ".db");
    TestHook::SetPinningIndex_Override pinningIndexOverride(indexFile.GetPath());
    TestUserSettings userSettings;
    CompositeTestSetup setup;
    setup.Installed->Everything.Matches.emplace_back(setup.MakeInstalled().WithVersion("1.0"sv), Criteria());

    setup.Available->SearchFunction = [&](const SearchRequest&)
    {
        SearchResult result;
        result.Matches.emplace_back(setup.MakeAvailable().WithVersion("2.0"sv).WithChannel("Preview"), Criteria());
        return result;
    };

    auto secondAvailable = std::make_shared<ComponentTestSource>("SecondTestSource");
    setup.Composite.AddAvailableSource(Source{ secondAvailable });
    secondAvailable->SearchFunction = [&](const SearchRequest&)
    {
        SearchResult result;
        result.Matches.emplace_back(setup.MakeAvailable(secondAvailable).WithVersion("1.5"sv), Criteria());
        return result;
    };

    auto pinningIndex = PinningIndex::OpenOrCreateDefault();
    REQUIRE(pinningIndex);

    auto result = setup.Search();
    REQUIRE(result.Matches.size() == 1);
    auto package = result.Matches[0].Package;
    REQUIRE(package);
    REQUIRE(package->GetAvailable().size() == 2);

    PinningData pinningData{ PinningData::Disposition::ReadOnly };
    REQUIRE(pinningData.IsDatabaseConnected());
    auto installedVersion = GetInstalledVersion(package);
    auto availableVersions = GetAvailableVersionsForInstalledVersion(package, installedVersion);
    auto evaluator = pinningData.CreatePinStateEvaluator(PinBehavior::ConsiderPins, installedVersion);

    auto latestAvailable = evaluator.GetLatestAvailableVersionForPins(availableVersions);

    REQUIRE(latestAvailable);
    CHECK(latestAvailable->GetProperty(PackageVersionProperty::Version).get() == "1.5");
    CHECK(latestAvailable->GetProperty(PackageVersionProperty::Channel).get().empty());
    CHECK(latestAvailable->GetSource().GetIdentifier() == secondAvailable->Details.Identifier);
    CHECK(evaluator.IsUpdate(latestAvailable));
}

TEST_CASE("CompositeSource_Pinning_SkipsSourceWithNoLatestVersion", "[CompositeSource][PinFlow]")
{
    TempFile indexFile("pinningIndex", ".db");
    TestHook::SetPinningIndex_Override pinningIndexOverride(indexFile.GetPath());
    TestUserSettings userSettings;
    CompositeTestSetup setup;

    setup.Installed->Everything.Matches.emplace_back(setup.MakeInstalled().WithVersion("1.0"sv).WithPC("pc1"), Criteria());

    auto index = SQLiteIndex::CreateNew(SQLITE_MEMORY_DB_CONNECTION_TARGET, SQLite::Version::LatestForMajor(1));
    index.AddManifest(TestManifestHelper().WithVersion("2.0"sv).WithChannel("Preview").WithPC("pc1"), "preview.yaml");
    index.AddManifest(TestManifestHelper().WithId("Other.Id").WithDefaultName("Other"), "other.yaml");
    auto previewSource = std::make_shared<SQLiteIndexSource>(setup.Available->Details, std::move(index));
    setup.Available->SearchFunction = [&](const SearchRequest& request)
    {
        return previewSource->Search(request);
    };

    auto secondAvailable = std::make_shared<ComponentTestSource>("SecondTestSource");
    setup.Composite.AddAvailableSource(Source{ secondAvailable });
    secondAvailable->SearchFunction = [&](const SearchRequest&)
    {
        SearchResult result;
        result.Matches.emplace_back(setup.MakeAvailable(secondAvailable).WithVersion("1.5"sv), Criteria());
        return result;
    };

    auto pinningIndex = PinningIndex::OpenOrCreateDefault();
    REQUIRE(pinningIndex);

    auto result = setup.Search();
    REQUIRE(result.Failures.empty());
    REQUIRE(result.Matches.size() == 1);
    auto package = result.Matches[0].Package;
    REQUIRE(package);
    REQUIRE(package->GetAvailable().size() == 2);
    auto previewPackage = GetAvailablePackageFromSource(package, previewSource->GetIdentifier());
    REQUIRE(previewPackage);
    REQUIRE_FALSE(previewPackage->GetLatestVersion());

    PinningData pinningData{ PinningData::Disposition::ReadOnly };
    REQUIRE(pinningData.IsDatabaseConnected());
    auto installedVersion = GetInstalledVersion(package);
    REQUIRE(installedVersion);
    REQUIRE(installedVersion->GetProperty(PackageVersionProperty::Version).get() == "1.0");
    auto availableVersions = GetAvailableVersionsForInstalledVersion(package, installedVersion);
    auto evaluator = pinningData.CreatePinStateEvaluator(PinBehavior::ConsiderPins, installedVersion);

    auto latestAvailable = evaluator.GetLatestAvailableVersionForPins(availableVersions);

    REQUIRE(latestAvailable);
    CHECK(latestAvailable->GetProperty(PackageVersionProperty::Version).get() == "1.5");
    CHECK(latestAvailable->GetProperty(PackageVersionProperty::Channel).get().empty());
    CHECK(latestAvailable->GetSource().GetIdentifier() == secondAvailable->Details.Identifier);
    CHECK(evaluator.IsUpdate(latestAvailable));
}

TEST_CASE("CompositeSource_Pinning_LatestVersionFollowsInstalledChannel", "[CompositeSource][PinFlow]")
{
    TempFile indexFile("pinningIndex", ".db");
    TestHook::SetPinningIndex_Override pinningIndexOverride(indexFile.GetPath());

    TestUserSettings userSettings;
    CompositeTestSetup setup;

    std::string channel = "Channel";

    auto installedPackage = setup.MakeInstalled().WithVersion("1.0"sv).WithChannel(channel);
    setup.Installed->Everything.Matches.emplace_back(installedPackage, Criteria());

    setup.Available->SearchFunction = [&](const SearchRequest&)
    {
        auto noChannelManifest = MakeDefaultManifest("2.0"sv);
        auto hasChannelManifest = MakeDefaultManifest("1.5"sv);
        hasChannelManifest.Channel = channel;
        auto package = TestCompositePackage::Make(std::vector<Manifest::Manifest>{ noChannelManifest, hasChannelManifest }, setup.Available);

        SearchResult result;
        result.Matches.emplace_back(package, Criteria());
        return result;
    };

    auto pinningIndex = PinningIndex::OpenOrCreateDefault();
    REQUIRE(pinningIndex);
    pinningIndex->AddPin(Pin::CreateBlockingPin(PinKey{ "Other.Id", setup.Available->Details.Identifier }));

    SearchResult result = setup.Search();
    REQUIRE(result.Matches.size() == 1);
    auto package = result.Matches[0].Package;
    REQUIRE(package);

    PinningData pinningData{ PinningData::Disposition::ReadOnly };
    auto installedVersion = GetInstalledVersion(package);
    auto availableVersions = GetAvailableVersionsForInstalledVersion(package, installedVersion);
    auto evaluator = pinningData.CreatePinStateEvaluator(PinBehavior::ConsiderPins, installedVersion);

    auto latestAvailable = evaluator.GetLatestAvailableVersionForPins(availableVersions);

    REQUIRE(latestAvailable);
    REQUIRE(latestAvailable->GetProperty(PackageVersionProperty::Version).get() == "1.5");
    REQUIRE(latestAvailable->GetProperty(PackageVersionProperty::Channel).get() == channel);
}

TEST_CASE("CompositeSource_CorrelateToInstalledContainsManifestData", "[CompositeSource]")
{
    CompositeTestSetup setup;
    setup.Installed->SearchFunction = [&](const SearchRequest& request)
    {
        if (request.Purpose == SearchPurpose::CorrelationToInstalled)
        {
            bool expectedSearchFound = false;
            for (const auto& inclusion : request.Inclusions)
            {
                if (inclusion.Field == PackageMatchField::ProductCode && inclusion.Value == "hello")
                {
                    expectedSearchFound = true;
                    break;
                }
            }

            REQUIRE(expectedSearchFound);
        }

        SearchResult result;
        return result;
    };
    setup.Available->SearchFunction = [&](const SearchRequest&)
    {
        SearchResult result;
        result.Matches.emplace_back(setup.MakeAvailable().WithPC("hello"), Criteria());
        return result;
    };

    SearchRequest request;
    request.Query = RequestMatch(MatchType::Exact, "NotForEverything");
    SearchResult result = setup.Composite.Search(request);
}

TEST_CASE("CompositeSource_Respects_FeatureFlag_ManifestMayContainAdditionalSystemReferenceStrings", "[CompositeSource]")
{
    std::string id = "Special test ID";
    std::string productCode1 = "product-code1";

    CompositeTestSetup setup;
    bool productCodeSearched = false;
    setup.Installed->SearchFunction = [&](const SearchRequest& request)
        {
            for (const auto& inclusion : request.Inclusions)
            {
                if (inclusion.Field == PackageMatchField::ProductCode)
                {
                    productCodeSearched = true;
                }
            }

            return SearchResult{};
        };
    setup.Available->SearchFunction = [&](const SearchRequest&)
        {
            SearchResult result;
            result.Matches.emplace_back(setup.MakeAvailable().WithId(id).WithPC(productCode1).HideSRS(), Criteria());
            return result;
        };

    SECTION("Feature false")
    {
        SearchRequest request;
        request.Query = RequestMatch(MatchType::Exact, "NotForEverything");
        SearchResult result = setup.Composite.Search(request);

        REQUIRE(!productCodeSearched);
    }
    SECTION("Feature true")
    {
        setup.Available->QueryFeatureFlagFunction = [](SourceFeatureFlag flag)
            {
                return (flag == SourceFeatureFlag::ManifestMayContainAdditionalSystemReferenceStrings);
            };

        SearchRequest request;
        request.Query = RequestMatch(MatchType::Exact, "NotForEverything");
        SearchResult result = setup.Composite.Search(request);

        REQUIRE(productCodeSearched);
    }
}

TEST_CASE("CompositeSource_SxS_TwoVersions_NoAvailable", "[CompositeSource][SideBySide]")
{
    std::string productCode1 = "PC1";
    std::string productCode2 = "PC2";

    CompositeTestSetup setup;
    auto availablePackage = setup.MakeAvailable();

    setup.Installed->Everything.Matches.emplace_back(setup.MakeInstalled().WithVersion("1.0").WithPC(productCode1), Criteria());
    setup.Installed->Everything.Matches.emplace_back(setup.MakeInstalled().WithVersion("2.0").WithPC(productCode2), Criteria());

    SearchResult result = setup.Search();

    REQUIRE(result.Matches.size() == 2);
}

TEST_CASE("CompositeSource_SxS_TwoVersions_DifferentAvailable", "[CompositeSource][SideBySide]")
{
    std::string productCode1 = "PC1";
    std::string productCode2 = "PC2";

    CompositeTestSetup setup;
    auto availablePackage1 = setup.MakeAvailable().ToPackage();
    auto availablePackage2 = setup.MakeAvailable().ToPackage();

    setup.Installed->Everything.Matches.emplace_back(setup.MakeInstalled().WithVersion("1.0").WithPC(productCode1), Criteria());
    setup.Installed->Everything.Matches.emplace_back(setup.MakeInstalled().WithVersion("2.0").WithPC(productCode2), Criteria());

    setup.Available->SearchFunction = [&](const SearchRequest& request)
        {
            SearchResult result;

            std::string productCode;
            for (const auto& item : request.Inclusions)
            {
                if (item.Field == PackageMatchField::ProductCode)
                {
                    productCode = item.Value;
                    break;
                }
            }

            if (productCode == productCode1)
            {
                result.Matches.emplace_back(availablePackage1, Criteria());
            }
            else if (productCode == productCode1)
            {
                result.Matches.emplace_back(availablePackage2, Criteria());
            }

            return result;
        };

    SearchResult result = setup.Search();

    REQUIRE(result.Matches.size() == 2);
}

TEST_CASE("CompositeSource_SxS_DifferentPackagesWithNoLatestVersionDoNotFold", "[CompositeSource][SideBySide]")
{
    CompositeTestSetup setup;
    setup.Installed->Everything.Matches.emplace_back(setup.MakeInstalled().WithId("First.Id").WithPC("pc1"), Criteria());
    setup.Installed->Everything.Matches.emplace_back(setup.MakeInstalled().WithId("Second.Id").WithPC("pc2"), Criteria());

    auto sharedPackage = setup.MakeAvailable().WithId("Shared.Id").ToPackage();
    setup.Available->SearchFunction = [&](const SearchRequest&)
    {
        SearchResult result;
        result.Matches.emplace_back(sharedPackage, Criteria());
        return result;
    };

    auto index = SQLiteIndex::CreateNew(SQLITE_MEMORY_DB_CONNECTION_TARGET, SQLite::Version::LatestForMajor(1));
    index.AddManifest(TestManifestHelper().WithId("First.Id").WithDefaultName("First").WithChannel("Preview").WithPC("pc1"), "first.yaml");
    index.AddManifest(TestManifestHelper().WithId("Second.Id").WithDefaultName("Second").WithChannel("Preview").WithPC("pc2"), "second.yaml");
    index.AddManifest(TestManifestHelper().WithId("Other.Id").WithDefaultName("Other"), "other.yaml");
    SourceDetails details;
    details.Identifier = "PreviewSource";
    auto previewSource = std::make_shared<SQLiteIndexSource>(details, std::move(index));
    setup.Composite.AddAvailableSource(Source{ previewSource });

    auto result = setup.Search();
    REQUIRE(result.Failures.empty());
    REQUIRE(result.Matches.size() == 2);
    for (const auto& match : result.Matches)
    {
        REQUIRE(match.Package);
        auto installedVersion = GetInstalledVersion(match.Package);
        REQUIRE(installedVersion);
        REQUIRE(GetAvailablePackageFromSource(match.Package, setup.Available->GetIdentifier()) == sharedPackage->Available[0]);
        auto previewPackage = GetAvailablePackageFromSource(match.Package, previewSource->GetIdentifier());
        REQUIRE(previewPackage);
        REQUIRE_FALSE(previewPackage->GetLatestVersion());
        auto keys = previewPackage->GetVersionKeys();
        REQUIRE(keys.size() == 1);
        auto previewVersion = previewPackage->GetVersion(keys[0]);
        REQUIRE(previewVersion);
        CHECK(previewVersion->GetProperty(PackageVersionProperty::Id).get() == installedVersion->GetProperty(PackageVersionProperty::Id).get());
    }
}

TEST_CASE("CompositeSource_SxS_TwoVersions_SameAvailable", "[CompositeSource][SideBySide]")
{
    std::string version1 = "1.0";
    std::string version2 = "2.0";
    std::string productCode1 = "PC1";
    std::string productCode2 = "PC2";

    CompositeTestSetup setup;
    auto availablePackage = setup.MakeAvailable().ToPackage();

    setup.Installed->Everything.Matches.emplace_back(setup.MakeInstalled().WithVersion(version1).WithPC(productCode1), Criteria());
    setup.Installed->Everything.Matches.emplace_back(setup.MakeInstalled().WithVersion(version2).WithPC(productCode2), Criteria());

    setup.Available->SearchFunction = [&](const SearchRequest&)
        {
            SearchResult result;
            result.Matches.emplace_back(availablePackage, Criteria());
            return result;
        };

    SearchResult result = setup.Search();

    REQUIRE(result.Matches.size() == 1);
    auto package = result.Matches[0].Package;
    REQUIRE(package);
    auto installedPackage = package->GetInstalled();
    REQUIRE(installedPackage);
    auto installedVersions = installedPackage->GetVersionKeys();
    REQUIRE(installedVersions.size() == 2);
    REQUIRE(std::any_of(installedVersions.begin(), installedVersions.end(), [&](const PackageVersionKey& key) { return key.Version == version1; }));
    REQUIRE(std::any_of(installedVersions.begin(), installedVersions.end(), [&](const PackageVersionKey& key) { return key.Version == version2; }));
    auto availablePackages = package->GetAvailable();
    REQUIRE(availablePackages.size() == 1);
    REQUIRE(availablePackages[0]->IsSame(availablePackage->Available[0].get()));
}

TEST_CASE("CompositeSource_SxS_ThreeVersions_SameAvailable", "[CompositeSource][SideBySide]")
{
    std::string version1 = "1.0";
    std::string version2 = "2.0";
    std::string version3 = "3.0";
    std::string productCode1 = "PC1";
    std::string productCode2 = "PC2";
    std::string productCode3 = "PC3";

    CompositeTestSetup setup;
    auto availablePackage = setup.MakeAvailable().ToPackage();

    setup.Installed->Everything.Matches.emplace_back(setup.MakeInstalled().WithVersion(version1).WithPC(productCode1), Criteria());
    setup.Installed->Everything.Matches.emplace_back(setup.MakeInstalled().WithVersion(version2).WithPC(productCode2), Criteria());
    setup.Installed->Everything.Matches.emplace_back(setup.MakeInstalled().WithVersion(version3).WithPC(productCode3), Criteria());

    setup.Available->SearchFunction = [&](const SearchRequest&)
        {
            SearchResult result;
            result.Matches.emplace_back(availablePackage, Criteria());
            return result;
        };

    SearchResult result = setup.Search();

    REQUIRE(result.Matches.size() == 1);
    auto package = result.Matches[0].Package;
    REQUIRE(package);
    auto installedPackage = package->GetInstalled();
    REQUIRE(installedPackage);
    auto installedVersions = installedPackage->GetVersionKeys();
    REQUIRE(installedVersions.size() == 3);
    REQUIRE(std::any_of(installedVersions.begin(), installedVersions.end(), [&](const PackageVersionKey& key) { return key.Version == version1; }));
    REQUIRE(std::any_of(installedVersions.begin(), installedVersions.end(), [&](const PackageVersionKey& key) { return key.Version == version2; }));
    REQUIRE(std::any_of(installedVersions.begin(), installedVersions.end(), [&](const PackageVersionKey& key) { return key.Version == version3; }));
    auto availablePackages = package->GetAvailable();
    REQUIRE(availablePackages.size() == 1);
    REQUIRE(availablePackages[0]->IsSame(availablePackage->Available[0].get()));
}

TEST_CASE("CompositeSource_SxS_TwoVersions_SameAvailable_Tracking", "[CompositeSource][SideBySide]")
{
    std::string version1 = "1.0";
    std::string version2 = "2.0";
    std::string productCode1 = "PC1";
    std::string productCode2 = "PC2";

    CompositeWithTrackingTestSetup setup;
    auto installedPackage1 = setup.MakeInstalled().WithVersion(version1).WithPC(productCode1);
    auto availablePackage = setup.MakeAvailable().ToPackage();

    setup.Installed->Everything.Matches.emplace_back(installedPackage1, Criteria());
    setup.Installed->Everything.Matches.emplace_back(setup.MakeInstalled().WithVersion(version2).WithPC(productCode2), Criteria());
    setup.Tracking->GetIndex().AddManifest(installedPackage1);

    setup.Available->SearchFunction = [&](const SearchRequest&)
        {
            SearchResult result;
            result.Matches.emplace_back(availablePackage, Criteria());
            return result;
        };

    SearchResult result = setup.Search();

    REQUIRE(result.Matches.size() == 1);
    auto package = result.Matches[0].Package;
    REQUIRE(package);
    auto installedPackage = package->GetInstalled();
    REQUIRE(installedPackage);
    auto installedVersions = installedPackage->GetVersionKeys();
    REQUIRE(installedVersions.size() == 2);
    REQUIRE(std::any_of(installedVersions.begin(), installedVersions.end(), [&](const PackageVersionKey& key) { return key.Version == version1; }));
    REQUIRE(std::any_of(installedVersions.begin(), installedVersions.end(), [&](const PackageVersionKey& key) { return key.Version == version2; }));
    auto availablePackages = package->GetAvailable();
    REQUIRE(availablePackages.size() == 1);
    REQUIRE(availablePackages[0]->IsSame(availablePackage->Available[0].get()));
}

TEST_CASE("CompositeSource_SxS_Available_TwoVersions_SameAvailable", "[CompositeSource][SideBySide]")
{
    std::string version1 = "1.0";
    std::string version2 = "2.0";
    std::string productCode1 = "PC1";
    std::string productCode2 = "PC2";

    CompositeTestSetup setup;
    auto availablePackage = setup.MakeAvailable().ToPackage();

    setup.Installed->SearchFunction = [&](const SearchRequest&)
        {
            SearchResult result;
            result.Matches.emplace_back(setup.MakeInstalled().WithVersion(version1).WithPC(productCode1), Criteria());
            result.Matches.emplace_back(setup.MakeInstalled().WithVersion(version2).WithPC(productCode2), Criteria());
            return result;
        };

    setup.Available->Everything.Matches.emplace_back(availablePackage, Criteria());

    SearchResult result = setup.Search();

    REQUIRE(result.Matches.size() == 1);
    auto package = result.Matches[0].Package;
    REQUIRE(package);
    auto installedPackage = package->GetInstalled();
    REQUIRE(installedPackage);
    auto installedVersions = installedPackage->GetVersionKeys();
    REQUIRE(installedVersions.size() == 2);
    REQUIRE(std::any_of(installedVersions.begin(), installedVersions.end(), [&](const PackageVersionKey& key) { return key.Version == version1; }));
    REQUIRE(std::any_of(installedVersions.begin(), installedVersions.end(), [&](const PackageVersionKey& key) { return key.Version == version2; }));
    auto availablePackages = package->GetAvailable();
    REQUIRE(availablePackages.size() == 1);
    REQUIRE(availablePackages[0]->IsSame(availablePackage->Available[0].get()));
}

TEST_CASE("CompositeSource_SxS_FoldedResultIsNonPrimaryCandidate", "[CompositeSource][SideBySide]")
{
    // Installed A is tracked to available P. Installed B correlates to P and Q, so it folds into A.
    // Installed C correlates only to Q, so B (now folded) and A (if moved into B's index) are candidates for C.
    std::string productCodeA = "pc1";
    std::string productCodeB = "pc2";
    std::string productCodeC = "pc3";

    CompositeWithTrackingTestSetup setup;
    std::shared_ptr<ComponentTestSource> secondAvailable = std::make_shared<ComponentTestSource>("AvailableTestSource2");
    setup.Composite.AddAvailableSource(Source{ secondAvailable });

    auto installedA = setup.MakeInstalled().WithDefaultName("NameA").WithVersion("1.0").WithPC(productCodeA);
    auto installedB = setup.MakeInstalled().WithDefaultName("NameB").WithVersion("2.0").WithPC(productCodeB);
    auto installedC = setup.MakeInstalled().WithDefaultName("NameC").WithVersion("3.0").WithPC(productCodeC);
    setup.Tracking->GetIndex().AddManifest(installedA);

    auto availableP = setup.MakeAvailable().WithId("P").ToPackage();
    auto availableQ = setup.MakeAvailable(secondAvailable).WithId("Q").ToPackage();

    auto getProductCode = [](const SearchRequest& request) -> std::string
        {
            for (const auto& item : request.Inclusions)
            {
                if (item.Field == PackageMatchField::ProductCode)
                {
                    return item.Value;
                }
            }

            return std::string{};
        };

    setup.Available->SearchFunction = [&](const SearchRequest& request)
        {
            SearchResult result;
            std::string productCode = getProductCode(request);
            if (productCode == productCodeA || productCode == productCodeB)
            {
                result.Matches.emplace_back(availableP, Criteria());
            }
            return result;
        };

    secondAvailable->SearchFunction = [&](const SearchRequest& request)
        {
            SearchResult result;
            std::string productCode = getProductCode(request);
            if (productCode == productCodeB || productCode == productCodeC)
            {
                result.Matches.emplace_back(availableQ, Criteria());
            }
            return result;
        };

    SECTION("Tracked result first")
    {
        setup.Installed->Everything.Matches.emplace_back(installedA, Criteria());
        setup.Installed->Everything.Matches.emplace_back(installedB, Criteria());
        setup.Installed->Everything.Matches.emplace_back(installedC, Criteria());
    }
    SECTION("Tracked result moved forward")
    {
        setup.Installed->Everything.Matches.emplace_back(installedB, Criteria());
        setup.Installed->Everything.Matches.emplace_back(installedA, Criteria());
        setup.Installed->Everything.Matches.emplace_back(installedC, Criteria());
    }

    SearchResult result = setup.Search();

    REQUIRE(result.Matches.size() == 2);

    auto trackedPackage = result.Matches[0].Package;
    REQUIRE(trackedPackage);
    REQUIRE(trackedPackage->GetInstalled()->GetVersionKeys().size() == 2);
    auto trackedAvailable = trackedPackage->GetAvailable();
    REQUIRE(trackedAvailable.size() == 1);
    REQUIRE(trackedAvailable[0]->IsSame(availableP->Available[0].get()));

    auto otherPackage = result.Matches[1].Package;
    REQUIRE(otherPackage);
    auto otherInstalledVersions = otherPackage->GetInstalled()->GetVersionKeys();
    REQUIRE(otherInstalledVersions.size() == 1);
    REQUIRE(otherInstalledVersions[0].Version == "3.0");
    auto otherAvailable = otherPackage->GetAvailable();
    REQUIRE(otherAvailable.size() == 1);
    REQUIRE(otherAvailable[0]->IsSame(availableQ->Available[0].get()));
}

TEST_CASE("CompositeSource_MappedVersions_ProperSorting", "[CompositeSource]")
{
    std::string installedID = "Installed.Id";
    std::string availableID = "Available.Id";
    auto type = Manifest::InstallerTypeEnum::Exe;
    std::string pfn = "MY_PFN";
    std::string version1 = "1000.0";
    std::string version2 = "2000.0";
    std::string versionMapped1 = "1.0";
    std::string versionMapped2 = "2.0";

    CompositeTestSetup setup;

    setup.Installed->Everything.Matches.emplace_back(setup.MakeInstalled().WithId(installedID).WithPFN(pfn).WithVersion(version1).WithMetadata(PackageVersionMetadata::InstalledType, "exe"), Criteria());
    setup.Installed->Everything.Matches.emplace_back(setup.MakeInstalled().WithId(installedID).WithPFN(pfn).WithVersion(version2).WithMetadata(PackageVersionMetadata::InstalledType, "exe"), Criteria());

    setup.Available->SearchFunction = [&](const SearchRequest&)
        {
            auto package = setup.MakeAvailable();
            package.WithId(availableID).WithType(type).WithPFN(pfn).WithVersion(versionMapped1).WithDisplayVersion(version1);
            package.MakeManifest().WithId(availableID).WithType(type).WithPFN(pfn).WithVersion(versionMapped2).WithDisplayVersion(version2);

            SearchResult result;
            result.Matches.emplace_back(package, Criteria());
            return result;
        };

    SearchResult result = setup.Search(true);

    REQUIRE(result.Matches.size() == 1);
    auto package = result.Matches[0].Package;
    REQUIRE(package);
    auto installedPackage = package->GetInstalled();
    REQUIRE(installedPackage);
    auto installedVersions = installedPackage->GetVersionKeys();
    REQUIRE(installedVersions.size() == 2);
    REQUIRE(installedVersions[0].Version == versionMapped2);
    REQUIRE(installedVersions[1].Version == versionMapped1);
}

struct RestCorrelationTestSetup : CompositeWithTrackingTestSetup
{
    web::json::value SearchResponse = web::json::value::parse(LR"({
        "Data": [{
            "PackageIdentifier": "Foo.Bar", "PackageName": "Legacy App", "Publisher": "Legacy Publisher",
            "Versions": [{ "PackageVersion": "Unknown" }]
        }]
    })");
    web::json::value ManifestResponse = web::json::value::parse(LR"({
        "Data": {
            "PackageIdentifier": "Foo.Bar",
            "Versions": [{
                "PackageVersion": "1.0.0",
                "DefaultLocale": {
                    "PackageLocale": "en-US", "PackageName": "New App", "Publisher": "New Publisher", "Moniker": "tool",
                    "License": "MIT", "ShortDescription": "Example application"
                },
                "Installers": [{
                    "Architecture": "x64", "InstallerType": "exe", "InstallerUrl": "https://example.com/installer.exe",
                    "InstallerSha256": "011048877dfaef109801b3f3ab2b60afc74f3fc4f7b3430e0c897f5da1df84b6"
                }]
            }]
        }
    })");
    size_t ManifestRequests = 0;

    RestCorrelationTestSetup(CompositeSearchBehavior behavior)
    {
        namespace RepositoryRest = AppInstaller::Repository::Rest;
        auto handler = std::make_shared<TestRestRequestHandler>(
            [this](web::http::http_request request) -> pplx::task<web::http::http_response>
            {
                web::http::http_response response{ web::http::status_codes::BadRequest };
                response.headers().set_content_type(web::http::details::mime_types::application_json);
                response.headers().set_cache_control(L"no-store");
                if (request.method() == web::http::methods::POST)
                {
                    response.set_status_code(web::http::status_codes::OK);
                    response.set_body(SearchResponse);
                }
                else if (request.method() == web::http::methods::GET)
                {
                    ++ManifestRequests;
                    response.set_status_code(web::http::status_codes::OK);
                    response.set_body(ManifestResponse);
                }
                return pplx::task_from_result(response);
            });
        Http::HttpClientHelper helper{ handler };
        SourceDetails details;
        details.Identifier = "RestCorrelationTestSource";
        auto source = std::make_shared<RepositoryRest::RestSource>(details, SourceInformation{},
            RepositoryRest::RestClient::Create("https://restsource.com/api", {}, {}, helper,
                RepositoryRest::Schema::IRestClient::Information{ details.Identifier, { "1.4.0" } }));
        Composite = CompositeSource{ "*RestTests" };
        Composite.SetInstalledSource(Source{ Installed }, behavior);
        Composite.AddAvailableSource(Source{ source });
    }
};

TEST_CASE("CompositeSource_RestRetrieval_InstalledVersion", "[RestSource][CompositeSource][RestRetrievalRegression]")
{
    auto [manifestHasArpRanges, onlyLatestVersion] = GENERATE(
        std::make_pair(false, false), std::make_pair(false, true), std::make_pair(true, false));
    bool retrieveBeforeCorrelation = GENERATE(false, true);
    CAPTURE(manifestHasArpRanges, onlyLatestVersion, retrieveBeforeCorrelation);
    RestCorrelationTestSetup setup{ CompositeSearchBehavior::AvailablePackages };
    auto& searchVersion = setup.SearchResponse[L"Data"][0][L"Versions"][0];
    searchVersion[L"ProductCodes"][0] = web::json::value::string(L"search.code");
    searchVersion[L"AppsAndFeaturesEntryVersions"] = web::json::value::array(
        { web::json::value::string(L"1.0.0"), web::json::value::string(L"2.0.0") });
    auto first = setup.ManifestResponse[L"Data"][L"Versions"][0];
    auto second = first;
    first[L"PackageVersion"] = web::json::value::string(manifestHasArpRanges ? L"10.0.0" : L"1.0.0");
    second[L"PackageVersion"] = web::json::value::string(manifestHasArpRanges ? L"20.0.0" : L"2.0.0");
    if (manifestHasArpRanges)
    {
        first[L"Installers"][0][L"AppsAndFeaturesEntries"][0][L"DisplayVersion"] = web::json::value::string(L"1.0.0");
        second[L"Installers"][0][L"AppsAndFeaturesEntries"][0][L"DisplayVersion"] = web::json::value::string(L"2.0.0");
    }
    setup.ManifestResponse[L"Data"][L"Versions"] = onlyLatestVersion ?
        web::json::value::array({ second }) : web::json::value::array({ first, second });
    auto installed = setup.MakeInstalled().WithVersion("1.0.0").WithPC("search.code")
        .WithMetadata(PackageVersionMetadata::InstalledType, "exe").ToPackage();
    setup.Installed->SearchFunction = [&](const SearchRequest& request)
    {
        SearchResult result;
        if (request.Purpose == SearchPurpose::CorrelationToInstalled &&
            SearchRequestIncludes(request.Inclusions, PackageMatchField::ProductCode, MatchType::Exact, "search.code"))
        {
            result.Matches.emplace_back(installed, PackageMatchFilter{ PackageMatchField::ProductCode, MatchType::Exact, "search.code" });
        }
        return result;
    };
    SearchRequest request;
    request.Filters.emplace_back(retrieveBeforeCorrelation ? PackageMatchField::Moniker : PackageMatchField::Name,
        MatchType::Exact, retrieveBeforeCorrelation ? "tool"sv : "Legacy App"sv);
    auto result = setup.Composite.Search(request);
    REQUIRE(result.Failures.empty());
    REQUIRE(result.Matches.size() == 1);
    auto installedVersion = GetInstalledVersion(result.Matches[0].Package);
    REQUIRE(installedVersion);
    CHECK(installedVersion->GetProperty(PackageVersionProperty::Version).get() == (manifestHasArpRanges ? "10.0.0" : "1.0.0"));
    auto latestAvailable = GetAvailableVersionsForInstalledVersion(result.Matches[0].Package)->GetLatestVersion();
    REQUIRE(latestAvailable);
    REQUIRE(latestAvailable->GetProperty(PackageVersionProperty::Version).get() == (manifestHasArpRanges ? "20.0.0" : "2.0.0"));
    PinningData::PinStateEvaluator evaluator{ PinBehavior::IgnorePins, {}, installedVersion };
    CHECK(evaluator.IsUpdate(latestAvailable));
    REQUIRE(setup.ManifestRequests == 1);
}

TEST_CASE("CompositeSource_RestRetrieval_NamePublisher", "[RestSource][CompositeSource][RestRetrievalRegression]")
{
    auto behavior = GENERATE(CompositeSearchBehavior::Installed, CompositeSearchBehavior::AvailablePackages);
    auto versionState = GENERATE("Known"sv, "Unknown"sv, "PartiallyCached"sv);
    bool legacyName = GENERATE(false, true);
    bool legacyPublisher = GENERATE(false, true);
    CAPTURE(behavior, versionState, legacyName, legacyPublisher);
    RestCorrelationTestSetup setup{ behavior };
    if (versionState != "Unknown")
    {
        setup.SearchResponse[L"Data"][0][L"Versions"][0][L"PackageVersion"] = web::json::value::string(L"1.0.0");
    }
    if (versionState == "PartiallyCached")
    {
        setup.SearchResponse[L"Data"][0][L"Versions"][1][L"PackageVersion"] = web::json::value::string(L"2.0.0");
    }
    const std::string name = legacyName ? "Legacy App" : "New App";
    const std::string publisher = legacyPublisher ? "Legacy Publisher" : "New Publisher";
    auto installedManifest = MakeDefaultManifest("1.0.0");
    installedManifest.DefaultLocalization.Add<Manifest::Localization::PackageName>(name);
    installedManifest.DefaultLocalization.Add<Manifest::Localization::Publisher>(publisher);
    auto installed = TestCompositePackage::Make(installedManifest, TestCompositePackage::MetadataMap{},
        std::vector<Manifest::Manifest>{}, setup.Installed);
    setup.Installed->SearchFunction = [&](const SearchRequest& request)
    {
        SearchResult result;
        if (request.Purpose == SearchPurpose::CorrelationToInstalled)
        {
            for (const auto& inclusion : request.Inclusions)
            {
                if (inclusion.Field == PackageMatchField::NormalizedNameAndPublisher && inclusion.Additional &&
                    ICUCaseInsensitiveEquals(inclusion.Value, name) &&
                    ICUCaseInsensitiveEquals(inclusion.Additional.value(), publisher))
                {
                    result.Matches.emplace_back(installed, inclusion);
                    break;
                }
            }
        }
        return result;
    };
    SearchRequest request;
    request.Filters.emplace_back(PackageMatchField::Moniker, MatchType::Exact, "tool");
    auto result = setup.Composite.Search(request);
    REQUIRE(result.Failures.empty());
    bool shouldCorrelate = legacyName == legacyPublisher;
    size_t expectedCount = behavior == CompositeSearchBehavior::Installed && !shouldCorrelate ? 0 : 1;
    REQUIRE(result.Matches.size() == expectedCount);
    if (expectedCount)
    {
        REQUIRE(static_cast<bool>(GetInstalledVersion(result.Matches[0].Package)) == shouldCorrelate);
        REQUIRE(result.Matches[0].Package->GetAvailable().size() == 1);
    }
    REQUIRE(setup.ManifestRequests == (versionState == "PartiallyCached" ? size_t{ 2 } : size_t{ 1 }));
}

TEST_CASE("CompositeSource_RestRetrieval_ManifestNamePublisherPairs", "[RestSource][CompositeSource][RestRetrievalRegression]")
{
    auto behavior = GENERATE(CompositeSearchBehavior::Installed, CompositeSearchBehavior::AvailablePackages);
    bool cacheManifest = GENERATE(false, true);
    size_t nameIndex = GENERATE(0, 1, 2);
    size_t publisherIndex = GENERATE(0, 1, 2);
    const std::vector<std::string> names{ "New App", "Localized App", "Installed App" };
    const std::vector<std::string> publishers{ "New Publisher", "Localized Publisher", "Installed Publisher" };
    const auto& name = names[nameIndex];
    const auto& publisher = publishers[publisherIndex];
    CAPTURE(behavior, cacheManifest, name, publisher);
    RestCorrelationTestSetup setup{ behavior };
    setup.SearchResponse[L"Data"][0][L"Versions"][0][L"PackageVersion"] = web::json::value::string(L"1.0.0");
    auto& manifestVersion = setup.ManifestResponse[L"Data"][L"Versions"][0];
    manifestVersion[L"Locales"] = web::json::value::parse(LR"([
        { "PackageLocale": "fr-FR", "PackageName": "Localized App", "Publisher": "Localized Publisher" }
    ])");
    manifestVersion[L"Installers"][0][L"AppsAndFeaturesEntries"] = web::json::value::parse(LR"([
        { "DisplayName": "Installed App", "Publisher": "Installed Publisher" }
    ])");
    auto installedManifest = MakeDefaultManifest("1.0.0");
    installedManifest.DefaultLocalization.Add<Manifest::Localization::PackageName>(name);
    installedManifest.DefaultLocalization.Add<Manifest::Localization::Publisher>(publisher);
    auto installed = TestCompositePackage::Make(installedManifest, TestCompositePackage::MetadataMap{},
        std::vector<Manifest::Manifest>{}, setup.Installed);
    setup.Installed->SearchFunction = [&](const SearchRequest& request)
    {
        SearchResult result;
        if (request.Purpose == SearchPurpose::CorrelationToInstalled)
        {
            for (const auto& inclusion : request.Inclusions)
            {
                if (inclusion.Field == PackageMatchField::NormalizedNameAndPublisher && inclusion.Additional &&
                    ICUCaseInsensitiveEquals(inclusion.Value, name) &&
                    ICUCaseInsensitiveEquals(inclusion.Additional.value(), publisher))
                {
                    result.Matches.emplace_back(installed, inclusion);
                    break;
                }
            }
        }
        return result;
    };
    SearchRequest request;
    request.Filters.emplace_back(cacheManifest ? PackageMatchField::Moniker : PackageMatchField::Name,
        MatchType::Exact, cacheManifest ? "tool"sv : "Legacy App"sv);
    auto result = setup.Composite.Search(request);
    REQUIRE(result.Failures.empty());
    bool shouldCorrelate = nameIndex == publisherIndex;
    size_t expectedCount = behavior == CompositeSearchBehavior::Installed && !shouldCorrelate ? 0 : 1;
    REQUIRE(result.Matches.size() == expectedCount);
    if (expectedCount)
    {
        REQUIRE(static_cast<bool>(GetInstalledVersion(result.Matches[0].Package)) == shouldCorrelate);
        REQUIRE(result.Matches[0].Package->GetAvailable().size() == 1);
    }
    REQUIRE(setup.ManifestRequests == 1);
}
