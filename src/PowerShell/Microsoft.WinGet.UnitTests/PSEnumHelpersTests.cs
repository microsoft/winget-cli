// -----------------------------------------------------------------------------
// <copyright file="PSEnumHelpersTests.cs" company="Microsoft Corporation">
//     Copyright (c) Microsoft Corporation. Licensed under the MIT License.
// </copyright>
// -----------------------------------------------------------------------------

namespace Microsoft.WinGet.UnitTests
{
    using Microsoft.Management.Deployment;
    using Microsoft.WinGet.Client.Engine.Helpers;
    using Xunit;

    /// <summary>Tests the PowerShell installer type conversion.</summary>
    public class PSEnumHelpersTests
    {
        /// <summary>Maps the PowerShell Tar installer type to the deployment API.</summary>
        [Fact]
        public void TarInstallerTypeMapsToDeploymentEnum()
        {
            Assert.Equal(PackageInstallerType.Tar, PSEnumHelpers.ToPackageInstallerType("Tar"));
        }
    }
}
