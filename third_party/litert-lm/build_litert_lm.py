#!/usr/bin/env vpython3
# Copyright 2026 The Dawn & Tint Authors
#
# Redistribution and use in source and binary forms, with or without
# modification, are permitted provided that the following conditions are met:
#
# 1. Redistributions of source code must retain the above copyright notice, this
#    list of conditions and the following disclaimer.
#
# 2. Redistributions in binary form must reproduce the above copyright notice,
#    this list of conditions and the following disclaimer in the documentation
#    and/or other materials provided with the distribution.
#
# 3. Neither the name of the copyright holder nor the names of its
#    contributors may be used to endorse or promote products derived from
#    this software without specific prior written permission.
#
# THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
# AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
# IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
# DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
# FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
# DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
# SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
# CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
# OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
# OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
"""Invokes the hermetic Bazelisk binary to build LiteRT-LM and copy the output
binary to GN's output directory."""

import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

# Add the project root to sys.path to allow package imports from tools.python.
_SCRIPT_DIR = Path(__file__).resolve().parent
_PROJECT_ROOT = _SCRIPT_DIR.parent.parent
if str(_PROJECT_ROOT) not in sys.path:
    sys.path.append(str(_PROJECT_ROOT))

from tools.python import cipd_deps

BAZEL_TARGET = '//runtime/engine:litert_lm_advanced_main'
BAZEL_BIN_SUBPATH = 'runtime/engine/litert_lm_advanced_main'


def get_platform_name():
    cipd_os = cipd_deps.get_cipd_compatible_current_os()
    cipd_arch = cipd_deps.get_cipd_compatible_current_arch()

    plat_os = 'macos' if cipd_os == 'mac' else cipd_os
    arch = 'x86_64' if cipd_arch == 'amd64' else cipd_arch

    return f"{plat_os}_{arch}"


def make_bazel_vc_dir(toolchain, vc_dir):
    """Creates a stand-in `VC` directory for Bazel's MSVC autodetection.

    Bazel probes the compiler environment by running
    `VC\\Auxiliary\\Build\\vcvarsall.bat`, which the hermetic toolchain does not
    ship.

    TODO(crbug.com/563366606): Remove if toolchain package starts shipping
    vcvarsall.bat, then BAZEL_VC can point at the toolchain's VC directory.
    """
    win_sdk = Path(toolchain['win_sdk'])

    # Bazel expects to find cl.exe and friends under `Tools/MSVC/<version>`.
    tools_dir = vc_dir / 'Tools'
    (vc_dir / 'Auxiliary' / 'Build').mkdir(parents=True, exist_ok=True)
    tools_dir.unlink(missing_ok=True)
    tools_dir.symlink_to(Path(toolchain['path']) / 'VC' / 'Tools',
                         target_is_directory=True)

    # Bazel invokes this as `vcvarsall.bat amd64 [sdk_version] [-vcvars_ver=..]`.
    # The version arguments are ignored because the toolchain only contains one
    # SDK and one toolset. SetEnv.cmd sets INCLUDE, LIB and PATH, but not the
    # WINDOWSSDKDIR that Bazel also reads back.
    (vc_dir / 'Auxiliary' / 'Build' / 'vcvarsall.bat').write_text(
        '@echo off\r\n'
        f'call "{win_sdk}\\bin\\SetEnv.cmd" /x64\r\n'
        f'set "WINDOWSSDKDIR={win_sdk}"\r\n')

    return vc_dir


def configure_windows_toolchain_env(env, project_root, out_dir):
    """Points Bazel at Dawn's hermetic Visual Studio toolchain.

    On the bots Visual Studio is not installed machine-wide; gclient unpacks it
    via depot_tools and records its location in build/win_toolchain.json. Bazel
    cannot find it on its own, and `bazel.exe` itself fails to start without the
    MSVC runtime DLLs on PATH.
    """
    # `bazel.exe` dynamically links MSVCP140.dll and VCRUNTIME140*.dll. GN
    # copies those into the build directory, so make them resolvable.
    path_entries = [str(out_dir)]

    toolchain_json = project_root / 'build' / 'win_toolchain.json'
    if toolchain_json.exists():
        toolchain = json.loads(toolchain_json.read_text())
        path_entries += toolchain['runtime_dirs']
        # Bazel's cc_configure reads these to locate cl.exe and the SDK.
        env['BAZEL_VC'] = str(
            make_bazel_vc_dir(toolchain, out_dir / 'bazel_vc'))
        env['WINDOWSSDKDIR'] = toolchain['win_sdk']

    # rules_python needs python.exe in the path.
    path_entries.append(str(Path(sys.executable).parent))

    env['PATH'] = os.pathsep.join(path_entries + [env.get('PATH', '')])


def main():
    if len(sys.argv) < 2:
        print("Error: Missing output path argument.", file=sys.stderr)
        print("Usage: build_litert_lm.py <output_path>", file=sys.stderr)
        sys.exit(1)

    dest_path = Path(sys.argv[1]).resolve()

    script_dir = Path(__file__).resolve().parent
    project_root = script_dir.parent.parent
    litert_lm_dir = script_dir / 'src'
    platform_name = get_platform_name()
    prebuilt_cipd_dir = script_dir / 'data' / 'prebuilt' / platform_name

    # LiteRT-LM is a submodule and also relies on a CIPD-unpacked prebuilts
    # package. Verify both are checked out. Since git creates an empty directory
    # or git link for submodules, check for a sentinel file (WORKSPACE) to
    # verify the source is actually present.
    is_checked_out = (litert_lm_dir /
                      'WORKSPACE').exists() and prebuilt_cipd_dir.exists()

    if not is_checked_out:
        print("Error: LiteRT-LM dependencies not found.", file=sys.stderr)
        print(
            "Please add the following to your .gclient file under 'custom_vars':",
            file=sys.stderr)
        print('    "checkout_litert_lm": True,', file=sys.stderr)
        print("And then run `gclient sync` to download the dependencies.",
              file=sys.stderr)
        sys.exit(1)

    bazelisk_path = project_root / 'tools' / 'bazelisk' / 'bazelisk'
    prebuilt_src_dir = litert_lm_dir / 'prebuilt'
    backup_dir = litert_lm_dir / 'prebuilt_backup'

    # Back up the original Git LFS smudge prebuilt directory.
    if prebuilt_src_dir.is_symlink():
        prebuilt_src_dir.unlink()
    elif prebuilt_src_dir.exists():
        shutil.move(prebuilt_src_dir, backup_dir)

    # Set once the Bazel server may have been started and needs shutting down.
    bazel_shutdown_cmd = None

    try:
        # Symlink the CIPD-unpacked prebuilts and libwebgpu directly so Bazel
        # can resolve targets.
        platform_name = get_platform_name()

        # Determine Dawn monolithic library name for current platform.
        if platform_name.startswith('macos'):
            dawn_lib_name = 'libwebgpu_dawn.dylib'
        elif platform_name.startswith('windows'):
            dawn_lib_name = 'webgpu_dawn.dll'
        else:
            dawn_lib_name = 'libwebgpu_dawn.so'

        # Find the locally compiled Dawn library in the active GN build
        # directory.
        local_dawn_lib = dest_path.parent / dawn_lib_name
        if not local_dawn_lib.exists():
            print(
                f"Error: Local Dawn library (libwebgpu_dawn) not found in GN output directory: {local_dawn_lib}",
                file=sys.stderr)
            sys.exit(1)

        print("Symlinking prebuilt binaries to LiteRT-LM workspace...")
        prebuilt_src_dir.mkdir()
        platform_dir = prebuilt_cipd_dir
        if not platform_dir.exists():
            print(
                f"Error: Prebuilt shared library dependencies not found in: {platform_dir}",
                file=sys.stderr)
            sys.exit(1)

        platform_dest = prebuilt_src_dir / platform_name
        platform_dest.mkdir()

        # Link all prebuilts from CIPD.
        for f in platform_dir.iterdir():
            if f.is_file():
                (platform_dest / f.name).symlink_to(f)

        # Link the local Dawn library into the platform directory.
        dest_dawn_path = platform_dest / dawn_lib_name
        dest_dawn_path.symlink_to(local_dawn_lib)

        # Isolate Bazel caches per GN output directory. On Windows, use a short
        # path under `<drive>:\_b\<hash>` to stay under MSVC's MAX_PATH limit.
        bazel_output_base = None
        if platform_name.startswith('windows'):
            bazel_user_root = Path(dest_path.anchor) / '_b'
            out_dir_hash = hashlib.sha256(
                str(dest_path.parent).lower().encode()).hexdigest()[:8]
            bazel_output_base = bazel_user_root / out_dir_hash
        else:
            bazel_user_root = dest_path.parent / '.bazel_root'

        # Startup options select the Bazel server, so the build and shutdown
        # commands must share them.
        bazel_startup_cmd = [
            str(bazelisk_path),
            f"--output_user_root={bazel_user_root}",
        ]
        if bazel_output_base is not None:
            bazel_startup_cmd.append(f"--output_base={bazel_output_base}")

        # Compile the target using Bazelisk inside LiteRT-LM's standalone
        # workspace.
        print(f"Building Bazel target: {BAZEL_TARGET}...")
        build_cmd = bazel_startup_cmd + [
            'build',
            '--noexperimental_guard_against_concurrent_changes',
            '--nowatchfs',
            '--keep_going',
            '--compilation_mode=opt',
            f'--repo_env=LITERT_DAWN_SRC_DIR={project_root}',
            BAZEL_TARGET,
        ]

        env = dict(os.environ)

        if platform_name.startswith('macos'):
            dev_dir = subprocess.check_output(['xcode-select', '-print-path'],
                                              text=True).strip()

            # Register CIPD Xcode with LaunchServices so Bazel's xcode-locator can find it.
            xcode_app = Path(dev_dir).parent.parent
            if xcode_app.suffix == '.app':
                lsregister = Path(
                    '/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister'
                )
                if lsregister.exists():
                    subprocess.run([str(lsregister), '-f',
                                    str(xcode_app)],
                                   check=False)

            # Query active SDK version so Bazel does not fall back to legacy 10.11.
            sdk_version = subprocess.check_output(
                ['xcrun', '--sdk', 'macosx', '--show-sdk-version'],
                text=True).strip()

            build_cmd.extend([
                '--repo_env=BAZEL_ALLOW_NON_APPLICATIONS_XCODE=1',
                f'--repo_env=DEVELOPER_DIR={dev_dir}',
                f'--macos_sdk_version={sdk_version}',
            ])

            if platform_name == 'macos_arm64':
                build_cmd.append('--config=macos_arm64')

        if platform_name.startswith('windows'):
            configure_windows_toolchain_env(env, project_root,
                                            dest_path.parent)

            # On the bots Git bash comes from CIPD, so point Bazel at whichever
            # one is on PATH, overriding LiteRT-LM's .bazelrc hardcoded path.
            bash_path = shutil.which('bash', path=env['PATH'])
            if bash_path:
                build_cmd.append(f'--shell_executable={bash_path}')

            # Bazel runs build-time tools (`[for tool]`) with an empty PATH, and
            # the bots do not have vcruntime140.dll in C:\Windows\System32. Link
            # host C++ and Rust tools against the static CRT so they do not
            # depend on it.
            build_cmd.extend([
                '--host_features=static_link_msvcrt',
                '--@rules_rust//rust/settings:extra_exec_rustc_flag=-Ctarget-feature=+crt-static',
            ])

            if platform_name == 'windows_x86_64':
                build_cmd.append('--config=windows_x86_64')

        # Prepend the hermetic LLVM toolchain bin directory to PATH and set CC/CXX.
        # Windows uses the MSVC toolchain configured above instead.
        llvm_bin_dir = project_root / 'third_party' / 'llvm-build' / 'Release+Asserts' / 'bin'
        if llvm_bin_dir.exists() and not platform_name.startswith('windows'):
            env['PATH'] = f"{llvm_bin_dir}:{env.get('PATH', '')}"

            # Explicitly set CC and CXX to the hermetic compilers so Bazel's
            # cc_configure selects them.
            env['CC'] = str(llvm_bin_dir / 'clang')
            env['CXX'] = str(llvm_bin_dir / 'clang++')

            # Highway 1.3.0 targets the `evex512` feature for its AVX-512
            # targets, which was removed in Clang 22, so those targets fail to
            # compile with the hermetic Clang. Disable them. This can be
            # removed once LiteRT-LM depends on Highway 1.4.0 or later.
            build_cmd.append(
                '--copt=-DHWY_DISABLED_TARGETS=(HWY_AVX3|HWY_AVX3_DL|'
                'HWY_AVX3_ZEN4|HWY_AVX3_SPR|HWY_AVX10_2)')

        # On Windows, a Bazel server left running after the build keeps open
        # handles in its working directory (the LiteRT-LM checkout) and in
        # TMP. That blocks Swarming from deleting the task directory, which
        # hard fails the task, and blocks gclient from updating the
        # submodule locally. Shut it down, and let the next build pay the
        # server startup cost.
        if platform_name.startswith('windows'):
            bazel_shutdown_cmd = bazel_startup_cmd + ['shutdown']

        # `executable` is required because Bazelisk has no `.exe` suffix on Windows.
        proc = subprocess.run(build_cmd,
                              cwd=litert_lm_dir,
                              env=env,
                              executable=str(bazelisk_path))
        if proc.returncode != 0:
            print("Error: Bazel build failed.", file=sys.stderr)
            sys.exit(proc.returncode)

    finally:
        if bazel_shutdown_cmd:
            print("Shutting down Bazel server...")
            subprocess.run(bazel_shutdown_cmd,
                           cwd=litert_lm_dir,
                           env=env,
                           executable=str(bazelisk_path),
                           check=False)

        # Restore the original Git-tracked prebuilt directory regardless of
        # success or failure. This keeps the Git tree clean for gclient sync.
        print("Restoring original Git-tracked prebuilt directory...")
        if prebuilt_src_dir.is_symlink():
            prebuilt_src_dir.unlink()
        elif prebuilt_src_dir.exists():
            shutil.rmtree(prebuilt_src_dir)
        if backup_dir.exists():
            shutil.move(backup_dir, prebuilt_src_dir)

    # Locate and copy the compiled binary into the GN target directory.
    compiled_path = litert_lm_dir / 'bazel-bin' / BAZEL_BIN_SUBPATH
    if platform_name.startswith('windows'):
        compiled_path = compiled_path.with_suffix('.exe')
    if not compiled_path.exists():
        print(
            f"Error: Compiled binary not found at expected path: {compiled_path}",
            file=sys.stderr)
        sys.exit(1)

    print(f"Copying compiled binary to: {dest_path}")
    shutil.copy2(compiled_path, dest_path)
    dest_path.chmod(0o755)

    # Copy other prebuilt LiteRT dependencies to the build output directory for
    # running.
    target_prebuilt_dir = prebuilt_cipd_dir
    if target_prebuilt_dir.exists():
        for f in target_prebuilt_dir.iterdir():
            if f.is_file():
                dest_file = dest_path.parent / f.name
                shutil.copy2(f, dest_file)
                dest_file.chmod(0o755)
    print("Build and copy successful.")


if __name__ == '__main__':
    main()
