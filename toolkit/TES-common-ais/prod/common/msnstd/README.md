# Standalone MSN library and tools

This project builds `libmsnstd.so`, `MsnMachineNameResolver` and
`MsnScenarioResolver` without AIS, ROS or Ruby at build and runtime. It needs
libyaml and a C++17 compiler. The public C++ API is in the `standalone_msn`
namespace; it is **not** ABI/API compatible with the AIS `MachineSerialNumber`
class and does not provide robot/variant/options file-writing APIs.

## Build and stage

From this directory:

```sh
make test
make install PREFIX=/path/to/isolated/stage CMAKE_ARGS="-DINSTALL_LOADER_TABLE=ON"
```

By default the table is not installed. The optional bundled table is a snapshot
of `CPM-Loader-ais/config/ApplicationTable.rb` and is specific to the loader;
verify it matches the intended release before packaging. Install into an
isolated staging directory, not on top of existing AIS `libmsn.so` or
executables. For a cross-build use a separate `BUILD_DIR` and supply
`-DCMAKE_TOOLCHAIN_FILE=/path/to/toolchain.cmake`, target libyaml headers and
library through `CMAKE_ARGS`. The target must provide libyaml and a compatible
C++ runtime. Configure the toolchain's CMake find-root modes to avoid selecting
host headers or libraries for cross-linking.

The TES `apps` CMake project also builds these targets alongside OutputApp.
Configure that project with the same target toolchain and dependencies used for
OutputApp, then build it:

```sh
PLATFORM=A7H4 cmake -S TES-common-ais/apps -B /path/to/apps-build \
  -DMSN_OUTPUT_DIR=/path/to/staging \
  -DLIBYAML_INCLUDE_DIR=/path/to/target/include \
  -DLIBYAML_LIBRARY=/path/to/target/lib/libyaml.so \
  -DINSTALL_LOADER_TABLE=ON
PLATFORM=A7H4 cmake --build /path/to/apps-build --target msnstd MsnMachineNameResolver MsnScenarioResolver
cmake --install /path/to/apps-build --prefix /path/to/staging --component standalone_msn
```

Set `PLATFORM` for the intended target and add its toolchain and OutputApp's
ROS/Boost configuration to the first command as needed. `MSN_OUTPUT_DIR` defaults to the same
`eta-ais/build-A7H4-adv` staging tree used by OutputApp. **Building there
replaces any existing `MsnMachineNameResolver`/`MsnScenarioResolver`
binaries.** The library is named `libmsnstd.so` so it does not clash with the
AIS `libmsn.so` in the same directory. The component install includes the bundled loader table only when
`INSTALL_LOADER_TABLE=ON`.
Package a target-compatible libyaml runtime separately.

The existing TES `make project` uses SCons and does not invoke the apps CMake
project; run that CMake build as a separate step. No startup script is changed.

## Table format and conversion

The standalone tools read exactly one `ApplicationTable*.yaml` or
`ApplicationTable*.yml` in `<subsys>/config`. The YAML mapping uses the same
section names, `FileInfo` keys, row keys and arrays as the Ruby application
table. JSON is accepted as YAML. Version 0, version 1 with `---` variant
wildcards, `leadingPFX`, and `ignoreProductID`/`VariantStrings` are supported.
Rows are evaluated in sorted key order. For version 1, the legacy implementation
can return the last in-range machine name even when its variant did not match;
this implementation preserves that behavior.

Convert a trusted Ruby table offline:

```sh
ruby tools/convert_table.rb /path/to/ApplicationTable.rb > /path/to/ApplicationTable.yaml
```

The converter evaluates the Ruby file: **never use it on an untrusted file**.
Ruby is not required by the resulting library or applications. Compare every
converted section, key and value against the source before deployment; update
the snapshot whenever the source table changes. The loader's table contains
internal configuration identifiers, not necessarily physical serial numbers.

The tools take `--msn`, `--subsys`, `--terse`, `--debug` and `--help`.
`--subsys` defaults to `CAT_DIR`. Variants are read from the configured
`variantFilename` under `APP_ETC_DIR`, or `$HOME/etc` if unset. Terse output
has no newline. An invalid or unsupported MSN produces an empty machine name
or `production/Unknown` scenario and exit status 0, matching the old tools.
Table and I/O errors are reported on stderr but retain those legacy fallback
outputs and status 0; argument errors return 255. This means callers must not
rely on exit status alone to distinguish table failures.

The loader's existing startup script searches `/opt` for a `robot` file and
suppresses converter stderr. Before deployment, decide how that file is
produced and selected, and how startup should handle operational failures.
Validate the new binaries and table together on each target before switching.
