# Kobalt for PocketBook: Kobalt's reader (src/ without the standalone library), the
# ReaderController from the standalone (desktop and Android) host, with its KOBALT_POCKETBOOK hooks, the pbink inkview
# platform plugin (pbink/) and a small host (host/), linked into one static-Qt executable.
# Third-party libraries come prebuilt from KOBALT_DEPS (Kobalt's own dependencies/ recipes, built
# once by tools/kobalt-check with the same toolchain; tools/rebuild-deps.sh). The reader engine
# (koblaze, src/engine/blaze/) is built here from this repository, as on Kobo. See doc/building.md.
cmake_minimum_required(VERSION 3.22)
project(KobaltPocketBook LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

set(KOBALT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." CACHE PATH "Kobalt source tree (this repository)")
# Normalised: the same file under two spellings is "multiple rules" to ninja.
get_filename_component(KOBALT_ROOT "${KOBALT_ROOT}" ABSOLUTE)
set(KOBALT_DEPS "/work/kobalt-deps" CACHE PATH "Prebuilt Kobalt dependencies: install/")
set(PB_SYSROOT "/work/sdk/SDK-B288/usr/arm-obreey-linux-gnueabi/sysroot" CACHE PATH "PocketBook SDK sysroot (inkview)")
set(PB_CACERT "/work/cacert.pem" CACHE FILEPATH "Mozilla CA bundle packaged for TLS (the firmware has no root store Qt finds)")
set(prefix "${KOBALT_DEPS}/install")
set(KOBALT_QT_MAJOR 5)
# CRENGINE_SOURCE and CRENGINE_BUILD: the repository's engine, built against the prefix above.
include("${KOBALT_ROOT}/dependencies/local-engine.cmake")
kobalt_local_engine()

find_package(Qt5 REQUIRED COMPONENTS Core Gui Widgets Network Sql Sensors
    FbSupport EventDispatcherSupport ServiceSupport FontDatabaseSupport)

# assets/ takes the pinned eBook Fonts archive from the dependency cache's downloads/, the
# cache that tools/rebuild-deps.sh publishes the dependency set into.
include("${KOBALT_ROOT}/dependencies/cache.cmake")
set(KOBALT_DEPENDENCY_CACHE "/work/dependency-cache" CACHE PATH "Shared dependency cache (downloads/ holds the pinned source archives)")
add_subdirectory("${KOBALT_ROOT}/assets" "${CMAKE_CURRENT_BINARY_DIR}/assets")
set(source "${KOBALT_ROOT}/src")
file(READ "${KOBALT_ASSETS}/manifest.json" assets)
string(JSON KOBALT_VERSION GET "${assets}" version)
# The port's own version, the X.Y.Z of a "pocketbook-vX.Y.Z" release: what the updater compares
# with the fork's releases (update/release.h). VERSION is raised with each release.
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" KOBALT_PB_VERSION LIMIT_COUNT 1)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION")
if(NOT KOBALT_PB_VERSION MATCHES "^[0-9]+[.][0-9]+[.][0-9]+$")
    message(FATAL_ERROR "platforms/pocketbook/VERSION must hold one X.Y.Z line, not \"${KOBALT_PB_VERSION}\"")
endif()

# The generated engine headers, the cache policy, the annotation storage default,
# kobalt_shared_definitions and kobalt_notice_resources, as on the other platforms.
include("${KOBALT_ROOT}/platforms/shared-inputs.cmake")
set(KOBALT_COMMIT "" CACHE STRING "Source commit, passed by the launcher (tools/remote-build-kobalt.sh)")
option(KOBALT_COMMIT_MODIFIED "Source has uncommitted changes" OFF)
configure_file("${source}/support/build_info.h.in" build_info.h @ONLY)

# Like Kobo: the reader without the standalone Library model and view.
file(GLOB_RECURSE shared CONFIGURE_DEPENDS "${source}/*.cpp" "${source}/*.h")
list(FILTER shared EXCLUDE REGEX "/(library|app/library)/")
# As on Kobo: Activity's book covers use the Library's EPUB cover reader and its thumbnail loader.
list(APPEND shared
    "${source}/library/book_metadata.cpp" "${source}/library/book_metadata.h"
    "${source}/library/cover_thumbnails.cpp" "${source}/library/cover_thumbnails.h")
# The scenario player belongs to Kobo's evaluation packages only.
list(FILTER shared EXCLUDE REGEX "/src/scenario/")
# The engine library has its own build (kobalt_local_engine); only its adapter is Kobalt code.
list(FILTER shared EXCLUDE REGEX "/src/engine/blaze/")
file(GLOB_RECURSE engine_adapter CONFIGURE_DEPENDS "${source}/engine/blaze/adapter/*.cpp"
    "${source}/engine/blaze/adapter/*.h")
list(APPEND shared ${engine_adapter})
set(plugin "${CMAKE_CURRENT_SOURCE_DIR}/pbink")
set(host "${CMAKE_CURRENT_SOURCE_DIR}/host")
set(update "${CMAKE_CURRENT_SOURCE_DIR}/update")
add_executable(kobalt-pb ${shared}
    "${KOBALT_ROOT}/platforms/standalone/reader.cpp" "${KOBALT_ROOT}/platforms/standalone/reader.h"
    # No firmware image decoder: the resource server serves a book's images as they are.
    "${KOBALT_ROOT}/platforms/standalone/native_image.cpp"
    # The loopback repair for the resource server (plain Linux ioctls, as on Kobo's firmware).
    "${KOBALT_ROOT}/platforms/kobo/common/loopback.cpp"
    "${host}/main.cpp" "${host}/host.cpp" "${host}/host.h" "${host}/services.cpp" "${host}/services.h"
    "${host}/display.cpp" "${host}/boot_page.cpp" "${host}/boot_page.h"
    "${host}/orientation_sensor.cpp" "${host}/orientation_sensor.h"
    "${host}/sleep_screen_files.cpp" "${host}/sleep_screen_files.h"
    "${host}/lock_requests.cpp" "${host}/lock_requests.h"
    "${host}/explorer_progress.cpp" "${host}/explorer_progress.h" "${host}/epub_cfi.cpp" "${host}/epub_cfi.h"
    "${host}/notes_mirror.cpp" "${host}/notes_mirror.h"
    "${host}/futex_compat.cpp" "${host}/firmware_power.cpp" "${host}/firmware_power.h"
    # Updates from inside the reader: the host's half, and the plain-Qt half the native tests build.
    "${host}/update_service.cpp" "${host}/update_service.h"
    "${update}/release.cpp" "${update}/release.h" "${update}/transfer.cpp" "${update}/transfer.h"
    "${update}/stage.cpp" "${update}/stage.h" "${update}/updater.cpp" "${update}/updater.h"
    "${plugin}/main.cpp" "${plugin}/pbinkintegration.cpp" "${plugin}/pbinkintegration.h"
    "${plugin}/pbinkscreen.cpp" "${plugin}/pbinkscreen.h" "${plugin}/pbinkevents.cpp" "${plugin}/pbinkevents.h")
target_include_directories(kobalt-pb PRIVATE "${CMAKE_CURRENT_BINARY_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}" "${host}" "${plugin}")
target_include_directories(kobalt-pb SYSTEM PRIVATE "${CRENGINE_SOURCE}/crengine/include" "${CRENGINE_BUILD}"
    "${prefix}/include" "${prefix}/include/harfbuzz" "${prefix}/include/freetype2" "${prefix}/include/fribidi"
    "${PB_SYSROOT}/usr/local/include"
    ${Qt5Gui_PRIVATE_INCLUDE_DIRS} ${Qt5Core_PRIVATE_INCLUDE_DIRS} ${Qt5Widgets_PRIVATE_INCLUDE_DIRS}
    ${Qt5FbSupport_PRIVATE_INCLUDE_DIRS} ${Qt5EventDispatcherSupport_PRIVATE_INCLUDE_DIRS}
    ${Qt5ServiceSupport_PRIVATE_INCLUDE_DIRS} ${Qt5FontDatabaseSupport_PRIVATE_INCLUDE_DIRS})
# -mtune: instruction scheduling for the B288's Cortex-A7 in Kobalt's own code, which still runs
# on any ARMv7. The toolchain file is left alone: its flags key the dependency set and the Qt SDK.
target_compile_options(kobalt-pb PRIVATE -Wall -Wextra -Wno-missing-field-initializers -mtune=cortex-a7
    "-iquote${KOBALT_ROOT}" "-iquote${source}")
target_compile_definitions(kobalt-pb PRIVATE ${kobalt_shared_definitions} KOBALT_POCKETBOOK=1 QT_STATICPLUGIN
    KOBALT_PB_VERSION="${KOBALT_PB_VERSION}"
    KOBALT_CONFIG_DIR="/mnt/ext1/applications/kobalt/profile"
    KOBALT_SYSTEM_FONT_DIRECTORY="/mnt/ext1/system/fonts")

# Notices, acknowledgments and the styling preview samples, as the Kobo build embeds them.
set(qrc "<RCC><qresource prefix=\"/kobalt\">")
foreach(path IN LISTS kobalt_notice_resources)
    file(RELATIVE_PATH alias "${kobalt_notice_base}" "${path}")
    string(APPEND qrc "<file alias=\"${alias}\">${path}</file>")
endforeach()
string(APPEND qrc "</qresource></RCC>")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/notices.qrc" CONTENT "${qrc}" @ONLY)
qt5_add_resources(compiled_resources "${CMAKE_CURRENT_BINARY_DIR}/notices.qrc")
target_sources(kobalt-pb PRIVATE ${compiled_resources})

# As on Kobo and Android: route CREngine's glyph loading through Kobalt's wrappers
# (src/engine/blaze/adapter/font_weight.cpp) by renaming the FreeType calls inside libcrengine.a.
set(engine "${CMAKE_CURRENT_BINARY_DIR}/libcrengine-reader.a")
add_custom_command(OUTPUT "${engine}"
    COMMAND "${CMAKE_OBJCOPY}" --redefine-sym FT_Load_Glyph=kobalt_font_load_glyph
        --redefine-sym FT_Render_Glyph=kobalt_font_render_glyph "${CRENGINE_BUILD}/libcrengine.a" "${engine}"
    DEPENDS "${CRENGINE_BUILD}/libcrengine.a" VERBATIM)
add_custom_target(reader-engine DEPENDS "${engine}")
add_dependencies(kobalt-pb reader-engine)
add_dependencies(reader-engine kobalt-local-engine)
add_dependencies(kobalt-pb kobalt-local-engine)

target_link_directories(kobalt-pb PRIVATE "${prefix}/lib" "${PB_SYSROOT}/usr/local/lib")
target_link_libraries(kobalt-pb PRIVATE
    Qt5::Widgets Qt5::Network Qt5::Sensors Qt5::Sql
    Qt5::FbSupport Qt5::EventDispatcherSupport Qt5::ServiceSupport Qt5::FontDatabaseSupport
    Qt5::QJpegPlugin Qt5::QGifPlugin
    "${engine}"
    "${prefix}/lib/libharfbuzz.a" "${prefix}/lib/libxxhash.a" "${prefix}/lib/libutf8proc.a"
    "${prefix}/lib/libjpeg.a" "${prefix}/lib/liblunasvg.a" "${prefix}/lib/libfreetype.a"
    "${prefix}/lib/libbrotlidec.a" "${prefix}/lib/libbrotlicommon.a"
    "${prefix}/lib/libwebpdemux.a" "${prefix}/lib/libwebpdecoder.a"
    "${prefix}/lib/libfribidi.a" "${prefix}/lib/libunibreak.a" "${prefix}/lib/liblua.a"
    "${prefix}/lib/libpng16.a"
    inkview z dl pthread)
target_link_options(kobalt-pb PRIVATE
    "LINKER:--whole-archive,${prefix}/lib/libfreetype.a,--no-whole-archive")

# Package: binary + runtime assets, ready to copy to applications/kobalt/ on the device. The
# tar.gz is what the USB installers take; the ZIP holds the same files for the updater inside the
# reader, which reads ZIP archives already (kobalt/version tells it which release the files are).
set(package "${CMAKE_CURRENT_BINARY_DIR}/package")
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/package-version" CONTENT "${KOBALT_PB_VERSION}\n")
add_custom_target(package
    COMMAND "${CMAKE_COMMAND}" -E rm -rf "${package}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${package}/kobalt"
    COMMAND "${CMAKE_STRIP}" -o "${package}/kobalt/kobalt-pb" "$<TARGET_FILE:kobalt-pb>"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${KOBALT_ASSETS}" "${package}/kobalt/assets"
    COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_CURRENT_SOURCE_DIR}/device/kobalt.app" "${package}/kobalt.app"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${package}/icons"
    COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_CURRENT_SOURCE_DIR}/device/desktop_app_kobalt.bmp"
            "${CMAKE_CURRENT_SOURCE_DIR}/device/desktop_app_kobalt_f.bmp" "${package}/icons"
    COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_CURRENT_SOURCE_DIR}/tools/install-kobalt.ps1" "${package}/install-kobalt.ps1"
    # CA bundle for TLS (Mozilla's, fetched by the build host); the launcher points OpenSSL at it.
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${PB_CACERT}" "${package}/kobalt/cacert.pem"
    COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_CURRENT_BINARY_DIR}/package-version" "${package}/kobalt/version"
    COMMAND "${CMAKE_COMMAND}" -E chdir "${package}" "${CMAKE_COMMAND}" -E tar czf "${CMAKE_CURRENT_BINARY_DIR}/kobalt-pb.tar.gz" -- kobalt kobalt.app icons install-kobalt.ps1
    COMMAND "${CMAKE_COMMAND}" -E rm -f "${CMAKE_CURRENT_BINARY_DIR}/kobalt-pb.zip"
    COMMAND "${CMAKE_COMMAND}" -E chdir "${package}" "${CMAKE_COMMAND}" -E tar cf "${CMAKE_CURRENT_BINARY_DIR}/kobalt-pb.zip" --format=zip -- kobalt kobalt.app icons install-kobalt.ps1
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    DEPENDS kobalt-pb ${KOBALT_ASSET_INPUTS} VERBATIM)
