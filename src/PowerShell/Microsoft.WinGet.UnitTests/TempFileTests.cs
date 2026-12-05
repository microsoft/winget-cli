// -----------------------------------------------------------------------------
// <copyright file="TempFileTests.cs" company="Microsoft Corporation">
//     Copyright (c) Microsoft Corporation. Licensed under the MIT License.
// </copyright>
// -----------------------------------------------------------------------------

namespace Microsoft.WinGet.UnitTests
{
    using System.IO;
    using Microsoft.WinGet.Client.Engine.Helpers;
    using Xunit;

    /// <summary>
    /// Tests for temporary file cleanup.
    /// </summary>
    public class TempFileTests
    {
        /// <summary>
        /// Named temporary files clean up their owned directory whether or not a file was created.
        /// </summary>
        /// <param name="createFile">Whether to create the file before disposal.</param>
        [Theory]
        [InlineData(true)]
        [InlineData(false)]
        public void Dispose_NamedFile_RemovesOwnedDirectory(bool createFile)
        {
            TempFile tempFile = new (fileName: "test.txt");
            string directory = Path.GetDirectoryName(tempFile.FullPath) ?? throw new IOException("Temporary file has no parent directory.");
            if (createFile)
            {
                tempFile.CreateFile();
            }

            tempFile.Dispose();

            Assert.False(File.Exists(tempFile.FullPath));
            Assert.False(Directory.Exists(directory));
        }

        /// <summary>
        /// Repeated disposal does not remove a file recreated at the same path.
        /// </summary>
        [Fact]
        public void Dispose_AlreadyDisposed_LeavesRecreatedFile()
        {
            TempFile tempFile = new (fileName: "test.txt");
            string directory = Path.GetDirectoryName(tempFile.FullPath) ?? throw new IOException("Temporary file has no parent directory.");
            tempFile.CreateFile();
            tempFile.Dispose();
            Directory.CreateDirectory(directory);

            try
            {
                File.WriteAllText(tempFile.FullPath, "replacement");
                tempFile.Dispose();

                Assert.True(File.Exists(tempFile.FullPath));
            }
            finally
            {
                File.Delete(tempFile.FullPath);
                Directory.Delete(directory);
            }
        }

        /// <summary>
        /// Unnamed temporary files must not remove the shared temporary directory.
        /// </summary>
        [Fact]
        public void Dispose_UnnamedFile_PreservesSharedDirectory()
        {
            TempFile tempFile = new ();
            string directory = Path.GetDirectoryName(tempFile.FullPath) ?? throw new IOException("Temporary file has no parent directory.");
            tempFile.CreateFile();

            tempFile.Dispose();

            Assert.False(File.Exists(tempFile.FullPath));
            Assert.True(Directory.Exists(directory));
        }

        /// <summary>
        /// Disposal succeeds if the owned directory has already been removed.
        /// </summary>
        [Fact]
        public void Dispose_RemovedOwnedDirectory_Succeeds()
        {
            TempFile tempFile = new (fileName: "test.txt");
            string directory = Path.GetDirectoryName(tempFile.FullPath) ?? throw new IOException("Temporary file has no parent directory.");
            Directory.Delete(directory);

            tempFile.Dispose();

            Assert.False(Directory.Exists(directory));
        }

        /// <summary>
        /// Disabling cleanup keeps both the file and its owned directory.
        /// </summary>
        [Fact]
        public void Dispose_CleanupDisabled_PreservesFileAndDirectory()
        {
            TempFile tempFile = new (fileName: "test.txt", cleanup: false);
            string directory = Path.GetDirectoryName(tempFile.FullPath) ?? throw new IOException("Temporary file has no parent directory.");

            try
            {
                tempFile.CreateFile();
                tempFile.Dispose();

                Assert.True(File.Exists(tempFile.FullPath));
                Assert.True(Directory.Exists(directory));
            }
            finally
            {
                File.Delete(tempFile.FullPath);
                Directory.Delete(directory);
            }
        }

        /// <summary>
        /// Other files in an owned directory are left untouched.
        /// </summary>
        [Fact]
        public void Dispose_NonEmptyOwnedDirectory_PreservesOtherFiles()
        {
            TempFile tempFile = new (fileName: "test.txt");
            string directory = Path.GetDirectoryName(tempFile.FullPath) ?? throw new IOException("Temporary file has no parent directory.");
            string otherFile = Path.Combine(directory, "other.txt");

            try
            {
                tempFile.CreateFile();
                File.WriteAllText(otherFile, "other");

                tempFile.Dispose();

                Assert.False(File.Exists(tempFile.FullPath));
                Assert.True(File.Exists(otherFile));
            }
            finally
            {
                File.Delete(tempFile.FullPath);
                File.Delete(otherFile);
                Directory.Delete(directory);
            }
        }
    }
}
