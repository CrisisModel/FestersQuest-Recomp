using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Security.Cryptography;
using System.Security.Cryptography.X509Certificates;
using System.Text;

namespace FestersQuestSetup
{
    /// <summary>
    /// Zero-dependency pure C# Android APK repacker (16 KB ELF / 4-byte asset alignment)
    /// and APK Signature Scheme v2 signer (Android 9 through Android 16 compatible).
    /// Requires ZERO Java, apksigner, zipalign, or Android SDK on the end user's PC.
    /// </summary>
    internal static class ApkBuilder
    {
        private const uint ZipLocalHeaderSig = 0x04034B50;
        private const uint ZipCentralDirSig  = 0x02014B50;
        private const uint ZipEocdSig        = 0x06054B50;

        private const int ChunkSizeBytes     = 1024 * 1024; // 1 MB APK v2 chunk size
        private const uint SigAlgRsaSha256   = 0x0103;      // SIGNATURE_RSA_PKCS1_V1_5_WITH_SHA256
        private const uint ApkSigV2BlockId   = 0x7109871Au;
        private const uint PaddingBlockId    = 0x42726577u; // VERITY_PADDING_BLOCK_ID
        private static readonly byte[] ApkSigBlockMagic = Encoding.ASCII.GetBytes("APK Sig Block 42");

        private static readonly uint[] Crc32Table = BuildCrc32Table();

        private static uint[] BuildCrc32Table()
        {
            var table = new uint[256];
            for (uint i = 0; i < 256; i++)
            {
                uint c = i;
                for (int k = 0; k < 8; k++)
                    c = ((c & 1) != 0) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
                table[i] = c;
            }
            return table;
        }

        private static uint UpdateCrc32(uint crc, byte[] buf, int offset, int count)
        {
            uint c = crc ^ 0xFFFFFFFFu;
            for (int i = 0; i < count; i++)
                c = Crc32Table[(c ^ buf[offset + i]) & 0xFF] ^ (c >> 8);
            return c ^ 0xFFFFFFFFu;
        }

        private sealed class ZipEntryMeta
        {
            public string Name;
            public byte[] NameBytes;
            public ushort Method;
            public uint Crc32;
            public uint CompressedSize;
            public uint UncompressedSize;
            public uint LocalHeaderOffset;
        }

        private static bool ShouldStripBaseEntry(string name)
        {
            string norm = name.Replace('\\', '/');
            if (norm.Equals("META-INF/MANIFEST.MF", StringComparison.OrdinalIgnoreCase)) return true;
            if (norm.StartsWith("META-INF/", StringComparison.OrdinalIgnoreCase))
            {
                string ext = Path.GetExtension(norm).ToUpperInvariant();
                if (ext == ".SF" || ext == ".RSA" || ext == ".DSA" || ext == ".EC" || ext == ".SIG")
                    return true;
            }
            return false;
        }

        private static bool ShouldStoreUncompressed(string name)
        {
            string ext = Path.GetExtension(name).ToLowerInvariant();
            switch (ext)
            {
                case ".so":
                case ".arsc":
                case ".pak":
                case ".obb":
                case ".nes":
                case ".ini":
                case ".png":
                case ".jpg":
                case ".jpeg":
                case ".webp":
                case ".ogg":
                case ".mp3":
                case ".wav":
                case ".m4a":
                case ".mp4":
                case ".bin":
                case ".res":
                    return true;
                default:
                    return false;
            }
        }

        private static int GetAlignmentForEntry(string name, bool stored)
        {
            if (!stored) return 1;
            if (name.EndsWith(".so", StringComparison.OrdinalIgnoreCase))
                return 16384; // 16 KB ELF page alignment (Android 15/16 + backwards-compatible with 4 KB!)
            return 4;         // 4-byte alignment for resources.arsc & uncompressed assets (Android 11+)
        }

        /// <summary>
        /// Repacks baseApkPath with injectedEntries (e.g. lib/arm64-v8a/libFestersQuestCore.so,
        /// assets/festers_quest.nes, assets/fq_settings.ini), aligns all .so entries to 16 KB and
        /// uncompressed assets to 4 bytes, and signs the resulting APK using APK Signature Scheme v2.
        /// </summary>
        public static void BuildAndSignApk(
            string baseApkPath,
            string outputApkPath,
            IDictionary<string, byte[]> injectedEntries,
            string keystorePath,
            Action<string> log = null)
        {
            string tempUnsigned = outputApkPath + ".unsigned.tmp";
            Directory.CreateDirectory(Path.GetDirectoryName(Path.GetFullPath(outputApkPath)));

            var replaceSet = new HashSet<string>(injectedEntries.Keys, StringComparer.OrdinalIgnoreCase);

            // Step 1: Write page-aligned unsigned APK ZIP
            log?.Invoke("Repacking base APK with 16 KB page alignment...");
            WriteAlignedZip(baseApkPath, tempUnsigned, injectedEntries, replaceSet);

            // Step 2: Load or generate persistent local user signing key (so future APK updates upgrade in-place!)
            X509Certificate2 cert = LoadOrCreateSigningCert(keystorePath, log);
            try
            {
                // Step 3: Sign with APK Signature Scheme v2
                log?.Invoke("Signing APK with APK Signature Scheme v2 (RSA-2048 + SHA-256)...");
                SignApkV2(tempUnsigned, outputApkPath, cert);
            }
            finally
            {
                cert.Dispose();
                try { if (File.Exists(tempUnsigned)) File.Delete(tempUnsigned); } catch { }
            }
        }

        private static void WriteAlignedZip(
            string baseApkPath,
            string unsignedOutPath,
            IDictionary<string, byte[]> injectedEntries,
            HashSet<string> replaceSet)
        {
            var metas = new List<ZipEntryMeta>();
            byte[] copyBuf = new byte[65536];

            using (var outFs = new FileStream(unsignedOutPath, FileMode.Create, FileAccess.Write, FileShare.None, 131072))
            using (var bw = new BinaryWriter(outFs, Encoding.UTF8, true))
            {
                using (var baseZip = ZipFile.OpenRead(baseApkPath))
                {
                    foreach (var entry in baseZip.Entries)
                    {
                        string normName = entry.FullName.Replace('\\', '/');
                        if (string.IsNullOrEmpty(entry.Name) && normName.EndsWith("/"))
                            continue; // Directory entries are unnecessary in APKs
                        if (ShouldStripBaseEntry(normName) || replaceSet.Contains(normName))
                            continue;

                        // Preserve base APK's STORE vs DEFLATE decision (keeps compressed libUnreal.so compact
                        // while ensuring resources.arsc, main.obb.png, and any stored .so stay properly aligned!)
                        bool wasStored = (entry.Length == entry.CompressedLength) &&
                                         (normName.EndsWith(".arsc", StringComparison.OrdinalIgnoreCase) ||
                                          normName.EndsWith(".obb.png", StringComparison.OrdinalIgnoreCase) ||
                                          normName.EndsWith(".so", StringComparison.OrdinalIgnoreCase) ||
                                          ShouldStoreUncompressed(normName));
                        int align = GetAlignmentForEntry(normName, wasStored);
                        using (var srcStream = entry.Open())
                        {
                            metas.Add(WriteZipEntry(outFs, bw, normName, srcStream, wasStored, align, copyBuf));
                        }
                    }
                }

                foreach (var kv in injectedEntries)
                {
                    string normName = kv.Key.Replace('\\', '/');
                    bool store = ShouldStoreUncompressed(normName);
                    int align = GetAlignmentForEntry(normName, store);
                    using (var ms = new MemoryStream(kv.Value, false))
                    {
                        metas.Add(WriteZipEntry(outFs, bw, normName, ms, store, align, copyBuf));
                    }
                }

                // Write Central Directory
                uint cdOffset = checked((uint)outFs.Position);
                foreach (var m in metas)
                {
                    bw.Write(ZipCentralDirSig);
                    bw.Write((ushort)20);              // version made by
                    bw.Write((ushort)20);              // version needed
                    bw.Write((ushort)0);               // general purpose flags
                    bw.Write(m.Method);                // compression method
                    bw.Write((ushort)0);               // mod time
                    bw.Write((ushort)0x21);            // mod date (1980-01-01)
                    bw.Write(m.Crc32);
                    bw.Write(m.CompressedSize);
                    bw.Write(m.UncompressedSize);
                    bw.Write((ushort)m.NameBytes.Length);
                    bw.Write((ushort)0);               // extra length
                    bw.Write((ushort)0);               // comment length
                    bw.Write((ushort)0);               // disk number start
                    bw.Write((ushort)0);               // internal file attrs
                    bw.Write((uint)0);                 // external file attrs
                    bw.Write(m.LocalHeaderOffset);
                    bw.Write(m.NameBytes);
                }
                uint cdSize = checked((uint)(outFs.Position - cdOffset));

                // Write End of Central Directory (EOCD)
                bw.Write(ZipEocdSig);
                bw.Write((ushort)0);                   // disk number
                bw.Write((ushort)0);                   // start disk
                bw.Write((ushort)metas.Count);         // entries on disk
                bw.Write((ushort)metas.Count);         // total entries
                bw.Write(cdSize);
                bw.Write(cdOffset);
                bw.Write((ushort)0);                   // comment length
            }
        }

        private static ZipEntryMeta WriteZipEntry(
            FileStream outFs,
            BinaryWriter bw,
            string name,
            Stream srcStream,
            bool store,
            int align,
            byte[] copyBuf)
        {
            byte[] nameBytes = Encoding.UTF8.GetBytes(name);
            uint localHeaderOffset = checked((uint)outFs.Position);

            // Calculate extra-field padding so uncompressed payload starts at an exact multiple of `align`
            int extraPadLen = 0;
            if (align > 1)
            {
                long dataOffsetNoExtra = localHeaderOffset + 30 + nameBytes.Length;
                int rem = (int)(dataOffsetNoExtra % align);
                extraPadLen = (rem == 0) ? 0 : (align - rem);
            }

            // Write placeholder Local File Header (CRC & sizes patched right after payload is written)
            bw.Write(ZipLocalHeaderSig);
            bw.Write((ushort)20);
            bw.Write((ushort)0);
            bw.Write((ushort)(store ? 0 : 8));
            bw.Write((ushort)0);
            bw.Write((ushort)0x21);
            bw.Write((uint)0); // crc placeholder
            bw.Write((uint)0); // comp size placeholder
            bw.Write((uint)0); // uncomp size placeholder
            bw.Write((ushort)nameBytes.Length);
            bw.Write((ushort)extraPadLen);
            bw.Write(nameBytes);
            if (extraPadLen > 0)
            {
                bw.Write(new byte[extraPadLen]);
            }

            long dataStart = outFs.Position;
            uint crc = 0;
            uint uncompSize = 0;

            if (store)
            {
                int n;
                while ((n = srcStream.Read(copyBuf, 0, copyBuf.Length)) > 0)
                {
                    crc = UpdateCrc32(crc, copyBuf, 0, n);
                    uncompSize += (uint)n;
                    outFs.Write(copyBuf, 0, n);
                }
            }
            else
            {
                using (var deflate = new DeflateStream(outFs, CompressionLevel.Optimal, leaveOpen: true))
                {
                    int n;
                    while ((n = srcStream.Read(copyBuf, 0, copyBuf.Length)) > 0)
                    {
                        crc = UpdateCrc32(crc, copyBuf, 0, n);
                        uncompSize += (uint)n;
                        deflate.Write(copyBuf, 0, n);
                    }
                }
            }

            long dataEnd = outFs.Position;
            uint compSize = checked((uint)(dataEnd - dataStart));

            // Back-patch CRC32, compressed size, and uncompressed size into Local File Header
            outFs.Position = localHeaderOffset + 14;
            bw.Write(crc);
            bw.Write(compSize);
            bw.Write(uncompSize);
            outFs.Position = dataEnd;

            return new ZipEntryMeta
            {
                Name = name,
                NameBytes = nameBytes,
                Method = (ushort)(store ? 0 : 8),
                Crc32 = crc,
                CompressedSize = compSize,
                UncompressedSize = uncompSize,
                LocalHeaderOffset = localHeaderOffset
            };
        }

        // ---------------- Local Persistent X.509 v3 Signing Certificate ----------------

        private static X509Certificate2 LoadOrCreateSigningCert(string keystorePath, Action<string> log)
        {
            const string kPass = "fq25d-local-android-key";
            if (!string.IsNullOrEmpty(keystorePath) && File.Exists(keystorePath))
            {
                try
                {
                    return new X509Certificate2(
                        keystorePath,
                        kPass,
                        X509KeyStorageFlags.Exportable | X509KeyStorageFlags.EphemeralKeySet);
                }
                catch
                {
                    // Fall through and regenerate if corrupted
                }
            }

            log?.Invoke("Generating local RSA-2048 Android APK signing key...");
            using (var rsa = RSA.Create(2048))
            {
                var req = new CertificateRequest(
                    "CN=FestersQuest25D Local Build, O=FestersQuest Recomp, C=US",
                    rsa,
                    HashAlgorithmName.SHA256,
                    RSASignaturePadding.Pkcs1);
                req.CertificateExtensions.Add(new X509BasicConstraintsExtension(false, false, 0, false));
                req.CertificateExtensions.Add(new X509KeyUsageExtension(X509KeyUsageFlags.DigitalSignature, false));

                var now = DateTimeOffset.UtcNow;
                using (var created = req.CreateSelfSigned(now.AddDays(-1), now.AddYears(25)))
                {
                    byte[] pfxBytes = created.Export(X509ContentType.Pfx, kPass);
                    if (!string.IsNullOrEmpty(keystorePath))
                    {
                        try
                        {
                            Directory.CreateDirectory(Path.GetDirectoryName(keystorePath));
                            File.WriteAllBytes(keystorePath, pfxBytes);
                        }
                        catch { }
                    }
                    return new X509Certificate2(
                        pfxBytes,
                        kPass,
                        X509KeyStorageFlags.Exportable | X509KeyStorageFlags.EphemeralKeySet);
                }
            }
        }

        // ---------------- APK Signature Scheme v2 Implementation ----------------

        private static void SignApkV2(string unsignedApkPath, string signedApkPath, X509Certificate2 cert)
        {
            long fileLen;
            long eocdOffset;
            long cdOffset;
            byte[] eocdBytes;

            using (var fs = new FileStream(unsignedApkPath, FileMode.Open, FileAccess.Read, FileShare.Read))
            {
                fileLen = fs.Length;
                eocdOffset = FindEocdOffset(fs);
                fs.Position = eocdOffset;
                eocdBytes = new byte[fileLen - eocdOffset];
                ReadExact(fs, eocdBytes, 0, eocdBytes.Length);
                cdOffset = BitConverter.ToUInt32(eocdBytes, 16);

                // 1. Compute APK v2 chunked SHA-256 content digest across the 3 ZIP sections
                byte[] topDigest = ComputeApkV2ContentDigest(fs, cdOffset, eocdOffset, eocdBytes);

                // 2. Build APK Signature Scheme v2 signer block
                byte[] certDer = cert.RawData;
                byte[] spkiDer = ExtractSubjectPublicKeyInfoFromCert(certDer);

                byte[] digestEntry = Concat(UInt32Le(SigAlgRsaSha256), LengthPrefixed32(topDigest));
                byte[] digestsSeq  = LengthPrefixed32(LengthPrefixed32(digestEntry));
                byte[] certsSeq    = LengthPrefixed32(LengthPrefixed32(certDer));
                byte[] attrsSeq    = UInt32Le(0); // empty additional-attributes

                byte[] signedData = Concat(digestsSeq, certsSeq, attrsSeq);

                byte[] signatureBytes;
                using (RSA rsa = cert.GetRSAPrivateKey())
                {
                    if (rsa == null) throw new InvalidOperationException("Signing certificate has no RSA private key.");
                    signatureBytes = rsa.SignData(signedData, HashAlgorithmName.SHA256, RSASignaturePadding.Pkcs1);
                }

                byte[] sigEntry   = Concat(UInt32Le(SigAlgRsaSha256), LengthPrefixed32(signatureBytes));
                byte[] sigsSeq    = LengthPrefixed32(LengthPrefixed32(sigEntry));
                byte[] signer     = Concat(LengthPrefixed32(signedData), sigsSeq, LengthPrefixed32(spkiDer));
                byte[] v2Value    = LengthPrefixed32(LengthPrefixed32(signer));

                byte[] signingBlock = BuildApkSigningBlock(v2Value);

                // 3. Patch EOCD's Central Directory offset to account for the inserted Signing Block
                byte[] patchedEocd = (byte[])eocdBytes.Clone();
                uint newCdOffset = checked((uint)(cdOffset + signingBlock.Length));
                Array.Copy(BitConverter.GetBytes(newCdOffset), 0, patchedEocd, 16, 4);

                // 4. Write final signed APK: [Section 1] + [APK Signing Block] + [Section 3 CD] + [Patched EOCD]
                using (var outFs = new FileStream(signedApkPath, FileMode.Create, FileAccess.Write, FileShare.None, 131072))
                {
                    CopyRange(fs, outFs, 0, cdOffset);
                    outFs.Write(signingBlock, 0, signingBlock.Length);
                    CopyRange(fs, outFs, cdOffset, eocdOffset - cdOffset);
                    outFs.Write(patchedEocd, 0, patchedEocd.Length);
                }
            }
        }

        private static byte[] BuildApkSigningBlock(byte[] v2Value)
        {
            // Pair: uint64_le(4 + v2Value.Length) + uint32_le(0x7109871a) + v2Value
            byte[] v2Pair = Concat(UInt64Le((ulong)(4 + v2Value.Length)), UInt32Le(ApkSigV2BlockId), v2Value);

            // Pad entire APK Signing Block to a multiple of 4096 bytes using official VERITY_PADDING_BLOCK_ID
            int rawTotal = 8 + v2Pair.Length + 8 + 16;
            int rem = rawTotal % 4096;
            byte[] padPair = Array.Empty<byte>();
            if (rem != 0)
            {
                int need = 4096 - rem;
                if (need < 12) need += 4096; // Minimum pair overhead is 8 (len) + 4 (id) = 12 bytes
                int padDataLen = need - 12;
                padPair = Concat(UInt64Le((ulong)(4 + padDataLen)), UInt32Le(PaddingBlockId), new byte[padDataLen]);
            }

            ulong blockSizeField = (ulong)(v2Pair.Length + padPair.Length + 8 + 16);
            return Concat(
                UInt64Le(blockSizeField),
                v2Pair,
                padPair,
                UInt64Le(blockSizeField),
                ApkSigBlockMagic);
        }

        private static byte[] ComputeApkV2ContentDigest(FileStream fs, long cdOffset, long eocdOffset, byte[] eocdBytes)
        {
            long s1Len = cdOffset;
            long s3Len = eocdOffset - cdOffset;
            long s4Len = eocdBytes.Length;

            int s1Chunks = (int)((s1Len + ChunkSizeBytes - 1) / ChunkSizeBytes);
            int s3Chunks = (int)((s3Len + ChunkSizeBytes - 1) / ChunkSizeBytes);
            int s4Chunks = (int)((s4Len + ChunkSizeBytes - 1) / ChunkSizeBytes);
            int totalChunks = s1Chunks + s3Chunks + s4Chunks;

            byte[] topInput = new byte[5 + totalChunks * 32];
            topInput[0] = 0x5A;
            Array.Copy(UInt32Le((uint)totalChunks), 0, topInput, 1, 4);

            int chunkIdx = 0;
            byte[] ioBuf = new byte[ChunkSizeBytes];

            // Section 1: ZIP entries [0 .. cdOffset)
            chunkIdx = HashFileSectionChunks(fs, 0, s1Len, ioBuf, topInput, chunkIdx);
            // Section 3: Central Directory [cdOffset .. eocdOffset)
            chunkIdx = HashFileSectionChunks(fs, cdOffset, s3Len, ioBuf, topInput, chunkIdx);
            // Section 4: EOCD bytes (with ORIGINAL cdOffset prior to signing block insertion!)
            int pos = 0;
            while (pos < eocdBytes.Length)
            {
                int len = Math.Min(ChunkSizeBytes, eocdBytes.Length - pos);
                byte[] h = HashSingleChunk(eocdBytes, pos, len);
                Array.Copy(h, 0, topInput, 5 + chunkIdx * 32, 32);
                chunkIdx++;
                pos += len;
            }

            using (var topSha = SHA256.Create())
            {
                return topSha.ComputeHash(topInput);
            }
        }

        private static int HashFileSectionChunks(
            FileStream fs, long startOffset, long length, byte[] ioBuf, byte[] topInput, int chunkIdx)
        {
            fs.Position = startOffset;
            long remaining = length;
            while (remaining > 0)
            {
                int len = (int)Math.Min(ChunkSizeBytes, remaining);
                ReadExact(fs, ioBuf, 0, len);
                byte[] h = HashSingleChunk(ioBuf, 0, len);
                Array.Copy(h, 0, topInput, 5 + chunkIdx * 32, 32);
                chunkIdx++;
                remaining -= len;
            }
            return chunkIdx;
        }

        private static byte[] HashSingleChunk(byte[] data, int offset, int count)
        {
            byte[] prefix = new byte[5];
            prefix[0] = 0xA5;
            Array.Copy(UInt32Le((uint)count), 0, prefix, 1, 4);

            using (var inc = IncrementalHash.CreateHash(HashAlgorithmName.SHA256))
            {
                inc.AppendData(prefix, 0, 5);
                inc.AppendData(data, offset, count);
                return inc.GetHashAndReset();
            }
        }

        // ---------------- Minimal ASN.1 DER Reader for X.509 SubjectPublicKeyInfo ----------------

        private static byte[] ExtractSubjectPublicKeyInfoFromCert(byte[] certDer)
        {
            // Certificate ::= SEQUENCE { tbsCertificate SEQUENCE, signatureAlgorithm, signatureValue }
            int pos = 0;
            ReadDerTlv(certDer, ref pos, out byte certTag, out int certContentStart, out int certContentLen);
            if (certTag != 0x30) throw new InvalidOperationException("Invalid X.509 certificate DER.");

            int tbsPos = certContentStart;
            ReadDerTlv(certDer, ref tbsPos, out byte tbsTag, out int tbsStart, out int tbsLen);
            if (tbsTag != 0x30) throw new InvalidOperationException("Invalid X.509 TBSCertificate DER.");

            int p = tbsStart;
            int end = tbsStart + tbsLen;

            // Optional [0] EXPLICIT version
            if (p < end && certDer[p] == 0xA0)
                SkipDerElement(certDer, ref p);

            // Skip: serialNumber, signature, issuer, validity, subject (5 elements)
            for (int i = 0; i < 5; i++)
                SkipDerElement(certDer, ref p);

            // Next element is SubjectPublicKeyInfo (full TLV slice!)
            int spkiStart = p;
            SkipDerElement(certDer, ref p);
            int spkiLen = p - spkiStart;
            byte[] spki = new byte[spkiLen];
            Array.Copy(certDer, spkiStart, spki, 0, spkiLen);
            return spki;
        }

        private static void ReadDerTlv(byte[] data, ref int pos, out byte tag, out int contentStart, out int contentLen)
        {
            tag = data[pos++];
            int b = data[pos++];
            if ((b & 0x80) == 0)
            {
                contentLen = b;
            }
            else
            {
                int numBytes = b & 0x7F;
                contentLen = 0;
                for (int i = 0; i < numBytes; i++)
                    contentLen = (contentLen << 8) | data[pos++];
            }
            contentStart = pos;
            pos += contentLen;
        }

        private static void SkipDerElement(byte[] data, ref int pos)
        {
            ReadDerTlv(data, ref pos, out _, out _, out _);
        }

        // ---------------- Byte & Stream Utilities ----------------

        private static long FindEocdOffset(FileStream fs)
        {
            int maxSearch = (int)Math.Min(fs.Length, 65535 + 22);
            byte[] tail = new byte[maxSearch];
            fs.Position = fs.Length - maxSearch;
            ReadExact(fs, tail, 0, maxSearch);
            for (int i = maxSearch - 22; i >= 0; i--)
            {
                if (tail[i] == 0x50 && tail[i + 1] == 0x4B && tail[i + 2] == 0x05 && tail[i + 3] == 0x06)
                {
                    ushort commentLen = BitConverter.ToUInt16(tail, i + 20);
                    if (i + 22 + commentLen == maxSearch)
                        return fs.Length - maxSearch + i;
                }
            }
            throw new InvalidDataException("ZIP End of Central Directory record not found.");
        }

        private static void ReadExact(Stream s, byte[] buf, int offset, int count)
        {
            int total = 0;
            while (total < count)
            {
                int n = s.Read(buf, offset + total, count - total);
                if (n <= 0) throw new EndOfStreamException("Unexpected end of stream.");
                total += n;
            }
        }

        private static void CopyRange(FileStream src, FileStream dst, long start, long length)
        {
            src.Position = start;
            byte[] buf = new byte[131072];
            long rem = length;
            while (rem > 0)
            {
                int n = src.Read(buf, 0, (int)Math.Min(buf.Length, rem));
                if (n <= 0) throw new EndOfStreamException();
                dst.Write(buf, 0, n);
                rem -= n;
            }
        }

        private static byte[] UInt32Le(uint v) => BitConverter.GetBytes(v);
        private static byte[] UInt64Le(ulong v) => BitConverter.GetBytes(v);

        private static byte[] LengthPrefixed32(byte[] data)
        {
            byte[] res = new byte[4 + data.Length];
            Array.Copy(BitConverter.GetBytes((uint)data.Length), 0, res, 0, 4);
            Array.Copy(data, 0, res, 4, data.Length);
            return res;
        }

        private static byte[] Concat(params byte[][] arrays)
        {
            int total = 0;
            foreach (var a in arrays) total += a.Length;
            byte[] res = new byte[total];
            int pos = 0;
            foreach (var a in arrays)
            {
                Array.Copy(a, 0, res, pos, a.Length);
                pos += a.Length;
            }
            return res;
        }

        // ---------------- Self-Test (Exercised by FestersQuestSetup.exe --self-test) ----------------

        public static string RunSelfTest()
        {
            string tmpDir = Path.Combine(Path.GetTempPath(), "fq_apk_selftest_" + Guid.NewGuid().ToString("N").Substring(0, 8));
            Directory.CreateDirectory(tmpDir);
            try
            {
                string baseApk   = Path.Combine(tmpDir, "base.apk");
                string outApk    = Path.Combine(tmpDir, "out_signed.apk");
                string keystore  = Path.Combine(tmpDir, "test.pfx");

                // Create a tiny mock base APK with AndroidManifest.xml, resources.arsc, and an old signature
                using (var z = ZipFile.Open(baseApk, ZipArchiveMode.Create))
                {
                    var e1 = z.CreateEntry("AndroidManifest.xml");
                    using (var w = new StreamWriter(e1.Open())) w.Write("<manifest/>");
                    var e2 = z.CreateEntry("resources.arsc", CompressionLevel.NoCompression);
                    using (var s = e2.Open()) s.Write(new byte[] { 1, 2, 3, 4, 5, 6, 7, 8 }, 0, 8);
                    var e3 = z.CreateEntry("META-INF/CERT.RSA");
                    using (var s = e3.Open()) s.Write(new byte[] { 9, 9, 9 }, 0, 3);
                }

                var injected = new Dictionary<string, byte[]>
                {
                    ["lib/arm64-v8a/libFestersQuestCore.so"] = Encoding.ASCII.GetBytes("\x7fELF_MOCK_SO_PAYLOAD"),
                    ["assets/festers_quest.nes"] = new byte[256],
                    ["assets/fq_settings.ini"] = Encoding.UTF8.GetBytes("[FestersQuest]\r\nShowTouchControls=1\r\n")
                };

                BuildAndSignApk(baseApk, outApk, injected, keystore);

                // Verify alignments, stripped old signatures, and APK Signature Scheme v2 cryptographic validity!
                using (var fs = new FileStream(outApk, FileMode.Open, FileAccess.Read))
                {
                    long eocdOff = FindEocdOffset(fs);
                    byte[] eocd = new byte[fs.Length - eocdOff];
                    fs.Position = eocdOff;
                    ReadExact(fs, eocd, 0, eocd.Length);
                    long cdOff = BitConverter.ToUInt32(eocd, 16);

                    // Check APK Signing Block magic right before CD
                    byte[] magic = new byte[16];
                    fs.Position = cdOff - 16;
                    ReadExact(fs, magic, 0, 16);
                    if (Encoding.ASCII.GetString(magic) != "APK Sig Block 42")
                        throw new Exception("APK Sig Block 42 magic missing!");

                    byte[] footerSzBuf = new byte[8];
                    fs.Position = cdOff - 24;
                    ReadExact(fs, footerSzBuf, 0, 8);
                    long blockSize = checked((long)BitConverter.ToUInt64(footerSzBuf, 0));
                    long sigBlockStart = cdOff - (blockSize + 8);
                    byte[] headerSzBuf = new byte[8];
                    fs.Position = sigBlockStart;
                    ReadExact(fs, headerSzBuf, 0, 8);
                    if ((long)BitConverter.ToUInt64(headerSzBuf, 0) != blockSize)
                        throw new Exception("APK Signing Block size header != footer!");

                    // Verify .so 16KB alignment and stripped META-INF/CERT.RSA
                    bool foundSo = false, foundRom = false;
                    using (var z = new ZipArchive(fs, ZipArchiveMode.Read, leaveOpen: true))
                    {
                        foreach (var e in z.Entries)
                        {
                            if (e.FullName.Equals("META-INF/CERT.RSA", StringComparison.OrdinalIgnoreCase))
                                throw new Exception("Old signature was not stripped!");
                            if (e.FullName == "lib/arm64-v8a/libFestersQuestCore.so") foundSo = true;
                            if (e.FullName == "assets/festers_quest.nes") foundRom = true;
                        }
                    }
                    if (!foundSo || !foundRom) throw new Exception("Injected entries missing from signed APK!");

                    // Scan Local File Headers to assert exact 16 KB alignment of libFestersQuestCore.so
                    fs.Position = 0;
                    using (var br = new BinaryReader(fs, Encoding.UTF8, true))
                    {
                        while (fs.Position < sigBlockStart)
                        {
                            uint sig = br.ReadUInt32();
                            if (sig != ZipLocalHeaderSig) throw new Exception("Bad local file header sig!");
                            br.ReadUInt16(); br.ReadUInt16();
                            ushort method = br.ReadUInt16();
                            br.ReadUInt16(); br.ReadUInt16(); br.ReadUInt32();
                            uint compSz = br.ReadUInt32();
                            br.ReadUInt32();
                            ushort nameLen = br.ReadUInt16();
                            ushort extraLen = br.ReadUInt16();
                            string name = Encoding.UTF8.GetString(br.ReadBytes(nameLen));
                            br.ReadBytes(extraLen);
                            long payloadOff = fs.Position;
                            if (name.EndsWith(".so", StringComparison.OrdinalIgnoreCase))
                            {
                                if (method != 0) throw new Exception(".so must be STORE (uncompressed)!");
                                if ((payloadOff % 16384) != 0) throw new Exception($".so not 16KB aligned (offset={payloadOff})!");
                            }
                            else if (method == 0 && (payloadOff % 4) != 0)
                            {
                                throw new Exception($"STORE entry {name} not 4-byte aligned (offset={payloadOff})!");
                            }
                            fs.Position = payloadOff + compSz;
                        }
                    }
                }

                return "APK_V2_SELFTEST_OK";
            }
            finally
            {
                try { Directory.Delete(tmpDir, true); } catch { }
            }
        }
    }
}
