cmake_minimum_required(VERSION 3.24)

project(LiveGame VERSION 1.0.0 LANGUAGES CXX)

include(GNUInstallDirs)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
    message(FATAL_ERROR "In-source builds are not supported. Configure with -S . -B <build-dir> or use the msvc-qt-debug preset.")
endif()

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Gui Widgets Network)

option(LIVEGAME_EXPERIMENTAL_REALTIME_STT "Build experimental Realtime STT targets and runtime hooks" OFF)
find_package(Qt6WebSockets CONFIG QUIET)
set(LIVEGAME_HAS_QT_WEBSOCKETS 0)
set(LIVEGAME_WEBSOCKETS_LIB "")
if(TARGET Qt6::WebSockets)
    set(LIVEGAME_HAS_QT_WEBSOCKETS 1)
    set(LIVEGAME_WEBSOCKETS_LIB Qt6::WebSockets)
    message(STATUS "Qt WebSockets found; StreamingTranscriptAuthority enabled.")
else()
    message(STATUS "Qt WebSockets not found; StreamingTranscriptAuthority disabled. LegacyBatch remains available.")
endif()

set(LIVEGAME_SOURCES
    src/app/main.cpp
    src/audio/audio_ring_buffer.cpp
    src/audio/audio_ring_buffer.h
    src/audio/audio_frontend_analyzer.cpp
    src/audio/audio_frontend_analyzer.h
    src/auth/firebase_auth.cpp
    src/auth/firebase_auth.h
    src/auth/backend_auth_client.cpp
    src/auth/backend_auth_client.h
    src/auth/auth_token_store.cpp
    src/auth/auth_token_store.h
    src/auth/email_sender.cpp
    src/auth/email_sender.h
    src/audio/speech_segmenter.cpp
    src/audio/speech_segmenter.h
    src/audio/voice_focused_audio_preprocessor.cpp
    src/audio/voice_focused_audio_preprocessor.h
    src/audio/wasapi_loopback_capture.cpp
    src/audio/wasapi_loopback_capture.h
    src/core/app_controller.cpp
    src/core/app_controller_lifecycle.cpp
    src/core/app_controller_workers.cpp
    src/core/app_controller_audio.cpp
    src/core/app_controller_stt.cpp
    src/core/app_controller_translation.cpp
    src/core/app_controller_refinement.cpp
    src/core/app_controller_overlay.cpp
    src/core/app_controller_diagnostics.cpp
    src/core/app_controller_visual.cpp
    src/core/app_controller_context.cpp
    src/core/app_controller.h
    src/core/complete_utterance_authority.cpp
    src/core/complete_utterance_authority.h
    src/core/config_manager.cpp
    src/core/config_manager.h
    src/core/feature_flags.cpp
    src/core/feature_flags.h
    src/feed/game_memory_ingestion_model.cpp
    src/feed/game_memory_ingestion_model.h
    src/feed/game_memory_model.cpp
    src/feed/game_memory_model.h
    src/feed/game_memory_prompt_payload_model.cpp
    src/feed/game_memory_prompt_payload_model.h
    src/feed/game_memory_read_model.cpp
    src/feed/game_memory_read_model.h
    src/feed/game_memory_record.h
    src/feed/game_memory_retrieval_policy_model.cpp
    src/feed/game_memory_retrieval_policy_model.h
    src/feed/game_memory_runtime_pipeline.cpp
    src/feed/game_memory_runtime_pipeline.h
    src/feed/game_memory_runtime_pipeline_provider.cpp
    src/feed/game_memory_runtime_pipeline_provider.h
    src/feed/game_memory_runtime_eligibility_model.cpp
    src/feed/game_memory_runtime_eligibility_model.h
    src/feed/game_memory_store.cpp
    src/feed/game_memory_store.h
    src/feed/translation_correction_conflict_model.cpp
    src/feed/translation_correction_conflict_model.h
    src/feed/translation_correction_entry.h
    src/feed/translation_correction_capture.h
    src/feed/translation_correction_history_entry.h
    src/feed/translation_correction_history_model.cpp
    src/feed/translation_correction_history_model.h
    src/feed/translation_correction_history_store.cpp
    src/feed/translation_correction_history_store.h
    src/feed/translation_correction_memory_approval_entry.h
    src/feed/translation_correction_memory_approval_model.cpp
    src/feed/translation_correction_memory_approval_model.h
    src/feed/translation_correction_memory_approval_store.cpp
    src/feed/translation_correction_memory_approval_store.h
    src/feed/translation_correction_memory_candidate_entry.h
    src/feed/translation_correction_memory_candidate_model.cpp
    src/feed/translation_correction_memory_candidate_model.h
    src/feed/translation_correction_memory_candidate_store.cpp
    src/feed/translation_correction_memory_candidate_store.h
    src/feed/translation_correction_memory_text_resolver.cpp
    src/feed/translation_correction_memory_text_resolver.h
    src/feed/translation_correction_model.cpp
    src/feed/translation_correction_model.h
    src/feed/translation_correction_phrase_identity_model.cpp
    src/feed/translation_correction_phrase_identity_model.h
    src/feed/translation_correction_privacy_action.h
    src/feed/translation_correction_privacy_action_model.cpp
    src/feed/translation_correction_privacy_action_model.h
    src/feed/translation_correction_review_decision_entry.h
    src/feed/translation_correction_review_decision_model.cpp
    src/feed/translation_correction_review_decision_model.h
    src/feed/translation_correction_review_decision_store.cpp
    src/feed/translation_correction_review_decision_store.h
    src/feed/translation_correction_review_model.cpp
    src/feed/translation_correction_review_model.h
    src/feed/translation_correction_review_queue_model.cpp
    src/feed/translation_correction_review_queue_model.h
    src/feed/translation_correction_review_state.h
    src/feed/translation_correction_scope_gate_model.cpp
    src/feed/translation_correction_scope_gate_model.h
    src/feed/translation_correction_store.cpp
    src/feed/translation_correction_store.h
    src/feed/translation_feed_entry.h
    src/feed/translation_feed_model.cpp
    src/feed/translation_feed_model.h
    src/feed/translation_feed_read_model.cpp
    src/feed/translation_feed_read_model.h
    src/feed/translation_feed_store.cpp
    src/feed/translation_feed_store.h
    src/feed/translation_feed_ui_adapter.cpp
    src/feed/translation_feed_ui_adapter.h
    src/core/continuous_speech_source_assembler.cpp
    src/core/continuous_speech_source_assembler.h
    src/core/dialogue_display_commit_gate.cpp
    src/core/dialogue_display_commit_gate.h
    src/core/dialogue_attribution_engine.cpp
    src/core/dialogue_attribution_engine.h
    src/core/subtitle_publisher_migration_controller.cpp
    src/core/subtitle_publisher_migration_controller.h
    src/context/game_context_orchestrator.cpp
    src/context/game_context_orchestrator.h
    src/context/background_intelligence_service.cpp
    src/context/background_intelligence_service.h
    src/context/context_ai_client.cpp
    src/context/context_ai_client.h
    src/context/game_story_brief_client.cpp
    src/context/game_story_brief_client.h
    src/context/game_window_capture_service.cpp
    src/context/game_window_capture_service.h
    src/context/game_story_brief_service.cpp
    src/context/game_story_brief_service.h
    src/context/quest_objective_extractor.cpp
    src/context/quest_objective_extractor.h
    src/context/quest_ocr_reader.cpp
    src/context/quest_ocr_reader.h
    src/context/quest_ocr_service.cpp
    src/context/quest_ocr_service.h
    src/context/quest_explanation_grounding.cpp
    src/context/quest_help_client.cpp
    src/context/quest_help_client.h
    src/context/quest_help_service.cpp
    src/context/quest_help_service.h
    src/context/quest_search_query_builder.cpp
    src/context/quest_search_query_builder.h
    src/context/guide_types.h
    src/context/game_detector.cpp
    src/context/game_detector.h
    src/context/intelligence_context.h
    src/context/game_profile.cpp
    src/context/game_profile.h
    src/context/game_profile_manager.cpp
    src/context/game_profile_manager.h
    src/context/game_registry.cpp
    src/context/game_registry.h
    src/context/runtime_term_memory.cpp
    src/context/runtime_term_memory.h
    src/context/session_intelligence_state.cpp
    src/context/session_intelligence_state.h
    src/character_intelligence/game_context_detector.cpp
    src/character_intelligence/game_context_detector.h
    src/character_intelligence/livegame_context_state.cpp
    src/character_intelligence/livegame_context_state.h
    src/character_intelligence/uid_account_builder/account_character_build_evaluator.cpp
    src/character_intelligence/uid_account_builder/account_character_build_evaluator.h
    src/character_intelligence/uid_account_builder/livegame_cloud_uid_account_resolver.cpp
    src/character_intelligence/uid_account_builder/livegame_cloud_uid_account_resolver.h
    src/character_intelligence/uid_account_builder/uid_account_builder_service.cpp
    src/character_intelligence/uid_account_builder/uid_account_builder_service.h
    src/character_intelligence/uid_account_builder/uid_account_resolver.cpp
    src/character_intelligence/uid_account_builder/uid_account_resolver.h
    src/character_intelligence/uid_account_builder/uid_account_types.cpp
    src/character_intelligence/uid_account_builder/uid_account_types.h
    src/localization_pack/localization_pack.cpp
    src/localization_pack/localization_pack.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/live_translation_policy.cpp
    src/core/live_translation_policy.h
    src/core/non_speech_dialogue_classifier.cpp
    src/core/non_speech_dialogue_classifier.h
    src/core/openai_model_config.cpp
    src/core/openai_model_config.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/non_replaying_typewriter_composer.cpp
    src/core/non_replaying_typewriter_composer.h
    src/core/progressive_translation_scheduler.cpp
    src/core/progressive_translation_scheduler.h
    src/core/progressive_sentence_boundary_detector.cpp
    src/core/progressive_sentence_boundary_detector.h
    src/core/progressive_utterance_accumulator.cpp
    src/core/progressive_utterance_accumulator.h
    src/core/progressive_preview_controller.cpp
    src/core/progressive_preview_controller.h
    src/core/product_preferences.cpp
    src/core/product_preferences.h
    src/core/session_state.cpp
    src/core/session_state.h
    src/core/source_commit_gate.cpp
    src/core/source_commit_gate.h
    src/core/source_transcript_quality_gate.cpp
    src/core/source_transcript_quality_gate.h
    src/core/speech_pipeline_stabilizer.cpp
    src/core/speech_pipeline_stabilizer.h
    src/core/stt_sanity_guard.cpp
    src/core/stt_sanity_guard.h
    src/core/types.h
    src/core/utility.cpp
    src/core/utility.h
    src/stt/openai_speech_provider.cpp
    src/stt/openai_speech_provider.h
    src/stt/speech_to_text_engine.cpp
    src/stt/speech_to_text_engine.h
    src/streaming/AudioFrameNormalizer.cpp
    src/streaming/AudioFrameNormalizer.hpp
    src/streaming/LiveStreamingEngine.cpp
    src/streaming/LiveStreamingEngine.hpp
    src/streaming/OpenAIRealtimeTranscriptionClient.cpp
    src/streaming/OpenAIRealtimeTranscriptionClient.hpp
    src/streaming/StablePrefixDetector.cpp
    src/streaming/StablePrefixDetector.hpp
    src/streaming/StreamingArabicTranslationScheduler.cpp
    src/streaming/StreamingArabicTranslationScheduler.hpp
    src/streaming/StreamingE2EMetrics.cpp
    src/streaming/StreamingE2EMetrics.hpp
    src/streaming/StreamingOverlaySubtitleModel.cpp
    src/streaming/StreamingOverlaySubtitleModel.hpp
    src/streaming/StreamingTranscriptAuthority.cpp
    src/streaming/StreamingTranscriptAuthority.hpp
    src/streaming/StreamingTransport.cpp
    src/streaming/StreamingTransport.hpp
    src/streaming/StreamingTypes.hpp
    src/streaming/TranscriptDeltaAssembler.cpp
    src/streaming/TranscriptDeltaAssembler.hpp
    src/translation/arabic_name_renderer.cpp
    src/translation/arabic_name_renderer.h
    src/translation/arabic_grammar_guard.cpp
    src/translation/arabic_grammar_guard.h
    src/translation/arabic_subtitle_formatter.cpp
    src/translation/arabic_subtitle_formatter.h
    src/translation/arabic_quality_gate.cpp
    src/translation/arabic_quality_gate.h
    src/translation/gaming_context_engine.cpp
    src/translation/gaming_context_engine.h
    src/translation/openai_arabic_refiner.cpp
    src/translation/openai_arabic_refiner.h
    src/translation/openai_translator.cpp
    src/translation/openai_translator.h
    src/translation/proper_noun_dictionary.cpp
    src/translation/proper_noun_dictionary.h
    src/translation/proper_noun_engine.cpp
    src/translation/proper_noun_engine.h
    src/translation/terminology_dictionary.cpp
    src/translation/terminology_dictionary.h
    src/translation/translation_context_builder.cpp
    src/translation/translation_context_builder.h
    src/visual/openai_vision_text_extractor.cpp
    src/visual/openai_vision_text_extractor.h
    src/visual/visual_capture_service.cpp
    src/visual/visual_capture_service.h
    src/visual/visual_change_detector.cpp
    src/visual/visual_change_detector.h
    src/visual/visual_frame.h
    src/visual/visual_region.cpp
    src/visual/visual_region.h
    src/visual/visual_region_detector.cpp
    src/visual/visual_region_detector.h
    src/visual/visual_text_extractor.h
    src/ui/main_window.cpp
    src/ui/main_window.h
    src/ui/quest_assist_arabic_text_guard.cpp
    src/ui/quest_assist_arabic_text_guard.h
    src/ui/quest_assist_card_state.h
    src/ui/quest_assist_controller.cpp
    src/ui/quest_assist_controller.h
    src/ui/quest_assist_localizer.cpp
    src/ui/quest_assist_localizer.h
    src/ui/quest_assist_overlay_window.cpp
    src/ui/quest_assist_overlay_window.h
    src/ui/modern_window_chrome.cpp
    src/ui/modern_window_chrome.h
    src/ui/windows_window_chrome.cpp
    src/ui/windows_window_chrome.h
    src/ui/chameleon_mode_controller.cpp
    src/ui/chameleon_mode_controller.h
    src/ui/chameleon_theme_registry.cpp
    src/ui/chameleon_theme_registry.h
    src/ui/character_lab_view.cpp
    src/ui/character_lab_view.h
    src/ui/game_story_brief_dialog.cpp
    src/ui/game_story_brief_dialog.h
    src/ui/game_packs_view.cpp
    src/ui/game_packs_view.h
    src/ui/account_dialog.cpp
    src/ui/account_dialog.h
    src/ui/lightweight_character_animation.cpp
    src/ui/lightweight_character_animation.h
    src/ui/livegame_desktop_widgets.cpp
    src/ui/livegame_desktop_widgets.h
    src/ui/nyra/nyra_controller.cpp
    src/ui/nyra/nyra_controller.h
    src/ui/nyra/nyra_identity_pack.cpp
    src/ui/nyra/nyra_identity_pack.h
    src/ui/nyra/nyra_motion_engine.cpp
    src/ui/nyra/nyra_motion_engine.h
    src/ui/nyra/nyra_presence_widget.cpp
    src/ui/nyra/nyra_presence_widget.h
    src/ui/nyra/nyra_state.h
    src/ui/quest_help_dialog.cpp
    src/ui/quest_help_dialog.h
    src/ui/mascot_art_widget.cpp
    src/ui/mascot_art_widget.h
    src/ui/overlay_theme.cpp
    src/ui/overlay_theme.h
    src/ui/overlay_theme_preview_widget.cpp
    src/ui/overlay_theme_preview_widget.h
    src/ui/overlay_host/committed_subtitle_publisher_adapter.cpp
    src/ui/overlay_host/committed_subtitle_publisher_adapter.h
    src/ui/overlay_host/input_transparency_controller.cpp
    src/ui/overlay_host/input_transparency_controller.h
    src/ui/overlay_host/overlay_dual_render_comparison.cpp
    src/ui/overlay_host/overlay_dual_render_comparison.h
    src/ui/overlay_host/overlay_diagnostic_widget_shell.cpp
    src/ui/overlay_host/overlay_diagnostic_widget_shell.h
    src/ui/overlay_host/overlay_host.cpp
    src/ui/overlay_host/overlay_host.h
    src/ui/overlay_host/overlay_host_runtime_diagnostics.h
    src/ui/overlay_host/production_subtitle_widget.cpp
    src/ui/overlay_host/production_subtitle_widget.h
    src/ui/overlay_host/quest_assist_widget_adapter.cpp
    src/ui/overlay_host/quest_assist_widget_adapter.h
    src/ui/overlay_host/quest_assist_widget.cpp
    src/ui/overlay_host/quest_assist_widget.h
    src/ui/overlay_host/overlay_shadow_diagnostics_control.cpp
    src/ui/overlay_host/overlay_shadow_diagnostics_control.h
    src/ui/overlay_host/overlay_shadow_diagnostics_internal_toggle.cpp
    src/ui/overlay_host/overlay_shadow_diagnostics_internal_toggle.h
    src/ui/overlay_host/overlay_shadow_diagnostics_internal_session.cpp
    src/ui/overlay_host/overlay_shadow_diagnostics_internal_session.h
    src/ui/overlay_host/overlay_subtitle_shadow_copy_bridge.cpp
    src/ui/overlay_host/overlay_subtitle_shadow_copy_bridge.h
    src/ui/overlay_host/overlay_subtitle_shadow_observer.cpp
    src/ui/overlay_host/overlay_subtitle_shadow_observer.h
    src/ui/overlay_host/overlay_subtitle_widget_shell.cpp
    src/ui/overlay_host/overlay_subtitle_widget_shell.h
    src/ui/overlay_host/overlay_widget.h
    src/ui/overlay_host/overlay_widget_descriptor.cpp
    src/ui/overlay_host/overlay_widget_descriptor.h
    src/ui/overlay_host/overlay_widget_layout_manager.cpp
    src/ui/overlay_host/overlay_widget_layout_manager.h
    src/ui/overlay_host/overlay_widget_registry.cpp
    src/ui/overlay_host/overlay_widget_registry.h
    src/ui/overlay_host/overlay_widget_settings_store.cpp
    src/ui/overlay_host/overlay_widget_settings_store.h
    src/ui/overlay_host/overlay_widget_z_order_manager.cpp
    src/ui/overlay_host/overlay_widget_z_order_manager.h
    src/ui/overlay_host/subtitle_migration_geometry_policy.cpp
    src/ui/overlay_host/subtitle_migration_geometry_policy.h
    src/ui/overlay_host/translation_feed_mini_widget.cpp
    src/ui/overlay_host/translation_feed_mini_widget.h
    src/ui/overlay_progressive_rebase.cpp
    src/ui/overlay_progressive_rebase.h
    src/ui/overlay_window.cpp
    src/ui/overlay_window.h
    src/ui/subtitle_composer.cpp
    src/ui/subtitle_composer.h
    src/ui/theme/MedievalTheme.cpp
    src/ui/theme/MedievalTheme.hpp
    src/ui/theme/LiveGameDesignTokens.cpp
    src/ui/theme/LiveGameDesignTokens.hpp
    src/ui/theme/NineSlicePainter.cpp
    src/ui/theme/NineSlicePainter.hpp
    src/ui/theme/PixelTheme.cpp
    src/ui/theme/PixelTheme.hpp
    src/ui/ui_guide_view.cpp
    src/ui/guide_view.h
    src/ui/widgets/MedievalButton.cpp
    src/ui/widgets/MedievalButton.hpp
    src/ui/widgets/MedievalPanel.cpp
    src/ui/widgets/MedievalPanel.hpp
    src/ui/widgets/LiveGameButton.cpp
    src/ui/widgets/LiveGameButton.hpp
    src/ui/widgets/LiveGameSurface.cpp
    src/ui/widgets/LiveGameSurface.hpp
    src/ui/widgets/PixelButton.cpp
    src/ui/widgets/PixelButton.hpp
    src/ui/widgets/PixelPanel.cpp
    src/ui/widgets/PixelPanel.hpp
    src/ui/login_dialog.cpp
    src/ui/login_dialog.h
    src/ui/subscription_dialog.cpp
    src/ui/subscription_dialog.h
    resources/resources.qrc
)

if(LIVEGAME_EXPERIMENTAL_REALTIME_STT)
    list(APPEND LIVEGAME_SOURCES
        src/stt/realtime_audio_converter.cpp
        src/stt/realtime_audio_converter.h
        src/stt/realtime_transcription_client.cpp
        src/stt/realtime_transcription_client.h
    )
endif()

if(WIN32)
    list(APPEND LIVEGAME_SOURCES resources/livegame.rc)
endif()

qt_add_executable(LiveGame WIN32 ${LIVEGAME_SOURCES})

qt_add_executable(LiveGameOverlayWidgetSystemProductionEnablementProbe
    scratch/overlay_widget_system_production_enablement_probe.cpp
    src/core/dialogue_display_commit_gate.cpp
    src/core/dialogue_display_commit_gate.h
    src/core/feature_flags.cpp
    src/core/feature_flags.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/utility.cpp
    src/core/utility.h
    src/feed/translation_feed_entry.h
    src/ui/overlay_host/input_transparency_controller.cpp
    src/ui/overlay_host/input_transparency_controller.h
    src/ui/overlay_host/overlay_host.cpp
    src/ui/overlay_host/overlay_host.h
    src/ui/overlay_host/overlay_host_runtime_diagnostics.h
    src/ui/overlay_host/overlay_subtitle_widget_shell.cpp
    src/ui/overlay_host/overlay_subtitle_widget_shell.h
    src/ui/overlay_host/overlay_widget.h
    src/ui/overlay_host/overlay_widget_descriptor.cpp
    src/ui/overlay_host/overlay_widget_descriptor.h
    src/ui/overlay_host/overlay_widget_layout_manager.cpp
    src/ui/overlay_host/overlay_widget_layout_manager.h
    src/ui/overlay_host/overlay_widget_registry.cpp
    src/ui/overlay_host/overlay_widget_registry.h
    src/ui/overlay_host/overlay_widget_settings_store.cpp
    src/ui/overlay_host/overlay_widget_settings_store.h
    src/ui/overlay_host/overlay_widget_z_order_manager.cpp
    src/ui/overlay_host/overlay_widget_z_order_manager.h
    src/ui/overlay_host/production_subtitle_widget.cpp
    src/ui/overlay_host/production_subtitle_widget.h
    src/ui/overlay_host/quest_assist_widget_adapter.cpp
    src/ui/overlay_host/quest_assist_widget_adapter.h
    src/ui/overlay_host/quest_assist_widget.cpp
    src/ui/overlay_host/quest_assist_widget.h
    src/ui/overlay_host/translation_feed_mini_widget.cpp
    src/ui/overlay_host/translation_feed_mini_widget.h
    src/ui/quest_assist_card_state.h)
target_include_directories(LiveGameOverlayWidgetSystemProductionEnablementProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(LiveGameOverlayWidgetSystemProductionEnablementProbe PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets)

qt_add_executable(LiveGameOverlayWidgetsControlledBetaValidationProbe
    scratch/overlay_widgets_controlled_beta_validation_probe.cpp
    src/core/feature_flags.cpp
    src/core/feature_flags.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/utility.cpp
    src/core/utility.h
    src/ui/overlay_host/input_transparency_controller.cpp
    src/ui/overlay_host/input_transparency_controller.h
    src/ui/overlay_host/overlay_host.cpp
    src/ui/overlay_host/overlay_host.h
    src/ui/overlay_host/overlay_host_runtime_diagnostics.h
    src/ui/overlay_host/overlay_subtitle_widget_shell.cpp
    src/ui/overlay_host/overlay_subtitle_widget_shell.h
    src/ui/overlay_host/overlay_widget.h
    src/ui/overlay_host/overlay_widget_descriptor.cpp
    src/ui/overlay_host/overlay_widget_descriptor.h
    src/ui/overlay_host/overlay_widget_layout_manager.cpp
    src/ui/overlay_host/overlay_widget_layout_manager.h
    src/ui/overlay_host/overlay_widget_registry.cpp
    src/ui/overlay_host/overlay_widget_registry.h
    src/ui/overlay_host/overlay_widget_settings_store.cpp
    src/ui/overlay_host/overlay_widget_settings_store.h
    src/ui/overlay_host/overlay_widget_z_order_manager.cpp
    src/ui/overlay_host/overlay_widget_z_order_manager.h
    src/ui/overlay_host/quest_assist_widget.cpp
    src/ui/overlay_host/quest_assist_widget.h
    src/ui/overlay_host/quest_assist_widget_adapter.cpp
    src/ui/overlay_host/quest_assist_widget_adapter.h
    src/ui/quest_assist_card_state.h)
target_include_directories(LiveGameOverlayWidgetsControlledBetaValidationProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(LiveGameOverlayWidgetsControlledBetaValidationProbe PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets)

set(LIVEGAME_SUBTITLE_PROBE_SOURCES ${LIVEGAME_SOURCES})
list(REMOVE_ITEM LIVEGAME_SUBTITLE_PROBE_SOURCES src/app/main.cpp)
list(APPEND LIVEGAME_SUBTITLE_PROBE_SOURCES scratch/runtime_subtitle_probe.cpp)

qt_add_executable(LiveGameSubtitleProbe ${LIVEGAME_SUBTITLE_PROBE_SOURCES})

set(LIVEGAME_LATENCY_PROBE_SOURCES ${LIVEGAME_SOURCES})
list(REMOVE_ITEM LIVEGAME_LATENCY_PROBE_SOURCES src/app/main.cpp)
list(APPEND LIVEGAME_LATENCY_PROBE_SOURCES scratch/full_pipeline_latency_probe.cpp)

qt_add_executable(LiveGameLatencyProbe ${LIVEGAME_LATENCY_PROBE_SOURCES})

set(LIVEGAME_EXPLANATION_PROBE_SOURCES ${LIVEGAME_SOURCES})
list(REMOVE_ITEM LIVEGAME_EXPLANATION_PROBE_SOURCES src/app/main.cpp)
list(APPEND LIVEGAME_EXPLANATION_PROBE_SOURCES scratch/explanation_probe.cpp)

qt_add_executable(LiveGameExplanationProbe ${LIVEGAME_EXPLANATION_PROBE_SOURCES})

set(LIVEGAME_TRANSLATION_INTEGRITY_PROBE_SOURCES ${LIVEGAME_SOURCES})
list(REMOVE_ITEM LIVEGAME_TRANSLATION_INTEGRITY_PROBE_SOURCES src/app/main.cpp)
list(APPEND LIVEGAME_TRANSLATION_INTEGRITY_PROBE_SOURCES scratch/translation_integrity_probe.cpp)

qt_add_executable(LiveGameTranslationIntegrityProbe ${LIVEGAME_TRANSLATION_INTEGRITY_PROBE_SOURCES})

set(LIVEGAME_ARABIC_TRANSLATION_QUALITY_PROBE_SOURCES
    src/core/utility.cpp
    src/core/utility.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/openai_model_config.cpp
    src/core/openai_model_config.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/continuous_speech_source_assembler.cpp
    src/core/continuous_speech_source_assembler.h
    src/core/source_commit_gate.cpp
    src/core/source_commit_gate.h
    src/core/dialogue_attribution_engine.cpp
    src/core/dialogue_attribution_engine.h
    src/core/types.h
    src/translation/arabic_subtitle_formatter.cpp
    src/translation/arabic_subtitle_formatter.h
    src/translation/arabic_name_renderer.cpp
    src/translation/arabic_name_renderer.h
    src/translation/arabic_quality_gate.cpp
    src/translation/arabic_quality_gate.h
    scratch/arabic_translation_quality_probe.cpp
)

qt_add_executable(LiveGameArabicTranslationQualityProbe ${LIVEGAME_ARABIC_TRANSLATION_QUALITY_PROBE_SOURCES})

set(LIVEGAME_STT_ORDER_BUFFER_PROBE_SOURCES
    src/core/types.h
    scratch/stt_order_buffer_probe.cpp
)

qt_add_executable(LiveGameSttOrderBufferProbe ${LIVEGAME_STT_ORDER_BUFFER_PROBE_SOURCES})

set(LIVEGAME_GAME_AUDIO_PROBE_SOURCES
    src/audio/audio_frontend_analyzer.cpp
    src/audio/audio_frontend_analyzer.h
    src/audio/game_audio_capture.cpp
    src/audio/game_audio_capture.h
    src/audio/game_audio_session_tracker.cpp
    src/audio/game_audio_session_tracker.h
    src/audio/game_audio_target_resolver.cpp
    src/audio/game_audio_target_resolver.h
    src/audio/process_loopback_capture.cpp
    src/audio/process_loopback_capture.h
    src/audio/wasapi_loopback_capture.cpp
    src/audio/wasapi_loopback_capture.h
    src/context/intelligence_context.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/non_speech_dialogue_classifier.cpp
    src/core/non_speech_dialogue_classifier.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/types.h
    src/core/utility.cpp
    src/core/utility.h
    scratch/game_audio_continuity_probe.cpp
)

qt_add_executable(LiveGameGameAudioProbe ${LIVEGAME_GAME_AUDIO_PROBE_SOURCES})

set(LIVEGAME_DIALOGUE_ATTRIBUTION_PROBE_SOURCES
    src/core/dialogue_attribution_engine.cpp
    src/core/dialogue_attribution_engine.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/types.h
    src/core/utility.cpp
    src/core/utility.h
    scratch/dialogue_attribution_probe.cpp
)

qt_add_executable(LiveGameDialogueAttributionProbe ${LIVEGAME_DIALOGUE_ATTRIBUTION_PROBE_SOURCES})

set(LIVEGAME_SUBTITLE_COMPOSER_PROBE_SOURCES
    src/core/utility.cpp
    src/core/utility.h
    src/ui/subtitle_composer.cpp
    src/ui/subtitle_composer.h
    scratch/subtitle_composer_probe.cpp
)

qt_add_executable(LiveGameSubtitleComposerProbe ${LIVEGAME_SUBTITLE_COMPOSER_PROBE_SOURCES})

set(LIVEGAME_LIVE_TRANSLATION_POLICY_PROBE_SOURCES
    src/core/live_translation_policy.cpp
    src/core/live_translation_policy.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/openai_model_config.cpp
    src/core/openai_model_config.h
    src/core/utility.cpp
    src/core/utility.h
    src/core/types.h
    scratch/live_translation_policy_probe.cpp
)

qt_add_executable(LiveGameLiveTranslationPolicyProbe ${LIVEGAME_LIVE_TRANSLATION_POLICY_PROBE_SOURCES})

set(LIVEGAME_PROGRESSIVE_UTTERANCE_PROBE_SOURCES
    src/core/live_translation_policy.cpp
    src/core/live_translation_policy.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/openai_model_config.cpp
    src/core/openai_model_config.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/progressive_translation_scheduler.cpp
    src/core/progressive_translation_scheduler.h
    src/core/progressive_sentence_boundary_detector.cpp
    src/core/progressive_sentence_boundary_detector.h
    src/core/progressive_utterance_accumulator.cpp
    src/core/progressive_utterance_accumulator.h
    src/core/types.h
    src/core/utility.cpp
    src/core/utility.h
    scratch/progressive_utterance_probe.cpp
)

qt_add_executable(LiveGameProgressiveUtteranceProbe ${LIVEGAME_PROGRESSIVE_UTTERANCE_PROBE_SOURCES})

set(LIVEGAME_NON_REPLAYING_TYPEWRITER_PROBE_SOURCES
    src/core/non_replaying_typewriter_composer.cpp
    src/core/non_replaying_typewriter_composer.h
    scratch/non_replaying_typewriter_probe.cpp
)

qt_add_executable(LiveGameNonReplayingTypewriterProbe ${LIVEGAME_NON_REPLAYING_TYPEWRITER_PROBE_SOURCES})

set(LIVEGAME_OVERLAY_PROGRESSIVE_REBASE_PROBE_SOURCES
    src/ui/overlay_progressive_rebase.cpp
    src/ui/overlay_progressive_rebase.h
    scratch/overlay_progressive_rebase_probe.cpp
)

qt_add_executable(LiveGameOverlayProgressiveRebaseProbe ${LIVEGAME_OVERLAY_PROGRESSIVE_REBASE_PROBE_SOURCES})

set(LIVEGAME_OVERLAY_HOST_FOUNDATION_PROBE_SOURCES
    src/core/dialogue_display_commit_gate.cpp
    src/core/dialogue_display_commit_gate.h
    src/core/feature_flags.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/types.h
    src/ui/overlay_host/committed_subtitle_publisher_adapter.cpp
    src/ui/overlay_host/committed_subtitle_publisher_adapter.h
    src/ui/overlay_host/input_transparency_controller.cpp
    src/ui/overlay_host/input_transparency_controller.h
    src/ui/overlay_host/overlay_diagnostic_widget_shell.cpp
    src/ui/overlay_host/overlay_diagnostic_widget_shell.h
    src/ui/overlay_host/overlay_host.cpp
    src/ui/overlay_host/overlay_host.h
    src/ui/overlay_host/overlay_host_runtime_diagnostics.h
    src/ui/overlay_host/overlay_subtitle_widget_shell.cpp
    src/ui/overlay_host/overlay_subtitle_widget_shell.h
    src/ui/overlay_host/overlay_widget.h
    src/ui/overlay_host/overlay_widget_descriptor.cpp
    src/ui/overlay_host/overlay_widget_descriptor.h
    src/ui/overlay_host/overlay_widget_layout_manager.cpp
    src/ui/overlay_host/overlay_widget_layout_manager.h
    src/ui/overlay_host/overlay_widget_registry.cpp
    src/ui/overlay_host/overlay_widget_registry.h
    src/ui/overlay_host/overlay_widget_settings_store.cpp
    src/ui/overlay_host/overlay_widget_settings_store.h
    src/ui/overlay_host/overlay_widget_z_order_manager.cpp
    src/ui/overlay_host/overlay_widget_z_order_manager.h
    scratch/overlay_host_foundation_probe.cpp
)

qt_add_executable(LiveGameOverlayHostFoundationProbe ${LIVEGAME_OVERLAY_HOST_FOUNDATION_PROBE_SOURCES})

set(LIVEGAME_OVERLAY_HOST_RUNTIME_INTEGRATION_PROBE_SOURCES
    src/core/dialogue_display_commit_gate.cpp
    src/core/dialogue_display_commit_gate.h
    src/core/feature_flags.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/types.h
    src/ui/overlay_host/committed_subtitle_publisher_adapter.cpp
    src/ui/overlay_host/committed_subtitle_publisher_adapter.h
    src/ui/overlay_host/input_transparency_controller.cpp
    src/ui/overlay_host/input_transparency_controller.h
    src/ui/overlay_host/overlay_diagnostic_widget_shell.cpp
    src/ui/overlay_host/overlay_diagnostic_widget_shell.h
    src/ui/overlay_host/overlay_host.cpp
    src/ui/overlay_host/overlay_host.h
    src/ui/overlay_host/overlay_host_runtime_diagnostics.h
    src/ui/overlay_host/overlay_subtitle_widget_shell.cpp
    src/ui/overlay_host/overlay_subtitle_widget_shell.h
    src/ui/overlay_host/overlay_widget.h
    src/ui/overlay_host/overlay_widget_descriptor.cpp
    src/ui/overlay_host/overlay_widget_descriptor.h
    src/ui/overlay_host/overlay_widget_layout_manager.cpp
    src/ui/overlay_host/overlay_widget_layout_manager.h
    src/ui/overlay_host/overlay_widget_registry.cpp
    src/ui/overlay_host/overlay_widget_registry.h
    src/ui/overlay_host/overlay_widget_settings_store.cpp
    src/ui/overlay_host/overlay_widget_settings_store.h
    src/ui/overlay_host/overlay_widget_z_order_manager.cpp
    src/ui/overlay_host/overlay_widget_z_order_manager.h
    scratch/overlay_host_runtime_integration_probe.cpp
)

qt_add_executable(LiveGameOverlayHostRuntimeIntegrationProbe
    ${LIVEGAME_OVERLAY_HOST_RUNTIME_INTEGRATION_PROBE_SOURCES}
)

set(LIVEGAME_OVERLAY_HOST_RUNTIME_DIAGNOSTICS_PROBE_SOURCES
    src/core/dialogue_display_commit_gate.cpp
    src/core/dialogue_display_commit_gate.h
    src/core/feature_flags.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/types.h
    src/ui/overlay_host/committed_subtitle_publisher_adapter.cpp
    src/ui/overlay_host/committed_subtitle_publisher_adapter.h
    src/ui/overlay_host/input_transparency_controller.cpp
    src/ui/overlay_host/input_transparency_controller.h
    src/ui/overlay_host/overlay_diagnostic_widget_shell.cpp
    src/ui/overlay_host/overlay_diagnostic_widget_shell.h
    src/ui/overlay_host/overlay_host.cpp
    src/ui/overlay_host/overlay_host.h
    src/ui/overlay_host/overlay_host_runtime_diagnostics.h
    src/ui/overlay_host/overlay_subtitle_widget_shell.cpp
    src/ui/overlay_host/overlay_subtitle_widget_shell.h
    src/ui/overlay_host/overlay_widget.h
    src/ui/overlay_host/overlay_widget_descriptor.cpp
    src/ui/overlay_host/overlay_widget_descriptor.h
    src/ui/overlay_host/overlay_widget_layout_manager.cpp
    src/ui/overlay_host/overlay_widget_layout_manager.h
    src/ui/overlay_host/overlay_widget_registry.cpp
    src/ui/overlay_host/overlay_widget_registry.h
    src/ui/overlay_host/overlay_widget_settings_store.cpp
    src/ui/overlay_host/overlay_widget_settings_store.h
    src/ui/overlay_host/overlay_widget_z_order_manager.cpp
    src/ui/overlay_host/overlay_widget_z_order_manager.h
    scratch/overlay_host_runtime_diagnostics_probe.cpp
)

qt_add_executable(LiveGameOverlayHostRuntimeDiagnosticsProbe
    ${LIVEGAME_OVERLAY_HOST_RUNTIME_DIAGNOSTICS_PROBE_SOURCES}
)

set(LIVEGAME_OVERLAY_HOST_MANUAL_SESSION_READINESS_PROBE_SOURCES
    src/core/dialogue_display_commit_gate.cpp
    src/core/dialogue_display_commit_gate.h
    src/core/feature_flags.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/types.h
    src/ui/overlay_host/committed_subtitle_publisher_adapter.cpp
    src/ui/overlay_host/committed_subtitle_publisher_adapter.h
    src/ui/overlay_host/input_transparency_controller.cpp
    src/ui/overlay_host/input_transparency_controller.h
    src/ui/overlay_host/overlay_diagnostic_widget_shell.cpp
    src/ui/overlay_host/overlay_diagnostic_widget_shell.h
    src/ui/overlay_host/overlay_host.cpp
    src/ui/overlay_host/overlay_host.h
    src/ui/overlay_host/overlay_host_runtime_diagnostics.h
    src/ui/overlay_host/overlay_subtitle_widget_shell.cpp
    src/ui/overlay_host/overlay_subtitle_widget_shell.h
    src/ui/overlay_host/overlay_widget.h
    src/ui/overlay_host/overlay_widget_descriptor.cpp
    src/ui/overlay_host/overlay_widget_descriptor.h
    src/ui/overlay_host/overlay_widget_layout_manager.cpp
    src/ui/overlay_host/overlay_widget_layout_manager.h
    src/ui/overlay_host/overlay_widget_registry.cpp
    src/ui/overlay_host/overlay_widget_registry.h
    src/ui/overlay_host/overlay_widget_settings_store.cpp
    src/ui/overlay_host/overlay_widget_settings_store.h
    src/ui/overlay_host/overlay_widget_z_order_manager.cpp
    src/ui/overlay_host/overlay_widget_z_order_manager.h
    scratch/overlay_host_manual_session_readiness_probe.cpp
)

qt_add_executable(LiveGameOverlayHostManualSessionReadinessProbe
    ${LIVEGAME_OVERLAY_HOST_MANUAL_SESSION_READINESS_PROBE_SOURCES}
)

set(LIVEGAME_OVERLAY_HOST_VISIBLE_SHELL_PROBE_SOURCES
    src/core/dialogue_display_commit_gate.cpp
    src/core/dialogue_display_commit_gate.h
    src/core/feature_flags.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/types.h
    src/ui/overlay_host/committed_subtitle_publisher_adapter.cpp
    src/ui/overlay_host/committed_subtitle_publisher_adapter.h
    src/ui/overlay_host/input_transparency_controller.cpp
    src/ui/overlay_host/input_transparency_controller.h
    src/ui/overlay_host/overlay_diagnostic_widget_shell.cpp
    src/ui/overlay_host/overlay_diagnostic_widget_shell.h
    src/ui/overlay_host/overlay_host.cpp
    src/ui/overlay_host/overlay_host.h
    src/ui/overlay_host/overlay_host_runtime_diagnostics.h
    src/ui/overlay_host/overlay_subtitle_widget_shell.cpp
    src/ui/overlay_host/overlay_subtitle_widget_shell.h
    src/ui/overlay_host/overlay_widget.h
    src/ui/overlay_host/overlay_widget_descriptor.cpp
    src/ui/overlay_host/overlay_widget_descriptor.h
    src/ui/overlay_host/overlay_widget_layout_manager.cpp
    src/ui/overlay_host/overlay_widget_layout_manager.h
    src/ui/overlay_host/overlay_widget_registry.cpp
    src/ui/overlay_host/overlay_widget_registry.h
    src/ui/overlay_host/overlay_widget_settings_store.cpp
    src/ui/overlay_host/overlay_widget_settings_store.h
    src/ui/overlay_host/overlay_widget_z_order_manager.cpp
    src/ui/overlay_host/overlay_widget_z_order_manager.h
    scratch/overlay_host_visible_shell_probe.cpp
)

qt_add_executable(LiveGameOverlayHostVisibleShellProbe
    ${LIVEGAME_OVERLAY_HOST_VISIBLE_SHELL_PROBE_SOURCES}
)

set(LIVEGAME_OVERLAY_HOST_SUBTITLE_SHELL_PROBE_SOURCES
    src/core/dialogue_display_commit_gate.cpp
    src/core/dialogue_display_commit_gate.h
    src/core/feature_flags.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/types.h
    src/ui/overlay_host/committed_subtitle_publisher_adapter.cpp
    src/ui/overlay_host/committed_subtitle_publisher_adapter.h
    src/ui/overlay_host/input_transparency_controller.cpp
    src/ui/overlay_host/input_transparency_controller.h
    src/ui/overlay_host/overlay_diagnostic_widget_shell.cpp
    src/ui/overlay_host/overlay_diagnostic_widget_shell.h
    src/ui/overlay_host/overlay_host.cpp
    src/ui/overlay_host/overlay_host.h
    src/ui/overlay_host/overlay_host_runtime_diagnostics.h
    src/ui/overlay_host/overlay_subtitle_widget_shell.cpp
    src/ui/overlay_host/overlay_subtitle_widget_shell.h
    src/ui/overlay_host/overlay_widget.h
    src/ui/overlay_host/overlay_widget_descriptor.cpp
    src/ui/overlay_host/overlay_widget_descriptor.h
    src/ui/overlay_host/overlay_widget_layout_manager.cpp
    src/ui/overlay_host/overlay_widget_layout_manager.h
    src/ui/overlay_host/overlay_widget_registry.cpp
    src/ui/overlay_host/overlay_widget_registry.h
    src/ui/overlay_host/overlay_widget_settings_store.cpp
    src/ui/overlay_host/overlay_widget_settings_store.h
    src/ui/overlay_host/overlay_widget_z_order_manager.cpp
    src/ui/overlay_host/overlay_widget_z_order_manager.h
    scratch/overlay_host_subtitle_shell_probe.cpp
)

qt_add_executable(LiveGameOverlayHostSubtitleShellProbe
    ${LIVEGAME_OVERLAY_HOST_SUBTITLE_SHELL_PROBE_SOURCES}
)

set(LIVEGAME_OVERLAY_HOST_SUBTITLE_MOCK_DATA_PROBE_SOURCES
    src/core/dialogue_display_commit_gate.cpp
    src/core/dialogue_display_commit_gate.h
    src/core/feature_flags.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/types.h
    src/ui/overlay_host/committed_subtitle_publisher_adapter.cpp
    src/ui/overlay_host/committed_subtitle_publisher_adapter.h
    src/ui/overlay_host/input_transparency_controller.cpp
    src/ui/overlay_host/input_transparency_controller.h
    src/ui/overlay_host/overlay_diagnostic_widget_shell.cpp
    src/ui/overlay_host/overlay_diagnostic_widget_shell.h
    src/ui/overlay_host/overlay_host.cpp
    src/ui/overlay_host/overlay_host.h
    src/ui/overlay_host/overlay_host_runtime_diagnostics.h
    src/ui/overlay_host/overlay_subtitle_widget_shell.cpp
    src/ui/overlay_host/overlay_subtitle_widget_shell.h
    src/ui/overlay_host/overlay_widget.h
    src/ui/overlay_host/overlay_widget_descriptor.cpp
    src/ui/overlay_host/overlay_widget_descriptor.h
    src/ui/overlay_host/overlay_widget_layout_manager.cpp
    src/ui/overlay_host/overlay_widget_layout_manager.h
    src/ui/overlay_host/overlay_widget_registry.cpp
    src/ui/overlay_host/overlay_widget_registry.h
    src/ui/overlay_host/overlay_widget_settings_store.cpp
    src/ui/overlay_host/overlay_widget_settings_store.h
    src/ui/overlay_host/overlay_widget_z_order_manager.cpp
    src/ui/overlay_host/overlay_widget_z_order_manager.h
    scratch/overlay_host_subtitle_mock_data_probe.cpp
)

qt_add_executable(LiveGameOverlayHostSubtitleMockDataProbe
    ${LIVEGAME_OVERLAY_HOST_SUBTITLE_MOCK_DATA_PROBE_SOURCES}
)

set(LIVEGAME_OVERLAY_HOST_SUBTITLE_STAGED_COPY_PROBE_SOURCES
    src/core/dialogue_display_commit_gate.cpp
    src/core/dialogue_display_commit_gate.h
    src/core/feature_flags.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/types.h
    src/ui/overlay_host/committed_subtitle_publisher_adapter.cpp
    src/ui/overlay_host/committed_subtitle_publisher_adapter.h
    src/ui/overlay_host/input_transparency_controller.cpp
    src/ui/overlay_host/input_transparency_controller.h
    src/ui/overlay_host/overlay_diagnostic_widget_shell.cpp
    src/ui/overlay_host/overlay_diagnostic_widget_shell.h
    src/ui/overlay_host/overlay_host.cpp
    src/ui/overlay_host/overlay_host.h
    src/ui/overlay_host/overlay_host_runtime_diagnostics.h
    src/ui/overlay_host/overlay_subtitle_widget_shell.cpp
    src/ui/overlay_host/overlay_subtitle_widget_shell.h
    src/ui/overlay_host/overlay_widget.h
    src/ui/overlay_host/overlay_widget_descriptor.cpp
    src/ui/overlay_host/overlay_widget_descriptor.h
    src/ui/overlay_host/overlay_widget_layout_manager.cpp
    src/ui/overlay_host/overlay_widget_layout_manager.h
    src/ui/overlay_host/overlay_widget_registry.cpp
    src/ui/overlay_host/overlay_widget_registry.h
    src/ui/overlay_host/overlay_widget_settings_store.cpp
    src/ui/overlay_host/overlay_widget_settings_store.h
    src/ui/overlay_host/overlay_widget_z_order_manager.cpp
    src/ui/overlay_host/overlay_widget_z_order_manager.h
    scratch/overlay_host_subtitle_staged_copy_probe.cpp
)

qt_add_executable(LiveGameOverlayHostSubtitleStagedCopyProbe
    ${LIVEGAME_OVERLAY_HOST_SUBTITLE_STAGED_COPY_PROBE_SOURCES}
)

set(LIVEGAME_OVERLAY_HOST_SUBTITLE_SHADOW_COPY_PROBE_SOURCES
    src/core/dialogue_display_commit_gate.cpp
    src/core/dialogue_display_commit_gate.h
    src/core/feature_flags.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/types.h
    src/ui/overlay_host/committed_subtitle_publisher_adapter.cpp
    src/ui/overlay_host/committed_subtitle_publisher_adapter.h
    src/ui/overlay_host/input_transparency_controller.cpp
    src/ui/overlay_host/input_transparency_controller.h
    src/ui/overlay_host/overlay_diagnostic_widget_shell.cpp
    src/ui/overlay_host/overlay_diagnostic_widget_shell.h
    src/ui/overlay_host/overlay_host.cpp
    src/ui/overlay_host/overlay_host.h
    src/ui/overlay_host/overlay_host_runtime_diagnostics.h
    src/ui/overlay_host/overlay_subtitle_shadow_copy_bridge.cpp
    src/ui/overlay_host/overlay_subtitle_shadow_copy_bridge.h
    src/ui/overlay_host/overlay_subtitle_widget_shell.cpp
    src/ui/overlay_host/overlay_subtitle_widget_shell.h
    src/ui/overlay_host/overlay_widget.h
    src/ui/overlay_host/overlay_widget_descriptor.cpp
    src/ui/overlay_host/overlay_widget_descriptor.h
    src/ui/overlay_host/overlay_widget_layout_manager.cpp
    src/ui/overlay_host/overlay_widget_layout_manager.h
    src/ui/overlay_host/overlay_widget_registry.cpp
    src/ui/overlay_host/overlay_widget_registry.h
    src/ui/overlay_host/overlay_widget_settings_store.cpp
    src/ui/overlay_host/overlay_widget_settings_store.h
    src/ui/overlay_host/overlay_widget_z_order_manager.cpp
    src/ui/overlay_host/overlay_widget_z_order_manager.h
    scratch/overlay_host_subtitle_shadow_copy_probe.cpp
)

qt_add_executable(LiveGameOverlayHostSubtitleShadowCopyProbe
    ${LIVEGAME_OVERLAY_HOST_SUBTITLE_SHADOW_COPY_PROBE_SOURCES}
)

set(LIVEGAME_OVERLAY_HOST_SUBTITLE_SHADOW_OBSERVER_PROBE_SOURCES
    src/core/dialogue_display_commit_gate.cpp
    src/core/dialogue_display_commit_gate.h
    src/core/feature_flags.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/types.h
    src/ui/overlay_host/committed_subtitle_publisher_adapter.cpp
    src/ui/overlay_host/committed_subtitle_publisher_adapter.h
    src/ui/overlay_host/input_transparency_controller.cpp
    src/ui/overlay_host/input_transparency_controller.h
    src/ui/overlay_host/overlay_diagnostic_widget_shell.cpp
    src/ui/overlay_host/overlay_diagnostic_widget_shell.h
    src/ui/overlay_host/overlay_host.cpp
    src/ui/overlay_host/overlay_host.h
    src/ui/overlay_host/overlay_host_runtime_diagnostics.h
    src/ui/overlay_host/overlay_subtitle_shadow_copy_bridge.cpp
    src/ui/overlay_host/overlay_subtitle_shadow_copy_bridge.h
    src/ui/overlay_host/overlay_subtitle_shadow_observer.cpp
    src/ui/overlay_host/overlay_subtitle_shadow_observer.h
    src/ui/overlay_host/overlay_subtitle_widget_shell.cpp
    src/ui/overlay_host/overlay_subtitle_widget_shell.h
    src/ui/overlay_host/overlay_widget.h
    src/ui/overlay_host/overlay_widget_descriptor.cpp
    src/ui/overlay_host/overlay_widget_descriptor.h
    src/ui/overlay_host/overlay_widget_layout_manager.cpp
    src/ui/overlay_host/overlay_widget_layout_manager.h
    src/ui/overlay_host/overlay_widget_registry.cpp
    src/ui/overlay_host/overlay_widget_registry.h
    src/ui/overlay_host/overlay_widget_settings_store.cpp
    src/ui/overlay_host/overlay_widget_settings_store.h
    src/ui/overlay_host/overlay_widget_z_order_manager.cpp
    src/ui/overlay_host/overlay_widget_z_order_manager.h
    scratch/overlay_host_subtitle_shadow_observer_probe.cpp
)

qt_add_executable(LiveGameOverlayHostSubtitleShadowObserverProbe
    ${LIVEGAME_OVERLAY_HOST_SUBTITLE_SHADOW_OBSERVER_PROBE_SOURCES}
)

set(LIVEGAME_OVERLAY_HOST_SHADOW_OBSERVER_MANUAL_SESSION_PROBE_SOURCES
    src/core/dialogue_display_commit_gate.cpp
    src/core/dialogue_display_commit_gate.h
    src/core/feature_flags.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/types.h
    src/ui/overlay_host/committed_subtitle_publisher_adapter.cpp
    src/ui/overlay_host/committed_subtitle_publisher_adapter.h
    src/ui/overlay_host/input_transparency_controller.cpp
    src/ui/overlay_host/input_transparency_controller.h
    src/ui/overlay_host/overlay_diagnostic_widget_shell.cpp
    src/ui/overlay_host/overlay_diagnostic_widget_shell.h
    src/ui/overlay_host/overlay_host.cpp
    src/ui/overlay_host/overlay_host.h
    src/ui/overlay_host/overlay_host_runtime_diagnostics.h
    src/ui/overlay_host/overlay_subtitle_shadow_copy_bridge.cpp
    src/ui/overlay_host/overlay_subtitle_shadow_copy_bridge.h
    src/ui/overlay_host/overlay_subtitle_shadow_observer.cpp
    src/ui/overlay_host/overlay_subtitle_shadow_observer.h
    src/ui/overlay_host/overlay_subtitle_widget_shell.cpp
    src/ui/overlay_host/overlay_subtitle_widget_shell.h
    src/ui/overlay_host/overlay_widget.h
    src/ui/overlay_host/overlay_widget_descriptor.cpp
    src/ui/overlay_host/overlay_widget_descriptor.h
    src/ui/overlay_host/overlay_widget_layout_manager.cpp
    src/ui/overlay_host/overlay_widget_layout_manager.h
    src/ui/overlay_host/overlay_widget_registry.cpp
    src/ui/overlay_host/overlay_widget_registry.h
    src/ui/overlay_host/overlay_widget_settings_store.cpp
    src/ui/overlay_host/overlay_widget_settings_store.h
    src/ui/overlay_host/overlay_widget_z_order_manager.cpp
    src/ui/overlay_host/overlay_widget_z_order_manager.h
    scratch/overlay_host_shadow_observer_manual_session_probe.cpp
)

qt_add_executable(LiveGameOverlayHostShadowObserverManualSessionProbe
    ${LIVEGAME_OVERLAY_HOST_SHADOW_OBSERVER_MANUAL_SESSION_PROBE_SOURCES}
)

set(LIVEGAME_OVERLAY_HOST_DUAL_RENDER_VISUAL_COMPARISON_PROBE_SOURCES
    src/core/dialogue_display_commit_gate.cpp
    src/core/dialogue_display_commit_gate.h
    src/core/feature_flags.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/types.h
    src/ui/overlay_host/committed_subtitle_publisher_adapter.cpp
    src/ui/overlay_host/committed_subtitle_publisher_adapter.h
    src/ui/overlay_host/input_transparency_controller.cpp
    src/ui/overlay_host/input_transparency_controller.h
    src/ui/overlay_host/overlay_dual_render_comparison.cpp
    src/ui/overlay_host/overlay_dual_render_comparison.h
    src/ui/overlay_host/overlay_diagnostic_widget_shell.cpp
    src/ui/overlay_host/overlay_diagnostic_widget_shell.h
    src/ui/overlay_host/overlay_host.cpp
    src/ui/overlay_host/overlay_host.h
    src/ui/overlay_host/overlay_host_runtime_diagnostics.h
    src/ui/overlay_host/overlay_subtitle_shadow_copy_bridge.cpp
    src/ui/overlay_host/overlay_subtitle_shadow_copy_bridge.h
    src/ui/overlay_host/overlay_subtitle_shadow_observer.cpp
    src/ui/overlay_host/overlay_subtitle_shadow_observer.h
    src/ui/overlay_host/overlay_subtitle_widget_shell.cpp
    src/ui/overlay_host/overlay_subtitle_widget_shell.h
    src/ui/overlay_host/overlay_widget.h
    src/ui/overlay_host/overlay_widget_descriptor.cpp
    src/ui/overlay_host/overlay_widget_descriptor.h
    src/ui/overlay_host/overlay_widget_layout_manager.cpp
    src/ui/overlay_host/overlay_widget_layout_manager.h
    src/ui/overlay_host/overlay_widget_registry.cpp
    src/ui/overlay_host/overlay_widget_registry.h
    src/ui/overlay_host/overlay_widget_settings_store.cpp
    src/ui/overlay_host/overlay_widget_settings_store.h
    src/ui/overlay_host/overlay_widget_z_order_manager.cpp
    src/ui/overlay_host/overlay_widget_z_order_manager.h
    scratch/overlay_host_dual_render_visual_comparison_probe.cpp
)

qt_add_executable(LiveGameOverlayHostDualRenderVisualComparisonProbe
    ${LIVEGAME_OVERLAY_HOST_DUAL_RENDER_VISUAL_COMPARISON_PROBE_SOURCES}
)

set(LIVEGAME_OVERLAY_HOST_VISUAL_QA_PROBE_SOURCES
    src/core/dialogue_display_commit_gate.cpp
    src/core/dialogue_display_commit_gate.h
    src/core/feature_flags.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/types.h
    src/ui/overlay_host/committed_subtitle_publisher_adapter.cpp
    src/ui/overlay_host/committed_subtitle_publisher_adapter.h
    src/ui/overlay_host/input_transparency_controller.cpp
    src/ui/overlay_host/input_transparency_controller.h
    src/ui/overlay_host/overlay_diagnostic_widget_shell.cpp
    src/ui/overlay_host/overlay_diagnostic_widget_shell.h
    src/ui/overlay_host/overlay_host.cpp
    src/ui/overlay_host/overlay_host.h
    src/ui/overlay_host/overlay_host_runtime_diagnostics.h
    src/ui/overlay_host/overlay_subtitle_shadow_copy_bridge.cpp
    src/ui/overlay_host/overlay_subtitle_shadow_copy_bridge.h
    src/ui/overlay_host/overlay_subtitle_shadow_observer.cpp
    src/ui/overlay_host/overlay_subtitle_shadow_observer.h
    src/ui/overlay_host/overlay_subtitle_widget_shell.cpp
    src/ui/overlay_host/overlay_subtitle_widget_shell.h
    src/ui/overlay_host/overlay_widget.h
    src/ui/overlay_host/overlay_widget_descriptor.cpp
    src/ui/overlay_host/overlay_widget_descriptor.h
    src/ui/overlay_host/overlay_widget_layout_manager.cpp
    src/ui/overlay_host/overlay_widget_layout_manager.h
    src/ui/overlay_host/overlay_widget_registry.cpp
    src/ui/overlay_host/overlay_widget_registry.h
    src/ui/overlay_host/overlay_widget_settings_store.cpp
    src/ui/overlay_host/overlay_widget_settings_store.h
    src/ui/overlay_host/overlay_widget_z_order_manager.cpp
    src/ui/overlay_host/overlay_widget_z_order_manager.h
    scratch/overlay_host_visual_qa_probe.cpp
)

qt_add_executable(LiveGameOverlayHostVisualQaProbe
    ${LIVEGAME_OVERLAY_HOST_VISUAL_QA_PROBE_SOURCES}
)

set(LIVEGAME_OVERLAY_HOST_LIMITED_RUNTIME_SHADOW_MODE_PROBE_SOURCES
    src/core/dialogue_display_commit_gate.cpp
    src/core/dialogue_display_commit_gate.h
    src/core/feature_flags.cpp
    src/core/feature_flags.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/types.h
    src/ui/overlay_host/committed_subtitle_publisher_adapter.cpp
    src/ui/overlay_host/committed_subtitle_publisher_adapter.h
    src/ui/overlay_host/input_transparency_controller.cpp
    src/ui/overlay_host/input_transparency_controller.h
    src/ui/overlay_host/overlay_diagnostic_widget_shell.cpp
    src/ui/overlay_host/overlay_diagnostic_widget_shell.h
    src/ui/overlay_host/overlay_host.cpp
    src/ui/overlay_host/overlay_host.h
    src/ui/overlay_host/overlay_host_runtime_diagnostics.h
    src/ui/overlay_host/overlay_subtitle_shadow_copy_bridge.cpp
    src/ui/overlay_host/overlay_subtitle_shadow_copy_bridge.h
    src/ui/overlay_host/overlay_subtitle_shadow_observer.cpp
    src/ui/overlay_host/overlay_subtitle_shadow_observer.h
    src/ui/overlay_host/overlay_subtitle_widget_shell.cpp
    src/ui/overlay_host/overlay_subtitle_widget_shell.h
    src/ui/overlay_host/overlay_widget.h
    src/ui/overlay_host/overlay_widget_descriptor.cpp
    src/ui/overlay_host/overlay_widget_descriptor.h
    src/ui/overlay_host/overlay_widget_layout_manager.cpp
    src/ui/overlay_host/overlay_widget_layout_manager.h
    src/ui/overlay_host/overlay_widget_registry.cpp
    src/ui/overlay_host/overlay_widget_registry.h
    src/ui/overlay_host/overlay_widget_settings_store.cpp
    src/ui/overlay_host/overlay_widget_settings_store.h
    src/ui/overlay_host/overlay_widget_z_order_manager.cpp
    src/ui/overlay_host/overlay_widget_z_order_manager.h
    scratch/overlay_host_limited_runtime_shadow_mode_probe.cpp
)

qt_add_executable(LiveGameOverlayHostLimitedRuntimeShadowModeProbe
    ${LIVEGAME_OVERLAY_HOST_LIMITED_RUNTIME_SHADOW_MODE_PROBE_SOURCES}
)

set(LIVEGAME_OVERLAY_HOST_REAL_WINDOW_SCREENSHOT_VALIDATION_PROBE_SOURCES
    src/core/dialogue_display_commit_gate.cpp
    src/core/dialogue_display_commit_gate.h
    src/core/feature_flags.cpp
    src/core/feature_flags.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/types.h
    src/ui/overlay_host/committed_subtitle_publisher_adapter.cpp
    src/ui/overlay_host/committed_subtitle_publisher_adapter.h
    src/ui/overlay_host/input_transparency_controller.cpp
    src/ui/overlay_host/input_transparency_controller.h
    src/ui/overlay_host/overlay_diagnostic_widget_shell.cpp
    src/ui/overlay_host/overlay_diagnostic_widget_shell.h
    src/ui/overlay_host/overlay_host.cpp
    src/ui/overlay_host/overlay_host.h
    src/ui/overlay_host/overlay_host_runtime_diagnostics.h
    src/ui/overlay_host/overlay_subtitle_shadow_copy_bridge.cpp
    src/ui/overlay_host/overlay_subtitle_shadow_copy_bridge.h
    src/ui/overlay_host/overlay_subtitle_shadow_observer.cpp
    src/ui/overlay_host/overlay_subtitle_shadow_observer.h
    src/ui/overlay_host/overlay_subtitle_widget_shell.cpp
    src/ui/overlay_host/overlay_subtitle_widget_shell.h
    src/ui/overlay_host/overlay_widget.h
    src/ui/overlay_host/overlay_widget_descriptor.cpp
    src/ui/overlay_host/overlay_widget_descriptor.h
    src/ui/overlay_host/overlay_widget_layout_manager.cpp
    src/ui/overlay_host/overlay_widget_layout_manager.h
    src/ui/overlay_host/overlay_widget_registry.cpp
    src/ui/overlay_host/overlay_widget_registry.h
    src/ui/overlay_host/overlay_widget_settings_store.cpp
    src/ui/overlay_host/overlay_widget_settings_store.h
    src/ui/overlay_host/overlay_widget_z_order_manager.cpp
    src/ui/overlay_host/overlay_widget_z_order_manager.h
    scratch/overlay_host_real_window_screenshot_validation_probe.cpp
)

qt_add_executable(LiveGameOverlayHostRealWindowScreenshotValidationProbe
    ${LIVEGAME_OVERLAY_HOST_REAL_WINDOW_SCREENSHOT_VALIDATION_PROBE_SOURCES}
)

set(LIVEGAME_OVERLAY_HOST_DIAGNOSTIC_UX_HARDENING_PROBE_SOURCES
    src/core/dialogue_display_commit_gate.cpp
    src/core/dialogue_display_commit_gate.h
    src/core/feature_flags.cpp
    src/core/feature_flags.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/types.h
    src/ui/overlay_host/committed_subtitle_publisher_adapter.cpp
    src/ui/overlay_host/committed_subtitle_publisher_adapter.h
    src/ui/overlay_host/input_transparency_controller.cpp
    src/ui/overlay_host/input_transparency_controller.h
    src/ui/overlay_host/overlay_diagnostic_widget_shell.cpp
    src/ui/overlay_host/overlay_diagnostic_widget_shell.h
    src/ui/overlay_host/overlay_host.cpp
    src/ui/overlay_host/overlay_host.h
    src/ui/overlay_host/overlay_host_runtime_diagnostics.h
    src/ui/overlay_host/overlay_shadow_diagnostics_control.cpp
    src/ui/overlay_host/overlay_shadow_diagnostics_control.h
    src/ui/overlay_host/overlay_subtitle_shadow_copy_bridge.cpp
    src/ui/overlay_host/overlay_subtitle_shadow_copy_bridge.h
    src/ui/overlay_host/overlay_subtitle_shadow_observer.cpp
    src/ui/overlay_host/overlay_subtitle_shadow_observer.h
    src/ui/overlay_host/overlay_subtitle_widget_shell.cpp
    src/ui/overlay_host/overlay_subtitle_widget_shell.h
    src/ui/overlay_host/overlay_widget.h
    src/ui/overlay_host/overlay_widget_descriptor.cpp
    src/ui/overlay_host/overlay_widget_descriptor.h
    src/ui/overlay_host/overlay_widget_layout_manager.cpp
    src/ui/overlay_host/overlay_widget_layout_manager.h
    src/ui/overlay_host/overlay_widget_registry.cpp
    src/ui/overlay_host/overlay_widget_registry.h
    src/ui/overlay_host/overlay_widget_settings_store.cpp
    src/ui/overlay_host/overlay_widget_settings_store.h
    src/ui/overlay_host/overlay_widget_z_order_manager.cpp
    src/ui/overlay_host/overlay_widget_z_order_manager.h
    scratch/overlay_host_diagnostic_ux_hardening_probe.cpp
)

qt_add_executable(LiveGameOverlayHostDiagnosticUxHardeningProbe
    ${LIVEGAME_OVERLAY_HOST_DIAGNOSTIC_UX_HARDENING_PROBE_SOURCES}
)

set(LIVEGAME_OVERLAY_HOST_INTERNAL_BETA_DIAGNOSTIC_TOGGLE_PROBE_SOURCES
    src/core/dialogue_display_commit_gate.cpp
    src/core/dialogue_display_commit_gate.h
    src/core/feature_flags.cpp
    src/core/feature_flags.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/types.h
    src/ui/overlay_host/committed_subtitle_publisher_adapter.cpp
    src/ui/overlay_host/committed_subtitle_publisher_adapter.h
    src/ui/overlay_host/input_transparency_controller.cpp
    src/ui/overlay_host/input_transparency_controller.h
    src/ui/overlay_host/overlay_diagnostic_widget_shell.cpp
    src/ui/overlay_host/overlay_diagnostic_widget_shell.h
    src/ui/overlay_host/overlay_host.cpp
    src/ui/overlay_host/overlay_host.h
    src/ui/overlay_host/overlay_host_runtime_diagnostics.h
    src/ui/overlay_host/overlay_shadow_diagnostics_control.cpp
    src/ui/overlay_host/overlay_shadow_diagnostics_control.h
    src/ui/overlay_host/overlay_shadow_diagnostics_internal_toggle.cpp
    src/ui/overlay_host/overlay_shadow_diagnostics_internal_toggle.h
    src/ui/overlay_host/overlay_subtitle_shadow_copy_bridge.cpp
    src/ui/overlay_host/overlay_subtitle_shadow_copy_bridge.h
    src/ui/overlay_host/overlay_subtitle_shadow_observer.cpp
    src/ui/overlay_host/overlay_subtitle_shadow_observer.h
    src/ui/overlay_host/overlay_subtitle_widget_shell.cpp
    src/ui/overlay_host/overlay_subtitle_widget_shell.h
    src/ui/overlay_host/overlay_widget.h
    src/ui/overlay_host/overlay_widget_descriptor.cpp
    src/ui/overlay_host/overlay_widget_descriptor.h
    src/ui/overlay_host/overlay_widget_layout_manager.cpp
    src/ui/overlay_host/overlay_widget_layout_manager.h
    src/ui/overlay_host/overlay_widget_registry.cpp
    src/ui/overlay_host/overlay_widget_registry.h
    src/ui/overlay_host/overlay_widget_settings_store.cpp
    src/ui/overlay_host/overlay_widget_settings_store.h
    src/ui/overlay_host/overlay_widget_z_order_manager.cpp
    src/ui/overlay_host/overlay_widget_z_order_manager.h
    scratch/overlay_host_internal_beta_diagnostic_toggle_probe.cpp
)

qt_add_executable(LiveGameOverlayHostInternalBetaDiagnosticToggleProbe
    ${LIVEGAME_OVERLAY_HOST_INTERNAL_BETA_DIAGNOSTIC_TOGGLE_PROBE_SOURCES}
)

set(LIVEGAME_OVERLAY_HOST_INTERNAL_BETA_DIAGNOSTIC_SESSION_PROBE_SOURCES
    src/core/dialogue_display_commit_gate.cpp
    src/core/dialogue_display_commit_gate.h
    src/core/feature_flags.cpp
    src/core/feature_flags.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/types.h
    src/ui/overlay_host/committed_subtitle_publisher_adapter.cpp
    src/ui/overlay_host/committed_subtitle_publisher_adapter.h
    src/ui/overlay_host/input_transparency_controller.cpp
    src/ui/overlay_host/input_transparency_controller.h
    src/ui/overlay_host/overlay_diagnostic_widget_shell.cpp
    src/ui/overlay_host/overlay_diagnostic_widget_shell.h
    src/ui/overlay_host/overlay_host.cpp
    src/ui/overlay_host/overlay_host.h
    src/ui/overlay_host/overlay_host_runtime_diagnostics.h
    src/ui/overlay_host/overlay_shadow_diagnostics_control.cpp
    src/ui/overlay_host/overlay_shadow_diagnostics_control.h
    src/ui/overlay_host/overlay_shadow_diagnostics_internal_toggle.cpp
    src/ui/overlay_host/overlay_shadow_diagnostics_internal_toggle.h
    src/ui/overlay_host/overlay_shadow_diagnostics_internal_session.cpp
    src/ui/overlay_host/overlay_shadow_diagnostics_internal_session.h
    src/ui/overlay_host/overlay_subtitle_shadow_copy_bridge.cpp
    src/ui/overlay_host/overlay_subtitle_shadow_copy_bridge.h
    src/ui/overlay_host/overlay_subtitle_shadow_observer.cpp
    src/ui/overlay_host/overlay_subtitle_shadow_observer.h
    src/ui/overlay_host/overlay_subtitle_widget_shell.cpp
    src/ui/overlay_host/overlay_subtitle_widget_shell.h
    src/ui/overlay_host/overlay_widget.h
    src/ui/overlay_host/overlay_widget_descriptor.cpp
    src/ui/overlay_host/overlay_widget_descriptor.h
    src/ui/overlay_host/overlay_widget_layout_manager.cpp
    src/ui/overlay_host/overlay_widget_layout_manager.h
    src/ui/overlay_host/overlay_widget_registry.cpp
    src/ui/overlay_host/overlay_widget_registry.h
    src/ui/overlay_host/overlay_widget_settings_store.cpp
    src/ui/overlay_host/overlay_widget_settings_store.h
    src/ui/overlay_host/overlay_widget_z_order_manager.cpp
    src/ui/overlay_host/overlay_widget_z_order_manager.h
    scratch/overlay_host_internal_beta_diagnostic_session_probe.cpp
)

qt_add_executable(LiveGameOverlayHostInternalBetaDiagnosticSessionProbe
    ${LIVEGAME_OVERLAY_HOST_INTERNAL_BETA_DIAGNOSTIC_SESSION_PROBE_SOURCES}
)

set(LIVEGAME_SUBTITLE_WIDGET_PUBLISHER_PARITY_PROBE_SOURCES
    src/core/dialogue_display_commit_gate.cpp
    src/core/dialogue_display_commit_gate.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/types.h
    src/ui/overlay_host/committed_subtitle_publisher_adapter.cpp
    src/ui/overlay_host/committed_subtitle_publisher_adapter.h
    src/ui/overlay_host/input_transparency_controller.cpp
    src/ui/overlay_host/input_transparency_controller.h
    src/ui/overlay_host/overlay_host.cpp
    src/ui/overlay_host/overlay_host.h
    src/ui/overlay_host/overlay_host_runtime_diagnostics.h
    src/ui/overlay_host/overlay_subtitle_widget_shell.cpp
    src/ui/overlay_host/overlay_subtitle_widget_shell.h
    src/ui/overlay_host/overlay_widget.h
    src/ui/overlay_host/overlay_widget_descriptor.cpp
    src/ui/overlay_host/overlay_widget_descriptor.h
    src/ui/overlay_host/overlay_widget_layout_manager.cpp
    src/ui/overlay_host/overlay_widget_layout_manager.h
    src/ui/overlay_host/overlay_widget_registry.cpp
    src/ui/overlay_host/overlay_widget_registry.h
    src/ui/overlay_host/overlay_widget_settings_store.cpp
    src/ui/overlay_host/overlay_widget_settings_store.h
    src/ui/overlay_host/overlay_widget_z_order_manager.cpp
    src/ui/overlay_host/overlay_widget_z_order_manager.h
    scratch/subtitle_widget_publisher_parity_probe.cpp
)

qt_add_executable(LiveGameSubtitleWidgetPublisherParityProbe
    ${LIVEGAME_SUBTITLE_WIDGET_PUBLISHER_PARITY_PROBE_SOURCES}
)

set(LIVEGAME_SUBTITLE_WIDGET_PUBLISHER_MIGRATION_DRY_RUN_PROBE_SOURCES
    src/core/dialogue_display_commit_gate.cpp
    src/core/dialogue_display_commit_gate.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/types.h
    src/ui/overlay_host/committed_subtitle_publisher_adapter.cpp
    src/ui/overlay_host/committed_subtitle_publisher_adapter.h
    src/ui/overlay_host/input_transparency_controller.cpp
    src/ui/overlay_host/input_transparency_controller.h
    src/ui/overlay_host/overlay_host.cpp
    src/ui/overlay_host/overlay_host.h
    src/ui/overlay_host/overlay_host_runtime_diagnostics.h
    src/ui/overlay_host/overlay_subtitle_widget_shell.cpp
    src/ui/overlay_host/overlay_subtitle_widget_shell.h
    src/ui/overlay_host/overlay_widget.h
    src/ui/overlay_host/overlay_widget_descriptor.cpp
    src/ui/overlay_host/overlay_widget_descriptor.h
    src/ui/overlay_host/overlay_widget_layout_manager.cpp
    src/ui/overlay_host/overlay_widget_layout_manager.h
    src/ui/overlay_host/overlay_widget_registry.cpp
    src/ui/overlay_host/overlay_widget_registry.h
    src/ui/overlay_host/overlay_widget_settings_store.cpp
    src/ui/overlay_host/overlay_widget_settings_store.h
    src/ui/overlay_host/overlay_widget_z_order_manager.cpp
    src/ui/overlay_host/overlay_widget_z_order_manager.h
    scratch/subtitle_widget_publisher_migration_dry_run_probe.cpp
)

qt_add_executable(LiveGameSubtitleWidgetPublisherMigrationDryRunProbe
    ${LIVEGAME_SUBTITLE_WIDGET_PUBLISHER_MIGRATION_DRY_RUN_PROBE_SOURCES}
)

set(LIVEGAME_SUBTITLE_WIDGET_INTERNAL_RUNTIME_MIGRATION_EXPERIMENT_PROBE_SOURCES
    src/core/dialogue_display_commit_gate.cpp
    src/core/dialogue_display_commit_gate.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/subtitle_publisher_migration_controller.cpp
    src/core/subtitle_publisher_migration_controller.h
    src/core/types.h
    src/ui/overlay_host/input_transparency_controller.cpp
    src/ui/overlay_host/input_transparency_controller.h
    src/ui/overlay_host/overlay_host.cpp
    src/ui/overlay_host/overlay_host.h
    src/ui/overlay_host/overlay_host_runtime_diagnostics.h
    src/ui/overlay_host/overlay_subtitle_widget_shell.cpp
    src/ui/overlay_host/overlay_subtitle_widget_shell.h
    src/ui/overlay_host/overlay_widget.h
    src/ui/overlay_host/overlay_widget_descriptor.cpp
    src/ui/overlay_host/overlay_widget_descriptor.h
    src/ui/overlay_host/overlay_widget_layout_manager.cpp
    src/ui/overlay_host/overlay_widget_layout_manager.h
    src/ui/overlay_host/overlay_widget_registry.cpp
    src/ui/overlay_host/overlay_widget_registry.h
    src/ui/overlay_host/overlay_widget_settings_store.cpp
    src/ui/overlay_host/overlay_widget_settings_store.h
    src/ui/overlay_host/overlay_widget_z_order_manager.cpp
    src/ui/overlay_host/overlay_widget_z_order_manager.h
    src/ui/overlay_host/subtitle_migration_geometry_policy.cpp
    src/ui/overlay_host/subtitle_migration_geometry_policy.h
    scratch/subtitle_widget_internal_runtime_migration_experiment_probe.cpp
)

qt_add_executable(LiveGameSubtitleWidgetInternalRuntimeMigrationExperimentProbe
    ${LIVEGAME_SUBTITLE_WIDGET_INTERNAL_RUNTIME_MIGRATION_EXPERIMENT_PROBE_SOURCES}
)

set(LIVEGAME_SUBTITLE_INTERNAL_RUNTIME_MIGRATION_SOAK_LIFECYCLE_PROBE_SOURCES
    src/core/dialogue_display_commit_gate.cpp
    src/core/dialogue_display_commit_gate.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/subtitle_publisher_migration_controller.cpp
    src/core/subtitle_publisher_migration_controller.h
    src/core/types.h
    src/ui/overlay_host/input_transparency_controller.cpp
    src/ui/overlay_host/input_transparency_controller.h
    src/ui/overlay_host/overlay_host.cpp
    src/ui/overlay_host/overlay_host.h
    src/ui/overlay_host/overlay_host_runtime_diagnostics.h
    src/ui/overlay_host/overlay_subtitle_widget_shell.cpp
    src/ui/overlay_host/overlay_subtitle_widget_shell.h
    src/ui/overlay_host/overlay_widget.h
    src/ui/overlay_host/overlay_widget_descriptor.cpp
    src/ui/overlay_host/overlay_widget_descriptor.h
    src/ui/overlay_host/overlay_widget_layout_manager.cpp
    src/ui/overlay_host/overlay_widget_layout_manager.h
    src/ui/overlay_host/overlay_widget_registry.cpp
    src/ui/overlay_host/overlay_widget_registry.h
    src/ui/overlay_host/overlay_widget_settings_store.cpp
    src/ui/overlay_host/overlay_widget_settings_store.h
    src/ui/overlay_host/overlay_widget_z_order_manager.cpp
    src/ui/overlay_host/overlay_widget_z_order_manager.h
    src/ui/overlay_host/subtitle_migration_geometry_policy.cpp
    src/ui/overlay_host/subtitle_migration_geometry_policy.h
    scratch/subtitle_internal_runtime_migration_soak_lifecycle_probe.cpp
)

qt_add_executable(LiveGameSubtitleInternalRuntimeMigrationSoakLifecycleProbe
    ${LIVEGAME_SUBTITLE_INTERNAL_RUNTIME_MIGRATION_SOAK_LIFECYCLE_PROBE_SOURCES}
)

set(LIVEGAME_SUBTITLE_REAL_APP_SESSION_SOAK_PROBE_SOURCES
    src/context/game_detector.cpp
    src/context/game_detector.h
    src/core/dialogue_display_commit_gate.cpp
    src/core/dialogue_display_commit_gate.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/subtitle_publisher_migration_controller.cpp
    src/core/subtitle_publisher_migration_controller.h
    src/core/types.h
    src/ui/overlay_host/input_transparency_controller.cpp
    src/ui/overlay_host/input_transparency_controller.h
    src/ui/overlay_host/overlay_host.cpp
    src/ui/overlay_host/overlay_host.h
    src/ui/overlay_host/overlay_host_runtime_diagnostics.h
    src/ui/overlay_host/overlay_subtitle_widget_shell.cpp
    src/ui/overlay_host/overlay_subtitle_widget_shell.h
    src/ui/overlay_host/overlay_widget.h
    src/ui/overlay_host/overlay_widget_descriptor.cpp
    src/ui/overlay_host/overlay_widget_descriptor.h
    src/ui/overlay_host/overlay_widget_layout_manager.cpp
    src/ui/overlay_host/overlay_widget_layout_manager.h
    src/ui/overlay_host/overlay_widget_registry.cpp
    src/ui/overlay_host/overlay_widget_registry.h
    src/ui/overlay_host/overlay_widget_settings_store.cpp
    src/ui/overlay_host/overlay_widget_settings_store.h
    src/ui/overlay_host/overlay_widget_z_order_manager.cpp
    src/ui/overlay_host/overlay_widget_z_order_manager.h
    src/ui/overlay_host/subtitle_migration_geometry_policy.cpp
    src/ui/overlay_host/subtitle_migration_geometry_policy.h
    scratch/subtitle_real_app_session_soak_probe.cpp
)

qt_add_executable(LiveGameSubtitleRealAppSessionSoakProbe
    ${LIVEGAME_SUBTITLE_REAL_APP_SESSION_SOAK_PROBE_SOURCES}
)

set(LIVEGAME_SUBTITLE_REAL_GAME_WINDOW_VALIDATION_PROBE_SOURCES
    src/context/game_detector.cpp
    src/context/game_detector.h
    src/core/dialogue_display_commit_gate.cpp
    src/core/dialogue_display_commit_gate.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/subtitle_publisher_migration_controller.cpp
    src/core/subtitle_publisher_migration_controller.h
    src/core/types.h
    src/ui/overlay_host/input_transparency_controller.cpp
    src/ui/overlay_host/input_transparency_controller.h
    src/ui/overlay_host/overlay_host.cpp
    src/ui/overlay_host/overlay_host.h
    src/ui/overlay_host/overlay_host_runtime_diagnostics.h
    src/ui/overlay_host/overlay_subtitle_widget_shell.cpp
    src/ui/overlay_host/overlay_subtitle_widget_shell.h
    src/ui/overlay_host/overlay_widget.h
    src/ui/overlay_host/overlay_widget_descriptor.cpp
    src/ui/overlay_host/overlay_widget_descriptor.h
    src/ui/overlay_host/overlay_widget_layout_manager.cpp
    src/ui/overlay_host/overlay_widget_layout_manager.h
    src/ui/overlay_host/overlay_widget_registry.cpp
    src/ui/overlay_host/overlay_widget_registry.h
    src/ui/overlay_host/overlay_widget_settings_store.cpp
    src/ui/overlay_host/overlay_widget_settings_store.h
    src/ui/overlay_host/overlay_widget_z_order_manager.cpp
    src/ui/overlay_host/overlay_widget_z_order_manager.h
    src/ui/overlay_host/subtitle_migration_geometry_policy.cpp
    src/ui/overlay_host/subtitle_migration_geometry_policy.h
    scratch/subtitle_real_game_window_validation_probe.cpp
)

qt_add_executable(LiveGameSubtitleRealGameWindowValidationProbe
    ${LIVEGAME_SUBTITLE_REAL_GAME_WINDOW_VALIDATION_PROBE_SOURCES}
)

set(LIVEGAME_SUBTITLE_INTERNAL_RC_MIGRATION_EXPERIMENT_HARNESS_PROBE_SOURCES
    src/core/dialogue_display_commit_gate.cpp
    src/core/dialogue_display_commit_gate.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/subtitle_publisher_migration_controller.cpp
    src/core/subtitle_publisher_migration_controller.h
    src/core/types.h
    src/ui/overlay_host/input_transparency_controller.cpp
    src/ui/overlay_host/input_transparency_controller.h
    src/ui/overlay_host/overlay_host.cpp
    src/ui/overlay_host/overlay_host.h
    src/ui/overlay_host/overlay_host_runtime_diagnostics.h
    src/ui/overlay_host/overlay_subtitle_widget_shell.cpp
    src/ui/overlay_host/overlay_subtitle_widget_shell.h
    src/ui/overlay_host/overlay_widget.h
    src/ui/overlay_host/overlay_widget_descriptor.cpp
    src/ui/overlay_host/overlay_widget_descriptor.h
    src/ui/overlay_host/overlay_widget_layout_manager.cpp
    src/ui/overlay_host/overlay_widget_layout_manager.h
    src/ui/overlay_host/overlay_widget_registry.cpp
    src/ui/overlay_host/overlay_widget_registry.h
    src/ui/overlay_host/overlay_widget_settings_store.cpp
    src/ui/overlay_host/overlay_widget_settings_store.h
    src/ui/overlay_host/overlay_widget_z_order_manager.cpp
    src/ui/overlay_host/overlay_widget_z_order_manager.h
    src/ui/overlay_host/subtitle_migration_geometry_policy.cpp
    src/ui/overlay_host/subtitle_migration_geometry_policy.h
    scratch/subtitle_internal_rc_migration_experiment_harness_probe.cpp
)

qt_add_executable(LiveGameSubtitleInternalRcMigrationExperimentHarnessProbe
    ${LIVEGAME_SUBTITLE_INTERNAL_RC_MIGRATION_EXPERIMENT_HARNESS_PROBE_SOURCES}
)

set(LIVEGAME_SUBTITLE_CONTROLLED_PRODUCTION_ENABLEMENT_PROBE_SOURCES
    src/core/dialogue_display_commit_gate.cpp
    src/core/dialogue_display_commit_gate.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/subtitle_publisher_migration_controller.cpp
    src/core/subtitle_publisher_migration_controller.h
    src/core/types.h
    src/ui/overlay_host/input_transparency_controller.cpp
    src/ui/overlay_host/input_transparency_controller.h
    src/ui/overlay_host/overlay_host.cpp
    src/ui/overlay_host/overlay_host.h
    src/ui/overlay_host/overlay_host_runtime_diagnostics.h
    src/ui/overlay_host/overlay_subtitle_widget_shell.cpp
    src/ui/overlay_host/overlay_subtitle_widget_shell.h
    src/ui/overlay_host/overlay_widget.h
    src/ui/overlay_host/overlay_widget_descriptor.cpp
    src/ui/overlay_host/overlay_widget_descriptor.h
    src/ui/overlay_host/overlay_widget_layout_manager.cpp
    src/ui/overlay_host/overlay_widget_layout_manager.h
    src/ui/overlay_host/overlay_widget_registry.cpp
    src/ui/overlay_host/overlay_widget_registry.h
    src/ui/overlay_host/overlay_widget_settings_store.cpp
    src/ui/overlay_host/overlay_widget_settings_store.h
    src/ui/overlay_host/overlay_widget_z_order_manager.cpp
    src/ui/overlay_host/overlay_widget_z_order_manager.h
    src/ui/overlay_host/subtitle_migration_geometry_policy.cpp
    src/ui/overlay_host/subtitle_migration_geometry_policy.h
    scratch/subtitle_controlled_production_enablement_probe.cpp
)

qt_add_executable(LiveGameSubtitleControlledProductionEnablementProbe
    ${LIVEGAME_SUBTITLE_CONTROLLED_PRODUCTION_ENABLEMENT_PROBE_SOURCES}
)

set(LIVEGAME_SUBTITLE_CONTROLLED_OWNER_SESSION_DRY_RUN_PROBE_SOURCES
    src/core/dialogue_display_commit_gate.cpp
    src/core/dialogue_display_commit_gate.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/subtitle_publisher_migration_controller.cpp
    src/core/subtitle_publisher_migration_controller.h
    src/core/types.h
    src/ui/overlay_host/input_transparency_controller.cpp
    src/ui/overlay_host/input_transparency_controller.h
    src/ui/overlay_host/overlay_host.cpp
    src/ui/overlay_host/overlay_host.h
    src/ui/overlay_host/overlay_host_runtime_diagnostics.h
    src/ui/overlay_host/overlay_subtitle_widget_shell.cpp
    src/ui/overlay_host/overlay_subtitle_widget_shell.h
    src/ui/overlay_host/overlay_widget.h
    src/ui/overlay_host/overlay_widget_descriptor.cpp
    src/ui/overlay_host/overlay_widget_descriptor.h
    src/ui/overlay_host/overlay_widget_layout_manager.cpp
    src/ui/overlay_host/overlay_widget_layout_manager.h
    src/ui/overlay_host/overlay_widget_registry.cpp
    src/ui/overlay_host/overlay_widget_registry.h
    src/ui/overlay_host/overlay_widget_settings_store.cpp
    src/ui/overlay_host/overlay_widget_settings_store.h
    src/ui/overlay_host/overlay_widget_z_order_manager.cpp
    src/ui/overlay_host/overlay_widget_z_order_manager.h
    src/ui/overlay_host/subtitle_migration_geometry_policy.cpp
    src/ui/overlay_host/subtitle_migration_geometry_policy.h
    scratch/subtitle_controlled_owner_session_dry_run_probe.cpp
)

qt_add_executable(LiveGameSubtitleControlledOwnerSessionDryRunProbe
    ${LIVEGAME_SUBTITLE_CONTROLLED_OWNER_SESSION_DRY_RUN_PROBE_SOURCES}
)

set(LIVEGAME_SUBTITLE_CONTROLLED_OWNER_SESSION_REAL_WINDOW_PROBE_SOURCES
    src/core/dialogue_display_commit_gate.cpp
    src/core/dialogue_display_commit_gate.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/subtitle_publisher_migration_controller.cpp
    src/core/subtitle_publisher_migration_controller.h
    src/core/types.h
    src/ui/overlay_host/input_transparency_controller.cpp
    src/ui/overlay_host/input_transparency_controller.h
    src/ui/overlay_host/overlay_host.cpp
    src/ui/overlay_host/overlay_host.h
    src/ui/overlay_host/overlay_host_runtime_diagnostics.h
    src/ui/overlay_host/overlay_subtitle_widget_shell.cpp
    src/ui/overlay_host/overlay_subtitle_widget_shell.h
    src/ui/overlay_host/overlay_widget.h
    src/ui/overlay_host/overlay_widget_descriptor.cpp
    src/ui/overlay_host/overlay_widget_descriptor.h
    src/ui/overlay_host/overlay_widget_layout_manager.cpp
    src/ui/overlay_host/overlay_widget_layout_manager.h
    src/ui/overlay_host/overlay_widget_registry.cpp
    src/ui/overlay_host/overlay_widget_registry.h
    src/ui/overlay_host/overlay_widget_settings_store.cpp
    src/ui/overlay_host/overlay_widget_settings_store.h
    src/ui/overlay_host/overlay_widget_z_order_manager.cpp
    src/ui/overlay_host/overlay_widget_z_order_manager.h
    src/ui/overlay_host/subtitle_migration_geometry_policy.cpp
    src/ui/overlay_host/subtitle_migration_geometry_policy.h
    scratch/subtitle_controlled_owner_session_real_window_probe.cpp
)

qt_add_executable(LiveGameSubtitleControlledOwnerSessionRealWindowProbe
    ${LIVEGAME_SUBTITLE_CONTROLLED_OWNER_SESSION_REAL_WINDOW_PROBE_SOURCES}
)

set(LIVEGAME_SUBTITLE_CONTROLLED_OWNER_REAL_GAME_WINDOW_PROBE_SOURCES
    src/core/dialogue_display_commit_gate.cpp
    src/core/dialogue_display_commit_gate.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/subtitle_publisher_migration_controller.cpp
    src/core/subtitle_publisher_migration_controller.h
    src/core/types.h
    src/ui/overlay_host/input_transparency_controller.cpp
    src/ui/overlay_host/input_transparency_controller.h
    src/ui/overlay_host/overlay_host.cpp
    src/ui/overlay_host/overlay_host.h
    src/ui/overlay_host/overlay_host_runtime_diagnostics.h
    src/ui/overlay_host/overlay_subtitle_widget_shell.cpp
    src/ui/overlay_host/overlay_subtitle_widget_shell.h
    src/ui/overlay_host/overlay_widget.h
    src/ui/overlay_host/overlay_widget_descriptor.cpp
    src/ui/overlay_host/overlay_widget_descriptor.h
    src/ui/overlay_host/overlay_widget_layout_manager.cpp
    src/ui/overlay_host/overlay_widget_layout_manager.h
    src/ui/overlay_host/overlay_widget_registry.cpp
    src/ui/overlay_host/overlay_widget_registry.h
    src/ui/overlay_host/overlay_widget_settings_store.cpp
    src/ui/overlay_host/overlay_widget_settings_store.h
    src/ui/overlay_host/overlay_widget_z_order_manager.cpp
    src/ui/overlay_host/overlay_widget_z_order_manager.h
    src/ui/overlay_host/subtitle_migration_geometry_policy.cpp
    src/ui/overlay_host/subtitle_migration_geometry_policy.h
    scratch/subtitle_controlled_owner_real_game_window_probe.cpp
)

qt_add_executable(LiveGameSubtitleControlledOwnerRealGameWindowProbe
    ${LIVEGAME_SUBTITLE_CONTROLLED_OWNER_REAL_GAME_WINDOW_PROBE_SOURCES}
)

set(LIVEGAME_SUBTITLE_INTERNAL_RC_MULTIGAME_RERUN_PROBE_SOURCES
    src/core/dialogue_display_commit_gate.cpp
    src/core/dialogue_display_commit_gate.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/subtitle_publisher_migration_controller.cpp
    src/core/subtitle_publisher_migration_controller.h
    src/core/types.h
    src/ui/overlay_host/input_transparency_controller.cpp
    src/ui/overlay_host/input_transparency_controller.h
    src/ui/overlay_host/overlay_host.cpp
    src/ui/overlay_host/overlay_host.h
    src/ui/overlay_host/overlay_host_runtime_diagnostics.h
    src/ui/overlay_host/overlay_subtitle_widget_shell.cpp
    src/ui/overlay_host/overlay_subtitle_widget_shell.h
    src/ui/overlay_host/overlay_widget.h
    src/ui/overlay_host/overlay_widget_descriptor.cpp
    src/ui/overlay_host/overlay_widget_descriptor.h
    src/ui/overlay_host/overlay_widget_layout_manager.cpp
    src/ui/overlay_host/overlay_widget_layout_manager.h
    src/ui/overlay_host/overlay_widget_registry.cpp
    src/ui/overlay_host/overlay_widget_registry.h
    src/ui/overlay_host/overlay_widget_settings_store.cpp
    src/ui/overlay_host/overlay_widget_settings_store.h
    src/ui/overlay_host/overlay_widget_z_order_manager.cpp
    src/ui/overlay_host/overlay_widget_z_order_manager.h
    src/ui/overlay_host/subtitle_migration_geometry_policy.cpp
    src/ui/overlay_host/subtitle_migration_geometry_policy.h
    scratch/subtitle_internal_rc_multigame_rerun_probe.cpp
)

qt_add_executable(LiveGameSubtitleInternalRcMultiGameRerunProbe
    ${LIVEGAME_SUBTITLE_INTERNAL_RC_MULTIGAME_RERUN_PROBE_SOURCES}
)

set(LIVEGAME_SUBTITLE_INTERNAL_RC_REMAINING_GAME_SECONDARY_MONITOR_PROBE_SOURCES
    src/core/dialogue_display_commit_gate.cpp
    src/core/dialogue_display_commit_gate.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/subtitle_publisher_migration_controller.cpp
    src/core/subtitle_publisher_migration_controller.h
    src/core/types.h
    src/ui/overlay_host/input_transparency_controller.cpp
    src/ui/overlay_host/input_transparency_controller.h
    src/ui/overlay_host/overlay_host.cpp
    src/ui/overlay_host/overlay_host.h
    src/ui/overlay_host/overlay_host_runtime_diagnostics.h
    src/ui/overlay_host/overlay_subtitle_widget_shell.cpp
    src/ui/overlay_host/overlay_subtitle_widget_shell.h
    src/ui/overlay_host/overlay_widget.h
    src/ui/overlay_host/overlay_widget_descriptor.cpp
    src/ui/overlay_host/overlay_widget_descriptor.h
    src/ui/overlay_host/overlay_widget_layout_manager.cpp
    src/ui/overlay_host/overlay_widget_layout_manager.h
    src/ui/overlay_host/overlay_widget_registry.cpp
    src/ui/overlay_host/overlay_widget_registry.h
    src/ui/overlay_host/overlay_widget_settings_store.cpp
    src/ui/overlay_host/overlay_widget_settings_store.h
    src/ui/overlay_host/overlay_widget_z_order_manager.cpp
    src/ui/overlay_host/overlay_widget_z_order_manager.h
    src/ui/overlay_host/subtitle_migration_geometry_policy.cpp
    src/ui/overlay_host/subtitle_migration_geometry_policy.h
    scratch/subtitle_internal_rc_remaining_game_secondary_monitor_probe.cpp
)

qt_add_executable(LiveGameSubtitleInternalRcRemainingGameSecondaryMonitorProbe
    ${LIVEGAME_SUBTITLE_INTERNAL_RC_REMAINING_GAME_SECONDARY_MONITOR_PROBE_SOURCES}
)

set(LIVEGAME_SUBTITLE_EXTERNAL_WINDOW_INTERNAL_MIGRATION_VALIDATION_PROBE_SOURCES
    src/core/dialogue_display_commit_gate.cpp
    src/core/dialogue_display_commit_gate.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/subtitle_publisher_migration_controller.cpp
    src/core/subtitle_publisher_migration_controller.h
    src/core/types.h
    src/ui/overlay_host/input_transparency_controller.cpp
    src/ui/overlay_host/input_transparency_controller.h
    src/ui/overlay_host/overlay_host.cpp
    src/ui/overlay_host/overlay_host.h
    src/ui/overlay_host/overlay_host_runtime_diagnostics.h
    src/ui/overlay_host/overlay_subtitle_widget_shell.cpp
    src/ui/overlay_host/overlay_subtitle_widget_shell.h
    src/ui/overlay_host/overlay_widget.h
    src/ui/overlay_host/overlay_widget_descriptor.cpp
    src/ui/overlay_host/overlay_widget_descriptor.h
    src/ui/overlay_host/overlay_widget_layout_manager.cpp
    src/ui/overlay_host/overlay_widget_layout_manager.h
    src/ui/overlay_host/overlay_widget_registry.cpp
    src/ui/overlay_host/overlay_widget_registry.h
    src/ui/overlay_host/overlay_widget_settings_store.cpp
    src/ui/overlay_host/overlay_widget_settings_store.h
    src/ui/overlay_host/overlay_widget_z_order_manager.cpp
    src/ui/overlay_host/overlay_widget_z_order_manager.h
    src/ui/overlay_host/subtitle_migration_geometry_policy.cpp
    src/ui/overlay_host/subtitle_migration_geometry_policy.h
    scratch/subtitle_external_window_internal_migration_validation_probe.cpp
)

qt_add_executable(LiveGameSubtitleExternalWindowInternalMigrationValidationProbe
    ${LIVEGAME_SUBTITLE_EXTERNAL_WINDOW_INTERNAL_MIGRATION_VALIDATION_PROBE_SOURCES}
)

set(LIVEGAME_SUBTITLE_PROTECTED_AREA_GEOMETRY_POLICY_PROBE_SOURCES
    src/core/dialogue_display_commit_gate.cpp
    src/core/dialogue_display_commit_gate.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/subtitle_publisher_migration_controller.cpp
    src/core/subtitle_publisher_migration_controller.h
    src/core/types.h
    src/ui/overlay_host/input_transparency_controller.cpp
    src/ui/overlay_host/input_transparency_controller.h
    src/ui/overlay_host/overlay_host.cpp
    src/ui/overlay_host/overlay_host.h
    src/ui/overlay_host/overlay_host_runtime_diagnostics.h
    src/ui/overlay_host/overlay_subtitle_widget_shell.cpp
    src/ui/overlay_host/overlay_subtitle_widget_shell.h
    src/ui/overlay_host/overlay_widget.h
    src/ui/overlay_host/overlay_widget_descriptor.cpp
    src/ui/overlay_host/overlay_widget_descriptor.h
    src/ui/overlay_host/overlay_widget_layout_manager.cpp
    src/ui/overlay_host/overlay_widget_layout_manager.h
    src/ui/overlay_host/overlay_widget_registry.cpp
    src/ui/overlay_host/overlay_widget_registry.h
    src/ui/overlay_host/overlay_widget_settings_store.cpp
    src/ui/overlay_host/overlay_widget_settings_store.h
    src/ui/overlay_host/overlay_widget_z_order_manager.cpp
    src/ui/overlay_host/overlay_widget_z_order_manager.h
    src/ui/overlay_host/subtitle_migration_geometry_policy.cpp
    src/ui/overlay_host/subtitle_migration_geometry_policy.h
    scratch/subtitle_protected_area_geometry_policy_probe.cpp
)

qt_add_executable(LiveGameSubtitleProtectedAreaGeometryPolicyProbe
    ${LIVEGAME_SUBTITLE_PROTECTED_AREA_GEOMETRY_POLICY_PROBE_SOURCES}
)

set(LIVEGAME_SUBTITLE_TIMING_QUEUE_PARITY_PROBE_SOURCES
    src/core/dialogue_display_commit_gate.cpp
    src/core/dialogue_display_commit_gate.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/types.h
    scratch/subtitle_timing_queue_parity_probe.cpp
)

qt_add_executable(LiveGameSubtitleTimingQueueParityProbe
    ${LIVEGAME_SUBTITLE_TIMING_QUEUE_PARITY_PROBE_SOURCES}
)

set(LIVEGAME_CINEMATIC_PROGRESSIVE_REVISION_VALIDATION_PROBE_SOURCES ${LIVEGAME_SOURCES})
list(REMOVE_ITEM LIVEGAME_CINEMATIC_PROGRESSIVE_REVISION_VALIDATION_PROBE_SOURCES src/app/main.cpp)
list(APPEND LIVEGAME_CINEMATIC_PROGRESSIVE_REVISION_VALIDATION_PROBE_SOURCES
    scratch/cinematic_progressive_revision_validation_probe.cpp
)

qt_add_executable(LiveGameCinematicProgressiveRevisionValidationProbe
    ${LIVEGAME_CINEMATIC_PROGRESSIVE_REVISION_VALIDATION_PROBE_SOURCES}
)
target_include_directories(LiveGameCinematicProgressiveRevisionValidationProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_definitions(LiveGameCinematicProgressiveRevisionValidationProbe
    PRIVATE
        LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
        LIVEGAME_EXPERIMENTAL_REALTIME_STT=$<BOOL:${LIVEGAME_EXPERIMENTAL_REALTIME_STT}>
        LIVEGAME_ENABLE_PHASE1C_R2_PROBE_HOOK=1
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)
if(MSVC)
    target_compile_options(LiveGameCinematicProgressiveRevisionValidationProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
else()
    target_compile_options(LiveGameCinematicProgressiveRevisionValidationProbe PRIVATE -Wall -Wextra -Wpedantic)
endif()
target_link_libraries(LiveGameCinematicProgressiveRevisionValidationProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Network
        ${LIVEGAME_WEBSOCKETS_LIB}
        avrt
        crypt32
        d3d11
        dwmapi
        dxgi
        gdi32
        Mmdevapi
        ole32
        propsys
        uuid
        windowsapp
        winhttp
        winmm
)

set(LIVEGAME_TRANSLATION_FEED_MODEL_PROBE_SOURCES
    src/feed/translation_feed_entry.h
    src/feed/translation_feed_model.cpp
    src/feed/translation_feed_model.h
    src/feed/translation_feed_store.cpp
    src/feed/translation_feed_store.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/types.h
    src/core/utility.cpp
    src/core/utility.h
    scratch/translation_feed_model_probe.cpp
)

qt_add_executable(LiveGameTranslationFeedModelProbe ${LIVEGAME_TRANSLATION_FEED_MODEL_PROBE_SOURCES})

set(LIVEGAME_TRANSLATION_FEED_STORE_PROBE_SOURCES
    src/feed/translation_feed_entry.h
    src/feed/translation_feed_model.cpp
    src/feed/translation_feed_model.h
    src/feed/translation_feed_store.cpp
    src/feed/translation_feed_store.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/types.h
    src/core/utility.cpp
    src/core/utility.h
    scratch/translation_feed_store_probe.cpp
)

qt_add_executable(LiveGameTranslationFeedStoreProbe ${LIVEGAME_TRANSLATION_FEED_STORE_PROBE_SOURCES})

set(LIVEGAME_TRANSLATION_FEED_READBACK_PROBE_SOURCES
    src/feed/translation_correction_entry.h
    src/feed/translation_correction_capture.h
    src/feed/translation_correction_history_entry.h
    src/feed/translation_correction_history_model.cpp
    src/feed/translation_correction_history_model.h
    src/feed/translation_correction_model.cpp
    src/feed/translation_correction_model.h
    src/feed/translation_correction_review_model.cpp
    src/feed/translation_correction_review_model.h
    src/feed/translation_correction_review_state.h
    src/feed/translation_feed_entry.h
    src/feed/translation_feed_model.cpp
    src/feed/translation_feed_model.h
    src/feed/translation_feed_read_model.cpp
    src/feed/translation_feed_read_model.h
    src/feed/translation_feed_store.cpp
    src/feed/translation_feed_store.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/types.h
    src/core/utility.cpp
    src/core/utility.h
    scratch/translation_feed_readback_probe.cpp
)

qt_add_executable(LiveGameTranslationFeedReadbackProbe ${LIVEGAME_TRANSLATION_FEED_READBACK_PROBE_SOURCES})

set(LIVEGAME_TRANSLATION_FEED_UI_ADAPTER_PROBE_SOURCES
    src/feed/translation_correction_entry.h
    src/feed/translation_correction_history_entry.h
    src/feed/translation_correction_history_model.cpp
    src/feed/translation_correction_history_model.h
    src/feed/translation_correction_model.cpp
    src/feed/translation_correction_model.h
    src/feed/translation_correction_review_model.cpp
    src/feed/translation_correction_review_model.h
    src/feed/translation_correction_review_state.h
    src/feed/translation_feed_entry.h
    src/feed/translation_feed_model.cpp
    src/feed/translation_feed_model.h
    src/feed/translation_feed_read_model.cpp
    src/feed/translation_feed_read_model.h
    src/feed/translation_feed_ui_adapter.cpp
    src/feed/translation_feed_ui_adapter.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/types.h
    src/core/utility.cpp
    src/core/utility.h
    scratch/translation_feed_ui_adapter_probe.cpp
)

qt_add_executable(LiveGameTranslationFeedUiAdapterProbe ${LIVEGAME_TRANSLATION_FEED_UI_ADAPTER_PROBE_SOURCES})

set(LIVEGAME_TRANSLATION_FEED_RUNTIME_ACCEPTANCE_PROBE_SOURCES ${LIVEGAME_SOURCES})
list(REMOVE_ITEM LIVEGAME_TRANSLATION_FEED_RUNTIME_ACCEPTANCE_PROBE_SOURCES src/app/main.cpp)
list(APPEND LIVEGAME_TRANSLATION_FEED_RUNTIME_ACCEPTANCE_PROBE_SOURCES
    scratch/translation_feed_runtime_acceptance_probe.cpp
)

qt_add_executable(LiveGameTranslationFeedRuntimeAcceptanceProbe
    ${LIVEGAME_TRANSLATION_FEED_RUNTIME_ACCEPTANCE_PROBE_SOURCES}
)

set(LIVEGAME_PHASE3_PERSISTENT_FEED_ACCEPTANCE_PROBE_SOURCES ${LIVEGAME_SOURCES})
list(REMOVE_ITEM LIVEGAME_PHASE3_PERSISTENT_FEED_ACCEPTANCE_PROBE_SOURCES src/app/main.cpp)
list(APPEND LIVEGAME_PHASE3_PERSISTENT_FEED_ACCEPTANCE_PROBE_SOURCES
    scratch/phase3_persistent_feed_acceptance_probe.cpp
)

qt_add_executable(LiveGamePhase3PersistentFeedAcceptanceProbe
    ${LIVEGAME_PHASE3_PERSISTENT_FEED_ACCEPTANCE_PROBE_SOURCES}
)

set(LIVEGAME_TRANSLATION_CORRECTION_MODEL_PROBE_SOURCES
    src/feed/translation_correction_entry.h
    src/feed/translation_correction_model.cpp
    src/feed/translation_correction_model.h
    src/feed/translation_correction_store.cpp
    src/feed/translation_correction_store.h
    src/feed/translation_feed_entry.h
    src/feed/translation_feed_model.cpp
    src/feed/translation_feed_model.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/types.h
    src/core/utility.cpp
    src/core/utility.h
    scratch/translation_correction_model_probe.cpp
)

qt_add_executable(LiveGameTranslationCorrectionModelProbe ${LIVEGAME_TRANSLATION_CORRECTION_MODEL_PROBE_SOURCES})

set(LIVEGAME_TRANSLATION_CORRECTION_READBACK_PROBE_SOURCES
    src/feed/translation_correction_entry.h
    src/feed/translation_correction_history_entry.h
    src/feed/translation_correction_history_model.cpp
    src/feed/translation_correction_history_model.h
    src/feed/translation_correction_model.cpp
    src/feed/translation_correction_model.h
    src/feed/translation_correction_review_model.cpp
    src/feed/translation_correction_review_model.h
    src/feed/translation_correction_review_state.h
    src/feed/translation_feed_entry.h
    src/feed/translation_feed_model.cpp
    src/feed/translation_feed_model.h
    src/feed/translation_feed_read_model.cpp
    src/feed/translation_feed_read_model.h
    src/feed/translation_feed_ui_adapter.cpp
    src/feed/translation_feed_ui_adapter.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/types.h
    src/core/utility.cpp
    src/core/utility.h
    scratch/translation_correction_readback_probe.cpp
)

qt_add_executable(LiveGameTranslationCorrectionReadbackProbe ${LIVEGAME_TRANSLATION_CORRECTION_READBACK_PROBE_SOURCES})

set(LIVEGAME_TRANSLATION_CORRECTION_CAPTURE_PROBE_SOURCES ${LIVEGAME_SOURCES})
list(REMOVE_ITEM LIVEGAME_TRANSLATION_CORRECTION_CAPTURE_PROBE_SOURCES src/app/main.cpp)
list(APPEND LIVEGAME_TRANSLATION_CORRECTION_CAPTURE_PROBE_SOURCES
    scratch/translation_correction_capture_probe.cpp
)

qt_add_executable(LiveGameTranslationCorrectionCaptureProbe
    ${LIVEGAME_TRANSLATION_CORRECTION_CAPTURE_PROBE_SOURCES}
)

set(LIVEGAME_TRANSLATION_CORRECTION_UI_CAPTURE_PROBE_SOURCES ${LIVEGAME_SOURCES})
list(REMOVE_ITEM LIVEGAME_TRANSLATION_CORRECTION_UI_CAPTURE_PROBE_SOURCES src/app/main.cpp)
list(APPEND LIVEGAME_TRANSLATION_CORRECTION_UI_CAPTURE_PROBE_SOURCES
    scratch/translation_correction_ui_capture_probe.cpp
)

qt_add_executable(LiveGameTranslationCorrectionUiCaptureProbe
    ${LIVEGAME_TRANSLATION_CORRECTION_UI_CAPTURE_PROBE_SOURCES}
)

set(LIVEGAME_TRANSLATION_CORRECTION_HISTORY_PROBE_SOURCES ${LIVEGAME_SOURCES})
list(REMOVE_ITEM LIVEGAME_TRANSLATION_CORRECTION_HISTORY_PROBE_SOURCES src/app/main.cpp)
list(APPEND LIVEGAME_TRANSLATION_CORRECTION_HISTORY_PROBE_SOURCES
    scratch/translation_correction_history_probe.cpp
)

qt_add_executable(LiveGameTranslationCorrectionHistoryProbe
    ${LIVEGAME_TRANSLATION_CORRECTION_HISTORY_PROBE_SOURCES}
)

set(LIVEGAME_TRANSLATION_CORRECTION_REVIEW_STATE_PROBE_SOURCES ${LIVEGAME_SOURCES})
list(REMOVE_ITEM LIVEGAME_TRANSLATION_CORRECTION_REVIEW_STATE_PROBE_SOURCES src/app/main.cpp)
list(APPEND LIVEGAME_TRANSLATION_CORRECTION_REVIEW_STATE_PROBE_SOURCES
    scratch/translation_correction_review_state_probe.cpp
)

qt_add_executable(LiveGameTranslationCorrectionReviewStateProbe
    ${LIVEGAME_TRANSLATION_CORRECTION_REVIEW_STATE_PROBE_SOURCES}
)

set(LIVEGAME_TRANSLATION_CORRECTION_REVIEW_QUEUE_PROBE_SOURCES ${LIVEGAME_SOURCES})
list(REMOVE_ITEM LIVEGAME_TRANSLATION_CORRECTION_REVIEW_QUEUE_PROBE_SOURCES src/app/main.cpp)
list(APPEND LIVEGAME_TRANSLATION_CORRECTION_REVIEW_QUEUE_PROBE_SOURCES
    scratch/translation_correction_review_queue_probe.cpp
)

qt_add_executable(LiveGameTranslationCorrectionReviewQueueProbe
    ${LIVEGAME_TRANSLATION_CORRECTION_REVIEW_QUEUE_PROBE_SOURCES}
)

set(LIVEGAME_TRANSLATION_CORRECTION_CONFLICT_PROBE_SOURCES ${LIVEGAME_SOURCES})
list(REMOVE_ITEM LIVEGAME_TRANSLATION_CORRECTION_CONFLICT_PROBE_SOURCES src/app/main.cpp)
list(APPEND LIVEGAME_TRANSLATION_CORRECTION_CONFLICT_PROBE_SOURCES
    scratch/translation_correction_conflict_probe.cpp
)

qt_add_executable(LiveGameTranslationCorrectionConflictProbe
    ${LIVEGAME_TRANSLATION_CORRECTION_CONFLICT_PROBE_SOURCES}
)

set(LIVEGAME_TRANSLATION_CORRECTION_REVIEW_DECISION_PROBE_SOURCES ${LIVEGAME_SOURCES})
list(REMOVE_ITEM LIVEGAME_TRANSLATION_CORRECTION_REVIEW_DECISION_PROBE_SOURCES src/app/main.cpp)
list(APPEND LIVEGAME_TRANSLATION_CORRECTION_REVIEW_DECISION_PROBE_SOURCES
    scratch/translation_correction_review_decision_probe.cpp
)

qt_add_executable(LiveGameTranslationCorrectionReviewDecisionProbe
    ${LIVEGAME_TRANSLATION_CORRECTION_REVIEW_DECISION_PROBE_SOURCES}
)

set(LIVEGAME_TRANSLATION_CORRECTION_REVIEW_DECISION_READBACK_PROBE_SOURCES ${LIVEGAME_SOURCES})
list(REMOVE_ITEM LIVEGAME_TRANSLATION_CORRECTION_REVIEW_DECISION_READBACK_PROBE_SOURCES src/app/main.cpp)
list(APPEND LIVEGAME_TRANSLATION_CORRECTION_REVIEW_DECISION_READBACK_PROBE_SOURCES
    scratch/translation_correction_review_decision_readback_probe.cpp
)

qt_add_executable(LiveGameTranslationCorrectionReviewDecisionReadbackProbe
    ${LIVEGAME_TRANSLATION_CORRECTION_REVIEW_DECISION_READBACK_PROBE_SOURCES}
)

set(LIVEGAME_TRANSLATION_CORRECTION_PRIVACY_PROBE_SOURCES ${LIVEGAME_SOURCES})
list(REMOVE_ITEM LIVEGAME_TRANSLATION_CORRECTION_PRIVACY_PROBE_SOURCES src/app/main.cpp)
list(APPEND LIVEGAME_TRANSLATION_CORRECTION_PRIVACY_PROBE_SOURCES
    scratch/translation_correction_privacy_probe.cpp
)

qt_add_executable(LiveGameTranslationCorrectionPrivacyProbe
    ${LIVEGAME_TRANSLATION_CORRECTION_PRIVACY_PROBE_SOURCES}
)

set(LIVEGAME_TRANSLATION_CORRECTION_SCOPE_GATE_PROBE_SOURCES ${LIVEGAME_SOURCES})
list(REMOVE_ITEM LIVEGAME_TRANSLATION_CORRECTION_SCOPE_GATE_PROBE_SOURCES src/app/main.cpp)
list(APPEND LIVEGAME_TRANSLATION_CORRECTION_SCOPE_GATE_PROBE_SOURCES
    scratch/translation_correction_scope_gate_probe.cpp
)

qt_add_executable(LiveGameTranslationCorrectionScopeGateProbe
    ${LIVEGAME_TRANSLATION_CORRECTION_SCOPE_GATE_PROBE_SOURCES}
)

set(LIVEGAME_TRANSLATION_CORRECTION_PHRASE_IDENTITY_PROBE_SOURCES ${LIVEGAME_SOURCES})
list(REMOVE_ITEM LIVEGAME_TRANSLATION_CORRECTION_PHRASE_IDENTITY_PROBE_SOURCES src/app/main.cpp)
list(APPEND LIVEGAME_TRANSLATION_CORRECTION_PHRASE_IDENTITY_PROBE_SOURCES
    scratch/translation_correction_phrase_identity_probe.cpp
)

qt_add_executable(LiveGameTranslationCorrectionPhraseIdentityProbe
    ${LIVEGAME_TRANSLATION_CORRECTION_PHRASE_IDENTITY_PROBE_SOURCES}
)

set(LIVEGAME_TRANSLATION_CORRECTION_MEMORY_MODEL_PROBE_COMMON_SOURCES
    src/core/logging.cpp
    src/core/logging.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/types.h
    src/core/utility.cpp
    src/core/utility.h
    src/feed/translation_correction_conflict_model.cpp
    src/feed/translation_correction_conflict_model.h
    src/feed/translation_correction_entry.h
    src/feed/translation_correction_history_entry.h
    src/feed/translation_correction_history_model.cpp
    src/feed/translation_correction_history_model.h
    src/feed/translation_correction_history_store.cpp
    src/feed/translation_correction_history_store.h
    src/feed/translation_correction_memory_approval_entry.h
    src/feed/translation_correction_memory_approval_model.cpp
    src/feed/translation_correction_memory_approval_model.h
    src/feed/translation_correction_memory_approval_store.cpp
    src/feed/translation_correction_memory_approval_store.h
    src/feed/translation_correction_memory_candidate_entry.h
    src/feed/translation_correction_memory_candidate_model.cpp
    src/feed/translation_correction_memory_candidate_model.h
    src/feed/translation_correction_memory_candidate_store.cpp
    src/feed/translation_correction_memory_candidate_store.h
    src/feed/translation_correction_memory_text_resolver.cpp
    src/feed/translation_correction_memory_text_resolver.h
    src/feed/translation_correction_model.cpp
    src/feed/translation_correction_model.h
    src/feed/translation_correction_phrase_identity_model.cpp
    src/feed/translation_correction_phrase_identity_model.h
    src/feed/translation_correction_privacy_action_model.cpp
    src/feed/translation_correction_privacy_action_model.h
    src/feed/translation_correction_review_decision_model.cpp
    src/feed/translation_correction_review_decision_model.h
    src/feed/translation_correction_review_decision_store.cpp
    src/feed/translation_correction_review_decision_store.h
    src/feed/translation_correction_review_model.cpp
    src/feed/translation_correction_review_model.h
    src/feed/translation_correction_review_queue_model.cpp
    src/feed/translation_correction_review_queue_model.h
    src/feed/translation_correction_review_state.h
    src/feed/translation_correction_scope_gate_model.cpp
    src/feed/translation_correction_scope_gate_model.h
    src/feed/translation_correction_store.cpp
    src/feed/translation_correction_store.h
    src/feed/translation_feed_entry.h
    src/feed/translation_feed_model.cpp
    src/feed/translation_feed_model.h
    src/feed/translation_feed_read_model.cpp
    src/feed/translation_feed_read_model.h
    src/feed/translation_feed_store.cpp
    src/feed/translation_feed_store.h
    src/feed/translation_feed_ui_adapter.cpp
    src/feed/translation_feed_ui_adapter.h
)

set(LIVEGAME_TRANSLATION_CORRECTION_PROFILE_SCOPE_PROBE_SOURCES
    ${LIVEGAME_TRANSLATION_CORRECTION_MEMORY_MODEL_PROBE_COMMON_SOURCES}
    scratch/translation_correction_profile_scope_probe.cpp
)

qt_add_executable(LiveGameTranslationCorrectionProfileScopeProbe
    ${LIVEGAME_TRANSLATION_CORRECTION_PROFILE_SCOPE_PROBE_SOURCES}
)

set(LIVEGAME_TRANSLATION_CORRECTION_MEMORY_APPROVAL_PROBE_SOURCES
    ${LIVEGAME_TRANSLATION_CORRECTION_MEMORY_MODEL_PROBE_COMMON_SOURCES}
    scratch/translation_correction_memory_approval_probe.cpp
)

qt_add_executable(LiveGameTranslationCorrectionMemoryApprovalProbe
    ${LIVEGAME_TRANSLATION_CORRECTION_MEMORY_APPROVAL_PROBE_SOURCES}
)

set(LIVEGAME_TRANSLATION_CORRECTION_MEMORY_APPROVAL_READBACK_PROBE_SOURCES
    ${LIVEGAME_TRANSLATION_CORRECTION_MEMORY_MODEL_PROBE_COMMON_SOURCES}
    scratch/translation_correction_memory_approval_readback_probe.cpp
)

qt_add_executable(LiveGameTranslationCorrectionMemoryApprovalReadbackProbe
    ${LIVEGAME_TRANSLATION_CORRECTION_MEMORY_APPROVAL_READBACK_PROBE_SOURCES}
)

set(LIVEGAME_TRANSLATION_CORRECTION_MEMORY_CANDIDATE_PROBE_SOURCES
    ${LIVEGAME_TRANSLATION_CORRECTION_MEMORY_MODEL_PROBE_COMMON_SOURCES}
    scratch/translation_correction_memory_candidate_probe.cpp
)

qt_add_executable(LiveGameTranslationCorrectionMemoryCandidateProbe
    ${LIVEGAME_TRANSLATION_CORRECTION_MEMORY_CANDIDATE_PROBE_SOURCES}
)

set(LIVEGAME_TRANSLATION_CORRECTION_MEMORY_CANDIDATE_READBACK_PROBE_SOURCES
    ${LIVEGAME_TRANSLATION_CORRECTION_MEMORY_MODEL_PROBE_COMMON_SOURCES}
    scratch/translation_correction_memory_candidate_readback_probe.cpp
)

qt_add_executable(LiveGameTranslationCorrectionMemoryCandidateReadbackProbe
    ${LIVEGAME_TRANSLATION_CORRECTION_MEMORY_CANDIDATE_READBACK_PROBE_SOURCES}
)

set(LIVEGAME_TRANSLATION_CORRECTION_MEMORY_TEXT_RESOLUTION_PROBE_SOURCES
    ${LIVEGAME_TRANSLATION_CORRECTION_MEMORY_MODEL_PROBE_COMMON_SOURCES}
    scratch/translation_correction_memory_text_resolution_probe.cpp
)

qt_add_executable(LiveGameTranslationCorrectionMemoryTextResolutionProbe
    ${LIVEGAME_TRANSLATION_CORRECTION_MEMORY_TEXT_RESOLUTION_PROBE_SOURCES}
)

set(LIVEGAME_GAME_MEMORY_STORE_PROBE_SOURCES ${LIVEGAME_SOURCES})
list(REMOVE_ITEM LIVEGAME_GAME_MEMORY_STORE_PROBE_SOURCES src/app/main.cpp)
list(APPEND LIVEGAME_GAME_MEMORY_STORE_PROBE_SOURCES
    scratch/game_memory_store_probe.cpp
)

qt_add_executable(LiveGameGameMemoryStoreProbe
    ${LIVEGAME_GAME_MEMORY_STORE_PROBE_SOURCES}
)

set(LIVEGAME_GAME_MEMORY_INGESTION_PROBE_SOURCES ${LIVEGAME_SOURCES})
list(REMOVE_ITEM LIVEGAME_GAME_MEMORY_INGESTION_PROBE_SOURCES src/app/main.cpp)
list(APPEND LIVEGAME_GAME_MEMORY_INGESTION_PROBE_SOURCES
    scratch/game_memory_ingestion_probe.cpp
)

qt_add_executable(LiveGameGameMemoryIngestionProbe
    ${LIVEGAME_GAME_MEMORY_INGESTION_PROBE_SOURCES}
)

set(LIVEGAME_GAME_MEMORY_READBACK_PROBE_SOURCES ${LIVEGAME_SOURCES})
list(REMOVE_ITEM LIVEGAME_GAME_MEMORY_READBACK_PROBE_SOURCES src/app/main.cpp)
list(APPEND LIVEGAME_GAME_MEMORY_READBACK_PROBE_SOURCES
    scratch/game_memory_readback_probe.cpp
)

qt_add_executable(LiveGameGameMemoryReadbackProbe
    ${LIVEGAME_GAME_MEMORY_READBACK_PROBE_SOURCES}
)

set(LIVEGAME_GAME_MEMORY_RUNTIME_ELIGIBILITY_PROBE_SOURCES ${LIVEGAME_SOURCES})
list(REMOVE_ITEM LIVEGAME_GAME_MEMORY_RUNTIME_ELIGIBILITY_PROBE_SOURCES src/app/main.cpp)
list(APPEND LIVEGAME_GAME_MEMORY_RUNTIME_ELIGIBILITY_PROBE_SOURCES
    scratch/game_memory_runtime_eligibility_probe.cpp
)

qt_add_executable(LiveGameGameMemoryRuntimeEligibilityProbe
    ${LIVEGAME_GAME_MEMORY_RUNTIME_ELIGIBILITY_PROBE_SOURCES}
)

set(LIVEGAME_GAME_MEMORY_RETRIEVAL_POLICY_PROBE_SOURCES ${LIVEGAME_SOURCES})
list(REMOVE_ITEM LIVEGAME_GAME_MEMORY_RETRIEVAL_POLICY_PROBE_SOURCES src/app/main.cpp)
list(APPEND LIVEGAME_GAME_MEMORY_RETRIEVAL_POLICY_PROBE_SOURCES
    scratch/game_memory_retrieval_policy_probe.cpp
)

qt_add_executable(LiveGameGameMemoryRetrievalPolicyProbe
    ${LIVEGAME_GAME_MEMORY_RETRIEVAL_POLICY_PROBE_SOURCES}
)

set(LIVEGAME_GAME_MEMORY_PROMPT_PAYLOAD_PROBE_SOURCES ${LIVEGAME_SOURCES})
list(REMOVE_ITEM LIVEGAME_GAME_MEMORY_PROMPT_PAYLOAD_PROBE_SOURCES src/app/main.cpp)
list(APPEND LIVEGAME_GAME_MEMORY_PROMPT_PAYLOAD_PROBE_SOURCES
    scratch/game_memory_prompt_payload_probe.cpp
)

qt_add_executable(LiveGameGameMemoryPromptPayloadProbe
    ${LIVEGAME_GAME_MEMORY_PROMPT_PAYLOAD_PROBE_SOURCES}
)

set(LIVEGAME_GAME_MEMORY_RUNTIME_PIPELINE_PROBE_SOURCES ${LIVEGAME_SOURCES})
list(REMOVE_ITEM LIVEGAME_GAME_MEMORY_RUNTIME_PIPELINE_PROBE_SOURCES src/app/main.cpp)
list(APPEND LIVEGAME_GAME_MEMORY_RUNTIME_PIPELINE_PROBE_SOURCES
    scratch/game_memory_runtime_pipeline_probe.cpp
)

qt_add_executable(LiveGameGameMemoryRuntimePipelineProbe
    ${LIVEGAME_GAME_MEMORY_RUNTIME_PIPELINE_PROBE_SOURCES}
)

set(LIVEGAME_GAME_MEMORY_RUNTIME_PERFORMANCE_PROBE_SOURCES
    src/core/complete_utterance_authority.cpp
    src/core/complete_utterance_authority.h
    src/core/feature_flags.cpp
    src/core/feature_flags.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/openai_model_config.cpp
    src/core/openai_model_config.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/product_preferences.cpp
    src/core/product_preferences.h
    src/core/types.h
    src/core/utility.cpp
    src/core/utility.h
    src/feed/game_memory_model.cpp
    src/feed/game_memory_model.h
    src/feed/game_memory_prompt_payload_model.cpp
    src/feed/game_memory_prompt_payload_model.h
    src/feed/game_memory_read_model.cpp
    src/feed/game_memory_read_model.h
    src/feed/game_memory_record.h
    src/feed/game_memory_retrieval_policy_model.cpp
    src/feed/game_memory_retrieval_policy_model.h
    src/feed/game_memory_runtime_eligibility_model.cpp
    src/feed/game_memory_runtime_eligibility_model.h
    src/feed/game_memory_runtime_pipeline.cpp
    src/feed/game_memory_runtime_pipeline.h
    src/feed/game_memory_runtime_pipeline_provider.cpp
    src/feed/game_memory_runtime_pipeline_provider.h
    src/feed/game_memory_store.cpp
    src/feed/game_memory_store.h
    src/feed/translation_correction_model.cpp
    src/feed/translation_correction_model.h
    src/feed/translation_feed_entry.h
    src/translation/gaming_context_engine.cpp
    src/translation/gaming_context_engine.h
    src/translation/openai_translator.cpp
    src/translation/openai_translator.h
    src/translation/proper_noun_dictionary.cpp
    src/translation/proper_noun_dictionary.h
    src/translation/proper_noun_engine.cpp
    src/translation/proper_noun_engine.h
    src/translation/terminology_dictionary.cpp
    src/translation/terminology_dictionary.h
    src/translation/translation_context_builder.cpp
    src/translation/translation_context_builder.h
    scratch/game_memory_runtime_performance_probe.cpp
)

qt_add_executable(LiveGameGameMemoryRuntimePerformanceProbe
    ${LIVEGAME_GAME_MEMORY_RUNTIME_PERFORMANCE_PROBE_SOURCES}
)

set(LIVEGAME_GAME_MEMORY_CONTROLLED_ENABLEMENT_PROBE_SOURCES
    ${LIVEGAME_GAME_MEMORY_RUNTIME_PERFORMANCE_PROBE_SOURCES}
)
list(REMOVE_ITEM LIVEGAME_GAME_MEMORY_CONTROLLED_ENABLEMENT_PROBE_SOURCES
    scratch/game_memory_runtime_performance_probe.cpp
)
list(APPEND LIVEGAME_GAME_MEMORY_CONTROLLED_ENABLEMENT_PROBE_SOURCES
    scratch/game_memory_controlled_enablement_probe.cpp
)

qt_add_executable(LiveGameGameMemoryControlledEnablementProbe
    ${LIVEGAME_GAME_MEMORY_CONTROLLED_ENABLEMENT_PROBE_SOURCES}
)

set(LIVEGAME_GAME_MEMORY_LIMITED_BETA_HARNESS_PROBE_SOURCES
    ${LIVEGAME_GAME_MEMORY_CONTROLLED_ENABLEMENT_PROBE_SOURCES}
)
list(REMOVE_ITEM LIVEGAME_GAME_MEMORY_LIMITED_BETA_HARNESS_PROBE_SOURCES
    scratch/game_memory_controlled_enablement_probe.cpp
)
list(APPEND LIVEGAME_GAME_MEMORY_LIMITED_BETA_HARNESS_PROBE_SOURCES
    scratch/game_memory_limited_beta_harness_probe.cpp
)

qt_add_executable(LiveGameGameMemoryLimitedBetaHarnessProbe
    ${LIVEGAME_GAME_MEMORY_LIMITED_BETA_HARNESS_PROBE_SOURCES}
)

set(LIVEGAME_GAME_MEMORY_EXTENDED_BETA_SOAK_PROBE_SOURCES
    ${LIVEGAME_GAME_MEMORY_LIMITED_BETA_HARNESS_PROBE_SOURCES}
)
list(REMOVE_ITEM LIVEGAME_GAME_MEMORY_EXTENDED_BETA_SOAK_PROBE_SOURCES
    scratch/game_memory_limited_beta_harness_probe.cpp
)
list(APPEND LIVEGAME_GAME_MEMORY_EXTENDED_BETA_SOAK_PROBE_SOURCES
    scratch/game_memory_extended_beta_soak_probe.cpp
)

qt_add_executable(LiveGameGameMemoryExtendedBetaSoakProbe
    ${LIVEGAME_GAME_MEMORY_EXTENDED_BETA_SOAK_PROBE_SOURCES}
)

set(LIVEGAME_GAME_MEMORY_APPCONTROLLER_WIRING_PROBE_SOURCES ${LIVEGAME_SOURCES})
list(REMOVE_ITEM LIVEGAME_GAME_MEMORY_APPCONTROLLER_WIRING_PROBE_SOURCES src/app/main.cpp)
list(APPEND LIVEGAME_GAME_MEMORY_APPCONTROLLER_WIRING_PROBE_SOURCES
    scratch/game_memory_appcontroller_wiring_probe.cpp
)

qt_add_executable(LiveGameGameMemoryAppControllerWiringProbe
    ${LIVEGAME_GAME_MEMORY_APPCONTROLLER_WIRING_PROBE_SOURCES}
)

set(LIVEGAME_GAME_MEMORY_PRODUCT_BETA_ROLLOUT_PROBE_SOURCES ${LIVEGAME_GAME_MEMORY_APPCONTROLLER_WIRING_PROBE_SOURCES})
list(REMOVE_ITEM LIVEGAME_GAME_MEMORY_PRODUCT_BETA_ROLLOUT_PROBE_SOURCES
    scratch/game_memory_appcontroller_wiring_probe.cpp
)
list(APPEND LIVEGAME_GAME_MEMORY_PRODUCT_BETA_ROLLOUT_PROBE_SOURCES
    scratch/game_memory_product_beta_rollout_probe.cpp
)

qt_add_executable(LiveGameGameMemoryProductBetaRolloutProbe
    ${LIVEGAME_GAME_MEMORY_PRODUCT_BETA_ROLLOUT_PROBE_SOURCES}
)

set(LIVEGAME_GAME_MEMORY_PROMPT_CONTEXT_INTEGRATION_PROBE_SOURCES
    src/core/complete_utterance_authority.cpp
    src/core/complete_utterance_authority.h
    src/core/feature_flags.cpp
    src/core/feature_flags.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/openai_model_config.cpp
    src/core/openai_model_config.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/product_preferences.cpp
    src/core/product_preferences.h
    src/core/types.h
    src/core/utility.cpp
    src/core/utility.h
    src/feed/translation_feed_entry.h
    src/translation/gaming_context_engine.cpp
    src/translation/gaming_context_engine.h
    src/translation/openai_translator.cpp
    src/translation/openai_translator.h
    src/translation/proper_noun_dictionary.cpp
    src/translation/proper_noun_dictionary.h
    src/translation/proper_noun_engine.cpp
    src/translation/proper_noun_engine.h
    src/translation/terminology_dictionary.cpp
    src/translation/terminology_dictionary.h
    src/translation/translation_context_builder.cpp
    src/translation/translation_context_builder.h
    scratch/game_memory_prompt_context_integration_probe.cpp
)

qt_add_executable(LiveGameGameMemoryPromptContextIntegrationProbe
    ${LIVEGAME_GAME_MEMORY_PROMPT_CONTEXT_INTEGRATION_PROBE_SOURCES}
)

set(LIVEGAME_SOURCE_ASSEMBLER_PROBE_SOURCES
    src/core/continuous_speech_source_assembler.cpp
    src/core/continuous_speech_source_assembler.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/non_speech_dialogue_classifier.cpp
    src/core/non_speech_dialogue_classifier.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/product_preferences.cpp
    src/core/product_preferences.h
    src/core/source_commit_gate.cpp
    src/core/source_commit_gate.h
    src/core/source_transcript_quality_gate.cpp
    src/core/source_transcript_quality_gate.h
    src/core/stt_sanity_guard.cpp
    src/core/stt_sanity_guard.h
    src/core/types.h
    src/core/utility.cpp
    src/core/utility.h
    scratch/source_assembler_probe.cpp
)

qt_add_executable(LiveGameSourceAssemblerProbe ${LIVEGAME_SOURCE_ASSEMBLER_PROBE_SOURCES})

set(LIVEGAME_COMPLETE_UTTERANCE_AUTHORITY_PROBE_SOURCES
    src/core/complete_utterance_authority.cpp
    src/core/complete_utterance_authority.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/utility.cpp
    src/core/utility.h
    scratch/complete_utterance_authority_probe.cpp
)

qt_add_executable(CompleteUtteranceAuthorityProbe ${LIVEGAME_COMPLETE_UTTERANCE_AUTHORITY_PROBE_SOURCES})

set(LIVEGAME_TRANSLATION_REVISION_DOMINANCE_PROBE_SOURCES
    src/core/complete_utterance_authority.cpp
    src/core/complete_utterance_authority.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/utility.cpp
    src/core/utility.h
    scratch/translation_revision_dominance_probe.cpp
)

qt_add_executable(TranslationRevisionDominanceProbe ${LIVEGAME_TRANSLATION_REVISION_DOMINANCE_PROBE_SOURCES})

set(LIVEGAME_DEEP_DIALOGUE_TRANSLATION_PROBE_SOURCES
    src/core/complete_utterance_authority.cpp
    src/core/complete_utterance_authority.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/utility.cpp
    src/core/utility.h
    scratch/deep_dialogue_translation_probe.cpp
)

qt_add_executable(DeepDialogueTranslationProbe ${LIVEGAME_DEEP_DIALOGUE_TRANSLATION_PROBE_SOURCES})

set(LIVEGAME_DISPLAY_FULLER_REVISION_PROBE_SOURCES
    src/core/complete_utterance_authority.cpp
    src/core/complete_utterance_authority.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/utility.cpp
    src/core/utility.h
    scratch/display_fuller_revision_probe.cpp
)

qt_add_executable(DisplayFullerRevisionProbe ${LIVEGAME_DISPLAY_FULLER_REVISION_PROBE_SOURCES})

if(LIVEGAME_EXPERIMENTAL_REALTIME_STT)
    set(LIVEGAME_REALTIME_AUDIO_CONVERSION_PROBE_SOURCES
        src/core/types.h
        src/stt/realtime_audio_converter.cpp
        src/stt/realtime_audio_converter.h
        scratch/realtime_audio_conversion_probe.cpp
    )

    qt_add_executable(LiveGameRealtimeAudioConversionProbe ${LIVEGAME_REALTIME_AUDIO_CONVERSION_PROBE_SOURCES})

    set(LIVEGAME_REALTIME_TRANSCRIPTION_CLIENT_PROBE_SOURCES
        src/core/logging.cpp
        src/core/logging.h
        src/core/openai_model_config.cpp
        src/core/openai_model_config.h
        src/core/pipeline_diagnostics.cpp
        src/core/pipeline_diagnostics.h
        src/core/types.h
        src/core/utility.cpp
        src/core/utility.h
        src/stt/realtime_audio_converter.cpp
        src/stt/realtime_audio_converter.h
        src/stt/realtime_transcription_client.cpp
        src/stt/realtime_transcription_client.h
        scratch/realtime_transcription_client_probe.cpp
    )

    qt_add_executable(LiveGameRealtimeTranscriptionClientProbe ${LIVEGAME_REALTIME_TRANSCRIPTION_CLIENT_PROBE_SOURCES})

    set(LIVEGAME_REALTIME_POLICY_INTEGRATION_PROBE_SOURCES
        src/core/live_translation_policy.cpp
        src/core/live_translation_policy.h
        src/core/logging.cpp
        src/core/logging.h
        src/core/openai_model_config.cpp
        src/core/openai_model_config.h
        src/core/pipeline_diagnostics.cpp
        src/core/pipeline_diagnostics.h
        src/core/types.h
        src/core/utility.cpp
        src/core/utility.h
        scratch/realtime_policy_integration_probe.cpp
    )

    qt_add_executable(LiveGameRealtimePolicyIntegrationProbe ${LIVEGAME_REALTIME_POLICY_INTEGRATION_PROBE_SOURCES})
endif()

set(LIVEGAME_RUNTIME_DETOX_PROBE_SOURCES
    src/core/config_manager.cpp
    src/core/config_manager.h
    src/core/feature_flags.cpp
    src/core/feature_flags.h
    src/core/continuous_speech_source_assembler.cpp
    src/core/continuous_speech_source_assembler.h
    src/core/dialogue_display_commit_gate.cpp
    src/core/dialogue_display_commit_gate.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/openai_model_config.cpp
    src/core/openai_model_config.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/product_preferences.cpp
    src/core/product_preferences.h
    src/core/types.h
    scratch/runtime_architecture_detox_probe.cpp
)

qt_add_executable(LiveGameRuntimeDetoxProbe ${LIVEGAME_RUNTIME_DETOX_PROBE_SOURCES})

set(LIVEGAME_STT_ACCURACY_PROBE_SOURCES
    src/audio/audio_ring_buffer.cpp
    src/audio/audio_ring_buffer.h
    src/audio/audio_frontend_analyzer.cpp
    src/audio/audio_frontend_analyzer.h
    src/audio/speech_segmenter.cpp
    src/audio/speech_segmenter.h
    src/audio/voice_focused_audio_preprocessor.cpp
    src/audio/voice_focused_audio_preprocessor.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/non_speech_dialogue_classifier.cpp
    src/core/non_speech_dialogue_classifier.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/product_preferences.cpp
    src/core/product_preferences.h
    src/core/config_manager.cpp
    src/core/config_manager.h
    src/core/feature_flags.cpp
    src/core/feature_flags.h
    src/core/openai_model_config.cpp
    src/core/openai_model_config.h
    src/core/stt_sanity_guard.cpp
    src/core/stt_sanity_guard.h
    src/core/source_transcript_quality_gate.cpp
    src/core/source_transcript_quality_gate.h
    src/core/types.h
    src/core/utility.cpp
    src/core/utility.h
    src/stt/openai_speech_provider.cpp
    src/stt/openai_speech_provider.h
    src/stt/speech_to_text_engine.cpp
    src/stt/speech_to_text_engine.h
    scratch/stt_accuracy_probe.cpp
)

qt_add_executable(LiveGameSttAccuracyProbe ${LIVEGAME_STT_ACCURACY_PROBE_SOURCES})

set(LIVEGAME_CONTINUOUS_SPEECH_PROBE_SOURCES
    src/audio/audio_ring_buffer.cpp
    src/audio/audio_ring_buffer.h
    src/audio/audio_frontend_analyzer.cpp
    src/audio/audio_frontend_analyzer.h
    src/audio/speech_segmenter.cpp
    src/audio/speech_segmenter.h
    src/audio/voice_focused_audio_preprocessor.cpp
    src/audio/voice_focused_audio_preprocessor.h
    src/core/config_manager.cpp
    src/core/config_manager.h
    src/core/feature_flags.cpp
    src/core/feature_flags.h
    src/core/openai_model_config.cpp
    src/core/openai_model_config.h
    src/core/continuous_speech_source_assembler.cpp
    src/core/continuous_speech_source_assembler.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/non_speech_dialogue_classifier.cpp
    src/core/non_speech_dialogue_classifier.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/product_preferences.cpp
    src/core/product_preferences.h
    src/core/source_commit_gate.cpp
    src/core/source_commit_gate.h
    src/core/source_transcript_quality_gate.cpp
    src/core/source_transcript_quality_gate.h
    src/core/types.h
    src/core/utility.cpp
    src/core/utility.h
    scratch/continuous_speech_probe.cpp
)

qt_add_executable(LiveGameContinuousSpeechProbe ${LIVEGAME_CONTINUOUS_SPEECH_PROBE_SOURCES})

set(LIVEGAME_NOISE_ROBUSTNESS_PROBE_SOURCES
    src/audio/audio_ring_buffer.cpp
    src/audio/audio_ring_buffer.h
    src/audio/audio_frontend_analyzer.cpp
    src/audio/audio_frontend_analyzer.h
    src/audio/speech_segmenter.cpp
    src/audio/speech_segmenter.h
    src/audio/voice_focused_audio_preprocessor.cpp
    src/audio/voice_focused_audio_preprocessor.h
    src/core/config_manager.cpp
    src/core/config_manager.h
    src/core/feature_flags.cpp
    src/core/feature_flags.h
    src/core/openai_model_config.cpp
    src/core/openai_model_config.h
    src/core/continuous_speech_source_assembler.cpp
    src/core/continuous_speech_source_assembler.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/non_speech_dialogue_classifier.cpp
    src/core/non_speech_dialogue_classifier.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/product_preferences.cpp
    src/core/product_preferences.h
    src/core/source_commit_gate.cpp
    src/core/source_commit_gate.h
    src/core/source_transcript_quality_gate.cpp
    src/core/source_transcript_quality_gate.h
    src/core/types.h
    src/core/utility.cpp
    src/core/utility.h
    scratch/noise_robustness_probe.cpp
)

qt_add_executable(LiveGameNoiseRobustnessProbe ${LIVEGAME_NOISE_ROBUSTNESS_PROBE_SOURCES})

set(LIVEGAME_LOOPBACK_SMOKE_PROBE_SOURCES
    src/audio/audio_ring_buffer.cpp
    src/audio/audio_ring_buffer.h
    src/audio/audio_frontend_analyzer.cpp
    src/audio/audio_frontend_analyzer.h
    src/audio/speech_segmenter.cpp
    src/audio/speech_segmenter.h
    src/audio/voice_focused_audio_preprocessor.cpp
    src/audio/voice_focused_audio_preprocessor.h
    src/audio/wasapi_loopback_capture.cpp
    src/audio/wasapi_loopback_capture.h
    src/core/config_manager.h
    src/core/logging.cpp
    src/core/logging.h
    src/core/pipeline_diagnostics.cpp
    src/core/pipeline_diagnostics.h
    src/core/product_preferences.cpp
    src/core/product_preferences.h
    src/core/config_manager.cpp
    src/core/config_manager.h
    src/core/feature_flags.cpp
    src/core/feature_flags.h
    src/core/openai_model_config.cpp
    src/core/openai_model_config.h
    src/core/types.h
    src/core/utility.cpp
    src/core/utility.h
    scratch/loopback_smoke_probe.cpp
)

qt_add_executable(LiveGameLoopbackSmokeProbe ${LIVEGAME_LOOPBACK_SMOKE_PROBE_SOURCES})

set(LIVEGAME_BACKEND_AUTH_PROBE_SOURCES
    src/auth/backend_auth_client.cpp
    src/auth/backend_auth_client.h
    scratch/backend_auth_client_probe.cpp
)

qt_add_executable(LiveGameBackendAuthProbe ${LIVEGAME_BACKEND_AUTH_PROBE_SOURCES})

set(LIVEGAME_LOCALIZATION_PACK_PROBE_SOURCES
    src/localization_pack/localization_pack.cpp
    src/localization_pack/localization_pack.h
    scratch/localization_pack_probe.cpp
)

qt_add_executable(LiveGameLocalizationPackProbe ${LIVEGAME_LOCALIZATION_PACK_PROBE_SOURCES})

set(LIVEGAME_UID_CONTEXT_RETENTION_PROBE_SOURCES
    src/character_intelligence/uid_account_builder/uid_account_types.cpp
    src/character_intelligence/uid_account_builder/uid_account_types.h
    scratch/uid_game_context_retention_probe.cpp
)

qt_add_executable(LiveGameUidContextRetentionProbe ${LIVEGAME_UID_CONTEXT_RETENTION_PROBE_SOURCES})
set_target_properties(LiveGameUidContextRetentionProbe PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)

# Keep optional character artwork build-safe without build-time glob verification.
set(LIVEGAME_WUTHERING_WAVES_ROVER_FEMALE_ASSETS)
set(LIVEGAME_WUTHERING_WAVES_ROVER_FEMALE_PORTRAIT
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/chameleon/characters/wuthering_waves_rover_female/portrait.png")
if(EXISTS "${LIVEGAME_WUTHERING_WAVES_ROVER_FEMALE_PORTRAIT}")
    list(APPEND LIVEGAME_WUTHERING_WAVES_ROVER_FEMALE_ASSETS
        "${LIVEGAME_WUTHERING_WAVES_ROVER_FEMALE_PORTRAIT}")
endif()

if(LIVEGAME_WUTHERING_WAVES_ROVER_FEMALE_ASSETS)
    qt_add_resources(LiveGame livegame_wuthering_waves_rover_female_assets
        PREFIX "/"
        BASE "${CMAKE_CURRENT_SOURCE_DIR}/resources"
        FILES
            ${LIVEGAME_WUTHERING_WAVES_ROVER_FEMALE_ASSETS}
    )
endif()

set(LIVEGAME_SEVEN_DEADLY_SINS_ORIGIN_ASSETS)
set(LIVEGAME_SEVEN_DEADLY_SINS_ORIGIN_PORTRAIT
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/chameleon/characters/seven_deadly_sins_origin/portrait.png")
if(EXISTS "${LIVEGAME_SEVEN_DEADLY_SINS_ORIGIN_PORTRAIT}")
    list(APPEND LIVEGAME_SEVEN_DEADLY_SINS_ORIGIN_ASSETS
        "${LIVEGAME_SEVEN_DEADLY_SINS_ORIGIN_PORTRAIT}")
endif()

if(LIVEGAME_SEVEN_DEADLY_SINS_ORIGIN_ASSETS)
    qt_add_resources(LiveGame livegame_seven_deadly_sins_origin_assets
        PREFIX "/"
        BASE "${CMAKE_CURRENT_SOURCE_DIR}/resources"
        FILES
            ${LIVEGAME_SEVEN_DEADLY_SINS_ORIGIN_ASSETS}
    )
endif()

target_include_directories(LiveGame PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameSubtitleProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameLatencyProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameExplanationProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameTranslationIntegrityProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameArabicTranslationQualityProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameSttOrderBufferProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameGameAudioProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameDialogueAttributionProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameSubtitleComposerProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameLiveTranslationPolicyProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameProgressiveUtteranceProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameNonReplayingTypewriterProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameOverlayProgressiveRebaseProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameOverlayHostFoundationProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameOverlayHostRuntimeIntegrationProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameOverlayHostRuntimeDiagnosticsProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameOverlayHostManualSessionReadinessProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameOverlayHostVisibleShellProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameOverlayHostSubtitleShellProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameOverlayHostSubtitleMockDataProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameOverlayHostSubtitleStagedCopyProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameOverlayHostSubtitleShadowCopyProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameOverlayHostSubtitleShadowObserverProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameOverlayHostShadowObserverManualSessionProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameOverlayHostDualRenderVisualComparisonProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameOverlayHostVisualQaProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameOverlayHostLimitedRuntimeShadowModeProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameOverlayHostRealWindowScreenshotValidationProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameOverlayHostDiagnosticUxHardeningProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameOverlayHostInternalBetaDiagnosticToggleProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameOverlayHostInternalBetaDiagnosticSessionProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameSubtitleWidgetPublisherParityProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameSubtitleWidgetPublisherMigrationDryRunProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameSubtitleWidgetInternalRuntimeMigrationExperimentProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameSubtitleInternalRuntimeMigrationSoakLifecycleProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameSubtitleRealAppSessionSoakProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameSubtitleRealGameWindowValidationProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameSubtitleInternalRcMigrationExperimentHarnessProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameSubtitleControlledProductionEnablementProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameSubtitleControlledOwnerSessionDryRunProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameSubtitleControlledOwnerSessionRealWindowProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameSubtitleControlledOwnerRealGameWindowProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameSubtitleInternalRcMultiGameRerunProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameSubtitleInternalRcRemainingGameSecondaryMonitorProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameSubtitleExternalWindowInternalMigrationValidationProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameSubtitleProtectedAreaGeometryPolicyProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameSubtitleTimingQueueParityProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameTranslationFeedModelProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameTranslationFeedStoreProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameTranslationFeedReadbackProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameTranslationFeedUiAdapterProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameTranslationFeedRuntimeAcceptanceProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGamePhase3PersistentFeedAcceptanceProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameTranslationCorrectionModelProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameTranslationCorrectionReadbackProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameTranslationCorrectionCaptureProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameTranslationCorrectionUiCaptureProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameTranslationCorrectionHistoryProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameTranslationCorrectionReviewStateProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameTranslationCorrectionReviewQueueProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameTranslationCorrectionConflictProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameTranslationCorrectionReviewDecisionProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameTranslationCorrectionReviewDecisionReadbackProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameTranslationCorrectionPrivacyProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameTranslationCorrectionScopeGateProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameTranslationCorrectionPhraseIdentityProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameTranslationCorrectionProfileScopeProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameTranslationCorrectionMemoryApprovalProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameTranslationCorrectionMemoryApprovalReadbackProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameTranslationCorrectionMemoryCandidateProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameTranslationCorrectionMemoryCandidateReadbackProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameTranslationCorrectionMemoryTextResolutionProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameGameMemoryStoreProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameGameMemoryIngestionProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameGameMemoryReadbackProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameGameMemoryRuntimeEligibilityProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameGameMemoryRetrievalPolicyProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameGameMemoryPromptPayloadProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameGameMemoryRuntimePipelineProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameGameMemoryRuntimePerformanceProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameGameMemoryControlledEnablementProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameGameMemoryLimitedBetaHarnessProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameGameMemoryExtendedBetaSoakProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameGameMemoryAppControllerWiringProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameGameMemoryProductBetaRolloutProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameGameMemoryPromptContextIntegrationProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameSourceAssemblerProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(CompleteUtteranceAuthorityProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(TranslationRevisionDominanceProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(DeepDialogueTranslationProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(DisplayFullerRevisionProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
if(TARGET LiveGameRealtimeAudioConversionProbe)
    target_include_directories(LiveGameRealtimeAudioConversionProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
endif()
if(TARGET LiveGameRealtimeTranscriptionClientProbe)
    target_include_directories(LiveGameRealtimeTranscriptionClientProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
endif()
if(TARGET LiveGameRealtimePolicyIntegrationProbe)
    target_include_directories(LiveGameRealtimePolicyIntegrationProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
endif()
target_include_directories(LiveGameRuntimeDetoxProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameSttAccuracyProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameContinuousSpeechProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameNoiseRobustnessProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameLoopbackSmokeProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameBackendAuthProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameLocalizationPackProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(LiveGameUidContextRetentionProbe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)

target_compile_definitions(LiveGame
    PRIVATE
        LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
        LIVEGAME_EXPERIMENTAL_REALTIME_STT=$<BOOL:${LIVEGAME_EXPERIMENTAL_REALTIME_STT}>
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameSubtitleProbe
    PRIVATE
        LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameLatencyProbe
    PRIVATE
        LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameExplanationProbe
    PRIVATE
        LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameTranslationIntegrityProbe
    PRIVATE
        LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameSttOrderBufferProbe
    PRIVATE
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameGameAudioProbe
    PRIVATE
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameDialogueAttributionProbe
    PRIVATE
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameSubtitleComposerProbe
    PRIVATE
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameSourceAssemblerProbe
    PRIVATE
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

foreach(LIVEGAME_COMPLETE_REPAIR_PROBE IN ITEMS
        CompleteUtteranceAuthorityProbe
        TranslationRevisionDominanceProbe
        DeepDialogueTranslationProbe
        DisplayFullerRevisionProbe)
    target_compile_definitions(${LIVEGAME_COMPLETE_REPAIR_PROBE}
        PRIVATE
            NOMINMAX
            WIN32_LEAN_AND_MEAN
            UNICODE
            _UNICODE
    )
endforeach()

if(TARGET LiveGameRealtimeAudioConversionProbe)
    target_compile_definitions(LiveGameRealtimeAudioConversionProbe
        PRIVATE
            LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
            LIVEGAME_EXPERIMENTAL_REALTIME_STT=1
            NOMINMAX
            WIN32_LEAN_AND_MEAN
            UNICODE
            _UNICODE
    )
endif()

if(TARGET LiveGameRealtimeTranscriptionClientProbe)
    target_compile_definitions(LiveGameRealtimeTranscriptionClientProbe
        PRIVATE
            LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
            LIVEGAME_EXPERIMENTAL_REALTIME_STT=1
            NOMINMAX
            WIN32_LEAN_AND_MEAN
            UNICODE
            _UNICODE
    )
endif()

if(TARGET LiveGameRealtimePolicyIntegrationProbe)
    target_compile_definitions(LiveGameRealtimePolicyIntegrationProbe
        PRIVATE
            LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
            LIVEGAME_EXPERIMENTAL_REALTIME_STT=1
            NOMINMAX
            WIN32_LEAN_AND_MEAN
            UNICODE
            _UNICODE
    )
endif()

target_compile_definitions(LiveGameRuntimeDetoxProbe
    PRIVATE
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameSttAccuracyProbe
    PRIVATE
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameContinuousSpeechProbe
    PRIVATE
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameNoiseRobustnessProbe
    PRIVATE
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameLoopbackSmokeProbe
    PRIVATE
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameLocalizationPackProbe
    PRIVATE
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameUidContextRetentionProbe
    PRIVATE
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameTranslationFeedModelProbe
    PRIVATE
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameTranslationFeedStoreProbe
    PRIVATE
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameTranslationFeedReadbackProbe
    PRIVATE
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameTranslationFeedUiAdapterProbe
    PRIVATE
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameTranslationFeedRuntimeAcceptanceProbe
    PRIVATE
        LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
        LIVEGAME_EXPERIMENTAL_REALTIME_STT=$<BOOL:${LIVEGAME_EXPERIMENTAL_REALTIME_STT}>
        LIVEGAME_ENABLE_PHASE1C_R2_PROBE_HOOK=1
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGamePhase3PersistentFeedAcceptanceProbe
    PRIVATE
        LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
        LIVEGAME_EXPERIMENTAL_REALTIME_STT=$<BOOL:${LIVEGAME_EXPERIMENTAL_REALTIME_STT}>
        LIVEGAME_ENABLE_PHASE1C_R2_PROBE_HOOK=1
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameTranslationCorrectionModelProbe
    PRIVATE
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameTranslationCorrectionReadbackProbe
    PRIVATE
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameTranslationCorrectionCaptureProbe
    PRIVATE
        LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
        LIVEGAME_EXPERIMENTAL_REALTIME_STT=$<BOOL:${LIVEGAME_EXPERIMENTAL_REALTIME_STT}>
        LIVEGAME_ENABLE_PHASE1C_R2_PROBE_HOOK=1
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameTranslationCorrectionUiCaptureProbe
    PRIVATE
        LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
        LIVEGAME_EXPERIMENTAL_REALTIME_STT=$<BOOL:${LIVEGAME_EXPERIMENTAL_REALTIME_STT}>
        LIVEGAME_ENABLE_PHASE1C_R2_PROBE_HOOK=1
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameTranslationCorrectionHistoryProbe
    PRIVATE
        LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
        LIVEGAME_EXPERIMENTAL_REALTIME_STT=$<BOOL:${LIVEGAME_EXPERIMENTAL_REALTIME_STT}>
        LIVEGAME_ENABLE_PHASE1C_R2_PROBE_HOOK=1
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameTranslationCorrectionReviewStateProbe
    PRIVATE
        LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
        LIVEGAME_EXPERIMENTAL_REALTIME_STT=$<BOOL:${LIVEGAME_EXPERIMENTAL_REALTIME_STT}>
        LIVEGAME_ENABLE_PHASE1C_R2_PROBE_HOOK=1
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameTranslationCorrectionReviewQueueProbe
    PRIVATE
        LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
        LIVEGAME_EXPERIMENTAL_REALTIME_STT=$<BOOL:${LIVEGAME_EXPERIMENTAL_REALTIME_STT}>
        LIVEGAME_ENABLE_PHASE1C_R2_PROBE_HOOK=1
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameTranslationCorrectionConflictProbe
    PRIVATE
        LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
        LIVEGAME_EXPERIMENTAL_REALTIME_STT=$<BOOL:${LIVEGAME_EXPERIMENTAL_REALTIME_STT}>
        LIVEGAME_ENABLE_PHASE1C_R2_PROBE_HOOK=1
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameTranslationCorrectionReviewDecisionProbe
    PRIVATE
        LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
        LIVEGAME_EXPERIMENTAL_REALTIME_STT=$<BOOL:${LIVEGAME_EXPERIMENTAL_REALTIME_STT}>
        LIVEGAME_ENABLE_PHASE1C_R2_PROBE_HOOK=1
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameTranslationCorrectionReviewDecisionReadbackProbe
    PRIVATE
        LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
        LIVEGAME_EXPERIMENTAL_REALTIME_STT=$<BOOL:${LIVEGAME_EXPERIMENTAL_REALTIME_STT}>
        LIVEGAME_ENABLE_PHASE1C_R2_PROBE_HOOK=1
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameTranslationCorrectionPrivacyProbe
    PRIVATE
        LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
        LIVEGAME_EXPERIMENTAL_REALTIME_STT=$<BOOL:${LIVEGAME_EXPERIMENTAL_REALTIME_STT}>
        LIVEGAME_ENABLE_PHASE1C_R2_PROBE_HOOK=1
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameTranslationCorrectionScopeGateProbe
    PRIVATE
        LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
        LIVEGAME_EXPERIMENTAL_REALTIME_STT=$<BOOL:${LIVEGAME_EXPERIMENTAL_REALTIME_STT}>
        LIVEGAME_ENABLE_PHASE1C_R2_PROBE_HOOK=1
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameTranslationCorrectionPhraseIdentityProbe
    PRIVATE
        LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
        LIVEGAME_EXPERIMENTAL_REALTIME_STT=$<BOOL:${LIVEGAME_EXPERIMENTAL_REALTIME_STT}>
        LIVEGAME_ENABLE_PHASE1C_R2_PROBE_HOOK=1
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameTranslationCorrectionProfileScopeProbe
    PRIVATE
        LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
        LIVEGAME_EXPERIMENTAL_REALTIME_STT=$<BOOL:${LIVEGAME_EXPERIMENTAL_REALTIME_STT}>
        LIVEGAME_ENABLE_PHASE1C_R2_PROBE_HOOK=1
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameTranslationCorrectionMemoryApprovalProbe
    PRIVATE
        LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
        LIVEGAME_EXPERIMENTAL_REALTIME_STT=$<BOOL:${LIVEGAME_EXPERIMENTAL_REALTIME_STT}>
        LIVEGAME_ENABLE_PHASE1C_R2_PROBE_HOOK=1
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameTranslationCorrectionMemoryApprovalReadbackProbe
    PRIVATE
        LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
        LIVEGAME_EXPERIMENTAL_REALTIME_STT=$<BOOL:${LIVEGAME_EXPERIMENTAL_REALTIME_STT}>
        LIVEGAME_ENABLE_PHASE1C_R2_PROBE_HOOK=1
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameTranslationCorrectionMemoryCandidateProbe
    PRIVATE
        LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
        LIVEGAME_EXPERIMENTAL_REALTIME_STT=$<BOOL:${LIVEGAME_EXPERIMENTAL_REALTIME_STT}>
        LIVEGAME_ENABLE_PHASE1C_R2_PROBE_HOOK=1
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameTranslationCorrectionMemoryCandidateReadbackProbe
    PRIVATE
        LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
        LIVEGAME_EXPERIMENTAL_REALTIME_STT=$<BOOL:${LIVEGAME_EXPERIMENTAL_REALTIME_STT}>
        LIVEGAME_ENABLE_PHASE1C_R2_PROBE_HOOK=1
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameTranslationCorrectionMemoryTextResolutionProbe
    PRIVATE
        LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
        LIVEGAME_EXPERIMENTAL_REALTIME_STT=$<BOOL:${LIVEGAME_EXPERIMENTAL_REALTIME_STT}>
        LIVEGAME_ENABLE_PHASE1C_R2_PROBE_HOOK=1
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameGameMemoryStoreProbe
    PRIVATE
        LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
        LIVEGAME_EXPERIMENTAL_REALTIME_STT=$<BOOL:${LIVEGAME_EXPERIMENTAL_REALTIME_STT}>
        LIVEGAME_ENABLE_PHASE1C_R2_PROBE_HOOK=1
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameGameMemoryIngestionProbe
    PRIVATE
        LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
        LIVEGAME_EXPERIMENTAL_REALTIME_STT=$<BOOL:${LIVEGAME_EXPERIMENTAL_REALTIME_STT}>
        LIVEGAME_ENABLE_PHASE1C_R2_PROBE_HOOK=1
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameGameMemoryReadbackProbe
    PRIVATE
        LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
        LIVEGAME_EXPERIMENTAL_REALTIME_STT=$<BOOL:${LIVEGAME_EXPERIMENTAL_REALTIME_STT}>
        LIVEGAME_ENABLE_PHASE1C_R2_PROBE_HOOK=1
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameGameMemoryRuntimeEligibilityProbe
    PRIVATE
        LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
        LIVEGAME_EXPERIMENTAL_REALTIME_STT=$<BOOL:${LIVEGAME_EXPERIMENTAL_REALTIME_STT}>
        LIVEGAME_ENABLE_PHASE1C_R2_PROBE_HOOK=1
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameGameMemoryRetrievalPolicyProbe
    PRIVATE
        LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
        LIVEGAME_EXPERIMENTAL_REALTIME_STT=$<BOOL:${LIVEGAME_EXPERIMENTAL_REALTIME_STT}>
        LIVEGAME_ENABLE_PHASE1C_R2_PROBE_HOOK=1
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameGameMemoryPromptPayloadProbe
    PRIVATE
        LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
        LIVEGAME_EXPERIMENTAL_REALTIME_STT=$<BOOL:${LIVEGAME_EXPERIMENTAL_REALTIME_STT}>
        LIVEGAME_ENABLE_PHASE1C_R2_PROBE_HOOK=1
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameGameMemoryRuntimePipelineProbe
    PRIVATE
        LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
        LIVEGAME_EXPERIMENTAL_REALTIME_STT=$<BOOL:${LIVEGAME_EXPERIMENTAL_REALTIME_STT}>
        LIVEGAME_ENABLE_PHASE1C_R2_PROBE_HOOK=1
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameGameMemoryRuntimePerformanceProbe
    PRIVATE
        LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
        LIVEGAME_EXPERIMENTAL_REALTIME_STT=$<BOOL:${LIVEGAME_EXPERIMENTAL_REALTIME_STT}>
        LIVEGAME_ENABLE_PHASE1C_R2_PROBE_HOOK=1
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameGameMemoryControlledEnablementProbe
    PRIVATE
        LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
        LIVEGAME_EXPERIMENTAL_REALTIME_STT=$<BOOL:${LIVEGAME_EXPERIMENTAL_REALTIME_STT}>
        LIVEGAME_ENABLE_PHASE1C_R2_PROBE_HOOK=1
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameGameMemoryLimitedBetaHarnessProbe
    PRIVATE
        LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
        LIVEGAME_EXPERIMENTAL_REALTIME_STT=$<BOOL:${LIVEGAME_EXPERIMENTAL_REALTIME_STT}>
        LIVEGAME_ENABLE_PHASE1C_R2_PROBE_HOOK=1
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameGameMemoryExtendedBetaSoakProbe
    PRIVATE
        LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
        LIVEGAME_EXPERIMENTAL_REALTIME_STT=$<BOOL:${LIVEGAME_EXPERIMENTAL_REALTIME_STT}>
        LIVEGAME_ENABLE_PHASE1C_R2_PROBE_HOOK=1
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameGameMemoryAppControllerWiringProbe
    PRIVATE
        LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
        LIVEGAME_EXPERIMENTAL_REALTIME_STT=$<BOOL:${LIVEGAME_EXPERIMENTAL_REALTIME_STT}>
        LIVEGAME_ENABLE_PHASE1C_R2_PROBE_HOOK=1
        LIVEGAME_ENABLE_PHASE4P_PROBE_HOOK=1
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameGameMemoryProductBetaRolloutProbe
    PRIVATE
        LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
        LIVEGAME_EXPERIMENTAL_REALTIME_STT=$<BOOL:${LIVEGAME_EXPERIMENTAL_REALTIME_STT}>
        LIVEGAME_ENABLE_PHASE1C_R2_PROBE_HOOK=1
        LIVEGAME_ENABLE_PHASE4P_PROBE_HOOK=1
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

target_compile_definitions(LiveGameGameMemoryPromptContextIntegrationProbe
    PRIVATE
        LIVEGAME_HAS_QT_WEBSOCKETS=${LIVEGAME_HAS_QT_WEBSOCKETS}
        LIVEGAME_EXPERIMENTAL_REALTIME_STT=$<BOOL:${LIVEGAME_EXPERIMENTAL_REALTIME_STT}>
        LIVEGAME_ENABLE_PHASE1C_R2_PROBE_HOOK=1
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
)

if(MSVC)
    target_compile_options(LiveGame PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameSubtitleProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameLatencyProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameExplanationProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameTranslationIntegrityProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameSttOrderBufferProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameGameAudioProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameDialogueAttributionProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameSubtitleComposerProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameTranslationFeedModelProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameTranslationFeedStoreProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameTranslationFeedReadbackProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameTranslationFeedUiAdapterProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameTranslationFeedRuntimeAcceptanceProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGamePhase3PersistentFeedAcceptanceProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameTranslationCorrectionModelProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameTranslationCorrectionReadbackProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameTranslationCorrectionCaptureProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameTranslationCorrectionUiCaptureProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameTranslationCorrectionHistoryProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameTranslationCorrectionReviewStateProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameTranslationCorrectionReviewQueueProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameTranslationCorrectionConflictProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameTranslationCorrectionReviewDecisionProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameTranslationCorrectionReviewDecisionReadbackProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameTranslationCorrectionPrivacyProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameTranslationCorrectionScopeGateProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameTranslationCorrectionPhraseIdentityProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameTranslationCorrectionProfileScopeProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameTranslationCorrectionMemoryApprovalProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameTranslationCorrectionMemoryApprovalReadbackProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameTranslationCorrectionMemoryCandidateProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameTranslationCorrectionMemoryCandidateReadbackProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameTranslationCorrectionMemoryTextResolutionProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameGameMemoryStoreProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameGameMemoryIngestionProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameGameMemoryReadbackProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameGameMemoryRuntimeEligibilityProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameGameMemoryRetrievalPolicyProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameGameMemoryPromptPayloadProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameGameMemoryRuntimePipelineProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameGameMemoryRuntimePerformanceProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameGameMemoryControlledEnablementProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameGameMemoryLimitedBetaHarnessProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameGameMemoryExtendedBetaSoakProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameGameMemoryAppControllerWiringProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameGameMemoryProductBetaRolloutProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameGameMemoryPromptContextIntegrationProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameSourceAssemblerProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    foreach(LIVEGAME_COMPLETE_REPAIR_PROBE IN ITEMS
            CompleteUtteranceAuthorityProbe
            TranslationRevisionDominanceProbe
            DeepDialogueTranslationProbe
            DisplayFullerRevisionProbe)
        target_compile_options(${LIVEGAME_COMPLETE_REPAIR_PROBE} PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    endforeach()
    if(TARGET LiveGameRealtimeAudioConversionProbe)
        target_compile_options(LiveGameRealtimeAudioConversionProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    endif()
    if(TARGET LiveGameRealtimeTranscriptionClientProbe)
        target_compile_options(LiveGameRealtimeTranscriptionClientProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    endif()
    if(TARGET LiveGameRealtimePolicyIntegrationProbe)
        target_compile_options(LiveGameRealtimePolicyIntegrationProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    endif()
    target_compile_options(LiveGameRuntimeDetoxProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameSttAccuracyProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameContinuousSpeechProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameNoiseRobustnessProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameLoopbackSmokeProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameLocalizationPackProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
    target_compile_options(LiveGameUidContextRetentionProbe PRIVATE /W4 /permissive- /EHsc /FS /utf-8)
else()
    target_compile_options(LiveGame PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameSubtitleProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameLatencyProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameExplanationProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameTranslationIntegrityProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameSttOrderBufferProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameGameAudioProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameDialogueAttributionProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameSubtitleComposerProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameTranslationFeedModelProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameTranslationFeedStoreProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameTranslationFeedReadbackProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameTranslationFeedUiAdapterProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameTranslationFeedRuntimeAcceptanceProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGamePhase3PersistentFeedAcceptanceProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameTranslationCorrectionModelProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameTranslationCorrectionReadbackProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameTranslationCorrectionCaptureProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameTranslationCorrectionUiCaptureProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameTranslationCorrectionHistoryProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameTranslationCorrectionReviewStateProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameTranslationCorrectionReviewQueueProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameTranslationCorrectionConflictProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameTranslationCorrectionReviewDecisionProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameTranslationCorrectionReviewDecisionReadbackProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameTranslationCorrectionPrivacyProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameTranslationCorrectionScopeGateProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameTranslationCorrectionPhraseIdentityProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameTranslationCorrectionProfileScopeProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameTranslationCorrectionMemoryApprovalProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameTranslationCorrectionMemoryApprovalReadbackProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameTranslationCorrectionMemoryCandidateProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameTranslationCorrectionMemoryCandidateReadbackProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameTranslationCorrectionMemoryTextResolutionProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameGameMemoryStoreProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameGameMemoryIngestionProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameGameMemoryReadbackProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameGameMemoryRuntimeEligibilityProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameGameMemoryRetrievalPolicyProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameGameMemoryPromptPayloadProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameGameMemoryRuntimePipelineProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameGameMemoryRuntimePerformanceProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameGameMemoryControlledEnablementProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameGameMemoryLimitedBetaHarnessProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameGameMemoryExtendedBetaSoakProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameGameMemoryAppControllerWiringProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameGameMemoryProductBetaRolloutProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameGameMemoryPromptContextIntegrationProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameSourceAssemblerProbe PRIVATE -Wall -Wextra -Wpedantic)
    foreach(LIVEGAME_COMPLETE_REPAIR_PROBE IN ITEMS
            CompleteUtteranceAuthorityProbe
            TranslationRevisionDominanceProbe
            DeepDialogueTranslationProbe
            DisplayFullerRevisionProbe)
        target_compile_options(${LIVEGAME_COMPLETE_REPAIR_PROBE} PRIVATE -Wall -Wextra -Wpedantic)
    endforeach()
    if(TARGET LiveGameRealtimeAudioConversionProbe)
        target_compile_options(LiveGameRealtimeAudioConversionProbe PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    if(TARGET LiveGameRealtimeTranscriptionClientProbe)
        target_compile_options(LiveGameRealtimeTranscriptionClientProbe PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    if(TARGET LiveGameRealtimePolicyIntegrationProbe)
        target_compile_options(LiveGameRealtimePolicyIntegrationProbe PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    target_compile_options(LiveGameRuntimeDetoxProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameSttAccuracyProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameContinuousSpeechProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameNoiseRobustnessProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameLoopbackSmokeProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameLocalizationPackProbe PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(LiveGameUidContextRetentionProbe PRIVATE -Wall -Wextra -Wpedantic)
endif()

target_link_libraries(LiveGame
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Network
        ${LIVEGAME_WEBSOCKETS_LIB}
        avrt
        crypt32
        d3d11
        dxgi
        gdi32
        Mmdevapi
        ole32
        propsys
        uuid
        windowsapp
        winhttp
        winmm
)

if(WIN32)
    foreach(LIVEGAME_DWM_TARGET IN ITEMS
            LiveGame
            LiveGameSubtitleProbe
            LiveGameLatencyProbe
            LiveGameExplanationProbe
            LiveGameTranslationIntegrityProbe)
        if(TARGET ${LIVEGAME_DWM_TARGET})
            target_link_libraries(${LIVEGAME_DWM_TARGET} PRIVATE dwmapi)
        endif()
    endforeach()
endif()

target_link_libraries(LiveGameSubtitleProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Network
        ${LIVEGAME_WEBSOCKETS_LIB}
        avrt
        crypt32
        d3d11
        dxgi
        gdi32
        Mmdevapi
        ole32
        propsys
        uuid
        windowsapp
        winhttp
        winmm
)

target_link_libraries(LiveGameLatencyProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Network
        ${LIVEGAME_WEBSOCKETS_LIB}
        avrt
        crypt32
        d3d11
        dxgi
        gdi32
        Mmdevapi
        ole32
        propsys
        uuid
        windowsapp
        winhttp
        winmm
)

target_link_libraries(LiveGameExplanationProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Network
        ${LIVEGAME_WEBSOCKETS_LIB}
        avrt
        crypt32
        d3d11
        dxgi
        gdi32
        Mmdevapi
        ole32
        propsys
        uuid
        windowsapp
        winhttp
        winmm
)

target_link_libraries(LiveGameTranslationIntegrityProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Network
        ${LIVEGAME_WEBSOCKETS_LIB}
        avrt
        crypt32
        d3d11
        dxgi
        gdi32
        Mmdevapi
        ole32
        propsys
        uuid
        windowsapp
        winhttp
        winmm
)

target_link_libraries(LiveGameArabicTranslationQualityProbe
    PRIVATE
        Qt6::Core
)

target_link_libraries(LiveGameSttOrderBufferProbe
    PRIVATE
        Qt6::Core
)

target_link_libraries(LiveGameGameAudioProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        avrt
        crypt32
        Mmdevapi
        ole32
        propsys
        uuid
        windowsapp
        winmm
)

target_link_libraries(LiveGameDialogueAttributionProbe
    PRIVATE
        Qt6::Core
)

target_link_libraries(LiveGameSubtitleComposerProbe
    PRIVATE
        Qt6::Core
)

target_link_libraries(LiveGameLiveTranslationPolicyProbe
    PRIVATE
        Qt6::Core
)

target_link_libraries(LiveGameProgressiveUtteranceProbe
    PRIVATE
        Qt6::Core
)

target_link_libraries(LiveGameNonReplayingTypewriterProbe
    PRIVATE
        Qt6::Core
)

target_link_libraries(LiveGameOverlayProgressiveRebaseProbe
    PRIVATE
        Qt6::Core
)

target_link_libraries(LiveGameOverlayHostFoundationProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)

target_link_libraries(LiveGameOverlayHostRuntimeIntegrationProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)

target_link_libraries(LiveGameOverlayHostRuntimeDiagnosticsProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)

target_link_libraries(LiveGameOverlayHostManualSessionReadinessProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)

target_link_libraries(LiveGameOverlayHostVisibleShellProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)

target_link_libraries(LiveGameOverlayHostSubtitleShellProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)

target_link_libraries(LiveGameOverlayHostSubtitleMockDataProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)

target_link_libraries(LiveGameOverlayHostSubtitleStagedCopyProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)

target_link_libraries(LiveGameOverlayHostSubtitleShadowCopyProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)

target_link_libraries(LiveGameOverlayHostSubtitleShadowObserverProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)

target_link_libraries(LiveGameOverlayHostShadowObserverManualSessionProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)

target_link_libraries(LiveGameOverlayHostDualRenderVisualComparisonProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)

target_link_libraries(LiveGameOverlayHostVisualQaProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)

target_link_libraries(LiveGameOverlayHostLimitedRuntimeShadowModeProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)

target_link_libraries(LiveGameOverlayHostRealWindowScreenshotValidationProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)

target_link_libraries(LiveGameOverlayHostDiagnosticUxHardeningProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)

target_link_libraries(LiveGameOverlayHostInternalBetaDiagnosticToggleProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)

target_link_libraries(LiveGameOverlayHostInternalBetaDiagnosticSessionProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)

target_link_libraries(LiveGameSubtitleWidgetPublisherParityProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)

target_link_libraries(LiveGameSubtitleWidgetPublisherMigrationDryRunProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)

target_link_libraries(LiveGameSubtitleWidgetInternalRuntimeMigrationExperimentProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)

target_link_libraries(LiveGameSubtitleInternalRuntimeMigrationSoakLifecycleProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)

target_link_libraries(LiveGameSubtitleRealAppSessionSoakProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)

target_link_libraries(LiveGameSubtitleRealGameWindowValidationProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)

target_link_libraries(LiveGameSubtitleInternalRcMigrationExperimentHarnessProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)

target_link_libraries(LiveGameSubtitleControlledProductionEnablementProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)

target_link_libraries(LiveGameSubtitleControlledOwnerSessionDryRunProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)

target_link_libraries(LiveGameSubtitleControlledOwnerSessionRealWindowProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)

target_link_libraries(LiveGameSubtitleControlledOwnerRealGameWindowProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)

target_link_libraries(LiveGameSubtitleInternalRcMultiGameRerunProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)

target_link_libraries(LiveGameSubtitleInternalRcRemainingGameSecondaryMonitorProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)

target_link_libraries(LiveGameSubtitleExternalWindowInternalMigrationValidationProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)

target_link_libraries(LiveGameSubtitleProtectedAreaGeometryPolicyProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)

target_link_libraries(LiveGameSubtitleTimingQueueParityProbe
    PRIVATE
        Qt6::Core
)

target_link_libraries(LiveGameTranslationFeedModelProbe
    PRIVATE
        Qt6::Core
)

target_link_libraries(LiveGameTranslationFeedStoreProbe
    PRIVATE
        Qt6::Core
)

target_link_libraries(LiveGameTranslationFeedReadbackProbe
    PRIVATE
        Qt6::Core
)

target_link_libraries(LiveGameTranslationFeedUiAdapterProbe
    PRIVATE
        Qt6::Core
)

target_link_libraries(LiveGameTranslationFeedRuntimeAcceptanceProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Network
        ${LIVEGAME_WEBSOCKETS_LIB}
        avrt
        crypt32
        d3d11
        dwmapi
        dxgi
        gdi32
        Mmdevapi
        ole32
        propsys
        uuid
        windowsapp
        winhttp
        winmm
)

target_link_libraries(LiveGamePhase3PersistentFeedAcceptanceProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Network
        ${LIVEGAME_WEBSOCKETS_LIB}
        avrt
        crypt32
        d3d11
        dwmapi
        dxgi
        gdi32
        Mmdevapi
        ole32
        propsys
        uuid
        windowsapp
        winhttp
        winmm
)

target_link_libraries(LiveGameTranslationCorrectionModelProbe
    PRIVATE
        Qt6::Core
)

target_link_libraries(LiveGameTranslationCorrectionReadbackProbe
    PRIVATE
        Qt6::Core
)

target_link_libraries(LiveGameTranslationCorrectionCaptureProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Network
        ${LIVEGAME_WEBSOCKETS_LIB}
        avrt
        crypt32
        d3d11
        dwmapi
        dxgi
        gdi32
        Mmdevapi
        ole32
        propsys
        uuid
        windowsapp
        winhttp
        winmm
)

target_link_libraries(LiveGameTranslationCorrectionUiCaptureProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Network
        ${LIVEGAME_WEBSOCKETS_LIB}
        avrt
        crypt32
        d3d11
        dwmapi
        dxgi
        gdi32
        Mmdevapi
        ole32
        propsys
        uuid
        windowsapp
        winhttp
        winmm
)

target_link_libraries(LiveGameTranslationCorrectionHistoryProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Network
        ${LIVEGAME_WEBSOCKETS_LIB}
        avrt
        crypt32
        d3d11
        dwmapi
        dxgi
        gdi32
        Mmdevapi
        ole32
        propsys
        uuid
        windowsapp
        winhttp
        winmm
)

target_link_libraries(LiveGameTranslationCorrectionReviewStateProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Network
        ${LIVEGAME_WEBSOCKETS_LIB}
        avrt
        crypt32
        d3d11
        dwmapi
        dxgi
        gdi32
        Mmdevapi
        ole32
        propsys
        uuid
        windowsapp
        winhttp
        winmm
)

target_link_libraries(LiveGameTranslationCorrectionReviewQueueProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Network
        ${LIVEGAME_WEBSOCKETS_LIB}
        avrt
        crypt32
        d3d11
        dwmapi
        dxgi
        gdi32
        Mmdevapi
        ole32
        propsys
        uuid
        windowsapp
        winhttp
        winmm
)

target_link_libraries(LiveGameTranslationCorrectionConflictProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Network
        ${LIVEGAME_WEBSOCKETS_LIB}
        avrt
        crypt32
        d3d11
        dwmapi
        dxgi
        gdi32
        Mmdevapi
        ole32
        propsys
        uuid
        windowsapp
        winhttp
        winmm
)

target_link_libraries(LiveGameTranslationCorrectionReviewDecisionProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Network
        ${LIVEGAME_WEBSOCKETS_LIB}
        avrt
        crypt32
        d3d11
        dwmapi
        dxgi
        gdi32
        Mmdevapi
        ole32
        propsys
        uuid
        windowsapp
        winhttp
        winmm
)

target_link_libraries(LiveGameTranslationCorrectionReviewDecisionReadbackProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Network
        ${LIVEGAME_WEBSOCKETS_LIB}
        avrt
        crypt32
        d3d11
        dwmapi
        dxgi
        gdi32
        Mmdevapi
        ole32
        propsys
        uuid
        windowsapp
        winhttp
        winmm
)

target_link_libraries(LiveGameTranslationCorrectionPrivacyProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Network
        ${LIVEGAME_WEBSOCKETS_LIB}
        avrt
        crypt32
        d3d11
        dwmapi
        dxgi
        gdi32
        Mmdevapi
        ole32
        propsys
        uuid
        windowsapp
        winhttp
        winmm
)

target_link_libraries(LiveGameTranslationCorrectionScopeGateProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Network
        ${LIVEGAME_WEBSOCKETS_LIB}
        avrt
        crypt32
        d3d11
        dwmapi
        dxgi
        gdi32
        Mmdevapi
        ole32
        propsys
        uuid
        windowsapp
        winhttp
        winmm
)

target_link_libraries(LiveGameTranslationCorrectionPhraseIdentityProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Network
        ${LIVEGAME_WEBSOCKETS_LIB}
        avrt
        crypt32
        d3d11
        dwmapi
        dxgi
        gdi32
        Mmdevapi
        ole32
        propsys
        uuid
        windowsapp
        winhttp
        winmm
)

target_link_libraries(LiveGameTranslationCorrectionProfileScopeProbe
    PRIVATE
        Qt6::Core
)

target_link_libraries(LiveGameTranslationCorrectionMemoryApprovalProbe
    PRIVATE
        Qt6::Core
)

target_link_libraries(LiveGameTranslationCorrectionMemoryApprovalReadbackProbe
    PRIVATE
        Qt6::Core
)

target_link_libraries(LiveGameTranslationCorrectionMemoryCandidateProbe
    PRIVATE
        Qt6::Core
)

target_link_libraries(LiveGameTranslationCorrectionMemoryCandidateReadbackProbe
    PRIVATE
        Qt6::Core
)

target_link_libraries(LiveGameTranslationCorrectionMemoryTextResolutionProbe
    PRIVATE
        Qt6::Core
)

target_link_libraries(LiveGameGameMemoryStoreProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Network
        ${LIVEGAME_WEBSOCKETS_LIB}
        avrt
        crypt32
        d3d11
        dwmapi
        dxgi
        gdi32
        Mmdevapi
        ole32
        propsys
        uuid
        windowsapp
        winhttp
        winmm
)

target_link_libraries(LiveGameGameMemoryIngestionProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Network
        ${LIVEGAME_WEBSOCKETS_LIB}
        avrt
        crypt32
        d3d11
        dwmapi
        dxgi
        gdi32
        Mmdevapi
        ole32
        propsys
        uuid
        windowsapp
        winhttp
        winmm
)

target_link_libraries(LiveGameGameMemoryReadbackProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Network
        ${LIVEGAME_WEBSOCKETS_LIB}
        avrt
        crypt32
        d3d11
        dwmapi
        dxgi
        gdi32
        Mmdevapi
        ole32
        propsys
        uuid
        windowsapp
        winhttp
        winmm
)

target_link_libraries(LiveGameGameMemoryRuntimeEligibilityProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Network
        ${LIVEGAME_WEBSOCKETS_LIB}
        avrt
        crypt32
        d3d11
        dwmapi
        dxgi
        gdi32
        Mmdevapi
        ole32
        propsys
        uuid
        windowsapp
        winhttp
        winmm
)

target_link_libraries(LiveGameGameMemoryRetrievalPolicyProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Network
        ${LIVEGAME_WEBSOCKETS_LIB}
        avrt
        crypt32
        d3d11
        dwmapi
        dxgi
        gdi32
        Mmdevapi
        ole32
        propsys
        uuid
        windowsapp
        winhttp
        winmm
)

target_link_libraries(LiveGameGameMemoryPromptPayloadProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Network
        ${LIVEGAME_WEBSOCKETS_LIB}
        avrt
        crypt32
        d3d11
        dwmapi
        dxgi
        gdi32
        Mmdevapi
        ole32
        propsys
        uuid
        windowsapp
        winhttp
        winmm
)

target_link_libraries(LiveGameGameMemoryRuntimePipelineProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Network
        ${LIVEGAME_WEBSOCKETS_LIB}
        avrt
        crypt32
        d3d11
        dwmapi
        dxgi
        gdi32
        Mmdevapi
        ole32
        propsys
        uuid
        windowsapp
        winhttp
        winmm
)

target_link_libraries(LiveGameGameMemoryRuntimePerformanceProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Network
        ${LIVEGAME_WEBSOCKETS_LIB}
        avrt
        crypt32
        d3d11
        dwmapi
        dxgi
        gdi32
        Mmdevapi
        ole32
        propsys
        uuid
        windowsapp
        winhttp
        winmm
)

target_link_libraries(LiveGameGameMemoryControlledEnablementProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Network
        ${LIVEGAME_WEBSOCKETS_LIB}
        avrt
        crypt32
        d3d11
        dwmapi
        dxgi
        gdi32
        Mmdevapi
        ole32
        propsys
        uuid
        windowsapp
        winhttp
        winmm
)

target_link_libraries(LiveGameGameMemoryLimitedBetaHarnessProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Network
        ${LIVEGAME_WEBSOCKETS_LIB}
        avrt
        crypt32
        d3d11
        dwmapi
        dxgi
        gdi32
        Mmdevapi
        ole32
        propsys
        uuid
        windowsapp
        winhttp
        winmm
)

target_link_libraries(LiveGameGameMemoryExtendedBetaSoakProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Network
        ${LIVEGAME_WEBSOCKETS_LIB}
        avrt
        crypt32
        d3d11
        dwmapi
        dxgi
        gdi32
        Mmdevapi
        ole32
        propsys
        uuid
        windowsapp
        winhttp
        winmm
)

target_link_libraries(LiveGameGameMemoryAppControllerWiringProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Network
        ${LIVEGAME_WEBSOCKETS_LIB}
        avrt
        crypt32
        d3d11
        dwmapi
        dxgi
        gdi32
        Mmdevapi
        ole32
        propsys
        uuid
        windowsapp
        winhttp
        winmm
)

target_link_libraries(LiveGameGameMemoryProductBetaRolloutProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Network
        ${LIVEGAME_WEBSOCKETS_LIB}
        avrt
        crypt32
        d3d11
        dwmapi
        dxgi
        gdi32
        Mmdevapi
        ole32
        propsys
        uuid
        windowsapp
        winhttp
        winmm
)

target_link_libraries(LiveGameGameMemoryPromptContextIntegrationProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Network
        ${LIVEGAME_WEBSOCKETS_LIB}
        avrt
        crypt32
        d3d11
        dwmapi
        dxgi
        gdi32
        Mmdevapi
        ole32
        propsys
        uuid
        windowsapp
        winhttp
        winmm
)

target_link_libraries(LiveGameSourceAssemblerProbe
    PRIVATE
        Qt6::Core
)

foreach(LIVEGAME_COMPLETE_REPAIR_PROBE IN ITEMS
        CompleteUtteranceAuthorityProbe
        TranslationRevisionDominanceProbe
        DeepDialogueTranslationProbe
        DisplayFullerRevisionProbe)
    target_link_libraries(${LIVEGAME_COMPLETE_REPAIR_PROBE}
        PRIVATE
            Qt6::Core
    )
endforeach()

if(TARGET LiveGameRealtimeAudioConversionProbe)
    target_link_libraries(LiveGameRealtimeAudioConversionProbe
        PRIVATE
            Qt6::Core
    )
endif()

if(TARGET LiveGameRealtimeTranscriptionClientProbe)
    target_link_libraries(LiveGameRealtimeTranscriptionClientProbe
        PRIVATE
            Qt6::Core
            Qt6::Network
            ${LIVEGAME_WEBSOCKETS_LIB}
    )
endif()

if(TARGET LiveGameRealtimePolicyIntegrationProbe)
    target_link_libraries(LiveGameRealtimePolicyIntegrationProbe
        PRIVATE
            Qt6::Core
    )
endif()

target_link_libraries(LiveGameRuntimeDetoxProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
)

target_link_libraries(LiveGameSttAccuracyProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Network
)

target_link_libraries(LiveGameContinuousSpeechProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
)

target_link_libraries(LiveGameNoiseRobustnessProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
)

target_link_libraries(LiveGameLoopbackSmokeProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        avrt
        Mmdevapi
        ole32
        propsys
        uuid
        winmm
)

target_link_libraries(LiveGameBackendAuthProbe
    PRIVATE
        Qt6::Core
        Qt6::Network
        crypt32
)

target_link_libraries(LiveGameLocalizationPackProbe
    PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Network
)

target_link_libraries(LiveGameUidContextRetentionProbe
    PRIVATE
        Qt6::Core
)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_SUBTITLE_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_LATENCY_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_TRANSLATION_INTEGRITY_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_ARABIC_TRANSLATION_QUALITY_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_GAME_AUDIO_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_DIALOGUE_ATTRIBUTION_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_SUBTITLE_COMPOSER_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_OVERLAY_HOST_FOUNDATION_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_OVERLAY_HOST_RUNTIME_INTEGRATION_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_OVERLAY_HOST_RUNTIME_DIAGNOSTICS_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_OVERLAY_HOST_MANUAL_SESSION_READINESS_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_OVERLAY_HOST_VISIBLE_SHELL_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_OVERLAY_HOST_SUBTITLE_SHELL_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_OVERLAY_HOST_SUBTITLE_MOCK_DATA_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_OVERLAY_HOST_SUBTITLE_STAGED_COPY_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_OVERLAY_HOST_SUBTITLE_SHADOW_COPY_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_OVERLAY_HOST_SUBTITLE_SHADOW_OBSERVER_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_OVERLAY_HOST_SHADOW_OBSERVER_MANUAL_SESSION_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_OVERLAY_HOST_DUAL_RENDER_VISUAL_COMPARISON_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_OVERLAY_HOST_VISUAL_QA_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_OVERLAY_HOST_LIMITED_RUNTIME_SHADOW_MODE_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_OVERLAY_HOST_REAL_WINDOW_SCREENSHOT_VALIDATION_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_OVERLAY_HOST_DIAGNOSTIC_UX_HARDENING_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_OVERLAY_HOST_INTERNAL_BETA_DIAGNOSTIC_TOGGLE_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_OVERLAY_HOST_INTERNAL_BETA_DIAGNOSTIC_SESSION_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_SUBTITLE_WIDGET_PUBLISHER_PARITY_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_SUBTITLE_INTERNAL_RUNTIME_MIGRATION_SOAK_LIFECYCLE_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_SUBTITLE_REAL_APP_SESSION_SOAK_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_SUBTITLE_REAL_GAME_WINDOW_VALIDATION_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_SUBTITLE_INTERNAL_RC_MIGRATION_EXPERIMENT_HARNESS_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_SUBTITLE_INTERNAL_RC_MULTIGAME_RERUN_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_SUBTITLE_INTERNAL_RC_REMAINING_GAME_SECONDARY_MONITOR_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_SUBTITLE_EXTERNAL_WINDOW_INTERNAL_MIGRATION_VALIDATION_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_SUBTITLE_PROTECTED_AREA_GEOMETRY_POLICY_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_TRANSLATION_FEED_MODEL_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_TRANSLATION_FEED_STORE_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_TRANSLATION_FEED_READBACK_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_TRANSLATION_FEED_UI_ADAPTER_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_SOURCE_ASSEMBLER_PROBE_SOURCES})
if(TARGET LiveGameRealtimeAudioConversionProbe)
    source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_REALTIME_AUDIO_CONVERSION_PROBE_SOURCES})
endif()
if(TARGET LiveGameRealtimeTranscriptionClientProbe)
    source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_REALTIME_TRANSCRIPTION_CLIENT_PROBE_SOURCES})
endif()
if(TARGET LiveGameRealtimePolicyIntegrationProbe)
    source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_REALTIME_POLICY_INTEGRATION_PROBE_SOURCES})
endif()
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_RUNTIME_DETOX_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_STT_ACCURACY_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_CONTINUOUS_SPEECH_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_NOISE_ROBUSTNESS_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_LOOPBACK_SMOKE_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_BACKEND_AUTH_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_LOCALIZATION_PACK_PROBE_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${LIVEGAME_UID_CONTEXT_RETENTION_PROBE_SOURCES})

set_target_properties(LiveGame PROPERTIES WIN32_EXECUTABLE TRUE)

install(TARGETS LiveGame
    RUNTIME DESTINATION .
    BUNDLE DESTINATION .
)

if(WIN32 AND COMMAND qt_generate_deploy_app_script)
    qt_generate_deploy_app_script(
        TARGET LiveGame
        OUTPUT_SCRIPT LIVEGAME_DEPLOY_SCRIPT
        NO_UNSUPPORTED_PLATFORM_ERROR
    )
    install(SCRIPT ${LIVEGAME_DEPLOY_SCRIPT})
endif()

set(CPACK_PACKAGE_DIRECTORY "${CMAKE_BINARY_DIR}/packages")
set(CPACK_GENERATOR "ZIP")
set(CPACK_SOURCE_GENERATOR "ZIP")
set(CPACK_PACKAGE_FILE_NAME "${PROJECT_NAME}-${PROJECT_VERSION}-${CMAKE_SYSTEM_NAME}-${CMAKE_BUILD_TYPE}")
set(CPACK_SOURCE_PACKAGE_FILE_NAME "${PROJECT_NAME}-${PROJECT_VERSION}-source")
file(TO_CMAKE_PATH "${CMAKE_CURRENT_SOURCE_DIR}" LIVEGAME_SOURCE_ROOT_PATH)
string(REGEX REPLACE "([][+.*()^$?{}|\\])" "\\\\\\1" LIVEGAME_SOURCE_ROOT_REGEX "${LIVEGAME_SOURCE_ROOT_PATH}")
set(LIVEGAME_SOURCE_IGNORE_PATTERNS
    "/\\.git/"
    "/\\.vs/"
    "/\\.cmake/"
    "/build/"
    "/build-[^/]+/"
    "/cmake-build-[^/]+/"
    "/out/"
    "/dist/"
    "/package/"
    "/packages/"
    "/_CPack_Packages/"
    "/diagnostics/"
    "/scratch/"
    "/logs/"
    "/CMakeFiles/"
    "/CMakeCache\\.txt$"
    "/cmake_install\\.cmake$"
    "/compile_commands\\.json$"
    "/install_manifest\\.txt$"
    "/\\.qtcreator/"
    "/\\.qtc_clangd/"
    "/\\.vscode/"
    "/\\.idea/"
    "/CMakeUserPresets\\.json$"
    "/LiveGame-[^/]+-source\\.zip"
    "/[^/]+\\.user"
    "/[^/]+\\.user\\.[^/]+"
    "\\.obj$"
    "\\.pdb$"
    "\\.ilk$"
    "\\.idb$"
    "\\.ipdb$"
    "\\.iobj$"
    "\\.lib$"
    "\\.exp$"
    "\\.exe$"
    "\\.dll$"
    "\\.manifest$"
    "\\.res$"
    "\\.log$"
    "\\.tmp$"
    "/tmp_[^/]*\\.txt$"
    "/temp_[^/]*\\.txt$"
    "/\\.env"
    "/local\\.ini$"
    "/config/local\\.ini$"
    "/config/.*\\.local\\..*$"
    "/config/secrets\\..*$"
    "/config/.*\\.secret\\.ini$"
    "/secrets\\..*$"
    "\\.key$"
    "\\.pem$"
    "\\.pfx$"
    "^${LIVEGAME_SOURCE_ROOT_REGEX}/[^/]*\\.png$"
    "^${LIVEGAME_SOURCE_ROOT_REGEX}/[^/]*\\.jpg$"
    "^${LIVEGAME_SOURCE_ROOT_REGEX}/[^/]*\\.jpeg$"
    "^${LIVEGAME_SOURCE_ROOT_REGEX}/[^/]*\\.webp$"
    "^${LIVEGAME_SOURCE_ROOT_REGEX}/[^/]*\\.bmp$"
)
list(JOIN LIVEGAME_SOURCE_IGNORE_PATTERNS ";" CPACK_SOURCE_IGNORE_FILES)

include(CPack)
