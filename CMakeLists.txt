cmake_minimum_required(VERSION 3.20)
project(ArkeyanLauncher LANGUAGES C CXX)
if(WIN32)
    enable_language(RC) # the exe's icon, manifest and version (resources/windows/arkeyan-launcher.rc.in)
endif()
set(LAUNCHER_VERSION "0.10.3" CACHE STRING "Version shown in the app bundle")
# SKYLAUNCHER_VERSION is the name before 0.6.0: still accepted.
if(SKYLAUNCHER_VERSION)
    set(LAUNCHER_VERSION "${SKYLAUNCHER_VERSION}")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Bounds checks in the standard library (operator[], front, back...): a wrong index stops the launcher at once instead of
# reading another object's memory (issue #45). The fast modes cost almost nothing. MSVC's STL has no such mode here.
if(NOT MSVC)
    add_compile_definitions(_LIBCPP_HARDENING_MODE=_LIBCPP_HARDENING_MODE_FAST _GLIBCXX_ASSERTIONS)
endif()
# Sanitizers for the tests, never for a release build: address (ON too) adds UndefinedBehaviorSanitizer, for
# out-of-bounds reads, use after free, overflows (the sanitizers job of tools/ci/run.sh); thread finds data races
# between the install, update and download threads (the tsan job).
set(ARKEYAN_SANITIZE OFF CACHE STRING "Sanitizer for the tests: address, thread or OFF")
if(SKY_SANITIZE) # the name before 0.10.0: still accepted
    set(ARKEYAN_SANITIZE address)
endif()
if(ARKEYAN_SANITIZE STREQUAL "thread" AND NOT MSVC)
    add_compile_options(-fsanitize=thread -fno-omit-frame-pointer)
    add_link_options(-fsanitize=thread)
elseif(ARKEYAN_SANITIZE AND NOT MSVC)
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
    add_link_options(-fsanitize=address,undefined)
    # miniz (lib/, not ours) relies on behaviour UBSan reports by design (unaligned loads for speed, zero-byte copies
    # from a null pointer): it keeps AddressSanitizer only, left as it is upstream.
    set_source_files_properties(lib/miniz/miniz.c PROPERTIES COMPILE_OPTIONS -fno-sanitize=undefined)
endif()
set(BUILD_SHARED_LIBS OFF)
if(MINGW)
    add_compile_definitions(_WIN32_WINNT=0x0A00) # Windows 10 APIs (CreateFile2), as MSVC's SDK headers default to
endif()
if(WIN32)
    add_compile_definitions(NOMINMAX) # windows.h's min/max macros break std::min and std::max
endif()
if(MSVC)
    add_compile_options(/utf-8) # fmt requires it
    add_compile_options(/Brepro) # deterministic COFF object timestamps with clang-cl (the release compiler)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>") # no VC++ runtime to install
endif()

if(NOT EXISTS ${CMAKE_SOURCE_DIR}/lib/SDL/CMakeLists.txt OR NOT EXISTS ${CMAKE_SOURCE_DIR}/lib/XenonRecomp/thirdparty/fmt/CMakeLists.txt
   OR NOT EXISTS ${CMAKE_SOURCE_DIR}/lib/zstd/build/cmake/CMakeLists.txt)
    message(FATAL_ERROR "Submodules missing: run `git submodule update --init --recursive`")
endif()

# Applies `patch` to the submodule in `directory` unless it is already applied.
function(arkeyan_apply_patch directory patch)
    execute_process(COMMAND git apply --reverse --check ${patch}
        WORKING_DIRECTORY ${directory} RESULT_VARIABLE already_applied OUTPUT_QUIET ERROR_QUIET)
    if(NOT already_applied EQUAL 0)
        execute_process(COMMAND git apply ${patch} WORKING_DIRECTORY ${directory} RESULT_VARIABLE result)
        if(NOT result EQUAL 0)
            message(FATAL_ERROR "Could not apply ${patch} to ${directory}")
        endif()
    endif()
endfunction()

# XenonUtils (XenonRecomp, MIT) reads the disc's default.xex: some images declare a larger size than their blocks fill.
arkeyan_apply_patch(${CMAKE_SOURCE_DIR}/lib/XenonRecomp ${CMAKE_SOURCE_DIR}/patches/xenonutils.patch)

set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
add_subdirectory(lib/SDL EXCLUDE_FROM_ALL)
# ccache cannot cache a compile that reads a precompiled header (tools/ci); the library is the same without it.
set_target_properties(SDL3-static PROPERTIES DISABLE_PRECOMPILE_HEADERS ON)
# SDL drops libdecor silently when its headers are missing, and GNOME then shows the window with no title bar (#121).
get_directory_property(sdl_wayland DIRECTORY lib/SDL DEFINITION SDL_VIDEO_DRIVER_WAYLAND)
get_directory_property(sdl_libdecor DIRECTORY lib/SDL DEFINITION HAVE_WAYLAND_LIBDECOR)
if(sdl_wayland AND SDL_WAYLAND_LIBDECOR AND NOT sdl_libdecor)
    message(FATAL_ERROR "SDL has Wayland but not libdecor: install libdecor-0-dev (or pass -DSDL_WAYLAND_LIBDECOR=OFF)")
endif()
# The same for its Linux sound drivers: the menu themes are then silent (#829).
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    foreach(driver PULSEAUDIO ALSA PIPEWIRE)
        get_directory_property(sdl_audio_driver DIRECTORY lib/SDL DEFINITION SDL_AUDIO_DRIVER_${driver})
        if(SDL_${driver} AND NOT sdl_audio_driver)
            message(FATAL_ERROR "SDL has no ${driver} sound driver: install libasound2-dev, libpulse-dev and libpipewire-0.3-dev (or pass -DSDL_${driver}=OFF)")
        endif()
    endforeach()
endif()

# Only the XEX and XDBF readers of XenonUtils: its disassembler (GNU binutils, GPL) is not built or linked.
set(XENON_ROOT ${CMAKE_SOURCE_DIR}/lib/XenonRecomp)
add_subdirectory(${XENON_ROOT}/thirdparty/fmt EXCLUDE_FROM_ALL)
if(MINGW)
    # fmt's format.h calls malloc/free without including <cstdlib>, which libc++ does not pull in on mingw.
    target_compile_options(fmt PUBLIC "$<$<COMPILE_LANGUAGE:CXX>:SHELL:-include cstdlib>")
endif()
add_library(XenonXex STATIC
    ${XENON_ROOT}/XenonUtils/xex.cpp
    ${XENON_ROOT}/XenonUtils/image.cpp
    ${XENON_ROOT}/XenonUtils/xdbf_wrapper.cpp
    ${XENON_ROOT}/XenonUtils/xex_patcher.cpp
    ${XENON_ROOT}/XenonUtils/memory_mapped_file.cpp
    ${XENON_ROOT}/thirdparty/libmspack/libmspack/mspack/lzxd.c
    ${XENON_ROOT}/thirdparty/tiny-AES-c/aes.c)
target_include_directories(XenonXex PUBLIC ${XENON_ROOT}/XenonUtils ${XENON_ROOT}/thirdparty/simde
    PRIVATE ${XENON_ROOT}/thirdparty/libmspack/libmspack/mspack ${XENON_ROOT}/thirdparty/tiny-AES-c ${XENON_ROOT}/thirdparty/TinySHA1)
target_compile_definitions(XenonXex PRIVATE NOMINMAX)
target_link_libraries(XenonXex PUBLIC fmt::fmt)

# The fonts are also built into the executable, so a lone executable works (Windows .exe).
add_custom_command(OUTPUT ${CMAKE_BINARY_DIR}/embedded_fonts.cpp
    COMMAND ${CMAKE_COMMAND} -DOUTFIT=${CMAKE_SOURCE_DIR}/resources/fonts/Outfit-Regular.ttf -DOUTFIT_BOLD=${CMAKE_SOURCE_DIR}/resources/fonts/Outfit-SemiBold.ttf
        -DBUNGEE=${CMAKE_SOURCE_DIR}/resources/fonts/Bungee-Regular.ttf -DLUCIDE=${CMAKE_SOURCE_DIR}/resources/fonts/Lucide.ttf -DICON=${CMAKE_SOURCE_DIR}/resources/icons/arkeyan-launcher-128.png -DOUTPUT=${CMAKE_BINARY_DIR}/embedded_fonts.cpp
        -P ${CMAKE_SOURCE_DIR}/cmake/embed_fonts.cmake
    DEPENDS ${CMAKE_SOURCE_DIR}/cmake/embed_fonts.cmake ${CMAKE_SOURCE_DIR}/resources/fonts/Outfit-Regular.ttf
        ${CMAKE_SOURCE_DIR}/resources/fonts/Outfit-SemiBold.ttf
        ${CMAKE_SOURCE_DIR}/resources/fonts/Bungee-Regular.ttf ${CMAKE_SOURCE_DIR}/resources/fonts/Lucide.ttf
        ${CMAKE_SOURCE_DIR}/resources/icons/arkeyan-launcher-128.png
    COMMENT "Embedding the launcher fonts")

# ArkeyanRuntime's collection library (src/shared/collection, tools/sync_collection.sh) builds its toy catalogue in.
add_custom_command(OUTPUT ${CMAKE_BINARY_DIR}/embedded_catalogue.cpp
    COMMAND ${CMAKE_COMMAND} -DNAME=g_embeddedCatalogue -DINPUT=${CMAKE_SOURCE_DIR}/resources/collection/catalogue.json
        -DOUTPUT=${CMAKE_BINARY_DIR}/embedded_catalogue.cpp -P ${CMAKE_SOURCE_DIR}/cmake/embed_file.cmake
    DEPENDS ${CMAKE_SOURCE_DIR}/cmake/embed_file.cmake ${CMAKE_SOURCE_DIR}/resources/collection/catalogue.json
    COMMENT "Embedding the toy catalogue")
# ...and where each game's pictures are on the disc: resources/games/<id>/art.json (synced too), joined into one array.
file(GLOB LAUNCHER_ART_MANIFESTS CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/resources/games/*/art.json)
list(SORT LAUNCHER_ART_MANIFESTS)
string(REPLACE ";" "|" LAUNCHER_ART_MANIFEST_LIST "${LAUNCHER_ART_MANIFESTS}")
add_custom_command(OUTPUT ${CMAKE_BINARY_DIR}/embedded_art_manifests.cpp
    COMMAND ${CMAKE_COMMAND} "-DINPUTS=${LAUNCHER_ART_MANIFEST_LIST}" -DOUTPUT=${CMAKE_BINARY_DIR}/art_manifests.json
        -P ${CMAKE_SOURCE_DIR}/cmake/join_json.cmake
    COMMAND ${CMAKE_COMMAND} -DNAME=g_embeddedArtManifests -DINPUT=${CMAKE_BINARY_DIR}/art_manifests.json
        -DOUTPUT=${CMAKE_BINARY_DIR}/embedded_art_manifests.cpp -P ${CMAKE_SOURCE_DIR}/cmake/embed_file.cmake
    DEPENDS ${CMAKE_SOURCE_DIR}/cmake/join_json.cmake ${CMAKE_SOURCE_DIR}/cmake/embed_file.cmake ${LAUNCHER_ART_MANIFESTS}
    COMMENT "Embedding the art manifests" VERBATIM)

# The launcher's languages: resources/lang/<code>.txt, one file each (docs/translations.md).
file(GLOB LAUNCHER_LANGUAGES CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/resources/lang/*.txt)
list(SORT LAUNCHER_LANGUAGES)
string(REPLACE ";" "|" LAUNCHER_LANGUAGE_LIST "${LAUNCHER_LANGUAGES}")
add_custom_command(OUTPUT ${CMAKE_BINARY_DIR}/embedded_languages.cpp
    COMMAND ${CMAKE_COMMAND} "-DINPUTS=${LAUNCHER_LANGUAGE_LIST}" -DOUTPUT=${CMAKE_BINARY_DIR}/embedded_languages.cpp
        -P ${CMAKE_SOURCE_DIR}/cmake/embed_languages.cmake
    DEPENDS ${CMAKE_SOURCE_DIR}/cmake/embed_languages.cmake ${LAUNCHER_LANGUAGES}
    COMMENT "Embedding the languages" VERBATIM)

# Dear ImGui (MIT) with its SDL 3 platform and SDL_Renderer backends.
set(IMGUI_ROOT ${CMAKE_SOURCE_DIR}/lib/imgui)
add_library(imgui STATIC ${IMGUI_ROOT}/imgui.cpp ${IMGUI_ROOT}/imgui_draw.cpp ${IMGUI_ROOT}/imgui_tables.cpp
    ${IMGUI_ROOT}/imgui_widgets.cpp ${IMGUI_ROOT}/backends/imgui_impl_sdl3.cpp ${IMGUI_ROOT}/backends/imgui_impl_sdlrenderer3.cpp)
target_include_directories(imgui PUBLIC ${IMGUI_ROOT} ${IMGUI_ROOT}/backends)
target_link_libraries(imgui PUBLIC SDL3::SDL3-static)

# zstd unpacks the groups of a Wii disc's RVZ image (src/shared/disc/rvz.cpp) and a Wii U game's .wua (wua.cpp).
set(ZSTD_BUILD_PROGRAMS OFF CACHE BOOL "" FORCE)
set(ZSTD_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(ZSTD_BUILD_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory(lib/zstd/build/cmake EXCLUDE_FROM_ALL)

# Everything but the window: disc checks, settings, title metadata. Shared by the app and the test.
add_library(ArkeyanLauncherCore STATIC
    src/launcher/launcher.cpp
    src/launcher/launcher_games.cpp
    src/launcher/console_file.cpp
    src/launcher/online/lobby.cpp
    src/launcher/online/chacha20.cpp
    src/launcher/online/lobby_protocol.cpp
    src/launcher/online/net_socket.cpp
    src/launcher/online/room_code.cpp
    src/launcher/online/room_server.cpp
    src/launcher/online/local_addresses.cpp
    src/launcher/online/room_inputs.cpp
    src/launcher/online/session_launch.cpp
    src/launcher/online/udp_stream.cpp
    src/launcher/online/punch.cpp
    src/launcher/online/discovery.cpp
    src/launcher/online/stun.cpp
    src/shared/log_text.cpp
    src/shared/log_verdict.cpp
    src/shared/portmap.cpp
    src/shared/secure_random.cpp
    src/launcher/i18n.cpp
    src/launcher/game_install.cpp
    src/launcher/integrity.cpp
    src/launcher/game_progress.cpp
    src/launcher/game_chests.cpp
    src/launcher/game_music.cpp
    src/launcher/kit_extract.cpp
    src/launcher/ui/launcher_ui.cpp
    src/launcher/ui/test_scripts.cpp
    src/launcher/ui/collection_page.cpp
    src/launcher/ui/profiles_page.cpp
    src/launcher/ui/phone_home.cpp
    src/launcher/ui/chests_page.cpp
    src/launcher/ui/collection_figure.cpp
    src/launcher/ui/collection_add.cpp
    src/launcher/ui/collection_swap.cpp
    src/launcher/ui/collection_toys.cpp
    src/launcher/ui/collection_manage.cpp
    src/launcher/ui/collection_model.cpp
    src/launcher/ui/picture_loader.cpp
    src/launcher/ui/game_look.cpp
    src/launcher/ui/pad_walk.cpp
    src/launcher/ui/pad_input.cpp
    src/launcher/ui/components/core.cpp
    src/launcher/ui/components/buttons.cpp
    src/launcher/ui/components/inputs.cpp
    src/launcher/ui/components/layout.cpp
    src/launcher/ui/components/cards.cpp
    src/launcher/ui/components/feedback.cpp
    src/launcher/ui/components/format.cpp
    src/launcher/ui/components/navigation_model.cpp
    src/launcher/ui/components/navigation.cpp
    src/launcher/ui/gallery.cpp
    src/launcher/ui/achievements_page.cpp
    src/assets/launcher_assets.cpp
    src/shared/figures/figure_catalog.cpp
    src/shared/figures/figure_crypto.cpp
    src/shared/figures/figure_data.cpp
    src/shared/figures/figure_tag.cpp
    src/shared/figures/figure_icons.cpp
    src/shared/collection/achievements.cpp
    src/shared/collection/catalogue.cpp
    src/shared/collection/collection.cpp
    src/shared/collection/datadir.cpp
    src/shared/collection/file_list.cpp
    src/shared/collection/game_data.cpp
    src/shared/collection/icons.cpp
    src/shared/collection/json.cpp
    src/shared/collection/portable_pack.cpp
    src/shared/collection/progress.cpp
    src/shared/collection/chests.cpp
    src/shared/collection/save_backup.cpp
    src/shared/collection/search.cpp
    src/shared/collection/upgrades.cpp
    src/shared/art/alchemy_archive.cpp
    src/shared/art/cafe_texture.cpp
    src/shared/art/disc_languages.cpp
    src/shared/art/etc1.cpp
    src/shared/art/game_art.cpp
    src/shared/art/game_text.cpp
    src/shared/art/lux_images.cpp
    src/shared/art/stfs.cpp
    src/shared/art/xenos_texture.cpp
    src/shared/art/pkz.cpp
    src/shared/art/unity_assets.cpp
    src/shared/wii/gx_texture.cpp
    src/shared/disc/languages.cpp
    src/shared/disc/layer.cpp
    src/shared/disc/rvz.cpp
    src/shared/disc/sha1.cpp
    src/shared/disc/wii_disc.cpp
    src/shared/disc/wiiu_title.cpp
    src/shared/disc/wua.cpp
    src/shared/wiiu/loader/rpx.cpp
    src/shared/wiiu/surface/layout.cpp
    src/shared/wiiu/surface/tiling.cpp
    src/shared/disc/ctr.cpp
    src/shared/stb_impl.cpp
    src/shared/vfs.cpp
    src/shared/platform/platform_file.cpp
    src/shared/platform/platform_process.cpp
    lib/miniz/miniz.c
    ${CMAKE_BINARY_DIR}/embedded_fonts.cpp
    ${CMAKE_BINARY_DIR}/embedded_catalogue.cpp
    ${CMAKE_BINARY_DIR}/embedded_art_manifests.cpp
    ${CMAKE_BINARY_DIR}/embedded_languages.cpp)
# The launcher shell: install progress, game runs and logs, updates, About (kept apart from the list above).
target_sources(ArkeyanLauncherCore PRIVATE
    src/launcher/install_checklist.cpp
    src/launcher/game_run.cpp
    src/launcher/launcher_log.cpp
    src/launcher/portal_probe_text.cpp
    src/launcher/discord_presence.cpp
    src/launcher/discord_images.cpp
    src/launcher/portal_status.cpp
    src/launcher/portal_toys_client.cpp
    src/launcher/profiles.cpp
    src/launcher/game_keys.cpp
    src/launcher/game_settings.cpp
    src/launcher/game_copy.cpp
    src/launcher/disc_check.cpp
    src/launcher/edition_file.cpp
    src/launcher/android_package.cpp
    src/launcher/sha256.cpp
    src/launcher/games_folder.cpp
    src/launcher/portable_export.cpp
    src/launcher/save_transfer.cpp
    src/launcher/shortcut.cpp
    src/launcher/single_instance.cpp
    src/launcher/prepare.cpp
    src/launcher/disc_art.cpp
    src/launcher/shader_prepare.cpp
    src/launcher/uninstall.cpp
    src/launcher/ui/uninstall_page.cpp
    src/launcher/ui/game_settings_page.cpp
    src/launcher/ui/controls_page.cpp
    src/launcher/ui/hd_textures_page.cpp
    src/launcher/ui/languages_page.cpp
    src/launcher/ui/tasks_page.cpp
    src/launcher/ui/games_folder_page.cpp
    src/launcher/ui/game_data_page.cpp
    src/launcher/report.cpp
    src/launcher/problem_report.cpp
    src/launcher/updater.cpp
    src/launcher/android_app.cpp
    src/shared/toybox_link.cpp
    src/shared/toybox_socket.cpp
    src/shared/room_link.cpp
    src/launcher/toybox_link_client.cpp
    src/launcher/ui/toybox_window.cpp
    src/launcher/ui/install_page.cpp
    src/launcher/ui/integrity_page.cpp
    src/launcher/ui/support_page.cpp
    src/launcher/ui/update_page.cpp
    src/launcher/ui/defender_notice.cpp
    src/launcher/ui/gpu_warning.cpp
    src/launcher/gpu_check.cpp
    src/launcher/portal_driver.cpp
    src/launcher/ui/game_stopped.cpp)
# src/shared too: the files shared with the forge include each other from its runtime/ root (disc/, wii/).
target_include_directories(ArkeyanLauncherCore PUBLIC src src/shared PRIVATE lib/stb lib/miniz)
target_link_libraries(ArkeyanLauncherCore PUBLIC SDL3::SDL3-static fmt::fmt XenonXex imgui)
target_link_libraries(ArkeyanLauncherCore PRIVATE libzstd_static)
target_compile_definitions(ArkeyanLauncherCore PRIVATE LAUNCHER_VERSION_STRING="${LAUNCHER_VERSION}")
# host/portal_usb.h: which device is an Xbox 360 portal, and which driver keeps it from the game
set_source_files_properties(src/launcher/portal_driver.cpp PROPERTIES INCLUDE_DIRECTORIES ${CMAKE_SOURCE_DIR}/lib/forge/runtime)
if(APPLE)
    target_link_libraries(ArkeyanLauncherCore PUBLIC "-framework CoreGraphics" "-framework CoreFoundation" "-framework IOKit")
endif()
if(WIN32)
    set_source_files_properties(src/launcher/gpu_check.cpp PROPERTIES INCLUDE_DIRECTORIES
        ${CMAKE_SOURCE_DIR}/lib/SDL/src/video/khronos) # vulkan_core.h
    target_link_libraries(ArkeyanLauncherCore PUBLIC ole32 uuid) # the desktop shortcut (IShellLink)
    target_link_libraries(ArkeyanLauncherCore PUBLIC ws2_32) # the Toy Box window's link to the game (src/shared/toybox_socket.cpp)
    target_link_libraries(ArkeyanLauncherCore PUBLIC bcrypt) # the online secrets (src/shared/secure_random.cpp)
    target_link_libraries(ArkeyanLauncherCore PUBLIC iphlpapi) # the router's address for the room (src/shared/portmap.cpp)
    target_link_libraries(ArkeyanLauncherCore PUBLIC cfgmgr32) # the USB device list for the portal chip (src/launcher/portal_status.cpp)
endif()

# A real portal's toys while no game runs (ArkeyanLauncher --portal-toys, docs/collection_ui.md): the forge's own portal
# code, from lib/forge (a pinned submodule, initialised without its own submodules). figure_data and toybox_link are
# src/shared's, the same files.
set(FORGE_HOST lib/forge/runtime/host)
add_library(ArkeyanPortalToys STATIC ${FORGE_HOST}/portal_toys_main.cpp ${FORGE_HOST}/portal_toys.cpp
    ${FORGE_HOST}/portal_async.cpp ${FORGE_HOST}/portal_hid.cpp ${FORGE_HOST}/portal_adpcm.cpp ${FORGE_HOST}/portal_mixed.cpp
    ${FORGE_HOST}/portal_emulated.cpp ${FORGE_HOST}/portal_identity.cpp ${FORGE_HOST}/portal_usb.cpp)
target_include_directories(ArkeyanPortalToys PRIVATE lib/forge/runtime ${FORGE_HOST})
target_compile_definitions(ArkeyanPortalToys PRIVATE ARKEYAN_GAME_ID="launcher") # no game: the default portal model
target_link_libraries(ArkeyanPortalToys PRIVATE SDL3::SDL3-static)
if(APPLE)
    target_sources(ArkeyanPortalToys PRIVATE ${FORGE_HOST}/portal_usb_mac.cpp)
elseif(WIN32)
    target_sources(ArkeyanPortalToys PRIVATE ${FORGE_HOST}/portal_usb_win.cpp src/launcher/portal_gip_none.cpp
        ${FORGE_HOST}/windows_devices.cpp)
    target_compile_definitions(ArkeyanPortalToys PRIVATE _WIN32_WINNT=0x0A00)
    target_link_libraries(ArkeyanPortalToys PUBLIC cfgmgr32 setupapi winusb runtimeobject ole32)
endif()
target_link_libraries(ArkeyanLauncherCore PUBLIC ArkeyanPortalToys)

# Fonts are data, not game content: Outfit and Bungee (SIL Open Font License, license files next to them).
set(LAUNCHER_FONTS
    ${CMAKE_SOURCE_DIR}/resources/fonts/Outfit-Regular.ttf
    ${CMAKE_SOURCE_DIR}/resources/fonts/Outfit-SemiBold.ttf
    ${CMAKE_SOURCE_DIR}/resources/fonts/Bungee-Regular.ttf
    ${CMAKE_SOURCE_DIR}/resources/fonts/OFL-Outfit.txt
    ${CMAKE_SOURCE_DIR}/resources/fonts/OFL-Bungee.txt)

# Android: SDL's activity loads the launcher as libmain.so and calls its SDL_main (tools/android/build_apk.sh packs it).
if(ANDROID)
    add_library(ArkeyanLauncher SHARED src/main.cpp)
    set_target_properties(ArkeyanLauncher PROPERTIES OUTPUT_NAME main)
else()
    add_executable(ArkeyanLauncher WIN32 MACOSX_BUNDLE src/main.cpp)
endif()
target_link_libraries(ArkeyanLauncher PRIVATE ArkeyanLauncherCore)
# Windows: the manifest (per-monitor v2 DPI awareness), the icon and the version information, as resources.
if(WIN32)
    string(REGEX MATCHALL "[0-9]+" LAUNCHER_VERSION_PARTS "${LAUNCHER_VERSION}")
    list(LENGTH LAUNCHER_VERSION_PARTS LAUNCHER_VERSION_PART_COUNT)
    foreach(index RANGE 0 3)
        if(index LESS LAUNCHER_VERSION_PART_COUNT)
            list(GET LAUNCHER_VERSION_PARTS ${index} LAUNCHER_VERSION_PART_${index})
        else()
            set(LAUNCHER_VERSION_PART_${index} 0)
        endif()
    endforeach()
    configure_file(resources/windows/arkeyan-launcher.rc.in ${CMAKE_BINARY_DIR}/arkeyan-launcher.rc @ONLY)
    target_sources(ArkeyanLauncher PRIVATE ${CMAKE_BINARY_DIR}/arkeyan-launcher.rc)
    if(MSVC) # clang-cl, the release build: the resource holds the manifest, so the linker must not add its own
        target_link_options(ArkeyanLauncher PRIVATE /MANIFEST:NO /Brepro /INCREMENTAL:NO)
    endif()
endif()
# The bundle id stays the one of the first releases (a new one would only make macOS ask again for folder permissions).
set_target_properties(ArkeyanLauncher PROPERTIES
    MACOSX_BUNDLE_BUNDLE_NAME "Arkeyan Launcher"
    MACOSX_BUNDLE_GUI_IDENTIFIER io.github.mflr0.skylauncher
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${LAUNCHER_VERSION}"
    MACOSX_BUNDLE_BUNDLE_VERSION "${LAUNCHER_VERSION}")
install(TARGETS ArkeyanLauncher BUNDLE DESTINATION . RUNTIME DESTINATION bin)
if(NOT APPLE)
    install(DIRECTORY ${CMAKE_SOURCE_DIR}/resources/fonts/ DESTINATION share/arkeyan-launcher/fonts)
endif()
if(APPLE)
    set_source_files_properties(${LAUNCHER_FONTS} PROPERTIES MACOSX_PACKAGE_LOCATION Resources/fonts)
    target_sources(ArkeyanLauncher PRIVATE ${LAUNCHER_FONTS})
else()
    add_custom_command(TARGET ArkeyanLauncher POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/resources/fonts $<TARGET_FILE_DIR:ArkeyanLauncher>/fonts)
endif()

# Checks against the player's own disc image: ArkeyanLauncherTest <game disc .iso> <scratch dir> [<damaged copy>...]
# (ArkeyanLauncherTest --no-disc <scratch dir> runs the ones that need no disc image)
add_executable(ArkeyanLauncherTest EXCLUDE_FROM_ALL tests/launcher_test.cpp)
target_link_libraries(ArkeyanLauncherTest PRIVATE ArkeyanLauncherCore)
target_include_directories(ArkeyanLauncherTest PRIVATE lib/stb)
# A stand-in for the kit's Arkeyan-Builder, in <build>/fake-kit: the install screens and ArkeyanLauncherTest run against it.
add_executable(FakeArkeyanBuilder EXCLUDE_FROM_ALL tests/fake_arkeyan_builder.c)
set_target_properties(FakeArkeyanBuilder PROPERTIES OUTPUT_NAME Arkeyan-Builder RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/fake-kit)
file(WRITE ${CMAKE_BINARY_DIR}/fake-kit/kit.txt "version=0.0\nbuild=fake-1\ngames=ssa,giants\n")
add_dependencies(ArkeyanLauncherTest FakeArkeyanBuilder ArkeyanLauncher)
target_compile_definitions(ArkeyanLauncherTest PRIVATE LAUNCHER_FAKE_KIT="${CMAKE_BINARY_DIR}/fake-kit" LAUNCHER_TEST_EXE="$<TARGET_FILE:ArkeyanLauncher>")

# The launcher shell's checks (tests/shell_test.cpp), run by ArkeyanLauncherTest.
target_sources(ArkeyanLauncherTest PRIVATE tests/shell_test.cpp tests/portal_text_test.cpp tests/settings_test.cpp tests/copy_test.cpp tests/portable_test.cpp tests/save_transfer_test.cpp tests/i18n_test.cpp tests/uninstall_test.cpp tests/text_fit_test.cpp tests/seat_rows_test.cpp tests/name_row_test.cpp tests/pad_key_test.cpp tests/navigation_test.cpp tests/pad_input_test.cpp tests/accent_test.cpp tests/music_test.cpp tests/profiles_test.cpp tests/single_instance_test.cpp tests/build_room_test.cpp tests/shader_prepare_test.cpp tests/toybox_link_test.cpp tests/vfs_test.cpp tests/disc_check_test.cpp tests/edition_file_test.cpp tests/lux_images_test.cpp tests/level_names_test.cpp tests/chests_test.cpp tests/online_test.cpp tests/udp_stream_test.cpp tests/portmap_test.cpp)
target_compile_definitions(ArkeyanLauncherTest PRIVATE LAUNCHER_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_sources(ArkeyanLauncherTest PRIVATE tests/ui_render_test.cpp)
target_include_directories(ArkeyanLauncherTest PRIVATE lib/miniz)

# The copied portal lines only: no device, runtime or launcher process.
add_executable(ArkeyanPortalTextTest EXCLUDE_FROM_ALL tests/portal_text_test.cpp src/launcher/portal_probe_text.cpp)
target_include_directories(ArkeyanPortalTextTest PRIVATE src)
target_compile_definitions(ArkeyanPortalTextTest PRIVATE PORTAL_TEXT_TEST_STANDALONE)

# Synthetic offscreen timing and frame-pacing regression checks.
add_executable(ArkeyanLauncherPerf EXCLUDE_FROM_ALL tests/performance_test.cpp)
target_link_libraries(ArkeyanLauncherPerf PRIVATE ArkeyanLauncherCore)
target_include_directories(ArkeyanLauncherPerf PRIVATE lib/stb)
