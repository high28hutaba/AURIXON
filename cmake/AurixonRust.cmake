find_program(AURIXON_CARGO cargo REQUIRED)

set(aurixon_rust_crate "${PROJECT_SOURCE_DIR}/rust/dsp")
set(aurixon_rust_target_dir "${CMAKE_BINARY_DIR}/rust")
set(aurixon_rust_inputs
    "${aurixon_rust_crate}/Cargo.toml"
    "${aurixon_rust_crate}/Cargo.lock"
    "${aurixon_rust_crate}/src/lib.rs"
    "${aurixon_rust_crate}/src/color.rs"
    "${aurixon_rust_crate}/src/fft.rs"
    "${aurixon_rust_crate}/src/host_value.rs"
    "${aurixon_rust_crate}/src/host_process.rs"
    "${aurixon_rust_crate}/src/midi.rs"
    "${aurixon_rust_crate}/src/notes.rs"
    "${aurixon_rust_crate}/src/oscillator.rs"
    "${aurixon_rust_crate}/src/oscillator/controls.rs"
    "${aurixon_rust_crate}/src/oscillator/sse.rs"
    "${aurixon_rust_crate}/src/oscillator/spectral.rs"
    "${aurixon_rust_crate}/src/rack.rs"
    "${aurixon_rust_crate}/src/sampler.rs"
    "${aurixon_rust_crate}/src/sampler/buffers.rs"
    "${aurixon_rust_crate}/src/spectrum_display.rs"
    "${aurixon_rust_crate}/src/tone.rs"
    "${aurixon_rust_crate}/src/allpass.rs"
    "${aurixon_rust_crate}/src/starin.rs"
    "${aurixon_rust_crate}/src/ui_layout.rs"
    "${PROJECT_SOURCE_DIR}/rust-toolchain.toml")

function(aurixon_add_rust_archive out rust_target)
    set(archive "${aurixon_rust_target_dir}/${rust_target}/release/libaurixon_dsp.a")
    add_custom_command(
        OUTPUT "${archive}"
        COMMAND "${AURIXON_CARGO}" build --release --locked
            --manifest-path "${aurixon_rust_crate}/Cargo.toml"
            --target-dir "${aurixon_rust_target_dir}" --target "${rust_target}"
        DEPENDS ${aurixon_rust_inputs}
        WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
        COMMENT "Building Rust audio DSP for ${rust_target}"
        VERBATIM)
    set(${out} "${archive}" PARENT_SCOPE)
endfunction()

if(APPLE AND CMAKE_OSX_ARCHITECTURES)
    set(aurixon_architectures ${CMAKE_OSX_ARCHITECTURES})
else()
    set(aurixon_architectures "${CMAKE_SYSTEM_PROCESSOR}")
endif()

set(aurixon_rust_archives)
foreach(arch IN LISTS aurixon_architectures)
    string(TOLOWER "${arch}" arch)
    if(arch MATCHES "^(aarch64|arm64)$")
        set(rust_arch aarch64)
    elseif(arch MATCHES "^(x86_64|amd64)$")
        set(rust_arch x86_64)
    else()
        message(FATAL_ERROR "Unsupported Rust DSP architecture: ${arch}")
    endif()
    if(APPLE)
        set(rust_target "${rust_arch}-apple-darwin")
    else()
        set(rust_target "${rust_arch}-unknown-linux-gnu")
    endif()
    aurixon_add_rust_archive(rust_archive "${rust_target}")
    list(APPEND aurixon_rust_archives "${rust_archive}")
endforeach()

list(LENGTH aurixon_rust_archives aurixon_rust_archive_count)
if(aurixon_rust_archive_count GREATER 1)
    find_program(AURIXON_LIPO lipo REQUIRED)
    set(aurixon_rust_archive "${aurixon_rust_target_dir}/libaurixon_dsp_universal.a")
    add_custom_command(
        OUTPUT "${aurixon_rust_archive}"
        COMMAND "${AURIXON_LIPO}" -create ${aurixon_rust_archives} -output "${aurixon_rust_archive}"
        DEPENDS ${aurixon_rust_archives}
        VERBATIM)
else()
    list(GET aurixon_rust_archives 0 aurixon_rust_archive)
endif()

add_custom_target(aurixon_rust_build DEPENDS "${aurixon_rust_archive}")
add_library(aurixon_rust STATIC IMPORTED GLOBAL)
set_target_properties(aurixon_rust PROPERTIES IMPORTED_LOCATION "${aurixon_rust_archive}")
add_dependencies(aurixon_rust aurixon_rust_build)
if(NOT APPLE)
    target_link_libraries(aurixon_rust INTERFACE m rt util ${CMAKE_DL_LIBS})
endif()
