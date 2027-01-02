cmake_minimum_required(VERSION 3.16)
project(adamz_core VERSION 0.1.0 LANGUAGES CXX)

find_package(Threads REQUIRED)

option(ADAMZ_BUILD_TESTS "Build Adamz Core unit tests" ON)
option(ADAMZ_BUILD_FUZZERS "Build Clang libFuzzer targets" OFF)

add_library(adamz_core
    src/capability_registry.cpp
    ../diagnostics/src/boot_diagnostics.cpp
    ../diagnostics/src/rom_diagnostic_record.cpp
    ../diagnostics/src/posix_rom_diagnostic_spool.cpp
    ../diagnostics/src/posix_rom_diagnostic_importer.cpp
    ../diagnostics/src/posix_rom_diagnostic_archive_sink.cpp
    ../diagnostics/src/posix_rom_diagnostic_archive_reader.cpp
    ../diagnostics/src/posix_diagnostics_retention_manager.cpp
    ../diagnostics/src/rom_diagnostics_agent.cpp
    ../diagnostics/src/posix_rom_diagnostics_identity_provider.cpp
    ../diagnostics/src/posix_rom_diagnostics_install_id_provisioner.cpp
    ../diagnostics/src/rom_diagnostics_capture.cpp
    ../diagnostics/src/diagnostic_log_query.cpp
    ../diagnostics/src/diagnostic_log_service.cpp
    ../diagnostics/src/diagnostic_log_export.cpp
    ../diagnostics/src/posix_diagnostic_export_writer.cpp
    ../diagnostics/src/posix_boot_diagnostics_store.cpp
    ../diagnostics/src/posix_pstore_collector.cpp
    ../diagnostics/src/recovery_diagnostics_startup.cpp
    ../diagnostics/src/recovery_diagnostics_lifecycle.cpp
    ../diagnostics/src/recovery_diagnostics_runtime.cpp
    ../diagnostics/src/recovery_diagnostics_device_adapter.cpp
    ../recovery-bridge/src/guarded_bridge.cpp
    ../customization/src/theme_engine.cpp
    ../customization/src/theme_presets.cpp
    ../customization/src/theme_codec.cpp
    ../customization/src/settings_manager.cpp
    ../customization/src/settings_profiles.cpp
    ../customization/src/posix_theme_profile_store.cpp
    ../workflows/src/recovery_workflow.cpp
    ../workflows/src/reboot_manager.cpp
    ../ui-framework/src/glass_renderer.cpp
    ../ui-framework/src/navigation.cpp
    ../ui-framework/src/workflow_screens.cpp
    ../ui-framework/src/dashboard.cpp
    ../ui-framework/src/diagnostic_viewer.cpp
    ../ui-framework/src/logs_center.cpp
    ../ui-framework/src/localization.cpp
    ../ui-framework/src/locale_packs.cpp
    ../ui-framework/src/hardware_info.cpp
    ../ui-framework/src/linux_hardware_probe.cpp
    ../ui-framework/src/crash_report_formatter.cpp
    ../ui-framework/src/notification_center.cpp
    ../security/src/authorization.cpp
    ../security/src/audit_log.cpp
    ../security/src/posix_audit_sink.cpp
    ../plugin-runtime/src/plugin_runtime.cpp
    ../developer-studio/src/studio.cpp
    src/operation_state_machine.cpp
    src/operation_coordinator.cpp
    src/operation_monitor.cpp
    src/operation_journal.cpp
    src/task_manager.cpp
    src/posix_task_store.cpp
    src/recovery_session_manager.cpp
    src/posix_session_state_store.cpp
    ../storage/src/provider_registry.cpp
    ../storage/src/file_engine.cpp
    ../storage/src/mount_monitor.cpp
    ../storage/src/filesystem_provider.cpp
    ../storage/src/filesystem_management_service.cpp
    ../storage/src/posix_read_only_storage_provider.cpp
    ../storage/src/registered_storage_directory_provider.cpp
    ../storage/src/storage_overview.cpp
    ../storage/src/file_manager_presenter.cpp
    ../storage/src/posix_safe_file_ops.cpp
    ../storage/src/storage_health_monitor.cpp
    ../backup/src/partition_read_operation_gate.cpp
    ../backup/src/backup_preflight.cpp
    ../backup/src/backup_scheduler.cpp
    ../backup/src/posix_backup_schedule_store.cpp
    ../backup/src/backup_metadata_manager.cpp
    ../backup/src/posix_backup_metadata_store.cpp
    ../backup/src/streaming_backup_service.cpp
    ../backup/src/file_backup_service.cpp
    ../backup/src/file_backup_runtime.cpp
    ../backup/src/posix_file_backup_source.cpp
    ../backup/src/posix_file_backup_archive.cpp
    ../backup/src/posix_file_restore_service.cpp
    ../backup/src/authorization_file_restore_approval_gate.cpp
    ../backup/src/authorization_backup_create_approval_gate.cpp
    ../backup/src/registered_backup_archive_location_provider.cpp
    ../backup/src/registered_backup_mount_lifecycle.cpp
    ../backup/src/transactional_partition_restore_service.cpp
    ../backup/src/posix_backup_archive_store.cpp
    ../backup/src/backup_archive_startup_recovery.cpp
    ../backup/src/backup_mount_lifecycle.cpp
    ../backup/src/backup_mount_lifecycle_adapter.cpp
    ../backup/src/backup_mount_lifecycle_startup_coordinator.cpp
    ../backup/src/backup_runtime.cpp
    ../backup/src/backup_production_runtime.cpp
    ../install/src/install_preflight.cpp
    ../install/src/installation_history.cpp
    ../install/src/package_catalog.cpp
    ../install/src/package_header_inspector.cpp
    ../install/src/package_signature_verifier.cpp
    ../update/src/update_preflight.cpp
    ../update/src/update_package_verifier.cpp
    ../network/src/network_service.cpp
    ../network/src/cloud_transfer_engine.cpp
    ../remote/src/session_manager.cpp
    ../remote/src/transport_controls.cpp
    ../remote/src/terminal_session.cpp
    ../device-framework/src/partition_catalog.cpp
    ../device-framework/src/partition_discovery.cpp
    ../device-framework/src/verified_device_discovery.cpp
    ../device-framework/src/verified_catalog_backup_partition_source.cpp
    ../device-framework/src/verified_discovery_recovery_bridge.cpp
    ../device-framework/src/device_inspection.cpp
    ../device-framework/src/partition_slot_manager.cpp
    ../device-framework/src/compatibility_assessment.cpp
    ../device-framework/src/compatibility_operation_gate.cpp
    ../device-framework/src/linux_partition_provider.cpp
    ../device-framework/src/linux_sysfs_reader.cpp
    ../device-framework/src/device_tree_identity.cpp
    ../device-framework/src/device_identity_verifier.cpp
    ../device-framework/src/android_property_boot_identity.cpp
    ../device-framework/src/signed_profile_bundle.cpp
    ../device-framework/src/signed_profile_payload_decoder.cpp
    ../device-framework/src/profile_trust_store.cpp
    ../device-framework/src/android_monotonic_anchor.cpp
    ../device-framework/src/android_counter_qualification.cpp
    ../device-framework/src/android_counter_provisioning.cpp
    ../device-framework/src/posix_profile_trust_store_persistence.cpp
    ../device-framework/src/partition_mapping.cpp
    ../device-framework/src/partition_safety_guard.cpp
    ../device-framework/src/slot_topology.cpp
    ../device-framework/src/boot_control_metadata.cpp
    ../device-framework/src/profiled_boot_control_source.cpp
    ../device-framework/src/linux_read_only_partition_reader.cpp
    ../device-framework/src/current_catalog_block_device_resolver.cpp
    ../device-framework/src/linux_block_mapping_probe.cpp
    ../device-framework/src/live_linux_device_discovery.cpp
    ../device-framework/src/logical_metadata.cpp
    ../device-framework/src/logical_metadata_decoder.cpp
    ../device-framework/src/capability_discovery.cpp
)
target_include_directories(adamz_core PUBLIC
    include
    ../recovery-bridge/include
    ../security/include
    ../storage/include
    ../backup/include
    ../install/include
    ../update/include
    ../network/include
    ../plugin-runtime/include
    ../developer-studio/include
    ../remote/include
    ../diagnostics/include
    ../device-framework/include
    ../customization/include
    ../ui-framework/include
    ../workflows/include
)
target_compile_features(adamz_core PUBLIC cxx_std_17)
set_target_properties(adamz_core PROPERTIES CXX_EXTENSIONS OFF)

if(ADAMZ_BUILD_TESTS)
    enable_testing()
    add_executable(adamz_recovery_workflow_tests ../workflows/tests/recovery_workflow_tests.cpp)
    target_link_libraries(adamz_recovery_workflow_tests PRIVATE adamz_core)
    add_test(NAME adamz_recovery_workflow_tests COMMAND adamz_recovery_workflow_tests)

    add_executable(adamz_reboot_manager_tests ../workflows/tests/reboot_manager_tests.cpp)
    target_link_libraries(adamz_reboot_manager_tests PRIVATE adamz_core)
    add_test(NAME adamz_reboot_manager_tests COMMAND adamz_reboot_manager_tests)

    add_executable(adamz_theme_engine_tests ../customization/tests/theme_engine_tests.cpp)
    target_link_libraries(adamz_theme_engine_tests PRIVATE adamz_core)
    add_test(NAME adamz_theme_engine_tests COMMAND adamz_theme_engine_tests)

    add_executable(adamz_theme_presets_tests ../customization/tests/theme_presets_tests.cpp)
    target_link_libraries(adamz_theme_presets_tests PRIVATE adamz_core)
    add_test(NAME adamz_theme_presets_tests COMMAND adamz_theme_presets_tests)

    add_executable(adamz_theme_codec_tests ../customization/tests/theme_codec_tests.cpp)
    target_link_libraries(adamz_theme_codec_tests PRIVATE adamz_core)
    add_test(NAME adamz_theme_codec_tests COMMAND adamz_theme_codec_tests)

    add_executable(adamz_settings_manager_tests ../customization/tests/settings_manager_tests.cpp)
    target_link_libraries(adamz_settings_manager_tests PRIVATE adamz_core)
    add_test(NAME adamz_settings_manager_tests COMMAND adamz_settings_manager_tests)

    add_executable(adamz_settings_profiles_tests ../customization/tests/settings_profiles_tests.cpp)
    target_link_libraries(adamz_settings_profiles_tests PRIVATE adamz_core)
    add_test(NAME adamz_settings_profiles_tests COMMAND adamz_settings_profiles_tests)

    add_executable(adamz_posix_theme_profile_store_tests ../customization/tests/posix_theme_profile_store_tests.cpp)
    target_link_libraries(adamz_posix_theme_profile_store_tests PRIVATE adamz_core)
    add_test(NAME adamz_posix_theme_profile_store_tests COMMAND adamz_posix_theme_profile_store_tests)

    add_executable(adamz_workflow_screens_tests ../ui-framework/tests/workflow_screens_tests.cpp)
    target_link_libraries(adamz_workflow_screens_tests PRIVATE adamz_core)
    add_test(NAME adamz_workflow_screens_tests COMMAND adamz_workflow_screens_tests)

    add_executable(adamz_diagnostic_viewer_tests ../ui-framework/tests/diagnostic_viewer_tests.cpp)
    target_link_libraries(adamz_diagnostic_viewer_tests PRIVATE adamz_core)
    add_test(NAME adamz_diagnostic_viewer_tests COMMAND adamz_diagnostic_viewer_tests)
    add_executable(adamz_logs_center_tests ../ui-framework/tests/logs_center_tests.cpp)
    target_link_libraries(adamz_logs_center_tests PRIVATE adamz_core)
    add_test(NAME adamz_logs_center_tests COMMAND adamz_logs_center_tests)

    add_executable(adamz_glass_renderer_tests ../ui-framework/tests/glass_renderer_tests.cpp)
    target_link_libraries(adamz_glass_renderer_tests PRIVATE adamz_core)
    add_test(NAME adamz_glass_renderer_tests COMMAND adamz_glass_renderer_tests)

    add_executable(adamz_ui_framework_tests ../ui-framework/tests/ui_framework_tests.cpp)
    target_link_libraries(adamz_ui_framework_tests PRIVATE adamz_core)
    add_test(NAME adamz_ui_framework_tests COMMAND adamz_ui_framework_tests)

    add_executable(adamz_localization_tests ../ui-framework/tests/localization_tests.cpp)
    target_link_libraries(adamz_localization_tests PRIVATE adamz_core)
    add_test(NAME adamz_localization_tests COMMAND adamz_localization_tests)

    add_executable(adamz_locale_packs_tests ../ui-framework/tests/locale_packs_tests.cpp)
    target_link_libraries(adamz_locale_packs_tests PRIVATE adamz_core)
    add_test(NAME adamz_locale_packs_tests COMMAND adamz_locale_packs_tests)

    add_executable(adamz_hardware_info_tests ../ui-framework/tests/hardware_info_tests.cpp)
    target_link_libraries(adamz_hardware_info_tests PRIVATE adamz_core)
    add_test(NAME adamz_hardware_info_tests COMMAND adamz_hardware_info_tests)

    add_executable(adamz_linux_hardware_probe_tests ../ui-framework/tests/linux_hardware_probe_tests.cpp)
    target_link_libraries(adamz_linux_hardware_probe_tests PRIVATE adamz_core)
    add_test(NAME adamz_linux_hardware_probe_tests COMMAND adamz_linux_hardware_probe_tests)

    add_executable(adamz_crash_report_formatter_tests ../ui-framework/tests/crash_report_formatter_tests.cpp)
    target_link_libraries(adamz_crash_report_formatter_tests PRIVATE adamz_core)
    add_test(NAME adamz_crash_report_formatter_tests COMMAND adamz_crash_report_formatter_tests)

    add_executable(adamz_notification_center_tests ../ui-framework/tests/notification_center_tests.cpp)
    target_link_libraries(adamz_notification_center_tests PRIVATE adamz_core)
    add_test(NAME adamz_notification_center_tests COMMAND adamz_notification_center_tests)

    add_executable(adamz_plugin_runtime_tests ../plugin-runtime/tests/plugin_runtime_tests.cpp)
    target_link_libraries(adamz_plugin_runtime_tests PRIVATE adamz_core)
    add_test(NAME adamz_plugin_runtime_tests COMMAND adamz_plugin_runtime_tests)

    add_executable(adamz_posix_audit_sink_tests ../security/tests/posix_audit_sink_tests.cpp)
    target_link_libraries(adamz_posix_audit_sink_tests PRIVATE adamz_core)
    add_test(NAME adamz_posix_audit_sink_tests COMMAND adamz_posix_audit_sink_tests)

    add_executable(adamz_security_audit_tests ../security/tests/audit_log_tests.cpp)
    target_link_libraries(adamz_security_audit_tests PRIVATE adamz_core)
    add_test(NAME adamz_security_audit_tests COMMAND adamz_security_audit_tests)

    add_executable(adamz_developer_studio_tests ../developer-studio/tests/studio_tests.cpp)
    target_link_libraries(adamz_developer_studio_tests PRIVATE adamz_core)
    add_test(NAME adamz_developer_studio_tests COMMAND adamz_developer_studio_tests)

    add_executable(adamz_guarded_bridge_tests ../recovery-bridge/tests/guarded_bridge_tests.cpp)
    target_link_libraries(adamz_guarded_bridge_tests PRIVATE adamz_core)
    add_test(NAME adamz_guarded_bridge_tests COMMAND adamz_guarded_bridge_tests)

    add_executable(adamz_recovery_diagnostics_lifecycle_tests ../diagnostics/tests/recovery_diagnostics_lifecycle_tests.cpp)
    target_link_libraries(adamz_recovery_diagnostics_lifecycle_tests PRIVATE adamz_core)
    add_test(NAME adamz_recovery_diagnostics_lifecycle_tests COMMAND adamz_recovery_diagnostics_lifecycle_tests)

    add_executable(adamz_recovery_diagnostics_runtime_tests ../diagnostics/tests/recovery_diagnostics_runtime_tests.cpp)
    target_link_libraries(adamz_recovery_diagnostics_runtime_tests PRIVATE adamz_core)
    add_test(NAME adamz_recovery_diagnostics_runtime_tests COMMAND adamz_recovery_diagnostics_runtime_tests)

    add_executable(adamz_recovery_diagnostics_device_adapter_tests ../diagnostics/tests/recovery_diagnostics_device_adapter_tests.cpp)
    target_link_libraries(adamz_recovery_diagnostics_device_adapter_tests PRIVATE adamz_core)
    add_test(NAME adamz_recovery_diagnostics_device_adapter_tests COMMAND adamz_recovery_diagnostics_device_adapter_tests)

    add_executable(adamz_recovery_diagnostics_import_failure_tests ../diagnostics/tests/recovery_diagnostics_import_failure_tests.cpp)
    target_link_libraries(adamz_recovery_diagnostics_import_failure_tests PRIVATE adamz_core)
    add_test(NAME adamz_recovery_diagnostics_import_failure_tests COMMAND adamz_recovery_diagnostics_import_failure_tests)

    add_executable(adamz_recovery_diagnostics_startup_tests ../diagnostics/tests/recovery_diagnostics_startup_tests.cpp)
    target_link_libraries(adamz_recovery_diagnostics_startup_tests PRIVATE adamz_core)
    add_test(NAME adamz_recovery_diagnostics_startup_tests COMMAND adamz_recovery_diagnostics_startup_tests)

    add_executable(adamz_posix_pstore_collector_tests ../diagnostics/tests/posix_pstore_collector_tests.cpp)
    target_link_libraries(adamz_posix_pstore_collector_tests PRIVATE adamz_core)
    add_test(NAME adamz_posix_pstore_collector_tests COMMAND adamz_posix_pstore_collector_tests)

    add_executable(adamz_diagnostic_log_query_tests ../diagnostics/tests/diagnostic_log_query_tests.cpp)
    target_link_libraries(adamz_diagnostic_log_query_tests PRIVATE adamz_core)
    add_test(NAME adamz_diagnostic_log_query_tests COMMAND adamz_diagnostic_log_query_tests)

    add_executable(adamz_diagnostic_log_export_tests ../diagnostics/tests/diagnostic_log_export_tests.cpp)
    target_link_libraries(adamz_diagnostic_log_export_tests PRIVATE adamz_core)
    add_test(NAME adamz_diagnostic_log_export_tests COMMAND adamz_diagnostic_log_export_tests)

    add_executable(adamz_diagnostic_log_service_tests ../diagnostics/tests/diagnostic_log_service_tests.cpp)
    target_link_libraries(adamz_diagnostic_log_service_tests PRIVATE adamz_core)
    add_test(NAME adamz_diagnostic_log_service_tests COMMAND adamz_diagnostic_log_service_tests)

    add_executable(adamz_posix_boot_diagnostics_store_tests ../diagnostics/tests/posix_boot_diagnostics_store_tests.cpp)
    target_link_libraries(adamz_posix_boot_diagnostics_store_tests PRIVATE adamz_core)
    add_test(NAME adamz_posix_boot_diagnostics_store_tests COMMAND adamz_posix_boot_diagnostics_store_tests)

    add_executable(adamz_posix_rom_diagnostic_spool_tests ../diagnostics/tests/posix_rom_diagnostic_spool_tests.cpp)
    target_link_libraries(adamz_posix_rom_diagnostic_spool_tests PRIVATE adamz_core)
    add_test(NAME adamz_posix_rom_diagnostic_spool_tests COMMAND adamz_posix_rom_diagnostic_spool_tests)

    add_executable(adamz_posix_rom_diagnostic_importer_tests ../diagnostics/tests/posix_rom_diagnostic_importer_tests.cpp)
    target_link_libraries(adamz_posix_rom_diagnostic_importer_tests PRIVATE adamz_core)
    add_test(NAME adamz_posix_rom_diagnostic_importer_tests COMMAND adamz_posix_rom_diagnostic_importer_tests)

    add_executable(adamz_posix_diagnostics_retention_manager_tests ../diagnostics/tests/posix_diagnostics_retention_manager_tests.cpp)
    target_link_libraries(adamz_posix_diagnostics_retention_manager_tests PRIVATE adamz_core)
    add_test(NAME adamz_posix_diagnostics_retention_manager_tests COMMAND adamz_posix_diagnostics_retention_manager_tests)

    add_executable(adamz_posix_rom_diagnostic_archive_sink_tests ../diagnostics/tests/posix_rom_diagnostic_archive_sink_tests.cpp)
    target_link_libraries(adamz_posix_rom_diagnostic_archive_sink_tests PRIVATE adamz_core)
    add_test(NAME adamz_posix_rom_diagnostic_archive_sink_tests COMMAND adamz_posix_rom_diagnostic_archive_sink_tests)

    add_executable(adamz_posix_rom_diagnostic_archive_reader_tests ../diagnostics/tests/posix_rom_diagnostic_archive_reader_tests.cpp)
    target_link_libraries(adamz_posix_rom_diagnostic_archive_reader_tests PRIVATE adamz_core)
    add_test(NAME adamz_posix_rom_diagnostic_archive_reader_tests COMMAND adamz_posix_rom_diagnostic_archive_reader_tests)

    add_executable(adamz_posix_rom_diagnostics_identity_provider_tests ../diagnostics/tests/posix_rom_diagnostics_identity_provider_tests.cpp)
    target_link_libraries(adamz_posix_rom_diagnostics_identity_provider_tests PRIVATE adamz_core)
    add_test(NAME adamz_posix_rom_diagnostics_identity_provider_tests COMMAND adamz_posix_rom_diagnostics_identity_provider_tests)

    add_executable(adamz_rom_diagnostics_install_id_provisioner_tests ../diagnostics/tests/posix_rom_diagnostics_install_id_provisioner_tests.cpp)
    target_link_libraries(adamz_rom_diagnostics_install_id_provisioner_tests PRIVATE adamz_core)
    add_test(NAME adamz_rom_diagnostics_install_id_provisioner_tests COMMAND adamz_rom_diagnostics_install_id_provisioner_tests)

    add_executable(adamz_rom_diagnostics_capture_tests ../diagnostics/tests/rom_diagnostics_capture_tests.cpp)
    target_link_libraries(adamz_rom_diagnostics_capture_tests PRIVATE adamz_core)
    add_test(NAME adamz_rom_diagnostics_capture_tests COMMAND adamz_rom_diagnostics_capture_tests)

    add_executable(adamz_rom_diagnostics_agent_tests ../diagnostics/tests/rom_diagnostics_agent_tests.cpp)
    target_link_libraries(adamz_rom_diagnostics_agent_tests PRIVATE adamz_core)
    add_test(NAME adamz_rom_diagnostics_agent_tests COMMAND adamz_rom_diagnostics_agent_tests)

    add_executable(adamz_rom_diagnostic_record_tests ../diagnostics/tests/rom_diagnostic_record_tests.cpp)
    target_link_libraries(adamz_rom_diagnostic_record_tests PRIVATE adamz_core)
    add_test(NAME adamz_rom_diagnostic_record_tests COMMAND adamz_rom_diagnostic_record_tests)

    add_executable(adamz_boot_diagnostics_tests ../diagnostics/tests/boot_diagnostics_tests.cpp)
    target_link_libraries(adamz_boot_diagnostics_tests PRIVATE adamz_core)
    add_test(NAME adamz_boot_diagnostics_tests COMMAND adamz_boot_diagnostics_tests)

    add_executable(adamz_core_tests tests/core_tests.cpp)
    target_link_libraries(adamz_core_tests PRIVATE adamz_core)
    add_test(NAME adamz_core_tests COMMAND adamz_core_tests)

    add_executable(adamz_operation_journal_tests tests/operation_journal_tests.cpp)
    target_link_libraries(adamz_operation_journal_tests PRIVATE adamz_core)
    add_test(NAME adamz_operation_journal_tests COMMAND adamz_operation_journal_tests)

    add_executable(adamz_task_manager_tests tests/task_manager_tests.cpp)
    target_link_libraries(adamz_task_manager_tests PRIVATE adamz_core)
    add_test(NAME adamz_task_manager_tests COMMAND adamz_task_manager_tests)

    add_executable(adamz_posix_task_store_tests tests/posix_task_store_tests.cpp)
    target_link_libraries(adamz_posix_task_store_tests PRIVATE adamz_core)
    add_test(NAME adamz_posix_task_store_tests COMMAND adamz_posix_task_store_tests)

    add_executable(adamz_recovery_session_manager_tests tests/recovery_session_manager_tests.cpp)
    target_link_libraries(adamz_recovery_session_manager_tests PRIVATE adamz_core)
    add_test(NAME adamz_recovery_session_manager_tests COMMAND adamz_recovery_session_manager_tests)

    add_executable(adamz_posix_session_state_store_tests tests/posix_session_state_store_tests.cpp)
    target_link_libraries(adamz_posix_session_state_store_tests PRIVATE adamz_core)
    add_test(NAME adamz_posix_session_state_store_tests COMMAND adamz_posix_session_state_store_tests)

    add_executable(adamz_storage_file_engine_tests ../storage/tests/file_engine_tests.cpp)
    target_link_libraries(adamz_storage_file_engine_tests PRIVATE adamz_core)
    add_test(NAME adamz_storage_file_engine_tests COMMAND adamz_storage_file_engine_tests)

    add_executable(adamz_storage_mount_monitor_tests ../storage/tests/mount_monitor_tests.cpp)
    target_link_libraries(adamz_storage_mount_monitor_tests PRIVATE adamz_core)
    add_test(NAME adamz_storage_mount_monitor_tests COMMAND adamz_storage_mount_monitor_tests)

    add_executable(adamz_filesystem_provider_tests ../storage/tests/filesystem_provider_tests.cpp)
    target_link_libraries(adamz_filesystem_provider_tests PRIVATE adamz_core)
    add_test(NAME adamz_filesystem_provider_tests COMMAND adamz_filesystem_provider_tests)

    add_executable(adamz_filesystem_management_service_tests ../storage/tests/filesystem_management_service_tests.cpp)
    target_link_libraries(adamz_filesystem_management_service_tests PRIVATE adamz_core)
    add_test(NAME adamz_filesystem_management_service_tests COMMAND adamz_filesystem_management_service_tests)
    add_executable(adamz_posix_read_only_storage_provider_tests ../storage/tests/posix_read_only_storage_provider_tests.cpp)
    target_link_libraries(adamz_posix_read_only_storage_provider_tests PRIVATE adamz_core Threads::Threads)
    add_test(NAME adamz_posix_read_only_storage_provider_tests COMMAND adamz_posix_read_only_storage_provider_tests)

    add_executable(adamz_registered_storage_directory_provider_tests ../storage/tests/registered_storage_directory_provider_tests.cpp)
    target_link_libraries(adamz_registered_storage_directory_provider_tests PRIVATE adamz_core)
    add_test(NAME adamz_registered_storage_directory_provider_tests COMMAND adamz_registered_storage_directory_provider_tests)

    add_executable(adamz_storage_overview_tests ../storage/tests/storage_overview_tests.cpp)
    target_link_libraries(adamz_storage_overview_tests PRIVATE adamz_core)
    add_test(NAME adamz_storage_overview_tests COMMAND adamz_storage_overview_tests)

    add_executable(adamz_file_manager_presenter_tests ../storage/tests/file_manager_presenter_tests.cpp)
    target_link_libraries(adamz_file_manager_presenter_tests PRIVATE adamz_core)
    add_test(NAME adamz_file_manager_presenter_tests COMMAND adamz_file_manager_presenter_tests)

    add_executable(adamz_posix_safe_file_ops_tests ../storage/tests/posix_safe_file_ops_tests.cpp)
    target_link_libraries(adamz_posix_safe_file_ops_tests PRIVATE adamz_core)
    add_test(NAME adamz_posix_safe_file_ops_tests COMMAND adamz_posix_safe_file_ops_tests)

    add_executable(adamz_storage_health_monitor_tests ../storage/tests/storage_health_monitor_tests.cpp)
    target_link_libraries(adamz_storage_health_monitor_tests PRIVATE adamz_core)
    add_test(NAME adamz_storage_health_monitor_tests COMMAND adamz_storage_health_monitor_tests)

    add_executable(adamz_partition_read_operation_gate_tests ../backup/tests/partition_read_operation_gate_tests.cpp)
    target_link_libraries(adamz_partition_read_operation_gate_tests PRIVATE adamz_core Threads::Threads)
    add_test(NAME adamz_partition_read_operation_gate_tests COMMAND adamz_partition_read_operation_gate_tests)

    add_executable(adamz_backup_preflight_tests ../backup/tests/backup_preflight_tests.cpp)
    target_link_libraries(adamz_backup_preflight_tests PRIVATE adamz_core)
    add_test(NAME adamz_backup_preflight_tests COMMAND adamz_backup_preflight_tests)

    add_executable(adamz_backup_scheduler_tests ../backup/tests/backup_scheduler_tests.cpp)
    target_link_libraries(adamz_backup_scheduler_tests PRIVATE adamz_core)
    add_test(NAME adamz_backup_scheduler_tests COMMAND adamz_backup_scheduler_tests)

    add_executable(adamz_posix_backup_schedule_store_tests ../backup/tests/posix_backup_schedule_store_tests.cpp)
    target_link_libraries(adamz_posix_backup_schedule_store_tests PRIVATE adamz_core)
    add_test(NAME adamz_posix_backup_schedule_store_tests COMMAND adamz_posix_backup_schedule_store_tests)

    add_executable(adamz_backup_metadata_manager_tests ../backup/tests/backup_metadata_manager_tests.cpp)
    target_link_libraries(adamz_backup_metadata_manager_tests PRIVATE adamz_core)
    add_test(NAME adamz_backup_metadata_manager_tests COMMAND adamz_backup_metadata_manager_tests)

    add_executable(adamz_posix_backup_metadata_store_tests ../backup/tests/posix_backup_metadata_store_tests.cpp)
    target_link_libraries(adamz_posix_backup_metadata_store_tests PRIVATE adamz_core)
    add_test(NAME adamz_posix_backup_metadata_store_tests COMMAND adamz_posix_backup_metadata_store_tests)

    add_executable(adamz_authorization_backup_create_approval_gate_tests ../backup/tests/authorization_backup_create_approval_gate_tests.cpp)
    target_link_libraries(adamz_authorization_backup_create_approval_gate_tests PRIVATE adamz_core Threads::Threads)
    add_test(NAME adamz_authorization_backup_create_approval_gate_tests COMMAND adamz_authorization_backup_create_approval_gate_tests)

    add_executable(adamz_verified_catalog_backup_partition_source_tests ../device-framework/tests/verified_catalog_backup_partition_source_tests.cpp)
    target_link_libraries(adamz_verified_catalog_backup_partition_source_tests PRIVATE adamz_core Threads::Threads)
    add_test(NAME adamz_verified_catalog_backup_partition_source_tests COMMAND adamz_verified_catalog_backup_partition_source_tests)

    add_executable(adamz_streaming_backup_service_tests ../backup/tests/streaming_backup_service_tests.cpp)
    target_link_libraries(adamz_streaming_backup_service_tests PRIVATE adamz_core)
    add_test(NAME adamz_streaming_backup_service_tests COMMAND adamz_streaming_backup_service_tests)

    add_executable(adamz_posix_file_backup_archive_tests ../backup/tests/posix_file_backup_archive_tests.cpp)
    target_link_libraries(adamz_posix_file_backup_archive_tests PRIVATE adamz_core)
    add_test(NAME adamz_posix_file_backup_archive_tests COMMAND adamz_posix_file_backup_archive_tests)

    add_executable(adamz_posix_file_backup_source_tests ../backup/tests/posix_file_backup_source_tests.cpp)
    target_link_libraries(adamz_posix_file_backup_source_tests PRIVATE adamz_core)
    add_test(NAME adamz_posix_file_backup_source_tests COMMAND adamz_posix_file_backup_source_tests)

    add_executable(adamz_file_backup_service_tests ../backup/tests/file_backup_service_tests.cpp)
    target_link_libraries(adamz_file_backup_service_tests PRIVATE adamz_core)
    add_test(NAME adamz_file_backup_service_tests COMMAND adamz_file_backup_service_tests)

    add_executable(adamz_posix_file_backup_integration_tests ../backup/tests/posix_file_backup_integration_tests.cpp)
    target_link_libraries(adamz_posix_file_backup_integration_tests PRIVATE adamz_core)
    add_test(NAME adamz_posix_file_backup_integration_tests COMMAND adamz_posix_file_backup_integration_tests)

    add_executable(adamz_authorization_file_restore_approval_gate_tests ../backup/tests/authorization_file_restore_approval_gate_tests.cpp)
    target_link_libraries(adamz_authorization_file_restore_approval_gate_tests PRIVATE adamz_core)
    add_test(NAME adamz_authorization_file_restore_approval_gate_tests COMMAND adamz_authorization_file_restore_approval_gate_tests)

    add_executable(adamz_posix_file_restore_service_tests ../backup/tests/posix_file_restore_service_tests.cpp)
    target_link_libraries(adamz_posix_file_restore_service_tests PRIVATE adamz_core)
    add_test(NAME adamz_posix_file_restore_service_tests COMMAND adamz_posix_file_restore_service_tests)

    add_executable(adamz_file_backup_runtime_tests ../backup/tests/file_backup_runtime_tests.cpp)
    target_link_libraries(adamz_file_backup_runtime_tests PRIVATE adamz_core)
    add_test(NAME adamz_file_backup_runtime_tests COMMAND adamz_file_backup_runtime_tests)

    add_executable(adamz_registered_backup_archive_location_provider_tests ../backup/tests/registered_backup_archive_location_provider_tests.cpp)
    target_link_libraries(adamz_registered_backup_archive_location_provider_tests PRIVATE adamz_core)
    add_test(NAME adamz_registered_backup_archive_location_provider_tests COMMAND adamz_registered_backup_archive_location_provider_tests)

    add_executable(adamz_registered_backup_mount_lifecycle_tests ../backup/tests/registered_backup_mount_lifecycle_tests.cpp)
    target_link_libraries(adamz_registered_backup_mount_lifecycle_tests PRIVATE adamz_core)
    add_test(NAME adamz_registered_backup_mount_lifecycle_tests COMMAND adamz_registered_backup_mount_lifecycle_tests)

    add_executable(adamz_backup_production_runtime_tests ../backup/tests/backup_production_runtime_tests.cpp)
    target_link_libraries(adamz_backup_production_runtime_tests PRIVATE adamz_core)
    add_test(NAME adamz_backup_production_runtime_tests COMMAND adamz_backup_production_runtime_tests)

    add_executable(adamz_transactional_partition_restore_service_tests ../backup/tests/transactional_partition_restore_service_tests.cpp)
    target_link_libraries(adamz_transactional_partition_restore_service_tests PRIVATE adamz_core)
    add_test(NAME adamz_transactional_partition_restore_service_tests COMMAND adamz_transactional_partition_restore_service_tests)

    add_executable(adamz_posix_backup_archive_store_tests ../backup/tests/posix_backup_archive_store_tests.cpp)
    target_link_libraries(adamz_posix_backup_archive_store_tests PRIVATE adamz_core)
    add_test(NAME adamz_posix_backup_archive_store_tests COMMAND adamz_posix_backup_archive_store_tests)

    add_executable(adamz_backup_mount_lifecycle_startup_coordinator_tests ../backup/tests/backup_mount_lifecycle_startup_coordinator_tests.cpp)
    target_link_libraries(adamz_backup_mount_lifecycle_startup_coordinator_tests PRIVATE adamz_core)
    add_test(NAME adamz_backup_mount_lifecycle_startup_coordinator_tests COMMAND adamz_backup_mount_lifecycle_startup_coordinator_tests)
    add_executable(adamz_backup_runtime_tests ../backup/tests/backup_runtime_tests.cpp)
    target_link_libraries(adamz_backup_runtime_tests PRIVATE adamz_core)
    add_test(NAME adamz_backup_runtime_tests COMMAND adamz_backup_runtime_tests)

    add_executable(adamz_backup_mount_lifecycle_adapter_tests ../backup/tests/backup_mount_lifecycle_adapter_tests.cpp)
    target_link_libraries(adamz_backup_mount_lifecycle_adapter_tests PRIVATE adamz_core)
    add_test(NAME adamz_backup_mount_lifecycle_adapter_tests COMMAND adamz_backup_mount_lifecycle_adapter_tests)

    add_executable(adamz_backup_mount_lifecycle_tests ../backup/tests/backup_mount_lifecycle_tests.cpp)
    target_link_libraries(adamz_backup_mount_lifecycle_tests PRIVATE adamz_core)
    add_test(NAME adamz_backup_mount_lifecycle_tests COMMAND adamz_backup_mount_lifecycle_tests)

    add_executable(adamz_backup_archive_startup_recovery_tests ../backup/tests/backup_archive_startup_recovery_tests.cpp)
    target_link_libraries(adamz_backup_archive_startup_recovery_tests PRIVATE adamz_core)
    add_test(NAME adamz_backup_archive_startup_recovery_tests COMMAND adamz_backup_archive_startup_recovery_tests)

    add_executable(adamz_install_preflight_tests ../install/tests/install_preflight_tests.cpp)
    target_link_libraries(adamz_install_preflight_tests PRIVATE adamz_core)
    add_test(NAME adamz_install_preflight_tests COMMAND adamz_install_preflight_tests)

    add_executable(adamz_installation_history_tests ../install/tests/installation_history_tests.cpp)
    target_link_libraries(adamz_installation_history_tests PRIVATE adamz_core)
    add_test(NAME adamz_installation_history_tests COMMAND adamz_installation_history_tests)

    add_executable(adamz_package_catalog_tests ../install/tests/package_catalog_tests.cpp)
    target_link_libraries(adamz_package_catalog_tests PRIVATE adamz_core)
    add_test(NAME adamz_package_catalog_tests COMMAND adamz_package_catalog_tests)

    add_executable(adamz_package_header_inspector_tests ../install/tests/package_header_inspector_tests.cpp)
    target_link_libraries(adamz_package_header_inspector_tests PRIVATE adamz_core)
    add_test(NAME adamz_package_header_inspector_tests COMMAND adamz_package_header_inspector_tests)

    add_executable(adamz_package_signature_verifier_tests ../install/tests/package_signature_verifier_tests.cpp)
    target_link_libraries(adamz_package_signature_verifier_tests PRIVATE adamz_core)
    add_test(NAME adamz_package_signature_verifier_tests COMMAND adamz_package_signature_verifier_tests)

    add_executable(adamz_update_preflight_tests ../update/tests/update_preflight_tests.cpp)
    target_link_libraries(adamz_update_preflight_tests PRIVATE adamz_core)
    add_test(NAME adamz_update_preflight_tests COMMAND adamz_update_preflight_tests)

    add_executable(adamz_update_package_verifier_tests ../update/tests/update_package_verifier_tests.cpp)
    target_link_libraries(adamz_update_package_verifier_tests PRIVATE adamz_core)
    add_test(NAME adamz_update_package_verifier_tests COMMAND adamz_update_package_verifier_tests)

    add_executable(adamz_cloud_transfer_engine_tests ../network/tests/cloud_transfer_engine_tests.cpp)
    target_link_libraries(adamz_cloud_transfer_engine_tests PRIVATE adamz_core)
    add_test(NAME adamz_cloud_transfer_engine_tests COMMAND adamz_cloud_transfer_engine_tests)

    add_executable(adamz_remote_session_manager_tests ../remote/tests/session_manager_tests.cpp)
    target_link_libraries(adamz_remote_session_manager_tests PRIVATE adamz_core)
    add_test(NAME adamz_remote_session_manager_tests COMMAND adamz_remote_session_manager_tests)

    add_executable(adamz_transport_controls_tests ../remote/tests/transport_controls_tests.cpp)
    target_link_libraries(adamz_transport_controls_tests PRIVATE adamz_core)
    add_test(NAME adamz_transport_controls_tests COMMAND adamz_transport_controls_tests)

    add_executable(adamz_terminal_session_tests ../remote/tests/terminal_session_tests.cpp)
    target_link_libraries(adamz_terminal_session_tests PRIVATE adamz_core)
    add_test(NAME adamz_terminal_session_tests COMMAND adamz_terminal_session_tests)

    add_executable(adamz_network_service_tests ../network/tests/network_service_tests.cpp)
    target_link_libraries(adamz_network_service_tests PRIVATE adamz_core)
    add_test(NAME adamz_network_service_tests COMMAND adamz_network_service_tests)

    add_executable(adamz_partition_catalog_tests ../device-framework/tests/partition_catalog_tests.cpp)
    target_link_libraries(adamz_partition_catalog_tests PRIVATE adamz_core)
    add_test(NAME adamz_partition_catalog_tests COMMAND adamz_partition_catalog_tests)

    add_executable(adamz_partition_discovery_tests ../device-framework/tests/partition_discovery_tests.cpp)
    target_link_libraries(adamz_partition_discovery_tests PRIVATE adamz_core)
    add_test(NAME adamz_partition_discovery_tests COMMAND adamz_partition_discovery_tests)

    add_executable(adamz_verified_device_discovery_tests ../device-framework/tests/verified_device_discovery_tests.cpp)
    target_link_libraries(adamz_verified_device_discovery_tests PRIVATE adamz_core)
    add_test(NAME adamz_verified_device_discovery_tests COMMAND adamz_verified_device_discovery_tests)
    add_executable(adamz_verified_discovery_recovery_bridge_tests ../device-framework/tests/verified_discovery_recovery_bridge_tests.cpp)
    target_link_libraries(adamz_verified_discovery_recovery_bridge_tests PRIVATE adamz_core)
    add_test(NAME adamz_verified_discovery_recovery_bridge_tests COMMAND adamz_verified_discovery_recovery_bridge_tests)

    add_executable(adamz_partition_slot_manager_tests ../device-framework/tests/partition_slot_manager_tests.cpp)
    target_link_libraries(adamz_partition_slot_manager_tests PRIVATE adamz_core)
    add_test(NAME adamz_partition_slot_manager_tests COMMAND adamz_partition_slot_manager_tests)

    add_executable(adamz_device_inspection_tests ../device-framework/tests/device_inspection_tests.cpp)
    target_link_libraries(adamz_device_inspection_tests PRIVATE adamz_core)
    add_test(NAME adamz_device_inspection_tests COMMAND adamz_device_inspection_tests)

    add_executable(adamz_compatibility_assessment_tests ../device-framework/tests/compatibility_assessment_tests.cpp)
    target_link_libraries(adamz_compatibility_assessment_tests PRIVATE adamz_core)
    add_test(NAME adamz_compatibility_assessment_tests COMMAND adamz_compatibility_assessment_tests)

    add_executable(adamz_linux_partition_provider_tests ../device-framework/tests/linux_partition_provider_tests.cpp)
    target_link_libraries(adamz_linux_partition_provider_tests PRIVATE adamz_core)
    add_test(NAME adamz_linux_partition_provider_tests COMMAND adamz_linux_partition_provider_tests)

    add_executable(adamz_linux_sysfs_reader_tests ../device-framework/tests/linux_sysfs_reader_tests.cpp)
    target_link_libraries(adamz_linux_sysfs_reader_tests PRIVATE adamz_core)
    add_test(NAME adamz_linux_sysfs_reader_tests COMMAND adamz_linux_sysfs_reader_tests)

    add_executable(adamz_device_tree_identity_tests ../device-framework/tests/device_tree_identity_tests.cpp)
    target_link_libraries(adamz_device_tree_identity_tests PRIVATE adamz_core)
    add_test(NAME adamz_device_tree_identity_tests COMMAND adamz_device_tree_identity_tests)

    add_executable(adamz_device_identity_verifier_tests ../device-framework/tests/device_identity_verifier_tests.cpp)
    target_link_libraries(adamz_device_identity_verifier_tests PRIVATE adamz_core)
    add_test(NAME adamz_device_identity_verifier_tests COMMAND adamz_device_identity_verifier_tests)

    add_executable(adamz_android_property_boot_identity_tests ../device-framework/tests/android_property_boot_identity_tests.cpp)
    target_link_libraries(adamz_android_property_boot_identity_tests PRIVATE adamz_core)
    add_test(NAME adamz_android_property_boot_identity_tests COMMAND adamz_android_property_boot_identity_tests)

    add_executable(adamz_signed_profile_bundle_tests ../device-framework/tests/signed_profile_bundle_tests.cpp)
    target_link_libraries(adamz_signed_profile_bundle_tests PRIVATE adamz_core)
    add_test(NAME adamz_signed_profile_bundle_tests COMMAND adamz_signed_profile_bundle_tests)

    add_executable(adamz_signed_profile_payload_decoder_tests ../device-framework/tests/signed_profile_payload_decoder_tests.cpp)
    target_link_libraries(adamz_signed_profile_payload_decoder_tests PRIVATE adamz_core)
    add_test(NAME adamz_signed_profile_payload_decoder_tests COMMAND adamz_signed_profile_payload_decoder_tests)

    add_executable(adamz_posix_profile_trust_store_persistence_tests ../device-framework/tests/posix_profile_trust_store_persistence_tests.cpp)
    target_link_libraries(adamz_posix_profile_trust_store_persistence_tests PRIVATE adamz_core)
    add_test(NAME adamz_posix_profile_trust_store_persistence_tests COMMAND adamz_posix_profile_trust_store_persistence_tests)

    add_executable(adamz_profile_trust_store_tests ../device-framework/tests/profile_trust_store_tests.cpp)
    target_link_libraries(adamz_profile_trust_store_tests PRIVATE adamz_core)
    add_test(NAME adamz_profile_trust_store_tests COMMAND adamz_profile_trust_store_tests)

    add_executable(adamz_android_monotonic_anchor_tests ../device-framework/tests/android_monotonic_anchor_tests.cpp)
    target_link_libraries(adamz_android_monotonic_anchor_tests PRIVATE adamz_core)
    add_test(NAME adamz_android_monotonic_anchor_tests COMMAND adamz_android_monotonic_anchor_tests)

    add_executable(adamz_android_counter_qualification_tests ../device-framework/tests/android_counter_qualification_tests.cpp)
    target_link_libraries(adamz_android_counter_qualification_tests PRIVATE adamz_core)
    add_test(NAME adamz_android_counter_qualification_tests COMMAND adamz_android_counter_qualification_tests)

    add_executable(adamz_android_counter_provisioning_tests ../device-framework/tests/android_counter_provisioning_tests.cpp)
    target_link_libraries(adamz_android_counter_provisioning_tests PRIVATE adamz_core)
    add_test(NAME adamz_android_counter_provisioning_tests COMMAND adamz_android_counter_provisioning_tests)

    add_executable(adamz_partition_mapping_tests ../device-framework/tests/partition_mapping_tests.cpp)
    target_link_libraries(adamz_partition_mapping_tests PRIVATE adamz_core)
    add_test(NAME adamz_partition_mapping_tests COMMAND adamz_partition_mapping_tests)

    add_executable(adamz_partition_safety_guard_tests ../device-framework/tests/partition_safety_guard_tests.cpp)
    target_link_libraries(adamz_partition_safety_guard_tests PRIVATE adamz_core)
    add_test(NAME adamz_partition_safety_guard_tests COMMAND adamz_partition_safety_guard_tests)

    add_executable(adamz_slot_topology_tests ../device-framework/tests/slot_topology_tests.cpp)
    target_link_libraries(adamz_slot_topology_tests PRIVATE adamz_core)
    add_test(NAME adamz_slot_topology_tests COMMAND adamz_slot_topology_tests)

    add_executable(adamz_boot_control_metadata_tests ../device-framework/tests/boot_control_metadata_tests.cpp)
    target_link_libraries(adamz_boot_control_metadata_tests PRIVATE adamz_core)
    add_test(NAME adamz_boot_control_metadata_tests COMMAND adamz_boot_control_metadata_tests)

    add_executable(adamz_profiled_boot_control_source_tests ../device-framework/tests/profiled_boot_control_source_tests.cpp)
    target_link_libraries(adamz_profiled_boot_control_source_tests PRIVATE adamz_core)
    add_test(NAME adamz_profiled_boot_control_source_tests COMMAND adamz_profiled_boot_control_source_tests)

    add_executable(adamz_linux_read_only_partition_reader_tests ../device-framework/tests/linux_read_only_partition_reader_tests.cpp)
    target_link_libraries(adamz_linux_read_only_partition_reader_tests PRIVATE adamz_core)
    add_test(NAME adamz_linux_read_only_partition_reader_tests COMMAND adamz_linux_read_only_partition_reader_tests)

    add_executable(adamz_current_catalog_block_device_resolver_tests ../device-framework/tests/current_catalog_block_device_resolver_tests.cpp)
    target_link_libraries(adamz_current_catalog_block_device_resolver_tests PRIVATE adamz_core)
    add_test(NAME adamz_current_catalog_block_device_resolver_tests COMMAND adamz_current_catalog_block_device_resolver_tests)
    add_executable(adamz_live_linux_device_discovery_tests ../device-framework/tests/live_linux_device_discovery_tests.cpp)
    target_link_libraries(adamz_live_linux_device_discovery_tests PRIVATE adamz_core)
    add_test(NAME adamz_live_linux_device_discovery_tests COMMAND adamz_live_linux_device_discovery_tests)

    add_executable(adamz_linux_block_mapping_probe_tests ../device-framework/tests/linux_block_mapping_probe_tests.cpp)
    target_link_libraries(adamz_linux_block_mapping_probe_tests PRIVATE adamz_core)
    add_test(NAME adamz_linux_block_mapping_probe_tests COMMAND adamz_linux_block_mapping_probe_tests)

    add_executable(adamz_logical_metadata_tests ../device-framework/tests/logical_metadata_tests.cpp)
    target_link_libraries(adamz_logical_metadata_tests PRIVATE adamz_core)
    add_test(NAME adamz_logical_metadata_tests COMMAND adamz_logical_metadata_tests)

    add_executable(adamz_logical_metadata_decoder_tests ../device-framework/tests/logical_metadata_decoder_tests.cpp)
    target_link_libraries(adamz_logical_metadata_decoder_tests PRIVATE adamz_core)
    add_test(NAME adamz_logical_metadata_decoder_tests COMMAND adamz_logical_metadata_decoder_tests)

    add_executable(adamz_capability_discovery_tests ../device-framework/tests/capability_discovery_tests.cpp)
    target_link_libraries(adamz_capability_discovery_tests PRIVATE adamz_core)
    add_test(NAME adamz_capability_discovery_tests COMMAND adamz_capability_discovery_tests)

    add_executable(adamz_storage_registry_tests ../storage/tests/provider_registry_tests.cpp)
    target_link_libraries(adamz_storage_registry_tests PRIVATE adamz_core)
    add_test(NAME adamz_storage_registry_tests COMMAND adamz_storage_registry_tests)
endif()

if(ADAMZ_BUILD_FUZZERS)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        message(FATAL_ERROR "ADAMZ_BUILD_FUZZERS requires Clang with libFuzzer support")
    endif()
    target_compile_options(adamz_core PRIVATE
        -fsanitize=fuzzer-no-link,address,undefined
        -fno-omit-frame-pointer
    )
    add_executable(adamz_liblp_decoder_fuzzer
        ../device-framework/fuzz/logical_metadata_decoder_fuzzer.cpp
    )
    target_link_libraries(adamz_liblp_decoder_fuzzer PRIVATE adamz_core)
    target_compile_options(adamz_liblp_decoder_fuzzer PRIVATE
        -fsanitize=fuzzer,address,undefined
        -fno-omit-frame-pointer
    )
    target_link_options(adamz_liblp_decoder_fuzzer PRIVATE
        -fsanitize=fuzzer,address,undefined
    )
endif()
