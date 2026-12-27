find_package(Qt5 5.15.2 EXACT CONFIG REQUIRED COMPONENTS Test)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/bin")
configure_file("${PROJECT_SOURCE_DIR}/i18n/messages.en.json"
    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/system/desktop/messages.en.json" COPYONLY)
foreach(catalog IN ITEMS runtime-logs workspace-extensions)
    configure_file("fixtures/${catalog}.json" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/system/${catalog}/messages.en.json" COPYONLY)
endforeach()

string(REPLACE ";" "\\;" inherited_path "$ENV{PATH}")
set(test_path "$<TARGET_FILE_DIR:PluginRuntime::Core>\\;$<TARGET_FILE_DIR:Qt5::Core>\\;${inherited_path}")
set(test_env "PATH=${test_path}" "QT_QPA_PLATFORM=offscreen")

function(plugin_runtime_desktop_case target name case)
    add_test(NAME ${name} COMMAND ${target} ${case})
    set_tests_properties(${name} PROPERTIES TIMEOUT 25 LABELS "desktop;qt;ela" ENVIRONMENT "${test_env}")
endfunction()

function(plugin_runtime_desktop_suite target prefix)
    cmake_parse_arguments(PARSE_ARGV 2 suite "" "" "SOURCES;LINKS;CASES")
    add_executable(${target} ${suite_SOURCES})
    target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8)
    target_include_directories(${target} PRIVATE "${PROJECT_SOURCE_DIR}" "${WorkbenchHost_PRIVATE_INCLUDE_DIR}")
    target_link_libraries(${target} PRIVATE plugin_runtime_desktop_impl Qt5::Test Ela::WidgetTools ${suite_LINKS})
    foreach(case IN LISTS suite_CASES)
        plugin_runtime_desktop_case(${target} ${prefix}_${case} ${case})
    endforeach()
endfunction()

function(plugin_runtime_desktop_hidpi target name case)
    plugin_runtime_desktop_case(${target} ${name} ${case})
    set_property(TEST ${name} APPEND PROPERTY ENVIRONMENT "QT_SCALE_FACTOR=1.5")
endfunction()

plugin_runtime_desktop_suite(plugin_runtime_backdrop_tests p3.backdrop
    SOURCES start_backdrop.cpp CASES phases liquidReference modelStrength reflection rotatedGrid highlights growth installation processing progressTimeline progress pixels glass composition wallpaper views fallback lifetime)
set_target_properties(plugin_runtime_backdrop_tests PROPERTIES AUTOMOC ON)
plugin_runtime_desktop_hidpi(plugin_runtime_backdrop_tests p3.backdrop_processing_hidpi processing)
plugin_runtime_desktop_hidpi(plugin_runtime_backdrop_tests p3.backdrop_progress_hidpi progress)
plugin_runtime_desktop_hidpi(plugin_runtime_backdrop_tests p3.backdrop_views_hidpi views)
plugin_runtime_desktop_hidpi(plugin_runtime_backdrop_tests p3.backdrop_composition_hidpi composition)

set(app_grid_cases dragDrop animatedReorder retargetAfterPause folderTransfer folderWidth anchoredFolder folderViewport wrappedTransfer
    emptyFolderDrop animatedFolder expandDuringDrop folderOrigin cancelAndRefresh keyboard hover resizeGrid
    folderPrompt catalogRepository popupAppearance scrollFolderMenu menuActions)
plugin_runtime_desktop_suite(plugin_runtime_app_grid_tests p3.app_grid
    SOURCES app_grid.cpp CASES ${app_grid_cases})
set_target_properties(plugin_runtime_app_grid_tests PROPERTIES AUTOMOC ON)
foreach(case IN LISTS app_grid_cases)
    plugin_runtime_desktop_hidpi(plugin_runtime_app_grid_tests p3.app_grid_${case}_hidpi ${case})
endforeach()

plugin_runtime_desktop_suite(plugin_runtime_overview_tests p3.overview
    SOURCES overview.cpp CASES extensions appFolders folderReadback folderSettings searchMotion timeSort drawer lateTheme missingReferences windowSurface)
set_target_properties(plugin_runtime_overview_tests PROPERTIES AUTOMOC ON)
plugin_runtime_desktop_hidpi(plugin_runtime_overview_tests p3.overview_extensions_hidpi extensions)
plugin_runtime_desktop_hidpi(plugin_runtime_overview_tests p3.overview_app_folders_hidpi appFolders)
plugin_runtime_desktop_hidpi(plugin_runtime_overview_tests p3.overview_folder_readback_hidpi folderReadback)
plugin_runtime_desktop_hidpi(plugin_runtime_overview_tests p3.overview_search_motion_hidpi searchMotion)
plugin_runtime_desktop_hidpi(plugin_runtime_overview_tests p3.overview_time_sort_hidpi timeSort)
plugin_runtime_desktop_hidpi(plugin_runtime_overview_tests p3.overview_drawer_hidpi drawer)
plugin_runtime_desktop_hidpi(plugin_runtime_overview_tests p3.overview_missing_references_hidpi missingReferences)
plugin_runtime_desktop_hidpi(plugin_runtime_overview_tests p3.overview_window_surface_hidpi windowSurface)

plugin_runtime_desktop_suite(plugin_runtime_workbench_tests p3.workbench
    SOURCES workbench.cpp extension_details.cpp extension_features.cpp extension_online.cpp
    CASES history tabs search menus compact_menu status isolation suggestion_reentry navigation_reentry layout dividers extensions extension_changelog
        extension_features online_extensions extension_catalog folder_updates folder_lifecycle github_account github_account_selection parallel_extension_updates manual_extension_updates
        empty activation cards power power_busy home_refresh_reentry
        tab_fallback search_normalization card_area_lifetime)
plugin_runtime_desktop_hidpi(plugin_runtime_workbench_tests p3.workbench_layout_hidpi layout)
plugin_runtime_desktop_hidpi(plugin_runtime_workbench_tests p3.workbench_folder_lifecycle_hidpi folder_lifecycle)
plugin_runtime_desktop_hidpi(plugin_runtime_workbench_tests p3.workbench_dividers_hidpi dividers)
plugin_runtime_desktop_hidpi(plugin_runtime_workbench_tests p3.workbench_menus_hidpi menus)
plugin_runtime_desktop_case(plugin_runtime_workbench_tests p3.workbench_menus_200 menus)
set_property(TEST p3.workbench_menus_200 APPEND PROPERTY ENVIRONMENT "QT_SCALE_FACTOR=2")
plugin_runtime_desktop_hidpi(plugin_runtime_workbench_tests p3.workbench_compact_menu_hidpi compact_menu)
plugin_runtime_desktop_hidpi(plugin_runtime_workbench_tests p3.workbench_extension_changelog_hidpi extension_changelog)

plugin_runtime_desktop_suite(plugin_runtime_management_tests p3.management SOURCES management.cpp
    CASES pending diagnostics retry stop load deselect guards queued_close expired_kernel view_reentry
        navigation_reentry cleanup_failure blocked theme workbench)
plugin_runtime_desktop_suite(plugin_runtime_ui_services_tests p3.ui_services SOURCES ui_services.cpp
    CASES namespaces inflight queued_cancel failures predicate_reentry recovery notifications guards shutdown
        interaction blocked registration_reentry row_reentry)
plugin_runtime_desktop_suite(plugin_runtime_ui_pages_tests p3.ui_pages SOURCES pages.cpp
    CASES lifetime scrollbar_lifetime animation_lifetime symbol_lifetime editor_lifetime namespaces recovery factories reentrant guards shutdown input_gate keyboard_navigation
        shortcut_gate deferred_removal native_modes animation_cleanup compact_removal removed_expanded_group native_close_reentry)

plugin_runtime_desktop_hidpi(plugin_runtime_ui_pages_tests p3.ui_pages_symbol_lifetime_hidpi symbol_lifetime)

plugin_runtime_desktop_suite(plugin_runtime_panel_tests p3.panel SOURCES panel.cpp
    CASES commands identity outputs limits problems reentry clear_reentry output_history problem_updates
        throughput responsive cross_window themes)
set_tests_properties(p3.panel_throughput PROPERTIES TIMEOUT 120)

plugin_runtime_desktop_suite(plugin_runtime_ui_optimization_tests ui.optimization SOURCES ui_optimization.cpp theme_surfaces.cpp
    CASES roundtrip invalid failure isolation keyboard pointer_keyboard_focus states showcase reentry tab_context tab_snapshot tab_reentry
        panel_tools settings_search settings_reentry settings_navigation settings_appearance notifications theme_surfaces
        user_settings_file desktop_language_pack desktop_brand)
foreach(case IN ITEMS keyboard showcase tab_context panel_tools settings_search desktop_brand)
    plugin_runtime_desktop_hidpi(plugin_runtime_ui_optimization_tests ui.optimization_${case}_hidpi ${case})
endforeach()
set_tests_properties(ui.optimization_showcase ui.optimization_showcase_hidpi PROPERTIES TIMEOUT 60)

plugin_runtime_desktop_suite(plugin_runtime_ui_publication_tests p5.ui_publication
    SOURCES ui_publication.cpp page_presentation.cpp command_presentation.cpp ela_presentation.cpp
        value_publication.cpp value_publication_faults.cpp status_contributions.cpp
    CASES pages_held pages_aborted pages_factory_failure pages_input pages_stopped pages_registration_close start_page start_page_failure
        pages_scope_commit pages_scope_recover pages_home pages_dialog observer_discarded commands_held
        commands_aborted suggestion_gate ela_held ela_indices ela_stack ela_compact ela_animation ela_animation_cancel
        values_held values_order values_stopped values_close values_clear values_reentry values_count values_bytes
        values_targets values_abort_failure values_discarded values_scope_commit values_scope_recover status_contributions)
plugin_runtime_desktop_hidpi(plugin_runtime_ui_publication_tests p5.ui_publication_start_page_hidpi start_page)
plugin_runtime_desktop_case(plugin_runtime_ui_publication_tests p5.ui_publication_start_page_125 start_page)
set_property(TEST p5.ui_publication_start_page_125 APPEND PROPERTY ENVIRONMENT "QT_SCALE_FACTOR=1.25")

plugin_runtime_desktop_suite(plugin_runtime_p3_acceptance_tests p3.acceptance SOURCES p3_acceptance.cpp
    LINKS plugin_runtime_config_ui WorkbenchHost::ConfigKernel WorkbenchHost::ConfigIoQt CASES invalid identity)
plugin_runtime_desktop_suite(plugin_runtime_config_management_tests p3.configuration_management SOURCES configuration_management.cpp
    LINKS plugin_runtime_config_ui WorkbenchHost::ConfigKernel WorkbenchHost::ConfigStoreQt
    CASES home disabled management stale home_stale unavailable session_expired binding queued_close reentry
        malformed layout card_windows add_instance edit_instance save_conflict dialog_lifetime provider_home_close provider_home_replace)
plugin_runtime_desktop_hidpi(plugin_runtime_config_management_tests p3.configuration_management_layout_hidpi layout)
plugin_runtime_desktop_suite(plugin_runtime_config_ui_tests p3.configuration_ui SOURCES configuration.cpp
    LINKS plugin_runtime_config_ui WorkbenchHost::ConfigKernel WorkbenchHost::ConfigStoreQt
    CASES workflow conflict stale reentry layout close_retry disk_changes editor_reentry feedback)
plugin_runtime_desktop_hidpi(plugin_runtime_config_ui_tests p3.configuration_ui_layout_hidpi layout)

if(WIN32)
    target_sources(plugin_runtime_ui_optimization_tests PRIVATE system_surfaces.cpp)
    target_link_libraries(plugin_runtime_ui_optimization_tests PRIVATE imm32 dwmapi)
    target_link_libraries(plugin_runtime_config_management_tests PRIVATE imm32)
    plugin_runtime_desktop_case(plugin_runtime_ui_optimization_tests ui.optimization_locked locked)
    plugin_runtime_desktop_case(plugin_runtime_ui_optimization_tests ui.optimization_transient_settings_lock transient_settings_lock)
    plugin_runtime_desktop_case(plugin_runtime_p3_acceptance_tests p3.acceptance_partial partial)
    plugin_runtime_desktop_case(plugin_runtime_p3_acceptance_tests p3.acceptance_shutdown shutdown)
    if(NOT CMAKE_CROSSCOMPILING)
        plugin_runtime_desktop_case(plugin_runtime_overview_tests p3.overview_controls_windows extensions)
        plugin_runtime_desktop_case(plugin_runtime_overview_tests p3.overview_search_windows searchMotion)
        plugin_runtime_desktop_case(plugin_runtime_overview_tests p3.overview_sort_windows timeSort)
        plugin_runtime_desktop_case(plugin_runtime_overview_tests p3.overview_window_surface_windows windowSurface)
        plugin_runtime_desktop_case(plugin_runtime_backdrop_tests p3.backdrop_progress_windows progress)
        plugin_runtime_desktop_case(plugin_runtime_backdrop_tests p3.backdrop_views_windows views)
        foreach(case IN ITEMS p3.overview_controls_windows p3.overview_search_windows p3.overview_sort_windows
                              p3.overview_window_surface_windows p3.backdrop_progress_windows p3.backdrop_views_windows)
            set_property(TEST ${case} APPEND PROPERTY ENVIRONMENT "QT_QPA_PLATFORM=windows")
            set_tests_properties(${case} PROPERTIES RUN_SERIAL TRUE)
        endforeach()
        plugin_runtime_desktop_case(plugin_runtime_ui_pages_tests p3.ui_pages_application_lifetime application_lifetime)
        set_property(TEST p3.ui_pages_application_lifetime APPEND PROPERTY ENVIRONMENT "QT_QPA_PLATFORM=windows")
        set_tests_properties(p3.ui_pages_application_lifetime PROPERTIES RUN_SERIAL TRUE)
        plugin_runtime_desktop_case(plugin_runtime_ui_optimization_tests ui.optimization_settings_ela_mica_lifecycle settings_ela_mica_lifecycle)
        set_property(TEST ui.optimization_settings_ela_mica_lifecycle APPEND PROPERTY ENVIRONMENT "QT_QPA_PLATFORM=windows")
        set_tests_properties(ui.optimization_settings_ela_mica_lifecycle PROPERTIES RUN_SERIAL TRUE)
        plugin_runtime_desktop_case(plugin_runtime_panel_tests p3.panel_themes_windows themes)
        set_tests_properties(p3.panel_themes_windows PROPERTIES TIMEOUT 40 RUN_SERIAL TRUE)
        set_property(TEST p3.panel_themes_windows APPEND PROPERTY ENVIRONMENT "QT_QPA_PLATFORM=windows")
        if(CMAKE_HOST_SYSTEM_VERSION VERSION_GREATER_EQUAL "10.0.22621")
            foreach(case IN ITEMS settings_direct_acrylic settings_policy_contrast settings_policy_transparency)
                plugin_runtime_desktop_case(plugin_runtime_ui_optimization_tests ui.optimization_${case} ${case})
                set_property(TEST ui.optimization_${case} APPEND PROPERTY ENVIRONMENT "QT_QPA_PLATFORM=windows")
                set_tests_properties(ui.optimization_${case} PROPERTIES RUN_SERIAL TRUE
                    SKIP_REGULAR_EXPRESSION "SKIP: desktop currently requires solid surfaces")
            endforeach()
        endif()
    endif()
endif()
