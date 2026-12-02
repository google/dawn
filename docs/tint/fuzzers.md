# Tint Fuzzers

Tint currently has two primary fuzzer target executables:
[`tint_wgsl_fuzzer`](#tint_wgsl_fuzzer) which takes WGSL source code
as input and [`tint_ir_fuzzer`](#tint_ir_fuzzer) which takes a
protobuf binary file as input.

Both fuzzers are implemented using
[libFuzzer](https://llvm.org/docs/LibFuzzer.html), and are
continuously run by Chromium's ClusterFuzz infrastructure.

[Fuzzer targets are automatically found via `gn
refs`](https://chromium.googlesource.com/chromium/src/+/HEAD/testing/libfuzzer/libFuzzer_integration.md). See
[`tint.gni`](../../src/tint/tint.gni) for the core fuzzer target
rules.

Tint's fuzzers are implemented as functions registered with the
macros:

- [`TINT_WGSL_PROGRAM_FUZZER()`](#registering-a-new-tintprogram-fuzzer)
  registers a fuzzer function that is handed a `tint::Program`.
- [`TINT_IR_MODULE_FUZZER()`](#registering-a-new-tintcoreirmodule-fuzzer)
  registers a fuzzer function that is handed a
  `tint::core::ir::Module`.

## Building

Tint fuzzers are built with GN only (CMake and Bazel fuzzer builds are not
supported).

To build `tint_wgsl_fuzzer`, define `use_libfuzzer = true` (or
`use_centipede = true` to use the
[Centipede](https://github.com/google/fuzztest/tree/main/centipede) fuzzing
engine) in `args.gn`.

Building `tint_ir_fuzzer` additionally requires defining
`tint_build_ir_binary = true` in `args.gn`.

### Building Mesa fuzzers

Tint also provides fuzzer two additional targets
(`tint_wgsl_mesa_fuzzer` and `tint_ir_mesa_fuzzer`) that fuzz Mesa
`third_party/mesa`, by generating SPIR-V via the Tint SPIR-V printer
fuzzing pass and passing it to Mesa's software Vulkan driver
(Lavapipe).

**Limitations:**

- **Linux x64 only:** Building Mesa in Dawn is only supported on Linux
  x64 (`linux-amd64`), because the custom Mesa build rules and prebuilt
  dependencies (`third_party/llvm-dev` and `third_party/zstd`) only
  target Linux x86-64.
- **Vulkan only:** Dawn's custom GN build rules only build
  Mesa's software Vulkan driver (Lavapipe). OpenGL and other Mesa
  drivers or APIs are not supported.
- **No MSan:** Building Mesa with MemorySanitizer (`is_msan = true` in
  GN) is not supported, as the prebuilt dependencies are not instrumented
  for MSan.

1. Add `"checkout_mesa": True` to `custom_vars` in your `.gclient` file
   (this is disabled by default, including in
   `scripts/standalone-maximal.gclient`) and sync dependencies:

   ```python
   solutions = [
     {
       ...
       "custom_vars": {
         ...
         "checkout_mesa": True,
       },
     },
   ]
   ```

   ```bash
   gclient sync
   ```

2. Enable the Mesa and Vulkan fuzzer build flags in `args.gn` in addition to the
   base fuzzer flags above (plus `tint_build_ir_binary = true` if building
   `tint_ir_mesa_fuzzer`):

   Define `tint_build_mesa = true` and `tint_build_fuzzer_vulkan_support = true`
   in `args.gn` (`tint_build_fuzzer_vulkan_support` defaults to
   `tint_build_mesa`, but setting both explicitly is required by tools such as
   `tools/run fuzz experiment`).

### Building FuzzTest prototype fuzzers

Tint includes experimental [FuzzTest](https://github.com/google/fuzztest)
prototype targets built alongside the existing fuzzer binaries, supporting both
libFuzzer compatibility mode (`use_libfuzzer = true`) and direct Centipede
execution (`use_centipede = true`). These targets are disabled by default and
are not run on ClusterFuzz.

1. Ensure dependencies are synced (for example via `gclient sync`).

2. Enable the FuzzTest prototype build flag in `args.gn` in addition to the base
   fuzzer flags above:

   Define `tint_build_fuzztest = true` alongside `use_libfuzzer = true` or
   `use_centipede = true` in `args.gn`.

3. Build and run the FuzzTest prototype targets (`tint_wgsl_fuzztest`, plus
   `tint_ir_fuzztest` when the IR binary flags above are enabled, and
   `tint_wgsl_mesa_fuzztest` / `tint_ir_mesa_fuzztest` on Linux x64 when Mesa is
   also enabled):

   - `tint_wgsl_fuzztest` mirrors [`tint_wgsl_fuzzer`](#tint_wgsl_fuzzer) and
     exposes two `FUZZ_TEST` targets:
     - `WgslFuzzTest.RawWgsl` (default when `--fuzz` is omitted): mutates
       7-bit ASCII WGSL strings up to 10,000 bytes (using `-dict=` when
       provided) and loads valid raw `.wgsl` seed files from any positional
       corpus directories or `--seed_dir=<dir>`.
     - `WgslFuzzTest.GrammarWgsl`: generates structured WGSL sources directly
       from the checked-in `fuzztest::InWgslGrammar()` grammar domain (does not
       consume raw `.wgsl` seed files).
   - `tint_wgsl_mesa_fuzztest` mirrors `tint_wgsl_mesa_fuzzer` (forcing
     `--filter=tint::spirv::writer::IRFuzzer` against Mesa's Lavapipe Vulkan
     ICD) and exposes `WgslMesaFuzzTest.RawWgsl` (default) and
     `WgslMesaFuzzTest.GrammarWgsl`.
   - `tint_ir_fuzztest` mirrors [`tint_ir_fuzzer`](#tint_ir_fuzzer) (requires
     `tint_build_ir_binary = true` in `args.gn`) and exposes
     `IrFuzzTest.IrModule` (default), using
     `fuzztest::Arbitrary<tint::cmd::fuzz::ir::pb::Root>()` to mutate binary IR
     protobufs via reflection while loading valid raw `.tirb` seed files from
     positional corpus directories or `--seed_dir=<dir>`.
   - `tint_ir_mesa_fuzztest` mirrors `tint_ir_mesa_fuzzer` (forcing
     `--filter=tint::spirv::writer::IRFuzzer` against Mesa's Lavapipe Vulkan
     ICD) and exposes `IrMesaFuzzTest.IrModule` (default).
   - All four executables accept the standard Tint extended CLI flags (`--help`,
     `--filter`, `--concurrent`, `--verbose`, `--dump`, `--dump-ir`, `--dxc`,
     `--vk_icd`, `--disable-ir-validator`, plus `--strip-invalid-identifiers` on
     the IR targets) alongside libFuzzer flags (`-runs=`, `-max_total_time=`,
     `-timeout=`, `-dict=`) and FuzzTest flags.

   ```bash
   # List available fuzz tests in a binary:
   out/Fuzzer/tint_wgsl_fuzztest --list_fuzz_tests=true
   out/Fuzzer/tint_ir_fuzztest --list_fuzz_tests=true

   # Run the default raw WGSL domain (seeded from out/Fuzzer/wgsl_corpus,
   # writing serialized FUZZTESTv1 corpus entries to out/Fuzzer/corpus_out):
   mkdir -p out/Fuzzer/corpus_out
   out/Fuzzer/tint_wgsl_fuzztest out/Fuzzer/corpus_out out/Fuzzer/wgsl_corpus -runs=100

   # Run the grammar-based WGSL domain explicitly:
   out/Fuzzer/tint_wgsl_fuzztest --fuzz=WgslFuzzTest.GrammarWgsl -runs=100

   # Run the IR protobuf domain (seeded from .tirb files in out/Fuzzer/ir_corpus):
   mkdir -p out/Fuzzer/ir_corpus_out
   out/Fuzzer/tint_ir_fuzztest out/Fuzzer/ir_corpus_out out/Fuzzer/ir_corpus -runs=100

   # Run the Mesa Lavapipe FuzzTest targets (Linux x64 with Mesa enabled):
   out/Fuzzer/tint_wgsl_mesa_fuzztest --fuzz=WgslMesaFuzzTest.GrammarWgsl -runs=100
   out/Fuzzer/tint_ir_mesa_fuzztest --seed_dir=out/Fuzzer/ir_corpus -runs=100

   # When built with `use_centipede = true`, run directly with Centipede flags:
   out/Centipede/tint_wgsl_fuzztest --dict=src/tint/cmd/fuzz/wgsl/dictionary.txt --fuzz_for=10s
   out/Centipede/tint_wgsl_fuzztest --fuzz=WgslFuzzTest.GrammarWgsl --fuzz_for=10s
   out/Centipede/tint_ir_fuzztest --fuzz_for=10s
   ```

## Running fuzzers

### Local fuzzing

The [`tint_wgsl_fuzzer`](#tint_wgsl_fuzzer) and
[`tint_ir_fuzzer`](#tint_ir_fuzzer) executables accept the [standard
`libFuzzer` command line
arguments](https://llvm.org/docs/LibFuzzer.html#options) with
[extended command line arguments](#extended-command-line-arguments)
described below.

There's also a helper tool to run the fuzzers locally:

- To run the local fuzzers across the full number of CPU threads
  available on the system, seeded with a corpus based on
  [`test/tint`](../../test/tint), and using the dictionary in
  `src/tint/cmd/fuzz/wgsl/dictionary.txt` run:

  `tools/run fuzz run`

- To check that all the test files, [`test/tint`](../../test/tint) by
  default, pass the fuzzers without crashing and then exit, run:

  `tools/run fuzz check`

  Note: This is run by Dawn's CQ to check that fuzzers aren't
  accidentally broken.

- To run the local fuzzers using a generated corpus of .wgsl files:

  `tools/run fuzz run -inputs out/Fuzzer/wgsl_corpus`

Note: The above commands will run in the default WGSL mode only.  If
you want to run using the IR fuzzer, you need to pass in `--ir` to run
in IR mode.

Examples of IR mode:

```bash
tools/run fuzz run -ir
tools/run fuzz run -ir -inputs out/Fuzzer/ir_corpus
tools/run fuzz check -ir
```

`-ir` mode without any provided inputs will convert the default WGSL
inputs from [`test/tint`](../../test/tint) on-the-fly to .tirb
files. A manually provided input of .tirb files can be provided. There
is currently no facility to detect that an explicit input directory
contains .wgsl files that need converting to .tirb files.

See below for how to generate the corpus locally

### Fuzzing with Centipede

In standalone GN builds, Tint fuzzers can be built and run with
[Centipede](https://github.com/google/fuzztest/tree/main/centipede) instead of
libFuzzer by setting `use_centipede = true` in `args.gn` (instead of
`use_libfuzzer = true`), or by running:

```bash
tools/setup-build gn release fuzz=centipede
```

Standalone Centipede builds embed FuzzTest's built-in Centipede engine directly
into each Tint fuzzer binary (no separate `centipede` binary is required):

```bash
autoninja -C out/Centipede fuzzers
```

The `tools/run fuzz` helper (`run`, `check`, `triage`, and `bisect`)
automatically detects Centipede build directories from `args.gn` and invokes
the fuzzer binaries directly with the appropriate flags:

```bash
tools/run fuzz run -build out/Centipede
tools/run fuzz check -build out/Centipede
```

To fuzz directly with the built-in Centipede engine:

```bash
# WGSL fuzzer:
out/Centipede/tint_wgsl_fuzzer \
  --fuzz=LLVMFuzzer.TestOneInput \
  --stack_limit_kb=0 \
  --llvm_fuzzer_wrapper_corpus_dir=out/Centipede/wgsl_corpus \
  --llvm_fuzzer_wrapper_dict_file=src/tint/cmd/fuzz/wgsl/dictionary.txt

# IR fuzzer:
out/Centipede/tint_ir_fuzzer \
  --fuzz=LLVMFuzzer.TestOneInput \
  --stack_limit_kb=0 \
  --llvm_fuzzer_wrapper_corpus_dir=out/Centipede/ir_corpus
```

Tint's custom fuzzer flags (such as `--filter=hlsl` or `--verbose`) can be
passed directly alongside the FuzzTest flags.

To replay individual testcase files directly:

```bash
out/Centipede/tint_wgsl_fuzzer --verbose path/to/testcase.wgsl
```

### Generating fuzzer corpora

Running fuzzers without any inputs is relatively inefficient, since
the fuzzing algorithm has to discover the structure of the input
format via generating random inputs. This can be alleviated by
providing a corpus of examples to start from. The fuzzer will not be
restricted by this initial corpus, since it will mutate and recombine
the examples to find new and interesting inputs.

The helper tool is capable of producing appropriate corpora from test
files via the `generate` subcommand. `generate` requires you to also pass
in `-out`, since otherwise the output would go to an ephemeral tmp
directory and not be useable.

#### tint_wgsl_fuzzer

To generate a corpus based on the default test files from
[`test/tint`](../../test/tint) no additional flags are needed

```bash
tools/run fuzz generate -out out/Fuzzer/wgsl_corpus
```

`-inputs` can be used to provide custom inputs to the tool. It will
use any .wgsl files found in the inputs that don't also include the
string `.expected.` in their name.

```bash
tools/run fuzz generate -inputs my_super_cool_tests/ -out out/Fuzzer/wgsl_corpus
```

`-out` will overwrite existing files that collide with the output file
names, but does not create the output directory or remove its
contents, so that you can merge multiple input sources together via
multiple calls to the tool.

The corpus can be used with the above helper tool via the `-inputs`
flag or may be directly passed into a manual invocation of
`tint_wgsl_fuzzer`.

An example of generating and then using a custom WGSL corpus:

```bash
autoninja -C out/Fuzzer fuzzer_corpus_tools  # Guarantees the fuzzers and another tooling is present
tools/run fuzz generate -inputs my_super_cool_tests/ -out out/Fuzzer/wgsl_corpus

# And then either
out/Fuzzer/tint_wgsl_fuzzer -dict=src/tint/cmd/fuzz/wgsl/dictionary.txt out/Fuzzer/wgsl_corpus

# or

tools/run fuzz run -inputs out/Fuzzer/wgsl_corpus
```

#### tint_ir_fuzzer

IR corpus generation requires the `ir_fuzz_as` binary to be present in
the build directory. This directory is `out/active` by default, but
can be manually specified via `-build`. The GN target
`fuzzer_corpus_tools` can be used to build this binary and any of the
other binaries that the helper tool may need.

The corpus generation process for a IR corpus is the same as above,
except using the `-ir` flag.

The inputs are expected to be .wgsl files like the WGSL generation, but
the output will .tirb files. Similarly to the WGSL mode generation
inputs with `.expected.` will be filtered out.

Generating a corpus based on the default WGSL tests:

```bash
tools/run fuzz generate -ir -out out/Fuzzer/wgsl_corpus
```

Generating a corpus based on custom WGSL files:

```bash
tools/run fuzz generate -ir -input my_super_cool_tests/ -out out/Fuzzer/wgsl_corpus
```

An example of generating and using a custom IR corpus:

```bash
autoninja -C out/Fuzzer fuzzer_corpus_tools  # Guarantees the fuzzers and another tooling is present
tools/run fuzz generate -ir -inputs my_super_cool_tests/ -out out/Fuzzer/ir_corpus

# And then either
out/Fuzzer/tint_ir_fuzzer out/Fuzzer/ir_corpus

# or

tools/run fuzz run -ir -inputs out/Fuzzer/ir_corpus
```

#### Minimizing the corpus

Minimizing a fuzzer corpus is no longer supported as part of the
tooling. It was rarely used, since ClusterFuzz does it automatically,
and added significant complexity to the tooling. If you need to
minimize a corpus manually please consult the libFuzzer documentation
for [details](https://llvm.org/docs/LibFuzzer.html#corpus)

## Writing fuzzers

### Registering a new `tint::Program` fuzzer

1. Create a new source file with a `_fuzz.cc` suffix.
2. `#include "src/tint/cmd/fuzz/wgsl/fuzz.h"`
3. Define a function in a (possibly nested) anonymous namespace with
   one of the signatures:

   - `void MyFuzzer(const tint::Program& program /*, ...additional fuzzed parameters... */) {`
   - `void MyFuzzer(const tint::Program& program, const tint::fuzz::wgsl::Context& context /*, ...additional fuzzed parameters... */) {`

   The optional `context` parameter holds information about the
    `Program` and the environment used to run the fuzzers.

   [Note: Any number of additional fuzzer-populated parameters can be
   appended to the function signature.](#additional-fuzzer-data)

4. Implement your fuzzer function, using `TINT_ICE()` to catch invalid
   state. Return early if the fuzzer cannot handle the input.
5. At the bottom of the file, in the global namespace, register the
   fuzzer with: `TINT_WGSL_PROGRAM_FUZZER(MyFuzzer);`
6. Use `tools/run gen build` to generate the build files for this new
   fuzzer.

Example:

```c++
#include "src/tint/cmd/fuzz/wgsl/fuzz.h"

namespace tint::my_namespace {
namespace {

bool CanRun(const tint::Program& program) {
    if (program.AST().HasOverrides()) {
        return false;  // Overrides are not supported.
    }
    return true;
}

void MyWGSLFuzzer(const tint::Program& program, bool a_fuzzer_provided_value) {
    if (!CanRun(program)) {
        return;
    }

    // Check something with program.
}

}  // namespace
}  // namespace tint::my_namespace

TINT_WGSL_PROGRAM_FUZZER(tint::my_namespace::MyWGSLFuzzer);
```

### Registering a new `tint::core::ir::Module` fuzzer

1. Create a new source file with a `_fuzz.cc` suffix.
2. `#include "src/tint/cmd/fuzz/ir/fuzz.h"`
3. Define a function in a (possibly nested) anonymous namespace with
   the signature:

   - `void MyFuzzer(core::ir::Module& module /*, ...additional fuzzed parameters... */) {`

   [Note: Any number of additional fuzzer-populated parameters can be
   appended to the function signature.](#additional-fuzzer-data)

4. Implement your fuzzer function, using `TINT_ICE()` to catch invalid
   state. Return early if the fuzzer cannot handle the input.
5. At the bottom of the file, in the global namespace, register the
   fuzzer with: `TINT_IR_MODULE_FUZZER(MyFuzzer);`

  [Note: Often different capabilities need to be enabled before/after
  a fuzzer function runs to ensure validation passes, these can be
  declared using `pre_capabilities` and `post_capabilities` when
  registering the fuzzer ]

6. Use `tools/run gen build` to generate the build files for this new
   fuzzer.

Example:

```c++
#include "src/tint/cmd/fuzz/ir/fuzz.h"

namespace tint::my_namespace {
namespace {

void MyIRFuzzer(core::ir::Module& module) {
    // Do something interesting with module.
}

}  // namespace
}  // namespace tint::my_namespace

TINT_IR_MODULE_FUZZER(tint::my_namespace::MyIRFuzzer);
```

### Additional fuzzer data

WGSL and IR fuzzer functions can also declare any number of additional
parameters, which will be populated with fuzzer provided data. These
additional parameters must come at the end of the signatures described
above, and can be of the following types:

- Any integer, float or bool type.

- Any structure reflected with `TINT_REFLECT`.

  Note: It's recommended to use a `const` reference, for these to
  avoid pass-by-value overheads.

- Any enum reflected with `TINT_REFLECT_ENUM_RANGE`.

## Executable targets

Tint has two fuzzer executable targets:

### `tint_wgsl_fuzzer`

`tint_wgsl_fuzzer` [accepts WGSL textual
input](https://llvm.org/docs/LibFuzzer.html#options) and parses line
comments (`//`) as a base-64 binary encoded data stream for the
[additional fuzzer parameters](additional-fuzzer-data).

The entry point for the fuzzer lives at
[`src/tint/cmd/fuzz/wgsl/main_fuzz.cc`](../../src/tint/cmd/fuzz/wgsl/main_fuzz.cc).

#### Extended command line arguments

On top of the [standard `libFuzzer` command line
arguments](https://llvm.org/docs/LibFuzzer.html#options), the fuzzer
supports the following extended command line arguments:

- `--help`: lists the command line arguments.
- `--filter=<name>`: only runs the fuzzer functions that contain the
  given string in its name.
- `--concurrent`: each of the fuzzer functions will be run on a
  separate, concurrent thread. This potentially offers performance
  improvements, and also tests for concurrent execution.
- `--verbose` : prints verbose information about what the fuzzer is
  doing.
- `--dump` : prints shader source, including input WGSL, and generated
  HLSL, MSL, and GLSL.

#### Behavior

The `tint_wgsl_fuzzer` will do the following:

- Base-64 decode the line comments data from the WGSL source, used to
  populate the [additional fuzzer parameters](additional-fuzzer-data).
- Parse and resolve the WGSL input, and will early-return if there are
  any parser errors.
- Invoke each of the fuzzer functions registered with a call to
  `TINT_WGSL_PROGRAM_FUZZER()`
- Automatically convert the `Program` to an IR module and run the
  function for each function registered with
  `TINT_IR_MODULE_FUZZER()`. Note: The `Program` is converted to an IR
  module for each registered IR fuzzer as the module is mutable.

### `tint_ir_fuzzer`

`tint_ir_fuzzer` accepts binary [protocol
buffer](https://protobuf.dev/) inputs and uses
[`libprotobuf-mutator`](https://github.com/google/libprotobuf-mutator)
for mutating this binary format directly.

The suffix `.tirb` is sometimes used for IR fuzz test case files,
which helps our tooling infer the format. The fuzzer itself does not
generate/depend on this suffix though, instead using the `libFuzzer`
standard prefixes, i.e. `crash-...` and `slow-...`, when needed.

The input protobuf is defined in
[src/tint/utils/protos/ir_fuzz/ir_fuzz.proto](../../src/tint/utils/protos/ir_fuzz/ir_fuzz.proto)
is a composite of two elements, a protobuf
[src/tint/utils/protos/ir/ir.proto](../../src/tint/utils/protos/ir/ir.proto)
that defines the actual IR for the test case, and an opaque binary
blob that includes the [additional fuzzer
parameters](additional-fuzzer-data) akin to `tint_wgsl_fuzzer`.

The entry point for the fuzzer lives at
[`src/tint/cmd/fuzz/ir/main_fuzz.cc`](../../src/tint/cmd/fuzz/ir/main_fuzz.cc).

#### Extended command line arguments

This fuzzer accepts the same set of flags as `tint_wgsl_fuzzer` (both
`libFuzzer` and extended), expect `--dump` which is currently not
supported.

#### Behavior
The `tint_ir_fuzzer` will do the following:

- Decode the binary encoded protobuf into a `Program` for the
  IR module and a binary blob that will be passed into each function
  as options. If the input cannot be decoded due to being invalid or
  containing select constructs that can never occur in real world
  inputs, then the fuzzer will early return.
- Validate that decoded IR module, and will early-return if there are
  any errors.
- For each fuzzer function registered via `TINT_IR_PROGRAM_FUZZER()`,
  make a copy of the IR module, since it is mutable, and then invoke
  the fuzzer function.
- Validate that outputted IR module state, and raise an error if it
  fails, since this indicates a functional issue with a transform or
  the initial validation missed an illegal state.

#### Working with test cases

Since the input test cases for `tint_ir_fuzzer` are in a non-human
readable format, there is additional tooling needed for working with
them.

##### ir_fuzz_dis

For displaying the IR contents of a test case file (i.e. `crash-...`,
or `foo.tirb`), there is a disassembler `ir_fuzz_dis`, which is the
easiest way to dump out the contents of a test case. This disassembler
supports a subset of the Tint CLI for outputting in various formats
and to files, etc.

The disassembler has two significant known limitations though.

First, it does not dump out the binary options blob. This is because
this data is interpreted on a per-fuzzer function basis, so there
isn't a general human readable interpretation of its contents. If you
need to understand how the binary blob is being handled by a fuzzer
you will either need to add logging or use a debugger.

The other known limitation is that this disassembler depends on Tint's
IR printing code, which assumes well formed inputs. Sometimes it will
fail to output anything, or more subtly not output values it did't
expect. For example if an instruction only expects 2 params and there
are actually 3 in the IR, then the disassembler may only print the
first two. The validator should catch these issues and give you useful
warnings, but since it is a WIP itself there may be omissions in its
implementation.

##### protoc

Due to the second limitation on the disassembler, there are times
where you will need to dump the raw contents of the binary protocol
buffer in a textual format. This can be done using the tool `protoc`
which is part of `libprotobuf` and either installed via a system
package or built as part building the fuzzers. A full tutorial on
using protoc is beyond the scope of this document, see [protobuf
docs](https://protobuf.dev/getting-started/cpptutorial/) for more
details, but the basic invocation looks like this:

```bash
out/Fuzzer/protoc --decode tint.cmd.fuzz.ir.pb.Root ./src/tint/utils/protos/ir_fuzz/ir_fuzz.proto < ./input.tirb
```

The important thing to note is the use of `--decode
tint.cmd.fuzz.ir.pb.Root` to decode just the IR portion of the input,
but still needing to supply top-level `ir_fuzz.proto` as the format.

##### ir_fuzz_as

For generating binary test cases a rudimentary assembler,
`ir_fuzz_as`, has been implemented.

It is primarily used for converting the Tint test shaders into a seed
corpus for `tint_ir_fuzzer`, but can be used to convert user supplied
shaders into IR tests cases.

Similar to the disassembler it only operates on the shader/IR portion
of the test case format, and does not support embedding/manipulating
the binary blob portion. (There is currently no roundtrip workflow for
taking a test case binary, unpacking it, modifying it, and repacking
it with original blob, other then manually unpacking and packing
protobufs, which is left as an exercise to the reader).

It also suffers from the same limitation of the disassembler with
regards to not handling malformed inputs particularly well, since it
depends on the general Tint CLI parsing/printing infrastructure.

It is capable of dumping raw text of the IR protobuf that it
generates, which can be useful for understanding how the IR is being
encoded/decoded, since you can take a snippet of valid WGSL and dump
out what the protobuf looks like for it.

## Debugging

To debug a specific registered fuzzer function, one strategy is to add
a `TINT_ICE` call at the top of the function, and then run the fuzzer
with `-filter <name>` to have it only run that specific fuzzer. When
the function is called, the libfuzzer harness will emit a crash file
that can be used as input on subsequent runs. Remove the `TINT_ICE`
and run the fuzzer again using this crash file.

For example, if we wish to debug `tint::msl::writer::IRFuzzer`, we
would first insert a `TINT_ICE` at the top:

```c++
Result<SuccessType> IRFuzzer(core::ir::Module& module,
                             const fuzz::ir::Context& context,
                             Options options) {
    TINT_ICE() << "Crash";
    // Comment out the rest of the body to avoid unreachable code warnings
}
```

Build and run the fuzzer, filtering in this function:

```bash
autoninja -C out/libfuzz tint_wgsl_fuzzer
out/libfuzz/tint_wgsl_fuzzer -filter=tint::msl::writer::IRFuzzer
```

It can take a little while before libfuzzer generates a valid input
WGSL, but eventually it will call into the function and crash on the
ICE:

```
...
#71607  NEW    cov: 3633 ft: 8316 corp: 1045/8248b lim: 25 exec/s: 2469 rss: 158Mb L: 8/25 MS: 2 ShuffleBytes-PersAutoDict- DE: "true"-
#71669  NEW    cov: 3633 ft: 8317 corp: 1046/8266b lim: 25 exec/s: 2471 rss: 158Mb L: 18/25 MS: 2 CMP-ChangeByte- DE: "if"-
#71697  REDUCE cov: 3633 ft: 8317 corp: 1046/8264b lim: 25 exec/s: 2472 rss: 158Mb L: 6/25 MS: 3 PersAutoDict-ChangeBit-EraseBytes- DE: "\001\002"-
ICE while running fuzzer: 'tint::msl::writer::IRFuzzer'
..\..\src\tint\lang\msl\writer\writer_fuzz.cc:63 internal compiler error: Crash
==25204== ERROR: libFuzzer: deadly signal
NOTE: libFuzzer has rudimentary signal handlers.
      Combine libFuzzer with AddressSanitizer or similar for better crash reports.
SUMMARY: libFuzzer: deadly signal
MS: 1 PersAutoDict- DE: "or"-; base unit: b34d87c378ebbbfbfd475303dcc75d1d1b2a7c7a
0x2f,0x2f,0x33,0x33,0x33,0x33,0x6f,0x72,0x33,0x33,0x33,0x33,0x33,0x33,0x33,0x33,0x33,0x33,0x2a,0x2a,0x30,0x32,
//3333or3333333333**02
artifact_prefix='./'; Test unit written to ./crash-21563a85afd5322d9e17c1c43fd3d4029778d6e7
Base64: Ly8zMzMzb3IzMzMzMzMzMzMzKiowMg==
```

Note that the second to last line specifies that the input test was
written to a file. Now we can remove the `TINT_ICE` and run the fuzzer
with just this file as input:

```bash
out/libfuzz/tint_wgsl_fuzzer ./crash-21563a85afd5322d9e17c1c43fd3d4029778d6e7
```

## Profiling

It is possible to profile the fuzzers using callgrind from
[valgrind](https://valgrind.org/). Profiling reports from callgrind
can be processed using `callgrind_annotate` to get human readable text
or visualized using
[KCachegrind](https://kcachegrind.github.io/html/Home.html).

**Note:** `callgrind` is not a sampling profiler (e.g. `perf`), which
means it traces all the calls during the run which produces more
complete data about the execution, but at the cost of causing a
significant (i.e. orders of magnitude) performance hit. If you are
looking for a fast, approximate profiling tool I would recommend
looking at using `perf`.

### Prerequisites
#### System

You will need to have valgrind (and optionally KCachegrind) installed
on your machine. For APT based machines this looks like:

```bash
sudo apt get valgrind

# Optionally for visualization
sudo apt get kcachegrind
```

**Note:** If you are not running KDE or another QT based DE,
installing KCachegrind will likely pull in a bunch of framework
dependencies. Alternatives include: QCachegrind which is a lighter
weight version of KCachegrind, and
[gprof2dot](https://github.com/jrfonseca/gprof2dot) which supports
outputting a variety of profiling formats to Graphviz dot files

#### Build Configuration

Because profiling requires symbol information and is going to be doing
a bunch of call interception, there are some build flags that must be
enabled and some that must be disabled in your `args.gn`

```gn
# If not enabled, profiling will still run, the trace will just be
# empty
is_debug = true

# Technically will run with sanitizers on, but execution will likely
# halt early due to the sanitizers triggering on the profiling
# hooks. These flags are off by default in args.gn, but if you are
# working with fuzzers regularly, you may have them enabled for your
# specific build
is_asan = false
is_msan = false
is_<any other san> = false

```

### Example Workflow

The steps for profiling a hypothetical WGSL fuzzer test case that is
causing timeouts.

After doing whatever other triage I normally would do and determining
that this is a performance bottleneck problem that requires
profiling. The first step will be to actually generate the profiling
trace.

```bash
valgrind \
    --tool=callgrind \
    --trace-children=yes \
    --dump-instr=yes \
    --collect-jumps=yes \
    out/gn-callgrind/tint_wgsl_fuzzer triage/really_slow.wgsl
```

* `--trace-children=yes` is required for valgrind to follow flow
across forks. Without this you will just get a trace of the libfuzzer
framework
* `--dump-instr=yes` and `--collect-jumps=yes` are needed to generate
proper data attributing time up to parents. Without these flags each
function call will be only assessed the time actually spent in the
function's code and not include the time of anything it calls into.

**Note:** This profiling can be very slow, this is a start executing
and go get a snack type of task.

After the profiling is done, I manually process the output, since the
paths to files in report will be relative to the binary location, i.e
`out/gn-callgrind`, so will include a leading `../../`. The original
output file will be something like `callgrind.out.<pid>` where <pid>
is the process id for the specific invocation.

```bash
sed -i 's#\./\.\./\.\./#./#g' callgrind.out.<pid> > callgrind.out.fixed.<pid>
```

And then to visualize and start inspecting the trace

```bash
kcachegrind callgrind.out.fixed.<pid>
```

As mentioned you can use `callgrind_annotate`, which is installed as
part of valgrind, to pull out information like the N most expensive
functions. The man page for `callgrind_annotate` is relatively brief,
so I would suggest using your favourite search engine to find examples
of specific usages.
