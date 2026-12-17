// === ComponentInfo.cs ================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

namespace Sen
{
    /// <summary>How a piece of Sen was built. Sen's own fields, in Sen's own order.</summary>
    public sealed class BuildInfo
    {
        internal BuildInfo(string maintainer,
                           string version,
                           string compiler,
                           bool debugMode,
                           string buildTime,
                           WordSize wordSize,
                           string gitRef,
                           string gitHash,
                           GitStatus gitStatus)
        {
            Maintainer = maintainer;
            Version = version;
            Compiler = compiler;
            DebugMode = debugMode;
            BuildTime = buildTime;
            WordSize = wordSize;
            GitRef = gitRef;
            GitHash = gitHash;
            GitStatus = gitStatus;
        }

        /// <summary>The software's principal maintainer.</summary>
        public string Maintainer { get; }

        /// <summary>The version string, in no fixed format.</summary>
        public string Version { get; }

        /// <summary>The compiler's vendor-specific string.</summary>
        public string Compiler { get; }

        /// <summary>Whether it was compiled in debug mode.</summary>
        public bool DebugMode { get; }

        /// <summary>The commit's own timestamp, not the hour the object file was made.</summary>
        public string BuildTime { get; }

        /// <summary>The word size of the architecture it was built for.</summary>
        public WordSize WordSize { get; }

        /// <summary>The git ref spec of the checkout it was built from.</summary>
        public string GitRef { get; }

        /// <summary>The git commit hash of the checkout it was built from.</summary>
        public string GitHash { get; }

        /// <summary>Whether the checkout it was built from had local changes.</summary>
        public GitStatus GitStatus { get; }
    }

    /// <summary>A component or an imported package, as the kernel knows it.</summary>
    public sealed class ComponentInfo
    {
        internal ComponentInfo(string name, string description, BuildInfo buildInfo)
        {
            Name = name;
            Description = description;
            BuildInfo = buildInfo;
        }

        /// <summary>The component's or package's name.</summary>
        public string Name { get; }

        /// <summary>The component's or package's description.</summary>
        public string Description { get; }

        /// <summary>How it was built.</summary>
        public BuildInfo BuildInfo { get; }
    }

    /// <summary>The architecture something was built for.</summary>
    public enum WordSize
    {
        /// <summary>A 32-bit processor.</summary>
        Bits32 = 0,
        /// <summary>A 64-bit processor.</summary>
        Bits64 = 1
    }

    /// <summary>Whether the source a build came from matched its branch.</summary>
    public enum GitStatus
    {
        /// <summary>The files have not changed.</summary>
        Clean = 0,
        /// <summary>The local files differ from the branch.</summary>
        Modified = 1,
        /// <summary>No information.</summary>
        Unknown = 2
    }
}
