# Build for Windows

Install the Rust toolchain specified in `rust-toolchain.toml` with the `x86_64-pc-windows-msvc` target and make Cargo available on PATH. MSBuild builds and links the Rust DSP library through `Directory.Build.targets`.

Build the x64 Release configuration in **plugin/builds/vs17/Vial.sln** with the MSVC v145 toolset and a Windows SDK. Build Vial_SharedCode, Vial_VST3, and Vial_StandalonePlugin in that order. When building with MSBuild, pass **/p:PlatformToolset=v145** and **/p:PostBuildEventUseInBuild=false**. Disabling the post-build event leaves the build output in the project directory.

The build outputs are **x64/Release/VST3/AURIXON.vst3** and **x64/Release/Standalone Plugin/AURIXON.exe** under the project directory.

From an x64 Visual Studio developer command prompt, run **installer/build.cmd**. The default build signs the release with the publisher certificate provisioned on the build machine. Run **set AURIXON_SKIP_SIGNING=1** first to create an unsigned local build from the same source. The updater accepts signed releases from the configured publisher.

The Windows installer source contains the installer, payload packer, icons, and assets used in the release. Official installers add the included self-signed publisher certificate to Windows. The private signing key is kept by the publisher.

Factory assets are versioned under `factory`. After editing them, run `python installer/factory_manifest.py` and commit the regenerated inventory with the assets. The installer fetches the library separately. Verify the Windows payload with `python tests/windows_setup_payload.py .` after signing the installer. Put the initialization preset in `factory/Init/default.aurixon` to keep it separate from browsable presets in `factory/Presets`.
