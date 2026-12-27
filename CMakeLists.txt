cmake_minimum_required(VERSION 3.21)
project(PluginRuntimeElaDesktop VERSION 2.2.11 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(MSVC AND PLUGIN_RUNTIME_MSVC_SHOWINCLUDES_PREFIX)
    set(CMAKE_CL_SHOWINCLUDES_PREFIX "${PLUGIN_RUNTIME_MSVC_SHOWINCLUDES_PREFIX}")
endif()
find_package(WorkbenchHost 2.2.7 EXACT CONFIG REQUIRED)
if(NOT WorkbenchHost_BUNDLE_CONTRACT STREQUAL "9" OR NOT PluginRuntime_VERSION STREQUAL "1.0.0")
    message(FATAL_ERROR "This plugin requires Workbench contract 9 and PluginRuntime SDK 1.0.0")
endif()
set(PLUGIN_RUNTIME_SDK_VERSION "${PluginRuntime_VERSION}")

find_package(Qt5 5.15.2 EXACT CONFIG REQUIRED COMPONENTS Widgets)
set(QT_VERSION_MAJOR 5)
set(ela_directory "${CMAKE_CURRENT_SOURCE_DIR}/third_party/ela")
set(ELAWIDGETTOOLS_BUILD_STATIC_LIB ON CACHE BOOL "Embed ElaWidgetTools in the desktop plugin" FORCE)
add_subdirectory("${ela_directory}/ElaWidgetTools" EXCLUDE_FROM_ALL)
# 这些动画在控件内部创建。保留原头文件和 moc，每个类只选择一份实现。
set_source_files_properties("${ela_directory}/ElaWidgetTools/ElaScrollBar.cpp"
    "${ela_directory}/ElaWidgetTools/private/ElaTabBarPrivate.cpp"
    "${ela_directory}/ElaWidgetTools/private/ElaProgressBarPrivate.cpp"
    "${ela_directory}/ElaWidgetTools/private/ElaProgressRingPrivate.cpp"
    TARGET_DIRECTORY ElaWidgetTools PROPERTIES HEADER_FILE_ONLY ON)
target_sources(ElaWidgetTools PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/workbench_scrollbar.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/workbench_animations.cpp")
set_target_properties(ElaWidgetTools PROPERTIES AUTOMOC ON AUTORCC ON AUTOUIC ON)
if(MSVC)
    target_compile_options(ElaWidgetTools PRIVATE /utf-8)
endif()

add_library(plugin_runtime_desktop_impl STATIC
    pages.cpp services.cpp notifications.cpp management.cpp workbench.cpp workbench_titlebar.cpp workbench_dividers.cpp workbench_updates.cpp workbench_github_account.cpp
    home.cpp extension_apps.cpp app_tile.cpp app_drag.cpp app_menu.cpp extension_cards.cpp extension_catalog.cpp
    start_backdrop.cpp start_glass.cpp start_knot.cpp knot_motion.cpp start_liquid.cpp start_gl.cpp
    preferences.cpp desktop_language.cpp brand.cpp output.cpp panel.cpp settings_page.cpp settings_controls.cpp about_dialog.cpp
    extension_dialog.cpp extension_group.cpp extension_readme.cpp extension_features.cpp extension_facts.cpp
    accessible_toggle.cpp output_view.cpp workbench_status.cpp workbench_styled_controls.cpp status_contributions.cpp)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/extension-catalog.json")
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/extension-catalog.json" extension_catalog_json)
configure_file(extension_catalog_data.hpp.in "${CMAKE_CURRENT_BINARY_DIR}/extension_catalog_data.hpp" @ONLY)
target_include_directories(plugin_runtime_desktop_impl PRIVATE "${WorkbenchHost_PRIVATE_INCLUDE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(plugin_runtime_desktop_impl PUBLIC PluginRuntime::Ui PRIVATE Ela::WidgetTools)
target_compile_options(plugin_runtime_desktop_impl PRIVATE /W4 /permissive- /utf-8)
get_directory_property(ela_version DIRECTORY "${ela_directory}/ElaWidgetTools" DEFINITION PROJECT_VERSION)
set_source_files_properties(about_dialog.cpp PROPERTIES COMPILE_DEFINITIONS "PLUGIN_RUNTIME_ELA_WIDGET_TOOLS_VERSION=\"${ela_version}\"")

set(desktop_directory "${CMAKE_BINARY_DIR}/bin/system/desktop")
set(desktop_messages "${desktop_directory}/messages.en.json")
configure_file(i18n/messages.en.json "${desktop_messages}" COPYONLY)

add_library(plugin_runtime_config_ui STATIC configuration.cpp configuration_management.cpp)
target_include_directories(plugin_runtime_config_ui PRIVATE "${WorkbenchHost_PRIVATE_INCLUDE_DIR}")
target_link_libraries(plugin_runtime_config_ui PUBLIC plugin_runtime_desktop_impl WorkbenchHost::ConfigSession PRIVATE WorkbenchHost::ConfigIoQt Ela::WidgetTools)
target_compile_options(plugin_runtime_config_ui PRIVATE /W4 /permissive- /utf-8)

include("${WorkbenchHost_CMAKE_DIR}/QtPluginContract.cmake")
plugin_runtime_qt_toolchain_json(desktop_toolchain)
set(desktop_metadata "${CMAKE_CURRENT_BINARY_DIR}/metadata/$<CONFIG>")
set(desktop_id "plugin_runtime.desktop")
set(desktop_module "org.pluginruntime.desktop")
file(GENERATE OUTPUT "${desktop_metadata}/desktop_metadata.json"
    CONTENT "{\"moduleId\":\"${desktop_module}\",\"moduleVersion\":\"${PROJECT_VERSION}\",\"plugins\":[\"${desktop_id}\"],\"toolchain\":${desktop_toolchain}}")

# moc embeds the generated JSON into the DLL. Recompile it when the contract changes, even if
# the factory header stayed identical between two releases built in the same directory.
set(desktop_factory "${CMAKE_CURRENT_SOURCE_DIR}/factory_p.hpp")
set(desktop_moc "${desktop_metadata}/moc_factory_p.cpp")
set(desktop_moc_includes "-I${desktop_metadata}" "-I${WorkbenchHost_PRIVATE_INCLUDE_DIR}")
get_target_property(desktop_sdk_include_dirs PluginRuntime::Core INTERFACE_INCLUDE_DIRECTORIES)
foreach(directory IN LISTS desktop_sdk_include_dirs Qt5Core_INCLUDE_DIRS)
    list(APPEND desktop_moc_includes "-I${directory}")
endforeach()
add_custom_command(OUTPUT "${desktop_moc}"
    COMMAND Qt5::moc ${desktop_moc_includes} --output-dep-file "${desktop_factory}" -o "${desktop_moc}"
    DEPENDS "${desktop_factory}" "${desktop_metadata}/desktop_metadata.json"
    DEPFILE "${desktop_moc}.d" VERBATIM)
add_library(plugin_runtime_desktop MODULE "${desktop_moc}" desktop_activation.cpp)
target_include_directories(plugin_runtime_desktop PRIVATE "${WorkbenchHost_PRIVATE_INCLUDE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(plugin_runtime_desktop PRIVATE PluginRuntime::QtPluginSdk plugin_runtime_config_ui)
set_target_properties(plugin_runtime_desktop PROPERTIES PREFIX ""
    LIBRARY_OUTPUT_DIRECTORY "${desktop_directory}" RUNTIME_OUTPUT_DIRECTORY "${desktop_directory}")
target_compile_options(plugin_runtime_desktop PRIVATE /W4 /permissive- /utf-8)

# Hash the final image, using the same manifest writer as independently built modules.
set(desktop_manifest_writer "${WorkbenchHost_CMAKE_DIR}/WriteModuleManifest.cmake")
set_property(TARGET plugin_runtime_desktop APPEND PROPERTY LINK_DEPENDS "${desktop_manifest_writer}")
add_custom_command(TARGET plugin_runtime_desktop POST_BUILD BYPRODUCTS "${desktop_directory}/module.json"
    COMMAND "${CMAKE_COMMAND}" "-DLIBRARY=$<TARGET_FILE:plugin_runtime_desktop>" "-DMODULE_ID=${desktop_module}"
        "-DPLUGIN_ID=${desktop_id}" "-DMODULE_VERSION=${PROJECT_VERSION}" -DLOADER=qt-ui -DUNLOAD_POLICY=resident
        -P "${desktop_manifest_writer}" VERBATIM)

set(desktop_package_writer "${WorkbenchHost_CMAKE_DIR}/WriteExtensionPackage.cmake")
include("${WorkbenchHost_CMAKE_DIR}/PluginRuntimeExtensionRelease.cmake")
set(desktop_descriptor "${CMAKE_CURRENT_SOURCE_DIR}/package.json")
set(desktop_icon "${CMAKE_CURRENT_SOURCE_DIR}/icon.png")
set(desktop_readme "${CMAKE_CURRENT_SOURCE_DIR}/extension-readme.md")
set(desktop_changelog "${CMAKE_CURRENT_SOURCE_DIR}/CHANGELOG.md")
set(desktop_license "${CMAKE_CURRENT_BINARY_DIR}/desktop-package-license.txt")
set(desktop_license_inputs "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE" "${ela_directory}/LICENSE"
    "${ela_directory}/FONT-LICENSE.txt" "${CMAKE_CURRENT_SOURCE_DIR}/licenses/github-mark.txt")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${desktop_license_inputs})
list(GET desktop_license_inputs 0 first_party_license)
list(GET desktop_license_inputs 1 widget_tools_license)
list(GET desktop_license_inputs 2 symbol_font_license)
list(GET desktop_license_inputs 3 github_mark_license)
file(READ "${first_party_license}" first_party_notice)
file(READ "${widget_tools_license}" widget_tools_notice)
file(READ "${symbol_font_license}" symbol_font_notice)
file(READ "${github_mark_license}" github_mark_notice)
file(CONFIGURE OUTPUT "${desktop_license}" CONTENT
    "Loom Desktop Ela\n\n@first_party_notice@\n\nElaWidgetTools\n\n@widget_tools_notice@\n\nWorkbench symbol font\n\n@symbol_font_notice@\n\n@github_mark_notice@"
    @ONLY)
set(desktop_package "${CMAKE_BINARY_DIR}/bin/system/packages/plugin_runtime_desktop.pluginpkg")
add_custom_command(OUTPUT "${desktop_package}"
    COMMAND "${CMAKE_COMMAND}" "-DLIBRARY=$<TARGET_FILE:plugin_runtime_desktop>" "-DPACKAGE_JSON=${desktop_descriptor}"
        "-DICON=${desktop_icon}" "-DREADME=${desktop_readme}" "-DCHANGELOG=${desktop_changelog}"
        "-DLICENSE=${desktop_license}" "-DMESSAGES=${desktop_messages}"
        "-DWORKBENCH_VERSION=${WorkbenchHost_VERSION}"
        "-DWORKBENCH_CONTRACT=${WorkbenchHost_BUNDLE_CONTRACT}" "-DOUTPUT=${desktop_package}" -P "${desktop_package_writer}"
    DEPENDS plugin_runtime_desktop "${desktop_descriptor}" "${desktop_icon}" "${desktop_readme}" "${desktop_changelog}"
        "${desktop_license}" "${desktop_messages}"
        "${desktop_package_writer}" VERBATIM)
plugin_runtime_add_extension_release(plugin_runtime_desktop_package PACKAGE "${desktop_package}")

install(TARGETS plugin_runtime_desktop LIBRARY DESTINATION system/desktop RUNTIME DESTINATION system/desktop)
install(FILES "${desktop_directory}/module.json" "${desktop_messages}" DESTINATION system/desktop)
install(FILES "${desktop_package}" DESTINATION system/packages)

option(BUILD_TESTING "Build the Ela Desktop test suite" OFF)
include(CTest)
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
