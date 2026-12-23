// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.
using System;
using System.ComponentModel;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;

namespace WinGet.Build
{
    public static class CompressedResources
    {
        // Windows Compression API MSZIP buffer mode; matches GetResourceAsDecompressedBytes.
        private const uint Algorithm = 2;
        private const int ErrorInsufficientBuffer = 122;

        [DllImport("cabinet.dll", SetLastError = true)]
        private static extern bool CreateCompressor(uint algorithm, IntPtr allocationRoutines, out IntPtr compressor);

        [DllImport("cabinet.dll", SetLastError = true)]
        private static extern bool Compress(IntPtr compressor, byte[] input, UIntPtr inputSize, byte[] output, UIntPtr outputSize, out UIntPtr written);

        [DllImport("cabinet.dll")]
        private static extern bool CloseCompressor(IntPtr compressor);

        [DllImport("cabinet.dll", SetLastError = true)]
        private static extern bool CreateDecompressor(uint algorithm, IntPtr allocationRoutines, out IntPtr decompressor);

        [DllImport("cabinet.dll", SetLastError = true)]
        private static extern bool Decompress(IntPtr decompressor, byte[] input, UIntPtr inputSize, byte[] output, UIntPtr outputSize, out UIntPtr written);

        [DllImport("cabinet.dll")]
        private static extern bool CloseDecompressor(IntPtr decompressor);

        public static byte[] Pack(byte[] input)
        {
            if (input.Length == 0)
            {
                throw new InvalidDataException("Compressed resources must not be empty.");
            }

            IntPtr compressor;
            if (!CreateCompressor(Algorithm, IntPtr.Zero, out compressor))
            {
                throw new Win32Exception();
            }

            byte[] result;
            try
            {
                UIntPtr size;
                bool succeeded = Compress(compressor, input, (UIntPtr)input.Length, null, UIntPtr.Zero, out size);
                int error = Marshal.GetLastWin32Error();
                if (succeeded || error != ErrorInsufficientBuffer)
                {
                    throw new Win32Exception(error, "Could not determine compressed resource size.");
                }

                result = new byte[checked((int)size.ToUInt64())];
                if (!Compress(compressor, input, (UIntPtr)input.Length, result, (UIntPtr)result.Length, out size))
                {
                    throw new Win32Exception();
                }

                Array.Resize(ref result, checked((int)size.ToUInt64()));
            }
            finally
            {
                CloseCompressor(compressor);
            }

            if (!input.SequenceEqual(Unpack(result)))
            {
                throw new InvalidDataException("Compressed resource failed round-trip verification.");
            }

            return result;
        }

        public static byte[] Unpack(byte[] input)
        {
            IntPtr decompressor;
            if (!CreateDecompressor(Algorithm, IntPtr.Zero, out decompressor))
            {
                throw new Win32Exception();
            }

            try
            {
                UIntPtr size;
                bool succeeded = Decompress(decompressor, input, (UIntPtr)input.Length, null, UIntPtr.Zero, out size);
                int error = Marshal.GetLastWin32Error();
                if (succeeded || error != ErrorInsufficientBuffer)
                {
                    throw new Win32Exception(error, "Could not determine decompressed resource size.");
                }

                byte[] result = new byte[checked((int)size.ToUInt64())];
                if (!Decompress(decompressor, input, (UIntPtr)input.Length, result, (UIntPtr)result.Length, out size))
                {
                    throw new Win32Exception();
                }

                Array.Resize(ref result, checked((int)size.ToUInt64()));
                return result;
            }
            finally
            {
                CloseDecompressor(decompressor);
            }
        }

        public static string MinifyJson(string input)
        {
            var result = new StringBuilder(input.Length);
            bool quoted = false;
            bool escaped = false;
            foreach (char character in input)
            {
                if (quoted)
                {
                    if (character < 32)
                    {
                        throw new InvalidDataException("Unescaped control character in JSON string.");
                    }

                    result.Append(character);
                    if (escaped)
                    {
                        escaped = false;
                    }
                    else if (character == '\\')
                    {
                        escaped = true;
                    }
                    else if (character == '"')
                    {
                        quoted = false;
                    }
                }
                else if (character == '"')
                {
                    quoted = true;
                    result.Append(character);
                }
                else if (character != ' ' && character != '\t' && character != '\r' && character != '\n')
                {
                    if (("{}[],:.-+0123456789eE" + "true" + "false" + "null").IndexOf(character) < 0)
                    {
                        throw new InvalidDataException("Unexpected character outside JSON string.");
                    }

                    result.Append(character);
                }
            }

            if (quoted)
            {
                throw new InvalidDataException("Unterminated JSON string.");
            }

            return result.ToString();
        }

        public static void WriteIfChanged(string path, byte[] content)
        {
            if (File.Exists(path) && File.ReadAllBytes(path).SequenceEqual(content))
            {
                return;
            }

            string temporary = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
            try
            {
                File.WriteAllBytes(temporary, content);
                if (File.Exists(path))
                {
                    File.Replace(temporary, path, null);
                }
                else
                {
                    File.Move(temporary, path);
                }
            }
            finally
            {
                if (File.Exists(temporary))
                {
                    File.Delete(temporary);
                }
            }
        }
    }
}
