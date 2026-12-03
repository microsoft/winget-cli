// -----------------------------------------------------------------------------
// <copyright file="WingetCLIWrapperTests.cs" company="Microsoft Corporation">
//     Copyright (c) Microsoft Corporation. Licensed under the MIT License.
// </copyright>
// -----------------------------------------------------------------------------

namespace Microsoft.WinGet.UnitTests
{
    extern alias ClientEngine;

    using Microsoft.WinGet.Client.Engine.Helpers;
    using Xunit;
    using PackageSignatureKind = ClientEngine::Windows.ApplicationModel.PackageSignatureKind;

    /// <summary>
    /// Tests for <see cref="WingetCLIWrapper"/>.
    /// </summary>
    public class WingetCLIWrapperTests
    {
        /// <summary>
        /// Tests that only packages published by Microsoft and signed by the Store are trusted.
        /// </summary>
        /// <param name="publisherId">The PublisherId of the package.</param>
        /// <param name="signatureKind">The SignatureKind of the package.</param>
        /// <param name="expected">Whether the package is trusted.</param>
        [Theory]
        [InlineData("8wekyb3d8bbwe", PackageSignatureKind.Store, true)]
        [InlineData("8wekyb3d8bbwe", PackageSignatureKind.None, false)]
        [InlineData("8wekyb3d8bbwe", PackageSignatureKind.Developer, false)]
        [InlineData("8wekyb3d8bbwe", PackageSignatureKind.Enterprise, false)]
        [InlineData("0000000000000", PackageSignatureKind.Store, false)]
        [InlineData(null, PackageSignatureKind.Store, false)]
        internal void IsStoreSignedMicrosoftPackage(string? publisherId, PackageSignatureKind signatureKind, bool expected)
        {
            Assert.Equal(expected, WingetCLIWrapper.IsStoreSignedMicrosoftPackage(publisherId, signatureKind));
        }
    }
}
