// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
#include "pch.h"
#include "WorkflowBase.h"
#include "ExecutionContext.h"
#include "PackageTableSortHelper.h"
#include "PromptFlow.h"
#include "ShowFlow.h"
#include "Sixel.h"
#include "TableOutput.h"
#include "JsonOutput.h"
#include <json/json.h>
#include <map>
#include <winget/UserSettings.h>
#include <winget/ManifestComparator.h>
#include <winget/FileCache.h>
#include <winget/ExperimentalFeature.h>
#include <winget/Hash.h>
#include <winget/ManifestYamlParser.h>
#include <winget/Pin.h>
#include <winget/PinningData.h>
#include <winget/Runtime.h>
#include <winget/PackageVersionSelection.h>
#include <winget/IconExtraction.h>

EXTERN_C IMAGE_DOS_HEADER __ImageBase;

using namespace std::string_literals;
using namespace AppInstaller::Utility::literals;
using namespace AppInstaller::Pinning;
using namespace AppInstaller::Repository;
using namespace AppInstaller::Settings;
using namespace winrt::Windows::Foundation;

namespace AppInstaller::CLI::Workflow
{
    namespace
    {
        std::string GetMatchCriteriaDescriptor(const ResultMatch& match)
        {
            if (match.MatchCriteria.Field != PackageMatchField::Id && match.MatchCriteria.Field != PackageMatchField::Name &&
                match.MatchCriteria.Field != PackageMatchField::NormalizedName)
            {
                std::string result{ ToString(match.MatchCriteria.Field) };
                result += ": ";
                result += match.MatchCriteria.Value;
                return result;
            }
            else
            {
                return {};
            }
        }

        struct PackageMatchTable
        {
            Execution::TableOutputBase Table;
            std::vector<size_t> MatchIndices;
        };

        PackageMatchTable GetMultiplePackageFoundResultTable(Execution::Context& context, bool showSource)
        {
            const auto& matches = context.Get<Execution::Data::SearchResult>().Matches;
            const SortParameters params(context);
            const SortField mask = ComputeSortFieldMask(params.Fields);
            std::vector<Resource::LocString> header{ Resource::String::SearchName, Resource::String::SearchId };
            if (showSource)
            {
                header.emplace_back(Resource::String::SearchSource);
            }
            PackageMatchTable result{ Execution::TableOutputBase{ context.Reporter, std::move(header) }, {} };
            std::vector<std::vector<std::string>> lines;
            std::vector<SortablePackageEntry> entries;
            lines.reserve(matches.size());
            entries.reserve(matches.size());

            for (size_t i = 0; i < matches.size(); ++i)
            {
                const auto& match = matches[i];
                auto name = match.Package->GetProperty(PackageProperty::Name);
                auto id = match.Package->GetProperty(PackageProperty::Id);
                std::string sourceName;
                if (showSource)
                {
                    auto available = match.Package->GetAvailable();
                    if (!available.empty())
                    {
                        auto source = available[0]->GetSource();
                        if (source)
                        {
                            sourceName = source.GetDetails().Name;
                        }
                    }
                }

                entries.emplace_back(i, name.get(), id.get(), "", "", sourceName, mask, GetMatchCriteriaSortKey(match.MatchCriteria));
                std::vector<std::string> line{ std::move(name).get(), std::move(id).get() };
                if (showSource)
                {
                    line.emplace_back(std::move(sourceName));
                }
                lines.emplace_back(std::move(line));
            }

            SortEntries(entries, params);
            result.MatchIndices.reserve(entries.size());
            for (const auto& entry : entries)
            {
                result.Table.OutputLine(std::move(lines[entry.OriginalIndex]));
                result.MatchIndices.emplace_back(entry.OriginalIndex);
            }
            return result;
        }

        void ReportIdentity(
            Execution::Context& context,
            Utility::LocIndView prefix,
            std::optional<Resource::StringId> label,
            std::string_view name,
            std::string_view id,
            std::string_view version = {},
            Execution::Reporter::Level level = Execution::Reporter::Level::Info)
        {
            auto out = context.Reporter.GetOutputStream(level);
            out << prefix;
            if (label)
            {
                out << *label << ' ';
            }
            out << Execution::NameEmphasis << name << " ["_liv << Execution::IdEmphasis << id << ']';

            if (!version.empty())
            {
                out << ' ' << Resource::String::ShowVersion << ' ' << version;
            }

            out << std::endl;
        }

        bool IsSecondIconResolutionBetter(Manifest::IconResolutionEnum current, Manifest::IconResolutionEnum alternative)
        {
            static constexpr std::array<uint8_t, ToIntegral(Manifest::IconResolutionEnum::Square256) + 1> s_iconResolutionOrder
            {
                9, // Unknown
                8, // Custom
                15, // Square16
                14, // Square20
                13, // Square24
                12, // Square30
                11, // Square32
                10, // Square36
                6, // Square40
                5, // Square48
                4, // Square60
                3, // Square64
                2, // Square72
                0, // Square80
                1, // Square96
                7, // Square256
            };

            return s_iconResolutionOrder.at(ToIntegral(alternative)) < s_iconResolutionOrder.at(ToIntegral(current));
        }

        // Determines icon fit given two options.
        // Targets an 80x80 icon as the best resolution for this use case.
        // TODO: Consider theme based on current background color.
        bool IsSecondIconBetter(const Manifest::Icon& current, const Manifest::Icon& alternative)
        {
            return IsSecondIconResolutionBetter(current.Resolution, alternative.Resolution);
        }

        bool IsSecondIconBetter(const ExtractedIconInfo& current, const ExtractedIconInfo& alternative)
        {
            return IsSecondIconResolutionBetter(current.IconResolution, alternative.IconResolution);
        }

        void ShowIcon(Execution::OutputStream& outputStream, VirtualTerminal::Sixel::Image& icon)
        {
            // Using a height of 4 arbitrarily; allow width up to the entire console.
            UINT imageHeightCells = 4;
            UINT imageWidthCells = static_cast<UINT>(Execution::GetConsoleWidth().value_or(120));

            icon.RenderSizeInCells(imageWidthCells, imageHeightCells);
            icon.RenderTo(outputStream);

            // Force the final sixel line to not be overwritten
            outputStream << std::endl;
        }

        void ShowManifestIcon(Execution::Context& context, const Manifest::Manifest& manifest) try
        {
            if (!context.Reporter.SixelsEnabled())
            {
                return;
            }

            auto icons = manifest.CurrentLocalization.Get<Manifest::Localization::Icons>();
            const Manifest::Icon* bestFitIcon = nullptr;

            for (const auto& icon : icons)
            {
                if (!bestFitIcon || IsSecondIconBetter(*bestFitIcon, icon))
                {
                    bestFitIcon = &icon;
                }
            }

            if (!bestFitIcon)
            {
                return;
            }

            // Use a cache to hold the icons
            auto splitUri = Utility::SplitFileNameFromURI(bestFitIcon->Url);
            Caching::FileCache fileCache{ Caching::FileCache::Type::Icon, Utility::SHA256::ConvertToString(bestFitIcon->Sha256), { splitUri.first } };
            auto iconStream = fileCache.GetFile(splitUri.second, bestFitIcon->Sha256);

            VirtualTerminal::Sixel::Image sixelIcon{ *iconStream, bestFitIcon->FileType };
            auto infoOut = context.Reporter.Info();

            ShowIcon(infoOut, sixelIcon);
        }
        CATCH_LOG();

        void ShowExtractedIcon(Execution::OutputStream& outputStream, const std::vector<ExtractedIconInfo>& icons) try
        {
            const ExtractedIconInfo* bestFitIcon = nullptr;

            for (const auto& icon : icons)
            {
                if (!bestFitIcon || IsSecondIconBetter(*bestFitIcon, icon))
                {
                    bestFitIcon = &icon;
                }
            }

            if (!bestFitIcon)
            {
                return;
            }

            VirtualTerminal::Sixel::Image sixelIcon{ bestFitIcon->IconContent, bestFitIcon->IconFileType };
            ShowIcon(outputStream, sixelIcon);
        }
        CATCH_LOG();

        Repository::Source OpenNamedSource(Execution::Context& context, Utility::LocIndView sourceName)
        {
            Repository::Source source;

            try
            {
                source = Source{ sourceName };

                if (!source)
                {
                    std::vector<SourceDetails> sources = Source::GetCurrentSources();

                    if (!sourceName.empty() && !sources.empty())
                    {
                        // A bad name was given, try to help.
                        context.Reporter.Error() << Resource::String::OpenSourceFailedNoMatch(sourceName) << std::endl;
                        context.Reporter.Info() << Resource::String::OpenSourceFailedNoMatchHelp << std::endl;
                        for (const auto& details : sources)
                        {
                            context.Reporter.Info() << "  "_liv << details.Name << std::endl;
                        }

                        AICLI_TERMINATE_CONTEXT_RETURN(APPINSTALLER_CLI_ERROR_SOURCE_NAME_DOES_NOT_EXIST, {});
                    }
                    else
                    {
                        // Even if a name was given, there are no sources
                        context.Reporter.Error() << Resource::String::OpenSourceFailedNoSourceDefined << std::endl;
                        AICLI_TERMINATE_CONTEXT_RETURN(APPINSTALLER_CLI_ERROR_NO_SOURCES_DEFINED, {});
                    }
                }

                if (context.Args.Contains(Execution::Args::Type::CustomHeader))
                {
                    std::string customHeader{ context.Args.GetArg(Execution::Args::Type::CustomHeader) };
                    if (!source.SetCustomHeader(customHeader))
                    {
                        context.Reporter.ReportWarning(Resource::String::HeaderArgumentNotApplicableForNonRestSourceWarning);
                    }
                }

                auto openFunction = [&](IProgressCallback& progress)->std::vector<Repository::SourceDetails>
                {
                    source.SetCaller("winget-cli");
                    source.SetAuthenticationArguments(GetAuthenticationArguments(context));
                    source.SetThreadGlobals(context.GetSharedThreadGlobals());
                    return source.Open(progress);
                };
                auto updateFailures = context.Reporter.ExecuteWithProgress(openFunction, true);

                // We'll only report the source update failure as warning and continue
                for (const auto& s : updateFailures)
                {
                    context.Reporter.ReportSourceWarning(Resource::String::SourceOpenWithFailedUpdate, s.Name);
                }

                // Report sources that may need authentication
                if (source.IsComposite())
                {
                    for (const auto& s : source.GetAvailableSources())
                    {
                        if (s.GetInformation().Authentication.Type != Authentication::AuthenticationType::None)
                        {
                            context.Reporter.Info() << Execution::AuthenticationEmphasis << Resource::String::SourceRequiresAuthentication(Utility::LocIndView{ s.GetDetails().Name }) << std::endl;
                        }
                    }
                }
                else if (source.GetInformation().Authentication.Type != Authentication::AuthenticationType::None)
                {
                    context.Reporter.Info() << Execution::AuthenticationEmphasis << Resource::String::SourceRequiresAuthentication(Utility::LocIndView{ source.GetDetails().Name }) << std::endl;
                }
            }
            catch (const wil::ResultException& re)
            {
                context.Reporter.Error() << Resource::String::SourceOpenFailedSuggestion << std::endl;
                if (re.GetErrorCode() == APPINSTALLER_CLI_ERROR_FAILED_TO_OPEN_ALL_SOURCES)
                {
                    // Since we know there must have been multiple errors here, just fail the context rather
                    // than trying to get one of the exceptions back out.
                    AICLI_TERMINATE_CONTEXT_RETURN(APPINSTALLER_CLI_ERROR_FAILED_TO_OPEN_ALL_SOURCES, {});
                }
                else
                {
                    throw;
                }
            }
            catch (...)
            {
                context.Reporter.Error() << Resource::String::SourceOpenFailedSuggestion << std::endl;
                throw;
            }

            return source;
        }

        void SearchSourceApplyFilters(Execution::Context& context, SearchRequest& searchRequest, MatchType matchType)
        {
            const auto& args = context.Args;

            if (args.Contains(Execution::Args::Type::Id))
            {
                searchRequest.Filters.emplace_back(PackageMatchFilter(PackageMatchField::Id, matchType, args.GetArg(Execution::Args::Type::Id)));
            }

            if (args.Contains(Execution::Args::Type::Name))
            {
                searchRequest.Filters.emplace_back(PackageMatchFilter(PackageMatchField::Name, matchType, args.GetArg(Execution::Args::Type::Name)));
            }

            if (args.Contains(Execution::Args::Type::Moniker))
            {
                searchRequest.Filters.emplace_back(PackageMatchFilter(PackageMatchField::Moniker, matchType, args.GetArg(Execution::Args::Type::Moniker)));
            }

            if (args.Contains(Execution::Args::Type::ProductCode))
            {
                searchRequest.Filters.emplace_back(PackageMatchFilter(PackageMatchField::ProductCode, matchType, args.GetArg(Execution::Args::Type::ProductCode)));
            }

            if (args.Contains(Execution::Args::Type::Tag))
            {
                searchRequest.Filters.emplace_back(PackageMatchFilter(PackageMatchField::Tag, matchType, args.GetArg(Execution::Args::Type::Tag)));
            }

            if (args.Contains(Execution::Args::Type::Command))
            {
                searchRequest.Filters.emplace_back(PackageMatchFilter(PackageMatchField::Command, matchType, args.GetArg(Execution::Args::Type::Command)));
            }

            if (args.Contains(Execution::Args::Type::Count))
            {
                searchRequest.MaximumResults = std::stoi(std::string(args.GetArg(Execution::Args::Type::Count)));
            }
        }

        // Data shown on a line of a table displaying installed packages
        struct InstalledPackagesTableLine
        {
            InstalledPackagesTableLine(
                std::shared_ptr<ICompositePackage> package,
                std::shared_ptr<IPackageVersion> installedVersion,
                const Utility::LocIndString& availableVersion,
                const Utility::LocIndString& source,
                const PackageMatchFilter& matchCriteria)
                : Package(std::move(package)), InstalledPackageVersion(std::move(installedVersion)), AvailableVersion(availableVersion), Source(source),
                RelevanceKey(GetMatchCriteriaSortKey(matchCriteria))
            {
                Name = InstalledPackageVersion->GetProperty(PackageVersionProperty::Name);
                Id = Package->GetProperty(PackageProperty::Id);
                InstalledVersion = InstalledPackageVersion->GetProperty(PackageVersionProperty::Version);
            }

            std::shared_ptr<ICompositePackage> Package;
            std::shared_ptr<IPackageVersion> InstalledPackageVersion;

            Utility::LocIndString Name;
            Utility::LocIndString Id;
            Utility::LocIndString InstalledVersion;
            std::string InstalledArchitecture;
            std::shared_ptr<IPackageVersion> Upgrade;
            bool RequiresExplicitUpgrade = false;
            Utility::LocIndString AvailableVersion;
            Utility::LocIndString Source;
            MatchCriteriaSortKey RelevanceKey;
        };

        void OutputInstalledPackagesTable(Execution::Context& context, std::vector<InstalledPackagesTableLine>& lines)
        {
            Execution::TableOutput<5> table(context.Reporter,
                {
                    Resource::String::SearchName,
                    Resource::String::SearchId,
                    Resource::String::SearchVersion,
                    Resource::String::AvailableHeader,
                    Resource::String::SearchSource
                });

            for (auto& line : lines)
            {
                table.OutputLine({
                    line.Name,
                    line.Id,
                    line.InstalledVersion,
                    line.AvailableVersion,
                    line.Source
                    });
            }

            table.Complete();
        }

        void ShowMetadataField(
            Execution::OutputStream& outputStream,
            StringResource::StringId label,
            const IPackageVersion::Metadata& metadata,
            PackageVersionMetadata field)
        {
            auto itr = metadata.find(field);
            if (itr != metadata.end())
            {
                ShowSingleLineField(outputStream, label, Utility::LocIndView{ itr->second });
            }
        }

        using VersionHistory = std::map<std::pair<std::string, std::string>, Json::Value>;

        Json::Value GetAvailablePackagesJson(Execution::Context& context, ICompositePackage& package, VersionHistory& history)
        {
            Json::Value packages{ Json::arrayValue };
            for (const auto& available : package.GetAvailable())
            {
                Json::Value item{ Json::objectValue };
                item["Id"] = available->GetProperty(PackageProperty::Id).get();
                AddOptionalJsonString(item, "Name", available->GetProperty(PackageProperty::Name).get());
                std::string sourceName;
                std::string identifier;
                if (auto source = available->GetSource())
                {
                    sourceName = source.GetDetails().Name;
                    identifier = source.GetDetails().Identifier;
                    AddOptionalJsonString(item, "Source", sourceName);
                    AddOptionalJsonString(item, "SourceIdentifier", identifier);
                }

                // Loading version keys can require a download. Share it across installations.
                auto [entry, inserted] = history.try_emplace(std::make_pair(identifier.empty() ? sourceName : identifier, item["Id"].asString()));
                if (inserted)
                {
                    try
                    {
                        auto keys = available->GetVersionKeys();
                        entry->second = Json::arrayValue;
                        for (const auto& key : keys)
                        {
                            Json::Value version{ Json::objectValue };
                            version["Version"] = key.Version;
                            AddOptionalJsonString(version, "Channel", key.Channel);
                            entry->second.append(std::move(version));
                        }
                    }
                    catch (...)
                    {
                        LOG_CAUGHT_EXCEPTION();
                        context.Reporter.ReportSourceWarning(Resource::String::JsonVersionHistoryUnavailable, sourceName);
                    }
                }
                item["Versions"] = entry->second;
                packages.append(std::move(item));
            }
            return packages;
        }

        void AddInstalledPackageDetails(Json::Value& package, const InstalledPackagesTableLine& line)
        {
            const auto& installed = *line.InstalledPackageVersion;
            AddOptionalJsonString(package, "Publisher", installed.GetProperty(PackageVersionProperty::Publisher).get());
            AddOptionalJsonString(package, "Channel", installed.GetProperty(PackageVersionProperty::Channel).get());
            const auto localId = installed.GetProperty(PackageVersionProperty::Id);
            if (localId != line.Id)
            {
                AddOptionalJsonString(package, "LocalId", localId.get());
            }

            auto addValues = [&](const char* name, PackageVersionMultiProperty property)
            {
                Json::Value values{ Json::arrayValue };
                for (const auto& value : installed.GetMultiProperty(property))
                {
                    values.append(value.get());
                }
                package[name] = std::move(values);
            };
            addValues("PackageFamilyNames", PackageVersionMultiProperty::PackageFamilyName);
            addValues("ProductCodes", PackageVersionMultiProperty::ProductCode);
            addValues("UpgradeCodes", PackageVersionMultiProperty::UpgradeCode);

            const auto metadata = installed.GetMetadata();
            auto addMetadata = [&](const char* name, PackageVersionMetadata key)
            {
                if (auto itr = metadata.find(key); itr != metadata.end())
                {
                    AddOptionalJsonString(package, name, itr->second);
                }
            };
            addMetadata("InstalledType", PackageVersionMetadata::InstalledType);
            addMetadata("InstalledScope", PackageVersionMetadata::InstalledScope);
            addMetadata("InstalledLocale", PackageVersionMetadata::InstalledLocale);
            addMetadata("InstalledLocation", PackageVersionMetadata::InstalledLocation);
        }

        // Outputs every package "line" with many details, with a format similar to the `show` command.
        void OutputInstalledPackagesDetails(Execution::Context& context, std::vector<InstalledPackagesTableLine>& lines)
        {
            auto info = context.Reporter.Info();
            size_t packageIndex = 0;
            size_t totalLines = lines.size();
            bool shouldGetIcon = context.Reporter.SixelsEnabled();
            for (const auto& line : lines)
            {
                // Identity header including package count indicator if multiple lines provided
                if (totalLines > 1)
                {
                    info << '(' << ++packageIndex << '/' << totalLines << ") "_liv;
                }

                ReportIdentity(context, {}, std::nullopt, line.Name, line.Id);

                auto metadata = line.InstalledPackageVersion->GetMetadata();
                auto productCodes = line.InstalledPackageVersion->GetMultiProperty(PackageVersionMultiProperty::ProductCode);

                if (shouldGetIcon && !productCodes.empty())
                {
                    Manifest::ScopeEnum scope = Manifest::ScopeEnum::Unknown;

                    auto itr = metadata.find(PackageVersionMetadata::InstalledScope);
                    if (itr != metadata.end())
                    {
                        scope = Manifest::ConvertToScopeEnum(itr->second);
                    }

                    auto icons = ExtractIconFromArpEntry(productCodes[0], scope);
                    ShowExtractedIcon(info, icons);
                }

                ShowSingleLineField(info, Resource::String::ShowLabelVersion, line.InstalledVersion);
                ShowSingleLineField(info, Resource::String::ShowLabelChannel, line.InstalledPackageVersion->GetProperty(PackageVersionProperty::Channel));
                ShowSingleLineField(info, Resource::String::ShowLabelPublisher, line.InstalledPackageVersion->GetProperty(PackageVersionProperty::Publisher));
                auto localIdentifier = line.InstalledPackageVersion->GetProperty(PackageVersionProperty::Id);
                if (line.Id != localIdentifier)
                {
                    ShowSingleLineField(info, Resource::String::ShowListLocalIdentifier, localIdentifier);
                }

                ShowMultiValueField(info, Resource::String::ShowListPackageFamilyName, line.InstalledPackageVersion->GetMultiProperty(PackageVersionMultiProperty::PackageFamilyName));
                ShowMultiValueField(info, Resource::String::ShowListProductCode, productCodes);
                ShowMultiValueField(info, Resource::String::ShowListUpgradeCode, line.InstalledPackageVersion->GetMultiProperty(PackageVersionMultiProperty::UpgradeCode));

                ShowMetadataField(info, Resource::String::ShowListInstallerCategory, metadata, PackageVersionMetadata::InstalledType);
                ShowMetadataField(info, Resource::String::ShowListInstalledScope, metadata, PackageVersionMetadata::InstalledScope);
                ShowMetadataField(info, Resource::String::ShowListInstalledArchitecture, metadata, PackageVersionMetadata::InstalledArchitecture);
                ShowMetadataField(info, Resource::String::ShowListInstalledLocale, metadata, PackageVersionMetadata::InstalledLocale);
                ShowMetadataField(info, Resource::String::ShowListInstalledLocation, metadata, PackageVersionMetadata::InstalledLocation);

                auto source = line.InstalledPackageVersion->GetSource();
                if (source.ContainsAvailablePackages())
                {
                    ShowSingleLineField(info, Resource::String::ShowListInstalledSource, Utility::LocIndView{ source.GetDetails().Name });
                }

                Utility::Version currentVersion{ line.InstalledVersion };
                bool hasUpgradeVersion = false;
                for (const auto& available : line.Package->GetAvailable())
                {
                    auto latestAvailable = available->GetLatestVersion();
                    auto availableVersion = latestAvailable->GetProperty(PackageVersionProperty::Version);
                    if (Utility::Version{ availableVersion } > currentVersion)
                    {
                        if (!hasUpgradeVersion)
                        {
                            hasUpgradeVersion = true;
                            info << details::GetIndentFor(0) << Execution::ManifestInfoEmphasis << Resource::String::ShowListAvailableUpgrades << '\n';
                        }

                        info << details::GetIndentFor(1) << Utility::LocIndView{ available->GetSource().GetDetails().Name } <<
                            " ["_liv << availableVersion << "]\n"_liv;
                    }
                }

                // FUTURE: We could also pull data from the tracking database to show some things that we store there specifically.
            }
        }

        void SortInstalledPackagesTableLines(Execution::Context& context, std::vector<InstalledPackagesTableLine>& lines)
        {
            if (lines.size() <= 1)
            {
                return;
            }

            const SortParameters params(context, SortParameters::DefaultOrder::NameWithoutQuery);
            const SortField mask = ComputeSortFieldMask(params.Fields);
            SortBy(lines,
                [mask](const InstalledPackagesTableLine& line, size_t index) {
                    return SortablePackageEntry(
                        index,
                        line.Name.get(),
                        line.Id.get(),
                        line.InstalledVersion.get(),
                        line.AvailableVersion.get(),
                        line.Source.get(),
                        mask,
                        line.RelevanceKey);
                },
                params);
        }

        void OutputInstalledPackages(Execution::Context& context, std::vector<InstalledPackagesTableLine>& lines)
        {
            SortInstalledPackagesTableLines(context, lines);

            if (context.Args.Contains(Execution::Args::Type::ListDetails))
            {
                OutputInstalledPackagesDetails(context, lines);
            }
            else
            {
                OutputInstalledPackagesTable(context, lines);
            }
        }
    }

    bool WorkflowTask::operator==(const WorkflowTask& other) const
    {
        if (m_isFunc && other.m_isFunc)
        {
            return m_func == other.m_func;
        }
        else if (!m_isFunc && !other.m_isFunc)
        {
            return m_name == other.m_name;
        }
        else
        {
            return false;
        }
    }

    void WorkflowTask::operator()(Execution::Context& context) const
    {
        THROW_HR_IF(HRESULT_FROM_WIN32(ERROR_INVALID_STATE), !m_isFunc);
        m_func(context);
    }

    void WorkflowTask::Log() const
    {
        if (m_isFunc)
        {
            // Using `00000001`80000000` as base address default when loading dll into windbg as dump file.
            AICLI_LOG(Workflow, Verbose, << "Running task: 0x" << m_func << " [ln 00000001`80000000+" << std::hex << (reinterpret_cast<char*>(m_func) - reinterpret_cast<char*>(&__ImageBase)) << "]");
        }
        else
        {
            AICLI_LOG(Workflow, Verbose, << "Running task: " << m_name);
        }
    }

    Repository::PredefinedSource DetermineInstalledSource(const Execution::Context& context)
    {
        Repository::PredefinedSource installedSource = Repository::PredefinedSource::Installed;
        Manifest::ScopeEnum scope = Manifest::ConvertToScopeEnum(context.Args.GetArg(Execution::Args::Type::InstallScope));
        if (scope == Manifest::ScopeEnum::Machine)
        {
            installedSource = Repository::PredefinedSource::InstalledMachine;
        }
        else if (scope == Manifest::ScopeEnum::User)
        {
            installedSource = Repository::PredefinedSource::InstalledUser;
        }

        return installedSource;
    }

    Authentication::AuthenticationArguments GetAuthenticationArguments(const Execution::Context& context)
    {
        AppInstaller::Authentication::AuthenticationArguments authArgs;

        if (WI_IsFlagSet(context.GetFlags(), Execution::ContextFlag::DisableInteractivity))
        {
            authArgs.Mode = Authentication::AuthenticationMode::Silent;
        }
        else if (context.Args.Contains(Execution::Args::Type::AuthenticationMode))
        {
            authArgs.Mode = Authentication::ConvertToAuthenticationMode(context.Args.GetArg(Execution::Args::Type::AuthenticationMode));
        }
        else
        {
            // If user did not specify authentication mode, determine based on if disable interactivity flag exists.
            authArgs.Mode = context.Args.Contains(Execution::Args::Type::DisableInteractivity) ? Authentication::AuthenticationMode::Silent : Authentication::AuthenticationMode::SilentPreferred;
        }

        if (context.Args.Contains(Execution::Args::Type::AuthenticationAccount))
        {
            authArgs.AuthenticationAccount = context.Args.GetArg(Execution::Args::Type::AuthenticationAccount);
        }

        AICLI_LOG(CLI, Info, << "Created authentication arguments. Mode: " << Authentication::AuthenticationModeToString(authArgs.Mode) << ", Account: " << authArgs.AuthenticationAccount);

        return authArgs;
    }

    HRESULT HandleException(Execution::Context* context, std::exception_ptr exception)
    {
        try
        {
            std::rethrow_exception(exception);
        }
        // Exceptions that may occur in the process of executing an arbitrary command
        catch (const wil::ResultException& re)
        {
            // Even though they are logged at their source, log again here for completeness.
            Logging::Telemetry().LogException(Logging::FailureTypeEnum::ResultException, re.what());
            if (context)
            {
                context->Reporter.Error() <<
                    Resource::String::UnexpectedErrorExecutingCommand << ' ' << std::endl <<
                    GetUserPresentableMessage(re) << std::endl;
            }
            return re.GetErrorCode();
        }
        catch (const winrt::hresult_error& hre)
        {
            std::string message = GetUserPresentableMessage(hre);
            Logging::Telemetry().LogException(Logging::FailureTypeEnum::WinrtHResultError, message);
            if (context)
            {
                context->Reporter.Error() <<
                    Resource::String::UnexpectedErrorExecutingCommand << ' ' << std::endl <<
                    message << std::endl;
            }
            return hre.code();
        }
        catch (const Settings::GroupPolicyException& e)
        {
            if (context)
            {
                auto policy = Settings::TogglePolicy::GetPolicy(e.Policy());
                auto policyNameId = policy.PolicyName();
                context->Reporter.Error() << Resource::String::DisabledByGroupPolicy(policyNameId) << std::endl;
            }
            return APPINSTALLER_CLI_ERROR_BLOCKED_BY_POLICY;
        }
        catch (const std::exception& e)
        {
            Logging::Telemetry().LogException(Logging::FailureTypeEnum::StdException, e.what());
            if (context)
            {
                context->Reporter.Error() <<
                    Resource::String::UnexpectedErrorExecutingCommand << ' ' << std::endl <<
                    GetUserPresentableMessage(e) << std::endl;
            }
            return APPINSTALLER_CLI_ERROR_COMMAND_FAILED;
        }
        catch (...)
        {
            LOG_CAUGHT_EXCEPTION();
            Logging::Telemetry().LogException(Logging::FailureTypeEnum::Unknown, {});
            if (context)
            {
                context->Reporter.Error() <<
                    Resource::String::UnexpectedErrorExecutingCommand << " ???"_liv << std::endl;
            }
            return APPINSTALLER_CLI_ERROR_COMMAND_FAILED;
        }

        return E_UNEXPECTED;
    }

    HRESULT HandleException(Execution::Context& context, std::exception_ptr exception)
    {
        return HandleException(&context, exception);
    }

    AppInstaller::Manifest::ManifestComparator::Options GetManifestComparatorOptions(const Execution::Context& context, const IPackageVersion::Metadata& metadata)
    {
        AppInstaller::Manifest::ManifestComparator::Options options;
        bool getAllowedArchitecturesFromMetadata = false;

        if (context.Contains(Execution::Data::AllowedArchitectures))
        {
            // Com caller can directly set allowed architectures
            options.AllowedArchitectures = context.Get<Execution::Data::AllowedArchitectures>();
        }
        else if (context.Args.Contains(Execution::Args::Type::InstallArchitecture))
        {
            // Arguments provided in command line
            options.AllowedArchitectures.emplace_back(Utility::ConvertToArchitectureEnum(context.Args.GetArg(Execution::Args::Type::InstallArchitecture)));
        }
        else if (context.Args.Contains(Execution::Args::Type::InstallerArchitecture))
        {
            // Arguments provided in command line. Also skips applicability check.
            options.AllowedArchitectures.emplace_back(Utility::ConvertToArchitectureEnum(context.Args.GetArg(Execution::Args::Type::InstallerArchitecture)));
            options.SkipApplicabilityCheck = true;
        }
        else
        {
            getAllowedArchitecturesFromMetadata = true;
        }

        if (context.Args.Contains(Execution::Args::Type::InstallerType))
        {
            options.RequestedInstallerType = Manifest::ConvertToInstallerTypeEnum(std::string(context.Args.GetArg(Execution::Args::Type::InstallerType)));
        }

        if (context.Args.Contains(Execution::Args::Type::InstallScope))
        {
            options.RequestedInstallerScope = Manifest::ConvertToScopeEnum(context.Args.GetArg(Execution::Args::Type::InstallScope));
        }

        if (context.Contains(Execution::Data::AllowUnknownScope))
        {
            options.AllowUnknownScope = context.Get<Execution::Data::AllowUnknownScope>();
        }

        if (context.Args.Contains(Execution::Args::Type::Locale))
        {
            options.RequestedInstallerLocale = context.Args.GetArg(Execution::Args::Type::Locale);
        }

        Repository::GetManifestComparatorOptionsFromMetadata(options, metadata, getAllowedArchitecturesFromMetadata);

        return options;
    }

    void OpenSource::operator()(Execution::Context& context) const
    {
        std::string_view sourceName;
        if (m_forDependencies)
        {
            if (context.Args.Contains(Execution::Args::Type::DependencySource))
            {
                sourceName = context.Args.GetArg(Execution::Args::Type::DependencySource);
            }
        }
        else
        {
            if (context.Args.Contains(Execution::Args::Type::Source))
            {
                sourceName = context.Args.GetArg(Execution::Args::Type::Source);
            }
        }

        auto source = OpenNamedSource(context, Utility::LocIndView{ sourceName });
        if (context.IsTerminated())
        {
            return;
        }

        context << HandleSourceAgreements(source);
        if (context.IsTerminated())
        {
            return;
        }

        if (m_forDependencies)
        {
            context.Add<Execution::Data::DependencySource>(std::move(source));
        }
        else
        {
            context.Add<Execution::Data::Source>(std::move(source));
        }
    }

    void OpenNamedSourceForSources::operator()(Execution::Context& context) const
    {
        auto source = OpenNamedSource(context, m_sourceName);
        if (context.IsTerminated())
        {
            return;
        }

        context << HandleSourceAgreements(source);
        if (context.IsTerminated())
        {
            return;
        }

        if (!context.Contains(Execution::Data::Sources))
        {
            context.Add<Execution::Data::Sources>({ std::move(source) });
        }
        else
        {
            context.Get<Execution::Data::Sources>().emplace_back(std::move(source));
        }
    }

    void OpenPredefinedSource::operator()(Execution::Context& context) const
    {
        Repository::Source source;
        try
        {
            source = Source{ m_predefinedSource };

            // A well known predefined source should return a value.
            THROW_HR_IF(E_UNEXPECTED, !source);

            auto openFunction = [&](IProgressCallback& progress)->std::vector<Repository::SourceDetails>
            {
                return source.Open(progress);
            };
            context.Reporter.ExecuteWithProgress(openFunction, true);
        }
        catch (...)
        {
            context.Reporter.Error() << Resource::String::SourceOpenPredefinedFailedSuggestion << std::endl;
            throw;
        }

        if (m_forDependencies)
        {
            context.Add<Execution::Data::DependencySource>(std::move(source));
        }
        else 
        {
            context.Add<Execution::Data::Source>(std::move(source));
        }
    }

    void OpenCompositeSource::operator()(Execution::Context& context) const
    {
        // Get the already open source for use as the available.
        Repository::Source availableSource;
        if (m_forDependencies)
        {
            availableSource = context.Get<Execution::Data::DependencySource>();
        }
        else
        {
            availableSource = context.Get<Execution::Data::Source>();
        }

        // Open the predefined source.
        context << OpenPredefinedSource(m_predefinedSource, m_forDependencies);

        // Create the composite source from the two.
        Repository::Source source;
        if (m_forDependencies)
        {
            source = context.Get<Execution::Data::DependencySource>();
        }
        else
        {
            source = context.Get<Execution::Data::Source>();
        }

        Repository::Source compositeSource{ source, availableSource, m_searchBehavior };

        // Overwrite the source with the composite.
        if (m_forDependencies)
        {
            context.Add<Execution::Data::DependencySource>(std::move(compositeSource));
        }
        else
        {
            context.Add<Execution::Data::Source>(std::move(compositeSource));
        }
    }

    void SearchSourceForMany(Execution::Context& context)
    {
        const auto& args = context.Args;

        MatchType matchType = MatchType::Substring;
        if (args.Contains(Execution::Args::Type::Exact))
        {
            matchType = MatchType::Exact;
        }

        SearchRequest searchRequest;

        if (args.Contains(Execution::Args::Type::Query))
        {
            searchRequest.Query.emplace(RequestMatch(matchType, args.GetArg(Execution::Args::Type::Query)));
        }

        SearchSourceApplyFilters(context, searchRequest, matchType);

        Logging::Telemetry().LogSearchRequest(
            "many",
            args.GetArg(Execution::Args::Type::Query),
            args.GetArg(Execution::Args::Type::Id),
            args.GetArg(Execution::Args::Type::Name),
            args.GetArg(Execution::Args::Type::Moniker),
            args.GetArg(Execution::Args::Type::Tag),
            args.GetArg(Execution::Args::Type::Command),
            searchRequest.MaximumResults,
            searchRequest.ToString());

        context.Add<Execution::Data::SearchResult>(context.Get<Execution::Data::Source>().Search(searchRequest));
    }

    void GetSearchRequestForSingle(Execution::Context& context)
    {
        const auto& args = context.Args;

        MatchType matchType = MatchType::CaseInsensitive;
        if (args.Contains(Execution::Args::Type::Exact))
        {
            matchType = MatchType::Exact;
        }

        SearchRequest searchRequest;
        // Note: MultiQuery when we need search for single is handled with one sub-context per query.
        if (args.Contains(Execution::Args::Type::Query))
        {
            std::string_view query = args.GetArg(Execution::Args::Type::Query);

            // Package family names use folded exact matching in the local index. Product codes
            // must be case-insensitive for REST sources, which may preserve manifest casing.
            searchRequest.Inclusions.emplace_back(PackageMatchFilter(PackageMatchField::PackageFamilyName, MatchType::Exact, query));
            searchRequest.Inclusions.emplace_back(PackageMatchFilter(PackageMatchField::ProductCode, MatchType::CaseInsensitive, query));
            searchRequest.Inclusions.emplace_back(PackageMatchFilter(PackageMatchField::Id, matchType, query));
            searchRequest.Inclusions.emplace_back(PackageMatchFilter(PackageMatchField::Name, matchType, query));
            searchRequest.Inclusions.emplace_back(PackageMatchFilter(PackageMatchField::Moniker, matchType, query));
        }

        SearchSourceApplyFilters(context, searchRequest, matchType);

        context.Add<Execution::Data::SearchRequest>(std::move(searchRequest));
    }

    void SearchSourceForSingle(Execution::Context& context)
    {
        const auto& args = context.Args;
        context << GetSearchRequestForSingle;
        if (!context.IsTerminated())
        {
            const auto& searchRequest = context.Get<Execution::Data::SearchRequest>();

            Logging::Telemetry().LogSearchRequest(
                "single",
                args.GetArg(Execution::Args::Type::Query),
                args.GetArg(Execution::Args::Type::Id),
                args.GetArg(Execution::Args::Type::Name),
                args.GetArg(Execution::Args::Type::Moniker),
                args.GetArg(Execution::Args::Type::Tag),
                args.GetArg(Execution::Args::Type::Command),
                searchRequest.MaximumResults,
                searchRequest.ToString());

            context.Add<Execution::Data::SearchResult>(context.Get<Execution::Data::Source>().Search(searchRequest));
        }
    }

    void SearchSourceForManyCompletion(Execution::Context& context)
    {
        MatchType matchType = MatchType::StartsWith;

        SearchRequest searchRequest;
        std::string_view query = context.Get<Execution::Data::CompletionData>().Word();
        searchRequest.Query.emplace(RequestMatch(matchType, query));

        SearchSourceApplyFilters(context, searchRequest, matchType);

        context.Add<Execution::Data::SearchResult>(context.Get<Execution::Data::Source>().Search(searchRequest));
    }

    void SearchSourceForSingleCompletion(Execution::Context& context)
    {
        MatchType matchType = MatchType::StartsWith;

        SearchRequest searchRequest;
        std::string_view query = context.Get<Execution::Data::CompletionData>().Word();
        searchRequest.Inclusions.emplace_back(PackageMatchFilter(PackageMatchField::Id, matchType, query));
        searchRequest.Inclusions.emplace_back(PackageMatchFilter(PackageMatchField::Name, matchType, query));
        searchRequest.Inclusions.emplace_back(PackageMatchFilter(PackageMatchField::Moniker, matchType, query));

        SearchSourceApplyFilters(context, searchRequest, matchType);

        context.Add<Execution::Data::SearchResult>(context.Get<Execution::Data::Source>().Search(searchRequest));
    }

    void SearchSourceForCompletionField::operator()(Execution::Context& context) const
    {
        const std::string& word = context.Get<Execution::Data::CompletionData>().Word();

        SearchRequest searchRequest;
        searchRequest.Inclusions.emplace_back(PackageMatchFilter(m_field, MatchType::StartsWith, word));

        // If filters are provided, be generous with the search no matter the intended result.
        SearchSourceApplyFilters(context, searchRequest, MatchType::Substring);

        context.Add<Execution::Data::SearchResult>(context.Get<Execution::Data::Source>().Search(searchRequest));
    }

    void ReportSearchResult(Execution::Context& context)
    {
        auto& searchResult = context.Get<Execution::Data::SearchResult>();

        struct SearchResultLine
        {
            const ResultMatch* Match;
            std::shared_ptr<IPackageVersion> Version;
        };
        std::vector<SearchResultLine> lines;
        lines.reserve(searchResult.Matches.size());
        for (const auto& match : searchResult.Matches)
        {
            lines.push_back({ &match, GetAllAvailableVersions(match.Package)->GetLatestVersion() });
        }

        bool sourceIsComposite = context.Get<Execution::Data::Source>().IsComposite();
        const SortParameters params(context);
        const SortField mask = ComputeSortFieldMask(params.Fields);
        SortBy(lines,
            [mask, sourceIsComposite](const SearchResultLine& line, size_t index)
            {
                return SortablePackageEntry(index,
                    line.Version->GetProperty(PackageVersionProperty::Name).get(),
                    line.Version->GetProperty(PackageVersionProperty::Id).get(),
                    line.Version->GetProperty(PackageVersionProperty::Version).get(),
                    "", sourceIsComposite ? line.Version->GetProperty(PackageVersionProperty::SourceName).get() : "",
                    mask, GetMatchCriteriaSortKey(line.Match->MatchCriteria));
            }, params);

        if (context.Args.Contains(Execution::Args::Type::JsonOutput))
        {
            Json::Value result{ Json::arrayValue };
            for (const auto& line : lines)
            {
                Json::Value package{ Json::objectValue };
                package["Id"] = line.Version->GetProperty(PackageVersionProperty::Id).get();
                package["Name"] = line.Version->GetProperty(PackageVersionProperty::Name).get();
                package["Version"] = line.Version->GetProperty(PackageVersionProperty::Version).get();
                AddOptionalJsonString(package, "Source", line.Version->GetProperty(PackageVersionProperty::SourceName).get());
                const auto& match = line.Match->MatchCriteria;
                if (!match.Value.empty())
                {
                    package["MatchField"] = std::string{ ToString(match.Field) };
                    package["MatchValue"] = match.Value;
                }
                result.append(std::move(package));
            }
            context.Reporter.SetJsonResult("packages", std::move(result));
            return;
        }

        Execution::TableOutput<5> table(context.Reporter,
            {
                Resource::String::SearchName,
                Resource::String::SearchId,
                Resource::String::SearchVersion,
                Resource::String::SearchMatch,
                Resource::String::SearchSource
            });

        for (const auto& line : lines)
        {
            table.OutputLine({
                line.Version->GetProperty(PackageVersionProperty::Name),
                line.Version->GetProperty(PackageVersionProperty::Id),
                line.Version->GetProperty(PackageVersionProperty::Version),
                GetMatchCriteriaDescriptor(*line.Match),
                sourceIsComposite ? static_cast<std::string>(line.Version->GetProperty(PackageVersionProperty::SourceName)) : ""s
                });
        }

        table.Complete();

        if (searchResult.Truncated)
        {
            context.Reporter.Info() << '<' << Resource::String::SearchTruncated << '>' << std::endl;
        }
    }

    void HandleSearchResultFailures(Execution::Context& context)
    {
        const auto& searchResult = context.Get<Execution::Data::SearchResult>();

        if (searchResult.Truncated && context.Args.Contains(Execution::Args::Type::JsonOutput))
        {
            context.Reporter.ReportSearchTruncation();
        }

        if (!searchResult.Failures.empty())
        {
            if (WI_IsFlagSet(context.GetFlags(), Execution::ContextFlag::TreatSourceFailuresAsWarning))
            {
                for (const auto& failure : searchResult.Failures)
                {
                    context.Reporter.ReportSourceWarning(Resource::String::SearchFailureWarning, failure.SourceName);
                }
            }
            else
            {
                HRESULT overallHR = S_OK;
                auto error = context.Reporter.Error();
                for (const auto& failure : searchResult.Failures)
                {
                    error << Resource::String::SearchFailureError(Utility::LocIndView{ failure.SourceName }) << std::endl;
                    HRESULT failureHR = HandleException(context, failure.Exception);

                    // Just take first failure for now
                    if (overallHR == S_OK)
                    {
                        overallHR = failureHR;
                    }
                }

                if (WI_IsFlagSet(context.GetFlags(), Execution::ContextFlag::ShowSearchResultsOnPartialFailure))
                {
                    if (searchResult.Matches.empty())
                    {
                        context.Reporter.Info() << std::endl << Resource::String::SearchFailureErrorNoMatches << std::endl;
                    }
                    else
                    {
                        context.Reporter.Info() << std::endl << Resource::String::SearchFailureErrorListMatches << std::endl;
                        auto candidates = GetMultiplePackageFoundResultTable(context, true);
                        candidates.Table.Complete();
                        if (searchResult.Truncated)
                        {
                            context.Reporter.Info() << '<' << Resource::String::SearchTruncated << '>' << std::endl;
                        }
                    }
                }

                context.SetTerminationHR(overallHR);
            }
        }
    }

    void ReportListResult::operator()(Execution::Context& context) const
    {
        auto& searchResult = context.Get<Execution::Data::SearchResult>();

        std::vector<InstalledPackagesTableLine> lines;
        std::vector<InstalledPackagesTableLine> linesForExplicitUpgrade;
        std::vector<InstalledPackagesTableLine> linesForPins;

        int availableUpgradesCount = 0;

        // We will show a line with a summary for skipped and pinned packages at the end.
        // The strings suggest using a --include-unknown/pinned argument, so we should
        // ensure that the count is 0 when using the arguments.
        int packagesWithUnknownVersionSkipped = 0;
        int packagesWithUserPinsSkipped = 0;
        const bool ignoreUnknown = context.Args.Contains(Execution::Args::Type::IgnoreUnknown);

        auto &source = context.Get<Execution::Data::Source>();
        const bool json = context.Args.Contains(Execution::Args::Type::JsonOutput);
        const bool shouldShowSource = json || (source.IsComposite() && source.GetAvailableSources().size() > 1);
        bool sourceFilterProvided = context.Args.Contains(Execution::Args::Type::Source);

        PinBehavior pinBehavior;
        if (m_onlyShowUpgrades && !context.Args.Contains(Execution::Args::Type::Force))
        {
            // For listing upgrades, show the version we would upgrade to with the given pins.
            pinBehavior = context.Args.Contains(Execution::Args::Type::IncludePinned) ? PinBehavior::IncludePinned : PinBehavior::ConsiderPins;
        }
        else
        {
            // For listing installed apps or if we are ignoring pins due to --force, show the latest available.
            pinBehavior = PinBehavior::IgnorePins;
        }

        PinningData pinningData{ PinningData::Disposition::ReadOnly };

        for (const auto& match : searchResult.Matches)
        {
            auto installedPackage = match.Package->GetInstalled();
            if (!installedPackage)
            {
                continue;
            }

            // We only want to evaluate update availability for the latest version.
            bool isFirstInstalledVersion = true;

            for (const auto& installedVersionKey : installedPackage->GetVersionKeys())
            {
                bool isFirstInstalledVersionLocal = isFirstInstalledVersion;
                isFirstInstalledVersion = false;

                auto installedVersion = installedPackage->GetVersion(installedVersionKey);

                auto evaluator = pinningData.CreatePinStateEvaluator(pinBehavior, installedVersion);
                auto availableVersions = GetAvailableVersionsForInstalledVersion(match.Package, installedVersion);

                auto latestVersion = evaluator.GetLatestAvailableVersionForPins(availableVersions);
                bool updateAvailable = isFirstInstalledVersionLocal && evaluator.IsUpdate(latestVersion);
                bool updateIsPinned = false;

                if (m_onlyShowUpgrades && !context.Args.Contains(Execution::Args::Type::IncludeUnknown) && Utility::Version(installedVersion->GetProperty(PackageVersionProperty::Version)).IsUnknown() && updateAvailable)
                {
                    // We are only showing upgrades, and the user did not request to include packages with unknown versions.
                    ++packagesWithUnknownVersionSkipped;
                    continue;
                }

                if (m_onlyShowUpgrades && !updateAvailable && isFirstInstalledVersionLocal)
                {
                    // Reuse the evaluator to check if there is an update outside of the pinning
                    auto unpinnedLatestVersion = availableVersions->GetLatestVersion();
                    bool updateAvailableWithoutPins = evaluator.IsUpdate(unpinnedLatestVersion);

                    if (updateAvailableWithoutPins)
                    {
                        // When given the --include-pinned argument, report blocking and gating pins in a separate table.
                        // Otherwise, simply show a count of them
                        if (context.Args.Contains(Execution::Args::Type::IncludePinned))
                        {
                            updateIsPinned = true;

                            // Override these so we generate the table line below.
                            latestVersion = std::move(unpinnedLatestVersion);
                            updateAvailable = true;
                        }
                        else
                        {
                            ++packagesWithUserPinsSkipped;
                            continue;
                        }
                    }
                }

                // When --source is given, only show packages that have a correlation (available version)
                // in the specified source. Packages with no available match are not from that source.
                if (sourceFilterProvided && !latestVersion)
                {
                    continue;
                }

                if (updateAvailable || !m_onlyShowUpgrades)
                {
                    Utility::LocIndString availableVersion, sourceName;

                    if (latestVersion)
                    {
                        // Always show the source for correlated packages
                        sourceName = latestVersion->GetProperty(PackageVersionProperty::SourceName);

                        if (updateAvailable)
                        {
                            availableVersion = latestVersion->GetProperty(PackageVersionProperty::Version);
                            availableUpgradesCount++;
                        }
                    }

                    // Output using the local PackageName instead of the name in the manifest, to prevent confusion for packages that add multiple
                    // Add/Remove Programs entries.
                    // TODO: De-duplicate this list, and only show (by default) one entry per matched package.
                    InstalledPackagesTableLine line(
                         match.Package,
                         installedVersion,
                         availableVersion,
                         shouldShowSource ? sourceName : Utility::LocIndString(),
                         match.MatchCriteria
                    );

                    auto metadata = installedVersion->GetMetadata();
                    if (json)
                    {
                        if (auto arch = metadata.find(PackageVersionMetadata::InstalledArchitecture); arch != metadata.end())
                        {
                            line.InstalledArchitecture = Utility::ToLower(arch->second);
                        }
                    }

                    auto pinnedState = ConvertToPinTypeEnum(metadata[PackageVersionMetadata::PinnedState]);
                    if (json)
                    {
                        line.Upgrade = updateAvailable ? latestVersion : nullptr;
                        line.RequiresExplicitUpgrade = pinnedState == PinType::PinnedByManifest;
                    }
                    if (updateIsPinned)
                    {
                        linesForPins.push_back(std::move(line));
                    }
                    else if (m_onlyShowUpgrades && pinnedState == PinType::PinnedByManifest)
                    {
                        linesForExplicitUpgrade.push_back(std::move(line));
                    }
                    else
                    {
                        lines.push_back(std::move(line));
                    }
                }
            }
        }

        if (json)
        {
            Json::Value result{ Json::arrayValue };
            VersionHistory history;
            auto appendPackages = [&](std::vector<InstalledPackagesTableLine>& packages, bool blockedByPin)
            {
                SortInstalledPackagesTableLines(context, packages);
                for (const auto& line : packages)
                {
                    Json::Value package{ Json::objectValue };
                    package["Id"] = line.Id.get();
                    package["Name"] = line.Name.get();
                    package["InstalledVersion"] = line.InstalledVersion.get();
                    package["IsUpdateAvailable"] = !line.AvailableVersion.empty();
                    AddOptionalJsonString(package, "InstalledArchitecture", line.InstalledArchitecture);
                    AddOptionalJsonString(package, "AvailableVersion", line.AvailableVersion.get());
                    // Without tracking data GetSource returns the local inventory source.
                    auto installedSource = line.InstalledPackageVersion->GetSource();
                    if (installedSource && installedSource.ContainsAvailablePackages())
                    {
                        AddOptionalJsonString(package, "InstalledSource", installedSource.GetDetails().Name);
                    }
                    if (line.Upgrade)
                    {
                        package["UpgradeId"] = line.Upgrade->GetProperty(PackageVersionProperty::Id).get();
                        AddOptionalJsonString(package, "UpgradeChannel", line.Upgrade->GetProperty(PackageVersionProperty::Channel).get());
                        AddOptionalJsonString(package, "UpgradeSource", line.Source.get());
                    }
                    package["AvailablePackages"] = GetAvailablePackagesJson(context, *line.Package, history);
                    if (m_onlyShowUpgrades)
                    {
                        package["RequiresExplicitUpgrade"] = line.RequiresExplicitUpgrade;
                        package["BlockedByPin"] = blockedByPin;
                    }
                    if (context.Args.Contains(Execution::Args::Type::ListDetails))
                    {
                        AddInstalledPackageDetails(package, line);
                    }
                    result.append(std::move(package));
                }
            };
            appendPackages(lines, false);
            appendPackages(linesForExplicitUpgrade, false);
            appendPackages(linesForPins, true);

            if (packagesWithUnknownVersionSkipped && !ignoreUnknown)
            {
                context.Reporter.ReportWarning(Resource::String::UpgradeUnknownVersionCount, packagesWithUnknownVersionSkipped);
            }
            if (packagesWithUserPinsSkipped)
            {
                context.Reporter.ReportWarning(Resource::String::UpgradePinnedByUserCount, packagesWithUserPinsSkipped);
            }
            context.Reporter.SetJsonResult("packages", std::move(result));
            return;
        }

        OutputInstalledPackages(context, lines);

        if (lines.empty())
        {
            if (m_onlyShowUpgrades)
            {
                if (linesForExplicitUpgrade.empty() && linesForPins.empty() && (packagesWithUnknownVersionSkipped == 0 || ignoreUnknown) && packagesWithUserPinsSkipped == 0)
                {
                    bool hasPackageFilter =
                        context.Args.Contains(Execution::Args::Type::Query) ||
                        context.Args.Contains(Execution::Args::Type::Id) ||
                        context.Args.Contains(Execution::Args::Type::Name) ||
                        context.Args.Contains(Execution::Args::Type::Moniker) ||
                        context.Args.Contains(Execution::Args::Type::Tag) ||
                        context.Args.Contains(Execution::Args::Type::Command);

                    if (packagesWithUnknownVersionSkipped > 0)
                    {
                        context.Reporter.Info() << Resource::String::UpdateNotApplicable << std::endl;
                    }
                    else if (hasPackageFilter)
                    {
                        context.Reporter.Info() << Resource::String::UpdateNoPackagesFound << std::endl;
                    }
                    else
                    {
                        context.Reporter.Info() << Resource::String::NoPackagesNeedUpdate << std::endl;
                    }
                }
            }
            else
            {
                context.Reporter.Info() << Resource::String::NoInstalledPackageFound << std::endl;
            }
        }
        else
        {
            if (searchResult.Truncated)
            {
                context.Reporter.Info() << '<' << Resource::String::SearchTruncated << '>' << std::endl;
            }

            if (m_onlyShowUpgrades)
            {
                context.Reporter.Info() << Resource::String::AvailableUpgrades(availableUpgradesCount) << std::endl;
            }
        }

        if (!linesForExplicitUpgrade.empty())
        {
            context.Reporter.Info() << std::endl << Resource::String::UpgradeAvailableForPinned << std::endl;
            OutputInstalledPackages(context, linesForExplicitUpgrade);
        }

        if (!linesForPins.empty())
        {
            context.Reporter.Info() << std::endl << Resource::String::UpgradeBlockedByPinCount(linesForPins.size()) << std::endl;
            OutputInstalledPackages(context, linesForPins);
        }

        if (m_onlyShowUpgrades)
        {
            if (packagesWithUnknownVersionSkipped > 0)
            {
                AICLI_LOG(CLI, Info, << packagesWithUnknownVersionSkipped << " package(s) skipped due to unknown installed version");
                if (!ignoreUnknown)
                {
                    context.Reporter.Info() << Resource::String::UpgradeUnknownVersionCount(packagesWithUnknownVersionSkipped) << std::endl;
                }
            }

            if (packagesWithUserPinsSkipped > 0)
            {
                AICLI_LOG(CLI, Info, << packagesWithUserPinsSkipped << " package(s) skipped due to user pins");
                context.Reporter.Info() << Resource::String::UpgradePinnedByUserCount(packagesWithUserPinsSkipped) << std::endl;
            }
        }
    }

    void EnsureMatchesFromSearchResult::operator()(Execution::Context& context) const
    {
        auto& searchResult = context.Get<Execution::Data::SearchResult>();

        Logging::Telemetry().LogSearchResultCount(searchResult.Matches.size());

        if (searchResult.Matches.size() == 0)
        {
            Logging::Telemetry().LogNoAppMatch();

            if (context.Args.Contains(Execution::Args::Type::JsonOutput))
            {
                if (m_operationType != OperationType::Show)
                {
                    context.Reporter.SetJsonResult(context.Args.Contains(Execution::Args::Type::ListVersions) ? "versions" : "packages", Json::Value{ Json::arrayValue });
                }
                else
                {
                    context.Reporter.Error() << Resource::String::NoPackageFound << '\n';
                }
                AICLI_TERMINATE_CONTEXT(APPINSTALLER_CLI_ERROR_NO_APPLICATIONS_FOUND);
            }
            
            switch (m_operationType)
            {
                // These search purposes require a package to be found in the Installed Packages
                case OperationType::Export:
                case OperationType::List:
                case OperationType::Uninstall:
                case OperationType::Pin:
                case OperationType::Upgrade:
                case OperationType::Repair:
                    context.Reporter.Info() << Resource::String::NoInstalledPackageFound << std::endl;
                    break;
                case OperationType::Completion:
                case OperationType::Install:
                case OperationType::Search:
                case OperationType::Show:
                case OperationType::Download:
                default:
                    context.Reporter.Info() << Resource::String::NoPackageFound << std::endl;
                    break;
            }

            AICLI_TERMINATE_CONTEXT(APPINSTALLER_CLI_ERROR_NO_APPLICATIONS_FOUND);
        }
    }

    void EnsureOneMatchFromSearchResult::operator()(Execution::Context& context) const
    {
        context <<
            EnsureMatchesFromSearchResult(m_operationType);

        if (!context.IsTerminated())
        {
            auto& searchResult = context.Get<Execution::Data::SearchResult>();

            bool operationTargetsInstalled = m_operationType == OperationType::Upgrade || m_operationType == OperationType::Uninstall ||
                m_operationType == OperationType::Repair || m_operationType == OperationType::Export;

            // Try limiting results to highest priority sources
            if (searchResult.Matches.size() > 1 && !operationTargetsInstalled)
            {
                // Find the set of matches that have the highest priority
                std::vector<ResultMatch> highestPriorityMatches;
                std::optional<int32_t> highestPriority;

                for (const auto& match : searchResult.Matches)
                {
                    std::optional<int32_t> priority = GetSourcePriority(match.Package);

                    // Optional provides overloads that make empty less than valued and empties equal.
                    if (highestPriority < priority)
                    {
                        // Current priority is higher; reset.
                        highestPriority = priority;
                        highestPriorityMatches.clear();
                    }
                    else if (highestPriority == priority)
                    {
                        // Priority is equal, add to the list.
                    }
                    else
                    {
                        // Current priority is lower, ignore the match.
                        continue;
                    }

                    highestPriorityMatches.emplace_back(match);
                }

                if (highestPriorityMatches.size() < searchResult.Matches.size())
                {
                    AICLI_LOG(CLI, Info, << "Replacing search results with only those from the highest priority [" << (highestPriority ? std::to_string(highestPriority.value()) : "none"s) << "].");
                    searchResult.Matches = std::move(highestPriorityMatches);
                    context.Reporter.ReportWarning(Resource::String::MultiplePackagesFoundFilteredBySourcePriority);
                }
            }

            size_t selectedIndex = 0;
            if (searchResult.Matches.size() > 1)
            {
                Logging::Telemetry().LogMultiAppMatch();

                auto candidates = GetMultiplePackageFoundResultTable(context, !operationTargetsInstalled);
                auto& table = candidates.Table;
                bool selectionSupported = m_selectionBehavior == PackageSelectionBehavior::Prompt &&
                    Settings::ExperimentalFeature::IsEnabled(Settings::ExperimentalFeature::Feature::InteractivePackageSelection);
                std::optional<size_t> selection;
                if (selectionSupported && !searchResult.Truncated)
                {
                    context << PromptForSelection(table, Resource::String::PackageSelectionTitle);
                    AICLI_RETURN_IF_TERMINATED(context);
                    selection = context.Get<Execution::Data::SelectedIndex>();
                }

                if (selection)
                {
                    selectedIndex = candidates.MatchIndices.at(*selection);
                    auto package = searchResult.Matches[selectedIndex].Package;
                    context.Reporter.Info() << Resource::String::PackageSelectionSelected(package->GetProperty(PackageProperty::Name),
                        package->GetProperty(PackageProperty::Id)) << std::endl;
                }
                else
                {
                    context.Reporter.Warn() << (operationTargetsInstalled ? Resource::String::MultipleInstalledPackagesFound :
                        Resource::String::MultiplePackagesFound) << std::endl;
                    table.Complete();
                    if (searchResult.Truncated)
                    {
                        context.Reporter.Info() << '<' << Resource::String::SearchTruncated << '>' << std::endl;
                    }
                    context.Reporter.Info() << (m_operationType == OperationType::Export ?
                        Resource::String::PackageSelectionRefineForExport : Resource::String::PackageSelectionRefine) << std::endl;
                    AICLI_TERMINATE_CONTEXT(APPINSTALLER_CLI_ERROR_MULTIPLE_APPLICATIONS_FOUND);
                }
            }

            std::shared_ptr<ICompositePackage> package = searchResult.Matches.at(selectedIndex).Package;
            Logging::Telemetry().LogAppFound(package->GetProperty(PackageProperty::Name), package->GetProperty(PackageProperty::Id));

            context.Add<Execution::Data::Package>(std::move(package));
        }
    }

    void GetManifestWithVersionFromPackage::operator()(Execution::Context& context) const
    {
        PackageVersionKey key("", m_version, m_channel);

        std::shared_ptr<ICompositePackage> package = context.Get<Execution::Data::Package>();
        std::shared_ptr<IPackageVersion> requestedVersion;
        auto availableVersions = GetAvailableVersionsForInstalledVersion(package);

        if (m_considerPins)
        {
            bool isPinned = false;

            PinBehavior pinBehavior;
            if (context.Args.Contains(Execution::Args::Type::Force))
            {
                // --force ignores any pins
                pinBehavior = PinBehavior::IgnorePins;
            }
            else
            {
                pinBehavior = context.Args.Contains(Execution::Args::Type::IncludePinned) ? PinBehavior::IncludePinned : PinBehavior::ConsiderPins;
            }

            PinningData pinningData{ PinningData::Disposition::ReadOnly };
            auto evaluator = pinningData.CreatePinStateEvaluator(pinBehavior, GetInstalledVersion(package));

            // TODO: The logic here will probably have to get more difficult once we support channels
            if (Utility::IsEmptyOrWhitespace(m_version) && Utility::IsEmptyOrWhitespace(m_channel))
            {
                requestedVersion = evaluator.GetLatestAvailableVersionForPins(availableVersions);

                if (!requestedVersion)
                {
                    // Check whether we didn't find the latest version because it was pinned or because there wasn't one
                    auto latestVersion = availableVersions->GetLatestVersion();
                    if (latestVersion)
                    {
                        isPinned = true;
                    }
                }
            }
            else
            {
                requestedVersion = availableVersions->GetVersion(key);
                isPinned = evaluator.EvaluatePinType(requestedVersion) != PinType::Unknown;
            }

            if (isPinned)
            {
                if (context.Args.Contains(Execution::Args::Type::Force))
                {
                    AICLI_LOG(CLI, Info, << "Ignoring pin on package due to --force argument");
                }
                else
                {
                    AICLI_LOG(CLI, Error, << "The requested package version is unavailable because of a pin");
                    context.Reporter.Error() << Resource::String::PackageIsPinned << std::endl;
                    AICLI_TERMINATE_CONTEXT(APPINSTALLER_CLI_ERROR_PACKAGE_IS_PINNED);
                }
            }
        }
        else
        {
            // The simple case: Just look up the requested version
            requestedVersion = availableVersions->GetVersion(key);
        }

        std::optional<Manifest::Manifest> manifest;
        if (requestedVersion)
        {
            manifest = requestedVersion->GetManifest();
        }

        if (!manifest)
        {
            std::ostringstream ssVersionInfo;
            if (!m_version.empty())
            {
                ssVersionInfo << m_version;
            }
            if (!m_channel.empty())
            {
                ssVersionInfo << '[' << m_channel << ']';
            }

            context.Reporter.Error() << Resource::String::GetManifestResultVersionNotFound(Utility::LocIndView{ ssVersionInfo.str()}) << std::endl;
            AICLI_TERMINATE_CONTEXT(APPINSTALLER_CLI_ERROR_NO_MANIFEST_FOUND);
        }

        Logging::Telemetry().LogManifestFields(manifest->Id, manifest->DefaultLocalization.Get<Manifest::Localization::PackageName>(), manifest->Version);

        std::string targetLocale;
        if (context.Args.Contains(Execution::Args::Type::Locale))
        {
            targetLocale = context.Args.GetArg(Execution::Args::Type::Locale);
        }
        manifest->ApplyLocale(targetLocale);

        context.Add<Execution::Data::Manifest>(std::move(manifest.value()));
        context.Add<Execution::Data::PackageVersion>(std::move(requestedVersion));
    }

    void GetManifestFromPackage::operator()(Execution::Context& context) const
    {
        context << GetManifestWithVersionFromPackage(
            context.Args.GetArg(Execution::Args::Type::Version),
            context.Args.GetArg(Execution::Args::Type::Channel),
            m_considerPins);
    }

    void VerifyFile::operator()(Execution::Context& context) const
    {
        std::filesystem::path path = Utility::ConvertToUTF16(context.Args.GetArg(m_arg));

        if (!std::filesystem::exists(path))
        {
            context.Reporter.Error() << Resource::String::VerifyFileFailedNotExist(Utility::LocIndView{ path.u8string() }) << std::endl;
            AICLI_TERMINATE_CONTEXT(HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND));
        }

        if (std::filesystem::is_directory(path))
        {
            context.Reporter.Error() << Resource::String::VerifyFileFailedIsDirectory(Utility::LocIndView{ path.u8string() }) << std::endl;
            AICLI_TERMINATE_CONTEXT(HRESULT_FROM_WIN32(ERROR_DIRECTORY_NOT_SUPPORTED));
        }
    }

    void VerifyPath::operator()(Execution::Context& context) const
    {
        std::filesystem::path path = Utility::ConvertToUTF16(context.Args.GetArg(m_arg));

        if (!std::filesystem::exists(path))
        {
            context.Reporter.Error() << Resource::String::VerifyPathFailedNotExist(Utility::LocIndView{ path.u8string() }) << std::endl;
            AICLI_TERMINATE_CONTEXT(HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND));
        }
    }

    void VerifyFileOrUri::operator()(Execution::Context& context) const
    {
        // Argument requirement is handled elsewhere.
        if (!context.Args.Contains(m_arg))
        {
            return;
        }

        auto path = context.Args.GetArg(m_arg);

        // try uri first
        Uri pathAsUri = nullptr;
        try
        {
            pathAsUri = Uri{ Utility::ConvertToUTF16(path) };
        }
        catch (...) {}

        if (pathAsUri)
        {
            if (pathAsUri.Suspicious())
            {
                context.Reporter.Error() << Resource::String::UriNotWellFormed(Utility::LocIndView{ path }) << std::endl;
                AICLI_TERMINATE_CONTEXT(HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED));
            }
            // SchemeName() always returns lower case
            else if (L"file" == pathAsUri.SchemeName() && !Utility::CaseInsensitiveStartsWith(path, "file:"))
            {
                // Uri constructor is smart enough to parse an absolute local file path to file uri.
                // In this case, we should continue with VerifyFile.
                context << VerifyFile(m_arg);
            }
            else if (std::find(m_supportedSchemes.begin(), m_supportedSchemes.end(), pathAsUri.SchemeName()) != m_supportedSchemes.end())
            {
                // Scheme supported.
                return;
            }
            else
            {
                context.Reporter.Error() << Resource::String::UriSchemeNotSupported(Utility::LocIndView{ path }) << std::endl;
                AICLI_TERMINATE_CONTEXT(HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED));
            }
        }
        else
        {
            context << VerifyFile(m_arg);
        }
    }

    void GetManifestFromArg(Execution::Context& context)
    {
        Logging::Telemetry().LogIsManifestLocal(true);

        context <<
            VerifyPath(Execution::Args::Type::Manifest) <<
            [](Execution::Context& context)
        {
            Manifest::Manifest manifest = Manifest::YamlParser::CreateFromPath(Utility::ConvertToUTF16(context.Args.GetArg(Execution::Args::Type::Manifest)));
            Logging::Telemetry().LogManifestFields(manifest.Id, manifest.DefaultLocalization.Get<Manifest::Localization::PackageName>(), manifest.Version);

            std::string targetLocale;
            if (context.Args.Contains(Execution::Args::Type::Locale))
            {
                targetLocale = context.Args.GetArg(Execution::Args::Type::Locale);
            }
            manifest.ApplyLocale(targetLocale);

            context.Add<Execution::Data::Manifest>(std::move(manifest));
        };
    }

    void ReportPackageIdentity(Execution::Context& context)
    {
        auto package = context.Get<Execution::Data::Package>();
        ReportIdentity(context, {}, Resource::String::ReportIdentityFound, package->GetProperty(PackageProperty::Name), package->GetProperty(PackageProperty::Id));
    }

    void ReportInstalledPackageVersionIdentity(Execution::Context& context)
    {
        auto package = context.Get<Execution::Data::Package>();
        auto version = context.Get<Execution::Data::InstalledPackageVersion>();
        ReportIdentity(context, {}, Resource::String::ReportIdentityFound, version->GetProperty(PackageVersionProperty::Name), package ? package->GetProperty(PackageProperty::Id) : version->GetProperty(PackageVersionProperty::Id));
    }

    void ReportManifestIdentity(Execution::Context& context)
    {
        const auto& manifest = context.Get<Execution::Data::Manifest>();
        ReportIdentity(context, {}, Resource::String::ReportIdentityFound, manifest.CurrentLocalization.Get<Manifest::Localization::PackageName>(), manifest.Id);
        ShowManifestIcon(context, manifest);
    }

    void ReportManifestIdentityWithVersion::operator()(Execution::Context& context) const
    {
        const auto& manifest = context.Get<Execution::Data::Manifest>();
        ReportIdentity(context, m_prefix, m_label, manifest.CurrentLocalization.Get<Manifest::Localization::PackageName>(), manifest.Id, manifest.Version, m_level);
        ShowManifestIcon(context, manifest);
    }

    void SelectInstaller(Execution::Context& context)
    {
        bool isUpdate = WI_IsFlagSet(context.GetFlags(), Execution::ContextFlag::InstallerExecutionUseUpdate);
        bool isRepair = WI_IsFlagSet(context.GetFlags(), Execution::ContextFlag::InstallerExecutionUseRepair);

        IPackageVersion::Metadata installationMetadata;

        if (isUpdate || isRepair)
        {
            installationMetadata = context.Get<Execution::Data::InstalledPackageVersion>()->GetMetadata();
        }

        Manifest::ManifestComparator manifestComparator(GetManifestComparatorOptions(context, installationMetadata));
        auto [installer, inapplicabilities] = manifestComparator.GetPreferredInstaller(context.Get<Execution::Data::Manifest>());

        if (!installer.has_value())
        {
            auto onlyInstalledType = std::find(inapplicabilities.begin(), inapplicabilities.end(), Manifest::InapplicabilityFlags::InstalledType);
            if (onlyInstalledType != inapplicabilities.end())
            {
                if (isRepair)
                {
                    context.Reporter.Info() << Resource::String::RepairDifferentInstallTechnology << std::endl;
                    AICLI_TERMINATE_CONTEXT(APPINSTALLER_CLI_ERROR_REPAIR_NOT_APPLICABLE);
                }
                else
                {
                    context.Reporter.Info() << Resource::String::UpgradeDifferentInstallTechnology << std::endl;
                    AICLI_TERMINATE_CONTEXT(APPINSTALLER_CLI_ERROR_UPDATE_NOT_APPLICABLE);
                }
            }
        }

        if (installer.has_value())
        {
            Logging::Telemetry().LogSelectedInstaller(
                static_cast<int>(installer->Arch),
                installer->Url,
                Manifest::InstallerTypeToString(installer->EffectiveInstallerType()),
                Manifest::ScopeToString(installer->Scope),
                installer->Locale);
        }

        context.Add<Execution::Data::Installer>(installer);
    }

    void EnsureRunningAsAdmin(Execution::Context& context)
    {
        if (!Runtime::IsRunningAsAdmin())
        {
            context.Reporter.Error() << Resource::String::CommandRequiresAdmin;
            AICLI_TERMINATE_CONTEXT(APPINSTALLER_CLI_ERROR_COMMAND_REQUIRES_ADMIN);
        }
    }

    void EnsureNotRunningWithNonDefaultFullToken(Execution::Context& context)
    {
        if (Runtime::IsRunningWithNonDefaultFullToken())
        {
            Runtime::LogTokenDiagnostics();
            context.Reporter.Error() << Resource::String::AdminContextActionProhibited << std::endl;
            AICLI_TERMINATE_CONTEXT(APPINSTALLER_CLI_ERROR_ADMIN_CONTEXT_ACTION_PROHIBITED);
        }
    }

    void EnsureSupportForInstalledPackageOperation(Execution::Context& context)
    {
        const auto& installedVersion = context.Get<Execution::Data::InstalledPackageVersion>();
        THROW_HR_IF(E_UNEXPECTED, !installedVersion);
        auto metadata = installedVersion->GetMetadata();
        const auto scope = Manifest::ConvertToScopeEnum(metadata[PackageVersionMetadata::InstalledScope]);
        const auto installedType = Manifest::ConvertToInstallerTypeEnum(metadata[PackageVersionMetadata::InstalledType]);

        if (scope == Manifest::ScopeEnum::User && Manifest::InstallerDataWritableUnelevatedForUserScope(installedType))
        {
            context << EnsureNotRunningWithNonDefaultFullToken;
        }
    }

    void EnsureFeatureEnabled::operator()(Execution::Context& context) const
    {
        if (!Settings::ExperimentalFeature::IsEnabled(m_feature))
        {
            context.Reporter.Error()
                << Resource::String::FeatureDisabledMessage(Utility::LocIndView{ Settings::ExperimentalFeature::GetFeature(m_feature).JsonName() })
                << std::endl;
            AICLI_LOG(CLI, Error, << Settings::ExperimentalFeature::GetFeature(m_feature).Name() << " feature is disabled. Execution cancelled.");
            AICLI_TERMINATE_CONTEXT(APPINSTALLER_CLI_ERROR_EXPERIMENTAL_FEATURE_DISABLED);
        }
    }

    void SearchSourceUsingManifest(Execution::Context& context)
    {
        const auto& manifest = context.Get<Execution::Data::Manifest>();
        auto source = context.Get<Execution::Data::Source>();

        // First try search using ProductId or PackageFamilyName
        for (const auto& installer : manifest.Installers)
        {
            SearchRequest searchRequest;
            if (!installer.PackageFamilyName.empty())
            {
                searchRequest.Inclusions.emplace_back(PackageMatchFilter(PackageMatchField::PackageFamilyName, MatchType::Exact, installer.PackageFamilyName));
            }
            else if (!installer.ProductCode.empty())
            {
                searchRequest.Inclusions.emplace_back(PackageMatchFilter(PackageMatchField::ProductCode, MatchType::Exact, installer.ProductCode));
            }
            else if (installer.EffectiveInstallerType() == Manifest::InstallerTypeEnum::Portable)
            {
                const auto& productCode = Utility::MakeSuitablePathPart(manifest.Id + '_' + source.GetIdentifier());
                searchRequest.Inclusions.emplace_back(PackageMatchFilter(PackageMatchField::ProductCode, MatchType::CaseInsensitive, Utility::Normalize(productCode)));
            }
            else if (installer.EffectiveInstallerType() == Manifest::InstallerTypeEnum::Font)
            {
                // Font Packages match by Package Id first.
                searchRequest.Inclusions.emplace_back(PackageMatchFilter(PackageMatchField::Id, MatchType::CaseInsensitive, manifest.Id));
            }

            if (!searchRequest.Inclusions.empty())
            {
                auto searchResult = source.Search(searchRequest);

                if (!searchResult.Matches.empty())
                {
                    context.Add<Execution::Data::SearchResult>(std::move(searchResult));
                    return;
                }
            }
        }

        // If we cannot find a package using PackageFamilyName or ProductId, try manifest Id and Name pair
        SearchRequest searchRequest;
        searchRequest.Inclusions.emplace_back(PackageMatchFilter(PackageMatchField::Id, MatchType::CaseInsensitive, manifest.Id));
        
        // In case there are same Ids from different sources, filter the result using package name
        for (const auto& localization : manifest.Localizations)
        {
            const auto& localizedPackageName = localization.Get<Manifest::Localization::PackageName>();
            if (!localizedPackageName.empty())
            {
                searchRequest.Filters.emplace_back(PackageMatchField::Name, MatchType::CaseInsensitive, localizedPackageName);
            }
        }

        searchRequest.Filters.emplace_back(PackageMatchFilter(PackageMatchField::Name, MatchType::CaseInsensitive, manifest.DefaultLocalization.Get<Manifest::Localization::PackageName>()));

        context.Add<Execution::Data::SearchResult>(source.Search(searchRequest));
    }

    void GetInstalledPackageVersion(Execution::Context& context)
    {
        std::shared_ptr<IPackage> installed = context.Get<Execution::Data::Package>()->GetInstalled();

        if (installed)
        {
            // TODO: This may need to be expanded dramatically to enable targeting across a variety of dimensions (architecture, etc.)
            //       Alternatively, if we make it easier to see the fully unique package identifiers, we may avoid that need.
            if (context.Args.Contains(Execution::Args::Type::TargetVersion))
            {
                Repository::PackageVersionKey versionKey{ "", context.Args.GetArg(Execution::Args::Type::TargetVersion) , "" };
                std::shared_ptr<IPackageVersion> installedVersion = installed->GetVersion(versionKey);

                if (!installedVersion)
                {
                    context.Reporter.Error() << Resource::String::GetManifestResultVersionNotFound(Utility::LocIndView{ versionKey.Version }) << std::endl;
                    // This error maintains consistency with passing an available version to commands
                    AICLI_TERMINATE_CONTEXT(APPINSTALLER_CLI_ERROR_NO_MANIFEST_FOUND);
                }

                context.Add<Execution::Data::InstalledPackageVersion>(std::move(installedVersion));
            }
            else
            {
                context.Add<Execution::Data::InstalledPackageVersion>(installed->GetLatestVersion());
            }
        }
        else
        {
            context.Add<Execution::Data::InstalledPackageVersion>(nullptr);
        }
    }

    void ReportExecutionStage::operator()(Execution::Context& context) const
    {
        context.SetExecutionStage(m_stage);
    }

    void ShowAppVersions(Execution::Context& context)
    {
        const auto& package = context.Get<Execution::Data::Package>();
        auto versions = GetAllAvailableVersions(package)->GetVersionKeys();

        if (context.Args.Contains(Execution::Args::Type::JsonOutput))
        {
            const auto id = package->GetProperty(PackageProperty::Id);
            Json::Value result{ Json::arrayValue };
            for (const auto& version : versions)
            {
                Json::Value item{ Json::objectValue };
                item["Id"] = id.get();
                item["Version"] = version.Version;
                AddOptionalJsonString(item, "Channel", version.Channel);
                result.append(std::move(item));
            }
            context.Reporter.SetJsonResult("versions", std::move(result));
            return;
        }

        Execution::TableOutput<2> table(context.Reporter, { Resource::String::ShowVersion, Resource::String::ShowChannel });
        for (const auto& version : versions)
        {
            table.OutputLine({ version.Version, version.Channel });
        }
        table.Complete();
    }
}

AppInstaller::CLI::Execution::Context& operator<<(AppInstaller::CLI::Execution::Context& context, AppInstaller::CLI::Workflow::WorkflowTask::Func f)
{
    return (context << AppInstaller::CLI::Workflow::WorkflowTask(f));
}

AppInstaller::CLI::Execution::Context& operator<<(AppInstaller::CLI::Execution::Context& context, const AppInstaller::CLI::Workflow::WorkflowTask& task)
{
    if (!context.IsTerminated() || task.ExecuteAlways())
    {
#ifndef AICLI_DISABLE_TEST_HOOKS
        if (context.ShouldExecuteWorkflowTask(task))
#endif
        {
            task.Log();
            task(context);
        }
    }
    return context;
}
