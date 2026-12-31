// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.

#include "pch.h"
#include "ShowFlow.h"
#include <winget/ManifestComparator.h>
#include "TableOutput.h"
#include "JsonOutput.h"
#include <json/json.h>

using namespace AppInstaller::Repository;
using namespace AppInstaller::CLI;
using namespace AppInstaller::Utility;
using namespace AppInstaller::Utility::literals;

namespace AppInstaller::CLI::Workflow
{
    namespace
    {
        void ShowSingleLineField(Execution::OutputStream& outputStream, StringResource::StringId label, const Manifest::Manifest::string_t& value, bool indent = false)
        {
            Workflow::ShowSingleLineField(outputStream, label, LocIndView{ value }, indent ? 1 : 0);
        }

        void ShowMultiLineField(Execution::OutputStream& outputStream, StringResource::StringId label, const Manifest::Manifest::string_t& value)
        {
            Workflow::ShowMultiLineField(outputStream, label, LocIndView{ value });
        }

        Json::Value GetInstallerJson(const Manifest::ManifestInstaller& installer)
        {
            Json::Value result{ Json::objectValue };
            result["Type"] = std::string{ Manifest::InstallerTypeToString(installer.BaseInstallerType) };
            result["Architecture"] = Utility::ToLower(Utility::ToString(installer.Arch));
            AddOptionalJsonString(result, "Locale", installer.Locale);
            if (installer.Scope != Manifest::ScopeEnum::Unknown)
            {
                result["Scope"] = std::string{ Manifest::ScopeToString(installer.Scope) };
            }
            AddOptionalJsonString(result, "Url", installer.Url);
            AddOptionalJsonString(result, "ProductId", installer.ProductId);
            AddOptionalJsonString(result, "ReleaseDate", installer.ReleaseDate);
            result["OfflineDistributionSupported"] = !installer.DownloadCommandProhibited;
            if (!installer.Sha256.empty())
            {
                result["Sha256"] = Utility::SHA256::ConvertToString(installer.Sha256);
            }

            if (Manifest::IsArchiveType(installer.BaseInstallerType))
            {
                result["NestedInstallerType"] = std::string{ Manifest::InstallerTypeToString(installer.NestedInstallerType) };
                Json::Value files{ Json::arrayValue };
                for (const auto& file : installer.NestedInstallerFiles)
                {
                    Json::Value item{ Json::objectValue };
                    item["RelativeFilePath"] = file.RelativeFilePath;
                    AddOptionalJsonString(item, "PortableCommandAlias", file.PortableCommandAlias);
                    files.append(std::move(item));
                }
                result["NestedInstallerFiles"] = std::move(files);
            }

            Json::Value dependencies{ Json::arrayValue };
            installer.Dependencies.ApplyToAll([&](const Manifest::Dependency& dependency)
            {
                Json::Value item{ Json::objectValue };
                item["Id"] = dependency.Id();
                switch (dependency.Type)
                {
                case Manifest::DependencyType::WindowsFeature:
                    item["Type"] = "WindowsFeature";
                    break;
                case Manifest::DependencyType::WindowsLibrary:
                    item["Type"] = "WindowsLibrary";
                    break;
                case Manifest::DependencyType::Package:
                    item["Type"] = "Package";
                    break;
                case Manifest::DependencyType::External:
                    item["Type"] = "External";
                    break;
                }
                if (dependency.MinVersion)
                {
                    item["MinVersion"] = dependency.MinVersion->ToString();
                }
                dependencies.append(std::move(item));
            });
            result["Dependencies"] = std::move(dependencies);
            return result;
        }

        Json::Value GetManifestJson(Execution::Context& context)
        {
            const auto& manifest = context.Get<Execution::Data::Manifest>();
            const auto& locale = manifest.CurrentLocalization;
            const auto& installer = context.Get<Execution::Data::Installer>();
            Json::Value result{ Json::objectValue };
            result["Id"] = manifest.Id;
            result["Name"] = locale.Get<Manifest::Localization::PackageName>();
            result["Version"] = manifest.Version;
            AddOptionalJsonString(result, "PackageLocale", locale.Locale);
            AddOptionalJsonString(result, "Channel", manifest.Channel);
            AddOptionalJsonString(result, "Moniker", manifest.Moniker);
            if (context.Contains(Execution::Data::PackageVersion))
            {
                const auto& version = context.Get<Execution::Data::PackageVersion>();
                AddOptionalJsonString(result, "Source", version->GetProperty(PackageVersionProperty::SourceName).get());
            }

            AddOptionalJsonString(result, "Publisher", locale.Get<Manifest::Localization::Publisher>());
            AddOptionalJsonString(result, "PublisherUrl", locale.Get<Manifest::Localization::PublisherUrl>());
            AddOptionalJsonString(result, "PublisherSupportUrl", locale.Get<Manifest::Localization::PublisherSupportUrl>());
            AddOptionalJsonString(result, "Author", locale.Get<Manifest::Localization::Author>());
            AddOptionalJsonString(result, "PackageUrl", locale.Get<Manifest::Localization::PackageUrl>());
            AddOptionalJsonString(result, "License", locale.Get<Manifest::Localization::License>());
            AddOptionalJsonString(result, "LicenseUrl", locale.Get<Manifest::Localization::LicenseUrl>());
            AddOptionalJsonString(result, "PrivacyUrl", locale.Get<Manifest::Localization::PrivacyUrl>());
            AddOptionalJsonString(result, "Copyright", locale.Get<Manifest::Localization::Copyright>());
            AddOptionalJsonString(result, "CopyrightUrl", locale.Get<Manifest::Localization::CopyrightUrl>());
            AddOptionalJsonString(result, "ShortDescription", locale.Get<Manifest::Localization::ShortDescription>());
            AddOptionalJsonString(result, "Description", locale.Get<Manifest::Localization::Description>());
            AddOptionalJsonString(result, "ReleaseNotes", locale.Get<Manifest::Localization::ReleaseNotes>());
            AddOptionalJsonString(result, "ReleaseNotesUrl", locale.Get<Manifest::Localization::ReleaseNotesUrl>());
            AddOptionalJsonString(result, "PurchaseUrl", locale.Get<Manifest::Localization::PurchaseUrl>());
            AddOptionalJsonString(result, "InstallationNotes", locale.Get<Manifest::Localization::InstallationNotes>());

            result["Tags"] = Json::arrayValue;
            for (const auto& tag : locale.Get<Manifest::Localization::Tags>())
            {
                result["Tags"].append(tag);
            }
            result["Agreements"] = Json::arrayValue;
            for (const auto& agreement : locale.Get<Manifest::Localization::Agreements>())
            {
                Json::Value item{ Json::objectValue };
                AddOptionalJsonString(item, "Label", agreement.Label);
                AddOptionalJsonString(item, "Text", agreement.AgreementText);
                AddOptionalJsonString(item, "Url", agreement.AgreementUrl);
                result["Agreements"].append(std::move(item));
            }
            result["Documentation"] = Json::arrayValue;
            for (const auto& document : locale.Get<Manifest::Localization::Documentations>())
            {
                Json::Value item{ Json::objectValue };
                AddOptionalJsonString(item, "Label", document.DocumentLabel);
                AddOptionalJsonString(item, "Url", document.DocumentUrl);
                result["Documentation"].append(std::move(item));
            }
            result["Installer"] = installer ? GetInstallerJson(*installer) : Json::Value{};
            return result;
        }

        void ShowAgreements(Execution::OutputStream& outputStream, const std::vector<Manifest::Agreement>& agreements) {

            if (agreements.empty()) {
                return;
            }

            outputStream << Execution::ManifestInfoEmphasis << Resource::String::ShowLabelAgreements << std::endl;
            for (const auto& agreement : agreements) {

                if (!agreement.Label.empty())
                {
                    outputStream << "  "_liv << Execution::ManifestInfoEmphasis << agreement.Label << ": "_liv;
                }

                if (!agreement.AgreementText.empty())
                {
                    outputStream << agreement.AgreementText << std::endl;
                }

                if (!agreement.AgreementUrl.empty())
                {
                    outputStream << agreement.AgreementUrl << std::endl;
                }
            }
        }
    }

    namespace details
    {
        LocIndView GetIndentFor(size_t indentLevel)
        {
            static constexpr std::array<LocIndView, 4> s_indents{ ""_liv, "  "_liv, "    "_liv, "      "_liv };
            return s_indents.at(indentLevel);
        }
    }

    void ShowAgreementsInfo(Execution::Context& context)
    {
        const auto& manifest = context.Get<Execution::Data::Manifest>();
        auto info = context.Reporter.Info();

        ShowSingleLineField(info, Resource::String::ShowLabelVersion, manifest.Version);
        ShowSingleLineField(info, Resource::String::ShowLabelPublisher, manifest.CurrentLocalization.Get<Manifest::Localization::Publisher>());
        ShowSingleLineField(info, Resource::String::ShowLabelPublisherUrl, manifest.CurrentLocalization.Get<Manifest::Localization::PublisherUrl>());
        ShowSingleLineField(info, Resource::String::ShowLabelPublisherSupportUrl, manifest.CurrentLocalization.Get<Manifest::Localization::PublisherSupportUrl>());
        ShowSingleLineField(info, Resource::String::ShowLabelAuthor, manifest.CurrentLocalization.Get<Manifest::Localization::Author>());
        ShowSingleLineField(info, Resource::String::ShowLabelPackageUrl, manifest.CurrentLocalization.Get<Manifest::Localization::PackageUrl>());
        ShowSingleLineField(info, Resource::String::ShowLabelLicense, manifest.CurrentLocalization.Get<Manifest::Localization::License>());
        ShowSingleLineField(info, Resource::String::ShowLabelLicenseUrl, manifest.CurrentLocalization.Get<Manifest::Localization::LicenseUrl>());
        ShowSingleLineField(info, Resource::String::ShowLabelPrivacyUrl, manifest.CurrentLocalization.Get<Manifest::Localization::PrivacyUrl>());
        ShowSingleLineField(info, Resource::String::ShowLabelCopyright, manifest.CurrentLocalization.Get<Manifest::Localization::Copyright>());
        ShowSingleLineField(info, Resource::String::ShowLabelCopyrightUrl, manifest.CurrentLocalization.Get<Manifest::Localization::CopyrightUrl>());
        ShowSingleLineField(info, Resource::String::ShowLabelPurchaseUrl, manifest.CurrentLocalization.Get<Manifest::Localization::PurchaseUrl>());
        ShowAgreements(info, manifest.CurrentLocalization.Get<Manifest::Localization::Agreements>());
        
    }

    void ShowManifestInfo(Execution::Context& context)
    {
        if (context.Args.Contains(Execution::Args::Type::JsonOutput))
        {
            if (!context.Get<Execution::Data::Installer>())
            {
                context.Reporter.ReportWarning(Resource::String::NoApplicableInstallers);
            }
            context.Reporter.SetJsonResult("package", GetManifestJson(context));
            return;
        }

        context << ShowPackageInfo << ShowInstallerInfo;
    }

    void ShowPackageInfo(Execution::Context& context)
    {
        const auto& manifest = context.Get<Execution::Data::Manifest>();
        auto info = context.Reporter.Info();
        // Get description from manifest so we can see if it is empty later
        auto description = manifest.CurrentLocalization.Get<Manifest::Localization::Description>();

        // TODO: Come up with a prettier format
        ShowSingleLineField(info, Resource::String::ShowLabelVersion, manifest.Version);
        ShowSingleLineField(info, Resource::String::ShowLabelPublisher, manifest.CurrentLocalization.Get<Manifest::Localization::Publisher>());
        ShowSingleLineField(info, Resource::String::ShowLabelPublisherUrl, manifest.CurrentLocalization.Get<Manifest::Localization::PublisherUrl>());
        ShowSingleLineField(info, Resource::String::ShowLabelPublisherSupportUrl, manifest.CurrentLocalization.Get<Manifest::Localization::PublisherSupportUrl>());
        ShowSingleLineField(info, Resource::String::ShowLabelAuthor, manifest.CurrentLocalization.Get<Manifest::Localization::Author>());
        ShowSingleLineField(info, Resource::String::ShowLabelMoniker, manifest.Moniker);
        ShowMultiLineField(info,  Resource::String::ShowLabelDescription, description.empty() ? manifest.CurrentLocalization.Get<Manifest::Localization::ShortDescription>() : description);
        ShowSingleLineField(info, Resource::String::ShowLabelPackageUrl, manifest.CurrentLocalization.Get<Manifest::Localization::PackageUrl>());
        ShowSingleLineField(info, Resource::String::ShowLabelLicense, manifest.CurrentLocalization.Get<Manifest::Localization::License>());
        ShowSingleLineField(info, Resource::String::ShowLabelLicenseUrl, manifest.CurrentLocalization.Get<Manifest::Localization::LicenseUrl>());
        ShowSingleLineField(info, Resource::String::ShowLabelPrivacyUrl, manifest.CurrentLocalization.Get<Manifest::Localization::PrivacyUrl>());
        ShowSingleLineField(info, Resource::String::ShowLabelCopyright, manifest.CurrentLocalization.Get<Manifest::Localization::Copyright>());
        ShowSingleLineField(info, Resource::String::ShowLabelCopyrightUrl, manifest.CurrentLocalization.Get<Manifest::Localization::CopyrightUrl>());
        ShowMultiLineField(info,  Resource::String::ShowLabelReleaseNotes, manifest.CurrentLocalization.Get<Manifest::Localization::ReleaseNotes>());
        ShowSingleLineField(info, Resource::String::ShowLabelReleaseNotesUrl, manifest.CurrentLocalization.Get<Manifest::Localization::ReleaseNotesUrl>());
        ShowSingleLineField(info, Resource::String::ShowLabelPurchaseUrl, manifest.CurrentLocalization.Get<Manifest::Localization::PurchaseUrl>());
        ShowMultiLineField(info, Resource::String::ShowLabelInstallationNotes, manifest.CurrentLocalization.Get<Manifest::Localization::InstallationNotes>());
        const auto& documentations = manifest.CurrentLocalization.Get<Manifest::Localization::Documentations>();
        if (!documentations.empty())
        {
            context.Reporter.Info() << Execution::ManifestInfoEmphasis << Resource::String::ShowLabelDocumentation << std::endl;
            for (const auto& documentation : documentations)
            {
                if (!documentation.DocumentUrl.empty())
                {
                    info << "  "_liv;
                    if (!documentation.DocumentLabel.empty())
                    {
                        info << Execution::ManifestInfoEmphasis << documentation.DocumentLabel << ": "_liv;
                    }

                    info << documentation.DocumentUrl << std::endl;
                }
            }
        }
        ShowMultiValueField(info, Resource::String::ShowLabelTags, manifest.CurrentLocalization.Get<Manifest::Localization::Tags>());
        ShowAgreements(info, manifest.CurrentLocalization.Get<Manifest::Localization::Agreements>());
    }

    void ShowInstallerInfo(Execution::Context& context)
    {
        const auto& installer = context.Get<Execution::Data::Installer>();
        auto info = context.Reporter.Info();

        info << Execution::ManifestInfoEmphasis << Resource::String::ShowLabelInstaller << std::endl;
        if (installer)
        {
            Manifest::InstallerTypeEnum effectiveInstallerType = installer->EffectiveInstallerType();
            Manifest::InstallerTypeEnum baseInstallerType = installer->BaseInstallerType;
            std::string shownInstallerType;
            shownInstallerType = Manifest::InstallerTypeToString(effectiveInstallerType);
            if (effectiveInstallerType != baseInstallerType)
            {
                shownInstallerType += " ("_liv;
                shownInstallerType += Manifest::InstallerTypeToString(baseInstallerType);
                shownInstallerType += ')';
            }
            ShowSingleLineField(info, Resource::String::ShowLabelInstallerType, shownInstallerType, true);
            ShowSingleLineField(info, Resource::String::ShowLabelInstallerLocale, installer->Locale, true);
            ShowSingleLineField(info, Resource::String::ShowLabelInstallerUrl, installer->Url, true);
            ShowSingleLineField(info, Resource::String::ShowLabelInstallerSha256, (installer->Sha256.empty()) ? "" : Utility::SHA256::ConvertToString(installer->Sha256), true);
            ShowSingleLineField(info, Resource::String::ShowLabelInstallerProductId, installer->ProductId, true);
            ShowSingleLineField(info, Resource::String::ShowLabelInstallerReleaseDate, installer->ReleaseDate, true);
            ShowSingleLineField(info, Resource::String::ShowLabelInstallerOfflineDistributionSupported, Utility::ConvertBoolToString(!installer->DownloadCommandProhibited), true);

            const auto& dependencies = installer->Dependencies;

            if (dependencies.HasAny())
            {
                info << Execution::ManifestInfoEmphasis << "  "_liv << Resource::String::ShowLabelDependencies << ' ' << std::endl;

                if (dependencies.HasAnyOf(Manifest::DependencyType::WindowsFeature))
                {
                    info << "    - "_liv << Resource::String::ShowLabelWindowsFeaturesDependencies << ' ' << std::endl;
                    dependencies.ApplyToType(Manifest::DependencyType::WindowsFeature, [&info](Manifest::Dependency dependency) {info << "        "_liv << dependency.Id() << std::endl; });
                }

                if (dependencies.HasAnyOf(Manifest::DependencyType::WindowsLibrary))
                {
                    info << "    - "_liv << Resource::String::ShowLabelWindowsLibrariesDependencies << ' ' << std::endl;
                    dependencies.ApplyToType(Manifest::DependencyType::WindowsLibrary, [&info](Manifest::Dependency dependency) {info << "        "_liv << dependency.Id() << std::endl; });
                }

                if (dependencies.HasAnyOf(Manifest::DependencyType::Package))
                {
                    info << "    - "_liv << Resource::String::ShowLabelPackageDependencies << ' ' << std::endl;
                    dependencies.ApplyToType(Manifest::DependencyType::Package, [&info](Manifest::Dependency dependency)
                        {
                            info << "        "_liv << dependency.Id();
                            if (dependency.MinVersion)
                            {
                                info << " [>= " << dependency.MinVersion.value().ToString() << "]";
                            }
                            info << std::endl;
                        });
                }

                if (dependencies.HasAnyOf(Manifest::DependencyType::External))
                {
                    info << "    - "_liv << Resource::String::ShowLabelExternalDependencies << ' ' << std::endl;
                    dependencies.ApplyToType(Manifest::DependencyType::External, [&info](Manifest::Dependency dependency) {info << "        "_liv << dependency.Id() << std::endl; });
                }
            }
        }
        else
        {
            context.Reporter.Warn() << "  "_liv << Resource::String::NoApplicableInstallers << std::endl;
        }
    }

    void ShowManifestVersion(Execution::Context& context)
    {
        const auto& manifest = context.Get<Execution::Data::Manifest>();
        if (context.Args.Contains(Execution::Args::Type::JsonOutput))
        {
            Json::Value result{ Json::arrayValue };
            Json::Value version{ Json::objectValue };
            version["Id"] = manifest.Id;
            version["Version"] = manifest.Version;
            AddOptionalJsonString(version, "Channel", manifest.Channel);
            result.append(std::move(version));
            context.Reporter.SetJsonResult("versions", std::move(result));
            return;
        }

        Execution::TableOutput<2> table(context.Reporter, { Resource::String::ShowVersion, Resource::String::ShowChannel });
        table.OutputLine({ manifest.Version, manifest.Channel });
        table.Complete();
    }

    void GetManifest::operator()(Execution::Context& context) const
    {
        if (context.Args.Contains(Execution::Args::Type::Manifest))
        {
            context <<
                GetManifestFromArg;
        }
        else
        {
            context <<
                OpenSource() <<
                SearchSourceForSingle <<
                HandleSearchResultFailures <<
                EnsureOneMatchFromSearchResult(OperationType::Show, m_selectionBehavior) <<
                GetManifestFromPackage(m_considerPins);
        }
    }

    void ShowSingleLineField(Execution::OutputStream& outputStream, StringResource::StringId label, LocIndView value, size_t indentLevel)
    {
        if (value.empty())
        {
            return;
        }

        outputStream << details::GetIndentFor(indentLevel) << Execution::ManifestInfoEmphasis << label << ' ' << value << '\n';
    }

    void ShowMultiLineField(Execution::OutputStream& outputStream, StringResource::StringId label, LocIndView value, size_t indentLevel)
    {
        if (value.empty())
        {
            return;
        }

        // Treat the lines as separate values for the field
        ShowMultiValueField(outputStream, label, Split(value, '\n'), indentLevel);
    }
}
