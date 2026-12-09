# === conanfile.py =====================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================
"""Module to define how to setup conan packages for Sen."""

import json
from os import getenv
from os.path import exists, join
from pathlib import Path

from conan import ConanFile
from conan.errors import ConanInvalidConfiguration
from conan.tools.cmake import CMake, CMakeDeps, CMakeToolchain, cmake_layout
from conan.tools.env import VirtualRunEnv
from conan.tools.files import copy, save
from conan.tools.sbom import cyclonedx_1_6
from conan.tools.scm.git import Git
from conan.tools.system import PyEnv
from conan.tools.system.package_manager import Apt, Dnf, Yum, Zypper

COMPONENTS = tuple(sorted(p.parent.name for p in (Path(__file__).parent / "components").glob("*/CMakeLists.txt")))

# Components enabled by `mode=basic`. `mode=full` enables every COMPONENT;
# `mode=barebones` enables none.
_BASIC_COMPONENTS = frozenset({"shell", "term", "ether"})


class SenConan(ConanFile):
    """Conan file that specifies how Sen can be build and packaged with conan."""

    name = "sen"
    author = "Enrique Parodi Spalazzi (enrique.parodi@airbus.com)"  # Main PoC
    url = "https://github.com/airbus/sen"
    homepage = "https://airbus.github.io/sen/latest/"
    description = "Create and integrate distributed systems with ease"
    license = "Apache-2.0"
    topics = ("distributed", "rpc", "network", "integration", "federation", "framework")

    # Binary configuration
    # What a consumer gets: shared libraries, which check_package_archive.py refuses an archive
    # without. Conan propagates a dependency's requirements differently without this.
    package_type = "shared-library"

    settings = "os", "compiler", "build_type", "arch"

    # Allow component discovery from the recipe folder.
    exports = "components/*/CMakeLists.txt"

    # Conan-level component selection is `mode` only - per-component would explode
    # package_id. CMake-level `-DSEN_BUILD_<COMP>=OFF` is the per-component override.
    options = {
        "mode": ["barebones", "basic", "full"],  # barebones: no components, basic: shell + ether
        "with_examples": [True, False],
        "with_tests": [True, False],
        "with_clang_tidy": [True, False],
        "with_coverage": [True, False],
        "with_docs": [True, False],
        "with_optimized_debug": [True, False],
        "with_release_symbols": [True, False],
        "with_python_version": ["ANY"],
        "sanitizer": ["none", "address", "thread"],
    }
    default_options = {
        "mode": "full",
        "with_examples": False,
        "with_tests": False,
        "with_clang_tidy": False,
        "with_coverage": False,
        "with_docs": False,
        "with_optimized_debug": False,
        "with_release_symbols": False,
        "with_python_version": "3.13.17",  # newest python past its bugfix stage at the time of release date
        "sanitizer": "none",
    }

    def _is_component_enabled(self, name):
        """Whether component `name` is enabled for the active `mode`."""
        if name not in COMPONENTS:
            raise ValueError(f"unknown component '{name}'; valid: {sorted(COMPONENTS)}")
        mode = str(self.options.mode)
        if mode == "full":
            return True
        if mode == "basic":
            return name in _BASIC_COMPONENTS
        return False  # barebones

    def validate(self):
        """Reject inconsistent option combinations at `conan install` time."""
        # Fail fast at `conan install` for inconsistent flag combos. Without this the
        # break surfaces deep in CMake ("target 'jsonrpc' not found"), which doesn't
        # point at the real flag.
        if self._is_component_enabled("webexplorer") and not self._is_component_enabled("jsonrpc"):
            raise ConanInvalidConfiguration(
                "with_webexplorer requires with_jsonrpc (webexplorer/backend links against the jsonrpc component)."
            )

        # A static spdlog gives every shared object its own copy of the registry. On Windows that
        # fails to link; on Linux it builds and the kernel's logger configuration stops reaching a
        # component's loggers.
        spdlog = self.dependencies.get("spdlog")
        if spdlog is not None and not spdlog.options.get_safe("shared"):
            raise ConanInvalidConfiguration(
                "Sen requires a shared spdlog: its registry is a singleton and the kernel configures "
                "loggers a component looks up. Remove any -o spdlog/*:shared=False."
            )

    def build_requirements(self):
        """Defines the dependencies only need for building of Sen."""
        self.tool_requires("cmake/3.31.10")
        self.tool_requires("ninja/1.13.2")
        self.test_requires("gtest/1.17.0")
        # Benchmarks belong to the full build, so the dependency is fetched only there.
        if str(self.options.mode) == "full":
            self.test_requires("benchmark/1.9.5")
        if self.options.with_docs:
            self.tool_requires("doxygen/[>=1.15.0]")
        if self._is_component_enabled("jsonrpc"):
            # node for @sen/client (built whenever jsonrpc is on). Skip via -DSEN_BUILD_JSONRPC_TS_CLIENT=OFF.
            self.tool_requires("nodejs/22.20.0")

    def requirements(self):
        """Defines the dependencies of Sen."""
        self.requires("asio/1.36.0", visible=False)
        self.requires("cli11/2.3.2", visible=False)
        self.requires("concurrentqueue/1.0.4", visible=False)
        self.requires("inja/3.5.0", visible=False)
        self.requires("lz4/1.9.4", visible=False)
        self.requires("zlib/1.3.2", visible=False)
        self.requires("nlohmann_json/3.11.3", visible=False)
        self.requires("pugixml/1.14", visible=False)
        self.requires("rapidyaml/0.5.0", visible=False)
        # libdwarf is LGPL-2.1-only: shared keeps it replaceable, which is what section 6 asks.
        # Windows reads symbols through dbghelp and links none of it.
        shared_libdwarf = None if self.settings.os == "Windows" else {"libdwarf/*:shared": True}
        self.requires("cpptrace/1.0.4", options=shared_libdwarf, visible=False)

        # Crashpad writes the minidump out of process. Sentry's fork is the maintained packaging.
        # Sen never uploads a report, so the handler's TLS support is off -- that option exists only
        # on Linux -- and so is libcurl's, which crashpad links there and which otherwise pulls
        # OpenSSL in behind it. Both travel on this requirement rather than in default_options:
        # an options= argument stops a default_options pattern reaching past it into the subtree.
        crashpad_options = {"libcurl/*:with_ssl": False}
        if self.settings.os == "Linux":
            crashpad_options["with_tls"] = False
        self.requires("sentry-crashpad/0.6.5", options=crashpad_options, visible=False)

        # Shared because the registry is a singleton: a static copy gives every shared library its
        # own, and a component's spdlog::get then does not find the kernel's loggers. Headers and
        # libraries both, because a consumer compiles spdlog's templates and has to link what they
        # call into.
        #
        # full_mode because spdlog is in this package's ABI, where a version expression says only
        # which one to resolve. Without it a new spdlog recipe revision or a change to one of its ABI
        # options reuses a Sen binary built against a different spdlog.
        self.requires(
            "spdlog/1.17.0",
            visible=True,
            transitive_headers=True,
            transitive_libs=True,
            options={"shared": True},
            package_id_mode="full_mode",
        )

        # explorer-only: ImGui + ImPlot + SDL.
        # ImGui is overridden to pin the docking branch required by ImPlot.
        # Conan would resolve imgui to the non-docking variant otherwise.
        if self._is_component_enabled("explorer"):
            self.requires("implot/0.16", visible=False)
            self.requires("imgui/1.90.5-docking", override=True, visible=False)
            if self.settings.os == "Linux":
                self.requires(
                    "sdl/2.24.0",
                    options={"alsa": False, "pulse": False, "shared": True, "wayland": False, "libunwind": False},
                    visible=False,
                )

        # term-only (the TUI framework it renders with)
        if self._is_component_enabled("term"):
            self.requires("ftxui/7.0.3", visible=False)

        # py-only (Python integration)
        if self._is_component_enabled("py"):
            # Private, though this component is installed: nothing Sen installs includes pybind11,
            # so a consumer never compiles against it. Exchanging Sen objects with a consumer's own
            # extension would change that, and the type casters for it are not installed.
            self.requires("pybind11/2.13.6", visible=False)

        # tracy-only
        if self._is_component_enabled("tracy"):
            self.requires("tracy/0.12.1", options={"delayed_init": True, "manual_lifetime": True}, visible=False)

        # jsonrpc-only (WebSocket transport)
        if self._is_component_enabled("jsonrpc"):
            self.requires("uwebsockets/20.71.0", options={"with_zlib": False, "with_libdeflate": False}, visible=False)

    def system_requirements(self):
        """SDL (pulled in by the explorer on Linux) requires libXext at the system level."""
        if self.settings.os == "Linux" and self._is_component_enabled("explorer"):
            Apt(self).install(["libxext-dev"], update=True)  # ubuntu, debian, ...
            Yum(self).install(["libXext-devel"], update=True)  # almalinux, rockylinux, ...
            Dnf(self).install(["libXext-devel"], update=True)  # fedora, rhel, centos, ...
            Zypper(self).install(["libXext-devel"], update=True)  # opensuse, sles, ...

    def export_sources(self):
        """Defines the set of files that should be exported for building Sen."""
        # Sources are located in the same place as this recipe, copy them to the recipe
        include_patterns = [
            "apps/*",
            "cmake/*",
            "components/*",
            "docs/*",
            "examples/*",
            "libs/*",
            "test/*",
            "CMakeLists.txt",
            ".clang-tidy",
            ".clang-format",
            "LICENSE.txt",
            "util/*",
            "resources/*",
        ]

        # Images and videos are dropped from docs/ only, where they are illustrations the
        # package never needs. Elsewhere they are build inputs - the webexplorer frontend
        # imports an .svg logo - and an unscoped pattern exports a tree that cannot build.
        exclude_patterns = [
            "*/__pycache__/*",
            "*/.mypy_cache/*",
            "doc/*",
            "*/schema.json",
            "docs/*.jpg",
            "docs/*.jpeg",
            "docs/*.png",
            "docs/*.gif",
            "docs/*.svg",
            "docs/*.mp4",
            "docs/*.webm",
        ]

        for export_source_pattern in include_patterns:
            copy(self, export_source_pattern, self.recipe_folder, self.export_sources_folder, excludes=exclude_patterns)

    # avoid copying source files to the build folder (avoids in-source builds)
    no_copy_source = True

    def set_version(self):
        """Defines the version number that should be used."""
        # A worktree and a submodule have `.git` as a file naming the real git directory, which
        # git resolves on its own, so presence is the test and not directory-ness.
        if exists(join(self.recipe_folder, ".git")):
            # sets project version either to the current tag or the
            # last tag with with the diff-commit addition.
            # For example:
            #     current tag → 0.4.2
            #     otherwise   → 0.4.2-5-gc6625265
            #                   ▲ ▲ ▲ ▲  └──┬───┘
            #                   │ │ │ │     └─ hash
            #                   │ │ │ └──────  diff
            #                   │ │ └────────  patch
            #                   │ └──────────  minor
            #                   └────────────  major
            #
            #     5-gc6625265 indicates we are at commit c6625265
            #     and 5 commits have been made since tag 0.4.2
            git = Git(self, folder=self.recipe_folder)
            self.version = git.run("describe --tags --always")
        else:
            fictive_version = "0.0.0"
            self.output.warning(f"No Git repository found. Using fictive version {fictive_version}")
            self.version = fictive_version

    def layout(self):
        """Define the folder layout for building Sen."""
        cmake_layout(self)

        # Used in the conan editable package mode:
        # adds the build folder and the util subfolder to CMAKE_PREFIX_PATH.
        self.cpp.build.builddirs = [".", "util"]

        # The build tree is split like the install tree, so an editable consumer's PATH and
        # library path name the two directories rather than the build root.
        self.cpp.build.bindirs = ["bin"]
        self.cpp.build.libdirs = ["lib"]

        # Adjust PATH and LD_LIBRARY path for conan editable mode
        self.layouts.build.runenv_info.prepend_path("PATH", "bin")  # Already covers Windows DLLs
        # if self.settings.os == "Macos":  # not tested, not an official target yet
        #    self.layouts.build.runenv_info.prepend_path("DYLD_LIBRARY_PATH", "lib")
        if self.settings.os == "Linux":
            self.layouts.build.runenv_info.prepend_path("LD_LIBRARY_PATH", "lib")

    def generate(self):
        """Generate the cmake dependency and toolchain files."""
        pyenv = PyEnv(self, py_version=str(self.options.with_python_version))
        pyenv.install(["docker==7.2.0", "testcontainers==4.15.0"])  # needed by the tests
        pyenv.generate()

        deps = CMakeDeps(self)
        deps.generate()

        # The build runs binaries it has just built: code generation calls sen. On Windows a DLL is
        # found through PATH rather than an rpath, so without the dependencies' runtime directories
        # in the build environment those binaries cannot start.
        VirtualRunEnv(self).generate(scope="build")

        tc = CMakeToolchain(self)
        # Override the python version driving conan with the one defined in the options
        python_path = pyenv.env_exe.replace("\\", "/")
        tc.cache_variables["Python3_EXECUTABLE"] = python_path
        tc.cache_variables["Python_EXECUTABLE"] = python_path
        tc.cache_variables["Python3_FIND_VIRTUALENV"] = "STANDARD"
        tc.cache_variables["Python_FIND_VIRTUALENV"] = "STANDARD"
        # set_version read this from the recipe folder, which has the repository; the build runs in
        # the cache, which does not. Unsplit, so the binaries keep an rc marker or a commit suffix.
        tc.cache_variables["SEN_FORCE_VERSION"] = self.version
        tc.cache_variables["SEN_DISABLE_CLANG_TIDY"] = "OFF" if self.options.with_clang_tidy else "ON"
        tc.cache_variables["SEN_COVERAGE_ENABLE"] = "ON" if self.options.with_coverage else "OFF"
        tc.cache_variables["SEN_BUILD_EXAMPLES"] = "ON" if self.options.with_examples else "OFF"
        tc.cache_variables["SEN_BUILD_TESTS"] = "ON" if self.options.with_tests else "OFF"
        tc.cache_variables["SEN_RELEASE_SYMBOLS"] = "ON" if self.options.with_release_symbols else "OFF"
        tc.cache_variables["SEN_BUILD_DOCS"] = "ON" if self.options.with_docs else "OFF"
        tc.cache_variables["SEN_OPTIMIZED_DEBUG"] = "ON" if self.options.with_optimized_debug else "OFF"
        # Available in the full build, built only when asked for: the benchmark targets
        # are left out of the default one. -DSEN_BUILD_BENCHMARKS=OFF turns them off.
        tc.cache_variables["SEN_BUILD_BENCHMARKS"] = "ON" if str(self.options.mode) == "full" else "OFF"
        tc.cache_variables["SEN_USE_SANITIZER"] = {
            "none": "None",
            "address": "ASanUBSan",
            "thread": "Thread",
        }[str(self.options.sanitizer)]

        for component in COMPONENTS:
            is_on = self._is_component_enabled(component)
            tc.cache_variables[f"SEN_BUILD_{component.upper()}"] = "ON" if is_on else "OFF"

        # Runtime image for the container-based integration tests. Passing it
        # through the toolchain keeps the configure step in one place: the
        # tests are registered by the same conan build that compiles them,
        # with the cmake conan pins rather than whatever cmake a runner ships.
        integration_image = getenv("SEN_INTEGRATION_TEST_IMAGE")
        if integration_image:
            tc.cache_variables["SEN_INTEGRATION_TEST_IMAGE"] = integration_image

        # directory for the generated documentation
        site_dir = getenv("MKDOCS_SITE_DIR")
        if site_dir:
            tc.cache_variables["MKDOCS_SITE_DIR"] = site_dir

        # Runtime Conan dep licenses, grouped under the docs page section header. Skip
        # tool/test requires -- they never ship.
        tps_lic_path = join(self.build_folder, "foss_licenses", "C++ (Conan)")
        linkage = {}
        origins = {}
        for require, dep in self.dependencies.items():
            if require.build or require.test:
                continue
            if dep.package_folder is None:
                self.output.warning(f"Dependency {dep.ref} has no package_folder, cannot infer licenses.")
                continue
            target_path = join(tps_lic_path, dep.ref.name)
            copy(self, "licenses/*", dep.package_folder, target_path, keep_path=False)

            # A second copy, keeping the layout. The flattened one above cannot tell a licence
            # that governs the package from a REUSE pool under `licenses/LICENSES`, and the SBOM
            # check reads that difference to decide which components need a licence ruling.
            copy(
                self,
                "licenses/*",
                dep.package_folder,
                join(self.build_folder, "sbom", "licences", dep.ref.name),
                keep_path=True,
            )

            # The generator's document carries no package type, and a copyleft obligation turns on
            # whether the code is part of our binaries. The release job states it.
            linkage[dep.ref.name] = str(dep.package_type)

            # Which files this dependency installs, so the release document takes a shipped
            # file's licence from the component it came from. Recorded, not matched by name: the
            # recipe is `libdwarf` where the file is `libdwarf.so.2` or `dwarf.dll`.
            shipped = set()
            for directory in ("bin", "lib"):
                root = Path(dep.package_folder) / directory
                if root.is_dir():
                    shipped.update(entry.name for entry in root.rglob("*") if not entry.is_dir())
            origins[dep.ref.name] = {"version": str(dep.ref.version), "files": sorted(shipped)}

        # The graph is resolved here and the document needs no build, so it costs nothing. This is
        # the raw form: the release job resolves the licence expressions and adds the hashes.
        raw_sbom = join(self.build_folder, "sbom", "raw.cdx.json")
        save(self, raw_sbom, json.dumps(cyclonedx_1_6(self), indent=2, sort_keys=True))
        linkage_file = join(self.build_folder, "sbom", "linkage.json")
        save(self, linkage_file, json.dumps(linkage, indent=2, sort_keys=True))
        origins_file = join(self.build_folder, "sbom", "origins.json")
        save(self, origins_file, json.dumps(origins, indent=2, sort_keys=True))

        tc.generate()

    def build(self):
        """Configure and build Sen."""
        cmake = CMake(self)
        cmake.configure()
        cmake.build()

    def package(self):
        """Package Sen into a conan package."""
        cmake = CMake(self)
        cmake.install()

    def package_id(self):
        """Drops options that fork the package identity without changing what is in it."""
        # These three leave the installed tree identical: nothing under examples/ installs, and
        # the other two only change how the build runs.
        for option in ("with_clang_tidy", "with_docs", "with_examples"):
            self.info.options.rm_safe(option)

    def package_info(self):
        """Calculate the conan package info."""
        self.cpp_info.set_property("cmake_find_mode", "none")
        self.cpp_info.builddirs = [join("lib", "cmake", "sen")]
        self.cpp_info.set_property("cmake_target_name", "sen::core sen::kernel sen::db sen::util")

        # runenv library paths. Executables are in bin, shared objects in lib, which is also
        # what cpp_info.libdirs says by default -- these are explicit so the two cannot drift.
        self.runenv_info.prepend_path("PATH", join(self.package_folder, "bin"))

        # Windows: a DLL is a runtime artefact and is in bin, which PATH already covers.
        # macOS: not tested, not an official target yet
        # if self.settings.os == "Macos":
        #     self.runenv_info.prepend_path("DYLD_LIBRARY_PATH", join(self.package_folder, "lib"))
        if self.settings.os == "Linux":
            self.runenv_info.prepend_path("LD_LIBRARY_PATH", join(self.package_folder, "lib"))
