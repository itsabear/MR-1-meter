# MR Node: one per track. Measures the track and publishes it over MR Link to MR-1's NODES screen.
juce_add_plugin(MRNode
  COMPANY_NAME             "studiobehr"
  BUNDLE_ID                com.studiobehr.mrnode
  PLUGIN_MANUFACTURER_CODE Sbhr
  PLUGIN_CODE              Mr1N
  FORMATS                  ${MR1_FORMATS}
  PRODUCT_NAME             "MR Node"
  IS_SYNTH                 FALSE
  NEEDS_MIDI_INPUT         FALSE
  NEEDS_MIDI_OUTPUT        FALSE
  IS_MIDI_EFFECT           FALSE
  VST3_CATEGORIES          Analyzer
  AU_MAIN_TYPE             kAudioUnitType_Effect
  COPY_PLUGIN_AFTER_BUILD  ${APPLE})

target_sources(MRNode PRIVATE NodeProcessor.cpp NodeEditor.cpp)

target_compile_definitions(MRNode PUBLIC
  JUCE_WEB_BROWSER=0
  JUCE_USE_CURL=0
  JUCE_VST3_CAN_REPLACE_VST2=0)

target_link_libraries(MRNode
  PRIVATE
    mr_dsp
    mr_link
    juce::juce_audio_utils
  PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_lto_flags
    juce::juce_recommended_warning_flags)
