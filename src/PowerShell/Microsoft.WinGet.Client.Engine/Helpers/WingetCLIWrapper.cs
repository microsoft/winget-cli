// -----------------------------------------------------------------------------
// <copyright file="WingetCLIWrapper.cs" company="Microsoft Corporation">
//     Copyright (c) Microsoft Corporation. Licensed under the MIT License.
// </copyright>
// -----------------------------------------------------------------------------

namespace Microsoft.WinGet.Client.Engine.Helpers
{
    using System;
    using System.ComponentModel;
    using System.Diagnostics;
    using System.IO;
    using System.Linq;
    using System.Threading;
    using Microsoft.WinGet.Client.Engine.Common;
    using Microsoft.WinGet.Client.Engine.Exceptions;
    using Microsoft.WinGet.Common.Command;
    using Windows.ApplicationModel;
    using Windows.Management.Deployment;

    /// <summary>
    /// Calls winget directly.
    /// </summary>
    internal class WingetCLIWrapper
    {
        private const int ErrorFileNotFound = 2;
        private const string MicrosoftPublisherId = "8wekyb3d8bbwe";

        private static string? winGetFullPath;

        /// <summary>
        /// The file name to use in start info.
        /// </summary>
        private readonly string wingetPath;

        /// <summary>
        /// Initializes a new instance of the <see cref="WingetCLIWrapper"/> class.
        /// </summary>
        public WingetCLIWrapper()
        {
            if (Utilities.ExecutingAsSystem)
            {
                throw new NotSupportedException();
            }

            this.wingetPath = WinGetFullPath;
        }

        /// <summary>
        /// Gets the cached path to the installed WinGet executable.
        /// </summary>
        public static string WinGetFullPath => LazyInitializer.EnsureInitialized(ref winGetFullPath, GetWinGetPath) !;

        /// <summary>
        /// Gets the WinGet app execution alias path in the package family directory.
        /// </summary>
        public static string WinGetAliasPath
        {
            get
            {
                return Path.Combine(
                    Utilities.LocalDataWindowsAppPath,
                    Constants.WingetPackageFamilyName,
                    Constants.WinGetExe);
            }
        }

        /// <summary>
        /// Checks if a package is published by Microsoft and signed by the Store.
        /// </summary>
        /// <param name="publisherId">The PublisherId of the package.</param>
        /// <param name="signatureKind">The SignatureKind of the package.</param>
        /// <returns>True if the package is published by Microsoft and signed by the Store.</returns>
        internal static bool IsStoreSignedMicrosoftPackage(string? publisherId, PackageSignatureKind signatureKind)
        {
            return publisherId == MicrosoftPublisherId && signatureKind == PackageSignatureKind.Store;
        }

        /// <summary>
        /// Runs winget command with parameters.
        /// </summary>
        /// <param name="pwshCmdlet">PowerShell cmdlet.</param>
        /// <param name="builder">The command builder.</param>
        /// <param name="timeOut">Time out.</param>
        /// <returns>WinGetCommandResult.</returns>
        internal WinGetCLICommandResult RunCommand(PowerShellCmdlet pwshCmdlet, WinGetCLICommandBuilder builder, int timeOut = 60000)
        {
            var args = builder.ToString();
            pwshCmdlet.Write(StreamType.Verbose, $"Running {this.wingetPath} with {args}");

            Process p = new ()
            {
                StartInfo = new (this.wingetPath, args)
                {
                    UseShellExecute = false,
                    RedirectStandardOutput = true,
                    RedirectStandardError = true,
                },
            };

            p.Start();

            if (p.WaitForExit(timeOut))
            {
                return new WinGetCLICommandResult(
                    builder.Command,
                    builder.Parameters,
                    p.ExitCode,
                    p.StandardOutput.ReadToEnd(),
                    p.StandardError.ReadToEnd());
            }

            throw new WinGetCLITimeoutException(builder.Command, builder.Parameters);
        }

        private static string GetWinGetPath()
        {
#if USE_PROD_CLSIDS
            Func<Package, bool> packageFilter = p => IsStoreSignedMicrosoftPackage(p.Id.PublisherId, p.SignatureKind);
#else
            // Development packages are not Store signed.
            Func<Package, bool> packageFilter = _ => true;
#endif

            var package = new PackageManager()
                .FindPackagesForUserWithPackageTypes(string.Empty, Constants.WingetPackageFamilyName, PackageTypes.Main)
                .FirstOrDefault(packageFilter);
            string? location = package?.InstalledLocation.Path;
            if (string.IsNullOrEmpty(location))
            {
                throw new Win32Exception(ErrorFileNotFound);
            }

#if USE_PROD_CLSIDS
            return Path.Combine(location, Constants.WinGetExe);
#else
            // Development packages need alias activation to resolve their framework dependencies.
            return WinGetAliasPath;
#endif
        }
    }
}
